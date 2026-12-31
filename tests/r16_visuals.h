#pragma once

// Real music and peerless module layouts. Exercise the source -> gesture
// -> resolution sequence on all six projections and all eight stages.
void checkVisuals16 (GinjiArt& art)
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress noSticky;
    AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto song = File::getCurrentWorkingDirectory().getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (song));
    check (reader && reader->numChannels == 2, "visual rooms use local stereo music");
    if (! reader || reader->numChannels != 2) return;
    auto hub = std::make_unique<AnalyserHub>();
    const double rate = reader->sampleRate;
    hub->prepare (rate, 512);
    hub->setExternalFrameClock (true);
    auto ridge = makeInstrumentRoom (ModuleType::spectrogram3d, *hub);
    auto history = makeInstrumentRoom (ModuleType::waveform, *hub);
    auto stage = makeDeviceRoom (ModuleType::visualStage, *hub);
    auto milk = makeDeviceRoom (ModuleType::milkdrop, *hub);
    if (! ridge || ! history || ! stage || ! milk) { check (false, "visual modules exist"); return; }
    constexpr int w = 348, h = 214, hz = 40;
    for (auto* p : { ridge.get(), history.get(), stage.get(), milk.get() })
    {
        p->setBounds (0, 0, w, h);
        p->setVisible (true);
        p->setThemeExclusive (false);
    }
    history->setParamValue ("dual", 1.);
    history->setParamValue ("direction", 0.);
    AudioBuffer<float> data (2, (int) (rate / hz) + 2);
    for (int i = 0; i < hz * 2; ++i)
    {
        const auto from = (juce::int64) (rate * (24. + i / (double) hz));
        const int count = (int) ((juce::int64) (rate * (24. + (i + 1) / (double) hz)) - from);
        if (! reader->read (&data, 0, count, from, true, true)) { check (false, "visual music decode"); return; }
        for (int k = 0; k < count; k += 512)
            hub->pushStereo (data.getReadPointer (0, k), data.getReadPointer (1, k), jmin (512, count - k), 2);
        hub->dispatchFrameNow (1. + i / (double) hz);
        if (auto f = hub->getLatestFrame())
            for (auto* panel : { ridge.get(), history.get(), stage.get() })
                if (! panel->isShowing())
                    if (auto* listener = dynamic_cast<AnalyserHub::FrameListener*> (panel)) listener->onFrame (*f);
    }
    Image mountains (Image::RGB, 3 * w, 6 * h, true, SoftwareImageType());
    Image reels (Image::RGB, 3 * w, 2 * h, true, SoftwareImageType());
    Image gates (Image::RGB, 3 * w, 2 * h, true, SoftwareImageType());
    Image shows (Image::RGB, 3 * w, 8 * h, true, SoftwareImageType());
    std::set<juce::uint64> projections, performances;
    int cases = 0, anchors = 0, images = 0;
    const auto scene = [&] (ModulePanel& panel, Play kind, int style, int row, Image& board, Pt at)
    {
        const auto base = render (panel);
        Landing sample;
        sample.dropAt (at);
        sample.locate (panel, 1, .025, true);
        auto cue = sample.lastCue();
        if (kind == Play::prism)
        {
            // Offline projectM has no active preset. Override the single
            // atomic result only; there is no GL or catalog readback here.
            cue.variant = 14;
            cue.active = true;
            cue.style = style;
        }
        if (kind == Play::cart && row < 2)
            check (cue.zone == row + 1, "cart acquires the selected stereo lane");
        check (cue.play == kind && cue.active && cue.style == style && ! panel.getPeer(), "visual room and style");
        anchors += cue.anchored;
        RoomInput in;
        in.cue = cue;
        in.bounds = cue.bounds;
        in.hasAudio = true;
        Landing actor;
        actor.dropAt (at);
        int first = -1, captured = 0;
        bool landed = false, grounded = true;
        std::set<int> cels;
        for (int i = 0; i < 600 && actor.playCycles() == 0; ++i)
        {
            const auto pt = actor.advance (in, .025);
            if (actor.pose.activity == Activity::land) landed = pt.y == in.bounds.getBottom() - 2;
            if (landed) grounded &= pt.y == in.bounds.getBottom() - 2;
            if (actor.pose.play != kind || ! actor.pose.live || ! actor.pose.propFrame) continue;
            cels.insert (actor.pose.propFrame);
            if (first < 0) first = i;
            const int time = i - first;
            if (time != 49 && time != 118 && time != 202) continue;
            art.setMotion (actor);
            const auto sprite = art.frame ({}, 5, 0, 0.f, i * .025, 0, false, 0);
            Image ink (Image::ARGB, w, h, true, SoftwareImageType());
            {
                Graphics g (ink);
                actor.paintOverlay (g, 1, sprite);
                drawSprite (g, sprite, pt, 1);
            }
            if (captured == 1 && (kind == Play::ski || kind == Play::orbit))
            {
                juce::uint64 sig = 0;
                for (int y = h - 76; y < h; ++y)
                    for (int x = std::max (0, pt.x - 72); x < std::min (w, pt.x + 72); ++x)
                        sig = 131u * sig + ink.getPixelAt (x,y).getARGB();
                (kind == Play::ski ? projections : performances).insert (sig);
            }
            Graphics g (board);
            if (kind == Play::prism)
            {
                // A headless panel has no projectM editor. Present only
                // the foreground for this sheet, on a neutral backdrop.
                g.setColour (Colour (0xff1a182b));
                g.fillRect (w * captured + 1, row * h + 1, w - 2, h - 2);
            }
            else g.drawImageAt (base, w * captured, row * h);
            g.drawImageAt (ink, w * captured, row * h);
            ++captured; ++images;
        }
        check (captured == 3 && landed && grounded && actor.playCycles() == 1 && cels.size() == 4,
               "visual room lands, reacts, resolves and returns without levitation");
        ++cases;
    };
    for (int i = 0; i < 6; ++i)
    {
        ridge->setParamValue ("renderStyle", i);
        scene (*ridge, Play::ski, i, i, mountains, { 138, 78 });
    }
    for (int i = 0; i < 8; ++i)
    {
        stage->setParamValue ("polar_mode", i);
        scene (*stage, Play::orbit, i, i, shows, { 130, 82 });
    }
    history->setParamValue ("symmetric", 0.);
    scene (*history, Play::cart, 4, 0, reels, { 133, 55 });
    scene (*history, Play::cart, 4, 1, reels, { 158, 182 });
    scene (*milk, Play::prism, 0, 0, gates, { 103, 71 });
    scene (*milk, Play::prism, 2, 1, gates, { 221, 87 });
    save (gates, "visual16prism");
    save (mountains, "visual16mountains");
    save (shows, "visual16stage");
    save (reels, "visual16tapes");
    std::printf ("Visuals16 scenes %d anchors %d frames %d distinct projections %d shows %d\n",
                 cases, anchors, images, (int) projections.size(), (int) performances.size());
    check (projections.size() == 6 && performances.size() == 8, "six distinct mountain acts and eight distinct stage acts");
    check (anchors >= 16 && cases == 18 && images == 54, "sample the visible projections and stereo tracks");
}
