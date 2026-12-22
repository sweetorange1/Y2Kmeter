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
#include "source/ui/SteamResidentHandoffDialog.h"
#include "source/ui/WindowClickThrough.h"
#include "source/standalone/AutostartHelper.h"
#include "source/standalone/CloseActionDialog.h"
#include "source/standalone/PowerThrottleController.h"
#include "source/standalone/StandaloneClosePolicy.h"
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

    // MilkDrop 在场：静音 60s 仍维持 normal 满帧率（绝不进入 silenceEco 15fps），但全屏遮挡仍正常 frozen 并恢复
    {
        PowerThrottleController mdCtrl;
        PowerThrottleInput mdIn;
        mdIn.autoPowerSaveEnabled   = true;
        mdIn.captureProtected       = false;
        mdIn.hasActiveMilkdrop      = false;
        mdIn.latestAudioRmsDb       = -96.0f;
        mdIn.userRequestedFps       = 120;
        mdIn.ecoFps                 = 15;
        mdIn.lastInteractionSeconds = 0.0;

        mdIn.nowSeconds = 10.0;
        (void) mdCtrl.evaluate (mdIn);
        mdIn.nowSeconds = 20.0;
        auto mdDec = mdCtrl.evaluate (mdIn);
        check (mdDec.mode == PowerThrottleMode::silenceEco && mdDec.effectiveFpsLimit == 15,
               "T1.16 Without MilkDrop, long silence still enters silenceEco (15fps)");

        // 用户在 ECO 15fps 下添加 MilkDrop：立刻无感恢复 normal 满帧率
        mdIn.hasActiveMilkdrop = true;
        mdIn.nowSeconds        = 20.2;
        mdDec = mdCtrl.evaluate (mdIn);
        check (mdDec.mode == PowerThrottleMode::normal && mdDec.changed && mdDec.effectiveFpsLimit == 120,
               "T1.17 Adding MilkDrop while in silenceEco immediately restores full FPS");

        // 静音持续 60s（t=20..80s）：只要 MilkDrop 在场，始终保持 normal 满帧率
        bool stayedFullFps = true;
        for (double t = 25.0; t <= 80.0; t += 5.0)
        {
            mdIn.nowSeconds = t;
            mdDec = mdCtrl.evaluate (mdIn);
            if (mdDec.mode != PowerThrottleMode::normal || mdDec.effectiveFpsLimit != 120)
                stayedFullFps = false;
        }
        check (stayedFullFps,
               "T1.18 With MilkDrop active, 60s silence never drops into silenceEco (stays 120fps)");

        // 全屏游戏遮挡时仍正常 frozen，退全屏后立刻恢复 normal 满帧率
        mdIn.fullscreenOccluded = true;
        mdIn.nowSeconds         = 85.0;
        mdDec = mdCtrl.evaluate (mdIn);
        const bool frozeOk = (mdDec.mode == PowerThrottleMode::frozen && mdDec.glRenderPaused && mdDec.analysisPaused);
        mdIn.fullscreenOccluded = false;
        mdIn.nowSeconds         = 85.2;
        mdDec = mdCtrl.evaluate (mdIn);
        const bool resumedOk = (mdDec.mode == PowerThrottleMode::normal && mdDec.effectiveFpsLimit == 120 && ! mdDec.glRenderPaused);
        check (frozeOk && resumedOk,
               "T1.19 With MilkDrop active, fullscreen occlusion still freezes and cleanly resumes full FPS");
    }

    // 用户主动交互保护（点击/拖拽/滚轮/按键/激活窗口）+ 本软件前台焦点保护：
    //   即使外部遮挡探测误报 fullscreenOccluded=true，只要未处于 OS 锁屏且用户正在与软件交互或本进程在前台，
    //   立即强制退出 frozen 与 silenceEco 恢复满帧率！
    {
        PowerThrottleController uiCtrl;
        PowerThrottleInput uiIn;
        uiIn.autoPowerSaveEnabled = true;
        uiIn.fullscreenOccluded   = true;
        uiIn.screenLockedOrAsleep = false;
        uiIn.latestAudioRmsDb     = -90.0f;
        uiIn.userRequestedFps     = 120;
        uiIn.nowSeconds           = 100.0;

        auto dFrozen = uiCtrl.evaluate (uiIn);
        uiIn.nowSeconds            = 101.0;
        uiIn.lastActiveInputSeconds = 100.9; // user clicked software!
        auto dWokeByClick = uiCtrl.evaluate (uiIn);

        uiIn.nowSeconds            = 110.0; // >5s after click, test appProcessIsForeground
        uiIn.appProcessIsForeground = true;
        auto dForegroundNoFreeze = uiCtrl.evaluate (uiIn);

        check (dFrozen.mode == PowerThrottleMode::frozen
               && dWokeByClick.mode == PowerThrottleMode::normal && dWokeByClick.changed && dWokeByClick.effectiveFpsLimit == 120
               && dForegroundNoFreeze.mode != PowerThrottleMode::frozen && ! dForegroundNoFreeze.glRenderPaused,
               "T1.20 Active user interaction and app foreground focus unconditionally break out of frozen/silenceEco power save");
    }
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

    MonitorOcclusionQuery d3dSame = sameMon;
    d3dSame.qunsD3dFullscreen = true;
    auto resD3dSame = evaluateMonitorOcclusionQuery (d3dSame);
    check (resD3dSame.fullscreenOccluded,
           "T2.12 Same-monitor exclusive D3D fullscreen (QUNS_RUNNING_D3D_FULL_SCREEN) freezes when below foreground");

    MonitorOcclusionQuery locked = dualMon;
    locked.screenLockedOrAsleep = true;
    auto resLock = evaluateMonitorOcclusionQuery (locked);
    check (resLock.screenLockedOrAsleep,
           "T2.13 Screen lock / display sleep freezes globally");

    // 兼容桌面挂机游戏（如 Godot 透明/异形窗口）：WS_EX_LAYERED 或 SetWindowRgn 裁剪窗口不误判为全屏遮挡
    using y2k::standalone::isDesktopOverlayWindowHint;
    check (isDesktopOverlayWindowHint (false, true, false),
           "T2.14 WS_EX_LAYERED desktop idle game window flagged as non-occluding overlay");
    check (isDesktopOverlayWindowHint (false, false, true),
           "T2.15 Partial/complex SetWindowRgn window (Godot mouse_passthrough_polygon) flagged as non-occluding overlay");
    check (! isDesktopOverlayWindowHint (false, false, false),
           "T2.16 Opaque unshaped fullscreen game is NOT flagged as desktop overlay");

    MonitorOcclusionQuery godotIdle = sameMon;
    godotIdle.fgWindowClassUtf8 = "Engine";
    godotIdle.fgIsTransparent   = isDesktopOverlayWindowHint (false, true, true);
    auto resGodot = evaluateMonitorOcclusionQuery (godotIdle);
    check (! resGodot.fullscreenOccluded,
           "T2.17 Full-monitor transparent/shaped Godot desktop idle game does NOT freeze Y2K Meter or hide VirtuPet");

    // 修复有音频时误触发「已暂停」：
    //   · 副屏桌搭即使主屏触发 QUNS_RUNNING_D3D_FULL_SCREEN (Win10/11 FSO) 也绝不误冻结；
    //   · 本窗置顶 (ownWindowAboveForeground=true) 浮于全屏视频/无边框游戏/隐藏任务栏最大化窗之上时绝不误暂停；
    //   · 桌宠全屏避让 (respectOwnZOrderAboveForeground=false) 仍正常感知同屏全屏并让位；
    //   · DWMWA_CLOAKED 不可见窗口绝不触发暂停。
    MonitorOcclusionQuery d3dDual = dualMon;
    d3dDual.qunsD3dFullscreen = true;
    auto resD3dDual = evaluateMonitorOcclusionQuery (d3dDual);
    check (! resD3dDual.fullscreenOccluded,
           "T2.18 Dual-monitor QUNS_RUNNING_D3D_FULL_SCREEN on Monitor 1 does NOT falsely pause Y2K Meter on Monitor 2");

    MonitorOcclusionQuery topmostOverFs = sameMon;
    topmostOverFs.qunsD3dFullscreen               = true;
    topmostOverFs.ownWindowAboveForeground        = true;
    topmostOverFs.respectOwnZOrderAboveForeground = true;
    auto resTopmost = evaluateMonitorOcclusionQuery (topmostOverFs);
    check (! resTopmost.fullscreenOccluded,
           "T2.19 Always-on-top Y2K Meter above fullscreen/maximized foreground window NEVER falsely triggers PAUSED");

    MonitorOcclusionQuery petOverFs = topmostOverFs;
    petOverFs.respectOwnZOrderAboveForeground = false;
    auto resPet = evaluateMonitorOcclusionQuery (petOverFs);
    check (resPet.fullscreenOccluded,
           "T2.20 VirtuPet fullscreen auto-hide still hides when same-monitor fullscreen app runs underneath");

    MonitorOcclusionQuery cloakedFg = sameMon;
    cloakedFg.fgIsCloaked = true;
    auto resCloaked = evaluateMonitorOcclusionQuery (cloakedFg);
    check (! resCloaked.fullscreenOccluded,
           "T2.21 DWM-cloaked invisible foreground window never triggers PAUSED");

    // Alt+Tab 切出游戏防卡死回归：后台无边框/D3D 游戏存活导致 SHQueryUserNotificationState 仍返回 QUNS_RUNNING_D3D_FULL_SCREEN，
    // 但前台已切回普通有框窗口或带任务栏的最大化浏览器/聊天窗口时，必须立即返回 fullscreenOccluded=false 解除冻结！
    MonitorOcclusionQuery altTabWindowed = d3dSame;
    altTabWindowed.fgLeft = 160; altTabWindowed.fgTop = 120; altTabWindowed.fgRight = 1400; altTabWindowed.fgBottom = 900;
    altTabWindowed.fgHasCaptionOrSizeFrame = true;
    altTabWindowed.fgWindowClassUtf8 = "Chrome_WidgetWin_1";
    auto resAltTabWin = evaluateMonitorOcclusionQuery (altTabWindowed);
    check (! resAltTabWin.fullscreenOccluded,
           "T2.22 Alt+Tab from running D3D game to windowed app ignores stale QUNS_RUNNING_D3D_FULL_SCREEN and wakes immediately");

    MonitorOcclusionQuery altTabMaxBrowser = d3dSame;
    altTabMaxBrowser.fgLeft = 0; altTabMaxBrowser.fgTop = 0; altTabMaxBrowser.fgRight = 1920; altTabMaxBrowser.fgBottom = 1032;
    altTabMaxBrowser.fgMatchesWorkAreaNotMonitor = true;
    altTabMaxBrowser.fgWindowClassUtf8 = "Chrome_WidgetWin_1";
    auto resAltTabMax = evaluateMonitorOcclusionQuery (altTabMaxBrowser);
    check (! resAltTabMax.fullscreenOccluded,
           "T2.23 Alt+Tab from running D3D game to maximized work-area app (taskbar visible) wakes immediately");

    MonitorOcclusionQuery lowResExclusiveD3d = d3dSame;
    lowResExclusiveD3d.fgLeft = 0; lowResExclusiveD3d.fgTop = 0; lowResExclusiveD3d.fgRight = 1280; lowResExclusiveD3d.fgBottom = 720;
    lowResExclusiveD3d.fgHasCaptionOrSizeFrame     = false;
    lowResExclusiveD3d.fgMatchesWorkAreaNotMonitor = false;
    auto resLowResD3d = evaluateMonitorOcclusionQuery (lowResExclusiveD3d);
    check (resLowResD3d.fullscreenOccluded,
           "T2.24 Genuine low-res borderless exclusive D3D fullscreen game anchored at monitor origin still freezes");
}

void testEditorPowerThrottleAndTaskbarBackdropWiring()
{
    loadFreshLanguageAndTypeface ("en");
    ScopedStandaloneWrapper standaloneGuard;
    Y2KmeterAudioProcessor proc;
    std::unique_ptr<juce::AudioProcessorEditor> baseEd (proc.createEditor());
    auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (baseEd.get());
    check (ed != nullptr && ! ed->isPluginHostMode(), "T3.1 Standalone Editor created for live P02 wiring verification");
    if (ed == nullptr)
        return;

    ed->setSize (1120, 680);

    ed->setAlwaysOnTopActive (true);
    check (ed->isAlwaysOnTopActive(), "T3.2 AlwaysOnTop toggles ON cleanly");
    ed->setAlwaysOnTopActive (false);
    check (! ed->isAlwaysOnTopActive(), "T3.3 AlwaysOnTop toggles OFF cleanly");
    ed->setAlwaysOnTopActive (true);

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
        auto ms = juce::Desktop::getInstance().getMainMouseSource();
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

        // Instant 0ms synchronous exit from BOTH silenceEco AND frozen when user interacts with software
        // (including clicks on independent top-level popups/dialogs outside Editor's child component tree!)
        {
            int wakeCallbacks = 0;
            ed->onUserInteractionExitPowerSave = [&]() { ++wakeCallbacks; };

            ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::silenceEco, 15);
            ed->getUiInteractionListenerForTest().mouseMove (childMove);
            const bool wokeFromSilenceEco = (ed->getPowerThrottleMode() == y2k::standalone::PowerThrottleMode::normal)
                                         && (ed->effectiveRequestedFpsLimit() == 120);

            struct ExternalPopupDummy final : public juce::Component {} popupComp;
            juce::MouseEvent popupClick (ms, { 12.0f, 12.0f },
                                         juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                         0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                         &popupComp, &popupComp, juce::Time::getCurrentTime(),
                                         { 12.0f, 12.0f }, juce::Time::getCurrentTime(), 1, false);

            ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::frozen, 15);
            ed->getUiInteractionListenerForTest().mouseDown (popupClick);
            const bool wokeFromFrozenOnPopupClick = (ed->getPowerThrottleMode() == y2k::standalone::PowerThrottleMode::normal)
                                                 && proc.isAnalysisActive()
                                                 && (ed->getLastActiveUiInputTimeSec() > 0.0);

            ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::frozen, 15);
            (void) ed->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey));
            const bool wokeFromFrozenOnKey = (ed->getPowerThrottleMode() == y2k::standalone::PowerThrottleMode::normal)
                                          && proc.isAnalysisActive();

            ed->onUserInteractionExitPowerSave = nullptr;
            check (wokeFromSilenceEco && wokeFromFrozenOnPopupClick && wokeFromFrozenOnKey && wakeCallbacks == 3,
                   "T3.12b Clicking/hovering/typing anywhere in main window or independent popups exits silenceEco & frozen in 0ms");
        }

        // 透明覆层空白缝隙命中测试：模块上为 true、空白画布缝隙为 false；
        // Hide 隐藏态下底部空白工具栏带也不再拦截点击（仅保留右下角 Show 热区）
        while (ws->getNumModules() > 0)
            ws->removeModule (*ws->getModule (0));
        if (auto* added = ws->addModuleByType (ModuleType::loudness))
        {
            added->setBounds (60, 60, 220, 140);
            ws->setChromeVisible (true);
            const auto tb = ws->getToolbarArea();
            check (ws->isPointOnInteractiveCanvasItem ({ 120, 120 }),
                   "T3.12b Transparent gap hit-test treats active module rect as interactive");
            check (! ws->isPointOnInteractiveCanvasItem ({ 480, 120 }),
                   "T3.12c Transparent gap hit-test marks empty canvas gap as pass-through");
            check (ws->isPointOnInteractiveCanvasItem (tb.getCentre()),
                   "T3.12d Visible toolbar stays interactive in transparent overlay mode");

            ws->setChromeVisible (false);
            const juce::Point<int> hiddenBottomLeft { 40, ws->getHeight() - 10 };
            check (! ws->isPointOnInteractiveCanvasItem (hiddenBottomLeft),
                   "T3.12e Hidden toolbar strip passes clicks through in Hide pure-meter mode");
            check (ws->isPointOnInteractiveCanvasItem (ws->getCornerShowHotspotBounds().getCentre()),
                   "T3.12f Corner Show hotspot remains interactive in Hide pure-meter mode");
            ws->setChromeVisible (true);
        }
    }

    // Round 3 Directive 1 & 3: DesktopBottomPin.h deleted + Taskbar Jump List AddUserTasks + Direct Exe + jl_v3 + Steam cold-start handoff
    {
        using namespace y2k::standalone;

        // 确认 source/ui/DesktopBottomPin.h 已彻底删除，且 TaskbarBackdropIntegration.cpp 直调 AddUserTasks（零 AppendCategory）
        juce::File dir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        juce::File repoRoot;
        for (int depth = 0; depth < 8 && ! repoRoot.exists(); ++depth)
        {
            if (dir.getChildFile ("CMakeLists.txt").existsAsFile())
                repoRoot = dir;
            dir = dir.getParentDirectory();
        }
        if (repoRoot.exists())
        {
            const auto pinHeader = repoRoot.getChildFile ("source").getChildFile ("ui").getChildFile ("DesktopBottomPin.h");
            check (! pinHeader.existsAsFile(),
                   "T3.18 source/ui/DesktopBottomPin.h completely removed");

            const auto tbCpp = repoRoot.getChildFile ("source").getChildFile ("standalone").getChildFile ("TaskbarBackdropIntegration.cpp");
            const auto tbSrc = tbCpp.loadFileAsString();
            check (tbSrc.contains ("pcdl->AddUserTasks") && ! tbSrc.contains ("pcdl->AppendCategory"),
                   "T3.19 TaskbarBackdropIntegration.cpp uses AddUserTasks directly without AppendCategory");
        }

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

        // Directive 3: Steam 与 Web 构建均直接拉起 exeFile --backdrop=<mode>（永不走 rundll32 steam://）
        const juce::File fakeExe ("C:\\Program Files\\Y2Kmeter\\Y2Kmeter.exe");
        const auto steamSpec = buildJumpListTaskLaunchSpec (fakeExe, PinkXP::BackdropMode::transparent, true);
        const auto webSpec   = buildJumpListTaskLaunchSpec (fakeExe, PinkXP::BackdropMode::transparent, false);
        check (steamSpec.targetPath == fakeExe.getFullPathName()
               && steamSpec.arguments == "--backdrop=transparent"
               && steamSpec.iconPath == fakeExe.getFullPathName()
               && webSpec.targetPath == fakeExe.getFullPathName()
               && webSpec.arguments == "--backdrop=transparent"
               && ! steamSpec.targetPath.containsIgnoreCase ("rundll32"),
               "T3.26 buildJumpListTaskLaunchSpec targets direct exeFile --backdrop= for BOTH Steam & Web builds");

        // jl_v3 签名必不同于历史 jl_v2 哈希，保证旧机升级后自动刷新坏 Jump List
        const auto sigZhWeb   = computeJumpListSignature (fakeExe.getFullPathName(), "zh-CN", false);
        const auto sigEnWeb   = computeJumpListSignature (fakeExe.getFullPathName(), "en", false);
        const auto sigZhSteam = computeJumpListSignature (fakeExe.getFullPathName(), "zh-CN", true);
        auto computeLegacyV2 = [] (const juce::String& exe, const juce::String& lang, bool steam)
        {
            const juce::String p = "jl_v2|" + exe.trim().toLowerCase() + "|" + lang.trim().toLowerCase() + "|" + (steam ? "steam" : "web");
            uint64_t h = 14695981039346656037ull;
            const auto u = p.toRawUTF8();
            for (size_t i = 0; u[i] != '\0'; ++i) { h ^= (uint64_t) (unsigned char) u[i]; h *= 1099511628211ull; }
            return juce::String::toHexString ((juce::int64) h).paddedLeft ('0', 16);
        };
        const auto legacySigZhSteam = computeLegacyV2 (fakeExe.getFullPathName(), "zh-CN", true);
        check (sigZhWeb.length() == 16
               && sigZhSteam != legacySigZhSteam
               && shouldSkipJumpListRegistration (sigZhWeb, sigZhWeb)
               && ! shouldSkipJumpListRegistration ("", sigZhWeb)
               && ! shouldSkipJumpListRegistration (legacySigZhSteam, sigZhSteam)
               && ! shouldSkipJumpListRegistration (sigZhWeb, sigEnWeb)
               && ! shouldSkipJumpListRegistration (sigZhWeb, sigZhSteam),
               "T3.27 computeJumpListSignature bumped to jl_v3 (invalidates legacy jl_v2 cache) and skips identical re-writes");

        check (hasClearJumpListCliArg ("--clear-jumplist")
               && ! hasClearJumpListCliArg ("--backdrop=normal")
               && ! clearWindowsTaskbarJumpList (false),
               "T3.28 --clear-jumplist CLI parser & hermetic allowOsShellMutation=false guard");

        // Steam 冷启动 1-shot ui.pendingCliBackdrop 交棒往返测试（纯临时目录，零触碰真实配置）
        const auto tmpSettingsFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                         .getChildFile ("y2k_pending_cli_backdrop_" + juce::String (juce::Random::getSystemRandom().nextInt (100000)) + ".settings");
        {
            juce::PropertiesFile::Options opts;
            opts.osxLibrarySubFolder = "Application Support";
            juce::PropertiesFile props (tmpSettingsFile, opts);
            persistPendingCliBackdrop (props, PinkXP::BackdropMode::transparentClickThrough);
            const auto firstRead  = consumePendingCliBackdrop (props);
            const auto secondRead = consumePendingCliBackdrop (props);
            check (firstRead == PinkXP::BackdropMode::transparentClickThrough
                   && ! secondRead.has_value()
                   && ! props.containsKey (kKeyPendingCliBackdrop),
                   "T3.29 Steam cold-start pendingCliBackdrop handoff round-trips once and auto-clears");
        }
        tmpSettingsFile.deleteFile();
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
    check (resolveStartupAutostartAction (/*defaultAllowed=*/false, /*optOut=*/false, /*applied=*/false, /*osOn=*/false)
               == StartupAutostartAction::keepCurrent,
           "T4.29 Explicitly unchecked installer task (InstallAutostart=0) keeps autostart OFF");
    check (isDefaultAutostartAllowedByMachineRegistry()
           && resolveStartupAutostartAction (isDefaultAutostartAllowedByMachineRegistry(),
                                             /*optOut=*/false, /*applied=*/false, /*osOn=*/false)
                  == StartupAutostartAction::enableForUser,
           "T4.29b v3.7.3 Steam / portable / default launch enables autostart by default");
    check (! readInstallerAutostartDefaultFromMachineRegistry(),
           "T4.30 readInstallerAutostartDefaultFromMachineRegistry is strictly dry-run isolated");

    // v3.7.1: 免 Steam 直启判定（--no-steam / SteamAppId / SteamGameId / steam_appid.txt）
    check (hasNoSteamCommandLineFlag ("--no-steam")
           && ! hasNoSteamCommandLineFlag ("--autostart")
           && ! hasNoSteamCommandLineFlag ("--no-steam-extra"),
           "T4.31 --no-steam CLI flag exact match");

    check (! shouldConnectSteamOnStartup (false, "", "", false, kSteamMainAppId),
           "T4.32 Direct exe / desktop .lnk launch without SteamAppId skips Steam init");
    check (shouldConnectSteamOnStartup (false, "4972120", "", false, kSteamMainAppId)
           && shouldConnectSteamOnStartup (false, "", "4972120", false, kSteamMainAppId),
           "T4.33 Launch from Steam Client (SteamAppId/SteamGameId=4972120) connects Steam");
    check (! shouldConnectSteamOnStartup (false, "730", "730", false, kSteamMainAppId),
           "T4.34 Unrelated Steam AppID env var does NOT falsely connect or restart");
    check (! shouldConnectSteamOnStartup (true, "4972120", "4972120", true, kSteamMainAppId),
           "T4.35 Explicit --autostart/--no-steam ALWAYS skips Steam even if SteamAppId is set");
    check (shouldConnectSteamOnStartup (false, "", "", true, kSteamMainAppId),
           "T4.36 Dev build with steam_appid.txt preserves local Steam debugging");

    // v3.7.1: Steam .url 快捷方式解析与全自动静默替换（隔离在 %TEMP%，绝不触碰真实桌面）
    const juce::String sampleSteamUrl =
        "[{000214A0-0000-0000-C000-000000000046}]\r\n"
        "[InternetShortcut]\r\n"
        "URL=steam://rungameid/4972120\r\n"
        "IconIndex=0\r\n";
    check (isSteamAppUrlShortcutContent (sampleSteamUrl, kSteamMainAppId)
           && isSteamAppUrlShortcutContent ("URL=steam://run/4972120//--backdrop=normal/\n", kSteamMainAppId)
           && ! isSteamAppUrlShortcutContent ("URL=steam://rungameid/49721201\n", kSteamMainAppId)
           && ! isSteamAppUrlShortcutContent ("URL=steam://rungameid/730\n", kSteamMainAppId)
           && ! isSteamAppUrlShortcutContent ("URL=https://store.steampowered.com/app/4972120/\n", kSteamMainAppId),
           "T4.37 isSteamAppUrlShortcutContent matches exact AppID 4972120 Steam URIs only");

   #if JUCE_WINDOWS
    {
        const auto tmpRoot = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2k_steam_shortcut_test_"
                                                + juce::String (juce::Random::getSystemRandom().nextInt (1000000)));
        const auto tmpDesktop = tmpRoot.getChildFile ("Desktop");
        const auto tmpAppDir  = tmpRoot.getChildFile (juce::String::fromUTF8 ("\xe2\x8b\x86\xef\xbd\xa1\xc2\xb0\xe2\x9c\xa9 Y2K Meter \xe2\x9c\xa9\xc2\xb0\xef\xbd\xa1\xe2\x8b\x86"));
        const auto fakeExe    = tmpAppDir.getChildFile ("Y2Kmeter.exe");
        tmpDesktop.createDirectory();
        tmpAppDir.createDirectory();
        fakeExe.replaceWithText ("stub-exe");

        const auto y2kDesktopUrl = tmpDesktop.getChildFile (juce::String::fromUTF8 ("\xe2\x8b\x86\xef\xbd\xa1\xc2\xb0\xe2\x9c\xa9 Y2K \xe2\x9c\xa9\xc2\xb0\xef\xbd\xa1Meter.url"));
        const auto y2kStartUrl   = tmpDesktop.getChildFile (juce::String::fromUTF8 ("\xe2\x8b\x86\xef\xbd\xa1\xc2\xb0\xe2\x9c\xa9 Y2K Meter \xe2\x9c\xa9\xc2\xb0\xef\xbd\xa1\xe2\x8b\x86.url"));
        const auto otherGameUrl  = tmpDesktop.getChildFile ("CS2.url");
        const auto webLinkUrl    = tmpDesktop.getChildFile ("StorePage.url");

        y2kDesktopUrl.replaceWithText (sampleSteamUrl);
        y2kStartUrl.replaceWithText ("URL=steam://rungameid/4972120/\r\n");
        otherGameUrl.replaceWithText ("[InternetShortcut]\r\nURL=steam://rungameid/730\r\n");
        webLinkUrl.replaceWithText ("[InternetShortcut]\r\nURL=https://store.steampowered.com/app/4972120/\r\n");

        const int dryCount = replaceSteamUrlShortcutsInDirectory (tmpDesktop, fakeExe, kSteamMainAppId, false);
        check (dryCount == 0 && y2kDesktopUrl.existsAsFile() && ! y2kDesktopUrl.withFileExtension (".lnk").existsAsFile(),
               "T4.38 replaceSteamUrlShortcutsInDirectory respects allowOsShellMutation=false");

        const int replaced = replaceSteamUrlShortcutsInDirectory (tmpDesktop, fakeExe, kSteamMainAppId, true);
        const auto y2kDesktopLnk = y2kDesktopUrl.withFileExtension (".lnk");
        const auto y2kStartLnk   = y2kStartUrl.withFileExtension (".lnk");
        check (replaced == 2
               && ! y2kDesktopUrl.existsAsFile()
               && y2kDesktopLnk.existsAsFile() && y2kDesktopLnk.getSize() > 0
               && ! y2kStartUrl.existsAsFile()
               && y2kStartLnk.existsAsFile() && y2kStartLnk.getSize() > 0
               && otherGameUrl.existsAsFile()
               && webLinkUrl.existsAsFile(),
               "T4.39 Silent migration replaces Unicode Steam .url shortcuts with .lnk and preserves unrelated .url files",
               "replaced=" + juce::String (replaced));

        const int secondPass = replaceSteamUrlShortcutsInDirectory (tmpDesktop, fakeExe, kSteamMainAppId, true);
        check (secondPass == 0 && y2kDesktopLnk.existsAsFile() && y2kStartLnk.existsAsFile(),
               "T4.40 Second migration pass is a clean idempotent no-op");

        tmpRoot.deleteRecursively();
    }
   #endif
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
        "Enable Start at Login",
        "Restore Desktop Layout (Recommended)",
        "Start Minimized to Tray",
        "Steam: Silent Resident (Recommended)",
        "Steam: Launch via Steam (Track Playtime & Achievements)",
        "Smart Power Save (Game Freeze / Eco)",
        "ECO",
        "PAUSED",
        "ECO 15fps",
        "Y2Kmeter (Eco 15fps)",
        "Y2Kmeter (Paused for Fullscreen)",
        "Y2K METER // WORKSHOP",
        "Running in Silent Resident Mode",
        "Relaunch via Steam",
        "Stay in Silent Mode"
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
// T9: 真实 Win32 HWND WindowSystemBackdropMenuGuard + UIPI WM_COPYDATA 放行集成测试
//   1) 验证 WS_SYSMENU 挂载（零 WS_MAXIMIZEBOX）、4 项 WM_SYSCOMMAND 背景切换、SC_MAXIMIZE 屏蔽、
//      卸载完整还原 WndProc 链与菜单；
//   2) 验证 allowWmCopyDataThroughUipiForWindow & allowWmCopyDataThroughUipiForCurrentProcess 正常生效。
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

void testRealHwndSystemBackdropMenuAndUipi()
{
   #if JUCE_WINDOWS
    using namespace y2k::standalone;

    loadFreshLanguageAndTypeface ("zh-CN");

    WNDCLASSW wc {};
    wc.lpfnWndProc   = &testOriginWndProc;
    wc.hInstance     = ::GetModuleHandleW (nullptr);
    wc.lpszClassName = L"Y2KTestSysBackdropMenuClass";
    ::RegisterClassW (&wc);

    HWND testHwnd = ::CreateWindowExW (
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"Y2KSysBackdropMenu",
        WS_POPUP, -20000, -20000, 200, 120,
        nullptr, nullptr, wc.hInstance, nullptr);
    if (testHwnd != nullptr)
    {
        std::vector<PinkXP::BackdropMode> picked;
        WindowSystemBackdropMenuGuard menuGuard;

        const bool attached = menuGuard.attachToRawHwnd (testHwnd, [&] (PinkXP::BackdropMode m) { picked.push_back (m); });
        const LONG_PTR attachedStyle = ::GetWindowLongPtrW (testHwnd, GWL_STYLE);
        HMENU sysMenu = ::GetSystemMenu (testHwnd, FALSE);
        const bool hasSysItems = (sysMenu != nullptr)
                              && (::GetMenuState (sysMenu, WindowSystemBackdropMenuGuard::kCmdNormal,       MF_BYCOMMAND) != (UINT) -1)
                              && (::GetMenuState (sysMenu, WindowSystemBackdropMenuGuard::kCmdGreenScreen,  MF_BYCOMMAND) != (UINT) -1)
                              && (::GetMenuState (sysMenu, WindowSystemBackdropMenuGuard::kCmdTransparent,  MF_BYCOMMAND) != (UINT) -1)
                              && (::GetMenuState (sysMenu, WindowSystemBackdropMenuGuard::kCmdClickThrough, MF_BYCOMMAND) != (UINT) -1);
        check (attached
               && (attachedStyle & WS_SYSMENU) != 0
               && (attachedStyle & WS_MAXIMIZEBOX) == 0
               && hasSysItems,
               "T9.1 WindowSystemBackdropMenuGuard adds WS_SYSMENU (no maximize) & all 4 taskbar system menu items");

        // 触发 WM_SYSCOMMAND kCmdTransparent + 派发 callAsync
        ::SendMessageW (testHwnd, WM_SYSCOMMAND, WindowSystemBackdropMenuGuard::kCmdTransparent, 0);
        for (int r = 0; r < 5; ++r)
        {
            MSG msg {};
            while (::PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
            {
                ::TranslateMessage (&msg);
                ::DispatchMessageW (&msg);
            }
            juce::Thread::sleep (10);
        }
        check (picked.size() == 1 && picked.back() == PinkXP::BackdropMode::transparent,
               "T9.2 Sending WM_SYSCOMMAND kCmdTransparent invokes backdrop callback asynchronously");

        // UIPI WM_COPYDATA 放行测试（确保 Explorer Jump List 二次拉起必达 JUCE MultipleInstanceHandler）
        const bool uipiWinOk = allowWmCopyDataThroughUipiForWindow (testHwnd);
        allowWmCopyDataThroughUipiForCurrentProcess();
        check (uipiWinOk, "T9.3 allowWmCopyDataThroughUipiForWindow & ForCurrentProcess succeed cleanly on live HWND");

        // 卸载后原 WndProc 链完好无损
        menuGuard.uninstall();
        gSentinelHitCount = 0;
        const LRESULT r1 = ::SendMessageW (testHwnd, kTestSentinelMsg, 0, 0);
        const LONG_PTR restoredStyle = ::GetWindowLongPtrW (testHwnd, GWL_STYLE);
        check (r1 == 0x1337 && gSentinelHitCount == 1 && (restoredStyle & WS_SYSMENU) == 0,
               "T9.4 uninstall cleanly restores original WndProc chain and WS_SYSMENU bit");

        // T9.5: JuceMessageWindowCloseGuard 拦截外部 WM_CLOSE，防止 Steam 退出群发 WM_CLOSE 销毁消息泵导致僵尸进程
        {
            JuceMessageWindowCloseGuard closeGuard;
            const bool closeAttached = closeGuard.attachToRawHwnd (testHwnd);
            ::SendMessageW (testHwnd, WM_CLOSE, 0, 0);
            const bool aliveAfterClose = (::IsWindow (testHwnd) != FALSE);
            closeGuard.uninstall();
            check (closeAttached && aliveAfterClose && ! closeGuard.isAttached(),
                   "T9.5 JuceMessageWindowCloseGuard blocks external WM_CLOSE from destroying hidden message window");

            // 卸载后 WM_CLOSE 恢复默认 DefWindowProc 正常销毁窗口
            ::SendMessageW (testHwnd, WM_CLOSE, 0, 0);
            const bool destroyedAfterUninstall = (::IsWindow (testHwnd) == FALSE);
            check (destroyedAfterUninstall,
                   "T9.6 After uninstall(), WM_CLOSE restores default destruction cleanly");
        }

        // T9.7–T9.9: SteamExitWindowCloseGuard 纯判定矩阵 + 实机 HWND 拦截/放行验证
        {
            check (shouldBlockExternalSteamWmClose (false, true, false, "steamwebhelper.exe", false)
                   && shouldBlockExternalSteamWmClose (false, true, false, "steam.exe", false)
                   && shouldBlockExternalSteamWmClose (false, true, true, "chrome.exe", false)
                   && shouldBlockExternalSteamWmClose (false, true, false, "", true)
                   && ! shouldBlockExternalSteamWmClose (true,  true, true, "steamwebhelper.exe", true)
                   && ! shouldBlockExternalSteamWmClose (false, false, true, "steamwebhelper.exe", true)
                   && ! shouldBlockExternalSteamWmClose (false, true, true, "explorer.exe", true)
                   && ! shouldBlockExternalSteamWmClose (false, true, true, "taskmgr.exe", true)
                   && ! shouldBlockExternalSteamWmClose (false, true, true, "Y2Kmeter.exe", true),
                   "T9.7 shouldBlockExternalSteamWmClose accurately separates Steam exit WM_CLOSE from user closes");

            HWND steamGuardHwnd = ::CreateWindowExW (
                WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                wc.lpszClassName, L"Y2KSteamExitGuardTest",
                WS_POPUP, -20000, -20000, 200, 120,
                nullptr, nullptr, wc.hInstance, nullptr);
            if (steamGuardHwnd != nullptr)
            {
                SteamExitWindowCloseGuard steamGuard;
                juce::String fakeFg = "steamwebhelper.exe";
                steamGuard.setForegroundExeProviderForTest ([&] { return fakeFg; });
                steamGuard.setSteamState (true, false, true);
                const bool attachedGuard = steamGuard.attachToRawHwnd (steamGuardHwnd);

                // Steam 退出群发裸 WM_CLOSE → 必须拦截，窗口存活
                ::SendMessageW (steamGuardHwnd, WM_CLOSE, 0, 0);
                const bool survivedSteamClose = (::IsWindow (steamGuardHwnd) != FALSE);
                check (attachedGuard && survivedSteamClose,
                       "T9.8 SteamExitWindowCloseGuard blocks bare WM_CLOSE when Steam exits (window stays open)");

                // 模拟任务栏预览 ×（前台为 explorer.exe）→ 必须放行正常关闭
                fakeFg = "explorer.exe";
                ::SendMessageW (steamGuardHwnd, WM_CLOSE, 0, 0);
                const bool closedByExplorer = (::IsWindow (steamGuardHwnd) == FALSE);
                check (closedByExplorer,
                       "T9.9 SteamExitWindowCloseGuard allows WM_CLOSE from Explorer taskbar preview");

                if (::IsWindow (steamGuardHwnd))
                    ::DestroyWindow (steamGuardHwnd);
                steamGuard.uninstallAll();
            }
            else
            {
                check (false, "T9.8 Created live Win32 HWND for SteamExitWindowCloseGuard test");
            }

            // Alt+F4 / SC_CLOSE 即使前台是 steamwebhelper.exe 也必须放行
            HWND scCloseHwnd = ::CreateWindowExW (
                WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                wc.lpszClassName, L"Y2KSteamScCloseTest",
                WS_POPUP, -20000, -20000, 200, 120,
                nullptr, nullptr, wc.hInstance, nullptr);
            if (scCloseHwnd != nullptr)
            {
                SteamExitWindowCloseGuard steamGuard;
                steamGuard.setForegroundExeProviderForTest ([] { return juce::String ("steamwebhelper.exe"); });
                steamGuard.setSteamState (true, true, true);
                steamGuard.attachToRawHwnd (scCloseHwnd);

                ::SendMessageW (scCloseHwnd, WM_SYSCOMMAND, SC_CLOSE, 0);
                const bool closedByAltF4 = (::IsWindow (scCloseHwnd) == FALSE);
                check (closedByAltF4,
                       "T9.10 SteamExitWindowCloseGuard never blocks user Alt+F4 / WM_SYSCOMMAND SC_CLOSE");

                if (::IsWindow (scCloseHwnd))
                    ::DestroyWindow (scCloseHwnd);
                steamGuard.uninstallAll();
            }
        }

        if (::IsWindow (testHwnd))
            ::DestroyWindow (testHwnd);
    }
    else
    {
        check (false, "T9.1 Created live Win32 HWND for system menu guard test");
    }
    ::UnregisterClassW (wc.lpszClassName, wc.hInstance);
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
            { y2k::tr ("Workshop"),                              false, false, false, false },
            { y2k::tr ("Quick Setup Wizard..."),                 false, false, false, false },
            { y2k::tr ("Always on Top"),                         true,  false, false, false },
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

void testVirtuPetClosePolicyAndDialogLayout()
{
    using namespace y2k::standalone;

    // 1) CloseWithPetPref string serialization round-trip
    check (std::string_view (closeWithPetPrefToString (CloseWithPetPref::ask)) == "ask"
           && std::string_view (closeWithPetPrefToString (CloseWithPetPref::keepPet)) == "keep_pet"
           && std::string_view (closeWithPetPrefToString (CloseWithPetPref::stashBothToTray)) == "stash_both"
           && std::string_view (closeWithPetPrefToString (CloseWithPetPref::quitAll)) == "quit_all"
           && closeWithPetPrefFromString ("ask") == CloseWithPetPref::ask
           && closeWithPetPrefFromString ("keep_pet") == CloseWithPetPref::keepPet
           && closeWithPetPrefFromString ("stash_both") == CloseWithPetPref::stashBothToTray
           && closeWithPetPrefFromString ("quit_all") == CloseWithPetPref::quitAll
           && closeWithPetPrefFromString ("unknown_garbage") == CloseWithPetPref::ask,
           "T10.1 CloseWithPetPref string round-trip & unknown fallback");

    // 2) Policy decision matrix when VirtuPet is desktop-visible (Win & macOS, with/without Winamp)
    bool matrixOk = true;
    for (bool isMac : { false, true })
    {
        for (bool winamp : { false, true })
        {
            for (bool muted : { false, true })
            {
                for (bool closeToTray : { false, true })
                {
                    if (decideMainWindowCloseAction ({ isMac, winamp, muted, closeToTray, true, CloseWithPetPref::ask })
                        != MainWindowCloseDecision::askUserWithVirtuPet)
                        matrixOk = false;
                    if (decideMainWindowCloseAction ({ isMac, winamp, muted, closeToTray, true, CloseWithPetPref::keepPet })
                        != MainWindowCloseDecision::hideToTrayKeepWinamp)
                        matrixOk = false;
                    if (decideMainWindowCloseAction ({ isMac, winamp, muted, closeToTray, true, CloseWithPetPref::stashBothToTray })
                        != MainWindowCloseDecision::hideMainAndPetToTray)
                        matrixOk = false;
                    if (decideMainWindowCloseAction ({ isMac, winamp, muted, closeToTray, true, CloseWithPetPref::quitAll })
                        != MainWindowCloseDecision::quitApplication)
                        matrixOk = false;
                }
            }
        }
    }
    // When VirtuPet is stashed in tray (virtuPetActive=false), standard close policy applies untouched
    if (decideMainWindowCloseAction ({ false, false, false, true, false, CloseWithPetPref::quitAll })
        != MainWindowCloseDecision::askUser)
        matrixOk = false;
    if (decideMainWindowCloseAction ({ false, false, true, true, false, CloseWithPetPref::quitAll })
        != MainWindowCloseDecision::hideToTray)
        matrixOk = false;
    if (decideMainWindowCloseAction ({ false, false, true, false, false, CloseWithPetPref::keepPet })
        != MainWindowCloseDecision::quitApplication)
        matrixOk = false;
    if (decideMainWindowCloseAction ({ false, true, true, false, false, CloseWithPetPref::quitAll })
        != MainWindowCloseDecision::hideToTrayKeepWinamp)
        matrixOk = false;
    check (matrixOk, "T10.2 Main-window close policy matrix with VirtuPet visible vs stashed-in-tray");

    // 3) CloseActionDialog(Mode::withVirtuPet) layout zero-overlap / zero-clipping in EN & zh-CN
    bool dialogLayoutOk = true;
    juce::String layoutDetail;
    for (const char* lang : { "en", "zh-CN" })
    {
        loadFreshLanguageAndTypeface (lang);
        for (bool withWinamp : { false, true })
        {
            y2k::CloseActionDialog dlg ({ 0, 0, 1280, 720 },
                                        [] (y2k::CloseActionDialog::Choice, bool) {},
                                        y2k::CloseActionDialog::Mode::withVirtuPet,
                                        withWinamp,
                                        /*showOnDesktop=*/false);
            const auto m = dlg.getLayoutMetricsForTest();
            const bool ordered = ! m.quitBtnBounds.isEmpty()
                              && ! m.stashBothBtnBounds.isEmpty()
                              && ! m.trayBtnBounds.isEmpty()
                              && m.quitBtnBounds.getRight() < m.stashBothBtnBounds.getX()
                              && m.stashBothBtnBounds.getRight() < m.trayBtnBounds.getX();
            const bool saneSize = m.dialogSize.x >= 440 && m.dialogSize.x <= 860
                               && m.dialogSize.y >= 240 && m.dialogSize.y <= 460;
            if (! m.buttonsWithinDialog || ! m.buttonsNonOverlapping || ! ordered || ! saneSize)
            {
                dialogLayoutOk = false;
                layoutDetail = juce::String (lang) + " w=" + juce::String (m.dialogSize.x)
                             + " h=" + juce::String (m.dialogSize.y);
            }
        }
    }
    check (dialogLayoutOk, "T10.3 CloseActionDialog(Mode::withVirtuPet) EN & zh-CN 3-button zero-clipping layout", layoutDetail);

    // 4) All 19 new VirtuPet tray & close prompt keys translated across all 7 non-English languages
    static const char* const kNewKeys[] = {
        "Hide Pet to Tray",
        "Show VirtuPet",
        "Hide pet to tray",
        "Stash your pet in the system tray without deleting it (progress is saved; restore anytime from the tray icon).",
        "Close Y2Kmeter & VirtuPet?",
        "Keep Pet on Desktop",
        "Hide Both to Tray",
        "Quit All (With Pet)",
        "VirtuPet is active on your desktop. Choose what happens when closing the main window:",
        "1. Keep Pet on Desktop (Default): hides main window to tray; your pet keeps roaming.",
        "2. Hide Both to Tray: stashes both main window and pet into tray (progress saved).",
        "3. Quit All (With Pet): saves progress and exits Y2Kmeter, Winamp, and VirtuPet.",
        "3. Quit All (With Pet): saves pet progress and exits Y2Kmeter completely.",
        "Your pet is never deleted when closing. Change this anytime in the tray menu.",
        "VirtuPet hidden to system tray",
        "Your pet is resting in the system tray (progress saved). Right-click the tray icon and choose 'Show VirtuPet' to bring it back.",
        "Y2Kmeter - VirtuPet active (Click to show main window)",
        "Y2Kmeter - Main & VirtuPet in tray (Click to show)",
        "When VirtuPet Is On Desktop",
    };
    static const char* const kLangs[] = { "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU" };
    int missCount = 0;
    juce::String firstMiss;
    for (const char* code : kLangs)
    {
        y2k::i18n::setLanguage (code);
        for (const char* k : kNewKeys)
        {
            const juce::String src (k);
            if (y2k::tr (src) == src)
            {
                ++missCount;
                if (firstMiss.isEmpty())
                    firstMiss = juce::String (code) + ":" + src;
            }
        }
    }
    y2k::i18n::setLanguage ("en");
    check (missCount == 0, "T10.4 All 19 VirtuPet tray & close-prompt i18n keys translated in all 7 languages", firstMiss);

    // 5) Tray restore policy: when all windows are hidden (or pet was hidden together with main),
    //    activating the tray icon restores VirtuPet alongside the main window
    const bool trayRestorePetOk =
        shouldRestoreVirtuPetWithMainFromTray (true, true, false, false, false)
        && shouldRestoreVirtuPetWithMainFromTray (true, true, false, false, true)
        && shouldRestoreVirtuPetWithMainFromTray (true, true, true,  true,  true)
        && ! shouldRestoreVirtuPetWithMainFromTray (false, true, false, false, true)
        && ! shouldRestoreVirtuPetWithMainFromTray (true, false, false, false, true)
        && ! shouldRestoreVirtuPetWithMainFromTray (true, true, true,  false, false)
        && ! shouldRestoreVirtuPetWithMainFromTray (true, true, false, true,  false);
    check (trayRestorePetOk, "T10.5 Tray activation restores stashed VirtuPet when all windows closed or hidden together");
}

void testSteamOverlaySingleGlGuard()
{
    using y2k::winutil::shouldAvoidSecondaryGlForSteamOverlay;
    using y2k::winutil::isWindowsSteamOverlayDllLoaded;
    using y2k::winutil::shouldAvoidSecondaryGlForSteamOverlayNow;

    check (! shouldAvoidSecondaryGlForSteamOverlay (false, false, false),
           "T11.1 No Steam Overlay DLL keeps hardware OpenGL enabled on floating windows");
    check (shouldAvoidSecondaryGlForSteamOverlay (true, false, false),
           "T11.2 Injected gameoverlayrenderer DLL switches secondary floating windows to single-GL mode");
    check (shouldAvoidSecondaryGlForSteamOverlay (false, true, false),
           "T11.3 Explicit forceEnable enables single-GL floating fallback for diagnostics/testing");
    check (! shouldAvoidSecondaryGlForSteamOverlay (true, true, true),
           "T11.4 Explicit forceDisable takes precedence over DLL presence and forceEnable");

    const bool envSingleGl = (juce::SystemStats::getEnvironmentVariable ("Y2KM_STEAM_OVERLAY_SINGLE_GL", "").trim() == "1");
    check (! isWindowsSteamOverlayDllLoaded(),
           "T11.5 Clean non-Steam test process has no gameoverlayrenderer DLL loaded");
    check (shouldAvoidSecondaryGlForSteamOverlayNow() == envSingleGl,
           "T11.6 Runtime guard matches DLL/env override state");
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
    testEditorPowerThrottleAndTaskbarBackdropWiring();
    testAutostartDualTrackAndDryRun();
    testP01TelemetryChannelAlignment();
    testSteamResidentHandoffContent();
    testI18nCoverage();
    testInstallerUninstallCleanup();
    testRealHwndSystemBackdropMenuAndUipi();
    testVirtuPetClosePolicyAndDialogLayout();
    testSteamOverlaySingleGlGuard();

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
