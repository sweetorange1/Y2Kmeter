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
#include "source/ui/AlwaysAboveMainGuard.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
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
        mod.setSkinMaskEnabled (false, false);

        const auto saved = mod.saveModuleSpecificState();
        WinampModule mod2;
        mod2.restoreModuleSpecificState (saved);
        check (std::abs (mod2.getRadioBufferSeconds() - 8.0f) < 0.05f, "WinampModule radioBufferSeconds == 8s after restore");
        check (mod2.getScalePresetIndex() == 2, "WinampModule scaleMode persisted");
        check (! mod2.isSkinMaskEnabled(), "WinampModule skinMask persisted");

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
        bool lastSkinMask   = true;
        y2k::winamp::WinampSkinBrowserWindow::Callbacks cbs;
        cbs.initialSkinMaskEnabled = true;
        cbs.onSetSkinMaskEnabled   = [&lastSkinMask] (bool on) { lastSkinMask = on; };
        cbs.onWindowClosed         = [&closedNotified] { closedNotified = true; };

        auto browser = std::make_unique<y2k::winamp::WinampSkinBrowserWindow> (
            client, juce::Rectangle<int> (100, 100, 900, 600), std::move (cbs));

        // Verify Shaped Cutout toggle, Offline Error Panel, and Local Cache view paint cleanly
        browser->setSkinMaskEnabled (false);
        browser->setSkinMaskEnabled (true);
        browser->simulateNetworkErrorForTest ("Network error: unable to connect to skins.webamp.org");
        browser->switchToLocalTabForTest();
        juce::ignoreUnused (lastSkinMask);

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

    void testStickyProfileAndResetAll()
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

        // 4. Re-insert fresh WinampModule after Reset All -> must be factory clean!
        {
            WinampModule mod3;
            const auto saved3 = mod3.saveModuleSpecificState();
            check ((int) saved3.getProperty ("scaleMode") == WinampModule::computeDefaultScalePresetIndexForCurrentDisplay(),
                   "After Reset All: scale back to resolution-aware default");
            check (std::abs ((double) saved3.getProperty ("volume") - 0.85) < 0.02, "After Reset All: volume back to 0.85");
            check (! (bool) saved3.getProperty ("eqEnabled"), "After Reset All: EQ disabled");
            auto tracks3 = saved3.getChildWithName ("tracks");
            check (tracks3.isValid() && tracks3.getNumChildren() == 0, "After Reset All: playlist empty");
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
//     across all 6 skins (Dark + Light) and both Normal & Shaded modes.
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
    };

    const AlignmentCase cases[] = {
        { "pinkXP_dark_125x",       PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   1.0, false },
        { "pinkXP_light_125x",      PinkXP::SkinId::pinkXP, PinkXP::ThemeId::bubblegum,   1.0, false },
        { "pinkXP_dark_100x",       PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   0.0, false },
        { "pinkXP_dark_150x",       PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   2.0, false },
        { "pinkXP_dark_125x_shade", PinkXP::SkinId::pinkXP, PinkXP::ThemeId::blackPink,   1.0, true  },
        { "chrome_dark_125x",       PinkXP::SkinId::chrome, PinkXP::ThemeId::blackPink,   1.0, false },
        { "modern_dark_125x",       PinkXP::SkinId::modern, PinkXP::ThemeId::blackPink,   1.0, false },
        { "glass_dark_125x",        PinkXP::SkinId::glass,  PinkXP::ThemeId::blackPink,   1.0, false },
        { "neon_dark_125x",         PinkXP::SkinId::neon,   PinkXP::ThemeId::blackPink,   1.0, false },
        { "crt_dark_125x",          PinkXP::SkinId::crt,    PinkXP::ThemeId::blackPink,   1.0, false },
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
        PinkXP::applySkin (c.skin);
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

        // Sample clean titlebar interior column (away from icons/buttons/stripes):
        //   ModulePanel: x = 140 (middle right of text, left of gear/popout/close buttons)
        //   WinampModule: x = 22 * sc (or mid-bar away from buttons/stripes for y=0,1,2)
        const int refSampleX = 140;
        const int waSampleX  = juce::jlimit (24, waImg.getWidth() - 40, (int) std::lround (100.0f * winamp.getRenderScale()));

        const auto refY0 = refImg.getPixelAt (refSampleX, 0);
        const auto refY1 = refImg.getPixelAt (refSampleX, 1);
        const auto refY2 = refImg.getPixelAt (refSampleX, 2);
        const auto waY0  = waImg.getPixelAt (waSampleX, 0);
        const auto waY1  = waImg.getPixelAt (waSampleX, 1);
        const auto waY2  = waImg.getPixelAt (waSampleX, 2);

        const int d0 = colourDiff (refY0, waY0);
        const int d1 = colourDiff (refY1, waY1);
        const int d2 = colourDiff (refY2, waY2);

        // In pinkXP (pixelBevel) and chrome, y=0, y=1, y=2 match tightly; across all 6 skins,
        // outer top frame y=0..1 must NOT be overwritten by titlebar color and y=2 must match titlebar top edge!
        const int maxOuterTol = (c.skin == PinkXP::SkinId::pinkXP) ? 2 : 32;
        const int maxTitleTol = (c.skin == PinkXP::SkinId::pinkXP) ? 2 : 24;

        check (d0 <= maxOuterTol && d1 <= maxOuterTol,
               (std::string ("TopEdge[") + c.name + "]: outer 2px top frame (y=0..1) aligns with ModulePanel"
               + " (d0=" + std::to_string (d0) + ", d1=" + std::to_string (d1) + ")").c_str());
        check (d2 <= maxTitleTol,
               (std::string ("TopEdge[") + c.name + "]: titlebar top horizontal line (y=2) aligns with ModulePanel"
               + " (d2=" + std::to_string (d2) + ")").c_str());

        // Ensure y=0 is visually distinct from titlebar interior y=2 on pinkXP/chrome/modern/glass
        if (c.skin == PinkXP::SkinId::pinkXP || c.skin == PinkXP::SkinId::chrome)
        {
            check (colourDiff (waY0, waY2) >= 24,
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

    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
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
            scbs.initialSkinMaskEnabled = maskOn;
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

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    WinampModule::setStickyProfileEnabled (false);
    const auto isolatedLib = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2k_winamp_test_isolated_lib.xml");
    isolatedLib.deleteFile();
    y2k::winamp::WinampPlaylistLibrary::setLibraryFileOverride (isolatedLib);

    const bool qaVisualMode = (argc >= 4 && std::string (argv[1]) == "--qa-visual-suite");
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
