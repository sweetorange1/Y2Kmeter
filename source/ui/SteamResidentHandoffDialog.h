#pragma once

// ==========================================================
// source/ui/SteamResidentHandoffDialog.h
//   Steam 无感独立常驻模式下点击「Steam 创意工坊」的友好交棒弹窗（P02）。
//
//   职责：
//     · 当用户以 --autostart 无感常驻启动 Steam 版 Y2K Meter 时，SteamAPI
//       未初始化（避免强拉 Steam / 霸占好友「正在游戏」/ 锁死家庭共享）。
//     · 若用户此时主动点击「Steam 创意工坊」，不再静默失败，而是弹出克制的
//       PinkXP 像素风弹窗，清晰说明当前处于无感常驻态，并提供一键
//       [Relaunch via Steam / 通过 Steam 重启并连接]（交棒 steam://rungameid/4972120）
//       与 [Stay in Silent Mode / 继续无感常驻]。
//     · 严格遵守 00-宪章.md：硬 2px 边框、0px 直角、零渐变、Windows 软件渲染器。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/PinkXPStyle.h"

#include <functional>

namespace y2k::ui
{

class SteamResidentHandoffContent final : public juce::Component
{
public:
    SteamResidentHandoffContent();
    ~SteamResidentHandoffContent() override;

    juce::Point<int> computeRequiredSize() const;
    void refreshLanguageAndTheme();

    std::function<void (const juce::MouseEvent&)> onTitleDragStart;
    std::function<void (const juce::MouseEvent&)> onTitleDragMove;
    std::function<void ()>                        onRelaunchViaSteam;
    std::function<void ()>                        onStayResident;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    bool keyPressed (const juce::KeyPress& key) override;

    // 自动化测试与视觉检查辅助
    juce::Rectangle<int> getRelaunchButtonBounds() const;
    juce::Rectangle<int> getStayButtonBounds() const;
    juce::Rectangle<int> getCloseButtonBounds() const;

private:
    bool relaunchHovered_  = false;
    bool stayHovered_      = false;
    bool closeHovered_     = false;
    int  pressedBtn_       = 0; // 0=none, 1=relaunch, 2=stay
    bool draggingTitleBar_ = false;

    juce::Rectangle<int> getTitleBarBounds() const;
    juce::Rectangle<int> getBodyBounds() const;
    juce::Rectangle<int> getButtonRowBounds() const;

    void invokeRelaunch();
    void invokeStay();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SteamResidentHandoffContent)
};

class SteamResidentHandoffDialog final : public juce::DocumentWindow
{
public:
    SteamResidentHandoffDialog (juce::Rectangle<int> anchorScreenBounds,
                                std::function<void ()> onRelaunchViaSteam,
                                std::function<void ()> onStayResident);
    ~SteamResidentHandoffDialog() override;

    void refreshLanguageAndTheme();
    void closeButtonPressed() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    void recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds);

    SteamResidentHandoffContent* content_ = nullptr;
    juce::ComponentDragger       dragger_;
    std::function<void ()>       onRelaunchViaSteam_;
    std::function<void ()>       onStayResident_;
    bool                         finished_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SteamResidentHandoffDialog)
};

} // namespace y2k::ui
