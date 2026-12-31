#pragma once

// Keep the same pet and the same real panel throughout the mode changes.
// Where installed, drive the scope from the project's local stereo demo,
// decoded directly to the analyser. CI without the demo uses its sample fixture.
void checkScatterRooms (GinjiArt& art)
{
    using Mode = OscilloscopeModule::DisplayMode;
    constexpr int hz = 40;
    AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto music = File::getCurrentWorkingDirectory()
        .getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (music));
    if (music.existsAsFile())
        check (reader && reader->numChannels == 2, "decode the stereo scope example");
    const double rate = reader ? reader->sampleRate : 48000.;
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (rate, 512);
    hub->setExternalFrameClock (true);
    auto panel = std::make_unique<OscilloscopeModule> (*hub);
    panel->setBounds (0, 0, 400, 228);
    panel->setVisible (true);
    auto f = std::make_unique<AnalyserHub::FrameSnapshot>();
    AudioBuffer<float> block (2, (int) (rate / hz) + 2);
    int tick = 0;
    const auto feed = [&]
    {
        const int index = tick++;
        if (! reader)
        {
            feedRoom (*hub, *f, index, true);
            panel->onFrame (*f);
            return true;
        }

        const auto begin = (juce::int64) ((index + 16 * hz) * rate / hz);
        const auto end = (juce::int64) ((index + 16 * hz + 1) * rate / hz);
        const int n = (int) (end - begin);
        check (reader->read (&block, 0, n, begin, true, true), "read local scope audio");
        for (int k = 0; k < n; k += 512)
            hub->pushStereo (block.getReadPointer (0, k), block.getReadPointer (1, k), jmin (512, n - k), 2);
        hub->dispatchFrameNow (1. + index / (double) hz);
        const auto frame = hub->getLatestFrame();
        if (! frame) { check (false, "scope receives an audio snapshot"); return false; }
        if (! panel->isShowing()) panel->onFrame (*frame);
        return jmax (block.getRMSLevel (0, 0, n), block.getRMSLevel (1, 0, n)) > .003f;
    };

    panel->setThemeExclusive (false);
    panel->setDisplayMode (Mode::waveform);
    for (int i = 0; i < hz; ++i) feed();
    render (*panel);
    Landing pet;
    const auto bounds = Landing::floorBounds (*panel);
    const int floor = bounds.getBottom() - 2;
    pet.dropAt ({ bounds.getCentreX() - 16, bounds.getY() + 48 });
    bool mounted = false;
    for (int i = 0; i < 11 * hz && ! mounted; ++i)
    {
        const auto feet = pet.locate (*panel, 1, 1. / hz, feed());
        mounted = pet.pose.play == Play::rope && pet.pose.style == 0 && pet.pose.live
               && pet.pose.propFrame == 1 && pet.pose.activity != Activity::jump && feet.y < floor - 4;
    }
    check (mounted && pet.overlayBounds (1).isEmpty(), "start on the actual waveform with no synthetic rail");

    for (int style : { 1, 2 })
    {
        panel->setDisplayMode (style == 1 ? Mode::xy : Mode::lissajous);
        const std::array<int, 3> sampleFrames = style == 1 ? std::array<int, 3> { 60, 120, 185 }
                                                           : std::array<int, 3> { 16, 65, 146 };
        int start = -1, firstFloor = -1, captured = 0, airborne = 0;
        bool anchored = false, secondPose = false;
        for (int i = 0; i < 12 * hz && captured < 3; ++i)
        {
            const auto feet = pet.locate (*panel, 1, 1. / hz, feed());
            const auto cue = pet.lastCue();
            anchored |= cue.style == style && cue.anchored && bounds.toFloat().contains (cue.anchor);
            if (feet.y == floor && firstFloor < 0) firstFloor = i;
            if (i >= 100 && (feet.y != floor || pet.pose.activity == Activity::jump)) ++airborne;
            if (pet.pose.play != Play::rope || pet.pose.style != style || ! pet.pose.live) continue;
            if (start < 0 && pet.pose.propFrame == 1) start = i;
            secondPose |= pet.pose.propFrame == 2;
            if (start < 0 || i - start != sampleFrames[(size_t) captured]) continue;
            check (feet.y == floor && pet.pose.activity != Activity::jump, "scatter hand trick stays on the floor");
            auto img = render (*panel);
            const auto before = img.createCopy();
            art.setMotion (pet);
            const auto sprite = art.frame ({}, 5, 0, 0.f, tick / (double) hz, 0, false, 0);
            {
                Graphics g (img);
                pet.paintOverlay (g, 1, sprite);
            }
            check (changedPixels (before, img, pet.overlayBounds (1)) > 3, "visible jar or spool at the wrist");
            { Graphics g (img); drawSprite (g, sprite, feet, 1); }
            save (img, String ("scatter-") + String (style) + "-" + String (++captured));
        }
        std::printf ("Scatter %d music %d first floor %d start %d airborne %d captures %d\n",
                     style, reader != nullptr, firstFloor, start, airborne, captured);
        check (firstFloor >= 0 && firstFloor <= 100 && airborne == 0, "grounded within 2.5s after switching scope mode");
        check (anchored && secondPose && captured == 3, "each scatter style uses a real light and its own complete gesture");
    }

    // This skin draws a waveform even when the selector still reads Lissajous.
    panel->setThemeExclusive (true);
    for (int i = 0; i < hz; ++i) pet.locate (*panel, 1, 1. / hz, feed());
    check (pet.lastCue().style == 0 && pet.overlayBounds (1).isEmpty(), "theme waveform retires the scatter props");
}
