#pragma once

// Feed the shipped demo through the production loudness analyser. Keep three
// real panels open on the same music, with no peer or audio output device.
void checkLadderRooms (GinjiArt& art)
{
    AudioFormatManager formats;
    formats.registerBasicFormats();
    auto song = File::getCurrentWorkingDirectory().getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (song));
    check (reader && reader->numChannels == 2, "ladder has the local stereo demo");
    if (! reader || reader->numChannels != 2) return;
    constexpr int hz = 40;
    const double rate = reader->sampleRate;
    const auto offset = (juce::int64) (16.21 * rate);
    AudioBuffer<float> block (2, (int) (rate / hz) + 2);
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (rate, 512);
    hub->setExternalFrameClock (true);

    std::array<std::unique_ptr<LoudnessModule>, 3> panels;
    Landing pets[3];
    bool landed[3] {}, first[3] {}, second[3] {};
    int floor[3] {}, climbX = 0, climbY = 0, facing = 0, steps = 0, held = 0, longest = 0;
    bool stepped = true, aligned = true, grounded = true, slid = false, returned = false;
    for (int j = 0; j < 3; ++j)
    {
        auto& panel = panels[j];
        panel = std::make_unique<LoudnessModule> (*hub);
        panel->setBounds (0, 0, 328, 304);
        panel->setVisible (true);
        panel->setParamValue ("style", j == 1 ? 1. : 0.);
        panel->setThemeExclusive (j == 2);
        const auto area = Landing::floorBounds (*panel);
        floor[j] = area.getBottom() - 2;
        // Near the first M column, the final RMS readout and the primary dial.
        pets[j].dropAt ({area.getX() + (j == 0 ? 36 : j == 1 ? 185 : 70), area.getY() + 60});
    }

    for (int n = 0; n < 17 * hz; ++n)
    {
        const auto at = (juce::int64) (n * rate / hz);
        const int count = (int) ((juce::int64) ((n + 1) * rate / hz) - at);
        if (! reader->read (&block, 0, count, offset + at, true, true))
        {
            check (false, "decode local ladder test audio");
            return;
        }
        for (int k = 0; k < count; k += 512)
            hub->pushStereo (block.getReadPointer (0, k), block.getReadPointer (1, k), jmin (512, count - k), 2);
        hub->dispatchFrameNow (1. + n / (double) hz);
        const auto frame = hub->getLatestFrame();
        if (! frame || ! frame->has (AnalyserHub::Kind::Loudness))
        {
            check (false, "ladder receives analysed loudness");
            return;
        }
        const bool audio = jmax (block.getRMSLevel (0, 0, count), block.getRMSLevel (1, 0, count)) > .003f;
        for (int j = 0; j < 3; ++j)
        {
            auto& panel = *panels[j];
            if (! panel.isShowing()) panel.onFrame (*frame);
            if (n < hz) continue;
            auto& motion = pets[j];
            const auto pt = motion.locate (panel, 1, 1. / hz, audio);
            const auto& p = motion.pose;
            const auto cue = motion.lastCue();
            if (p.activity == Activity::land && pt.y == floor[j]) landed[j] = true;
            if (j != 0 && landed[j]) grounded &= pt.y == floor[j];
            if (j == 0 && slid && pt.y == floor[j]) returned = true;
            if (p.play != Play::lift || ! p.live || p.propFrame == 0) continue;
            aligned &= landed[j] && cue.style == j && std::abs (p.facing) == 1;
            const auto capture = [&] (const String& name)
            {
                if (shots == File()) return;
                auto img = render (panel);
                art.setMotion (motion);
                const auto sprite = art.frame ({}, 5, 0, 0.f, n / (double) hz, 0, false, 0);
                {
                    Graphics g (img);
                    motion.paintOverlay (g, 1, sprite);
                    drawSprite (g, sprite, pt, 1);
                    motion.paintForeground (g);
                }
                save (img, "ladder-" + name);
            };
            if (j == 0 && ! returned)
            {
                if (p.variant == 3 && ! slid)
                {
                    capture ("slide");
                    slid = true;
                }
                if (p.variant != 0 || p.activity != Activity::grab || pt.y >= floor[j]) continue;
                if (steps == 0)
                {
                    climbX = pt.x;
                    facing = p.facing;
                }
                const int pitch = cue.variant;
                aligned &= cue.anchored && pitch >= 2 && pitch <= 7
                           && std::abs (pt.x - cue.anchor.x) <= 1 && pt.x == climbX && facing == p.facing;
                if (steps == 0 || pt.y != climbY)
                {
                    if (steps > 0) stepped &= climbY - pt.y == pitch && held >= 12;
                    climbY = pt.y;
                    held = 0;
                    ++steps;
                    if (steps == 4 || steps == 7) capture ("step-" + String (steps));
                }
                longest = jmax (longest, ++held);
            }
            if (p.variant != j) continue;
            if (j != 0 && ! second[j] && p.propFrame == 2) capture (j == 1 ? "slip" : "dial-slip");
            first[j] |= p.propFrame == 1;
            second[j] |= p.propFrame == 2;
        }
    }
    for (int j = 0; j < 3; ++j)
        check (landed[j] && first[j] && second[j] && ! panels[j]->getPeer(), "each loudness style lands and uses both poses");
    check (aligned && stepped && steps >= 14 && longest >= 18, "ladder holds each real LED step with a stable column and facing");
    check (slid && returned, "ladder slides down and returns to the floor");
    check (grounded, "numeric readout and themed dial stay on the ground");
    // Sample real drop points, including the same enabled sections stacked
    // on a narrow panel. The selected row survives the fall to the floor.
    const auto zoneAt = [] (ModulePanel& panel, int x, int y)
    {
        Landing land;
        const auto r = Landing::floorBounds (panel);
        land.dropAt (r.getPosition() + Pt (x, y));
        land.locate (panel, 1, .025, true);
        const int z = land.lastCue().zone;
        for (int n = 0; n < 96; ++n) land.locate (panel, 1, .025, true);
        check (land.lastCue().zone == z, "original drop selects a stable subregion");
        return z;
    };
    check (zoneAt (*panels[0], 25, 55) == 1 && zoneAt (*panels[0], 90, 55) == 2
        && zoneAt (*panels[0], 150, 55) == 3 && zoneAt (*panels[0], 210, 55) == 6
        && zoneAt (*panels[0], 265, 55) == 7, "M S I RMS columns retain their own identity");
    check (zoneAt (*panels[1], 110, 25) == 10 && zoneAt (*panels[1], 110, 224) == 14,
           "numeric rows follow drop height");
    DynamicsModule dyn (*hub);
    dyn.setBounds (0, 0, 592, 304);
    dyn.setVisible (true);
    dyn.setParamValue ("style", 0.);
    check (zoneAt (dyn, 22, 55) == 1 && zoneAt (dyn, 110, 55) == 3
           && zoneAt (dyn, 245, 44) == 5 && zoneAt (dyn, 245, 145) == 6
           && zoneAt (dyn, 245, 224) == 7 && zoneAt (dyn, 475, 55) >= 8,
           "peak RMS DR and history are separate regions");
    dyn.setBounds (0, 0, 152, 338);
    check (zoneAt (dyn, 30, 40) <= 4 && zoneAt (dyn, 30, 150) == 6 && zoneAt (dyn, 30, 245) >= 8,
           "narrow dynamics uses the real vertical stack");
    for (auto id : { "itemPeak", "itemRms", "itemDrShort", "itemDrInt", "itemCrest" })
        dyn.setParamValue (id, 0.);
    check (zoneAt (dyn, 28, 19) >= 8, "history alone owns the entire plot");
    std::printf ("Ladder: %d rungs, longest hold %d frames, slide %d, floor %d, grounded %d\n",
                 steps, longest, slid, returned, grounded);
}
