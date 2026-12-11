#pragma once

// ==========================================================
// source/standalone/AutoWakeController.h
//   P03「有声自动浮现 / 静音自动隐身（Auto-Wake on Music）」纯状态机。
//
//   设计目标与防踩坑保障：
//     · 仅在用户主动开启 ui.autoWakeOnMusic 时生效；
//     · 当系统媒体已暂停/停止 且 音频电平连续静音 (<= -60 dBFS) 且 无悬停/交互
//       超过 timeoutSec（默认 8s）时，将覆盖层标记为 overlayHidden=true（优雅隐身）；
//     · 一旦系统媒体恢复播放 或 音频 > -60 dBFS 或 鼠标悬停/点击/托盘唤醒，
//       毫秒级立即恢复 overlayHidden=false；
//     · 与 P02 PowerThrottleController / 托盘隐藏严格协作：
//         - 全屏游戏冻结（powerFrozen）或主窗已在托盘（hiddenInTray）时绝不介入，
//           不与全屏冻结打架，也绝不会把用户永久锁死在看不见的窗口里！
// ==========================================================

#include <juce_core/juce_core.h>

namespace y2k::standalone
{

inline constexpr double kDefaultAutoWakeTimeoutSec = 8.0;
inline constexpr float  kAutoWakeSilenceThresholdDb = -60.0f;
inline constexpr double kAutoWakeInteractionGraceSec = 2.0;

struct AutoWakeInput
{
    bool   enabled                = false;
    bool   obsOverlayActive       = false; // P06: OBS 挂件直采期间严禁静音自动隐身（防止直播中断采）
    double timeoutSec             = kDefaultAutoWakeTimeoutSec;
    bool   mediaPlaying           = false;
    float  latestAudioRmsDb       = -144.0f;
    bool   powerFrozen            = false;
    bool   hiddenInTray           = false;
    bool   isHoveringWindow       = false;
    double nowSeconds             = 0.0;
    double lastInteractionSeconds = -100.0;
};

struct AutoWakeDecision
{
    bool overlayHidden = false;
    bool changed       = false;
};

class AutoWakeController final
{
public:
    AutoWakeController() = default;

    void reset() noexcept
    {
        overlayHidden_     = false;
        quietStartSeconds_ = -1.0;
    }

    bool isOverlayHidden() const noexcept { return overlayHidden_; }

    void forceWake (double nowSeconds = -1.0) noexcept
    {
        overlayHidden_     = false;
        quietStartSeconds_ = (nowSeconds >= 0.0) ? nowSeconds : -1.0;
    }

    AutoWakeDecision evaluate (const AutoWakeInput& in) noexcept
    {
        const bool prevHidden = overlayHidden_;

        auto finish = [&] (bool nextHidden) noexcept -> AutoWakeDecision
        {
            overlayHidden_ = nextHidden;
            return { nextHidden, nextHidden != prevHidden };
        };

        if (! in.enabled || in.hiddenInTray || in.obsOverlayActive)
        {
            quietStartSeconds_ = -1.0;
            return finish (false);
        }

        // P02 全屏游戏冻结期间绝不将已隐身的窗口强行 un-hide 弹到 3A 游戏前面！
        // 保持当前 overlayHidden_ 不变（changed=false），并暂停静音超时累计直到全屏结束。
        if (in.powerFrozen)
        {
            quietStartSeconds_ = -1.0;
            return finish (prevHidden);
        }

        const bool audioActive = (in.latestAudioRmsDb > kAutoWakeSilenceThresholdDb);
        const bool recentInteraction = (in.lastInteractionSeconds >= 0.0)
                                    && ((in.nowSeconds - in.lastInteractionSeconds) < kAutoWakeInteractionGraceSec);

        if (in.mediaPlaying || audioActive || in.isHoveringWindow || recentInteraction)
        {
            quietStartSeconds_ = -1.0;
            return finish (false);
        }

        if (quietStartSeconds_ < 0.0 || in.nowSeconds < quietStartSeconds_)
            quietStartSeconds_ = in.nowSeconds;

        const double clampedTimeout = juce::jlimit (3.0, 60.0, in.timeoutSec);
        if ((in.nowSeconds - quietStartSeconds_) >= clampedTimeout)
            return finish (true);

        return finish (false);
    }

private:
    bool   overlayHidden_     = false;
    double quietStartSeconds_ = -1.0;
};

} // namespace y2k::standalone
