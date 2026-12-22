#pragma once

// ==========================================================
// source/standalone/PowerThrottleController.h
//   全屏游戏 / 锁屏 / 静音智能冻结与降帧控制器（P02）。
//
//   三态低开销状态机（零实时音频线程分配、纯消息线程 1Hz 驱动）：
//     · normal     : 用户设定 FPS，全速分析渲染；
//     · silenceEco : 连续静音 (<= -60 dBFS) >= 5.0s 且无鼠标/UI 交互 >= 2.0s -> 降帧至 15fps
//                    （音频恢复或鼠标悬停/交互时立即唤醒回全速）；
//     · frozen     : 前台全屏游戏/全屏遮挡或系统锁屏/息屏 -> 0 fps 暂停 GL 渲染 +
//                    暂停主分析 FFT（CPU < 1%，GPU ~0%），退出全屏/解锁后 <= 300ms 无感恢复。
//
//   设计特点：
//     · 状态机 evaluate() 100% 纯 C++ 可注入时间/音频/遮挡状态，供离线单测全路径覆盖；
//     · 平台 OS 探测 probeOsPowerOcclusion() 严格隔离在 .cpp 的 #if JUCE_WINDOWS / #if JUCE_MAC
//       分支中，绝不污染跨平台头文件与 VST3/AU 插件目标。
// ==========================================================

#include <juce_core/juce_core.h>

namespace y2k::standalone
{

enum class PowerThrottleMode : int
{
    normal     = 0,
    silenceEco = 1,
    frozen     = 2
};

inline constexpr float  kPowerSilenceThresholdDb             = -60.0f;
inline constexpr double kPowerSilenceHoldSeconds             = 5.0;
inline constexpr double kPowerInteractionGraceSeconds        = 2.0;
inline constexpr double kPowerActiveInteractionHoldSeconds   = 5.0;
inline constexpr int    kPowerDefaultEcoFps                  = 15;
inline constexpr double kBroadcasterProbeIntervalSeconds     = 5.0;

// OBS / 直播采集自动保护策略（纯函数，全路径单测覆盖）：
//   · 用户锁定窗口尺寸 -> 保护（防误拖变形且采集中不降帧）
//   · 绿幕 #00FF00 背景 -> 保护
//   · 真透明 / 透明穿底背景 且 检测到主流直播/录屏软件运行 -> 自动保护（防全屏游戏 0fps 冻结与空谈 15fps 降帧）
//   · 普通桌面无推流软件透明陪伴态 -> 保留 P02 智能节能
inline constexpr bool computeCaptureProtected (bool windowSizeLocked,
                                               bool isGreenScreenBackdrop,
                                               bool isTransparentBackdrop,
                                               bool broadcasterRunning) noexcept
{
    return windowSizeLocked
        || isGreenScreenBackdrop
        || (isTransparentBackdrop && broadcasterRunning);
}

// 纯函数：匹配主流直播/录屏进程名（大小写不敏感、自动剥离路径与 .exe）：
//   OBS (obs64/obs32/obs)、Streamlabs OBS/Desktop、XSplit、PRISM Live Studio、
//   Twitch Studio、B站直播姬 (livehime)、抖音直播伴侣 (直播伴侣 / DouyinLiveStudio / WebcastMate / MediaSDK_Server)
bool isKnownBroadcasterProcessName (const juce::String& exeNameOrPath) noexcept;

// 5 秒节流直播进程探测器（Windows 使用 CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)）：
//   仅在透明背景且未手动锁定时由消息线程按 5s 节流查询，非透明/已锁定时 0 开销。
class BroadcasterProcessMonitor final
{
public:
    bool isBroadcasterRunning (double nowSeconds) noexcept;

    void reset() noexcept
    {
        lastProbeSeconds_ = -1.0e9;
        cachedRunning_    = false;
    }

    void setOverrideForTest (bool enabled, bool simulatedRunning) noexcept
    {
        testOverrideActive_  = enabled;
        testOverrideRunning_ = simulatedRunning;
    }

private:
    double lastProbeSeconds_    = -1.0e9;
    bool   cachedRunning_       = false;
    bool   testOverrideActive_  = false;
    bool   testOverrideRunning_ = false;
};

struct PowerThrottleInput
{
    bool   autoPowerSaveEnabled   = true;
    bool   captureProtected       = false; // 窗口尺寸锁定 / 绿幕等 OBS 采集态期间严禁触发 0 FPS 冻结或静音降帧
    bool   hasActiveMilkdrop      = false; // 画布或浮窗中存在可见 MilkDrop 时严禁进入 silenceEco 15fps 降帧（锁屏/全屏遮挡 frozen 仍生效）
    bool   fullscreenOccluded     = false;
    bool   screenLockedOrAsleep   = false;
    float  latestAudioRmsDb        = -144.0f;
    double nowSeconds              = 0.0;
    double lastInteractionSeconds  = -100.0;
    double lastActiveInputSeconds  = -100.0; // 显式主动交互（点击/拖拽/滚轮/按键/激活窗口）：在保护期内强制退出 frozen 与 silenceEco
    bool   appProcessIsForeground  = false;  // 本软件任一窗口处于前台焦点时绝不判定为外部全屏遮挡
    int    userRequestedFps        = 60;     // 0 = unlimited
    int    ecoFps                  = kPowerDefaultEcoFps;
};

struct PowerThrottleDecision
{
    PowerThrottleMode mode              = PowerThrottleMode::normal;
    int               effectiveFpsLimit = 60;
    bool              glRenderPaused    = false;
    bool              analysisPaused    = false;
    bool              changed           = false;
};

struct OsOcclusionProbeResult
{
    bool fullscreenOccluded   = false;
    bool screenLockedOrAsleep = false;
};

// 判断前台 Windows 窗口是否为透明/分层/异形桌面覆盖层（例如 Godot 桌面挂机游戏的
//   WS_EX_LAYERED 或 SetWindowRgn 鼠标穿透多边形窗口），此类窗口不应被误判为「全屏遮挡」。
inline constexpr bool isDesktopOverlayWindowHint (bool hasExTransparent,
                                                  bool hasExLayered,
                                                  bool hasPartialOrComplexWindowRgn) noexcept
{
    return hasExTransparent || hasExLayered || hasPartialOrComplexWindowRgn;
}

// 纯几何 + 排除白名单判定（供单元测试与 Windows 1Hz 探测共用）
bool isExternalFullscreenOccluder (int rectLeft, int rectTop, int rectRight, int rectBottom,
                                   int monLeft,  int monTop,  int monRight,  int monBottom,
                                   bool isOwnProcess,
                                   bool isMinimised,
                                   bool isVisible,
                                   bool isTransparentOverlay,
                                   const char* windowClassUtf8) noexcept;

// 多显示器与 Z 序感知的遮挡判定（副屏桌搭不因主屏全屏误冻结；置顶可见窗不因背后全屏/最大化窗误暂停）
struct MonitorOcclusionQuery
{
    bool        fgSameMonitorAsApp              = true;
    bool        ownWindowAboveForeground        = false; // 本窗口在 Z 序上严格位于前台窗口之上（当前完全可见，未被遮挡）
    bool        respectOwnZOrderAboveForeground = true;  // 主窗/浮窗智能节能为 true；桌宠全屏避让为 false
    int         fgLeft = 0, fgTop = 0, fgRight = 0, fgBottom = 0;
    int         ownMonLeft = 0, ownMonTop = 0, ownMonRight = 0, ownMonBottom = 0;
    bool        fgIsOwnProcess                  = false;
    bool        fgIsMinimised                   = false;
    bool        fgIsVisible                     = true;
    bool        fgIsCloaked                     = false; // DWMWA_CLOAKED 不可见窗口
    bool        fgIsTransparent                 = false;
    const char* fgWindowClassUtf8               = "";
    bool        qunsD3dFullscreen               = false;
    bool        fgHasCaptionOrSizeFrame         = false; // 前台窗口带常规标题栏/可调边框（Alt+Tab 切回普通窗口后忽略后台残留的 QUNS_D3D）
    bool        fgMatchesWorkAreaNotMonitor     = false; // 前台窗口仅贴合工作区 rcWork 而未覆盖任务栏（最大化普通桌面窗口）
    bool        screenLockedOrAsleep            = false;
};

OsOcclusionProbeResult evaluateMonitorOcclusionQuery (const MonitorOcclusionQuery& q) noexcept;

// 轻量 OS 探测（Windows: OpenInputDesktop + 屏保 + 所在显示器前台全屏与 Z 序遮挡判定；
//               macOS: 所在显示器 CGDisplayIsCaptured + 息屏/会话离席通知）。仅消息线程调用。
OsOcclusionProbeResult probeOsPowerOcclusion (void* ownMainWindowHandle = nullptr,
                                              bool respectOwnZOrderAboveForeground = true) noexcept;

class PowerThrottleController final
{
public:
    PowerThrottleController() = default;

    void reset() noexcept
    {
        mode_                 = PowerThrottleMode::normal;
        silenceStartSeconds_  = -1.0;
    }

    PowerThrottleMode currentMode() const noexcept { return mode_; }

    PowerThrottleDecision evaluate (const PowerThrottleInput& in) noexcept;

private:
    PowerThrottleMode mode_                = PowerThrottleMode::normal;
    double            silenceStartSeconds_ = -1.0;
};

} // namespace y2k::standalone
