#pragma once

// The test owns this offscreen panel. Supply reproducible hardware snapshots
// instead of changing the host's CPU load, battery state or network traffic.
namespace y2k::petjam
{
struct MonitorRoomFixture
{
    using Meter = SystemMonitorModule;
    using Metric = y2k::sys::Metric;
    static void checkRooms (GinjiArt& art)
    {
        using namespace juce;
        y2k::ui::ModuleStickyBackup::ScopedSuppress noSticky;
        Meter panel;
        panel.setBounds (0, 0, 536, 360);
        panel.setVisible (true);
        panel.perCore = panel.infoBar = true;
        auto& snap = panel.snap;
        snap.serial = 1;
        snap.cpuName = "CPU";
        snap.gpuName = "GPU";
        snap.numCores = 12;
        snap.cpuTempC = std::numeric_limits<float>::quiet_NaN();
        snap.gpuTempC = 67.f;
        snap.gpuLoad = 49.f;
        snap.ramUsed = 13. * 1024 * 1024 * 1024;
        snap.ramTotal = 16. * 1024 * 1024 * 1024;
        snap.vramUsed = 3. * 1024 * 1024 * 1024;
        snap.vramTotal = 6. * 1024 * 1024 * 1024;
        snap.diskActive = 75.f;
        snap.hasBattery = false;
        snap.batteryPct = 54.f;
        snap.charging = true;
        constexpr int w = 536, h = 360;
        Image timeline (Image::RGB, w * 3, h * 2, true, SoftwareImageType());
        Image lineup (Image::RGB, 186 * 4, 82 * 3, true, SoftwareImageType());
        int slot = 0, shotsTaken = 0;
        const auto scene = [&] (Meter::Item item, Metric expected, int style, float load, int preview)
        {
            snap.cpuLoad = load;
            snap.coreLoad.fill (load);
            snap.netDownBps = expected == Metric::netUp ? 1024. : 135000.;
            snap.netUpBps = expected == Metric::netUp ? 208000. : 360.;
            snap.hasBattery = item == Meter::itemBattery;
            panel.enabled.fill (true);
            panel.enabled[Meter::itemDisk] = item == Meter::itemDisk;
            panel.style = static_cast<Meter::Style> (style);
            for (const auto& v : panel.buildViews())
                panel.shownFrac[(size_t) v.item] = std::max (0.f, v.frac);
            const auto original = render (panel);
            const auto bounds = Landing::floorBounds (panel);
            const auto tile = panel.cardTileRect_[(size_t) item];
            check (! tile.isEmpty(), "monitor selected tile exists");
            if (tile.isEmpty()) return 0;
            const auto release = tile.getCentre();
            Landing motion;
            motion.dropAt (release);
            int active = 0, first = 0, travel = 0;
            bool landed = false, still = true, selected = true;
            for (int i = 0; i < 620 && ! motion.playCycles(); ++i)
            {
                const auto at = motion.locate (panel, 1, .025, false);
                const auto cue = motion.lastCue();
                selected &= cue.play == Play::fan && cue.zone == 1 + (int) item && cue.anchored
                         && cue.active && cue.variant == (int) expected && cue.region.contains (release.toFloat());
                if (motion.pose.activity == RoomMotion::Activity::land) landed = true;
                if (landed) still &= at.y == bounds.getBottom() - 2;
                if (motion.pose.play != Play::fan || ! motion.pose.live || ! motion.pose.propFrame) continue;
                if (! active) first = at.x;
                travel = std::max (travel, std::abs (first - at.x));
                const int tick = active++;
                const int stage = tick == 26 ? 0 : tick == 157 ? 1 : tick == 225 ? 2 : -1;
                if (stage < 0 || (stage != 1 && preview < 0)) continue;
                art.setMotion (motion);
                auto pic = original.createCopy();
                const auto sprite = art.frame ({}, 5, 0, 0.f, i * .025, 0, false, 0);
                {
                    Graphics g (pic);
                    motion.paintOverlay (g, 1, sprite);
                    drawSprite (g, sprite, at, 1);
                }
                check (motion.overlayBounds (1).contains (cue.anchor.roundToInt()),
                       "monitor tile edge stays in the repaint region");
                if (preview >= 0)
                {
                    Graphics g (timeline);
                    g.drawImageAt (pic, stage * w, preview * h);
                    ++shotsTaken;
                }
                if (stage == 1)
                {
                    Graphics g (lineup);
                    const int x = slot % 4 * 186, y = slot / 4 * 82;
                    g.reduceClipRegion (x, y, 186, 82);
                    g.drawImageAt (pic, x - juce::jlimit (0, w - 186, at.x - 93), y + 82 - h);
                    ++slot;
                }
            }
            if (! selected || ! still || ! landed || motion.playCycles() != 1)
                std::fprintf (stderr, "Monitor style %d item %d selected %d floor %d landed %d cycles %d\n",
                              style, int (item), selected, still, landed, motion.playCycles());
            check (selected && still && landed && motion.playCycles() == 1,
                   "system activity uses the selected tile after touchdown without audio");
            return travel;
        };
        const auto idle = scene (Meter::itemCpu, Metric::cpu, 1, 7, -1);
        const auto high = scene (Meter::itemCpu, Metric::cpu, 1, 96, 0);
        scene (Meter::itemGpu, Metric::gpu, 0, 27, -1);
        scene (Meter::itemCpuTemp, Metric::numMetrics, 2, 27, -1);
        scene (Meter::itemRam, Metric::ram, 1, 27, 1);
        scene (Meter::itemVram, Metric::vram, 3, 27, -1);
        scene (Meter::itemGpuTemp, Metric::gpuTemp, 0, 27, -1);
        snap.cpuTempC = 42.f;
        scene (Meter::itemCpuTemp, Metric::cpuTemp, 0, 27, -1);
        scene (Meter::itemDisk, Metric::disk, 2, 27, -1);
        scene (Meter::itemNet, Metric::netDown, 1, 27, -1);
        scene (Meter::itemNet, Metric::netUp, 1, 27, -1);
        scene (Meter::itemBattery, Metric::battery, 0, 27, -1);
        check (shotsTaken == 6 && slot == 12, "all monitor motion panels rendered");
        check (high > idle && idle > 0, "CPU load moves a grounded pet farther in a gust");
        save (timeline, "monitor-motion");
        save (lineup, "monitor-choices");
        std::printf ("Monitor %d scenes, %d full-size poses, light/heavy gust %d/%d pixels\n",
                     slot, shotsTaken, idle, high);
    }
};
}

static void checkMonitor15 (y2k::petjam::GinjiArt& art)
{
    y2k::petjam::MonitorRoomFixture::checkRooms (art);
}
