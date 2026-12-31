#pragma once

// True UI geometry and software-rendered cels, without a transport, title
// lookup, user preset or desktop peer. The first board matches a large
// CD-jewel panel with a static MiniCD and the two optional fields hidden.
void checkCard15 (GinjiArt& art)
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress noSticky;
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000., 512);
    hub->setExternalFrameClock (true);
    using Card = TrackCardModule;
    Card panel (*hub, true);
    panel.setBounds (0, 0, 616, 384);
    panel.setVisible (true);
    panel.setStyle (Card::Style::cdJewel);
    panel.setCoverStyle (Card::CoverStyle::spinningMiniCd);
    panel.setSpinMode (Card::SpinMode::paused);
    panel.setShowCoverSlotEnabled (true);
    panel.setShowBpmKeyEnabled (true);
    panel.setTrackTitle ("After the Arcade");
    panel.setProducerCredit ("DEMO CLUB");
    panel.setCustomBpm ({});
    panel.setCustomKey ({});
    const auto visit = [&] (int zone, Image& board, int row, std::array<int, 3> captures)
    {
        const auto base = render (panel);
        const auto area = zone == 1 ? panel.getCoverHitBounds() : zone == 2 ? panel.getTitleHitBounds()
                        : zone == 3 ? panel.getProducerHitBounds() : zone == 4 ? panel.getBpmHitBounds()
                        : panel.getKeyHitBounds();
        const auto bounds = Landing::floorBounds (panel);
        Landing actor;
        actor.dropAt (panel.localPointToGlobal (area.getCentre()));
        int elapsed = 0, column = 0;
        bool landed = false, planted = true, styled = true, touched = false;
        for (int n = 0; n < 650 && ! actor.playCycles(); ++n)
        {
            auto pt = panel.getLocalPoint (nullptr, actor.locate (panel, 1, .025, false));
            const auto cue = actor.lastCue();
            if (actor.pose.activity == Activity::land) landed = pt.y == bounds.getBottom() - 2;
            if (! actor.pose.live || actor.pose.play != Play::stamp || actor.pose.propFrame == 0) continue;
            planted &= landed && pt.y == bounds.getBottom() - 2;
            styled &= ! area.isEmpty() && actor.pose.zone == zone && cue.zone == zone && cue.anchored;
            if (zone == 4) styled &= cue.pattern[0] == 120;
            if (zone == 5) styled &= cue.pattern[0] == 3 && cue.pattern[1] == 1;
            if (column >= 3 || elapsed++ != captures[(size_t) column]) continue;
            auto img = base.createCopy();
            art.setMotion (actor);
            const auto sprite = art.frame ({}, 5, 0, 0.f, n * .025, 0, false, 0);
            {
                Graphics g (img);
                g.reduceClipRegion (actor.overlayBounds (1));
                actor.paintOverlay (g, 1, sprite);
                drawSprite (g, sprite, pt, 1);
            }
            touched |= changedPixels (base, img, area.expanded (4).getIntersection (bounds)) > 2;
            Graphics g (board);
            g.drawImageAt (img, column++ * panel.getWidth(), row * panel.getHeight());
        }
        if (! planted || ! styled || ! touched || column != 3)
            std::fprintf (stderr, "Card zone %d floor %d cue %d contact %d cels %d\n",
                          zone, planted, styled, touched, column);
        check (planted && styled && touched && column == 3 && actor.playCycles() == 1,
               "each song-card act starts from the selected field and returns to the floor");
    };
    Image story (Image::RGB, 3 * 616, 3 * 384, true, SoftwareImageType());
    visit (1, story, 0, { 44, 74, 239 });
    visit (2, story, 1, { 29, 93, 201 });
    visit (3, story, 2, { 58, 123, 184 });
    save (story, "card-story");
    panel.setSize (390, 178);
    panel.setCustomBpm ("120");
    panel.setCustomKey ("F#");
    panel.setShowCoverSlotEnabled (false);
    Image tools (Image::RGB, 3 * 390, 3 * 178, true, SoftwareImageType());
    visit (4, tools, 0, { 18, 61, 103 });
    visit (5, tools, 1, { 16, 50, 102 });
    panel.setStyle (Card::Style::compactBar);
    visit (2, tools, 2, { 54, 126, 203 });
    save (tools, "card-tags");
    Landing actor;
    actor.dropAt (panel.getTitleHitBounds().getCentre());
    const auto run = [&] (int count)
    {
        for (int i = 0; i < count; ++i) actor.locate (panel, 1, .025, false);
    };
    run (170);
    const auto before = actor.lastCue().variant;
    panel.setTrackTitle ("Another disc");
    render (panel);
    run (8);
    check (actor.lastCue().variant != before && actor.pose.propFrame == 0, "a new song releases the old prop");
    HostPlayheadSnapshot head {};
    head.valid = true;
    head.isPlaying = false;
    panel.setPlayheadOverrideForTest (true, head);
    panel.pollPlayheadChangeForTest();
    run (14);
    check (! actor.lastCue().active && ! actor.pose.live, "the card rests on a paused host");
    head.isPlaying = true;
    panel.setPlayheadOverrideForTest (true, head);
    panel.pollPlayheadChangeForTest();
    run (14);
    check (actor.lastCue().active && ! panel.getPeer(), "the card resumes with the host without a new window");
    std::printf ("Card 5 hit zones, 18 story frames, static CD, no cover, pause and song change\n");
}
