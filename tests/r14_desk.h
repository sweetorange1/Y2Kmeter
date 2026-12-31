#pragma once

// Exercise the production controller and sprite renderer with deterministic
// device states. No audio source, timers, OS recorder or user data are needed.
void checkDeskRooms (GinjiArt& art)
{
    constexpr int w = 160, h = 74, hz = 40;
    Image sheet (Image::RGB, w * 8, h * 4, true, SoftwareImageType());
    std::set<std::vector<int>> stagePaths, toolPaths;
    std::set<juce::uint64> cards, recorders;
    int total = 0;

    const auto sample = [&] (Play play, int style, int variant, int captureTick)
    {
        RoomInput input;
        input.cue.bounds = input.bounds = { 0, 0, w, h };
        input.cue.play = play;
        input.cue.variant = variant;
        input.cue.style = style;
        input.cue.active = input.hasAudio = true;
        input.cue.value = .72f;
        input.cue.bias = .52f;
        if (play != Play::tape || style != 2) input.cue.aim ({ 126.f, 23.f });
        Landing motion;
        motion.dropAt ({ 72, 15 });
        std::vector<int> path;
        bool landed = false, grounded = true, seen1 = false, seen2 = false, captured = false;
        int active = 0;
        for (int n = 0; n < 14 * hz && ! motion.playCycles(); ++n)
        {
            if (play == Play::record) input.cue.variant = n / hz;
            const auto p = motion.advance (input, 1. / hz);
            const auto& pose = motion.pose;
            landed |= pose.activity == Activity::land && p.y == h - 2;
            if (landed) grounded &= p.y == h - 2 && input.bounds.contains (p);
            if (pose.play != play || ! pose.live || pose.propFrame == 0) continue;
            seen1 |= pose.propFrame == 1;
            seen2 |= pose.propFrame == 2;
            if (active % 10 == 0) path.push_back (p.x);
            if (active++ != captureTick) continue;

            art.setMotion (motion);
            const auto sprite = art.frame ({}, 5, 0, 0.f, n / (double) hz, 0, false, 0);
            Image tile (Image::RGB, w, h, true, SoftwareImageType());
            {
                Graphics g (tile);
                g.fillAll (Colour (0xff201b31));
                motion.paintOverlay (g, 1, sprite);
                drawSprite (g, sprite, p, 1);
            }
            if (play == Play::record || play == Play::stamp)
            {
                // Equal positions are deliberate for different print designs.
                // Compare the rendered result, not just the selected style ID.
                juce::uint64 signature = 0;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        signature = signature * 131u + tile.getPixelAt (x, y).getARGB();
                (play == Play::stamp ? cards : recorders).insert (signature);
            }
            Graphics g (sheet);
            g.drawImageAt (tile, total % 8 * w, total / 8 * h);
            captured = sprite.isValid();
        }
        ++total;
        if (play == Play::orbit) stagePaths.insert (path);
        if (play == Play::gadget) toolPaths.insert (path);
        const bool ok = landed && grounded && seen1 && seen2 && captured && motion.playCycles() == 1;
        if (! ok)
            std::fprintf (stderr, "Desk play %d style %d landed %d floor %d poses %d/%d image %d cycles %d\n",
                          int (play), style, landed, grounded, seen1, seen2, captured, motion.playCycles());
        check (ok, "desk gesture stays on the floor, shows both poses and completes");
    };

    // Sheet rows: polar radar / utility and cooling / covers and MilkDrop /
    // recorder faces, conductor, key-only view and two kinds of player.
    for (int i = 0; i < 8; ++i) sample (Play::orbit, i, i, 98);
    for (int i = 0; i < 7; ++i) sample (Play::gadget, i, i, 148);
    sample (Play::fan, 0, 0, 54);
    for (int i = 0; i < 7; ++i) sample (Play::stamp, i, 13, 162);
    sample (Play::prism, 2, 5, 94);
    for (int i = 0; i < 4; ++i) sample (Play::record, i, 0, 90);
    sample (Play::metronome, 0, 120, 91);
    sample (Play::metronome, 2, 120, 121);
    sample (Play::tape, 0, 1, 95);
    sample (Play::tape, 2, 1, 95);
    save (sheet, "desk-styles");
    std::printf ("Desk %d variants, %d radar paths, %d tool paths, %d prints, %d recorder faces\n",
                 total, int (stagePaths.size()), int (toolPaths.size()), int (cards.size()), int (recorders.size()));
    check (stagePaths.size() == 8 && toolPaths.size() == 7, "radar and tool styles have different footwork");
    check (cards.size() == 7 && recorders.size() == 4, "cover and recorder styles give distinct pixel props");

    // A live tab switch must retire its previous props before another one
    // can appear, even in the middle of a stroke.
    RoomInput input;
    input.cue.bounds = input.bounds = { 0, 0, w, h };
    input.cue.play = Play::gadget;
    input.cue.active = input.hasAudio = true;
    input.cue.style = input.cue.variant = 1;
    Landing resident;
    resident.dropAt ({ 80, h - 2 });
    bool changed = false, newTool = false, clean = true;
    for (int n = 0; n < 12 * hz && ! newTool; ++n)
    {
        const auto p = resident.advance (input, 1. / hz);
        const auto& pose = resident.pose;
        if (changed)
        {
            clean &= p.y == h - 2 && (pose.play == Play::none || pose.variant == 6);
            if (pose.play == Play::none) clean &= resident.overlayBounds (1).isEmpty();
            newTool = pose.play == Play::gadget && pose.variant == 6 && pose.propFrame == 2;
        }
        else if (pose.play == Play::gadget && pose.propFrame == 2)
        {
            changed = true;
            input.cue.style = input.cue.variant = 6;
        }
    }
    check (changed && newTool && clean, "switching from picker to notes clears the old props before folding paper");
}

// Release on the real control rectangles, then let the resident fall through
// lower controls. The chosen zone must survive contact and the whole action.
void checkDeviceZones (GinjiArt& art)
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress noSticky;
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000., 512);
    hub->setExternalFrameClock (true);
    constexpr int w = 152, h = 80;
    Image sheet (Image::RGB, w * 4, h * 2, true, SoftwareImageType());
    int tile = 0;
    const auto visit = [&] (ModulePanel& panel, Pt at, Play play, int zone, int captureAt)
    {
        const auto bounds = Landing::floorBounds (panel);
        Landing resident;
        resident.dropAt (panel.localPointToGlobal (at));
        bool stayed = bounds.contains (at), landed = false, painted = false;
        int action = 0;
        for (int n = 0; n < 540 && ! resident.playCycles(); ++n)
        {
            const auto p = panel.getLocalPoint (nullptr, resident.locate (panel, 1, .025, false));
            const auto cue = resident.lastCue();
            stayed &= cue.play == play && cue.zone == zone && ! cue.region.isEmpty();
            if (resident.pose.activity == Activity::land) landed = p.y == bounds.getBottom() - 2;
            if (resident.pose.play != play || ! resident.pose.propFrame) continue;
            stayed &= resident.pose.zone == zone && p.y == bounds.getBottom() - 2 && landed;
            if (action++ != captureAt) continue;
            auto img = render (panel);
            art.setMotion (resident);
            const auto cut = art.frame ({}, 5, 0, 0.f, n * .025, 0, false, 0);
            {
                Graphics g (img);
                resident.paintOverlay (g, 1, cut);
                drawSprite (g, cut, p, 1);
            }
            const int x = tile % 4 * w, y = tile / 4 * h;
            Graphics g (sheet);
            g.reduceClipRegion (x, y, w, h);
            g.drawImageAt (img, x + w / 2 - p.x, y + h - 9 - p.y);
            painted = cut.isValid();
        }
        const bool ok = landed && stayed && painted && resident.playCycles() && ! panel.getPeer();
        if (! ok)
            std::fprintf (stderr, "Device %d wanted %d got %d drop %d,%d landed %d stable %d shot %d cycles %d\n",
                          int (play), zone, resident.lastCue().zone, at.x, at.y, landed, stayed, painted, resident.playCycles());
        check (ok, "real device keeps its drop zone while falling and acting");
        ++tile;
    };
    {
        // ScopedPreviewMode prevents engine start, playlist I/O and profile writes.
        WinampModule::ScopedPreviewMode preview;
        WinampModule panel;
        panel.setDockedInLayout (true);
        panel.setVisible (true);
        using Deck = y2k::winamp::DeckId;
        visit (panel, panel.getDeckLocalPointForTest (Deck::main, 120.f, 55.f), Play::tape, 1, 12);
        visit (panel, panel.getDeckLocalPointForTest (Deck::eq, 139.f, 60.f), Play::tape, 2, 47);
        visit (panel, panel.getDeckLocalPointForTest (Deck::playlist, 128.f, 50.f), Play::tape, 3, 55);
    }
    {
        // Plugin-host mode also disables the real media session.
        TrackCardModule panel (*hub, true);
        panel.setBounds (0, 0, 560, 215);
        panel.setVisible (true);
        panel.setShowCoverSlotEnabled (true);
        panel.setTrackTitle ("ABC");
        panel.setProducerCredit ("TEST");
        render (panel);
        visit (panel, panel.getCoverHitBounds().getCentre(), Play::stamp, 1, 162);
        visit (panel, panel.getTitleHitBounds().getCentre(), Play::stamp, 2, 150);
        visit (panel, panel.getProducerHitBounds().getCentre(), Play::stamp, 3, 60);
    }
    {
        TempoKeyModule panel (*hub);
        panel.setBounds (0, 0, 442, 194);
        panel.setVisible (true);
        auto f = std::make_unique<AnalyserHub::FrameSnapshot>();
        f->activeMask = ~0u;
        f->dtSec = .025f;
        f->musicAnalysis.status = y2k::music::Status::tracking;
        f->musicAnalysis.bpmValid = f->musicAnalysis.keyValid = true;
        f->musicAnalysis.bpm = 104.f;
        f->musicAnalysis.keyRoot = 4;
        panel.onFrame (*f);
        const auto r = Landing::floorBounds (panel);
        for (int i : {1, 2})
            visit (panel, {r.getX() + (i == 1 ? 1 : 3) * r.getWidth() / 4, r.getY() + r.getHeight() / 3},
                   Play::metronome, i, 96);
    }
    save (sheet, "desk-zones");
    std::printf ("Real device drop zones %d\n", tile);
}
