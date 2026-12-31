#pragma once

// Included inside the test's unnamed namespace. Never generates native input.
constexpr std::pair<ModuleType, Play> games[] {
    { ModuleType::spectrum, Play::towers }, { ModuleType::spectrogram3d, Play::ski },
    { ModuleType::loudness, Play::lift }, { ModuleType::oscilloscope, Play::rope },
    { ModuleType::waveform, Play::cart }, { ModuleType::wovenScope, Play::scarf },
    { ModuleType::phase, Play::mirror }, { ModuleType::dynamics, Play::spring },
    { ModuleType::stereoField, Play::beam }, { ModuleType::stereoMap, Play::cable },
    { ModuleType::harmonicRoll, Play::keys }, { ModuleType::tempoKey, Play::metronome },
    { ModuleType::recorder, Play::record }, { ModuleType::winampPlayer, Play::tape },
    { ModuleType::utility, Play::gadget }, { ModuleType::trackCard, Play::stamp },
    { ModuleType::visualStage, Play::orbit }, { ModuleType::liquidChrome, Play::chrome },
    { ModuleType::systemMonitor, Play::fan }, { ModuleType::milkdrop, Play::prism }
};

void checkPlayTiming()
{
    for (auto [type, game] : games)
    {
        for (int mode = 0; mode < 4; ++mode)
        {
            Landing motion;
            RoomInput input;
            input.scale = mode == 2 ? 2 : 1;
            input.seat = mode;
            input.cue.bounds = input.bounds = { 8, 21, 380, 260 };
            input.cue.play = game;
            input.cue.variant = 126;
            const int floor = input.bounds.getBottom() - 2 * input.scale;
            Pt prev (146, 97);
            motion.dropAt (prev);
            bool landed = false, played = false, quiet = false, returned = false, began = false;
            int worst = 0;
            for (int i = 0; i < 680; ++i)
            {
                // Stop either during the active gesture or on the way up.
                input.hasAudio = input.cue.active = mode == 1 || (mode == 2 && i < 293) || (mode == 3 && i < 182);
                input.cue.value = (i % 4 == 0 ? .2f : .84f);
                input.cue.aim ({ (i & 1) ? 45.f : 350.f, (i % 5) ? 74.f : 201.f });
                input.hold = i >= 178 && i < 204;
                const auto pt = motion.advance (input, .025);
                check (input.bounds.contains (pt), "excursion stays in the room");
                if (i == 0) check (motion.pose.activity == Activity::fall, "real release first");
                if (input.hold) check (pt == prev, "holding the display freezes an excursion");
                if (i == 197)
                {
                    const auto oldFx = motion.overlayBounds (input.scale);
                    for (int j = 0; j < 48; ++j)
                    {
                        input.bounds.setWidth (380 + 2 * std::min (j, 47 - j));
                        input.cue.bounds = input.bounds;
                        const auto resized = motion.advance (input, .025);
                        if (j == 47)
                            check (pt.getDistanceFrom (resized) <= 1
                                   && oldFx.getCentre().getDistanceFrom (motion.overlayBounds (input.scale).getCentre()) <= 1,
                                   "HOLD resize round trip keeps feet and props together");
                    }
                }
                if (motion.pose.activity == Activity::land) landed = pt.y == floor;
                if (landed) worst = std::max (worst, prev.getDistanceFrom (pt));
                if (motion.pose.play == game)
                {
                    check (landed, "interaction cannot skip the landing cel");
                    began |= motion.pose.live;
                    if (motion.pose.live && motion.pose.propFrame == 1) played = true;
                    if (! motion.pose.live && motion.pose.propFrame != 0) quiet = true;
                }
                if (began && ! input.hasAudio && pt.y == floor) returned = true;
                if (played && motion.playCycles() && pt.y == floor) returned = true;
                prev = pt;
            }
            if (! landed || began != (mode != 0) || (mode != 3 && played != (mode != 0))
                || quiet != (mode != 1) || (began && ! returned)
                || worst > 24 || ! motion.playCycles())
            {
                std::fprintf (stderr, "room %d mode %d landed=%d live=%d quiet=%d return=%d maxStep=%d cycles=%d\n",
                              int (type), mode, landed, played, quiet, returned, worst, motion.playCycles());
                check (false, "quiet / live / interrupted timing");
            }
        }
    }
}

void feedRoom (AnalyserHub& hub, AnalyserHub::FrameSnapshot& f, int tick, bool gentle = false)
{
    f.activeMask = ~0u;
    f.dtSec = .025f;
    f.tickCount = (uint64_t) (tick + 100);
    f.timeSec = f.tickCount / 40.;
    f.oscTotalSamples = f.tickCount * 1200;
    fillInstrumentFrame (f, f.timeSec);
    f.musicAnalysis.status = y2k::music::Status::tracking;
    f.musicAnalysis.bpmValid = true;
    f.musicAnalysis.bpm = 120.f;
    f.musicAnalysis.keyValid = true;
    f.musicAnalysis.keyRoot = 9;
    f.musicAnalysis.bpmConfidence = f.musicAnalysis.keyConfidence = .91f;
    const float t = (float) f.timeSec;
    for (int n = 0; n < AnalyserHub::oscilloscopeBufferSize; ++n)
    {
        f.oscL[(size_t) n] = .35f * std::sin (.047f * n + t);
        f.oscR[(size_t) n] = .19f * std::sin (.047f * n + 1.7f * t);
    }
    for (int k = 0; k < AnalyserHub::spectrumBins; ++k)
    {
        const auto u = std::log (1.f + k);
        const float v = -55.f + 12.f * std::cos (u * 10.f + t) + 16.f * std::sin (u * 3.f - t * 3.f);
        f.spectrumMag[(size_t) k] = v;
        f.spectrumData[(size_t) k] = (v + 90.f) / 90.f;
    }
    std::array<float, 400> left {}, right {};
    for (int block = 0; block < 3; ++block)
    {
        for (int n = 0; n < 400; ++n)
        {
            const double sec = (tick + 99 + (block * 400 + n) / 1200.) / 40.;
            const double a = 6.2831853 * (290. * sec + (gentle ? 14. * std::sin (sec * 1.4) : 41. * std::sin (sec * 4.5)));
            left[(size_t) n] = (float) ((gentle ? .12 + .067 * std::sin (sec * 2.2) : .13) * std::sin (a) + .045 * std::sin (a * 4.2)
                                          + .018 * std::cos (a * 9.1) + .01 * std::sin (a * 22.7));
            right[(size_t) n] = (float) (.065 * std::sin (a + t) + .025 * std::sin (a * 4.2));
        }
        hub.pushStereo (left.data(), right.data(), (int) left.size(), 1);
    }
}

void checkNewRooms (GinjiArt& art)
{
    checkPlayTiming();
    const bool movie = shots != File() && SystemStats::getEnvironmentVariable ("Y2K_ROOM_FRAMES", {}) == "1";
    VirtuPetModule pet (true);
    pet.restorePersistentState ("Ginjirotchi", 85.f, 100.f);
    const auto falling = pet.petJamDropFrame (false), landed = pet.petJamDropFrame (true);
    constexpr int w = 400, h = 226, count = 100;
    std::array<Image, count> frames;
    int number = 0;
    for (auto [type, game] : games)
    {
        const int tile = number % 4;
        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (48000., 512);
        auto snap = std::make_unique<AnalyserHub::FrameSnapshot>();
        auto panel = makeInstrumentRoom (type, *hub);
        if (! panel) panel = makeDeviceRoom (type, *hub);
        check (panel != nullptr, "real room factory");
        if (! panel) continue;
        panel->setBounds (0, 0, w, h);
        panel->setVisible (true);
        if (auto* card = dynamic_cast<TrackCardModule*> (panel.get())) card->setTrackTitle ("STAR MAIL");
        auto* piano = dynamic_cast<HarmonicRollModule*> (panel.get());
        if (piano) piano->pressPianoKey (69);
        auto* listener = dynamic_cast<AnalyserHub::FrameListener*> (panel.get());
        Landing motion;
        const auto area = Landing::floorBounds (*panel);
        motion.dropAt ({ area.getCentreX() - 30, area.getY() + std::min (65, area.getHeight() / 2) });
        bool landedFirst = false, seen = false, anchored = false, live = false, painted = false;
        const bool detailed = shots != File();
        for (int i = detailed ? -24 : 0; i < count * 4; ++i)
        {
            if (listener && (detailed || i < 2))
            {
                feedRoom (*hub, *snap, i);
                listener->onFrame (*snap);
            }
            if (i < 0) continue;
            const bool capture = movie && i % 4 == 0;
            Image img;
            if (! i || capture) img = render (*panel);
            const auto feet = motion.locate (*panel, 1, .025, ! piano, 0, .68f, -.25f);
            const auto cue = motion.lastCue();
            if (i == 0) check (cue.play == game, "unique live instrument binding");
            if (motion.pose.activity == Activity::land) landedFirst = feet.y == area.getBottom() - 2;
            anchored |= cue.anchored;
            if (motion.pose.play == game)
            {
                seen = true;
                live |= motion.pose.live;
            }
            const bool still = ! painted && seen && motion.pose.propFrame == 2;
            if (! still && ! capture && (painted || i != 235)) continue;
            if (img.isNull()) img = render (*panel);
            art.setMotion (motion);
            const bool drop = motion.droppingOrLanded();
            const auto cel = drop ? (motion.pose.activity == Activity::land ? landed : falling) : Image();
            const auto sprite = art.frame (cel, drop ? -1 : 5, 0, 0.f, i * .025, 0, false, 0);
            {
                Graphics g (img);
                motion.paintOverlay (g, 1, sprite);
                drawSprite (g, sprite, feet, 1);
            }
            if (still || (! painted && i == 235))
            {
                save (img, "play-" + String (number).paddedLeft ('0', 2));
                painted = true;
            }
            if (capture)
            {
                auto& canvas = frames[(size_t) (i / 4)];
                if (! tile) canvas = Image (Image::RGB, w * 2, h * 2, true, SoftwareImageType());
                Graphics g (canvas);
                g.drawImageAt (img, (tile % 2) * w, (tile / 2) * h);
            }
        }
        if (piano) piano->releasePianoKey();
        std::printf ("Room %02d panel %d play %d landing %d cue %d anchored %d live %d\n",
                     number, (int) type, (int) game, landedFirst, seen, anchored, live);
        std::fflush (stdout);
        check (landedFirst && seen && ! panel->getPeer(), "real panel landed and played without a peer");
        if (game <= Play::metronome) check (live, "instrument reacts to the probe or a held key");
        if (movie && tile == 3)
            for (int i = 0; i < count; ++i)
                save (frames[(size_t) i], "rooms" + String (number / 4 * count + i).paddedLeft ('0', 4));
        ++number;
    }
}
