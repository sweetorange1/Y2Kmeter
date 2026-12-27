// ==========================================================
// tests/obs_overlay_p06_test.cpp
//   P06 精简直觉化回归测试 + 3×9:16 官方包导出器 + Round 1 6 张视觉验收截屏器。
//
//   测试套件覆盖：
//     T1: 3 套官方 9:16 竖屏工程录屏套框（几何自适应 720p/1080p/2K/4K、透明中窗零遮挡、
//         Y2KPresetPackage Schema v1 往返与安全校验、新版 16:9 预览卡无 CTRL+SHIFT+O 术语）
//     T2: 极简直觉版 ObsGuideContent（仅 3 背景按钮 + 锁定窗口尺寸勾选 + 3×9:16 按钮 +
//         3 步大白话 OBS 说明 + 2 条防黑屏提醒；零 .txt/WebSocket/Ctrl+Shift+O 术语；
//         EN/ZH × 100%/150% DPI 零重叠；Standalone windowSizeLocked & VST3 严禁弹窗）
//     T3: P02 PowerThrottleController captureProtected 联调（窗口锁定/绿幕采集防 0fps 冻结）
//     T4: Refinement 全新增 zh-CN.lang 词条 100% 翻译覆盖（零未译英文键）
//
//   命令行工具模式：
//     --export-vertical-presets <dir>     导出 3 套官方 9:16 Y2KPresetPackage + 新版 preview.png
//     --dump-refinement-screenshots <dir> 导出 GM 5 点打磨全部 6 张 Round 1 真渲染软件截图
// ==========================================================

#include <JuceHeader.h>
#include "scoped_test_gui.h"

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/i18n/Localisation.h"
#include "source/preset/VerticalFramePresets.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/standalone/PowerThrottleController.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/ObsGuideDialog.h"
#include "source/ui/OnboardingFlow.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PresetAccordionPopup.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/WinampModule.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace
{

int gFailures = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        std::cout << "[PASS] " << name << std::endl;
        return;
    }
    ++gFailures;
    std::cerr << "[FAIL] " << name;
    if (detail.isNotEmpty())
        std::cerr << " :: " << detail;
    std::cerr << "\n";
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
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
}

juce::Image makeVividCoverArt()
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
                const int band = juce::jlimit (0, 4, y / 12);
                static const juce::uint32 kSky[5] = { 0xff160928, 0xff2c1248, 0xff5a1a66, 0xffb82478, 0xffff5ca8 };
                c = juce::Colour (kSky[band]);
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

// ==========================================================
// 真实桌面 peer 鼠标点击注入：向组件所属 JUCE HWND 发送真实 WM_MOUSEMOVE / WM_LBUTTONDOWN / WM_LBUTTONUP，
// 完整走 JUCE HWNDComponentPeer -> MouseInputSource -> Component::internalMouseDown/Up
// （含 Desktop 全局鼠标监听器派发），与用户实机点击路径完全一致。
// ==========================================================
void pumpWin32MessagesForTest (int rounds = 3)
{
   #if JUCE_WINDOWS
    for (int r = 0; r < rounds; ++r)
    {
        MSG msg {};
        while (::PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
        {
            ::TranslateMessage (&msg);
            ::DispatchMessageW (&msg);
        }
        juce::Thread::sleep (12);
    }
   #else
    juce::ignoreUnused (rounds);
   #endif
}

bool sendRealDesktopPeerClick (juce::Component& desktopComp, juce::Point<int> localPt)
{
   #if JUCE_WINDOWS
    auto* peer = desktopComp.getPeer();
    if (peer == nullptr)
        return false;
    HWND hwnd = static_cast<HWND> (peer->getNativeHandle());
    if (hwnd == nullptr || ! ::IsWindow (hwnd))
        return false;

    // 防止并行 ctest -j 4 中其他测试进程的临时置顶窗遮挡 WindowFromPoint 命中检测
    ::SetWindowPos (hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);

    const double scale = peer->getPlatformScaleFactor();
    const int px = juce::roundToInt ((double) localPt.x * scale);
    const int py = juce::roundToInt ((double) localPt.y * scale);
    const LPARAM lp = MAKELPARAM (px, py);
    ::SendMessageW (hwnd, WM_MOUSEMOVE,   0,          lp);
    ::SendMessageW (hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
    ::SendMessageW (hwnd, WM_LBUTTONUP,   0,          lp);
    return true;
   #else
    juce::ignoreUnused (desktopComp, localPt);
    return false;
   #endif
}

juce::Image captureEditorLive (Y2KmeterAudioProcessor& proc,
                               Y2KmeterAudioProcessorEditor& ed,
                               int w, int h,
                               std::function<void()> beforePaint = {},
                               std::function<void (juce::Graphics&)> afterPaintOverlay = {})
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

    pushSyntheticMusicalAudio (proc);
    if (beforePaint)
        beforePaint();

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        ed.paintEntireComponent (g, true);
        if (afterPaintOverlay)
            afterPaintOverlay (g);
    }

    ed.setVisible (false);
    ed.removeFromDesktop();
    return img;
}

// ==========================================================
// T1: 3 套官方 9:16 竖屏工程录屏套框 + Schema v1 往返 + 预览卡
// ==========================================================
void testVerticalFramePresetsAndPackages()
{
    using namespace y2k::preset;

    // 1) 多显示器分辨率等比缩放校验（720p / 1080p / 2K / 4K）
    const juce::Rectangle<int> displays[4] = {
        { 0, 0, 1280, 720 },
        { 0, 0, 1920, 1080 },
        { 0, 0, 2560, 1440 },
        { 0, 0, 3840, 2160 }
    };
    bool adaptiveOk = true;
    for (const auto& wa : displays)
    {
        const auto rc = computeAdaptive9x16WindowBounds (wa, 62, 1920);
        const int canvasH = rc.getHeight() - 62;
        const float ratio = (canvasH > 0) ? ((float) rc.getWidth() / (float) canvasH) : 0.0f;
        if (! wa.contains (rc) || std::abs (ratio - (9.0f / 16.0f)) > 0.02f)
            adaptiveOk = false;
    }
    check (adaptiveOk, "T1.1 Adaptive 9:16 window fits 720p/1080p/2K/4K with exact 9:16 canvas ratio");

    // 2) 3 套官方预设包：逐包断言透明中窗零遮挡、模块零重叠、backdropHint/chromeHidden、零 CTRL+SHIFT+O、
    //    16:9 800x450 preview.png (<1MB) 以及 Schema v1 序列化往返
    const VerticalFramePresetId ids[3] = {
        VerticalFramePresetId::cyberBeat,
        VerticalFramePresetId::crtUnderground,
        VerticalFramePresetId::minimalVocal
    };

    const auto tmpRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_p06_refinement_test_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)));
    tmpRoot.createDirectory();

    int idx = 0;
    for (auto id : ids)
    {
        ++idx;
        const auto& meta = getVerticalFramePresetMeta (id);
        const auto pkg   = buildOfficialVerticalPresetPackage (id);
        const juce::String tag = "T1." + juce::String (idx + 1) + " [" + juce::String (meta.slug) + "] ";

        // (a) 中央 16:9 透明切窗严禁被任何模块重叠，且模块间零重叠
        bool cutoutClean = true;
        bool tilesDisjoint = true;
        for (size_t i = 0; i < meta.tiles.size(); ++i)
        {
            const auto& t = meta.tiles[i];
            if ((t.y1 > meta.cutoutY0 + 0.001f) && (t.y0 < meta.cutoutY1 - 0.001f))
                cutoutClean = false;
            for (size_t j = i + 1; j < meta.tiles.size(); ++j)
            {
                const auto& u = meta.tiles[j];
                const bool ovX = (t.x0 < u.x1 - 0.001f) && (t.x1 > u.x0 + 0.001f);
                const bool ovY = (t.y0 < u.y1 - 0.001f) && (t.y1 > u.y0 + 0.001f);
                if (ovX && ovY)
                    tilesDisjoint = false;
            }
        }
        check (cutoutClean && tilesDisjoint && meta.tiles.size() >= 3,
               tag + "Open 16:9 transparent cutout untouched & modules disjoint");

        // (b) 元数据属性校验（theme.backdropHint=transparent、chromeHidden=true、零 CTRL+SHIFT+O 术语）
        const bool noObsoleteTerm = ! pkg.title.containsIgnoreCase ("ctrl+shift+o")
                                 && ! pkg.theme.themeName.containsIgnoreCase ("ctrl+shift+o");
        check (pkg.theme.backdropHint.equalsIgnoreCase ("transparent")
               && pkg.chromeHidden
               && noObsoleteTerm
               && pkg.layoutTree.isValid(),
               tag + "Metadata enforces transparent backdropHint, hidden chrome & zero CTRL+SHIFT+O");

        // (c) 16:9 800x450 preview.png 生成、体积 < 1MB 且可无损解码
        const auto pkgDir = tmpRoot.getChildFile (meta.slug);
        juce::String err;
        const auto preview = renderVerticalFrameWorkshopPreview (id, pkg, 800, 450);
        juce::File actualPreview;
        const bool wrotePkg  = writePackageToDirectory (pkg, pkgDir, err);
        const bool wrotePrev = wrotePkg && savePreviewImageUnderLimit (preview, pkgDir.getChildFile ("preview.png"), actualPreview, err);
        const auto previewBytes = actualPreview.existsAsFile() ? actualPreview.getSize() : (juce::int64) 0;
        const auto decodedPreview = actualPreview.existsAsFile() ? juce::ImageFileFormat::loadFrom (actualPreview) : juce::Image{};
        const float aspect = (decodedPreview.getHeight() > 0)
                                 ? ((float) decodedPreview.getWidth() / (float) decodedPreview.getHeight())
                                 : 0.0f;
        check (wrotePrev
               && previewBytes > 1024 && previewBytes <= 1048576
               && decodedPreview.getWidth() == 800 && decodedPreview.getHeight() == 450
               && std::abs (aspect - (16.0f / 9.0f)) < 0.01f,
               tag + "preview.png is exact 800x450 (16:9) & <1MB",
               "bytes=" + juce::String (previewBytes));

        // (d) Schema v1 目录往返校验（含磁盘 manifest.json & payload.xml 零 CTRL+SHIFT+O 核查）
        PresetPackage loaded;
        const bool loadedOk = wrotePkg && loadPackageFromDirectory (pkgDir, loaded, err);
        const auto diskManifestText = pkgDir.getChildFile ("manifest.json").loadFileAsString();
        const auto diskPayloadText  = pkgDir.getChildFile ("payload.xml").loadFileAsString();
        bool sameStyles = loaded.layoutTree.getNumChildren() == (int) meta.tiles.size();
        for (int n = 0; sameStyles && n < loaded.layoutTree.getNumChildren(); ++n)
        {
            const auto state = loaded.layoutTree.getChild (n).getChildWithName ("state");
            sameStyles = (bool) state.getProperty ("themeExclusive", false) == meta.tiles[(size_t) n].themeExclusive;
        }
        check (loadedOk
               && sameStyles
               && loaded.title == pkg.title
               && loaded.theme.backdropHint == pkg.theme.backdropHint
               && loaded.chromeHidden == pkg.chromeHidden
               && loaded.layoutTree.isValid()
               && ! diskManifestText.containsIgnoreCase ("ctrl+shift+o")
               && ! diskPayloadText.containsIgnoreCase ("ctrl+shift+o"),
               tag + "Schema v1 package round-trip preserves layout, themed styles, backdropHint & chromeHidden",
               err);
    }

    tmpRoot.deleteRecursively();
}

// ==========================================================
// T2: 极简直觉版 ObsGuideContent（零极客术语）+ Standalone windowSizeLocked + VST3 隔离
// ==========================================================
void testSimpleObsGuideAndWindowLock()
{
    // 1) 中英双语 × 100%/150% DPI 逐项校验布局零重叠、按钮文案准确（「正常」&「采集中不降帧」）
    const float scales[2] = { 1.0f, 1.5f };
    int caseIdx = 0;
    for (float sc : scales)
    {
        PinkXP::setUiScale (sc);
        for (const char* lang : { "zh-CN", "en" })
        {
            ++caseIdx;
            loadFreshLanguageAndTypeface (lang);

            y2k::obs::ObsGuideState st;
            st.activeBackdrop   = PinkXP::BackdropMode::transparent;
            st.windowSizeLocked = true;

            y2k::obs::ObsGuideCallbacks cb;
            cb.queryState = [&]() { return st; };

            y2k::obs::ObsGuideContent content (cb);
            const auto sz = content.computeRequiredSize();
            content.setBounds (0, 0, sz.x, sz.y);
            content.resized();

            bool layoutOk = true;
            juce::String failDetail;
            const char* const ids[] = {
                "backdrop_normal", "backdrop_transparent", "backdrop_green",
                "preset_cyber", "preset_crt", "preset_vocal", "close"
            };
            std::vector<juce::Rectangle<int>> rects;
            for (const char* bid : ids)
            {
                const auto r = content.getButtonBoundsByIdForTest (bid);
                if (r.isEmpty() || ! content.getLocalBounds().contains (r))
                {
                    layoutOk = false;
                    failDetail = "missing/OOB btn=" + juce::String (bid);
                }
                rects.push_back (r);
            }
            for (size_t i = 0; i < rects.size(); ++i)
                for (size_t j = i + 1; j < rects.size(); ++j)
                    if (rects[i].intersects (rects[j]))
                    {
                        layoutOk = false;
                        failDetail = "overlapping buttons";
                    }

            if (content.getLockCheckboxBoundsForTest().isEmpty()
                || ! content.getLocalBounds().contains (content.getLockCheckboxBoundsForTest()))
            {
                layoutOk = false;
                failDetail = "lock checkbox invalid";
            }

            // 文案精修验证：中文正常按钮必为「正常」（绝非「非绿幕模式」），锁定行必含「采集中不降帧」
            const auto normalLbl = content.getButtonLabelByIdForTest ("backdrop_normal");
            const auto lockLbl   = content.getLockCheckboxLabelForTest();
            const bool copyOk = (juce::String (lang) == "zh-CN")
                                    ? (normalLbl == juce::String::fromUTF8 ("\xe6\xad\xa3\xe5\xb8\xb8")
                                       && lockLbl.contains (juce::String::fromUTF8 ("\xe9\x87\x87\xe9\x9b\x86\xe4\xb8\xad\xe4\xb8\x8d\xe9\x99\x8d\xe5\xb8\xa7")))
                                    : (normalLbl == "Normal" && lockLbl.containsIgnoreCase ("Keep Full FPS"));
            if (! copyOk)
            {
                layoutOk = false;
                failDetail = "copy mismatch normal=" + normalLbl + " lock=" + lockLbl;
            }

            // 确认纯软件渲染无崩溃
            juce::Image img (juce::Image::ARGB, sz.x, sz.y, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            content.paintEntireComponent (g, true);

            check (layoutOk,
                   "T2.1." + juce::String (caseIdx) + " ObsGuideContent [" + juce::String (lang)
                       + " @" + juce::String (juce::roundToInt (sc * 100.0f)) + "% DPI] zero overlap & exact copy",
                   failDetail);
        }
    }
    PinkXP::setUiScale (1.0f);
    loadFreshLanguageAndTypeface ("zh-CN");

    // 2) Standalone Editor windowSizeLocked 开关与回调、以及 VST3 严格禁开 ObsGuideDialog
    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr, "T2.2 Standalone Editor created for windowSizeLocked verification");
        if (ed != nullptr)
        {
            std::vector<bool> lockEvents;
            ed->onWindowSizeLockedChanged = [&] (bool v) { lockEvents.push_back (v); };
            check (! ed->isWindowSizeLocked(), "T2.3 windowSizeLocked defaults OFF");
            ed->setWindowSizeLocked (true);
            check (ed->isWindowSizeLocked() && ed->isChromeVisible() && lockEvents.size() == 1 && lockEvents.back(),
                   "T2.4 setWindowSizeLocked(true) locks resize WITHOUT hiding toolbar/chrome");
            ed->setWindowSizeLocked (false);
            check (! ed->isWindowSizeLocked() && lockEvents.size() == 2 && ! lockEvents.back(),
                   "T2.5 setWindowSizeLocked(false) cleanly unlocks window resize");
            ed.reset();
        }
    }
    {
        ScopedVst3Wrapper vst;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->openObsGuideDialog();
            ed->setWindowSizeLocked (true);
            check (! ed->isObsGuideDialogOpen() && ! ed->isWindowSizeLocked(),
                   "T2.6 VST3 host strictly blocks ObsGuideDialog & Standalone windowSizeLocked");
            ed.reset();
        }
    }
}

// ==========================================================
// T3: P02 PowerThrottleController captureProtected 保护验证
// ==========================================================
void testPowerThrottleCaptureProtection()
{
    using namespace y2k::standalone;

    // 1) Challenge 2: 完整 16 组合 captureProtected 真值表矩阵
    //    captureProtected == locked || green || (transparent && broadcasterRunning)
    int matrixPassed = 0;
    for (int mask = 0; mask < 16; ++mask)
    {
        const bool locked      = (mask & 1) != 0;
        const bool green       = (mask & 2) != 0;
        const bool transparent = (mask & 4) != 0;
        const bool broadcaster = (mask & 8) != 0;
        const bool expected    = locked || green || (transparent && broadcaster);
        const bool actual      = computeCaptureProtected (locked, green, transparent, broadcaster);
        if (actual == expected)
            ++matrixPassed;
    }
    check (matrixPassed == 16,
           "T3.1 Full 16-case computeCaptureProtected(locked,green,transparent,broadcaster) truth table passes",
           "passed=" + juce::String (matrixPassed) + "/16");

    // 显式核查核心回归场景：透明背景 + 未勾选锁尺寸 + OBS 运行中 => 自动保护（绝不全屏冻结或空谈降帧！）
    check (computeCaptureProtected (false, false, true, true),
           "T3.2 Transparent + Unlocked + Broadcaster running => captureProtected=true (zero OBS freeze!)");
    // 显式核查普通桌面节能：透明背景 + 未勾选锁尺寸 + 无直播软件 => 允许 P02 节能
    check (! computeCaptureProtected (false, false, true, false),
           "T3.3 Transparent + Unlocked + No broadcaster => captureProtected=false (P02 power save preserved)");

    // 2) 全部 7 大主流直播/录屏软件进程名识别（含路径剥离、大小写无关、中文「直播伴侣.exe」）
    const juce::String knownBroadcasters[] = {
        "obs64.exe",
        "OBS32.EXE",
        "C:\\Program Files\\obs-studio\\bin\\64bit\\obs64.exe",
        "Streamlabs OBS.exe",
        "Streamlabs Desktop.exe",
        "XSplit.Broadcaster.exe",
        "XSplit.Core.exe",
        "PRISMLiveStudio.exe",
        "TwitchStudio.exe",
        "livehime.exe",
        juce::String::fromUTF8 ("\xe7\x9b\xb4\xe6\x92\xad\xe4\xbc\xb4\xe4\xbe\xa3.exe"),
        "DouyinLiveStudio.exe",
        "WebcastMate.exe",
        "MediaSDK_Server.exe"
    };
    bool allBroadcastersMatched = true;
    juce::String missedProc;
    for (const auto& procName : knownBroadcasters)
    {
        if (! isKnownBroadcasterProcessName (procName))
        {
            allBroadcastersMatched = false;
            missedProc = procName;
            break;
        }
    }
    check (allBroadcastersMatched,
           "T3.4 isKnownBroadcasterProcessName matches all 7 broadcasters (OBS/Streamlabs/XSplit/PRISM/Twitch/livehime/Douyin)",
           missedProc);

    const char* const nonBroadcasters[] = {
        "", "notepad.exe", "chrome.exe", "Y2Kmeter.exe", "explorer.exe", "obs_notes.txt", "my_stream_tool.exe"
    };
    bool zeroFalsePositives = true;
    juce::String falseProc;
    for (const char* procName : nonBroadcasters)
    {
        if (isKnownBroadcasterProcessName (procName))
        {
            zeroFalsePositives = false;
            falseProc = procName;
            break;
        }
    }
    check (zeroFalsePositives,
           "T3.5 isKnownBroadcasterProcessName has zero false positives on normal desktop processes",
           falseProc);

    // 3) BroadcasterProcessMonitor 覆盖注入 + PowerThrottleController 端到端防冻结与防空谈 15fps 降帧
    BroadcasterProcessMonitor monitor;
    monitor.setOverrideForTest (true, true);
    const bool protWithObs = computeCaptureProtected (false, false, true, monitor.isBroadcasterRunning (10.0));

    PowerThrottleController ctrl;
    PowerThrottleInput in;
    in.autoPowerSaveEnabled   = true;
    in.captureProtected       = protWithObs;
    in.fullscreenOccluded     = true;
    in.latestAudioRmsDb       = -96.0f;
    in.nowSeconds             = 120.0;
    in.lastInteractionSeconds = 0.0;
    in.userRequestedFps       = 120;
    in.ecoFps                 = 15;

    const auto dProtFullscreen = ctrl.evaluate (in);
    check (dProtFullscreen.mode == PowerThrottleMode::normal
           && dProtFullscreen.effectiveFpsLimit == 120
           && ! dProtFullscreen.glRenderPaused && ! dProtFullscreen.analysisPaused,
           "T3.6 Transparent + OBS running blocks 0fps fullscreen freeze mid-stream");

    in.fullscreenOccluded = false;
    in.nowSeconds         = 130.0; // 静音超过 5s 空谈期
    const auto dProtSilence = ctrl.evaluate (in);
    check (dProtSilence.mode == PowerThrottleMode::normal && dProtSilence.effectiveFpsLimit == 120,
           "T3.7 Transparent + OBS running blocks 15fps silenceEco during talking breaks");

    monitor.setOverrideForTest (true, false);
    in.captureProtected   = computeCaptureProtected (false, false, true, monitor.isBroadcasterRunning (136.0));
    in.fullscreenOccluded = true;
    const auto dUnprot = ctrl.evaluate (in);
    check (dUnprot.mode == PowerThrottleMode::frozen && dUnprot.glRenderPaused && dUnprot.analysisPaused,
           "T3.8 Transparent without broadcaster resumes smart P02 fullscreen freeze cleanly");
}

// ==========================================================
// T5: PresetAccordionPopup 真实桌面 peer 点击回归（GM Win11 Build 26200 实机「展开即闪退」修复）
//   根因：旧版把 popup 自身注册为 Desktop 全局鼠标监听器 -> JUCE internalMouseUp 先调 this->mouseUp，
//         再对全局监听器以同一事件调用第二次 mouseUp -> toggleGroupAt 连执行 2 次（展开 -> 立刻折叠）。
// ==========================================================
#if JUCE_WINDOWS
// Exercise a real title bar on the smaller-DPI side of a seam while the
// majority of the window belongs to its neighbour. Never move the OS cursor.
void testStraddlingEditor (Y2KmeterAudioProcessorEditor& editor)
{
    if (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_POPUP_DISPLAYS", {}) != "1")
        return;

    const auto displays = juce::Desktop::getInstance().getDisplays().displays;
    const auto pixels = [] (const juce::Displays::Display& d)
    {
        return (d.totalArea.withZeroOrigin().toDouble() * d.scale).toNearestInt() + d.topLeftPhysical;
    };
    for (const auto& upper : displays)
    for (const auto& lower : displays)
    {
        const auto a = pixels (upper), b = pixels (lower);
        const int left = juce::jmax (a.getX(), b.getX());
        if (upper.scale >= lower.scale || std::abs (a.getBottom() - b.getY()) > 1
            || juce::jmin (a.getRight(), b.getRight()) - left < 1300 || b.getHeight() < 720)
            continue;

        juce::Component host;
        host.setOpaque (true);
        host.setBounds (lower.userArea.withSize (800, 540));
        host.addToDesktop (juce::ComponentPeer::windowIsTemporary);
        host.setVisible (true);
        const auto hwnd = static_cast<HWND> (host.getWindowHandle());
        const auto position = [&] (int y)
        {
            ::SetWindowPos (hwnd, HWND_TOPMOST, left + 32, y, 1200, 800, SWP_NOACTIVATE);
            pumpWin32MessagesForTest();
        };
        position (b.getY() - 160);
        host.addAndMakeVisible (editor);
        editor.setBounds (host.getLocalBounds());
        pumpWin32MessagesForTest();
        const auto scale = host.getPeer()->getPlatformScaleFactor();
        RECT before {}, after {};
        ::GetWindowRect (hwnd, &before);
        const int x = (before.right - before.left) * 2 / 3;
        const int y = juce::roundToInt (13.0 * scale);
        POINT cursor {};
        if (! ::GetCursorPos (&cursor)) // isolated desktop, event position drives the drag
        {
            ::SendMessageW (hwnd, WM_MOUSEMOVE, 0, MAKELPARAM (x, y));
            ::SendMessageW (hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM (x, y));
            ::SendMessageW (hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM (x + 42, y + 12));
            ::SendMessageW (hwnd, WM_LBUTTONUP, 0, MAKELPARAM (x, y));
            pumpWin32MessagesForTest();
            ::GetWindowRect (hwnd, &after);
            std::cout << "Title drag across seam at " << b.getY() << " moved "
                      << after.left - before.left << "," << after.top - before.top << " physical px\n";
            check (std::abs (after.left - before.left - 42) <= 1 && std::abs (after.top - before.top - 12) <= 1,
                   "T5.S1 Main title moves the straddling editor by the physical drag distance");

            if (a.getHeight() >= 900 && b.getHeight() >= 1100
                && juce::approximatelyEqual (upper.scale, 1.0) && juce::approximatelyEqual (lower.scale, 1.5))
            {
                // A single captured gesture with no corrective motion between
                // DPI switches. Pumping idle events here would release the
                // simulated button on a non-interactive desktop.
                position (b.getY() - 160);
                editor.setBounds (host.getLocalBounds());
                const auto grip = juce::Point<int> (480, 13);
                const auto atScale = [grip] (double dpi)
                {
                    const auto point = (grip.toDouble() * dpi).roundToInt();
                    return POINT { point.x, point.y };
                };
                const auto start = atScale (host.getPeer()->getPlatformScaleFactor());
                POINT screen = start;
                ::ClientToScreen (hwnd, &screen);
                ::SendMessageW (hwnd, WM_MOUSEMOVE, 0, MAKELPARAM (start.x, start.y));
                ::SendMessageW (hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM (start.x, start.y));
                for (const int step : { -760, 560, -720, 560 })
                {
                    const POINT target { screen.x, b.getY() + step };
                    auto client = target;
                    ::ScreenToClient (hwnd, &client);
                    ::SendMessageW (hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM (client.x, client.y));
                    const auto dpi = host.getPeer()->getPlatformScaleFactor();
                    auto actual = atScale (dpi);
                    ::ClientToScreen (hwnd, &actual);
                    std::cout << "DPI " << dpi << " target " << target.x << "," << target.y
                              << " grip " << actual.x << "," << actual.y << "\n";
                    check (juce::approximatelyEqual (dpi, step < 0 ? upper.scale : lower.scale)
                           && std::abs (actual.x - target.x) <= 1 && std::abs (actual.y - target.y) <= 1,
                           "T5.S1a Title grip stays under the pointer on each DPI switch");
                }
                ::SendMessageW (hwnd, WM_LBUTTONUP, 0, MAKELPARAM (start.x, start.y));
                pumpWin32MessagesForTest();
            }
        }

        // Put the trigger on the opposite screen from its HWND in both directions.
        for (const bool onUpper : { true, false })
        {
            position (b.getY() - (onUpper ? 160 : 640));
            position (b.getY() - (onUpper ? 160 : 640));
            editor.setBounds (host.getLocalBounds());
            const auto ownerScale = host.getPeer()->getPlatformScaleFactor();
            const auto& target = onUpper ? upper : lower;
            const auto rect = juce::Rectangle<int> (180, onUpper ? 14 : host.getHeight() - 42, 112, 22);
            POINT origin { juce::roundToInt (rect.getX() * ownerScale), juce::roundToInt (rect.getY() * ownerScale) };
            ::ClientToScreen (hwnd, &origin);
            const auto area = host.localAreaToGlobal (rect);
            auto adjusted = area;
            const auto mon = y2k::ui::popup_guard::resolveAnchor (&host, adjusted);
            check (mon.topLeftPhysical == target.topLeftPhysical && adjusted.getWidth() > 0,
                   "T5.S2 Custom popups resolve the button display independently of their owner");
            juce::PopupMenu menu;
            for (int i = 1; i <= 5; ++i)
                menu.addItem (i, "Choice " + juce::String (i));
            auto options = juce::PopupMenu::Options().withTargetComponent (&host).withTargetScreenArea (area)
                                 .withMinimumWidth (140).withStandardItemHeight (24);
            menu.showMenuAsync (PinkXP::withFullScreenMenuArea (options, host), [] (int) {});
            pumpWin32MessagesForTest();
            auto* popup = juce::Component::getCurrentlyModalComponent();
            RECT native {};
            const bool found = popup && popup->getName() == "menu"
                               && ::GetWindowRect (static_cast<HWND> (popup->getWindowHandle()), &native);
            const auto distance = juce::jmin (std::abs (native.bottom - origin.y),
                std::abs (native.top - origin.y - juce::roundToInt (rect.getHeight() * ownerScale)));
            check (found && std::abs (native.left - origin.x) <= 2 && distance <= 3
                   && native.bottom - native.top >= juce::roundToInt (120 * target.scale)
                   && std::abs (popup->getPeer()->getPlatformScaleFactor() - target.scale) < 0.01,
                   onUpper ? "T5.S3 A lower-screen owner opens its menu on the upper display"
                           : "T5.S4 An upper-screen owner opens its menu on the lower display");
            juce::PopupMenu::dismissAllActiveMenus();
            pumpWin32MessagesForTest();

            // Use the real scroll host, including addToDesktop on the side
            // whose scale differs from the initial DPI of a new popup.
            PalettePanel palette;
            host.addAndMakeVisible (palette);
            palette.setSize (660, 698);
            const auto bounds = palette.floatingBoundsFor (adjusted, mon.logicalWorkArea);
            palette.setFloating (true, &host, bounds, &mon);
            pumpWin32MessagesForTest();
            auto* viewport = dynamic_cast<juce::Viewport*> (palette.getTopLevelComponent());
            RECT physical {};
            const bool created = viewport != nullptr && viewport->getName() == "paletteViewport"
                && ::GetWindowRect (static_cast<HWND> (viewport->getWindowHandle()), &physical);
            check (created && std::abs (physical.left - origin.x) <= 2
                   && std::abs (physical.right - physical.left - juce::roundToInt (bounds.getWidth() * target.scale)) <= 2
                   && std::abs (physical.bottom - physical.top - juce::roundToInt (bounds.getHeight() * target.scale)) <= 2
                   && physical.top >= mon.physicalWorkArea.getY() && physical.bottom <= mon.physicalWorkArea.getBottom(),
                   "T5.S5 Real palette uses the trigger monitor and restores its requested size");
            palette.setFloating (false);
            check (palette.getParentComponent() == &host, "T5.S6 Closing a floating palette restores its parent");
        }
        host.removeChildComponent (&editor);
        editor.setSize (1120, 680);
    }
}

// Opt-in because these borderless hosts cover each monitor. Run on an isolated
// Windows desktop. Compare native pixels, including the first WM_DPICHANGED.
void testPresetOnEachDisplay (ModuleWorkspace& workspace)
{
    if (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_POPUP_DISPLAYS", {}) != "1")
        return;

    const auto directory = juce::SystemStats::getEnvironmentVariable ("Y2KM_FILTER_SCREENSHOTS", {});
    const auto displays = juce::Desktop::getInstance().getDisplays().displays;
    juce::StringArray visited;
    for (const auto& display : displays)
    {
        const auto origin = display.topLeftPhysical;
        const auto label = juce::String (origin.x) + "_" + juce::String (origin.y);
        check (! visited.contains (label), "T5.D0 Unique display origin " + label);
        visited.add (label);
        const POINT inside { origin.x + 1, origin.y + 1 };
        MONITORINFO mi {};
        mi.cbSize = sizeof (mi);
        if (! ::GetMonitorInfoW (::MonitorFromPoint (inside, MONITOR_DEFAULTTONULL), &mi))
        {
            check (false, "T5.D Display found at " + label);
            continue;
        }

        juce::Component host, button;
        host.addAndMakeVisible (button);
        host.setBounds (display.userArea);
        host.addToDesktop (juce::ComponentPeer::windowIsTemporary);
        host.setVisible (true);
        const auto hwnd = static_cast<HWND> (host.getWindowHandle());
        const auto& work = mi.rcWork;
        ::SetWindowPos (hwnd, nullptr, work.left, work.top, work.right - work.left, work.bottom - work.top,
                        SWP_NOACTIVATE | SWP_NOZORDER);
        pumpWin32MessagesForTest();
        button.setBounds (host.getWidth() - 420, host.getHeight() - 30, 150, 22);
        const double scale = host.getPeer()->getPlatformScaleFactor();
        POINT expected { juce::roundToInt (button.getX() * scale), juce::roundToInt (button.getY() * scale) };
        ::ClientToScreen (hwnd, &expected);

        int selection = 0;
        y2k::ui::PresetAccordionPopup menu (workspace.buildPresetAccordionState(),
                                            [&] (int id) { selection = id; }, [] {});
        menu.showAtScreenAnchor (button.getScreenBounds(), &host);
        pumpWin32MessagesForTest();
        const auto popup = static_cast<HWND> (menu.getWindowHandle());
        RECT first {};
        ::GetWindowRect (popup, &first);
        const auto dx = first.left - expected.x;
        const auto gap = expected.y - first.bottom;
        std::cout << "Display " << label << " scale=" << scale
                  << " button=" << expected.x << "," << expected.y
                  << " popup=" << first.left << "," << first.top << " "
                  << first.right - first.left << "x" << first.bottom - first.top
                  << " offset=" << dx << " gap=" << gap << "\n";
        check (first.left >= work.left && first.top >= work.top && first.right <= work.right
               && first.bottom <= work.bottom && std::abs (dx) <= 2
               && std::abs (gap - juce::roundToInt (2.0 * scale)) <= 2,
               "T5.D1 Native popup meets the button on " + label);
        const auto header = menu.getGroupHeaderBoundsForTest (0);
        const bool clicked = ! header.isEmpty() && menu.getLocalBounds().contains (header.getCentre())
                          && sendRealDesktopPeerClick (menu, header.getCentre());
        pumpWin32MessagesForTest();
        RECT expanded {};
        ::GetWindowRect (popup, &expanded);
        const auto item = menu.getPresetItemBoundsForTest (0, 0);
        check (clicked && menu.getState().expandedGroupIndex == 0 && ::EqualRect (&first, &expanded)
               && ! item.isEmpty() && menu.getLocalBounds().contains (item),
               "T5.D2 Expand stays anchored and reveals items on " + label);
        if (directory.isNotEmpty())
            savePng (menu.createComponentSnapshot (menu.getLocalBounds()),
                     juce::File (directory).getChildFile ("monitor-" + label + ".png"));
        if (! item.isEmpty())
            sendRealDesktopPeerClick (menu, item.getCentre());
        pumpWin32MessagesForTest();
        check (menu.isDismissed() && selection != 0 && selection == menu.getState().groups.front().items.front().id,
               "T5.D3 Physical peer click selects and closes on " + label);
        menu.dismiss();
    }
}
#endif

void testPresetAccordionRealDesktopPeerClicks()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    if (ed == nullptr || ed->getWorkspace() == nullptr)
    {
        check (false, "T5.0 Standalone editor & workspace available for accordion regression");
        return;
    }
    ed->setSize (1120, 680);

   #if JUCE_WINDOWS
    testStraddlingEditor (*ed);
    testPresetOnEachDisplay (*ed->getWorkspace());
   #endif
    const auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    const auto userArea = (primary != nullptr) ? primary->userArea : juce::Rectangle<int> (0, 0, 1280, 720);
    const juce::Rectangle<int> anchor (userArea.getX() + 120, userArea.getY() + 60, 120, 24);

    auto makeClickEvent = [] (juce::Component& c, juce::Point<int> p)
    {
        auto ms = juce::Desktop::getInstance().getMainMouseSource();
        const auto pf = p.toFloat();
        return juce::MouseEvent (ms, pf, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &c, &c, juce::Time::getCurrentTime(),
                                 pf, juce::Time::getCurrentTime(), 1, false);
    };

    // ---- Phase A: 严格复刻 JUCE internalMouseUp 的双重派发（组件自身 + Desktop 全局监听器）----
    {
        bool dismissed = false;
        y2k::ui::PresetAccordionPopup popup (ed->getWorkspace()->buildPresetAccordionState(),
                                             [] (int) {}, [&] { dismissed = true; });
        popup.showAtScreenAnchor (anchor, ed.get());

        const auto hdr0 = popup.getGroupHeaderBoundsForTest (0);
        auto ev = makeClickEvent (popup, hdr0.getCentre());
        popup.mouseDown (ev);
        popup.getOutsideClickListenerForTest().mouseDown (ev);
        popup.mouseUp (ev);
        popup.getOutsideClickListenerForTest().mouseUp (ev);

        check (! hdr0.isEmpty()
               && popup.getState().expandedGroupIndex == 0
               && ! popup.isDismissed() && ! dismissed,
               "T5.1 Direct + Desktop-global dual mouseUp dispatch expands group 0 exactly once (no double-toggle)",
               "expanded=" + juce::String (popup.getState().expandedGroupIndex));
        popup.dismiss();
    }

   #if JUCE_WINDOWS
    // ---- Phase B: 真实 Win32 桌面 peer 消息（完整 JUCE HWNDComponentPeer 路径 + 全局监听器 + 消息泵）----
    {
        bool dismissed = false;
        int  selectedId = 0;
        y2k::ui::PresetAccordionPopup popup (ed->getWorkspace()->buildPresetAccordionState(),
                                             [&] (int id) { selectedId = id; },
                                             [&] { dismissed = true; });
        popup.showAtScreenAnchor (anchor, ed.get());
        pumpWin32MessagesForTest();

        const bool peerOk = popup.isOnDesktop() && popup.getPeer() != nullptr && popup.isDesktopPopup();
        check (peerOk, "T5.2 PresetAccordionPopup shows as real temporary desktop peer with Desktop global listener active");

        const int group0Items = (popup.getState().groups.size() > 0) ? (int) popup.getState().groups[0].items.size() : 0;
        const auto origin = popup.getScreenBounds().getPosition();
        const bool c0 = sendRealDesktopPeerClick (popup, popup.getGroupHeaderBoundsForTest (0).getCentre());
        pumpWin32MessagesForTest();
        check (c0 && popup.getState().expandedGroupIndex == 0 && ! popup.isDismissed() && ! dismissed
               && ! popup.getPresetItemBoundsForTest (0, 0).isEmpty() && group0Items >= 20,
               "T5.3 Real desktop-peer click on group 0 (>=20 items) STAYS expanded and popup remains visible",
               "expanded=" + juce::String (popup.getState().expandedGroupIndex)
               + " dismissed=" + juce::String (popup.isDismissed() ? 1 : 0)
               + " items=" + juce::String (group0Items));

        // With 20 items in group 0, scroll the list viewport down so group 1 header is visible before clicking.
        if (auto hdr1Before = popup.getGroupHeaderBoundsForTest (1); hdr1Before.getBottom() > popup.getHeight() - 8)
        {
            for (int ci = 0; ci < popup.getNumChildComponents(); ++ci)
            {
                if (auto* vp = dynamic_cast<juce::Viewport*> (popup.getChildComponent (ci)))
                {
                    vp->setViewPosition (0, vp->getViewPositionY() + (hdr1Before.getBottom() - popup.getHeight()) + 40);
                    pumpWin32MessagesForTest();
                    break;
                }
            }
        }

        juce::Thread::sleep (420); // 避免与上一击合并为双击
        const bool c1 = sendRealDesktopPeerClick (popup, popup.getGroupHeaderBoundsForTest (1).getCentre());
        pumpWin32MessagesForTest();
        check (c1 && popup.getState().expandedGroupIndex == 1 && popup.getState().getOpenGroupCount() == 1
               && ! popup.isDismissed() && ! dismissed,
               "T5.4 Real desktop-peer click on group 1 single-expands it (group 0 collapses)",
               "expanded=" + juce::String (popup.getState().expandedGroupIndex));

        int expectedId = 0;
        if (popup.getState().groups.size() > 1 && ! popup.getState().groups[1].items.empty())
            expectedId = popup.getState().groups[1].items[0].id;
        bool atTop = false;
        for (int i = 0; i < popup.getNumChildComponents(); ++i)
            if (auto* vp = dynamic_cast<juce::Viewport*> (popup.getChildComponent (i)))
            {
                const auto header = popup.getGroupHeaderBoundsForTest (1);
                const auto third = popup.getPresetItemBoundsForTest (1, 2);
                atTop = (header.getY() == vp->getY()
                         || vp->getViewArea().getBottom() == vp->getViewedComponent()->getHeight())
                        && vp->getBounds().contains (third);
            }
        check (atTop && popup.getScreenBounds().getPosition() == origin,
               "T5.4b Group scrolls to header or list end, exposing multiple presets without moving the peer");
        juce::Thread::sleep (420);
        const bool c2 = sendRealDesktopPeerClick (popup, popup.getPresetItemBoundsForTest (1, 0).getCentre());
        pumpWin32MessagesForTest();
        check (c2 && expectedId > 0 && selectedId == expectedId && popup.isDismissed()
               && dismissed && ! popup.isOnDesktop(), "T5.5 Mouse selection dismisses the desktop menu");

        selectedId = 0;
        y2k::ui::PresetAccordionPopup search (ed->getWorkspace()->buildPresetAccordionState(),
            [&] (int id) { selectedId = id; });
        search.showAtScreenAnchor (anchor, ed.get());
        search.setSearchQueryText (popup.getState().groups[1].items[0].label);
        search.keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        check (selectedId == expectedId && search.isDismissed() && ! search.isOnDesktop(),
               "T5.5b Enter on a search result applies once and closes the menu");
    }

    {
        bool dismissed = false;
        y2k::ui::PresetAccordionPopup popup (ed->getWorkspace()->buildPresetAccordionState(),
                                             [] (int) {}, [&] { dismissed = true; });
        popup.showAtScreenAnchor (anchor, ed.get());
        pumpWin32MessagesForTest();

        struct OutsideProbe final : public juce::Component
        {
            void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
        } outside;
        const auto popRc = popup.getScreenBounds();
        outside.setAlwaysOnTop (true);
        outside.setBounds (popRc.getRight() + 60, popRc.getY(), 160, 120);
        outside.addToDesktop (juce::ComponentPeer::windowIsTemporary);
        if (auto* p = outside.getPeer())
            if (p->getAvailableRenderingEngines().size() > 1)
                p->setCurrentRenderingEngine (0);
        outside.setVisible (true);
        outside.toFront (false);
        pumpWin32MessagesForTest();

        const bool c = sendRealDesktopPeerClick (outside, { 40, 40 });
        pumpWin32MessagesForTest();
        check (c && popup.isDismissed() && dismissed && ! popup.isOnDesktop(),
               "T5.6 Real desktop-peer click outside popup screen bounds dismisses cleanly",
               "c=" + juce::String (c ? 1 : 0)
               + " popDismissed=" + juce::String (popup.isDismissed() ? 1 : 0)
               + " cbDismissed=" + juce::String (dismissed ? 1 : 0)
               + " onDesktop=" + juce::String (popup.isOnDesktop() ? 1 : 0));
        outside.removeFromDesktop();
    }

    // Near the lower work-area edge the old algorithm flipped the menu as
    // soon as the group grew taller. Exercise a real upward-opening peer.
    {
        auto* ws = ed->getWorkspace();
        y2k::ui::PresetAccordionPopup menu (ws->buildPresetAccordionState(),
            [ws] (int id) { ws->handlePresetAccordionAction (id); });
        menu.showAtScreenAnchor (anchor.withY (userArea.getBottom() - 60), ed.get());
        pumpWin32MessagesForTest();
        const auto original = menu.getScreenBounds();
        menu.toggleGroupAt (1);
        const auto before = menu.getScreenBounds();
        const auto dir = juce::SystemStats::getEnvironmentVariable ("Y2KM_FILTER_SCREENSHOTS", {});
        if (dir.isNotEmpty())
            savePng (menu.createComponentSnapshot (menu.getLocalBounds()),
                     juce::File (dir).getChildFile ("preset-browse.png"));
        const auto originalId = ws->getActiveLayoutPresetId();
        const auto originalCount = ws->getNumModules();
        const auto& choices = menu.getState().groups[1].items;
        const bool clicked = sendRealDesktopPeerClick (menu, menu.getPresetItemBoundsForTest (1, 0).getCentre());
        pumpWin32MessagesForTest (8);
        // The expanded list now grows *up* into available space. The lower
        // edge next to the button must stay fixed, including at noninteger DPI.
        const auto room = original.getY() - userArea.getY() - 4;
        const bool grew = room <= 1 || before.getHeight() >= original.getHeight()
                          + juce::jmin (room - 1, PinkXP::ui (56));
        check (clicked && menu.isDismissed() && ! menu.isOnDesktop()
               && ws->getActiveLayoutPresetId() == choices[0].id && ws->isPresetRestoreBannerVisible()
               && grew && before.getX() == original.getX()
               && std::abs (before.getBottom() - original.getBottom()) <= 1 && userArea.contains (before),
               "T5.7 Upward menu grows above its fixed button edge and closes before layout change");

        auto* banner = ws->findChildWithID ("layout-restore-banner");
        auto* prev = dynamic_cast<juce::Button*> (banner ? banner->findChildWithID ("layout-previous") : nullptr);
        auto* next = dynamic_cast<juce::Button*> (banner ? banner->findChildWithID ("layout-next") : nullptr);
        auto step = [&] (juce::Button* btn, int id)
        {
            if (! btn || ! btn->isVisible() || btn->getBounds().isEmpty()) return false;
            btn->triggerClick();
            pumpWin32MessagesForTest (12);
            return ws->isPresetRestoreBannerVisible() && ws->getActiveLayoutPresetId() == id;
        };
        const bool forward = step (next, choices[1].id);
        const bool back = step (prev, choices[0].id);
        check (forward && back && ! next->getBounds().intersects (prev->getBounds()),
               "T5.8 Restore banner buttons advance and reverse in visible menu order");
        if (dir.isNotEmpty())
        {
            pushSyntheticMusicalAudio (proc);
            savePng (ed->createComponentSnapshot (ed->getLocalBounds()),
                     juce::File (dir).getChildFile ("mix-console.png"));
        }
        ed->setSize (320, 640);
        check (banner && prev && next && banner->getWidth() <= ws->getWidth()
               && banner->getLocalBounds().contains (next->getBounds())
               && banner->getLocalBounds().contains (prev->getBounds()) && prev->getWidth() >= 20,
               "T5.9 Both arrows stay reachable with the bottom toolbar collapsed");
        if (dir.isNotEmpty() && banner)
            savePng (banner->createComponentSnapshot (banner->getLocalBounds()),
                     juce::File (dir).getChildFile ("narrow-banner.png"));
        ws->onRestorePrePresetLayoutClicked();
        check (ws->getActiveLayoutPresetId() == originalId && ws->getNumModules() == originalCount,
               "T5.10 One restore returns to the layout before the entire browsing sequence",
               "before=" + juce::String (originalId) + "/" + juce::String (originalCount)
               + " restored=" + juce::String (ws->getActiveLayoutPresetId()) + "/" + juce::String (ws->getNumModules()));
        const auto all = ws->buildPresetAccordionState();
        const auto first = all.groups.front().items.front().id;
        const auto last  = all.groups.back().items.back().id;
        ws->onLayoutPresetChanged ((ModuleWorkspace::LayoutPreset) first);
        check (step (prev, last) && step (next, first),
               "T5.10b Arrows wrap between the first and last built-in without invoking utilities");
        ws->onRestorePrePresetLayoutClicked();
        ws->showShortCodeImportBanner ("Preview", "demo");
        check (prev && next && ! prev->isVisible() && ! next->isVisible(),
               "T5.11 Desk code confirmation never shows layout browsing buttons");
        ws->hidePresetRestoreBanner();
        menu.dismiss();

        namespace style = y2k::ui::skinMenu;
        using PinkXP::SkinId;
        const bool oldMatch = style::matchColours(), oldFollow = PinkXP::followsThemeIcon();
        const auto previousSkin = PinkXP::getCurrentSkin();
        const int pixel = PinkXP::getSkinVariant (SkinId::pinkXP), metal = PinkXP::getSkinVariant (SkinId::chrome);
        const auto oldPalette = PalettePanel::currentPalette();
        const auto layoutId = ws->getActiveLayoutPresetId();
        const auto moduleCount = ws->getNumModules();
        const auto backdrop = PinkXP::getBackdropMode();
        const auto click = [&] (const char* name)
        {
            auto* bar = ws->findChildWithID ("style-restore-banner");
            auto* b = dynamic_cast<juce::Button*> (bar ? bar->findChildWithID (name) : nullptr);
            if (! bar || ! bar->isVisible() || ! b || ! b->isVisible() || b->getBounds().isEmpty()) return false;
            b->triggerClick();
            pumpWin32MessagesForTest (5);
            return true;
        };
        auto custom = PinkXP::getCurrentThemeSpec();
        custom.hue = 137.f;
        custom.titleIcon = 7;
        custom.pattern = y2kpal::Pattern::PixelFlower;
        PinkXP::applyThemeFromSpec (custom, "Hand tuned");
        PinkXP::restoreSkin (SkinId::glass, 1, 1);
        PinkXP::restoreThemeIconMode (0);
        PalettePanel::clearPreviousPaletteSnapshotForTest();
        style::setMatchColours (false);
        const bool paired = ws->selectVisualStyle (style::matchColoursItem) && style::themePaletteSelected();
        const auto afterMatch = PinkXP::getAppearanceGeneration();
        check (paired && ws->selectVisualStyle (style::matchColoursItem) && ws->selectVisualStyle (4)
               && PinkXP::getAppearanceGeneration() == afterMatch && ! ws->isPresetRestoreBannerVisible()
               && PalettePanel::undoPreviousPalette() && ! PalettePanel::canUndoPreviousPalette()
               && ! style::matchColours() && PinkXP::getCurrentThemeSpec().canonicalEquals (custom),
               "T5.11a Theme palette applies once without a banner and undo restores manual colour mode");
        style::setMatchColours (true);
        const auto pixelClassic = style::choiceId (SkinId::pixelClassic, 0);
        bool ordered = ws->selectVisualStyle (pixelClassic) && PinkXP::getCurrentSkin() == SkinId::pixelClassic;
        const auto firstStyleBounds = ws->visiblePresetBannerBounds();
        ordered &= ! firstStyleBounds.isEmpty();
        for (int id : { style::classic, style::luna, style::silver, style::mercury, 3, 4, 5, 6,
                         30, 31, 32, 33, 34, 35, 36, 37, 38, pixelClassic })
        {
            ordered &= click ("style-next") && style::currentChoice() == id;
            ordered &= PinkXP::getCurrentThemeSpec().titleIcon == 7 && ! PinkXP::followsThemeIcon();
        }
        ordered &= click ("style-previous") && style::currentChoice() == 38;
        ws->setHideRestoreBannerForCapture (true);
        ordered &= ws->visiblePresetBannerBounds().isEmpty();
        ws->setHideRestoreBannerForCapture (false);
        check (ordered && ! ws->visiblePresetBannerBounds().isEmpty(),
               "T5.11b Both directions wrap through eighteen finishes in menu order, respecting icon and capture mode");
        check (click ("style-restore") && ! ws->isPresetRestoreBannerVisible()
               && PinkXP::getCurrentSkin() == SkinId::glass && PinkXP::getSkinVariant (SkinId::pinkXP) == 1
               && PinkXP::getSkinVariant (SkinId::chrome) == 1 && PinkXP::getCurrentThemeSpec().canonicalEquals (custom)
               && PinkXP::getCustomThemeName() == "Hand tuned" && ! PalettePanel::canUndoPreviousPalette()
               && ws->getActiveLayoutPresetId() == layoutId && ws->getNumModules() == moduleCount
               && PinkXP::getBackdropMode() == backdrop,
               "T5.11c One click restores the original custom palette and both remembered variants without touching layout");
        style::setMatchColours (false);
        check (ws->selectVisualStyle (style::silver) && click ("style-next")
               && click ("style-close") && PinkXP::getCurrentThemeSpec().canonicalEquals (custom)
               && style::currentChoice() == style::mercury && ! ws->isPresetRestoreBannerVisible(),
               "T5.11d Disabling colour matching preserves edits and closing keeps the selected style");
        style::setMatchColours (true);
        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        PinkXP::applyPresetDecor (y2kpal::Pattern::Hearts, 0);
        const auto decorated = PinkXP::getCurrentThemeSpec();
        check (ws->selectVisualStyle (3) && click ("style-restore")
               && PinkXP::getCurrentThemeId() == PinkXP::ThemeId::starlight
               && PinkXP::getPresetDecor().titleIconIndex == 0 && PinkXP::getCurrentThemeSpec().canonicalEquals (decorated),
               "T5.11e Style restore preserves built-in identity and the first manual icon");
        ws->selectVisualStyle (4);
        ws->showShortCodeImportBanner ("Replacement", "example");
        check (ws->isShortCodeImportBannerVisible() && ! click ("style-next") && ! click ("style-restore")
               && ! ws->canRestoreVisualStyle() && ! ws->selectVisualStyle (style::restoreStyleItem),
               "T5.11f Replacing a preview with a desk code drops the previous controls");
        ws->hidePresetRestoreBanner();
        ws->selectVisualStyle (3);
        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        check (! ws->isPresetRestoreBannerVisible() && ! ws->canRestoreVisualStyle(),
               "T5.11g An explicit colour change cancels stale style restore");

        PinkXP::restoreSkin (SkinId::glass, 1, 1);
        PinkXP::applyThemeFromSpec (custom, "Before preview");
        PalettePanel::clearPreviousPaletteSnapshotForTest();
        const bool tried = ws->selectVisualStyle (style::classic) && ws->selectVisualStyle (style::silver)
                        && click ("style-next") && style::currentChoice() == style::mercury;
        ws->hidePresetRestoreBanner(); // the same path as the 8.5 second timeout
        PinkXP::notifyThemeSubscribers(); // a font refresh does not edit the theme
        check (tried && ! ws->isPresetRestoreBannerVisible() && ws->canRestoreVisualStyle()
               && ws->selectVisualStyle (style::restoreStyleItem) && ! ws->canRestoreVisualStyle()
               && ! ws->selectVisualStyle (style::restoreStyleItem)
               && PinkXP::getCurrentSkin() == SkinId::glass && PinkXP::getSkinVariant (SkinId::pinkXP) == 1
               && PinkXP::getSkinVariant (SkinId::chrome) == 1 && PinkXP::getCustomThemeName() == "Before preview"
               && PinkXP::getCurrentThemeSpec().canonicalEquals (custom) && ! PinkXP::followsThemeIcon()
               && ! PalettePanel::canUndoPreviousPalette(),
               "T5.11h Menu restore survives timeout and reverts the whole menu and arrow visit exactly once");

        PinkXP::restoreSavedSkin (0, -1, 1);
        const bool legacy = ws->selectVisualStyle (style::legacyPixelItem) && style::currentChoice() == pixelClassic
                         && PinkXP::getCurrentThemeSpec().canonicalEquals (custom) && style::matchColours()
                         && ! PalettePanel::canUndoPreviousPalette();
        ws->hidePresetRestoreBanner();
        check (legacy && ws->selectVisualStyle (style::restoreStyleItem) && style::currentChoice() == style::classic
               && PinkXP::getCurrentThemeSpec().canonicalEquals (custom) && ! PinkXP::followsThemeIcon(),
               "T5.11i Ambiguous saved ID 0 has a reversible legacy pixel shortcut independent of colour matching");

        ws->selectVisualStyle (4);
        ws->hidePresetRestoreBanner();
        const auto secondVisit = PinkXP::getCurrentThemeSpec();
        ws->selectVisualStyle (5);
        ws->hidePresetRestoreBanner();
        check (ws->selectVisualStyle (style::restoreStyleItem) && style::currentChoice() == 4
               && PinkXP::getCurrentThemeSpec().canonicalEquals (secondVisit),
               "T5.11j A new visit after timeout restores its own starting point");

        const auto unavailable = [&]()
        {
            return ! ws->canRestoreVisualStyle() && ! ws->selectVisualStyle (style::restoreStyleItem);
        };
        ws->selectVisualStyle (3);
        ws->hidePresetRestoreBanner();
        PinkXP::applyThemeFromSpec (PinkXP::getCurrentThemeSpec(), "Independently renamed");
        bool invalidated = unavailable() && PinkXP::getCustomThemeName() == "Independently renamed";
        ws->selectVisualStyle (4);
        ws->hidePresetRestoreBanner();
        PinkXP::restoreThemeIconMode (1);
        invalidated &= unavailable() && PinkXP::followsThemeIcon();
        ws->selectVisualStyle (3);
        ws->hidePresetRestoreBanner();
        PinkXP::restoreSavedSkin ((int) SkinId::modern, -1, -1); // same appearance in another document
        invalidated &= unavailable();
        ws->selectVisualStyle (4);
        ws->hidePresetRestoreBanner();
        ws->setActiveLayoutPresetId (layoutId);
        invalidated &= unavailable();
        check (invalidated, "T5.11k Hidden restore is invalid after palette, icon, document or layout edits");

        PinkXP::restoreSkin (SkinId::glass, 1, 1);
        PinkXP::restoreThemeIconMode (0);
        PinkXP::applyThemeFromSpec (custom, "Before strip");
        PalettePanel::clearPreviousPaletteSnapshotForTest();
        bool strip = ! ws->previewVisualPalette (PinkXP::ThemeId::custom)
                  && ! ws->previewVisualStyle (0) && ! ws->canRestoreVisualStyle()
                  && ws->previewVisualPalette (PinkXP::ThemeId::jungle) && ! style::matchColours()
                  && ws->previewVisualStyle (style::classic) && ! ws->isPresetRestoreBannerVisible()
                  && style::fixedPaletteSelected (PinkXP::ThemeId::jungle)
                  && ws->previewVisualStyle (style::matchColoursItem) && style::themePaletteSelected()
                  && ws->previewVisualStyle (style::silver)
                  && style::themePaletteSelected()
                  && ws->previewVisualPalette (PinkXP::ThemeId::starlight)
                  && PinkXP::getCurrentThemeId() == PinkXP::ThemeId::starlight
                  && PinkXP::getCurrentThemeSpec().titleIcon == 7 && ! PinkXP::followsThemeIcon()
                  && ! ws->isPresetRestoreBannerVisible() && ws->canRestoreVisualStyle();
        ws->finishVisualPreview();
        strip &= ws->isPresetRestoreBannerVisible();
        ws->hidePresetRestoreBanner();
        check (strip && ws->selectVisualStyle (style::restoreStyleItem)
               && PinkXP::getCurrentSkin() == SkinId::glass && PinkXP::getSkinVariant (SkinId::pinkXP) == 1
               && PinkXP::getSkinVariant (SkinId::chrome) == 1 && PinkXP::getCustomThemeName() == "Before strip"
               && PinkXP::getCurrentThemeSpec().canonicalEquals (custom) && ! PalettePanel::canUndoPreviousPalette(),
               "T5.11l Strip preview groups palettes and styles, shows the banner only on finish and restores once");
        style::setMatchColours (false);
        const bool quiet = ws->previewVisualStyle (style::luna) && ws->previewVisualStyle (style::legacyPixelItem)
                        && style::currentChoice() == pixelClassic && ! PalettePanel::canUndoPreviousPalette()
                        && ws->previewVisualPalette (PinkXP::ThemeId::cyberLilac)
                        && ! ws->isPresetRestoreBannerVisible() && ws->previewVisualStyle (style::restoreStyleItem);
        ws->finishVisualPreview();
        check (quiet && ! ws->isPresetRestoreBannerVisible() && ! ws->canRestoreVisualStyle()
               && ! PalettePanel::canUndoPreviousPalette() && PinkXP::getCurrentSkin() == SkinId::glass
               && PinkXP::getCurrentThemeSpec().canonicalEquals (custom) && ! style::matchColours(),
               "T5.11m The strip can restore before closing and explicit swatches work with matching off");
        PinkXP::restoreSkin (previousSkin, pixel, metal);
        PinkXP::restoreThemeIconMode (oldFollow ? 1 : 0);
        PalettePanel::restorePalette (oldPalette, false);
        style::setMatchColours (oldMatch);
    }

    // Use the workspace's own peer, including its asynchronous action handler.
    // The next press must land on the same tool even on an initially empty desk.
    {
        using Popup = y2k::ui::PresetAccordionPopup;
        using Icon = y2k::ui::PresetAccordionIcon;
        auto* ws = ed->getWorkspace();
        ws->setLayoutLocked (false);
        juce::Random rng (123);
        ws->replaceCanvasModules (false, rng);
        ws->resetUndoHistory();
        ws->openPresetAccordionPopup();
        pumpWin32MessagesForTest();
        juce::Component::SafePointer<Popup> menu;
        auto& desktop = juce::Desktop::getInstance();
        for (int i = 0; i < desktop.getNumComponents(); ++i)
            if (auto* p = dynamic_cast<Popup*> (desktop.getComponent (i)))
                if (! p->isDismissed()) menu = p;
        bool repeated = menu != nullptr && ws->getNumModules() == 0;
        if (menu != nullptr)
        {
            const auto initial = menu->getScreenBounds();
            const auto button = menu->getUtilityBoundsForTest (Icon::fillCanvas);
            for (int i = 1; repeated && i <= 3; ++i)
            {
                repeated = ! button.isEmpty() && sendRealDesktopPeerClick (*menu, button.getCentre());
                pumpWin32MessagesForTest (5);
                repeated &= menu != nullptr && ! menu->isDismissed() && menu->isOnDesktop()
                         && menu->getScreenBounds() == initial
                         && menu->getUtilityBoundsForTest (Icon::fillCanvas) == button
                         && ws->getNumModules() > 0 && ws->getUndoDepth() == i;
            }
            if (menu != nullptr)
            {
                const auto& tools = menu->getState().utilityItems;
                repeated &= std::any_of (tools.begin(), tools.end(), [] (const auto& item)
                    { return item.icon == Icon::clearCanvas && item.enabled; });
                menu->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                pumpWin32MessagesForTest();
            }
        }
        check (repeated && (menu == nullptr || menu->isDismissed()) && ws->undo() && ws->getUndoDepth() == 2
               && ws->undo() && ws->undo() && ws->getNumModules() == 0,
               "T5.11n Random Fill repeats at the same screen position, Escape closes, each click undoes separately");
        ws->closePresetAccordionPopup();
    }
   #else
    check (true, "T5.2 Non-Windows real desktop-peer click regression skipped cleanly");
   #endif

    ed.reset();
    {
        ScopedVst3Wrapper host;
        Y2KmeterAudioProcessor daw;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> plugin (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (daw.createEditor()));
        auto* workspace = plugin ? plugin->getWorkspace() : nullptr;
        int players = 0, utilities = 0, scopes = 0;
        if (workspace != nullptr)
        {
            workspace->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::fullModuleTestBench);
            for (int i = 0; i < workspace->getNumModules(); ++i)
                if (auto* m = workspace->getModule (i))
                {
                    const auto type = m->getModuleType();
                    players   += type == ModuleType::winampPlayer ? 1 : 0;
                    utilities += type == ModuleType::utility ? 1 : 0;
                    scopes    += type == ModuleType::oscilloscope ? 1 : 0;
                }
        }
        check (workspace && workspace->getNumModules() == 25 && players == 0 && utilities == 2 && scopes == 3,
               "T5.12 Plugin test bench replaces the standalone player with a clock");
        int tempos = 0, clocks = 0, stopwatches = 0;
        players = 0;
        if (workspace != nullptr)
        {
            workspace->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::fullAllInOne);
            for (int i = 0; i < workspace->getNumModules(); ++i)
                if (auto* m = workspace->getModule (i))
                {
                    const auto type = m->getModuleType();
                    players += type == ModuleType::winampPlayer ? 1 : 0;
                    tempos += type == ModuleType::tempoKey ? 1 : 0;
                    if (type == ModuleType::utility)
                    {
                        clocks += m->getParamValue ("tool") == 5.0 ? 1 : 0;
                        stopwatches += m->getParamValue ("tool") == 2.0 ? 1 : 0;
                    }
                }
        }
        check (workspace && workspace->getNumModules() == 23 && players == 0 && tempos == 1
               && clocks == 1 && stopwatches == 1,
               "T5.13 Plugin all-in-one uses a stopwatch alongside its existing clock and tempo display");
    }
}

// ==========================================================
// T4: 新增精细化 zh-CN.lang 词条 100% 翻译覆盖
// ==========================================================
void testRefinementI18nCoverage()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    const char* const keys[] = {
        "OBS Capture Help...",
        "Y2K METER // OBS CAPTURE HELP",
        "Quick Setup",
        "Lock Window Size",
        "Lock Window Size (Prevent Accidental Resize)",
        "Lock Window Size (Prevent Resize & Keep Full FPS)",
        "Normal",
        "OBS 3-Step Plain-Language Guide",
        "Show Album Art",
        "Cover Style: Spinning Vinyl",
        "No Track",
        "DROP LOGO",
        "e.g. 128",
        "e.g. Am",
        "Normal Backdrop",
        "Green Screen (#00FF00)",
        "Transparent Backdrop",
        "[Test: Preview Review Banner]",
        "Review banner preview closed (settings unchanged)",
        "Switched to True Transparent - check Allow Transparency in OBS.",
        "Switched to Green Screen #00FF00 - add Chroma Key filter in OBS.",
        "Window size locked - click again anytime to unlock."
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
    check (missing == 0, "T4.1 All refinement zh-CN.lang translations present",
           missing > 0 ? ("first missing: " + firstMissing) : juce::String());
}

// ==========================================================
// T6: Round 3 Directive 4 —— 所有布局预设（含 3 套 9:16 竖屏套框）严格只改布局！
//     绝不改动用户当前的主题色、视觉皮肤、背景模式或底栏隐藏状态！
// ==========================================================
void testAllLayoutPresetsPreserveThemeSkinBackdropAndChrome()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    if (ed == nullptr || ed->getWorkspace() == nullptr)
    {
        check (false, "T6.0 Standalone Editor available for layout-only preset regression");
        return;
    }
    ed->setSize (1120, 680);
    ed->resized();

    auto* ws = ed->getWorkspace();

    // Case A: 自定义非默认主题 (starlight) + 非默认皮肤 (crt) + normal 背景 + 底栏可见
    PinkXP::applyTheme (PinkXP::ThemeId::starlight);
    PinkXP::applySkin (PinkXP::SkinId::crt);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    ed->setChromeVisible (true);

    const ModuleWorkspace::LayoutPreset allPresets[] = {
        ModuleWorkspace::LayoutPreset::verticalCyberBeat,
        ModuleWorkspace::LayoutPreset::verticalCrtUnderground,
        ModuleWorkspace::LayoutPreset::verticalMinimalVocal,
        ModuleWorkspace::LayoutPreset::defaultGrid,
        ModuleWorkspace::LayoutPreset::mixingConsole,
        ModuleWorkspace::LayoutPreset::vocalPodcast
    };
    bool caseAOk = true;
    juce::String caseADetail;
    for (auto lp : allPresets)
    {
        if (ws->onLayoutPresetChanged)
            ws->onLayoutPresetChanged (lp);
        if (PinkXP::getCurrentThemeId() != PinkXP::ThemeId::starlight
            || PinkXP::getCurrentSkin() != PinkXP::SkinId::crt
            || PinkXP::getBackdropMode() != PinkXP::BackdropMode::normal
            || ! ed->isChromeVisible())
        {
            caseAOk = false;
            caseADetail = "mutated on LayoutPreset=" + juce::String ((int) lp);
            break;
        }
    }
    for (auto vid : { y2k::preset::VerticalFramePresetId::cyberBeat,
                      y2k::preset::VerticalFramePresetId::crtUnderground,
                      y2k::preset::VerticalFramePresetId::minimalVocal })
    {
        ed->applyVerticalFramePreset (vid);
        if (PinkXP::getCurrentThemeId() != PinkXP::ThemeId::starlight
            || PinkXP::getCurrentSkin() != PinkXP::SkinId::crt
            || PinkXP::getBackdropMode() != PinkXP::BackdropMode::normal
            || ! ed->isChromeVisible())
        {
            caseAOk = false;
            caseADetail = "mutated on applyVerticalFramePreset=" + juce::String ((int) vid);
            break;
        }
    }
    check (caseAOk,
           "T6.1 All 9:16 & standard presets preserve user Theme (starlight), Skin (crt), Backdrop (normal) & visible Chrome",
           caseADetail);

    // Case B: 自定义非默认主题 (voidGrey) + 皮肤 (neon) + 绿幕背景 + 底栏隐藏 -> 套用 3 套 9:16 同样纹丝不动！
    PinkXP::applyTheme (PinkXP::ThemeId::voidGrey);
    PinkXP::applySkin (PinkXP::SkinId::neon);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
    ed->setChromeVisible (false);

    bool caseBOk = true;
    for (auto lp : { ModuleWorkspace::LayoutPreset::verticalCyberBeat,
                     ModuleWorkspace::LayoutPreset::verticalCrtUnderground,
                     ModuleWorkspace::LayoutPreset::verticalMinimalVocal })
    {
        if (ws->onLayoutPresetChanged)
            ws->onLayoutPresetChanged (lp);
        if (PinkXP::getCurrentThemeId() != PinkXP::ThemeId::voidGrey
            || PinkXP::getCurrentSkin() != PinkXP::SkinId::neon
            || PinkXP::getBackdropMode() != PinkXP::BackdropMode::greenScreen
            || ed->isChromeVisible())
        {
            caseBOk = false;
            break;
        }
    }
    check (caseBOk,
           "T6.2 All 3 9:16 presets preserve user Theme (voidGrey), Skin (neon), Backdrop (greenScreen) & hidden Chrome");

    // 还原全局样式以免影响后续测试
    ed->setChromeVisible (true);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    ed.reset();
}

// ==========================================================
// 导出 3 套官方 9:16 竖屏套框到本地目录（无 CTRL+SHIFT+O 术语）
// ==========================================================
void exportOfficialVerticalPackages (const juce::File& outDir)
{
    using namespace y2k::preset;
    outDir.createDirectory();
    loadFreshLanguageAndTypeface ("en");

    const VerticalFramePresetId ids[3] = {
        VerticalFramePresetId::cyberBeat,
        VerticalFramePresetId::crtUnderground,
        VerticalFramePresetId::minimalVocal
    };

    for (auto id : ids)
    {
        const auto& meta   = getVerticalFramePresetMeta (id);
        const auto pkg     = buildOfficialVerticalPresetPackage (id);
        const auto preview = renderVerticalFrameWorkshopPreview (id, pkg, 800, 450);
        const auto pkgDir  = outDir.getChildFile (meta.slug);

        juce::String err;
        juce::File actualPreview;
        const bool ok = writePackageToDirectory (pkg, pkgDir, err)
                     && savePreviewImageUnderLimit (preview, pkgDir.getChildFile ("preview.png"), actualPreview, err);
        std::cout << (ok ? "[EXPORT OK] " : "[EXPORT FAIL] ")
                  << pkgDir.getFullPathName()
                  << (ok ? "" : (" :: " + err)) << "\n";
    }
}

// ==========================================================
// Round 1 6 张真实离屏视觉验收截图生成器（--dump-refinement-screenshots <dir>）
// ==========================================================
void dumpRefinementScreenshots (const juce::File& outDir)
{
    outDir.createDirectory();
    WinampModule::setStickyProfileEnabled (false);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);
    WinampModule::setSuppressDialogsForTest (true);

    constexpr int kW = 1120;
    constexpr int kH = 680;

    auto dismissOnboardingIfOpen = [] (Y2KmeterAudioProcessorEditor& ed)
    {
        for (int i = 0; i < ed.getNumChildComponents(); ++i)
        {
            if (auto* ov = dynamic_cast<y2k::onboarding::OnboardingCoachOverlay*> (ed.getChildComponent (i)))
            {
                // Esc opens skip confirmation, Enter confirms -> runs clean complete/skip teardown
                ov->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
                break;
            }
        }
    };

    // ----------------------------------------------------------
    // Shot 1: 01_preset_accordion_and_daw_rec_fix_zh.png
    //   [5] DAW Screen-Rec 1120x680 无裁切修复 + Single-Expand PresetAccordionPopup 展开 1 组
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->setSize (1200, 280);
            ed->applyOnboardingScenarioAndStartGuide (y2k::onboarding::Scenario::dawRecording);
            dismissOnboardingIfOpen (*ed);
            ed->setSize (kW, kH);
            ed->resized();

            if (auto* ws = ed->getWorkspace())
            {
                for (int i = 0; i < ws->getNumModules(); ++i)
                {
                    if (auto* tc = dynamic_cast<TrackCardModule*> (ws->getModule (i)))
                    {
                        tc->setTrackTitle (juce::String::fromUTF8 ("星际回响 (FL Studio VIP)"));
                        tc->setProducerCredit ("PROD. BY @ISAAC");
                        tc->setCustomBpm ("142");
                        tc->setCustomKey ("C#m");
                        tc->setCustomCoverImage (makeVividCoverArt());
                        HostPlayheadSnapshot ph;
                        ph.valid = true; ph.isPlaying = true; ph.bpm = 142.0;
                        ph.timeSigNumerator = 4; ph.timeSigDenominator = 4; ph.ppqPosition = 65.25;
                        tc->setPlayheadOverrideForTest (true, ph);
                    }
                }
            }

            // 构造真实 PresetAccordionPopup 桌面 peer，并通过「真实 Win32 鼠标消息」点击展开第 0 组「日常与桌面」
            y2k::ui::PresetAccordionPopup popup (ed->getWorkspace()->buildPresetAccordionState(), [](int) {});
            {
                const auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
                const auto ua = (primary != nullptr) ? primary->userArea : juce::Rectangle<int> (0, 0, 1280, 720);
                popup.showAtScreenAnchor ({ ua.getX() + 120, ua.getY() + 60, 120, 24 }, ed.get());
                pumpWin32MessagesForTest();
                if (! sendRealDesktopPeerClick (popup, popup.getGroupHeaderBoundsForTest (0).getCentre()))
                    popup.toggleGroupAt (0);
                pumpWin32MessagesForTest();
            }
            const juce::Point<int> popSz { popup.getWidth(), popup.getHeight() };
            std::cout << "[SHOT01] accordion expandedGroupIndex=" << popup.getState().expandedGroupIndex
                      << " dismissed=" << (popup.isDismissed() ? 1 : 0) << "\n";

            const auto img = captureEditorLive (proc, *ed, kW, kH, {}, [&] (juce::Graphics& g)
            {
                const int px = 528;
                const int py = kH - 42 - popSz.y;
                PinkXP::drawHardShadow (g, { px, py, popSz.x, popSz.y }, 4);
                juce::Image popImg (juce::Image::ARGB, popSz.x, popSz.y, true, juce::SoftwareImageType {});
                {
                    juce::Graphics pg (popImg);
                    popup.paintEntireComponent (pg, true);
                }
                g.setOpacity (1.0f);
                g.drawImageAt (popImg, px, py);
            });
            savePng (img, outDir.getChildFile ("01_preset_accordion_and_daw_rec_fix_zh.png"));
            popup.dismiss();
            ed.reset();
        }
    }

    // ----------------------------------------------------------
    // Shot 2: 02_winamp_cover_deck_merged_zh.png
    //   WinampModule 4 仓融合形态（Main + EQ + Playlist + 磁吸第 4 仓 ART 旋转黑胶 + SMTC 封面/来源徽章）
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            auto& svc = y2k::media::SystemMediaService::getInstance();
            y2k::media::SystemMediaSnapshot snap;
            snap.active        = true;
            snap.playing       = true;
            snap.title         = juce::String::fromUTF8 ("Plastic Love (1984 Remaster)");
            snap.artist        = juce::String::fromUTF8 ("竹内まりや");
            snap.sourceAppName = "cloudmusic.exe";
            snap.artwork       = makeVividCoverArt();
            snap.artworkGen    = 1u;
            snap.positionSec   = 68.0;
            snap.durationSec   = 295.0;
            svc.setMockSnapshotOverride (true, snap);

            ed->setSize (kW, kH);
            ed->resized();
            if (auto* ws = ed->getWorkspace())
                if (ws->onLayoutPresetChanged)
                    ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);

            // WinampModule 是常驻独立浮窗 (requiresAlwaysFloating == true)，在主画布之上居中合成其 4 仓实时形态
            // （Main + EQ + Playlist + 磁吸第 4 仓 ART 旋转黑胶 + 专辑封面 + NETEASE 来源徽章）
            WinampModule wMod;
            wMod.setFollowSystemPlaying (true);
            wMod.setShowCoverDeck (true, false);
            wMod.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
            // 逻辑总尺寸: Main(275x116) + EQ(275x116) + Playlist(275x116) + Cover(116x116 at right of Main) = 391x348
            // 以 1.5x 渲染 (587x522) 保证所有字形、ART 按钮、旋转黑胶和封面像素清晰锐利！
            const int winampW = 588;
            const int winampH = 524;
            wMod.setBounds (0, 0, winampW, winampH);
            wMod.resized();

            const auto img = captureEditorLive (proc, *ed, kW, kH, {}, [&] (juce::Graphics& g)
            {
                g.setColour (juce::Colours::black.withAlpha (0.28f));
                g.fillRect (0, 0, kW, kH);
                const int wx = (kW - winampW) / 2;
                const int wy = (kH - winampH) / 2 - 10;
                juce::Image wImg (juce::Image::ARGB, winampW, winampH, true, juce::SoftwareImageType {});
                {
                    juce::Graphics wg (wImg);
                    wMod.paintEntireComponent (wg, true);
                }
                g.setOpacity (1.0f);
                g.drawImageAt (wImg, wx, wy);
            });
            savePng (img, outDir.getChildFile ("02_winamp_cover_deck_merged_zh.png"));
            svc.setMockSnapshotOverride (false);
            ed.reset();
        }
    }

    // ----------------------------------------------------------
    // Shot 3: 03_track_card_manual_bpm_key_zh.png
    //   TrackCard 手动 BPM/Key 胶囊 + 展开齿轮 Card 设置抽屉（手动输入 BPM/调性 + 自动识别默认关）
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->setSize (kW, kH);
            ed->applyOnboardingScenarioAndStartGuide (y2k::onboarding::Scenario::dawRecording);
            dismissOnboardingIfOpen (*ed);
            ed->setSize (kW, kH);
            ed->resized();

            TrackCardModule* targetCard = nullptr;
            if (auto* ws = ed->getWorkspace())
            {
                for (int i = 0; i < ws->getNumModules(); ++i)
                {
                    if (auto* tc = dynamic_cast<TrackCardModule*> (ws->getModule (i)))
                    {
                        targetCard = tc;
                        tc->setTrackTitle (juce::String::fromUTF8 ("赛博午夜 / Midnight Tape"));
                        tc->setProducerCredit ("PROD. BY @ISAAC");
                        tc->setCustomBpm ("142");
                        tc->setCustomKey ("C#m");
                        tc->setCustomCoverImage (makeVividCoverArt());
                        HostPlayheadSnapshot ph;
                        ph.valid = true; ph.isPlaying = true; ph.bpm = 128.0;
                        ph.timeSigNumerator = 4; ph.timeSigDenominator = 4; ph.ppqPosition = 49.0;
                        tc->setPlayheadOverrideForTest (true, ph);
                    }
                }
            }

            const auto img = captureEditorLive (proc, *ed, kW, kH, [&]()
            {
                if (targetCard != nullptr)
                {
                    targetCard->setControlPanelOpen (true);
                    targetCard->refreshControlPanel();
                }
            });
            savePng (img, outDir.getChildFile ("03_track_card_manual_bpm_key_zh.png"));
            ed.reset();
        }
    }

    // ----------------------------------------------------------
    // Shot 4: 04_obs_simple_guide_dialog_zh.png
    //   极简 1 页「OBS 采集帮助」弹窗（无 .txt/WebSocket/Ctrl+Shift+O 术语）
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->setSize (kW, kH);
            if (auto* ws = ed->getWorkspace())
                if (ws->onLayoutPresetChanged)
                    ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);

            y2k::obs::ObsGuideState st;
            st.activeBackdrop   = PinkXP::BackdropMode::transparent;
            st.windowSizeLocked = true;
            y2k::obs::ObsGuideCallbacks cb;
            cb.queryState = [&]() { return st; };
            y2k::obs::ObsGuideContent guide (cb);
            const auto gsz = guide.computeRequiredSize();
            guide.setBounds (0, 0, gsz.x, gsz.y);
            guide.resized();

            const auto img = captureEditorLive (proc, *ed, kW, kH, {}, [&] (juce::Graphics& g)
            {
                g.setColour (juce::Colours::black.withAlpha (0.38f));
                g.fillRect (0, 0, kW, kH);
                const int gx = (kW - gsz.x) / 2;
                const int gy = (kH - gsz.y) / 2;
                PinkXP::drawHardShadow (g, { gx, gy, gsz.x, gsz.y }, 6);
                juce::Image dImg (juce::Image::ARGB, gsz.x, gsz.y, true, juce::SoftwareImageType {});
                {
                    juce::Graphics dg (dImg);
                    guide.paintEntireComponent (dg, true);
                }
                g.setOpacity (1.0f);
                g.drawImageAt (dImg, gx, gy);
            });
            savePng (img, outDir.getChildFile ("04_obs_simple_guide_dialog_zh.png"));
            ed.reset();
        }
    }

    // ----------------------------------------------------------
    // Shot 5: 05_onboarding_manual_transparent_guide_zh.png
    //   动手引导 Step 3/3（聚光灯高亮底栏「风格 / SKIN」，教用户自己切透明与恢复，绝不自动切换）
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->setSize (kW, kH);
            ed->applyOnboardingScenarioAndStartGuide (y2k::onboarding::Scenario::pixelPet);
            for (int i = 0; i < ed->getNumChildComponents(); ++i)
            {
                if (auto* ov = dynamic_cast<y2k::onboarding::OnboardingCoachOverlay*> (ed->getChildComponent (i)))
                {
                    ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // 1 -> 2 (adds VirtuPet)
                    ov->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)); // 2 -> 3 (hands-on SKIN spotlight)
                    break;
                }
            }
            const auto img = captureEditorLive (proc, *ed, kW, kH);
            savePng (img, outDir.getChildFile ("05_onboarding_manual_transparent_guide_zh.png"));
            ed.reset();
        }
    }

    // ----------------------------------------------------------
    // Shot 6: 06_transparent_pin_desktop_and_review_banner_zh.png
    //   Transparent + Pin-to-Desktop（自动回退顶层 aboveDesktopShell 保留真透明穿底，零 WS_CHILD 黑底）
    //   + Steam 好评引导条测试预览模式（showSteamReviewBanner(true)，绝不写 reviewPromptShown）
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->setSize (kW, kH);
            if (auto* ws = ed->getWorkspace())
                if (ws->onLayoutPresetChanged)
                    ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);

            PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
            ed->showSteamReviewBanner (true);
            ed->resized();

            // 1) 真实离屏软件渲染透明 Editor（保留每像素 Alpha 通道，验证无黑底实块）
            const auto edImg = captureEditorLive (proc, *ed, kW, kH);

            // 2) 将透明 Editor 真实 Alpha 合成到经典 Y2K 桌面壁纸 + 桌面图标上（直证 Transparent+Pin 桌面穿底效果）
            juce::Image desk (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (desk);
                // 经典深靛青像素网格桌面壁纸（硬色块 + 网格线，零渐变、零柔化）
                g.fillAll (juce::Colour (0xff122436));
                g.setColour (juce::Colour (0xff1c3752));
                for (int gx = 0; gx < kW; gx += 32)
                    g.fillRect (gx, 0, 1, kH);
                for (int gy = 0; gy < kH; gy += 32)
                    g.fillRect (0, gy, kW, 1);

                // 左侧模拟桌面图标（直证桌面壁纸与图标透过透明背景清晰可见）
                const juce::String deskIcons[3] = {
                    juce::String::fromUTF8 ("我的电脑"),
                    juce::String::fromUTF8 ("工程素材"),
                    "DAW Studio"
                };
                for (int i = 0; i < 3; ++i)
                {
                    const int ix = 22;
                    const int iy = 24 + i * 86;
                    g.setColour (juce::Colour (0xff2b5478));
                    g.fillRect (ix + 10, iy, 36, 32);
                    g.setColour (juce::Colour (0xff88e8ff));
                    g.drawRect (ix + 10, iy, 36, 32, 2);
                    g.fillRect (ix + 16, iy + 8, 24, 14);
                    g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
                    g.setColour (juce::Colours::white);
                    g.drawText (deskIcons[i], ix - 6, iy + 36, 68, 18, juce::Justification::centred, true);
                }

                // 将透明态 + WALL 激活态 + 好评预览条 Editor 按原生 Alpha 合成在壁纸之上
                g.setOpacity (1.0f);
                g.drawImageAt (edImg, 0, 0);
            }

            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            savePng (desk, outDir.getChildFile ("06_transparent_pin_desktop_and_review_banner_zh.png"));
            ed.reset();
        }
    }
}

// ==========================================================
// Round 3 GM 4 条指令 3 张核心视觉验收截屏器（--dump-round3-screenshots <dir>）
//   01_track_card_standalone_clean_zh.png
//   02_track_card_vst3_mode_zh.png
//   03_9x16_preset_preserves_user_theme_backdrop_zh.png
// ==========================================================
void dumpRound3Screenshots (const juce::File& outDir)
{
    outDir.createDirectory();
    constexpr int kW = 1120;
    constexpr int kH = 680;

    auto clearAllModules = [] (ModuleWorkspace& ws)
    {
        while (ws.getNumModules() > 0)
            if (auto* m = ws.getModule (0))
                ws.removeModule (*m);
    };

    // ----------------------------------------------------------
    // Shot 1: 01_track_card_standalone_clean_zh.png
    //   Standalone TrackCardModule + 铭牌抽屉：
    //   · 强制 Y2K METER // FREE、零 WS #ID、零 BAR/进度条、零自动识别开关、零「留空跟随 DAW」提示；
    //   · 空封面展示极简硬像素虚线「+ / 拖入封面」占位框；像素滤镜默认 OFF。
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->setSize (kW, kH);
            ed->resized();
            auto* ws = ed->getWorkspace();
            clearAllModules (*ws);

            const int cw  = ws->getWidth();
            const int ch  = ws->getHeight() - 36;
            const int pad = 6;
            const int gap = 6;

            // 左侧：Standalone TrackCard（留空 customBpm 展示「如 128」纯手动占位符，留空封面展示「+ 拖入封面」）
            const int tcW = 540;
            const int tcH = 192;
            auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
            tc->setStyle (TrackCardModule::Style::studioPlate);
            tc->setTrackTitle (juce::String::fromUTF8 ("午夜黑胶 / MIDNIGHT TAPE"));
            tc->setProducerCredit ("PROD. BY @ISAAC");
            tc->setCustomBpm ("");
            tc->setCustomKey ("Am");
            tc->setPeakDbOverrideForTest (true, -9.0f);
            tc->setBounds (pad, pad, tcW, tcH);

            // 右上：频谱；下排：示波器 + 响度表（给抽屉右侧下方留出整洁的活体仪表背景）
            const int rightX = pad + tcW + gap;
            const int rightW = cw - rightX - pad;
            auto* spec = ws->addModuleByType (ModuleType::spectrum);
            spec->setBounds (rightX, pad, rightW, tcH);

            const int r2Y = pad + tcH + gap;
            const int r2H = ch - r2Y - pad;
            const int halfW = (cw - pad * 2 - gap) / 2;
            auto* osc  = ws->addModuleByType (ModuleType::oscilloscope);
            auto* loud = ws->addModuleByType (ModuleType::loudness);
            osc->setBounds  (pad, r2Y, halfW, r2H);
            loud->setBounds (pad + halfW + gap, r2Y, cw - pad * 2 - halfW - gap, r2H);

            const auto img = captureEditorLive (proc, *ed, kW, kH, [&]()
            {
                tc->setControlPanelOpen (true);
                tc->refreshControlPanel();
            });
            savePng (img, outDir.getChildFile ("01_track_card_standalone_clean_zh.png"));
            std::cout << "[ROUND3 SHOT 1] saved 01_track_card_standalone_clean_zh.png\n";
            ed.reset();
        }
    }

    // ----------------------------------------------------------
    // Shot 2: 02_track_card_vst3_mode_zh.png
    //   VST3 Plugin 模式 TrackCardModule + 铭牌抽屉：
    //   · 保留 DAW BAR 017.2 + 底部小节进度条 + 留空自动跟随 DAW 宿主 140 BPM；
    //   · 铭牌抽屉显示「如 142（留空跟随 DAW）」提示（并含显示小节号/进度条），无 WS #ID、无自动识别；
    //   · 强制 Y2K METER // FREE；pixelCoverFilter 默认 OFF（原画清晰封面）。
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedVst3Wrapper vst;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->setSize (kW, kH);
            ed->resized();
            auto* ws = ed->getWorkspace();
            clearAllModules (*ws);

            const int cw  = ws->getWidth();
            const int ch  = ws->getHeight() - 36;
            const int pad = 6;
            const int gap = 6;

            HostPlayheadSnapshot dawPh;
            dawPh.valid = true; dawPh.isPlaying = true; dawPh.bpm = 140.0;
            dawPh.timeSigNumerator = 4; dawPh.timeSigDenominator = 4; dawPh.ppqPosition = 65.25; // BAR 017.2

            const int tcW = 540;
            const int tcH = 192;
            auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
            tc->setStyle (TrackCardModule::Style::studioPlate);
            tc->setTrackTitle (juce::String::fromUTF8 ("星际回响 (FL Studio VIP)"));
            tc->setProducerCredit ("PROD. BY @ISAAC");
            tc->setCustomBpm ("");       // 留空自动跟随 DAW 140 BPM，且抽屉清晰展示「如 142（留空跟随 DAW）」
            tc->setCustomKey ("F#m");
            tc->setCustomCoverImage (makeVividCoverArt()); // pixelCoverFilter 默认 OFF -> 锐利原画
            tc->setPlayheadOverrideForTest (true, dawPh);
            tc->setPeakDbOverrideForTest (true, -8.0f);
            tc->setBounds (pad, pad, tcW, tcH);

            const int rightX = pad + tcW + gap;
            const int rightW = cw - rightX - pad;
            auto* spec = ws->addModuleByType (ModuleType::spectrum);
            spec->setBounds (rightX, pad, rightW, tcH);

            const int r2Y = pad + tcH + gap;
            const int r2H = ch - r2Y - pad;
            const int halfW = (cw - pad * 2 - gap) / 2;
            auto* wave = ws->addModuleByType (ModuleType::waveform);
            auto* loud = ws->addModuleByType (ModuleType::loudness);
            wave->setBounds (pad, r2Y, halfW, r2H);
            loud->setBounds (pad + halfW + gap, r2Y, cw - pad * 2 - halfW - gap, r2H);

            const auto img = captureEditorLive (proc, *ed, kW, kH, [&]()
            {
                tc->setControlPanelOpen (true);
                tc->refreshControlPanel();
            });
            savePng (img, outDir.getChildFile ("02_track_card_vst3_mode_zh.png"));
            std::cout << "[ROUND3 SHOT 2] saved 02_track_card_vst3_mode_zh.png\n";
            ed.reset();
        }
    }

    // ----------------------------------------------------------
    // Shot 3: 03_9x16_preset_preserves_user_theme_backdrop_zh.png
    //   在用户自定义主题（Starlight 深蓝星光）+ Normal 正常不透明背景 + 底部工具栏可见下，
    //   直接应用「9:16 赛博 Beat」预设 -> 仅重排 9:16 竖屏布局，100% 完整保留用户配色、正常背景与底栏！
    // ----------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr)
        {
            ed->setChromeVisible (true);
            ed->setSize (1120, 680);
            ed->resized();

            if (auto* ws = ed->getWorkspace())
            {
                if (ws->onLayoutPresetChanged)
                    ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::verticalCyberBeat);
                for (int i = 0; i < ws->getNumModules(); ++i)
                {
                    if (auto* tc = dynamic_cast<TrackCardModule*> (ws->getModule (i)))
                    {
                        tc->setTrackTitle (juce::String::fromUTF8 ("赛博节拍 VIP // 9:16"));
                        tc->setProducerCredit ("PROD. BY @ISAAC");
                        tc->setCustomBpm ("140");
                        tc->setCustomKey ("Am");
                        tc->setPeakDbOverrideForTest (true, -7.5f);
                    }
                }
            }

            const int actualW = juce::jmax (320, ed->getWidth());
            const int actualH = juce::jmax (568, ed->getHeight());
            const auto img = captureEditorLive (proc, *ed, actualW, actualH);
            savePng (img, outDir.getChildFile ("03_9x16_preset_preserves_user_theme_backdrop_zh.png"));
            std::cout << "[ROUND3 SHOT 3] saved 03_9x16_preset_preserves_user_theme_backdrop_zh.png"
                      << " size=" << actualW << "x" << actualH
                      << " theme=" << (int) PinkXP::getCurrentThemeId()
                      << " backdrop=" << (int) PinkXP::getBackdropMode()
                      << " chrome=" << (ed->isChromeVisible() ? 1 : 0) << "\n";
            ed.reset();
        }
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    }
}

} // namespace

int main (int argc, char** argv)
{
    // Keep the last completed check in redirected Windows CI logs, even on a crash.
    std::cout << std::unitbuf;
   #if JUCE_WINDOWS
    // JUCE only loads its per-monitor DPI functions for standalone applications.
    // The console test never calls JUCEApplicationBase::main or this factory.
    if (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_POPUP_DISPLAYS", {}) == "1")
        juce::JUCEApplicationBase::createInstance = [] () -> juce::JUCEApplicationBase* { return nullptr; };
   #endif
    y2k::test::ScopedTestGui juceInit;
    WinampModule::setStickyProfileEnabled (false);
    WinampModule::setAutoPlayOnLoadOverrideForTest (false);

    juce::File exportDir;
    juce::File refinementShotDir;
    juce::File round3ShotDir;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string (argv[i]) == "--export-vertical-presets")
            exportDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        else if (std::string (argv[i]) == "--dump-refinement-screenshots")
            refinementShotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        else if (std::string (argv[i]) == "--dump-round3-screenshots")
            round3ShotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
    }

    if (exportDir != juce::File{})
    {
        exportOfficialVerticalPackages (exportDir);
        return 0;
    }

    if (refinementShotDir != juce::File{})
    {
        dumpRefinementScreenshots (refinementShotDir);
        return 0;
    }

    if (round3ShotDir != juce::File{})
    {
        dumpRound3Screenshots (round3ShotDir);
        return 0;
    }

    testVerticalFramePresetsAndPackages();
    testSimpleObsGuideAndWindowLock();
    testPowerThrottleCaptureProtection();
    testRefinementI18nCoverage();
    testPresetAccordionRealDesktopPeerClicks();
    testAllLayoutPresetsPreserveThemeSkinBackdropAndChrome();

    if (gFailures == 0)
    {
        std::cout << "OBS_OVERLAY_P06_TEST_ALL_OK\n";
        return 0;
    }
    std::cerr << "OBS_OVERLAY_P06_TEST_FAILED (" << gFailures << " failure(s))\n";
    return 1;
}
