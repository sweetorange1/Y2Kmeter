#pragma once
#include "source/ui/modules/VirtuPetDex.h"
#include "source/ui/modules/petjam/VuSprint.h"

namespace
{
void checkArrivals21()
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress noSticky;
    AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto song = File::getCurrentWorkingDirectory().getChildFile ("assets/winamp_demo_steam/Millennium CRT Showroom.mp3");
    std::unique_ptr<AudioFormatReader> input (formats.createReaderFor (song));
    check (input != nullptr, "R21 audio to hatch eggs");
    if (! input) return;
    const int n = (int) (input->sampleRate / 20);
    AudioBuffer<float> pcm (2, n);
    std::array<float, 140> levels {};
    juce::int64 pos = 32 * (juce::int64) input->sampleRate;
    for (auto& level : levels)
    {
        check (input->read (&pcm, 0, n, pos, true, true), "R21 read demo");
        level = jmax (pcm.getRMSLevel (0, 0, n), pcm.getRMSLevel (1, 0, n));
        pos += n;
    }

    checkRoomEggs22 (levels);
    Image sheet (Image::RGB, 5 * 84, 4 * 84, true, SoftwareImageType());
    Graphics proof (sheet);
    proof.fillAll (Colour (0xfffff4f8));
    std::set<String> ids, roles;
    int rows = 0, hatched = 0;
    for (int k = 0; k < 20; ++k)
    {
        ModuleWorkspace ws;
        ws.setSize (820, 510);
        ws.setModuleFactory ([] (ModuleType t) -> std::unique_ptr<ModulePanel>
        {
            return t == ModuleType::virtuPet ? PetJamHost::createPet() : nullptr;
        });
        auto* p = dynamic_cast<VirtuPetModule*> (ws.addModuleByType (ModuleType::virtuPet));
        check (p != nullptr, "R21 add pet from workspace");
        if (! p) continue;
        p->setOfflineDeterministicClock (true);
        p->setSignalLevel01 (0.f);
        for (int i = 0; i < 80; ++i) p->stepTickForTest();
        const auto role = p->getRoleName(), id = p->getPetIdentity();
        check (y2k::petdex::isKnownSpeciesName (role) && ids.insert (id).second, "R21 independent known species");
        const auto shell = p->saveModuleSpecificState();
        check (p->isInEggPhase() && (int) shell["eggPhase"] == 1 && p->getDesktopScale() == 1,
               "R21 new pet stays in a 1x egg in silence");
        const bool show = roles.insert (role).second && rows < 4;
        const auto capture = [&] (int column)
        {
            if (show) drawSprite (proof, p->petJamOriginal(), { column * 84 + 42, rows * 84 + 82 }, 2);
        };
        capture (0);
        int last = 0, tick = 0;
        VirtuPetModule resume (true);
        resume.setSize (208, 204);
        for (float rms : levels)
        {
            p->setSignalLevel01 (rms);
            p->stepTickForTest();
            if (++tick == 28)
            {
                const auto split = p->saveModuleSpecificState();
                resume.restoreModuleSpecificState (split);
                resume.setOfflineDeterministicClock (true);
                const auto restored = resume.saveModuleSpecificState();
                check ((int) split["eggPhase"] == 2 && restored["eggPhase"] == split["eggPhase"]
                       && restored["eggStyleId"] == shell["eggStyleId"] && restored["eggFrame"] == split["eggFrame"],
                       "R21 cracked shell resumes at the same cut");
            }
            if (tick > 28)
            {
                resume.setSignalLevel01 (rms);
                resume.stepTickForTest();
            }
            if (! p->isInEggPhase()) break;
            const auto cut = p->getCurrentFrameIdxForTest();
            if (cut > last && cut < 4) { capture (cut); last = cut; }
        }
        capture (4);
        rows += show;
        if (! p->isInEggPhase()) ++hatched;
        check (! p->isInEggPhase() && p->getRoleName() == role && ! resume.isInEggPhase()
               && resume.getRoleName() == role && resume.getPetIdentity() == id, "R21 same hatch after reload");
        check (y2k::petdex::DexStore::getInstance().getEntry (role).unlocked, "R21 hatch unlocks species");
    }
    save (sheet, "hatching");
    std::printf ("R21 added %d independent eggs, hatched %d, %d distinct species\n",
                 (int) ids.size(), hatched, (int) roles.size());
    check (ids.size() == 20 && roles.size() > 1, "R21 additions are not fixed to one species");
}

void checkSprint21()
{
    for (int scale : {1, 2, 3})
        for (int direction : {-1, 1})
        {
            RoomPlay run;
            RoomMotion pose;
            auto cue = book17::cueFor (Play::traffic);
            cue.bounds = {0, 0, 380 * scale, 224 * scale};
            const int origin = (direction == 1 ? 64 : 316) * scale;
            const auto lane = VuSprint::lane (cue, (float) origin, direction, (float) scale);
            const int mark = origin + direction * lane.finish * scale;
            Point<float> feet { (float) origin, 222.f * scale };
            bool ready = false, passed = false, stopped = false, fixed = true;
            int maxStep = 0;
            Image image (Image::ARGB, cue.bounds.getWidth(), cue.bounds.getHeight(), true, SoftwareImageType());
            for (int i = 0; i < 450 && ! run.cycles(); ++i)
            {
                cue.aim ({ (i % 2 ? 351.f : 29.f) * scale, 90.f * scale });
                // The action samples its load when the flag first appears,
                // after the invisible notice/approach interval.
                if (ready) cue.value = (i % 2 ? .04f : .99f);
                const auto old = feet.x;
                run.advance (cue, scale, 0, .025, feet, pose, nullptr);
                if (! pose.propFrame || run.extent().isEmpty()) continue;
                maxStep = jmax (maxStep, roundToInt (std::abs (old - feet.x)));
                const float distance = (feet.x - origin) * direction / scale;
                ready |= distance == 0;
                passed |= distance >= lane.finish;
                stopped |= distance == lane.stop && pose.activity == Activity::cheer;
                if (i % 8 == 0)
                {
                    const Pt post (mark, 200 * scale);
                    image.clear ({ mark, post.y, 1, 1 });
                    Graphics g (image);
                    g.reduceClipRegion (run.extent());
                    run.paint (g, {});
                    fixed &= image.getPixelAt (post.x, post.y).getAlpha() != 0;
                }
            }
            check (lane.finish >= 100 && ready && passed && stopped && fixed && maxStep <= 7 * scale,
                   "R21 runner passes a distant fixed flag on a changing VU reading");
            std::printf ("R21 sprint %dx dir %d mark %d stop %d step %d ready/pass/cheer/post %d%d%d%d\n",
                         scale, direction, lane.finish, lane.stop, maxStep, ready, passed, stopped, fixed);
        }
}
}
