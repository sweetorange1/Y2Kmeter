#pragma once

// Test genuine deck/tab/column geometry on the CPU renderer. Never arm the
// recorder, start playback, read a note or sample the desktop in this test.
void checkDevices16 (GinjiArt& art)
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress noSticky;
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000., 512);
    hub->setExternalFrameClock (true);
    int stories = 0, shotsCount = 0;
    constexpr int w = 374, h = 218;
    Image studio (Image::RGB, w * 3, h * 4, true, SoftwareImageType());
    Image tools (Image::RGB, 168 * 4, 82 * 2, true, SoftwareImageType());
    Image workbench (Image::RGB, 3 * w, 3 * h, true, SoftwareImageType());
    const auto visit = [&] (ModulePanel& panel, Pt cursor, Play kind, int zone, Image& board, int row, bool detailTile)
    {
        const auto b = Landing::floorBounds (panel);
        const auto clean = render (panel);
        Landing actor;
        actor.dropAt (panel.localPointToGlobal (cursor));
        int nframes = 0, first = -1;
        bool landed = false, planted = true, aimed = true;
        RoomCue c;
        for (int i = 0; i < 695 && ! actor.playCycles(); ++i)
        {
            const auto foot = panel.getLocalPoint (nullptr, actor.locate (panel, 1, .025, false));
            if (actor.pose.activity == Activity::land) landed = foot.y == b.getBottom() - 2;
            if (actor.pose.play != kind || ! actor.pose.live || actor.pose.propFrame == 0) continue;
            if (first < 0) { first = i; c = actor.lastCue(); }
            planted &= landed && foot.y == b.getBottom() - 2;
            aimed &= actor.pose.zone == zone && actor.lastCue().zone == zone && c.anchored;
            const int dt = i - first;
            // Capture wind-up, impact and rebound. Sampling the pendulum
            // twice on even beats can hide the entire stroke in a triptych.
            if (detailTile)
            {
                if (dt != (c.variant == 6 ? 122 : c.variant == 3 ? 155 : 121)) continue;
            }
            else if (kind == Play::metronome)
            {
                if (dt != 13 && dt != 63 && dt != 99) continue;
            }
            else if (kind == Play::record)
            {
                if (dt != 28 && dt != 66 && dt != 211) continue;
            }
            else if (kind == Play::gadget)
            {
                if (dt != 24 && dt != 96 && dt != 167) continue;
            }
            else if (dt != 31 && dt != 105 && dt != 222) continue;
            auto frame = clean.createCopy();
            art.setMotion (actor);
            auto sprite = art.frame ({}, 5, 0, 0.f, .025 * i, 0, false, 0);
            {
                Graphics g (frame);
                actor.paintOverlay (g, 1, sprite);
                drawSprite (g, sprite, foot, 1);
            }
            const auto rc = actor.overlayBounds (1);
            check (b.contains (rc) && ! rc.isEmpty() && changedPixels (frame, clean, rc) > 65,
                   "visible deck props are confined to their panel");
            Graphics g (board);
            if (detailTile)
            {
                const int x = (row % 4) * 168, y = (row / 4) * 82;
                g.reduceClipRegion (x, y, 168, 82);
                g.drawImageAt (frame, x + 84 - foot.x, y + 78 - foot.y);
            }
            else g.drawImageAt (frame, nframes * clean.getWidth(), row * clean.getHeight());
            ++nframes;
            ++shotsCount;
        }
        if (! planted || ! aimed || nframes != (detailTile ? 1 : 3) || ! actor.playCycles())
            std::fprintf (stderr, "story %d wanted %d got %d planted %d aimed %d frames %d cycles %d\n",
                          int (kind), zone, c.zone, planted, aimed, nframes, actor.playCycles());
        check (planted && aimed && nframes == (detailTile ? 1 : 3) && actor.playCycles() && ! panel.getPeer(),
               "R16 device story starts after landing and remembers the selected instrument");
        ++stories;
        return c;
    };
    {
        TempoKeyModule panel (*hub);
        panel.setBounds (0, 0, w, h);
        panel.setVisible (true);
        auto sample = std::make_unique<AnalyserHub::FrameSnapshot>();
        sample->activeMask = ~0u;
        sample->dtSec = .025f;
        auto& m = sample->musicAnalysis;
        m.status = y2k::music::Status::tracking;
        m.keyValid = m.bpmValid = true;
        m.bpm = 108.f;
        m.keyRoot = 4;
        panel.onFrame (*sample);
        const auto tempo = visit (panel, {94, 80}, Play::metronome, 1, studio, 0, false);
        const auto key = visit (panel, {280, 80}, Play::metronome, 2, studio, 1, false);
        check (tempo.variant == 108 && key.pattern[0] == 5 && tempo.anchor.x < key.anchor.x,
               "wind-up and chime bank originate in the measured columns");
    }
    {
        RecorderModule panel (*hub);
        panel.setBounds (0, 0, w, h);
        panel.setVisible (true);
        panel.setParamValue ("recorderDisplay", 2.);
        const auto dot = panel.getDotHitBoundsForTest();
        const auto deck = visit (panel, {w / 2, 44}, Play::record, 1, studio, 2, false);
        const auto slate = visit (panel, dot.getCentre(), Play::record, 2, studio, 3, false);
        check (! panel.isTakingForTest() && deck.pattern[0] == 1 && slate.pattern[0] == 1,
               "rehearsing on the recorder never arms a real take");
    }
    save (studio, "devices16studio");
    {
        WinampModule::ScopedPreviewMode preview;
        WinampModule panel;
        panel.setDockedInLayout (true);
        panel.setVisible (true);
        using Deck = y2k::winamp::DeckId;
        Image decks (Image::RGB, 3 * panel.getWidth(), 3 * panel.getHeight(), true, SoftwareImageType());
        const auto plug = visit (panel, panel.getDeckLocalPointForTest (Deck::main, 124.f, 55.f), Play::tape, 1, decks, 0, false);
        const auto eq = visit (panel, panel.getDeckLocalPointForTest (Deck::eq, 139.f, 60.f), Play::tape, 2, decks, 1, false);
        const auto list = visit (panel, panel.getDeckLocalPointForTest (Deck::playlist, 128.f, 50.f), Play::tape, 3, decks, 2, false);
        check (plug.pattern[0] == 2 && eq.pattern[2] == 4 && list.bias < 0.f,
               "stopped transport, fourth EQ slider and empty playlist remain distinct");
        save (decks, "devices16deck");
    }
    {
        UtilityModule panel (true);
        panel.setBounds (0, 0, w, h);
        panel.setVisible (true);
        for (int i = 0; i < 7; ++i)
        {
            panel.selectTool (static_cast<y2k::util::ToolKind> (i));
            const auto cue = visit (panel, {w / 3, h / 2}, Play::gadget, 1, tools, i, true);
            check (cue.variant == i, "the current utility page chooses its own toy");
        }
        using Tool = y2k::util::ToolKind;
        const auto right = visit (panel, {w * 2 / 3, h / 2}, Play::gadget, 2, workbench, 2, false);
        check (right.variant == 6 && right.pattern[0] == 0, "notes retain opposite side after landing");
        panel.selectTool (Tool::clock);
        panel.setParamValue ("clkStyle", 1.);
        const auto clock = visit (panel, {w * 2 / 3, h / 2}, Play::gadget, 2, tools, 7, true);
        check (clock.pattern[1] == 1, "analogue clock shows the cuckoo instead of a flip clock");
        panel.selectTool (Tool::calculator);
        visit (panel, {w / 3, 111}, Play::gadget, 1, workbench, 0, false);
        panel.selectTool (Tool::timer);
        visit (panel, {w * 2 / 3, 111}, Play::gadget, 2, workbench, 1, false);
        save (workbench, "devices16workbench");
        save (tools, "devices16tools");
    }
    std::printf ("Device rooms: %d anchored visits, %d cels, idle recorder and empty Winamp\n", stories, shotsCount);
}
