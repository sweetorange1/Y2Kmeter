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
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/winamp/WinampDockLayout.h"
#include "source/ui/modules/winamp/WinampVectorRenderer.h"

#include <cmath>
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

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    testWinampFourDeckDockLayout();
    testVectorRendererCoverDeckAndHitZones();
    testWinampSmtcFusionAndId3Cover();
    testPrivacySanitizationAndLegacyXmlMigration();

    if (gFailures == 0)
    {
        std::cout << "WINAMP_SMTC_P03_TEST_ALL_OK\n";
        return 0;
    }
    std::cerr << "WINAMP_SMTC_P03_TEST_FAILED (" << gFailures << " failure(s))\n";
    return 1;
}
