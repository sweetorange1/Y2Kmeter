#pragma once

#include <JuceHeader.h>
#include <functional>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/ModuleWorkspace.h"

// ==========================================================
// RecorderModule —— 滚动录音机模块（Pink XP 像素风）
//
//   ┌─────────────────────────────────┐
//   │ RECORDER                  ● REC │   ← 顶部状态行：录制中亮红闪烁，空闲暗灰
//   │                                 │
//   │            ▪▪▪▪▪                │   ← 纯像素红点（无底座，随模块缩放）
//   │          ▪▪     ▪▪              │      未录制 = 发光；按下 = 变暗下沉一格；
//   │            ▪▪▪▪▪                │      录制中 = 轻微发光 + 轻微变暗 + 下沉半格
//   │                                 │      按下即切换：开始录制 / 结束并保存
//   │           00:00:12              │   ← 本次录制时长（HH:MM:SS，空闲为 00:00:00）
//   │                                 │
//   │  [=====|=======]       10 s     │   ← 拖动条 1–60 s
//   │  ┌───────────────────────────┐  │
//   │  │      SAVE LAST 10 s       │  │   ← 导出按下按钮前 N 秒
//   │  └───────────────────────────┘  │
//   │  SAVED: Y2Kmeter_clip_10_...wav │
//   └─────────────────────────────────┘
//
//   两条互相独立的保存路径：
//     1) 红点手动录制：点一下开始（亮红 + 计时），再点一下停止并保存为
//        Y2Kmeter_recording_<yyyy-MM-dd_HH-mm-ss>.wav（采集线程流式写盘；
//        单段最长 1 小时，到点自动停止写入并保存，状态灯显示 SAVED 1H）；
//     2) SAVE LAST N：从常驻的 60 s 滚动缓冲里抓最近 N 秒，保存为
//        Y2Kmeter_clip_<N秒>_<yyyy-MM-dd_HH-mm-ss>.wav。
//
//   共同点：都取 pre-gain 原始输入（忽略用户 gain）、32-bit float WAV、保存后自动
//   打开保存目录（已打开则不重复开窗）。
//
//   滚动采集与模块无关：软件一打开（插件实例一创建）后端就开始滚动存储声音，
//   模块只负责展示状态与触发保存；模块被移除 / 界面关闭都不影响采集。
// ==========================================================
class RecorderModule : public ModulePanel,
                       private juce::Timer
{
public:
    explicit RecorderModule (AnalyserHub& hub);
    ~RecorderModule() override;

    static void setGlobalExportMvHandler (
        std::function<void (juce::Component* sourceModule, const juce::File& savedAudioFile)> handler);

    juce::File getLastSavedAudioFileForTest() const noexcept;
    void       setLastSavedAudioFileForTest (const juce::File& f);
    void       setExportMvEnabled (bool enabled);
    bool       isExportMvEnabled() const noexcept { return exportMvEnabled_; }
    bool       isExportMvButtonVisibleForTest() const noexcept { return exportMvButton.isVisible(); }
    juce::Rectangle<int> getDotHitBoundsForTest() const { return getDotHitBounds(); }
    juce::Rectangle<int> getDotBandBoundsForTest() const
    {
        const auto r = computeRects (getContentBounds());
        if (r.header.isEmpty() || r.time.isEmpty())
            return {};
        return juce::Rectangle<int>::leftTopRightBottom (r.header.getX(), r.header.getBottom(),
                                                         r.header.getRight(), r.time.getY());
    }

    AudioRecorder::OutputFormat getOutputFormat() const noexcept { return recorder.getOutputFormat(); }
    void                        setOutputFormat (AudioRecorder::OutputFormat fmt);
    bool                        isTakingForTest() const noexcept { return recorder.isTaking(); }

    juce::ValueTree saveModuleSpecificState() const override;
    void            restoreModuleSpecificState (const juce::ValueTree& state) override;
    void            buildParamDefs (std::vector<ParamDef>& out) const override;
    double          getParamValue  (const juce::String& id) const override;
    void            setParamValue  (const juce::String& id, double v) override;

    void paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;

    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

    // 悬停提示：像素红点（自绘按钮）按录制状态给出说明，其余回落基类
    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;
    bool      canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const override;
    bool      toyAccepts (juce::Point<int> panelPos) const override;
    bool      toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void      toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

protected:
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override;
    void onMeterOnlyModeChanged (bool enabled) override;

private:
    // 所有行切片的唯一来源（paint / layout / 命中测试共用，避免位置漂移）
    struct Rects
    {
        juce::Rectangle<int> header, formatChip, footer, savedCaption, openFolderBtn, exportMvBtn, button, slider, dot, time, value;
    };

    Rects computeRects (juce::Rectangle<int> contentBounds) const;
    int  computeDotCell (juce::Rectangle<int> area) const;
    juce::Rectangle<int> computeDotSquare (juce::Rectangle<int> area) const;
    juce::Rectangle<int> getDotHitBounds() const;

    void timerCallback() override;

    void saveNow();
    void toggleTake();
    void updateButtonText();
    void syncChildChromeVisibility();
    bool hasSavedAudioActions() const noexcept;
    bool syncSavedFileFromRecorder();
    void syncFooterActionButtons();
    void openSavedAudioFolder();
    void triggerExportMv();
    void showFormatPopupMenu (juce::Rectangle<int> anchorLocal);

    // 纯像素圆点（没有底座），三种状态全靠圆点自身表达：
    //   · 未录制     ：发光（像素阶梯光晕）、正常亮度、不下沉
    //   · 按钮按下   ：不发光、变暗、下沉一格（无论按下是开始还是结束录制）
    //   · 录制中     ：轻微发光、轻微变暗、下沉半格（松手后的保持态）
    void paintPixelDot (juce::Graphics& g, juce::Rectangle<int> area,
                        bool pressed, bool taking) const;

    AudioRecorder& recorder;

    struct CtrlWheelPassThroughSlider final : public juce::Slider
    {
        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (ModulePanel::isCtrlWheelModifierDown (e.mods))
            {
                juce::Component::mouseWheelMove (e, w);
                return;
            }
            juce::Slider::mouseWheelMove (e, w);
        }
    };

    CtrlWheelPassThroughSlider durationSlider;
    juce::TextButton saveButton;
    juce::TextButton openFolderButton;
    juce::TextButton exportMvButton;

    juce::File   lastSavedAudioFile_;
    juce::File   lastObservedRecorderFile_;
    bool         hasTestSavedFileOverride_ = false;
    bool         exportMvEnabled_          = true;
    bool         formatChipHovered_        = false;

    double       selectedSeconds = 10.0;
    double       lastTakeSeconds = -1.0;
    juce::String lastStatus;
    bool         lastTaking      = false;

    bool dotPressed        = false;
    int  themeSubToken     = -1;
    int  chromaRevealToken = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RecorderModule)
};
