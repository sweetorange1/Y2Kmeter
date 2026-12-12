#pragma once

// ==========================================================
// source/ui/SteamReviewBanner.h
//   Steam 老用户温和邀评非模态底条（P04 Part B）。
//
//   合规与隔离硬红线：
//     1) 严格仅限 Steam 版 Standalone（y2k::steam::backendLinked() && !isPluginHost）；
//        非 Steam 版及全部 VST3/AU 目标零 Steam 符号、永不展示。
//     2) 100% Valve 合规：仅礼貌邀请「真实评价 / honest review」，零奖励/零好评诱导/
//        零功能锁；非模态底条，绝不打断用户当前操作。
//     3) 严苛老用户门槛：累计使用 >= 3 小时（10800s，复用 steam.runtimeSeconds）
//        或累计 >= 3 个独立启动自然日（steam.activeDayCount）。
//     4) 一次性持久抑制：点击「去 Steam 写评价」或「以后不再提示」任一按钮后，
//        立即落盘 steam.reviewPromptShown = true，终身不再出现。
//     5) 避让敏感状态：新手引导 / 全屏 / 透明穿底 / 托盘隐藏 / 最小化 / 隐藏边框
//        期间顺延（不置 reviewPromptShown），等用户回到常规窗口态再温和出现。
//     6) 美学红线：硬 2px 边框、0px 直角、零渐变、PinkXP 像素风主题响应。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"

#include <functional>

namespace y2k::review
{

inline constexpr const char* kSteamReviewPageUrl       = "https://store.steampowered.com/recommended/recommendgame/4972120";
inline constexpr const char* kKeyReviewPromptShown     = "steam.reviewPromptShown";
inline constexpr const char* kKeyActiveDayCount        = "steam.activeDayCount";
inline constexpr const char* kKeyLastActiveDay         = "steam.lastActiveDay";

inline constexpr double      kVeteranMinRuntimeSeconds = 3.0 * 3600.0; // 10800s (3 hours)
inline constexpr int         kVeteranMinDistinctDays   = 3;
inline constexpr int         kMinEditorHeightPx        = 380;          // 避让 250px Stick 贴边条 / Compact 矮窗
inline constexpr double      kMinSessionWarmupSeconds  = 60.0;         // 启动后温和等待 60s 再浮现，避免 0ms 抢眼

struct ReviewPromptEligibility
{
    bool   steamBackendLinked     = false;
    bool   isPluginHost           = false;
    bool   reviewPromptShown      = false;
    double runtimeSeconds         = 0.0;
    int    distinctActiveDays     = 0;
    int    editorHeight           = 680;
    double sessionVisibleSeconds  = 0.0;
    bool   onboardingActive       = false;
    bool   isFullscreen           = false;
    bool   isClickThrough         = false;
    bool   isHiddenInTray         = false;
    bool   isMinimised            = false;
    bool   isChromeHidden         = false;
};

// 纯 C++ 判定函数（零 GUI/OS 依赖，供单元测试完整覆盖真值表）
bool shouldShowReviewBanner (const ReviewPromptEligibility& state) noexcept;

// 将时间格式化为 "YYYY-MM-DD" 本地日历日（零依赖）
juce::String formatLocalCalendarDay (juce::Time t);

// 记录一次 Standalone 启动自然日：若 dayYmd 与上次不同则递增 steam.activeDayCount 并写回 settings。
// 返回更新后的累计独立天数。
int recordStandaloneLaunchCalendarDay (juce::PropertiesFile& settings, const juce::String& dayYmd);

// 优先通过 Steam Overlay 打开评测页，失败/未开 Overlay 时严格校验 https:// 后回退系统默认浏览器。
// 支持注入 opener 供单元测试离线验证（单测绝不弹出真实浏览器）。
bool openSteamReviewUrl (const juce::String& url = kSteamReviewPageUrl,
                         std::function<bool (const char*)> overlayOpener = {},
                         std::function<bool (const juce::String&)> browserOpener = {});

// ==========================================================
// SteamReviewBanner —— 非模态 PinkXP 底部温和邀评横条
// ==========================================================
class SteamReviewBanner final : public juce::Component,
                                public juce::TooltipClient
{
public:
    SteamReviewBanner();
    ~SteamReviewBanner() override;

    // 按可用卡片宽度返回建议卡片高度（宽窗单行 ~42px，窄窗自动两行防截断；不含外侧 4px 硬阴影留白）
    static constexpr int kShadowMargin = 4;
    int computeRequiredHeight (int availableCardWidth) const;
    void refreshLanguageAndTheme();

    // 回调：触发前均先拷贝到栈局部变量，安全支持回调内隐藏/销毁本组件
    std::function<void ()> onReviewClicked;
    std::function<void ()> onDismissClicked;

    bool hitTest (int x, int y) override;
    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    juce::String getTooltip() override;

    // 自动化与布局测试辅助
    juce::Rectangle<int> getCardBounds() const;
    juce::Rectangle<int> getReviewButtonBounds() const;
    juce::Rectangle<int> getDismissButtonBounds() const;
    juce::Rectangle<int> getMessageBounds() const;

private:
    bool reviewHovered_  = false;
    bool dismissHovered_ = false;
    int  pressedBtn_     = 0; // 0=none, 1=review, 2=dismiss

    bool usesStackedLayout (int width) const;
    int  measureReviewBtnWidth() const;
    int  measureDismissBtnWidth() const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SteamReviewBanner)
};

} // namespace y2k::review
