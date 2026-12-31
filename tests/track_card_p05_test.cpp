// ==========================================================
// tests/track_card_p05_test.cpp
//   P05 录屏美学「歌曲信息铭牌 / Track Card」与 5 场景首启向导全自动测试 +
//   5 张 1120x680 实机活体音频离屏截图生成器。
//
//   覆盖维度：
//     T1: HostPlayheadSnapshot 多拍号 BAR 格式化（4/4、3/4、6/8、5/4、7/8）与 BPM 优先级 + Key 拼写
//     T2: TrackCardModule 全 15 款视觉风格 × 6 版式，检查标题、硬件丝印和绿幕托板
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
#include "scoped_test_gui.h"

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/i18n/Localisation.h"
#include "source/preset/DeskShortCode.h"
#include "source/preset/VerticalFramePresets.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/OnboardingFlow.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/UiPrefs.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "millennium_meter_shots.h"

#include <atomic>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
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
}

// ==========================================================
// T2: 全 15 款视觉风格 × 6 版式 + 强制常驻硬件丝印 + 默认关闭像素滤镜
// ==========================================================
struct CardSkin
{
    PinkXP::SkinId id;
    int variant;
    juce::String name;

    void apply() const
    {
        // Keep one palette across the matrix, including both desktop and metal finishes.
        PinkXP::restoreSkin (id, id == PinkXP::SkinId::pinkXP ? variant : 0,
                                 id == PinkXP::SkinId::chrome ? variant : 0);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    }
};

const std::vector<CardSkin>& trackCardSkins()
{
    static const auto choices = []
    {
        std::vector<CardSkin> result;
        for (const auto& skin : PinkXP::getAllSkins())
        {
            const bool desktop = skin.id == PinkXP::SkinId::pinkXP;
            const bool metal = skin.id == PinkXP::SkinId::chrome;
            result.push_back ({ skin.id, 0, skin.displayName });
            if (desktop || metal)
                result.push_back ({ skin.id, 1, desktop ? "Luna Desktop" : "Liquid Mercury" });
        }
        return result;
    }();
    return choices;
}

constexpr int kCardSkinCount = 18;
constexpr int kCardCombinations = kCardSkinCount * TrackCardModule::kStyleCount;

void testTrackCardRenderingSkinsAndBadges()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    AnalyserHub hub;
    TrackCardModule card (hub, /*isPluginHost=*/true);
    card.setSize (440, 152);
    card.setTrackTitle (juce::String::fromUTF8 ("夜に駆ける / 晴天 ✨ (FL Studio VIP)"));
    card.setProducerCredit ("PROD. BY @iisaac");

    // 校验像素复古封面滤镜默认关闭（含全新构造与 restoreModuleSpecificState 缺省键回退）
    check (! card.isPixelCoverFilterEnabled(),
           "T2.0 pixelCoverFilter defaults OFF on new TrackCardModule");
    {
        TrackCardModule emptyRestored (hub, /*isPluginHost=*/false);
        emptyRestored.setPixelCoverFilterEnabled (true);
        emptyRestored.restoreModuleSpecificState (juce::ValueTree ("TrackCardState"));
        check (! emptyRestored.isPixelCoverFilterEnabled(),
               "T2.0b restoreModuleSpecificState defaults pixelCoverFilter to OFF when property absent");
    }

    HostPlayheadSnapshot ph;
    ph.valid = true; ph.isPlaying = true; ph.bpm = 140.0;
    ph.timeSigNumerator = 4; ph.timeSigDenominator = 4;
    ph.ppqPosition = 65.25;
    card.setPlayheadOverrideForTest (true, ph);
    card.setPeakDbOverrideForTest (true, -8.5f);

    const auto& skins = trackCardSkins();
    check (skins.size() == kCardSkinCount, "T2.0c TrackCard matrix covers all 18 menu choices");
    int okCombos = 0;
    juce::String missed;
    for (const auto& skin : skins)
    {
        skin.apply();
        for (int st = 0; st < TrackCardModule::kStyleCount; ++st)
        {
            card.setStyle (static_cast<TrackCardModule::Style> (st));
            const int cardH = (st == (int) TrackCardModule::Style::posterHero) ? 240 : 152;
            card.setSize (440, cardH);
            juce::Image img (juce::Image::ARGB, 440, cardH, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            card.paintEntireComponent (g, true);
            const bool hasBadge = ! card.getHardwareBadgeBounds().isEmpty();
            const bool hasTitle = ! card.getTitleHitBounds().isEmpty();
            if (PinkXP::getCurrentSkin() == skin.id && PinkXP::getSkinVariant (skin.id) == skin.variant
                && countNonBlankPixels (img) > 800 && hasBadge && hasTitle)
                ++okCombos;
            else
                missed << skin.name << "/" << st << " ";
        }
    }
    card.setSize (440, 152);
    PinkXP::restoreSkin (PinkXP::SkinId::pinkXP, 0, 0);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    check (okCombos == kCardCombinations,
           "T2.1 TrackCard renders non-blank with valid badge & title across all 18 skins x 6 styles", missed);

    // 校验 Y2K METER // FREE 常驻强制显示（无法关闭、零 WS #ID 残留）
    card.setStyle (TrackCardModule::Style::studioPlate);
    {
        juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        card.paintEntireComponent (g, true);
    }
    const auto hwRc = card.getHardwareBadgeBounds();
    check (! hwRc.isEmpty() && card.getLastHardwareBadgeTextForTest() == "Y2K METER // FREE",
           "T2.2 Hardware badge (Y2K METER // FREE) is ALWAYS ON at >=320px");

    // 绿幕模式下全 6 种样式托板均为 100% 不透明（alpha == 255，杜绝 OBS 色度键绿边）
    card.setCustomCoverImage (makeProducerCoverArt());
    {
        struct ScopedGreen
        {
            PinkXP::BackdropMode prev = PinkXP::getBackdropMode();
            ScopedGreen()  { PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen); }
            ~ScopedGreen() { PinkXP::applyBackdropMode (prev); }
        } sg;
        int greenOpaqueCount = 0;
        for (int st = 0; st < TrackCardModule::kStyleCount; ++st)
        {
            card.setStyle (static_cast<TrackCardModule::Style> (st));
            card.setSize (440, st == (int) TrackCardModule::Style::posterHero ? 240 : 152);
            juce::Image img (juce::Image::ARGB, card.getWidth(), card.getHeight(), true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                card.paintEntireComponent (g, true);
            }
            const auto px = img.getPixelAt (card.getWidth() / 2, card.getHeight() / 2);
            if (px.getAlpha() == 255)
                ++greenOpaqueCount;
        }
        card.setStyle (TrackCardModule::Style::studioPlate);
        card.setSize (440, 152);
        check (greenOpaqueCount == TrackCardModule::kStyleCount,
               "T2.3 Green-screen TrackCard backing plaque is 100% opaque across all 6 styles (zero green fringe)");
    }
}

// ==========================================================
// T3: 零 DAW 空格键抢焦 + 双击内联编辑 + Standalone vs VST3 严格隔离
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

    // 模拟双击歌名进入内联编辑，再退出 -> 恢复非编辑态
    const auto titlePt = card.getTitleHitBounds().getCentre();
    auto ms = juce::Desktop::getInstance().getMainMouseSource();
    const juce::Point<float> fp ((float) titlePt.x, (float) titlePt.y);
    juce::MouseEvent dbl (ms, fp, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                          0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                          &card, &card, juce::Time::getCurrentTime(), fp, juce::Time::getCurrentTime(), 2, false);
    static_cast<juce::Component&> (card).mouseDoubleClick (dbl);
    const bool enteredEdit = card.isInlineEditingActive();
    card.setVisible (false); // 触发安全提交并退出内联编辑
    const bool exitedClean = ! card.isInlineEditingActive();
    check (enteredEdit && exitedClean, "T3.2 Double-click opens inline TextEditor and exits cleanly without trapping focus");

    // 校验 VST3 参数抽屉：4 个文本项（无 Workshop ID / 无 Auto-Detect / 无 HardwareBadge 开关）、保留 showTransportBar 与 DAW 占位提示
    {
        std::vector<ParamDef> vstDefs;
        card.buildParamDefs (vstDefs);
        int textParamCount = 0;
        bool hasTransportParam = false;
        bool hasRemovedParam   = false;
        bool bpmPlaceholderMentionsDaw = false;
        for (const auto& d : vstDefs)
        {
            if (d.kind == ParamDef::Kind::text)
                ++textParamCount;
            if (d.id == "showTransportBar")
                hasTransportParam = true;
            if (d.id == "autoDetectBpmKey" || d.id == "showHardwareBadge"
                || d.id == "showWorkshopBadge" || d.id == "customWorkshopId")
                hasRemovedParam = true;
            if (d.id == "customBpm" && d.placeholder.containsIgnoreCase ("DAW"))
                bpmPlaceholderMentionsDaw = true;
        }
        card.setFullParamText ("trackTitle", "NEON DRIFT 2001");
        card.setFullParamText ("producerCredit", "PROD. BY @ISAAC");
        card.setFullParamText ("customBpm", "142.5");
        card.setFullParamText ("customKey", "C#m");
        check (textParamCount == 4 && hasTransportParam && ! hasRemovedParam && bpmPlaceholderMentionsDaw
               && card.getFullParamText ("trackTitle") == "NEON DRIFT 2001"
               && card.getFullParamText ("producerCredit") == "PROD. BY @ISAAC"
               && card.getFullParamText ("customBpm") == "142.5"
               && card.getFullParamText ("customKey") == "C#m",
               "T3.3a VST3 TrackCard drawer keeps BAR/Progress + DAW BPM placeholder and removes Workshop/AutoDetect/Hardware toggles");
    }

    // 校验 Standalone 参数抽屉 + 渲染隔离：零 BAR / 零进度条 / 零 DAW 提示 / 纯手动 BPM & Key
    {
        TrackCardModule sa (hub, /*isPluginHost=*/false);
        sa.setSize (440, 152);
        sa.setVisible (true);
        sa.setPeakDbOverrideForTest (true, -10.0f);

        std::vector<ParamDef> saDefs;
        sa.buildParamDefs (saDefs);
        int saTextCount = 0;
        bool saHasTransportParam = false;
        bool saHasRemovedParam   = false;
        bool saMentionsDaw       = false;
        for (const auto& d : saDefs)
        {
            if (d.kind == ParamDef::Kind::text)
                ++saTextCount;
            if (d.id == "showTransportBar")
                saHasTransportParam = true;
            if (d.id == "autoDetectBpmKey" || d.id == "showHardwareBadge"
                || d.id == "showWorkshopBadge" || d.id == "customWorkshopId")
                saHasRemovedParam = true;
            if (d.id == "customBpm" && (d.placeholder.containsIgnoreCase ("DAW") || d.tip.containsIgnoreCase ("DAW")))
                saMentionsDaw = true;
        }
        check (saTextCount == 4 && ! saHasTransportParam && ! saHasRemovedParam && ! saMentionsDaw,
               "T3.3b Standalone TrackCard drawer omits showTransportBar, Workshop/AutoDetect/Hardware toggles, and any DAW hint");

        // Standalone 下即便注入 playhead，也不显示 DAW BPM、不绘制 BAR 标签、不绘制进度条
        HostPlayheadSnapshot dawPh;
        dawPh.valid = true; dawPh.isPlaying = true; dawPh.bpm = 136.0;
        dawPh.timeSigNumerator = 4; dawPh.timeSigDenominator = 4; dawPh.ppqPosition = 65.25;
        sa.setPlayheadOverrideForTest (true, dawPh);
        {
            juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            sa.paintEntireComponent (g, true);
        }
        check (sa.resolveDisplayBpmTextForTest().isEmpty()
               && sa.resolveDisplayKeyTextForTest().isEmpty()
               && sa.getTransportTagBounds().isEmpty()
               && sa.getProgressBarBoundsForTest().isEmpty()
               && ! sa.getHardwareBadgeBounds().isEmpty(),
               "T3.4 Standalone TrackCard hides empty BPM/Key, removes BAR & progress bar completely, and forces Y2K METER // FREE");

        sa.setCustomBpm ("128");
        sa.setCustomKey ("Am");
        {
            juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            sa.paintEntireComponent (g, true);
        }
        const auto bpmRc = sa.getBpmHitBounds();
        const auto keyRc = sa.getKeyHitBounds();
        const auto bpmHelp = sa.getHoverHelp (bpmRc.getCentre()).text;
        check (sa.resolveDisplayBpmTextForTest() == "128 BPM"
               && sa.resolveDisplayKeyTextForTest() == "Am"
               && ! bpmHelp.containsIgnoreCase ("DAW"),
               "T3.5 Standalone manual BPM & Key render cleanly with zero DAW tooltip text");

        // 双击 BPM / Key 胶囊进入内联编辑
        bool bpmDblOk = false, keyDblOk = false;
        if (! bpmRc.isEmpty())
        {
            const juce::Point<float> bp ((float) bpmRc.getCentreX(), (float) bpmRc.getCentreY());
            juce::MouseEvent ev (ms, bp, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &sa, &sa, juce::Time::getCurrentTime(), bp, juce::Time::getCurrentTime(), 2, false);
            static_cast<juce::Component&> (sa).mouseDoubleClick (ev);
            bpmDblOk = sa.isInlineEditingActive();
            sa.setVisible (false);
            sa.setVisible (true);
        }
        if (! keyRc.isEmpty())
        {
            const juce::Point<float> kp ((float) keyRc.getCentreX(), (float) keyRc.getCentreY());
            juce::MouseEvent ev (ms, kp, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &sa, &sa, juce::Time::getCurrentTime(), kp, juce::Time::getCurrentTime(), 2, false);
            static_cast<juce::Component&> (sa).mouseDoubleClick (ev);
            keyDblOk = sa.isInlineEditingActive();
            sa.setVisible (false);
        }
        check (! bpmRc.isEmpty() && ! keyRc.isEmpty() && bpmDblOk && keyDblOk,
               "T3.6 Double-clicking BPM & Key pills enters inline TextEditor cleanly");
    }

    // 校验 VST3：空 BPM 时回退 DAW Host BPM + 显示 BAR 017.2 与小节进度条；手填 BPM 覆盖 DAW BPM
    {
        TrackCardModule vst (hub, /*isPluginHost=*/true);
        vst.setSize (440, 152);
        HostPlayheadSnapshot dawPh;
        dawPh.valid = true; dawPh.isPlaying = true; dawPh.bpm = 136.0;
        dawPh.timeSigNumerator = 4; dawPh.timeSigDenominator = 4; dawPh.ppqPosition = 65.25;
        vst.setPlayheadOverrideForTest (true, dawPh);
        {
            juce::Image img (juce::Image::ARGB, 440, 152, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            vst.paintEntireComponent (g, true);
        }
        check (vst.resolveDisplayBpmTextForTest() == "136 BPM"
               && ! vst.getTransportTagBounds().isEmpty()
               && ! vst.getProgressBarBoundsForTest().isEmpty(),
               "T3.7 VST3 TrackCard falls back to DAW Host BPM when blank and renders BAR + progress bar");

        vst.setCustomBpm ("142");
        vst.setCustomKey ("F#m");
        check (vst.resolveDisplayBpmTextForTest() == "142 BPM"
               && vst.resolveDisplayKeyTextForTest() == "F#m",
               "T3.8 VST3 manual customBpm overrides DAW Host BPM");
    }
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
    card.setCustomBpm ("142");
    card.setCustomKey ("F#m");
    card.setPixelCoverFilterEnabled (true);
    card.setCustomCoverImage (makeProducerCoverArt());

    const auto saved = card.saveModuleSpecificState();
    check (saved.getProperty ("coverArtPngB64").toString().isNotEmpty(),
           "T4.1 Local VST3/Standalone state encodes compact base64 cover art");

    TrackCardModule restored (hub, /*isPluginHost=*/false);
    restored.restoreModuleSpecificState (saved);
    check (restored.getTrackTitle() == "MIDNIGHT BREAKBEAT"
           && restored.getProducerCredit() == "PROD. BY @Y2K"
           && restored.getCustomBpm() == "142"
           && restored.getCustomKey() == "F#m"
           && restored.isPixelCoverFilterEnabled()
           && restored.hasCustomCoverImage(),
           "T4.2 TrackCard local state restores title, producer, customBpm, customKey, pixelCoverFilter & cover art cleanly");

    // Standalone Follow System Playing 订阅 refcount 精准增减
    auto& svc = y2k::media::SystemMediaService::getInstance();
    y2k::media::SystemMediaSnapshot mockSnap;
    mockSnap.active = true; mockSnap.playing = true;
    mockSnap.title  = "PRIVATE SONG TITLE"; mockSnap.artist = "PRIVATE ARTIST";
    mockSnap.sourceAppName = "Spotify";
    svc.setMockSnapshotOverride (true, mockSnap);
    card.setFollowSystemEnabled (true);
    check (card.isFollowSystemEnabled(), "T4.3 Standalone TrackCard enables Follow System Playing");

    // Y2KPresetPackage 分享脱敏：必须剔除 coverArtPngB64、路径键、已退役键，且 followSystem=true 时绝不泄露歌名
    juce::ValueTree dirty = card.saveModuleSpecificState();
    dirty.setProperty ("coverPath",        "C:\\Users\\secret\\studio\\cover.png", nullptr);
    dirty.setProperty ("liveTitle",        "SECRET SMTC TRACK", nullptr);
    dirty.setProperty ("sourceAppId",      "Spotify.exe", nullptr);
    dirty.setProperty ("customWorkshopId", "3852817930", nullptr);
    dirty.setProperty ("autoDetectBpmKey", true, nullptr);

    const auto cleanFollowOn = y2k::preset::sanitizeModuleStateForShare ("track_card", dirty);
    check (! cleanFollowOn.hasProperty ("coverArtPngB64")
           && ! cleanFollowOn.hasProperty ("coverPath")
           && ! cleanFollowOn.hasProperty ("liveTitle")
           && ! cleanFollowOn.hasProperty ("sourceAppId")
           && ! cleanFollowOn.hasProperty ("customWorkshopId")
           && ! cleanFollowOn.hasProperty ("autoDetectBpmKey")
           && ! cleanFollowOn.hasProperty ("trackTitle")
           && ! cleanFollowOn.hasProperty ("producerCredit"),
           "T5.1 Y2KPresetPackage strips paths, cover blobs, retired keys, and SMTC-linked titles");

    dirty.setProperty ("followSystem", false, nullptr);
    const auto cleanManual = y2k::preset::sanitizeModuleStateForShare ("track_card", dirty);
    check (cleanManual.getProperty ("trackTitle").toString() == "MIDNIGHT BREAKBEAT"
           && cleanManual.getProperty ("customBpm").toString() == "142"
           && cleanManual.getProperty ("customKey").toString() == "F#m"
           && ! cleanManual.hasProperty ("customWorkshopId")
           && ! cleanManual.hasProperty ("coverArtPngB64"),
           "T5.2 Manual TrackCard share keeps bounded title/BPM/Key while stripping cover blob, paths & retired Workshop ID");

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
        "Poster Hero",
        "CD Jewel",
        "Cassette Tape",
        "Editorial Minimal",
        "Font size",
        "Choose between 6 visual card layouts: Studio Plate, Compact Bar, Poster Hero, CD Jewel, Cassette Tape, or Editorial Minimal.",
        "Scale the track title, producer credit, and metadata text size (70% - 180%).",
        "Card",
        "Track / Project",
        "Producer Credit",
        "DROP LOGO",
        "e.g. 128",
        "e.g. Am",
        "e.g. 142 (empty = DAW)",
        "Show BPM / Key / Peak",
        "Show BAR / Progress",
        "Show cover / logo",
        "Reset Cover Art",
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
// T8: Round 2 Challenge 1 —— 持久化 activeWorkshopItemId + Clear Cover + 720p 丝印字号
// ==========================================================
void testRound2ViralPersistenceClearCoverAndStamps()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    ScopedStandaloneWrapper wt;

    // 1) activeWorkshopItemId 随 Processor state 跨重启完整持久化 + 清空往返
    juce::MemoryBlock savedState;
    {
        Y2KmeterAudioProcessor proc1;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc1.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setActiveWorkshopItemId ("WS #3852817930");
        check (ed->getActiveWorkshopItemId() == "3852817930"
               && proc1.getActiveWorkshopItemId() == "3852817930",
               "T8.1 Editor::setActiveWorkshopItemId sanitizes and syncs to Processor");
        proc1.getStateInformation (savedState);
    }
    {
        Y2KmeterAudioProcessor proc2;
        proc2.setStateInformation (savedState.getData(), (int) savedState.getSize());
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc2.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        check (proc2.getActiveWorkshopItemId() == "3852817930"
               && ed->getActiveWorkshopItemId() == "3852817930",
               "T8.2 activeWorkshopItemId survives restart on Processor & Editor cleanly");

        // 清空 ID（如 Workshop Revert 回未套用状态）也能完整持久化
        ed->setActiveWorkshopItemId ({});
        juce::MemoryBlock clearedState;
        proc2.getStateInformation (clearedState);
        Y2KmeterAudioProcessor proc3;
        proc3.setActiveWorkshopItemId ("9999999");
        proc3.setStateInformation (clearedState.getData(), (int) clearedState.getSize());
        check (proc3.getActiveWorkshopItemId().isEmpty(),
               "T8.3 Cleared activeWorkshopItemId persists cleanly across state reload");
    }

    // 2) Clear Cover UI 条件显示与一键清除 + 720p 丝印高度验证
    AnalyserHub hub;
    TrackCardModule card (hub, /*isPluginHost=*/true);
    card.setSize (440, 158);
    auto hasVisibleClearCover = [&]() -> bool
    {
        std::vector<ParamDef> defs;
        card.buildParamDefs (defs);
        for (const auto& d : defs)
            if (d.id == "clearCover")
                return ! d.visibleIf || d.visibleIf();
        return false;
    };
    check (! hasVisibleClearCover(), "T8.4 clearCover hidden when no custom cover is loaded");
    card.setCustomCoverImage (makeProducerCoverArt());
    check (hasVisibleClearCover(), "T8.5 clearCover visible in Display drawer when custom cover is present");
    card.setParamValue ("clearCover", 0.0);
    check (! card.hasCustomCoverImage() && ! hasVisibleClearCover(),
           "T8.6 Invoking clearCover resets custom cover and hides clearCover cleanly");

    {
        juce::Image img (juce::Image::ARGB, 440, 158, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        card.paintEntireComponent (g, true);
    }
    const int studioBadgeH = card.getHardwareBadgeBounds().getHeight();
    card.setStyle (TrackCardModule::Style::compactBar);
    card.setSize (440, 76);
    {
        juce::Image img (juce::Image::ARGB, 440, 76, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        card.paintEntireComponent (g, true);
    }
    const int compactBadgeH = card.getHardwareBadgeBounds().getHeight();
    check (studioBadgeH >= 18 && compactBadgeH >= 16,
           "T8.7 Viral stamps upgraded for 720p mobile compression legibility",
           "studioH=" + juce::String (studioBadgeH) + " compactH=" + juce::String (compactBadgeH));
}

// ==========================================================
// T9: Round 2 Challenge 2 —— Seqlock 并发无撕裂 + 停止态回拖/BPM + Drawer Text 提交 + followSystem 双击
// ==========================================================
void testRound2SeqlockStoppedScrubDrawerAndFollowDoubleClick()
{
    // 1) 200,000 次多线程并发 Seqlock 压测：交替发布两种完整不同的小节/拍号/BPM 状态，断言 0 次撕裂读
    {
        Y2KmeterAudioProcessor proc;
        HostPlayheadSnapshot stateA;
        stateA.valid = true; stateA.isPlaying = true; stateA.bpm = 140.0;
        stateA.timeSigNumerator = 4; stateA.timeSigDenominator = 4;
        stateA.barCount = 16; stateA.ppqPositionOfLastBarStart = 64.0; stateA.ppqPosition = 65.25;

        HostPlayheadSnapshot stateB;
        stateB.valid = true; stateB.isPlaying = false; stateB.bpm = 128.0;
        stateB.timeSigNumerator = 3; stateB.timeSigDenominator = 4;
        stateB.barCount = 32; stateB.ppqPositionOfLastBarStart = 96.0; stateB.ppqPosition = 97.5;

        proc.updateHostPlayheadSnapshotForTest (stateA);
        std::atomic<bool> stopWriter { false };
        std::thread writer ([&]()
        {
            for (int iter = 0; ! stopWriter.load (std::memory_order_relaxed); ++iter)
                proc.updateHostPlayheadSnapshotForTest ((iter & 1) == 0 ? stateA : stateB);
        });

        int tornCount = 0;
        constexpr int kReads = 200000;
        for (int i = 0; i < kReads; ++i)
        {
            const auto s = proc.getHostPlayheadSnapshot();
            const bool isA = s.valid && s.isPlaying && s.bpm == 140.0
                          && s.timeSigNumerator == 4 && s.timeSigDenominator == 4
                          && s.barCount == 16 && s.ppqPositionOfLastBarStart == 64.0 && s.ppqPosition == 65.25;
            const bool isB = s.valid && ! s.isPlaying && s.bpm == 128.0
                          && s.timeSigNumerator == 3 && s.timeSigDenominator == 4
                          && s.barCount == 32 && s.ppqPositionOfLastBarStart == 96.0 && s.ppqPosition == 97.5;
            if (! isA && ! isB)
                ++tornCount;
        }
        stopWriter.store (true, std::memory_order_relaxed);
        writer.join();
        check (tornCount == 0, "T9.1 Seqlock playhead 200k concurrent read/write stress test: 0 torn reads",
               "tornCount=" + juce::String (tornCount));
    }

    // 2) 停止态回拖时间线（BAR 017.2 -> BAR 033.1）与停止态修改 BPM（128 -> 140）实时触发脏标记刷新
    {
        AnalyserHub hub;
        TrackCardModule card (hub, /*isPluginHost=*/true);
        HostPlayheadSnapshot ph;
        ph.valid = true; ph.isPlaying = false; ph.bpm = 128.0;
        ph.timeSigNumerator = 4; ph.timeSigDenominator = 4; ph.ppqPosition = 65.25;
        card.setPlayheadOverrideForTest (true, ph);
        card.pollPlayheadChangeForTest(); // prime baseline
        const bool steady1 = card.pollPlayheadChangeForTest();

        ph.ppqPosition = 128.0; // BAR 033.1 while still stopped!
        card.setPlayheadOverrideForTest (true, ph);
        const bool scrubDirty = card.pollPlayheadChangeForTest();
        const bool steady2    = card.pollPlayheadChangeForTest();

        ph.bpm = 140.0; // BPM edit while still stopped!
        card.setPlayheadOverrideForTest (true, ph);
        const bool bpmDirty = card.pollPlayheadChangeForTest();
        const bool steady3  = card.pollPlayheadChangeForTest();

        check (! steady1 && scrubDirty && ! steady2 && bpmDirty && ! steady3,
               "T9.2 Stopped DAW timeline scrub & BPM edit repaint immediately while steady frames skip");
    }

    // 3) ModuleControlDrawer ParamDef::Kind::text 逐字预览不刷撤销栈，Enter 单次提交，Esc 干净回退
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        AnalyserHub hub;
        TrackCardModule card (hub, /*isPluginHost=*/true);
        int userCommits = 0;
        card.onParamChangedByUser = [&] (ModulePanel&) { ++userCommits; };

        ModuleControlDrawer drawer (card);
        drawer.setBounds (0, 0, drawer.getPreferredOuterWidth(), drawer.getPreferredTotalHeight (drawer.getPreferredOuterWidth()));
        auto* te = drawer.getTextEditorForParamForTest ("trackTitle");
        check (te != nullptr, "T9.3a Drawer exposes TextEditor for trackTitle");
        if (te != nullptr)
        {
            auto typeLive = [&] (const juce::String& s)
            {
                te->setText (s, false);
                if (te->onTextChange)
                    te->onTextChange();
            };

            typeLive ("N");
            typeLive ("NE");
            typeLive ("NEON VIP");
            const bool previewOnly = (card.getTrackTitle() == "NEON VIP" && userCommits == 0);
            if (te->onReturnKey) te->onReturnKey();
            const bool committedOnce = (card.getTrackTitle() == "NEON VIP" && userCommits == 1);
            if (te->onFocusLost) te->onFocusLost();
            const bool noDupCommit = (userCommits == 1);

            typeLive ("IME_TYPO");
            const bool typoPreviewed = (card.getTrackTitle() == "IME_TYPO" && userCommits == 1);
            if (te->onEscapeKey) te->onEscapeKey();
            const bool escapedClean = (card.getTrackTitle() == "NEON VIP" && te->getText() == "NEON VIP" && userCommits == 1);

            drawer.setVisible (true);
            typeLive ("SAVED_ON_HIDE");
            drawer.setVisible (false);
            const bool committedOnHide = (card.getTrackTitle() == "SAVED_ON_HIDE" && userCommits == 2
                                          && ! te->hasKeyboardFocus (true));

            check (previewOnly && committedOnce && noDupCommit && typoPreviewed && escapedClean && committedOnHide,
                   "T9.3b Drawer Kind::text previews live with 0 undo flood, commits once on Enter/hide, reverts on Esc");
        }
    }

    // 4) Standalone followSystem=true 时双击标题自动预填实时曲目并切回手动模式
    {
        AnalyserHub hub;
        TrackCardModule card (hub, /*isPluginHost=*/false);
        card.setSize (440, 158);
        card.setVisible (true);
        auto& svc = y2k::media::SystemMediaService::getInstance();
        y2k::media::SystemMediaSnapshot mock;
        mock.active = true; mock.playing = true;
        mock.title = "NIGHTCALL 1984"; mock.artist = "KAVINSKY";
        svc.setMockSnapshotOverride (true, mock);
        card.setFollowSystemEnabled (true);
        {
            juce::Image img (juce::Image::ARGB, 440, 158, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            card.paintEntireComponent (g, true);
        }
        const auto titlePt = card.getTitleHitBounds().getCentre();
        auto ms = juce::Desktop::getInstance().getMainMouseSource();
        const juce::Point<float> fp ((float) titlePt.x, (float) titlePt.y);
        juce::MouseEvent dbl (ms, fp, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                              0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                              &card, &card, juce::Time::getCurrentTime(), fp, juce::Time::getCurrentTime(), 2, false);
        static_cast<juce::Component&> (card).mouseDoubleClick (dbl);
        const bool ok = ! card.isFollowSystemEnabled()
                     && card.getTrackTitle() == "NIGHTCALL 1984"
                     && card.getProducerCredit() == "KAVINSKY"
                     && card.isInlineEditingActive();
        card.setVisible (false);
        svc.setMockSnapshotOverride (false);
        check (ok, "T9.4 Double-clicking TrackCard while followSystem=true prefills live song & switches to manual edit");
    }

    // A peak-LED repaint can arrive before the next media or transport timer tick.
    {
        struct CardProbe final : TrackCardModule
        {
            using TrackCardModule::TrackCardModule;
            using TrackCardModule::paintContent;
        };
        auto paintPartial = [] (CardProbe& card)
        {
            card.setSize (440, 158);
            juce::Image img (juce::Image::ARGB, 440, 158, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            g.reduceClipRegion (380, 12, 45, 14);
            card.paintContent (g, card.getLocalBounds());
        };

        y2k::ui::ModuleStickyBackup::ScopedSuppress guard;
        AnalyserHub hub;
        CardProbe standalone (hub, false);
        auto& svc = y2k::media::SystemMediaService::getInstance();
        y2k::media::SystemMediaSnapshot mock;
        mock.active = true;
        mock.title = "First track";
        svc.setMockSnapshotOverride (true, mock);
        standalone.setFollowSystemEnabled (true);
        standalone.pollMediaChangeForTest();
        mock.title = "Second track";
        svc.setMockSnapshotOverride (true, mock);
        paintPartial (standalone);
        const bool mediaDirty = standalone.pollMediaChangeForTest();
        const bool mediaSteady = ! standalone.pollMediaChangeForTest();
        svc.setMockSnapshotOverride (false);
        check (mediaDirty && mediaSteady, "T9.5a Partial paint leaves one full refresh pending after a track change");

        CardProbe plugin (hub, true);
        HostPlayheadSnapshot ph;
        ph.valid = true;
        ph.bpm = 128.0;
        plugin.setPlayheadOverrideForTest (true, ph);
        plugin.pollPlayheadChangeForTest();
        ph.bpm = 140.0;
        plugin.setPlayheadOverrideForTest (true, ph);
        paintPartial (plugin);
        check (plugin.pollPlayheadChangeForTest() && ! plugin.pollPlayheadChangeForTest(),
               "T9.5b Partial paint leaves one full refresh pending after a stopped DAW tempo change");
    }
}

// ==========================================================
// T10: Round 2 Challenge 3 —— 窄卡保留 WS #ID/BAR + O(1) 图像炸弹拦截 + 5 场景双语/150%DPI 标签与对称导航
// ==========================================================
void testRound2NarrowCardImageBombAndOnboardingPolish()
{
    loadFreshLanguageAndTypeface ("en");
    AnalyserHub hub;
    TrackCardModule card (hub, /*isPluginHost=*/true);
    card.setTrackTitle ("VERTICAL REELS BEAT");
    card.setProducerCredit ("PROD. BY @Y2K");
    HostPlayheadSnapshot ph;
    ph.valid = true; ph.isPlaying = true; ph.bpm = 140.0;
    ph.timeSigNumerator = 4; ph.timeSigDenominator = 4; ph.ppqPosition = 65.25;
    card.setPlayheadOverrideForTest (true, ph);
    card.setPeakDbOverrideForTest (true, -9.0f);

    // 1) 280px 窄卡（<320px / 9:16 竖屏 / DAW 侧边栏）：Studio Plate 与 Compact Bar 均自动精简为 Y2K // FREE 且保留 BAR 017.2
    card.setStyle (TrackCardModule::Style::studioPlate);
    card.setSize (280, 158);
    {
        juce::Image img (juce::Image::ARGB, 280, 158, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        card.paintEntireComponent (g, true);
    }
    const bool narrowStudioOk = ! card.getHardwareBadgeBounds().isEmpty()
                             && ! card.getTransportTagBounds().isEmpty()
                             && card.getLastHardwareBadgeTextForTest() == "Y2K // FREE";

    card.setStyle (TrackCardModule::Style::compactBar);
    card.setSize (280, 76);
    {
        juce::Image img (juce::Image::ARGB, 280, 76, true, juce::SoftwareImageType {});
        juce::Graphics g (img);
        card.paintEntireComponent (g, true);
    }
    const bool narrowCompactOk = ! card.getHardwareBadgeBounds().isEmpty()
                              && ! card.getTransportTagBounds().isEmpty()
                              && card.getLastHardwareBadgeTextForTest() == "Y2K // FREE";
    check (narrowStudioOk && narrowCompactOk,
           "T10.1 Narrow 280px (<320px) TrackCard compacts forced stamp to Y2K // FREE & preserves BAR 017.2 in VST3");

    // 2) 跨平台 O(1) 图像炸弹头拦截（16384x16384 PNG / 8192x8192 JPEG / 正常 PNG / 垃圾字节）
    {
        // 合法 64x64 PNG 字节
        juce::MemoryOutputStream validPng;
        juce::PNGImageFormat pngFmt;
        pngFmt.writeImageToStream (makeProducerCoverArt(), validPng);
        const bool okValid = TrackCardModule::validateCoverImageHeaderBytes (validPng.getData(), validPng.getDataSize());

        // 伪造 16384x16384 PNG IHDR 图像炸弹（仅 32 字节即可 O(1) 拒收，零内存解码分配）
        const uint8_t pngBomb[32] = {
            0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
            0x00, 0x00, 0x00, 0x0D, 'I', 'H', 'D', 'R',
            0x00, 0x00, 0x40, 0x00, // width  = 16384
            0x00, 0x00, 0x40, 0x00, // height = 16384
            8, 6, 0, 0, 0, 0, 0, 0
        };
        const bool rejectPngBomb = ! TrackCardModule::validateCoverImageHeaderBytes (pngBomb, sizeof (pngBomb));

        // 伪造 8192x8192 JPEG SOF0 图像炸弹
        const uint8_t jpegBomb[19] = {
            0xFF, 0xD8,
            0xFF, 0xC0, 0x00, 0x11, 0x08,
            0x20, 0x00, // height = 8192
            0x20, 0x00, // width  = 8192
            0x03, 0x01, 0x11, 0x00, 0x02, 0x11, 0x01, 0x03
        };
        const bool rejectJpegBomb = ! TrackCardModule::validateCoverImageHeaderBytes (jpegBomb, sizeof (jpegBomb));

        const uint8_t garbage[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
        const bool rejectGarbage = ! TrackCardModule::validateCoverImageHeaderBytes (garbage, sizeof (garbage));

        check (okValid && rejectPngBomb && rejectJpegBomb && rejectGarbage,
               "T10.2 O(1) cover image header guard accepts valid PNG and rejects 16384x16384 PNG/JPEG bombs");
    }

    // 3) 5 场景首启向导在中/英 × 100%/150% DPI 下全部 5 卡均完整展示 3/3 特性标签，且 100% DPI 宽 <= 960
    {
        bool allTagsOk = true;
        juce::String failDetail;
        const float scales[2] = { 1.0f, 1.5f };
        for (float sc : scales)
        {
            PinkXP::setUiScale (sc);
            for (const char* lang : { "zh-CN", "en" })
            {
                loadFreshLanguageAndTypeface (lang);
                y2k::onboarding::OnboardingChooserContent chooser (true, true);
                const auto req = chooser.computeRequiredSize();
                if (sc < 1.05f && req.x > 960)
                {
                    allTagsOk = false;
                    failDetail = juce::String (lang) + " 100% req.x=" + juce::String (req.x) + " > 960";
                }
                const int w = (sc > 1.2f) ? juce::jmin (req.x, 1280 - 32) : req.x;
                const int h = (sc > 1.2f) ? juce::jmin (req.y, 720 - 32)  : req.y;
                chooser.setBounds (0, 0, w, h);
                for (int i = 0; i < 5; ++i)
                {
                    const int cnt = chooser.countVisibleTagsOnCardForTest (i);
                    if (cnt != 3)
                    {
                        allTagsOk = false;
                        failDetail = juce::String (lang) + " scale=" + juce::String (sc, 1)
                                   + " card=" + juce::String (i) + " visibleTags=" + juce::String (cnt);
                    }
                }
            }
        }
        PinkXP::setUiScale (1.0f);
        loadFreshLanguageAndTypeface ("zh-CN");
        check (allTagsOk, "T10.3 5-scene Onboarding renders 3/3 tags cleanly on all 5 cards in ZH & EN at 100% & 150% DPI",
               failDetail);
    }

    // 4) 上 3 下 2 卡片对称方向键导航（1 -> Down -> 3 -> Up -> 1; 0 -> Down -> 3 -> Up -> 0; 2 -> Down -> 4 -> Up -> 2）
    {
        y2k::onboarding::OnboardingChooserContent chooser (true, true);
        const auto req = chooser.computeRequiredSize();
        chooser.setBounds (0, 0, req.x, req.y);

        chooser.keyPressed (juce::KeyPress (juce::KeyPress::downKey)); // 0 -> 3
        const int a1 = chooser.getFocusedCardIndexForTest();
        chooser.keyPressed (juce::KeyPress (juce::KeyPress::upKey));   // 3 -> 0
        const int a2 = chooser.getFocusedCardIndexForTest();

        chooser.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)); // 0 -> 1
        chooser.keyPressed (juce::KeyPress (juce::KeyPress::downKey));  // 1 -> 3
        const int b1 = chooser.getFocusedCardIndexForTest();
        chooser.keyPressed (juce::KeyPress (juce::KeyPress::upKey));    // 3 -> 1
        const int b2 = chooser.getFocusedCardIndexForTest();

        chooser.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)); // 1 -> 2
        chooser.keyPressed (juce::KeyPress (juce::KeyPress::downKey));  // 2 -> 4
        const int c1 = chooser.getFocusedCardIndexForTest();
        chooser.keyPressed (juce::KeyPress (juce::KeyPress::upKey));    // 4 -> 2
        const int c2 = chooser.getFocusedCardIndexForTest();

        check (a1 == 3 && a2 == 0 && b1 == 3 && b2 == 1 && c1 == 4 && c2 == 2,
               "T10.4 5-scene Onboarding Up/Down keyboard navigation is symmetric across all columns");
    }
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
        tc->setCustomBpm ("140");
        tc->setCustomKey ("F#m");
        tc->setCustomCoverImage (coverArt);
        tc->setPlayheadOverrideForTest (true, dawPh);
        tc->setPeakDbOverrideForTest (true, -8.2f);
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
    // 05: 升级版 5 场景首启向导（整洁无重叠 4 仪表活体背景 + 突出新增 [5] 制作工程录屏，中文）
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

        // 排布规整无重叠的 2x2 默认工作区背景（频谱 + 示波器 / 波形 + 响度），杜绝弹窗背后模块互压
        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);
        const int bgW = ws->getWidth();
        const int bgH = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;
        const int halfW = (bgW - pad * 2 - gap) / 2;
        const int halfH = (bgH - pad * 2 - gap) / 2;
        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        auto* osc  = ws->addModuleByType (ModuleType::oscilloscope);
        auto* wave = ws->addModuleByType (ModuleType::waveform);
        auto* loud = ws->addModuleByType (ModuleType::loudness);
        spec->setBounds (pad, pad, halfW, halfH);
        osc->setBounds  (pad + halfW + gap, pad, bgW - pad * 2 - halfW - gap, halfH);
        wave->setBounds (pad, pad + halfH + gap, halfW, bgH - pad * 2 - halfH - gap);
        loud->setBounds (pad + halfW + gap, pad + halfH + gap, bgW - pad * 2 - halfW - gap, bgH - pad * 2 - halfH - gap);

        juce::Image frame = captureEditorLive (proc, *ed, kW, kH);

        y2k::onboarding::OnboardingChooserContent chooser (true, true);
        const auto req = chooser.computeRequiredSize();
        const int cw = juce::jmin (req.x, kW - 36);
        const int ch = juce::jmin (req.y, kH - 36);
        chooser.setBounds (0, 0, cw, ch);
        chooser.resized();

        // 悬停高亮第 5 张卡「制作工程录屏」，让视觉焦点直击新场景
        const auto card5Center = chooser.getCardBounds (4).getCentre();
        auto ms = juce::Desktop::getInstance().getMainMouseSource();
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

void testDirective3StickyBackupForTrackCardAndNotes()
{
    using y2k::ui::ModuleStickyBackup;
    std::cout << "\n=== T9: Directive 3 Sticky Content Protection (TrackCard & Notes) ===\n";

    // 1) Verify test-mode / no-override protection never touches real %APPDATA%
    ModuleStickyBackup::setFileOverride ({});
    ModuleStickyBackup::setEnabled (true);
    check (! ModuleStickyBackup::isEffectiveDiskIoAllowed(),
           "Default %APPDATA% sticky disk I/O is auto-disabled in *_test executables without override");

    const auto tempFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("y2k_p05_sticky_test_" + juce::String (juce::Time::getHighResolutionTicks()) + ".settings");
    tempFile.deleteFile();
    ModuleStickyBackup::setFileOverride (tempFile);
    check (ModuleStickyBackup::isEffectiveDiskIoAllowed(),
           "Explicit temp file override enables hermetic sticky backup I/O");

    AnalyserHub hub;
    hub.prepare (48000.0, 512);

    // Helper: create deterministic test cover image (SoftwareImageType)
    juce::Image coverImg (juce::Image::ARGB, 64, 64, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (coverImg);
        g.fillAll (juce::Colour (0xff180820));
        g.setColour (juce::Colour (0xffff4fb5));
        g.fillRect (12, 12, 40, 40);
    }

    // 2) TrackCard Primary save -> Delete -> Re-Add auto-restore (including cover art)
    {
        TrackCardModule tc1 (hub, false);
        tc1.setTrackTitle ("MIDNIGHT ACID");
        tc1.setProducerCredit ("PROD. BY @ISAAC");
        tc1.setCustomBpm ("138");
        tc1.setCustomKey ("F#m");
        tc1.setStyle (TrackCardModule::Style::compactBar);
        tc1.setPixelCoverFilterEnabled (true);
        tc1.setCustomCoverImage (coverImg);
        check (tempFile.existsAsFile() && tempFile.getSize() > 32,
               "Primary TrackCard edits save atomically to sticky backup file");
    } // tc1 deleted -> backup MUST survive!

    check (ModuleStickyBackup::getLiveTrackCardCountForTest() == 0,
           "TrackCard registry returns to 0 after deletion");
    {
        ModuleStickyBackup::TrackCardData probe;
        check (ModuleStickyBackup::loadTrackCard (probe) && probe.valid
               && probe.trackTitle == "MIDNIGHT ACID" && probe.coverArtPngB64.isNotEmpty(),
               "Deleting TrackCard #1 preserves sticky backup intact");
    }

    // 3) Re-add #1b (auto-restores) + Concurrent #2 (Secondary: starts fresh & NEVER overwrites!)
    {
        auto tc1b = std::make_unique<TrackCardModule> (hub, false);
        check (tc1b->getTrackTitle() == "MIDNIGHT ACID"
               && tc1b->getProducerCredit() == "PROD. BY @ISAAC"
               && tc1b->getCustomBpm() == "138"
               && tc1b->getCustomKey() == "F#m"
               && tc1b->getStyle() == TrackCardModule::Style::compactBar
               && tc1b->isPixelCoverFilterEnabled()
               && tc1b->hasCustomCoverImage(),
               "Freshly re-added TrackCard #1b auto-restores all fields + cover art from sticky backup");

        auto tc2 = std::make_unique<TrackCardModule> (hub, false);
        check (tc2->getTrackTitle() == "UNTITLED PROJECT" && ! tc2->hasCustomCoverImage(),
               "Concurrent 2nd TrackCard #2 starts fresh (does NOT inherit Primary backup)");

        tc2->setTrackTitle ("SECONDARY SCRATCH");
        tc2->setProducerCredit ("PROD. BY @NOBODY");
        {
            ModuleStickyBackup::TrackCardData probe;
            check (ModuleStickyBackup::loadTrackCard (probe) && probe.trackTitle == "MIDNIGHT ACID",
                   "Editing Secondary TrackCard #2 NEVER overwrites Primary sticky backup");
        }

        // Delete #1b while #2 stays alive -> #1b's backup stays intact; #2 passively becomes Primary without saving!
        tc1b.reset();
        {
            ModuleStickyBackup::TrackCardData probe;
            check (ModuleStickyBackup::loadTrackCard (probe) && probe.trackTitle == "MIDNIGHT ACID",
                   "Deleting Primary #1b while #2 exists preserves #1b backup without overwriting from #2");
        }

        // Now user actively edits promoted Primary #2 -> updates sticky backup!
        tc2->setTrackTitle ("PROMOTED PRIMARY");
        {
            ModuleStickyBackup::TrackCardData probe;
            check (ModuleStickyBackup::loadTrackCard (probe) && probe.trackTitle == "PROMOTED PRIMARY",
                   "Active edit on promoted Primary #2 updates sticky backup");
        }
    }

    // 4) Notes (UtilityModule ToolKind::notes) Primary save + TrackCard sibling preservation + Multi-Instance
    {
        UtilityModule ut1;
        ut1.selectTool (y2k::util::ToolKind::notes);
        ut1.setParamValue ("noteSize", 19.0);
        ut1.setNotesTextByUserForTest ("Kick -3dB\nSnare +1dB");
        // Switch away to calculator -> MUST NOT erase backup
        ut1.selectTool (y2k::util::ToolKind::calculator);
    }
    check (ModuleStickyBackup::getLiveNotesCountForTest() == 0,
           "Notes registry returns to 0 after switch/destruction");
    {
        ModuleStickyBackup::TrackCardData tcProbe;
        ModuleStickyBackup::NotesData ntProbe;
        check (ModuleStickyBackup::loadTrackCard (tcProbe) && tcProbe.trackTitle == "PROMOTED PRIMARY"
               && ModuleStickyBackup::loadNotes (ntProbe) && ntProbe.valid
               && ntProbe.text == "Kick -3dB\nSnare +1dB" && std::abs (ntProbe.noteSize - 19.0f) < 0.01f,
               "Notes save preserves TrackCard sibling section & survives tool switch + delete");
    }

    {
        auto ut1b = std::make_unique<UtilityModule>();
        ut1b->selectTool (y2k::util::ToolKind::notes);
        check (ut1b->getNotesTextForTest() == "Kick -3dB\nSnare +1dB"
               && std::abs (ut1b->getNotesFontSizeForTest() - 19.0f) < 0.01f,
               "Re-added Notes #1b auto-restores text + font size from sticky backup");

        auto ut2 = std::make_unique<UtilityModule>();
        ut2->selectTool (y2k::util::ToolKind::notes);
        check (ut2->getNotesTextForTest().isEmpty() && std::abs (ut2->getNotesFontSizeForTest() - 15.0f) < 0.01f,
               "Concurrent 2nd Notes #2 starts empty (First Instance Only rule)");

        ut2->setNotesTextByUserForTest ("TEMP SECONDARY NOTE");
        {
            ModuleStickyBackup::NotesData ntProbe;
            check (ModuleStickyBackup::loadNotes (ntProbe) && ntProbe.text == "Kick -3dB\nSnare +1dB",
                   "Editing Secondary Notes #2 NEVER overwrites Primary Notes sticky backup");
        }

        // Delete #1b -> #1b's backup untouched
        ut1b.reset();
        {
            ModuleStickyBackup::NotesData ntProbe;
            check (ModuleStickyBackup::loadNotes (ntProbe) && ntProbe.text == "Kick -3dB\nSnare +1dB",
                   "Deleting Primary Notes #1b while #2 exists preserves Primary backup");
        }
    }

    // 5) Steam Workshop Preset Direct-Apply Rule:
    //    - Applies Workshop TrackCard & Notes verbatim (ZERO local bleed!)
    //    - NEVER overwrites user's personal sticky backup!
    {
        // Author a Workshop TrackCard & Notes state and pass through real sanitizeModuleStateForShare
        juce::ValueTree wsTcRaw ("state");
        wsTcRaw.setProperty ("trackTitle", "WORKSHOP DEMO TRACK", nullptr);
        wsTcRaw.setProperty ("producerCredit", "BY @WS_AUTHOR", nullptr);
        wsTcRaw.setProperty ("customBpm", "124", nullptr);
        wsTcRaw.setProperty ("customKey", "Cm", nullptr);
        wsTcRaw.setProperty ("style", 0, nullptr);
        const auto wsTcClean = y2k::preset::sanitizeModuleStateForShare ("track_card", wsTcRaw);

        juce::ValueTree wsUtRaw ("state");
        wsUtRaw.setProperty ("tool", (int) y2k::util::ToolKind::notes, nullptr);
        juce::ValueTree wsTools ("tools");
        juce::ValueTree wsNotes ("notes");
        wsNotes.setProperty ("text", "Workshop author checklist", nullptr);
        wsNotes.setProperty ("noteSize", 14.0, nullptr);
        wsTools.appendChild (wsNotes, nullptr);
        wsUtRaw.appendChild (wsTools, nullptr);
        const auto wsUtClean = y2k::preset::sanitizeModuleStateForShare ("utility", wsUtRaw);

        {
            ModuleStickyBackup::ScopedWorkshopApply wsGuard;
            TrackCardModule wsTc (hub, false);
            wsTc.restoreModuleSpecificState (wsTcClean);
            UtilityModule wsUt;
            wsUt.restoreModuleSpecificState (wsUtClean);

            check (wsTc.getTrackTitle() == "WORKSHOP DEMO TRACK"
                   && ! wsTc.hasCustomCoverImage()
                   && wsUt.getCurrentTool() == y2k::util::ToolKind::notes
                   && wsUt.getNotesTextForTest() == "Workshop author checklist"
                   && std::abs (wsUt.getNotesFontSizeForTest() - 14.0f) < 0.01f,
                   "Workshop direct-apply loads Workshop TrackCard & Notes verbatim with zero stale local cover/text bleed");
        }

        // Personal sticky backup MUST remain 100% untouched after Workshop apply!
        TrackCardModule afterTc (hub, false);
        UtilityModule afterUt;
        afterUt.selectTool (y2k::util::ToolKind::notes);
        check (afterTc.getTrackTitle() == "PROMOTED PRIMARY"
               && afterUt.getNotesTextForTest() == "Kick -3dB\nSnare +1dB"
               && std::abs (afterUt.getNotesFontSizeForTest() - 19.0f) < 0.01f,
               "User personal sticky backup survives Steam Workshop preset apply completely untouched");
    }

    // 6) OfflineVideoExporter ScopedSuppress isolation
    {
        ModuleStickyBackup::ScopedSuppress sup;
        TrackCardModule offTc (hub, false);
        offTc.setTrackTitle ("OFFLINE EXPORT TEMP");
        UtilityModule offUt;
        offUt.selectTool (y2k::util::ToolKind::notes);
        offUt.setNotesTextByUserForTest ("OFFLINE NOTE TEMP");
        check (ModuleStickyBackup::getLiveTrackCardCountForTest() == 0
               && ModuleStickyBackup::getLiveNotesCountForTest() == 0,
               "ScopedSuppress prevents offline modules from joining live sticky registries");
    }
    {
        ModuleStickyBackup::TrackCardData tcProbe;
        ModuleStickyBackup::NotesData ntProbe;
        check (ModuleStickyBackup::loadTrackCard (tcProbe) && tcProbe.trackTitle == "PROMOTED PRIMARY"
               && ModuleStickyBackup::loadNotes (ntProbe) && ntProbe.text == "Kick -3dB\nSnare +1dB",
               "ScopedSuppress prevents offline modules from mutating sticky backup file");
    }

    ModuleStickyBackup::setFileOverride ({});
    tempFile.deleteFile();
}

void testDirective3SixBugFixesHardening()
{
    using y2k::ui::ModuleStickyBackup;
    std::cout << "\n=== T10: #146 TrackCard & Notes Sticky Backup 6-Bug Hardening ===\n";

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_p05_6fix_" + juce::String (juce::Time::getHighResolutionTicks()));
    tempDir.createDirectory();
    const auto tempFile = tempDir.getChildFile ("module_sticky_backup.settings");
    ModuleStickyBackup::setFileOverride (tempFile);
    ModuleStickyBackup::setEnabled (true);

    AnalyserHub hub;
    hub.prepare (48000.0, 512);

    // Fix 1A: Inline edit on Title, Producer, BPM, Key -> delete WITHOUT pressing Enter -> re-add restores ALL 4!
    {
        TrackCardModule tc (hub, false);
        tc.setBounds (0, 0, 460, 160);

        tc.beginInlineEditForTest (1); // title
        tc.typeInlineTextForTest ("CYBER DRIFT 2000");
        // Switching directly to producer commits title automatically, then type producer without Enter
        tc.beginInlineEditForTest (2); // producer
        tc.typeInlineTextForTest ("PROD. BY @NEON");
        tc.beginInlineEditForTest (3); // bpm
        tc.typeInlineTextForTest ("144");
        tc.beginInlineEditForTest (4); // key
        tc.typeInlineTextForTest ("D#m");
        // Destroy tc directly WITHOUT pressing Enter while key editor is still active!
    }
    {
        TrackCardModule tcAfter (hub, false);
        check (tcAfter.getTrackTitle() == "CYBER DRIFT 2000"
               && tcAfter.getProducerCredit() == "PROD. BY @NEON"
               && tcAfter.getCustomBpm() == "144"
               && tcAfter.getCustomKey() == "D#m",
               "Fix 1A: Inline edits on Title/Producer/BPM/Key persist & restore even if deleted without Enter");

        // Fix 1B: Inline edit Escape reverts BOTH live UI AND sticky backup cleanly!
        tcAfter.beginInlineEditForTest (3); // bpm
        tcAfter.typeInlineTextForTest ("999");
        tcAfter.pressEscapeInlineForTest();
        ModuleStickyBackup::TrackCardData probe;
        check (tcAfter.getCustomBpm() == "144"
               && ModuleStickyBackup::loadTrackCard (probe) && probe.customBpm == "144",
               "Fix 1B: Inline edit Escape cleanly reverts both live UI and sticky backup");

        // Fix 1C: Clicking outside inlineEditor onto TrackCard commits inline edit cleanly
        tcAfter.beginInlineEditForTest (4); // key
        tcAfter.typeInlineTextForTest ("Gm");
        auto ms = juce::Desktop::getInstance().getMainMouseSource();
        const juce::Point<float> outsidePt (440.0f, 148.0f);
        juce::MouseEvent clickOutside (ms, outsidePt, juce::ModifierKeys::leftButtonModifier,
                                       0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &tcAfter, &tcAfter, juce::Time::getCurrentTime(),
                                       outsidePt, juce::Time::getCurrentTime(), 1, false);
        static_cast<juce::Component*> (&tcAfter)->mouseDown (clickOutside);
        check (! tcAfter.isInlineEditingActive() && tcAfter.getCustomKey() == "Gm",
               "Fix 1C: mouseDown outside inlineEditor commits inline edit");
    }

    // Fix 2A: Real 1024x1024 PNG & 1024x1024 JPEG cover loadCustomCoverFromFile -> guaranteed non-empty Base64 -> full restore!
    {
        juce::Image hiRes (juce::Image::ARGB, 1024, 1024, true, juce::SoftwareImageType {});
        {
            juce::Image::BitmapData bd (hiRes, juce::Image::BitmapData::writeOnly);
            // High-entropy noise pattern to stress-test PNG size cascade into JPEG fallback if needed
            uint32_t rng = 0x12345678u;
            for (int y = 0; y < 1024; ++y)
            {
                for (int x = 0; x < 1024; ++x)
                {
                    rng = rng * 1664525u + 1013904223u;
                    const uint8_t r = (uint8_t) ((rng >> 16) & 0xffu);
                    const uint8_t g = (uint8_t) (((x * 3 + y * 5) ^ (rng >> 8)) & 0xffu);
                    const uint8_t b = (uint8_t) ((rng >> 24) & 0xffu);
                    bd.setPixelColour (x, y, juce::Colour::fromRGB (r, g, b));
                }
            }
        }

        const auto pngFile = tempDir.getChildFile ("cover_1024.png");
        {
            juce::FileOutputStream fos (pngFile);
            juce::PNGImageFormat png;
            png.writeImageToStream (hiRes, fos);
        }
        const auto jpgFile = tempDir.getChildFile ("cover_1024.jpg");
        {
            juce::FileOutputStream fos (jpgFile);
            juce::JPEGImageFormat jpg;
            jpg.setQuality (0.92f);
            jpg.writeImageToStream (hiRes, fos);
        }

        {
            TrackCardModule tc (hub, false);
            const bool pngOk = tc.loadCustomCoverFromFile (pngFile);
            const bool pngB64Ok = tc.getCachedCoverBase64ForTest().isNotEmpty();
            check (pngOk && pngB64Ok && tc.hasCustomCoverImage(),
                   "Fix 2A-PNG: 1024x1024 high-entropy PNG decodes & encodes guaranteed non-empty Base64",
                   "b64Len=" + juce::String (tc.getCachedCoverBase64ForTest().length()));

            const bool jpgOk = tc.loadCustomCoverFromFile (jpgFile);
            const bool jpgB64Ok = tc.getCachedCoverBase64ForTest().isNotEmpty();
            tc.setStyle (TrackCardModule::Style::compactBar);
            tc.setShowBpmKeyEnabled (true);
            tc.setShowCoverSlotEnabled (true);
            tc.setPixelCoverFilterEnabled (true);
            check (jpgOk && jpgB64Ok && tc.hasCustomCoverImage(),
                   "Fix 2A-JPG: 1024x1024 JPEG decodes & encodes guaranteed non-empty Base64",
                   "b64Len=" + juce::String (tc.getCachedCoverBase64ForTest().length()));
        }

        // Recreate fresh TrackCard -> verify ALL fields + customCoverSrc_ + customCoverDisplay_ + Drawer params!
        {
            TrackCardModule tcRecreated (hub, false);
            check (tcRecreated.getTrackTitle() == "CYBER DRIFT 2000"
                   && tcRecreated.getProducerCredit() == "PROD. BY @NEON"
                   && tcRecreated.getCustomBpm() == "144"
                   && tcRecreated.getCustomKey() == "Gm"
                   && tcRecreated.getStyle() == TrackCardModule::Style::compactBar
                   && tcRecreated.isShowBpmKeyEnabled()
                   && tcRecreated.isShowCoverSlotEnabled()
                   && tcRecreated.isPixelCoverFilterEnabled()
                   && tcRecreated.hasCustomCoverImage()
                   && tcRecreated.getCustomCoverDisplayForTest().isValid()
                   && tcRecreated.getParamText ("trackTitle") == "CYBER DRIFT 2000"
                   && tcRecreated.getParamText ("producerCredit") == "PROD. BY @NEON"
                   && tcRecreated.getParamText ("customBpm") == "144"
                   && tcRecreated.getParamText ("customKey") == "Gm"
                   && tcRecreated.getParamValue ("style") > 0.5
                   && tcRecreated.getParamValue ("pixelCoverFilter") > 0.5,
                   "Fix 2A-Restore: Recreated TrackCard restores all fields, cover src+display & drawer params");
        }

        // Fix 2B: ModuleWorkspace::filesDropped onto visible TrackCardModule routes to cover slot (NOT Perler sticker!)
        {
            ModuleWorkspace ws;
            ws.setBounds (0, 0, 800, 600);
            auto tc = std::make_unique<TrackCardModule> (hub, false);
            tc->clearCustomCoverImage();
            tc->setBounds (40, 40, 420, 152);
            auto* tcPtr = tc.get();
            ws.addModule (std::move (tc), false);
            tcPtr->setBounds (40, 40, 420, 152);

            ws.filesDropped ({ pngFile.getFullPathName() }, 120, 100);
            check (tcPtr->hasCustomCoverImage() && ws.getNumPerlerImages() == 0,
                   "Fix 2B: ModuleWorkspace::filesDropped over TrackCard routes to cover slot (0 accidental Perler stickers)");
        }
    }

    // Fix 3: Hover preview (ScopedSuppress inside ModuleWorkspace::getHoverPreviewImage) never disturbs registry or backup!
    {
        ModuleWorkspace ws;
        ws.setBounds (0, 0, 800, 600);
        ws.setModuleFactory ([&hub] (ModuleType t) -> std::unique_ptr<ModulePanel>
        {
            if (t == ModuleType::trackCard)
                return std::make_unique<TrackCardModule> (hub, false);
            if (t == ModuleType::utility)
                return std::make_unique<UtilityModule>();
            return nullptr;
        });

        const auto& previewImg = ws.getHoverPreviewImageForTest (ModuleType::trackCard);
        check (previewImg.isValid() && ModuleStickyBackup::getLiveTrackCardCountForTest() == 0,
               "Fix 3: Hover preview thumbnail renders cleanly without disturbing sticky registry");
    }

    // Fix 4: Built-in layout preset (ScopedWriteSuppress) restores user sticky TrackCard WITHOUT clobbering saved style!
    {
        ModuleStickyBackup::TrackCardData before;
        ModuleStickyBackup::loadTrackCard (before);
        check (before.style == (int) TrackCardModule::Style::compactBar,
               "Fix 4 precheck: sticky backup holds style=CompactBar (1)");

        {
            ModuleStickyBackup::ScopedWriteSuppress writeGuard;
            TrackCardModule presetCard (hub, false);
            const bool restoredInsideGuard = (presetCard.getTrackTitle() == "CYBER DRIFT 2000"
                                              && presetCard.getCustomBpm() == "144"
                                              && presetCard.hasCustomCoverImage());
            // Built-in preset forces tile param style=0 on this tile
            presetCard.setParamValue ("style", 0.0);
            check (restoredInsideGuard && presetCard.getStyle() == TrackCardModule::Style::studioPlate,
                   "Fix 4A: ScopedWriteSuppress still allows sticky restore while applying preset tile style");
        }

        ModuleStickyBackup::TrackCardData after;
        ModuleStickyBackup::loadTrackCard (after);
        check (after.style == (int) TrackCardModule::Style::compactBar
               && after.trackTitle == "CYBER DRIFT 2000" && after.customBpm == "144",
               "Fix 4B: Built-in preset tile style=0 does NOT clobber user sticky style=1 in backup");
    }

    // Fix 5: Pre-existing Primary TrackCard & Notes loaded from settings (no prior backup) seed backup on delete;
    //        Workshop cards NEVER seed backup on delete!
    {
        tempFile.deleteFile();
        check (! ModuleStickyBackup::hasSavedTrackCard() && ! ModuleStickyBackup::hasSavedNotes(),
               "Fix 5 precheck: fresh backup file absent");

        // Workshop card deleted -> MUST NOT seed backup!
        {
            ModuleStickyBackup::ScopedWorkshopApply wsGuard;
            TrackCardModule wsCard (hub, false);
            juce::ValueTree st ("state");
            st.setProperty ("trackTitle", "WORKSHOP ONLY", nullptr);
            wsCard.restoreModuleSpecificState (st);
        }
        check (! ModuleStickyBackup::hasSavedTrackCard(),
               "Fix 5A: Deleting a Workshop-applied TrackCard NEVER seeds personal sticky backup");

        // Pre-existing user card loaded via restoreModuleSpecificState (e.g. Y2Kmeter.settings) -> deleted -> seeds once!
        {
            TrackCardModule legacyCard (hub, false);
            juce::ValueTree st ("state");
            st.setProperty ("trackTitle", "FROM LEGACY SETTINGS", nullptr);
            st.setProperty ("producerCredit", "PROD. BY @LEGACY", nullptr);
            st.setProperty ("customBpm", "126", nullptr);
            st.setProperty ("customKey", "Em", nullptr);
            legacyCard.restoreModuleSpecificState (st);
        }
        {
            TrackCardModule readded (hub, false);
            check (readded.getTrackTitle() == "FROM LEGACY SETTINGS"
                   && readded.getProducerCredit() == "PROD. BY @LEGACY"
                   && readded.getCustomBpm() == "126"
                   && readded.getCustomKey() == "Em",
                   "Fix 5B: Pre-existing primary TrackCard seeds sticky backup on delete when no prior backup existed");
        }

        // Pre-existing primary Notes loaded via restoreModuleSpecificState -> deleted -> seeds once!
        {
            UtilityModule legacyNotes;
            juce::ValueTree st ("state");
            st.setProperty ("tool", (int) y2k::util::ToolKind::notes, nullptr);
            juce::ValueTree tools ("tools");
            juce::ValueTree nt ("notes");
            nt.setProperty ("text", "Legacy mixing note", nullptr);
            nt.setProperty ("noteSize", 18.0, nullptr);
            tools.appendChild (nt, nullptr);
            st.appendChild (tools, nullptr);
            legacyNotes.restoreModuleSpecificState (st);
        }
        {
            UtilityModule readdedNotes;
            readdedNotes.selectTool (y2k::util::ToolKind::notes);
            check (readdedNotes.getNotesTextForTest() == "Legacy mixing note"
                   && std::abs (readdedNotes.getNotesFontSizeForTest() - 18.0f) < 0.01f,
                   "Fix 5C: Pre-existing primary Notes seeds sticky backup on delete when no prior backup existed");
        }
    }

    ModuleStickyBackup::setFileOverride ({});
    tempDir.deleteRecursively();
}

// ==========================================================
// T11: 6 Styles + Font Scale (70%..180%) Persistence, Sticky Backup & Gallery Dump
// ==========================================================
void testSixStylesAndFontScale()
{
    using y2k::ui::ModuleStickyBackup;
    loadFreshLanguageAndTypeface ("zh-CN");
    AnalyserHub hub;

    // 1) ParamDef verifies 6 style choices + fontScale slider (70..180, step 5)
    {
        TrackCardModule card (hub, /*isPluginHost=*/false);
        std::vector<ParamDef> defs;
        card.buildParamDefs (defs);
        int styleChoices = 0;
        bool hasFontSlider = false;
        for (const auto& d : defs)
        {
            if (d.id == "style" && d.kind == ParamDef::Kind::choice)
                styleChoices = d.choices.size();
            if (d.id == "fontScale" && d.kind == ParamDef::Kind::slider
                && d.minV == 70.0 && d.maxV == 180.0 && d.step == 5.0 && d.suffix == "%")
                hasFontSlider = true;
        }
        check (styleChoices == 6 && hasFontSlider,
               "T11.1 TrackCard drawer exposes 6 layout styles + Font size slider (70%-180%)");

        // Clamping & state save/restore
        card.setParamValue ("style", 4.0);      // Cassette Tape
        card.setParamValue ("fontScale", 145.0);
        check (card.getStyle() == TrackCardModule::Style::cassetteTape
               && std::abs (card.getFontScalePercent() - 145.0f) < 0.05f,
               "T11.2 setParamValue applies style=CassetteTape & fontScale=145%");

        card.setFontScalePercent (20.0f);
        const bool loClamped = (std::abs (card.getFontScalePercent() - 70.0f) < 0.05f);
        card.setFontScalePercent (300.0f);
        const bool hiClamped = (std::abs (card.getFontScalePercent() - 180.0f) < 0.05f);
        card.setFontScalePercent (135.0f);
        const auto saved = card.saveModuleSpecificState();

        TrackCardModule restored (hub, /*isPluginHost=*/false);
        restored.restoreModuleSpecificState (saved);
        const auto sanitized = y2k::preset::sanitizeModuleStateForShare ("track_card", saved);
        check (loClamped && hiClamped
               && restored.getStyle() == TrackCardModule::Style::cassetteTape
               && std::abs (restored.getFontScalePercent() - 135.0f) < 0.05f
               && (int) sanitized.getProperty ("style", -1) == 4
               && std::abs ((double) sanitized.getProperty ("fontScale", 0.0) - 135.0) < 0.1,
               "T11.3 style & fontScale clamp safely and round-trip through state & preset sanitization");
    }

    // 2) Sticky backup preserves style=5 (Editorial Minimal) & fontScale=155% across delete & re-add
    {
        const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2k_tc_styles_sticky_" + juce::String (juce::Time::currentTimeMillis()));
        tempDir.createDirectory();
        ModuleStickyBackup::setFileOverride (tempDir.getChildFile ("sticky.settings"));
        ModuleStickyBackup::clearFileForTest();
        {
            TrackCardModule c1 (hub, false);
            c1.setStyle (TrackCardModule::Style::editorialMinimal);
            c1.setFontScalePercent (155.0f);
            c1.setTrackTitle ("NIGHT DRIVE 2002");
        }
        {
            TrackCardModule c2 (hub, false);
            check (c2.getStyle() == TrackCardModule::Style::editorialMinimal
                   && std::abs (c2.getFontScalePercent() - 155.0f) < 0.05f
                   && c2.getTrackTitle() == "NIGHT DRIVE 2002",
                   "T11.4 StickyBackup restores new style (Editorial Minimal) and fontScale (155%) after delete/re-add");
        }
        ModuleStickyBackup::setFileOverride ({});
        tempDir.deleteRecursively();
    }

    // 3) All 7 non-English language packs translate all new style & fontSize keys
    {
        const char* langs[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
        const char* newKeys[] = {
            "Poster Hero", "CD Jewel", "Cassette Tape", "Editorial Minimal", "Font size",
            "Choose between 6 visual card layouts: Studio Plate, Compact Bar, Poster Hero, CD Jewel, Cassette Tape, or Editorial Minimal.",
            "Scale the track title, producer credit, and metadata text size (70% - 180%)."
        };
        int missing = 0;
        juce::String firstMiss;
        for (const char* lg : langs)
        {
            loadFreshLanguageAndTypeface (lg);
            for (const char* k : newKeys)
            {
                const juce::String s (k);
                if (y2k::tr (s) == s)
                {
                    ++missing;
                    if (firstMiss.isEmpty())
                        firstMiss = juce::String (lg) + ":" + s;
                }
            }
        }
        loadFreshLanguageAndTypeface ("zh-CN");
        check (missing == 0, "T11.5 All 7 non-English language packs translate all 6 TrackCard styles & Font size",
               firstMiss);
    }
}

// ==========================================================
// T12: 15 款视觉风格 × 6 套版式 × 主题/透明/绿幕正交验证
// ==========================================================
void testSkinOrthogonalityAndThemeOverlay()
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress suppressSticky;
    AnalyserHub hub;

    const auto& skins = trackCardSkins();

    auto countDiffPixels = [] (const juce::Image& a, const juce::Image& b) -> int
    {
        if (a.getWidth() != b.getWidth() || a.getHeight() != b.getHeight())
            return -1;
        int diffs = 0;
        juce::Image::BitmapData da (a, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData db (b, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < a.getHeight(); ++y)
        {
            for (int x = 0; x < a.getWidth(); ++x)
            {
                const auto ca = da.getPixelColour (x, y);
                const auto cb = db.getPixelColour (x, y);
                const int dr = std::abs ((int) ca.getRed()   - (int) cb.getRed());
                const int dg = std::abs ((int) ca.getGreen() - (int) cb.getGreen());
                const int dbv = std::abs ((int) ca.getBlue() - (int) cb.getBlue());
                if (dr + dg + dbv >= 18)
                    ++diffs;
            }
        }
        return diffs;
    };

    // T12.1: 同一版式、同一配色下，全部 105 对视觉风格各有超过 400 个像素明显不同。
    {
        y2k::i18n::setLanguage ("en");
        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        const auto cover = makeProducerCoverArt();
        std::vector<juce::Image> renders;
        renders.reserve (skins.size());

        for (const auto& skin : skins)
        {
            skin.apply();
            TrackCardModule card (hub, /*isPluginHost=*/false);
            card.setTrackTitle ("STARLIGHT DRIVE 2001");
            card.setProducerCredit ("PROD. BY @IISAAC");
            card.setCustomBpm ("142");
            card.setCustomKey ("F#m");
            card.setPeakDbOverrideForTest (true, -6.5f);
            card.setCustomCoverImage (cover);
            card.setStyle (TrackCardModule::Style::studioPlate);
            card.setSize (440, 168);

            juce::Image img (juce::Image::ARGB, 440, 168, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                card.paintEntireComponent (g, true);
            }
            renders.push_back (img);
        }

        int distinctPairs = 0;
        int minDiff = 999999;
        juce::String collisions;
        for (size_t i = 0; i < renders.size(); ++i)
        {
            for (size_t j = i + 1; j < renders.size(); ++j)
            {
                const int d = countDiffPixels (renders[i], renders[j]);
                minDiff = juce::jmin (minDiff, d);
                if (d > 400)
                    ++distinctPairs;
                else
                    collisions << " " << skins[i].name << "/" << skins[j].name << "=" << d;
            }
        }
        check (distinctPairs == kCardSkinCount * (kCardSkinCount - 1) / 2,
               "T12.1 All 18 TrackCard skins diverge by >400 pixels per pair (153/153 pairs)",
               "distinctPairs=" + juce::String (distinctPairs) + " minDiff=" + juce::String (minDiff) + collisions);
    }

    // T12.2: Jungle 绿下全 15 款 × 6 版式绿幕托板不透明且无硬编码紫红泄露。
    {
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applyTheme (PinkXP::ThemeId::jungle);
        const auto prevBackdrop = PinkXP::getBackdropMode();

        int greenOpaque = 0, greenNonPurple = 0;
        juce::String missed;
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        for (const auto& skin : skins)
        {
            skin.apply();
            for (int st = 0; st < TrackCardModule::kStyleCount; ++st)
            {
                TrackCardModule card (hub, /*isPluginHost=*/false);
                card.setTrackTitle ("JUNGLE BREAKS 170");
                card.setProducerCredit ("PROD. BY @Y2K");
                card.setCustomBpm ("170");
                card.setCustomKey ("Dm");
                card.setShowCoverSlotEnabled (false);
                card.setPeakDbOverrideForTest (true, -8.0f);
                card.setStyle (static_cast<TrackCardModule::Style> (st));
                const int h = (st == (int) TrackCardModule::Style::posterHero) ? 240 : 152;
                card.setSize (440, h);

                juce::Image img (juce::Image::ARGB, 440, h, true, juce::SoftwareImageType {});
                {
                    juce::Graphics g (img);
                    card.paintEntireComponent (g, true);
                }
                const auto midPx = img.getPixelAt (220, h / 2);
                if (midPx.getAlpha() == 255)
                    ++greenOpaque;

                // 全画布扫描：非粉色 Jungle 主题下严禁出现硬编码紫红像素（R > G + 8 && B > G + 8）
                bool hasRoguePurple = false;
                juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
                for (int y = 0; y < h && ! hasRoguePurple; ++y)
                    for (int x = 0; x < 440; ++x)
                    {
                        const auto c = bd.getPixelColour (x, y);
                        if (c.getAlpha() < 40) continue;
                        if ((int) c.getRed() > (int) c.getGreen() + 8
                            && (int) c.getBlue() > (int) c.getGreen() + 8)
                        {
                            hasRoguePurple = true;
                            break;
                        }
                    }
                if (! hasRoguePurple)
                    ++greenNonPurple;
                if (hasRoguePurple || midPx.getAlpha() != 255)
                    missed << " " << skin.name << "/" << st << (hasRoguePurple ? " purple" : " alpha");
            }
        }
        PinkXP::applyBackdropMode (prevBackdrop);
        check (greenOpaque == kCardCombinations && greenNonPurple == kCardCombinations,
               "T12.2 All 18 skins x 6 layouts have opaque green-screen centres and zero rogue purple under Jungle",
               "opaque=" + juce::String (greenOpaque) + " nonPurple=" + juce::String (greenNonPurple) + missed);
    }

    // T12.3: 纯黑灰主题（Void Grey）下透明模式保持纯净无色偏（零粉色残留）
    {
        PinkXP::applyTheme (PinkXP::ThemeId::voidGrey);
        const auto prevBackdrop = PinkXP::getBackdropMode();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);

        int achromatic = 0;
        juce::String missed;
        for (const auto& skin : skins)
        {
            skin.apply();
            TrackCardModule card (hub, /*isPluginHost=*/false);
            card.setTrackTitle ("MONOCHROME SIGNAL");
            card.setProducerCredit ("PROD. BY @VOID");
            card.setShowCoverSlotEnabled (false);
            card.setShowBpmKeyEnabled (false);
            card.setStyle (TrackCardModule::Style::studioPlate);
            card.setSize (420, 148);

            juce::Image img (juce::Image::ARGB, 420, 148, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                card.paintEntireComponent (g, true);
            }

            int maxChromaDelta = 0, pixels = 0;
            juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
            for (int y = 0; y < img.getHeight(); ++y)
                for (int x = 0; x < img.getWidth(); ++x)
                {
                    const auto c = bd.getPixelColour (x, y);
                    if (c.getAlpha() < 40) continue;
                    ++pixels;
                    const int hi = juce::jmax ((int) c.getRed(), (int) c.getGreen(), (int) c.getBlue());
                    const int lo = juce::jmin ((int) c.getRed(), (int) c.getGreen(), (int) c.getBlue());
                    maxChromaDelta = juce::jmax (maxChromaDelta, hi - lo);
                }
            if (pixels > 800 && maxChromaDelta <= 12)
                ++achromatic;
            else
                missed << skin.name << " pixels=" << pixels << " maxChromaDelta=" << maxChromaDelta << " ";
        }
        PinkXP::applyBackdropMode (prevBackdrop);
        check (achromatic == kCardSkinCount,
               "T12.3 Void Grey stays achromatic on all 18 transparent Studio Plates", missed);
    }

    // T12.4: 全 15 款 × 6 版式下纯亮黄封面中心亮度保持饱满，杜绝 g.setOpacity 污染发灰。
    {
        juce::Image solidBrightCover (juce::Image::ARGB, 128, 128, true, juce::SoftwareImageType {});
        {
            juce::Image::BitmapData bd (solidBrightCover, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < 128; ++y)
                for (int x = 0; x < 128; ++x)
                    bd.setPixelColour (x, y, juce::Colour (0xfff0ff00));
        }

        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        int vividCover = 0;
        juce::String missed;
        for (const auto& skin : skins)
        {
            skin.apply();
            for (int st = 0; st < TrackCardModule::kStyleCount; ++st)
            {
                TrackCardModule card (hub, /*isPluginHost=*/false);
                card.setTrackTitle ("VIVID COVER CHECK");
                card.setProducerCredit ("PROD. BY @Y2K");
                card.setCustomCoverImage (solidBrightCover);
                card.setStyle (static_cast<TrackCardModule::Style> (st));
                const int h = (st == (int) TrackCardModule::Style::posterHero) ? 240 : 168;
                card.setSize (440, h);

                juce::Image img (juce::Image::ARGB, 440, h, true, juce::SoftwareImageType {});
                {
                    juce::Graphics g (img);
                    card.paintEntireComponent (g, true);
                }
                const auto cRc = card.getCoverHitBounds();
                if (! cRc.isEmpty())
                {
                    const auto px = img.getPixelAt (cRc.getCentreX(), cRc.getCentreY());
                    // 正常满不透明度渲染：R >= 190 && G >= 200 && B <= 65（CRT/Glass 叠加极轻后处理仍在 200+）
                    if (px.getRed() >= 190 && px.getGreen() >= 200 && px.getBlue() <= 65)
                    {
                        ++vividCover;
                        continue;
                    }
                }
                missed << skin.name << "/" << st << " ";
            }
        }
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
        check (vividCover == kCardCombinations,
               "T12.4 Vivid cover centre preserved across all 18 skins x 6 layouts", missed);
    }
}

void dumpTrackCardStylesGallery (const juce::File& outDir, const juce::File& sampleCoverFile)
{
    outDir.createDirectory();
    y2k::ui::ModuleStickyBackup::ScopedSuppress suppressSticky;
    AnalyserHub hub;

    juce::Image coverImg;
    if (sampleCoverFile.existsAsFile())
        coverImg = juce::ImageFileFormat::loadFrom (sampleCoverFile);
    if (! coverImg.isValid())
        coverImg = makeProducerCoverArt();

    auto renderSheet = [&] (PinkXP::ThemeId theme, PinkXP::SkinId skin, bool pureMeter, const juce::String& fileName)
    {
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applySkin (skin);
        PinkXP::applyTheme (theme);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        constexpr int kW = 1480;
        constexpr int kH = 720;
        juce::Image sheet (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        juce::Graphics g (sheet);
        g.fillAll (PinkXP::desktop);

        const char* names[6] = {
            "0. Studio Plate (工作室铭牌)",
            "1. Compact Bar (极简横条)",
            "2. Poster Hero (竖屏海报)",
            "3. CD Jewel (千禧 CD 盒)",
            "4. Cassette Tape (复古磁带签)",
            "5. Editorial Minimal (极简杂志)"
        };

        const int cols = 3;
        const int cellW = 466;
        const int padX = 20;
        const int gapX = 21;
        const int topY = 20;

        for (int i = 0; i < 6; ++i)
        {
            const int col = i % cols;
            const int row = i / cols;
            const int x = padX + col * (cellW + gapX);
            const int y = topY + row * 348;

            g.setFont (PinkXP::getNoteFont (12.0f, juce::Font::bold));
            g.setColour (PinkXP::readableInkOn (PinkXP::desktop));
            g.drawText (juce::String::fromUTF8 (names[i]), x, y, cellW, 20, juce::Justification::centredLeft, true);

            TrackCardModule card (hub, /*isPluginHost=*/false);
            card.setTrackTitle (juce::String::fromUTF8 ("TOKYO DRIFT 2001 (VIP MIX)"));
            card.setProducerCredit ("PROD. BY @IISAAC");
            card.setCustomBpm ("142");
            card.setCustomKey ("F#m");
            card.setPeakDbOverrideForTest (true, -6.5f);
            card.setCustomCoverImage (coverImg);
            card.setStyle (static_cast<TrackCardModule::Style> (i));
            card.setMeterOnlyMode (pureMeter);

            const int cardW = (i == 2) ? 310 : cellW;
            const int cardH = (i == 1) ? 96 : (i == 2 ? 300 : 186);
            card.setSize (cardW, cardH);

            juce::Image cardImg (juce::Image::ARGB, cardW, cardH, true, juce::SoftwareImageType {});
            {
                juce::Graphics cg (cardImg);
                card.paintEntireComponent (cg, true);
            }
            g.drawImageAt (cardImg, x + (cellW - cardW) / 2, y + 26);
        }

        savePng (sheet, outDir.getChildFile (fileName));
    };

    renderSheet (PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP, false, "01_trackcard_6styles_dark_pixelxp.png");
    renderSheet (PinkXP::ThemeId::paperGrey, PinkXP::SkinId::modern, false, "02_trackcard_6styles_light_modern.png");
    renderSheet (PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP, true,  "03_trackcard_6styles_hide_mode.png");

    // 4) Font size progression sheet (80% / 100% / 140% / 170%) + Gear drawer preview
    {
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        constexpr int kW = 1400;
        constexpr int kH = 520;
        juce::Image sheet (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        juce::Graphics g (sheet);
        g.fillAll (PinkXP::desktop);

        const float scales[4] = { 80.0f, 100.0f, 140.0f, 170.0f };
        for (int i = 0; i < 4; ++i)
        {
            const int col = i % 2;
            const int row = i / 2;
            const int x = 24 + col * 500;
            const int y = 20 + row * 246;

            g.setFont (PinkXP::getNoteFont (12.0f, juce::Font::bold));
            g.setColour (PinkXP::readableInkOn (PinkXP::desktop));
            g.drawText ("Font size = " + juce::String ((int) scales[i]) + "%", x, y, 476, 20, juce::Justification::centredLeft, true);

            TrackCardModule card (hub, /*isPluginHost=*/false);
            card.setTrackTitle ("NIGHT DRIVE 2002");
            card.setProducerCredit ("PROD. BY @IISAAC");
            card.setCustomBpm ("128");
            card.setCustomKey ("Am");
            card.setPeakDbOverrideForTest (true, -8.0f);
            card.setCustomCoverImage (coverImg);
            card.setStyle (i % 2 == 0 ? TrackCardModule::Style::editorialMinimal : TrackCardModule::Style::cdJewel);
            card.setFontScalePercent (scales[i]);
            card.setSize (476, 206);

            juce::Image ci (juce::Image::ARGB, 476, 206, true, juce::SoftwareImageType {});
            {
                juce::Graphics cg (ci);
                card.paintEntireComponent (cg, true);
            }
            g.drawImageAt (ci, x, y + 24);
        }

        // Right column: Gear Drawer ("Display" tab) showing 6 style buttons + Font size slider
        TrackCardModule drawerHost (hub, /*isPluginHost=*/false);
        drawerHost.setStyle (TrackCardModule::Style::cdJewel);
        drawerHost.setFontScalePercent (130.0f);
        ModuleControlDrawer drawer (drawerHost);
        drawer.setLookAndFeel (&getPinkXPLookAndFeel());
        if (drawer.getTabCount() > 1)
            drawer.selectTab (1);
        const int dw = juce::jmin (356, drawer.getPreferredOuterWidth());
        const int dh = juce::jmin (470, drawer.getPreferredTotalHeight (dw));
        drawer.setBounds (0, 0, dw, dh);
        juce::Image di (juce::Image::ARGB, dw, dh, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (di);
            drawer.paintEntireComponent (dg, true);
        }
        drawer.setLookAndFeel (nullptr);
        g.drawImageAt (di, 1022, 30);

        savePng (sheet, outDir.getChildFile ("04_trackcard_fontscale_and_drawer.png"));
    }

    // 5) 6-Skin Orthogonal Matrix (ALL 6 Skins x 3 Layouts: Studio Plate / CD Jewel / Cassette Tape)
    {
        y2k::i18n::setLanguage ("en");
        PinkXP::applyTheme (PinkXP::ThemeId::starlight);

        struct SkinRow { PinkXP::SkinId id; const char* label; };
        const SkinRow rows[6] = {
            { PinkXP::SkinId::pinkXP, "Pixel XP (Silkscreen)" },
            { PinkXP::SkinId::chrome, "Millennium Chrome (Exo 2)" },
            { PinkXP::SkinId::modern, "Modern Minimal (Inter)" },
            { PinkXP::SkinId::glass,  "Frosted Glass (Nunito)" },
            { PinkXP::SkinId::neon,   "Neon Cyber (Orbitron)" },
            { PinkXP::SkinId::crt,    "CRT Terminal (VT323)" }
        };
        const TrackCardModule::Style cols[3] = {
            TrackCardModule::Style::studioPlate,
            TrackCardModule::Style::cdJewel,
            TrackCardModule::Style::cassetteTape
        };

        constexpr int kW = 1480;
        constexpr int kH = 1280;
        juce::Image sheet (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        juce::Graphics g (sheet);
        g.fillAll (juce::Colour (0xff12151f));

        for (int r = 0; r < 6; ++r)
        {
            PinkXP::applySkin (rows[r].id);
            PinkXP::applyTheme (PinkXP::ThemeId::starlight);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

            const int ry = 14 + r * 210;
            g.setFont (PinkXP::getNoteFont (12.0f, juce::Font::bold));
            g.setColour (juce::Colours::white);
            g.drawText (rows[r].label, 20, ry, 460, 18, juce::Justification::centredLeft, false);

            for (int c = 0; c < 3; ++c)
            {
                const int cx = 20 + c * 484;
                TrackCardModule card (hub, /*isPluginHost=*/false);
                card.setTrackTitle ("MIDNIGHT CIRCUIT 2001");
                card.setProducerCredit ("PROD. BY @IISAAC");
                card.setCustomBpm ("142");
                card.setCustomKey ("F#m");
                card.setPeakDbOverrideForTest (true, -6.5f);
                card.setCustomCoverImage (coverImg);
                card.setStyle (cols[c]);
                card.setSize (466, 178);

                juce::Image ci (juce::Image::ARGB, 466, 178, true, juce::SoftwareImageType {});
                {
                    juce::Graphics cg (ci);
                    card.paintEntireComponent (cg, true);
                }
                g.drawImageAt (ci, cx, ry + 22);
            }
        }
        savePng (sheet, outDir.getChildFile ("05_trackcard_6skins_orthogonal_matrix.png"));
    }

    // 6) Diverse Themes x 6 Skins + Non-Pink Transparent Overlay Orthogonality Showcase
    {
        y2k::i18n::setLanguage ("zh-CN");
        struct Combo { PinkXP::ThemeId theme; PinkXP::SkinId skin; TrackCardModule::Style style; bool transparent; const char* label; };
        const Combo combos[6] = {
            { PinkXP::ThemeId::aquaPearl,  PinkXP::SkinId::glass,  TrackCardModule::Style::studioPlate,      false, "Aqua Pearl x Frosted Glass (Studio Plate)" },
            { PinkXP::ThemeId::cyberLilac, PinkXP::SkinId::neon,   TrackCardModule::Style::editorialMinimal, false, "Cyber Lilac x Neon Cyber (Editorial)" },
            { PinkXP::ThemeId::jungle,     PinkXP::SkinId::crt,    TrackCardModule::Style::cassetteTape,     false, "Jungle Green x CRT Terminal (Cassette)" },
            { PinkXP::ThemeId::winXP,      PinkXP::SkinId::chrome, TrackCardModule::Style::cdJewel,          false, "Win XP x Millennium Chrome (CD Jewel)" },
            { PinkXP::ThemeId::jungle,     PinkXP::SkinId::glass,  TrackCardModule::Style::studioPlate,      true,  "Jungle x Frosted Glass (Transparent Overlay)" },
            { PinkXP::ThemeId::starlight,  PinkXP::SkinId::neon,   TrackCardModule::Style::cdJewel,          true,  "Starlight x Neon Cyber (Transparent Overlay)" }
        };

        constexpr int kW = 1480;
        constexpr int kH = 480;
        juce::Image sheet (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        juce::Graphics g (sheet);
        // Subtle checker backdrop so transparent overlay plaques are clearly visible
        g.fillAll (juce::Colour (0xff1a2228));
        g.setColour (juce::Colour (0xff243038));
        for (int y = 0; y < kH; y += 16)
            for (int x = ((y / 16) & 1) * 16; x < kW; x += 32)
                g.fillRect (x, y, 16, 16);

        const auto prevBd = PinkXP::getBackdropMode();
        for (int i = 0; i < 6; ++i)
        {
            const int col = i % 3;
            const int row = i / 3;
            const int x = 20 + col * 484;
            const int y = 18 + row * 228;

            PinkXP::applySkin (combos[i].skin);
            PinkXP::applyTheme (combos[i].theme);
            PinkXP::applyBackdropMode (combos[i].transparent ? PinkXP::BackdropMode::transparent : PinkXP::BackdropMode::normal);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

            g.setFont (PinkXP::getNoteFont (12.0f, juce::Font::bold));
            g.setColour (juce::Colours::white);
            g.drawText (combos[i].label, x, y, 466, 20, juce::Justification::centredLeft, true);

            TrackCardModule card (hub, /*isPluginHost=*/false);
            card.setTrackTitle (juce::String::fromUTF8 ("午夜信号 // MIDNIGHT VIP"));
            card.setProducerCredit ("PROD. BY @IISAAC");
            card.setCustomBpm ("138");
            card.setCustomKey ("Gm");
            card.setPeakDbOverrideForTest (true, -5.5f);
            card.setCustomCoverImage (coverImg);
            card.setStyle (combos[i].style);
            card.setSize (466, 186);

            juce::Image ci (juce::Image::ARGB, 466, 186, true, juce::SoftwareImageType {});
            {
                juce::Graphics cg (ci);
                card.paintEntireComponent (cg, true);
            }
            g.drawImageAt (ci, x, y + 24);
        }
        PinkXP::applyBackdropMode (prevBd);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        savePng (sheet, outDir.getChildFile ("06_trackcard_6skins_themes_and_overlay.png"));
    }
}

void testV373IterationRequirements()
{
    loadFreshLanguageAndTypeface ("zh-CN");

    // 0) Version pinned to 4.0.0
    check (juce::String (JucePlugin_VersionString) == "4.0.0",
           "V400.0 Product version pinned to 4.0.0",
           JucePlugin_VersionString);

    // 1) Vertical MilkDrop preset package enables Follow Theme
    {
        const auto vPkg = y2k::preset::buildOfficialVerticalPresetPackage (
            y2k::preset::VerticalFramePresetId::milkdropShortsStage);
        check (vPkg.milkdrop.hasVisual && vPkg.milkdrop.visual.follow_theme,
               "V373.1a Official 9:16 MilkDrop Shorts package enables follow_theme");
    }

    // 2) Editor-level tests: MilkDrop Follow-Theme presets, 3D Spectrogram Auto-Orbit presets,
    //    PresetAccordion Backdrop Mode icons + Stick auto-expand, Clipboard short-code always ON,
    //    Double-Click module canvas -> settings drawer + Reset Default & Smart Random
    {
        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setBounds (0, 0, 1280, 760);
        ed->resized();
        auto* ws = ed->getWorkspace();
        jassert (ws != nullptr);

        // Req 1: MilkDrop layout presets automatically turn ON Follow Theme
        ed->SetMilkdropVisualState (MilkdropVisualState {}); // start OFF
        check (! ed->GetMilkdropVisualState().follow_theme, "V373.1b MilkDrop follow_theme starts false when cleared");
        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::desktopCompanion);
        check (! ed->GetMilkdropVisualState().follow_theme, "V373.1c Desktop Companion leaves unused MilkDrop settings alone");
        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::musicVisualizerMv);
        check (ed->GetMilkdropVisualState().follow_theme, "V373.1c2 Applying Music Visualizer enables MilkDrop Follow Theme");

        ed->SetMilkdropVisualState (MilkdropVisualState {});
        ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::minimalMilkdropBar);
        check (ed->GetMilkdropVisualState().follow_theme, "V373.1d Applying MilkDrop + Track Card enables MilkDrop Follow Theme");

        // Req 2: Newly added 3D Spectrogram defaults to Auto Orbit (5), and all 3D presets select Auto Orbit + varied styles
        if (auto* fresh3d = ws->addModuleByType (ModuleType::spectrogram3d))
        {
            check (juce::roundToInt (fresh3d->getParamValue ("cameraPreset")) == 5,
                   "V373.2a Newly added Spectrogram3DModule defaults cameraPreset to Auto Orbit (5)");
        }

        const ModuleWorkspace::LayoutPreset s3dPresets[] = {
            ModuleWorkspace::LayoutPreset::djBeatLive,
            ModuleWorkspace::LayoutPreset::spectral3dGallery,
            ModuleWorkspace::LayoutPreset::filmScoringConsole,
            ModuleWorkspace::LayoutPreset::synthSoundDesign,
            ModuleWorkspace::LayoutPreset::dawFlStudioStrip
        };
        int distinctStylesMask = 0;
        bool allOrbit = true;
        for (auto lp : s3dPresets)
        {
            ws->onLayoutPresetChanged (lp);
            for (int mi = 0; mi < ws->getNumModules(); ++mi)
            {
                if (auto* s3d = dynamic_cast<Spectrogram3DModule*> (ws->getModule (mi)))
                {
                    if (juce::roundToInt (s3d->getParamValue ("cameraPreset")) != 5)
                        allOrbit = false;
                    distinctStylesMask |= (1 << juce::roundToInt (s3d->getParamValue ("renderStyle")));
                }
            }
        }
        int distinctStyleCount = 0;
        for (int b = 0; b < 6; ++b)
            if ((distinctStylesMask & (1 << b)) != 0)
                ++distinctStyleCount;
        check (allOrbit && distinctStyleCount >= 4,
               "V373.2b Redesigned 3D Spectrogram presets all use Auto Orbit (5) and showcase >=4 distinct 3D styles",
               "stylesMask=" + juce::String (distinctStylesMask));

        // R2: one Add Module action. Backdrops are reached via a search redirect.
        {
            ws->setStickActive (false, 0);
            auto normalAcc = ws->buildPresetAccordionState();
            check (normalAcc.expandedGroupIndex == -1 && normalAcc.backdropItems.empty()
                   && normalAcc.backdropSearchLink.id > 0 && ! normalAcc.utilityItems.empty()
                   && normalAcc.utilityItems.front().label == y2k::tr ("Add Module")
                   && normalAcc.utilityItems.front().enabled,
                   "R2.5a Presets starts with Add Module and has no duplicate Backdrop Mode list");

            const auto backdropId = normalAcc.backdropSearchLink.id;
            const auto countLinks = [&normalAcc, backdropId]
            {
                int count = 0;
                for (const auto& row : normalAcc.buildVisibleRows())
                    if (row.actionId == backdropId && row.enabled
                        && row.icon == y2k::ui::PresetAccordionIcon::backdropMode)
                        ++count;
                return count;
            };
            bool redirects = countLinks() == 0;
            for (const auto* term : { "green screen", "transparent", "click through" })
            {
                normalAcc.setSearchQuery (term);
                redirects = redirects && countLinks() == 1;
            }
            check (redirects, "R2.5b Legacy backdrop keywords find a single title-bar shortcut");

            ws->setStickActive (true, 0);
            const auto stickAcc = ws->buildPresetAccordionState();
            check (stickAcc.expandedGroupIndex == 0 && stickAcc.groups.size() == 1 && stickAcc.groups[0].items.size() >= 8,
                   "V373.5c Stick Mode automatically expands Stick Layouts (expandedGroupIndex == 0)");
            ws->setStickActive (false, 0);

            // Clipboard desk short-code auto-detect stays permanently ON even if legacy pref was false
            const bool prevPref = y2k::prefs::getBool ("autoDetectClipboardShortCode", true);
            y2k::prefs::setBool ("autoDetectClipboardShortCode", false);
            const juce::String sampleCode ("Y2K-WKS://S123456");
            Y2KmeterAudioProcessor procClip;
            std::unique_ptr<juce::AudioProcessorEditor> baseEdClip (procClip.createEditor());
            auto* edClip = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEdClip.get());
            edClip->setBounds (0, 0, 960, 600);
            edClip->resized();
            check (edClip->checkClipboardForDeskShortCode (sampleCode)
                   && edClip->getWorkspace() != nullptr
                   && edClip->getWorkspace()->isShortCodeImportBannerVisible(),
                   "V373.5d Auto-detect clipboard desk code remains permanently ON regardless of retired pref");
            y2k::prefs::setBool ("autoDetectClipboardShortCode", prevPref);
        }

        // Req 6: Double-clicking module canvas opens settings drawer (even when layout-locked),
        //        and Reset Default + Smart Aesthetic Random work cleanly with 1-step invariants
        {
            ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);
            auto* targetMod = ws->getModule (0);
            jassert (targetMod != nullptr);
            check (! targetMod->isControlPanelOpen(), "V373.6a Module drawer starts closed");

            ws->setLayoutLocked (true);
            const auto centerPt = targetMod->getContentBounds().getCentre().toFloat();
            juce::MouseEvent dblEv (juce::Desktop::getInstance().getMainMouseSource(),
                                    centerPt,
                                    juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                    0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                    targetMod, targetMod, juce::Time::getCurrentTime(),
                                    centerPt, juce::Time::getCurrentTime(), 2, false);
            targetMod->mouseDoubleClick (dblEv);
            ws->setLayoutLocked (false);

            auto* drawer = targetMod->getControlDrawerForTest();
            check (targetMod->isControlPanelOpen()
                   && drawer != nullptr
                   && ! drawer->getResetButtonBoundsForTest().isEmpty()
                   && ! drawer->getRandomButtonBoundsForTest().isEmpty()
                   && ! drawer->getResetButtonBoundsForTest().intersects (drawer->getRandomButtonBoundsForTest()),
                   "V373.6b Double-clicking module canvas opens settings drawer (even when locked) with non-overlapping Reset & Random buttons");

            if (drawer != nullptr)
            {
                drawer->triggerRandomForTest();
                drawer->triggerResetForTest();
            }
            targetMod->setControlPanelOpen (false);
        }
    }

    // Req 4 + Req 6 on TrackCardModule: 6 CoverStyles render distinct pixels, spin physics advances angle,
    // persistence + DeskShortCode round-trip, and Random/Reset preserve custom user text & cover image!
    {
        y2k::ui::ModuleStickyBackup::ScopedSuppress stickyGuard;
        AnalyserHub hub;
        const auto coverArt = makeProducerCoverArt();
        TrackCardModule card (hub, false);
        card.setBounds (0, 0, 440, 176);
        card.setTrackTitle ("VINYL TEST TRACK");
        card.setProducerCredit ("PROD. BY @IISAAC");
        card.setCustomBpm ("126");
        card.setCustomKey ("Cm");
        card.setCustomCoverImage (coverArt);

        juce::uint64 styleHashes[TrackCardModule::kCoverStyleCount] {};
        for (int cs = 0; cs < TrackCardModule::kCoverStyleCount; ++cs)
        {
            card.setCoverStyle (static_cast<TrackCardModule::CoverStyle> (cs));
            juce::Image img (juce::Image::ARGB, 440, 176, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                card.paintEntireComponent (g, true);
            }
            const auto cov = card.getCoverHitBounds();
            juce::uint64 h = 14695981039346656037ull;
            for (int y = cov.getY(); y < cov.getBottom(); ++y)
                for (int x = cov.getX(); x < cov.getRight(); ++x)
                {
                    h ^= (juce::uint64) img.getPixelAt (x, y).getARGB();
                    h *= 1099511628211ull;
                }
            styleHashes[cs] = h;
        }

        bool allSixDistinct = true;
        for (int a = 0; a < TrackCardModule::kCoverStyleCount; ++a)
            for (int b = a + 1; b < TrackCardModule::kCoverStyleCount; ++b)
                if (styleHashes[a] == styleHashes[b])
                    allSixDistinct = false;
        check (allSixDistinct, "V373.4a All 6 TrackCard CoverStyles render distinct visual cover-box artwork");

        card.setCoverStyle (TrackCardModule::CoverStyle::spinningVinyl);
        card.setSpinMode (TrackCardModule::SpinMode::alwaysSpin);
        const float angle0 = card.getDiscAngleRadiansForTest();
        card.stepSpinForTest (0.05, true);
        card.stepSpinForTest (0.05, true);
        check (card.getDiscAngleRadiansForTest() > angle0 + 0.05f,
               "V373.4b Spinning Vinyl platter smoothly advances disc rotation angle");

        // ValueTree roundtrip
        const auto savedVt = card.saveModuleSpecificState();
        TrackCardModule restored (hub, false);
        restored.restoreModuleSpecificState (savedVt);
        check (restored.getCoverStyle() == TrackCardModule::CoverStyle::spinningVinyl
               && restored.getSpinMode() == TrackCardModule::SpinMode::alwaysSpin,
               "V373.4c TrackCard coverStyle and vinylSpin round-trip through ValueTree state");

        // Smart Random & Reset Default preserve user text and custom cover image!
        juce::Random rng (20261221);
        card.randomizeSettings (rng);
        check (card.getTrackTitle() == "VINYL TEST TRACK"
               && card.getProducerCredit() == "PROD. BY @IISAAC"
               && card.getCustomBpm() == "126"
               && card.getCustomKey() == "Cm"
               && card.hasCustomCoverImage(),
               "V373.6c TrackCard randomizeSettings preserves custom song title, producer, BPM, Key, and cover image");

        card.resetToDefaultSettings();
        check (card.getStyle() == TrackCardModule::Style::studioPlate
               && card.getCoverStyle() == TrackCardModule::CoverStyle::squareSleeve
               && card.getSpinMode() == TrackCardModule::SpinMode::autoAudio
               && std::abs (card.getFontScalePercent() - 100.0f) < 0.5f
               && card.getTrackTitle() == "VINYL TEST TRACK"
               && card.hasCustomCoverImage(),
               "V373.6d TrackCard resetToDefaultSettings restores visual defaults while preserving custom song text & cover");
    }

    // v3.7.3 zh-CN.lang translation coverage check
    loadFreshLanguageAndTypeface ("zh-CN");
    const char* const v373Keys[] = {
        "Image style",
        "Square Sleeve",
        "Spinning Vinyl",
        "Y2K CD-ROM",
        "CRT Monitor",
        "Instant Photo",
        "Cassette Window",
        "Disc spin",
        "Auto (Audio)",
        "Always Spin",
        "Static",
        "Reset Default",
        "Restore Default Settings",
        "Smart Aesthetic Random"
    };
    int missingI18n = 0;
    juce::String firstMissingKey;
    for (const char* k : v373Keys)
    {
        const juce::String s (k);
        if (y2k::tr (s) == s)
        {
            ++missingI18n;
            if (firstMissingKey.isEmpty())
                firstMissingKey = s;
        }
    }
    check (missingI18n == 0, "V373.7 All new v3.7.3 zh-CN.lang translations present",
           missingI18n > 0 ? ("first missing: " + firstMissingKey) : juce::String());
}

} // namespace

int main (int argc, char* argv[])
{
    y2k::test::ScopedTestGui juceInit;
    const auto sixShots = juce::SystemStats::getEnvironmentVariable ("Y2KM_SIX_SHOTS", {});
    if (sixShots.isNotEmpty())
        return y2k::test::renderMillenniumMeters (juce::File (sixShots));

    juce::File dumpDir;
    juce::File galleryDir;
    juce::File sampleCoverFile;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string (argv[i]) == "--dump-p05-screenshots")
            dumpDir = juce::File (juce::String::fromUTF8 (argv[i + 1]));
        else if (std::string (argv[i]) == "--dump-trackcard-gallery")
            galleryDir = juce::File (juce::String::fromUTF8 (argv[i + 1]));
        else if (std::string (argv[i]) == "--sample-cover")
            sampleCoverFile = juce::File (juce::String::fromUTF8 (argv[i + 1]));
    }

    testPlayheadBarFormattingAndKeySpelling();
    testTrackCardRenderingSkinsAndBadges();
    testInlineEditAndDrawerTextParams();
    testPersistenceSmtcAndPresetSanitization();
    testFifthOnboardingSceneAndI18n();
    testRound2ViralPersistenceClearCoverAndStamps();
    testRound2SeqlockStoppedScrubDrawerAndFollowDoubleClick();
    testRound2NarrowCardImageBombAndOnboardingPolish();
    testDirective3StickyBackupForTrackCardAndNotes();
    testDirective3SixBugFixesHardening();
    testSixStylesAndFontScale();
    testSkinOrthogonalityAndThemeOverlay();
    testV373IterationRequirements();

    if (dumpDir != juce::File())
        dumpP05Screenshots (dumpDir);
    if (galleryDir != juce::File())
        dumpTrackCardStylesGallery (galleryDir, sampleCoverFile);

    y2k::media::SystemMediaService::getInstance().Shutdown();

    if (gFailures > 0)
    {
        std::cerr << "\nTRACK_CARD_P05_TEST_FAILED count=" << gFailures << "\n";
        return 1;
    }

    std::cout << "\nTRACK_CARD_P05_TEST_OK\n";
    return 0;
}
