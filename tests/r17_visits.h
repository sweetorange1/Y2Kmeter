#pragma once

// Offline integration pass. A visit drives the production panel probe, gravity,
// held pose, actual species image, moving prop and foreground in paint order.
// The atlas exporter deals with isolated cels; these boards keep the metre,
// background, equipment and simultaneous contact pixels in the shot.
namespace visits17
{
using Type = ModuleType;
struct Stop
{
    Type type;
    Play play;
    int mode = 0;
    int room = 5;
};

constexpr Stop route[] {
    {Type::spectrogram, Play::none, 0, 0}, {Type::stereoSpeakers, Play::none, 0, 2},
    {Type::vuMeter, Play::none, 0, 1}, {Type::spectrum, Play::towers}, {Type::oscilloscope, Play::rope},
    {Type::loudness, Play::lift}, {Type::phase, Play::mirror}, {Type::dynamics, Play::spring},
    {Type::stereoField, Play::beam}, {Type::stereoMap, Play::cable},
    {Type::harmonicRoll, Play::keys}, {Type::wovenScope, Play::scarf}, {Type::waveform, Play::cart},
    {Type::spectrogram3d, Play::ski}, {Type::visualStage, Play::orbit},
    {Type::milkdrop, Play::prism}, {Type::liquidChrome, Play::chrome}, {Type::systemMonitor, Play::fan},
    {Type::trackCard, Play::stamp}, {Type::winampPlayer, Play::tape},
    {Type::tempoKey, Play::metronome}, {Type::recorder, Play::record}, {Type::utility, Play::gadget},
    {Type::vuMeter, Play::traffic, 1, 1}, {Type::loudness, Play::lift, 1},
    {Type::spectrum, Play::towers, 1}, {Type::spectrum, Play::towers, 2}, {Type::spectrum, Play::towers, 3},
    {Type::oscilloscope, Play::rope, 1}, {Type::oscilloscope, Play::rope, 2},
    {Type::wovenScope, Play::scarf, 1}, {Type::wovenScope, Play::scarf, 2}, {Type::waveform, Play::cart, 1},
    {Type::stereoMap, Play::cable, 1}, {Type::tempoKey, Play::metronome, 1},
    {Type::spectrogram3d, Play::ski, 1}, {Type::spectrogram3d, Play::ski, 2},
    {Type::spectrogram3d, Play::ski, 3}, {Type::spectrogram3d, Play::ski, 4},
    {Type::spectrogram3d, Play::ski, 5},
    {Type::visualStage, Play::orbit, 1}, {Type::visualStage, Play::orbit, 2},
    {Type::visualStage, Play::orbit, 3}, {Type::visualStage, Play::orbit, 4},
    {Type::visualStage, Play::orbit, 5}, {Type::visualStage, Play::orbit, 6},
    {Type::visualStage, Play::orbit, 7}, {Type::winampPlayer, Play::tape, 1},
    {Type::winampPlayer, Play::tape, 2}, {Type::recorder, Play::record, 1},
    {Type::utility, Play::gadget, 1}, {Type::utility, Play::gadget, 2}, {Type::utility, Play::gadget, 3},
    {Type::utility, Play::gadget, 4}, {Type::utility, Play::gadget, 5}, {Type::utility, Play::gadget, 6},
    {Type::phase, Play::mirror, 1}, {Type::harmonicRoll, Play::keys, 1},
    {Type::dynamics, Play::spring, 1}, {Type::trackCard, Play::stamp, 1},
    {Type::vuMeter, Play::traffic, 2, 1}, {Type::vuMeter, Play::traffic, 3, 1},
    {Type::vuMeter, Play::traffic, 4, 1}, {Type::vuMeter, Play::traffic, 5, 1}
};
constexpr int stops = (int) std::size (route), roles = 20;
constexpr int w = 380, h = 224, hz = 40, cw = 72, ch = 66;
constexpr int columns = 5, across = cw * 3 + 4, down = ch + 5;
static_assert (stops == 64);

struct Player
{
    String name;
    GinjiArt art;
    Image original, falling, impact, idle;
    Image album, sprint;
};

struct Visit
{
    Landing pet;
    int progress = 0, frames = 0, wardrobe = 0;
    bool fell = false, landed = false;
    bool take (const Stop& stop)
    {
        const auto& pose = pet.pose;
        if (stop.room == 0)
        {
            if (frames == 0) return pet.hasStar() && pose.activity == Activity::walk;
            if (frames == 1) return pose.netStep == 5;
            return pet.catches() && pose.activity == Activity::cheer && ++progress >= 14;
        }
        if (stop.room == 2)
            return pose.activity == Activity::drum && ++progress >= 12 + frames * 40;
        if (stop.type == Type::vuMeter && ! stop.mode)
            return pose.activity == Activity::balance && ++progress >= 8 + frames * 40;
        if (stop.play != pose.play || ! pose.live || ! pose.propFrame) return false;
        ++progress;
        const bool shortAct = (stop.play == Play::towers && pose.style < 10)
                           || (stop.play == Play::rope && ! pose.style);
        if (shortAct) return progress >= (frames == 0 ? 1 : frames == 1 ? 45 : 88);
        if (stop.play == Play::lift && ! stop.mode && pose.activity == Activity::walk) return false;
        // Sample held moments of the mechanism, including the final object:
        // a completed tape roll, flower, reel, photograph, drum rebound, etc.
        const auto reached = [this] (int a, int b, int c) { return progress >= (frames == 0 ? a : frames == 1 ? b : c); };
        switch (stop.play)
        {
            case Play::cart: case Play::ski: case Play::orbit: case Play::prism: return reached (50, 119, 203);
            case Play::lift: return stop.mode ? reached (14, 78, 158) : reached (14, 61, 116);
            case Play::stamp: return stop.mode ? reached (29, 93, 201) : reached (44, 74, 239);
            case Play::metronome: return reached (14, 64, 100);
            case Play::record: return reached (29, 67, 212);
            case Play::tape: return reached (32, 106, 223);
            case Play::gadget: return reached (25, 97, 168);
            case Play::chrome: return reached (40, 130, 236);
            case Play::beam: return reached (32, 128, 191);
            case Play::rope: return reached (61, 121, 186);
            case Play::traffic: return stop.mode == 1 ? reached (19, 156, 298) : reached (19, 60, 173);
            default: return reached (29, 95, 178);
        }
    }
};

std::unique_ptr<ModulePanel> makePanel (const Stop& stop, AnalyserHub& hub)
{
    std::unique_ptr<ModulePanel> panel;
    switch (stop.type)
    {
        case Type::spectrogram: panel = std::make_unique<SpectrogramModule> (hub); break;
        case Type::stereoSpeakers: panel = std::make_unique<StereoSpeakersModule> (hub); break;
        case Type::vuMeter: panel = std::make_unique<VuMeterModule> (hub); break;
        case Type::utility: panel = std::make_unique<UtilityModule> (true); break;
        case Type::trackCard: panel = std::make_unique<TrackCardModule> (hub, true); break;
        default:
            panel = makeInstrumentRoom (stop.type, hub);
            if (! panel) panel = makeDeviceRoom (stop.type, hub);
            break;
    }
    if (! panel) return {};
    if (auto* deck = dynamic_cast<WinampModule*> (panel.get())) deck->setDockedInLayout (true);
    else panel->setBounds (0, 0, w, h);
    panel->setVisible (true);
    panel->setThemeExclusive (false);
    const int m = stop.mode;
    switch (stop.type)
    {
        case Type::spectrum:
            panel->setParamValue ("direction", m);
            panel->setParamValue ("fillStyle", (m & 1) ? 5. : 4.);
            break;
        case Type::vuMeter:
            panel->setParamValue ("meterType", m > 0 ? 1. : 0.);
            if (m) panel->setParamValue ("barDialStyle", m - 1);
            break;
        case Type::oscilloscope:
        {
            using D = OscilloscopeModule::DisplayMode;
            static_cast<OscilloscopeModule&> (*panel).setDisplayMode (m == 1 ? D::xy : m == 2 ? D::lissajous : D::waveform);
            break;
        }
        case Type::loudness: panel->setParamValue ("style", m); break;
        case Type::dynamics:
            panel->setParamValue ("style", 0.);
            for (auto id : { "itemPeak", "itemRms", "itemDrShort", "itemDrInt", "itemCrest", "itemHist" })
                panel->setParamValue (id, 1.);
            panel->setParamValue ("histSpan", 1.);
            break;
        case Type::phase:
            for (auto id : { "itemGonio", "itemCorr", "itemWidth", "itemBal" }) panel->setParamValue (id, 1.);
            break;
        case Type::waveform:
            panel->setParamValue ("dual", 1.);
            panel->setParamValue ("direction", 0.);
            panel->setParamValue ("symmetric", 0.);
            break;
        case Type::harmonicRoll:
            for (auto id : { "itemRoll", "itemWheel", "itemTuner" }) panel->setParamValue (id, 1.);
            break;
        case Type::wovenScope:
            panel->setParamValue ("splitRatio", .50);
            panel->setParamValue ("mirror", 0.);
            panel->setParamValue ("historyStyle", 1.);
            break;
        case Type::spectrogram3d: panel->setParamValue ("renderStyle", m); break;
        case Type::visualStage: panel->setParamValue ("polar_mode", m); break;
        case Type::stereoMap: panel->setParamValue ("mode", m); break;
        case Type::recorder: panel->setParamValue ("recorderDisplay", 2.); break;
        case Type::trackCard:
        {
            auto& card = static_cast<TrackCardModule&> (*panel);
            card.setStyle (TrackCardModule::Style::cdJewel);
            card.setShowCoverSlotEnabled (true);
            card.setTrackTitle ("Millennium CRT Showroom");
            card.setProducerCredit ("Y2K Meter");
            break;
        }
        case Type::utility:
        {
            auto& util = static_cast<UtilityModule&> (*panel);
            util.selectTool (static_cast<y2k::util::ToolKind> (m));
            util.setParamValue ("clkStyle", 1.);
            break;
        }
        case Type::milkdrop:
            // A test catalog gives the renderer a real atomic selection.
            // No peer, GPU context, preset import or user preset mutation.
            static_cast<MilkdropModule&> (*panel).setPresetCatalogForTest ({ "R17 preview.milk" }, 0);
            break;
        default: break;
    }
    render (*panel);
    return panel;
}

Pt pointFor (const Stop& stop, ModulePanel& panel)
{
    const int m = stop.mode;
    switch (stop.type)
    {
        case Type::phase: return m ? Pt (124, 187) : Pt (65, 82);
        case Type::dynamics: return m ? Pt (315, 77) : Pt (19, 80);
        case Type::loudness: return m ? Pt (153, 64) : Pt (39, 82);
        case Type::harmonicRoll: return m ? Pt (298, 78) : Pt (11, 92);
        case Type::stereoMap: return m ? Pt (205, 181) : Pt (155, 68);
        case Type::wovenScope: return { w * (m + 1) / 4, h / 2 };
        case Type::waveform: return { 148, m ? 181 : 55 };
        case Type::tempoKey: return { m ? 286 : 94, 80 };
        case Type::trackCard:
        {
            auto& card = static_cast<TrackCardModule&> (panel);
            return (m ? card.getTitleHitBounds() : card.getCoverHitBounds()).getCentre();
        }
        case Type::winampPlayer:
        {
            using Deck = y2k::winamp::DeckId;
            auto& deck = static_cast<WinampModule&> (panel);
            return deck.getDeckLocalPointForTest (m == 1 ? Deck::eq : m == 2 ? Deck::playlist : Deck::main, 139.f, 55.f);
        }
        case Type::recorder:
            if (m) return static_cast<RecorderModule&> (panel).getDotHitBoundsForTest().getCentre();
            return { w / 2, 44 };
        case Type::spectrum: return { m == 2 ? 52 : m == 3 ? w - 52 : 177, 82 };
        default: return { 132, 86 };
    }
}

bool selected (const Stop& stop, const RoomMotion& pose)
{
    switch (stop.type)
    {
        case Type::oscilloscope: case Type::spectrogram3d: case Type::visualStage: return pose.style == stop.mode;
        case Type::utility: return pose.variant == stop.mode;
        case Type::vuMeter: return ! stop.mode || pose.style == stop.mode - 1;
        case Type::spectrum: return pose.style / 10 == stop.mode;
        case Type::tempoKey: case Type::recorder: case Type::winampPlayer: case Type::trackCard: case Type::waveform:
            return pose.zone == stop.mode + 1;
        case Type::wovenScope: return pose.zone == (stop.mode ? stop.mode + 2 : 1);
        case Type::loudness: return (pose.zone >= 10) == (stop.mode != 0);
        default: return true;
    }
}

void picture (Player& player, Visit& visit, int index, Pt at, double now, const Image& base, Image* stage)
{
    auto& pet = visit.pet;
    player.art.setMotion (pet);
    const auto sprite = player.art.frame ({}, route[index].room, 0, 0.f, now, visit.wardrobe, false, 0);
    if (sprite.getWidth() != 40 || sprite.getHeight() != 40)
    {
        check (false, "species has a valid local room cel");
        return;
    }
    auto panel = base.createCopy();
    {
        Graphics g (panel);
        pet.paintOverlay (g, 1, sprite);
        drawSprite (g, sprite, at, 1);
        pet.paintForeground (g);
    }
    const auto body = juce::Rectangle<int> (at.x - 20, at.y - 40, 40, 40);
    const bool painted = changedPixels (panel, base, body) >= 24;
    if (! painted || ! selected (route[index], pet.pose))
        std::fprintf (stderr, "R17 contact %d %s variant %d style %d zone %d at %d,%d ink %d\n",
                      index, player.name.toRawUTF8(), pet.pose.variant, pet.pose.style, pet.pose.zone, at.x, at.y, painted);
    check (painted && selected (route[index], pet.pose), "visible pet uses the chosen style and zone");
    if (shots == File()) return;
    if (route[index].type == Type::vuMeter && route[index].mode == 1 && player.name == "Ginjirotchi")
    {
        if (player.sprint.isNull())
            player.sprint = Image (Image::RGB, 3 * panel.getWidth(), panel.getHeight(), true, SoftwareImageType());
        Graphics (player.sprint).drawImageAt (panel, visit.frames * panel.getWidth(), 0);
        if (visit.frames == 2) save (player.sprint, "sprint");
    }
    {
        Graphics g (player.album);
        const int x = (index % columns) * across + cw * visit.frames;
        const int y = (index / columns) * down;
        g.drawImage (panel, x, y, cw, ch, jlimit (0, panel.getWidth() - cw, at.x - cw / 2),
                     jlimit (0, panel.getHeight() - ch, at.y - ch + 6), cw, ch);
    }
    if (stage)
    {
        const auto story = roomDialogue (route[index].room, pet.pose, 0, true, pet.storyCue(), pet.frozen);
        check (story.line && choicesFor (story.line), "R20 live room has a dialogue set");
        const int slot = index >= 60 ? index - 58 : index % 6;
        const int x = slot % 3 * w, y = slot / 3 * h;
        Graphics g (*stage);
        g.reduceClipRegion (x, y, w, h);
        g.drawImageAt (panel, x + (w - panel.getWidth()) / 2, y + h - panel.getHeight());
    }
}

struct Scene
{
    std::unique_ptr<ModulePanel> panel;
    AnalyserHub::FrameListener* listener = nullptr;
    std::array<Visit, roles> guests;
    int finished = 0;
};

int tour (int first, int count, std::vector<Player>& cast, AudioFormatReader& src, std::vector<Image>& stages)
{
    auto hub = std::make_unique<AnalyserHub>();
    const double rate = src.sampleRate;
    hub->prepare (rate, 512);
    hub->setExternalFrameClock (true);
    std::vector<Scene> rooms ((size_t) count);
    for (int k = 0; k < count; ++k)
    {
        auto& scene = rooms[(size_t) k];
        scene.panel = makePanel (route[first + k], *hub);
        if (! scene.panel) { check (false, "all stops have a real module"); return 0; }
        scene.listener = dynamic_cast<AnalyserHub::FrameListener*> (scene.panel.get());
    }
    int finished = 0;
    std::array<Landing, 3> riders;
    std::array<int, 3> balanced {};
    int dialEdges = 0;
    AudioBuffer<float> block (2, int (rate / hz) + 2);
    for (int tick = -2 * hz; tick < 20 * hz && finished < roles * count; ++tick)
    {
        const auto start = (juce::int64) (rate * (32.8 + tick / (double) hz));
        const int n = (int) ((juce::int64) (rate * (32.8 + (tick + 1) / (double) hz)) - start);
        if (! src.read (&block, 0, n, start, true, true)) { check (false, "decode music for room tour"); return finished; }
        for (int k = 0; k < n; k += 512)
            hub->pushStereo (block.getReadPointer (0, k), block.getReadPointer (1, k), jmin (512, n - k), 2);
        hub->dispatchFrameNow (3. + tick / (double) hz);
        auto snapshot = hub->getLatestFrame();
        if (! snapshot) { check (false, "tour receives a real analyser frame"); return finished; }
        const auto rms = jmax (block.getRMSLevel (0, 0, n), block.getRMSLevel (1, 0, n));
        for (int k = 0; k < count; ++k)
        {
            auto& scene = rooms[(size_t) k];
            if (scene.finished == roles) continue;
            const int index = first + k;
            const auto& stop = route[index];
            auto& panel = *scene.panel;
            if (scene.listener && ! panel.isShowing()) scene.listener->onFrame (*snapshot);
            if (tick < 0) continue;
            Image base;
            const auto area = Landing::floorBounds (panel);
            if (stop.type == Type::vuMeter && ! stop.mode)
            {
                auto& vu = static_cast<VuMeterModule&> (panel);
                for (int r = 0; r < 3; ++r)
                {
                    const int scale = r + 1;
                    auto& rider = riders[(size_t) r];
                    if (! tick) rider.dropAt (panel.localPointToGlobal (Pt (area.getCentreX(), area.getBottom() - 8)));
                    const auto at = panel.getLocalPoint (nullptr, rider.locate (panel, scale, 1. / hz, true));
                    if (rider.pose.activity == Activity::balance) ++balanced[(size_t) r];
                    if (rider.pose.activity == Activity::balance || rider.pose.activity == Activity::jump)
                        dialEdges += ! area.contains (juce::Rectangle<int> (at.x - 20 * scale, at.y - 40 * scale, 40 * scale, 40 * scale));
                    for (int seat = 0; seat < 3; ++seat)
                    {
                        Point<float> contact;
                        bool bar = false;
                        if (! vu.petJamContact (contact, bar, false, seat, nullptr, scale)) continue;
                        const auto target = contact.roundToInt();
                        dialEdges += ! area.contains (juce::Rectangle<int> (target.x - 20 * scale, target.y - 40 * scale, 40 * scale, 40 * scale));
                    }
                }
            }
            if (! tick)
            {
                render (panel);
                const auto point = area.getConstrainedPoint (pointFor (stop, panel));
                // Save the pointer separately, matching a real hand release.
                // The foot is deliberately above the 18 px impact tolerance.
                const auto feet = Pt (point.x, jmin (area.getBottom() - 47, jmax (point.y, area.getY() + 47)));
                for (int r = 0; r < roles; ++r)
                {
                    auto& visit = scene.guests[(size_t) r];
                    visit.pet.dropAt (panel.localPointToGlobal (feet));
                    visit.pet.selection = { (point.x - area.getX()) / (float) area.getWidth(),
                                            (point.y - area.getY()) / (float) area.getHeight() };
                    visit.wardrobe = index < 23 ? 0 : 1 + (index + r) % 5;
                }
            }
            for (int r = 0; r < roles; ++r)
            {
                auto& v = scene.guests[(size_t) r];
                if (v.frames == 3) continue;
                auto& player = cast[(size_t) r];
                const auto at = panel.getLocalPoint (nullptr, v.pet.locate (panel, 1, 1. / hz, rms > .003f, 0, rms));
                const auto activity = v.pet.pose.activity;
                if ((! tick && activity == Activity::fall) || (! v.landed && activity == Activity::land))
                {
                    const bool impact = activity == Activity::land;
                    const auto cel = player.art.frame (impact ? player.impact : player.falling, -1, 0, 0, tick / (double) hz,
                                                       v.wardrobe, false, 0);
                    check (v.pet.droppingOrLanded() && cel.isValid(), "native fall and landing are retained");
                    if (impact) v.landed = v.fell && at.y == area.getBottom() - 2;
                    else v.fell = at.y < area.getBottom() - 2;
                }
                if (! v.take (stop)) continue;
                check (v.landed && ! panel.getPeer(), "landing precedes all live actions on a peerless panel");
                if (! base.isValid())
                {
                    base = render (panel);
                    if (stop.play == Play::prism)
                    {
                        // No editor GL context on this desktop. Identify the
                        // foreground-only check instead of showing a peer error.
                        Graphics g (base);
                        g.fillAll (Colour (0xff171329));
                        g.setColour (Colour (0xffd6e9ff));
                        g.drawText ("MilkDrop  /  FOREGROUND ONLY", 10, 4, base.getWidth() - 20, 22, Justification::centredLeft);
                    }
                }
                auto* board = shots != File() && r == index % roles && v.frames == 1 ? &stages[(size_t) index / 6] : nullptr;
                picture (player, v, index, at, tick / (double) hz, base, board);
                if (++v.frames == 3) { ++scene.finished; ++finished; }
            }
        }
    }
    for (int k = 0; k < count; ++k)
    {
        const auto& scene = rooms[(size_t) k];
        if (auto* recorder = dynamic_cast<RecorderModule*> (scene.panel.get()))
            check (! recorder->isTakingForTest(), "room visit never arms recording");
        for (const auto& v : scene.guests)
            if (v.frames != 3)
            {
                const auto c = v.pet.lastCue();
                std::fprintf (stderr, "R17 incomplete stop %d total %d live %d style %d zone %d progress %d frames %d landed %d\n",
                              first + k, scene.finished, c.active, c.style, c.zone, v.progress, v.frames, v.landed);
                break;
            }
    }
    if (first == 0)
    {
        // Continue each ride on the last real dial reading. A whole visit
        // includes its second arc, from the needle back to the room floor.
        static_assert (route[2].type == Type::vuMeter);
        auto& panel = *rooms[2].panel;
        const auto area = Landing::floorBounds (panel);
        int returned = 0;
        for (int r = 0; r < 3; ++r)
        {
            const int scale = r + 1;
            auto& rider = riders[(size_t) r];
            bool leaving = false;
            for (int n = 0; n < 18 * hz; ++n)
            {
                const auto at = panel.getLocalPoint (nullptr, rider.locate (panel, scale, 1. / hz, true));
                dialEdges += ! area.contains (juce::Rectangle<int> (at.x - 20 * scale, at.y - 40 * scale, 40 * scale, 40 * scale));
                leaving |= rider.pose.activity == Activity::jump;
                if (leaving && rider.pose.activity == Activity::idle && at.y == area.getBottom() - 2 * scale)
                {
                    ++returned;
                    break;
                }
            }
        }
        std::printf ("R17 VU holds 1x/2x/3x %d/%d/%d, returned %d/3, out-of-bounds draws %d\n",
                     balanced[0], balanced[1], balanced[2], returned, dialEdges);
        check (balanced[0] && balanced[1] && balanced[2] && returned == 3 && ! dialEdges,
               "dial riders clear the panel header during ascent, contact and descent");
    }
    std::printf ("R17 room stops %02d..%02d completed %d/%d visits\n", first, first + count - 1, finished, roles * count);
    std::fflush (stdout);
    return finished;
}

void run()
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress noSticky;
    WinampModule::ScopedPreviewMode noPlayback;
    const auto root = File::getCurrentWorkingDirectory().getChildFile ("assets");
    auto names = root.getChildFile ("VirtuPet/role_cut_by_xlsx_40x40").findChildFiles (File::findDirectories, false);
    names.sort();
    if (names.size() != roles) { check (false, "all twenty source species"); return; }
    std::vector<Player> cast ((size_t) roles);
    std::vector<Image> stages ((size_t) (stops + 5) / 6);
    if (shots != File())
        for (auto& img : stages) img = Image (Image::RGB, 3 * w, 2 * h, true, SoftwareImageType());
    for (int i = 0; i < roles; ++i)
    {
        auto& p = cast[(size_t) i];
        p.name = names[i].getFileName();
        VirtuPetModule module (true);
        module.restorePersistentState (p.name, 85.f, 100.f);
        check (module.getRoleName() == p.name && ! module.getPeer(), "restore the exact test pet");
        p.original = module.petJamOriginal();
        p.falling = module.petJamDropFrame (false);
        p.impact = module.petJamDropFrame (true);
        p.art.setRole (p.name);
        p.idle = p.art.frame ({}, 5, 0, 0.f, 0., 0, false, 0.f);
        check (p.original.isValid() && p.falling.isValid() && p.impact.isValid() && p.idle.isValid(), "species room assets loaded");
        for (int earlier = 0; earlier < i; ++earlier)
            check (changedPixels (cast[(size_t) earlier].idle, p.idle, p.idle.getBounds()) > 0,
                   "different pets cannot fall back to another role");
        if (shots != File()) p.album = Image (Image::RGB, columns * across, ((stops + columns - 1) / columns) * down, true, SoftwareImageType());
    }
    AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> input (formats.createReaderFor (root.getChildFile ("winamp_demo_steam/Millennium CRT Showroom.mp3")));
    if (! input || input->numChannels != 2) { check (false, "load local stereo track for real visits"); return; }
    int total = 0;
    std::set<Type> kinds;
    for (const auto& stop : route) kinds.insert (stop.type);
    for (int first = 0; first < stops; first += 15)
        total += tour (first, jmin (15, stops - first), cast, *input, stages);
    if (shots != File())
    {
        // The final plate compares all six gym stations on the same song.
        Graphics g (stages.back());
        g.drawImage (stages[0], 0, 0, w, h, 2*w, 0, w, h);
        g.drawImage (stages[3], w, 0, w, h, 2*w, h, w, h);
    }
    for (const auto& p : cast) save (p.album, "visits-" + p.name);
    for (int i = 0; i < (int) stages.size(); ++i)
        save (stages[(size_t) i], "visits-stage-" + String (i).paddedLeft ('0', 2));
    std::printf ("R17 real panels %d species, %d room families, %d styles and zones, %d visits, %d action frames\n",
                  roles, (int) kinds.size(), stops, total, 3 * total);
    check (total == roles * stops && kinds.size() == 23, "every species completes every room and variant");
}
}
void checkVisits17() { visits17::run(); }
