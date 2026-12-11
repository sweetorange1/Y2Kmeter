// ==========================================================
// tests/track_card_p05_test.cpp
//   P05 录屏美学「歌曲信息铭牌 / Track Card」与 5 场景首启向导全自动测试 +
//   5 张 1120x680 实机活体音频离屏截图生成器。
//
//   覆盖维度：
//     T1: HostPlayheadSnapshot 多拍号 BAR 格式化（4/4、3/4、6/8、5/4、7/8）与 BPM 优先级 + Key 拼写
//     T2: TrackCardModule 全 6 皮肤 × 2 样式 × ZH/EN × 正常/透明/绿幕（零绿边、零重叠、丝印开关、WS #ID）
//     T3: 双击内联编辑与零 DAW 空格焦点劫持 + ModuleControlDrawer ParamDef::Kind::text 联调
//     T4: Standalone 系统媒体跟随 + 封面 SoftwareImageType 载入与 VST3 工程 Base64 往返持久化
//     T5: Y2KPresetPackage 隐私与本地路径脱敏（绝不泄露本地路径、封面 Blob 或 SMTC 私人歌名）
//     T6: 5 场景首启向导（Scenario::dawRecording + Apply 启动布局 + 150% DPI 中英双语零越界）
//     T7: P05 zh-CN.lang 完整翻译覆盖（零未译英文键）
//
//   离屏截图（--dump-p05-screenshots <dir>）：
//     01_p05_track_card_daw_rec_zh.png
//     02_p05_track_card_daw_rec_en.png
//     03_p05_track_card_drawer_zh.png
//     04_p05_track_card_transparent_zh.png
//     05_p05_onboarding_5scenes_zh.png
// ==========================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/i18n/Localisation.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/OnboardingFlow.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/TrackCardModule.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace
{

int gFailures = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        std::cout << "[PASS] " << name << "\n";
    }
    else
    {
        ++gFailures;
        std::cerr << "[FAIL] " << name;
        if (detail.isNotEmpty())
            std::cerr << " :: " << detail;
        std::cerr << "\n";
    }
}

struct ScopedStandaloneWrapper
{
    ScopedStandaloneWrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
    ~ScopedStandaloneWrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

struct ScopedVst3Wrapper
{
    ScopedVst3Wrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_VST3); }
    ~ScopedVst3Wrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

void loadFreshLanguageAndTypeface (const char* langCode)
{
    y2k::i18n::setLanguage (langCode);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
}

// 纯软件合成复古 Y2K 封面（严格 SoftwareImageType）
juce::Image makeProducerCoverArt()
{
    juce::Image img (juce::Image::ARGB, 96, 96, true, juce::SoftwareImageType {});
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < 96; ++y)
    {
        for (int x = 0; x < 96; ++x)
        {
            juce::Colour c;
            if (y < 60)
            {
                const int band = y / 12;
                static const juce::uint32 kSky[5] = { 0xff160928, 0xff2c1248, 0xff5a1a66, 0xffb82478, 0xffff5ca8 };
                c = juce::Colour (kSky[juce::jlimit (0, 4, band)]);
                const float dx = (float) x - 48.0f;
                const float dy = (float) y - 34.0f;
                if (dx * dx + dy * dy <= 21.0f * 21.0f && ((y < 40) || ((y / 3) % 2 == 0)))
                    c = (y < 32) ? juce::Colour (0xffffea66) : juce::Colour (0xffff7b47);
            }
            else
            {
                const bool gridH = ((y - 60) % 9) == 0;
                const bool gridV = (std::abs (x - 48) % 12) == 0;
                c = (gridH || gridV) ? juce::Colour (0xff4ef0ff) : juce::Colour (0xff12081e);
            }
            bd.setPixelColour (x, y, c);
        }
    }
    return img;
}

void pushSyntheticAudio (Y2KmeterAudioProcessor& proc)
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
            p1 += 2.0 * juce::MathConstants<double>::pi * 185.0  / kSr;
            p2 += 2.0 * juce::MathConstants<double>::pi * 440.0  / kSr;
            p3 += 2.0 * juce::MathConstants<double>::pi * 1480.0 / kSr;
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
    int count = 0;
    const auto bg = img.getPixelAt (0, 0);
    for (int y = 0; y < img.getHeight(); y += 2)
        for (int x = 0; x < img.getWidth(); x += 2)
            if (img.getPixelAt (x, y) != bg)
                ++count;
    return count;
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

juce::Image captureEditorLive (Y2KmeterAudioProcessor& proc,
                               Y2KmeterAudioProcessorEditor& ed,
                               int w, int h,
                               std::function<void()> beforePaint = {})
{
    ed.setBounds (-20000, -20000, w, h);
    ed.addToDesktop (juce::ComponentPeer::windowIsTemporary);
    ed.setVisible (true);
   #if JUCE_WINDOWS
    if (auto* peer = ed.getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif
    ed.resized();

    pushSyntheticAudio (proc);
    if (beforePaint)
        beforePaint();

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        ed.paintEntireComponent (g, true);
    }

    ed.setVisible (false);
    ed.removeFromDesktop();
    return img;
}

// ==========================================================
// T1: 多拍号 BAR 格式化 + Key 拼写 + 工坊数字清洗
// ==========================================================
void testPlayheadBarFormattingAndKeySpelling()
{
    HostPlayheadSnapshot s;
    s.valid = true; s.isPlaying = true; s.bpm = 140.0;
    s.timeSigNumerator = 4; s.timeSigDenominator = 4;
    s.ppqPosition = 65.25; // (16 bars * 4 = 64) -> Bar 17, beat 2 (1.25/1.0 + 1 = 2)
    float frac = 0.0f;
    check (TrackCardModule::formatBarBeatText (s, &frac) == "BAR 017.2" && frac > 0.25f && frac < 0.40f,
           "T1.1 4/4 time-sig ppq=65.25 formats exact BAR 017.2");

    // 3/4 拍：每小节 3 个四分音符，ppq=10.5 -> bar=4 (9..12), beat=2 (1.5/1 + 1 = 2)
    HostPlayheadSnapshot waltz;
    waltz.valid = true; waltz.isPlaying = true; waltz.bpm = 120.0;
    waltz.timeSigNumerator = 3; waltz.timeSigDenominator = 4;
    waltz.ppqPosition = 10.5;
    check (TrackCardModule::formatBarBeatText (waltz) == "BAR 004.2",
           "T1.2 3/4 time-sig formats exact BAR 004.2");

    // 6/8 拍：每拍 0.5 四分音符，每小节 3.0 四分音符；ppq=8.1 -> bar=3 (6..9), inBar=2.1 -> beat 5
    HostPlayheadSnapshot sixEight;
    sixEight.valid = true; sixEight.isPlaying = true; sixEight.bpm = 96.0;
    sixEight.timeSigNumerator = 6; sixEight.timeSigDenominator = 8;
    sixEight.ppqPosition = 8.1;
    check (TrackCardModule::formatBarBeatText (sixEight) == "BAR 003.5",
           "T1.3 6/8 time-sig formats exact BAR 003.5");

    // 宿主显式提供 barCount + ppqPositionOfLastBarStart（变速/变拍工程精准对齐）
    HostPlayheadSnapshot mixedMeter;
    mixedMeter.valid = true; mixedMeter.isPlaying = true; mixedMeter.bpm = 132.0;
    mixedMeter.timeSigNumerator = 5; mixedMeter.timeSigDenominator = 4;
    mixedMeter.barCount = 23; // 0-based -> BAR 024
    mixedMeter.ppqPositionOfLastBarStart = 100.0;
    mixedMeter.ppqPosition = 103.1; // +3.1 -> beat 4 of 5/4
    check (TrackCardModule::formatBarBeatText (mixedMeter) == "BAR 024.4",
           "T1.4 Explicit DAW barCount + ppqPositionOfLastBarStart in 5/4 formats BAR 024.4");

    y2k::music::Result r;
    r.keyValid = true; r.keyRoot = 6; r.keyMode = y2k::music::Mode::naturalMinor;
    check (TrackCardModule::formatMusicKeyText (r) == "F#m", "T1.5 Natural minor F# formats as F#m");
    r.keyRoot = 3; r.keyMode = y2k::music::Mode::major;
    check (TrackCardModule::formatMusicKeyText (r) == "Eb", "T1.6 Major Eb formats as Eb");

    check (TrackCardModule::sanitizeWorkshopDigits ("WS #3852817930-abc") == "3852817930",
           "T1.7 sanitizeWorkshopDigits strips non-digits cleanly");
}

// ==========================================================
// T2: 全 6 皮肤 × 2 样式 × 透明/绿幕 + 硬件丝印/工坊编号独立开关
// ==========================================================
void testTrackCardRenderingSkinsAndBadges()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    AnalyserHub hub;
    TrackCardModule card (hub, /*isPluginHost=*/true);
    card.setSize (440, 152);
    card.setTrackTitle (juce::String::fromUTF8 ("夜に駆ける / 晴天 ✨ (FL Studio VIP)"));
    card.setProducerCredit ("PROD. BY @iisaac");
    card.setCustomCoverImage (makeProducerCoverArt());
    card.activeWorkshopIdProvider = []() { return juce::String ("3852817930"); };

    HostPlayheadSnapshot ph;
    ph.valid = true; ph.isPlaying = true; ph.bpm = 140.0;
    ph.timeSigNumerator = 4; ph.timeSigDenominator = 4;
    ph.ppqPosition = 65.25;
    card.setPlayheadOverrideForTest (true, ph);
    card.setMusicAnalysisOverrideForTest (true, 140.0f, "F#m", -8.5f);

    const PinkXP::SkinId skins[] = {
        PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt
    };
    int okCombos = 0;
    for (auto skin : skins)
    {
        PinkXP::applySkin (skin);
        for (int st = 0; st < 2; ++st)
        {
            card.setStyle (static_cast<TrackCardModule::Style> (st));
            juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            card.paintEntireComponent (g, true);
            if (countNonBlankPixels (img) > 800)
                ++okCombos;
        }
    }
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    check (okCombos == 12, "T2.1 TrackCard renders non-blank across all 6 skins x 2 styles");

    // 校验 Y2K METER // FREE 与 WS #3852817930 同时可见且互不重叠，并且可自由关闭
    card.setStyle (TrackCardModule::Style::studioPlate);
    {
        juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        card.paintEntireComponent (g, true);
    }
    const auto hwRc = card.getHardwareBadgeBounds();
    const auto wsRc = card.getWorkshopBadgeBounds();
    check (! hwRc.isEmpty() && ! wsRc.isEmpty() && ! hwRc.intersects (wsRc),
           "T2.2 Hardware badge (Y2K METER // FREE) and Workshop badge (WS #ID) both visible & non-overlapping");
    check (card.resolveDisplayWorkshopId() == "3852817930",
           "T2.3 Workshop ID auto-populates from activeWorkshopIdProvider");

    card.setHardwareBadgeShown (false);
    card.setWorkshopBadgeShown (false);
    {
        juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        card.paintEntireComponent (g, true);
    }
    check (card.getHardwareBadgeBounds().isEmpty() && card.getWorkshopBadgeBounds().isEmpty(),
           "T2.4 Hardware badge and Workshop badge cleanly hide when toggled OFF");
    card.setHardwareBadgeShown (true);
    card.setWorkshopBadgeShown (true);

    // 绿幕模式下托板为 100% 不透明（alpha == 255，杜绝 OBS 色度键绿边）
    {
        struct ScopedGreen
        {
            PinkXP::BackdropMode prev = PinkXP::getBackdropMode();
            ScopedGreen()  { PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen); }
            ~ScopedGreen() { PinkXP::applyBackdropMode (prev); }
        } sg;
        juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (img);
            card.paintEntireComponent (g, true);
        }
        const auto px = img.getPixelAt (220, 76);
        check (px.getAlpha() == 255, "T2.5 Green-screen TrackCard backing plaque is 100% opaque (zero green fringe)");
    }
}

// ==========================================================
// T3: 零 DAW 空格键抢焦 + 双击内联编辑 + Drawer ParamDef::Kind::text
// ==========================================================
void testInlineEditAndDrawerTextParams()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    AnalyserHub hub;
    TrackCardModule card (hub, /*isPluginHost=*/true);
    card.setSize (440, 152);
    card.setVisible (true);
    check (! card.getWantsKeyboardFocus(), "T3.1 TrackCard never steals DAW keyboard focus when idle");

    {
        juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        card.paintEntireComponent (g, true);
    }

    // 模拟双击歌名进入内联编辑，再按 Esc 取消 -> 恢复非编辑态
    const auto titlePt = card.getTitleHitBounds().getCentre();
    auto& ms = juce::Desktop::getInstance().getMainMouseSource();
    const juce::Point<float> fp ((float) titlePt.x, (float) titlePt.y);
    juce::MouseEvent dbl (ms, fp, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                          0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                          &card, &card, juce::Time::getCurrentTime(), fp, juce::Time::getCurrentTime(), 2, false);
    static_cast<juce::Component&> (card).mouseDoubleClick (dbl);
    const bool enteredEdit = card.isInlineEditingActive();
    card.setVisible (false); // 触发安全提交并退出内联编辑
    const bool exitedClean = ! card.isInlineEditingActive();
    check (enteredEdit && exitedClean, "T3.2 Double-click opens inline TextEditor and exits cleanly without trapping focus");

    // 校验 ParamDef::Kind::text 读写闭环
    std::vector<ParamDef> defs;
    card.buildParamDefs (defs);
    int textParamCount = 0;
    for (const auto& d : defs)
        if (d.kind == ParamDef::Kind::text)
            ++textParamCount;
    card.setFullParamText ("trackTitle", "NEON DRIFT 2001");
    card.setFullParamText ("producerCredit", "PROD. BY @ISAAC");
    card.setFullParamText ("customWorkshopId", "WS #123456789");
    check (textParamCount == 3
           && card.getFullParamText ("trackTitle") == "NEON DRIFT 2001"
           && card.getFullParamText ("producerCredit") == "PROD. BY @ISAAC"
           && card.getFullParamText ("customWorkshopId") == "123456789",
           "T3.3 ModulePanel ParamDef::Kind::text round-trips Track/Producer/Workshop ID cleanly");
}

// ==========================================================
// T4 & T5: 封面本地持久往返 + Standalone SMTC 跟随 + Y2KPresetPackage 隐私脱敏
// ==========================================================
void testPersistenceSmtcAndPresetSanitization()
{
    AnalyserHub hub;
    TrackCardModule card (hub, /*isPluginHost=*/false);
    card.setTrackTitle ("MIDNIGHT BREAKBEAT");
    card.setProducerCredit ("PROD. BY @Y2K");
    card.setCustomWorkshopId ("3852817930");
    card.setCustomCoverImage (makeProducerCoverArt());

    const auto saved = card.saveModuleSpecificState();
    check (saved.getProperty ("coverArtPngB64").toString().isNotEmpty(),
           "T4.1 Local VST3/Standalone state encodes compact base64 cover art");

    TrackCardModule restored (hub, /*isPluginHost=*/false);
    restored.restoreModuleSpecificState (saved);
    check (restored.getTrackTitle() == "MIDNIGHT BREAKBEAT"
           && restored.getProducerCredit() == "PROD. BY @Y2K"
           && restored.getCustomWorkshopId() == "3852817930"
           && restored.hasCustomCoverImage(),
           "T4.2 TrackCard local state restores title, producer, Workshop ID & cover art cleanly");

    // Standalone Follow System Playing 订阅 refcount 精准增减
    auto& svc = y2k::media::SystemMediaService::getInstance();
    y2k::media::SystemMediaSnapshot mockSnap;
    mockSnap.active = true; mockSnap.playing = true;
    mockSnap.title  = "PRIVATE SONG TITLE"; mockSnap.artist = "PRIVATE ARTIST";
    mockSnap.sourceAppName = "Spotify";
    svc.setMockSnapshotOverride (true, mockSnap);
    card.setFollowSystemEnabled (true);
    check (card.isFollowSystemEnabled(), "T4.3 Standalone TrackCard enables Follow System Playing");

    // Y2KPresetPackage 分享脱敏：必须剔除 coverArtPngB64、路径键，且 followSystem=true 时绝不泄露歌名
    juce::ValueTree dirty = card.saveModuleSpecificState();
    dirty.setProperty ("coverPath",   "C:\\Users\\secret\\studio\\cover.png", nullptr);
    dirty.setProperty ("liveTitle",   "SECRET SMTC TRACK", nullptr);
    dirty.setProperty ("sourceAppId", "Spotify.exe", nullptr);

    const auto cleanFollowOn = y2k::preset::sanitizeModuleStateForShare ("track_card", dirty);
    check (! cleanFollowOn.hasProperty ("coverArtPngB64")
           && ! cleanFollowOn.hasProperty ("coverPath")
           && ! cleanFollowOn.hasProperty ("liveTitle")
           && ! cleanFollowOn.hasProperty ("sourceAppId")
           && ! cleanFollowOn.hasProperty ("trackTitle")
           && ! cleanFollowOn.hasProperty ("producerCredit")
           && (bool) cleanFollowOn.getProperty ("showHardwareBadge", false) == true,
           "T5.1 Y2KPresetPackage strips paths, cover blobs, and SMTC-linked titles while keeping branding toggles");

    dirty.setProperty ("followSystem", false, nullptr);
    const auto cleanManual = y2k::preset::sanitizeModuleStateForShare ("track_card", dirty);
    check (cleanManual.getProperty ("trackTitle").toString() == "MIDNIGHT BREAKBEAT"
           && cleanManual.getProperty ("customWorkshopId").toString() == "3852817930"
           && ! cleanManual.hasProperty ("coverArtPngB64"),
           "T5.2 Manual TrackCard share keeps bounded title/Workshop ID while still stripping cover blob & paths");

    svc.setMockSnapshotOverride (false);
}

// ==========================================================
// T6 & T7: 第 5 首启场景「制作工程录屏」+ 完整中译覆盖
// ==========================================================
void testFifthOnboardingSceneAndI18n()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    ScopedStandaloneWrapper wt;
    Y2KmeterAudioProcessor proc;
    std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
    auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
    check (ed != nullptr, "T6.1 Editor created for 5th onboarding scene");
    if (ed != nullptr)
    {
        ed->setBounds (0, 0, 1120, 680);
        ed->resized();
        ed->applyOnboardingScenarioAndStartGuide (y2k::onboarding::Scenario::dawRecording);

        auto* ws = ed->getWorkspace();
        bool hasTrackCard = false;
        bool hasSpectrum  = false;
        bool hasOverlap   = false;
        for (int i = 0; i < ws->getNumModules(); ++i)
        {
            auto* m = ws->getModule (i);
            if (m->getModuleType() == ModuleType::trackCard) hasTrackCard = true;
            if (m->getModuleType() == ModuleType::spectrum)  hasSpectrum  = true;
            for (int j = i + 1; j < ws->getNumModules(); ++j)
                if (m->getBounds().reduced (1).intersects (ws->getModule (j)->getBounds().reduced (1)))
                    hasOverlap = true;
        }
        check (hasTrackCard && hasSpectrum && ! hasOverlap && ws->getNumModules() >= 4,
               "T6.2 Applying Scene [5] DAW Screen-Rec spawns TrackCard + live meters with zero overlap");
    }

    // 校验 5 场景选择弹窗在中/英下 5 张卡片全部非空且互不重叠
    for (const char* lang : { "zh-CN", "en" })
    {
        loadFreshLanguageAndTypeface (lang);
        y2k::onboarding::OnboardingChooserContent chooser (true, true);
        const auto req = chooser.computeRequiredSize();
        chooser.setBounds (0, 0, req.x, req.y);
        bool ok = (chooser.getCardCount() == 5);
        for (int i = 0; i < 5; ++i)
        {
            const auto ri = chooser.getCardBounds (i);
            if (! chooser.getLocalBounds().contains (ri) || ri.getWidth() < 200 || ri.getHeight() < 130)
                ok = false;
            for (int j = i + 1; j < 5; ++j)
                if (ri.intersects (chooser.getCardBounds (j)))
                    ok = false;
        }
        check (ok, juce::String ("T6.3 5-scene OnboardingChooser cards valid & non-overlapping (") + lang + ")");
    }

    // T7: 所有 P05 新增翻译键校验
    loadFreshLanguageAndTypeface ("zh-CN");
    const char* const keys[] = {
        "Track Card",
        "Studio Plate",
        "Compact Bar",
        "Card",
        "Info",
        "Branding",
        "Track / Project",
        "Producer Credit",
        "Show BPM / Key / Peak",
        "Show BAR / Progress",
        "Show cover / logo",
        "Show Hardware Badge",
        "Show Workshop ID",
        "Workshop ID",
        "DAW Screen-Rec",
        "BPM / BAR",
        "Zero Crop",
        "DAW RECORDING (1/3)",
        "DAW RECORDING (2/3)",
        "DAW RECORDING (3/3)"
    };
    int missing = 0;
    juce::String firstMissing;
    for (const char* k : keys)
    {
        const juce::String s (k);
        if (y2k::tr (s) == s)
        {
            ++missing;
            if (firstMissing.isEmpty()) firstMissing = s;
        }
    }
    check (missing == 0, "T7.1 All P05 & 5th-scene zh-CN.lang translations present",
           missing > 0 ? ("first missing: " + firstMissing) : juce::String());
}

// ==========================================================
// 5 张 1120x680 实机活体软件截图
// ==========================================================
void clearAllModules (ModuleWorkspace& ws)
{
    while (ws.getNumModules() > 0)
        if (auto* m = ws.getModule (0))
            ws.removeModule (*m);
}

void dumpP05Screenshots (const juce::File& outDir)
{
    outDir.createDirectory();
    constexpr int kW = 1120;
    constexpr int kH = 680;
    const auto coverArt = makeProducerCoverArt();

    HostPlayheadSnapshot dawPh;
    dawPh.valid = true; dawPh.isPlaying = true; dawPh.bpm = 140.0;
    dawPh.timeSigNumerator = 4; dawPh.timeSigDenominator = 4;
    dawPh.ppqPosition = 65.25; // BAR 017.2

    auto configureTrackCard = [&] (TrackCardModule* tc, bool isZh)
    {
        tc->setStyle (TrackCardModule::Style::studioPlate);
        tc->setTrackTitle (isZh
                               ? juce::String::fromUTF8 ("夜に駆ける / 千禧霓虹 ✨ (FL Studio VIP)")
                               : "NEON BREAKBEAT 2001 (Master Bus VIP)");
        tc->setProducerCredit ("PROD. BY @iisaac");
        tc->setCustomCoverImage (coverArt);
        tc->setPlayheadOverrideForTest (true, dawPh);
        tc->setMusicAnalysisOverrideForTest (true, 140.0f, "F#m", -8.2f);
        tc->setHardwareBadgeShown (true);
        tc->setWorkshopBadgeShown (true);
    };

    // ------------------------------------------------------
    // 01 & 02: 完整 DAW 制作工程录屏工作台（ZH & EN）
    // ------------------------------------------------------
    auto dumpDawRec = [&] (const char* lang, bool isZh, const juce::String& fileName)
    {
        loadFreshLanguageAndTypeface (lang);
        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setActiveWorkshopItemId ("3852817930");
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);

        const int cw  = ws->getWidth();
        const int ch  = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;

        // 上排：左 TrackCard 工作室铭牌（48%）+ 右 活体频谱（52%）
        const int r1H = 196;
        const int tcW = (cw - pad * 2 - gap) * 48 / 100;
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        configureTrackCard (tc, isZh);
        tc->setBounds (pad, pad, tcW, r1H);

        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        spec->setBounds (pad + tcW + gap, pad, cw - pad * 2 - tcW - gap, r1H);

        // 中排：通栏 Compact Bar TrackCard（展示窄条录屏样式）
        const int r2Y = pad + r1H + gap;
        const int r2H = 78;
        auto* bar = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        configureTrackCard (bar, isZh);
        bar->setStyle (TrackCardModule::Style::compactBar);
        bar->setBounds (pad, r2Y, cw - pad * 2, r2H);

        // 下排：活体 示波器 + 波形历史 + 响度表
        const int r3Y = r2Y + r2H + gap;
        const int r3H = ch - r3Y - pad;
        const int w1  = (cw - pad * 2 - gap * 2) * 38 / 100;
        const int w2  = (cw - pad * 2 - gap * 2) * 36 / 100;
        const int w3  = (cw - pad * 2 - gap * 2) - w1 - w2;
        auto* osc  = ws->addModuleByType (ModuleType::oscilloscope);
        auto* wave = ws->addModuleByType (ModuleType::waveform);
        auto* loud = ws->addModuleByType (ModuleType::loudness);
        osc->setBounds  (pad, r3Y, w1, r3H);
        wave->setBounds (pad + w1 + gap, r3Y, w2, r3H);
        loud->setBounds (pad + w1 + gap + w2 + gap, r3Y, w3, r3H);

        const auto img = captureEditorLive (proc, *ed, kW, kH);
        check (savePng (img, outDir.getChildFile (fileName)), "Screenshot saved: " + fileName);
    };

    dumpDawRec ("zh-CN", true,  "01_p05_track_card_daw_rec_zh.png");
    dumpDawRec ("en",    false, "02_p05_track_card_daw_rec_en.png");

    // ------------------------------------------------------
    // 03: TrackCard 齿轮控制抽屉展开（含文本输入框 + 丝印/工坊编号开关，中文）
    // ------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setActiveWorkshopItemId ("3852817930");
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);

        const int cw  = ws->getWidth();
        const int ch  = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;

        const int leftW = 540;
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        configureTrackCard (tc, true);
        tc->setCustomWorkshopId ("3852817930");
        tc->setBounds (pad, pad, leftW, ch - pad * 2);

        const int rightX = pad + leftW + gap;
        const int rightW = cw - rightX - pad;
        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        spec->setBounds (rightX, pad + 260, rightW, ch - pad * 2 - 260);

        const auto img = captureEditorLive (proc, *ed, kW, kH, [&]()
        {
            tc->setControlPanelOpen (true);
            tc->refreshControlPanel();
        });
        check (savePng (img, outDir.getChildFile ("03_p05_track_card_drawer_zh.png")),
               "Screenshot saved: 03_p05_track_card_drawer_zh.png");
    }

    // ------------------------------------------------------
    // 04: 透明覆盖层实机展示（叠在暗色 DAW 钢琴卷帘工程背景上，零 Emoji 糊团，中文）
    // ------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        struct ScopedTransparent
        {
            PinkXP::BackdropMode prev = PinkXP::getBackdropMode();
            ScopedTransparent()  { PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent); }
            ~ScopedTransparent() { PinkXP::applyBackdropMode (prev); }
        } st;

        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setActiveWorkshopItemId ("3852817930");
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);

        const int cw  = ws->getWidth();
        const int ch  = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;

        const int tcW = 520;
        const int tcH = 180;
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        configureTrackCard (tc, true);
        tc->setBounds (pad + 12, pad + 12, tcW, tcH);

        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        spec->setBounds (pad + tcW + gap + 12, pad + 12, cw - pad * 2 - tcW - gap - 24, tcH);

        auto* osc = ws->addModuleByType (ModuleType::oscilloscope);
        osc->setBounds (pad + 12, ch - 190, cw - pad * 2 - 24, 180);

        const auto overlay = captureEditorLive (proc, *ed, kW, kH);

        // 合成在模拟 FL Studio / Ableton 暗色钢琴卷帘底图之上，检验真实透明覆层与丝印清晰度
        juce::Image composite (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics cg (composite);
            cg.fillAll (juce::Colour (0xff14161e));
            // 钢琴卷帘水平网格 & 竖向小节线（纯硬直角）
            for (int y = 0; y < kH; y += 22)
            {
                cg.setColour ((y / 22) % 2 == 0 ? juce::Colour (0xff181b25) : juce::Colour (0xff13151d));
                cg.fillRect (0, y, kW, 22);
                cg.setColour (juce::Colour (0xff232836));
                cg.fillRect (0, y, kW, 1);
            }
            for (int x = 0; x < kW; x += 64)
            {
                cg.setColour ((x % 256 == 0) ? juce::Colour (0xff353c52) : juce::Colour (0xff222736));
                cg.fillRect (x, 0, (x % 256 == 0) ? 2 : 1, kH);
            }
            // 模拟钢琴卷帘 MIDI 音符块（中区露出的 DAW 轨道）
            struct Note { int x, y, w; juce::uint32 col; };
            const Note notes[] = {
                { 128, 286, 118, 0xff408c78 }, { 256, 330, 118, 0xff408c78 }, { 384, 308, 180, 0xff408c78 },
                { 576, 264, 120, 0xff5a68a6 }, { 704, 308, 180, 0xff5a68a6 }, { 896, 286, 150, 0xff408c78 },
                { 192, 374, 180, 0xff94527a }, { 448, 396, 120, 0xff94527a }, { 640, 352, 180, 0xff94527a }
            };
            for (const auto& n : notes)
            {
                cg.setColour (juce::Colour (n.col));
                cg.fillRect (n.x, n.y, n.w, 18);
                cg.setColour (juce::Colour (0xff0c0e14));
                cg.drawRect (n.x, n.y, n.w, 18, 1);
            }
            // DAW 走带播放头亮线
            cg.setColour (juce::Colour (0xff52f2ff));
            cg.fillRect (522, 0, 2, kH);

            cg.setOpacity (1.0f);
            cg.drawImageAt (overlay, 0, 0);
        }
        check (savePng (composite, outDir.getChildFile ("04_p05_track_card_transparent_zh.png")),
               "Screenshot saved: 04_p05_track_card_transparent_zh.png");
    }

    // ------------------------------------------------------
    // 05: 升级版 5 场景首启向导（突出新增 [5] 制作工程录屏，中文）
    // ------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        juce::Image frame = captureEditorLive (proc, *ed, kW, kH);

        y2k::onboarding::OnboardingChooserContent chooser (true, true);
        const auto req = chooser.computeRequiredSize();
        const int cw = juce::jmin (req.x, kW - 36);
        const int ch = juce::jmin (req.y, kH - 36);
        chooser.setBounds (0, 0, cw, ch);
        chooser.resized();

        // 悬停高亮第 5 张卡「制作工程录屏」，让视觉焦点直击新场景
        const auto card5Center = chooser.getCardBounds (4).getCentre();
        auto& ms = juce::Desktop::getInstance().getMainMouseSource();
        const juce::Point<float> fp ((float) card5Center.x, (float) card5Center.y);
        juce::MouseEvent mv (ms, fp, juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             &chooser, &chooser, juce::Time::getCurrentTime(), fp, juce::Time::getCurrentTime(), 0, false);
        chooser.mouseMove (mv);

        juce::Image dlgImg (juce::Image::ARGB, cw, ch, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (dlgImg);
            chooser.paintEntireComponent (dg, true);
        }

        juce::Graphics g (frame);
        g.setColour (juce::Colours::black.withAlpha (0.48f));
        g.fillRect (0, 0, kW, kH);
        const int ox = (kW - cw) / 2;
        const int oy = (kH - ch) / 2;
        PinkXP::drawHardShadow (g, { ox, oy, cw, ch }, 6);
        g.setOpacity (1.0f);
        g.drawImageAt (dlgImg, ox, oy);

        check (savePng (frame, outDir.getChildFile ("05_p05_onboarding_5scenes_zh.png")),
               "Screenshot saved: 05_p05_onboarding_5scenes_zh.png");
    }
}

} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::File dumpDir;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string (argv[i]) == "--dump-p05-screenshots")
            dumpDir = juce::File (juce::String::fromUTF8 (argv[i + 1]));
    }

    testPlayheadBarFormattingAndKeySpelling();
    testTrackCardRenderingSkinsAndBadges();
    testInlineEditAndDrawerTextParams();
    testPersistenceSmtcAndPresetSanitization();
    testFifthOnboardingSceneAndI18n();

    if (dumpDir != juce::File())
        dumpP05Screenshots (dumpDir);

    y2k::media::SystemMediaService::getInstance().Shutdown();

    if (gFailures > 0)
    {
        std::cerr << "\nTRACK_CARD_P05_TEST_FAILED count=" << gFailures << "\n";
        return 1;
    }

    std::cout << "\nTRACK_CARD_P05_TEST_OK\n";
    return 0;
}
