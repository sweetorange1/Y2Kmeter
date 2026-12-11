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

inline constexpr float  kPowerSilenceThresholdDb       = -60.0f;
inline constexpr double kPowerSilenceHoldSeconds       = 5.0;
inline constexpr double kPowerInteractionGraceSeconds  = 2.0;
inline constexpr int    kPowerDefaultEcoFps            = 15;

struct PowerThrottleInput
{
    bool   autoPowerSaveEnabled   = true;
    bool   captureProtected       = false; // 窗口尺寸锁定 / 绿幕等 OBS 采集态期间严禁触发 0 FPS 冻结或静音降帧
    bool   fullscreenOccluded     = false;
    bool   screenLockedOrAsleep   = false;
    float  latestAudioRmsDb       = -144.0f;
    double nowSeconds             = 0.0;
    double lastInteractionSeconds = -100.0;
    int    userRequestedFps       = 60; // 0 = unlimited
    int    ecoFps                 = kPowerDefaultEcoFps;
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

// 纯几何 + 排除白名单判定（供单元测试与 Windows 1Hz 探测共用）
bool isExternalFullscreenOccluder (int rectLeft, int rectTop, int rectRight, int rectBottom,
                                   int monLeft,  int monTop,  int monRight,  int monBottom,
                                   bool isOwnProcess,
                                   bool isMinimised,
                                   bool isVisible,
                                   bool isTransparentOverlay,
                                   const char* windowClassUtf8) noexcept;

// 多显示器感知的边界判定（用于验证副屏桌搭不因主屏无边框全屏而被误冻结）
struct MonitorOcclusionQuery
{
    bool        fgSameMonitorAsApp   = true;
    int         fgLeft = 0, fgTop = 0, fgRight = 0, fgBottom = 0;
    int         ownMonLeft = 0, ownMonTop = 0, ownMonRight = 0, ownMonBottom = 0;
    bool        fgIsOwnProcess       = false;
    bool        fgIsMinimised        = false;
    bool        fgIsVisible          = true;
    bool        fgIsTransparent      = false;
    const char* fgWindowClassUtf8    = "";
    bool        qunsD3dFullscreen    = false;
    bool        screenLockedOrAsleep = false;
};

OsOcclusionProbeResult evaluateMonitorOcclusionQuery (const MonitorOcclusionQuery& q) noexcept;

// 轻量 OS 探测（Windows: OpenInputDesktop + SHQueryUserNotificationState + 仅检测本窗所在显示器的前台全屏遮挡；
//               macOS: 所在显示器 CGDisplayIsCaptured + 息屏/会话离席通知）。仅消息线程调用。
OsOcclusionProbeResult probeOsPowerOcclusion (void* ownMainWindowHandle = nullptr) noexcept;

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
