#pragma once

// Exercise existing, signal-following rooms with one common sample clock.
// Never drive a real audio device, mouse, window or operating-system timer.
void checkClassics16 (GinjiArt& art)
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress noSticky;
    AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto song = File::getCurrentWorkingDirectory().getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> src (formats.createReaderFor (song));
    check (src && src->numChannels == 2, "classic rooms load local music");
    if (! src || src->numChannels != 2) return;
    const auto rate = src->sampleRate;
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (rate, 512);
    hub->setExternalFrameClock (true);
    constexpr int hz = 40, w = 350, h = 216, scenes = 9;
    std::array<std::unique_ptr<ModulePanel>, scenes> panels;
    std::array<Landing, scenes> pets;
    int start[scenes] {}, captures[scenes] {};
    for (int j = 0; j < scenes; ++j)
    {
        auto& room = panels[(size_t) j];
        if (j < 5) room = std::make_unique<SpectrumModule> (*hub);
        else if (j == 5) room = std::make_unique<SpectrogramModule> (*hub);
        else if (j == 6) room = std::make_unique<StereoSpeakersModule> (*hub);
        else room = std::make_unique<VuMeterModule> (*hub);
        room->setBounds (0, 0, w, h);
        room->setVisible (true);
        room->setThemeExclusive (false);
        if (j < 5)
        {
            room->setParamValue ("fillStyle", j == 1 || j == 3 ? 5. : 4.);
            room->setParamValue ("direction", (double) std::max (0, j - 1));
        }
        if (j >= 7) room->setParamValue ("meterType", j - 7);
        render (*room);
        pets[j].dropAt ({j == 3 ? 52 : j == 4 ? w - 52 : 177, 82});
    }
    Image peaks (Image::RGB, 3 * w, 2 * h, true, SoftwareImageType());
    Image rain (Image::RGB, 3 * w, 3 * h, true, SoftwareImageType());
    Image classics (Image::RGB, 3 * w, 4 * h, true, SoftwareImageType());
    constexpr int rowHeight = 94;
    Image zoom (Image::RGB, 3 * 88, 6 * rowHeight, true, SoftwareImageType());
    AudioBuffer<float> data (2, (int) (rate / hz) + 2);
    int total = 0;
    for (int i = 0; i < 26 * hz && total < scenes * 3; ++i)
    {
        const auto at = (juce::int64) (i * rate / hz);
        const int length = (int) ((juce::int64) ((i+1) * rate / hz) - at);
        if (! src->read (&data, 0, length, (juce::int64) (31.8 * rate) + at, true, true))
        {
            check (false, "real sample read");
            return;
        }
        for (int k = 0; k < length; k += 512)
            hub->pushStereo (data.getReadPointer (0, k), data.getReadPointer (1, k), jmin (512, length - k), 2);
        hub->dispatchFrameNow (1. + i / (double) hz);
        const auto dataFrame = hub->getLatestFrame();
        if (! dataFrame) continue;
        const bool audio = std::max (data.getRMSLevel (0, 0, length), data.getRMSLevel (1, 0, length)) > .003f;
        for (int j = 0; j < scenes; ++j)
        {
            int& col = captures[j];
            if (col >= 3) continue;
            auto& panel = *panels[(size_t) j];
            if (! panel.isShowing())
                dynamic_cast<AnalyserHub::FrameListener&> (panel).onFrame (*dataFrame);
            if (i < hz) continue;
            auto& actor = pets[j];
            const auto pt = actor.locate (panel, 1, 1. / hz, audio);
            const auto& pose = actor.pose;
            bool take = false;
            if (j < 2)
            {
                if (pose.live && pose.play == Play::towers && pose.cueStep == col + 1)
                {
                    check (actor.overlayBounds (1).isEmpty(), "no additional stage on the crest");
                    take = true;
                }
            }
            else if (j == 5)
            {
                if (col == 0) take = actor.hasStar() && pose.activity == Activity::walk;
                else if (col == 1) take = actor.catches() == 1 && pose.activity == Activity::cheer;
                else
                {
                    if (! start[j] && actor.catches() >= 3 && pose.activity == Activity::cheer) start[j] = i;
                    take = start[j] && i >= start[j] + 49;
                    if (take) check (! actor.overlayBounds (1).isEmpty(), "third catch releases constellation");
                }
            }
            else
            {
                const bool playing = j == 6 ? pose.activity == Activity::drum
                    : j == 7 ? pose.activity == Activity::balance && pose.play == Play::none
                    : pose.live && pose.propFrame > 0 && pose.play == (j == 8 ? Play::traffic : Play::towers);
                if (! playing) { start[j] = 0; continue; }
                if (! start[j]) start[j] = i;
                const int elapsed = i - start[j];
                if (j == 6) take = elapsed == (col == 0 ? 9 : col == 1 ? 30 : 71);
                else if (j == 7) take = elapsed == (col * 44 + 1);
                else if (j == 8) take = elapsed == (col == 0 ? 34 : col == 1 ? 92 : 139);
                else take = elapsed == (col == 0 ? 58 : col == 1 ? 97 : 138);
                if (take && j >= 2 && j <= 4)
                    check (actor.lastCue().anchored && pt.y == Landing::floorBounds (panel).getBottom() - 2
                        && pose.style / 10 == j - 1, "sideways bands actually fire at a grounded resident");
            }
            if (! take) continue;
            auto img = render (panel);
            const auto before = img.createCopy();
            art.setMotion (actor);
            const auto sprite = art.frame ({}, j < 5 ? 5 : j <= 6 ? (j == 5 ? 0 : 2) : 1, 0, 0, i / (double) hz, 0, false, 0);
            {
                Graphics g (img);
                actor.paintOverlay (g, 1, sprite);
                if (j == 6 || (j == 5 && col == 2) || (j >= 2 && j <= 4))
                    check (changedPixels (before, img, actor.overlayBounds (1)) > 4, "visible impact follows the real signal");
                drawSprite (g, sprite, pt, 1);
                actor.paintForeground (g);
            }
            const int row = j < 2 ? j : j < 5 ? j - 2 : j - 5;
            { Graphics g (j < 2 ? peaks : j < 5 ? rain : classics); g.drawImageAt (img, col * w, row * h); }
            if (j < 2 || j >= 5)
            {
                Graphics g (zoom);
                g.drawImage (img, col * 88, (j < 2 ? j : j - 3) * rowHeight, 88, rowHeight,
                             jlimit (0, w - 88, pt.x - 44), jlimit (0, h - rowHeight, pt.y - (j == 5 ? 86 : 61)), 88, rowHeight);
            }
            ++col;
            ++total;
        }
    }
    save (peaks, "spectrum-peaks");
    save (rain, "spectrum-walls");
    save (classics, "classic-rooms");
    save (zoom.rescaled (zoom.getWidth() * 3, zoom.getHeight() * 3, Graphics::lowResamplingQuality), "classic-close");
    for (int i = 0; i < scenes; ++i)
        if (captures[i] != 3) std::fprintf (stderr, "Missing story %d only %d poses\n", i, captures[i]);
    check (total == 3 * scenes, "peak, wall, star, drum, dial and light-bar sequences complete");
    std::printf ("Classic rooms %d frames over %d scenes with local music\n", total, scenes);
}
