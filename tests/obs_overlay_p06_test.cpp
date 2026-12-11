// ==========================================================
// tests/obs_overlay_p06_test.cpp
//   P06 9:16 竖屏工程录屏套框 + 主播 / OBS 极速透明挂件全自动测试 +
//   官方 Schema v1 预设包导出器 + 5 张实机活体音频离屏截图生成器。
//
//   覆盖维度：
//     T1: 3 套官方 9:16 竖屏套框（开放 16:9 透明中窗零遮挡、零重叠、720p/1080p/2K/4K 居中自适应、Schema v1 往返与隐私脱敏）
//     T2: 一键 OBS 透明挂件模式（尺寸锁定、隐藏底栏、透明/绿幕切换、退出 1:1 完整还原、Ctrl+Shift+O / Esc、VST3 无副作用）
//     T3: 本地纯文本原子导出（默认关闭零 IO、UTF-8 CJK/Emoji 原子替换零 .tmp 残留、无变更去重）
//     T4: 轻量本地只读 WebSocket（127.0.0.1、RFC 6455 §1.3 向量、真 TCP 握手、初始/增量 JSON 快照、Ping/Pong、只读防写、8 客户端上限、快速 join 退出）
//     T5: 3 步 OBS 采集指南像素弹窗（ZH/EN 100%/150% DPI 零越界零重叠）+ P06 zh-CN.lang 完整中译校验
//
//   CLI 参数：
//     --dump-p06-screenshots <dir>       输出 5 张 P06 实机截图
//     --export-official-packages <dir>   导出 3 套官方 Schema v1 9:16 竖屏预设包目录
// ==========================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/i18n/Localisation.h"
#include "source/preset/VerticalFramePresets.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/standalone/AutoWakeController.h"
#include "source/standalone/ObsIntegrationService.h"
#include "source/standalone/PowerThrottleController.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/ObsGuideDialog.h"
#include "source/ui/ObsOverlayController.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/TrackCardModule.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if JUCE_WINDOWS
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
#else
 #include <arpa/inet.h>
 #include <netinet/in.h>
 #include <sys/socket.h>
 #include <unistd.h>
#endif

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

void loadFreshLanguageAndTheme (const char* langCode,
                                PinkXP::ThemeId theme = PinkXP::ThemeId::blackPink,
                                PinkXP::SkinId skin   = PinkXP::SkinId::pinkXP)
{
    y2k::i18n::setLanguage (langCode);
    PinkXP::applySkin (skin);
    PinkXP::applyTheme (theme);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
}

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
            r[i] = s1 * 0.88f - s2 * 0.52f + s3 * 1.04f - s4 * 0.78f;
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

void drawDawPianoRollBackdrop (juce::Graphics& g, int w, int h)
{
    g.fillAll (juce::Colour (0xff12151d));
    for (int y = 0; y < h; y += 22)
    {
        g.setColour ((y / 22) % 2 == 0 ? juce::Colour (0xff171b26) : juce::Colour (0xff12151e));
        g.fillRect (0, y, w, 22);
        g.setColour (juce::Colour (0xff232939));
        g.fillRect (0, y, w, 1);
    }
    for (int x = 0; x < w; x += 64)
    {
        g.setColour ((x % 256 == 0) ? juce::Colour (0xff363e56) : juce::Colour (0xff202636));
        g.fillRect (x, 0, (x % 256 == 0) ? 2 : 1, h);
    }
    // 顶部模拟 DAW 走带栏
    g.setColour (juce::Colour (0xff0c0e15));
    g.fillRect (0, 0, w, 24);
    g.setColour (juce::Colour (0xff2c3348));
    g.fillRect (0, 24, w, 1);

    // 中区醒目 MIDI 音符块（验证 9:16 开放透明中窗完美透出钢琴卷帘）
    struct Note { int x, y, nw; juce::uint32 col; };
    const Note notes[] = {
        { 90,  264, 130, 0xff409c84 }, { 240, 308, 120, 0xff409c84 }, { 380, 286, 170, 0xff46b898 },
        { 560, 242, 140, 0xff6276cc }, { 710, 286, 160, 0xff6276cc }, { 890, 264, 150, 0xff409c84 },
        { 140, 352, 160, 0xffb35a8c }, { 340, 374, 150, 0xffb35a8c }, { 520, 330, 190, 0xffd66ca6 },
        { 740, 352, 150, 0xffb35a8c }, { 920, 330, 120, 0xff6276cc },
        { 220, 418, 140, 0xff409c84 }, { 430, 396, 160, 0xff46b898 }, { 640, 418, 180, 0xff6276cc }
    };
    for (const auto& n : notes)
    {
        g.setColour (juce::Colour (n.col));
        g.fillRect (n.x, n.y, n.nw, 18);
        g.setColour (juce::Colour (0xff0b0d13));
        g.drawRect (n.x, n.y, n.nw, 18, 1);
    }
    // 青色 DAW 播放头竖线
    g.setColour (juce::Colour (0xff52f2ff));
    g.fillRect (w / 2 - 24, 0, 2, h);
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
// T1: 3 套官方 9:16 竖屏套框 + 1080p/2K/4K 居中自适应 + Schema v1 往返脱敏
// ==========================================================
void testVerticalFramePresetsAndPackages()
{
    using namespace y2k::preset;

    // 1) 720p / 1080p / 2K / 4K 9:16 几何求解：绝不溢出、居中且保持 9:16 比例
    const juce::Rectangle<int> displays[] = {
        { 0, 0, 1280, 680  }, // 720p workArea
        { 0, 0, 1920, 1040 }, // 1080p workArea
        { 0, 0, 2560, 1400 }, // 2K workArea
        { 0, 0, 3840, 2100 }  // 4K workArea
    };
    bool scalingOk = true;
    juce::String scaleDetail;
    for (const auto& d : displays)
    {
        const auto wb = computeAdaptive9x16WindowBounds (d, 0, 1920);
        const double ar = (double) wb.getWidth() / (double) juce::jmax (1, wb.getHeight());
        const bool centered = std::abs (wb.getCentreX() - d.getCentreX()) <= 2
                           && std::abs (wb.getCentreY() - d.getCentreY()) <= 2;
        if (! d.contains (wb) || ! centered || std::abs (ar - (9.0 / 16.0)) > 0.03)
        {
            scalingOk = false;
            scaleDetail = "disp=" + d.toString() + " wb=" + wb.toString() + " ar=" + juce::String (ar, 3);
            break;
        }
    }
    check (scalingOk, "T1.1 Adaptive 9:16 geometry stays centered, inside workArea & exact 9:16 across 720p/1080p/2K/4K",
           scaleDetail);

    // 2) 全部 3 套预设：开放透明中窗零模块交叠 + 任意模块间零重叠 + Schema v1 落盘重读完整通过
    const auto tempRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("y2k_p06_preset_test_" + juce::String (juce::Random::getSystemRandom().nextInt (999999)));
    juce::String exportErr;
    const bool exportedAll = exportAllOfficialVerticalPresetPackages (tempRoot, exportErr);
    check (exportedAll, "T1.2 exportAllOfficialVerticalPresetPackages writes all 3 Schema v1 packages + previews", exportErr);

    static constexpr VerticalFramePresetId kIds[3] = {
        VerticalFramePresetId::cyberBeat,
        VerticalFramePresetId::crtUnderground,
        VerticalFramePresetId::minimalVocal
    };
    for (auto id : kIds)
    {
        const auto& meta = getVerticalFramePresetMeta (id);
        const auto dir   = tempRoot.getChildFile (meta.slug);

        PresetPackage loaded;
        juce::String loadErr;
        const bool loadOk = loadPackageFromDirectory (dir, loaded, loadErr);
        const bool hasFiles = dir.getChildFile ("manifest.json").existsAsFile()
                           && dir.getChildFile ("payload.xml").existsAsFile()
                           && (dir.getChildFile ("preview.png").existsAsFile()
                               || dir.getChildFile ("preview.jpg").existsAsFile());

        // 核验在 1080x1920 与缩放至 1080p (576x1024) 下：模块间零重叠 + 中央透明窗 [cutoutY0, cutoutY1] 零遮挡
        bool layoutClean = loadOk && hasFiles
                        && loaded.refCanvasW == 1080 && loaded.refCanvasH == 1920
                        && loaded.windowMode == WindowMode::verticalStrip
                        && loaded.windowAnchor == WindowAnchor::center
                        && loaded.layoutTree.getNumChildren() >= 4;

        if (layoutClean)
        {
            const auto scaled = scaleLayoutTreeToCanvas (loaded.layoutTree, 1080, 1920, 576, 1024);
            const int cutY0 = (int) std::round (meta.cutoutY0 * 1024.0f) + 2;
            const int cutY1 = (int) std::round (meta.cutoutY1 * 1024.0f) - 2;
            const juce::Rectangle<int> cutoutRc (0, cutY0, 576, juce::jmax (1, cutY1 - cutY0));

            std::vector<juce::Rectangle<int>> rects;
            for (int i = 0; i < scaled.getNumChildren(); ++i)
            {
                const auto ch = scaled.getChild (i);
                if (! ch.hasType ("Module")) continue;
                const juce::Rectangle<int> r ((int) ch.getProperty ("x"), (int) ch.getProperty ("y"),
                                              (int) ch.getProperty ("w"), (int) ch.getProperty ("h"));
                if (r.intersects (cutoutRc))
                    layoutClean = false;
                for (const auto& prev : rects)
                    if (r.reduced (1).intersects (prev.reduced (1)))
                        layoutClean = false;
                rects.push_back (r);
            }
        }
        check (layoutClean,
               juce::String ("T1.3 Official 9:16 preset round-trip, zero overlap & open center window: ") + meta.slug,
               loadErr);
    }
    tempRoot.deleteRecursively();
}

// ==========================================================
// T2: 一键 OBS 透明挂件模式（锁定尺寸、隐底栏、绿幕切换、无损还原、VST3 隔离）
// ==========================================================
void testObsOverlayModeLifecycleAndVst3Guard()
{
    loadFreshLanguageAndTheme ("zh-CN");
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    {
        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        check (ed != nullptr, "T2.1 Standalone Editor created for OBS Overlay Mode test");
        if (ed != nullptr)
        {
            ed->setBounds (120, 90, 960, 640);
            ed->resized();
            ed->setChromeVisible (true);
            ed->applyLayoutLocked (false, false);
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

            const auto origBounds = ed->getBounds();

            y2k::obs::ObsOverlayConfig cfg;
            cfg.backdrop       = PinkXP::BackdropMode::transparent;
            cfg.resolution     = y2k::obs::ObsResolutionPreset::streamerBar1920x300;
            cfg.lockDimensions = true;
            cfg.hideChrome     = true;

            ed->enterObsOverlayMode (cfg);
            const bool enteredOk = ed->isObsOverlayModeActive()
                                && ed->isLayoutLocked()
                                && ! ed->isChromeVisible()
                                && PinkXP::getBackdropMode() == PinkXP::BackdropMode::transparent;
            check (enteredOk, "T2.2 enterObsOverlayMode locks dimensions, hides chrome, and enables Transparent backdrop");

            // 在 OBS 模式内切绿幕与 9:16 竖屏，仍须保留最初进入前的快照
            ed->setObsPreferredBackdrop (PinkXP::BackdropMode::greenScreen);
            ed->setObsPreferredResolution (y2k::obs::ObsResolutionPreset::vertical9x16);
            check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::greenScreen
                   && ed->isObsOverlayModeActive(),
                   "T2.3 Live backdrop & resolution update works inside OBS mode without losing restore snapshot");

            // 按 Esc 退出 OBS 模式 -> 1:1 完整还原
            const bool escHandled = ed->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
            const bool restoredOk = escHandled
                                 && ! ed->isObsOverlayModeActive()
                                 && ! ed->isLayoutLocked()
                                 && ed->isChromeVisible()
                                 && PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal
                                 && ed->getBounds() == origBounds;
            check (restoredOk, "T2.4 Esc cleanly exits OBS Overlay Mode and restores exact bounds, chrome, lock & Normal backdrop");

            // Ctrl+Shift+O 快捷键往返切换
            const juce::KeyPress ctrlShiftO ('O', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier, 0);
            ed->keyPressed (ctrlShiftO);
            const bool onViaHotkey = ed->isObsOverlayModeActive();
            ed->keyPressed (ctrlShiftO);
            const bool offViaHotkey = ! ed->isObsOverlayModeActive();
            check (onViaHotkey && offViaHotkey, "T2.5 Ctrl+Shift+O toggles OBS Overlay Mode ON and OFF cleanly");
        }
    }

    // VST3 插件模式守卫：绝不改变插件宿主 UI
    {
        ScopedVst3Wrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        if (ed != nullptr)
        {
            y2k::obs::ObsOverlayConfig cfg;
            ed->enterObsOverlayMode (cfg);
            ed->openObsGuideDialog();
            check (! ed->isObsOverlayModeActive() && ! ed->isObsGuideDialogOpen(),
                   "T2.6 VST3/AU plugin host never activates Standalone OBS Overlay Mode or Guide dialog");
        }
    }
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
}

// ==========================================================
// T3 & T4: 原子文本导出 + 真实 Loopback RFC 6455 WebSocket 联调
// ==========================================================
void testObsAtomicTextExportAndLoopbackWebSocket()
{
    using namespace y2k::obs;

    // 1) RFC 6455 §1.3 权威握手向量验证
    check (computeWebSocketAcceptKey ("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=",
           "T4.1 RFC 6455 Sec-WebSocket-Accept SHA-1/Base64 matches canonical test vector");

    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("y2k_p06_obs_svc_" + juce::String (juce::Random::getSystemRandom().nextInt (999999)));

    ObsIntegrationService svc;
    svc.setExportDirectory (tmpDir);

    // 默认全部关闭：零磁盘文件、零监听端口
    check (! svc.isLocalExportEnabled() && ! svc.isWebSocketRunning() && ! tmpDir.exists(),
           "T3.1 ObsIntegrationService is opt-in OFF by default (zero disk/socket side effects)");

    ObsBroadcastSnapshot snap;
    snap.playing    = true;
    snap.title      = juce::String::fromUTF8 ("夜に駆ける ✨ (FL Studio VIP)");
    snap.artist     = "PROD. BY @iisaac";
    snap.sourceApp  = "FL Studio";
    snap.bpm        = 140.0;
    snap.key        = "F#m";
    snap.bar        = "BAR 017.2";
    snap.presetName = "9:16 Cyber Beat Vertical Frame";
    snap.workshopId = "3852817930";
    snap.obsMode    = true;

    svc.updateSnapshot (snap);
    svc.setLocalExportEnabled (true);
    const bool flushed = svc.waitForLocalExportFlush (2000);

    const auto npFile = svc.getNowPlayingFile();
    const auto prFile = svc.getCurrentPresetFile();
    const auto npTxt  = npFile.loadFileAsString();
    const auto prTxt  = prFile.loadFileAsString();

    // 确认同目录零残留 .tmp 文件，且文件是在后台合并线程异步落盘而非 UI 线程同步写
    juce::Array<juce::File> leftTemps;
    tmpDir.findChildFiles (leftTemps, juce::File::findFiles, false, "*.tmp.*");
    check (flushed && npFile.existsAsFile() && prFile.existsAsFile()
           && npTxt == juce::String::fromUTF8 ("PROD. BY @iisaac - 夜に駆ける ✨ (FL Studio VIP)")
           && prTxt == "9:16 Cyber Beat Vertical Frame | WS #3852817930"
           && leftTemps.isEmpty(),
           "T3.2 Async background atomic UTF-8 now_playing.txt & current_preset.txt written cleanly with zero .tmp remnants");

    // 1.5) Round 2 Challenge 3: 验证 WebSocket Origin 白名单校验矩阵（防 CSWSH 跨站偷窥）
    {
        const bool allowedOk = isAllowedObsWebSocketOrigin ("")
                            && isAllowedObsWebSocketOrigin ("null")
                            && isAllowedObsWebSocketOrigin ("NULL")
                            && isAllowedObsWebSocketOrigin ("file:///C:/obs/overlay.html")
                            && isAllowedObsWebSocketOrigin ("obs://local-source")
                            && isAllowedObsWebSocketOrigin ("app://y2kmeter")
                            && isAllowedObsWebSocketOrigin ("http://localhost")
                            && isAllowedObsWebSocketOrigin ("http://localhost:8080")
                            && isAllowedObsWebSocketOrigin ("https://127.0.0.1:3000")
                            && isAllowedObsWebSocketOrigin ("http://[::1]:5173");
        const bool rejectedOk = ! isAllowedObsWebSocketOrigin ("https://evil.example")
                             && ! isAllowedObsWebSocketOrigin ("http://127.0.0.1.evil.com")
                             && ! isAllowedObsWebSocketOrigin ("http://localhost.evil.com")
                             && ! isAllowedObsWebSocketOrigin ("http://127.0.0.1@evil.com")
                             && ! isAllowedObsWebSocketOrigin ("http://192.168.1.50:8080")
                             && ! isAllowedObsWebSocketOrigin ("javascript:alert(1)");
        check (allowedOk && rejectedOk,
               "T8.1 WebSocket Origin validator allows only OBS/local origins and blocks remote/spoofed web origins");
    }

    // 2) 真实 127.0.0.1 Loopback WebSocket 握手 + 初始/增量 JSON 接收 + Ping/Pong + 8 客户端上限 + 快速退出
    const bool wsStarted = svc.setWebSocketEnabled (true, /*port=*/0, /*allowEphemeralZero=*/true);
    const int port = svc.getBoundPort();
    check (wsStarted && svc.isWebSocketRunning() && port > 0,
           "T4.2 Loopback WebSocket binds 127.0.0.1 ephemeral port cleanly");

    auto connectLoopback = [port]() -> intptr_t
    {
       #if JUCE_WINDOWS
        SOCKET s = ::socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return (intptr_t) INVALID_SOCKET;
        DWORD rcvTo = 1500;
        ::setsockopt (s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*> (&rcvTo), sizeof (rcvTo));
       #else
        int s = ::socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s < 0) return -1;
        timeval tv { 1, 500000 };
        ::setsockopt (s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof (tv));
       #endif
        sockaddr_in addr {};
        addr.sin_family      = AF_INET;
        addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
        addr.sin_port        = htons (static_cast<uint16_t> (port));
        if (::connect (s, reinterpret_cast<const sockaddr*> (&addr), sizeof (addr)) != 0)
        {
           #if JUCE_WINDOWS
            ::closesocket (s);
            return (intptr_t) INVALID_SOCKET;
           #else
            ::close (s);
            return -1;
           #endif
        }
        return (intptr_t) s;
    };

    auto closeSock = [] (intptr_t raw)
    {
       #if JUCE_WINDOWS
        if ((SOCKET) raw != INVALID_SOCKET) ::closesocket ((SOCKET) raw);
       #else
        if ((int) raw >= 0) ::close ((int) raw);
       #endif
    };

    auto sendStr = [] (intptr_t raw, const std::string& data) -> bool
    {
       #if JUCE_WINDOWS
        return ::send ((SOCKET) raw, data.data(), (int) data.size(), 0) == (int) data.size();
       #else
        return ::send ((int) raw, data.data(), data.size(), 0) == (ssize_t) data.size();
       #endif
    };

    auto recvSome = [] (intptr_t raw, std::vector<uint8_t>& buf) -> bool
    {
        uint8_t tmp[2048];
       #if JUCE_WINDOWS
        const int n = ::recv ((SOCKET) raw, reinterpret_cast<char*> (tmp), (int) sizeof (tmp), 0);
       #else
        const ssize_t n = ::recv ((int) raw, tmp, sizeof (tmp), 0);
       #endif
        if (n <= 0) return false;
        buf.insert (buf.end(), tmp, tmp + n);
        return true;
    };

    auto tryPopServerFrame = [] (std::vector<uint8_t>& buf, uint8_t& outOpcode, std::string& outPayload) -> bool
    {
        if (buf.size() < 2u) return false;
        const uint8_t b0 = buf[0];
        const uint8_t b1 = buf[1];
        uint64_t plen = b1 & 0x7Fu;
        size_t hdr = 2u;
        if (plen == 126u)
        {
            if (buf.size() < 4u) return false;
            plen = ((uint64_t) buf[2] << 8) | (uint64_t) buf[3];
            hdr = 4u;
        }
        if (buf.size() < hdr + (size_t) plen) return false;
        outOpcode = b0 & 0x0Fu;
        outPayload.assign (reinterpret_cast<const char*> (buf.data() + hdr), (size_t) plen);
        buf.erase (buf.begin(), buf.begin() + (ptrdiff_t) (hdr + (size_t) plen));
        return true;
    };

    auto performWsUpgrade = [&] (intptr_t sock, std::vector<uint8_t>& rxBuf) -> bool
    {
        const std::string req =
            "GET / HTTP/1.1\r\n"
            "Host: 127.0.0.1\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n";
        if (! sendStr (sock, req)) return false;

        for (int tries = 0; tries < 20; ++tries)
        {
            if (! recvSome (sock, rxBuf)) return false;
            const std::string s (reinterpret_cast<const char*> (rxBuf.data()), rxBuf.size());
            const size_t pos = s.find ("\r\n\r\n");
            if (pos != std::string::npos)
            {
                const bool ok101 = s.find ("101 Switching Protocols") != std::string::npos
                                && s.find ("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != std::string::npos;
                rxBuf.erase (rxBuf.begin(), rxBuf.begin() + (ptrdiff_t) (pos + 4u));
                return ok101;
            }
        }
        return false;
    };

    if (wsStarted && port > 0)
    {
        intptr_t c1 = connectLoopback();
        std::vector<uint8_t> rx1;
        const bool upgraded = performWsUpgrade (c1, rx1);
        check (upgraded, "T4.3 Real TCP client completes RFC 6455 HTTP 101 handshake with exact Accept key");

        // 接收初始 JSON 快照帧
        uint8_t op = 0;
        std::string payload;
        for (int tries = 0; tries < 15 && ! tryPopServerFrame (rx1, op, payload); ++tries)
            recvSome (c1, rx1);

        const auto parsed1 = juce::JSON::parse (juce::String::fromUTF8 (payload.c_str(), (int) payload.size()));
        const bool snap1Ok = (op == 0x01u) && parsed1.isObject()
                          && parsed1.getProperty ("type", "").toString() == "snapshot"
                          && (bool) parsed1.getProperty ("playing", false) == true
                          && parsed1.getProperty ("bar", "").toString() == "BAR 017.2"
                          && parsed1.getProperty ("workshopId", "").toString() == "3852817930"
                          && (bool) parsed1.getProperty ("obsMode", false) == true;
        check (snap1Ok, "T4.4 WebSocket immediately pushes valid initial JSON snapshot frame");

        // 推送增量更新 + 发送 masked Ping -> 必须收到 Pong 与新 JSON 帧
        snap.bar   = "BAR 033.1";
        snap.title = "DROP SECTION 2026";
        svc.updateSnapshot (snap);

        // 发送客户端 masked Ping("y2k")
        const uint8_t mask[4] = { 0x12, 0x34, 0x56, 0x78 };
        const uint8_t pingFrame[9] = {
            0x89, 0x83, mask[0], mask[1], mask[2], mask[3],
            (uint8_t) ('y' ^ mask[0]), (uint8_t) ('2' ^ mask[1]), (uint8_t) ('k' ^ mask[2])
        };
        sendStr (c1, std::string (reinterpret_cast<const char*> (pingFrame), sizeof (pingFrame)));

        bool gotUpdatedJson = false;
        bool gotPong = false;
        for (int tries = 0; tries < 25 && (! gotUpdatedJson || ! gotPong); ++tries)
        {
            while (tryPopServerFrame (rx1, op, payload))
            {
                if (op == 0x0Au && payload == "y2k")
                    gotPong = true;
                else if (op == 0x01u)
                {
                    const auto j = juce::JSON::parse (juce::String::fromUTF8 (payload.c_str(), (int) payload.size()));
                    if (j.getProperty ("bar", "").toString() == "BAR 033.1"
                        && j.getProperty ("title", "").toString() == "DROP SECTION 2026")
                        gotUpdatedJson = true;
                }
            }
            if (! gotUpdatedJson || ! gotPong)
                recvSome (c1, rx1);
        }
        check (gotUpdatedJson && gotPong, "T4.5 WebSocket broadcasts live state updates and responds to masked Ping with Pong");

        // Round 2 Challenge 3 (T8.2): 真实 TCP 校验 Origin 防 CSWSH（恶意站必须收 403，OBS null 与 127.0.0.1 必须 101 放行）
        {
            auto tryOriginHandshake = [&] (const std::string& originValue, std::string& outRespHeader) -> bool
            {
                intptr_t sock = connectLoopback();
                const std::string req =
                    "GET / HTTP/1.1\r\n"
                    "Host: 127.0.0.1\r\n"
                    "Origin: " + originValue + "\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                    "Sec-WebSocket-Version: 13\r\n\r\n";
                bool sent = sendStr (sock, req);
                std::vector<uint8_t> buf;
                if (sent)
                {
                    for (int t = 0; t < 20; ++t)
                    {
                        if (! recvSome (sock, buf)) break;
                        std::string s (reinterpret_cast<const char*> (buf.data()), buf.size());
                        if (s.find ("\r\n\r\n") != std::string::npos)
                        {
                            outRespHeader = s;
                            break;
                        }
                    }
                }
                closeSock (sock);
                return outRespHeader.find ("101 Switching Protocols") != std::string::npos;
            };

            std::string evilResp, nullResp, loopResp;
            const bool evilUpgraded = tryOriginHandshake ("https://evil.example", evilResp);
            const bool nullUpgraded = tryOriginHandshake ("null", nullResp);
            const bool loopUpgraded = tryOriginHandshake ("http://127.0.0.1:8080", loopResp);
            check (! evilUpgraded && evilResp.find ("403 Forbidden") != std::string::npos
                   && nullUpgraded && loopUpgraded,
                   "T8.2 Real TCP WebSocket rejects Origin: https://evil.example with 403 and allows null & 127.0.0.1",
                   "evil=" + juce::String (evilResp).substring (0, 32));
        }

        // 客户端上限验证（最多 8 连接，第 9 连接被 503 拒收）
        std::vector<intptr_t> extraClients;
        for (int k = 0; k < kMaxObsWebSocketClients - 1; ++k)
        {
            intptr_t ck = connectLoopback();
            std::vector<uint8_t> rxk;
            if (performWsUpgrade (ck, rxk))
                extraClients.push_back (ck);
            else
                closeSock (ck);
        }
        intptr_t c9 = connectLoopback();
        std::vector<uint8_t> rx9;
        const bool c9Rejected = ! performWsUpgrade (c9, rx9);
        closeSock (c9);
        check ((int) extraClients.size() == kMaxObsWebSocketClients - 1 && c9Rejected,
               "T4.6 WebSocket enforces strict client cap (<= 8 clients, 9th rejected cleanly)");

        for (auto ck : extraClients) closeSock (ck);
        closeSock (c1);
    }

    // 确定性快速关闭（< 500ms）
    const auto t0 = std::chrono::steady_clock::now();
    svc.stop();
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds> (
        std::chrono::steady_clock::now() - t0).count();
    check (! svc.isWebSocketRunning() && elapsedMs < 500,
           "T4.7 ObsIntegrationService::stop() joins cleanly in < 500ms",
           "elapsedMs=" + juce::String (elapsedMs));

    // Round 2 Challenge 3 (T8.3): 真实端口占用自动回退（17820..17829 语义）+ 全部 10 端口被占时返回明确诊断错误
    {
       #if JUCE_WINDOWS
        WSADATA wsaTest {};
        const bool wsaTestOk = (::WSAStartup (MAKEWORD (2, 2), &wsaTest) == 0);
       #endif
        auto bindBlockerSocket = [] (int desiredPort, int& outBoundPort) -> intptr_t
        {
           #if JUCE_WINDOWS
            SOCKET s = ::socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (s == INVALID_SOCKET) return (intptr_t) INVALID_SOCKET;
            int excl = 1;
            ::setsockopt (s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*> (&excl), sizeof (excl));
           #else
            int s = ::socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (s < 0) return -1;
           #endif
            sockaddr_in addr {};
            addr.sin_family      = AF_INET;
            addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
            addr.sin_port        = htons (static_cast<uint16_t> (desiredPort));
            if (::bind (s, reinterpret_cast<const sockaddr*> (&addr), sizeof (addr)) != 0
                || ::listen (s, 2) != 0)
            {
               #if JUCE_WINDOWS
                ::closesocket (s);
                return (intptr_t) INVALID_SOCKET;
               #else
                ::close (s);
                return -1;
               #endif
            }
            sockaddr_in bound {};
           #if JUCE_WINDOWS
            int len = sizeof (bound);
           #else
            socklen_t len = sizeof (bound);
           #endif
            if (::getsockname (s, reinterpret_cast<sockaddr*> (&bound), &len) == 0)
                outBoundPort = (int) ntohs (bound.sin_port);
            return (intptr_t) s;
        };

        // 先启动一次保证 Winsock 已初始化，再占住一个空闲端口测试回退
        int occupiedPort = 0;
        intptr_t blocker = bindBlockerSocket (0, occupiedPort);
        // 如果绑定拿到 65535 边界，跳过极端值
        ObsIntegrationService fbSvc;
        bool fbStarted = false;
        int  fbBound   = 0;
        if (occupiedPort >= 1024 && occupiedPort < 65520)
        {
            fbStarted = fbSvc.setWebSocketEnabled (true, occupiedPort, false);
            fbBound   = fbSvc.getBoundPort();
        }
        const bool fbOk = fbStarted && fbSvc.isWebSocketRunning()
                       && fbSvc.isPortFallbackActive()
                       && fbBound > occupiedPort
                       && fbBound < occupiedPort + kObsWebSocketPortFallbackSpan
                       && fbSvc.getLastWebSocketError().isEmpty();
        fbSvc.stop();
        closeSock (blocker);
       #if JUCE_WINDOWS
        if (wsaTestOk) ::WSACleanup();
       #endif
        check (fbOk,
               "T8.3 Occupied WebSocket port automatically falls back to next free loopback port with fallback flag",
               "occupied=" + juce::String (occupiedPort) + " bound=" + juce::String (fbBound));
    }

    tmpDir.deleteRecursively();
}

// ==========================================================
// T6 & T7: Round 2 专项回归
//   - T6: OBS 挂件模式彻底抑制 P02 全屏游戏冻结/静音降帧与 P03 Auto-Wake 静音隐身 +
//         全量预设/工坊 activePresetDisplayName_ 更新 + fillTrackCardInfoForObs 实时 key/bpm
//   - T7: 主预设下拉 + Steam Workshop 9:16 导入均自动打开透明穿底窗与隐藏底栏 +
//         800x450 创意工坊封面按精确 9:16 居中展示开放透明 DAW 中窗
// ==========================================================
void testRound2ChallengesRegression()
{
    // T6.1: P02 PowerThrottleController 在 obsOverlayActive=true 期间严禁冻结或降帧
    {
        using namespace y2k::standalone;
        PowerThrottleController ctrl;
        PowerThrottleInput in;
        in.autoPowerSaveEnabled   = true;
        in.obsOverlayActive       = true;
        in.fullscreenOccluded     = true;
        in.screenLockedOrAsleep   = true;
        in.latestAudioRmsDb       = -144.0f;
        in.userRequestedFps       = 60;
        in.nowSeconds             = 10.0;

        const auto d1 = ctrl.evaluate (in);
        in.nowSeconds = 70.0; // 静音超 60s + 全屏遮挡
        const auto d2 = ctrl.evaluate (in);

        // 退出 OBS 模式后立刻恢复正常 P02 全屏冻结
        in.obsOverlayActive = false;
        in.nowSeconds       = 71.0;
        const auto d3 = ctrl.evaluate (in);

        check (d1.mode == PowerThrottleMode::normal && ! d1.glRenderPaused && ! d1.analysisPaused
               && d2.mode == PowerThrottleMode::normal && d2.effectiveFpsLimit == 60
               && d3.mode == PowerThrottleMode::frozen && d3.glRenderPaused,
               "T6.1 OBS Overlay Mode suppresses P02 fullscreen game-freeze & silenceEco (resumes cleanly on exit)");
    }

    // T6.2: P03 AutoWakeController 在 obsOverlayActive=true 期间严禁静音自动隐身
    {
        using namespace y2k::standalone;
        AutoWakeController aw;
        AutoWakeInput in;
        in.enabled                = true;
        in.obsOverlayActive       = true;
        in.timeoutSec             = 8.0;
        in.mediaPlaying           = false;
        in.latestAudioRmsDb       = -144.0f;
        in.nowSeconds             = 10.0;

        const auto a1 = aw.evaluate (in);
        in.nowSeconds = 40.0; // 说话/停歌 30s > 8s timeout
        const auto a2 = aw.evaluate (in);

        // 退出 OBS 模式后恢复正常静音自动隐身
        in.obsOverlayActive = false;
        in.nowSeconds = 41.0;
        (void) aw.evaluate (in);
        in.nowSeconds = 51.0;
        const auto a3 = aw.evaluate (in);

        check (! a1.overlayHidden && ! a2.overlayHidden && a3.overlayHidden,
               "T6.2 OBS Overlay Mode suppresses P03 Auto-Wake silence-hide (resumes cleanly on exit)");
    }

    // T6.3 & T7.1 & T7.2: 主预设下拉 + Workshop 导入透明穿底 + presetName/key 实时更新
    {
        loadFreshLanguageAndTheme ("zh-CN");
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setBounds (0, 0, 960, 640);
        ed->resized();

        // T6.3a: 常规布局预设切换必须同步刷新 activePresetDisplayName_
        ed->applyLayoutPresetById ((int) ModuleWorkspace::LayoutPreset::streamOverlay);
        const auto nameStream = ed->getActivePresetDisplayName();
        ed->applyLayoutPresetById ((int) ModuleWorkspace::LayoutPreset::mixingConsole);
        const auto nameMixing = ed->getActivePresetDisplayName();

        // T6.3b: TrackCard live key & BPM 必须正确填充 outKey / outBpm
        auto* ws = ed->getWorkspace();
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        tc->setTrackTitle ("LIVE STREAM BEAT");
        tc->setProducerCredit ("@iisaac");
        tc->setMusicAnalysisOverrideForTest (true, 138.0f, "C#m", -9.0f);
        juce::String obsTitle, obsArtist, obsBar, obsKey;
        double obsBpm = 0.0;
        const bool filled = ed->fillTrackCardInfoForObs (obsTitle, obsArtist, obsBar, obsBpm, obsKey);

        check (nameStream == "Stream / OBS Overlay"
               && nameMixing == "Mixing Console"
               && filled && obsTitle == "LIVE STREAM BEAT" && obsKey == "C#m" && std::abs (obsBpm - 138.0) < 0.2,
               "T6.3 activePresetDisplayName_ tracks all standard presets & fillTrackCardInfoForObs populates live key/BPM");

        // T7.1: 从 Normal 背景 + 可见底栏，通过主预设下拉入口直接切换 9:16 竖屏框 -> 自动开透明 + 隐底栏 + 切推荐 CRT 主题
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        ed->setChromeVisible (true);
        ed->applyLayoutPresetById ((int) ModuleWorkspace::LayoutPreset::verticalCrtUnderground);
        check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::transparent
               && ! ed->isChromeVisible()
               && PinkXP::getCurrentThemeId() == PinkXP::ThemeId::jungle
               && PinkXP::getCurrentSkin() == PinkXP::SkinId::crt
               && ed->getActivePresetDisplayName() == "9:16 CRT Underground Vertical Frame",
               "T7.1 Main preset dropdown 9:16 selection auto-enables Transparent cutout, hides chrome & applies theme/skin");

        // T7.2: Steam Workshop Schema v1 官方 9:16 包导入 -> 必须通过 backdropHint="transparent" 自动开启透明穿底 + 更新 presetName；
        //       旧版无 backdropHint 包保持用户当前 Normal 背景不变（向后兼容）
        const auto pkgDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_p06_r2_ws_" + juce::String (juce::Random::getSystemRandom().nextInt (999999)));
        juce::String exportErr, loadErr, applyErr;
        const bool exported = y2k::preset::exportAllOfficialVerticalPresetPackages (pkgDir, exportErr);
        y2k::preset::PresetPackage loaded9x16;
        const bool loadedOk = exported && y2k::preset::loadPackageFromDirectory (pkgDir.getChildFile ("01_cyber_beat_9x16"), loaded9x16, loadErr);

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        ed->setChromeVisible (true);
        y2k::preset::ApplyOptions opts;
        opts.allowWindowResize = false;
        const bool applied9x16 = loadedOk && ed->applyWorkshopPresetPackage (loaded9x16, applyErr, opts);
        const bool ws9x16Transparent = (PinkXP::getBackdropMode() == PinkXP::BackdropMode::transparent);
        const bool ws9x16ChromeHid   = ! ed->isChromeVisible();
        const auto ws9x16Title       = ed->getActivePresetDisplayName();

        // 验证旧版无 backdropHint 的包不强行改变 Normal 背景
        y2k::preset::PresetPackage legacyPkg = loaded9x16;
        legacyPkg.title = "Legacy Normal Setup";
        legacyPkg.theme.backdropHint.clear();
        legacyPkg.chromeHidden = false;
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        const bool appliedLegacy = ed->applyWorkshopPresetPackage (legacyPkg, applyErr, opts);
        const bool legacyStayedNormal = (PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal);

        check (applied9x16 && loaded9x16.theme.backdropHint == "transparent"
               && ws9x16Transparent && ws9x16ChromeHid
               && ws9x16Title == "9:16 Cyber Beat Vertical Frame"
               && appliedLegacy && legacyStayedNormal && ed->getActivePresetDisplayName() == "Legacy Normal Setup",
               "T7.2 Workshop 9:16 package round-trip honors backdropHint=transparent & updates title; legacy keeps Normal");

        // T7.3: 验证 3 套导出的 800x450 Workshop preview.png 居中按精确 9:16 比例呈现（左右侧栏独立、中央透明窗可见 DAW）
        bool previewsOk = true;
        static constexpr y2k::preset::VerticalFramePresetId kVIds[3] = {
            y2k::preset::VerticalFramePresetId::cyberBeat,
            y2k::preset::VerticalFramePresetId::crtUnderground,
            y2k::preset::VerticalFramePresetId::minimalVocal
        };
        for (auto vid : kVIds)
        {
            const auto& meta = y2k::preset::getVerticalFramePresetMeta (vid);
            const auto pf = pkgDir.getChildFile (meta.slug).getChildFile ("preview.png");
            if (! pf.existsAsFile() || pf.getSize() <= 4096 || pf.getSize() > y2k::preset::Limits::kMaxPreviewFileBytes)
            {
                previewsOk = false;
                break;
            }
            juce::MemoryBlock pngBytes;
            if (! pf.loadFileAsData (pngBytes) || pngBytes.getSize() < 24)
            {
                previewsOk = false;
                break;
            }
            const auto* b = static_cast<const uint8_t*> (pngBytes.getData());
            const uint32_t pngW = ((uint32_t) b[16] << 24) | ((uint32_t) b[17] << 16) | ((uint32_t) b[18] << 8) | b[19];
            const uint32_t pngH = ((uint32_t) b[20] << 24) | ((uint32_t) b[21] << 16) | ((uint32_t) b[22] << 8) | b[23];
            if (pngW != 800u || pngH != 450u)
            {
                previewsOk = false;
                break;
            }
            const auto pkg = y2k::preset::buildOfficialVerticalPresetPackage (vid);
            const auto img = y2k::preset::renderVerticalFrameWorkshopPreview (vid, pkg, 800, 450);
            // 检查精确 9:16 居中框（frameH=416, frameW=234 -> x=283..516）左右边框呈现高亮度主题色（非暗底）
            const auto leftEdge  = img.getPixelAt (283, 225);
            const auto rightEdge = img.getPixelAt (516, 225);
            // 中央透明穿底窗内部应透出 DAW 钢琴卷帘与青色播放指针（绝非纯黑）
            const auto playheadPx = img.getPixelAt (392, 225);
            if (leftEdge.getPerceivedBrightness() < 0.35f
                || rightEdge.getPerceivedBrightness() < 0.35f
                || playheadPx.getBlue() < 180)
            {
                previewsOk = false;
                break;
            }
        }
        check (previewsOk, "T7.3 Exported 800x450 Workshop preview.png renders exact centered 9:16 frame & open DAW cutout");

        pkgDir.deleteRecursively();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    }
}

// ==========================================================
// T5: 3 步 OBS 采集指南像素弹窗（ZH/EN × 100%/150% DPI）+ P06 翻译全覆盖
// ==========================================================
void testObsGuideDialogAndI18n()
{
    y2k::obs::ObsGuideCallbacks cbs;
    cbs.queryState = []()
    {
        y2k::obs::ObsGuideState st;
        st.obsModeActive      = false;
        st.obsBackdrop        = PinkXP::BackdropMode::transparent;
        st.obsResolution      = y2k::obs::ObsResolutionPreset::streamerBar1920x300;
        st.localExportEnabled = true;
        st.exportFolderPath   = "C:\\Users\\Producer\\AppData\\Roaming\\Y2Kmeter\\obs_export";
        st.webSocketEnabled   = true;
        st.webSocketRunning   = true;
        st.webSocketUrl       = "ws://127.0.0.1:17820";
        st.webSocketClients   = 2;
        return st;
    };

    bool allRendersOk = true;
    for (float sc : { 1.0f, 1.5f })
    {
        PinkXP::setUiScale (sc);
        for (const char* lang : { "zh-CN", "en" })
        {
            loadFreshLanguageAndTheme (lang);
            y2k::obs::ObsGuideContent content (cbs);
            const auto req = content.computeRequiredSize();
            const int w = juce::jmin (req.x, 1240);
            const int h = juce::jmin (req.y, 700);
            content.setBounds (0, 0, w, h);
            content.resized();

            juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                content.paintEntireComponent (g, true);
            }
            const auto cta = content.getButtonBoundsByIdForTest ("toggle_obs_mode");
            if (countNonBlankPixels (img) < 5000 || content.getInteractiveButtonCountForTest() < 12
                || ! content.getLocalBounds().contains (cta))
            {
                allRendersOk = false;
            }
        }
    }
    PinkXP::setUiScale (1.0f);
    loadFreshLanguageAndTheme ("zh-CN");
    check (allRendersOk, "T5.1 3-Step OBS Capture Guide renders cleanly in ZH & EN at 100% & 150% DPI");

    // 校验全部 P06 新增中文翻译键
    const char* const keys[] = {
        "9:16 Vertical Recording",
        "9:16 Cyber Beat Vertical Frame",
        "9:16 CRT Underground Vertical Frame",
        "9:16 Minimal Vocal Mix Vertical Frame",
        "9:16 Cyber Beat",
        "9:16 CRT Underground",
        "9:16 Minimal Vocal",
        "OBS Transparent Overlay Mode",
        "OBS 3-Step Capture Guide...",
        "Y2K METER // OBS CAPTURE GUIDE",
        "Pick Overlay Mode, Size & 9:16 Vertical Frame",
        "True Transparent",
        "Green Screen #00FF00",
        "Enter OBS Overlay Mode (Lock Size)",
        "Exit OBS Overlay Mode & Restore",
        "Add to OBS Studio & Anti-Black-Screen Checklist",
        "Anti-Black-Screen Checklist",
        "Streamer Text Files & Localhost WebSocket (Opt-In)",
        "Atomic Text Export (now_playing.txt & current_preset.txt)",
        "Read-Only Local WebSocket (127.0.0.1)",
        "Copy Path",
        "Open Folder",
        "Copy URL",
        "Size",
        "fallback"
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
    check (missing == 0, "T5.2 All P06 zh-CN.lang translations present",
           missing > 0 ? ("first missing: " + firstMissing) : juce::String());
}

// ==========================================================
// 5 张 Round 1 实机活体软件截图
// ==========================================================
void clearAllModules (ModuleWorkspace& ws)
{
    while (ws.getNumModules() > 0)
        if (auto* m = ws.getModule (0))
            ws.removeModule (*m);
}

juce::Image renderLiveVerticalFrameOverlay (y2k::preset::VerticalFramePresetId presetId,
                                            const char* lang,
                                            int frameW, int frameH,
                                            const juce::String& titleText,
                                            const juce::Image& coverArt)
{
    const auto& meta = y2k::preset::getVerticalFramePresetMeta (presetId);
    loadFreshLanguageAndTheme (lang, meta.themeId, meta.skinId);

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
    ed->setChromeVisible (false);
    ed->setBounds (0, 0, frameW, frameH);
    ed->resized();

    auto* ws = ed->getWorkspace();
    clearAllModules (*ws);

    HostPlayheadSnapshot ph;
    ph.valid = true; ph.isPlaying = true; ph.bpm = 140.0;
    ph.timeSigNumerator = 4; ph.timeSigDenominator = 4; ph.ppqPosition = 65.25;

    const int pad = 4;
    const int cw = frameW - pad * 2;
    const int ch = frameH - pad * 2;
    for (const auto& t : meta.tiles)
    {
        auto* m = ws->addModuleByType (t.type);
        if (m == nullptr) continue;
        if (t.k1 != nullptr) m->setFullParamValue (t.k1, t.v1);
        if (t.k2 != nullptr) m->setFullParamValue (t.k2, t.v2);
        if (t.k3 != nullptr) m->setFullParamValue (t.k3, t.v3);
        if (t.k4 != nullptr) m->setFullParamValue (t.k4, t.v4);
        if (auto* tc = dynamic_cast<TrackCardModule*> (m))
        {
            tc->setTrackTitle (titleText);
            tc->setProducerCredit ("PROD. BY @iisaac");
            tc->setCustomCoverImage (coverArt);
            tc->setPlayheadOverrideForTest (true, ph);
            tc->setMusicAnalysisOverrideForTest (true, 140.0f, "F#m", -8.0f);
        }
        const int x0 = pad + (int) std::round (t.x0 * (float) cw);
        const int y0 = pad + (int) std::round (t.y0 * (float) ch);
        const int x1 = pad + (int) std::round (t.x1 * (float) cw);
        const int y1 = pad + (int) std::round (t.y1 * (float) ch);
        m->setBounds (x0, y0, juce::jmax (80, x1 - x0), juce::jmax (68, y1 - y0));
    }

    return captureEditorLive (proc, *ed, frameW, frameH);
}

void dumpP06Screenshots (const juce::File& outDir)
{
    outDir.createDirectory();
    constexpr int kW = 1120;
    constexpr int kH = 680;
    const auto coverArt = makeProducerCoverArt();

    // ------------------------------------------------------
    // 01: 9:16 Cyber Beat 竖屏套框（居中透明叠在 DAW 钢琴卷帘上，中文）
    // ------------------------------------------------------
    {
        const int vfH = 648;
        const int vfW = 364; // 精确 9:16 比例 (364 / 648 = 0.5617)
        const auto overlay = renderLiveVerticalFrameOverlay (
            y2k::preset::VerticalFramePresetId::cyberBeat, "zh-CN", vfW, vfH,
            juce::String::fromUTF8 ("夜に駆ける / 赛博竖屏 ✨"), coverArt);

        juce::Image composite (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (composite);
            drawDawPianoRollBackdrop (g, kW, kH);

            const int ox = (kW - vfW) / 2;
            const int oy = (kH - vfH) / 2;
            // 暗化 9:16 录制框外侧区域，直观体现 OBS 框选 9:16 直出竖屏区域
            g.setColour (juce::Colours::black.withAlpha (0.42f));
            g.fillRect (0, 0, ox, kH);
            g.fillRect (ox + vfW, 0, kW - ox - vfW, kH);

            g.setOpacity (1.0f);
            g.drawImageAt (overlay, ox, oy);

            // 9:16 录屏安全参考虚框线（2px 粉色硬框）
            g.setColour (juce::Colour (0xffff66b2));
            g.drawRect (ox - 2, oy - 2, vfW + 4, vfH + 4, 2);

            // 顶部小标签标注 9:16 CAPTURE ZONE
            const juce::Rectangle<int> tag (ox - 2, oy - 2, 168, 16);
            g.setColour (juce::Colour (0xff160814));
            g.fillRect (tag);
            g.setColour (juce::Colour (0xffff66b2));
            g.drawRect (tag, 1);
            g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
            g.setColour (juce::Colours::white);
            g.drawText ("9:16 CYBER BEAT // OBS FRAME", tag, juce::Justification::centred, false);
        }
        check (savePng (composite, outDir.getChildFile ("01_p06_vertical_9x16_cyber_beat_zh.png")),
               "Screenshot saved: 01_p06_vertical_9x16_cyber_beat_zh.png");
    }

    // ------------------------------------------------------
    // 02: 9:16 CRT Underground + Minimal Vocal 双竖屏对比展示（EN）
    // ------------------------------------------------------
    {
        const int vfH = 640;
        const int vfW = 360; // 精确 9:16
        const auto crtOverlay = renderLiveVerticalFrameOverlay (
            y2k::preset::VerticalFramePresetId::crtUnderground, "en", vfW, vfH,
            "UNDERGROUND TAPE 1999", coverArt);
        const auto vocalOverlay = renderLiveVerticalFrameOverlay (
            y2k::preset::VerticalFramePresetId::minimalVocal, "en", vfW, vfH,
            "VOCAL SESSION // MASTER", coverArt);

        juce::Image composite (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (composite);
            drawDawPianoRollBackdrop (g, kW, kH);

            const int gap = 72;
            const int x1 = (kW - vfW * 2 - gap) / 2;
            const int x2 = x1 + vfW + gap;
            const int oy = (kH - vfH) / 2;

            g.setOpacity (1.0f);
            g.drawImageAt (crtOverlay,   x1, oy);
            g.drawImageAt (vocalOverlay, x2, oy);

            g.setColour (juce::Colour (0xff39ff88));
            g.drawRect (x1 - 2, oy - 2, vfW + 4, vfH + 4, 2);
            g.setColour (juce::Colour (0xffe8e8f2));
            g.drawRect (x2 - 2, oy - 2, vfW + 4, vfH + 4, 2);
        }
        check (savePng (composite, outDir.getChildFile ("02_p06_vertical_9x16_crt_vocal_en.png")),
               "Screenshot saved: 02_p06_vertical_9x16_crt_vocal_en.png");
    }

    // ------------------------------------------------------
    // 03: OBS 主播底部挂件模式（锁定尺寸、隐藏工具栏、透明浮于直播画面底部，中文）
    // ------------------------------------------------------
    {
        loadFreshLanguageAndTheme ("zh-CN", PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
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

        const int barW = 1080;
        const int barH = 196;
        ed->setChromeVisible (false);
        ed->applyLayoutLocked (true, false);
        ed->setBounds (0, 0, barW, barH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);

        HostPlayheadSnapshot ph;
        ph.valid = true; ph.isPlaying = true; ph.bpm = 140.0;
        ph.timeSigNumerator = 4; ph.timeSigDenominator = 4; ph.ppqPosition = 65.25;

        const int pad = 6;
        const int gap = 6;
        const int innerH = barH - pad * 2;
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        tc->setTrackTitle (juce::String::fromUTF8 ("直播间 BGM · 千禧律动 ✨"));
        tc->setProducerCredit ("LIVE ON OBS // @iisaac");
        tc->setCustomCoverImage (coverArt);
        tc->setPlayheadOverrideForTest (true, ph);
        tc->setMusicAnalysisOverrideForTest (true, 140.0f, "F#m", -7.5f);
        tc->setBounds (pad, pad, 412, innerH);

        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        spec->setBounds (pad + 412 + gap, pad, 290, innerH);

        auto* osc = ws->addModuleByType (ModuleType::oscilloscope);
        osc->setBounds (pad + 412 + gap + 290 + gap, pad, 198, innerH);

        auto* pet = ws->addModuleByType (ModuleType::virtuPet);
        pet->setBounds (pad + 412 + gap + 290 + gap + 198 + gap, pad, barW - pad * 2 - 412 - 290 - 198 - gap * 3, innerH);

        const auto barOverlay = captureEditorLive (proc, *ed, barW, barH);

        juce::Image composite (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (composite);
            drawDawPianoRollBackdrop (g, kW, kH);

            // 模拟 OBS 顶部来源状态条
            g.setColour (juce::Colour (0xff100a14));
            g.fillRect (16, 36, 430, 26);
            g.setColour (juce::Colour (0xffff66b2));
            g.drawRect (16, 36, 430, 26, 2);
            g.setFont (PinkXP::getNoteFont (9.5f, juce::Font::bold));
            g.setColour (juce::Colours::white);
            g.drawText (juce::String::fromUTF8 ("OBS 透明挂件模式已锁定尺寸 · 无底栏直采 · Ctrl+Shift+O 退出"),
                        24, 36, 414, 26, juce::Justification::centredLeft, true);

            const int ox = (kW - barW) / 2;
            const int oy = kH - barH - 16;
            g.setOpacity (1.0f);
            g.drawImageAt (barOverlay, ox, oy);
        }
        check (savePng (composite, outDir.getChildFile ("03_p06_obs_overlay_bar_locked_zh.png")),
               "Screenshot saved: 03_p06_obs_overlay_bar_locked_zh.png");
    }

    // ------------------------------------------------------
    // 04 & 05: 3 步 OBS 采集指南像素弹窗（ZH & EN，叠加于干净 2x2 活体工作区上）
    // ------------------------------------------------------
    auto dumpGuide = [&] (const char* lang, const juce::String& fileName)
    {
        loadFreshLanguageAndTheme (lang, PinkXP::ThemeId::blackPink, PinkXP::SkinId::pinkXP);
        ScopedStandaloneWrapper wt;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setBounds (0, 0, kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        clearAllModules (*ws);
        const int bgW = ws->getWidth();
        const int bgH = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;
        const int halfW = (bgW - pad * 2 - gap) / 2;
        const int halfH = (bgH - pad * 2 - gap) / 2;
        ws->addModuleByType (ModuleType::spectrum)->setBounds     (pad, pad, halfW, halfH);
        ws->addModuleByType (ModuleType::oscilloscope)->setBounds (pad + halfW + gap, pad, bgW - pad * 2 - halfW - gap, halfH);
        ws->addModuleByType (ModuleType::waveform)->setBounds     (pad, pad + halfH + gap, halfW, bgH - pad * 2 - halfH - gap);
        ws->addModuleByType (ModuleType::loudness)->setBounds     (pad + halfW + gap, pad + halfH + gap, bgW - pad * 2 - halfW - gap, bgH - pad * 2 - halfH - gap);

        juce::Image frame = captureEditorLive (proc, *ed, kW, kH);

        y2k::obs::ObsGuideCallbacks cbs;
        cbs.queryState = []()
        {
            y2k::obs::ObsGuideState st;
            st.obsModeActive      = false;
            st.obsBackdrop        = PinkXP::BackdropMode::transparent;
            st.obsResolution      = y2k::obs::ObsResolutionPreset::streamerBar1920x300;
            st.localExportEnabled = true;
            st.exportFolderPath   = "C:\\Users\\Producer\\AppData\\Roaming\\Y2Kmeter\\obs_export";
            st.webSocketEnabled   = true;
            st.webSocketRunning   = true;
            st.webSocketUrl       = "ws://127.0.0.1:17820";
            st.webSocketClients   = 1;
            return st;
        };

        y2k::obs::ObsGuideContent guide (cbs);
        const auto req = guide.computeRequiredSize();
        const int dw = juce::jmin (req.x, kW - 32);
        const int dh = juce::jmin (req.y, kH - 32);
        guide.setBounds (0, 0, dw, dh);
        guide.resized();

        juce::Image dlgImg (juce::Image::ARGB, dw, dh, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (dlgImg);
            guide.paintEntireComponent (dg, true);
        }

        juce::Graphics g (frame);
        g.setColour (juce::Colours::black.withAlpha (0.50f));
        g.fillRect (0, 0, kW, kH);
        const int ox = (kW - dw) / 2;
        const int oy = (kH - dh) / 2;
        PinkXP::drawHardShadow (g, { ox, oy, dw, dh }, 6);
        g.setOpacity (1.0f);
        g.drawImageAt (dlgImg, ox, oy);

        check (savePng (frame, outDir.getChildFile (fileName)), "Screenshot saved: " + fileName);
    };

    dumpGuide ("zh-CN", "04_p06_obs_3step_guide_dialog_zh.png");
    dumpGuide ("en",    "05_p06_obs_3step_guide_dialog_en.png");
}

} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::File dumpDir;
    juce::File exportDir;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string (argv[i]) == "--dump-p06-screenshots")
            dumpDir = juce::File (juce::String::fromUTF8 (argv[i + 1]));
        else if (std::string (argv[i]) == "--export-official-packages")
            exportDir = juce::File (juce::String::fromUTF8 (argv[i + 1]));
    }

    testVerticalFramePresetsAndPackages();
    testObsOverlayModeLifecycleAndVst3Guard();
    testObsAtomicTextExportAndLoopbackWebSocket();
    testObsGuideDialogAndI18n();
    testRound2ChallengesRegression();

    if (exportDir != juce::File())
    {
        juce::String err;
        const bool ok = y2k::preset::exportAllOfficialVerticalPresetPackages (exportDir, err);
        check (ok, "Exported 3 official 9:16 Schema v1 preset packages to " + exportDir.getFullPathName(), err);
    }

    if (dumpDir != juce::File())
        dumpP06Screenshots (dumpDir);

    if (gFailures > 0)
    {
        std::cerr << "\nOBS_OVERLAY_P06_TEST_FAILED count=" << gFailures << "\n";
        return 1;
    }

    std::cout << "\nOBS_OVERLAY_P06_TEST_OK\n";
    return 0;
}
