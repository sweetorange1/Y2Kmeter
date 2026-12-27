#pragma once

#include <JuceHeader.h>

#include "source/ui/ModuleWorkspace.h"
#include "source/ui/modules/UtilityTools.h"

// ==========================================================
// UtilityModule —— 小工具模块
//
//   控制面板「工具」里选择：计算器 / 取色器 / 秒表 / 倒计时 / 音频换算 /
//   时钟 / 便签；每个工具的专属选项也在同一个控制面板里（只显示当前工具的）。
//
//   · 每个工具的状态各自保存在存档的子节点里，切走再切回来内容都还在
//     （计算结果、取色历史、秒表 / 倒计时进度、便签文本……）。
//   · 秒表 / 倒计时用绝对时间戳记录，关掉软件再打开仍按真实时间继续。
//   · 模块是交互型的：退出 Toybox 点击彩蛋（toy.optOut），按钮 / 输入框
//     不会被点击特效打扰。
//   · 不订阅 AnalyserHub，对音频分析零影响。
// ==========================================================
class UtilityModule : public ModulePanel
{
public:
    explicit UtilityModule (bool isPluginHost = false);
    ~UtilityModule() override;

    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;
    void   lookAndFeelChanged() override;

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;
    bool      canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const override;
    bool      toyAccepts (juce::Point<int> panelPos) const override;
    bool      toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void      toyPoke    (const ToyHit& hit, ToyContext& ctx) override;
    void      onResetExtraDefaults() override;

    // 顶部工具切换栏几何查询与全局显隐设置（供交互、菜单设置与自动化测试使用）
    static bool isQuickSwitchBarEnabled() noexcept;
    static void setQuickSwitchBarEnabled (bool enabled);
    juce::Rectangle<int> getToolTabBarBounds() const;
    juce::Rectangle<int> getToolTabBounds (y2k::util::ToolKind kind) const;

    // 便签工具读写辅助（测试与外部脚本用，遵循 Primary 粘性备份规则）
    y2k::util::ToolKind getCurrentTool() const noexcept { return tool; }
    void         selectTool (y2k::util::ToolKind kind)  { setTool (kind, false, false); }
    void         setNotesTextByUserForTest (const juce::String& text);
    juce::String getNotesTextForTest() const;
    float        getNotesFontSizeForTest() const;

protected:
    void paintContent  (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override;
    void themeExclusiveChanged() override;
    void onMeterOnlyModeChanged (bool enabled) override;

private:
    void setTool (y2k::util::ToolKind kind, bool force = false, bool fromStateRestore = false);
    void captureCurrentToolState() const;
    void saveStickyNotesIfPrimary() const;
    void updateTitle();
    void syncBackdropMode();
    bool isSurfaceTabBarVisible (juce::Rectangle<int> contentBounds) const noexcept;
    juce::Rectangle<int> computeTabBarBounds (juce::Rectangle<int> contentBounds) const noexcept;
    juce::Rectangle<int> computeSingleTabBounds (juce::Rectangle<int> barBounds, int idx, int* outTotalContentW = nullptr) const noexcept;
    int  hitTestToolTab (juce::Point<int> localPos) const noexcept;
    void ensureActiveTabVisible() noexcept;
    void invalidateSurfaceCacheAndRepaint();

    y2k::util::ToolKind tool = y2k::util::ToolKind::calculator;
    std::unique_ptr<y2k::util::ToolView> view;

    // 所有工具的状态（子节点名 = toolStateName）；save() 是 const，故 mutable
    mutable juce::ValueTree toolStates { "tools" };

    int  hoveredTabIdx_      = -1;
    int  pressedTabIdx_      = -1;
    int  tabScrollX_         = 0;
    bool isPluginHost_       = false;
    bool notesRegistered_    = false;
    bool fromWorkshopApply_  = false;
    bool suppressStickySave_ = false;
    int  themeToken          = -1;
    int  chromaRevealToken   = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UtilityModule)
};
