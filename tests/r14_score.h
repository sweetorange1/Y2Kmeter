#pragma once

// Eight drops onto two live panels. The two rows of the contact sheet use
// the actual panel backgrounds and a 1x sprite, with no native window.
void checkScoreZones (GinjiArt& art)
{
    constexpr int w = 380, h = 224, hz = 40;
    constexpr double dt = 1. / hz;
    AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto song = File::getCurrentWorkingDirectory()
        .getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (song));
    check (reader && reader->numChannels == 2, "score zones have the local stereo demo");
    if (! reader || reader->numChannels != 2) return;
    const auto rate = reader->sampleRate;
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (rate, 512);
    hub->setExternalFrameClock (true);
    auto phasePanel = std::make_unique<PhaseModule> (*hub);
    auto piano = std::make_unique<HarmonicRollModule> (*hub);
    ModulePanel* panels[] { phasePanel.get(), piano.get() };
    const char* phaseIds[] { "itemGonio", "itemCorr", "itemWidth", "itemBal" };
    const char* scoreIds[] { "itemRoll", "itemWheel", "itemTuner" };
    for (auto* panel : panels)
    {
        panel->setThemeExclusive (false);
        panel->setBounds (0, 0, w, h);
        panel->setVisible (true);
    }
    for (auto id : phaseIds) phasePanel->setParamValue (id, 1.);
    for (auto id : scoreIds) piano->setParamValue (id, 1.);
    phasePanel->setParamValue ("gonioStyle", 0.);
    for (auto* panel : panels) render (*panel);

    // All eight residents hear the same decoded frame; none outputs audio.
    AudioBuffer<float> block (2, (int) (rate / hz) + 2);
    int tick = 0;
    const auto feed = [&]
    {
        const auto start = (juce::int64) ((tick + 18 * hz) * rate / hz);
        const int n = (int) ((juce::int64) ((tick + 18 * hz + 1) * rate / hz) - start);
        if (! reader->read (&block, 0, n, start, true, true)) return false;
        for (int k = 0; k < n; k += 512)
            hub->pushStereo (block.getReadPointer (0, k), block.getReadPointer (1, k), jmin (512, n - k), 2);
        hub->dispatchFrameNow (1. + tick++ * dt);
        auto frame = hub->getLatestFrame();
        if (! frame) return false;
        for (auto* panel : panels)
            if (! panel->isShowing()) dynamic_cast<AnalyserHub::FrameListener&> (*panel).onFrame (*frame);
        return true;
    };
    for (int n = 0; n < hz; ++n)
        if (! feed()) { check (false, "score analyser warm-up"); return; }

    const auto sample = [&] (ModulePanel& panel, Pt drop)
    {
        Landing probe;
        probe.dropAt (drop);
        probe.locate (panel, 1, dt, true);
        return probe.lastCue();
    };
    struct Visit
    {
        Landing pet;
        Pt drop;
        bool landed = false, grounded = true, ready = false, anchored = false, captured = false;
        int held = 0;
    };
    std::array<Visit, 8> visits;
    Image board (Image::RGB, 4 * w, 2 * h, true, SoftwareImageType());
    for (int row = 0; row < 2; ++row)
    {
        auto& panel = *panels[row];
        const auto bounds = Landing::floorBounds (panel);
        // The normal-sized phase panel has two plots over two thin bar
        // rows. The score has keys and roll on the left, wheel above tuner.
        const int left = bounds.getX(), top = bounds.getY(), bottom = bounds.getBottom();
        const Pt positions[] {
            { left + 65, top + 50 }, { bounds.getRight() - 70, top + 50 },
            { left + 125, bottom - 36 }, { left + 230, bottom - 14 },
            { left + 10, top + 70 }, { left + 114, top + 68 },
            { bounds.getRight() - 80, top + 49 }, { bounds.getRight() - 80, bottom - 36 }
        };
        for (int i = 0; i < 4; ++i)
        {
            auto& visit = visits[(size_t) (4 * row + i)];
            visit.drop = positions[4 * row + i];
            const auto cue = sample (panel, visit.drop);
            check (cue.zone == i + 1 && cue.region.contains (visit.drop.toFloat()), "drop selects the painted subpanel");
            visit.pet.dropAt (visit.drop);
        }
    }

    std::set<std::vector<juce::uint32>> signatures;
    for (int n = 0; n < 12 * hz && signatures.size() < 8; ++n)
    {
        if (! feed()) { check (false, "decode score zone music"); return; }
        for (size_t i = 0; i < visits.size(); ++i)
        {
            auto& v = visits[i];
            if (v.captured) continue;
            auto& panel = *panels[i / 4];
            const auto p = v.pet.locate (panel, 1, dt, true);
            const auto cue = v.pet.lastCue();
            const auto& pose = v.pet.pose;
            const int floor = Landing::floorBounds (panel).getBottom() - 2;
            v.anchored |= cue.anchored;
            if (pose.activity == Activity::land) v.landed = p.y == floor;
            if (v.landed) v.grounded &= p.y == floor && pose.activity != Activity::jump;
            if (! pose.live || pose.play != (i < 4 ? Play::mirror : Play::keys)) continue;
            v.ready |= pose.propFrame == 1;
            if (pose.propFrame != 2 || ++v.held < 13) continue;
            check (pose.zone == (int) (i % 4) + 1 && cue.zone == pose.zone, "feet cannot change the chosen instrument");
            auto bg = render (panel);
            art.setMotion (v.pet);
            const auto cut = art.frame ({}, 5, 0, 0.f, n * dt, 0, false, 0);
            Image layer (Image::ARGB, w, h, true, SoftwareImageType());
            {
                Graphics g (layer);
                v.pet.paintOverlay (g, 1, cut);
                drawSprite (g, cut, p, 1);
            }
            std::vector<juce::uint32> pixels;
            for (int y = -45; y <= 0; ++y)
                for (int x = -32; x <= 32; ++x)
                {
                    const int u = p.x + (pose.facing < 0 ? -1 - x : x);
                    pixels.push_back (layer.getBounds().contains (u, p.y + y)
                        ? layer.getPixelAt (u, p.y + y).getARGB() : 0u);
                }
            signatures.insert (std::move (pixels));
            Graphics g (board);
            const int x0 = (int) (i % 4) * w, y0 = (int) (i / 4) * h;
            g.drawImageAt (bg, x0, y0);
            g.drawImageAt (layer, x0, y0);
            v.captured = true;
        }
    }
    for (size_t i = 0; i < visits.size(); ++i)
    {
        const auto& v = visits[i];
        std::printf ("Score zone %d landed %d ground %d ready %d anchor %d pose %d\n",
                     (int) i, v.landed, v.grounded, v.ready, v.anchored, v.captured);
        check (v.landed && v.grounded && v.ready && v.captured, "distinct floor act with two held poses");
        if (i < 4) check (v.anchored, "phase reports real marker geometry");
    }
    check (signatures.size() == 8, "eight different score and phase foregrounds");
    save (board, "score-zones");

    // Change both live panels in mid-gesture. The old grip must disappear
    // at the next sample and a new action must start on the same floor.
    phasePanel->setParamValue ("gonioStyle", 1.);
    piano->setParamValue ("itemRoll", 0.);
    for (int i : { 0, 5 })
    {
        auto& pet = visits[(size_t) i].pet;
        auto& panel = *panels[i / 4];
        const int floor = Landing::floorBounds (panel).getBottom() - 2;
        bool retired = false, resumed = false, grounded = true;
        for (int n = 0; n < 6 * hz && ! resumed; ++n)
        {
            const auto foot = pet.locate (panel, 1, dt, true);
            grounded &= foot.y == floor;
            retired |= pet.pose.play == Play::none;
            resumed = retired && pet.pose.live && pet.pose.style == 1 && pet.pose.propFrame == 1;
        }
        check (grounded && resumed, "zone style change releases the old grip and resumes on the floor");
    }

    // Remove neighbouring plots and repeat the drop in the remaining pane.
    for (int i = 0; i < 4; ++i)
    {
        phasePanel->setParamValue (phaseIds[i], 1.);
        for (auto id : phaseIds) if (id != phaseIds[i]) phasePanel->setParamValue (id, 0.);
        render (*phasePanel);
        check (sample (*phasePanel, { w / 2, h / 2 }).zone == i + 1, "single phase zone remains reachable");
    }
    for (int i = 0; i < 3; ++i)
    {
        piano->setParamValue (scoreIds[i], 1.);
        for (auto id : scoreIds) if (id != scoreIds[i]) piano->setParamValue (id, 0.);
        render (*piano);
        check (sample (*piano, { w / 2, h / 2 }).zone == i + 2, "single score zone remains reachable");
        if (i == 0)
        {
            piano->pressPianoKey (69);
            const auto key = sample (*piano, { 12, h / 2 });
            piano->releasePianoKey();
            check (key.zone == 1 && key.variant == 69 && key.anchored, "a real key press outranks the roll history");
        }
    }
}
