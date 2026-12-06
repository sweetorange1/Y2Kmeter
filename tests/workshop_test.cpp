// ============================================================================
// tests/workshop_test.cpp
//   Automated CTest suite for Y2K Meter Steam Workshop preset packaging,
//   privacy sanitization, security validation, cross-resolution scaling,
//   software 16:9 preview card generation, and Steam facade isolation.
// ============================================================================
#include <JuceHeader.h>
#include "source/preset/Y2KPresetPackage.h"
#include "source/steam/Y2KWorkshop.h"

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

        // Utility module with private notes text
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
            notes.setProperty ("text", "SECRET API KEY & BANK PIN 9999", nullptr);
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

        // Verify utility note text stripped
        const auto utilNode = cleanNoStickers.getChild (0);
        const auto utilNotes = utilNode.getChildWithName ("state").getChildWithName ("tools").getChildWithName ("notes");
        expect (utilNotes.isValid(), "notes node preserved");
        expect (utilNotes.getProperty ("text").toString().isEmpty(), "private notes text stripped");
        expect ((double) utilNotes.getProperty ("noteSize", 0.0) == 16.0, "non-sensitive noteSize preserved");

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
        srcPkg.refCanvasW    = 1920;
        srcPkg.refCanvasH    = 1080;
        srcPkg.moduleTypes   = { "spectrum", "loudness" };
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

        y2k::preset::PresetPackage loaded;
        expect (y2k::preset::loadPackageFromDirectory (pkgDir, loaded, err), "loadPackageFromDirectory succeeded");
        expect (loaded.title == "Neon Studio Wall", "title round-tripped");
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
        static y2k::steam::workshop::Backend mockBackend {};
        mockBackend.available = []() { return true; };
        mockBackend.getSubscribedItemIds = []() { return std::vector<y2k::steam::workshop::ItemId> { 123456ull }; };
        mockBackend.queryBrowse = [] (const y2k::steam::workshop::QueryRequest&,
                                      std::function<void (y2k::steam::workshop::QueryResult)> cb)
        {
            mockCalledBrowse = true;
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
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI guiInit;

    testSafeStickerPaths();
    testPrivacySanitization();
    testPackageRoundTripAndSecurity();
    testWorkshopFacadeIsolationAndMock();

    if (gFailures == 0)
    {
        std::cout << "WORKSHOP_TEST_ALL_OK\n";
        return 0;
    }

    std::cerr << "WORKSHOP_TEST_FAILED (" << gFailures << " failure(s))\n";
    return 1;
}
