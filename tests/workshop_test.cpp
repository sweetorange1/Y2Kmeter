// ============================================================================
// tests/workshop_test.cpp
//   Automated CTest suite for Y2K Meter Steam Workshop preset packaging,
//   privacy sanitization, security validation, cross-resolution scaling,
//   software 16:9 preview card generation, and Steam facade isolation.
// ============================================================================
#include <JuceHeader.h>
#include "source/preset/Y2KPresetPackage.h"
#include "source/steam/Y2KWorkshop.h"
#include "source/ui/PinkXPStyle.h"

#include <cmath>
#include <cstdio>
#include <iostream>

namespace
{
    int gFailures = 0;

    void expect (bool cond, const char* msg)
    {
        if (! cond)
        {
            std::cerr << "[FAIL] " << msg << "\n";
            ++gFailures;
        }
    }

    juce::Image makeTestSticker (int w, int h, juce::Colour col)
    {
        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.fillAll (col);
        g.setColour (juce::Colours::white);
        g.drawRect (0, 0, w, h, 2);
        return img;
    }

    void testSafeStickerPaths()
    {
        expect (  y2k::preset::isSafeRelativeStickerPath ("stickers/sticker_0.png"),     "accept valid sticker path");
        expect (  y2k::preset::isSafeRelativeStickerPath ("stickers/icon-2_ok.PNG"),     "accept valid uppercase PNG");
        expect (! y2k::preset::isSafeRelativeStickerPath ("../evil.png"),                "reject parent traversal");
        expect (! y2k::preset::isSafeRelativeStickerPath ("stickers/../secret.png"),     "reject nested traversal");
        expect (! y2k::preset::isSafeRelativeStickerPath ("C:\\Users\\alice\\a.png"),    "reject drive letter path");
        expect (! y2k::preset::isSafeRelativeStickerPath ("/etc/passwd.png"),            "reject leading slash");
        expect (! y2k::preset::isSafeRelativeStickerPath ("stickers/sub/a.png"),         "reject subfolder");
        expect (! y2k::preset::isSafeRelativeStickerPath ("stickers/payload.exe"),       "reject non-PNG extension");
        expect (! y2k::preset::isSafeRelativeStickerPath ("payload.png"),                "reject root png outside stickers/");
    }

    void testPrivacySanitization()
    {
        juce::ValueTree raw ("PBEQ_Layout");
        raw.setProperty ("gridVisible", true, nullptr);
        raw.setProperty ("inputGainDb", 3.5, nullptr);

        // Utility module with sticky notes text (preserved for sharing in Workshop presets)
        {
            juce::ValueTree m ("Module");
            m.setProperty ("type", "utility", nullptr);
            m.setProperty ("id", "1", nullptr);
            m.setProperty ("x", 0, nullptr);
            m.setProperty ("y", 0, nullptr);
            m.setProperty ("w", 320, nullptr);
            m.setProperty ("h", 220, nullptr);
            juce::ValueTree st ("state");
            st.setProperty ("tool", 6, nullptr);
            juce::ValueTree tools ("tools");
            juce::ValueTree notes ("notes");
            notes.setProperty ("text", juce::String::fromUTF8 ("Mix Checklist:\n- Kick -6 dB\n- 母带目标 -14 LUFS"), nullptr);
            notes.setProperty ("noteSize", 16.0, nullptr);
            tools.appendChild (notes, nullptr);
            st.appendChild (tools, nullptr);
            m.appendChild (st, nullptr);
            raw.appendChild (m, nullptr);
        }

        // Spectrum module with accidental local path property
        {
            juce::ValueTree m ("Module");
            m.setProperty ("type", "spectrum", nullptr);
            m.setProperty ("id", "2", nullptr);
            m.setProperty ("x", 328, nullptr);
            m.setProperty ("y", 0, nullptr);
            m.setProperty ("w", 400, nullptr);
            m.setProperty ("h", 240, nullptr);
            juce::ValueTree st ("state");
            st.setProperty ("fftScale", 1, nullptr);
            st.setProperty ("audioPath", "C:\\Users\\alice\\secret.wav", nullptr);
            st.setProperty ("accidentalLeak", "C:\\Users\\alice\\Documents\\private.txt", nullptr);
            m.appendChild (st, nullptr);
            raw.appendChild (m, nullptr);
        }

        // Perler sticker with local user path
        {
            juce::ValueTree p ("Perler");
            p.setProperty ("path", "C:\\Users\\alice\\Desktop\\cat.png", nullptr);
            p.setProperty ("x", 40, nullptr);
            p.setProperty ("y", 40, nullptr);
            p.setProperty ("cellsW", 16, nullptr);
            p.setProperty ("cellsH", 16, nullptr);
            p.setProperty ("cellSize", 4, nullptr);
            raw.appendChild (p, nullptr);
        }

        // 1) With includeStickers = false
        std::vector<y2k::preset::BundledSticker> stickers;
        juce::StringArray modTypes;
        auto cleanNoStickers = y2k::preset::sanitizeLayoutTreeForShare (raw, false, stickers, nullptr, &modTypes);
        expect (stickers.empty(), "stickers omitted when includeStickers=false");
        expect (cleanNoStickers.getNumChildren() == 2, "only 2 modules remain when stickers excluded");
        expect (modTypes.contains ("utility") && modTypes.contains ("spectrum"), "moduleTypes collected");

        // Verify utility sticky notes text & font size are preserved (and oversized notes clamped)
        const auto utilNode = cleanNoStickers.getChild (0);
        const auto utilNotes = utilNode.getChildWithName ("state").getChildWithName ("tools").getChildWithName ("notes");
        expect (utilNotes.isValid(), "notes node preserved");
        expect (utilNotes.getProperty ("text").toString()
                == juce::String::fromUTF8 ("Mix Checklist:\n- Kick -6 dB\n- 母带目标 -14 LUFS"),
                "utility sticky notes text (multiline + UTF-8) preserved");
        expect ((double) utilNotes.getProperty ("noteSize", 0.0) == 16.0, "non-sensitive noteSize preserved");

        // Verify oversized utility notes text is clamped to Limits::kMaxNoteTextLength
        {
            juce::ValueTree bigSt ("state");
            bigSt.setProperty ("tool", 6, nullptr);
            juce::ValueTree bigTools ("tools");
            juce::ValueTree bigNotes ("notes");
            bigNotes.setProperty ("text", juce::String::repeatedString ("A", y2k::preset::Limits::kMaxNoteTextLength + 500), nullptr);
            bigTools.appendChild (bigNotes, nullptr);
            bigSt.appendChild (bigTools, nullptr);
            const auto clampedSt = y2k::preset::sanitizeModuleStateForShare ("utility", bigSt);
            const auto clampedText = clampedSt.getChildWithName ("tools").getChildWithName ("notes").getProperty ("text").toString();
            expect (clampedText.length() == y2k::preset::Limits::kMaxNoteTextLength,
                    "oversized utility notes text clamped to safe limit");
        }

        // Verify sticky notes survive full buildPayloadXml -> parsePayloadXml round-trip
        {
            y2k::preset::PresetPackage notePkg;
            notePkg.kind       = y2k::preset::PresetKind::layoutOnly;
            notePkg.title      = "Notes Roundtrip";
            notePkg.appVersion = "3.6.1";
            notePkg.layoutTree = cleanNoStickers;
            const auto noteXml = y2k::preset::buildPayloadXml (notePkg);
            y2k::preset::PresetPackage parsedNotePkg;
            juce::String noteErr;
            expect (y2k::preset::parsePayloadXml (noteXml, parsedNotePkg, noteErr), "notes payload XML parsed");
            const auto rtNotes = parsedNotePkg.layoutTree.getChild (0)
                                     .getChildWithName ("state")
                                     .getChildWithName ("tools")
                                     .getChildWithName ("notes");
            expect (rtNotes.isValid()
                    && rtNotes.getProperty ("text").toString()
                       == juce::String::fromUTF8 ("Mix Checklist:\n- Kick -6 dB\n- 母带目标 -14 LUFS"),
                    "utility sticky notes text preserved through payload XML round-trip");
        }

        // Verify accidental local path stripped while fftScale kept
        const auto specState = cleanNoStickers.getChild (1).getChildWithName ("state");
        expect ((int) specState.getProperty ("fftScale", -1) == 1, "safe module param preserved");
        expect (! specState.hasProperty ("audioPath"), "unsafe audioPath stripped");
        expect (! specState.hasProperty ("accidentalLeak"), "value resembling absolute path stripped");

        // 2) With includeStickers = true
        auto provider = [] (const juce::String&, int) { return makeTestSticker (64, 64, juce::Colours::hotpink); };
        auto cleanWithStickers = y2k::preset::sanitizeLayoutTreeForShare (raw, true, stickers, provider);
        expect (stickers.size() == 1, "1 sticker bundled");
        expect (stickers[0].relPath == "stickers/sticker_0.png", "relative sticker path generated");
        const auto perlerNode = cleanWithStickers.getChild (2);
        expect (perlerNode.hasType ("Perler"), "Perler node kept");
        expect (! perlerNode.hasProperty ("path"), "absolute local path removed from Perler");
        expect (perlerNode.getProperty ("relPath").toString() == "stickers/sticker_0.png", "relPath stored");

        // 3) Floating Winamp sanitization (canonical snake_case type "winamp_player" + eqAutoState/trackPresets)
        juce::ValueTree rawFloat ("PBEQ_FloatingModules");
        {
            juce::ValueTree fm ("Module");
            fm.setProperty ("floating", true, nullptr);
            fm.setProperty ("type", "winamp_player", nullptr);
            fm.setProperty ("id", "9", nullptr);
            fm.setProperty ("x", 10, nullptr);
            fm.setProperty ("y", 10, nullptr);
            fm.setProperty ("w", 344, nullptr);
            fm.setProperty ("h", 435, nullptr);
            fm.setProperty ("sx", 3800, nullptr);
            fm.setProperty ("sy", -120, nullptr);
            juce::ValueTree st ("state");
            st.setProperty ("skinPath", "C:\\Users\\alice\\AppData\\Roaming\\Y2Kmeter\\winamp_skins\\a.wsz", nullptr);
            st.setProperty ("eqEnabled", true, nullptr);
            juce::ValueTree eqAuto ("eqAutoState");
            eqAuto.setProperty ("eqAuto", true, nullptr);
            juce::ValueTree trackPresets ("trackPresets");
            juce::ValueTree tp ("preset");
            tp.setProperty ("key", "D:\\PrivateMusic\\secret_demo.mp3", nullptr);
            trackPresets.appendChild (tp, nullptr);
            eqAuto.appendChild (trackPresets, nullptr);
            st.appendChild (eqAuto, nullptr);
            juce::ValueTree tracks ("tracks");
            juce::ValueTree t ("t");
            t.setProperty ("path", "D:\\PrivateMusic\\track01.mp3", nullptr);
            tracks.appendChild (t, nullptr);
            st.appendChild (tracks, nullptr);
            fm.appendChild (st, nullptr);
            rawFloat.appendChild (fm, nullptr);
        }
        auto cleanFloat = y2k::preset::sanitizeFloatingTreeForShare (rawFloat);
        expect (cleanFloat.getNumChildren() == 1, "floating module kept");
        const auto fmOut = cleanFloat.getChild (0);
        expect (! fmOut.hasProperty ("sx") && ! fmOut.hasProperty ("sy"), "multi-monitor sx/sy stripped");
        const auto fmSt = fmOut.getChildWithName ("state");
        expect ((bool) fmSt.getProperty ("eqEnabled", false), "safe winamp eqEnabled preserved");
        expect (! fmSt.hasProperty ("skinPath"), "winamp local skinPath stripped");
        expect (! fmSt.getChildWithName ("tracks").isValid(), "winamp local tracks stripped");
        const auto eqAutoOut = fmSt.getChildWithName ("eqAutoState");
        expect (eqAutoOut.isValid(), "winamp eqAutoState preserved");
        expect (! eqAutoOut.getChildWithName ("trackPresets").isValid(), "winamp per-track EQ auto keys stripped");

        // 4) All 29 canonical ModuleWorkspace type strings survive sanitization (regression for snake_case types)
        const char* const kAllCanonicalTypes[] = {
            "loudness", "oscilloscope", "spectrum", "phase", "dynamics",
            "lufs_realtime", "true_peak", "oscilloscope_wave",
            "phase_correlation", "phase_balance",
            "dynamics_meters", "dynamics_dr", "dynamics_crest",
            "waveform", "vu_meter", "spectrogram", "spectrogram3d",
            "stereo_field", "stereo_map", "virtuPet", "milkdrop",
            "tempo_key", "recorder", "system_monitor", "utility",
            "woven_scope", "harmonic_roll", "visual_stage", "winamp_player"
        };
        juce::ValueTree allMods ("PBEQ_Layout");
        for (int i = 0; i < (int) (sizeof (kAllCanonicalTypes) / sizeof (kAllCanonicalTypes[0])); ++i)
        {
            juce::ValueTree m ("Module");
            m.setProperty ("type", kAllCanonicalTypes[i], nullptr);
            m.setProperty ("id", juce::String (i + 1), nullptr);
            m.setProperty ("x", 0, nullptr);
            m.setProperty ("y", 0, nullptr);
            m.setProperty ("w", 300, nullptr);
            m.setProperty ("h", 200, nullptr);
            allMods.appendChild (m, nullptr);
        }
        std::vector<y2k::preset::BundledSticker> dummyStickers;
        juce::StringArray allTypesOut;
        auto cleanAll = y2k::preset::sanitizeLayoutTreeForShare (allMods, false, dummyStickers, nullptr, &allTypesOut);
        expect (cleanAll.getNumChildren() == 29, "all 29 canonical Y2K module types survive sanitization");
        expect (allTypesOut.contains ("vu_meter") && allTypesOut.contains ("stereo_field")
                && allTypesOut.contains ("winamp_player"),
                "snake_case module types preserved");
    }

    void testPackageRoundTripAndSecurity()
    {
        const auto tempRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("y2k_workshop_unit_test_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
        tempRoot.deleteRecursively();

        y2kpal::ThemeSpec spec;
        spec.hue        = 315.0f;
        spec.brightness = y2kpal::Brightness::Dark;
        spec.neon       = 0.75f;
        spec.pattern    = y2kpal::Pattern::PixelStars;

        // Full Setup package with 1 bundled sticker & MilkDrop visual state
        y2k::preset::PresetPackage srcPkg;
        srcPkg.kind          = y2k::preset::PresetKind::fullSetup;
        srcPkg.title         = "Neon Studio Wall";
        srcPkg.appVersion    = "3.6.0";
        srcPkg.refCanvasW     = 1920;
        srcPkg.refCanvasH     = 1080;
        srcPkg.isStickLayout  = true;
        srcPkg.stickEdge      = 3; // right
        srcPkg.stickThickness = 360;
        srcPkg.chromeHidden   = true;
        srcPkg.moduleTypes    = { "spectrum", "loudness" };
        srcPkg.theme.present     = true;
        srcPkg.theme.isCustom    = true;
        srcPkg.theme.themeName   = "Cyber Pink";
        srcPkg.theme.shareCode   = juce::String (spec.shareCode());
        srcPkg.theme.skinId      = 4; // neon
        srcPkg.theme.includeSkin = true;
        srcPkg.milkdrop.hasVisual      = true;
        srcPkg.milkdrop.visual.tint_r  = 1.25f;
        srcPkg.milkdrop.visual.crt     = true;
        srcPkg.milkdrop.hasWave        = true;
        srcPkg.milkdrop.wave.enabled   = true;
        srcPkg.milkdrop.wave.mode      = 3;

        juce::ValueTree layout ("PBEQ_Layout");
        {
            juce::ValueTree m1 ("Module");
            m1.setProperty ("type", "spectrum", nullptr);
            m1.setProperty ("id", "1", nullptr);
            m1.setProperty ("x", 0, nullptr);
            m1.setProperty ("y", 0, nullptr);
            m1.setProperty ("w", 960, nullptr);
            m1.setProperty ("h", 540, nullptr);
            layout.appendChild (m1, nullptr);

            juce::ValueTree p ("Perler");
            p.setProperty ("relPath", "stickers/sticker_0.png", nullptr);
            p.setProperty ("x", 100, nullptr);
            p.setProperty ("y", 100, nullptr);
            p.setProperty ("cellsW", 16, nullptr);
            p.setProperty ("cellsH", 16, nullptr);
            p.setProperty ("cellSize", 4, nullptr);
            layout.appendChild (p, nullptr);
        }
        srcPkg.layoutTree = layout;
        srcPkg.stickers.push_back ({ "stickers/sticker_0.png", makeTestSticker (64, 64, juce::Colours::cyan) });

        juce::String err;
        const auto pkgDir = tempRoot.getChildFile ("full_pkg");
        expect (y2k::preset::writePackageToDirectory (srcPkg, pkgDir, err), "writePackageToDirectory succeeded");
        expect (pkgDir.getChildFile ("manifest.json").existsAsFile(), "manifest.json exists");
        expect (pkgDir.getChildFile ("payload.xml").existsAsFile(), "payload.xml exists");
        expect (pkgDir.getChildFile ("stickers/sticker_0.png").existsAsFile(), "sticker png written");

        const auto summary = y2k::preset::inspectPackageDirectory (pkgDir);
        expect (summary.valid, "inspectPackageDirectory valid");
        expect (summary.kind == y2k::preset::PresetKind::fullSetup, "summary kind matches");
        expect (summary.moduleCount == 1 && summary.stickerCount == 1, "summary counts match");
        expect (summary.isStickLayout && summary.stickEdge == 3 && summary.chromeHidden,
                "summary records stick mode, stick edge, and chromeHidden");

        y2k::preset::PresetPackage loaded;
        expect (y2k::preset::loadPackageFromDirectory (pkgDir, loaded, err), "loadPackageFromDirectory succeeded");
        expect (loaded.title == "Neon Studio Wall", "title round-tripped");
        expect (loaded.isStickLayout && loaded.stickEdge == 3
                    && loaded.stickThickness == 360 && loaded.chromeHidden,
                "stick mode, edge, thickness, and chromeHidden round-tripped");
        expect (loaded.theme.present && loaded.theme.shareCode == srcPkg.theme.shareCode, "theme shareCode round-tripped");
        expect (loaded.theme.skinId == 4, "skinId round-tripped");
        expect (loaded.milkdrop.hasVisual && loaded.milkdrop.visual.crt, "milkdrop visual round-tripped");
        expect (loaded.milkdrop.hasWave && loaded.milkdrop.wave.mode == 3, "milkdrop wave round-tripped");

        // Resolve bundled sticker safely
        const auto resolved = y2k::preset::resolvePackageStickersForApply (loaded.layoutTree, loaded.sourceDir);
        expect (resolved.getNumChildren() == 2, "resolved layout keeps valid sticker");
        const auto resolvedPath = resolved.getChild (1).getProperty ("path").toString();
        expect (juce::File (resolvedPath).existsAsFile(), "resolved sticker exists on disk");

        // Reject malicious XML with traversal sticker path
        const juce::String evilXml =
            "<Y2K_WorkshopPreset version=\"1\" kind=\"layout\" title=\"Evil\" refCanvasW=\"800\" refCanvasH=\"600\">"
            "<PBEQ_Layout>"
            "<Perler relPath=\"../../Windows/win.ini\" x=\"0\" y=\"0\" cellsW=\"8\" cellsH=\"8\" cellSize=\"4\"/>"
            "<Module type=\"spectrum\" id=\"1\" x=\"0\" y=\"0\" w=\"300\" h=\"200\"/>"
            "</PBEQ_Layout>"
            "</Y2K_WorkshopPreset>";
        y2k::preset::PresetPackage parsedEvil;
        expect (y2k::preset::parsePayloadXml (evilXml, parsedEvil, err), "parsePayloadXml strips malicious sticker safely");
        expect (parsedEvil.layoutTree.getNumChildren() == 1, "malicious Perler traversal node rejected");

        // Reject unsupported schema version
        y2k::preset::PresetPackage badVer;
        expect (! y2k::preset::parsePayloadXml ("<Y2K_WorkshopPreset version=\"99\" kind=\"palette\"/>", badVer, err),
                "future schema version rejected");

        // Test cross-resolution scaling (1920x1080 -> 960x540)
        const auto scaled = y2k::preset::scaleLayoutTreeToCanvas (loaded.layoutTree, 1920, 1080, 960, 540);
        const auto mScaled = scaled.getChild (0);
        expect ((int) mScaled.getProperty ("w") == 480, "width scaled proportionally to 480");
        expect ((int) mScaled.getProperty ("h") == 272 || (int) mScaled.getProperty ("h") == 264,
                "height scaled & snapped to 8px grid");

        // Test 16:9 software preview card renderer & < 1 MB saver
        const auto palCard = y2k::preset::renderPalettePreviewCard (spec, "Cyber Pink", 800, 450);
        expect (palCard.isValid() && palCard.getWidth() == 800 && palCard.getHeight() == 450,
                "palette preview card is 800x450");
        const auto schemCard = y2k::preset::renderLayoutSchematicPreview (loaded, 800, 450);
        expect (schemCard.isValid() && schemCard.getWidth() == 800 && schemCard.getHeight() == 450,
                "layout schematic preview is 800x450");

        juce::File actualPrev;
        expect (y2k::preset::savePreviewImageUnderLimit (
                    palCard, tempRoot.getChildFile ("preview.png"), actualPrev, err),
                "savePreviewImageUnderLimit succeeded");
        expect (actualPrev.existsAsFile()
                && actualPrev.getSize() > 1000
                && actualPrev.getSize() <= y2k::preset::Limits::kMaxPreviewFileBytes,
                "saved preview file strictly under 1 MB Valve limit");

        tempRoot.deleteRecursively();
    }

    void testWorkshopFacadeIsolationAndMock()
    {
        // In non-Steam unit test build, backend must NOT be linked
        expect (! y2k::steam::workshop::backendLinked(), "non-Steam build has no Workshop backend linked");
        expect (! y2k::steam::workshop::available(),     "non-Steam build Workshop unavailable");
        expect (y2k::steam::workshop::getSubscribedItemIds().empty(), "empty subscribed list when unlinked");

        // Install a mock backend to verify full dispatch & listener lifecycle
        static bool mockCalledBrowse  = false;
        static bool mockCalledPublish = false;
        static y2k::steam::workshop::QueryRequest lastBrowseReq {};
        static y2k::steam::workshop::Backend mockBackend {};
        mockBackend.available = []() { return true; };
        mockBackend.getSubscribedItemIds = []() { return std::vector<y2k::steam::workshop::ItemId> { 123456ull }; };
        mockBackend.queryBrowse = [] (const y2k::steam::workshop::QueryRequest& req,
                                      std::function<void (y2k::steam::workshop::QueryResult)> cb)
        {
            mockCalledBrowse = true;
            lastBrowseReq    = req;
            y2k::steam::workshop::QueryResult r;
            r.ok = true;
            r.totalMatching = 1;
            y2k::steam::workshop::ItemInfo it;
            it.id = 123456ull;
            it.title = "Mock Preset";
            r.items.push_back (it);
            if (cb) cb (r);
            return true;
        };
        mockBackend.publishItem = [] (const y2k::steam::workshop::PublishRequest&,
                                      std::function<void (y2k::steam::workshop::PublishResult)> cb)
        {
            mockCalledPublish = true;
            y2k::steam::workshop::PublishResult r;
            r.ok = true;
            r.itemId = 987654ull;
            if (cb) cb (r);
            return true;
        };

        y2k::steam::workshop::detail::installBackend (&mockBackend);
        expect (y2k::steam::workshop::backendLinked() && y2k::steam::workshop::available(),
                "mock backend active");
        expect (y2k::steam::workshop::getSubscribedItemIds().size() == 1, "mock subscribed IDs returned");

        bool gotBrowse = false;
        y2k::steam::workshop::queryBrowse ({}, [&] (y2k::steam::workshop::QueryResult r)
        {
            gotBrowse = r.ok && r.items.size() == 1 && r.items[0].id == 123456ull;
        });
        expect (mockCalledBrowse && gotBrowse, "mock queryBrowse dispatched");
        expect (lastBrowseReq.sort == y2k::steam::workshop::QuerySort::newest
                    && ! lastBrowseReq.bypassCache,
                "default QueryRequest uses newest sort with bypassCache=false");

        y2k::steam::workshop::QueryRequest freshReq;
        freshReq.bypassCache = true;
        y2k::steam::workshop::queryBrowse (freshReq, nullptr);
        expect (lastBrowseReq.bypassCache, "bypassCache=true forwards cleanly to backend");

        bool gotPublish = false;
        y2k::steam::workshop::publishItem ({}, [&] (y2k::steam::workshop::PublishResult r)
        {
            gotPublish = r.ok && r.itemId == 987654ull;
        });
        expect (mockCalledPublish && gotPublish, "mock publishItem dispatched");

        y2k::steam::workshop::ItemId notifiedId = 0;
        const int tok = y2k::steam::workshop::addItemsChangedListener ([&] (y2k::steam::workshop::ItemId id)
        {
            notifiedId = id;
        });
        y2k::steam::workshop::detail::notifyItemsChanged (55555ull);
        expect (notifiedId == 55555ull, "itemsChangedListener received ItemInstalled notification");
        y2k::steam::workshop::removeItemsChangedListener (tok);
        notifiedId = 0;
        y2k::steam::workshop::detail::notifyItemsChanged (77777ull);
        expect (notifiedId == 0, "removed listener no longer notified");

        y2k::steam::workshop::detail::installBackend (nullptr);
        expect (! y2k::steam::workshop::backendLinked(), "backend uninstalled cleanly");

        // Verify standalone steam:// client URIs (zero Steam Overlay occlusion)
        expect (y2k::steam::workshop::getWorkshopHubSteamClientUrl()
                    == "steam://url/SteamWorkshopPage/4972120",
                "Workshop hub steam:// URI targets AppID 4972120");
        expect (y2k::steam::workshop::getItemSteamClientUrl (3654321098ull)
                    == "steam://url/CommunityFilePage/3654321098",
                "Workshop item steam:// URI targets CommunityFilePage/<id>");
        expect (y2k::steam::workshop::getLegalAgreementSteamClientUrl()
                    == "steam://openurl/https://steamcommunity.com/sharedfiles/workshoplegalagreement",
                "Workshop legal agreement steam:// URI wraps official legal URL");
    }

    juce::MemoryBlock makeTestZipBytes (const std::vector<std::pair<juce::String, juce::String>>& entries)
    {
        juce::ZipFile::Builder builder;
        for (const auto& [name, content] : entries)
        {
            auto utf8 = content.toStdString();
            // ZipFile::Builder::addEntry takes ownership of the InputStream*
            builder.addEntry (new juce::MemoryInputStream (utf8.data(), utf8.size(), true),
                              0, name, juce::Time::getCurrentTime());
        }
        juce::MemoryOutputStream out;
        builder.writeToStream (out, nullptr);
        return out.getMemoryBlock();
    }

    void testMilkdropBuiltInAndFullEffectsRoundTrip()
    {
        // Filename validator accepts real installer built-in names & rejects traversal
        expect (y2k::preset::isSafeMilkdropPresetFileName ("0001_$$$ Royal - Mashup (104).milk"),
                "accepts real built-in MilkDrop filename with special chars");
        expect (! y2k::preset::isSafeMilkdropPresetFileName ("../secret.milk"),
                "rejects traversal MilkDrop filename");
        expect (! y2k::preset::isSafeMilkdropPresetFileName ("C:\\presets\\a.milk"),
                "rejects Windows drive path in MilkDrop filename");
        expect (! y2k::preset::isSafeMilkdropPresetFileName ("not_a_preset.txt"),
                "rejects non-.milk extension");

        // External .milk (no presetFileName) must strip presetIndex to avoid wrong jumps
        juce::ValueTree extMd ("state");
        extMd.setProperty ("presetIndex", 42, nullptr);
        extMd.setProperty ("autoMode", true, nullptr);
        const auto cleanExtMd = y2k::preset::sanitizeModuleStateForShare ("milkdrop", extMd);
        expect (! cleanExtMd.hasProperty ("presetIndex"),
                "external MilkDrop strips presetIndex when presetFileName is absent");
        expect ((bool) cleanExtMd.getProperty ("autoMode", false),
                "external MilkDrop keeps autoMode settings");

        // Built-in .milk keeps presetFileName + presetIndex + all visual/wave effects
        juce::ValueTree biMd ("state");
        biMd.setProperty ("presetIndex", 9, nullptr);
        biMd.setProperty ("presetFileName", "0010_Phat_Zylot_EoS Trippy_rotation_v2_alt_colours.milk", nullptr);
        const auto cleanBiMd = y2k::preset::sanitizeModuleStateForShare ("milkdrop", biMd);
        expect (cleanBiMd.getProperty ("presetFileName").toString()
                    == "0010_Phat_Zylot_EoS Trippy_rotation_v2_alt_colours.milk",
                "built-in MilkDrop keeps presetFileName");

        // Full visual (brightness up to 8.0) & wave (mode up to 15, alpha > 1.0) round-trip
        y2k::preset::PresetPackage pkg;
        pkg.kind       = y2k::preset::PresetKind::fullSetup;
        pkg.title      = "MilkDrop Effects QA";
        pkg.layoutTree = juce::ValueTree ("PBEQ_Layout");
        pkg.theme.present   = true;
        pkg.theme.shareCode = y2kpal::ThemeSpec{}.shareCode();

        pkg.milkdrop.presetFileName     = "0010_Phat_Zylot_EoS Trippy_rotation_v2_alt_colours.milk";
        pkg.milkdrop.hasVisual          = true;
        pkg.milkdrop.visual.tint_r      = 1.75f;
        pkg.milkdrop.visual.brightness  = 6.5f;   // Exceeds old 3.0 cap
        pkg.milkdrop.visual.vhs         = true;
        pkg.milkdrop.visual.kaleidoscope = true;
        pkg.milkdrop.visual.offset.value[0]  = 0.45f;
        pkg.milkdrop.visual.offset.ivalue[0] = 12;
        pkg.milkdrop.hasWave            = true;
        pkg.milkdrop.wave.enabled       = true;
        pkg.milkdrop.wave.mode          = 13;     // Exceeds old 8 cap
        pkg.milkdrop.wave.a             = 2.5f;
        pkg.milkdrop.wave.additive      = true;

        const auto xml = y2k::preset::buildPayloadXml (pkg);
        y2k::preset::PresetPackage parsed;
        juce::String err;
        expect (y2k::preset::parsePayloadXml (xml, parsed, err), "MilkDrop full effects XML parses");
        expect (parsed.milkdrop.presetFileName == pkg.milkdrop.presetFileName,
                "MilkDrop built-in presetFileName round-trips");
        expect (std::abs (parsed.milkdrop.visual.brightness - 6.5f) < 1e-3f,
                "MilkDrop brightness 6.5 preserved without clipping to 3.0");
        expect (parsed.milkdrop.visual.vhs && parsed.milkdrop.visual.kaleidoscope,
                "MilkDrop effect toggles preserved");
        expect (parsed.milkdrop.visual.offset.ivalue[0] == 12,
                "MilkDrop kaleido integer offset preserved");
        expect (parsed.milkdrop.wave.enabled && parsed.milkdrop.wave.mode == 13
                    && std::abs (parsed.milkdrop.wave.a - 2.5f) < 1e-3f && parsed.milkdrop.wave.additive,
                "MilkDrop wave mode 13 and alpha 2.5 preserved");
    }

    void testWinampSkinBundlingAndDlcProtection()
    {
        const auto tempRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("y2k_ws_skin_test_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
        tempRoot.createDirectory();

        // 1) Valid classic .wsz & malicious .wsz archive validation
        const auto validZip = makeTestZipBytes ({ { "main.bmp", "BM_FAKE" }, { "pledit.txt", "[Text]" } });
        const auto evilZip  = makeTestZipBytes ({ { "main.bmp", "BM" }, { "payload.exe", "MZ" } });
        const auto travZip  = makeTestZipBytes ({ { "../escape.bmp", "BM" } });
        expect (y2k::preset::isValidWinampSkinArchive (validZip.getData(), validZip.getSize()),
                "accepts valid .wsz zip archive");
        expect (! y2k::preset::isValidWinampSkinArchive (evilZip.getData(), evilZip.getSize()),
                "rejects .wsz archive containing executable");
        expect (! y2k::preset::isValidWinampSkinArchive (travZip.getData(), travZip.getSize()),
                "rejects .wsz archive containing path traversal");

        const auto normalSkinFile = tempRoot.getChildFile ("my_cyber.wsz");
        const auto dlcSkinFile    = tempRoot.getChildFile ("01_supporter_gift.wmz");
        normalSkinFile.replaceWithData (validZip.getData(), validZip.getSize());
        dlcSkinFile.replaceWithData (validZip.getData(), validZip.getSize());

        // 2) Extract normal skin + protect Supporter DLC skin while stripping tracks
        juce::ValueTree rawLayout ("PBEQ_Layout");
        juce::ValueTree rawFloat ("PBEQ_FloatingModules");

        auto makeWinampMod = [] (const juce::String& id, const juce::String& skinPath)
        {
            juce::ValueTree mod ("Module");
            mod.setProperty ("type", "winamp_player", nullptr);
            mod.setProperty ("id", id, nullptr);
            mod.setProperty ("sw", 275, nullptr);
            mod.setProperty ("sh", 348, nullptr);
            mod.setProperty ("relScreenX", 0.9, nullptr);
            mod.setProperty ("relScreenY", 0.85, nullptr);
            juce::ValueTree st ("state");
            st.setProperty ("skinPath", skinPath, nullptr);
            st.setProperty ("volume", 0.75, nullptr);
            juce::ValueTree tracks ("tracks");
            juce::ValueTree trk ("t");
            trk.setProperty ("path", "D:\\PrivateMusic\\secret.flac", nullptr);
            tracks.appendChild (trk, nullptr);
            st.appendChild (tracks, nullptr);
            mod.appendChild (st, nullptr);
            return mod;
        };

        rawFloat.appendChild (makeWinampMod ("f1", normalSkinFile.getFullPathName()), nullptr);
        rawFloat.appendChild (makeWinampMod ("f2", dlcSkinFile.getFullPathName()), nullptr);

        std::vector<y2k::preset::BundledSkin> bundled;
        juce::StringArray dlcNames;
        y2k::preset::WinampSkinBundleOptions opts;
        opts.isSupporterDlcFile = [&dlcSkinFile] (const juce::File& f) { return f == dlcSkinFile; };
        y2k::preset::extractAndBundleWinampSkins (rawLayout, rawFloat, bundled, &dlcNames, opts);

        expect (bundled.size() == 1 && bundled[0].relPath == "skins/winamp_0.wsz",
                "normal Winamp skin bundled to skins/winamp_0.wsz");
        expect (dlcNames.size() == 1 && dlcNames[0] == "01_supporter_gift.wmz",
                "Supporter DLC skin protected as filename marker, not bundled");

        // 3) Sanitize + write + reload from disk
        y2k::preset::PresetPackage pkg;
        pkg.kind         = y2k::preset::PresetKind::fullSetup;
        pkg.title        = "Winamp Skin Bundle QA";
        pkg.layoutTree   = y2k::preset::sanitizeLayoutTreeForShare (rawLayout, false, pkg.stickers);
        pkg.floatingTree = y2k::preset::sanitizeFloatingTreeForShare (rawFloat, &pkg.moduleTypes);
        pkg.winampSkins  = std::move (bundled);
        pkg.theme.present   = true;
        pkg.theme.shareCode = y2kpal::ThemeSpec{}.shareCode();

        const auto pkgDir = tempRoot.getChildFile ("staged_pkg");
        juce::String err;
        expect (y2k::preset::writePackageToDirectory (pkg, pkgDir, err), "writes package with bundled Winamp skin");
        expect (pkgDir.getChildFile ("skins/winamp_0.wsz").existsAsFile(), "bundled skin file exists on disk");

        const auto summary = y2k::preset::inspectPackageDirectory (pkgDir);
        expect (summary.valid && summary.winampSkinCount == 1 && summary.floatingCount == 2,
                "manifest summary reports winampSkinCount=1 and floatingCount=2");

        y2k::preset::PresetPackage loaded;
        expect (y2k::preset::loadPackageFromDirectory (pkgDir, loaded, err), "reloads package with bundled Winamp skin");

        // 4) Resolve skins for subscriber WITH DLC vs WITHOUT DLC
        const auto resolvedWithDlc = y2k::preset::resolvePackageWinampSkinsForApply (
            loaded.floatingTree, loaded.sourceDir,
            [&dlcSkinFile] (const juce::String& name) { return name == "01_supporter_gift.wmz" ? dlcSkinFile : juce::File{}; });
        const auto st0 = resolvedWithDlc.getChild (0).getChildWithName ("state");
        const auto st1 = resolvedWithDlc.getChild (1).getChildWithName ("state");
        expect (juce::File (st0.getProperty ("skinPath").toString()) == pkgDir.getChildFile ("skins/winamp_0.wsz"),
                "subscriber resolves bundled Winamp skin path");
        expect (juce::File (st1.getProperty ("skinPath").toString()) == dlcSkinFile,
                "DLC owner resolves local Supporter DLC skin");
        expect (! st0.getChildWithName ("tracks").isValid(),
                "Winamp tracks remain stripped so subscriber playlist is untouched");

        const auto resolvedNoDlc = y2k::preset::resolvePackageWinampSkinsForApply (
            loaded.floatingTree, loaded.sourceDir,
            [] (const juce::String&) { return juce::File{}; });
        expect (resolvedNoDlc.getChild (1).getChildWithName ("state").getProperty ("skinPath").toString().isEmpty(),
                "non-DLC subscriber falls back cleanly to built-in vector skin");

        // 5) Floating relative screen positioning clamps cleanly inside any display
        const juce::Rectangle<int> smallDisp (0, 0, 1280, 720);
        const auto positioned = y2k::preset::resolveFloatingTreeForDisplay (loaded.floatingTree, smallDisp);
        const auto f0 = positioned.getChild (0);
        const int sx = (int) f0.getProperty ("sx", -1);
        const int sy = (int) f0.getProperty ("sy", -1);
        const int sw = (int) f0.getProperty ("sw", 0);
        const int sh = (int) f0.getProperty ("sh", 0);
        expect (sx >= 0 && sy >= 0 && sx + sw <= smallDisp.getRight() && sy + sh <= smallDisp.getBottom(),
                "floating module normalized relScreenX/Y resolves strictly on-screen");
        expect (sx > 700 && sy > 250, "floating module preserves bottom-right relative corner");

        tempRoot.deleteRecursively();
    }

    void testLargePerlerStickerScaleAndCrossRes()
    {
        // Reproduces enlarged cellSize=1 sticker (952x952 at x=808, y=32 on 2560x1330 canvas)
        // which previously lost scale due to a 400-cell clamp and unscaled <Perler> in scaleLayoutTreeToCanvas.
        juce::ValueTree raw ("PBEQ_Layout");
        {
            juce::ValueTree p ("Perler");
            p.setProperty ("path",     "C:\\Users\\alice\\Pictures\\big_logo.png", nullptr);
            p.setProperty ("x",        808, nullptr);
            p.setProperty ("y",        32,  nullptr);
            p.setProperty ("cellsW",   952, nullptr);
            p.setProperty ("cellsH",   952, nullptr);
            p.setProperty ("cellSize", 1,   nullptr);
            raw.appendChild (p, nullptr);
        }

        const auto bigStickerImg = makeTestSticker (952, 952, juce::Colours::hotpink);
        std::vector<y2k::preset::BundledSticker> stickers;
        const auto sanitized = y2k::preset::sanitizeLayoutTreeForShare (
            raw, true, stickers,
            [&bigStickerImg] (const juce::String&, int) { return bigStickerImg; });

        expect (stickers.size() == 1, "large sticker bundled");
        expect (stickers[0].image.getWidth() == 952 && stickers[0].image.getHeight() == 952,
                "large 952x952 sticker PNG preserved 1:1 without shrinking");
        expect (sanitized.getNumChildren() == 1, "sanitized layout contains Perler node");
        const auto sp = sanitized.getChild (0);
        expect ((int) sp.getProperty ("cellsW") == 952 && (int) sp.getProperty ("cellsH") == 952
                    && (int) sp.getProperty ("cellSize") == 1,
                "sanitizeLayoutTreeForShare preserves enlarged cellsW=952 cellsH=952 cellSize=1 (no 400-cell clamp)");

        // Disk round-trip via writePackageToDirectory + loadPackageFromDirectory + resolvePackageStickersForApply
        const auto tempRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("y2k_workshop_sticker_scale_test_" + juce::Uuid().toString());
        tempRoot.deleteRecursively();
        tempRoot.createDirectory();
        const auto pkgDir = tempRoot.getChildFile ("pkg");

        y2k::preset::PresetPackage pkg;
        pkg.kind       = y2k::preset::PresetKind::fullSetup;
        pkg.title      = "Big Sticker Scale QA";
        pkg.appVersion = "3.6.1";
        pkg.refCanvasW = 2560;
        pkg.refCanvasH = 1330;
        pkg.layoutTree = sanitized;
        pkg.stickers   = stickers;
        pkg.theme.present   = true;
        pkg.theme.shareCode = juce::String (y2kpal::ThemeSpec{}.shareCode());

        juce::String err;
        expect (y2k::preset::writePackageToDirectory (pkg, pkgDir, err),
                "writePackageToDirectory succeeds with 952x952 sticker");

        y2k::preset::PresetPackage loaded;
        expect (y2k::preset::loadPackageFromDirectory (pkgDir, loaded, err),
                "loadPackageFromDirectory reloads 952x952 sticker");

        const auto lp = loaded.layoutTree.getChild (0);
        expect ((int) lp.getProperty ("cellsW") == 952 && (int) lp.getProperty ("cellsH") == 952
                    && (int) lp.getProperty ("cellSize") == 1,
                "parsePayloadXml preserves enlarged cellsW=952 cellsH=952 cellSize=1");

        const auto resolved = y2k::preset::resolvePackageStickersForApply (loaded.layoutTree, loaded.sourceDir);
        expect (resolved.getNumChildren() == 1
                    && juce::File (resolved.getChild (0).getProperty ("path").toString()).existsAsFile(),
                "resolvePackageStickersForApply accepts 952x952 sticker PNG");

        // 1) Same canvas (2560x1330 -> 2560x1330): bit-exact position & size
        {
            const auto same = y2k::preset::scaleLayoutTreeToCanvas (loaded.layoutTree, 2560, 1330, 2560, 1330);
            const auto p0   = same.getChild (0);
            expect ((int) p0.getProperty ("x") == 808 && (int) p0.getProperty ("y") == 32
                        && (int) p0.getProperty ("cellsW") == 952 && (int) p0.getProperty ("cellsH") == 952,
                    "same-canvas apply keeps sticker position and size bit-exact");
        }

        // 2) Half canvas (2560x1330 -> 1280x665): scales down uniformly 0.5x -> 476x476
        {
            const auto half = y2k::preset::scaleLayoutTreeToCanvas (loaded.layoutTree, 2560, 1330, 1280, 665);
            const auto p0   = half.getChild (0);
            expect ((int) p0.getProperty ("cellsW") == 476 && (int) p0.getProperty ("cellsH") == 476,
                    "half-canvas apply scales sticker proportionally from 952x952 to 476x476");
            const int hx = (int) p0.getProperty ("x");
            expect (std::abs (hx - 404) <= 8, "half-canvas sticker x stays aligned with scaled center");

            // 3) Scale back up (1280x665 -> 2560x1330): scales up 2.0x -> 952x952
            const auto dbl = y2k::preset::scaleLayoutTreeToCanvas (half, 1280, 665, 2560, 1330);
            const auto pUp = dbl.getChild (0);
            expect ((int) pUp.getProperty ("cellsW") == 952 && (int) pUp.getProperty ("cellsH") == 952,
                    "larger-canvas apply scales sticker up proportionally from 476x476 to 952x952");
        }

        // 4) Non-uniform aspect ratio (2560x1330 -> 1280x1000): preserves square aspect ratio (zero stretch)
        {
            const auto tall = y2k::preset::scaleLayoutTreeToCanvas (loaded.layoutTree, 2560, 1330, 1280, 1000);
            const auto p0   = tall.getChild (0);
            expect ((int) p0.getProperty ("cellsW") == 476 && (int) p0.getProperty ("cellsH") == 476,
                    "non-uniform target canvas preserves square sticker aspect ratio");
        }

        // 5) Security bound: hostile XML with huge cellsW/cellsH is clamped proportionally to <= 4096 px
        {
            const juce::String hugeXml =
                "<Y2K_WorkshopPreset version=\"1\" kind=\"layout\" title=\"Huge\" refCanvasW=\"2560\" refCanvasH=\"1440\">"
                "<PBEQ_Layout>"
                "<Perler relPath=\"stickers/sticker_0.png\" x=\"0\" y=\"0\" cellsW=\"99999\" cellsH=\"49999\" cellSize=\"4\"/>"
                "</PBEQ_Layout>"
                "</Y2K_WorkshopPreset>";
            y2k::preset::PresetPackage parsedHuge;
            expect (y2k::preset::parsePayloadXml (hugeXml, parsedHuge, err),
                    "parsePayloadXml clamps absurd Perler cell counts safely");
            const auto hp = parsedHuge.layoutTree.getChild (0);
            const int hcw = (int) hp.getProperty ("cellsW");
            const int hch = (int) hp.getProperty ("cellsH");
            const int hcs = (int) hp.getProperty ("cellSize");
            expect (hcs == 4 && hcw * hcs <= y2k::preset::Limits::kMaxStickerRenderDimension
                        && hch * hcs <= y2k::preset::Limits::kMaxStickerRenderDimension
                        && hcw == 1024 && hch == 511,
                    "security clamp bounds rendered pixels to <= 4096 while preserving aspect ratio");
        }

        tempRoot.deleteRecursively();
    }

    void testNoteFontImmuneToCustomTypefaceAndHiDpiReset()
    {
        // Reproduces Windows HiDPI startup garble in Utility Notes:
        //   1) Before async Silkscreen loads, NotesView shapes English text with PinkXP::getNoteFont(15.0f).
        //   2) Async callAsync loads Silkscreen via PinkXP::initCustomTypeface + Typeface::clearTypefaceCache().
        //   3) On HiDPI (1.5x), drawGlyph calls Font::setHeight(h * 1.5f) -> font->resetTypeface().
        //   If getNoteFont did not pin FontOptions::typeface, resetTypeface() re-resolves via
        //   PinkXPLookAndFeel::getTypefaceForFont() -> Silkscreen, rendering prior Verdana glyph IDs
        //   through Silkscreen's glyph table (garbling English while keeping fallback Chinese intact).
        juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());
        PinkXP::initCustomTypeface (nullptr);
        PinkXP::releaseTypefaceCache();
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);

        const juce::Font noteFontBefore = PinkXP::getNoteFont (15.0f);
        auto* tfBefore = noteFontBefore.getTypefacePtr().get();
        expect (tfBefore != nullptr, "getNoteFont resolves a valid system typeface before custom typeface loads");

        auto customTf = PinkXP::loadActiveTypeface();
        expect (customTf != nullptr, "loadActiveTypeface loads Silkscreen/active typeface");
        PinkXP::initCustomTypeface (customTf);

        // Simulate SoftwareRenderer / OpenGL ShaderContext HiDPI 1.5x drawGlyph -> Font::setHeight() -> resetTypeface()
        auto scaledNoteFont = noteFontBefore;
        scaledNoteFont.setHeight (scaledNoteFont.getHeight() * 1.5f);
        auto* tfAfterHiDpi = scaledNoteFont.getTypefacePtr().get();
        expect (tfAfterHiDpi == tfBefore,
                "getNoteFont keeps pinned typeface after initCustomTypeface + clearTypefaceCache + HiDPI setHeight");
        expect (tfAfterHiDpi != customTf.get(),
                "getNoteFont is never hijacked by PinkXPLookAndFeel custom pixel typeface");

        // Fresh getNoteFont after Silkscreen is active must also keep the same pinned system typeface
        const juce::Font noteFontAfter = PinkXP::getNoteFont (15.0f);
        expect (noteFontAfter.getTypefacePtr().get() == tfBefore,
                "subsequent getNoteFont calls remain pinned to system note typeface");

        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        PinkXP::initCustomTypeface (nullptr);
        customTf = nullptr;
        PinkXP::releaseTypefaceCache();
        juce::Typeface::clearTypefaceCache();
    }
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI guiInit;

    testSafeStickerPaths();
    testPrivacySanitization();
    testPackageRoundTripAndSecurity();
    testWorkshopFacadeIsolationAndMock();
    testMilkdropBuiltInAndFullEffectsRoundTrip();
    testWinampSkinBundlingAndDlcProtection();
    testLargePerlerStickerScaleAndCrossRes();
    testNoteFontImmuneToCustomTypefaceAndHiDpiReset();

    if (gFailures == 0)
    {
        std::cout << "WORKSHOP_TEST_ALL_OK\n";
        return 0;
    }

    std::cerr << "WORKSHOP_TEST_FAILED (" << gFailures << " failure(s))\n";
    return 1;
}
