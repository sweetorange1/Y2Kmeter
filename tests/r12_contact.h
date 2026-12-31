#pragma once

void checkTracking()
{
    TraceSurface surface;
    TraceRide ride;
    for (int scale : {1,2,3})
    {
        const auto ridge = [&] (int drop)
        {
            surface.begin ({0,0,380*scale,200*scale}, scale, true);
            for (int x=90*scale; x<=190*scale; ++x)
                surface.point ((float) x, (float) ((86+drop)*scale+std::abs (x-140*scale)), 0, x==140*scale);
        };
        ridge (0);
        check (ride.begin (surface, {140.f*scale,158.f*scale}) && ride.follow (surface,1,0,.025f)
               && ride.planted, "spectrum starts on the crest");
        ridge (48);
        check (ride.follow (surface,1,.025f,.025f), "one FFT dip does not eject the rider");
        ridge (0);
        check (ride.follow (surface,1,.05f,.025f), "one recovering crest retains the pose");
        ridge (48);
        check (ride.follow (surface,1,.075f,.025f) && ride.tucked == 0.f
               && ride.follow (surface,1,.1f,.025f) && ride.tucked > 0.f,
               "tuck the feet only when the entire local ridge collapses");
        ridge (0);
        for (int tick=0; tick<16; ++tick)
            check (ride.follow (surface,1,.125f+tick*.025f,.025f), "a quick return saves the same hop");
        check (ride.tucked == 0.f && ride.planted, "recover once after crossing the gap");
    }
    for (const bool peak : {false, true})
    {
        int minY = 999, maxY = 0, firstX = 0;
        for (int i = 0; i < 148; ++i)
        {
            surface.begin ({0, 0, 380, 200}, 1, peak);
            if (i < 128)
            {
                for (int x = 40; x < 340; ++x)
                {
                    const float ripple = (i & 1) ? .25f : -.25f;
                    const float y = 84.f + ripple + (peak ? .9f * std::abs (x - 142) : 0.f);
                    surface.point ((float) x, y);
                    surface.point ((float) x, 75.f + (i % 2 ? 8.f : 10.f) + std::abs (x - 148), 1);
                }
                surface.findSummits();
            }
            if (! i)
            {
                check (ride.begin (surface, {142, 158}) && ride.lane == 0, "choose initial visible channel");
                firstX = roundToInt (ride.foot.x);
            }
            const bool steady = ride.follow (surface, 1, i / 40.f, .025f);
            if (i < 128)
            {
                check (steady && ride.lane == 0, "stay with original trace when the channels cross");
                minY = jmin (minY, roundToInt (ride.foot.y));
                maxY = jmax (maxY, roundToInt (ride.foot.y));
            }
            if (i == 127)
            {
                const int travelled = roundToInt (ride.foot.x) - firstX;
                check (maxY - minY <= 1 && (peak ? travelled == 0 : travelled >= 29 && travelled <= 33),
                       "fractional jitter does not bounce feet or cancel the walk");
            }
            if (i == 134) check (! steady, "disappearing trace triggers a dismount");
        }
        surface.begin ({0, 0, 23, 32}, 3, peak);
        check (! ride.follow (surface, 1, .5f, .025f), "tiny resized trace dismounts safely");
    }
}

void checkTraceRooms (GinjiArt& art)
{
    checkTracking();
    if (shots == File()) return;
    constexpr int w = 456, h = 258, frames = 200;
    const bool movie = SystemStats::getEnvironmentVariable ("Y2K_ROOM_FRAMES", {}) == "12";
    std::array<Image, frames> strip;
    VirtuPetModule pet (true);
    pet.restorePersistentState ("Ginjirotchi", 85.f, 100.f);
    const auto falling = pet.petJamDropFrame (false), landed = pet.petJamDropFrame (true);
    // Enlarge original 40px poses with nearest-neighbour sampling only.
    Image contact (Image::RGB, 4 * 224, 2 * 224, true, SoftwareImageType());
    {
        Graphics g (contact);
        g.fillAll (Colour (0xfffdf2f8));
        int tile = 0;
        for (const auto kind : {Play::towers, Play::rope, Play::lift, Play::fan})
            for (int phase : {1, 2})
            {
                Landing l;
                l.pose.play = kind;
                l.pose.live = true;
                l.pose.propFrame = phase;
                l.pose.phase = phase == 1 ? .25f : .75f;
                l.pose.activity = kind == Play::rope ? Activity::walk : Activity::grab;
                art.setMotion (l);
                const auto cut = art.frame ({}, 5, 0, 0.f, 0., 0, false, 0);
                if (kind == Play::towers || kind == Play::rope)
                    check (cut.getPixelAt (19, 39).getAlpha() && cut.getPixelAt (20, 39).getAlpha(), "centred supporting foot");
                const int x = tile % 4 * 224, y = tile / 4 * 224;
                g.setColour (Colour (0xffebbbd2));
                g.drawRect (x, y, 224, 224);
                drawSprite (g, cut, { x + 112, y + 195 }, 5);
                ++tile;
            }
    }
    save (contact, "hands");
    for (int mode = 0; mode < 6; ++mode)
    {
        const bool peak = mode % 2 == 0;
        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (48000., 512);
        auto f = std::make_unique<AnalyserHub::FrameSnapshot>();
        auto panel = makeInstrumentRoom (peak ? ModuleType::spectrum : ModuleType::oscilloscope, *hub);
        if (mode == 2) panel->setParamValue ("fillStyle", 5);
        if (mode == 3) panel->setParamValue ("waveChannel", 1);
        panel->setBounds (0, 0, w, h);
        panel->setVisible (true);
        auto& listener = dynamic_cast<AnalyserHub::FrameListener&> (*panel);
        Landing motion;
        Pt prev (peak ? 180 : 171, 69);
        motion.dropAt (prev);
        int seated = 0, nearInk = 0, longest = 0, run = 0, worst = 0, first = -1, travel = 0;
        int from = 0;
        for (int i = -24; i < 400; ++i)
        {
            feedRoom (*hub, *f, i, mode < 4);
            listener.onFrame (*f);
            if (i < 0) continue;
            auto img = render (*panel);
            const auto p = motion.locate (*panel, 1, .025, true);
            const bool mounted = motion.pose.live && motion.pose.activity != Activity::jump
                               && (motion.pose.propFrame == 1 || motion.pose.propFrame == 2)
                               && motion.pose.play == (peak ? Play::towers : Play::rope);
            check (motion.overlayBounds (1).isEmpty(), "no extra surface under the feet");
            if (mounted)
            {
                if (first < 0) first = i;
                if (run) worst = jmax (worst, std::abs (p.y - prev.y));
                else from = p.x;
                travel = jmax (travel, std::abs (p.x - from));
                longest = jmax (longest, ++run);
                ++seated;
                bool ink = false;
                // Check the module image before painting any pet or prop.
                for (int x = p.x - 2; x <= p.x + 2; ++x)
                    for (int y = p.y - 2; y <= p.y + 3; ++y)
                    {
                        const auto pixel = img.getPixelAt (x, y);
                        if ((int) pixel.getRed() - pixel.getGreen() > 56 && pixel.getGreen() < 192) ink = true;
                    }
                nearInk += (int) ink;
            }
            else run = 0;
            prev = p;
            const bool capture = movie && i % 2 == 0 && mode < 4;
            if (capture || (mounted && (seated == 5 || seated == 59 || seated == 96)))
            {
                art.setMotion (motion);
                const bool drop = motion.droppingOrLanded();
                const auto source = drop ? (motion.pose.activity == Activity::land ? landed : falling) : Image();
                const auto sprite = art.frame (source, drop ? -1 : 5, 0, 0.f, i * .025, 0, false, 0);
                { Graphics g (img); drawSprite (g, sprite, p, 1); }
                if (mounted && (seated == 5 || seated == 59 || seated == 96))
                    save (img, "trace-" + String (mode) + "-" + String (seated));
                if (capture)
                {
                    auto& canvas = strip[(size_t) (i / 2)];
                    if (peak) canvas = Image (Image::RGB, w * 2, h, true, SoftwareImageType());
                    Graphics g (canvas);
                    g.drawImageAt (img, peak ? 0 : w, 0);
                }
            }
        }
        if (! peak && movie && mode < 4)
            for (int i = 0; i < frames; ++i)
                save (strip[(size_t) i], "duo" + String ((mode / 2) * frames + i).paddedLeft ('0', 4));
        std::printf ("Trace %d mounted %d nearInk %d first %d longest %d worstY %d travel %d\n",
                     mode, seated, nearInk, first, longest, worst, travel);
        std::fflush (stdout);
        check (worst <= 3, "trace vertical movement bounded at 40Hz");
        if (mode < 4) check (longest >= 72 && nearInk > seated * .8f, "feet stay on visible instrument ink");
    }
}
