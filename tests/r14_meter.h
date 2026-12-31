#pragma once

void checkMeterRooms (GinjiArt& art)
{
    struct Case { ModuleType type; Play game; const char* control; int initial, alternate; };
    constexpr Case cases[] {
        { ModuleType::liquidChrome, Play::chrome, nullptr, 0, 0 },
        { ModuleType::spectrogram3d, Play::ski, "renderStyle", 0, 4 },
        { ModuleType::waveform, Play::cart, "dual", 0, 1 },
        { ModuleType::wovenScope, Play::scarf, "stylePreset", 1, 3 },
        { ModuleType::phase, Play::mirror, "gonioStyle", 0, 1 },
        { ModuleType::dynamics, Play::spring, "style", 0, 2 },
        { ModuleType::stereoField, Play::beam, "dotShape", 0, 2 },
        { ModuleType::stereoMap, Play::cable, "mode", 0, 1 },
        { ModuleType::harmonicRoll, Play::keys, "itemRoll", 1, 0 }
    };
    constexpr int w = 336, h = 204, hz = 40;
    constexpr double dt = 1. / hz;
    constexpr size_t count = sizeof (cases) / sizeof (cases[0]);
    AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto song = File::getCurrentWorkingDirectory().getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (song));
    check (reader && reader->numChannels == 2, "meter rooms have local stereo audio");
    if (! reader || reader->numChannels != 2) return;
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (reader->sampleRate, 512);
    hub->setExternalFrameClock (true);
    std::array<std::unique_ptr<ModulePanel>, count> panels;
    for (size_t i = 0; i < count; ++i)
    {
        const auto& c = cases[i];
        auto& panel = panels[i];
        panel = makeInstrumentRoom (c.type, *hub);
        if (! panel) panel = makeDeviceRoom (c.type, *hub);
        if (! panel) { check (false, "meter factory"); return; }
        panel->setBounds (0, 0, w, h);
        panel->setVisible (true);
        panel->setThemeExclusive (false);
        if (c.game == Play::mirror) panel->setParamValue ("itemGonio", 1.);
        if (c.game == Play::keys) panel->setParamValue ("itemWheel", 1.);
        if (c.game == Play::cart) panel->setParamValue ("direction", 0.);
        if (c.control) panel->setParamValue (c.control, c.initial);
    }

    // Real frame snapshots seed the contact points and the backgrounds.
    // Replay a fixed cue per act to isolate choreography from signal jitter.
    const auto rate = reader->sampleRate;
    AudioBuffer<float> audio (2, (int) (rate / hz) + 2);
    for (int n = 0; n < 2 * hz; ++n)
    {
        const auto at = (juce::int64) (n * rate / hz);
        const auto samples = (int) ((juce::int64) ((n + 1) * rate / hz) - at);
        if (! reader->read (&audio, 0, samples, (juce::int64) (rate * 18.) + at, true, true))
        { check (false, "meter room audio decode"); return; }
        for (int k = 0; k < samples; k += 512)
            hub->pushStereo (audio.getReadPointer (0, k), audio.getReadPointer (1, k), jmin (512, samples - k), 2);
        hub->dispatchFrameNow (1. + n * dt);
        auto snapshot = hub->getLatestFrame();
        if (! snapshot) { check (false, "meter room audio analysis"); return; }
        for (auto& panel : panels)
            if (! panel->isShowing())
                if (auto* listener = dynamic_cast<AnalyserHub::FrameListener*> (panel.get()))
                    listener->onFrame (*snapshot);
    }

    Image board (Image::RGB, 3 * w, 3 * h, true, SoftwareImageType());
    Image chrome (Image::RGB, 7 * 192, 150, true, SoftwareImageType());
    std::set<std::vector<int>> paths;
    std::set<std::vector<juce::uint32>> looks, metal;
    int switches = 0;
    for (size_t i = 0; i < count; ++i)
    {
        const auto& c = cases[i];
        auto& panel = *panels[i];
        if (c.game == Play::scarf) checkWeaveZones (art, panel);
        auto background = render (panel);
        const auto sense = [&]
        {
            Landing probe;
            probe.locate (panel, 1, dt, true);
            return probe.lastCue();
        };
        RoomInput in;
        in.bounds = Landing::floorBounds (panel);
        in.cue = sense();
        in.hasAudio = true;
        check (in.cue.play == c.game && in.cue.active && ! panel.getPeer(), "meter room reads a live panel without a window");
        const int floor = in.bounds.getBottom() - 2;
        Landing actor;
        actor.dropAt (in.bounds.getCentre());
        std::vector<int> path, sequence;
        int origin = 0, previous = 0, held = 0;
        bool landed = false, grounded = true, found = false;
        for (int n = 0; n < 14 * hz && actor.playCycles() == 0; ++n)
        {
            const auto pt = actor.advance (in, dt);
            const auto& pose = actor.pose;
            if (pose.activity == Activity::land && pt.y == floor) landed = true;
            if (landed) grounded &= pt.y == floor && pose.activity != Activity::jump;
            const int cel = pose.propFrame;
            if (pose.play != c.game || ! pose.live || cel == 0) continue;
            if (path.empty()) origin = pt.x;
            if (path.size() < 4 * hz) path.push_back (std::abs (pt.x - origin));
            if (cel != previous) { sequence.push_back (cel); previous = cel; held = 0; }
            if (++held != 10) continue;
            const bool thumbnail = ! found && cel == (c.game == Play::chrome ? 5 : 2);
            if (! thumbnail && c.game != Play::chrome) continue;

            art.setMotion (actor);
            const auto cut = art.frame ({}, 5, 0, 0.f, n * dt, 0, false, 0);
            Image foreground (Image::ARGB, w, h, true, SoftwareImageType());
            {
                Graphics g (foreground);
                actor.paintOverlay (g, 1, cut);
                drawSprite (g, cut, pt, 1);
            }
            // Compare only local artwork. A different panel, x position or
            // facing direction alone must not count as a new interaction.
            std::vector<juce::uint32> pixels;
            for (int y = -48; y < 2; ++y)
                for (int x = -60; x < 60; ++x)
                    pixels.push_back (foreground.getPixelAt (pt.x + (pose.facing < 0 ? -1 - x : x), pt.y + y).getARGB());
            auto image = background.createCopy();
            { Graphics g (image); g.drawImageAt (foreground, 0, 0); }
            if (thumbnail)
            {
                looks.insert (pixels);
                Graphics g (board);
                g.drawImageAt (image, (int) (i % 3) * w, (int) (i / 3) * h);
                found = true;
            }
            if (c.game == Play::chrome && sequence.size() <= 7)
            {
                metal.insert (pixels);
                Graphics g (chrome);
                g.setImageResamplingQuality (Graphics::lowResamplingQuality);
                g.drawImage (image, ((int) sequence.size() - 1) * 192, 0, 192, 150, pt.x - 32, pt.y - 48, 64, 50);
            }
        }
        paths.insert (path);
        check (landed && grounded && found && actor.playCycles() > 0, "each meter act starts after landing and stays on the floor");
        if (c.game == Play::chrome)
            check (sequence == std::vector<int> { 1, 2, 4, 5, 6, 7, 3 } && metal.size() == 7,
                   "liquid chrome visibly traps, struggles and peels away in seven held poses");

        // Change the real panel's style while the first prop is in use.
        Landing interrupted;
        interrupted.dropAt (in.bounds.getCentre());
        Pt prior;
        for (int n = 0; n < 8 * hz; ++n)
        {
            prior = interrupted.advance (in, dt);
            if (interrupted.pose.play == c.game && interrupted.pose.propFrame == 2) break;
        }
        check (interrupted.pose.propFrame == 2, "live gesture reached before interruption");
        if (c.control)
        {
            panel.setParamValue (c.control, c.alternate);
            const auto fresh = sense();
            check (fresh.style != in.cue.style, "panel style changes the interaction cue");
            in.cue = fresh;
            const auto now = interrupted.advance (in, dt);
            check (now == prior && interrupted.pose.play == Play::none, "style switch retires the old prop without teleporting");
            for (int n = 0; n < 7 * hz; ++n)
            {
                const auto pt = interrupted.advance (in, dt);
                grounded &= pt.y == floor;
                const auto& p = interrupted.pose;
                if (p.live && p.play == c.game && p.style == fresh.style && p.propFrame == 1) { ++switches; break; }
            }
        }
        in.hasAudio = in.cue.active = false;
        bool settled = false;
        for (int n = 0; n < 7 * hz; ++n)
        {
            const auto pt = interrupted.advance (in, dt);
            grounded &= pt.y == floor;
            settled |= ! interrupted.pose.live && interrupted.pose.play == c.game && interrupted.pose.propFrame == 1;
        }
        check (grounded && settled && ! interrupted.pose.live, "quiet transition clears the active gesture on the floor");
    }
    check (paths.size() == count && looks.size() == count, "nine different motion paths and nine different foreground acts");
    check (switches == 8, "all alternate instrument styles resume on the ground");
    std::printf ("Meter rooms: %d paths, %d props, %d chrome poses, %d style changes\n",
                 (int) paths.size(), (int) looks.size(), (int) metal.size(), switches);
    save (board, "meter-rooms");
    save (chrome, "meter-chrome");
}
