#pragma once

// Run after the local music excerpt has populated the real module's history.
void checkWeaveZones (GinjiArt& art, ModulePanel& panel)
{
    const auto b = Landing::floorBounds (panel);
    const int w = panel.getWidth(), h = panel.getHeight();
    const int floor = b.getBottom() - 2;
    const auto probe = [&] (float ratio)
    {
        Landing pet;
        pet.dropAt ({ b.getX() + juce::roundToInt (ratio * b.getWidth()), b.getCentreY() });
        pet.locate (panel, 1, .025, true);
        return pet.lastCue();
    };
    panel.setParamValue ("splitRatio", .50);
    panel.setParamValue ("mirror", 0.);
    panel.setParamValue ("historyStyle", 1.);
    const auto base = render (panel);
    Image board (Image::RGB, w * 3, h * 2, true, SoftwareImageType());
    std::array<Landing, 3> pets;
    const int zones[] = { 1, 3, 4 };
    int captured = 0;
    for (int j = 0; j < 3; ++j)
    {
        const int x = b.getX() + b.getWidth() * (j + 1) / 4;
        auto& pet = pets[(size_t) j];
        pet.dropAt ({ x, b.getCentreY() });
        bool seen = false;
        int stage = 0, first = -1;
        for (int i = 0; i < 480; ++i)
        {
            const auto p = pet.locate (panel, 1, .025, true, j);
            if (! i) check (pet.lastCue().zone == zones[j], "woven drop selects the real sub-panel");
            const auto& pose = pet.pose;
            if (! pose.live || pose.play != Play::scarf || ! pose.propFrame) continue;
            if (first < 0) first = i;
            if (pose.zone != zones[j] || p.y != floor || (j != 1 && (p.x < b.getCentreX()) != (j == 0))) break;
            seen = true;
            if (i - first != (stage ? 173 : 48)) continue;
            auto img = base.createCopy();
            art.setMotion (pet);
            auto sprite = art.frame ({}, 5, 0, 0.f, i * .025, 0, false, 0);
            {
                Graphics g (img);
                pet.paintOverlay (g, 1, sprite);
                drawSprite (g, sprite, p, 1);
            }
            Graphics g (board);
            g.drawImageAt (img, j * w, stage * h);
            ++captured;
            if (++stage == 2) break;
        }
        check (seen && stage == 2, "woven role holds its side for the entire act");
    }
    save (board, "woven-zones");
    const auto normal = probe (.28f);
    check (normal.anchored && std::any_of (normal.pattern.begin(), normal.pattern.end(), [] (auto x) { return x != 0; }),
           "printed strip contains measured history columns");
    panel.setParamValue ("historyStyle", 0.);
    render (panel);
    check (probe (.28f).zone == 2, "bars produce a punched card");
    panel.setParamValue ("layoutDir", 1.);
    render (panel);
    check (probe (.25f).zone == 4 && probe (.75f).zone == 2, "mirroring swaps waveform and live play");
    panel.setParamValue ("splitRatio", .28);
    render (panel);
    check (probe (.28f).zone == 3 && probe (.41f).zone == 2, "moving the divider moves the seam hit strip");
    for (int n = 0; n < 180; ++n) pets[0].locate (panel, 1, .025, true);
    check (pets[0].lastCue().zone == 4, "a resident follows live layout edits without a second drag");
    panel.setParamValue ("layoutDir", 0.);
    panel.setParamValue ("splitRatio", .50);
    panel.setParamValue ("stylePreset", 1.);
    render (panel);
    std::printf ("Woven %d frames, three placements, mirrored and shifted split\n", captured);
}
