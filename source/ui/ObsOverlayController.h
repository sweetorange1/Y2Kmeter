#pragma once

// ============================================================================
// source/ui/ObsOverlayController.h
//   P06 Phase 2: 纯逻辑「一键 OBS 透明挂件模式」状态快照、恢复与固定捕获分辨率
//   几何求解器（零 OS 句柄依赖，可供 Editor / Standalone / 单元测试直接复用）。
//
//   核心承诺：
//     · 进入 OBS 模式前完整快照原窗口位置、尺寸、背景模式、工具栏显隐、锁定与置顶态；
//     · 进入后锁定尺寸防误拖裁切、切至透明或绿幕 #00FF00、隐藏底部工具栏、对齐目标捕获分辨率；
//     · 退出时 1:1 无损恢复进入前的全部状态，不残留黑边或尺寸锁定。
// ============================================================================

#include <JuceHeader.h>
#include "source/preset/VerticalFramePresets.h"
#include "source/ui/PinkXPStyle.h"

namespace y2k::obs
{

enum class ObsResolutionPreset : int
{
    streamerBar1920x300 = 0, // 1920x300 主播底部横条
    vertical9x16        = 1, // 9:16 竖屏录屏框（显示器工作区内等比居中）
    overlay1280x720     = 2, // 1280x720 直播覆盖层
    keepCurrent         = 3  // 保持当前窗口尺寸
};

struct ObsOverlayConfig
{
    PinkXP::BackdropMode backdrop       = PinkXP::BackdropMode::transparent; // transparent 或 greenScreen
    ObsResolutionPreset  resolution     = ObsResolutionPreset::streamerBar1920x300;
    bool                 lockDimensions = true;
    bool                 hideChrome     = true;
};

struct ObsOverlayStateSnapshot
{
    bool                 valid         = false;
    juce::Rectangle<int> windowBounds;
    PinkXP::BackdropMode backdropMode  = PinkXP::BackdropMode::normal;
    bool                 chromeVisible = true;
    bool                 layoutLocked  = false;
    bool                 alwaysOnTop   = true;
    bool                 pinToDesktop  = false;
};

// 规范化 OBS 背景模式（只允许 transparent 或 greenScreen，其它输入回落 transparent）
inline PinkXP::BackdropMode sanitizeObsBackdropMode (PinkXP::BackdropMode m) noexcept
{
    return (m == PinkXP::BackdropMode::greenScreen)
               ? PinkXP::BackdropMode::greenScreen
               : PinkXP::BackdropMode::transparent;
}

// 计算目标 OBS 捕获分辨率在当前显示器工作区内的合法居中/贴底窗口矩形（不溢出 workArea）
inline juce::Rectangle<int> computeObsTargetWindowBounds (ObsResolutionPreset preset,
                                                          juce::Rectangle<int> workArea,
                                                          juce::Rectangle<int> currentBounds,
                                                          int chromeHeightPx = 0) noexcept
{
    const auto safeWork = workArea.isEmpty()
                              ? juce::Rectangle<int> (0, 0, 1920, 1040)
                              : workArea;
    const int chromeH = juce::jmax (0, chromeHeightPx);

    switch (preset)
    {
        case ObsResolutionPreset::streamerBar1920x300:
        {
            const int w = juce::jmin (safeWork.getWidth(),  1920);
            const int h = juce::jmin (safeWork.getHeight(), 300 + chromeH);
            const int x = safeWork.getX() + (safeWork.getWidth() - w) / 2;
            const int y = safeWork.getBottom() - h;
            return { x, y, juce::jmax (320, w), juce::jmax (120, h) };
        }
        case ObsResolutionPreset::vertical9x16:
        {
            return y2k::preset::computeAdaptive9x16WindowBounds (safeWork, chromeH, 1920);
        }
        case ObsResolutionPreset::overlay1280x720:
        {
            const int w = juce::jmin (safeWork.getWidth(),  1280);
            const int h = juce::jmin (safeWork.getHeight(), 720 + chromeH);
            const int x = safeWork.getX() + (safeWork.getWidth()  - w) / 2;
            const int y = safeWork.getY() + (safeWork.getHeight() - h) / 2;
            return { x, y, juce::jmax (320, w), juce::jmax (180, h) };
        }
        case ObsResolutionPreset::keepCurrent:
        default:
        {
            if (! currentBounds.isEmpty())
                return currentBounds;
            return { safeWork.getX() + 80, safeWork.getY() + 80,
                     juce::jmin (safeWork.getWidth(), 1120),
                     juce::jmin (safeWork.getHeight(), 680) };
        }
    }
}

class ObsOverlaySession final
{
public:
    bool isActive() const noexcept { return active_; }
    const ObsOverlayConfig& getConfig() const noexcept { return activeConfig_; }
    const ObsOverlayStateSnapshot& getSavedSnapshot() const noexcept { return saved_; }

    // 进入或更新 OBS 模式：首次进入时捕获快照，重复进入保留原始进入前快照以便完整还原
    void beginOrUpdate (const ObsOverlayStateSnapshot& currentState,
                        const ObsOverlayConfig& requested) noexcept
    {
        if (! active_)
        {
            saved_       = currentState;
            saved_.valid = true;
            active_      = true;
        }
        activeConfig_          = requested;
        activeConfig_.backdrop = sanitizeObsBackdropMode (requested.backdrop);
    }

    // 退出 OBS 模式并返回进入前的完整快照；若本未激活返回 valid=false
    ObsOverlayStateSnapshot endAndTakeSnapshot() noexcept
    {
        if (! active_)
            return {};
        active_ = false;
        const auto out = saved_;
        saved_ = {};
        return out;
    }

private:
    bool                    active_ = false;
    ObsOverlayConfig        activeConfig_;
    ObsOverlayStateSnapshot saved_;
};

} // namespace y2k::obs
