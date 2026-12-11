#pragma once

// ============================================================================
// source/ui/ObsGuideDialog.h
//   P06 Phase 2: 「3 步 OBS 采集指南」像素弹窗（ObsGuideContent + ObsGuideDialog）。
//
//   美学红线（00-宪章.md / L0-08A）：
//     · 严格 0px 直角、硬 2px 边框、零渐变、零圆角柔化、硬偏移阴影；
//     · 字体统一 PinkXP::getNoteFont()，中英双语零豆腐块、实时一键切换；
//     · Windows 顶层窗口强制 Software 渲染引擎（engine 0），规避 AMD D2D；
//     · 纯自绘按钮 + 零外部依赖，ObsGuideContent 可独立离屏快照渲染与自动化测试。
// ============================================================================

#include <JuceHeader.h>

#include "source/preset/VerticalFramePresets.h"
#include "source/ui/ObsOverlayController.h"
#include "source/ui/PinkXPStyle.h"

#include <functional>
#include <vector>

namespace y2k::obs
{

struct ObsGuideState
{
    bool                 obsModeActive       = false;
    PinkXP::BackdropMode obsBackdrop         = PinkXP::BackdropMode::transparent;
    ObsResolutionPreset  obsResolution       = ObsResolutionPreset::streamerBar1920x300;
    bool                 localExportEnabled  = false;
    juce::String         exportFolderPath;
    bool                 webSocketEnabled       = false;
    bool                 webSocketRunning       = false;
    bool                 webSocketPortFallback  = false;
    juce::String         webSocketError;
    juce::String         webSocketUrl           { "ws://127.0.0.1:17820" };
    int                  webSocketClients       = 0;
};

struct ObsGuideCallbacks
{
    std::function<ObsGuideState()>                                   queryState;
    std::function<void (PinkXP::BackdropMode)>                       onSelectObsBackdrop;
    std::function<void (ObsResolutionPreset)>                        onSelectObsResolution;
    std::function<void (y2k::preset::VerticalFramePresetId)>         onApplyVerticalPreset;
    std::function<void (ObsOverlayConfig)>                           onToggleObsOverlayMode;
    std::function<void (bool)>                                       onToggleLocalExport;
    std::function<void ()>                                           onOpenExportFolder;
    std::function<void (bool)>                                       onToggleWebSocket;
    std::function<void ()>                                           onLanguageCycled;
    std::function<void ()>                                           onCloseRequested;
};

class ObsGuideContent final : public juce::Component
{
public:
    explicit ObsGuideContent (ObsGuideCallbacks callbacks = {});
    ~ObsGuideContent() override;

    juce::Point<int> computeRequiredSize() const;
    void refreshState();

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

    // 自动化测试查询辅助
    int                  getInteractiveButtonCountForTest() const noexcept { return (int) buttons_.size(); }
    juce::Rectangle<int> getButtonBoundsByIdForTest (const juce::String& id) const;
    const ObsGuideState& getDisplayedStateForTest() const noexcept { return state_; }

private:
    struct ActionBtn
    {
        juce::String         id;
        juce::String         label;
        juce::Rectangle<int> bounds;
        bool                 active  = false;
        bool                 primary = false;
    };

    void rebuildLayout();
    void handleButtonClick (const juce::String& id);

    ObsGuideCallbacks callbacks_;
    ObsGuideState     state_;
    juce::String      statusNote_;

    juce::Rectangle<int> titleBarRc_;
    juce::Rectangle<int> langBtnRc_;
    juce::Rectangle<int> closeBtnRc_;
    juce::Rectangle<int> step1CardRc_;
    juce::Rectangle<int> sizeLblRc_;
    juce::Rectangle<int> step2CardRc_;
    juce::Rectangle<int> step3CardRc_;
    juce::Rectangle<int> exportPathBoxRc_;
    juce::Rectangle<int> wsStatusBadgeRc_;
    juce::Rectangle<int> footerRc_;

    std::vector<ActionBtn> buttons_;
    juce::String hoveredId_;
    juce::String pressedId_;
    bool         langHovered_      = false;
    bool         closeHovered_     = false;
    bool         draggingTitleBar_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ObsGuideContent)
};

class ObsGuideDialog final : public juce::DocumentWindow
{
public:
    ObsGuideDialog (juce::Rectangle<int> anchorScreenBounds,
                    ObsGuideCallbacks callbacks);
    ~ObsGuideDialog() override;

    void refreshState();
    void closeButtonPressed() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    void recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds);

    ObsGuideContent*       content_ = nullptr;
    juce::Rectangle<int>   anchorScreenBounds_;
    juce::ComponentDragger dragger_;
    std::function<void()>  onCloseRequested_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ObsGuideDialog)
};

} // namespace y2k::obs
