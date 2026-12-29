// ============================================================================
// tests/shortcode_workshop_test.cpp
//   Automated CTest regression suite for:
//     - One-Click Desk Short Codes (Y2K-SET://1-... & Y2K-WKS://S|W...)
//     - Noisy CJK/Latin comment extraction, CRC16 tamper detection, zip-bomb cap
//     - Portable .y2kpkg.zip pack & safe allowlist unpack round-trip + traversal guard
//     - Dual-source Workshop facade isolation (Steam vs Community Web)
//     - Live Editor clipboard detection banner, deduplication, apply & 1-click Undo
//     - Optional offscreen SoftwareImageType visual audit PNG captures
//       (set Y2KM_DUMP_SHORTCODE_SHOTS=<dir>, zero OS windows / zero focus hijack)
// ============================================================================
#include <JuceHeader.h>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/preset/Y2KWorkshopWeb.h"
#include "source/steam/Y2KWorkshop.h"
#include "source/i18n/Localisation.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PresetAccordionPopup.h"
#include "source/ui/UiPrefs.h"
#include "source/ui/ShareCardDialog.h"
#include "source/ui/WinWicImageLoader.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/StereoSpeakersModule.h"
#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/standalone/ClickThroughNoticeDialog.h"
#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cstdlib>
#include <iostream>

namespace
{
    int gFailures = 0;

    void expect (bool cond, const juce::String& msg)
    {
        if (! cond)
        {
            std::cerr << "[FAIL] " << msg.toRawUTF8() << "\n";
            ++gFailures;
        }
    }

    juce::File getShotDir()
    {
        if (const char* env = std::getenv ("Y2KM_DUMP_SHORTCODE_SHOTS"))
        {
            juce::File d (juce::String::fromUTF8 (env));
            if (d != juce::File {})
            {
                d.createDirectory();
                return d;
            }
        }
        return {};
    }

    void saveShot (const juce::File& dir, const juce::String& name, const juce::Image& img)
    {
        if (dir == juce::File {} || ! img.isValid())
            return;
        auto out = dir.getChildFile (name);
        out.deleteFile();
        juce::PNGImageFormat png;
        if (auto os = out.createOutputStream())
            png.writeImageToStream (img, *os);
    }

    juce::Image renderComponentOffscreen (juce::Component& comp, int w, int h)
    {
        comp.setBounds (0, 0, w, h);
        comp.resized();
        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        comp.paintEntireComponent (g, false);
        return img;
    }

    y2k::preset::PresetPackage makeRichSamplePackage()
    {
        y2k::preset::PresetPackage pkg;
        pkg.kind          = y2k::preset::PresetKind::fullSetup;
        pkg.title         = juce::String::fromUTF8 ("Sakura Cyber Desk");
        pkg.appVersion    = "3.8.0";
        pkg.refCanvasW    = 1280;
        pkg.refCanvasH    = 720;
        pkg.refWorkW      = 1920;
        pkg.refWorkH      = 1040;
        pkg.windowMode    = y2k::preset::WindowMode::windowed;
        pkg.windowAnchor  = y2k::preset::WindowAnchor::center;
        pkg.chromeHidden  = false;

        juce::ValueTree layout ("PBEQ_Layout");
        layout.setProperty ("gridVisible", true, nullptr);

        auto addMod = [&] (const char* type, int id, int x, int y, int w, int h)
        {
            juce::ValueTree m ("Module");
            m.setProperty ("type", type, nullptr);
            m.setProperty ("id",   juce::String (id), nullptr);
            m.setProperty ("x", x, nullptr);
            m.setProperty ("y", y, nullptr);
            m.setProperty ("w", w, nullptr);
            m.setProperty ("h", h, nullptr);
            layout.appendChild (m, nullptr);
        };
        addMod ("spectrum",  1, 0,   0,   640, 360);
        addMod ("loudness",  2, 640, 0,   640, 360);
        addMod ("vu_meter",  3, 0,   360, 640, 360);
        addMod ("waveform",  4, 640, 360, 640, 360);
        pkg.layoutTree = layout;

        juce::ValueTree fl ("PBEQ_FloatingModules");
        {
            juce::ValueTree m ("Module");
            m.setProperty ("type", "winamp_player", nullptr);
            m.setProperty ("sw", 275, nullptr);
            m.setProperty ("sh", 232, nullptr);
            m.setProperty ("relScreenX", 0.85, nullptr);
            m.setProperty ("relScreenY", 0.12, nullptr);
            fl.appendChild (m, nullptr);
        }
        pkg.floatingTree = fl;

        y2kpal::ThemeSpec spec;
        spec.hue        = 328.5f;
        spec.brightness = y2kpal::Brightness::Dark;
        spec.vibe       = 1.35f;
        spec.neon       = 0.72f;
        spec.pattern    = y2kpal::Pattern::Hearts;

        pkg.theme.present            = true;
        pkg.theme.isCustom           = true;
        pkg.theme.themeId            = 0;
        pkg.theme.themeName          = "Sakura Neon";
        pkg.theme.shareCode          = juce::String (spec.shareCode());
        pkg.theme.skinId             = (int) PinkXP::SkinId::modern;
        pkg.theme.includeSkin        = true;
        pkg.theme.transparentOpacity = 0.85f;
        pkg.theme.backdropHint       = "transparent";
        pkg.theme.backdropVisMask    = y2k::preset::packBackdropVisibilityMask (true, false, false, true, false, true);

        pkg.milkdrop.presetFileName = "0010_demo.milk";
        pkg.milkdrop.hasVisual      = true;
        pkg.milkdrop.visual.tint_r  = 1.4f;
        pkg.milkdrop.visual.brightness = 1.25f;
        return pkg;
    }

    void testDeviceModuleSharing()
    {
        using namespace y2k::preset;
        auto pkg = makeRichSamplePackage();
        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (48000.0, 512);
        hub->setExternalFrameClock (true);
        LiquidChromeModule liquid (*hub);
        StereoSpeakersModule speakers (*hub);
        DynamicsModule bands (*hub);
        liquid.setParamValue ("lcShape", 5);
        liquid.setParamValue ("lcMaterial", 4);
        liquid.setParamValue ("lcInclination", -17);
        liquid.setParamValue ("lcScale", .87);
        liquid.setParamValue ("lcPull", 1.75);
        liquid.setParamValue ("colorMap", 3);
        speakers.setParamValue ("speakerModel", 6);
        speakers.setParamValue ("speakerDriver", 8);
        speakers.setParamValue ("speakerGain", 1.25);
        speakers.setParamValue ("speakerMeters", 0);
        speakers.setParamValue ("colorMap", 4);
        bands.setParamValue ("style", 2);
        bands.setParamValue ("bandLowFloor", -76);
        bands.setParamValue ("bandMidFloor", -65);
        bands.setParamValue ("bandHighFloor", -57);
        bands.setParamValue ("bandGrid", 0);
        bands.setParamValue ("bandHighHz", 4200);
        std::array<ModulePanel*, 3> panels { &liquid, &speakers, &bands };
        for (int i = 0; i < (int) panels.size(); ++i)
        {
            auto m = pkg.layoutTree.getChild (i);
            m.setProperty ("type", moduleTypeToString (panels[i]->getModuleType()), nullptr);
            m.appendChild (panels[i]->savePersistentState(), nullptr);
        }
        std::vector<BundledSticker> ignored;
        pkg.layoutTree = sanitizeLayoutTreeForShare (pkg.layoutTree, false, ignored);
        expect (pkg.layoutTree.getNumChildren() == 4, "Workshop keeps both live panels and three-band dynamics");
        const auto encoded = encodeDeskShortCode (pkg);
        const auto decoded = decodeDeskShortCode (encoded.code);
        expect (encoded.ok && decoded.isValid(), "Device layout fits the v1 short code");
        auto load = [&] (ModulePanel& target)
        {
            const auto type = moduleTypeToString (target.getModuleType());
            const auto panel = decoded.package.layoutTree.getChildWithProperty ("type", type);
            target.restorePersistentState (panel.getChildWithName ("state"));
        };
        LiquidChromeModule liquidCopy (*hub);
        StereoSpeakersModule speakerCopy (*hub);
        DynamicsModule bandCopy (*hub);
        load (liquidCopy);
        load (speakerCopy);
        load (bandCopy);
        for (auto id : { "lcShape", "lcMaterial", "lcInclination", "lcScale", "lcPull", "colorMap" })
            expect (std::abs (liquidCopy.getParamValue (id) - liquid.getParamValue (id)) < .001,
                    juce::String ("Imported liquid control ") + id);
        for (auto id : { "speakerModel", "speakerDriver", "speakerGain", "speakerMeters", "colorMap" })
            expect (std::abs (speakerCopy.getParamValue (id) - speakers.getParamValue (id)) < .001,
                    juce::String ("Imported speaker control ") + id);
        for (auto id : { "style", "bandLowFloor", "bandMidFloor", "bandHighFloor", "bandGrid", "bandHighHz" })
            expect (bandCopy.getParamValue (id) == bands.getParamValue (id),
                    juce::String ("Imported band control ") + id);
    }

    void testPlotOrientationSharing()
    {
        using namespace y2k::preset;
        auto pkg = makeRichSamplePackage();
        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (48000.0, 512);
        hub->setExternalFrameClock (true);
        SpectrumModule spectrum (*hub);
        StereoMapModule stereo (*hub);
        WaveformModule wave (*hub);
        SpectrogramModule waterfall (*hub);
        Spectrogram3DModule scene (*hub);
        std::array<ModulePanel*, 5> panels { &spectrum, &stereo, &wave, &waterfall, &scene };
        const auto base = pkg.layoutTree.getChild (0).createCopy();
        const auto floating = pkg.floatingTree.getChild (0).createCopy();
        pkg.layoutTree.removeAllChildren (nullptr);
        pkg.floatingTree.removeAllChildren (nullptr);
        for (auto* p : panels)
        {
            const auto type = moduleTypeToString (p->getModuleType());
            if (p == &wave) p->setParamValue ("dual", 1);
            p->setParamValue (p == &wave ? "swapChannels" : "freqOrder", 1);
            for (bool detached : { false, true })
            {
                auto m = (detached ? floating : base).createCopy();
                if (p != &scene) p->setParamValue ("direction", detached ? 2 : 3);
                m.setProperty ("type", type, nullptr);
                m.appendChild (p->savePersistentState(), nullptr);
                (detached ? pkg.floatingTree : pkg.layoutTree).appendChild (m, nullptr);
            }
        }
        const auto encoded = encodeDeskShortCode (pkg);
        const auto copy = decodeDeskShortCode (encoded.code);
        expect (encoded.ok && copy.isValid(), "Offline code carries all plot controls within the v1 state budget");
        for (auto* p : panels)
        for (bool detached : { false, true })
        {
            const auto type = moduleTypeToString (p->getModuleType());
            const auto tree = detached ? copy.package.floatingTree : copy.package.layoutTree;
            p->restorePersistentState (tree.getChildWithProperty ("type", type).getChildWithName ("state"));
            expect ((p == &scene || p->getParamValue ("direction") == (detached ? 2 : 3))
                    && (p != &wave || p->getParamValue ("dual") == 1)
                    && p->getParamValue (p == &wave ? "swapChannels" : "freqOrder") == 1,
                    juce::String (detached ? "Floating " : "Docked ") + type + " preserves orientation");
        }
    }

    void testVuShortCode()
    {
        using namespace y2k::preset;
        auto pkg = makeRichSamplePackage();
        pkg.theme.skinId = (int) PinkXP::SkinId::midnightVCD;
        pkg.theme.backdropHint = "normal";
        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (48000.0, 512);
        hub->setExternalFrameClock (true);
        VuMeterModule meter (*hub);
        meter.setParamValue ("meterType", 1);
        meter.setParamValue ("barDialStyle", 1);
        meter.setParamValue ("barFinish", 2);
        meter.setParamValue ("barDensity", 2);
        meter.setParamValue ("channels", 1);
        meter.setParamValue ("showReadout", 0);
        meter.setParamValue ("scaleRange", 2);
        const auto left = juce::String::fromUTF8 ("左声道 最高电平");
        const auto right = juce::String::fromUTF8 ("右声道 123456789012");
        meter.setParamText ("vcdLineL", left);
        meter.setParamText ("vcdLineR", right);
        auto state = meter.saveModuleSpecificState();
        state.setProperty ("toyEmojiBurst", true, nullptr);
        auto vu = pkg.layoutTree.getChildWithProperty ("type", "vu_meter");
        vu.appendChild (state, nullptr);
        const auto encoded = encodeDeskShortCode (pkg);
        const auto decoded = decodeDeskShortCode (encoded.code);
        const auto restored = decoded.package.layoutTree.getChildWithProperty ("type", "vu_meter")
                                                   .getChildWithName ("state");
        expect (encoded.ok && decoded.isValid() && restored.isValid() && decoded.package.theme.skinId == 10
                && restored.hasProperty ("toyEmojiBurst") && restored.hasProperty ("ballistics"),
                "VU labels fit the v1 property limit without displacing the legacy state");
        VuMeterModule imported (*hub);
        imported.restoreModuleSpecificState (restored);
        expect (imported.getMeterType() == VuMeterModule::MeterType::bar
                && imported.getBarDialStyle() == VuMeterModule::BarDialStyle::ledBlocks
                && imported.getBarFinish() == VuMeterModule::BarFinish::glow
                && imported.getBarDensity() == VuMeterModule::BarDensity::fine
                && imported.getChannelMode() == VuMeterModule::ChannelMode::stereo
                && ! imported.isReadoutEnabled() && imported.getScaleRange() == VuMeterModule::ScaleRange::r48
                && imported.getParamText ("vcdLineL") == left && imported.getParamText ("vcdLineR") == right,
                "Imported VCD meter preserves both localized captions and bar controls");

        // Compare the actual wire strings, so a decode-only filter cannot
        // conceal a path or private metadata sent in a shared short code.
        state.removeProperty ("vcdLineR", nullptr);
        const auto withoutPrivateData = encodeDeskShortCode (pkg);
        state.setProperty ("vcdLineR", "C:/Users/demo", nullptr);
        state.setProperty ("liveArtist", "Private artist", nullptr);
        auto spectrumState = juce::ValueTree ("state");
        spectrumState.setProperty ("vcdLineL", "Not a VU label", nullptr);
        pkg.layoutTree.getChildWithProperty ("type", "spectrum").appendChild (spectrumState, nullptr);
        expect (withoutPrivateData.ok && encodeDeskShortCode (pkg).code == withoutPrivateData.code,
                "Only meter captions are shared, without local paths or metadata on other modules");
    }

    void testFloatingThemeStyles()
    {
        using namespace y2k::preset;
        auto pkg = makeRichSamplePackage();
        pkg.theme.skinId = (int) PinkXP::SkinId::chrome;
        pkg.theme.skinVariant = 1;
        pkg.theme.followThemeIcon = 0;
        auto floats = pkg.floatingTree;
        // A retired pet should not shift the remaining sixteen wire slots.
        juce::ValueTree pet ("Module");
        pet.setProperty ("type", "virtuPet", nullptr);
        floats.addChild (pet, 0, nullptr);
        for (int i = 1; i < 16; ++i)
        {
            juce::ValueTree m ("Module");
            m.setProperty ("type", i == 2 || i == 15 ? "vu_meter" : "spectrum", nullptr);
            m.setProperty ("sw", 400 + i, nullptr);
            floats.appendChild (m, nullptr);
        }
        const auto legacy = encodeDeskShortCode (pkg);
        const auto readLegacy = decodeDeskShortCode (legacy.code);
        auto first = floats.getChild (1).getOrCreateChildWithName ("state", nullptr);
        auto ledOnly = floats.getChild (3).getOrCreateChildWithName ("state", nullptr);
        auto last = floats.getChild (16).getOrCreateChildWithName ("state", nullptr);
        first.setProperty ("themeExclusive", false, nullptr);
        last.setProperty ("exclusiveVuBlocks", false, nullptr);
        expect (legacy.ok && readLegacy.isValid() && legacy.code == encodeDeskShortCode (pkg).code
                    && ! readLegacy.package.floatingTree.getChild (15).getChildWithName ("state").isValid(),
                "Default floating styles omit the extension and keep v1 geometry-only records");

        first.setProperty ("themeExclusive", true, nullptr);
        ledOnly.setProperty ("exclusiveVuBlocks", true, nullptr);
        last.setProperty ("themeExclusive", true, nullptr);
        last.setProperty ("exclusiveVuBlocks", true, nullptr);
        const auto encoded = encodeDeskShortCode (pkg);
        first.setProperty ("exclusiveVuBlocks", true, nullptr); // Invalid on Winamp.
        first.setProperty ("skinPath", "C:/Users/demo/skin.wsz", nullptr);
        first.setProperty ("liveTitle", "Private title", nullptr);
        last.setProperty ("vcdLineL", "Private label", nullptr);
        last.setProperty ("liveArtist", "Private artist", nullptr);
        expect (encoded.ok && encoded.code != legacy.code && encoded.code == encodeDeskShortCode (pkg).code,
                "Floating styles share only two flags and restrict the LED flag to VU panels");

        for (auto kind : { PresetKind::fullSetup, PresetKind::layoutOnly })
        {
            pkg.kind = kind;
            const auto decoded = decodeDeskShortCode (encodeDeskShortCode (pkg).code);
            const auto& copy = decoded.package;
            const auto fl = copy.floatingTree;
            const auto player = fl.getChild (0).getChildWithName ("state");
            const auto led = fl.getChild (2).getChildWithName ("state");
            const auto vu = fl.getChild (15).getChildWithName ("state");
            expect (decoded.isValid() && fl.getNumChildren() == 16 && (int) fl.getChild (15).getProperty ("sw") == 415
                        && player.getNumProperties() == 1 && (bool) player.getProperty ("themeExclusive")
                        && ! fl.getChild (1).getChildWithName ("state").isValid()
                        && led.getNumProperties() == 1 && (bool) led.getProperty ("exclusiveVuBlocks")
                        && vu.getNumProperties() == 2 && (bool) vu.getProperty ("themeExclusive")
                        && (bool) vu.getProperty ("exclusiveVuBlocks"),
                    "Floating slot zero, a saved LED preference and slot fifteen round-trip independently");
            expect (copy.milkdrop.presetFileName == pkg.milkdrop.presetFileName
                        && (kind == PresetKind::layoutOnly ? ! copy.theme.present
                            : copy.theme.skinVariant == 1 && copy.theme.followThemeIcon == 0),
                    "Floating styles coexist with MilkDrop and optional skin and icon tags");
        }

        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (48000.0, 512);
        hub->setExternalFrameClock (true);
        VuMeterModule meter (*hub);
        const auto decoded = decodeDeskShortCode (encoded.code);
        meter.restorePersistentState (decoded.package.floatingTree.getChild (15).getChildWithName ("state"));
        expect (meter.isThemeExclusive() && meter.getParamValue ("exclusiveVuBlocks") == 1.0,
                "A floating VU can restore theme-exclusive LED blocks through the public panel API");
        pkg.layoutTree.getChildWithProperty ("type", "vu_meter").appendChild (meter.savePersistentState(), nullptr);
        const auto docked = decodeDeskShortCode (encodeDeskShortCode (pkg).code);
        VuMeterModule restored (*hub);
        restored.restorePersistentState (docked.package.layoutTree.getChildWithProperty ("type", "vu_meter")
                                                               .getChildWithName ("state"));
        expect (docked.isValid() && restored.isThemeExclusive() && restored.getParamValue ("exclusiveVuBlocks") == 1.0,
                "Docking a floating VU preserves both flags within the twelve-property budget");
    }

    void testShortCodeCodecAndExtraction()
    {
        auto pkg = makeRichSamplePackage();
        const auto enc = y2k::preset::encodeDeskShortCode (pkg);
        expect (enc.ok, "encodeDeskShortCode succeeds");
        expect (enc.code.startsWith ("Y2K-SET://1-"), "code starts with Y2K-SET://1-");
        expect (enc.code.length() < 360, "rich setup short code stays compact (<360 chars), got " + juce::String (enc.code.length()));
        expect (! enc.omittedStickers && ! enc.omittedWinampSkins, "no heavy assets omitted on pure layout+theme");

        // Built-in theme setup should be ultra compact (< 180 chars)
        auto builtInPkg = pkg;
        builtInPkg.theme.isCustom = false;
        builtInPkg.theme.themeId = 2;
        builtInPkg.floatingTree = {};
        builtInPkg.milkdrop = {};
        const auto encShort = y2k::preset::encodeDeskShortCode (builtInPkg);
        expect (encShort.ok && encShort.code.length() < 180,
                "built-in theme short code is ultra-compact (<180 chars), got " + juce::String (encShort.code.length()));

        // Exact roundtrip
        const auto dec = y2k::preset::decodeDeskShortCode (enc.code);
        expect (dec.isValid() && dec.kind == y2k::preset::DecodedShortCodeKind::offlineSetup, "decode offline code");
        expect (dec.package.title == pkg.title, "title roundtripped");
        expect (dec.package.refCanvasW == 1280 && dec.package.refCanvasH == 720, "canvas dimensions roundtripped");
        expect (dec.package.layoutTree.getNumChildren() == 4, "4 docked modules roundtripped");
        expect (dec.package.floatingTree.getNumChildren() == 1, "1 floating module roundtripped");
        expect (dec.package.theme.isCustom && dec.package.theme.skinId == (int) PinkXP::SkinId::modern, "custom theme & skin roundtripped");
        expect (dec.package.theme.backdropHint == "transparent", "backdropHint roundtripped");
        expect (dec.package.theme.backdropVisMask == pkg.theme.backdropVisMask, "6-bit overlay visibility mask roundtripped");
        expect (dec.package.milkdrop.presetFileName == "0010_demo.milk", "built-in MilkDrop preset roundtripped");
        expect (dec.package.theme.skinVariant == -1 && dec.package.theme.followThemeIcon == -1,
                "a legacy Modern setup has neither a substyle nor an icon preference");

        // Fixed v1 palette codes, independent of the current encoder. All have
        // theme 7, an 800x600 reference canvas and no optional theme fields.
        const auto legacy = y2k::preset::decodeDeskShortCode ("Y2K-SET://1-DFCKAAAAIANYAgIHAA");
        expect (legacy.isValid() && legacy.package.theme.skinId == (int) PinkXP::SkinId::pinkXP
                    && legacy.package.theme.skinVariant == 0 && legacy.package.theme.followThemeIcon == -1,
                "original pixel short code selects Classic and has no icon override");
        const auto variantOnly = y2k::preset::decodeDeskShortCode ("Y2K-SET://1-DK4tAAAAIANYAgIHAVYB");
        expect (variantOnly.isValid() && variantOnly.package.theme.skinId == (int) PinkXP::SkinId::chrome
                    && variantOnly.package.theme.skinVariant == 1 && variantOnly.package.theme.followThemeIcon == -1,
                "V-only metal code still selects Mercury");
        auto tagged = variantOnly.package;
        tagged.theme.followThemeIcon = 0;
        expect (y2k::preset::encodeDeskShortCode (tagged).code == "Y2K-SET://1-DMqTAAAAIANYAgIHAVYBSQA",
                "write V before I so a variant-only reader still sees Mercury");
        tagged.theme.skinVariant = -1;
        tagged.theme.followThemeIcon = -1;
        expect (y2k::preset::encodeDeskShortCode (tagged).code == "Y2K-SET://1-DHGaAAAAIANYAgIHAQ",
                "an unspecified variant and icon omit both tags on export");
        const auto invalid = y2k::preset::decodeDeskShortCode ("Y2K-SET://1-DGrUAAAAIANYAgIHAVYCSf8");
        expect (invalid.isValid() && invalid.package.theme.skinVariant == 0 && invalid.package.theme.followThemeIcon == -1,
                "invalid V=2 and I=255 default to the first metal and no icon override");
        const auto extended = y2k::preset::decodeDeskShortCode ("Y2K-SET://1-DH46AAAAIANYAgIHAFYBUQlJAA");
        expect (extended.isValid() && extended.package.theme.skinVariant == 1 && extended.package.theme.followThemeIcon == 0,
                "unknown tag between V and I does not disturb either choice");

        for (auto skin : { PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome })
        {
            auto styled = pkg;
            styled.theme.skinId = (int) skin;
            const auto withoutVariant = y2k::preset::decodeDeskShortCode (y2k::preset::encodeDeskShortCode (styled).code);
            expect (withoutVariant.isValid() && withoutVariant.package.theme.skinVariant == 0
                        && withoutVariant.package.theme.followThemeIcon == -1,
                    "included Windows and metal skins default to their first variant");
            for (int variant : { 0, 1 })
            {
                styled.theme.skinVariant = variant;
                styled.theme.followThemeIcon = 1 - variant;
                const auto roundtrip = y2k::preset::decodeDeskShortCode (y2k::preset::encodeDeskShortCode (styled).code);
                expect (roundtrip.isValid() && roundtrip.package.theme.skinId == (int) skin
                            && roundtrip.package.theme.skinVariant == variant
                            && roundtrip.package.theme.followThemeIcon == styled.theme.followThemeIcon
                            && roundtrip.package.milkdrop.presetFileName == pkg.milkdrop.presetFileName,
                        "skin and icon flags round-trip independently after the MilkDrop block");
            }
            styled.theme.includeSkin = false;
            styled.theme.followThemeIcon = 1;
            const auto excluded = y2k::preset::decodeDeskShortCode (y2k::preset::encodeDeskShortCode (styled).code);
            expect (excluded.isValid() && ! excluded.package.theme.includeSkin && excluded.package.theme.skinVariant == -1
                        && excluded.package.theme.followThemeIcon == 1,
                    "an icon-only suffix preserves the local skin and variant");
        }

        auto pixel = pkg;
        pixel.theme.skinId = (int) PinkXP::SkinId::pixelClassic;
        pixel.theme.skinVariant = 1;
        pixel.theme.followThemeIcon = 0;
        const auto pixelCode = y2k::preset::encodeDeskShortCode (pixel).code;
        pixel.theme.skinVariant = -1;
        const auto pixelRoundTrip = y2k::preset::decodeDeskShortCode (pixelCode);
        expect (y2k::preset::encodeDeskShortCode (pixel).code == pixelCode
                    && pixelRoundTrip.isValid() && pixelRoundTrip.package.theme.includeSkin
                    && pixelRoundTrip.package.theme.skinId == 8 && pixelRoundTrip.package.theme.skinVariant == -1
                    && pixelRoundTrip.package.theme.followThemeIcon == 0,
                "Pixel Classic uses ID 8 and keeps the icon preference without a variant suffix");
        for (int id = 9; id <= 17; ++id)
        {
            pixel.theme.skinId = id;
            pixel.theme.skinVariant = 1;
            const auto recovered = y2k::preset::decodeDeskShortCode (y2k::preset::encodeDeskShortCode (pixel).code);
            expect (recovered.isValid() && recovered.package.theme.includeSkin && recovered.package.theme.skinId == id
                     && recovered.package.theme.skinVariant == -1 && recovered.package.theme.followThemeIcon == 0,
                    "New finishes preserve IDs and manual icons without a variant suffix");
        }
        for (const auto id : { 7, 18, 30 })
        {
            pixel.theme.skinId = id;
            const auto ignored = y2k::preset::decodeDeskShortCode (y2k::preset::encodeDeskShortCode (pixel).code);
            expect (ignored.isValid() && ! ignored.package.theme.includeSkin && ignored.package.theme.skinVariant == -1
                        && ignored.package.theme.followThemeIcon == 0,
                    "green-screen and unknown short-code IDs leave the active skin alone");
        }

        // Tamper detection (flip 1 character in payload -> CRC16 must reject)
        auto tampered = enc.code;
        const int idx = tampered.length() - 3;
        const juce::juce_wchar orig = tampered[idx];
        tampered = tampered.replaceSection (idx, 1, orig == 'A' ? "B" : "A");
        const auto badDec = y2k::preset::decodeDeskShortCode (tampered);
        expect (! badDec.isValid(), "CRC16 rejects tampered short code");

        // Noisy CJK social media comment extraction
        const juce::String noisy = juce::String::fromUTF8 ("姐妹们求的粉色桌搭来啦！！复制整句切回软件就行：")
                                 + enc.code + juce::String::fromUTF8 (" 冲就完事～");
        const auto decNoisy = y2k::preset::decodeDeskShortCode (noisy);
        expect (decNoisy.isValid() && decNoisy.canonicalToken == enc.code,
                "extracts valid Y2K-SET:// cleanly out of CJK social comment");

        // Cloud Workshop pointer codes (Steam S... and Community Web W...)
        const auto wksSteam = y2k::preset::decodeDeskShortCode (
            juce::String::fromUTF8 ("推荐这个Steam神仙预设 y2k-wks://s3456789012！超好用"));
        expect (wksSteam.isValid()
                && wksSteam.kind == y2k::preset::DecodedShortCodeKind::workshopSteam
                && wksSteam.workshopItemId == 3456789012ull
                && wksSteam.canonicalToken == "Y2K-WKS://S3456789012",
                "extracts & normalizes Steam Y2K-WKS://S... pointer");

        const auto wksWeb = y2k::preset::decodeDeskShortCode ("Check out Y2K-WKS://W42 on iisaacbeats.cn!");
        expect (wksWeb.isValid()
                && wksWeb.kind == y2k::preset::DecodedShortCodeKind::workshopWeb
                && wksWeb.workshopItemId == 42ull
                && wksWeb.canonicalToken == "Y2K-WKS://W42",
                "extracts & normalizes Community Web Y2K-WKS://W... pointer");

        // Omitted sticker / Winamp skin warning detection
        auto heavyPkg = pkg;
        y2k::preset::BundledSticker st;
        st.relPath = "stickers/sticker_0.png";
        heavyPkg.stickers.push_back (st);
        const auto encHeavy = y2k::preset::encodeDeskShortCode (heavyPkg);
        expect (encHeavy.ok && encHeavy.omittedStickers && encHeavy.warningMessage.isNotEmpty(),
                "flags omitted stickers honestly with user warning");
    }

    void testZipPackUnpackAndSecurity()
    {
        const auto tmpRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getNonexistentChildFile ("y2k_zip_test_", "", false);
        tmpRoot.createDirectory();

        auto pkg = makeRichSamplePackage();
        y2k::preset::BundledSticker st;
        st.relPath = "stickers/sticker_0.png";
        st.image   = juce::Image (juce::Image::ARGB, 16, 16, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (st.image);
            g.fillAll (juce::Colours::hotpink);
        }
        pkg.stickers.push_back (st);
        {
            juce::ValueTree p ("Perler");
            p.setProperty ("relPath", "stickers/sticker_0.png", nullptr);
            p.setProperty ("x", 16, nullptr);
            p.setProperty ("y", 16, nullptr);
            p.setProperty ("cellsW", 16, nullptr);
            p.setProperty ("cellsH", 16, nullptr);
            p.setProperty ("cellSize", 2, nullptr);
            pkg.layoutTree.appendChild (p, nullptr);
        }

        const auto srcDir = tmpRoot.getChildFile ("src");
        const auto dstDir = tmpRoot.getChildFile ("dst");
        juce::String err;
        expect (y2k::preset::writePackageToDirectory (pkg, srcDir, err), "writePackageToDirectory ok: " + err);

        juce::MemoryBlock zipBytes;
        expect (y2k::preset::packPackageDirectoryToZip (srcDir, zipBytes, err), "packPackageDirectoryToZip ok: " + err);
        expect (zipBytes.getSize() > 100, "zip archive non-empty");

        expect (y2k::preset::unpackPackageZipToDirectory (zipBytes.getData(), zipBytes.getSize(), dstDir, err),
                "unpackPackageZipToDirectory ok: " + err);
        expect (dstDir.getChildFile ("stickers/sticker_0.png").existsAsFile(), "sticker PNG unpacked safely");

        y2k::preset::PresetPackage reloaded;
        expect (y2k::preset::loadPackageFromDirectory (dstDir, reloaded, err), "reload unpacked package ok: " + err);
        expect (reloaded.title == pkg.title && reloaded.theme.backdropVisMask == pkg.theme.backdropVisMask,
                "unpacked package matches original including backdropVisMask");

        // Malicious ZIP with traversal path must be rejected
        {
            const auto evilFile = tmpRoot.getChildFile ("evil.exe");
            evilFile.replaceWithText ("MZ");
            juce::ZipFile::Builder badBuilder;
            badBuilder.addFile (srcDir.getChildFile ("payload.xml"), 0, "payload.xml");
            badBuilder.addFile (evilFile, 0, "../evil.exe");
            juce::MemoryBlock badZip;
            juce::MemoryOutputStream mos (badZip, false);
            badBuilder.writeToStream (mos, nullptr);

            const auto badDst = tmpRoot.getChildFile ("bad_dst");
            juce::String badErr;
            expect (! y2k::preset::unpackPackageZipToDirectory (badZip.getData(), badZip.getSize(), badDst, badErr),
                    "unpackPackageZipToDirectory blocks path traversal / exe");
            expect (! badDst.exists(), "rejected zip leaves zero files in target dir");
        }

        tmpRoot.deleteRecursively();
    }

    void testDualSourceFacadeIsolation()
    {
        // Confirm non-Steam build Steam facade remains unlinked (STEAM_OVERVIEW.md invariant)
        expect (! y2k::steam::workshop::backendLinked(), "non-Steam test has no Steam Workshop backend linked");

        const auto tmpCache = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getNonexistentChildFile ("y2k_web_cache_", "", false);
        y2k::workshop_web::setCacheRootOverride (tmpCache);
        y2k::workshop_web::ensureRegistered();

        expect (y2k::steam::workshop::communityBackendLinked(), "community web backend registered");
        expect (y2k::steam::workshop::anyWorkshopBackendLinked(), "anyWorkshopBackendLinked true");
        expect (y2k::steam::workshop::isCommunitySourceActive(), "non-Steam defaults active source to communityWeb");
        expect (y2k::steam::workshop::activeSourceAvailable(), "community web source available");

        // Namespaced ItemId encoding parity & zero collision
        const auto sId = y2k::steam::workshop::encodeCommunityItemId (true, 3456789012ull);
        const auto wId = y2k::steam::workshop::encodeCommunityItemId (false, 42ull);
        expect (sId != wId && y2k::steam::workshop::isCommunityItemId (sId) && y2k::steam::workshop::isCommunityItemId (wId),
                "community Steam & Web IDs cleanly namespaced");
        expect (y2k::steam::workshop::formatWorkshopCodeId (sId) == "S3456789012", "format S code");
        expect (y2k::steam::workshop::formatWorkshopPointer (wId) == "Y2K-WKS://W42", "format W pointer");
        const auto itemWebUrl = y2k::steam::workshop::getItemWebUrl (wId);
        expect (itemWebUrl.find ("/workshop.html?id=W42") != std::string::npos,
                "web URL points to /workshop.html?id=W42");

        y2k::workshop_web::shutdown();
        expect (! y2k::steam::workshop::communityBackendLinked(), "community backend unregisters cleanly");
        tmpCache.deleteRecursively();
    }

   #if JUCE_WINDOWS
    void testPresetBackdropRecovery (Y2KmeterAudioProcessorEditor& editor)
    {
        using Mode = PinkXP::BackdropMode;
        using Notice = y2k::ClickThroughNoticeDialog;
        auto& ws = *editor.getWorkspace();
        auto findNotice = []() -> Notice*
        {
            // Drain queued JUCE callbacks, including the deferred close after a button click.
            MSG msg {};
            for (int i = 0; i < 256 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i)
            {
                TranslateMessage (&msg);
                DispatchMessageW (&msg);
            }
            for (int i = juce::TopLevelWindow::getNumTopLevelWindows(); --i >= 0;)
                if (auto* dialog = dynamic_cast<Notice*> (juce::TopLevelWindow::getTopLevelWindow (i)))
                    return dialog;
            return nullptr;
        };
        const auto restoreLabel = y2k::tr ("Restore Interface");
        auto firstAction = [&] (const juce::PopupMenu& menu) -> std::function<void()>
        {
            juce::PopupMenu::MenuItemIterator items (menu);
            if (items.next() && items.getItem().text == restoreLabel)
                return items.getItem().action;
            return {};
        };
        auto click = [] (Notice* dialog, const juce::String& label)
        {
            if (dialog != nullptr)
                for (auto* c : dialog->getContentComponent()->getChildren())
                    if (auto* b = dynamic_cast<juce::Button*> (c); b && b->getButtonText() == label)
                    {
                        b->triggerClick();
                        return true;
                    }
            return false;
        };

        PinkXP::applyBackdropMode (Mode::normal);
        y2k::prefs::setBool ("presetBackdropHintMuted", false);
        auto pkg = makeRichSamplePackage();
        pkg.floatingTree = {};
        pkg.chromeHidden = true;
        pkg.theme.isCustom = false;
        pkg.theme.themeId = (int) PinkXP::ThemeId::cyberLilac;
        pkg.theme.skinId = (int) PinkXP::SkinId::pinkXP;
        juce::String err;
        const auto encoded = y2k::preset::encodeDeskShortCode (pkg);
        expect (encoded.ok && editor.applyDeskShortCodeText (encoded.code, &err), "Apply transparent short code " + err);
        auto* notice = findNotice();
        expect (notice && notice->getMode() == Mode::transparent && notice->showsFocusMode()
                && ! editor.isChromeVisible(), "Short code opens one combined transparent and Focus guide");
        if (notice)
            saveShot (getShotDir(), "04_transparent.png", notice->getContentComponent()->createComponentSnapshot (notice->getContentComponent()->getLocalBounds()));
        expect ((bool) firstAction (editor.buildPureMeterContextMenu()), "Focus menu starts with Restore Interface");
        const auto count = ws.getNumModules();
        const auto theme = PinkXP::getCurrentThemeId();
        const auto opacity = PinkXP::getTransparentOpacity();
        expect (click (notice, restoreLabel), "Notice has a working Restore Interface button");
        expect (! findNotice() && PinkXP::getBackdropMode() == Mode::normal && editor.isChromeVisible()
                && ws.getNumModules() == count && count > 0 && PinkXP::getCurrentThemeId() == theme
                && PinkXP::getTransparentOpacity() == opacity, "Restore exits both overlay and Focus while keeping the preset");

        pkg.chromeHidden = false;
        pkg.theme.backdropHint = "green_screen";
        y2k::preset::ApplyOptions opts;
        opts.workshopItemCode = "W42";
        expect (editor.applyWorkshopPresetPackage (pkg, err, opts), "Apply green Workshop setup " + err);
        notice = findNotice();
        expect (notice && notice->getMode() == Mode::greenScreen && ! notice->showsFocusMode()
                && editor.isChromeVisible(), "Green screen opens its own guide");
        if (notice)
            saveShot (getShotDir(), "05_green.png", notice->getContentComponent()->createComponentSnapshot (notice->getContentComponent()->getLocalBounds()));
        expect (click (notice, y2k::tr ("Got it")) && ! findNotice() && PinkXP::isGreenScreenBackdrop(),
                "Got it keeps the applied backdrop");
        expect (editor.applyWorkshopPresetPackage (pkg, err, opts) && ! findNotice(),
                "An unchanged green backdrop does not show a duplicate guide");
        editor.applyLayoutLocked (true);
        juce::PopupMenu menu;
        expect (ws.addRestoreInterfaceItem (menu), "Locked canvas allows a recovery action");
        if (auto* module = ws.getModule (0))
            expect ((bool) firstAction (editor.buildFloatingModuleContextMenu (*module)), "Detached menu starts with Restore Interface");
        if (auto restore = firstAction (menu))
            restore();
        expect (editor.isLayoutLocked() && PinkXP::getBackdropMode() == Mode::normal
                && editor.getActiveWorkshopItemId() == "W42" && ws.getNumModules() == count,
                "Menu restore keeps the lock, Workshop identity and modules");
        editor.applyLayoutLocked (false);
        juce::PopupMenu normal;
        expect (! ws.addRestoreInterfaceItem (normal), "No overlay action in normal mode");

        auto focus = pkg;
        focus.chromeHidden = true;
        focus.theme.backdropHint = "normal";
        const auto focusCode = y2k::preset::encodeDeskShortCode (focus);
        expect (focusCode.ok && editor.applyDeskShortCodeText (focusCode.code, &err), "Apply Focus short code " + err);
        notice = findNotice();
        expect (notice && notice->getMode() == Mode::normal && notice->showsFocusMode()
                && ! editor.isChromeVisible(), "Focus alone opens a guide on a normal background");
        if (notice)
            saveShot (getShotDir(), "06_focus.png", notice->getContentComponent()->createComponentSnapshot (notice->getContentComponent()->getLocalBounds()));
        expect (click (notice, restoreLabel) && ! findNotice() && editor.isChromeVisible()
                && PinkXP::getBackdropMode() == Mode::normal && ws.getNumModules() == count,
                "Direct restore exits Focus without replacing the shared layout");

        focus.kind = y2k::preset::PresetKind::layoutOnly;
        focus.theme.backdropHint = "green_screen"; // Layout-only must ignore the theme.
        expect (editor.applyWorkshopPresetPackage (focus, err, opts), "Apply Focus-only Workshop layout " + err);
        notice = findNotice();
        expect (notice && notice->getMode() == Mode::normal && notice->showsFocusMode()
                && ! editor.isChromeVisible(), "A layout-only Workshop import guides Focus independently of theme");
        expect (click (notice, restoreLabel) && ! findNotice() && editor.isChromeVisible()
                && PinkXP::getBackdropMode() == Mode::normal && editor.getActiveWorkshopItemId() == "W42",
                "Direct restore from Focus keeps the Workshop item");

        focus.kind = y2k::preset::PresetKind::fullSetup;
        expect (editor.applyWorkshopPresetPackage (focus, err, opts), "Apply green Workshop setup with Focus " + err);
        notice = findNotice();
        expect (notice && notice->getMode() == Mode::greenScreen && notice->showsFocusMode()
                && ! editor.isChromeVisible(), "A green screen and Focus share one recovery guide");
        expect (click (notice, restoreLabel) && ! findNotice() && editor.isChromeVisible()
                && PinkXP::getBackdropMode() == Mode::normal, "Direct restore exits green screen and Focus together");

        pkg.kind = y2k::preset::PresetKind::paletteOnly;
        expect (editor.applyWorkshopPresetPackage (pkg, err, opts), "Palette-only green backdrop accepted");
        notice = findNotice();
        expect (click (notice, y2k::tr ("Don't show again")), "Opt-out is available");
        notice = findNotice();
        expect (click (notice, y2k::tr ("Got it")) && ! findNotice()
                && y2k::prefs::getBool ("presetBackdropHintMuted", false), "Opt-out survives dismissal");
        expect (editor.applyDeskShortCodeText (encoded.code, &err) && ! findNotice()
                && PinkXP::getBackdropMode() == Mode::transparent, "Opt-out works across both preset entry points");
        y2k::prefs::setBool ("presetBackdropHintMuted", false);
        PinkXP::applyBackdropMode (Mode::transparentClickThrough);
        juce::PopupMenu passThrough;
        expect (! ws.addRestoreInterfaceItem (passThrough) && ! findNotice(), "Click-through keeps its own recovery path");
        // Capture only the live theme so this round trip does not read or bundle the user's desktop assets.
        const auto shared = editor.captureCurrentWorkshopPreset (y2k::preset::PresetKind::paletteOnly, "Click-through", false);
        const auto sharedCode = y2k::preset::encodeDeskShortCode (shared);
        expect (shared.theme.backdropHint == "transparent" && sharedCode.ok,
                "Sharing a click-through desktop downgrades it to interactive transparency");
        PinkXP::applyBackdropMode (Mode::normal);
        editor.setChromeVisible (true);
        expect (editor.applyDeskShortCodeText (sharedCode.code, &err), "Import a click-through user's short code " + err);
        notice = findNotice();
        expect (notice && notice->getMode() == Mode::transparent && ! notice->showsFocusMode()
                && PinkXP::getBackdropMode() == Mode::transparent, "Imported transparency remains clickable with a restore guide");
        expect (click (notice, restoreLabel) && ! findNotice() && PinkXP::getBackdropMode() == Mode::normal,
                "Restore the interactive transparent backdrop");
        expect (editor.applyDeskShortCodeText (encoded.code, &err), "Queue another overlay guide");
        editor.restoreInterface();
        expect (! findNotice(), "Restoring before the async callback suppresses a stale guide");
        expect (editor.applyDeskShortCodeText (focusCode.code, &err), "Queue a Focus-only guide");
        editor.restoreInterface();
        expect (! findNotice() && editor.isChromeVisible(), "Leaving Focus before dispatch cancels the pending guide");
    }
   #endif

    void captureBackdropNotices (const juce::File& dir)
    {
        if (dir == juce::File{})
            return;
        const auto lang = y2k::i18n::getCurrentLanguageCode();
        const auto skin = PinkXP::getCurrentSkin();
        const auto scale = PinkXP::uiScale();
        using Mode = PinkXP::BackdropMode;
        using Skin = PinkXP::SkinId;
        struct Scenario { Mode mode; bool focus; const char* name; };
        constexpr Scenario scenarios[] {
            { Mode::normal,                  true,  "focus" },
            { Mode::transparent,             false, "transparent" },
            { Mode::greenScreen,             false, "green" },
            { Mode::transparentClickThrough, false, "clickthrough" },
            { Mode::transparent,             true,  "transparent-focus" },
            { Mode::greenScreen,             true,  "green-focus" },
            { Mode::transparentClickThrough, true,  "clickthrough-focus" }
        };
        for (auto code : { "zh-CN", "en", "zh-TW", "ko-KR", "ja-JP", "es-ES", "ru-RU", "pt-BR" })
        {
            y2k::i18n::setLanguage (code);
            expect (y2k::i18n::getCurrentLanguageCode() == code, juce::String ("Notice language: ") + code);
            for (auto style : { Skin::pinkXP, Skin::modern, Skin::glass, Skin::miniDV, Skin::pixelClassic })
            {
                PinkXP::applySkin (style);
                for (auto factor : { 0.8f, 1.0f, 1.3f })
                {
                    PinkXP::setUiScale (factor);
                    const auto prefix = juce::String (code) + "-" + juce::String ((int) style) + "-"
                                      + juce::String (juce::roundToInt (PinkXP::uiScale() * 100)) + "-";
                    for (const auto& scenario : scenarios)
                    {
                        const auto name = prefix + scenario.name;
                        const bool clickThrough = scenario.mode == Mode::transparentClickThrough;
                        y2k::ClickThroughNoticeDialog dialog ({}, [] (bool) {}, nullptr, false, scenario.mode, [] {}, scenario.focus);
                        auto& body = *dialog.getContentComponent();
                        expect (dialog.getMode() == scenario.mode && dialog.showsFocusMode() == scenario.focus, name + " correct guide");
                        juce::StringArray labels;
                        for (auto* c : body.getChildren())
                            if (dynamic_cast<juce::TextButton*> (c) || dynamic_cast<juce::ToggleButton*> (c))
                            {
                                labels.add (static_cast<juce::Button*> (c)->getButtonText());
                                expect (c->isVisible() && body.getLocalBounds().contains (c->getBounds()) && ! c->getBounds().isEmpty(),
                                        name + " visible button");
                                for (auto* other : body.getChildren())
                                    if (other != c)
                                        expect (! c->getBounds().intersects (other->getBounds()), name + " separate buttons");
                            }
                        expect (labels.size() == (clickThrough ? 2 : 3) && labels.contains (y2k::tr ("Got it"))
                                && labels.contains (y2k::tr ("Don't show again"))
                                && labels.contains (y2k::tr ("Restore Interface")) == ! clickThrough,
                                name + " translated controls and appropriate restore action");
                        saveShot (dir, name + ".png", body.createComponentSnapshot (body.getLocalBounds()));
                    }
                }
            }
        }
        PinkXP::setUiScale (scale);
        PinkXP::applySkin (skin);
        y2k::i18n::setLanguage (lang);
    }

    void testLiveEditorShortCodeFlowAndOffscreenShots()
    {
        const auto shotDir = getShotDir();
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);

        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        Y2KmeterAudioProcessor processor;
        auto editor = std::unique_ptr<Y2KmeterAudioProcessorEditor> (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (processor.createEditor()));
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        expect (editor != nullptr && ! editor->isPluginHostMode(), "created live offscreen Standalone editor");
        if (editor == nullptr)
            return;

        editor->setBounds (0, 0, 960, 620);
        editor->resized();
        auto* ws = editor->getWorkspace();
        expect (ws != nullptr, "editor has workspace");

        // 1) Copy current desk short code (without mutating real OS clipboard)
        const auto feedback = editor->copyCurrentDeskShortCode (/*writeOsClipboard=*/false);
        expect (feedback.isNotEmpty(), "copyCurrentDeskShortCode produced user feedback");

        // 2) Feed an external noisy comment containing a valid short code -> banner pops up
        auto externalPkg = makeRichSamplePackage();
        externalPkg.theme.backdropHint = "normal";
        externalPkg.theme.themeId = (int) PinkXP::ThemeId::cyberLilac;
        externalPkg.theme.isCustom = false;
        externalPkg.theme.skinId = (int) PinkXP::SkinId::pinkXP;
        const auto enc = y2k::preset::encodeDeskShortCode (externalPkg);
        expect (enc.ok, "encoded external test setup");

        const bool prompted = editor->checkClipboardForDeskShortCode (
            juce::String::fromUTF8 ("B站同款桌搭口令：") + enc.code);
        expect (prompted, "checkClipboardForDeskShortCode detected valid external code");
        expect (ws->isShortCodeImportBannerVisible(), "workspace shows short-code import banner");

        saveShot (shotDir, "01_shortcode_import_banner.png",
                  renderComponentOffscreen (*editor, 960, 620));

        // 3) Apply short code -> layout updates & banner turns into Restore banner; duplicate clipboard check ignored
        juce::String applyErr;
        editor->setActiveWorkshopItemId ("S3456789012");
        const auto beforeImport = ws->saveLayoutTree().createCopy();
        const bool autoFit = y2k::prefs::getBool ("workshopAutoFitWindow", true);
        y2k::prefs::setBool ("workshopAutoFitWindow", false);
        auto tooTall = externalPkg;
        tooTall.refCanvasH = 800;
        tooTall.layoutTree = juce::ValueTree ("PBEQ_Layout");
        for (int i = 0; i < 8; ++i)
        {
            juce::ValueTree panel ("Module");
            panel.setProperty ("id", juce::String (i + 1), nullptr);
            panel.setProperty ("type", "utility", nullptr);
            panel.setProperty ("x", 0, nullptr);
            panel.setProperty ("y", 100 * i, nullptr);
            panel.setProperty ("w", 320, nullptr);
            panel.setProperty ("h", 100, nullptr);
            tooTall.layoutTree.appendChild (panel, nullptr);
        }
        const auto tooTallCode = y2k::preset::encodeDeskShortCode (tooTall);
        expect (tooTallCode.ok && ! editor->applyDeskShortCodeText (tooTallCode.code, &applyErr)
                && applyErr.contains ("768") && editor->getActiveWorkshopItemId() == "S3456789012"
                && beforeImport.isEquivalentTo (ws->saveLayoutTree()),
                "An impossible layout returns its required size without replacing the current setup");
        y2k::prefs::setBool ("workshopAutoFitWindow", autoFit);
        applyErr.clear();
        expect (editor->applyDeskShortCodeText (enc.code, &applyErr), "applyDeskShortCodeText succeeded: " + applyErr);
        expect (editor->getActiveWorkshopItemId().isEmpty(), "Offline setup removes a previous online identity");
        expect (ws->isPresetRestoreBannerVisible() && ! ws->isShortCodeImportBannerVisible(),
                "banner transitioned to Restore Pre-Preset mode");
        expect (! editor->checkClipboardForDeskShortCode (enc.code),
                "already-applied code is deduplicated and will not re-prompt");

        // Verify 1-click Undo restores pre-import layout cleanly and clears restore banner
        if (ws->onRestorePrePresetLayoutClicked)
        {
            ws->onRestorePrePresetLayoutClicked();
            expect (editor->getActiveWorkshopItemId() == "S3456789012", "Restore also restores the prior workshop ID");
            expect (! ws->isPresetRestoreBannerVisible(),
                    "1-click Undo restore clears pre-preset restore banner cleanly");
        }

        // 4) ShareCardContent with [Copy Desk Code] button visual capture
        {
            juce::Image dummyWs (juce::Image::ARGB, 960, 600, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (dummyWs);
                g.fillAll (PinkXP::desktop);
                g.setColour (PinkXP::sel);
                g.drawRect (20, 20, 920, 560, 4);
            }
            auto meta = y2k::sharecard::ShareCardMetadata::fromCurrentStyle();
            y2k::sharecard::ShareCardCallbacks cbs;
            cbs.allowOsClipboardMutation = false;
            cbs.onCopyShortCodeRequested = []() { return y2k::tr ("Desk short code copied! Paste into comments."); };
            y2k::sharecard::ShareCardContent sc (dummyWs, meta, cbs);
            const auto sz = sc.computeRequiredSize();
            const auto shot = renderComponentOffscreen (sc, sz.x, sz.y);
            expect (! sc.getCopyCodeButtonBoundsForTest().isEmpty(), "ShareCard displays Copy Desk Code button");
            expect (sc.triggerCopyShortCodeAction(), "ShareCard Copy Desk Code callback triggers cleanly");
            saveShot (shotDir, "02_sharecard_with_copy_code.png",
                      renderComponentOffscreen (sc, sz.x, sz.y));
        }

        // 5) Import changes the layout. Copy belongs with the other sharing actions.
        {
            auto st = ws->buildPresetAccordionState();
            bool hasCopy = false, hasPaste = false;
            for (const auto& u : st.utilityItems)
            {
                if (u.icon == y2k::ui::PresetAccordionIcon::copyCode)  hasCopy  = true;
                if (u.icon == y2k::ui::PresetAccordionIcon::pasteCode) hasPaste = true;
            }
            auto share = ws->buildFooterMenu (false, true);
            juce::PopupMenu::MenuItemIterator items (share);
            bool canCopy = false;
            while (items.next())
                if (items.getItem().text == y2k::tr ("Copy Desk Short Code") && items.getItem().isEnabled)
                    canCopy = true;
            expect (! hasCopy && hasPaste && canCopy, "Presets imports Desk Short Code and Share copies it");
            y2k::ui::PresetAccordionPopup popup (st, nullptr, nullptr);
            const auto psz = popup.computeIdealSize();
            saveShot (shotDir, "03_preset_accordion_shortcode_items.png",
                      renderComponentOffscreen (popup, psz.x, psz.y));
        }

       #if JUCE_WINDOWS
        testPresetBackdropRecovery (*editor);
       #endif
        editor.reset();
        captureBackdropNotices (shotDir);
        y2k::workshop_web::shutdown();
    }

    void testRealWebWorkshopBackendNoDeadlockAndLifecycle()
    {
        const auto tmpCache = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                  .getChildFile ("y2k_web_workshop_test_"
                                                 + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));
        tmpCache.deleteRecursively();
        tmpCache.createDirectory();

        const auto envUrl = juce::SystemStats::getEnvironmentVariable ("Y2K_WORKSHOP_BASE_URL", "").trim();
        const bool liveSandbox = envUrl.startsWithIgnoreCase ("http://127.0.0.1:");

        y2k::workshop_web::setCacheRootOverride (tmpCache);
        y2k::workshop_web::setBaseUrl (liveSandbox ? envUrl : "http://127.0.0.1:1");
        y2k::workshop_web::ensureRegistered();
        y2k::steam::workshop::setActiveSource (y2k::steam::workshop::ActiveSource::communityWeb);

        expect (y2k::steam::workshop::communityBackendLinked(), "real Y2KWorkshopWeb backend registered");
        expect (y2k::steam::workshop::isCommunitySourceActive(), "community source active");

        // Regression test: previously self-deadlocked state().mutex via getSavedIdsFile() -> getWebWorkshopCacheRoot()
        const auto initIds = y2k::steam::workshop::getSubscribedItemIds();
        expect (initIds.empty(), "initial saved IDs empty without mutex deadlock");

        const auto wId = y2k::steam::workshop::encodeCommunityItemId (false, 2);
        const auto st0 = y2k::steam::workshop::getLocalItemState (wId);
        expect (! st0.subscribed, "getLocalItemState runs without mutex deadlock");

        bool subCbFired = false;
        y2k::steam::workshop::subscribe (wId, [&] (y2k::steam::workshop::ActionResult r)
        {
            subCbFired = r.ok;
        });
        const auto afterSubIds = y2k::steam::workshop::getSubscribedItemIds();
        expect (afterSubIds.size() == 1 && afterSubIds[0] == wId, "subscribe persisted ID without deadlock");
        expect (y2k::steam::workshop::getLocalItemState (wId).subscribed, "getLocalItemState reflects subscribed=true");

        bool unsubCbFired = false;
        y2k::steam::workshop::unsubscribe (wId, [&] (y2k::steam::workshop::ActionResult r)
        {
            unsubCbFired = r.ok;
        });
        expect (y2k::steam::workshop::getSubscribedItemIds().empty(), "unsubscribe cleared saved ID without deadlock");

        // Query browse + user published (+ live fetchAndLoadPackageByCode when sandbox active)
        // Note: JUCE's MessageManager::stopDispatchLoop() sets quitMessagePosted permanently,
        // so chain live package fetch inside browse callback and pump the dispatch loop ONCE.
        std::atomic<bool> browseDone { false };
        std::atomic<bool> myPubDone  { false };
        std::atomic<bool> fetchDone  { ! liveSandbox };
        y2k::steam::workshop::QueryResult browseRes;
        y2k::workshop_web::FetchPackageResult fetchRes;

        y2k::steam::workshop::QueryRequest qreq;
        qreq.page = 1;
        y2k::steam::workshop::queryBrowse (qreq, [&] (y2k::steam::workshop::QueryResult r)
        {
            browseRes = std::move (r);
            browseDone.store (true, std::memory_order_release);
            if (liveSandbox)
            {
                if (browseRes.ok && ! browseRes.items.empty())
                {
                    const auto firstCode = y2k::steam::workshop::formatWorkshopCodeId (browseRes.items[0].id);
                    y2k::workshop_web::fetchAndLoadPackageByCode ("Y2K-WKS://" + juce::String (firstCode),
                                                                  [&] (y2k::workshop_web::FetchPackageResult fr)
                    {
                        fetchRes = std::move (fr);
                        fetchDone.store (true, std::memory_order_release);
                    });
                }
                else
                {
                    fetchDone.store (true, std::memory_order_release);
                }
            }
        });

        y2k::steam::workshop::queryUserPublished (1, [&] (y2k::steam::workshop::QueryResult)
        {
            myPubDone.store (true, std::memory_order_release);
        });

        auto allDone = [&]()
        {
            return browseDone.load (std::memory_order_acquire)
                && myPubDone.load (std::memory_order_acquire)
                && fetchDone.load (std::memory_order_acquire);
        };
        {
            const auto dl = juce::Time::getMillisecondCounter() + 10000;
            while (! allDone() && juce::Time::getMillisecondCounter() < dl)
            {
               #if JUCE_WINDOWS
                MSG msg {};
                bool any = false;
                while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    any = true;
                    TranslateMessage (&msg);
                    DispatchMessageW (&msg);
                }
                if (! any)
                    juce::Thread::sleep (5);
               #else
                struct PumpTimer final : juce::Timer
                {
                    std::function<bool()> pred;
                    uint32_t deadline;
                    PumpTimer (std::function<bool()> p, uint32_t d) : pred (std::move (p)), deadline (d) {}
                    void timerCallback() override
                    {
                        if (pred() || juce::Time::getMillisecondCounter() >= deadline)
                        {
                            stopTimer();
                            juce::MessageManager::getInstance()->stopDispatchLoop();
                        }
                    }
                };
                PumpTimer pt (allDone, dl);
                pt.startTimer (20);
                juce::MessageManager::getInstance()->runDispatchLoop();
                break;
               #endif
            }
        }

        expect (browseDone.load (std::memory_order_acquire), "webQueryBrowse completed cleanly");
        expect (myPubDone.load (std::memory_order_acquire), "webQueryUserPublished completed cleanly");
        expect (subCbFired && unsubCbFired, "subscribe/unsubscribe async callbacks fired");

        if (liveSandbox)
        {
            expect (browseRes.ok && ! browseRes.items.empty(),
                    "live sandbox browse returned seeded items");
            expect (fetchDone.load (std::memory_order_acquire) && fetchRes.ok,
                    "live sandbox fetchAndLoadPackageByCode downloaded & unpacked real .y2kpkg.zip: " + fetchRes.errorMessage);
            expect (fetchRes.package.layoutTree.isValid() && fetchRes.package.layoutTree.getNumChildren() > 0,
                    "unpacked live sandbox package contains valid layout modules");
        }
        else
        {
            expect (! browseRes.ok, "unreachable localhost port fails gracefully without crash");
        }

        // Shutdown cancels streams & joins workers cleanly
        y2k::workshop_web::shutdown();
        y2k::workshop_web::setCacheRootOverride ({});
        tmpCache.deleteRecursively();
    }

    void testCommunityWorkshopI18nAndZeroSteamLeak()
    {
        const auto prevLang = y2k::i18n::getCurrentLanguageCode();
        const char* langs[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "ru-RU", "pt-BR" };

        const char* commKeysNoSteam[] = {
            "Y2K Meter - Community Workshop",
            "Querying Community Workshop ({0})...",
            "Could not load Community Workshop items.",
            "Downloading preset from Community Workshop...",
            "Upvoted in Community Workshop!",
            "Submitting to Community Workshop...",
            "Submit to Community Workshop",
            "Open Community Workshop Web",
            "Copy Desk Short Code",
            "Import Desk Short Code",
            "Auto-Detect Clipboard Desk Codes",
            "Restore Interface",
            "This preset made the background transparent.",
            "This preset turned the background green.",
            "Right-click a module and choose Restore Interface. Your modules and colors will stay the same.",
            "How to turn it on",
            "Focus Mode hides the title bar and toolbar.",
            "On the title bar, choose {0} > {1}.",
            "Click {0} on the title bar.",
            "In a narrow window, open the {0} menu first.",
            "To let clicks pass through, press Ctrl+P in the main window.",
            "Press Esc in the main window or right-click a module and choose {0}.",
            "Press Ctrl+P to return to Normal, then Esc to exit Focus Mode.",
            "Apply Workshop preset",
            "Revert Workshop preset",
            "Upload to Workshop...",
            "PENDING REVIEW",
            "REJECTED",
            "Pending Review",
            "Edit & Resubmit",
            "Withdraw",
            "Resubmit for Review",
            "Create New Submission",
            "Revise Pending: "
        };

        for (const char* code : langs)
        {
            expect (y2k::i18n::indexOfLanguage (code) >= 0, juce::String ("language pack loaded: ") + code);
            y2k::i18n::setLanguage (code);

            for (const char* k : commKeysNoSteam)
            {
                const auto translated = y2k::tr (k);
                expect (translated.isNotEmpty() && translated != juce::String (k),
                        juce::String ("translated [") + code + "] key: " + k);
                expect (! translated.containsIgnoreCase ("Steam"),
                        juce::String ("zero Steam copy leak [") + code + "] in: " + translated);
            }
        }

        y2k::i18n::setLanguage (prevLang.isNotEmpty() ? prevLang : "en");
    }

    // Minimal localhost HTTP mock server for testing full non-Steam pending submission
    // status, local draft apply, in-place resubmit, legacy 404 fallback, and withdraw!
    void testCommunityPendingSubmissionAndResubmitFlow()
    {
        // 1) Verify unique non-zero submission ID namespace (never collides with 0 or W/S IDs)
        const auto subIdA = y2k::steam::workshop::encodeCommunitySubmissionId ("SUB-1122AABB");
        const auto subIdB = y2k::steam::workshop::encodeCommunitySubmissionId ("SUB-3344CCDD");
        const auto subIdA2 = y2k::steam::workshop::encodeCommunitySubmissionId ("sub-1122aabb");
        const auto webId = y2k::steam::workshop::encodeCommunityItemId (false, 42);
        const auto steamId = y2k::steam::workshop::encodeCommunityItemId (true, 42);
        expect (subIdA != 0 && subIdB != 0 && subIdA != subIdB && subIdA == subIdA2,
                "Pending submission IDs are non-zero, deterministic, case-insensitive, and distinct");
        expect (y2k::steam::workshop::isCommunitySubmissionId (subIdA)
                    && ! y2k::steam::workshop::isCommunitySubmissionId (webId)
                    && ! y2k::steam::workshop::isCommunitySubmissionId (steamId)
                    && ! y2k::steam::workshop::isCommunitySubmissionId (0),
                "isCommunitySubmissionId distinguishes SUB-XXXX from W/S/0");
        expect (y2k::steam::workshop::formatWorkshopCodeId (subIdA).empty(),
                "formatWorkshopCodeId returns empty for unpublished pending submission IDs");

        // 2) Start lightweight localhost HTTP mock server
        juce::StreamingSocket serverSock;
        int port = 0;
        for (int p = 39410; p < 39460; ++p)
        {
            if (serverSock.createListener (p, "127.0.0.1"))
            {
                port = p;
                break;
            }
        }
        expect (port > 0, "Bound local mock HTTP server socket for pending submission test");
        if (port <= 0)
            return;

        struct MockState
        {
            std::mutex mtx;
            juce::String subCode { "SUB-AA11BB22" };
            juce::String editToken { "tok-secret-99887766" };
            juce::String title { "Initial Pending Desk" };
            juce::String description { "First draft description" };
            juce::String kind { "full" };
            juce::String status { "pending" };
            bool withdrawn = false;
            bool forceResubmit404 = false;
            int resubmitCalls = 0;
            int withdrawCalls = 0;
            int createCalls = 0;
        } mock;

        std::atomic<bool> stopServer { false };
        std::thread serverThread ([&]()
        {
            while (! stopServer.load (std::memory_order_acquire))
            {
                if (serverSock.waitUntilReady (true, 50) <= 0)
                    continue;
                std::unique_ptr<juce::StreamingSocket> client (serverSock.waitForNextConnection());
                if (client == nullptr)
                    continue;

                std::string rawBytes;
                char buf[4096];
                int contentLen = -1;
                size_t headerEndPos = std::string::npos;
                const auto deadline = juce::Time::getMillisecondCounter() + 3000;
                while (juce::Time::getMillisecondCounter() < deadline)
                {
                    const int ready = client->waitUntilReady (true, 50);
                    if (ready < 0)
                        break;
                    if (ready == 0)
                        continue;
                    const int n = client->read (buf, (int) sizeof (buf), false);
                    if (n <= 0)
                        break;
                    rawBytes.append (buf, (size_t) n);
                    if (headerEndPos == std::string::npos)
                    {
                        headerEndPos = rawBytes.find ("\r\n\r\n");
                        if (headerEndPos != std::string::npos)
                        {
                            const juce::String hdrs = juce::String::fromUTF8 (rawBytes.data(), (int) headerEndPos);
                            const int clIdx = hdrs.indexOfIgnoreCase ("Content-Length:");
                            if (clIdx >= 0)
                                contentLen = hdrs.substring (clIdx + 15).upToFirstOccurrenceOf ("\r\n", false, false).trim().getIntValue();
                            else
                                contentLen = 0;
                        }
                    }
                    if (headerEndPos != std::string::npos
                        && rawBytes.size() >= headerEndPos + 4 + (size_t) juce::jmax (0, contentLen))
                        break;
                }

                const juce::String rawReq = juce::String::fromUTF8 (rawBytes.data(), (int) rawBytes.size());
                const auto firstLine = rawReq.upToFirstOccurrenceOf ("\r\n", false, false);
                const auto method = firstLine.upToFirstOccurrenceOf (" ", false, false);
                const auto path = firstLine.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
                const auto bodyText = (headerEndPos != std::string::npos)
                                          ? juce::String::fromUTF8 (rawBytes.data() + headerEndPos + 4,
                                                                    (int) (rawBytes.size() - (headerEndPos + 4)))
                                          : juce::String {};
                const auto bodyJson = juce::JSON::parse (bodyText);

                int respCode = 404;
                juce::String respBody = "{\"ok\":false,\"error\":\"Not found\"}";

                {
                    std::lock_guard<std::mutex> lk (mock.mtx);
                    if (method == "POST" && path == "/api/workshop/submissions")
                    {
                        ++mock.createCalls;
                        if (mock.createCalls > 1)
                            mock.subCode = "SUB-FF99EE88";
                        mock.title = bodyJson.getProperty ("title", mock.title).toString();
                        mock.description = bodyJson.getProperty ("description", mock.description).toString();
                        mock.kind = bodyJson.getProperty ("kind", mock.kind).toString();
                        mock.status = "pending";
                        mock.withdrawn = false;
                        respCode = 201;
                        respBody = "{\"ok\":true,\"sub_code\":\"" + mock.subCode
                                 + "\",\"edit_token\":\"" + mock.editToken
                                 + "\",\"status\":\"pending\"}";
                    }
                    else if (method == "GET" && path == "/api/workshop/submissions/" + mock.subCode)
                    {
                        if (mock.withdrawn)
                        {
                            respCode = 404;
                            respBody = "{\"ok\":false,\"error\":\"Not found\"}";
                        }
                        else
                        {
                            auto subObj = std::make_unique<juce::DynamicObject>();
                            subObj->setProperty ("sub_code", mock.subCode);
                            subObj->setProperty ("kind", mock.kind);
                            subObj->setProperty ("title", mock.title);
                            subObj->setProperty ("description", mock.description);
                            subObj->setProperty ("author_name", "Tester");
                            subObj->setProperty ("status", mock.status);
                            subObj->setProperty ("reject_reason", "");
                            subObj->setProperty ("published_code_id", "");
                            auto root = std::make_unique<juce::DynamicObject>();
                            root->setProperty ("ok", true);
                            root->setProperty ("submission", juce::var (subObj.release()));
                            respCode = 200;
                            respBody = juce::JSON::toString (juce::var (root.release()), true);
                        }
                    }
                    else if (method == "POST" && path == "/api/workshop/submissions/" + mock.subCode + "/resubmit")
                    {
                        ++mock.resubmitCalls;
                        if (mock.forceResubmit404)
                        {
                            respCode = 404;
                            respBody = "{\"ok\":false,\"error\":\"Legacy server\"}";
                        }
                        else if (bodyJson.getProperty ("edit_token", "").toString() != mock.editToken)
                        {
                            respCode = 403;
                            respBody = "{\"ok\":false,\"error\":\"Invalid edit token\"}";
                        }
                        else
                        {
                            mock.title = bodyJson.getProperty ("title", mock.title).toString();
                            mock.description = bodyJson.getProperty ("description", mock.description).toString();
                            mock.status = "pending";
                            respCode = 200;
                            respBody = "{\"ok\":true,\"sub_code\":\"" + mock.subCode
                                     + "\",\"status\":\"pending\",\"updated\":true}";
                        }
                    }
                    else if (method == "POST" && path == "/api/workshop/submissions/" + mock.subCode + "/withdraw")
                    {
                        ++mock.withdrawCalls;
                        mock.withdrawn = true;
                        respCode = 200;
                        respBody = "{\"ok\":true,\"sub_code\":\"" + mock.subCode + "\",\"withdrawn\":true}";
                    }
                }

                const juce::String httpResp = "HTTP/1.1 " + juce::String (respCode) + " OK\r\n"
                                            + "Content-Type: application/json\r\n"
                                            + "Content-Length: " + juce::String ((int) respBody.getNumBytesAsUTF8()) + "\r\n"
                                            + "Connection: close\r\n\r\n" + respBody;
                client->write (httpResp.toRawUTF8(), (int) httpResp.getNumBytesAsUTF8());
                client->close();
            }
        });

        const auto tmpRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2k_pending_sub_test_" + juce::String (juce::Random::getSystemRandom().nextInt (999999)));
        tmpRoot.createDirectory();
        const auto cacheDir   = tmpRoot.getChildFile ("cache");
        const auto contentDir = tmpRoot.getChildFile ("stage_content");
        const auto previewImgFile = tmpRoot.getChildFile ("stage_preview.png");
        cacheDir.createDirectory();

        // Build valid staged package + valid PNG preview
        y2k::preset::PresetPackage pkg;
        pkg.kind = y2k::preset::PresetKind::fullSetup;
        pkg.title = "Initial Pending Desk";
        pkg.refCanvasW = 1280;
        pkg.refCanvasH = 720;
        pkg.layoutTree = juce::ValueTree ("PBEQ_Layout");
        {
            juce::ValueTree m ("Module");
            m.setProperty ("type", "spectrum", nullptr);
            m.setProperty ("id", 1, nullptr);
            m.setProperty ("x", 0, nullptr);
            m.setProperty ("y", 0, nullptr);
            m.setProperty ("w", 640, nullptr);
            m.setProperty ("h", 360, nullptr);
            pkg.layoutTree.addChild (m, -1, nullptr);
        }
        juce::String writeErr;
        expect (y2k::preset::writePackageToDirectory (pkg, contentDir, writeErr),
                "Staged test preset package cleanly: " + writeErr);
        {
            juce::Image dummyImg (juce::Image::ARGB, 16, 9, true, juce::SoftwareImageType {});
            dummyImg.clear (dummyImg.getBounds(), juce::Colours::hotpink);
            juce::File actualPrev;
            expect (y2k::preset::savePreviewImageUnderLimit (dummyImg, previewImgFile, actualPrev, writeErr),
                    "Saved test preview PNG cleanly");
            if (actualPrev != previewImgFile)
                actualPrev.copyFileTo (previewImgFile);
        }

        y2k::workshop_web::setCacheRootOverride (cacheDir);
        y2k::workshop_web::setBaseUrl ("http://127.0.0.1:" + juce::String (port));
        y2k::workshop_web::ensureRegistered();
        y2k::steam::workshop::setActiveSource (y2k::steam::workshop::ActiveSource::communityWeb);

        auto pumpUntil = [] (std::function<bool()> pred, uint32_t timeoutMs = 6000)
        {
            const auto dl = juce::Time::getMillisecondCounter() + timeoutMs;
            while (! pred() && juce::Time::getMillisecondCounter() < dl)
            {
               #if JUCE_WINDOWS
                MSG msg {};
                bool any = false;
                while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    any = true;
                    TranslateMessage (&msg);
                    DispatchMessageW (&msg);
                }
                if (! any)
                    juce::Thread::sleep (5);
               #else
                juce::Thread::sleep (10);
               #endif
            }
        };

        // Step A: Submit new community preset -> gets SUB-AA11BB22 + edit_token + non-zero submission ItemId
        std::atomic<bool> pub1Done { false };
        y2k::steam::workshop::PublishResult pub1Res;
        {
            y2k::steam::workshop::PublishRequest req;
            req.title = "Initial Pending Desk";
            req.description = "First draft description";
            req.tags = { "Full Setup", "Cyber" };
            req.contentFolder = contentDir.getFullPathName().toStdString();
            req.previewFile   = previewImgFile.getFullPathName().toStdString();
            y2k::steam::workshop::publishItem (req, [&] (y2k::steam::workshop::PublishResult r)
            {
                pub1Res = std::move (r);
                pub1Done.store (true, std::memory_order_release);
            });
        }
        pumpUntil ([&] { return pub1Done.load (std::memory_order_acquire); });
        expect (pub1Res.ok && pub1Res.errorMessage == "SUB-AA11BB22"
                    && y2k::steam::workshop::isCommunitySubmissionId (pub1Res.itemId),
                "Initial non-Steam submission succeeds with SUB-AA11BB22 and non-zero submission ItemId (ok="
                    + juce::String (pub1Res.ok ? 1 : 0) + " code=" + juce::String (pub1Res.resultCode)
                    + " msg=" + juce::String::fromUTF8 (pub1Res.errorMessage.c_str()) + ")");

        // Step B: Query My Submissions -> card has status=pending, non-zero ID, clean title, local preview & local installFolder!
        std::atomic<bool> q1Done { false };
        y2k::steam::workshop::QueryResult q1Res;
        y2k::steam::workshop::queryUserPublished (1, [&] (y2k::steam::workshop::QueryResult r)
        {
            q1Res = std::move (r);
            q1Done.store (true, std::memory_order_release);
        });
        pumpUntil ([&] { return q1Done.load (std::memory_order_acquire); });
        expect (q1Res.ok && q1Res.items.size() == 1, "My Submissions returns 1 pending card");
        if (q1Res.items.size() == 1)
        {
            const auto& card = q1Res.items[0];
            expect (card.id != 0 && card.id == pub1Res.itemId, "Pending card has non-zero ID (never collides with sentinel 0)");
            expect (card.submissionStatus == y2k::steam::workshop::SubmissionStatus::pending,
                    "Pending card reports SubmissionStatus::pending");
            expect (card.submissionCode == "SUB-AA11BB22" && card.title == "Initial Pending Desk",
                    "Pending card keeps clean title without raw '[PENDING]' hack");
            expect (card.description == "First draft description", "Pending card preserves description for editing");
            expect (! card.local.downloading && card.local.installed && ! card.local.installFolder.empty(),
                    "Pending card is NOT stuck downloading and exposes local draft folder for Apply");
            expect (! card.previewUrl.empty() && juce::File (juce::String::fromUTF8 (card.previewUrl.c_str())).existsAsFile(),
                    "Pending card provides valid local preview image file");
        }

        // Step C: Adjust & Resubmit the pending preset in-place via existingSubmissionCode
        std::atomic<bool> pub2Done { false };
        y2k::steam::workshop::PublishResult pub2Res;
        {
            y2k::steam::workshop::PublishRequest req;
            req.existingSubmissionCode = "SUB-AA11BB22";
            req.title = "Adjusted Pending Desk v2";
            req.description = "Updated description after tweak";
            req.tags = { "Full Setup", "Minimal" };
            req.contentFolder = contentDir.getFullPathName().toStdString();
            req.previewFile   = previewImgFile.getFullPathName().toStdString();
            y2k::steam::workshop::publishItem (req, [&] (y2k::steam::workshop::PublishResult r)
            {
                pub2Res = std::move (r);
                pub2Done.store (true, std::memory_order_release);
            });
        }
        pumpUntil ([&] { return pub2Done.load (std::memory_order_acquire); });
        expect (pub2Res.ok && pub2Res.errorMessage == "SUB-AA11BB22" && mock.resubmitCalls == 1,
                "In-place resubmit updates SUB-AA11BB22 via /resubmit with edit_token");

        // Verify My Submissions reflects the updated title & description (still 1 card, no duplicate!)
        std::atomic<bool> q2Done { false };
        y2k::steam::workshop::QueryResult q2Res;
        y2k::steam::workshop::queryUserPublished (1, [&] (y2k::steam::workshop::QueryResult r)
        {
            q2Res = std::move (r);
            q2Done.store (true, std::memory_order_release);
        });
        pumpUntil ([&] { return q2Done.load (std::memory_order_acquire); });
        expect (q2Res.ok && q2Res.items.size() == 1
                    && q2Res.items[0].title == "Adjusted Pending Desk v2"
                    && q2Res.items[0].description == "Updated description after tweak",
                "My Submissions shows revised title & description in-place with zero duplicate cards");

        // Step D: Verify backward-compatible fallback when server returns 404 on /resubmit
        {
            std::lock_guard<std::mutex> lk (mock.mtx);
            mock.forceResubmit404 = true;
        }
        std::atomic<bool> pub3Done { false };
        y2k::steam::workshop::PublishResult pub3Res;
        {
            y2k::steam::workshop::PublishRequest req;
            req.existingSubmissionCode = "SUB-AA11BB22";
            req.title = "Fallback Resubmitted Desk v3";
            req.description = "Fallback path works on un-upgraded server";
            req.tags = { "Full Setup" };
            req.contentFolder = contentDir.getFullPathName().toStdString();
            req.previewFile   = previewImgFile.getFullPathName().toStdString();
            y2k::steam::workshop::publishItem (req, [&] (y2k::steam::workshop::PublishResult r)
            {
                pub3Res = std::move (r);
                pub3Done.store (true, std::memory_order_release);
            });
        }
        pumpUntil ([&] { return pub3Done.load (std::memory_order_acquire); });
        expect (pub3Res.ok && pub3Res.errorMessage == "SUB-FF99EE88",
                "Legacy server 404 on /resubmit seamlessly falls back to POST /submissions and replaces old local code");

        // Step E: Withdraw pending submission cleanly via deleteItem
        std::atomic<bool> delDone { false };
        y2k::steam::workshop::ActionResult delRes;
        y2k::steam::workshop::deleteItem (pub3Res.itemId, [&] (y2k::steam::workshop::ActionResult r)
        {
            delRes = std::move (r);
            delDone.store (true, std::memory_order_release);
        });
        pumpUntil ([&] { return delDone.load (std::memory_order_acquire); });
        expect (delRes.ok && mock.withdrawCalls == 1, "Withdraw pending submission removes server & local draft cleanly");

        std::atomic<bool> q3Done { false };
        y2k::steam::workshop::QueryResult q3Res;
        y2k::steam::workshop::queryUserPublished (1, [&] (y2k::steam::workshop::QueryResult r)
        {
            q3Res = std::move (r);
            q3Done.store (true, std::memory_order_release);
        });
        pumpUntil ([&] { return q3Done.load (std::memory_order_acquire); });
        expect (q3Res.ok && q3Res.items.empty(), "My Submissions is empty after withdrawing pending preset");

        stopServer.store (true, std::memory_order_release);
        serverSock.close();
        if (serverThread.joinable())
            serverThread.join();

        y2k::workshop_web::shutdown();
        y2k::workshop_web::setCacheRootOverride ({});
        tmpRoot.deleteRecursively();
    }

    // 8) v3.7.0 P0/P1 Security & Integrity Regressions:
    //    - SSRF URL allowlist in isAllowedMediaUrl()
    //    - Persistent UUIDv4 voter_id.txt + duplicate vote ("voted":false) handling
    //    - SHA-256 package integrity rejection + getLastDownloadError() surfacing
    //    - Offline withdraw (status==0) preserves local edit_token in my_submissions.json
    //    - O(1) PNG bomb header rejection (30000x30000) before decoder allocation
    void testWorkshopSecurityAndIntegrityFixes()
    {
        // A) Cross-platform O(1) image-bomb header check (30000 x 30000 PNG IHDR)
        {
            const uint8_t bombPng[33] = {
                0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, // PNG sig
                0x00, 0x00, 0x00, 0x0D,                         // IHDR len = 13
                'I', 'H', 'D', 'R',
                0x00, 0x00, 0x75, 0x30,                         // width  = 30000
                0x00, 0x00, 0x75, 0x30,                         // height = 30000
                8, 6, 0, 0, 0,
                0, 0, 0, 0
            };
            const auto decoded = y2k::winwic::decodeMemorySafe (bombPng, sizeof (bombPng), 4096);
            expect (! decoded.isValid(), "P0-7 Image-bomb 30000x30000 PNG rejected O(1) before decode");
        }

       #if JUCE_MAC
        // A2) macOS WebP thumbnails (Workshop server serves RIFF/WEBP .webp previews;
        //     JUCE's ImageFileFormat cannot decode them, macOS uses ImageIO instead).
        {
            juce::Image src (juce::Image::ARGB, 64, 36, false, juce::SoftwareImageType {});
            for (int y = 0; y < 36; ++y)
                for (int x = 0; x < 64; ++x)
                    src.setPixelAt (x, y, x < 32 ? juce::Colour::fromRGB (0x20, 0x80, 0xE0)
                                                 : juce::Colour::fromRGB (0xE0, 0x40, 0x10));
            std::vector<uint8_t> webpBytes;
            const bool encoded = y2k::sharecard::encodeLosslessWebpVp8lBytes (src, webpBytes);
            const auto decodedWebp = encoded
                ? y2k::winwic::decodeMemorySafe (webpBytes.data(), webpBytes.size(), 4096)
                : juce::Image {};
            const auto cLeft  = decodedWebp.isValid() ? decodedWebp.getPixelAt (4, 4)  : juce::Colour {};
            const auto cRight = decodedWebp.isValid() ? decodedWebp.getPixelAt (48, 4) : juce::Colour {};
            const bool channelsOk =
                std::abs ((int) cLeft.getRed()   - 0x20) <= 2
                && std::abs ((int) cLeft.getGreen() - 0x80) <= 2
                && std::abs ((int) cLeft.getBlue()  - 0xE0) <= 2
                && std::abs ((int) cRight.getRed()   - 0xE0) <= 2
                && std::abs ((int) cRight.getGreen() - 0x40) <= 2
                && std::abs ((int) cRight.getBlue()  - 0x10) <= 2;
            expect (encoded && decodedWebp.isValid()
                    && decodedWebp.getWidth() == 64 && decodedWebp.getHeight() == 36 && channelsOk,
                    "macOS WebP thumbnail decode via ImageIO (valid, 64x36, RGB channel order preserved)");
        }
       #endif

        // B) SSRF allowlist
        {
            y2k::workshop_web::setBaseUrl ("https://iisaacbeats.cn");
            expect (y2k::workshop_web::isAllowedMediaUrl ("https://iisaacbeats.cn/api/workshop/items/W1/package"),
                    "P0-7 Allows official https://iisaacbeats.cn API URL");
            expect (y2k::workshop_web::isAllowedMediaUrl ("https://steamuserimages-a.akamaihd.net/ugc/123/preview.jpg"),
                    "P0-7 Allows official Steam CDN thumbnail URL");
            expect (! y2k::workshop_web::isAllowedMediaUrl ("http://169.254.169.254/latest/meta-data/"),
                    "P0-7 Blocks AWS metadata SSRF IP URL");
            expect (! y2k::workshop_web::isAllowedMediaUrl ("https://evil.example/payload.zip"),
                    "P0-7 Blocks untrusted external HTTPS origin");
            expect (! y2k::workshop_web::isAllowedMediaUrl ("https://iisaacbeats.cn@evil.example/x.png"),
                    "P0-7 Blocks userinfo authority spoof URL");
            expect (! y2k::workshop_web::isAllowedMediaUrl ("file:///etc/passwd"),
                    "P0-7 Blocks file:// scheme URL");
        }

        // C) Local HTTP server verifying persistent UUIDv4 voter_id, SHA-256 mismatch rejection & offline withdraw preservation
        juce::StreamingSocket serverSock;
        int port = 0;
        for (int candidate = 46610; candidate < 46690; ++candidate)
        {
            if (serverSock.createListener (candidate, "127.0.0.1"))
            {
                port = candidate;
                break;
            }
        }
        expect (port > 0, "Security test local loopback server bound");
        if (port <= 0)
            return;

        struct SecMock
        {
            std::mutex mtx;
            juce::StringArray seenVoterIds;
            int voteCalls = 0;
        } mock;

        std::atomic<bool> stopServer { false };
        std::thread serverThread ([&]()
        {
            while (! stopServer.load (std::memory_order_acquire))
            {
                if (serverSock.waitUntilReady (true, 50) <= 0)
                    continue;
                std::unique_ptr<juce::StreamingSocket> client (serverSock.waitForNextConnection());
                if (client == nullptr)
                    continue;

                std::string rawBytes;
                char buf[4096];
                int contentLen = -1;
                size_t headerEndPos = std::string::npos;
                const auto deadline = juce::Time::getMillisecondCounter() + 2000;
                while (juce::Time::getMillisecondCounter() < deadline)
                {
                    const int ready = client->waitUntilReady (true, 40);
                    if (ready <= 0)
                    {
                        if (ready < 0) break;
                        continue;
                    }
                    const int n = client->read (buf, (int) sizeof (buf), false);
                    if (n <= 0) break;
                    rawBytes.append (buf, (size_t) n);
                    if (headerEndPos == std::string::npos)
                    {
                        headerEndPos = rawBytes.find ("\r\n\r\n");
                        if (headerEndPos != std::string::npos)
                        {
                            const juce::String hdrs = juce::String::fromUTF8 (rawBytes.data(), (int) headerEndPos);
                            const int clIdx = hdrs.indexOfIgnoreCase ("Content-Length:");
                            contentLen = (clIdx >= 0)
                                ? hdrs.substring (clIdx + 15).upToFirstOccurrenceOf ("\r\n", false, false).trim().getIntValue()
                                : 0;
                        }
                    }
                    if (headerEndPos != std::string::npos
                        && rawBytes.size() >= headerEndPos + 4 + (size_t) juce::jmax (0, contentLen))
                        break;
                }

                const juce::String rawReq = juce::String::fromUTF8 (rawBytes.data(), (int) rawBytes.size());
                const auto firstLine = rawReq.upToFirstOccurrenceOf ("\r\n", false, false);
                const auto method = firstLine.upToFirstOccurrenceOf (" ", false, false);
                const auto path = firstLine.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);
                const auto bodyText = (headerEndPos != std::string::npos)
                                          ? juce::String::fromUTF8 (rawBytes.data() + headerEndPos + 4,
                                                                    (int) (rawBytes.size() - (headerEndPos + 4)))
                                          : juce::String {};
                const auto bodyJson = juce::JSON::parse (bodyText);

                int respCode = 404;
                juce::String contentType = "application/json";
                std::string respBytes = "{\"ok\":false,\"error\":\"Not found\"}";

                {
                    std::lock_guard<std::mutex> lk (mock.mtx);
                    if (method == "POST" && path == "/api/workshop/items/W77/vote")
                    {
                        ++mock.voteCalls;
                        mock.seenVoterIds.add (bodyJson.getProperty ("voter_id", "").toString());
                        respCode = 200;
                        respBytes = (mock.voteCalls == 1)
                                        ? "{\"ok\":true,\"voted\":true,\"votes_up\":1}"
                                        : "{\"ok\":true,\"voted\":false,\"votes_up\":1}";
                    }
                    else if (method == "GET" && path == "/api/workshop/items/W77")
                    {
                        respCode = 200;
                        respBytes = "{\"ok\":true,\"item\":{\"code_id\":\"W77\",\"title\":\"Tampered Zip\",\"kind\":\"full\","
                                    "\"package_url\":\"/api/workshop/items/W77/package\","
                                    "\"package_sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\"}}";
                    }
                    else if (method == "GET" && path == "/api/workshop/items/W77/package")
                    {
                        respCode = 200;
                        contentType = "application/zip";
                        respBytes = "PK\x03\x04TAMPERED_DATA";
                    }
                }

                const juce::String hdr = "HTTP/1.1 " + juce::String (respCode) + " OK\r\n"
                                       + "Content-Type: " + contentType + "\r\n"
                                       + "Content-Length: " + juce::String ((int) respBytes.size()) + "\r\n"
                                       + "Connection: close\r\n\r\n";
                client->write (hdr.toRawUTF8(), (int) hdr.getNumBytesAsUTF8());
                client->write (respBytes.data(), (int) respBytes.size());
                client->close();
            }
        });

        const auto tmpRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2k_sec_integrity_test_" + juce::String (juce::Random::getSystemRandom().nextInt (999999)));
        tmpRoot.createDirectory();
        const auto cacheDir = tmpRoot.getChildFile ("cache");
        cacheDir.createDirectory();

        y2k::workshop_web::setCacheRootOverride (cacheDir);
        y2k::workshop_web::setBaseUrl ("http://127.0.0.1:" + juce::String (port));
        y2k::workshop_web::ensureRegistered();
        y2k::steam::workshop::setActiveSource (y2k::steam::workshop::ActiveSource::communityWeb);

        auto pumpUntil = [] (std::function<bool()> pred, uint32_t timeoutMs = 5000)
        {
            const auto dl = juce::Time::getMillisecondCounter() + timeoutMs;
            while (! pred() && juce::Time::getMillisecondCounter() < dl)
            {
               #if JUCE_WINDOWS
                MSG msg {};
                bool any = false;
                while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    any = true;
                    TranslateMessage (&msg);
                    DispatchMessageW (&msg);
                }
                if (! any) juce::Thread::sleep (5);
               #else
                juce::Thread::sleep (10);
               #endif
            }
        };

        const auto itemId = y2k::steam::workshop::encodeCommunityItemId (false, 77);

        // Vote #1 -> ok=true; Vote #2 -> server returns voted=false -> ok=false ("Already upvoted.") with identical UUIDv4 voter_id
        std::atomic<bool> v1Done { false }, v2Done { false };
        y2k::steam::workshop::ActionResult v1Res, v2Res;
        y2k::steam::workshop::voteUp (itemId, true, [&] (y2k::steam::workshop::ActionResult r) { v1Res = std::move (r); v1Done = true; });
        pumpUntil ([&] { return v1Done.load(); });
        y2k::steam::workshop::voteUp (itemId, true, [&] (y2k::steam::workshop::ActionResult r) { v2Res = std::move (r); v2Done = true; });
        pumpUntil ([&] { return v2Done.load(); });

        {
            std::lock_guard<std::mutex> lk (mock.mtx);
            expect (v1Res.ok && ! v2Res.ok && v2Res.errorMessage == "Already upvoted.",
                    "P0-4 Vote #1 succeeds and duplicate Vote #2 cleanly reports 'Already upvoted.'");
            expect (mock.seenVoterIds.size() == 2
                        && mock.seenVoterIds[0].startsWith ("app-")
                        && mock.seenVoterIds[0].length() == 40
                        && mock.seenVoterIds[0] == mock.seenVoterIds[1],
                    "P0-4 Persistent random UUIDv4 voter_id reused across votes (zero device PII)");
        }

        // Tampered ZIP with wrong SHA-256 -> download MUST fail and record getLastDownloadError(itemId)
        y2k::steam::workshop::requestDownload (itemId, true);
        pumpUntil ([&] { return ! y2k::steam::workshop::getLocalItemState (itemId).downloading
                             && y2k::workshop_web::getLastDownloadError (itemId).isNotEmpty(); });
        const auto shaErr = y2k::workshop_web::getLastDownloadError (itemId);
        expect (shaErr.containsIgnoreCase ("SHA-256")
                    && ! y2k::steam::workshop::getLocalItemState (itemId).installed,
                "P0-7 + P1-3 Tampered ZIP fails SHA-256 check and surfaces download error: " + shaErr);

        // Offline withdraw (server stopped -> status == 0) MUST fail & preserve my_submissions.json edit_token!
        stopServer.store (true, std::memory_order_release);
        serverSock.close();
        if (serverThread.joinable())
            serverThread.join();

        const auto mySubFile = cacheDir.getChildFile ("my_submissions.json");
        mySubFile.replaceWithText ("[{\"sub_code\":\"SUB-OFFLINE1\",\"title\":\"Keep Me\",\"edit_token\":\"tok-preserve-123\"}]");
        const auto offSubId = y2k::steam::workshop::encodeCommunitySubmissionId ("SUB-OFFLINE1");
        std::atomic<bool> offDelDone { false };
        y2k::steam::workshop::ActionResult offDelRes;
        y2k::steam::workshop::deleteItem (offSubId, [&] (y2k::steam::workshop::ActionResult r)
        {
            offDelRes = std::move (r);
            offDelDone = true;
        });
        pumpUntil ([&] { return offDelDone.load(); });
        expect (! offDelRes.ok && mySubFile.loadFileAsString().contains ("tok-preserve-123"),
                "P2-1 Offline withdraw failure (status==0) preserves local submission & edit_token");

        y2k::workshop_web::shutdown();
        y2k::workshop_web::setCacheRootOverride ({});
        tmpRoot.deleteRecursively();
    }

    // 9) Regression test for FloatingModuleWindow teardown UAF (v3.7.0 non-Steam Workshop crash
    //    at juce::Component::removeMouseListener 0x325026) & non-blocking /apply telemetry:
    //    - Applying a Workshop preset (like "Welcome to iisaac Sound Dept. Store" with floating
    //      winamp_player + floating utility Notes + Perler sticker) while floating windows are open
    //      calls closeAllFloatingWindowsForLayoutSwap() -> MUST destroy FloatingModuleWindow BEFORE
    //      deleting ModulePanel so ~FloatingModuleWindow never dereferences a freed module_.
    //    - Reverting Workshop preset & destroying Editor with live always-floating Winamp/VirtuPet
    //      MUST likewise destroy FloatingModuleWindow BEFORE deleting ModulePanel (zero UAF).
    //    - Community Workshop download MUST notify UI immediately after ZIP unpack without
    //      blocking on the fire-and-forget /apply counter HTTP POST.
    void testFloatingWindowWorkshopApplyAndExitNoUaf()
    {
        auto makeDeptStoreLikePkg = [] (const juce::String& title, const juce::File& stickerDir)
        {
            y2k::preset::PresetPackage pkg;
            pkg.kind       = y2k::preset::PresetKind::fullSetup;
            pkg.title      = title;
            pkg.refCanvasW = 1280;
            pkg.refCanvasH = 720;
            pkg.sourceDir  = stickerDir;

            pkg.theme.present   = true;
            pkg.theme.isCustom  = false;
            pkg.theme.themeId   = (int) PinkXP::ThemeId::blackPink;
            pkg.theme.skinId    = (int) PinkXP::SkinId::pinkXP;
            pkg.theme.themeName = "Black Pink";

            pkg.layoutTree = juce::ValueTree ("PBEQ_Layout");
            auto addDocked = [&] (const char* type, int id, int x, int y, int w, int h)
            {
                juce::ValueTree m ("Module");
                m.setProperty ("type", type, nullptr);
                m.setProperty ("id",   id,   nullptr);
                m.setProperty ("x",    x,    nullptr);
                m.setProperty ("y",    y,    nullptr);
                m.setProperty ("w",    w,    nullptr);
                m.setProperty ("h",    h,    nullptr);
                pkg.layoutTree.appendChild (m, nullptr);
            };
            addDocked ("visual_stage",  1,   0,   0, 320, 240);
            addDocked ("spectrum",      2, 320,   0, 360, 240);
            addDocked ("stereo_field",  3,   0, 240, 320, 220);
            addDocked ("spectrogram3d", 4, 320, 240, 360, 220);
            addDocked ("waveform",      5, 680,   0, 300, 240);

            if (stickerDir.getChildFile ("stickers/sticker_0.png").existsAsFile())
            {
                juce::ValueTree p ("Perler");
                p.setProperty ("relPath",  "stickers/sticker_0.png", nullptr);
                p.setProperty ("x",        40,  nullptr);
                p.setProperty ("y",        40,  nullptr);
                p.setProperty ("cellsW",   32,  nullptr);
                p.setProperty ("cellsH",   32,  nullptr);
                p.setProperty ("cellSize", 2,   nullptr);
                pkg.layoutTree.appendChild (p, nullptr);
            }

            pkg.floatingTree = juce::ValueTree ("PBEQ_FloatingModules");
            {
                juce::ValueTree f1 ("Module");
                f1.setProperty ("floating",     1,               nullptr);
                f1.setProperty ("manualDetach", 1,               nullptr);
                f1.setProperty ("type",         "winamp_player", nullptr);
                f1.setProperty ("id",           "f1",            nullptr);
                f1.setProperty ("x",            80,              nullptr);
                f1.setProperty ("y",            80,              nullptr);
                f1.setProperty ("w",            275,             nullptr);
                f1.setProperty ("h",            116,             nullptr);
                f1.setProperty ("sw",           275,             nullptr);
                f1.setProperty ("sh",           116,             nullptr);
                f1.setProperty ("relScreenX",   0.15,            nullptr);
                f1.setProperty ("relScreenY",   0.15,            nullptr);
                pkg.floatingTree.appendChild (f1, nullptr);
            }
            {
                juce::ValueTree f2 ("Module");
                f2.setProperty ("floating",     1,         nullptr);
                f2.setProperty ("manualDetach", 1,         nullptr);
                f2.setProperty ("type",         "utility", nullptr);
                f2.setProperty ("id",           "f2",      nullptr);
                f2.setProperty ("x",            420,       nullptr);
                f2.setProperty ("y",            120,       nullptr);
                f2.setProperty ("w",            304,       nullptr);
                f2.setProperty ("h",            240,       nullptr);
                f2.setProperty ("sw",           304,       nullptr);
                f2.setProperty ("sh",           240,       nullptr);
                f2.setProperty ("relScreenX",   0.45,      nullptr);
                f2.setProperty ("relScreenY",   0.20,      nullptr);
                juce::ValueTree st ("state");
                st.setProperty ("tool", 6, nullptr);
                f2.appendChild (st, nullptr);
                pkg.floatingTree.appendChild (f2, nullptr);
            }
            return pkg;
        };

        const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_float_uaf_reg_"
                                               + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));
        tmpDir.deleteRecursively();
        tmpDir.getChildFile ("stickers").createDirectory();
        {
            juce::Image img (juce::Image::ARGB, 16, 16, true, juce::SoftwareImageType {});
            img.clear (img.getBounds(), juce::Colours::hotpink);
            if (auto os = tmpDir.getChildFile ("stickers/sticker_0.png").createOutputStream())
            {
                juce::PNGImageFormat png;
                png.writeImageToStream (img, *os);
            }
        }

        // Part A: Standalone Editor live floating window creation -> Workshop swap -> Revert -> Editor destroy
        for (int cycle = 0; cycle < 2; ++cycle)
        {
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
            Y2KmeterAudioProcessor processor;
            auto editor = std::unique_ptr<Y2KmeterAudioProcessorEditor> (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (processor.createEditor()));
            juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);

            expect (editor != nullptr, "Floating UAF test created Standalone editor (cycle " + juce::String (cycle) + ")");
            if (editor == nullptr)
                break;

            editor->setBounds (0, 0, 1280, 720);
            editor->resized();

            const auto pkgA = makeDeptStoreLikePkg ("Welcome to iisaac Sound Dept. Store", tmpDir);
            const auto pkgB = makeDeptStoreLikePkg ("Welcome to iisaac Sound Dept. Store v2", tmpDir);
            y2k::preset::ApplyOptions opts;
            opts.allowWindowResize = false;

            juce::String err;
            expect (editor->applyWorkshopPresetPackage (pkgA, err, opts),
                    "Apply #1 (floating winamp + utility + sticker) ok: " + err);
            expect (editor->getFloatingWindowCount() == 2 && editor->hasFloatingWinampWindow(),
                    "Apply #1 created 2 live floating windows including always-floating Winamp");

            // Apply #2 while both floating windows are live -> triggers closeAllFloatingWindowsForLayoutSwap()
            err.clear();
            expect (editor->applyWorkshopPresetPackage (pkgB, err, opts),
                    "Apply #2 over live floating windows completes without UAF: " + err);
            expect (editor->getFloatingWindowCount() == 2 && editor->hasFloatingWinampWindow(),
                    "Apply #2 replaced both floating windows cleanly");

            // Revert pre-apply snapshot -> triggers closeAllFloatingWindowsForLayoutSwap() again
            expect (editor->revertWorkshopPreApplySnapshot(),
                    "Revert Workshop preset cleanly tears down live floating windows without UAF");

            // Re-apply pkgA and destroy editor directly while always-floating Winamp + utility are open
            // -> exercises ~Y2KmeterAudioProcessorEditor() floating teardown path!
            err.clear();
            expect (editor->applyWorkshopPresetPackage (pkgA, err, opts),
                    "Apply #3 re-creates live floating windows before Editor teardown: " + err);
            expect (editor->getFloatingWindowCount() == 2, "2 live floating windows active before ~Editor");

            editor.reset();
        }

        // Part B: Verify webRequestDownload notifies UI immediately without blocking on slow /apply POST
        {
            juce::StreamingSocket serverSock;
            int port = 0;
            for (int candidate = 46710; candidate < 46790; ++candidate)
            {
                if (serverSock.createListener (candidate, "127.0.0.1"))
                {
                    port = candidate;
                    break;
                }
            }
            expect (port > 0, "Non-blocking /apply latency test bound loopback server");
            if (port > 0)
            {
                const auto pkgSrcDir = tmpDir.getChildFile ("pkg_src");
                auto samplePkg = makeRichSamplePackage();
                juce::String pErr;
                expect (y2k::preset::writePackageToDirectory (samplePkg, pkgSrcDir, pErr), "write sample pkg for download test");
                juce::MemoryBlock zipBytes;
                expect (y2k::preset::packPackageDirectoryToZip (pkgSrcDir, zipBytes, pErr), "pack sample zip for download test");

                std::atomic<bool> stopSrv { false };
                std::atomic<bool> applyPostReceived { false };
                std::thread srvThread ([&]()
                {
                    while (! stopSrv.load (std::memory_order_acquire))
                    {
                        if (serverSock.waitUntilReady (true, 40) <= 0)
                            continue;
                        std::unique_ptr<juce::StreamingSocket> cli (serverSock.waitForNextConnection());
                        if (cli == nullptr)
                            continue;
                        char buf[4096];
                        std::string raw;
                        if (cli->waitUntilReady (true, 1000) > 0)
                        {
                            const int n = cli->read (buf, (int) sizeof (buf), false);
                            if (n > 0)
                                raw.append (buf, (size_t) n);
                        }
                        const auto reqStr = juce::String::fromUTF8 (raw.data(), (int) raw.size());
                        const auto first = reqStr.upToFirstOccurrenceOf ("\r\n", false, false);
                        const auto path  = first.fromFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (" ", false, false);

                        if (path.startsWith ("/api/workshop/items/W78/apply"))
                        {
                            applyPostReceived.store (true, std::memory_order_release);
                            // Simulate slow telemetry endpoint (900ms) while client should already have notified UI
                            for (int k = 0; k < 18 && ! stopSrv.load (std::memory_order_acquire); ++k)
                                juce::Thread::sleep (50);
                            const std::string body = "{\"ok\":true}";
                            const std::string hdr  = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                                                   + std::to_string (body.size()) + "\r\n\r\n" + body;
                            cli->write (hdr.data(), (int) hdr.size());
                        }
                        else if (path.startsWith ("/api/workshop/items/W78/package"))
                        {
                            const std::string hdr = "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nConnection: close\r\nContent-Length: "
                                                  + std::to_string (zipBytes.getSize()) + "\r\n\r\n";
                            cli->write (hdr.data(), (int) hdr.size());
                            cli->write (zipBytes.getData(), (int) zipBytes.getSize());
                        }
                        else if (path.startsWith ("/api/workshop/items/W78"))
                        {
                            const std::string body = "{\"ok\":true,\"item\":{\"code_id\":\"W78\",\"title\":\"Fast Sub&Apply\",\"kind\":\"full\",\"package_url\":\"/api/workshop/items/W78/package\"}}";
                            const std::string hdr  = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                                                   + std::to_string (body.size()) + "\r\n\r\n" + body;
                            cli->write (hdr.data(), (int) hdr.size());
                        }
                        else
                        {
                            const std::string hdr = "HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
                            cli->write (hdr.data(), (int) hdr.size());
                        }
                    }
                });

                const auto dlCache = tmpDir.getChildFile ("web_cache");
                y2k::workshop_web::shutdown();
                y2k::workshop_web::setCacheRootOverride (dlCache);
                y2k::workshop_web::setBaseUrl ("http://127.0.0.1:" + juce::String (port));
                y2k::workshop_web::ensureRegistered();
                y2k::steam::workshop::setActiveSource (y2k::steam::workshop::ActiveSource::communityWeb);

                const auto w78Id = y2k::steam::workshop::encodeCommunityItemId (false, 78);
                std::atomic<bool> notified { false };
                const int tok = y2k::steam::workshop::addItemsChangedListener ([&] (y2k::steam::workshop::ItemId id)
                {
                    if (id == w78Id)
                        notified.store (true, std::memory_order_release);
                });

                const auto t0 = juce::Time::getMillisecondCounter();
                y2k::steam::workshop::subscribe (w78Id, nullptr);
                const auto deadline = t0 + 5000;
                while (! notified.load (std::memory_order_acquire) && juce::Time::getMillisecondCounter() < deadline)
                {
                   #if JUCE_WINDOWS
                    MSG msg {};
                    while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
                    {
                        TranslateMessage (&msg);
                        DispatchMessageW (&msg);
                    }
                   #endif
                    juce::Thread::sleep (5);
                }
                const auto elapsedMs = juce::Time::getMillisecondCounter() - t0;
                y2k::steam::workshop::removeItemsChangedListener (tok);

                const auto st = y2k::steam::workshop::getLocalItemState (w78Id);
                expect (notified.load (std::memory_order_acquire) && st.installed && ! st.downloading,
                        "Sub & Apply unpacked and notified UI cleanly");
                expect (elapsedMs < 700,
                        "UI notified before 900ms slow /apply telemetry finished (elapsed=" + juce::String ((int) elapsedMs) + "ms)");

                stopSrv.store (true, std::memory_order_release);
                y2k::workshop_web::shutdown();
                serverSock.close();
                if (srvThread.joinable())
                    srvThread.join();
                y2k::workshop_web::setCacheRootOverride ({});
            }
        }

        tmpDir.deleteRecursively();
    }

    // 10) VST3 / AU Plugin Host Isolation Regression:
    //     All standalone/app-level creation & sharing features (Export Video, Desk Share Card,
    //     Copy/Import Desk Short Code, Clipboard Auto-Detect, Community/Steam Workshop,
    //     OBS Guide, Quick Setup Wizard, Audio File Drop -> Export Video, Recorder Export MV,
    //     and Ctrl+Shift+S Share Card shortcut) MUST be completely hidden & blocked in VST3/AU!
    void testPluginHostBlocksAllAppLevelFeatures()
    {
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_VST3);
        Y2KmeterAudioProcessor processor;
        auto editor = std::unique_ptr<Y2KmeterAudioProcessorEditor> (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (processor.createEditor()));
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);

        expect (editor != nullptr && editor->isPluginHostMode(), "VST3 editor constructed in plugin host mode");
        if (editor == nullptr)
            return;

        editor->setBounds (0, 0, 960, 620);
        editor->resized();
        auto* ws = editor->getWorkspace();
        expect (ws != nullptr, "VST3 editor has workspace");
        if (ws == nullptr)
            return;

        // 1) All app-level workspace callbacks must be unwired (null) in VST3
        expect (ws->onOpenExportVideoClicked == nullptr
                    && ws->onOpenShareCardClicked == nullptr
                    && ws->onCopyDeskShortCodeClicked == nullptr
                    && ws->onPasteDeskShortCodeClicked == nullptr
                    && ws->onApplyShortCodeBannerClicked == nullptr
                    && ws->onOpenObsGuideClicked == nullptr
                    && ws->onOnboardingWizardClicked == nullptr
                    && ws->onWorkshopClicked == nullptr
                    && ws->onWorkshopPublishClicked == nullptr
                    && ws->onPaletteWorkshopClicked == nullptr
                    && ws->onAudioFilesDropped == nullptr
                    && ws->canHandleDroppedAudioFile == nullptr,
                "VST3 unwires all app-level Export Video / Share Card / Short Code / Workshop / OBS / Wizard / AudioDrop callbacks");

        // 2) Preset dropdown in VST3 exposes ONLY Save/Load local presets (zero app-level actions or built-in layout groups)
        const auto acc = ws->buildPresetAccordionState();
        bool hasSaveLocal = false, hasLoadLocal = false, hasBlockedUtility = false;
        for (const auto& u : acc.utilityItems)
        {
            if (u.icon == y2k::ui::PresetAccordionIcon::saveLocal)      hasSaveLocal = true;
            else if (u.icon == y2k::ui::PresetAccordionIcon::loadLocal) hasLoadLocal = true;
            else if (u.icon == y2k::ui::PresetAccordionIcon::exportVideo
                     || u.icon == y2k::ui::PresetAccordionIcon::shareCard
                     || u.icon == y2k::ui::PresetAccordionIcon::copyCode
                     || u.icon == y2k::ui::PresetAccordionIcon::pasteCode
                     || u.icon == y2k::ui::PresetAccordionIcon::workshopShare
                     || u.icon == y2k::ui::PresetAccordionIcon::workshopDownload
                     || u.icon == y2k::ui::PresetAccordionIcon::obsGuide
                     || u.icon == y2k::ui::PresetAccordionIcon::quickWizard)
            {
                hasBlockedUtility = true;
            }
        }
        expect (hasSaveLocal && hasLoadLocal && ! hasBlockedUtility && acc.groups.empty(),
                "VST3 preset menu keeps Save/Load Local Preset and strips all app-level actions");

        // 3) The host owns output. No standalone sharing action in the compact footer.
        editor->setBounds (0, 0, 520, 480);
        editor->resized();
        expect (ws->getShareTriggerBounds().isEmpty() && ws->buildFooterMenu (true, true).getNumItems() == 0,
                "VST3 footer omits Share and Workshop");

        // 4) Pure-Meter Hide context menu in VST3 must NOT include Export Video (5), Workshop (6), Always on Top (2), or Close (3)
        {
            const auto pmMenu = editor->buildPureMeterContextMenu (ws->getModule (0));
            bool hasExit = false, hasBlockedItem = false;
            juce::PopupMenu::MenuItemIterator it (pmMenu, true);
            while (it.next())
            {
                const int id = it.getItem().itemID;
                if (id == 1) hasExit = true;
                if (id == 2 || id == 3 || id == 5 || id == 6) hasBlockedItem = true;
            }
            expect (hasExit && ! hasBlockedItem,
                    "VST3 Pure-Meter context menu shows Exit Hide only (no Export Video / Workshop / Always on Top / Close)");
        }

        // 5) Ctrl+Shift+S / Cmd+Shift+S must NOT hijack DAW Save As or open Share Card in VST3
        {
           #if JUCE_MAC
            const juce::KeyPress shareKey ('S', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0);
           #else
            const juce::KeyPress shareKey ('S', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier, 0);
           #endif
            const bool stolen = editor->keyPressed (shareKey);
            expect (! stolen && ! editor->isShareCardDialogOpen(),
                    "VST3 does not intercept Ctrl/Cmd+Shift+S or open Share Card dialog");
        }

        // 6) Direct defense-in-depth calls to app-level entry points must cleanly no-op in VST3
        {
            editor->openExportVideoDialog();
            editor->openShareCardDialog();
            editor->openObsGuideDialog();
            editor->openOnboardingWizard();
            editor->openShortCodeInputDialog();
            const auto copied = editor->copyCurrentDeskShortCode (false);
            const auto enc = y2k::preset::encodeDeskShortCode (makeRichSamplePackage());
            const bool detected = editor->checkClipboardForDeskShortCode (enc.code);
            juce::String err;
            const bool applied = editor->applyDeskShortCodeText (enc.code, &err);
            expect (! editor->isExportVideoDialogOpen()
                        && ! editor->isShareCardDialogOpen()
                        && ! editor->isObsGuideDialogOpen()
                        && ! editor->isOnboardingActive()
                        && copied.isEmpty()
                        && ! detected
                        && ! applied
                        && ! ws->isShortCodeImportBannerVisible(),
                    "VST3 entry-point guards block Export Video, Share Card, OBS, Onboarding, and Desk Short Codes");
        }

        // 7) RecorderModule in VST3 hides Export MV button even when a saved WAV exists
        {
            auto* recPanel = ws->addModuleByType (ModuleType::recorder);
            auto* rec = dynamic_cast<RecorderModule*> (recPanel);
            expect (rec != nullptr, "VST3 can still instantiate RecorderModule for local audio capture");
            if (rec != nullptr)
            {
                const auto dummyWav = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                          .getChildFile ("y2k_vst3_rec_dummy.wav");
                dummyWav.replaceWithText ("RIFF");
                rec->setBounds (16, 16, 260, 220);
                rec->setLastSavedAudioFileForTest (dummyWav);
                expect (! rec->isExportMvEnabled() && ! rec->isExportMvButtonVisibleForTest(),
                        "VST3 RecorderModule disables and hides Export MV button");
                dummyWav.deleteFile();
            }
        }

        editor.reset();
    }
} // namespace

int main()
{
   #if JUCE_WINDOWS
    _putenv_s ("Y2KM_TEST_MODE", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
   #endif
    juce::ScopedJuceInitialiser_GUI juceInit;

    testShortCodeCodecAndExtraction();
    testDeviceModuleSharing();
    testPlotOrientationSharing();
    testVuShortCode();
    testFloatingThemeStyles();
    testZipPackUnpackAndSecurity();
    testDualSourceFacadeIsolation();
    testRealWebWorkshopBackendNoDeadlockAndLifecycle();
    testCommunityPendingSubmissionAndResubmitFlow();
    testWorkshopSecurityAndIntegrityFixes();
    testFloatingWindowWorkshopApplyAndExitNoUaf();
    testPluginHostBlocksAllAppLevelFeatures();
    testCommunityWorkshopI18nAndZeroSteamLeak();
    testLiveEditorShortCodeFlowAndOffscreenShots();

    if (gFailures > 0)
    {
        std::cerr << "FAILED: " << gFailures << " assertion(s) failed.\n";
        return 1;
    }
    std::cout << "PASS: All Desk Short Code & Cross-Platform Workshop tests passed!\n";
    return 0;
}
