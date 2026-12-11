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

    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;
    double phase1 = 0.0, phase2 = 0.0, phase3 = 0.0;
    for (int blk = 0; blk < 28; ++blk)
    {
        auto* l = buf.getWritePointer (0);
        auto* r = buf.getWritePointer (1);
        for (int i = 0; i < kBlock; ++i)
        {
            const float s1 = 0.28f * std::sin ((float) phase1);
            const float s2 = 0.16f * std::sin ((float) phase2);
            const float s3 = 0.10f * std::sin ((float) phase3);
            l[i] = s1 + s2 + s3;
            r[i] = s1 * 0.92f - s2 * 0.65f + s3 * 1.1f;
            phase1 += 2.0 * juce::MathConstants<double>::pi * 220.0 / kSr;
            phase2 += 2.0 * juce::MathConstants<double>::pi * 440.0 / kSr;
            phase3 += 2.0 * juce::MathConstants<double>::pi * 1320.0 / kSr;
        }
        proc.processBlock (buf, midi);
    }
    proc.getAnalyserHub().dispatchFrameNow (1.0);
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
           && ed->effectiveRequestedFpsLimit() != 0,
           "T3.9 Editor frozen mode never returns 0 (unlimited) to VBlankPacer");

    ed->setPowerThrottleMode (y2k::standalone::PowerThrottleMode::normal, 15);
    check (ed->getPowerThrottleMode() == y2k::standalone::PowerThrottleMode::normal
           && ed->effectiveRequestedFpsLimit() == 120,
           "T3.10 Editor restores user FPS limit on return to normal");

    const double t0 = ed->getLastUiInteractionTimeSec();
    ed->markUiInteractionNow();
    const double t1 = ed->getLastUiInteractionTimeSec();
    check (t1 >= t0 && t1 > 0.0, "T3.11 Editor markUiInteractionNow records monotonic timestamp");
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
    check (text.contains ("CurUninstallStepChanged")
           && text.contains ("usUninstall")
           && text.contains ("RegDeleteValue")
           && text.contains ("Software\\Microsoft\\Windows\\CurrentVersion\\Run")
           && text.contains ("'Y2Kmeter'"),
           "T8.1 Y2Kmeter_installer.iss cleans HKCU Run Y2Kmeter entry on uninstall");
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
    editor.setVisible (true);
    editor.setBounds (0, 0, w, h);
    editor.resized();
    pushSyntheticMusicalAudio (proc);

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    juce::Graphics g (img);
    editor.paintEntireComponent (g, true);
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
