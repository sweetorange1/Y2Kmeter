#pragma once

// Use the shipped track for the five instrument stories. Keep the audio
// clock advancing while the pet is playing so a spike or a new note cannot
// quietly switch an actor to another part of the module.
void checkInstruments16 (GinjiArt& art)
{
    constexpr int w = 380, h = 224, hz = 40;
    constexpr double dt = 1. / hz;
    AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto song = File::getCurrentWorkingDirectory().getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (song));
    check (reader && reader->numChannels == 2, "stereo instrument test song");
    if (! reader || reader->numChannels != 2) return;
    auto hub = std::make_unique<AnalyserHub>();
    const double rate = reader->sampleRate;
    hub->prepare (rate, 512);
    hub->setExternalFrameClock (true);
    AudioBuffer<float> block (2, int (rate / hz) + 2);
    const ModuleType ids[] { ModuleType::phase, ModuleType::dynamics, ModuleType::harmonicRoll,
                             ModuleType::stereoField, ModuleType::stereoMap, ModuleType::stereoMap };
    std::array<std::unique_ptr<ModulePanel>, 6> panels;
    for (int i = 0; i < 6; ++i)
    {
        auto& panel = panels[(size_t) i];
        panel = makeInstrumentRoom (ids[i], *hub);
        panel->setBounds (0, 0, w, h);
        panel->setVisible (true);
        panel->setThemeExclusive (false);
        if (i == 0) for (const auto* id : { "itemGonio", "itemCorr", "itemWidth", "itemBal" }) panel->setParamValue (id, 1.);
        if (i == 1)
        {
            panel->setParamValue ("style", 0.);
            for (const auto* id : { "itemPeak", "itemRms", "itemDrShort", "itemDrInt", "itemCrest", "itemHist" })
                panel->setParamValue (id, 1.);
            panel->setParamValue ("histSpan", 1.);
            panel->setParamValue ("histStyle", 0.);
        }
        if (i == 2) for (const auto* id : { "itemRoll", "itemWheel", "itemTuner" }) panel->setParamValue (id, 1.);
        if (i == 3) panel->setParamValue ("dotShape", 2.);
        if (i >= 4) panel->setParamValue ("mode", i - 4);
        render (*panel);
    }

    struct Story
    {
        int panel, zone;
        Pt drop;
        Landing actor;
        bool landed = false, grounded = true, hit = false;
        int active = 0, captured = 0;
    };
    Story scenes[] {
        { 0, 1, { 65, 82 } }, { 1, 1, { 15, 80 } }, { 2, 3, { 298, 78 } },
        { 3, 0, { 190, 80 } }, { 4, 1, { 155, 68 } }, { 5, 2, { 205, 181 } },
        { 0, 3, { 124, 187 } }, { 1, 3, { 74, 80 } }, { 1, 8, { 315, 77 } },
        { 2, 1, { 11, 92 } }, { 2, 2, { 118, 94 } }, { 0, 4, { 195, 208 } }
    };
    Image albums[] {
        Image (Image::RGB, w * 3, h * 3, true, SoftwareImageType()),
        Image (Image::RGB, w * 3, h * 3, true, SoftwareImageType()),
        Image (Image::RGB, w * 3, h * 3, true, SoftwareImageType()),
        Image (Image::RGB, w * 3, h * 3, true, SoftwareImageType())
    };
    int count = 0;
    for (int n = -hz; n < hz * 12 && count < 36; ++n)
    {
        const auto start = (juce::int64) ((n + 19 * hz) * rate / hz);
        const int samples = (int) ((juce::int64) ((n + 19 * hz + 1) * rate / hz) - start);
        if (! reader->read (&block, 0, samples, start, true, true)) { check (false, "decode stereo scenes"); return; }
        for (int i = 0; i < samples; i += 512)
            hub->pushStereo (block.getReadPointer (0, i), block.getReadPointer (1, i), jmin (512, samples - i), 2);
        hub->dispatchFrameNow (2. + n * dt);
        const auto snapshot = hub->getLatestFrame();
        if (! snapshot) continue;
        for (auto& panel : panels)
            if (! panel->isShowing()) dynamic_cast<AnalyserHub::FrameListener&> (*panel).onFrame (*snapshot);
        if (n < 0) continue;

        for (int i = 0; i < 12; ++i)
        {
            auto& scene = scenes[i];
            if (scene.captured == 3) continue;
            auto& panel = *panels[(size_t) scene.panel];
            const auto bounds = Landing::floorBounds (panel);
            if (n == 0)
            {
                render (panel);
                if (scene.panel == 1)
                {
                    // Resolve the real meter columns and history canvas.
                    for (int x = 4; x < w - 4; x += 4)
                    {
                        Landing probe;
                        probe.dropAt ({ x, 88 });
                        probe.locate (panel, 1, dt, true);
                        const auto sample = probe.lastCue();
                        if (sample.zone != scene.zone) continue;
                        scene.drop = sample.region.getCentre().roundToInt();
                        break;
                    }
                }
                scene.actor.dropAt (scene.drop);
            }
            const auto feet = scene.actor.locate (panel, 1, dt, true);
            const auto& pose = scene.actor.pose;
            const auto cue = scene.actor.lastCue();
            const bool onFloor = feet.y == bounds.getBottom() - 2;
            scene.hit |= cue.anchored && cue.zone == scene.zone;
            if (pose.activity == Activity::land) scene.landed |= onFloor;
            if (scene.landed) scene.grounded &= onFloor && pose.activity != Activity::jump;
            if (! pose.live || pose.propFrame == 0 || pose.play == Play::none) continue;
            const int moments[] { 38, i == 1 ? 121 : 96, i == 0 ? 201 : 177 };
            if (++scene.active != moments[scene.captured]) continue;
            const auto extent = scene.actor.overlayBounds (1);
            check (scene.landed && scene.grounded && pose.zone == scene.zone
                    && ! extent.isEmpty() && bounds.contains (extent), "held story retains selected zone, floor and local clip");
            auto bg = render (panel);
            const auto before = bg.createCopy();
            art.setMotion (scene.actor);
            const auto cut = art.frame ({}, 5, 0, 0.f, n * dt, 0, false, 0);
            {
                Graphics g (bg);
                scene.actor.paintOverlay (g, 1, cut);
            }
            if (changedPixels (before, bg, extent) < 4)
                std::fprintf (stderr, "instrument drawing too small, scene %d stage %d\n", i, scene.captured);
            check (changedPixels (before, bg, extent) >= 4, "an instrument prop is visible without the sprite");
            { Graphics g (bg); drawSprite (g, cut, feet, 1); }
            Graphics g (albums[i / 3]);
            g.drawImageAt (bg, scene.captured * w, (i % 3) * h);
            ++scene.captured;
            ++count;
        }
    }
    for (int i = 0; i < 12; ++i)
    {
        const auto& scene = scenes[i];
        if (! scene.hit || scene.captured < 3 || scene.actor.lastCue().zone != scene.zone)
            std::fprintf (stderr, "instrument scene %d expect %d got %d, frames %d, source %d\n",
                          i, scene.zone, scene.actor.lastCue().zone, scene.captured, scene.hit);
        check (scene.hit && scene.captured == 3 && scene.grounded, "stereo story has a source, held action and resolution");
    }
    save (albums[0], "instrument-stories");
    save (albums[1], "stereo-stories");
    save (albums[2], "dynamics-stories");
    save (albums[3], "score-stories");
    std::printf ("Instrument rooms 12 zones, %d music frames across five modules\n", count);
}
