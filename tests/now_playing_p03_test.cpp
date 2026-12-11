// ==========================================================
// tests/now_playing_p03_test.cpp
//   P03（系统「正在播放」歌名联动：Windows SMTC / macOS NowPlaying）自动化测试与离屏真渲染截图器。
//
//   覆盖项：
//     T1: SystemMediaInfo 友好应用名映射、像素复古封面滤镜(SoftwareImageType)、进度插值、
//         封面哈希、引用计数订阅(0->1->2->1->0)与安全停机 Shutdown()
//     T2: NowPlayingModule 3 种布局样式 × 6 套皮肤 × 中英双语 × 中/日/韩/Emoji 渲染 + 播控按钮点击
//     T3: Y2KPresetPackage 隐私脱敏校验（payload.xml 零私密歌名/歌手/专辑/封面泄露）
//     T4: WinampModule「跟随系统正在播放」滚屏字幕同步 + Prev/Play/Pause/Next 反控系统播放器
//     T5: AutoWakeController 状态机（暂停+静音超时隐身 -> 播放/有声/悬停/托盘唤醒 + P02 全屏冻结协同）
//     T6: zh-CN.lang 全部 P03 新增词条翻译覆盖校验
//
//   可选参数：
//     --dump-p03-screenshots <dir>  输出 5 张 1120x680 活体软件渲染截图
// ==========================================================

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/modules/NowPlayingModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/system/SystemMediaInfo.h"
#include "source/standalone/AutoWakeController.h"
#include "source/preset/Y2KPresetPackage.h"

#include <cmath>
#include <cstdlib>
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

void setEnvVarPortable (const char* key, const char* value)
{
   #if JUCE_WINDOWS
    _putenv_s (key, value);
   #else
    setenv (key, value, 1);
   #endif
}

struct ScopedStandaloneWrapper
{
    ScopedStandaloneWrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
    ~ScopedStandaloneWrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

void loadFreshLanguageAndTypeface (const juce::String& langCode)
{
    y2k::i18n::setLanguage (langCode);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    auto tf = PinkXP::loadActiveTypeface();
    PinkXP::initCustomTypeface (tf);
}

// 合成高辨识度 Y2K 合成波日落专辑封面（严格 SoftwareImageType，零 D2D）
juce::Image makeSyntheticSynthwaveCover (bool cyanVariant = false)
{
    constexpr int kS = 128;
    juce::Image img (juce::Image::ARGB, kS, kS, true, juce::SoftwareImageType {});
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);

    for (int y = 0; y < kS; ++y)
    {
        for (int x = 0; x < kS; ++x)
        {
            const float nx = ((float) x - 64.0f) / 64.0f;
            const float ny = ((float) y - 52.0f) / 64.0f;
            const float r  = std::sqrt (nx * nx + ny * ny);

            juce::Colour col;
            if (y < 78)
            {
                // 天空硬色带
                const int band = y / 16;
                if (cyanVariant)
                    col = band == 0 ? juce::Colour (0xff0d1038)
                        : band == 1 ? juce::Colour (0xff1a2266)
                        : band == 2 ? juce::Colour (0xff2b3e96)
                        : band == 3 ? juce::Colour (0xff497bc2)
                                    : juce::Colour (0xff8ce0ff);
                else
                    col = band == 0 ? juce::Colour (0xff180828)
                        : band == 1 ? juce::Colour (0xff3a0f4c)
                        : band == 2 ? juce::Colour (0xff78196e)
                        : band == 3 ? juce::Colour (0xffc92c7a)
                                    : juce::Colour (0xffff6ca8);

                // 复古条纹落日圆盘
                if (r < 0.44f && ((y < 52) || ((y / 4) % 2 == 0)))
                {
                    col = cyanVariant ? (y < 46 ? juce::Colour (0xfffff099) : juce::Colour (0xffff7eb6))
                                      : (y < 46 ? juce::Colour (0xfffff275) : juce::Colour (0xffff8c42));
                }
            }
            else
            {
                // 透视霓虹网格地平线
                const int gy = y - 78;
                const bool horizLine = (gy == 0 || gy == 5 || gy == 12 || gy == 22 || gy == 35 || gy == 48);
                const float perspX = std::abs (nx) / (0.18f + (float) gy / 50.0f);
                const bool vertLine = (std::fmod (perspX * 3.0f, 1.0f) < 0.08f);
                if (horizLine || vertLine)
                    col = cyanVariant ? juce::Colour (0xff5ef2ff) : juce::Colour (0xffff5db1);
                else
                    col = juce::Colour (0xff14061e);
            }
            bd.setPixelColour (x, y, col);
        }
    }
    return img;
}

y2k::media::SystemMediaSnapshot makeRichMockTrackZh()
{
    y2k::media::SystemMediaSnapshot s;
    s.active          = true;
    s.playing         = true;
    s.title           = juce::String::fromUTF8 ("夜に駆ける / 晴天 ✨ (Y2K Mix)");
    s.artist          = juce::String::fromUTF8 ("YOASOBI × 周杰伦 · 뉴진스");
    s.album           = juce::String::fromUTF8 ("THE BOOK // 千禧精选");
    s.sourceAppId     = "cloudmusic.exe";
    s.sourceAppName   = "NetEase Cloud";
    s.positionSec     = 94.0;
    s.durationSec     = 261.0;
    s.snapshotWallSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    s.artwork         = makeSyntheticSynthwaveCover (false);
    s.artworkHash     = 0xA1B2C3D400000001ull;
    s.artworkGen      = 1;
    return s;
}

y2k::media::SystemMediaSnapshot makeRichMockTrackEn()
{
    y2k::media::SystemMediaSnapshot s;
    s.active          = true;
    s.playing         = true;
    s.title           = "Digital Love (2001 Y2K Remaster)";
    s.artist          = "Daft Punk";
    s.album           = "Discovery";
    s.sourceAppId     = "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify";
    s.sourceAppName   = "Spotify";
    s.positionSec     = 148.0;
    s.durationSec     = 301.0;
    s.snapshotWallSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    s.artwork         = makeSyntheticSynthwaveCover (true);
    s.artworkHash     = 0xA1B2C3D400000002ull;
    s.artworkGen      = 2;
    return s;
}

void pushSyntheticMusicalAudio (Y2KmeterAudioProcessor& proc)
{
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 512;
    proc.prepareToPlay (kSr, kBlock);

    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;
    double p1 = 0.0, p2 = 0.0, p3 = 0.0, p4 = 0.0;
    double simSec = 0.0;
    for (int blk = 0; blk < 72; ++blk)
    {
        auto* l = buf.getWritePointer (0);
        auto* r = buf.getWritePointer (1);
        const float env = 0.65f + 0.35f * std::sin ((float) blk * 0.25f);
        for (int i = 0; i < kBlock; ++i)
        {
            const float s1 = env * 0.34f * std::sin ((float) p1);
            const float s2 = env * 0.20f * std::sin ((float) p2);
            const float s3 = env * 0.14f * std::sin ((float) p3);
            const float s4 = env * 0.08f * std::sin ((float) p4);
            l[i] = s1 + s2 + s3 + s4;
            r[i] = s1 * 0.90f - s2 * 0.55f + s3 * 1.05f - s4 * 0.80f;
            p1 += 2.0 * juce::MathConstants<double>::pi * 165.0  / kSr;
            p2 += 2.0 * juce::MathConstants<double>::pi * 440.0  / kSr;
            p3 += 2.0 * juce::MathConstants<double>::pi * 1320.0 / kSr;
            p4 += 2.0 * juce::MathConstants<double>::pi * 3520.0 / kSr;
        }
        proc.processBlock (buf, midi);
        simSec += (double) kBlock / kSr;
        if ((blk % 2) == 1)
            proc.getAnalyserHub().dispatchFrameNow (simSec);
    }
    proc.getAnalyserHub().dispatchFrameNow (simSec + 0.02);
}

int countNonBlankPixels (const juce::Image& img)
{
    if (! img.isValid()) return 0;
    int nonBlack = 0;
    const auto first = img.getPixelAt (0, 0);
    for (int y = 0; y < img.getHeight(); y += 2)
        for (int x = 0; x < img.getWidth(); x += 2)
            if (img.getPixelAt (x, y) != first)
                ++nonBlack;
    return nonBlack;
}

bool savePng (const juce::Image& img, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    if (file.existsAsFile())
        file.deleteFile();
    juce::FileOutputStream out (file);
    if (! out.openedOk())
        return false;
    juce::PNGImageFormat png;
    return png.writeImageToStream (img, out);
}

void testSystemMediaServiceCore()
{
    using namespace y2k::media;

    check (friendlyMediaAppName ("cloudmusic.exe") == "NetEase Cloud", "T1.1 NetEase Cloud AUMID mapping");
    check (friendlyMediaAppName ("QQMusic.exe") == "QQ Music", "T1.2 QQ Music AUMID mapping");
    check (friendlyMediaAppName ("SodaMusic.exe") == "Soda Music", "T1.3 Soda Music AUMID mapping");
    check (friendlyMediaAppName ("SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify") == "Spotify", "T1.4 Spotify AUMID mapping");
    check (friendlyMediaAppName ("com.apple.Music") == "Apple Music", "T1.5 Apple Music BundleID mapping");
    check (friendlyMediaAppName ("chrome.exe") == "Chrome", "T1.6 Chrome AUMID mapping");
    check (friendlyMediaAppName ("msedge.exe") == "Edge", "T1.7 Edge AUMID mapping");

    const auto srcArt = makeSyntheticSynthwaveCover (false);
    const auto pixArt = pixelateAlbumCoverSoftware (srcArt, 28, 12);
    check (pixArt.isValid() && pixArt.getWidth() == 28 && pixArt.getHeight() == 28,
           "T1.8 pixelateAlbumCoverSoftware produces crisp 28x28 SoftwareImageType cover");

    const uint8_t b1[] = { 1, 2, 3, 4, 5 };
    const uint8_t b2[] = { 1, 2, 3, 4, 6 };
    check (computeArtworkBytesHash (b1, sizeof (b1)) == computeArtworkBytesHash (b1, sizeof (b1))
           && computeArtworkBytesHash (b1, sizeof (b1)) != computeArtworkBytesHash (b2, sizeof (b2)),
           "T1.9 Artwork FNV-1a hash deterministic and distinct");

    SystemMediaSnapshot s;
    s.active = true; s.playing = true; s.positionSec = 10.0; s.durationSec = 240.0; s.snapshotWallSec = 1000.0;
    check (std::abs (computeInterpolatedPositionSec (s, 1005.5) - 15.5) < 0.01,
           "T1.10 Playing timeline extrapolates smoothly");
    check (std::abs (computeInterpolatedPositionSec (s, 1150.0) - 160.0) < 0.01,
           "T1.11 Timeline extrapolates cleanly across full 4-min track without 30s freeze");
    s.positionSec = 225.0;
    check (std::abs (computeInterpolatedPositionSec (s, 1040.0) - 240.0) < 0.01,
           "T1.12 Timeline clamps cleanly to durationSec");
    s.playing = false; s.positionSec = 42.0;
    check (std::abs (computeInterpolatedPositionSec (s, 1020.0) - 42.0) < 0.01,
           "T1.13 Paused timeline stays frozen at reported position");

    // 引用计数订阅（Mock 下零 OS 线程，计数精准 0->1->2->1->0）
    auto& svc = SystemMediaService::getInstance();
    svc.setMockSnapshotOverride (true, makeRichMockTrackZh());
    check (svc.getActiveConsumerCount() == 0, "T1.14 Initial consumer refcount is 0");
    {
        SystemMediaService::Subscription sub1;
        check (svc.getActiveConsumerCount() == 1, "T1.15 First subscription increments refcount to 1");
        {
            SystemMediaService::Subscription sub2;
            check (svc.getActiveConsumerCount() == 2, "T1.16 Second subscription increments refcount to 2");
        }
        check (svc.getActiveConsumerCount() == 1, "T1.17 Releasing sub2 decrements refcount to 1");
    }
    check (svc.getActiveConsumerCount() == 0, "T1.18 Releasing last subscription drops refcount to 0");

    // Round 2 Challenge 1: LastUpdatedTime 真实进度锚定（模拟 Spotify/网易云 冻结 Position=0 + 95秒前 LastUpdatedTime）
    constexpr int64_t kBaseFt = 133800000000000000LL;
    const int64_t nowFt95 = kBaseFt + 95LL * 10000000LL;
    check (std::abs (computeAnchoredPositionFromFileTime (12.0, kBaseFt, nowFt95, true, 261.0) - 107.0) < 0.01
           && std::abs (computeAnchoredPositionFromFileTime (12.0, kBaseFt, nowFt95, false, 261.0) - 12.0) < 0.01
           && std::abs (computeAnchoredPositionFromFileTime (200.0, kBaseFt, nowFt95, true, 261.0) - 261.0) < 0.01,
           "T1.19 LastUpdatedTime anchors frozen SMTC Position across full track without snap-back");

    // Round 2 Challenge 1: 多会话仲裁（Playing > Paused；专用音乐软件 > 浏览器；排除 Y2K Meter 自身）
    {
        std::vector<SessionCandidate> c1 {
            { "chrome.exe",     false, true,  true, true  }, // 暂停的浏览器标签页，即使 OS 报 isCurrentSession
            { "cloudmusic.exe", true,  false, true, false }  // 后台正在播放的网易云
        };
        std::vector<SessionCandidate> c2 {
            { "msedge.exe",                                  false, true, true, true  },
            { "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify", false, true, true, false }
        };
        std::vector<SessionCandidate> c3 {
            { "Y2Kmeter.exe",                                 true,  false, true, true  }, // 排除自身
            { "SpotifyAB.SpotifyMusic_zpdnekdrzrea0!Spotify", true,  false, true, false }
        };
        check (selectBestMediaSession (c1) == 1
               && selectBestMediaSession (c2) == 1
               && selectBestMediaSession (c3) == 1,
               "T1.20 Session arbitrator prevents browser pause hijack & excludes Y2K Meter itself");
    }

    // Round 2 Challenge 1: snapshotContentEquals 抑制无变更 serial 抖动
    {
        SystemMediaSnapshot a = makeRichMockTrackZh();
        a.snapshotWallSec = 500.0;
        a.positionSec     = 90.0;
        SystemMediaSnapshot b = a;
        b.snapshotWallSec = 510.0;
        b.positionSec     = 100.0; // 自然推进 10s -> 语义等价
        SystemMediaSnapshot c = a;
        c.playing = false;
        SystemMediaSnapshot d = a;
        d.snapshotWallSec = 510.0;
        d.positionSec     = 140.0; // 发生用户拖拽 Seek -> 不等价
        check (snapshotContentEquals (a, b)
               && ! snapshotContentEquals (a, c)
               && ! snapshotContentEquals (a, d),
               "T1.21 snapshotContentEquals suppresses idle/steady duplicate updates while catching play/seek changes");
    }
}

void testNowPlayingStylesSkinsAndTransport()
{
    auto& svc = y2k::media::SystemMediaService::getInstance();
    std::vector<y2k::media::TransportCommand> cmds;
    svc.setMockTransportHandler ([&] (y2k::media::TransportCommand c) { cmds.push_back (c); });
    svc.setMockSnapshotOverride (true, makeRichMockTrackZh());

    const PinkXP::SkinId skins[] = {
        PinkXP::SkinId::pinkXP,
        PinkXP::SkinId::chrome,
        PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,
        PinkXP::SkinId::neon,
        PinkXP::SkinId::crt
    };

    loadFreshLanguageAndTypeface ("zh-CN");
    NowPlayingModule mod;
    mod.setSize (380, 140);

    int renderedCombos = 0;
    for (auto skin : skins)
    {
        PinkXP::applySkin (skin);
        for (int st = 0; st < 3; ++st)
        {
            mod.setStyle (static_cast<NowPlayingModule::Style> (st));
            juce::Image img (juce::Image::ARGB, 380, 140, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            mod.paintEntireComponent (g, true);
            if (countNonBlankPixels (img) > 500)
                ++renderedCombos;
        }
    }
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    check (renderedCombos == 18, "T2.1 All 3 NowPlaying styles x 6 skins render non-blank with CJK/JP/KO/Emoji",
           "rendered=" + juce::String (renderedCombos) + "/18");

    // 校验三个播控按钮几何非空且互不重叠，并点击验证指令转发
    mod.setStyle (NowPlayingModule::Style::classicCard);
    {
        juce::Image img (juce::Image::ARGB, 380, 140, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        mod.paintEntireComponent (g, true);
    }
    const auto pRc = mod.getPrevButtonBounds();
    const auto tRc = mod.getPlayPauseButtonBounds();
    const auto nRc = mod.getNextButtonBounds();
    check (! pRc.isEmpty() && ! tRc.isEmpty() && ! nRc.isEmpty()
           && ! pRc.intersects (tRc) && ! tRc.intersects (nRc),
           "T2.2 Transport buttons (prev / playPause / next) valid and non-overlapping");

    auto clickPt = [&] (juce::Point<int> pt)
    {
        auto& ms = juce::Desktop::getInstance().getMainMouseSource();
        const juce::Point<float> fp ((float) pt.x, (float) pt.y);
        juce::MouseEvent down (ms, fp, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                               0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                               &mod, &mod, juce::Time::getCurrentTime(), fp, juce::Time::getCurrentTime(), 1, false);
        auto& comp = static_cast<juce::Component&> (mod);
        comp.mouseDown (down);
        comp.mouseUp (down);
    };
    cmds.clear();
    clickPt (pRc.getCentre());
    clickPt (tRc.getCentre());
    clickPt (nRc.getCentre());
    check (cmds.size() == 3
           && cmds[0] == y2k::media::TransportCommand::prevTrack
           && cmds[1] == y2k::media::TransportCommand::playPause
           && cmds[2] == y2k::media::TransportCommand::nextTrack,
           "T2.3 Clicking Prev / Play-Pause / Next forwards exact TransportCommand sequence");

    // Round 2 Challenge 3: 精细重绘门控（暂停 0Hz / 静态播放 1Hz / 黑胶播放 20Hz）
    {
        auto pausedSnap = makeRichMockTrackZh();
        pausedSnap.playing = false;
        pausedSnap.title   = "Very Long Paused Track Name That Exceeds 14 Chars Easily (2001 Mix)";
        pausedSnap.snapshotWallSec = 2000.0;
        pausedSnap.positionSec     = 45.0;
        svc.setMockSnapshotOverride (true, pausedSnap);

        NowPlayingModule gateMod;
        gateMod.setSize (440, 140);
        gateMod.setStyle (NowPlayingModule::Style::classicCard);
        {
            juce::Image tmp (juce::Image::ARGB, 440, 140, true, juce::SoftwareImageType {});
            juce::Graphics tg (tmp);
            gateMod.paintEntireComponent (tg, true);
        }
        // 首 tick 同步 serial，之后连续 20 次暂停 tick 必须 0 次重绘！
        gateMod.evaluateTimerTickForTest (0.05, 2000.05);
        gateMod.resetRepaintTriggerCountForTest();
        for (int i = 1; i <= 20; ++i)
            gateMod.evaluateTimerTickForTest (0.05, 2000.05 + i * 0.05);
        const int pausedRepaints = gateMod.getRepaintTriggerCountForTest();

        // 播放短歌名（无溢出，Classic Card）：20 个 50ms tick（横跨 1 秒）仅触发 1~2 次整秒刷新，绝非 20Hz！
        auto shortPlay = makeRichMockTrackEn();
        shortPlay.title           = "Short Song";
        shortPlay.artist          = "Daft Punk";
        shortPlay.album           = "";
        shortPlay.playing         = true;
        shortPlay.snapshotWallSec = 3000.0;
        shortPlay.positionSec     = 10.0;
        svc.setMockSnapshotOverride (true, shortPlay);
        {
            juce::Image tmp (juce::Image::ARGB, 440, 140, true, juce::SoftwareImageType {});
            juce::Graphics tg (tmp);
            gateMod.paintEntireComponent (tg, true);
        }
        gateMod.evaluateTimerTickForTest (0.05, 3000.05);
        gateMod.resetRepaintTriggerCountForTest();
        for (int i = 1; i <= 20; ++i)
            gateMod.evaluateTimerTickForTest (0.05, 3000.05 + i * 0.05);
        const int staticPlayRepaints = gateMod.getRepaintTriggerCountForTest();

        // 切至黑胶旋转模式：20 个 tick 必须 20/20 顺滑出帧
        gateMod.setStyle (NowPlayingModule::Style::retroVinyl);
        gateMod.resetRepaintTriggerCountForTest();
        for (int i = 1; i <= 20; ++i)
            gateMod.evaluateTimerTickForTest (0.05, 3001.05 + i * 0.05);
        const int vinylPlayRepaints = gateMod.getRepaintTriggerCountForTest();

        check (pausedRepaints == 0 && staticPlayRepaints >= 1 && staticPlayRepaints <= 2 && vinylPlayRepaints == 20,
               "T2.4 Repaint gate enforces 0Hz when paused, 1Hz static play, 20Hz spinning vinyl",
               "paused=" + juce::String (pausedRepaints) + " staticPlay=" + juce::String (staticPlayRepaints)
               + " vinyl=" + juce::String (vinylPlayRepaints));
    }

    // Round 2 Challenge 3: Compact Strip 来源徽章动态测宽（不写死 74px，长名称完整容纳）
    {
        const int neteaseW = mod.measureCompactBadgeWidthForTest ("NetEase Cloud");
        const int qqW      = mod.measureCompactBadgeWidthForTest ("QQ Music");
        check (neteaseW > 74 && neteaseW > qqW,
               "T2.5 Compact Strip source badge scales dynamically by measured text width (no 74px clip)",
               "neteaseW=" + juce::String (neteaseW) + " qqW=" + juce::String (qqW));
    }

    // Round 2 Challenge 3: 透明覆层模式下黑胶中心孔保持真透明 (alpha == 0)
    {
        struct ScopedTransparent
        {
            PinkXP::BackdropMode prev = PinkXP::getBackdropMode();
            ScopedTransparent()  { PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent); }
            ~ScopedTransparent() { PinkXP::applyBackdropMode (prev); }
        } st;

        NowPlayingModule vinylMod;
        vinylMod.setSize (380, 160);
        vinylMod.setStyle (NowPlayingModule::Style::retroVinyl);
        juce::Image img (juce::Image::ARGB, 380, 160, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (img);
            vinylMod.paintEntireComponent (g, true);
        }
        const auto cb = vinylMod.getContentBounds().reduced (juce::jmax (4, PinkXP::ui (6)));
        const int maxSide  = juce::jmin (PinkXP::ui (208), juce::jmin (cb.getHeight(), cb.getWidth() / 3 + 22));
        const int discSide = juce::jlimit (52, juce::jmax (52, maxSide), cb.getHeight());
        const int cx = cb.getX() + discSide / 2;
        const int cy = cb.getCentreY();
        const auto centerPx = img.getPixelAt (cx, cy);
        check (centerPx.getAlpha() == 0,
               "T2.6 Transparent overlay Retro Vinyl spindle hole stays genuinely transparent (alpha=0)",
               "alpha=" + juce::String ((int) centerPx.getAlpha()));
    }
}

void testPresetPackagePrivacyStripping()
{
    auto& svc = y2k::media::SystemMediaService::getInstance();
    svc.setMockSnapshotOverride (true, makeRichMockTrackZh());

    NowPlayingModule mod;
    mod.setStyle (NowPlayingModule::Style::retroVinyl);
    mod.setPixelFilterEnabled (false);
    const auto saved = mod.saveModuleSpecificState();
    const auto xmlStr = saved.toXmlString();

    check (saved.hasProperty ("style") && (int) saved.getProperty ("style") == 2
           && saved.hasProperty ("pixelFilter") && ! (bool) saved.getProperty ("pixelFilter"),
           "T3.1 NowPlayingModule persists visual style & toggles");
    check (! xmlStr.contains ("YOASOBI") && ! xmlStr.contains ("NetEase")
           && ! saved.hasProperty ("title") && ! saved.hasProperty ("artist") && ! saved.hasProperty ("artwork"),
           "T3.2 NowPlayingModule saveModuleSpecificState leaks ZERO private track/artwork data");

    // 纵深防御：即使有人手改 ValueTree 塞入私密字段，Y2KPresetPackage::sanitizeModuleStateForShare 也必须彻底剥离！
    juce::ValueTree dirty ("NowPlayingState");
    dirty.setProperty ("style", 2, nullptr);
    dirty.setProperty ("pixelFilter", true, nullptr);
    dirty.setProperty ("title", "Secret Private Song", nullptr);
    dirty.setProperty ("artist", "Private Artist", nullptr);
    dirty.setProperty ("album", "Private Album", nullptr);
    dirty.setProperty ("artworkBase64", "iVBORw0KGgoAAA...", nullptr);
    dirty.setProperty ("sourceAppName", "NetEase Cloud", nullptr);

    const auto cleaned = y2k::preset::sanitizeModuleStateForShare ("now_playing", dirty);
    check ((int) cleaned.getProperty ("style") == 2
           && (bool) cleaned.getProperty ("pixelFilter") == true
           && ! cleaned.hasProperty ("title")
           && ! cleaned.hasProperty ("artist")
           && ! cleaned.hasProperty ("album")
           && ! cleaned.hasProperty ("artworkBase64")
           && ! cleaned.hasProperty ("sourceAppName"),
           "T3.3 Y2KPresetPackage strips all private NowPlaying metadata while preserving style/toggles");
}

void testWinampSmtcFollowIntegration()
{
    auto& svc = y2k::media::SystemMediaService::getInstance();
    std::vector<y2k::media::TransportCommand> cmds;
    svc.setMockTransportHandler ([&] (y2k::media::TransportCommand c) { cmds.push_back (c); });
    svc.setMockSnapshotOverride (true, makeRichMockTrackZh());

    loadFreshLanguageAndTypeface ("zh-CN");
    ScopedStandaloneWrapper standaloneGuard;
    WinampModule winamp;

    check (! winamp.isFollowSystemPlaying(), "T4.1 Winamp followSystemPlaying defaults to false");
    winamp.setFollowSystemPlaying (true);
    check (winamp.isFollowSystemPlaying() && winamp.isActivelyFollowingSystemMedia(),
           "T4.2 Winamp enters active system follow mode when local audio is idle");

    const auto ticker = winamp.buildFollowSystemMarqueeText();
    check (ticker.contains ("[SYS") && ticker.contains ("NetEase Cloud") && ticker.contains ("YOASOBI"),
           "T4.3 Winamp follow marquee contains live system source & track metadata", ticker);

    cmds.clear();
    check (winamp.dispatchFollowSystemTransportForTest (y2k::winamp::HitZone::btnPrev)
           && winamp.dispatchFollowSystemTransportForTest (y2k::winamp::HitZone::btnPlay)
           && winamp.dispatchFollowSystemTransportForTest (y2k::winamp::HitZone::btnNext)
           && cmds.size() == 3
           && cmds[0] == y2k::media::TransportCommand::prevTrack
           && cmds[1] == y2k::media::TransportCommand::playPause
           && cmds[2] == y2k::media::TransportCommand::nextTrack,
           "T4.4 Winamp Prev/Play/Next forward transport commands to SystemMediaService");

    const auto st = winamp.saveModuleSpecificState();
    check ((bool) st.getProperty ("followSystem", false) == true,
           "T4.5 Winamp persists followSystem toggle cleanly");
    winamp.setFollowSystemPlaying (false);
}

void testAutoWakeControllerAndP02Coexistence()
{
    using namespace y2k::standalone;
    AutoWakeController aw;

    AutoWakeInput in;
    in.enabled                = true;
    in.timeoutSec             = 8.0;
    in.mediaPlaying           = true;
    in.latestAudioRmsDb       = -18.0f;
    in.powerFrozen            = false;
    in.hiddenInTray           = false;
    in.isHoveringWindow       = false;
    in.nowSeconds             = 10.0;
    in.lastInteractionSeconds = 0.0;

    auto d = aw.evaluate (in);
    check (! d.overlayHidden, "T5.1 Playing media keeps overlay visible");

    // 暂停 + 静音 7.9s (< 8s)：仍保持可见
    in.mediaPlaying     = false;
    in.latestAudioRmsDb = -90.0f;
    in.nowSeconds       = 20.0;
    aw.evaluate (in);
    in.nowSeconds = 27.9;
    d = aw.evaluate (in);
    check (! d.overlayHidden, "T5.2 Quiet for 7.9s (< 8s timeout) remains visible");

    // 满 8.0s：优雅隐身
    in.nowSeconds = 28.0;
    d = aw.evaluate (in);
    check (d.overlayHidden && d.changed, "T5.3 Quiet >= 8.0s hides overlay");

    // 媒体恢复播放 -> 立即唤醒
    in.mediaPlaying = true;
    in.nowSeconds   = 28.2;
    d = aw.evaluate (in);
    check (! d.overlayHidden && d.changed, "T5.4 Resuming playback immediately wakes overlay");

    // 再次隐身后，音频电平恢复 > -60 dBFS -> 立即唤醒
    in.mediaPlaying = false;
    in.nowSeconds   = 40.0; aw.evaluate (in);
    in.nowSeconds   = 49.0; d = aw.evaluate (in);
    check (d.overlayHidden, "T5.5 Re-enters hidden state after 8s silence");

    in.latestAudioRmsDb = -30.0f;
    in.nowSeconds       = 49.2;
    d = aw.evaluate (in);
    check (! d.overlayHidden && d.changed, "T5.6 Non-silent audio > -60 dBFS immediately wakes overlay");

    // Round 2 Challenge 2: P02 全屏游戏冻结（powerFrozen=true）期间，已隐身窗口绝不能被 un-hide 弹到游戏前面！
    in.latestAudioRmsDb = -90.0f;
    in.nowSeconds       = 60.0; aw.evaluate (in);
    in.nowSeconds       = 70.0; aw.evaluate (in);
    check (aw.isOverlayHidden(), "T5.7 Hidden before fullscreen game starts");
    in.powerFrozen = true;
    in.nowSeconds  = 70.2;
    d = aw.evaluate (in);
    check (d.overlayHidden && ! d.changed,
           "T5.8 P02 fullscreen freeze preserves AutoWake hidden state (never un-hides over 3A game)");

    // 托盘/用户强制唤醒（forceWake）与开关关闭
    in.powerFrozen = false;
    in.nowSeconds  = 80.0; aw.evaluate (in);
    in.nowSeconds  = 90.0; aw.evaluate (in);
    aw.forceWake (90.5);
    check (! aw.isOverlayHidden(), "T5.9 forceWake (tray/hotkey) immediately restores overlay");

    // Round 2 Challenge 2: Editor::setAutoWakeOverlayPaused(true/false) 同步暂停与隐藏/恢复脱离态 NowPlaying 浮窗
    {
        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        check (ed != nullptr, "T5.10a Editor constructed for AutoWake floating pause test");
        if (ed != nullptr)
        {
            ed->setBounds (0, 0, 960, 600);
            ed->resized();
            auto* ws = ed->getWorkspace();
            auto* np = ws->addModuleByType (ModuleType::nowPlaying);
            np->setBounds (20, 20, 340, 140);
            if (np->onPopOutClicked)
                np->onPopOutClicked (*np);
            const bool hadFloating = ed->hasFloatingWindows();
            ed->setAutoWakeOverlayPaused (true);
            const bool pausedFlag = ed->isAutoWakeOverlayPaused();
            ed->setAutoWakeOverlayPaused (false);
            const bool resumedFlag = ! ed->isAutoWakeOverlayPaused();
            check (hadFloating && pausedFlag && resumedFlag,
                   "T5.10b Editor::setAutoWakeOverlayPaused hides/pauses and cleanly restores popped-out NowPlaying windows");
        }
    }
}

void testI18nCoverage()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    const char* const keys[] = {
        "Now Playing",
        "Layout style",
        "Classic Card",
        "Compact Strip",
        "Retro Vinyl",
        "Pixel cover filter",
        "Show album cover",
        "Show transport controls",
        "Show source app badge",
        "Auto-Wake on Music",
        "Auto-Wake on Music (Hide When Silent)",
        "Behavior",
        "SYSTEM MEDIA",
        "VINYL IDLE",
        "No media playing",
        "System Media",
        "Play music in Spotify, NetEase, QQ Music, or browser",
        "Drop a track or play system audio",
        "33 RPM // System SMTC Sync",
        "Follow System Playing",
        "Y2Kmeter (Auto-Wake Standby)"
    };

    int missing = 0;
    juce::String firstMissing;
    for (const char* k : keys)
    {
        const juce::String src (k);
        if (y2k::tr (src) == src)
        {
            ++missing;
            if (firstMissing.isEmpty())
                firstMissing = src;
        }
    }
    check (missing == 0, "T6.1 All P03 zh-CN.lang translations present",
           missing > 0 ? ("first missing: " + firstMissing) : juce::String());
}

// ==========================================================
// 5 张 1120x680 真实软件渲染截图（含活体频谱/波形/VU + 零模块重叠）
// ==========================================================
void clearAllModules (ModuleWorkspace& ws)
{
    while (ws.getNumModules() > 0)
        if (auto* m = ws.getModule (0))
            ws.removeModule (*m);
}

juce::Image captureEditorLive (Y2KmeterAudioProcessor& proc,
                               Y2KmeterAudioProcessorEditor& editor,
                               int w, int h,
                               const std::function<void()>& postPeerSetup = {})
{
    editor.setVisible (true);
    editor.setBounds (0, 0, w, h);
    editor.resized();

    editor.setTopLeftPosition (-20000, -20000);
    editor.addToDesktop (juce::ComponentPeer::windowIsTemporary);
   #if JUCE_WINDOWS
    if (auto* peer = editor.getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif

    pushSyntheticMusicalAudio (proc);
    if (postPeerSetup)
        postPeerSetup();

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    editor.paintEntireComponent (g, true);

    editor.removeFromDesktop();
    editor.setTopLeftPosition (0, 0);
    return img;
}

void dumpP03Screenshots (const juce::File& outDir)
{
    constexpr int kW = 1120;
    constexpr int kH = 680;
    outDir.createDirectory();

    auto& svc = y2k::media::SystemMediaService::getInstance();

    // ------------------------------------------------------
    // 01 & 02: 3 种 NowPlaying 样式全景展示 + 活体仪表（中 / 英）
    // ------------------------------------------------------
    auto dumpAll3Styles = [&] (const juce::String& lang,
                               const y2k::media::SystemMediaSnapshot& mockTrack,
                               const juce::String& fileName)
    {
        loadFreshLanguageAndTypeface (lang);
        svc.setMockSnapshotOverride (true, mockTrack);

        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);

        const int cw = ws->getWidth();
        const int ch = ws->getHeight() - 36; // 扣除底部 toolbar
        const int pad = 6;
        const int gap = 6;

        // 上排：左 Classic Card + 右 Retro Vinyl
        const int row1H = 176;
        const int halfW = (cw - pad * 2 - gap) / 2;
        auto* card  = dynamic_cast<NowPlayingModule*> (ws->addModuleByType (ModuleType::nowPlaying));
        auto* vinyl = dynamic_cast<NowPlayingModule*> (ws->addModuleByType (ModuleType::nowPlaying));
        card->setStyle (NowPlayingModule::Style::classicCard);
        vinyl->setStyle (NowPlayingModule::Style::retroVinyl);
        card->setBounds  (pad, pad, halfW, row1H);
        vinyl->setBounds (pad + halfW + gap, pad, cw - pad * 2 - halfW - gap, row1H);

        // 中排：通栏 Compact Strip
        const int row2Y = pad + row1H + gap;
        const int row2H = 82;
        auto* strip = dynamic_cast<NowPlayingModule*> (ws->addModuleByType (ModuleType::nowPlaying));
        strip->setStyle (NowPlayingModule::Style::compactStrip);
        strip->setBounds (pad, row2Y, cw - pad * 2, row2H);

        // 下排：活体 频谱 + 波形历史 + VU 表（零重叠）
        const int row3Y = row2Y + row2H + gap;
        const int row3H = ch - row3Y - pad;
        const int specW = (cw - pad * 2 - gap * 2) * 44 / 100;
        const int waveW = (cw - pad * 2 - gap * 2) * 32 / 100;
        const int vuW   = (cw - pad * 2 - gap * 2) - specW - waveW;

        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        auto* wave = ws->addModuleByType (ModuleType::waveform);
        auto* vu   = ws->addModuleByType (ModuleType::vuMeter);
        spec->setBounds (pad, row3Y, specW, row3H);
        wave->setBounds (pad + specW + gap, row3Y, waveW, row3H);
        vu->setBounds   (pad + specW + gap + waveW + gap, row3Y, vuW, row3H);

        const auto img = captureEditorLive (proc, *ed, kW, kH);
        check (savePng (img, outDir.getChildFile (fileName)), "Screenshot saved: " + fileName);
    };

    dumpAll3Styles ("zh-CN", makeRichMockTrackZh(), "01_p03_now_playing_all3_styles_zh.png");
    dumpAll3Styles ("en",    makeRichMockTrackEn(), "02_p03_now_playing_all3_styles_en.png");

    // ------------------------------------------------------
    // 03: NowPlayingModule 真实齿轮控制抽屉展开（中文）
    // ------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        svc.setMockSnapshotOverride (true, makeRichMockTrackZh());

        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);

        const int cw = ws->getWidth();
        const int ch = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;

        // 左侧放大 NowPlaying 经典卡片（足够高度清晰展示完整展开的齿轮参数抽屉）
        const int leftW = 540;
        auto* np = dynamic_cast<NowPlayingModule*> (ws->addModuleByType (ModuleType::nowPlaying));
        np->setStyle (NowPlayingModule::Style::classicCard);
        np->setBounds (pad, pad, leftW, ch - pad * 2);

        // 右上黑胶碟片 + 右下活体频谱
        const int rightX = pad + leftW + gap;
        const int rightW = cw - rightX - pad;
        const int topH   = 220;
        auto* vinyl = dynamic_cast<NowPlayingModule*> (ws->addModuleByType (ModuleType::nowPlaying));
        vinyl->setStyle (NowPlayingModule::Style::retroVinyl);
        vinyl->setBounds (rightX, pad, rightW, topH);

        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        spec->setBounds (rightX, pad + topH + gap, rightW, ch - pad * 2 - topH - gap);

        const auto img = captureEditorLive (proc, *ed, kW, kH, [&]()
        {
            np->setControlPanelOpen (true);
            np->refreshControlPanel();
        });
        check (savePng (img, outDir.getChildFile ("03_p03_now_playing_drawer_zh.png")),
               "Screenshot saved: 03_p03_now_playing_drawer_zh.png");
    }

    // ------------------------------------------------------
    // 04: 内置 Winamp 跟随系统 SMTC 歌名 + NowPlaying 黑胶联动（中文）
    // ------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        svc.setMockSnapshotOverride (true, makeRichMockTrackZh());

        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);

        const int cw = ws->getWidth();
        const int ch = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;

        // 右侧放活体频谱 + NowPlaying 黑胶 + 响度（左侧留给 Winamp 经典三段播放器浮层合成）
        const int winampAreaW = 390;
        const int rightX      = pad + winampAreaW + gap;
        const int rightW      = cw - rightX - pad;

        auto* vinyl = dynamic_cast<NowPlayingModule*> (ws->addModuleByType (ModuleType::nowPlaying));
        vinyl->setStyle (NowPlayingModule::Style::retroVinyl);
        vinyl->setBounds (rightX, pad, rightW, 196);

        const int row2Y = pad + 196 + gap;
        const int row2H = ch - row2Y - pad;
        const int specW = rightW * 64 / 100;
        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        auto* loud = ws->addModuleByType (ModuleType::loudness);
        spec->setBounds (rightX, row2Y, specW, row2H);
        loud->setBounds (rightX + specW + gap, row2Y, rightW - specW - gap, row2H);

        juce::Image frame = captureEditorLive (proc, *ed, kW, kH);

        // 真实渲染开启「跟随系统正在播放」的 WinampModule 并叠加在左侧画布（带硬阴影）
        WinampModule winamp;
        winamp.setRenderScale (1.25f);
        winamp.setFollowSystemPlaying (true);
        const int ww = winamp.getWidth()  > 0 ? winamp.getWidth()  : 344;
        const int wh = winamp.getHeight() > 0 ? winamp.getHeight() : 435;
        winamp.setBounds (0, 0, ww, wh);
        winamp.resized();

        juce::Image waImg (juce::Image::ARGB, ww, wh, true, juce::SoftwareImageType {});
        {
            juce::Graphics wg (waImg);
            winamp.paintEntireComponent (wg, true);
        }

        juce::Graphics g (frame);
        const int wx = pad + juce::jmax (8, (winampAreaW - ww) / 2);
        const int wy = 26 + pad + juce::jmax (8, (ch - wh) / 2);
        PinkXP::drawHardShadow (g, { wx, wy, ww, wh }, 6);
        g.setOpacity (1.0f);
        g.drawImageAt (waImg, wx, wy);

        check (savePng (frame, outDir.getChildFile ("04_p03_winamp_smtc_follow_zh.png")),
               "Screenshot saved: 04_p03_winamp_smtc_follow_zh.png");
    }

    // ------------------------------------------------------
    // 05: 透明贴墙听歌伴侣桌搭（真实 BackdropMode::transparent 叠在复古桌面壁纸上，中文）
    // ------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        svc.setMockSnapshotOverride (true, makeRichMockTrackZh());

        struct ScopedTransparentBackdrop
        {
            PinkXP::BackdropMode prev = PinkXP::getBackdropMode();
            ScopedTransparentBackdrop()  { PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent); }
            ~ScopedTransparentBackdrop() { PinkXP::applyBackdropMode (prev); }
        } scopedBackdrop;

        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setPinToDesktopActive (true);
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);

        const int cw = ws->getWidth();
        const int ch = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;

        // 上排：左 NowPlaying 复古黑胶（44%）+ 右 活体频谱（56%）
        const int r1H = 260;
        const int npW = (cw - pad * 2 - gap) * 44 / 100;
        auto* vinyl = dynamic_cast<NowPlayingModule*> (ws->addModuleByType (ModuleType::nowPlaying));
        vinyl->setStyle (NowPlayingModule::Style::retroVinyl);
        vinyl->setBounds (pad, pad, npW, r1H);

        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        spec->setBounds (pad + npW + gap, pad, cw - pad * 2 - npW - gap, r1H);

        // 下排：波形历史 + 示波器 + VU 表（完美透明贴墙听歌桌搭组合）
        const int r2Y = pad + r1H + gap;
        const int r2H = ch - r2Y - pad;
        const int w1  = (cw - pad * 2 - gap * 2) * 40 / 100;
        const int w2  = (cw - pad * 2 - gap * 2) * 32 / 100;
        const int w3  = (cw - pad * 2 - gap * 2) - w1 - w2;
        auto* wave = ws->addModuleByType (ModuleType::waveform);
        auto* osc  = ws->addModuleByType (ModuleType::oscilloscope);
        auto* vu   = ws->addModuleByType (ModuleType::vuMeter);
        wave->setBounds (pad, r2Y, w1, r2H);
        osc->setBounds  (pad + w1 + gap, r2Y, w2, r2H);
        vu->setBounds   (pad + w1 + gap + w2 + gap, r2Y, w3, r2H);

        const auto overlay = captureEditorLive (proc, *ed, kW, kH);

        // 将真透明覆层合成到复古 Y2K 像素桌布壁纸上，清晰展示透明镂空听歌桌搭效果
        juce::Image composite (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics cg (composite);
            cg.fillAll (juce::Colour (0xff12101f));
            // 像素复古桌面格栅 + 窗格光带（纯直角，零渐变模糊）
            cg.setColour (juce::Colour (0xff1c1733));
            for (int y = 0; y < kH; y += 24)
                cg.fillRect (0, y, kW, 1);
            for (int x = 0; x < kW; x += 24)
                cg.fillRect (x, 0, 1, kH);
            // 模拟壁纸上的千禧几何色块装饰（透出半透明窗口质感）
            cg.setColour (juce::Colour (0xff2c1a42));
            cg.fillRect (48, 84, 340, 200);
            cg.setColour (juce::Colour (0xff40225c));
            cg.fillRect (72, 108, 292, 24);
            cg.setColour (juce::Colour (0xff1f2f4a));
            cg.fillRect (640, 340, 420, 240);
            cg.setColour (juce::Colour (0xff2e4a70));
            cg.fillRect (664, 364, 372, 24);

            cg.setOpacity (1.0f);
            cg.drawImageAt (overlay, 0, 0);
        }
        check (savePng (composite, outDir.getChildFile ("05_p03_transparent_listening_desk_zh.png")),
               "Screenshot saved: 05_p03_transparent_listening_desk_zh.png");
    }
}

} // namespace

int main (int argc, char** argv)
{
    setEnvVarPortable ("Y2KM_TEST_MODE", "1");
    setEnvVarPortable ("Y2KM_DISABLE_OS_AUTOSTART", "1");

    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::String screenshotDir;
    for (int i = 1; i < argc; ++i)
    {
        if (juce::String (argv[i]) == "--dump-p03-screenshots" && i + 1 < argc)
            screenshotDir = juce::String (argv[++i]);
    }

    testSystemMediaServiceCore();
    testNowPlayingStylesSkinsAndTransport();
    testPresetPackagePrivacyStripping();
    testWinampSmtcFollowIntegration();
    testAutoWakeControllerAndP02Coexistence();
    testI18nCoverage();

    if (screenshotDir.isNotEmpty())
        dumpP03Screenshots (juce::File (screenshotDir));

    y2k::media::SystemMediaService::getInstance().Shutdown();

    if (gFailures == 0)
    {
        std::cout << "NOW_PLAYING_P03_TEST_ALL_OK\n";
        return 0;
    }

    std::cerr << "NOW_PLAYING_P03_TEST_FAILED count=" << gFailures << "\n";
    return 1;
}
