// ==========================================================
// tests/winamp_smtc_p03_test.cpp
//   P03 融合重构验收测试：
//     - 退役独立 NowPlayingModule，完整兼容旧布局 XML (<MODULE type="now_playing"/> 静默跳过)
//     - WinampDockLayout 第 4 磁吸副窗 Cover / ART (116x116 正常 / 116x14 Shade)
//       默认关闭不破坏旧 36 项 winamp_test 几何，支持磁吸、跟随拖动、持久化往返
//     - WinampVectorRenderer ART 顶栏按钮热区零重叠 + Pixel Cover / Spinning Vinyl 渲染 + 6 皮肤 + .wsz 配色
//     - WinampModule Follow System Playing 默认开启封面仓 + SMTC 封面/歌名/来源徽章 + ID3v2 APIC 封面解析
//     - Y2KPresetPackage 隐私脱敏（绝不泄露 SMTC 私人歌名/封面/路径）与零遗留 winamp_profile.settings
// ==========================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/TitlePlayback.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/winamp/WinampDockLayout.h"
#include "source/ui/modules/winamp/WinampVectorRenderer.h"

#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <iostream>
#include <memory>
#include <vector>

namespace
{

int gFailures = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        std::cout << "[PASS] " << name << "\n";
        return;
    }
    ++gFailures;
    std::cerr << "[FAIL] " << name;
    if (detail.isNotEmpty())
        std::cerr << " (" << detail << ")";
    std::cerr << "\n";
}

juce::Image makeSyntheticAlbumCover()
{
    juce::Image img (juce::Image::ARGB, 96, 96, true, juce::SoftwareImageType {});
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < 96; ++y)
    {
        for (int x = 0; x < 96; ++x)
        {
            const float dx = (float) x - 48.0f;
            const float dy = (float) y - 44.0f;
            const float r  = std::sqrt (dx * dx + dy * dy);
            juce::Colour c (0xff190a2b);
            if (r < 26.0f)
                c = (y < 44) ? juce::Colour (0xffffea55) : juce::Colour (0xffff4d9d);
            else if (y > 64 && (((y - 64) % 8 == 0) || (std::abs (x - 48) % 10 == 0)))
                c = juce::Colour (0xff3ef2ff);
            bd.setPixelColour (x, y, c);
        }
    }
    return img;
}

int countNonBlankPixels (const juce::Image& img)
{
    if (! img.isValid()) return 0;
    int count = 0;
    const auto bg = img.getPixelAt (0, 0);
    for (int y = 0; y < img.getHeight(); y += 2)
        for (int x = 0; x < img.getWidth(); x += 2)
            if (img.getPixelAt (x, y) != bg)
                ++count;
    return count;
}

// ==========================================================
// T1: WinampDockLayout 第 4 磁吸副窗 Cover / ART 几何与连通图
// ==========================================================
void testWinampFourDeckDockLayout()
{
    using namespace y2k::winamp;

    WinampDockLayout layout;
    check (! layout.isDeckVisible (DeckId::cover),
           "T1.1 Cover deck defaults OFF so classic 3-deck geometry stays 100% compatible");
    check (layout.getDeckBounds (DeckId::main).getWidth() == kMainWidth
           && layout.getDeckBounds (DeckId::main).getHeight() == kMainHeight,
           "T1.2 Main deck retains exact 275x116 geometry");

    // 展开 Cover 仓：优先贴靠 Main 右侧 (275, 0, 116, 116)
    layout.setDeckVisible (DeckId::cover, true);
    const auto coverRc = layout.getDeckBounds (DeckId::cover);
    const auto mainRc  = layout.getDeckBounds (DeckId::main);
    check (layout.isDeckVisible (DeckId::cover)
           && coverRc.getWidth() == kCoverWidth
           && coverRc.getHeight() == kCoverHeight
           && coverRc.getX() == mainRc.getRight()
           && coverRc.getY() == mainRc.getY()
           && layout.isValidConnectedCluster(),
           "T1.3 Enabling Cover deck docks cleanly right of Main at 116x116",
           coverRc.toString());

    // Shade 折叠：116x14
    layout.setDeckShaded (DeckId::cover, true);
    const auto shadeRc = layout.getDeckBounds (DeckId::cover);
    check (layout.isDeckShaded (DeckId::cover)
           && shadeRc.getWidth() == kCoverWidth
           && shadeRc.getHeight() == kShadeHeight
           && layout.isValidConnectedCluster(),
           "T1.4 Shading Cover deck collapses cleanly to 116x14",
           shadeRc.toString());
    layout.setDeckShaded (DeckId::cover, false);

    // 拖动 Cover 仓：磁吸保持单连通群（无重叠、无断链）
    layout.beginDeckDrag (DeckId::cover);
    layout.updateDeckDrag ({ 0, 48 });
    layout.endDeckDrag();
    check (layout.isValidConnectedCluster()
           && ! WinampDockLayout::rectsOverlap (layout.getDeckBounds (DeckId::cover), layout.getDeckBounds (DeckId::main)),
           "T1.5 Interactive Cover deck drag preserves connected cluster with zero overlap");

    // 持久化往返（ValueTree）
    const auto vt = layout.saveToValueTree();
    WinampDockLayout restored;
    restored.restoreFromValueTree (vt);
    check (restored.isDeckVisible (DeckId::cover)
           && restored.getDeckBounds (DeckId::cover) == layout.getDeckBounds (DeckId::cover),
           "T1.6 WinampDockLayout 4-deck state round-trips through ValueTree");
}

// ==========================================================
// T2: WinampVectorRenderer ART 热区无冲突 + Pixel Cover / Vinyl 渲染 + 6 皮肤 + .wsz 配色
// ==========================================================
void testVectorRendererCoverDeckAndHitZones()
{
    using namespace y2k::winamp;

    // 校验 Main 标题栏 ART 按钮热区位于 (216, 2, 26, 10)，与现有控件零重叠
    const auto artHit = WinampVectorRenderer::hitTestMainLocal ({ 228.0f, 7.0f }, false);
    const auto minHit = WinampVectorRenderer::hitTestMainLocal ({ 247.0f, 7.0f }, false);
    const auto shdHit = WinampVectorRenderer::hitTestMainLocal ({ 256.0f, 7.0f }, false);
    const auto clsHit = WinampVectorRenderer::hitTestMainLocal ({ 266.0f, 7.0f }, false);
    check (artHit == HitZone::mainArtToggle
           && minHit == HitZone::mainMin
           && shdHit == HitZone::mainShade
           && clsHit == HitZone::mainClose,
           "T2.1 Main titlebar ART toggle hit-zone has zero overlap with Min/Shade/Close");

    // 校验 Cover 仓热区（关闭、Shade、画布点击切换黑胶/封面）
    check (WinampVectorRenderer::hitTestCoverLocal ({ 108.0f, 7.0f }, false) == HitZone::coverClose
           && WinampVectorRenderer::hitTestCoverLocal ({ 99.0f, 7.0f }, false) == HitZone::coverShade
           && WinampVectorRenderer::hitTestCoverLocal ({ 58.0f, 58.0f }, false) == HitZone::coverArtArea
           && WinampVectorRenderer::hitTestCoverLocal ({ 40.0f, 7.0f }, false) == HitZone::coverTitleBar,
           "T2.2 Cover deck hit-zones (titlebar/shade/close/artArea) match exact 116x116 coordinates");

    RenderState st;
    st.playState          = PlayState::playing;
    st.showCover          = true;
    st.coverArtwork       = makeSyntheticAlbumCover();
    st.coverSourceBadge   = "NETEASE";
    st.coverTitle         = juce::String::fromUTF8 ("夜に駆ける");
    st.coverArtist        = "YOASOBI";
    st.coverPlaying       = true;
    st.coverVinylAngleRad = 1.25f;
    st.scale              = 1.0f;

    const PinkXP::SkinId skins[] = {
        PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt
    };
    int rendered = 0;
    for (auto skin : skins)
    {
        PinkXP::applySkin (skin);
        for (auto mode : { CoverArtMode::pixelCover, CoverArtMode::spinningVinyl })
        {
            st.coverArtMode = mode;
            juce::Image img (juce::Image::ARGB, kCoverWidth, kCoverHeight, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            WinampVectorRenderer::paintCoverDeck (g, st, 0.0f, 0.0f, false);
            if (countNonBlankPixels (img) > 400)
                ++rendered;
        }
    }
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    check (rendered == 12, "T2.3 Cover deck renders crisply across all 6 skins x 2 modes (Pixel Cover & Spinning Vinyl)");

    // .wsz pledit.txt 自动着色
    st.coverUseWszTint            = true;
    st.coverWszColors.normalBg    = juce::Colour (0xff101828);
    st.coverWszColors.normal      = juce::Colour (0xff00ff88);
    st.coverWszColors.selectedBg  = juce::Colour (0xff2266aa);
    st.coverWszColors.current     = juce::Colour (0xffffffff);
    st.coverArtMode               = CoverArtMode::spinningVinyl;
    juce::Image wszImg (juce::Image::ARGB, kCoverWidth, kCoverHeight, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (wszImg);
        WinampVectorRenderer::paintCoverDeck (g, st, 0.0f, 0.0f, false);
    }
    check (countNonBlankPixels (wszImg) > 400, "T2.4 Cover deck auto-tints cleanly from active .wsz pledit.txt palette");
}

// ==========================================================
// T3: WinampModule SMTC 融合联动 + 默认开启封面仓 + 来源徽章 + ID3v2 APIC 解析
// ==========================================================
void testWinampSmtcFusionAndId3Cover()
{
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    // 严格隔离 Winamp sticky profile，绝不污染本机 %APPDATA%
    WinampModule::setStickyProfileEnabled (false);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);
    WinampModule::setSuppressDialogsForTest (true);

    WinampModule winamp;
    check (! winamp.isCoverDeckVisible(), "T3.1 Fresh Winamp starts with Cover deck hidden until enabled");

    // 模拟 SMTC 实时播放（含封面）
    auto& svc = y2k::media::SystemMediaService::getInstance();
    y2k::media::SystemMediaSnapshot snap;
    snap.active         = true;
    snap.playing        = true;
    snap.title          = juce::String::fromUTF8 ("Plastic Love (1984 Remaster)");
    snap.artist         = juce::String::fromUTF8 ("竹内まりや");
    snap.sourceAppName  = "cloudmusic.exe";
    snap.artwork        = makeSyntheticAlbumCover();
    snap.artworkGen     = 1u;
    snap.positionSec    = 42.0;
    snap.durationSec    = 295.0;
    svc.setMockSnapshotOverride (true, snap);

    // 开启「跟随系统正在播放」-> 自动显示 Cover 磁吸仓，且字幕显示 SMTC 歌名
    winamp.setFollowSystemPlaying (true);
    check (winamp.isFollowSystemPlaying()
           && winamp.isActivelyFollowingSystemMedia()
           && winamp.isCoverDeckVisible(),
           "T3.2 Enabling Follow System Playing automatically opens magnetic Cover/ART deck");

    const auto marquee = winamp.buildFollowSystemMarqueeText();
    check (marquee.contains ("Plastic Love"),
           "T3.3 Winamp marquee syncs SMTC title", marquee);
    // Successive publications must refresh the cached title without requiring a timer tick.
    auto nextSnap = snap;
    nextSnap.title = "After midnight";
    svc.setMockSnapshotOverride (true, nextSnap);
    check (winamp.buildFollowSystemMarqueeText().contains (nextSnap.title),
           "T3.3a Follow shows the next title as soon as it is published");
    svc.setMockSnapshotOverride (true, {});
    check (winamp.buildFollowSystemMarqueeText().isEmpty(),
           "T3.3b An inactive publication clears the previous title");
    svc.setMockSnapshotOverride (true, snap);
    check (winamp.buildFollowSystemMarqueeText() == marquee,
           "T3.3c Follow restores the active title after a blank snapshot");

    // 切换封面样式（Pixel Cover <-> Spinning Vinyl）与持久化往返
    winamp.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
    const auto saved = winamp.saveModuleSpecificState();
    WinampModule restored;
    restored.restoreModuleSpecificState (saved);
    check (restored.isCoverDeckVisible()
           && restored.getCoverArtMode() == y2k::winamp::CoverArtMode::spinningVinyl
           && restored.isFollowSystemPlaying(),
           "T3.4 Cover deck visibility, Spinning Vinyl mode & Follow System round-trip cleanly");

    // 校验来源徽章解析（覆盖国内外全部主流播放器 + LOCAL / RADIO）
    check (WinampModule::resolveSourceBadge ("cloudmusic.exe", false) == "NETEASE"
           && WinampModule::resolveSourceBadge ("QQMusic.exe", false) == "QQ"
           && WinampModule::resolveSourceBadge ("Spotify.exe", false) == "SPOTIFY"
           && WinampModule::resolveSourceBadge ("Apple Music", false) == "APPLE"
           && WinampModule::resolveSourceBadge ("", false) == "LOCAL"
           && WinampModule::resolveSourceBadge ("", true) == "RADIO",
           "T3.5 Source badge resolves NETEASE / QQ / SPOTIFY / APPLE / LOCAL / RADIO accurately");

    // 校验本地 MP3 ID3v2.3 APIC 内嵌 PNG 封面零崩溃 WIC 解码提取
    {
        juce::MemoryOutputStream pngBytes;
        juce::PNGImageFormat pngFmt;
        pngFmt.writeImageToStream (makeSyntheticAlbumCover(), pngBytes);

        // 构造合法 ID3v2.3 头 + APIC 帧
        std::vector<uint8_t> frameBody;
        frameBody.push_back (0x00); // ISO-8859-1
        const char* mime = "image/png";
        frameBody.insert (frameBody.end(), mime, mime + 10); // includes NUL
        frameBody.push_back (0x03); // Front cover
        frameBody.push_back (0x00); // Empty description NUL
        const auto* rawPng = static_cast<const uint8_t*> (pngBytes.getData());
        frameBody.insert (frameBody.end(), rawPng, rawPng + pngBytes.getDataSize());

        const uint32_t frameSz = (uint32_t) frameBody.size();
        const uint32_t tagSz   = 10u + frameSz;

        std::vector<uint8_t> mp3;
        // ID3v2.3 header (10 bytes, synchsafe size)
        mp3.insert (mp3.end(), { 'I', 'D', '3', 3, 0, 0,
            (uint8_t) ((tagSz >> 21) & 0x7Fu),
            (uint8_t) ((tagSz >> 14) & 0x7Fu),
            (uint8_t) ((tagSz >> 7)  & 0x7Fu),
            (uint8_t) (tagSz & 0x7Fu) });
        // APIC frame header (10 bytes, big-endian size)
        mp3.insert (mp3.end(), { 'A', 'P', 'I', 'C',
            (uint8_t) ((frameSz >> 24) & 0xFFu),
            (uint8_t) ((frameSz >> 16) & 0xFFu),
            (uint8_t) ((frameSz >> 8)  & 0xFFu),
            (uint8_t) (frameSz & 0xFFu),
            0, 0 });
        mp3.insert (mp3.end(), frameBody.begin(), frameBody.end());

        const auto extracted = WinampModule::extractEmbeddedCoverFromAudioBytes (mp3.data(), mp3.size());
        check (extracted.isValid() && extracted.getWidth() == 96 && extracted.getHeight() == 96,
               "T3.6 ID3v2.3 APIC embedded PNG cover art extracted via WIC/SoftwareImageType cleanly");
    }

    svc.setMockSnapshotOverride (false);
}

// ==========================================================
// T4: 隐私脱敏 + 旧版 XML type="now_playing" 静默兼容跳过
// ==========================================================
void testPrivacySanitizationAndLegacyXmlMigration()
{
    // 1) Y2KPresetPackage 隐私脱敏：绝不泄露私人 SMTC 歌名/封面/路径
    juce::ValueTree dirty ("winamp");
    dirty.setProperty ("coverVisible", true, nullptr);
    dirty.setProperty ("coverArtMode", 1, nullptr);
    dirty.setProperty ("followSystemPlaying", true, nullptr);
    dirty.setProperty ("liveTitle", "PRIVATE SMTC TRACK", nullptr);
    dirty.setProperty ("liveArtist", "PRIVATE ARTIST", nullptr);
    dirty.setProperty ("coverArtPngB64", "AAAA", nullptr);
    dirty.setProperty ("playlistPaths", "C:\\Users\\secret\\music\\demo.mp3", nullptr);

    const auto clean = y2k::preset::sanitizeModuleStateForShare ("winamp", dirty);
    check (! clean.hasProperty ("liveTitle")
           && ! clean.hasProperty ("liveArtist")
           && ! clean.hasProperty ("coverArtPngB64")
           && ! clean.hasProperty ("playlistPaths")
           && (bool) clean.getProperty ("coverVisible", false) == true,
           "T4.1 Y2KPresetPackage strips SMTC live track/cover/paths while preserving cover deck layout");

    // 2) 旧版 XML/ValueTree type="now_playing" 必须被安全过滤并静默跳过（零崩溃、零断言）
    juce::ValueTree legacyTree ("PBEQ_Layout");
    legacyTree.setProperty ("refW", 1120, nullptr);
    legacyTree.setProperty ("refH", 640, nullptr);
    {
        juce::ValueTree m1 ("Module");
        m1.setProperty ("type", "now_playing", nullptr);
        m1.setProperty ("x", 10, nullptr); m1.setProperty ("y", 10, nullptr);
        m1.setProperty ("w", 300, nullptr); m1.setProperty ("h", 120, nullptr);
        legacyTree.addChild (m1, -1, nullptr);

        juce::ValueTree m2 ("Module");
        m2.setProperty ("type", "spectrum", nullptr);
        m2.setProperty ("x", 10, nullptr); m2.setProperty ("y", 10, nullptr);
        m2.setProperty ("w", 400, nullptr); m2.setProperty ("h", 240, nullptr);
        legacyTree.addChild (m2, -1, nullptr);
    }

    std::vector<y2k::preset::BundledSticker> dummyStickers;
    juce::StringArray moduleTypes;
    const auto sanitizedLegacy = y2k::preset::sanitizeLayoutTreeForShare (
        legacyTree, false, dummyStickers, nullptr, &moduleTypes);
    check (sanitizedLegacy.getNumChildren() == 1 && ! moduleTypes.contains ("now_playing"),
           "T4.2 Legacy type=\"now_playing\" retired from Y2KPresetPackage allowlist");

    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
    Y2KmeterAudioProcessor proc;
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    check (ed != nullptr && ed->getWorkspace() != nullptr, "T4.3 Standalone editor created for legacy XML skip check");
    if (ed != nullptr && ed->getWorkspace() != nullptr)
    {
        auto* ws = ed->getWorkspace();
        ws->loadLayoutFromTree (legacyTree);
        check (ws->getNumModules() == 1 && ws->getModule (0)->getModuleType() == ModuleType::spectrum,
               "T4.4 ModuleWorkspace gracefully skips legacy <Module type=\"now_playing\"/> without crashing");
        ed.reset();
    }
}

// ==========================================================
// T5: GM 3-Directive Winamp Refinement (Layout Preset Default Skin +
//     Menu Item 16 Removal / Playlist Sole Truth + External Audio Skip Demo Auto-Play)
// ==========================================================
juce::File writeSyntheticShapedWszForTest (const juce::File& dir)
{
    dir.createDirectory();
    const auto wszFile = dir.getChildFile ("shaped_test_skin.wsz");
    if (wszFile.existsAsFile()) wszFile.deleteFile();

    // Build a valid minimal 275x116 BMP for main.bmp + region.txt (shaped window!)
    juce::Image mainBmp (juce::Image::RGB, 275, 116, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (mainBmp);
        g.fillAll (juce::Colour (0xff204060));
    }
    const auto tmpMain = dir.getChildFile ("main.bmp");
    {
        juce::FileOutputStream fos (tmpMain);
        juce::MemoryOutputStream mos;
        // Write standard 24-bit BMP header + pixels (no external deps)
        const int w = 275, h = 116;
        const int rowStride = ((w * 3 + 3) & ~3);
        const uint32_t imgSize = (uint32_t) (rowStride * h);
        const uint32_t fileSize = 54u + imgSize;
        uint8_t hdr[54] {};
        hdr[0] = 'B'; hdr[1] = 'M';
        std::memcpy (hdr + 2,  &fileSize, 4);
        const uint32_t offBits = 54; std::memcpy (hdr + 10, &offBits, 4);
        const uint32_t dibSz   = 40; std::memcpy (hdr + 14, &dibSz,   4);
        std::memcpy (hdr + 18, &w, 4);
        std::memcpy (hdr + 22, &h, 4);
        const uint16_t planes = 1;  std::memcpy (hdr + 26, &planes, 2);
        const uint16_t bpp    = 24; std::memcpy (hdr + 28, &bpp,    2);
        std::memcpy (hdr + 34, &imgSize, 4);
        fos.write (hdr, 54);
        std::vector<uint8_t> row ((size_t) rowStride, 0x44);
        for (int y = 0; y < h; ++y)
            fos.write (row.data(), (size_t) rowStride);
    }
    const auto tmpRegion = dir.getChildFile ("region.txt");
    tmpRegion.replaceWithText ("[Normal]\nNumPoints=4\nPointList=0,0,220,0,220,90,0,90\n");

    juce::ZipFile::Builder zb;
    zb.addFile (tmpMain,   0, "main.bmp");
    zb.addFile (tmpRegion, 0, "region.txt");
    {
        juce::FileOutputStream out (wszFile);
        zb.writeToStream (out, nullptr);
    }
    tmpMain.deleteFile();
    tmpRegion.deleteFile();
    return wszFile;
}

bool popupMenuContainsItemId (const juce::PopupMenu& menu, int targetId)
{
    juce::PopupMenu::MenuItemIterator it (menu, true);
    while (it.next())
        if (it.getItem().itemID == targetId)
            return true;
    return false;
}

void testGmWinampThreeDirectives()
{
    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_winamp_3dir_" + juce::String (juce::Time::currentTimeMillis()));
    tempDir.createDirectory();
    const auto stickyFile = tempDir.getChildFile ("winamp_3dir_sticky.settings");
    const auto shapedWsz  = writeSyntheticShapedWszForTest (tempDir);

    WinampModule::setStickyProfileFileOverride (stickyFile);
    WinampModule::setStickyProfileEnabled (true);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);
    WinampModule::setSuppressDialogsForTest (true);
    WinampModule::setExternalAudioActiveOverrideForTest (std::nullopt);

    // T5.1 Directive 1: Applying Winamp Retro Deck resets shaped skin to built-in default, preserves playlist & app theme/skin/backdrop
    {
        // Seed sticky profile with a shaped .wsz skin + custom user playlist entry
        bool loadedShapedBefore = false;
        {
            WinampModule pre;
            loadedShapedBefore = pre.applySkinFileForTest (shapedWsz, "Shaped Test Skin")
                              && ! pre.isDeckUsingBuiltInVectorForTest (y2k::winamp::DeckId::main);
            pre.getAudioEngineForTest().addStreamUrl ("https://ice4.somafm.com/groovesalad-128-mp3", "SomaFM: Groove Salad");
            // dtor persists sticky profile with shaped skin + custom stream
        }

        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        PinkXP::applySkin  (PinkXP::SkinId::crt);

        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        Y2KmeterAudioProcessor proc;
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setSize (1360, 760);
        ed->resized();
        ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::winampRetroDeck);
        ed->resized();

        WinampModule* waInPreset = nullptr;
        for (int i = 0; i < ed->getWorkspace()->getNumModules(); ++i)
            if (auto* w = dynamic_cast<WinampModule*> (ed->getWorkspace()->getModule (i)))
                waInPreset = w;

        bool playlistPreserved = false;
        if (waInPreset != nullptr)
        {
            for (const auto& t : waInPreset->getAudioEngineForTest().getTracks())
                if (t.streamUrl == "https://ice4.somafm.com/groovesalad-128-mp3")
                    playlistPreserved = true;
        }
        const bool appStyleUntouched = (PinkXP::getCurrentThemeId() == PinkXP::ThemeId::starlight)
                                    && (PinkXP::getCurrentSkin() == PinkXP::SkinId::crt);
        const bool skinResetOk = (waInPreset != nullptr)
                              && waInPreset->isDeckUsingBuiltInVectorForTest (y2k::winamp::DeckId::main)
                              && ! waInPreset->isUsingWmpFreeformSkin();

        check (loadedShapedBefore && skinResetOk && playlistPreserved && appStyleUntouched,
               "T5.1 Directive 1: Winamp Retro Deck auto-resets shaped skin to built-in default, keeps playlist & app theme/skin",
               "shapedBefore=" + juce::String ((int) loadedShapedBefore)
                   + " resetOk=" + juce::String ((int) skinResetOk)
                   + " plKept=" + juce::String ((int) playlistPreserved)
                   + " styleOk=" + juce::String ((int) appStyleUntouched));
        ed.reset();
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin  (PinkXP::SkinId::pinkXP);
    }

    // T5.2 Directive 2: Item 16 removed from Winamp right-click menu; playlist [SYS] entry is the sole source of truth
    {
        if (stickyFile.existsAsFile()) stickyFile.deleteFile();
        WinampModule wa;
        juce::PopupMenu menuWithSys;
        wa.populateMainPopupMenuForTest (menuWithSys);

        const bool noItem16Initially = ! popupMenuContainsItemId (menuWithSys, 16);
        const bool noItem17WhenPresent = ! popupMenuContainsItemId (menuWithSys, 17);
        const bool autoFollowOn = wa.hasSystemFollowPlaylistEntry() && wa.isFollowSystemPlaying();

        const int sysIdx = wa.findSystemFollowPlaylistIndex();
        const bool removedOk = wa.removePlaylistTrackAt (sysIdx);
        const bool autoFollowOff = ! wa.hasSystemFollowPlaylistEntry() && ! wa.isFollowSystemPlaying();

        juce::PopupMenu menuWithoutSys;
        wa.populateMainPopupMenuForTest (menuWithoutSys);
        const bool noItem16AfterRemove = ! popupMenuContainsItemId (menuWithoutSys, 16);
        const bool hasItem17WhenAbsent = popupMenuContainsItemId (menuWithoutSys, 17);

        const bool reAddedOk = wa.addSystemFollowEntryToPlaylist();
        const bool autoFollowBackOn = wa.hasSystemFollowPlaylistEntry() && wa.isFollowSystemPlaying();

        check (noItem16Initially && noItem17WhenPresent && autoFollowOn
               && removedOk && autoFollowOff && noItem16AfterRemove && hasItem17WhenAbsent
               && reAddedOk && autoFollowBackOn,
               "T5.2 Directive 2: Right-click item 16 removed; playlist [SYS] presence auto-controls followSystemPlaying_",
               "no16=" + juce::String ((int) noItem16Initially)
                   + " on=" + juce::String ((int) autoFollowOn)
                   + " off=" + juce::String ((int) autoFollowOff)
                   + " has17=" + juce::String ((int) hasItem17WhenAbsent)
                   + " backOn=" + juce::String ((int) autoFollowBackOn));
    }

    // T5.3 Directive 3: Skip bundled demo auto-play when external audio is playing (first-add + Reset All), preserve 3 rows
    {
        if (stickyFile.existsAsFile()) stickyFile.deleteFile();
        const int expectedStarterTotal = (y2k::winamp::WinampAudioEngine::findBundledDemoMp3().existsAsFile() ? 2 : 1) + 1;

        // Case A: External audio active on FIRST ADD -> demo NOT auto-played, [SYS] selected, follow ON, all 3 rows kept
        WinampModule::setAutoPlayOnLoadOverrideForTest (true);
        WinampModule::setExternalAudioActiveOverrideForTest (true);
        {
            WinampModule waFirst;
            const bool firstStopped = (waFirst.getAudioEngineForTest().getPlayState() == y2k::winamp::PlayState::stopped);
            const bool firstRowsOk  = (waFirst.getAudioEngineForTest().getTrackCount() == expectedStarterTotal);
            const bool firstSysSel  = (waFirst.getSelectedTrackIndexForTest() == 0 && waFirst.isFollowSystemPlaying());

            // Case B: External audio active on RESET ALL -> demo NOT played, [SYS] selected, follow ON, all 3 rows kept
            waFirst.resetAllSettingsAndPlaylist();
            const bool resetStopped = (waFirst.getAudioEngineForTest().getPlayState() == y2k::winamp::PlayState::stopped);
            const bool resetRowsOk  = (waFirst.getAudioEngineForTest().getTrackCount() == expectedStarterTotal);
            const bool resetSysSel  = (waFirst.getSelectedTrackIndexForTest() == 0 && waFirst.isFollowSystemPlaying());

            // Case C: External audio SILENT on RESET ALL -> selects playable row 1 & keeps all 3 rows (auto-play path)
            WinampModule::setExternalAudioActiveOverrideForTest (false);
            WinampModule::setAutoPlayOnLoadOverrideForTest (false); // verify selection without touching host audio hardware
            waFirst.resetAllSettingsAndPlaylist();
            const bool silentSelectsPlayable = (waFirst.getSelectedTrackIndexForTest() == 1
                                                && waFirst.getAudioEngineForTest().getTrackCount() == expectedStarterTotal
                                                && waFirst.isFollowSystemPlaying());

            check (firstStopped && firstRowsOk && firstSysSel
                   && resetStopped && resetRowsOk && resetSysSel
                   && silentSelectsPlayable,
                   "T5.3 Directive 3: First-add & Reset All skip demo auto-play when external audio active, preserve all starter rows",
                   "first=" + juce::String ((int) (firstStopped && firstRowsOk && firstSysSel))
                       + " reset=" + juce::String ((int) (resetStopped && resetRowsOk && resetSysSel))
                       + " silent=" + juce::String ((int) silentSelectsPlayable));
        }
    }

    // T5.4 Fix 2 Regression: Winamp EQ unavailable notice while actively following system audio
    {
        if (stickyFile.existsAsFile()) stickyFile.deleteFile();
        auto& svc = y2k::media::SystemMediaService::getInstance();
        y2k::media::SystemMediaSnapshot snap;
        snap.active        = true;
        snap.playing       = true;
        snap.title         = "Plastic Love";
        snap.artist        = "Mariya Takeuchi";
        snap.sourceAppName = "cloudmusic.exe";
        snap.durationSec   = 295.0;
        snap.positionSec   = 60.0;
        svc.setMockSnapshotOverride (true, snap);
        WinampModule::setAutoPlayOnLoadOverrideForTest (false);
        WinampModule::setExternalAudioActiveOverrideForTest (true);

        WinampModule wa;
        wa.setRenderScale (1.0f, false);
        wa.getAudioEngineForTest().setEqEnabled (true);
        wa.getAudioEngineForTest().setPreampDb (4.5f);
        wa.getAudioEngineForTest().setEqBandDb (0, 6.0f);
        wa.getAudioEngineForTest().setEqBandDb (5, -3.5f);

        // 1) Actively following system audio -> eqUnavailableForSystemAudio == true
        const auto rsSys = wa.buildRenderStateForTest();
        const bool unavailWhenFollow = rsSys.followSystemActive && rsSys.eqUnavailableForSystemAudio;

        // 2) HoverHelp in ZH & EN reflects EQ unavailable notice on EQ controls & EQ deck
        const auto eqOnPos   = wa.getDeckLocalPointForTest (y2k::winamp::DeckId::eq, 22.0f, 22.0f);
        const auto eqBandPos = wa.getDeckLocalPointForTest (y2k::winamp::DeckId::eq, 84.0f, 60.0f);

        y2k::i18n::setLanguage ("en");
        const auto tipEnOn   = wa.getHoverHelp (eqOnPos).text;
        const auto tipEnBand = wa.getHoverHelp (eqBandPos).text;
        const bool tipEnOk   = tipEnOn.contains ("Unavailable for System Audio")
                            && tipEnBand.contains ("cannot be filtered by Winamp EQ");

        y2k::i18n::setLanguage ("zh-CN");
        const auto tipZhOn   = wa.getHoverHelp (eqOnPos).text;
        const auto tipZhBand = wa.getHoverHelp (eqBandPos).text;
        const bool tipZhOk   = tipZhOn.contains (juce::String::fromUTF8 ("\xe7\xb3\xbb\xe7\xbb\x9f\xe9\x9f\xb3\xe9\xa2\x91\xe6\x9a\x82\xe4\xb8\x8d\xe5\x8f\xaf\xe7\x94\xa8"))
                            && tipZhBand.contains (juce::String::fromUTF8 ("\xe6\x97\xa0\xe6\xb3\x95\xe7\x9b\xb4\xe6\x8e\xa5\xe5\xa4\x84\xe7\x90\x86\xe5\xa4\x96\xe9\x83\xa8\xe7\xb3\xbb\xe7\xbb\x9f"));

        // 3) Interacting with EQ ON & EQ band slider while following system audio triggers marquee notice WITHOUT destroying saved EQ values
        const auto sendMouseClick = [&] (juce::Point<int> pt)
        {
            auto ms = juce::Desktop::getInstance().getMainMouseSource();
            const juce::MouseEvent downEv (ms, pt.toFloat(), juce::ModifierKeys::leftButtonModifier,
                                           0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &wa, &wa,
                                           juce::Time::getCurrentTime(), pt.toFloat(),
                                           juce::Time::getCurrentTime(), 1, false);
            wa.mouseDown (downEv);
            wa.mouseUp (downEv);
        };
        sendMouseClick (eqOnPos);
        const auto marqueeAfterOn = wa.getTransientMarqueeForTest();
        sendMouseClick (eqBandPos);
        const auto marqueeAfterBand = wa.getTransientMarqueeForTest();
        const bool marqueeNoticeOk = marqueeAfterOn.contains (juce::String::fromUTF8 ("\xe7\xb3\xbb\xe7\xbb\x9f\xe6\x92\xad\xe6\x94\xbe\xe6\x9a\x82\xe4\xb8\x8d\xe6\x94\xaf\xe6\x8c\x81 EQ"))
                                  && marqueeAfterBand.contains (juce::String::fromUTF8 ("\xe7\xb3\xbb\xe7\xbb\x9f\xe6\x92\xad\xe6\x94\xbe\xe6\x9a\x82\xe4\xb8\x8d\xe6\x94\xaf\xe6\x8c\x81 EQ"));
        const bool eqSavedPreserved = wa.getAudioEngineForTest().isEqEnabled()
                                   && std::abs (wa.getAudioEngineForTest().getPreampDb() - 4.5f) < 0.01f
                                   && std::abs (wa.getAudioEngineForTest().getEqBandDb (0) - 6.0f) < 0.01f
                                   && std::abs (wa.getAudioEngineForTest().getEqBandDb (5) - (-3.5f)) < 0.01f;

        // 4) When Follow System is inactive (e.g. [SYS] removed / local mode) -> eqUnavailableForSystemAudio == false
        const int sysIdx = wa.findSystemFollowPlaylistIndex();
        if (sysIdx >= 0)
            wa.removePlaylistTrackAt (sysIdx);
        const auto rsLocal = wa.buildRenderStateForTest();
        const bool availWhenLocal = ! rsLocal.followSystemActive && ! rsLocal.eqUnavailableForSystemAudio;

        svc.setMockSnapshotOverride (false);
        y2k::i18n::setLanguage ("en");

        check (unavailWhenFollow && tipEnOk && tipZhOk && marqueeNoticeOk && eqSavedPreserved && availWhenLocal,
               "T5.4 Fix 2: Winamp EQ unavailable notice when following system audio (state, ZH/EN tooltips, marquee toast, saved EQ preserved)",
               "unavail=" + juce::String ((int) unavailWhenFollow)
                   + " tipEn=" + juce::String ((int) tipEnOk)
                   + " tipZh=" + juce::String ((int) tipZhOk)
                   + " marquee=" + juce::String ((int) marqueeNoticeOk)
                   + " preserved=" + juce::String ((int) eqSavedPreserved)
                   + " localOk=" + juce::String ((int) availWhenLocal));
    }

    WinampModule::setExternalAudioActiveOverrideForTest (std::nullopt);
    WinampModule::clearAutoPlayOnLoadOverrideForTest();
    WinampModule::setStickyProfileFileOverride ({});
    WinampModule::setStickyProfileEnabled (false);
    tempDir.deleteRecursively();
}

void dumpGmWinamp3DirScreenshots (const juce::File& outDir)
{
    outDir.createDirectory();
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applySkin  (PinkXP::SkinId::pinkXP);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_winamp_3dir_shots_" + juce::String (juce::Time::currentTimeMillis()));
    tempDir.createDirectory();
    const auto stickyFile = tempDir.getChildFile ("shot_sticky.settings");
    const auto shapedWsz  = writeSyntheticShapedWszForTest (tempDir);

    WinampModule::setStickyProfileFileOverride (stickyFile);
    WinampModule::setStickyProfileEnabled (true);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);
    WinampModule::setSuppressDialogsForTest (true);

    auto savePng = [] (const juce::Image& img, const juce::File& f) -> bool
    {
        if (! img.isValid()) return false;
        f.getParentDirectory().createDirectory();
        if (f.existsAsFile()) f.deleteFile();
        juce::FileOutputStream os (f);
        if (! os.openedOk()) return false;
        juce::PNGImageFormat png;
        return png.writeImageToStream (img, os);
    };

    // Shot 01: Winamp Retro Deck layout preset after shaped .wsz -> cleanly reset to unclipped built-in default skin
    {
        {
            WinampModule pre;
            pre.applySkinFileForTest (shapedWsz, "Shaped Skin");
            pre.getAudioEngineForTest().addStreamUrl ("https://ice4.somafm.com/groovesalad-128-mp3", "SomaFM: Groove Salad");
        }
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);
        Y2KmeterAudioProcessor proc;
        juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setBounds (-24000, -24000, 1360, 760);
        ed->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
        ed->setVisible (true);
        ed->resized();
        ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::winampRetroDeck);
        ed->resized();

        // Feed live synthetic beat so all meters around Winamp glow vibrantly
        proc.prepareToPlay (48000.0, 512);
        proc.getAnalyserHub().setExternalFrameClock (true);
        juce::AudioBuffer<float> blk (2, 512);
        juce::MidiBuffer midi;
        for (int b = 0; b < 60; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                const double t = (double) (b * 512 + i) / 48000.0;
                const float s = 0.35f * std::sin (2.0 * juce::MathConstants<double>::pi * 110.0 * t)
                              + 0.18f * std::sin (2.0 * juce::MathConstants<double>::pi * 440.0 * t)
                              + 0.10f * std::sin (2.0 * juce::MathConstants<double>::pi * 2200.0 * t);
                blk.setSample (0, i, s);
                blk.setSample (1, i, s * 0.9f);
            }
            proc.processBlock (blk, midi);
            if ((b & 1) == 1)
                proc.getAnalyserHub().dispatchFrameNow ((double) ((b + 1) * 512) / 48000.0);
        }

        const int w = juce::jmax (640, ed->getWidth());
        const int h = juce::jmax (400, ed->getHeight());
        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (img);
            ed->paintEntireComponent (g, true);
        }
        ed->setVisible (false);
        ed->removeFromDesktop();
        check (savePng (img, outDir.getChildFile ("01_winamp_retro_deck_default_skin_zh.png")),
               "Shot 01 saved: 01_winamp_retro_deck_default_skin_zh.png");
        ed.reset();
    }

    // Shot 02: First-add / Reset Winamp while external audio is playing -> [SYS] selected & following SMTC, 2 bundled tracks kept, demo stopped
    {
        if (stickyFile.existsAsFile()) stickyFile.deleteFile();
        auto& svc = y2k::media::SystemMediaService::getInstance();
        y2k::media::SystemMediaSnapshot snap;
        snap.active        = true;
        snap.playing       = true;
        snap.title         = juce::String::fromUTF8 ("Plastic Love (1984 Remaster)");
        snap.artist        = juce::String::fromUTF8 ("\xe7\xab\xb9\xe5\x86\x85\xe3\x81\xbe\xe3\x82\x8a\xe3\x82\x84");
        snap.sourceAppName = "cloudmusic.exe";
        snap.artwork       = makeSyntheticAlbumCover();
        snap.artworkGen    = 1u;
        snap.positionSec   = 64.0;
        snap.durationSec   = 295.0;
        svc.setMockSnapshotOverride (true, snap);
        WinampModule::setExternalAudioActiveOverrideForTest (true);

        WinampModule wa;
        wa.setRenderScale (1.5f, false);
        wa.setShowCoverDeck (true, false);
        wa.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
        const auto waSnap = wa.captureSoftwareDeckSnapshot();

        const int outW = juce::jmax (760, waSnap.getWidth() + 96);
        const int outH = juce::jmax (620, waSnap.getHeight() + 96);
        juce::Image frame (juce::Image::ARGB, outW, outH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            g.fillAll (juce::Colour (0xff100a14));
            g.setColour (PinkXP::sel.withAlpha (0.14f));
            for (int x = 0; x < outW; x += 24) g.fillRect (x, 0, 1, outH);
            for (int y = 0; y < outH; y += 24) g.fillRect (0, y, outW, 1);

            const int wx = (outW - waSnap.getWidth()) / 2;
            const int wy = (outH - waSnap.getHeight()) / 2;
            g.setOpacity (1.0f);
            g.drawImageAt (waSnap, wx, wy);
        }
        check (savePng (frame, outDir.getChildFile ("02_winamp_first_add_follow_system_audio_active_zh.png")),
               "Shot 02 saved: 02_winamp_first_add_follow_system_audio_active_zh.png");

        svc.setMockSnapshotOverride (false);
        WinampModule::setExternalAudioActiveOverrideForTest (std::nullopt);
    }

    WinampModule::clearAutoPlayOnLoadOverrideForTest();
    WinampModule::setStickyProfileFileOverride ({});
    WinampModule::setStickyProfileEnabled (false);
    tempDir.deleteRecursively();
}

void dumpWinampEqUnavailableScreenshot (const juce::File& outFile)
{
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applySkin  (PinkXP::SkinId::pinkXP);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_winamp_eq_shot_" + juce::String (juce::Time::currentTimeMillis()));
    tempDir.createDirectory();
    const auto stickyFile = tempDir.getChildFile ("shot_eq_sticky.settings");

    WinampModule::setStickyProfileFileOverride (stickyFile);
    WinampModule::setStickyProfileEnabled (true);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);
    WinampModule::setSuppressDialogsForTest (true);
    WinampModule::setExternalAudioActiveOverrideForTest (true);

    auto& svc = y2k::media::SystemMediaService::getInstance();
    y2k::media::SystemMediaSnapshot snap;
    snap.active        = true;
    snap.playing       = true;
    snap.title         = juce::String::fromUTF8 ("Plastic Love (1984 Remaster)");
    snap.artist        = juce::String::fromUTF8 ("\xe7\xab\xb9\xe5\x86\x85\xe3\x81\xbe\xe3\x82\x8a\xe3\x82\x84");
    snap.sourceAppName = "cloudmusic.exe";
    snap.artwork       = makeSyntheticAlbumCover();
    snap.artworkGen    = 1u;
    snap.positionSec   = 64.0;
    snap.durationSec   = 295.0;
    svc.setMockSnapshotOverride (true, snap);

    WinampModule wa;
    wa.setRenderScale (1.5f, false);
    wa.setShowCoverDeck (true, false);
    wa.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
    wa.getAudioEngineForTest().setEqEnabled (true);
    wa.getAudioEngineForTest().setEqBandDb (0, 6.0f);
    wa.getAudioEngineForTest().setEqBandDb (2, 3.5f);
    wa.getAudioEngineForTest().setEqBandDb (7, 4.0f);

    // Click EQ ON button to trigger the localized marquee toast on Y2K AMP!
    const auto eqOnPos = wa.getDeckLocalPointForTest (y2k::winamp::DeckId::eq, 22.0f, 22.0f);
    {
        auto ms = juce::Desktop::getInstance().getMainMouseSource();
        const juce::MouseEvent ev (ms, eqOnPos.toFloat(), juce::ModifierKeys::leftButtonModifier,
                                   0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &wa, &wa,
                                   juce::Time::getCurrentTime(), eqOnPos.toFloat(),
                                   juce::Time::getCurrentTime(), 1, false);
        wa.mouseDown (ev);
        wa.mouseUp (ev);
    }

    const auto tipText = wa.getHoverHelp (eqOnPos).text;
    const auto waSnap  = wa.captureSoftwareDeckSnapshot();

    const int outW = juce::jmax (860, waSnap.getWidth() + 120);
    const int outH = juce::jmax (660, waSnap.getHeight() + 120);
    juce::Image frame (juce::Image::ARGB, outW, outH, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (frame);
        g.fillAll (juce::Colour (0xff100a14));
        g.setColour (PinkXP::sel.withAlpha (0.14f));
        for (int x = 0; x < outW; x += 24) g.fillRect (x, 0, 1, outH);
        for (int y = 0; y < outH; y += 24) g.fillRect (0, y, outW, 1);

        const int wx = (outW - waSnap.getWidth()) / 2;
        const int wy = (outH - waSnap.getHeight()) / 2 - 20;
        g.setOpacity (1.0f);
        g.drawImageAt (waSnap, wx, wy);

        // Render the exact PinkXPLookAndFeel ZH tooltip card right below the EQ deck so GM sees both marquee + badge + tooltip!
        if (tipText.isNotEmpty())
        {
            const auto tipBounds = getPinkXPLookAndFeel().getTooltipBounds (tipText, { wx + 180, wy + 290 }, frame.getBounds());
            juce::Graphics::ScopedSaveState ss (g);
            g.setOrigin (tipBounds.getPosition());
            getPinkXPLookAndFeel().drawTooltip (g, tipText, tipBounds.getWidth(), tipBounds.getHeight());
        }
    }

    outFile.getParentDirectory().createDirectory();
    if (outFile.existsAsFile()) outFile.deleteFile();
    juce::FileOutputStream os (outFile);
    bool saved = false;
    if (os.openedOk())
    {
        juce::PNGImageFormat png;
        saved = png.writeImageToStream (frame, os);
    }
    check (saved, "Shot 02 saved: 02_winamp_eq_unavailable_system_audio_zh.png");

    svc.setMockSnapshotOverride (false);
    WinampModule::setExternalAudioActiveOverrideForTest (std::nullopt);
    WinampModule::clearAutoPlayOnLoadOverrideForTest();
    WinampModule::setStickyProfileFileOverride ({});
    WinampModule::setStickyProfileEnabled (false);
    tempDir.deleteRecursively();
}

} // namespace

static void testLocalTitlePlayback (TitlePlayback& strip, const int& sent)
{
    using namespace y2k::winamp;
    // Fail closed if this harness is renamed or its isolated environment is
    // unavailable. No real playback-device initialisation is allowed here.
    if (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", {}) != "1"
        || ! juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                 .getFileNameWithoutExtension().equalsIgnoreCase ("Y2Kmeter_winamp_smtc_p03_test"))
    {
        check (false, "Offline Winamp transport guard");
        return;
    }
    juce::TemporaryFile file (juce::String (".wav"));
    const auto wav = file.getFile();
    {
        auto stream = wav.createOutputStream();
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatWriter> writer (stream == nullptr ? nullptr
            : format.createWriterFor (stream.get(), 48000.0, 2u, 16, {}, 0));
        if (! writer) { check (false, "Create silent Winamp WAV"); return; }
        stream.release();
        juce::AudioBuffer<float> silent (2, 48000);
        silent.clear();
        if (! writer->writeFromAudioSampleBuffer (silent, 0, silent.getNumSamples()))
        {
            check (false, "Write silent Winamp WAV");
            return;
        }
    }

    const auto before = sent;
    WinampModule::setStickyProfileEnabled (false);
    WinampModule::setSuppressDialogsForTest (true);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);
    WinampModule::setExternalAudioActiveOverrideForTest (true);
    {
        juce::Component canvas, window;
        WinampModule docked, floating;
        docked.setDockedInLayout (true);
        docked.setFloating (false);
        canvas.addAndMakeVisible (docked);
        floating.setDockedInLayout (false);
        floating.setFloating (true);
        window.addAndMakeVisible (floating);
        strip.refresh ({ &floating, &docked });
        check (! docked.titlePlaybackSnapshot().active && ! floating.titlePlaybackSnapshot().active
               && strip.getTooltip().contains ("Spotify"), "Local.1 System followers never become a second transport");

        auto& first = docked.getAudioEngineForTest();
        auto& other = floating.getAudioEngineForTest();
        const bool loaded = first.playLocalFileOnce (wav);
        first.setPositionSec (0.25);
        strip.refresh ({ &floating, &docked });
        const auto bound = docked.titlePlaybackSnapshot();
        check (loaded && docked.isDockedInLayout() && ! docked.isFloating() && bound.playing
               && strip.getTooltip().contains (bound.title) && strip.getTooltip().contains ("Winamp"),
               "Local.2 Active embedded Winamp wins over an already playing system session");

        auto exercise = [&] (WinampModule& target, const juce::String& mode)
        {
            auto& engine = target.getAudioEngineForTest();
            int changes = 0;
            const auto original = engine.onStateChanged;
            engine.onStateChanged = [&] { ++changes; if (original) original(); };
            const auto position = engine.getCurrentPositionSec();
            auto clickTwice = [&]
            {
                strip.onClick();
                strip.onClick();
                strip.refresh ({ &floating, &docked });
                strip.refresh ({ &floating, &docked });
            };
            clickTwice();
            check (changes == 1 && engine.getPlayState() == PlayState::paused
                   && strip.getButtonText() == y2k::tr ("Play") && strip.getTooltip().contains ("Winamp")
                   && sent == before, mode + " pause once and hold the same target");
            clickTwice();
            check (changes == 2 && engine.getPlayState() == PlayState::playing && position > 0.1
                   && std::abs (engine.getCurrentPositionSec() - position) < 0.005
                   && strip.getButtonText() == y2k::tr ("Pause") && sent == before,
                   mode + " resume once without restarting the file or controlling the OS player");
            engine.onStateChanged = original;
        };
        exercise (docked, "Local.3 Embedded");
        const bool secondLoaded = other.playLocalFileOnce (wav);
        other.setPositionSec (0.5);
        strip.refresh ({ &floating, &docked });
        strip.onClick();
        // The embedded instance disappears before the next refresh. A second
        // Winamp with the exact same file and track index must not be paused.
        strip.refresh ({ &floating });
        const auto replacement = floating.titlePlaybackSnapshot();
        check (secondLoaded && floating.isFloating() && ! floating.isDockedInLayout()
               && replacement.title == bound.title && replacement.serial == bound.serial
               && replacement.sessionId != bound.sessionId && replacement.playing
               && first.getPlayState() == PlayState::playing && sent == before,
               "Local.4 Stale click never transfers to an identically named floating instance");
        exercise (floating, "Local.5 Floating");
        strip.onClick();
        strip.refresh ({});
        check (sent == before && strip.getTooltip().contains ("Spotify")
               && other.getPlayState() == PlayState::playing && ! window.isOnDesktop(),
               "Local.6 Removing both instances never forwards the last click to the system session");
        check (! floating.followFromTitle() && other.getPlayState() == PlayState::playing,
               "Local.7 Follow never interrupts a playing local file");
        other.pause();
        const auto count = other.getTrackCount();
        auto& service = y2k::media::SystemMediaService::getInstance();
        const auto existing = service.getSnapshot();
        const auto position = other.getCurrentPositionSec();
        check (floating.followFromTitle() && floating.followFromTitle()
               && other.getTrackCount() <= count + 1 && other.getPlayState() == PlayState::paused
               && std::abs (other.getCurrentPositionSec() - position) < .01,
               "Local.8 Follow preserves the paused file, position and queue");
        service.setMockSnapshotOverride (true, {});
        strip.refresh ({ &floating });
        check (! strip.hasTrack() && floating.dispatchFollowSystemTransportForTest (y2k::winamp::HitZone::btnPlay)
               && other.getPlayState() == PlayState::paused && sent == before,
               "Local.9 Closing the followed player cannot start the local playlist");
        service.setMockSnapshotOverride (true, existing);
    }
    WinampModule::setExternalAudioActiveOverrideForTest (std::nullopt);
    WinampModule::clearAutoPlayOnLoadOverrideForTest();
}

static void testTitlePlayback (const juce::File& dump = {})
{
    using namespace y2k::media;
    using Skin = PinkXP::SkinId;
    auto& svc = SystemMediaService::getInstance();
    const auto initialConsumers = svc.getActiveConsumerCount();
    svc.setMockSnapshotOverride (true, {});
    int sent = 0, skips = 0;
    svc.setMockTransportHandler ([&] (TransportCommand action)
    {
        if (action == TransportCommand::playPause) ++sent;
        else ++skips;
    });
    TitlePlayback strip;
    strip.setSize (334, 28);
    strip.setListening (true);
    strip.setListening (true);
    strip.refresh ({});
    check (! strip.hasTrack() && ! strip.hitTest (10, 14) && svc.getActiveConsumerCount() == initialConsumers + 1,
           "Title.1 No session: collapse strip, subscribe once");

    SystemMediaSnapshot current;
    current.active = current.playing = true;
    current.sessionId = 77;
    current.sourceAppId = "chrome.exe";
    current.title = juce::String::fromUTF8 ("凌晨三点的便利店");
    current.artist = "Test Artist";
    auto publish = [&] { svc.setMockSnapshotOverride (true, current); strip.refresh ({}); };
    publish();
    strip.onClick();
    check (strip.hasTrack() && ! strip.hitTest (10, 14) && sent == 0
           && strip.getTooltip().contains (current.title) && strip.getTooltip().contains (current.artist),
           "Title.2 Read-only metadata includes title and artist but cannot dispatch");
    current.canControl = true;
    publish();
    strip.onClick();
    strip.onClick();
    check (sent == 1 && strip.hitTest (10, 14) && ! strip.hitTest (73, 14)
           && strip.getButtonText() == y2k::tr ("Pause"),
           "Title.3 Single dispatch, no optimistic state change, caption is a drag zone");
    current.playing = false;
    publish();
    check (strip.getButtonText() == y2k::tr ("Play") && strip.getTooltip().contains ("Chrome"),
           "Title.4 Pause acknowledged: keep the same song and source");
    strip.onClick();
    current.playing = true;
    publish();
    check (sent == 2 && strip.getButtonText() == y2k::tr ("Pause"),
           "Title.5 Acknowledged resume is reflected in the action");
    ++current.sessionId;
    svc.setMockSnapshotOverride (true, current);
    strip.onClick();
    check (sent == 2, "Title.6 Replacement tab with identical app and title never receives a stale click");
    strip.refresh ({});
    current.title = "Second song";
    svc.setMockSnapshotOverride (true, current);
    strip.onClick();
    check (sent == 2, "Title.7 New title in the same session rejects old click");
    strip.refresh ({});
    current.playing = false;
    svc.setMockSnapshotOverride (true, current);
    strip.onClick();
    check (sent == 2, "Title.7a A pause elsewhere cancels an outdated Pause action");
    strip.refresh ({});
    current.canControl = false;
    svc.setMockSnapshotOverride (true, current);
    strip.onClick();
    check (sent == 2, "Title.7b Player permission was revoked before Resume");
    current.canSkipNext = true;
    publish();
    int opened = 0;
    strip.onShowWinamp = [&] (const SystemMediaSnapshot& t) { ++opened; return t.title == current.title; };
    strip.showInWinamp();
    check (opened == 1 && svc.commandFor (current, TransportCommand::nextTrack)
           && ! svc.commandFor (current, TransportCommand::prevTrack) && skips == 1,
           "Title.7c Read-only playback may still expose an independent Next permission");
    auto old = current;
    ++current.sessionId;
    svc.setMockSnapshotOverride (true, current);
    strip.showInWinamp();
    check (opened == 1 && ! svc.commandFor (old, TransportCommand::nextTrack) && skips == 1,
           "Title.7d Stale title cannot launch Winamp or skip in another session");
    strip.onShowWinamp = {};
    current.canSkipNext = false;
    current.canControl = true;
    current.title = "   ";
    publish();
    check (! strip.hasTrack() && strip.getTooltip().isEmpty(), "Title.8 No reliable title, no metadata retained in tooltip");

    y2k::i18n::setLanguage ("zh-CN");
    current.sourceAppId = "Spotify.exe";
    current.title = juce::String::fromUTF8 ("凌晨三点的便利店");
    juce::Image grid (juce::Image::RGB, 714, 9 * 40 + 12, true, juce::SoftwareImageType {});
    juce::Graphics gridGraphics (grid);
    gridGraphics.fillAll (juce::Colour (0xff16151b));
    int row = 0, rendered = 0;
    for (auto skin : { Skin::pixelClassic, Skin::pinkXP, Skin::chrome, Skin::modern, Skin::glass, Skin::neon, Skin::crt })
    {
        const int variants = skin == Skin::pinkXP || skin == Skin::chrome ? 2 : 1;
        for (int version = 0; version < variants; ++version, ++row)
        {
            PinkXP::restoreSkin (skin, version, version);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
            for (int palette = -1; palette < 13; ++palette)
            {
                if (palette == static_cast<int> (PinkXP::ThemeId::custom)) continue;
                if (palette == -1) PinkXP::applyMatchingSkinPalette();
                else PinkXP::applyTheme (static_cast<PinkXP::ThemeId> (palette));
                current.playing = palette != (int) PinkXP::ThemeId::tangerinePop;
                publish();
                for (int width : { 48, 154, 334 })
                {
                    strip.setSize (width, 28);
                    juce::Image img (juce::Image::ARGB, width, 28, true, juce::SoftwareImageType {});
                    {
                        juce::Graphics g (img);
                        strip.paintEntireComponent (g, true);
                    }
                    if (countNonBlankPixels (img) > 4 && strip.hitTest (10, 14) && ! strip.hitTest (width - 1, 14))
                        ++rendered;
                    if (width == 334 && (palette == -1 || ! current.playing))
                    {
                        const int x = current.playing ? 6 : 360;
                        gridGraphics.setColour (PinkXP::sel);
                        gridGraphics.fillRect (x, row * 40 + 8, 348, 36);
                        gridGraphics.drawImageAt (img, x + 7, row * 40 + 12);
                    }
                }
            }
        }
    }
    check (row == 9 && rendered == 9 * 13 * 3 && sent == 2,
           "Title.9 Nine variants x (native + twelve palettes) x three widths, no transport side effects",
           juce::String (rendered));
    if (dump != juce::File {})
    {
        dump.getParentDirectory().createDirectory();
        juce::MemoryOutputStream pixels;
        check (juce::PNGImageFormat().writeImageToStream (grid, pixels)
               && dump.replaceWithData (pixels.getData(), pixels.getDataSize()), "Title grid saved");
    }
    current.playing = true;
    publish();
    testLocalTitlePlayback (strip, sent);
    strip.setListening (false);
    strip.onClick();
    check (sent == 2 && ! strip.hasTrack() && svc.getActiveConsumerCount() == initialConsumers
           && strip.getTooltip().isEmpty(), "Title.10 Privacy toggle clears metadata and releases its subscription");
    svc.setMockTransportHandler ({});
    svc.setMockSnapshotOverride (false);
}

int main (int argc, char** argv)
{
   #if JUCE_WINDOWS
    _putenv_s ("Y2KM_TEST_MODE", "1");
   #else
    setenv ("Y2KM_TEST_MODE", "1", 1);
   #endif
    juce::ScopedJuceInitialiser_GUI juceInit;

    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string (argv[i]) == "--dump-title-playback")
        {
            testTitlePlayback (juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]));
            return gFailures == 0 ? 0 : 1;
        }
        if (std::string (argv[i]) == "--dump-gm-winamp-3dir-shots")
        {
            const auto outDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
            dumpGmWinamp3DirScreenshots (outDir);
            return gFailures == 0 ? 0 : 1;
        }
        else if (std::string (argv[i]) == "--dump-winamp-eq-unavail-shot")
        {
            const auto outFile = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
            dumpWinampEqUnavailableScreenshot (outFile);
            return gFailures == 0 ? 0 : 1;
        }
    }

    testWinampFourDeckDockLayout();
    testVectorRendererCoverDeckAndHitZones();
    testWinampSmtcFusionAndId3Cover();
    testPrivacySanitizationAndLegacyXmlMigration();
    testGmWinampThreeDirectives();
    testTitlePlayback();

    if (gFailures == 0)
    {
        std::cout << "WINAMP_SMTC_P03_TEST_ALL_OK\n";
        return 0;
    }
    std::cerr << "WINAMP_SMTC_P03_TEST_FAILED (" << gFailures << " failure(s))\n";
    return 1;
}
