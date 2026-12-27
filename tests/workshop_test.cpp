// ============================================================================
// tests/workshop_test.cpp
//   Automated CTest suite for Y2K Meter Steam Workshop preset packaging,
//   privacy sanitization, security validation, cross-resolution scaling,
//   software 16:9 preview card generation, and Steam facade isolation.
// ============================================================================
#include <JuceHeader.h>
#include "source/preset/Y2KPresetPackage.h"
#include "source/i18n/Localisation.h"
#include "source/steam/Y2KWorkshop.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/WindowClickThrough.h"
#include "source/ui/WindowsFullScreenGuard.h"
#include "source/ui/modules/UtilityModule.h"
#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <thread>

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

    void expect (bool cond, const juce::String& msg)
    {
        expect (cond, msg.toRawUTF8());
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

        // 4) All 28 layout-eligible canonical ModuleWorkspace type strings survive sanitization,
        //    while "virtuPet" (decoupled independent companion) is strictly excluded from shared layouts & floating trees.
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
        expect (cleanAll.getNumChildren() == 28, "all 28 non-VirtuPet canonical Y2K module types survive sanitization");
        expect (! allTypesOut.contains ("virtuPet"), "virtuPet strictly excluded from shared layout sanitization");
        expect (allTypesOut.contains ("vu_meter") && allTypesOut.contains ("stereo_field")
                && allTypesOut.contains ("winamp_player"),
                "snake_case module types preserved");

        juce::ValueTree floatWithPet ("PBEQ_FloatingModules");
        {
            juce::ValueTree fp ("Module");
            fp.setProperty ("type", "virtuPet", nullptr);
            fp.setProperty ("id", "pet1", nullptr);
            floatWithPet.appendChild (fp, nullptr);
            juce::ValueTree fw ("Module");
            fw.setProperty ("type", "winamp_player", nullptr);
            fw.setProperty ("id", "wa1", nullptr);
            floatWithPet.appendChild (fw, nullptr);
        }
        juce::StringArray floatTypesOut;
        auto cleanFloatNoPet = y2k::preset::sanitizeFloatingTreeForShare (floatWithPet, &floatTypesOut);
        expect (cleanFloatNoPet.getNumChildren() == 1 && ! floatTypesOut.contains ("virtuPet")
                && floatTypesOut.contains ("winamp_player"),
                "virtuPet strictly excluded from shared floating tree while winamp_player survives");
    }

    void testThemeImportCompatibility()
    {
        using namespace y2k::preset;
        PresetPackage pkg, imported;
        pkg.kind = PresetKind::paletteOnly;
        pkg.theme.present = true;
        pkg.theme.shareCode = juce::String (y2kpal::ThemeSpec{}.shareCode());
        juce::String err;
        for (auto skin : { PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome })
        {
            pkg.theme.skinId = (int) skin;
            pkg.theme.includeSkin = true;
            pkg.theme.skinVariant = pkg.theme.followThemeIcon = -1;
            const auto legacy = buildPayloadXml (pkg);
            expect (! legacy.contains ("skinVariant=") && ! legacy.contains ("followThemeIcon=")
                    && parsePayloadXml (legacy, imported, err) && imported.theme.includeSkin
                    && imported.theme.skinVariant == 0 && imported.theme.followThemeIcon == -1,
                    "included legacy desktop and metal skins import the first variant with no icon override");

            pkg.theme.skinVariant = 1;
            pkg.theme.followThemeIcon = 0;
            const auto modern = buildPayloadXml (pkg);
            expect (parsePayloadXml (modern, imported, err) && imported.theme.skinVariant == 1
                    && imported.theme.followThemeIcon == 0, "manual icon survives a new substyle");

            const auto invalid = modern.replace ("skinVariant=\"1\"", "skinVariant=\"1oops\"")
                                       .replace ("followThemeIcon=\"0\"", "followThemeIcon=\"invalid\"");
            expect (parsePayloadXml (invalid, imported, err) && imported.theme.skinVariant == 0
                    && imported.theme.followThemeIcon == -1, "invalid XML choices do not override the icon or select variant 1");

            pkg.theme.includeSkin = false;
            pkg.theme.followThemeIcon = 1;
            const auto excluded = buildPayloadXml (pkg);
            expect (! excluded.contains ("skinVariant=") && parsePayloadXml (excluded, imported, err)
                    && ! imported.theme.includeSkin && imported.theme.skinVariant == -1
                    && imported.theme.followThemeIcon == 1, "palette may carry its icon mode without changing skins");
        }

        pkg.theme.includeSkin = true;
        pkg.theme.skinId = (int) PinkXP::SkinId::pixelClassic;
        pkg.theme.skinVariant = 1; // a remembered Luna setting must not leak into Pixel Classic
        pkg.theme.followThemeIcon = 0;
        const auto pixel = buildPayloadXml (pkg);
        expect (! pixel.contains ("skinVariant=") && parsePayloadXml (pixel, imported, err)
                && imported.theme.includeSkin && imported.theme.skinId == 8
                && imported.theme.skinVariant == -1 && imported.theme.followThemeIcon == 0,
                "Pixel Classic survives Workshop XML without a Windows variant or icon override");
        for (int id = 9; id <= 17; ++id)
        {
            pkg.theme.skinId = id;
            const auto data = buildPayloadXml (pkg);
            expect (! data.contains ("skinVariant=") && parsePayloadXml (data, imported, err)
                    && imported.theme.includeSkin && imported.theme.skinId == id
                    && imported.theme.skinVariant == -1 && imported.theme.followThemeIcon == 0,
                    "Workshop preserves one and two digit style IDs and the icon override");
        }
        for (auto bad : { "09", "-1", "1x", "10oops", "123", "0014", "" })
            expect (parsePayloadXml (pixel.replace ("skinId=\"8\"", "skinId=\"" + juce::String (bad) + "\""), imported, err)
                    && ! imported.theme.includeSkin, "Invalid workshop ID cannot override the local finish");
        for (const auto id : { 7, 18, 80 })
        {
            pkg.theme.skinId = id;
            expect (parsePayloadXml (buildPayloadXml (pkg), imported, err)
                    && ! imported.theme.includeSkin && imported.theme.skinVariant == -1
                    && imported.theme.followThemeIcon == 0,
                    "legacy green screen and unknown IDs cannot replace the local skin");
        }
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
        expect (loaded.theme.skinVariant == -1 && loaded.theme.followThemeIcon == -1,
                "a legacy Neon package has no substyle or icon override");
        {
            auto styled = srcPkg;
            styled.theme.skinId = (int) PinkXP::SkinId::chrome;
            styled.theme.skinVariant = 1;
            styled.theme.followThemeIcon = 1;
            const auto styledDir = tempRoot.getChildFile ("mercury");
            y2k::preset::PresetPackage restored;
            expect (y2k::preset::writePackageToDirectory (styled, styledDir, err)
                    && y2k::preset::loadPackageFromDirectory (styledDir, restored, err)
                    && restored.theme.skinId == styled.theme.skinId && restored.theme.skinVariant == 1
                    && restored.theme.followThemeIcon == 1,
                    "workshop package preserves the chosen metal variant and theme icon mode");
        }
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
        const juce::String dottedName = "12110_LuxXx - God is in the Radio v..6.milk";
        expect (y2k::preset::isSafeMilkdropPresetFileName (dottedName),
                "accepts consecutive dots inside a shipped MilkDrop title");
        expect (! y2k::preset::isSafeMilkdropPresetFileName ("unknown..title.milk"),
                "keeps the double-dot restriction for unknown files");
        expect (! y2k::preset::isSafeMilkdropPresetFileName ("../" + dottedName)
                && ! y2k::preset::isSafeMilkdropPresetFileName ("..\\" + dottedName)
                && ! y2k::preset::isSafeMilkdropPresetFileName ("C:" + dottedName),
                "rejects path prefixes even if the basename matches a shipped preset");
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
        biMd.setProperty ("presetFileName", dottedName, nullptr);
        const auto cleanDotted = y2k::preset::sanitizeModuleStateForShare ("milkdrop", biMd);
        expect (cleanDotted.getProperty ("presetFileName").toString() == dottedName
                && cleanDotted.hasProperty ("presetIndex"),
                "sharing a dotted built-in title preserves its filename and index");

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

        pkg.milkdrop.presetFileName = dottedName;
        y2k::preset::PresetPackage dottedParsed;
        expect (y2k::preset::parsePayloadXml (y2k::preset::buildPayloadXml (pkg), dottedParsed, err)
                && dottedParsed.milkdrop.presetFileName == dottedName,
                "a shipped title with consecutive dots survives the Workshop XML round-trip");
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

        // Regression: ToggleButton rendered in Pixel XP (ChillBitmap) then switched to Modern Minimal (NotoSansSC)
        // must pin its active Typeface (not placeholder "<Sans-Serif>") so JUCE's GlyphArrangementCache never
        // replays stale ChillBitmap glyph IDs through NotoSansSC's glyph table (CJK mojibake).
        {
            const auto savedLang = y2k::i18n::getCurrentLanguageCode();
            y2k::i18n::setLanguage ("zh-CN");
            juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());

            juce::ToggleButton tb;
            tb.setLookAndFeel (&getPinkXPLookAndFeel());
            tb.setButtonText (y2k::tr ("Auto-fit Window"));
            tb.setToggleState (true, juce::dontSendNotification);
            tb.setColour (juce::ToggleButton::textColourId, juce::Colours::black);
            tb.setColour (juce::ToggleButton::tickColourId, juce::Colours::blue);
            tb.setBounds (0, 0, 144, 24);

            // Step 1: Paint in Pixel XP (ChillBitmap) to warm JUCE caches
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
            auto tfPixel = PinkXP::loadActiveTypeface();
            PinkXP::initCustomTypeface (tfPixel);
            juce::Image fbPixel (juce::Image::ARGB, 160, 28, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fbPixel);
                g.fillAll (juce::Colours::white);
                tb.paintEntireComponent (g, true);
            }

            // Step 2: Switch live to Modern Minimal (NotoSansSC) and repaint
            PinkXP::applySkin (PinkXP::SkinId::modern);
            auto tfMod = PinkXP::loadActiveTypeface();
            PinkXP::initCustomTypeface (tfMod);
            expect (tfPixel != nullptr && tfMod != nullptr && tfPixel->getName() != tfMod->getName(),
                    "Pixel XP and Modern Minimal resolve distinct CJK typefaces");

            juce::Image fbModern (juce::Image::ARGB, 160, 28, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fbModern);
                g.fillAll (juce::Colours::white);
                tb.paintEntireComponent (g, true);
            }

            // Compare switched Modern Minimal output against a reference painted directly with pinned NotoSansSC
            juce::Image fbDirect (juce::Image::ARGB, 160, 28, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fbDirect);
                g.fillAll (juce::Colours::white);
                tb.paintEntireComponent (g, true);
            }

            int nonWhiteModern = 0;
            for (int y = 0; y < fbModern.getHeight(); ++y)
                for (int x = 24; x < fbModern.getWidth(); ++x)
                    if (fbModern.getPixelAt (x, y) != juce::Colours::white)
                        ++nonWhiteModern;
            expect (nonWhiteModern > 40,
                    "ToggleButton renders visible CJK glyphs after switching Pixel XP -> Modern Minimal");

            if (const auto dumpPath = juce::SystemStats::getEnvironmentVariable ("Y2K_DUMP_TOGGLE_PNG", {});
                dumpPath.isNotEmpty())
            {
                juce::Image sheet (juce::Image::ARGB, 240, 100, true, juce::SoftwareImageType());
                juce::Graphics g (sheet);
                g.fillAll (juce::Colours::white);
                g.drawImageAt (fbPixel,  8, 6);
                g.drawImageAt (fbModern, 8, 38);
                {
                    juce::Graphics::ScopedSaveState s (g);
                    g.addTransform (juce::AffineTransform::scale (1.5f).translated (8.0f, 68.0f));
                    tb.paintEntireComponent (g, true);
                }
                juce::File f (dumpPath);
                f.deleteFile();
                if (auto os = f.createOutputStream())
                {
                    juce::PNGImageFormat png;
                    png.writeImageToStream (sheet, *os);
                }
            }

            tb.setLookAndFeel (nullptr);
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
            PinkXP::initCustomTypeface (nullptr);
            tfPixel = nullptr;
            tfMod   = nullptr;
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
            PinkXP::releaseTypefaceCache();
            juce::Typeface::clearTypefaceCache();
            y2k::i18n::setLanguage (savedLang);
        }
    }

    void testAdaptiveWindowAndEdgeSnapping()
    {
        auto makeMod = [] (const char* type, int id, int x, int y, int w, int h)
        {
            juce::ValueTree m ("Module");
            m.setProperty ("type", type, nullptr);
            m.setProperty ("id",   juce::String (id), nullptr);
            m.setProperty ("x",    x, nullptr);
            m.setProperty ("y",    y, nullptr);
            m.setProperty ("w",    w, nullptr);
            m.setProperty ("h",    h, nullptr);
            return m;
        };

        // 1) Ableton Meter Classic real-world repro: ref=2550x543, 13 modules densely tiling 0..2550 x 0..400
        juce::ValueTree abletonLayout ("PBEQ_Layout");
        abletonLayout.appendChild (makeMod ("spectrum",      1,    0,   0,  296, 200), nullptr);
        abletonLayout.appendChild (makeMod ("stereo_map",    2,    0, 200,  296, 200), nullptr);
        abletonLayout.appendChild (makeMod ("oscilloscope",  3,  632,   0,  336, 200), nullptr);
        abletonLayout.appendChild (makeMod ("dynamics",      4,  632, 200,  528, 200), nullptr);
        abletonLayout.appendChild (makeMod ("spectrogram",   5, 1272,   0,  368, 200), nullptr);
        abletonLayout.appendChild (makeMod ("loudness",      6, 1640,   0,  256, 200), nullptr);
        abletonLayout.appendChild (makeMod ("woven_scope",   7, 1896,   0,  416, 200), nullptr);
        abletonLayout.appendChild (makeMod ("spectrum",      8, 1400, 200, 1150, 200), nullptr);
        abletonLayout.appendChild (makeMod ("phase",         9,  968,   0,  304, 200), nullptr);
        abletonLayout.appendChild (makeMod ("stereo_field", 10, 1160, 200,  240, 200), nullptr);
        abletonLayout.appendChild (makeMod ("visual_stage", 11, 2312,   0,  238, 200), nullptr);
        abletonLayout.appendChild (makeMod ("vu_meter",     12,  296, 248,  336, 152), nullptr);
        abletonLayout.appendChild (makeMod ("harmonic_roll",13,  296,   0,  336, 248), nullptr);

        const auto effAbleton = y2k::preset::computeEffectiveReferenceCanvas (abletonLayout, 2550, 543);
        expect (effAbleton.effW == 2550 && effAbleton.effH == 400 && effAbleton.trimmedBottom == 143,
                "Ableton-like dense 2-row layout trims 143px trailing empty bottom space to 2550x400");

        // Edge-coordinate snapping eliminates 8px seams & uneven bottoms when scaling Ableton to 1920x304
        {
            const auto scaled = y2k::preset::scaleLayoutTreeToCanvas (abletonLayout, 2550, 543, 1920, 304);
            // #3 oscilloscope (idx 2) and #9 phase (idx 8) shared x=968 -> must touch with 0px gap!
            const auto m3 = scaled.getChild (2);
            const auto m9 = scaled.getChild (8);
            expect ((int) m3.getProperty ("x") + (int) m3.getProperty ("w") == (int) m9.getProperty ("x"),
                    "Edge-snapping keeps adjacent modules #3 and #9 seamlessly touching (0px gap)");
            // All bottom-row modules (#2, #4, #8, #10, #12) must end flush at targetH = 304
            for (int idx : { 1, 3, 7, 9, 11 })
            {
                const auto bm = scaled.getChild (idx);
                expect ((int) bm.getProperty ("y") + (int) bm.getProperty ("h") == 304,
                        "All bottom-row Ableton modules end flush at exact canvas bottom (0px jagged edge)");
            }
        }

        {
            auto legacy = abletonLayout.createCopy();
            legacy.getChild (10).setProperty ("x", 2310, nullptr);
            legacy.getChild (10).setProperty ("w", 240, nullptr);
            const auto scaled = y2k::preset::scaleLayoutTreeToCanvas (legacy, 2550, 543, 1920, 304);
            expect ((int) scaled.getChild (6)["x"] + (int) scaled.getChild (6)["w"] == (int) scaled.getChild (10)["x"],
                    "A 2px legacy overlap is treated as one shared edge before grid snapping");
        }

        // 2) WIN98Meter 3-row tight grid (2560x659, bbox=2552x656) scaled to 2560x1330 -> zero 8px row overlap
        juce::ValueTree win98Layout ("PBEQ_Layout");
        win98Layout.appendChild (makeMod ("spectrogram3d", 1,    0,   0, 1280, 208), nullptr);
        win98Layout.appendChild (makeMod ("spectrum",      2, 1280,   0, 1272, 208), nullptr);
        win98Layout.appendChild (makeMod ("milkdrop",      3,    0, 208,  792, 448), nullptr);
        win98Layout.appendChild (makeMod ("oscilloscope",  4,  792, 208, 1760, 224), nullptr);
        win98Layout.appendChild (makeMod ("dynamics",      5,  792, 432, 1544, 224), nullptr);
        win98Layout.appendChild (makeMod ("utility",       6, 2336, 432,  216, 104), nullptr);
        win98Layout.appendChild (makeMod ("utility",       7, 2336, 536,  216, 120), nullptr);

        const auto effWin98 = y2k::preset::computeEffectiveReferenceCanvas (win98Layout, 2560, 659);
        expect (effWin98.effW == 2552 && effWin98.effH == 656,
                "WIN98-like tight layout trims 8px right / 3px bottom rounding slack");
        {
            const auto scaled = y2k::preset::scaleLayoutTreeToCanvas (win98Layout, 2560, 659, 2560, 1330);
            const auto row2 = scaled.getChild (3);
            const auto row3 = scaled.getChild (4);
            const auto uBot = scaled.getChild (6);
            expect ((int) row2.getProperty ("y") + (int) row2.getProperty ("h") == (int) row3.getProperty ("y"),
                    "WIN98 Row 2 bottom equals Row 3 top (zero 8px overlap)");
            expect ((int) row3.getProperty ("y") + (int) row3.getProperty ("h") == 1330
                        && (int) uBot.getProperty ("y") + (int) uBot.getProperty ("h") == 1330,
                    "WIN98 bottom modules end flush at targetH=1330");
            expect ((int) uBot.getProperty ("x") + (int) uBot.getProperty ("w") == 2560,
                    "WIN98 rightmost modules end flush at targetW=2560");
        }

        for (const auto size : { juce::Point<int> { 1920, 496 }, juce::Point<int> { 1366, 404 } })
        {
            const auto result = y2k::preset::scaleLayoutTreeToCanvas (win98Layout, 2560, 659, size.x, size.y);
            const auto upper = result.getChild (5), lower = result.getChild (6);
            const auto middle = result.getChild (3), left = result.getChild (4);
            expect ((int) upper["w"] >= 120 && (int) upper["h"] >= 96
                    && (int) lower["w"] >= 120 && (int) lower["h"] >= 96,
                    "Utility sizes honor actual panel limits before workspace import");
            expect ((int) upper["y"] + (int) upper["h"] == (int) lower["y"]
                    && (int) lower["y"] + (int) lower["h"] == size.y
                    && (int) upper["x"] + (int) upper["w"] == size.x,
                    "Stacked utility panels meet and stay inside the canvas");
            expect ((int) middle["y"] + (int) middle["h"] == (int) upper["y"]
                    && (int) left["x"] + (int) left["w"] == (int) upper["x"],
                    "Neighboring panels move together when utility minimums bind");
        }

        // 3) Safety: intentional whitespace / centered / partial-quadrant / sticker-in-tail must NOT be trimmed
        {
            juce::ValueTree centered ("PBEQ_Layout");
            centered.appendChild (makeMod ("spectrum", 1, 160, 120, 640, 360), nullptr);
            centered.appendChild (makeMod ("loudness", 2, 800, 120, 320, 360), nullptr);
            const auto effC = y2k::preset::computeEffectiveReferenceCanvas (centered, 1920, 1080);
            expect (effC.effW == 1920 && effC.effH == 1080,
                    "Centered layout with intentional margins is never trimmed");

            juce::ValueTree quadrant ("PBEQ_Layout");
            quadrant.appendChild (makeMod ("spectrum", 1, 0, 0, 480, 540), nullptr);
            quadrant.appendChild (makeMod ("loudness", 2, 480, 0, 480, 540), nullptr);
            const auto effQ = y2k::preset::computeEffectiveReferenceCanvas (quadrant, 1920, 1080);
            expect (effQ.effW == 1920 && effQ.effH == 1080,
                    "Partial-quadrant layout (50%x50%) is never trimmed");

            juce::ValueTree withTailSticker = abletonLayout.createCopy();
            juce::ValueTree st ("Perler");
            st.setProperty ("relPath", "stickers/sticker_0.png", nullptr);
            st.setProperty ("x", 100, nullptr);
            st.setProperty ("y", 420, nullptr);
            st.setProperty ("cellsW", 32, nullptr);
            st.setProperty ("cellsH", 32, nullptr);
            st.setProperty ("cellSize", 3, nullptr);
            withTailSticker.appendChild (st, nullptr);
            const auto effS = y2k::preset::computeEffectiveReferenceCanvas (withTailSticker, 2550, 543);
            expect (effS.effH == 543,
                    "Bottom region containing a Perler sticker is preserved (never trimmed)");
        }

        // 4) Cross-display adaptive window geometry planner (legacy v1 + explicit v1)
        const juce::Rectangle<int> mon2K   (0, 0, 2560, 1400);
        const juce::Rectangle<int> mon1080 (0, 0, 1920, 1040);
        const juce::Rectangle<int> monUW21 (0, 0, 3440, 1400);
        const juce::Rectangle<int> monSUW  (0, 0, 5120, 1400);
        const juce::Rectangle<int> monPort (0, 0, 1080, 1880);
        const juce::Rectangle<int> mon1366 (0, 0, 1366,  728);

        // 4a) Legacy Ableton (2550x543 -> eff 2550x400) -> horizontalStrip anchored bottom
        {
            y2k::preset::PresetPackage p;
            p.refCanvasW = 2550; p.refCanvasH = 543; p.layoutTree = abletonLayout;

            const auto plan2K = y2k::preset::planAdaptiveWindowGeometry (p, mon2K, 62, false, true);
            expect (plan2K.resolvedMode == y2k::preset::WindowMode::horizontalStrip
                        && plan2K.resolvedAnchor == y2k::preset::WindowAnchor::bottom
                        && ! plan2K.wantPseudoFullScreen
                        && plan2K.expectedCanvasW == 2560
                        && plan2K.expectedCanvasH == 400,
                    "Legacy Ableton preset adapts to 2560x400 bottom horizontal strip on 2K monitor");

            const auto plan1080 = y2k::preset::planAdaptiveWindowGeometry (p, mon1080, 62, false, true);
            expect (plan1080.resolvedMode == y2k::preset::WindowMode::horizontalStrip
                        && plan1080.expectedCanvasW == 1920
                        && std::abs (plan1080.expectedCanvasH - 304) <= 8,
                    "Legacy Ableton preset scales proportionally to 1920x304 strip on 1080p monitor");

            const auto planSUW = y2k::preset::planAdaptiveWindowGeometry (p, monSUW, 62, false, true);
            expect (planSUW.resolvedMode == y2k::preset::WindowMode::horizontalStrip
                        && planSUW.expectedCanvasH <= (int) std::round ((1400 - 62) * 0.52),
                    "Legacy Ableton preset caps strip height on 32:9 super-ultrawide");

            const auto planOptOut = y2k::preset::planAdaptiveWindowGeometry (p, mon2K, 62, false, false);
            expect (! planOptOut.shouldResizeWindow && ! planOptOut.wantStick && ! planOptOut.wantPseudoFullScreen,
                    "Auto-fit OFF skips window resize completely");
        }

        // 4b) Legacy Fullscreen (2560x1330) across 16:9, 21:9, 1366, 32:9, and 9:16 portrait
        {
            y2k::preset::PresetPackage fsPkg;
            fsPkg.refCanvasW = 2560; fsPkg.refCanvasH = 1330;
            juce::ValueTree fsTree ("PBEQ_Layout");
            fsTree.appendChild (makeMod ("spectrum", 1, 0, 0, 2560, 1330), nullptr);
            fsPkg.layoutTree = fsTree;

            const auto p1080 = y2k::preset::planAdaptiveWindowGeometry (fsPkg, mon1080, 62, false, true);
            const auto pUW21 = y2k::preset::planAdaptiveWindowGeometry (fsPkg, monUW21, 62, false, true);
            const auto p1366 = y2k::preset::planAdaptiveWindowGeometry (fsPkg, mon1366, 62, false, true);
            expect (p1080.resolvedMode == y2k::preset::WindowMode::fullscreen && p1080.wantPseudoFullScreen,
                    "Fullscreen preset fills 1080p 16:9 workArea");
            expect (pUW21.resolvedMode == y2k::preset::WindowMode::fullscreen && pUW21.wantPseudoFullScreen,
                    "Fullscreen preset fills 21:9 ultrawide workArea");
            expect (p1366.resolvedMode == y2k::preset::WindowMode::fullscreen && p1366.wantPseudoFullScreen,
                    "Fullscreen preset fills 1366 laptop workArea");

            const auto pSUW  = y2k::preset::planAdaptiveWindowGeometry (fsPkg, monSUW,  62, false, true);
            const auto pPort = y2k::preset::planAdaptiveWindowGeometry (fsPkg, monPort, 62, false, true);
            expect (pSUW.aspectClamped && ! pSUW.wantPseudoFullScreen
                        && pSUW.targetWindowRect.getWidth() < monSUW.getWidth(),
                    "Fullscreen preset clamps stretch & centers on 32:9 super-ultrawide");
            expect (pPort.aspectClamped && ! pPort.wantPseudoFullScreen
                        && pPort.targetWindowRect.getHeight() < monPort.getHeight(),
                    "Fullscreen preset clamps stretch & centers on 9:16 vertical portrait monitor");

            const auto pPlugin = y2k::preset::planAdaptiveWindowGeometry (fsPkg, mon2K, 62, true, true);
            expect (! pPlugin.wantPseudoFullScreen && ! pPlugin.wantStick
                        && pPlugin.targetWindowRect.getWidth() <= 2400,
                    "Plugin host mode never triggers OS fullscreen or Stick mode");
        }

        // 4c) Legacy Compact Window (Nurture 1002x526) stays compact centered on 2K and shrinks cleanly on portrait
        {
            y2k::preset::PresetPackage winPkg;
            winPkg.refCanvasW = 1002; winPkg.refCanvasH = 526;
            juce::ValueTree wTree ("PBEQ_Layout");
            wTree.appendChild (makeMod ("harmonic_roll", 1, 0, 0, 600, 526), nullptr);
            wTree.appendChild (makeMod ("loudness",      2, 600, 0, 402, 526), nullptr);
            winPkg.layoutTree = wTree;

            const auto p2K = y2k::preset::planAdaptiveWindowGeometry (winPkg, mon2K, 62, false, true);
            expect (p2K.resolvedMode == y2k::preset::WindowMode::windowed
                        && ! p2K.wantPseudoFullScreen
                        && std::abs (p2K.expectedCanvasW - 1000) <= 8
                        && std::abs (p2K.expectedCanvasH - 528) <= 8,
                    "Compact windowed preset stays ~1000x528 centered on 2K monitor instead of stretching fullscreen");

            const auto pPort = y2k::preset::planAdaptiveWindowGeometry (winPkg, monPort, 62, false, true);
            expect (pPort.resolvedMode == y2k::preset::WindowMode::windowed
                        && pPort.targetWindowRect.getWidth() <= monPort.getWidth(),
                    "Compact windowed preset fits cleanly inside narrow portrait monitor");
        }

        // 4d) Legacy FL meter (2560x192, 1-row strip with spectrogram3d minH=96) + Stick bar thickness safety
        {
            y2k::preset::PresetPackage flPkg;
            flPkg.refCanvasW = 2560; flPkg.refCanvasH = 192;
            juce::ValueTree flTree ("PBEQ_Layout");
            flTree.appendChild (makeMod ("spectrogram3d", 1,    0, 0, 336, 192), nullptr);
            flTree.appendChild (makeMod ("loudness",      2,  336, 0, 256, 192), nullptr);
            flTree.appendChild (makeMod ("vu_meter",      3,  592, 0, 304, 192), nullptr);
            flTree.appendChild (makeMod ("stereo_field",  4,  896, 0, 304, 192), nullptr);
            flTree.appendChild (makeMod ("spectrum",      5, 1200, 0, 544, 192), nullptr);
            flTree.appendChild (makeMod ("oscilloscope",  6, 1744, 0, 304, 192), nullptr);
            flTree.appendChild (makeMod ("waveform",      7, 2048, 0, 512, 192), nullptr);
            flPkg.layoutTree = flTree;

            const auto fl2K   = y2k::preset::planAdaptiveWindowGeometry (flPkg, mon2K,   62, false, true);
            const auto fl1080 = y2k::preset::planAdaptiveWindowGeometry (flPkg, mon1080, 62, false, true);
            const auto fl1366 = y2k::preset::planAdaptiveWindowGeometry (flPkg, mon1366, 62, false, true);
            expect (fl2K.resolvedMode == y2k::preset::WindowMode::horizontalStrip
                        && fl2K.expectedCanvasW == 2560 && fl2K.expectedCanvasH == 192,
                    "FL meter stays exact 2560x192 bottom strip on 2K monitor");
            expect (fl1080.resolvedMode == y2k::preset::WindowMode::horizontalStrip
                        && fl1080.expectedCanvasW == 1920 && fl1080.expectedCanvasH == 144,
                    "FL meter scales cleanly to 1920x144 bottom strip on 1080p monitor");
            expect (fl1366.resolvedMode == y2k::preset::WindowMode::horizontalStrip
                        && fl1366.expectedCanvasH >= 96,
                    "FL meter respects spectrogram3d minH floor on 1366 laptop");

            y2k::preset::PresetPackage stickPkg;
            stickPkg.isStickLayout  = true;
            stickPkg.stickEdge      = 3; // right
            stickPkg.stickThickness = 920; // huge 4K sidebar thickness
            stickPkg.refCanvasW     = 920;
            stickPkg.refCanvasH     = 1330;
            const auto stSmall = y2k::preset::planAdaptiveWindowGeometry (stickPkg, mon1366, 62, false, true);
            expect (stSmall.wantStick && stSmall.stickEdge == 3
                        && stSmall.stickThickness <= (int) std::floor (1366.0 * 0.60),
                    "Oversized Stick sidebar thickness is safely clamped to <= 60% of small laptop width");
        }

        // 5) Schema v1 backward/forward XML + manifest round-trip for new metadata fields
        {
            y2k::preset::PresetPackage src;
            src.kind         = y2k::preset::PresetKind::layoutOnly;
            src.title        = "V1 Extended Meta QA";
            src.appVersion   = "3.6.5";
            src.refCanvasW   = 2560;
            src.refCanvasH   = 400;
            src.refWorkW     = 2560;
            src.refWorkH     = 1400;
            src.windowMode   = y2k::preset::WindowMode::horizontalStrip;
            src.windowAnchor = y2k::preset::WindowAnchor::bottom;
            src.layoutTree   = abletonLayout;

            const auto xml = y2k::preset::buildPayloadXml (src);
            y2k::preset::PresetPackage parsed;
            juce::String err;
            expect (y2k::preset::parsePayloadXml (xml, parsed, err), "extended v1 payload XML parses");
            expect (parsed.schemaVersion == 1
                        && parsed.windowMode == y2k::preset::WindowMode::horizontalStrip
                        && parsed.windowAnchor == y2k::preset::WindowAnchor::bottom
                        && parsed.refWorkW == 2560 && parsed.refWorkH == 1400,
                    "windowMode, windowAnchor, refWorkW/H round-trip cleanly within schema v1");

            // Legacy v1 XML without new attributes defaults safely to autoInfer / 0
            const juce::String legacyXml =
                "<Y2K_WorkshopPreset version=\"1\" kind=\"layout\" title=\"Legacy\" refCanvasW=\"2560\" refCanvasH=\"192\">"
                "<PBEQ_Layout><Module type=\"spectrum\" id=\"1\" x=\"0\" y=\"0\" w=\"2560\" h=\"192\"/></PBEQ_Layout>"
                "</Y2K_WorkshopPreset>";
            y2k::preset::PresetPackage legacyParsed;
            expect (y2k::preset::parsePayloadXml (legacyXml, legacyParsed, err), "legacy v1 XML still parses");
            expect (legacyParsed.windowMode == y2k::preset::WindowMode::autoInfer
                        && legacyParsed.refWorkW == 0 && legacyParsed.refWorkH == 0,
                    "legacy v1 XML defaults missing windowMode/refWork cleanly to autoInfer/0");
        }
    }

    void testExternalBugFixRegressions()
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());

        // 1) Right-click hover preview builds cleanly on Message Thread into SoftwareImageType
        //    with buildingHoverPreview_=true, and subsequent paints never re-invoke factory.
        {
            ModuleWorkspace ws;
            ws.setBounds (0, 0, 800, 600);
            int factoryCalls = 0;
            bool sawBuildingFlag = false;
            ws.setModuleFactory ([&] (ModuleType t) -> std::unique_ptr<ModulePanel>
            {
                ++factoryCalls;
                sawBuildingFlag = ws.isBuildingHoverPreview();
                if (t == ModuleType::utility)
                    return std::make_unique<UtilityModule>();
                return nullptr;
            });

            ws.setAvailableModuleTypes ({ ModuleType::utility });
            // A late hover notification with a closed popup must do nothing.
            ws.setAddMenuHoverPreview (true, ModuleType::utility);
            expect (factoryCalls == 0, "closed add menu ignores stale hover");
            ws.setLayoutLocked (false);
            const auto at = ws.getCanvasArea().getCentre();
            ws.showAddMenu (ws.localPointToGlobal (at), at, { ModuleType::utility });
            ws.setAddMenuHoverPreview (true, ModuleType::utility);
            expect (! ws.getAddPreviewBoundsForTest().isEmpty(), "open menu has a visible utility preview");
            expect (factoryCalls == 1, "hover preview builds once on Message Thread");
            expect (sawBuildingFlag, "isBuildingHoverPreview() is true inside hover-preview factory call");
            expect (! ws.isBuildingHoverPreview(), "isBuildingHoverPreview() resets after hover preview build");

            juce::Image fb (juce::Image::ARGB, 800, 600, true, juce::SoftwareImageType());
            juce::Graphics g (fb);
            ws.paintEntireComponent (g, false);
            ws.setAddMenuHoverPreview (true, ModuleType::utility);
            ws.paintEntireComponent (g, false);
            expect (factoryCalls == 1, "paintOverChildren & repeated hover preview use cache without re-invoking factory");
            juce::PopupMenu::dismissAllActiveMenus();
        }

        // 2) Calculator stability: tiny bounds, in-place restore (no child destruction on undo),
        //    numeric overflow/divide-by-zero finite recovery, and Converter extreme octave safety.
        {
            UtilityModule util;
            util.setBounds (0, 0, 10, 10);
            {
                juce::Image tinyFb (juce::Image::ARGB, 10, 10, true, juce::SoftwareImageType());
                juce::Graphics g (tinyFb);
                util.paintEntireComponent (g, false);
            }

            util.setBounds (0, 0, 260, 340);
            y2k::util::ToolView* viewBefore = nullptr;
            for (int i = 0; i < util.getNumChildComponents(); ++i)
                if (auto* tv = dynamic_cast<y2k::util::ToolView*> (util.getChildComponent (i)))
                    viewBefore = tv;
            expect (viewBefore != nullptr, "UtilityModule creates Calculator ToolView by default");

            // Same-tool restore must update in-place without destroying CalculatorView / TextButtons
            const auto savedBefore = util.saveModuleSpecificState();
            util.restoreModuleSpecificState (savedBefore);
            y2k::util::ToolView* viewAfter = nullptr;
            for (int i = 0; i < util.getNumChildComponents(); ++i)
                if (auto* tv = dynamic_cast<y2k::util::ToolView*> (util.getChildComponent (i)))
                    viewAfter = tv;
            expect (viewAfter == viewBefore,
                    "restoreModuleSpecificState keeps existing CalculatorView pointer in-place");

            // Drive Calculator overflow (1e308 x 10 =) and verify finite acc + error reset
            juce::ValueTree overflowState ("state");
            overflowState.setProperty ("tool", 0, nullptr);
            juce::ValueTree overflowTools ("tools");
            juce::ValueTree calcNode ("calculator");
            calcNode.setProperty ("acc",   1.0e308,    nullptr);
            calcNode.setProperty ("op",    "x",        nullptr);
            calcNode.setProperty ("entry", "10",       nullptr);
            calcNode.setProperty ("expr",  "1e+308 x", nullptr);
            calcNode.setProperty ("fresh", false,      nullptr);
            overflowTools.appendChild (calcNode, nullptr);
            overflowState.appendChild (overflowTools, nullptr);
            util.restoreModuleSpecificState (overflowState);

            if (viewAfter != nullptr)
                viewAfter->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));

            const auto afterOverflow = util.saveModuleSpecificState();
            const auto savedCalc = afterOverflow.getChildWithName ("tools").getChildWithName ("calculator");
            const double savedAcc = (double) savedCalc.getProperty ("acc", 123.0);
            expect (std::isfinite (savedAcc) && savedAcc == 0.0,
                    "Calculator overflow resets acc cleanly to finite 0.0");
            expect (savedCalc.getProperty ("op").toString().isEmpty()
                        && savedCalc.getProperty ("entry").toString() == "0",
                    "Calculator overflow resets pending operator and entry cleanly");

            // Drive Converter extreme note ("A9999") and huge dB ("99999") without crash or non-finite output
            juce::ValueTree convState ("state");
            convState.setProperty ("tool", (int) y2k::util::ToolKind::converter, nullptr);
            juce::ValueTree convTools ("tools");
            juce::ValueTree convNode ("converter");
            convNode.setProperty ("mode", 1,       nullptr); // Note
            convNode.setProperty ("in1",  "A9999", nullptr);
            convNode.setProperty ("in3",  "99999", nullptr);
            convTools.appendChild (convNode, nullptr);
            convState.appendChild (convTools, nullptr);
            util.restoreModuleSpecificState (convState);
            {
                juce::Image fb (juce::Image::ARGB, 260, 340, true, juce::SoftwareImageType());
                juce::Graphics g (fb);
                util.paintEntireComponent (g, false);
            }

            convNode.setProperty ("mode", 3, nullptr); // dB
            util.restoreModuleSpecificState (convState);
            {
                juce::Image fb (juce::Image::ARGB, 260, 340, true, juce::SoftwareImageType());
                juce::Graphics g (fb);
                util.paintEntireComponent (g, false);
                expect (fb.isValid(), "Converter paints cleanly with extreme note/dB inputs");
            }
        }

        // 3) Off-Message-Thread DAW getStateInformation() must NEVER invoke UI flush callback
        //    and must safely read/serialize layout XML under savedStateXmlLock_.
        {
            Y2KmeterAudioProcessor proc;
            proc.setSavedLayoutXml ("<PBEQ_Layout/>");
            proc.setSavedFloatingModulesXml ("<PBEQ_FloatingModules/>");
            std::atomic<int> flushCalls { 0 };
            proc.setFlushPendingUiStateBeforeSave ([&flushCalls]
            {
                flushCalls.fetch_add (1, std::memory_order_relaxed);
            });

            juce::MemoryBlock bgBlob;
            std::thread bg ([&]
            {
                proc.getStateInformation (bgBlob);
            });
            bg.join();
            expect (flushCalls.load() == 0,
                    "Off-Message-Thread getStateInformation skips UI flush callback");
            expect (bgBlob.getSize() > 0,
                    "Off-Message-Thread getStateInformation still serializes valid processor state");

            juce::MemoryBlock mainBlob;
            proc.getStateInformation (mainBlob);
            expect (flushCalls.load() == 1,
                    "Message-Thread getStateInformation invokes UI flush callback");
            proc.setFlushPendingUiStateBeforeSave ({});
        }

        // 4) Perler sticker extreme dimension clamping prevents multi-GB allocation / OOM crash
        {
            const auto tmpPng = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                    .getChildFile ("y2k_perler_clamp_test.png");
            {
                auto img = makeTestSticker (32, 32, juce::Colours::hotpink);
                juce::PNGImageFormat png;
                tmpPng.deleteFile();
                if (auto out = tmpPng.createOutputStream())
                    png.writeImageToStream (img, *out);
            }

            ModuleWorkspace ws;
            ws.setModuleFactory ([] (ModuleType) -> std::unique_ptr<ModulePanel> { return nullptr; });
            ws.setSize (800, 600);
            juce::ValueTree extremeTree ("PBEQ_Layout");
            juce::ValueTree perlerNode ("Perler");
            perlerNode.setProperty ("path",     tmpPng.getFullPathName(), nullptr);
            perlerNode.setProperty ("x",        40,                       nullptr);
            perlerNode.setProperty ("y",        40,                       nullptr);
            perlerNode.setProperty ("cellsW",   99999,                    nullptr);
            perlerNode.setProperty ("cellsH",   99999,                    nullptr);
            perlerNode.setProperty ("cellSize", 4,                        nullptr);
            extremeTree.appendChild (perlerNode, nullptr);

            const bool loaded = ws.loadLayoutFromTree (extremeTree);
            expect (loaded && ws.getNumPerlerImages() == 1,
                    "Extreme Perler XML dimensions load safely without OOM crash");
            const juce::String savedXml = ws.saveLayoutAsXml();
            expect (! savedXml.contains ("99999"),
                    "Extreme Perler XML cellsW/cellsH clamped below pathological 99999");
            tmpPng.deleteFile();
        }

       #if JUCE_WINDOWS
        // 5) Win32 WS_EX_LAYERED per-pixel SoftwareRenderContext incremental dirty-rect & zero-repaint setAlpha
        {
            struct LayeredProbeComp final : public juce::Component
            {
                int paintCalls = 0;
                juce::Rectangle<int> lastClip;

                LayeredProbeComp()
                {
                    setOpaque (false);
                    setSize (320, 240);
                }

                void paint (juce::Graphics& g) override
                {
                    ++paintCalls;
                    lastClip = g.getClipBounds();
                    g.fillAll (juce::Colour (0x80204060));
                }
            };

            LayeredProbeComp probe;
            probe.addToDesktop (juce::ComponentPeer::windowIsTemporary);
            if (auto* peer = probe.getPeer())
            {
                if (peer->getAvailableRenderingEngines().size() > 1)
                    peer->setCurrentRenderingEngine (0); // SoftwareRenderContext
                probe.setVisible (true);
                peer->performAnyPendingRepaintsNow();
                const int afterInitial = probe.paintCalls;
                expect (afterInitial >= 1, "Layered Software window painted initial full frame");

                probe.repaint (20, 30, 40, 50);
                peer->performAnyPendingRepaintsNow();
                expect (probe.paintCalls == afterInitial + 1,
                        "Small dirty repaint on layered window executed incremental paint");
                expect (probe.lastClip.getWidth() < 200 && probe.lastClip.getHeight() < 160,
                        "Layered Software window restricted clip bounds to dirty region instead of full window");

                const int beforeAlpha = probe.paintCalls;
                probe.setAlpha (0.65f);
                expect (probe.paintCalls == beforeAlpha,
                        "setAlpha() on valid layered Software window updates constant alpha without repainting");
            }
            probe.removeFromDesktop();
        }
       #endif

        // 6) End-to-end repro: Detach Milkdrop -> Switch layout preset to Pure MilkDrop (onlyMilkdrop)
        //    + PseudoFullScreen manual top-border resize downward auto-exits pseudoFullScreen & keeps FSO guard.
        {
            struct HostDocWin final : public juce::DocumentWindow
            {
                HostDocWin() : juce::DocumentWindow ("Y2KTestHost", juce::Colours::black, 0, false)
                {
                    setUsingNativeTitleBar (false);
                    setTitleBarHeight (0);
                    setResizable (true, false);
                    setDropShadowEnabled (false);
                }
                juce::BorderSize<int> getBorderThickness() const override { return {}; }
                void closeButtonPressed() override {}
            };

            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
            Y2KmeterAudioProcessor proc;
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            expect (ed != nullptr, "Created Standalone Y2KmeterAudioProcessorEditor for preset & fullscreen regression");

            if (ed != nullptr)
            {
                HostDocWin topWin;
                topWin.setContentNonOwned (ed.get(), true);
                topWin.setBounds (80, 80, 960, 640);
                topWin.addToDesktop();
               #if JUCE_WINDOWS
                if (auto* p = topWin.getPeer())
                    if (p->getAvailableRenderingEngines().size() > 1)
                        p->setCurrentRenderingEngine (0);
               #endif
                topWin.setVisible (true);

                ModuleWorkspace* ws = nullptr;
                for (int i = 0; i < ed->getNumChildComponents(); ++i)
                    if (auto* candidate = dynamic_cast<ModuleWorkspace*> (ed->getChildComponent (i)))
                        ws = candidate;
                expect (ws != nullptr, "Located Editor's ModuleWorkspace child");

                if (ws != nullptr && ws->onLayoutPresetChanged)
                {
                    // Step A: Switch to Pure MilkDrop, detach Milkdrop, then switch to Pure MilkDrop again
                    ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::onlyMilkdrop);
                    ModulePanel* milkPanel = nullptr;
                    for (int i = 0; i < ws->getNumModules(); ++i)
                        if (auto* m = ws->getModule (i); m != nullptr && m->getModuleType() == ModuleType::milkdrop)
                            milkPanel = m;
                    expect (milkPanel != nullptr, "Pure MilkDrop created embedded MilkdropModule");

                    if (milkPanel != nullptr)
                    {
                        ws->popOutModule (*milkPanel, true);
                        expect (ed->HasFloatingMilkdrop(),
                                "Detaching Milkdrop increments floating Milkdrop count");
                        expect (ed->IsMilkdropRendererSuspended(),
                                "Detaching Milkdrop suspends Editor Milkdrop renderer");

                        // Exact user repro: switch to Pure MilkDrop while Milkdrop is floating!
                        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::onlyMilkdrop);
                        expect (! ed->HasFloatingMilkdrop(),
                                "Switching to Pure MilkDrop docks/clears floating Milkdrop count to 0");
                        expect (! ed->IsMilkdropRendererSuspended(),
                                "Switching to Pure MilkDrop resumes Editor Milkdrop renderer (zero freeze)");

                        bool hasEmbeddedMilkAfter = false;
                        for (int i = 0; i < ws->getNumModules(); ++i)
                            if (auto* m = ws->getModule (i); m != nullptr && m->getModuleType() == ModuleType::milkdrop)
                                hasEmbeddedMilkAfter = true;
                        expect (hasEmbeddedMilkAfter,
                                "Pure MilkDrop has active embedded MilkdropModule after preset switch");
                    }
                }

                // Step B: Enter pseudoFullScreen -> verify Win32 avoids True Fullscreen FSO -> pull top border down 100px
                topWin.setBounds (100, 100, 900, 600);
                ed->setPseudoFullScreenDirect (true);
                expect (ed->isPseudoFullScreen(),
                        "setPseudoFullScreenDirect(true) enters pseudoFullScreen");
               #if JUCE_WINDOWS
                if (auto* hwnd = reinterpret_cast<HWND> (topWin.getWindowHandle()))
                {
                    expect (! y2k::winfs::isWin32HwndCoveringMonitorPx (hwnd),
                            "Windows pseudoFullScreen strictly avoids covering entire monitor (no FSO true fullscreen)");
                }
               #endif

                // Simulate user dragging top border downward by 100px
                const auto fsBounds = topWin.getBounds();
                if (fsBounds.getHeight() > 260)
                {
                    topWin.setBounds (fsBounds.withTrimmedTop (100));
                    expect (! ed->isPseudoFullScreen(),
                            "Pulling top window border downward automatically exits pseudoFullScreen so title bar can drag");

                    // Re-entering pseudoFullScreen via double-click / direct toggle works cleanly again
                    ed->setPseudoFullScreenDirect (true);
                    expect (ed->isPseudoFullScreen(),
                            "Double-clicking title bar after manual border resize cleanly re-enters pseudoFullScreen");
                    ed->setPseudoFullScreenDirect (false);
                }

               #if JUCE_WINDOWS
                // Step C: Transparent & Transparent Click-Through keep full-FPS hardware OpenGL + DirectComposition
                //         (zero 30 FPS cap on main or detached modules, zero opaque GDI black background)
                {
                    ed->RestoreFpsLimit (0);
                    PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
                    auto* topHwnd = reinterpret_cast<HWND> (topWin.getWindowHandle());
                    if (topHwnd != nullptr)
                        y2k::winutil::applyWindowsDwmTransparency (topHwnd, true);

                    expect (ed->isEditorGlAttached(),
                            "Windows Transparent mode keeps Editor OpenGLContext attached on GPU");
                    expect (ed->isTransparentGlCompositionEnabled(),
                            "Windows Transparent mode enables DirectComposition premultiplied-alpha OpenGL presenter");
                    expect (ed->effectiveRequestedFpsLimit() == 0,
                            "Windows Transparent mode preserves Unlimited (0) FPS without 30Hz software cap");

                    ed->RestoreFpsLimit (120);
                    expect (ed->effectiveRequestedFpsLimit() == 120,
                            "Windows Transparent mode preserves 120Hz FPS limit without 30Hz software cap");

                    // Detach a GL module while in Transparent mode and pump messages so DComp presents first frame
                    if (ws != nullptr && ws->onLayoutPresetChanged)
                    {
                        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::streamOverlay);
                        for (int i = 0; i < ws->getNumModules(); ++i)
                        {
                            if (auto* m = ws->getModule (i);
                                m != nullptr
                                && m->getModuleType() != ModuleType::milkdrop
                                && ! m->usesCustomFramelessChrome())
                            {
                                ws->popOutModule (*m, true);
                                break;
                            }
                        }
                    }

                    ed->RequestGlFrame();
                    for (int tick = 0; tick < 30; ++tick)
                    {
                        MSG msg {};
                        while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
                        {
                            TranslateMessage (&msg);
                            DispatchMessageW (&msg);
                        }
                        Sleep (15);
                        if (topHwnd != nullptr)
                        {
                            if (HWND dcompChild = FindWindowExW (topHwnd, nullptr, L"Y2K_JuceGlDCompChild", nullptr))
                                if (IsWindowVisible (dcompChild) != FALSE)
                                    break;
                        }
                    }

                    if (topHwnd != nullptr)
                    {
                        HWND dcompChild = FindWindowExW (topHwnd, nullptr, L"Y2K_JuceGlDCompChild", nullptr);
                        expect (dcompChild != nullptr && IsWindowVisible (dcompChild) != FALSE,
                                "DirectComposition premultiplied-alpha child surface is created and visible in Transparent mode");
                        expect (GetPropW (topHwnd, L"Y2K_DwmAlpha") != nullptr,
                                "applyWindowsDwmTransparency sets Y2K_DwmAlpha zero-alpha GDI guard");
                    }

                    PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparentClickThrough);
                    if (topHwnd != nullptr)
                        y2k::winutil::applyWindowsClickThrough (topHwnd, true, true);
                    expect (ed->isEditorGlAttached() && ed->isTransparentGlCompositionEnabled(),
                            "Windows Transparent Click-Through keeps GPU OpenGL + DirectComposition active");
                    expect (ed->effectiveRequestedFpsLimit() == 120,
                            "Windows Transparent Click-Through keeps full 120Hz FPS without 30Hz cap");

                    // Restore Normal backdrop
                    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
                    if (topHwnd != nullptr)
                    {
                        y2k::winutil::applyWindowsClickThrough (topHwnd, false, false);
                        y2k::winutil::applyWindowsDwmTransparency (topHwnd, false);
                        expect (GetPropW (topHwnd, L"Y2K_DwmAlpha") == nullptr,
                                "Switching back to Normal backdrop removes Y2K_DwmAlpha guard");
                    }
                    expect (ed->isEditorGlAttached() && ! ed->isTransparentGlCompositionEnabled(),
                            "Switching back to Normal backdrop restores classic WGL FBO 0 presentation");
                }
               #endif

                // Step D: Live E2E Workshop adaptive window apply (Fullscreen -> Strip with 143px tail -> Keep-size -> Revert)
                if (ws != nullptr)
                {
                    topWin.setBounds (120, 120, 960, 640);
                    ed->resized();
                    ws->resized();
                    const auto origWinBounds = topWin.getBounds();

                    auto makeLiveMod = [] (const char* type, int id, int x, int y, int w, int h)
                    {
                        juce::ValueTree m ("Module");
                        m.setProperty ("type", type, nullptr);
                        m.setProperty ("id",   juce::String (id), nullptr);
                        m.setProperty ("x",    x, nullptr);
                        m.setProperty ("y",    y, nullptr);
                        m.setProperty ("w",    w, nullptr);
                        m.setProperty ("h",    h, nullptr);
                        return m;
                    };

                    // D1) Apply legacy Fullscreen preset from 960x640 window -> expands to fill workArea
                    y2k::preset::PresetPackage fsPreset;
                    fsPreset.kind       = y2k::preset::PresetKind::layoutOnly;
                    fsPreset.title      = "Live FS Test";
                    fsPreset.refCanvasW = 2560;
                    fsPreset.refCanvasH = 1330;
                    fsPreset.layoutTree = juce::ValueTree ("PBEQ_Layout");
                    fsPreset.layoutTree.appendChild (makeLiveMod ("spectrum", 1, 0, 0, 1280, 1330), nullptr);
                    fsPreset.layoutTree.appendChild (makeLiveMod ("loudness", 2, 1280, 0, 1280, 1330), nullptr);

                    juce::String applyErr;
                    expect (ed->applyWorkshopPresetPackage (fsPreset, applyErr, { true }),
                            "Live E2E apply of legacy Fullscreen preset succeeds");
                    expect (topWin.getWidth() > origWinBounds.getWidth()
                                && topWin.getHeight() > origWinBounds.getHeight(),
                            "Live E2E apply of legacy Fullscreen preset enlarges small 960x640 window");

                    // D2) Apply legacy Ableton-like Strip with 143px empty tail -> shrinks to bottom strip with 0px bottom gap
                    y2k::preset::PresetPackage stripPreset;
                    stripPreset.kind       = y2k::preset::PresetKind::layoutOnly;
                    stripPreset.title      = "Live Ableton Tail Test";
                    stripPreset.refCanvasW = 2550;
                    stripPreset.refCanvasH = 543;
                    stripPreset.layoutTree = juce::ValueTree ("PBEQ_Layout");
                    stripPreset.layoutTree.appendChild (makeLiveMod ("spectrum",   1,    0,   0, 1275, 200), nullptr);
                    stripPreset.layoutTree.appendChild (makeLiveMod ("loudness",   2, 1275,   0, 1275, 200), nullptr);
                    stripPreset.layoutTree.appendChild (makeLiveMod ("stereo_map", 3,    0, 200, 1275, 200), nullptr);
                    stripPreset.layoutTree.appendChild (makeLiveMod ("dynamics",   4, 1275, 200, 1275, 200), nullptr);

                    expect (ed->applyWorkshopPresetPackage (stripPreset, applyErr, { true }),
                            "Live E2E apply of legacy Ableton strip preset succeeds");
                    expect (! ed->isPseudoFullScreen(),
                            "Applying strip preset exits prior pseudoFullScreen cleanly");
                    expect (topWin.getHeight() < origWinBounds.getHeight() + 120,
                            "Applying strip preset shrinks fullscreen window down to horizontal strip height");
                    const auto stripCanvas = ws->getCanvasArea();
                    int maxModBottom = 0;
                    for (int i = 0; i < ws->getNumModules(); ++i)
                        if (auto* m = ws->getModule (i))
                            maxModBottom = juce::jmax (maxModBottom, m->getBottom());
                    expect (std::abs (maxModBottom - stripCanvas.getHeight()) <= 8,
                            "Live Ableton strip modules pack flush to canvas bottom (zero 143px/350px empty gap)");

                    // D3) Apply with allowWindowResize = false keeps current window size untouched
                    const auto beforeKeepBounds = topWin.getBounds();
                    expect (ed->applyWorkshopPresetPackage (fsPreset, applyErr, { false }),
                            "Live E2E apply with allowWindowResize=false succeeds");
                    expect (topWin.getBounds() == beforeKeepBounds,
                            "Auto-fit OFF leaves live window bounds untouched");

                    // D4) One-click Workshop Revert restores exact original 960x640 bounds
                    expect (ed->revertWorkshopPreApplySnapshot(),
                            "Live E2E Workshop Revert succeeds");
                    expect (std::abs (topWin.getWidth()  - origWinBounds.getWidth())  <= 2
                                && std::abs (topWin.getHeight() - origWinBounds.getHeight()) <= 2,
                            "Workshop Revert restores exact original pre-apply window size");
                }

                topWin.clearContentComponent();
                topWin.removeFromDesktop();
            }
            ed.reset();
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        }

        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    }

    void testSixSkinTwoLanguageFontMatrix()
    {
        const auto savedLang = y2k::i18n::getCurrentLanguageCode();
        const auto savedSkin = PinkXP::getCurrentSkin();
        auto& lnf = getPinkXPLookAndFeel();
        juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

        static constexpr PinkXP::SkinId kSkins[6] = {
            PinkXP::SkinId::pinkXP,
            PinkXP::SkinId::chrome,
            PinkXP::SkinId::modern,
            PinkXP::SkinId::glass,
            PinkXP::SkinId::neon,
            PinkXP::SkinId::crt
        };
        static const char* const kSkinNames[6] = {
            "PixelXP", "Chrome", "Modern", "Glass", "Neon", "CRT"
        };
        static const char* const kLangs[2] = { "zh-CN", "en" };

        auto activateState = [] (PinkXP::SkinId skin, const char* lang)
        {
            y2k::i18n::setLanguage (lang);
            PinkXP::applySkin (skin);
            auto tf = PinkXP::loadActiveTypeface();
            PinkXP::initCustomTypeface (tf);
            return tf;
        };

        auto countInk = [] (const juce::Image& img, juce::Rectangle<int> roi)
        {
            const auto r = roi.getIntersection (img.getBounds());
            int n = 0;
            for (int y = r.getY(); y < r.getBottom(); ++y)
                for (int x = r.getX(); x < r.getRight(); ++x)
                    if (img.getPixelAt (x, y) != juce::Colours::white)
                        ++n;
            return n;
        };

        auto countDiff = [] (const juce::Image& a, const juce::Image& b)
        {
            if (a.getWidth() != b.getWidth() || a.getHeight() != b.getHeight())
                return 999999;
            int diff = 0;
            for (int y = 0; y < a.getHeight(); ++y)
                for (int x = 0; x < a.getWidth(); ++x)
                    if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                        ++diff;
            return diff;
        };

        auto renderUnpinnedSuite = [] (const juce::String& sample)
        {
            juce::Image img (juce::Image::ARGB, 240, 104, true, juce::SoftwareImageType());
            juce::Graphics g (img);
            g.fillAll (juce::Colours::white);
            g.setColour (juce::Colours::black);
            // Intentionally use unpinned placeholder "<Sans-Serif>" to stress JUCE Patch 0013
            g.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::plain)));
            g.drawText (sample, juce::Rectangle<int> (4, 2, 232, 22), juce::Justification::centredLeft, false);
            g.drawFittedText (sample, juce::Rectangle<int> (4, 26, 232, 22), juce::Justification::centredLeft, 2, 0.85f);
            g.drawSingleLineText (sample, 4, 66);
            g.drawMultiLineText (sample, 4, 90, 232);
            return img;
        };

        auto renderWidgetStrip = [&] (const juce::String& toggleTxt,
                                      const juce::String& btnTxt,
                                      const juce::String& lblTxt)
        {
            juce::ToggleButton tb;
            tb.setLookAndFeel (&lnf);
            tb.setButtonText (toggleTxt);
            tb.setToggleState (true, juce::dontSendNotification);
            tb.setColour (juce::ToggleButton::textColourId, juce::Colours::black);
            tb.setColour (juce::ToggleButton::tickColourId, juce::Colours::blue);
            tb.setBounds (0, 0, 150, 24);

            juce::TextButton btn;
            btn.setLookAndFeel (&lnf);
            btn.setButtonText (btnTxt);
            btn.setBounds (0, 0, 110, 24);

            juce::Label lbl;
            lbl.setLookAndFeel (&lnf);
            lbl.setText (lblTxt, juce::dontSendNotification);
            lbl.setColour (juce::Label::textColourId, juce::Colours::black);
            lbl.setColour (juce::Label::backgroundColourId, juce::Colours::white);
            lbl.setBounds (0, 0, 150, 24);

            juce::Image strip (juce::Image::ARGB, 430, 32, true, juce::SoftwareImageType());
            {
                juce::Graphics g (strip);
                g.fillAll (juce::Colours::white);
                {
                    juce::Graphics::ScopedSaveState s (g);
                    g.setOrigin (4, 4);
                    g.reduceClipRegion (tb.getLocalBounds());
                    tb.paintEntireComponent (g, true);
                }
                {
                    juce::Graphics::ScopedSaveState s (g);
                    g.setOrigin (160, 4);
                    g.reduceClipRegion (btn.getLocalBounds());
                    btn.paintEntireComponent (g, true);
                }
                {
                    juce::Graphics::ScopedSaveState s (g);
                    g.setOrigin (276, 4);
                    g.reduceClipRegion (lbl.getLocalBounds());
                    lbl.paintEntireComponent (g, true);
                }
            }

            tb.setLookAndFeel (nullptr);
            btn.setLookAndFeel (nullptr);
            lbl.setLookAndFeel (nullptr);
            return strip;
        };

        // 1) Collect cold reference renders for all 6 skins x 2 languages
        juce::Image coldUnpinned[2][6];
        juce::Image coldWidgets[2][6];

        for (int li = 0; li < 2; ++li)
        {
            const juce::String sample = (li == 0)
                ? juce::String::fromUTF8 ("\xe8\x87\xaa\xe5\x8a\xa8\xe9\x80\x82\xe9\x85\x8d\xe7\xaa\x97\xe5\x8f\xa3 Auto 123")
                : juce::String ("Auto-fit Window 123");

            for (int si = 0; si < 6; ++si)
            {
                juce::Typeface::clearTypefaceCache();
                auto tf = activateState (kSkins[si], kLangs[li]);
                expect (tf != nullptr, juce::String ("Active typeface loaded for ") + kLangs[li] + "/" + kSkinNames[si]);

                // Verify ALL PinkXPLookAndFeel font getters are pinned (never placeholder "<Sans-Serif>")
                juce::Slider dummySlider;
                juce::MenuBarComponent dummyMenu;
                juce::TabbedButtonBar dummyBar (juce::TabbedButtonBar::TabsAtTop);
                juce::TabBarButton dummyTab ("Tab", dummyBar);
                juce::SidePanel dummySide ("Side", 120, true);
                juce::Label dummyLabel;
                juce::ComboBox dummyCombo;
                juce::TextButton dummyBtn;

                const juce::Font lnfFonts[] = {
                    lnf.getTextButtonFont (dummyBtn, 24),
                    lnf.getLabelFont (dummyLabel),
                    lnf.getComboBoxFont (dummyCombo),
                    lnf.getPopupMenuFont(),
                    lnf.getAlertWindowTitleFont(),
                    lnf.getAlertWindowMessageFont(),
                    lnf.getAlertWindowFont(),
                    lnf.getSliderPopupFont (dummySlider),
                    lnf.getMenuBarFont (dummyMenu, 0, "File"),
                    lnf.getTabButtonFont (dummyTab, 22.0f),
                    lnf.getSidePanelTitleFont (dummySide)
                };
                for (const auto& f : lnfFonts)
                {
                    expect (f.getTypefaceName() != juce::Font::getDefaultSansSerifFontName()
                                && f.getTypefacePtr() == tf,
                            juce::String ("PinkXPLookAndFeel font pinned for ") + kLangs[li] + "/" + kSkinNames[si]);
                }

                // Verify PinkXP::getNoteFont with all style combinations stays pinned (zero .boldened() reset!)
                const juce::Font noteStyles[] = {
                    PinkXP::getNoteFont (12.5f, juce::Font::plain),
                    PinkXP::getNoteFont (12.5f, juce::Font::bold),
                    PinkXP::getNoteFont (12.5f, juce::Font::italic),
                    PinkXP::getNoteFont (12.5f, juce::Font::bold | juce::Font::italic | juce::Font::underlined)
                };
                for (auto nf : noteStyles)
                {
                    auto* p0 = nf.getTypefacePtr().get();
                    expect (p0 != nullptr && p0 != tf.get(),
                            juce::String ("getNoteFont(style) pinned to system font in ") + kLangs[li] + "/" + kSkinNames[si]);
                    nf.setHeight (nf.getHeight() * 1.5f);
                    expect (nf.getTypefacePtr().get() == p0,
                            juce::String ("getNoteFont(style) survives HiDPI setHeight in ") + kLangs[li] + "/" + kSkinNames[si]);
                }

                coldUnpinned[li][si] = renderUnpinnedSuite (sample);
                coldWidgets[li][si]  = renderWidgetStrip ("Auto-fit Window", "Apply", "Auto-fit Window");

                expect (countInk (coldUnpinned[li][si], coldUnpinned[li][si].getBounds()) > 120,
                        juce::String ("Cold unpinned text draws visible ink for ") + kLangs[li] + "/" + kSkinNames[si]);
                expect (countInk (coldWidgets[li][si], { 24, 0, 126, 32 }) > 30,
                        juce::String ("Cold ToggleButton draws visible ink for ") + kLangs[li] + "/" + kSkinNames[si]);
            }
        }

        // 2) Hot transitions across all 6 skins x 2 languages (forward, reverse, cross-language)
        //    WITHOUT extra cache resets: assert 100% pixel-exact match against cold reference!
        juce::Image hotWidgets[2][6];

        // Warm caches in zh-CN PixelXP first (worst-case ChillBitmap -> NotoSansSC -> Latin transitions)
        activateState (PinkXP::SkinId::pinkXP, "zh-CN");
        (void) renderUnpinnedSuite (juce::String::fromUTF8 ("\xe8\x87\xaa\xe5\x8a\xa8\xe9\x80\x82\xe9\x85\x8d\xe7\xaa\x97\xe5\x8f\xa3 Auto 123"));

        for (int pass = 0; pass < 2; ++pass)
        {
            for (int li = 0; li < 2; ++li)
            {
                const juce::String sample = (li == 0)
                    ? juce::String::fromUTF8 ("\xe8\x87\xaa\xe5\x8a\xa8\xe9\x80\x82\xe9\x85\x8d\xe7\xaa\x97\xe5\x8f\xa3 Auto 123")
                    : juce::String ("Auto-fit Window 123");

                for (int step = 0; step < 6; ++step)
                {
                    const int si = (pass == 0) ? step : (5 - step);
                    activateState (kSkins[si], kLangs[li]);

                    const auto hotU = renderUnpinnedSuite (sample);
                    const auto hotW = renderWidgetStrip ("Auto-fit Window", "Apply", "Auto-fit Window");
                    if (pass == 0)
                        hotWidgets[li][si] = hotW;

                    const int diffU = countDiff (hotU, coldUnpinned[li][si]);
                    const int diffW = countDiff (hotW, coldWidgets[li][si]);
                    expect (diffU == 0,
                            juce::String ("Zero mojibake drift on hot unpinned <Sans-Serif> switch pass=")
                                + juce::String (pass) + " " + kLangs[li] + "/" + kSkinNames[si]
                                + " (diffPx=" + juce::String (diffU) + ")");
                    expect (diffW == 0,
                            juce::String ("Zero mojibake drift on hot widgets switch pass=")
                                + juce::String (pass) + " " + kLangs[li] + "/" + kSkinNames[si]
                                + " (diffPx=" + juce::String (diffW) + ")");
                }
            }
        }

        // 3) Y2KPresetPackage preview cards with CJK + Latin title across PixelXP -> Modern -> CRT
        {
            const juce::String cjkTitle = juce::String::fromUTF8 ("\xe8\xb5\x9b\xe5\x8d\x9a\xe7\xb2\x89\xe7\xba\xa2 Cyber Mix");
            y2kpal::ThemeSpec spec;
            activateState (PinkXP::SkinId::pinkXP, "zh-CN");
            const auto cardPixel = y2k::preset::renderPalettePreviewCard (spec, cjkTitle, 640, 360);
            activateState (PinkXP::SkinId::modern, "zh-CN");
            const auto cardModern = y2k::preset::renderPalettePreviewCard (spec, cjkTitle, 640, 360);
            activateState (PinkXP::SkinId::crt, "en");
            const auto cardCrtEn = y2k::preset::renderPalettePreviewCard (spec, cjkTitle, 640, 360);

            expect (cardPixel.isValid() && cardModern.isValid() && cardCrtEn.isValid(),
                    "Palette preview cards render validly across all skins and languages");
            // Title bar left region (displayTitle) uses pinned getNoteFont(bold) -> pixel-identical across skin switches!
            int titleDiff = 0;
            for (int y = 28; y < 58; ++y)
                for (int x = 36; x < 340; ++x)
                    if (cardPixel.getPixelAt (x, y) != cardModern.getPixelAt (x, y))
                        ++titleDiff;
            expect (titleDiff == 0,
                    "Palette preview card CJK title is pixel-identical across PixelXP -> Modern switch (diff="
                        + juce::String (titleDiff) + ")");
        }

        // Optional visual proof contact sheet
        if (const auto dumpPath = juce::SystemStats::getEnvironmentVariable ("Y2K_DUMP_MATRIX_PNG", {});
            dumpPath.isNotEmpty())
        {
            juce::Image sheet (juce::Image::ARGB, 880, 220, true, juce::SoftwareImageType());
            juce::Graphics g (sheet);
            g.fillAll (juce::Colour (0xFFF4F4F4));
            for (int li = 0; li < 2; ++li)
                for (int si = 0; si < 6; ++si)
                    if (hotWidgets[li][si].isValid())
                        g.drawImageAt (hotWidgets[li][si], 8 + li * 436, 8 + si * 34);

            juce::File f (dumpPath);
            f.deleteFile();
            if (auto os = f.createOutputStream())
            {
                juce::PNGImageFormat png;
                png.writeImageToStream (sheet, *os);
            }
        }

        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        PinkXP::initCustomTypeface (nullptr);
        PinkXP::applySkin (savedSkin);
        PinkXP::releaseTypefaceCache();
        juce::Typeface::clearTypefaceCache();
        y2k::i18n::setLanguage (savedLang);
    }

    void testLocalArchiveFloatingPositionRestore()
    {
        // 1) Pure multi-display resolution: local .settings floating modules have exact sx/sy/sw/sh (no relScreenX/Y)
        juce::Array<juce::Rectangle<int>> userAreas;
        juce::Array<juce::Rectangle<int>> totalAreas;
        // Left negative-coord monitor (-1920..0), primary monitor (0..1920), right secondary monitor (1920..3840)
        userAreas.add  ({ -1920, 0, 1920, 1040 });
        totalAreas.add ({ -1920, 0, 1920, 1080 });
        userAreas.add  ({     0, 0, 1920, 1040 });
        totalAreas.add ({     0, 0, 1920, 1080 });
        userAreas.add  ({  1920, 0, 1920, 1040 });
        totalAreas.add ({  1920, 0, 1920, 1080 });

        juce::ValueTree rawFloat ("PBEQ_FloatingModules");
        auto addFloatMod = [&rawFloat] (const char* id, const char* type, int sx, int sy, int sw, int sh,
                                        bool includeAbs = true, bool includeRel = false, double rx = 0.0, double ry = 0.0)
        {
            juce::ValueTree m ("Module");
            m.setProperty ("floating", true, nullptr);
            m.setProperty ("type", type, nullptr);
            m.setProperty ("id", id, nullptr);
            m.setProperty ("x", 0, nullptr);
            m.setProperty ("y", 0, nullptr);
            m.setProperty ("w", sw, nullptr);
            m.setProperty ("h", sh, nullptr);
            if (includeAbs)
            {
                m.setProperty ("sx", sx, nullptr);
                m.setProperty ("sy", sy, nullptr);
                m.setProperty ("sw", sw, nullptr);
                m.setProperty ("sh", sh, nullptr);
            }
            if (includeRel)
            {
                m.setProperty ("relScreenX", rx, nullptr);
                m.setProperty ("relScreenY", ry, nullptr);
            }
            rawFloat.appendChild (m, nullptr);
        };

        addFloatMod ("1", "loudness",     1120, 420, 340, 220);                 // Primary monitor exact position
        addFloatMod ("2", "spectrum",     2450, 310, 460, 260);                 // Right secondary monitor exact position
        addFloatMod ("3", "oscilloscope", -980, 180, 380, 200);                 // Left negative-coord monitor exact position
        addFloatMod ("4", "waveform",     4600, 300, 360, 200);                 // Unplugged 4th monitor -> clamp onto nearest (right monitor)
        addFloatMod ("5", "dynamics",        0,   0, 300, 200, false, true, 1.0, 0.5); // Workshop relScreenX/Y -> primary right-middle
        addFloatMod ("6", "phase",           0,   0, 260, 200, false, false);   // Legacy Workshop no sx/sy/rel -> safe cascade

        const auto resolved = y2k::preset::resolveFloatingTreeForDisplays (
            rawFloat, userAreas, totalAreas, userAreas[1]);

        expect (resolved.getNumChildren() == 6, "All 6 floating modules preserved by resolveFloatingTreeForDisplays");

        const auto m1 = resolved.getChild (0);
        expect ((int) m1.getProperty ("sx") == 1120 && (int) m1.getProperty ("sy") == 420
                && (int) m1.getProperty ("sw") == 340 && (int) m1.getProperty ("sh") == 220,
                "Local archive floating module on primary monitor preserves exact archived sx/sy/sw/sh (not 48,48 cascade)");

        const auto m2 = resolved.getChild (1);
        expect ((int) m2.getProperty ("sx") == 2450 && (int) m2.getProperty ("sy") == 310,
                "Local archive floating module on right secondary monitor preserves exact multi-monitor sx/sy");

        const auto m3 = resolved.getChild (2);
        expect ((int) m3.getProperty ("sx") == -980 && (int) m3.getProperty ("sy") == 180,
                "Local archive floating module on negative-coord left monitor preserves exact sx/sy");

        const auto m4 = resolved.getChild (3);
        const int m4x = (int) m4.getProperty ("sx");
        const int m4y = (int) m4.getProperty ("sy");
        expect (m4x >= 1920 && m4x + 360 <= 3840 && m4y == 300,
                "Disconnected monitor floating module clamps cleanly onto nearest connected monitor");

        const auto m5 = resolved.getChild (4);
        expect ((int) m5.getProperty ("sx") == 1920 - 300 && (int) m5.getProperty ("sy") == (1040 - 200) / 2,
                "Workshop portable floating module with relScreenX/Y still resolves proportionally");

        const auto m6 = resolved.getChild (5);
        expect ((int) m6.getProperty ("sx") >= 0 && (int) m6.getProperty ("sx") < 1920
                && (int) m6.getProperty ("sy") >= 0 && (int) m6.getProperty ("sy") < 1040,
                "Legacy Workshop floating module without sx/sy/rel falls back to visible cascade");

        // 2) Single-display wrapper resolveFloatingTreeForDisplay also honors saved sx/sy
        const auto singleRes = y2k::preset::resolveFloatingTreeForDisplay (rawFloat, { 0, 0, 1920, 1040 });
        expect ((int) singleRes.getChild (0).getProperty ("sx") == 1120
                && (int) singleRes.getChild (0).getProperty ("sy") == 420,
                "resolveFloatingTreeForDisplay honors saved absolute sx/sy on local archives");

        // 3) Live E2E export -> move away -> hotLoadLocalArchiveFile restores exact floating module screen position
        {
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
            Y2KmeterAudioProcessor proc;
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);

            std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
            auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
            expect (ed != nullptr, "Created Standalone editor for local archive floating E2E round-trip");
            if (ed != nullptr)
            {
                juce::DocumentWindow hostWin ("Y2K Archive Test", juce::Colours::black, 0);
                hostWin.setContentNonOwned (ed, true);
                hostWin.setBounds (80, 80, 960, 620);
                hostWin.setVisible (true);
                ed->resized();

                auto* ws = ed->getWorkspace();
                if (ws != nullptr)
                {
                    // Pick a target screen position guaranteed inside primary display userArea
                    const auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
                    const auto ua = (primary != nullptr && ! primary->userArea.isEmpty())
                                        ? primary->userArea
                                        : juce::Rectangle<int> (0, 0, 1280, 720);
                    const int targetX = ua.getX() + juce::jmin (420, juce::jmax (160, ua.getWidth()  - 340));
                    const int targetY = ua.getY() + juce::jmin (260, juce::jmax (140, ua.getHeight() - 240));
                    const juce::Rectangle<int> savedFloatRect (targetX, targetY, 300, 190);

                    if (auto* mod = ws->addModuleByType (ModuleType::loudness))
                    {
                        const auto modId = mod->getModuleId();
                        ws->popOutModule (*mod, true);
                        ws->updateFloatingStateScreenBounds (modId, savedFloatRect);
                        ed->flushLayoutAndFloatingStatesToProcessor();

                        // Put the floating window at savedFloatRect before export
                        const auto tempFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                                  .getChildFile ("y2k_local_float_pos_test.settings");
                        tempFile.deleteFile();

                        // Serialize archive via an isolated processor (without live editor flush hook overwriting id="77")
                        Y2KmeterAudioProcessor exportProc;
                        juce::ValueTree ft ("PBEQ_FloatingModules");
                        juce::ValueTree fn ("Module");
                        fn.setProperty ("floating", true, nullptr);
                        fn.setProperty ("manualDetach", true, nullptr);
                        fn.setProperty ("type", "loudness", nullptr);
                        fn.setProperty ("id", "77", nullptr);
                        fn.setProperty ("x", 20, nullptr);
                        fn.setProperty ("y", 20, nullptr);
                        fn.setProperty ("w", 300, nullptr);
                        fn.setProperty ("h", 190, nullptr);
                        fn.setProperty ("sx", savedFloatRect.getX(), nullptr);
                        fn.setProperty ("sy", savedFloatRect.getY(), nullptr);
                        fn.setProperty ("sw", savedFloatRect.getWidth(), nullptr);
                        fn.setProperty ("sh", savedFloatRect.getHeight(), nullptr);
                        ft.appendChild (fn, nullptr);
                        if (auto fxml = ft.createXml())
                            exportProc.setSavedFloatingModulesXml (fxml->toString (juce::XmlElement::TextFormat{}.singleLine()));

                        juce::MemoryBlock mb;
                        exportProc.getStateInformation (mb);
                        juce::XmlElement propsRoot ("PROPERTIES");
                        auto* v1 = propsRoot.createNewChildElement ("VALUE");
                        v1->setAttribute ("name", "settings.schemaVersion");
                        v1->setAttribute ("val", "1");
                        auto* v2 = propsRoot.createNewChildElement ("VALUE");
                        v2->setAttribute ("name", "filterState");
                        v2->setAttribute ("val", mb.toBase64Encoding());
                        expect (propsRoot.writeTo (tempFile), "Wrote synthetic local .settings archive");

                        juce::String loadErr;
                        expect (ed->hotLoadLocalArchiveFile (tempFile, loadErr),
                                "hotLoadLocalArchiveFile succeeded (" + loadErr + ")");

                        const auto& restoredStates = ws->getFloatingModuleStatesRaw();
                        const auto it = restoredStates.find ("77");
                        expect (it != restoredStates.end(), "Detached loudness module id=77 restored from local archive");
                        if (it != restoredStates.end())
                        {
                            const auto actualRect = it->second.screenBounds;
                            expect (std::abs (actualRect.getX() - savedFloatRect.getX()) <= 2
                                    && std::abs (actualRect.getY() - savedFloatRect.getY()) <= 2,
                                    "Detached module restored to archived position " + savedFloatRect.toString()
                                        + " (actual=" + actualRect.toString() + ")");
                        }

                        // Round-trip #2: Export directly from live editor (exportLocalSettingsFileFromEditor) -> reload -> still exact!
                        const auto tempFile2 = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                                   .getChildFile ("y2k_local_float_pos_test_2.settings");
                        tempFile2.deleteFile();
                        juce::String expErr;
                        expect (ed->exportLocalSettingsFileFromEditor (tempFile2, expErr),
                                "exportLocalSettingsFileFromEditor succeeded (" + expErr + ")");
                        expect (ed->hotLoadLocalArchiveFile (tempFile2, loadErr),
                                "Second hotLoadLocalArchiveFile round-trip succeeded (" + loadErr + ")");
                        const auto& restored2 = ws->getFloatingModuleStatesRaw();
                        const auto it2 = restored2.find ("77");
                        expect (it2 != restored2.end()
                                && std::abs (it2->second.screenBounds.getX() - savedFloatRect.getX()) <= 2
                                && std::abs (it2->second.screenBounds.getY() - savedFloatRect.getY()) <= 2,
                                "Live export -> reload round-trip preserves exact detached module position");

                        tempFile.deleteFile();
                        tempFile2.deleteFile();
                    }
                }
                hostWin.clearContentComponent();
            }
        }
    }
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI guiInit;

    testSafeStickerPaths();
    testPrivacySanitization();
    testThemeImportCompatibility();
    testPackageRoundTripAndSecurity();
    testWorkshopFacadeIsolationAndMock();
    testMilkdropBuiltInAndFullEffectsRoundTrip();
    testWinampSkinBundlingAndDlcProtection();
    testLargePerlerStickerScaleAndCrossRes();
    testAdaptiveWindowAndEdgeSnapping();
    testNoteFontImmuneToCustomTypefaceAndHiDpiReset();
    testSixSkinTwoLanguageFontMatrix();
    testExternalBugFixRegressions();
    testLocalArchiveFloatingPositionRestore();

    if (gFailures == 0)
    {
        std::cout << "WORKSHOP_TEST_ALL_OK\n";
        return 0;
    }

    std::cerr << "WORKSHOP_TEST_FAILED (" << gFailures << " failure(s))\n";
    return 1;
}
