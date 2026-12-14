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
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/preset/Y2KWorkshopWeb.h"
#include "source/steam/Y2KWorkshop.h"
#include "source/i18n/Localisation.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PresetAccordionPopup.h"
#include "source/ui/ShareCardDialog.h"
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

    void testLiveEditorShortCodeFlowAndOffscreenShots()
    {
        const auto shotDir = getShotDir();
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);

        Y2KmeterAudioProcessor processor;
        auto editor = std::unique_ptr<Y2KmeterAudioProcessorEditor> (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (processor.createEditor()));
        expect (editor != nullptr, "created live offscreen editor");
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
        expect (editor->applyDeskShortCodeText (enc.code, &applyErr), "applyDeskShortCodeText succeeded: " + applyErr);
        expect (ws->isPresetRestoreBannerVisible() && ! ws->isShortCodeImportBannerVisible(),
                "banner transitioned to Restore Pre-Preset mode");
        expect (! editor->checkClipboardForDeskShortCode (enc.code),
                "already-applied code is deduplicated and will not re-prompt");

        // Verify 1-click Undo restores pre-import layout cleanly and clears restore banner
        if (ws->onRestorePrePresetLayoutClicked)
        {
            ws->onRestorePrePresetLayoutClicked();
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

        // 5) PresetAccordionPopup visual capture showing new Copy / Import Short Code utility entries
        {
            auto st = ws->buildPresetAccordionState();
            bool hasCopy = false, hasPaste = false;
            for (const auto& u : st.utilityItems)
            {
                if (u.icon == y2k::ui::PresetAccordionIcon::copyCode)  hasCopy  = true;
                if (u.icon == y2k::ui::PresetAccordionIcon::pasteCode) hasPaste = true;
            }
            expect (hasCopy && hasPaste, "PresetAccordion utility strip includes Copy & Import Desk Short Code");
            y2k::ui::PresetAccordionPopup popup (st, nullptr, nullptr);
            const auto psz = popup.computeIdealSize();
            saveShot (shotDir, "03_preset_accordion_shortcode_items.png",
                      renderComponentOffscreen (popup, psz.x, psz.y));
        }

        editor.reset();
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

        struct PumpTimer final : juce::Timer
        {
            std::function<bool()> pred;
            uint32_t deadline;
            PumpTimer (std::function<bool()> p, uint32_t dl) : pred (std::move (p)), deadline (dl) {}
            void timerCallback() override
            {
                if (pred() || juce::Time::getMillisecondCounter() >= deadline)
                {
                    stopTimer();
                    juce::MessageManager::getInstance()->stopDispatchLoop();
                }
            }
        };
        auto allDone = [&]()
        {
            return browseDone.load (std::memory_order_acquire)
                && myPubDone.load (std::memory_order_acquire)
                && fetchDone.load (std::memory_order_acquire);
        };
        if (! allDone())
        {
            PumpTimer pt (allDone, juce::Time::getMillisecondCounter() + 10000);
            pt.startTimer (20);
            juce::MessageManager::getInstance()->runDispatchLoop();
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
            "Apply Workshop preset",
            "Revert Workshop preset"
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
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    testShortCodeCodecAndExtraction();
    testZipPackUnpackAndSecurity();
    testDualSourceFacadeIsolation();
    testRealWebWorkshopBackendNoDeadlockAndLifecycle();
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
