#pragma once

// ==========================================================
// source/standalone/WindowsWallpaperHost.h
//   Windows 动态桌面壁纸宿主控制器（Standalone 专属，零污染 VST3/AU/macOS）。
//
//   核心能力：
//     1) 双架构自适应嵌入（位于桌面快捷方式图标 SHELLDLL_DefView -> SysListView32 正下方）：
//        · Win10 & Win11 (<= 23H2) 经典架构：0x052C 分裂顶层 WorkerW，SetParent 至图标宿主身后的背景 WorkerW；
//        · Win11 24H2 / 25H2+ (Build >= 26100) 新架构：检测 Progman 的 WS_EX_NOREDIRECTIONBITMAP，
//          挂载 WS_CHILD | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE + LWA_ALPHA=255
//          （配合 DirectComposition / 硬件 DWM 合成，绝不走慢速 UpdateLayeredWindow），
//          SetParent 至 Progman 并精确卡位在 SHELLDLL_DefView 与子级 WorkerW 之间。
//     2) 纯 C++ 几何与架构裁决函数（100% 离线单测覆盖，零 OS 副作用）：
//        · classifyDesktopWallpaperArch()
//        · isWindowEffectivelyFullScreenOnMonitor()
//        · computeWallpaperCenteredStageBounds()
//        · computeChildRectInParentClient()
//     3) 生命周期自愈与零残影退出：
//        · 1Hz 轻量巡检 Explorer 重启（Progman 句柄变更）、父子断裂、Z 序漂移与显示器分辨率变更；
//        · 退出壁纸或应用关闭时完整还原 WS_POPUP / GWL_STYLE / GWL_EXSTYLE 与原窗口物理矩形，
//          并立即刷新系统静态壁纸，杜绝最后一帧残留桌面。
// ==========================================================

#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <functional>
#include <memory>

namespace y2k::standalone
{

struct WallpaperRectPx
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    constexpr int right()  const noexcept { return x + w; }
    constexpr int bottom() const noexcept { return y + h; }
    constexpr bool isEmpty() const noexcept { return w <= 0 || h <= 0; }

    constexpr bool operator== (const WallpaperRectPx& o) const noexcept
    {
        return x == o.x && y == o.y && w == o.w && h == o.h;
    }

    constexpr bool operator!= (const WallpaperRectPx& o) const noexcept
    {
        return ! (*this == o);
    }
};

enum class DesktopWallpaperArch : int
{
    unknown                  = 0,
    classicTopLevelWorkerW   = 1, // Win10 / Win11 <= 23H2：顶层兄弟 WorkerW 承载背景
    raisedProgmanLayered24H2 = 2  // Win11 24H2 / 25H2+：Progman 含 WS_EX_NOREDIRECTIONBITMAP，子级分层三明治
};

struct DesktopWallpaperTargets
{
    DesktopWallpaperArch arch             = DesktopWallpaperArch::unknown;
    uintptr_t            progmanHwnd      = 0;
    uintptr_t            shellDefViewHwnd = 0;
    uintptr_t            workerWHwnd      = 0;
    uintptr_t            hostParentHwnd   = 0;

    constexpr bool isValid() const noexcept
    {
        return arch != DesktopWallpaperArch::unknown && hostParentHwnd != 0;
    }
};

// 纯判定：根据探测到的 Progman / SHELLDLL_DefView / WorkerW 拓扑裁决桌面架构
inline constexpr DesktopWallpaperArch classifyDesktopWallpaperArch (
    bool progmanExists,
    bool progmanHasNoRedirectionBitmap,
    bool shellDefViewInsideProgman,
    bool childWorkerWInsideProgman,
    bool topWorkerWBehindDefViewHost) noexcept
{
    if (! progmanExists)
        return DesktopWallpaperArch::unknown;

    // Win11 24H2 / 25H2+：Progman 带 WS_EX_NOREDIRECTIONBITMAP，或 Progman 内部同时直接持有 SHELLDLL_DefView 与子 WorkerW
    if (shellDefViewInsideProgman && (progmanHasNoRedirectionBitmap || childWorkerWInsideProgman))
        return DesktopWallpaperArch::raisedProgmanLayered24H2;

    // Win10 / Win11 <= 23H2：0x052C 分裂出位于图标宿主身后的顶层背景 WorkerW
    if (topWorkerWBehindDefViewHost)
        return DesktopWallpaperArch::classicTopLevelWorkerW;

    // 兜底：若用户关闭了 Windows「窗口内部动画」导致 0x052C 未分裂出新 WorkerW，
    // 但 SHELLDLL_DefView 仍直接位于 Progman 下，按分层子窗挂入 Progman 并排在 SHELLDLL_DefView 下方同样生效
    if (shellDefViewInsideProgman)
        return DesktopWallpaperArch::raisedProgmanLayered24H2;

    return DesktopWallpaperArch::unknown;
}

// 纯判定：进入壁纸模式前窗口是否已处于「全屏（或等效铺满当前屏幕工作区）」状态。
//   · 若返回 true  -> 壁纸模式下 workspace 直接 100% 满铺整屏（full-bleed）；
//   · 若返回 false -> 壁纸模式下禁止拉伸放大仪表（仅做 Hide 模式内部纵向撑满），
//                     保持原窗口尺寸水平竖直居中，四周空白用 16:9 同款硬边网格垫板与舞台框覆盖。
inline constexpr bool isWindowEffectivelyFullScreenOnMonitor (const WallpaperRectPx& winPx,
                                                              const WallpaperRectPx& monTotalPx,
                                                              const WallpaperRectPx& monWorkPx,
                                                              bool pseudoFullScreenFlag) noexcept
{
    if (pseudoFullScreenFlag)
        return true;

    if (winPx.isEmpty() || monTotalPx.isEmpty())
        return false;

    auto coversRect = [&winPx] (const WallpaperRectPx& ref) constexpr noexcept -> bool
    {
        if (ref.isEmpty())
            return false;
        // 允许安全伪全屏 1~4px 防 FSO 内缩与轻微贴边容差（>= 96% 宽高且四边贴近）
        const int tolX = (ref.w >= 400) ? (ref.w / 25) : 16; // ~4%
        const int tolY = (ref.h >= 300) ? (ref.h / 25) : 16;
        return (winPx.w >= ref.w - tolX)
            && (winPx.h >= ref.h - tolY)
            && (winPx.x <= ref.x + tolX)
            && (winPx.y <= ref.y + tolY);
    };

    return coversRect (monTotalPx) || coversRect (monWorkPx);
}

// 纯几何：计算壁纸模式下 ModuleWorkspace 在全屏 Editor (screenLogicalW × screenLogicalH) 内的目标矩形。
//   · wasFullScreenBeforeWallpaper == true  -> 铺满整张屏幕 {0, 0, screenLogicalW, screenLogicalH}；
//   · wasFullScreenBeforeWallpaper == false -> 严禁放大（scale <= 1.0），保持进入前逻辑宽高水平竖直居中；
//     若原窗口在某轴超出目标屏幕（如跨高低分辨率屏），仅做 <= screen 夹紧防溢出，绝不 > 1.0 放大。
inline juce::Rectangle<int> computeWallpaperCenteredStageBounds (int screenLogicalW,
                                                                 int screenLogicalH,
                                                                 int preWallpaperLogicalW,
                                                                 int preWallpaperLogicalH,
                                                                 bool wasFullScreenBeforeWallpaper) noexcept
{
    const int sw = juce::jmax (64, screenLogicalW);
    const int sh = juce::jmax (32, screenLogicalH);

    if (wasFullScreenBeforeWallpaper || preWallpaperLogicalW <= 0 || preWallpaperLogicalH <= 0)
        return { 0, 0, sw, sh };

    const int stageW = juce::jlimit (64, sw, preWallpaperLogicalW);
    const int stageH = juce::jlimit (32, sh, preWallpaperLogicalH);

    if (stageW >= sw && stageH >= sh)
        return { 0, 0, sw, sh };

    return juce::Rectangle<int> (0, 0, sw, sh).withSizeKeepingCentre (stageW, stageH);
}

// 纯几何：将目标显示器的虚拟桌面物理屏幕矩形换算为父容器（Progman / WorkerW）客户区坐标（完美兼容负坐标副屏）
inline constexpr WallpaperRectPx computeChildRectInParentClient (const WallpaperRectPx& targetMonitorScreenPx,
                                                                 int parentClientOriginScreenX,
                                                                 int parentClientOriginScreenY) noexcept
{
    return {
        targetMonitorScreenPx.x - parentClientOriginScreenX,
        targetMonitorScreenPx.y - parentClientOriginScreenY,
        targetMonitorScreenPx.w,
        targetMonitorScreenPx.h
    };
}

bool isWindowsWallpaperPlatformSupported() noexcept;

// 探测当前系统桌面壁纸层句柄（sendSplitMessage=false 时纯只读不发 0x052C，供无副作用环境探针使用）
DesktopWallpaperTargets probeWindowsDesktopWallpaperTargets (bool sendSplitMessage = true) noexcept;

// 强制 Windows Explorer 立即重绘静态桌面壁纸（不写注册表，消除退出动态壁纸后的残影帧）
void refreshWindowsDesktopStaticWallpaper() noexcept;

class WindowsWallpaperHost final
{
public:
    enum class HealStatus : int
    {
        inactive        = 0,
        healthy         = 1,
        repairedZOrPos  = 2,
        reboundExplorer = 3,
        hwndDestroyed   = 4
    };

    WindowsWallpaperHost() = default;
    ~WindowsWallpaperHost() { detach (/*restoreSavedWindowRect=*/false, /*refreshStaticWallpaper=*/true); }

    bool isAttached() const noexcept { return attached_; }
    DesktopWallpaperArch attachedArch() const noexcept { return targets_.arch; }
    uintptr_t targetMonitorHandle() const noexcept { return targetMonitor_; }
    WallpaperRectPx targetMonitorRectPx() const noexcept { return targetMonitorPx_; }
    WallpaperRectPx savedPreWallpaperRectPx() const noexcept { return savedWindowRectPx_; }

    // 将顶层窗口 HWND 嵌入当前所在显示器的桌面图标层下方；成功返回 true 并输出该显示器物理总矩形 rcMonitor
    bool attach (void* rawHwnd, WallpaperRectPx* outMonitorTotalPx = nullptr) noexcept;

    // 将脱离态仪表浮窗（非 Winamp / 非桌宠）一并嵌入桌面图标层下方（Z 序严格位于 SHELLDLL_DefView 之下、主壁纸舞台之上）
    bool attachAuxiliaryWindow (void* rawAuxHwnd, const WallpaperRectPx& desiredScreenRectPx) noexcept;
    void detachAuxiliaryWindow (void* rawAuxHwnd, bool restoreSavedWindowRect = true) noexcept;
    void detachAllAuxiliaryWindows (bool restoreSavedWindowRect = true) noexcept;
    bool isAuxiliaryWindowAttached (const void* rawAuxHwnd) const noexcept;
    size_t auxiliaryWindowCount() const noexcept { return auxWindows_.size(); }

    // 强制重申可见性与三明治 Z 序（供主窗 OpenGLContext 重新挂载或尺寸变更后调用，确保必为 Vis=1 且位于 SHELLDLL_DefView 正下方）
    void enforceVisibilityAndZOrder() noexcept;

    // 解除桌面嵌入，恢复顶层 WS_POPUP 与进入前的样式/物理位置，并刷新系统静态壁纸
    void detach (bool restoreSavedWindowRect = true,
                 bool refreshStaticWallpaper = true) noexcept;

    // 1Hz 轻量健康巡检：处理 Explorer 重启、分辨率变化与 Z 序漂移
    HealStatus checkAndHeal (WallpaperRectPx* outUpdatedMonitorTotalPx = nullptr) noexcept;

private:
    struct AuxAttachedWindow
    {
        uintptr_t       hwnd            = 0;
        WallpaperRectPx desiredScreenPx {};
        WallpaperRectPx savedRectPx     {};
        intptr_t        savedStyle      = 0;
        intptr_t        savedExStyle    = 0;
        bool            wasTopMost      = false;
    };

    bool                            attached_          = false;
    uintptr_t                       attachedHwnd_      = 0;
    uintptr_t                       targetMonitor_     = 0;
    DesktopWallpaperTargets         targets_           {};
    WallpaperRectPx                 targetMonitorPx_   {};
    WallpaperRectPx                 savedWindowRectPx_ {};
    intptr_t                        savedStyle_        = 0;
    intptr_t                        savedExStyle_      = 0;
    bool                            wasTopMost_        = false;
    std::vector<AuxAttachedWindow>  auxWindows_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WindowsWallpaperHost)
};

// ==========================================================
// 原系统桌面壁纸读取、铺放拟合、压暗、Y2K/CRT 复古滤镜与静音自动淡出状态机
// ==========================================================
enum class DesktopWallpaperFitMode : int
{
    fill    = 0, // 等比裁切铺满（Windows 默认 Fill / Style=10）
    fit     = 1, // 等比完整内嵌（Fit / Style=6）
    stretch = 2, // 非等比拉伸铺满（Stretch / Style=2）
    tile    = 3, // 平铺（TileWallpaper=1）
    center  = 4, // 原始尺寸居中（Center / Style=0）
    span    = 5  // 跨多显示器虚拟桌面延展（Span / Style=22）
};

struct SystemWallpaperCaptureResult
{
    juce::Image             rawImage;
    juce::Colour            backgroundColour { 0xff0b0810 };
    DesktopWallpaperFitMode fitMode          = DesktopWallpaperFitMode::fill;
    WallpaperRectPx         virtualScreenPx  {};
    juce::String            sourcePath;
    juce::int64             fileModTimeMs    = 0;
};

// 仅探测目标显示器当前生效的 Windows 静态桌面壁纸路径、修改时间与铺放元数据（零图像文件解码、零大内存分配，供 1Hz/0.33Hz 轮询变更检测）
SystemWallpaperCaptureResult probeWindowsDesktopWallpaperMetadataForMonitor (uintptr_t targetMonitorHandle,
                                                                             const WallpaperRectPx& monitorRectPx);

// 读取目标显示器当前生效的 Windows 静态桌面壁纸（优先 COM IDesktopWallpaper，回退 SPI_GETDESKWALLPAPER / TranscodedWallpaper / 注册表）
SystemWallpaperCaptureResult captureWindowsDesktopWallpaperForMonitor (uintptr_t targetMonitorHandle,
                                                                       const WallpaperRectPx& monitorRectPx);

// 纯软件合成（100% 可单测，零 OS 依赖）：将原壁纸图像按指定铺放模式渲染到 (outW × outH)，并施加压暗度、饱和度与复古滤镜
//   retroFilterMode: 0=无, 1=CRT扫描线, 2=Y2K像素点阵, 3=VHS磁带色散, 4=主题双色调, 5=荧光绿终端
juce::Image renderWallpaperImageWithFitAndFilter (const juce::Image& rawWallpaper,
                                                  juce::Colour desktopBgColour,
                                                  int outW,
                                                  int outH,
                                                  DesktopWallpaperFitMode fitMode,
                                                  float dimming01,
                                                  int retroFilterMode,
                                                  const WallpaperRectPx& monitorRectPx = {},
                                                  const WallpaperRectPx& virtualScreenPx = {},
                                                  float filterIntensity01 = 1.0f,
                                                  float saturation = 1.0f,
                                                  juce::Colour themeDarkTone = juce::Colour (0xff0c0814),
                                                  juce::Colour themeAccentTone = juce::Colour (0xffff4fa3));

// 纯 C++ 状态机（100% 可单测）：计算「静音时自动淡出仪表」当前帧透明度（0.0 ~ 1.0）
struct WallpaperSilenceFadeState
{
    float alpha          = 1.0f;
    float silenceHoldSec = 0.0f;
};

inline WallpaperSilenceFadeState stepWallpaperSilenceFade (WallpaperSilenceFadeState prev,
                                                           bool autoFadeEnabled,
                                                           bool audioActiveNow,
                                                           float dtSec,
                                                           float holdBeforeFadeSec = 2.2f) noexcept
{
    if (! autoFadeEnabled)
        return { 1.0f, 0.0f };

    const float dt = juce::jlimit (0.0f, 0.25f, dtSec);
    WallpaperSilenceFadeState next = prev;
    next.alpha = juce::jlimit (0.0f, 1.0f, next.alpha);

    if (audioActiveNow)
    {
        next.silenceHoldSec = 0.0f;
        const float k = 1.0f - std::exp (-dt * 14.0f); // ~110ms 灵敏亮起
        next.alpha += (1.0f - next.alpha) * k;
        if (next.alpha > 0.996f)
            next.alpha = 1.0f;
    }
    else
    {
        next.silenceHoldSec = juce::jmin (60.0f, next.silenceHoldSec + dt);
        if (next.silenceHoldSec >= holdBeforeFadeSec)
        {
            const float k = 1.0f - std::exp (-dt * 2.6f); // 平滑淡出至纯原壁纸
            next.alpha += (0.0f - next.alpha) * k;
            if (next.alpha < 0.004f)
                next.alpha = 0.0f;
        }
    }
    return next;
}

// ==========================================================
// 桌面空白处右键菜单「一键退出壁纸模式」双引擎集成：
//   1) 原生 Shell 注册表引擎（HKCU\Software\Classes\DesktopBackground\shell\Y2KmeterExitWallpaper）：
//      · 仅作用于桌面背景右键（绝不污染普通资源管理器文件夹右键），零管理员权限、零重启 Explorer；
//      · Position = "Top" 置顶显示并携带 Y2Kmeter 图标；退出壁纸 / 关软件 / 卸载 / 崩溃自检时 100% 自动清除零残留；
//      · 在 Win10 与开启经典右键菜单的 Win11（及 Win11 Shift+右键 / 显示更多选项）中原生首层直出。
//   2) 原生 Win11 现代 XAML 右键菜单伴随快捷条（DesktopWallpaperModernMenuCompanion）：
//      · 仅在「Win11 Build >= 22000 且未开启经典右键菜单覆盖」且处于壁纸模式时按需挂载；
//      · 采用无钩子 WINEVENT_OUTOFCONTEXT 监听 Explorer XamlExplorerHostIslandWindow，仅当鼠标点击在暴露桌面上时
//        紧贴现代右键菜单边缘弹出硬边像素快捷退出条，菜单收起或切入 #32768 经典菜单时瞬时自动隐藏（零重复、零反作弊风险）。
// ==========================================================
inline constexpr const wchar_t* kDesktopBgShellExitSubKeyW =
    L"Software\\Classes\\DesktopBackground\\shell\\Y2KmeterExitWallpaper";

juce::String buildDesktopWallpaperExitCommandString (const juce::File& exeFile);
juce::String buildDesktopWallpaperExitIconString (const juce::File& exeFile);

bool registerDesktopWallpaperExitContextMenu (const juce::File& exeFile,
                                              const juce::String& localizedMenuLabel,
                                              bool allowOsRegistryMutation = true,
                                              const wchar_t* registrySubKeyOverride = nullptr) noexcept;

bool unregisterDesktopWallpaperExitContextMenu (bool allowOsRegistryMutation = true,
                                                const wchar_t* registrySubKeyOverride = nullptr) noexcept;

bool isDesktopWallpaperExitContextMenuRegistered (const wchar_t* registrySubKeyOverride = nullptr) noexcept;

inline constexpr bool shouldEnableModernContextMenuCompanion (int osMajor,
                                                              int osBuild,
                                                              bool hasClassicContextMenuClsidOverride) noexcept
{
    return (osMajor > 10 || (osMajor == 10 && osBuild >= 22000))
        && ! hasClassicContextMenuClsidOverride;
}

bool isWindows11ModernDesktopContextMenuEnabled() noexcept;

inline WallpaperRectPx computeModernContextMenuCompanionBounds (const WallpaperRectPx& menuRectPx,
                                                                const WallpaperRectPx& monitorWorkPx,
                                                                int barHeightPx = 34,
                                                                int gapPx = 4) noexcept
{
    if (menuRectPx.isEmpty() || monitorWorkPx.isEmpty())
        return {};

    const int maxAvailW = juce::jmax (160, monitorWorkPx.w - 8);
    const int desiredW  = juce::jmax (240, menuRectPx.w);
    const int barW      = juce::jlimit (160, maxAvailW, desiredW);
    const int barH      = juce::jmax (24, barHeightPx);

    const int aboveY = menuRectPx.y - gapPx - barH;
    const int belowY = menuRectPx.bottom() + gapPx;
    int y = aboveY;
    if (aboveY < monitorWorkPx.y + 4)
        y = juce::jmin (belowY, juce::jmax (monitorWorkPx.y + 4, monitorWorkPx.bottom() - barH - 4));

    const int minX = monitorWorkPx.x + 4;
    const int maxX = juce::jmax (minX, monitorWorkPx.right() - barW - 4);
    const int x    = juce::jlimit (minX, maxX, menuRectPx.x);

    return { x, y, barW, barH };
}

class DesktopWallpaperModernMenuCompanion final
{
public:
    DesktopWallpaperModernMenuCompanion();
    ~DesktopWallpaperModernMenuCompanion();

    void start (uintptr_t targetMonitorHandle,
                std::function<juce::String()> labelProvider,
                std::function<void()> onExitRequested);
    void stop() noexcept;
    void refreshLabel();
    bool isMonitoring() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DesktopWallpaperModernMenuCompanion)
};

} // namespace y2k::standalone
