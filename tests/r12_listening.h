#pragma once

// Decode the project's listening examples directly into the same two
// analysers as the standalone. No device, output bus or audio file writer.
void checkRealListening (GinjiArt& art)
{
    const String songs[] { "soundtest/winamp_demo/Bit Quest.mp3", "soundtest/winamp_demo/Voxel Revolution.mp3",
        "assets/winamp_demo_steam/Millennium CRT Showroom.mp3",
        "assets/winamp_demo/Toshiki Kadomatsu - Weekend Fly To The Sun.mp3" };
    AudioFormatManager formats;
    formats.registerBasicFormats();
    const bool film = SystemStats::getEnvironmentVariable ("Y2K_ROOM_FRAMES", {}) == "12";
    constexpr int w = 456, h = 258, hz = 40;
    VirtuPetModule pet (true);
    pet.restorePersistentState ("Ginjirotchi", 85.f, 100.f);
    const auto falling = pet.petJamDropFrame (false), landed = pet.petJamDropFrame (true);
    for (int song = 0; song < 4; ++song)
    {
        auto file = File::getCurrentWorkingDirectory().getChildFile (songs[song]);
        std::unique_ptr<AudioFormatReader> reader (formats.createReaderFor (file));
        check (reader && reader->numChannels == 2, "stereo local listening example");
        if (! reader) continue;
        const double rate = reader->sampleRate;
        const auto seconds = jmin (32, (int) (reader->lengthInSamples / rate) - 1);
        const auto start = (juce::int64) ((reader->lengthInSamples - (seconds + 1) * rate) * (.2 + .12 * song));
        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (rate, 512);
        hub->setExternalFrameClock (true);
        std::unique_ptr<ModulePanel> modules[] { makeInstrumentRoom (ModuleType::spectrum, *hub),
                                                makeInstrumentRoom (ModuleType::oscilloscope, *hub) };
        Landing pets[2];
        struct Stats
        {
            int contact = 0, nearInk = 0, longest = 0, run = 0, worst = 0, attempts = 0, visits = 0;
            bool arrived = false;
            int previous = 0, x0 = 0, travel = 0, previousStep = 0, flips = 0;
            bool jumping = false;
        } stats[2];
        for (int j = 0; j < 2; ++j)
        {
            modules[j]->setBounds (0, 0, w, h);
            modules[j]->setVisible (true);
            pets[j].dropAt ({182, 72});
        }
        AudioBuffer<float> block (2, (int) (rate / hz) + 2);
        int voiced = 0;
        Image pair (Image::RGB, 2 * w, h, true, SoftwareImageType());
        for (int i = -hz; i < seconds * hz; ++i)
        {
            const auto t = (juce::int64) ((i + hz) * rate / hz);
            const auto count = (int) ((juce::int64) ((i + hz + 1) * rate / hz) - t);
            check (reader->read (&block, 0, count, start + t, true, true), "read original PCM");
            const bool signal = jmax (block.getRMSLevel (0, 0, count), block.getRMSLevel (1, 0, count)) > .003f;
            for (int k = 0; k < count; k += 512)
                hub->pushStereo (block.getReadPointer (0, k), block.getReadPointer (1, k), jmin (512, count - k), 2);
            hub->dispatchFrameNow (1. + (i + hz) / (double) hz);
            // The dispatcher filters out peerless windows. Replay its exact
            // snapshot to those listeners just as the visible editor does.
            const auto snapshot = hub->getLatestFrame();
            if (! snapshot) { check (false, "audio analysis produced a frame"); return; }
            for (auto& panel : modules)
                if (! panel->isShowing())
                    dynamic_cast<AnalyserHub::FrameListener&> (*panel).onFrame (*snapshot);
            if (i < 0) continue;
            voiced += (int) signal;
            const bool movie = film && i < 12 * hz && i % 2 == 0;
            for (int j = 0; j < 2; ++j)
            {
                auto& s = stats[j];
                auto& motion = pets[j];
                auto& panel = *modules[j];
                const auto feet = motion.locate (panel, 1, .025, signal);
                const auto& pose = motion.pose;
                const bool jump = pose.activity == Activity::jump && pose.propFrame == 0;
                if (jump && ! s.jumping) { ++s.attempts; s.arrived = false; }
                s.jumping = jump;
                const bool mounted = pose.live && pose.activity != Activity::jump
                                   && (pose.propFrame == 1 || pose.propFrame == 2)
                                   && pose.play == (j ? Play::rope : Play::towers);
                auto img = (movie || mounted || ! i) ? render (panel) : Image();
                bool still = false;
                if (mounted)
                {
                    if (! s.arrived) { ++s.visits; s.x0 = feet.x; s.arrived = true; }
                    if (! s.run) { s.previousStep = 0; }
                    else
                    {
                        const int dy = feet.y - s.previous;
                        s.worst = jmax (s.worst, std::abs (dy));
                        if (dy * s.previousStep < 0) ++s.flips;
                        s.previousStep = dy;
                    }
                    s.travel = jmax (s.travel, std::abs (feet.x - s.x0));
                    ++s.contact;
                    s.longest = jmax (s.longest, ++s.run);
                    bool onInk = false;
                    for (int y = feet.y - 2; y <= feet.y + 3; ++y)
                        for (int x = feet.x - 2; x <= feet.x + 2; ++x)
                        {
                            const auto pixel = img.getPixelAt (x, y);
                            if ((int) pixel.getRed() - pixel.getGreen() > 56 && pixel.getGreen() < 192) onInk = true;
                        }
                    s.nearInk += (int) onInk;
                    still = s.run == 23 && onInk;
                }
                else s.run = 0;
                s.previous = feet.y;
                if (movie || still)
                {
                    art.setMotion (motion);
                    const bool drop = motion.droppingOrLanded();
                    const auto source = drop ? (pose.activity == Activity::land ? landed : falling) : Image();
                    const auto sprite = art.frame (source, drop ? -1 : 5, 0, 0.f, i * .025, 0, false, 0);
                    { Graphics g (img); drawSprite (g, sprite, feet, 1); }
                    if (still) save (img, "listening-" + String (song) + "-" + String (j));
                    if (movie) { Graphics g (pair); g.drawImageAt (img, w * j, 0); }
                }
            }
            if (movie) save (pair, "listen" + String (song * 240 + i / 2).paddedLeft ('0', 4));
        }
        for (int j = 0; j < 2; ++j)
        {
            const auto& s = stats[j];
            std::printf ("Music %d at %.2fs %dHz %ds voiced %d %s jumps %d landed %d on %d onInk %d longest %d Ystep %d flips %d walk %d\n",
                         song, start / rate, (int) rate, seconds, voiced, j ? "scope" : "spectrum", s.attempts, s.visits,
                         s.contact, s.nearInk, s.longest, s.worst, s.flips, s.travel);
            std::fflush (stdout);
            check (s.worst <= 2 && s.flips == 0 && s.contact > 0 && s.longest >= 24,
                   "real music contact without an immediate up-down reversal");
        }
    }
}
