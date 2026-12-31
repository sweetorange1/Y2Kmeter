#pragma once

// Exercise the complete component stack on a last-row drop. In particular
// a foreground slip must paint in front of the resident even on a partial
// repaint; the room still owns the click, and a style switch clears it.
void checkHostedReceipt15 (LoudnessModule& panel)
{
    ModuleWorkspace ws;
    Component stage, canvas;
    canvas.setBounds (0, 0, panel.getWidth(), panel.getHeight());
    canvas.setVisible (true);
    canvas.addAndMakeVisible (panel);
    panel.setModuleId ("20");
    VirtuPetModule pet (true);
    pet.setModuleId ("987");
    pet.restorePersistentState ("Ginjirotchi", 85.f, 100.f);
    stage.setBounds (0, 0, 208, 204);
    stage.setVisible (true);
    stage.addAndMakeVisible (pet);
    pet.setBounds (stage.getLocalBounds());
    VirtuPetModule::DesktopStageCallbacks api;
    api.getWindowScreenBounds = [&] { return stage.getBounds(); };
    api.moveWindowTopLeft = [&] (Pt pos) { stage.setTopLeftPosition (pos); };
    api.getMonitorWorkArea = [] { return juce::Rectangle<int> (0, 0, 1280, 720); };
    api.onRoomHostedChanged = [&] (bool hosted) { stage.setVisible (! hosted); };
    pet.setDesktopStageCallbacks (std::move (api));
    const auto root = File::getSpecialLocation (File::tempDirectory).getChildFile ("y2k-slip-" + Uuid().toString());
    check (root.createDirectory().wasOk(), "isolated receipt host");
    {
        PetJamHost host (ws, [&] { return std::vector<ModulePanel*> { &panel, &pet }; }, root);
        host.advanceForTest (.025);
        const auto b = Landing::floorBounds (panel);
        const auto at = b.getRelativePoint (.56f, .89f);
        check (pet.onPetJamDrop && pet.onPetJamDrop (at, at.translated (0, 12)), "enter RMS row");
        const auto paperAt = [] (const Image& image, Pt pt) {
            return image.getPixelAt (pt.x, pt.y).getARGB() == 0xfffff8ddu;
        };
        bool covered = false;
        for (int i = 0; i < 440; ++i)
        {
            pet.setSignalLevel01 (.18f);
            host.advanceForTest (.025);
            if (i % 2) pet.stepTickForTest();
            if (i % 4 || i < 96) continue;
            const auto feet = pet.petJamFeetOnScreen();
            const auto frame = render (panel);
            const auto eye = feet.translated (-4, -24);
            if (! paperAt (frame, eye) || ! paperAt (frame, eye.translated (8, 0))) continue;
            const auto* hit = panel.getComponentAt (eye);
            check (hit && panel.isParentOf (hit) && hit->getProperties().contains ("petjam.roomInput"),
                   "the printed slip does not intercept resident input");
            covered = true;
            save (frame, "readout-host");
            panel.setParamValue ("style", 0.);
            render (panel);
            for (int n = 0; n < 8; ++n) host.advanceForTest (.025);
            check (! paperAt (render (panel), eye), "switching back to LED removes foreground");
            panel.setParamValue ("style", 1.);
            break;
        }
        check (covered && ! panel.getPeer(), "real host composites receipt over the RMS resident without a peer");
    }
    pet.setDesktopStageCallbacks ({});
    canvas.removeChildComponent (&panel);
    check (root.getChildFile ("pet-room.json").deleteFile() && root.getChildFile ("pet-wallet.json").deleteFile()
             && root.deleteFile(), "remove isolated receipt host save");
}

// A visible standalone, a compact multi-row display and a themed face
// all see the same real samples. Render both sides of the character.
void checkReadout15 (GinjiArt& art)
{
    AudioFormatManager formats;
    formats.registerBasicFormats();
    auto song = File::getCurrentWorkingDirectory().getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (song));
    check (reader && reader->numChannels == 2, "readout has a stereo music source");
    if (! reader || reader->numChannels != 2) return;
    constexpr int hz = 40, w = 328, h = 304;
    const double rate = reader->sampleRate;
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (rate, 512);
    hub->setExternalFrameClock (true);
    AudioBuffer<float> audio (2, (int) (rate / hz) + 2);
    std::array<std::unique_ptr<LoudnessModule>, 3> panels;
    Landing pets[3];
    int start[] { -1, -1, -1 }, captured[] { 0, 0, 0 };
    const Pt sizes[] { { w, h }, { 242, 148 }, { w, h } };
    const Pt drops[] { { 155, 50 }, { 89, 132 }, { 110, 115 } };
    const int metrics[] { 10, 14, 10 };
    bool grounded = true, stable = true;
    for (int j = 0; j < 3; ++j)
    {
        auto& p = panels[j];
        p = std::make_unique<LoudnessModule> (*hub);
        p->setSize (sizes[j].x, sizes[j].y);
        p->setVisible (true);
        p->setParamValue ("style", 1.);
        p->setParamValue ("itemTp", j == 0 ? 0. : 1.);
        p->setThemeExclusive (j == 2);
        pets[j].dropAt (drops[j]);
    }
    Image board (Image::RGB, 3 * w, 2 * h, true, SoftwareImageType());
    Image strip (Image::RGB, 6 * 76, 56, true, SoftwareImageType());
    for (int n = 0; n < 14 * hz; ++n)
    {
        const auto at = (juce::int64) (n * rate / hz);
        const int count = (int) ((juce::int64) ((n + 1) * rate / hz) - at);
        if (! reader->read (&audio, 0, count, (juce::int64) (16.21 * rate) + at, true, true))
        {
            check (false, "decode readout music sample");
            return;
        }
        for (int k = 0; k < count; k += 512)
            hub->pushStereo (audio.getReadPointer (0, k), audio.getReadPointer (1, k), jmin (512, count - k), 2);
        hub->dispatchFrameNow (1. + n / (double) hz);
        const auto data = hub->getLatestFrame();
        if (! data || ! data->has (AnalyserHub::Kind::Loudness)) continue;
        const bool signal = jmax (audio.getRMSLevel (0, 0, count), audio.getRMSLevel (1, 0, count)) > .003f;
        for (int j = 0; j < 3; ++j)
        {
            auto& p = *panels[j];
            if (! p.isShowing()) p.onFrame (*data);
            if (n < hz || captured[j] == 6) continue;
            auto& pet = pets[j];
            const auto feet = pet.locate (p, 1, 1. / hz, signal);
            const auto cue = pet.lastCue();
            const auto& pose = pet.pose;
            if (pose.play != Play::lift || ! pose.live || pose.propFrame == 0) continue;
            if (start[j] < 0) start[j] = n;
            stable &= cue.zone == metrics[j] && cue.anchored && cue.region.contains (cue.anchor);
            grounded &= feet.y == Landing::floorBounds (p).getBottom() - 2;
            constexpr int times[] { 82, 116, 148, 194, 218, 249 };
            constexpr int frames[] { 1, 1, 2, 4, 5, 3 };
            const int index = captured[j];
            if (n - start[j] != times[index]) continue;
            check (pose.propFrame == frames[index], "held printer, drop, face, peek, tear and recovery cels");
            auto img = render (p);
            const auto raw = img.createCopy();
            art.setMotion (pet);
            const auto sprite = art.frame ({}, 5, 0, 0.f, n / (double) hz, 0, false, 0);
            {
                Graphics g (img);
                pet.paintOverlay (g, 1, sprite);
                drawSprite (g, sprite, feet, 1);
            }
            const auto before = img.createCopy();
            { Graphics g (img); pet.paintForeground (g); }
            const auto extent = pet.overlayBounds (1);
            check (changedPixels (before, img, extent) > 20 && Landing::floorBounds (p).contains (extent),
                   "ticket is visible above the sprite inside the repaint rectangle");
            const auto digits = j == 0 ? juce::Rectangle<int> (11, 40, 70, 240)
                              : j == 1 ? juce::Rectangle<int> (130, 30, 47, 108)
                                       : juce::Rectangle<int> (21, 258, 108, 30);
            const int covered = changedPixels (raw, img, digits);
            if (covered > 0)
            {
                std::fprintf (stderr, "Readout blocked %d pixels, layout %d shot %d, cel %d, feet %d,%d, slot %.0f,%.0f\n",
                              covered, j, index, pose.propFrame, feet.x, feet.y,
                              cue.detail.getCentreX(), cue.detail.getCentreY());
                save (img, "readout-blocked-" + String (j) + "-" + String (index));
            }
            check (covered == 0, "receipt leaves the live numbers readable");
            if (j == 0)
            {
                Graphics g (board);
                g.drawImageAt (img, index % 3 * w, index / 3 * h);
                auto centre = feet.translated (0, -24);
                if (index < 2)
                {
                    juce::Rectangle<int> paper;
                    for (int y = extent.getY(); y < extent.getBottom(); ++y)
                        for (int x = extent.getX(); x < extent.getRight(); ++x)
                            if (before.getPixelAt (x,y) != img.getPixelAt (x,y))
                                paper = paper.getUnion ({x,y,1,1});
                    centre = paper.getCentre();
                }
                Graphics zoom (strip);
                zoom.drawImage (img, index * 76, 0, 76, 56, centre.x - 38, jlimit (0,h-56,centre.y-28), 76, 56);
            }
            if (j != 0 && index == 0) save (img, j == 1 ? "readout-compact" : "readout-theme");
            ++captured[j];
        }
    }
    check (stable && grounded, "selected loudness row and planted feet survive real music");
    for (auto n : captured) check (n == 6, "receipt reaches the end of its story");
    save (board, "readout-story");
    save (strip.rescaled (strip.getWidth() * 3, strip.getHeight() * 3, Graphics::lowResamplingQuality), "readout-close");

    // Exercise exact tenths and the true-peak exception separately from
    // the listening run.
    checkHostedReceipt15 (*panels[0]);
    auto& panel = *panels[0];
    panel.setParamValue ("itemTp", 1.);
    auto sample = std::make_unique<AnalyserHub::FrameSnapshot>();
    sample->activeMask = ~0u;
    sample->dtSec = 1.f / hz;
    sample->loudness.truePeakL = 1.24f;
    sample->loudness.truePeakR = -.66f;
    panel.onFrame (*sample);
    Landing peak;
    peak.dropAt ({ 152, 216 });
    peak.locate (panel, 1, .025, true);
    const auto tp = peak.lastCue();
    check (tp.zone == 13 && tp.variant == 12 && tp.pattern[0] && tp.value == 1.f,
           "positive peak survives clamped meter level");
    std::printf ("Readout: %d + %d + %d music frames, signed peak %d, grounded %d, stable %d\n",
                 captured[0], captured[1], captured[2], tp.variant, grounded, stable);
}
