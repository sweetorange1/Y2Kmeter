#pragma once

#include <JuceHeader.h>

#include "source/ui/ModuleWorkspace.h"   // ParamDef

// ==========================================================
// UtilityTools —— 小工具模块里的各个工具视图
//
//   每个工具是一个独立的 Component（ToolView），由 UtilityModule 按当前
//   选择创建 / 销毁。工具自己负责：
//     · 绘制与交互（全部跟随 PinkXP 主题色，文字经 y2k::tr 翻译）；
//     · 控制面板里属于自己的参数（buildParams / getParam / setParam）；
//     · 状态存取（save / restore，写进 UtilityModule 存档里以工具名命名的子节点，
//       切换工具后再切回来，之前的计算 / 颜色 / 便签内容都还在）。
//   状态变化后调用 notifyChanged() → 模块触发布局存档（工作区自带防抖）。
// ==========================================================

namespace y2k::util
{
    enum class ToolKind
    {
        calculator = 0,
        colourPicker,
        stopwatch,
        timer,
        converter,
        clock,
        notes,
        numTools
    };

    constexpr int kNumTools = (int) ToolKind::numTools;

    // 存档子节点名（只追加，不改名）
    const char* toolStateName (ToolKind k) noexcept;

    // 工具显示名（翻译键）
    const char* toolDisplayName (ToolKind k) noexcept;

    // 顶部表面工具切换栏紧凑短标签（翻译键，#20.2）
    const char* toolShortTabName (ToolKind k) noexcept;

    // 某个工具在控制面板里的参数（与当前选中的工具无关，供模块一次性列出全部参数，
    //   再用 ParamDef::when 只显示当前工具的那几项 —— 抽屉的参数表因此保持稳定）
    void buildToolParams (ToolKind k, std::vector<ParamDef>& out);

    class ToolView : public juce::Component
    {
    public:
        ~ToolView() override = default;

        virtual bool   getParam (const juce::String& id, double& out) const { juce::ignoreUnused (id, out); return false; }
        virtual bool   setParam (const juce::String& id, double v)          { juce::ignoreUnused (id, v);   return false; }

        virtual void   save (juce::ValueTree& state) const          { juce::ignoreUnused (state); }
        virtual void   restore (const juce::ValueTree& state)       { juce::ignoreUnused (state); }

        // 返回并清除尚未落盘的用户主动编辑标记（如便签 700ms 防抖期内的实时输入）
        virtual bool   consumePendingUserEdit()                     { return false; }
        // 测试/API 辅助：模拟用户主动修改文本（走真实编辑回调，非 restore）
        virtual void   setUserTextForTest (const juce::String& txt) { juce::ignoreUnused (txt); }

        // 主题 / 语言切换后调用（TextEditor 等缓存了颜色 / 字体的子控件需要刷新）
        virtual void   themeChanged() { repaint(); }

        // 绿幕下可独立保留的数据区（工具本地坐标；空表示未悬停时整体隐入绿幕）
        virtual juce::Rectangle<int> getChromaKeyRect() const { return {}; }

        // 透明模式未悬停时隐藏交互子控件（按钮/输入框等），悬停或退出透明模式时恢复
        virtual void setBackdropChromeHidden (bool hidden) { juce::ignoreUnused (hidden); }

        // DAW 插件宿主机模式（VST3/AU）：避免抢占宿主 Space 播放键等全局热键
        virtual void setPluginHostMode (bool isHost) { juce::ignoreUnused (isHost); }

        // 是否允许双击该位置快捷弹出模块设置面板（子控件按钮外默认允许，自绘点击区如取色器历史格排除）
        virtual bool allowsCanvasDoubleClickSettings (juce::Point<int> localPos) const
        {
            juce::ignoreUnused (localPos);
            return true;
        }

        // Local panel palette. Only chrome and indicators use it, never sampled colours or notes.
        std::function<juce::Colour (juce::Colour, float)> accentFor;
        juce::Colour accent (juce::Colour fallback, float t) const
        {
            return accentFor ? accentFor (fallback, t) : fallback;
        }

        std::function<void()> onStateChanged;

    protected:
        void notifyChanged() { if (onStateChanged) onStateChanged(); }
    };

    std::unique_ptr<ToolView> createToolView (ToolKind kind);
}
