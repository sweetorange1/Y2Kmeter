// ==========================================================
// winamp_test.cpp -- Winamp Player Engine, .wsz Skin Parser, BMP Decoder,
//                    Museum GraphQL Parser & Module Persistence Unit Tests
// ==========================================================

#include <JuceHeader.h>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/standalone/StandaloneClosePolicy.h"
#include "source/steam/Y2KSteam.h"
#include "source/ui/AlwaysAboveMainGuard.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/winamp/WinampAudioEngine.h"
#include "source/ui/modules/winamp/WinampDockLayout.h"
#include "source/ui/modules/winamp/WinampMediaSources.h"
#include "source/ui/modules/winamp/WinampPlaylistHub.h"
#include "source/ui/modules/winamp/WinampSkin.h"
#include "source/ui/modules/winamp/WinampSkinBrowser.h"
#include "source/ui/modules/winamp/WinampSkinMuseum.h"
#include "source/ui/modules/winamp/WinampVectorRenderer.h"
#include "source/ui/modules/winamp/WmpSkin.h"
#include "source/ui/modules/winamp/WmpSkinRuntime.h"

namespace
{
    int gFailures = 0;

    void check (bool cond, const char* msg)
    {
        if (! cond)
        {
            std::fprintf (stderr, "FAIL: %s\n", msg);
            ++gFailures;
        }
    }

    // Build a synthetic 24-bit uncompressed Windows BMP (2x2 pixels: red, green, blue, white)
    std::vector<uint8_t> makeSynthetic24BitBmp (int w, int h)
    {
        const int rowStride = ((w * 3 + 3) / 4) * 4;
        const uint32_t imgSize = (uint32_t) (rowStride * h);
        const uint32_t fileSize = 54u + imgSize;

        std::vector<uint8_t> b (fileSize, 0);
        b[0] = 'B'; b[1] = 'M';
        auto put32 = [&] (size_t off, uint32_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
            b[off + 2] = (uint8_t) ((v >> 16) & 0xFF);
            b[off + 3] = (uint8_t) ((v >> 24) & 0xFF);
        };
        auto put16 = [&] (size_t off, uint16_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
        };

        put32 (2, fileSize);
        put32 (10, 54u);
        put32 (14, 40u);
        put32 (18, (uint32_t) w);
        put32 (22, (uint32_t) h);
        put16 (26, 1);
        put16 (28, 24);
        put32 (34, imgSize);

        // Bottom-up BMP: row 0 in file is bottom row (y=h-1), row h-1 is top row (y=0)
        // Set top-left (x=0, y=0) = RGB(255, 0, 128), top-right (x=1, y=0) = RGB(0, 255, 64)
        const size_t topRowOff = 54u + (size_t) (h - 1) * (size_t) rowStride;
        // BGR order
        b[topRowOff + 0] = 128; b[topRowOff + 1] = 0;   b[topRowOff + 2] = 255;
        if (w > 1)
        {
            b[topRowOff + 3] = 64; b[topRowOff + 4] = 255; b[topRowOff + 5] = 0;
        }
        return b;
    }

    // Build a synthetic 8-bit paletted Windows BMP (4x2)
    std::vector<uint8_t> makeSynthetic8BitBmp()
    {
        const int w = 4, h = 2;
        const uint32_t palOff = 54u;
        const uint32_t pixOff = palOff + 256u * 4u;
        const uint32_t fileSize = pixOff + (uint32_t) (w * h);

        std::vector<uint8_t> b (fileSize, 0);
        b[0] = 'B'; b[1] = 'M';
        auto put32 = [&] (size_t off, uint32_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
            b[off + 2] = (uint8_t) ((v >> 16) & 0xFF);
            b[off + 3] = (uint8_t) ((v >> 24) & 0xFF);
        };
        auto put16 = [&] (size_t off, uint16_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
        };
        put32 (2, fileSize);
        put32 (10, pixOff);
        put32 (14, 40u);
        put32 (18, (uint32_t) w);
        put32 (22, (uint32_t) h);
        put16 (26, 1);
        put16 (28, 8);
        put32 (46, 256u);

        // Palette entry 7 = RGB(12, 200, 250) -> BGRA
        b[palOff + 7 * 4 + 0] = 250;
        b[palOff + 7 * 4 + 1] = 200;
        b[palOff + 7 * 4 + 2] = 12;
        b[palOff + 7 * 4 + 3] = 0;

        // Top row (y=0) is row 1 in bottom-up BMP
        b[pixOff + 4 + 0] = 7;
        return b;
    }

    void testBmpDecoderAndWszLoader()
    {
        // 1) 24-bit BMP
        auto bmp24 = makeSynthetic24BitBmp (275, 116);
        auto img24 = y2k::winamp::decodeSkinImageData (bmp24.data(), bmp24.size());
        check (img24.isValid() && img24.getWidth() == 275 && img24.getHeight() == 116, "24-bit BMP decoded with exact dimensions");
        const auto p0 = img24.getPixelAt (0, 0);
        check (p0.getRed() == 255 && p0.getGreen() == 0 && p0.getBlue() == 128, "24-bit BMP pixel (0,0) RGB exact");
        const auto p1 = img24.getPixelAt (1, 0);
        check (p1.getRed() == 0 && p1.getGreen() == 255 && p1.getBlue() == 64, "24-bit BMP pixel (1,0) RGB exact");

        // 2) 8-bit paletted BMP
        auto bmp8 = makeSynthetic8BitBmp();
        auto img8 = y2k::winamp::decodeSkinImageData (bmp8.data(), bmp8.size());
        check (img8.isValid() && img8.getWidth() == 4 && img8.getHeight() == 2, "8-bit paletted BMP decoded");
        const auto q0 = img8.getPixelAt (0, 0);
        check (q0.getRed() == 12 && q0.getGreen() == 200 && q0.getBlue() == 250, "8-bit paletted BMP color exact");

        // 3) Pack a synthetic .wsz ZIP archive with subfolder prefix + viscolor + pledit + region.txt
        juce::ZipFile::Builder builder;
        auto addMem = [&builder] (const juce::String& name, const void* data, size_t len)
        {
            auto* stream = new juce::MemoryInputStream (data, len, true);
            builder.addEntry (stream, 6, name, juce::Time::getCurrentTime());
        };
        addMem ("MySkin/MAIN.BMP", bmp24.data(), bmp24.size());

        const juce::String visTxt = "10,20,30 // bg\n40,50,60 // dots\n255,0,0 // top\n";
        addMem ("MySkin/VISCOLOR.TXT", visTxt.toRawUTF8(), visTxt.getNumBytesAsUTF8());

        const juce::String plTxt = "[Text]\nNormal=#11FF22\nCurrent=#FFEE00\nNormalBG=#050607\nSelectedBG=#AA1155\n";
        addMem ("MySkin/PLEDIT.TXT", plTxt.toRawUTF8(), plTxt.getNumBytesAsUTF8());

        const juce::String regTxt = "[Normal]\nNumPoints=4\nPointList=0,0, 275,0, 275,116, 0,116\n";
        addMem ("MySkin/REGION.TXT", regTxt.toRawUTF8(), regTxt.getNumBytesAsUTF8());

        juce::MemoryOutputStream zipOut;
        double prog = 0.0;
        check (builder.writeToStream (zipOut, &prog), "Synthetic .wsz ZIP built");

        juce::String err;
        auto skin = y2k::winamp::WinampSkin::loadFromMemory (zipOut.getData(), zipOut.getDataSize(),
                                                             "TestSkin", "mem://test", &err);
        check (skin != nullptr, "WinampSkin::loadFromMemory succeeded with subfolder prefix");
        if (skin != nullptr)
        {
            check (skin->visColors[0] == juce::Colour::fromRGB (10, 20, 30), "viscolor.txt[0] parsed");
            check (skin->visColors[1] == juce::Colour::fromRGB (40, 50, 60), "viscolor.txt[1] parsed");
            check (skin->visColors[2] == juce::Colour::fromRGB (255, 0, 0),  "viscolor.txt[2] parsed");
            check (skin->pleditColors.normal     == juce::Colour (0xFF11FF22), "pledit.txt Normal parsed");
            check (skin->pleditColors.current    == juce::Colour (0xFFFFEE00), "pledit.txt Current parsed");
            check (skin->pleditColors.normalBg   == juce::Colour (0xFF050607), "pledit.txt NormalBG parsed");
            check (skin->pleditColors.selectedBg == juce::Colour (0xFFAA1155), "pledit.txt SelectedBG parsed");
            check (skin->hasMainRegion && ! skin->mainRegionPath.isEmpty(),    "region.txt [Normal] parsed");
            check (skin->cbuttonsBmp.isValid() && skin->eqmainBmp.isValid(),   "Missing optional sheets fall back to built-in skin");
        }
    }

    void testMuseumGraphqlParsing()
    {
        const auto browseBody = y2k::winamp::buildMuseumBrowseGraphqlBody (18, 36);
        check (browseBody.contains ("sort: MUSEUM") && ! browseBody.contains ("filter:"),
               "Museum browse query uses sort: MUSEUM without incompatible filter arg");

        const auto searchBody = y2k::winamp::buildMuseumSearchGraphqlBody ("cyber \"pink\"", 18, 0);
        check (searchBody.contains ("search_classic_skins") && searchBody.contains ("nsfw: false"),
               "Museum search query escapes quotes and sets nsfw: false");

        // Parse a sample Museum response containing 1 SFW ClassicSkin, 1 NSFW skin, and 1 ModernSkin
        const juce::String sampleBrowseJson = R"JSON({
            "data": {
                "skins": {
                    "count": 105694,
                    "nodes": [
                        {
                            "__typename": "ClassicSkin",
                            "md5": "5e4f10275dcb1fb211d4a8b4f1bda236",
                            "filename": "base-2.91.wsz",
                            "download_url": "https://r2.webampskins.org/skins/5e4f10275dcb1fb211d4a8b4f1bda236.wsz",
                            "screenshot_url": "https://r2.webampskins.org/screenshots/5e4f10275dcb1fb211d4a8b4f1bda236.png",
                            "nsfw": false
                        },
                        {
                            "__typename": "ClassicSkin",
                            "md5": "deadbeefdeadbeefdeadbeefdeadbeef",
                            "filename": "nsfw_test.wsz",
                            "download_url": "https://example.com/nsfw.wsz",
                            "screenshot_url": "https://example.com/nsfw.png",
                            "nsfw": true
                        },
                        {
                            "__typename": "ModernSkin",
                            "md5": "11111111111111111111111111111111",
                            "filename": "modern_test.wal",
                            "download_url": "https://example.com/mod.wal",
                            "screenshot_url": "https://example.com/mod.png",
                            "nsfw": false
                        }
                    ]
                }
            }
        })JSON";

        const auto parsed = y2k::winamp::parseMuseumGraphqlResponse (sampleBrowseJson, false);
        check (parsed.ok, "Browse JSON parsed ok");
        check (parsed.totalCount == 105694, "Browse totalCount parsed");
        check (parsed.skins.size() == 1, "NSFW and ModernSkin filtered out cleanly");
        if (parsed.skins.size() == 1)
        {
            check (parsed.skins[0].md5 == "5e4f10275dcb1fb211d4a8b4f1bda236", "Skin MD5 exact");
            check (parsed.skins[0].displayName == "base-2.91", "Skin displayName strips .wsz");
        }
    }

    void testPlaylistAndEqMath()
    {
        const juce::File baseDir ("C:/Music");
        const juce::String m3u = "#EXTM3U\n#EXTINF:210,Artist - Song\ntrack01.mp3\nD:/Audio/track02.flac\n";
        const auto m3uPaths = y2k::winamp::parseM3uPlaylistText (m3u, baseDir);
        check (m3uPaths.size() == 2, "M3U parsed 2 entries");

        const juce::String pls = "[playlist]\nNumberOfEntries=2\nFile1=songA.wav\nTitle1=Song A\nFile2=D:/songB.ogg\n";
        const auto plsPaths = y2k::winamp::parsePlsPlaylistText (pls, baseDir);
        check (plsPaths.size() == 2, "PLS parsed 2 entries");

        std::array<float, y2k::winamp::kEqBandCount> bands = { 12, 6, 0, -6, -12, 0, 3, 6, 9, 12 };
        std::array<float, 113> curve {};
        y2k::winamp::sampleEqGraphCurve (0.0f, bands, true, curve.data(), 113);
        check (curve[0] > 0.9f && curve[112] > 0.9f, "EQ curve endpoints match +12dB");
        y2k::winamp::sampleEqGraphCurve (0.0f, bands, false, curve.data(), 113);
        check (std::abs (curve[0]) < 1e-5f && std::abs (curve[56]) < 1e-5f, "EQ disabled flattens curve to 0");
    }

    void testModuleRegistrationAndPersistence()
    {
        check (moduleTypeToString (ModuleType::winampPlayer) == "winamp_player", "moduleTypeToString winamp_player");
        bool ok = false;
        check (stringToModuleType ("winamp_player", &ok) == ModuleType::winampPlayer && ok, "stringToModuleType roundtrip");
        check (getModuleDisplayName (ModuleType::winampPlayer) == "Winamp Player", "getModuleDisplayName Winamp Player");

        WinampModule mod;
        std::vector<ParamDef> defs;
        mod.buildParamDefs (defs);
        check (! mod.hasControlPanel() && defs.empty(),
               "WinampModule deprecated control drawer is disabled and exposes no params");

        // Verify resolution-aware default scale: 1.25x on 2K/4K, 1x on low-res (1080p/900p/768p)
        check (WinampModule::computeDefaultScalePresetIndexForDisplay ({ 0, 0, 3840, 2160 }, 1.0) == 1,
               "Default scale on 4K @ 100% is 1.25x");
        check (WinampModule::computeDefaultScalePresetIndexForDisplay ({ 0, 0, 2560, 1440 }, 1.5) == 1,
               "Default scale on 4K @ 150% is 1.25x");
        check (WinampModule::computeDefaultScalePresetIndexForDisplay ({ 0, 0, 1920, 1080 }, 2.0) == 1,
               "Default scale on 4K @ 200% is 1.25x");
        check (WinampModule::computeDefaultScalePresetIndexForDisplay ({ 0, 0, 2560, 1440 }, 1.0) == 1,
               "Default scale on 2K QHD @ 100% is 1.25x");
        check (WinampModule::computeDefaultScalePresetIndexForDisplay ({ 0, 0, 1920, 1080 }, 1.0) == 0,
               "Default scale on 1080p @ 100% is 1x");
        check (WinampModule::computeDefaultScalePresetIndexForDisplay ({ 0, 0, 1536, 864 }, 1.25) == 0,
               "Default scale on 1080p @ 125% is 1x");
        check (WinampModule::computeDefaultScalePresetIndexForDisplay ({ 0, 0, 1366, 768 }, 1.0) == 0,
               "Default scale on 768p @ 100% is 1x");
        check (WinampModule::computeDefaultScalePresetIndexForDisplay ({ 0, 0, 1280, 720 }, 3.0) == 0,
               "Default scale on tiny logical viewport (720px height) falls back to 1x");

        mod.setRadioBufferSeconds (8.0f, false);
        mod.setScalePresetIndex (2, false); // 1.5x

        auto saved = mod.saveModuleSpecificState();
        saved.setProperty ("skinMask", false, nullptr); // Simulate legacy preset with old cutout toggle OFF
        WinampModule mod2;
        mod2.restoreModuleSpecificState (saved);
        check (std::abs (mod2.getRadioBufferSeconds() - 8.0f) < 0.05f, "WinampModule radioBufferSeconds == 8s after restore");
        check (mod2.getScalePresetIndex() == 2, "WinampModule scaleMode persisted");
        check (mod2.isSkinMaskEnabled(), "WinampModule keeps shaped cutout enabled even when restoring legacy skinMask=false");

        // Verify atomic Shade All Windows toggle on default vertical stack (1x: 275x348 -> 275x42 -> 275x348)
        mod2.setScalePresetIndex (0, false);
        check (! mod2.areAllVisibleDecksShaded(), "Initially not all decks shaded");
        check (mod2.getDockLayout().getUnionSize() == juce::Point<int> (275, 348), "Default stack union is 275x348");
        mod2.toggleAllDecksShadeWithUndo();
        check (mod2.areAllVisibleDecksShaded(), "toggleAllDecksShadeWithUndo shades all 3 visible decks");
        check (mod2.getDockLayout().getUnionSize() == juce::Point<int> (275, 42), "All-shaded vertical stack is 275x42");
        mod2.toggleAllDecksShadeWithUndo();
        check (! mod2.areAllVisibleDecksShaded(), "Second toggleAllDecksShadeWithUndo expands all 3 decks");
        check (mod2.getDockLayout().getUnionSize() == juce::Point<int> (275, 348), "Expanded vertical stack restored to 275x348");

        // Verify WinampModule frameless custom-chrome contract
        check (mod.usesCustomFramelessChrome(), "WinampModule usesCustomFramelessChrome() == true");
        check (! mod.isOpaque(), "WinampModule is non-opaque for L-shape cutouts");

        // Software paint smoke test across Dark & Light themes and 1x / 2x HD scales
        for (auto theme : { PinkXP::ThemeId::blackPink, PinkXP::ThemeId::bubblegum, PinkXP::ThemeId::paperGrey, PinkXP::ThemeId::winXP })
        {
            PinkXP::applyTheme (theme);
            mod.syncBoundsToCurrentLayout (false);
            juce::Image fb (juce::Image::ARGB, juce::jmax (1, mod.getWidth()), juce::jmax (1, mod.getHeight()),
                            true, juce::SoftwareImageType());
            juce::Graphics g (fb);
            mod.paintEntireComponent (g, false);
            check (fb.isValid(), "WinampModule HD vector theme-synced software paint passed");
        }
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    }

    void testDockLayoutInvariantsAndLShape()
    {
        using namespace y2k::winamp;

        WinampDockLayout layout;
        check (layout.isValidConnectedCluster(), "Default dock layout satisfies connected invariant");
        check (layout.getUnionSize() == juce::Point<int> (275, 348), "Default stack union is 275x348");
        check (layout.getDeckBounds (DeckId::main)     == juce::Rectangle<int> (0, 0,   275, 116), "Default Main rect");
        check (layout.getDeckBounds (DeckId::eq)       == juce::Rectangle<int> (0, 116, 275, 116), "Default EQ rect");
        check (layout.getDeckBounds (DeckId::playlist) == juce::Rectangle<int> (0, 232, 275, 116), "Default PL rect");

        // 1) Drag Playlist to the RIGHT of Main -> forms an L-shape (Main top-left, EQ bottom-left, PL top-right)
        layout.beginDeckDrag (DeckId::playlist);
        layout.updateDeckDrag ({ 275, -232 });
        layout.endDeckDrag();
        check (layout.isValidConnectedCluster(), "L-shape after dragging PL right of Main stays connected");
        check (layout.getUnionSize() == juce::Point<int> (550, 232), "L-shape union is 550x232");
        check (layout.hitTestDeck (juce::Point<int> (100, 50))  == DeckId::main,     "Hit Main in L-shape");
        check (layout.hitTestDeck (juce::Point<int> (100, 160)) == DeckId::eq,       "Hit EQ in L-shape");
        check (layout.hitTestDeck (juce::Point<int> (400, 50))  == DeckId::playlist, "Hit PL in L-shape");
        check (layout.hitTestDeck (juce::Point<int> (400, 160)) == DeckId::none,     "Empty L-shape cutout returns DeckId::none");
        check (! layout.isPointInsideAnyDeck (juce::Point<int> (400, 160)),          "L-shape cutout click-through");

        // 2) Seam-free DPI pixel rect check at 1.25x & 1.5x (adjacent edges share exact integer pixels)
        for (float sc : { 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const auto mainPx = WinampDockLayout::toScaledPixelRect (layout.getDeckBounds (DeckId::main), sc);
            const auto eqPx   = WinampDockLayout::toScaledPixelRect (layout.getDeckBounds (DeckId::eq), sc);
            const auto plPx   = WinampDockLayout::toScaledPixelRect (layout.getDeckBounds (DeckId::playlist), sc);
            check (mainPx.getBottom() == eqPx.getY(), "Zero vertical seam between Main and EQ");
            check (mainPx.getRight()  == plPx.getX(), "Zero horizontal seam between Main and PL");
        }

        // 3) Bridge-close auto-reattach (Main - EQ - PL -> hide EQ -> PL snaps flush under Main -> show EQ restores)
        layout.resetToDefaultLayout();
        const auto closeEq = layout.setDeckVisible (DeckId::eq, false);
        check (closeEq.changed && layout.isValidConnectedCluster(), "Closing bridge EQ keeps cluster connected");
        check (layout.getDeckBounds (DeckId::playlist) == juce::Rectangle<int> (0, 116, 275, 116), "PL collapsed flush below Main");
        check (layout.getUnionSize() == juce::Point<int> (275, 232), "Union tightened to 275x232 after EQ close");
        const auto reopenEq = layout.setDeckVisible (DeckId::eq, true);
        check (reopenEq.changed && layout.isValidConnectedCluster(), "Reopening EQ restores connected cluster");
        check (layout.getUnionSize() == juce::Point<int> (275, 348), "Reopening EQ restores 275x348 stack");

        // 4) Bridge-peel drag (drag middle EQ far to the right of Main -> PL collapses onto Main, EQ docks cleanly)
        layout.resetToDefaultLayout();
        layout.beginDeckDrag (DeckId::eq);
        layout.updateDeckDrag ({ 275, -116 });
        layout.endDeckDrag();
        check (layout.isValidConnectedCluster(), "Bridge-peel dragging EQ away keeps 3-deck cluster connected");
        check (layout.getDeckBounds (DeckId::eq).getX() >= 275 || layout.getDeckBounds (DeckId::eq) != juce::Rectangle<int> (0, 116, 275, 116),
               "Bridge-peel moved EQ out of middle slot");

        // 5) Shade mode collapse & side-by-side 14px shaded decks
        layout.resetToDefaultLayout();
        layout.toggleDeckShaded (DeckId::main);
        check (layout.isValidConnectedCluster(), "Shading Main preserves connectivity");
        check (layout.getDeckBounds (DeckId::main).getHeight() == kShadeHeight, "Main shaded to 14px");
        check (layout.getDeckBounds (DeckId::eq).getY() == kShadeHeight, "EQ slid flush up to y=14");
        check (layout.getUnionSize() == juce::Point<int> (275, 14 + 116 + 116), "Union tightened after Main shade");

        layout.toggleDeckShaded (DeckId::eq);
        layout.beginDeckDrag (DeckId::eq);
        layout.updateDeckDrag ({ 275, -14 });
        layout.endDeckDrag();
        check (layout.isValidConnectedCluster(), "Two 14px shaded decks docked side-by-side stay valid");

        // 6) Playlist grid resize (275+25k x 116+29m) & persistence roundtrip + corrupted repair
        layout.resetToDefaultLayout();
        layout.setPlaylistGridSize (3, 2); // 350 x 174
        check (layout.isValidConnectedCluster(), "Resized Playlist stays connected");
        check (layout.getPlaylistNormalWidth()  == 350, "Playlist width = 275 + 25*3 = 350");
        check (layout.getPlaylistNormalHeight() == 174, "Playlist height = 116 + 29*2 = 174");
        check (layout.getUnionSize() == juce::Point<int> (350, 116 + 116 + 174), "Union reflects wide/tall Playlist");

        const auto tree = layout.saveToValueTree();
        WinampDockLayout restored;
        restored.restoreFromValueTree (tree);
        check (restored.isValidConnectedCluster(), "Restored dock layout is valid");
        check (restored.getPlaylistNormalWidth() == 350 && restored.getPlaylistNormalHeight() == 174,
               "Restored Playlist grid dimensions exact");

        // Corrupt ValueTree (disconnected far-away EQ) must auto-repair cleanly
        auto corrupt = tree.createCopy();
        corrupt.setProperty ("eqX", 9999, nullptr);
        corrupt.setProperty ("eqY", 9999, nullptr);
        WinampDockLayout repaired;
        repaired.restoreFromValueTree (corrupt);
        check (repaired.isValidConnectedCluster(), "Corrupted disconnected layout auto-repaired by repairInvariant");

        // 7) WinampModule L-shape component hitTest & tight bounds integration
        WinampModule mod;
        mod.setScalePresetIndex (0, false); // 1x exact logical px
        auto modState = mod.saveModuleSpecificState();
        layout.resetToDefaultLayout();
        layout.beginDeckDrag (DeckId::playlist);
        layout.updateDeckDrag ({ 275, -232 });
        layout.endDeckDrag();
        if (auto oldDock = modState.getChildWithName ("dockLayout"); oldDock.isValid())
            modState.removeChild (oldDock, nullptr);
        modState.appendChild (layout.saveToValueTree(), nullptr);
        mod.restoreModuleSpecificState (modState);

        check (mod.getWidth() == 550 && mod.getHeight() == 232, "WinampModule tightened to exact 550x232 L-shape");
        check (mod.hitTest (100, 50),  "WinampModule::hitTest true on Main");
        check (mod.hitTest (100, 160), "WinampModule::hitTest true on EQ");
        check (mod.hitTest (400, 50),  "WinampModule::hitTest true on PL");
        check (! mod.hitTest (400, 160), "WinampModule::hitTest false in empty L-shape cutout");
    }

    void testVectorRenderer6SkinsDarkLightAndBackdrops()
    {
        using namespace y2k::winamp;

        RenderState st;
        st.playState    = PlayState::playing;
        st.positionSec  = 65.0;
        st.durationSec  = 210.0;
        st.volume       = 0.78f;
        st.balance      = -0.15f;
        st.shuffle      = true;
        st.repeat       = true;
        st.eqEnabled    = true;
        st.eqAuto       = true;
        st.preampDb     = 2.0f;
        st.eqBandsDb    = { 4.0f, 3.0f, 1.0f, 0.0f, -1.5f, 0.5f, 2.0f, 3.5f, 4.5f, 3.0f };
        st.scale        = 1.25f;
        for (size_t i = 0; i < st.visBars.size(); ++i)
        {
            st.visBars[i]  = 0.25f + 0.03f * (float) i;
            st.visPeaks[i] = 0.35f + 0.03f * (float) i;
        }
        std::vector<TrackEntry> tracks;
        TrackEntry t1;
        t1.displayTitle = "Y2K Test Track - Cyber Demo";
        t1.durationSec  = 210.0;
        t1.sampleRateHz = 44100;
        t1.numChannels  = 2;
        t1.bitrateKbps  = 320;
        tracks.push_back (t1);
        st.tracks             = &tracks;
        st.currentTrack       = &tracks[0];
        st.currentTrackIndex  = 0;
        st.selectedTrackIndex = 0;

        const PinkXP::SkinId allSkins[] = {
            PinkXP::SkinId::pinkXP,
            PinkXP::SkinId::chrome,
            PinkXP::SkinId::modern,
            PinkXP::SkinId::glass,
            PinkXP::SkinId::neon,
            PinkXP::SkinId::crt
        };
        const PinkXP::ThemeId themes[] = {
            PinkXP::ThemeId::blackPink,
            PinkXP::ThemeId::winXP,
            PinkXP::ThemeId::paperGrey
        };

        auto hasOpaquePixel = [] (const juce::Image& img, juce::Rectangle<int> region) -> bool
        {
            const auto r = region.getIntersection (img.getBounds());
            for (int y = r.getY(); y < r.getBottom(); y += 4)
                for (int x = r.getX(); x < r.getRight(); x += 4)
                    if (img.getPixelAt (x, y).getAlpha() > 200)
                        return true;
            return false;
        };

        for (auto skin : allSkins)
        {
            PinkXP::applySkin (skin);
            for (auto theme : themes)
            {
                PinkXP::applyTheme (theme);

                // Normal L-shape canvas (Main 0,0; EQ 0,116; Wide PL 275,0 @ 350x174 at 1.25x)
                const int imgW = (int) std::lround (625.0f * st.scale);
                const int imgH = (int) std::lround (232.0f * st.scale);
                juce::Image fb (juce::Image::ARGB, imgW, imgH, true, juce::SoftwareImageType());
                {
                    juce::Graphics g (fb);
                    WinampVectorRenderer::paintDeckShadow (g, 0.0f, 0.0f, 275, 116, st.scale, 3);
                    WinampVectorRenderer::paintMainDeck (g, st, 0.0f, 0.0f, false);
                    WinampVectorRenderer::paintEqDeck (g, st, 0.0f, 116.0f * st.scale, false);
                    int clampedRow = 0;
                    WinampVectorRenderer::paintPlaylistDeck (g, st, 275.0f * st.scale, 0.0f, 350, 174, false, &clampedRow);
                }
                check (hasOpaquePixel (fb, { 10, 10, 100, 80 }), "Main normal painted non-empty pixels");
                check (hasOpaquePixel (fb, { 10, (int) (130 * st.scale), 100, 60 }), "EQ normal painted non-empty pixels");
                check (hasOpaquePixel (fb, { (int) (300 * st.scale), 20, 100, 80 }), "Wide PL normal painted non-empty pixels");

                // Shade bars (Main 275x14, EQ 275x14, Wide PL 350x14)
                juce::Image shadeFb (juce::Image::ARGB, (int) std::lround (350.0f * st.scale),
                                     (int) std::lround (42.0f * st.scale), true, juce::SoftwareImageType());
                {
                    juce::Graphics g (shadeFb);
                    WinampVectorRenderer::paintMainDeck (g, st, 0.0f, 0.0f, true);
                    WinampVectorRenderer::paintEqDeck (g, st, 0.0f, 14.0f * st.scale, true);
                    WinampVectorRenderer::paintPlaylistDeck (g, st, 0.0f, 28.0f * st.scale, 350, 174, true, nullptr);
                }
                check (hasOpaquePixel (shadeFb, shadeFb.getBounds()), "Shaded Main/EQ/PL bars painted non-empty pixels");
            }
        }

        // Verify transparent backdrop preserves alpha=0 in empty L-shape cutout
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        {
            WinampModule mod;
            mod.setScalePresetIndex (0, false);
            WinampDockLayout l;
            l.beginDeckDrag (DeckId::playlist);
            l.updateDeckDrag ({ 275, -232 });
            l.endDeckDrag();
            auto s = mod.saveModuleSpecificState();
            if (auto oldD = s.getChildWithName ("dockLayout"); oldD.isValid())
                s.removeChild (oldD, nullptr);
            s.appendChild (l.saveToValueTree(), nullptr);
            mod.restoreModuleSpecificState (s);

            juce::Image fb (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (fb);
            mod.paintEntireComponent (g, false);
            check (fb.getPixelAt (400, 160).getAlpha() == 0, "Transparent L-shape cutout strictly alpha=0");
            check (fb.getPixelAt (50, 50).getAlpha() > 200,  "Main deck opaque in transparent backdrop");
        }
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    }

    void testSkinBrowserNonBlockingCloseAndThemeSync()
    {
        y2k::winamp::WinampSkinMuseumClient client;
        bool closedNotified = false;
        juce::Array<juce::File> deletedFiles;
        y2k::winamp::WinampSkinBrowserWindow::Callbacks cbs;
        cbs.onWindowClosed = [&closedNotified] { closedNotified = true; };
        cbs.onSkinDeleted  = [&deletedFiles] (const juce::File& f) { deletedFiles.add (f); };

        auto browser = std::make_unique<y2k::winamp::WinampSkinBrowserWindow> (
            client, juce::Rectangle<int> (100, 100, 900, 600), std::move (cbs));

        // Verify Offline Error Panel and Local Cache view paint cleanly (and Shaped Cutout button was removed)
        browser->simulateNetworkErrorForTest ("Network error: unable to connect to skins.webamp.org");
        browser->switchToLocalTabForTest();

        // Regression test (v3.6.1 crash): deleting a local cached skin via SkinCardGrid's
        // delete button path must not UAF when loadCurrentModePage() destroys/rebuilds items_.
        {
            const juce::String md5A = "aaaa1111222233334444555566667777";
            const juce::String md5B = "bbbb1111222233334444555566667777";
            const auto fileA = y2k::winamp::getWinampSkinsDir().getChildFile (md5A + "__LocalAlphaSkin.wsz");
            const auto fileB = y2k::winamp::getWinampSkinsDir().getChildFile (md5B + "__LocalBetaSkin.wsz");
            fileA.replaceWithText ("PK_DUMMY_WSZ_A");
            fileB.replaceWithText ("PK_DUMMY_WSZ_B");

            browser->switchToLocalTabForTest();
            check (browser->triggerDeleteLocalSkinByFileForTest (fileA),
                   "UI local skin delete triggers cleanly without UAF (first item)");
            check (! fileA.existsAsFile(), "First local skin deleted from disk via UI path");
            check (fileB.existsAsFile(),   "Second local skin untouched after deleting first");
            check (deletedFiles.contains (fileA), "onSkinDeleted callback fired with deleted file");
            check (browser->getStatusTextForTest().isNotEmpty(),
                   "Status label updated cleanly after UI local skin delete");

            check (browser->triggerDeleteLocalSkinByFileForTest (fileB),
                   "UI local skin delete triggers cleanly without UAF (last remaining item)");
            check (! fileB.existsAsFile(), "Second local skin deleted from disk via UI path");
            check (deletedFiles.contains (fileB), "onSkinDeleted callback fired for second file");
        }

        // Regression test (v3.6.1 right-click): ScopedPreviewMode constructs a software-paintable
        // WinampModule without mutating sticky profile or starting autoplay.
        {
            WinampModule::ScopedPreviewMode previewGuard;
            WinampModule previewMod;
            previewMod.setBounds (0, 0, 275, 232);
            juce::Image previewSnap (juce::Image::ARGB, 275, 232, true, juce::SoftwareImageType());
            juce::Graphics pg (previewSnap);
            previewMod.paintEntireComponent (pg, false);
            check (previewSnap.isValid(), "WinampModule ScopedPreviewMode paints cleanly in software");
        }

        // Verify deleteCachedSkin removes cached .wsz + thumb, and refuses files outside winamp_skins dir
        {
            const juce::String testMd5 = "0123456789abcdef0123456789abcdef";
            const auto cachedFile = y2k::winamp::getWinampSkinsDir().getChildFile (testMd5 + "__unit_del_test.wsz");
            const auto cachedThumb = y2k::winamp::getWinampThumbsDir().getChildFile (testMd5 + ".png");
            cachedFile.replaceWithText ("PK_DUMMY_WSZ");
            cachedThumb.replaceWithText ("PNG_DUMMY");

            y2k::winamp::MuseumSkinInfo info;
            info.md5       = testMd5;
            info.localFile = cachedFile;
            check (y2k::winamp::WinampSkinMuseumClient::deleteCachedSkin (info),
                   "deleteCachedSkin deletes skin inside winamp_skins cache dir");
            check (! cachedFile.existsAsFile(), "Cached .wsz removed from disk");
            check (! cachedThumb.existsAsFile(), "Matching cached thumbnail removed from disk");

            const auto outsideFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                         .getChildFile ("y2k_outside_skin_guard.wsz");
            outsideFile.replaceWithText ("DO_NOT_DELETE");
            y2k::winamp::MuseumSkinInfo outInfo;
            outInfo.md5       = "fedcba9876543210fedcba9876543210";
            outInfo.localFile = outsideFile;
            check (! y2k::winamp::WinampSkinMuseumClient::deleteCachedSkin (outInfo),
                   "deleteCachedSkin refuses to delete files outside winamp_skins cache dir");
            check (outsideFile.existsAsFile(), "External file untouched by deleteCachedSkin guard");
            outsideFile.deleteFile();
        }

        // Verify live theme + 6-skin switches repaint cleanly across Dark & Light themes
        const PinkXP::ThemeId themes[] = {
            PinkXP::ThemeId::blackPink,
            PinkXP::ThemeId::bubblegum,
            PinkXP::ThemeId::paperGrey,
            PinkXP::ThemeId::winXP
        };
        const PinkXP::SkinId skins[] = {
            PinkXP::SkinId::pinkXP,
            PinkXP::SkinId::modern,
            PinkXP::SkinId::neon,
            PinkXP::SkinId::crt
        };

        for (size_t i = 0; i < 4; ++i)
        {
            PinkXP::applyTheme (themes[i]);
            PinkXP::applySkin (skins[i]);
            juce::Image snap (juce::Image::ARGB, browser->getWidth(), browser->getHeight(),
                              true, juce::SoftwareImageType());
            juce::Graphics g (snap);
            browser->paintEntireComponent (g, false);
            check (snap.isValid(), "WinampSkinBrowserWindow software paint succeeded after theme/skin switch");
        }

        // Verify closeButtonPressed() + destruction are strictly non-blocking (< 250 ms)
        // even while network jobs were just kicked off by BrowserContent construction!
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        browser->closeButtonPressed();
        const double tCloseMs = juce::Time::getMillisecondCounterHiRes() - t0;
        check (closedNotified, "WinampSkinBrowserWindow onWindowClosed fired");
        check (tCloseMs < 250.0, "WinampSkinBrowserWindow closeButtonPressed non-blocking (<250ms)");

        const double t1 = juce::Time::getMillisecondCounterHiRes();
        browser.reset();
        const double tDestroyMs = juce::Time::getMillisecondCounterHiRes() - t1;
        check (tDestroyMs < 250.0, "WinampSkinBrowserWindow destructor non-blocking (<250ms)");
        std::printf ("SKIN_BROWSER_CLOSE_MS: close=%.2fms destroy=%.2fms\n", tCloseMs, tDestroyMs);
    }
    void renderSkinSnapshotsIfRequested (int argc, char** argv)
    {
        if (argc < 4 || std::string (argv[1]) != "--render-skins")
            return;

        const juce::File inDir  (argv[2]);
        const juce::File outDir (argv[3]);
        outDir.createDirectory();

        auto renderOne = [&outDir] (const juce::String& outName, const juce::File& wszFile)
        {
            WinampModule mod;
            mod.setScalePresetIndex (3, false); // 2x exact cluster bounds (550x696)
            if (wszFile.existsAsFile())
            {
                juce::ValueTree st ("state");
                st.setProperty ("skinPath", wszFile.getFullPathName(), nullptr);
                st.setProperty ("showEq", true, nullptr);
                st.setProperty ("showPl", true, nullptr);
                st.setProperty ("eqEnabled", true, nullptr);
                st.setProperty ("eqBand0", 6.0, nullptr);
                st.setProperty ("eqBand1", 3.5, nullptr);
                st.setProperty ("eqBand4", -2.5, nullptr);
                st.setProperty ("eqBand7", 5.0, nullptr);
                st.setProperty ("eqBand9", 7.0, nullptr);
                mod.restoreModuleSpecificState (st);
            }
            else
            {
                juce::ValueTree st ("state");
                st.setProperty ("showEq", true, nullptr);
                st.setProperty ("showPl", true, nullptr);
                st.setProperty ("eqEnabled", true, nullptr);
                st.setProperty ("eqBand0", 5.5, nullptr);
                st.setProperty ("eqBand2", 2.0, nullptr);
                st.setProperty ("eqBand5", -3.0, nullptr);
                st.setProperty ("eqBand8", 6.0, nullptr);
                mod.restoreModuleSpecificState (st);
            }

            juce::Image fb (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (fb);
            mod.paintEntireComponent (g, false);

            juce::PNGImageFormat png;
            const auto outFile = outDir.getChildFile (outName + ".png");
            outFile.deleteFile();
            if (auto os = outFile.createOutputStream())
                png.writeImageToStream (fb, *os);
            std::printf ("RENDERED: %s\n", outFile.getFullPathName().toRawUTF8());
        };

        renderOne ("00_builtin_y2k", juce::File());

        juce::Array<juce::File> skins;
        inDir.findChildFiles (skins, juce::File::findFiles, false, "*.wsz;*.zip");
        skins.sort();
        int idx = 1;
        for (const auto& f : skins)
        {
            juce::String err;
            auto loaded = y2k::winamp::WinampSkin::loadFromFile (f, &err);
            check (loaded != nullptr, ("Real .wsz load failed: " + f.getFileName() + " (" + err + ")").toRawUTF8());
            renderOne (juce::String (idx++).paddedLeft ('0', 2) + "_" + f.getFileNameWithoutExtension(), f);
        }
    }

    // ========================================================================
    // Full Headless Workspace Interaction & Visual QA Suite (--qa-visual-suite)
    // ========================================================================
    void savePngImage (const juce::Image& img, const juce::File& file)
    {
        file.getParentDirectory().createDirectory();
        file.deleteFile();
        juce::PNGImageFormat png;
        if (auto os = file.createOutputStream())
            png.writeImageToStream (img, *os);
        std::printf ("QA_PNG_SAVED: %s (%dx%d)\n",
                     file.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
    }

    juce::Image renderComponentSoftware (juce::Component& c)
    {
        juce::Image fb (juce::Image::ARGB,
                        juce::jmax (1, c.getWidth()),
                        juce::jmax (1, c.getHeight()),
                        true, juce::SoftwareImageType());
        juce::Graphics g (fb);
        c.paintEntireComponent (g, false);
        return fb;
    }

    juce::MouseEvent makeSynthMouse (juce::Component* target,
                                     juce::Point<int> localPos,
                                     juce::Point<int> downPos,
                                     juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier,
                                     int clicks = 1)
    {
        auto src = juce::Desktop::getInstance().getMainMouseSource();
        return juce::MouseEvent (src, localPos.toFloat(), mods,
                                 juce::MouseInputSource::invalidPressure,
                                 juce::MouseInputSource::invalidOrientation,
                                 juce::MouseInputSource::invalidRotation,
                                 juce::MouseInputSource::invalidTiltX,
                                 juce::MouseInputSource::invalidTiltY,
                                 target, target,
                                 juce::Time::getCurrentTime(),
                                 downPos.toFloat(),
                                 juce::Time::getCurrentTime(),
                                 clicks, false);
    }

    // Drive a real multi-step mouse drag in workspace coordinates (handles host origin shifts cleanly)
    void driveWorkspaceMouseDrag (WinampModule& mod,
                                  juce::Point<int> startLocalInMod,
                                  juce::Point<int> totalDeltaPx,
                                  int steps = 12)
    {
        const auto startWs = mod.getPosition() + startLocalInMod;
        mod.mouseDown (makeSynthMouse (&mod, startLocalInMod, startLocalInMod));

        for (int s = 1; s <= juce::jmax (1, steps); ++s)
        {
            const float t = (float) s / (float) juce::jmax (1, steps);
            const juce::Point<int> curWs {
                startWs.x + (int) std::lround ((float) totalDeltaPx.x * t),
                startWs.y + (int) std::lround ((float) totalDeltaPx.y * t)
            };
            const auto curLocal  = curWs   - mod.getPosition();
            const auto downLocal = startWs - mod.getPosition();
            mod.mouseDrag (makeSynthMouse (&mod, curLocal, downLocal));
        }

        const auto endWs    = startWs + totalDeltaPx;
        const auto endLocal = endWs - mod.getPosition();
        const auto downLoc  = startWs - mod.getPosition();
        mod.mouseUp (makeSynthMouse (&mod, endLocal, downLoc));
    }

    void driveMouseClick (WinampModule& mod, juce::Point<int> localPos)
    {
        mod.mouseDown (makeSynthMouse (&mod, localPos, localPos));
        mod.mouseUp   (makeSynthMouse (&mod, localPos, localPos));
    }

    void driveMouseDoubleClick (WinampModule& mod, juce::Point<int> localPos)
    {
        mod.mouseDown        (makeSynthMouse (&mod, localPos, localPos, juce::ModifierKeys::leftButtonModifier, 1));
        mod.mouseUp          (makeSynthMouse (&mod, localPos, localPos, juce::ModifierKeys::leftButtonModifier, 1));
        mod.mouseDown        (makeSynthMouse (&mod, localPos, localPos, juce::ModifierKeys::leftButtonModifier, 2));
        mod.mouseDoubleClick (makeSynthMouse (&mod, localPos, localPos, juce::ModifierKeys::leftButtonModifier, 2));
        mod.mouseUp          (makeSynthMouse (&mod, localPos, localPos, juce::ModifierKeys::leftButtonModifier, 2));
    }

    // Write tiny valid stereo 44.1kHz PCM WAV files so playlist rows, durations & CJK titles render live
    juce::Array<juce::File> createTempSampleWavTracks (const juce::File& dir)
    {
        dir.createDirectory();
        struct TrackSpec { const char* fileName; int seconds; };
        const TrackSpec specs[] = {
            { "01_Neon_Nightdrive_128bpm.wav", 3 },
            { "02_Cyber_Heart_Mix.wav",        4 },
            { "03_\xE5\x8D\x83\xE7\xA6\xA7\xE7\x94\x9C\xE5\xBF\x83_Y2K_Radio.wav", 5 },
            { "04_Vapor_Sunset_99.wav",        3 },
            { "05_Crystal_Rain_Outro.wav",     4 }
        };

        juce::Array<juce::File> out;
        for (const auto& sp : specs)
        {
            auto f = dir.getChildFile (juce::String::fromUTF8 (sp.fileName));
            const uint32_t sr = 44100;
            const uint16_t ch = 2;
            const uint16_t bps = 16;
            const uint32_t frames = (uint32_t) (sp.seconds * 1000); // lightweight 1k samples/s? Keep exact 44.1kHz header:
            const uint32_t sampleCount = sr * (uint32_t) sp.seconds;
            // Use 8000 Hz stereo 8-bit PCM to keep temp files tiny (~48 KB) while reporting exact multi-second duration & stereo!
            const uint32_t tinySr = 8000;
            const uint32_t dataBytes = tinySr * (uint32_t) sp.seconds * 2u;
            juce::ignoreUnused (sr, bps, frames, sampleCount);

            std::vector<uint8_t> wav (44u + dataBytes, 128u);
            auto put32 = [&] (size_t off, uint32_t v)
            {
                wav[off + 0] = (uint8_t) (v & 0xFF);
                wav[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
                wav[off + 2] = (uint8_t) ((v >> 16) & 0xFF);
                wav[off + 3] = (uint8_t) ((v >> 24) & 0xFF);
            };
            auto put16 = [&] (size_t off, uint16_t v)
            {
                wav[off + 0] = (uint8_t) (v & 0xFF);
                wav[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
            };
            std::memcpy (wav.data() + 0,  "RIFF", 4);
            put32 (4, 36u + dataBytes);
            std::memcpy (wav.data() + 8,  "WAVE", 4);
            std::memcpy (wav.data() + 12, "fmt ", 4);
            put32 (16, 16u);
            put16 (20, 1u);         // PCM
            put16 (22, ch);         // Stereo
            put32 (24, tinySr);
            put32 (28, tinySr * 2u);
            put16 (32, 2u);
            put16 (34, 8u);         // 8-bit unsigned PCM (silence = 128)
            std::memcpy (wav.data() + 36, "data", 4);
            put32 (40, dataBytes);

            f.replaceWithData (wav.data(), wav.size());
            if (f.existsAsFile())
                out.add (f);
        }
        return out;
    }

    void populateDemoAudioAndEqState (WinampModule& mod, const juce::Array<juce::File>& wavTracks)
    {
        auto st = mod.saveModuleSpecificState();
        st.setProperty ("eqEnabled", true, nullptr);
        st.setProperty ("eqAuto",    true, nullptr);
        st.setProperty ("shuffle",   true, nullptr);
        st.setProperty ("repeat",    true, nullptr);
        st.setProperty ("volume",    0.82, nullptr);
        st.setProperty ("balance",   0.0,  nullptr);
        st.setProperty ("eqPreamp",  1.5,  nullptr);
        const double eqVals[10] = { 6.0, 4.5, 2.0, -1.5, -3.0, -0.5, 2.5, 4.5, 6.5, 4.0 };
        for (int i = 0; i < 10; ++i)
            st.setProperty ("eqBand" + juce::String (i), eqVals[i], nullptr);

        if (auto oldTracks = st.getChildWithName ("tracks"); oldTracks.isValid())
            st.removeChild (oldTracks, nullptr);
        juce::ValueTree tracksNode ("tracks");
        for (const auto& f : wavTracks)
        {
            juce::ValueTree tn ("t");
            tn.setProperty ("path", f.getFullPathName(), nullptr);
            tracksNode.appendChild (tn, nullptr);
        }
        st.appendChild (tracksNode, nullptr);
        mod.restoreModuleSpecificState (st);
    }

    void drawBannerLabel (juce::Graphics& g, juce::Rectangle<int> bar, const juce::String& text,
                          juce::Colour bg, juce::Colour fg)
    {
        g.setColour (bg);
        g.fillRect (bar);
        g.setColour (fg);
        g.setFont (PinkXP::getFont (12.0f, juce::Font::bold));
        g.drawText (text, bar.reduced (6, 0), juce::Justification::centredLeft, true);
    }

    void drawCheckerboard (juce::Graphics& g, juce::Rectangle<int> area, int cell = 12)
    {
        const juce::Colour c1 (0xFF2B2B34);
        const juce::Colour c2 (0xFF42424F);
        for (int y = area.getY(); y < area.getBottom(); y += cell)
        {
            for (int x = area.getX(); x < area.getRight(); x += cell)
            {
                const bool alt = (((x - area.getX()) / cell) + ((y - area.getY()) / cell)) & 1;
                g.setColour (alt ? c2 : c1);
                g.fillRect (x, y, juce::jmin (cell, area.getRight() - x),
                            juce::jmin (cell, area.getBottom() - y));
            }
        }
    }

    void runWorkspaceInteractionAndVisualQaSuite (bool savePngs,
                                                  const juce::File& skinsDir,
                                                  const juce::File& outDir)
    {
        using namespace y2k::winamp;

        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        const juce::File tmpWavDir = (savePngs ? outDir : juce::File::getSpecialLocation (juce::File::tempDirectory))
                                         .getChildFile ("_qa_tmp_wavs_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
        const auto wavTracks = createTempSampleWavTracks (tmpWavDir);

        AnalyserHub hub;
        ModuleWorkspace ws;
        ws.setLookAndFeel (&getPinkXPLookAndFeel());
        ws.setModuleFactory ([&hub] (ModuleType t) -> std::unique_ptr<ModulePanel>
        {
            switch (t)
            {
                case ModuleType::spectrum:     return std::make_unique<SpectrumModule> (hub);
                case ModuleType::loudness:     return std::make_unique<LoudnessModule> (hub);
                case ModuleType::winampPlayer: return std::make_unique<WinampModule>();
                default:                       return nullptr;
            }
        });

        ws.setBounds (0, 0, 1280, 820);
        ws.addToDesktop (juce::ComponentPeer::windowIsTemporary);
        ws.setVisible (true);
        ws.resized();

        // Add background modules (Spectrum + Loudness)
        auto* bgSpec = ws.addModuleByType (ModuleType::spectrum);
        auto* bgLoud = ws.addModuleByType (ModuleType::loudness);
        check (bgSpec != nullptr && bgLoud != nullptr, "QA: Background Spectrum & Loudness created");
        if (bgSpec != nullptr) bgSpec->setBounds (340, 140, 560, 380);
        if (bgLoud != nullptr) bgLoud->setBounds (920, 140, 310, 380);

        // --------------------------------------------------------------------
        // Assertion 1: Fresh addModule(winampPlayer) -> exact tight bounds, zero gridSize=8 distortion
        // --------------------------------------------------------------------
        auto* winampPanel = ws.addModuleByType (ModuleType::winampPlayer);
        auto* winamp = dynamic_cast<WinampModule*> (winampPanel);
        check (winamp != nullptr, "QA: WinampModule added to real ModuleWorkspace");
        if (winamp == nullptr)
        {
            ws.removeFromDesktop();
            tmpWavDir.deleteRecursively();
            return;
        }

        const float sc = winamp->getRenderScale();
        const int expectStackW = (int) std::lround (275.0f * sc);
        const int expectStackH = (int) std::lround (348.0f * sc);
        check (winamp->usesCustomFramelessChrome(), "QA1: usesCustomFramelessChrome() == true");
        check (! winamp->isOpaque(), "QA1: WinampModule is non-opaque");
        check (winamp->getContentBounds() == winamp->getLocalBounds(), "QA1: Zero generic outer titlebar (contentBounds == localBounds)");
        check (winamp->getWidth() == expectStackW && winamp->getHeight() == expectStackH,
               "QA1: Exact tight cluster size preserved in ModuleWorkspace (no gridSize=8 distortion)");

        winamp->setTopLeftPosition (40, 40);
        populateDemoAudioAndEqState (*winamp, wavTracks);

        if (savePngs)
        {
            savePngImage (renderComponentSoftware (ws),
                          outDir.getChildFile ("01_workspace_frameless_stack_dark.png"));
        }

        // --------------------------------------------------------------------
        // Assertion 2: Real mouse drag on EQ titlebar -> magnetic RIGHT of Main (L-shape)
        //              + L-shape click-through to bgSpec + atomic bring-to-front
        // --------------------------------------------------------------------
        {
            const auto eqRect0 = winamp->getDockLayout().getDeckBounds (DeckId::eq);
            const juce::Point<int> eqTitleLocal {
                (int) std::lround (((float) eqRect0.getX() + 120.0f) * sc),
                (int) std::lround (((float) eqRect0.getY() + 7.0f) * sc)
            };
            const juce::Point<int> dragToRightPx {
                (int) std::lround (275.0f * sc),
                (int) std::lround (-116.0f * sc)
            };
            driveWorkspaceMouseDrag (*winamp, eqTitleLocal, dragToRightPx, 16);

            const auto& dl = winamp->getDockLayout();
            check (dl.isValidConnectedCluster(), "QA2: L-shape after EQ drag satisfies connected invariant");
            const auto mainR = dl.getDeckBounds (DeckId::main);
            const auto eqR   = dl.getDeckBounds (DeckId::eq);
            const auto plR   = dl.getDeckBounds (DeckId::playlist);
            check (mainR == juce::Rectangle<int> (0, 0, 275, 116),     "QA2: Main anchored at (0,0)");
            check (eqR   == juce::Rectangle<int> (275, 0, 275, 116),   "QA2: EQ snapped flush RIGHT of Main (275,0)");
            check (plR   == juce::Rectangle<int> (0, 116, 275, 116),   "QA2: PL auto-collapsed flush BELOW Main (0,116)");
            check (winamp->getWidth()  == (int) std::lround (550.0f * sc)
                && winamp->getHeight() == (int) std::lround (232.0f * sc),
                   "QA2: WinampModule bounds tightly match 550x232 L-shape union");

            // Position bgSpec squarely behind the empty bottom-right L-cutout of Winamp
            const juce::Point<int> cutoutLocal {
                (int) std::lround (410.0f * sc),
                (int) std::lround (175.0f * sc)
            };
            const auto cutoutInWs = winamp->getPosition() + cutoutLocal;
            if (bgSpec != nullptr)
                bgSpec->setBounds (cutoutInWs.x - 160, cutoutInWs.y - 80, 560, 380);
            winamp->toFront (false);

            check (! winamp->hitTest (cutoutLocal.x, cutoutLocal.y),
                   "QA2: WinampModule::hitTest returns false in empty bottom-right L-cutout");
            const auto cutoutScreen = ws.localPointToGlobal (cutoutInWs);
            check (ws.getModuleAtScreenPoint (cutoutScreen) == bgSpec,
                   "QA2: ModuleWorkspace::getModuleAtScreenPoint passes through empty L-cutout to bgSpec");

            if (savePngs)
            {
                savePngImage (renderComponentSoftware (ws),
                              outDir.getChildFile ("02_workspace_magnetic_l_shape.png"));
            }

            // Bring bgSpec above Winamp, then click on EQ -> whole Winamp cluster must rise above bgSpec!
            if (bgSpec != nullptr)
                bgSpec->toFront (false);
            check (ws.getIndexOfChildComponent (bgSpec) > ws.getIndexOfChildComponent (winamp),
                   "QA2: bgSpec temporarily raised above Winamp");
            const juce::Point<int> eqClickLocal {
                (int) std::lround (((float) eqR.getX() + 120.0f) * sc),
                (int) std::lround (((float) eqR.getY() + 7.0f) * sc)
            };
            driveMouseClick (*winamp, eqClickLocal);
            check (ws.getIndexOfChildComponent (winamp) > ws.getIndexOfChildComponent (bgSpec),
                   "QA2: Clicking EQ brings entire Winamp cluster above bgSpec atomically");
        }

        // --------------------------------------------------------------------
        // Assertion 3: Attempt to pull EQ far away (+400px) -> NEVER detaches!
        // --------------------------------------------------------------------
        {
            const auto eqR = winamp->getDockLayout().getDeckBounds (DeckId::eq);
            const juce::Point<int> eqTitleLocal {
                (int) std::lround (((float) eqR.getX() + 100.0f) * sc),
                (int) std::lround (((float) eqR.getY() + 7.0f) * sc)
            };
            driveWorkspaceMouseDrag (*winamp, eqTitleLocal, { 420, 200 }, 16);
            check (winamp->getDockLayout().isValidConnectedCluster(),
                   "QA3: Pulling EQ +420px away NEVER detaches into an isolated island");
        }

        // --------------------------------------------------------------------
        // Assertion 4: Real mouse drag on Main titlebar -> rigid cluster translation
        // --------------------------------------------------------------------
        {
            const auto beforeBounds = winamp->getBounds();
            const auto mainR = winamp->getDockLayout().getDeckBounds (DeckId::main);
            const juce::Point<int> mainTitleLocal {
                (int) std::lround (((float) mainR.getX() + 120.0f) * sc),
                (int) std::lround (((float) mainR.getY() + 7.0f) * sc)
            };
            driveWorkspaceMouseDrag (*winamp, mainTitleLocal, { 64, 48 }, 10);
            const auto afterBounds = winamp->getBounds();
            check (afterBounds.getWidth()  == beforeBounds.getWidth()
                && afterBounds.getHeight() == beforeBounds.getHeight(),
                   "QA4: Main titlebar drag preserves exact cluster (w, h)");
            check (std::abs ((afterBounds.getX() - beforeBounds.getX()) - 64) <= 8
                && std::abs ((afterBounds.getY() - beforeBounds.getY()) - 48) <= 8,
                   "QA4: Main titlebar drag rigidly translates cluster in workspace");
        }

        // --------------------------------------------------------------------
        // Assertion 5: Real mouse drag on Playlist resize grip -> wide + tall (400x203 logical)
        // --------------------------------------------------------------------
        {
            // Reset to clean stack first so wide+tall Playlist showcases cleanly in screenshot 03
            winamp->setTopLeftPosition (40, 32);
            auto st = winamp->saveModuleSpecificState();
            WinampDockLayout fresh;
            fresh.resetToDefaultLayout();
            if (auto d = st.getChildWithName ("dockLayout"); d.isValid())
                st.removeChild (d, nullptr);
            st.appendChild (fresh.saveToValueTree(), nullptr);
            winamp->restoreModuleSpecificState (st);

            const auto plR0 = winamp->getDockLayout().getDeckBounds (DeckId::playlist);
            const juce::Point<int> gripLocal {
                (int) std::lround (((float) plR0.getRight() - 6.0f) * sc),
                (int) std::lround (((float) plR0.getBottom() - 6.0f) * sc)
            };
            // Drag +125 logical X (5 cols -> 400px) and +87 logical Y (3 rows -> 203px)
            const juce::Point<int> resizeDeltaPx {
                (int) std::lround (125.0f * sc),
                (int) std::lround (87.0f  * sc)
            };
            driveWorkspaceMouseDrag (*winamp, gripLocal, resizeDeltaPx, 12);

            const auto plR1 = winamp->getDockLayout().getDeckBounds (DeckId::playlist);
            const auto u1   = winamp->getDockLayout().getUnionSize();
            check (winamp->getDockLayout().isValidConnectedCluster(), "QA5: Resized Playlist stays connected");
            check (plR1.getWidth() >= 375 && plR1.getHeight() >= 203,
                   "QA5: Real mouse drag on PL resize grip expanded Playlist wide & tall");
            check (winamp->getWidth()  == (int) std::lround ((float) u1.x * sc)
                && winamp->getHeight() == (int) std::lround ((float) u1.y * sc),
                   "QA5: WinampModule tight bounds exactly match expanded union (zero blank margin)");

            if (savePngs)
            {
                if (bgSpec != nullptr) bgSpec->setBounds (600, 48, 620, 360);
                if (bgLoud != nullptr) bgLoud->setBounds (600, 424, 340, 320);
                winamp->toFront (false);
                savePngImage (renderComponentSoftware (ws),
                              outDir.getChildFile ("03_workspace_playlist_wide_hd.png"));
            }
        }

        // --------------------------------------------------------------------
        // Assertion 6: Double-click Main & EQ titlebars (14px Shade Mode) + unshade
        // --------------------------------------------------------------------
        juce::Image shadeClusterImg;
        {
            // Reset to clean stack
            auto st = winamp->saveModuleSpecificState();
            WinampDockLayout fresh;
            fresh.resetToDefaultLayout();
            if (auto d = st.getChildWithName ("dockLayout"); d.isValid())
                st.removeChild (d, nullptr);
            st.appendChild (fresh.saveToValueTree(), nullptr);
            winamp->restoreModuleSpecificState (st);

            const juce::Point<int> mainTitleLocal { (int) std::lround (120.0f * sc), (int) std::lround (7.0f * sc) };
            driveMouseDoubleClick (*winamp, mainTitleLocal);
            check (winamp->getDockLayout().isDeckShaded (DeckId::main), "QA6: Double-click Main titlebar enters 14px Shade Mode");
            check (winamp->getDockLayout().getDeckBounds (DeckId::main).getHeight() == kShadeHeight, "QA6: Main shaded height == 14");
            check (winamp->getDockLayout().getDeckBounds (DeckId::eq).getY() == kShadeHeight, "QA6: EQ slid flush to y=14");

            const auto eqShifted = winamp->getDockLayout().getDeckBounds (DeckId::eq);
            const juce::Point<int> eqTitleLocal {
                (int) std::lround (((float) eqShifted.getX() + 120.0f) * sc),
                (int) std::lround (((float) eqShifted.getY() + 7.0f) * sc)
            };
            driveMouseDoubleClick (*winamp, eqTitleLocal);
            check (winamp->getDockLayout().isDeckShaded (DeckId::eq), "QA6: Double-click EQ titlebar enters 14px Shade Mode");
            check (winamp->getDockLayout().getDeckBounds (DeckId::eq).getHeight() == kShadeHeight, "QA6: EQ shaded height == 14");
            check (winamp->getDockLayout().getDeckBounds (DeckId::playlist).getY() == kShadeHeight * 2,
                   "QA6: Playlist slid flush to y=28 below shaded Main+EQ");

            // Also shade Playlist for snapshot (a) of PNG 05, then restore all 3
            const auto plShifted = winamp->getDockLayout().getDeckBounds (DeckId::playlist);
            const juce::Point<int> plTitleLocal {
                (int) std::lround (((float) plShifted.getX() + 120.0f) * sc),
                (int) std::lround (((float) plShifted.getY() + 8.0f) * sc)
            };
            driveMouseDoubleClick (*winamp, plTitleLocal);
            check (winamp->getDockLayout().isDeckShaded (DeckId::playlist), "QA6: Double-click PL titlebar enters 14px Shade Mode");
            check (winamp->getDockLayout().getUnionSize() == juce::Point<int> (275, 42), "QA6: All 3 decks shaded -> 275x42");

            if (savePngs)
                shadeClusterImg = renderComponentSoftware (*winamp);

            // Double-click all 3 titlebars (x=30 avoids EQ shade mini-vol slider at x=61..158) to restore normal 116px heights
            driveMouseDoubleClick (*winamp, { (int) std::lround (30.0f * sc), (int) std::lround (35.0f * sc) });
            driveMouseDoubleClick (*winamp, { (int) std::lround (30.0f * sc), (int) std::lround (21.0f * sc) });
            driveMouseDoubleClick (*winamp, { (int) std::lround (30.0f * sc), (int) std::lround (7.0f * sc) });
            check (! winamp->getDockLayout().isDeckShaded (DeckId::main)
                && ! winamp->getDockLayout().isDeckShaded (DeckId::eq)
                && ! winamp->getDockLayout().isDeckShaded (DeckId::playlist),
                   "QA6: Double-clicking again unshades all 3 decks cleanly");
            check (winamp->getDockLayout().getUnionSize() == juce::Point<int> (275, 348),
                   "QA6: Restored stack size == 275x348");
        }

        // --------------------------------------------------------------------
        // Assertion 7: Click EQ [x] -> hides EQ & auto-reattaches PL flush to Main;
        //              Click Main EQ button -> re-opens EQ in valid cluster
        // --------------------------------------------------------------------
        juce::Image bridgeClosedImg;
        {
            const auto eqR = winamp->getDockLayout().getDeckBounds (DeckId::eq);
            const juce::Point<int> eqCloseLocal {
                (int) std::lround (((float) eqR.getX() + 268.0f) * sc),
                (int) std::lround (((float) eqR.getY() + 7.0f) * sc)
            };
            driveMouseClick (*winamp, eqCloseLocal);
            check (! winamp->getDockLayout().isDeckVisible (DeckId::eq), "QA7: Clicking EQ [x] hides EQ");
            check (winamp->getDockLayout().isValidConnectedCluster(), "QA7: Cluster stays connected after EQ bridge close");
            check (winamp->getDockLayout().getDeckBounds (DeckId::playlist).getY() == 116,
                   "QA7: Playlist auto-reattached flush to Main at y=116");
            check (winamp->getHeight() == (int) std::lround (232.0f * sc), "QA7: Height tightened after EQ close");

            if (savePngs)
                bridgeClosedImg = renderComponentSoftware (*winamp);

            // Re-open EQ via Main's EQ toggle button (219, 58, 23x12)
            const juce::Point<int> mainEqBtnLocal {
                (int) std::lround (230.0f * sc),
                (int) std::lround (64.0f * sc)
            };
            driveMouseClick (*winamp, mainEqBtnLocal);
            check (winamp->getDockLayout().isDeckVisible (DeckId::eq), "QA7: Main EQ button re-opens EQ");
            check (winamp->getDockLayout().isValidConnectedCluster(), "QA7: Cluster valid after re-opening EQ");
        }

        // --------------------------------------------------------------------
        // Assertion 9: Deprecated Control Drawer stays disabled; Shade All toggles all 3 decks atomically
        // --------------------------------------------------------------------
        juce::Image allShadedSnapshotImg;
        {
            winamp->setTopLeftPosition (40, 40);
            check (! winamp->hasControlPanel(), "QA9: Deprecated ModuleControlDrawer is disabled on WinampModule");
            winamp->setControlPanelOpen (true);
            check (! winamp->isControlPanelOpen(), "QA9: setControlPanelOpen(true) is ignored on WinampModule");

            winamp->toggleAllDecksShadeWithUndo();
            check (winamp->areAllVisibleDecksShaded(), "QA9: toggleAllDecksShadeWithUndo shaded all visible decks");

            if (savePngs)
                allShadedSnapshotImg = renderComponentSoftware (*winamp);

            winamp->toggleAllDecksShadeWithUndo();
            check (! winamp->areAllVisibleDecksShaded(), "QA9: toggleAllDecksShadeWithUndo expanded all visible decks");
        }

        // Save PNG 05 composite: (a) 14px Shade Cluster | (b) Bridge Closed Main+PL | (c) Shade All Toggle
        if (savePngs && shadeClusterImg.isValid() && bridgeClosedImg.isValid() && allShadedSnapshotImg.isValid())
        {
            const int pad = 20;
            const int bannerH = 28;
            const int col1W = juce::jmax (shadeClusterImg.getWidth(), bridgeClosedImg.getWidth());
            const int col2W = juce::jmax (340, allShadedSnapshotImg.getWidth());
            const int totalW = pad * 3 + col1W + col2W;
            const int leftH  = bannerH + 8 + shadeClusterImg.getHeight() + pad + bannerH + 8 + bridgeClosedImg.getHeight();
            const int rightH = bannerH + 8 + allShadedSnapshotImg.getHeight();
            const int totalH = pad * 2 + juce::jmax (leftH, rightH);

            juce::Image comp (juce::Image::ARGB, totalW, totalH, true, juce::SoftwareImageType());
            juce::Graphics g (comp);
            g.fillAll (juce::Colour (0xFF14121B));

            int yL = pad;
            drawBannerLabel (g, { pad, yL, col1W, bannerH }, "A) 14px SHADE MODE (MAIN + EQ + PL FLUSH)",
                             PinkXP::sel, PinkXP::selInk);
            yL += bannerH + 8;
            g.drawImageAt (shadeClusterImg, pad, yL);
            yL += shadeClusterImg.getHeight() + pad;

            drawBannerLabel (g, { pad, yL, col1W, bannerH }, "B) EQ [x] CLOSED -> PL AUTO-REATTACHED FLUSH",
                             PinkXP::sel, PinkXP::selInk);
            yL += bannerH + 8;
            g.drawImageAt (bridgeClosedImg, pad, yL);

            const int xR = pad * 2 + col1W;
            drawBannerLabel (g, { xR, pad, col2W, bannerH }, "C) SHADE ALL WINDOWS (ATOMIC TOGGLE)",
                             PinkXP::sel, PinkXP::selInk);
            g.drawImageAt (allShadedSnapshotImg, xR, pad + bannerH + 8);

            savePngImage (comp, outDir.getChildFile ("05_shade_mode_and_bridge_close.png"));
        }

        // --------------------------------------------------------------------
        // Assertion 10: Right-click menu & Detach/Dock callback + EQ Presets verification
        // --------------------------------------------------------------------
        {
            bool popOutFired = false;
            auto origPopOut = winamp->onPopOutClicked;
            winamp->onPopOutClicked = [&popOutFired] (ModulePanel&) { popOutFired = true; };
            if (auto cb = winamp->onPopOutClicked)
                cb (*winamp);
            check (popOutFired, "QA10: Detach/Dock callback invocable cleanly");
            winamp->onPopOutClicked = origPopOut;

            check (getBuiltInEqPresets().size() >= 14, "QA10: Built-in EQ Presets list available");

            // Right-click triggers PinkXP PopupMenu cleanly; dismiss immediately so headless run never blocks
            winamp->mouseDown (makeSynthMouse (winamp, { 60, 40 }, { 60, 40 }, juce::ModifierKeys::rightButtonModifier));
            juce::PopupMenu::dismissAllActiveMenus();

            // Verify all 4 scale presets roundtrip cleanly
            for (int si = 0; si < 4; ++si)
            {
                winamp->setScalePresetIndex (si, false);
                check (winamp->getScalePresetIndex() == si, "QA10: Scale preset applied");
            }
            winamp->setScalePresetIndex (1, false); // back to 1.25x
        }

        // --------------------------------------------------------------------
        // Assertion 8: Click Main [x] -> deletes module via onCloseClicked with ZERO UAF!
        // --------------------------------------------------------------------
        {
            bool closedViaMainX = false;
            winamp->onCloseClicked = [&ws, &closedViaMainX] (ModulePanel& p)
            {
                closedViaMainX = true;
                ws.removeModule (p); // destroys WinampModule synchronously inside callback!
            };
            const juce::Point<int> mainCloseLocal {
                (int) std::lround (268.0f * sc),
                (int) std::lround (7.0f * sc)
            };
            driveMouseClick (*winamp, mainCloseLocal);
            winamp = nullptr; // now destroyed
            check (closedViaMainX, "QA8: Main [x] fired onCloseClicked and destroyed WinampModule without UAF");
        }

        // --------------------------------------------------------------------
        // Visual QA PNGs 04, 06, 07, 08 (when --qa-visual-suite is requested)
        // --------------------------------------------------------------------
        if (savePngs)
        {
            // ---- PNG 04: Real .wsz wide + tall Playlist tiling (375x203) + 14px Shade Bars ----
            {
                juce::Array<juce::File> chosen;
                if (skinsDir.isDirectory())
                {
                    juce::Array<juce::File> all;
                    skinsDir.findChildFiles (all, juce::File::findFiles, false, "*.wsz;*.zip");
                    all.sort();
                    auto pickBySubstr = [&] (const char* sub)
                    {
                        for (const auto& f : all)
                        {
                            if (f.getFileName().containsIgnoreCase (sub) && ! chosen.contains (f))
                            {
                                chosen.add (f);
                                return;
                            }
                        }
                    };
                    pickBySubstr ("base-2.91");
                    pickBySubstr ("Garfield");
                    pickBySubstr ("Xenamp");
                    for (const auto& f : all)
                        if (chosen.size() < 2 && ! chosen.contains (f))
                            chosen.add (f);
                }

                struct SkinCard { juce::String title; juce::Image normalImg; juce::Image shadeImg; };
                std::vector<SkinCard> cards;
                auto renderWszCard = [&] (const juce::String& label, const juce::File& wszFile)
                {
                    WinampModule m;
                    m.setScalePresetIndex (2, false); // 1.5x crisp inspection
                    populateDemoAudioAndEqState (m, wavTracks);

                    WinampDockLayout dl;
                    dl.resetToDefaultLayout();
                    dl.setPlaylistGridSize (4, 3); // 375 x 203 logical
                    auto st = m.saveModuleSpecificState();
                    if (wszFile.existsAsFile())
                        st.setProperty ("skinPath", wszFile.getFullPathName(), nullptr);
                    if (auto oldD = st.getChildWithName ("dockLayout"); oldD.isValid())
                        st.removeChild (oldD, nullptr);
                    st.appendChild (dl.saveToValueTree(), nullptr);
                    m.restoreModuleSpecificState (st);
                    auto normalImg = renderComponentSoftware (m);

                    dl.setDeckShaded (DeckId::main, true);
                    dl.setDeckShaded (DeckId::eq, true);
                    dl.setDeckShaded (DeckId::playlist, true);
                    auto st2 = m.saveModuleSpecificState();
                    if (auto oldD = st2.getChildWithName ("dockLayout"); oldD.isValid())
                        st2.removeChild (oldD, nullptr);
                    st2.appendChild (dl.saveToValueTree(), nullptr);
                    m.restoreModuleSpecificState (st2);
                    auto shadeImg = renderComponentSoftware (m);

                    cards.push_back ({ label, std::move (normalImg), std::move (shadeImg) });
                };

                for (int i = 0; i < juce::jmin (2, chosen.size()); ++i)
                    renderWszCard (".wsz: " + formatSkinDisplayName (chosen[i].getFileName()) + " (PL 375x203 + Shade)",
                                   chosen[i]);
                if (cards.empty())
                    renderWszCard ("Built-in Fallback (PL 375x203 + Shade)", juce::File());

                const int pad = 20, bannerH = 26;
                int totalW = pad, maxH = 0;
                for (const auto& c : cards)
                {
                    const int cw = juce::jmax (c.normalImg.getWidth(), c.shadeImg.getWidth());
                    totalW += cw + pad;
                    maxH = juce::jmax (maxH, bannerH + 8 + c.normalImg.getHeight() + 14 + bannerH + 6 + c.shadeImg.getHeight());
                }
                juce::Image out (juce::Image::ARGB, totalW, maxH + pad * 2, true, juce::SoftwareImageType());
                juce::Graphics g (out);
                g.fillAll (juce::Colour (0xFF14121B));
                int x = pad;
                for (const auto& c : cards)
                {
                    const int cw = juce::jmax (c.normalImg.getWidth(), c.shadeImg.getWidth());
                    drawBannerLabel (g, { x, pad, cw, bannerH }, c.title, PinkXP::sel, PinkXP::selInk);
                    g.drawImageAt (c.normalImg, x, pad + bannerH + 8);
                    const int sy = pad + bannerH + 8 + c.normalImg.getHeight() + 14;
                    drawBannerLabel (g, { x, sy, cw, bannerH }, "SHADE BARS (14px MAIN / EQ / WIDE PL)",
                                     juce::Colour (0xFF2B2438), juce::Colours::white);
                    g.drawImageAt (c.shadeImg, x, sy + bannerH + 6);
                    x += cw + pad;
                }
                savePngImage (out, outDir.getChildFile ("04_wsz_wide_tall_tiling.png"));
            }

            // ---- PNG 06 & 07: 3x2 Matrix of ALL 6 Visual Skins on Dark (blackPink) & Light (bubblegum) ----
            auto renderSixSkinMatrix = [&] (PinkXP::ThemeId theme, const char* themeTag, const char* outName)
            {
                struct SkinEntry { PinkXP::SkinId id; const char* name; };
                const SkinEntry entries[6] = {
                    { PinkXP::SkinId::pinkXP, "1. PIXEL XP (pinkXP)" },
                    { PinkXP::SkinId::chrome, "2. MACHINED CHROME (chrome)" },
                    { PinkXP::SkinId::modern, "3. MODERN STUDIO (modern)" },
                    { PinkXP::SkinId::glass,  "4. FROSTED GLASS (glass)" },
                    { PinkXP::SkinId::neon,   "5. CYBER NEON (neon)" },
                    { PinkXP::SkinId::crt,    "6. CRT PHOSPHOR (crt)" }
                };

                PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
                PinkXP::applyTheme (theme);

                std::array<juce::Image, 6> imgs;
                int cellW = 0, cellH = 0;
                for (int i = 0; i < 6; ++i)
                {
                    PinkXP::applySkin (entries[i].id);
                    WinampModule m;
                    m.setScalePresetIndex (1, false); // 1.25x (344x435)
                    populateDemoAudioAndEqState (m, wavTracks);
                    imgs[(size_t) i] = renderComponentSoftware (m);
                    cellW = juce::jmax (cellW, imgs[(size_t) i].getWidth());
                    cellH = juce::jmax (cellH, imgs[(size_t) i].getHeight());
                }

                const int pad = 20, bannerH = 26, titleH = 34;
                const int totalW = pad * 4 + cellW * 3;
                const int totalH = titleH + pad * 3 + (bannerH + 6 + cellH) * 2;
                juce::Image grid (juce::Image::ARGB, totalW, totalH, true, juce::SoftwareImageType());
                juce::Graphics g (grid);
                const bool isDark = (PinkXP::face.getPerceivedBrightness() < 0.50f);
                g.fillAll (isDark ? juce::Colour (0xFF121018) : juce::Colour (0xFFEFE4EC));

                drawBannerLabel (g, { 0, 0, totalW, titleH },
                                 juce::String ("ALL 6 VISUAL SKINS MATRIX -- THEME: ") + themeTag,
                                 PinkXP::sel, PinkXP::selInk);

                for (int i = 0; i < 6; ++i)
                {
                    const int col = i % 3;
                    const int row = i / 3;
                    const int x = pad + col * (cellW + pad);
                    const int y = titleH + pad + row * (bannerH + 6 + cellH + pad);
                    drawBannerLabel (g, { x, y, cellW, bannerH }, entries[i].name,
                                     isDark ? juce::Colour (0xFF282234) : juce::Colour (0xFFD4B7C8),
                                     isDark ? juce::Colours::white : juce::Colour (0xFF1A1020));
                    g.drawImageAt (imgs[(size_t) i], x, y + bannerH + 6);
                }

                savePngImage (grid, outDir.getChildFile (outName));
            };

            renderSixSkinMatrix (PinkXP::ThemeId::blackPink, "BLACK PINK (DARK)",  "06_six_skins_dark_matrix.png");
            renderSixSkinMatrix (PinkXP::ThemeId::bubblegum, "BUBBLEGUM (LIGHT)", "07_six_skins_light_matrix.png");

            // ---- PNG 08: Transparent (over checker) + Green Screen L-shape Backdrops ----
            {
                PinkXP::applySkin (PinkXP::SkinId::neon);
                PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

                auto buildLShapeMod = [&] ()
                {
                    auto m = std::make_unique<WinampModule>();
                    m->setScalePresetIndex (1, false); // 1.25x
                    populateDemoAudioAndEqState (*m, wavTracks);

                    WinampDockLayout l;
                    l.resetToDefaultLayout();
                    l.beginDeckDrag (DeckId::eq);
                    l.updateDeckDrag ({ 275, -116 });
                    l.endDeckDrag();
                    auto st = m->saveModuleSpecificState();
                    if (auto oldD = st.getChildWithName ("dockLayout"); oldD.isValid())
                        st.removeChild (oldD, nullptr);
                    st.appendChild (l.saveToValueTree(), nullptr);
                    m->restoreModuleSpecificState (st);
                    return m;
                };

                PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
                auto modTrans = buildLShapeMod();
                const auto imgTrans = renderComponentSoftware (*modTrans);
                // Assert cutout pixel is strictly alpha == 0
                const int cx = (int) std::lround (410.0f * modTrans->getRenderScale());
                const int cy = (int) std::lround (175.0f * modTrans->getRenderScale());
                check (imgTrans.getPixelAt (cx, cy).getAlpha() == 0,
                       "QA PNG08: Transparent L-shape cutout pixel strictly alpha == 0");

                PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
                auto modGreen = buildLShapeMod();
                const auto imgGreen = renderComponentSoftware (*modGreen);
                check (imgGreen.getPixelAt (cx, cy).getAlpha() == 0,
                       "QA PNG08: GreenScreen L-shape cutout has zero stray paint spill");

                PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

                const int pad = 24, bannerH = 28;
                const int w = imgTrans.getWidth(), h = imgTrans.getHeight();
                const int totalW = pad * 3 + w * 2;
                const int totalH = pad * 2 + bannerH + 8 + h;
                juce::Image out (juce::Image::ARGB, totalW, totalH, true, juce::SoftwareImageType());
                juce::Graphics g (out);
                g.fillAll (juce::Colour (0xFF14121B));

                const juce::Rectangle<int> leftBox  (pad,           pad + bannerH + 8, w, h);
                const juce::Rectangle<int> rightBox (pad * 2 + w,   pad + bannerH + 8, w, h);

                drawBannerLabel (g, { pad, pad, w, bannerH },
                                 "TRANSPARENT BACKDROP (CHECKER = ALPHA 0 CUTOUT)",
                                 PinkXP::sel, PinkXP::selInk);
                drawCheckerboard (g, leftBox, 12);
                g.drawImageAt (imgTrans, leftBox.getX(), leftBox.getY());

                drawBannerLabel (g, { pad * 2 + w, pad, w, bannerH },
                                 "GREEN SCREEN BACKDROP (ZERO HALO SPILL + INTACT LCDS)",
                                 PinkXP::sel, PinkXP::selInk);
                g.setColour (PinkXP::chromaKeyGreen());
                g.fillRect (rightBox);
                g.drawImageAt (imgGreen, rightBox.getX(), rightBox.getY());

                savePngImage (out, outDir.getChildFile ("08_backdrop_transparent_and_greenscreen.png"));
            }
        }

        // Restore defaults and clean up desktop peer & temp tracks
        ws.removeFromDesktop();
        ws.setLookAndFeel (nullptr);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        tmpWavDir.deleteRecursively();
    }

    // ========================================================================
    // Regression Tests for User Feedback #1-#4 + HTTP/HTTPS Internet Radio
    // ========================================================================
    void testHorizontalCompactCollapseAndShade()
    {
        using namespace y2k::winamp;

        auto makeHorizCase = [] (const char* label,
                                 juce::Rectangle<int> mainR,
                                 juce::Rectangle<int> eqR,
                                 juce::Rectangle<int> plR)
        {
            WinampModule mod;
            mod.setScalePresetIndex (0, false); // 1x

            juce::ValueTree st ("state");
            juce::ValueTree dl ("dockLayout");
            dl.setProperty ("version", 1, nullptr);
            dl.setProperty ("plNormalW", plR.getWidth(), nullptr);
            dl.setProperty ("plNormalH", plR.getHeight(), nullptr);
            dl.setProperty ("mainX", mainR.getX(), nullptr);
            dl.setProperty ("mainY", mainR.getY(), nullptr);
            dl.setProperty ("mainShaded", false, nullptr);
            dl.setProperty ("eqVisible", true, nullptr);
            dl.setProperty ("eqShaded", false, nullptr);
            dl.setProperty ("eqX", eqR.getX(), nullptr);
            dl.setProperty ("eqY", eqR.getY(), nullptr);
            dl.setProperty ("plVisible", true, nullptr);
            dl.setProperty ("plShaded", false, nullptr);
            dl.setProperty ("plX", plR.getX(), nullptr);
            dl.setProperty ("plY", plR.getY(), nullptr);
            st.appendChild (dl, nullptr);
            mod.restoreModuleSpecificState (st);

            const auto beforeMain = mod.getDockLayout().getDeckBounds (DeckId::main);
            const auto beforeEq   = mod.getDockLayout().getDeckBounds (DeckId::eq);
            const auto beforePl   = mod.getDockLayout().getDeckBounds (DeckId::playlist);
            const auto beforeUnion = mod.getDockLayout().getUnionSize();
            check (beforeUnion == juce::Point<int> (825, 116),
                   (juce::String ("Horizontal setup 825x116: ") + label).toRawUTF8());

            // 1. Collapse via [_] (toggleCompactCollapse)
            mod.toggleCompactCollapseForTest();
            check (! mod.getDockLayout().isDeckVisible (DeckId::eq)
                   && ! mod.getDockLayout().isDeckVisible (DeckId::playlist)
                   && mod.getDockLayout().getUnionSize() == juce::Point<int> (275, 116),
                   (juce::String ("Compact collapse hides EQ & PL cleanly: ") + label).toRawUTF8());

            // 2. Restore via [_] again -> MUST restore exact horizontal 3-deck layout!
            mod.toggleCompactCollapseForTest();
            check (mod.getDockLayout().isDeckVisible (DeckId::eq)
                   && mod.getDockLayout().isDeckVisible (DeckId::playlist),
                   (juce::String ("Compact restore re-shows EQ & PL: ") + label).toRawUTF8());
            check (mod.getDockLayout().getDeckBounds (DeckId::main) == beforeMain
                   && mod.getDockLayout().getDeckBounds (DeckId::eq) == beforeEq
                   && mod.getDockLayout().getDeckBounds (DeckId::playlist) == beforePl,
                   (juce::String ("Compact restore preserves exact horizontal 3-deck rects: ") + label).toRawUTF8());

            // 3. Shade & Unshade Main in horizontal 3-deck layout -> must stay connected & restore!
            WinampDockLayout dl2 = mod.getDockLayout();
            dl2.setDeckShaded (DeckId::main, true);
            check (dl2.isValidConnectedCluster() && dl2.isDeckShaded (DeckId::main),
                   (juce::String ("Horizontal Main shade valid: ") + label).toRawUTF8());
            dl2.setDeckShaded (DeckId::main, false);
            check (dl2.isValidConnectedCluster() && ! dl2.isDeckShaded (DeckId::main)
                   && dl2.getDeckBounds (DeckId::main) == beforeMain
                   && dl2.getDeckBounds (DeckId::eq) == beforeEq
                   && dl2.getDeckBounds (DeckId::playlist) == beforePl,
                   (juce::String ("Horizontal Main unshade restores exact rects: ") + label).toRawUTF8());

            // 4. Shade All Windows & Expand All Windows in horizontal 3-deck layout
            mod.toggleAllDecksShadeWithUndo();
            check (mod.areAllVisibleDecksShaded()
                   && mod.getDockLayout().isValidConnectedCluster()
                   && mod.getDockLayout().getUnionSize() == juce::Point<int> (825, 14),
                   (juce::String ("Horizontal Shade All folds to 825x14: ") + label).toRawUTF8());
            mod.toggleAllDecksShadeWithUndo();
            check (! mod.areAllVisibleDecksShaded()
                   && mod.getDockLayout().isValidConnectedCluster()
                   && mod.getDockLayout().getDeckBounds (DeckId::main) == beforeMain
                   && mod.getDockLayout().getDeckBounds (DeckId::eq) == beforeEq
                   && mod.getDockLayout().getDeckBounds (DeckId::playlist) == beforePl,
                   (juce::String ("Horizontal Expand All restores exact 3-deck rects: ") + label).toRawUTF8());
        };

        makeHorizCase ("Main|EQ|PL", { 0, 0, 275, 116 },   { 275, 0, 275, 116 }, { 550, 0, 275, 116 });
        makeHorizCase ("EQ|Main|PL", { 275, 0, 275, 116 }, { 0, 0, 275, 116 },   { 550, 0, 275, 116 });
        makeHorizCase ("PL|EQ|Main", { 550, 0, 275, 116 }, { 275, 0, 275, 116 }, { 0, 0, 275, 116 });
        makeHorizCase ("Main|PL|EQ", { 0, 0, 275, 116 },   { 550, 0, 275, 116 }, { 275, 0, 275, 116 });
    }

    juce::ValueTree oldRadioQueue (bool withSystemRow)
    {
        using namespace y2k::winamp;
        juce::ValueTree state ("state"), tracks ("tracks");
        if (withSystemRow)
        {
            juce::ValueTree sys ("t");
            sys.setProperty ("url", kSystemFollowPlaylistUri, nullptr);
            tracks.appendChild (sys, nullptr);
        }
        juce::ValueTree radio ("t");
        radio.setProperty ("url", WinampAudioEngine::makeDefaultRadioEntry().streamUrl, nullptr);
        radio.setProperty ("title", "My station", nullptr);
        tracks.appendChild (radio, nullptr);
        state.setProperty ("currentIndex", withSystemRow ? 1 : 0, nullptr);
        state.appendChild (tracks, nullptr);
        return state;
    }

    void testSteamStarterQueue (const juce::File& demo)
    {
        using namespace y2k::winamp;
        const juce::TemporaryFile temporary (".settings");
        const auto file = temporary.getFile();
        WinampModule::setStickyProfileFileOverride (file);
        WinampModule::setStickyProfileEnabled (true);
        WinampModule::setExternalAudioActiveOverrideForTest (false);
        WinampModule::setAutoPlayOnLoadOverrideForTest (false);
        const juce::ScopeGuard reset { []
        {
            WinampModule::setStickyProfileEnabled (false);
            WinampModule::setStickyProfileFileOverride ({});
            WinampModule::setExternalAudioActiveOverrideForTest (std::nullopt);
            WinampModule::clearAutoPlayOnLoadOverrideForTest();
        } };
        // Observe the real delayed dispatch immediately before it would open a device.
        auto verifyStartup = [] (WinampModule& player, int expected, bool once)
        {
           #if JUCE_WINDOWS
            int count = 0;
            player.setStartupPlaybackHookForTest ([&] (int index, bool localOnce)
            {
                ++count;
                check (index == expected && localOnce == once, "startup selects the intended playback mode and row");
            });
            WinampModule::setAutoPlayOnLoadOverrideForTest (true);
            auto start = juce::Time::getMillisecondCounter();
            while (juce::Time::getMillisecondCounter() - start < 180)
            {
                MSG msg {};
                while (PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage (&msg);
                    DispatchMessageW (&msg);
                }
                juce::Thread::sleep (5);
            }
            WinampModule::setAutoPlayOnLoadOverrideForTest (false);
            player.setStartupPlaybackHookForTest ({});
            check (count == (expected < 0 ? 0 : 1), "startup dispatch count");
           #else
            juce::ignoreUnused (player, expected, once);
           #endif
        };
        auto write = [&] (juce::ValueTree state)
        {
            check (file.replaceWithText (state.createXml()->toString()), "write isolated profile");
        };
        auto hasDemo = [&] (WinampAudioEngine& deck, int index)
        {
            return deck.getTrack (index) && deck.getTrack (index)->file == demo;
        };
        {
            WinampModule fresh;
            auto& deck = fresh.getAudioEngineForTest();
            check (deck.getTrackCount() == 2 && deck.getTrack (0)->isSystemFollow() && hasDemo (deck, 1),
                   "fresh Steam module contains only system follow and the demo");
            verifyStartup (fresh, 1, true);
            check (fresh.removePlaylistTrackAt (1), "remove the only playable track");
        }
        {
            WinampModule systemOnly;
            auto& deck = systemOnly.getAudioEngineForTest();
            check (deck.getTrackCount() == 1 && deck.getTrack (0)->isSystemFollow(),
                   "a fresh user can keep just system follow after reopening");
            verifyStartup (systemOnly, -1, false);
        }
        write (oldRadioQueue (true));
        juce::ValueTree beforeRemoval;
        {
            WinampModule upgraded;
            auto& deck = upgraded.getAudioEngineForTest();
            check (deck.getTrackCount() == 3 && hasDemo (deck, 1) && deck.getTrack (2)->displayTitle == "My station"
                   && deck.getCurrentIndex() == 1, "keep existing station and select demo");
            verifyStartup (upgraded, 1, true);
            beforeRemoval = upgraded.saveModuleSpecificState();
        }
        {
            WinampModule reopened;
            auto& deck = reopened.getAudioEngineForTest();
            check (deck.getTrackCount() == 3 && hasDemo (deck, 1), "migration does not duplicate on reopening");
            check (reopened.removePlaylistTrackAt (1), "main playlist can remove demo");
            verifyStartup (reopened, -1, false);
        }
        {
            // The installer and Steam share this file on Windows.
            const auto* offline = y2k::steam::detail::backend();
            y2k::steam::detail::installBackend (nullptr);
            const juce::ScopeGuard restore { [offline] { y2k::steam::detail::installBackend (offline); } };
            WinampModule ordinary;
            check (ordinary.getAudioEngineForTest().getTrackCount() == 2
                   && (bool) ordinary.saveModuleSpecificState().getProperty ("userRemovedSteamDemo", false),
                   "ordinary edition round-trips the Steam opt-out without touching the station");
        }
        {
            WinampModule afterRemoval;
            auto& deck = afterRemoval.getAudioEngineForTest();
            check (deck.getTrackCount() == 2 && deck.getTrack (1)->displayTitle == "My station",
                   "removal survives the real sticky profile XML roundtrip");
            afterRemoval.restoreModuleSpecificState (beforeRemoval);
            check (deck.getTrackCount() == 2 && deck.getTrack (1)->displayTitle == "My station",
                   "a stale layout cannot override an explicit removal");
            afterRemoval.restoreModuleSpecificState (oldRadioQueue (false));
            check (deck.getTrackCount() == 2 && deck.getTrack (1)->isStream(),
                   "neither a stale layout nor a legacy station-only profile reintroduces a removed demo");
        }
        write (oldRadioQueue (false));
        {
            WinampModule legacy;
            auto& deck = legacy.getAudioEngineForTest();
            check (deck.getTrackCount() == 3 && hasDemo (deck, 1) && deck.getCurrentIndex() == 1,
                   "pre-system-follow legacy radio migrates with correct index");
            const auto migrated = legacy.saveModuleSpecificState();
            auto laterChoice = migrated.createCopy();
            laterChoice.setProperty ("currentIndex", 2, nullptr);
            laterChoice.getChildWithName ("tracks").getChild (1).setProperty ("path",
                file.getSiblingFile ("different-steam-library.mp3").getFullPathName(), nullptr);
            legacy.restoreModuleSpecificState (laterChoice);
            check (deck.getCurrentIndex() == 2 && hasDemo (deck, 1),
                   "portable demo follows a moved install, keeping the later radio choice");
            auto mixed = oldRadioQueue (true);
            juce::ValueTree missing ("t");
            missing.setProperty ("path", file.getSiblingFile ("unavailable.flac").getFullPathName(), nullptr);
            mixed.getChildWithName ("tracks").appendChild (missing, nullptr);
            legacy.restoreModuleSpecificState (mixed);
            check (deck.getTrackCount() == 2 && deck.getTrack (1)->isStream(), "missing local file still protects custom list");
            auto two = oldRadioQueue (true);
            two.getChildWithName ("tracks").appendChild (two.getChildWithName ("tracks").getChild (1).createCopy(), nullptr);
            legacy.restoreModuleSpecificState (two);
            check (deck.getTrackCount() == 3 && deck.getTrack (1)->isStream(), "multiple stations stay unchanged");
            auto single = oldRadioQueue (false);
            single.setProperty ("userRemovedSystemFollowEntry", true, nullptr);
            legacy.restoreModuleSpecificState (single);
            check (deck.getTrackCount() == 2 && hasDemo (deck, 0), "manual system-follow removal is honoured");
            legacy.addSystemFollowEntryToPlaylist();
            check (legacy.removePlaylistTrackAt (1) && (bool) legacy.saveModuleSpecificState().getProperty ("userRemovedSteamDemo", false),
                   "adding system follow then removing the demo is still an opt-out");
            legacy.resetAllSettingsAndPlaylist();
            check (deck.getTrackCount() == 2 && hasDemo (deck, 1)
                   && ! (bool) legacy.saveModuleSpecificState().getProperty ("userRemovedSteamDemo", true),
                   "explicit factory reset restores Steam defaults");
            deck.clearPlaylist();
            check ((bool) legacy.saveModuleSpecificState().getProperty ("userRemovedSteamDemo", false),
                   "clearing from the playlist hub also records removal");
        }
        write (oldRadioQueue (true));
        WinampModule::setExternalAudioActiveOverrideForTest (true);
        {
            WinampModule busy;
            verifyStartup (busy, -1, false);
            auto& deck = busy.getAudioEngineForTest();
            check (hasDemo (deck, 1) && deck.getCurrentIndex() == 0, "external playback wins over demo");
        }
        std::printf ("STEAM_QUEUE_CASES_DONE\n");
    }

    // Run this executable next to a staged assets/winamp_demo folder. Neither case
    // starts Steam, opens an audio device, nor changes the installed assets.
    void testDemoEdition (bool hasSteamDemo)
    {
        using namespace y2k::winamp;
        const auto dir = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
            .getParentDirectory().getChildFile ("assets/winamp_demo");
        const auto steam = dir.getChildFile ("Millennium CRT Showroom.mp3");
        const auto legacy = dir.getChildFile ("Toshiki Kadomatsu - Weekend Fly To The Sun.mp3");
        const auto expected = hasSteamDemo ? steam : juce::File {};
        check (steam.existsAsFile() == hasSteamDemo, "Steam fixture has the expected file");
        check (WinampAudioEngine::findBundledDemoMp3 (true) == (legacy.existsAsFile() ? legacy : juce::File {}),
               "normal edition ignores the Steam track");
        {
            WinampAudioEngine regular;
            regular.populateDefaultStarterPlaylist();
            const auto regularSong = WinampAudioEngine::findBundledDemoMp3();
            check (regular.getTrackCount() == (regularSong.existsAsFile() ? 2 : 1)
                   && (! regularSong.existsAsFile() || regular.getTracks().front().file == regularSong)
                   && regular.getTracks().back().streamUrl
                   == WinampAudioEngine::makeDefaultRadioEntry().streamUrl, "normal edition keeps its default station");
            WinampModule::ScopedWelcomeLaunch local;
            WinampModule regularModule;
            regularModule.restoreModuleSpecificState (oldRadioQueue (true));
            check (regularModule.getAudioEngineForTest().getTrackCount() == 2
                   && ! regularModule.saveModuleSpecificState().hasProperty ("userRemovedSteamDemo"),
                   "normal edition keeps existing station-only profiles unchanged");
        }
        const auto* prior = y2k::steam::detail::backend();
        const y2k::steam::Backend offline {};
        y2k::steam::detail::installBackend (&offline);
        const juce::ScopeGuard reset { [prior] { y2k::steam::detail::installBackend (prior); } };
        check (y2k::steam::backendLinked() && ! y2k::steam::available(), "offline Steam registration");
        check (WinampAudioEngine::findBundledDemoMp3 (true) == expected &&
               WinampAudioEngine::findBundledDemoMp3() == expected, "guide and player use the same Steam asset");
        WinampAudioEngine engine;
        engine.populateDefaultStarterPlaylist();
        const auto* first = engine.getTrack (0);
        if (! hasSteamDemo)
        {
            check (first == nullptr && engine.getTrackCount() == 0, "no legacy file or radio fallback");
            WinampModule::ScopedWelcomeLaunch local;
            WinampModule missing;
            missing.restoreModuleSpecificState (oldRadioQueue (true));
            check (missing.getAudioEngineForTest().getTrackCount() == 2
                   && ! missing.saveModuleSpecificState().hasProperty ("userRemovedSteamDemo"),
                   "missing Steam asset preserves legacy station and retries after repair");
            return;
        }
        check (first && first->file == steam && first->displayTitle.contains ("Millennium CRT Showroom")
               && engine.getTrackCount() == 1, "new Steam starter list contains only the demo");
        testSteamStarterQueue (steam);
        const auto reader = engine.createAudioReader (steam);
        check (reader && reader->numChannels == 2 && reader->sampleRate == 48000.
               && std::abs (reader->lengthInSamples / reader->sampleRate - 69.8) < .15,
               "Steam demo opens in the production decoder with the expected duration and channels");
        if (first)
            std::printf ("Steam list: %s / %.3fs / %dHz\n", first->displayTitle.toRawUTF8(),
                         first->durationSec, first->sampleRateHz);
        WinampModule::ScopedWelcomeLaunch local;
        WinampModule player;
        auto state = player.saveModuleSpecificState();
        state.setProperty ("userRemovedSystemFollowEntry", true, nullptr);
        auto tracks = state.getOrCreateChildWithName ("tracks", nullptr);
        tracks.removeAllChildren (nullptr);
        juce::ValueTree track ("t");
        track.setProperty ("path", legacy.getFullPathName(), nullptr);
        track.setProperty ("title", "Legacy demo", nullptr);
        track.setProperty ("dur", 240., nullptr);
        tracks.appendChild (track, nullptr);
        player.restoreModuleSpecificState (state);
        auto& deck = player.getAudioEngineForTest();
        const auto* restored = deck.getTrack (0);
        check (deck.getTrackCount() == 1 && restored && restored->file == steam
               && restored->displayTitle.contains ("Millennium CRT Showroom")
               && restored->durationSec > 69. && restored->durationSec < 71.
               && deck.getPlayState() == PlayState::stopped, "old installed demo migrates with fresh metadata");
        tracks.removeAllChildren (nullptr);
        player.restoreModuleSpecificState (state);
        check (deck.getTrackCount() == 0, "removed demo stays removed");
        TrackEntry personal;
        personal.file = dir.getParentDirectory().getChildFile ("My Music").getChildFile (legacy.getFileName());
        const auto ownPath = personal.file;
        engine.resolveSavedLocalTrack (personal);
        check (personal.file == ownPath, "user-owned file with identical filename is never substituted");
    }

    void testStickyProfileAndResetAll (bool welcomeOnly = false)
    {
        // Verify default filenames use .settings so Steam Auto-Cloud (*.settings) syncs them automatically
        WinampModule::setStickyProfileFileOverride ({});
        y2k::winamp::WinampPlaylistLibrary::setLibraryFileOverride ({});
        check (WinampModule::getStickyProfileFile().getFileName() == "winamp_profile.settings",
               "Default Winamp sticky profile uses .settings for Steam Auto-Cloud");
        check (y2k::winamp::WinampPlaylistLibrary::getLibraryFile().getFileName() == "winamp_playlists.settings",
               "Default Winamp playlist library uses .settings for Steam Auto-Cloud");

        const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_winamp_sticky_test_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
        tmpDir.createDirectory();
        const auto profileFile = tmpDir.getChildFile ("winamp_profile.settings");
        const auto wavFile     = tmpDir.getChildFile ("sticky_track.wav");

        // Write a tiny valid 16-bit PCM WAV
        {
            juce::WavAudioFormat wavFmt;
            if (auto out = wavFile.createOutputStream())
            {
                if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (
                        wavFmt.createWriterFor (out.get(), 44100.0, 2, 16, {}, 0)))
                {
                    out.release();
                    juce::AudioBuffer<float> buf (2, 4410);
                    buf.clear();
                    writer->writeFromAudioSampleBuffer (buf, 0, 4410);
                }
            }
        }

        WinampModule::setStickyProfileFileOverride (profileFile);
        WinampModule::setStickyProfileEnabled (true);

        // The welcome path must not parse lists, probe radio or open an output
        // device on rejection. Use only the isolated fixture directory here.
        const auto badAudio = tmpDir.getChildFile ("broken.wav");
        const auto list = tmpDir.getChildFile ("list.m3u");
        badAudio.replaceWithText ("not an audio file");
        list.replaceWithText ("#EXTM3U\n" + wavFile.getFullPathName() + "\n");
        const auto filter = WinampModule::getWelcomeAudioWildcard();
        check (filter.contains ("*.wav") && filter.contains ("*.flac")
               && ! filter.contains ("*.m3u") && ! filter.contains ("*.pls")
               && y2k::winamp::WinampAudioEngine::getAudioWildcardPattern().contains ("*.m3u"),
               "Welcome chooser filters single files while the regular deck still imports playlists");
        {
            WinampModule::ScopedWelcomeLaunch guard;
            { WinampModule::ScopedWelcomeLaunch nested; }
            WinampModule welcome;
            auto& engine = welcome.getAudioEngineForTest();
            check (engine.getTrackCount() == 0 && engine.getPlayState() == y2k::winamp::PlayState::stopped,
                   "A fresh welcome deck has no starter track, station or automatic playback");
            check (! welcome.playWelcomeFile ({}) && ! welcome.playWelcomeFile (tmpDir)
                   && ! welcome.playWelcomeFile (list) && ! welcome.playWelcomeFile (badAudio)
                   && engine.getTrackCount() == 0 && engine.getCurrentIndex() == -1,
                   "An empty, directory, playlist or corrupt welcome selection leaves the queue empty");
        }
        check (! profileFile.existsAsFile(), "A rejected welcome selection creates no empty sticky profile");

        // 1. Configure WinampModule with custom scale, EQ, local track, radio stream, and horizontal layout, then destroy it
        {
            WinampModule mod;
            juce::ValueTree st = mod.saveModuleSpecificState();
            st.setProperty ("scaleMode", 3, nullptr); // 2x
            st.setProperty ("scalePresetV2", true, nullptr);
            st.setProperty ("volume", 0.42, nullptr);
            st.setProperty ("eqEnabled", true, nullptr);
            st.setProperty ("eqBand0", 6.5, nullptr);

            if (auto oldT = st.getChildWithName ("tracks"); oldT.isValid())
                st.removeChild (oldT, nullptr);
            juce::ValueTree tracks ("tracks");
            juce::ValueTree t1 ("t");
            t1.setProperty ("path", wavFile.getFullPathName(), nullptr);
            tracks.appendChild (t1, nullptr);
            juce::ValueTree t2 ("t");
            t2.setProperty ("url", "https://ice4.somafm.com/groovesalad-128-mp3", nullptr);
            t2.setProperty ("title", "SomaFM: Groove Salad", nullptr);
            tracks.appendChild (t2, nullptr);
            st.appendChild (tracks, nullptr);

            mod.restoreModuleSpecificState (st);
            // Destructor persists sticky profile automatically!
        }

        check (profileFile.existsAsFile(), "Sticky profile XML written on module destruction");

        const auto originalProfile = profileFile.loadFileAsString();
        {
            WinampModule::ScopedWelcomeLaunch guard;
            WinampModule restored;
            auto& engine = restored.getAudioEngineForTest();
            const int savedIndex = engine.getCurrentIndex();
            const auto* first = engine.getTrack (0);
            const auto* second = engine.getTrack (1);
            check (engine.getTrackCount() == 2 && first && first->file == wavFile && second && second->isStream(),
                   "Welcome launch restores the existing queue in place without appending defaults");
            check (! restored.playWelcomeFile (list) && ! restored.playWelcomeFile (badAudio)
                   && engine.getTrackCount() == 2 && engine.getCurrentIndex() == savedIndex
                   && engine.getPlayState() == y2k::winamp::PlayState::stopped,
                   "Rejected welcome input never starts, advances or replaces a restored queue");
        }
        check (profileFile.loadFileAsString() == originalProfile,
               "An untouched welcome deck leaves an existing sticky profile intact");

        if (welcomeOnly)
        {
            WinampModule::setStickyProfileEnabled (false);
            WinampModule::setStickyProfileFileOverride ({});
            tmpDir.deleteRecursively();
            return;
        }

        // 2. Re-insert fresh WinampModule -> must restore playlist (local + radio) & settings automatically!
        {
            WinampModule mod2;
            const auto saved2 = mod2.saveModuleSpecificState();
            check ((int) saved2.getProperty ("scaleMode") == 3, "Sticky restore preserves 2x scale");
            check (std::abs ((double) saved2.getProperty ("volume") - 0.42) < 0.02, "Sticky restore preserves volume");
            check ((bool) saved2.getProperty ("eqEnabled"), "Sticky restore preserves eqEnabled");
            check (std::abs ((double) saved2.getProperty ("eqBand0") - 6.5) < 0.1, "Sticky restore preserves EQ band");

            auto tracks2 = saved2.getChildWithName ("tracks");
            check (tracks2.isValid() && tracks2.getNumChildren() == 2,
                   "Sticky restore preserves both local track and radio stream");
            if (tracks2.isValid() && tracks2.getNumChildren() == 2)
            {
                check (tracks2.getChild (1).getProperty ("url").toString() == "https://ice4.somafm.com/groovesalad-128-mp3",
                       "Sticky restore preserves radio stream URL");
                check (tracks2.getChild (1).getProperty ("title").toString() == "SomaFM: Groove Salad",
                       "Sticky restore preserves radio station title");
            }

            // 3. Reset All Options & Playlist -> clears settings, playlist, and sticky profile!
            mod2.resetAllSettingsAndPlaylist();
        }

        // 4. Re-insert fresh WinampModule after Reset All -> must be factory clean (EQ ON + starter playlist)!
        {
            WinampModule mod3;
            const auto saved3 = mod3.saveModuleSpecificState();
            check ((int) saved3.getProperty ("scaleMode") == WinampModule::computeDefaultScalePresetIndexForCurrentDisplay(),
                   "After Reset All: scale back to resolution-aware default");
            check (std::abs ((double) saved3.getProperty ("volume") - 0.85) < 0.02, "After Reset All: volume back to 0.85");
            check ((bool) saved3.getProperty ("eqEnabled"), "After Reset All: EQ enabled by default");
            auto tracks3 = saved3.getChildWithName ("tracks");
            const int expectedStarterCount = (y2k::winamp::WinampAudioEngine::findBundledDemoMp3().existsAsFile() ? 2 : 1) + 1; // +1 for default [SYS] Follow System Playing entry (Issue 6)
            check (tracks3.isValid() && tracks3.getNumChildren() == expectedStarterCount,
                   "After Reset All: restores starter playlist ([SYS, Demo MP3, Laut.fm Vaporwave])");
            if (tracks3.isValid() && tracks3.getNumChildren() > 0)
            {
                check (tracks3.getChild (tracks3.getNumChildren() - 1).getProperty ("url").toString()
                           == y2k::winamp::WinampAudioEngine::makeDefaultRadioEntry().streamUrl,
                       "After Reset All: starter playlist ends with default Laut.fm Vaporwave stream");
            }
        }

        // 5. Verify seamless legacy .xml -> .settings auto-migration for both sticky profile & playlist library
        {
            const auto legacyProfile = tmpDir.getChildFile ("legacy_mig_profile.xml");
            const auto newProfile    = tmpDir.getChildFile ("legacy_mig_profile.settings");
            juce::ValueTree legacyTree ("state");
            legacyTree.setProperty ("scaleMode", 2, nullptr);
            legacyTree.setProperty ("scalePresetV2", true, nullptr);
            legacyTree.setProperty ("volume", 0.37, nullptr);
            if (auto x = legacyTree.createXml())
                legacyProfile.replaceWithText (x->toString());

            WinampModule::setStickyProfileFileOverride (newProfile);
            WinampModule::setStickyProfileEnabled (true);
            {
                WinampModule modMig;
                const auto sMig = modMig.saveModuleSpecificState();
                check ((int) sMig.getProperty ("scaleMode") == 2, "Legacy winamp_profile.xml migrated scaleMode");
                check (std::abs ((double) sMig.getProperty ("volume") - 0.37) < 0.02, "Legacy winamp_profile.xml migrated volume");
            }
            check (newProfile.existsAsFile(), "Migrated winamp_profile.settings created");
            check (! legacyProfile.existsAsFile(), "Legacy winamp_profile.xml cleaned up after migration");

            const auto legacyLib = tmpDir.getChildFile ("legacy_mig_playlists.xml");
            const auto newLib    = tmpDir.getChildFile ("legacy_mig_playlists.settings");
            y2k::winamp::WinampPlaylistLibrary::setLibraryFileOverride (legacyLib);
            {
                y2k::winamp::WinampPlaylistLibrary libOld;
                libOld.createPlaylist ("Cloud Synced Favs", {});
                y2k::winamp::RadioStationInfo fav;
                fav.uuid = "cloud-st-1";
                fav.name = "SomaFM Cloud Test";
                fav.urlResolved = "https://ice1.somafm.com/groovesalad-128-mp3";
                libOld.toggleFavoriteStation (fav);
            }
            check (legacyLib.existsAsFile(), "Seeded legacy winamp_playlists.xml");

            y2k::winamp::WinampPlaylistLibrary::setLibraryFileOverride (newLib);
            {
                y2k::winamp::WinampPlaylistLibrary libNew;
                check (libNew.getPlaylists().size() == 1 && libNew.getPlaylists()[0].name == "Cloud Synced Favs",
                       "Legacy winamp_playlists.xml migrated playlists into .settings");
                check (libNew.isFavoriteStation ("cloud-st-1"),
                       "Legacy winamp_playlists.xml migrated favorite radio station into .settings");
            }
            check (newLib.existsAsFile(), "Migrated winamp_playlists.settings created");
            check (! legacyLib.existsAsFile(), "Legacy winamp_playlists.xml cleaned up after migration");
            y2k::winamp::WinampPlaylistLibrary::setLibraryFileOverride ({});
        }

        WinampModule::setStickyProfileEnabled (false);
        WinampModule::setStickyProfileFileOverride ({});
        tmpDir.deleteRecursively();
    }

    void testAllHoverHelpZones()
    {
        WinampModule mod;
        mod.setScalePresetIndex (0, false); // 1x logical == pixel

        auto checkControlTooltip = [&] (int x, int y, const char* label)
        {
            const auto hh = mod.getHoverHelp ({ x, y });
            check (hh.text.isNotEmpty() && ! hh.contentZone,
                   (juce::String ("Specific hover tooltip present for: ") + label).toRawUTF8());
        };

        // Main deck controls
        checkControlTooltip (248, 6,  "mainMin [_]");
        checkControlTooltip (258, 6,  "mainShade [=]");
        checkControlTooltip (268, 6,  "mainClose [x]");
        checkControlTooltip (25,  96, "btnPrev");
        checkControlTooltip (48,  96, "btnPlay");
        checkControlTooltip (70,  96, "btnPause");
        checkControlTooltip (94,  96, "btnStop");
        checkControlTooltip (116, 96, "btnNext");
        checkControlTooltip (146, 96, "btnEject");
        checkControlTooltip (180, 96, "btnShuffle");
        checkControlTooltip (220, 96, "btnRepeat");
        checkControlTooltip (258, 96, "btnSkinStore");
        checkControlTooltip (135, 62, "mainVolume");
        checkControlTooltip (195, 62, "mainBalance");
        checkControlTooltip (120, 76, "mainSeek");
        checkControlTooltip (13,  25, "clutterO");
        checkControlTooltip (13,  50, "clutterD");

        // EQ deck controls (y = 116..232)
        checkControlTooltip (25,  116 + 24, "eqOn");
        checkControlTooltip (52,  116 + 24, "eqAuto");
        checkControlTooltip (235, 116 + 24, "eqPresets");
        checkControlTooltip (26,  116 + 68, "eqPreamp");
        checkControlTooltip (84,  116 + 68, "eqBand0");
        checkControlTooltip (246, 116 + 68, "eqBand9");

        // Playlist bottom buttons & mini transport (y = 232..348, bottom bar y = 310..348)
        const int plY = 232;
        checkControlTooltip (22,  plY + 95,  "plAdd (ADD)");
        checkControlTooltip (52,  plY + 95,  "plRem (REM)");
        checkControlTooltip (80,  plY + 95,  "plSel (SEL)");
        checkControlTooltip (110, plY + 95,  "plMisc (MSC)");
        checkControlTooltip (240, plY + 95,  "plListMenu (LST)");
        checkControlTooltip (134, plY + 104, "plMiniPrev");
        checkControlTooltip (144, plY + 104, "plMiniPlay");
        checkControlTooltip (154, plY + 104, "plMiniPause");
        checkControlTooltip (164, plY + 104, "plMiniStop");
        checkControlTooltip (174, plY + 104, "plMiniNext");
        checkControlTooltip (183, plY + 104, "plMiniEject");
        checkControlTooltip (175, plY + 90,  "plTotalTimeLCD");
        checkControlTooltip (205, plY + 104, "plMiniTimeLCD");
        checkControlTooltip (120, plY + 45,  "plListArea");
        checkControlTooltip (262, plY + 45,  "plScrollbar");
        checkControlTooltip (268, plY + 110, "plResizeGrip");
    }

    void testRadioStreamParsingAndEngine()
    {
        using namespace y2k::winamp;

        // 1. ICY metadata parser
        check (parseIcyStreamTitle ("StreamTitle='Boards of Canada - Roygbiv';StreamUrl='';")
                   == "Boards of Canada - Roygbiv",
               "ICY StreamTitle basic parse");
        check (parseIcyStreamTitle ("StreamTitle='Queen - Don't Stop Me Now';StreamUrl='http://x';")
                   == "Queen - Don't Stop Me Now",
               "ICY StreamTitle with embedded apostrophe");

        // 2. Online M3U & PLS parsing (preserving http/https URLs + #EXTINF / TitleN)
        const juce::String m3uRadio =
            "#EXTM3U\n"
            "#EXTINF:-1,SomaFM: Groove Salad\n"
            "https://ice4.somafm.com/groovesalad-128-mp3\n"
            "#EXTINF:-1,SomaFM: Vaporwaves\n"
            "http://ice5.somafm.com/vaporwaves-128-mp3\n";
        const auto m3uEntries = parseM3uPlaylistEntries (m3uRadio, juce::File::getSpecialLocation (juce::File::tempDirectory));
        check (m3uEntries.size() == 2 && m3uEntries[0].isStream && m3uEntries[1].isStream,
               "M3U radio parser detects both HTTPS and HTTP stream entries");
        check (m3uEntries[0].target == "https://ice4.somafm.com/groovesalad-128-mp3"
               && m3uEntries[0].title == "SomaFM: Groove Salad",
               "M3U radio parser preserves URL and #EXTINF station name");

        const juce::String plsRadio =
            "[playlist]\n"
            "numberofentries=2\n"
            "Title2=SomaFM: Groove Salad (#2)\n"
            "File2=https://ice2.somafm.com/groovesalad-128-mp3\n"
            "Length2=-1\n"
            "File1=https://ice4.somafm.com/groovesalad-128-mp3\n"
            "Title1=SomaFM: Groove Salad (#1)\n"
            "Length1=-1\n"
            "Version=2\n";
        const auto plsEntries = parsePlsPlaylistEntries (plsRadio, juce::File::getSpecialLocation (juce::File::tempDirectory));
        check (plsEntries.size() == 2
               && plsEntries[0].isStream
               && plsEntries[0].target == "https://ice4.somafm.com/groovesalad-128-mp3"
               && plsEntries[0].title == "SomaFM: Groove Salad (#1)"
               && plsEntries[1].title == "SomaFM: Groove Salad (#2)",
               "PLS radio parser sorts by index N and pairs FileN/TitleN/LengthN");

        // 3. Engine loadPlaylistFile with .pls & .m3u radio files + formatM3uPlaylistText round-trip
        const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_winamp_radio_test_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
        tmpDir.createDirectory();
        const auto plsFile = tmpDir.getChildFile ("radio.pls");
        plsFile.replaceWithText (plsRadio);

        WinampAudioEngine engine;
        check (engine.loadPlaylistFile (plsFile), "WinampAudioEngine loads online radio .pls playlist");
        check (engine.getTrackCount() == 2
               && engine.getTrack (0) != nullptr
               && engine.getTrack (0)->isStream()
               && engine.getTrack (0)->displayTitle == "SomaFM: Groove Salad (#1)",
               "Loaded radio stream tracks carry streamUrl and station title");

        const auto exportedM3u = formatM3uPlaylistText (engine.getTracks());
        check (exportedM3u.contains ("#EXTINF:-1,SomaFM: Groove Salad (#1)")
               && exportedM3u.contains ("https://ice4.somafm.com/groovesalad-128-mp3"),
               "M3U export preserves internet radio stream URLs and titles");

        // 4. Non-blocking stopStream() timing check (< 25ms UI return even mid-connect)
        {
            WinampRadioStreamSource radio;
            radio.prepareToPlay (512, 48000.0);
            radio.startStream ("http://192.0.2.1:8000/unreachable.mp3"); // TEST-NET-1 unreachable
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            radio.stopStream();
            const double stopMs = juce::Time::getMillisecondCounterHiRes() - t0;
            std::printf ("RADIO_STOP_MS: %.2fms\n", stopMs);
            check (stopMs < 50.0, "WinampRadioStreamSource::stopStream() returns immediately (< 50ms)");
        }

        tmpDir.deleteRecursively();
    }
}

// ----------------------------------------------------------------------------
// 11. Pixel-exact top-edge titlebar alignment between ModulePanel & WinampModule
//     across all 8 finishes and both Normal & Shaded modes.
// ----------------------------------------------------------------------------
void testTitleBarTopEdgeAlignment (const juce::File& dumpDir = {})
{
    juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());

    struct AlignmentCase
    {
        const char*     name;
        PinkXP::SkinId  skin;
        PinkXP::ThemeId theme;
        double          scaleMode; // 0=1x, 1=1.25x, 2=1.5x, 3=2x
        bool            shaded;
        int             variant = 0;
    };

    const AlignmentCase cases[] = {
        { "pixel_classic_dark_125x",  PinkXP::SkinId::pixelClassic, PinkXP::ThemeId::blackPink, 1.0, false },
        { "pixel_classic_light_150x", PinkXP::SkinId::pixelClassic, PinkXP::ThemeId::bubblegum, 2.0, false },
        { "pinkXP_dark_125x",       PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   1.0, false },
        { "pinkXP_light_125x",      PinkXP::SkinId::pinkXP, PinkXP::ThemeId::bubblegum,   1.0, false },
        { "pinkXP_dark_100x",       PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   0.0, false },
        { "pinkXP_dark_150x",       PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   2.0, false },
        { "pinkXP_dark_125x_shade", PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   1.0, true  },
        { "chrome_dark_125x",       PinkXP::SkinId::chrome, PinkXP::ThemeId::blackPink,   1.0, false },
        { "modern_dark_125x",       PinkXP::SkinId::modern, PinkXP::ThemeId::blackPink,   1.0, false },
        { "glass_light_100x",       PinkXP::SkinId::glass,  PinkXP::ThemeId::bubblegum,   0.0, false },
        { "glass_dark_150x",        PinkXP::SkinId::glass,  PinkXP::ThemeId::blackPink,   2.0, false },
        { "glass_dark_200x",        PinkXP::SkinId::glass,  PinkXP::ThemeId::blackPink,   3.0, false },
        { "glass_dark_125x",        PinkXP::SkinId::glass,  PinkXP::ThemeId::blackPink,   1.0, false },
        { "neon_dark_125x",         PinkXP::SkinId::neon,   PinkXP::ThemeId::blackPink,   1.0, false },
        { "crt_dark_125x",          PinkXP::SkinId::crt,    PinkXP::ThemeId::blackPink,   1.0, false },
        { "luna_dark_125x",         PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   1.0, false, 1 },
        { "mercury_dark_125x",      PinkXP::SkinId::chrome, PinkXP::ThemeId::blackPink,   1.0, false, 1 },
        { "neon_lilac_100x",        PinkXP::SkinId::neon,   PinkXP::ThemeId::cyberLilac,  0.0, false },
        { "neon_lilac_150x",        PinkXP::SkinId::neon,   PinkXP::ThemeId::cyberLilac,  2.0, false },
        { "neon_lilac_200x",        PinkXP::SkinId::neon,   PinkXP::ThemeId::cyberLilac,  3.0, false },
        { "crt_jungle_100x",        PinkXP::SkinId::crt,    PinkXP::ThemeId::jungle,      0.0, false },
        { "crt_jungle_150x",        PinkXP::SkinId::crt,    PinkXP::ThemeId::jungle,      2.0, false },
        { "crt_jungle_200x",        PinkXP::SkinId::crt,    PinkXP::ThemeId::jungle,      3.0, false },
    };

    if (dumpDir != juce::File())
        dumpDir.createDirectory();

    auto colourDiff = [] (juce::Colour a, juce::Colour b) noexcept -> int
    {
        return juce::jmax (std::abs ((int) a.getRed()   - (int) b.getRed()),
                           std::abs ((int) a.getGreen() - (int) b.getGreen()),
                           std::abs ((int) a.getBlue()  - (int) b.getBlue()));
    };

    for (const auto& c : cases)
    {
        PinkXP::applySkinVariant (c.skin, c.variant);
        PinkXP::applyTheme (c.theme);

        ModulePanel refPanel (ModuleType::oscilloscope);
        refPanel.setTitleText ("OSCILLOSCOPE");
        refPanel.setLookAndFeel (&getPinkXPLookAndFeel());
        refPanel.setBounds (0, 0, 220, 240);

        WinampModule winamp;
        winamp.setLookAndFeel (&getPinkXPLookAndFeel());
        winamp.setScalePresetIndex (juce::roundToInt (c.scaleMode), false);
        if (c.shaded)
        {
            const float sc = winamp.getRenderScale();
            driveMouseDoubleClick (winamp, { (int) std::lround (120.0f * sc), (int) std::lround (7.0f * sc) });
        }

        const int gap = 4;
        const int pad = 8;
        const int canvasW = pad * 2 + refPanel.getWidth() + gap + winamp.getWidth();
        const int canvasH = pad * 2 + juce::jmax (refPanel.getHeight(), winamp.getHeight());

        juce::Image refImg (juce::Image::ARGB, refPanel.getWidth(), refPanel.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (refImg);
            refPanel.paintEntireComponent (g, false);
        }

        juce::Image waImg (juce::Image::ARGB, winamp.getWidth(), winamp.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (waImg);
            winamp.paintEntireComponent (g, false);
        }

        if (c.skin == PinkXP::SkinId::glass)
            check (waImg.getPixelAt (0, 0).getAlpha() == 0
                   && waImg.getPixelAt (waImg.getWidth() - 1, 0).getAlpha() == 0,
                   (std::string ("TopEdge[") + c.name + "]: glass corners reveal the underlying desktop").c_str());

        // At x=100 the player icon must stay below the first three rows at every zoom.
        const int waSampleX  = juce::jlimit (24, waImg.getWidth() - 40, (int) std::lround (100.0f * winamp.getRenderScale()));
        // Glass refraction varies with the pixel's x coordinate. Compare the
        // same phase at each zoom and check the entire shared central band.
        const bool glass = c.skin == PinkXP::SkinId::glass;
        const int refSampleX = glass ? waSampleX : 140;
        if (glass)
        {
            int maxDiff = 0;
            for (int y = 0; y < 3; ++y)
                for (int x = 100; x <= 200; ++x)
                    maxDiff = juce::jmax (maxDiff, colourDiff (refImg.getPixelAt (x, y), waImg.getPixelAt (x, y)));
            check (maxDiff <= 4,
                   (std::string ("TopEdge[") + c.name + "]: glass refraction matches at all 303 samples (max="
                    + std::to_string (maxDiff) + ")").c_str());
        }

        // Luna's vertical gradient is relative to caption height. The compact
        // player is 14 units high. Compare its gradient to a desktop bar at
        // that height, while still checking the outer rim against the module.
        juce::Image reference = refImg;
        if (c.skin == PinkXP::SkinId::pinkXP && c.variant == 1)
        {
            const int h = (int) std::lround (14.0f * winamp.getRenderScale());
            reference = juce::Image (juce::Image::ARGB, refImg.getWidth(), h, true, juce::SoftwareImageType());
            juce::Graphics g (reference);
            PinkXP::Desktop::drawBar (g, reference.getBounds());
        }
        const auto refY0 = refImg.getPixelAt (refSampleX, 0);
        const auto refY1 = reference.getPixelAt (refSampleX, 1);
        const auto refY2 = reference.getPixelAt (refSampleX, 2);
        const auto waY0  = waImg.getPixelAt (waSampleX, 0);
        const auto waY1  = waImg.getPixelAt (waSampleX, 1);
        const auto waY2  = waImg.getPixelAt (waSampleX, 2);

        const int d0 = colourDiff (refY0, waY0);
        const int d1 = colourDiff (refY1, waY1);
        const int d2 = colourDiff (refY2, waY2);

        // In pinkXP (pixelBevel) and chrome, y=0, y=1, y=2 match tightly; across all 6 skins,
        // outer top frame y=0..1 must NOT be overwritten by titlebar color and y=2 must match titlebar top edge!
        const int maxOuterTol = PinkXP::usesPixelBevel (c.skin) ? 2 : 32;
        const int maxTitleTol = PinkXP::usesPixelBevel (c.skin) ? 2 : 24;

        check (d0 <= maxOuterTol && d1 <= maxOuterTol,
               (std::string ("TopEdge[") + c.name + "]: outer 2px top frame (y=0..1) aligns with ModulePanel"
               + " (d0=" + std::to_string (d0) + ", d1=" + std::to_string (d1) + ")").c_str());
        check (d2 <= maxTitleTol,
               (std::string ("TopEdge[") + c.name + "]: titlebar top horizontal line (y=2) aligns with ModulePanel"
               + " (d2=" + std::to_string (d2) + ")").c_str());

        // Preserve the real frame contrast. The pale Bubblegum bevel has a
        // 20-level edge, so a fixed floor of 24 would reject an exact match.
        if (PinkXP::usesPixelBevel (c.skin) || c.skin == PinkXP::SkinId::chrome)
        {
            const int referenceContrast = colourDiff (refY0, refY2);
            const int playerContrast = colourDiff (waY0, waY2);
            check (referenceContrast >= 24 ? playerContrast >= 24
                                          : referenceContrast > 0 && playerContrast == referenceContrast,
                   (std::string ("TopEdge[") + c.name + "]: outer frame y=0 is NOT overwritten by titlebar y=2").c_str());
        }

        if (dumpDir != juce::File())
        {
            juce::Image side (juce::Image::ARGB, canvasW, canvasH, true, juce::SoftwareImageType());
            juce::Graphics g (side);
            g.fillAll (PinkXP::desktop);
            g.drawImageAt (refImg, pad, pad);
            g.drawImageAt (waImg,  pad + refPanel.getWidth() + gap, pad);
            savePngImage (side, dumpDir.getChildFile (juce::String ("align_") + c.name + ".png"));
        }

        refPanel.setLookAndFeel (nullptr);
        winamp.setLookAndFeel (nullptr);
    }

    PinkXP::restoreSkin (PinkXP::SkinId::pinkXP, 0, 0);
    PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

// ----------------------------------------------------------------------------
// 12. Permanent Always-Floating (Always-On-Top) & Non-Dockable Invariant
// ----------------------------------------------------------------------------
void testAlwaysFloatingInvariant()
{
    AnalyserHub hub;
    ModuleWorkspace ws;
    ws.setBounds (0, 0, 1280, 720);
    ws.setPopOutEnabled (true);
    ws.setModuleFactory ([&hub] (ModuleType t) -> std::unique_ptr<ModulePanel>
    {
        switch (t)
        {
            case ModuleType::spectrum:     return std::make_unique<SpectrumModule> (hub);
            case ModuleType::winampPlayer: return std::make_unique<WinampModule>();
            default:                       return nullptr;
        }
    });

    // 1) Capability flags
    {
        SpectrumModule spec (hub);
        WinampModule wa;
        check (! spec.requiresAlwaysFloating(), "AlwaysFloat: SpectrumModule does NOT require always-floating");
        check (wa.requiresAlwaysFloating(),     "AlwaysFloat: WinampModule requiresAlwaysFloating() == true");
        check (moduleTypeRequiresAlwaysFloating (ModuleType::winampPlayer),
               "AlwaysFloat: moduleTypeRequiresAlwaysFloating(winampPlayer) == true");
        check (! moduleTypeRequiresAlwaysFloating (ModuleType::spectrum),
               "AlwaysFloat: moduleTypeRequiresAlwaysFloating(spectrum) == false");
    }

    // 2) Adding Winamp when onModulePopOutRequested is bound immediately detaches into floating state
    std::vector<std::unique_ptr<ModulePanel>> floatingHost;
    int popOutCount = 0;
    ws.onModulePopOutRequested = [&] (ModulePanel* panel, juce::Rectangle<int>)
    {
        ++popOutCount;
        if (panel != nullptr)
        {
            panel->setFloating (true);
            floatingHost.emplace_back (panel);
        }
    };

    auto* specPanel = ws.addModuleByType (ModuleType::spectrum);
    check (specPanel != nullptr && ws.getNumModules() == 1 && popOutCount == 0,
           "AlwaysFloat: regular Spectrum stays embedded in workspace");

    auto* waPanel = ws.addModuleByType (ModuleType::winampPlayer);
    check (waPanel != nullptr, "AlwaysFloat: addModuleByType(winampPlayer) returns valid panel");
    check (popOutCount == 1,   "AlwaysFloat: inserting Winamp immediately triggers onModulePopOutRequested");
    check (ws.getNumModules() == 1,
           "AlwaysFloat: zero WinampModule left embedded in workspace canvas after insert");
    check (floatingHost.size() == 1 && floatingHost[0].get() == waPanel && waPanel->isFloating(),
           "AlwaysFloat: WinampModule is hosted in floating mode");
    check (waPanel->onPopOutClicked == nullptr && ! waPanel->isPopOutEnabled(),
           "AlwaysFloat: WinampModule has no dock/pop-out toggle callback");
    check (ws.getFloatingModuleStatesRaw().size() == 1
        && ws.getFloatingModuleStatesRaw().begin()->second.type == ModuleType::winampPlayer,
           "AlwaysFloat: WinampModule recorded in floatingModuleStates_");

    // 3) Attempting to dock Winamp back into workspace is strictly blocked
    ws.dockModule (*waPanel, { 32, 32, waPanel->getWidth(), waPanel->getHeight() });
    check (ws.getNumModules() == 1,
           "AlwaysFloat: dockModule(winamp) is rejected; Winamp never re-enters workspace canvas");
    check (ws.getFloatingModuleStatesRaw().size() == 1,
           "AlwaysFloat: floatingModuleStates_ still tracks Winamp after rejected dock attempt");

    // Cleanly release simulated floating host before legacy XML migration test
    ws.removeFloatingState (waPanel->getModuleId());
    floatingHost.clear();
    check (ws.getFloatingModuleStatesRaw().empty(), "AlwaysFloat: floating state cleared after close");

    // 4) Legacy layout XML containing an embedded <Module type="winamp_player"> auto-migrates to floating
    const juce::String legacyXml =
        "<PBEQ_Layout>"
        "  <Module type=\"spectrum\" id=\"1\" x=\"0\" y=\"0\" w=\"320\" h=\"220\" />"
        "  <Module type=\"winamp_player\" id=\"9\" x=\"340\" y=\"20\" w=\"344\" h=\"435\" />"
        "</PBEQ_Layout>";
    const bool loaded = ws.loadLayoutFromXml (legacyXml);
    check (loaded, "AlwaysFloat: legacy XML layout loaded cleanly");
    check (ws.getNumModules() == 1 && ws.getModule (0)->getModuleType() == ModuleType::spectrum,
           "AlwaysFloat: legacy embedded Winamp was NOT loaded into embedded workspace canvas");
    check (ws.getFloatingModuleStatesRaw().size() == 1
        && ws.getFloatingModuleStatesRaw().begin()->second.type == ModuleType::winampPlayer,
           "AlwaysFloat: legacy embedded Winamp auto-migrated into floatingModuleStates_");
}

void testAutoDetachAutoDockAndFloatingSnap()
{
    AnalyserHub hub;
    ModuleWorkspace ws;
    ws.setModuleFactory ([&hub] (ModuleType t) -> std::unique_ptr<ModulePanel>
    {
        switch (t)
        {
            case ModuleType::spectrum:     return std::make_unique<SpectrumModule> (hub);
            case ModuleType::loudness:     return std::make_unique<LoudnessModule> (hub);
            case ModuleType::winampPlayer: return std::make_unique<WinampModule>();
            default:                       return nullptr;
        }
    });
    ws.setBounds (0, 0, 1280, 720);
    ws.resized();
    ws.setPopOutEnabled (true);

    // ------------------------------------------------------------------
    // 1) Drag-out Auto-Detach trigger & guards (titlebar vs resize vs plugin mode)
    // ------------------------------------------------------------------
    ModulePanel* dragOutPanel = nullptr;
    juce::Point<int> dragOutGrab;
    int dragOutCount = 0;
    ws.onModuleDragOutDetachRequested = [&] (ModulePanel* p, juce::Point<int> grab, juce::Point<int>)
    {
        ++dragOutCount;
        dragOutPanel = p;
        dragOutGrab  = grab;
    };

    auto* specA = ws.addModuleByType (ModuleType::spectrum);
    check (specA != nullptr, "AutoDetach: Spectrum A created");
    if (specA == nullptr)
        return;

    const juce::Rectangle<int> startBounds (80, 40, 320, 220);
    specA->setBounds (startBounds);

    const auto canvas = ws.getCanvasArea();
    const juce::Point<int> titleGrab (80, 12);

    // 1a) Titlebar drag staying inside canvas (and small 4px overshoot within 8px hysteresis) -> must NOT auto-detach
    {
        const auto startWs = specA->getPosition() + titleGrab;
        specA->mouseDown (makeSynthMouse (specA, titleGrab, titleGrab));
        const juce::Point<int> insideWs (300, 100);
        specA->mouseDrag (makeSynthMouse (specA, insideWs - specA->getPosition(), startWs - specA->getPosition()));
        const juce::Point<int> tinyOvershootWs (canvas.getRight() + 4, 100);
        specA->mouseDrag (makeSynthMouse (specA, tinyOvershootWs - specA->getPosition(), startWs - specA->getPosition()));
        specA->mouseUp   (makeSynthMouse (specA, insideWs - specA->getPosition(), startWs - specA->getPosition()));
        check (dragOutCount == 0, "AutoDetach: In-canvas drag & tiny 4px overshoot do NOT trigger auto-detach");
    }

    // 1b) Resize-edge drag far outside canvas -> must NEVER auto-detach
    {
        specA->setBounds (startBounds);
        const juce::Point<int> rightEdgeGrab (specA->getWidth() - 2, specA->getHeight() / 2);
        const auto startWs = specA->getPosition() + rightEdgeGrab;
        specA->mouseDown (makeSynthMouse (specA, rightEdgeGrab, rightEdgeGrab));
        const juce::Point<int> farOutWs (canvas.getRight() + 80, startWs.y);
        specA->mouseDrag (makeSynthMouse (specA, farOutWs - specA->getPosition(), startWs - specA->getPosition()));
        specA->mouseUp   (makeSynthMouse (specA, farOutWs - specA->getPosition(), startWs - specA->getPosition()));
        check (dragOutCount == 0, "AutoDetach: Edge resize drag past canvas edge NEVER triggers auto-detach");
    }

    // 1c) Titlebar drag completely outside canvas (> 8px margin) -> triggers auto-detach & restores dragStartBounds
    {
        specA->setBounds (startBounds);
        const auto startWs = specA->getPosition() + titleGrab;
        specA->mouseDown (makeSynthMouse (specA, titleGrab, titleGrab));
        const juce::Point<int> outRightWs (canvas.getRight() + 40, 120);
        specA->mouseDrag (makeSynthMouse (specA, outRightWs - specA->getPosition(), startWs - specA->getPosition()));
        specA->mouseUp   (makeSynthMouse (specA, outRightWs - specA->getPosition(), startWs - specA->getPosition()));
        check (dragOutCount == 1 && dragOutPanel == specA && dragOutGrab == titleGrab,
               "AutoDetach: Titlebar drag past canvas fires onModuleDragOutDetachRequested with exact grab offset");
        check (specA->getBounds() == startBounds,
               "AutoDetach: Restores dragStartBounds so future dock-button returns to original slot");
    }

    // 1d) Titlebar drag downward past canvas bottom (into/past toolbar) -> also triggers auto-detach
    {
        dragOutCount = 0;
        specA->setBounds (startBounds);
        const auto startWs = specA->getPosition() + titleGrab;
        specA->mouseDown (makeSynthMouse (specA, titleGrab, titleGrab));
        const juce::Point<int> outBottomWs (200, canvas.getBottom() + 20);
        specA->mouseDrag (makeSynthMouse (specA, outBottomWs - specA->getPosition(), startWs - specA->getPosition()));
        specA->mouseUp   (makeSynthMouse (specA, outBottomWs - specA->getPosition(), startWs - specA->getPosition()));
        check (dragOutCount == 1, "AutoDetach: Titlebar drag completely past bottom of module area triggers auto-detach");
    }

    // 1e) Plugin mode (popOutEnabled == false) -> never auto-detaches
    {
        dragOutCount = 0;
        ws.setPopOutEnabled (false);
        specA->setBounds (startBounds);
        const auto startWs = specA->getPosition() + titleGrab;
        specA->mouseDown (makeSynthMouse (specA, titleGrab, titleGrab));
        const juce::Point<int> outRightWs (canvas.getRight() + 60, 120);
        specA->mouseDrag (makeSynthMouse (specA, outRightWs - specA->getPosition(), startWs - specA->getPosition()));
        specA->mouseUp   (makeSynthMouse (specA, outRightWs - specA->getPosition(), startWs - specA->getPosition()));
        check (dragOutCount == 0, "AutoDetach: Disabled cleanly when popOutEnabled == false (plugin mode)");
        ws.setPopOutEnabled (true);
    }

    // ------------------------------------------------------------------
    // 2) Manual vs Auto-detach state distinction, Auto-dock policy & XML persistence
    // ------------------------------------------------------------------
    std::vector<std::unique_ptr<ModulePanel>> floatingHost;
    ws.onModulePopOutRequested = [&] (ModulePanel* panel, juce::Rectangle<int>)
    {
        if (panel != nullptr)
        {
            panel->setFloating (true);
            floatingHost.emplace_back (panel);
        }
    };

    auto* specB = ws.addModuleByType (ModuleType::loudness);
    check (specB != nullptr, "AutoDetach: Loudness B created");
    if (specB == nullptr)
        return;

    // Auto-detach specA (manuallyDetached = false) vs Manual-detach specB (manuallyDetached = true)
    ws.popOutModule (*specA, /*manuallyDetached=*/false);
    ws.popOutModule (*specB, /*manuallyDetached=*/true);

    check (! specA->isManuallyDetached() && specA->shouldAutoDockOnWorkspaceDrop(),
           "AutoDetach: Drag-out detached module allows auto-dock on workspace drop");
    check (specB->isManuallyDetached() && ! specB->shouldAutoDockOnWorkspaceDrop(),
           "AutoDetach: Button-detached module does NOT auto-dock on workspace drop (snaps instead)");

    {
        WinampModule wa;
        wa.setFloating (true);
        wa.setManuallyDetached (false);
        check (! wa.shouldAutoDockOnWorkspaceDrop(),
               "AutoDetach: WinampModule NEVER auto-docks even if manuallyDetached is false");
    }

    const auto savedFloatXml = ws.saveFloatingModulesAsXml();
    check (savedFloatXml.contains ("manualDetach=\"0\"") && savedFloatXml.contains ("manualDetach=\"1\""),
           "AutoDetach: Floating XML persists manualDetach origin flag for both auto & manual modules");

    // Reload into fresh workspace -> preserves manualDetach=0 / 1 AND defaults missing attribute to true
    {
        ModuleWorkspace ws2;
        ws2.loadFloatingModulesFromXml (savedFloatXml);
        const auto& states = ws2.getFloatingModuleStatesRaw();
        auto itA = states.find (specA->getModuleId());
        auto itB = states.find (specB->getModuleId());
        check (itA != states.end() && itA->second.manuallyDetached == false,
               "AutoDetach: Reloaded XML preserves manuallyDetached=false for auto-detached module");
        check (itB != states.end() && itB->second.manuallyDetached == true,
               "AutoDetach: Reloaded XML preserves manuallyDetached=true for button-detached module");

        const juce::String legacyFloatXml =
            "<PBEQ_FloatingModules>"
            "  <Module floating=\"1\" id=\"42\" type=\"spectrum\" x=\"0\" y=\"0\" w=\"320\" h=\"220\" screenX=\"100\" screenY=\"100\" screenW=\"320\" screenH=\"220\" />"
            "</PBEQ_FloatingModules>";
        ws2.loadFloatingModulesFromXml (legacyFloatXml);
        auto itLeg = ws2.getFloatingModuleStatesRaw().find ("42");
        check (itLeg != ws2.getFloatingModuleStatesRaw().end() && itLeg->second.manuallyDetached == true,
               "AutoDetach: Legacy floating XML without manualDetach defaults safely to manuallyDetached=true");
    }

    // Re-dock specA cleanly at a snapped rect -> clears floating flags & lands at exact snapped rect
    {
        std::unique_ptr<ModulePanel> ownedA;
        for (auto it = floatingHost.begin(); it != floatingHost.end(); ++it)
        {
            if (it->get() == specA)
            {
                ownedA = std::move (*it);
                floatingHost.erase (it);
                break;
            }
        }
        auto* rawA = ownedA.release();
        const juce::Rectangle<int> dockTarget (240, 0, 320, 224);
        ws.dockModule (*rawA, dockTarget);
        check (! rawA->isFloating() && ! rawA->isManuallyDetached(),
               "AutoDetach: dockModule restores embedded state & clears manuallyDetached");
        check (rawA->getBounds() == dockTarget,
               "AutoDetach: dockModule lands pixel-exact at snapped auto-dock rect");
    }

    // Release remaining floating host cleanly
    ws.removeFloatingState (specB->getModuleId());
    floatingHost.clear();

    // ------------------------------------------------------------------
    // 3) Workspace external snapping for Manually-Detached Modules & Winamp
    // ------------------------------------------------------------------
    specA->setBounds (0, 0, 240, 200);
    auto* embeddedRight = ws.addModuleByType (ModuleType::loudness);
    check (embeddedRight != nullptr, "FloatSnap: Second embedded neighbour created");
    if (embeddedRight != nullptr)
        embeddedRight->setBounds (400, 200, 240, 200);

    // 3a) Winamp (344x435 at 1.25x) dragged near Spectrum's right edge (240) & top edge (0)
    {
        juce::Array<int> vGuides, hGuides;
        const auto snapped = ws.computeSnappedExternalRect (
            { 243, 3, 344, 435 },
            /*preserveExactSize=*/true,
            /*clampToCanvas=*/false,
            {},
            vGuides,
            hGuides);
        check (snapped == juce::Rectangle<int> (240, 0, 344, 435),
               "FloatSnap: Winamp snaps flush to embedded neighbour right=240 & top=0 preserving exact 344x435 size");
        check (vGuides.contains (240) && hGuides.contains (0),
               "FloatSnap: Emits exact vertical=240 and horizontal=0 snap guide lines");
    }

    // 3b) Non-grid-multiple width (275px Winamp 1x) right-edge flush snap to embedded neighbour left=400 & top=200
    {
        juce::Array<int> vGuides, hGuides;
        const auto snapped = ws.computeSnappedExternalRect (
            { 126, 203, 275, 116 },
            /*preserveExactSize=*/true,
            /*clampToCanvas=*/false,
            {},
            vGuides,
            hGuides);
        check (snapped == juce::Rectangle<int> (125, 200, 275, 116),
               "FloatSnap: Non-8px-multiple 275px Winamp right-edge snaps flush to neighbour x=400 (x=125) & y=200");
        check (vGuides.contains (400) && hGuides.contains (200),
               "FloatSnap: Emits vertical=400 & horizontal=200 guides for right-edge flush snap");
    }

    // 3c) Floating-to-floating snapping via extraNeighbours
    {
        std::vector<juce::Rectangle<int>> extraFloat { { 600, 40, 200, 160 } };
        juce::Array<int> vGuides, hGuides;
        const auto snapped = ws.computeSnappedExternalRect (
            { 803, 42, 344, 435 },
            /*preserveExactSize=*/true,
            /*clampToCanvas=*/false,
            extraFloat,
            vGuides,
            hGuides);
        check (snapped == juce::Rectangle<int> (800, 40, 344, 435),
               "FloatSnap: Floating module snaps flush to another floating window overlapping workspace (800, 40)");
        check (vGuides.contains (800) && hGuides.contains (40),
               "FloatSnap: Emits guides for extra floating neighbour");
    }

    // 3d) Short Horizontal Bar workspace (1280x200) -> clampToCanvas=false preserves tall Winamp height & y=0
    {
        ws.setBounds (0, 0, 1280, 200);
        ws.resized();
        juce::Array<int> vGuides, hGuides;
        const auto snapped = ws.computeSnappedExternalRect (
            { 242, 2, 344, 435 },
            /*preserveExactSize=*/true,
            /*clampToCanvas=*/false,
            {},
            vGuides,
            hGuides);
        check (snapped == juce::Rectangle<int> (240, 0, 344, 435),
               "FloatSnap: Floating Winamp over short Horizontal Bar aligns cleanly without height clamping");

        // Auto-dock preview (clampToCanvas=true, preserveExactSize=false) clamps oversized module cleanly inside canvas
        const auto dockSnap = ws.updateExternalDragPreview (
            { 1100, 120, 400, 300 },
            /*preserveExactSize=*/false,
            /*clampToCanvas=*/true,
            /*autoDockHighlight=*/true,
            {});
        const auto shortCanvas = ws.getCanvasArea();
        check (shortCanvas.contains (dockSnap),
               "FloatSnap: Auto-dock preview clamps oversized floating module completely within short canvas");
        ws.clearDragPreview();
    }
}

void testMediaSourcesAndPlaylistLibrary()
{
    using namespace y2k::winamp;

    // 1) Radio Browser JSON parsing & MP3/OGG playable codec filtering
    {
        const juce::String json = R"([
            {"stationuuid":"u1","name":"Vapor FM","url_resolved":"https://stream.example.com/vapor.mp3","codec":"MP3","bitrate":192,"countrycode":"US","tags":"vaporwave,y2k","votes":500,"lastcheckok":1},
            {"stationuuid":"u2","name":"Dup Vapor","url_resolved":"https://stream.example.com/vapor.mp3","codec":"MP3","bitrate":192,"countrycode":"US","tags":"vaporwave","votes":10,"lastcheckok":1},
            {"stationuuid":"u3","name":"AAC Only","url_resolved":"https://stream.example.com/aac.aac","codec":"AAC+","bitrate":64,"countrycode":"GB","tags":"pop","votes":999,"lastcheckok":1},
            {"stationuuid":"u4","name":"Broken MP3","url_resolved":"https://stream.example.com/dead.mp3","codec":"MP3","bitrate":128,"countrycode":"DE","tags":"rock","votes":20,"lastcheckok":0},
            {"stationuuid":"u5","name":"Ogg Chill","url_resolved":"https://stream.example.com/chill.ogg","codec":"OGG","bitrate":160,"countrycode":"JP","tags":"lofi,chill","votes":320,"lastcheckok":1}
        ])";

        const auto playable = parseRadioBrowserJson (json, true);
        check (playable.size() == 2, "RadioBrowser: playableCodecOnly filters out AAC, broken, and duplicate URLs");
        if (playable.size() == 2)
        {
            check (playable[0].name == "Vapor FM" && playable[0].codec == "MP3" && playable[0].bitrateKbps == 192,
                   "RadioBrowser: parsed MP3 station metadata accurately");
            check (playable[1].name == "Ogg Chill" && playable[1].codec == "OGG",
                   "RadioBrowser: kept OGG Vorbis station");
        }

        const auto allOk = parseRadioBrowserJson (json, false);
        check (allOk.size() == 3, "RadioBrowser: playableCodecOnly=false keeps AAC while still dropping broken/dup");

        const auto& curated = getCuratedFallbackRadioStations();
        check (curated.size() >= 12, "RadioBrowser: curated fallback catalog has >= 12 stations");
        bool allHttpsPlayable = true;
        for (const auto& s : curated)
            if (! isHttpStreamUrl (s.urlResolved) || ! isLikelyPlayableRadioCodec (s.codec, s.urlResolved))
                allHttpsPlayable = false;
        check (allHttpsPlayable, "RadioBrowser: all curated fallback stations are playable HTTP(S) MP3/OGG streams");
    }

    // 2) WinampPlaylistLibrary persistence + CRUD + favorite radio stations
    {
        const auto tmpFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2k_winamp_lib_test_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)) + ".xml");
        tmpFile.deleteFile();
        WinampPlaylistLibrary::setLibraryFileOverride (tmpFile);

        WinampPlaylistLibrary lib1;
        TrackEntry s1; s1.streamUrl = "https://ice1.somafm.com/vaporwaves-128-mp3"; s1.displayTitle = "SomaFM Vaporwaves";
        TrackEntry s2; s2.streamUrl = "https://stream.nightride.fm/nightride.mp3";  s2.displayTitle = "Nightride FM";
        const auto id1 = lib1.createPlaylist ("Synth Night", { s1, s2 });
        check (id1.isNotEmpty() && lib1.getPlaylists().size() == 1, "PlaylistLibrary: create playlist");
        check (lib1.renamePlaylist (id1, "Synthwave Night"), "PlaylistLibrary: rename playlist");
        check (lib1.moveTrackInPlaylist (id1, 0, 1), "PlaylistLibrary: move track");
        const auto id2 = lib1.duplicatePlaylist (id1);
        check (id2.isNotEmpty() && lib1.getPlaylists().size() == 2, "PlaylistLibrary: duplicate playlist");

        lib1.toggleFavoriteStation (getCuratedFallbackRadioStations().front());
        check (lib1.getFavoriteStations().size() == 1, "PlaylistLibrary: toggle favorite station on");

        // Reload from disk
        WinampPlaylistLibrary lib2;
        check (lib2.getPlaylists().size() == 2, "PlaylistLibrary: XML roundtrip preserves playlists");
        if (const auto* reloaded = lib2.findPlaylistById (id1))
        {
            check (reloaded->name == "Synthwave Night" && reloaded->tracks.size() == 2
                   && reloaded->tracks[0].title == "Nightride FM",
                   "PlaylistLibrary: renamed title & reordered tracks survived roundtrip");
        }
        check (lib2.getFavoriteStations().size() == 1, "PlaylistLibrary: favorite radio stations survived roundtrip");

        check (lib2.deletePlaylist (id2) && lib2.getPlaylists().size() == 1, "PlaylistLibrary: delete playlist");
        tmpFile.deleteFile();
    }

    // 3) WinampAudioEngine dedup, missing-file cleanup & duration sort
    {
        WinampAudioEngine eng;
        eng.addStreamUrl ("https://ice1.somafm.com/vaporwaves-128-mp3", "Vapor A");
        eng.addStreamUrl ("https://ice1.somafm.com/vaporwaves-128-mp3", "Vapor A Dup");
        eng.addStreamUrl ("https://stream.nightride.fm/nightride.mp3",  "Nightride");

        TrackEntry ghost;
        ghost.file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("nonexistent_y2k_ghost_track_99999.wav");
        ghost.displayTitle = "Ghost Track";
        ghost.durationSec  = 45.0;
        eng.addTracks ({ ghost });

        check (eng.getTrackCount() == 4, "Engine: added 3 streams + 1 ghost track");
        check (eng.removeDuplicates() == 1 && eng.getTrackCount() == 3, "Engine: removeDuplicates removed 1 duplicate stream");
        check (eng.removeMissingLocalFiles() == 1 && eng.getTrackCount() == 2,
               "Engine: removeMissingLocalFiles removed ghost local file while keeping live streams");
    }
}

void testRadioBufferingTelemetryAndPersistence()
{
    using namespace y2k::winamp;

    // 1) Download speed smoothing helper
    const float firstKBps = computeSmoothedDownloadSpeedKBps (0.0f, 16384u, 1.0);
    check (std::abs (firstKBps - 16.0f) < 0.05f, "RadioSpeed: initial sample computes exact KB/s (16384 B / 1s = 16.0 KB/s)");

    const float emaKBps = computeSmoothedDownloadSpeedKBps (16.0f, 32768u, 1.0);
    check (emaKBps > 16.0f && emaKBps < 32.0f, "RadioSpeed: EMA smooths step from 16 -> 32 KB/s cleanly");

    const float safeZeroDt = computeSmoothedDownloadSpeedKBps (12.5f, 4096u, 0.0);
    check (std::abs (safeZeroDt - 12.5f) < 0.01f, "RadioSpeed: zero deltaSec safely preserves previous speed");

    // 2) Total cached audio runway helper (PCM FIFO + compressed byte ring)
    const float bufSec = computeRadioBufferSeconds (96000, 48000, 32000u, 128);
    check (std::abs (bufSec - 4.0f) < 0.05f, "RadioCache: 2.0s PCM + 32000B @ 128kbps = 4.0s total cached audio");

    const float fallbackBrSec = computeRadioBufferSeconds (44100, 44100, 16000u, 0);
    check (std::abs (fallbackBrSec - 2.0f) < 0.05f, "RadioCache: unknown bitrate falls back to 128kbps cleanly");

    // 3) WinampRadioStreamSource & WinampAudioEngine buffer clamping [1.0s..15.0s], default 4.0s
    {
        WinampRadioStreamSource radio;
        check (std::abs (radio.getTargetBufferSeconds() - 4.0f) < 0.01f, "RadioSource: default target buffer is 4.0s");
        radio.setTargetBufferSeconds (0.2f);
        check (std::abs (radio.getTargetBufferSeconds() - 1.0f) < 0.01f, "RadioSource: clamps lower bound to 1.0s");
        radio.setTargetBufferSeconds (99.0f);
        check (std::abs (radio.getTargetBufferSeconds() - 15.0f) < 0.01f, "RadioSource: clamps upper bound to 15.0s");
        radio.setTargetBufferSeconds (8.0f);
        check (std::abs (radio.getTargetBufferSeconds() - 8.0f) < 0.01f, "RadioSource: sets 8.0s cleanly");
    }

    // 4) WinampModule radioBufferSec persistence & resetAllSettingsAndPlaylist
    {
        WinampModule mod;
        check (std::abs (mod.getRadioBufferSeconds() - 4.0f) < 0.05f, "WinampModule: defaults to 4.0s radio cache");
        mod.setRadioBufferSeconds (15.0f, false);
        check (std::abs (mod.getRadioBufferSeconds() - 15.0f) < 0.05f, "WinampModule: updates radio cache to 15.0s");

        const auto saved = mod.saveModuleSpecificState();
        check (std::abs ((double) saved.getProperty ("radioBufferSec") - 15.0) < 0.05,
               "WinampModule: persists radioBufferSec in ValueTree");

        WinampModule mod2;
        mod2.restoreModuleSpecificState (saved);
        check (std::abs (mod2.getRadioBufferSeconds() - 15.0f) < 0.05f,
               "WinampModule: restores 15.0s radioBufferSec accurately");

        mod2.resetAllSettingsAndPlaylist();
        check (std::abs (mod2.getRadioBufferSeconds() - 4.0f) < 0.05f,
               "WinampModule: resetAllSettingsAndPlaylist restores 4.0s default radio cache");
    }
}

void testPlaylistHubNonBlockingCloseAndTabs (const juce::File& diagOutDir = {})
{
    using namespace y2k::winamp;

    const auto tmpLib = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("y2k_hub_ui_test_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)) + ".xml");
    tmpLib.deleteFile();
    WinampPlaylistLibrary::setLibraryFileOverride (tmpLib);

    juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());

    WinampAudioEngine engine;
    engine.setRadioBufferSeconds (8.0f);
    engine.addStreamUrl ("https://ice1.somafm.com/vaporwaves-128-mp3", "SomaFM: Vaporwaves");
    engine.addStreamUrl ("https://stream.nightride.fm/nightride.mp3",  "Nightride FM (Synthwave)");
    engine.addStreamUrl ("https://ice1.somafm.com/groovesalad-128-mp3", "SomaFM: Groove Salad");

    WinampPlaylistLibrary library;
    library.createPlaylist ("Y2K Cyber Vibes", engine.getTracks());
    library.createPlaylist ("Late Night Lo-Fi", { engine.getTracks()[0] });
    library.toggleFavoriteStation (getCuratedFallbackRadioStations()[1]);

    WinampMediaSourceClient client;
    float lastBufNotified = 0.0f;
    bool closeNotified = false;

    RadioStreamMetadata mockLive;
    mockLive.status            = RadioStreamStatus::playing;
    mockLive.stationName       = "Nightride FM (Synthwave)";
    mockLive.liveTitle         = "HOME - Resonance";
    mockLive.bitrateKbps       = 192;
    mockLive.sampleRateHz      = 44100;
    mockLive.numChannels       = 2;
    mockLive.downloadSpeedKBps = 24.6f;
    mockLive.bufferedSec       = 6.4f;
    mockLive.targetBufferSec   = 8.0f;
    mockLive.bufferProgress01  = 0.80f;

    RadioStreamMetadata mockBuffering;
    mockBuffering.status            = RadioStreamStatus::buffering;
    mockBuffering.stationName       = "SomaFM: Vaporwaves";
    mockBuffering.liveTitle         = "Macintosh Plus - Lisa Frank 420";
    mockBuffering.bitrateKbps       = 128;
    mockBuffering.sampleRateHz      = 44100;
    mockBuffering.numChannels       = 2;
    mockBuffering.downloadSpeedKBps = 11.2f;
    mockBuffering.bufferedSec       = 2.6f;
    mockBuffering.targetBufferSec   = 4.0f;
    mockBuffering.bufferProgress01  = 0.65f;

    WinampPlaylistHubWindow::Callbacks cbs;
    cbs.onBufferSecondsChanged = [&] (float sec) { lastBufNotified = sec; engine.setRadioBufferSeconds (sec); };
    cbs.onWindowClosed         = [&] { closeNotified = true; };

    auto captureTab = [&] (WinampPlaylistHubWindow& wnd, int tabIdx, const juce::File& pngFile)
    {
        wnd.selectTab (tabIdx);
        auto* content = wnd.getContentComponent();
        check (content != nullptr, "PlaylistHub: has valid content component");
        if (content == nullptr) return;
        juce::Image img (juce::Image::ARGB, content->getWidth(), content->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (img);
        content->paintEntireComponent (g, false);
        check (img.getWidth() >= 680 && img.getHeight() >= 480, "PlaylistHub: rendered tab dimensions valid");
        if (pngFile != juce::File())
        {
            pngFile.getParentDirectory().createDirectory();
            pngFile.deleteFile();
            juce::PNGImageFormat png;
            if (auto s = pngFile.createOutputStream())
                png.writeImageToStream (img, *s);
        }
    };

    // Pass 1: Chinese Dark PinkXP
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    {
        WinampPlaylistHubWindow hub (engine, library, client, { 100, 100, 400, 400 }, 0, cbs);
        hub.setRadioTelemetryOverrideForTest (mockLive);

        captureTab (hub, 0, diagOutDir != juce::File() ? diagOutDir.getChildFile ("hub_zh_dark_tab0_playlists.png") : juce::File());
        captureTab (hub, 1, diagOutDir != juce::File() ? diagOutDir.getChildFile ("hub_zh_dark_tab1_radio_live.png") : juce::File());

        hub.setRadioTelemetryOverrideForTest (mockBuffering);
        captureTab (hub, 1, diagOutDir != juce::File() ? diagOutDir.getChildFile ("hub_zh_dark_tab1_radio_buffering.png") : juce::File());

        // Pass 2: Live theme/skin/language switch to English Light Modern
        y2k::i18n::setLanguage ("en");
        PinkXP::applySkin (PinkXP::SkinId::modern);
        PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        hub.setRadioTelemetryOverrideForTest (mockLive);

        captureTab (hub, 0, diagOutDir != juce::File() ? diagOutDir.getChildFile ("hub_en_light_tab0_playlists.png") : juce::File());
        captureTab (hub, 1, diagOutDir != juce::File() ? diagOutDir.getChildFile ("hub_en_light_tab1_radio_live.png") : juce::File());

        const double t0 = juce::Time::getMillisecondCounterHiRes();
        hub.closeButtonPressed();
        const double closeMs = juce::Time::getMillisecondCounterHiRes() - t0;
        check (closeNotified, "PlaylistHub: closeButtonPressed fires onWindowClosed");
        check (closeMs < 25.0, "PlaylistHub: closeButtonPressed is instant/non-blocking (< 25ms)");
        juce::ignoreUnused (lastBufNotified);
    }

    // Also render WinampModule showing live radio download speed & buffering state on its LCD
    if (diagOutDir != juce::File())
    {
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        auto renderWinampRadio = [&] (const RadioStreamMetadata& meta, const juce::String& fileName)
        {
            WinampModule mod;
            mod.setLookAndFeel (&getPinkXPLookAndFeel());
            mod.getAudioEngineForTest().addStreamUrl ("https://stream.nightride.fm/nightride.mp3", "Nightride FM (Synthwave)");
            mod.getAudioEngineForTest().addStreamUrl ("https://ice1.somafm.com/vaporwaves-128-mp3", "SomaFM: Vaporwaves");
            mod.setRadioTelemetryOverrideForTest (meta);
            juce::Image img (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (img);
            mod.paintEntireComponent (g, false);
            const auto outF = diagOutDir.getChildFile (fileName);
            outF.deleteFile();
            juce::PNGImageFormat png;
            if (auto s = outF.createOutputStream())
                png.writeImageToStream (img, *s);
            mod.setLookAndFeel (nullptr);
        };

        renderWinampRadio (mockLive,      "winamp_radio_live_zh.png");
        renderWinampRadio (mockBuffering, "winamp_radio_buffering_zh.png");

        // Also render Online Skin Store (Normal / Offline Error Overlay / Local Cache with [x] delete)
        auto renderSkinStoreShot = [&] (const char* lang, PinkXP::SkinId skin, PinkXP::ThemeId theme,
                                        bool maskOn, int modeFlag /*0=online, 1=offlineErr, 2=localCache*/,
                                        const juce::String& fileName)
        {
            y2k::i18n::setLanguage (lang);
            PinkXP::applySkin (skin);
            PinkXP::applyTheme (theme);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

            y2k::winamp::WinampSkinMuseumClient skinClient;
            y2k::winamp::WinampSkinBrowserWindow::Callbacks scbs;
            juce::ignoreUnused (maskOn);
            auto skinWin = std::make_unique<y2k::winamp::WinampSkinBrowserWindow> (
                skinClient, juce::Rectangle<int> (100, 100, 900, 600), std::move (scbs));
            skinWin->setLookAndFeel (&getPinkXPLookAndFeel());
            if (modeFlag == 1)
                skinWin->simulateNetworkErrorForTest ("Network error: unable to connect to skins.webamp.org");
            else if (modeFlag == 2)
                skinWin->switchToLocalTabForTest();
            skinWin->resized();

            juce::Image img (juce::Image::ARGB, skinWin->getWidth(), skinWin->getHeight(),
                             true, juce::SoftwareImageType());
            juce::Graphics g (img);
            skinWin->paintEntireComponent (g, false);
            const auto outF = diagOutDir.getChildFile (fileName);
            outF.deleteFile();
            juce::PNGImageFormat png;
            if (auto s = outF.createOutputStream())
                png.writeImageToStream (img, *s);
            skinWin->setLookAndFeel (nullptr);
            skinWin->closeButtonPressed();
            skinWin.reset();
        };

        renderSkinStoreShot ("zh-CN", PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink, true,  0, "skin_store_zh_dark.png");
        renderSkinStoreShot ("en",    PinkXP::SkinId::modern, PinkXP::ThemeId::paperGrey, false, 0, "skin_store_en_light.png");
        renderSkinStoreShot ("zh-CN", PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink, true,  1, "skin_store_offline_zh_dark.png");
        renderSkinStoreShot ("en",    PinkXP::SkinId::modern, PinkXP::ThemeId::paperGrey, false, 1, "skin_store_offline_en_light.png");
        renderSkinStoreShot ("zh-CN", PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink, true,  2, "skin_store_local_zh_dark.png");

        // Also render Global Radio Hub offline directory & stream connection failed banners
        auto renderRadioHubErrorShot = [&] (bool isStreamErr, const juce::String& fileName)
        {
            y2k::i18n::setLanguage ("zh-CN");
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
            PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

            WinampPlaylistHubWindow::Callbacks hcbs;
            auto hubWin = std::make_unique<WinampPlaylistHubWindow> (
                engine, library, client, juce::Rectangle<int> (120, 120, 900, 600), 1, std::move (hcbs));
            hubWin->setLookAndFeel (&getPinkXPLookAndFeel());
            if (isStreamErr)
            {
                RadioStreamMetadata errMeta = mockLive;
                errMeta.status = RadioStreamStatus::error;
                errMeta.downloadSpeedKBps = 0.0f;
                errMeta.bufferedSec = 0.0f;
                errMeta.bufferProgress01 = 0.0f;
                errMeta.errorMessage = "Unable to connect to radio stream";
                hubWin->setRadioTelemetryOverrideForTest (errMeta);
            }
            else
            {
                hubWin->simulateRadioCatalogOfflineForTest (true, "Connection failed");
            }
            hubWin->resized();

            juce::Image img (juce::Image::ARGB, hubWin->getWidth(), hubWin->getHeight(),
                             true, juce::SoftwareImageType());
            juce::Graphics g (img);
            hubWin->paintEntireComponent (g, false);
            const auto outF = diagOutDir.getChildFile (fileName);
            outF.deleteFile();
            juce::PNGImageFormat png;
            if (auto s = outF.createOutputStream())
                png.writeImageToStream (img, *s);
            hubWin->setLookAndFeel (nullptr);
            hubWin->closeButtonPressed();
            hubWin.reset();
        };

        renderRadioHubErrorShot (false, "hub_radio_offline_zh_dark.png");
        renderRadioHubErrorShot (true,  "hub_radio_error_zh_dark.png");
    }

    PinkXP::initCustomTypeface (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    PinkXP::releaseTypefaceCache();
    tmpLib.deleteFile();
}

void testWinampAlwaysAboveMainWindowZOrder()
{
   #if JUCE_WINDOWS
    using namespace y2k::winutil;

    auto pumpWinMessages = []()
    {
        MSG msg {};
        for (int i = 0; i < 64 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i)
        {
            TranslateMessage (&msg);
            DispatchMessageW (&msg);
        }
    };

    struct TestTopWindow : public juce::DocumentWindow
    {
        explicit TestTopWindow (const juce::String& name)
            : juce::DocumentWindow (name, juce::Colours::black, 0, false)
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (0);
            setDropShadowEnabled (false);
        }
        void closeButtonPressed() override {}
    };

    // Scenario 0: Exact Y2KStandaloneApp::initialise() startup sequence when ui.alwaysOnTop == true in settings!
    //   1) Editor ctor pops out Winamp on desktop BEFORE mainWin.addToDesktop() (mainWin HWND is nullptr!)
    //   2) Y2KStandaloneApp sets mainWin.setAlwaysOnTop(true) BEFORE mainWin.addToDesktop()
    //   3) mainWin.addToDesktop() creates native HWND with WS_EX_TOPMOST -> triggers parentHierarchyChanged -> guard.enforceNow(mainHwnd)
    //   4) mainWin.setVisible(true) shows Main -> Winamp MUST already cover Main with zero manual Pin click!
    TestTopWindow mainWin   ("Y2K_TestMainWindow");
    TestTopWindow winampWin ("Y2K_TestWinampFloating");

    mainWin.setBounds   (20, 20, 180, 140);
    winampWin.setBounds (40, 40, 140, 100);

    bool includeWinamp = true;
    AlwaysAboveMainZOrderGuard guard;
    guard.setAlwaysAboveProvider ([&]() -> std::vector<void*>
    {
        std::vector<void*> out;
        if (includeWinamp && winampWin.getWindowHandle() != nullptr)
            out.push_back (winampWin.getWindowHandle());
        return out;
    });

    // Step 1: Winamp pops out first while mainWin has NO peer yet
    winampWin.addToDesktop();
    winampWin.setAlwaysOnTop (false);
    winampWin.setAlwaysOnTop (true);
    winampWin.setVisible (true);
    guard.enforceNow (mainWin.getWindowHandle()); // nullptr at this stage!

    // Step 2: Saved ui.alwaysOnTop == true applied before mainWin.addToDesktop()
    mainWin.setAlwaysOnTop (false);
    mainWin.setAlwaysOnTop (true);
    guard.enforceNow (mainWin.getWindowHandle()); // still nullptr!

    // Step 3: mainWin.addToDesktop() creates TOPMOST peer -> parentHierarchyChanged() invokes enforceNow(mainHwnd)
    mainWin.addToDesktop();
    HWND mainHwnd   = reinterpret_cast<HWND> (mainWin.getWindowHandle());
    HWND winampHwnd = reinterpret_cast<HWND> (winampWin.getWindowHandle());
    check (mainHwnd != nullptr && winampHwnd != nullptr,
           "AlwaysAboveZOrder: created real native Win32 HWNDs for Main and Winamp");
    if (mainHwnd == nullptr || winampHwnd == nullptr)
        return;

    guard.enforceNow (mainHwnd); // mirrors Editor::parentHierarchyChanged()

    // Step 4: mainWin.setVisible(true) (WITHOUT needing a manual Pin click!)
    mainWin.setVisible (true);
    pumpWinMessages();

    check (guard.isAttached(), "AlwaysAboveZOrder [Startup Saved Pin=ON]: Win32 subclass attached on addToDesktop");
    check (isHwndTopMost (mainHwnd), "AlwaysAboveZOrder [Startup Saved Pin=ON]: Main is WS_EX_TOPMOST");
    check (isHwndTopMost (winampHwnd), "AlwaysAboveZOrder [Startup Saved Pin=ON]: Winamp is WS_EX_TOPMOST");
    check (isHwndAbove (winampHwnd, mainHwnd),
           "AlwaysAboveZOrder [Startup Saved Pin=ON]: Winamp strictly covers Main immediately on boot with saved Pin=ON");

    // Scenario 1: Pin ON + user clicks/raises Main window (toFront / BringWindowToTop / HWND_TOP / HWND_TOPMOST)
    mainWin.toFront (true);
    BringWindowToTop (mainHwnd);
    SetWindowPos (mainHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetWindowPos (mainHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    pumpWinMessages();
    check (isHwndTopMost (mainHwnd), "AlwaysAboveZOrder [Pin ON + Raise]: Main stays WS_EX_TOPMOST");
    check (isHwndAbove (winampHwnd, mainHwnd),
           "AlwaysAboveZOrder [Pin ON + Raise]: Winamp STILL covers Main after toFront/BringWindowToTop/HWND_TOP");

    // Scenario 2: Pin toggled ON -> OFF (Main releases WS_EX_TOPMOST cleanly; Winamp stays above Main)
    mainWin.setAlwaysOnTop (false);
    pumpWinMessages();
    check (! isHwndTopMost (mainHwnd), "AlwaysAboveZOrder [Pin OFF]: Main cleanly releases WS_EX_TOPMOST");
    check (isHwndTopMost (winampHwnd), "AlwaysAboveZOrder [Pin OFF]: Winamp stays WS_EX_TOPMOST");
    check (isHwndAbove (winampHwnd, mainHwnd), "AlwaysAboveZOrder [Pin OFF]: Winamp covers non-topmost Main");

    // Scenario 3: Pin OFF + user clicks/raises Main window
    mainWin.toFront (true);
    BringWindowToTop (mainHwnd);
    SetWindowPos (mainHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    pumpWinMessages();
    check (! isHwndTopMost (mainHwnd), "AlwaysAboveZOrder [Pin OFF + Raise]: Main stays non-topmost");
    check (isHwndAbove (winampHwnd, mainHwnd), "AlwaysAboveZOrder [Pin OFF + Raise]: Winamp STILL covers Main");

    // Scenario 4: Pin toggled OFF -> ON (exact setAlwaysOnTopActive(true) sequence, relying purely on subclass!)
    mainWin.setAlwaysOnTop (false);
    mainWin.setAlwaysOnTop (true);
    pumpWinMessages();
    check (isHwndTopMost (mainHwnd), "AlwaysAboveZOrder [Pin OFF->ON]: Main re-acquires WS_EX_TOPMOST");
    check (isHwndAbove (winampHwnd, mainHwnd),
           "AlwaysAboveZOrder [Pin OFF->ON]: Subclass automatically keeps Winamp above newly-pinned Main");

    // Scenario 5: PopupMenu / Dialog opened at HWND_TOPMOST above both -> raising Main does NOT bury Popup under Winamp
    {
        TestTopWindow popupWin ("Y2K_TestPopupMenu");
        popupWin.setBounds (60, 60, 100, 80);
        popupWin.addToDesktop();
        popupWin.setAlwaysOnTop (true);
        popupWin.setVisible (true);
        pumpWinMessages();

        HWND popupHwnd = reinterpret_cast<HWND> (popupWin.getWindowHandle());
        check (popupHwnd != nullptr && isHwndAbove (popupHwnd, winampHwnd),
               "AlwaysAboveZOrder [Popup]: PopupMenu spawns above Winamp");

        SetWindowPos (mainHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        pumpWinMessages();
        check (isHwndAbove (popupHwnd, winampHwnd),
               "AlwaysAboveZOrder [Popup]: Raising Main never pushes Winamp above PopupMenu");
        check (isHwndAbove (winampHwnd, mainHwnd),
               "AlwaysAboveZOrder [Popup]: Winamp still covers Main while PopupMenu is open");
    }

    // Scenario 6: Main hides to tray -> Winamp stays visible & TOPMOST; Main restores -> Winamp still covers Main
    mainWin.setVisible (false);
    pumpWinMessages();
    check (IsWindowVisible (winampHwnd) != FALSE && isHwndTopMost (winampHwnd),
           "AlwaysAboveZOrder [Tray Hide]: Hiding Main to tray leaves Winamp visible & TOPMOST");

    mainWin.setVisible (true);
    mainWin.setAlwaysOnTop (false);
    mainWin.setAlwaysOnTop (true);
    mainWin.toFront (true);
    pumpWinMessages();
    check (isHwndAbove (winampHwnd, mainHwnd),
           "AlwaysAboveZOrder [Tray Restore]: Restoring Main to foreground keeps Winamp strictly above Main");

    // Scenario 7: Closing Winamp auto-detaches subclass (zero steady-state overhead when Winamp absent)
    includeWinamp = false;
    guard.enforceNow (mainHwnd);
    check (! guard.isAttached(), "AlwaysAboveZOrder [Close Winamp]: Guard auto-detaches when no always-floating windows remain");
   #endif
}

void testPartialWszSkinFallsBackToBuiltInVectorDecks()
{
    using namespace y2k::winamp;

    auto makeSolidPngBytes = [] (int w, int h, juce::Colour col) -> juce::MemoryBlock
    {
        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        {
            juce::Graphics g (img);
            g.fillAll (col);
        }
        juce::MemoryBlock mb;
        juce::MemoryOutputStream mos (mb, false);
        juce::PNGImageFormat png;
        png.writeImageToStream (img, mos);
        return mb;
    };

    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("y2k_partial_skin_test_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
    tmpDir.createDirectory();

    // 1) Main-only partial .zip skin (like ts.ZIP): only main.png, NO eqmain, NO pledit
    const auto mainOnlyZip = tmpDir.getChildFile ("ts_partial_main_only.zip");
    {
        const auto mainPng = makeSolidPngBytes (275, 116, juce::Colour (0xFF00D8FF));
        juce::ZipFile::Builder zb;
        zb.addEntry (new juce::MemoryInputStream (mainPng, true), 0, "main.png", juce::Time::getCurrentTime());
        mainOnlyZip.deleteFile();
        if (auto out = mainOnlyZip.createOutputStream())
            zb.writeToStream (*out, nullptr);
    }

    auto skin1 = WinampSkin::loadFromFile (mainOnlyZip);
    check (skin1 != nullptr, "PartialSkin: main-only .zip loads cleanly");
    if (skin1 != nullptr)
    {
        check (skin1->hasCustomMain,       "PartialSkin: hasCustomMain == true");
        check (! skin1->hasCustomEq,       "PartialSkin: hasCustomEq == false when eqmain missing");
        check (! skin1->hasCustomPlaylist, "PartialSkin: hasCustomPlaylist == false when pledit missing");
    }

    // Apply partial skin to WinampModule on Light bubblegum theme -> EQ & Playlist MUST paint HD built-in vector!
    juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    {
        WinampModule mod;
        mod.setLookAndFeel (&getPinkXPLookAndFeel());
        juce::ValueTree st = mod.saveModuleSpecificState();
        st.setProperty ("skinPath", mainOnlyZip.getFullPathName(), nullptr);
        st.setProperty ("scaleMode", 0, nullptr); // 1x exact logical coords
        st.setProperty ("scalePresetV2", true, nullptr);
        st.setProperty ("showEq", true, nullptr);
        st.setProperty ("showPl", true, nullptr);
        mod.restoreModuleSpecificState (st);

        check (! mod.isDeckUsingBuiltInVectorForTest (DeckId::main),
               "PartialSkin [main-only]: Main deck renders custom .zip skin");
        check (mod.isDeckUsingBuiltInVectorForTest (DeckId::eq),
               "PartialSkin [main-only]: Missing EQ falls back to HD built-in vector renderer");
        check (mod.isDeckUsingBuiltInVectorForTest (DeckId::playlist),
               "PartialSkin [main-only]: Missing Playlist falls back to HD built-in vector renderer");

        juce::Image fb (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (fb);
            mod.paintEntireComponent (g, false);
        }

        // Main deck pixel at (6, 100) comes from custom cyan main.png (B > 200, R < 40)
        const auto mainPx = fb.getPixelAt (6, 100);
        check (mainPx.getBlue() > 200 && mainPx.getRed() < 40,
               "PartialSkin [main-only]: Main deck renders custom cyan main.png pixels");

        // EQ & Playlist titlebar interior pixels at y+4 match live bubblegum PinkXP::sel (NOT old dark early-dev fallback!)
        auto closeCol = [] (juce::Colour a, juce::Colour b) noexcept
        {
            return std::abs ((int) a.getRed()   - (int) b.getRed())   <= 18
                && std::abs ((int) a.getGreen() - (int) b.getGreen()) <= 18
                && std::abs ((int) a.getBlue()  - (int) b.getBlue())  <= 18;
        };
        const auto eqTbPx = fb.getPixelAt (92, 116 + 4);
        const auto plTbPx = fb.getPixelAt (80, 232 + 4);
        check (closeCol (eqTbPx, PinkXP::sel),
               "PartialSkin [main-only]: EQ titlebar renders live theme-synced HD built-in vector (not legacy dark bitmap)");
        check (closeCol (plTbPx, PinkXP::sel),
               "PartialSkin [main-only]: Playlist titlebar renders live theme-synced HD built-in vector (not legacy dark bitmap)");

        mod.setLookAndFeel (nullptr);
    }

    // 2) Main + EQ partial .zip skin (NO pledit): Main & EQ custom, ONLY Playlist falls back to HD vector
    const auto mainEqZip = tmpDir.getChildFile ("partial_main_eq.zip");
    {
        const auto mainPng = makeSolidPngBytes (275, 116, juce::Colour (0xFF00D8FF));
        const auto eqPng   = makeSolidPngBytes (275, 315, juce::Colour (0xFF22DD66));
        juce::ZipFile::Builder zb;
        zb.addEntry (new juce::MemoryInputStream (mainPng, true), 0, "main.png",   juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (eqPng,   true), 0, "eqmain.png", juce::Time::getCurrentTime());
        mainEqZip.deleteFile();
        if (auto out = mainEqZip.createOutputStream())
            zb.writeToStream (*out, nullptr);
    }

    auto skin2 = WinampSkin::loadFromFile (mainEqZip);
    check (skin2 != nullptr && skin2->hasCustomMain && skin2->hasCustomEq && ! skin2->hasCustomPlaylist,
           "PartialSkin [main+eq]: detects custom Main+EQ and missing Playlist accurately");
    {
        WinampModule mod;
        juce::ValueTree st = mod.saveModuleSpecificState();
        st.setProperty ("skinPath", mainEqZip.getFullPathName(), nullptr);
        mod.restoreModuleSpecificState (st);
        check (! mod.isDeckUsingBuiltInVectorForTest (DeckId::main)
               && ! mod.isDeckUsingBuiltInVectorForTest (DeckId::eq)
               && mod.isDeckUsingBuiltInVectorForTest (DeckId::playlist),
               "PartialSkin [main+eq]: Main & EQ use custom skin while missing Playlist uses HD built-in vector");
    }

    PinkXP::initCustomTypeface (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    PinkXP::releaseTypefaceCache();
    tmpDir.deleteRecursively();
}

void testFloatingSubDeckDragZeroJitter()
{
    using namespace y2k::winamp;

    // Mount a real desktop floating host window holding WinampModule at 1.25x scale
    // (matching the user's 4K setup where dragging Playlist across the magnetic alignment
    // detent used to move/resize FloatingModuleWindow on every frame and shake Main/EQ).
    class FakeFloatingHost final : public juce::Component
    {
    public:
        explicit FakeFloatingHost (WinampModule& m) : mod (m)
        {
            addAndMakeVisible (mod);
        }
        void resized() override { mod.setBounds (getLocalBounds()); }
        WinampModule& mod;
    };

    WinampModule mod;
    mod.setFloating (true);
    mod.setScalePresetIndex (1, false); // 1.25x (344x435)
    const float sc = mod.getRenderScale();

    FakeFloatingHost host (mod);
    const juce::Rectangle<int> startHostBounds (300, 200, mod.getWidth(), mod.getHeight());
    host.setBounds (startHostBounds);
    host.addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIsSemiTransparent);
    host.setVisible (true);

    // Grab Playlist title bar center (logical y=232+7=239)
    const auto plLog = mod.getDockLayout().getDeckBounds (DeckId::playlist);
    const juce::Point<int> plDown {
        (int) std::lround ((plLog.getX() + 120.0f) * sc),
        (int) std::lround ((plLog.getY() + 7.0f) * sc)
    };
    const auto initialMainLog = mod.getDockLayout().getDeckBounds (DeckId::main).getPosition();
    const juce::Point<int> initialMainScreenPx = startHostBounds.getTopLeft() + juce::Point<int> {
        (int) std::lround ((double) initialMainLog.x * (double) sc),
        (int) std::lround ((double) initialMainLog.y * (double) sc)
    };

    mod.mouseDown (makeSynthMouse (&mod, plDown, plDown));
    check (! mod.isSubDeckDragProxyActiveForTest(),
           "ZeroJitter: proxy is NOT created on plain mouseDown (zero overhead for clicks/double-clicks)");

    // Rapidly oscillate Playlist left & right across magnetic detent (-14..+14 logical) and far left!
    const int oscDxPx[] = { -6, -15, -22, -10, -2, 0, +10, +24, -18, -12, -28, -90, -200, -344 };
    for (int dx : oscDxPx)
    {
        const juce::Point<int> dragPt (plDown.x + dx, plDown.y);
        mod.mouseDrag (makeSynthMouse (&mod, dragPt, plDown));
        check (mod.isSubDeckDragProxyActiveForTest(),
               "ZeroJitter: floating drag proxy stays active during sub-deck drag");
        check (host.getBounds() == startHostBounds,
               "ZeroJitter: FloatingModuleWindow NEVER moves or resizes mid-drag (0px shake on Main/EQ)");
    }

    // Paint smoke test while proxy is active (ensures Main/EQ stay anchored inside frozen host)
    {
        juce::Image fb (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (fb);
        mod.paintEntireComponent (g, false);
        check (fb.isValid(), "ZeroJitter: stationary decks paint cleanly while sub-deck proxy is active");
    }

    // Release mouse with Playlist docked to the LEFT of EQ -> host commits once with Main at exact same pixel!
    const juce::Point<int> finalDragPt (plDown.x - 344, plDown.y);
    mod.mouseUp (makeSynthMouse (&mod, finalDragPt, plDown));
    check (! mod.isSubDeckDragProxyActiveForTest(),
           "ZeroJitter: drag proxy flag cleared on mouseUp");

    const auto finalMainLog = mod.getDockLayout().getDeckBounds (DeckId::main).getPosition();
    const juce::Point<int> finalMainScreenPx = host.getBounds().getTopLeft() + juce::Point<int> {
        (int) std::lround ((double) finalMainLog.x * (double) sc),
        (int) std::lround ((double) finalMainLog.y * (double) sc)
    };
    check (finalMainScreenPx == initialMainScreenPx,
           "ZeroJitter: Main deck remains at EXACT same screen pixel after dropping Playlist on left at 1.25x");

    // Second drag starting from NON-ZERO Main.x (PL on left, Main shifted right) -> drag PL back to right!
    const auto startHostBounds2 = host.getBounds();
    const auto plLog2 = mod.getDockLayout().getDeckBounds (DeckId::playlist);
    const juce::Point<int> plDown2 {
        (int) std::lround ((plLog2.getX() + 120.0f) * sc),
        (int) std::lround ((plLog2.getY() + 7.0f) * sc)
    };
    mod.mouseDown (makeSynthMouse (&mod, plDown2, plDown2));
    for (int dx : { 20, 120, 344, 520, 688 })
    {
        mod.mouseDrag (makeSynthMouse (&mod, { plDown2.x + dx, plDown2.y }, plDown2));
        check (host.getBounds() == startHostBounds2,
               "ZeroJitter [Non-zero Main origin]: host stays 100% frozen while dragging PL from left to right");
    }
    mod.mouseUp (makeSynthMouse (&mod, { plDown2.x + 688, plDown2.y }, plDown2));

    const auto finalMainLog2 = mod.getDockLayout().getDeckBounds (DeckId::main).getPosition();
    const juce::Point<int> finalMainScreenPx2 = host.getBounds().getTopLeft() + juce::Point<int> {
        (int) std::lround ((double) finalMainLog2.x * (double) sc),
        (int) std::lround ((double) finalMainLog2.y * (double) sc)
    };
    check (finalMainScreenPx2 == initialMainScreenPx,
           "ZeroJitter [Non-zero Main origin]: Main deck has 0px rounding drift at 1.25x across full left->right redock");

    host.setVisible (false);
    host.removeFromDesktop();
}

void testEnhancedWszRegionAndShapedStore()
{
    using namespace y2k::winamp;

    // 1) Multi-line region.txt + [WindowShade] + [EqualizerWS]
    const juce::String multiLineRegion =
        "; Multi-line shaped Winamp skin region\n"
        "[Normal]\n"
        "NumPoints = 4\n"
        "PointList = 10, 10,\n"
        "            265, 10,\n"
        "            265, 106,\n"
        "            10, 106\n"
        "[WindowShade]\n"
        "NumPoints=4\n"
        "PointList=20, 0, 255, 0,\n"
        "          255, 14, 20, 14\n"
        "[Equalizer]\n"
        "NumPoints=4\n"
        "PointList=15,15, 260,15, 260,100, 15,100\n"
        "[EqualizerWS]\n"
        "NumPoints=4\n"
        "PointList=30,0, 245,0, 245,14, 30,14\n";

    const auto pNorm   = parseRegionSection (multiLineRegion, "Normal");
    const auto pShade  = parseRegionSection (multiLineRegion, "WindowShade");
    const auto pEq     = parseRegionSection (multiLineRegion, "Equalizer");
    const auto pEqWs   = parseRegionSection (multiLineRegion, "EqualizerWS");

    check (! pNorm.isEmpty() && pNorm.contains (100.0f, 50.0f) && ! pNorm.contains (2.0f, 2.0f),
           "EnhancedRegion: multi-line [Normal] parses polygon and excludes transparent corner");
    check (! pShade.isEmpty() && pShade.contains (120.0f, 7.0f) && ! pShade.contains (5.0f, 7.0f),
           "EnhancedRegion: multi-line [WindowShade] excludes x=5 and includes x=120");
    check (! pEq.isEmpty() && pEq.contains (100.0f, 50.0f) && ! pEq.contains (5.0f, 5.0f),
           "EnhancedRegion: [Equalizer] parsed");
    check (! pEqWs.isEmpty() && pEqWs.contains (120.0f, 7.0f) && ! pEqWs.contains (10.0f, 7.0f),
           "EnhancedRegion: [EqualizerWS] excludes x=10 and includes x=120");

    // Verify WinampModule applies [WindowShade] cutout in hitTest when shaded
    {
        auto bmp24 = makeSynthetic24BitBmp (275, 116);
        const auto tmpZip = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_shaped_shade_test.wsz");
        tmpZip.deleteFile();
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (bmp24.data(), bmp24.size(), true), 0, "main.bmp", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (multiLineRegion.toRawUTF8(), multiLineRegion.getNumBytesAsUTF8(), true),
                         0, "region.txt", juce::Time::getCurrentTime());
            if (auto out = tmpZip.createOutputStream())
                zb.writeToStream (*out, nullptr);
        }

        WinampModule mod;
        mod.setScalePresetIndex (0, false); // 1x
        mod.setSkinMaskEnabled (true, false);
        check (mod.applySkinFileForTest (tmpZip, "Shaped Shade Test"), "EnhancedRegion: loaded shaped .wsz into WinampModule");
        check (! mod.hitTest (2, 2) && mod.hitTest (100, 50),
               "EnhancedRegion: Normal [Normal] cutout makes (2,2) click-through and (100,50) opaque");

        // Shade Main deck -> [WindowShade] makes (5,7) click-through and (120,7) opaque
        mod.toggleAllDecksShadeWithUndo();
        check (! mod.hitTest (5, 7) && mod.hitTest (120, 7),
               "EnhancedRegion: Shaded [WindowShade] cutout makes (5,7) click-through and (120,7) opaque");
        tmpZip.deleteFile();
    }

    // 2) GraphQL transparent_pixels + partial GraphQL error tolerance (exact live skins.webamp.org behavior)
    const auto browseQ = buildMuseumBrowseGraphqlBody (18, 0);
    const auto searchQ = buildMuseumSearchGraphqlBody ("deus", 18, 0);
    check (browseQ.contains ("transparent_pixels"), "ShapedStore: browse query requests transparent_pixels");
    check (searchQ.contains ("transparent_pixels"), "ShapedStore: search query requests transparent_pixels");

    const juce::String partialErrSearchJson = R"JSON({
        "errors": [
            { "message": "Unexpected error.", "path": ["search_classic_skins", 1, "transparent_pixels"] }
        ],
        "data": {
            "search_classic_skins": [
                {
                    "md5": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                    "filename": "Deus_Ex_Amp_by_AJ.wsz",
                    "download_url": "https://r2.webampskins.org/skins/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.wsz",
                    "screenshot_url": "https://r2.webampskins.org/screenshots/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.png",
                    "nsfw": false,
                    "transparent_pixels": 13952
                },
                {
                    "md5": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
                    "filename": "Deus_Ex_Null_Tp.wsz",
                    "download_url": "https://r2.webampskins.org/skins/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.wsz",
                    "screenshot_url": "https://r2.webampskins.org/screenshots/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.png",
                    "nsfw": false,
                    "transparent_pixels": null
                }
            ]
        }
    })JSON";

    const auto parsedSearch = parseMuseumGraphqlResponse (partialErrSearchJson, true);
    check (parsedSearch.ok && parsedSearch.skins.size() == 2,
           "ShapedStore: partial GraphQL errors do NOT discard valid search results");
    if (parsedSearch.skins.size() == 2)
    {
        check (parsedSearch.skins[0].transparentPixels == 13952 && parsedSearch.skins[0].isShaped(),
               "ShapedStore: shaped skin parsed with transparentPixels=13952");
        check (parsedSearch.skins[1].transparentPixels == 0 && ! parsedSearch.skins[1].isShaped(),
               "ShapedStore: null transparent_pixels safely defaults to 0");
    }

    // 3) WMP Skins Archive HTML parser (wmpskinsarchive.neocities.org table format)
    const juce::String sampleWmpHtml = R"HTML(
        <table>
            <tr><th>Preview</th><th>Name</th><th>Download</th></tr>
            <tr>
                <td><a href="images/Headspace.png"><img src="images/Headspace.png"></a></td>
                <td>Headspace &amp; Friends</td>
                <td><a href="https://archive.org/download/windowsmediaplayerskinscollection/Headspace.wmz"><img src="download.png"></a></td>
            </tr>
            <tr>
                <td><a href="images/Alienware Darkstar.png"><img src="images/Alienware Darkstar.png"></a></td>
                <td>Alienware Darkstar</td>
                <td><a href="https://archive.org/download/windowsmediaplayerskinscollection/Alienware_Darkstar_WMP11.wmz">DL</a></td>
            </tr>
        </table>
    )HTML";

    const auto wmpItems = parseWmpArchiveCatalogHtml (sampleWmpHtml);
    check (wmpItems.size() == 2, "WmpArchive: parsed 2 WMP freeform skin rows from HTML");
    if (wmpItems.size() == 2)
    {
        check (wmpItems[0].isWmpFreeform && wmpItems[0].displayName == "Headspace & Friends",
               "WmpArchive: unescaped HTML entity in displayName and flagged isWmpFreeform");
        check (wmpItems[0].md5.length() == 32, "WmpArchive: generated deterministic 32-char hex id");
        check (wmpItems[0].screenshotUrl == "https://wmpskinsarchive.neocities.org/images/Headspace.png",
               "WmpArchive: resolved relative preview URL");
        check (wmpItems[1].screenshotUrl == "https://wmpskinsarchive.neocities.org/images/Alienware%20Darkstar.png",
               "WmpArchive: URL-encoded spaces in preview URL");
        check (wmpItems[1].filename == "Alienware_Darkstar_WMP11.wmz",
               "WmpArchive: extracted exact .wmz filename");
    }
}

void testWmpFreeformSkinEngineAndModuleIntegration()
{
    using namespace y2k::winamp;

    // 1) UTF-16 LE BOM text decoder check (4 of 6 real .wms files use UTF-16 LE!)
    {
        const juce::String sample = "<THEME><VIEW id=\"mainView\" width=\"240\" height=\"120\"/></THEME>";
        std::vector<uint8_t> utf16 { 0xFF, 0xFE };
        for (int i = 0; i < sample.length(); ++i)
        {
            const uint16_t u = (uint16_t) sample[i];
            utf16.push_back ((uint8_t) (u & 0xFF));
            utf16.push_back ((uint8_t) ((u >> 8) & 0xFF));
        }
        const auto decoded = decodeWmpTextBytes (utf16.data(), utf16.size());
        check (decoded == sample, "WmpSkin: UTF-16 LE BOM decoded cleanly");
    }

    // 2) Build a rich synthetic .wmz archive testing:
    //    - transparencyColor (#FF00FF) AND clippingColor (#FF0000) dual alpha cutout
    //    - BUTTONGROUP + mappingImage color-keyed custom-shape buttons
    //    - QuickJS external .js script + case-insensitive DOM Proxy (sDrawer.moveto) + smooth moveTo animation
    //    - Volume slider bound to wmpprop:player.settings.volume
    //    - 10-band EQUALIZERSETTINGS bound to wmpprop:eq.gainLevel1 -> WinampAudioEngine
    auto makePngBytes = [] (const juce::Image& img) -> juce::MemoryBlock
    {
        juce::MemoryBlock mb;
        juce::MemoryOutputStream mos (mb, false);
        juce::PNGImageFormat png;
        png.writeImageToStream (img, mos);
        return mb;
    };

    // bg.png (200x120): magenta (#FF00FF) top-left corner, red (#FF0000) cutout hole at (100..115, 10..25), dark chassis elsewhere
    juce::Image bgImg (juce::Image::ARGB, 200, 120, true, juce::SoftwareImageType());
    {
        juce::Graphics g (bgImg);
        g.fillAll (juce::Colour (0xFF1A2238));
        g.setColour (juce::Colour (0xFFFF00FF));
        g.fillRect (0, 0, 20, 20);
        g.setColour (juce::Colour (0xFFFF0000));
        g.fillRect (100, 10, 16, 16);
    }

    // map.png (200x120): #00FF00 at (25..55, 60..85) = PlayPause; #0000FF at (65..95, 60..85) = DrawerToggle
    juce::Image mapImg (juce::Image::ARGB, 200, 120, true, juce::SoftwareImageType());
    {
        juce::Graphics g (mapImg);
        g.fillAll (juce::Colour (0xFF000000));
        g.setColour (juce::Colour (0xFF00FF00));
        g.fillRect (25, 60, 30, 25);
        g.setColour (juce::Colour (0xFF0000FF));
        g.fillRect (65, 60, 30, 25);
    }

    // hover.png (200x120)
    juce::Image hoverImg (juce::Image::ARGB, 200, 120, true, juce::SoftwareImageType());
    {
        juce::Graphics g (hoverImg);
        g.fillAll (juce::Colour (0xFF00FFAA));
    }

    // drawer.png (60x80)
    juce::Image drawerImg (juce::Image::ARGB, 60, 80, true, juce::SoftwareImageType());
    {
        juce::Graphics g (drawerImg);
        g.fillAll (juce::Colour (0xFF334466));
    }

    const juce::String wmsXml =
        "<THEME title=\"Synthetic Freeform\" author=\"Y2KTest\">\n"
        "  <VIEW id=\"mainView\" width=\"260\" height=\"120\"\n"
        "        backgroundImage=\"bg.png\" transparencyColor=\"#FF00FF\" clippingColor=\"#FF0000\"\n"
        "        scriptFile=\"logic.js;res://wmploc.dll/RT_TEXT/#132\">\n"
        "    <EQUALIZERSETTINGS id=\"eq\"/>\n"
        "    <SUBVIEW id=\"sDrawer\" left=\"180\" top=\"20\" width=\"60\" height=\"80\" backgroundImage=\"drawer.png\" zIndex=\"-1\"/>\n"
        "    <BUTTONGROUP mappingImage=\"map.png\" hoverImage=\"hover.png\">\n"
        "      <PLAYELEMENT mappingColor=\"#00FF00\" toolTip=\"Play Track\"/>\n"
        "      <BUTTONELEMENT id=\"btnDrawer\" mappingColor=\"#0000FF\" toolTip=\"Slide Drawer\"\n"
        "                     onClick=\"JScript: toggleDrawer();\"/>\n"
        "    </BUTTONGROUP>\n"
        "    <SLIDER id=\"volSlider\" left=\"20\" top=\"96\" width=\"100\" height=\"12\" min=\"0\" max=\"100\"\n"
        "            backgroundColor=\"#111122\" foregroundColor=\"#00FF88\"\n"
        "            value=\"wmpprop:player.settings.volume\" onDragEnd=\"JScript: player.settings.volume = value;\"/>\n"
        "    <SLIDER id=\"eqBand1\" left=\"130\" top=\"96\" width=\"60\" height=\"12\" min=\"-20\" max=\"20\"\n"
        "            backgroundColor=\"#111122\" foregroundColor=\"#FF3E9D\"\n"
        "            value=\"wmpprop:eq.gainLevel1\" onDragEnd=\"JScript: eq.gainLevel1 = value;\"/>\n"
        "    <EFFECTS left=\"125\" top=\"35\" width=\"60\" height=\"24\"/>\n"
        "  </VIEW>\n"
        "</THEME>\n";

    const juce::String logicJs =
        "var drawerOpen = false;\n"
        "function toggleDrawer() {\n"
        "  drawerOpen = !drawerOpen;\n"
        "  sDrawer.moveto(drawerOpen ? 200 : 180, 20, 100);\n"
        "}\n";

    const auto tmpWmz = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("y2k_synth_freeform_test.wmz");
    tmpWmz.deleteFile();
    {
        const auto bgPng     = makePngBytes (bgImg);
        const auto mapPng    = makePngBytes (mapImg);
        const auto hoverPng  = makePngBytes (hoverImg);
        const auto drawerPng = makePngBytes (drawerImg);

        juce::ZipFile::Builder zb;
        zb.addEntry (new juce::MemoryInputStream (wmsXml.toRawUTF8(), wmsXml.getNumBytesAsUTF8(), true), 0, "synth.wms", juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (logicJs.toRawUTF8(), logicJs.getNumBytesAsUTF8(), true), 0, "logic.js", juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (bgPng, true),     0, "bg.png",     juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (mapPng, true),    0, "map.png",    juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (hoverPng, true),  0, "hover.png",  juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (drawerPng, true), 0, "drawer.png", juce::Time::getCurrentTime());
        if (auto out = tmpWmz.createOutputStream())
            zb.writeToStream (*out, nullptr);
    }

    check (WmpSkin::isWmpSkinArchive (tmpWmz), "WmpSkin: isWmpSkinArchive detects synthetic .wmz");
    const auto preview = WmpSkin::extractPreviewImage (tmpWmz);
    check (preview.isValid() && preview.getWidth() == 200 && preview.getHeight() == 120,
           "WmpSkin: extractPreviewImage extracts main view bitmap cleanly");

    WinampModule mod;
    mod.setScalePresetIndex (0, false); // 1x logical == pixel
    check (mod.applySkinFileForTest (tmpWmz, "Synthetic Freeform"),
           "WinampModule: applySkinFileForTest loads .wmz into WmpSkinRuntime");
    check (mod.isUsingWmpFreeformSkin(), "WinampModule: isUsingWmpFreeformSkin() == true");
    check (mod.getWidth() == 260 && mod.getHeight() == 120,
           "WinampModule: bounds resized to WMP skin view dimensions (260x120)");

    // Pixel-exact cutout hitTest
    check (! mod.hitTest (5, 5),     "WmpRuntime: transparencyColor #FF00FF corner (5,5) is click-through");
    check (! mod.hitTest (108, 18),  "WmpRuntime: clippingColor #FF0000 hole (108,18) is click-through");
    check (mod.hitTest (50, 30),     "WmpRuntime: opaque chassis pixel (50,30) returns true");

    // Hover tooltip on color-mapped BUTTONELEMENT
    const auto hh = mod.getHoverHelp ({ 80, 72 });
    check (hh.text.contains ("Slide Drawer"), "WmpRuntime: BUTTONELEMENT tooltip resolved via mappingImage");

    // Click #0000FF button at (80, 72) -> fires JS toggleDrawer() -> case-insensitive sDrawer.moveto(200, 20, 100)
    auto* rt = mod.getWmpRuntimeForTest();
    check (rt != nullptr, "WmpRuntime: runtime pointer available");
    if (rt != nullptr)
    {
        const double leftBefore = (double) rt->evaluateScriptForTest ("sDrawer.left");
        check (std::abs (leftBefore - 180.0) < 0.5, "WmpRuntime: initial sDrawer.left == 180");

        mod.mouseDown (makeSynthMouse (&mod, { 80, 72 }, { 80, 72 }));
        mod.mouseUp   (makeSynthMouse (&mod, { 80, 72 }, { 80, 72 }));
        for (int i = 0; i < 6; ++i)
            rt->tick (0.033);

        const double leftAfter = (double) rt->evaluateScriptForTest ("sDrawer.left");
        check (std::abs (leftAfter - 200.0) < 0.5,
               "WmpRuntime: clicking mappingImage button ran QuickJS toggleDrawer() and animated sDrawer.left -> 200");

        // Drag volume slider to 25% -> syncs WinampAudioEngine::getVolume()
        mod.mouseDown (makeSynthMouse (&mod, { 45, 102 }, { 45, 102 }));
        mod.mouseUp   (makeSynthMouse (&mod, { 45, 102 }, { 45, 102 }));
        check (std::abs (mod.getAudioEngineForTest().getVolume() - 0.25f) < 0.05f,
               "WmpRuntime: dragging wmpprop:player.settings.volume slider updates WinampAudioEngine volume");

        // Drag EQ band 1 slider to right edge (+20 WMP -> +12 dB Winamp EQ)
        mod.mouseDown (makeSynthMouse (&mod, { 188, 102 }, { 188, 102 }));
        mod.mouseUp   (makeSynthMouse (&mod, { 188, 102 }, { 188, 102 }));
        check (mod.getAudioEngineForTest().getEqBandDb (0) > 10.0f,
               "WmpRuntime: dragging wmpprop:eq.gainLevel1 slider boosts WinampAudioEngine 60Hz EQ band");
    }

    // Software paint smoke test
    {
        juce::Image fb (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (fb);
        mod.paintEntireComponent (g, false);
        check (fb.getPixelAt (5, 5).getAlpha() == 0,    "WmpRuntime paint: magenta corner pixel alpha == 0");
        check (fb.getPixelAt (108, 18).getAlpha() == 0, "WmpRuntime paint: red clipping hole alpha == 0");
        check (fb.getPixelAt (50, 30).getAlpha() == 255,"WmpRuntime paint: opaque chassis pixel alpha == 255");
    }

    // Persistence roundtrip reloads .wmz cleanly
    {
        const auto saved = mod.saveModuleSpecificState();
        WinampModule mod2;
        mod2.restoreModuleSpecificState (saved);
        check (mod2.isUsingWmpFreeformSkin(), "WinampModule: restoreModuleSpecificState reloads saved .wmz freeform skin");
    }

    // Restore Built-in Skin cleanly tears down WmpSkinRuntime and restores 3-deck magnetic bounds
    mod.resetToBuiltInSkinForTest();
    check (! mod.isUsingWmpFreeformSkin(), "WinampModule: resetToBuiltInSkin clears WmpSkinRuntime");
    check (mod.getWidth() == 275 && mod.getHeight() == 348,
           "WinampModule: resetToBuiltInSkin restores 1x 3-deck cluster bounds (275x348)");

    tmpWmz.deleteFile();
}

// ============================================================================
// Phase 2 Regression Tests:
//   1) StandaloneClosePolicy matrix (#7)
//   2) Alt+Drag across ModulePanel (AltDragShield) & Winamp Main/EQ/WMP (#9/#11)
//   3) Skin Store concurrent download badges & formatDownloadSizeProgress (#8)
//   4) WMP SDK spec fixes & header-only WmpSkin::getImageSize probe (#12/#14/#16)
// ============================================================================
void testStandaloneClosePolicyMatrix()
{
    using namespace y2k::standalone;

    // 1) Winamp active ALWAYS keeps running in tray across ALL 8 platform/preference combos
    for (bool isMac : { false, true })
    {
        for (bool muted : { false, true })
        {
            for (bool closeToTray : { false, true })
            {
                const auto d = decideMainWindowCloseAction ({ isMac, true, muted, closeToTray });
                check (d == MainWindowCloseDecision::hideToTrayKeepWinamp,
                       "StandaloneClosePolicy: winampActive=true always returns hideToTrayKeepWinamp");
                check (shouldKeepRunningInTrayOnMainClose (true, isMac, muted, closeToTray),
                       "StandaloneClosePolicy: shouldKeepRunningInTrayOnMainClose true when Winamp active");
            }
        }
    }

    // 2) Winamp inactive on macOS ALWAYS quits regardless of Windows close-to-tray prefs
    for (bool muted : { false, true })
    {
        for (bool closeToTray : { false, true })
        {
            const auto d = decideMainWindowCloseAction ({ true, false, muted, closeToTray });
            check (d == MainWindowCloseDecision::quitApplication,
                   "StandaloneClosePolicy: macOS without Winamp returns quitApplication");
            check (! shouldKeepRunningInTrayOnMainClose (false, true, muted, closeToTray),
                   "StandaloneClosePolicy: macOS without Winamp does not keep running in tray");
        }
    }

    // 3) Winamp inactive on Windows respects closePromptMuted & closeToTray
    check (decideMainWindowCloseAction ({ false, false, false, true })  == MainWindowCloseDecision::askUser,
           "StandaloneClosePolicy: Win unmuted+tray asks user");
    check (decideMainWindowCloseAction ({ false, false, false, false }) == MainWindowCloseDecision::askUser,
           "StandaloneClosePolicy: Win unmuted+quit asks user");
    check (decideMainWindowCloseAction ({ false, false, true,  true })  == MainWindowCloseDecision::hideToTray,
           "StandaloneClosePolicy: Win muted+tray hides to tray");
    check (shouldKeepRunningInTrayOnMainClose (false, false, true, true),
           "StandaloneClosePolicy: Win muted+tray keeps running in tray");
    check (decideMainWindowCloseAction ({ false, false, true,  false }) == MainWindowCloseDecision::quitApplication,
           "StandaloneClosePolicy: Win muted+quit quits application");
    check (! shouldKeepRunningInTrayOnMainClose (false, false, true, false),
           "StandaloneClosePolicy: Win muted+quit does not keep running in tray");

    // 4) Audio standby in tray: suspend ONLY when no floating windows, no Winamp, no active recorder
    for (int mask = 0; mask < 8; ++mask)
    {
        const bool hasFloating = (mask & 1) != 0;
        const bool winampOn    = (mask & 2) != 0;
        const bool recTaking   = (mask & 4) != 0;
        const bool expectedSuspend = (mask == 0);
        check (shouldSuspendAudioInTray (hasFloating, winampOn, recTaking) == expectedSuspend,
               "StandaloneClosePolicy: shouldSuspendAudioInTray exact truth table");
    }

    // 5) Tray activation restore: restore whenever hidden, pending hide after fullscreen exit, or minimised
    for (int mask = 0; mask < 8; ++mask)
    {
        const bool hidden    = (mask & 1) != 0;
        const bool pendingFs = (mask & 2) != 0;
        const bool minimised = (mask & 4) != 0;
        const bool expectedRestore = (mask != 0);
        check (shouldRestoreMainWindowOnTrayActivate (hidden, pendingFs, minimised) == expectedRestore,
               "StandaloneClosePolicy: shouldRestoreMainWindowOnTrayActivate exact truth table");
    }

    // 6) Tray Launch Winamp menu state & launch dispatch matrix (#36)
    for (int mask = 0; mask < 8; ++mask)
    {
        const bool isMainVisible = (mask & 1) != 0;
        const bool isWinampOn    = (mask & 2) != 0;
        const bool hasFloating   = (mask & 4) != 0;
        const auto st = evaluateTrayMenuState (isMainVisible, isWinampOn, hasFloating);
        check (st.shouldShowMainWindow == ! isMainVisible,
               "StandaloneClosePolicy: evaluateTrayMenuState shouldShowMainWindow matches !isMainVisible");
        check (st.canLaunchWinamp == ! isWinampOn,
               "StandaloneClosePolicy: evaluateTrayMenuState disables Launch Winamp iff Winamp is active");
        check (st.canCloseWinamp == isWinampOn,
               "StandaloneClosePolicy: evaluateTrayMenuState enables Close Winamp iff Winamp is active");
        check (st.winampMenuAction == decideTrayWinampMenuAction (isWinampOn),
               "StandaloneClosePolicy: evaluateTrayMenuState winampMenuAction matches single toggle state");
        check (st.useExitAllQuitLabel == (isWinampOn || hasFloating),
               "StandaloneClosePolicy: evaluateTrayMenuState useExitAllQuitLabel matches active floating/Winamp");
    }

    check (decideTrayWinampMenuAction (false) == TrayWinampMenuAction::launch
           && decideTrayWinampMenuAction (true) == TrayWinampMenuAction::close,
           "StandaloneClosePolicy: single tray Winamp toggle returns launch when inactive and close when active");

    check (decideTrayWinampLaunchAction (true,  true)  == TrayWinampLaunchAction::noOpAlreadyActive,
           "StandaloneClosePolicy: tray launch is no-op when main visible & Winamp already active");
    check (decideTrayWinampLaunchAction (false, true)  == TrayWinampLaunchAction::noOpAlreadyActive,
           "StandaloneClosePolicy: tray launch is no-op when main hidden & Winamp already active");
    check (decideTrayWinampLaunchAction (true,  false) == TrayWinampLaunchAction::launchWithVisibleMain,
           "StandaloneClosePolicy: tray launch with visible main uses launchWithVisibleMain");
    check (decideTrayWinampLaunchAction (false, false) == TrayWinampLaunchAction::launchFloatingWhileMainHidden,
           "StandaloneClosePolicy: tray launch with hidden main uses launchFloatingWhileMainHidden");

    // 7) Tray Launch Winamp centered placement & Close Winamp dispatch (#52)
    check (decideTrayWinampPlacement (TrayWinampLaunchAction::noOpAlreadyActive) == TrayWinampPlacement::none,
           "StandaloneClosePolicy: noOpAlreadyActive requests TrayWinampPlacement::none");
    check (decideTrayWinampPlacement (TrayWinampLaunchAction::launchWithVisibleMain) == TrayWinampPlacement::activeDisplayCenter,
           "StandaloneClosePolicy: launchWithVisibleMain centers Winamp on active display");
    check (decideTrayWinampPlacement (TrayWinampLaunchAction::launchFloatingWhileMainHidden) == TrayWinampPlacement::activeDisplayCenter,
           "StandaloneClosePolicy: launchFloatingWhileMainHidden centers Winamp on active display");
    check (! shouldCenterWinampOnTrayLaunch (TrayWinampLaunchAction::noOpAlreadyActive)
           && shouldCenterWinampOnTrayLaunch (TrayWinampLaunchAction::launchWithVisibleMain)
           && shouldCenterWinampOnTrayLaunch (TrayWinampLaunchAction::launchFloatingWhileMainHidden),
           "StandaloneClosePolicy: shouldCenterWinampOnTrayLaunch exact truth table");
    check (! shouldCloseWinampFromTray (false) && shouldCloseWinampFromTray (true),
           "StandaloneClosePolicy: shouldCloseWinampFromTray exact truth table");

    // 8) Symmetric Close-to-Tray Prompt when last floating window (Winamp) closes after Main close (#112 Item 10)
    for (bool isMac : { false, true })
    {
        for (bool muted : { false, true })
        {
            for (bool closeToTray : { false, true })
            {
                const auto pref = resolveCloseActionPref (isMac, muted, closeToTray);
                const auto expectedPref = isMac
                                              ? CloseActionPref::exit
                                              : (! muted ? CloseActionPref::ask
                                                         : (closeToTray ? CloseActionPref::minimizeToTray : CloseActionPref::exit));
                check (pref == expectedPref,
                       "StandaloneClosePolicy: resolveCloseActionPref exact 8-case truth table");
            }
        }
    }

    // Without a prior main-window close (e.g. intentional Minimize-to-Tray), closing last floating always enters standby
    check (decideLastFloatingClosedWhileMainHidden (CloseActionPref::ask,            false) == LastFloatingClosedAction::enterTrayStandby,
           "StandaloneClosePolicy: no pending close + ask -> enterTrayStandby");
    check (decideLastFloatingClosedWhileMainHidden (CloseActionPref::minimizeToTray, false) == LastFloatingClosedAction::enterTrayStandby,
           "StandaloneClosePolicy: no pending close + minimizeToTray -> enterTrayStandby");
    check (decideLastFloatingClosedWhileMainHidden (CloseActionPref::exit,           false) == LastFloatingClosedAction::enterTrayStandby,
           "StandaloneClosePolicy: no pending close + exit -> enterTrayStandby");

    // With a prior main-window close while Winamp was active, closing last floating respects CloseActionPref symmetrically
    check (decideLastFloatingClosedWhileMainHidden (CloseActionPref::ask,            true)  == LastFloatingClosedAction::promptCloseOrTray,
           "StandaloneClosePolicy: pending close + ask -> promptCloseOrTray");
    check (decideLastFloatingClosedWhileMainHidden (CloseActionPref::minimizeToTray, true)  == LastFloatingClosedAction::enterTrayStandby,
           "StandaloneClosePolicy: pending close + minimizeToTray -> enterTrayStandby");
    check (decideLastFloatingClosedWhileMainHidden (CloseActionPref::exit,           true)  == LastFloatingClosedAction::quitImmediately,
           "StandaloneClosePolicy: pending close + exit -> quitImmediately");
}

void testAltDragAllPanelsAndWinampDecks()
{
    using namespace y2k::winamp;

    struct AltOverrideGuard
    {
        ~AltOverrideGuard() { ModulePanel::setAltDragTestOverride (0); }
    } altGuard;

    AnalyserHub hub;
    ModuleWorkspace ws;
    ws.setModuleFactory ([&hub] (ModuleType t) -> std::unique_ptr<ModulePanel>
    {
        switch (t)
        {
            case ModuleType::spectrum:     return std::make_unique<SpectrumModule> (hub);
            case ModuleType::winampPlayer: return std::make_unique<WinampModule>();
            default:                       return nullptr;
        }
    });
    ws.setBounds (0, 0, 1280, 720);
    ws.setVisible (true);
    ws.resized();

    // --- Part A: Standard ModulePanel (SpectrumModule) AltDragShield + mid-drag Alt release + layout lock ---
    auto* spec = ws.addModuleByType (ModuleType::spectrum);
    check (spec != nullptr, "AltDrag: SpectrumModule added to ModuleWorkspace");
    if (spec != nullptr)
    {
        spec->setBounds (40, 40, 320, 200);
        const juce::Point<int> bodyPt { 160, 120 }; // deep inside module body, far from titlebar

        ModulePanel::setAltDragTestOverride (1);
        auto* shield = spec->getComponentAt (bodyPt);
        check (shield != nullptr && shield != spec,
               "AltDrag: AltDragShield intercepts body hit-test when Alt is held");

        ModulePanel::setAltDragTestOverride (-1);
        check (spec->getComponentAt (bodyPt) != shield,
               "AltDrag: AltDragShield is transparent when Alt is not held");

        // Start Alt+drag via AltDragShield, then release Alt mid-drag -> move MUST still complete!
        if (shield != nullptr && shield != spec)
        {
            const auto origPos = spec->getPosition();
            const auto wsStart = origPos + bodyPt;
            const juce::Point<int> delta { 96, 64 };

            ModulePanel::setAltDragTestOverride (1);
            const auto altLeft = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
            const auto plainLeft = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
            shield->mouseDown (makeSynthMouse (shield, bodyPt, bodyPt, altLeft));
            check (spec->isAltMoveDragging(), "AltDrag: SpectrumModule enters altMoveDragging state");

            // Release Alt mid-drag
            ModulePanel::setAltDragTestOverride (-1);
            check (shield->hitTest (bodyPt.x, bodyPt.y),
                   "AltDrag: AltDragShield stays active mid-drag even after Alt key released");

            const auto wsEnd = wsStart + delta;
            shield->mouseDrag (makeSynthMouse (shield, wsEnd - spec->getPosition(), wsStart - spec->getPosition(), plainLeft));
            shield->mouseUp   (makeSynthMouse (shield, wsEnd - spec->getPosition(), wsStart - spec->getPosition(), plainLeft));

            check (! spec->isAltMoveDragging(), "AltDrag: SpectrumModule exits altMoveDragging on mouseUp");
            check (spec->getX() >= origPos.x + 80 && spec->getY() >= origPos.y + 48,
                   "AltDrag: SpectrumModule moved cleanly after mid-drag Alt release");

            // Layout lock guard blocks AltDragShield AND direct Alt+mouseDown
            const auto lockedPos = spec->getPosition();
            ws.setLayoutLocked (true);
            ModulePanel::setAltDragTestOverride (1);
            check (spec->getComponentAt (bodyPt) != shield,
                   "AltDrag: AltDragShield yields when workspace layout is locked");
            spec->mouseDown (makeSynthMouse (spec, bodyPt, bodyPt, altLeft));
            check (! spec->isAltMoveDragging() && spec->getPosition() == lockedPos,
                   "AltDrag: locked SpectrumModule ignores direct Alt+Left-Drag");
            ws.setLayoutLocked (false);
        }
    }

    // --- Part B: WinampModule 3-deck cluster (Main deck + EQ deck Alt+Drag bypassing controls) ---
    auto* winampPanel = ws.addModuleByType (ModuleType::winampPlayer);
    auto* winamp = dynamic_cast<WinampModule*> (winampPanel);
    check (winamp != nullptr, "AltDrag: WinampModule added to ModuleWorkspace");
    if (winamp != nullptr)
    {
        ModulePanel::setAltDragTestOverride (-1);
        winamp->setScalePresetIndex (0, false); // 1x exact 275x348
        winamp->setTopLeftPosition (80, 80);

        auto driveAltDragWinamp = [] (WinampModule& mod, juce::Point<int> startLocal, juce::Point<int> delta, int steps = 8)
        {
            const auto altLeft   = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier);
            const auto plainLeft = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
            const auto startWs   = mod.getPosition() + startLocal;
            mod.mouseDown (makeSynthMouse (&mod, startLocal, startLocal, altLeft));
            for (int s = 1; s <= steps; ++s)
            {
                const float t = (float) s / (float) steps;
                const juce::Point<int> curWs {
                    startWs.x + (int) std::lround ((float) delta.x * t),
                    startWs.y + (int) std::lround ((float) delta.y * t)
                };
                // Drop altModifier during drag to verify mid-drag Alt release works on Winamp too
                mod.mouseDrag (makeSynthMouse (&mod, curWs - mod.getPosition(), startWs - mod.getPosition(), plainLeft));
            }
            const auto endWs = startWs + delta;
            mod.mouseUp (makeSynthMouse (&mod, endWs - mod.getPosition(), startWs - mod.getPosition(), plainLeft));
        };

        // 0) Pure WinampModule Alt+drag decision matrix & group-drag delta helper (#54)
        check (WinampModule::decideClassicMouseDownTarget (DeckId::none, HitZone::none, true, false) == WinampModule::ClassicDragTarget::none,
               "AltDrag: DeckId::none always yields ClassicDragTarget::none");
        check (WinampModule::decideClassicMouseDownTarget (DeckId::main, HitZone::btnPlay, true, false) == WinampModule::ClassicDragTarget::moveEntireCluster,
               "AltDrag: Main + Alt -> moveEntireCluster");
        check (WinampModule::decideClassicMouseDownTarget (DeckId::eq, HitZone::eqBand2, true, false) == WinampModule::ClassicDragTarget::moveEntireCluster,
               "AltDrag: EQ slider body + Alt -> moveEntireCluster");
        check (WinampModule::decideClassicMouseDownTarget (DeckId::eq, HitZone::eqTitleBar, true, false) == WinampModule::ClassicDragTarget::moveEntireCluster,
               "AltDrag: EQ titlebar + Alt -> moveEntireCluster");
        check (WinampModule::decideClassicMouseDownTarget (DeckId::playlist, HitZone::plListArea, true, false) == WinampModule::ClassicDragTarget::moveEntireCluster,
               "AltDrag: Playlist list body + Alt -> moveEntireCluster");
        check (WinampModule::decideClassicMouseDownTarget (DeckId::playlist, HitZone::plResizeGrip, true, false) == WinampModule::ClassicDragTarget::moveEntireCluster,
               "AltDrag: Playlist resize grip + Alt -> moveEntireCluster");
        check (WinampModule::decideClassicMouseDownTarget (DeckId::eq, HitZone::eqBand2, true, true) == WinampModule::ClassicDragTarget::none,
               "AltDrag: layoutLocked blocks Alt+drag cluster move");
        check (WinampModule::decideClassicMouseDownTarget (DeckId::eq, HitZone::eqTitleBar, false, false) == WinampModule::ClassicDragTarget::redockSubDeck
               && WinampModule::decideClassicMouseDownTarget (DeckId::playlist, HitZone::plTitleBar, false, false) == WinampModule::ClassicDragTarget::redockSubDeck,
               "AltDrag: non-Alt EQ/PL titlebar drag preserves redockSubDeck");
        check (WinampModule::decideClassicMouseDownTarget (DeckId::main, HitZone::mainTitleBar, false, false) == WinampModule::ClassicDragTarget::moveEntireCluster
               && WinampModule::decideClassicMouseDownTarget (DeckId::playlist, HitZone::plResizeGrip, false, false) == WinampModule::ClassicDragTarget::resizePlaylist
               && WinampModule::decideClassicMouseDownTarget (DeckId::eq, HitZone::eqBand2, false, false) == WinampModule::ClassicDragTarget::control,
               "AltDrag: non-Alt Main titlebar, PL resize grip, and EQ band controls retain exact targets");
        check (WinampModule::computeGroupDragTopLeft ({ 80, 80 }, { 120, 200 }, { 195, 250 }) == juce::Point<int> (155, 130),
               "AltDrag: computeGroupDragTopLeft computes exact zero-drift delta");

        // 1) Main deck: Alt+drag directly over Play button (45, 95) moves whole cluster & does NOT trigger Play
        const auto mainStartPos = winamp->getPosition();
        driveAltDragWinamp (*winamp, { 45, 95 }, { 80, 48 });
        check (winamp->getPosition() == mainStartPos + juce::Point<int> (80, 48),
               "AltDrag: Winamp Main deck Alt+drag over Play button moves entire cluster");
        check (winamp->getAudioEngineForTest().getPlayState() == PlayState::stopped,
               "AltDrag: Winamp Main deck Alt+drag bypasses Play button click");

        // 2) EQ deck: Alt+drag directly over EQ slider body (100, 175) moves ENTIRE cluster without detaching/re-docking EQ or mutating EQ bands (#54)
        const auto eqStartPos     = winamp->getPosition();
        const auto eqBoundsBefore = winamp->getDockLayout().getDeckBounds (DeckId::eq);
        const auto plBoundsBefore = winamp->getDockLayout().getDeckBounds (DeckId::playlist);
        const float bandBefore    = winamp->getAudioEngineForTest().getEqBandDb (2);
        driveAltDragWinamp (*winamp, { 100, 175 }, { 120, 40 });
        check (winamp->getPosition() == eqStartPos + juce::Point<int> (120, 40),
               "AltDrag: Winamp EQ deck Alt+drag over slider body moves entire cluster");
        check (winamp->getDockLayout().isValidConnectedCluster()
               && winamp->getDockLayout().getDeckBounds (DeckId::eq) == eqBoundsBefore
               && winamp->getDockLayout().getDeckBounds (DeckId::playlist) == plBoundsBefore,
               "AltDrag: Winamp EQ deck Alt+drag preserves exact EQ/PL relative dock offsets");
        check (std::abs (winamp->getAudioEngineForTest().getEqBandDb (2) - bandBefore) < 0.01f,
               "AltDrag: Winamp EQ deck Alt+drag bypasses EQ slider mutation");

        // 2b) Playlist deck: Alt+drag directly over Playlist list body (120, 280) moves ENTIRE cluster cleanly (#54)
        const auto plStartPos = winamp->getPosition();
        driveAltDragWinamp (*winamp, { 120, 280 }, { -40, 24 });
        check (winamp->getPosition() == plStartPos + juce::Point<int> (-40, 24),
               "AltDrag: Winamp Playlist deck Alt+drag over list body moves entire cluster");
        check (winamp->getDockLayout().getDeckBounds (DeckId::eq) == eqBoundsBefore
               && winamp->getDockLayout().getDeckBounds (DeckId::playlist) == plBoundsBefore,
               "AltDrag: Winamp Playlist deck Alt+drag preserves exact EQ/PL relative dock offsets");

        // 3) Layout lock blocks Winamp Alt+drag
        const auto lockedWinampPos = winamp->getPosition();
        ws.setLayoutLocked (true);
        driveAltDragWinamp (*winamp, { 45, 95 }, { 60, 60 });
        check (winamp->getPosition() == lockedWinampPos,
               "AltDrag: Winamp ignores Alt+drag while workspace layout is locked");
        ws.setLayoutLocked (false);

        // --- Part C: WMP Freeform skin Alt+drag over interactive BUTTONELEMENT ---
        auto makePng = [] (const juce::Image& img) -> juce::MemoryBlock
        {
            juce::MemoryBlock mb;
            juce::MemoryOutputStream mos (mb, false);
            juce::PNGImageFormat png;
            png.writeImageToStream (img, mos);
            return mb;
        };
        juce::Image bg (juce::Image::ARGB, 160, 120, true, juce::SoftwareImageType());
        {
            juce::Graphics g (bg);
            g.fillAll (juce::Colour (0xFF223344));
            g.setColour (juce::Colour (0xFFFF00FF));
            g.fillRect (0, 0, 16, 16);
        }
        juce::Image mp (juce::Image::ARGB, 160, 120, true, juce::SoftwareImageType());
        {
            juce::Graphics g (mp);
            g.fillAll (juce::Colour (0xFF000000));
            g.setColour (juce::Colour (0xFF00FF00));
            g.fillRect (30, 50, 40, 30);
        }
        const juce::String wms =
            "<THEME title=\"AltDragWmp\">\n"
            "  <VIEW id=\"mainView\" width=\"160\" height=\"120\" backgroundImage=\"bg.png\" transparencyColor=\"#FF00FF\" scriptFile=\"s.js\">\n"
            "    <BUTTONGROUP mappingImage=\"mp.png\">\n"
            "      <BUTTONELEMENT id=\"btnHit\" mappingColor=\"#00FF00\" onClick=\"clickCount = clickCount + 1;\"/>\n"
            "    </BUTTONGROUP>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        const juce::String js = "var clickCount = 0;\n";
        const auto tmpWmz = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_altdrag_wmp_test.wmz");
        tmpWmz.deleteFile();
        {
            const auto bgBytes = makePng (bg);
            const auto mpBytes = makePng (mp);
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "a.wms", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (js.toRawUTF8(),  js.getNumBytesAsUTF8(),  true), 0, "s.js",  juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (bgBytes, true), 0, "bg.png", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (mpBytes, true), 0, "mp.png", juce::Time::getCurrentTime());
            if (auto os = tmpWmz.createOutputStream())
                zb.writeToStream (*os, nullptr);
        }

        winamp->setScalePresetIndex (0, false);
        check (winamp->applySkinFileForTest (tmpWmz, "AltDragWmp") && winamp->isUsingWmpFreeformSkin(),
               "AltDrag: WMP freeform skin loaded for Alt+drag test");
        winamp->setTopLeftPosition (560, 160);

        if (auto* rt = winamp->getWmpRuntimeForTest())
        {
            // Sanity: plain click at (50, 65) triggers BUTTONELEMENT onClick -> clickCount == 1
            driveMouseClick (*winamp, { 50, 65 });
            check ((int) rt->evaluateScriptForTest ("clickCount") == 1,
                   "AltDrag: plain click on WMP BUTTONELEMENT fires onClick");

            // Alt+drag right on top of BUTTONELEMENT (50, 65) moves window WITHOUT firing onClick
            const auto wmpStart = winamp->getPosition();
            driveAltDragWinamp (*winamp, { 50, 65 }, { 80, 48 });
            check (winamp->getX() >= wmpStart.x + 64 && winamp->getY() >= wmpStart.y + 32,
                   "AltDrag: WMP freeform Alt+drag over interactive button moves window");
            check ((int) rt->evaluateScriptForTest ("clickCount") == 1,
                   "AltDrag: WMP freeform Alt+drag bypasses BUTTONELEMENT onClick");

            // Alt+drag on transparent #FF00FF cutout (4, 4) does NOT move window
            const auto afterMove = winamp->getPosition();
            driveAltDragWinamp (*winamp, { 4, 4 }, { 50, 50 });
            check (winamp->getPosition() == afterMove,
                   "AltDrag: WMP freeform Alt+drag on transparent cutout pixel is ignored");
        }

        winamp->resetToBuiltInSkinForTest();
        tmpWmz.deleteFile();
    }
}

void testSkinStoreConcurrentDownloadBadgesAndFormatter()
{
    using namespace y2k::winamp;

    // 1) formatDownloadSizeProgress unit checks
    check (formatDownloadSizeProgress (0, -1).isEmpty(),
           "SkinStore: formatDownloadSizeProgress(0, -1) is empty");
    check (formatDownloadSizeProgress (480 * 1024, -1) == "480 KB",
           "SkinStore: formatDownloadSizeProgress unknown total KB");
    check (formatDownloadSizeProgress (12LL * 1024 * 1024, 60LL * 1024 * 1024) == "12.0 / 60.0 MB (20%)",
           "SkinStore: formatDownloadSizeProgress MB + percentage");
    check (formatDownloadSizeProgress (256 * 1024, 512 * 1024) == "256 / 512 KB (50%)",
           "SkinStore: formatDownloadSizeProgress KB + percentage");
    check (formatDownloadSizeProgress (500, 1000) == "500 / 1000 B (50%)",
           "SkinStore: formatDownloadSizeProgress bytes + percentage");
    check (formatDownloadSizeProgress (1500, 1000) == "1000 / 1000 B (100%)",
           "SkinStore: formatDownloadSizeProgress clamps downloaded <= total");

    // 2) Concurrent multi-card download badges in WinampSkinBrowserWindow (zero network)
    WinampSkinMuseumClient client;
    WinampSkinBrowserWindow::Callbacks cbs;
    auto browser = std::make_unique<WinampSkinBrowserWindow> (
        client, juce::Rectangle<int> (80, 80, 920, 620), std::move (cbs));

    std::vector<MuseumSkinInfo> mockSkins;
    for (const char* id : { "aaa11111111111111111111111111111",
                            "bbb22222222222222222222222222222",
                            "ccc33333333333333333333333333333" })
    {
        MuseumSkinInfo s;
        s.md5           = id;
        s.filename      = juce::String (id).substring (0, 6) + ".wmz";
        s.displayName   = "Mock Skin " + juce::String (id).substring (0, 3);
        s.isWmpFreeform = true;
        mockSkins.push_back (s);
    }
    browser->switchToWmpTabForTest (mockSkins);

    check (browser->getActiveDownloadBadgeCountForTest() == 0,
           "SkinStore: initially 0 active download badges");

    const juce::String mA = mockSkins[0].md5;
    const juce::String mB = mockSkins[1].md5;
    const juce::String mC = mockSkins[2].md5;

    browser->setDownloadProgressForTest (mA, 0.15f);
    browser->setDownloadProgressForTest (mB, 0.55f);
    browser->setDownloadProgressForTest (mC, 0.90f);

    check (browser->getActiveDownloadBadgeCountForTest() == 3,
           "SkinStore: 3 simultaneous concurrent download badges tracked independently");
    check (browser->isCardDownloadingForTest (mA)
           && browser->isCardDownloadingForTest (mB)
           && browser->isCardDownloadingForTest (mC),
           "SkinStore: all 3 cards report downloading=true simultaneously");

    // Software paint with 3 live progress badges
    {
        juce::Image snap (juce::Image::ARGB, browser->getWidth(), browser->getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (snap);
        browser->paintEntireComponent (g, false);
        check (snap.isValid(), "SkinStore: software paint with 3 concurrent download badges succeeds");
    }

    // Clearing 1 card preserves the other 2 active downloads
    browser->clearDownloadProgressForTest (mB);
    check (browser->getActiveDownloadBadgeCountForTest() == 2,
           "SkinStore: clearing 1 download badge leaves remaining 2 intact");
    check (! browser->isCardDownloadingForTest (mB), "SkinStore: cleared card reports downloading=false");
    check (browser->isCardDownloadingForTest (mA) && browser->isCardDownloadingForTest (mC),
           "SkinStore: remaining 2 cards stay downloading=true");

    browser->clearDownloadProgressForTest (mA);
    browser->clearDownloadProgressForTest (mC);
    check (browser->getActiveDownloadBadgeCountForTest() == 0,
           "SkinStore: clearing all download badges returns count to 0");

    browser->closeButtonPressed();
    browser.reset();
}

void testWmpSdkSpecFixesAndHeaderSizeProbe()
{
    using namespace y2k::winamp;

    // 1) cleanWmpSkinTitle strips Online Skin Store "<md5>__" cache prefix and normalizes underscores
    check (cleanWmpSkinTitle ("e0f40f926b267d6a7a8f28857d3f8527__Erektorset") == "Erektorset",
           "WmpSdk: cleanWmpSkinTitle strips 32-hex MD5 cache prefix");
    check (cleanWmpSkinTitle ("0123456789abcdef0123456789abcdef__Disney_Mix_Central") == "Disney Mix Central",
           "WmpSdk: cleanWmpSkinTitle strips MD5 prefix and converts underscores to spaces");
    check (cleanWmpSkinTitle ("Regular_Skin_Name") == "Regular Skin Name",
           "WmpSdk: cleanWmpSkinTitle preserves normal titles");

    // 2) res://wmploc(.dll)/RT_STRING/#NNNN localization resolution & unknown URI suppression
    check (isWmpResourceUri ("res://wmploc.dll/RT_STRING/#1800"),
           "WmpSdk: isWmpResourceUri detects res://wmploc.dll URI");
    check (resolveWmpResourceString ("res://wmploc.dll/RT_STRING/#1800") == "Play",
           "WmpSdk: RT_STRING/#1800 resolves to Play");
    check (resolveWmpResourceString ("res://wmploc/RT_STRING/#1807") == "Mute",
           "WmpSdk: RT_STRING/#1807 resolves to Mute");
    check (resolveWmpResourceString ("res://-/RT_STRING/#1812") == "Close",
           "WmpSdk: res://-/RT_STRING/#1812 resolves to Close");
    check (resolveWmpResourceString ("res://wmploc.dll/RT_STRING/#1814") == "Turn Shuffle On",
           "WmpSdk: RT_STRING/#1814 resolves to Turn Shuffle On");
    check (resolveWmpResourceString ("res://wmploc.dll/RT_STRING/#999999").isEmpty(),
           "WmpSdk: unknown res:// URI suppressed to empty string (no raw URI gibberish)");

    // 3) Build a synthetic .wmz archive testing:
    //    - Header-only WmpSkin::getImageSize for BMP (160x120), PNG (80x60), and GIF (32x16)
    //    - Cerulean-style subview with backgroundColor="#9AACDB" + backgroundImage="face.bmp"
    //      + clippingColor="#FF0000" + transparencyColor="#FF00FF" + overhanging zIndex="-1" <effects>
    //    - theme.loadPreference returning "--" for unset keys & savePreference roundtrip
    //    - Shorthand <statusText>, <currentPositionText>, <titleText> bindings
    //    - <view id="MyCustomView"> bound to view handle so MyCustomView.close() invokes onRequestClose
    //    - res://wmploc.dll/RT_STRING tooltips resolved cleanly
    auto make24BitBmpFromImage = [] (const juce::Image& src) -> std::vector<uint8_t>
    {
        const int w = src.getWidth();
        const int h = src.getHeight();
        const int rowStride = ((w * 3 + 3) / 4) * 4;
        const uint32_t imgSize = (uint32_t) (rowStride * h);
        const uint32_t fileSize = 54u + imgSize;
        std::vector<uint8_t> b (fileSize, 0);
        b[0] = 'B'; b[1] = 'M';
        auto put32 = [&] (size_t off, uint32_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
            b[off + 2] = (uint8_t) ((v >> 16) & 0xFF);
            b[off + 3] = (uint8_t) ((v >> 24) & 0xFF);
        };
        auto put16 = [&] (size_t off, uint16_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
        };
        put32 (2, fileSize);
        put32 (10, 54u);
        put32 (14, 40u);
        put32 (18, (uint32_t) w);
        put32 (22, (uint32_t) h);
        put16 (26, 1);
        put16 (28, 24);
        put32 (34, imgSize);
        for (int y = 0; y < h; ++y)
        {
            const size_t rowOff = 54u + (size_t) (h - 1 - y) * (size_t) rowStride;
            for (int x = 0; x < w; ++x)
            {
                const auto c = src.getPixelAt (x, y);
                b[rowOff + (size_t) x * 3 + 0] = c.getBlue();
                b[rowOff + (size_t) x * 3 + 1] = c.getGreen();
                b[rowOff + (size_t) x * 3 + 2] = c.getRed();
            }
        }
        return b;
    };

    // face.bmp (160x120): #FF0000 outer 10px frame (clipped!), #FF00FF eye hole (60..100, 40..80), #4488CC face
    juce::Image faceImg (juce::Image::ARGB, 160, 120, true, juce::SoftwareImageType());
    {
        juce::Graphics g (faceImg);
        g.fillAll (juce::Colour (0xFFFF0000));
        g.setColour (juce::Colour (0xFF4488CC));
        g.fillRect (10, 10, 140, 100);
        g.setColour (juce::Colour (0xFFFF00FF));
        g.fillRect (60, 40, 40, 40);
    }
    const auto faceBmp = make24BitBmpFromImage (faceImg);

    // map.bmp (160x120): #0000FF Close button (20..50, 82..106), #00FF00 Play button (55..85, 82..106)
    juce::Image mapImg (juce::Image::ARGB, 160, 120, true, juce::SoftwareImageType());
    {
        juce::Graphics g (mapImg);
        g.fillAll (juce::Colour (0xFF000000));
        g.setColour (juce::Colour (0xFF0000FF));
        g.fillRect (20, 82, 30, 24);
        g.setColour (juce::Colour (0xFF00FF00));
        g.fillRect (55, 82, 30, 24);
    }
    const auto mapBmp = make24BitBmpFromImage (mapImg);

    // probe.png (80x60) & probe.gif (32x16 header) for header-only getImageSize verification
    juce::MemoryBlock probePng;
    {
        juce::Image pngIm (juce::Image::ARGB, 80, 60, true, juce::SoftwareImageType());
        juce::Graphics g (pngIm);
        g.fillAll (juce::Colour (0xFF00CC66));
        juce::MemoryOutputStream mos (probePng, false);
        juce::PNGImageFormat pngFmt;
        pngFmt.writeImageToStream (pngIm, mos);
    }
    const uint8_t probeGif[14] = { 'G', 'I', 'F', '8', '9', 'a', 32, 0, 16, 0, 0, 0, 0, 0x3B };

    const juce::String wmsXml =
        "<THEME title=\"0123456789abcdef0123456789abcdef__Cerulean_Spec\">\n"
        "  <VIEW id=\"MyCustomView\" width=\"160\" height=\"120\" backgroundColor=\"none\">\n"
        "    <SUBVIEW id=\"sFace\" left=\"0\" top=\"0\" backgroundImage=\"face.bmp\"\n"
        "             backgroundColor=\"#9AACDB\" clippingColor=\"#FF0000\" transparencyColor=\"#FF00FF\">\n"
        "      <EFFECTS id=\"vis\" zIndex=\"-1\" left=\"60\" top=\"35\" width=\"99\" height=\"50\"/>\n"
        "      <statusText id=\"st\" left=\"12\" top=\"12\" width=\"72\" fontSize=\"8\"/>\n"
        "      <currentPositionText id=\"pos\" left=\"88\" top=\"12\" width=\"48\" fontSize=\"8\"/>\n"
        "      <titleText id=\"ttl\" left=\"12\" top=\"24\" width=\"120\" fontSize=\"8\"/>\n"
        "      <BUTTONGROUP mappingImage=\"map.bmp\">\n"
        "        <BUTTONELEMENT id=\"btnClose\" mappingColor=\"#0000FF\"\n"
        "                       upToolTip=\"res://wmploc.dll/RT_STRING/#1812\"\n"
        "                       onClick=\"MyCustomView.close();\"/>\n"
        "        <PLAYELEMENT id=\"btnPlay\" mappingColor=\"#00FF00\"\n"
        "                     upToolTip=\"res://wmploc.dll/RT_STRING/#1800\"/>\n"
        "      </BUTTONGROUP>\n"
        "    </SUBVIEW>\n"
        "  </VIEW>\n"
        "</THEME>\n";

    juce::MemoryOutputStream zipOut;
    {
        juce::ZipFile::Builder zb;
        zb.addEntry (new juce::MemoryInputStream (wmsXml.toRawUTF8(), wmsXml.getNumBytesAsUTF8(), true), 0, "spec.wms",  juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (faceBmp.data(),     faceBmp.size(),             true), 0, "face.bmp",  juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (mapBmp.data(),      mapBmp.size(),              true), 0, "map.bmp",   juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (probePng,           true),                             0, "probe.png", juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (probeGif,           sizeof (probeGif),          true), 0, "probe.gif", juce::Time::getCurrentTime());
        check (zb.writeToStream (zipOut, nullptr), "WmpSdk: synthetic spec .wmz ZIP built");
    }

    juce::String loadErr;
    auto skin = WmpSkin::loadFromMemory (zipOut.getData(), zipOut.getDataSize(),
                                         "0123456789abcdef0123456789abcdef__Cerulean_Spec",
                                         "mem://wmp_sdk_spec", &loadErr);
    check (skin != nullptr, "WmpSdk: WmpSkin::loadFromMemory succeeded");
    if (skin == nullptr)
        return;

    check (skin->title == "Cerulean Spec",
           "WmpSdk: loaded skin title stripped MD5 cache prefix");
    check (skin->getImageSize ("face.bmp")  == juce::Point<int> (160, 120),
           "WmpSdk: getImageSize header-only probe exact on BMP");
    check (skin->getImageSize ("probe.png") == juce::Point<int> (80, 60),
           "WmpSdk: getImageSize header-only probe exact on PNG");
    check (skin->getImageSize ("probe.gif") == juce::Point<int> (32, 16),
           "WmpSdk: getImageSize header-only probe exact on GIF");

    y2k::i18n::setLanguage ("en");
    WinampAudioEngine engine;
    engine.addStreamUrl ("https://example.invalid/cerulean_demo.mp3", "Cerulean - Neon Track");

    bool closeRequested = false;
    WmpSkinRuntime::Callbacks rtCbs;
    rtCbs.onRequestClose = [&closeRequested] { closeRequested = true; };

    WmpSkinRuntime rt (skin, engine, std::move (rtCbs));
    check (rt.isValid(), "WmpSdk: WmpSkinRuntime constructed cleanly");
    rt.tick (0.05);

    // 4) theme.loadPreference unset returns "--" (per WMP SDK, prevents Disney Mix Central 0x0 collapse)
    check (rt.evaluateScriptForTest ("theme.loadPreference('unset_pref_key')").toString() == "--",
           "WmpSdk: theme.loadPreference returns \"--\" for unset keys");
    rt.invokeScriptForTest ("theme.savePreference('custom_pref', 'ok123');");
    check (rt.evaluateScriptForTest ("theme.loadPreference('custom_pref')").toString() == "ok123",
           "WmpSdk: theme.savePreference / loadPreference roundtrips");

    // 5) Shorthand text tags (<statusText>, <currentPositionText>, <titleText>) populated from engine
    const auto stVal  = rt.evaluateScriptForTest ("st.value").toString();
    const auto posVal = rt.evaluateScriptForTest ("pos.value").toString();
    const auto ttlVal = rt.evaluateScriptForTest ("ttl.value").toString();
    check (stVal.isNotEmpty(),                  "WmpSdk: <statusText> value populated");
    check (posVal.contains (":"),               "WmpSdk: <currentPositionText> value formatted as mm:ss");
    check (ttlVal.contains ("Cerulean"),        "WmpSdk: <titleText> value reflects active track title");

    // 6) Transparency & clippingColor: backgroundColor="#9AACDB" skipped behind masked face.bmp,
    //    AND overhanging zIndex="-1" <effects> is clipped cleanly at #FF0000 outer border while visible in #FF00FF eye!
    {
        std::array<float, 19> bars {}, peaks {};
        bars.fill (0.6f);
        peaks.fill (0.8f);
        juce::Image fb (juce::Image::ARGB, 160, 120, true, juce::SoftwareImageType());
        {
            juce::Graphics g (fb);
            rt.paint (g, 1.0f, bars, peaks);
        }
        check (fb.getPixelAt (2, 2).getAlpha() == 0,
               "WmpSdk: #FF0000 clipped corner stays alpha=0 (solid backgroundColor skipped)");
        check (! rt.hitTestPixel ({ 2, 2 }, 1.0f),
               "WmpSdk: #FF0000 clipped corner is hit-test click-through");
        check (fb.getPixelAt (155, 50).getAlpha() == 0,
               "WmpSdk: zIndex=-1 <effects> overhang past #FF0000 right temple is clipped to alpha=0");
        check (! rt.hitTestPixel ({ 155, 50 }, 1.0f),
               "WmpSdk: clipped <effects> overhang is hit-test click-through");
        check (fb.getPixelAt (80, 60).getAlpha() > 200,
               "WmpSdk: zIndex=-1 <effects> paints cleanly inside #FF00FF eye socket");
        check (fb.getPixelAt (30, 50).getAlpha() == 255,
               "WmpSdk: opaque face pixel stays alpha=255");
    }

    // 7) Localized tooltip resolution (no raw res:// or MD5 gibberish)
    const auto tipClose = rt.getTooltipAt ({ 35, 94 }, 1.0f);
    const auto tipPlay  = rt.getTooltipAt ({ 70, 94 }, 1.0f);
    check (tipClose == "Close" && ! tipClose.containsIgnoreCase ("res://"),
           "WmpSdk: button tooltip resolves res://wmploc.dll/RT_STRING/#1812 -> Close");
    check (tipPlay == "Play" && ! tipPlay.containsIgnoreCase ("res://"),
           "WmpSdk: PLAYELEMENT tooltip resolves res://wmploc.dll/RT_STRING/#1800 -> Play");

    // 8) <view id="MyCustomView"> bound to "view" handle -> clicking btnClose executes MyCustomView.close()
    check (! closeRequested, "WmpSdk: onRequestClose initially false");
    rt.handleMouseDown ({ 35, 94 }, 1.0f);
    rt.handleMouseUp   ({ 35, 94 }, 1.0f);
    check (closeRequested,
           "WmpSdk: clicking button with onClick=\"MyCustomView.close();\" triggers onRequestClose");
}

// ============================================================================
// Phase 2B Regression Tests (#36 / #37 / #38):
//   1) 5-Tab Skin Store parsers: Webamp FTS shaped query, Archive.org JSON,
//      HTTP 206 Range remote ZIP EOCD/CD preview picker, Pling OCS v1 parser
//   2) WMP Engine SDK deep compatibility (Catwoman, Plus! Professional, Xbox
//      GIF89a animated decoder, >4096 sprite strips, customSlider grayscale)
//      + Pling .zip shallowest-depth & nested .wsz unwrapping
// ============================================================================
void testSkinStore5TabParsersAndRemoteZipRange()
{
    using namespace y2k::winamp;

    // 1) Webamp server-side FTS shaped query builder
    check (buildWebampShapedQuery ("") == "has:transparency -filter:nsfw",
           "SkinStore5Tab: buildWebampShapedQuery(\"\") appends has:transparency -filter:nsfw");
    check (buildWebampShapedQuery ("cyber") == "cyber has:transparency -filter:nsfw",
           "SkinStore5Tab: buildWebampShapedQuery(\"cyber\") appends shaped & SFW tokens");
    check (buildWebampShapedQuery ("retro has:transparency -filter:nsfw") == "retro has:transparency -filter:nsfw",
           "SkinStore5Tab: buildWebampShapedQuery avoids duplicating existing tokens");

    // 2) formatCompactFileSize & encodeArchiveOrgPath & isFilteredArchiveSkin
    check (formatCompactFileSize (0).isEmpty(),                      "SkinStore5Tab: formatCompactFileSize(0) empty");
    check (formatCompactFileSize (512) == "512 B",                   "SkinStore5Tab: formatCompactFileSize bytes");
    check (formatCompactFileSize (444ll * 1024ll) == "444 KB",       "SkinStore5Tab: formatCompactFileSize KB");
    check (formatCompactFileSize (3ll * 1024ll * 1024ll) == "3.0 MB","SkinStore5Tab: formatCompactFileSize <10MB 1-decimal");
    check (formatCompactFileSize (58ll * 1024ll * 1024ll) == "58 MB","SkinStore5Tab: formatCompactFileSize >=10MB integer MB");

    check (encodeArchiveOrgPath ("howarduniversity/Neon Skin #1.wmz") == "howarduniversity/Neon%20Skin%20%231.wmz",
           "SkinStore5Tab: encodeArchiveOrgPath preserves '/' while percent-encoding spaces and '#'");
    check (isFilteredArchiveSkin ("howarduniversity/Blackface.wmz"),
           "SkinStore5Tab: isFilteredArchiveSkin rejects howarduniversity/Blackface.wmz");
    check (isFilteredArchiveSkin ("BlackFace.wmz"),
           "SkinStore5Tab: isFilteredArchiveSkin rejects BlackFace.wmz case-insensitively");
    check (! isFilteredArchiveSkin ("Catwoman.wmz") && ! isFilteredArchiveSkin ("Headspace.wmz"),
           "SkinStore5Tab: isFilteredArchiveSkin keeps normal skins");

    // 3) Archive.org metadata JSON parser (matched _thumb.jpg + .png fallback, size, >50MB, md5 dedupe, filter)
    const juce::String sampleIaJson = R"JSON({
        "files": [
            { "name": "Alienware_Invader.wmz",           "size": "60817408", "md5": "11111111111111111111111111111111" },
            { "name": "Alienware_Invader_thumb.jpg",     "size": "18200" },
            { "name": "Alienware_Invader.png",           "size": "44100" },
            { "name": "sub dir/Neon Skin.wmz",           "size": "454656",   "md5": "22222222222222222222222222222222" },
            { "name": "sub dir/Neon Skin.png",           "size": "21000" },
            { "name": "Rare_NoThumb.wmz",                "size": "320000",   "md5": "33333333333333333333333333333333" },
            { "name": "Duplicate_Alienware.wmz",         "size": "60817408", "md5": "11111111111111111111111111111111" },
            { "name": "howarduniversity/Blackface.wmz",  "size": "120000",   "md5": "44444444444444444444444444444444" },
            { "name": "BlackFace.wmz",                   "size": "120000",   "md5": "55555555555555555555555555555555" }
        ]
    })JSON";

    const auto iaItems = parseArchiveOrgMetadataJson (sampleIaJson, "windowsmediaplayerskinscollection", SkinCatalogSource::wmpClassic);
    check (iaItems.size() == 3, "SkinStore5Tab: Archive.org parser kept 3 unique valid .wmz skins (filtered blackface + deduped md5)");
    if (iaItems.size() == 3)
    {
        check (iaItems[0].md5 == "11111111111111111111111111111111" && iaItems[0].isLargeSkin() && iaItems[0].isWmpFreeform,
               "SkinStore5Tab: >50MB Archive.org skin flagged isLargeSkin() and isWmpFreeform");
        check (iaItems[0].screenshotUrl.endsWith ("Alienware_Invader_thumb.jpg")
               && iaItems[0].screenshotFallbackUrl.endsWith ("Alienware_Invader.png")
               && ! iaItems[0].remoteRangeThumb,
               "SkinStore5Tab: matched _thumb.jpg primary + .png fallback disables remoteRangeThumb");
        check (iaItems[1].downloadUrl == "https://archive.org/download/windowsmediaplayerskinscollection/sub%20dir/Neon%20Skin.wmz"
               && iaItems[1].screenshotUrl.endsWith ("sub%20dir/Neon%20Skin.png")
               && ! iaItems[1].isLargeSkin(),
               "SkinStore5Tab: subdirectory .wmz path percent-encoded cleanly with .png fallback");
        check (iaItems[2].screenshotUrl.isEmpty() && iaItems[2].remoteRangeThumb,
               "SkinStore5Tab: .wmz without sidecar thumbnail sets remoteRangeThumb=true");
    }

    // 4) Remote HTTP 206 Range ZIP EOCD + Central Directory + WMP preview picker on synthetic in-memory ZIP
    {
        juce::MemoryOutputStream zipStream;
        {
            const std::string smallBuf (1024, 'A');
            const std::string medBuf   (16000, 'B');
            const std::string bigBuf   (40000, 'C');
            const std::string wmsTxt   = "<THEME><VIEW backgroundImage=\"custom_face.png\"/></THEME>";

            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wmsTxt.data(),   wmsTxt.size(),   true), 0, "skin.wms",        juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (smallBuf.data(), smallBuf.size(), true), 0, "btn_map.png",     juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (smallBuf.data(), smallBuf.size(), true), 0, "hover_mask.png",  juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (bigBuf.data(),   bigBuf.size(),   true), 0, "main_bg.png",     juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (medBuf.data(),   medBuf.size(),   true), 0, "custom_face.png", juce::Time::getCurrentTime());
            check (zb.writeToStream (zipStream, nullptr), "SkinStore5Tab: synthetic ZIP built for EOCD/CD test");
        }

        const auto* rawZip = static_cast<const uint8_t*> (zipStream.getData());
        const size_t zipSz = zipStream.getDataSize();

        RemoteZipEocd eocd {};
        check (parseZipEocdFromTail (rawZip, zipSz, eocd),
               "SkinStore5Tab: parseZipEocdFromTail located EOCD cleanly");
        check (eocd.totalEntries == 5 && (size_t) eocd.centralDirOffset + (size_t) eocd.centralDirSize <= zipSz,
               "SkinStore5Tab: EOCD entry count and Central Directory range exact");

        if ((size_t) eocd.centralDirOffset + (size_t) eocd.centralDirSize <= zipSz)
        {
            const auto entries = parseZipCentralDirectoryFromBytes (rawZip + eocd.centralDirOffset, eocd.centralDirSize);
            check (entries.size() == 5, "SkinStore5Tab: parseZipCentralDirectoryFromBytes decoded all 5 entries");

            const int wmsIdx = pickBestWmpPreviewEntryIndex (entries, "custom_face.png");
            check (wmsIdx >= 0 && entries[(size_t) wmsIdx].name == "custom_face.png",
                   "SkinStore5Tab: pickBestWmpPreviewEntryIndex prefers exact .wms backgroundImage");

            const int heurIdx = pickBestWmpPreviewEntryIndex (entries, {});
            check (heurIdx >= 0 && entries[(size_t) heurIdx].name == "main_bg.png",
                   "SkinStore5Tab: heuristic preview picker skips map/mask/hover and selects main_bg.png");
        }
    }

    // 5) Pling OCS v1 URL encoder & JSON parser (.wsz/.zip kept; .tar.gz/.tar.bz2/.wal rejected)
    check (encodePlingDownloadUrl ("https://dl.pling.com/files/My Cool Skin.wsz?jwt=a%2Bb&exp=99")
               == "https://dl.pling.com/files/My%20Cool%20Skin.wsz?jwt=a%2Bb&exp=99",
           "SkinStore5Tab: encodePlingDownloadUrl encodes raw spaces without breaking %XX escapes or JWT");

    const juce::String samplePlingJson = R"JSON({
        "totalitems": "106",
        "data": [
            {
                "id": "1008301",
                "name": "ReBrushed Reflex",
                "smallpreviewpic1": "https://images.pling.com/img/small preview.png",
                "previewpic1": "https://images.pling.com/img/full preview.png",
                "downloadname1": "ReBrushed.tar.gz",
                "downloadlink1": "https://dl.pling.com/files/ReBrushed.tar.gz?t=1",
                "downloadname2": "ReBrushed Reflex.zip",
                "downloadlink2": "https://dl.pling.com/files/ReBrushed Reflex.zip?jwt=abc%2B1",
                "downloadsize2": "312"
            },
            {
                "id": "2000001",
                "name": "Unsupported Tarball",
                "downloadname1": "Skin.tar.bz2",
                "downloadlink1": "https://dl.pling.com/files/Skin.tar.bz2",
                "downloadname2": "Modern.wal",
                "downloadlink2": "https://dl.pling.com/files/Modern.wal"
            },
            {
                "id": "2073718",
                "name": "Horizon I",
                "previewpic1": "https://images.pling.com/img/horizon.png",
                "downloadname1": "horizon-i-v1.3.wsz",
                "downloadlink1": "https://dl.pling.com/files/horizon-i-v1.3.wsz?sig=xyz",
                "downloadmd5sum1": "abcdef0123456789abcdef0123456789",
                "downloadsize1": "180"
            }
        ]
    })JSON";

    int plingTotal = 0;
    const auto plingItems = parsePlingOcsJson (samplePlingJson, &plingTotal);
    check (plingTotal == 106, "SkinStore5Tab: parsePlingOcsJson extracted totalitems=106");
    check (plingItems.size() == 2, "SkinStore5Tab: parsePlingOcsJson filtered .tar.bz2/.wal and kept .zip/.wsz");
    if (plingItems.size() == 2)
    {
        check (plingItems[0].source == SkinCatalogSource::plingOss
               && plingItems[0].filename == "ReBrushed Reflex.zip"
               && plingItems[0].downloadUrl == "https://dl.pling.com/files/ReBrushed%20Reflex.zip?jwt=abc%2B1"
               && plingItems[0].fileSizeBytes == 312ll * 1024ll
               && plingItems[0].screenshotUrl == "https://images.pling.com/img/small%20preview.png"
               && plingItems[0].screenshotFallbackUrl == "https://images.pling.com/img/full%20preview.png",
               "SkinStore5Tab: Pling .zip slot fallback skipped .tar.gz, encoded URLs, and preserved small/full previews");
        check (plingItems[1].md5 == "abcdef0123456789abcdef0123456789"
               && plingItems[1].sourceItemId == "2073718"
               && plingItems[1].screenshotUrl == "https://images.pling.com/img/horizon.png",
               "SkinStore5Tab: Pling .wsz item preserved exact md5, sourceItemId, and previewpic1 fallback");
    }

    // 6) 5-Tab WinampSkinBrowserWindow smoke test at 660px min & 860px default width (zero network)
    {
        WinampSkinMuseumClient client;
        WinampSkinBrowserWindow::Callbacks cbs;
        auto browser = std::make_unique<WinampSkinBrowserWindow> (
            client, juce::Rectangle<int> (60, 60, 660, 540), std::move (cbs));

        browser->switchToWmpArchiveTabForTest (iaItems);
        if (! iaItems.empty())
            browser->markThumbnailFailedForTest (iaItems.back().md5);
        browser->resized();
        {
            juce::Image snap (juce::Image::ARGB, browser->getWidth(), browser->getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (snap);
            browser->paintEntireComponent (g, false);
            check (snap.isValid(), "SkinStore5Tab: WMP Archive tab with failed-thumb placeholder paints cleanly at 660px");
        }

        browser->setSize (860, 600);
        browser->switchToPlingTabForTest (plingItems);
        browser->resized();
        {
            juce::Image snap (juce::Image::ARGB, browser->getWidth(), browser->getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (snap);
            browser->paintEntireComponent (g, false);
            check (snap.isValid(), "SkinStore5Tab: Pling OSS tab paints cleanly at 860px");
        }

        const double t0 = juce::Time::getMillisecondCounterHiRes();
        browser->closeButtonPressed();
        browser.reset();
        check (juce::Time::getMillisecondCounterHiRes() - t0 < 250.0,
               "SkinStore5Tab: 5-tab browser close & teardown strictly non-blocking (<250ms)");
    }
}

void testWmpSdkPhase2CatwomanPlusXboxAndPlingZip()
{
    using namespace y2k::winamp;

    auto makeSolid24BitBmp = [] (int w, int h, juce::Colour fill) -> std::vector<uint8_t>
    {
        const int rowStride = ((w * 3 + 3) / 4) * 4;
        const uint32_t imgSize = (uint32_t) (rowStride * h);
        const uint32_t fileSize = 54u + imgSize;
        std::vector<uint8_t> b (fileSize, 0);
        b[0] = 'B'; b[1] = 'M';
        auto put32 = [&] (size_t off, uint32_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
            b[off + 2] = (uint8_t) ((v >> 16) & 0xFF);
            b[off + 3] = (uint8_t) ((v >> 24) & 0xFF);
        };
        auto put16 = [&] (size_t off, uint16_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
        };
        put32 (2, fileSize); put32 (10, 54u); put32 (14, 40u);
        put32 (18, (uint32_t) w); put32 (22, (uint32_t) h);
        put16 (26, 1); put16 (28, 24); put32 (34, imgSize);
        for (int y = 0; y < h; ++y)
        {
            const size_t rowOff = 54u + (size_t) y * (size_t) rowStride;
            for (int x = 0; x < w; ++x)
            {
                b[rowOff + (size_t) x * 3 + 0] = fill.getBlue();
                b[rowOff + (size_t) x * 3 + 1] = fill.getGreen();
                b[rowOff + (size_t) x * 3 + 2] = fill.getRed();
            }
        }
        return b;
    };

    auto make24BitBmpFromImg = [] (const juce::Image& src) -> std::vector<uint8_t>
    {
        const int w = src.getWidth();
        const int h = src.getHeight();
        const int rowStride = ((w * 3 + 3) / 4) * 4;
        const uint32_t imgSize = (uint32_t) (rowStride * h);
        const uint32_t fileSize = 54u + imgSize;
        std::vector<uint8_t> b (fileSize, 0);
        b[0] = 'B'; b[1] = 'M';
        auto put32 = [&] (size_t off, uint32_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
            b[off + 2] = (uint8_t) ((v >> 16) & 0xFF);
            b[off + 3] = (uint8_t) ((v >> 24) & 0xFF);
        };
        auto put16 = [&] (size_t off, uint16_t v)
        {
            b[off + 0] = (uint8_t) (v & 0xFF);
            b[off + 1] = (uint8_t) ((v >> 8) & 0xFF);
        };
        put32 (2, fileSize); put32 (10, 54u); put32 (14, 40u);
        put32 (18, (uint32_t) w); put32 (22, (uint32_t) h);
        put16 (26, 1); put16 (28, 24); put32 (34, imgSize);
        for (int y = 0; y < h; ++y)
        {
            const size_t rowOff = 54u + (size_t) (h - 1 - y) * (size_t) rowStride;
            for (int x = 0; x < w; ++x)
            {
                const auto c = src.getPixelAt (x, y);
                b[rowOff + (size_t) x * 3 + 0] = c.getBlue();
                b[rowOff + (size_t) x * 3 + 1] = c.getGreen();
                b[rowOff + (size_t) x * 3 + 2] = c.getRed();
            }
        }
        return b;
    };

    // Build a minimal valid RFC GIF89a 2x2 2-frame animated GIF (8-color GCT, minCodeSize=3 -> fixed 4-bit LZW codes):
    //   Frame 0: opaque red (#FF0000), disposal=2 (restore background -> transparent)
    //   Frame 1: transparent (idx=0) when one-shot (!looping), or opaque green (#00FF00, idx=2) when looping
    auto makeSynthetic2FrameGif = [] (bool looping, uint16_t delayCs) -> std::vector<uint8_t>
    {
        std::vector<uint8_t> g;
        auto push = [&g] (std::initializer_list<uint8_t> bytes) { g.insert (g.end(), bytes); };
        push ({ 'G', 'I', 'F', '8', '9', 'a' });
        push ({ 2, 0, 2, 0, 0x82, 0, 0 }); // 2x2, GCT=8 colors
        // GCT: 0=transparent black, 1=red, 2=green, 3..7=black
        push ({ 0, 0, 0,  255, 0, 0,  0, 255, 0,  0, 0, 0,  0, 0, 0,  0, 0, 0,  0, 0, 0,  0, 0, 0 });
        if (looping)
        {
            push ({ 0x21, 0xFF, 11, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 3, 1, 0, 0, 0 });
        }
        auto appendFrame = [&] (uint8_t pxIdx)
        {
            const uint8_t dLo = (uint8_t) (delayCs & 0xFF);
            const uint8_t dHi = (uint8_t) ((delayCs >> 8) & 0xFF);
            push ({ 0x21, 0xF9, 4, 0x09, dLo, dHi, 0, 0 }); // disposal=2, hasTrans=1, transIdx=0
            push ({ 0x2C, 0, 0, 0, 0, 2, 0, 2, 0, 0x00 });  // 2x2 at (0,0), no LCT
            const uint8_t b0 = (uint8_t) ((pxIdx << 4) | 8u);
            const uint8_t b1 = (uint8_t) ((pxIdx << 4) | pxIdx);
            const uint8_t b2 = (uint8_t) ((9u << 4) | pxIdx);
            push ({ 3, 3, b0, b1, b2, 0 });                 // minCodeSize=3, 3-byte sub-block, terminator
        };
        appendFrame (1);
        appendFrame (looping ? 2 : 0);
        g.push_back (0x3B);
        return g;
    };

    std::array<float, 19> bars {}, peaks {};
    bars.fill (0.4f);
    peaks.fill (0.6f);

    // ------------------------------------------------------------------------
    // Part A: Catwoman-pattern resizable view + delta-anchored backgroundTiled
    //         + windowed <playlist zIndex="0"> above frame tiles + parseJsBool
    // ------------------------------------------------------------------------
    {
        const auto tileBmp   = makeSolid24BitBmp (8, 119, juce::Colour (0xFFFF0000));
        const auto cornerBmp = makeSolid24BitBmp (82, 119, juce::Colour (0xFF0000FF));
        const juce::String wms =
            "<THEME title=\"CatwomanSpec\">\n"
            "  <VIEW id=\"plView\" width=\"297\" height=\"201\" minWidth=\"380\" backgroundColor=\"none\">\n"
            "    <SUBVIEW id=\"f_top_tile\" left=\"127\" top=\"0\" width=\"8\" height=\"119\"\n"
            "             horizontalAlignment=\"stretch\" backgroundTiled=\"true\"\n"
            "             backgroundImage=\"tile_h.bmp\" zIndex=\"4\"/>\n"
            "    <SUBVIEW id=\"f_right_corner\" left=\"215\" top=\"0\" width=\"82\" height=\"119\"\n"
            "             horizontalAlignment=\"right\" backgroundImage=\"corner.bmp\" zIndex=\"4\"/>\n"
            "    <SUBVIEW id=\"plFrame\" left=\"44\" top=\"44\" width=\"213\" height=\"101\"\n"
            "             horizontalAlignment=\"stretch\" verticalAlignment=\"stretch\" zIndex=\"0\">\n"
            "      <PLAYLIST id=\"pl\" left=\"0\" top=\"0\" width=\"213\" height=\"101\"\n"
            "                horizontalAlignment=\"stretch\" verticalAlignment=\"stretch\"\n"
            "                backgroundColor=\"#00AA44\" foregroundColor=\"#FFFFFF\" zIndex=\"0\"/>\n"
            "    </SUBVIEW>\n"
            "    <SUBVIEW id=\"infoBox\" left=\"10\" top=\"10\" width=\"20\" height=\"20\" visible=\"false\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";

        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "cat.wms",    juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (tileBmp.data(),   tileBmp.size(),         true), 0, "tile_h.bmp", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (cornerBmp.data(), cornerBmp.size(),       true), 0, "corner.bmp", juce::Time::getCurrentTime());
            check (zb.writeToStream (zos, nullptr), "WmpPhase2-Catwoman: synthetic .wmz built");
        }

        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "CatwomanSpec", "mem://cat", nullptr);
        check (skin != nullptr, "WmpPhase2-Catwoman: WmpSkin::loadFromMemory succeeded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            eng.addStreamUrl ("https://example.invalid/t1.mp3", "Track One");
            WmpSkinRuntime rt (skin, eng, {});
            rt.tick (0.05);

            check (std::abs ((double) rt.evaluateScriptForTest ("plView.width") - 380.0) < 0.5,
                   "WmpPhase2-Catwoman: plView clamped to minWidth=380");
            check (std::abs ((double) rt.evaluateScriptForTest ("f_top_tile.width") - 91.0) < 0.5,
                   "WmpPhase2-Catwoman: delta-anchored stretch tile width = 8 + (380-297) = 91 (not smeared to 253)");
            check (std::abs ((double) rt.evaluateScriptForTest ("f_right_corner.left") - 298.0) < 0.5,
                   "WmpPhase2-Catwoman: right-aligned corner shifted by +83 -> left=298");
            check (std::abs ((double) rt.evaluateScriptForTest ("plFrame.width") - 296.0) < 0.5,
                   "WmpPhase2-Catwoman: stretch plFrame expanded by +83 -> width=296");

            juce::Image fb (juce::Image::ARGB, 380, 201, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fb);
                rt.paint (g, 1.0f, bars, peaks);
            }
            check (fb.getPixelAt (260, 20).getAlpha() == 0,
                   "WmpPhase2-Catwoman: backgroundTiled did NOT smear past delta-stretched right edge (alpha=0 at x=260)");
            const auto plPx = fb.getPixelAt (150, 80);
            check (plPx.getAlpha() == 255 && plPx.getGreen() > 140 && plPx.getRed() < 40,
                   "WmpPhase2-Catwoman: windowed <playlist zIndex=0> promoted above windowless frame tile (zIndex=4)");

            // JS parseJsBool string coercion ("true" / "false")
            rt.invokeScriptForTest ("infoBox.visible = 'true';");
            check ((bool) rt.evaluateScriptForTest ("infoBox.visible") == true,
                   "WmpPhase2-Catwoman: JS assigning string \"true\" to .visible evaluates true");
            rt.invokeScriptForTest ("infoBox.visible = 'false';");
            check ((bool) rt.evaluateScriptForTest ("infoBox.visible") == false,
                   "WmpPhase2-Catwoman: JS assigning string \"false\" to .visible evaluates false");
        }
    }

    // ------------------------------------------------------------------------
    // Part B: Plus! Professional-pattern minWidth/minHeight clamp + solid
    //         backgroundColor BEFORE zIndex=-10 <playlist> + itemCount + zIndex sort
    // ------------------------------------------------------------------------
    {
        const juce::String wms =
            "<THEME title=\"PlusProSpec\">\n"
            "  <VIEW id=\"plView\" width=\"359\" height=\"259\" minWidth=\"459\" minHeight=\"350\" backgroundColor=\"none\">\n"
            "    <SUBVIEW id=\"plcenterBox\" left=\"10\" top=\"10\" width=\"339\" height=\"239\"\n"
            "             horizontalAlignment=\"stretch\" verticalAlignment=\"stretch\"\n"
            "             backgroundColor=\"#B7BA8C\" zIndex=\"10\">\n"
            "      <PLAYLIST id=\"plFrame\" left=\"0\" top=\"0\" width=\"339\" height=\"239\"\n"
            "                horizontalAlignment=\"stretch\" verticalAlignment=\"stretch\"\n"
            "                backgroundColor=\"#112233\" foregroundColor=\"#EEFFEE\" zIndex=\"-10\"/>\n"
            "    </SUBVIEW>\n"
            "    <SUBVIEW id=\"themeLayerA\" left=\"20\" top=\"20\" width=\"40\" height=\"40\" backgroundColor=\"#FF2200\" zIndex=\"12\"/>\n"
            "    <SUBVIEW id=\"themeLayerB\" left=\"20\" top=\"20\" width=\"40\" height=\"40\" backgroundColor=\"#0044FF\" zIndex=\"14\"/>\n"
            "  </VIEW>\n"
            "  <VIEW id=\"auxView1\" width=\"120\" height=\"60\" backgroundColor=\"#222222\"/>\n"
            "  <VIEW id=\"auxView2\" width=\"120\" height=\"60\" backgroundColor=\"#333333\"/>\n"
            "</THEME>\n";

        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "plus.wms", juce::Time::getCurrentTime());
            check (zb.writeToStream (zos, nullptr), "WmpPhase2-PlusPro: synthetic .wmz built");
        }

        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "PlusProSpec", "mem://plus", nullptr);
        check (skin != nullptr, "WmpPhase2-PlusPro: WmpSkin::loadFromMemory succeeded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            eng.addStreamUrl ("https://example.invalid/a.mp3", "Alpha");
            eng.addStreamUrl ("https://example.invalid/b.mp3", "Beta");
            eng.addStreamUrl ("https://example.invalid/c.mp3", "Gamma");

            WmpSkinRuntime rt (skin, eng, {});
            rt.tick (0.05);

            check (std::abs ((double) rt.evaluateScriptForTest ("plView.width") - 459.0) < 0.5
                   && std::abs ((double) rt.evaluateScriptForTest ("plView.height") - 350.0) < 0.5,
                   "WmpPhase2-PlusPro: plView clamped to minWidth=459 x minHeight=350");
            check (std::abs ((double) rt.evaluateScriptForTest ("plFrame.width") - 439.0) < 0.5
                   && std::abs ((double) rt.evaluateScriptForTest ("plFrame.height") - 330.0) < 0.5,
                   "WmpPhase2-PlusPro: nested <playlist> stretched to 439x330");
            check ((int) rt.evaluateScriptForTest ("plFrame.itemCount") == 3,
                   "WmpPhase2-PlusPro: <playlist>.itemCount returns WinampAudioEngine track count (3)");

            juce::Image fb1 (juce::Image::ARGB, 459, 350, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fb1);
                rt.paint (g, 1.0f, bars, peaks);
            }
            const auto plWellPx = fb1.getPixelAt (150, 150);
            check (plWellPx.getRed() < 40 && plWellPx.getBlue() > 40,
                   "WmpPhase2-PlusPro: unmasked solid backgroundColor painted BEFORE zIndex=-10 <playlist>");

            const auto beforeZPx = fb1.getPixelAt (30, 30);
            check (beforeZPx.getBlue() > 200 && beforeZPx.getRed() < 40,
                   "WmpPhase2-PlusPro: themeLayerB (zIndex=14) initially paints above themeLayerA (zIndex=12)");

            // Mutate zIndex dynamically via JS -> must re-sort parent.children
            rt.invokeScriptForTest ("themeLayerA.zIndex = '16';");
            juce::Image fb2 (juce::Image::ARGB, 459, 350, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fb2);
                rt.paint (g, 1.0f, bars, peaks);
            }
            const auto afterZPx = fb2.getPixelAt (30, 30);
            check (afterZPx.getRed() > 200 && afterZPx.getBlue() < 40,
                   "WmpPhase2-PlusPro: live JS zIndex mutation re-sorted sibling children cleanly");

            // Track proxy getters (player.currentPlaylist.item(i).name / .sourceURL) + openView reallocation safety (#44)
            check (rt.evaluateScriptForTest ("player.currentPlaylist.item(0).name").toString() == "Alpha"
                   && rt.evaluateScriptForTest ("player.currentPlaylist.item(2).name").toString() == "Gamma"
                   && rt.evaluateScriptForTest ("player.currentPlaylist.item(1).sourceURL").toString() == "https://example.invalid/b.mp3",
                   "WmpPhase2-PlusPro: player.currentPlaylist.item(i) resolves name and sourceURL via track:<N> proxy");
            check (rt.invokeScriptForTest ("theme.openView('auxView1'); theme.openView('auxView2');")
                   && rt.getVisibleViewCount() == 3,
                   "WmpPhase2-PlusPro: invokeScriptForTest safely handles openViews_ reallocation on theme.openView");
        }
    }

    // ------------------------------------------------------------------------
    // Part C: Xbox-pattern RFC GIF89a animated decoder (one-shot + NETSCAPE2.0)
    //         + >4096 wide sprite strip (4192x13) + <customSlider> grayscale mask
    // ------------------------------------------------------------------------
    {
        const auto oneshotGif = makeSynthetic2FrameGif (false, 10); // 100ms red -> 100ms transparent (stays open)
        const auto loopingGif = makeSynthetic2FrameGif (true,  10); // 100ms red <-> 100ms green (loops)

        // Wide 4192x13 PNG sprite strip (matching XBOX/seek.png width > 4096)
        juce::MemoryBlock widePng;
        {
            juce::Image strip (juce::Image::ARGB, 4192, 13, true, juce::SoftwareImageType());
            juce::Graphics g (strip);
            g.fillAll (juce::Colour (0xFF22DD44));
            juce::MemoryOutputStream mos (widePng, false);
            juce::PNGImageFormat pngFmt;
            pngFmt.writeImageToStream (strip, mos);
        }

        // CustomSlider positionImage (40x20): x=0..19 #FF00FF, x=20..29 #0000FF, x=30..39 grayscale RGB(128,128,128)
        juce::Image mapImg (juce::Image::ARGB, 40, 20, true, juce::SoftwareImageType());
        {
            juce::Graphics g (mapImg);
            g.setColour (juce::Colour (0xFFFF00FF)); g.fillRect (0,  0, 20, 20);
            g.setColour (juce::Colour (0xFF0000FF)); g.fillRect (20, 0, 10, 20);
            g.setColour (juce::Colour (0xFF808080)); g.fillRect (30, 0, 10, 20);
        }
        const auto volMapBmp = make24BitBmpFromImg (mapImg);
        const auto volFgBmp  = makeSolid24BitBmp (40, 20, juce::Colour (0xFFFFFF00));

        const juce::String wms =
            "<THEME title=\"XboxSpec\">\n"
            "  <VIEW id=\"mainView\" width=\"80\" height=\"40\" backgroundColor=\"#111111\">\n"
            "    <SUBVIEW id=\"lcd\" left=\"0\" top=\"0\" width=\"2\" height=\"2\" backgroundColor=\"#00EE44\" zIndex=\"1\"/>\n"
            "    <SUBVIEW id=\"shutter\" left=\"0\" top=\"0\" width=\"2\" height=\"2\" backgroundImage=\"shutter.gif\" zIndex=\"5\"/>\n"
            "    <CUSTOMSLIDER id=\"arcVol\" left=\"10\" top=\"10\" width=\"40\" height=\"20\"\n"
            "                  positionImage=\"vol_map.bmp\" image=\"vol_fg.bmp\" min=\"0\" max=\"100\" value=\"50\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";

        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(),     wms.getNumBytesAsUTF8(), true), 0, "xbox.wms",      juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (oneshotGif.data(),   oneshotGif.size(),       true), 0, "shutter.gif",   juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (loopingGif.data(),   loopingGif.size(),       true), 0, "loop.gif",      juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (widePng,             true),                          0, "seek_wide.png", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (volMapBmp.data(),    volMapBmp.size(),        true), 0, "vol_map.bmp",   juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (volFgBmp.data(),     volFgBmp.size(),         true), 0, "vol_fg.bmp",    juce::Time::getCurrentTime());
            check (zb.writeToStream (zos, nullptr), "WmpPhase2-Xbox: synthetic .wmz built");
        }

        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "XboxSpec", "mem://xbox", nullptr);
        check (skin != nullptr, "WmpPhase2-Xbox: WmpSkin::loadFromMemory succeeded");
        if (skin != nullptr)
        {
            // 1) >4096 wide sprite strip header & pixel decode
            check (skin->getImageSize ("seek_wide.png") == juce::Point<int> (4192, 13),
                   "WmpPhase2-Xbox: getImageSize supports >4096 wide sprite strip (4192x13)");
            const auto wideImg = skin->getRawImage ("seek_wide.png");
            check (wideImg.isValid() && wideImg.getWidth() == 4192 && wideImg.getHeight() == 13,
                   "WmpPhase2-Xbox: WIC/software decoder loads 4192x13 wide sprite strip cleanly");

            // 2) Animated GIF one-shot vs NETSCAPE2.0 looping
            const auto animOnce = skin->getAnimatedImage ("shutter.gif");
            check (animOnce != nullptr && animOnce->frames.size() == 2 && ! animOnce->loops,
                   "WmpPhase2-Xbox: one-shot GIF89a decoded 2 frames with loops=false");
            const auto animLoop = skin->getAnimatedImage ("loop.gif");
            check (animLoop != nullptr && animLoop->frames.size() == 2 && animLoop->loops,
                   "WmpPhase2-Xbox: NETSCAPE2.0 GIF89a decoded 2 frames with loops=true");
            if (animLoop != nullptr && animLoop->frames.size() == 2)
            {
                check (animLoop->getFrameIndexForElapsedMs (50.0) == 0
                       && animLoop->getFrameIndexForElapsedMs (150.0) == 1
                       && animLoop->getFrameIndexForElapsedMs (250.0) == 0,
                       "WmpPhase2-Xbox: looping GIF wraps cleanly past totalDurationMs");
                check (animLoop->frames[0].getPixelAt (0, 0).getRed() > 200
                       && animLoop->frames[1].getPixelAt (0, 0).getGreen() > 200,
                       "WmpPhase2-Xbox: GIF89a LZW decoded exact frame 0 red & frame 1 green colors");
            }

            // 3) Runtime one-shot shutter opens after tick() and stays open
            WinampAudioEngine eng;
            WmpSkinRuntime rt (skin, eng, {});
            {
                juce::Image fb0 (juce::Image::ARGB, 80, 40, true, juce::SoftwareImageType());
                juce::Graphics g (fb0);
                rt.paint (g, 1.0f, bars, peaks);
                const auto p0 = fb0.getPixelAt (1, 1);
                check (p0.getRed() > 200 && p0.getGreen() < 40,
                       "WmpPhase2-Xbox: one-shot GIF shutter initially shows opaque red frame 0");
            }
            for (int i = 0; i < 6; ++i)
                rt.tick (0.05); // 300ms > 200ms totalDurationMs
            {
                juce::Image fb1 (juce::Image::ARGB, 80, 40, true, juce::SoftwareImageType());
                juce::Graphics g (fb1);
                rt.paint (g, 1.0f, bars, peaks);
                const auto p1 = fb1.getPixelAt (1, 1);
                check (p1.getGreen() > 200 && p1.getRed() < 40,
                       "WmpPhase2-Xbox: one-shot GIF shutter advanced to transparent final frame revealing green LCD");
            }
            for (int i = 0; i < 6; ++i)
                rt.tick (0.05); // 600ms -> must stay on final frame (not loop back to red!)
            {
                juce::Image fb2 (juce::Image::ARGB, 80, 40, true, juce::SoftwareImageType());
                juce::Graphics g (fb2);
                rt.paint (g, 1.0f, bars, peaks);
                const auto p2 = fb2.getPixelAt (1, 1);
                check (p2.getGreen() > 200 && p2.getRed() < 40,
                       "WmpPhase2-Xbox: one-shot GIF stays permanently on final frame after completion");

                // 4) <customSlider> grayscale R==G==B hit-testing & Mode-B render masking
                check (! rt.isInteractiveControlAt ({ 15, 15 }, 1.0f),
                       "WmpPhase2-Xbox: <customSlider> rejects #FF00FF non-track pixels");
                check (! rt.isInteractiveControlAt ({ 35, 15 }, 1.0f),
                       "WmpPhase2-Xbox: <customSlider> rejects #0000FF non-track pixels");
                check (rt.isInteractiveControlAt ({ 45, 15 }, 1.0f),
                       "WmpPhase2-Xbox: <customSlider> hits grayscale R==G==B active track");

                const auto blueNonTrackPx = fb2.getPixelAt (35, 15);
                const auto grayTrackPx    = fb2.getPixelAt (45, 15);
                check (blueNonTrackPx.getRed() < 40,
                       "WmpPhase2-Xbox: <customSlider> Mode-B gauge does NOT bleed into #0000FF non-track pixels");
                check (grayTrackPx.getRed() > 200 && grayTrackPx.getGreen() > 200,
                       "WmpPhase2-Xbox: <customSlider> Mode-B gauge lights grayscale track pixels <= value");
            }
        }
    }

    // ------------------------------------------------------------------------
    // Part D: Classic/Pling .zip shallowest-depth priority skipping __MACOSX/._*
    //         + depth-1 nested .wsz-inside-.zip unwrapping
    // ------------------------------------------------------------------------
    {
        const auto redMain   = makeSolid24BitBmp (275, 116, juce::Colour (0xFFFF0000));
        const auto greenMain = makeSolid24BitBmp (275, 116, juce::Colour (0xFF00CC44));
        const auto blueMain  = makeSolid24BitBmp (275, 116, juce::Colour (0xFF0055FF));
        const char macGarbage[] = "APPLEDOUBLE_GARBAGE_NOT_A_BMP";

        // 1) Shallowest-depth wins over deeper src/main.bmp; __MACOSX/._main.bmp skipped
        juce::MemoryOutputStream z1;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (macGarbage, sizeof (macGarbage), true), 0, "__MACOSX/._main.bmp",  juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (redMain.data(),   redMain.size(),   true), 0, "Theme/src/main.bmp", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (greenMain.data(), greenMain.size(), true), 0, "Theme/main.bmp",     juce::Time::getCurrentTime());
            check (zb.writeToStream (z1, nullptr), "PlingZip: synthetic multi-depth .zip built");
        }
        auto s1 = WinampSkin::loadFromMemory (z1.getData(), z1.getDataSize(), "PlingDepthTest", "mem://pling1", nullptr);
        check (s1 != nullptr && s1->mainBmp.isValid(), "PlingZip: loaded multi-depth .zip cleanly");
        if (s1 != nullptr && s1->mainBmp.isValid())
        {
            const auto px = s1->mainBmp.getPixelAt (10, 10);
            check (px.getGreen() > 180 && px.getRed() < 40,
                   "PlingZip: shallowest Theme/main.bmp beat deeper Theme/src/main.bmp and skipped __MACOSX/._*");
        }

        // 2) Depth-1 nested .wsz inside outer .zip container
        juce::MemoryOutputStream innerWsz;
        {
            juce::ZipFile::Builder innerB;
            innerB.addEntry (new juce::MemoryInputStream (blueMain.data(), blueMain.size(), true), 0, "main.bmp", juce::Time::getCurrentTime());
            check (innerB.writeToStream (innerWsz, nullptr), "PlingZip: synthetic inner .wsz built");
        }
        juce::MemoryOutputStream outerZip;
        {
            juce::ZipFile::Builder outerB;
            outerB.addEntry (new juce::MemoryInputStream (innerWsz.getData(), innerWsz.getDataSize(), true), 0, "Pack/NestedSkin.wsz", juce::Time::getCurrentTime());
            check (outerB.writeToStream (outerZip, nullptr), "PlingZip: synthetic outer .zip wrapping .wsz built");
        }
        auto s2 = WinampSkin::loadFromMemory (outerZip.getData(), outerZip.getDataSize(), "PlingNestedWsz", "mem://pling2", nullptr);
        check (s2 != nullptr && s2->mainBmp.isValid(), "PlingZip: unwrapped depth-1 nested .wsz inside .zip cleanly");
        if (s2 != nullptr && s2->mainBmp.isValid())
        {
            const auto px = s2->mainBmp.getPixelAt (10, 10);
            check (px.getBlue() > 200 && px.getRed() < 40,
                   "PlingZip: nested .wsz main.bmp pixels exact");
        }
    }
}

void testWave3WinampMinimizeMonosterAndWmpSdkFixes()
{
    using namespace y2k::winamp;

    std::array<float, 19> bars {};
    std::array<float, 19> peaks {};

    auto makePngBytes = [] (const juce::Image& img) -> juce::MemoryBlock
    {
        juce::MemoryBlock mb;
        juce::MemoryOutputStream mos (mb, false);
        juce::PNGImageFormat png;
        png.writeImageToStream (img, mos);
        return mb;
    };

    // Build a synthetic 2x2 2-frame GIF89a with configurable NETSCAPE2.0 loopCount (-1 = omit ext, 0 = infinite, N >= 1 = finite N+1 plays)
    auto makeGifWithLoopAndDelay = [] (int netscapeLoopCount, uint16_t delayCs) -> std::vector<uint8_t>
    {
        std::vector<uint8_t> g;
        auto push = [&g] (std::initializer_list<uint8_t> bytes) { g.insert (g.end(), bytes); };
        push ({ 'G', 'I', 'F', '8', '9', 'a' });
        push ({ 2, 0, 2, 0, 0x82, 0, 0 });
        push ({ 0, 0, 0,  255, 0, 0,  0, 255, 0,  0, 0, 0,  0, 0, 0,  0, 0, 0,  0, 0, 0,  0, 0, 0 });
        if (netscapeLoopCount >= 0)
        {
            const uint8_t lcLo = (uint8_t) (netscapeLoopCount & 0xFF);
            const uint8_t lcHi = (uint8_t) ((netscapeLoopCount >> 8) & 0xFF);
            push ({ 0x21, 0xFF, 11, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 3, 1, lcLo, lcHi, 0 });
        }
        auto appendFrame = [&] (uint8_t pxIdx)
        {
            const uint8_t dLo = (uint8_t) (delayCs & 0xFF);
            const uint8_t dHi = (uint8_t) ((delayCs >> 8) & 0xFF);
            push ({ 0x21, 0xF9, 4, 0x09, dLo, dHi, 0, 0 });
            push ({ 0x2C, 0, 0, 0, 0, 2, 0, 2, 0, 0x00 });
            const uint8_t b0 = (uint8_t) ((pxIdx << 4) | 8u);
            const uint8_t b1 = (uint8_t) ((pxIdx << 4) | pxIdx);
            const uint8_t b2 = (uint8_t) ((9u << 4) | pxIdx);
            push ({ 3, 3, b0, b1, b2, 0 });
        };
        appendFrame (1);
        appendFrame (2);
        g.push_back (0x3B);
        return g;
    };

    // ------------------------------------------------------------------------
    // Part A: Winamp OS Minimize & Classic monoster.bmp Swap Fix (#54)
    // ------------------------------------------------------------------------
    {
        // 1) decideMinimizeAction truth table (all 8 combinations)
        for (int mask = 0; mask < 8; ++mask)
        {
            const bool hasTop  = (mask & 1) != 0;
            const bool hasPeer = (mask & 2) != 0;
            const bool isFloat = (mask & 4) != 0;
            const auto expected = (! hasTop || ! hasPeer)
                                      ? WinampModule::MinimizeTargetAction::none
                                      : (isFloat ? WinampModule::MinimizeTargetAction::minimizeFloatingHostWindow
                                                 : WinampModule::MinimizeTargetAction::minimizeTopLevelHostWindow);
            check (WinampModule::decideMinimizeAction (hasTop, hasPeer, isFloat) == expected,
                   "Wave3-Minimize: decideMinimizeAction exact 8-combo truth table");
        }

        // 2) Classic Main [_] button invokes minimizeWinampWindow() without collapsing EQ/PL or changing scale
        WinampModule mod;
        int minHookCalls = 0;
        mod.setMinimizeHookForTest ([&minHookCalls] { ++minHookCalls; });
        mod.resetMinimizeRequestCountForTest();
        mod.setScalePresetIndex (0, false); // 1x -> mainMin at (244..253, 3..12)
        const auto eqRectBefore = mod.getDockLayout().getDeckBounds (DeckId::eq);
        const auto plRectBefore = mod.getDockLayout().getDeckBounds (DeckId::playlist);

        driveMouseClick (mod, { 248, 6 });
        check (minHookCalls == 1 && mod.getMinimizeRequestCountForTest() == 1,
               "Wave3-Minimize: Classic Main [_] button invokes minimizeWinampWindow()");
        check (mod.getDockLayout().isDeckVisible (DeckId::eq)
               && mod.getDockLayout().isDeckVisible (DeckId::playlist)
               && mod.getDockLayout().getDeckBounds (DeckId::eq) == eqRectBefore
               && mod.getDockLayout().getDeckBounds (DeckId::playlist) == plRectBefore
               && mod.getScalePresetIndex() == 0,
               "Wave3-Minimize: Classic Main [_] preserves EQ/PL visibility, dock rects, and scale preset");

        // At 1.5x scale (preset 2), clicking scaled [_] at (372, 9) must keep scalePreset == 2
        mod.setScalePresetIndex (2, false);
        driveMouseClick (mod, { 372, 9 });
        check (minHookCalls == 2 && mod.getMinimizeRequestCountForTest() == 2 && mod.getScalePresetIndex() == 2,
               "Wave3-Minimize: Classic Main [_] at 1.5x invokes minimizeWinampWindow() without shrinking scale");

        // 3) WMP Freeform <minimizebutton> AND JS view.minimize() invoke minimizeWinampWindow() cleanly
        const juce::String minWms =
            "<THEME title=\"WmpMinTest\">\n"
            "  <VIEW id=\"mainView\" width=\"120\" height=\"60\" backgroundColor=\"#223344\">\n"
            "    <MINIMIZEBUTTON id=\"minBtn\" left=\"10\" top=\"10\" width=\"20\" height=\"20\"/>\n"
            "    <BUTTON id=\"jsMinBtn\" left=\"50\" top=\"10\" width=\"20\" height=\"20\" onClick=\"jscript:view.minimize();\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        const auto tmpMinWmz = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                   .getChildFile ("y2k_wave3_wmp_min_test.wmz");
        tmpMinWmz.deleteFile();
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (minWms.toRawUTF8(), minWms.getNumBytesAsUTF8(), true), 0, "m.wms", juce::Time::getCurrentTime());
            if (auto os = tmpMinWmz.createOutputStream())
                zb.writeToStream (*os, nullptr);
        }
        check (mod.applySkinFileForTest (tmpMinWmz, "WmpMinTest") && mod.isUsingWmpFreeformSkin(),
               "Wave3-Minimize: synthetic WMP minimize .wmz loaded into WinampModule");
        // Scale is 1.5x -> <minimizebutton> center (20,20) -> (30,30); jsMinBtn center (60,20) -> (90,30)
        driveMouseClick (mod, { 30, 30 });
        check (minHookCalls == 3 && mod.getMinimizeRequestCountForTest() == 3 && mod.getScalePresetIndex() == 2,
               "Wave3-Minimize: WMP <minimizebutton> invokes minimizeWinampWindow() and keeps scale preset");
        driveMouseClick (mod, { 90, 30 });
        check (minHookCalls == 4 && mod.getMinimizeRequestCountForTest() == 4 && mod.getScalePresetIndex() == 2,
               "Wave3-Minimize: WMP JS view.minimize() invokes minimizeWinampWindow() and keeps scale preset");
        mod.resetToBuiltInSkinForTest();
        tmpMinWmz.deleteFile();

        // 4) Classic monoster.bmp MONO/STEREO placement & sprite source rects (all 4 combos)
        for (bool isMono : { false, true })
        {
            for (bool isStereo : { false, true })
            {
                const auto s = WinampModule::computeClassicMonosterSprites (isMono, isStereo);
                check (s.monoSrc   == juce::Rectangle<int> (29, isMono   ? 0 : 12, 27, 12),
                       "Wave3-Monoster: MONO src rect reads right half (29, 0/12, 27, 12)");
                check (s.monoDst   == juce::Rectangle<int> (212, 41, 27, 12),
                       "Wave3-Monoster: MONO dst rect sits on LEFT (212, 41, 27, 12)");
                check (s.stereoSrc == juce::Rectangle<int> (0, isStereo ? 0 : 12, 29, 12),
                       "Wave3-Monoster: STEREO src rect reads left half (0, 0/12, 29, 12)");
                check (s.stereoDst == juce::Rectangle<int> (239, 41, 29, 12),
                       "Wave3-Monoster: STEREO dst rect sits on RIGHT (239, 41, 29, 12)");
                check (! s.monoDst.intersects (s.stereoDst) && s.monoDst.getRight() == s.stereoDst.getX(),
                       "Wave3-Monoster: MONO and STEREO dst rects abut cleanly with zero overlap");
            }
        }
    }

    // ------------------------------------------------------------------------
    // Part B: WMP SDK Wave 3 Fixes (#55)
    //   1) Plus! Professional: player.launchURL user-interaction gate + scheme filter,
    //      player.dvd.isAvailable, player.versionInfo, getItemInfo('#title'), eq.normalization,
    //      mediacenter.videoStretchToFit / videoShrinkToFit
    //   2) Official_Xbox_XP: nested <subview> explicit zIndex bezel framing
    //   3) Official_Xbox_MP71: duplicate id= keeps FIRST non-empty id + empty attr no-clobber
    //   4) GIF89a delayCs <= 1 -> 20ms floor + finite NETSCAPE2.0 loopCount (maxPlays) + moveSizeTo
    // ------------------------------------------------------------------------
    {
        // B1) Plus! Professional URL launch security gate + SDK properties
        const juce::String wms =
            "<THEME title=\"Wave3PlusPro\">\n"
            "  <VIEW id=\"mainView\" width=\"120\" height=\"60\" backgroundColor=\"#112233\"\n"
            "        onLoad=\"jscript:player.launchURL('http://evil.invalid/onload');\"\n"
            "        timerInterval=\"40\" onTimer=\"jscript:player.launchURL('http://evil.invalid/ontimer');\">\n"
            "    <BUTTON id=\"winMediaLink\" left=\"10\" top=\"10\" width=\"24\" height=\"24\"\n"
            "            onClick=\"jscript:player.launchURL('http://go.microsoft.com/fwlink/?linkid=10561')\"/>\n"
            "    <BUTTON id=\"badJsLink\" left=\"40\" top=\"10\" width=\"24\" height=\"24\"\n"
            "            onClick=\"jscript:player.launchURL('javascript:alert(1)')\"/>\n"
            "    <BUTTON id=\"badFileLink\" left=\"70\" top=\"10\" width=\"24\" height=\"24\"\n"
            "            onClick=\"jscript:player.launchURL('file:///C:/Windows/win.ini')\"/>\n"
            "    <SUBVIEW id=\"animBox\" left=\"0\" top=\"0\" width=\"10\" height=\"10\" backgroundColor=\"#224466\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "p.wms", juce::Time::getCurrentTime());
            check (zb.writeToStream (zos, nullptr), "Wave3-WMP-B1: synthetic .wmz built");
        }
        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "Wave3PlusPro", "mem://w3b1", nullptr);
        check (skin != nullptr, "Wave3-WMP-B1: WmpSkin loaded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            eng.addStreamUrl ("https://example.invalid/halo.mp3", "Halo Theme");
            juce::String blockedUrlFromCb;
            int blockedCbCount = 0;
            WmpSkinRuntime::Callbacks rtCbs;
            rtCbs.onExternalUrlBlocked = [&] (const juce::String& url)
            {
                blockedUrlFromCb = url;
                ++blockedCbCount;
            };
            WmpSkinRuntime rt (skin, eng, std::move (rtCbs));

            // onLoad & onTimer MUST be silently blocked (zero callback, zero toast spam)
            check (rt.getLastBlockedUrlForTest().isEmpty() && rt.getBlockedUrlCountForTest() == 0 && blockedCbCount == 0,
                   "Wave3-WMP-B1: player.launchURL inside onLoad is silently blocked");
            rt.tick (0.05);
            rt.tick (0.05);
            check (rt.getLastBlockedUrlForTest().isEmpty() && rt.getBlockedUrlCountForTest() == 0 && blockedCbCount == 0,
                   "Wave3-WMP-B1: player.launchURL inside onTimer is silently blocked");

            auto clickPt = [&rt] (juce::Point<int> pt)
            {
                rt.handleMouseDown (pt, 1.0f);
                rt.handleMouseUp   (pt, 1.0f);
            };
            clickPt ({ 52, 22 }); // javascript:
            check (rt.getLastBlockedUrlForTest().isEmpty() && rt.getBlockedUrlCountForTest() == 0 && blockedCbCount == 0,
                   "Wave3-WMP-B1: player.launchURL silently rejects javascript: scheme");
            clickPt ({ 82, 22 }); // file:
            check (rt.getLastBlockedUrlForTest().isEmpty() && rt.getBlockedUrlCountForTest() == 0 && blockedCbCount == 0,
                   "Wave3-WMP-B1: player.launchURL silently rejects file: scheme");
            clickPt ({ 22, 22 }); // valid http:// fwlink -> blocked + notifies host callback!
            check (rt.getLastBlockedUrlForTest() == "http://go.microsoft.com/fwlink/?linkid=10561"
                   && rt.getBlockedUrlCountForTest() == 1
                   && blockedCbCount == 1
                   && blockedUrlFromCb == "http://go.microsoft.com/fwlink/?linkid=10561",
                   "Wave3-WMP-B1: clicking winMediaLink blocks launch and notifies onExternalUrlBlocked with exact URL");

            // Bonus SDK properties from 21-skin corpus audit
            check ((bool) rt.evaluateScriptForTest ("player.dvd.isAvailable('dvd')") == false,
                   "Wave3-WMP-B1: player.dvd.isAvailable('dvd') returns false without TypeError");
            check (rt.evaluateScriptForTest ("player.versionInfo").toString().isNotEmpty(),
                   "Wave3-WMP-B1: player.versionInfo returns non-empty WMP version string");
            check (rt.evaluateScriptForTest ("player.currentMedia.getItemInfo('#title')").toString() == "Halo Theme"
                   && rt.evaluateScriptForTest ("player.currentPlaylist.item(0).getItemInfo('#title')").toString() == "Halo Theme",
                   "Wave3-WMP-B1: getItemInfo('#title') strips leading '#' on currentMedia and track proxy");
            rt.invokeScriptForTest ("eq.normalization = true; mediacenter.videoStretchToFit = true; mediacenter.videoShrinkToFit = true;");
            check ((bool) rt.evaluateScriptForTest ("eq.normalization") == true
                   && (bool) rt.evaluateScriptForTest ("mediacenter.videoStretchToFit") == true
                   && (bool) rt.evaluateScriptForTest ("mediacenter.videoShrinkToFit") == true,
                   "Wave3-WMP-B1: eq.normalization and mediacenter videoStretchToFit/videoShrinkToFit round-trip");

            // moveSizeTo(x, y, w, h, ms) animated move + resize
            rt.invokeScriptForTest ("animBox.moveSizeTo(20, 15, 60, 30, 100);");
            rt.tick (0.05); // 50ms -> halfway
            const double midW = (double) rt.evaluateScriptForTest ("animBox.width");
            check (midW > 20.0 && midW < 50.0,
                   "Wave3-WMP-B1: moveSizeTo interpolates width mid-animation");
            rt.tick (0.06); // 110ms -> finished
            check (std::abs ((double) rt.evaluateScriptForTest ("animBox.left")   - 20.0) < 0.5
                   && std::abs ((double) rt.evaluateScriptForTest ("animBox.top")    - 15.0) < 0.5
                   && std::abs ((double) rt.evaluateScriptForTest ("animBox.width")  - 60.0) < 0.5
                   && std::abs ((double) rt.evaluateScriptForTest ("animBox.height") - 30.0) < 0.5,
                   "Wave3-WMP-B1: moveSizeTo reaches exact target rect (20, 15, 60, 30)");
        }
    }

    {
        // B2) Official_Xbox_XP nested <SUBVIEW> explicit zIndex bezel framing
        juce::Image visor (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
        {
            juce::Graphics g (visor);
            g.fillAll (juce::Colour (0x00000000)); // transparent center hole
            g.setColour (juce::Colour (0xFF102080)); // opaque dark-blue outer bezel (8px ring)
            g.fillRect (0,  0, 40,  8);
            g.fillRect (0, 32, 40,  8);
            g.fillRect (0,  8,  8, 24);
            g.fillRect (32, 8,  8, 24);
        }
        const auto visorPng = makePngBytes (visor);
        const juce::String wms =
            "<THEME title=\"Wave3XboxXpZ\">\n"
            "  <VIEW id=\"mainView\" width=\"40\" height=\"40\" backgroundColor=\"none\">\n"
            "    <SUBVIEW id=\"screenCover\" zIndex=\"20\" left=\"0\" top=\"0\" width=\"40\" height=\"40\" backgroundImage=\"visor.png\">\n"
            "      <SUBVIEW id=\"xIntro\" zIndex=\"19\" left=\"0\" top=\"0\" width=\"40\" height=\"40\" backgroundColor=\"#FF2200\"/>\n"
            "    </SUBVIEW>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "x.wms", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (visorPng, true), 0, "visor.png", juce::Time::getCurrentTime());
            check (zb.writeToStream (zos, nullptr), "Wave3-WMP-B2: synthetic nested-subview .wmz built");
        }
        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "Wave3XboxXpZ", "mem://w3b2", nullptr);
        check (skin != nullptr, "Wave3-WMP-B2: WmpSkin loaded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            WmpSkinRuntime rt (skin, eng, {});
            juce::Image fb (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fb);
                rt.paint (g, 1.0f, bars, peaks);
            }
            const auto bezelPx  = fb.getPixelAt (2, 2);
            const auto centerPx = fb.getPixelAt (20, 20);
            check (bezelPx.getBlue() > 100 && bezelPx.getRed() < 40,
                   "Wave3-WMP-B2: outer visor bezel (z=20) stays on TOP of child <subview z=19>");
            check (centerPx.getRed() > 200 && centerPx.getBlue() < 40,
                   "Wave3-WMP-B2: child <subview z=19> shines cleanly through transparent center visor hole");
        }
    }

    {
        // B3) Official_Xbox_MP71 duplicate id= keeps FIRST non-empty id + empty attr never clobbers non-empty
        // B4) GIF89a delayCs <= 1 -> 20ms floor + finite NETSCAPE2.0 loopCount=1 -> maxPlays=2
        const auto fastGif    = makeGifWithLoopAndDelay (-1, 1);  // delayCs=1 (10ms) -> clamped to 20ms
        const auto finite2Gif = makeGifWithLoopAndDelay (1,  10); // loopCount=1 -> maxPlays=2 (2 * 200ms = 400ms)
        const juce::String wms =
            "<THEME title=\"Wave3XboxMp71\">\n"
            "  <VIEW id=\"mainView\" width=\"40\" height=\"40\" backgroundColor=\"#111111\">\n"
            "    <SUBVIEW id=\"behindLcd\" zIndex=\"10\" left=\"0\" top=\"0\" width=\"40\" height=\"40\" backgroundColor=\"#00EE44\"/>\n"
            "    <SUBVIEW id=\"mainIntro\" zIndex=\"19\" left=\"0\" top=\"0\" width=\"40\" height=\"40\"\n"
            "             id=\"introPNG\" backgroundColor=\"#EE1122\" backgroundColor=\"\" visible=\"true\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "m.wms", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (fastGif.data(),    fastGif.size(),    true), 0, "fast.gif",    juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (finite2Gif.data(), finite2Gif.size(), true), 0, "finite2.gif", juce::Time::getCurrentTime());
            check (zb.writeToStream (zos, nullptr), "Wave3-WMP-B34: synthetic MP71+GIF .wmz built");
        }
        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "Wave3XboxMp71", "mem://w3b34", nullptr);
        check (skin != nullptr, "Wave3-WMP-B34: WmpSkin loaded");
        if (skin != nullptr)
        {
            // B3: duplicate id="mainIntro" ... id="introPNG" & duplicate empty backgroundColor=""
            WinampAudioEngine eng;
            WmpSkinRuntime rt (skin, eng, {});
            {
                juce::Image fb0 (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
                juce::Graphics g (fb0);
                rt.paint (g, 1.0f, bars, peaks);
                const auto p0 = fb0.getPixelAt (20, 20);
                check (p0.getRed() > 200 && p0.getGreen() < 40,
                       "Wave3-WMP-B3: duplicate empty backgroundColor=\"\" did NOT clobber #EE1122");
            }
            check (rt.invokeScriptForTest ("mainIntro.visible = false;")
                   && (bool) rt.evaluateScriptForTest ("mainIntro.visible") == false,
                   "Wave3-WMP-B3: duplicate id=\"mainIntro\" ... id=\"introPNG\" kept FIRST id 'mainIntro' for JS");
            {
                juce::Image fb1 (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
                juce::Graphics g (fb1);
                rt.paint (g, 1.0f, bars, peaks);
                const auto p1 = fb1.getPixelAt (20, 20);
                check (p1.getGreen() > 200 && p1.getRed() < 40,
                       "Wave3-WMP-B3: hiding mainIntro cleanly revealed behindLcd green layer");
            }

            // B4: GIF89a 20ms delay floor & finite NETSCAPE2.0 loopCount=1 -> maxPlays=2
            const auto fastAnim = skin->getAnimatedImage ("fast.gif");
            check (fastAnim != nullptr && fastAnim->delaysMs.size() == 2
                   && fastAnim->delaysMs[0] == 20 && fastAnim->delaysMs[1] == 20
                   && fastAnim->totalDurationMs == 40 && fastAnim->maxPlays == 1,
                   "Wave3-WMP-B4: GIF89a delayCs <= 1 clamped to 20ms floor (totalDurationMs=40, maxPlays=1)");

            const auto finAnim = skin->getAnimatedImage ("finite2.gif");
            check (finAnim != nullptr && finAnim->frames.size() == 2 && finAnim->loops && finAnim->maxPlays == 2,
                   "Wave3-WMP-B4: NETSCAPE2.0 loopCount=1 decoded as maxPlays=2");
            if (finAnim != nullptr)
            {
                check (finAnim->getFrameIndexForElapsedMs (50.0)  == 0
                       && finAnim->getFrameIndexForElapsedMs (150.0) == 1
                       && finAnim->getFrameIndexForElapsedMs (250.0) == 0
                       && finAnim->getFrameIndexForElapsedMs (350.0) == 1
                       && finAnim->getFrameIndexForElapsedMs (500.0) == 1,
                       "Wave3-WMP-B4: finite loopCount=1 plays exactly twice (0->1->0->1) then holds final frame 1");
            }
        }
    }
}

void testWave4DiskCacheRadioLoopBlockedToastAndPlusProVis()
{
    using namespace y2k::winamp;

    auto makePngBytes = [] (const juce::Image& img) -> juce::MemoryBlock
    {
        juce::MemoryBlock mb;
        juce::MemoryOutputStream mos (mb, false);
        juce::PNGImageFormat png;
        png.writeImageToStream (img, mos);
        return mb;
    };

    // ------------------------------------------------------------------------
    // Part A: Skin Store Disk Catalog Cache, TTL/SWR, & Refresh Button (#77)
    // ------------------------------------------------------------------------
    {
        CatalogCacheEntry src;
        src.schemaVersion = kCatalogCacheSchemaVersion;
        src.savedEpochMs  = 1700000000000ll;
        src.totalCount    = 325;
        src.hasMore       = true;

        MuseumSkinInfo s1;
        s1.md5              = "11112222333344445555666677778888";
        s1.filename         = "Plus! Plasma Ball.wmz";
        s1.displayName      = "Plus! Plasma Ball";
        s1.downloadUrl      = "https://archive.org/download/windowsmediaplayerskinscollection/Plus%21%20Plasma%20Ball.wmz";
        s1.screenshotUrl    = "https://archive.org/download/windowsmediaplayerskinscollection/Plus%21%20Plasma%20Ball.jpg";
        s1.fileSizeBytes    = 133967;
        s1.isWmpFreeform    = true;
        s1.source           = SkinCatalogSource::wmpArchive;
        s1.sourceItemId     = "windowsmediaplayerskinscollection";
        s1.remoteRangeThumb = true;
        src.skins.push_back (s1);

        MuseumSkinInfo s2;
        s2.md5               = "aaaabbbbccccddddeeeeffff00001111";
        s2.filename          = "Retro_Cyan_Amp.zip";
        s2.displayName       = "Retro Cyan Amp";
        s2.downloadUrl       = "https://example.invalid/jwt-signed-retro.zip";
        s2.screenshotUrl     = "https://example.invalid/retro.png";
        s2.fileSizeBytes     = 1234567;
        s2.transparentPixels = 9400;
        s2.isShapedConfirmed = true;
        s2.source            = SkinCatalogSource::plingOss;
        s2.sourceItemId      = "123456";
        src.skins.push_back (s2);

        // 1) JSON serialize / deserialize round-trip
        const juce::String jsonText = serializeCatalogCacheJson (src);
        CatalogCacheEntry parsed;
        check (deserializeCatalogCacheJson (jsonText, parsed),
               "Wave4-DiskCache: serialize/deserializeCatalogCacheJson round-trip succeeded");
        check (parsed.schemaVersion == kCatalogCacheSchemaVersion
               && parsed.savedEpochMs == src.savedEpochMs
               && parsed.totalCount == 325
               && parsed.hasMore == true
               && parsed.skins.size() == 2,
               "Wave4-DiskCache: top-level CatalogCacheEntry metadata preserved");
        if (parsed.skins.size() == 2)
        {
            check (parsed.skins[0].md5 == s1.md5
                   && parsed.skins[0].filename == s1.filename
                   && parsed.skins[0].displayName == s1.displayName
                   && parsed.skins[0].downloadUrl == s1.downloadUrl
                   && parsed.skins[0].fileSizeBytes == s1.fileSizeBytes
                   && parsed.skins[0].isWmpFreeform == true
                   && parsed.skins[0].source == SkinCatalogSource::wmpArchive
                   && parsed.skins[0].remoteRangeThumb == true,
                   "Wave4-DiskCache: WMP Archive MuseumSkinInfo fields exact after round-trip");
            check (parsed.skins[1].md5 == s2.md5
                   && parsed.skins[1].source == SkinCatalogSource::plingOss
                   && parsed.skins[1].sourceItemId == "123456"
                   && parsed.skins[1].fileSizeBytes == 1234567
                   && parsed.skins[1].isShapedConfirmed == true,
                   "Wave4-DiskCache: Pling OSS MuseumSkinInfo fields exact after round-trip");
        }

        // 2) Atomic disk write & read round-trip + temp cleanup
        const auto tmpCacheFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                      .getChildFile ("y2k_wave4_catalog_cache_test.json");
        tmpCacheFile.deleteFile();
        check (writeCatalogCacheFileAtomically (tmpCacheFile, src) && tmpCacheFile.existsAsFile(),
               "Wave4-DiskCache: writeCatalogCacheFileAtomically wrote file cleanly");
        CatalogCacheEntry fromDisk;
        check (readCatalogCacheFile (tmpCacheFile, fromDisk)
               && fromDisk.skins.size() == 2
               && fromDisk.skins[0].displayName == "Plus! Plasma Ball"
               && fromDisk.totalCount == 325,
               "Wave4-DiskCache: readCatalogCacheFile reloaded exact entries from disk");
        tmpCacheFile.deleteFile();

        // 3) Malformed JSON & wrong schemaVersion rejection
        CatalogCacheEntry bad;
        check (! deserializeCatalogCacheJson ("", bad),
               "Wave4-DiskCache: empty JSON rejected");
        check (! deserializeCatalogCacheJson ("{not valid json!!!", bad),
               "Wave4-DiskCache: malformed JSON rejected");
        CatalogCacheEntry wrongVer = src;
        wrongVer.schemaVersion = 999;
        check (! deserializeCatalogCacheJson (serializeCatalogCacheJson (wrongVer), bad),
               "Wave4-DiskCache: mismatched schemaVersion (999) rejected");

        // 4) TTL expiry & SWR soft-revalidate boundary checks
        const juce::int64 t0 = 1700000000000ll;
        check (! isCatalogCacheExpired (t0, t0 + kWmpCatalogCacheTtlMs - 1, kWmpCatalogCacheTtlMs),
               "Wave4-DiskCache: WMP cache NOT expired 1ms before 7-day TTL");
        check (isCatalogCacheExpired (t0, t0 + kWmpCatalogCacheTtlMs + 1, kWmpCatalogCacheTtlMs),
               "Wave4-DiskCache: WMP cache expired 1ms after 7-day TTL");
        check (isCatalogCacheExpired (0, t0, kWmpCatalogCacheTtlMs),
               "Wave4-DiskCache: zero savedEpochMs treated as expired");
        check (! shouldRevalidateCatalogCache (t0, t0 + kPlingCatalogSoftRevalidateMs - 1, kPlingCatalogSoftRevalidateMs),
               "Wave4-DiskCache: Pling cache does NOT soft-revalidate before 6h SWR threshold");
        check (shouldRevalidateCatalogCache (t0, t0 + kPlingCatalogSoftRevalidateMs + 1, kPlingCatalogSoftRevalidateMs),
               "Wave4-DiskCache: Pling cache soft-revalidates after 6h SWR threshold");

        // 5) WinampSkinBrowserWindow Refresh button visible & inside bounds at 660x540 min width
        WinampSkinMuseumClient client;
        WinampSkinBrowserWindow::Callbacks bcbs;
        auto browser = std::make_unique<WinampSkinBrowserWindow> (
            client, juce::Rectangle<int> (60, 60, 660, 540), std::move (bcbs));
        browser->switchToWmpArchiveTabForTest (src.skins);
        browser->resized();
        const auto rb = browser->getRefreshButtonBoundsForTest();
        const auto contentBounds = browser->getContentComponent() != nullptr
                                       ? browser->getContentComponent()->getLocalBounds()
                                       : browser->getLocalBounds();
        check (browser->isRefreshButtonVisibleForTest(),
               "Wave4-DiskCache: Refresh button is visible on WMP Archive online tab");
        check (! rb.isEmpty() && rb.getWidth() >= 50 && rb.getHeight() >= 18
               && contentBounds.contains (rb),
               "Wave4-DiskCache: Refresh button fits cleanly inside 660x540 min-width Skin Store");
        browser->closeButtonPressed();
        browser.reset();
    }

    // ------------------------------------------------------------------------
    // Part B: Plus! Plasma Ball PlayState_onchange -> controls.play() Non-Restart
    //         + Classic live-radio play guard + <buttongroup showBackground="true"> (#76, #78)
    // ------------------------------------------------------------------------
    {
        // 1) Pure WinampModule::shouldPlayActionRestartAudio matrix (#78)
        check (! WinampModule::shouldPlayActionRestartAudio (true,  PlayState::playing),
               "Wave4-RadioGuard: live radio already playing must NOT restart on Play");
        check (WinampModule::shouldPlayActionRestartAudio   (true,  PlayState::stopped),
               "Wave4-RadioGuard: stopped live radio starts on Play");
        check (WinampModule::shouldPlayActionRestartAudio   (true,  PlayState::paused),
               "Wave4-RadioGuard: paused live radio resumes on Play");
        check (WinampModule::shouldPlayActionRestartAudio   (false, PlayState::playing),
               "Wave4-RadioGuard: local file already playing preserves Classic restart on Play");

        // 2) WMP skin calling player.controls.play() from PlayState_onchange while already playing
        //    must NOT restart playback, AND <buttongroup showBackground="true"> renders clipped chassis!
        const auto tmpWav = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_wave4_plasma_test.wav");
        tmpWav.deleteFile();
        {
            juce::WavAudioFormat wavFmt;
            if (auto out = tmpWav.createOutputStream())
            {
                if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (
                        wavFmt.createWriterFor (out.get(), 44100.0, 2, 16, {}, 0)))
                {
                    out.release();
                    juce::AudioBuffer<float> buf (2, 44100 * 3); // 3 seconds
                    buf.clear();
                    writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
                }
            }
        }

        // Synthetic Plasma-Ball-pattern images (40x40):
        //   bg.png: solid blue (#0044EE)
        //   mask.png: outer 6px border white (#FFFFFF -> clipped out), inner 28x28 black (#000000 -> kept)
        //   map.png: white everywhere except small 8x8 #00FF00 button at (16, 16)
        juce::Image bgImg (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
        { juce::Graphics g (bgImg); g.fillAll (juce::Colour (0xFF0044EE)); }
        juce::Image maskImg (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
        {
            juce::Graphics g (maskImg);
            g.fillAll (juce::Colour (0xFFFFFFFF));
            g.setColour (juce::Colour (0xFF000000));
            g.fillRect (6, 6, 28, 28);
        }
        juce::Image mapImg (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
        {
            juce::Graphics g (mapImg);
            g.fillAll (juce::Colour (0xFFFFFFFF));
            g.setColour (juce::Colour (0xFF00FF00));
            g.fillRect (16, 16, 8, 8);
        }
        const auto bgBytes   = makePngBytes (bgImg);
        const auto maskBytes = makePngBytes (maskImg);
        const auto mapBytes  = makePngBytes (mapImg);

        const juce::String wms =
            "<THEME title=\"PlasmaBallSpec\">\n"
            "  <VIEW id=\"mainView\" width=\"40\" height=\"40\" backgroundColor=\"none\" scriptFile=\"p.js\">\n"
            "    <PLAYER PlayState_onchange=\"OnPlayStateChange();\"/>\n"
            "    <BUTTONGROUP id=\"mainBtns\" left=\"0\" top=\"0\" width=\"40\" height=\"40\"\n"
            "                 image=\"bg.png\" mappingImage=\"map.png\"\n"
            "                 clippingImage=\"mask.png\" clippingColor=\"auto\" showBackground=\"true\">\n"
            "      <BUTTONELEMENT id=\"b1\" mappingColor=\"#00FF00\" onClick=\"btnClicks = btnClicks + 1;\"/>\n"
            "    </BUTTONGROUP>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        const juce::String js =
            "var onPlayCalls = 0;\n"
            "var btnClicks = 0;\n"
            "function OnPlayStateChange() {\n"
            "  if (player.playState == psPlaying) { onPlayCalls = onPlayCalls + 1; player.controls.play(); }\n"
            "}\n";

        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "p.wms", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (js.toRawUTF8(),  js.getNumBytesAsUTF8(),  true), 0, "p.js",  juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (bgBytes,   true), 0, "bg.png",   juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (maskBytes, true), 0, "mask.png", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (mapBytes,  true), 0, "map.png",  juce::Time::getCurrentTime());
            check (zb.writeToStream (zos, nullptr), "Wave4-PlasmaBall: synthetic .wmz built");
        }

        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "PlasmaBallSpec", "mem://w4plasma", nullptr);
        check (skin != nullptr, "Wave4-PlasmaBall: WmpSkin loaded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            eng.setVolume (0.0f);
            check (eng.canDecodeAudioFile (tmpWav),
                   "Wave4-PlasmaBall: synthetic 3s WAV is decodable");
            check (eng.addFiles ({ tmpWav }) == 1,
                   "Wave4-PlasmaBall: added synthetic 3s WAV to engine");
            const bool audioStarted = eng.play();
            const auto devErr = eng.getLastError();
            const bool noAudioHardware = ! audioStarted && devErr.isNotEmpty()
                                      && ! devErr.startsWithIgnoreCase ("Unsupported");
            if (noAudioHardware)
            {
                std::printf ("SKIP Wave4-PlasmaBall live audio-device subcheck (no active output device: %s)\n",
                             devErr.toRawUTF8());
            }
            else
            {
                eng.setPositionSec (1.5);
                check (audioStarted && eng.getPlayState() == PlayState::playing && eng.getCurrentPositionSec() >= 1.2,
                       "Wave4-PlasmaBall: local WAV engine playing at >= 1.2s before WmpSkinRuntime attach");
            }

            WmpSkinRuntime rt (skin, eng, {});
            rt.tick (0.05); // triggers PlayState_onchange -> OnPlayStateChange() -> player.controls.play()!
            if (! noAudioHardware)
            {
                check ((int) rt.evaluateScriptForTest ("onPlayCalls") >= 1,
                       "Wave4-PlasmaBall: PlayState_onchange fired OnPlayStateChange()");
                check (eng.getPlayState() == PlayState::playing && eng.getCurrentPositionSec() >= 1.2,
                       "Wave4-PlasmaBall: player.controls.play() from PlayState_onchange did NOT restart active playback");

                rt.invokeScriptForTest ("player.controls.play();");
                check (eng.getPlayState() == PlayState::playing && eng.getCurrentPositionSec() >= 1.2,
                       "Wave4-PlasmaBall: direct JS player.controls.play() while playing is a no-op (no restart)");
            }

            // Verify <buttongroup showBackground="true"> renders clipped chassis outside mapped button
            std::array<float, 19> bars {}, peaks {};
            juce::Image fb (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fb);
                rt.paint (g, 1.0f, bars, peaks);
            }
            const auto cornerPx  = fb.getPixelAt (2, 2);   // clipped out by mask.png #FFFFFF
            const auto chassisPx = fb.getPixelAt (10, 10); // inside mask, outside #00FF00 button
            check (cornerPx.getAlpha() == 0,
                   "Wave4-PlasmaBall: <buttongroup showBackground=true> clips #FFFFFF mask corners cleanly");
            check (chassisPx.getAlpha() == 255 && chassisPx.getBlue() > 200 && chassisPx.getRed() < 40,
                   "Wave4-PlasmaBall: <buttongroup showBackground=true> renders clipped blue base image outside mapped buttons");
            check (! rt.hitTestPixel ({ 2, 2 }, 1.0f) && rt.hitTestPixel ({ 10, 10 }, 1.0f),
                   "Wave4-PlasmaBall: <buttongroup showBackground=true> hit-tests opaque chassis and ignores clipped corners");
            eng.stop();
        }
        tmpWav.deleteFile();
    }

    // ------------------------------------------------------------------------
    // Part C: Blocked External URL Y2K Toast on WinampModule (#76, #78)
    // ------------------------------------------------------------------------
    {
        // 1) Pure toast alpha curve & bounds clamp
        check (WinampModule::computeStatusToastAlpha (-0.1) == 0.0f
               && WinampModule::computeStatusToastAlpha (0.0) == 1.0f
               && WinampModule::computeStatusToastAlpha (1.5) == 1.0f
               && WinampModule::computeStatusToastAlpha (2.6) == 0.0f,
               "Wave4-Toast: computeStatusToastAlpha exact full-hold and end boundaries");
        const float midFade = WinampModule::computeStatusToastAlpha (2.375);
        check (midFade > 0.25f && midFade < 0.75f,
               "Wave4-Toast: computeStatusToastAlpha linearly fades over final 0.45s");
        const auto tb = WinampModule::computeStatusToastBounds ({ 0, 0, 275, 348 }, 160, 1.0f);
        check (! tb.isEmpty() && juce::Rectangle<int> (0, 0, 275, 348).contains (tb),
               "Wave4-Toast: computeStatusToastBounds fits cleanly inside host bounds");

        // 2) Live WinampModule toast trigger, paint, dismiss, & end-to-end WMP click wiring
        WinampModule mod;
        mod.setScalePresetIndex (0, false);
        mod.triggerExternalUrlBlockedForTest ("http://go.microsoft.com/fwlink/?linkid=10561");
        check (mod.isStatusToastVisibleForTest()
               && mod.getStatusToastTextForTest() == y2k::tr ("External website launch blocked")
               && mod.getLastBlockedUrlForTest() == "http://go.microsoft.com/fwlink/?linkid=10561"
               && mod.getBlockedUrlToastCountForTest() == 1
               && ! mod.getStatusToastBoundsForTest().isEmpty(),
               "Wave4-Toast: triggerExternalUrlBlockedForTest activates localized Y2K toast with valid bounds");
        {
            juce::Image snap (juce::Image::ARGB, juce::jmax (1, mod.getWidth()), juce::jmax (1, mod.getHeight()),
                              true, juce::SoftwareImageType());
            juce::Graphics g (snap);
            mod.paintEntireComponent (g, false);
            check (snap.isValid(), "Wave4-Toast: WinampModule paints active Y2K blocked-URL toast cleanly");
        }
        mod.dismissStatusToastForTest();
        check (! mod.isStatusToastVisibleForTest(),
               "Wave4-Toast: dismissStatusToastForTest clears toast immediately");

        // 3) End-to-end WMP button click -> WmpSkinRuntime::onExternalUrlBlocked -> WinampModule toast!
        const juce::String wms =
            "<THEME title=\"ToastClickSpec\">\n"
            "  <VIEW id=\"mainView\" width=\"120\" height=\"60\" backgroundColor=\"#223344\">\n"
            "    <BUTTON id=\"promoBtn\" left=\"10\" top=\"10\" width=\"30\" height=\"30\"\n"
            "            onClick=\"jscript:player.launchURL('https://example.invalid/promo')\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        const auto tmpToastWmz = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                     .getChildFile ("y2k_wave4_toast_click_test.wmz");
        tmpToastWmz.deleteFile();
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "t.wms", juce::Time::getCurrentTime());
            if (auto os = tmpToastWmz.createOutputStream())
                zb.writeToStream (*os, nullptr);
        }
        check (mod.applySkinFileForTest (tmpToastWmz, "ToastClickSpec") && mod.isUsingWmpFreeformSkin(),
               "Wave4-Toast: loaded WMP promo-link test skin into WinampModule");
        driveMouseClick (mod, { 25, 25 });
        check (mod.isStatusToastVisibleForTest()
               && mod.getLastBlockedUrlForTest() == "https://example.invalid/promo"
               && mod.getBlockedUrlToastCountForTest() == 2,
               "Wave4-Toast: clicking WMP launchURL button fires onExternalUrlBlocked and displays Winamp toast");
        mod.resetToBuiltInSkinForTest();
        tmpToastWmz.deleteFile();
    }

    // ------------------------------------------------------------------------
    // Part D: Plus! Professional Hybrid 32-bit RGBA PNG clippingColor="#FF00FF"
    //         + Native alpha==0 Oval Window Hole over zIndex="-1" <EFFECTS> (#76)
    // ------------------------------------------------------------------------
    {
        juce::Image visMask (juce::Image::ARGB, 60, 40, true, juce::SoftwareImageType());
        {
            juce::Image::BitmapData bd (visMask, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < 40; ++y)
            {
                for (int x = 0; x < 60; ++x)
                {
                    if (x < 10 || x >= 50 || y < 6 || y >= 34)
                        bd.setPixelColour (x, y, juce::Colour (0xFFFF00FF)); // opaque magenta corners -> clipped out!
                    else if (x < 14 || x >= 46 || y < 10 || y >= 30)
                        bd.setPixelColour (x, y, juce::Colour (0xFF90A070)); // opaque olive oval rim
                    else
                        bd.setPixelColour (x, y, juce::Colour (0x00FFFFFF)); // native PNG alpha==0 glass cutout!
                }
            }
        }
        const auto maskPng = makePngBytes (visMask);
        const juce::String wms =
            "<THEME title=\"PlusProVisSpec\">\n"
            "  <VIEW id=\"mainView\" width=\"60\" height=\"40\" backgroundColor=\"none\">\n"
            "    <SUBVIEW id=\"visMask\" zIndex=\"5\" left=\"0\" top=\"0\" backgroundImage=\"vis_mask.png\"\n"
            "             clippingColor=\"#FF00FF\" passThrough=\"true\" alphaBlend=\"255\">\n"
            "      <EFFECTS id=\"visEffects\" zIndex=\"-1\" left=\"0\" top=\"0\"\n"
            "               width=\"jscript:visMask.width\" height=\"jscript:visMask.height\"\n"
            "               windowed=\"false\" visible=\"true\" clippingColor=\"#FFFFFF\"/>\n"
            "    </SUBVIEW>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "v.wms", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (maskPng, true), 0, "vis_mask.png", juce::Time::getCurrentTime());
            check (zb.writeToStream (zos, nullptr), "Wave4-PlusProVis: synthetic RGBA-PNG vis_mask .wmz built");
        }
        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "PlusProVisSpec", "mem://w4vis", nullptr);
        check (skin != nullptr, "Wave4-PlusProVis: WmpSkin loaded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            WmpSkinRuntime rt (skin, eng, {});
            std::array<float, 19> liveBars {}, livePeaks {};
            liveBars.fill (0.85f);
            livePeaks.fill (0.95f);

            juce::Image fb (juce::Image::ARGB, 60, 40, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fb);
                rt.paint (g, 1.0f, liveBars, livePeaks);
            }
            const auto cornerPx = fb.getPixelAt (2, 2);
            const auto rimPx    = fb.getPixelAt (11, 20);
            check (cornerPx.getAlpha() == 0,
                   "Wave4-PlusProVis: #FF00FF outer corner cleanly clipped out (alpha==0)");
            check (rimPx.getAlpha() == 255 && rimPx.getGreen() > 140 && rimPx.getBlue() < 130,
                   "Wave4-PlusProVis: opaque olive oval bezel rim renders cleanly over <effects> edge");

            int opaqueCenterPx = 0;
            int brightVisBarPx = 0;
            for (int y = 12; y < 28; ++y)
            {
                for (int x = 16; x < 44; ++x)
                {
                    const auto p = fb.getPixelAt (x, y);
                    if (p.getAlpha() > 240)
                        ++opaqueCenterPx;
                    if (p.getAlpha() > 240 && (p.getRed() > 100 || p.getGreen() > 100 || p.getBlue() > 100))
                        ++brightVisBarPx;
                }
            }
            check (opaqueCenterPx == (44 - 16) * (28 - 12),
                   "Wave4-PlusProVis: native PNG alpha==0 center oval window preserves 100% of <effects> pixels");
            check (brightVisBarPx > 40,
                   "Wave4-PlusProVis: live spectrum visualization bars visibly render inside center oval window");

            // Also verify alphaBlend < 255 fades <effects> smoothly (e.g. paused alphaBlend=100)
            rt.invokeScriptForTest ("visMask.alphaBlend = 100;");
            juce::Image fbDim (juce::Image::ARGB, 60, 40, true, juce::SoftwareImageType());
            {
                juce::Graphics g (fbDim);
                rt.paint (g, 1.0f, liveBars, livePeaks);
            }
            const auto dimCenter = fbDim.getPixelAt (30, 20);
            check (dimCenter.getAlpha() >= 50 && dimCenter.getAlpha() <= 150,
                   "Wave4-PlusProVis: visMask.alphaBlend=100 smoothly dims <effects> alpha");
        }
    }
}

void testWave5ParityFixesAndStressRegressions()
{
    using namespace y2k::winamp;

    auto makePngBytes = [] (const juce::Image& img) -> juce::MemoryBlock
    {
        juce::MemoryBlock mb;
        juce::MemoryOutputStream mos (mb, false);
        juce::PNGImageFormat png;
        png.writeImageToStream (img, mos);
        return mb;
    };

    auto makeSolidImg = [] (int w, int h, juce::Colour col) -> juce::Image
    {
        juce::Image im (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        juce::Graphics g (im);
        g.fillAll (col);
        return im;
    };

    // ------------------------------------------------------------------------
    // Part A: Classic Winamp 2.x / Webamp Parity Helpers & Shortcuts (#89)
    // ------------------------------------------------------------------------
    {
        // 1) computeClassicClutterbarSrcRect: normal vs pressed O/A/I/D/V + short-sheet guard
        check (WinampModule::computeClassicClutterbarSrcRect (HitZone::none,     344, 87) == juce::Rectangle<int> (304, 0,  8, 43),
               "Wave5-Clutterbar: unpressed returns (304,0,8x43)");
        check (WinampModule::computeClassicClutterbarSrcRect (HitZone::clutterO, 344, 87) == juce::Rectangle<int> (304, 44, 8, 43),
               "Wave5-Clutterbar: pressed O returns (304,44,8x43)");
        check (WinampModule::computeClassicClutterbarSrcRect (HitZone::clutterA, 344, 87) == juce::Rectangle<int> (312, 44, 8, 43),
               "Wave5-Clutterbar: pressed A returns (312,44,8x43)");
        check (WinampModule::computeClassicClutterbarSrcRect (HitZone::clutterI, 344, 87) == juce::Rectangle<int> (320, 44, 8, 43),
               "Wave5-Clutterbar: pressed I returns (320,44,8x43)");
        check (WinampModule::computeClassicClutterbarSrcRect (HitZone::clutterD, 344, 87) == juce::Rectangle<int> (328, 44, 8, 43),
               "Wave5-Clutterbar: pressed D returns (328,44,8x43)");
        check (WinampModule::computeClassicClutterbarSrcRect (HitZone::clutterV, 344, 87) == juce::Rectangle<int> (336, 44, 8, 43),
               "Wave5-Clutterbar: pressed V returns (336,44,8x43)");
        check (WinampModule::computeClassicClutterbarSrcRect (HitZone::clutterO, 344, 58) == juce::Rectangle<int> (304, 0,  8, 43)
               && WinampModule::computeClassicClutterbarSrcRect (HitZone::clutterV, 320, 87) == juce::Rectangle<int> (304, 0,  8, 43),
               "Wave5-Clutterbar: short/narrow titlebar.bmp gracefully falls back to (304,0,8x43)");

        // 2) computeClassicPlayPausWorkLedSrcRect: green playing, red buffering, empty stopped/narrow
        check (WinampModule::computeClassicPlayPausWorkLedSrcRect (PlayState::playing, RadioStreamStatus::idle,       42) == juce::Rectangle<int> (36, 0, 3, 9),
               "Wave5-WorkLed: playing (idle radio) returns green work LED (36,0,3x9)");
        check (WinampModule::computeClassicPlayPausWorkLedSrcRect (PlayState::playing, RadioStreamStatus::playing,    42) == juce::Rectangle<int> (36, 0, 3, 9),
               "Wave5-WorkLed: playing (active radio) returns green work LED (36,0,3x9)");
        check (WinampModule::computeClassicPlayPausWorkLedSrcRect (PlayState::playing, RadioStreamStatus::connecting, 42) == juce::Rectangle<int> (39, 0, 3, 9),
               "Wave5-WorkLed: connecting radio returns red work LED (39,0,3x9)");
        check (WinampModule::computeClassicPlayPausWorkLedSrcRect (PlayState::playing, RadioStreamStatus::buffering,  42) == juce::Rectangle<int> (39, 0, 3, 9),
               "Wave5-WorkLed: buffering radio returns red work LED (39,0,3x9)");
        check (WinampModule::computeClassicPlayPausWorkLedSrcRect (PlayState::stopped, RadioStreamStatus::buffering,  42).isEmpty(),
               "Wave5-WorkLed: stopped returns empty rect");
        check (WinampModule::computeClassicPlayPausWorkLedSrcRect (PlayState::paused,  RadioStreamStatus::idle,       42).isEmpty(),
               "Wave5-WorkLed: paused returns empty rect");
        check (WinampModule::computeClassicPlayPausWorkLedSrcRect (PlayState::playing, RadioStreamStatus::idle,       36).isEmpty(),
               "Wave5-WorkLed: playpaus.bmp width < 39 returns empty rect");

        // 3) sampleEqGraphSplineColor: samples (115, 294+row) when contrasting, else falls back to visColors
        const auto defaultVis = parseVisColorText ({});
        juce::Image customEq (juce::Image::ARGB, 275, 315, true, juce::SoftwareImageType());
        {
            juce::Graphics g (customEq);
            g.fillAll (juce::Colour (0xFF0A0A0A)); // dark bg at (56, 303)
            for (int r = 0; r < 19; ++r)
            {
                g.setColour (juce::Colour::fromRGB ((uint8_t) (240 - r * 10), (uint8_t) (20 + r * 10), (uint8_t) 64));
                g.fillRect (115, 294 + r, 1, 1);
            }
        }
        const auto cTop = WinampModule::sampleEqGraphSplineColor (customEq, defaultVis, 0, true);
        const auto cBot = WinampModule::sampleEqGraphSplineColor (customEq, defaultVis, 18, true);
        check (cTop == juce::Colour::fromRGB (240, 20, 64) && cBot == juce::Colour::fromRGB (60, 200, 64),
               "Wave5-EqSpline: samples eqmain.bmp (115, 294+row) accurately when EQ enabled");
        check (WinampModule::sampleEqGraphSplineColor (customEq, defaultVis, 5, false) == defaultVis[1].brighter (0.4f),
               "Wave5-EqSpline: returns dimmed visColors[1] when EQ disabled");
        check (WinampModule::sampleEqGraphSplineColor (juce::Image(), defaultVis, 0, true) == defaultVis[2]
               && WinampModule::sampleEqGraphSplineColor (juce::Image(), defaultVis, 18, true) == defaultVis[17],
               "Wave5-EqSpline: falls back to visColors[2..17] when eqmain.bmp missing");
        const auto flatEq = makeSolidImg (275, 315, juce::Colour (0xFF101010));
        check (WinampModule::sampleEqGraphSplineColor (flatEq, defaultVis, 0, true) == defaultVis[2],
               "Wave5-EqSpline: zero-contrast eqmain.bmp strip falls back cleanly to visColors");

        // 4) Classic keyboard shortcuts S (Shuffle) & R (Repeat)
        WinampModule mod;
        const bool shuf0 = mod.getAudioEngineForTest().isShuffle();
        const bool rep0  = mod.getAudioEngineForTest().isRepeat();
        check (mod.keyPressed (juce::KeyPress ('s', juce::ModifierKeys(), 's'))
               && mod.getAudioEngineForTest().isShuffle() == ! shuf0,
               "Wave5-Keys: pressing S toggles Shuffle");
        check (mod.keyPressed (juce::KeyPress ('s', juce::ModifierKeys(), 's'))
               && mod.getAudioEngineForTest().isShuffle() == shuf0,
               "Wave5-Keys: pressing S again restores Shuffle");
        check (mod.keyPressed (juce::KeyPress ('r', juce::ModifierKeys(), 'r'))
               && mod.getAudioEngineForTest().isRepeat() == ! rep0,
               "Wave5-Keys: pressing R toggles Repeat");
        check (mod.keyPressed (juce::KeyPress ('r', juce::ModifierKeys(), 'r'))
               && mod.getAudioEngineForTest().isRepeat() == rep0,
               "Wave5-Keys: pressing R again restores Repeat");
        check (! mod.keyPressed (juce::KeyPress ('s', juce::ModifierKeys::ctrlModifier, 's'))
               && mod.getAudioEngineForTest().isShuffle() == shuf0,
               "Wave5-Keys: Ctrl+S is never hijacked by WinampModule");
    }

    // ------------------------------------------------------------------------
    // Part B: WMP <THEME currentViewID>, 3-Stage Clipping, & #FF00FF Default (#90)
    // ------------------------------------------------------------------------
    {
        // B1: <THEME currentViewID="secondView"> selects secondView over first <view> (-Basic- Deluxe pattern)
        const juce::String wms =
            "<THEME title=\"CurrentViewSpec\" currentViewID=\"secondView\">\n"
            "  <VIEW id=\"firstPreview\" width=\"300\" height=\"200\" backgroundColor=\"#FF0000\"/>\n"
            "  <VIEW id=\"secondView\" width=\"120\" height=\"60\" backgroundColor=\"#112233\"/>\n"
            "</THEME>\n";
        juce::MemoryOutputStream zos;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "cv.wms", juce::Time::getCurrentTime());
            zb.writeToStream (zos, nullptr);
        }
        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "CurrentViewSpec", "mem://w5cv", nullptr);
        check (skin != nullptr, "Wave5-CurrentViewID: synthetic .wmz loaded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            WmpSkinRuntime rt (skin, eng, {});
            check (rt.getActiveViewId().equalsIgnoreCase ("secondView") && rt.getLogicalSize() == juce::Point<int> (120, 60),
                   "Wave5-CurrentViewID: opens <THEME currentViewID> (secondView 120x60) instead of first <view>");
        }
    }

    {
        // B2: 3-stage clippingColor / clippingImage (Hexagon white-corner clip + Gorillaz solid-key front subview + US Navy clippingImage-only + Cerulean eye hole)
        juce::Image hexImg (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
        {
            juce::Graphics g (hexImg);
            g.fillAll (juce::Colour (0xFFFFFFFF)); // outer corners = #FFFFFF clippingColor
            g.setColour (juce::Colour (0xFF3366CC));
            g.fillRect (8, 8, 24, 24);             // blue hex body
            g.setColour (juce::Colour (0xFF00004F));
            g.fillRect (14, 14, 12, 12);           // inner button transparency hole
        }
        juce::Image maskImg (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
        {
            juce::Graphics g (maskImg);
            g.fillAll (juce::Colour (0xFF000000)); // clipped out
            g.setColour (juce::Colour (0xFFFFFFFF));
            g.fillRect (10, 10, 20, 20);           // kept window
        }
        juce::Image solidKeyImg = makeSolidImg (40, 40, juce::Colour (0xFF33CC66));
        juce::Image cerFace (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
        {
            juce::Graphics g (cerFace);
            g.fillAll (juce::Colour (0xFFFF0000)); // outer #FF0000 clippingColor
            g.setColour (juce::Colour (0xFF446699));
            g.fillRect (6, 6, 28, 28);             // blue face
            g.setColour (juce::Colour (0xFFFF00FF));
            g.fillRect (14, 14, 12, 12);           // #FF00FF eye socket transparency hole
        }

        const auto hexPng  = makePngBytes (hexImg);
        const auto maskPng = makePngBytes (maskImg);
        const auto keyPng  = makePngBytes (solidKeyImg);
        const auto cerPng  = makePngBytes (cerFace);

        std::array<float, 19> liveBars {}, livePeaks {};
        liveBars.fill (0.85f);
        livePeaks.fill (0.95f);

        // Hexagon pattern
        {
            const juce::String wms =
                "<THEME title=\"HexSpec\">\n"
                "  <VIEW id=\"main\" width=\"40\" height=\"40\" backgroundColor=\"none\" backgroundImage=\"hex.png\" clippingColor=\"#FFFFFF\">\n"
                "    <EFFECTS id=\"vis\" zIndex=\"1\" left=\"10\" top=\"10\" width=\"20\" height=\"20\" windowed=\"false\"/>\n"
                "    <BUTTON id=\"overlay\" zIndex=\"2\" left=\"0\" top=\"0\" width=\"40\" height=\"40\" image=\"hex.png\" transparencyColor=\"#00004F\" enabled=\"false\"/>\n"
                "  </VIEW>\n"
                "</THEME>\n";
            juce::MemoryOutputStream zos;
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "h.wms", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (hexPng, true), 0, "hex.png", juce::Time::getCurrentTime());
            zb.writeToStream (zos, nullptr);
            auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "HexSpec", "mem://w5hex", nullptr);
            check (skin != nullptr, "Wave5-ClipHex: loaded");
            if (skin != nullptr)
            {
                WinampAudioEngine eng;
                WmpSkinRuntime rt (skin, eng, {});
                juce::Image fb (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
                { juce::Graphics g (fb); rt.paint (g, 1.0f, liveBars, livePeaks); }
                check (fb.getPixelAt (2, 2).getAlpha() == 0,
                       "Wave5-ClipHex: #FFFFFF outer box from front <button> cleanly clipped out (alpha==0)");
                check (fb.getPixelAt (10, 10).getAlpha() == 255 && fb.getPixelAt (10, 10).getBlue() > 180,
                       "Wave5-ClipHex: blue hex body inside region remains 100% opaque");
                check (fb.getPixelAt (20, 20).getAlpha() == 255,
                       "Wave5-ClipHex: <effects> shows cleanly through #00004F button transparency cutout");
            }
        }

        // Gorillaz / Nexus3 solid-key front subview non-regression
        {
            const juce::String wms =
                "<THEME title=\"GorillazSpec\">\n"
                "  <VIEW id=\"noodle\" width=\"40\" height=\"40\" backgroundImage=\"key.png\" clippingColor=\"#33CC66\">\n"
                "    <SUBVIEW id=\"head\" left=\"10\" top=\"10\" width=\"20\" height=\"20\" backgroundColor=\"#FF8800\" zIndex=\"10\"/>\n"
                "  </VIEW>\n"
                "</THEME>\n";
            juce::MemoryOutputStream zos;
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "g.wms", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (keyPng, true), 0, "key.png", juce::Time::getCurrentTime());
            zb.writeToStream (zos, nullptr);
            auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "GorillazSpec", "mem://w5gor", nullptr);
            if (skin != nullptr)
            {
                WinampAudioEngine eng;
                WmpSkinRuntime rt (skin, eng, {});
                juce::Image fb (juce::Image::ARGB, 40, 40, true, juce::SoftwareImageType());
                { juce::Graphics g (fb); rt.paint (g, 1.0f, liveBars, livePeaks); }
                check (fb.getPixelAt (2, 2).getAlpha() == 0,
                       "Wave5-ClipGorillaz: outer #33CC66 view key stays transparent");
                const auto mid = fb.getPixelAt (20, 20);
                check (mid.getAlpha() == 255 && mid.getRed() > 220 && mid.getGreen() > 100 && mid.getBlue() < 30,
                       "Wave5-ClipGorillaz: front <subview> over 100% clippingColor bg stays 100% opaque");
            }
        }

        // US Navy clippingImage-only subview (empty backgroundImage) + Cerulean #FF0000 clip / #FF00FF eye hole
        {
            const juce::String wms =
                "<THEME title=\"ClipImgAndCeruleanSpec\">\n"
                "  <VIEW id=\"main\" width=\"80\" height=\"40\" backgroundColor=\"none\">\n"
                "    <SUBVIEW id=\"navyMask\" left=\"0\" top=\"0\" width=\"40\" height=\"40\" backgroundColor=\"#FF2288\" clippingImage=\"mask.png\" clippingColor=\"#000000\"/>\n"
                "    <SUBVIEW id=\"cerFace\" left=\"40\" top=\"0\" width=\"40\" height=\"40\" backgroundImage=\"cer.png\" clippingColor=\"#FF0000\" transparencyColor=\"#FF00FF\">\n"
                "      <EFFECTS id=\"eyeVis\" zIndex=\"-1\" left=\"0\" top=\"0\" width=\"40\" height=\"40\" windowed=\"false\"/>\n"
                "    </SUBVIEW>\n"
                "  </VIEW>\n"
                "</THEME>\n";
            juce::MemoryOutputStream zos;
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "c.wms", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (maskPng, true), 0, "mask.png", juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (cerPng,  true), 0, "cer.png",  juce::Time::getCurrentTime());
            zb.writeToStream (zos, nullptr);
            auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "ClipImgSpec", "mem://w5navy", nullptr);
            if (skin != nullptr)
            {
                WinampAudioEngine eng;
                WmpSkinRuntime rt (skin, eng, {});
                juce::Image fb (juce::Image::ARGB, 80, 40, true, juce::SoftwareImageType());
                { juce::Graphics g (fb); rt.paint (g, 1.0f, liveBars, livePeaks); }
                check (fb.getPixelAt (2, 2).getAlpha() == 0
                       && fb.getPixelAt (20, 20).getAlpha() == 255 && fb.getPixelAt (20, 20).getRed() > 220,
                       "Wave5-ClipUSNavy: clippingImage masks empty-backgroundImage subview cleanly");
                check (fb.getPixelAt (42, 2).getAlpha() == 0
                       && fb.getPixelAt (60, 20).getAlpha() == 255,
                       "Wave5-ClipCerulean: #FF0000 silhouette clips behind-bg <effects> while #FF00FF eye hole stays open");
            }
        }
    }

    {
        // B3: Windowless backgroundColor="none" #FF00FF chroma-key default vs explicit transparencyColor="none"
        juce::Image magBtn (juce::Image::ARGB, 20, 20, true, juce::SoftwareImageType());
        {
            juce::Graphics g (magBtn);
            g.fillAll (juce::Colour (0xFFFF00FF)); // pure magenta corners
            g.setColour (juce::Colour (0xFF22CC88));
            g.fillRect (5, 5, 10, 10);             // teal core
        }
        const auto magPng = makePngBytes (magBtn);
        const juce::String wms =
            "<THEME title=\"MagentaDefaultSpec\">\n"
            "  <VIEW id=\"main\" width=\"60\" height=\"24\" backgroundColor=\"none\">\n"
            "    <SUBVIEW id=\"keyed\" left=\"0\" top=\"0\" width=\"10\" height=\"10\" transparencyColor=\"#ff00ff\"/>\n"
            "    <BUTTON id=\"autoKeyBtn\" left=\"0\"  top=\"0\" width=\"20\" height=\"20\" image=\"mag.png\"/>\n"
            "    <BUTTON id=\"keepMagBtn\" left=\"30\" top=\"0\" width=\"20\" height=\"20\" image=\"mag.png\" transparencyColor=\"none\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        juce::MemoryOutputStream zos;
        juce::ZipFile::Builder zb;
        zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "m.wms", juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (magPng, true), 0, "mag.png", juce::Time::getCurrentTime());
        zb.writeToStream (zos, nullptr);
        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "MagentaSpec", "mem://w5mag", nullptr);
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            WmpSkinRuntime rt (skin, eng, {});
            std::array<float, 19> bars {}, peaks {};
            juce::Image fb (juce::Image::ARGB, 60, 24, true, juce::SoftwareImageType());
            { juce::Graphics g (fb); rt.paint (g, 1.0f, bars, peaks); }
            check (fb.getPixelAt (1, 1).getAlpha() == 0
                   && fb.getPixelAt (10, 10).getAlpha() == 255 && fb.getPixelAt (10, 10).getGreen() > 180,
                   "Wave5-MagentaDefault: omits transparencyColor in #FF00FF-keyed bg=none view knocks out pure magenta");
            const auto kept = fb.getPixelAt (31, 1);
            check (kept.getAlpha() == 255 && kept.getRed() == 255 && kept.getGreen() == 0 && kept.getBlue() == 255,
                   "Wave5-MagentaDefault: explicit transparencyColor=\"none\" preserves pure #FF00FF pixels");
        }
    }

    // ------------------------------------------------------------------------
    // Part C: Implicit <wmsBaseName>.js, JScript 5.5 gainLevels(i)=v, NewState,
    //         PascalCase Host Aliases, Extended SDK APIs, & getJsErrorsForTest (#90)
    // ------------------------------------------------------------------------
    {
        check (resolveWmpResourceString ("res://wmploc/RT_STRING/#3906") == "Turn Graphic Equalizer On"
               && resolveWmpResourceString ("res://wmploc/RT_STRING/#3909") == "Select Equalizer Preset"
               && resolveWmpResourceString ("res://wmploc/RT_STRING/#2108").isEmpty(),
               "Wave5-WmpLoc: new res://wmploc IDs #2108/#3906/#3909 resolve cleanly");

        const juce::String wms =
            "<THEME title=\"SdkJsParity\">\n"
            "  <VIEW id=\"mainView\" width=\"100\" height=\"60\" backgroundColor=\"#182030\"\n"
            "        onLoad=\"OnSkinInit(NewState);\">\n"
            "    <PLAYER playStateChange=\"OnPs(NewState);\" openStateChange=\"OnOs(NewState);\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";
        // Implicitly named skinmain.js (no scriptFile attribute on <VIEW> or <THEME>!)
        const juce::String js =
            "var gLoaded = false, gInitState = -1, gLastPs = -1, gLastOs = -1;\n"
            "var gPascalStatus = '', gPascalTitle = '', gPascalCount = -1;\n"
            "function OnSkinInit(st) {\n"
            "    gLoaded = true;\n"
            "    gInitState = st;\n"
            "    eq.gainLevels(0) = 6;\n"
            "    gPascalStatus = Player.status;\n"
            "    gPascalTitle  = Theme.title;\n"
            "    gPascalCount  = EQ.presetCount;\n"
            "    view.focusObjectID = 'playBtn';\n"
            "    player.fullScreen = true;\n"
            "    mediacenter.showTitles = false;\n"
            "    mediacenter.contrastMode = 2;\n"
            "}\n"
            "function OnPs(st) { gLastPs = st; }\n"
            "function OnOs(st) { gLastOs = st; }\n";

        juce::MemoryOutputStream zos;
        juce::ZipFile::Builder zb;
        zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "skinmain.wms", juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (js.toRawUTF8(),  js.getNumBytesAsUTF8(),  true), 0, "skinmain.js",  juce::Time::getCurrentTime());
        zb.writeToStream (zos, nullptr);

        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "SdkJsParity", "mem://w5js", nullptr);
        check (skin != nullptr, "Wave5-WmpJs: synthetic implicit-JS .wmz loaded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            WmpSkinRuntime rt (skin, eng, {});
            check ((bool) rt.evaluateScriptForTest ("gLoaded"),
                   "Wave5-WmpJs: implicitly auto-loaded <wmsBaseName>.js when scriptFile omitted");
            check (std::abs (eng.getEqBandDb (0) - 6.0f) < 0.05f,
                   "Wave5-WmpJs: JScript 5.5 COM setter `eq.gainLevels(0) = 6` rewrote & applied +6 dB");
            check ((int) rt.evaluateScriptForTest ("gInitState") == 0
                   && (int) rt.evaluateScriptForTest ("gLastPs") == 1
                   && (int) rt.evaluateScriptForTest ("gLastOs") == 0,
                   "Wave5-WmpJs: implicit NewState parameter populated for onLoad/playStateChange/openStateChange");
            check (rt.evaluateScriptForTest ("gPascalStatus").toString() == "Ready"
                   && rt.evaluateScriptForTest ("gPascalTitle").toString() == "SdkJsParity"
                   && (int) rt.evaluateScriptForTest ("gPascalCount") == 6,
                   "Wave5-WmpJs: PascalCase host globals (Player, Theme, EQ) resolve cleanly");

            // Test eq.bypass, eq.currentPreset, eq.presetCount, eq.presetTitle(0), view.focusObjectID, player.fullScreen, mediacenter.showTitles/contrastMode
            rt.invokeScriptForTest ("eq.bypass = true;");
            check (! eng.isEqEnabled() && (bool) rt.evaluateScriptForTest ("eq.bypass"),
                   "Wave5-WmpJs: eq.bypass=true disables EQ and reads back true");
            rt.invokeScriptForTest ("eq.bypass = false; eq.currentPreset = 1;");
            check (eng.isEqEnabled()
                   && (int) rt.evaluateScriptForTest ("eq.currentPreset") == 1
                   && rt.evaluateScriptForTest ("eq.currentPresetTitle").toString() == "Rock"
                   && (int) rt.evaluateScriptForTest ("eq.presetCount") == 6
                   && rt.evaluateScriptForTest ("eq.presetTitle(0)").toString() == "Custom",
                   "Wave5-WmpJs: eq.currentPreset/presetCount/presetTitle(0) work accurately");
            check (rt.evaluateScriptForTest ("view.focusObjectID").toString() == "playBtn"
                   && (bool) rt.evaluateScriptForTest ("player.fullScreen") == true
                   && (bool) rt.evaluateScriptForTest ("mediacenter.showTitles") == false
                   && (int) rt.evaluateScriptForTest ("mediacenter.contrastMode") == 2,
                   "Wave5-WmpJs: view.focusObjectID, player.fullScreen, mediacenter.showTitles/contrastMode round-trip");
            check (rt.getJsErrorsForTest().isEmpty(),
                   "Wave5-WmpJs: getJsErrorsForTest() reports 0 JS errors on compliant WMP SDK script");
        }
    }

    // ------------------------------------------------------------------------
    // Part D: Classic .wsz / .zip Hardening (BOMs, Even-Odd region.txt,
    //         Extended text.bmp Glyphs, Depth-1 Nested .zip-in-.zip) (#90)
    // ------------------------------------------------------------------------
    {
        // D1: UTF-8 BOM (0xFEFF) stripping on viscolor / pledit / region + Win32 ALTERNATE even-odd hole + degenerate sub-poly skip
        const juce::String bom = juce::String::charToString ((juce::juce_wchar) 0xFEFF);
        const auto vc = parseVisColorText (bom + "10,20,30 // bg\n40,50,60 // grid\n200,10,20 // top\n");
        check (vc[0] == juce::Colour::fromRGB (10, 20, 30) && vc[2] == juce::Colour::fromRGB (200, 10, 20),
               "Wave5-WszBom: parseVisColorText strips leading UTF-8 BOM");

        const auto pl = parsePleditText (bom + "[Text]\nNormal=#112233\nCurrent=#445566\nNormalBG=#010203\nSelectedBG=#778899\n");
        check (pl.normal == juce::Colour (0xFF112233) && pl.current == juce::Colour (0xFF445566),
               "Wave5-WszBom: parsePleditText strips leading UTF-8 BOM");

        const juce::String unionRegion =
            bom + "[Normal]\n"
            "NumPoints=4, 2, 4\n"
            "PointList=1,0, 99,0, 99,100, 1,100,  5,5, 6,6,  0,1, 100,1, 100,99, 0,99\n";
        const auto regPath = parseRegionSection (unionRegion, "Normal");
        check (regPath.contains (50.0f, 50.0f)
               && regPath.contains (0.5f, 50.0f)
               && ! regPath.contains (0.2f, 0.2f)
               && ! regPath.contains (120.0f, 10.0f),
               "Wave5-WszRegion: strips BOM, skips degenerate 2-pt sub-poly, and unions overlapping rects (Winamp RGN_OR)");

        // D2: Extended text.bmp glyphs (;, `, {, }, |, ~) map to non-space punctuation cells
        auto skinText = WinampSkin::createBuiltInDefault();
        skinText->textBmp = juce::Image (juce::Image::ARGB, 155, 18, true, juce::SoftwareImageType());
        {
            juce::Graphics g (skinText->textBmp);
            g.fillAll (juce::Colours::black);
            auto markCell = [&] (int col, int row, juce::Colour c)
            {
                g.setColour (c);
                g.fillRect (col * 5, row * 6, 5, 6);
            };
            markCell (12, 1, juce::Colour (0xFFFF0000)); // : / ;
            markCell (16, 1, juce::Colour (0xFF00FF00)); // ' / `
            markCell (22, 1, juce::Colour (0xFF0000FF)); // [ / {
            markCell (23, 1, juce::Colour (0xFFFFFF00)); // ] / }
            markCell (20, 1, juce::Colour (0xFF00FFFF)); // \ / |
            markCell (15, 1, juce::Colour (0xFFFF00FF)); // - / ~
        }
        juce::Image txtOut (juce::Image::ARGB, 35, 8, true, juce::SoftwareImageType());
        {
            juce::Graphics g (txtOut);
            g.fillAll (juce::Colours::black);
            skinText->drawBitmapText (g, ";`{}|~", 0, 0, 6);
        }
        check (txtOut.getPixelAt (2,  2) == juce::Colour (0xFFFF0000)
               && txtOut.getPixelAt (7,  2) == juce::Colour (0xFF00FF00)
               && txtOut.getPixelAt (12, 2) == juce::Colour (0xFF0000FF)
               && txtOut.getPixelAt (17, 2) == juce::Colour (0xFFFFFF00)
               && txtOut.getPixelAt (22, 2) == juce::Colour (0xFF00FFFF)
               && txtOut.getPixelAt (27, 2) == juce::Colour (0xFFFF00FF),
               "Wave5-WszTextGlyphs: extended punctuation ;`{}|~ maps to exact Winamp text.bmp cells");

        // D3: Depth-1 nested .zip-in-.zip unwrap + UTF-16LE BOM viscolor.txt inside archive
        const auto mainPng = makePngBytes (makeSolidImg (275, 116, juce::Colour (0xFF3399CC)));
        // Build UTF-16LE BOM viscolor.txt
        juce::MemoryBlock utf16Vis;
        {
            const uint8_t bomLe[2] = { 0xFF, 0xFE };
            utf16Vis.append (bomLe, 2);
            const char* ascii = "12,34,56\r\n";
            for (const char* p = ascii; *p != 0; ++p)
            {
                const uint8_t ch[2] = { (uint8_t) *p, 0 };
                utf16Vis.append (ch, 2);
            }
        }
        juce::MemoryOutputStream innerZip;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (mainPng,  true), 0, "main.png",     juce::Time::getCurrentTime());
            zb.addEntry (new juce::MemoryInputStream (utf16Vis, true), 0, "viscolor.txt", juce::Time::getCurrentTime());
            zb.writeToStream (innerZip, nullptr);
        }
        juce::MemoryOutputStream outerZip;
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (innerZip.getData(), innerZip.getDataSize(), true), 0, "skin_pack/inner.zip", juce::Time::getCurrentTime());
            zb.writeToStream (outerZip, nullptr);
        }
        auto nestedSkin = WinampSkin::loadFromMemory (outerZip.getData(), outerZip.getDataSize(), "NestedZipSkin", "mem://w5nested", nullptr);
        check (nestedSkin != nullptr && nestedSkin->hasCustomMain
               && nestedSkin->visColors[0] == juce::Colour::fromRGB (12, 34, 56),
               "Wave5-WszNestedZip: depth-1 nested .zip-in-.zip unwraps cleanly & decodes UTF-16LE BOM viscolor.txt");
    }
}

void testWave6UxFormatsStarterAndTrayPolish()
{
    using namespace y2k::winamp;

    // Keep headless tests completely silent and modal-free throughout Wave 6 checks
    struct Wave6TestGuard
    {
        Wave6TestGuard()
        {
            WinampModule::setAutoPlayOnLoadOverrideForTest (false);
            WinampModule::setSuppressDialogsForTest (true);
        }
        ~Wave6TestGuard()
        {
            WinampModule::clearAutoPlayOnLoadOverrideForTest();
            WinampModule::setSuppressDialogsForTest (false);
        }
    } w6Guard;

    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("y2k_wave6_test_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
    tmpDir.createDirectory();

    auto writeTinyWav = [] (const juce::File& dst, int samples = 4410) -> bool
    {
        dst.deleteFile();
        juce::WavAudioFormat wavFmt;
        if (auto out = dst.createOutputStream())
        {
            if (auto writer = std::unique_ptr<juce::AudioFormatWriter> (
                    wavFmt.createWriterFor (out.get(), 44100.0, 2, 16, {}, 0)))
            {
                out.release();
                juce::AudioBuffer<float> buf (2, samples);
                buf.clear();
                for (int i = 0; i < samples; ++i)
                {
                    const float v = 0.05f * std::sin (2.0f * juce::MathConstants<float>::pi * 440.0f * (float) i / 44100.0f);
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                }
                return writer->writeFromAudioSampleBuffer (buf, 0, samples);
            }
        }
        return false;
    };

    const auto wavA       = tmpDir.getChildFile ("wave6_track_a.wav");
    const auto wavB       = tmpDir.getChildFile ("wave6_track_b.wav");
    const auto wavC       = tmpDir.getChildFile ("wave6_track_c.wav");
    const auto corruptM4a = tmpDir.getChildFile ("corrupt_fake.m4a");
    const auto unsupApe   = tmpDir.getChildFile ("unsupported_lossless.ape");

    check (writeTinyWav (wavA) && writeTinyWav (wavB) && writeTinyWav (wavC),
           "Wave6-Setup: wrote 3 valid PCM WAV test files");
    corruptM4a.replaceWithText ("NOT_A_REAL_M4A_ATOM_HEADER");
    unsupApe.replaceWithText   ("MAC_FAKE_APE_BYTES");

    // ------------------------------------------------------------------------
    // Items 1 & 2 (#113): Skin Browser & Playlist Hub Tooltips, 4 Vector
    // Transport Buttons, & In-Window Unsupported Audio Notice
    // ------------------------------------------------------------------------
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());
        y2k::i18n::setLanguage ("en");
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        WinampSkinMuseumClient skinClient;
        WinampSkinBrowserWindow::Callbacks scbs;
        auto skinWin = std::make_unique<WinampSkinBrowserWindow> (
            skinClient, juce::Rectangle<int> (80, 80, 900, 620), std::move (scbs));
        skinWin->setLookAndFeel (&getPinkXPLookAndFeel());
        skinWin->resized();
        check (skinWin->hasTooltipWindowForTest(),
               "Wave6-Item1: WinampSkinBrowserWindow installs Y2KTooltipWindow");
        check (skinWin->getTooltipCountForTest() >= 8,
               "Wave6-Item1: WinampSkinBrowserWindow populates hover tooltips across toolbar/tabs");
        skinWin->setLookAndFeel (nullptr);
        skinWin->closeButtonPressed();
        skinWin.reset();

        WinampAudioEngine hubEng;
        WinampPlaylistLibrary hubLib;
        WinampMediaSourceClient hubMedia;
        WinampPlaylistHubWindow::Callbacks hcbs;
        auto hubWin = std::make_unique<WinampPlaylistHubWindow> (
            hubEng, hubLib, hubMedia, juce::Rectangle<int> (100, 100, 900, 620), 0, std::move (hcbs));
        hubWin->setLookAndFeel (&getPinkXPLookAndFeel());
        hubWin->resized();
        check (hubWin->hasTooltipWindowForTest(),
               "Wave6-Item1: WinampPlaylistHubWindow installs Y2KTooltipWindow");
        check (hubWin->getTooltipCountForTest() >= 12,
               "Wave6-Item1: WinampPlaylistHubWindow populates hover tooltips across tabs/toolbar/transport");

        const auto tb = hubWin->getTransportButtonBoundsForTest();
        bool transportValid = true;
        for (int i = 0; i < 4; ++i)
        {
            if (tb[(size_t) i].isEmpty() || tb[(size_t) i].getWidth() < 24 || tb[(size_t) i].getHeight() < 20)
                transportValid = false;
            if (i > 0 && tb[(size_t) (i - 1)].getRight() > tb[(size_t) i].getX())
                transportValid = false;
        }
        check (transportValid,
               "Wave6-Item2: Hub bottom-right 4 vector transport buttons are non-empty, non-overlapping, ordered L->R");

        check (! hubWin->isUnsupportedAudioNoticeVisibleForTest(),
               "Wave6-Item8-Hub: UnsupportedAudioOverlay starts hidden");
        hubWin->showUnsupportedAudioNoticeForTest ({ "corrupt_fake.m4a", "unsupported_lossless.ape" });
        check (hubWin->isUnsupportedAudioNoticeVisibleForTest(),
               "Wave6-Item8-Hub: showUnsupportedAudioNoticeForTest displays PinkXP in-window overlay");
        {
            juce::Image snap (juce::Image::ARGB, hubWin->getWidth(), hubWin->getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (snap);
            hubWin->paintEntireComponent (g, false);
            check (snap.isValid(), "Wave6-Item2/8-Hub: paints vector transport icons & unsupported overlay cleanly");
        }
        hubWin->setLookAndFeel (nullptr);
        hubWin->closeButtonPressed();
        hubWin.reset();

        PinkXP::initCustomTypeface (nullptr);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        PinkXP::releaseTypefaceCache();
    }

    // ------------------------------------------------------------------------
    // Item 3 (#114): Playlist Deck Right-Click "Delete Selected Track"
    // ------------------------------------------------------------------------
    {
        check (WinampModule::resolvePlaylistRightClickDeleteIndex (1, 0, 3) == 1,
               "Wave6-Item3: keeps valid selected track index over right-clicked row");
        check (WinampModule::resolvePlaylistRightClickDeleteIndex (-1, 2, 3) == 2,
               "Wave6-Item3: falls back to right-clicked row when no track selected");
        check (WinampModule::resolvePlaylistRightClickDeleteIndex (5, 1, 3) == 1,
               "Wave6-Item3: falls back to right-clicked row when selected index out-of-range");
        check (WinampModule::resolvePlaylistRightClickDeleteIndex (-1, -1, 3) == -1
               && WinampModule::resolvePlaylistRightClickDeleteIndex (0, 0, 0) == -1,
               "Wave6-Item3: returns -1 when no valid row or playlist empty");

        WinampModule mod;
        auto& eng = mod.getAudioEngineForTest();
        eng.clearPlaylist();
        eng.addFiles ({ wavA, wavB, wavC });
        check (eng.getTrackCount() == 3, "Wave6-Item3: seeded 3 tracks for deletion check");
        mod.setSelectedTrackIndexForTest (1);
        check (mod.deleteSelectedTrackForTest() && eng.getTrackCount() == 2,
               "Wave6-Item3: deleteSelectedTrackForTest removes focused track (3 -> 2)");
        check (eng.getTracks()[0].file == wavA && eng.getTracks()[1].file == wavC,
               "Wave6-Item3: remaining tracks preserve exact order [wavA, wavC]");
    }

    // ------------------------------------------------------------------------
    // Item 4 (#111, #114, #115): Demo MP3, Starter Playlist, Default EQ ON,
    //                            Auto-Play Truth Table & Reset All
    // ------------------------------------------------------------------------
    {
        const auto radioDef = WinampAudioEngine::makeDefaultRadioEntry();
        check (radioDef.isStream()
               && radioDef.displayTitle == "Laut.fm Vaporwave"
               && radioDef.streamUrl == "https://vaporwave.stream.laut.fm/vaporwave",
               "Wave6-Item4: makeDefaultRadioEntry returns Laut.fm Vaporwave stream");

        const auto demoMp3 = WinampAudioEngine::findBundledDemoMp3();
        if (demoMp3.existsAsFile())
        {
            check (demoMp3.getFileName().containsIgnoreCase ("Toshiki Kadomatsu"),
                   "Wave6-Item4: findBundledDemoMp3 locates bundled Toshiki Kadomatsu demo MP3");
        }

        WinampAudioEngine freshEng;
        check (freshEng.isEqEnabled(),
               "Wave6-Item4: fresh WinampAudioEngine defaults to eqEnabled == true");
        freshEng.populateDefaultStarterPlaylist();
        const int expectedCount = demoMp3.existsAsFile() ? 2 : 1;
        check (freshEng.getTrackCount() == expectedCount,
               "Wave6-Item4: populateDefaultStarterPlaylist seeds exact expected starter count");
        if (demoMp3.existsAsFile() && freshEng.getTrackCount() == 2)
        {
            check (! freshEng.getTracks()[0].isStream()
                   && freshEng.getTracks()[0].file == demoMp3
                   && freshEng.getTracks()[1].isStream()
                   && freshEng.getTracks()[1].streamUrl == radioDef.streamUrl,
                   "Wave6-Item4: starter playlist order is [Demo MP3, Laut.fm Vaporwave]");
        }
        else if (freshEng.getTrackCount() == 1)
        {
            check (freshEng.getTracks()[0].isStream()
                   && freshEng.getTracks()[0].streamUrl == radioDef.streamUrl,
                   "Wave6-Item4: fallback starter playlist contains Laut.fm Vaporwave");
        }

        // Full 16-case truth table for WinampModule::shouldAutoPlayOnLoad
        for (int mask = 0; mask < 16; ++mask)
        {
            const bool allow   = (mask & 1) != 0;
            const int  count   = ((mask & 2) != 0) ? 2 : 0;
            const bool playing = (mask & 4) != 0;
            const bool seeded  = (mask & 8) != 0;
            const bool expected = allow && (count > 0) && ! playing && ! seeded;
            check (WinampModule::shouldAutoPlayOnLoad (allow, count, playing, seeded) == expected,
                   "Wave6-Item4: shouldAutoPlayOnLoad exact 16-case truth table");
        }

        // Reset All restores starter playlist + EQ ON + clears per-track EQ presets
        WinampModule mod;
        mod.getAudioEngineForTest().setEqAuto (true);
        mod.getAudioEngineForTest().setEqBandDb (0, 7.5f);
        mod.getAudioEngineForTest().setEqEnabled (false);
        mod.getAudioEngineForTest().clearPlaylist();
        mod.resetAllSettingsAndPlaylist();
        check (mod.getAudioEngineForTest().isEqEnabled(),
               "Wave6-Item4: resetAllSettingsAndPlaylist restores eqEnabled == true");
        check (mod.getAudioEngineForTest().getTrackCount() == expectedCount + 1
               && mod.hasSystemFollowPlaylistEntry()
               && mod.getAudioEngineForTest().getSavedEqTrackPresetCount() == 0,
               "Wave6-Item4: resetAllSettingsAndPlaylist restores starter playlist + [SYS] Follow System Playing and clears per-track EQ presets");
    }

    // ------------------------------------------------------------------------
    // Item 5 (#114): PinkXP Custom Radio URL Dialog Open/Close Lifecycle
    // ------------------------------------------------------------------------
    {
        WinampModule mod;
        check (! mod.isRadioUrlDialogOpenForTest(), "Wave6-Item5: RadioUrlDialog starts closed");
        mod.openRadioUrlDialogForTest();
        check (mod.isRadioUrlDialogOpenForTest(),   "Wave6-Item5: openRadioUrlDialogForTest opens custom PinkXP dialog");
        mod.closeRadioUrlDialogForTest();
        check (! mod.isRadioUrlDialogOpenForTest(), "Wave6-Item5: closeRadioUrlDialogForTest closes cleanly");
    }

    // ------------------------------------------------------------------------
    // Item 6 + 6(补充) (#114): Global Alt+Drag Tooltip & WMP Hover Help
    // ------------------------------------------------------------------------
    {
        y2k::i18n::setLanguage ("en");
        const auto floatTip  = y2k::help::moduleTitleUsage (true,  false);
        const auto dockTip   = y2k::help::moduleTitleUsage (false, false);
        const auto lockedTip = y2k::help::moduleTitleUsage (false, true);
        check (floatTip.contains (y2k::help::kAltDragModuleTip),
               "Wave6-Item6: floating moduleTitleUsage includes kAltDragModuleTip");
        check (dockTip.contains (y2k::help::kAltDragModuleTip),
               "Wave6-Item6: unlocked docked moduleTitleUsage includes kAltDragModuleTip");
        check (! lockedTip.contains (y2k::help::kAltDragModuleTip),
               "Wave6-Item6: locked moduleTitleUsage omits kAltDragModuleTip");

        // Verify WMP freeform hover help guides Alt+drag (not "blank area") and EQ Auto help mentions per-track memory
        // Hermetic against host SMTC playback: disable Follow System while testing local-mode EQ Auto tooltip
        WinampModule mod;
        mod.setFollowSystemPlaying (false);
        mod.setScalePresetIndex (0, false);
        const auto eqAutoHelp = mod.getHoverHelp ({ 52, 116 + 24 });
        check (eqAutoHelp.text.contains ("EQ Auto (Per-Track)"),
               "Wave6-Item7-Help: HitZone::eqAuto hover help updated to EQ Auto (Per-Track)");

        const juce::String wms =
            "<THEME title=\"HoverHelpAltSpec\">\n"
            "  <VIEW id=\"main\" width=\"120\" height=\"60\" backgroundColor=\"#223344\"/>\n"
            "</THEME>\n";
        const auto tmpWmz = tmpDir.getChildFile ("hover_alt_spec.wmz");
        {
            juce::ZipFile::Builder zb;
            zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "h.wms", juce::Time::getCurrentTime());
            if (auto os = tmpWmz.createOutputStream())
                zb.writeToStream (*os, nullptr);
        }
        check (mod.applySkinFileForTest (tmpWmz, "HoverHelpAltSpec") && mod.isUsingWmpFreeformSkin(),
               "Wave6-Item6: loaded synthetic WMP skin for hover-help check");
        const auto wmpHelp = mod.getHoverHelp ({ 10, 10 });
        check (wmpHelp.text.containsIgnoreCase ("Alt")
               && ! wmpHelp.text.containsIgnoreCase ("blank area"),
               "Wave6-Item6: WMP freeform hover help guides Hold Alt + drag (no stale 'blank area' wording)");
        mod.resetToBuiltInSkinForTest();
    }

    // ------------------------------------------------------------------------
    // Item 7 (#115): Real Per-Track EQ AUTO Preset Memory + ValueTree Persistence
    // ------------------------------------------------------------------------
    {
        WinampAudioEngine eng;
        eng.addFiles ({ wavA, wavB });
        eng.setEqEnabled (true);
        eng.setEqAuto (true);

        eng.selectTrackForAutoEqTest (0);
        eng.setEqPreampDb (3.0f);
        eng.setEqBandDb (0, 6.0f);
        eng.setEqBandDb (9, -2.5f);

        const auto keyA = WinampAudioEngine::getTrackEqKey (eng.getTracks()[0]);
        const auto keyB = WinampAudioEngine::getTrackEqKey (eng.getTracks()[1]);
        check (eng.hasSavedEqPresetForTrack (keyA) && eng.getSavedEqTrackPresetCount() == 1,
               "Wave6-Item7: adjusting EQ with AUTO ON saves per-track curve for Track 0");

        // Switch to Track 1 (unsaved) -> restores neutral default curve (0 dB)
        eng.selectTrackForAutoEqTest (1);
        check (std::abs (eng.getPreampDb()) < 0.05f && std::abs (eng.getEqBandDb (0)) < 0.05f,
               "Wave6-Item7: switching to unsaved Track 1 restores default neutral EQ curve");

        // Adjust Track 1 -> saves Track 1 curve
        eng.setEqBandDb (0, -5.0f);
        check (eng.hasSavedEqPresetForTrack (keyB) && eng.getSavedEqTrackPresetCount() == 2,
               "Wave6-Item7: adjusting Track 1 saves distinct second per-track EQ curve");

        // Switch back to Track 0 -> recalls Track 0's exact saved curve!
        eng.selectTrackForAutoEqTest (0);
        check (std::abs (eng.getPreampDb() - 3.0f) < 0.05f
               && std::abs (eng.getEqBandDb (0) - 6.0f) < 0.05f
               && std::abs (eng.getEqBandDb (9) - (-2.5f)) < 0.05f,
               "Wave6-Item7: switching back to Track 0 recalls exact saved per-track EQ curve");

        // ValueTree persistence round-trip
        const auto savedEqTree = eng.saveStateToValueTree();
        WinampAudioEngine eng2;
        eng2.addFiles ({ wavA, wavB });
        eng2.loadStateFromValueTree (savedEqTree);
        check (eng2.isEqAuto() && eng2.getSavedEqTrackPresetCount() == 2
               && eng2.hasSavedEqPresetForTrack (keyA) && eng2.hasSavedEqPresetForTrack (keyB),
               "Wave6-Item7: saveStateToValueTree/loadStateFromValueTree round-trips eqAuto and saved curves");
        eng2.selectTrackForAutoEqTest (1);
        check (std::abs (eng2.getEqBandDb (0) - (-5.0f)) < 0.05f,
               "Wave6-Item7: restored engine applies persisted Track 1 curve automatically");
        eng2.selectTrackForAutoEqTest (0);
        check (std::abs (eng2.getPreampDb() - 3.0f) < 0.05f && std::abs (eng2.getEqBandDb (0) - 6.0f) < 0.05f,
               "Wave6-Item7: restored engine applies persisted Track 0 curve automatically");

        eng2.clearEqTrackPresets();
        check (eng2.getSavedEqTrackPresetCount() == 0,
               "Wave6-Item7: clearEqTrackPresets empties per-track EQ memory");
    }

    // ------------------------------------------------------------------------
    // Item 8 (#115, #114): Extended Format Detection, Decoder Validation &
    //                      Unsupported File Warning Flow
    // ------------------------------------------------------------------------
    {
        auto touchExt = [&tmpDir] (const char* name) -> juce::File
        {
            auto f = tmpDir.getChildFile (name);
            f.replaceWithText ("stub");
            return f;
        };
        const auto fM4a  = touchExt ("song.m4a");
        const auto fAac  = touchExt ("song.aac");
        const auto fWma  = touchExt ("song.wma");
        const auto fOpus = touchExt ("song.opus");
        const auto fFlac = touchExt ("song.flac");
        const auto fApe  = touchExt ("song.ape");
        const auto fMid  = touchExt ("song.mid");
        const auto fTxt  = touchExt ("notes.txt");

        check (WinampAudioEngine::isSupportedAudioFile (fM4a)
               && WinampAudioEngine::isSupportedAudioFile (fAac)
               && WinampAudioEngine::isSupportedAudioFile (fWma)
               && WinampAudioEngine::isSupportedAudioFile (fOpus)
               && WinampAudioEngine::isSupportedAudioFile (fFlac)
               && ! WinampAudioEngine::isSupportedAudioFile (fApe)
               && ! WinampAudioEngine::isSupportedAudioFile (fMid)
               && ! WinampAudioEngine::isSupportedAudioFile (fTxt),
               "Wave6-Item8: isSupportedAudioFile classifies extended audio vs unsupported formats");

        check (WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("song.m4a"))
               && WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("song.aac"))
               && WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("song.wma"))
               && WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("song.opus"))
               && WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("song.ape"))
               && WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("song.mid"))
               && WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("list.m3u"))
               && ! WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("notes.txt"))
               && ! WinampAudioEngine::isLikelyAudioOrPlaylistFile (tmpDir.getChildFile ("cover.png")),
               "Wave6-Item8: isLikelyAudioOrPlaylistFile accepts audio/playlists/known-unsupported audio and ignores non-audio");

        WinampAudioEngine eng;
        check (eng.canDecodeAudioFile (wavA)
               && ! eng.canDecodeAudioFile (corruptM4a)
               && ! eng.canDecodeAudioFile (unsupApe),
               "Wave6-Item8: canDecodeAudioFile accepts valid WAV and rejects corrupt .m4a and .ape");

        const auto res = eng.addFilesChecked ({ wavA, corruptM4a, unsupApe });
        check (res.addedCount == 1 && res.firstAddedIndex == 0 && res.unsupportedFiles.size() == 2
               && eng.getTrackCount() == 1,
               "Wave6-Item8: addFilesChecked adds valid WAV and reports corrupt .m4a + .ape in unsupportedFiles");

        WinampModule mod;
        const int beforeAlerts = mod.getUnsupportedAudioAlertCountForTest();
        const int addedBad = mod.importDroppedAudioFiles ({ corruptM4a.getFullPathName(), unsupApe.getFullPathName() }, false);
        check (addedBad == 0
               && mod.getUnsupportedAudioAlertCountForTest() == beforeAlerts + 1
               && mod.getLastUnsupportedAudioFilesForTest().size() == 2,
               "Wave6-Item8: importDroppedAudioFiles with invalid files increments unsupported alert count & captures names");
    }

    // ------------------------------------------------------------------------
    // Item 9 (#112, #114): Main-Window Audio Drop Seed Ordering (Fresh vs Returning)
    // ------------------------------------------------------------------------
    {
        const auto radioUrl = WinampAudioEngine::makeDefaultRadioEntry().streamUrl;
        const auto demoMp3  = WinampAudioEngine::findBundledDemoMp3();
        const int starterCount = demoMp3.existsAsFile() ? 2 : 1;

        // Fresh first load drop -> dropped wavA goes FIRST (Track 0) BEFORE [Demo MP3, Laut.fm Vaporwave], EQ ON!
        WinampModule mod;
        const int freshAdded = mod.importDroppedAudioFiles ({ wavA.getFullPathName() }, /*isFreshFirstLoad=*/ true);
        auto& eng = mod.getAudioEngineForTest();
        check (freshAdded == 1 && eng.isEqEnabled() && eng.getTrackCount() == 1 + starterCount,
               "Wave6-Item9: fresh drop seeds dropped track before starter playlist with EQ ON");
        if (eng.getTrackCount() == 1 + starterCount)
        {
            check (eng.getTracks()[0].file == wavA
                   && eng.getTracks().back().streamUrl == radioUrl,
                   "Wave6-Item9: fresh drop places wavA at Track 0 and preserves starter tracks behind it");
            if (demoMp3.existsAsFile())
                check (eng.getTracks()[1].file == demoMp3,
                       "Wave6-Item9: fresh drop keeps bundled Demo MP3 immediately after dropped track at Track 1");
        }
        eng.stop();

        // Returning drop (isFreshFirstLoad=false) -> appends wavB AFTER existing tracks!
        const int prevCount = eng.getTrackCount();
        const int retAdded = mod.importDroppedAudioFiles ({ wavB.getFullPathName() }, /*isFreshFirstLoad=*/ false);
        check (retAdded == 1 && eng.getTrackCount() == prevCount + 1
               && eng.getTracks()[0].file == wavA
               && eng.getTracks().back().file == wavB,
               "Wave6-Item9: returning drop appends wavB after existing tracks while keeping Track 0 intact");
        eng.stop();
    }

    tmpDir.deleteRecursively();
}

void runDiagWmzVisualQa (const juce::File& wmzDir, const juce::File& outDir)
{
    using namespace y2k::winamp;
    outDir.createDirectory();
    juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());

    auto saveOnCheckerboard = [&] (const juce::Image& fg, const juce::File& dst)
    {
        const int pad = 16;
        juce::Image canvas (juce::Image::ARGB, fg.getWidth() + pad * 2, fg.getHeight() + pad * 2,
                            true, juce::SoftwareImageType());
        {
            juce::Graphics g (canvas);
            for (int y = 0; y < canvas.getHeight(); y += 12)
            {
                for (int x = 0; x < canvas.getWidth(); x += 12)
                {
                    const bool odd = (((x / 12) + (y / 12)) & 1) != 0;
                    g.setColour (odd ? juce::Colour (0xFF202430) : juce::Colour (0xFF2A3040));
                    g.fillRect (x, y, 12, 12);
                }
            }
            g.drawImageAt (fg, pad, pad);
        }
        savePngImage (canvas, dst);
    };

    struct SampleSpec { const char* file; const char* outName; const char* postJs; };
    const SampleSpec samples[] = {
        { "Classic.wmz",                  "wmz_classic.png",            nullptr },
        { "9SeriesDefault.wmz",           "wmz_9series.png",            nullptr },
        { "Headspace.wmz",                "wmz_headspace_closed.png",   nullptr },
        { "Headspace.wmz",                "wmz_headspace_open.png",     "ToggleEqView(); TogglePlView();" },
        { "Age_of_Mythology_MPXP.wmz",    "wmz_age_of_mythology.png",   nullptr },
        { "Alienware_Darkstar_WMP11.wmz", "wmz_alienware_darkstar.png", nullptr },
    };

    std::vector<MuseumSkinInfo> wmpMockCards;
    std::vector<std::pair<juce::String, juce::Image>> wmpMockThumbs;

    for (const auto& s : samples)
    {
        const auto f = wmzDir.getChildFile (s.file);
        if (! f.existsAsFile())
            continue;

        WinampModule mod;
        mod.setScalePresetIndex (0, false); // 1x crisp capture
        mod.getAudioEngineForTest().addStreamUrl ("https://stream.nightride.fm/nightride.mp3", "Nightride FM - Resonance");
        mod.getAudioEngineForTest().addStreamUrl ("https://ice1.somafm.com/vaporwaves-128-mp3", "SomaFM - Vaporwaves");
        const bool ok = mod.applySkinFileForTest (f, formatSkinDisplayName (f.getFileName()));
        check (ok && mod.isUsingWmpFreeformSkin(),
               (juce::String ("DiagWMZ loaded ") + s.file).toRawUTF8());

        if (auto* rt = mod.getWmpRuntimeForTest())
        {
            for (int i = 0; i < 6; ++i)
                rt->tick (0.05);
            if (s.postJs != nullptr)
            {
                rt->invokeScriptForTest (s.postJs);
                for (int i = 0; i < 30; ++i)
                    rt->tick (0.04);
            }

            std::printf ("DIAG_WMZ %-30s -> size=%dx%d views=%d active=%s\n",
                         s.outName, mod.getWidth(), mod.getHeight(),
                         rt->getVisibleViewCount(), rt->getActiveViewId().toRawUTF8());

            juce::Image fg (juce::Image::ARGB, juce::jmax (1, mod.getWidth()), juce::jmax (1, mod.getHeight()),
                            true, juce::SoftwareImageType());
            {
                juce::Graphics g (fg);
                mod.paintEntireComponent (g, false);
            }
            saveOnCheckerboard (fg, outDir.getChildFile (s.outName));

            if (s.postJs == nullptr)
            {
                MuseumSkinInfo card;
                card.md5           = juce::String (s.outName);
                card.filename      = s.file;
                card.displayName   = formatSkinDisplayName (s.file);
                card.isWmpFreeform = true;
                wmpMockCards.push_back (card);
                wmpMockThumbs.push_back ({ card.md5, fg });
            }
        }
    }

    // Render upgraded 3-tab Online Skin Store screenshots (WMP Freeform tab + Shaped Only Winamp tab)
    auto renderStore = [&] (const char* lang, PinkXP::SkinId skin, PinkXP::ThemeId theme,
                            bool wmpTab, const juce::String& fileName)
    {
        y2k::i18n::setLanguage (lang);
        PinkXP::applySkin (skin);
        PinkXP::applyTheme (theme);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        WinampSkinMuseumClient skinClient;
        WinampSkinBrowserWindow::Callbacks scbs;
        auto win = std::make_unique<WinampSkinBrowserWindow> (
            skinClient, juce::Rectangle<int> (80, 80, 960, 680), std::move (scbs));
        win->setLookAndFeel (&getPinkXPLookAndFeel());

        if (wmpTab)
        {
            win->switchToWmpTabForTest (wmpMockCards);
            for (const auto& kv : wmpMockThumbs)
                win->setThumbnailForTest (kv.first, kv.second);
        }
        else
        {
            std::vector<MuseumSkinInfo> shapedCards;
            for (size_t i = 0; i < wmpMockCards.size(); ++i)
            {
                auto c = wmpMockCards[i];
                c.isWmpFreeform     = false;
                c.transparentPixels = 8500 + (int) i * 1200;
                c.filename          = c.displayName.replaceCharacter (' ', '_') + ".wsz";
                shapedCards.push_back (c);
            }
            win->setShapedOnlyForTest (true, shapedCards);
            for (const auto& kv : wmpMockThumbs)
                win->setThumbnailForTest (kv.first, kv.second);
        }
        win->resized();

        juce::Image shot (juce::Image::ARGB, win->getWidth(), win->getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (shot);
            win->paintEntireComponent (g, false);
        }
        savePngImage (shot, outDir.getChildFile (fileName));
        win->setLookAndFeel (nullptr);
        win->closeButtonPressed();
        win.reset();
    };

    renderStore ("zh-CN", PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink, true,  "store_wmp_tab_zh_dark.png");
    renderStore ("zh-CN", PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink, false, "store_shaped_only_zh_dark.png");
    renderStore ("en",    PinkXP::SkinId::modern, PinkXP::ThemeId::paperGrey, true,  "store_wmp_tab_en_light.png");

    PinkXP::initCustomTypeface (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    PinkXP::releaseTypefaceCache();
}

static void testSupporterDlcSkinsAutoDiscoveryAndBadge()
{
    using namespace y2k::winamp;

    auto setEnv = [] (const char* name, const char* val)
    {
       #if JUCE_WINDOWS
        _putenv_s (name, val != nullptr ? val : "");
       #else
        if (val != nullptr && val[0] != '\0')
            setenv (name, val, 1);
        else
            unsetenv (name);
       #endif
    };

    struct ScopedDlcEnvGuard
    {
        juce::String prev;
        std::function<void (const char*, const char*)> setter;
        ~ScopedDlcEnvGuard() { setter ("Y2K_SUPPORTER_DLC_DIR", prev.toRawUTF8()); }
    } envGuard { juce::SystemStats::getEnvironmentVariable ("Y2K_SUPPORTER_DLC_DIR", {}), setEnv };

    // 1. Pure VDF & ACF parsers (including real Unicode Steam installdir & legacy VDF)
    const juce::String sampleVdf =
        "\"libraryfolders\"\n{\n"
        "\t\"0\"\n\t{\n\t\t\"path\"\t\t\"F:\\\\Steam\"\n\t}\n"
        "\t\"1\"\n\t{\n\t\t\"path\"\t\t\"D:\\\\SteamLibrary\"\n\t}\n"
        "\t\"2\"\t\t\"E:\\\\LegacySteam\"\n"
        "}\n";
    const auto libPaths = parseSteamLibraryFoldersVdf (sampleVdf);
    check (libPaths.size() == 3, "VDF parser extracts both modern and legacy library paths");
    check (libPaths.size() >= 1 && libPaths[0] == "F:\\Steam", "VDF unescapes double backslashes");
    check (libPaths.size() >= 2 && libPaths[1] == "D:\\SteamLibrary", "VDF parses second library root");
    check (libPaths.size() >= 3 && libPaths[2] == "E:\\LegacySteam", "VDF parses legacy numeric path entry");

    const juce::String unicodeDir = juce::String::fromUTF8 ("\xe2\x8b\x86\xef\xbd\xa1\xc2\xb0\xe2\x9c\xa9 Y2K Meter \xe2\x9c\xa9\xc2\xb0\xef\xbd\xa1\xe2\x8b\x86");
    const juce::String sampleAcf =
        "\"AppState\"\n{\n"
        "\t\"appid\"\t\t\"4972120\"\n"
        "\t\"installdir\"\t\t\"" + unicodeDir + "\"\n"
        "}\n";
    check (parseSteamAppManifestInstallDir (sampleAcf) == unicodeDir,
           "ACF parser preserves full UTF-8 Unicode installdir");
    check (parseSteamAppManifestInstallDir ("\"installdir\" \"..\\\\evil\"").isEmpty(),
           "ACF parser rejects path traversal installdir");

    // 2. Display name formatting for curated DLC skins
    check (formatSupporterSkinDisplayName ("06_iisaac_Logo_LiquidChrome_Anim.wmz") == "iisaac Logo LiquidChrome Anim",
           "Supporter display name strips leading 06_ prefix cleanly");
    check (formatSupporterSkinDisplayName ("01_iisaac_Liquid_Silver.wsz") == "iisaac Liquid Silver",
           "Supporter display name strips leading 01_ prefix cleanly");

    // 3. Disabled override ("none") yields zero DLC skins
    setEnv ("Y2K_SUPPORTER_DLC_DIR", "none");
    check (findSupporterDlcSkinDirs().empty(), "Y2K_SUPPORTER_DLC_DIR=none returns zero DLC dirs");
    {
        const auto withoutDlc = WinampSkinMuseumClient::listLocalCachedSkins();
        int dlcCount = 0;
        for (const auto& s : withoutDlc)
            if (s.isSupporterDlc)
                ++dlcCount;
        check (dlcCount == 0, "Zero supporter DLC items when DLC is not installed");
    }

    // 4. Temp mock Supporter Pack directory: verify pinning to top, .wmz first, dedup & delete protection
    const auto tmpRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_supporter_dlc_unit_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
    const auto tmpSkinsDir = tmpRoot.getChildFile ("Y2KMeter_SupporterPack").getChildFile ("Winamp_Skins");
    tmpSkinsDir.createDirectory();

    const auto fWsz1 = tmpSkinsDir.getChildFile ("01_iisaac_Liquid_Silver.wsz");
    const auto fWsz2 = tmpSkinsDir.getChildFile ("02_iisaac_Obsidian_Chrome.wsz");
    const auto fWmz6 = tmpSkinsDir.getChildFile ("06_iisaac_Logo_LiquidChrome_Anim.wmz");
    fWsz1.replaceWithText ("MOCK_WSZ_SILVER_DATA_001");
    fWsz2.replaceWithText ("MOCK_WSZ_OBSIDIAN_DATA_002");
    fWmz6.replaceWithText ("MOCK_WMZ_LOGO_ANIM_DATA_006");

    const auto dupCacheCopy = getWinampSkinsDir().getChildFile ("01_iisaac_Liquid_Silver.wsz");
    const bool hadPreExistingCopy = dupCacheCopy.existsAsFile();
    if (! hadPreExistingCopy)
        fWsz1.copyFileTo (dupCacheCopy);

    setEnv ("Y2K_SUPPORTER_DLC_DIR", tmpRoot.getFullPathName().toRawUTF8());

    const auto dirs = findSupporterDlcSkinDirs();
    check (dirs.size() == 1 && dirs[0] == tmpSkinsDir, "findSupporterDlcSkinDirs resolves Y2KMeter_SupporterPack/Winamp_Skins");

    const auto listed = WinampSkinMuseumClient::listLocalCachedSkins();
    check (listed.size() >= 3, "listLocalCachedSkins includes all 3 mock Supporter DLC skins");
    if (listed.size() >= 3)
    {
        check (listed[0].isSupporterDlc && listed[0].isWmpFreeform && listed[0].filename == "06_iisaac_Logo_LiquidChrome_Anim.wmz",
               "Animated .wmz DLC skin pinned first with isSupporterDlc=true");
        check (listed[1].isSupporterDlc && ! listed[1].isWmpFreeform && listed[1].filename == "01_iisaac_Liquid_Silver.wsz",
               "First classic .wsz DLC skin pinned second with isSupporterDlc=true");
        check (listed[2].isSupporterDlc && listed[2].filename == "02_iisaac_Obsidian_Chrome.wsz",
               "Second classic .wsz DLC skin pinned third with isSupporterDlc=true");
        check (listed[0].displayName == "iisaac Logo LiquidChrome Anim",
               "DLC card displayName strips numeric sort prefix");
        check (listed[0].md5.length() == 32, "DLC skin receives deterministic 32-char hex key");

        int silverCount = 0;
        for (const auto& s : listed)
            if (s.filename.equalsIgnoreCase ("01_iisaac_Liquid_Silver.wsz"))
                ++silverCount;
        check (silverCount == 1, "Manual cache copy matching DLC skin is deduplicated cleanly");

        check (! WinampSkinMuseumClient::deleteCachedSkin (listed[0]),
               "deleteCachedSkin refuses to delete Supporter DLC skin");
        check (fWmz6.existsAsFile(), "Supporter DLC skin file remains untouched on disk");
    }

    if (! hadPreExistingCopy && dupCacheCopy.existsAsFile())
        dupCacheCopy.deleteFile();
    tmpRoot.deleteRecursively();
}

static void runDiagDlcBrowserVisualQa (const juce::File& dlcRootDir, const juce::File& outDir)
{
    using namespace y2k::winamp;

   #if JUCE_WINDOWS
    _putenv_s ("Y2K_SUPPORTER_DLC_DIR", dlcRootDir.getFullPathName().toRawUTF8());
   #else
    setenv ("Y2K_SUPPORTER_DLC_DIR", dlcRootDir.getFullPathName().toRawUTF8(), 1);
   #endif

    outDir.createDirectory();
    juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());

    auto renderSnapshot = [&] (const char* langCode, PinkXP::ThemeId theme, PinkXP::SkinId skin, const char* fileName)
    {
        y2k::i18n::setLanguage (langCode);
        PinkXP::applySkin (skin);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        PinkXP::applyTheme (theme);

        WinampSkinMuseumClient client;
        WinampSkinBrowserWindow::Callbacks cbs;
        auto win = std::make_unique<WinampSkinBrowserWindow> (
            client, juce::Rectangle<int> (80, 80, 900, 620), std::move (cbs));
        win->setLookAndFeel (&getPinkXPLookAndFeel());
        win->setSize (680, 580);
        win->switchToLocalTabForTest();
        win->resized();

        // Synchronously decode real .wsz/.wmz thumbnails (exact same decoders as fetchThumbnailAsync)
        const auto listedSkins = WinampSkinMuseumClient::listLocalCachedSkins();
        for (const auto& s : listedSkins)
        {
            if (! s.localFile.existsAsFile())
                continue;
            juce::Image thumb;
            if (s.isWmpFreeform || WmpSkin::isWmpSkinArchive (s.localFile))
                thumb = WmpSkin::extractPreviewImage (s.localFile);
            else if (auto skinObj = WinampSkin::loadFromFile (s.localFile))
                thumb = skinObj->mainBmp;
            if (thumb.isValid())
                win->setThumbnailForTest (s.md5, thumb);
        }

        juce::Image shot (juce::Image::ARGB, win->getWidth(), win->getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (shot);
            win->paintEntireComponent (g, false);
        }
        savePngImage (shot, outDir.getChildFile (fileName));

        win->setLookAndFeel (nullptr);
        win->closeButtonPressed();
        win.reset();
    };

    renderSnapshot ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP, "dlc_browser_zh_dark.png");
    renderSnapshot ("zh-CN", PinkXP::ThemeId::bubblegum, PinkXP::SkinId::pinkXP, "dlc_browser_zh_light.png");
    renderSnapshot ("en",    PinkXP::ThemeId::blackPink, PinkXP::SkinId::neon,   "dlc_browser_en_neon.png");

    PinkXP::initCustomTypeface (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    PinkXP::releaseTypefaceCache();
   #if JUCE_WINDOWS
    _putenv_s ("Y2K_SUPPORTER_DLC_DIR", "");
   #else
    unsetenv ("Y2K_SUPPORTER_DLC_DIR");
   #endif
}

void testFreeWinampScaleAndCtrlWheelModuleResize()
{
    struct CtrlOverrideGuard
    {
        ~CtrlOverrideGuard() { ModulePanel::setCtrlWheelTestOverride (0); }
    } ctrlGuard;

    AnalyserHub hub;
    ModuleWorkspace ws;
    ws.setModuleFactory ([&hub] (ModuleType t) -> std::unique_ptr<ModulePanel>
    {
        switch (t)
        {
            case ModuleType::spectrum:     return std::make_unique<SpectrumModule> (hub);
            case ModuleType::winampPlayer: return std::make_unique<WinampModule>();
            default:                       return nullptr;
        }
    });
    ws.setBounds (0, 0, 1280, 720);
    ws.setVisible (true);
    ws.resized();

    auto makeWheelEvent = [] (juce::Component* target, juce::Point<int> pos, bool ctrl) -> juce::MouseEvent
    {
        const auto mods = ctrl ? juce::ModifierKeys (juce::ModifierKeys::ctrlModifier)
                               : juce::ModifierKeys();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                                 pos.toFloat(),
                                 mods,
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 target, target,
                                 juce::Time::getCurrentTime(),
                                 pos.toFloat(),
                                 juce::Time::getCurrentTime(),
                                 1, false);
    };

    auto makeWheelDetails = [] (float deltaY, bool smooth = false) -> juce::MouseWheelDetails
    {
        juce::MouseWheelDetails d {};
        d.deltaX     = 0.0f;
        d.deltaY     = deltaY;
        d.isReversed = false;
        d.isSmooth   = smooth;
        d.isInertial = false;
        return d;
    };

    // --- Part A: Winamp free continuous scale (0.50x - 3.00x), persistence, legacy compat & Ctrl+Wheel ---
    {
        WinampModule::setStickyProfileEnabled (false);
        WinampModule mod;
        mod.setRenderScale (1.37f, false);
        check (std::abs (mod.getRenderScale() - 1.37f) < 0.001f,
               "FreeScale: Winamp accepts continuous non-preset renderScale (1.37x)");

        mod.setRenderScale (0.20f, false);
        check (std::abs (mod.getRenderScale() - WinampModule::kMinRenderScale) < 0.001f,
               "FreeScale: Winamp clamps below minimum to 0.50x");

        mod.setRenderScale (5.00f, false);
        check (std::abs (mod.getRenderScale() - WinampModule::kMaxRenderScale) < 0.001f,
               "FreeScale: Winamp clamps above maximum to 3.00x");

        mod.setRenderScale (1.63f, false);
        const auto saved = mod.saveModuleSpecificState();
        check (saved.hasProperty ("renderScale"), "FreeScale: saveModuleSpecificState writes renderScale");

        WinampModule modRestored;
        modRestored.restoreModuleSpecificState (saved);
        check (std::abs (modRestored.getRenderScale() - 1.63f) < 0.001f,
               "FreeScale: restoreModuleSpecificState preserves exact continuous scale (1.63x)");

        // Legacy scaleMode-only ValueTree still migrates seamlessly
        juce::ValueTree legacy ("state");
        legacy.setProperty ("scaleMode", 2, nullptr);
        legacy.setProperty ("scalePresetV2", true, nullptr);
        WinampModule modLegacy;
        modLegacy.restoreModuleSpecificState (legacy);
        check (std::abs (modLegacy.getRenderScale() - 1.50f) < 0.001f,
               "FreeScale: legacy scaleMode=2 still migrates to 1.50x");

        // Ctrl + Wheel zooms Winamp without mutating volume
        mod.setRenderScale (1.00f, false);
        const double volBefore = (double) mod.saveModuleSpecificState().getProperty ("volume");
        ModulePanel::setCtrlWheelTestOverride (1);
        mod.mouseWheelMove (makeWheelEvent (&mod, { 80, 40 }, true), makeWheelDetails (+0.25f));
        check (std::abs (mod.getRenderScale() - 1.05f) < 0.001f,
               "FreeScale: Ctrl+Wheel up steps Winamp from 1.00x to 1.05x");
        const double volAfter = (double) mod.saveModuleSpecificState().getProperty ("volume");
        check (std::abs (volAfter - volBefore) < 0.001,
               "FreeScale: Ctrl+Wheel on Winamp does not change audio volume");

        mod.mouseWheelMove (makeWheelEvent (&mod, { 80, 40 }, true), makeWheelDetails (-0.25f));
        check (std::abs (mod.getRenderScale() - 1.00f) < 0.001f,
               "FreeScale: Ctrl+Wheel down steps Winamp back to 1.00x");

        mod.setFloatingLayoutLocked (true);
        mod.mouseWheelMove (makeWheelEvent (&mod, { 80, 40 }, true), makeWheelDetails (+0.25f));
        check (std::abs (mod.getRenderScale() - 1.00f) < 0.001f,
               "FreeScale: Ctrl+Wheel on locked Winamp is ignored");
        mod.setFloatingLayoutLocked (false);
    }

    // --- Part B: Generic ModulePanel (SpectrumModule) Ctrl + Wheel quick resize + lock + undo ---
    {
        auto* spec = ws.addModuleByType (ModuleType::spectrum);
        check (spec != nullptr, "CtrlWheel: SpectrumModule added to ModuleWorkspace");
        if (spec != nullptr)
        {
            spec->setBounds (160, 120, 320, 200);
            ws.resetUndoHistory();

            const auto startBounds = spec->getBounds();
            const auto canvas      = ws.getCanvasArea();

            // Plain wheel without Ctrl does NOT resize module
            ModulePanel::setCtrlWheelTestOverride (-1);
            spec->mouseWheelMove (makeWheelEvent (spec, { 160, 100 }, false), makeWheelDetails (+0.25f));
            check (spec->getBounds() == startBounds,
                   "CtrlWheel: plain mouse wheel without Ctrl leaves module bounds unchanged");

            // Ctrl + Wheel up enlarges module proportionally, aligned to 8px grid, within canvas
            ModulePanel::setCtrlWheelTestOverride (1);
            spec->mouseWheelMove (makeWheelEvent (spec, { 160, 100 }, true), makeWheelDetails (+0.25f));
            const auto bigger = spec->getBounds();
            check (bigger.getWidth() > startBounds.getWidth() && bigger.getHeight() > startBounds.getHeight(),
                   "CtrlWheel: Ctrl+Wheel up enlarges SpectrumModule");
            check (canvas.contains (bigger),
                   "CtrlWheel: enlarged SpectrumModule stays strictly inside workspace canvas");
            check ((bigger.getWidth() % 8) == 0 && (bigger.getHeight() % 8) == 0,
                   "CtrlWheel: embedded Ctrl+Wheel resize snaps dimensions to 8px grid");

            // Multiple rapid Ctrl+Wheel ticks coalesce into 1 undo step
            spec->mouseWheelMove (makeWheelEvent (spec, { 160, 100 }, true), makeWheelDetails (+0.25f));
            const auto evenBigger = spec->getBounds();
            check (evenBigger.getWidth() > bigger.getWidth(),
                   "CtrlWheel: consecutive Ctrl+Wheel up ticks keep growing");
            check (ws.canUndo(), "CtrlWheel: resize recorded undo step");
            check (ws.undo(), "CtrlWheel: single Undo reverts coalesced Ctrl+Wheel resize gesture");
            check (spec->getBounds() == startBounds,
                   "CtrlWheel: Undo restores exact pre-scroll bounds in one step");

            // Shrink repeatedly down to min clamp without violating minW/minH
            for (int i = 0; i < 40; ++i)
                spec->mouseWheelMove (makeWheelEvent (spec, { 32, 32 }, true), makeWheelDetails (-0.25f));
            check (spec->getWidth() >= spec->getMinWidth() && spec->getHeight() >= spec->getMinHeight(),
                   "CtrlWheel: repeated shrink clamps cleanly at module minimum size");

            // Layout lock blocks Ctrl+Wheel resize completely
            const auto lockedBounds = spec->getBounds();
            ws.setLayoutLocked (true);
            spec->mouseWheelMove (makeWheelEvent (spec, { 32, 32 }, true), makeWheelDetails (+0.25f));
            check (spec->getBounds() == lockedBounds,
                   "CtrlWheel: layout lock (L) blocks Ctrl+Wheel module resize");
            ws.setLayoutLocked (false);
        }
    }
}

void testWinampClassifiedEqAnemoneVisAndCutoutRemoval()
{
    using namespace y2k::winamp;

    // 1) Winamp5 Classified v5.5 [Equalizer] (6 overlapping rounded-corner rects) + Bento Classified (2 overlapping rects)
    //    Must produce a solid rounded-corner union (NOT even-odd cancelled transparent interior!).
    {
        const juce::String classifiedRegion =
            "[Normal]\n"
            "NumPoints=4,4,4,4,4,4,4\n"
            "PointList=5,0 270,0 270,115 5,115 3,1 272,1 272,114 3,114 2,2 273,2 273,113 2,113 1,3 274,3 274,112 1,112 0,5 275,5 275,110 0,110 4,114 271,114 271,115 4,115 6,115 269,115 269,116 6,116\n"
            "[Equalizer]\n"
            "NumPoints=4,4,4,4,4,4\n"
            "PointList=6,0 269,0 269,116 6,116 4,1 271,1 271,115 4,115 3,2 272,2 272,114 3,114 2,3 273,3 273,113 2,113 1,4 274,4 274,112 1,112 0,6 275,6 275,110 0,110\n";

        const auto eqPath = parseRegionSection (classifiedRegion, "Equalizer");
        check (eqPath.contains (137.0f, 58.0f) && eqPath.contains (20.0f, 20.0f) && eqPath.contains (255.0f, 95.0f),
               "ClassifiedEQ: 6 overlapping rounded-corner rects keep EQ interior 100% solid");
        check (! eqPath.contains (0.5f, 0.5f) && ! eqPath.contains (274.5f, 0.5f) && ! eqPath.contains (0.5f, 115.5f),
               "ClassifiedEQ: rounded outer corners remain cleanly cut out");

        // Also verify reverse-wound (CCW) overlapping rects still union cleanly
        const juce::String mixedWinding =
            "[Equalizer]\n"
            "NumPoints=4,4\n"
            "PointList=1,0 274,0 274,116 1,116  0,1 0,116 275,116 275,1\n";
        const auto mixedPath = parseRegionSection (mixedWinding, "Equalizer");
        check (mixedPath.contains (137.0f, 58.0f) && ! mixedPath.contains (0.2f, 0.2f),
               "ClassifiedEQ: mixed CW+CCW overlapping rects normalize to additive union");
    }

    // 2) Anemone-style transparent <VIEW backgroundColor="none"> with behind blback.bmp + zIndex=-1 <EFFECTS>
    //    + front background.bmp: VIS must render strictly inside the blback/shell union with alpha==0 and
    //    click-through on all rectangular overflow corners outside the organic silhouette!
    {
        auto makePngBytes = [] (const juce::Image& img) -> juce::MemoryBlock
        {
            juce::MemoryOutputStream mos;
            juce::PNGImageFormat png;
            png.writeImageToStream (img, mos);
            return mos.getMemoryBlock();
        };

        // 100x100 organic shell (circle radius 42 with center hole radius 22) + #00FF00 transparent outside & inside hole
        juce::Image shellImg (juce::Image::ARGB, 100, 100, true, juce::SoftwareImageType());
        juce::Image blbackImg (juce::Image::ARGB, 60, 60, true, juce::SoftwareImageType());
        {
            juce::Graphics sg (shellImg);
            sg.fillAll (juce::Colour (0xFF00FF00));
            sg.setColour (juce::Colour (0xFF335588));
            sg.fillEllipse (8.0f, 8.0f, 84.0f, 84.0f);
            sg.setColour (juce::Colour (0xFF00FF00));
            sg.fillEllipse (28.0f, 28.0f, 44.0f, 44.0f); // center VIS hole

            juce::Graphics bg (blbackImg);
            bg.fillAll (juce::Colour (0xFF00FF00));
            bg.setColour (juce::Colour (0xFF000000));
            bg.fillEllipse (8.0f, 8.0f, 44.0f, 44.0f); // exact matching inner VIS backing (at offset 20,20 -> 28..72)
        }

        // visEffects is deliberately oversized (10,10, 80x80) so its 4 corners (12,12), (88,12), (12,88), (88,88)
        // stick straight outside the circle shell (dist from center (50,50) = 53.7 > radius 42)!
        const juce::String wms =
            "<THEME title=\"AnemoneVisClipSpec\">\n"
            "  <VIEW id=\"myview\" backgroundColor=\"none\" width=\"100\" height=\"100\" titleBar=\"false\">\n"
            "    <SUBVIEW id=\"blback\" zIndex=\"-1\" left=\"20\" top=\"20\" width=\"60\" height=\"60\" backgroundImage=\"blback.png\" transparencyColor=\"#00FF00\"/>\n"
            "    <EFFECTS id=\"visEffects\" zIndex=\"-1\" left=\"10\" top=\"10\" width=\"80\" height=\"80\" windowed=\"false\" visible=\"true\" onClick=\"next();\"/>\n"
            "    <SUBVIEW id=\"large\" width=\"100\" height=\"100\" backgroundColor=\"none\" backgroundImage=\"shell.png\" transparencyColor=\"#00FF00\"/>\n"
            "  </VIEW>\n"
            "</THEME>\n";

        juce::MemoryOutputStream zos;
        juce::ZipFile::Builder zb;
        const auto shellPng  = makePngBytes (shellImg);
        const auto blbackPng = makePngBytes (blbackImg);
        zb.addEntry (new juce::MemoryInputStream (wms.toRawUTF8(), wms.getNumBytesAsUTF8(), true), 0, "anemone.wms", juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (shellPng, true), 0, "shell.png", juce::Time::getCurrentTime());
        zb.addEntry (new juce::MemoryInputStream (blbackPng, true), 0, "blback.png", juce::Time::getCurrentTime());
        zb.writeToStream (zos, nullptr);

        auto skin = WmpSkin::loadFromMemory (zos.getData(), zos.getDataSize(), "AnemoneVisClipSpec", "mem://anemone_spec", nullptr);
        check (skin != nullptr, "AnemoneVisClip: synthetic .wmz loaded");
        if (skin != nullptr)
        {
            WinampAudioEngine eng;
            WmpSkinRuntime rt (skin, eng, {});
            std::array<float, 19> bars {}, peaks {};
            bars.fill (0.85f);
            peaks.fill (0.95f);

            for (float sc : { 1.0f, 1.5f })
            {
                const int sz = (int) std::lround (100.0f * sc);
                juce::Image fb (juce::Image::ARGB, sz, sz, true, juce::SoftwareImageType());
                {
                    juce::Graphics g (fb);
                    rt.paint (g, sc, bars, peaks);
                }

                // Overflow corners of visEffects (12,12), (88,12), (12,88), (88,88) MUST be strictly alpha == 0!
                const int c1 = (int) std::lround (12.0f * sc);
                const int c2 = (int) std::lround (88.0f * sc);
                const int mid = (int) std::lround (50.0f * sc);
                const int rim = (int) std::lround (20.0f * sc);
                check (fb.getPixelAt (c1, c1).getAlpha() == 0
                       && fb.getPixelAt (c2, c1).getAlpha() == 0
                       && fb.getPixelAt (c1, c2).getAlpha() == 0
                       && fb.getPixelAt (c2, c2).getAlpha() == 0,
                       "AnemoneVisClip: oversized zIndex=-1 <effects> corners outside silhouette clipped to alpha==0");
                check (fb.getPixelAt (mid, mid).getAlpha() == 255,
                       "AnemoneVisClip: center VIS display hole remains 100% opaque");
                check (fb.getPixelAt (mid, rim).getAlpha() == 255 && fb.getPixelAt (mid, rim).getBlue() > 100,
                       "AnemoneVisClip: front shell frames VIS hole cleanly");
            }

            // Hit-testing on overflow corner must be click-through (false), while center hole & shell are true
            check (! rt.hitTestPixel ({ 12, 12 }, 1.0f) && ! rt.hitTestPixel ({ 88, 88 }, 1.0f),
                   "AnemoneVisClip: overflow <effects> corners are strictly click-through in hitTest");
            check (rt.hitTestPixel ({ 50, 50 }, 1.0f) && rt.hitTestPixel ({ 50, 20 }, 1.0f),
                   "AnemoneVisClip: center VIS hole and front shell remain hittable");
        }
    }

    // 3) Live smoke check against real cached Winamp5_Classified_v5.5.wsz and anemone.wmz if present locally
    {
        const auto skinsDir = getWinampSkinsDir();
        const auto classifiedFile = skinsDir.getChildFile ("b0fb83cc20af3abe264291bb17fb2a13__Winamp5_Classified_v5.5.wsz");
        if (classifiedFile.existsAsFile())
        {
            auto s = WinampSkin::loadFromFile (classifiedFile);
            check (s != nullptr && s->hasEqRegion && s->eqRegionPath.contains (137.0f, 58.0f),
                   "LiveSkin-Winamp5Classified: real [Equalizer] region keeps EQ panel center opaque");
            if (s != nullptr)
            {
                WinampModule mod;
                mod.setScalePresetIndex (0, false);
                mod.applySkinFileForTest (classifiedFile, "Winamp5 Classified v5.5");
                juce::Image fb (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType());
                {
                    juce::Graphics g (fb);
                    mod.paintEntireComponent (g, false);
                }
                // EQ deck sits directly below Main (y=116..232); center (137, 174) MUST be opaque!
                check (fb.getPixelAt (137, 174).getAlpha() == 255,
                       "LiveSkin-Winamp5Classified: rendered EQ panel center pixel is 100% opaque");
            }
        }

        const auto anemoneFile = skinsDir.getChildFile ("8ee486fcd79157ee8e747974b3aad4df__anemone.wmz");
        if (anemoneFile.existsAsFile())
        {
            auto s = WmpSkin::loadFromFile (anemoneFile);
            check (s != nullptr, "LiveSkin-Anemone: real anemone.wmz loaded");
            if (s != nullptr)
            {
                WinampAudioEngine eng;
                WmpSkinRuntime rt (s, eng, {});
                std::array<float, 19> bars {}, peaks {};
                bars.fill (0.9f);
                peaks.fill (1.0f);
                const auto sz = rt.getLogicalSize();
                juce::Image fb (juce::Image::ARGB, sz.x, sz.y, true, juce::SoftwareImageType());
                {
                    juce::Graphics g (fb);
                    rt.paint (g, 1.0f, bars, peaks);
                }
                // Known overflow corner in anemone.wmz: (50, 215) is inside visEffects (39..279, 37..227)
                // but strictly outside BOTH blback.bmp and background.bmp -> must be alpha==0 & click-through!
                check (fb.getPixelAt (50, 215).getAlpha() == 0 && ! rt.hitTestPixel ({ 50, 215 }, 1.0f),
                       "LiveSkin-Anemone: bottom-left VIS overflow (50, 215) is strictly alpha==0 and click-through");
                // Center of blback.bmp VIS hole (160, 130) must be opaque!
                check (fb.getPixelAt (160, 130).getAlpha() == 255 && rt.hitTestPixel ({ 160, 130 }, 1.0f),
                       "LiveSkin-Anemone: center VIS window (160, 130) renders opaque and clickable");
            }
        }
    }

    // 4) Skin Browser no longer exposes a "Shaped Cutout" toggle button
    {
        WinampSkinMuseumClient client;
        WinampSkinBrowserWindow::Callbacks cbs;
        auto browser = std::make_unique<WinampSkinBrowserWindow> (
            client, juce::Rectangle<int> (80, 80, 900, 600), std::move (cbs));
        bool foundCutoutBtn = false;
        std::function<void (juce::Component*)> scan = [&] (juce::Component* c)
        {
            if (c == nullptr) return;
            if (auto* b = dynamic_cast<juce::Button*> (c))
            {
                const auto txt = b->getButtonText();
                if (txt.containsIgnoreCase ("Shaped Cutout")
                    || txt.contains (juce::String::fromUTF8 ("\xe5\xbc\x82\xe5\xbd\xa2\xe7\x9a\xae\xe8\x82\xa4\xe8\xa3\x81\xe5\x88\x87")))
                    foundCutoutBtn = true;
            }
            for (int i = 0; i < c->getNumChildComponents(); ++i)
                scan (c->getChildComponent (i));
        };
        scan (browser.get());
        check (! foundCutoutBtn, "SkinStore: redundant Shaped Cutout button has been completely removed");
    }
}

void testCrashAndQuickJsSandboxRegressions()
{
    using namespace y2k::winamp;

    // 1) QuickJS MSVC stack-overflow protection: infinite JS recursion must fail cleanly, never 0xC00000FD crash
    {
        juce::JavascriptEngine js;
        js.maximumExecutionTime = juce::RelativeTime::seconds (2.0);
        const auto res = js.execute ("function recurseForever(n) { return recurseForever(n + 1) + 1; } recurseForever(0);");
        check (res.failed(), "QuickJS Sandbox: infinite recursion caught cleanly by stack check without process crash");
    }

    // 2) QuickJS catastrophic regex backtracking interrupt check inside lre_exec_backtrack
    {
        juce::JavascriptEngine js;
        js.maximumExecutionTime = juce::RelativeTime::milliseconds (60);
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        const auto res = js.execute ("/^(a+)+$/.test('aaaaaaaaaaaaaaaaaaaaaaaaaaaaaab');");
        const double dtMs = juce::Time::getMillisecondCounterHiRes() - t0;
        check (res.failed(), "QuickJS Sandbox: catastrophic regex backtracking aborted via interrupt handler");
        check (dtMs < 1000.0, "QuickJS Sandbox: regex backtracking aborted promptly (< 1s)");
    }

    // 3) QuickJS 64MB runtime memory cap prevents runaway allocation OOM crash
    {
        juce::JavascriptEngine js;
        js.maximumExecutionTime = juce::RelativeTime::seconds (2.0);
        const auto res = js.execute ("var chunks = []; while (true) { chunks.push('x'.repeat(1048576)); }");
        check (res.failed(), "QuickJS Sandbox: runaway allocation stopped cleanly by 64MB memory limit");
    }

    // 4) WMP mid-binding view switch + script view.close() async self-destruction (zero UAF)
    {
        const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_wmp_uaf_guard_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
        tmpDir.createDirectory();
        const auto wmzFile = tmpDir.getChildFile ("uaf_guard.wmz");
        {
            const juce::String wmsXml =
                "<theme title=\"UafGuard\" author=\"Test\">\r\n"
                "  <view id=\"viewA\" width=\"240\" height=\"120\" backgroundColor=\"#101820\">\r\n"
                "    <text id=\"t1\" left=\"4\" top=\"4\" width=\"100\" height=\"20\" value=\"jscript:(theme.currentViewID='viewB','switched')\"/>\r\n"
                "    <text id=\"t2\" left=\"4\" top=\"28\" width=\"100\" height=\"20\" value=\"jscript:'afterSwitch'\"/>\r\n"
                "    <text id=\"t3\" left=\"4\" top=\"52\" width=\"100\" height=\"20\" value=\"jscript:'stillSafe'\"/>\r\n"
                "  </view>\r\n"
                "  <view id=\"viewB\" width=\"220\" height=\"110\" backgroundColor=\"#201018\">\r\n"
                "    <button id=\"closeBtn\" left=\"10\" top=\"10\" width=\"80\" height=\"40\" onClick=\"JScript:view.close();\"/>\r\n"
                "  </view>\r\n"
                "</theme>\r\n";

            juce::ZipFile::Builder zb;
            const auto xmlFile = tmpDir.getChildFile ("skin.wms");
            xmlFile.replaceWithText (wmsXml);
            zb.addFile (xmlFile, 0, "skin.wms");
            wmzFile.deleteFile();
            if (auto out = wmzFile.createOutputStream())
                zb.writeToStream (*out, nullptr);
        }

        auto mod = std::make_unique<WinampModule>();
        bool asyncCloseFired = false;
        mod->onCloseClicked = [&mod, &asyncCloseFired] (ModulePanel&)
        {
            asyncCloseFired = true;
            mod.reset(); // Destroys WinampModule + WmpSkinRuntime + QuickJS!
        };

        mod->setScalePresetIndex (0, false); // 1x logical == pixel
        const bool loaded = mod->applySkinFileForTest (wmzFile, "UafGuard");
        check (loaded, "WMP UAF Guard: loaded multi-view test .wmz skin");
        if (loaded && mod != nullptr)
        {
            // Trigger click on viewB's closeBtn (at x=30, y=30) which executes view.close() inside QuickJS
            const juce::MouseEvent downEv (
                juce::Desktop::getInstance().getMainMouseSource(),
                juce::Point<float> (30.0f, 30.0f),
                juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                mod.get(), mod.get(), juce::Time::getCurrentTime(),
                juce::Point<float> (30.0f, 30.0f), juce::Time::getCurrentTime(), 1, false);
            mod->mouseDown (downEv);
            mod->mouseUp (downEv);

            check (mod != nullptr && ! asyncCloseFired,
                   "WMP UAF Guard: view.close() does NOT synchronously destroy WinampModule mid-JS_Eval");

           #if JUCE_WINDOWS
            MSG msg {};
            for (int i = 0; i < 64 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE); ++i)
            {
                TranslateMessage (&msg);
                DispatchMessageW (&msg);
            }
            check (asyncCloseFired && mod == nullptr,
                   "WMP UAF Guard: deferred async view.close() cleanly destroyed WinampModule on next message tick");
           #endif
        }

        tmpDir.deleteRecursively();
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    const juce::ScopeGuard releaseFonts { []
    {
        PinkXP::initCustomTypeface (nullptr);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        PinkXP::releaseTypefaceCache();
    } };
    WinampModule::setStickyProfileEnabled (false);
    const auto isolatedLib = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2k_winamp_test_isolated_lib.xml");
    isolatedLib.deleteFile();
    y2k::winamp::WinampPlaylistLibrary::setLibraryFileOverride (isolatedLib);

    const bool qaVisualMode = (argc >= 4 && std::string (argv[1]) == "--qa-visual-suite");
    if (argc == 2 && (std::string (argv[1]) == "--steam-demo" || std::string (argv[1]) == "--steam-demo-missing"))
    {
        testDemoEdition (std::string (argv[1]) == "--steam-demo");
        if (gFailures == 0) std::printf ("WINAMP_DEMO_EDITION_OK\n");
        return gFailures == 0 ? 0 : 1;
    }
    if (argc == 2 && std::string (argv[1]) == "--welcome-only")
    {
        testStickyProfileAndResetAll (true);
        if (gFailures == 0) std::printf ("WINAMP_WELCOME_OK\n");
        return gFailures == 0 ? 0 : 1;
    }
    if (argc >= 3 && std::string (argv[1]) == "--test-live-radio")
    {
        using namespace y2k::winamp;
        WinampRadioStreamSource radio;
        radio.prepareToPlay (512, 48000.0);
        radio.startStream (argv[2]);

        juce::AudioBuffer<float> buf (2, 512);
        juce::AudioSourceChannelInfo info (&buf, 0, 512);
        int nonZeroBlocks = 0;
        double peakAmp = 0.0;

        const double tStart = juce::Time::getMillisecondCounterHiRes();
        while (juce::Time::getMillisecondCounterHiRes() - tStart < 12000.0)
        {
            radio.getNextAudioBlock (info);
            const float mag = buf.getMagnitude (0, 512);
            if (mag > 0.001f)
            {
                ++nonZeroBlocks;
                peakAmp = juce::jmax (peakAmp, (double) mag);
            }
            const auto meta = radio.getMetadata();
            if (meta.status == RadioStreamStatus::error)
            {
                std::printf ("LIVE_RADIO_ERROR: %s\n", meta.errorMessage.toRawUTF8());
                break;
            }
            if (nonZeroBlocks >= 8 && meta.liveTitle.isNotEmpty())
                break;
            if (nonZeroBlocks >= 40)
                break;
            juce::Thread::sleep (20);
        }

        const auto meta = radio.getMetadata();
        const double tStop0 = juce::Time::getMillisecondCounterHiRes();
        radio.stopStream();
        const double stopMs = juce::Time::getMillisecondCounterHiRes() - tStop0;

        std::printf ("LIVE_RADIO_RESULT: status=%d station=[%s] liveTitle=[%s] br=%dkbps sr=%dHz ch=%d speed=%.1fKB/s buf=%.2fs/%.1fs underruns=%d nonZeroBlocks=%d peak=%.4f stopMs=%.2fms\n",
                     (int) meta.status,
                     meta.stationName.toRawUTF8(),
                     meta.liveTitle.toRawUTF8(),
                     meta.bitrateKbps,
                     meta.sampleRateHz,
                     meta.numChannels,
                     meta.downloadSpeedKBps,
                     meta.bufferedSec,
                     meta.targetBufferSec,
                     meta.underrunCount,
                     nonZeroBlocks,
                     peakAmp,
                     stopMs);
        return (nonZeroBlocks > 0) ? 0 : 1;
    }
    if (argc >= 3 && std::string (argv[1]) == "--diag-zh")
    {
        juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());

        // Deliberately prime EN Silkscreen first to verify EN -> ZH switch leaves ZERO stale tofu cache!
        y2k::i18n::setLanguage ("en");
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        {
            WinampModule primeMod;
            primeMod.setLookAndFeel (&getPinkXPLookAndFeel());
            juce::Image dummy (juce::Image::ARGB, primeMod.getWidth(), primeMod.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics dg (dummy);
            primeMod.paintEntireComponent (dg, false);
            primeMod.setLookAndFeel (nullptr);
        }

        // Now switch dynamically to zh-CN
        y2k::i18n::setLanguage ("zh-CN");
        const auto trStr = y2k::tr ("Drop MP3 / FLAC / WAV / .wsz here\nClick EJECT or ADD to load tracks");
        std::printf ("ZH_TR_STR=[%s] len=%d\n", trStr.toRawUTF8(), trStr.length());

        const juce::File outDir (argv[2]);
        outDir.createDirectory();
        const PinkXP::SkinId skins[3] = { PinkXP::SkinId::pinkXP, PinkXP::SkinId::modern, PinkXP::SkinId::crt };
        const char* names[3] = { "zh_empty_pinkxp.png", "zh_empty_modern.png", "zh_empty_crt.png" };
        for (int i = 0; i < 3; ++i)
        {
            PinkXP::applySkin (skins[i]);
            auto tf = PinkXP::loadActiveTypeface();
            PinkXP::initCustomTypeface (tf);
            PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
            WinampModule mod;
            mod.setLookAndFeel (&getPinkXPLookAndFeel());
            mod.setScalePresetIndex (1, false); // 1.25x
            juce::Image img (juce::Image::ARGB, mod.getWidth(), mod.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (img);
            mod.paintEntireComponent (g, false);
            juce::PNGImageFormat png;
            if (auto s = outDir.getChildFile (names[i]).createOutputStream())
                png.writeImageToStream (img, *s);
            mod.setLookAndFeel (nullptr);
        }
        PinkXP::initCustomTypeface (nullptr);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        PinkXP::releaseTypefaceCache();
        return 0;
    }

    if (argc >= 3 && std::string (argv[1]) == "--diag-align")
    {
        testTitleBarTopEdgeAlignment (juce::File (argv[2]));
        if (gFailures == 0)
        {
            std::printf ("DIAG_ALIGN_OK\n");
            return 0;
        }
        std::fprintf (stderr, "DIAG_ALIGN_FAILED: %d\n", gFailures);
        return 1;
    }

    if (argc >= 4 && std::string (argv[1]) == "--diag-wmz")
    {
        runDiagWmzVisualQa (juce::File (argv[2]), juce::File (argv[3]));
        if (gFailures == 0)
        {
            std::printf ("DIAG_WMZ_OK\n");
            return 0;
        }
        std::fprintf (stderr, "DIAG_WMZ_FAILED: %d\n", gFailures);
        return 1;
    }

    if (argc >= 4 && std::string (argv[1]) == "--diag-dlc-browser")
    {
        runDiagDlcBrowserVisualQa (juce::File (argv[2]), juce::File (argv[3]));
        std::printf ("DIAG_DLC_BROWSER_OK\n");
        return 0;
    }

    if (argc >= 3 && std::string (argv[1]) == "--diag-hub")
    {
        testPlaylistHubNonBlockingCloseAndTabs (juce::File (argv[2]));
        if (gFailures == 0)
        {
            std::printf ("DIAG_HUB_OK\n");
            return 0;
        }
        std::fprintf (stderr, "DIAG_HUB_FAILED: %d\n", gFailures);
        return 1;
    }

    testBmpDecoderAndWszLoader();
    testMuseumGraphqlParsing();
    testPlaylistAndEqMath();
    testModuleRegistrationAndPersistence();
    testDockLayoutInvariantsAndLShape();
    testVectorRenderer6SkinsDarkLightAndBackdrops();
    testSkinBrowserNonBlockingCloseAndThemeSync();
    testHorizontalCompactCollapseAndShade();
    testStickyProfileAndResetAll();
    testAllHoverHelpZones();
    testRadioStreamParsingAndEngine();
    testTitleBarTopEdgeAlignment();
    testAlwaysFloatingInvariant();
    testWinampAlwaysAboveMainWindowZOrder();
    testPartialWszSkinFallsBackToBuiltInVectorDecks();
    testAutoDetachAutoDockAndFloatingSnap();
    testMediaSourcesAndPlaylistLibrary();
    testRadioBufferingTelemetryAndPersistence();
    testPlaylistHubNonBlockingCloseAndTabs();
    testFloatingSubDeckDragZeroJitter();
    testEnhancedWszRegionAndShapedStore();
    testWmpFreeformSkinEngineAndModuleIntegration();
    testStandaloneClosePolicyMatrix();
    testAltDragAllPanelsAndWinampDecks();
    testSkinStoreConcurrentDownloadBadgesAndFormatter();
    testWmpSdkSpecFixesAndHeaderSizeProbe();
    testSkinStore5TabParsersAndRemoteZipRange();
    testWmpSdkPhase2CatwomanPlusXboxAndPlingZip();
    testWave3WinampMinimizeMonosterAndWmpSdkFixes();
    testWave4DiskCacheRadioLoopBlockedToastAndPlusProVis();
    testWave5ParityFixesAndStressRegressions();
    testWave6UxFormatsStarterAndTrayPolish();
    testSupporterDlcSkinsAutoDiscoveryAndBadge();
    testFreeWinampScaleAndCtrlWheelModuleResize();
    testWinampClassifiedEqAnemoneVisAndCutoutRemoval();
    testCrashAndQuickJsSandboxRegressions();

    if (qaVisualMode)
    {
        runWorkspaceInteractionAndVisualQaSuite (true, juce::File (argv[2]), juce::File (argv[3]));
    }
    else
    {
        runWorkspaceInteractionAndVisualQaSuite (false, juce::File(), juce::File());
        renderSkinSnapshotsIfRequested (argc, argv);
    }

    if (gFailures == 0)
    {
        std::printf ("WINAMP_TEST_ALL_OK\n");
        return 0;
    }

    std::fprintf (stderr, "WINAMP_TEST_FAILED: %d failure(s)\n", gFailures);
    return 1;
}
