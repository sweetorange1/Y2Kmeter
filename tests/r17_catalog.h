#pragma once
// Opt-in, peerless sprite book for the integrated preview. The 40 px cut
// is exactly what GinjiArt returns. The second atlas composites the live
// room's prop / cut / foreground layers in PetJamHost's paint order.
// Deterministic control samples exercise all the branches, including
// conditions that must never be triggered on a user's desktop (record,
// clipboard, picking a colour, and a hardware alarm, for instance).
namespace
{
namespace book17
{
constexpr int cols = 24, cell = 40, width = 160, height = 128;
constexpr int home = width / 2, ground = height - 8;

constexpr const char* roles[] {
    "Ginjirotchi", "Hashitamatchi", "Hashizotchi", "Kuchipatchi", "Kuchitamatchi",
    "Kusatchi", "Mametchi", "Marutchi", "Masukutchi", "Mimitchi",
    "Nyorotchi", "Oyajitchi", "Pochitchi", "Sekitoritchi", "Takotchi",
    "Tamatchi", "Tarakotchi", "Tongaritchi", "Tonmarutchi", "Zukitchi"
};
static_assert (std::size (roles) == 20);

struct Cel
{
    Landing actor;
    RoomPlay play;
    Pt feet {home, ground};
    int room = 5, outfit = 0, action = 0;
    double time = 0;
    float wet = 0.f;
    bool instrument = false, classic = false, nativeDrop = false;
};

struct Entry
{
    String key, group, name;
    int offset = 0, count = 0;
    bool scene = false;
};

struct Book
{
    std::vector<Cel> frames;
    std::vector<Entry> entries;
    std::set<String> keys;
    std::set<Play> covered;
    String group;

    void start (String id, const char* label, bool scene = true)
    {
        check (id.isNotEmpty() && keys.insert (id).second, "R17 unique animation key");
        entries.push_back ({ id, group, String::fromUTF8 (label), (int) frames.size(), 0, scene });
    }
    void add (const Cel& cel)
    {
        frames.push_back (cel);
        ++entries.back().count;
        if (cel.actor.pose.play != Play::none) covered.insert (cel.actor.pose.play);
    }

    // For act-driven rooms sample each distinct held pose in order, once
    // near its centre. A long hold is split into one-second beats so a prop
    // can still arrive or leave between two identical body cels.
    void play (String id, const char* label, RoomCue cue)
    {
        start (id, label);
        const bool direct = (cue.play == Play::rope && cue.style == 0)
                         || (cue.play == Play::towers && cue.style < 10);
        TraceSurface trace;
        if (direct)
        {
            trace.begin (cue.bounds, 1, cue.play == Play::towers);
            trace.stepped = trace.spectrum && (cue.style == 2 || cue.style == 5);
            for (int x = 0; x < width; ++x)
            {
                const float dx = std::abs (x - cue.anchor.x);
                if (trace.spectrum)
                    trace.point ((float) x, cue.anchor.y + std::min (25.f, dx * .7f), 0, dx < .5f);
                else
                    trace.point ((float) x, 76.f + 3.f * std::sin (dx / 9.f));
            }
        }
        Cel step;
        step.instrument = true;
        step.room = cue.play == Play::traffic ? 1 : 5;
        // A long roll of paper, a second phase echo and the two GPU
        // rotors all extend farther than half of a gallery cell. Start
        // beside the selected object as the user can when dropping a pet.
        const float startX = (cue.play == Play::traffic && cue.style == 0) ? 34.f
                           : (cue.play == Play::keys && cue.zone == 2) ? 45.f
                           : (cue.play == Play::mirror && cue.zone == 1 && cue.style == 1) ? 108.f
                           : (cue.play == Play::fan && cue.variant == 2) ? 56.f : (float) home;
        Point<float> feet (startX, (float) ground);
        auto& pose = step.actor.pose;
        std::vector<Cel> hold;
        const auto flush = [&]
        {
            const int n = (int) hold.size();
            if (! n) return;
            const int beats = std::max (1, (n + 13) / 25);
            for (int k = 0; k < beats; ++k)
                add (hold[(size_t) ((2 * k + 1) * n / (2 * beats))]);
            hold.clear();
        };
        bool began = false;
        int maxStep = 0;
        for (int i = 0; i < 550; ++i)
        {
            step.play.advance (cue, 1, 0, .04, feet, pose, direct ? &trace : nullptr);
            if (step.play.cycles()) break;
            if (pose.play != cue.play || ! pose.live) continue;
            // A stationary approach has its own ready cut. Moving approaches
            // already use the shared walking cycle in the first group.
            if (! pose.propFrame && pose.activity == Activity::walk) continue;
            if (! hold.empty())
            {
                const auto& prev = hold.back().actor.pose;
                if (prev.propFrame != pose.propFrame || prev.variant != pose.variant
                    || prev.cueStep != pose.cueStep || prev.activity != pose.activity
                    || prev.phase != pose.phase || prev.facing != pose.facing)
                    flush();
            }
            began |= pose.propFrame > 0;
            maxStep = std::max (maxStep, pose.cueStep);
            step.feet = feet.roundToInt();
            step.time = i * .04;
            hold.push_back (step);
        }
        flush();
        if (! began || entries.back().count < 2 || ! step.play.cycles()
            || (direct && cue.play == Play::towers && maxStep != 3))
            check (false, ("R17 unfinished room " + id).toRawUTF8());
    }

    void basic();
    void classics();
    void instruments();
    void devices();
};

// At 1x the preview has 2 px of floor. Leave another 6 for the atlas
// margin and never give the character a false supporting line.
RoomCue cueFor (Play kind, int zone = 0, int style = 0, int variant = 0)
{
    RoomCue c;
    c.bounds = { 0, 0, width, ground + 2 };
    c.play = kind;
    c.zone = zone;
    c.style = style;
    c.variant = variant;
    c.active = true;
    c.value = .68f;
    c.aim ({ 98.f, 42.f });
    c.detail = { 79.f, 28.f, 38.f, 28.f };
    c.ink = 0xfff65796;
    return c;
}

#include "r17_cases_classics.h"
#include "r17_cases_rooms.h"
#include "r17_cases_devices.h"

bool writePng (const File& target, const Image& image)
{
    TemporaryFile tmp (target);
    auto out = tmp.getFile().createOutputStream();
    if (! out || ! PNGImageFormat().writeImageToStream (image, *out)) return false;
    out->flush();
    if (out->getStatus().failed()) return false;
    out.reset();
    return tmp.overwriteTargetFileWithTemporary();
}

void exportRole (const Book& book, const File& folder, const String& name,
                 GinjiArt& art, std::set<juce::uint64>& species, int previewOutfit)
{
    const int rows = ((int) book.frames.size() + cols - 1) / cols;
    Image cuts (Image::ARGB, cell * cols, cell * rows, true, SoftwareImageType());
    Image scenes (Image::ARGB, width * cols, height * rows, true, SoftwareImageType());
    const int before = failures;
    art.setRole (name);
    VirtuPetModule nativePet (true);
    nativePet.restorePersistentState (name, 85.f, 100.f);
    nativePet.setSimulationPaused (true);
    check (nativePet.getRoleName() == name, "R17 source role");
    const auto fall = nativePet.petJamDropFrame (false), land = nativePet.petJamDropFrame (true);
    juce::uint64 signature = 0;
    int painted = 0;
    {
        Graphics sprites (cuts);
        Graphics layer (scenes);
        for (size_t i = 0; i < book.frames.size(); ++i)
        {
            const auto& c = book.frames[i];
            const auto x = (int) (i % cols), y = (int) (i / cols);
            art.setMotion (c.actor);
            const auto original = c.nativeDrop ? (c.actor.pose.activity == Activity::land ? land : fall) : Image();
            const auto sprite = art.frame (original, c.room, c.action, 0.f, c.time,
                                           previewOutfit < 0 ? c.outfit : previewOutfit,
                                           c.actor.frozen, c.wet);
            if (! sprite.isValid() || sprite.getWidth() != cell || sprite.getHeight() != cell)
            {
                check (false, ("R17 invalid cut " + name + " at " + String ((int) i)).toRawUTF8());
                continue;
            }
            Image::BitmapData pixels (sprite, Image::BitmapData::readOnly);
            int opaque = 0;
            for (int py = 0; py < cell; ++py)
                for (int px = 0; px < cell; ++px)
                {
                    const auto pixel = pixels.getPixelColour (px, py);
                    opaque += pixel.getAlpha() >= 128 ? 1 : 0;
                    signature = signature * 131u + pixel.getARGB();
                }
            if (opaque < 32 || opaque == cell * cell)
                check (false, ("R17 corrupt alpha " + name + " at " + String ((int) i)).toRawUTF8());
            sprites.drawImageAt (sprite, x * cell, y * cell);
            Graphics::ScopedSaveState clip (layer);
            layer.setOrigin (x * width, y * height);
            layer.reduceClipRegion (0, 0, width, height);
            if (c.instrument)
            {
                Graphics::ScopedSaveState below (layer);
                if (layer.reduceClipRegion (c.play.extent())) c.play.paint (layer, sprite);
            }
            else if (c.classic) c.actor.paintOverlay (layer, 1, sprite);
            drawSprite (layer, sprite, c.feet, 1);
            if (c.instrument) c.play.paintForeground (layer);
            ++painted;
        }
    }
    check (species.insert (signature).second, ("R17 repeated species " + name).toRawUTF8());
    check (painted == (int) book.frames.size(), "R17 full atlas");
    check (writePng (folder.getChildFile (name + ".png"), cuts), "R17 writing sprite atlas");
    check (writePng (folder.getChildFile ("scene-" + name + ".png"), scenes), "R17 writing scene atlas");
    std::printf ("R17 %s %d cuts, %d scenes, %d errors\n", name.toRawUTF8(), painted, painted, failures - before);
    std::fflush (stdout);
}
}

void runR17Catalog()
{
    // A wardrobe pass renders the same poses and foregrounds as the gallery.
    // Leave this unset to retain the original mixed outfit demo sequences.
    const auto outfit = SystemStats::getEnvironmentVariable ("Y2K_R17_OUTFIT", {});
    if (outfit.isNotEmpty() && (outfit.length() != 1 || ! outfit.containsOnly ("012345")))
    {
        check (false, "R17 outfit must be a single digit from 0 to 5");
        return;
    }
    const int previewOutfit = outfit.isEmpty() ? -1 : outfit.getIntValue();
    const File output (SystemStats::getEnvironmentVariable ("Y2K_R17_EXPORT", {}));
    if (output.createDirectory().failed()) { check (false, "R17 export folder"); return; }
    book17::Book book;
    book.basic();
    book.classics();
    book.instruments();
    book.devices();
    for (int i = 1; i <= (int) Play::traffic; ++i)
        check (book.covered.count ((Play) i) == 1, "R17 missing room family");
    if (book.frames.empty() || book.frames.size() > book17::cols * (8192 / book17::height))
    {
        check (false, "R17 atlas dimensions");
        return;
    }
    DynamicObject::Ptr root = new DynamicObject();
    if (previewOutfit >= 0) root->setProperty ("outfit", previewOutfit);
    root->setProperty ("cell", book17::cell);
    root->setProperty ("columns", book17::cols);
    root->setProperty ("frames", (int) book.frames.size());
    root->setProperty ("sceneWidth", book17::width);
    root->setProperty ("sceneHeight", book17::height);
    root->setProperty ("sceneColumns", book17::cols);
    Array<var> roster, listing;
    std::set<String> themes;
    std::set<const RoomLines*> used;
    for (const auto& entry : book.entries)
    {
        check (entry.count >= 2 && entry.offset + entry.count <= (int) book.frames.size(),
               ("R17 incomplete " + entry.key).toRawUTF8());
        DynamicObject::Ptr item = new DynamicObject();
        item->setProperty ("key", entry.key);
        item->setProperty ("group", entry.group);
        item->setProperty ("name", entry.name);
        item->setProperty ("offset", entry.offset);
        item->setProperty ("count", entry.count);
        item->setProperty ("scene", entry.scene);
        if (book.frames[(size_t) entry.offset].instrument || book.frames[(size_t) entry.offset].classic
            || entry.key == "stardust")
        {
            String title;
            Array<var> lines, feet;
            bool spoke = false;
            for (int i = 0; i < entry.count; ++i)
            {
                const auto& cel = book.frames[(size_t) (entry.offset + i)];
                auto story = roomDialogue (cel.room, cel.actor.pose, 0, true, cel.play.storyCue(), cel.actor.frozen);
                if (entry.key == "stardust") story = {"捕星营地", "星光粘在脚上啦"};
                if (story.line)
                {
                    const auto* choices = choicesFor (story.line);
                    check (choices != nullptr, ("R20 missing variants " + entry.key).toRawUTF8());
                    if (choices) used.insert (choices);
                }
                if (story.room) title = String::fromUTF8 (story.room);
                lines.add (story.line ? String::fromUTF8 (story.line) : String());
                spoke |= story.line && *story.line;
                Array<var> xy;
                xy.add (cel.feet.x);
                xy.add (cel.feet.y);
                feet.add (var (xy));
            }
            check (title.isNotEmpty() && spoke, ("R19 no dialogue: " + entry.key).toRawUTF8());
            themes.insert (title);
            item->setProperty ("theme", title);
            item->setProperty ("lines", lines);
            item->setProperty ("feet", feet);
        }
        listing.add (var (item.get()));
    }
    check (themes.size() == 23, "R19 distinct room themes");
    // Export the actual native shell, type and tail. No CSS recreation.
    DynamicObject::Ptr options = new DynamicObject(), ink = new DynamicObject();
    VirtuPetModule narrator (true);
    narrator.restorePersistentState ("Ginjirotchi", 85.f, 100.f);
    narrator.setSize (208, 204);
    narrator.setDesktopScale (1);
    narrator.stepTickForTest();
    for (const auto& group : roomLines)
    {
        if (! used.count (&group)) continue;
        Array<var> lines;
        for (const auto* utf8 : group.zh)
        {
            const auto text = String::fromUTF8 (utf8);
            lines.add (text);
            if (ink->hasProperty (text)) continue;
            narrator.setRoomSpeech (text);
            const auto box = narrator.getSpeechBubbleBoundsForTest();
            if (box.isEmpty()) { check (false, "R20 native bubble geometry"); break; }
            const auto frame = render (narrator);
            const auto crop = frame.getClippedImage (box.expanded (1).withHeight (box.getHeight() + 5));
            MemoryOutputStream png;
            check (PNGImageFormat().writeImageToStream (crop, png), "R20 bubble PNG");
            Array<var> cel;
            cel.add (crop.getWidth());
            cel.add (crop.getHeight());
            cel.add (Base64::toBase64 (png.getData(), png.getDataSize()));
            ink->setProperty (text, var (cel));
        }
        options->setProperty (String::fromUTF8 (group.zh[0]), var (lines));
    }
    root->setProperty ("speechChoices", var (options.get()));
    root->setProperty ("speechInk", var (ink.get()));
    std::set<juce::uint64> species;
    GinjiArt art;
    for (const auto* roleName : book17::roles)
    {
        const String name (roleName);
        book17::exportRole (book, output, name, art, species, previewOutfit);
        roster.add (name);
    }
    root->setProperty ("roles", roster);
    root->setProperty ("actions", listing);
    check (output.getChildFile ("catalog.json").replaceWithText (JSON::toString (var (root.get()))),
           "R17 catalog JSON");
    std::printf ("R17 %zu roles, %zu actions, %zu frames each, %zu total sprite / scene pairs\n",
                 std::size (book17::roles), book.entries.size(), book.frames.size(),
                 book.frames.size() * std::size (book17::roles));
}
}
