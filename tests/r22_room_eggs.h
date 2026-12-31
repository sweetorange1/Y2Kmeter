#pragma once

namespace
{
void checkRoomEggs22 (const std::array<float, 140>& levels)
{
    ModuleWorkspace ws;
    Component canvas, stage;
    canvas.setBounds (0, 0, 1100, 650);
    canvas.setVisible (true);
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000., 512);
    VuMeterModule vu (*hub);
    StereoSpeakersModule speakers (*hub);
    vu.setParamValue ("meterType", 0);
    vu.setModuleId ("21");
    speakers.setModuleId ("22");
    vu.setBounds (12, 42, 380, 240);
    speakers.setBounds (480, 44, 386, 266);
    canvas.addAndMakeVisible (vu);
    canvas.addAndMakeVisible (speakers);
    render (vu);
    render (speakers);
    const auto vuClick = Pt (101, 87);
    const auto speakerClick = speakers.localPointToGlobal (Pt (196, 105));
    const auto desktop = Pt (949, 315);
    const auto start = failures;
    Image sheet (Image::RGB, 3 * 380, 240, true, SoftwareImageType());
    Graphics proof (sheet);
    for (int example = 0; example < 5; ++example)
    {
        const bool desktopCase = example == 3;
        const bool menu = example != 1;
        const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile ("y2k-eggs-" + Uuid().toString());
        check (root.createDirectory().wasOk(), "R22 temp home");
        bool parked = false;
        std::unique_ptr<VirtuPetModule> p;
        const auto configure = [&] (ValueTree state)
        {
            p = std::make_unique<VirtuPetModule> (state.isValid());
            p->setModuleId ("23");
            if (state.isValid()) p->restoreModuleSpecificState (state);
            else if (menu) p->eggPlacement = { &vu, vuClick };
            stage.setBounds (610, 112, 208, 204);
            stage.setVisible (true);
            stage.addAndMakeVisible (*p);
            p->setBounds (stage.getLocalBounds());
            VirtuPetModule::DesktopStageCallbacks api;
            api.getWindowScreenBounds = [&] { return stage.getBounds(); };
            api.moveWindowTopLeft = [&] (Pt pos) { stage.setTopLeftPosition (pos); };
            api.getMonitorWorkArea = [] { return juce::Rectangle<int> (0, 0, 1280, 720); };
            api.onRoomHostedChanged = [&] (bool attached)
            {
                parked = attached;
                stage.setVisible (! attached);
            };
            p->setDesktopStageCallbacks (std::move (api));
            p->setSignalLevel01 (0);
            p->stepTickForTest();
        };
        configure ({});
        const auto list = [&] { return std::vector<ModulePanel*> { &vu, &speakers, p.get() }; };
        auto host = std::make_unique<PetJamHost> (ws, list, root);
        const auto step = [&] { host->advanceForTest (.025); };
        step();
        const auto drag = [&] (Pt target)
        {
            const auto grab = p->getPetOpaqueVisualBoundsForTest().getCentre();
            p->mouseDown (eventFor (*p, grab, true, grab));
            p->mouseDrag (eventFor (*p, p->getLocalPoint (nullptr, target), true, grab, true));
            check (p->petJamDragging(), "R22 egg can be picked up");
            if (p->isPetRoomResident()) p->setPetRoomSurface (nullptr);
            p->mouseUp (eventFor (*p, p->getLocalPoint (nullptr, target), false, grab, true));
        };
        check (parked == menu && p->isInEggPhase(), "R22 only the clicked module claims a new egg");
        if (menu)
        {
            const auto at = p->petJamFeetOnScreen();
            check (at == vu.localPointToGlobal (vuClick + Pt (0, 20)), "R22 launch position uses original click");
            vu.setTopLeftPosition (64, 94);
            step();
            check (p->petJamFeetOnScreen() == at + Pt (52,52), "R22 egg follows its moving room");
            vu.setTopLeftPosition (12, 42);
            step();
        }
        if (example == 0) proof.drawImageAt (render (vu), 0, 0);
        if (example == 1 || example == 2) drag (speakerClick);
        if (desktopCase) drag (desktop);
        step();
        auto* room = (example == 1 || example == 2 || example == 4) ? (ModulePanel*) &speakers : (ModulePanel*) &vu;
        if (example == 2)
        {
            p->onPetStoreRequest();
            step();
            check (p->isPetStored() && parked, "R22 stored egg has no desktop window");
            p->onPetStoreRequest();
            step();
            check (! p->isPetStored() && p->petJamFeetOnScreen() == speakerClick + Pt (0,20),
                   "R22 storage retains the exact room point");
        }
        const auto id = p->getPetIdentity();
        const auto role = p->getRoleName();
        int ticks = 0;
        bool airborne = false, landed = false, reloaded = false, switched = false, escaped = false;
        for (auto rms : levels)
        {
            if (example == 4 && ! switched && p->getCurrentFrameIdxForTest() == 3 && p->isInEggPhase())
            {
                drag (speakerClick);
                switched = true;
            }
            p->setSignalLevel01 (rms);
            p->stepTickForTest();
            ++ticks;
            if (example == 2 && ! reloaded && p->getCurrentFrameIdxForTest() == 1)
            {
                const auto saved = p->saveModuleSpecificState();
                host.reset();
                p->setDesktopStageCallbacks ({});
                configure (saved);
                host = std::make_unique<PetJamHost> (ws, list, root);
                step();
                reloaded = p->isInEggPhase() && p->petJamFeetOnScreen() == speakerClick + Pt (0,20);
            }
            step();
            step();
            if (desktopCase)
            {
                if (! p->isInEggPhase()) { airborne = p->isDesktopFallingForTest(); break; }
                continue;
            }
            escaped |= ! parked || p->isDesktopFallingForTest() || ! p->isPetRoomResident();
            if (p->isInEggPhase()) continue;
            const auto pos = room->getLocalPoint (nullptr, p->petJamFeetOnScreen());
            const auto field = Landing::floorBounds (*room);
            escaped |= ! field.contains (pos);
            if (pos.y == field.getBottom() - 2)
            {
                landed = true;
                if (example == 0) proof.drawImageAt (render (vu), 760, 0);
                break;
            }
            if (example == 0 && pos.y >= 140 && ! airborne) proof.drawImageAt (render (vu), 380, 0);
            airborne |= pos.y >= 140;
        }
        check (! p->isInEggPhase() && p->getPetIdentity() == id && p->getRoleName() == role, "R22 hatch retains identity");
        if (desktopCase) check (airborne && ! parked, "R22 dragging out restores normal desktop gravity");
        else check (! escaped && landed && airborne, "R22 hatch falls only inside the selected room");
        if (example == 2) check (reloaded, "R22 cracked egg resumes in its original room");
        if (example == 4) check (switched, "R22 final shell frame can change rooms");
        std::printf ("R22 case %d ticks %d airborne/landed/escaped/reload/switch %d%d%d%d%d\n",
                     example, ticks, airborne, landed, escaped, reloaded, switched);
        host.reset();
        p->setDesktopStageCallbacks ({});
        root.deleteRecursively();
    }
    save (sheet, "room-hatch");
    std::printf ("R22 room egg errors %d\n", failures - start);
}
}
