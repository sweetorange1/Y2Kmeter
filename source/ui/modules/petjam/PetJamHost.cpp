#include "PetJamHost.h"
#include "GinjiArt.h"
#include "PetRoomMotion.h"
#include "RoomSpeech.h"
#include "DeviceProbe.h"
#include "PetShop.h"
#include "OrbitPinball.h"
#include "PetWallet.h"
#include "../VirtuPetModule.h"
#include "PetStorage.h"
#include "source/i18n/Localisation.h"
#include "../WinampModule.h"
#include "../../../PetJamProfile.h"
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace y2k::petjam
{
namespace
{
using Box = juce::Rectangle<int>;
using Point = juce::Point<int>;
template <typename T> using Safe = juce::Component::SafePointer<T>;
constexpr ModuleType rooms[] { ModuleType::spectrogram, ModuleType::vuMeter, ModuleType::stereoSpeakers };
double now() { return juce::Time::getMillisecondCounterHiRes() / 1000.; }
int roomIndex (ModulePanel* p)
{
    for (int i = 0; i < 3; ++i)
        if (p && p->getModuleType() == rooms[i]) return i;
    return p && p->getModuleType() != ModuleType::virtuPet ? 3 : -1;
}
juce::File previousFile (const juce::String& name)
{
    const auto root = profile::appDataRoot();
    const auto r21 = root.getSiblingFile ("Y2Kmeter_Rooms_R21").getChildFile (name);
    if (r21.existsAsFile()) return r21;
    const auto r20 = root.getSiblingFile ("Y2Kmeter_Rooms_R20").getChildFile (name);
    if (r20.existsAsFile()) return r20;
    const auto r19 = root.getSiblingFile ("Y2Kmeter_Rooms_R19").getChildFile (name);
    if (r19.existsAsFile()) return r19;
    const auto r18 = root.getSiblingFile ("Y2Kmeter_Rooms_R18").getChildFile (name);
    if (r18.existsAsFile()) return r18;
    const auto r17 = root.getSiblingFile ("Y2Kmeter_Rooms_R17").getChildFile (name);
    if (r17.existsAsFile()) return r17;
    const auto r16 = root.getSiblingFile ("Y2Kmeter_Rooms_R16").getChildFile (name);
    if (r16.existsAsFile()) return r16;
    const auto r15 = root.getSiblingFile ("Y2Kmeter_Rooms_R15").getChildFile (name);
    if (r15.existsAsFile()) return r15;
    const auto r14 = root.getSiblingFile ("Y2Kmeter_Rooms_R14").getChildFile (name);
    if (r14.existsAsFile()) return r14;
    const auto r13 = root.getSiblingFile ("Y2Kmeter_Rooms_R13").getChildFile (name);
    if (r13.existsAsFile()) return r13;
    const auto r12 = root.getSiblingFile ("Y2Kmeter_Rooms_R12").getChildFile (name);
    if (r12.existsAsFile()) return r12;
    const auto r11 = root.getSiblingFile ("Y2Kmeter_Rooms_R11").getChildFile (name);
    if (r11.existsAsFile()) return r11;
    const auto r10 = root.getSiblingFile ("Y2Kmeter_Rooms_R10").getChildFile (name);
    if (r10.existsAsFile()) return r10;
    const auto r9 = root.getSiblingFile ("Y2Kmeter_Rooms_R9").getChildFile (name);
    if (r9.existsAsFile()) return r9;
    const auto r8 = root.getSiblingFile ("Y2Kmeter_Rooms_R8").getChildFile (name);
    if (r8.existsAsFile()) return r8;
    const auto current = root.getSiblingFile ("Y2Kmeter_Rooms_R7").getChildFile (name);
    if (current.existsAsFile()) return current;
    const auto latest = root.getSiblingFile ("Y2Kmeter_Rooms_R6").getChildFile (name);
    if (latest.existsAsFile()) return latest;
    const auto last = root.getSiblingFile ("Y2Kmeter_Rooms_R5").getChildFile (name);
    return last.existsAsFile() ? last : root.getSiblingFile ("Y2Kmeter_PetJam_R4").getChildFile (name);
}

juce::File walletPath (const juce::File& root)
{
    const auto file = root.getChildFile ("pet-wallet.json");
    // A new preview gets a snapshot, never a live reference to the old save.
    if (! profile::isQa() && ! file.existsAsFile())
    {
        const auto old = previousFile (file.getFileName());
        if (old.existsAsFile() && root.createDirectory().wasOk())
        {
            juce::TemporaryFile tmp (file);
            if (old.copyFileTo (tmp.getFile())) tmp.overwriteTargetFileWithTemporary();
        }
    }
    return file;
}

// A room and its pets share a single peer and clipping hierarchy. Keep
// capture here until mouseUp, even after the dragged pet has left the panel.
struct RoomOverlay final : juce::Component
{
    explicit RoomOverlay (const Landing& m) : motion (m)
    {
        setInterceptsMouseClicks (true, false);
        getProperties().set ("petjam.roomInput", true);
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        setAccessible (false);
    }
    void attach (ModulePanel* panel)
    {
        auto* parent = DeviceProbe::overlayParent (panel);
        if (parent == getParentComponent())
        {
            if (parent) setBounds (parent->getLocalArea (panel, panel->getLocalBounds()));
            return;
        }
        if (auto* prev = getParentComponent()) prev->removeChildComponent (this);
        stage = {};
        effects = {};
        if (parent)
        {
            // Keep all drawing and hit testing in the panel coordinate system.
            setBounds (parent->getLocalArea (panel, panel->getLocalBounds()));
            parent->addAndMakeVisible (*this);
        }
    }
    bool canDraw() const
    {
        return pet && pet->isPetRoomResident() && ! pet->petJamDragging() && ! pet->petRoomHidden();
    }
    void syncStage()
    {
        // Feeding, sleep and dragging can skip follow() entirely. Retire
        // the previous prop region even on a static panel in those frames.
        const bool draw = canDraw();
        const auto fx = draw && ! pet->petJamUsesNativeAction() ? motion.overlayBounds (scale) : Box();
        if (effects != fx && ! effects.isEmpty()) repaint (effects);
        effects = fx;
        if (! effects.isEmpty()) repaint (effects);

        const auto next = draw ? pet->getLocalBounds() + getLocalPoint (nullptr, pet->petStageOrigin()) : Box();
        if (next != stage && ! stage.isEmpty()) repaint (stage);
        stage = next;
        if (! stage.isEmpty()) repaint (stage);
    }
    void paint (juce::Graphics& g) override
    {
        if (! canDraw()) return;
        if (! pet->petJamUsesNativeAction())
        {
            juce::Image silhouette;
            if (pet->petJamFrame && (motion.pose.play == Play::mirror || motion.pose.play == Play::prism))
                silhouette = pet->petJamFrame (pet->petJamOriginal());
            motion.paintOverlay (g, scale, silhouette);
        }
        {
            juce::Graphics::ScopedSaveState clip (g);
            if (g.reduceClipRegion (stage))
            {
                g.setOrigin (stage.getPosition());
                pet->paintEntireComponent (g, true);
            }
        }
        // A loose prop may cross the sprite, but stays below its pinned HUD
        // and never participates in the pet's alpha hit test.
        if (! pet->petJamUsesNativeAction()) motion.paintForeground (g);
    }
    bool hitTest (int x, int y) override
    {
        return canDraw() && stage.contains (x, y)
            && pet->hitTestDesktopPixel (Point (x, y) - stage.getPosition());
    }
    void mouseEnter (const juce::MouseEvent& e) override { mouseMove (e); }
    void mouseMove (const juce::MouseEvent& e) override
    {
        if (pet) pet->mouseMove (e.getEventRelativeTo (pet.getComponent()));
    }
    void mouseExit (const juce::MouseEvent& e) override
    {
        if (pet) pet->mouseExit (e.getEventRelativeTo (pet.getComponent()));
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (pet) pet->mouseDown (e.getEventRelativeTo (pet.getComponent()));
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! pet) return;
        pet->mouseDrag (e.getEventRelativeTo (pet.getComponent()));
        if (pet && pet->petJamDragging() && pet->isPetRoomResident())
        {
            pet->setPetRoomSurface (nullptr);
            repaint();
        }
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (pet) pet->mouseUp (e.getEventRelativeTo (pet.getComponent()));
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (pet) pet->mouseWheelMove (e.getEventRelativeTo (pet.getComponent()), w);
    }
    const Landing& motion;
    Safe<VirtuPetModule> pet;
    Box stage, effects;
    int scale = 1;
};
}

std::unique_ptr<ModulePanel> PetJamHost::createPet()
{
    // New arrivals use the native shell and independent species lottery.
    // Layout loading may defer decoding and supply an existing pet instead.
    auto pet = std::make_unique<VirtuPetModule>();
    pet->setDesktopScale (1);
    return pet;
}

struct PetJamHost::Session final : private juce::Timer
{
    ModuleWorkspace& workspace;
    FindPanels panels;
    MakePanel make;
    // Stored by address: callbacks and each overlay refer to one stable resident
    // even when a floating window is re-ordered or another pet is removed.
    struct Resident
    {
        Safe<VirtuPetModule> pet;
        Safe<ModulePanel> room;
        juce::String roomId;
        Landing landing;
        RoomSpeech speech;
        RoomOverlay overlay { landing };
        GinjiArt art;
        int active = -1, seat = 0, outfit = 0;
        int dropHeight = -1;
        int roomType = -1;
        bool suspended = false, togglePending = false, hatchDrop = false;
        double wetUntil = 0;
    };
    std::vector<std::unique_ptr<Resident>> residents;
    const bool offscreen;
    const juce::File prefs;
    PetWallet wallet;
    double activeSeconds, retryAfter = 0, lastTick = 0;
    juce::var homes;
    std::unique_ptr<PetShop> shop;
    std::unique_ptr<OrbitPinball> pinball;
    PetStorage storage;
    bool storageDirty = false;
    juce::Random dialogueRandom; // Never consume a movement or reward roll.
    Resident* owner = nullptr;
    Resident* requested = nullptr;
    bool wantPinball = false, closePending = false, boot = true;
    bool dialogOpen() const { return shop || pinball; }

    Session (ModuleWorkspace& ws, FindPanels list, MakePanel create, const juce::File& root, bool testing)
        : workspace (ws), panels (std::move (list)), make (std::move (create)), offscreen (testing),
          prefs (root.getChildFile ("pet-room.json")), wallet (walletPath (root)),
          activeSeconds (wallet.seconds()), homes (juce::JSON::parse (prefs))
    {
        if (! offscreen)
        {
            if (! prefs.existsAsFile() && ! profile::isQa())
                homes = juce::JSON::parse (previousFile (prefs.getFileName()));
            startTimerHz (30);
        }
    }
    ~Session() override
    {
        stopTimer();
        storage.close();
        saveProgress();
        closeDialog();
        for (auto& r : residents) detach (*r);
    }

    bool usable (ModulePanel* panel) const
    {
        if (! panel || ! panel->isVisible()) return false;
        const auto* peer = panel->getPeer();
        return offscreen ? ! peer : panel->isShowing() && peer && ! peer->isMinimised();
    }
    ModulePanel* find (ModuleType type) const
    {
        for (auto* m : panels()) if (m && m->getModuleType() == type) return m;
        return nullptr;
    }
    void starterLayout()
    {
        auto r = workspace.getCanvasArea().reduced (6);
        if (r.getWidth() < 300 || r.getHeight() < 140) return;
        workspace.clearAllModules();
        const int w = juce::jmin (413, juce::roundToInt (r.getHeight() * .797), juce::roundToInt (r.getWidth() * .36));
        const auto left = r.removeFromLeft (w);
        r.removeFromLeft (6);
        if (auto p = make (ModuleType::winampPlayer))
        {
            if (auto* wa = dynamic_cast<WinampModule*> (p.get()))
            {
                wa->setDockedInLayout (true);
                wa->resetToBuiltInDefaultSkinForLayoutPreset (left);
            }
            p->setTopLeftPosition (left.getPosition());
            workspace.addModule (std::move (p), false);
        }
        auto top = r.removeFromTop ((r.getHeight() - 6) / 2);
        r.removeFromTop (6);
        auto meter = r.removeFromLeft ((r.getWidth() - 6) / 2);
        r.removeFromLeft (6);
        const Box slots[] { top, meter, r };
        for (int i = 0; i < 3; ++i)
            if (auto panel = make (rooms[i]))
            {
                if (i == 1) panel->setParamValue ("meterType", 0);
                panel->setBounds (slots[i]);
                workspace.addModule (std::move (panel), false);
            }
        workspace.finishArrangementChange();
        if (! find (ModuleType::virtuPet)) workspace.addModuleByType (ModuleType::virtuPet);
    }

    // Keep the storage list in a stable order. Reordering windows must never
    // redirect the user's action to a different member of the same species.
    std::vector<PetStorage::Entry> storageItems()
    {
        std::vector<PetStorage::Entry> items;
        const bool zh = y2k::i18n::getCurrentLanguageCode().startsWith ("zh");
        for (const auto& item : residents)
        {
            auto& r = *item;
            auto* p = r.pet.getComponent();
            if (! p) continue;
            auto frame = p->petJamOriginal();
            const bool egg = p->isInEggPhase();
            if (! egg) frame = r.art.frame (frame, -1, 0, 0, now(), r.outfit, false, 0);
            const auto title = egg ? (zh ? juce::String::fromUTF8 ("精灵蛋") : juce::String ("Egg"))
                                   : p->getRoleName();
            auto place = zh ? juce::String::fromUTF8 ("桌面") : juce::String ("Desktop");
            if (r.room) place = y2k::tr (getModuleDisplayName (r.room->getModuleType()));
            items.push_back ({ p->getPetIdentity(), p->getModuleId(), title, place,
                               frame, p->getIntimacyLevel(), p->isPetStored(), egg });
        }
        std::sort (items.begin(), items.end(), [] (const auto& a, const auto& b)
        {
            return a.number.compareNatural (b.number) < 0;
        });
        return items;
    }

    void showStorage (juce::Component& anchor)
    {
        if (storage.isVisible()) { storage.close(); return; }
        reconcile();
        storage.onToggle = [this] (const juce::String& id)
        {
            for (const auto& r : residents)
                if (r->pet && r->pet->getPetIdentity() == id)
                {
                    r->togglePending = true;
                    break;
                }
        };
        storage.open (workspace, anchor, storageItems());
    }

    void toggleStored (Resident& r)
    {
        r.togglePending = false;
        auto* p = r.pet.getComponent();
        if (! p || p->petJamDragging()) return;
        if (owner == &r) closeDialog();
        if (requested == &r) requested = nullptr;
        if (p->isPetStored())
        {
            // Select the new host before un-parking, so a returning resident
            // never creates an intermediate desktop window.
            p->setPetRoomSurface (r.room.getComponent());
            p->setPetStored (false);
            if (p->isMinimised()) p->setMinimised (false);
            if (p->isTaskbarClickThroughEnabled()) p->setTaskbarClickThroughEnabled (false);
            if (r.room)
            {
                r.overlay.attach (r.room.getComponent());
                const auto selection = r.landing.selection;
                r.landing = {};
                r.landing.selection = selection;
                r.speech = {};
                r.dropHeight = -1;
            }
        }
        else
        {
            p->setPetStored (true);
            r.overlay.attach (nullptr);
            p->setPetRoomSurface (nullptr);
        }
        p->syncPetStage();
        updateSeats (r.room.getComponent());
        saveRoom (r);
        p->savePetStage();
        storageDirty = true;
    }
    void updateSeats (ModulePanel* room)
    {
        if (! room) return;
        int seat = 0;
        for (const auto& r : residents)
            if (r->room == room && r->pet && ! r->pet->isPetStored())
                r->seat = seat++;
    }

    void saveRoom (const Resident& r)
    {
        if (! r.pet) return;
        if (! homes.isObject()) homes = juce::var (new juce::DynamicObject());
        auto* data = homes.getDynamicObject();
        juce::DynamicObject::Ptr config = new juce::DynamicObject();
        config->setProperty ("room", r.active);
        config->setProperty ("module", r.room ? r.room->getModuleId() : juce::String());
        config->setProperty ("type", r.roomType);
        config->setProperty ("identity", r.pet->getPetIdentity());
        config->setProperty ("outfit", r.outfit);
        config->setProperty ("roomSpeech", r.pet->roomSpeechEnabled);
        if (r.room && r.landing.selection.x >= 0)
        {
            config->setProperty ("dropX", r.landing.selection.x);
            config->setProperty ("dropY", r.landing.selection.y);
        }
        data->setProperty ("pet_" + r.pet->getPetIdentity(), juce::var (config.get()));
        data->removeProperty ("pet_" + r.pet->getModuleId());
        storageDirty = true;
        // Retire the R6 singleton after the first restored pet claims it.
        data->removeProperty ("room");
        data->removeProperty ("module");
        if (prefs.getParentDirectory().createDirectory().wasOk())
            prefs.replaceWithText (juce::JSON::toString (homes));
    }

    void leave (Resident& r)
    {
        if (r.pet) r.pet->setRoomSpeech ({});
        r.speech = {};
        auto* previous = r.room.getComponent();
        r.overlay.attach (nullptr);
        r.room = nullptr;
        r.seat = 0;
        updateSeats (previous);
    }

    void startFall (Resident& r, Point feet)
    {
        const auto selection = r.landing.selection;
        r.landing.dropAt (feet);
        r.landing.selection = selection;
        const auto field = Landing::floorBounds (*r.room);
        const int height = field.getBottom() - std::min (field.getHeight(), 2 * r.pet->getDesktopScale())
                           - r.room->getLocalPoint (nullptr, feet).y;
        r.dropHeight = std::max (0, height);
        r.landing.pose.activity = height > 18 ? RoomMotion::Activity::fall : RoomMotion::Activity::land;
    }

    void moveIn (Resident& r, ModulePanel* target, const Point* feet = nullptr)
    {
        const int next = roomIndex (target);
        if (r.active == 0 && next > 0 && r.pet && ! r.pet->isInEggPhase()) r.wetUntil = now() + 1.5;
        if (next < 0) target = nullptr;
        if (r.room.getComponent() != target)
        {
            leave (r);
            if (target)
            {
                r.room = target;
                if (r.pet && ! r.pet->isPetStored()) r.overlay.attach (target);
                updateSeats (target);
            }
        }
        r.roomId = target ? target->getModuleId() : juce::String();
        r.roomType = target ? static_cast<int> (target->getModuleType()) : -1;
        r.active = next;
        r.suspended = false;
        if (r.pet) r.pet->setRoomSpeech ({});
        r.speech = {};
        r.landing = {};
        if (! target && ! feet && r.pet) r.pet->clearPetJamAnchor();
        r.hatchDrop = false;
        r.dropHeight = -1;
        if (feet && target && r.pet && ! r.pet->isInEggPhase()) startFall (r, *feet);
    }

    void follow (Resident& r, double dt)
    {
        auto* pet = r.pet.getComponent();
        auto* room = r.room.getComponent();
        if (! pet || ! room || r.suspended || owner == &r || pet->petRoomPaused() || pet->petJamUsesNativeAction()) return;
        auto& overlay = r.overlay;
        auto& landing = r.landing;
        overlay.scale = pet->getDesktopScale();
        if (pet->isInEggPhase())
        {
            // Keep the native shell animation and timer. Do not run the
            // room controller, props or dialogue behind an unhatched egg.
            pet->setPetJamAnchor (landing.eggFeet (*room, overlay.scale));
            return;
        }
        if (r.hatchDrop)
        {
            if (Landing::floorBounds (*room).isEmpty()) return;
            r.hatchDrop = false;
            startFall (r, landing.eggFeet (*room, overlay.scale));
            rewardVisit (r);
        }
        auto feet = landing.locate (*room, overlay.scale, dt, pet->petRoomHearsAudio(), r.seat,
                                    pet->roomEnergy(), pet->roomPan());
        r.art.setMotion (landing);
        pet->setPetJamAnchor (feet);
        if (r.dropHeight >= 0 && landing.pose.activity == RoomMotion::Activity::land)
        {
            pet->petJamTouchDown (r.dropHeight >= 140);
            r.dropHeight = -1;
        }
    }

    ModulePanel* destinationAt (Point at) const
    {
        // Resolve the top-level window first, then let that component tree
        // choose the frontmost child. A covered meter must never take a drop.
        const auto list = panels();
        const auto inWindow = [&] (juce::Component* top) -> ModulePanel*
        {
            if (! top || ! top->isVisible() || ! top->getScreenBounds().contains (at)) return nullptr;
            auto* hit = top->getComponentAt (top->getLocalPoint (nullptr, at));
            for (; hit; hit = hit->getParentComponent())
                if (auto* panel = dynamic_cast<ModulePanel*> (hit))
                    if (panel->getModuleType() != ModuleType::virtuPet && usable (panel)
                        && std::find (list.begin(), list.end(), panel) != list.end())
                        return panel;
            return nullptr;
        };
        if (offscreen)
        {
            for (auto* panel : list)
                if (panel && panel->getModuleType() != ModuleType::virtuPet)
                    if (auto* hit = inWindow (panel->getTopLevelComponent())) return hit;
            return nullptr;
        }
        auto& desktop = juce::Desktop::getInstance();
        for (int i = desktop.getNumComponents(); --i >= 0;)
        {
            auto* top = desktop.getComponent (i);
            if (! top || ! top->isShowing() || ! top->getScreenBounds().contains (at)) continue;
            if (auto* hit = inWindow (top)) return hit;
            if (top == workspace.getTopLevelComponent() && workspace.isShowing())
                return workspace.getModuleAtScreenPoint (at);
        }
        return nullptr;
    }

    static void selectPoint (Resident& r, Point local)
    {
        const auto bounds = Landing::floorBounds (*r.room);
        const auto point = local - bounds.getPosition();
        if (! bounds.isEmpty())
            r.landing.selection = { std::clamp ((float) point.x / bounds.getWidth(), 0.f, 1.f),
                                    std::clamp ((float) point.y / bounds.getHeight(), 0.f, 1.f) };
    }

    void rewardVisit (Resident& r)
    {
        if (const int amount = wallet.visit (r.active); amount != 0 && r.pet)
        {
            syncInventory();
            r.pet->showPetJamReward (amount);
        }
    }

    bool drop (Resident& r, Point at, Point feet)
    {
        moveIn (r, destinationAt (at), &feet);
        if (r.room) selectPoint (r, r.room->getLocalPoint (nullptr, at));
        saveRoom (r);
        if (r.pet && ! r.pet->isInEggPhase()) rewardVisit (r);
        return r.active >= 0;
    }

    juce::Image picture (Resident& r, const juce::Image& original)
    {
        if (! r.pet || r.pet->isInEggPhase()) return original;
        const int where = r.suspended || r.pet->petJamUsesNativeAction() ? -1 : r.active;
        const auto pose = r.landing.pose.activity;
        if (where >= 0 && (r.dropHeight >= 0 || r.landing.droppingOrLanded())
            && (pose == RoomMotion::Activity::fall || pose == RoomMotion::Activity::land))
            return r.art.frame (r.pet->petJamDropFrame (pose == RoomMotion::Activity::land),
                                -1, 0, 0, now(), r.outfit, false, 0);
        const double elapsed = now() - r.landing.sinceRelease;
        const bool release = where == 0 && elapsed >= 0 && elapsed < .32;
        return r.art.frame (original, where == 3 ? 5 : where, release ? 3 : 0, release ? (float) (elapsed / .32) : 0.f,
                            now(), r.outfit, where == 0 && r.landing.frozen,
                            (float) std::clamp ((r.wetUntil - now()) / 1.5, 0., 1.));
    }

    void attach (VirtuPetModule& p)
    {
        auto& r = *residents.emplace_back (std::make_unique<Resident>());
        r.pet = &p;
        r.overlay.pet = &p;
        storageDirty = true;
        p.onPetStoreRequest = [&r] { r.togglePending = true; };
        p.onPetRoomRecall = [this, &r]
        {
            if (r.active < 0 || ! r.pet || r.pet->isPetStored()) return;
            moveIn (r, nullptr);
            r.pet->setPetRoomSurface (nullptr);
            saveRoom (r);
        };
        r.art.setRole (p.getRoleName());
        p.onPetShopOpen = [this, &r] { requested = &r; wantPinball = false; };
        p.onPetPinballOpen = [this, &r] { requested = &r; wantPinball = true; };
        p.onPetJamDrop = [this, &r] (Point pos, Point feet) { return drop (r, pos, feet); };
        p.onPetJamHatch = [this, &r]
        {
            storageDirty = true;
            r.hatchDrop = r.room && r.pet && ! r.pet->petJamDragging();
            return r.hatchDrop;
        };
        p.petJamFrame = [this, &r] (const juce::Image& original) { return picture (r, original); };

        const bool legacy = ! homes.isObject() || homes.hasProperty ("room");
        const auto key = "pet_" + p.getPetIdentity();
        const bool migrate = ! homes.hasProperty (key);
        // R9 used the layout's numeric IDs. Claim the old mapping only once.
        const auto config = legacy ? homes : homes.getProperty (key, homes.getProperty ("pet_" + p.getModuleId(), {}));
        p.roomSpeechEnabled = (bool) config.getProperty ("roomSpeech", true);
        p.onRoomSpeechChange = [this, &r] { saveRoom (r); };
        const int outfit = (int) config.getProperty ("outfit", legacy ? wallet.equipped() : 0);
        if (juce::isPositiveAndBelow (outfit, outfitCount) && (wallet.owned() & (1 << outfit))) r.outfit = outfit;
        p.setPetJamInventory (wallet.coins(), r.outfit);
        const int previous = (int) config.getProperty ("room", legacy ? 0 : -1);
        const auto id = config.getProperty ("module", "").toString();
        const int type = (int) config.getProperty ("type", -1);
        auto spawn = std::exchange (p.eggPlacement, VirtuPetModule::EggPlacement {});
        if (p.isInEggPhase() && spawn.panel)
        {
            moveIn (r, spawn.panel.getComponent());
            if (r.room) selectPoint (r, spawn.local);
        }
        else if (juce::isPositiveAndBelow (previous, 4)
                 && (! p.isInEggPhase() || (id.isNotEmpty() && type >= 0)))
        {
            ModulePanel* m = id.isEmpty() && previous < 3 ? find (rooms[previous]) : nullptr;
            for (auto* item : panels())
                if (roomIndex (item) == previous && item->getModuleId() == id
                    && (type < 0 || static_cast<int> (item->getModuleType()) == type)) { m = item; break; }
            moveIn (r, m);
            const auto x = (float) config.getProperty ("dropX", -1.);
            const auto y = (float) config.getProperty ("dropY", -1.);
            if (m && x >= 0 && x <= 1 && y >= 0 && y <= 1) r.landing.selection = { x, y };
        }
        if (spawn.panel || migrate || ! prefs.existsAsFile() || previous != r.active)
        {
            saveRoom (r);
            if (migrate) p.savePetStage();
        }
    }

    void detach (Resident& r)
    {
        if (owner == &r) closeDialog();
        if (requested == &r) requested = nullptr;
        storageDirty = true;
        leave (r);
        if (auto* p = r.pet.getComponent())
        {
            p->onPetStoreRequest = {};
            p->onPetRoomRecall = {};
            p->setPetRoomSurface (nullptr);
            p->onPetShopOpen = {};
            p->onRoomSpeechChange = {};
            p->setFocusVisual (false);
            p->onPetPinballOpen = {};
            p->onPetJamDrop = {};
            p->onPetJamHatch = {};
            p->petJamFrame = {};
            p->clearPetJamAnchor();
        }
    }

    void saveProgress() { wallet.saveSeconds ((int) activeSeconds); }

    void advanceActivity (bool listening, double dt)
    {
        // One clock for the whole household, even when all rooms are active.
        if (! listening || dialogOpen()) return;
        activeSeconds += dt;
        if (activeSeconds < 60. || now() < retryAfter) return;
        if (wallet.roomMinute() < 0)
        {
            retryAfter = now() + 10.;
            activeSeconds = 59.;
            return;
        }
        activeSeconds = 0;
        syncInventory();
    }

    void drawPet (juce::Graphics& g, Box dest, juce::Image img)
    {
        if (img.isNull() && owner && owner->pet) img = owner->pet->petJamOriginal();
        if (img.isNull()) return;
        const int size = juce::jmin (dest.getWidth(), dest.getHeight());
        juce::Graphics::ScopedSaveState clip (g);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (img, dest.getCentreX() - size / 2, dest.getBottom() - size, size, size,
                     0, 0, img.getWidth(), img.getHeight(), false);
    }

    template <typename Scene>
    void showAtPet (Scene& view)
    {
        auto* pet = owner->pet.getComponent();
        const auto sceneFeet = pet->petJamFeetOnScreen();
        owner->overlay.setVisible (false);
        pet->setPetShopVisible (true);
        if (offscreen) return;
        const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForPoint (sceneFeet);
        const double scale = !d || !std::is_same_v<Scene, OrbitPinball> ? 1.
            : std::min ({ 1., double (d->userArea.getWidth()) / Scene::sceneWidth,
                         double (d->userArea.getHeight()) / Scene::sceneHeight });
        Box bounds { sceneFeet.x - juce::roundToInt (Scene::petX * scale),
                     sceneFeet.y - juce::roundToInt (Scene::petY * scale),
                     juce::roundToInt (Scene::sceneWidth * scale),
                     juce::roundToInt (Scene::sceneHeight * scale) };
        if (d) bounds = bounds.constrainedWithin (d->userArea);
        view.setBounds (bounds);
        view.setAlwaysOnTop (true);
        view.addToDesktop (0);
        view.setVisible (true);
        view.toFront (true);
        view.grabKeyboardFocus();
    }
    void syncInventory()
    {
        for (const auto& r : residents)
            if (r->pet) r->pet->setPetJamInventory (wallet.coins(), r->outfit);
        if (pinball) pinball->coins = wallet.coins();
        if (shop) shop->refresh (wallet.coins(), wallet.owned(), owner->outfit, (int) activeSeconds);
    }
    void openPinball()
    {
        pinball = std::make_unique<OrbitPinball>();
        pinball->onClose = [this] { closePending = true; };
        pinball->pilotFrame = [this] (PilotPose pose)
        {
            auto image = owner->art.pilot (pose, owner->outfit, now());
            if (image.isNull() && owner->pet) return owner->pet->petJamOriginal();
            return image;
        };
        pinball->onFinish = [this] (int score)
        {
            pinball->earned = wallet.pinballReward (score);
            syncInventory();
        };
        syncInventory();
        showAtPet (*pinball);
    }
    void openShop()
    {
        shop = std::make_unique<PetShop>();
        shop->onClose = [this] { closePending = true; };
        shop->paintPet = [this] (juce::Graphics& g, Box dest, int id)
        {
            drawPet (g, dest, owner->art.frame ({}, 3, 0, 0, now(), id, false, 0));
        };
        shop->onBuyOrEquip = [this] (int id)
        {
            using Result = PetWallet::Result;
            const auto result = wallet.wear (id, owner->outfit);
            if (result == Result::bought || result == Result::equipped)
            {
                owner->outfit = id;
                saveRoom (*owner);
            }
            syncInventory();
            const char* message = result == Result::bought ? "兑换成功，已穿戴"
                                : result == Result::equipped ? "穿戴成功"
                                : result == Result::shortfall ? "金币不足"
                                : result == Result::unchanged ? "已经穿上了"
                                : "保存失败，未扣款";
            shop->say (juce::String::fromUTF8 (message));
        };
        syncInventory();
        showAtPet (*shop);
    }
    void closeDialog()
    {
        closePending = false;
        pinball.reset();
        shop.reset();
        if (owner && owner->pet) owner->pet->setPetShopVisible (false);
        owner = nullptr;
    }

    bool visible (const Resident& r) const
    {
        if (! r.pet || r.pet->petRoomHidden()) return false;
        return r.pet->isPetRoomResident() ? usable (r.room.getComponent()) : usable (r.pet.getComponent());
    }

    void reconcile ()
    {
        const auto list = panels();
        for (auto it = residents.begin(); it != residents.end();)
        {
            auto* p = (*it)->pet.getComponent();
            if (! p || std::find (list.begin(), list.end(), p) == list.end())
            {
                detach (**it);
                it = residents.erase (it);
            }
            else
            {
                auto* room = (*it)->room.getComponent();
                if (room && std::find (list.begin(), list.end(), room) == list.end())
                    leave (**it);
                (*it)->art.setRole (p->getRoleName());
                ++it;
            }
        }
        for (auto* panel : list)
        {
            auto* p = dynamic_cast<VirtuPetModule*> (panel);
            if (! p) continue;
            if (std::none_of (residents.begin(), residents.end(), [p] (const auto& r) { return r->pet == p; }))
                attach (*p);
        }
    }

    void talk (double dt)
    {
        // Consume each action exactly once, even if a menu, another pet,
        // or an interactive response has priority. Never queue a retry.
        ModulePanel* busy[2] {};
        int count = 0;
        for (auto& item : residents)
        {
            auto& r = *item;
            if (! r.pet || ! r.speech.talking()) continue;
            if (r.speech.finish (dt, r.landing.speechAction(),
                                 r.room && r.overlay.isVisible() && r.overlay.canDraw()
                                 && ! r.suspended && &r != owner && r.pet->petRoomCanTalk()))
                r.pet->setRoomSpeech ({});
            else if (count < 2) busy[count++] = r.room.getComponent();
        }
        for (auto& item : residents)
        {
            auto& r = *item;
            if (! r.room || ! r.pet) continue;
            // The cone's next flight is armed on the last landing cel.
            // Wait for the first airborne cel, never sample a stale pose.
            if (r.active == 2 && r.landing.pose.activity == RoomMotion::Activity::land) continue;
            if (! r.speech.draw (r.landing.speechAction(), dialogueRandom)) continue;
            if (count == 2 || busy[0] == r.room.getComponent() || r.suspended || &r == owner
                || ! r.overlay.isVisible() || ! r.overlay.canDraw() || ! r.pet->petRoomCanTalk()) continue;
            const auto* line = r.speech.pick (r.active, r.landing, dialogueRandom,
                              y2k::i18n::getCurrentLanguageCode().startsWithIgnoreCase ("zh"));
            if (! line) continue;
            r.pet->setRoomSpeech (juce::String::fromUTF8 (line));
            busy[count++] = r.room.getComponent();
        }
    }
    void advance (double dt)
    {
        if (boot)
        {
            if (! offscreen && ! usableWorkspace()) return;
            boot = false;
            // A restored R6 workspace can contain several pets before R7
            // has written its first room mapping. Never clear that layout.
            if (! offscreen && ! prefs.existsAsFile() && ! find (ModuleType::virtuPet))
            {
                if (! find (rooms[0]) && ! find (rooms[1]) && ! find (rooms[2])) starterLayout();
                else workspace.addModuleByType (ModuleType::virtuPet);
            }
        }

        reconcile();
        if (closePending || (owner && ! visible (*owner)))
            closeDialog();
        if (requested && ! owner && visible (*requested))
        {
            owner = requested;
            saveProgress();
            if (wantPinball) openPinball();
            else openShop();
        }
        requested = nullptr;
        if (pinball) pinball->tick (dt);
        bool listening = false, animating = false;
        for (const auto& item : residents)
        {
            auto& r = *item;
            if (! r.pet) continue;
            if (r.togglePending) toggleStored (r);
            if (&r == owner) continue;
            if (r.active >= 0 && ! r.room)
            {
                // A layout restore may reconstruct a panel. Only the original
                // module ID may reclaim its pets, even among identical meters.
                ModulePanel* replacement = nullptr;
                for (auto* p : panels())
                    if (roomIndex (p) == r.active && p->getModuleId() == r.roomId
                        && static_cast<int> (p->getModuleType()) == r.roomType)
                    { replacement = p; break; }
                const auto selection = r.landing.selection;
                const bool hatch = r.hatchDrop;
                moveIn (r, replacement);
                r.hatchDrop = replacement && hatch;
                if (replacement) r.landing.selection = selection;
                if (! replacement) saveRoom (r);
            }
            if (r.pet->isPetStored())
            {
                r.pet->syncPetStage();
                continue;
            }
            // Retire the native peer after the originating mouseUp has returned.
            if (! r.pet->petJamDragging()) r.pet->setPetRoomSurface (r.room.getComponent());
            if (! visible (r)) r.pet->setFocusVisual (false);
            if (! r.room) continue;
            r.suspended = ! usable (r.room.getComponent());
            const bool show = ! r.suspended && ! r.pet->petRoomHidden();
            r.overlay.setVisible (show);
            if (! show) continue;
            r.overlay.attach (r.room.getComponent());
            animating = true;
            follow (r, dt);
            r.overlay.syncStage();
            listening |= ! r.pet->isInEggPhase() && ! r.landing.frozen && ! r.pet->petJamDragging() && r.pet->petRoomHearsAudio();
        }
        talk (dt);
        if (storageDirty && storage.isVisible()) storage.refresh (storageItems());
        storageDirty = false;
        advanceActivity (listening, dt);
        const int hz = pinball ? 60 : animating ? 40 : 10;
        if (! offscreen && getTimerInterval() != 1000 / hz) startTimerHz (hz);
    }

    void timerCallback() override
    {
        const auto t = now();
        const auto dt = lastTick > 0 ? std::clamp (t - lastTick, 0., .066) : 1. / 60.;
        lastTick = t;
        advance (dt);
    }
    bool usableWorkspace() const
    {
        const auto area = workspace.getCanvasArea();
        return workspace.isShowing() && ! workspace.isStartupRestorePending()
            && area.getWidth() >= 320 && area.getHeight() >= 160;
    }
};

PetJamHost::PetJamHost (ModuleWorkspace& ws, FindPanels list, MakePanel factory)
    : session (std::make_unique<Session> (ws, std::move (list), std::move (factory), profile::appDataRoot(), false)) {}
PetJamHost::PetJamHost (ModuleWorkspace& ws, FindPanels list, const juce::File& testRoot)
{
    if (profile::isQa()) session = std::make_unique<Session> (ws, std::move (list), MakePanel {}, testRoot, true);
}
void PetJamHost::advanceForTest (double dt)
{
    if (session && session->offscreen) session->advance (dt);
}
void PetJamHost::showStorage (juce::Component& anchor)
{
    if (session) session->showStorage (anchor);
}
juce::Component* PetJamHost::storageForTest() const
{
    return session && session->offscreen ? &session->storage : nullptr;
}
PetJamHost::~PetJamHost() = default;
}
