#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct DeviceProbe; }
#endif

#include <JuceHeader.h>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>
#include "projectM-4/types.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/MilkdropPresetIndex.h"
#include "source/ui/PinkXPAlertDialog.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/modules/MilkdropVisualState.h"
#include "source/ui/modules/MilkdropEffect.h"
#include "source/ui/modules/MilkdropWaveState.h"
#include "source/ui/modules/MilkdropExclusive.h"
#include "source/ui/modules/MilkdropAutoEngine.h"
#include "source/ui/GlOpacityPass.h"

class Y2KmeterAudioProcessorEditor;  // 前向声明，用于 Milkdrop 脱离后仍能桥接项目M状态

// ==========================================================
// MilkdropModule —— Y2Kmeter 内置 Milkdrop 可视化模块
//
// 变更历史：
//   v2.0.3 起：初版 WebView2 + Butterchurn（JS）实现
//   v2.0.4  ：切换为原生 libprojectM 4（LGPL-2.1）+ juce::OpenGLContext
//             起因：WebView2 方案在"运行时手动添加多个模块"场景下
//             无法可靠触发 WebResourceRequested → 索性抛弃 Web 栈，
//             改为跨模块共享的 C ABI + 每模块独立 GL context 的方案。
//
// 架构概览：
//   本模块 = ModulePanel（Y2K 卡片外壳，粉色标题栏 + 边框）
//          + 内嵌 GLView 子组件（占据内容区，独立 OpenGL 上下文）
//   ┌────────────────────────────────────────┐
//   │ ModulePanel::paint()   ← 画标题栏、边框（CPU/JUCE 顶层 GL）│
//   │  ┌──────────────────────────────────┐  │
//   │  │  GLView (juce::Component)        │  │
//   │  │   ├─ juce::OpenGLContext.attach  │  │
//   │  │   └─ OpenGLRenderer::renderOpenGL│  │
//   │  │        └─ projectm_opengl_render_frame │
//   │  └──────────────────────────────────┘  │
//   └────────────────────────────────────────┘
//
//   为什么用嵌套 GLView，而不是让 MilkdropModule 自己 attach？
//     · MilkdropModule 是 ModulePanel，需要自己 paint 出 Y2K 卡片标题栏/边框
//       （CPU 路径）；若整个 ModulePanel 都被一个 OpenGLContext 接管，
//       粉色边框/标题的 CPU 绘制会被 GL 内容覆盖或走进 CachedImage 路径，
//       出现视觉错乱与线程告警。
//     · 只把内容区用一层"独立 GL surface 的子组件"接管，最干净：
//       父类完成外框绘制后，GLView 在其位置上叠加自己的 GL 输出，
//       视觉上完美嵌合。
//
//   attach 时机（重要）：
//     GLView 构造时"不要"立刻 attachTo。要等到 Component 已被加入桌面
//     层级且 isShowing() == true 之后再 attach，否则会在 GL 渲染线程
//     被回调 paint() 时触发 juce_OpenGLContext.cpp:239 的 jassertfalse
//     （"paint has been called from a thread other than the message thread"）。
//     具体做法：parentHierarchyChanged / visibilityChanged 里判断 isShowing()
//     后调 attachIfNeeded()。
//
// 数据流：
//   AnalyserHub.retain(Kind::Oscilloscope)
//     → hub 30Hz Timer.timerCallback()
//     → FrameSnapshot.oscL/oscR (2048 立体声样本，UI 线程)
//     → MilkdropModule::onFrame() 把 L/R 交错拷到 pcmInterleaved（锁保护）
//     → GLView::renderOpenGL() (GL 线程) 抓最新 pcm buffer
//     → projectm_pcm_add_float + projectm_opengl_render_frame
//
// 生命周期规则（重要）：
//   · projectM handle 必须在 GLView 的 GL 线程创建/销毁，绝不能跨线程。
//   · GLView::newOpenGLContextCreated() —— 创建 handle & 设置搜索路径。
//   · GLView::openGLContextClosing()    —— destroy handle。
//   · MilkdropModule 析构：先 detachGL()（同步等 GL 线程收尾），再 removeFrameListener。
//
// 多实例安全性：
//   每个 GLView 有独立的 OpenGLContext（自己的 GL 线程 + surface），
//   projectM handle 与 context 一一绑定；多个 Milkdrop 模块并存时
//   相互不干扰。projectM::Api 是单例但只做函数指针查找，无实例状态。
// ==========================================================
// MilkdropTintPass —— projectM 输出帧的整体视觉后处理着色器
//
// 负责在 projectM 渲染完成后、blit 到各模块之前，对 offscreen FBO 采样并应用
// 完整视觉状态（MilkdropVisualState）。shader 为统一 pass 内多效果分支，
// 与 MilkDrop3 Effect Injection（ADDMILKEFFECT）的执行顺序对齐：
//   efftop（采样前 uv 重映射：split → zoom → multi）
//   → tint（RGB 加性偏移）→ bright（增益）
//   → effbottom（采样后 ret 变换：shadows → invert → solarize → rainbow → blow → burn）
//   → clamp。
//
// 使用约束：
//   · init() / shutdown() / apply() 都必须在持有活动 OpenGL 上下文的 GL 线程
//     调用（分别对应 newOpenGLContextCreated / openGLContextClosing / renderOpenGL）。
//   · macOS Core Profile 用 GLSL 150 + VAO；Windows Compatibility 用 GLSL 120，
//     避免 Windows 端强制 Core Profile 导致 projectM 预设 shader 编译失败的历史问题。
// ==========================================================
class MilkdropTintPass
{
public:
    // 主题和谐染色锚点（深色主题染色舞台：Accent 强调色为主体核心，Accent 2 与 Chart 仪表主色作选择性色相点缀，暗部融合背景色相，高光为 Accent 微染炽白）
    struct ThemeGrade
    {
        float shadow[3]    = { 0.03f, 0.02f, 0.04f };
        float primary[3]   = { 1.00f, 0.28f, 0.64f }; // Role::Accent（主题主色，主导主体）
        float secondary[3] = { 1.00f, 0.56f, 0.80f }; // Role::Accent2（强调色 2，选择性点缀）
        float tertiary[3]  = { 0.86f, 0.44f, 0.96f }; // Role::Chart（仪表主色，选择性点缀）
        float highlight[3] = { 0.99f, 0.92f, 0.96f };
        bool  achromatic   = false;
    };

    // UI 线程：按当前 PinkXP 主题色算出 5 锚点，并同步到供 GL 线程无锁读取的原子缓存
    static ThemeGrade computeThemeGradeForCurrentTheme (const ModulePanel* panel = nullptr) noexcept;
    static void       refreshActiveThemeGradeFromUi (const ModulePanel* panel = nullptr) noexcept;
    // 任意线程（含 GL 渲染线程）：无锁读取当前激活的主题染色 5 锚点
    static ThemeGrade getCachedThemeGrade (int accentIndex = 0) noexcept;

    explicit MilkdropTintPass (juce::OpenGLContext& context);

    // GL 线程调用：编译着色器并建立全屏三角形顶点缓冲。
    bool init();
    // GL 线程调用：释放全部 GL 资源。
    void shutdown();

    // GL 线程调用：采样 srcTex（当前帧 projectM 输出），应用完整视觉状态
    // （RGB 染色 + bright + invert/shadows/solarize/split/zoom/multi/rainbow/blow/burn），
    // 把全屏三角形绘制到当前绑定的 framebuffer。
    // 返回 false 表示这一帧**没有画成功**（program 未就绪 / 绘制留下 GL 错误）。
    //   调用方必须据此把 post FBO 标记为无效并回退到 projectM 原始输出，
    //   否则会把"未被写入的空 post FBO"当成有效画面去 blit（整块纯黑）。
    bool apply (GLuint srcTex, const MilkdropVisualState& state, int accentIndex = 0);

    bool isReady() const noexcept { return ready_; }
    juce::String getLastError() const { return lastError_; }

private:
    juce::OpenGLContext& context_;
    std::unique_ptr<juce::OpenGLShaderProgram> program_;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLint  texLoc_               = -1;
    GLint  tintLoc_              = -1;
    GLint  brightnessLoc_        = -1;
    GLint  followThemeLoc_       = -1;
    GLint  themeShadowLoc_       = -1;
    GLint  themePrimaryLoc_      = -1;
    GLint  themeSecondaryLoc_    = -1;
    GLint  themeTertiaryLoc_     = -1;
    GLint  themeHighlightLoc_    = -1;
    GLint  invertLoc_            = -1;
    GLint  shadowsLoc_           = -1;
    GLint  shadowsStrengthLoc_   = -1;
    GLint  solarizeLoc_          = -1;
    GLint  splitLoc_             = -1;
    GLint  zoomLoc_              = -1;
    GLint  multiLoc_             = -1;
    GLint  rainbowLoc_           = -1;
    GLint  blowLoc_              = -1;
    GLint  burnLoc_              = -1;
    GLint  kaleidoscopeLoc_      = -1;
    GLint  swirlLoc_             = -1;
    GLint  pinchLoc_             = -1;
    GLint  pixelateLoc_          = -1;
    GLint  glitchLoc_            = -1;
    GLint  posterizeLoc_         = -1;
    GLint  sepiaLoc_             = -1;
    GLint  grayscaleLoc_         = -1;
    GLint  edgeLoc_              = -1;
    GLint  vignetteLoc_          = -1;
    GLint  tunnelLoc_            = -1;
    GLint  rippleLoc_            = -1;
    GLint  meltLoc_              = -1;
    GLint  fisheyeLoc_           = -1;
    GLint  noiseWarpLoc_         = -1;
    GLint  mirrorMazeLoc_        = -1;
    GLint  fragmentLoc_          = -1;
    GLint  spiralLoc_            = -1;
    GLint  twistLoc_             = -1;
    GLint  colorShiftLoc_        = -1;
    GLint  neonLoc_              = -1;
    GLint  thermalLoc_           = -1;
    GLint  acidLoc_              = -1;
    GLint  vhsLoc_               = -1;
    GLint  crtLoc_               = -1;
    GLint  duotoneLoc_           = -1;
    GLint  bloomLoc_             = -1;
    GLint  binaryLoc_            = -1;
    GLint  prismaticLoc_         = -1;
    GLint  tweakZoomLoc_         = -1;
    GLint  tweakRotLoc_          = -1;
    GLint  tweakWarpLoc_         = -1;
    GLint  tweakDxLoc_           = -1;
    GLint  tweakDyLoc_           = -1;
    GLint  tweakSxLoc_           = -1;
    GLint  tweakSyLoc_           = -1;
    GLint  tweakKaleidoLoc_      = -1;
    GLint  tweakFoldXLoc_        = -1;
    GLint  tweakFoldYLoc_        = -1;
    bool   coreProfile_ = false;
    bool   ready_ = false;
    juce::String lastError_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MilkdropTintPass)
};

// ==========================================================
class MilkdropModule : public ModulePanel,
                       public AnalyserHub::FrameListener
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::DeviceProbe;
   #endif

public:
    /**
     * @param hub 供拿 PCM 样本用。可选：若为 nullptr，模块显示"无音频输入"，
     *            但 projectM 仍会用其内部静音路径渲染 idle 预设。
     * @param editor Editor 引用，用于 projectM 桥接（脱离/浮动模式仍可用）
     */
    explicit MilkdropModule (AnalyserHub* hub,
                             Y2KmeterAudioProcessorEditor* editor);
    ~MilkdropModule() override;

    // === ModulePanel 覆写 ===
    void paint(juce::Graphics& g) override;  // 跳过内容区填充，projectM已由Editor渲染
    void paintContent(juce::Graphics& g,
                      juce::Rectangle<int> contentBounds) override;
    void layoutContent(juce::Rectangle<int> contentBounds) override;
    // 绿幕：projectM 画面整块都是"数据"，保留整个内容区（外壳未悬停时纯绿）
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds(); }
    bool paintsToyOverlayInChildView() const noexcept override;
    void invalidateToyDirtyRect (juce::Rectangle<int> area) override;
    bool toyAccepts (juce::Point<int> panelPos) const override;
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

protected:
    void onMeterOnlyModeChanged (bool enabled) override;
    void onAccentPaletteChanged (int index) override;

public:

    // === Editor projectM 桥接 ===
    // 返回本模块内容区在 MilkdropModule 自身坐标系中的矩形，
    // 供 Editor::renderOpenGL 通过 getLocalArea 转换为 Editor-local 坐标设置 viewport。
    juce::Rectangle<int> GetContentLocalBounds() const;

    // === Bug 5: P08 Non-blocking floating GPU MilkDrop export (FBO + Windows FBO-0 + tint_pass) ===
    void beginExportSession();
    bool submitExportFrameAsync (const float* pcmInterleaved, int numFrames, int width, int height, int exportFps);
    int  pollExportFrameAsync (juce::Image& outImage);
    void cancelExportFrameAsync();
    void endExportSession();
    void onExportSessionStarted();
    void onExportSessionEnded();
    bool isExportBusy() const noexcept;
    void setExportBusyOverrideForTest (bool busy) noexcept;
    void setAutoSwitchTimeForTest (juce::uint32 ms) noexcept
    {
        lastAutoSwitchTime_ = ms;
        lastAutoTickMs_     = juce::Time::getMillisecondCounter();
    }
    juce::uint32 getAutoSwitchTimeForTest() const noexcept   { return lastAutoSwitchTime_; }
    void setAutoModeStateForTest (bool enabled, bool beatMode, float intervalSec) noexcept
    {
        isAutoMode_ = enabled;
        autoModeIsBeat_ = beatMode;
        autoTriggerMode_ = beatMode ? MilkdropAutoTriggerMode::kBeat : MilkdropAutoTriggerMode::kTime;
        autoIntervalSeconds_ = intervalSec;
    }

    // === 预设索引持久化 ===
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState(const juce::ValueTree& state) override;

    // === AnalyserHub::FrameListener 覆写 ===
    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    // === 用户交互 API ===
    void nextPreset();
    void prevPreset();
    void randomPreset();
    void jumpToPresetIndex(int index);  ///< UI 线程调用：请求跳转到指定预设索引

    // === 键盘快捷键开关（顶部控制栏 "keys" / "键盘" 按钮：按下=启用，松开=禁用）===
    bool isKeyboardControlEnabled() const noexcept { return keyboardControlEnabled_; }
    void setKeyboardControlEnabled(bool enabled);
    void toggleKeyboardControlEnabled();

    // === 一键重置全部视觉 / 波形覆盖（color + effects + wave + tweak）===
    bool hasAnyUserVisualOverrides() const;
    void resetAllUserEffects();

    // === 跟随主题颜色开关（顶部控制栏 "theme" / "主题" 按钮 + COLOR 面板顶部同步开关）===
    bool isFollowThemeEnabled() const;
    void setFollowTheme(bool enabled, bool recordUndo = true);
    void toggleFollowTheme();

    juce::Rectangle<int> getThemeButtonBoundsForTest() const
    {
        return getOverlayButtonRect (getOverlayBounds (getContentBounds()), OverlayButton::kTheme);
    }
    juce::Rectangle<int> getColorButtonBoundsForTest() const
    {
        return getOverlayButtonRect (getOverlayBounds (getContentBounds()), OverlayButton::kColor);
    }
    juce::Rectangle<int> getResetAllButtonBoundsForTest() const
    {
        return getOverlayButtonRect (getOverlayBounds (getContentBounds()), OverlayButton::kResetAll);
    }
    juce::Rectangle<int> getColorPanelFollowThemeBoundsForTest() const
    {
        return getTintFollowThemeBounds (getColorPanelBounds (getOverlayBounds (getContentBounds())));
    }
    juce::Rectangle<int> getColorPanelResetBoundsForTest() const
    {
        return getTintResetBounds (getColorPanelBounds (getOverlayBounds (getContentBounds())));
    }

    // === 焦点与叠加层交互 ===
    void setFocusVisual(bool shouldFocus);
    bool isFocused() const noexcept { return focused_; }  ///< overlay 控制栏当前是否可见（供 Editor 同步 resize 斜线显隐）
    bool isColorPanelOpen() const noexcept { return isColorPanelOpen_; }
    bool isEffectsPanelOpen() const noexcept { return isEffectsPanelOpen_; }
    void addWaveStyleMenu (juce::PopupMenu&);
    void themeExclusiveChanged() override;
    bool isWavePanelOpen() const noexcept { return isWavePanelOpen_; }
    bool isTweakPanelOpen() const noexcept { return isTweakPanelOpen_; }
    bool isFilterPanelOpen() const noexcept { return isFilterPanelOpen_; }
    bool isAutoRowExpanded() const noexcept { return isAutoRowExpanded_; }

    // === 18-Tag Content Filter API & Test Hooks ===
    // Only same-session undo/redo and renderer hand-offs can retain opt-outs.
    // External layouts always go through the normal protected restore path.
    void restoreLiveSnapshot (const juce::ValueTree& state, bool includeCommonState)
    {
        const juce::ScopedValueSetter<bool> restoring (restoringLiveSnapshot_, true);
        if (includeCommonState) restorePersistentState (state);
        else                   restoreModuleSpecificState (state);
    }
    void     toggleFilterPanel();
    uint32_t getPresetFilterMask() const noexcept { return filterTagMask_.load (std::memory_order_acquire); }
    bool     isReviewingExcludedPresets() const noexcept { return (getPresetFilterMask() & y2k::milkdrop::kReviewExcluded) != 0u; }
    bool     isPresetFilterMatchAll() const noexcept { return filterMatchAll_.load (std::memory_order_acquire); }
    void     setPresetFilter (uint32_t tagMask, bool matchAll, bool recordUndo = false, bool autoJumpIfDisjoint = true);
    void     togglePresetFilterTag (int tagIndex, bool recordUndo = true);
    void     setPresetFilterMatchMode (bool matchAll, bool recordUndo = true);
    void     clearPresetFilter (bool recordUndo = true);
    int      getFilteredPresetCount() const;
    int      getTotalLibraryPresetCount() const;
    int      getCurrentFilteredPosition() const;
    uint32_t getCurrentPresetTagMask() const;

    juce::Rectangle<int> getFilterButtonBoundsForTest() const
    {
        return getOverlayButtonRect (getOverlayBounds (getContentBounds()), OverlayButton::kFilter);
    }
    juce::Rectangle<int> getFilterPanelBoundsForTest() const
    {
        return getFilterPanelBounds (getOverlayBounds (getContentBounds()));
    }
    juce::Rectangle<int> getFilterMatchAllBtnBoundsForTest() const;
    juce::Rectangle<int> getFilterMatchAnyBtnBoundsForTest() const;
    juce::Rectangle<int> getFilterRandomBtnBoundsForTest() const;
    juce::Rectangle<int> getFilterClearBtnBoundsForTest() const;
    juce::Rectangle<int> getFilterPresetSummaryBoundsForTest() const;
    juce::Rectangle<int> getFilterTagChipBoundsForTest (int tagIndex) const;
    juce::Rectangle<int> getTweakToyboxBoundsForTest() const
    {
        return getTweakToyboxBounds (getTweakPanelBounds (getOverlayBounds (getContentBounds())));
    }
    void     ensureFilterTagChipVisibleForTest (int tagIndex);
    void     setPresetFilterForTest (uint32_t mask, bool matchAll) { setPresetFilter (mask, matchAll, false, true); }
    int      getFilteredPresetCountForTest() const { return getFilteredPresetCount(); }
    int      getCurrentPresetIndexForTest() const { return resolveLivePresetIndex(); }
    void     setPresetCatalogForTest (const juce::StringArray& presetPaths, int initialIndex = 0);
    void revealUndoTarget (const juce::String& focusHint) override;
    void touchOverlayIdleTimer() { lastInteractionTime_ = juce::Time::getMillisecondCounter(); }
    void checkOverlayAutoHide();  ///< 由 GLView::timerCallback 在 UI 线程轮询调用
    void checkAutoMode();         ///< 由 GLView::timerCallback 在 UI 线程轮询，自动切换预设

    // === 诊断（v3.0.1）===
    //   GLView 的就绪 / 附加状态：用于排查"视频永久压住组件"到底是
    //   ① 浮动态或原生子窗口残留（glAttached/onDesktop），还是
    //   ② 组件层根本没被重新合成（看 paint 计数）。
    juce::String diagDescribeGlView() const;

    // === 自动轮播模式（多触发模式 + 顺序/随机 + 静音暂停）===
    bool isAutoModeActive() const noexcept { return isAutoMode_; }
    float getAutoIntervalSeconds() const noexcept { return autoIntervalSeconds_; }
    void toggleAutoMode();                       ///< UI 按钮：三态循环（开→展开→关）
    void setAutoModeEnabled(bool enabled);       ///< 宿主自动化：明确设置 auto 开关状态
    void applyAutoInterval(float seconds);  // 供宿主自动化直接设置轮播间隔

    // === BPM 同步与扩展触发模式 ===
    bool isAutoBeatMode() const noexcept { return autoTriggerMode_ == MilkdropAutoTriggerMode::kBeat; }
    int  getAutoBeats() const noexcept { return autoBeats_; }          ///< 每 N 拍切换
    void setAutoBeatMode(bool beatMode);       ///< 宿主自动化：设置 BPM / 时间模式（兼容旧参数）
    void setAutoBeats(int beats);              ///< 宿主自动化：设置拍数（1~64）

    MilkdropAutoTriggerMode getAutoTriggerMode() const noexcept { return autoTriggerMode_; }
    void  setAutoTriggerMode (MilkdropAutoTriggerMode mode, bool recordUndo = false);
    float getAutoDropSensitivity() const noexcept { return autoDropSensitivity_; }
    void  setAutoDropSensitivity (float sensitivity);
    int   getAutoKickCount() const noexcept { return autoKickCount_; }
    void  setAutoKickCount (int kicks);
    float getAutoSongGapSeconds() const noexcept { return autoSongGapSeconds_; }
    void  setAutoSongGapSeconds (float seconds);
    bool  isAutoSequential() const noexcept { return autoSequential_; }
    void  setAutoSequential (bool sequential, bool recordUndo = false);
    bool  isAutoPauseOnSilence() const noexcept { return autoPauseOnSilence_; }
    void  setAutoPauseOnSilence (bool pauseOnSilence, bool recordUndo = false);

    // 单元测试辅助（几何查询 & 确定性音频特征注入）
    const MilkdropAutoEngine& getAutoEngineForTest() const noexcept { return autoEngine_; }
    void feedAutoAudioFeaturesForTest (float fullRms, float bassRms, float dtSec);
    // -1 = 按真实 editor_->isPluginHostMode()；0 = 强制 Standalone；1 = 强制 DAW/VST3 宿主态
    void setHostPlayheadOverrideForTest (int mode) noexcept { hostPlayheadOverrideForTest_ = mode; }
    juce::Rectangle<int> getAutoPanelBoundsForTest() const
    {
        return getAutoRowBounds (getOverlayBounds (getContentBounds()));
    }
    juce::Rectangle<int> getAutoModePillBoundsForTest (MilkdropAutoTriggerMode mode) const
    {
        return computeAutoPanelLayout (getAutoPanelBoundsForTest()).modeBtns[(size_t) mode];
    }
    juce::Rectangle<int> getAutoOrderBtnBoundsForTest() const
    {
        return computeAutoPanelLayout (getAutoPanelBoundsForTest()).orderBtn;
    }
    juce::Rectangle<int> getAutoSilenceBtnBoundsForTest() const
    {
        return computeAutoPanelLayout (getAutoPanelBoundsForTest()).silenceBtn;
    }
    juce::Rectangle<int> getAutoSliderBoundsForTest() const
    {
        return computeAutoPanelLayout (getAutoPanelBoundsForTest()).sliderRect;
    }
    juce::Rectangle<int> getAutoValueLabelBoundsForTest() const
    {
        return computeAutoPanelLayout (getAutoPanelBoundsForTest()).valueLabelRect;
    }
    // 宿主自动化 pull 修改 Editor 全局状态后，刷新本地缓存与二级面板控件。
    void refreshStateFromEditor();
    void reloadCurrentPresetForWave();                                  ///< 用当前 wave 覆盖重载当前预设
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    // 悬停提示：顶部控制栏 / 右下角收藏按钮 / auto 行 / color / effects / wave / tweak
    //   面板里的自绘控件逐个给出说明；未命中回落到基类（标题栏 / 模块说明）。
    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;

    // 浮动态均使用独立本地 GLView 硬件上下文（Windows 检测到 Steam Overlay 注入时自动启用无交换链
    // IDCompositionSurface 呈现，彻底消除多 HWND SwapBuffers/IDXGISwapChain 钩子冲突与 CPU 读回开销）。
    bool usesLocalFloatingGl() const noexcept;
    bool isLocalFloatingGlAttachedForTest() const noexcept;
    bool isLocalFloatingSwapChainFreeForTest() const noexcept;

#if JUCE_MAC
    // macOS：控制栏由独立顶层窗口覆盖整个内容区，Editor 的提示窗口会被原生
    //   GL 视图 / 控制栏窗口遮挡 —— 提示改由模块自己的 overlay 轮询绘制。
    bool usesNativeOverlayTips() const override;
#endif

private:
    // ------------------------------------------------------
    // GLView：嵌入态为纯 CPU 子组件，浮动态挂载独立 OpenGLContext。
    //   嵌入态 projectM 仍由 Editor GL 上下文直接渲染；浮动态使用自身
    //   native surface，避免画面受 Editor 主窗口 framebuffer 尺寸裁剪。
    // ------------------------------------------------------
    class GLView : public juce::Component,
                   private juce::OpenGLRenderer,
                   private juce::Timer
    {
       #if defined(Y2K_PETJAM_INTEGRATED)
        friend struct y2k::petjam::DeviceProbe;
       #endif

    public:
        explicit GLView(MilkdropModule& owner);
        ~GLView() override;

        // Timer: UI 线程 30Hz
        void timerCallback() override;

        void parentHierarchyChanged() override;
        void visibilityChanged() override;
        void resized() override;
        void paint(juce::Graphics& g) override;

        // OpenGLRenderer：仅浮动态 attach 后会被调用
        void newOpenGLContextCreated() override;
        void renderOpenGL() override;
        void renderOpenGLPostComponentBuffer() override;
        void openGLContextClosing() override;

        // 鼠标事件转发给 owner
        void mouseDown(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent& e) override;
        void mouseMove(const juce::MouseEvent& e) override;
        void mouseExit(const juce::MouseEvent& e) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

        // 推送 PCM 到 Editor 与浮动态本地 renderer（UI 线程安全）
        void PushPcm(const float* interleaved_lr, unsigned int frame_count);

        // Preset 请求
        void RequestPresetDelta(int delta);
        void RequestPresetRandom();
        void RequestPresetJump(int index);
        void RequestPresetByFileName(const juce::String& fileName);
        void RequestRenderScale();  // 循环 1→2→4→1
        void RequestLibraryToggle();  // 切换预设库（浮动态 / macOS 本地路径重扫）
        void RequestUnlinkReload();   // 取消收藏后（若在收藏库）请求重扫并切换到下一个
        int  GetLocalRenderScale() const noexcept { return local_render_scale_; }

        // 诊断
        bool IsRenderReady() const;
        juce::String GetError() const;
        int  GetCurrentPresetIndex() const;
        void SyncOwnerPresetIndexFromRenderer() const;
        int  GetTotalPresetCount() const;
        int  GetFilteredPresetCount() const;
        int  GetCurrentFilteredPosition() const;
        int  ResolveFilteredSlotToRawIndex (int filteredSlot) const;
        uint32_t GetCurrentPresetTags() const;
        int  StepFilteredPresetIndex (int fromRawIndex, int delta) const;
        int  PickRandomFilteredPresetIndex (int fromRawIndex) const;
        void SetTestCatalog (const juce::StringArray& paths, int initialIndex);
        juce::String GetCurrentPresetName() const;
        juce::String GetCurrentPresetFilePath() const;  // 当前预设完整路径（供收藏拷贝）
        int64_t GetLastPresetSwitchTimeMs() const;

        // 诊断：是否挂着本地 GL 上下文（只有浮动态才应为 true）
        bool IsGLAttached() const noexcept { return attached_; }
        bool IsSwapChainFreeCompositionEnabled() const noexcept { return open_gl_context_.isSwapChainFreeCompositionEnabled(); }
        juce::uint32 diagTimerTicks = 0;   // timerCallback 执行次数（诊断，读取后清零）

        // 最后一帧快照（UI 线程读取，GL 线程写入，互斥锁保护）
        // 用于在 detach/attach 重建期间显示上一帧画面，消除切换模式时的黑屏闪烁。
        juce::Image GetLastFrameSnapshot() const;

        // 扫描 milkdrop_presets 目录（纯 CPU 磁盘 IO，无 GL 依赖）。
        // 在 GL 线程 newOpenGLContextCreated 中调用，保证读取
        // restored_preset_index_ 前预设列表是最新且完整的。
        void ScanPresetFiles();
        void EnsureStandaloneCatalogScanned() const;

    private:
        void UpdateOpenGLAttachment();
        void DetachOpenGL();
        void LoadCurrentPreset();
        void ConsumePresetRequests();
        void ConsumePcm();
        void CaptureLastFrame();  ///< 在 GL 线程（openGLContextClosing）中抓取最后一帧

        MilkdropModule& owner_;
        juce::OpenGLContext open_gl_context_;
        projectm_handle local_pm_handle_ = nullptr;
        bool local_render_ready_ = false;
        juce::String local_error_;
        mutable juce::StringArray     local_preset_paths_;
        mutable std::vector<uint32_t> local_preset_tags_;
        mutable uint64_t              local_catalog_gen_          = 1;
        mutable bool                  standalone_catalog_scanned_ = false;
        mutable bool                  test_catalog_override_      = false;
        mutable uint64_t              cached_local_count_gen_     = 0;
        mutable uint32_t              cached_local_count_mask_    = 0;
        mutable bool                  cached_local_count_all_     = true;
        mutable int                   cached_local_count_val_     = 0;
        mutable uint64_t              cached_local_pos_gen_       = 0;
        mutable uint32_t              cached_local_pos_mask_      = 0;
        mutable bool                  cached_local_pos_all_       = true;
        mutable int                   cached_local_pos_raw_       = -2;
        mutable int                   cached_local_pos_val_       = -1;
        struct ExtCountCache
        {
            bool         valid   = false;
            int          total   = -1;
            bool         inLike  = false;
            uint32_t     mask    = 0;
            bool         all     = true;
            uint32_t     likeGen = 0;
            juce::uint32 ms      = 0;
            int          val     = 0;
        };
        struct ExtPosCache
        {
            bool         valid   = false;
            int          total   = -1;
            bool         inLike  = false;
            uint32_t     mask    = 0;
            bool         all     = true;
            uint32_t     likeGen = 0;
            int          raw     = -2;
            uint32_t     tags    = 0;
            juce::uint32 ms      = 0;
            int          val     = -1;
        };
        mutable std::mutex            ext_filter_cache_mutex_;
        mutable ExtCountCache         ext_count_cache_;
        mutable ExtPosCache           ext_pos_cache_;
        uint32_t localLoadedRisks_ = 0; // GL thread only
        std::atomic<int> local_current_preset_{-1};
        // 保护 local_preset_paths_ 的跨线程读写：
        // GL 线程（ScanPresetFiles）写，UI 线程（Get* 显示）读。
        // 脱离态下切换收藏库会触发 GL 线程重扫预设列表，同时 UI 线程正在绘制预设名，
        // 不加锁会导致 UI 读到被 clear 到一半的 StringArray（脏读 / 越界 / 崩溃）。
        // local_current_preset_ 已是 atomic，无需额外加锁。
        mutable std::mutex preset_paths_mutex_;
        int local_render_scale_ = 1;
        std::atomic<int> requested_preset_delta_{0};
        std::atomic<int> requested_preset_jump_{-1};
        std::atomic<bool> requested_preset_random_{false};
        std::atomic<bool> requested_library_toggle_{false};
        std::atomic<bool> has_requested_preset_filename_{false};
        juce::String      requested_preset_filename_;
        // 双向索引记忆：切换库时记录各自库的当前预设索引（-1 = 未记录，用 0 兜底）。
        // 仅在 GL 线程消费切换请求时读写，无跨线程竞争。
        int local_builtin_preset_index_ = -1;
        int local_like_preset_index_ = -1;
        // 取消收藏触发的重扫请求（ConsumePresetRequests 消费）。
        std::atomic<bool> requested_rescan_{false};
        std::mutex pcm_mutex_;
        std::vector<float> pending_pcm_;
        unsigned int pending_frames_ = 0;
        int64_t last_preset_switch_ms_ = 0;
        bool attached_ = false;
        bool first_focus_done_ = false;

        // 最后一帧快照（GL 线程写，UI 线程读，snapshot_mutex_ 保护）
        mutable std::mutex snapshot_mutex_;
        juce::Image last_frame_snapshot_;

        // 降分辨率离屏 FBO（GL 线程独占，仅在 local_render_scale_ > 1 时使用）
        // 流程：projectM 渲染到 scale_fbo_（小尺寸），再 blit 到默认 framebuffer（全屏）
        // GL thread only. The direct path has no scale FBO to remember its size.
        int liveWidth_ = 0, liveHeight_ = 0;
        GLuint scale_fbo_     = 0;   ///< 离屏 framebuffer object
        GLuint scale_texture_ = 0;   ///< 附加到 scale_fbo_ 的颜色纹理
        int    scale_fbo_w_   = 0;   ///< 当前 FBO 宽度（像素）
        int    scale_fbo_h_   = 0;   ///< 当前 FBO 高度（像素）

        // 整体染色后处理着色器（浮动态 / macOS 本地 GL 上下文渲染路径使用）。
        // 在 newOpenGLContextCreated 创建并初始化，openGLContextClosing 释放。
        std::unique_ptr<MilkdropTintPass> tint_pass_;
        // 透明 / 透明穿底模式整帧透明度缩放（紧贴 SwapBuffers 之前）
        y2k::ui::GlOpacityPass            opacity_pass_;

        /// 确保离屏 FBO 尺寸与 render_w×render_h 匹配，必要时重建。
        /// 必须在 GL 线程调用。
        void EnsureScaleFbo(int render_w, int render_h);
        /// 销毁离屏 FBO 及纹理，必须在 GL 线程调用。
        void DestroyScaleFbo();

        // Bug 5: Floating MilkDrop non-blocking P08 export slot (FBO + Windows FBO-0 + tint_pass)
        struct ExportSlot
        {
            std::mutex            mtx;
            std::atomic<int>      state        { 0 }; // 0=idle, 1=pending, 2=ready, 3=failed
            std::atomic<uint64_t> activeReqId  { 0 };
            uint64_t              reqId        { 0 };
            std::vector<float>    reqPcm;
            int                   reqNumFrames { 0 };
            int                   reqWidth     { 0 };
            int                   reqHeight    { 0 };
            int                   reqFps       { 60 };
            std::vector<uint8_t>  rgbaPixels;
            int                   width        { 0 };
            int                   height       { 0 };
        };
        std::shared_ptr<ExportSlot> export_slot_ { std::make_shared<ExportSlot>() };
        std::atomic<bool>           export_active_ { false };
        GLuint                      export_fbo_      = 0;
        GLuint                      export_tex_      = 0;
        int                         export_w_        = 0;
        int                         export_h_        = 0;
        GLuint                      export_post_fbo_ = 0;
        GLuint                      export_post_tex_ = 0;
        int                         export_post_w_   = 0;
        int                         export_post_h_   = 0;
        int                         export_fps_      = 0;
        bool                        export_preset_locked_ = false;
        GLuint                      export_last_blit_fbo_ = 0;
        void ProcessPendingExportOnGl (int surface_w, int surface_h);
        void DestroyExportFbosOnGl();

    public:
        void BeginExportSession();
        bool IsExportActive() const noexcept { return export_active_.load (std::memory_order_acquire); }
        bool SubmitExportFrameAsync (const float* pcmInterleaved, int numFrames, int width, int height, int exportFps);
        int  PollExportFrameAsync (juce::Image& outImage);
        void CancelExportFrameAsync();
        void EndExportSession();

    private:

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GLView)
    };

    // ------------------------------------------------------
    // AutoIntervalDialog：自定义 PinkXP 风格自动轮播间隔设置对话框
    //   点击 auto 行中的时间数值时弹出，允许用户直接输入间隔秒数。
    // ------------------------------------------------------
    class AutoIntervalDialog : public juce::Component
    {
    public:
        AutoIntervalDialog(MilkdropModule& owner_, float current,
                           std::function<void(float)> onResult);
        void paint(juce::Graphics& g) override;
        void resized() override;
        void mouseDown(const juce::MouseEvent& e) override;

    private:
        void dismiss(bool accepted);

        MilkdropModule& owner_;
        std::function<void(float)> onResult_;
        PinkXP::SafeTextEditor editor_;
        bool dismissed_ { false };
    };

    // ------------------------------------------------------
    // PresetJumpDialog：自定义 PinkXP 风格预设跳转对话框
    //   替代 juce::AlertWindow，消除 Windows 系统提示音，
    //   并保持与插件整体 UI 风格一致。
    // ------------------------------------------------------
    class PresetJumpDialog : public juce::Component
    {
    public:
        PresetJumpDialog(MilkdropModule& owner_, int total, int current,
                         std::function<void(int)> onResult);
        void paint(juce::Graphics& g) override;
        void resized() override;
        void mouseDown(const juce::MouseEvent& e) override;

    private:
        void dismiss(bool accepted);

        MilkdropModule& owner_;
        int total_;
        std::function<void(int)> onResult_;
        PinkXP::SafeTextEditor editor_;
        bool dismissed_ { false };
    };

#if JUCE_MAC
    // ------------------------------------------------------
    // OverlayView（仅 macOS）：以独立顶层原生窗口（NSWindow）形式悬浮在
    //   MilkdropModule 内容区上方，专门负责绘制控制栏（overlay control bar）。
    //
    //   为什么必须用顶层窗口？
    //   macOS 上 juce::OpenGLContext::attachTo(GLView) 会为 GLView 创建
    //   一个原生 NSOpenGLView 作为子层。原生 NSView 的 Z-order 永远高于
    //   同一 NSWindow 内的所有 JUCE 组件绘制（后者只是 NSView 内的
    //   CoreGraphics 合成层）。即使启用 setComponentPaintingEnabled(true)，
    //   JUCE 层的 paintContent 依然会被 GL 帧覆盖，控制栏永远不可见。
    //   唯一可靠的解法：将 OverlayView 提升为独立 NSWindow（addToDesktop），
    //   并通过 addChildWindow:ordered:NSWindowAbove 绑定为主窗口的子窗口。
    //   操作系统的窗口合成器保证子窗口 Z-order 高于父窗口内嵌的任何子
    //   NSView（含 NSOpenGLView），同时子窗口跟随父窗口层级，不会盖住
    //   其他应用的窗口。
    //
    //   鼠标事件走位：
    //   OverlayView 设 setInterceptsMouseClicks(false, false)，鼠标事件
    //   透传到下方，由 MilkdropModule 的 mouseDown/Move/Up 处理。
    //   MilkdropModule 的 hit-test 走 JUCE 组件树，不受 native Z-order 影响。
    // ------------------------------------------------------
    class OverlayView : public juce::Component,
                        public juce::TooltipClient
    {
    public:
        explicit OverlayView(MilkdropModule& owner) : owner_(owner)
        {
            setInterceptsMouseClicks(false, false);
            setOpaque(false);
        }
        void paint(juce::Graphics& g) override;

        // 悬停提示：本窗口是独立顶层 NSWindow（peer 与主窗口不同），JUCE 的
        //   TooltipWindow 不会为它解析提示 —— 实际由 MilkdropModule 的
        //   updateOverlayHoverTip() 轮询后直接调用 overlayTooltip_->showTip()。
        //   这里保留 TooltipClient 实现，兜底"真的收到鼠标事件"的路径。
        juce::String getTooltip() override;

    private:
        MilkdropModule& owner_;
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OverlayView)
    };
#endif

    // === 私有成员 ===
    AnalyserHub* hub;                       ///< 可为 nullptr（无音频源）
    bool         hubRetained = false;       ///< 标记是否成功 retain（析构时 release）
    Y2KmeterAudioProcessorEditor* editor_;  ///< Editor 引用，脱离浮动窗口后仍可用于桥接 projectM
    std::atomic<int> tintPalette_ { 0 };    // 本地 GL 线程只读色板索引，不访问 UI 色表。
    std::unique_ptr<GLView> glView;
    juce::Component::SafePointer<juce::Component> activeModalDialog_;
    void closeActiveModalDialogNow();
#if JUCE_MAC
    std::unique_ptr<OverlayView> overlayView_;  ///< macOS：顶层悬浮窗口，绘制控制栏

    /// 控制栏窗口内的提示气泡（定义在 .cpp）：完全由 updateOverlayHoverTip
    ///   的轮询驱动 —— 控制栏是独立 NSWindow，JUCE 的 TooltipWindow 定时器在
    ///   它上面拿不到鼠标事件，自动解析/隐藏都不可靠。
    class OverlayTipWindow;
    std::unique_ptr<OverlayTipWindow> overlayTooltip_;
    /// 将 overlayView_ 的屏幕位置同步到 MilkdropModule 内容区顶部 26px 处；
    /// 若 !focused_ 或 !isShowing() 则隐藏。UI 线程调用（每帧、聚焦切换、resize 时）。
    void UpdateOverlayViewPlacement();

    /// 控制栏窗口覆盖整个内容区且会吞掉鼠标事件（独立子 NSWindow），JUCE 的
    ///   提示窗口在它上面既不会刷新也不会隐藏 —— 这里用 30Hz 轮询按实时鼠标
    ///   位置解析文案，再由 overlayTooltip_ 在 overlay 窗口内绘制（可见于原生
    ///   GL 画面之上）。GLView::timerCallback 调用。
    void updateOverlayHoverTip();
    void hideOverlayHoverTip();
    juce::Point<int> tipPollMousePos { -1, -1 };
    juce::uint32     tipPollStillMs = 0;
    int              tipPollState   = 0;   ///< 0=未决 1=已显示 2=此处无提示
#endif

    // 从布局存档恢复或浮动 renderer 同步来的预设索引（-1 = 无存档，首次启动）。
    // 作为持久化快照缓存使用；saveModuleSpecificState() 为 const，但需要在保存前
    // 从浮动态 GLView 同步最新索引，因此该字段允许在 const 上下文更新。
    mutable int          restored_preset_index_ = -1;
    mutable juce::String restored_preset_filename_;
    mutable juce::String cached_builtin_probe_path_;
    mutable juce::String cached_builtin_probe_name_;
    mutable juce::String cached_like_probe_path_;
    mutable juce::uint32 cached_like_probe_ms_   = 0;
    mutable uint32_t     cached_like_probe_gen_  = 0;
    mutable bool         cached_like_probe_val_  = false;
    std::atomic<uint32_t> like_state_gen_ { 1 };
    bool isCurrentPresetLikedCached() const;

    // ---- 焦点与叠加层控件 ----
    bool focused_ { false };

    // 叠加层按钮类型
    juce::Colour milkdropHudAccent() const noexcept;
    juce::Colour milkdropHudTitleAccent() const noexcept;
    void drawMilkdropOverlaySurface (juce::Graphics&, juce::Rectangle<int>, bool isTopBar) const;
    juce::Colour drawMilkdropOverlayButton (juce::Graphics&, juce::Rectangle<int>, bool active,
                                            bool hovered, bool pressed, bool muted = false,
                                            bool accentAlert = false, bool translucentActive = false) const;
    void drawMilkdropOverlaySlider (juce::Graphics&, juce::Rectangle<int>, float proportion,
                                    juce::Colour, bool dragging, float neutralProportion = -1.0f) const;
    enum class OverlayButton { kNone, kPrev, kNext, kRandom, kPresetName, kFilter, kAuto, kTheme, kRenderScale, kColor, kEffects, kWave, kTweak, kResetAll, kKeyLock, kLike, kLibraryToggle };
    OverlayButton hoveredOverlayBtn_ { OverlayButton::kNone };
    OverlayButton pressedOverlayBtn_ { OverlayButton::kNone };

    struct OverlayBarLayout
    {
        juce::Rectangle<int> prevBtn;
        juce::Rectangle<int> filterBtn;
        juce::Rectangle<int> keyLockBtn;
        juce::Rectangle<int> resetAllBtn;
        juce::Rectangle<int> tweakBtn;
        juce::Rectangle<int> waveBtn;
        juce::Rectangle<int> effectsBtn;
        juce::Rectangle<int> colorBtn;
        juce::Rectangle<int> themeBtn;
        juce::Rectangle<int> autoBtn;
        juce::Rectangle<int> nextBtn;
        juce::Rectangle<int> randomBtn;
        juce::Rectangle<int> nameArea;
    };

    // 缓存 nameArea 矩形，供 mouseDown/Up/Move 中做 hit test
    juce::Rectangle<int> cachedNameArea_;

    // 辅助
    juce::Rectangle<int> getOverlayBounds(juce::Rectangle<int> content) const;
    OverlayBarLayout computeOverlayBarLayout(juce::Rectangle<int> overlay) const;
    OverlayButton hitTestOverlayButton(juce::Point<int> pos, juce::Rectangle<int> overlay) const;
    juce::Rectangle<int> getOverlayButtonRect(juce::Rectangle<int> overlay, OverlayButton btn) const;
    void executeOverlayAction(OverlayButton btn);
    void paintOverlayControlBar(juce::Graphics& g, juce::Rectangle<int> content);
    // ---- 右下角收藏 / 切换库按钮 ----
    void paintLibraryButtons(juce::Graphics& g, juce::Rectangle<int> content);
    OverlayButton hitTestLibraryButton(juce::Point<int> pos, juce::Rectangle<int> content) const;
    juce::Rectangle<int> getLibraryButtonRect(juce::Rectangle<int> content, OverlayButton btn) const;
    bool isLibraryToggleVisible() const;   ///< 收藏库是否非空（决定切换按钮显隐）
    void executeLibraryAction(OverlayButton btn);  ///< 收藏 / 切换库动作
    void PaintLoadingIndicator(juce::Graphics& g, juce::Rectangle<int> content);
    void showPresetJumpDialog();

    // ---- 自动轮播控制面板（紧凑双行：第 1 行模式胶囊 + 顺序/静音开关；第 2 行当前参数滑块 + 实时状态）----
    struct AutoPanelLayout
    {
        juce::Rectangle<int> panel;
        std::array<juce::Rectangle<int>, (size_t) MilkdropAutoTriggerMode::kCount> modeBtns {};
        juce::Rectangle<int> orderBtn;
        juce::Rectangle<int> silenceBtn;
        juce::Rectangle<int> dividerRect;
        juce::Rectangle<int> paramLabelRect;
        juce::Rectangle<int> sliderRect;
        juce::Rectangle<int> valueLabelRect;
    };

    void showAutoIntervalDialog();  ///< 弹出自动轮播间隔输入对话框
    void paintAutoControlRow(juce::Graphics& g, juce::Rectangle<int> topBar);
    juce::Rectangle<int> getAutoRowBounds(juce::Rectangle<int> topBar) const;
    AutoPanelLayout computeAutoPanelLayout(juce::Rectangle<int> autoRow) const;
    juce::Rectangle<int> getSliderBounds(juce::Rectangle<int> autoRow) const;
    void updateAutoIntervalFromSlider(float proportion);
    void updateAutoBeatsFromSlider(float proportion);
    void updateAutoDropSensFromSlider(float proportion);
    void updateAutoKickCountFromSlider(float proportion);
    void updateAutoSongGapFromSlider(float proportion);
    void updateActiveAutoParamFromSlider(float proportion);
    float getActiveAutoParamProportion() const noexcept;
    void toggleAutoOrder();
    void toggleAutoPauseOnSilence();
    MilkdropAutoConfig buildAutoConfig() const noexcept;
    void performAutoPresetSwitch();
    bool isHostPlayheadAvailable() const;  ///< 是否插件宿主模式（有 playhead 才有 BPM 入口）

    // ---- 整体染色控制（color 按钮 + RGB/Bright 控制器 + 跟随主题开关）----
    void toggleColorPanel();                                            ///< 展开/收起染色控制器
    void paintColorPanel(juce::Graphics& g, juce::Rectangle<int> topBar);
    juce::Rectangle<int> getColorPanelBounds(juce::Rectangle<int> topBar) const;
    juce::Rectangle<int> getTintSliderBounds(juce::Rectangle<int> panel, int row) const;
    juce::Rectangle<int> getTintResetBounds(juce::Rectangle<int> panel) const;
    juce::Rectangle<int> getTintFollowThemeBounds(juce::Rectangle<int> panel) const;
    void syncVisualFromEditor();                                        ///< 从 Editor 全局视觉状态读回本地缓存
    void applyVisualToEditor();                                         ///< 写回 Editor 全局视觉状态
    void updateTintFromSlider(int row, float proportion);               ///< 0=R,1=G,2=B,3=Bright

    // ---- 撤回支持辅助（覆盖预设切换 / color / effects / wave / tweak / auto / keys）----
    int  resolveLivePresetIndex() const;
    void notifyBeforeUserEdit();
    void notifyAfterUserEdit(const juce::String& actionLabel,
                             const juce::String& focusHint = {},
                             const juce::String& coalesceKey = {});
    void notifyUserGestureEnd();
    mutable int pendingPresetTarget_ { -1 }; ///< UI 线程确定性目标预设索引（GL 线程尚未消费前也能准确记录与连续撤回）

    // Bright 滑块非线性映射：使中性点 brightness=1.0 位于滑块正中间（比例 0.5），
    // 左端 0.0、右端 8.0，靠近两端时变化率放缓，便于精细调节暗部与强发光区域。
    static float SliderProportionToBrightness(float proportion);        ///< 滑块比例(0~1) → bright 增益(0~8)
    static float BrightnessToSliderProportion(float brightness);        ///< bright 增益(0~8) → 滑块比例(0~1)

    // ---- 效果控制（effects 按钮 + invert/shadows 开关）----
    void toggleEffectsPanel();                                          ///< 展开/收起效果控制器
    void paintEffectsPanel(juce::Graphics& g, juce::Rectangle<int> topBar);
    juce::Rectangle<int> getEffectsPanelBounds(juce::Rectangle<int> topBar) const;
    juce::Rectangle<int> getEffectsToggleBounds(juce::Rectangle<int> panel, int row) const;
    juce::Rectangle<int> getEffectsResetBounds(juce::Rectangle<int> panel) const;
    void toggleEffectSwitch(int row);                                   ///< 按 row 切换对应效果开关
    int getEffectsColumns(juce::Rectangle<int> panel) const;            ///< 根据面板宽度计算每行按钮数
    int getEffectsRowCount(juce::Rectangle<int> panel) const;           ///< 根据列数计算总行数

    // ---- 波形样式控制（wave 按钮 + 简单波形样式编辑）----
    void drawExclusiveWave (juce::Graphics&, juce::Rectangle<int>) const;
    void selectWaveShape (int);
    y2k::exclusive::StageWave exclusiveStage_;
    void toggleWavePanel();                                             ///< 展开/收起波形样式控制器
    void paintWavePanel(juce::Graphics& g, juce::Rectangle<int> topBar);
    juce::Rectangle<int> getWavePanelBounds(juce::Rectangle<int> topBar) const;
    juce::Rectangle<int> getWaveModeStepperBounds(juce::Rectangle<int> panel) const;
    juce::Rectangle<int> getWaveSliderBounds(juce::Rectangle<int> panel, int row) const;
    juce::Rectangle<int> getWaveSwitchBounds(juce::Rectangle<int> panel, int index) const;
    juce::Rectangle<int> getWaveResetBounds(juce::Rectangle<int> panel) const;
    void syncWaveFromEditor();                                          ///< 从 Editor 全局 wave 状态读回本地缓存
    void applyWaveToEditor();                                           ///< 写回 Editor 全局 wave 状态
    void updateWaveFromSlider(int row, float proportion);               ///< 0=X,1=Y,2=R,3=G,4=B,5=A,6=Mystery

    void paintExportBusyOverlay(juce::Graphics& g, juce::Rectangle<int> content) const;
    void dismissInteractivePanelsForExport();

    // ---- 18-Tag 预设内容筛选面板（5 大分组 × 18 标签，支持 ALL 交集 / ANY 并集）----
    struct FilterPanelLayout
    {
        juce::Rectangle<int>                  panel;
        juce::Rectangle<int>                  headerRect;
        juce::Rectangle<int>                  presetSummary;
        juce::Rectangle<int>                  presetSummaryClip;
        juce::Rectangle<int>                  titleCountRect;
        juce::Rectangle<int>                  matchAllBtn;
        juce::Rectangle<int>                  matchAnyBtn;
        juce::Rectangle<int>                  randomBtn;
        juce::Rectangle<int>                  clearBtn;
        juce::Rectangle<int>                  scrollUpBtn;
        juce::Rectangle<int>                  scrollDownBtn;
        juce::Rectangle<int>                  bodyViewport;
        juce::Rectangle<int>                  scrollbarTrack;
        juce::Rectangle<int>                  scrollbarThumb;
        std::array<juce::Rectangle<int>, y2k::milkdrop::kFilterGroupCount> groupLabelRects {};
        std::array<juce::Rectangle<int>, y2k::milkdrop::kFilterChipCount> chipRects {};
        std::array<int, y2k::milkdrop::kFilterChipCount> chipVirtualTopY {};
        std::array<int, y2k::milkdrop::kFilterChipCount> chipVirtualBottomY {};
        int                                   virtualBodyHeight = 0;
        int                                   maxScrollPx       = 0;
        int                                   effectiveScrollPx = 0;
        bool                                  needsScroll       = false;
    };

    void paintFilterPanel (juce::Graphics& g, juce::Rectangle<int> topBar);
    juce::Rectangle<int> getFilterPanelBounds (juce::Rectangle<int> topBar) const;
    FilterPanelLayout computeFilterPanelLayout (juce::Rectangle<int> topBar) const;
    void syncFilterToBackends();

    // ---- 全局变换偏移控制（tweak 按钮 + 双向偏移滑块，后处理 uv 实时生效）----
    void toggleTweakPanel();                                            ///< 展开/收起全局变换偏移控制器
    void paintTweakPanel(juce::Graphics& g, juce::Rectangle<int> topBar);
    juce::Rectangle<int> getTweakPanelBounds(juce::Rectangle<int> topBar) const;
    juce::Rectangle<int> getTweakSliderBounds(juce::Rectangle<int> panel, int row) const;
    juce::Rectangle<int> getTweakIntSliderBounds(juce::Rectangle<int> panel, int row) const;
    juce::Rectangle<int> getTweakResetBounds(juce::Rectangle<int> panel) const;
    juce::Rectangle<int> getTweakToyboxBounds(juce::Rectangle<int> panel) const;
    void updateTweakFromSlider(int row, float proportion);              ///< 0~6 对应 zoom/rot/warp/dx/dy/sx/sy
    void updateTweakIntFromSlider(int row, float proportion);           ///< 0~2 对应 kaleido/fold_x/fold_y

    // Auto-hide 逻辑（由 GLView::timerCallback 在 UI 线程驱动，30Hz 轮询）：
    //   · 检测 !hasKeyboardFocus → 窗口失焦即隐藏
    //   · 检测 idle > 4s → 长时间不操作 overlay 自动隐藏
    //   · mouseMove/mouseDown 在 overlay 区域交互时通过 touchOverlayIdleTimer() 刷新

    // overlay 最后一次交互时间（getMillisecondCounter），用于 idle 超时检测
    juce::uint32 lastInteractionTime_ { 0 };

    // ---- 键盘控制开关 ----
    bool keyboardControlEnabled_ { false }; ///< false(默认未按下) = 不受键盘控制；true(按下态) = 启用 Left/Right/Space 预设快捷键

    // ---- 导出占用锁定 / 宿主态测试覆盖开关 ----
    bool exportBusyOverrideForTest_ { false };
    int  hostPlayheadOverrideForTest_ { -1 };

    // ---- 自动轮播模式 ----
    bool isAutoMode_ { false };          ///< 自动轮播开关（控制 checkAutoMode / 音频触发器是否工作）
    bool isAutoRowExpanded_ { false };   ///< auto 控制面板展开状态（与 color/effects/wave/tweak 面板互斥）
    MilkdropAutoTriggerMode autoTriggerMode_ { MilkdropAutoTriggerMode::kBeat };
    float autoIntervalSeconds_ { 10.0f };
    float autoDropSensitivity_ { 0.60f };
    int   autoKickCount_ { 8 };
    float autoSongGapSeconds_ { 1.2f };
    bool  autoSequential_ { false };     ///< false = 随机洗牌；true = 顺序轮播
    bool  autoPauseOnSilence_ { false }; ///< true = 无音频输入时暂停轮播计时/计数
    juce::uint32 lastAutoSwitchTime_ { 0 };
    juce::uint32 lastAutoTickMs_ { 0 };
    bool isDraggingSlider_ { false };
    juce::Rectangle<int> cachedAutoTimeLabel_;  ///< 缓存 auto 行数值标签区域，供 hit-test 使用
    MilkdropAutoEngine autoEngine_;

    // ---- BPM 同步自动切换（宿主播放位置驱动，每 N 拍对齐切换一次）----
    bool autoModeIsBeat_ { true };       ///< 与 autoTriggerMode_ == kBeat 保持同步（兼容旧存档/参数）
    int  autoBeats_ { 4 };               ///< BPM 模式每 N 拍切换（1~64，默认 4）
    bool   beatBucketInitialized_ { false }; ///< 拍桶基准是否已初始化（对齐宿主拍网格）
    double lastBeatBucket_ { 0.0 };      ///< 上一次采样到的拍桶（floor(ppq / N)）

    static constexpr float kAutoRowHeight = 52.0f; ///< 紧凑双行 Auto 面板高度（第 1 行模式/开关 + 第 2 行滑块）
    static constexpr int   kResBtnW  = 32;  // [1:n] 渲染缩放按钮
    // 控制栏文字按钮（auto / color / effects / wave / tweak / reset / keys）统一宽度：
    //   按翻译后文本测量（中文两字等宽，不再按英文词长写死 32~46 而长短不一），
    //   测量与绘制同为 getFont(8.0f, bold) 口径。见 MilkdropModule.cpp。
    static int overlayTextBtnWidth();
    static constexpr float kMinAutoInterval = 1.0f;
    static constexpr float kMaxAutoInterval = 60.0f;
    static constexpr int   kMinAutoBeats = 1;
    static constexpr int   kMaxAutoBeats = 64;

    // ---- 整体视觉状态（master output colors + effects + tweak uv 畸变）----
    MilkdropVisualState visualState_;          ///< 本地缓存：完整视觉状态（含 offset）
    MilkdropWaveState   waveState_;            ///< 本地缓存：简单波形样式覆盖
    bool isColorPanelOpen_ { false };          ///< 染色控制器是否展开
    bool isEffectsPanelOpen_ { false };        ///< 效果控制器是否展开
    bool isWavePanelOpen_ { false };           ///< 波形样式控制器是否展开
    bool isTweakPanelOpen_ { false };          ///< 全局变换偏移控制器是否展开
    bool restoringLiveSnapshot_ = false;
    bool isFilterPanelOpen_ { false };         ///< 18 标签预设筛选面板是否展开
    std::atomic<uint32_t> filterTagMask_ { y2k::milkdrop::kDefaultExclusions }; ///< 激活标签位掩码（0 = 全部预设）
    std::atomic<bool> filterMatchAll_ { true };  ///< true = 同时满足(ALL/交集)，false = 满足任一(ANY/并集)
    mutable int filterScrollOffsetPx_ { 0 };   ///< 窄/矮面板下的纵向滚动偏移（px）
    int  draggingTintRow_ { -1 };              ///< 正在拖动的滑块行（0=R,1=G,2=B,3=Bright；-1=无）
    int  draggingWaveRow_ { -1 };              ///< 正在拖动的 wave 滑块行（0~6；-1=无）
    int  draggingTweakRow_ { -1 };             ///< 正在拖动的 tweak 浮点滑块行（0~6；-1=无）
    int  draggingTweakIntRow_ { -1 };          ///< 正在拖动的 tweak 整数滑块行（0~2；-1=无）
    int  waveModeStepperHover_ { -1 };         ///< mode stepper 悬停区（-1=无，0=左，1=右）
    int  waveModeStepperPressed_ { -1 };       ///< mode stepper 按下区（-1=无，0=左，1=右）
    juce::Rectangle<int> cachedColorPanelRect_;       ///< 缓存染色面板区域，供 hit-test
    juce::Rectangle<int> cachedTintResetRect_;        ///< 缓存染色 Reset 按钮区域，供 hit-test
    juce::Rectangle<int> cachedTintFollowThemeRect_;  ///< 缓存染色「跟随主题」按钮区域，供 hit-test
    int themeSubToken_ { -1 };                        ///< PinkXP 主题变更订阅（跟随主题实时联动）
    juce::Rectangle<int> cachedEffectsPanelRect_; ///< 缓存效果面板区域，供 hit-test
    juce::Rectangle<int> cachedEffectsResetRect_; ///< 缓存效果 Reset 按钮区域，供 hit-test
    juce::Rectangle<int> cachedWavePanelRect_;    ///< 缓存波形面板区域，供 hit-test
    juce::Rectangle<int> cachedWaveResetRect_;    ///< 缓存波形 Reset 按钮区域，供 hit-test
    juce::Rectangle<int> cachedTweakPanelRect_;   ///< 缓存偏移面板区域，供 hit-test
    juce::Rectangle<int> cachedTweakResetRect_;   ///< 缓存偏移 Reset 按钮区域，供 hit-test
    static constexpr float kColorPanelHeight = 104.0f; ///< 染色控制器面板高度（标题 + 4 行）
    static constexpr float kEffectsHeaderH = 22.0f;    ///< effects 面板标题高度
    static constexpr float kEffectsRowH = 22.0f;       ///< effects 面板每行开关高度
    static constexpr float kEffectsPadBottom = 6.0f;   ///< effects 面板底部 padding
    static constexpr float kEffectsToggleMinW = 56.0f; ///< 每个效果按钮最小宽度（不足则换行）
    static constexpr float kEffectsToggleGap = 4.0f;   ///< 效果按钮水平/垂直间距
    static constexpr int   kLibraryBtnSize = 22;        ///< 右下角收藏/切换按钮边长
    static constexpr float kWaveHeaderH = 22.0f;        ///< wave 面板标题高度
    static constexpr float kWaveModeRowH = 22.0f;       ///< wave 面板 mode stepper 行高度
    static constexpr float kWaveSliderRowH = 20.0f;     ///< wave 面板每个 slider 行高度
    static constexpr float kWaveSwitchRowH = 22.0f;     ///< wave 面板开关行高度
    static constexpr float kWavePadBottom = 6.0f;       ///< wave 面板底部 padding
    static constexpr float kTweakHeaderH = 22.0f;       ///< tweak 面板标题高度
    static constexpr float kTweakSliderRowH = 20.0f;    ///< tweak 面板每个 slider 行高度
    static constexpr float kTweakIntRowH = 22.0f;       ///< tweak 面板每个整数滑块行高度
    static constexpr float kTweakPadBottom = 6.0f;      ///< tweak 面板底部 padding
    static constexpr float kTintMin = 0.0f;             ///< RGB 加性偏移下限（0%）
    static constexpr float kTintMax = 2.0f;             ///< RGB 加性偏移上限（200%）
    static constexpr float kBrightMin = 0.0f;           ///< bright 增益下限
    static constexpr float kBrightMax = 8.0f;           ///< bright 增益上限（对齐 MilkDrop3 的 1~8）

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MilkdropModule)
};
