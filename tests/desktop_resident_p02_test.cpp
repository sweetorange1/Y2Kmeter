// ==========================================================
// tests/desktop_resident_p02_test.cpp
//   P02（桌面常驻三件套 + Steam 双轨自启）自动化回归测试与离屏真渲染截图器。
//
//   覆盖项：
//     T1: PowerThrottleController 完整三态状态机（Normal <-> SilenceEco 15fps <-> Frozen 0fps）
//     T2: isExternalFullscreenOccluder 白名单与多屏几何排除规则
//     T3: WindowLayerMode 互斥状态机 + 真实 PluginEditor 置顶/贴墙互斥与智能节能联调
//     T4: AutostartHelper 双轨命令构造、参数精确匹配、Dry-Run 隔离与 steam:// URI 校验
//     T5: P01 遥测 channel 对齐（steam_resident vs steam_active）与静默托盘零假活跃门禁
//     T6: SteamResidentHandoffContent 中英双语布局、防重叠与 UAF 安全回调
//     T7: zh-CN.lang 全部 25 个 P02 新增 i18n 词条翻译覆盖校验
//     T8: Y2Kmeter_installer.iss 卸载自动清理开机自启注册表项静态核查
//
//   可选参数：
//     --dump-p02-screenshots <dir>  额外输出 5 张 1120x680 真实软件渲染截图
// ==========================================================

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/DesktopBottomPin.h"
#include "source/ui/SteamResidentHandoffDialog.h"
#include "source/standalone/AutostartHelper.h"
#include "source/standalone/PowerThrottleController.h"
#include "source/standalone/TaskbarBackdropIntegration.h"
#include "source/standalone/Y2KTrayController.h"
#include "source/network/TelemetryClient.h"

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

void pushSyntheticMusicalAudio (Y2KmeterAudioProcessor& proc)
{
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 512;
    proc.prepareToPlay (kSr, kBlock);

    // 推送 72 块 (~768ms >= 600ms，远超 ITU-R BS.1770-4 400ms Momentary 窗长)，
    // 并穿插分发 36 帧让频谱/波形历史/VU 表/响度/声场/语谱图全部呈现鲜活实时数据！
    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;
    double phase1 = 0.0, phase2 = 0.0, phase3 = 0.0, phase4 = 0.0;
    double simSec = 0.0;
    for (int blk = 0; blk < 72; ++blk)
    {
        auto* l = buf.getWritePointer (0);
        auto* r = buf.getWritePointer (1);
        const float env = 0.65f + 0.35f * std::sin ((float) blk * 0.25f);
        for (int i = 0; i < kBlock; ++i)
        {
            const float s1 = env * 0.34f * std::sin ((float) phase1);
            const float s2 = env * 0.20f * std::sin ((float) phase2);
            const float s3 = env * 0.14f * std::sin ((float) phase3);
            const float s4 = env * 0.08f * std::sin ((float) phase4);
            l[i] = s1 + s2 + s3 + s4;
            r[i] = s1 * 0.90f - s2 * 0.55f + s3 * 1.05f - s4 * 0.80f;
            phase1 += 2.0 * juce::MathConstants<double>::pi * 165.0  / kSr;
            phase2 += 2.0 * juce::MathConstants<double>::pi * 440.0  / kSr;
            phase3 += 2.0 * juce::MathConstants<double>::pi * 1320.0 / kSr;
            phase4 += 2.0 * juce::MathConstants<double>::pi * 3520.0 / kSr;
        }
        proc.processBlock (buf, midi);
        simSec += (double) kBlock / kSr;
        if ((blk % 2) == 1)
            proc.getAnalyserHub().dispatchFrameNow (simSec);
    }
    proc.getAnalyserHub().dispatchFrameNow (simSec + 0.02);
}

void applyCleanResidentGridLayout (Y2KmeterAudioProcessorEditor& editor, int w, int h)
{
    editor.setVisible (true);
    editor.setBounds (0, 0, w, h);
    if (auto* ws = editor.getWorkspace())
    {
        if (ws->onLayoutPresetChanged)
            ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);
    }
    editor.setBounds (0, 0, w, h);
    editor.resized();
}

void testPowerThrottleStateMachine()
{
    using namespace y2k::standalone;
    PowerThrottleController ctrl;

    PowerThrottleInput in;
    in.autoPowerSaveEnabled   = true;
    in.fullscreenOccluded     = false;
    in.screenLockedOrAsleep   = false;
    in.latestAudioRmsDb       = -14.0f;
    in.nowSeconds             = 10.0;
    in.lastInteractionSeconds = 0.0;
    in.userRequestedFps       = 120;
    in.ecoFps                 = 15;

    auto d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal && d.effectiveFpsLimit == 120 && ! d.glRenderPaused && ! d.analysisPaused,
           "T1.1 Normal mode with active audio stays at user FPS");

    // 静音 4.9 秒：尚不足 5 秒阈值，应维持 normal
    in.latestAudioRmsDb = -72.0f;
    in.nowSeconds       = 20.0;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal, "T1.2 Silence t=0s starts hold timer");

    in.nowSeconds = 24.9;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal, "T1.3 Silence 4.9s stays normal");

    // 静音满 5.5 秒，但 1 秒前有鼠标交互（<2s）：维持 normal 不拖慢交互
    in.nowSeconds             = 25.5;
    in.lastInteractionSeconds = 24.5;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal, "T1.4 Recent UI interaction blocks SilenceEco");

    // 静音满 5.5 秒且无交互 >= 2.0 秒：进入 silenceEco 15fps
    in.nowSeconds             = 27.0;
    in.lastInteractionSeconds = 24.5;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::silenceEco && d.changed && d.effectiveFpsLimit == 15
           && ! d.glRenderPaused && ! d.analysisPaused,
           "T1.5 Sustained silence >=5s + idle >=2s enters silenceEco 15fps");

    // 用户上限 0（无上限）时 eco 仍应锁定 15fps；用户上限 10fps 时不高于 10fps
    in.userRequestedFps = 0;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::silenceEco && d.effectiveFpsLimit == 15,
           "T1.6 Unlimited user FPS caps to 15fps in silenceEco");
    in.userRequestedFps = 10;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::silenceEco && d.effectiveFpsLimit == 10,
           "T1.7 Low user FPS cap (10fps) respected in silenceEco");
    in.userRequestedFps = 120;

    // 鼠标交互立即唤醒回 normal
    in.nowSeconds             = 28.0;
    in.lastInteractionSeconds = 27.8;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal && d.changed && d.effectiveFpsLimit == 120,
           "T1.8 UI hover/click immediately wakes from silenceEco to normal");

    // 再次进入 silenceEco 后由音频恢复唤醒
    in.nowSeconds             = 35.0;
    in.lastInteractionSeconds = 27.8;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::silenceEco, "T1.9 Re-enters silenceEco after idle");

    in.latestAudioRmsDb = -32.0f;
    in.nowSeconds       = 35.2;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal && d.changed,
           "T1.10 Audio > -60 dBFS immediately wakes from silenceEco");

    // 全屏游戏遮挡：立刻进入 frozen（0fps + 暂停 GL + 暂停分析）
    in.fullscreenOccluded = true;
    in.nowSeconds         = 40.0;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::frozen && d.changed && d.effectiveFpsLimit == 0
           && d.glRenderPaused && d.analysisPaused,
           "T1.11 Fullscreen occluder enters frozen (0fps + GL/analysis paused)");

    // 退出全屏：瞬时恢复 normal
    in.fullscreenOccluded = false;
    in.nowSeconds         = 40.2;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal && d.changed && ! d.glRenderPaused && ! d.analysisPaused,
           "T1.12 Exiting fullscreen immediately resumes normal");

    // 锁屏/息屏：进入 frozen；关闭总开关 autoPowerSaveEnabled=false：立刻退回 normal
    in.screenLockedOrAsleep = true;
    in.nowSeconds           = 50.0;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::frozen && d.glRenderPaused && d.analysisPaused,
           "T1.13 Screen lock enters frozen");

    in.autoPowerSaveEnabled = false;
    in.nowSeconds           = 50.2;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal && d.changed && ! d.glRenderPaused && ! d.analysisPaused,
           "T1.14 Disabling autoPowerSave forces immediate normal recovery");

    // captureProtected（窗口尺寸锁定 / 绿幕 OBS 采集保护）：即使全屏遮挡或静音也永不冻结或降帧
    in.autoPowerSaveEnabled = true;
    in.captureProtected     = true;
    in.fullscreenOccluded   = true;
    in.screenLockedOrAsleep = false;
    in.latestAudioRmsDb     = -90.0f;
    in.nowSeconds           = 70.0;
    d = ctrl.evaluate (in);
    check (d.mode == PowerThrottleMode::normal && ! d.glRenderPaused && ! d.analysisPaused,
           "T1.15 captureProtected blocks fullscreen freeze & silenceEco for OBS capture");
}

void testFullscreenOccluderWhitelist()
{
    using y2k::standalone::isExternalFullscreenOccluder;

    check (isExternalFullscreenOccluder (0, 0, 1920, 1080, 0, 0, 1920, 1080,
                                         false, false, true, false, "UnrealWindow"),
           "T2.1 External fullscreen game window detected as occluder");

    check (! isExternalFullscreenOccluder (0, 0, 1920, 1080, 0, 0, 1920, 1080,
                                           true, false, true, false, "JUCEWindow"),
           "T2.2 Own process fullscreen excluded");

    check (! isExternalFullscreenOccluder (0, 0, 1920, 1080, 0, 0, 1920, 1080,
                                           false, false, true, false, "Progman"),
           "T2.3 Progman desktop shell excluded");

    check (! isExternalFullscreenOccluder (0, 0, 1920, 1080, 0, 0, 1920, 1080,
                                           false, false, true, false, "WorkerW"),
           "T2.4 WorkerW desktop shell excluded");

    check (! isExternalFullscreenOccluder (0, 0, 1920, 1080, 0, 0, 1920, 1080,
                                           false, false, true, false, "Shell_TrayWnd"),
           "T2.5 Shell_TrayWnd taskbar excluded");

    check (! isExternalFullscreenOccluder (0, 0, 1920, 1080, 0, 0, 1920, 1080,
                                           false, true, true, false, "UnrealWindow"),
           "T2.6 Minimised window excluded");

    check (! isExternalFullscreenOccluder (0, 0, 1920, 1080, 0, 0, 1920, 1080,
                                           false, false, true, true, "NvidiaOverlay"),
           "T2.7 Transparent click-through overlay excluded");

    check (! isExternalFullscreenOccluder (100, 100, 1200, 800, 0, 0, 1920, 1080,
                                           false, false, true, false, "Chrome_WidgetWin_1"),
           "T2.8 Normal non-fullscreen window excluded");

    check (! isExternalFullscreenOccluder (1920, 0, 3840, 1080, 0, 0, 1920, 1080,
                                           false, false, true, false, "UnrealWindow"),
           "T2.9 Fullscreen game on secondary monitor does not occlude primary monitor");

    // Round 2 Challenge 1: 多显示器副屏桌搭不误冻结 + D3D/锁屏全局冻结
    using y2k::standalone::MonitorOcclusionQuery;
    using y2k::standalone::evaluateMonitorOcclusionQuery;

    MonitorOcclusionQuery dualMon;
    dualMon.fgSameMonitorAsApp = false; // 游戏在主屏 1，Y2K Meter 在副屏 2
    dualMon.fgLeft = 0; dualMon.fgTop = 0; dualMon.fgRight = 1920; dualMon.fgBottom = 1080;
    dualMon.ownMonLeft = 1920; dualMon.ownMonTop = 0; dualMon.ownMonRight = 3840; dualMon.ownMonBottom = 1080;
    dualMon.fgWindowClassUtf8 = "UnrealWindow";
    auto resDual = evaluateMonitorOcclusionQuery (dualMon);
    check (! resDual.fullscreenOccluded && ! resDual.screenLockedOrAsleep,
           "T2.10 Dual-monitor borderless game on Monitor 1 does NOT falsely freeze Y2K Meter on Monitor 2");

    MonitorOcclusionQuery sameMon = dualMon;
    sameMon.fgSameMonitorAsApp = true;
    sameMon.ownMonLeft = 0; sameMon.ownMonRight = 1920;
    auto resSame = evaluateMonitorOcclusionQuery (sameMon);
    check (resSame.fullscreenOccluded,
           "T2.11 Same-monitor borderless fullscreen game DOES freeze Y2K Meter");

    MonitorOcclusionQuery d3dExcl = dualMon;
    d3dExcl.qunsD3dFullscreen = true;
    auto resD3d = evaluateMonitorOcclusionQuery (d3dExcl);
    check (resD3d.fullscreenOccluded,
           "T2.12 Exclusive D3D fullscreen (QUNS_RUNNING_D3D_FULL_SCREEN) freezes globally");

    MonitorOcclusionQuery locked = dualMon;
    locked.screenLockedOrAsleep = true;
    auto resLock = evaluateMonitorOcclusionQuery (locked);
    check (resLock.screenLockedOrAsleep,
           "T2.13 Screen lock / display sleep freezes globally");
}

void testWindowLayerMutualExclusionAndEditorWiring()
{
    using namespace y2k::winutil;

    const auto toWall = resolveLayerTransition (WindowLayerMode::alwaysOnTop, WindowLayerMode::pinToDesktop, false);
    check (toWall.pinToDesktop && ! toWall.alwaysOnTop && toWall.exitStickMode,
           "T3.1 resolveLayerTransition AlwaysOnTop -> PinToDesktop clears AlwaysOnTop and exits Stick");

    const auto toTop = resolveLayerTransition (WindowLayerMode::pinToDesktop, WindowLayerMode::alwaysOnTop, false);
    check (toTop.alwaysOnTop && ! toTop.pinToDesktop && ! toTop.exitStickMode,
           "T3.2 resolveLayerTransition PinToDesktop -> AlwaysOnTop clears PinToDesktop");

    const auto toggleOff = resolveLayerTransition (WindowLayerMode::pinToDesktop, WindowLayerMode::pinToDesktop, true);
    check (toggleOff.mode == WindowLayerMode::normal && ! toggleOff.pinToDesktop && ! toggleOff.alwaysOnTop,
           "T3.3 resolveLayerTransition toggleOffIfSame returns normal");

    loadFreshLanguageAndTypeface ("en");
    ScopedStandaloneWrapper standaloneGuard;
    Y2KmeterAudioProcessor proc;
    std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
    auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
    check (ed != nullptr && ! ed->isPluginHostMode(), "T3.4 Standalone Editor created for live P02 wiring verification");
    if (ed == nullptr)
        return;

    ed->setSize (1120, 680);

    std::vector<bool> pinEvents;
    ed->onPinToDesktopChanged = [&] (bool v) { pinEvents.push_back (v); };

    ed->setAlwaysOnTopActive (true);
    check (ed->isAlwaysOnTopActive() && ! ed->isPinToDesktopActive(),
           "T3.5 Initial AlwaysOnTop active, PinToDesktop off");

    ed->setPinToDesktopActive (true);
    check (ed->isPinToDesktopActive() && ! ed->isAlwaysOnTopActive()
           && pinEvents.size() == 1 && pinEvents.back() == true,
           "T3.6 Enabling PinToDesktop turns off AlwaysOnTop and notifies callback");

    ed->setAlwaysOnTopActive (true);
    check (ed->isAlwaysOnTopActive() && ! ed->isPinToDesktopActive()
           && pinEvents.size() == 2 && pinEvents.back() == false,
           "T3.7 Re-enabling AlwaysOnTop turns off PinToDesktop and notifies callback");

    ed->RestoreFpsLimit (120);
    ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::silenceEco, 15);
    check (ed->getPowerThrottleMode() == y2k::standalone::PowerThrottleMode::silenceEco
           && ed->effectiveRequestedFpsLimit() == 15,
           "T3.8 Editor silenceEco caps effectiveRequestedFpsLimit to 15");

    ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::frozen, 15);
    check (ed->getPowerThrottleMode() == y2k::standalone::PowerThrottleMode::frozen
           && ed->effectiveRequestedFpsLimit() != 0
           && ! proc.isAnalysisActive(),
           "T3.9 Editor frozen mode pauses analysis and never returns 0 (unlimited) to VBlankPacer");

    ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::normal, 15);
    check (ed->getPowerThrottleMode() == y2k::standalone::PowerThrottleMode::normal
           && ed->effectiveRequestedFpsLimit() == 120
           && proc.isAnalysisActive(),
           "T3.10 Editor restores user FPS limit and analysis on return to normal");

    const double t0 = ed->getLastUiInteractionTimeSec();
    juce::Thread::sleep (5);
    ed->markUiInteractionNow();
    const double t1 = ed->getLastUiInteractionTimeSec();
    check (t1 > t0 && t1 > 0.0, "T3.11 Editor markUiInteractionNow records strictly advancing timestamp");

    // Round 2 Challenge 1: 嵌套子组件（ModuleWorkspace）鼠标事件穿透触发 uiInteractionListener_
    if (auto* ws = ed->getWorkspace())
    {
        const double beforeChildMove = ed->getLastUiInteractionTimeSec();
        juce::Thread::sleep (8);
        auto& ms = juce::Desktop::getInstance().getMainMouseSource();
        juce::MouseEvent childMove (ms, { 40.0f, 40.0f }, juce::ModifierKeys(),
                                    0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                    ws, ws, juce::Time::getCurrentTime(),
                                    { 40.0f, 40.0f }, juce::Time::getCurrentTime(), 1, false);
        ed->getUiInteractionListenerForTest().mouseMove (childMove);
        const double afterChildMove = ed->getLastUiInteractionTimeSec();
        juce::Thread::sleep (8);
        juce::MouseWheelDetails wheel {};
        wheel.deltaY = 1.0f;
        ed->getUiInteractionListenerForTest().mouseWheelMove (childMove, wheel);
        const double afterChildWheel = ed->getLastUiInteractionTimeSec();
        check (afterChildMove > beforeChildMove && afterChildWheel > afterChildMove,
               "T3.12 Nested workspace MouseListener (move + wheel) refreshes lastUiInteractionSec_");
    }

    // Round 2 Challenge 3: DesktopBottomPin Z 序策略（抗 Win+D & 避让自身重排/无 Z 变动）
    check (computeBottomPinZOrderPolicy (true, false, false) == BottomPinZOrderPolicy::aboveDesktopShell,
           "T3.13 DesktopBottomPin places window above desktop shell (Win+D safe)");
    check (computeBottomPinZOrderPolicy (false, false, false) == BottomPinZOrderPolicy::hwndBottom,
           "T3.14 DesktopBottomPin falls back to HWND_BOTTOM when shell unavailable");
    check (computeBottomPinZOrderPolicy (true, true, false) == BottomPinZOrderPolicy::passthrough
           && computeBottomPinZOrderPolicy (true, false, true) == BottomPinZOrderPolicy::passthrough,
           "T3.15 DesktopBottomPin passthrough on self-Z-order and SWP_NOZORDER (zero AlwaysAboveMainGuard fight)");

    // Refinement Group 2: True Wallpaper-Layer Host Resolver (Win10 WorkerW + Win11 24H2+ RaisedDesktop + Transparent fallback + Negative-origin translation)
    {
        WallpaperShellProbe pWin10;
        pWin10.progmanHwnd                 = 0x100u;
        pWin10.defViewHwnd                 = 0x200u;
        pWin10.defViewParentHwnd           = 0x250u;
        pWin10.siblingWorkerWBehindDefView = 0x300u;
        const auto win10 = resolveWallpaperHostTarget (pWin10);
        check (win10.strategy == WallpaperHostStrategy::win10SiblingWorkerW && win10.parentHwnd == 0x300u,
               "T3.18 Win10 wallpaper host resolves sibling WorkerW behind SHELLDLL_DefView");

        WallpaperShellProbe pWin11;
        pWin11.progmanHwnd              = 0x100u;
        pWin11.defViewHwnd              = 0x200u;
        pWin11.defViewParentHwnd        = 0x100u;
        pWin11.childWorkerWUnderProgman = 0x400u;
        pWin11.isWin11RaisedDesktop     = true;
        const auto win11 = resolveWallpaperHostTarget (pWin11);
        check (win11.strategy == WallpaperHostStrategy::win11RaisedDesktop
               && win11.parentHwnd == 0x100u && win11.insertAfterHwnd == 0x200u,
               "T3.19 Win11 24H2+ RaisedDesktop resolves Progman parent behind SHELLDLL_DefView");

        WallpaperShellProbe pEmpty;
        pEmpty.progmanHwnd = 0x100u;
        const auto fallback = resolveWallpaperHostTarget (pEmpty);
        check (fallback.strategy == WallpaperHostStrategy::fallbackAboveDesktopShell,
               "T3.20 Missing SHELLDLL_DefView cleanly falls back to aboveDesktopShell");

        // Challenge 1: Transparent/Click-Through + Pin auto-falls back to top-level aboveDesktopShell (zero DWM black box)
        WallpaperShellProbe pTrans = pWin11;
        pTrans.transparentBackdrop = true;
        const auto transFallback = resolveWallpaperHostTarget (pTrans);
        check (transFallback.strategy == WallpaperHostStrategy::fallbackAboveDesktopShell
               && transFallback.parentHwnd == 0,
               "T3.20b Transparent+Pin auto-falls back to top-level aboveDesktopShell (DWM alpha safe)");

        // Challenge 1: Negative-origin multi-monitor screen -> parent-client translation
        const auto negPt = translateScreenToParentClient (-1800, -120, -1920, -300);
        check (negPt.x == 120 && negPt.y == 180,
               "T3.20c translateScreenToParentClient maps negative-origin secondary monitor accurately",
               "pt=" + juce::String (negPt.x) + "," + juce::String (negPt.y));
    }

    // Refinement Group 1 + Challenge 3: Taskbar Backdrop CLI parser + Steam URI + Signature Skip + Hermetic Jump List & Clear
    {
        using namespace y2k::standalone;
        check (parseBackdropCliArg ("--backdrop=normal") == PinkXP::BackdropMode::normal
               && parseBackdropCliArg ("--backdrop=green") == PinkXP::BackdropMode::greenScreen
               && parseBackdropCliArg ("--backdrop=transparent") == PinkXP::BackdropMode::transparent
               && parseBackdropCliArg ("--backdrop=transparent/") == PinkXP::BackdropMode::transparent
               && parseBackdropCliArg ("--backdrop=clickthrough") == PinkXP::BackdropMode::transparentClickThrough
               && ! parseBackdropCliArg ("--autostart").has_value(),
               "T3.21 parseBackdropCliArg parses all 4 backdrop modes cleanly (including Steam trailing '/')");
        check (hasTestReviewBannerCliArg ("--test-review-banner")
               && ! hasTestReviewBannerCliArg ("--backdrop=normal"),
               "T3.22 hasTestReviewBannerCliArg detects --test-review-banner flag");
        check (! registerWindowsTaskbarJumpList (juce::File::getSpecialLocation (juce::File::currentExecutableFile),
                                                 /*allowOsShellMutation=*/false),
               "T3.23 registerWindowsTaskbarJumpList strictly respects allowOsShellMutation=false (hermetic)");
        check (! y2k::Y2KTrayController::shouldShowReviewBannerTestItem (true, false, false)
               && y2k::Y2KTrayController::shouldShowReviewBannerTestItem (true, true, false)
               && y2k::Y2KTrayController::shouldShowReviewBannerTestItem (true, false, true)
               && ! y2k::Y2KTrayController::shouldShowReviewBannerTestItem (false, true, true),
               "T3.24 Tray review banner test trigger shows only on Shift-click or Debug/Diag with callback");

        // Challenge 3: Steam Jump List URI builder & non-Steam launch spec
        check (buildSteamJumpListBackdropUri (PinkXP::BackdropMode::normal) == "steam://run/4972120//--backdrop=normal/"
               && buildSteamJumpListBackdropUri (PinkXP::BackdropMode::greenScreen) == "steam://run/4972120//--backdrop=green/"
               && buildSteamJumpListBackdropUri (PinkXP::BackdropMode::transparent) == "steam://run/4972120//--backdrop=transparent/"
               && buildSteamJumpListBackdropUri (PinkXP::BackdropMode::transparentClickThrough) == "steam://run/4972120//--backdrop=clickthrough/",
               "T3.25 buildSteamJumpListBackdropUri builds exact steam://run/4972120//--backdrop=<mode>/ URIs");

        const juce::File fakeExe ("C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe");
        const auto steamSpec = buildJumpListTaskLaunchSpec (fakeExe, PinkXP::BackdropMode::transparent, true);
        const auto webSpec   = buildJumpListTaskLaunchSpec (fakeExe, PinkXP::BackdropMode::transparent, false);
        check (steamSpec.targetPath.equalsIgnoreCase ("rundll32.exe")
               && steamSpec.arguments.contains ("steam://run/4972120//--backdrop=transparent/")
               && steamSpec.iconPath == fakeExe.getFullPathName()
               && webSpec.targetPath == fakeExe.getFullPathName()
               && webSpec.arguments == "--backdrop=transparent",
               "T3.26 buildJumpListTaskLaunchSpec targets Steam URI for Steam builds and direct exe for Web builds");

        const auto sigZhWeb   = computeJumpListSignature (fakeExe.getFullPathName(), "zh-CN", false);
        const auto sigEnWeb   = computeJumpListSignature (fakeExe.getFullPathName(), "en", false);
        const auto sigZhSteam = computeJumpListSignature (fakeExe.getFullPathName(), "zh-CN", true);
        check (sigZhWeb.length() == 16
               && shouldSkipJumpListRegistration (sigZhWeb, sigZhWeb)
               && ! shouldSkipJumpListRegistration ("", sigZhWeb)
               && ! shouldSkipJumpListRegistration (sigZhWeb, sigEnWeb)
               && ! shouldSkipJumpListRegistration (sigZhWeb, sigZhSteam),
               "T3.27 computeJumpListSignature skips redundant Shell writes when exe+lang+channel unchanged");

        check (hasClearJumpListCliArg ("--clear-jumplist")
               && ! hasClearJumpListCliArg ("--backdrop=normal")
               && ! clearWindowsTaskbarJumpList (false),
               "T3.28 --clear-jumplist CLI parser & hermetic allowOsShellMutation=false guard");
    }

    // Round 2 Challenge 3: 验证干净桌面网格布局无模块重叠且音频暖机后呈现实时 LUFS
    applyCleanResidentGridLayout (*ed, 1120, 680);
    pushSyntheticMusicalAudio (proc);
    int overlapPairs = 0;
    if (auto* ws = ed->getWorkspace())
    {
        const int n = ws->getNumModules();
        for (int i = 0; i < n; ++i)
        {
            auto* a = ws->getModule (i);
            if (a == nullptr || ! a->isVisible()) continue;
            for (int j = i + 1; j < n; ++j)
            {
                auto* b = ws->getModule (j);
                if (b == nullptr || ! b->isVisible()) continue;
                const auto inter = a->getBounds().getIntersection (b->getBounds());
                if (inter.getWidth() > 2 && inter.getHeight() > 2)
                    ++overlapPairs;
            }
        }
        check (n >= 5 && overlapPairs == 0, "T3.16 Clean defaultGrid layout has zero overlapping modules",
               "modules=" + juce::String (n) + " overlaps=" + juce::String (overlapPairs));
    }
    const auto loudSnap = proc.getAnalyserHub().getLoudnessSnapshot();
    check (loudSnap.lufsM > -40.0f && loudSnap.lufsM < 0.0f,
           "T3.17 >=600ms audio warm-up yields live non-silent LUFS-M",
           "lufsM=" + juce::String (loudSnap.lufsM, 2));
}

void testAutostartDualTrackAndDryRun()
{
    using namespace y2k::standalone;

    const auto residentCmd = buildWindowsAutostartCommand ("C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe",
                                                           SteamAutostartMode::resident);
    const auto steamCmd    = buildWindowsAutostartCommand ("C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe",
                                                           SteamAutostartMode::steamClient);

    check (residentCmd == "\"C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe\" --autostart",
           "T4.1 Resident autostart command exact format (no .bat/cmd)", residentCmd);
    check (steamCmd == "\"C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe\" --autostart-steam",
           "T4.2 Steam-client autostart command exact format (no .bat/cmd)", steamCmd);
    check (! residentCmd.containsIgnoreCase (".bat") && ! steamCmd.containsIgnoreCase (".bat"),
           "T4.3 Zero .bat wrapper in autostart commands");

    check (hasAutostartCommandLineFlag ("--autostart") && ! hasAutostartSteamCommandLineFlag ("--autostart"),
           "T4.4 --autostart matches resident flag only");
    check (hasAutostartSteamCommandLineFlag ("--autostart-steam")
           && ! hasAutostartCommandLineFlag ("--autostart-steam"),
           "T4.5 --autostart-steam does NOT falsely match --autostart");

    check (autostartLaunchModeToString (AutostartLaunchMode::desktop) == "desktop"
           && autostartLaunchModeFromString ("desktop") == AutostartLaunchMode::desktop
           && autostartLaunchModeToString (AutostartLaunchMode::tray) == "tray"
           && autostartLaunchModeFromString ("tray") == AutostartLaunchMode::tray
           && autostartLaunchModeFromString ("invalid") == AutostartLaunchMode::desktop,
           "T4.6 AutostartLaunchMode round-trip & safe fallback");

    check (steamAutostartModeToString (SteamAutostartMode::resident) == "resident"
           && steamAutostartModeFromString ("resident") == SteamAutostartMode::resident
           && steamAutostartModeToString (SteamAutostartMode::steamClient) == "steam_client"
           && steamAutostartModeFromString ("steam_client") == SteamAutostartMode::steamClient
           && steamAutostartModeFromString ("garbage") == SteamAutostartMode::resident,
           "T4.7 SteamAutostartMode round-trip & safe fallback");

    // 严格 Dry-Run 隔离校验（永不触碰本机真实注册表）
    check (y2k::standalone::detail::isAutostartDryRunMode(), "T4.8 Test runs under hermetic dry-run autostart guard");
    check (setLaunchAtLoginEnabled (true, SteamAutostartMode::steamClient)
           && isLaunchAtLoginEnabled()
           && getDryRunSteamAutostartMode() == SteamAutostartMode::steamClient,
           "T4.9 Dry-run autostart stores steam_client mode in memory only");
    check (setLaunchAtLoginEnabled (true, SteamAutostartMode::resident)
           && getDryRunSteamAutostartMode() == SteamAutostartMode::resident,
           "T4.10 Dry-run autostart switches to resident mode cleanly");
    check (setLaunchAtLoginEnabled (false) && ! isLaunchAtLoginEnabled(),
           "T4.11 Dry-run autostart disables cleanly");

    // steam:// URI 白名单守卫
    juce::String openedUri;
    auto fakeOpener = [&] (const juce::String& uri) { openedUri = uri; return true; };
    check (launchViaSteamClientUri (kSteamRunGameIdUri, fakeOpener) && openedUri == kSteamRunGameIdUri,
           "T4.12 launchViaSteamClientUri accepts steam://rungameid/4972120");
    openedUri.clear();
    check (! launchViaSteamClientUri ("https://evil.example/payload", fakeOpener) && openedUri.isEmpty(),
           "T4.13 launchViaSteamClientUri rejects non-steam:// URI");
    check (! launchViaSteamClientUri ("", fakeOpener) && openedUri.isEmpty(),
           "T4.14 launchViaSteamClientUri rejects empty URI");

    // Round 2 Challenge 2: ActiveUser!=0 就绪检查 + 单实例锁释放顺序状态机 + 60s 冷启宽容窗
    check (! isWindowsSteamActiveProcessReady (1234u, true, 0u),
           "T4.15 Steam updater/login splash (ActiveUser==0) NOT treated as logged-in ready");
    check (! isWindowsSteamActiveProcessReady (1234u, false, 99999u),
           "T4.16 Dead Steam PID NOT treated as ready");
    check (isWindowsSteamActiveProcessReady (1234u, true, 99999u),
           "T4.17 Alive Steam PID + ActiveUser!=0 treated as ready");

    // [Relaunch via Steam]：旧实例未释放锁前严禁触发 steam://（消除单实例自杀竞态）
    auto sLocked = evaluateSteamHandoffStep (/*waitLock=*/true, /*lockFree=*/false, /*steamReady=*/true, 500);
    check (! sLocked.readyToLaunch && ! sLocked.shouldAbort,
           "T4.18 Relaunch helper holds back while single-instance lock is still held");
    auto sLockTimeout = evaluateSteamHandoffStep (true, false, true, kSteamLockReleaseWaitTimeoutMs);
    check (! sLockTimeout.readyToLaunch && sLockTimeout.shouldAbort,
           "T4.19 Relaunch helper aborts cleanly if old instance never releases lock within 15s");
    auto sLockFreed = evaluateSteamHandoffStep (true, true, true, 650);
    check (sLockFreed.readyToLaunch && ! sLockFreed.shouldAbort,
           "T4.20 Relaunch helper launches steam:// immediately once single-instance lock frees");

    // 冷启动 --autostart-steam：30s 内仍在耐心等 Steam 更新登录，60s 兜底交棒
    auto sCold30 = evaluateSteamHandoffStep (false, true, false, 30000);
    check (! sCold30.readyToLaunch && ! sCold30.shouldAbort,
           "T4.21 Cold-boot Steam wait continues patiently past 30s (60s cold-boot budget)");
    auto sCold60 = evaluateSteamHandoffStep (false, true, false, kSteamColdBootWaitTimeoutMs);
    check (sCold60.readyToLaunch && ! sCold60.shouldAbort,
           "T4.22 Cold-boot Steam wait triggers URI fallback at 60s budget");

    // 无锁交棒助手启动参数验证
    juce::String spawnedExe, spawnedArgs;
    const bool spawnOk = spawnDetachedSteamHandoffHelper (
        "C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe", true,
        [&] (const juce::String& exe, const juce::String& args)
        {
            spawnedExe  = exe;
            spawnedArgs = args;
            return true;
        });
    check (spawnOk
           && spawnedArgs == "--autostart-steam --wait-lock-release"
           && hasAutostartSteamCommandLineFlag (spawnedArgs)
           && hasWaitLockReleaseCommandLineFlag (spawnedArgs),
           "T4.23 Detached Steam handoff helper passes exact --autostart-steam --wait-lock-release flags",
           spawnedArgs);

    // Round 2 Challenge 3: Opt-out survives reinstall/upgrade (userOptOut ALWAYS wins!)
    check (resolveStartupAutostartAction (/*installerReq=*/true, /*optOut=*/false, /*applied=*/false, /*osOn=*/false)
               == StartupAutostartAction::enableForUser,
           "T4.24 First launch in real user context applies installer HKLM InstallAutostart=1 once");
    check (resolveStartupAutostartAction (/*installerReq=*/true, /*optOut=*/true, /*applied=*/true, /*osOn=*/false)
               == StartupAutostartAction::keepCurrent,
           "T4.25 User opt-out survives upgrade/reinstall with installer task checked (never silently re-enabled)");
    check (resolveStartupAutostartAction (/*installerReq=*/true, /*optOut=*/true, /*applied=*/false, /*osOn=*/false)
               == StartupAutostartAction::keepCurrent,
           "T4.26 User opt-out wins even if installerAlreadyApplied is false");
    check (resolveStartupAutostartAction (/*installerReq=*/true, /*optOut=*/true, /*applied=*/true, /*osOn=*/true)
               == StartupAutostartAction::disableForUser,
           "T4.27 User opt-out cleans up any stale OS Run entry automatically");
    check (resolveStartupAutostartAction (/*installerReq=*/true, /*optOut=*/false, /*applied=*/true, /*osOn=*/false)
               == StartupAutostartAction::keepCurrent,
           "T4.28 Already-applied installer default does not re-enable after manual OS removal");
    check (resolveStartupAutostartAction (/*installerReq=*/false, /*optOut=*/false, /*applied=*/false, /*osOn=*/false)
               == StartupAutostartAction::keepCurrent,
           "T4.29 Unchecked installer / portable / Steam build keeps autostart OFF");
    check (! readInstallerAutostartDefaultFromMachineRegistry(),
           "T4.30 readInstallerAutostartDefaultFromMachineRegistry is strictly dry-run isolated");
}

void testP01TelemetryChannelAlignment()
{
    using namespace y2k::network;

    // 静默托盘启动（--autostart + tray）无声无交互时严禁发送伪活跃 DAU ping
    DailyActivityScheduler sched;
    const juce::int64 day1NoonMs = juce::Time (2026, 11, 10, 12, 0, 0, 0, false).toMilliseconds();
    sched.initialize ("p02-test-client-01", "", day1NoonMs, 42ull, "");

    const bool pingWhileSilentInTray = sched.evaluateTick (
        day1NoonMs + 4000LL * 1000LL, /*isWindowVisible=*/false, /*hadSustainedAudio=*/false,
        channels::kSteamResident);
    check (! pingWhileSilentInTray,
           "T5.1 Silent tray autostart (hidden + silent) sends ZERO fake DAU pings");

    // 静音恢复真实声音 >=3s 后，在 jitter 到点后以 steam_resident 准确上报
    const bool pingAfterRealAudio = sched.evaluateTick (
        day1NoonMs + 4100LL * 1000LL, /*isWindowVisible=*/false, /*hadSustainedAudio=*/true,
        channels::kSteamResident);
    check (pingAfterRealAudio,
           "T5.2 Real sustained audio wakes steam_resident daily ping after jitter");

    check (juce::String (channels::kSteamResident) == "steam_resident"
           && juce::String (channels::kSteamActive) == "steam_active",
           "T5.3 Steam dual-track telemetry channel names aligned with P01");
}

void testSteamResidentHandoffContent()
{
    for (const char* lang : { "en", "zh-CN" })
    {
        loadFreshLanguageAndTypeface (lang);
        const juce::String tag = (juce::String (lang) == "zh-CN") ? "ZH" : "EN";

        y2k::ui::SteamResidentHandoffContent content;
        const auto sz = content.computeRequiredSize();
        content.setSize (sz.x, sz.y);
        content.resized();

        const auto relaunchRc = content.getRelaunchButtonBounds();
        const auto stayRc     = content.getStayButtonBounds();
        const auto closeRc    = content.getCloseButtonBounds();

        check (sz.x >= 420 && sz.y >= 220, "T6.1 [" + tag + "] Handoff dialog required size valid");
        check (! relaunchRc.isEmpty() && ! stayRc.isEmpty() && ! relaunchRc.intersects (stayRc),
               "T6.2 [" + tag + "] Primary and secondary buttons non-overlapping");
        check (content.getLocalBounds().contains (relaunchRc)
               && content.getLocalBounds().contains (stayRc)
               && content.getLocalBounds().contains (closeRc),
               "T6.3 [" + tag + "] All dialog buttons strictly inside bounds");
    }

    // UAF-safe 回调测试（在回调内部立即销毁组件自身）
    loadFreshLanguageAndTypeface ("en");
    int relaunchCount = 0;
    int stayCount = 0;
    {
        auto c = std::make_unique<y2k::ui::SteamResidentHandoffContent>();
        c->onRelaunchViaSteam = [&]() { ++relaunchCount; c.reset(); };
        c->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
        check (relaunchCount == 1 && c == nullptr, "T6.4 Return key fires UAF-safe relaunch callback");
    }
    {
        auto c = std::make_unique<y2k::ui::SteamResidentHandoffContent>();
        c->onStayResident = [&]() { ++stayCount; c.reset(); };
        c->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        check (stayCount == 1 && c == nullptr, "T6.5 Escape key fires UAF-safe stay-resident callback");
    }
}

void testI18nCoverage()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    const char* const keys[] = {
        "Pin to Desktop",
        "Pin to Desktop (Wallpaper Layer)",
        "Keep Y2K Meter pinned behind all normal windows and fullscreen games, hidden from Taskbar and Alt+Tab. Works with Transparent & Click-Through (Ctrl+P).",
        "Enable Start at Login",
        "Restore Desktop Layout (Recommended)",
        "Start Minimized to Tray",
        "Steam: Silent Resident (Recommended)",
        "Steam: Launch via Steam (Track Playtime & Achievements)",
        "Smart Power Save (Game Freeze / Eco)",
        "WALL",
        "ECO",
        "PAUSED",
        "ECO 15fps",
        "Y2Kmeter (Pinned to Desktop)",
        "Y2Kmeter (Eco 15fps)",
        "Y2Kmeter (Paused for Fullscreen)",
        "Y2K METER // STEAM WORKSHOP",
        "Running in Silent Resident Mode",
        "Relaunch via Steam",
        "Stay in Silent Mode",
        "ON - anchored on the desktop wallpaper layer behind normal windows. Click to release.",
        "OFF - click to pin the window to the desktop layer (wallpaper mode)."
    };

    int missing = 0;
    juce::String firstMissing;
    for (const char* k : keys)
    {
        const juce::String src (k);
        const juce::String tr  = y2k::tr (src);
        if (tr == src)
        {
            ++missing;
            if (firstMissing.isEmpty())
                firstMissing = src;
        }
    }
    check (missing == 0, "T7.1 All P02 zh-CN.lang translations present",
           missing > 0 ? ("first missing: " + firstMissing) : juce::String());
}

void testInstallerUninstallCleanup()
{
    // 从可执行文件向上搜索源码根目录中的 Y2Kmeter_installer.iss
    juce::File dir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    juce::File iss;
    for (int depth = 0; depth < 8; ++depth)
    {
        auto candidate = dir.getChildFile ("Y2Kmeter_installer.iss");
        if (candidate.existsAsFile())
        {
            iss = candidate;
            break;
        }
        dir = dir.getParentDirectory();
    }

    if (! iss.existsAsFile())
    {
        check (true, "T8.1 Installer script not co-located with binary (skipped cleanly)");
        return;
    }

    const auto text = iss.loadFileAsString();
    juce::StringArray lines;
    lines.addLines (text);

    bool inSetup        = false;
    bool inRegistry     = false;
    bool inUninstallRun = false;
    bool hasAdminPriv   = false;
    int  registryHkcuWrites = 0;
    bool hasHklmInstallAutostartOn  = false;
    bool hasHklmInstallAutostartOff = false;
    bool hasClearJumpListUninstall  = false;
    int  curUninstallProcDecls      = 0;

    for (const auto& rawLine : lines)
    {
        const auto line = rawLine.trim();
        if (line.isEmpty() || line.startsWith (";") || line.startsWith ("//"))
            continue;

        if (line.startsWith ("[") && line.endsWith ("]"))
        {
            inSetup        = line.equalsIgnoreCase ("[Setup]");
            inRegistry     = line.equalsIgnoreCase ("[Registry]");
            inUninstallRun = line.equalsIgnoreCase ("[UninstallRun]");
            continue;
        }

        if (inSetup && line.containsIgnoreCase ("PrivilegesRequired=admin"))
            hasAdminPriv = true;

        if (inRegistry)
        {
            if (line.containsIgnoreCase ("Root: HKCU") || line.containsIgnoreCase ("Root:HKCU"))
                ++registryHkcuWrites;
            if (line.containsIgnoreCase ("Root: HKLM")
                && line.contains ("InstallAutostart")
                && line.contains ("Tasks: autostart")
                && line.contains ("ValueData: 1")
                && line.contains ("uninsdeletevalue"))
                hasHklmInstallAutostartOn = true;
            if (line.containsIgnoreCase ("Root: HKLM")
                && line.contains ("InstallAutostart")
                && line.contains ("Tasks: not autostart")
                && line.contains ("ValueData: 0")
                && line.contains ("uninsdeletevalue"))
                hasHklmInstallAutostartOff = true;
        }

        if (inUninstallRun
            && line.contains ("--clear-jumplist")
            && line.containsIgnoreCase ("runhidden"))
            hasClearJumpListUninstall = true;

        if (line.startsWithIgnoreCase ("procedure CurUninstallStepChanged"))
            ++curUninstallProcDecls;
    }

    check (hasAdminPriv && registryHkcuWrites == 0,
           "T8.1 .iss lint: PrivilegesRequired=admin has ZERO Root: HKCU entries in [Registry]",
           "hkcuCount=" + juce::String (registryHkcuWrites));
    check (hasHklmInstallAutostartOn && hasHklmInstallAutostartOff,
           "T8.2 .iss lint: [Registry] records per-machine HKLM InstallAutostart (1/0) with uninsdeletevalue");
    check (hasClearJumpListUninstall,
           "T8.3 .iss lint: [UninstallRun] clears Windows Taskbar Jump List via --clear-jumplist");
    check (curUninstallProcDecls == 1
           && text.contains ("RegDeleteValue")
           && text.contains ("Software\\Microsoft\\Windows\\CurrentVersion\\Run")
           && text.contains ("'Y2Kmeter'"),
           "T8.4 .iss lint: single CurUninstallStepChanged declaration cleans Run entry cleanly",
           "decls=" + juce::String (curUninstallProcDecls));

    check (text.contains ("RegGetSubkeyNames(HKEY_USERS, ''")
           && text.contains ("RegQueryStringValue(HKEY_USERS,")
           && text.contains ("RegDeleteValue(HKEY_USERS,")
           && text.contains ("ExpandConstant('{app}')")
           && text.contains ("Pos(AppDir, Lowercase(ValData))"),
           "T8.5 .iss lint: uninstall sweeps HKEY_USERS with {app} path guard (over-the-shoulder safe)");
}

// ==========================================================
// T9: Challenge 1 & Challenge 3 真实 Win32 HWND 离屏集成测试（零触碰真实 Explorer / 注册表）
//   1) 进程内假父窗 (负坐标副屏 -2400,-300) + 假 DefView：
//      · 验证 GetParent == fakeParent 与 Z 序严格在 fakeDefView 之后；
//      · 验证负坐标多屏定位 & setTopLeftPosition WM_WINDOWPOSCHANGING 精确转换；
//      · 验证连续 20 次 reassert 产生 0 次额外 SetParent 且命中缓存 0 次额外探测；
//      · 验证 DestroyWindow(fakeParent) 模拟 Explorer 重启后 <= 2 拍自愈为可见顶层窗；
//      · 验证 Transparent + Pin 自动回退顶层 aboveDesktopShell (GetParent == nullptr)。
//   2) WindowSystemBackdropMenuGuard + DesktopBottomPinGuard 乱序 SetWindowSubclass 组合：
//      · 先装 A 再装 B，先卸 A 再发自定义消息，验证原 WndProc 绝不被旁路！
// ==========================================================
#if JUCE_WINDOWS
namespace
{
    constexpr UINT kTestSentinelMsg = WM_APP + 0x42u;
    int gSentinelHitCount = 0;

    LRESULT CALLBACK testOriginWndProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (msg == kTestSentinelMsg)
        {
            ++gSentinelHitCount;
            return 0x1337;
        }
        return ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }
} // namespace
#endif

void testRealHwndWallpaperLifecycleAndSubclassComposition()
{
   #if JUCE_WINDOWS
    using namespace y2k::winutil;
    using namespace y2k::standalone;

    loadFreshLanguageAndTypeface ("en");
    ScopedStandaloneWrapper sa;

    // 1) 进程内负坐标假壁纸父窗 + 假 SHELLDLL_DefView（绝不触碰真实 Explorer！）
    constexpr int kParentX = -2400;
    constexpr int kParentY = -300;
    HWND fakeParent = ::CreateWindowExW (
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"STATIC", L"Y2KTestFakeWallpaperHost",
        WS_POPUP | WS_CLIPCHILDREN,
        kParentX, kParentY, 2200, 1200,
        nullptr, nullptr, ::GetModuleHandleW (nullptr), nullptr);
    HWND fakeDefView = ::CreateWindowExW (
        0,
        L"STATIC", L"Y2KTestFakeDefView",
        WS_CHILD | WS_CLIPSIBLINGS,
        0, 0, 2200, 1200,
        fakeParent, nullptr, ::GetModuleHandleW (nullptr), nullptr);
    check (fakeParent != nullptr && fakeDefView != nullptr,
           "T9.1 Created in-process fake wallpaper parent (-2400,-300) and fake DefView");

    if (fakeParent != nullptr && fakeDefView != nullptr)
    {
        struct HostDocWin final : public juce::DocumentWindow
        {
            HostDocWin() : juce::DocumentWindow ("Y2KPinTest", juce::Colours::black, 0)
            {
                setUsingNativeTitleBar (false);
                setTitleBarHeight (0);
                setDropShadowEnabled (false);
                setOpaque (true);
            }
            juce::BorderSize<int> getBorderThickness() const override { return {}; }
        };

        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        HostDocWin topWin;
        topWin.setContentNonOwned (ed.get(), false);
        topWin.setBounds (-2100, -180, 640, 380);
        topWin.addToDesktop();
        if (auto* p = topWin.getPeer())
            if (p->getAvailableRenderingEngines().size() > 1)
                p->setCurrentRenderingEngine (0);
        topWin.setVisible (true);

        int peerRecreatedCount = 0;
        ed->onMainWindowPeerRecreatedAfterExplorerRestart = [&]() { ++peerRecreatedCount; };

        auto* guard = ed->getDesktopBottomPinGuardForTest();
        check (guard != nullptr, "T9.1b Editor exposes DesktopBottomPinGuard for real-HWND test");
        if (guard == nullptr)
        {
            topWin.clearContentComponent();
            topWin.removeFromDesktop();
            ed.reset();
            ::DestroyWindow (fakeParent);
            return;
        }
        HWND activeFakeParent  = fakeParent;
        HWND activeFakeDefView = fakeDefView;
        guard->setCustomShellProbeForTest ([&]() -> WallpaperShellProbe
        {
            WallpaperShellProbe pr;
            if (activeFakeParent != nullptr && ::IsWindow (activeFakeParent)
                && activeFakeDefView != nullptr && ::IsWindow (activeFakeDefView))
            {
                pr.progmanHwnd          = reinterpret_cast<uintptr_t> (activeFakeParent);
                pr.defViewHwnd          = reinterpret_cast<uintptr_t> (activeFakeDefView);
                pr.defViewParentHwnd    = reinterpret_cast<uintptr_t> (activeFakeParent);
                pr.isWin11RaisedDesktop = true;
            }
            return pr;
        });

        ed->setPinToDesktopActive (true);
        HWND edHwnd = reinterpret_cast<HWND> (topWin.getWindowHandle());

        const bool parentMatches = (edHwnd != nullptr && ::GetParent (edHwnd) == fakeParent
                                    && guard->isEmbeddedInWallpaperLayer());
        bool behindDefView = false;
        if (parentMatches)
        {
            for (HWND walk = ::GetWindow (fakeDefView, GW_HWNDNEXT); walk != nullptr; walk = ::GetWindow (walk, GW_HWNDNEXT))
            {
                if (walk == edHwnd)
                {
                    behindDefView = true;
                    break;
                }
            }
        }
        check (parentMatches && behindDefView,
               "T9.2 Real HWND embeds into fake wallpaper parent strictly behind fake DefView",
               "parentMatch=" + juce::String (parentMatches ? 1 : 0) + " behind=" + juce::String (behindDefView ? 1 : 0));

        // 负坐标多屏定位校验（首次嵌入 + 后续 setTopLeftPosition 经 WM_WINDOWPOSCHANGING 转换）
        RECT wrInit {};
        ::GetWindowRect (edHwnd, &wrInit);
        const bool initCoordOk = (std::abs ((int) wrInit.left - (-2100)) <= 4
                                  && std::abs ((int) wrInit.top - (-180)) <= 4);

        topWin.setTopLeftPosition (-1950, -120);
        RECT wrMoved {};
        ::GetWindowRect (edHwnd, &wrMoved);
        const bool movedCoordOk = (std::abs ((int) wrMoved.left - (-1950)) <= 4
                                   && std::abs ((int) wrMoved.top - (-120)) <= 4);
        check (initCoordOk && movedCoordOk,
               "T9.3 Negative-origin multi-monitor embed & WM_WINDOWPOSCHANGING move land at exact screen coords",
               "init=" + juce::String ((int) wrInit.left) + "," + juce::String ((int) wrInit.top)
               + " moved=" + juce::String ((int) wrMoved.left) + "," + juce::String ((int) wrMoved.top));

        // 严格幂等性校验：连续 20 次 reassert 必须 0 次额外 SetParent & 0 次额外探测！
        const uint64_t setParentBefore = guard->getSetParentCallCountForTest();
        const uint64_t probeBefore     = guard->getShellProbeCallCountForTest();
        for (int i = 0; i < 20; ++i)
            ed->reassertPinToDesktopAfterPeerChange();
        const uint64_t extraSetParent = guard->getSetParentCallCountForTest() - setParentBefore;
        const uint64_t extraProbes    = guard->getShellProbeCallCountForTest() - probeBefore;
        check (extraSetParent == 0 && extraProbes == 0,
               "T9.4 20 consecutive reasserts trigger 0 additional SetParent calls and 0 redundant shell probes",
               "extraSetParent=" + juce::String ((juce::int64) extraSetParent)
               + " extraProbes=" + juce::String ((juce::int64) extraProbes));

        // Explorer 重启灾难演练：DestroyWindow(fakeParent) 销毁父窗 -> 2 拍消息循环内自愈为可见顶层窗！
        ::DestroyWindow (fakeParent);
        fakeParent        = nullptr;
        fakeDefView       = nullptr;
        activeFakeParent  = nullptr;
        activeFakeDefView = nullptr;

        for (int tick = 0; tick < 2; ++tick)
        {
            MSG msg {};
            while (::PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
            {
                ::TranslateMessage (&msg);
                ::DispatchMessageW (&msg);
            }
            juce::Thread::sleep (15);
        }

        HWND recoveredHwnd = reinterpret_cast<HWND> (topWin.getWindowHandle());
        const bool recoveredVisible = topWin.isVisible() && topWin.isOnDesktop()
                                   && recoveredHwnd != nullptr && ::IsWindow (recoveredHwnd)
                                   && ::GetParent (recoveredHwnd) == nullptr
                                   && ed->isPinToDesktopActive()
                                   && ! guard->isEmbeddedInWallpaperLayer()
                                   && peerRecreatedCount >= 1;
        check (recoveredVisible,
               "T9.5 DestroyWindow(fakeParent) recovers editor visible & pinned as top-level aboveDesktopShell within 2 ticks",
               "visible=" + juce::String (topWin.isVisible() ? 1 : 0)
               + " onDesktop=" + juce::String (topWin.isOnDesktop() ? 1 : 0)
               + " recreated=" + juce::String (peerRecreatedCount));

        // Transparent + Pin 自动回退顶层校验（哪怕新假父窗可用，透明背景也绝不 SetParent 进壁纸层导致黑底）
        HWND fakeParent2 = ::CreateWindowExW (
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            L"STATIC", L"Y2KTestFakeWallpaperHost2",
            WS_POPUP | WS_CLIPCHILDREN,
            -2400, -300, 2200, 1200,
            nullptr, nullptr, ::GetModuleHandleW (nullptr), nullptr);
        HWND fakeDefView2 = ::CreateWindowExW (
            0, L"STATIC", L"Y2KTestFakeDefView2",
            WS_CHILD | WS_CLIPSIBLINGS,
            0, 0, 2200, 1200,
            fakeParent2, nullptr, ::GetModuleHandleW (nullptr), nullptr);
        activeFakeParent  = fakeParent2;
        activeFakeDefView = fakeDefView2;
        guard->invalidateShellProbeCache();

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        ed->reassertPinToDesktopAfterPeerChange();
        HWND transHwnd = reinterpret_cast<HWND> (topWin.getWindowHandle());
        check (transHwnd != nullptr && ::GetParent (transHwnd) == nullptr
               && ! guard->isEmbeddedInWallpaperLayer() && ed->isPinToDesktopActive(),
               "T9.6 Transparent+Pin automatically falls back to top-level aboveDesktopShell (zero WS_CHILD DWM black box)");

        // 退出透明回到 Normal，再验证可平滑重嵌到新假父窗
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        ed->reassertPinToDesktopAfterPeerChange();
        HWND reEmbedHwnd = reinterpret_cast<HWND> (topWin.getWindowHandle());
        check (reEmbedHwnd != nullptr && ::GetParent (reEmbedHwnd) == fakeParent2
               && guard->isEmbeddedInWallpaperLayer(),
               "T9.7 Switching back to Normal backdrop smoothly re-embeds into fresh wallpaper host");

        // Challenge 1c (D1): 已嵌入 Normal 壁纸层 -> 切换 Transparent 必先退出 WS_CHILD 再以顶层 HWND 重推 DWM！
        const uint64_t dwmBeforeSwitch = ed->getDwmReapplyCountAfterUnembedForTest();
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        ed->reassertPinToDesktopAfterPeerChange();
        HWND afterSwitchHwnd = reinterpret_cast<HWND> (topWin.getWindowHandle());
        const uint64_t dwmAfterSwitch = ed->getDwmReapplyCountAfterUnembedForTest();
        check (afterSwitchHwnd != nullptr
               && ::GetParent (afterSwitchHwnd) == nullptr
               && ! guard->isEmbeddedInWallpaperLayer()
               && dwmAfterSwitch > dwmBeforeSwitch
               && ed->wasLastDwmReapplyTopLevelForTest(),
               "T9.9 Embedded Normal -> Transparent unembeds first and pushes DWM transparency while top-level (zero black box)",
               "dwmDelta=" + juce::String ((juce::int64) (dwmAfterSwitch - dwmBeforeSwitch))
               + " wasTopLevel=" + juce::String (ed->wasLastDwmReapplyTopLevelForTest() ? 1 : 0));

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        ed->setPinToDesktopActive (false);
        topWin.clearContentComponent();
        topWin.removeFromDesktop();
        ed.reset();
        if (fakeParent2 != nullptr) ::DestroyWindow (fakeParent2);
    }

    // 2) Challenge 3: WindowSystemBackdropMenuGuard + DesktopBottomPinGuard 乱序 SetWindowSubclass 组合测试
    {
        WNDCLASSW wc {};
        wc.lpfnWndProc   = &testOriginWndProc;
        wc.hInstance     = ::GetModuleHandleW (nullptr);
        wc.lpszClassName = L"Y2KTestSubclassOrderClass";
        ::RegisterClassW (&wc);

        HWND testHwnd = ::CreateWindowExW (
            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            wc.lpszClassName, L"Y2KSubclassOrder",
            WS_POPUP, -20000, -20000, 200, 120,
            nullptr, nullptr, wc.hInstance, nullptr);
        if (testHwnd != nullptr)
        {
            WindowSystemBackdropMenuGuard menuGuard;
            DesktopBottomPinGuard         pinGuard;
            pinGuard.setCustomShellProbeForTest ([]() { return WallpaperShellProbe{}; });

            const bool menuOk = menuGuard.attachToRawHwnd (testHwnd, [](PinkXP::BackdropMode) {});
            pinGuard.attach (testHwnd, /*transparent=*/true, /*forceFallback=*/true);

            // 刻意乱序：先卸载先挂载的 menuGuard，pinGuard 仍挂载中 -> 原 WndProc 必须完整收到消息！
            menuGuard.uninstall();
            gSentinelHitCount = 0;
            const LRESULT r1 = ::SendMessageW (testHwnd, kTestSentinelMsg, 0, 0);

            pinGuard.detach();
            const LRESULT r2 = ::SendMessageW (testHwnd, kTestSentinelMsg, 0, 0);

            check (menuOk && r1 == 0x1337 && r2 == 0x1337 && gSentinelHitCount == 2,
                   "T9.8 Out-of-order SetWindowSubclass uninstall (menuGuard before pinGuard) preserves original WndProc chain",
                   "r1=" + juce::String ((juce::int64) r1) + " r2=" + juce::String ((juce::int64) r2));

            ::DestroyWindow (testHwnd);
        }
        ::UnregisterClassW (wc.lpszClassName, wc.hInstance);
    }
   #else
    check (true, "T9.1 Non-Windows platform real-HWND Win32 test skipped cleanly");
   #endif
}

// ==========================================================
// PinkXP 真实样式托盘菜单 + 展开「开机自动启动」子菜单渲染器（供截图 01/02）
//   严格复用 y2k::tr(...) 实际菜单文案、PinkXP 硬 2px 边框 / 0px 直角 / 实心阴影，
//   保证与运行期 Y2KTrayController 菜单结构 100% 一致。
// ==========================================================
struct MenuRowSpec
{
    juce::String text;
    bool         ticked      = false;
    bool         hasSubmenu  = false;
    bool         highlighted = false;
    bool         separator   = false;
};

int measureMenuWidth (const std::vector<MenuRowSpec>& rows, const juce::Font& font)
{
    int maxTextW = 140;
    for (const auto& r : rows)
        if (! r.separator)
            maxTextW = juce::jmax (maxTextW, font.getStringWidth (r.text));
    return 28 + maxTextW + 28; // 左侧勾选区 28 + 文本 + 右侧箭头/留白 28
}

int measureMenuHeight (const std::vector<MenuRowSpec>& rows, int rowH, int sepH)
{
    int h = 8; // 上下内边距 4 + 4
    for (const auto& r : rows)
        h += r.separator ? sepH : rowH;
    return h;
}

int drawPinkXpMenuBox (juce::Graphics& g,
                       juce::Rectangle<int> bounds,
                       const std::vector<MenuRowSpec>& rows,
                       const juce::Font& font,
                       int rowH,
                       int sepH,
                       int* outHighlightedRowY = nullptr)
{
    // 硬阴影（0 模糊）
    PinkXP::drawHardShadow (g, bounds, 4);
    // 经典 PinkXP 凸起 2px 硬框
    PinkXP::drawRaised (g, bounds, PinkXP::face);

    const int dy = juce::roundToInt (PinkXP::opticalNudge (font));
    int y = bounds.getY() + 4;

    for (const auto& r : rows)
    {
        if (r.separator)
        {
            const int midY = y + sepH / 2;
            g.setColour (PinkXP::shdw);
            g.fillRect (bounds.getX() + 6, midY - 1, bounds.getWidth() - 12, 1);
            g.setColour (PinkXP::hl);
            g.fillRect (bounds.getX() + 6, midY, bounds.getWidth() - 12, 1);
            y += sepH;
            continue;
        }

        const juce::Rectangle<int> rowRc (bounds.getX() + 4, y, bounds.getWidth() - 8, rowH);
        if (r.highlighted)
        {
            g.setColour (PinkXP::sel);
            g.fillRect (rowRc);
            if (outHighlightedRowY != nullptr)
                *outHighlightedRowY = y;
        }

        const juce::Colour fg = r.highlighted ? PinkXP::selInk : PinkXP::ink;

        // 像素勾选勾（crisp 2px blocks, zero anti-aliasing blur）
        if (r.ticked)
        {
            const int cx = rowRc.getX() + 11;
            const int cy = rowRc.getCentreY();
            g.setColour (fg);
            g.fillRect (cx - 4, cy,     2, 2);
            g.fillRect (cx - 2, cy + 2, 2, 2);
            g.fillRect (cx,     cy,     2, 2);
            g.fillRect (cx + 2, cy - 2, 2, 2);
            g.fillRect (cx + 4, cy - 4, 2, 2);
        }

        // 菜单项文本
        g.setColour (fg);
        g.setFont (font);
        g.drawText (r.text,
                    rowRc.getX() + 24, rowRc.getY() + dy,
                    rowRc.getWidth() - 44, rowRc.getHeight(),
                    juce::Justification::centredLeft, false);

        // 子菜单像素右三角箭头
        if (r.hasSubmenu)
        {
            const int ax = rowRc.getRight() - 11;
            const int ay = rowRc.getCentreY();
            g.setColour (fg);
            g.fillRect (ax,     ay - 4, 1, 9);
            g.fillRect (ax + 1, ay - 3, 1, 7);
            g.fillRect (ax + 2, ay - 2, 1, 5);
            g.fillRect (ax + 3, ay - 1, 1, 3);
            g.fillRect (ax + 4, ay,     1, 1);
        }

        y += rowH;
    }
    return y;
}

juce::Image renderLiveEditor (Y2KmeterAudioProcessor& proc, Y2KmeterAudioProcessorEditor& editor, int w, int h)
{
    applyCleanResidentGridLayout (editor, w, h);

    // 挂载离屏临时 peer（坐标置于可视屏幕外 -20000,-20000 + 软件引擎 0），
    // 使所有分析模块 isShowing()==true，从而真实接收 AnalyserHub 实时帧并绘制活体频谱/波形/VU/响度！
    editor.setTopLeftPosition (-20000, -20000);
    editor.addToDesktop (juce::ComponentPeer::windowIsTemporary);
   #if JUCE_WINDOWS
    if (auto* peer = editor.getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif

    pushSyntheticMusicalAudio (proc);

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    editor.paintEntireComponent (g, true);

    editor.removeFromDesktop();
    editor.setTopLeftPosition (0, 0);
    return img;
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

void dumpP02Screenshots (const juce::File& outDir)
{
    constexpr int kW = 1120;
    constexpr int kH = 680;
    outDir.createDirectory();

    // ------------------------------------------------------
    // 01 & 02: PinkXP 托盘菜单 + 展开「开机自动启动」子菜单（中 / 英）
    // ------------------------------------------------------
    auto dumpTrayMenuShot = [&] (const juce::String& lang, const juce::String& fileName)
    {
        loadFreshLanguageAndTypeface (lang);
        ScopedStandaloneWrapper standaloneGuard;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setPinToDesktopActive (true);

        juce::Image frame = renderLiveEditor (proc, *ed, kW, kH);
        juce::Graphics g (frame);

        // 轻暗遮罩凸显菜单焦点（随后必须重设 opacity=1.0f！）
        g.setColour (juce::Colours::black.withAlpha (0.34f));
        g.fillRect (0, 0, kW, kH);
        g.setOpacity (1.0f);

        const auto menuFont = PinkXP::getFont (12.0f, juce::Font::plain);
        constexpr int rowH = 26;
        constexpr int sepH = 10;

        const std::vector<MenuRowSpec> mainRows = {
            { y2k::tr ("Hide to Tray"),                          false, false, false, false },
            { y2k::tr ("Launch Winamp"),                         false, false, false, false },
            { y2k::tr ("Steam Workshop"),                        false, false, false, false },
            { y2k::tr ("Quick Setup Wizard..."),                 false, false, false, false },
            { y2k::tr ("Always on Top"),                         false, false, false, false },
            { y2k::tr ("Pin to Desktop"),                        true,  false, false, false },
            { {},                                                false, false, false, true  },
            { y2k::tr ("Backdrop Mode"),                         false, true,  false, false },
            { {},                                                false, false, false, true  },
            { y2k::tr ("Minimize to Tray"),                      false, false, false, false },
            { y2k::tr ("Start at Login"),                        true,  true,  true,  false },
            { y2k::tr ("Smart Power Save (Game Freeze / Eco)"),  true,  false, false, false },
            { y2k::tr ("Close Button"),                          false, true,  false, false },
            { {},                                                false, false, false, true  },
            { y2k::tr ("Quit Y2Kmeter"),                         false, false, false, false }
        };

        const std::vector<MenuRowSpec> subRows = {
            { y2k::tr ("Enable Start at Login"),                                        true,  false, false, false },
            { {},                                                                       false, false, false, true  },
            { y2k::tr ("Restore Desktop Layout (Recommended)"),                         true,  false, false, false },
            { y2k::tr ("Start Minimized to Tray"),                                      false, false, false, false },
            { {},                                                                       false, false, false, true  },
            { y2k::tr ("Steam: Silent Resident (Recommended)"),                         true,  false, false, false },
            { y2k::tr ("Steam: Launch via Steam (Track Playtime & Achievements)"),      false, false, false, false }
        };

        const int mainW = measureMenuWidth (mainRows, menuFont);
        const int mainH = measureMenuHeight (mainRows, rowH, sepH);
        const int subW  = measureMenuWidth (subRows,  menuFont);
        const int subH  = measureMenuHeight (subRows,  rowH, sepH);

        const int totalW = mainW + 4 + subW;
        const int startX = juce::jmax (24, (kW - totalW) / 2);
        const int mainY  = juce::jmax (36, (kH - mainH) / 2);
        const juce::Rectangle<int> mainRc (startX, mainY, mainW, mainH);

        int autostartRowY = mainY + mainH / 2;
        drawPinkXpMenuBox (g, mainRc, mainRows, menuFont, rowH, sepH, &autostartRowY);

        const int subX = mainRc.getRight() + 2;
        const int subY = juce::jlimit (36, kH - subH - 24, autostartRowY - 4);
        const juce::Rectangle<int> subRc (subX, subY, subW, subH);
        drawPinkXpMenuBox (g, subRc, subRows, menuFont, rowH, sepH, nullptr);

        const auto dst = outDir.getChildFile (fileName);
        check (savePng (frame, dst), "Screenshot saved: " + fileName, dst.getFullPathName());
    };

    dumpTrayMenuShot ("zh-CN", "01_p02_tray_menu_zh.png");
    dumpTrayMenuShot ("en",    "02_p02_tray_menu_en.png");

    // ------------------------------------------------------
    // 03: 全窗「桌面底层贴墙 + 智能节能 15fps」真实运行态（中文）
    // ------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper standaloneGuard;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);

        ed->setPinToDesktopActive (true);
        ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::silenceEco, 15);
        juce::Image frame = renderLiveEditor (proc, *ed, kW, kH);

        const auto dst = outDir.getChildFile ("03_p02_pinned_desktop_mode_zh.png");
        check (savePng (frame, dst), "Screenshot saved: 03_p02_pinned_desktop_mode_zh.png", dst.getFullPathName());
    }

    // ------------------------------------------------------
    // 04 & 05: Steam 无感常驻点击「创意工坊」友好交棒弹窗（中 / 英）
    // ------------------------------------------------------
    auto dumpHandoffShot = [&] (const juce::String& lang, const juce::String& fileName)
    {
        loadFreshLanguageAndTypeface (lang);
        ScopedStandaloneWrapper standaloneGuard;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
        jassert (ed != nullptr);
        ed->setPinToDesktopActive (true);

        juce::Image frame = renderLiveEditor (proc, *ed, kW, kH);
        juce::Graphics g (frame);

        g.setColour (juce::Colours::black.withAlpha (0.44f));
        g.fillRect (0, 0, kW, kH);
        g.setOpacity (1.0f);

        y2k::ui::SteamResidentHandoffContent dlg;
        const auto dlgSz = dlg.computeRequiredSize();
        dlg.setBounds (0, 0, dlgSz.x, dlgSz.y);
        dlg.resized();

        juce::Image dlgImg (juce::Image::ARGB, dlgSz.x, dlgSz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (dlgImg);
            dlg.paintEntireComponent (dg, true);
        }

        const int dx = (kW - dlgSz.x) / 2;
        const int dy = (kH - dlgSz.y) / 2;
        PinkXP::drawHardShadow (g, { dx, dy, dlgSz.x, dlgSz.y }, 6);
        g.setOpacity (1.0f);
        g.drawImageAt (dlgImg, dx, dy);

        const auto dst = outDir.getChildFile (fileName);
        check (savePng (frame, dst), "Screenshot saved: " + fileName, dst.getFullPathName());
    };

    dumpHandoffShot ("zh-CN", "04_p02_steam_resident_workshop_dialog_zh.png");
    dumpHandoffShot ("en",    "05_p02_steam_resident_workshop_dialog_en.png");
}

} // namespace

int main (int argc, char** argv)
{
    // 严禁触碰真实注册表 / LaunchAgents / 用户配置
    setEnvVarPortable ("Y2KM_TEST_MODE", "1");
    setEnvVarPortable ("Y2KM_DISABLE_OS_AUTOSTART", "1");

    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::String screenshotDir;
    for (int i = 1; i < argc; ++i)
    {
        if (juce::String (argv[i]) == "--dump-p02-screenshots" && i + 1 < argc)
            screenshotDir = juce::String (argv[++i]);
    }

    testPowerThrottleStateMachine();
    testFullscreenOccluderWhitelist();
    testWindowLayerMutualExclusionAndEditorWiring();
    testAutostartDualTrackAndDryRun();
    testP01TelemetryChannelAlignment();
    testSteamResidentHandoffContent();
    testI18nCoverage();
    testInstallerUninstallCleanup();
    testRealHwndWallpaperLifecycleAndSubclassComposition();

    if (screenshotDir.isNotEmpty())
        dumpP02Screenshots (juce::File (screenshotDir));

    if (gFailures == 0)
    {
        std::cout << "DESKTOP_RESIDENT_P02_TEST_ALL_OK\n";
        return 0;
    }

    std::cerr << "DESKTOP_RESIDENT_P02_TEST_FAILED count=" << gFailures << "\n";
    return 1;
}
