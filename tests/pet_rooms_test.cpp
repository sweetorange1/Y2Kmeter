#include <JuceHeader.h>
#include "scoped_test_gui.h"
#include "source/PetJamProfile.h"
#include "source/ui/ResponsiveLayoutSolver.h"
#include "source/ui/modules/petjam/OrbitPinball.h"
#include "source/ui/modules/petjam/PetJamHost.h"
#include "source/ui/modules/petjam/PetStorage.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/petjam/PetRoomMotion.h"
#include "source/ui/modules/petjam/GinjiArt.h"
#include "source/ui/modules/petjam/RoomSpeech.h"
#include "source/ui/modules/petjam/PetWallet.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/StereoSpeakersModule.h"
#include "source/ui/modules/FineSplitModules.h"
#include "r11_instruments.h"
#include "r11_devices.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

namespace
{
using namespace juce;
using namespace y2k::petjam;
using Pt = Point<int>;
using Activity = RoomMotion::Activity;
int failures = 0;
File shots;

void check (bool ok, const char* what)
{
    if (! ok) { ++failures; std::fprintf (stderr, "FAIL %s\n", what); }
}

void save (const Image& img, const String& name)
{
    if (shots == File()) return;
    TemporaryFile tmp (shots.getChildFile (name + ".png"));
    auto out = tmp.getFile().createOutputStream();
    const bool wrote = out && PNGImageFormat().writeImageToStream (img, *out);
    out.reset();
    check (wrote && tmp.overwriteTargetFileWithTemporary(), "saving offline render");
}

Image render (Component& c)
{
    Image image (Image::ARGB, c.getWidth(), c.getHeight(), true, SoftwareImageType());
    Graphics g (image);
    c.paintEntireComponent (g, true);
    return image;
}

void drawSprite (Graphics& g, const Image& sprite, Pt feet, int scale)
{
    g.setImageResamplingQuality (Graphics::lowResamplingQuality);
    g.drawImage (sprite, feet.x - scale * 20, feet.y - scale * 40, scale * 40, scale * 40, 0, 0, 40, 40);
}

MouseEvent eventFor (Component& c, Pt at, bool down, Pt origin, bool drag = false)
{
    const auto time = Time::getCurrentTime();
    return { Desktop::getInstance().getMainMouseSource(), at.toFloat(),
             ModifierKeys (down ? ModifierKeys::leftButtonModifier : 0),
             0, 0, 0, 0, 0, &c, &c, time, origin.toFloat(), time, 1, drag };
}

void checkPetStage()
{
    // No desktop peer. The pet gets an in-memory window, including drags.
    juce::Rectangle<int> stage (120, 130, 248, 272);
    VirtuPetModule pet (true);
    pet.restorePersistentState ("Ginjirotchi", 85.f, 100.f);
    check (pet.getDesktopScale() == 1, "default pet size is 1x");
    pet.setDesktopScale (3);
    pet.setBounds (stage.withZeroOrigin());
    VirtuPetModule::DesktopStageCallbacks api;
    api.getWindowScreenBounds = [&] { return stage; };
    api.moveWindowTopLeft = [&] (Pt p) { stage.setPosition (p); };
    api.getMonitorWorkArea = [] { return juce::Rectangle<int> (0, 0, 1280, 720); };
    pet.setDesktopStageCallbacks (std::move (api));
    int opened = 0;
    pet.onPetShopOpen = [] {};
    pet.onPetPinballOpen = [&] { ++opened; };
    pet.setPetJamInventory (21, 0);
    pet.setPetJamAnchor ({ 420, 460 });
    check (pet.petJamFeetOnScreen() == Pt {420, 460}, "native anchor position");
    pet.setRoomSpeech (String::fromUTF8 ("针尖平衡，稳住！"));
    check (! pet.getSpeechBubbleBoundsForTest().isEmpty(), "R20 native idle speech slot");
    save (render (pet), "native-room");
    pet.setRoomSpeech ({});
    pet.setFocusVisual (true);
    auto* pill = pet.pinnedHudForTest();
    check (pill && ! pill->getPeer() && ! pet.petRoomPaused(), "peerless HUD leaves motion running");
    if (! pill) { pet.setDesktopStageCallbacks ({}); return; }
    const auto pin = pill->getBounds();
    auto frame = render (*pill);
    save (frame, "hud");
    Pt btn;
    bool found = false;
    for (int y = 0; y < frame.getHeight() && ! found; ++y)
        for (int x = 0; x < frame.getWidth(); ++x)
            if (frame.getPixelAt (x, y).getARGB() == 0xff65f6ff)
            {
                found = true;
                btn = { x + 3, y + 3 };
                break;
            }
    if (found)
    {
        pill->mouseMove (eventFor (*pill, btn, false, btn));
        pill->mouseDown (eventFor (*pill, btn, true, btn));
        pet.setPetJamAnchor ({ 713, 375 });
        check (pet.petJamFeetOnScreen() == Pt (713,375) && pin == pill->getBounds(), "pet moves under pinned menu");
        check (render (*pill).getPixelAt (btn.x, btn.y).getAlpha() > 0, "HUD paints at anchor after pet leaves");
        pill->mouseUp (eventFor (*pill, btn, false, btn));
    }
    check (found && opened == 1, "pinball hover control opens once");
    bool dropped = false;
    Pt feet;
    pet.onPetJamDrop = [&] (Pt, Pt actual) { dropped = true; feet = actual; return true; };
    const Pt grab {124, 216}, release {174, 206};
    pet.mouseDown (eventFor (pet, grab, true, grab));
    pet.mouseDrag (eventFor (pet, release, true, grab, true));
    const auto heldFeet = pet.petJamFeetOnScreen();
    pet.mouseUp (eventFor (pet, release, false, grab, true));
    check (dropped && heldFeet == feet && feet == pet.petJamFeetOnScreen(), "no teleport on release");
    check (! pet.petRoomPaused() && ! pet.isDesktopFallingForTest(), "release hands motion to room");
    check (! pet.pinnedHudForTest(), "drag dismisses pinned menu");
    check (pet.getPeer() == nullptr, "pet stays off desktop");
    pet.setDesktopStageCallbacks ({});
    std::printf ("HUD opens=%d drop=%d feet=(%d,%d)\n", opened, int (dropped), feet.x, feet.y);
}


int changedPixels (const Image& before, const Image& after, juce::Rectangle<int> area)
{
    area = area.getIntersection (before.getBounds()).getIntersection (after.getBounds());
    int changed = 0;
    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            if (before.getPixelAt (x, y) != after.getPixelAt (x, y)) ++changed;
    return changed;
}

// Find an opaque pixel in the real painted body, not the numeric anchor below its feet.
Pt bodyPixel (VirtuPetModule& pet)
{
    const auto feet = pet.petJamFeetOnScreen();
    for (int y = -23; y < -4; ++y)
        for (int x = -8; x <= 8; ++x)
        {
            const auto point = feet + Pt (x, y);
            if (pet.hitTestDesktopPixel (point - pet.petStageOrigin())) return point;
        }
    check (false, "the actual room paint produced a hit-testable pet sprite");
    return feet;
}

// Exercise the real room hierarchy, with three 1x pets and no native windows.
void checkHousehold()
{
    {
        const juce::Rectangle<int> canvas (0, 0, 2560, 1336);
        const juce::Rectangle<int> deck (1, 953, 303, 383);
        const juce::Rectangle<int> room (154, 121, 151, 135);
        std::vector<y2k::layout::ResponsiveItem> items { { deck, 303, 383, true }, { room, 151, 135, true } };
        for (int i = 0; i < 10; ++i)
        {
            const auto layout = y2k::layout::solveResponsiveLayout (canvas, canvas, items);
            items[0].refBounds = layout[0];
            items[1].refBounds = layout[1];
        }
        check (items[0].refBounds == deck && items[1].refBounds == room,
               "odd-sized player and pet maintain exact bounds across repeated restores");
    }
    ModuleWorkspace ws;
    Component canvas, detached;
    canvas.setBounds (0, 0, 788, 546);
    canvas.setVisible (true);
    detached.setBounds (420, 75, 386, 266);
    detached.setVisible (true);
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000., 512);
    VuMeterModule vu (*hub);
    StereoSpeakersModule speakers (*hub);
    SpectrogramModule plot (*hub);
    vu.setParamValue ("meterType", 0);
    vu.setModuleId ("9");
    speakers.setModuleId ("10");
    plot.setModuleId ("8");
    vu.setBounds (0, 0, 386, 266);
    speakers.setBounds (400, 0, 387, 266);
    plot.setBounds (0, 280, 779, 266);
    for (ModulePanel* p : std::array<ModulePanel*, 3> { &vu, &speakers, &plot })
    {
        canvas.addAndMakeVisible (*p);
        render (*p);
    }
    const auto emptyVu = render (vu);
    const Pt blank (vu.getWidth() - 48, vu.getHeight() / 2);
    auto* const bareHit = vu.getComponentAt (blank);
    std::array<bool, 3> hosted {};
    std::array<int, 3> transitions {};
    std::array<Component, 3> stages;
    std::array<std::unique_ptr<VirtuPetModule>, 3> pets;
    std::vector<ModulePanel*> panels { &vu, &speakers, &plot };
    const auto addResident = [&] (int i)
    {
        auto& p = *(pets[i] = std::make_unique<VirtuPetModule> (true));
        p.setModuleId (String (11 + i));
        p.restorePersistentState ("Ginjirotchi", 85.f, 100.f);
        p.setDesktopScale (1);
        stages[i].setBounds (60 * i, 0, 208, 204);
        stages[i].setVisible (true);
        stages[i].addAndMakeVisible (p);
        p.setBounds (stages[i].getLocalBounds());
        VirtuPetModule::DesktopStageCallbacks api;
        api.getWindowScreenBounds = [&, i] { return stages[i].getBounds(); };
        api.moveWindowTopLeft = [&, i] (Pt pos) { stages[i].setTopLeftPosition (pos); };
        api.getMonitorWorkArea = [] { return juce::Rectangle<int> (0, 0, 1280, 720); };
        api.onRoomHostedChanged = [&, i] (bool attached)
        {
            hosted[i] = attached;
            stages[i].setVisible (! attached);
            ++transitions[i];
        };
        p.setDesktopStageCallbacks (std::move (api));
        panels.push_back (&p);
    };
    for (int i = 0; i < 3; ++i) addResident (i);
    const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile ("y2k-rooms-" + Uuid().toString());
    const auto homes = root.getChildFile ("pet-room.json");
    const auto wallet = root.getChildFile ("pet-wallet.json");
    check (root.createDirectory().wasOk() && homes.replaceWithText (R"({"room":1,"module":"9"})"), "seed legacy room");
    const auto list = [&] { return panels; };
    const auto place = [&] (int i, Pt pos)
    {
        return pets[i]->onPetJamDrop && pets[i]->onPetJamDrop (pos, pos);
    };
    {
        PetJamHost host (ws, list, root);
        host.advanceForTest (.025);
        check (hosted[0] && ! hosted[1] && ! hosted[2], "only legacy resident releases its desktop stage");
        std::array<Pt, 3> released;
        for (int i = 0; i < 3; ++i)
        {
            auto& p = *pets[i];
            check (p.onPetShopOpen && p.onPetPinballOpen && p.onPetJamDrop && p.petJamFrame, "every pet has controls");
            if (i) check (stages[i].getX() == 60 * i, "legacy home only goes to the first pet");
            const Pt grab {104, 184};
            const Pt release {200 + 26 * i, 190};
            p.mouseDown (eventFor (p, grab, true, grab));
            p.mouseDrag (eventFor (p, p.getLocalPoint (nullptr, release), true, grab, true));
            released[i] = p.petJamFeetOnScreen();
            p.mouseUp (eventFor (p, p.getLocalPoint (nullptr, release), false, grab, true));
            check (! p.isDesktopFallingForTest(), "drop handed to room for every pet");
        }
        host.advanceForTest (.025);
        for (int i = 0; i < 3; ++i)
        {
            check (hosted[i] && ! stages[i].isVisible() && pets[i]->isPetRoomResident(), "room owns every pet after drop");
            check (pets[i]->petJamFeetOnScreen() == released[i], "exact drop per pet");
        }
        std::reverse (panels.begin(), panels.end());
        // The peerless harness has no message pump. Advance the pets' own
        // 20 Hz clock too, so carry and reward bubbles expire before capture.
        for (int n = 0; n < 290; ++n)
        {
            host.advanceForTest (.025);
            if (n % 2) for (auto& p : pets) p->stepTickForTest();
        }
        std::array<Pt, 3> positions;
        const auto img = render (vu);
        std::array<Component*, 3> bodies {};
        std::array<Pt, 3> hits;
        for (int i = 0; i < 3; ++i)
        {
            auto& p = *pets[i];
            positions[i] = p.petJamFeetOnScreen();
            Point<float> aim;
            bool linear = false;
            check (vu.petJamContact (aim, linear, false, i) && ! linear &&
                   positions[i].getDistanceFrom (aim.roundToInt()) <= 1, "each pet rides its own needle seat");
            check (changedPixels (emptyVu, img, { positions[i].x - 16, positions[i].y - 36, 32, 35 }) > 60,
                   "rendering just the VU includes each rider");
            hits[i] = bodyPixel (p);
            bodies[i] = vu.getComponentAt (hits[i]);
            check (bodies[i] && vu.isParentOf (bodies[i]), "visible body hits a VU child");
            for (int j = 0; j < i; ++j)
            {
                check (positions[i].getDistanceFrom (positions[j]) >= 30.f, "no stacked riders");
                check (bodies[i] != bodies[j], "each rider is independently draggable");
            }
            check (! p.getPeer(), "no desktop peer");
        }
        check (bareHit && vu.getComponentAt (blank) == bareHit, "empty room pixels pass through to the instrument");
        save (img, "three-on-vu");
        for (auto& pet : pets) pet->setRoomSpeech ({});
        const auto* balance = choicesFor ("针尖平衡，稳住！");
        check (balance != nullptr, "R20 balance quips");
        if (balance)
        {
            for (int n = 0; n < 5; ++n)
            {
                pets[0]->setRoomSpeech (String::fromUTF8 (balance->zh[n]));
                const auto bubble = pets[0]->getSpeechBubbleBoundsForTest();
                check (! bubble.isEmpty(), "R20 native bubble on a resident");
                const auto loc = vu.getLocalPoint (nullptr, pets[0]->petStageOrigin());
                check (vu.getContentBounds().contains (bubble + loc), "R20 native bubble stays in panel");
                save (render (vu), "native-vu-" + String (n));
            }
            pets[0]->setRoomSpeech ({});
        }
        check (pets[0]->roomSpeechEnabled && pets[1]->roomSpeechEnabled && pets[2]->roomSpeechEnabled,
               "older rooms start with speech enabled");
        pets[2]->roomSpeechEnabled = false;
        if (pets[2]->onRoomSpeechChange) pets[2]->onRoomSpeechChange();
        check (! pets[2]->petRoomCanTalk() && pets[1]->roomSpeechEnabled, "mute is per identity");
        if (auto* body = bodies[1]; body && vu.isParentOf (body))
        {
            const auto grab = body->getLocalPoint (nullptr, hits[1]);
            body->mouseMove (eventFor (*body, grab, false, grab));
        }
        auto* hovered = pets[1]->pinnedHudForTest();
        check (hovered && ! hovered->getPeer() && vu.isParentOf (hovered), "hover opens a HUD inside the room");
        const auto pinned = hovered ? hovered->getBounds() : juce::Rectangle<int>();
        if (hovered)
        {
            const auto menu = vu.getLocalArea (hovered, hovered->getLocalBounds());
            check (changedPixels (img, render (vu), menu) > 200 && vu.getComponentAt (menu.getCentre()) == hovered,
                   "in-room menu paints and receives input");
        }
        std::printf ("3 pets on VU: (%d,%d) (%d,%d) (%d,%d)\n", positions[0].x, positions[0].y,
                     positions[1].x, positions[1].y, positions[2].x, positions[2].y);
        for (auto& p : pets) p->setSignalLevel01 (.4f);
        auto f = std::make_unique<AnalyserHub::FrameSnapshot>();
        f->activeMask = ~0u;
        f->dtSec = .025f;
        // The actual VU computes RMS from the waveform buffer.
        for (size_t n = 0; n < f->oscL.size(); ++n)
            f->oscL[n] = f->oscR[n] = .11f * std::sin (.035f * (float) n);
        for (int i = 1; i <= 80; ++i)
        {
            f->tickCount = i;
            f->timeSec = .025 * i;
            dynamic_cast<AnalyserHub::FrameListener&> (vu).onFrame (*f);
            host.advanceForTest (.025);
        }
        const auto active = render (vu);
        for (int i = 0; i < 3; ++i)
        {
            const auto at = pets[i]->petJamFeetOnScreen();
            check (positions[i].getDistanceFrom (at) > 25.f, "all three ride the moving needle");
            Point<float> target;
            bool bar = false;
            check (vu.petJamContact (target, bar, false, i) && at.getDistanceFrom (target.roundToInt()) <= 2,
                   "moving VU keeps the three separate contacts");
            positions[i] = at;
        }
        check (hovered && hovered->getBounds() == pinned && ! pets[1]->petRoomPaused(),
               "hover does not block the moving needle or other pets");
        pets[1]->setFocusVisual (false);
        save (active, "three-playing");

        // Exercise real sibling order in both directions. The covered region
        // must be identical to the foreground speaker, including hit routing.
        const auto speakerHome = speakers.getPosition();
        const auto point = bodyPixel (*pets[1]);
        const auto probe = juce::Rectangle<int> (point.x - 10, point.y - 8, 21, 17);
        speakers.setTopLeftPosition (std::max (0, point.x - 60), std::max (0, point.y - 28));
        const auto overlapView = speakers.getBounds().getUnion (vu.getBounds());
        speakers.toFront (false);
        const auto covered = render (canvas);
        const auto front = render (speakers);
        auto* top = canvas.getComponentAt (point);
        check (speakers.getBounds().contains (probe) && (top == &speakers || speakers.isParentOf (top))
               && ! changedPixels (front, covered.getClippedImage (speakers.getBounds()), probe - speakers.getPosition()),
               "upper module occludes the pet visually and for input");
        save (covered.getClippedImage (overlapView), "vu-covered");
        vu.toFront (false);
        const auto revealed = render (canvas);
        check (canvas.getComponentAt (point) == bodies[1] && changedPixels (covered, revealed, probe) > 30,
               "bringing the VU forward restores its pet and input");
        save (revealed.getClippedImage (overlapView), "vu-front");
        speakers.setTopLeftPosition (speakerHome);

        // Simulate detaching and docking the same instrument. The layers must
        // follow the module without creating or retiring a pet desktop stage.
        const auto beforeMove = transitions;
        detached.addAndMakeVisible (vu);
        host.advanceForTest (.025);
        save (render (detached), "three-detached");
        check (! canvas.getComponentAt (point) || canvas.getComponentAt (point) == &canvas,
               "detaching removes old hit targets");
        detached.setTopLeftPosition (290, 168);
        host.advanceForTest (.025);
        render (detached);
        for (int i = 0; i < 3; ++i)
        {
            const auto nowAt = pets[i]->petJamFeetOnScreen();
            check (nowAt == positions[i] + detached.getPosition()
                   && detached.getComponentAt (bodyPixel (*pets[i]) - detached.getPosition()) == bodies[i],
                   "a moved floating room carries all pet anchors and hit regions");
        }
        canvas.addAndMakeVisible (vu);
        host.advanceForTest (.025);
        render (canvas);
        check (transitions == beforeMove && ! detached.getPeer() && canvas.getComponentAt (point) == bodies[1],
               "reattaching restores the same child layers without window churn");

        check (place (1, { 536, 185 }) && place (2, { 560, 474 }), "second and third switch independently");
        for (int n = 0; n < 2440; ++n) host.advanceForTest (.025);
        check (pets[0]->petJamFeetOnScreen() == positions[0] && pets[1]->petJamFeetOnScreen() == Pt (536, Landing::floorBounds (speakers).getBottom() - 2)
               && plot.getScreenBounds().contains (pets[2]->petJamFeetOnScreen()), "three concurrent rooms");
        check (PetWallet (wallet).coins() == 10, "three room visits plus one shared minute");
        save (render (canvas), "three-rooms");
        // A sound-filled VU keeps ticking under the stationary menu. Go
        // through the host's real image callback, including its first repaint.
        auto& rider = *pets[0];
        check (place (0, { 273, 111 }), "second drop into playing VU");
        const auto sprite = [&] { return rider.petJamFrame (rider.petJamOriginal()); };
        check (sprite() == rider.petJamDropFrame (false), "no stale outstretched sprite at mouse-up");
        host.advanceForTest (.025);
        rider.setFocusVisual (true);
        auto* menu = rider.pinnedHudForTest();
        const auto stationary = menu ? menu->getBounds() : juce::Rectangle<int>();
        save (render (vu), "hover-drop");
        for (int n = 0; n < 40; ++n) host.advanceForTest (.025);
        check (sprite() == rider.petJamDropFrame (true), "landing uses the original fallen sprite");
        save (render (vu), "hover-land");
        for (int n = 0; n < 212; ++n) host.advanceForTest (.025);
        Point<float> contact;
        bool linear = false;
        check (menu && menu == rider.pinnedHudForTest() && stationary == menu->getBounds()
               && vu.petJamContact (contact, linear) && rider.petJamFeetOnScreen().getDistanceFrom (contact.roundToInt()) <= 2,
               "pinned menu stays in place from drop through timeout, jump and landing");
        save (render (vu), "hover-ride");
        // A minus click stores only this individual, including when two
        // other pets have the exact same species and level.
        const auto identity = rider.getPetIdentity();
        const auto own = rider.saveModuleSpecificState();
        check (identity != pets[1]->getPetIdentity(), "same-species pets have different permanent IDs");
        if (menu)
        {
            const auto minimise = rider.getMinimiseButtonBoundsForTest();
            const auto pointOnMenu = menu->getLocalPoint (&rider, minimise.getCentre());
            check (! minimise.isEmpty() && menu->getLocalBounds().contains (pointOnMenu), "room has a usable minus button");
            menu->mouseDown (eventFor (*menu, pointOnMenu, true, pointOnMenu));
            menu->mouseUp (eventFor (*menu, pointOnMenu, false, pointOnMenu));
        }
        host.advanceForTest (.025);
        check (rider.isPetStored() && ! rider.isSimulationTimerRunningForTest() && hosted[0]
               && ! pets[1]->isPetStored() && ! pets[2]->isPetStored(), "minus stores just one rider without a native window");
        auto* button = dynamic_cast<Button*> (ws.getPetStorageButtonForTest());
        ws.onOpenPetStorage = [&] (Component& anchor) { host.showStorage (anchor); };
        ws.setBounds (0, 0, 920, 510);
        ws.setVisible (true);
        ws.relayoutToolbarOnly();
        check (button && button->isVisible() && button->getWidth() > 30, "storage button on normal workspace");
        if (button && button->onClick) button->onClick();
        auto* rack = dynamic_cast<PetStorage*> (host.storageForTest());
        check (rack && rack->isVisible() && ! rack->getPeer() && ws.isParentOf (rack), "storage belongs to workspace");
        auto toggle = [&] (int row)
        {
            if (! rack) return;
            const auto pt = rack->actionBoundsForTest (row).getCentre();
            rack->mouseDown (eventFor (*rack, pt, true, pt));
            rack->mouseUp (eventFor (*rack, pt, false, pt));
            host.advanceForTest (.025);
        };
        if (rack && rack->isVisible())
        {
            save (render (*rack), "storage");
            ws.setSize (816, 594);
            ws.addAndMakeVisible (canvas, 0);
            canvas.setTopLeftPosition (6, 6);
            save (render (ws), "workspace-storage");
            ws.removeChildComponent (&canvas);
            canvas.setTopLeftPosition (0, 0);
            toggle (1);
            toggle (2);
            check (pets[0]->isPetStored() && pets[1]->isPetStored() && pets[2]->isPetStored(),
                   "all three can be put away individually");
            if (button && button->onClick) { button->onClick(); button->onClick(); }
            check (rack->isVisible(), "anchor stays accessible when all pets are stored");
            save (render (*rack), "storage-all");
            toggle (0);
            check (! rider.isPetStored() && rider.isPetRoomResident() && rider.getPetIdentity() == identity
                   && rider.getRoleName() == own.getProperty ("roleName").toString()
                   && rider.getIntimacyLevel() == (int) own.getProperty ("intimacyLevel")
                   && pets[1]->isPetStored() && pets[2]->isPetStored(), "restore same pet without waking siblings");
            check (rider.petJamFeetOnScreen().y == Landing::floorBounds (vu).getBottom() - 2,
                   "taking a pet out returns it to the floor before a needle ride");
            save (render (vu), "vu-floor");
            toggle (1);
            toggle (2);
            ws.setSize (520, 360);
            ws.relayoutToolbarOnly();
            check (button && button->isVisible() && button->getWidth() >= 24 && ws.getLocalBounds().contains (button->getBounds()),
                   "storage remains in small workspace");
            save (render (ws), "small-storage");
            rack->close();
        }
        ws.onOpenPetStorage = {};
        rider.setFocusVisual (false);
        if (pets[1]->onPetShopOpen) pets[1]->onPetShopOpen();
        host.advanceForTest (.025);
        panels.erase (std::remove (panels.begin(), panels.end(), pets[1].get()), panels.end());
        host.advanceForTest (.025);
        check (! pets[1]->onPetJamDrop && pets[0]->onPetJamDrop && pets[2]->onPetJamDrop, "only removed pet detaches");
        check (hosted[0] && ! hosted[1] && hosted[2], "removing one pet leaves both other rooms intact");
    }
    panels.insert (panels.begin(), pets[1].get());
    pets[2]->roomSpeechEnabled = true;
    {
        PetJamHost restored (ws, list, root);
        restored.advanceForTest (.025);
        check (pets[0]->roomSpeechEnabled && pets[1]->roomSpeechEnabled && ! pets[2]->roomSpeechEnabled,
               "same species retain separate speech settings on reopening");
        for (int n = 0; n < 20; ++n) restored.advanceForTest (.025);
        check (vu.getScreenBounds().contains (pets[0]->petJamFeetOnScreen())
               && speakers.getScreenBounds().contains (pets[1]->petJamFeetOnScreen())
               && plot.getScreenBounds().contains (pets[2]->petJamFeetOnScreen()), "per-ID homes survive reversed order");
        check (! ws.getPeer() && ! vu.getPeer(), "instrument stays peerless");

        // A drag dispatched to the real room child must return exactly this
        // pet to its desktop stage, even if the pointer leaves the module.
        render (vu);
        const auto start = bodyPixel (*pets[0]);
        auto* handle = vu.getComponentAt (start);
        if (handle && vu.isParentOf (handle))
        {
            const auto down = handle->getLocalPoint (nullptr, start);
            const auto end = handle->getLocalPoint (nullptr, Pt (968, 410));
            handle->mouseDown (eventFor (*handle, down, true, down));
            handle->mouseDrag (eventFor (*handle, end, true, down, true));
            handle->mouseUp (eventFor (*handle, end, false, down, true));
            restored.advanceForTest (.025);
        }
        check (! hosted[0] && ! pets[0]->isPetRoomResident() && hosted[1] && hosted[2]
               && vu.getComponentAt (start) != handle, "dragging out returns only that pet to the desktop");
        check (place (0, { 206, 150 }), "return to VU after dragging out");
        restored.advanceForTest (.025);
        check (hosted[0] && pets[0]->isPetRoomResident(), "returning to a room retires the desktop stage again");
        panels.erase (panels.begin());
        pets[1].reset();
        restored.advanceForTest (.025);
        check (pets[0]->onPetJamDrop && pets[2]->onPetJamDrop, "surviving pets keep handlers after deletion");

        // Use the live callback, including a paint immediately after release.
        auto& catcher = *pets[2];
        const auto frame = [&] { return catcher.petJamFrame (catcher.petJamOriginal()); };
        check (place (2, { 348, 350 }) && frame() == catcher.petJamDropFrame (false),
               "spectrogram release immediately shows the native fall frame");
        restored.advanceForTest (.025);
        save (render (plot), "host-plot-fall");
        bool landed = false;
        for (int n = 0; n < 60 && ! landed; ++n)
        {
            restored.advanceForTest (.025);
            landed = frame() == catcher.petJamDropFrame (true);
        }
        check (landed, "spectrogram touchdown shows the native landed frame");
        save (render (plot), "host-plot-land");

        // Only change sibling z-order. The panel list and drop point stay
        // identical, even though the meters have the very same type.
        auto second = std::make_unique<VuMeterModule> (*hub);
        second->setModuleId ("90");
        second->setBounds (vu.getBounds());
        canvas.addAndMakeVisible (*second);
        panels.push_back (second.get());
        render (*second);
        const auto savedId = [&]
        {
            return JSON::parse (homes).getProperty ("pet_" + pets[0]->getPetIdentity(), {}).getProperty ("module", "").toString();
        };
        const auto dropOnTop = [&] (ModulePanel& top)
        {
            top.toFront (false);
            const bool accepted = place (0, { 204, 126 });
            restored.advanceForTest (.025);
            check (accepted && hosted[0] && savedId() == top.getModuleId(), "overlap drop follows actual sibling order");
        };
        dropOnTop (vu);
        dropOnTop (*second);
        panels.pop_back();
        second.reset();
        restored.advanceForTest (.025);
        check (! hosted[0] && ! pets[0]->isPetRoomResident() && stages[0].isVisible()
               && savedId().isEmpty() && hosted[2], "deleting a room never reassigns its pet to a different meter");
        // A spectrum must still touch down before playing on the columns.
        auto plain = std::make_unique<SpectrumModule> (*hub);
        plain->setModuleId ("61");
        plain->setBounds (0, 0, 386, 266);
        canvas.addAndMakeVisible (*plain);
        panels.push_back (plain.get());
        const auto bare = render (*plain);
        check (place (0, { 198, 81 }), "ordinary instrument accepts a pet");
        for (int n = 0; n < 41; ++n) restored.advanceForTest (.025);
        const auto floor = Landing::floorBounds (*plain).getBottom() - 2;
        check (pets[0]->petJamFeetOnScreen().y == floor && changedPixels (bare, render (*plain), plain->getContentBounds()) > 40,
               "ordinary instrument shows the real floor landing");
        save (render (*plain), "spectrum-land");
        for (int n = 0; n < 155; ++n) restored.advanceForTest (.025);
        check (Landing::floorBounds (*plain).contains (pets[0]->petJamFeetOnScreen()), "spectrum stays in its panel");
        save (render (*plain), "spectrum-walk");
        pets[0]->requestMinimise();
        restored.advanceForTest (.025);
        panels.pop_back();
        plain.reset();
        restored.advanceForTest (.025);
        check (pets[0]->isPetStored() && hosted[0], "deleting a stored pet's home cannot wake it");
        restored.showStorage (*ws.getPetStorageButtonForTest());
        if (auto* rack = dynamic_cast<PetStorage*> (restored.storageForTest()))
        {
            const auto takeOut = rack->actionBoundsForTest (0).getCentre();
            rack->mouseDown (eventFor (*rack, takeOut, true, takeOut));
            rack->mouseUp (eventFor (*rack, takeOut, false, takeOut));
            restored.advanceForTest (.025);
            check (! hosted[0] && ! pets[0]->isPetStored() && ! pets[0]->isPetRoomResident(),
                   "missing original room takes the stored pet back to desktop");
            rack->close();
        }
        // Exercise the common drop path for every non-pet type, including
        // retired numeric IDs. Real VU, plot, speakers and spectrum above
        // exercise their own paint and input overrides.
        int accepted = 0;
        for (int type = 1; type <= (int) ModuleType::stereoSpeakers; ++type)
        {
            if (type == (int) ModuleType::virtuPet) continue;
            ModulePanel panel ((ModuleType) type);
            panel.setModuleId (String (100 + type));
            panel.setBounds (0, 0, 386, 266);
            canvas.addAndMakeVisible (panel);
            panels.push_back (&panel);
            if (place (0, { 177, 70 }))
            {
                for (int n = 0; n < 40; ++n) restored.advanceForTest (.025);
                if (pets[0]->petJamFeetOnScreen() == Pt (177, Landing::floorBounds (panel).getBottom() - 2))
                    ++accepted;
            }
            panels.pop_back();
        }
        std::printf ("Common room floor by module type %d/31\n", accepted);
        check (accepted == 31, "no non-pet module type excluded from landing");
    }
    // All three residents share a room. The mouse can be over the seam
    // while a 1x sprite's feet are outside it. Rebuild the host at another
    // width and check the persisted pointer, independent of resident order.
    {
        // The preceding test deleted the second pet. Adopt a new one.
        addResident (1);
        WovenScopeModule weave (*hub);
        weave.setModuleId ("490");
        weave.setBounds (0, 0, 386, 266);
        canvas.addAndMakeVisible (weave);
        panels.push_back (&weave);
        render (weave);
        const auto field = Landing::floorBounds (weave);
        const auto targetAt = [] (juce::Rectangle<int> rect, int i)
        {
            return Pt (rect.getX() + rect.getWidth() * (i + 1) / 4, rect.getY() + rect.getHeight() / 3);
        };
        {
            PetJamHost host (ws, list, root);
            host.advanceForTest (.025);
            for (int i = 0; i < 3; ++i)
            {
                const auto at = weave.localPointToGlobal (targetAt (field, i));
                check (pets[i]->onPetJamDrop (at, at.translated (12, 17)), "woven drop by pointer");
                const auto cfg = JSON::parse (homes).getProperty ("pet_" + pets[i]->getPetIdentity(), {});
                check (std::abs ((double) cfg.getProperty ("dropX", -1.) - .25 * (i + 1)) < .004
                       && std::abs ((double) cfg.getProperty ("dropY", -1.) - 1. / 3.) < .005,
                       "persist normalized zone for each pet by pointer, not sprite feet");
            }
        }
        weave.setSize (514, 288);
        render (weave);
        std::reverse (panels.begin(), panels.end());
        {
            PetJamHost host (ws, list, root);
            for (int n = 0; n < 6; ++n) host.advanceForTest (.025);
            for (int i = 0; i < 3; ++i)
            {
                const auto local = weave.getLocalPoint (nullptr, pets[i]->petJamFeetOnScreen());
                check (weave.getLocalBounds().contains (local)
                       && std::abs (local.x - targetAt (Landing::floorBounds (weave), i).x) <= 2,
                       "woven room retains separate zones through resize and restart");
            }
        }
        std::reverse (panels.begin(), panels.end());
        panels.pop_back();
    }
    for (auto& p : pets) if (p) p->setDesktopStageCallbacks ({});
    check (homes.deleteFile() && wallet.deleteFile() && root.deleteFile(), "remove isolated QA save");
}

void simulateRooms (GinjiArt& art)
{
    RoomInput in;
    in.bounds = {0, 0, 550, 282};
    in.needle = in.restingNeedle = {101, 95};
    in.cones = { Point<float> {110, 214}, Point<float> {440, 214} };
    in.energy = { .70f, .32f };
    const Pt release {387, 244};
    for (int room = 0; room < 4; ++room)
    {
        Landing sim;
        in.room = room;
        in.scale = room == 0 || room == 3 ? 1 : 3;
        in.hasAudio = room != 2;
        in.hold = false;
        sim.dropAt (release);
        auto p = sim.advance (in, 1./60.);
        check (p == release, "exact drop origin");
        check (sim.droppingOrLanded() && sim.pose.activity == Activity::fall, "all releases use the native falling pose");
        const Pt floor { release.x, in.bounds.getBottom() - 2 * in.scale };
        std::set<Activity> seen;
        std::set<int> stars;
        int delta = 0, left = p.x, right = p.x, jumps = 0;
        int walkStart = -1, maxStride = 0, maxReach = 0, landedFrames = 0;
        int strokes = 0, lastStroke = 0, firstHand = -1, hand = -1, preMusicHits = 0;
        Pt kitFeet;
        Image drumCel;
        unsigned runs = 0;
        for (int i = 1; i <= 900; ++i)
        {
            // Speakers get six quiet seconds to visit both cones, music with
            // a brief gap, then three quiet seconds to pack up and jump again.
            if (room == 2)
            {
                in.hasAudio = i >= 360 && i < 720 && (i < 530 || i >= 550);
                if (i == 360)
                {
                    preMusicHits = sim.bounces();
                    check (preMusicHits >= 2 && left < 150 && right > 390, "silent play visits both cones");
                }
                if (i >= 360 && i < 720)
                    in.cones[0].y = in.cones[1].y = 214.f + 24.f * std::sin (i * .42f);
            }
            if (room == 1)
            {
                in.hasAudio = i < 105 || i >= 600;
                if (i == 600) in.needle = {340, 64};
            }
            if (room == 0)
            {
                in.hold = i >= 95 && i < 135;
                if (i > 340) { in.brightness = .9f; in.spark = {150, 48}; }
            }
            const auto prev = p;
            const auto last = sim.pose.activity;
            p = sim.advance (in, 1./60.);
            const auto action = sim.pose.activity;
            if (room == 0 && action == Activity::notice && last != action) ++runs;
            if (room == 1 && action == Activity::balance && last != action) ++runs;
            if (room <= 1) check (sim.speechAction() == runs, "R20 one event per star or needle ride");
            if (room == 2 && action == Activity::drum)
            {
                if (last != action) runs = sim.speechAction();
                check (runs > 0 && runs == sim.speechAction(), "R20 strokes never restart the drum speech");
            }
            seen.insert (action);
            if (action == Activity::jump && last != action) ++jumps;
            if (sim.droppingOrLanded() && action == Activity::land)
            {
                ++landedFrames;
                check (p == floor, "impact is directly below the release on the floor");
            }
            if (room == 3 && landedFrames)
            {
                check (p.y == floor.y && std::abs (p.x - prev.x) <= 4, "small grounded ordinary-room steps");
                check (action == Activity::land || action == Activity::idle || action == Activity::walk
                       || action == Activity::rest, "ordinary rooms never borrow a different instrument's action");
            }
            if (room == 1)
            {
                if (i <= 130) check (! jumps && action != Activity::balance, "VU waits for quiet");
                if (action == Activity::jump && last != action)
                {
                    art.setMotion (sim);
                    const auto hop = art.frame ({}, 1, 0, 0.f, i / 60., 0, false, 0);
                    check (hop.isValid() && hop.getPixelAt (5, 13).isTransparent()
                           && hop.getPixelAt (34, 13).isTransparent()
                           && hop.getPixelAt (5, 29).isOpaque() && hop.getPixelAt (34, 29).isOpaque(),
                           "VU hop keeps both flippers at the waist");
                }
                if (last == Activity::jump && action != last)
                    check (action == Activity::balance && p == in.needle.roundToInt(), "one hop lands on needle tip");
            }
            if (room == 2)
            {
                if (i < 360) check (action != Activity::drum, "quiet speakers have no drum kit");
                if (i >= 425 && i < 770) check (action == Activity::drum, "kit survives short gaps");
                if (action == Activity::drum)
                {
                    if (! strokes) kitFeet = p;
                    check (p == kitFeet, "kit ignores cone travel");
                    const auto& arms = sim.pose.drum;
                    const int down = arms[0] == 2 ? 0 : 1;
                    check (arms[down] == 2 && arms[1 - down] == 0, "one drumstick down");
                    art.setMotion (sim);
                    const auto cel = art.frame ({}, room, 0, 0.f, i / 60., 1, false, 0);
                    if (hand != down)
                    {
                        if (! strokes) firstHand = down;
                        else check (i - lastStroke >= 59 && i - lastStroke <= 82, "one stroke per second");
                        hand = down;
                        lastStroke = i;
                        ++strokes;
                        drumCel = cel;
                    }
                    else check (drumCel == cel, "hold the drum cel between strokes");
                }
            }
            if (room == 0)
            {
                if (action == Activity::notice && last != action)
                {
                    check (landedFrames >= 57, "no stars until the pet gets up");
                    // Cover both the empty canvas fallback and a deliberately
                    // distant bright bin. The pet should never chase that far.
                    const auto star = sim.starPosition();
                    stars.insert (star.x);
                    const int feetAtCatch = star.x - (sim.pose.netSide > 0 ? 14 : -15);
                    const int lift = p.y - star.y - 31;
                    maxReach = jmax (maxReach, std::abs (star.x - p.x));
                    check (sim.hasStar() && std::abs (feetAtCatch - p.x) <= 33
                           && lift >= 8 && lift <= 25, "nearby reachable star at 1x");
                }
                if (action == Activity::walk)
                {
                    if (last != action) walkStart = i;
                    maxStride = jmax (maxStride, std::abs (p.x - prev.x));
                }
                if (action == Activity::jump && last != action)
                    check (walkStart >= 0 && i - walkStart >= 115, "two-second toddle before scooping");
            }
            delta = jmax (delta, roundToInt (p.getDistanceFrom (prev)));
            left = jmin (p.x, left); right = jmax (p.x, right);
            if (in.hold) check (p == prev && sim.frozen, "freeze holds body");
            if (i % 12 == 0 && action != Activity::drum)
            {
                check (sim.advance (in, 0.) == p, "zero step pauses pose");
                art.setMotion (sim);
                const auto image = art.frame ({}, room == 3 ? 5 : room, 0, 0.f, i / 60., i / 12 % 6, sim.frozen, 0);
                check (image.getWidth() == 40 && image.getHeight() == 40, "original frames and outfits resolved");
            }
        }
        std::printf ("room %d: horizontal range %d..%d, max step %d, poses %d, catches %d, contacts %d, stars %d\n",
                     room, left, right, delta, (int) seen.size(), sim.catches(), sim.bounces(), (int) stars.size());
        check (delta < 42 && (room == 0 || room == 3 || right - left > 60), "continuous travel");
        if (room == 3) check (seen.count (Activity::walk) && right - left >= 16 && ! jumps, "gentle ordinary-room walk");
        if (room == 0)
        {
            check (! seen.count (Activity::run) && seen.count (Activity::walk) && jumps >= 2
                   && seen.count (Activity::cheer) && sim.catches() >= 2 && stars.size() > 1, "walk, catch and celebrate");
            check (maxReach <= 48 && maxStride > 0 && maxStride <= 4, "short chases and tiny steps at 1x");
            std::printf ("1x star max horizontal distance %d, max walking step %d\n", maxReach, maxStride);
        }
        if (room == 1) check (seen.count (Activity::walk) && jumps == 1 && ! seen.count (Activity::grab)
                              && sim.pose.activity == Activity::balance && p == in.needle.roundToInt(),
                              "land, wait for silence, walk, single jump, follow moving needle");
        check (landedFrames >= 57 && landedFrames <= 63, "one full second on the ground");
        if (room == 1)
        {
            int back = -1, nextJump = -1;
            for (int i = 0; i < 800; ++i)
            {
                const auto at = sim.advance (in, .025);
                if (back < 0 && at.y == floor.y && sim.pose.activity == Activity::idle) back = i;
                if (back >= 0 && sim.pose.activity == Activity::jump) { nextJump = i; break; }
            }
            check (back >= 0 && nextJump - back >= 199 && nextJump - back <= 202,
                   "a rider comes back to the floor and waits five seconds before playing again");
        }
        Landing restored;
        for (int i = 0; i < 36; ++i)
            check (restored.advance (in, .025).y == floor.y && restored.pose.activity == Activity::idle
                   && ! restored.droppingOrLanded(), "restored residents start standing on the floor");
        Landing floorDrop;
        floorDrop.dropAt (floor);
        check (floorDrop.advance (in, .025) == floor && floorDrop.pose.activity == Activity::land,
               "drop on floor goes straight to landing");
        floorDrop.dropAt (floor + Pt (0, 14));
        check (floorDrop.advance (in, .025) == floor && floorDrop.pose.activity == Activity::land,
               "a low grip cannot push the landed sprite through the floor");
        // A held spectrogram and an active speaker must still let go of
        // the pet. Check the same standing pause before any room action.
        Landing high;
        auto active = in;
        active.hasAudio = true;
        active.hold = room == 0;
        high.dropAt ({release.x, 70});
        int landed = -1;
        for (int i = 0; i < 96; ++i)
        {
            const auto at = high.advance (active, .025);
            if (high.pose.activity == Activity::land && landed < 0) landed = i;
            if (landed < 0) check (high.pose.activity == Activity::fall, "gravity has priority over the instrument");
            else if (i < landed + 52)
            {
                check (at == floor, "stay on the floor through recovery");
                if (i < landed + 39) check (high.pose.activity == Activity::land, "stay down for a full cel");
                if (i > landed + 41) check (high.pose.activity == Activity::idle, "visible upright pause on the floor");
            }
            if (room == 2 && i >= 92)
                check (high.pose.activity == Activity::drum && at == floor, "speaker kit opens on the floor");
        }
        check (landed > 0 && landed < 38, "all rooms reach the floor");
        if (room == 0) check (high.frozen, "HOLD freezes only after landing");
        if (room == 2)
        {
            check (firstHand == 0 && strokes >= 5 && strokes <= 7, "strong channel starts alternating strokes");
            check (sim.bounces() > preMusicHits && sim.pose.activity != Activity::drum, "resume silent play");
            std::printf ("kit at %d,%d strokes %d silent contacts %d -> %d\n",
                         kitFeet.x, kitFeet.y, strokes, preMusicHits, sim.bounces());
        }
        in.bounds = {17, 32, 321, 200};
        auto resized = sim.advance (in, .015);
        check (in.bounds.contains (resized), "resize keeps feet in room");
        in.bounds = {0, 0, 550, 282};
    }
}


// Feed instrument snapshots and render actual module surfaces. Only the
// test process owns these components. No audio device or OS peer is used.
void checkInstruments (GinjiArt& art)
{
    VirtuPetModule pet (true);
    pet.restorePersistentState ("Ginjirotchi", 85.f, 100.f);
    check (pet.getDesktopScale() == 1 && ! pet.getPeer(), "native pet starts at 1x offscreen");
    const auto falling = pet.petJamDropFrame (false);
    const auto landed = pet.petJamDropFrame (true);
    check (falling.isValid() && landed.isValid() && falling != landed, "distinct native fall and landing cels");
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000., 512);
    auto snapshot = std::make_unique<AnalyserHub::FrameSnapshot>();
    auto& f = *snapshot;
    f.activeMask = ~0u;
    f.dtSec = 1.f / 40.f;
    const bool movie = shots != File() && SystemStats::getEnvironmentVariable ("Y2K_ROOM_FRAMES", {}) == "1";
    int index = 0;
    for (int room : {0, 2, 1})
    {
        std::unique_ptr<ModulePanel> panel;
        if (room == 0)
        {
            auto sp = std::make_unique<SpectrogramModule> (*hub);
            sp->setScrollSpeed (195.f);
            panel = std::move (sp);
        }
        else if (room == 2) panel = std::make_unique<StereoSpeakersModule> (*hub);
        else panel = std::make_unique<VuMeterModule> (*hub);
        panel->setBounds (0, 0, 576, 320);
        panel->setVisible (true);
        auto& listener = dynamic_cast<AnalyserHub::FrameListener&> (*panel);
        Landing motion;
        const Pt released {413, 228};
        motion.dropAt (released);
        int minX = 999, maxX = 0, maxJump = 0;
        auto prev = released;
        const int scale = pet.getDesktopScale();
        int jumpStart = -1, jumps = 0, rideStart = -1, kitStart = -1, strokes = 0, lastHand = -1;
        int starCount = 0, farthest = 0, maxStride = 0, landStart = -1;
        Pt kitFeet;
        for (int i = -136; i < 400; ++i)
        {
            // Sustain real waveform input across the entire VU drop and wait.
            const bool signal = room != 2 || i >= 160;
            f.tickCount = (uint64_t) (i + 137);
            f.timeSec = f.tickCount / 40.;
            f.oscTotalSamples = f.tickCount * 1200u;
            const auto t = (float) f.timeSec;
            const float l = signal ? -16.f + 10.f * std::sin (4.f * t) : -100.f;
            const float r = signal ? -16.f - 10.f * std::sin (4.f * t) : -100.f;
            f.loudness.rmsL = f.dynamics.rmsL = l;
            f.loudness.rmsR = f.dynamics.rmsR = r;
            f.loudness.truePeakL = f.dynamics.peakL = l + 4;
            f.loudness.truePeakR = f.dynamics.peakR = r + 4;
            const auto amp = .15f + .12f * std::sin (t * 4.f);
            for (int k = 0; k < AnalyserHub::oscilloscopeBufferSize; ++k)
            {
                f.oscL[(size_t) k] = signal ? amp * std::sin (.012f * k + t) : 0.f;
                f.oscR[(size_t) k] = signal ? (.31f - amp) * std::cos (.016f * k + t) : 0.f;
            }
            for (int k = 0; k < AnalyserHub::spectrumBins; ++k)
            {
                const float u = std::log (1.f + k);
                const auto v = -62.f + 13.f * std::cos (u * 10.3f + std::sin (t * 3.f))
                                      + 15.f * std::sin (u * 2.8f - t * 3.f) + 9.f * std::cos (k * .14f + t * 9.f)
                                      + (i % 19 == 0 ? 16.f : 0.f);
                f.spectrumMag[(size_t) k] = signal ? v : -100.f;
                f.spectrumData[(size_t) k] = signal ? jlimit (0.f, 1.f, (v + 90.f) / 90.f) : 0.f;
            }
            // The waterfall reads the history buffer, not the FFT display
            // values. Inject a silent-to-the-user swept calibration signal.
            if (room == 0)
            {
                std::array<float, 400> probe {};
                for (int block = 0; block < 3; ++block)
                {
                    for (int n = 0; n < 400; ++n)
                    {
                        const double sec = (i + 136 + (block * 400 + n) / 1200.) / 40.;
                        const double sweep = 6.2831853 * (290. * sec + 41. * std::sin (sec * 4.5));
                        probe[(size_t) n] = (float) (.065 * std::sin (sweep) + .017 * std::sin (sweep * 4.2)
                                               + .009 * std::cos (sweep * 9.1) + .005 * std::sin (sweep * 22.7));
                    }
                    hub->pushStereo (probe.data(), probe.data(), (int) probe.size(), 1);
                }
            }
            listener.onFrame (f);
            if (i < 0) continue;
            Image img;
            const bool capture = movie && i % 2 == 0;
            if (! i || capture) img = render (*panel); // Populate real dial geometry before the drop.
            const auto last = motion.pose.activity;
            const auto feet = motion.locate (*panel, scale, .025, signal);
            if (! i) check (feet == released, "instrument exact starting location");
            minX = jmin (minX, feet.x);
            maxX = jmax (maxX, feet.x);
            maxJump = jmax (maxJump, roundToInt (feet.getDistanceFrom (prev)));
            const auto action = motion.pose.activity;
            if (room == 0)
            {
                if (action == Activity::notice && last != action)
                {
                    ++starCount;
                    farthest = jmax (farthest, std::abs (motion.starPosition().x - feet.x));
                }
                if (action == Activity::walk) maxStride = jmax (maxStride, std::abs (feet.x - prev.x));
                check (action != Activity::run, "live spectrogram never sprints");
            }
            if (motion.droppingOrLanded() && action == Activity::land && landStart < 0)
            {
                landStart = i;
                check (last == Activity::fall, "drop changes directly to the original landing pose");
                check (feet == Pt (released.x, Landing::floorBounds (*panel).getBottom() - 2 * scale),
                       "native landing is on the module floor");
            }
            if (i == 4)
                check (action == Activity::fall && feet.y > released.y, "fall underway within 100ms");
            prev = feet;
            if (action == Activity::jump && action != last)
            {
                ++jumps;
                if (jumpStart < 0) jumpStart = i;
            }
            if (room == 1 && action == Activity::balance && rideStart < 0)
            {
                rideStart = i;
                Point<float> tip;
                bool bar = false;
                const auto& vu = static_cast<const VuMeterModule&> (*panel);
                check (last == Activity::jump && vu.petJamContact (tip, bar)
                       && feet.getDistanceFrom (tip.roundToInt()) <= 2, "land directly on real dial tip");
            }
            if (room == 2 && action == Activity::drum)
            {
                if (kitStart < 0) { kitStart = i; kitFeet = feet; }
                check (signal && feet == kitFeet, "live kit stays put during stereo audio");
                const int hand = motion.pose.drum[0] == 2 ? 0 : 1;
                if (hand != lastHand) { ++strokes; lastHand = hand; }
            }
            if (room == 2 && i >= 205) check (action == Activity::drum, "music keeps the kit out");
            String still;
            if (room == 0 && jumpStart >= 0 && i == jumpStart + 15) still = "room-0";
            if (room == 2 && i == 100) still = "room-2-play";
            if (room == 2 && kitStart >= 0 && i == kitStart + 8) still = "room-2";
            if (room == 2 && kitStart >= 0 && i == kitStart + 48) still = "room-2-alt";
            if (i == 2) still = "room-" + String (room) + "-fall";
            if (landStart >= 0 && i == landStart + 10) still = "room-" + String (room) + "-land";
            if (landStart >= 0 && i == landStart + 45) still = "room-" + String (room) + "-stand";
            if (room == 1 && jumpStart >= 0 && i == jumpStart + 20) still = "room-1-jump";
            if (room == 1 && i == 280) still = "room-1";
            if (! capture && still.isEmpty()) continue;
            if (img.isNull()) img = render (*panel);
            art.setMotion (motion);
            {
                Graphics g (img);
                motion.paintOverlay (g, scale);
                const bool drop = motion.droppingOrLanded();
                const auto cel = drop ? (action == Activity::land ? landed : falling) : Image();
                const auto sprite = art.frame (cel, drop ? -1 : room, 0, 0.f, t,
                                               room == 0 ? 1 : room == 1 ? 2 : 4, false, 0);
                drawSprite (g, sprite, feet, scale);
            }
            if (capture) save (img, "frame" + String (index++).paddedLeft ('0', 4));
            if (still.isNotEmpty()) save (img, still);
        }
        std::printf ("instrument %d: range %d..%d max delta %d caught %d bounced %d jumps %d "
                     "first jump %.2fs mounted %.2fs kit %.2fs strokes %d\n",
                     room, minX, maxX, maxJump, motion.catches(), motion.bounces(), jumps,
                     jumpStart / 40., rideStart / 40., kitStart / 40., strokes);
        check (minX != maxX && maxJump < 60 && ! panel->getPeer(), "live panel motion");
        if (room == 0)
        {
            check (landStart > 0 && landStart < 40 && jumpStart > landStart + 40,
                   "spectrogram falls, lands, stands and chases in order");
            check (starCount > 0 && farthest <= 48 && maxStride > 0 && maxStride <= 4
                   && motion.catches() > 0, "short walk to nearby spectrogram star");
            std::printf ("live 1x stars %d, max horizontal distance %d, max walking step %d\n",
                         starCount, farthest, maxStride);
        }
        if (room == 1) check (landStart > 0 && landStart < 40 && jumps == 1
                              && jumpStart >= 200 && jumpStart <= 202 && rideStart >= 240 && rideStart <= 243
                              && motion.pose.activity == Activity::balance, "single VU jump after five seconds of sound");
        if (room == 2) check (motion.bounces() >= 1 && jumpStart < 160 && kitStart >= 160
                              && kitStart <= 205 && strokes >= 5 && strokes <= 6, "quiet bounce then slow kit");
        if (room == 1)
        {
            panel->setParamValue ("meterType", 1);
            Landing bars;
            auto plate = render (*panel);
            const auto ground = Landing::floorBounds (*panel).getBottom() - 2 * scale;
            bars.dropAt ({315, 96});
            Pt settled;
            int impacts = 0;
            for (int i = 0; i < 96; ++i)
            {
                settled = bars.locate (*panel, scale, .025, true);
                if (bars.pose.activity == Activity::land) ++impacts;
                if (impacts > 0) check (settled.y == ground, "linear VU keeps the same floor");
                if (impacts == 8 && bars.pose.activity == Activity::land)
                {
                    Graphics g (plate);
                    drawSprite (g, landed, settled, scale);
                    save (plate, "vu-bar-land");
                }
            }
            check (impacts >= 39 && impacts <= 41 && settled.y == ground, "linear VU lands before playing");
            bool guarding = false;
            for (int i = 0; i < 360; ++i)
            {
                const auto here = bars.locate (*panel, scale, .025, true);
                if (here.y != ground || bars.pose.activity == Activity::jump) break;
                if (bars.pose.play == Play::traffic && bars.pose.propFrame > 0)
                {
                    guarding = true;
                    break;
                }
            }
            check (guarding, "linear VU guards the level on foot");
            panel->setParamValue ("meterType", 0);
            render (*panel);
            bars.locate (*panel, scale, .025, true);
            check (bars.pose.play != Play::traffic, "switching to a dial releases the bar guard");
        }
    }
    if (movie) check (index == 600, "three ten-second clips at 20 fps");
}

// A cached dial must completely cover the backing canvas at every edge.
// Moving an odd logical pixel at 150% used to reveal a strip below the title.
#include "r11_rooms.h"
#include "r12_contact.h"
#include "r14_scatter.h"
#include "r14_ladder.h"
#include "r14_desk.h"
#include "r14_score.h"
#include "r14_woven.h"
#include "r14_meter.h"
#include "r15_readout.h"
#include "r15_card.h"
#include "r16_classics.h"
#include "r16_instruments.h"
#include "r16_visuals.h"
#include "r16_devices.h"
#include "r12_listening.h"

void checkVuEdges()
{
    const auto originalTheme = PinkXP::getCurrentThemeId();
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000., 512);
    VuMeterModule vu (*hub);
    vu.setBounds (422, 247, 392, 232);
    vu.setVisible (true);
    vu.setParamValue ("meterType", 0);
    int tested = 0, leaks = 0;
    for (float dpi : { 1.f, 1.25f, 1.5f, 1.75f, 2.f })
        for (int offset = 0; offset < 4; ++offset)
        {
            const auto renderOn = [&] (Colour colour)
            {
                Image img (Image::ARGB, 800, 480, true, SoftwareImageType());
                Graphics g (img);
                g.fillAll (colour);
                g.addTransform (AffineTransform::translation ((float) offset, (float) offset).scaled (dpi));
                vu.paintEntireComponent (g, true);
                return img;
            };
            const auto a = renderOn (Colours::magenta), b = renderOn (Colours::green);
            const auto edges = (vu.getContentBounds() + Pt (offset, offset)).toFloat() * dpi;
            const int x = (int) edges.getX(), y = (int) edges.getY();
            const int right = (int) edges.getRight(), bottom = (int) edges.getBottom();
            const int width = right - x - 16, height = bottom - y - 16;
            if (changedPixels (a, b, { x + 8, y - 1, width, 3 })
                || changedPixels (a, b, { x + 8, bottom - 1, width, 3 })
                || changedPixels (a, b, { x - 1, y + 8, 3, height })
                || changedPixels (a, b, { right - 1, y + 8, 3, height })) ++leaks;
            ++tested;
            if (offset == 1 && dpi == 1.5f)
                save (renderOn (Colours::black).getClippedImage ({ 1, 1, 590, 350 }), "vu-150");
        }
    std::printf ("VU edge leaks %d/%d\n", leaks, tested);
    check (tested == 20 && ! leaks, "cached VU covers all edges at fractional scale");
    PinkXP::applyTheme (originalTheme);
}

void checkStoragePersistence()
{
    VirtuPetModule egg;
    egg.setSize (208, 204);
    egg.setPetStored (true);
    const auto before = egg.saveModuleSpecificState();
    check (egg.isInEggPhase() && before.hasProperty ("eggPhase"), "egg saves its actual phase");
    VirtuPetModule restored (true);
    restored.restoreModuleSpecificState (before);
    restored.setSimulationPaused (true);
    restored.setSimulationPaused (false);
    for (int n = 0; n < 90; ++n)
    {
        restored.setSignalLevel01 (1.f);
        restored.stepTickForTest();
    }
    const auto after = restored.saveModuleSpecificState();
    check (restored.isPetStored() && restored.isInEggPhase() && ! restored.isSimulationTimerRunningForTest()
           && restored.getRoleName() == egg.getRoleName() && restored.getPetIdentity() == egg.getPetIdentity()
           && before["eggStyleId"] == after["eggStyleId"] && before["companionSeconds"] == after["companionSeconds"],
           "stored egg survives restart, fullscreen and audio without advancing");
    restored.setPetStored (false);
    check (restored.isSimulationTimerRunningForTest(), "egg resumes at retrieval");
    VirtuPetModule grown (true);
    grown.restorePersistentState ("Ginjirotchi", 68.f, 91.f);
    grown.setDesktopScale (2);
    grown.setPetStored (true);
    const auto state = grown.saveModuleSpecificState();
    VirtuPetModule other (true);
    other.restoreModuleSpecificState (state);
    check (other.isPetStored() && ! other.isInEggPhase() && other.getPetIdentity() == grown.getPetIdentity()
           && other.getDesktopScale() == 2 && other.getRoleName() == grown.getRoleName()
           && other.getIntimacyLevel() == grown.getIntimacyLevel(), "stored pet restores the same individual");
    Component ws, anchor;
    ws.setBounds (0, 0, 600, 380);
    ws.setVisible (true);
    anchor.setBounds (265, 348, 80, 26);
    ws.addAndMakeVisible (anchor);
    PetStorage rack;
    std::vector<PetStorage::Entry> items;
    for (int i = 0; i < 7; ++i)
        items.push_back ({ String (200 + i), String (i + 1), grown.getRoleName(), "",
                           i == 0 ? egg.petJamOriginal() : grown.petJamOriginal(), i + 1, i % 2 == 0, i == 0 });
    rack.open (ws, anchor, items);
    save (render (rack), "storage-page");
    String selected;
    rack.onToggle = [&] (String id) { selected = id; };
    rack.keyPressed (KeyPress (KeyPress::pageDownKey));
    const auto pos = rack.actionBoundsForTest (5).getCentre();
    rack.mouseDown (eventFor (rack, pos, true, pos));
    rack.mouseUp (eventFor (rack, pos, false, pos));
    check (selected == "205", "second page selects exactly its first pet");
    rack.keyPressed (KeyPress (KeyPress::escapeKey));
    check (! rack.isVisible(), "escape closes storage without changing any pet");
}

void checkTable (GinjiArt& art)
{
    OrbitPinball table;
    table.setSize (table.sceneWidth, table.sceneHeight);
    int closes = 0, credits = 0;
    table.coins = 21;
    table.onClose = [&] { ++closes; };
    table.onFinish = [&] (int) { ++credits; };
    table.pilotFrame = [&] (PilotPose pose)
    {
        return art.pilot (pose, 1, 0.65);
    };
    table.onTestFrame = [&] (String label)
    {
        const auto picture=render(table);
        if(label=="delivery-step2")
        {
            // Fading dust or shadow ink must never bleed into the pilot.
            int solid=0;
            for(int y=815;y<878;++y)
                for(int x=514;x<=553;++x)
                {
                    const auto c=picture.getPixelAt(x,y);
                    if(std::min({c.getRed(),c.getGreen(),c.getBlue()})>=235) ++solid;
                }
            check(solid>=40,"pinball delivery pilot stays opaque");
        }
        save(picture,"orbit-"+label);
    };
    const auto result = table.selfTest();
    std::printf ("%s\n", result.toRawUTF8());
    check (result.startsWith ("PASS") && ! credits, "pinball physics and score");
    table.keyPressed (KeyPress (KeyPress::escapeKey));
    check (closes == 1 && ! table.getPeer(), "pinball closes without desktop");
    TemporaryFile file (".json");
    PetWallet wallet (file.getFile());
    check (! wallet.pinballReward (0) && wallet.pinballReward (15000) == 8, "pinball rewards");
    check (wallet.wear (1) == PetWallet::Result::bought && PetWallet (file.getFile()).equipped() == 1,
           "pinball reward reaches wardrobe");
}

}
#include "r15_monitor.h"
#include "r17_visits.h"
#include "r17_catalog.h"
#include "r22_room_eggs.h"
#include "r21_arrivals.h"
namespace
{
void checkPinballPilots()
{
    constexpr PilotPose cues[] {PilotPose::seated,PilotPose::jumpLeft,PilotPose::crouch,
        PilotPose::stand,PilotPose::stepA,PilotPose::stepB,PilotPose::jumpRight,PilotPose::cheer};
    GinjiArt art;
    int checked=0;
    for(int outfit=0;outfit<=5;++outfit)
    {
        Image sheet(Image::ARGB,640,800,true,SoftwareImageType());
        Graphics g(sheet);
        g.fillAll(Colour(0xff161326));
        int row=0;
        for(const auto* role:book17::roles)
        {
            art.setRole(role);
            int col=0;
            for(auto cue:cues)
            {
                const auto sprite=art.pilot(cue,outfit,.65);
                RectangleList<int> ink;
                if(sprite.isValid()) sprite.createSolidAreaMask(ink,.2f);
                const auto shape=ink.getBounds();
                check(sprite.getWidth()==40 && sprite.getHeight()==40 && !shape.isEmpty(),
                      "pinball missing species or outfit");
                if(!shape.isEmpty())
                {
                    const auto k=std::min(76.f/shape.getWidth(),53.f/shape.getHeight());
                    check(roundToInt(k*shape.getHeight())>=29,"pinball carry silhouette too short");
                    ++checked;
                }
                g.drawImageAt(sprite,80*col+20,row*40);
                ++col;
            }
            ++row;
        }
        save(sheet,"orbit-cast-"+String(outfit));
    }
    std::printf("R32 pilots %d valid cels across 20 species, six outfits and eight poses\n",checked);
    check(checked==960,"pinball complete pilot roster");
}
}
int main()
{
    if (! y2k::profile::isQa()) return 2;
    y2k::test::ScopedTestGui gui;
    if (juce::SystemStats::getEnvironmentVariable ("Y2K_R17_EXPORT", {}).isNotEmpty())
    {
        runR17Catalog();
        return failures ? 1 : 0;
    }
    auto output = juce::SystemStats::getEnvironmentVariable ("Y2K_ROOM_SHOTS", {});
    if (output.isNotEmpty())
    {
        shots = juce::File (output);
        if (shots.createDirectory().failed()) return 3;
    }
    if (juce::SystemStats::getEnvironmentVariable ("Y2K_R17_VISITS", {}) == "1")
    {
        checkVisits17();
        return failures ? 1 : 0;
    }
    GinjiArt art;
    if (juce::SystemStats::getEnvironmentVariable ("Y2K_ROOM_MUSIC", {}) == "1")
    {
        checkRealListening (art);
        return failures ? 1 : 0;
    }
    checkArrivals21();
    checkSprint21();
    simulateRooms (art);
    checkPetStage();
    checkHousehold();
    {
        struct Draw
        {
            int calls = 0;
            int nextInt (int n)
            {
                check (n == 10, "R20 uses ten equiprobable values");
                return calls++ % n;
            }
        } random;
        RoomSpeech voice;
        int hits = 0;
        for (unsigned action = 1; action <= 1000; ++action)
            for (int frame = 0; frame < 120; ++frame)
                hits += voice.draw (action, random);
        check (random.calls == 1000 && hits == 100, "R20 one draw per action including misses");
        juce::Random production (32795);
        RoomSpeech trial;
        int spoken = 0;
        for (unsigned action = 1; action <= 100000; ++action)
            spoken += trial.draw (action, production);
        std::printf ("R20 JUCE seeded random draws %d/100000\n", spoken);
        check (spoken > 9600 && spoken < 10400, "R20 production draws near ten percent");
        for (const auto& group : roomLines)
        {
            std::set<std::string_view> zh, en;
            for (int i = 0; i < 5; ++i)
            {
                check (*group.zh[i] && *group.en[i], "R20 a line exists in each language");
                zh.emplace (group.zh[i]);
                en.emplace (group.en[i]);
            }
            check (zh.size() == 5 && en.size() == 5 && choicesFor (group.zh[0]) == &group,
                   "R20 five different versions of each dialogue");
        }
        juce::Random sample (12345);
        Landing athlete;
        athlete.pose.play = Play::traffic;
        athlete.pose.propFrame = 1;
        athlete.pose.live = true;
        std::set<std::string_view> variants;
        std::string_view prev;
        for (int i = 0; i < 100; ++i)
        {
            const auto* phrase = voice.pick (1, athlete, sample, true);
            check (phrase && prev != phrase, "R20 no immediate repetition");
            prev = phrase ? phrase : "";
            variants.emplace (prev);
        }
        check (variants.size() == 5, "R20 all five lines reachable");
        std::printf ("R20 %zu groups x 5 x 2 languages, draws %d hits %d over 120000 frames\n",
                     std::size (roomLines), random.calls, hits);
    }
    checkStoragePersistence();
    checkTable (art);
    checkPinballPilots();
    checkInstruments (art);
    checkNewRooms (art);
    checkTraceRooms (art);
    checkScatterRooms (art);
    checkLadderRooms (art);
    checkDeskRooms (art);
    checkDeviceZones (art);
    checkScoreZones (art);
    checkMeterRooms (art);
    checkReadout15 (art);
    checkCard15 (art);
    checkClassics16 (art);
    checkInstruments16 (art);
    checkVisuals16 (art);
    checkDevices16 (art);
    checkMonitor15 (art);
    checkVuEdges();
    std::printf ("Room test: %s (%d errors)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
