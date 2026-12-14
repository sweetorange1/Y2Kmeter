#pragma once

// ============================================================================
// source/ui/ObsGuideDialog.h
//   P06 精简直觉版「OBS 采集帮助」单页像素弹窗（ObsGuideContent + ObsGuideDialog）。
//
//   设计目标（零极客术语、零黑盒接管、零隐藏工具栏）：
//     · 上半区「快速准备」：
//         1) 直接切换 3 种背景模式（正常 / 真透明 / 绿幕 #00FF00），工具栏始终可见；
//         2) 独立勾选「锁定当前窗口大小（防录屏误拖变形）」（随时一键解锁，绝不隐藏工具栏）；
//         3) 全部 5 套官方「9:16 竖屏工程录屏套框」一键直达 + 当前激活预设高亮。
//     · 下半区「OBS 3 步照做就行」：
//         3 句大白话步骤 + 2 条防黑屏提醒，中英双语零豆腐块实时切换。
//     · 按钮统一经由 PinkXP::Craft::drawControlChrome（Pixel XP 严格 0px 直角，
//       现代简约/玻璃等风格同排激活/非激活圆角完全一致）、Windows Software 渲染。
// ============================================================================

#include <JuceHeader.h>

#include "source/preset/VerticalFramePresets.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/LanguageDropdownBox.h"
#include "source/ui/PinkXPStyle.h"

#include <functional>
#include <vector>

namespace y2k::obs
{

struct ObsGuideState
{
    PinkXP::BackdropMode activeBackdrop          = PinkXP::BackdropMode::normal;
    bool                 windowSizeLocked        = false;
    juce::String         activeLayoutPresetSlug;
};

struct ObsGuideCallbacks
{
    std::function<ObsGuideState()>                           queryState;
    std::function<void (PinkXP::BackdropMode)>               onSelectBackdrop;
    std::function<void (bool)>                               onToggleWindowSizeLock;
    std::function<void (y2k::preset::VerticalFramePresetId)> onApplyVerticalPreset;
    std::function<void ()>                                   onLanguageCycled;
    std::function<void ()>                                   onCloseRequested;
};

class ObsGuideContent final : public juce::Component,
                              public juce::TooltipClient
{
public:
    explicit ObsGuideContent (ObsGuideCallbacks callbacks = {});
    ~ObsGuideContent() override;

    juce::Point<int> computeRequiredSize() const;
    void refreshState();
    void refreshLanguageAndTheme() { refreshState(); }

    // 顶层窗口拖拽挂钩
    std::function<void (const juce::MouseEvent&)> onTitleDragStart;
    std::function<void (const juce::MouseEvent&)> onTitleDragMove;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    bool keyPressed (const juce::KeyPress& key) override;
    juce::String getTooltip() override;

    // 自动化测试查询辅助
    int                  getInteractiveButtonCountForTest() const noexcept { return (int) buttons_.size(); }
    juce::Rectangle<int> getButtonBoundsByIdForTest (const juce::String& id) const;
    juce::String         getButtonLabelByIdForTest (const juce::String& id) const;
    bool                 isButtonActiveByIdForTest (const juce::String& id) const;
    juce::String         getLockCheckboxLabelForTest() const;
    juce::Rectangle<int> getLockCheckboxBoundsForTest() const noexcept { return lockRowRc_; }
    const ObsGuideState& getDisplayedStateForTest() const noexcept { return state_; }
    juce::String         getStatusNoteForTest() const { return resolveStatusNote(); }
    juce::ComboBox&      getLanguageComboForTest() noexcept { return langCombo_; }

private:
    y2k::ui::LanguageDropdownBox langCombo_;
    struct ActionBtn
    {
        juce::String         id;
        juce::String         label;
        juce::Rectangle<int> bounds;
        bool                 active  = false;
        bool                 primary = false;
    };

    enum class StatusKind
    {
        none,
        locked,
        unlocked,
        backdropNormal,
        backdropTransparent,
        backdropGreen,
        presetCyber,
        presetCrt,
        presetVocal,
        presetFullBleedMv,
        presetMilkdropShorts
    };

    void rebuildLayout();
    void handleButtonClick (const juce::String& id);
    juce::String resolveStatusNote() const;

    ObsGuideCallbacks callbacks_;
    ObsGuideState     state_;
    StatusKind        statusKind_ = StatusKind::none;

    juce::Rectangle<int> titleBarRc_;
    juce::Rectangle<int> langBtnRc_;
    juce::Rectangle<int> closeBtnRc_;
    juce::Rectangle<int> quickCardRc_;
    juce::Rectangle<int> lockRowRc_;
    juce::Rectangle<int> lockBoxRc_;
    juce::Rectangle<int> guideCardRc_;
    juce::Rectangle<int> footerRc_;

    std::vector<ActionBtn> buttons_;
    juce::String hoveredId_;
    juce::String pressedId_;
    bool         lockHovered_      = false;
    bool         langHovered_      = false;
    bool         closeHovered_     = false;
    bool         langPressed_      = false;
    bool         closePressed_     = false;
    bool         draggingTitleBar_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ObsGuideContent)
};

class ObsGuideDialog final : public juce::DocumentWindow
{
public:
    ObsGuideDialog (juce::Rectangle<int> anchorScreenBounds,
                    ObsGuideCallbacks callbacks);
    ~ObsGuideDialog() override;

    ObsGuideContent* getObsGuideContent() const noexcept { return content_; }
    void refreshState();
    void refreshLanguageAndTheme();
    void closeButtonPressed() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    void recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds);

    ObsGuideContent*       content_ = nullptr;
    std::unique_ptr<Y2KTooltipWindow> tooltipWindow_;
    juce::Rectangle<int>   anchorScreenBounds_;
    juce::ComponentDragger dragger_;
    std::function<void()>  onCloseRequested_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ObsGuideDialog)
};

} // namespace y2k::obs
