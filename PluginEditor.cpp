#include "PluginEditor.h"
#include <JuceHeader.h>
#include <array>
#include <chrono>
#include <cmath>
#include <functional>
#include <mutex>
#include <unordered_map>
#include "BinaryData.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PinkXPAlertDialog.h"
#include "source/ui/UpdateDialog.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/HoverHelp.h"
#include "source/i18n/Localisation.h"
#include "source/audio/SupportedAudioFormats.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/palette/ThemeLibrary.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/StereoFieldModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/TempoKeyModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/SystemMonitorModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/preset/VerticalFramePresets.h"
#include "source/ui/ObsGuideDialog.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/ProjectMApi.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/MilkdropParamIds.h"
#include "source/ui/MilkdropPresetIndex.h"
#include "source/ui/MilkdropPresetTags.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/GlDirectRenderer.h"
#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/GlToyRenderer.h"
#include "source/ui/GlOpacityPass.h"
#include "source/ui/WindowClickThrough.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/AlwaysAboveMainGuard.h"
#include "source/ui/WindowsFullScreenGuard.h"
#include "source/ui/WinStickDesktopIcons.h"
#include "source/ui/WinBorderlessEdgeResizer.h"
#include "source/ui/WinWicImageLoader.h"
#include "source/perf/FramePerfLog.h"
#include "source/diag/Y2KDiagLog.h"
#include "source/steam/Y2KSteam.h"
#include "source/steam/Y2KAchievements.h"
#include "source/steam/Y2KWorkshop.h"
#include "source/ui/WorkshopBrowserWindow.h"
#include "source/ui/ShortCodeInputDialog.h"
#include "source/ui/ShareCardDialog.h"
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KWorkshopWeb.h"
#include "source/ui/ExportVideoDialog.h"
#include "source/ui/OnboardingFlow.h"
#include "source/ui/SteamReviewBanner.h"
#include "source/ui/SteamResidentHandoffDialog.h"
#include "source/standalone/PowerThrottleController.h"
#include "source/standalone/WindowsWallpaperHost.h"
#include "source/ui/GlWallpaperBackdropPass.h"
#include "source/network/TelemetryClient.h"
#include "source/Y2KLogging.h"

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX   // 阻止 windows.h 定义 min/max 宏（污染 std::min/std::max）
#endif
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>

namespace {
    // Windows AppBar（SHAppBarMessage）封装：把顶层窗口注册为 AppBar，
    // 停靠到屏幕顶/底边并让系统缩小工作区（其他窗口自动让开这条边）。
    // 任务栏式驻留（stick）就是靠这套机制实现的。
    HWND y2kGetWindowHwnd (juce::Component* c) noexcept
    {
        if (c == nullptr) return nullptr;
        auto* peer = c->getPeer();
        return peer != nullptr ? reinterpret_cast<HWND> (peer->getNativeHandle()) : nullptr;
    }

    // 窗口所在显示器的物理工作区（px）。不含本窗口的 AppBar 占位 —— 必须在
    // ABM_REMOVE 之后调用，否则读到的仍是自己被压小后的工作区。
    bool y2kGetWindowWorkArea (HWND hwnd, RECT& out) noexcept
    {
        if (const HMONITOR mon = MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST))
        {
            MONITORINFO mi = {};
            mi.cbSize = sizeof (mi);
            if (GetMonitorInfo (mon, &mi) != FALSE)
            {
                out = mi.rcWork;
                return true;
            }
        }

        return SystemParametersInfo (SPI_GETWORKAREA, 0, &out, 0) != FALSE;
    }

    // 窗口当前物理矩形（px）。失败返回空矩形。
    juce::Rectangle<int> y2kGetWindowRectPx (juce::Component* window) noexcept
    {
        RECT r = {};
        const HWND hwnd = y2kGetWindowHwnd (window);
        if (hwnd == nullptr || ! GetWindowRect (hwnd, &r))
            return {};

        return { (int) r.left, (int) r.top, (int) (r.right - r.left), (int) (r.bottom - r.top) };
    }

    // 窗口当前物理宽度 / 高度 / 按边取厚度（px），失败返回 0。
    int y2kGetWindowWidthPx (juce::Component* window) noexcept
    {
        return y2kGetWindowRectPx (window).getWidth();
    }

    int y2kGetWindowHeightPx (juce::Component* window) noexcept
    {
        return y2kGetWindowRectPx (window).getHeight();
    }

    int y2kGetWindowThicknessPx (juce::Component* window, Y2KmeterAudioProcessor::StickEdge edge) noexcept
    {
        const auto r = y2kGetWindowRectPx (window);
        return Y2KmeterAudioProcessor::isVerticalStickEdge (edge) ? r.getWidth() : r.getHeight();
    }

    // 把窗口搬到物理矩形（px）。
    bool y2kMoveWindowToRectPx (juce::Component* window, juce::Rectangle<int> r) noexcept
    {
        const HWND hwnd = y2kGetWindowHwnd (window);
        if (hwnd == nullptr || r.isEmpty())
            return false;

        // 若窗口曾被 Windows Aero Snap / Win+Up 等切为原生 SW_SHOWMAXIMIZED，
        // 先还原普通态，防止 MoveWindow 被最大化状态忽略或残留 WS_MAXIMIZE。
        if (IsZoomed (hwnd))
            ShowWindow (hwnd, SW_RESTORE);

        return MoveWindow (hwnd, r.getX(), r.getY(), r.getWidth(), r.getHeight(), TRUE) != FALSE;
    }

    // Windows DWMWA_CLOAK：让窗口在逻辑/消息/GL 层面均已可见，但在首帧 OpenGL SwapBuffers
    //   且嵌入式子 GL HWND 显示前由 DWM 隐藏合成，根治浮窗创建首帧闪黑 / 闪底色 / 闪旧软件帧。
    bool y2kSetWindowsDwmCloak (HWND topHwnd, bool cloak) noexcept
    {
        if (topHwnd == nullptr)
            return false;

        using FnSetAttr = HRESULT (WINAPI*) (HWND, DWORD, LPCVOID, DWORD);
        static const FnSetAttr setAttr = []() -> FnSetAttr
        {
            HMODULE mod = GetModuleHandleW (L"dwmapi.dll");
            if (mod == nullptr)
                mod = LoadLibraryW (L"dwmapi.dll");
            return mod != nullptr
                       ? reinterpret_cast<FnSetAttr> (GetProcAddress (mod, "DwmSetWindowAttribute"))
                       : nullptr;
        }();

        if (setAttr == nullptr)
            return false;

        constexpr DWORD kDwmwaCloak = 13; // DWMWA_CLOAK (Win8+)
        const BOOL val = cloak ? TRUE : FALSE;
        return SUCCEEDED (setAttr (topHwnd, kDwmwaCloak, &val, sizeof (val)));
    }

    bool y2kHasVisibleChildHwnd (HWND topHwnd) noexcept
    {
        if (topHwnd == nullptr)
            return false;

        BOOL found = FALSE;
        EnumChildWindows (topHwnd, [] (HWND child, LPARAM lp) -> BOOL
        {
            if (IsWindowVisible (child) != FALSE)
            {
                *reinterpret_cast<BOOL*> (lp) = TRUE;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM> (&found));
        return found != FALSE;
    }

    // 把窗口注册成 AppBar 并驻留到工作区 顶 / 底 / 左 / 右 任意一边。
    // 关键点：占位矩形必须由「显示器工作区 + 窗口厚度」显式构造，不能用窗口当前位置
    // 直接丢给 ABM_QUERYPOS —— QUERYPOS 只做贴边/避让修正，不会把矩形搬到该边。
    // outDockedRectPx 非空时写回最终提交的物理矩形（供 timer 做几何自检）。
    bool y2kAppBarDock (juce::Component* window, Y2KmeterAudioProcessor::StickEdge edge,
                        juce::Rectangle<int>* outDockedRectPx = nullptr) noexcept
    {
        const HWND hwnd = y2kGetWindowHwnd (window);
        if (hwnd == nullptr) return false;

        // 1) 先撤销旧注册：让工作区立刻恢复成"不含本窗口"的完整区域，
        //    这样重新 dock（四边切换、厚度变化）不会把上一次的占位累加进来。
        APPBARDATA abd = {};
        abd.cbSize = sizeof (abd);
        abd.hWnd   = hwnd;
        SHAppBarMessage (ABM_REMOVE, &abd);

        // 2) 占位厚度 = 窗口当前物理厚度（T/B 取高，L/R 取宽）
        const bool vertical = Y2KmeterAudioProcessor::isVerticalStickEdge (edge);
        const auto winRect  = y2kGetWindowRectPx (window);
        int thickness = vertical ? winRect.getWidth() : winRect.getHeight();
        if (thickness <= 0)
            return false;

        RECT work = {};
        if (! y2kGetWindowWorkArea (hwnd, work))
            return false;

        const int workW = (int) (work.right  - work.left);
        const int workH = (int) (work.bottom - work.top);
        if (workW <= 0 || workH <= 0)
            return false;

        // 防止极端情况把整块屏幕工作区吃满
        const int maxThickness = vertical ? juce::jmax (200, workW * 2 / 3)
                                          : juce::jmax (120, workH * 2 / 3);
        thickness = juce::jlimit (vertical ? 160 : 80, maxThickness, thickness);

        if (SHAppBarMessage (ABM_NEW, &abd) == FALSE)
            return false;   // 注册失败（如 hwnd 无效），放弃

        // 3) 由工作区边 + 厚度构造目标矩形（避开任务栏/其他 AppBar）
        switch (edge)
        {
            case Y2KmeterAudioProcessor::StickEdge::bottom:
                abd.uEdge     = ABE_BOTTOM;
                abd.rc.left   = work.left;
                abd.rc.right  = work.right;
                abd.rc.bottom = work.bottom;
                abd.rc.top    = abd.rc.bottom - thickness;
                break;
            case Y2KmeterAudioProcessor::StickEdge::left:
                abd.uEdge     = ABE_LEFT;
                abd.rc.top    = work.top;
                abd.rc.bottom = work.bottom;
                abd.rc.left   = work.left;
                abd.rc.right  = abd.rc.left + thickness;
                break;
            case Y2KmeterAudioProcessor::StickEdge::right:
                abd.uEdge     = ABE_RIGHT;
                abd.rc.top    = work.top;
                abd.rc.bottom = work.bottom;
                abd.rc.right  = work.right;
                abd.rc.left   = abd.rc.right - thickness;
                break;
            case Y2KmeterAudioProcessor::StickEdge::top:
            default:
                abd.uEdge     = ABE_TOP;
                abd.rc.left   = work.left;
                abd.rc.right  = work.right;
                abd.rc.top    = work.top;
                abd.rc.bottom = abd.rc.top + thickness;
                break;
        }

        // 4) 让系统做避让修正（任务栏自动隐藏、同边已有其他 AppBar 等）
        SHAppBarMessage (ABM_QUERYPOS, &abd);

        // 5) ★ 按目标边重新写一次厚度：QUERYPOS 只保证贴边，不保证尺寸
        switch (edge)
        {
            case Y2KmeterAudioProcessor::StickEdge::bottom:
                abd.rc.top = abd.rc.bottom - thickness;
                break;
            case Y2KmeterAudioProcessor::StickEdge::left:
                abd.rc.right = abd.rc.left + thickness;
                break;
            case Y2KmeterAudioProcessor::StickEdge::right:
                abd.rc.left = abd.rc.right - thickness;
                break;
            case Y2KmeterAudioProcessor::StickEdge::top:
            default:
                abd.rc.bottom = abd.rc.top + thickness;
                break;
        }

        // 6) 提交：系统据此缩小工作区（其他窗口让开这条边）
        SHAppBarMessage (ABM_SETPOS, &abd);

        // 7) 把窗口搬到最终矩形
        const juce::Rectangle<int> docked { (int) abd.rc.left, (int) abd.rc.top,
                                            (int) (abd.rc.right - abd.rc.left),
                                            (int) (abd.rc.bottom - abd.rc.top) };
        if (! y2kMoveWindowToRectPx (window, docked))
            return false;

        if (outDockedRectPx != nullptr)
            *outDockedRectPx = docked;

        return true;
    }

    void y2kAppBarUndock (juce::Component* window) noexcept
    {
        const HWND hwnd = y2kGetWindowHwnd (window);
        if (hwnd == nullptr) return;

        APPBARDATA abd = {};
        abd.cbSize = sizeof (abd);
        abd.hWnd   = hwnd;
        SHAppBarMessage (ABM_REMOVE, &abd);
    }

    // ==========================================================
    // 多屏几何 —— 一律用「物理像素」的地面真值（Win32）
    //
    // 为什么不能用 JUCE 的 Displays 逻辑表：
    //   混合 DPI 桌面（上屏 150% / 下屏 100% 之类）里，物理矩形之间是有"空洞"的：
    //   DIP 布局相邻的两块屏，物理坐标可能差出上千像素（详见桌面显示设置）。
    //   juce_Displays.cpp 的 updateToLogical() 是靠「物理矩形是否相接」连图的，
    //   且 on-bottom 分支用 `physicalX / 父屏 scale` 求子屏逻辑 x —— 于是
    //   "上下排布 + 缩放不同"时下屏的逻辑矩形会被横向算偏（甚至与主屏重叠），
    //   同一物理点在中缝两侧换算出的逻辑坐标不连续。
    //   后果：
    //     · ComponentDragger 用逻辑鼠标坐标算目标点 → 越过中缝窗口整体瞬移；
    //     · getDisplayForRect 用逻辑交集面积判屏 → 吸附基准线在两屏间翻转。
    //   MonitorFromPoint / GetMonitorInfo 的 rcMonitor / rcWork 是物理像素，
    //   与 DPI 无关，是本场景下唯一稳定的基准。
    // ==========================================================

    struct Y2KMonitorPx
    {
        juce::Rectangle<int> total;   // rcMonitor（物理 px，含任务栏区域）
        juce::Rectangle<int> work;    // rcWork（物理 px，扣任务栏 / AppBar）
        double scale = 1.0;           // 该屏的 DPI 缩放（1.0 / 1.5 ...）
    };

    bool y2kGetCursorPosPx (juce::Point<int>& out) noexcept
    {
        POINT p = {};
        if (GetCursorPos (&p) == FALSE)
            return false;

        out = { (int) p.x, (int) p.y };
        return true;
    }

    // 逻辑表里 topLeftPhysical 始终是正确的物理原点（updateToLogical 覆写逻辑
    // 矩形之前先记录了它），即使逻辑区被算错也能用它反查该屏的 scale。
    const juce::Displays::Display* y2kFindDisplayByPhysicalTopLeft (juce::Point<int> topLeft) noexcept
    {
        const auto& all = juce::Desktop::getInstance().getDisplays().displays;

        for (const auto& d : all)
            if (d.topLeftPhysical == topLeft)
                return &d;

        return nullptr;
    }

    bool y2kFillMonitorPx (HMONITOR mon, Y2KMonitorPx& out) noexcept
    {
        if (mon == nullptr)
            return false;

        MONITORINFO mi = {};
        mi.cbSize = sizeof (mi);
        if (GetMonitorInfo (mon, &mi) == FALSE)
            return false;

        out.total = { (int) mi.rcMonitor.left, (int) mi.rcMonitor.top,
                      (int) (mi.rcMonitor.right  - mi.rcMonitor.left),
                      (int) (mi.rcMonitor.bottom - mi.rcMonitor.top) };
        out.work  = { (int) mi.rcWork.left, (int) mi.rcWork.top,
                      (int) (mi.rcWork.right  - mi.rcWork.left),
                      (int) (mi.rcWork.bottom - mi.rcWork.top) };

        if (const auto* d = y2kFindDisplayByPhysicalTopLeft (out.total.getTopLeft()))
            if (d->scale > 0.1)
                out.scale = d->scale;

        return true;
    }

    bool y2kGetMonitorPxForPoint (juce::Point<int> pt, Y2KMonitorPx& out) noexcept
    {
        POINT p { pt.x, pt.y };
        return y2kFillMonitorPx (MonitorFromPoint (p, MONITOR_DEFAULTTONEAREST), out);
    }

    // 窗口当前所在显示器（MONITOR_DEFAULTTONEAREST：窗口跨屏时取交集更大的那块）。
    //   "把窗口摆到某块屏的整块区域"一律以它为准 —— 与 Windows 自身对顶层窗口的
    //   显示器归属判定一致，也和 AppBar（SHAppBarMessage）用的是同一块屏。
    bool y2kGetMonitorPxForWindow (juce::Component* window, Y2KMonitorPx& out) noexcept
    {
        const HWND hwnd = y2kGetWindowHwnd (window);
        if (hwnd == nullptr)
            return false;

        return y2kFillMonitorPx (MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST), out);
    }

    inline y2k::winfs::RectPx y2kToWinFsRect (juce::Rectangle<int> r) noexcept
    {
        return { r.getX(), r.getY(), r.getWidth(), r.getHeight() };
    }

    inline juce::Rectangle<int> y2kFromWinFsRect (y2k::winfs::RectPx r) noexcept
    {
        return { r.x, r.y, r.w, r.h };
    }

    // 计算 Windows 伪全屏的安全物理目标矩形（始终保持假全屏 / DWM 合成态）：
    //   · 任务栏常显时 mon.work < mon.total → 零 IPC，直接返回 mon.work；
    //   · 自动隐藏任务栏或无任务栏副屏导致 mon.work 覆盖 mon.total 时，沿隐藏任务栏所在边
    //     （默认底边）让出 1 物理像素，在所有背景模式下彻底规避 FSO / Direct Flip 黑屏与弹窗被压。
    juce::Rectangle<int> y2kComputeSafePseudoFullScreenRectPx (const Y2KMonitorPx& mon) noexcept
    {
        const auto work  = y2kToWinFsRect (mon.work);
        const auto total = y2kToWinFsRect (mon.total);
        if (work.isEmpty())
            return {};
        if (! y2k::winfs::rectCoversMonitor (work, total))
            return mon.work;

        const auto edge = y2k::winfs::detectAutoHideTaskbarEdgePx (total);
        return y2kFromWinFsRect (y2k::winfs::computeSafePseudoFullScreenRect (work, total, edge));
    }

    juce::Rectangle<int> y2kAvoidTrueFullScreenRectPx (juce::Rectangle<int> rectPx,
                                                       const Y2KMonitorPx& mon) noexcept
    {
        const auto rect  = y2kToWinFsRect (rectPx);
        const auto total = y2kToWinFsRect (mon.total);
        if (! y2k::winfs::rectCoversMonitor (rect, total))
            return rectPx;

        const auto edge = y2k::winfs::detectAutoHideTaskbarEdgePx (total);
        return y2kFromWinFsRect (y2k::winfs::avoidTrueFullScreenRect (rect, total, edge));
    }

    void y2kReapplyDwmTransparencyIfActive (juce::Component* window) noexcept
    {
        if (window == nullptr || ! PinkXP::isOsWindowTransparentBackdrop())
            return;
        if (const HWND hwnd = y2kGetWindowHwnd (window))
        {
            if ((GetWindowLongPtr (hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) != 0 && ! window->isOpaque())
                y2k::winutil::applyWindowsBorderlessColor (hwnd, true);
            else
                y2k::winutil::applyWindowsDwmTransparency (hwnd, true);
        }
    }

    y2k::winfs::ScreenEdge y2kToWinFsStickEdge (Y2KmeterAudioProcessor::StickEdge edge) noexcept
    {
        using SE = Y2KmeterAudioProcessor::StickEdge;
        switch (edge)
        {
            case SE::bottom: return y2k::winfs::ScreenEdge::bottom;
            case SE::left:   return y2k::winfs::ScreenEdge::left;
            case SE::right:  return y2k::winfs::ScreenEdge::right;
            case SE::top:
            default:         return y2k::winfs::ScreenEdge::top;
        }
    }

    // 非侵入式 Stick 贴边悬浮（不注册 AppBar、不压缩系统桌面工作区 rcWork）：
    //   用于透明覆层 / 透明穿底背景下的 Stick 停靠，避免触发 SPI_SETWORKAREA 挤动桌面图标
    //   和 Godot 等基于屏幕可用工作区定位的桌面挂机游戏。
    bool y2kOverlayStickDock (juce::Component* window, Y2KmeterAudioProcessor::StickEdge edge,
                              juce::Rectangle<int>* outDockedRectPx = nullptr,
                              bool performRawUndock = true) noexcept
    {
        const HWND hwnd = y2kGetWindowHwnd (window);
        if (hwnd == nullptr)
            return false;

        // 先撤销可能存在的旧 AppBar 占位，立即恢复完整桌面工作区
        if (performRawUndock)
            y2kAppBarUndock (window);

        const int thickness = y2kGetWindowThicknessPx (window, edge);
        if (thickness <= 0)
            return false;

        Y2KMonitorPx mon;
        if (! y2kGetMonitorPxForWindow (window, mon) || mon.work.isEmpty())
            return false;

        const auto autoHideEdge = y2k::winfs::detectAutoHideTaskbarEdgePx (y2kToWinFsRect (mon.total));
        const auto targetFsRect = y2k::winfs::computeOverlayStickRectPx (
            y2kToWinFsRect (mon.work),
            y2kToWinFsRect (mon.total),
            y2kToWinFsStickEdge (edge),
            thickness,
            autoHideEdge);
        const auto docked = y2kFromWinFsRect (targetFsRect);
        if (docked.isEmpty())
            return false;

        if (! y2kMoveWindowToRectPx (window, docked))
            return false;

        y2kReapplyDwmTransparencyIfActive (window);

        if (outDockedRectPx != nullptr)
            *outDockedRectPx = docked;

        return true;
    }

    bool y2kDockStickWindow (juce::Component* window, Y2KmeterAudioProcessor::StickEdge edge,
                             bool reserveWorkArea,
                             juce::Rectangle<int>* outDockedRectPx = nullptr) noexcept
    {
        if (reserveWorkArea)
            return y2kAppBarDock (window, edge, outDockedRectPx);
        return y2kOverlayStickDock (window, edge, outDockedRectPx);
    }

    // 调试用屏幕尺寸模拟（Y2KM_SIMULATE_SCREEN）开着时，跳过所有物理像素定位，
    //   保证该调试路径的既有行为不变。
    bool y2kScreenSimulationActive() noexcept
    {
        static const bool on = juce::SystemStats::getEnvironmentVariable ("Y2KM_SIMULATE_SCREEN", {}).isNotEmpty();
        return on;
    }

    // 物理 px → 逻辑 px（该屏 scale）。JUCE 的窗口边界换算就是"逻辑 × 屏 scale"，
    //   所以反向换算不需要（也不能）经过已算错的 Displays 逻辑表。
    inline int y2kPxToLogical (int px, double scale) noexcept
    {
        return juce::roundToInt ((double) px / (scale > 0.1 ? scale : 1.0));
    }

    inline int y2kLogicalToPx (int logical, double scale) noexcept
    {
        return juce::roundToInt ((double) logical * (scale > 0.1 ? scale : 1.0));
    }

    // 只搬位置、不动尺寸：跨 DPI 时 Windows 会按目标屏重新给尺寸
    // （WM_DPICHANGED 的建议矩形），这里若强行写死尺寸会与之互相打架。
    bool y2kMoveWindowToPx (juce::Component* window, juce::Point<int> topLeft) noexcept
    {
        const HWND hwnd = y2kGetWindowHwnd (window);
        if (hwnd == nullptr)
            return false;

        SetWindowPos (hwnd, nullptr, topLeft.x, topLeft.y, 0, 0,
                      SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        return true;
    }

    bool y2kIsRectOnAnyMonitorPx (juce::Rectangle<int> r) noexcept
    {
        RECT rc = { r.getX(), r.getY(), r.getRight(), r.getBottom() };
        return MonitorFromRect (&rc, MONITOR_DEFAULTTONULL) != nullptr;
    }

    // ---- 诊断（默认零开销）：Y2KM_SNAP_DEBUG=1 → %TEMP%\Y2Kmeter_snap_debug.txt ----
    bool y2kSnapDebugEnabled() noexcept
    {
        static const bool on = juce::SystemStats::getEnvironmentVariable ("Y2KM_SNAP_DEBUG", {}) == "1";
        return on;
    }

    void y2kSnapDebug (const juce::String& line) noexcept
    {
        if (! y2kSnapDebugEnabled())
            return;

        static const juce::File f = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                        .getChildFile ("Y2Kmeter_snap_debug.txt");
        f.appendText (line + "\r\n");
    }

    BOOL CALLBACK y2kEnumMonitorProc (HMONITOR hMon, HDC, LPRECT, LPARAM lp)
    {
        auto* out = reinterpret_cast<juce::String*> (lp);
        MONITORINFO mi = {};
        mi.cbSize = sizeof (mi);

        if (GetMonitorInfo (hMon, &mi) != FALSE)
            *out << "  mon total=" << (int) mi.rcMonitor.left << "," << (int) mi.rcMonitor.top
                 << " " << (int) (mi.rcMonitor.right - mi.rcMonitor.left)
                 << "x" << (int) (mi.rcMonitor.bottom - mi.rcMonitor.top)
                 << "  work=" << (int) mi.rcWork.left << "," << (int) mi.rcWork.top
                 << " " << (int) (mi.rcWork.right - mi.rcWork.left)
                 << "x" << (int) (mi.rcWork.bottom - mi.rcWork.top)
                 << (mi.dwFlags & 1 ? "  PRIMARY" : "") << "\n";

        return TRUE;
    }

    void y2kSnapDebugDumpDisplays (const char* reason) noexcept
    {
        if (! y2kSnapDebugEnabled())
            return;

        static bool dumped = false;
        if (dumped)
            return;

        dumped = true;

        juce::String s;
        s << "\r\n=== " << reason << " ===\r\n[JUCE Displays]\r\n";

        for (const auto& d : juce::Desktop::getInstance().getDisplays().displays)
            s << "  scale=" << d.scale
              << " dpi="   << d.dpi
              << " total=" << d.totalArea.toString()
              << " user="  << d.userArea.toString()
              << " physTL=" << d.topLeftPhysical.toString()
              << (d.isMain ? "  MAIN" : "") << "\n";

        s << "[Win32 Monitors]\r\n";
        ::EnumDisplayMonitors (nullptr, nullptr, &y2kEnumMonitorProc, (LPARAM) &s);

        y2kSnapDebug (s);
    }

    // ==========================================================
    // 松手吸附（四边软吸附 + 防止窗口丢失），全程物理像素
    //
    //   基准屏 = 光标所在显示器（Windows 自身的贴边行为也是这个规则）：
    //     · 光标是一个点，永远只属于一块屏，不存在"交集最大"的翻转；
    //     · 窗口跨中缝时，吸附目标线仍然取自用户眼睛所在的那块屏。
    //   顶部回弹只在「标题栏在所有显示器上都不可见」时触发（真正防丢窗口），
    //   不再因为窗口越过中缝就把整块窗口搬下来。
    // ==========================================================
    void y2kSnapWindowToMonitorEdgesPx (juce::Component* window, int titleBarHeightDips) noexcept
    {
        const HWND hwnd = y2kGetWindowHwnd (window);
        if (hwnd == nullptr)
            return;

        RECT wr = {};
        if (GetWindowRect (hwnd, &wr) == FALSE)
            return;

        const juce::Rectangle<int> winRect { (int) wr.left, (int) wr.top,
                                             (int) (wr.right - wr.left),
                                             (int) (wr.bottom - wr.top) };

        juce::Point<int> cursorPx;
        if (! y2kGetCursorPosPx (cursorPx))
            cursorPx = winRect.getCentre();

        Y2KMonitorPx mon;
        if (! y2kGetMonitorPxForPoint (cursorPx, mon))
            return;

        // 8 DIP → 该屏物理像素
        const int thresholdPx = juce::jmax (4, juce::roundToInt (8.0 * mon.scale));

        const int stripH = juce::jmax (1, juce::roundToInt ((double) titleBarHeightDips * mon.scale));
        const auto titleStrip = juce::Rectangle<int> (winRect.getX(), winRect.getY(),
                                                      winRect.getWidth(), stripH);

        juce::String dbg;
        if (y2kSnapDebugEnabled())
            dbg << "snap: win=" << winRect.toString()
                << " cursor=" << cursorPx.toString()
                << " work=" << mon.work.toString()
                << " scale=" << mon.scale;

        // 1) 防丢窗口：标题栏在所有显示器上都不存在时，搬回光标所在屏工作区顶部
        if (! y2kIsRectOnAnyMonitorPx (titleStrip))
        {
            y2kMoveWindowToPx (window, { winRect.getX(), mon.work.getY() });

            if (y2kSnapDebugEnabled())
                y2kSnapDebug (dbg + " -> rebound y=" + juce::String (mon.work.getY()));

            return;
        }

        int x = winRect.getX();
        int y = winRect.getY();

        // 左右：目标屏放得下才吸附（窗口比屏还宽时不把窗口推到屏外）
        if (std::abs (winRect.getX() - mon.work.getX()) <= thresholdPx)
            x = mon.work.getX();
        else if (mon.work.getWidth() >= winRect.getWidth()
                 && std::abs (winRect.getRight() - mon.work.getRight()) <= thresholdPx)
            x = mon.work.getRight() - winRect.getWidth();

        if (std::abs (winRect.getY() - mon.work.getY()) <= thresholdPx)
            y = mon.work.getY();
        else if (mon.work.getHeight() >= winRect.getHeight()
                 && std::abs (winRect.getBottom() - mon.work.getBottom()) <= thresholdPx)
            y = mon.work.getBottom() - winRect.getHeight();

        if (x != winRect.getX() || y != winRect.getY())
        {
            y2kMoveWindowToPx (window, { x, y });

            if (y2kSnapDebugEnabled())
                y2kSnapDebug (dbg + " -> snap " + juce::String (x) + "," + juce::String (y));
        }
        else if (y2kSnapDebugEnabled())
        {
            y2kSnapDebug (dbg + " -> no snap");
        }
    }
} // namespace
#endif

namespace {
    // ---- 诊断构建标识（v3.0.1）----
    //   纯编译期判断、无任何平台 API 依赖，因此必须放在上面的
    //   #if JUCE_WINDOWS 块之外：drawTitleBar / ChromeHiddenOverlay
    //   在 macOS 上同样会调用它。
    //   "能出日志"的构建 = RelWithDebInfo（Y2K_ENABLE_LOGGING）
    //   或显式打开诊断日志的构建（Y2K_DIAG_LOG_DEFAULT_ON=ON）。
    //   这类构建在顶部抬头（drawTitleBar / ChromeHiddenOverlay）的版本号右侧
    //   显示 " debug"，让用户和客服一眼确认装的是诊断包而不是正式包。
    bool y2kIsDiagnosticBuild() noexcept
    {
       #if defined (Y2K_ENABLE_LOGGING) || (defined (Y2K_DIAG_LOG_DEFAULT) && Y2K_DIAG_LOG_DEFAULT)
        return true;
       #else
        return false;
       #endif
    }
} // namespace

// ==========================================================
// 屏幕尺寸模拟（仅开发调试用）
//   环境变量 Y2KM_SIMULATE_SCREEN 格式 "宽x高"（如 "2560x1080" 模拟 21:9、
//   "1280x1024" 模拟 5:4）。设置且解析成功时，所有基于 userArea/totalArea
//   的布局计算改用该虚拟尺寸（原点固定 0,0）；未设置或非法时回退真实屏幕。
//   用于在本地模拟不同分辨率/比例的屏幕，验证布局预设的显示效果。
// ==========================================================
namespace
{
juce::Rectangle<int> resolveDisplayArea (const juce::Rectangle<int>& realArea)
{
    const auto raw = juce::SystemStats::getEnvironmentVariable ("Y2KM_SIMULATE_SCREEN", {});
    if (raw.isEmpty())
        return realArea;

    const int sep = raw.indexOfChar ('x');
    if (sep <= 0)
        return realArea;

    const int w = raw.substring (0, sep).trim().getIntValue();
    const int h = raw.substring (sep + 1).trim().getIntValue();
    if (w < 320 || h < 200)
        return realArea;

    return juce::Rectangle<int> (0, 0, w, h);
}

// ----------------------------------------------------------
// 是否为"横向条"预设（顶部/底部任务条 + 5 套 stick 横条变体）
// ----------------------------------------------------------
bool isHorizontalStripPreset (int presetId)
{
    return presetId == (int) ModuleWorkspace::LayoutPreset::horizontalFull
        || presetId == (int) ModuleWorkspace::LayoutPreset::horizontalBottom
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickBarTranscriber
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickBarPolar
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickBarMixing
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickBarVisuals
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickBarDesk
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickBarBeatmaker
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickBarMastering
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickBarRadio;
}

// ----------------------------------------------------------
// 是否为"竖向侧栏"预设（左侧/右侧任务栏 + stick 侧栏变体）
// ----------------------------------------------------------
bool isVerticalStripPreset (int presetId)
{
    return presetId == (int) ModuleWorkspace::LayoutPreset::verticalLeft
        || presetId == (int) ModuleWorkspace::LayoutPreset::verticalRight
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickSideTranscriber
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickSideFocusedTranscriber
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickSidePolar
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickSideMixing
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickSideDesk
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickSideBeatmaker
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickSideMastering
        || presetId == (int) ModuleWorkspace::LayoutPreset::stickSideVisuals;
}

// 条状/侧栏预设在 stick 下拉 placeholder 里显示的名字（与 ModuleWorkspace 条目文案一致）
juce::String stripPresetLabel (int presetId)
{
    using LP = ModuleWorkspace::LayoutPreset;
    switch ((LP) presetId)
    {
        case LP::stickBarTranscriber:         return "Bar: Transcriber";
        case LP::stickBarPolar:               return "Bar: Polar Stage";
        case LP::stickBarMixing:              return "Bar: Mixing";
        case LP::stickBarVisuals:             return "Bar: Visuals";
        case LP::stickBarDesk:                return "Bar: Desk Companion";
        case LP::stickBarBeatmaker:           return "Bar: Beatmaker";
        case LP::stickBarMastering:           return "Bar: Mastering";
        case LP::stickBarRadio:               return "Bar: Lo-Fi Radio";
        case LP::verticalLeft:
        case LP::verticalRight:               return "Side: Classic";
        case LP::stickSideTranscriber:        return "Side: Transcriber";
        case LP::stickSideFocusedTranscriber: return "Side: Focused Transcriber";
        case LP::stickSidePolar:              return "Side: Polar Stage";
        case LP::stickSideMixing:             return "Side: Mixing";
        case LP::stickSideDesk:               return "Side: Desk Companion";
        case LP::stickSideBeatmaker:          return "Side: Beatmaker";
        case LP::stickSideMastering:          return "Side: Mastering";
        case LP::stickSideVisuals:            return "Side: Visuals";
        default:                              return "Bar: Classic";
    }
}

// ----------------------------------------------------------
// v3.5 全新多场景布局预设表（全部基于现行 17 类存活模块，零退役模块）
//   · 使用归一化坐标 [0..1] 描述模块矩形，应用时通过统一 8px 网格映射函数换算：
//     相邻模块共享同一浮点边界 → 任意分辨率（1080p / 1440p / 4K / 高分屏）均无缝密排、零重叠；
//   · 可选携带最多 3 组现行模块参数种子（如 VU 双针/条模式、波形齿音/双声道、小工具时钟/便签等），
//     每个场景开箱即达最佳观感。
// ----------------------------------------------------------
struct PresetTile
{
    ModuleType  type;
    float       x0, y0, x1, y1;
    const char* p1 = nullptr; double v1 = 0.0;
    const char* p2 = nullptr; double v2 = 0.0;
    const char* p3 = nullptr; double v3 = 0.0;
    const char* p4 = nullptr; double v4 = 0.0;
    const char* p5 = nullptr; double v5 = 0.0;
};

void applyPresetTileParams (ModulePanel& panel, const PresetTile& t)
{
    panel.captureFactoryParamDefaultsIfNeeded();
    // Built-in layout presets allow sticky restore on creation, but preset default tile params
    // (such as TrackCard style=0) must NEVER overwrite the user's saved sticky preferences!
    y2k::ui::ModuleStickyBackup::ScopedWriteSuppress stickyWriteGuard;
    bool touched = false;
    auto apply = [&] (const char* k, double v)
    {
        if (k != nullptr)
        {
            panel.setParamValue (k, v);
            touched = true;
        }
    };
    apply (t.p1, t.v1);
    apply (t.p2, t.v2);
    apply (t.p3, t.v3);
    apply (t.p4, t.v4);
    apply (t.p5, t.v5);
    if (touched)
        panel.refreshControlPanel();
}

struct PresetLayoutSpec
{
    const PresetTile* tiles   = nullptr;
    int               count   = 0;
    int               targetW = 0;   // >0 表示窗口化目标宽；0 表示全屏铺满
    int               targetH = 0;
};

// 1) Default Workspace（1120×680）：清晰双行平铺，零重叠，独立版 & DAW 通用
static const PresetTile kPresetDefaultWorkspace[] =
{
    { ModuleType::spectrum,     0.00f, 0.00f, 0.46f, 0.52f },
    { ModuleType::waveform,     0.46f, 0.00f, 0.78f, 0.52f },
    { ModuleType::vuMeter,      0.78f, 0.00f, 1.00f, 0.52f, "channels", 1.0 },
    { ModuleType::loudness,     0.00f, 0.52f, 0.25f, 1.00f },
    { ModuleType::stereoField,  0.25f, 0.52f, 0.48f, 1.00f },
    { ModuleType::oscilloscope, 0.48f, 0.52f, 0.73f, 1.00f, "displayMode", 0.0 },
    { ModuleType::spectrogram,  0.73f, 0.52f, 1.00f, 1.00f, "shaper", 1.0 }
};

// 2) Compact Mini Bar（960×248）：精简悬浮条，不占满屏宽
static const PresetTile kPresetCompactMiniBar[] =
{
    { ModuleType::vuMeter,  0.00f, 0.00f, 0.22f, 1.00f, "channels", 1.0 },
    { ModuleType::spectrum, 0.22f, 0.00f, 0.56f, 1.00f },
    { ModuleType::loudness, 0.56f, 0.00f, 0.74f, 1.00f, "style", 1.0 },
    { ModuleType::waveform, 0.74f, 0.00f, 1.00f, 1.00f }
};

// 3) Desktop Companion（1360×720）：桌面日常伴侣（电脑状态 + 时钟 + 便签 + 音频 + MilkDrop）
static const PresetTile kPresetDesktopCompanion[] =
{
    { ModuleType::systemMonitor, 0.00f, 0.00f, 0.30f, 0.65f },
    { ModuleType::utility,       0.00f, 0.65f, 0.30f, 1.00f, "tool", 5.0 },  // Clock
    { ModuleType::spectrum,      0.30f, 0.00f, 0.74f, 0.46f },
    { ModuleType::milkdrop,      0.30f, 0.46f, 0.74f, 1.00f },
    { ModuleType::vuMeter,       0.74f, 0.00f, 1.00f, 0.34f, "channels", 1.0 },
    { ModuleType::waveform,      0.74f, 0.34f, 1.00f, 0.66f },
    { ModuleType::utility,       0.74f, 0.66f, 1.00f, 1.00f, "tool", 6.0 }   // Notes
};

// 4) Mixing Console（1440×800）：专业双行混音工作台
static const PresetTile kPresetMixingConsole[] =
{
    { ModuleType::spectrum,    0.00f, 0.00f, 0.44f, 0.52f },
    { ModuleType::spectrogram, 0.44f, 0.00f, 0.74f, 0.52f, "shaper", 1.0 },
    { ModuleType::waveform,    0.74f, 0.00f, 1.00f, 0.52f },
    { ModuleType::loudness,    0.00f, 0.52f, 0.21f, 1.00f },
    { ModuleType::vuMeter,     0.21f, 0.52f, 0.40f, 1.00f, "channels", 1.0 },
    { ModuleType::phase,       0.40f, 0.52f, 0.60f, 1.00f },
    { ModuleType::stereoMap,   0.60f, 0.52f, 0.80f, 1.00f, "mode", 0.0 },
    { ModuleType::dynamics,    0.80f, 0.52f, 1.00f, 1.00f }
};

// 5) Mastering & Broadcast（1440×780）：母带与广播响度合规
static const PresetTile kPresetMasteringBroadcast[] =
{
    { ModuleType::loudness,  0.00f, 0.00f, 0.34f, 0.48f, "style", 1.0 },
    { ModuleType::dynamics,  0.34f, 0.00f, 0.68f, 0.48f },
    { ModuleType::vuMeter,   0.68f, 0.00f, 1.00f, 0.48f, "meterType", 1.0, "channels", 1.0 },
    { ModuleType::spectrum,  0.00f, 0.48f, 0.38f, 1.00f },
    { ModuleType::phase,     0.38f, 0.48f, 0.60f, 1.00f },
    { ModuleType::stereoMap, 0.60f, 0.48f, 0.82f, 1.00f, "mode", 1.0 },  // Mono check
    { ModuleType::waveform,  0.82f, 0.48f, 1.00f, 1.00f, "colorSource", 1.0 }
};

// 6) Vocal & Podcast（1280×680）：响度着色波形 + 频谱 + 32-bit 录音 + 响度/复古表 + 调性 + 秒表（禁用齿音模式）
static const PresetTile kPresetVocalPodcast[] =
{
    { ModuleType::waveform, 0.00f, 0.00f, 0.48f, 0.52f, "colorSource", 1.0 }, // Loudness colour (no sibilance)
    { ModuleType::spectrum, 0.48f, 0.00f, 0.82f, 0.52f },
    { ModuleType::recorder, 0.82f, 0.00f, 1.00f, 0.52f },
    { ModuleType::loudness, 0.00f, 0.52f, 0.30f, 1.00f },
    { ModuleType::vuMeter,  0.30f, 0.52f, 0.56f, 1.00f, "meterType", 0.0, "needleDialStyle", 3.0 },
    { ModuleType::tempoKey, 0.56f, 0.52f, 0.80f, 1.00f },
    { ModuleType::utility,  0.80f, 0.52f, 1.00f, 1.00f, "tool", 2.0 }         // Stopwatch
};

// 7) DJ & Beat Analysis（1280×720）：BPM/调性 + 双声道波形 + 双针 VU + 柱状频谱 + 雷达 + 赛博全息网格 3D 语谱（自动环绕）
static const PresetTile kPresetDjBeatLive[] =
{
    { ModuleType::tempoKey,      0.00f, 0.00f, 0.28f, 0.48f },
    { ModuleType::waveform,      0.28f, 0.00f, 0.74f, 0.48f, "dual", 1.0, "colorSource", 0.0 },
    { ModuleType::vuMeter,       0.74f, 0.00f, 1.00f, 0.48f, "meterType", 0.0, "needleDialStyle", 2.0, "channels", 1.0 },
    { ModuleType::spectrum,      0.00f, 0.48f, 0.40f, 1.00f, "fillStyle", 4.0 },
    { ModuleType::stereoField,   0.40f, 0.48f, 0.64f, 1.00f },
    { ModuleType::spectrogram3d, 0.64f, 0.48f, 1.00f, 1.00f,
      "renderStyle", 3.0, "cameraPreset", 5.0, "colourMode", 1.0, "heightScale", 1.25, "slope", 3.5 }
};

// 8) Stream / OBS Overlay（1200×280）：极简直播挂件条（VU + 频谱 + 波形 + 极坐标声环，适配绿幕 / 透明覆层）
static const PresetTile kPresetStreamOverlay[] =
{
    { ModuleType::vuMeter,     0.00f, 0.00f, 0.22f, 1.00f, "channels", 1.0 },
    { ModuleType::spectrum,    0.22f, 0.00f, 0.56f, 1.00f },
    { ModuleType::waveform,    0.56f, 0.00f, 0.80f, 1.00f },
    { ModuleType::visualStage, 0.80f, 0.00f, 1.00f, 1.00f, "polar_mode", 0.0, "polar_color", 0.0 }
};

// Polar Stage & Transcriber: Transcriber + 4 Polar Radar modes side-by-side (1440x820)
static const PresetTile kPresetLabShowcase[] =
{
    { ModuleType::harmonicRoll, 0.00f, 0.00f, 0.50f, 0.52f },
    { ModuleType::visualStage,  0.50f, 0.00f, 0.76f, 0.52f, "polar_mode", 0.0, "polar_mirror", 0.0, "polar_color", 0.0 },
    { ModuleType::visualStage,  0.76f, 0.00f, 1.00f, 0.52f, "polar_mode", 5.0, "polar_folds",  1.0, "polar_color", 1.0 },
    { ModuleType::visualStage,  0.00f, 0.52f, 0.46f, 1.00f, "polar_mode", 6.0, "polar_bars",   2.0, "polar_color", 1.0 },
    { ModuleType::visualStage,  0.46f, 0.52f, 1.00f, 1.00f, "polar_mode", 7.0, "polar_folds",  1.0, "polar_color", 0.0 }
};

// 9) Music Visualizer (MV)（全屏）：顶部星尘悬浮 3D + 5 模块视觉监测条 + 下方超大跟随主题色 MilkDrop 舞台
static const PresetTile kPresetMusicVisualizerMv[] =
{
    { ModuleType::spectrogram3d, 0.00f, 0.00f, 0.22f, 0.22f,
      "renderStyle", 4.0, "cameraPreset", 5.0, "colourMode", 1.0, "silkFlow", 75.0, "showLabels", 0.0 },
    { ModuleType::vuMeter,       0.22f, 0.00f, 0.34f, 0.22f, "channels", 1.0 },
    { ModuleType::spectrum,      0.34f, 0.00f, 0.54f, 0.22f },
    { ModuleType::stereoField,   0.54f, 0.00f, 0.68f, 0.22f },
    { ModuleType::waveform,      0.68f, 0.00f, 0.86f, 0.22f },
    { ModuleType::tempoKey,      0.86f, 0.00f, 1.00f, 0.22f },
    { ModuleType::milkdrop,      0.00f, 0.22f, 1.00f, 1.00f }
};

// 10) Pure MilkDrop（全屏）：单模块沉浸舞台
static const PresetTile kPresetOnlyMilkdrop[] =
{
    { ModuleType::milkdrop, 0.00f, 0.00f, 1.00f, 1.00f }
};

// 11) Full: Deep Analysis（全屏）：12 块工程级频谱/语谱/声像/相位/动态全景分析墙
static const PresetTile kPresetFullDeepAnalysis[] =
{
    // 左侧 64%：频谱 + 2D/3D 语谱（立体山峦自动环绕）+ 声像/单声道兼容双视图
    { ModuleType::spectrum,      0.00f, 0.00f, 0.64f, 0.34f },
    { ModuleType::spectrogram,   0.00f, 0.34f, 0.32f, 0.68f, "shaper", 1.0 },
    { ModuleType::spectrogram3d, 0.32f, 0.34f, 0.64f, 0.68f,
      "renderStyle", 0.0, "cameraPreset", 5.0, "fftMode", 0.0, "heightScale", 1.15, "slope", 3.0 },
    { ModuleType::stereoMap,     0.00f, 0.68f, 0.32f, 1.00f, "mode", 0.0 },
    { ModuleType::stereoMap,     0.32f, 0.68f, 0.64f, 1.00f, "mode", 1.0 },
    // 右侧 36%：双声道波形 + 响度/动态 + 相位/示波 X-Y + VU/调性
    { ModuleType::waveform,      0.64f, 0.00f, 1.00f, 0.26f, "dual", 1.0 },
    { ModuleType::loudness,      0.64f, 0.26f, 0.82f, 0.56f },
    { ModuleType::dynamics,      0.82f, 0.26f, 1.00f, 0.56f },
    { ModuleType::phase,         0.64f, 0.56f, 0.82f, 0.78f },
    { ModuleType::oscilloscope,  0.82f, 0.56f, 1.00f, 0.78f, "displayMode", 1.0 },
    { ModuleType::vuMeter,       0.64f, 0.78f, 0.82f, 1.00f, "channels", 1.0 },
    { ModuleType::tempoKey,      0.82f, 0.78f, 1.00f, 1.00f }
};

// 12) Full: All-in-One（全屏）：1:1 复刻「全模块工作台」17 块布局与全部模块显示设置（覆盖全部 16 类功能模块）
//     参考画布 2560×1328（精确归一化边界，在 2560×1328 逐像素还原，其余分辨率自动 8px 网格无缝密排）
static const PresetTile kPresetFullAllInOne[] =
{
    // 第 1 行（y: 0..320）：电脑状态 + 双弧立体声 VU + 响度 + 动态 + 调性 + 模拟指针时钟
    { ModuleType::systemMonitor,    0.0f / 2560.0f,    0.0f / 1328.0f,  560.0f / 2560.0f,  320.0f / 1328.0f },
    { ModuleType::vuMeter,        560.0f / 2560.0f,    0.0f / 1328.0f,  944.0f / 2560.0f,  320.0f / 1328.0f,
      "meterType", 0.0, "needleDialStyle", 2.0, "channels", 1.0, "needleShape", 1.0, "scaleRange", 1.0 },
    { ModuleType::loudness,       944.0f / 2560.0f,    0.0f / 1328.0f, 1384.0f / 2560.0f,  320.0f / 1328.0f,
      "style", 0.0, "itemTp", 0.0 },
    { ModuleType::dynamics,      1384.0f / 2560.0f,    0.0f / 1328.0f, 1840.0f / 2560.0f,  320.0f / 1328.0f },
    { ModuleType::tempoKey,      1840.0f / 2560.0f,    0.0f / 1328.0f, 2224.0f / 2560.0f,  320.0f / 1328.0f },
    { ModuleType::utility,       2224.0f / 2560.0f,    0.0f / 1328.0f, 2560.0f / 2560.0f,  320.0f / 1328.0f,
      "tool", 5.0, "clkStyle", 1.0, "clk24h", 1.0, "clkSeconds", 1.0, "clkDate", 1.0 },
    // 第 2 行（y: 320..608）：对称镜像中侧频谱 + 响度着色波形历史 + 双声道示波器波形
    { ModuleType::spectrum,         0.0f / 2560.0f,  320.0f / 1328.0f, 1072.0f / 2560.0f,  608.0f / 1328.0f,
      "fillStyle", 6.0, "channel", 1.0, "curve", 1.0, "peakHold", 0.0 },
    { ModuleType::waveform,      1072.0f / 2560.0f,  320.0f / 1328.0f, 1840.0f / 2560.0f,  608.0f / 1328.0f,
      "colorSource", 1.0, "dual", 0.0 },
    { ModuleType::oscilloscope,  1840.0f / 2560.0f,  320.0f / 1328.0f, 2560.0f / 2560.0f,  608.0f / 1328.0f,
      "displayMode", 0.0, "waveSyncMode", 0.0, "waveChannel", 2.0 },
    // 第 3 行（y: 608..952）：更锐 2D 语谱 + 3D 语谱 + 分频染色相位 + 径向渐变李萨如 + 录音机
    { ModuleType::spectrogram,      0.0f / 2560.0f,  608.0f / 1328.0f,  720.0f / 2560.0f,  952.0f / 1328.0f,
      "shaper", 2.0 },
    { ModuleType::spectrogram3d,  720.0f / 2560.0f,  608.0f / 1328.0f, 1384.0f / 2560.0f,  952.0f / 1328.0f,
      "renderStyle", 1.0, "cameraPreset", 5.0, "colourMode", 1.0, "silkFlow", 65.0, "slope", 3.0 },
    { ModuleType::phase,         1384.0f / 2560.0f,  608.0f / 1328.0f, 1840.0f / 2560.0f,  952.0f / 1328.0f,
      "bandColour", 1.0 },
    { ModuleType::oscilloscope,  1840.0f / 2560.0f,  608.0f / 1328.0f, 2272.0f / 2560.0f,  952.0f / 1328.0f,
      "displayMode", 2.0, "gradientColour", 1.0 },
    { ModuleType::recorder,      2272.0f / 2560.0f,  608.0f / 1328.0f, 2560.0f / 2560.0f,  952.0f / 1328.0f },
    // 第 4 行（y: 952..1328）：分频染色立体声场 + 频段声像 + 宽幅 MilkDrop
    { ModuleType::stereoField,      0.0f / 2560.0f,  952.0f / 1328.0f,  616.0f / 2560.0f, 1328.0f / 1328.0f,
      "bandColour", 1.0 },
    { ModuleType::stereoMap,      616.0f / 2560.0f,  952.0f / 1328.0f, 1280.0f / 2560.0f, 1328.0f / 1328.0f,
      "mode", 0.0 },
    { ModuleType::milkdrop,      1280.0f / 2560.0f,  952.0f / 1328.0f, 2560.0f / 2560.0f, 1328.0f / 1328.0f }
};

// 13) Full: Center Stage（全屏）：中央舞台三栏对称全模块（16 块覆盖全部 16 类功能模块）
//     居中超大 MilkDrop + 能量幕频谱 + 波形/示波；左翼硬件/响度/动态/2D+3D 语谱；右翼双弧 VU/时钟/调性/录音/声场
static const PresetTile kPresetFullCenterStage[] =
{
    // 左翼（0.00..0.26）
    { ModuleType::systemMonitor, 0.00f, 0.00f, 0.26f, 0.24f, "style", 0.0 },
    { ModuleType::loudness,      0.00f, 0.24f, 0.13f, 0.46f, "style", 0.0 },
    { ModuleType::dynamics,      0.13f, 0.24f, 0.26f, 0.46f },
    { ModuleType::spectrogram,   0.00f, 0.46f, 0.26f, 0.70f, "shaper", 2.0 },
    { ModuleType::spectrogram3d, 0.00f, 0.70f, 0.26f, 1.00f,
      "renderStyle", 5.0, "cameraPreset", 5.0, "colourMode", 0.0, "heightScale", 1.20, "slope", 3.5 },
    // 中央主塔（0.26..0.74）
    { ModuleType::milkdrop,      0.26f, 0.00f, 0.74f, 0.48f },
    { ModuleType::spectrum,      0.26f, 0.48f, 0.74f, 0.74f, "fillStyle", 4.0, "channel", 1.0 },
    { ModuleType::waveform,      0.26f, 0.74f, 0.55f, 1.00f, "colorSource", 1.0, "dual", 1.0 },
    { ModuleType::oscilloscope,  0.55f, 0.74f, 0.74f, 1.00f, "displayMode", 0.0, "waveChannel", 2.0 },
    // 右翼（0.74..1.00）
    { ModuleType::vuMeter,       0.74f, 0.00f, 0.87f, 0.24f, "meterType", 0.0, "needleDialStyle", 2.0, "channels", 1.0 },
    { ModuleType::utility,       0.87f, 0.00f, 1.00f, 0.24f, "tool", 5.0, "clkStyle", 1.0 },
    { ModuleType::tempoKey,      0.74f, 0.24f, 0.88f, 0.48f, "keyNotation", 2.0 },
    { ModuleType::recorder,      0.88f, 0.24f, 1.00f, 0.48f },
    { ModuleType::phase,         0.74f, 0.48f, 0.87f, 0.74f, "bandColour", 1.0 },
    { ModuleType::stereoField,   0.87f, 0.48f, 1.00f, 0.74f, "gradientColour", 1.0, "dotShape", 1.0 },
    { ModuleType::stereoMap,     0.74f, 0.74f, 1.00f, 1.00f, "mode", 0.0, "style", 1.0 }
};

// 14) Full: Studio Master Wall（全屏）：母带全景监听墙（17 块覆盖全部 15 类分析与工具模块，双声像 + 双示波）
static const PresetTile kPresetFullStudioMasterWall[] =
{
    // 第 1 行：条形 VU + 大字响度(-14) + 条形动态 + 调性 + 条形电脑状态 + 音频换算
    { ModuleType::vuMeter,       0.00f, 0.00f, 0.20f, 0.24f, "meterType", 1.0, "barDialStyle", 0.0, "channels", 1.0 },
    { ModuleType::loudness,      0.20f, 0.00f, 0.38f, 0.24f, "style", 1.0, "targetLufs", 3.0 },
    { ModuleType::dynamics,      0.38f, 0.00f, 0.56f, 0.24f, "style", 1.0 },
    { ModuleType::tempoKey,      0.56f, 0.00f, 0.71f, 0.24f },
    { ModuleType::systemMonitor, 0.71f, 0.00f, 0.88f, 0.24f, "style", 1.0 },
    { ModuleType::utility,       0.88f, 0.00f, 1.00f, 0.24f, "tool", 4.0 },
    // 第 2 行：宽幅中侧峰值频谱 + 双声道 RMS 波形 + 录音机
    { ModuleType::spectrum,      0.00f, 0.24f, 0.54f, 0.54f, "fillStyle", 0.0, "channel", 1.0, "peakHold", 1.0, "curve", 1.0 },
    { ModuleType::waveform,      0.54f, 0.24f, 0.86f, 0.54f, "dual", 1.0, "colorSource", 0.0, "showRms", 1.0 },
    { ModuleType::recorder,      0.86f, 0.24f, 1.00f, 0.54f },
    // 第 3 行：更锐 Magma 2D 语谱 + Magma 8K 立体山峦 3D 语谱（自动环绕）+ 填充波形示波 + 分频 X-Y 示波
    { ModuleType::spectrogram,   0.00f, 0.54f, 0.34f, 0.78f, "shaper", 2.0, "colour", 4.0 },
    { ModuleType::spectrogram3d, 0.34f, 0.54f, 0.64f, 0.78f,
      "renderStyle", 0.0, "cameraPreset", 5.0, "colourMode", 4.0, "fftMode", 3.0, "slope", 3.0 },
    { ModuleType::oscilloscope,  0.64f, 0.54f, 0.84f, 0.78f, "displayMode", 0.0, "waveChannel", 2.0, "fillWave", 1.0 },
    { ModuleType::oscilloscope,  0.84f, 0.54f, 1.00f, 0.78f, "displayMode", 1.0, "bandColour", 1.0 },
    // 第 4 行：分频相位 + 分频声场雷达 + 声像分布 + 单声道兼容检查
    { ModuleType::phase,         0.00f, 0.78f, 0.22f, 1.00f, "bandColour", 1.0 },
    { ModuleType::stereoField,   0.22f, 0.78f, 0.44f, 1.00f, "bandColour", 1.0 },
    { ModuleType::stereoMap,     0.44f, 0.78f, 0.72f, 1.00f, "mode", 0.0, "style", 1.0, "peakHold", 1.0 },
    { ModuleType::stereoMap,     0.72f, 0.78f, 1.00f, 1.00f, "mode", 1.0, "style", 1.0, "peakHold", 1.0 }
};

// 15) Full: Cyber Cockpit（全屏）：赛博驾驶舱全模块（17 块覆盖全部 16 类功能模块）
//     左半视觉瀑布墙（大 MilkDrop + LED 砖柱频谱 + 对称波形 + 向上 2D 语谱 + 3D 语谱）；右半四行遥测驾驶舱
static const PresetTile kPresetFullCyberCockpit[] =
{
    // 左半视觉瀑布墙（0.00..0.56）
    { ModuleType::milkdrop,      0.00f, 0.00f, 0.56f, 0.44f },
    { ModuleType::spectrum,      0.00f, 0.44f, 0.34f, 0.70f, "fillStyle", 5.0, "barBands", 1.0, "peakHold", 1.0 },
    { ModuleType::waveform,      0.34f, 0.44f, 0.56f, 0.70f, "symmetric", 1.0, "colorSource", 1.0 },
    { ModuleType::spectrogram,   0.00f, 0.70f, 0.26f, 1.00f, "shaper", 2.0, "direction", 2.0 },
    { ModuleType::spectrogram3d, 0.26f, 0.70f, 0.56f, 1.00f,
      "renderStyle", 3.0, "cameraPreset", 5.0, "colourMode", 1.0, "heightScale", 1.35, "slope", 4.0 },
    // 右半四行遥测驾驶舱（0.56..1.00）
    { ModuleType::systemMonitor, 0.56f, 0.00f, 0.78f, 0.24f, "style", 0.0 },
    { ModuleType::vuMeter,       0.78f, 0.00f, 1.00f, 0.24f, "meterType", 1.0, "barDialStyle", 2.0, "channels", 1.0 },
    { ModuleType::loudness,      0.56f, 0.24f, 0.70f, 0.48f, "style", 0.0 },
    { ModuleType::dynamics,      0.70f, 0.24f, 0.85f, 0.48f },
    { ModuleType::tempoKey,      0.85f, 0.24f, 1.00f, 0.48f, "keyNotation", 2.0 },
    { ModuleType::oscilloscope,  0.56f, 0.48f, 0.71f, 0.74f, "displayMode", 0.0, "waveSyncMode", 0.0, "pitchCycle", 1.0, "lineWidth", 2.0 },
    { ModuleType::oscilloscope,  0.71f, 0.48f, 0.86f, 0.74f, "displayMode", 2.0, "gradientColour", 1.0 },
    { ModuleType::recorder,      0.86f, 0.48f, 1.00f, 0.74f },
    { ModuleType::phase,         0.56f, 0.74f, 0.67f, 1.00f, "gradientColour", 1.0 },
    { ModuleType::stereoField,   0.67f, 0.74f, 0.78f, 1.00f, "gradientColour", 1.0, "dotShape", 1.0 },
    { ModuleType::stereoMap,     0.78f, 0.74f, 0.90f, 1.00f, "mode", 0.0, "style", 2.0 },
    { ModuleType::utility,       0.90f, 0.74f, 1.00f, 1.00f, "tool", 5.0, "clkStyle", 0.0 }
};

// 16) Full: Producer Desk Wall（全屏）：制作人桌面全能墙（18 块覆盖全部 16 类功能模块 + 时钟/便签双工具）
//     顶部宽频谱+双声道波形+复古 VU；中部 2D/3D 语谱+MilkDrop+曲线硬件监控；下两行全套声场/双示波/录音/时钟/便签
static const PresetTile kPresetFullProducerDeskWall[] =
{
    // 第 1 行（0.00..0.26）：辉光左右频谱 + 双声道 RMS 波形 + 复古立体声 VU
    { ModuleType::spectrum,      0.00f, 0.00f, 0.44f, 0.26f, "fillStyle", 3.0, "channel", 2.0, "peakHold", 1.0 },
    { ModuleType::waveform,      0.44f, 0.00f, 0.78f, 0.26f, "colorSource", 0.0, "dual", 1.0, "showRms", 1.0 },
    { ModuleType::vuMeter,       0.78f, 0.00f, 1.00f, 0.26f, "meterType", 0.0, "needleDialStyle", 1.0, "channels", 1.0 },
    // 第 2 行（0.26..0.56）：2D/3D 脉冲波脊语谱（自动环绕）+ MilkDrop 舞台 + 历史曲线电脑状态
    { ModuleType::spectrogram,   0.00f, 0.26f, 0.22f, 0.56f, "shaper", 2.0 },
    { ModuleType::spectrogram3d, 0.22f, 0.26f, 0.46f, 0.56f,
      "renderStyle", 2.0, "cameraPreset", 5.0, "colourMode", 0.0, "heightScale", 1.25, "slope", 3.5 },
    { ModuleType::milkdrop,      0.46f, 0.26f, 0.80f, 0.56f },
    { ModuleType::systemMonitor, 0.80f, 0.26f, 1.00f, 0.56f, "style", 2.0 },
    // 第 3 行（0.56..0.78）：响度 + 动态 + 相位 + 立体声场 + 频段声像 + 李萨如示波
    { ModuleType::loudness,      0.00f, 0.56f, 0.15f, 0.78f, "style", 0.0 },
    { ModuleType::dynamics,      0.15f, 0.56f, 0.31f, 0.78f },
    { ModuleType::phase,         0.31f, 0.56f, 0.47f, 0.78f, "bandColour", 1.0 },
    { ModuleType::stereoField,   0.47f, 0.56f, 0.62f, 0.78f, "bandColour", 1.0 },
    { ModuleType::stereoMap,     0.62f, 0.56f, 0.80f, 0.78f, "mode", 0.0, "style", 0.0 },
    { ModuleType::oscilloscope,  0.80f, 0.56f, 1.00f, 0.78f, "displayMode", 2.0, "gradientColour", 1.0 },
    // 第 4 行（0.78..1.00）：波形示波 + BPM/调性 + 录音机 + 数字时钟 + 便签
    { ModuleType::oscilloscope,  0.00f, 0.78f, 0.24f, 1.00f, "displayMode", 0.0, "waveChannel", 2.0 },
    { ModuleType::tempoKey,      0.24f, 0.78f, 0.42f, 1.00f, "keyNotation", 2.0 },
    { ModuleType::recorder,      0.42f, 0.78f, 0.56f, 1.00f },
    { ModuleType::utility,       0.56f, 0.78f, 0.76f, 1.00f, "tool", 5.0, "clkStyle", 0.0 },
    { ModuleType::utility,       0.76f, 0.78f, 1.00f, 1.00f, "tool", 6.0 }
};

// 横向任务条 / Stick 吸附条（4 套，全部基于现行存活模块）
static const PresetTile kStripClassic[] =
{
    { ModuleType::spectrogram3d, 0.00f, 0.00f, 0.17f, 1.00f,
      "renderStyle", 5.0, "cameraPreset", 5.0, "colourMode", 1.0, "zoom", 1.10, "showLabels", 0.0 },
    { ModuleType::loudness,      0.17f, 0.00f, 0.27f, 1.00f, "style", 1.0 },
    { ModuleType::vuMeter,       0.27f, 0.00f, 0.38f, 1.00f, "channels", 1.0 },
    { ModuleType::stereoField,   0.38f, 0.00f, 0.49f, 1.00f },
    { ModuleType::spectrum,      0.49f, 0.00f, 0.69f, 1.00f },
    { ModuleType::oscilloscope,  0.69f, 0.00f, 0.81f, 1.00f, "displayMode", 0.0 },
    { ModuleType::waveform,      0.81f, 0.00f, 1.00f, 1.00f }
};

static const PresetTile kStripMixing[] =
{
    { ModuleType::spectrogram, 0.00f, 0.00f, 0.14f, 1.00f, "shaper", 1.0 },
    { ModuleType::loudness,    0.14f, 0.00f, 0.24f, 1.00f },
    { ModuleType::vuMeter,     0.24f, 0.00f, 0.36f, 1.00f, "channels", 1.0 },
    { ModuleType::phase,       0.36f, 0.00f, 0.48f, 1.00f },
    { ModuleType::spectrum,    0.48f, 0.00f, 0.68f, 1.00f },
    { ModuleType::stereoMap,   0.68f, 0.00f, 0.82f, 1.00f, "mode", 0.0 },
    { ModuleType::waveform,    0.82f, 0.00f, 1.00f, 1.00f }
};

static const PresetTile kStripVisuals[] =
{
    { ModuleType::spectrogram, 0.00f, 0.00f, 0.13f, 1.00f, "shaper", 1.0 },
    { ModuleType::vuMeter,     0.13f, 0.00f, 0.24f, 1.00f, "channels", 1.0 },
    { ModuleType::milkdrop,    0.24f, 0.00f, 0.54f, 1.00f },
    { ModuleType::spectrum,    0.54f, 0.00f, 0.72f, 1.00f },
    { ModuleType::tempoKey,    0.72f, 0.00f, 0.84f, 1.00f },
    { ModuleType::waveform,    0.84f, 0.00f, 1.00f, 1.00f }
};

static const PresetTile kStripDeskCompanion[] =
{
    { ModuleType::systemMonitor, 0.00f, 0.00f, 0.20f, 1.00f },
    { ModuleType::utility,       0.20f, 0.00f, 0.32f, 1.00f, "tool", 5.0 },
    { ModuleType::vuMeter,       0.32f, 0.00f, 0.44f, 1.00f, "channels", 1.0 },
    { ModuleType::spectrum,      0.44f, 0.00f, 0.68f, 1.00f },
    { ModuleType::tempoKey,      0.68f, 0.00f, 0.81f, 1.00f },
    { ModuleType::waveform,      0.81f, 0.00f, 1.00f, 1.00f }
};

static const PresetTile kStripTranscriber[] =
{
    { ModuleType::harmonicRoll, 0.00f, 0.00f, 0.38f, 1.00f },
    { ModuleType::visualStage,  0.38f, 0.00f, 0.52f, 1.00f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::spectrum,     0.52f, 0.00f, 0.72f, 1.00f },
    { ModuleType::tempoKey,     0.72f, 0.00f, 0.84f, 1.00f },
    { ModuleType::vuMeter,      0.84f, 0.00f, 1.00f, 1.00f, "channels", 1.0 }
};

static const PresetTile kStripPolar[] =
{
    { ModuleType::visualStage,  0.00f, 0.00f, 0.15f, 1.00f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::visualStage,  0.15f, 0.00f, 0.30f, 1.00f, "polar_mode", 2.0, "polar_color", 1.0 },
    { ModuleType::spectrum,     0.30f, 0.00f, 0.54f, 1.00f },
    { ModuleType::harmonicRoll, 0.54f, 0.00f, 0.76f, 1.00f, "itemRoll", 1.0, "itemWheel", 0.0, "itemTuner", 1.0 },
    { ModuleType::wovenScope,   0.76f, 0.00f, 0.90f, 1.00f },
    { ModuleType::vuMeter,      0.90f, 0.00f, 1.00f, 1.00f, "channels", 1.0 }
};

// 竖向侧栏 / 左・右 Stick 吸附专用预设（5 套，面向 360px × 屏幕高竖排比例）
static const PresetTile kSideClassic[] =
{
    { ModuleType::vuMeter,     0.00f, 0.00f, 1.00f, 0.16f, "channels", 1.0 },
    { ModuleType::spectrum,    0.00f, 0.16f, 1.00f, 0.36f },
    { ModuleType::loudness,    0.00f, 0.36f, 1.00f, 0.52f, "style", 1.0 },
    { ModuleType::stereoField, 0.00f, 0.52f, 1.00f, 0.70f },
    { ModuleType::waveform,    0.00f, 0.70f, 1.00f, 0.86f },
    { ModuleType::tempoKey,    0.00f, 0.86f, 1.00f, 1.00f }
};

static const PresetTile kSideTranscriber[] =
{
    { ModuleType::harmonicRoll, 0.00f, 0.00f, 1.00f, 0.44f },
    { ModuleType::visualStage,  0.00f, 0.44f, 1.00f, 0.68f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::spectrum,     0.00f, 0.68f, 1.00f, 0.84f },
    { ModuleType::vuMeter,      0.00f, 0.84f, 1.00f, 1.00f, "channels", 1.0 }
};

static const PresetTile kSidePolar[] =
{
    { ModuleType::visualStage, 0.00f, 0.00f, 1.00f, 0.30f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::visualStage, 0.00f, 0.30f, 1.00f, 0.58f, "polar_mode", 2.0, "polar_color", 1.0 },
    { ModuleType::spectrum,    0.00f, 0.58f, 1.00f, 0.76f },
    { ModuleType::wovenScope,  0.00f, 0.76f, 1.00f, 0.90f },
    { ModuleType::vuMeter,     0.00f, 0.90f, 1.00f, 1.00f, "channels", 1.0 }
};

static const PresetTile kSideMixing[] =
{
    { ModuleType::spectrum,  0.00f, 0.00f, 1.00f, 0.20f },
    { ModuleType::loudness,  0.00f, 0.20f, 1.00f, 0.36f },
    { ModuleType::dynamics,  0.00f, 0.36f, 1.00f, 0.52f },
    { ModuleType::phase,     0.00f, 0.52f, 1.00f, 0.68f },
    { ModuleType::stereoMap, 0.00f, 0.68f, 1.00f, 0.84f, "mode", 0.0 },
    { ModuleType::vuMeter,   0.00f, 0.84f, 1.00f, 1.00f, "channels", 1.0 }
};

static const PresetTile kSideDeskCompanion[] =
{
    { ModuleType::systemMonitor, 0.00f, 0.00f, 1.00f, 0.28f },
    { ModuleType::utility,       0.00f, 0.28f, 1.00f, 0.44f, "tool", 5.0 },
    { ModuleType::visualStage,   0.00f, 0.44f, 1.00f, 0.66f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::spectrum,      0.00f, 0.66f, 1.00f, 0.82f },
    { ModuleType::utility,       0.00f, 0.82f, 1.00f, 1.00f, "tool", 6.0 }
};

// 17) Transcriber Studio（1440×800）：扒谱编曲工作室
static const PresetTile kPresetTranscriberStudio[] =
{
    { ModuleType::harmonicRoll, 0.00f, 0.00f, 0.66f, 0.60f },
    { ModuleType::tempoKey,     0.66f, 0.00f, 1.00f, 0.30f },
    { ModuleType::recorder,     0.66f, 0.30f, 1.00f, 0.60f },
    { ModuleType::spectrum,     0.00f, 0.60f, 0.40f, 1.00f },
    { ModuleType::wovenScope,   0.40f, 0.60f, 0.72f, 1.00f },
    { ModuleType::vuMeter,      0.72f, 0.60f, 1.00f, 1.00f, "channels", 1.0 }
};

// 18) Beat & Pitch Lab（1400×780）：扒谱 + 极光雷达律动实验室
static const PresetTile kPresetBeatPitchLab[] =
{
    { ModuleType::harmonicRoll, 0.00f, 0.00f, 0.56f, 0.58f },
    { ModuleType::visualStage,  0.56f, 0.00f, 1.00f, 0.58f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::spectrum,     0.00f, 0.58f, 0.56f, 1.00f, "fillStyle", 4.0 },
    { ModuleType::tempoKey,     0.56f, 0.58f, 0.78f, 1.00f },
    { ModuleType::vuMeter,      0.78f, 0.58f, 1.00f, 1.00f, "channels", 1.0 }
};

// 19) Stream: Polar & Pitch（1280×300）：直播挂件条（极光雷达 + 扒谱 + 频谱 + VU）
static const PresetTile kPresetStreamPolarPitch[] =
{
    { ModuleType::visualStage,  0.00f, 0.00f, 0.22f, 1.00f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::harmonicRoll, 0.22f, 0.00f, 0.62f, 1.00f, "itemRoll", 1.0, "itemWheel", 0.0, "itemTuner", 1.0 },
    { ModuleType::spectrum,     0.62f, 0.00f, 0.84f, 1.00f },
    { ModuleType::vuMeter,      0.84f, 0.00f, 1.00f, 1.00f, "channels", 1.0 }
};

// 20) Polar Radar Stage（全屏）：极光雷达沉浸舞台（中央主舞台 + 四侧分模式雷达 + 底部扒谱仪表条）
static const PresetTile kPresetPolarRadarStage[] =
{
    { ModuleType::visualStage,  0.00f, 0.00f, 0.24f, 0.36f, "polar_mode", 1.0, "polar_color", 0.0 },
    { ModuleType::visualStage,  0.00f, 0.36f, 0.24f, 0.72f, "polar_mode", 2.0, "polar_color", 1.0 },
    { ModuleType::visualStage,  0.24f, 0.00f, 0.76f, 0.72f, "polar_mode", 0.0, "polar_mirror", 0.0, "polar_color", 0.0 },
    { ModuleType::visualStage,  0.76f, 0.00f, 1.00f, 0.36f, "polar_mode", 5.0, "polar_folds", 1.0, "polar_color", 1.0 },
    { ModuleType::visualStage,  0.76f, 0.36f, 1.00f, 0.72f, "polar_mode", 6.0, "polar_bars",  2.0, "polar_color", 1.0 },
    { ModuleType::vuMeter,      0.00f, 0.72f, 0.16f, 1.00f, "channels", 1.0 },
    { ModuleType::spectrum,     0.16f, 0.72f, 0.44f, 1.00f },
    { ModuleType::harmonicRoll, 0.44f, 0.72f, 0.78f, 1.00f, "itemRoll", 1.0, "itemWheel", 0.0, "itemTuner", 1.0 },
    { ModuleType::waveform,     0.78f, 0.72f, 1.00f, 1.00f }
};

// 21) Full: Transcriber & Polar（全屏）：扒谱 + 双极光雷达 + 编织示波 + 全套分析 + MilkDrop
static const PresetTile kPresetFullTranscriberPolar[] =
{
    // 第 1 行（0.00..0.44）：大扒谱 + 极光环 + 3D 线框 + 调性
    { ModuleType::harmonicRoll, 0.00f, 0.00f, 0.46f, 0.44f },
    { ModuleType::visualStage,  0.46f, 0.00f, 0.68f, 0.44f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::visualStage,  0.68f, 0.00f, 0.86f, 0.44f, "polar_mode", 2.0, "polar_color", 1.0 },
    { ModuleType::tempoKey,     0.86f, 0.00f, 1.00f, 0.44f },
    // 第 2 行（0.44..0.74）：宽频谱 + 编织示波器 + 2D 语谱 + 录音机
    { ModuleType::spectrum,     0.00f, 0.44f, 0.36f, 0.74f, "fillStyle", 3.0, "peakHold", 1.0 },
    { ModuleType::wovenScope,   0.36f, 0.44f, 0.66f, 0.74f },
    { ModuleType::spectrogram,  0.66f, 0.44f, 0.85f, 0.74f, "shaper", 2.0 },
    { ModuleType::recorder,     0.85f, 0.44f, 1.00f, 0.74f },
    // 第 3 行（0.74..1.00）：VU + 响度 + 动态 + 相位 + 立体声场 + MilkDrop
    { ModuleType::vuMeter,      0.00f, 0.74f, 0.16f, 1.00f, "channels", 1.0 },
    { ModuleType::loudness,     0.16f, 0.74f, 0.30f, 1.00f },
    { ModuleType::dynamics,     0.30f, 0.74f, 0.44f, 1.00f },
    { ModuleType::phase,        0.44f, 0.74f, 0.58f, 1.00f, "bandColour", 1.0 },
    { ModuleType::stereoField,  0.58f, 0.74f, 0.72f, 1.00f, "bandColour", 1.0 },
    { ModuleType::milkdrop,     0.72f, 0.74f, 1.00f, 1.00f }
};

// ============================================================================
// Curated Community / Steam Workshop-Inspired Layout Presets (Layout-ONLY!)
//   Every tile normalized cleanly to [0..1] x [0..1] (zero VirtuPet, zero Sibilance)
// ============================================================================

// 22) Organic Music Desk (1440x820, inspired by WS 3852838872; widened Loudness 13.5% for crisp titlebar & dB ticks)
static const PresetTile kPresetOrganicMusicDesk[] =
{
    { ModuleType::harmonicRoll, 0.000f, 0.000f, 0.545f, 0.591f, "itemRoll", 1.0, "itemWheel", 1.0, "itemTuner", 1.0 },
    { ModuleType::visualStage,  0.545f, 0.000f, 0.865f, 0.591f, "polar_mode", 4.0, "polar_mirror", 2.0, "polar_folds", 1.0, "polar_bars", 2.0 },
    { ModuleType::loudness,     0.865f, 0.000f, 1.000f, 1.000f, "style", 0.0 },
    { ModuleType::spectrum,     0.000f, 0.591f, 0.305f, 1.000f, "fillStyle", 4.0, "peakHold", 0.0 },
    { ModuleType::oscilloscope, 0.305f, 0.591f, 0.545f, 1.000f, "displayMode", 1.0, "gradientColour", 1.0 },
    { ModuleType::stereoField,  0.545f, 0.591f, 0.705f, 0.803f, "gradientColour", 1.0 },
    { ModuleType::stereoMap,    0.705f, 0.591f, 0.865f, 0.803f, "mode", 0.0 },
    { ModuleType::waveform,     0.545f, 0.803f, 0.865f, 1.000f, "colorSource", 1.0, "dual", 0.0 }
};

// 23) Cyber Radio Cockpit (1440x820, inspired by WS 3852817930)
static const PresetTile kPresetCyberRadioCockpit[] =
{
    { ModuleType::visualStage,   0.000f, 0.000f, 0.233f, 0.357f, "polar_mode", 5.0, "polar_folds", 1.0 },
    { ModuleType::visualStage,   0.000f, 0.357f, 0.233f, 0.714f, "polar_mode", 2.0, "polar_folds", 2.0 },
    { ModuleType::visualStage,   0.233f, 0.000f, 0.767f, 0.714f, "polar_mode", 6.0, "polar_bars", 3.0 },
    { ModuleType::visualStage,   0.767f, 0.000f, 1.000f, 0.357f, "polar_mode", 7.0, "polar_folds", 1.0 },
    { ModuleType::systemMonitor, 0.767f, 0.357f, 1.000f, 0.714f, "style", 0.0 },
    { ModuleType::stereoField,   0.000f, 0.714f, 0.188f, 1.000f, "gradientColour", 1.0 },
    { ModuleType::spectrum,      0.188f, 0.714f, 0.460f, 1.000f, "fillStyle", 4.0, "peakHold", 1.0 },
    { ModuleType::spectrogram3d, 0.460f, 0.714f, 0.767f, 1.000f,
      "renderStyle", 3.0, "cameraPreset", 5.0, "colourMode", 1.0, "heightScale", 1.25, "showLabels", 0.0 },
    { ModuleType::waveform,      0.767f, 0.714f, 1.000f, 1.000f, "colorSource", 1.0 }
};

// 24) Winamp Retro Deck (1360x760; substitutes TempoKey for Winamp in VST3/AU plugin host)
static const PresetTile kPresetWinampRetroDeck[] =
{
    { ModuleType::trackCard,    0.000f, 0.000f, 0.460f, 0.360f, "style", 0.0 },
    { ModuleType::spectrum,     0.460f, 0.000f, 1.000f, 0.360f, "fillStyle", 4.0, "peakHold", 1.0 },
    { ModuleType::visualStage,  0.000f, 0.360f, 0.340f, 1.000f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::oscilloscope, 0.340f, 0.360f, 0.680f, 0.680f, "displayMode", 0.0 },
    { ModuleType::vuMeter,      0.340f, 0.680f, 0.680f, 1.000f, "meterType", 0.0, "needleDialStyle", 2.0, "channels", 1.0 },
    { ModuleType::winampPlayer, 0.680f, 0.360f, 1.000f, 1.000f }
};

// 25) DAW: Ableton Classic (1480x440, inspired by WS 3852876131 #1 top-rated)
static const PresetTile kPresetDawAbletonClassic[] =
{
    { ModuleType::spectrum,     0.000f, 0.000f, 0.116f, 0.500f, "fillStyle", 4.0, "channel", 2.0, "peakHold", 1.0 },
    { ModuleType::harmonicRoll, 0.116f, 0.000f, 0.248f, 0.619f, "itemRoll", 1.0, "itemWheel", 1.0, "itemTuner", 1.0 },
    { ModuleType::oscilloscope, 0.248f, 0.000f, 0.379f, 0.500f, "displayMode", 0.0, "waveChannel", 2.0, "bandColour", 1.0 },
    { ModuleType::phase,        0.379f, 0.000f, 0.499f, 0.500f },
    { ModuleType::spectrogram,  0.499f, 0.000f, 0.643f, 0.500f },
    { ModuleType::loudness,     0.643f, 0.000f, 0.743f, 0.500f, "style", 1.0 },
    { ModuleType::wovenScope,   0.743f, 0.000f, 0.906f, 0.500f },
    { ModuleType::visualStage,  0.906f, 0.000f, 1.000f, 0.500f, "polar_mode", 2.0, "polar_color", 1.0 },
    { ModuleType::stereoMap,    0.000f, 0.500f, 0.116f, 1.000f, "mode", 0.0 },
    { ModuleType::vuMeter,      0.116f, 0.619f, 0.248f, 1.000f, "meterType", 1.0, "channels", 1.0 },
    { ModuleType::dynamics,     0.248f, 0.500f, 0.455f, 1.000f, "style", 0.0 },
    { ModuleType::stereoField,  0.455f, 0.500f, 0.549f, 1.000f },
    { ModuleType::spectrum,     0.549f, 0.500f, 1.000f, 1.000f, "fillStyle", 5.0, "peakHold", 1.0 }
};

// 26) DAW: FL Studio Strip (1480x240, inspired by WS 3853055271 #2 top-rated)
static const PresetTile kPresetDawFlStudioStrip[] =
{
    { ModuleType::spectrogram3d, 0.000f, 0.000f, 0.165f, 1.000f,
      "renderStyle", 1.0, "cameraPreset", 5.0, "colourMode", 1.0, "silkFlow", 65.0, "showLabels", 0.0 },
    { ModuleType::loudness,      0.165f, 0.000f, 0.260f, 1.000f, "style", 1.0 },
    { ModuleType::vuMeter,       0.260f, 0.000f, 0.375f, 1.000f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::stereoField,   0.375f, 0.000f, 0.485f, 1.000f, "gradientColour", 1.0 },
    { ModuleType::spectrum,      0.485f, 0.000f, 0.690f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::oscilloscope,  0.690f, 0.000f, 0.805f, 1.000f, "displayMode", 0.0, "waveChannel", 2.0 },
    { ModuleType::waveform,      0.805f, 0.000f, 1.000f, 1.000f, "colorSource", 1.0, "dual", 0.0 }
};

// 27) Liquid Chrome Mastering (1440x820, inspired by WS 3852818084)
static const PresetTile kPresetLiquidChromeMastering[] =
{
    { ModuleType::loudness,      0.000f, 0.000f, 0.200f, 0.540f, "style", 0.0 },
    { ModuleType::dynamics,      0.000f, 0.540f, 0.200f, 1.000f },
    { ModuleType::spectrum,      0.200f, 0.000f, 0.750f, 0.476f, "fillStyle", 4.0, "peakHold", 1.0 },
    { ModuleType::spectrogram3d, 0.200f, 0.476f, 0.485f, 1.000f,
      "renderStyle", 1.0, "cameraPreset", 5.0, "colourMode", 7.0, "silkFlow", 50.0, "slope", 3.0 },
    { ModuleType::waveform,      0.485f, 0.476f, 0.750f, 1.000f, "colorSource", 1.0, "dual", 0.0 },
    { ModuleType::stereoField,   0.750f, 0.000f, 1.000f, 0.317f },
    { ModuleType::phase,         0.750f, 0.317f, 1.000f, 0.540f },
    { ModuleType::vuMeter,       0.750f, 0.540f, 1.000f, 0.801f, "channels", 1.0 },
    { ModuleType::tempoKey,      0.750f, 0.801f, 1.000f, 1.000f }
};

// 28) Cybergoth Visual Wall (1440x820, inspired by WS 3852818157)
static const PresetTile kPresetCybergothVisualWall[] =
{
    { ModuleType::visualStage, 0.000f, 0.000f, 0.233f, 0.349f, "polar_mode", 2.0, "polar_color", 3.0 },
    { ModuleType::visualStage, 0.000f, 0.349f, 0.233f, 0.699f, "polar_mode", 3.0, "polar_color", 4.0 },
    { ModuleType::milkdrop,    0.233f, 0.000f, 0.767f, 0.699f },
    { ModuleType::visualStage, 0.767f, 0.000f, 1.000f, 0.349f, "polar_mode", 5.0, "polar_color", 5.0 },
    { ModuleType::visualStage, 0.767f, 0.349f, 1.000f, 0.699f, "polar_mode", 7.0, "polar_folds", 2.0 },
    { ModuleType::spectrum,    0.000f, 0.699f, 0.354f, 1.000f, "fillStyle", 4.0, "peakHold", 1.0 },
    { ModuleType::wovenScope,  0.354f, 0.699f, 0.771f, 1.000f },
    { ModuleType::stereoField, 0.771f, 0.699f, 1.000f, 1.000f, "gradientColour", 1.0 }
};

// 29) CRT Phosphor Terminal (1440x820, inspired by WS 3852817990)
static const PresetTile kPresetCrtPhosphorTerminal[] =
{
    { ModuleType::visualStage,   0.000f, 0.000f, 0.317f, 0.556f, "polar_mode", 1.0 },
    { ModuleType::wovenScope,    0.317f, 0.000f, 0.733f, 0.556f },
    { ModuleType::systemMonitor, 0.733f, 0.000f, 1.000f, 0.341f, "style", 0.0 },
    { ModuleType::utility,       0.733f, 0.341f, 1.000f, 0.556f, "tool", 5.0 },
    { ModuleType::spectrum,      0.000f, 0.556f, 0.317f, 1.000f, "fillStyle", 4.0, "peakHold", 1.0 },
    { ModuleType::spectrogram,   0.317f, 0.556f, 0.567f, 1.000f },
    { ModuleType::stereoField,   0.567f, 0.556f, 0.767f, 1.000f },
    { ModuleType::oscilloscope,  0.767f, 0.556f, 1.000f, 1.000f }
};

// 30) DAW Screen-Rec Studio (1280x720: TrackCard + Spectrum over Oscilloscope + VisualStage + Loudness)
static const PresetTile kPresetDawScreenRecStudio[] =
{
    { ModuleType::trackCard,    0.000f, 0.000f, 0.460f, 0.360f, "style", 0.0 },
    { ModuleType::spectrum,     0.460f, 0.000f, 1.000f, 0.360f, "fillStyle", 4.0, "peakHold", 1.0 },
    { ModuleType::oscilloscope, 0.000f, 0.360f, 0.380f, 1.000f, "displayMode", 0.0 },
    { ModuleType::visualStage,  0.380f, 0.360f, 0.720f, 1.000f, "polar_mode", 0.0, "polar_color", 0.0 },
    { ModuleType::loudness,     0.720f, 0.360f, 1.000f, 1.000f, "style", 0.0 }
};

// 31) Full: Retro OS Command Deck (Full Screen, inspired by WS 3852865680 / 3852870244)
static const PresetTile kPresetFullRetroOsCommandDeck[] =
{
    { ModuleType::spectrogram3d, 0.000f, 0.000f, 0.160f, 0.317f,
      "renderStyle", 5.0, "cameraPreset", 5.0, "colourMode", 0.0, "heightScale", 1.20, "showLabels", 0.0 },
    { ModuleType::vuMeter,       0.160f, 0.000f, 0.260f, 0.317f, "meterType", 0.0, "needleDialStyle", 1.0, "channels", 1.0 },
    { ModuleType::vuMeter,       0.260f, 0.000f, 0.380f, 0.317f, "meterType", 1.0, "channels", 1.0 },
    { ModuleType::spectrum,      0.380f, 0.000f, 0.500f, 0.317f, "fillStyle", 4.0, "channel", 2.0, "peakHold", 1.0 },
    { ModuleType::spectrum,      0.500f, 0.000f, 0.680f, 0.317f, "fillStyle", 4.0, "peakHold", 1.0 },
    { ModuleType::stereoMap,     0.680f, 0.000f, 0.840f, 0.317f, "mode", 0.0 },
    { ModuleType::spectrogram3d, 0.840f, 0.000f, 1.000f, 0.317f,
      "renderStyle", 2.0, "cameraPreset", 5.0, "colourMode", 1.0, "heightScale", 1.25, "showLabels", 0.0 },
    { ModuleType::milkdrop,      0.000f, 0.317f, 0.310f, 1.000f },
    { ModuleType::oscilloscope,  0.310f, 0.317f, 0.442f, 0.659f, "displayMode", 0.0, "waveChannel", 2.0, "bandColour", 1.0 },
    { ModuleType::phase,         0.442f, 0.317f, 0.561f, 0.659f, "gradientColour", 1.0 },
    { ModuleType::oscilloscope,  0.561f, 0.317f, 0.652f, 0.659f, "displayMode", 0.0, "waveChannel", 2.0, "bandColour", 1.0 },
    { ModuleType::stereoField,   0.652f, 0.317f, 0.774f, 0.659f, "gradientColour", 1.0 },
    { ModuleType::spectrogram,   0.774f, 0.317f, 0.872f, 0.659f },
    { ModuleType::utility,       0.872f, 0.317f, 1.000f, 0.659f, "tool", 4.0 },
    { ModuleType::dynamics,      0.310f, 0.659f, 0.517f, 1.000f, "style", 0.0 },
    { ModuleType::systemMonitor, 0.517f, 0.659f, 0.668f, 1.000f, "style", 0.0 },
    { ModuleType::loudness,      0.668f, 0.659f, 0.787f, 1.000f, "style", 1.0 },
    { ModuleType::tempoKey,      0.787f, 0.659f, 0.915f, 1.000f },
    { ModuleType::utility,       0.915f, 0.659f, 1.000f, 0.817f, "tool", 5.0 },
    { ModuleType::utility,       0.915f, 0.817f, 1.000f, 1.000f, "tool", 3.0 }
};

// 32) Side: Focused Transcriber (Side Stick 360xH, inspired by WS 3852334990)
static const PresetTile kSideFocusedTranscriber[] =
{
    { ModuleType::tempoKey,     0.000f, 0.000f, 1.000f, 0.160f },
    { ModuleType::harmonicRoll, 0.000f, 0.160f, 1.000f, 1.000f, "itemRoll", 1.0, "itemWheel", 0.0, "itemTuner", 0.0 }
};

// ==========================================================
// 扩充预设磁贴定义（52..100，严守零 VirtuPet / 零齿音波形 / 零重叠）
// ==========================================================

// 52) Lo-Fi Study Desk (1280x720)
static const PresetTile kPresetLofiStudyDesk[] =
{
    { ModuleType::utility,      0.000f, 0.000f, 0.280f, 0.480f, "tool", 5.0, "clkStyle", 1.0 },
    { ModuleType::utility,      0.000f, 0.480f, 0.280f, 1.000f, "tool", 3.0 },
    { ModuleType::winampPlayer, 0.280f, 0.000f, 0.660f, 0.560f },
    { ModuleType::utility,      0.660f, 0.000f, 1.000f, 0.560f, "tool", 6.0 },
    { ModuleType::vuMeter,      0.280f, 0.560f, 0.540f, 1.000f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::spectrum,     0.540f, 0.560f, 1.000f, 1.000f, "fillStyle", 0.0 }
};

// 53) Minimal Analog Clock (920x460)
static const PresetTile kPresetMinimalAnalogClock[] =
{
    { ModuleType::utility,  0.000f, 0.000f, 0.420f, 1.000f, "tool", 5.0, "clkStyle", 1.0, "clkSeconds", 1.0 },
    { ModuleType::vuMeter,  0.420f, 0.000f, 1.000f, 0.520f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::spectrum, 0.420f, 0.520f, 1.000f, 1.000f, "fillStyle", 3.0 }
};

// 54) Hi-Fi Stereo Rack (1040x760)
static const PresetTile kPresetHiFiRackStack[] =
{
    { ModuleType::vuMeter,      0.000f, 0.000f, 0.580f, 0.340f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::tempoKey,     0.580f, 0.000f, 1.000f, 0.340f },
    { ModuleType::spectrum,     0.000f, 0.340f, 1.000f, 0.680f, "fillStyle", 3.0, "peakHold", 1.0 },
    { ModuleType::waveform,     0.000f, 0.680f, 0.620f, 1.000f, "colorSource", 1.0, "dual", 1.0 },
    { ModuleType::winampPlayer, 0.620f, 0.680f, 1.000f, 1.000f }
};

// 55) Coffee Shop Radio (1180x640)
static const PresetTile kPresetCoffeeShopRadio[] =
{
    { ModuleType::trackCard,    0.000f, 0.000f, 0.440f, 0.460f },
    { ModuleType::winampPlayer, 0.440f, 0.000f, 0.760f, 0.520f },
    { ModuleType::utility,      0.760f, 0.000f, 1.000f, 0.520f, "tool", 5.0, "clkStyle", 1.0 },
    { ModuleType::waveform,     0.000f, 0.460f, 0.440f, 1.000f, "colorSource", 1.0 },
    { ModuleType::vuMeter,      0.440f, 0.520f, 0.720f, 1.000f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::utility,      0.720f, 0.520f, 1.000f, 1.000f, "tool", 6.0 }
};

// 56) Midnight Coder Desk (1320x700)
static const PresetTile kPresetMidnightCoderDesk[] =
{
    { ModuleType::systemMonitor, 0.000f, 0.000f, 0.360f, 0.560f, "style", 0.0 },
    { ModuleType::utility,       0.360f, 0.000f, 0.680f, 0.560f, "tool", 6.0 },
    { ModuleType::utility,       0.680f, 0.000f, 1.000f, 0.280f, "tool", 5.0 },
    { ModuleType::utility,       0.680f, 0.280f, 1.000f, 0.560f, "tool", 3.0 },
    { ModuleType::spectrum,      0.000f, 0.560f, 0.620f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::oscilloscope,  0.620f, 0.560f, 1.000f, 1.000f, "displayMode", 0.0 }
};

// 57) Dual Analog VU Showcase (980x420)
static const PresetTile kPresetDualVuShowcase[] =
{
    { ModuleType::vuMeter,  0.000f, 0.000f, 0.640f, 0.620f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::loudness, 0.640f, 0.000f, 1.000f, 0.620f, "style", 1.0 },
    { ModuleType::spectrum, 0.000f, 0.620f, 1.000f, 1.000f, "fillStyle", 1.0 }
};

// 58) Cassette Tape Deck (1080x560)
static const PresetTile kPresetCassetteTapePlayer[] =
{
    { ModuleType::trackCard,    0.000f, 0.000f, 0.540f, 0.480f },
    { ModuleType::winampPlayer, 0.540f, 0.000f, 1.000f, 0.560f },
    { ModuleType::waveform,     0.000f, 0.480f, 0.540f, 1.000f, "colorSource", 1.0, "dual", 1.0 },
    { ModuleType::vuMeter,      0.540f, 0.560f, 0.800f, 1.000f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::phase,        0.800f, 0.560f, 1.000f, 1.000f }
};

// 59) Ultra-Slim Mini Meter (880x190)
static const PresetTile kPresetUltraSlimMiniMeter[] =
{
    { ModuleType::spectrum,     0.000f, 0.000f, 0.400f, 1.000f, "fillStyle", 3.0 },
    { ModuleType::vuMeter,      0.400f, 0.000f, 0.640f, 1.000f, "meterType", 1.0 },
    { ModuleType::loudness,     0.640f, 0.000f, 0.820f, 1.000f, "style", 0.0 },
    { ModuleType::oscilloscope, 0.820f, 0.000f, 1.000f, 1.000f, "displayMode", 0.0 }
};

// 60) System Telemetry HUD (1120x620)
static const PresetTile kPresetSystemTelemetryHud[] =
{
    { ModuleType::systemMonitor, 0.000f, 0.000f, 0.540f, 0.620f, "style", 0.0 },
    { ModuleType::systemMonitor, 0.540f, 0.000f, 1.000f, 0.620f, "style", 2.0 },
    { ModuleType::utility,       0.000f, 0.620f, 0.300f, 1.000f, "tool", 5.0 },
    { ModuleType::utility,       0.300f, 0.620f, 0.580f, 1.000f, "tool", 2.0 },
    { ModuleType::spectrum,      0.580f, 0.620f, 1.000f, 1.000f }
};

// 61) Square Desktop Widget (640x640)
static const PresetTile kPresetSquareDesktopWidget[] =
{
    { ModuleType::visualStage, 0.000f, 0.000f, 0.550f, 0.550f, "polar_mode", 0.0 },
    { ModuleType::utility,     0.550f, 0.000f, 1.000f, 0.550f, "tool", 5.0, "clkStyle", 1.0 },
    { ModuleType::spectrum,    0.000f, 0.550f, 0.550f, 1.000f },
    { ModuleType::vuMeter,     0.550f, 0.550f, 1.000f, 1.000f, "meterType", 0.0, "channels", 1.0 }
};

// 62) Sub-Bass & Low-End Lab (1360x740)
static const PresetTile kPresetSubBassInspector[] =
{
    { ModuleType::spectrum,     0.000f, 0.000f, 0.640f, 0.540f, "fillStyle", 0.0, "peakHold", 1.0 },
    { ModuleType::oscilloscope, 0.640f, 0.000f, 1.000f, 0.540f, "displayMode", 0.0, "waveSyncMode", 1.0 },
    { ModuleType::stereoMap,    0.000f, 0.540f, 0.440f, 1.000f, "mode", 1.0 },
    { ModuleType::phase,        0.440f, 0.540f, 0.720f, 1.000f },
    { ModuleType::loudness,     0.720f, 0.540f, 1.000f, 1.000f, "style", 1.0 }
};

// 63) Stereo Width & Phase Clinic (1360x740)
static const PresetTile kPresetStereoWidthClinic[] =
{
    { ModuleType::stereoField,  0.000f, 0.000f, 0.420f, 0.560f, "bandColour", 1.0 },
    { ModuleType::phase,        0.420f, 0.000f, 0.720f, 0.560f, "bandColour", 1.0 },
    { ModuleType::oscilloscope, 0.720f, 0.000f, 1.000f, 0.560f, "displayMode", 1.0 },
    { ModuleType::stereoMap,    0.000f, 0.560f, 0.680f, 1.000f, "mode", 0.0, "peakHold", 1.0 },
    { ModuleType::loudness,     0.680f, 0.560f, 1.000f, 1.000f, "style", 0.0 }
};

// 64) Transient & Punch Lab (1360x740)
static const PresetTile kPresetTransientPunchLab[] =
{
    { ModuleType::waveform,     0.000f, 0.000f, 0.660f, 0.520f, "colorSource", 1.0, "dual", 1.0, "showRms", 1.0 },
    { ModuleType::dynamics,     0.660f, 0.000f, 1.000f, 0.520f, "style", 0.0 },
    { ModuleType::oscilloscope, 0.000f, 0.520f, 0.440f, 1.000f, "displayMode", 0.0 },
    { ModuleType::vuMeter,      0.440f, 0.520f, 0.720f, 1.000f, "meterType", 1.0 },
    { ModuleType::loudness,     0.720f, 0.520f, 1.000f, 1.000f, "style", 1.0 }
};

// 65) EDM & Club Mastering (1440x800)
static const PresetTile kPresetEdmClubMaster[] =
{
    { ModuleType::spectrum,     0.000f, 0.000f, 0.520f, 0.500f, "fillStyle", 0.0, "peakHold", 1.0 },
    { ModuleType::loudness,     0.520f, 0.000f, 0.760f, 0.500f, "style", 1.0 },
    { ModuleType::dynamics,     0.760f, 0.000f, 1.000f, 0.500f, "style", 0.0 },
    { ModuleType::stereoMap,    0.000f, 0.500f, 0.340f, 1.000f, "mode", 1.0 },
    { ModuleType::oscilloscope, 0.340f, 0.500f, 0.620f, 1.000f, "displayMode", 0.0, "waveSyncMode", 1.0 },
    { ModuleType::phase,        0.620f, 0.500f, 0.820f, 1.000f },
    { ModuleType::tempoKey,     0.820f, 0.500f, 1.000f, 1.000f }
};

// 66) Acoustic & Jazz Suite (1360x740)
static const PresetTile kPresetAcousticJazzSuite[] =
{
    { ModuleType::vuMeter,      0.000f, 0.000f, 0.440f, 0.480f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::dynamics,     0.440f, 0.000f, 0.740f, 0.480f, "style", 1.0 },
    { ModuleType::phase,        0.740f, 0.000f, 1.000f, 0.480f },
    { ModuleType::spectrum,     0.000f, 0.480f, 0.520f, 1.000f, "fillStyle", 1.0 },
    { ModuleType::harmonicRoll, 0.520f, 0.480f, 1.000f, 1.000f }
};

// 67) Film Scoring Console (1480x820)
static const PresetTile kPresetFilmScoringConsole[] =
{
    { ModuleType::spectrogram3d, 0.000f, 0.000f, 0.500f, 0.560f,
      "renderStyle", 4.0, "cameraPreset", 5.0, "colourMode", 6.0, "silkFlow", 70.0, "slope", 3.5 },
    { ModuleType::harmonicRoll,  0.500f, 0.000f, 0.810f, 0.560f },
    { ModuleType::loudness,      0.810f, 0.000f, 1.000f, 0.560f, "style", 1.0 },
    { ModuleType::stereoField,   0.000f, 0.560f, 0.340f, 1.000f },
    { ModuleType::dynamics,      0.340f, 0.560f, 0.660f, 1.000f },
    { ModuleType::tempoKey,      0.660f, 0.560f, 0.840f, 1.000f },
    { ModuleType::utility,       0.840f, 0.560f, 1.000f, 1.000f, "tool", 2.0 }
};

// 68) Podcast & Voice Chain (1280x660)
static const PresetTile kPresetPodcastVoiceChain[] =
{
    { ModuleType::recorder, 0.000f, 0.000f, 0.280f, 0.580f },
    { ModuleType::loudness, 0.280f, 0.000f, 0.620f, 0.580f, "style", 1.0 },
    { ModuleType::dynamics, 0.620f, 0.000f, 1.000f, 0.580f, "style", 0.0 },
    { ModuleType::spectrum, 0.000f, 0.580f, 0.460f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::waveform, 0.460f, 0.580f, 0.780f, 1.000f, "colorSource", 1.0 },
    { ModuleType::utility,  0.780f, 0.580f, 1.000f, 1.000f, "tool", 2.0 }
};

// 69) Guitar & Bass Tuner Rig (1240x680)
static const PresetTile kPresetGuitarBassTunerRig[] =
{
    { ModuleType::harmonicRoll, 0.000f, 0.000f, 0.640f, 0.620f, "itemRoll", 1.0, "itemWheel", 1.0, "itemTuner", 1.0 },
    { ModuleType::tempoKey,     0.640f, 0.000f, 1.000f, 0.320f },
    { ModuleType::recorder,     0.640f, 0.320f, 1.000f, 0.620f },
    { ModuleType::oscilloscope, 0.000f, 0.620f, 0.520f, 1.000f, "displayMode", 0.0, "waveSyncMode", 1.0 },
    { ModuleType::spectrum,     0.520f, 0.620f, 1.000f, 1.000f }
};

// 70) Synth Sound Design Lab (1400x780)
static const PresetTile kPresetSynthSoundDesign[] =
{
    { ModuleType::wovenScope,    0.000f, 0.000f, 0.500f, 0.520f },
    { ModuleType::spectrogram3d, 0.500f, 0.000f, 1.000f, 0.520f,
      "renderStyle", 2.0, "cameraPreset", 5.0, "colourMode", 1.0, "fftMode", 1.0, "heightScale", 1.30 },
    { ModuleType::oscilloscope,  0.000f, 0.520f, 0.320f, 1.000f, "displayMode", 2.0 },
    { ModuleType::spectrogram,   0.320f, 0.520f, 0.640f, 1.000f },
    { ModuleType::spectrum,      0.640f, 0.520f, 0.840f, 1.000f },
    { ModuleType::phase,         0.840f, 0.520f, 1.000f, 1.000f }
};

// 71) DAW: Logic Pro Bridge (1480x360)
static const PresetTile kPresetDawLogicProStrip[] =
{
    { ModuleType::spectrum,  0.000f, 0.000f, 0.300f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::loudness,  0.300f, 0.000f, 0.480f, 1.000f, "style", 0.0 },
    { ModuleType::vuMeter,   0.480f, 0.000f, 0.640f, 1.000f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::phase,     0.640f, 0.000f, 0.780f, 1.000f },
    { ModuleType::dynamics,  0.780f, 0.000f, 0.900f, 1.000f },
    { ModuleType::tempoKey,  0.900f, 0.000f, 1.000f, 1.000f }
};

// 72) 9:16 Lo-Fi Vinyl Frame (540x960, open center cutout 0.30..0.64)
static const PresetTile kPresetVerticalLofiVinyl[] =
{
    { ModuleType::trackCard, 0.000f, 0.000f, 1.000f, 0.160f },
    { ModuleType::vuMeter,   0.000f, 0.160f, 1.000f, 0.300f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::spectrum,  0.000f, 0.640f, 1.000f, 0.820f, "fillStyle", 3.0 },
    { ModuleType::waveform,  0.000f, 0.820f, 1.000f, 1.000f, "colorSource", 1.0 }
};

// 73) 9:16 DJ Booth Frame (540x960, open center cutout 0.28..0.64)
static const PresetTile kPresetVerticalDjBooth[] =
{
    { ModuleType::tempoKey,    0.000f, 0.000f, 0.480f, 0.160f },
    { ModuleType::stereoField, 0.480f, 0.000f, 1.000f, 0.280f },
    { ModuleType::vuMeter,     0.000f, 0.160f, 0.480f, 0.280f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::spectrum,    0.000f, 0.640f, 1.000f, 0.820f, "fillStyle", 3.0 },
    { ModuleType::waveform,    0.000f, 0.820f, 0.600f, 1.000f, "colorSource", 1.0 },
    { ModuleType::loudness,    0.600f, 0.820f, 1.000f, 1.000f, "style", 0.0 }
};

// 74) 9:16 Producer Breakdown (540x960, open center cutout 0.34..0.66)
static const PresetTile kPresetVerticalProducerBreakdown[] =
{
    { ModuleType::trackCard,    0.000f, 0.000f, 1.000f, 0.150f },
    { ModuleType::harmonicRoll, 0.000f, 0.150f, 1.000f, 0.340f },
    { ModuleType::spectrum,     0.000f, 0.660f, 1.000f, 0.830f },
    { ModuleType::oscilloscope, 0.000f, 0.830f, 0.560f, 1.000f },
    { ModuleType::loudness,     0.560f, 0.830f, 1.000f, 1.000f, "style", 0.0 }
};

// 75) 9:16 Polar Kaleidoscope MV (540x960, full-bleed MV)
static const PresetTile kPresetVerticalPolarKaleidoscope[] =
{
    { ModuleType::trackCard,   0.000f, 0.000f, 1.000f, 0.160f },
    { ModuleType::visualStage, 0.000f, 0.160f, 1.000f, 0.680f, "polar_mode", 2.0 },
    { ModuleType::spectrum,    0.000f, 0.680f, 1.000f, 0.840f, "fillStyle", 0.0 },
    { ModuleType::waveform,    0.000f, 0.840f, 1.000f, 1.000f, "colorSource", 1.0 }
};

// 76) 9:16 Woven Synth MV (540x960, full-bleed MV)
static const PresetTile kPresetVerticalWovenSynthMv[] =
{
    { ModuleType::trackCard,     0.000f, 0.000f, 1.000f, 0.150f },
    { ModuleType::wovenScope,    0.000f, 0.150f, 1.000f, 0.500f },
    { ModuleType::spectrogram3d, 0.000f, 0.500f, 1.000f, 0.840f,
      "renderStyle", 3.0, "cameraPreset", 5.0, "colourMode", 1.0, "zoom", 1.12, "showLabels", 0.0 },
    { ModuleType::vuMeter,       0.000f, 0.840f, 0.580f, 1.000f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::tempoKey,      0.580f, 0.840f, 1.000f, 1.000f }
};

// 77) 9:16 Winamp Retro Shorts (540x960, full-bleed MV)
static const PresetTile kPresetVerticalWinampShorts[] =
{
    { ModuleType::winampPlayer, 0.000f, 0.000f, 1.000f, 0.280f },
    { ModuleType::milkdrop,     0.000f, 0.280f, 1.000f, 0.720f },
    { ModuleType::spectrum,     0.000f, 0.720f, 1.000f, 0.860f, "fillStyle", 3.0 },
    { ModuleType::trackCard,    0.000f, 0.860f, 1.000f, 1.000f, "style", 1.0 }
};

// 78) YouTube 16:9 Type Beat MV (1280x720)
static const PresetTile kPresetYoutubeTypeBeatMv[] =
{
    { ModuleType::trackCard, 0.000f, 0.000f, 0.340f, 0.500f },
    { ModuleType::vuMeter,   0.000f, 0.500f, 0.340f, 0.740f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::milkdrop,  0.340f, 0.000f, 1.000f, 0.740f },
    { ModuleType::spectrum,  0.000f, 0.740f, 0.580f, 1.000f, "fillStyle", 3.0 },
    { ModuleType::waveform,  0.580f, 0.740f, 1.000f, 1.000f, "colorSource", 1.0 }
};

// 79) SoundCloud Banner Stage (1280x420)
static const PresetTile kPresetSoundcloudBannerStage[] =
{
    { ModuleType::trackCard,   0.000f, 0.000f, 0.280f, 1.000f },
    { ModuleType::wovenScope,  0.280f, 0.000f, 0.580f, 1.000f },
    { ModuleType::spectrum,    0.580f, 0.000f, 0.800f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::visualStage, 0.800f, 0.000f, 1.000f, 1.000f, "polar_mode", 0.0 }
};

// 80) 1:1 Square Album Cover MV (800x800)
static const PresetTile kPresetSquareAlbumCoverMv[] =
{
    { ModuleType::trackCard, 0.000f, 0.000f, 1.000f, 0.200f },
    { ModuleType::milkdrop,  0.000f, 0.200f, 1.000f, 0.760f },
    { ModuleType::spectrum,  0.000f, 0.760f, 0.620f, 1.000f, "fillStyle", 3.0 },
    { ModuleType::vuMeter,   0.620f, 0.760f, 1.000f, 1.000f, "meterType", 0.0, "channels", 1.0 }
};

// 81) VTuber Corner HUD (720x320)
static const PresetTile kPresetVtuberCornerHud[] =
{
    { ModuleType::visualStage, 0.000f, 0.000f, 0.360f, 1.000f, "polar_mode", 0.0 },
    { ModuleType::spectrum,    0.360f, 0.000f, 1.000f, 0.540f, "fillStyle", 0.0 },
    { ModuleType::vuMeter,     0.360f, 0.540f, 0.700f, 1.000f, "meterType", 1.0 },
    { ModuleType::tempoKey,    0.700f, 0.540f, 1.000f, 1.000f }
};

// 82) Twitch Bottom Ribbon (1440x220)
static const PresetTile kPresetTwitchBottomRibbon[] =
{
    { ModuleType::trackCard,   0.000f, 0.000f, 0.240f, 1.000f, "style", 1.0 },
    { ModuleType::spectrum,    0.240f, 0.000f, 0.520f, 1.000f, "fillStyle", 3.0 },
    { ModuleType::waveform,    0.520f, 0.000f, 0.740f, 1.000f, "colorSource", 1.0 },
    { ModuleType::visualStage, 0.740f, 0.000f, 0.880f, 1.000f, "polar_mode", 0.0 },
    { ModuleType::vuMeter,     0.880f, 0.000f, 1.000f, 1.000f, "meterType", 1.0 }
};

// 83) MilkDrop & Winamp Theater (1360x760)
static const PresetTile kPresetMilkdropDualDeck[] =
{
    { ModuleType::milkdrop,     0.000f, 0.000f, 0.700f, 0.740f },
    { ModuleType::winampPlayer, 0.700f, 0.000f, 1.000f, 0.460f },
    { ModuleType::trackCard,    0.700f, 0.460f, 1.000f, 0.740f },
    { ModuleType::spectrum,     0.000f, 0.740f, 0.700f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::vuMeter,      0.700f, 0.740f, 1.000f, 1.000f, "meterType", 0.0, "channels", 1.0 }
};

// 84) 3D Spectral Art Gallery (1360x760: 4 contrasting Auto-Orbit 3D Spectrogram sculptures + Woven Scope)
static const PresetTile kPresetSpectral3dGallery[] =
{
    { ModuleType::spectrogram3d, 0.000f, 0.000f, 0.560f, 0.600f,
      "renderStyle", 1.0, "cameraPreset", 5.0, "colourMode", 1.0, "silkFlow", 70.0, "zoom", 1.08 },
    { ModuleType::spectrogram3d, 0.560f, 0.000f, 1.000f, 0.600f,
      "renderStyle", 4.0, "cameraPreset", 5.0, "colourMode", 0.0, "silkFlow", 80.0, "showLabels", 0.0 },
    { ModuleType::spectrogram3d, 0.000f, 0.600f, 0.340f, 1.000f,
      "renderStyle", 2.0, "cameraPreset", 5.0, "colourMode", 0.0, "heightScale", 1.25, "showLabels", 0.0 },
    { ModuleType::spectrogram3d, 0.340f, 0.600f, 0.680f, 1.000f,
      "renderStyle", 5.0, "cameraPreset", 5.0, "colourMode", 1.0, "heightScale", 1.20, "showLabels", 0.0 },
    { ModuleType::wovenScope,    0.680f, 0.600f, 1.000f, 1.000f }
};

// 85) Woven Oscilloscope Stage (1280x720)
static const PresetTile kPresetWovenNeonStage[] =
{
    { ModuleType::wovenScope,   0.000f, 0.000f, 0.660f, 0.640f },
    { ModuleType::oscilloscope, 0.660f, 0.000f, 1.000f, 0.640f, "displayMode", 2.0 },
    { ModuleType::spectrum,     0.000f, 0.640f, 0.660f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::stereoField,  0.660f, 0.640f, 1.000f, 1.000f }
};

// 86) Beatmaker Live Stream (1360x760)
static const PresetTile kPresetBeatmakerLiveStream[] =
{
    { ModuleType::trackCard,    0.000f, 0.000f, 0.340f, 0.380f },
    { ModuleType::recorder,     0.000f, 0.380f, 0.340f, 0.720f },
    { ModuleType::harmonicRoll, 0.340f, 0.000f, 0.720f, 0.540f },
    { ModuleType::visualStage,  0.720f, 0.000f, 1.000f, 0.540f, "polar_mode", 0.0 },
    { ModuleType::spectrum,     0.340f, 0.540f, 0.720f, 1.000f },
    { ModuleType::loudness,     0.720f, 0.540f, 1.000f, 1.000f, "style", 0.0 },
    { ModuleType::tempoKey,     0.000f, 0.720f, 0.340f, 1.000f }
};

// 87) MilkDrop + Track Card (1280x720)
static const PresetTile kPresetMinimalMilkdropBar[] =
{
    { ModuleType::milkdrop,  0.000f, 0.000f, 1.000f, 0.780f },
    { ModuleType::trackCard, 0.000f, 0.780f, 0.660f, 1.000f, "style", 1.0 },
    { ModuleType::vuMeter,   0.660f, 0.780f, 1.000f, 1.000f, "meterType", 0.0, "channels", 1.0 }
};

// 88) Full: MilkDrop Cinema (Full Screen)
static const PresetTile kPresetFullMilkdropCinema[] =
{
    { ModuleType::milkdrop,  0.000f, 0.000f, 1.000f, 0.800f },
    { ModuleType::trackCard, 0.000f, 0.800f, 0.320f, 1.000f, "style", 1.0 },
    { ModuleType::spectrum,  0.320f, 0.800f, 0.680f, 1.000f, "fillStyle", 3.0 },
    { ModuleType::vuMeter,   0.680f, 0.800f, 0.860f, 1.000f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::tempoKey,  0.860f, 0.800f, 1.000f, 1.000f }
};

// 89) Full: Mastering Reference Lab (Full Screen)
static const PresetTile kPresetFullMasteringLab[] =
{
    { ModuleType::spectrum,     0.000f, 0.000f, 0.440f, 0.480f, "fillStyle", 0.0, "peakHold", 1.0 },
    { ModuleType::spectrogram,  0.440f, 0.000f, 0.740f, 0.480f },
    { ModuleType::loudness,     0.740f, 0.000f, 1.000f, 0.480f, "style", 1.0 },
    { ModuleType::waveform,     0.000f, 0.480f, 0.340f, 0.760f, "colorSource", 1.0, "dual", 1.0 },
    { ModuleType::oscilloscope, 0.000f, 0.760f, 0.340f, 1.000f, "displayMode", 0.0 },
    { ModuleType::stereoMap,    0.340f, 0.480f, 0.580f, 1.000f, "mode", 1.0 },
    { ModuleType::phase,        0.580f, 0.480f, 0.780f, 0.760f },
    { ModuleType::stereoField,  0.580f, 0.760f, 0.780f, 1.000f },
    { ModuleType::dynamics,     0.780f, 0.480f, 1.000f, 0.760f },
    { ModuleType::vuMeter,      0.780f, 0.760f, 1.000f, 1.000f, "meterType", 0.0, "channels", 1.0 }
};

// 90) Full: Beatmaker Command Wall (Full Screen)
static const PresetTile kPresetFullBeatmakerWall[] =
{
    { ModuleType::trackCard,    0.000f, 0.000f, 0.280f, 0.300f },
    { ModuleType::recorder,     0.000f, 0.300f, 0.280f, 0.660f },
    { ModuleType::utility,      0.000f, 0.660f, 0.280f, 1.000f, "tool", 6.0 },
    { ModuleType::milkdrop,     0.280f, 0.000f, 0.720f, 0.520f },
    { ModuleType::harmonicRoll, 0.720f, 0.000f, 1.000f, 0.520f },
    { ModuleType::wovenScope,   0.280f, 0.520f, 0.580f, 0.780f },
    { ModuleType::spectrum,     0.280f, 0.780f, 0.720f, 1.000f, "fillStyle", 3.0 },
    { ModuleType::tempoKey,     0.580f, 0.520f, 0.720f, 0.780f },
    { ModuleType::loudness,     0.720f, 0.520f, 1.000f, 1.000f, "style", 1.0 }
};

// 91) Full: Dual Visual Stage (Full Screen)
static const PresetTile kPresetFullDualVisualStage[] =
{
    { ModuleType::milkdrop,    0.000f, 0.000f, 0.560f, 0.740f },
    { ModuleType::visualStage, 0.560f, 0.000f, 1.000f, 0.740f, "polar_mode", 0.0 },
    { ModuleType::trackCard,   0.000f, 0.740f, 0.260f, 1.000f, "style", 1.0 },
    { ModuleType::spectrum,    0.260f, 0.740f, 0.560f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::waveform,    0.560f, 0.740f, 0.820f, 1.000f, "colorSource", 1.0 },
    { ModuleType::vuMeter,     0.820f, 0.740f, 1.000f, 1.000f, "meterType", 0.0, "channels", 1.0 }
};

// 92) Full: Broadcast Control Room (Full Screen)
static const PresetTile kPresetFullBroadcastControl[] =
{
    { ModuleType::loudness,      0.000f, 0.000f, 0.300f, 0.540f, "style", 1.0 },
    { ModuleType::vuMeter,       0.300f, 0.000f, 0.620f, 0.340f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::spectrum,      0.300f, 0.340f, 0.620f, 0.680f },
    { ModuleType::utility,       0.620f, 0.000f, 0.820f, 0.340f, "tool", 5.0 },
    { ModuleType::utility,       0.820f, 0.000f, 1.000f, 0.340f, "tool", 2.0 },
    { ModuleType::systemMonitor, 0.620f, 0.340f, 1.000f, 0.680f, "style", 0.0 },
    { ModuleType::dynamics,      0.000f, 0.540f, 0.300f, 1.000f },
    { ModuleType::phase,         0.300f, 0.680f, 0.520f, 1.000f },
    { ModuleType::stereoMap,     0.520f, 0.680f, 0.780f, 1.000f, "mode", 1.0 },
    { ModuleType::utility,       0.780f, 0.680f, 1.000f, 1.000f, "tool", 3.0 }
};

// 93) Full: Sound Designer Wall (Full Screen)
static const PresetTile kPresetFullSoundDesignerWall[] =
{
    { ModuleType::spectrogram3d, 0.000f, 0.000f, 0.520f, 0.520f,
      "renderStyle", 4.0, "cameraPreset", 5.0, "colourMode", 1.0, "silkFlow", 65.0, "slope", 3.5 },
    { ModuleType::wovenScope,    0.520f, 0.000f, 1.000f, 0.520f },
    { ModuleType::spectrogram,   0.000f, 0.520f, 0.340f, 1.000f },
    { ModuleType::harmonicRoll,  0.340f, 0.520f, 0.660f, 1.000f },
    { ModuleType::oscilloscope,  0.660f, 0.520f, 0.840f, 0.760f, "displayMode", 2.0 },
    { ModuleType::phase,         0.840f, 0.520f, 1.000f, 0.760f },
    { ModuleType::spectrum,      0.660f, 0.760f, 1.000f, 1.000f }
};

// 94) Full: Lo-Fi Radio Lounge (Full Screen)
static const PresetTile kPresetFullLofiRadioLounge[] =
{
    { ModuleType::milkdrop,    0.000f, 0.000f, 0.640f, 0.660f },
    { ModuleType::visualStage, 0.640f, 0.000f, 1.000f, 0.360f, "polar_mode", 0.0 },
    { ModuleType::utility,     0.640f, 0.360f, 0.820f, 0.660f, "tool", 5.0, "clkStyle", 1.0 },
    { ModuleType::utility,     0.820f, 0.360f, 1.000f, 0.660f, "tool", 6.0 },
    { ModuleType::trackCard,   0.000f, 0.660f, 0.300f, 1.000f },
    { ModuleType::spectrum,    0.300f, 0.660f, 0.600f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::waveform,    0.600f, 0.660f, 0.820f, 1.000f, "colorSource", 1.0 },
    { ModuleType::vuMeter,     0.820f, 0.660f, 1.000f, 1.000f, "meterType", 0.0, "channels", 1.0 }
};

// 95) Bar: Beatmaker (0x250)
static const PresetTile kStripBeatmaker[] =
{
    { ModuleType::trackCard,  0.000f, 0.000f, 0.200f, 1.000f, "style", 1.0 },
    { ModuleType::spectrum,   0.200f, 0.000f, 0.440f, 1.000f, "fillStyle", 3.0 },
    { ModuleType::wovenScope, 0.440f, 0.000f, 0.660f, 1.000f },
    { ModuleType::tempoKey,   0.660f, 0.000f, 0.780f, 1.000f },
    { ModuleType::recorder,   0.780f, 0.000f, 0.890f, 1.000f },
    { ModuleType::vuMeter,    0.890f, 0.000f, 1.000f, 1.000f, "meterType", 1.0 }
};

// 96) Bar: Mastering (0x250)
static const PresetTile kStripMastering[] =
{
    { ModuleType::loudness,  0.000f, 0.000f, 0.180f, 1.000f, "style", 1.0 },
    { ModuleType::dynamics,  0.180f, 0.000f, 0.340f, 1.000f },
    { ModuleType::spectrum,  0.340f, 0.000f, 0.620f, 1.000f, "fillStyle", 0.0, "peakHold", 1.0 },
    { ModuleType::phase,     0.620f, 0.000f, 0.760f, 1.000f },
    { ModuleType::stereoMap, 0.760f, 0.000f, 0.900f, 1.000f, "mode", 1.0 },
    { ModuleType::vuMeter,   0.900f, 0.000f, 1.000f, 1.000f, "meterType", 1.0 }
};

// 97) Bar: Lo-Fi Radio (0x250)
static const PresetTile kStripRadio[] =
{
    { ModuleType::trackCard, 0.000f, 0.000f, 0.220f, 1.000f, "style", 1.0 },
    { ModuleType::utility,   0.220f, 0.000f, 0.340f, 1.000f, "tool", 5.0, "clkStyle", 1.0 },
    { ModuleType::spectrum,  0.340f, 0.000f, 0.600f, 1.000f, "fillStyle", 0.0 },
    { ModuleType::waveform,  0.600f, 0.000f, 0.780f, 1.000f, "colorSource", 1.0 },
    { ModuleType::vuMeter,   0.780f, 0.000f, 0.900f, 1.000f, "meterType", 0.0, "channels", 1.0 },
    { ModuleType::utility,   0.900f, 0.000f, 1.000f, 1.000f, "tool", 6.0 }
};

// 98) Side: Beatmaker (360x0)
static const PresetTile kSideBeatmaker[] =
{
    { ModuleType::trackCard,    0.000f, 0.000f, 1.000f, 0.170f },
    { ModuleType::tempoKey,     0.000f, 0.170f, 1.000f, 0.310f },
    { ModuleType::recorder,     0.000f, 0.310f, 1.000f, 0.540f },
    { ModuleType::spectrum,     0.000f, 0.540f, 1.000f, 0.740f },
    { ModuleType::oscilloscope, 0.000f, 0.740f, 1.000f, 0.880f },
    { ModuleType::vuMeter,      0.000f, 0.880f, 1.000f, 1.000f, "meterType", 1.0 }
};

// 99) Side: Mastering (360x0)
static const PresetTile kSideMastering[] =
{
    { ModuleType::loudness,  0.000f, 0.000f, 1.000f, 0.200f, "style", 1.0 },
    { ModuleType::dynamics,  0.000f, 0.200f, 1.000f, 0.380f },
    { ModuleType::spectrum,  0.000f, 0.380f, 1.000f, 0.580f, "fillStyle", 0.0, "peakHold", 1.0 },
    { ModuleType::phase,     0.000f, 0.580f, 1.000f, 0.740f },
    { ModuleType::stereoMap, 0.000f, 0.740f, 1.000f, 0.880f, "mode", 1.0 },
    { ModuleType::vuMeter,   0.000f, 0.880f, 1.000f, 1.000f, "meterType", 1.0 }
};

// 100) Side: Visuals (360x0)
static const PresetTile kSideVisuals[] =
{
    { ModuleType::milkdrop,    0.000f, 0.000f, 1.000f, 0.340f },
    { ModuleType::visualStage, 0.000f, 0.340f, 1.000f, 0.580f, "polar_mode", 0.0 },
    { ModuleType::wovenScope,  0.000f, 0.580f, 1.000f, 0.780f },
    { ModuleType::spectrum,    0.000f, 0.780f, 1.000f, 0.900f },
    { ModuleType::vuMeter,     0.000f, 0.900f, 1.000f, 1.000f, "meterType", 1.0 }
};

bool isFullScreenTilePreset (int presetId)
{
    return presetId == (int) ModuleWorkspace::LayoutPreset::musicVisualizerMv
        || presetId == (int) ModuleWorkspace::LayoutPreset::onlyMilkdrop
        || presetId == (int) ModuleWorkspace::LayoutPreset::polarRadarStage
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullDeepAnalysis
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullAllInOne
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullTranscriberPolar
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullCenterStage
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullStudioMasterWall
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullCyberCockpit
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullProducerDeskWall
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullRetroOsCommandDeck
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullMilkdropCinema
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullMasteringLab
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullBeatmakerWall
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullDualVisualStage
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullBroadcastControl
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullSoundDesignerWall
        || presetId == (int) ModuleWorkspace::LayoutPreset::fullLofiRadioLounge;
}

PresetLayoutSpec resolvePresetSpec (int presetId)
{
    using LP = ModuleWorkspace::LayoutPreset;
    switch ((LP) presetId)
    {
        case LP::defaultGrid:
            return { kPresetDefaultWorkspace, (int) std::size (kPresetDefaultWorkspace), 1120, 680 };
        case LP::compactMiniBar:
            return { kPresetCompactMiniBar, (int) std::size (kPresetCompactMiniBar), 960, 248 };
        case LP::desktopCompanion:
            return { kPresetDesktopCompanion, (int) std::size (kPresetDesktopCompanion), 1360, 720 };
        case LP::mixingConsole:
            return { kPresetMixingConsole, (int) std::size (kPresetMixingConsole), 1440, 800 };
        case LP::masteringBroadcast:
            return { kPresetMasteringBroadcast, (int) std::size (kPresetMasteringBroadcast), 1440, 780 };
        case LP::vocalPodcast:
            return { kPresetVocalPodcast, (int) std::size (kPresetVocalPodcast), 1280, 680 };
        case LP::djBeatLive:
            return { kPresetDjBeatLive, (int) std::size (kPresetDjBeatLive), 1280, 720 };
        case LP::transcriberStudio:
            return { kPresetTranscriberStudio, (int) std::size (kPresetTranscriberStudio), 1440, 800 };
        case LP::beatPitchLab:
            return { kPresetBeatPitchLab, (int) std::size (kPresetBeatPitchLab), 1400, 780 };
        case LP::streamOverlay:
            return { kPresetStreamOverlay, (int) std::size (kPresetStreamOverlay), 1200, 280 };
        case LP::streamPolarPitch:
            return { kPresetStreamPolarPitch, (int) std::size (kPresetStreamPolarPitch), 1280, 300 };
        case LP::musicVisualizerMv:
            return { kPresetMusicVisualizerMv, (int) std::size (kPresetMusicVisualizerMv), 0, 0 };
        case LP::polarRadarStage:
            return { kPresetPolarRadarStage, (int) std::size (kPresetPolarRadarStage), 0, 0 };
        case LP::onlyMilkdrop:
            return { kPresetOnlyMilkdrop, (int) std::size (kPresetOnlyMilkdrop), 0, 0 };
        case LP::fullDeepAnalysis:
            return { kPresetFullDeepAnalysis, (int) std::size (kPresetFullDeepAnalysis), 0, 0 };
        case LP::fullAllInOne:
            return { kPresetFullAllInOne, (int) std::size (kPresetFullAllInOne), 0, 0 };
        case LP::fullTranscriberPolar:
            return { kPresetFullTranscriberPolar, (int) std::size (kPresetFullTranscriberPolar), 0, 0 };
        case LP::fullCenterStage:
            return { kPresetFullCenterStage, (int) std::size (kPresetFullCenterStage), 0, 0 };
        case LP::fullStudioMasterWall:
            return { kPresetFullStudioMasterWall, (int) std::size (kPresetFullStudioMasterWall), 0, 0 };
        case LP::fullCyberCockpit:
            return { kPresetFullCyberCockpit, (int) std::size (kPresetFullCyberCockpit), 0, 0 };
        case LP::fullProducerDeskWall:
            return { kPresetFullProducerDeskWall, (int) std::size (kPresetFullProducerDeskWall), 0, 0 };
        case LP::labShowcase:
            return { kPresetLabShowcase, (int) std::size (kPresetLabShowcase), 1440, 820 };
        case LP::stickBarTranscriber:
            return { kStripTranscriber, (int) std::size (kStripTranscriber), 0, 250 };
        case LP::stickBarPolar:
            return { kStripPolar, (int) std::size (kStripPolar), 0, 250 };
        case LP::stickBarMixing:
            return { kStripMixing, (int) std::size (kStripMixing), 0, 250 };
        case LP::stickBarVisuals:
            return { kStripVisuals, (int) std::size (kStripVisuals), 0, 250 };
        case LP::stickBarDesk:
            return { kStripDeskCompanion, (int) std::size (kStripDeskCompanion), 0, 250 };
        case LP::verticalLeft:
        case LP::verticalRight:
            return { kSideClassic, (int) std::size (kSideClassic), 360, 0 };
        case LP::stickSideTranscriber:
            return { kSideTranscriber, (int) std::size (kSideTranscriber), 360, 0 };
        case LP::stickSidePolar:
            return { kSidePolar, (int) std::size (kSidePolar), 360, 0 };
        case LP::stickSideMixing:
            return { kSideMixing, (int) std::size (kSideMixing), 360, 0 };
        case LP::stickSideDesk:
            return { kSideDeskCompanion, (int) std::size (kSideDeskCompanion), 360, 0 };
        case LP::stickSideFocusedTranscriber:
            return { kSideFocusedTranscriber, (int) std::size (kSideFocusedTranscriber), 360, 0 };
        case LP::organicMusicDesk:
            return { kPresetOrganicMusicDesk, (int) std::size (kPresetOrganicMusicDesk), 1440, 820 };
        case LP::cyberRadioCockpit:
            return { kPresetCyberRadioCockpit, (int) std::size (kPresetCyberRadioCockpit), 1440, 820 };
        case LP::winampRetroDeck:
            return { kPresetWinampRetroDeck, (int) std::size (kPresetWinampRetroDeck), 1360, 760 };
        case LP::dawAbletonClassic:
            return { kPresetDawAbletonClassic, (int) std::size (kPresetDawAbletonClassic), 1480, 440 };
        case LP::dawFlStudioStrip:
            return { kPresetDawFlStudioStrip, (int) std::size (kPresetDawFlStudioStrip), 1480, 240 };
        case LP::liquidChromeMastering:
            return { kPresetLiquidChromeMastering, (int) std::size (kPresetLiquidChromeMastering), 1440, 820 };
        case LP::cybergothVisualWall:
            return { kPresetCybergothVisualWall, (int) std::size (kPresetCybergothVisualWall), 1440, 820 };
        case LP::crtPhosphorTerminal:
            return { kPresetCrtPhosphorTerminal, (int) std::size (kPresetCrtPhosphorTerminal), 1440, 820 };
        case LP::dawScreenRecStudio:
            return { kPresetDawScreenRecStudio, (int) std::size (kPresetDawScreenRecStudio), 1280, 720 };
        case LP::fullRetroOsCommandDeck:
            return { kPresetFullRetroOsCommandDeck, (int) std::size (kPresetFullRetroOsCommandDeck), 0, 0 };
        case LP::lofiStudyDesk:
            return { kPresetLofiStudyDesk, (int) std::size (kPresetLofiStudyDesk), 1280, 720 };
        case LP::minimalAnalogClock:
            return { kPresetMinimalAnalogClock, (int) std::size (kPresetMinimalAnalogClock), 920, 460 };
        case LP::hiFiRackStack:
            return { kPresetHiFiRackStack, (int) std::size (kPresetHiFiRackStack), 1040, 760 };
        case LP::coffeeShopRadio:
            return { kPresetCoffeeShopRadio, (int) std::size (kPresetCoffeeShopRadio), 1180, 640 };
        case LP::midnightCoderDesk:
            return { kPresetMidnightCoderDesk, (int) std::size (kPresetMidnightCoderDesk), 1320, 700 };
        case LP::dualVuShowcase:
            return { kPresetDualVuShowcase, (int) std::size (kPresetDualVuShowcase), 980, 420 };
        case LP::cassetteTapePlayer:
            return { kPresetCassetteTapePlayer, (int) std::size (kPresetCassetteTapePlayer), 1080, 560 };
        case LP::ultraSlimMiniMeter:
            return { kPresetUltraSlimMiniMeter, (int) std::size (kPresetUltraSlimMiniMeter), 880, 190 };
        case LP::systemTelemetryHud:
            return { kPresetSystemTelemetryHud, (int) std::size (kPresetSystemTelemetryHud), 1120, 620 };
        case LP::squareDesktopWidget:
            return { kPresetSquareDesktopWidget, (int) std::size (kPresetSquareDesktopWidget), 640, 640 };
        case LP::subBassInspector:
            return { kPresetSubBassInspector, (int) std::size (kPresetSubBassInspector), 1360, 740 };
        case LP::stereoWidthClinic:
            return { kPresetStereoWidthClinic, (int) std::size (kPresetStereoWidthClinic), 1360, 740 };
        case LP::transientPunchLab:
            return { kPresetTransientPunchLab, (int) std::size (kPresetTransientPunchLab), 1360, 740 };
        case LP::edmClubMaster:
            return { kPresetEdmClubMaster, (int) std::size (kPresetEdmClubMaster), 1440, 800 };
        case LP::acousticJazzSuite:
            return { kPresetAcousticJazzSuite, (int) std::size (kPresetAcousticJazzSuite), 1360, 740 };
        case LP::filmScoringConsole:
            return { kPresetFilmScoringConsole, (int) std::size (kPresetFilmScoringConsole), 1480, 820 };
        case LP::podcastVoiceChain:
            return { kPresetPodcastVoiceChain, (int) std::size (kPresetPodcastVoiceChain), 1280, 660 };
        case LP::guitarBassTunerRig:
            return { kPresetGuitarBassTunerRig, (int) std::size (kPresetGuitarBassTunerRig), 1240, 680 };
        case LP::synthSoundDesign:
            return { kPresetSynthSoundDesign, (int) std::size (kPresetSynthSoundDesign), 1400, 780 };
        case LP::dawLogicProStrip:
            return { kPresetDawLogicProStrip, (int) std::size (kPresetDawLogicProStrip), 1480, 360 };
        case LP::verticalLofiVinyl:
            return { kPresetVerticalLofiVinyl, (int) std::size (kPresetVerticalLofiVinyl), 540, 960 };
        case LP::verticalDjBooth:
            return { kPresetVerticalDjBooth, (int) std::size (kPresetVerticalDjBooth), 540, 960 };
        case LP::verticalProducerBreakdown:
            return { kPresetVerticalProducerBreakdown, (int) std::size (kPresetVerticalProducerBreakdown), 540, 960 };
        case LP::verticalPolarKaleidoscope:
            return { kPresetVerticalPolarKaleidoscope, (int) std::size (kPresetVerticalPolarKaleidoscope), 540, 960 };
        case LP::verticalWovenSynthMv:
            return { kPresetVerticalWovenSynthMv, (int) std::size (kPresetVerticalWovenSynthMv), 540, 960 };
        case LP::verticalWinampShorts:
            return { kPresetVerticalWinampShorts, (int) std::size (kPresetVerticalWinampShorts), 540, 960 };
        case LP::youtubeTypeBeatMv:
            return { kPresetYoutubeTypeBeatMv, (int) std::size (kPresetYoutubeTypeBeatMv), 1280, 720 };
        case LP::soundcloudBannerStage:
            return { kPresetSoundcloudBannerStage, (int) std::size (kPresetSoundcloudBannerStage), 1280, 420 };
        case LP::squareAlbumCoverMv:
            return { kPresetSquareAlbumCoverMv, (int) std::size (kPresetSquareAlbumCoverMv), 800, 800 };
        case LP::vtuberCornerHud:
            return { kPresetVtuberCornerHud, (int) std::size (kPresetVtuberCornerHud), 720, 320 };
        case LP::twitchBottomRibbon:
            return { kPresetTwitchBottomRibbon, (int) std::size (kPresetTwitchBottomRibbon), 1440, 220 };
        case LP::milkdropDualDeck:
            return { kPresetMilkdropDualDeck, (int) std::size (kPresetMilkdropDualDeck), 1360, 760 };
        case LP::spectral3dGallery:
            return { kPresetSpectral3dGallery, (int) std::size (kPresetSpectral3dGallery), 1360, 760 };
        case LP::wovenNeonStage:
            return { kPresetWovenNeonStage, (int) std::size (kPresetWovenNeonStage), 1280, 720 };
        case LP::beatmakerLiveStream:
            return { kPresetBeatmakerLiveStream, (int) std::size (kPresetBeatmakerLiveStream), 1360, 760 };
        case LP::minimalMilkdropBar:
            return { kPresetMinimalMilkdropBar, (int) std::size (kPresetMinimalMilkdropBar), 1280, 720 };
        case LP::fullMilkdropCinema:
            return { kPresetFullMilkdropCinema, (int) std::size (kPresetFullMilkdropCinema), 0, 0 };
        case LP::fullMasteringLab:
            return { kPresetFullMasteringLab, (int) std::size (kPresetFullMasteringLab), 0, 0 };
        case LP::fullBeatmakerWall:
            return { kPresetFullBeatmakerWall, (int) std::size (kPresetFullBeatmakerWall), 0, 0 };
        case LP::fullDualVisualStage:
            return { kPresetFullDualVisualStage, (int) std::size (kPresetFullDualVisualStage), 0, 0 };
        case LP::fullBroadcastControl:
            return { kPresetFullBroadcastControl, (int) std::size (kPresetFullBroadcastControl), 0, 0 };
        case LP::fullSoundDesignerWall:
            return { kPresetFullSoundDesignerWall, (int) std::size (kPresetFullSoundDesignerWall), 0, 0 };
        case LP::fullLofiRadioLounge:
            return { kPresetFullLofiRadioLounge, (int) std::size (kPresetFullLofiRadioLounge), 0, 0 };
        case LP::stickBarBeatmaker:
            return { kStripBeatmaker, (int) std::size (kStripBeatmaker), 0, 250 };
        case LP::stickBarMastering:
            return { kStripMastering, (int) std::size (kStripMastering), 0, 250 };
        case LP::stickBarRadio:
            return { kStripRadio, (int) std::size (kStripRadio), 0, 250 };
        case LP::stickSideBeatmaker:
            return { kSideBeatmaker, (int) std::size (kSideBeatmaker), 360, 0 };
        case LP::stickSideMastering:
            return { kSideMastering, (int) std::size (kSideMastering), 360, 0 };
        case LP::stickSideVisuals:
            return { kSideVisuals, (int) std::size (kSideVisuals), 360, 0 };
        case LP::horizontalFull:
        case LP::horizontalBottom:
        default:
            return { kStripClassic, (int) std::size (kStripClassic), 0, 250 };
    }
}

static juce::String shortWireframeTagForModule (ModuleType t)
{
    switch (t)
    {
        case ModuleType::loudness:       return "LUFS";
        case ModuleType::oscilloscope:   return "OSC";
        case ModuleType::spectrum:       return "SPEC";
        case ModuleType::phase:          return "PHAS";
        case ModuleType::dynamics:       return "DYN";
        case ModuleType::waveform:       return "WAVE";
        case ModuleType::vuMeter:        return "VU";
        case ModuleType::spectrogram:    return "2D";
        case ModuleType::spectrogram3d:  return "3D";
        case ModuleType::stereoField:    return "ST";
        case ModuleType::stereoMap:      return "MAP";
        case ModuleType::virtuPet:       return "PET";
        case ModuleType::milkdrop:       return "MILK";
        case ModuleType::tempoKey:       return "BPM";
        case ModuleType::recorder:       return "REC";
        case ModuleType::systemMonitor:  return "SYS";
        case ModuleType::utility:        return "TOOL";
        case ModuleType::wovenScope:     return "WOVE";
        case ModuleType::harmonicRoll:   return "ROLL";
        case ModuleType::visualStage:    return "POLR";
        case ModuleType::winampPlayer:   return "AMP";
        case ModuleType::trackCard:      return "CARD";
        default:                         return "MOD";
    }
}

static bool isPrimaryWireframeModule (ModuleType t) noexcept
{
    return t == ModuleType::milkdrop
        || t == ModuleType::visualStage
        || t == ModuleType::harmonicRoll
        || t == ModuleType::winampPlayer
        || t == ModuleType::trackCard
        || t == ModuleType::spectrum;
}

static juce::String extraSearchAliasesForModule (ModuleType t)
{
    switch (t)
    {
        case ModuleType::loudness:
            return juce::String::fromUTF8 ("loudness lufs rms true peak \xe5\x93\x8d\xe5\xba\xa6 \xe7\x94\xb5\xe5\xb9\xb3");
        case ModuleType::oscilloscope:
            return juce::String::fromUTF8 ("oscilloscope osc lissajous xy \xe7\xa4\xba\xe6\xb3\xa2\xe5\x99\xa8");
        case ModuleType::spectrum:
            return juce::String::fromUTF8 ("spectrum fft eq analyzer \xe9\xa2\x91\xe8\xb0\xb1");
        case ModuleType::phase:
            return juce::String::fromUTF8 ("phase correlation mono \xe7\x9b\xb8\xe4\xbd\x8d");
        case ModuleType::dynamics:
            return juce::String::fromUTF8 ("dynamics dr crest dynamic range \xe5\x8a\xa8\xe6\x80\x81");
        case ModuleType::waveform:
            return juce::String::fromUTF8 ("waveform history scroll \xe6\xb3\xa2\xe5\xbd\xa2");
        case ModuleType::vuMeter:
            return juce::String::fromUTF8 ("vu meter needle analog \xe8\xa1\xa8\xe5\xa4\xb4 \xe6\x8c\x87\xe9\x92\x88");
        case ModuleType::spectrogram:
            return juce::String::fromUTF8 ("spectrogram waterfall 2d \xe8\xaf\xad\xe8\xb0\xb1 \xe7\x80\x91\xe5\xb8\x83");
        case ModuleType::spectrogram3d:
            return juce::String::fromUTF8 ("3d spectrogram terrain \xe4\xb8\x89\xe7\xbb\xb4\xe8\xaf\xad\xe8\xb0\xb1");
        case ModuleType::stereoField:
            return juce::String::fromUTF8 ("stereo field vectorscope pan \xe5\xa3\xb0\xe5\x9c\xba \xe5\xa3\xb0\xe5\x83\x8f");
        case ModuleType::stereoMap:
            return juce::String::fromUTF8 ("stereo map pan spectrum \xe5\xa3\xb0\xe5\x83\x8f\xe9\xa2\x91\xe8\xb0\xb1");
        case ModuleType::milkdrop:
            return juce::String::fromUTF8 ("milkdrop projectm vj mv shader \xe8\xa7\x86\xe8\xa7\x89 \xe4\xb8\x87\xe8\x8a\xb1\xe7\xad\x92");
        case ModuleType::tempoKey:
            return juce::String::fromUTF8 ("bpm tempo key pitch dj \xe8\x8a\x82\xe6\x8b\x8d \xe8\xb0\x83\xe6\x80\xa7 \xe9\x80\x9f\xe5\xba\xa6");
        case ModuleType::recorder:
            return juce::String::fromUTF8 ("recorder wav record \xe5\xbd\x95\xe9\x9f\xb3");
        case ModuleType::systemMonitor:
            return juce::String::fromUTF8 ("system monitor cpu gpu ram temp \xe7\x94\xb5\xe8\x84\x91\xe7\x8a\xb6\xe6\x80\x81 \xe7\x9b\x91\xe6\x8e\xa7 \xe6\xb8\xa9\xe5\xba\xa6");
        case ModuleType::utility:
            return juce::String::fromUTF8 ("utility clock notes timer stopwatch calculator \xe5\xb0\x8f\xe5\xb7\xa5\xe5\x85\xb7 \xe6\x97\xb6\xe9\x92\x9f \xe4\xbe\xbf\xe7\xad\xbe \xe7\xa7\x92\xe8\xa1\xa8");
        case ModuleType::wovenScope:
            return juce::String::fromUTF8 ("woven scope braid \xe7\xbc\x96\xe7\xbb\x87\xe7\xa4\xba\xe6\xb3\xa2");
        case ModuleType::harmonicRoll:
            return juce::String::fromUTF8 ("harmonic roll transcriber piano chord fifths tuner \xe6\x89\x92\xe8\xb0\xb1 \xe9\x92\xa2\xe7\x90\xb4 \xe8\xb0\x83\xe9\x9f\xb3 \xe4\xba\x94\xe5\xba\xa6\xe5\x9c\x88");
        case ModuleType::visualStage:
            return juce::String::fromUTF8 ("polar radar stage aurora \xe6\x9e\x81\xe5\x85\x89 \xe9\x9b\xb7\xe8\xbe\xbe");
        case ModuleType::winampPlayer:
            return juce::String::fromUTF8 ("winamp player mp3 radio skin \xe6\x92\xad\xe6\x94\xbe\xe5\x99\xa8 \xe5\x90\xac\xe6\xad\x8c \xe7\x94\xb5\xe5\x8f\xb0");
        case ModuleType::trackCard:
            return juce::String::fromUTF8 ("track card nameplate title cover \xe9\x93\xad\xe7\x89\x8c \xe6\xad\x8c\xe6\x9b\xb2\xe4\xbf\xa1\xe6\x81\xaf \xe5\xb0\x81\xe9\x9d\xa2");
        default:
            return {};
    }
}

// UI 密度缩放的判据区域（跨平台差异）：
//   · Windows：必须用 totalArea —— AppBar/stick 驻留会真实压缩 userArea，
//     条高拉大时若用 userArea 会把"屏幕变矮了"的假象喂给分级表；
//   · macOS：userArea（菜单栏 / Dock 是真实可用空间，且没有 stick/AppBar），
//     但必须换算回【物理像素】—— JUCE 的 userArea 是 Retina 缩放后的逻辑
//     points，200% Retina 下逻辑高度只有同尺寸 Windows 屏（150%）的一半，
//     会被 uiScaleForDisplay 误判为低分辨率屏（UI 整体缩到 0.75，工具栏里的
//     色票/预览块随之变小）。换成物理尺寸后，同一块物理屏两端拿到同一档位。
juce::Rectangle<int> resolveUiScaleArea (const juce::Displays::Display& display) noexcept
{
   #if JUCE_WINDOWS
    return display.totalArea;
   #else
    const double s = display.scale > 0.1 ? display.scale : 1.0;
    return { 0, 0,
             juce::roundToInt ((double) display.userArea.getWidth()  * s),
             juce::roundToInt ((double) display.userArea.getHeight() * s) };
   #endif
}
}  // namespace

namespace y2k::ui
{
void populateBuiltInPresetAccordionMetadata (int presetId, PresetAccordionItem& outItem)
{
    using LP = ModuleWorkspace::LayoutPreset;
    const auto lp = static_cast<LP> (presetId);

    std::vector<PresetTile> localTiles;
    const PresetTile* tilesPtr = nullptr;
    int tileCount = 0;
    float aspect = 1.65f;
    juce::String formTag = "16:9";
    juce::String enTitle;

    if (lp == LP::verticalCyberBeat
        || lp == LP::verticalCrtUnderground
        || lp == LP::verticalMinimalVocal
        || lp == LP::verticalFullBleedBeatMv
        || lp == LP::verticalMilkdropShorts)
    {
        const auto vId = (lp == LP::verticalCrtUnderground)   ? y2k::preset::VerticalFramePresetId::crtUnderground
                       : (lp == LP::verticalMinimalVocal)     ? y2k::preset::VerticalFramePresetId::minimalVocal
                       : (lp == LP::verticalFullBleedBeatMv)  ? y2k::preset::VerticalFramePresetId::fullBleedBeatMv
                       : (lp == LP::verticalMilkdropShorts)   ? y2k::preset::VerticalFramePresetId::milkdropShortsStage
                                                              : y2k::preset::VerticalFramePresetId::cyberBeat;
        const auto& meta = y2k::preset::getVerticalFramePresetMeta (vId);
        enTitle = meta.titleEn;
        localTiles.reserve (meta.tiles.size());
        for (const auto& vt : meta.tiles)
            localTiles.push_back ({ vt.type, vt.x0, vt.y0, vt.x1, vt.y1 });
        tilesPtr  = localTiles.data();
        tileCount = (int) localTiles.size();
        aspect    = 9.0f / 16.0f;
        formTag   = "9:16";
    }
    else
    {
        const auto spec = resolvePresetSpec (presetId);
        tilesPtr  = spec.tiles;
        tileCount = spec.count;
        if (isFullScreenTilePreset (presetId))
        {
            aspect  = 16.0f / 9.0f;
            formTag = "FULL";
        }
        else if (spec.targetW == 0 && spec.targetH > 0)
        {
            aspect  = 5.20f;
            formTag = "BAR";
        }
        else if (spec.targetW > 0 && spec.targetH == 0)
        {
            aspect  = 0.40f;
            formTag = "SIDE";
        }
        else if (spec.targetW > 0 && spec.targetH > 0)
        {
            aspect = juce::jlimit (0.35f, 5.50f, (float) spec.targetW / (float) spec.targetH);
            if (spec.targetW == 540 && spec.targetH == 960)
                formTag = "9:16";
            else if (spec.targetW == spec.targetH)
                formTag = "1:1";
            else
                formTag = (aspect >= 2.8f) ? "STRIP" : "WIN";
        }
    }

    outItem.previewAspect = aspect;
    outItem.formFactorTag = formTag;
    outItem.wireframeTiles.clear();

    juce::StringArray summaryNames;
    juce::String keywords = enTitle + " " + formTag;
    if (formTag == "9:16")
        keywords << juce::String::fromUTF8 (" vertical portrait shorts tiktok douyin reels \xe7\xab\x96\xe5\xb1\x8f \xe6\x8a\x96\xe9\x9f\xb3 \xe5\xbd\x95\xe5\xb1\x8f");
    else if (formTag == "FULL")
        keywords << juce::String::fromUTF8 (" fullscreen full wall stage \xe5\x85\xa8\xe5\xb1\x8f");
    else if (formTag == "BAR" || formTag == "STRIP")
        keywords << juce::String::fromUTF8 (" bar strip dock horizontal \xe6\xa8\xaa\xe6\x9d\xa1 \xe4\xbb\xbb\xe5\x8a\xa1\xe6\x9d\xa1 \xe9\xa1\xb6\xe6\xa0\x8f \xe5\xba\x95\xe6\xa0\x8f");
    else if (formTag == "SIDE")
        keywords << juce::String::fromUTF8 (" side sidebar vertical dock \xe4\xbe\xa7\xe6\xa0\x8f \xe8\xbe\xb9\xe6\xa0\x8f");

    for (int i = 0; i < tileCount && tilesPtr != nullptr; ++i)
    {
        const auto& t = tilesPtr[i];
        PresetWireframeTile wt;
        wt.x0        = t.x0;
        wt.y0        = t.y0;
        wt.x1        = t.x1;
        wt.y1        = t.y1;
        wt.shortTag  = shortWireframeTagForModule (t.type);
        wt.isPrimary = isPrimaryWireframeModule (t.type);
        outItem.wireframeTiles.push_back (std::move (wt));

        const juce::String dispName = getModuleDisplayName (t.type).trim();
        if (dispName.isNotEmpty() && ! summaryNames.contains (dispName))
            summaryNames.add (dispName);

        keywords << " " << moduleTypeToString (t.type)
                 << " " << dispName
                 << " " << extraSearchAliasesForModule (t.type);
    }

    outItem.moduleSummary  = summaryNames.joinIntoString (" + ");
    outItem.searchKeywords = keywords;
}
} // namespace y2k::ui

// ==========================================================
// FloatingModuleWindow —— 模块弹出独立窗口实现
//   无系统标题栏，ModulePanel 自身的 PinkXP 标题栏作为窗口 chrome。
//   关闭按钮触发 dock 回 workspace。
// ==========================================================
namespace
{
    struct FloatingSoftwareFlushPacer
    {
        double lastFlushEndMs  = 0.0;
        double lastFlushCostMs = 0.0;
        double emaFlushCostMs  = 0.0;
    };

    std::unordered_map<const void*, FloatingSoftwareFlushPacer>& floatingSoftwareFlushPacers()
    {
        static std::unordered_map<const void*, FloatingSoftwareFlushPacer> pacers;
        return pacers;
    }
}

Y2KmeterAudioProcessorEditor::FloatingModuleWindow::FloatingModuleWindow(
    const juce::String& name,
    ModulePanel& module,
    juce::Rectangle<int> savedBounds,
    std::function<void(ModulePanel&, juce::Rectangle<int>)> onDock,
    Y2KmeterAudioProcessorEditor* editor)
    : juce::DocumentWindow(name,
                           #if JUCE_WINDOWS
                            (module.getModuleType() == ModuleType::virtuPet
                             || (module.usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop()))
                                ? juce::Colours::transparentBlack
                                : (PinkXP::isGreenScreenBackdrop() ? PinkXP::chromaKeyGreen() : PinkXP::face),
                           #else
                            ((PinkXP::isOsWindowTransparentBackdrop()
                              || module.getModuleType() == ModuleType::virtuPet
                              || (module.usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop()))
                                ? juce::Colours::transparentBlack : PinkXP::face),
                           #endif
                            juce::DocumentWindow::minimiseButton,
                            false)
    , module_(module)
    , moduleSafe_(&module)
    , savedBounds_(savedBounds)
    , onDock_(std::move(onDock))
    , editor_(editor)
{
   #if JUCE_WINDOWS
    // Windows：Winamp/WMP/VirtuPet 无框异形窗口（纯 CPU 绘制）走原生 WS_EX_LAYERED + UpdateLayeredWindow；
    //   其余所有脱离浮窗始终保持 setOpaque(true) + 硬件 OpenGL（60-240 FPS，与嵌入态 100% 同管线），
    //   Steam Overlay 注入时自动切换无交换链 IDCompositionSurface 呈现（零 SwapBuffers / 零 IDXGISwapChain 钩子冲突）。
    const bool winLayeredShape = (module_.getModuleType() == ModuleType::virtuPet)
                                 || (module_.usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop());
    setOpaque (! winLayeredShape);
   #else
    const bool wantFramelessAlpha = PinkXP::isOsWindowTransparentBackdrop()
        || module_.getModuleType() == ModuleType::virtuPet
        || (module_.usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop());
    setOpaque (! wantFramelessAlpha);
   #endif

    // 子级 GL 宿主容器作为 DocumentWindow 内容，镜像 Y2KMainWindow → Editor 结构，
    //   避免 OpenGLContext 挂到顶层 peer 自身导致 Windows WM_PAINT 绕过 CachedImage 走软件绘制。
    setContentNonOwned (&glHost_, false);

    // Toybox：浮动态模块脱离 Editor 组件树，Editor 级全局监听器收不到它的
    //   鼠标事件，需把 director 作为 MouseListener 直接挂到面板上（§11.2）。
    if (editor_ != nullptr && editor_->toyDirector != nullptr)
    {
        module_.addMouseListener (editor_->toyDirector.get(), true);
        toyListenerAttached_ = true;
    }

    // 悬停提示：挂到 glHost_ 内，与模块共享浮窗 OpenGL 合成层，不会被子 GL HWND 遮挡
    tooltip_ = std::make_unique<Y2KTooltipWindow> (&glHost_);
    glOpacityPass_ = std::make_unique<y2k::ui::GlOpacityPass>();
    glWallpaperBackdropPass_ = std::make_unique<y2k::ui::GlWallpaperBackdropPass>();

   #if JUCE_WINDOWS
    winEdgeResizer_ = std::make_unique<y2k::winresize::BorderlessEdgeResizer> (*this, 5, 12);
    winEdgeResizer_->getAllowedEdgesMask = [this]() -> int
    {
        if (module_.usesCustomFramelessChrome()
            || module_.isFloatingLayoutLocked()
            || pseudoFullScreen_
            || exportBusyLocked_)
            return y2k::winresize::kNone;
        return y2k::winresize::kAll;
    };
    winEdgeResizer_->isPointExcluded = [this] (juce::Point<int> pt) -> bool
    {
        if (! moduleAttached_)
            return false;
        const auto localPt = module_.getLocalPoint (this, pt);
        return module_.getCloseButtonBoundsForTest().contains (localPt)
            || module_.getPopOutButtonBoundsForTest().contains (localPt)
            || module_.getControlButtonBoundsForTest().contains (localPt);
    };
    winEdgeResizer_->onResizeStarted = [this]()
    {
        if (! floatingInteractiveResizing_)
        {
            floatingInteractiveResizing_ = true;
            PinkXP::beginInteractiveWindowResize();
        }
    };
    winEdgeResizer_->onResizeEnded = [this]()
    {
        if (floatingInteractiveResizing_)
        {
            floatingInteractiveResizing_ = false;
            PinkXP::endInteractiveWindowResize();
        }
        if (auto it = floatingSoftwareFlushPacers().find (this); it != floatingSoftwareFlushPacers().end())
            it->second.lastFlushEndMs = 0.0;
        if (moduleAttached_)
        {
            const auto mt = module_.getModuleType();
            if (mt == ModuleType::waveform || mt == ModuleType::spectrogram)
                module_.resized();
            module_.repaint();
        }
        requestGlFrame();
        if (editor_ != nullptr)
            triggerAsyncUpdate();
    };
    juce::Component::addAndMakeVisible (winEdgeResizer_.get());
   #endif
}

Y2KmeterAudioProcessorEditor::FloatingModuleWindow::~FloatingModuleWindow()
{
    // 最先解绑 GL 上下文：保证 GL 线程彻底退出并释放本上下文 VBO/FBO/纹理，
    //   再销毁子组件/监听器，杜绝悬垂引用或跨上下文资源泄漏。
    cancelAsyncUpdates();
    detachGlContext (false, true);
    cancelCloakReveal (false);

   #if JUCE_WINDOWS
    winEdgeResizer_.reset();
    if (floatingInteractiveResizing_)
    {
        floatingInteractiveResizing_ = false;
        PinkXP::endInteractiveWindowResize();
    }
   #endif
    tooltip_.reset();
    detachHostedModule();
    clearContentComponent();
    floatingSoftwareFlushPacers().erase (this);
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::GlHostComponent::resized()
{
    if (owner_.moduleAttached_)
        if (auto* mod = owner_.moduleSafe_.getComponent())
            mod->setBounds (getLocalBounds());
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::attachHostedModule()
{
    if (moduleAttached_)
        return;

    auto* mod = moduleSafe_.getComponent();
    if (mod == nullptr)
        return;

    if (! toyListenerAttached_ && editor_ != nullptr && editor_->toyDirector != nullptr)
    {
        mod->addMouseListener (editor_->toyDirector.get(), true);
        toyListenerAttached_ = true;
    }

    glHost_.addAndMakeVisible (*mod);
    moduleAttached_ = true;
    mod->setBounds (glHost_.getLocalBounds());
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::detachHostedModule()
{
    if (toyListenerAttached_)
    {
        toyListenerAttached_ = false;
        if (auto* mod = moduleSafe_.getComponent();
            mod != nullptr && editor_ != nullptr && editor_->toyDirector != nullptr)
        {
            mod->removeMouseListener (editor_->toyDirector.get());
        }
    }

    if (! moduleAttached_)
        return;

    moduleAttached_ = false;
    if (auto* mod = moduleSafe_.getComponent())
        glHost_.removeChildComponent (mod);
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::beginCloakUntilFirstGlFrame()
{
   #if JUCE_WINDOWS
    auto* hwnd = reinterpret_cast<HWND> (getWindowHandle());
    if (hwnd == nullptr)
        return;

    firstGlFrameRendered_.store (false, std::memory_order_release);
    cloakRetryCount_ = 0;
    cloakTimerTicks_ = 0;
    if (y2kSetWindowsDwmCloak (hwnd, true))
    {
        cloakedUntilFirstGl_ = true;
        cloakStartMs_ = juce::Time::getMillisecondCounter();
        cloakRevealTimer_.startTimer (8);
    }
   #endif
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::cancelCloakReveal (bool uncloakNow)
{
    cloakRevealTimer_.stopTimer();
    if (! cloakedUntilFirstGl_)
        return;

    cloakedUntilFirstGl_ = false;
    cloakRetryCount_ = 0;
    cloakTimerTicks_ = 0;
   #if JUCE_WINDOWS
    if (uncloakNow)
        if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
            y2kSetWindowsDwmCloak (hwnd, false);
   #else
    juce::ignoreUnused (uncloakNow);
   #endif
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::tryRevealAfterFirstGlFrame (bool fromTimer)
{
    if (! cloakedUntilFirstGl_)
        return;

   #if JUCE_WINDOWS
    auto* hwnd = reinterpret_cast<HWND> (getWindowHandle());
    const auto nowMs = juce::Time::getMillisecondCounter();
    const bool firstGlDone = firstGlFrameRendered_.load (std::memory_order_acquire);

    // 冷启动恢复浮窗时，Editor::ctor 与 WASAPI 初始化可能先阻塞消息循环数百毫秒；
    //   首个真正进入消息循环的定时器滴答才开始计 250ms 超时预算，防止尚未跑首帧就被误超时揭幕。
    if (fromTimer)
    {
        if (cloakTimerTicks_ == 0 && ! firstGlDone)
            cloakStartMs_ = nowMs;
        ++cloakTimerTicks_;
    }

    const bool timedOut = (cloakTimerTicks_ >= 4) && (nowMs - cloakStartMs_ >= 250);
    const bool ready = firstGlDone && y2kHasVisibleChildHwnd (hwnd);
    if (ready || timedOut || hwnd == nullptr)
    {
        if (Y2K_DIAG_ENABLED())
        {
            const auto elapsed = nowMs - cloakStartMs_;
            Y2K_DIAG ("GL", "floating uncloak: " + moduleTypeToString (module_.getModuleType())
                                  + " elapsed=" + juce::String ((int) elapsed) + "ms"
                                  + " ready=" + juce::String (ready ? 1 : 0)
                                  + " timedOut=" + juce::String (timedOut ? 1 : 0)
                                  + " retries=" + juce::String (cloakRetryCount_));
        }
        cancelCloakReveal (true);
        return;
    }

    // 首帧 GL 已完成但 NativeContext::handleAsyncUpdate 仍在消息队列后方排队时，
    //   紧跟下一轮消息循环立即复检，做到子 GL HWND 显露后亚毫秒级揭幕。
    if (firstGlDone && cloakRetryCount_ < 6)
    {
        ++cloakRetryCount_;
        juce::Component::SafePointer<FloatingModuleWindow> safeWin (this);
        juce::MessageManager::callAsync ([safeWin]()
        {
            if (auto* w = safeWin.getComponent())
                w->tryRevealAfterFirstGlFrame (false);
        });
    }
   #else
    juce::ignoreUnused (fromTimer);
    cancelCloakReveal (true);
   #endif
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::paint (juce::Graphics& g)
{
    auto* mod = moduleSafe_.getComponent();
    if (mod == nullptr)
        return;

    if (wallpaperEmbedded_ && editor_ != nullptr)
    {
        if (glContext_.isAttached())
            return;

        juce::Image wpImg;
        uint64_t wpGen = 0;
        editor_->getWallpaperGlBackdropSnapshot (wpImg, wpGen);
        juce::ignoreUnused (wpGen);
        if (wpImg.isValid())
        {
            const int sx = juce::roundToInt (wallpaperUvRect_.getX() * (float) wpImg.getWidth());
            const int sy = juce::roundToInt (wallpaperUvRect_.getY() * (float) wpImg.getHeight());
            const int sw = juce::jmax (1, juce::roundToInt (wallpaperUvRect_.getWidth() * (float) wpImg.getWidth()));
            const int sh = juce::jmax (1, juce::roundToInt (wallpaperUvRect_.getHeight() * (float) wpImg.getHeight()));
            g.drawImage (wpImg, 0, 0, getWidth(), getHeight(), sx, sy, sw, sh);
        }
        else
        {
            g.fillAll (PinkXP::desktop);
        }
        return;
    }

   #if JUCE_WINDOWS
    if (mod->getModuleType() == ModuleType::milkdrop)
    {
        g.fillAll (PinkXP::isGreenScreenBackdrop() ? PinkXP::chromaKeyGreen() : PinkXP::face);
        return;
    }
   #endif

    // 透明覆层 / 桌宠 / 自定义无框多子窗（非绿幕）模式下跳过 DocumentWindow 的不透明底色填充，保持逐像素透明；
    //   其余模式下（因 OpenGLContext 挂在子组件 glHost_ 上，WM_PAINT 不会进入 module_）
    //   用卡片底色或绿幕色兜底，避免未覆盖区域透出未初始化黑底。
    const bool wantFramelessAlpha = PinkXP::isOsWindowTransparentBackdrop()
        || (mod->usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop());
    if (wantFramelessAlpha
        || mod->getModuleType() == ModuleType::virtuPet)
        return;

    if (glEnabledForModule_ || usesNativeLayeredAlpha())
    {
        g.fillAll (PinkXP::isGreenScreenBackdrop() ? PinkXP::chromaKeyGreen() : PinkXP::face);
        return;
    }

    juce::DocumentWindow::paint (g);
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::paintOverChildren (juce::Graphics& g)
{
    if (! wallpaperEmbedded_ || editor_ == nullptr || glContext_.isAttached())
        return;

    const float effAlpha = editor_->getEffectiveWallpaperMeterAlpha();
    if (effAlpha >= 0.999f)
        return;

    juce::Image wpImg;
    uint64_t wpGen = 0;
    editor_->getWallpaperGlBackdropSnapshot (wpImg, wpGen);
    juce::ignoreUnused (wpGen);
    if (! wpImg.isValid())
        return;

    const int sx = juce::roundToInt (wallpaperUvRect_.getX() * (float) wpImg.getWidth());
    const int sy = juce::roundToInt (wallpaperUvRect_.getY() * (float) wpImg.getHeight());
    const int sw = juce::jmax (1, juce::roundToInt (wallpaperUvRect_.getWidth() * (float) wpImg.getWidth()));
    const int sh = juce::jmax (1, juce::roundToInt (wallpaperUvRect_.getHeight() * (float) wpImg.getHeight()));
    juce::Graphics::ScopedSaveState ss (g);
    g.setOpacity (juce::jlimit (0.0f, 1.0f, 1.0f - effAlpha));
    g.drawImage (wpImg, 0, 0, getWidth(), getHeight(), sx, sy, sw, sh);
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::newOpenGLContextCreated()
{
    glContext_.setImageCacheSize (32 * 1024 * 1024);
    // Only allocate & compile GlDirectRenderer shaders for GlDirectModuleBase modules.
    // Non-GL modules (e.g. WinampModule, SystemMonitor, Loudness, Utility) use the
    // OpenGLContext solely for hardware DWM alpha / component compositing, so skipping
    // GlDirectRenderer eliminates shader compilation & VBO/FBO setup on window creation.
    if (dynamic_cast<GlDirectModuleBase*> (&module_) != nullptr)
    {
        if (glDirectRenderer_ == nullptr)
            glDirectRenderer_ = std::make_unique<GlDirectRenderer>();
        glDirectRenderer_->ensureInitialised (glContext_);
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::renderOpenGL()
{
    using namespace juce::gl;

    if (glClosing_.load (std::memory_order_acquire))
        return;

    glFrameCounter_.fetch_add (1, std::memory_order_relaxed);

   #if JUCE_WINDOWS
    // Windows 窗口模式下 DWM 合成器天然防撕裂：当由主窗 VBlankPacer 外部锁帧（非连续自旋渲染）
    // 或窗口边界拖拽期时，关闭 WGL 冗余 swapInterval(1)，避免浮窗独立 GL 线程与主窗 VBlank 叠加
    // 导致 SwapBuffers 二次等帧（60→30fps / 120→60fps 断崖掉帧）。
    const bool wantZeroSwap = PinkXP::isInteractiveWindowResizeActive()
                           || externalFramePacingActive_.load (std::memory_order_acquire);
    if (wantZeroSwap != glSwapIntervalZeroForResize_)
    {
        glContext_.setSwapInterval (wantZeroSwap ? 0 : 1);
        glSwapIntervalZeroForResize_ = wantZeroSwap;
    }
   #endif

    const float dpiScale = static_cast<float> (glContext_.getRenderingScale());
    const int   logicalH = glHost_.getHeight();
    const int   vw       = juce::jmax (1, juce::roundToInt ((float) glHost_.getWidth() * dpiScale));
    const int   vh       = juce::jmax (1, juce::roundToInt ((float) logicalH * dpiScale));

    // 清空目标帧缓冲（壁纸内嵌浮窗绘制对应屏幕裁剪 UV 壁纸底景；透明覆层清为 alpha=0；正常态清为卡片底色）
    const unsigned int targetFbo = glContext_.getFrameBufferID();
    glBindFramebuffer (GL_FRAMEBUFFER, targetFbo);
    glViewport (0, 0, vw, vh);
    glDisable (GL_SCISSOR_TEST);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (wallpaperEmbedded_ && editor_ != nullptr)
    {
        juce::Image wpImg;
        uint64_t wpGen = 0;
        editor_->getWallpaperGlBackdropSnapshot (wpImg, wpGen);
        if (glWallpaperBackdropPass_ != nullptr && wpImg.isValid())
        {
            glWallpaperBackdropPass_->drawBackdrop (glContext_, wpImg, wpGen, wallpaperUvRect_, 1.0f,
                                                    editor_->getEffectiveWallpaperBackdropGain());
        }
        else
        {
            const auto c = PinkXP::desktop;
            glClearColor (c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), 1.0f);
            glClear (GL_COLOR_BUFFER_BIT);
        }
    }
    else
    {
        const bool wantFramelessAlpha = PinkXP::isOsWindowTransparentBackdrop()
            || (module_.usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop());
        if (wantFramelessAlpha)
        {
            glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
        }
        else
        {
            const auto c = PinkXP::isGreenScreenBackdrop() ? PinkXP::chromaKeyGreen() : PinkXP::face;
            glClearColor (c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), 1.0f);
        }
        glClear (GL_COLOR_BUFFER_BIT);
    }

    if (moduleAttached_)
    {
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (&module_))
        {
            if (gmod->isVisible() && gmod->isShowing()
                && glDirectRenderer_ != nullptr
                && glDirectRenderer_->ensureInitialised (glContext_))
            {
                auto guard = glDirectRenderer_->beginFrame (vw, vh, targetFbo);
                glDirectRenderer_->renderModule (glHost_, *gmod, dpiScale, logicalH, vh, vw, vh);
                glDirectRenderer_->endFrame (guard);
            }
            else
            {
                if (glDirectRenderer_ != nullptr && ! glDirectRenderer_->isReady())
                {
                    gmod->setGlHostAvailable (false);
                    if (gmod->glDirectActive.exchange (false, std::memory_order_acq_rel))
                        gmod->forceRepaintImmediate();
                }
                gmod->diagSetVisible (false);
            }
        }
    }

    glViewport (0, 0, vw, vh);

    if (! firstGlFrameRendered_.exchange (true, std::memory_order_acq_rel))
    {
        juce::Component::SafePointer<FloatingModuleWindow> safeWin (this);
        juce::MessageManager::callAsync ([safeWin]()
        {
            if (auto* w = safeWin.getComponent())
                w->tryRevealAfterFirstGlFrame();
        });
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::renderOpenGLPostComponentBuffer()
{
    if (wallpaperEmbedded_ && editor_ != nullptr)
    {
        const float effAlpha = editor_->getEffectiveWallpaperMeterAlpha();
        if (effAlpha < 0.999f && glWallpaperBackdropPass_ != nullptr)
        {
            juce::Image wpImg;
            uint64_t wpGen = 0;
            editor_->getWallpaperGlBackdropSnapshot (wpImg, wpGen);
            if (wpImg.isValid())
                glWallpaperBackdropPass_->drawBackdrop (glContext_, wpImg, wpGen, wallpaperUvRect_, 1.0f - effAlpha,
                                                        editor_->getEffectiveWallpaperBackdropGain());
        }
        return;
    }

    if (PinkXP::isOsWindowTransparentBackdrop() && glOpacityPass_ != nullptr)
        glOpacityPass_->apply (glContext_, PinkXP::getTransparentOpacity());
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::openGLContextClosing()
{
    glSwapIntervalZeroForResize_ = false;
    if (glOpacityPass_ != nullptr)
        glOpacityPass_->release();
    if (glWallpaperBackdropPass_ != nullptr)
        glWallpaperBackdropPass_->release();
    if (glDirectRenderer_ != nullptr)
        glDirectRenderer_->releaseAll();

    if (moduleAttached_)
    {
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (&module_))
        {
            if (! glPreserveActiveOnClose_.load (std::memory_order_acquire))
                gmod->glDirectActive.store (false, std::memory_order_release);
            gmod->glTexUploadedGen.store (0, std::memory_order_release);
        }
    }
}

bool Y2KmeterAudioProcessorEditor::FloatingModuleWindow::usesNativeLayeredAlpha() const noexcept
{
   #if JUCE_WINDOWS
    return module_.usesCustomFramelessChrome();
   #else
    return false;
   #endif
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::syncBackdropTransparency (bool syncGl)
{
    if (wallpaperEmbedded_)
    {
        setColour (juce::ResizableWindow::backgroundColourId, PinkXP::face);
        if (! isOpaque())
            setOpaque (true);
        glContext_.setTransparentCompositionEnabled (false);
        if (! glClosing_.load (std::memory_order_acquire) && glContext_.isAttached())
            glContext_.triggerRepaint();
        repaint();
        return;
    }

    const bool wantTransparent  = PinkXP::isOsWindowTransparentBackdrop();
    const bool isVirtuPetWindow = (module_.getModuleType() == ModuleType::virtuPet);
    const bool wantFramelessAlpha = wantTransparent
        || isVirtuPetWindow
        || (module_.usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop());
    const auto* petMod = isVirtuPetWindow ? dynamic_cast<const VirtuPetModule*> (&module_) : nullptr;
    const bool petClickThrough = (petMod != nullptr && petMod->isTaskbarClickThroughEnabled());
    const bool allowClickThrough = (editor_ == nullptr || ! editor_->isPluginHost);
    const bool wantClickThrough = allowClickThrough && ! exportBusyLocked_
        && (PinkXP::isClickThroughBackdrop() || petClickThrough);
   #if JUCE_WINDOWS
    if (usesNativeLayeredAlpha())
    {
        // Winamp / WMP 无框异形浮窗，以及 Steam Overlay 单 GL 模式下的常规脱离浮窗（纯 CPU 绘制，不挂 OpenGL）：
        //   永久保持原生 WS_EX_LAYERED + UpdateLayeredWindow，避免创建第二套 SwapBuffers/DXGI 交换链
        //   引发 Steam 内嵌闪烁与误触截图，同时彻底免疫显卡驱动透明黑框。
        setColour (juce::ResizableWindow::backgroundColourId,
                   wantFramelessAlpha
                       ? juce::Colours::transparentBlack
                       : (PinkXP::isGreenScreenBackdrop() ? PinkXP::chromaKeyGreen() : PinkXP::face));
        if (isOpaque())
            setOpaque (false);
        if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
        {
            if (wantTransparent && ! y2kScreenSimulationActive())
            {
                if (y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (hwnd) && pseudoFullScreen_)
                    pseudoFullScreenRectPx_ = y2kGetWindowRectPx (this);
            }
            y2k::winutil::applyWindowsBorderlessColor (hwnd, wantFramelessAlpha);
            if (wantClickThrough != clickThroughApplied_)
            {
                y2k::winutil::applyWindowsLayeredClickThrough (hwnd, wantClickThrough);
                clickThroughApplied_ = wantClickThrough;
            }
        }
        syncTransparentOpacity();
        repaint();
        return;
    }

    if (module_.getModuleType() == ModuleType::milkdrop)
    {
        // 浮动态 Milkdrop 内含独立原生 WS_CHILD OpenGL GLView：
        //   Windows 下顶层 HWND 绝不能走 UpdateLayeredWindow (perPixel)，否则子 GL HWND 会被挖空为 alpha=0；
        //   保持 setOpaque(true)，透明 / 透明穿底模式改用 WS_EX_LAYERED + SetLayeredWindowAttributes(LWA_ALPHA) 整窗透明度。
        setColour (juce::ResizableWindow::backgroundColourId,
                   PinkXP::isGreenScreenBackdrop() ? PinkXP::chromaKeyGreen() : PinkXP::face);
        if (! isOpaque())
            setOpaque (true);
        if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
        {
            if (wantTransparent && ! y2kScreenSimulationActive())
            {
                if (y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (hwnd) && pseudoFullScreen_)
                    pseudoFullScreenRectPx_ = y2kGetWindowRectPx (this);
            }
            const LONG_PTR ex = GetWindowLongPtr (hwnd, GWL_EXSTYLE);
            if (wantTransparent)
            {
                LONG_PTR desired = (ex | WS_EX_LAYERED);
                if (wantClickThrough)
                    desired |= WS_EX_TRANSPARENT;
                else
                    desired &= ~static_cast<LONG_PTR> (WS_EX_TRANSPARENT);
                if (desired != ex)
                    SetWindowLongPtr (hwnd, GWL_EXSTYLE, desired);
                const float op = juce::jlimit (0.15f, 1.0f, PinkXP::getTransparentOpacity());
                SetLayeredWindowAttributes (hwnd, 0, (BYTE) juce::roundToInt (255.0f * op), LWA_ALPHA);
            }
            else
            {
                const LONG_PTR desired = ex & ~static_cast<LONG_PTR> (WS_EX_LAYERED | WS_EX_TRANSPARENT);
                if (desired != ex)
                {
                    SetWindowLongPtr (hwnd, GWL_EXSTYLE, desired);
                    RedrawWindow (hwnd, nullptr, nullptr,
                                  RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
                }
            }
            y2k::winutil::applyWindowsBorderlessColor (hwnd, wantTransparent);
        }
        clickThroughApplied_   = wantTransparent && wantClickThrough;
        transparentDwmApplied_ = wantTransparent;
        repaint();
        return;
    }

    juce::ignoreUnused (syncGl);
    // 常规 / GL 直渲染浮窗（Windows）：始终保持 setOpaque(true) + 硬件 OpenGLContext（60-240 FPS），
    //   零 HWND 重建、零 CPU UpdateLayeredWindow；透明 / 透明穿底切换 DirectComposition
    //   (DXGI_ALPHA_MODE_PREMULTIPLIED) + DwmEnableBlurBehindWindow，彻底杜绝各显卡黑底与掉帧。
    setColour (juce::ResizableWindow::backgroundColourId,
               wantFramelessAlpha ? juce::Colours::transparentBlack
                                  : (PinkXP::isGreenScreenBackdrop() ? PinkXP::chromaKeyGreen() : PinkXP::face));
    if (! isOpaque())
        setOpaque (true);

    glContext_.setTransparentCompositionEnabled (wantFramelessAlpha);
    glContext_.setSwapChainFreeCompositionEnabled (y2k::winutil::shouldAvoidSecondaryGlForSteamOverlayNow());

    if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
    {
        if (wantTransparent && ! y2kScreenSimulationActive())
        {
            if (y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (hwnd) && pseudoFullScreen_)
                pseudoFullScreenRectPx_ = y2kGetWindowRectPx (this);
        }

        const bool effectiveClickThrough = wantFramelessAlpha && wantClickThrough;
        if (effectiveClickThrough != clickThroughApplied_)
        {
            y2k::winutil::applyWindowsClickThrough (hwnd, effectiveClickThrough, wantFramelessAlpha);
            clickThroughApplied_   = effectiveClickThrough;
            transparentDwmApplied_ = wantFramelessAlpha;
        }
        else if (wantFramelessAlpha != transparentDwmApplied_)
        {
            y2k::winutil::applyWindowsDwmTransparency (hwnd, wantFramelessAlpha);
            transparentDwmApplied_ = wantFramelessAlpha;
        }
    }
    if (! glClosing_.load (std::memory_order_acquire) && glContext_.isAttached())
        glContext_.triggerRepaint();
    repaint();
   #else
    if (syncingBackdropPeer_ || backdropFsExitPending_)
        return;

   #if JUCE_MAC
    // 透明 / 透明穿底保护：原生全屏 Space 内严禁 removeFromDesktop()（会残留黑屏空 Space），
    //   且原生全屏背后无其他程序可透出（纯黑）。需要切换 peer 透明度时先退出原生全屏，
    //   退出动画结束后再重建 peer：进入透明 → 临时改用伪全屏（让开菜单栏与 Dock）；
    //   退出透明 → 还原原生全屏。
    {
        auto* p = getPeer();
        const bool semi = (p != nullptr)
                       && ((p->getStyleFlags() & juce::ComponentPeer::windowIsSemiTransparent) != 0);
        y2k::maclifecycle::installFullScreenTransitionTracker();
        if (p != nullptr && (semi != wantFramelessAlpha || wantTransparent)
            && (isFullScreen() || y2k::maclifecycle::isWindowInFullScreenTransition (getWindowHandle())))
        {
            backdropFsExitPending_ = true;
            backdropFullScreenWanted_ = true;
            if (isFullScreen())
                setFullScreen (false);
            continueBackdropSyncAfterFullScreenExit (syncGl, 60);
            return;
        }
    }
   #endif

    struct ReentrancyGuard
    {
        bool& flag;
        ~ReentrancyGuard() { flag = false; }
    };
    syncingBackdropPeer_ = true;
    ReentrancyGuard guard { syncingBackdropPeer_ };
    juce::ignoreUnused (guard);

    auto* curPeer = getPeer();
    const bool peerIsSemi = (curPeer != nullptr)
                         && ((curPeer->getStyleFlags() & juce::ComponentPeer::windowIsSemiTransparent) != 0);

    auto recreatePeerIfNeeded = [this] ()
    {
        const auto savedWinBounds = getBounds();
        const bool wasVisible     = isVisible();
        const bool wasOnTop       = floatingAlwaysOnTop_;
        removeFromDesktop();
        addToDesktop (getDesktopWindowStyleFlags());
       #if JUCE_WINDOWS
        if (auto* peer = getPeer())
            if (peer->getAvailableRenderingEngines().size() > 1)
                peer->setCurrentRenderingEngine (0);
       #endif
        setBounds (savedWinBounds);
        if (wasVisible)
            setVisible (true);
        if (wasOnTop)
        {
            // 先 false 再 true 绕过 JUCE setAlwaysOnTop 早退，确保新建 NSWindow 恢复置顶层级
            setAlwaysOnTop (false);
            setAlwaysOnTop (true);
            if (module_.requiresAlwaysFloating())
                y2k::maclifecycle::elevateWindowAboveFloating (getWindowHandle());
        }
        else
        {
            setAlwaysOnTop (false);
        }
    };

    if (wantFramelessAlpha)
    {
        // 进入透明覆层或无框异形窗口前先摘除 GL，避免 NSOpenGLView 遮断 CoreAnimation 逐像素透明
        if (syncGl && glEnabledForModule_)
            setOpenGlEnabledForBackdrop (false);

        setOpaque (false);
        setBackgroundColour (juce::Colours::transparentBlack);

        if (curPeer != nullptr && ! peerIsSemi)
            recreatePeerIfNeeded();
    }
    else
    {
        setOpaque (true);
        setBackgroundColour (PinkXP::face);

        if (curPeer != nullptr && peerIsSemi)
            recreatePeerIfNeeded();

        if (syncGl && glEnabledForModule_ && ! glContext_.isAttached())
            attachGlContextIfEligible();
    }

    if (auto* handle = getWindowHandle())
    {
        y2k::winutil::applyNativeClickThrough (handle, wantClickThrough, wantFramelessAlpha);
        y2k::winutil::applyNativeWindowOpacity (handle, wantTransparent, PinkXP::getTransparentOpacity());
        clickThroughApplied_ = wantClickThrough;
    }

   #if JUCE_MAC
    // 离开透明背景：若当前伪全屏是由透明保护临时替换原生全屏得来的，退出伪全屏并还原原生全屏
    if (! wantTransparent && pseudoFsForBackdrop_)
    {
        pseudoFsForBackdrop_ = false;
        if (pseudoFullScreen_ && ! isFullScreen())
        {
            togglePseudoFullScreen (true);
            const auto generation = ++backdropFullScreenGeneration_;
            juce::Component::SafePointer<FloatingModuleWindow> self (this);
            juce::Timer::callAfterDelay (50, [self, generation]()
            {
                if (auto* w = self.getComponent())
                    if (w->backdropFullScreenGeneration_ == generation && ! PinkXP::isTransparentBackdrop()
                        && ! w->isFullScreen() && ! w->pseudoFullScreen_ && ! w->isMinimised()
                        && ! y2k::maclifecycle::isWindowInFullScreenTransition (w->getWindowHandle()))
                        w->setFullScreen (true);
            });
        }
    }
   #endif
   #endif
}

#if JUCE_MAC
// 等待浮窗退出 macOS 原生全屏（异步 Space 动画）后继续背景模式同步：
//   triesLeft × 50ms ≈ 最长 3s；超时仍处于全屏时不强拆 NSWindow，避免孤立黑屏 Space。
void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::continueBackdropSyncAfterFullScreenExit (bool syncGl,
                                                                                                 int triesLeft)
{
    juce::Component::SafePointer<FloatingModuleWindow> self (this);
    juce::Timer::callAfterDelay (50, [self, syncGl, triesLeft]()
    {
        auto* w = self.getComponent();
        if (w == nullptr)
            return;

        const bool inTransition = y2k::maclifecycle::isWindowInFullScreenTransition (w->getWindowHandle());
        const bool stillFs      = w->isFullScreen() || inTransition;
        if (stillFs && triesLeft > 0)
        {
            // 请求时恰逢「进入全屏」动画（AppKit 会忽略 toggle）：动画结束后每 500ms 补发一次退出
            if (! inTransition && w->isFullScreen() && (triesLeft % 10) == 0)
                w->setFullScreen (false);
            w->continueBackdropSyncAfterFullScreenExit (syncGl, triesLeft - 1);
            return;
        }

        w->backdropFsExitPending_ = false;
        if (stillFs)
            return;

        const bool nowTransparent = PinkXP::isTransparentBackdrop();
        w->syncBackdropTransparency (syncGl);
        if (! w->backdropFullScreenWanted_ || w->isMinimised())
            return;

        if (nowTransparent)
        {
            if (! w->pseudoFullScreen_)
            {
                w->togglePseudoFullScreen (true);
                w->pseudoFsForBackdrop_ = w->pseudoFullScreen_;
            }
        }
        else if (! w->pseudoFullScreen_)
        {
            w->setFullScreen (true);
        }
    });
}
#endif

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::syncTransparentOpacity()
{
    if (wallpaperEmbedded_)
        return;
    const bool wantTransparent = PinkXP::isOsWindowTransparentBackdrop();
   #if JUCE_MAC
    if (auto* handle = getWindowHandle())
        y2k::winutil::applyNativeWindowOpacity (handle, wantTransparent, PinkXP::getTransparentOpacity());
   #else
   #if JUCE_WINDOWS
    if (module_.getModuleType() == ModuleType::milkdrop)
    {
        if (wantTransparent)
        {
            if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
            {
                const LONG_PTR ex = GetWindowLongPtr (hwnd, GWL_EXSTYLE);
                if ((ex & WS_EX_LAYERED) == 0)
                    SetWindowLongPtr (hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
                const float op = juce::jlimit (0.15f, 1.0f, PinkXP::getTransparentOpacity());
                SetLayeredWindowAttributes (hwnd, 0, (BYTE) juce::roundToInt (255.0f * op), LWA_ALPHA);
            }
        }
        return;
    }
   #endif
    if (! isOpaque() || usesNativeLayeredAlpha())
    {
        const float targetAlpha = wantTransparent
            ? juce::jlimit (0.15f, 1.0f, PinkXP::getTransparentOpacity())
            : 1.0f;
        if (std::abs (getAlpha() - targetAlpha) > 0.001f)
            setAlpha (targetAlpha);
        if (auto* milk = dynamic_cast<MilkdropModule*> (&module_))
            milk->repaint();
        return;
    }
    if (! wantTransparent)
        return;
    if (! glClosing_.load (std::memory_order_acquire) && glContext_.isAttached())
        glContext_.triggerRepaint();
    if (auto* milk = dynamic_cast<MilkdropModule*> (&module_))
        milk->repaint();
   #endif
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::attachGlContextIfEligible()
{
    // Milkdrop 浮动态已自带独立原生 GLView + OpenGLContext，严禁重复挂载嵌套 GL 上下文；
    // Windows 无框 Winamp/WMP 浮窗走原生 WS_EX_LAYERED + UpdateLayeredWindow（零显卡驱动黑框）。
    if (module_.getModuleType() == ModuleType::milkdrop || usesNativeLayeredAlpha())
    {
        glEnabledForModule_ = false;
        cancelCloakReveal (true);
        module_.setFloatingGlHosted (false);
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (&module_))
        {
            gmod->setGlFrameRequester (nullptr);
            gmod->setGlHostAvailable (false);
            if (gmod->glDirectActive.exchange (false, std::memory_order_acq_rel))
                gmod->forceRepaintImmediate();
            gmod->glTexUploadedGen.store (0, std::memory_order_release);
        }
        return;
    }

    glEnabledForModule_ = true;
    // syncGl=false：仅同步底层 peer 透明性，严禁回跳 setOpenGlEnabledForBackdrop → attachGlContextIfEligible 无限递归
    syncBackdropTransparency (false);

   #if JUCE_WINDOWS
    const bool attachNow = ! GlDirectRenderer::isGloballyDisabled();
   #else
    const bool wantFramelessAlpha = PinkXP::isTransparentBackdrop()
        || (module_.usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop());
    const bool attachNow = ! wantFramelessAlpha && ! GlDirectRenderer::isGloballyDisabled();
   #endif

    if (! attachNow)
    {
        cancelCloakReveal (true);
        module_.setFloatingGlHosted (false);
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (&module_))
        {
            gmod->setGlHostAvailable (false);
            if (gmod->glDirectActive.exchange (false, std::memory_order_acq_rel))
                gmod->forceRepaintImmediate();
        }
        return;
    }

    glClosing_.store (false, std::memory_order_release);
    glPreserveActiveOnClose_.store (false, std::memory_order_release);
    firstGlFrameRendered_.store (false, std::memory_order_release);

    // 先把模块切换到浮窗 GL 宿主并同步重建一帧全量快照，再 attach OpenGLContext，
    //   确保独立 GL 线程首帧一定拿到当前浮窗尺寸与完整纹理数据（零首帧空白 / 错尺）。
    if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (&module_))
    {
        gmod->setGlHostAvailable (true);
        juce::Component::SafePointer<FloatingModuleWindow> safeWin (this);
        gmod->setGlFrameRequester ([safeWin]()
        {
            if (auto* w = safeWin.getComponent())
                w->requestGlFrame();
        });
        gmod->forceRebuildGlSnapshot();
    }

    if (! glContext_.isAttached())
    {
       #if JUCE_MAC
        glContext_.setOpenGLVersionRequired (juce::OpenGLContext::openGL3_2);
       #endif
        glContext_.setRenderer (this);
        glContext_.setContinuousRepainting (false);
        glContext_.setComponentPaintingEnabled (true);
        // 独立 RenderThread（JUCE 补丁 0010）：避免多浮窗与主窗口在同一进程级
        //   RenderThread 上串行等待 SwapBuffers VSync，保持全窗口 VSync 且各自满帧。
        glContext_.setUseDedicatedRenderThread (true);
       #if JUCE_MAC
        glContext_.setComponentRepaintsPacedToDisplay (true);
       #else
        const bool extPaced = (editor_ != nullptr && editor_->processor.getAnalyserHub().isUsingExternalFrameClock());
        externalFramePacingActive_.store (extPaced, std::memory_order_release);
        glContext_.setExternalFramePacing (extPaced);
       #endif
        glContext_.setSwapChainFreeCompositionEnabled (
            y2k::winutil::shouldAvoidSecondaryGlForSteamOverlayNow());
        // 挂载到子容器 glHost_（而非顶层 FloatingModuleWindow），保证 WM_PAINT
        //   经 glHost_::paintWithinParentContext 命中 CachedImage，绝不退回软件 GDI 绘模块！
        glContext_.attachTo (glHost_);
    }
    else
    {
        glContext_.setSwapChainFreeCompositionEnabled (
            y2k::winutil::shouldAvoidSecondaryGlForSteamOverlayNow());
    }

    const bool attached = glContext_.isAttached();
    module_.setFloatingGlHosted (attached);

    if (! attached)
    {
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (&module_))
        {
            gmod->setGlFrameRequester (nullptr);
            gmod->setGlHostAvailable (false);
            if (gmod->glDirectActive.exchange (false, std::memory_order_acq_rel))
                gmod->forceRepaintImmediate();
        }
        cancelCloakReveal (true);
        return;
    }

    requestGlFrame();
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::detachGlContext (bool targetHostHasGl, bool hideNativeWindow)
{
    glClosing_.store (true, std::memory_order_release);
    glPreserveActiveOnClose_.store (targetHostHasGl, std::memory_order_release);
    cancelAsyncUpdates();
    cancelCloakReveal (false);

   #if JUCE_WINDOWS
    // 先在 Win32 层即时隐藏顶层窗口，避免 glContext_.detach() 销毁子 GL HWND 时
    //   把底层父 HWND 暴露闪一帧；不走 JUCE setVisible(false) 以避免提前重入 releaseResources。
    if (hideNativeWindow)
        if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
            ShowWindow (hwnd, SW_HIDE);
   #else
    juce::ignoreUnused (hideNativeWindow);
   #endif

    auto* gmod = moduleAttached_ ? dynamic_cast<GlDirectModuleBase*> (&module_) : nullptr;
    if (gmod != nullptr)
        gmod->setGlFrameRequester (nullptr);

    // 必须无条件 detach：即使 nativeContext 暂时为空（isAttached()==false），attachment 可能仍已注册，
    //   跳过 detach 会导致析构期 ComponentMovementWatcher 重入 attach/detach。
    glContext_.detach();
    glContext_.setRenderer (nullptr);
    glDirectRenderer_.reset();

    if (! moduleAttached_)
        return;

    module_.setFloatingGlHosted (false);

    if (gmod != nullptr)
    {
        if (! targetHostHasGl)
            gmod->glDirectActive.store (false, std::memory_order_release);
        gmod->glTexUploadedGen.store (0, std::memory_order_release);
        gmod->glForceTrailClear.store (true, std::memory_order_release);

        if (editor_ != nullptr && ! editor_->editorBeingDestructed)
        {
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (editor_);
            gmod->setGlFrameRequester ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                    ed->RequestGlFrame();
            });
            gmod->setGlHostAvailable (editor_->openGLContext.isAttached()
                                      && ! GlDirectRenderer::isGloballyDisabled());
        }
        else
        {
            gmod->setGlFrameRequester (nullptr);
            gmod->setGlHostAvailable (false);
        }
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::requestGlFrame()
{
    if (powerFrozen_.load (std::memory_order_acquire))
        return;

    if (! glClosing_.load (std::memory_order_acquire) && glContext_.isAttached())
    {
        // 首帧尚未落屏（Windows DWMWA_CLOAK 遮罩等待首帧揭幕）时直接唤醒渲染，避免延迟揭幕
        if (! firstGlFrameRendered_.load (std::memory_order_acquire))
            glContext_.triggerRepaint();
        else
            glContext_.triggerRepaintPacedToDisplay();
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::setPowerFrozen (bool frozen) noexcept
{
    const bool wasFrozen = powerFrozen_.exchange (frozen, std::memory_order_acq_rel);
    if (auto* pet = dynamic_cast<VirtuPetModule*> (getHostedModule()))
        pet->setSimulationPaused (frozen);
    if (wasFrozen && ! frozen && ! glClosing_.load (std::memory_order_acquire))
    {
        if (glContext_.isAttached())
            glContext_.triggerRepaint();
        repaint();
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::setExternalFramePacing (bool shouldPace)
{
   #if ! JUCE_MAC
    externalFramePacingActive_.store (shouldPace, std::memory_order_release);
    glContext_.setExternalFramePacing (shouldPace);
   #else
    juce::ignoreUnused (shouldPace);
   #endif
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::flushPacedRepaint()
{
    if (powerFrozen_.load (std::memory_order_acquire))
        return;

    if (! glClosing_.load (std::memory_order_acquire) && glContext_.isAttached())
    {
        glContext_.flushPacedRepaint();
        return;
    }

    // 软件浮窗（如 Steam Overlay 单 GL 兼容模式下的 WS_EX_LAYERED 脱离窗）：
    //   · 常规小尺寸且快速完成（<= 6.5 ms）时在 VBlank 同拍立即冲刷，保持满 60 FPS；
    //   · 超大面积（> 700,000 逻辑像素，如 1080p/2K/4K 全屏）或软件绘制 + UpdateLayeredWindow 耗时 > 6.5 ms 时，
    //     启用自适应帧间隔保护（占空比上限 ~40%，预留 >= 60% 消息线程空闲给输入事件与主窗 GL），
    //     同时抑制 120/144/240 Hz 显示器在大尺寸软件浮窗上高频同步阻塞消息线程。
    if (! flushingSoftwareRepaint_ && isVisible() && ! isIconicOrMinimised())
    {
        if (auto* peer = getPeer())
        {
            auto& pacer = floatingSoftwareFlushPacers()[this];
            const double nowMs = juce::Time::getMillisecondCounterHiRes();
            const juce::int64 logicalArea = (juce::int64) getWidth() * (juce::int64) getHeight();
            const double refCostMs = juce::jmax (pacer.lastFlushCostMs, pacer.emaFlushCostMs);

            double minIntervalMs = 0.0;
            if (refCostMs > 6.5 || logicalArea > 700000)
                minIntervalMs = juce::jlimit (15.5, 66.0, juce::jmax (15.5, refCostMs * 2.5));
            else if (logicalArea > 350000)
                minIntervalMs = 14.5;

            if (minIntervalMs > 0.0 && pacer.lastFlushEndMs > 0.0
                && (nowMs - pacer.lastFlushEndMs) < minIntervalMs)
            {
                return;
            }

            const juce::ScopedValueSetter<bool> guard (flushingSoftwareRepaint_, true, false);
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            peer->performAnyPendingRepaintsNow();
            const double t1 = juce::Time::getMillisecondCounterHiRes();
            const double costMs = juce::jmax (0.0, t1 - t0);

            if (costMs >= 0.15 || logicalArea <= 200000)
            {
                pacer.lastFlushEndMs  = t1;
                pacer.lastFlushCostMs = costMs;
                pacer.emaFlushCostMs  = (pacer.emaFlushCostMs <= 0.0)
                                            ? costMs
                                            : (pacer.emaFlushCostMs * 0.70 + costMs * 0.30);
            }
        }
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::setOpenGlEnabledForBackdrop (bool enabled)
{
    if (! glEnabledForModule_)
        return;

    if (! enabled)
    {
        glClosing_.store (true, std::memory_order_release);
        glPreserveActiveOnClose_.store (false, std::memory_order_release);
        cancelCloakReveal (true);
        glContext_.detach();
        glContext_.setRenderer (nullptr);
        glDirectRenderer_.reset();
        module_.setFloatingGlHosted (false);
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (&module_))
        {
            gmod->setGlHostAvailable (false);
            if (gmod->glDirectActive.exchange (false, std::memory_order_acq_rel))
                gmod->forceRepaintImmediate();
            gmod->glTexUploadedGen.store (0, std::memory_order_release);
        }
        repaint();
        return;
    }

    const bool wantFramelessAlpha = PinkXP::isTransparentBackdrop()
        || (module_.usesCustomFramelessChrome() && ! PinkXP::isGreenScreenBackdrop());
    if (! wantFramelessAlpha && ! glContext_.isAttached())
        attachGlContextIfEligible();
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::closeButtonPressed()
{
    cancelAsyncUpdates();  // 取消 resize 触发的 pending async update，防止引用已删除窗口
    if (onDock_)
    {
        // 先拷到本地栈再调用，防止回调释放 FloatingModuleWindow 导致 onDock_ 闭包自毁 UAF
        auto cb = onDock_;
        cb (module_, savedBounds_);
    }
}

bool Y2KmeterAudioProcessorEditor::FloatingModuleWindow::keyPressed(
    const juce::KeyPress& key) {
  if (editor_ != nullptr && editor_->isMilkdropExportBusy())
      return true;
  // 纯仪表隐藏态：浮动窗口聚焦时按 Esc 也可一键解除隐藏模式（壁纸模式下不解除壁纸纯仪表态，不干扰文本编辑与模态窗）
  if (editor_ != nullptr && key == juce::KeyPress::escapeKey
      && editor_->isPureMeterLocked()
      && ! editor_->wallpaperModeActive_
      && juce::Component::getCurrentlyModalComponent() == nullptr
      && dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) == nullptr)
  {
      editor_->setChromeVisible (true);
      return true;
  }
  // Standalone 聚焦快捷切换：Ctrl+P 在「透明穿底模式 <-> 非绿幕模式」之间往返切换
  if (editor_ != nullptr && ! editor_->isPluginHost)
  {
      const auto mods = key.getModifiers();
      const int  code = key.getKeyCode();
      if (mods.isCtrlDown() && ! mods.isAltDown() && ! mods.isShiftDown()
          && (code == 'P' || code == 'p'))
      {
          if (editor_->onCtrlPShortcutPressed)
          {
              editor_->onCtrlPShortcutPressed();
              return true;
          }
      }
  }

  // Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y 撤回与重做：转发给主工作区（TextEditor 聚焦时自动让行）
  if (editor_ != nullptr && editor_->getWorkspace() != nullptr
      && editor_->getWorkspace()->handleUndoRedoKeyPress (key))
    return true;

  // 浮动 Milkdrop 有独立的 GLView 本地渲染器（Editor renderer 已被挂起），
  // 键盘事件必须直接路由到本窗口的模块，调用其公开 API 以操作本地渲染器。
  // 不能转发给 Editor::keyPressed，否则会误操作 workspace 中其它嵌入态 Milkdrop。
  if (auto* milk = dynamic_cast<MilkdropModule*>(&module_)) {
    if (! milk->isKeyboardControlEnabled() || milk->isExportBusy())
      return false;
    if (key == juce::KeyPress::leftKey)  { milk->prevPreset();   return true; }
    if (key == juce::KeyPress::rightKey) { milk->nextPreset();   return true; }
    if (key == juce::KeyPress::spaceKey) { milk->randomPreset(); return true; }
  }
  return false;
}

bool Y2KmeterAudioProcessorEditor::FloatingModuleWindow::isIconicOrMinimised() const noexcept
{
    if (isMinimised())
        return true;
   #if JUCE_WINDOWS
    if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
        if (IsIconic (hwnd) != FALSE)
            return true;
   #endif
    return false;
}

bool Y2KmeterAudioProcessorEditor::FloatingModuleWindow::tryGetPersistableScreenBounds (juce::Rectangle<int>& outBounds) const noexcept
{
    if (pseudoFullScreen_ || isFullScreen() || isIconicOrMinimised())
        return false;

    const auto b = getScreenBounds();
    if (b.isEmpty())
        return false;

   #if JUCE_WINDOWS
    // Win32 任务栏最小化/还原过渡期 WM_MOVE/WM_SIZE 可能上报 (-32000, -32000) 图标化坐标
    if (b.getX() <= -16000 || b.getY() <= -16000)
        return false;
   #endif

    outBounds = b;
    return true;
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::minimisationStateChanged (bool isNowMinimised)
{
    juce::DocumentWindow::minimisationStateChanged (isNowMinimised);

    if (! isNowMinimised)
    {
        requestGlFrame();
        if (auto* mod = moduleSafe_.getComponent();
            mod != nullptr && editor_ != nullptr && ! editor_->editorBeingDestructed && mod->requiresAlwaysFloating())
            editor_->enforceAlwaysFloatingAboveMain();
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::checkManualResizeExitFromPseudoFullScreen() noexcept
{
    if (! pseudoFullScreen_ || applyingPseudoFullScreen_ || syncingBackdropPeer_ || isIconicOrMinimised() || ! isShowing())
        return;

   #if JUCE_WINDOWS
    if (! y2kScreenSimulationActive() && ! pseudoFullScreenRectPx_.isEmpty())
    {
        const auto winPx = y2kGetWindowRectPx (this);
        if (winPx.isEmpty() || winPx.getX() <= -16000 || winPx.getY() <= -16000)
            return;

        Y2KMonitorPx mon;
        const bool haveMon  = y2kGetMonitorPxForWindow (this, mon) && ! mon.work.isEmpty();
        const bool workSame = (! haveMon || pseudoFullScreenWorkPx_.isEmpty() || mon.work == pseudoFullScreenWorkPx_);
        const bool mouseDragging = juce::ModifierKeys::getCurrentModifiersRealtime().isLeftButtonDown();
        constexpr int kTolPx = 4;
        if ((workSame || mouseDragging)
            && (std::abs (winPx.getX()      - pseudoFullScreenRectPx_.getX())      > kTolPx
             || std::abs (winPx.getY()      - pseudoFullScreenRectPx_.getY())      > kTolPx
             || std::abs (winPx.getWidth()  - pseudoFullScreenRectPx_.getWidth())  > kTolPx
             || std::abs (winPx.getHeight() - pseudoFullScreenRectPx_.getHeight()) > kTolPx))
        {
            pseudoFullScreen_               = false;
            getProperties().set ("y2k.pseudoFullScreen", false);
            pseudoFsForBackdrop_            = false;
            pseudoFullScreenBounds_         = {};
            pseudoFullScreenRectPx_         = {};
            pseudoFullScreenWorkPx_         = {};
            pseudoFullScreenEdgeCheckTicks_ = 0;
            preFullScreenBounds_            = {};
            preFullScreenRectPx_            = {};
        }
        return;
    }
   #endif

    if (! pseudoFullScreenBounds_.isEmpty())
    {
        const auto curB = getBounds();
        constexpr int kTolLogical = 3;
        if (std::abs (curB.getX()      - pseudoFullScreenBounds_.getX())      > kTolLogical
         || std::abs (curB.getY()      - pseudoFullScreenBounds_.getY())      > kTolLogical
         || std::abs (curB.getWidth()  - pseudoFullScreenBounds_.getWidth())  > kTolLogical
         || std::abs (curB.getHeight() - pseudoFullScreenBounds_.getHeight()) > kTolLogical)
        {
            pseudoFullScreen_       = false;
            getProperties().set ("y2k.pseudoFullScreen", false);
            pseudoFsForBackdrop_    = false;
            pseudoFullScreenBounds_ = {};
            preFullScreenBounds_    = {};
        }
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::resized()
{
    DocumentWindow::resized();
    if (isIconicOrMinimised() || getLocalBounds().isEmpty())
        return;

    checkManualResizeExitFromPseudoFullScreen();

    glHost_.setBounds (getLocalBounds());
   #if JUCE_WINDOWS
    if (winEdgeResizer_ != nullptr)
    {
        const auto local = getLocalBounds();
        if (winEdgeResizer_->getBounds() != local)
            winEdgeResizer_->setBounds (local);
        if (getIndexOfChildComponent (winEdgeResizer_.get()) != getNumChildComponents() - 1)
            winEdgeResizer_->toFront (false);
    }
   #endif
    if (moduleAttached_)
    {
        module_.setBounds (glHost_.getLocalBounds());
        if (exportLockShield_ != nullptr)
        {
            exportLockShield_->setBounds (glHost_.getLocalBounds());
            if (exportLockShield_->isVisible())
                exportLockShield_->toFront (false);
        }
        requestGlFrame();
        // resize → 更新持久化 screenBounds；拖拽进行中延后到 onResizeEnded 再落盘，避免每帧触发 XML 通知。
       #if JUCE_WINDOWS
        if (editor_ != nullptr && ! floatingInteractiveResizing_)
            triggerAsyncUpdate();
       #else
        if (editor_ != nullptr)
            triggerAsyncUpdate();
       #endif
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::setExportBusyLocked (bool locked)
{
    exportBusyLocked_ = locked;
    if (locked)
    {
        if (exportLockShield_ == nullptr)
        {
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (editor_);
            exportLockShield_ = std::make_unique<y2k::video_export::VideoExportBusyShield> ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                    if (ed->exportVideoDialog_ != nullptr)
                        ed->exportVideoDialog_->toFront (true);
            });
            glHost_.addChildComponent (*exportLockShield_);
        }
        exportLockShield_->setBounds (glHost_.getLocalBounds());
        exportLockShield_->setVisible (true);
        exportLockShield_->toFront (false);
    }
    else if (exportLockShield_ != nullptr)
    {
        exportLockShield_->setVisible (false);
    }
    syncBackdropTransparency (false);
    glHost_.repaint();
    repaint();
    requestGlFrame();
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::handleAsyncUpdate()
{
    if (editor_ == nullptr) return;
    auto* mod = moduleSafe_.getComponent();
    if (mod == nullptr) return;

    // 仅 Milkdrop 浮窗仍依赖 Editor 共享帧尺寸探测；其余模块已有独立 GL 上下文，
    //   无需拖动浮窗时多余触发主窗口全屏重绘。
    if (mod->getModuleType() == ModuleType::milkdrop)
        editor_->repaint();
    else
        requestGlFrame();

    // v3.0.1：伪全屏 / macOS 原生全屏 / 任务栏最小化（Win32 iconic -32000,-32000）
    //   只是临时视图，严禁写回 workspace 的"浮动窗口尺寸"，避免覆盖真实桌面坐标。
    juce::Rectangle<int> persistBounds;
    if (! tryGetPersistableScreenBounds (persistBounds))
        return;

    // 更新 workspace 浮动状态屏幕坐标（持久化用）
    if (editor_->workspace)
        editor_->workspace->updateFloatingStateScreenBounds(
            mod->getModuleId(), persistBounds);
}

juce::BorderSize<int> Y2KmeterAudioProcessorEditor::FloatingModuleWindow::getBorderThickness() const
{
    // 无边框设计：窗口内容（ModulePanel）紧贴窗口边缘
    return {};
}

#if JUCE_WINDOWS
int Y2KmeterAudioProcessorEditor::FloatingModuleWindow::getDesktopWindowStyleFlags() const
{
    // 剥离 windowIsResizable 以防止 JUCE WM_NCHITTEST 在无 WS_THICKFRAME 的 WS_POPUP 窗口上
    // 拦截四边拖拽却被 DefWindowProc 忽略；改为全透明 8 向 BorderlessEdgeResizer 接管。
    return juce::DocumentWindow::getDesktopWindowStyleFlags() & ~juce::ComponentPeer::windowIsResizable;
}
#endif

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::applyModuleResizeLimits()
{
    // 与嵌入态完全一致：不能比模块自身的最小尺寸更小
    setResizeLimits (juce::jmax (1, module_.getMinWidth()),
                     juce::jmax (1, module_.getMinHeight()),
                     0x3fffffff, 0x3fffffff);
}

// ----------------------------------------------------------
// v3.0.1：浮动模块窗口抬头双击 → 伪全屏 / 恢复
//   · Windows：铺满当前显示器的 userArea（已扣除任务栏，**不覆盖任务栏**）；
//     走物理像素 MoveWindow —— 与主窗口 toggleFakeFullScreen 同一套口径，
//     避免混合 DPI 下 setBounds(userArea) 把窗口甩到另一块屏；
//   · macOS：走原生 setFullScreen（独立 Space，覆盖菜单栏/Dock）；
//   · 尺寸约束本来就是"模块最小尺寸 ~ 0x3fffffff"，全屏尺寸不会撞到上限，
//     因此这里不需要像主窗口那样接管 constrainer。
//   · 全屏期间不把窗口几何回写 workspace（见 handleAsyncUpdate），
//     否则停靠回工作区时会变成一整屏大小。
// ----------------------------------------------------------
void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::togglePseudoFullScreen (bool fromBackdrop)
{
    if (module_.usesCustomFramelessChrome() && ! pseudoFullScreen_ && ! fromBackdrop)
        return;
   #if JUCE_MAC
    if (! fromBackdrop)
    {
        ++backdropFullScreenGeneration_;
        pseudoFsForBackdrop_ = false;
        backdropFullScreenWanted_ = false;
        if (backdropFsExitPending_)
            return;
    }
    // 透明 / 透明穿底保护：原生全屏 Space 背后无其他程序可透出（纯黑），
    //   透明背景下改走伪全屏（userArea，让开菜单栏与 Dock）；已在伪全屏时同样走伪全屏分支退出。
    if (isFullScreen() || (! pseudoFullScreen_ && ! PinkXP::isTransparentBackdrop()))
    {
        setFullScreen (! isFullScreen());
        return;
    }
   #else
    // L 锁定：禁止浮窗进入伪全屏，但允许从伪全屏退出还原（与主窗口一致）
    if (floatingLockLimitsValid_ && ! pseudoFullScreen_ && ! fromBackdrop)
        return;
   #endif

    const juce::ScopedValueSetter<bool> applyGuard (applyingPseudoFullScreen_, true);

    if (! pseudoFullScreen_)
    {
        preFullScreenBounds_ = getBounds();

       #if JUCE_WINDOWS
        preFullScreenRectPx_ = y2kGetWindowRectPx (this);
        Y2KMonitorPx monPx;
        if (! y2kScreenSimulationActive()
             && y2kGetMonitorPxForWindow (this, monPx)
             && ! monPx.work.isEmpty())
        {
            const auto targetRect = y2kComputeSafePseudoFullScreenRectPx (monPx);
            applyModuleResizeLimits();
            y2kMoveWindowToRectPx (this, targetRect);
            y2kReapplyDwmTransparencyIfActive (this);
            const auto actualPx = y2kGetWindowRectPx (this);
            pseudoFullScreenRectPx_ = actualPx.isEmpty() ? targetRect : actualPx;
            pseudoFullScreenBounds_ = getBounds();
            pseudoFullScreenWorkPx_ = monPx.work;
            pseudoFullScreenEdgeCheckTicks_ = 0;
            pseudoFullScreen_ = true;
            getProperties().set ("y2k.pseudoFullScreen", true);
            triggerAsyncUpdate();
            return;
        }
       #endif

        if (auto* display = juce::Desktop::getInstance().getDisplays()
                                .getDisplayForPoint (getScreenBounds().getCentre()))
        {
            auto target = display->userArea;
           #if JUCE_WINDOWS
            if (! y2kScreenSimulationActive() && target.contains (display->totalArea) && target.getHeight() > 2)
                target = target.withTrimmedBottom (1);
           #endif
            setBounds (target);
        }

       #if JUCE_WINDOWS
        y2kReapplyDwmTransparencyIfActive (this);
       #endif
        pseudoFullScreenBounds_ = getBounds();
        pseudoFullScreen_ = true;
        getProperties().set ("y2k.pseudoFullScreen", true);
    }
    else
    {
        const bool wasLocked = floatingLockLimitsValid_;
        if (wasLocked)
            applyModuleResizeLimits();

        pseudoFullScreen_       = false;
        getProperties().set ("y2k.pseudoFullScreen", false);
        pseudoFsForBackdrop_    = false;
        pseudoFullScreenBounds_ = {};
       #if JUCE_WINDOWS
        pseudoFullScreenRectPx_ = {};
        pseudoFullScreenWorkPx_ = {};
        pseudoFullScreenEdgeCheckTicks_ = 0;
        if (! y2kScreenSimulationActive()
            && ! preFullScreenRectPx_.isEmpty()
            && y2kIsRectOnAnyMonitorPx (preFullScreenRectPx_))
        {
            auto restorePx = preFullScreenRectPx_;
            Y2KMonitorPx monPx;
            if (y2kGetMonitorPxForPoint (restorePx.getCentre(), monPx))
                restorePx = y2kAvoidTrueFullScreenRectPx (restorePx, monPx);
            y2kMoveWindowToRectPx (this, restorePx);
            preFullScreenRectPx_ = {};
        }
        else
       #endif
        {
            setBounds (preFullScreenBounds_);
        }

       #if JUCE_WINDOWS
        y2kReapplyDwmTransparencyIfActive (this);
       #endif

        if (wasLocked)
            setLayoutLocked (true);
    }

    if (auto it = floatingSoftwareFlushPacers().find (this); it != floatingSoftwareFlushPacers().end())
        it->second.lastFlushEndMs = 0.0;

    triggerAsyncUpdate();
}

#if JUCE_WINDOWS
void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::ensureWindowOnScreenWin()
{
    if (! isShowing() || isMinimised() || y2kScreenSimulationActive())
        return;

    // 防御：系统快捷键或外部发 SC_MAXIMIZE 让浮窗进入 SW_SHOWMAXIMIZED 真全屏时，
    // 立刻拉回安全的假全屏（避免 FSO 黑屏与遮挡任务栏）。
    if (isFullScreen())
    {
        setFullScreen (false);
        if (! pseudoFullScreen_)
            togglePseudoFullScreen (true);
        return;
    }

    const auto winPx = y2kGetWindowRectPx (this);
    if (winPx.isEmpty())
        return;

    Y2KMonitorPx mon;
    if (! y2kGetMonitorPxForWindow (this, mon) || mon.work.isEmpty())
        return;

    checkManualResizeExitFromPseudoFullScreen();

    if (pseudoFullScreen_ && ! pseudoFullScreenRectPx_.isEmpty())
    {
        const bool coversNow = y2k::winfs::rectCoversMonitor (y2kToWinFsRect (winPx),
                                                              y2kToWinFsRect (mon.total));
        const bool workChanged = (mon.work != pseudoFullScreenWorkPx_);
        const bool edgeRecheck = y2k::winfs::rectCoversMonitor (y2kToWinFsRect (mon.work),
                                                                y2kToWinFsRect (mon.total))
                                 && (++pseudoFullScreenEdgeCheckTicks_ >= 10);

        if (coversNow || workChanged || edgeRecheck)
        {
            pseudoFullScreenEdgeCheckTicks_ = 0;
            const auto desiredRect = y2kComputeSafePseudoFullScreenRectPx (mon);
            pseudoFullScreenWorkPx_ = mon.work;
            if (! desiredRect.isEmpty() && (desiredRect != pseudoFullScreenRectPx_ || coversNow))
            {
                pseudoFullScreenRectPx_ = desiredRect;
                y2kMoveWindowToRectPx (this, desiredRect);
                y2kReapplyDwmTransparencyIfActive (this);
            }
        }
        return;
    }

    // 非伪全屏态兜底：若用户手动把浮窗拖满整块屏（且已松手），让出 1 物理像素退出 FSO。
    if (! juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown()
        && y2k::winfs::rectCoversMonitor (y2kToWinFsRect (winPx), y2kToWinFsRect (mon.total)))
    {
        const auto safeRect = y2kAvoidTrueFullScreenRectPx (winPx, mon);
        if (safeRect != winPx && ! safeRect.isEmpty())
        {
            const bool wasLocked = floatingLockLimitsValid_;
            if (wasLocked)
                applyModuleResizeLimits();
            y2kMoveWindowToRectPx (this, safeRect);
            y2kReapplyDwmTransparencyIfActive (this);
            if (wasLocked)
                setLayoutLocked (true);
        }
    }
}
#endif

void Y2KmeterAudioProcessorEditor::toggleFloatingModuleFullScreen (ModulePanel& panel)
{
    for (auto& w : floatingWindows_)
        if (w != nullptr && &w->getModulePanel() == &panel)
        {
            w->togglePseudoFullScreen();
            return;
        }
}

void Y2KmeterAudioProcessorEditor::dockFloatingModule (ModulePanel* panel,
                                                       juce::Rectangle<int> savedBounds)
{
    if (editorBeingDestructed || panel == nullptr)
        return;

    // 永久脱离态模块（如 Winamp）永远保持独立置顶浮窗，严禁停靠回主工作区
    if (panel->requiresAlwaysFloating())
        return;

    if (auto* contWnd = dragContWindow_.getComponent(); contWnd != nullptr && contWnd->getHostedModule() == panel)
        stopFloatingDragContinuation (false);

    const bool editorHasGl = openGLContext.isAttached()
                             && ! GlDirectRenderer::isGloballyDisabled();

    for (auto it = floatingWindows_.begin(); it != floatingWindows_.end(); ++it)
    {
        if ((*it) != nullptr && (*it)->getHostedModule() == panel)
        {
            auto wnd = std::move (*it);
            floatingWindows_.erase (it);

            // 仅 Milkdrop 需要从浮动态本地 GLView 把当前预设写回模块状态；
            // 其余模块（含 Spectrogram3D）状态本就在 panel 内，避免在即将销毁的浮窗上下文里触发多余快照重建与重绘。
            const bool isMilkdrop = (panel->getModuleType() == ModuleType::milkdrop);
            int savedMilkdropPresetIdx = -1;
            if (isMilkdrop)
            {
                if (auto state = panel->saveModuleSpecificState(); state.isValid())
                {
                    if (state.hasProperty ("presetIndex"))
                        savedMilkdropPresetIdx = (int) state.getProperty ("presetIndex", -1);
                    panel->restoreModuleSpecificState (state);
                }
                floating_milkdrop_count_ = juce::jmax (0, floating_milkdrop_count_ - 1);
                milkdrop_has_module_in_editor_.store (hasEmbeddedMilkdropModule(), std::memory_order_release);
            }

            // 目标宿主（Editor）同样有活跃 GL 时，在隐藏并释放浮窗 GL 的过程中保持 glDirectActive，
            //   避免停靠瞬间回退到 paintLegacyContent() 闪出旧软件帧。
            wnd->detachGlContext (editorHasGl, true);

            if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (panel))
            {
                wnd->detachHostedModule();
                gmod->prepareForHostTransfer (false, editorHasGl);
            }
            else
            {
                // ★ 非 GlDirectModule（含 Milkdrop）：必须先标记回嵌入态，再拆浮动窗口内容。
                //   否则 detachHostedModule() 触发 MilkdropModule::GLView::DetachOpenGL() 时
                //   owner_.isFloating() 仍为 true，导致跳过 GLEW DLL 重载与 Editor projectM 恢复，
                //   拖回主窗口后 Milkdrop 引擎永久停留在挂起态卡死。
                panel->setFloating (false);
                wnd->detachHostedModule();
            }

            wnd.reset();

            // 兜底：若 Milkdrop 浮窗在停靠前已因最小化/隐藏提前触发 DetachOpenGL（或极速拖出
            //   拖回时尚未完成 GLView attach），上方 detachHostedModule() 不会再进入恢复分支，
            //   此处补齐 DLL/GLEW 重载与 Editor projectM 恢复，确保绝不永久挂起。
            if (isMilkdrop && floating_milkdrop_count_ == 0
                && milkdrop_renderer_suspended_.load (std::memory_order_acquire))
            {
               #if defined(_WIN32)
                projectm_api::Api::instance().reload();
               #endif
                if (savedMilkdropPresetIdx >= 0)
                    RequestMilkdropPresetJump (savedMilkdropPresetIdx);
                ResumeMilkdropEditorRendererAfterFloating();
            }

            if (workspace != nullptr)
                workspace->dockModule (*panel, savedBounds);

            if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (panel))
            {
                gmod->forceRebuildGlSnapshot();
                if (Y2K_DIAG_ENABLED())
                {
                    const auto edBounds = getLocalArea (workspace.get(), panel->getBounds());
                    Y2K_DIAG ("GL", "dockFloatingModule: " + moduleTypeToString (panel->getModuleType())
                                          + " editorBounds=" + edBounds.toString()
                                          + " glActive=" + juce::String (gmod->glDirectActive.load (std::memory_order_acquire) ? 1 : 0));
                }
            }
            RequestGlFrame();
            notifyFloatingWindowsChanged();
            return;
        }
    }
}

void Y2KmeterAudioProcessorEditor::closeFloatingModule (ModulePanel* panel)
{
    if (editorBeingDestructed || panel == nullptr)
        return;

    if (auto* contWnd = dragContWindow_.getComponent(); contWnd != nullptr && contWnd->getHostedModule() == panel)
        stopFloatingDragContinuation (false);

    for (auto it = floatingWindows_.begin(); it != floatingWindows_.end(); ++it)
    {
        if ((*it) != nullptr && (*it)->getHostedModule() == panel)
        {
            auto wnd = std::move (*it);
            floatingWindows_.erase (it);

            const bool wasMilkdrop = (panel->getModuleType() == ModuleType::milkdrop);
            const bool wasVirtuPet = (panel->getModuleType() == ModuleType::virtuPet);
            wnd->detachGlContext (false, true);
            // ★ 先递减计数并标记回嵌入态，再拆浮动窗口内容：保证 Milkdrop DetachOpenGL 的
            //   should_resume 为真，Editor renderer 能正确恢复。
            if (wasMilkdrop)
            {
                floating_milkdrop_count_ = juce::jmax (0, floating_milkdrop_count_ - 1);
                milkdrop_has_module_in_editor_.store (hasEmbeddedMilkdropModule(), std::memory_order_release);
            }
            panel->setFloating (false);
            if (workspace != nullptr)
                workspace->removeFloatingState (panel->getModuleId());

            wnd->detachHostedModule();
            wnd.reset();
            delete panel;

            if (wasVirtuPet && ! hasActiveVirtuPet())
            {
                virtuPetHiddenInTray_       = false;
                virtuPetHiddenByFullscreen_ = false;
            }

            // 兜底：若被关闭的浮动 Milkdrop 此前已因最小化/隐藏提前 detach，确保不再残留挂起态。
            if (wasMilkdrop && floating_milkdrop_count_ == 0
                && milkdrop_renderer_suspended_.load (std::memory_order_acquire))
            {
               #if defined(_WIN32)
                projectm_api::Api::instance().reload();
               #endif
                if (hasEmbeddedMilkdropModule())
                    ResumeMilkdropEditorRendererAfterFloating();
                else
                    milkdrop_renderer_suspended_.store (false, std::memory_order_release);
            }
            enforceAlwaysFloatingAboveMain();
            notifyFloatingWindowsChanged();
            return;
        }
    }
}

Y2KmeterAudioProcessorEditor::FloatingModuleWindow*
Y2KmeterAudioProcessorEditor::findFloatingWindowFor (const ModulePanel* panel) const noexcept
{
    if (panel == nullptr)
        return nullptr;
    for (const auto& wnd : floatingWindows_)
        if (wnd != nullptr && wnd->getHostedModule() == panel)
            return wnd.get();
    return nullptr;
}

ModulePanel* Y2KmeterAudioProcessorEditor::getFloatingModuleForTest (int index) const noexcept
{
    if (index < 0 || index >= (int) floatingWindows_.size())
        return nullptr;
    auto& wnd = floatingWindows_[(size_t) index];
    return (wnd != nullptr) ? wnd->getHostedModule() : nullptr;
}

std::vector<juce::Rectangle<int>>
Y2KmeterAudioProcessorEditor::collectOtherFloatingRectsInWorkspace (const ModulePanel* except) const
{
    std::vector<juce::Rectangle<int>> out;
    if (workspace == nullptr || ! workspace->isShowing())
        return out;
    const auto canvasScreen = workspace->localAreaToGlobal (workspace->getCanvasArea());
    if (canvasScreen.isEmpty())
        return out;

    for (const auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr || ! wnd->isVisible() || wnd->isMinimised())
            continue;
        auto* hosted = wnd->getHostedModule();
        if (hosted == nullptr || hosted == except)
            continue;
        const auto scr = wnd->getScreenBounds();
        if (! scr.isEmpty() && canvasScreen.expanded (8).intersects (scr))
            out.push_back (workspace->getLocalArea (nullptr, scr));
    }
    return out;
}

void Y2KmeterAudioProcessorEditor::stopFloatingDragContinuation (bool commitEnd)
{
    const bool wasRunning = dragContTimer_.isTimerRunning();
    dragContTimer_.stopTimer();

    auto* wnd = dragContWindow_.getComponent();
    const auto lastPos = dragContLastScreenPos_;
    dragContWindow_ = nullptr;

    if (wasRunning && commitEnd && wnd != nullptr && ! editorBeingDestructed)
    {
        if (auto* hosted = wnd->getHostedModule())
            handleFloatingModuleDragEnd (hosted, lastPos);
    }
}

void Y2KmeterAudioProcessorEditor::FloatingDragContinuationTimer::timerCallback()
{
    auto* wnd = owner.dragContWindow_.getComponent();
    if (owner.editorBeingDestructed || wnd == nullptr || ! wnd->isVisible())
    {
        owner.stopFloatingDragContinuation (false);
        return;
    }

    const auto cursorScreen = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
    owner.dragContLastScreenPos_ = cursorScreen;

    if (! juce::ModifierKeys::getCurrentModifiersRealtime().isLeftButtonDown())
    {
        owner.stopFloatingDragContinuation (true);
        return;
    }

    auto bounds = wnd->getBounds();
    bounds += wnd->getLocalPoint (nullptr, cursorScreen) - owner.dragContGrabOffset_;
    if (bounds != wnd->getBounds())
        wnd->setBounds (bounds);

    if (auto* hosted = wnd->getHostedModule())
        owner.handleFloatingModuleDragging (hosted, cursorScreen);
}

void Y2KmeterAudioProcessorEditor::beginDragOutAutoDetach (ModulePanel* panel,
                                                           juce::Point<int> grabOffsetInPanel,
                                                           juce::Point<int> mouseScreenPos)
{
    if (editorBeingDestructed || isPluginHost || workspace == nullptr || panel == nullptr)
        return;
    if (panel->isFloating() || panel->requiresAlwaysFloating() || layoutLocked)
        return;

    stopFloatingDragContinuation (false);

    const auto liveCursor   = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
    const auto anchorScreen = (liveCursor != juce::Point<int>()) ? liveCursor : mouseScreenPos;
    auto targetTopLeft = anchorScreen - grabOffsetInPanel;

    const auto totalArea = juce::Desktop::getInstance().getDisplays().getTotalBounds (true);
    if (! totalArea.isEmpty())
    {
        const int minVis = 40;
        targetTopLeft.x = juce::jlimit (totalArea.getX() - panel->getWidth() + minVis,
                                        totalArea.getRight() - minVis, targetTopLeft.x);
        targetTopLeft.y = juce::jlimit (totalArea.getY(),
                                        juce::jmax (totalArea.getY(), totalArea.getBottom() - minVis), targetTopLeft.y);
    }

    // 在创建浮窗之前预设目标屏幕左上角，避免首个可见帧先闪现在原工作区槽位再跳到鼠标下
    hasPendingPopOutScreenTopLeft_ = true;
    pendingPopOutScreenTopLeft_    = targetTopLeft;

    // 以「自动脱离（manuallyDetached=false）」方式弹出独立浮窗
    workspace->popOutModule (*panel, /*manuallyDetached=*/false);
    hasPendingPopOutScreenTopLeft_ = false;

    auto* wnd = findFloatingWindowFor (panel);
    if (wnd == nullptr)
        return;

    wnd->setTopLeftPosition (targetTopLeft);
    workspace->updateFloatingStateScreenBounds (panel->getModuleId(), wnd->getScreenBounds());

    if (juce::ModifierKeys::getCurrentModifiersRealtime().isLeftButtonDown())
    {
        dragContWindow_        = wnd;
        dragContGrabOffset_    = grabOffsetInPanel;
        dragContLastScreenPos_ = anchorScreen;
        dragContTimer_.startTimer (8);
    }
    else
    {
        persistCurrentLayoutToProcessor();
    }
}

void Y2KmeterAudioProcessorEditor::handleFloatingModuleDragging (ModulePanel* panel,
                                                                 juce::Point<int> mouseScreenPos)
{
    if (editorBeingDestructed || workspace == nullptr || panel == nullptr)
        return;

    auto* wnd = findFloatingWindowFor (panel);
    auto* top = getTopLevelComponent();
    const bool mainMinimised = (top != nullptr && top->getPeer() != nullptr && top->getPeer()->isMinimised());
    if (wnd == nullptr || wnd->isPseudoFullScreen() || wnd->isFullScreen()
        || mainWindowHiddenInTray_ || wallpaperModeActive_ || ! workspace->isShowing()
        || mainMinimised)
    {
        workspace->clearDragPreview();
        return;
    }

    const auto canvasLocal  = workspace->getCanvasArea();
    const auto canvasScreen = workspace->localAreaToGlobal (canvasLocal);
    if (canvasLocal.isEmpty() || canvasScreen.isEmpty())
    {
        workspace->clearDragPreview();
        return;
    }

    const auto winScreen = wnd->getScreenBounds();
    if (panel->shouldAutoDockOnWorkspaceDrop())
    {
        // 自动脱离模块拖回模块显示区：高亮停靠目标吸附框与辅助线
        if (canvasScreen.contains (mouseScreenPos))
        {
            const auto localRect = workspace->getLocalArea (nullptr, winScreen);
            const auto extra     = collectOtherFloatingRectsInWorkspace (panel);
            workspace->updateExternalDragPreview (localRect,
                                                  panel->usesCustomFramelessChrome(),
                                                  /*clampToCanvas=*/true,
                                                  /*autoDockHighlight=*/true,
                                                  extra);
            RequestGlFrame();
        }
        else
        {
            workspace->clearDragPreview();
            RequestGlFrame();
        }
        return;
    }

    // 主动脱离模块 & Winamp 模块在主软件界面内调整位置：触发工作区吸附辅助线与预览框
    if (canvasScreen.expanded (6).intersects (winScreen))
    {
        const auto localRect = workspace->getLocalArea (nullptr, winScreen);
        const auto extra     = collectOtherFloatingRectsInWorkspace (panel);
        workspace->updateExternalDragPreview (localRect,
                                              /*preserveExactSize=*/true,
                                              /*clampToCanvas=*/false,
                                              /*autoDockHighlight=*/false,
                                              extra);
        RequestGlFrame();
    }
    else
    {
        workspace->clearDragPreview();
        RequestGlFrame();
    }
}

void Y2KmeterAudioProcessorEditor::handleFloatingModuleDragEnd (ModulePanel* panel,
                                                                juce::Point<int> mouseScreenPos)
{
    if (editorBeingDestructed || workspace == nullptr || panel == nullptr)
        return;

    auto* wnd = findFloatingWindowFor (panel);
    if (wnd == nullptr)
    {
        workspace->clearDragPreview();
        return;
    }

    auto* top = getTopLevelComponent();
    const bool mainMinimised = (top != nullptr && top->getPeer() != nullptr && top->getPeer()->isMinimised());
    const bool workspaceReachable = ! mainWindowHiddenInTray_
                                    && ! wallpaperModeActive_
                                    && workspace->isShowing()
                                    && ! mainMinimised
                                    && ! wnd->isPseudoFullScreen()
                                    && ! wnd->isFullScreen();

    if (workspaceReachable)
    {
        const auto canvasLocal  = workspace->getCanvasArea();
        const auto canvasScreen = workspace->localAreaToGlobal (canvasLocal);
        const auto winScreen    = wnd->getScreenBounds();

        if (! canvasLocal.isEmpty() && ! canvasScreen.isEmpty())
        {
            // 1) 自动脱离态模块拖回模块显示区松手 → 自动切回非脱离态（精准落到吸附位）
            if (panel->shouldAutoDockOnWorkspaceDrop() && canvasScreen.contains (mouseScreenPos))
            {
                const auto localRect = workspace->getLocalArea (nullptr, winScreen);
                const auto extra     = collectOtherFloatingRectsInWorkspace (panel);
                juce::Array<int> vGuides, hGuides;
                const auto snappedDockBounds = workspace->computeSnappedExternalRect (
                    localRect,
                    panel->usesCustomFramelessChrome(),
                    /*clampToCanvas=*/true,
                    extra,
                    vGuides,
                    hGuides);
                workspace->clearDragPreview();
                RequestGlFrame();

                juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
                juce::Component::SafePointer<ModulePanel> safeP (panel);
                juce::MessageManager::callAsync ([safeEd, safeP, snappedDockBounds]()
                {
                    if (auto* ed = safeEd.getComponent())
                        if (auto* mp = safeP.getComponent())
                            ed->dockFloatingModule (mp, snappedDockBounds);
                });
                return;
            }

            // 2) 主动按钮脱离模块 & Winamp 模块在主软件界面内松手 → 保持浮动态并吸附到网格/邻居边
            if (! panel->shouldAutoDockOnWorkspaceDrop()
                && canvasScreen.expanded (6).intersects (winScreen))
            {
                const auto localRect = workspace->getLocalArea (nullptr, winScreen);
                const auto extra     = collectOtherFloatingRectsInWorkspace (panel);
                juce::Array<int> vGuides, hGuides;
                const auto snappedLocal = workspace->computeSnappedExternalRect (
                    localRect,
                    /*preserveExactSize=*/true,
                    /*clampToCanvas=*/false,
                    extra,
                    vGuides,
                    hGuides);
                const auto snappedScreen = workspace->localAreaToGlobal (snappedLocal);

               #if JUCE_WINDOWS
                bool movedPx = false;
                if (! y2kScreenSimulationActive() && top != nullptr)
                {
                    Y2KMonitorPx mon;
                    if (y2kGetMonitorPxForWindow (top, mon) && ! mon.total.isEmpty())
                    {
                        const auto topLogical = top->getScreenBounds();
                        const auto topPx      = y2kGetWindowRectPx (top);
                        if (! topPx.isEmpty())
                        {
                            const juce::Point<int> targetPx {
                                topPx.getX() + y2kLogicalToPx (snappedScreen.getX() - topLogical.getX(), mon.scale),
                                topPx.getY() + y2kLogicalToPx (snappedScreen.getY() - topLogical.getY(), mon.scale)
                            };
                            y2kMoveWindowToPx (wnd, targetPx);
                            movedPx = true;
                        }
                    }
                }
                if (! movedPx)
                    wnd->setTopLeftPosition (snappedScreen.getTopLeft());
               #else
                wnd->setTopLeftPosition (snappedScreen.getTopLeft());
               #endif
            }
        }
    }

    workspace->clearDragPreview();
    workspace->updateFloatingStateScreenBounds (panel->getModuleId(), wnd->getScreenBounds());
    persistCurrentLayoutToProcessor();
    RequestGlFrame();
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::refreshThemeColours()
{
    syncBackdropTransparency();

    // 让子控件重新读取主题色（ComboBox / Label / TextButton 等），再整体重绘
    sendLookAndFeelChange();
    if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (&module_))
        gmod->forceRebuildGlSnapshot();
    repaint();
    requestGlFrame();
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::setFloatingAlwaysOnTop (bool shouldBeOnTop)
{
    const bool effective = module_.requiresAlwaysFloating() ? true : shouldBeOnTop;
    floatingAlwaysOnTop_ = effective;
    if (wallpaperEmbedded_)
        return;
    // 先 false 再 true 绕过 JUCE setAlwaysOnTop 早退，确保原生 HWND_TOPMOST / HWND_NOTOPMOST 立即生效
    setAlwaysOnTop (false);
    if (effective)
        setAlwaysOnTop (true);
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::prepareForWallpaperEmbed (bool embed,
                                                                                   juce::Rectangle<float> uvRect)
{
    detachGlContext (/*targetHostHasGl=*/! usesNativeLayeredAlpha(), /*hideNativeWindow=*/false);
    if (embed)
    {
        preWallpaperLogicalBounds_ = getBounds();
        preWallpaperScreenPx_      = {};
       #if JUCE_WINDOWS
        if (auto* preHwnd = reinterpret_cast<HWND> (getWindowHandle()))
        {
            RECT wr {};
            if (::GetWindowRect (preHwnd, &wr) && wr.right > wr.left && wr.bottom > wr.top)
                preWallpaperScreenPx_ = { (int) wr.left, (int) wr.top,
                                          (int) (wr.right - wr.left), (int) (wr.bottom - wr.top) };
        }
       #endif

        wallpaperEmbedded_ = true;
        wallpaperUvRect_   = uvRect;
        setInterceptsMouseClicks (false, false);
        glHost_.setInterceptsMouseClicks (false, false);

       #if JUCE_WINDOWS
        auto* curPeer = getPeer();
        const bool peerIsSemi = (curPeer != nullptr)
                             && ((curPeer->getStyleFlags() & juce::ComponentPeer::windowIsSemiTransparent) != 0);
        if (! isOpaque() || peerIsSemi)
        {
            const auto savedWinBounds = preWallpaperLogicalBounds_;
            const bool wasVisible     = isVisible();
            setColour (juce::ResizableWindow::backgroundColourId, PinkXP::face);
            setOpaque (true);
            if (curPeer != nullptr && peerIsSemi)
            {
                removeFromDesktop();
                addToDesktop (getDesktopWindowStyleFlags());
                if (auto* peer = getPeer())
                    if (peer->getAvailableRenderingEngines().size() > 1)
                        peer->setCurrentRenderingEngine (0);
                setBounds (savedWinBounds);
                if (! preWallpaperScreenPx_.isEmpty())
                {
                    if (auto* newHwnd = reinterpret_cast<HWND> (getWindowHandle()))
                        ::SetWindowPos (newHwnd, nullptr,
                                        preWallpaperScreenPx_.getX(), preWallpaperScreenPx_.getY(),
                                        preWallpaperScreenPx_.getWidth(), preWallpaperScreenPx_.getHeight(),
                                        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
                }
                if (wasVisible)
                    setVisible (true);
            }
        }
        glContext_.setTransparentCompositionEnabled (false);
       #endif
    }
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::finishWallpaperEmbedTransition (bool embedded)
{
    if (embedded)
    {
       #if JUCE_WINDOWS
        if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
        {
            if (::IsWindow (hwnd))
            {
                HMONITOR hMon = ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST);
                juce::Rectangle<int> monPhys;
                if (hMon != nullptr)
                {
                    MONITORINFO mi {};
                    mi.cbSize = sizeof (mi);
                    if (::GetMonitorInfoW (hMon, &mi))
                    {
                        monPhys = {
                            (int) mi.rcMonitor.left, (int) mi.rcMonitor.top,
                            (int) (mi.rcMonitor.right - mi.rcMonitor.left),
                            (int) (mi.rcMonitor.bottom - mi.rcMonitor.top)
                        };
                    }
                }
                const double monScale = juce::jmax (
                    0.5,
                    y2k::ui::popup_guard::bindWallpaperEmbeddedWindowToMonitor (*this, hMon, monPhys));
                RECT cr {};
                if (::GetClientRect (hwnd, &cr) && cr.right > cr.left && cr.bottom > cr.top)
                {
                    const int lw = juce::jmax (32, juce::roundToInt ((double) (cr.right - cr.left) / monScale));
                    const int lh = juce::jmax (24, juce::roundToInt ((double) (cr.bottom - cr.top) / monScale));
                    if (glHost_.getWidth() != lw || glHost_.getHeight() != lh)
                        glHost_.setSize (lw, lh);
                }
            }
        }
       #endif
        attachGlContextIfEligible();
        if (editor_ != nullptr)
            onWallpaperBackdropOrAlphaUpdated (editor_->getEffectiveWallpaperMeterAlpha());
        repaint();
        requestGlFrame();
        return;
    }

    y2k::ui::popup_guard::unbindWallpaperEmbeddedWindow (*this);
    wallpaperEmbedded_ = false;
    setInterceptsMouseClicks (true, true);
    glHost_.setInterceptsMouseClicks (true, true);

   #if JUCE_WINDOWS
    if (usesNativeLayeredAlpha())
    {
        auto* curPeer = getPeer();
        const bool peerIsSemi = (curPeer != nullptr)
                             && ((curPeer->getStyleFlags() & juce::ComponentPeer::windowIsSemiTransparent) != 0);
        if (isOpaque() || ! peerIsSemi)
        {
            const auto savedWinBounds = ! preWallpaperLogicalBounds_.isEmpty() ? preWallpaperLogicalBounds_ : getBounds();
            const bool wasVisible     = isVisible();
            setOpaque (false);
            if (curPeer != nullptr && ! peerIsSemi)
            {
                removeFromDesktop();
                addToDesktop (getDesktopWindowStyleFlags());
                if (auto* peer = getPeer())
                    if (peer->getAvailableRenderingEngines().size() > 1)
                        peer->setCurrentRenderingEngine (0);
                setBounds (savedWinBounds);
                if (wasVisible)
                    setVisible (true);
            }
        }
    }
    else if (! preWallpaperLogicalBounds_.isEmpty())
    {
        setBounds (preWallpaperLogicalBounds_);
    }
   #endif

    setAlwaysOnTop (false);
    if (floatingAlwaysOnTop_)
        setAlwaysOnTop (true);
    syncBackdropTransparency (true);

   #if JUCE_WINDOWS
    if (! preWallpaperScreenPx_.isEmpty())
    {
        if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
        {
            ::SetWindowPos (hwnd,
                            floatingAlwaysOnTop_ ? HWND_TOPMOST : HWND_NOTOPMOST,
                            preWallpaperScreenPx_.getX(),
                            preWallpaperScreenPx_.getY(),
                            preWallpaperScreenPx_.getWidth(),
                            preWallpaperScreenPx_.getHeight(),
                            SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        }
    }
   #endif

    attachGlContextIfEligible();
    repaint();
    requestGlFrame();
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::onWallpaperBackdropOrAlphaUpdated (float effAlpha)
{
    if (! wallpaperEmbedded_)
        return;

   #if JUCE_WINDOWS
    if (module_.getModuleType() == ModuleType::milkdrop)
    {
        if (auto* hwnd = reinterpret_cast<HWND> (getWindowHandle()))
        {
            const LONG_PTR ex = ::GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
            if ((ex & WS_EX_LAYERED) == 0)
                ::SetWindowLongPtrW (hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
            const BYTE alphaByte = (BYTE) juce::jlimit (0, 255, juce::roundToInt (255.0f * effAlpha));
            ::SetLayeredWindowAttributes (hwnd, 0, alphaByte, LWA_ALPHA);
        }
    }
   #else
    juce::ignoreUnused (effAlpha);
   #endif

    if (! glClosing_.load (std::memory_order_acquire) && glContext_.isAttached())
        requestGlFrame();
    else
        repaint();
}

void Y2KmeterAudioProcessorEditor::FloatingModuleWindow::setLayoutLocked(bool locked)
{
    module_.setFloatingLayoutLocked(locked);

    // 自定义无框集群（如 Winamp）已关闭系统边框拉伸并由内部手势尊重 L 锁，
    // 保持最小/最大范围不变以免折叠/切换子窗时被旧尺寸夹裁。
    if (module_.usesCustomFramelessChrome())
    {
        applyModuleResizeLimits();
        floatingLockLimitsValid_ = false;
        return;
    }

    auto* cbc = getConstrainer();
    if (cbc == nullptr)
        return;

    if (locked)
    {
        if (!floatingLockLimitsValid_)
        {
            floatingLockMinW_ = cbc->getMinimumWidth();
            floatingLockMinH_ = cbc->getMinimumHeight();
            floatingLockMaxW_ = cbc->getMaximumWidth();
            floatingLockMaxH_ = cbc->getMaximumHeight();
            floatingLockLimitsValid_ = true;
        }

        const int w = juce::jmax(1, getWidth());
        const int h = juce::jmax(1, getHeight());
        setResizeLimits(w, h, w, h);
    }
    else
    {
        // 解锁后统一回到「模块自身最小尺寸」，而不是恢复可能为 0 的默认限制
        applyModuleResizeLimits();
        floatingLockLimitsValid_ = false;
    }
}

juce::ValueTree Y2KmeterAudioProcessorEditor::FloatingModuleWindow::saveModuleSpecificState() const
{
    return module_.savePersistentState();
}

void Y2KmeterAudioProcessorEditor::syncFloatingWindowStatesToWorkspace()
{
    if (workspace == nullptr) return;

    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr) continue;
        auto* panel = wnd->getHostedModule();
        if (panel == nullptr) continue;
        juce::Rectangle<int> persistBounds;
        const bool hasPersistBounds = wnd->tryGetPersistableScreenBounds (persistBounds);
        const auto savedState = wnd->saveModuleSpecificState();
        const auto modId = panel->getModuleId();
        if (modId.isNotEmpty())
        {
            const auto& statesNow = workspace->getFloatingModuleStatesRaw();
            if (statesNow.find (modId) == statesNow.end())
            {
                workspace->addFloatingState (modId, panel->getModuleType(),
                                             panel->getBounds(),
                                             hasPersistBounds ? persistBounds : juce::Rectangle<int>{},
                                             savedState,
                                             panel->isManuallyDetached(),
                                             wnd->isFloatingAlwaysOnTop());
                continue;
            }
        }
        if (hasPersistBounds)
            workspace->updateFloatingStateScreenBounds(modId, persistBounds);
        workspace->updateFloatingStateModuleState(modId, savedState);
        workspace->updateFloatingStateAlwaysOnTop(modId, wnd->isFloatingAlwaysOnTop());
    }
}

void Y2KmeterAudioProcessorEditor::reloadFloatingModuleRecordsFromProcessor (bool preserveVirtuPet)
{
    if (workspace == nullptr) return;
    workspace->loadFloatingModulesFromXml (processor.getSavedFloatingModulesXml(), preserveVirtuPet);
}

// 由 workspace 的脱离态记录重建浮动窗口。
//   · 用于启动恢复、退出 stick、导入 settings 后补齐窗口；
//   · 已存在同 moduleId 的窗口会跳过（不会重复实例化）；
//   · 先把"存活但不在记录里"的窗口补登记回去，保证记录与真实窗口一致。
void Y2KmeterAudioProcessorEditor::restoreFloatingWindowsFromWorkspace()
{
    if (workspace == nullptr)
        return;

    if (! isPluginHost)
    {
        // 先补登记"存活但不在记录里"的浮动窗口（stick 期间新脱离的模块不在备份里），
        // 否则运行期的 dock 回位信息会缺失。
        for (auto& wnd : floatingWindows_)
        {
            if (wnd == nullptr) continue;
            auto* c = wnd->getHostedModule();
            if (c == nullptr || c->getModuleId().isEmpty()) continue;

            const auto& statesNow = workspace->getFloatingModuleStatesRaw();
            if (statesNow.find (c->getModuleId()) == statesNow.end())
            {
                juce::Rectangle<int> persistBounds;
                if (! wnd->tryGetPersistableScreenBounds (persistBounds))
                    persistBounds = {};
                workspace->addFloatingState (c->getModuleId(), c->getModuleType(),
                                             c->getBounds(), persistBounds,
                                             c->savePersistentState(),
                                             c->isManuallyDetached(),
                                             wnd->isFloatingAlwaysOnTop());
            }
        }

        const auto floatingStates = workspace->getFloatingModuleStatesRaw();
        if (! floatingStates.empty())
        {
            // popOutModule 会修改 workspace 内部 map，不能边遍历引用边修改 → 使用上面的副本
            for (const auto& [id, state] : floatingStates)
            {
                // 已经有同 id 的浮动窗口（例如 stick 期间一直保持浮动的模块）→ 跳过，
                // 否则会重复实例化出第二个窗口。
                bool alreadyOpen = false;
                for (auto& wnd : floatingWindows_)
                {
                    if (wnd == nullptr) continue;
                    if (auto* c = wnd->getHostedModule())
                        if (c->getModuleId() == id) { alreadyOpen = true; break; }
                }
                if (alreadyOpen)
                    continue;

                std::unique_ptr<ModulePanel> panel;
                if (state.type == ModuleType::virtuPet && state.moduleState.isValid())
                {
                    const VirtuPetModule::ScopedDeferInitialRoleLoad deferPetLoad;
                    panel = createModule (state.type);
                }
                else
                {
                    panel = createModule (state.type);
                }
                if (panel == nullptr)
                    continue;

                panel->setModuleId (id);
                if (panel->usesCustomFramelessChrome() && state.moduleState.isValid())
                {
                    panel->setBounds (state.bounds);
                    panel->restorePersistentState (state.moduleState);
                }
                else
                {
                    if (state.moduleState.isValid())
                        panel->restorePersistentState (state.moduleState);
                    panel->setBounds (state.bounds);
                }
                auto* raw = panel.get();

                // addModule 接管所有权；popOutModule 再把它交给 Editor 创建浮动窗口（保留主动/自动脱离来源）
                workspace->addModule (std::move (panel), false);
                workspace->popOutModule (*raw, state.manuallyDetached);

                // popOutModule 会用当前状态重写脱离记录，这里写回备份里的业务状态
                if (state.moduleState.isValid())
                    workspace->updateFloatingStateModuleState (id, state.moduleState);

                const bool hasValidSavedScreenBounds = ! state.screenBounds.isEmpty()
                   #if JUCE_WINDOWS
                    && state.screenBounds.getX() > -16000
                    && state.screenBounds.getY() > -16000
                   #endif
                    ;
                if (hasValidSavedScreenBounds && ! floatingWindows_.empty())
                {
                    auto* wnd = floatingWindows_.back().get();
                    wnd->setLayoutLocked (false);
                    auto targetScreen = state.screenBounds;
                    if (raw->usesCustomFramelessChrome() && raw->getWidth() > 0 && raw->getHeight() > 0)
                        targetScreen.setSize (raw->getWidth(), raw->getHeight());
                    wnd->setBounds (targetScreen);
                    if (wnd->getScreenBounds() != targetScreen)
                        wnd->setBounds (targetScreen);
                    wnd->setLayoutLocked (shouldLockFloatingWindow (*wnd));
                    if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && ! hosted->usesCustomFramelessChrome())
                        hosted->setMeterOnlyMode (isPureMeterLocked());
                    if (wnd->isVisible())
                        wnd->setFloatingAlwaysOnTop (raw->requiresAlwaysFloating() || state.alwaysOnTop);
                    if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (wnd->getHostedModule()))
                        gmod->forceRebuildGlSnapshot();
                    wnd->requestGlFrame();
                }

                if (! floatingWindows_.empty())
                {
                    juce::Rectangle<int> persistBounds;
                    if (floatingWindows_.back()->tryGetPersistableScreenBounds (persistBounds))
                        workspace->updateFloatingStateScreenBounds (id, persistBounds);
                }
            }
        }
    }

    enforceAlwaysFloatingAboveMain();

    // 同步工作区中是否存在嵌入态 Milkdrop：
    //   · 存在时立即启动后台线程预扫 9,921 个预设，与窗口创建 / WGL 初始化并行完成；
    //   · 不存在（或全部在浮动态）时延后 projectM 初始化至真正需要时。
    const bool hasMilkdropNow = hasEmbeddedMilkdropModule();
    milkdrop_has_module_in_editor_.store (hasMilkdropNow, std::memory_order_release);
    if (hasMilkdropNow && ! milkdrop_presets_ready_.load (std::memory_order_acquire))
        startMilkdropPresetScanAsync (milkdrop_use_like_library_.load (std::memory_order_acquire));
}



// ==========================================================
// FpsFrameListener——嵌套实现（封装在 .cpp 以绕开 AnalyserHub 完整头
//   在 PluginEditor.h 里暴露时导致的 MSVC include guard 串扰问题）
// ==========================================================
class Y2KmeterAudioProcessorEditor::FpsFrameListener : public AnalyserHub::FrameListener
{
public:
    explicit FpsFrameListener (Y2KmeterAudioProcessorEditor& ownerRef) : owner (ownerRef) {}

    void onFrame (const AnalyserHub::FrameSnapshot& /*frame*/) override
    {
        // UI 线程回调：仅原子计数器 +1（轻量、不做其它处理）
        owner.frameCounter.fetch_add (1, std::memory_order_relaxed);
    }

private:
    Y2KmeterAudioProcessorEditor& owner;
};

// ==========================================================
// FramePacingFallbackTimer —— vblank 被吞时的分发兜底（v2.9.1）
//   JUCE Windows 的 VBlankThread 用 AsyncUpdater 把 vblank 事件派发到消息线程，
//   消息线程没处理完上一个回调时新事件会被直接丢弃（flagPaintPending 合并语义）；
//   GL 渲染线程持锁执行 renderOpenGL + swapBuffers（等 vsync）又会周期性阻塞
//   消息线程，形成负反馈：分发越慢 → vblank 事件丢得越多 → 帧率锁死。
//   兜底 Timer 按"距上次分发 ≥ 1 个目标间隔"补帧，与 vblank 入口共用
//   lastDispatchWallMs 去重：vblank 正常时它永远不触发，只在 vblank 失效时接管。
// ==========================================================
class Y2KmeterAudioProcessorEditor::FramePacingFallbackTimer : public juce::Timer
{
public:
    explicit FramePacingFallbackTimer (Y2KmeterAudioProcessorEditor& ownerRef) : owner (ownerRef) {}

    void timerCallback() override
    {
        owner.tryDispatchFromFallbackTimer (juce::Time::getMillisecondCounterHiRes());
    }

private:
    Y2KmeterAudioProcessorEditor& owner;
};

// ==========================================================
// ChromeHiddenOverlay —— chrome 隐藏态的"纯视觉"浮层
//
// 职责：
//   · 底图上打印软件名 / 版本号 / 官网链接（低对比度）
//   · 右上角半透明关闭按钮（视觉）
//
// 关键设计：
//   · 整体宽度与 Editor 同宽、高度 = titleBarHeight。
//   · z-order 最底层（在 workspace 之下）→ 模块可以自然遮挡 overlay 的文字和按钮。
//   · 本组件不处理任何鼠标事件：setInterceptsMouseClicks(false, false)。
//     顶部按钮的点击由 Editor 在 mouseMove/Down/Up 中统一处理（workspace 在对应
//     矩形区域做 hit-test 挖洞，让事件冒泡到 Editor）。
//   · 视觉状态（closeButtonHovered / titleTextHovered 等）由 Editor 在鼠标事件中
//     通过 setCloseButtonHovered / setTitleTextHovered 下发。
// ==========================================================
class Y2KmeterAudioProcessorEditor::ChromeHiddenOverlay : public juce::Component
{
public:
    explicit ChromeHiddenOverlay (Y2KmeterAudioProcessorEditor& ownerRef)
        : owner (ownerRef)
    {
        // 纯视觉层：完全不拦截鼠标事件（事件全部透传到下方的 workspace / Editor）
        setInterceptsMouseClicks (false, false);

        // 预先计算标题文字像素宽度，这样 Editor 首次调用 updateWorkspaceHitTestHoles
        //   就能拿到精确的文字矩形，而不用等第一次 paint 写入。
        //   （与 paint() 里完全相同的字体/文本/间距计算）
        const juce::Font nameFont    = PinkXP::getFont (12.0f, juce::Font::bold);
        const juce::Font versionFont = PinkXP::getFont (10.0f, juce::Font::italic);
        const juce::Font urlFont     = PinkXP::getFont (10.0f, juce::Font::plain);
        const int nameW    = nameFont.getStringWidth (y2k::tr ("Y2Kmeter"));
        // 与 paint() 保持一致：诊断构建的版本号后面还有 " debug"（否则命中矩形偏窄）
        const int versionW = versionFont.getStringWidth (y2k::tr (y2kIsDiagnosticBuild() ? "v3.7.4 debug"
                                                                               : "v3.7.4"));
        const int urlW     = urlFont.getStringWidth (y2k::tr ("iisaacbeats.cn"));
        constexpr int gap1 = 6;
        constexpr int gap2 = 10;
        cachedTitleTextW = nameW + gap1 + versionW + gap2 + urlW;
    }

    // 由 Editor 更新视觉状态（hover/pressed）
    void setCloseButtonHovered (bool h)
    {
        if (h != closeButtonHovered) { closeButtonHovered = h; repaint (getFloatingCloseButtonRect()); }
    }
    void setCloseButtonPressed (bool p)
    {
        if (p != closeButtonPressed) { closeButtonPressed = p; repaint (getFloatingCloseButtonRect()); }
    }
    void setTitleTextHovered (bool h)
    {
        if (h != titleTextHovered) { titleTextHovered = h; repaint(); }
    }

    // 几何（Editor 需要用来做 hit-test 与冒泡处理）
    juce::Rectangle<int> getFloatingCloseButtonRect() const
    {
        constexpr int margin = 4;
        const int size = PinkXP::ui(18); // 与 Editor::closeButtonSize 保持一致
        return { getWidth() - margin - size, margin, size, size };
    }

    // 标题文字整体命中矩形（宽度取实际像素宽度，由 paint 写入）
    juce::Rectangle<int> getTitleTextHitRect() const
    {
        const int x = 28;
        const int w = juce::jmax (0, cachedTitleTextW);
        return { x, 0, w, getHeight() };
    }

    void paint (juce::Graphics& g) override
    {
        // 绿幕 / 透明背景模式下未悬停显露 Editor chrome 且未勾选保留顶部标题栏时完全隐藏，
        //   保证空画布纯 alpha=0（透明模式）或纯绿（绿幕模式），无半透明残影。
        if (PinkXP::shouldHideAppTitleBar (owner))
            return;

        // ------- 1) 顶部抬头文字：软件名 + 版本号 + 官网（低对比度，贴在底图上）-------
        //   诊断构建额外追加 " debug"（与标题栏 drawTitleBar 保持一致）。
        const juce::String nameText    = "Y2Kmeter";
        const juce::String versionBase = "v3.7.4";
        const juce::String versionTag  = y2kIsDiagnosticBuild() ? " debug" : juce::String();
        const juce::String versionText = versionBase + versionTag;
        const juce::String urlText     = "iisaacbeats.cn";

        const juce::Font nameFont    = PinkXP::getFont(12.0f, juce::Font::plain);
        const juce::Font versionFont = PinkXP::getFont (10.0f, juce::Font::italic);
        const juce::Font urlFont     = PinkXP::getFont (10.0f, juce::Font::plain);

        const int nameW        = nameFont.getStringWidth (y2k::tr ("Y2Kmeter"));
        const int versionBaseW = versionFont.getStringWidth (y2k::tr (versionBase));
        const int versionW     = versionFont.getStringWidth (y2k::tr (versionText));   // 含 " debug"
        const int versionTagW  = versionW - versionBaseW;
        const int urlW         = urlFont.getStringWidth (y2k::tr (urlText));

        constexpr int gap1 = 6;
        constexpr int gap2 = 10;

        const int x0 = 28;
        const int y  = 0;
        const int h  = getHeight();

        // chrome 隐藏态：文字淡淡贴在底图上，hover 时略亮并加下划线
        const float textAlpha = titleTextHovered ? 0.95f : 0.55f;

        // 跨字体光学居中（与 drawTitleBar 同一个口径）
        const int nameDy    = juce::roundToInt (PinkXP::opticalNudge (nameFont));
        const int versionDy = juce::roundToInt (PinkXP::opticalNudge (versionFont));
        const int urlDy     = juce::roundToInt (PinkXP::opticalNudge (urlFont));

        // 文字描边（1px 阴影），帮助文字在任何底图上都可读
        g.setColour (juce::Colours::white.withAlpha (textAlpha * 0.6f));
        g.setFont (nameFont);
        g.drawText (y2k::tr (nameText), x0 + 1, y + nameDy + 1, nameW, h, juce::Justification::centredLeft, false);
        g.setFont (versionFont);
        g.drawText (y2k::tr (versionText), x0 + nameW + gap1 + 1, y + versionDy + 1, versionW, h, juce::Justification::centredLeft, false);
        g.setFont (urlFont);
        g.drawText (y2k::tr (urlText), x0 + nameW + gap1 + versionW + gap2 + 1, y + urlDy + 1, urlW, h, juce::Justification::centredLeft, false);

        // 主文字（墨色）
        g.setColour (PinkXP::ink.withAlpha (textAlpha));
        g.setFont (nameFont);
        g.drawText (y2k::tr (nameText), x0, y + nameDy, nameW, h, juce::Justification::centredLeft, false);
        g.setFont (versionFont);
        g.drawText (y2k::tr (versionBase), x0 + nameW + gap1, y + versionDy, versionBaseW, h, juce::Justification::centredLeft, false);
        if (versionTagW > 0)
        {
            // " debug" 用强调色（hover 时更亮），一眼能认出诊断包
            g.setColour (PinkXP::warn.withAlpha (juce::jmax (0.75f, textAlpha)));
            g.drawText (y2k::tr (versionTag), x0 + nameW + gap1 + versionBaseW, y + versionDy, versionTagW, h,
                        juce::Justification::centredLeft, false);
            g.setColour (PinkXP::ink.withAlpha (textAlpha));   // 恢复 url 文字颜色
        }
        g.setFont (urlFont);
        g.drawText (y2k::tr (urlText), x0 + nameW + gap1 + versionW + gap2, y + urlDy, urlW, h, juce::Justification::centredLeft, false);

        if (titleTextHovered)
        {
            const int lineY = y + h - 3;
            const int totalW = nameW + gap1 + versionW + gap2 + urlW;
            g.setColour (PinkXP::ink.withAlpha (0.95f));
            g.fillRect (x0, lineY, totalW, 1);
        }

        // 缓存实际绘制宽度，供 Editor 做精确命中测试
        cachedTitleTextW = nameW + gap1 + versionW + gap2 + urlW;

        // ------- 2) 右上角浮动关闭按钮（15% / 100% 两档透明度）-------
        juce::Graphics::ScopedSaveState save (g);
        g.setOpacity (closeButtonHovered ? 1.0f : 0.15f);
        PinkXP::drawTitleBarCloseButton (g, getFloatingCloseButtonRect(),
                                         closeButtonHovered, closeButtonPressed);
    }

    int getCachedTitleTextWidth() const noexcept { return cachedTitleTextW; }

private:
    Y2KmeterAudioProcessorEditor& owner;
    bool closeButtonHovered = false;
    bool closeButtonPressed = false;
    bool titleTextHovered   = false;
    mutable int cachedTitleTextW = 0;
};

// ==========================================================
// Y2KmeterAudioProcessorEditor —— 多模块框架外壳
// 窗口：960 × 640（Pink XP 桌面 + 凸起主窗口 + 粉色标题栏）
// 中部放置 ModuleWorkspace，所有分析模块都作为子模块存在
// ==========================================================

namespace
{
    // Process-wide live editor counter: guards shared PinkXP / LookAndFeel / DirectWrite
    // static caches so closing a secondary instance (Editor B) never wipes live fonts,
    // desktop textures, or ChromaHoverTracker while Editor A is still open (L0-02D / L4-07).
    std::atomic<int> gActivePluginEditors { 0 };
    std::vector<Y2KmeterAudioProcessorEditor*> gLivePluginEditors;
}

juce::Font Y2KmeterAudioProcessorEditor::getCustomFont(float height, int styleFlags)
{
    return PinkXP::getFont(height, styleFlags);
}

Y2KmeterAudioProcessorEditor::Y2KmeterAudioProcessorEditor(Y2KmeterAudioProcessor& p)
    : juce::AudioProcessorEditor(&p),
      processor(p),
      // 根据 AudioProcessor::wrapperType 一次性判定是否插件宿主模式。
      // JUCE 在 AudioProcessor 构造时会把本次加载的 wrapper 类型填好
      // （VST3 / AU / AAX / LV2 / Standalone / Undefined 等），对于
      // Standalone 以外的一切情况我们都视为"插件宿主模式"。
      isPluginHost (p.wrapperType != juce::AudioProcessor::wrapperType_Standalone)
{
    gActivePluginEditors.fetch_add (1, std::memory_order_acq_rel);
    if (std::find (gLivePluginEditors.begin(), gLivePluginEditors.end(), this) == gLivePluginEditors.end())
        gLivePluginEditors.push_back (this);

    RecorderModule::setGlobalExportMvHandler ([] (juce::Component* sourceModule, const juce::File& savedAudioFile)
    {
        Y2KmeterAudioProcessorEditor* targetEd =
            (sourceModule != nullptr) ? sourceModule->findParentComponentOfClass<Y2KmeterAudioProcessorEditor>()
                                      : nullptr;

        if (targetEd == nullptr && sourceModule != nullptr)
        {
            for (auto* ed : gLivePluginEditors)
            {
                if (ed == nullptr || ed->editorBeingDestructed.load (std::memory_order_acquire))
                    continue;
                for (const auto& wnd : ed->floatingWindows_)
                {
                    if (wnd != nullptr
                        && (wnd->getHostedModule() == sourceModule || wnd->isParentOf (sourceModule)))
                    {
                        targetEd = ed;
                        break;
                    }
                }
                if (targetEd != nullptr)
                    break;
            }
        }

        if (targetEd == nullptr)
        {
            for (auto it = gLivePluginEditors.rbegin(); it != gLivePluginEditors.rend(); ++it)
            {
                if (*it != nullptr && ! (*it)->editorBeingDestructed.load (std::memory_order_acquire))
                {
                    targetEd = *it;
                    break;
                }
            }
        }

        if (targetEd != nullptr && ! targetEd->isPluginHost
            && ! targetEd->editorBeingDestructed.load (std::memory_order_acquire))
            targetEd->openExportVideoDialogWithAudio (savedAudioFile);
    });
    Y2K_LOG ("[boot] PluginEditor ctor begin");

    // Directive 3: Register live external-audio probe BEFORE any WinampModule is created/restored
    // so first-add and Reset All detect playing audio (> -52 dBFS) and follow system instead of clashing with demo MP3.
    if (! isPluginHost)
    {
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeProbeEd (this);
        WinampModule::setExternalAudioActiveProbe ([safeProbeEd]() -> bool
        {
            if (auto* ed = safeProbeEd.getComponent())
                return ed->processor.getAnalyserHub().getLatestInputRmsDb() > -52.0f;
            return false;
        });
    }

    // 0) 运行时诊断日志（现场排查用）：插件形态下也必须尽早初始化，
    //    否则"打开界面就卡死"的场景连日志文件都来不及创建。
    y2k::diag::ensureInitialised();
    y2k::diag::setThreadTag ("UI");
    y2k::diag::setPhase ("Editor::ctor");
    y2k::diag::heartbeat (y2k::diag::Channel::UiMessage);
    Y2K_DIAGC ("BOOT", juce::String ("PluginEditor ctor begin | pluginHost=")
                           + (isPluginHost ? "yes" : "no")
                           + " log=" + y2k::diag::getLogFile().getFullPathName());

    // 0) 异步加载自定义字体。
    //   VST3/AU 宿主在创建插件 Editor 时，Direct2D/DirectWrite 基础
    //   设施可能尚未初始化。同步调用 createSystemTypefaceFor() 会触发
    //   SharedResourcePointer<Direct2DFactories> 构造，若 DWrite 工厂
    //   未就绪则访问违例崩溃。
    //   改为 callAsync 延迟加载：消息循环就绪后 DWrite 已可用。
    //   首帧使用系统字体渲染，异步回调完成后再切换为 Silkscreen。
    juce::MessageManager::callAsync([safeThis = juce::Component::SafePointer<juce::Component>(this)] {
        if (safeThis == nullptr) return;
        auto* self = dynamic_cast<Y2KmeterAudioProcessorEditor*>(safeThis.getComponent());
        if (self == nullptr) return;
        self->customTypeface = PinkXP::loadActiveTypeface();
        PinkXP::initCustomTypeface(self->customTypeface);
        // 通知工作区与全部独立浮窗刷新字体（确保启动期先于异步字体完成排版的
        //   TextEditor 如音频换算器/便签不会在高 DPI 下残留旧字体的 glyph ID）
        self->sendLookAndFeelChange();
        for (auto& wnd : self->floatingWindows_)
        {
            if (wnd != nullptr)
            {
                wnd->sendLookAndFeelChange();
                wnd->repaint();
            }
        }
        // 仅重排底部工具栏字宽，不执行模块越界夹紧：
        //   本回调在 Editor 构造时入队，早于 Y2KStandaloneApp 的 callAsync（restorePseudoFullScreen），
        //   若走完整 workspace->resized()，在 window.fullscreen=1 启动恢复前会把全屏模块永久挤进
        //   preFullScreenBounds（或默认 960×640）左上角。
        if (self->workspace != nullptr
            && self->workspace->getWidth() > 0 && self->workspace->getHeight() > 0)
            self->workspace->relayoutToolbarOnly();
        self->repaint();
    });

    // Logo 进程级静态软件位图缓存（SoftwareImageType，预缩至最大水印边长 1280px）：
    //   · 原始 logo.png 为 3000×3000 RGBA（解码需 ~36MB），而 PinkXP::drawLogo()
    //     按工作区短边 80% 绘制（4K@150% DPI 最大约 1093px）；预缩至 1280px
    //     画质 100% 等价且峰值内存降 5.8×，多开/重开编辑器零重复 PNG 解码；
    //   · 显式使用 SoftwareImageType 避免静态对象持有任何 Direct2D/COM 资源
    //     （VST3 DLL 卸载安全）。
    {
      static const juce::Image sCachedLogo = []() -> juce::Image {
        try {
         #if JUCE_WINDOWS
          juce::Image decoded = y2k::winwic::decodeMemorySafe (
              BinaryData::logo_png, (size_t) BinaryData::logo_pngSize, 4096);
          if (decoded.isNull())
         #else
          juce::Image decoded;
         #endif
            decoded = juce::ImageFileFormat::loadFrom (
                BinaryData::logo_png, (size_t) BinaryData::logo_pngSize);
          if (decoded.isNull())
            return {};

          constexpr int kMaxLogoSide = 1280;
          const int srcW = decoded.getWidth();
          const int srcH = decoded.getHeight();
          int dstW = srcW;
          int dstH = srcH;
          if (srcW > kMaxLogoSide || srcH > kMaxLogoSide)
          {
            const float scale = (float) kMaxLogoSide / (float) juce::jmax (srcW, srcH);
            dstW = juce::jmax (1, juce::roundToInt ((float) srcW * scale));
            dstH = juce::jmax (1, juce::roundToInt ((float) srcH * scale));
          }

          juce::Image soft (juce::Image::ARGB, dstW, dstH, true, juce::SoftwareImageType{});
          juce::Graphics gg (soft);
          gg.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
          gg.drawImage (decoded, 0, 0, dstW, dstH, 0, 0, srcW, srcH);
          return soft;
        } catch (const std::exception& e) {
          DBG ("!! Logo load failed (exception): " << e.what());
          return {};
        } catch (...) {
          DBG ("!! Logo load failed (unknown exception)");
          return {};
        }
      }();
      logoImage = sCachedLogo;
    }
    if (logoImage.isNull()) {
      DBG("!! Logo image is null after load: size="
          << BinaryData::logo_pngSize << " bytes");
    }

    // 从 Processor 读回上次保存的 Milkdrop 整体视觉状态（染色 + 效果），
    // 实现关闭→重开复原。
    milkdrop_visual_state_ = processor.getSavedMilkdropVisualState();
    // 简单波形样式覆盖（wave_mode/x/y/r/g/b/a/...）
    milkdrop_wave_state_ = processor.getSavedMilkdropWaveState();
    // 收藏库切换状态（浏览内置库还是收藏库）
    milkdrop_use_like_library_.store(processor.getSavedMilkdropUseLikeLibrary());

    initLookAndFeel();

#if JUCE_WINDOWS
    // v2.8.5 / v3.5.6：读取上次退出时的 stick 会话（仅 Standalone，支持四边）。
    //   此处只记录标志；真正 AppBar 驻留要等窗口上屏有 HWND 之后
    //   （timerCallback → restoreSavedStickSession）。
    pendingStickRestore = ! isPluginHost && processor.isSavedStickActive();
    pendingStickEdge    = pendingStickRestore ? processor.getSavedStickEdge()
                                              : Y2KmeterAudioProcessor::StickEdge::top;
    if (! isPluginHost)
    {
        winStickAppBar_ = std::make_unique<y2k::stickicons::WinStickAppBarController> (
            std::wstring{},
            [] (int delayMs, std::function<void()> task)
            {
                juce::Timer::callAfterDelay (delayMs, std::move (task));
            });
    }
#endif

    // 0.5) 低分辨率适配：先按主显示器预估 UI 密度缩放（Windows 用 totalArea /
    //   mac 用 userArea，见 resolveUiScaleArea），让紧接着的
    //   setSize()/loadInitialModules() 就用上正确的缩放 chrome 布局。
    //   （此时 Editor 尚未挂到顶层窗口，无法确定最终所在显示器，故用主显示器
    //    先给一个合理初值；visibilityChanged 会按实际窗口所在显示器再校准一次。）
    if (auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        PinkXP::setUiScale (PinkXP::uiScaleForDisplay (resolveUiScaleArea (*primary)));

    // 1) 先创建 ChromeHiddenOverlay 并以 invisible 状态加入 —— 让它成为"最底层"子组件
    //    （后续 workspace / 其它组件 addAndMakeVisible 时都会排到它之上）。
    //    这样 chrome 隐藏态下，overlay 的抬头文字和浮动关闭按钮会被模块自然遮挡。
    chromeHiddenOverlay = std::make_unique<ChromeHiddenOverlay> (*this);
    addChildComponent (*chromeHiddenOverlay);

    // 2) 创建 workspace 并挂到编辑器上（z-order 高于 overlay）
    workspace = std::make_unique<ModuleWorkspace>();
    workspace->setModuleFactory([this](ModuleType t) -> std::unique_ptr<ModulePanel>
    {
        return createModule(t);
    });
    // ⚠️ 这份列表才是"添加模块"菜单的**唯一事实来源**（会覆盖
    //   ModuleWorkspace::availableTypes 的默认值）。
    workspace->setAvailableModuleTypes({
        // v3.1：响度 / 示波器 / 相位 / 动态四类已合并，旧的细分类型不再出现在菜单里
        //   （旧存档里的细分类型字符串仍能加载，见 resolveRetiredModuleType）。
        ModuleType::loudness,

        // 模拟 VU 指针表（复用 Loudness 路的 RMS L/R，后端零新增计算）
        ModuleType::vuMeter,

        ModuleType::oscilloscope,

        ModuleType::spectrum,

        ModuleType::phase,

        ModuleType::dynamics,

        // 持续滚动瀑布波形（复用 Oscilloscope 原始样本，后端零新增计算）
        ModuleType::waveform,

        // 编织示波器（滚动波形历史 + 可叠加多股编织示波器一体模块）
        ModuleType::wovenScope,

        // Transcriber (real-time harmonic pitch / chord / tuner) & Polar Radar (8-mode polar visualizer)
        ModuleType::harmonicRoll,
        ModuleType::visualStage,

        // 实时频谱瀑布图（复用 Spectrum 路的 FFT 幅度，后端零新增计算）
        ModuleType::spectrogram,

        // 3D 频谱瀑布图（45° 俯视三维曲面效果）
        ModuleType::spectrogram3d,

        // 声相指示（半圆雷达，复用 Oscilloscope 立体声样本）
        ModuleType::stereoField,

        // 按频率显示左右声道声像偏向（上 L / 下 R）
        ModuleType::stereoMap,

        // 独立小宠物模块（右键/双击空白区添加）
        ModuleType::virtuPet,

        // Milkdrop WebGL 可视化模块（WebView 嵌入 Butterchurn 引擎）
        ModuleType::milkdrop,

        // 实时 BPM + 音乐调性（后台线程分析同一路 PCM）
        ModuleType::tempoKey,

        // 录音机（红点录制 pre-gain 原始输入，保存 32-bit float WAV）
        ModuleType::recorder,

        // v3.3：电脑状态（CPU / GPU / 温度 / 内存 / 网络…，后台线程采集系统公开计数器）
        ModuleType::systemMonitor,

        // v3.3：小工具（计算器 / 取色器 / 秒表 / 倒计时 / 音频换算 / 时钟 / 便签）
        ModuleType::utility,

        // Classic Winamp 2.x local music player with magnetic Cover/ART deck + SMTC follow (Standalone only)
        ModuleType::winampPlayer,

        // P05: Producer / DAW Screen-Recording Track Card (Standalone + VST3/AU)
        ModuleType::trackCard
    });

    workspace->setPluginHostMode (isPluginHost);
    workspace->setPopOutEnabled (! isPluginHost);

#if JUCE_WINDOWS
    // 插件宿主模式屏蔽 stick 按钮：SHAppBarMessage 会把「宿主顶层窗口」注册成
    //   AppBar 并压缩桌面工作区（等于劫持宿主），且窗口几何完全归宿主管理，
    //   无法保证条状驻留。该功能只在 Standalone 暴露。
    workspace->setStickUiVisible (! isPluginHost);
#endif

    addAndMakeVisible(*workspace);

    // 2) 统一窗口缩放约束（单一事实源 syncWindowResizeLimits）：
    //    · 插件模式：50×50 .. 8192×8192（保留隐形右下角缩放热区以兼容无外框拉伸的 DAW，斜线已由 LnF 移除）；
    //    · Standalone：Show 240×120 / Hide 240×64 .. 32768×32768（四边/四角由顶层窗口直接拖拽，
    //      不再叠放右下角 ResizableCornerComponent 与三条斜线，也不遮挡右下角按钮）。
    setResizable (true, isPluginHost);
    syncWindowResizeLimits();

    // ------------------------------------------------------------------
    // v1.8.3：从 Processor state 恢复"布局锁定态"。
    //   · 初始化时已确保 workspace / 顶层窗口已就位（workspace 上面刚 make_unique
    //     + addAndMakeVisible；顶层窗口则交给 setResizable 自己取）。
    //   · initial=true 避免回写 processor（保持与已保存一致即可）；
    //   · 若 processor 未保存过（缺省 false），则仅刷新一下按钮视觉即 no-op，
    //     applyLayoutLocked 内部会将 setResizable(true,true) 重推一次——与上面刚刚手动
    //     setResizable(true,true) 同步，安全。
    //
    // v3.0.1 修复：插件宿主模式**没有** L 按钮（paint / hit-test 都跳过它），
    //   一旦从存档（shared settings 或工程状态）里恢复了 layoutLocked=true，
    //   用户看到的就是"所有模块拖不动 / 关不掉 / 右键弹不出添加菜单"，
    //   而且没有任何按钮能解锁 —— 即外网反馈的"VST 模式偶发锁死"。
    //   这里强制清零并回写一次，让该工程自愈（下次打开不再锁定）。
#ifndef Y2KMETER_MILKDROP_ONLY
    // #16: 标题栏冗余锁定布局按钮（L）已移除 —— 启动时无条件自动解除历史存档可能残留的 layoutLocked=true，
    // 防止老版本锁定后升级的用户无法移动/编辑模块（程序化 setLayoutLocked 仍保留供单测与 milkdrop-only 使用）。
    if (processor.getLayoutLocked())
    {
        processor.setLayoutLocked (false);
        Y2K_LOG ("[Layout] cleared legacy layoutLocked state on startup");
    }
    applyLayoutLocked (false, /*initial*/ true);
#else
    applyLayoutLocked (processor.getLayoutLocked(), /*initial*/ true);
#endif
    // ------------------------------------------------------------------

    // 插件模式（VST3/AU）：若 host state 里保存过上次 Editor 关闭时的窗口尺寸，
    //   优先用它恢复，实现"每次重开窗口保持上次大小"（尤其是 FL Studio Windows 版
    //   本身不会记住 VST3 窗口尺寸）。
    //   Standalone 模式由 PropertiesFile 体系记忆位置+尺寸，不走这里。
    //
    //   下限校验与 resized() 的回写下限 (400×300) 保持一致：若历史 state 里
    //   残留了异常小尺寸（例如早期版本曾回存过 FL Studio 关闭子窗口时的
    //   ~175×85 中间态），直接视为无效并回退到默认 960×640，不要盲目 setSize
    //   让用户看到一个几乎看不见的小窗口。
    constexpr int kMinRestoreW = 400;
    constexpr int kMinRestoreH = 300;
    const int savedW = processor.getSavedEditorWidth();
    const int savedH = processor.getSavedEditorHeight();

    if (isPluginHost
        && savedW >= kMinRestoreW
        && savedH >= kMinRestoreH)
    {
        const int maxW = 8192, maxH = 8192;
        const int w = juce::jlimit (kMinRestoreW, maxW, savedW);
        const int h = juce::jlimit (kMinRestoreH, maxH, savedH);
        setSize (w, h);
    }
    else
    {
        setSize(960, 640);
    }

    // 3) 再装载默认/已保存模块
#ifndef Y2KMETER_MILKDROP_ONLY
    loadInitialModules();
#endif
    if (workspace != nullptr)
        workspace->resetUndoHistory();

    // 4) 用户布局变更 → 立即写回 Processor state 的"当前活动槽"
    //    （v2.8.5：stick 期间写 stick 槽，绝不污染非 stick 布局）
    workspace->onLayoutChanged = [this]()
    {
        persistCurrentLayoutToProcessor();
        if (! editorBeingDestructed && onMilkdropPresenceChanged)
            onMilkdropPresenceChanged();
    };
    if (! isPluginHost)
    {
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeSelf (this);
        workspace->canHandleDroppedAudioFile = [] (const juce::File& file)
        {
            return y2k::audio_formats::isSupportedAudioFile (file)
                || y2k::winamp::WinampAudioEngine::isLikelyAudioOrPlaylistFile (file);
        };
        workspace->onAudioFilesDropped = [safeSelf] (const juce::StringArray& audioFiles)
        {
            if (auto* ed = safeSelf.getComponent())
                ed->handleAudioFilesDroppedOnMainWindow (audioFiles);
        };
    }
    workspace->onCaptureHostWindowState = [this]()
    {
        return captureHostWindowState (/*includeFloatingAndModes=*/true);
    };
    workspace->onRestoreHostWindowState = [this](const juce::ValueTree& state)
    {
        restoreHostWindowState (state);
    };

    // 4.0) v3.0.1：浮动态模块抬头双击 → 该浮动窗口伪全屏 / 恢复
    workspace->onFloatingTitleDoubleClicked = [this](ModulePanel& panel)
    {
        toggleFloatingModuleFullScreen (panel);
    };

    // 4.0) 永久脱离态窗口 Z 序守卫（确保 Winamp 无论主窗口是否开启置顶按钮都始终盖住主窗口）
    alwaysAboveMainGuard_ = std::make_unique<y2k::winutil::AlwaysAboveMainZOrderGuard>();
    markUiInteractionNow();
    addKeyListener (&uiKeyInteractionListener_);
    juce::Desktop::getInstance().addGlobalMouseListener (&uiInteractionListener_);
    globalMouseHookActive_ = true;
    alwaysAboveMainGuard_->setAlwaysAboveProvider ([this]() -> std::vector<void*>
    {
        std::vector<void*> out;
        if (editorBeingDestructed)
            return out;
        for (const auto& wnd : floatingWindows_)
        {
            if (wnd != nullptr && wnd->isVisible())
            {
                if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->requiresAlwaysFloating())
                {
                    if (void* h = wnd->getWindowHandle())
                        out.push_back (h);
                }
            }
        }
        if (shareCardDialog_ != nullptr && shareCardDialog_->isVisible())
        {
            if (void* h = shareCardDialog_->getWindowHandle())
                out.push_back (h);
        }
        if (exportVideoDialog_ != nullptr && exportVideoDialog_->isVisible())
        {
            if (void* h = exportVideoDialog_->getWindowHandle())
                out.push_back (h);
        }
        return out;
    });

    // 4.0) 模块弹出请求 → 创建浮动窗口（仅 Standalone 模式）
    workspace->onModulePopOutRequested = [this](ModulePanel* panel,
                                                 juce::Rectangle<int> savedBounds)
    {
        if (panel == nullptr) return;

        // Milkdrop 嵌入态的当前预设在 Editor renderer 中，浮动态会新建本地 renderer；
        // 若不先写入 restored state，新 renderer 会从预设 0 启动。
        if (panel->getModuleType() == ModuleType::milkdrop)
        {
            auto currentModuleState = panel->saveModuleSpecificState();
            if (currentModuleState.isValid())
                panel->restoreModuleSpecificState (currentModuleState);
        }

        // 模块离开 Editor 上下文前，把 Editor 侧为其创建的 GPU 资源排入延迟回收队列
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (panel))
            if (glDirectRenderer_ != nullptr)
                glDirectRenderer_->scheduleReleaseModule (gmod->glResourceKey);

        const bool willUseFloatingGl = (panel->getModuleType() != ModuleType::milkdrop)
                                       && ! panel->usesCustomFramelessChrome()
                                       && ! GlDirectRenderer::isGloballyDisabled()
                                      #if ! JUCE_WINDOWS
                                       && ! PinkXP::isTransparentBackdrop()
                                      #endif
                                       ;

        // ★ 重新绑定 onPopOutClicked：永久脱离态模块严禁切回嵌入态（置空）；
        //   其余浮动态模块点击停靠按钮 → 异步投递至消息队列执行 dockFloatingModule。
        //   必须异步执行：① 避免在 FloatingModuleWindow 自身 WM_LBUTTONUP / ModulePanel::mouseUp 栈帧内
        //   同步销毁 HWND peer 与 OpenGLContext；② 避免 workspace->dockModule() → hookPanel() 原地覆写
        //   panel->onPopOutClicked 导致正在执行的闭包 capture（this/panel）被破坏产生 UAF/类型混淆崩溃。
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEditor (this);
        juce::Component::SafePointer<ModulePanel> safePanel (panel);
        if (panel->requiresAlwaysFloating())
        {
            panel->onPopOutClicked = nullptr;
            panel->setPopOutEnabled (false);
        }
        else
        {
            panel->onPopOutClicked = [safeEditor, safePanel, savedBounds] (ModulePanel&)
            {
                juce::MessageManager::callAsync ([safeEditor, safePanel, savedBounds]()
                {
                    if (auto* ed = safeEditor.getComponent())
                        if (auto* p = safePanel.getComponent())
                            ed->dockFloatingModule (p, savedBounds);
                });
            };
        }

        // 浮动态拖拽移动 / 松手回调：所有浮窗（主动脱离 / 自动脱离 / Winamp）接入统一主界面吸附与自动停靠管线
        panel->onFloatingDragMove = [safeEditor, safePanel] (ModulePanel&, juce::Point<int> screenPos)
        {
            if (auto* ed = safeEditor.getComponent())
                if (auto* p = safePanel.getComponent())
                    ed->handleFloatingModuleDragging (p, screenPos);
        };
        panel->onFloatingDragEnd = [safeEditor, safePanel] (ModulePanel&, juce::Point<int> screenPos)
        {
            if (auto* ed = safeEditor.getComponent())
                if (auto* p = safePanel.getComponent())
                    ed->handleFloatingModuleDragEnd (p, screenPos);
        };

        // ★ 重新绑定 onCloseClicked：浮动态下关闭模块 → 异步销毁浮动窗口并删除模块，
        //   避免在 ModulePanel::mouseUp / 浮窗 WM_LBUTTONUP 回调栈内直接 delete panel 与销毁 HWND。
        panel->onCloseClicked = [safeEditor, safePanel] (ModulePanel&)
        {
            juce::MessageManager::callAsync ([safeEditor, safePanel]()
            {
                if (auto* ed = safeEditor.getComponent())
                    if (auto* p = safePanel.getComponent())
                        ed->closeFloatingModule (p);
            });
        };

        // 获取模块脱离前在屏幕上的真实位置和大小（savedBounds 是 workspace 相对坐标，
        // 需用 localAreaToGlobal 转换为屏幕坐标；此时模块已脱离 tree，必须用 workspace 转换）。
        // 若来自拖出自动脱离（hasPendingPopOutScreenTopLeft_），直接使用鼠标锚定位置避免首帧跳闪；
        // 若来自托盘启动（centerNextPopOutOnActiveDisplay_），无论主窗口显隐均居中落位到光标所在屏。
        const bool useCursorSpawnPos     = hasPendingPopOutScreenTopLeft_;
        const bool centerOnActiveDisplay = ! useCursorSpawnPos && centerNextPopOutOnActiveDisplay_;
        centerNextPopOutOnActiveDisplay_ = false;
        auto screenBounds = workspace->localAreaToGlobal(savedBounds);
        if (useCursorSpawnPos)
        {
            hasPendingPopOutScreenTopLeft_ = false;
            screenBounds.setPosition (pendingPopOutScreenTopLeft_);
        }
        else if (centerOnActiveDisplay)
        {
            const auto mouseLogical = juce::Desktop::getInstance()
                                          .getMainMouseSource()
                                          .getScreenPosition()
                                          .roundToInt();
            const auto& displays = juce::Desktop::getInstance().getDisplays();
            const auto* disp     = displays.getDisplayForPoint (mouseLogical);
            if (disp == nullptr)
                disp = displays.getPrimaryDisplay();
            if (disp != nullptr && ! disp->userArea.isEmpty())
            {
                const auto ua = disp->userArea;
                const int cx = juce::jlimit (ua.getX(),
                                             juce::jmax (ua.getX(), ua.getRight()  - screenBounds.getWidth()),
                                             ua.getCentreX() - screenBounds.getWidth() / 2);
                const int cy = juce::jlimit (ua.getY(),
                                             juce::jmax (ua.getY(), ua.getBottom() - screenBounds.getHeight()),
                                             ua.getCentreY() - screenBounds.getHeight() / 2);
                screenBounds.setPosition (cx, cy);
            }
        }

        // 永久脱离态桌宠（VirtuPet）：
        //   · 宠物蛋 / 孵化期：严格保留右键预览位置（或托盘屏幕居中位置）在空中悬停，等音频孵出小宠后再自由落体落地！
        //   · 已孵化且无明确屏幕坐标（如旧版嵌入存档自动迁移）时，稳妥落位在活跃显示器任务栏上沿靠右。
        if (auto* petPanel = dynamic_cast<VirtuPetModule*> (panel))
        {
            const bool keepAirSpawnPos = petPanel->isInEggPhase()
                                         || useCursorSpawnPos
                                         || centerOnActiveDisplay;
            if (! keepAirSpawnPos && savedBounds.getX() == 0 && savedBounds.getY() == 0)
            {
                const auto& displays = juce::Desktop::getInstance().getDisplays();
                const auto* disp = displays.getDisplayForRect (getScreenBounds());
                if (disp == nullptr)
                    disp = displays.getPrimaryDisplay();
                if (disp != nullptr && ! disp->userArea.isEmpty())
                {
                    const auto ua = disp->userArea;
                    const int px = juce::jlimit (ua.getX(),
                                                 juce::jmax (ua.getX(), ua.getRight() - screenBounds.getWidth()),
                                                 ua.getRight() - screenBounds.getWidth() - 96);
                    const int py = juce::jmax (ua.getY(), ua.getBottom() - screenBounds.getHeight());
                    screenBounds.setPosition (px, py);
                }
            }
        }

        // Clamp screen bounds 到可见屏幕区域，防止窗口被创建在屏幕外侧
        if (! useCursorSpawnPos)
        {
          auto& desktop = juce::Desktop::getInstance();
          auto totalArea = desktop.getDisplays().getTotalBounds(true);  // true=包含所有显示器
          if (screenBounds.getX() < totalArea.getX())
            screenBounds.setX(totalArea.getX());
          if (screenBounds.getY() < totalArea.getY())
            screenBounds.setY(totalArea.getY());
          if (screenBounds.getRight() > totalArea.getRight())
            screenBounds.setX(juce::jmax(totalArea.getX(),
                                          totalArea.getRight() - screenBounds.getWidth()));
          if (screenBounds.getBottom() > totalArea.getBottom())
            screenBounds.setY(juce::jmax(totalArea.getY(),
                                          totalArea.getBottom() - screenBounds.getHeight()));
        }

        auto name = y2k::tr (panel->getTitleText()) + " - Y2Kmeter";
        auto* window = new FloatingModuleWindow(
            name, *panel, savedBounds,
            [safeEditor] (ModulePanel& p, juce::Rectangle<int> bounds)
            {
                juce::Component::SafePointer<ModulePanel> safeP (&p);
                juce::MessageManager::callAsync ([safeEditor, safeP, bounds]()
                {
                    if (auto* ed = safeEditor.getComponent())
                        if (auto* mp = safeP.getComponent())
                        {
                            // 永久脱离态模块（如 Winamp）收到系统关闭（Alt+F4 / 任务栏关闭）直接关闭并停播，绝不停靠回工作区
                            if (mp->requiresAlwaysFloating())
                                ed->closeFloatingModule (mp);
                            else
                                ed->dockFloatingModule (mp, bounds);
                        }
                });
            },
            this);

        floatingWindows_.push_back(std::unique_ptr<FloatingModuleWindow>(window));

        // 浮动 Milkdrop 窗口计数（脱离态自身 GLView 挂载独立无交换链/原生 GPU OpenGLContext）
        if (panel->getModuleType() == ModuleType::milkdrop)
        {
            ++floating_milkdrop_count_;
        }

        window->setUsingNativeTitleBar(false);
        window->setTitleBarHeight(0);
        window->setResizable(! panel->usesCustomFramelessChrome(), false);
        window->setDropShadowEnabled(false);
        window->setLookAndFeel(&getPinkXPLookAndFeel()); // Bug 修复：防止脱离后 LookAndFeel 链断裂导致子控件回退为系统默认样式

        // 先把 panel 从 workspace 移入浮窗子级 glHost_，再切换浮动态并保留 GL 接管态：
        //   ① 避免在旧父容器 workspace 中误置 pendingFullRepaint 导致后续 120ms 重绘被吞；
        //   ② 目标浮窗具备独立 GL 时不复位 glDirectActive，杜绝弹出瞬间回退旧软件路径闪错帧。
        window->attachHostedModule();
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (panel))
            gmod->prepareForHostTransfer (true, willUseFloatingGl);
        else
            panel->setFloating (true);

        // 模块脱离 tree 后 bounds 可能被清零，显式恢复到脱离前尺寸
        panel->setBounds(savedBounds.withPosition(0, 0));
        window->setBounds(screenBounds);
        // 缩放下限统一成模块自身的最小尺寸（必须在 setBounds 之后、锁定之前）
        window->applyModuleResizeLimits();
        const bool pureLocked = isPureMeterLocked();
        window->setLayoutLocked (shouldLockFloatingWindow (*window));
        if (! panel->usesCustomFramelessChrome())
            panel->setMeterOnlyMode (pureLocked);

        // 为永久脱离态 VirtuPet 绑定任务栏自由巡逻、高空拎起抛落、滚轮缩放与穿底回调
        if (auto* petPanel = dynamic_cast<VirtuPetModule*> (panel))
        {
            juce::Component::SafePointer<FloatingModuleWindow> safeWin (window);
            VirtuPetModule::DesktopStageCallbacks stageCb;
            stageCb.getMonitorWorkArea = [safeWin]() -> juce::Rectangle<int>
            {
                const auto& displays = juce::Desktop::getInstance().getDisplays();
                const juce::Displays::Display* disp = nullptr;
                if (auto* w = safeWin.getComponent())
                    disp = displays.getDisplayForRect (w->getBounds());
                if (disp == nullptr)
                    disp = displays.getPrimaryDisplay();
                return (disp != nullptr) ? disp->userArea : juce::Rectangle<int> (0, 0, 1920, 1040);
            };
            stageCb.getWindowScreenBounds = [safeWin]() -> juce::Rectangle<int>
            {
                if (auto* w = safeWin.getComponent())
                    return w->getBounds();
                return {};
            };
            stageCb.moveWindowTopLeft = [safeWin] (juce::Point<int> pt)
            {
                if (auto* w = safeWin.getComponent())
                    w->setTopLeftPosition (pt);
            };
            stageCb.resizeWindowAnchoredBottomCenter = [safeWin, safePanel] (int newW, int newH)
            {
                auto* w = safeWin.getComponent();
                auto* p = safePanel.getComponent();
                if (w == nullptr || p == nullptr)
                    return;
                const auto oldB = w->getBounds();
                const auto& displays = juce::Desktop::getInstance().getDisplays();
                const auto* disp = displays.getDisplayForRect (oldB);
                if (disp == nullptr)
                    disp = displays.getPrimaryDisplay();
                const auto ua = (disp != nullptr && ! disp->userArea.isEmpty())
                                    ? disp->userArea
                                    : juce::Rectangle<int> (0, 0, 1920, 1040);
                const int newX = juce::jlimit (ua.getX(),
                                               juce::jmax (ua.getX(), ua.getRight() - newW),
                                               oldB.getCentreX() - newW / 2);
                // 保持当前落脚底沿不跳位（无论停在模块抬头、软件底栏还是任务栏都原地缩放）
                const int preservedY = oldB.isEmpty() ? (ua.getBottom() - newH)
                                                      : (oldB.getBottom() - newH);
                const int newY = juce::jlimit (ua.getY(),
                                               juce::jmax (ua.getY(), ua.getBottom() - newH),
                                               preservedY);
                p->setBounds (0, 0, newW, newH);
                w->setBounds (newX, newY, newW, newH);
                w->repaint();
            };
            stageCb.getLandingSurfaces = [safeEditor, safeWin]() -> std::vector<VirtuPetModule::LandingSurface>
            {
                std::vector<VirtuPetModule::LandingSurface> out;
                const auto& displays = juce::Desktop::getInstance().getDisplays();
                const juce::Displays::Display* disp = nullptr;
                if (auto* w = safeWin.getComponent())
                    disp = displays.getDisplayForRect (w->getBounds());
                if (disp == nullptr)
                    disp = displays.getPrimaryDisplay();
                const auto work = (disp != nullptr && ! disp->userArea.isEmpty())
                                      ? disp->userArea
                                      : juce::Rectangle<int> (0, 0, 1920, 1040);

                if (auto* ed = safeEditor.getComponent())
                {
                    auto* top = ed->getTopLevelComponent();
                    auto* rw  = dynamic_cast<juce::ResizableWindow*> (top);
                    const bool mainVisible = ed->isShowing()
                                          && top != nullptr
                                          && top->isShowing()
                                          && (rw == nullptr || ! rw->isMinimised());
                    if (mainVisible && ed->workspace != nullptr && ed->workspace->isShowing())
                    {
                        const auto wsScreen = ed->workspace->getScreenBounds();
                        // 1) 软件下方控制区（底部工具栏顶沿；若隐藏 chrome 则回退画布底沿）
                        const auto tbLocal = ed->workspace->getToolbarArea();
                        if (! tbLocal.isEmpty() && ed->workspace->isChromeVisible())
                        {
                            const auto tbScreen = ed->workspace->localAreaToGlobal (tbLocal);
                            if (tbScreen.getWidth() >= 48
                                && tbScreen.getY() >= work.getY() + 12
                                && tbScreen.getY() <= work.getBottom() + 4)
                            {
                                VirtuPetModule::LandingSurface s;
                                s.id       = "bottom_control";
                                s.leftX    = tbScreen.getX();
                                s.rightX   = tbScreen.getRight();
                                s.surfaceY = tbScreen.getY();
                                s.kind     = VirtuPetModule::SurfaceKind::bottomControl;
                                out.push_back (std::move (s));
                            }
                        }
                        else if (! wsScreen.isEmpty())
                        {
                            const auto canvasScreen = ed->workspace->localAreaToGlobal (ed->workspace->getCanvasArea());
                            if (canvasScreen.getWidth() >= 48
                                && canvasScreen.getBottom() >= work.getY() + 24
                                && canvasScreen.getBottom() <= work.getBottom() + 4)
                            {
                                VirtuPetModule::LandingSurface s;
                                s.id       = "bottom_control";
                                s.leftX    = canvasScreen.getX();
                                s.rightX   = canvasScreen.getRight();
                                s.surfaceY = canvasScreen.getBottom();
                                s.kind     = VirtuPetModule::SurfaceKind::bottomControl;
                                out.push_back (std::move (s));
                            }
                        }

                        // 2) 软件内全部可见嵌入式模块的抬头顶沿
                        const int modCount = ed->workspace->getNumModules();
                        for (int i = 0; i < modCount; ++i)
                        {
                            auto* m = ed->workspace->getModule (i);
                            if (m == nullptr || ! m->isVisible() || ! m->isShowing()
                                || m->isFloating() || m->getModuleType() == ModuleType::virtuPet)
                                continue;

                            const auto mb = m->getScreenBounds();
                            if (mb.getWidth() < 36 || mb.getHeight() < 24)
                                continue;
                            if (mb.getY() < work.getY() + 8 || mb.getY() > work.getBottom() - 8)
                                continue;

                            // 排除抬头中点被更高层级同级模块遮挡的平台
                            const juce::Point<int> headerProbe (mb.getCentreX(), mb.getY() + 4);
                            bool occluded = false;
                            for (int j = i + 1; j < modCount; ++j)
                            {
                                auto* upper = ed->workspace->getModule (j);
                                if (upper != nullptr && upper->isVisible() && ! upper->isFloating()
                                    && upper->getModuleType() != ModuleType::virtuPet
                                    && upper->getScreenBounds().contains (headerProbe))
                                {
                                    occluded = true;
                                    break;
                                }
                            }
                            if (occluded)
                                continue;

                            VirtuPetModule::LandingSurface s;
                            s.id       = "mod:" + m->getModuleId();
                            s.leftX    = mb.getX();
                            s.rightX   = mb.getRight();
                            s.surfaceY = mb.getY();
                            s.kind     = VirtuPetModule::SurfaceKind::moduleHeader;
                            out.push_back (std::move (s));
                        }
                    }

                    // 3) 其他可见脱离浮窗（如悬浮 Winamp / 频谱）的顶沿同样可落脚蹦迪
                    for (const auto& fw : ed->floatingWindows_)
                    {
                        if (fw == nullptr || ! fw->isVisible() || ! fw->isShowing())
                            continue;
                        auto& fm = fw->getModulePanel();
                        if (fm.getModuleType() == ModuleType::virtuPet)
                            continue;
                        const auto fb = fw->getBounds();
                        if (fb.getWidth() < 48 || fb.getHeight() < 24)
                            continue;
                        if (fb.getY() < work.getY() + 8 || fb.getY() > work.getBottom() - 8)
                            continue;

                        VirtuPetModule::LandingSurface s;
                        s.id       = "float:" + fm.getModuleId();
                        s.leftX    = fb.getX();
                        s.rightX   = fb.getRight();
                        s.surfaceY = fb.getY();
                        s.kind     = VirtuPetModule::SurfaceKind::moduleHeader;
                        out.push_back (std::move (s));
                    }
                }

                // 4) 当前显示器任务栏上沿（始终兜底）
                VirtuPetModule::LandingSurface tb;
                tb.id       = "taskbar";
                tb.leftX    = work.getX();
                tb.rightX   = work.getRight();
                tb.surfaceY = work.getBottom();
                tb.kind     = VirtuPetModule::SurfaceKind::taskbar;
                out.push_back (std::move (tb));
                return out;
            };
            stageCb.onClickThroughChanged = [safeWin] (bool)
            {
                if (auto* w = safeWin.getComponent())
                    w->syncBackdropTransparency (false);
            };
            stageCb.onAutoHideFullscreenChanged = [safeEditor] (bool enabled)
            {
                if (auto* ed = safeEditor.getComponent(); ed != nullptr && ! enabled)
                    ed->setVirtuPetHiddenByFullscreen (false);
            };
            stageCb.onPersistentStateChanged = [safeEditor]()
            {
                if (auto* ed = safeEditor.getComponent())
                {
                    ed->syncFloatingWindowStatesToWorkspace();
                    ed->persistCurrentLayoutToProcessor();
                }
            };
            stageCb.onHideToTrayRequested = [safeEditor]()
            {
                if (auto* ed = safeEditor.getComponent())
                    ed->hideVirtuPetToTray();
            };
            petPanel->setDesktopStageCallbacks (std::move (stageCb));
        }

        const bool headlessTestNoDesktop =
            (panel->getModuleType() == ModuleType::virtuPet)
            && (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", "").trim() == "1")
            && ! isOnDesktop();

        if (! headlessTestNoDesktop)
        {
            window->addToDesktop();               // 创建 native peer → 触发 resized() → 模块填满窗口

           #if JUCE_WINDOWS
            // 浮窗同步切回 Software 2D 后端（与主窗口一致，规避 AMD D2D 卸载死锁），
            //   随后由下方 attachGlContextIfEligible() 挂载独立 OpenGLContext 承担全部 GPU 渲染！
            if (auto* floatPeer = window->getPeer())
                if (floatPeer->getAvailableRenderingEngines().size() > 1)
                    floatPeer->setCurrentRenderingEngine (0);
           #endif
            window->syncBackdropTransparency();
        }

       #if JUCE_WINDOWS
        // 多屏（混合 DPI）落位修正（v2.9.9 经验：跨屏定位必须物理像素——JUCE 的
        //   setBounds 会按"窗口当前所在显示器"换算，目标屏不是当前屏时位置整体用错
        //   原点。模块靠近上方低分辨率屏时，peer 创建的初始落点会整块跳偏）。
        //   修正：模块相对 Editor 的逻辑偏移 × Editor 所在屏 scale = 物理偏移，
        //   以 Editor 物理左上角为基准 SetWindowPos（SWP_NOSIZE，尺寸交给系统按
        //   目标屏处理），再夹到落点所在显示器的物理边界内。窗口尚未 setVisible，
        //   全程不可见，无闪烁。
        if (centerOnActiveDisplay && ! y2kScreenSimulationActive())
        {
            POINT cursorPt {};
            Y2KMonitorPx target;
            const bool haveTarget =
                (GetCursorPos (&cursorPt) != FALSE
                 && y2kGetMonitorPxForPoint ({ (int) cursorPt.x, (int) cursorPt.y }, target)
                 && ! target.work.isEmpty())
                || (y2kGetMonitorPxForPoint ({ 0, 0 }, target) && ! target.work.isEmpty());
            if (haveTarget)
            {
                auto centerInWork = [&] (juce::Rectangle<int> rectPx) -> juce::Point<int>
                {
                    const int pxX = juce::jlimit (target.work.getX(),
                                                  juce::jmax (target.work.getX(), target.work.getRight()  - rectPx.getWidth()),
                                                  target.work.getCentreX() - rectPx.getWidth() / 2);
                    const int pxY = juce::jlimit (target.work.getY(),
                                                  juce::jmax (target.work.getY(), target.work.getBottom() - rectPx.getHeight()),
                                                  target.work.getCentreY() - rectPx.getHeight() / 2);
                    return { pxX, pxY };
                };

                const auto winRect = y2kGetWindowRectPx (window);
                y2kMoveWindowToPx (window, centerInWork (winRect));

                // 跨混合 DPI 屏幕落位触发 WM_DPICHANGED 尺寸变化时，按最终物理尺寸补正一次居中
                const auto postRect = y2kGetWindowRectPx (window);
                if (postRect.getWidth() != winRect.getWidth() || postRect.getHeight() != winRect.getHeight())
                    y2kMoveWindowToPx (window, centerInWork (postRect));
            }
        }
        else if (! useCursorSpawnPos && ! y2kScreenSimulationActive())
        {
            if (auto* top = getTopLevelComponent())
            {
                Y2KMonitorPx mon;
                if (y2kGetMonitorPxForWindow (top, mon) && ! mon.total.isEmpty())
                {
                    const auto topLogical = top->getScreenBounds();
                    const auto topPx      = y2kGetWindowRectPx (top);
                    if (! topPx.isEmpty())
                    {
                        const juce::Point<int> px {
                            topPx.getX() + y2kLogicalToPx (screenBounds.getX() - topLogical.getX(), mon.scale),
                            topPx.getY() + y2kLogicalToPx (screenBounds.getY() - topLogical.getY(), mon.scale)
                        };

                        Y2KMonitorPx target;
                        if (y2kGetMonitorPxForPoint (px, target) && ! target.total.isEmpty())
                        {
                            const auto winRect = y2kGetWindowRectPx (window);
                            y2kMoveWindowToPx (window, {
                                juce::jlimit (target.total.getX(),
                                              juce::jmax (target.total.getX(),
                                                          target.total.getRight()  - winRect.getWidth()),  px.x),
                                juce::jlimit (target.total.getY(),
                                              juce::jmax (target.total.getY(),
                                                          target.total.getBottom() - winRect.getHeight()), px.y) });
                        }
                        else
                        {
                            y2kMoveWindowToPx (window, px);
                        }
                    }
                }
            }
        }
       #endif

        // Windows 独立 GL 浮窗：
        //   ① setVisible(true) 前先开启 DWMWA_CLOAK 并暂隐子容器 glHost_，防止 Windows 在
        //      ShowWindow/SetWindowPos 同步发送 WM_PAINT 时（此时 glHost_ 尚未挂 CachedImage）
        //      直接以软件 GDI 绘出 module_::paintLegacyContent()；
        //   ② setAlwaysOnTop + setVisible 完成后立即恢复 glHost_ 可见并同步 attachGlContextIfEligible()，
        //      确保任何后续 WM_PAINT 均命中 glHost_::cachedImage，且等首帧 GL SwapBuffers +
        //      子 GL HWND 显示后再瞬间揭幕。
        bool startHiddenInTray = false;
        if (auto* petPanel = dynamic_cast<VirtuPetModule*> (panel))
        {
            startHiddenInTray = (! isPluginHost && petPanel->isHiddenInTray());
            virtuPetHiddenInTray_ = startHiddenInTray;
            if (startHiddenInTray)
            {
                petPanel->setSimulationPaused (true);
                window->setVisible (false);
            }
        }

        if (! headlessTestNoDesktop && ! startHiddenInTray)
        {
            if (willUseFloatingGl)
            {
                window->beginCloakUntilFirstGlFrame();
                window->setGlHostVisible (false);
            }

            // 脱离模块默认自动置顶（与主窗口置顶态解耦），用户可通过该浮窗右键菜单独立关闭/开启置顶
            bool wantFloatOnTop = true;
            if (! panel->requiresAlwaysFloating() && workspace != nullptr)
            {
                const auto& states = workspace->getFloatingModuleStatesRaw();
                if (auto it = states.find (panel->getModuleId()); it != states.end())
                    wantFloatOnTop = it->second.alwaysOnTop;
            }
            window->setFloatingAlwaysOnTop (wantFloatOnTop);
            window->setVisible(true);             // ★ DocumentWindow ctor addToDesktop=false 时 isVisible=false，
                                                  //    addToDesktop() 仅创建 peer 不保证 setVisible(true)
            if (panel->requiresAlwaysFloating())
                enforceAlwaysFloatingAboveMain();
            if (willUseFloatingGl)
                window->setGlHostVisible (true);

            // 独立浮窗挂载专属 OpenGLContext + GlDirectRenderer（与主窗口完全一致的 GPU 渲染管线）
            window->attachGlContextIfEligible();
        }
        if (Y2K_DIAG_ENABLED())
        {
            const auto* gmod = dynamic_cast<const GlDirectModuleBase*> (panel);
            Y2K_DIAG ("GL", "popOutModule: " + moduleTypeToString (panel->getModuleType())
                                  + " screenBounds=" + window->getScreenBounds().toString()
                                  + " glAttached=" + juce::String (window->isGlAttached() ? 1 : 0)
                                  + " glActive=" + juce::String (gmod != nullptr && gmod->glDirectActive.load (std::memory_order_acquire) ? 1 : 0));
        }

        // 主窗口立刻刷清已脱离模块的旧占位区域
        if (workspace != nullptr)
            workspace->repaint();
        RequestGlFrame();
        notifyFloatingWindowsChanged();

        // screenBounds 不在此处记录：popOutModule 创建的窗口位置尚未被 restore 逻辑
        // 修正（restore 时会在 setBounds 后立即更新），且首个 handleAsyncUpdate 会覆盖。

    };

    // 4.0b) 嵌入态模块拖出模块显示区 → 异步触发无缝自动脱离（仅 Standalone 模式）
    workspace->onModuleDragOutDetachRequested = [this] (ModulePanel* panel,
                                                        juce::Point<int> grabOffset,
                                                        juce::Point<int> mouseScreen)
    {
        if (panel == nullptr || isPluginHost)
            return;
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
        juce::Component::SafePointer<ModulePanel> safeP (panel);
        juce::MessageManager::callAsync ([safeEd, safeP, grabOffset, mouseScreen]()
        {
            if (auto* ed = safeEd.getComponent())
                if (auto* mp = safeP.getComponent())
                    ed->beginDragOutAutoDetach (mp, grabOffset, mouseScreen);
        });
    };

    // ★ Bug2修复：恢复上一次会话中处于脱离态的模块（仅在 Standalone 模式）
    //   必须在 onModulePopOutRequested 设置完毕和 onLayoutPresetChanged 设置之前执行，
    //   因为需要 onModulePopOutRequested 回调来创建 FloatingModuleWindow。
    //   具体重建逻辑见 restoreFloatingWindowsFromWorkspace()（退出 stick 后也复用它）。
    restoreFloatingWindowsFromWorkspace();

    // 4.b) P4：host 调用 getStateInformation 前，Processor 会触发此钩子，
    //      把 ModuleWorkspace 里 debounce 合并中的变更立即 flush，并
    //      同步回写最新 XML 到 savedLayoutXml，避免保存到工程的布局
    //      落后 16ms 的"上一版"（仅 Message Thread 上执行，避免跨线程触碰 UI）。
    processor.setFlushPendingUiStateBeforeSave ([this]()
    {
        auto* mm = juce::MessageManager::getInstanceWithoutCreating();
        if (mm == nullptr || ! mm->isThisTheMessageThread())
            return;

        if (workspace != nullptr)
        {
            syncFloatingWindowStatesToWorkspace();
            workspace->flushPendingLayoutChange();
            // flushPendingLayoutChange 内部若有待决通知会同步回调
            // onLayoutChanged → 写回当前槽；若无待决，这里兜底
            // 再写一次也廉价（仅字符串赋值），保证一致性。
            persistCurrentLayoutToProcessor();
        }
    });

    // 4.05) 布局预设切换：Preset 1 = 默认布局 + 默认窗口大小；
    //       Preset 2 = 把顶层窗口宽度拉到当前屏幕宽，并让默认模块横向等分 canvas。
    //       实现细节：
    //         · 先清空 workspace 的所有现有模块 / 拼豆贴画；
    //         · Preset 1：恢复 Editor 尺寸到 960×640，然后调 loadInitialModules()
    //           的"默认分支"（强制传空 XML 以绕过恢复路径）；
    //         · Preset 2：取当前所在屏幕 userArea 的宽度，调整顶层窗口宽度到该值，
    //           顶层窗口 x 移到屏幕左边；workspace 的 canvas 拿到后按横向等分
    //           7 个默认模块。
    //         · 切换后手动 notifyLayoutChanged 以把新布局回写 Processor。
    workspace->onLayoutPresetChanged = [this](ModuleWorkspace::LayoutPreset preset)
    {
        if (isMilkdropExportBusy())
            return;

        // #10: 在切换预设归位浮窗与改写布局前，保存用户进入预设浏览链前的完整工作区快照
        capturePrePresetSnapshotBeforeSwitch();

        // ★ Bug4修复：切换布局预设前，强制归位所有脱离态模块
        //   否则新旧布局混杂，切换后的模块与残留浮动窗口并存。
        //   v2.8.5：stick 驻留态例外 —— 重置的是"条状槽布局"，用户脱离出去的
        //   模块应当继续以浮动窗口存在，不能被 dock 回来再被 clearAllModules 删掉。
        if (workspace != nullptr && !floatingWindows_.empty() && ! stickActive)
        {
            // 先保存当前布局（包含浮动模块的干净布局，写入当前活动槽）
            persistCurrentLayoutToProcessor();

            // 收集所有非永久脱离态浮窗，统一走标准 dockFloatingModule() 归位：
            //   ★ 关键修复：此前此处手写循环先调 detachHostedModule() 后调 setFloating(false)，
            //     且漏减 floating_milkdrop_count_、漏调 projectM/GLEW reload 与解除 milkdrop_renderer_suspended_，
            //     导致「先把 Milkdrop 脱离，再切换到带 Milkdrop 的预设（如 Pure MilkDrop）」100% 永久挂起卡死！
            std::vector<std::pair<ModulePanel*, juce::Rectangle<int>>> toDock;
            toDock.reserve (floatingWindows_.size());
            for (const auto& wnd : floatingWindows_)
            {
                if (wnd == nullptr)
                    continue;
                auto* content = wnd->getHostedModule();
                if (content != nullptr && ! content->requiresAlwaysFloating())
                    toDock.emplace_back (content, wnd->getSavedBounds());
            }

            for (const auto& item : toDock)
                dockFloatingModule (item.first, item.second);
        }

        // v3.7：保持当前 Hide 状态直接计算 canvas，杜绝全屏/9:16 预设在 Hide 态下临时展开工具栏导致底部留出 62px 缝隙。
        // 若用户在引导期间手动从下拉切换了其他布局预设，尊重其意图并正常收尾引导
        if (! applyingOnboardingSetup_ && isOnboardingActive())
            completeTutorial();

        if (workspace != nullptr)
        {
            ModuleWorkspace::ScopedUndoTransaction undoTx (
                *workspace, y2k::tr ("Switch layout preset"), /*structural=*/true, /*captureWindow=*/true);
            applyLayoutPreset ((int) preset);
        }
        else
        {
            applyLayoutPreset ((int) preset);
        }

        if (workspace != nullptr)
            workspace->showPresetRestoreBanner (activePresetDisplayName_);
    };

    workspace->onCanRestorePrePresetLayout = [this]()
    {
        return hasPrePresetLayoutSnapshot();
    };
    workspace->onRestorePrePresetLayoutClicked = [this]()
    {
        restorePrePresetLayout();
    };
    workspace->onUserEditedLayout = [this]()
    {
        inPresetBrowseChain_  = false;
        activeLayoutPresetId_ = -1;
    };

    // 4.05b) 预设 Save/Load —— Standalone 由 Y2KStandaloneApp 处理并刷盘，
    //        VST3/AU 等无外层订阅的宿主直接走 Editor 内存级零重启热导出/热载入（#09）。
    workspace->onSavePresetRequested = [this](juce::File dest)
    {
        if (onSaveSettingsRequested)
        {
            onSaveSettingsRequested (dest);
            return;
        }
        juce::String err;
        if (! exportLocalSettingsFileFromEditor (dest, err) && err.isNotEmpty())
        {
            y2k::ui::PinkXPAlertDialog::showAsync (
                y2k::ui::PinkAlertIcon::warning,
                y2k::tr ("Save Preset Locally"),
                err,
                { y2k::tr ("OK") },
                {},
                false,
                getScreenBounds());
        }
    };
    workspace->onLoadPresetRequested = [this](juce::File src)
    {
        if (onLoadSettingsRequested)
        {
            onLoadSettingsRequested (src);
            return;
        }
        juce::String err;
        if (! hotLoadLocalArchiveFile (src, err) && err.isNotEmpty())
        {
            y2k::ui::PinkXPAlertDialog::showAsync (
                y2k::ui::PinkAlertIcon::warning,
                y2k::tr ("Load Local Preset"),
                err,
                { y2k::tr ("OK") },
                {},
                false,
                getScreenBounds());
        }
    };

    // 4.05b2) 应用级桌面/分享/创作功能入口（仅 Standalone 暴露，VST3/AU 插件宿主完全屏蔽）：
    //   · 创意工坊（下载/发布/调色板）、首启 5 秒向导、OBS 采集帮助
    //   · 3 秒桌搭分享卡、离线导出音乐视频 MP4、一键复制/导入桌搭短口令
    y2k::workshop_web::retainClientLifecycle();
    if (! isPluginHost)
    {
        workspace->onWorkshopClicked = [this]()
        {
            openWorkshopWindow (0 /*Explore*/, 0 /*Full Setup*/);
        };
        workspace->onWorkshopPublishClicked = [this]()
        {
            openWorkshopWindow (3 /*Publish*/, 0 /*Full Setup*/);
        };
        workspace->onPaletteWorkshopClicked = [this]()
        {
            openWorkshopWindow (3 /*Publish*/, 2 /*Palette*/);
        };
        y2k::workshop_web::ensureRegistered();
        workspace->onOnboardingWizardClicked = [this]()
        {
            openOnboardingWizard();
        };
        workspace->onOpenObsGuideClicked = [this]()
        {
            openObsGuideDialog();
        };
        workspace->onOpenShareCardClicked = [this]()
        {
            openShareCardDialog();
        };
        workspace->onOpenExportVideoClicked = [this]()
        {
            openExportVideoDialog();
        };
        workspace->onCopyDeskShortCodeClicked = [this]()
        {
            copyCurrentDeskShortCode (true);
        };
        workspace->onPasteDeskShortCodeClicked = [this]()
        {
            openShortCodeInputDialog();
        };
        workspace->onApplyShortCodeBannerClicked = [this] (const juce::String& token)
        {
            applyDeskShortCodeText (token);
        };
        workspace->onDismissShortCodeBannerClicked = [this] (const juce::String& token)
        {
            if (token.isNotEmpty())
            {
                const auto digest = y2k::preset::computeShortCodeDigest (token);
                if (! dismissedShortCodeDigests_.contains (digest))
                    dismissedShortCodeDigests_.add (digest);
            }
        };
    }
    workspace->setWorkshopUiVisible (! isPluginHost && y2k::steam::workshop::anyWorkshopBackendLinked());

#if JUCE_WINDOWS
    // 4.05c) stick 模式按钮（Windows 专属）：STICK 进入 / X 退出 / 四边菜单选择
    workspace->onStickClicked      = [this]() { enterStickMode(); };
    workspace->onStickExitClicked  = [this]() { exitStickMode(); };
    workspace->onStickEdgeSelected = [this](int edge)
    {
        setStickEdge (static_cast<Y2KmeterAudioProcessor::StickEdge> (juce::jlimit (0, 3, edge)));
    };
#endif

    // 4.1) chrome 可见性变化（Hide/Show 按钮 / 右键菜单 / Esc / 托盘 / 启动恢复）→ 进入/退出纯仪表隐藏态
    workspace->onChromeVisibleChanged = [this](bool visible)
    {
        setAutoHideMode (! visible);
        refreshOnboardingCoachDescriptor();
        RequestGlFrame();
    };

    workspace->isWallpaperModeActiveQuery = [this]() -> bool
    {
        if (isWallpaperModeQuery)
            return isWallpaperModeQuery();
        return wallpaperModeActive_;
    };
    workspace->onWallpaperModeRequested = [this] (bool wantWallpaper)
    {
        if (onWallpaperModeRequested)
            onWallpaperModeRequested (wantWallpaper);
    };
    workspace->onBackdropModeSelectedFromUi = [this] (PinkXP::BackdropMode mode)
    {
        if (onSelectBackdropFromEditorUi)
            onSelectBackdropFromEditorUi (mode);
        else
            PinkXP::applyBackdropMode (mode);
    };

    // 4.1b) 纯仪表隐藏态右键菜单（解除隐藏 / 删除脱离模块 / 导出音乐视频 / 置顶 / 关闭）
    workspace->onPureMeterContextMenuRequested = [this](juce::Point<int> screenPos, ModulePanel* sourcePanel)
    {
        showPureMeterContextMenu (screenPos, sourcePanel);
    };

    // 4.1c) 常规态脱离浮动模块右键菜单（删除此模块 / 导出音乐视频）
    workspace->onFloatingModuleContextMenuRequested = [this](juce::Point<int> screenPos, ModulePanel* sourcePanel)
    {
        if (sourcePanel != nullptr)
            showFloatingModuleContextMenu (screenPos, *sourcePanel);
    };

    // v2.8.2：旧版 workspace 悬停回调（onMouseEntered/Moved/Exited）不再使用 ——
    //   Hide 悬停改为 30Hz 轮询鼠标是否位于顶层窗口内（updateChromeReveal），
    //   不依赖任何 enter/exit 事件，也就不会因窗口 resize 产生的虚假事件而抖动。
    workspace->onMouseEntered = nullptr;
    workspace->onMouseMoved   = nullptr;
    workspace->onMouseExited  = nullptr;

    // 4.2) 音频源下拉变化 → 透传给外部（Standalone App 订阅后会真正切换音频设备）
    workspace->onAudioSourceChanged = [this](const juce::String& sourceId, bool isLoopback)
    {
        if (onAudioSourceChanged) onAudioSourceChanged (sourceId, isLoopback);
    };
    workspace->onAudioSourceListRequested = [this]()
    {
        if (onAudioSourceListRequested) onAudioSourceListRequested();
    };

    // 4.3) FPS 限制按钮切换 → 修改 AnalyserHub 的 FrameDispatcher 频率
    workspace->onFpsLimitChanged = [this](int hz)
    {
        // FPS 限制采用"封顶"语义：FrameDispatcher 固定以用户选择的上限频率调度。
        // hz=0 表示无上限：下发 120Hz（analyser 内部允许的最大值）。
        if (hz == 0)
        {
            userRequestedFpsLimit = 0;
            activeDispatchHz      = 120;
        }
        else
        {
            userRequestedFpsLimit = juce::jlimit (15, 120, hz);
            activeDispatchHz      = userRequestedFpsLimit;
        }

        processor.getAnalyserHub().startFrameDispatcher (activeDispatchHz);
        // 立即重置统计起点，避免切换后显示跨区间的均值
        frameCounter.store (0, std::memory_order_relaxed);
        lastFrameCounterSample = 0;
        lastGlFrameCounterSample = glFrameCounter.load (std::memory_order_relaxed);
        vblankPacer_.reset (true);   // 保留已测得的显示器刷新率估计
        syncToyExpectedFps();
        updateFramePacingFallbackTimer();
        lastFpsTimeMs = juce::Time::getMillisecondCounterHiRes();
    };

    // 4.4) gain 控制条变化 → 下发到分析输入增益（仅影响分析链，不影响透传输出）
    workspace->onInputGainChanged = [this](float db)
    {
        processor.setAnalysisInputGainDb (db);
    };
    workspace->setInputGainDb (processor.getAnalysisInputGainDb());

    // 4.5) 底部全局 FFT Size 控件已下线（各频谱模块拥有专属 FFT 规则并共享底层多阶 FFT 缓存池）

    // 颜色存档独立：把用户级的独立主题库文件（Y2Kmeter.themeLibrary.xml）读入内存。
    //   · Standalone 在 initialise 1.15 已经读过（本函数幂等，直接返回）；
    //   · VST3/AU 没有那个启动阶段，靠这里保证"我的主题"在编辑器首次绘制前就位，
    //     且它是用户级的、不会随宿主工程切换而丢失。
    PinkXP::ThemeLibrary::instance().ensureLoadedFromLibraryFile();

    // 订阅主题变更 → 切主题后刷新全局重绘
    // 绿幕 / 透明背景模式：Editor 自身（标题栏 / 工具栏）是一个悬停显露区域；
    //   透明模式下通过 markChromaChromeOnlyArea 仅在标题栏 + 工具栏区域显露，
    //   模块之间的空白画布缝隙保持 100% 透明与点击穿透。
    if (PinkXP::isOsWindowTransparentBackdrop())
        setOpaque (false);

    PinkXP::markChromaRegion (*this);
    PinkXP::markChromaChromeOnlyArea (*this, [this] (juce::Point<int> p) -> bool
    {
        if (! PinkXP::isOsWindowTransparentBackdrop())
            return true;

        // 1) 顶部标题栏（Hide 未浮现时取顶部 18px 轻量热区；常驻或 Hide 已浮现时覆盖完整标题栏）
        const int topBandH = (chromeDim && ! chromeRevealed)
                                 ? PinkXP::ui (18)
                                 : (getTitleBarBounds().getBottom() + 1);
        if (p.y >= 0 && p.y < topBandH)
            return true;

        // 2) 底部工具栏 + 展开中的附属工具栏浮层（More 溢出条 / Gain 滑条 / 内嵌调色工作室）
        if (workspace != nullptr && workspace->isPointInToolbarOverlay (p - workspace->getPosition()))
            return true;

        return false;
    });

    chromaRevealSubToken = PinkXP::subscribeChromaRevealChanged ([this] (juce::Component* prev, juce::Component* next)
    {
        syncEditorChromeAlpha();
        if (prev == this || next == this || PinkXP::isTransparentBackdrop())
            repaint (getTitleBarBounds().withTrimmedBottom (-1));
    });

    MilkdropTintPass::refreshActiveThemeGradeFromUi();
    themeSubToken = PinkXP::subscribeThemeChanged([this]()
    {
        // 同步刷新 MilkDrop 主题调色缓存；开启「跟随主题颜色」时推进版本并请求重绘，
        // 确保切换主题或拖动调色色环实时预览期间画面都能即时跟手换色。
        MilkdropTintPass::refreshActiveThemeGradeFromUi();
        if (GetMilkdropVisualState().follow_theme)
        {
            milkdrop_visual_version_.fetch_add (1, std::memory_order_relaxed);
            RequestGlFrame();
        }

        // 调色工作室拖动实时预览期：纯颜色微调（不会改变背景模式 / 视觉风格 / 字体），
        // 跳过整窗桌面缓存销毁与重烘焙，仅标脏待松手终帧重建并触发轻量重绘。
        if (PinkXP::isThemeLivePreviewActive())
        {
            desktopCacheDirty = true;
            repaint();
            for (auto& wnd : floatingWindows_)
                if (wnd != nullptr)
                    wnd->refreshThemeColours();
            return;
        }

        Y2K_LOG ("[palette] editor theme callback: invalidate desktop cache");
        if (auto* lnf = dynamic_cast<juce::LookAndFeel_V4*>(&getLookAndFeel()))
            juce::ignoreUnused(lnf);
        if (PinkXP::isOsWindowTransparentBackdrop())
        {
            if (! isPluginHost)
            {
                setOpaque (false);
               #if JUCE_WINDOWS
                // Windows Standalone 通过 DirectComposition (DXGI_ALPHA_MODE_PREMULTIPLIED) 保持 OpenGLContext
                //   全程挂载（60-240 FPS 零掉帧 + 零驱动黑底）；macOS 走 CoreAnimation 摘除 GL。
                setTransparentGlComposition (true);
               #else
                setOpenGlEnabledForBackdrop (false);
               #endif
            }
        }
        else
        {
            setOpaque (true);
           #if JUCE_WINDOWS
            setTransparentGlComposition (false);
           #else
            // macOS VST3/AU 插件模式无 Y2KStandaloneApp::syncBackdropWindowMode()，
            //   此处补回 GL 挂载（Standalone 由 syncBackdropWindowMode 重建不透明 peer 后统一挂载）。
            if (isPluginHost)
                setOpenGlEnabledForBackdrop (true);
           #endif
        }
        syncEditorChromeAlpha();
       #if JUCE_WINDOWS
        syncStickBackdropAppBarMode();
        syncTransparentGapPollerState();
       #endif
        if (PinkXP::isClickThroughBackdrop())
        {
            if (workspace != nullptr)
            {
                workspace->dismissTransientOverlays();
                workspace->setCornerShowButtonRevealed (false);
                workspace->setPureMeterHoverHintAlpha (0.0f);
            }
            resetPureMeterHoverHintState (false);
            if (tooltipWindow != nullptr)
                tooltipWindow->hideTip();
            chromeRevealPoller.stopTimer();
            if (chromeRevealed)
                setChromeRevealed (false);
            if (workspace != nullptr)
                workspace->setCornerShowButtonRevealed (false);
        }
        else if (autoHideMode && ! mainWindowHiddenInTray_ && ! wallpaperModeActive_ && ! chromeRevealPoller.isTimerRunning())
        {
            chromeRevealPoller.callback = [this] { updateChromeReveal(); };
            chromeRevealPoller.startTimerHz (30);
        }
        invalidateDesktopCache();
        repaint();

        // 浮动模块是独立的 top-level 窗口，不在 Editor 的组件子树里，
        //   上面的 repaint() 覆盖不到：这里逐个刷新窗口背景色、通知子控件重读
        //   主题色并重绘，否则脱离态下只有自己会重绘的控件（如按钮）跟着变。
        for (auto& wnd : floatingWindows_)
            if (wnd != nullptr)
                wnd->refreshThemeColours();

        if (onboardingChooser_ != nullptr)
            onboardingChooser_->refreshLanguageAndTheme();
        if (steamReviewBanner_ != nullptr && steamReviewBanner_->isVisible())
            steamReviewBanner_->refreshLanguageAndTheme();
        if (steamResidentHandoffDialog_ != nullptr)
            steamResidentHandoffDialog_->refreshLanguageAndTheme();
        if (obsGuideDialog_ != nullptr)
            obsGuideDialog_->refreshLanguageAndTheme();
        if (exportVideoDialog_ != nullptr)
            exportVideoDialog_->refreshLanguageAndTheme();
        if (shareCardDialog_ != nullptr)
            shareCardDialog_->refreshLanguageAndTheme();
        if (tutorialOverlay != nullptr && tutorialOverlay->isVisible())
        {
            refreshOnboardingCoachDescriptor();
            tutorialOverlay->refreshLanguageAndTheme();
        }

        // 视觉风格切换后字体也要换（像素 / 矢量 / 等宽终端字体）：广播期间不能
        //   再嵌套广播，异步走与切语言相同的"换字体 + 刷新布局"流程。
        if (PinkXP::activeTypefaceStale())
        {
            juce::Component::SafePointer<juce::Component> safe (this);
            juce::MessageManager::callAsync ([safe]
            {
                if (auto* self = dynamic_cast<Y2KmeterAudioProcessorEditor*> (safe.getComponent()))
                    if (PinkXP::activeTypefaceStale())
                        self->applyLanguageChange();
            });
        }
    });

    // 透明 / 透明穿底模式整体透明度实时同步（轻量路径：不失效任何静态位图缓存，120 FPS 丝滑拖动）
    opacitySubToken = PinkXP::subscribeTransparentOpacityChanged ([safe = juce::Component::SafePointer<juce::Component> (this)] (float)
    {
        auto* self = dynamic_cast<Y2KmeterAudioProcessorEditor*> (safe.getComponent());
        if (self == nullptr || self->editorBeingDestructed)
            return;
        if (PinkXP::isOsWindowTransparentBackdrop())
        {
            // 拖动透明度滑条时直接立即触发 GL 出帧（GlOpacityPass GPU 零开销缩放），120+ FPS 丝滑跟手预览
            if (self->openGLContext.isAttached() && ! self->mainWindowHiddenInTray_)
                self->openGLContext.triggerRepaint();
           #if ! JUCE_WINDOWS
            if (! self->isPluginHost)
                if (auto* top = self->getTopLevelComponent())
                    if (auto* handle = top->getWindowHandle())
                        y2k::winutil::applyNativeWindowOpacity (handle, true, PinkXP::getTransparentOpacity());
           #endif
        }
        for (auto& wnd : self->floatingWindows_)
            if (wnd != nullptr)
                wnd->syncTransparentOpacity();
    });

    wallpaperOptionsSubToken_ = PinkXP::subscribeWallpaperOptionsChanged (
        [safe = juce::Component::SafePointer<juce::Component> (this)] (const PinkXP::WallpaperOptions&)
        {
            if (auto* self = dynamic_cast<Y2KmeterAudioProcessorEditor*> (safe.getComponent()))
                if (! self->editorBeingDestructed)
                    self->handleWallpaperOptionsChanged();
        });

    // 应用默认主题（会把全局配色重写一次，确保状态一致）
    PinkXP::applyTheme(PinkXP::getCurrentThemeId());

    // 订阅界面语言切换（工具栏语言按钮 → y2k::i18n::setLanguage → 这里统一刷新）
    languageSubToken = y2k::i18n::subscribe ([safe = juce::Component::SafePointer<juce::Component> (this)]()
    {
        if (auto* self = dynamic_cast<Y2KmeterAudioProcessorEditor*> (safe.getComponent()))
            self->applyLanguageChange();
    });

    // 构造阶段 isShowing() 可能仍为 false，先确保分析链启动；
    // 后续由 visibilityChanged() 继续做可见性联动。
    processor.setAnalysisActive(true);

    // Editor 自身 10Hz 轮询：拉 Processor 的 CPU 占比并广播到所有模块的
    //   右下角标签，同时计算实际 FPS 下发给 workspace 的 FPS 标签
    startTimerHz (10);

    // 诊断：到这里为止构造已完成、Timer 已启动，UI 通道才开始参与
    //   "卡死"判定（否则构造本身耗时较长会被误报）。
    y2k::diag::setChannelActive (y2k::diag::Channel::UiMessage, true);
    y2k::diag::heartbeat (y2k::diag::Channel::UiMessage);

    // Phase F：启动全局 FrameDispatcher（模块构造中的 retain() 已让 refCounts 就绪）
    userRequestedFpsLimit = workspace->getFpsLimit();
    if (userRequestedFpsLimit == 0)
    {
        activeDispatchHz = 120;
    }
    else
    {
        userRequestedFpsLimit = juce::jlimit (15, 120, userRequestedFpsLimit);
        activeDispatchHz      = userRequestedFpsLimit;
    }
    processor.getAnalyserHub().startFrameDispatcher (activeDispatchHz);

    // 订阅帧分发，以计算实际 FPS（内部辅助类，避免 header 对 AnalyserHub 的硬依赖）
    fpsListener = std::make_unique<FpsFrameListener> (*this);
    processor.getAnalyserHub().addFrameListener (fpsListener.get());
    lastFpsTimeMs = juce::Time::getMillisecondCounterHiRes();

    // ------------------------------------------------------
    // Toybox：点击解压互动主管（挂在 Editor 全局鼠标监听 + FrameListener）
    //   · 启动时恒为 Chill；档位由连续互动（间隔 < 3 s）每 5 次自动升一档，
    //     3 s 无互动自动降回 Chill；不再有工具栏切换按钮 / OFF 选项。
    // ------------------------------------------------------
    Y2K_LOG ("[boot] ToyDirector create begin");
    toyDirector = std::make_unique<ToyDirector> (*this, *workspace, processor.getAnalyserHub());
    glToyRenderer_ = std::make_unique<y2ktoy::GlToyRenderer>();
    glOpacityPass_ = std::make_unique<y2k::ui::GlOpacityPass>();
    glWallpaperBackdropPass_ = std::make_unique<y2k::ui::GlWallpaperBackdropPass>();
    Y2K_LOG ("[boot] ToyDirector created");

    // Toybox 档位改为「连续互动自动升级」：启动时恒为 Chill，
    //   不再从工程状态 / ui.toyLevel 恢复（旧存档里的 Off=0 也不再可达）。
    const int initialToy = (int) ToyLevel::Chill;
    workspace->setToyDirector (toyDirector.get());
    workspace->setToyLevel (initialToy);
    toyDirector->setLevel ((ToyLevel) initialToy);
    toyDirector->setGlFrameRequester ([this]()
    {
        RequestGlFrame();
    });
    toyDirector->setExternalExclusionRectsProvider ([this] (std::vector<juce::Rectangle<int>>& out)
    {
        // workspace->collectToyExclusionRects(*this, out) 已由 ToyDirector::collectExclusionRects() 直接调用，
        //   这里只追加 Editor 顶层自持的可见浮层矩形。
        if (tooltipWindow != nullptr && tooltipWindow->isVisible() && ! tooltipWindow->getBounds().isEmpty())
            out.push_back (tooltipWindow->getBounds());

        if (tutorialOverlay != nullptr && tutorialOverlay->isVisible() && ! tutorialOverlay->getBounds().isEmpty())
            out.push_back (tutorialOverlay->getBounds());

        if (chromeDim && chromeRevealed
            && ! (PinkXP::isTransparentBackdrop() && ! PinkXP::isChromaRevealed (*this)))
        {
            const auto tb = getTitleBarBounds();
            if (! tb.isEmpty())
                out.push_back (tb);
        }
    });
    syncToyExpectedFps();
    toyDirector->onLevelChanged = [this] (int level)
    {
        if (workspace) workspace->setToyLevel (level);
        processor.setSavedToyLevel (level);
    };

    // v2.9：挂 vblank 帧时钟。首个 vblank 到来时才切换到外部时钟，
    //   在此之前（peer 尚未创建）仍由 Hub 内部 Timer 驱动，不会出现空窗。
    // v2.9.1：兜底 Timer 在外部时钟接管后启用（vblank 被 GL 持锁吞掉时补帧）。
    framePacingFallback = std::make_unique<FramePacingFallbackTimer> (*this);
    vblankAttachment = std::make_unique<juce::VBlankAttachment> (this, [this] (double ts)
    {
        onDisplayVBlank (ts);
    });

    // ------------------------------------------------------
    // 插件宿主（VST3 / AU / AAX / LV2）模式下的一次性差异化配置
    //   · 隐藏底部 Toolbar 中的"Source"下拉（宿主直接提供音频）
    //   · 不绘制自画伪标题栏 / 右上三按钮 / 窗口拖拽（由宿主窗口边框负责）
    //   · 不启用"默认置顶"行为（对宿主无意义，且多数宿主会忽略该调用）
    //   · 关闭 chromeHiddenOverlay（插件下永远不会进入 Hide 态的浮层）
    // 注：paint/resized/mouseXxx 中会再次基于 isPluginHost 做绕行，
    //     此处只是一次性的初始状态设置。
    // ------------------------------------------------------
    if (isPluginHost)
    {
        if (workspace != nullptr)
        {
            workspace->setAudioSourceUiVisible (false);
            // 布局预设下拉在插件模式下同样隐藏：
            //   切换预设会改顶层窗口尺寸 / 位置（横向铺满屏幕等），和宿主窗口会打架；
            //   插件下始终使用默认预设即可，无需用户选择。
            workspace->setLayoutPresetUiVisible (false);

            // 但 Save/Load 两个按钮仍然保留 —— 用户依然需要在 DAW 里导入/导出
            //   预设文件（与 Standalone Save 出的 .settings 互通）。按钮独立贴在
            //   Grid 左侧显示。
            workspace->setSaveLoadUiVisible (true);
            workspace->setWorkshopUiVisible (false);

            // 插件模式下不提供模块弹出功能（无法创建独立顶层窗口）
            workspace->setPopOutEnabled (false);
        }

        // 插件模式下 Save/Load 不经过 Standalone App，直接由 Editor 就地处理：
        //   · Save：把 Processor::getStateInformation 的数据包装成与 Standalone
        //     完全兼容的 .settings 文件（<PROPERTIES> 外壳 + base64 编码的
        //     filterState 条目），Standalone 下一次打开该文件也能正常恢复。
        //   · Load：容错读取三种格式
        //       a) Standalone .settings —— 解析 <PROPERTIES> 里 filterState 条目，
        //          base64 解码 + copyXmlToBinary 反序列化为 MemoryBlock，再喂给
        //          Processor::setStateInformation；
        //       b) 裸 PBEQ_State XML（Processor state 原生 XML 形态）；
        //       c) 裸 PBEQ_Layout XML（仅布局，不含其它）—— 直接灌给 workspace。
        //     成功后调用 workspace->loadLayoutFromXml 热重载，无需重启宿主。
        //
        //   注：插件模式下"主题/窗口尺寸/音频源"等 runtime 状态由 DAW 或 Editor 自身
        //   管理，Load 过来的 .settings 里的那些 key 在这里被有意忽略；我们只抽取
        //   和 Processor state 相关的部分 —— 这与"预设 = 模块布局"的用户心智一致。
        onSaveSettingsRequested = [this](juce::File dest)
        {
            if (dest == juce::File{}) return;
            saveStateAsSettingsFile (dest);
        };
        onLoadSettingsRequested = [this](juce::File src)
        {
            if (src == juce::File{} || ! src.existsAsFile()) return;
            loadStateFromSettingsFile (src);
        };

        // 插件模式下不画伪标题栏 / chrome 浮层
        chromeHiddenOverlay.reset();

        // 插件下不主动置顶（让宿主完全掌控窗口行为）
        alwaysOnTopActive             = false;
        initialAlwaysOnTopApplied     = true; // 抑制 visibilityChanged 里的首次推送

        // 触发一次重排：workspace 在插件模式下从 y=0 起铺满整个 Editor
        resized();
    }

#ifdef Y2KMETER_MILKDROP_ONLY
    // ==================================================================
    // Milkdrop-only 插件变体：整个窗口 = 单个满屏 Milkdrop 模块。
    //   · 隐藏底部 toolbar / 标题栏 / 主题 / 布局预设 / Save-Load / Source。
    //   · 锁定布局（禁拖拽/缩放/右键添加菜单）。
    //   · 添加一个裸模式 Milkdrop 模块铺满 canvas（无卡片外壳）。
    // ==================================================================
    if (workspace != nullptr)
    {
        workspace->setMinimalMode (true);
        workspace->setAvailableModuleTypes ({ ModuleType::milkdrop });
        workspace->setLayoutLocked (true);
        workspace->setAudioSourceUiVisible (false);
        workspace->setLayoutPresetUiVisible (false);
        workspace->setSaveLoadUiVisible (false);
        workspace->setWorkshopUiVisible (false);
        workspace->setPopOutEnabled (false);
        workspace->onLoadPresetRequested = nullptr;
        workspace->onSavePresetRequested = nullptr;
        onLoadSettingsRequested          = nullptr;
        onSaveSettingsRequested          = nullptr;

        const auto canvas = workspace->getCanvasArea();
        auto milk = createModule (ModuleType::milkdrop);
        if (milk != nullptr)
        {
            if (auto* md = dynamic_cast<MilkdropModule*> (milk.get()))
                md->setBareMode (true);
            milk->setBounds (canvas.getX(), canvas.getY(),
                             canvas.getWidth(), canvas.getHeight());
            workspace->addModule (std::move (milk), false);
        }
    }

    // Milkdrop-only：无标题栏，workspace 铺满整个 Editor
    resized();
#endif

    // ==================================================================
    // 宿主自动化参数恢复 + 双向同步（milkdrop-only 与完整版插件共用）。
    //   仅插件宿主形态（VST3/AU）执行：Standalone 无宿主参数，auto 状态由
    //   布局 XML 恢复、visual/wave 由 host state 顶层属性恢复，无需走 APVTS。
    // ==================================================================
    if (isPluginHost)
    {
        // 1) 先从宿主恢复的参数应用到模块：auto 状态是模块级状态，仅通过 APVTS
        //    参数（md_auto_*）持久化，必须在此先行恢复；否则下方 push 会用模块
        //    默认状态覆盖宿主恢复值，导致"关闭界面重开后 auto 回归默认"。
        {
            MilkdropModule* md = nullptr;
            if (workspace != nullptr)
                for (int i = 0; i < workspace->getNumModules(); ++i)
                    if (auto* m = dynamic_cast<MilkdropModule*> (workspace->getModule (i)))
                    { md = m; break; }

            if (md != nullptr)
            {
                auto& apvts = processor.getApvts();
                md->setAutoModeEnabled (apvts.getRawParameterValue (MilkdropParams::kAutoMode)->load() >= 0.5f);
                const bool beatParam = apvts.getRawParameterValue (MilkdropParams::kAutoBeatMode)->load() >= 0.5f;
                auto trigMode = clampMilkdropAutoTriggerMode (
                    juce::roundToInt (apvts.getRawParameterValue (MilkdropParams::kAutoTriggerMode)->load()));
                // 兼容老工程（无 md_auto_trigger 参数，默认 1=kBeat 但 md_auto_beat_mode=false）
                if (trigMode == MilkdropAutoTriggerMode::kBeat && ! beatParam)
                    trigMode = MilkdropAutoTriggerMode::kTime;
                md->setAutoTriggerMode (trigMode, false);
                md->setAutoBeats (juce::roundToInt (apvts.getRawParameterValue (MilkdropParams::kAutoBeats)->load()));
                md->setAutoDropSensitivity (apvts.getRawParameterValue (MilkdropParams::kAutoDropSens)->load());
                md->setAutoKickCount (juce::roundToInt (apvts.getRawParameterValue (MilkdropParams::kAutoKickCount)->load()));
                md->setAutoSongGapSeconds (apvts.getRawParameterValue (MilkdropParams::kAutoSongGap)->load());
                md->setAutoSequential (apvts.getRawParameterValue (MilkdropParams::kAutoSequential)->load() >= 0.5f, false);
                md->setAutoPauseOnSilence (apvts.getRawParameterValue (MilkdropParams::kAutoPauseOnSilence)->load() >= 0.5f, false);
                // applyAutoInterval 内部会触发一次 push 回写参数，放最后确保此时
                // 全部 auto 字段均已恢复，push 回写的是完整状态。
                md->applyAutoInterval (apvts.getRawParameterValue (MilkdropParams::kAutoInterval)->load());
            }

            // 预设索引恢复：直接入队跳转，Editor GL 上下文就绪后消费。
            const int presetIndex = juce::roundToInt (processor.getApvts()
                .getRawParameterValue (MilkdropParams::kPresetIndex)->load());
            if (presetIndex >= 0)
                RequestMilkdropPresetJump (presetIndex);
        }

        // 2) 再把当前状态同步到宿主参数（visual/wave 从 Processor 恢复，auto 已从
        //    参数恢复），避免 timer 首次 pull 用默认参数覆盖已恢复状态。
        pushMilkdropAutomationParams();

        // 3) 注册宿主参数监听器：宿主 automation / MIDI CC 改参数时，APVTS 可能
        //    在音频线程回调 parameterChanged；HostParamListener 内部用 AsyncUpdater
        //    转到消息线程高频应用视觉/wave 状态，消除 10Hz pull 采样造成的"阶梯式"
        //    变化。auto/preset 仍由 10Hz pull 兜底（离散操作，无需高频）。
        hostParamListener_ = std::make_unique<HostParamListener> (*this);
        {
            auto& apvts = processor.getApvts();
            for (auto* p : processor.getParameters())
                if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (p))
                    apvts.addParameterListener (withId->getParameterID(), hostParamListener_.get());
        }
    }

    // ==================================================================
    // GPU 合成层挂载（Standalone + VST3 共用此入口）
    //
    //   · attachTo(*this) 之后，本 Editor 及其所有子组件（workspace、各
    //     ModulePanel、chromeHiddenOverlay）的 paint() 命令都会被 JUCE 翻译
    //     成 OpenGL 批次在 GPU 上执行。软光栅路径（CoreGraphicsContext::
    //     fillCGRect / drawGlyphs / fillPath / strokePath）彻底绕开，主线程
    //     只剩 draw 命令组装与提交，CPU 负载大幅下降。
    //
    //   · setContinuousRepainting(false)：**关键**。默认为 true 时，GL 上下文
    //     会按屏幕刷新率不停重绘，等于强制 60~120Hz，不受我们 FrameDispatcher
    //     的 adaptiveDispatchHz 控制。设为 false 后只在子组件调用 repaint()
    //     时才触发一次 GL 重绘，和现有的节流/脏区策略完美配合。
    //
    //   · setComponentPaintingEnabled(true) 是默认值，显式写出来只是强调
    //     "让 GL 上下文负责普通 JUCE 组件的 paint"，不是手动 glDraw。
    //
    //   · 插件宿主（VST3/AU）场景：
    //       - macOS：JUCE 为 Editor 顶层 NSView 创建一个 NSOpenGLContext 子层，
    //         宿主窗口其余部分不受影响。ProTools/Logic/Cubase/Live 等主流 DAW 均支持。
    //       - Windows：JUCE 为 HWND 创建一个子 GL 子窗口，同理。
    //     极少数老版 ProTools/AU-Hosts 对子 GL 上下文兼容性差；若将来发现某宿主
    //     花屏/黑屏，可在此处加 isPluginHost 保护把插件模式下回退到软光栅。
    //     当前按"两种模式都走 GPU"的需求开启。
    //
    //   · 析构顺序：openGLContext 声明在 Editor 类末尾 → 成员反向析构会最先析构
    //     GL 上下文（JUCE 会自动 detach），但为了防止 GL 资源释放时 child
    //     components 已被部分销毁的 UB，~Editor 起始处仍显式 detach() 一次兜底。
    //
    //   · **macOS 专项关闭**（2026-05 性能修复）：
    //       Apple 从 10.14 起把 OpenGL 标记为 Deprecated，legacy NSOpenGLContext 在
    //       Apple Silicon / 新版 Intel GPU 上走的是 Metal 兼容转译层；每次 CPU 端
    //       修改 juce::Image（Spectrogram 的 imageBuf、Oscilloscope 的 staticLayer/
    //       dynamicLayer、Editor 的 desktopCacheImage 等）都会触发"纹理失效 →
    //       整张重新 upload"的隐式同步，多个 SpectrogramModule / SpectrumModule /
    //       WaveformModule / OscilloscopeModule 叠加时会线性放大到几十 MB/帧的
    //       带宽，导致明显卡顿。macOS 下 CoreGraphics 本身已有 Metal 后端加速，
    //       直接走软光栅路径反而更快。
    //     Windows 侧 WGL + 硬件驱动对小批次 draw / 纹理部分更新优化成熟，保持开启。
    // ==================================================================
    //
    // ==================================================================
// ✅ v2.2.1 恢复 Editor 级 OpenGL 上下文 —— 核心目的：解决 Z-order 遮盖
    //
    //   Editor 级 GL (setComponentPaintingEnabled=true, attachTo(*this))
    //   使主窗口进入 GPU 合成管线，所有子组件（包括 Milkdrop GLView）的 paint
    //   输出通过 Editor 的 CachedImage FBO 在 GPU 侧统一合成 → 单次 SwapBuffers
    //   输出到屏幕。不存在"GL 原生 HWND 覆盖 GDI 内容"的 Z-order 冲突。
    //
    //   嵌套 GL 上下文说明：
    //     Editor GL + Milkdrop GLView GL (componentPaintingEnabled=false)
    //     两个 GL context 在同一窗口中共存。JUCE 官方不建议嵌套，但在
    //     Release 模式下 (NDEBUG) jassertfalse 编译为 no-op。实测 NVIDIA 驱动
    //     (nvoglv64.dll) 下嵌套 GL 工作正常—v2.1.9 (d39397e) 已验证 30fps 无遮盖。
    //     AMD (atidxx64.dll) 可能有兼容问题，但当前用户为 NVIDIA 环境。
    //
    //   macOS（v2.9.7 GPU 化）：重新启用 Editor GL。
    //     历史背景：2026-05 曾因"各模块每帧修改 juce::Image → NSOpenGLContext
    //     整图纹理重传"的瓶颈主动关闭 mac Editor GL（见 git 历史）。但 v2.9.4
    //     的 GlDirectModule 直渲染框架已不再走 Image 上传（直接 VBO 直画），
    //     该瓶颈不复存在，因此恢复启用，让 mac 也享受：
    //       ① GlDirectModuleBase 模块（Spectrum/Oscilloscope/Spectrogram/
    //          Waveform/Phase/S3D 等）的 GPU 直渲染；
    //       ② JUCE 组件树的 CPE 纹理合成（替代 CoreGraphics 软光栅）。
    //     注意：macOS 上 Milkdrop 嵌入态仍由 GLView 自己的 OpenGL 上下文渲染
    //     （见 MilkdropModule::UpdateOpenGLAttachment 的 JUCE_MAC 分支），
    //     Editor 侧不创建第二个 projectM 实例（newOpenGLContextCreated 的
    //     JUCE_MAC 分支提前返回），两者通过嵌套 NSView 共存。
    // ==================================================================
#if JUCE_MAC
    // projectM 4 的 GLSL shader 需要 OpenGL Core Profile 3.2+。
    // 不设置时 macOS 默认给 Legacy Profile（NSOpenGLProfileVersionLegacy），
    // projectM 在 Editor 上下文中 shader 编译失败、画面全黑（与 v2.5.3
    // Milkdrop GLView 的根因四相同）。仅 macOS 强制：Windows 强制 Core
    // Profile 会导致部分预设 shader 编译失败（历史实测），保持默认。
    openGLContext.setOpenGLVersionRequired (juce::OpenGLContext::openGL3_2);
#endif
    openGLContext.setRenderer(this);
    openGLContext.setContinuousRepainting(false);
    openGLContext.setComponentPaintingEnabled(true);
#if JUCE_MAC
    // mac 性能：repaint() 不再立即唤醒 GL 线程，而是合并到下一个显示器刷新
    //   （CVDisplayLink）再出帧 —— 各模块 / 计时器相位不同的 repaint 在同一刷新
    //   周期内只画一帧，GL 帧率与屏幕刷新率对齐（此前约 90~100 帧/秒 @60Hz）。
    //   JUCE 补丁，见 OpenGLContext::setComponentRepaintsPacedToDisplay。
    openGLContext.setComponentRepaintsPacedToDisplay(true);
#else
    // Win/非 macOS 性能（JUCE 补丁 0010）：仅在外部 VBlank 帧时钟接管期间合并组件 repaint
    //   与 RequestGlFrame（并在 performFrameDispatch 末尾统一 flushPacedRepaint）；
    //   启动尚未进入外部时钟或看门狗回退内部 Timer 时保持关闭，避免任何帧被延迟或丢失。
    openGLContext.setExternalFramePacing (processor.getAnalyserHub().isUsingExternalFrameClock());
#endif

    // 诊断：attachTo 是"整个窗口进入 GL 合成"的开关，某些驱动在这一步就会
    //   卡住或抛异常。前后各留一行，卡在这里时日志能立刻看出来。
   #if JUCE_WINDOWS
    openGLContext.setTransparentCompositionEnabled (! isPluginHost && PinkXP::isOsWindowTransparentBackdrop());
    const bool attachGlNow = true;
   #else
    const bool attachGlNow = isPluginHost || ! PinkXP::isOsWindowTransparentBackdrop();
   #endif
    if (attachGlNow)
    {
        Y2K_DIAGC ("GL", juce::String ("openGLContext.attachTo begin | bounds=")
                              + juce::String (getWidth()) + "x"
                              + juce::String (getHeight()) + " displayScale="
                              + juce::String ((double) openGLContext.getRenderingScale(), 2));
        {
            Y2K_DIAG_SLOW ("GL", "openGLContext.attachTo", 500.0);
            openGLContext.attachTo(*this);
        }
        Y2K_DIAGC ("GL", juce::String ("openGLContext.attachTo done | isAttached=")
                              + (openGLContext.isAttached() ? "1" : "0"));
        y2k::diag::setGlAttached (openGLContext.isAttached());
        if (toyDirector != nullptr)
            toyDirector->setGlToyHostActive (openGLContext.isAttached());
    }
    else
    {
        Y2K_DIAGC ("GL", "openGLContext.attachTo skipped (BackdropMode::transparent)");
        y2k::diag::setGlAttached (false);
        if (toyDirector != nullptr)
            toyDirector->setGlToyHostActive (false);
    }

    syncEditorChromeAlpha();
   #if JUCE_WINDOWS
    syncTransparentGapPollerState();
   #endif

    // 悬停提示窗口：以 Editor 为宿主（随 GL 合成绘制；插件宿主内不开原生窗口）
    tooltipWindow = std::make_unique<Y2KTooltipWindow> (this);

    // ==================================================================
    // v3.7：5 秒首启场景 4 选 1 向导 + 四赛道引导覆盖层 —— 按需创建/销毁
    //   · 独立版由 Y2KStandaloneApp 在窗口可见与启动恢复落地后调用
    //     startFirstRunOnboardingIfNeeded()，避免构造期未上屏时弹窗或干扰无头探测。
    //   · 引导不活动时 Editor 子组件列表中完全不存在覆盖层，零事件路由干扰。
    // ==================================================================
    // P01：安全恢复插件（VST3/AU）遥测 —— 绝不在 AudioProcessor 构造期（DAW 扫描）触发，
    //   仅当用户实际打开插件界面时按 .telemetry 的 lastPluginPingUtcDay 每日最多上报 1 次；
    //   UI 线程仅拍轻量快照，SystemStats/JSON/WinHTTP 异步 POST 与 2xx 后落盘全部在后台完成。
    if (isPluginHost)
    {
        auto& tc = y2k::network::TelemetryClient::GetInstance();
        tc.LoadFromRegistry();
        if (tc.IsEnabled())
        {
            auto telemetryProps = y2k::network::TelemetryClient::OpenTelemetryPropertiesFile();
            pluginTelemetrySession_ = std::make_unique<y2k::network::PluginTelemetrySession>();
            if (! pluginTelemetrySession_->startIfDue (
                    telemetryProps.get(), y2k::network::channels::kWebPlugin))
            {
                pluginTelemetrySession_.reset();
            }
        }
    }
}

Y2KmeterAudioProcessorEditor::~Y2KmeterAudioProcessorEditor()
{
    // 进入析构：后续宿主/JUCE 对 Editor 的任何 resize（包括 FL Studio 关闭
    //   嵌入子窗口时塞给我们的 ~175×85 极小中间态）都不应被 resized() 回写到
    //   Processor.savedEditorSize，否则下次打开窗口会恢复成异常小尺寸。
    editorBeingDestructed.store (true, std::memory_order_release);
   #if JUCE_WINDOWS
    // 兜底：若退出前尚未释放 Stick AppBar，在 Editor 析构最前端用缓存 HWND 释放系统工作区并还原桌面图标。
    releaseStickAppBarForApplicationExit (false);
   #endif
    gLivePluginEditors.erase (std::remove (gLivePluginEditors.begin(), gLivePluginEditors.end(), this),
                              gLivePluginEditors.end());
    if (gLivePluginEditors.empty())
        RecorderModule::setGlobalExportMvHandler (nullptr);
    if (! isPluginHost && gActivePluginEditors.load (std::memory_order_acquire) <= 1)
        WinampModule::setExternalAudioActiveProbe (nullptr);

    // P01：最先取消并安全回收插件异步遥测会话（2xx 落盘已在工作线程收口，零重复读盘、零残留线程）
    if (pluginTelemetrySession_ != nullptr)
    {
        pluginTelemetrySession_->cancelAndJoin();
        pluginTelemetrySession_.reset();
    }

    // 停掉并回收 Milkdrop 后台预设扫描线程（先置 shutdown 再获锁 join，确保之后任何线程都无法重启）
    milkdrop_scan_shutdown_.store (true, std::memory_order_release);
    stopMilkdropPresetScanThread();

    // 悬停提示窗口、场景引导窗口、老用户邀评条与 Steam Workshop 浮窗最先拆：避免析构中途回调到悬垂 Editor。
    onboardingChooser_.reset();
    dismissTutorialOverlay();
    hideSteamReviewBanner();
    steamResidentHandoffDialog_.reset();
    obsGuideDialog_.reset();
    shareCardDialog_.reset();
    shortCodeInputDialog_.reset();
    exportVideoDialog_.reset();
    {
        workshopCapturePending_.store (false, std::memory_order_release);
        std::lock_guard<std::mutex> lk (workshopCaptureMutex_);
        workshopCaptureCallback_ = nullptr;
    }
    {
        shareCardCaptureGen_.fetch_add (1, std::memory_order_acq_rel);
        shareCardCapturePending_.store (false, std::memory_order_release);
        std::lock_guard<std::mutex> lk (shareCardCaptureMutex_);
        shareCardCaptureCallback_ = nullptr;
    }
    workshopWindow_.reset();
    y2k::workshop_web::releaseClientLifecycle();
    tooltipWindow.reset();

    y2k::diag::setThreadTag ("UI");
    y2k::diag::setPhase ("Editor::~ctor");
    Y2K_DIAGC ("GL", "Editor destructor begin");

    // 析构期间关闭心跳判定：仅当最后一个存活 Editor 销毁时才停掉进程级诊断通道，
    // 防止 DAW 多实例关闭 B 窗口时误停 A 窗口的诊断看门狗。
    if (gActivePluginEditors.load (std::memory_order_acquire) <= 1)
    {
        y2k::diag::setChannelActive (y2k::diag::Channel::GlFrame, false);
        y2k::diag::setChannelActive (y2k::diag::Channel::UiMessage, false);
    }

    // 解绑顶层窗口级 Ctrl+Z 快捷键监听，避免析构后悬垂回调
    if (auto* host = topLevelUndoKeyHost_.getComponent())
        host->removeKeyListener (&topLevelUndoKeyListener_);
    topLevelUndoKeyHost_ = nullptr;

    // 停止可能正在进行的拖出无缝续拖定时器，避免析构中途访问浮窗
    stopFloatingDragContinuation (false);

    // 尽早解绑全局/全子树交互监听与主窗口 Z 序子类化守卫，避免析构清理期间回调到悬垂状态
    if (globalMouseHookActive_)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&uiInteractionListener_);
        globalMouseHookActive_ = false;
    }
    removeKeyListener (&uiKeyInteractionListener_);
    removeMouseListener (&uiInteractionListener_);
    if (alwaysAboveMainGuard_ != nullptr)
        alwaysAboveMainGuard_->detach();

    // -3) 先把所有浮动窗口里的模块 dock 回 workspace，并在停靠前后各存一次布局。
    //   关键：dock 前先清零 onLayoutChanged，防止 dockModule → notifyLayoutChanged
    //   把 pending 标志留在 workspace 析构函数里调用 onLayoutChanged → saveLayoutTree
    //   时因为 children 状态不一致而崩溃。
    if (workspace != nullptr)
    {
        // 先同步所有浮动窗口真实屏幕 bounds，再保存脱离态布局。
        //   v2.8.5：按当前活动槽写回 —— 若退出时仍处于 stick 态，这里写的是
        //   stick 槽，非 stick 布局保持原样（下次启动恢复 stick 后点 X 能回去）。
        syncFloatingWindowStatesToWorkspace();
        workspace->flushPendingLayoutChange();
        persistCurrentLayoutToProcessor();
        // 清零回调，后续 dock 操作不再触发保存
        workspace->onLayoutChanged = nullptr;
    }

    for (auto& wnd : floatingWindows_)
    {
        if (wnd != nullptr)
        {
            wnd->cancelAsyncUpdates();
            wnd->detachGlContext (false, true);
            ModulePanel* contentToDelete = nullptr;
            if (auto* content = wnd->getHostedModule())
            {
                const auto savedBounds = wnd->getSavedBounds();
                content->setFloating (false);
                wnd->detachHostedModule();
                if (content->requiresAlwaysFloating() || workspace == nullptr)
                    contentToDelete = content;
                else
                    workspace->dockModule(*content, savedBounds);
            }
            // Must destroy FloatingModuleWindow BEFORE deleting content so
            // ~FloatingModuleWindow() / DestroyWindow callbacks never touch a freed ModulePanel.
            wnd.reset();
            delete contentToDelete;
        }
    }
    floatingWindows_.clear();

    // ★ 析构安全：dock 完成后重置 Milkdrop 浮动计数器（防止 renderOpenGL 在析构中途访问已释放的 FBO）
    floating_milkdrop_count_ = 0;

    // 这里不能再保存 dock 后的临时布局：关闭前已经保存了包含 floating=true 的真实布局，
    // 析构阶段 dock 只是为了安全释放窗口资源，若再次写回会把脱离态存档覆盖成嵌入态。

    // P4：先解绑 Processor → Editor 的 flush 钩子，避免析构阶段里
    //   宿主线程调 getStateInformation 触发回调到已部分销毁的 this。
    processor.setFlushPendingUiStateBeforeSave ({});

    // 注销宿主参数监听器，避免 Editor 析构后 APVTS 再回调到悬垂的 this。
    if (hostParamListener_ != nullptr)
    {
        auto& apvts = processor.getApvts();
        for (auto* p : processor.getParameters())
            if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (p))
                apvts.removeParameterListener (withId->getParameterID(), hostParamListener_.get());
        hostParamListener_.reset();
    }

    // -1) Editor 级 GL 上下文 detach：最先解除 GPU 绑定，确保 workspace 等子组件
    //      析构时 GL 资源（Texture/VBO/FBO）已经在上下文解除后安全释放。
    Y2K_DIAGC ("GL", "openGLContext.detach begin");
    {
        Y2K_DIAG_SLOW ("GL", "openGLContext.detach", 500.0);
        openGLContext.detach();
    }
    if (gActivePluginEditors.load (std::memory_order_acquire) <= 1)
        y2k::diag::setGlAttached (false);
    Y2K_DIAGC ("GL", "openGLContext.detach done");

    // GL 线程已完全退出：再次回收扫描线程，消除析构竞态窗口
    stopMilkdropPresetScanThread();

    // 0) 先停掉 Editor 自身的 timer，避免 workspace.reset() 中途被调
    stopTimer();
    resetTransparentGapPassThrough();
    autoResizeSettleTimer_.stopTimer();
    if (explicitInteractiveResizeActive_ || autoInteractiveResizeActive_)
    {
        explicitInteractiveResizeActive_ = false;
        autoInteractiveResizeActive_     = false;
        PinkXP::endInteractiveWindowResize();
    }

    // v2.9：先拆掉 vblank 帧时钟与兜底 Timer，避免之后的析构过程中仍有分发
    vblankAttachment.reset();
    framePacingFallback.reset();

    // 兜底：若曾为 VirtuPet 临时保活 Loudness + Spectrum + Phase 及 SMTC，析构前配平 release。
    virtuPetMediaSub_.reset();
    if (virtuPetSignalRetained)
    {
        processor.getAnalyserHub().release (AnalyserHub::Kind::Loudness);
        processor.getAnalyserHub().release (AnalyserHub::Kind::Spectrum);
        processor.getAnalyserHub().release (AnalyserHub::Kind::Phase);
        virtuPetSignalRetained = false;
    }

    // 取消订阅帧分发（在 stopFrameDispatcher 之前取消，更严谨）
    if (fpsListener != nullptr)
    {
        processor.getAnalyserHub().removeFrameListener (fpsListener.get());
    }

    // Phase F：停掉 FrameDispatcher，避免 workspace/模块离场后
    //   还有 UI Timer 回调到已析构的 FrameListener。
    processor.getAnalyserHub().stopFrameDispatcher();

    // Critical lifetime order: ToyDirector holds raw references to (*this, *workspace) and registers
    // a mouse listener on Editor — tear it down BEFORE workspace.reset()!
    if (workspace != nullptr)
        workspace->setToyDirector (nullptr);
    toyDirector.reset();

    PinkXP::markChromaChromeOnlyArea (*this, {});
    if (chromaRevealSubToken != 0)
    {
        PinkXP::unsubscribeChromaRevealChanged (chromaRevealSubToken);
        chromaRevealSubToken = 0;
    }

    if (opacitySubToken != 0)
    {
        PinkXP::unsubscribeTransparentOpacityChanged (opacitySubToken);
        opacitySubToken = 0;
    }

    if (wallpaperOptionsSubToken_ != 0)
    {
        PinkXP::unsubscribeWallpaperOptionsChanged (wallpaperOptionsSubToken_);
        wallpaperOptionsSubToken_ = 0;
    }

    if (wallpaperModeActive_)
    {
        wallpaperModeActive_ = false;
        PinkXP::setWallpaperRuntimeActive (false);
    }

    if (themeSubToken != 0)
    {
        PinkXP::unsubscribeThemeChanged(themeSubToken);
        themeSubToken = 0;
    }

    if (languageSubToken != 0)
    {
        y2k::i18n::unsubscribe (languageSubToken);
        languageSubToken = 0;
    }

    // 1) 释放 workspace（内部会停止所有 Timer、清空子组件）
    //    必须在清理 LookAndFeel / Typeface 之前完成
    workspace.reset();

    // Editor 销毁后关闭分析，避免后台继续进行无意义计算
    processor.setAnalysisActive(false);

    // 2) 解绑本实例的 LookAndFeel 与 Typeface 引用
    setLookAndFeel (nullptr);
    customTypeface = nullptr;

    // 3) 仅当最后一个存活的 Editor 实例销毁时，才释放进程级共享的 PinkXP 字体缓存、
    //    绿幕悬停轮询器、桌面纹理缓存与全局 LookAndFeel / JUCE Typeface 缓存（L0-02D / L4-07）：
    //    · 多实例（如同一 DAW 内开两个 Y2Kmeter 窗口，其一处于透明背景/自定义主题）关闭 Editor B 时，
    //      绝不能清空仍在运行的 Editor A 依赖的全局字体、桌面纹理或 ChromaHoverTracker；
    //    · 最后一个 Editor 关闭时仍全量主动释放（此时 loader lock 未持有、audio 回调已停），
    //      杜绝 Windows VST3 DLL 卸载期在 atexit / loader lock 内析构 Direct2D / DirectWrite /
    //      D3D11 全局资源导致宿主死锁。
    const int prevEditors = gActivePluginEditors.fetch_sub (1, std::memory_order_acq_rel);
    if (prevEditors <= 1)
    {
        if (prevEditors < 1)
            gActivePluginEditors.store (0, std::memory_order_release);

        y2k::ui::PinkXPAlertDialog::closeAll();
        y2k::ui::UpdateDialog::CloseAll();

        PinkXP::initCustomTypeface (nullptr);
        PinkXP::releaseTypefaceCache();
        PinkXP::releaseChromaHoverTracker();
        PinkXP::invalidateDesktopTextureCache();

        getPinkXPLookAndFeel().setDefaultSansSerifTypeface (nullptr);
        juce::LookAndFeel::getDefaultLookAndFeel().setDefaultSansSerifTypeface (nullptr);

        juce::ImageCache::releaseUnusedImages();
        juce::Typeface::clearTypefaceCache();
    }

    // 5) 实例成员 customTypeface / logoImage 会在随后自动析构，
    //    此时已没有任何 LookAndFeel / Font / Image 引用 BinaryData，安全
}

// ----------------------------------------------------------
// 初始化
// ----------------------------------------------------------
void Y2KmeterAudioProcessorEditor::initLookAndFeel()
{
    // 把字体注入全局 PinkXP，供所有模块使用（绝不在构造中途用空指针清空已有有效字体，保护多实例）
    if (customTypeface != nullptr)
        PinkXP::initCustomTypeface(customTypeface);
    setLookAndFeel(&getPinkXPLookAndFeel());
}

void Y2KmeterAudioProcessorEditor::initWorkspace()
{
    // 已合并到构造器 + loadInitialModules()。保留空实现以兼容旧声明（若 header 仍声明）
    loadInitialModules();
}

void Y2KmeterAudioProcessorEditor::loadInitialModules()
{
    const juce::ScopedValueSetter<bool> initGuard (initialLayoutLoadActive_, true);
    // 1) 优先恢复已保存布局
    //    v2.8.5：若上次退出时处于 stick 驻留态，装载对应的一侧槽（T/B），
    //    让窗口上屏时显示的就是用户上次看到的条状布局；AppBar 驻留本身
    //    要等 HWND 就绪，由 timerCallback → restoreSavedStickSession() 补做。
    juce::String savedXml;
#if JUCE_WINDOWS
    if (pendingStickRestore)
    {
        savedXml = processor.getSavedLayoutXml (
            Y2KmeterAudioProcessor::layoutSlotForStickEdge (pendingStickEdge));

        if (savedXml.isEmpty())
        {
            // stick 槽缺失（存档不完整）：放弃本次自动驻留，退回普通布局。
            //   否则布局槽映射会把普通布局写进 stick 槽，还会 dock 一个不匹配
            //   的条状窗口。
            pendingStickRestore = false;
            processor.setSavedStickSession (false, pendingStickEdge);
            savedXml = processor.getSavedLayoutXml (Y2KmeterAudioProcessor::LayoutSlot::normal);
        }
    }
    else
#endif
    {
        savedXml = processor.getSavedLayoutXml();
    }

    // 1.5) 先恢复脱离态模块记录（独立存档，不隶属于任何布局槽）。
    //   必须在 applyLayoutPreset / 任何 persist 之前装载：否则启动阶段写盘会把
    //   Processor 里已有的浮动记录覆盖成空。
    //   这里只填充 workspace 的记录，不创建窗口 —— 创建窗口依赖
    //   onModulePopOutRequested，此时 callback 还没接上。
    workspace->loadFloatingModulesFromXml (processor.getSavedFloatingModulesXml());

    bool layoutLoaded = false;
    if (savedXml.isNotEmpty())
        layoutLoaded = workspace->loadLayoutFromXml(savedXml);

    if (! layoutLoaded)
    {
        // 2) 首次打开（无已保存布局）的默认预设：
        //    · Standalone 模式：Horizontal Bar(T)——保留老用户习惯（横向铺满屏幕顶部）；
        //    · 插件模式（VST3 / AU 等）：Default 预设——宿主 DAW 的子窗口不适合让
        //      Y2Kmeter 主动去改顶层窗口尺寸/位置（horizontalFull 会尝试把窗口拉到
        //      屏幕宽度并移到屏幕左上，和宿主嵌入布局冲突），因此首次使用"默认瀑布
        //      布局 + 默认 960×640 窗口"更安全、体验更一致。
        //    注意：仅变更首次默认入口，不影响预设列表里的 Default / Horizontal Bar 选项。
        const auto firstRunPreset = isPluginHost
                                        ? ModuleWorkspace::LayoutPreset::defaultGrid
                                        : ModuleWorkspace::LayoutPreset::horizontalFull;
        applyLayoutPreset ((int) firstRunPreset);
    }
    // 浮动窗口由构造流程后半段的 restoreFloatingWindowsFromWorkspace() 统一创建
    //   （那时 onModulePopOutRequested 已就绪）。
}

// ----------------------------------------------------------
// v3.7：5 秒首启场景 4 选 1 向导 + 四赛道定制新手引导（仅 Standalone）
//   · startFirstRunOnboardingIfNeeded() —— 首次启动未完成时弹出 4 选 1 场景窗口
//   · openOnboardingWizard()            —— 随时从「预设 / 托盘」重新唤起 4 选 1
//   · applyOnboardingScenarioAndStartGuide(scenario)
//                                       —— 按所选赛道切换开局预设并启动定制 3 步引导
//   · showOnboardingStep / advanceOnboardingStep / handleOnboardingAction
//   · checkOnboardingProgress()         —— 10Hz 轮询：动态追踪与自动推进
// ----------------------------------------------------------

bool Y2KmeterAudioProcessorEditor::isOnboardingActive() const noexcept
{
    return (onboardingChooser_ != nullptr)
        || (tutorialOverlay != nullptr && tutorialOverlay->isStepActive());
}

void Y2KmeterAudioProcessorEditor::startFirstRunOnboardingIfNeeded()
{
    if (isPluginHost || editorBeingDestructed || processor.isTutorialCompleted())
        return;
    openOnboardingWizard();
}

void Y2KmeterAudioProcessorEditor::openOnboardingWizard()
{
    if (isPluginHost || editorBeingDestructed || workspace == nullptr)
        return;

    // 切回选择窗口前先收起既有聚光灯与临时面板
    dismissTutorialOverlay();
    workspace->closePaletteForOnboarding();
    ModulePanel::closeOpenControlDrawers (nullptr, {});

    if (onboardingChooser_ != nullptr)
    {
        onboardingChooser_->toFront (true);
        return;
    }

    auto anchorBounds = getScreenBounds();
    if (auto* top = getTopLevelComponent())
        if (! top->getScreenBounds().isEmpty())
            anchorBounds = top->getScreenBounds();

    const bool hasWorkshop = y2k::steam::workshop::anyWorkshopBackendLinked();
    const bool showAutostart = (bool) onAutostartPreferenceChanged;
    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
    auto dlgToken = std::make_shared<juce::Component::SafePointer<y2k::onboarding::OnboardingChooserDialog>>();

    onboardingChooser_ = std::make_unique<y2k::onboarding::OnboardingChooserDialog> (
        anchorBounds,
        hasWorkshop,
        [safeEd, dlgToken] (y2k::onboarding::Scenario picked)
        {
            juce::MessageManager::callAsync ([safeEd, dlgToken, picked]()
            {
                if (auto* ed = safeEd.getComponent())
                {
                    if (dlgToken->getComponent() != nullptr && ed->onboardingChooser_.get() == dlgToken->getComponent())
                        ed->dismissOnboardingChooser();
                    ed->applyOnboardingScenarioAndStartGuide (picked);
                }
            });
        },
        [safeEd, dlgToken]()
        {
            juce::MessageManager::callAsync ([safeEd, dlgToken]()
            {
                if (auto* ed = safeEd.getComponent())
                {
                    if (dlgToken->getComponent() != nullptr && ed->onboardingChooser_.get() == dlgToken->getComponent())
                        ed->dismissOnboardingChooser();
                    ed->skipTutorial();
                }
            });
        },
        [safeEd, dlgToken]()
        {
            juce::MessageManager::callAsync ([safeEd, dlgToken]()
            {
                if (auto* ed = safeEd.getComponent())
                {
                    if (dlgToken->getComponent() != nullptr && ed->onboardingChooser_.get() == dlgToken->getComponent())
                        ed->dismissOnboardingChooser();
                    ed->completeTutorial();
                    if (y2k::steam::workshop::anyWorkshopBackendLinked())
                        ed->openWorkshopWindow (0 /*Explore*/, 0 /*Full Setup*/);
                }
            });
        },
        [safeEd] (bool autostartEnabled)
        {
            if (auto* ed = safeEd.getComponent())
                if (auto cb = ed->onAutostartPreferenceChanged)
                    cb (autostartEnabled);
        },
        showAutostart);
    *dlgToken = onboardingChooser_.get();
}

void Y2KmeterAudioProcessorEditor::applyOnboardingScenarioAndStartGuide (y2k::onboarding::Scenario scenario)
{
    if (isPluginHost || editorBeingDestructed || workspace == nullptr)
        return;

    if (scenario == y2k::onboarding::Scenario::none)
    {
        skipTutorial();
        return;
    }

    dismissOnboardingChooser();
    dismissTutorialOverlay();
    workspace->closePaletteForOnboarding();
    ModulePanel::closeOpenControlDrawers (nullptr, {});

    struct ScopeApplying
    {
        bool& flag;
        ~ScopeApplying() { flag = false; }
    };
    applyingOnboardingSetup_ = true;
    ScopeApplying guard { applyingOnboardingSetup_ };
    juce::ignoreUnused (guard);

    onboardingScenario_    = scenario;
    onboardingStepIndex_   = 0;
    onboardingPetMenuOpen_ = false;
    processor.setOnboardingScenario (static_cast<int> (scenario));

    if (workspace->getNumModules() > 0)
        capturePrePresetSnapshotBeforeSwitch();
    std::unique_ptr<ModuleWorkspace::ScopedUndoTransaction> onboardingUndoTx =
        std::make_unique<ModuleWorkspace::ScopedUndoTransaction> (
            *workspace, y2k::tr ("Quick Setup Wizard"), /*structural=*/true, /*captureWindow=*/true);

    // 先确保工具栏可见、不在 Stick 锁死态、且归位非永久浮窗（让每种赛道开局比例最完整、无旧浮窗残留）
    if (! workspace->isChromeVisible())
        workspace->setChromeVisible (true);
   #if JUCE_WINDOWS
    if (stickActive)
        exitStickMode();
   #endif
    if (! floatingWindows_.empty())
    {
        std::vector<std::pair<ModulePanel*, juce::Rectangle<int>>> toDock;
        toDock.reserve (floatingWindows_.size());
        for (const auto& wnd : floatingWindows_)
        {
            if (wnd == nullptr) continue;
            auto* content = wnd->getHostedModule();
            if (content != nullptr && ! content->requiresAlwaysFloating())
                toDock.emplace_back (content, wnd->getSavedBounds());
        }
        for (const auto& item : toDock)
            dockFloatingModule (item.first, item.second);
    }

    // 按赛道应用最贴合的初始布局与背景模式
    switch (scenario)
    {
        case y2k::onboarding::Scenario::musicDesk:
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            applyLayoutPreset ((int) ModuleWorkspace::LayoutPreset::desktopCompanion);
            break;

        case y2k::onboarding::Scenario::pixelPet:
            if (hasActiveWinampModule())
                closeWinampFromTray();
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            applyPixelPetCompanionLayout();
            break;

        case y2k::onboarding::Scenario::proAudio:
            if (hasActiveWinampModule())
                closeWinampFromTray();
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            applyLayoutPreset ((int) ModuleWorkspace::LayoutPreset::mixingConsole);
            break;

        case y2k::onboarding::Scenario::streamOverlay:
            if (hasActiveWinampModule())
                closeWinampFromTray();
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            applyLayoutPreset ((int) ModuleWorkspace::LayoutPreset::streamOverlay);
            break;

        case y2k::onboarding::Scenario::dawRecording:
            if (hasActiveWinampModule())
                closeWinampFromTray();
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            applyDawRecordingLayout();
            break;

        case y2k::onboarding::Scenario::none:
        default:
            break;
    }

    onboardingUndoTx.reset();
    showOnboardingStep (0);
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::resolveOnboardingSpotlightArea() const
{
    if (workspace == nullptr)
        return getLocalBounds();

    const auto wsPos = workspace->getPosition();
    const auto desc  = y2k::onboarding::getStepDescriptor (
        onboardingScenario_,
        juce::jmax (0, onboardingStepIndex_),
        y2k::steam::workshop::anyWorkshopBackendLinked(),
        onboardingPetMenuOpen_,
        PinkXP::getBackdropMode(),
        isStickModeActive(),
        ! isChromeVisible());

    switch (desc.spotlight)
    {
        case y2k::onboarding::SpotlightKind::themeAndSkin:
        {
            auto r = workspace->getOnboardingSpotlightBounds (
                ModuleWorkspace::OnboardingSpotlightTarget::themeAndSkin).translated (wsPos.x, wsPos.y);
            const auto pal = workspace->getOpenPaletteBounds();
            if (! pal.isEmpty())
                r = r.getUnion (pal.translated (wsPos.x, wsPos.y));
            return r;
        }

        case y2k::onboarding::SpotlightKind::audioSource:
            return workspace->getOnboardingSpotlightBounds (
                ModuleWorkspace::OnboardingSpotlightTarget::audioSource).translated (wsPos.x, wsPos.y);

        case y2k::onboarding::SpotlightKind::presetsAndStick:
            return workspace->getOnboardingSpotlightBounds (
                ModuleWorkspace::OnboardingSpotlightTarget::presetsAndStick).translated (wsPos.x, wsPos.y);

        case y2k::onboarding::SpotlightKind::stickControl:
            return workspace->getOnboardingSpotlightBounds (
                ModuleWorkspace::OnboardingSpotlightTarget::stickControl).translated (wsPos.x, wsPos.y);

        case y2k::onboarding::SpotlightKind::hideChrome:
            return workspace->getOnboardingSpotlightBounds (
                ModuleWorkspace::OnboardingSpotlightTarget::hideChrome).translated (wsPos.x, wsPos.y);

        case y2k::onboarding::SpotlightKind::exportVideo:
            return workspace->getOnboardingSpotlightBounds (
                ModuleWorkspace::OnboardingSpotlightTarget::exportVideo).translated (wsPos.x, wsPos.y);

        case y2k::onboarding::SpotlightKind::moduleBounds:
        {
            ModulePanel* targetMod = nullptr;
            if (onboardingScenario_ == y2k::onboarding::Scenario::pixelPet)
            {
                for (int i = 0; i < workspace->getNumModules(); ++i)
                    if (auto* m = workspace->getModule (i); m != nullptr && m->getModuleType() == ModuleType::virtuPet)
                    { targetMod = m; break; }
            }
            else if (onboardingScenario_ == y2k::onboarding::Scenario::musicDesk)
            {
                for (int i = 0; i < workspace->getNumModules(); ++i)
                    if (auto* m = workspace->getModule (i); m != nullptr && m->getModuleType() == ModuleType::milkdrop)
                    { targetMod = m; break; }
            }
            else if (onboardingScenario_ == y2k::onboarding::Scenario::proAudio)
            {
                for (int i = 0; i < workspace->getNumModules(); ++i)
                    if (auto* m = workspace->getModule (i); m != nullptr && m->hasControlPanel())
                    { targetMod = m; break; }
            }
            else if (onboardingScenario_ == y2k::onboarding::Scenario::dawRecording)
            {
                for (int i = 0; i < workspace->getNumModules(); ++i)
                    if (auto* m = workspace->getModule (i); m != nullptr && m->getModuleType() == ModuleType::trackCard)
                    { targetMod = m; break; }
            }

            if (targetMod != nullptr)
            {
                auto r = targetMod->getBounds().translated (wsPos.x, wsPos.y).expanded (4);
                const auto drawer = ModulePanel::getOpenInWindowDrawerBoundsIn (*this);
                if (! drawer.isEmpty())
                    r = r.getUnion (drawer.expanded (4));
                return r.getIntersection (getLocalBounds());
            }
            return workspace->getCanvasArea().translated (wsPos.x, wsPos.y);
        }

        case y2k::onboarding::SpotlightKind::fullCanvas:
        default:
            return workspace->getCanvasArea().translated (wsPos.x, wsPos.y);
    }
}

void Y2KmeterAudioProcessorEditor::updateOnboardingSpotlightGeometry()
{
    if (tutorialOverlay == nullptr || ! tutorialOverlay->isVisible() || workspace == nullptr)
        return;

    const auto spotlight = resolveOnboardingSpotlightArea();
    tutorialOverlay->updateSpotlight (spotlight);

    // 计算允许穿透点击的交互区：
    //   · VirtuPet 第 1 步（fullCanvas 右键领养）不穿透，确保右键走定制添加菜单；
    //   · 其余步骤放行展开中的齿轮设置抽屉、调色台、电子宠物本身与高亮工具栏控件，让用户可直接交互。
    const auto desc = tutorialOverlay->getCurrentDescriptor();
    juce::Rectangle<int> passThrough;
    if (! desc.allowCanvasRightClickForPet)
    {
        const auto wsPos  = workspace->getPosition();
        const auto drawer = ModulePanel::getOpenInWindowDrawerBoundsIn (*this);
        if (! drawer.isEmpty())
            passThrough = drawer;

        const auto pal = workspace->getOpenPaletteBounds();
        if (! pal.isEmpty())
        {
            const auto palInEd = pal.translated (wsPos.x, wsPos.y);
            passThrough = passThrough.isEmpty() ? palInEd : passThrough.getUnion (palInEd);
        }

        if (desc.spotlight == y2k::onboarding::SpotlightKind::themeAndSkin
            || desc.spotlight == y2k::onboarding::SpotlightKind::audioSource
            || desc.spotlight == y2k::onboarding::SpotlightKind::presetsAndStick
            || desc.spotlight == y2k::onboarding::SpotlightKind::stickControl
            || desc.spotlight == y2k::onboarding::SpotlightKind::hideChrome
            || desc.spotlight == y2k::onboarding::SpotlightKind::exportVideo
            || (onboardingScenario_ == y2k::onboarding::Scenario::pixelPet && onboardingStepIndex_ == 1)
            || (onboardingScenario_ == y2k::onboarding::Scenario::proAudio && onboardingStepIndex_ == 0)
            || (onboardingScenario_ == y2k::onboarding::Scenario::dawRecording && onboardingStepIndex_ == 0))
        {
            passThrough = passThrough.isEmpty() ? spotlight : passThrough.getUnion (spotlight);
        }
    }
    tutorialOverlay->setPassThroughArea (passThrough);
}

void Y2KmeterAudioProcessorEditor::showOnboardingStep (int stepIndex)
{
    if (isPluginHost || editorBeingDestructed || workspace == nullptr)
        return;

    const int totalSteps = y2k::onboarding::getStepCount (onboardingScenario_);
    if (totalSteps <= 0)
        return;

    if (stepIndex >= totalSteps)
    {
        completeTutorial();
        return;
    }

    onboardingStepIndex_   = juce::jlimit (0, totalSteps - 1, stepIndex);
    onboardingPetMenuOpen_ = false;

    // 推进步骤时顺手收起上一步打开的调色板或参数抽屉，保持目标清晰
    workspace->closePaletteForOnboarding();
    ModulePanel::closeOpenControlDrawers (nullptr, {});

    if (tutorialOverlay == nullptr)
    {
        // 绿幕 / 透明模式下临时显露 Editor 标题栏与底部工具栏，避免高亮的 SKIN / Source / Hide 按钮被绿幕盖住；
        //   各 ModulePanel 有独立 chroma 区域，仍保持实时绿幕/透明预览。
        PinkXP::setChromaRegionPinned (*this, true);

        tutorialOverlay = std::make_unique<y2k::onboarding::OnboardingCoachOverlay>();
        addChildComponent (*tutorialOverlay);

        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);

        tutorialOverlay->onRightClickHighlight = [safeEd] (juce::Point<int> clickPos)
        {
            auto* ed = safeEd.getComponent();
            if (ed == nullptr || ed->workspace == nullptr || ed->tutorialOverlay == nullptr)
                return;
            if (ed->onboardingScenario_ != y2k::onboarding::Scenario::pixelPet || ed->onboardingStepIndex_ != 0)
                return;

            const auto screenPos = ed->tutorialOverlay->localPointToGlobal (clickPos);
            const auto wsPos     = ed->workspace->getPosition();
            const auto canvasPos = clickPos - wsPos;

            ed->onboardingPetMenuOpen_ = true;
            const auto openedDesc = y2k::onboarding::getStepDescriptor (
                ed->onboardingScenario_, 0, y2k::steam::workshop::anyWorkshopBackendLinked(), true, PinkXP::getBackdropMode());
            ed->tutorialOverlay->updateDescriptor (openedDesc);

            ed->workspace->showAddMenu (screenPos, canvasPos,
                { ModuleType::virtuPet },
                [safeEd]()
                {
                    auto* inner = safeEd.getComponent();
                    if (inner == nullptr || inner->tutorialOverlay == nullptr)
                        return;
                    if (inner->onboardingScenario_ == y2k::onboarding::Scenario::pixelPet
                        && inner->onboardingStepIndex_ == 0
                        && inner->onboardingPetMenuOpen_)
                    {
                        inner->onboardingPetMenuOpen_ = false;
                        const auto restored = y2k::onboarding::getStepDescriptor (
                            inner->onboardingScenario_, 0, y2k::steam::workshop::anyWorkshopBackendLinked(), false, PinkXP::getBackdropMode());
                        inner->tutorialOverlay->updateDescriptor (restored);
                    }
                });
        };

        tutorialOverlay->onActionRequested = [safeEd] (y2k::onboarding::ActionKind act)
        {
            if (auto* ed = safeEd.getComponent())
                ed->handleOnboardingAction (static_cast<int> (act));
        };

        tutorialOverlay->onNextRequested = [safeEd]()
        {
            if (auto* ed = safeEd.getComponent())
                ed->advanceOnboardingStep();
        };

        tutorialOverlay->onChangeModeRequested = [safeEd]()
        {
            juce::MessageManager::callAsync ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                    ed->openOnboardingWizard();
            });
        };

        tutorialOverlay->onSkipRequested = [safeEd]()
        {
            juce::MessageManager::callAsync ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                    ed->skipTutorial();
            });
        };
    }

    const auto desc = y2k::onboarding::getStepDescriptor (
        onboardingScenario_,
        onboardingStepIndex_,
        y2k::steam::workshop::anyWorkshopBackendLinked(),
        onboardingPetMenuOpen_,
        PinkXP::getBackdropMode(),
        isStickModeActive(),
        ! isChromeVisible());

    tutorialOverlay->setBounds (getLocalBounds());
    tutorialOverlay->showStep (desc, resolveOnboardingSpotlightArea());
    updateOnboardingSpotlightGeometry();
    tutorialOverlay->toFront (false);
}

void Y2KmeterAudioProcessorEditor::refreshOnboardingCoachDescriptor()
{
    if (tutorialOverlay == nullptr || ! tutorialOverlay->isVisible())
        return;

    const auto desc = y2k::onboarding::getStepDescriptor (
        onboardingScenario_,
        onboardingStepIndex_,
        y2k::steam::workshop::anyWorkshopBackendLinked(),
        onboardingPetMenuOpen_,
        PinkXP::getBackdropMode(),
        isStickModeActive(),
        ! isChromeVisible());
    tutorialOverlay->updateDescriptor (desc);
    updateOnboardingSpotlightGeometry();
}

void Y2KmeterAudioProcessorEditor::resizeStandaloneHostToStandardCanvas (int targetW, int targetH)
{
    if (isPluginHost || isStickModeActive())
        return;

    auto* top = getTopLevelComponent();
    if (top == nullptr)
        top = this;

    const auto* disp = juce::Desktop::getInstance().getDisplays().getDisplayForPoint (
        top->isShowing() ? top->getScreenBounds().getCentre() : juce::Point<int> (0, 0));
    if (disp == nullptr)
        disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();

    int desiredW = juce::jmax (kStandaloneMinW, targetW);
    int desiredH = juce::jmax (kStandaloneMinH, targetH);
    juce::Rectangle<int> workArea;
    if (disp != nullptr && ! disp->userArea.isEmpty())
    {
        workArea = resolveDisplayArea (disp->userArea);
        desiredW = juce::jmin (desiredW, juce::jmax (kStandaloneMinW, workArea.getWidth()  - 24));
        desiredH = juce::jmin (desiredH, juce::jmax (kStandaloneMinH, workArea.getHeight() - 24));
    }

    const bool wasLocked = windowSizeLocked_;
    windowSizeLocked_ = false;
    relaxWindowResizeLimits();

    if (top == this)
    {
        setSize (desiredW, desiredH);
    }
    else
    {
        auto b = top->getBounds().withSizeKeepingCentre (desiredW, desiredH);
        if (! workArea.isEmpty())
        {
            const int x = juce::jlimit (workArea.getX(), juce::jmax (workArea.getX(), workArea.getRight()  - b.getWidth()),  b.getX());
            const int y = juce::jlimit (workArea.getY(), juce::jmax (workArea.getY(), workArea.getBottom() - b.getHeight()), b.getY());
            b.setPosition (x, y);
        }
        top->setBounds (b);
    }

    resized();
    windowSizeLocked_ = wasLocked;
    syncWindowResizeLimits();
}

void Y2KmeterAudioProcessorEditor::advanceOnboardingStep()
{
    if (! isOnboardingActive())
        return;

    const int totalSteps = y2k::onboarding::getStepCount (onboardingScenario_);
    if (onboardingStepIndex_ + 1 >= totalSteps)
    {
        completeTutorial();
        return;
    }

    // 电子宠物赛道若在 Step 0 直接点 Next 且尚未添加宠物，帮用户自动召唤一颗蛋以便体验 Step 1
    if (onboardingScenario_ == y2k::onboarding::Scenario::pixelPet
        && onboardingStepIndex_ == 0
        && workspace != nullptr)
    {
        ModulePanel* pet = nullptr;
        for (int i = 0; i < workspace->getNumModules(); ++i)
            if (auto* m = workspace->getModule (i); m != nullptr && m->getModuleType() == ModuleType::virtuPet)
            { pet = m; break; }
        if (pet == nullptr)
            pet = workspace->addModuleByType (ModuleType::virtuPet);
        if (pet != nullptr)
            positionVirtuPetInOpenPlayground (*pet);
    }

    showOnboardingStep (onboardingStepIndex_ + 1);
}

void Y2KmeterAudioProcessorEditor::applyPixelPetCompanionLayout()
{
    if (workspace == nullptr)
        return;

    // 清爽「电子宠物 / 桌宠伴侣」开局布局：
    //   · 保留上方 ~70% 干净开放桌面作为像素宠物的陪伴活动场（告别满屏 7 个专业表头的压迫感）
    //   · 底部 30% 放置 2 个精致音频互动条（频谱 + 波形），边听歌边看宠物随音乐蹦迪孵化
    //   · 保留已有 VirtuPet 并居中安放到上方开放空区，彻底杜绝 HUD 与任何模块标题栏重叠
    struct VirtuPetState { juce::String roleName; float hunger; float health; };
    juce::Array<VirtuPetState> savedPets;
    for (int i = 0; i < workspace->getNumModules(); ++i)
    {
        if (auto* m = workspace->getModule (i); m != nullptr && m->getModuleType() == ModuleType::virtuPet)
            if (auto* t = dynamic_cast<VirtuPetModule*> (m))
                savedPets.add ({ t->getRoleName(), t->getHunger(), t->getHealth() });
    }

    workspace->clearAllModules();

    // Ensure Standalone host returns to a generous standard canvas (e.g. if coming from a short 1200x280 bar)
    resizeStandaloneHostToStandardCanvas (1120, 680);

    auto canvas = workspace->getCanvasArea();
    if (canvas.getWidth() < 160 || canvas.getHeight() < 140)
        canvas = { 0, 0, juce::jmax (320, getWidth()), juce::jmax (180, getHeight() - PinkXP::ui (62)) };

    constexpr int kGrid = 8;
    const int xL = ((canvas.getX() + kGrid - 1) / kGrid) * kGrid;
    const int xR = (canvas.getRight()  / kGrid) * kGrid;
    const int yT = ((canvas.getY() + kGrid - 1) / kGrid) * kGrid;
    const int yB = (canvas.getBottom() / kGrid) * kGrid;
    const int usableW = juce::jmax (kGrid * 8, xR - xL);
    const int usableH = juce::jmax (kGrid * 8, yB - yT);
    const int maxStripH = juce::jmax (64, (usableH * 45) / 100);
    const int stripH  = juce::jlimit (juce::jmin (120, maxStripH), maxStripH,
                                      ((int) std::round (usableH * 0.28) / kGrid) * kGrid);
    const int stripY  = juce::jmax (yT, yB - stripH);
    const int splitX  = xL + (((usableW * 64) / 100) / kGrid) * kGrid;

    if (auto spec = createModule (ModuleType::spectrum))
    {
        const int w = juce::jlimit (1, juce::jmax (1, xR - xL), splitX - xL);
        spec->setBounds (xL, stripY, w, juce::jmax (1, yB - stripY));
        workspace->addModule (std::move (spec), /*autoPosition=*/false);
    }
    if (auto wave = createModule (ModuleType::waveform))
    {
        const int w = juce::jmax (1, xR - splitX);
        wave->setBounds (splitX, stripY, w, juce::jmax (1, yB - stripY));
        workspace->addModule (std::move (wave), /*autoPosition=*/false);
    }

    for (const auto& st : savedPets)
    {
        if (auto* restored = workspace->addModuleByType (ModuleType::virtuPet))
        {
            if (auto* vp = dynamic_cast<VirtuPetModule*> (restored))
                vp->restorePersistentState (st.roleName, st.hunger, st.health);
            positionVirtuPetInOpenPlayground (*restored);
        }
    }

    activeLayoutPresetId_ = -1;
    activeVerticalPresetSlug_.clear();
    workspace->setActiveLayoutPresetId (-1);
    milkdrop_has_module_in_editor_.store (hasEmbeddedMilkdropModule(), std::memory_order_release);
    workspace->repaint();
}

void Y2KmeterAudioProcessorEditor::applyDawRecordingLayout()
{
    if (workspace == nullptr)
        return;

    // P05 第 5 首启场景「制作工程录屏」开局布局：
    //   · 上排：左侧 Track Card 歌曲信息铭牌（48%）+ 右侧 实时频谱（52%）
    //   · 下排：左 示波器（38%）+ 中 响度表（34%）+ 右 节拍调性 TempoKey（28%）
    //   零重叠、对齐 8px 网格，开箱即用即可直接录屏或切透明浮在 DAW 上方！
    //   VirtuPet 与布局解耦：若宿主内有嵌入态桌宠，先备份再原地还原，绝不误删。
    juce::Array<juce::ValueTree> savedVirtuPets;
    for (int i = 0; i < workspace->getNumModules(); ++i)
    {
        if (auto* m = workspace->getModule (i); m != nullptr && m->getModuleType() == ModuleType::virtuPet)
            if (auto* vp = dynamic_cast<VirtuPetModule*> (m))
                savedVirtuPets.add (vp->saveModuleSpecificState());
    }

    workspace->clearAllModules();

    // Fix clipping bug when entering DAW Screen-Rec from a short window (e.g. 1200x280 Stream Overlay):
    // resize Standalone host cleanly to 1120x680 (clamped to display workArea) and recompute real canvas.
    resizeStandaloneHostToStandardCanvas (1120, 680);

    const auto canvas = workspace->getCanvasArea();
    if (canvas.getWidth() < 160 || canvas.getHeight() < 120)
        return;

    constexpr int kGrid = 8;
    const int xL = ((canvas.getX() + kGrid - 1) / kGrid) * kGrid;
    const int xR = (canvas.getRight()  / kGrid) * kGrid;
    const int yT = ((canvas.getY() + kGrid - 1) / kGrid) * kGrid;
    const int yB = (canvas.getBottom() / kGrid) * kGrid;
    const int usableW = juce::jmax (kGrid * 6, xR - xL);
    const int usableH = juce::jmax (kGrid * 6, yB - yT);

    // Strictly guarantee topH + botH <= usableH so ALL 5 modules stay 100% inside canvas with zero clipping!
    const int desiredTopH = ((int) std::round (usableH * 0.44) / kGrid) * kGrid;
    const int maxTopH     = juce::jmax (kGrid * 3, usableH - juce::jmax (kGrid * 3, (usableH * 42) / 100));
    const int topH        = juce::jlimit (juce::jmin (152, maxTopH), maxTopH, desiredTopH);
    const int botY        = yT + topH;
    const int botH        = juce::jmax (kGrid * 3, yB - botY);

    const int tcW  = juce::jlimit (kGrid * 3, juce::jmax (kGrid * 3, usableW - kGrid * 3),
                                   ((usableW * 48) / 100 / kGrid) * kGrid);
    const int spX  = xL + tcW;
    const int spW  = juce::jmax (kGrid * 3, xR - spX);

    if (auto tc = createModule (ModuleType::trackCard))
    {
        tc->setBounds (xL, yT, tcW, topH);
        workspace->addModule (std::move (tc), /*autoPosition=*/false);
    }
    if (auto spec = createModule (ModuleType::spectrum))
    {
        spec->setBounds (spX, yT, spW, topH);
        workspace->addModule (std::move (spec), /*autoPosition=*/false);
    }

    const int w1 = juce::jmax (kGrid * 2, ((usableW * 38) / 100 / kGrid) * kGrid);
    const int w2 = juce::jmax (kGrid * 2, ((usableW * 34) / 100 / kGrid) * kGrid);
    const int w3 = juce::jmax (kGrid * 2, xR - (xL + w1 + w2));

    if (auto osc = createModule (ModuleType::oscilloscope))
    {
        osc->setBounds (xL, botY, juce::jmin (w1, xR - xL), botH);
        workspace->addModule (std::move (osc), /*autoPosition=*/false);
    }
    if (auto loud = createModule (ModuleType::loudness))
    {
        const int lx = xL + w1;
        loud->setBounds (lx, botY, juce::jmin (w2, juce::jmax (1, xR - lx)), botH);
        workspace->addModule (std::move (loud), /*autoPosition=*/false);
    }
    if (auto tk = createModule (ModuleType::tempoKey))
    {
        const int tx = xL + w1 + w2;
        tk->setBounds (tx, botY, juce::jmin (w3, juce::jmax (1, xR - tx)), botH);
        workspace->addModule (std::move (tk), /*autoPosition=*/false);
    }

    for (const auto& state : savedVirtuPets)
    {
        std::unique_ptr<VirtuPetModule> virtuPet;
        if (state.isValid())
        {
            const VirtuPetModule::ScopedDeferInitialRoleLoad deferPetLoad;
            virtuPet = std::make_unique<VirtuPetModule>();
            virtuPet->restoreModuleSpecificState (state);
        }
        else
        {
            virtuPet = std::make_unique<VirtuPetModule>();
        }
        constexpr int padding = 8;
        const int petW = virtuPet->getDefaultWidth();
        const int petH = virtuPet->getDefaultHeight();
        virtuPet->setBounds (canvas.getRight()  - petW - padding,
                             canvas.getBottom() - petH - padding,
                             petW, petH);
        workspace->addModule (std::move (virtuPet), false);
    }

    activeLayoutPresetId_ = -1;
    activeVerticalPresetSlug_.clear();
    workspace->setActiveLayoutPresetId (-1);
    milkdrop_has_module_in_editor_.store (hasEmbeddedMilkdropModule(), std::memory_order_release);
    workspace->repaint();
}

void Y2KmeterAudioProcessorEditor::positionVirtuPetInOpenPlayground (ModulePanel& petPanel)
{
    if (workspace == nullptr)
        return;

    const auto canvas = workspace->getCanvasArea();
    if (canvas.isEmpty())
        return;

    // 计算非宠物模块的最高顶边，确保宠物与顶部「饥饿/体力」HUD 完全落在干净开放区内、零撞车重叠
    int playgroundBottom = canvas.getBottom() - 12;
    for (int i = 0; i < workspace->getNumModules(); ++i)
    {
        auto* m = workspace->getModule (i);
        if (m == nullptr || m == &petPanel || m->getModuleType() == ModuleType::virtuPet)
            continue;
        if (m->getY() > canvas.getY() + canvas.getHeight() / 2)
            playgroundBottom = juce::jmin (playgroundBottom, m->getY() - 12);
    }

    const int marginX = 16;
    const int marginT = 16;
    const juce::Rectangle<int> playground (
        canvas.getX() + marginX,
        canvas.getY() + marginT,
        juce::jmax (160, canvas.getWidth() - marginX * 2),
        juce::jmax (140, playgroundBottom - (canvas.getY() + marginT)));

    const int petW = juce::jlimit (petPanel.getMinWidth(),
                                   juce::jmax (petPanel.getMinWidth(), juce::jmin (360, playground.getWidth())),
                                   juce::jmax (288, petPanel.getDefaultWidth()));
    const int petH = juce::jlimit (petPanel.getMinHeight(),
                                   juce::jmax (petPanel.getMinHeight(), juce::jmin (264, playground.getHeight())),
                                   juce::jmax (224, petPanel.getDefaultHeight()));

    constexpr int kGrid = 8;
    const int cx = ((playground.getCentreX() - petW / 2) / kGrid) * kGrid;
    const int cy = ((playground.getCentreY() - petH / 2) / kGrid) * kGrid;
    const int clampedX = juce::jlimit (playground.getX(), juce::jmax (playground.getX(), playground.getRight() - petW), cx);
    const int clampedY = juce::jlimit (playground.getY(), juce::jmax (playground.getY(), playground.getBottom() - petH), cy);

    petPanel.setBounds (clampedX, clampedY, petW, petH);
    petPanel.toFront (false);
}

void Y2KmeterAudioProcessorEditor::handleOnboardingAction (int actionKindInt)
{
    using AK = y2k::onboarding::ActionKind;
    const auto act = static_cast<AK> (actionKindInt);
    if (workspace == nullptr || editorBeingDestructed)
        return;

    switch (act)
    {
        case AK::openRetroPlayer:
            if (! hasActiveWinampModule())
            {
                launchWinampFromTray (/*preferActiveDisplayCenter=*/true);
            }
            else
            {
                for (auto& wnd : floatingWindows_)
                {
                    if (wnd != nullptr && wnd->getHostedModule() != nullptr
                        && wnd->getHostedModule()->getModuleType() == ModuleType::winampPlayer)
                    {
                        if (wnd->isMinimised())
                            wnd->setMinimised (false);
                        wnd->setVisible (true);
                        wnd->toFront (true);
                        break;
                    }
                }
                enforceAlwaysFloatingAboveMain();
            }
            break;

        case AK::openPalette:
        {
            // 异步展开调色台，避免同一次 mouseDown 冒泡触发外部点击关闭监听
            const bool wasOpen = ! workspace->getOpenPaletteBounds().isEmpty();
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
            juce::MessageManager::callAsync ([safeEd, wasOpen]()
            {
                auto* ed = safeEd.getComponent();
                if (ed == nullptr || ed->editorBeingDestructed || ed->workspace == nullptr)
                    return;
                if (wasOpen)
                    ed->workspace->closePaletteForOnboarding();
                else
                    ed->workspace->openPaletteForOnboarding();
                ed->updateOnboardingSpotlightGeometry();
            });
            break;
        }

        case AK::openWorkshop:
            completeTutorial();
            if (y2k::steam::workshop::anyWorkshopBackendLinked())
                openWorkshopWindow (0 /*Explore*/, 0 /*Full Setup*/);
            break;

        case AK::adoptVirtuPet:
        {
            ModulePanel* pet = findVirtuPetModuleForTest();
            if (pet == nullptr)
                pet = workspace->addModuleByType (ModuleType::virtuPet);
            else if (virtuPetHiddenInTray_)
                showVirtuPetFromTray();
            if (pet != nullptr && ! pet->isFloating())
                positionVirtuPetInOpenPlayground (*pet);
            showOnboardingStep (1);
            break;
        }

        case AK::openModuleGear:
        {
            // ★ 关键修复：ModulePanel::setControlPanelOpen(true) 会同步挂载顶层 DrawerDismissListener；
            //   若在 OnboardingCoachOverlay::mouseDown 内同步调用，同一次 mouseDown 继续向上冒泡会立刻
            //   被 DrawerDismissListener 判定为“点击抽屉外部”而瞬间关闭！改为 callAsync 在本轮点击结束后开合。
            ModulePanel* targetMod = nullptr;
            for (int i = 0; i < workspace->getNumModules(); ++i)
            {
                if (auto* m = workspace->getModule (i); m != nullptr && m->hasControlPanel())
                {
                    targetMod = m;
                    break;
                }
            }
            if (targetMod != nullptr)
            {
                const bool wantOpen = ! targetMod->isControlPanelOpen();
                juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
                juce::Component::SafePointer<ModulePanel> safeMod (targetMod);
                juce::MessageManager::callAsync ([safeEd, safeMod, wantOpen]()
                {
                    auto* ed  = safeEd.getComponent();
                    auto* mod = safeMod.getComponent();
                    if (ed == nullptr || ed->editorBeingDestructed || mod == nullptr)
                        return;
                    mod->setControlPanelOpen (wantOpen);
                    ed->updateOnboardingSpotlightGeometry();
                });
            }
            break;
        }

        case AK::toggleStickMode:
        {
           #if JUCE_WINDOWS
            const bool wantStick = ! stickActive;
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
            juce::MessageManager::callAsync ([safeEd, wantStick]()
            {
                auto* ed = safeEd.getComponent();
                if (ed == nullptr || ed->editorBeingDestructed)
                    return;
                if (wantStick)
                    ed->enterStickMode();
                else
                    ed->exitStickMode();

                if (ed->tutorialOverlay != nullptr && ed->tutorialOverlay->isVisible())
                {
                    const auto desc = y2k::onboarding::getStepDescriptor (
                        ed->onboardingScenario_, ed->onboardingStepIndex_,
                        y2k::steam::workshop::anyWorkshopBackendLinked(),
                        ed->onboardingPetMenuOpen_,
                        PinkXP::getBackdropMode(),
                        ed->isStickModeActive());
                    ed->tutorialOverlay->updateDescriptor (desc);
                    ed->tutorialOverlay->setBounds (ed->getLocalBounds());
                    ed->updateOnboardingSpotlightGeometry();
                    ed->tutorialOverlay->toFront (false);
                }
            });
           #endif
            break;
        }

        case AK::switchToTranscriber:
            completeTutorial();
            if (isStickModeActive())
            {
                const auto preset = isVerticalStickActive()
                                        ? ModuleWorkspace::LayoutPreset::stickSideTranscriber
                                        : ModuleWorkspace::LayoutPreset::stickBarTranscriber;
                applyLayoutPreset ((int) preset);
            }
            else
            {
                applyLayoutPreset ((int) ModuleWorkspace::LayoutPreset::transcriberStudio);
            }
            break;

        case AK::openExportVideo:
        {
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
            juce::MessageManager::callAsync ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent(); ed != nullptr && ! ed->editorBeingDestructed)
                    ed->openExportVideoDialog();
            });
            break;
        }

        case AK::none:
        default:
            break;
    }
}

void Y2KmeterAudioProcessorEditor::completeTutorial()
{
    onboardingStepIndex_   = -1;
    onboardingPetMenuOpen_ = false;
    dismissOnboardingChooser();
    dismissTutorialOverlay();
    if (workspace != nullptr)
        workspace->closePaletteForOnboarding();

    processor.setTutorialCompleted (true);
    if (auto cb = onOnboardingCompletedOrSkipped)
        cb();
}

void Y2KmeterAudioProcessorEditor::skipTutorial()
{
    onboardingStepIndex_   = -1;
    onboardingPetMenuOpen_ = false;
    dismissOnboardingChooser();
    dismissTutorialOverlay();
    if (workspace != nullptr)
        workspace->closePaletteForOnboarding();

    // 持久化跳过状态：用户主动跳过引导后，下次启动不再触发；随时可从「预设 / 托盘」重开
    processor.setTutorialCompleted (true);
    if (auto cb = onOnboardingCompletedOrSkipped)
        cb();
}

void Y2KmeterAudioProcessorEditor::showSteamReviewBanner (bool previewMode)
{
    if (isPluginHost || editorBeingDestructed || workspace == nullptr)
        return;

    steamReviewBannerPreviewMode_ = previewMode;

    if (steamReviewBanner_ == nullptr)
    {
        steamReviewBanner_ = std::make_unique<y2k::review::SteamReviewBanner>();
        addAndMakeVisible (*steamReviewBanner_);

        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
        steamReviewBanner_->onReviewClicked = [safeEd]()
        {
            juce::MessageManager::callAsync ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                {
                    const bool isPreview = ed->steamReviewBannerPreviewMode_;
                    ed->hideSteamReviewBanner();
                    if (isPreview)
                    {
                        if (ed->workspace != nullptr)
                            ed->workspace->showStatusToast (y2k::tr ("Review banner preview closed (settings unchanged)"));
                        return;
                    }
                    if (auto cb = ed->onSteamReviewBannerAction)
                        cb (true);
                }
            });
        };
        steamReviewBanner_->onDismissClicked = [safeEd]()
        {
            juce::MessageManager::callAsync ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                {
                    const bool isPreview = ed->steamReviewBannerPreviewMode_;
                    ed->hideSteamReviewBanner();
                    if (isPreview)
                    {
                        if (ed->workspace != nullptr)
                            ed->workspace->showStatusToast (y2k::tr ("Review banner preview closed (settings unchanged)"));
                        return;
                    }
                    if (auto cb = ed->onSteamReviewBannerAction)
                        cb (false);
                }
            });
        };
    }
    else
    {
        steamReviewBanner_->setVisible (true);
    }

    steamReviewBanner_->refreshLanguageAndTheme();
    resized();
    repaint();
}

void Y2KmeterAudioProcessorEditor::hideSteamReviewBanner()
{
    steamReviewBannerPreviewMode_ = false;
    if (steamReviewBanner_ != nullptr)
    {
        steamReviewBanner_->setVisible (false);
        removeChildComponent (steamReviewBanner_.get());
        steamReviewBanner_.reset();
        if (! editorBeingDestructed && workspace != nullptr)
        {
            resized();
            repaint();
        }
    }
}

bool Y2KmeterAudioProcessorEditor::isSteamReviewBannerVisible() const noexcept
{
    return steamReviewBanner_ != nullptr && steamReviewBanner_->isVisible();
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getSteamReviewBannerBounds() const noexcept
{
    if (steamReviewBanner_ == nullptr || ! steamReviewBanner_->isVisible())
        return {};
    return steamReviewBanner_->getBounds();
}

void Y2KmeterAudioProcessorEditor::dismissOnboardingChooser()
{
    onboardingChooser_.reset();
}

void Y2KmeterAudioProcessorEditor::dismissTutorialOverlay()
{
    PinkXP::setChromaRegionPinned (*this, false);
    if (tutorialOverlay != nullptr)
    {
        tutorialOverlay->hide();
        removeChildComponent (tutorialOverlay.get());
        tutorialOverlay.reset();
    }
}

void Y2KmeterAudioProcessorEditor::checkOnboardingProgress()
{
    if (workspace == nullptr || isPluginHost || tutorialOverlay == nullptr || ! tutorialOverlay->isStepActive())
        return;

    // 电子宠物赛道自动推进：添加宠物 → Step 1；蛋孵化完成 → Step 2
    if (onboardingScenario_ == y2k::onboarding::Scenario::pixelPet)
    {
        VirtuPetModule* pet = nullptr;
        for (int i = 0; i < workspace->getNumModules(); ++i)
        {
            if (auto* m = workspace->getModule (i); m != nullptr && m->getModuleType() == ModuleType::virtuPet)
            {
                pet = dynamic_cast<VirtuPetModule*> (m);
                break;
            }
        }

        if (onboardingStepIndex_ == 0 && pet != nullptr)
        {
            showOnboardingStep (1);
            return;
        }

        if (onboardingStepIndex_ == 1)
        {
            if (pet != nullptr && ! pet->isInEggPhase())
            {
                showOnboardingStep (2);
                return;
            }
            if (pet != nullptr)
                updateOnboardingSpotlightGeometry();
        }
        else if (onboardingStepIndex_ == 2)
        {
            const auto latest = y2k::onboarding::getStepDescriptor (
                onboardingScenario_, 2, y2k::steam::workshop::anyWorkshopBackendLinked(), false,
                PinkXP::getBackdropMode(), isStickModeActive(), ! isChromeVisible());
            if (tutorialOverlay->getCurrentDescriptor().bodyKey != latest.bodyKey
                || tutorialOverlay->getCurrentDescriptor().actionButtonKey != latest.actionButtonKey)
                tutorialOverlay->updateDescriptor (latest);
            updateOnboardingSpotlightGeometry();
        }
        return;
    }

    // 直播挂件赛道：用户通过底部「风格」菜单手动开启/关闭绿幕时同步推进或刷新引导文案
    if (onboardingScenario_ == y2k::onboarding::Scenario::streamOverlay)
    {
        if (onboardingStepIndex_ == 0 && PinkXP::isGreenScreenBackdrop())
        {
            showOnboardingStep (1);
            return;
        }
        if (onboardingStepIndex_ == 1)
        {
            const auto latest = y2k::onboarding::getStepDescriptor (
                onboardingScenario_, 1, y2k::steam::workshop::anyWorkshopBackendLinked(), false, PinkXP::getBackdropMode());
            if (tutorialOverlay->getCurrentDescriptor().bodyKey != latest.bodyKey)
                tutorialOverlay->updateDescriptor (latest);
        }
        updateOnboardingSpotlightGeometry();
        return;
    }

    // 专业混音赛道：Step 0 同步齿轮抽屉边界；Step 2 同步 Stick 贴边模式实时开关状态
    if (onboardingScenario_ == y2k::onboarding::Scenario::proAudio)
    {
        if (onboardingStepIndex_ == 2 && y2k::onboarding::isStickModeSupportedOnPlatform())
        {
            const auto latest = y2k::onboarding::getStepDescriptor (
                onboardingScenario_, 2, y2k::steam::workshop::anyWorkshopBackendLinked(), false,
                PinkXP::getBackdropMode(), isStickModeActive());
            if (tutorialOverlay->getCurrentDescriptor().actionButtonKey != latest.actionButtonKey)
                tutorialOverlay->updateDescriptor (latest);
            updateOnboardingSpotlightGeometry();
        }
        else if (onboardingStepIndex_ == 0)
        {
            updateOnboardingSpotlightGeometry();
        }
        return;
    }

    // 听歌桌搭：持续同步调色板展开后的聚光灯与点击穿透边界
    if (onboardingScenario_ == y2k::onboarding::Scenario::musicDesk && onboardingStepIndex_ == 1)
    {
        updateOnboardingSpotlightGeometry();
    }
    else if (onboardingScenario_ == y2k::onboarding::Scenario::dawRecording && onboardingStepIndex_ == 0)
    {
        updateOnboardingSpotlightGeometry();
    }
}

// ----------------------------------------------------------
// 默认工作区布局（v3.5）：干净双行平铺，零重叠，全部使用现行存活模块
// ----------------------------------------------------------
void Y2KmeterAudioProcessorEditor::seedDefaultModules()
{
    if (workspace == nullptr) return;
    auto canvas = workspace->getCanvasArea();
    if (canvas.getWidth() <= 16 || canvas.getHeight() <= 16)
        canvas = workspace->getLocalBounds();

    const auto spec = resolvePresetSpec ((int) ModuleWorkspace::LayoutPreset::defaultGrid);
    constexpr int kGrid = 8;
    const int xL = ((canvas.getX() + kGrid - 1) / kGrid) * kGrid;
    const int xR = (canvas.getRight()  / kGrid) * kGrid;
    const int yT = ((canvas.getY() + kGrid - 1) / kGrid) * kGrid;
    const int yB = (canvas.getBottom() / kGrid) * kGrid;
    const int usableW = juce::jmax (kGrid, xR - xL);
    const int usableH = juce::jmax (kGrid, yB - yT);

    auto mapX = [&] (float u)
    {
        const int cells = juce::roundToInt ((double) u * (double) usableW / (double) kGrid);
        return juce::jlimit (xL, xR, xL + cells * kGrid);
    };
    auto mapY = [&] (float v)
    {
        const int cells = juce::roundToInt ((double) v * (double) usableH / (double) kGrid);
        return juce::jlimit (yT, yB, yT + cells * kGrid);
    };

    for (int i = 0; i < spec.count; ++i)
    {
        const auto& t = spec.tiles[i];
        auto panel = createModule (t.type);
        if (panel == nullptr) continue;

        applyPresetTileParams (*panel, t);

        if (auto* md = dynamic_cast<MilkdropModule*> (panel.get()))
            md->setFollowTheme (true, /*recordUndo=*/false);

        const int x0 = mapX (t.x0);
        const int y0 = mapY (t.y0);
        const int w  = juce::jmax (panel->getMinWidth(),  mapX (t.x1) - x0);
        const int h  = juce::jmax (panel->getMinHeight(), mapY (t.y1) - y0);
        panel->setBounds (x0, y0, w, h);
        workspace->addModule (std::move (panel), /*autoPosition*/ false);
    }
    workspace->resolveCanvasRowOverlaps (true);
}

// ----------------------------------------------------------
// 应用布局预设（由 ModuleWorkspace 的布局下拉框触发）
//   · presetId = 1 (defaultGrid)    → 恢复默认布局 + 默认窗口大小 960×640
//   · presetId = 2 (horizontalFull) → 拉伸顶层窗口到当前屏幕宽，默认模块横向
//                                      等分 canvas，高度撑满 canvas
//   · presetId = 14/15/16           → 全屏磁贴预设（存档布局 + 模块默认设置），
//                                      详见 applyFullScreenTilePreset()
// ----------------------------------------------------------
static juce::String layoutPresetDisplayName (int presetId)
{
    using LP = ModuleWorkspace::LayoutPreset;
    switch (static_cast<LP> (presetId))
    {
        case LP::defaultGrid:            return "Default Workspace";
        case LP::horizontalFull:         return "Top Dock Bar";
        case LP::horizontalBottom:       return "Bottom Dock Bar";
        case LP::compactMiniBar:         return "Compact Mini Bar";
        case LP::desktopCompanion:       return "Desktop Companion";
        case LP::mixingConsole:          return "Mixing Console";
        case LP::masteringBroadcast:     return "Mastering & Broadcast";
        case LP::vocalPodcast:           return "Vocal & Podcast";
        case LP::djBeatLive:             return "DJ & Beat Analysis";
        case LP::streamOverlay:          return "Stream / OBS Overlay";
        case LP::musicVisualizerMv:      return "Music Visualizer (MV)";
        case LP::onlyMilkdrop:           return "Pure MilkDrop";
        case LP::fullDeepAnalysis:       return "Full: Deep Analysis";
        case LP::fullAllInOne:           return "Full: All-in-One Studio";
        case LP::stickBarMixing:         return "Bar: Mixing";
        case LP::stickBarVisuals:        return "Bar: Visuals";
        case LP::stickBarDesk:           return "Bar: Desk Companion";
        case LP::fullCenterStage:        return "Full: Center Stage";
        case LP::fullStudioMasterWall:   return "Full: Studio Master Wall";
        case LP::fullCyberCockpit:       return "Full: Cyber Cockpit";
        case LP::fullProducerDeskWall:   return "Full: Producer Desk Wall";
        case LP::labShowcase:            return "Lab Showcase";
        case LP::verticalLeft:           return "Left Vertical Bar";
        case LP::verticalRight:          return "Right Vertical Bar";
        case LP::stickBarTranscriber:    return "Bar: Transcriber";
        case LP::stickBarPolar:          return "Bar: Polar Radar";
        case LP::stickSideTranscriber:   return "Side: Transcriber";
        case LP::stickSidePolar:         return "Side: Polar Radar";
        case LP::stickSideMixing:        return "Side: Mixing";
        case LP::stickSideDesk:          return "Side: Desk Companion";
        case LP::transcriberStudio:      return "Transcriber Studio";
        case LP::beatPitchLab:           return "Beat & Pitch Lab";
        case LP::streamPolarPitch:       return "Stream: Polar & Pitch";
        case LP::polarRadarStage:        return "Polar Radar Stage";
        case LP::fullTranscriberPolar:   return "Full: Transcriber & Polar";
        case LP::verticalCyberBeat:           return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::cyberBeat).titleEn;
        case LP::verticalCrtUnderground:      return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::crtUnderground).titleEn;
        case LP::verticalMinimalVocal:        return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::minimalVocal).titleEn;
        case LP::verticalFullBleedBeatMv:     return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::fullBleedBeatMv).titleEn;
        case LP::verticalMilkdropShorts:      return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::milkdropShortsStage).titleEn;
        case LP::organicMusicDesk:            return "Organic Music Desk";
        case LP::cyberRadioCockpit:           return "Cyber Radio Cockpit";
        case LP::winampRetroDeck:             return "Winamp Retro Deck";
        case LP::dawAbletonClassic:           return "DAW: Ableton Classic";
        case LP::dawFlStudioStrip:            return "DAW: FL Studio Strip";
        case LP::liquidChromeMastering:       return "Liquid Chrome Mastering";
        case LP::cybergothVisualWall:         return "Cybergoth Visual Wall";
        case LP::crtPhosphorTerminal:         return "CRT Phosphor Terminal";
        case LP::dawScreenRecStudio:          return "DAW Screen-Rec Studio";
        case LP::fullRetroOsCommandDeck:      return "Full: Retro OS Command Deck";
        case LP::stickSideFocusedTranscriber: return "Side: Focused Transcriber";
        case LP::lofiStudyDesk:               return "Lo-Fi Study Desk";
        case LP::minimalAnalogClock:          return "Minimal Analog Clock";
        case LP::hiFiRackStack:               return "Hi-Fi Stereo Rack";
        case LP::coffeeShopRadio:             return "Coffee Shop Radio";
        case LP::midnightCoderDesk:           return "Midnight Coder Desk";
        case LP::dualVuShowcase:              return "Dual Analog VU Showcase";
        case LP::cassetteTapePlayer:          return "Cassette Tape Deck";
        case LP::ultraSlimMiniMeter:          return "Ultra-Slim Mini Meter";
        case LP::systemTelemetryHud:          return "System Telemetry HUD";
        case LP::squareDesktopWidget:         return "Square Desktop Widget";
        case LP::subBassInspector:            return "Sub-Bass & Low-End Lab";
        case LP::stereoWidthClinic:           return "Stereo Width & Phase Clinic";
        case LP::transientPunchLab:           return "Transient & Punch Lab";
        case LP::edmClubMaster:               return "EDM & Club Mastering";
        case LP::acousticJazzSuite:           return "Acoustic & Jazz Suite";
        case LP::filmScoringConsole:          return "Film Scoring Console";
        case LP::podcastVoiceChain:           return "Podcast & Voice Chain";
        case LP::guitarBassTunerRig:          return "Guitar & Bass Tuner Rig";
        case LP::synthSoundDesign:            return "Synth Sound Design Lab";
        case LP::dawLogicProStrip:            return "DAW: Logic Pro Bridge";
        case LP::verticalLofiVinyl:           return "9:16 Lo-Fi Vinyl Frame";
        case LP::verticalDjBooth:             return "9:16 DJ Booth Frame";
        case LP::verticalProducerBreakdown:   return "9:16 Producer Breakdown";
        case LP::verticalPolarKaleidoscope:   return "9:16 Polar Kaleidoscope MV";
        case LP::verticalWovenSynthMv:        return "9:16 Woven Synth MV";
        case LP::verticalWinampShorts:        return "9:16 Winamp Retro Shorts";
        case LP::youtubeTypeBeatMv:           return "YouTube 16:9 Type Beat MV";
        case LP::soundcloudBannerStage:       return "SoundCloud Banner Stage";
        case LP::squareAlbumCoverMv:          return "1:1 Square Album Cover MV";
        case LP::vtuberCornerHud:             return "VTuber Corner HUD";
        case LP::twitchBottomRibbon:          return "Twitch Bottom Ribbon";
        case LP::milkdropDualDeck:            return "MilkDrop & Winamp Theater";
        case LP::spectral3dGallery:           return "3D Spectral Art Gallery";
        case LP::wovenNeonStage:              return "Woven Oscilloscope Stage";
        case LP::beatmakerLiveStream:         return "Beatmaker Live Stream";
        case LP::minimalMilkdropBar:          return "MilkDrop + Track Card";
        case LP::fullMilkdropCinema:          return "Full: MilkDrop Cinema";
        case LP::fullMasteringLab:            return "Full: Mastering Reference Lab";
        case LP::fullBeatmakerWall:           return "Full: Beatmaker Command Wall";
        case LP::fullDualVisualStage:         return "Full: Dual Visual Stage";
        case LP::fullBroadcastControl:        return "Full: Broadcast Control Room";
        case LP::fullSoundDesignerWall:       return "Full: Sound Designer Wall";
        case LP::fullLofiRadioLounge:         return "Full: Lo-Fi Radio Lounge";
        case LP::stickBarBeatmaker:           return "Bar: Beatmaker";
        case LP::stickBarMastering:           return "Bar: Mastering";
        case LP::stickBarRadio:               return "Bar: Lo-Fi Radio";
        case LP::stickSideBeatmaker:          return "Side: Beatmaker";
        case LP::stickSideMastering:          return "Side: Mastering";
        case LP::stickSideVisuals:            return "Side: Visuals";
        default:                              return "Custom Layout";
    }
}

static juce::String verticalSlugForLayoutPresetId (int presetId)
{
    using LP = ModuleWorkspace::LayoutPreset;
    switch (static_cast<LP> (presetId))
    {
        case LP::verticalCyberBeat:          return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::cyberBeat).slug;
        case LP::verticalCrtUnderground:     return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::crtUnderground).slug;
        case LP::verticalMinimalVocal:       return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::minimalVocal).slug;
        case LP::verticalFullBleedBeatMv:    return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::fullBleedBeatMv).slug;
        case LP::verticalMilkdropShorts:     return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::milkdropShortsStage).slug;
        case LP::verticalLofiVinyl:          return "vertical_lofi_vinyl_9x16";
        case LP::verticalDjBooth:            return "vertical_dj_booth_9x16";
        case LP::verticalProducerBreakdown:  return "vertical_producer_breakdown_9x16";
        case LP::verticalPolarKaleidoscope:  return "vertical_polar_kaleidoscope_9x16";
        case LP::verticalWovenSynthMv:       return "vertical_woven_synth_mv_9x16";
        case LP::verticalWinampShorts:       return "vertical_winamp_shorts_9x16";
        default:                             return {};
    }
}

static juce::String detectVerticalPresetSlugFromText (const juce::String& raw)
{
    const juce::String t = raw.trim().toLowerCase();
    if (t.isEmpty())
        return {};

    constexpr y2k::preset::VerticalFramePresetId kAllVerticalIds[] = {
        y2k::preset::VerticalFramePresetId::cyberBeat,
        y2k::preset::VerticalFramePresetId::crtUnderground,
        y2k::preset::VerticalFramePresetId::minimalVocal,
        y2k::preset::VerticalFramePresetId::fullBleedBeatMv,
        y2k::preset::VerticalFramePresetId::milkdropShortsStage
    };
    for (const auto id : kAllVerticalIds)
    {
        const auto& meta = y2k::preset::getVerticalFramePresetMeta (id);
        const juce::String slugL   = juce::String (meta.slug).toLowerCase();
        const juce::String titleEn = juce::String (meta.titleEn).toLowerCase();
        const juce::String titleZh = juce::String::fromUTF8 (meta.titleZh).toLowerCase();
        const juce::String shortL  = juce::String (meta.shortTagKey).toLowerCase();
        if ((slugL.isNotEmpty() && t.contains (slugL))
            || (titleEn.isNotEmpty() && (t == titleEn || t.contains (titleEn)))
            || (titleZh.isNotEmpty() && (t == titleZh || t.contains (titleZh)))
            || (shortL.isNotEmpty() && t == shortL))
        {
            return meta.slug;
        }
    }

    if (t.contains ("cyber_beat_9x16") || t.contains ("p08_cyber_beat_9x16"))
        return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::cyberBeat).slug;
    if (t.contains ("crt_underground_9x16") || t.contains ("p08_crt_underground_9x16"))
        return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::crtUnderground).slug;
    if (t.contains ("minimal_vocal_9x16") || t.contains ("p08_minimal_vocal_9x16"))
        return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::minimalVocal).slug;
    if (t.contains ("full_bleed_beat_mv_9x16") || t.contains ("p08_full_bleed_beat_mv_9x16"))
        return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::fullBleedBeatMv).slug;
    if (t.contains ("milkdrop_shorts_stage_9x16") || t.contains ("milkdrop_shorts_9x16"))
        return y2k::preset::getVerticalFramePresetMeta (y2k::preset::VerticalFramePresetId::milkdropShortsStage).slug;

    return {};
}

void Y2KmeterAudioProcessorEditor::applyLayoutPreset (int presetId)
{
    if (workspace == nullptr || isMilkdropExportBusy()) return;
    activeLayoutPresetId_     = presetId;
    activePresetDisplayName_  = layoutPresetDisplayName (presetId);
    activeVerticalPresetSlug_ = verticalSlugForLayoutPresetId (presetId);
    workspace->setActiveLayoutPresetId (presetId);
    y2k::ach::reportLayoutPresetApplied (presetId);
    if (obsGuideDialog_ != nullptr)
        obsGuideDialog_->refreshState();
   #if JUCE_MAC
    if (onWindowGeometryChangeRequested)
        onWindowGeometryChangeRequested();
   #endif

    // ★ v2.9.9 / v3.5.6：伪全屏中切布局预设 → 直接清空伪全屏态标记，避免多余闪跳。
    if (pseudoFullScreen)
    {
        pseudoFullScreen               = false;
        pseudoFullScreenBounds         = {};
       #if JUCE_WINDOWS
        pseudoFullScreenRectPx         = {};
        pseudoFullScreenWorkPx         = {};
        pseudoFullScreenEdgeCheckTicks = 0;
       #endif
        preFullScreenBounds            = {};
        preFullScreenRectPx            = {};
    }

    // bug4：macOS 原生全屏 → 切到"非全屏磁贴预设"时必须先退出全屏。
    //   退出动画是异步的：轮询到真正离开全屏后再重新进入本函数。
   #if JUCE_MAC
    if (! isFullScreenTilePreset (presetId)
        && juce::JUCEApplicationBase::isStandaloneApp())
    {
        if (auto* rw = dynamic_cast<juce::ResizableWindow*> (getTopLevelComponent()))
        {
            if (rw->isFullScreen())
            {
                rw->setFullScreen (false);

                juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> self (this);
                juce::Timer::callAfterDelay (80, [self, presetId] { continueLayoutPresetAfterFullScreenExit (self, presetId, 40); });
                return;
            }
        }
    }
   #endif

    // 切换预设前临时放开双层 constrainer，保证窗口可自由缩放到任意目标尺寸；
    // 预设落地末尾统一由 syncWindowResizeLimits() 回写单一事实源约束。
    relaxWindowResizeLimits();

    // 保存所有 VirtuPet 模块的完整状态（DAW 插件嵌入态切换预设时保留宠物角色、饥饿、血量与好感度）
    juce::Array<juce::ValueTree> virtuPetStates;
    for (int i = 0; i < workspace->getNumModules(); ++i)
    {
        auto* m = workspace->getModule (i);
        if (m->getModuleType() == ModuleType::virtuPet)
            if (auto* t = dynamic_cast<VirtuPetModule*> (m))
                virtuPetStates.add (t->saveModuleSpecificState());
    }

    // 说明：浮动模块不参与本次重建，也不会被 clearAllModules 清掉 ——
    //   脱离态记录与布局槽完全解耦（见 ModuleWorkspace::saveFloatingModulesTree）。
    //   非 stick 预设切换时，Editor 会先把浮动窗口 dock 回 canvas（既有行为）。

    // 先清空现有模块 / 拼豆贴画（clearAllModules 不触发 onLayoutChanged）
    workspace->clearAllModules();

    // 统一归一化 8px 网格磁贴铺排器（相邻模块共享同一网格边，零缝隙、零重叠）
    auto placeNormalizedTiles = [this] (juce::Rectangle<int> canvas, const PresetTile* tiles, int tileCount)
    {
        if (workspace == nullptr || tiles == nullptr || tileCount <= 0)
            return;

        constexpr int kGrid = 8;
        const int xL = ((canvas.getX() + kGrid - 1) / kGrid) * kGrid;
        const int xR = (canvas.getRight()  / kGrid) * kGrid;
        const int yT = ((canvas.getY() + kGrid - 1) / kGrid) * kGrid;
        const int yB = (canvas.getBottom() / kGrid) * kGrid;
        const int usableW = juce::jmax (kGrid, xR - xL);
        const int usableH = juce::jmax (kGrid, yB - yT);

        auto mapX = [&] (float u)
        {
            const int cells = juce::roundToInt ((double) u * (double) usableW / (double) kGrid);
            return juce::jlimit (xL, xR, xL + cells * kGrid);
        };
        auto mapY = [&] (float v)
        {
            const int cells = juce::roundToInt ((double) v * (double) usableH / (double) kGrid);
            return juce::jlimit (yT, yB, yT + cells * kGrid);
        };

        for (int i = 0; i < tileCount; ++i)
        {
            const auto& t = tiles[i];
            auto resolvedType = t.type;
            if (resolvedType == ModuleType::winampPlayer && isPluginHost)
            {
                resolvedType = ModuleType::tempoKey;
            }
            else if (resolvedType == ModuleType::winampPlayer && hasFloatingWinampWindow())
            {
                // Directive 1: If user already had a floating Winamp (possibly with a shaped .wsz/.wmz skin),
                // close the floating host (persisting its playlist!) so the layout preset instantiates it cleanly
                // inside the preset tile and resets it to the unclipped built-in default vector skin!
                std::vector<ModulePanel*> existingFloatingWinamps;
                for (const auto& wnd : floatingWindows_)
                    if (wnd != nullptr)
                        if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->getModuleType() == ModuleType::winampPlayer)
                            existingFloatingWinamps.push_back (hosted);
                for (auto* wMod : existingFloatingWinamps)
                    closeFloatingModule (wMod);
            }
            else if (resolvedType == ModuleType::winampPlayer && hasActiveWinampModule())
            {
                resolvedType = ModuleType::tempoKey;
            }

            auto panel = createModule (resolvedType);
            if (panel == nullptr) continue;

            applyPresetTileParams (*panel, t);

            const int x0 = mapX (t.x0);
            const int y0 = mapY (t.y0);
            const int x1 = mapX (t.x1);
            const int y1 = mapY (t.y1);
            const int maxW = juce::jmax (kGrid, canvas.getRight()  - x0);
            const int maxH = juce::jmax (kGrid, canvas.getBottom() - y0);
            const int w  = juce::jmin (maxW, juce::jmax (panel->getMinWidth(),  x1 - x0));
            const int h  = juce::jmin (maxH, juce::jmax (panel->getMinHeight(), y1 - y0));

            // Directive 1: Automatically reset Winamp to original built-in default vector skin
            // when applying ANY layout preset containing Winamp (prevents shaped skin clipping, preserves playlist!)
            // Also mark dockedInLayout so restart / Stick round-trip preserves the tile on canvas.
            if (auto* md = dynamic_cast<MilkdropModule*> (panel.get()))
                md->setFollowTheme (true, /*recordUndo=*/false);

            if (auto* wa = dynamic_cast<WinampModule*> (panel.get()))
            {
                wa->setDockedInLayout (true);
                wa->resetToBuiltInDefaultSkinForLayoutPreset ({ x0, y0, w, h });
            }

            panel->setBounds (x0, y0, w, h);
            workspace->addModule (std::move (panel), /*autoPosition*/ false);
        }
        workspace->resolveCanvasRowOverlaps (true);
    };

    if (isHorizontalStripPreset (presetId))
    {
        // 横向任务条 / Stick 吸附条预设：铺满屏幕宽度、固定目标高 250px（对齐 8px 网格）
        bool bottomAligned = (presetId == (int) ModuleWorkspace::LayoutPreset::horizontalBottom);
       #if JUCE_WINDOWS
        if (stickActive)
            bottomAligned = (stickEdge == Y2KmeterAudioProcessor::StickEdge::bottom);
        else
            processor.setSavedStickSession (false, bottomAligned
                ? Y2KmeterAudioProcessor::StickEdge::bottom
                : Y2KmeterAudioProcessor::StickEdge::top);
       #endif

        auto* top = getTopLevelComponent();
        if (top == nullptr) top = this;

       #if JUCE_WINDOWS
        Y2KMonitorPx monPx;
        const bool usePxTarget = (top != this)
                                 && ! y2kScreenSimulationActive()
                                 && y2kGetMonitorPxForWindow (top, monPx)
                                 && ! monPx.work.isEmpty();
       #endif

        const auto display = juce::Desktop::getInstance()
                                 .getDisplays()
                                 .getDisplayForPoint (top->getScreenBounds().getCentre());
        const auto userArea = resolveDisplayArea ((display != nullptr) ? display->userArea
                                                                       : juce::Rectangle<int> (1280, 720));
       #if JUCE_WINDOWS
        const int screenW = usePxTarget ? y2kPxToLogical (monPx.work.getWidth(), monPx.scale)
                                        : userArea.getWidth();
       #else
        const int screenW = userArea.getWidth();
       #endif

        constexpr int kHorizontalStripHeight = 250;
        int targetH = kHorizontalStripHeight;

        if (top == this)
        {
            setSize (screenW, targetH);
        }
        else
        {
           #if JUCE_WINDOWS
            if (usePxTarget)
                y2kMoveWindowToRectPx (top, { monPx.work.getX(), monPx.work.getY(),
                                              monPx.work.getWidth(),
                                              y2kLogicalToPx (targetH, monPx.scale) });
            else
           #endif
            top->setBounds (userArea.getX(), userArea.getY(), screenW, targetH);
        }

        const int probeContainerH = (top == this) ? getHeight() : top->getHeight();
        const int probeCanvasH    = workspace->getCanvasArea().getHeight();
        const int overheadH       = probeContainerH - probeCanvasH;

        constexpr int kGridForH = 8;
        const int desiredCanvasRaw = kHorizontalStripHeight - overheadH;
        const int desiredCanvasH   = juce::jmax (kGridForH,
                                                 ((desiredCanvasRaw + kGridForH / 2) / kGridForH) * kGridForH);
        targetH = desiredCanvasH + overheadH;

        if (top == this)
        {
            setSize (screenW, targetH);
        }
        else
        {
           #if JUCE_WINDOWS
            if (usePxTarget)
            {
                const int hPx = y2kLogicalToPx (targetH, monPx.scale);
                const int yPx = bottomAligned ? (monPx.work.getBottom() - hPx)
                                              :  monPx.work.getY();
                y2kMoveWindowToRectPx (top, { monPx.work.getX(), yPx, monPx.work.getWidth(), hPx });
            }
            else
           #endif
            {
                const int targetY = bottomAligned ? (userArea.getBottom() - targetH)
                                                  :  userArea.getY();
                top->setBounds (userArea.getX(), targetY, screenW, targetH);
            }
        }

        const auto spec = resolvePresetSpec (presetId);
        placeNormalizedTiles (workspace->getCanvasArea(), spec.tiles, spec.count);

        if (stickActive)
            workspace->setStickPresetLabel (stripPresetLabel (presetId));
    }
    else if (isVerticalStripPreset (presetId))
    {
        // 竖向侧栏 / 左・右 Stick 吸附侧栏预设：目标宽 360px × 铺满屏幕工作区高度
        bool rightAligned = (presetId == (int) ModuleWorkspace::LayoutPreset::verticalRight);
       #if JUCE_WINDOWS
        if (stickActive)
            rightAligned = (stickEdge == Y2KmeterAudioProcessor::StickEdge::right);
        else
            processor.setSavedStickSession (false, rightAligned
                ? Y2KmeterAudioProcessor::StickEdge::right
                : Y2KmeterAudioProcessor::StickEdge::left);
       #endif

        auto* top = getTopLevelComponent();
        if (top == nullptr) top = this;

       #if JUCE_WINDOWS
        Y2KMonitorPx monPx;
        const bool usePxTarget = (top != this)
                                 && ! y2kScreenSimulationActive()
                                 && y2kGetMonitorPxForWindow (top, monPx)
                                 && ! monPx.work.isEmpty();
       #endif

        const auto display = juce::Desktop::getInstance()
                                 .getDisplays()
                                 .getDisplayForPoint (top->getScreenBounds().getCentre());
        const auto userArea = resolveDisplayArea ((display != nullptr) ? display->userArea
                                                                       : juce::Rectangle<int> (1280, 720));
       #if JUCE_WINDOWS
        const int screenH = usePxTarget ? y2kPxToLogical (monPx.work.getHeight(), monPx.scale)
                                        : userArea.getHeight();
       #else
        const int screenH = userArea.getHeight();
       #endif

        constexpr int kVerticalStripWidth = 360;
        int targetW = kVerticalStripWidth;

        if (top == this)
        {
            setSize (targetW, screenH);
        }
        else
        {
           #if JUCE_WINDOWS
            if (usePxTarget)
            {
                const int wPx = y2kLogicalToPx (targetW, monPx.scale);
                const int xPx = rightAligned ? (monPx.work.getRight() - wPx) : monPx.work.getX();
                y2kMoveWindowToRectPx (top, { xPx, monPx.work.getY(), wPx, monPx.work.getHeight() });
            }
            else
           #endif
            {
                const int targetX = rightAligned ? (userArea.getRight() - targetW) : userArea.getX();
                top->setBounds (targetX, userArea.getY(), targetW, screenH);
            }
        }

        const int probeContainerW = (top == this) ? getWidth() : top->getWidth();
        const int probeCanvasW    = workspace->getCanvasArea().getWidth();
        const int overheadW       = probeContainerW - probeCanvasW;

        constexpr int kGridForW = 8;
        const int desiredCanvasRaw = kVerticalStripWidth - overheadW;
        const int desiredCanvasW   = juce::jmax (kGridForW,
                                                 ((desiredCanvasRaw + kGridForW / 2) / kGridForW) * kGridForW);
        targetW = desiredCanvasW + overheadW;

        if (top == this)
        {
            setSize (targetW, screenH);
        }
        else
        {
           #if JUCE_WINDOWS
            if (usePxTarget)
            {
                const int wPx = y2kLogicalToPx (targetW, monPx.scale);
                const int xPx = rightAligned ? (monPx.work.getRight() - wPx) : monPx.work.getX();
                y2kMoveWindowToRectPx (top, { xPx, monPx.work.getY(), wPx, monPx.work.getHeight() });
            }
            else
           #endif
            {
                const int targetX = rightAligned ? (userArea.getRight() - targetW) : userArea.getX();
                top->setBounds (targetX, userArea.getY(), targetW, screenH);
            }
        }

        const auto spec = resolvePresetSpec (presetId);
        placeNormalizedTiles (workspace->getCanvasArea(), spec.tiles, spec.count);

        if (stickActive)
            workspace->setStickPresetLabel (stripPresetLabel (presetId));
    }
    else if (presetId == (int) ModuleWorkspace::LayoutPreset::verticalCyberBeat
          || presetId == (int) ModuleWorkspace::LayoutPreset::verticalCrtUnderground
          || presetId == (int) ModuleWorkspace::LayoutPreset::verticalMinimalVocal
          || presetId == (int) ModuleWorkspace::LayoutPreset::verticalFullBleedBeatMv
          || presetId == (int) ModuleWorkspace::LayoutPreset::verticalMilkdropShorts)
    {
        const auto vId = (presetId == (int) ModuleWorkspace::LayoutPreset::verticalCrtUnderground)
                             ? y2k::preset::VerticalFramePresetId::crtUnderground
                       : (presetId == (int) ModuleWorkspace::LayoutPreset::verticalMinimalVocal)
                             ? y2k::preset::VerticalFramePresetId::minimalVocal
                       : (presetId == (int) ModuleWorkspace::LayoutPreset::verticalFullBleedBeatMv)
                             ? y2k::preset::VerticalFramePresetId::fullBleedBeatMv
                       : (presetId == (int) ModuleWorkspace::LayoutPreset::verticalMilkdropShorts)
                             ? y2k::preset::VerticalFramePresetId::milkdropShortsStage
                             : y2k::preset::VerticalFramePresetId::cyberBeat;
        const auto& meta = y2k::preset::getVerticalFramePresetMeta (vId);
        activePresetDisplayName_ = meta.titleEn;

        // 9:16 竖屏录屏框同样严格遵守「预设只改布局」原则：
        //   只调整窗口尺寸与模块瓦片排布，绝不擅自改动用户当前主题色、皮肤、背景模式或底栏显示状态！
        auto* top = getTopLevelComponent();
        if (top == nullptr) top = this;
        const auto display  = juce::Desktop::getInstance().getDisplays().getDisplayForPoint (top->getScreenBounds().getCentre());
        const auto userArea = resolveDisplayArea ((display != nullptr) ? display->userArea
                                                                       : juce::Rectangle<int> (1920, 1040));
        const int chromeH = isChromeVisible() ? getChromeHeightPx() : 0;
        const auto targetWin = y2k::preset::computeAdaptive9x16WindowBounds (userArea, chromeH, 1920);
        const auto canvas = resizeToTargetCanvas (targetWin.getWidth(), targetWin.getHeight());

        std::vector<PresetTile> tiles;
        tiles.reserve (meta.tiles.size());
        for (const auto& vt : meta.tiles)
            tiles.push_back ({ vt.type, vt.x0, vt.y0, vt.x1, vt.y1, vt.k1, vt.v1, vt.k2, vt.v2, vt.k3, vt.v3, vt.k4, vt.v4 });
        placeNormalizedTiles (canvas, tiles.data(), (int) tiles.size());
    }
    else if (isFullScreenTilePreset (presetId))
    {
        applyFullScreenTilePreset (presetId);
    }
    else
    {
        // 所有窗口化预设（含 72..77 扩展 9:16 竖屏录屏框与其余窗口化预设）：
        // 扩展 9:16 预设统一走 computeAdaptive9x16WindowBounds，杜绝在 1080p/150% DPI 屏幕下纵向裁切！
        const auto spec = resolvePresetSpec (presetId);
        int tgtW = (spec.targetW > 0) ? spec.targetW : 1120;
        int tgtH = (spec.targetH > 0) ? spec.targetH : 680;
        if (spec.targetW == 540 && spec.targetH == 960)
        {
            auto* top = getTopLevelComponent();
            if (top == nullptr) top = this;
            const auto display  = juce::Desktop::getInstance().getDisplays().getDisplayForPoint (top->getScreenBounds().getCentre());
            const auto userArea = resolveDisplayArea ((display != nullptr) ? display->userArea
                                                                           : juce::Rectangle<int> (1920, 1040));
            const int chromeH = isChromeVisible() ? getChromeHeightPx() : 0;
            const auto targetWin = y2k::preset::computeAdaptive9x16WindowBounds (userArea, chromeH, 1920);
            tgtW = targetWin.getWidth();
            tgtH = targetWin.getHeight();
        }
        const auto canvas = resizeToTargetCanvas (tgtW, tgtH);
        placeNormalizedTiles (canvas, spec.tiles, spec.count);
    }

    // 重新添加已存在的嵌入态 VirtuPet 模块到 canvas 右下角（VirtuPet 与所有布局预设完全解耦：
    // 预设本身永不主动添加桌宠，切换任何预设包括 9:16 竖屏预设也绝不删除用户已有的桌宠）
    for (const auto& state : virtuPetStates)
    {
        std::unique_ptr<VirtuPetModule> virtuPet;
        if (state.isValid())
        {
            const VirtuPetModule::ScopedDeferInitialRoleLoad deferPetLoad;
            virtuPet = std::make_unique<VirtuPetModule>();
            virtuPet->restoreModuleSpecificState (state);
        }
        else
        {
            virtuPet = std::make_unique<VirtuPetModule>();
        }

        const auto canvas = workspace->getCanvasArea();
        constexpr int padding = 8;
        const int petW = virtuPet->getDefaultWidth();
        const int petH = virtuPet->getDefaultHeight();
        virtuPet->setBounds (canvas.getRight()  - petW - padding,
                               canvas.getBottom() - petH - padding,
                               petW, petH);
        workspace->addModule (std::move (virtuPet), false);
    }

    // 手动回写布局到 Processor（clearAllModules + 批量 addModule 会触发多次
    // onLayoutChanged，我们在这里统一再写一次确保最终态被持久化）
    //   · v2.8.5：写入当前活动槽（stick 期间 = 对应的 T/B 槽）
    persistCurrentLayoutToProcessor();

#if JUCE_WINDOWS
    // stick 态重置布局后：条高/侧栏宽或窗口位置可能被预设流程调整过，立即把 AppBar
    //   占位与窗口重新对齐；随后由 syncWindowResizeLimits() 统一收口尺寸约束。
    if (stickActive)
        redockStickAfterGeometryChange();
#endif

    // 统一收口窗口尺寸约束（Stick 态自动锁定固定轴；其余全部预设共享统一底限与上限）
    syncWindowResizeLimits();

    // 同步当前工作区是否含有嵌入态 Milkdrop（从含脱离 Milkdrop 的布局切到无 Milkdrop 预设时同步清零标志）
    const bool hasEmbeddedMd = hasEmbeddedMilkdropModule();
    milkdrop_has_module_in_editor_.store (hasEmbeddedMd, std::memory_order_release);
    if (hasEmbeddedMd)
        RequestGlFrame();

    // ------------------------------------------------------------------
    // 修复：切换预设（特别是预设 2）后顶层窗口的 alwaysOnTop 会"显示按下但
    // 实际不置顶"的 bug。根因：
    //   · 预设 2 会通过 top->setBounds(...) 大幅改变顶层窗口，Windows 在某些
    //     情况下会把 HWND_TOPMOST 丢掉；
    //   · 但 JUCE Component::setAlwaysOnTop 有早退优化：
    //       if (shouldStayOnTop != flags.alwaysOnTopFlag) { ... }
    //     当我们再次调用 setAlwaysOnTop(true) 时，内部 flag 仍是 true，
    //     方法会直接 return，OS 层的 TopMost 位就不会被重新打上。
    //   · 用户"按两下 pin 按钮"能恢复，就是先 false 再 true 绕开了早退。
    // 解决：这里在布局变更后显式做一次 false→true（仅在当前是置顶态时），
    //      强制让 peer 重新应用 HWND_TOPMOST。
    // ------------------------------------------------------------------
    if (alwaysOnTopActive)
        setAlwaysOnTopActive (true);
}

// ----------------------------------------------------------
// 全屏磁贴预设（14/15/16）
//   · 窗口几何与 Preset 10 (Only Milkdrop) 一致：Windows 铺满 userArea
//     （物理口径 rcWork，兼容混合 DPI），macOS 铺满 totalArea 后进入原生
//     全屏；resizeLimits 锁死到全屏尺寸。
//   · 模块按静态表的参考画布（2560×1328）归一化映射到实际 canvas，边界
//     统一吸附到 8px 网格 → 相邻模块共享同一条边界，密排无缝隙。
//   · 只调用 createModule()：每个模块保持自己独立的默认设置，不套用存档
//     里的颜色 / 缩放 / Milkdrop 预设等任何内部状态。
//     唯一例外：静态表里 tile.mode >= 0 的磁贴会显式套用显示模式
//     （波形 / X-Y / 李萨如、左 / 右 / 双声道、PAN / MONO、Classic / Sharp），
//     因为同一预设里同类模块原本就用了不同模式，丢掉就会几块画面重复。
// ----------------------------------------------------------
void Y2KmeterAudioProcessorEditor::applyFullScreenTilePreset (int presetId)
{
    if (workspace == nullptr) return;

    const auto spec = resolvePresetSpec (presetId);
    if (spec.tiles == nullptr || spec.count <= 0) return;

    auto* top = getTopLevelComponent();
    if (top == nullptr) top = this;

   #if JUCE_WINDOWS
    Y2KMonitorPx monPx;
    const bool usePxTarget = (top != this)
                             && ! y2kScreenSimulationActive()
                             && y2kGetMonitorPxForWindow (top, monPx)
                             && ! monPx.work.isEmpty();
    const auto safeWorkPx = usePxTarget ? y2kComputeSafePseudoFullScreenRectPx (monPx)
                                        : juce::Rectangle<int>{};
   #endif

    const auto display = juce::Desktop::getInstance()
                             .getDisplays()
                             .getDisplayForPoint (top->getScreenBounds().getCentre());
   #if JUCE_MAC
    // 透明 / 透明穿底保护：原生全屏 Space 背后无其他程序可透出（纯黑），
    //   透明背景下改为铺满 userArea（让开菜单栏与 Dock），且不进入原生全屏。
    const bool macBackdropSafe = PinkXP::isTransparentBackdrop();
    const auto realArea = (display != nullptr) ? (macBackdropSafe ? display->userArea : display->totalArea)
                                               : juce::Rectangle<int> (1280, 720);
   #else
    auto realArea = (display != nullptr) ? display->userArea
                                         : juce::Rectangle<int> (1280, 720);
   #if JUCE_WINDOWS
    if (! usePxTarget && ! y2kScreenSimulationActive() && display != nullptr
        && realArea.contains (display->totalArea) && realArea.getHeight() > 2)
        realArea = realArea.withTrimmedBottom (1);
   #endif
   #endif
    const auto area = resolveDisplayArea (realArea);
   #if JUCE_WINDOWS
    const int screenW = usePxTarget ? y2kPxToLogical (safeWorkPx.getWidth(),  monPx.scale) : area.getWidth();
    const int screenH = usePxTarget ? y2kPxToLogical (safeWorkPx.getHeight(), monPx.scale) : area.getHeight();
   #else
    const int screenW = area.getWidth();
    const int screenH = area.getHeight();
   #endif

    relaxWindowResizeLimits();

    if (top == this)
        setSize (screenW, screenH);
    else
    {
       #if JUCE_WINDOWS
        if (usePxTarget && ! safeWorkPx.isEmpty())
            y2kMoveWindowToRectPx (top, safeWorkPx);
        else
       #endif
        top->setBounds (area.getX(), area.getY(), screenW, screenH);
       #if JUCE_WINDOWS
        y2kReapplyDwmTransparencyIfActive (top);
       #endif
    }

    // v3.5.6：全屏磁贴预设仅负责把窗口铺满显示器工作区，不再暗中锁死边框 resizeLimits；
    // 统一沿用普通态可自由拖拽的底限/上限（需要锁定时由用户显式点击标题栏 L 按钮）。
    syncWindowResizeLimits();
   #if JUCE_WINDOWS
    // 防止 syncWindowResizeLimits() 的逻辑坐标 setBoundsConstrained 在 125%/150%/175% 非整数 DPI 下
    // 将 1 物理像素防 FSO 缩进四舍五入回整屏物理尺寸（误触 Windows 真全屏 FSO）。
    if (top != this && usePxTarget && ! safeWorkPx.isEmpty())
    {
        if (y2kGetWindowRectPx (top) != safeWorkPx)
            y2kMoveWindowToRectPx (top, safeWorkPx);
        y2kReapplyDwmTransparencyIfActive (top);
    }
   #endif

    const auto canvas = workspace->getCanvasArea();
    constexpr int kGrid = 8;

    const int xL = ((canvas.getX() + kGrid - 1) / kGrid) * kGrid;
    const int xR = (canvas.getRight()  / kGrid) * kGrid;
    const int yT = ((canvas.getY() + kGrid - 1) / kGrid) * kGrid;
    const int yB = (canvas.getBottom() / kGrid) * kGrid;
    const int usableW = juce::jmax (kGrid, xR - xL);
    const int usableH = juce::jmax (kGrid, yB - yT);

    auto mapX = [&] (float u)
    {
        const int cells = juce::roundToInt ((double) u * (double) usableW / (double) kGrid);
        return juce::jlimit (xL, xR, xL + cells * kGrid);
    };
    auto mapY = [&] (float v)
    {
        const int cells = juce::roundToInt ((double) v * (double) usableH / (double) kGrid);
        return juce::jlimit (yT, yB, yT + cells * kGrid);
    };

    for (int i = 0; i < spec.count; ++i)
    {
        const auto& t = spec.tiles[i];
        auto panel = createModule (t.type);
        if (panel == nullptr) continue;

        applyPresetTileParams (*panel, t);

        if (auto* md = dynamic_cast<MilkdropModule*> (panel.get()))
            md->setFollowTheme (true, /*recordUndo=*/false);

        const int x0 = mapX (t.x0);
        const int y0 = mapY (t.y0);
        const int x1 = mapX (t.x1);
        const int y1 = mapY (t.y1);
        const int maxW = juce::jmax (kGrid, canvas.getRight()  - x0);
        const int maxH = juce::jmax (kGrid, canvas.getBottom() - y0);
        const int w  = juce::jmin (maxW, juce::jmax (panel->getMinWidth(),  x1 - x0));
        const int h  = juce::jmin (maxH, juce::jmax (panel->getMinHeight(), y1 - y0));
        panel->setBounds (x0, y0, w, h);
        workspace->addModule (std::move (panel), false);
    }

   #if JUCE_MAC
    if (juce::JUCEApplicationBase::isStandaloneApp() && ! macBackdropSafe)
        if (auto* rw = dynamic_cast<juce::ResizableWindow*> (top))
            rw->setFullScreen (true);
   #endif
}

// bug4：等待 macOS 退出原生全屏（异步动画）后重新应用预设。
//   triesLeft × 80ms ≈ 最长 3.2s 的等待，覆盖系统动画 / 慢机器。
void Y2KmeterAudioProcessorEditor::continueLayoutPresetAfterFullScreenExit (
    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> self,
    int presetId, int triesLeft)
{
    if (self == nullptr)
        return;

    if (auto* rw = dynamic_cast<juce::ResizableWindow*> (self->getTopLevelComponent()))
        if (rw->isFullScreen() && triesLeft > 0)
        {
            juce::Timer::callAfterDelay (80, [self, presetId, triesLeft]
            {
                continueLayoutPresetAfterFullScreenExit (self, presetId, triesLeft - 1);
            });
            return;
        }

    self->applyLayoutPreset (presetId);
}

// ----------------------------------------------------------
// 布局预设辅助：把顶层窗口调整到目标尺寸并返回对齐后的 canvas
//   · 居中于当前屏幕 userArea（standalone）或仅调整 Editor 尺寸（插件）
//   · 放开 resizeLimits 后先试探 setSize/setBounds，反推 overheadH，
//     再把目标高度对齐到 8px 网格并锁定 resizeLimits
// ----------------------------------------------------------
juce::Rectangle<int> Y2KmeterAudioProcessorEditor::resizeToTargetCanvas (int targetW, int targetH)
{
    auto* top = getTopLevelComponent();
    if (top == nullptr) top = this;

   #if JUCE_WINDOWS
    Y2KMonitorPx monPx;
    const bool usePxTarget = (top != this)
                             && ! y2kScreenSimulationActive()
                             && y2kGetMonitorPxForWindow (top, monPx)
                             && ! monPx.work.isEmpty();
   #endif

    const auto display = juce::Desktop::getInstance()
                             .getDisplays()
                             .getDisplayForPoint (top->getScreenBounds().getCentre());
    const auto userArea = resolveDisplayArea ((display != nullptr) ? display->userArea
                                                                   : juce::Rectangle<int> (1280, 720));

   #if JUCE_WINDOWS
    const int workW = usePxTarget ? y2kPxToLogical (monPx.work.getWidth(),  monPx.scale)
                                  : userArea.getWidth();
    const int workH = usePxTarget ? y2kPxToLogical (monPx.work.getHeight(), monPx.scale)
                                  : userArea.getHeight();
   #else
    const int workW = userArea.getWidth();
    const int workH = userArea.getHeight();
   #endif

    // 目标尺寸不超过屏幕可用区，并居中放置
    const int w = juce::jmax (240, juce::jmin (targetW, workW));
    const int h = juce::jmax (120, juce::jmin (targetH, workH));

    auto moveTopToCentered = [&] (int winW, int winH)
    {
        if (top == this)
        {
            setSize (winW, winH);
            return;
        }
       #if JUCE_WINDOWS
        if (usePxTarget)
        {
            const int wPx = juce::jmin (monPx.work.getWidth(),  juce::jmax (1, y2kLogicalToPx (winW, monPx.scale)));
            const int hPx = juce::jmin (monPx.work.getHeight(), juce::jmax (1, y2kLogicalToPx (winH, monPx.scale)));
            const int xPx = monPx.work.getX() + (monPx.work.getWidth()  - wPx) / 2;
            const int yPx = monPx.work.getY() + (monPx.work.getHeight() - hPx) / 2;
            if (y2kMoveWindowToRectPx (top, { xPx, yPx, wPx, hPx }))
            {
                y2kReapplyDwmTransparencyIfActive (top);
                return;
            }
        }
       #endif
        const int targetX = userArea.getX() + (userArea.getWidth()  - winW) / 2;
        const int targetY = userArea.getY() + (userArea.getHeight() - winH) / 2;
        top->setBounds (targetX, targetY, winW, winH);
       #if JUCE_WINDOWS
        y2kReapplyDwmTransparencyIfActive (top);
       #endif
    };

    // 第 0 步：先临时放宽 Editor 与顶层 ResizableWindow 的尺寸限制，避免试探/缩窗被夹住
    relaxWindowResizeLimits();

    // 第 1 步：试探布局（standalone 居中调整顶层窗口；插件模式直接 setSize）
    moveTopToCentered (w, h);

    // 第 2 步：反推"顶层窗口高度里不属于 canvas 的部分"
    const int probeContainerH = (top == this) ? getHeight() : top->getHeight();
    const int probeCanvasH    = workspace->getCanvasArea().getHeight();
    const int overheadH       = probeContainerH - probeCanvasH;

    // 第 3 步：把目标高度对齐到 8px 网格
    constexpr int kGrid = 8;
    const int desiredCanvasH = juce::jmax (kGrid,
                                           ((h - overheadH + kGrid / 2) / kGrid) * kGrid);
    const int alignedH = juce::jmin (workH, desiredCanvasH + overheadH);

    // 第 4 步：在宽松约束下应用最终窗口尺寸
    moveTopToCentered (w, alignedH);

    // 第 5 步：回写统一窗口尺寸约束（所有预设共享一致底限与上限）
    syncWindowResizeLimits();

    return workspace->getCanvasArea();
}

// ----------------------------------------------------------
// 布局预设辅助：在 canvas 内横向摆放一行模块（加权宽度 + 网格对齐）
//   · ratios 为 nullptr 时均分；否则按 ratios[i] / sum(ratios) 分配宽度
//   · 所有模块左边界从 canvas 网格对齐点开始，密排占满整行
//   · 返回该行的实际底部 Y
// ----------------------------------------------------------
int Y2KmeterAudioProcessorEditor::placeModuleRow (juce::Rectangle<int> canvas,
                                                  int rowY, int rowH,
                                                  const ModuleType* order, int count,
                                                  const float* ratios)
{
    constexpr int kGrid = 8;
    auto ceilToGrid  = [kGrid] (int v) { return ((v + kGrid - 1) / kGrid) * kGrid; };
    auto floorToGrid = [kGrid] (int v) { return (v / kGrid) * kGrid; };

    const int x0 = ceilToGrid  (canvas.getX());
    const int y0 = ceilToGrid  (rowY);
    const int xR = floorToGrid (canvas.getRight());
    const int yB = floorToGrid (canvas.getBottom());

    const int usableW = juce::jmax (kGrid * count, xR - x0);
    const int rowHGrid = juce::jmax (kGrid, (rowH / kGrid) * kGrid);
    const int usableH = juce::jmax (kGrid, juce::jmin (rowHGrid, yB - y0));

    const int totalCells = usableW / kGrid;

    // 计算每个模块分配的网格小格数（按加权比例）
    float totalRatio = 0.0f;
    for (int i = 0; i < count; ++i)
        totalRatio += (ratios != nullptr) ? ratios[i] : 1.0f;

    juce::Array<int> cellsForModule;
    cellsForModule.resize (count);
    int cellsAllocated = 0;
    for (int i = 0; i < count; ++i)
    {
        const float ratio = (ratios != nullptr) ? ratios[i] : 1.0f;
        int cells = (int) std::round ((float) totalCells * ratio / totalRatio);
        cells = juce::jmax (1, cells);
        cellsForModule.set (i, cells);
        cellsAllocated += cells;
    }
    // 最后一个模块消纳舍入误差
    cellsForModule.set (count - 1,
                        cellsForModule[count - 1] + (totalCells - cellsAllocated));

    const int slotH = juce::jmax (80, usableH);

    int curX = x0;
    for (int i = 0; i < count; ++i)
    {
        auto panel = createModule (order[i]);
        if (panel == nullptr)
        {
            curX += cellsForModule[i] * kGrid;
            continue;
        }

        const int slotW = cellsForModule[i] * kGrid;
        const int w = juce::jmax (panel->getMinWidth(),  slotW);
        const int h = juce::jmax (panel->getMinHeight(), slotH);
        panel->setBounds (curX, y0, w, h);
        workspace->addModule (std::move (panel), /*autoPosition*/ false);

        curX += slotW;
    }

    return y0 + slotH;
}

// ----------------------------------------------------------
// 工厂方法
// ----------------------------------------------------------
std::unique_ptr<ModulePanel> Y2KmeterAudioProcessorEditor::createModule(ModuleType type)
{
    // v3.1：退役类型（lufs_realtime / true_peak / oscilloscope_wave / phase_correlation /
    //   phase_balance / dynamics_* ）统一在这里换成存活类型，并把"旧外观种子"喂给新模块。
    //   旧存档、旧布局预设、全屏 tile 表都经过这个唯一漏斗，所以无需逐个改写。
    if (isRetiredModuleType (type))
    {
        juce::ValueTree seed;
        const auto survivor = resolveRetiredModuleType (type, seed);
        auto panel = createModule (survivor);
        if (panel != nullptr && seed.isValid())
            panel->restoreModuleSpecificState (seed);
        return panel;
    }

    auto wireGlRequester = [this] (std::unique_ptr<ModulePanel> panel) -> std::unique_ptr<ModulePanel>
    {
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (panel.get()))
        {
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
            gmod->setGlFrameRequester ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                    ed->RequestGlFrame();
            });
           #if JUCE_WINDOWS
            gmod->setGlHostAvailable (! GlDirectRenderer::isGloballyDisabled());
           #else
            gmod->setGlHostAvailable ((isPluginHost || ! PinkXP::isTransparentBackdrop())
                                      && ! GlDirectRenderer::isGloballyDisabled());
           #endif
        }
        return panel;
    };

    auto created = [&]() -> std::unique_ptr<ModulePanel>
    {
    switch (type)
    {
        case ModuleType::loudness:
            return std::make_unique<LoudnessModule>(processor.getAnalyserHub());
        case ModuleType::oscilloscope:
            return wireGlRequester (std::make_unique<OscilloscopeModule>(processor.getAnalyserHub()));
        case ModuleType::spectrum:
            return wireGlRequester (std::make_unique<SpectrumModule>(processor.getAnalyserHub()));
        case ModuleType::phase:
            return wireGlRequester (std::make_unique<PhaseModule>(processor.getAnalyserHub()));
        case ModuleType::dynamics:
            return std::make_unique<DynamicsModule>(processor.getAnalyserHub());

        case ModuleType::waveform:
            return wireGlRequester (std::make_unique<WaveformModule>(processor.getAnalyserHub()));

        case ModuleType::wovenScope:
            return wireGlRequester (std::make_unique<WovenScopeModule>(processor.getAnalyserHub()));

        case ModuleType::harmonicRoll:
            return wireGlRequester (std::make_unique<HarmonicRollModule>(processor.getAnalyserHub()));

        case ModuleType::visualStage:
            return wireGlRequester (std::make_unique<VisualStageModule>(processor.getAnalyserHub()));

        case ModuleType::vuMeter:
            return std::make_unique<VuMeterModule>(processor.getAnalyserHub());

        case ModuleType::spectrogram:
            return wireGlRequester (std::make_unique<SpectrogramModule>(processor.getAnalyserHub()));

        case ModuleType::spectrogram3d:
            return wireGlRequester (std::make_unique<Spectrogram3DModule>(processor.getAnalyserHub()));

        case ModuleType::stereoField:
            return wireGlRequester (std::make_unique<StereoFieldModule>(processor.getAnalyserHub()));

        case ModuleType::stereoMap:
            return wireGlRequester (std::make_unique<StereoMapModule>(processor.getAnalyserHub()));

        case ModuleType::virtuPet:
            return std::make_unique<VirtuPetModule>();

        case ModuleType::milkdrop:
            if (workspace == nullptr || ! workspace->isBuildingHoverPreview())
            {
                // 纵深防御：libprojectM / GLEW 全局仅允许单渲染实例。
                // 若在撤回（Ctrl+Z）、退出 Stick 或重载布局创建嵌入态 Milkdrop 时仍残留浮动 Milkdrop，
                // 或残留 milkdrop_renderer_suspended_ 挂起标志，立即清理并重载 GLEW 恢复 Editor 渲染权，
                // 彻底杜绝任何路径下嵌入态 Milkdrop 因挂起标志残留而卡死。
                if (! floatingWindows_.empty())
                {
                    std::vector<ModulePanel*> staleFloatingMilks;
                    for (const auto& wnd : floatingWindows_)
                        if (wnd != nullptr)
                            if (auto* c = wnd->getHostedModule(); c != nullptr && c->getModuleType() == ModuleType::milkdrop)
                                staleFloatingMilks.push_back (c);
                    for (auto* m : staleFloatingMilks)
                        closeFloatingModule (m);
                }
                if (floating_milkdrop_count_ == 0
                    && milkdrop_renderer_suspended_.load (std::memory_order_acquire))
                {
                   #if defined(_WIN32)
                    projectm_api::Api::instance().reload();
                   #endif
                    milkdrop_renderer_suspended_.store (false, std::memory_order_release);
                }

                milkdrop_has_module_in_editor_.store (true, std::memory_order_release);
                if (! milkdrop_presets_ready_.load (std::memory_order_acquire))
                    startMilkdropPresetScanAsync (milkdrop_use_like_library_.load (std::memory_order_acquire));
                RequestGlFrame();
            }
            return std::make_unique<MilkdropModule>(&processor.getAnalyserHub(), this);

        case ModuleType::tempoKey:
            return std::make_unique<TempoKeyModule>(processor.getAnalyserHub());

        case ModuleType::recorder:
        {
            auto rec = std::make_unique<RecorderModule>(processor.getAnalyserHub());
            rec->setExportMvEnabled (! isPluginHost);
            return rec;
        }

        case ModuleType::systemMonitor:
            return std::make_unique<SystemMonitorModule>();

        case ModuleType::utility:
            return std::make_unique<UtilityModule> (isPluginHost);

        case ModuleType::winampPlayer:
            // Standalone-only module: never instantiate inside VST3/AU plugin hosts
            if (isPluginHost)
                return nullptr;
            if (workspace != nullptr && workspace->isBuildingHoverPreview())
            {
                WinampModule::ScopedPreviewMode previewGuard;
                return std::make_unique<WinampModule>();
            }
            return std::make_unique<WinampModule>();

        case ModuleType::trackCard:
        {
            auto mod = std::make_unique<TrackCardModule> (processor.getAnalyserHub(), isPluginHost);
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
            mod->playheadProvider = [safeEd]() -> HostPlayheadSnapshot
            {
                if (auto* ed = safeEd.getComponent())
                    return ed->processor.getHostPlayheadSnapshot();
                return {};
            };
            return mod;
        }

        default:
            jassertfalse; // 暂未实现
            return nullptr;

    }
    }();
    if (created != nullptr)
        created->captureFactoryParamDefaultsIfNeeded();
    return created;
}

// ============================================================
// 插件模式（VST3 / AU / AAX）下的预设 Save —— 把当前 Processor state
// 打包成一个与 Standalone 完全兼容的 <PROPERTIES> XML 文件
//
// 文件结构（与 JUCE PropertiesFile 在磁盘上的 XML 格式对齐）：
//   <?xml version="1.0" ...?>
//   <PROPERTIES>
//     <VALUE name="filterState" val="BASE64(processor state binary)"/>
//   </PROPERTIES>
//
// 这样：
//   · 用户在 VST3 里 Save 出来的 .settings，Standalone 下次启动时 Load
//     能原样恢复（Standalone 的 reloadPluginState 会读 filterState）；
//   · Standalone 里 Save 出来的 .settings，VST3 这边 Load 也能正确解析
//     （loadStateFromSettingsFile 会识别同样的 <PROPERTIES>/filterState 结构）。
//
// 注：插件模式下我们**有意不**写入主题 / 窗口 bounds / 音频源 等 Standalone
// 专属字段 —— 这些在 VST3 场景下的语义与 Standalone 完全不同（窗口由宿主管、
// 主题由插件内独立持久化）。如果用户用 VST3 存的文件里缺这些键，Standalone
// 首次 Load 时会按其默认值兜底，不会报错。
// ============================================================
void Y2KmeterAudioProcessorEditor::saveStateAsSettingsFile (const juce::File& dest)
{
    // 1) 先把"当前 workspace 的实时布局"回写到 Processor，保证 getStateInformation
    //    拿到的是用户眼睛看到的最新状态（onLayoutChanged 是异步节流的，不能指望
    //    点击 Save 的那一瞬间刚好已经被刷到 Processor）
    if (workspace != nullptr)
        persistCurrentLayoutToProcessor();

    // 2) 导出 Processor state（内部是 XML 的二进制化形式）
    juce::MemoryBlock stateBlock;
    processor.getStateInformation (stateBlock);

    // 3) 构造 <PROPERTIES> 根节点 + 一个 filterState VALUE 子节点（base64）
    juce::XmlElement props ("PROPERTIES");
    auto* v = props.createNewChildElement ("VALUE");
    v->setAttribute ("name", "filterState");
    v->setAttribute ("val",  stateBlock.toBase64Encoding());

    // 4) 原子化写入目标文件（先写 TempFile，成功后 rename；避免半截文件）
    dest.getParentDirectory().createDirectory();
    juce::TemporaryFile tmp (dest);
    if (! props.writeTo (tmp.getFile()))
    {
        DBG ("saveStateAsSettingsFile: write temp failed");
        return;
    }
    if (! tmp.overwriteTargetFileWithTemporary())
    {
        DBG ("saveStateAsSettingsFile: replace failed → " + dest.getFullPathName());
    }
}

// ============================================================
// 插件模式下的预设 Load —— 把用户选择的 .settings 文件解析出 Processor state
// 并就地热重载（不重启宿主）。容错三种来源：
//   a) Standalone / 本 Save 写出的 <PROPERTIES> + filterState (base64) 结构；
//   b) 裸 <PBEQ_State ...> XML（即 Processor::getStateInformation 的原生 XML 形态）；
//   c) 裸 <PBEQ_Layout ...> XML（仅包含布局，无其他元信息）。
// 优先级 a > b > c。任一成功即可。
// ============================================================
void Y2KmeterAudioProcessorEditor::loadStateFromSettingsFile (const juce::File& src)
{
    if (! src.existsAsFile()) return;

    // Route .y2kpalette / Workshop manifest archives cleanly through hotLoadLocalArchiveFile
    const auto ext = src.getFileExtension().toLowerCase();
    if (ext == ".y2kpalette"
        || src.getFileName().equalsIgnoreCase ("manifest.json")
        || src.getFileName().equalsIgnoreCase ("payload.xml"))
    {
        juce::String err;
        hotLoadLocalArchiveFile (src, err);
        return;
    }

    auto xml = juce::parseXML (src);
    if (xml == nullptr)
    {
        DBG ("loadStateFromSettingsFile: not a valid XML → " + src.getFullPathName());
        return;
    }

    auto finalizeAfterSettingsReload = [this]()
    {
        if (isPluginHost)
        {
            // DAW plugin hosts cannot spawn top-level floating windows; purge unreachable
            // Standalone floating records (e.g. floating Milkdrop/Winamp/VirtuPet) so they never
            // lock out Milkdrop in the Add Menu or persist dead state into DAW sessions.
            if (workspace != nullptr)
                workspace->restoreFloatingModuleStates ({});
            processor.setSavedFloatingModulesXml ({});
            applyLayoutLocked (false, false);
        }
        else
        {
            restoreFloatingWindowsFromWorkspace();
        }

        if (workspace != nullptr)
            processor.setAnalysisInputGainDb (workspace->getInputGainDb());

        milkdrop_has_module_in_editor_.store (hasEmbeddedMilkdropModule(), std::memory_order_release);
        if (isPluginHost)
            pushMilkdropAutomationParams();
        syncStickSessionFlagToProcessor();
        persistCurrentLayoutToProcessor();
    };

    // ---- 分支 a：<PROPERTIES> 外壳，含 filterState base64 -------
    if (xml->hasTagName ("PROPERTIES"))
    {
        // 在 VALUE 子节点里找 name="filterState" 的那一个
        const juce::XmlElement* filterVal = nullptr;
        for (auto* child : xml->getChildWithTagNameIterator ("VALUE"))
        {
            if (child != nullptr && child->getStringAttribute ("name") == "filterState")
            {
                filterVal = child;
                break;
            }
        }
        if (filterVal != nullptr)
        {
            const auto b64 = filterVal->getStringAttribute ("val");
            juce::MemoryBlock block;
            if (block.fromBase64Encoding (b64) && block.getSize() > 0)
            {
                // 反序列化回 Processor —— 内部会更新三槽布局
                processor.setStateInformation (block.getData(), (int) block.getSize());
                // 导入外部 .settings 时与 VirtuPet 完全解耦：保留现存桌宠浮窗与状态，不从文件新增/覆盖桌宠。
                if (! isPluginHost)
                {
                    closeAllFloatingWindowsForLayoutSwap (/*preserveVirtuPet=*/true);
                    reloadFloatingModuleRecordsFromProcessor (/*preserveVirtuPet=*/true);
                }

                // 立刻把新布局灌到 workspace（不用等宿主再开关一次 Editor）
                //   v2.8.5：装载"当前活动槽"（stick 态装载对应一侧，否则非 stick 槽）
                if (workspace != nullptr)
                {
                    auto layoutXml = processor.getSavedLayoutXml (
                        static_cast<Y2KmeterAudioProcessor::LayoutSlot> (activeLayoutSlot()));

                    if (layoutXml.isEmpty())
                        layoutXml = processor.getSavedLayoutXml (Y2KmeterAudioProcessor::LayoutSlot::normal);

                    if (layoutXml.isNotEmpty())
                        workspace->loadLayoutFromXml (layoutXml,
                                                      /*importLegacyFloating=*/! isPluginHost,
                                                      /*preserveVirtuPet=*/true);
                }

                finalizeAfterSettingsReload();
                return;
            }
        }
        DBG ("loadStateFromSettingsFile: <PROPERTIES> without valid filterState");
        // 不 return，允许继续尝试把整文件当作其它格式（极少见）
    }

    // ---- 分支 b：裸 PBEQ_State XML -------
    if (xml->hasTagName ("PBEQ_State"))
    {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (*xml, block);
        if (block.getSize() > 0)
        {
            processor.setStateInformation (block.getData(), (int) block.getSize());
            if (! isPluginHost)
            {
                closeAllFloatingWindowsForLayoutSwap (/*preserveVirtuPet=*/true);
                reloadFloatingModuleRecordsFromProcessor (/*preserveVirtuPet=*/true);
            }

            if (workspace != nullptr)
            {
                auto layoutXml = processor.getSavedLayoutXml (
                    static_cast<Y2KmeterAudioProcessor::LayoutSlot> (activeLayoutSlot()));

                if (layoutXml.isEmpty())
                    layoutXml = processor.getSavedLayoutXml (Y2KmeterAudioProcessor::LayoutSlot::normal);

                if (layoutXml.isNotEmpty())
                    workspace->loadLayoutFromXml (layoutXml,
                                                  /*importLegacyFloating=*/! isPluginHost,
                                                  /*preserveVirtuPet=*/true);
            }

            finalizeAfterSettingsReload();
            return;
        }
    }

    // ---- 分支 c：裸 PBEQ_Layout XML -------
    if (xml->hasTagName ("PBEQ_Layout"))
    {
        const auto layoutXml = xml->toString (juce::XmlElement::TextFormat{}.singleLine());
        // 同步写回 Processor 的当前活动槽，以便下次 getStateInformation 能拿到
        processor.setSavedLayoutXml (
            static_cast<Y2KmeterAudioProcessor::LayoutSlot> (activeLayoutSlot()), layoutXml);
        if (workspace != nullptr)
        {
            // 导入裸布局文件时绝不增删现存 VirtuPet（preserveVirtuPet=true）
            workspace->loadLayoutFromXml (layoutXml, ! isPluginHost, /*preserveVirtuPet=*/true);
        }
        finalizeAfterSettingsReload();
        return;
    }

    DBG ("loadStateFromSettingsFile: unknown root tag = " + xml->getTagName());
}

void Y2KmeterAudioProcessorEditor::invalidateDesktopCache() noexcept
{
    // 除置 dirty 外，直接把缓存图与 bounds 清空：
    //   paint 里的判定（isValid && bounds 匹配）会失败 → 走 drawDesktop 直接
    //   绘制分支（实时读全局色）→ 下一帧 rebuildDesktopCacheIfNeeded 重建缓存。
    //   这样即使 dirty 标志因任何原因丢失，桌面也不会停留在旧主题的图。
    desktopCacheDirty = true;
    desktopCacheImage = {};
    desktopCacheBounds = {};

    wallpaperMatCacheDirty_        = true;
    wallpaperMatCacheImage_        = {};
    wallpaperMatCacheEditorBounds_ = {};
    wallpaperMatCacheStageBounds_  = {};
}

bool Y2KmeterAudioProcessorEditor::isWallpaperEffectivelyFullScreen() const noexcept
{
    return wallpaperWasFullScreen_ || PinkXP::getWallpaperOptions().alwaysFillFullScreen;
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getWallpaperStageBoundsLogical() const noexcept
{
    return y2k::standalone::computeWallpaperCenteredStageBounds (
        getWidth(),
        getHeight(),
        wallpaperPreLogicalSize_.x,
        wallpaperPreLogicalSize_.y,
        isWallpaperEffectivelyFullScreen());
}

void Y2KmeterAudioProcessorEditor::setWallpaperSystemCapture (
    const y2k::standalone::SystemWallpaperCaptureResult& capture,
    const y2k::standalone::WallpaperRectPx& monitorRectPx)
{
    wallpaperSysRawImage_          = capture.rawImage;
    wallpaperSysBgCol_             = capture.backgroundColour;
    wallpaperSysFitMode_           = static_cast<int> (capture.fitMode);
    wallpaperMonitorPxRect_        = { monitorRectPx.x, monitorRectPx.y, monitorRectPx.w, monitorRectPx.h };
    wallpaperVirtualScreenPxRect_  = { capture.virtualScreenPx.x, capture.virtualScreenPx.y,
                                       capture.virtualScreenPx.w, capture.virtualScreenPx.h };
    ++wallpaperSysGen_;
    wallpaperSilentZeroFpsSettled_ = false;
    wallpaperSysFittedImage_       = {};
    wallpaperSysFittedSize_        = {};
    wallpaperSysFittedGen_         = 0;
    wallpaperMatCacheDirty_        = true;
    rebuildWallpaperMatCacheIfNeeded();
    repaint();
    RequestGlFrame();
    for (auto& wnd : floatingWindows_)
        if (wnd != nullptr && wnd->isWallpaperEmbedded())
            wnd->onWallpaperBackdropOrAlphaUpdated (getEffectiveWallpaperMeterAlpha());
}

void Y2KmeterAudioProcessorEditor::getWallpaperGlBackdropSnapshot (juce::Image& outImage,
                                                                   uint64_t& outGen) const noexcept
{
    const juce::SpinLock::ScopedLockType sl (wallpaperGlImageLock_);
    outImage = wallpaperGlImage_;
    outGen   = wallpaperGlImageGen_;
}

void Y2KmeterAudioProcessorEditor::tickWallpaperSilenceFade (double nowSec)
{
    if (! wallpaperModeActive_)
    {
        wallpaperSilenceAlpha_   = 1.0f;
        wallpaperSilenceHoldSec_ = 0.0f;
        wallpaperAudioPulseGain_ = 1.0f;
        lastWallpaperFadeSec_    = nowSec;
        wallpaperEffectiveMeterAlpha_.store (1.0f, std::memory_order_release);
        wallpaperEffectiveBackdropGain_.store (1.0f, std::memory_order_release);
        return;
    }

    const float dtSec = (lastWallpaperFadeSec_ > 0.0 && nowSec > lastWallpaperFadeSec_)
                            ? static_cast<float> (nowSec - lastWallpaperFadeSec_)
                            : (1.0f / 60.0f);
    lastWallpaperFadeSec_ = nowSec;

    const auto opts       = PinkXP::getWallpaperOptions();
    const float rmsDb     = processor.getAnalyserHub().getLatestInputRmsDb();
    const bool audioAlive = (rmsDb > -58.0f);

    y2k::standalone::WallpaperSilenceFadeState st { wallpaperSilenceAlpha_, wallpaperSilenceHoldSec_ };
    st = y2k::standalone::stepWallpaperSilenceFade (st, opts.autoFadeOnSilence, audioAlive, dtSec);
    wallpaperSilenceAlpha_   = st.alpha;
    wallpaperSilenceHoldSec_ = st.silenceHoldSec;

    float targetPulseGain = 1.0f;
    if (opts.audioReactivePulse && rmsDb > -56.0f)
    {
        const float level01 = juce::jlimit (0.0f, 1.0f, (rmsDb + 52.0f) / 40.0f);
        targetPulseGain = 1.0f + 0.18f * level01;
    }
    const float pulseRate = (targetPulseGain > wallpaperAudioPulseGain_) ? 18.0f : 6.0f;
    wallpaperAudioPulseGain_ += (targetPulseGain - wallpaperAudioPulseGain_)
                                * juce::jlimit (0.0f, 1.0f, dtSec * pulseRate);
    const float nextGain = opts.audioReactivePulse
                               ? juce::jlimit (1.0f, 1.22f, wallpaperAudioPulseGain_)
                               : 1.0f;
    if (! opts.audioReactivePulse)
        wallpaperAudioPulseGain_ = 1.0f;

    const float nextEff  = juce::jlimit (0.0f, 1.0f, opts.meterOpacity * st.alpha);
    const float prevEff  = wallpaperEffectiveMeterAlpha_.exchange (nextEff, std::memory_order_acq_rel);
    const float prevGain = wallpaperEffectiveBackdropGain_.exchange (nextGain, std::memory_order_acq_rel);
    if (std::abs (nextEff - prevEff) > 0.0015f || std::abs (nextGain - prevGain) > 0.0025f)
    {
        if (openGLContext.isAttached())
            RequestGlFrame();
        else
            repaint();
        for (auto& wnd : floatingWindows_)
            if (wnd != nullptr && wnd->isWallpaperEmbedded())
                wnd->onWallpaperBackdropOrAlphaUpdated (nextEff);
    }
}

void Y2KmeterAudioProcessorEditor::handleWallpaperOptionsChanged()
{
    wallpaperSilentZeroFpsSettled_ = false;
    if (! wallpaperModeActive_)
    {
        wallpaperMatCacheDirty_ = true;
        return;
    }

    const auto opts = PinkXP::getWallpaperOptions();
    if (! opts.autoFadeOnSilence)
    {
        wallpaperSilenceAlpha_   = 1.0f;
        wallpaperSilenceHoldSec_ = 0.0f;
    }
    if (! opts.audioReactivePulse)
    {
        wallpaperAudioPulseGain_ = 1.0f;
        wallpaperEffectiveBackdropGain_.store (1.0f, std::memory_order_release);
    }
    const float nextEff = juce::jlimit (0.0f, 1.0f, opts.meterOpacity * wallpaperSilenceAlpha_);
    wallpaperEffectiveMeterAlpha_.store (nextEff, std::memory_order_release);

    const bool stageOrStyleChanged =
        (getWallpaperStageBoundsLogical() != wallpaperMatCacheStageBounds_)
        || (static_cast<int> (opts.backdropStyle) != wallpaperMatCacheStyle_)
        || wallpaperMatCacheDirty_;

    if (stageOrStyleChanged)
        resized();

    // rebuildWallpaperMatCacheIfNeeded() compares all 9 backdrop/filter/dimming/saturation/bounds keys;
    // skipping unconditional wallpaperMatCacheDirty_=true avoids 4K CPU rebakes + 33 MB GL uploads when
    // dragging pure GPU-uniform options (Meter Opacity / Auto-Fade / Audio-Reactive Pulse).
    rebuildWallpaperMatCacheIfNeeded();

    if (stageOrStyleChanged && workspace != nullptr)
    {
        for (int i = 0; i < workspace->getNumChildComponents(); ++i)
        {
            auto* ch = workspace->getChildComponent (i);
            if (ch == nullptr)
                continue;
            if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (ch))
            {
                gmod->forceRebuildGlSnapshot();
                gmod->repaint();
            }
            else if (auto* panel = dynamic_cast<ModulePanel*> (ch))
            {
                panel->repaint();
            }
        }
    }

    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        if (stageOrStyleChanged)
        {
            if (auto* hosted = wnd->getHostedModule())
            {
                if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (hosted))
                    gmod->forceRebuildGlSnapshot();
                hosted->repaint();
            }
            wnd->repaint();
        }
        if (wnd->isWallpaperEmbedded())
            wnd->onWallpaperBackdropOrAlphaUpdated (nextEff);
        wnd->requestGlFrame();
    }

    if (stageOrStyleChanged || ! openGLContext.isAttached())
        repaint();
    RequestGlFrame();
}

void Y2KmeterAudioProcessorEditor::embedFloatingModulesIntoWallpaperHost (
    y2k::standalone::WindowsWallpaperHost& host)
{
   #if JUCE_WINDOWS
    if (! host.isAttached())
        return;

    const auto monPx = host.targetMonitorRectPx();
    rebuildWallpaperMatCacheIfNeeded();

    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr || ! wnd->isVisible() || wnd->isIconicOrMinimised())
            continue;
        auto* hosted = wnd->getHostedModule();
        if (hosted == nullptr || hosted->requiresAlwaysFloating())
            continue;

        auto* preHwnd = reinterpret_cast<HWND> (wnd->getWindowHandle());
        if (preHwnd == nullptr || ! ::IsWindow (preHwnd))
            continue;
        if (wnd->isWallpaperEmbedded() && host.isAuxiliaryWindowAttached (preHwnd))
            continue;

        RECT wr {};
        if (! ::GetWindowRect (preHwnd, &wr) || wr.right <= wr.left || wr.bottom <= wr.top)
            continue;

        const y2k::standalone::WallpaperRectPx desiredPx {
            static_cast<int> (wr.left),
            static_cast<int> (wr.top),
            static_cast<int> (wr.right - wr.left),
            static_cast<int> (wr.bottom - wr.top)
        };

        juce::Rectangle<float> uv { 0.0f, 0.0f, 1.0f, 1.0f };
        if (monPx.w > 0 && monPx.h > 0)
        {
            const float u0 = static_cast<float> (desiredPx.x - monPx.x) / static_cast<float> (monPx.w);
            const float v0 = static_cast<float> (desiredPx.y - monPx.y) / static_cast<float> (monPx.h);
            const float rw = static_cast<float> (desiredPx.w) / static_cast<float> (monPx.w);
            const float rh = static_cast<float> (desiredPx.h) / static_cast<float> (monPx.h);
            uv = { u0, v0, rw, rh };
        }

        wnd->prepareForWallpaperEmbed (true, uv);
        auto* attachHwnd = reinterpret_cast<HWND> (wnd->getWindowHandle());
        if (attachHwnd != nullptr && host.attachAuxiliaryWindow (attachHwnd, desiredPx))
        {
            wnd->finishWallpaperEmbedTransition (true);
        }
        else
        {
            wnd->finishWallpaperEmbedTransition (false);
        }
    }
   #else
    juce::ignoreUnused (host);
   #endif
}

void Y2KmeterAudioProcessorEditor::restoreFloatingModulesFromWallpaperHost (
    y2k::standalone::WindowsWallpaperHost& host,
    bool restoreSavedWindowRect)
{
   #if JUCE_WINDOWS
    std::vector<FloatingModuleWindow*> embeddedList;
    for (auto& wnd : floatingWindows_)
    {
        if (wnd != nullptr && wnd->isWallpaperEmbedded())
        {
            wnd->prepareForWallpaperEmbed (false, {});
            embeddedList.push_back (wnd.get());
        }
    }

    host.detachAllAuxiliaryWindows (restoreSavedWindowRect);

    for (auto* wnd : embeddedList)
        wnd->finishWallpaperEmbedTransition (false);
   #else
    juce::ignoreUnused (host, restoreSavedWindowRect);
   #endif
}

bool Y2KmeterAudioProcessorEditor::isFloatingModuleWallpaperEmbeddedForTest (const ModulePanel* panel) const noexcept
{
    if (const auto* wnd = findFloatingWindowFor (panel))
        return wnd->isWallpaperEmbedded();
    return false;
}

void Y2KmeterAudioProcessorEditor::rebuildWallpaperMatCacheIfNeeded()
{
    const auto editorBounds = getLocalBounds();
    const auto stageRc      = getWallpaperStageBoundsLogical();
    if (editorBounds.isEmpty() || stageRc.isEmpty())
    {
        wallpaperMatCacheImage_        = {};
        wallpaperMatCacheEditorBounds_ = {};
        wallpaperMatCacheStageBounds_  = {};
        wallpaperMatCacheDirty_        = false;
        {
            const juce::SpinLock::ScopedLockType sl (wallpaperGlImageLock_);
            wallpaperGlImage_ = {};
            ++wallpaperGlImageGen_;
        }
        return;
    }

    const auto     opts         = PinkXP::getWallpaperOptions();
    const uint64_t curAppGen    = PinkXP::getAppearanceGeneration();
    const int      curStyle     = static_cast<int> (opts.backdropStyle);
    const int      curFilter    = static_cast<int> (opts.retroFilter);
    const int      curDimPct    = juce::roundToInt (opts.wallpaperDimming    * 1000.0f);
    const int      curSatPct    = juce::roundToInt (opts.wallpaperSaturation * 1000.0f);
    const int      curFltIntPct = juce::roundToInt (opts.filterIntensity     * 1000.0f);

    if (! wallpaperMatCacheDirty_
        && wallpaperMatCacheImage_.isValid()
        && wallpaperMatCacheEditorBounds_  == editorBounds
        && wallpaperMatCacheStageBounds_   == stageRc
        && wallpaperMatCacheAppearanceGen_ == curAppGen
        && wallpaperMatCacheSysGen_        == wallpaperSysGen_
        && wallpaperMatCacheStyle_         == curStyle
        && wallpaperMatCacheFilter_        == curFilter
        && wallpaperMatCacheDimPct_        == curDimPct
        && wallpaperMatCacheSatPct_        == curSatPct
        && wallpaperMatCacheFltIntPct_     == curFltIntPct)
    {
        return;
    }

    wallpaperMatCacheEditorBounds_  = editorBounds;
    wallpaperMatCacheStageBounds_   = stageRc;
    wallpaperMatCacheAppearanceGen_ = curAppGen;
    wallpaperMatCacheSysGen_        = wallpaperSysGen_;
    wallpaperMatCacheStyle_         = curStyle;
    wallpaperMatCacheFilter_        = curFilter;
    wallpaperMatCacheDimPct_        = curDimPct;
    wallpaperMatCacheSatPct_        = curSatPct;
    wallpaperMatCacheFltIntPct_     = curFltIntPct;
    wallpaperMatCacheDirty_         = false;

    if (opts.backdropStyle != PinkXP::WallpaperBackdropStyle::themeBackdrop)
    {
        const int bakeW = juce::jlimit (64, 4096,
                              wallpaperMonitorPxRect_.getWidth() >= 64
                                  ? wallpaperMonitorPxRect_.getWidth()
                                  : editorBounds.getWidth());
        const int bakeH = juce::jlimit (32, 4096,
                              wallpaperMonitorPxRect_.getHeight() >= 32
                                  ? wallpaperMonitorPxRect_.getHeight()
                                  : editorBounds.getHeight());

        const y2k::standalone::WallpaperRectPx monPx {
            wallpaperMonitorPxRect_.getX(), wallpaperMonitorPxRect_.getY(),
            wallpaperMonitorPxRect_.getWidth(), wallpaperMonitorPxRect_.getHeight()
        };
        const y2k::standalone::WallpaperRectPx virtPx {
            wallpaperVirtualScreenPxRect_.getX(), wallpaperVirtualScreenPxRect_.getY(),
            wallpaperVirtualScreenPxRect_.getWidth(), wallpaperVirtualScreenPxRect_.getHeight()
        };

        // 预烘焙一次原壁纸缩放底图（无压暗、无滤镜），让拖动压暗度滑条与切换滤镜零重复重采样 4K 位图
        if (! wallpaperSysFittedImage_.isValid()
            || wallpaperSysFittedSize_ != juce::Point<int> (bakeW, bakeH)
            || wallpaperSysFittedGen_  != wallpaperSysGen_)
        {
            wallpaperSysFittedImage_ = y2k::standalone::renderWallpaperImageWithFitAndFilter (
                wallpaperSysRawImage_,
                wallpaperSysBgCol_,
                bakeW,
                bakeH,
                static_cast<y2k::standalone::DesktopWallpaperFitMode> (wallpaperSysFitMode_),
                0.0f,
                0,
                monPx,
                virtPx);
            wallpaperSysFittedSize_ = { bakeW, bakeH };
            wallpaperSysFittedGen_  = wallpaperSysGen_;
        }

        wallpaperMatCacheImage_ = y2k::standalone::renderWallpaperImageWithFitAndFilter (
            wallpaperSysFittedImage_,
            wallpaperSysBgCol_,
            bakeW,
            bakeH,
            y2k::standalone::DesktopWallpaperFitMode::stretch,
            opts.wallpaperDimming,
            curFilter,
            {},
            {},
            opts.filterIntensity,
            opts.wallpaperSaturation,
            PinkXP::desktop,
            PinkXP::sel);

        {
            const juce::SpinLock::ScopedLockType sl (wallpaperGlImageLock_);
            wallpaperGlImage_ = wallpaperMatCacheImage_;
            ++wallpaperGlImageGen_;
        }
        return;
    }

    const int outW = editorBounds.getWidth();
    const int outH = editorBounds.getHeight();
    juce::Image baseThemeImg (juce::Image::RGB, outW, outH, false, juce::SoftwareImageType {});

    {
        juce::Graphics bg (baseThemeImg);

        // 1) 与导出视频 16:9 填充（OfflineVideoExporter.cpp）完全同源的硬像素网格展示垫板
        const bool isLightTheme  = (PinkXP::face.getPerceivedBrightness() >= 0.45f);
        const double resScale    = static_cast<double> (juce::jmin (outW, outH)) / 1080.0;
        const int matGridStep    = juce::jmax (16, juce::roundToInt (32.0 * resScale));
        const juce::Colour matBg = isLightTheme
                                       ? PinkXP::content.interpolatedWith (juce::Colour (0xfff6f4f8), 0.40f)
                                       : PinkXP::desktop.interpolatedWith (juce::Colour (0xff0b0810), 0.78f);
        const juce::Colour matGrid = isLightTheme
                                         ? PinkXP::dark.withAlpha (0.10f)
                                         : PinkXP::sel.withAlpha (0.13f);

        const bool hasOuterMargin = (stageRc.getWidth() < outW || stageRc.getHeight() < outH);
        if (hasOuterMargin)
        {
            bg.setColour (matBg);
            bg.fillRect (0, 0, outW, outH);
            bg.setColour (matGrid);
            for (int x = matGridStep; x < outW; x += matGridStep)
                bg.fillRect (x, 0, 1, outH);
            for (int y = matGridStep; y < outH; y += matGridStep)
                bg.fillRect (0, y, outW, 1);

            auto drawHardFrame = [&bg] (juce::Rectangle<int> rc, int stroke, juce::Colour col)
            {
                if (stroke <= 0 || rc.isEmpty())
                    return;
                bg.setColour (col);
                bg.fillRect (rc.getX(), rc.getY(), rc.getWidth(), stroke);
                bg.fillRect (rc.getX(), rc.getBottom() - stroke, rc.getWidth(), stroke);
                bg.fillRect (rc.getX(), rc.getY() + stroke, stroke, juce::jmax (0, rc.getHeight() - stroke * 2));
                bg.fillRect (rc.getRight() - stroke, rc.getY() + stroke, stroke, juce::jmax (0, rc.getHeight() - stroke * 2));
            };

            auto drawCornerTick = [&bg] (int cx, int cy, int arm, juce::Colour col)
            {
                bg.setColour (col);
                bg.fillRect (cx - arm, cy, arm * 2 + 1, 1);
                bg.fillRect (cx, cy - arm, 1, arm * 2 + 1);
            };

            const int outerPad    = juce::jmax (10, juce::roundToInt (10.0 * resScale));
            const int outerStroke = juce::jmax (2,  juce::roundToInt (2.0  * resScale));
            const int tickOff     = juce::jmax (22, juce::roundToInt (22.0 * resScale));
            const int tickArm     = juce::jmax (6,  juce::roundToInt (6.0  * resScale));
            const int shadOff     = juce::jmax (8,  juce::roundToInt (8.0  * resScale));
            const int strokeW     = juce::jmax (2,  juce::roundToInt (2.0  * resScale));
            const int bezelPx     = strokeW * 2;
            const auto bezelRc    = stageRc.expanded (bezelPx);

            drawHardFrame (juce::Rectangle<int> (0, 0, outW, outH).reduced (outerPad),
                           outerStroke,
                           isLightTheme ? PinkXP::dark.withAlpha (0.35f) : PinkXP::sel.withAlpha (0.40f));

            const juce::Colour crossCol = isLightTheme ? PinkXP::dark.withAlpha (0.50f) : PinkXP::sel.withAlpha (0.55f);
            drawCornerTick (tickOff,        tickOff,        tickArm, crossCol);
            drawCornerTick (outW - tickOff, tickOff,        tickArm, crossCol);
            drawCornerTick (tickOff,        outH - tickOff, tickArm, crossCol);
            drawCornerTick (outW - tickOff, outH - tickOff, tickArm, crossCol);

            // 纯硬边像素偏移投影（零模糊）
            bg.setColour (isLightTheme ? PinkXP::dark.withAlpha (0.85f) : juce::Colour (0xff050308));
            bg.fillRect (bezelRc.translated (shadOff, shadOff));

            // 舞台双层硬像素边框（严格位于 stageRc 外侧，不遮挡模块 1px）
            drawHardFrame (bezelRc.reduced (strokeW), strokeW, PinkXP::sel);
            drawHardFrame (bezelRc,                   strokeW, PinkXP::dark);
        }

        // 2) 舞台内部底纹：与常规 Pure-Meter Hide 保持 1:1 一致的当前主题/皮肤桌面纹理
        juce::Image stageTex = PinkXP::getSharedDesktopTexture (stageRc.getWidth(), stageRc.getHeight());
        if (stageTex.isValid())
        {
            bg.drawImageAt (stageTex, stageRc.getX(), stageRc.getY());
        }
        else
        {
            juce::Graphics::ScopedSaveState save (bg);
            bg.reduceClipRegion (stageRc);
            PinkXP::drawNormalDesktop (bg, stageRc);
        }
    }

    if (opts.retroFilter != PinkXP::WallpaperRetroFilter::none)
    {
        wallpaperMatCacheImage_ = y2k::standalone::renderWallpaperImageWithFitAndFilter (
            baseThemeImg,
            PinkXP::desktop,
            outW,
            outH,
            y2k::standalone::DesktopWallpaperFitMode::stretch,
            0.0f,
            curFilter,
            {},
            {},
            opts.filterIntensity,
            1.0f,
            PinkXP::desktop,
            PinkXP::sel);
    }
    else
    {
        wallpaperMatCacheImage_ = baseThemeImg;
    }

    {
        const juce::SpinLock::ScopedLockType sl (wallpaperGlImageLock_);
        wallpaperGlImage_ = wallpaperMatCacheImage_;
        ++wallpaperGlImageGen_;
    }
}

void Y2KmeterAudioProcessorEditor::setWallpaperModeVisualState (bool active,
                                                                bool wasFullScreenBeforeWallpaper,
                                                                juce::Point<int> preWallpaperLogicalSize)
{
    const bool changed = (wallpaperModeActive_ != active)
                      || (wallpaperWasFullScreen_ != wasFullScreenBeforeWallpaper)
                      || (wallpaperPreLogicalSize_ != preWallpaperLogicalSize);

    wallpaperModeActive_     = active;
    wallpaperWasFullScreen_  = wasFullScreenBeforeWallpaper;
    wallpaperPreLogicalSize_ = preWallpaperLogicalSize;
    wallpaperMatCacheDirty_  = true;
    PinkXP::setWallpaperRuntimeActive (active);

    if (active)
    {
        wallpaperSilenceAlpha_   = 1.0f;
        wallpaperSilenceHoldSec_ = 0.0f;
        wallpaperAudioPulseGain_ = 1.0f;
        lastWallpaperFadeSec_    = juce::Time::getMillisecondCounterHiRes() * 0.001;
        wallpaperEffectiveMeterAlpha_.store (
            juce::jlimit (0.0f, 1.0f, PinkXP::getWallpaperOptions().meterOpacity),
            std::memory_order_release);
        wallpaperEffectiveBackdropGain_.store (1.0f, std::memory_order_release);
        chromeRevealPoller.stopTimer();
        resetTransparentGapPassThrough();
        if (chromeRevealed)
            setChromeRevealed (false);
        resetPureMeterHoverHintState (false);
        if (workspace != nullptr)
        {
            workspace->setCornerShowButtonRevealed (false);
            workspace->setPureMeterHoverHintAlpha (0.0f);
        }
        if (chromeHiddenOverlay != nullptr)
            chromeHiddenOverlay->setVisible (false);
        rebuildWallpaperMatCacheIfNeeded();
        enforceAlwaysFloatingAboveMain();
    }
    else
    {
        wallpaperSilenceAlpha_         = 1.0f;
        wallpaperSilenceHoldSec_       = 0.0f;
        wallpaperAudioPulseGain_       = 1.0f;
        wallpaperEffectiveMeterAlpha_.store (1.0f, std::memory_order_release);
        wallpaperEffectiveBackdropGain_.store (1.0f, std::memory_order_release);
        wallpaperMatCacheImage_        = {};
        wallpaperMatCacheEditorBounds_ = {};
        wallpaperMatCacheStageBounds_  = {};
        {
            const juce::SpinLock::ScopedLockType sl (wallpaperGlImageLock_);
            wallpaperGlImage_ = {};
            ++wallpaperGlImageGen_;
        }
    }

    if (changed)
    {
        for (auto& wnd : floatingWindows_)
        {
            if (wnd == nullptr) continue;
            wnd->setLayoutLocked (shouldLockFloatingWindow (*wnd));
            wnd->repaint();
            wnd->requestGlFrame();
        }
        invalidateDesktopCache();
        resized();
        repaint();
        RequestGlFrame();
    }
}

void Y2KmeterAudioProcessorEditor::setMainOpenGlAttachedForParentSwitch (bool attached)
{
    if (editorBeingDestructed)
        return;

    auto syncEmbeddedGlFlags = [attached] (auto& self, juce::Component* root) -> void
    {
        if (root == nullptr)
            return;
        for (int i = 0; i < root->getNumChildComponents(); ++i)
        {
            auto* ch = root->getChildComponent (i);
            if (ch == nullptr)
                continue;
            if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (ch))
            {
                gmod->setGlHostAvailable (attached);
                if (! attached)
                {
                    if (gmod->glDirectActive.exchange (false, std::memory_order_acq_rel))
                        gmod->forceRepaintImmediate();
                    gmod->glTexUploadedGen.store (0, std::memory_order_release);
                }
                else
                {
                    gmod->forceRebuildGlSnapshot();
                }
            }
            else
            {
                self (self, ch);
            }
        }
    };

    if (! attached)
    {
        if (openGLContext.isAttached())
        {
            Y2K_DIAGC ("GL", "openGLContext.detach (Wallpaper parent switch)");
            openGLContext.detach();
        }
        y2k::diag::setGlAttached (false);
        if (toyDirector != nullptr)
            toyDirector->setGlToyHostActive (false);
        syncEmbeddedGlFlags (syncEmbeddedGlFlags, this);
        return;
    }

    if (! openGLContext.isAttached())
    {
        Y2K_DIAGC ("GL", "openGLContext.attachTo (Wallpaper parent switch)");
        openGLContext.attachTo (*this);
    }
    const bool ok = openGLContext.isAttached();
    y2k::diag::setGlAttached (ok);
    if (toyDirector != nullptr)
        toyDirector->setGlToyHostActive (ok);
    syncEmbeddedGlFlags (syncEmbeddedGlFlags, this);
    invalidateDesktopCache();
    repaint();
    if (ok)
        openGLContext.triggerRepaint();
}

void Y2KmeterAudioProcessorEditor::setStickSuspendedForWallpaper (bool suspended)
{
   #if JUCE_WINDOWS
    if (suspended)
    {
        if (! stickStartupJournalChecked_)
            ensureStickStartupJournalChecked (/*willDockNow=*/false);

        if (stickActive && ! stickSuspendedForWallpaper_ && ! stickSuspendedForTray_)
        {
            releaseStickAppBarAndRestoreIconsLive();
            stickSuspendedForWallpaper_ = true;
        }
    }
    else
    {
        if (stickActive && stickSuspendedForWallpaper_)
        {
            stickSuspendedForWallpaper_ = false;
            if (! stickSuspendedForTray_ && ! mainWindowHiddenInTray_)
            {
                redockStickAfterGeometryChange();
                applyStickResizeLocks();
            }
        }
        else
        {
            stickSuspendedForWallpaper_ = false;
        }
    }
   #else
    juce::ignoreUnused (suspended);
   #endif
}

void Y2KmeterAudioProcessorEditor::rebuildDesktopCacheIfNeeded()
{
    // P6 · 跨实例共享桌面纹理：
    //   之前按"每个 Editor 实例"各自维护一张 desktopCacheImage，
    //   并且 macOS 分支因顾虑 legacy NSOpenGLContext 的纹理 upload 开销
    //   选择**每帧重绘** drawDesktop / drawLogo 的循环图样——多实例场景
    //   （DAW 同时加载 N 份）下这段循环被放大 N 倍，是 UI 线程热点。
    //
    //   P0 已不再 attach OpenGLContext 到 mac，软光栅 drawImageAt 走的是
    //   CoreGraphics blit，比每帧重新画循环图样便宜一个数量级；因此 mac
    //   分支也启用共享 cache，并把底图 Image 抽到 PinkXP 进程级 weak-ref
    //   共享池（getSharedDesktopTexture），多实例 + 同尺寸时零重复绘制。
    //   Logo 仍由各实例按自己的 logoImage 独立叠加（中心区单次 drawImage，
    //   成本可忽略）。
    const auto bounds = workspace != nullptr ? workspace->getBounds() : getLocalBounds();
    if (bounds.isEmpty() || PinkXP::isTransparentBackdrop())
    {
        desktopCacheImage = {};
        desktopCacheBounds = {};
        desktopCacheDirty = false;
        return;
    }

    const bool wantDesktopLogo = ! chromeDim && ! PinkXP::isChromaKeySkin();
    if (! desktopCacheDirty
        && desktopCacheImage.isValid()
        && desktopCacheBounds == bounds
        && desktopCacheIncludeLogo == wantDesktopLogo)
        return;

    // 1) 从进程级共享池取（或新建）底图 —— 多个 Editor 同尺寸时共用像素数据
    juce::Image sharedBase = PinkXP::getSharedDesktopTexture (bounds.getWidth(),
                                                              bounds.getHeight());

    Y2K_LOG ("[palette] rebuild desktop cache: dirty="
             + juce::String (desktopCacheDirty ? "yes" : "no")
             + " sharedValid=" + juce::String (sharedBase.isValid() ? "yes" : "no")
             + " pixel00=" + (sharedBase.isValid()
                                  ? sharedBase.getPixelAt (0, 0).toString()
                                  : juce::String ("(invalid)"))
             + " bounds=" + juce::String (bounds.getWidth()) + "x"
             + juce::String (bounds.getHeight()));

    if (! sharedBase.isValid())
    {
        // 兜底：共享池失败时退回原有路径
        desktopCacheImage = {};
        desktopCacheBounds = {};
        desktopCacheDirty = false;
        return;
    }

    // 2) 本实例的 cache Image = 共享底图 + 居中 logo 叠加
    //    由于 logo 位置/尺寸依赖 bounds，无法跨实例共用最终图；
    //    但共享部分已经覆盖了 drawDesktop 所有重复循环（最大头）。
    desktopCacheImage = juce::Image (juce::Image::RGB,
                                     bounds.getWidth(),
                                     bounds.getHeight(),
                                     false,
                                     juce::SoftwareImageType{});
    desktopCacheBounds = bounds;
    desktopCacheIncludeLogo = wantDesktopLogo;
    desktopCacheDirty = false;

    juce::Graphics cacheGraphics (desktopCacheImage);
    cacheGraphics.drawImageAt (sharedBase, 0, 0);
    // drawLogo 期望 area 是"目标绘制矩形"，而 cache Image 以 (0,0) 起点，
    // 因此传递一个左上角为 (0,0) 的等尺寸矩形。
    //   绿幕风格与纯仪表隐藏态：桌面只留纯底纹，不叠品牌 Logo
    if (wantDesktopLogo)
        PinkXP::drawLogo (cacheGraphics,
                          juce::Rectangle<int>(0, 0, bounds.getWidth(), bounds.getHeight()),
                          logoImage);
}

// ----------------------------------------------------------
// 绘制：方案乙（完全铺满）
//   · 顶部 TitleBar（26px，Pink XP 风格抬头；含 Logo + 标题文字 + 右侧 × 按钮）
//   · 中部 Workspace（半透明），下面铺桌面棋盘纹理 + 中央 logo，作为"透过来的纹理背景"
//   · 底部 Toolbar（由 ModuleWorkspace 自己画）
//   关闭按钮嵌入 TitleBar 最右侧；chrome 隐藏时 TitleBar + × 均按 chromeAlpha 半透明
// ----------------------------------------------------------
void Y2KmeterAudioProcessorEditor::paint(juce::Graphics& g)
{
#ifdef Y2KMETER_MILKDROP_ONLY
    // Milkdrop-only：整个窗口由 projectM 帧（Editor GL 渲染）填充，
    // 不画桌面纹理 / 标题栏。
    juce::ignoreUnused (g);
    return;
#endif
    // 0) Windows 动态壁纸模式：确保壁纸底景纹理最新（GPU 模式下由 renderOpenGL 写入 FBO 0 底景，此处留空 alpha=0 免遮挡 GL 直绘；
    //    纯软件渲染 / 单测无 GL 模式下在此直接绘制整幅底景，并在 paintOverChildren 中叠加透明度与静音淡出融合）
    if (wallpaperModeActive_ && workspace != nullptr)
    {
        rebuildWallpaperMatCacheIfNeeded();
        if (! openGLContext.isAttached())
        {
            if (wallpaperMatCacheImage_.isValid())
                g.drawImage (wallpaperMatCacheImage_, getLocalBounds().toFloat(),
                             juce::RectanglePlacement::stretchToFit);
            else
                PinkXP::drawNormalDesktop (g, getLocalBounds());
        }
        return;
    }

    // 1) 桌面纹理底图：只在 workspace 矩形范围内绘制
    //    透明覆层模式（BackdropMode::transparent）默认跳过不透明背景保持纯 alpha=0；
    //    若用户勾选了「画布底纹与贴画」则恢复绘制底图与 Logo。
    if (workspace != nullptr && (! PinkXP::isTransparentBackdrop() || ! PinkXP::shouldHideCanvasBackdrop()))
    {
        const auto wsBounds = workspace->getBounds();
        if (! wsBounds.isEmpty())
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (wsBounds);

            if (PinkXP::isThemeLivePreviewActive() || PinkXP::isInteractiveWindowResizeActive())
            {
                // 拖动实时调色 / 窗口边界实时拖拽缩放期：直接用 GPU 轻量渐变/纯色 + 缓存 Logo 绘制，
                // 避免 2560×1440 / 4K 下每次变化 1px 就分配 ~22MB 软件位图、CPU 软烘焙与重采样 Logo 阻塞 MessageManager 锁。
                PinkXP::drawDesktopLivePreview (g, wsBounds);
                if (! chromeDim && ! PinkXP::shouldHideCanvasBackdrop() && ! PinkXP::isChromaKeySkin())
                {
                    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                    PinkXP::drawLogo (g, wsBounds, logoImage);
                }
            }
            else
            {
                rebuildDesktopCacheIfNeeded();

                if (desktopCacheImage.isValid() && desktopCacheBounds == wsBounds && ! PinkXP::shouldHideCanvasBackdrop())
                    g.drawImageAt (desktopCacheImage, wsBounds.getX(), wsBounds.getY());
                else
                {
                    PinkXP::drawDesktop (g, getLocalBounds());
                    if (! chromeDim && ! PinkXP::shouldHideCanvasBackdrop())
                        PinkXP::drawLogo (g, wsBounds, logoImage);
                }
            }
        }
    }

    // 2) 顶部 TitleBar + 右上角按钮组
    //    · 透明/绿幕模式：未勾选保留「顶部标题栏」且未悬停显露时按模式隐藏（透明跳过 / 绿幕铺纯绿）；
    //      勾选保留或悬停显露时按当前视觉风格（SkinId）完整绘制标题栏。
    if (! chromeDim)
    {
        const bool hideTitleBar = PinkXP::shouldHideAppTitleBar (*this);
        if (PinkXP::isTransparentBackdrop() && hideTitleBar)
        {
            // 透明保持 alpha=0
        }
        else if (PinkXP::isGreenScreenBackdrop() && hideTitleBar)
        {
            const auto tb = getTitleBarBounds();
            g.setColour (PinkXP::chromaKeyGreen());
            g.fillRect (tb.withHeight (tb.getHeight() + 1));
        }
        else
        {
            drawTitleBar (g);
        }
    }
    // chrome 隐藏态（未悬停）的浮动关闭按钮 + 抬头文字由 ChromeHiddenOverlay 处理
}

void Y2KmeterAudioProcessorEditor::paintOverChildren (juce::Graphics& g)
{
    if (wallpaperModeActive_ && ! openGLContext.isAttached())
    {
        const float effAlpha = getEffectiveWallpaperMeterAlpha();
        if (effAlpha < 0.999f && wallpaperMatCacheImage_.isValid())
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.setOpacity (juce::jlimit (0.0f, 1.0f, 1.0f - effAlpha));
            g.drawImage (wallpaperMatCacheImage_, getLocalBounds().toFloat(),
                         juce::RectanglePlacement::stretchToFit);
        }
        return;
    }

    // 纯仪表隐藏态已彻底移除悬停浮现顶部抬头；仅保留非纯仪表态防御性判断
    if (chromeDim && chromeRevealed && ! isPureMeterLocked()
        && ! (PinkXP::isTransparentBackdrop() && PinkXP::shouldHideAppTitleBar (*this)))
        drawTitleBar (g);
}

void Y2KmeterAudioProcessorEditor::drawTitleBar (juce::Graphics& g)
{
    {
        auto tb = getTitleBarBounds();

        // 标题栏背景（Pink XP 风格 —— 粉色渐变 + 像素高光/阴影）
        //   文字留给我们自己画，这样"软件名 + 版本号 + 官网"可以拥有不同字号 / 下划线
        PinkXP::drawPinkTitleBar (g, tb, juce::String(), 12.0f);

        // 左侧 Logo 图标：drawPinkTitleBar 已保留最左侧 24px 给 icon 区域，
        //   我们继续在 icon 右侧顺延绘制标题文字，所以 textArea 的 x 从 28 开始。
        //   标题布局：[Y2Kmeter] [空格] [v1.1 小字] [空格-空格] [iisaacbeats.cn 小字]
        auto textArea = getTitleTextBounds();

        // 主标题 "Y2Kmeter"
        //   诊断构建（RelWithDebInfo / 显式开启诊断日志）在版本号右侧追加 " debug"，
        //   让用户和客服一眼确认装的是"能出日志"的诊断包。
        const juce::String nameText    = "Y2Kmeter";
        const juce::String versionBase = "v3.7.4";
        const juce::String versionTag  = y2kIsDiagnosticBuild() ? " debug" : juce::String();
        const juce::String versionText = versionBase + versionTag;
        const juce::String urlText     = "iisaacbeats.cn";

        const juce::Font nameFont    = PinkXP::getFont (12.0f, juce::Font::bold);
        const juce::Font versionFont = PinkXP::getFont (10.0f, juce::Font::italic);
        const juce::Font urlFont     = PinkXP::getFont (10.0f, juce::Font::plain);

        const int nameW        = nameFont.getStringWidth (y2k::tr (nameText));
        const int versionBaseW = versionFont.getStringWidth (y2k::tr (versionBase));
        const int versionW     = versionFont.getStringWidth (y2k::tr (versionText));   // 含 " debug"
        const int versionTagW  = versionW - versionBaseW;
        const int urlW         = urlFont.getStringWidth (y2k::tr (urlText));

        constexpr int gap1 = 6;   // name ↔ version 之间
        constexpr int gap2 = 10;  // version ↔ url 之间

        const int y  = textArea.getY();
        const int h  = textArea.getHeight();
        const int x0 = textArea.getX();

        // 跨字体光学居中（见 PinkXP::FontOptics）：三种字号各自按字形带修正；
        //   像素复古的修正量 < 0.5px，四舍五入后为 0 → 旧外观逐像素不变。
        const int nameDy    = juce::roundToInt (PinkXP::opticalNudge (nameFont));
        const int versionDy = juce::roundToInt (PinkXP::opticalNudge (versionFont));
        const int urlDy     = juce::roundToInt (PinkXP::opticalNudge (urlFont));

        // 文字阴影（1,1）
        g.setColour (PinkXP::sel.darker(0.55f));
        g.setFont (nameFont);
        g.drawText (y2k::tr (nameText), x0 + 1, y + nameDy + 1, nameW, h, juce::Justification::centredLeft, false);
        g.setFont (versionFont);
        g.drawText (y2k::tr (versionText), x0 + nameW + gap1 + 1, y + versionDy + 1, versionW, h, juce::Justification::centredLeft, false);
        g.setFont (urlFont);
        g.drawText (y2k::tr (urlText), x0 + nameW + gap1 + versionW + gap2 + 1, y + urlDy + 1, urlW, h, juce::Justification::centredLeft, false);

        // 主文字（白色）
        g.setColour (PinkXP::selInk);
        g.setFont (nameFont);
        g.drawText (y2k::tr (nameText), x0, y + nameDy, nameW, h, juce::Justification::centredLeft, false);
        g.setFont (versionFont);
        g.drawText (y2k::tr (versionBase), x0 + nameW + gap1, y + versionDy, versionBaseW, h, juce::Justification::centredLeft, false);
        if (versionTagW > 0)
        {
            // " debug" 用强调色，方便一眼认出诊断包
            g.setColour (PinkXP::warn);
            g.drawText (y2k::tr (versionTag), x0 + nameW + gap1 + versionBaseW, y + versionDy, versionTagW, h,
                        juce::Justification::centredLeft, false);
            g.setColour (PinkXP::selInk);   // 恢复后续 url 文字颜色
        }
        g.setFont (urlFont);
        g.drawText (y2k::tr (urlText), x0 + nameW + gap1 + versionW + gap2, y + urlDy, urlW, h, juce::Justification::centredLeft, false);

        // hover 时在可点击区域（name + version + url 整段）画下划线
        if (titleTextHovered)
        {
            const int lineY = y + h - 3;
            const int totalW = nameW + gap1 + versionW + gap2 + urlW;
            g.setColour (PinkXP::selInk);
            g.fillRect (x0, lineY, totalW, 1);
        }

        // 缓存实际绘制宽度，供 mouseMove / mouseDown 精确命中（参考 titleTextHovered）
        cachedTitleTextW = nameW + gap1 + versionW + gap2 + urlW;

        // P02 状态徽章：桌面底层贴墙 [WALL/贴墙] 与智能节能 [ECO/节能] / [PAUSED/已暂停]
        if (! isPluginHost)
        {
            int badgeX = x0 + cachedTitleTextW + PinkXP::ui (10);
            const int rightButtonsLeftX = (stickActive ? getCloseButtonBounds().getX()
                                                       : getMinimiseButtonBounds().getX());
            const int badgeLimitX = rightButtonsLeftX - PinkXP::ui (6);
            const auto badgeFont = PinkXP::getFont (9.5f, juce::Font::bold);
            const int badgeH = juce::jmax (14, tb.getHeight() - PinkXP::ui (8));
            const int badgeY = tb.getY() + (tb.getHeight() - badgeH) / 2;
            const int badgeDy = juce::roundToInt (PinkXP::opticalNudge (badgeFont));

            auto drawStatusBadge = [&] (const juce::String& label, juce::Colour bg, juce::Colour fg)
            {
                const int padX = PinkXP::ui (5);
                const int bw   = badgeFont.getStringWidth (label) + padX * 2;
                if (badgeX + bw > badgeLimitX)
                    return;
                const juce::Rectangle<int> rc (badgeX, badgeY, bw, badgeH);
                g.setColour (bg);
                g.fillRect (rc);
                g.setColour (PinkXP::dark);
                g.drawRect (rc, 1);
                g.setColour (fg);
                g.setFont (badgeFont);
                g.drawText (label, rc.translated (0, badgeDy), juce::Justification::centred, false);
                badgeX += bw + PinkXP::ui (4);
            };

            if (powerThrottleMode_ == y2k::standalone::PowerThrottleMode::silenceEco)
            {
                const auto ecoFg = (PinkXP::warn.getPerceivedBrightness() > 0.52f)
                                       ? juce::Colour (0xff1a0a10)
                                       : juce::Colours::white;
                drawStatusBadge (y2k::tr ("ECO"), PinkXP::warn, ecoFg);
            }
            else if (powerThrottleMode_ == y2k::standalone::PowerThrottleMode::frozen)
                drawStatusBadge (y2k::tr ("PAUSED"), PinkXP::face, PinkXP::ink);
        }

        // 标题栏下沿 1px 分割线（与 ModulePanel 视觉一致；霓虹风格下换成灯管亮色）
        g.setColour (PinkXP::titleBarDividerColour());
        g.fillRect (tb.getX(), tb.getBottom(), tb.getWidth(), 1);

        // 3) 右上角按钮组（从右到左：关闭 × / 固定置顶 ★ / 最小化 _ / 锁定 L ）
        //    · 插件宿主模式（VST3 等）：完全不画按钮 —— 宿主自带系统级
        //      最小化/关闭按钮，我们只保留"软件名 + 版本号 + 官网"文字抬头。
        //    样式完全参考 XP：drawRaised + hover 粉色 + pressed 凹陷
        if (! isPluginHost)
        {
            // #16: 冗余锁定布局按钮（L）已删除；仅绘制最小化 / 置顶 / 关闭按钮
            // 3a) 最小化按钮 + 3b) 固定（置顶）按钮
            //   stick 模式（AppBar 驻留）下隐藏。
            if (! stickActive)
            {
                PinkXP::drawTitleBarIconButton (g, getMinimiseButtonBounds(), "_",
                                                minButtonHovered, minButtonPressed, false,
                                                12.0f, -1, -3);

                PinkXP::drawTitleBarIconButton (g, getPinButtonBounds(), "*",
                                                pinButtonHovered, pinButtonPressed, alwaysOnTopActive,
                                                14.0f, -1, -2);
            }

            // 3c) 关闭按钮："x"（统一走 PinkXP::drawTitleBarCloseButton，适配 6 套皮肤与全部主题）
            PinkXP::drawTitleBarCloseButton (g, getCloseButtonBounds(),
                                             closeButtonHovered, closeButtonPressed);
        }
    }
}

// ----------------------------------------------------------
// 布局：方案乙（完全铺满）
//   titleBar (26px) | workspace（自带底部 toolbar 36px） —— 三段占满整个 Editor
//   workspace 内部的 toolbar 会自动占据最底部 36px（由 ModuleWorkspace 处理）
// ----------------------------------------------------------
void Y2KmeterAudioProcessorEditor::checkManualResizeExitFromPseudoFullScreen() noexcept
{
    if (! pseudoFullScreen
        || isPluginHost
        || applyingPseudoFullScreenGeometry_
        || peerRebuildInProgress_
        || editorBeingDestructed.load (std::memory_order_acquire)
        || mainWindowHiddenInTray_
        || wallpaperModeActive_)
    {
        return;
    }

    auto* top = getTopLevelComponent();
    if (top == nullptr || top == this || ! top->isShowing())
        return;

    auto* rw = dynamic_cast<juce::ResizableWindow*> (top);
    if (rw != nullptr && (rw->isMinimised() || rw->isFullScreen()))
        return;

   #if JUCE_WINDOWS
    if (! y2kScreenSimulationActive() && ! pseudoFullScreenRectPx.isEmpty())
    {
        const auto winPx = y2kGetWindowRectPx (top);
        if (winPx.isEmpty() || winPx.getX() <= -16000 || winPx.getY() <= -16000)
            return;

        Y2KMonitorPx mon;
        const bool haveMon  = y2kGetMonitorPxForWindow (top, mon) && ! mon.work.isEmpty();
        const bool workSame = (! haveMon || pseudoFullScreenWorkPx.isEmpty() || mon.work == pseudoFullScreenWorkPx);
        const bool mouseDragging = juce::ModifierKeys::getCurrentModifiersRealtime().isLeftButtonDown();
        constexpr int kTolPx = 4;
        if ((workSame || mouseDragging)
            && (std::abs (winPx.getX()      - pseudoFullScreenRectPx.getX())      > kTolPx
             || std::abs (winPx.getY()      - pseudoFullScreenRectPx.getY())      > kTolPx
             || std::abs (winPx.getWidth()  - pseudoFullScreenRectPx.getWidth())  > kTolPx
             || std::abs (winPx.getHeight() - pseudoFullScreenRectPx.getHeight()) > kTolPx))
        {
            // 用户通过拖拽窗口上/下/左/右边缘或边角手动缩放了全屏窗口：
            // 立即退出伪全屏标记，释放抬头拖拽移动能力，同时保留用户刚拖出的当前窗口几何。
            pseudoFullScreen               = false;
            pseudoFullScreenBounds         = {};
            pseudoFullScreenRectPx         = {};
            pseudoFullScreenWorkPx         = {};
            pseudoFullScreenEdgeCheckTicks = 0;
            preFullScreenBounds            = {};
            preFullScreenRectPx            = {};
        }
        return;
    }
   #endif

    if (! pseudoFullScreenBounds.isEmpty())
    {
        const auto curB = top->getBounds();
        constexpr int kTolLogical = 3;
        if (std::abs (curB.getX()      - pseudoFullScreenBounds.getX())      > kTolLogical
         || std::abs (curB.getY()      - pseudoFullScreenBounds.getY())      > kTolLogical
         || std::abs (curB.getWidth()  - pseudoFullScreenBounds.getWidth())  > kTolLogical
         || std::abs (curB.getHeight() - pseudoFullScreenBounds.getHeight()) > kTolLogical)
        {
            pseudoFullScreen       = false;
            pseudoFullScreenBounds = {};
            preFullScreenBounds    = {};
            preFullScreenRectPx    = {};
        }
    }
}

void Y2KmeterAudioProcessorEditor::beginInteractiveWindowResize()
{
    if (explicitInteractiveResizeActive_)
        return;

    explicitInteractiveResizeActive_ = true;
    if (autoInteractiveResizeActive_)
    {
        autoResizeSettleTimer_.stopTimer();
        autoInteractiveResizeActive_ = false;
        // 复用已持有的 1 次 PinkXP 引用计数
        return;
    }

    PinkXP::beginInteractiveWindowResize();
}

void Y2KmeterAudioProcessorEditor::endInteractiveWindowResize()
{
    if (! explicitInteractiveResizeActive_)
        return;

    explicitInteractiveResizeActive_ = false;
    if (! autoInteractiveResizeActive_)
    {
        PinkXP::endInteractiveWindowResize();
        finishInteractiveWindowResizeVisuals();
    }
}

void Y2KmeterAudioProcessorEditor::notifyImplicitWindowResizeTick()
{
    const juce::Point<int> curSize (getWidth(), getHeight());
    if (curSize == lastResizeSize_)
        return;

    const bool hadPrev = (lastResizeSize_.x > 0 && lastResizeSize_.y > 0);
    lastResizeSize_ = curSize;

    if (! hadPrev || explicitInteractiveResizeActive_ || editorBeingDestructed.load (std::memory_order_acquire))
        return;

    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    if (autoInteractiveResizeActive_)
    {
        autoResizeSettleTimer_.startTimer (120);
    }
    else if (lastImplicitResizeMs_ > 0.0 && (nowMs - lastImplicitResizeMs_) <= 90.0)
    {
        // 90ms 内连续第 2 次尺寸变化（macOS 原生拖边 / VST3 宿主连续缩放）：进入轻量实时拖拽态，
        // 单次程序化 setSize（启动恢复 / 切换预设 / 自动化单测）不受影响。
        autoInteractiveResizeActive_ = true;
        PinkXP::beginInteractiveWindowResize();
        autoResizeSettleTimer_.startTimer (120);
    }
    lastImplicitResizeMs_ = nowMs;
}

void Y2KmeterAudioProcessorEditor::settleAutoInteractiveWindowResize()
{
    if (! autoInteractiveResizeActive_)
        return;

    autoInteractiveResizeActive_ = false;
    if (! explicitInteractiveResizeActive_)
    {
        PinkXP::endInteractiveWindowResize();
        finishInteractiveWindowResizeVisuals();
    }
}

void Y2KmeterAudioProcessorEditor::finishInteractiveWindowResizeVisuals()
{
    if (editorBeingDestructed.load (std::memory_order_acquire))
        return;

    invalidateDesktopCache();
    if (workspace != nullptr)
        workspace->onInteractiveWindowResizeEnded();
    repaint();
    RequestGlFrame();
}

void Y2KmeterAudioProcessorEditor::resized()
{
    checkManualResizeExitFromPseudoFullScreen();
    notifyImplicitWindowResizeTick();
    // 注意：这里**不再**无条件 invalidateDesktopCache()。
    //   · rebuildDesktopCacheIfNeeded() 内部已经做了 bounds 对比，workspace 尺寸
    //     真正变化时会自己走重建分支；
    //   · 模块冒前 / 拖动 / hide-chrome 过渡等场景会触发 Editor::resized()，但
    //     workspace.getBounds() 通常不变，没必要把整张背景纹理扔掉重传 GPU。
    //   · 主题切换仍会在 themeSubscribe 回调里显式调用 invalidateDesktopCache()。
    //   · 这一改动对 Windows 路径无影响（行为等价），对 macOS 能避免每次 resize
    //     触发整张 workspace 尺寸 RGB Image 重建 + legacy NSOpenGLContext 的同步
    //     纹理 upload，是 macOS 多模块卡顿的关键修复之一。

    auto r = getLocalBounds();
    // chrome 可见时顶部让给 TitleBar；chrome 隐藏时让 workspace 占满整个窗口，
    //   浮层 overlay 作为"最底层 child"铺在顶部 titleBarHeight 区域，会被模块自然遮挡。
    // 插件宿主模式（VST3 等）：也为标题栏预留 titleBarHeight —— 我们会画一个
    //   "精简抬头"（只有软件名 + 版本号 + 官网文字，无右侧最小化/固定/关闭按钮），
    //   宿主窗口已提供自己的系统标题栏和边框，不会与此抬头冲突。
#ifndef Y2KMETER_MILKDROP_ONLY
    if (! chromeDim)
        r.removeFromTop (PinkXP::ui(titleBarHeight));
#endif
    // workspace 始终保持 100% 原始尺寸：Steam 老用户邀评横条采用零裁切悬浮底条，
    // 绝不从 workspace 扣减高度，杜绝压住底排仪表读数或污染用户布局。
    // 动态壁纸且进入前非全屏时：保持进入前逻辑宽高水平竖直居中（绝不放大仪表）；
    // chrome 尚未隐藏前必须在居中舞台内同源扣除顶部标题栏高度，确保 Stick / 普通窗切换 setChromeVisible(false)
    // 时 preCanvas 精确等于仪表原始高度，纵向等比填满后底边 0px 留白。
    if (isWallpaperStageCentered())
    {
        auto stageRc = getWallpaperStageBoundsLogical();
       #ifndef Y2KMETER_MILKDROP_ONLY
        if (! chromeDim)
            stageRc.removeFromTop (PinkXP::ui (titleBarHeight));
       #endif
        workspace->setBounds (stageRc);
    }
    else
    {
        workspace->setBounds (r);
    }

    // Steam 老用户温和邀评非模态悬浮底条：内缩 10px，停靠在底部工具栏正上方 6px 处 + 4px 硬偏移阴影
    if (steamReviewBanner_ != nullptr && steamReviewBanner_->isVisible())
    {
        const auto wsPos  = workspace->getPosition();
        const auto canvas = workspace->getCanvasArea().translated (wsPos.x, wsPos.y);
        const int shadow  = y2k::review::SteamReviewBanner::kShadowMargin;
        const int marginX = PinkXP::ui (10);
        const int marginB = PinkXP::ui (6);
        const int cardW   = juce::jmax (240, canvas.getWidth() - marginX * 2 - shadow);
        const int cardH   = steamReviewBanner_->computeRequiredHeight (cardW);
        const int bx      = canvas.getX() + marginX;
        const int by      = juce::jmax (canvas.getY() + 4, canvas.getBottom() - marginB - cardH - shadow);
        steamReviewBanner_->setBounds (bx, by, cardW + shadow, cardH + shadow);
        steamReviewBanner_->toFront (false);
    }

    // 浮层固定在顶部，与 TitleBar 同尺寸（Editor 同宽 × titleBarHeight）。
    if (chromeHiddenOverlay != nullptr)
        chromeHiddenOverlay->setBounds (0, 0, getWidth(), PinkXP::ui(titleBarHeight));

    // 教程覆盖层始终铺满整个 Editor，并同步聚光灯目标坐标
    if (tutorialOverlay != nullptr && tutorialOverlay->isVisible())
    {
        tutorialOverlay->setBounds (getLocalBounds());
        updateOnboardingSpotlightGeometry();
    }

    // Toybox 叠加层：缩放窗口后同步 bounds，否则新增区域内 emoji 不显示（FIX-4 / B-04）
    if (toyDirector != nullptr && toyDirector->overlay != nullptr &&
        toyDirector->overlay->getParentComponent() != nullptr)
        toyDirector->overlay->setBounds (getLocalBounds());

    // 同步 workspace 的 hit-test 挖洞（按钮位置依赖 getWidth()，resize 后必须重新计算）
    updateWorkspaceHitTestHoles();

    if (videoExportBusyShield_ != nullptr && videoExportBusyShield_->isVisible())
    {
        videoExportBusyShield_->setBounds (getLocalBounds());
        videoExportBusyShield_->toFront (false);
    }

    // Hide 悬停浮层：标题栏条带随窗口宽度变化，穿透矩形同步刷新
    if (chromeRevealed && workspace != nullptr)
        workspace->setOverlayPassThroughRect (getTitleBarBounds().withTrimmedBottom (-1)
                                              - workspace->getPosition());

    // 插件模式下实时把 Editor 尺寸写回 Processor：host 调用 getStateInformation
    //   时会把最新尺寸一起序列化，下一次重新打开编辑器窗口时即可恢复。
    //   · Standalone 不走此路径（PropertiesFile 体系自行处理位置+尺寸）；
    //   · 析构期间 (editorBeingDestructed) 不再写回：FL Studio 等宿主在关闭
    //     嵌入子窗口的瞬间会先把插件视图 resize 到 ~175×85 这种极小中间态
    //     （目的是让窗口先从屏幕上隐形），若此时回写到 savedEditorSize，下次
    //     重新打开插件窗口就会恢复成这个异常小尺寸；
    //   · 写入下限提到 400×300：该阈值大于任何正常可用的最小 Editor 尺寸
    //     （标题栏 26 + toolbar 36 + 至少一行模块 ≈ 需要 300+ 高度），但又
    //     远小于构造默认值 960×640，起到"防止宿主偷偷塞小尺寸"的护栏作用，
    //     同时不会阻碍用户主动把窗口拉到合理的较小尺寸。
    if (isPluginHost && ! editorBeingDestructed)
    {
        constexpr int kMinPersistW = 400;
        constexpr int kMinPersistH = 300;

        const int w = getWidth();
        const int h = getHeight();
        if (w >= kMinPersistW && h >= kMinPersistH)
            processor.setSavedEditorSize (w, h);
    }
}

void Y2KmeterAudioProcessorEditor::parentHierarchyChanged()
{
    // --------------------------------------------------------------------
    // Windows VST3 卡死修复 —— 强制使用软件渲染引擎
    //
    // 背景（基于 dump 栈实证）：
    //   JUCE 8 在 Windows 默认启用 Direct2D 渲染器；Direct2D 用
    //   SharedResourcePointer<DxgiAdapters>（DLL 级 static shared_ptr）缓存
    //   D3D11/DXGI 设备。当 FL Studio / 某些 DAW 刷新/删除 VST3 时会调用
    //   FreeLibrary，CRT 在 DLL_PROCESS_DETACH 路径（持有 loader lock 的上下文）
    //   里执行 atexit 析构链，触发 DxgiAdapters 析构 → ID3D11Device 释放 →
    //   AMD 驱动 atidxx64.dll::CDevice::DestroyDriverInstance 内部 SleepEx
    //   等待 GPU fence / worker thread，而 loader lock 又阻塞了那些线程的推进，
    //   主线程从此无限 Sleep（= 进程未响应 / 宿主卡死）。
    //
    //   解决方案：在 peer 刚拿到时把渲染引擎切到 Software（index 0），
    //   让 Direct2D 全局资源根本不被构造，DLL 卸载链路上就没有 AMD 驱动销毁
    //   环节，彻底避开 loader lock 死等。
    //
    // 限定范围：
    //   · 仅 Windows 生效（mac/Linux 没有该问题）。
    //   · peer 可用且有 Direct2D 可选项时才切换（少数旧系统仅 Software 一档，
    //     此时 setCurrentRenderingEngine 是 no-op）。
    //   · 只做一次：首次切换成功后 renderingEngineConfigured 置 true，后续
    //     parentHierarchyChanged 不再重复（避免用户手动切回 Direct2D 后被覆盖）。
    //
    // 代价：Windows 下 UI 由 GDI/软件光栅绘制，性能略降。对当前插件（UI 主要为
    //   低频仪表 + 频谱小图，且我们另外开启了 OpenGLContext 兜底）几乎无感知。
    // --------------------------------------------------------------------
   #if JUCE_WINDOWS
    if (! renderingEngineConfigured)
    {
        if (auto* peer = getPeer())
        {
            const auto engines = peer->getAvailableRenderingEngines();
            if (engines.size() > 1)
            {
                peer->setCurrentRenderingEngine (0); // 0 = Software Renderer
            }
            renderingEngineConfigured = true;
        }
    }
   #endif

    juce::AudioProcessorEditor::parentHierarchyChanged();
    syncTopLevelUndoKeyListener();
    if (! isPluginHost && ! mainWindowHiddenInTray_)
        enforceAlwaysFloatingAboveMain();
}

bool Y2KmeterAudioProcessorEditor::TopLevelUndoKeyListener::keyPressed (
    const juce::KeyPress& key, juce::Component* originatingComponent)
{
    if (editor_.isMilkdropExportBusy())
        return true;

    if (dynamic_cast<juce::TextEditor*> (originatingComponent) != nullptr
        || dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;

    // 纯仪表隐藏态：Esc 立即解除隐藏模式（壁纸模式下不解除壁纸纯仪表态；模态弹窗打开时让模态窗自己消费 Esc）
    if (key == juce::KeyPress::escapeKey
        && editor_.isPureMeterLocked()
        && ! editor_.wallpaperModeActive_
        && juce::Component::getCurrentlyModalComponent() == nullptr)
    {
        editor_.setChromeVisible (true);
        return true;
    }

    if (! editor_.isPluginHost)
    {
        const auto mods = key.getModifiers();
        const int  code = key.getKeyCode();
       #if JUCE_MAC
        const bool isShareCombo = mods.isCommandDown() && mods.isShiftDown() && ! mods.isCtrlDown() && ! mods.isAltDown()
                               && (code == 'S' || code == 's');
       #else
        const bool isShareCombo = mods.isCtrlDown() && mods.isShiftDown() && ! mods.isAltDown()
                               && (code == 'S' || code == 's');
       #endif
        if (isShareCombo)
        {
            editor_.openShareCardDialog();
            return true;
        }
    }

    if (! editor_.isPluginHost)
    {
        const auto mods = key.getModifiers();
        const int  code = key.getKeyCode();
        if (mods.isCtrlDown() && ! mods.isAltDown() && ! mods.isShiftDown()
            && (code == 'P' || code == 'p'))
        {
            if (editor_.onCtrlPShortcutPressed)
            {
                editor_.onCtrlPShortcutPressed();
                return true;
            }
        }
    }
    if (editor_.workspace != nullptr && editor_.workspace->handleUndoRedoKeyPress (key))
        return true;
    return false;
}

void Y2KmeterAudioProcessorEditor::syncTopLevelUndoKeyListener()
{
    auto* newHost = (! isPluginHost) ? getTopLevelComponent() : nullptr;
    if (newHost == this)
        newHost = nullptr;

    auto* oldHost = topLevelUndoKeyHost_.getComponent();
    if (oldHost == newHost)
        return;

    if (oldHost != nullptr)
        oldHost->removeKeyListener (&topLevelUndoKeyListener_);
    topLevelUndoKeyHost_ = newHost;
    if (newHost != nullptr)
        newHost->addKeyListener (&topLevelUndoKeyListener_);
}

juce::ValueTree Y2KmeterAudioProcessorEditor::captureHostWindowState (bool includeFloatingAndModes)
{
    juce::ValueTree s ("HostWindowState");
    s.setProperty ("editorW", getWidth(),  nullptr);
    s.setProperty ("editorH", getHeight(), nullptr);
    s.setProperty ("pseudoFullScreen", pseudoFullScreen, nullptr);
    if (pseudoFullScreen)
    {
        s.setProperty ("preFsX", preFullScreenBounds.getX(), nullptr);
        s.setProperty ("preFsY", preFullScreenBounds.getY(), nullptr);
        s.setProperty ("preFsW", preFullScreenBounds.getWidth(), nullptr);
        s.setProperty ("preFsH", preFullScreenBounds.getHeight(), nullptr);
        s.setProperty ("preFsPxX", preFullScreenRectPx.getX(), nullptr);
        s.setProperty ("preFsPxY", preFullScreenRectPx.getY(), nullptr);
        s.setProperty ("preFsPxW", preFullScreenRectPx.getWidth(), nullptr);
        s.setProperty ("preFsPxH", preFullScreenRectPx.getHeight(), nullptr);
       #if JUCE_WINDOWS
        if (! pseudoFullScreenRectPx.isEmpty())
        {
            s.setProperty ("pseudoFsPxX", pseudoFullScreenRectPx.getX(),      nullptr);
            s.setProperty ("pseudoFsPxY", pseudoFullScreenRectPx.getY(),      nullptr);
            s.setProperty ("pseudoFsPxW", pseudoFullScreenRectPx.getWidth(),  nullptr);
            s.setProperty ("pseudoFsPxH", pseudoFullScreenRectPx.getHeight(), nullptr);
        }
       #endif
    }

    if (auto* ec = getConstrainer())
    {
        s.setProperty ("eMinW", ec->getMinimumWidth(),  nullptr);
        s.setProperty ("eMinH", ec->getMinimumHeight(), nullptr);
        s.setProperty ("eMaxW", ec->getMaximumWidth(),  nullptr);
        s.setProperty ("eMaxH", ec->getMaximumHeight(), nullptr);
    }

    auto* top = getTopLevelComponent();
    if (! isPluginHost && top != nullptr && top != this)
    {
        const auto tb = top->getBounds();
        s.setProperty ("hasTop", true, nullptr);
        s.setProperty ("winX", tb.getX(),      nullptr);
        s.setProperty ("winY", tb.getY(),      nullptr);
        s.setProperty ("winW", tb.getWidth(),  nullptr);
        s.setProperty ("winH", tb.getHeight(), nullptr);

       #if JUCE_WINDOWS
        if (! y2kScreenSimulationActive())
        {
            const auto px = y2kGetWindowRectPx (top);
            if (! px.isEmpty())
            {
                s.setProperty ("winPxX", px.getX(),      nullptr);
                s.setProperty ("winPxY", px.getY(),      nullptr);
                s.setProperty ("winPxW", px.getWidth(),  nullptr);
                s.setProperty ("winPxH", px.getHeight(), nullptr);
            }
        }
       #endif

        if (auto* rw = dynamic_cast<juce::ResizableWindow*> (top))
        {
            if (auto* wc = rw->getConstrainer())
            {
                s.setProperty ("wMinW", wc->getMinimumWidth(),  nullptr);
                s.setProperty ("wMinH", wc->getMinimumHeight(), nullptr);
                s.setProperty ("wMaxW", wc->getMaximumWidth(),  nullptr);
                s.setProperty ("wMaxH", wc->getMaximumHeight(), nullptr);
            }
           #if JUCE_MAC
            s.setProperty ("macFullScreen", rw->isFullScreen(), nullptr);
           #endif
        }
    }

    if (includeFloatingAndModes && workspace != nullptr && ! isPluginHost)
    {
        syncFloatingWindowStatesToWorkspace();
        s.setProperty ("hasFloatingSnapshot", true, nullptr);
        // VirtuPet 与布局/撤回快照彻底解耦：绝不纳入 HostWindowState 浮窗快照。
        s.appendChild (workspace->saveFloatingModulesTree (/*includeVirtuPet=*/false).createCopy(), nullptr);

        s.setProperty ("hasWorkshopWindowModes", true, nullptr);
        s.setProperty ("chromeHidden", ! isChromeVisible(), nullptr);
        s.setProperty ("stickActive", isStickActive(), nullptr);
       #if JUCE_WINDOWS
        s.setProperty ("stickEdge", (int) stickEdge, nullptr);
        s.setProperty ("stickThickness", isStickActive() ? stickEditorThicknessForSave() : 0, nullptr);
       #endif
    }

    return s;
}

void Y2KmeterAudioProcessorEditor::restoreHostWindowState (const juce::ValueTree& state)
{
    if (! state.hasType ("HostWindowState"))
        return;
   #if JUCE_MAC
    if (onWindowGeometryChangeRequested)
        onWindowGeometryChangeRequested();
   #endif

    auto* top = getTopLevelComponent();
    auto* rw  = (top != nullptr && top != this)
                    ? dynamic_cast<juce::ResizableWindow*> (top) : nullptr;

    // 1) 先临时放宽 Editor 与顶层窗口的尺寸限制
    relaxWindowResizeLimits();

    // 2) 还原伪全屏与 macOS 原生全屏状态
    pseudoFullScreen = (bool) state.getProperty ("pseudoFullScreen", false);
    if (pseudoFullScreen)
    {
        preFullScreenBounds = { (int) state.getProperty ("preFsX", 0),
                                (int) state.getProperty ("preFsY", 0),
                                (int) state.getProperty ("preFsW", 960),
                                (int) state.getProperty ("preFsH", 640) };
        preFullScreenRectPx = { (int) state.getProperty ("preFsPxX", 0),
                                (int) state.getProperty ("preFsPxY", 0),
                                (int) state.getProperty ("preFsPxW", 0),
                                (int) state.getProperty ("preFsPxH", 0) };
       #if JUCE_WINDOWS
        pseudoFullScreenRectPx = { (int) state.getProperty ("pseudoFsPxX", 0),
                                   (int) state.getProperty ("pseudoFsPxY", 0),
                                   (int) state.getProperty ("pseudoFsPxW", 0),
                                   (int) state.getProperty ("pseudoFsPxH", 0) };
        pseudoFullScreenWorkPx = {};
        pseudoFullScreenEdgeCheckTicks = 0;
       #endif
    }
    else
    {
        preFullScreenBounds = {};
        preFullScreenRectPx = {};
        pseudoFullScreenRectPx = {};
        pseudoFullScreenWorkPx = {};
        pseudoFullScreenEdgeCheckTicks = 0;
    }

   #if JUCE_MAC
    const uint64_t gen = ++hostWindowRestoreGen_;
    if (rw != nullptr && state.hasProperty ("macFullScreen"))
    {
        // 透明 / 透明穿底保护：透明背景下不恢复原生全屏（独立 Space 背后纯黑）
        const bool wantFs = (bool) state.getProperty ("macFullScreen", false)
                         && ! PinkXP::isTransparentBackdrop();
        if (rw->isFullScreen() != wantFs)
        {
            // macOS 原生全屏切换（Space 动画）是异步的：先冻结 workspace 的越界夹紧，
            //   轮询等待 isFullScreen() 到达目标态后再恢复几何、尺寸约束与最终布局，
            //   避免在过渡动画期被旧尺寸夹坏（与 applyLayoutPreset 的 bug4 修复同源）。
            if (workspace != nullptr && ! workspace->isStartupRestorePending())
            {
                workspace->setStartupRestorePending (true);
                macFsRestoreHoldActive_ = true;
            }

            rw->setFullScreen (wantFs);

            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> self (this);
            juce::ValueTree stateCopy = state.createCopy();
            juce::Timer::callAfterDelay (50, [self, stateCopy, wantFs, gen]() mutable
            {
                continueRestoreHostWindowStateAfterFullScreen (
                    self, std::move (stateCopy), wantFs, gen, 50);
            });
            return;
        }
    }
   #endif

    applyRestoredHostWindowGeometry (state);
}

#if JUCE_MAC
void Y2KmeterAudioProcessorEditor::continueRestoreHostWindowStateAfterFullScreen (
    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> self,
    juce::ValueTree state,
    bool wantFs,
    uint64_t gen,
    int triesLeft)
{
    auto* ed = self.getComponent();
    if (ed == nullptr || ed->editorBeingDestructed || ed->hostWindowRestoreGen_ != gen)
        return;

    if (auto* rw = dynamic_cast<juce::ResizableWindow*> (ed->getTopLevelComponent()))
    {
        if (rw->isFullScreen() != wantFs && triesLeft > 0)
        {
            juce::Timer::callAfterDelay (50, [self, state = std::move (state), wantFs, gen, triesLeft]() mutable
            {
                continueRestoreHostWindowStateAfterFullScreen (
                    self, std::move (state), wantFs, gen, triesLeft - 1);
            });
            return;
        }
    }

    ed->applyRestoredHostWindowGeometry (state);
}
#endif

void Y2KmeterAudioProcessorEditor::applyRestoredHostWindowGeometry (const juce::ValueTree& state)
{
    const juce::ScopedValueSetter<bool> applyGuard (applyingPseudoFullScreenGeometry_, true);
    auto* top = getTopLevelComponent();
    auto* rw  = (top != nullptr && top != this)
                    ? dynamic_cast<juce::ResizableWindow*> (top) : nullptr;

    // 3) 恢复窗口几何（Standalone 恢复顶层窗口位置与尺寸；插件宿主/无外框恢复 Editor 尺寸）
    const int targetEdW = juce::jmax (120, (int) state.getProperty ("editorW", getWidth()));
    const int targetEdH = juce::jmax (80,  (int) state.getProperty ("editorH", getHeight()));

   #if JUCE_MAC
    const bool inMacNativeFs = (rw != nullptr && rw->isFullScreen());
   #else
    const bool inMacNativeFs = false;
   #endif

    if (! inMacNativeFs)
    {
        if (! isPluginHost && top != nullptr && top != this && (bool) state.getProperty ("hasTop", false))
        {
            const juce::Rectangle<int> winRect {
                (int) state.getProperty ("winX", top->getX()),
                (int) state.getProperty ("winY", top->getY()),
                juce::jmax (120, (int) state.getProperty ("winW", top->getWidth())),
                juce::jmax (80,  (int) state.getProperty ("winH", top->getHeight()))
            };

           #if JUCE_WINDOWS
            bool appliedPx = false;
            if (! y2kScreenSimulationActive() && state.hasProperty ("winPxW") && state.hasProperty ("winPxH"))
            {
                juce::Rectangle<int> pxRect {
                    (int) state.getProperty ("winPxX", 0),
                    (int) state.getProperty ("winPxY", 0),
                    (int) state.getProperty ("winPxW", 0),
                    (int) state.getProperty ("winPxH", 0)
                };
                if (pxRect.getWidth() > 0 && pxRect.getHeight() > 0 && y2kIsRectOnAnyMonitorPx (pxRect))
                {
                    Y2KMonitorPx mon;
                    if (y2kGetMonitorPxForPoint (pxRect.getCentre(), mon))
                        pxRect = y2kAvoidTrueFullScreenRectPx (pxRect, mon);
                    appliedPx = y2kMoveWindowToRectPx (top, pxRect);
                    if (appliedPx && pseudoFullScreen)
                        pseudoFullScreenRectPx = pxRect;
                }
            }
            if (! appliedPx)
            {
                top->setBounds (winRect);
                if (getWidth() != targetEdW || getHeight() != targetEdH)
                    setSize (targetEdW, targetEdH);
                if (! y2kScreenSimulationActive())
                    if (const HWND hwnd = y2kGetWindowHwnd (top))
                        y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (hwnd);
            }
            y2kReapplyDwmTransparencyIfActive (top);
           #else
            top->setBounds (winRect);
            if (getWidth() != targetEdW || getHeight() != targetEdH)
                setSize (targetEdW, targetEdH);
           #endif
        }
        else
        {
            setSize (targetEdW, targetEdH);
        }
    }

    // 4) 统一回写当前模式对应的窗口尺寸约束（绝不再恢复旧快照里漂移的 min/max）
    syncWindowResizeLimits();

    // 5) 立即同步布局 workspace canvas，确保随后的 restoreSnapshotInPlace 拿到准确画布尺寸
   #if JUCE_MAC
    if (macFsRestoreHoldActive_)
    {
        macFsRestoreHoldActive_ = false;
        if (workspace != nullptr)
            workspace->setStartupRestorePending (false);
    }
   #endif
    resized();
    if (workspace != nullptr)
        workspace->resized();

    if ((bool) state.getProperty ("hasWorkshopWindowModes", false)
        && workspace != nullptr && ! isPluginHost)
    {
        const bool wantStick        = (bool) state.getProperty ("stickActive", false);
        const bool wantChromeHidden = (bool) state.getProperty ("chromeHidden", false);
        const int  wantStickEdge    = (int)  state.getProperty ("stickEdge", 0);
        const int  wantStickThick   = (int)  state.getProperty ("stickThickness", 0);
       #if JUCE_WINDOWS
        const bool stickDiffers = (wantStick != isStickActive())
                               || (wantStick && ((int) stickEdge != wantStickEdge
                                                 || (wantStickThick > 0
                                                     && std::abs (stickEditorThicknessForSave() - wantStickThick) > 4)));
       #else
        const bool stickDiffers = (wantStick != isStickActive());
       #endif
        if (stickDiffers || wantChromeHidden != (! isChromeVisible()))
            applyWorkshopWindowModes (wantStick, wantStickEdge, wantStickThick, wantChromeHidden, 0, 0);
    }

    if ((bool) state.getProperty ("hasFloatingSnapshot", false)
        && workspace != nullptr && ! isPluginHost)
    {
        syncFloatingWindowStatesToWorkspace();
        const auto currentFloating = workspace->saveFloatingModulesTree (/*includeVirtuPet=*/false);
        const auto targetFloating  = state.getChildWithName ("PBEQ_FloatingModules");
        const int  targetCount     = targetFloating.isValid() ? targetFloating.getNumChildren() : 0;
        int nonPetFloatingWndCount = 0;
        for (const auto& wnd : floatingWindows_)
            if (wnd != nullptr && wnd->getHostedModule() != nullptr
                && wnd->getHostedModule()->getModuleType() != ModuleType::virtuPet)
                ++nonPetFloatingWndCount;
        const bool sameFloating    = (nonPetFloatingWndCount == targetCount)
                                  && (targetCount == 0
                                          ? (currentFloating.getNumChildren() == 0)
                                          : currentFloating.isEquivalentTo (targetFloating));
        if (! sameFloating)
        {
            closeAllFloatingWindowsForLayoutSwap (/*preserveVirtuPet=*/true);
            if (targetFloating.isValid() && targetCount > 0)
            {
                workspace->loadFloatingModulesFromTree (targetFloating.createCopy(), /*preserveVirtuPet=*/true);
                restoreFloatingWindowsFromWorkspace();
                for (auto& wnd : floatingWindows_)
                {
                    if (wnd == nullptr)
                        continue;
                    if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
                        continue;
                    if (wnd->isMinimised())
                        wnd->setMinimised (false);
                    if (! wnd->isVisible())
                        wnd->setVisible (true);
                }
                enforceAlwaysFloatingAboveMain();
            }
            else if (hasEmbeddedMilkdropModule()
                     && ! milkdrop_renderer_suspended_.load (std::memory_order_acquire))
            {
                ResumeMilkdropEditorRendererAfterFloating();
            }
            notifyFloatingWindowsChanged();
        }
    }

   #if JUCE_WINDOWS
    if (stickActive)
        redockStickAfterGeometryChange();
   #endif
    if (alwaysOnTopActive)
        setAlwaysOnTopActive (true);
}

void Y2KmeterAudioProcessorEditor::visibilityChanged()
{
    if (! trayFullStandbyActive_)
        processor.setAnalysisActive(true);

    // 低分辨率适配：首次上屏时按所在显示器分辨率计算 UI 密度缩放，
    // 让标题栏 / 工具栏 / 模块 chrome 在低分辨率下更紧凑。
    if (! mainWindowHiddenInTray_)
        updateUiScaleForCurrentDisplay();

    // 默认启用"固定窗口置顶"（alwaysOnTopActive 初始 true）：
    //   · 仅在 Standalone 下应用（插件模式下顶层是宿主窗口，setAlwaysOnTop
    //     会影响宿主行为，且多数 DAW 会忽略该调用，但为避免副作用，限定
    //     Standalone 场景）。
    //   · visibilityChanged 是 getTopLevelComponent() 已指向实际顶层 Y2KMainWindow
    //     的最早时机；构造器里调 getTopLevelComponent() 可能还是 Editor 自己。
    //   · 只在首次 visibilityChanged 做一次，避免每次隐藏/显示时反复强推。
    //   · 通过 setAlwaysOnTopActive() 强推（内部做 false→true 绕开 JUCE 早退），
    //     防止"按钮显按下但实际未置顶"的 bug。
    if (! initialAlwaysOnTopApplied
        && juce::JUCEApplicationBase::isStandaloneApp())
    {
        if (auto* top = getTopLevelComponent())
        {
            if (top != this)
            {
                setAlwaysOnTopActive (alwaysOnTopActive);
                syncWindowResizeLimits();
            }
        }
    }

    // v1.8.3 → v2.8.2：L 闸门不再依赖顶层窗口 constrainer，因此不需要"上屏后补做"，
    //   只需在顶层窗口就绪后同步一次缩放手柄的可交互状态即可（幂等）。
    applyUserResizeGate();

    if (! isPluginHost && ! mainWindowHiddenInTray_)
        enforceAlwaysFloatingAboveMain();
}

// ==========================================================
// 标题栏 / 关闭按钮几何
// ==========================================================
juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getTitleBarBounds() const
{
    return { 0, 0, getWidth(), PinkXP::ui(titleBarHeight) };
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getTitleTextBounds() const
{
    auto tb = getTitleBarBounds();
    const int x = tb.getX() + 28;
    const int rightButtonsLeftX = (stickActive ? getCloseButtonBounds().getX()
                                               : getMinimiseButtonBounds().getX());
    const int right = isPluginHost ? (tb.getRight() - 8)
                                   : (rightButtonsLeftX - 8);
    return { x, tb.getY(), juce::jmax (0, right - x), tb.getHeight() };
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getCloseButtonBounds() const
{
    auto tb = getTitleBarBounds();
    const int s = PinkXP::ui(closeButtonSize);
    const int y = tb.getY() + (tb.getHeight() - s) / 2;
    return { tb.getRight() - closeButtonMargin - s, y, s, s };
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getPinButtonBounds() const
{
    // stick 驻留态：置顶按钮隐藏，不占位（否则会与 L/× 之间留出一段空隙）
    if (stickActive) return {};

    // 关闭按钮左侧（中间那一个）：固定（置顶）按钮
    auto cb = getCloseButtonBounds();
    const int s = PinkXP::ui(closeButtonSize);
    const int gap = PinkXP::ui(titleButtonGap);
    return { cb.getX() - gap - s, cb.getY(), s, s };
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getMinimiseButtonBounds() const
{
    // stick 驻留态：最小化按钮隐藏，不占位
    if (stickActive) return {};

    // 固定（置顶）按钮左侧：最小化按钮
    auto pb = getPinButtonBounds();
    const int s = PinkXP::ui(closeButtonSize);
    const int gap = PinkXP::ui(titleButtonGap);
    return { pb.getX() - gap - s, pb.getY(), s, s };
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getLockButtonBounds() const
{
    // #16: 冗余锁定布局按钮已删除，返回空矩形（不绘制、不命中、不占位）
    return {};
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getFloatingCloseButtonBounds() const
{
    // chrome 隐藏态下的悬浮关闭按钮：右上角，距边距 4px
    constexpr int margin = 4;
    const int s = PinkXP::ui(closeButtonSize);
    return { getWidth() - margin - s, margin, s, s };
}

bool Y2KmeterAudioProcessorEditor::isPointOnWindowChromeButton (juce::Point<int> posInEditor) const noexcept
{
    if (! chromeDim)
    {
        if (getCloseButtonBounds().contains (posInEditor)
            || getPinButtonBounds().contains (posInEditor)
            || getMinimiseButtonBounds().contains (posInEditor))
            return true;
    }
    if (workspace != nullptr)
    {
        const auto wsPt = posInEditor - workspace->getPosition();
        if (workspace->isPureMeterMode() && workspace->isCornerShowButtonRevealed()
            && workspace->getCornerShowButtonBounds().contains (wsPt))
            return true;
        if (workspace->isToolbarShown())
        {
            const auto hideRc = workspace->getHideButtonForTest().getBounds();
            if (! hideRc.isEmpty() && hideRc.contains (wsPt))
                return true;
        }
    }
    return false;
}

// ==========================================================
// UI 密度缩放（低分辨率适配）
//   根据顶层窗口所在显示器的逻辑分辨率计算缩放因子并写入 PinkXP 全局。
//   只在缩放因子真正变化时触发一次 resized() + repaint()，避免频繁重排。
//
//   判据区域由 resolveUiScaleArea() 决定：
//     · Windows 用 totalArea —— userArea 会被任务栏和**我们自己的 AppBar 驻留**
//       压缩，stick 条拉高时会误判为矮屏；
//     · macOS 用 userArea —— 菜单栏 / Dock 是真实可用空间，且没有 stick/AppBar。
// ==========================================================
void Y2KmeterAudioProcessorEditor::updateUiScaleForCurrentDisplay()
{
    juce::Rectangle<int> displayArea;

   #if JUCE_WINDOWS
    // 混合 DPI 多屏：用 Win32 的 rcMonitor 物理尺寸 ÷ 该屏 scale 得到"逻辑分辨率"，
    //   作为档位判据。不用 Displays::getDisplayForRect：
    //     · 该函数是"交集面积最大"，窗口中心越过中缝时判定会翻转；
    //     · 上下排布 + 缩放不同时 JUCE 的逻辑矩形本身就被 updateToLogical()
    //       重排过（可能互相重叠），面积判据在这里没有意义。
    //   改为"窗口中心点所在显示器"，点判定是确定的，不会在两块屏之间来回跳。
    if (auto* top = getTopLevelComponent())
    {
        if (const HWND hwnd = y2kGetWindowHwnd (top))
        {
            RECT wr = {};
            if (GetWindowRect (hwnd, &wr) != FALSE)
            {
                const juce::Point<int> centre { (int) (wr.left + wr.right) / 2,
                                                (int) (wr.top + wr.bottom) / 2 };

                Y2KMonitorPx mon;
                if (y2kGetMonitorPxForPoint (centre, mon) && ! mon.total.isEmpty())
                {
                    const double s = mon.scale > 0.1 ? mon.scale : 1.0;
                    displayArea = { 0, 0,
                                    juce::roundToInt ((double) mon.total.getWidth()  / s),
                                    juce::roundToInt ((double) mon.total.getHeight() / s) };
                }
            }
        }
    }
   #endif

    if (displayArea.isEmpty())
    {
        if (auto* top = getTopLevelComponent())
        {
            const auto sb = (top == this) ? getScreenBounds() : top->getScreenBounds();
            if (auto* display = juce::Desktop::getInstance()
                                     .getDisplays()
                                     .getDisplayForRect (sb))
            {
                displayArea = resolveUiScaleArea (*display);
            }
        }
    }

    if (displayArea.isEmpty())
    {
        if (auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            displayArea = resolveUiScaleArea (*primary);
    }

    const float target = PinkXP::uiScaleForDisplay (displayArea);
    if (std::abs (target - PinkXP::uiScale()) < 0.001f)
        return;

    PinkXP::setUiScale (target);
    if (onboardingChooser_ != nullptr)
        onboardingChooser_->refreshLanguageAndTheme();
    if (tutorialOverlay != nullptr && tutorialOverlay->isVisible())
        tutorialOverlay->refreshLanguageAndTheme();
    if (steamReviewBanner_ != nullptr && steamReviewBanner_->isVisible())
        steamReviewBanner_->refreshLanguageAndTheme();
    if (steamResidentHandoffDialog_ != nullptr)
        steamResidentHandoffDialog_->refreshLanguageAndTheme();
    if (obsGuideDialog_ != nullptr)
        obsGuideDialog_->refreshLanguageAndTheme();
    if (exportVideoDialog_ != nullptr)
        exportVideoDialog_->refreshLanguageAndTheme();
    if (shareCardDialog_ != nullptr)
        shareCardDialog_->refreshLanguageAndTheme();

    resized();
    repaint();
}

void Y2KmeterAudioProcessorEditor::moved()
{
    juce::AudioProcessorEditor::moved();
    updateUiScaleForCurrentDisplay();
}

// ==========================================================
// 显示器拓扑兜底（Windows）
//   现场演出 / 副屏全屏场景常见：投影仪热拔、分辨率变化、任务栏自动隐藏、
//   主副屏互换。JUCE 没有订阅 Displays::Listener，这里用 10Hz 轮询兜底：
//     · 窗口已完全不在任何显示器上 → 拉回最近的显示器工作区（防丢窗）；
//     · 伪全屏的目标工作区变了（rcWork 变化 / 换了显示器）→ 重新贴合。
//   全部物理像素比较，不依赖 JUCE 的逻辑显示器表。
// ==========================================================
void Y2KmeterAudioProcessorEditor::ensureWindowOnScreen()
{
   #if JUCE_WINDOWS
    if (isPluginHost || stickActive || wallpaperModeActive_ || stickSuspendedForWallpaper_
        || ! isShowing() || y2kScreenSimulationActive())
        return;

    auto* top = getTopLevelComponent();
    if (top == nullptr || top == this)
        return;

    // 最小化时 GetWindowRect 返回 -32000 之类的哨兵值，绝不能在此时搬窗口
    auto* rw = dynamic_cast<juce::ResizableWindow*> (top);
    if (rw != nullptr && rw->isMinimised())
        return;

    // 0) 防御系统外部触发 SW_SHOWMAXIMIZED（如 Win+Up / 任务管理器最大化）：
    //    无边框窗口进入系统原生最大化会覆盖整屏触发真全屏 FSO（透明黑屏、遮挡任务栏），
    //    立刻转为安全的假全屏。
    if (rw != nullptr && rw->isFullScreen())
    {
        rw->setFullScreen (false);
        if (! pseudoFullScreen)
            togglePseudoFullScreenGeometry();
        return;
    }

    const auto winPx = y2kGetWindowRectPx (top);
    if (winPx.isEmpty())
        return;

    // 1) 完全离开所有显示器（拔屏 / 改分辨率 / 最小化后恢复异常）
    if (! y2kIsRectOnAnyMonitorPx (winPx))
    {
        // 注意：变量名不要用 near / far —— MSVC 保留这两个 16 位时代的关键字，
        //   用作标识符会直接报 C2059 语法错误。
        Y2KMonitorPx targetMon;
        const juce::Point<int> probe = winPx.getCentre();

        if (! y2kGetMonitorPxForPoint (probe, targetMon) || targetMon.work.isEmpty())
            return;

        const auto safeWork = y2kComputeSafePseudoFullScreenRectPx (targetMon);
        const auto targetRect = y2kAvoidTrueFullScreenRectPx (
            { safeWork.getX(), safeWork.getY(),
              juce::jmin (winPx.getWidth(),  safeWork.getWidth()),
              juce::jmin (winPx.getHeight(), safeWork.getHeight()) },
            targetMon);
        y2kMoveWindowToRectPx (top, targetRect);
        y2kReapplyDwmTransparencyIfActive (top);
        return;
    }

    Y2KMonitorPx mon;
    if (! y2kGetMonitorPxForWindow (top, mon) || mon.work.isEmpty())
        return;

    checkManualResizeExitFromPseudoFullScreen();

    // 2) 伪全屏：与"安全伪全屏目标矩形"（隐藏任务栏 / 无任务栏副屏时已扣 1 物理像素）比对，
    //    绝不用原始 mon.work 覆盖，否则会把 1px 防 FSO 护栏重新拉成真全屏导致透明变黑。
    if (pseudoFullScreen && ! pseudoFullScreenRectPx.isEmpty())
    {
        const bool coversNow = y2k::winfs::rectCoversMonitor (y2kToWinFsRect (winPx),
                                                              y2kToWinFsRect (mon.total));
        const bool workChanged = (mon.work != pseudoFullScreenWorkPx);
        const bool edgeRecheck = y2k::winfs::rectCoversMonitor (y2kToWinFsRect (mon.work),
                                                                y2kToWinFsRect (mon.total))
                                 && (++pseudoFullScreenEdgeCheckTicks >= 10);

        if (coversNow || workChanged || edgeRecheck)
        {
            pseudoFullScreenEdgeCheckTicks = 0;
            const auto desiredRect = y2kComputeSafePseudoFullScreenRectPx (mon);
            pseudoFullScreenWorkPx = mon.work;
            if (! desiredRect.isEmpty() && (desiredRect != pseudoFullScreenRectPx || coversNow))
            {
                pseudoFullScreenRectPx = desiredRect;
                y2kMoveWindowToRectPx (top, desiredRect);
                y2kReapplyDwmTransparencyIfActive (top);
            }
        }
        return;
    }

    // 3) 非伪全屏态安全网（全屏磁贴预设期间切隐藏任务栏 / 手动把窗口拖满整屏 / 历史存档）：
    //    仅在未按住鼠标拖拽时，将覆盖整块物理屏幕的无边框窗口收缩 1 物理像素退出 FSO。
    if (! juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown()
        && y2k::winfs::rectCoversMonitor (y2kToWinFsRect (winPx), y2kToWinFsRect (mon.total)))
    {
        const auto safeRect = y2kAvoidTrueFullScreenRectPx (winPx, mon);
        if (safeRect != winPx && ! safeRect.isEmpty())
        {
            y2kMoveWindowToRectPx (top, safeRect);
            y2kReapplyDwmTransparencyIfActive (top);
        }
    }
   #endif
}

// chrome 可见时恒为 1.0；chrome 隐藏时本函数已废弃（整个标题栏直接不绘制，
// 只留悬浮关闭按钮按自己的 hover 态切换透明度）。保留仅为兼容旧调用点。
float Y2KmeterAudioProcessorEditor::getChromeAlpha() const
{
    return 1.0f;
}

void Y2KmeterAudioProcessorEditor::handleCloseClicked()
{
    if (onCloseRequested)
    {
        onCloseRequested();
        return;
    }

    // Standalone 模式：请求应用退出（JUCE 会调用 StandaloneApp::systemRequestedQuit）
    // VST3 模式：顶层是 Editor 本身，调用 quit 无效；改为发 WM_CLOSE 到宿主无意义，
    //           直接忽略即可（关闭按钮在插件模式下仅视觉存在，宿主自带窗口 × 会关闭）。
    if (juce::JUCEApplicationBase::isStandaloneApp())
    {
        if (auto* app = juce::JUCEApplicationBase::getInstance())
            app->systemRequestedQuit();
    }
}

// 固定（置顶）：切换顶层窗口的 alwaysOnTop 属性
//   · Standalone：生效于自定义的 Y2KMainWindow（继承 DocumentWindow）
//   · 插件模式：顶层通常是宿主窗口，setAlwaysOnTop 会被 JUCE 向上调用；
//     宿主有时会忽略，但不会有负作用。
void Y2KmeterAudioProcessorEditor::handlePinClicked()
{
    setAlwaysOnTopActive (! alwaysOnTopActive);
}

// 直接设置"固定置顶"状态（供 handlePinClicked 与 StandaloneApp 恢复使用）
void Y2KmeterAudioProcessorEditor::setAlwaysOnTopActive (bool shouldBeOnTop)
{
    if (isPluginHost)
    {
        alwaysOnTopActive = false;
        initialAlwaysOnTopApplied = true;
        return;
    }
    alwaysOnTopActive = shouldBeOnTop;
    initialAlwaysOnTopApplied = true;

    // 主窗口藏入托盘或处于桌面底层壁纸模式期间仅更新状态位，避免对隐藏/子级 HWND 发多余 SetWindowPos(HWND_TOPMOST)；
    // 从托盘或壁纸恢复主窗口时会统一强推一次真实 HWND_TOPMOST。
    if (mainWindowHiddenInTray_ || wallpaperModeActive_)
        return;

    if (auto* top = getTopLevelComponent())
    {
        if (top != this)
        {
            // 先清一次再置目标值，绕开 flag 相同时的 no-op 早退
            top->setAlwaysOnTop (false);
            top->setAlwaysOnTop (shouldBeOnTop);
        }
        else
        {
            top->setAlwaysOnTop (shouldBeOnTop);
        }
    }

    // 脱离模块拥有独立的默认置顶状态（可通过各自右键菜单单独开关），主窗口切换置顶不强改已脱离浮窗。
    enforceAlwaysFloatingAboveMain();
    repaint (getTitleBarBounds());
}

bool Y2KmeterAudioProcessorEditor::isFloatingModuleAlwaysOnTop (const ModulePanel* panel) const noexcept
{
    if (auto* wnd = findFloatingWindowFor (panel))
        return wnd->isFloatingAlwaysOnTop();
    return true;
}

void Y2KmeterAudioProcessorEditor::setFloatingModuleAlwaysOnTop (ModulePanel* panel, bool shouldBeOnTop)
{
    if (panel == nullptr || isPluginHost || editorBeingDestructed)
        return;

    if (auto* wnd = findFloatingWindowFor (panel))
    {
        const bool effective = panel->requiresAlwaysFloating() ? true : shouldBeOnTop;
        wnd->setFloatingAlwaysOnTop (effective);
        if (workspace != nullptr)
            workspace->updateFloatingStateAlwaysOnTop (panel->getModuleId(), effective);
        if (panel->requiresAlwaysFloating())
            enforceAlwaysFloatingAboveMain();
    }
}

void Y2KmeterAudioProcessorEditor::setPowerThrottleMode (y2k::standalone::PowerThrottleMode mode, int ecoFps)
{
    powerEcoFps_ = juce::jlimit (5, 60, ecoFps);
    const auto prevMode = powerThrottleMode_;
    powerThrottleMode_  = mode;

    if (workspace != nullptr)
    {
        if (mode == y2k::standalone::PowerThrottleMode::silenceEco)
        {
            const juce::String status = (powerEcoFps_ == 15)
                                            ? y2k::tr ("ECO 15fps")
                                            : (y2k::tr ("ECO") + " " + juce::String (powerEcoFps_) + "fps");
            workspace->setPowerStatusOverride (status);
        }
        else if (mode == y2k::standalone::PowerThrottleMode::frozen)
        {
            workspace->setPowerStatusOverride (y2k::tr ("PAUSED"));
        }
        else
        {
            workspace->setPowerStatusOverride ({});
        }
    }

    if (! editorBeingDestructed && ! mainWindowHiddenInTray_ && ! trayFullStandbyActive_)
    {
        auto& hub = processor.getAnalyserHub();
        if (mode == y2k::standalone::PowerThrottleMode::frozen)
        {
            // 全面冻结：停 FrameDispatcher、同步解除外部 VBlank 合帧门禁、暂停主分析 FFT、挂起主窗与浮窗 GL 出帧
            hub.stopFrameDispatcher();
            syncExternalFramePacing (false);
            processor.setAnalysisActive (false);
            for (auto& wnd : floatingWindows_)
            {
                if (wnd == nullptr) continue;
                const auto* hosted = wnd->getHostedModule();
                const bool keepWinampLive = wallpaperModeActive_
                                         && hosted != nullptr
                                         && hosted->getModuleType() == ModuleType::winampPlayer;
                wnd->setPowerFrozen (! keepWinampLive);
            }
            if (framePacingFallback != nullptr && framePacingFallback->isTimerRunning())
                framePacingFallback->stopTimer();
            activeFallbackTimerMs_ = 0;
            y2k::diag::setChannelActive (y2k::diag::Channel::GlFrame, false);
        }
        else
        {
            for (auto& wnd : floatingWindows_)
                if (wnd != nullptr)
                    wnd->setPowerFrozen (false);
            processor.setAnalysisActive (true);
            if (prevMode == y2k::standalone::PowerThrottleMode::frozen && ! hub.isUsingExternalFrameClock())
                syncExternalFramePacing (false);
            const int effCap   = effectiveRequestedFpsLimit();
            const int targetHz = (effCap <= 0) ? 120 : effCap;
            activeDispatchHz   = targetHz;
            hub.startFrameDispatcher (activeDispatchHz);
            if (prevMode == y2k::standalone::PowerThrottleMode::frozen)
            {
                vblankLastWallMs = juce::Time::getMillisecondCounterHiRes();
                vblankLastSec    = 0.0;
                vblankPacer_.reset (false);
                markUiInteractionNow();
            }
            syncToyExpectedFps();
            updateFramePacingFallbackTimer();
            if (prevMode == y2k::standalone::PowerThrottleMode::frozen)
            {
                hub.dispatchFrameNow (-1.0);
                if (openGLContext.isAttached())
                    openGLContext.triggerRepaint();
                RequestGlFrame();
                repaint();
            }
        }
    }

    repaint (getTitleBarBounds());
}

double Y2KmeterAudioProcessorEditor::getLastUiInteractionTimeSec() const noexcept
{
    return lastUiInteractionSec_.load (std::memory_order_relaxed);
}

double Y2KmeterAudioProcessorEditor::getLastActiveUiInputTimeSec() const noexcept
{
    return lastActiveUiInputSec_.load (std::memory_order_relaxed);
}

bool Y2KmeterAudioProcessorEditor::shouldIgnorePassiveWallpaperMouse (const juce::Component* comp) const noexcept
{
    if (! wallpaperModeActive_)
        return false;
    if (comp == nullptr || comp == this || isParentOf (comp))
        return true;
    for (const auto& wnd : floatingWindows_)
        if (wnd != nullptr && wnd->isWallpaperEmbedded() && (comp == wnd.get() || wnd->isParentOf (comp)))
            return true;
    return false;
}

void Y2KmeterAudioProcessorEditor::markUiInteractionNow() noexcept
{
    noteUserInteraction (false);
}

void Y2KmeterAudioProcessorEditor::noteUserInteraction (bool isActiveInput) noexcept
{
    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    lastUiInteractionSec_.store (nowSec, std::memory_order_relaxed);
    if (isActiveInput)
        lastActiveUiInputSec_.store (nowSec, std::memory_order_relaxed);

    if (editorBeingDestructed || mainWindowHiddenInTray_ || trayFullStandbyActive_ || reenteringPowerWake_)
        return;

    const auto curMode = powerThrottleMode_;
    if (curMode == y2k::standalone::PowerThrottleMode::silenceEco
        || (curMode == y2k::standalone::PowerThrottleMode::frozen && isActiveInput))
    {
        if (auto* mm = juce::MessageManager::getInstanceWithoutCreating();
            mm != nullptr && mm->isThisTheMessageThread())
        {
            const juce::ScopedValueSetter<bool> guard (reenteringPowerWake_, true);
            setPowerThrottleMode (y2k::standalone::PowerThrottleMode::normal, powerEcoFps_);
            if (onUserInteractionExitPowerSave)
                onUserInteractionExitPowerSave();
        }
    }
}

void Y2KmeterAudioProcessorEditor::showSteamResidentHandoffDialog()
{
    if (editorBeingDestructed || isPluginHost)
        return;

    if (steamResidentHandoffDialog_ != nullptr)
    {
        steamResidentHandoffDialog_->refreshLanguageAndTheme();
        steamResidentHandoffDialog_->setVisible (true);
        steamResidentHandoffDialog_->toFront (true);
        return;
    }

    juce::Rectangle<int> anchor = getScreenBounds();
    if (auto* top = getTopLevelComponent(); top != nullptr)
        anchor = top->getScreenBounds();

    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
    steamResidentHandoffDialog_ = std::make_unique<y2k::ui::SteamResidentHandoffDialog> (
        anchor,
        [safeEd]()
        {
            juce::MessageManager::callAsync ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                {
                    ed->steamResidentHandoffDialog_.reset();
                    if (ed->onRelaunchViaSteamRequested)
                        ed->onRelaunchViaSteamRequested();
                }
            });
        },
        [safeEd]()
        {
            juce::MessageManager::callAsync ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                    ed->steamResidentHandoffDialog_.reset();
            });
        });
}

void Y2KmeterAudioProcessorEditor::enforceAlwaysFloatingAboveMain()
{
    if (editorBeingDestructed || isPluginHost || alwaysAboveMainGuard_ == nullptr)
        return;

    void* mainHandle = nullptr;
    if (! wallpaperModeActive_)
    {
        if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
            mainHandle = top->getWindowHandle();
    }

    alwaysAboveMainGuard_->enforceNow (mainHandle);
}

void Y2KmeterAudioProcessorEditor::syncEditorChromeAlpha()
{
    const bool hideChrome = PinkXP::shouldHideAppTitleBar (*this);
    if (chromeHiddenOverlay != nullptr)
        chromeHiddenOverlay->setAlpha (hideChrome ? 0.0f : 1.0f);
}

void Y2KmeterAudioProcessorEditor::setOpenGlEnabledForBackdrop (bool enabled)
{
    if (editorBeingDestructed)
        return;

    auto syncGlHostFlags = [enabled] (auto& self, juce::Component* root) -> void
    {
        if (root == nullptr)
            return;
        for (int i = 0; i < root->getNumChildComponents(); ++i)
        {
            auto* ch = root->getChildComponent (i);
            if (ch == nullptr)
                continue;
            if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (ch))
            {
                gmod->setGlHostAvailable (enabled);
                if (! enabled)
                {
                    if (gmod->glDirectActive.exchange (false, std::memory_order_acq_rel))
                        gmod->forceRepaintImmediate();
                    gmod->glTexUploadedGen.store (0, std::memory_order_release);
                }
                else
                {
                    gmod->forceRebuildGlSnapshot();
                }
            }
            else
            {
                self (self, ch);
            }
        }
    };

    for (auto& wnd : floatingWindows_)
        if (wnd != nullptr)
            wnd->setOpenGlEnabledForBackdrop (enabled);

    if (! enabled)
    {
        if (openGLContext.isAttached())
        {
            Y2K_DIAGC ("GL", "openGLContext.detach (BackdropMode::transparent)");
            openGLContext.detach();
        }
        y2k::diag::setGlAttached (false);
        if (toyDirector != nullptr)
            toyDirector->setGlToyHostActive (false);

        syncGlHostFlags (syncGlHostFlags, this);
        invalidateDesktopCache();
        repaint();
        return;
    }

    if (PinkXP::isOsWindowTransparentBackdrop())
        return;

    setOpaque (true);

    if (openGLContext.isAttached())
        return;

    Y2K_DIAGC ("GL", "openGLContext.attachTo (leaving BackdropMode::transparent)");
    openGLContext.attachTo (*this);
    y2k::diag::setGlAttached (openGLContext.isAttached());
    if (toyDirector != nullptr)
        toyDirector->setGlToyHostActive (openGLContext.isAttached());
    syncGlHostFlags (syncGlHostFlags, this);
    invalidateDesktopCache();
    repaint();
}

void Y2KmeterAudioProcessorEditor::setTransparentGlComposition (bool enabled) noexcept
{
    openGLContext.setTransparentCompositionEnabled (! isPluginHost && enabled);
    if (openGLContext.isAttached() && ! mainWindowHiddenInTray_)
        openGLContext.triggerRepaint();
}

void Y2KmeterAudioProcessorEditor::suspendStickAppBarForPeerRebuild()
{
    peerRebuildInProgress_ = true;
   #if JUCE_WINDOWS
    if (stickActive && ! stickSuspendedForTray_ && ! stickSuspendedForPeerRebuild_)
    {
        undockStickAppBarTemporarily();
        stickSuspendedForPeerRebuild_ = true;
    }
   #endif
}

void Y2KmeterAudioProcessorEditor::resumeStickAppBarAfterPeerRebuild()
{
    peerRebuildInProgress_ = false;
   #if JUCE_WINDOWS
    if (stickActive && stickSuspendedForPeerRebuild_)
    {
        stickSuspendedForPeerRebuild_ = false;
        if (! stickSuspendedForTray_)
            redockStickAfterGeometryChange();
        else
            releaseStickAppBarAndRestoreIconsLive();
    }
   #endif
}

#if JUCE_WINDOWS
void Y2KmeterAudioProcessorEditor::resetTransparentGapPassThrough()
{
    transparentGapPoller_.stopTimer();
    if (transparentGapPassThroughActive_)
    {
        transparentGapPassThroughActive_ = false;
        if (auto* top = getTopLevelComponent())
            if (auto* hwnd = y2kGetWindowHwnd (top))
                if (PinkXP::getBackdropMode() != PinkXP::BackdropMode::transparentClickThrough)
                    y2k::winutil::applyWindowsTransparentGapPassThrough (hwnd, false);
    }
}

void Y2KmeterAudioProcessorEditor::syncTransparentGapPollerState()
{
    const bool wantPoll = ! isPluginHost
                       && ! editorBeingDestructed.load (std::memory_order_acquire)
                       && ! mainWindowHiddenInTray_
                       && ! wallpaperModeActive_
                       && PinkXP::getBackdropMode() == PinkXP::BackdropMode::transparent;
    if (wantPoll)
    {
        if (! transparentGapPoller_.isTimerRunning())
        {
            transparentGapPoller_.callback = [this] { updateTransparentGapPassThrough(); };
            transparentGapPoller_.startTimerHz (30);
        }
        updateTransparentGapPassThrough();
    }
    else
    {
        resetTransparentGapPassThrough();
    }
}

void Y2KmeterAudioProcessorEditor::updateTransparentGapPassThrough()
{
    if (isPluginHost || editorBeingDestructed.load (std::memory_order_acquire) || mainWindowHiddenInTray_)
    {
        resetTransparentGapPassThrough();
        return;
    }

    auto* top = getTopLevelComponent();
    HWND topHwnd = (top != nullptr && top != this) ? y2kGetWindowHwnd (top) : nullptr;
    if (topHwnd == nullptr || ! IsWindow (topHwnd) || ! IsWindowVisible (topHwnd) || IsIconic (topHwnd))
    {
        if (transparentGapPassThroughActive_)
            resetTransparentGapPassThrough();
        return;
    }

    y2k::winfs::TransparentGapPassThroughInput in;
    in.isTransparentOverlayMode = (PinkXP::getBackdropMode() == PinkXP::BackdropMode::transparent);
    in.canvasBackdropVisible    = ! PinkXP::shouldHideCanvasBackdrop();
    in.anyMouseButtonDown       = juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown();
    in.currentlyPassingThrough  = transparentGapPassThroughActive_;
    in.draggingOrResizing       = draggingWindow
                               || winDragPxActive
                               || explicitInteractiveResizeActive_
                               || autoInteractiveResizeActive_
                               || PinkXP::isInteractiveWindowResizeActive()
                               || PinkXP::isThemeLivePreviewActive()
                               || (workspace != nullptr && workspace->hasActiveCanvasDragOrOverlay());
    in.modalOrTransientOverlayOpen = (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
                                  || isOnboardingActive()
                                  || isMilkdropExportBusy()
                                  || (onboardingChooser_ != nullptr && onboardingChooser_->isVisible())
                                  || (tutorialOverlay != nullptr && tutorialOverlay->isVisible())
                                  || (videoExportBusyShield_ != nullptr && videoExportBusyShield_->isVisible());

    POINT cursorPx {};
    RECT  winRectPx {};
    if (GetCursorPos (&cursorPx) != FALSE && GetWindowRect (topHwnd, &winRectPx) != FALSE)
    {
        in.cursorInsideWindow = (cursorPx.x >= winRectPx.left && cursorPx.x < winRectPx.right
                                 && cursorPx.y >= winRectPx.top && cursorPx.y < winRectPx.bottom);
        if (in.cursorInsideWindow)
        {
            double scale = 1.0;
            if (auto* peer = top->getPeer())
                if (peer->getPlatformScaleFactor() > 0.1)
                    scale = peer->getPlatformScaleFactor();

            const juce::Point<int> topLocal (
                y2kPxToLogical ((int) (cursorPx.x - winRectPx.left), scale),
                y2kPxToLogical ((int) (cursorPx.y - winRectPx.top),  scale));
            const juce::Point<int> edLocal = getLocalPoint (top, topLocal);

            bool hitInteractive = false;
            if (! layoutLocked && ! isPureMeterLocked() && ! pseudoFullScreen && ! windowSizeLocked_)
            {
                const int w = top->getWidth();
                const int h = top->getHeight();
                if (topLocal.x < 6 || topLocal.x >= w - 6 || topLocal.y < 6 || topLocal.y >= h - 6)
                    hitInteractive = true;
            }

            if (! hitInteractive && (! chromeDim || chromeRevealed))
            {
                const int topBandH = getTitleBarBounds().getBottom() + 2;
                if (edLocal.y >= 0 && edLocal.y <= topBandH)
                    hitInteractive = true;
            }

            if (! hitInteractive && steamReviewBanner_ != nullptr && steamReviewBanner_->isVisible()
                && steamReviewBanner_->getBounds().contains (edLocal))
                hitInteractive = true;

            if (! hitInteractive)
            {
                const auto drawerBounds = ModulePanel::getOpenInWindowDrawerBoundsIn (*this);
                if (! drawerBounds.isEmpty() && drawerBounds.contains (edLocal))
                    hitInteractive = true;
            }

            if (! hitInteractive && workspace != nullptr)
            {
                const auto wsLocal = edLocal - workspace->getPosition();
                if (workspace->isPointOnInteractiveCanvasItem (wsLocal))
                    hitInteractive = true;
            }

            in.cursorOverInteractiveRegion = hitInteractive;
        }
    }

    const bool wantPassThrough = y2k::winfs::shouldPassThroughTransparentGap (in);
    if (wantPassThrough != transparentGapPassThroughActive_)
    {
        y2k::winutil::applyWindowsTransparentGapPassThrough (topHwnd, wantPassThrough);
        transparentGapPassThroughActive_ = wantPassThrough;
    }
}

void Y2KmeterAudioProcessorEditor::syncStickBackdropAppBarMode()
{
    if (! stickActive || stickSuspendedForTray_ || stickSuspendedForWallpaper_
        || stickSuspendedForPeerRebuild_ || mainWindowHiddenInTray_ || wallpaperModeActive_)
        return;

    const bool wantReserve = y2k::winfs::shouldReserveStickAppBarWorkArea (PinkXP::isTransparentBackdrop());
    const bool currentlySuspended = stickSuspendedForBackdrop_;
    if (wantReserve != ! currentlySuspended)
    {
        stickSuspendedForBackdrop_ = ! wantReserve;
        redockStickAfterGeometryChange();
    }
}
#else
void Y2KmeterAudioProcessorEditor::resetTransparentGapPassThrough() {}
#endif

// 最小化：仅当 Standalone 启用「最小化时隐藏到托盘（ui.minimizeToTray=true）」时将主窗口藏入托盘；
// 默认（ui.minimizeToTray=false）或 VST3/AU 下走标准任务栏 / Dock 最小化。
void Y2KmeterAudioProcessorEditor::handleMinimiseClicked()
{
    if (onMinimizeRequested && (! isMinimizeToTrayEnabled || isMinimizeToTrayEnabled()))
    {
        onMinimizeRequested();
        return;
    }

    if (onMinimiseToDockRequested)
    {
        onMinimiseToDockRequested();
        return;
    }

    if (auto* top = getTopLevelComponent())
    {
        if (auto* peer = top->getPeer())
            peer->setMinimised (true);
    }
}

void Y2KmeterAudioProcessorEditor::notifyFloatingWindowsChanged()
{
    if (! editorBeingDestructed && onFloatingWindowsChanged)
        onFloatingWindowsChanged (getVisibleFloatingWindowCount());
    if (! editorBeingDestructed && onMilkdropPresenceChanged)
        onMilkdropPresenceChanged();
}

int Y2KmeterAudioProcessorEditor::getVisibleFloatingWindowCount() const noexcept
{
    if (editorBeingDestructed)
        return 0;

    int count = 0;
    for (const auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        if (const auto* hosted = wnd->getHostedModule();
            hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet && virtuPetHiddenInTray_)
            continue;
        ++count;
    }
    return count;
}

bool Y2KmeterAudioProcessorEditor::hasActiveMilkdropModule() const noexcept
{
    if (editorBeingDestructed)
        return false;

    if (workspace != nullptr)
    {
        const int n = workspace->getNumModules();
        for (int i = 0; i < n; ++i)
        {
            if (const auto* m = workspace->getModule (i))
                if (m->getModuleType() == ModuleType::milkdrop && m->isVisible())
                    return true;
        }
    }

    for (const auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr || ! wnd->isVisible())
            continue;
        if (const auto* hosted = wnd->getHostedModule())
            if (hosted->getModuleType() == ModuleType::milkdrop && hosted->isVisible())
                return true;
    }

    return false;
}

bool Y2KmeterAudioProcessorEditor::hasFloatingWinampWindow() const noexcept
{
    if (editorBeingDestructed)
        return false;

    for (const auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        if (const auto* hosted = wnd->getHostedModule())
        {
            if (hosted->getModuleType() == ModuleType::winampPlayer)
                return true;
        }
    }

    return false;
}

bool Y2KmeterAudioProcessorEditor::hasActiveWinampModule() const noexcept
{
    if (hasFloatingWinampWindow())
        return true;

    if (editorBeingDestructed)
        return false;

    if (workspace != nullptr)
    {
        const int count = workspace->getNumModules();
        for (int i = 0; i < count; ++i)
        {
            if (const auto* panel = workspace->getModule (i))
            {
                if (panel->getModuleType() == ModuleType::winampPlayer)
                    return true;
            }
        }
    }

    return false;
}

ModulePanel* Y2KmeterAudioProcessorEditor::findVirtuPetModuleForTest() const noexcept
{
    if (editorBeingDestructed)
        return nullptr;

    for (const auto& wnd : floatingWindows_)
    {
        if (wnd != nullptr)
            if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
                return hosted;
    }

    if (workspace != nullptr)
    {
        const int count = workspace->getNumModules();
        for (int i = 0; i < count; ++i)
            if (auto* m = workspace->getModule (i); m != nullptr && m->getModuleType() == ModuleType::virtuPet)
                return m;
    }
    return nullptr;
}

bool Y2KmeterAudioProcessorEditor::hasActiveVirtuPet() const noexcept
{
    return findVirtuPetModuleForTest() != nullptr;
}

bool Y2KmeterAudioProcessorEditor::isVirtuPetVisibleOnDesktop() const noexcept
{
    return hasActiveVirtuPet() && ! virtuPetHiddenInTray_;
}

bool Y2KmeterAudioProcessorEditor::isVirtuPetClickThroughActive() const noexcept
{
    if (auto* pet = dynamic_cast<VirtuPetModule*> (findVirtuPetModuleForTest()))
        return pet->isTaskbarClickThroughEnabled();
    return false;
}

bool Y2KmeterAudioProcessorEditor::isVirtuPetAutoHideFullscreenEnabled() const noexcept
{
    if (auto* pet = dynamic_cast<VirtuPetModule*> (findVirtuPetModuleForTest()))
        return pet->isAutoHideOnFullscreenEnabled();
    return false;
}

void* Y2KmeterAudioProcessorEditor::getVirtuPetWindowHandle() const noexcept
{
    for (const auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
            return wnd->getWindowHandle();
    }
    return nullptr;
}

std::vector<void*> Y2KmeterAudioProcessorEditor::getVisibleFloatingMeterWindowHandles() const
{
    std::vector<void*> out;
    if (editorBeingDestructed.load (std::memory_order_acquire))
        return out;

    for (const auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr || ! wnd->isVisible() || wnd->isIconicOrMinimised())
            continue;
        if (auto* hosted = wnd->getHostedModule();
            hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
            continue;
        if (void* h = wnd->getWindowHandle())
            out.push_back (h);
    }
    return out;
}

void Y2KmeterAudioProcessorEditor::flushLayoutAndFloatingStatesToProcessor()
{
    if (editorBeingDestructed.load (std::memory_order_acquire) || workspace == nullptr)
        return;

    syncFloatingWindowStatesToWorkspace();
    workspace->flushPendingLayoutChange();
    persistCurrentLayoutToProcessor();
}

void Y2KmeterAudioProcessorEditor::applyVirtuPetVisibilityState()
{
    if (editorBeingDestructed)
        return;

    const bool shouldHide = virtuPetHiddenInTray_ || virtuPetHiddenByFullscreen_;
    const bool headlessTestNoDesktop =
        (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", "").trim() == "1")
        && ! isOnDesktop();

    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        auto* pet = dynamic_cast<VirtuPetModule*> (wnd->getHostedModule());
        if (pet == nullptr)
            continue;

        pet->setHiddenInTray (virtuPetHiddenInTray_);
        if (shouldHide)
        {
            pet->setSimulationPaused (true);
            if (wnd->isVisible())
                wnd->setVisible (false);
        }
        else
        {
            pet->setSimulationPaused (false);
            if (! headlessTestNoDesktop)
            {
                if (wnd->isMinimised())
                    wnd->setMinimised (false);
                if (! wnd->isVisible())
                    wnd->setVisible (true);
                wnd->setAlwaysOnTop (false);
                wnd->setAlwaysOnTop (true);
                wnd->syncBackdropTransparency (false);
                wnd->repaint();
            }
        }
    }

    if (! shouldHide)
        enforceAlwaysFloatingAboveMain();
}

void Y2KmeterAudioProcessorEditor::setVirtuPetHiddenByFullscreen (bool hidden)
{
    if (editorBeingDestructed)
        return;

    if (hidden == virtuPetHiddenByFullscreen_)
        return;

    virtuPetHiddenByFullscreen_ = hidden;
    applyVirtuPetVisibilityState();
}

void Y2KmeterAudioProcessorEditor::hideVirtuPetToTray()
{
    if (editorBeingDestructed || isPluginHost || ! hasActiveVirtuPet())
        return;

    const bool changed = ! virtuPetHiddenInTray_;
    if (auto* pet = dynamic_cast<VirtuPetModule*> (findVirtuPetModuleForTest()))
    {
        pet->prepareForTrayHide();
        pet->setHiddenInTray (true);
    }

    virtuPetHiddenInTray_ = true;
    // 先捕获隐藏前最后可见的桌面坐标与 hiddenInTray=true 状态，再隐藏原生浮窗
    syncFloatingWindowStatesToWorkspace();
    applyVirtuPetVisibilityState();
    persistCurrentLayoutToProcessor();
    if (changed && onVirtuPetTrayStateChanged)
        onVirtuPetTrayStateChanged (true);
    notifyFloatingWindowsChanged();
}

void Y2KmeterAudioProcessorEditor::showVirtuPetFromTray()
{
    if (editorBeingDestructed || isPluginHost || ! hasActiveVirtuPet())
        return;

    const bool wasHiddenInTray = virtuPetHiddenInTray_;
    virtuPetHiddenInTray_       = false;
    virtuPetHiddenByFullscreen_ = false;
    applyVirtuPetVisibilityState();

    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        if (auto* pet = dynamic_cast<VirtuPetModule*> (wnd->getHostedModule()))
        {
            pet->setTaskbarClickThroughEnabled (false);
            const auto screenBounds = wnd->getScreenBounds();
            bool visibleOnAnyDisplay = false;
            for (const auto& d : juce::Desktop::getInstance().getDisplays().displays)
            {
                if (d.totalArea.intersects (screenBounds))
                {
                    visibleOnAnyDisplay = true;
                    break;
                }
            }
            if (! visibleOnAnyDisplay)
                pet->snapToTaskbarNow();
            if (wnd->isVisible())
            {
                wnd->toFront (false);
                wnd->repaint();
            }
        }
    }

    syncFloatingWindowStatesToWorkspace();
    persistCurrentLayoutToProcessor();
    if (wasHiddenInTray && onVirtuPetTrayStateChanged)
        onVirtuPetTrayStateChanged (false);
    notifyFloatingWindowsChanged();
}

void Y2KmeterAudioProcessorEditor::recallVirtuPetToTaskbar()
{
    if (editorBeingDestructed)
        return;

    const bool wasHiddenInTray = virtuPetHiddenInTray_;
    virtuPetHiddenInTray_       = false;
    virtuPetHiddenByFullscreen_ = false;
    applyVirtuPetVisibilityState();

    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        if (auto* pet = dynamic_cast<VirtuPetModule*> (wnd->getHostedModule()))
        {
            pet->setTaskbarClickThroughEnabled (false);
            pet->snapToTaskbarNow();
            if (wnd->isVisible())
            {
                wnd->toFront (false);
                wnd->repaint();
            }
        }
    }

    if (wasHiddenInTray)
    {
        syncFloatingWindowStatesToWorkspace();
        persistCurrentLayoutToProcessor();
        if (onVirtuPetTrayStateChanged)
            onVirtuPetTrayStateChanged (false);
        notifyFloatingWindowsChanged();
    }
}

bool Y2KmeterAudioProcessorEditor::launchWinampFromTray (bool preferActiveDisplayCenter)
{
    if (editorBeingDestructed || isPluginHost || workspace == nullptr)
        return false;

    if (launchingWinampFromTray_ || hasActiveWinampModule())
        return false;

    struct ScopeReset
    {
        bool& launchFlag;
        bool& centerFlag;
        ~ScopeReset()
        {
            launchFlag = false;
            centerFlag = false;
        }
    };

    launchingWinampFromTray_         = true;
    centerNextPopOutOnActiveDisplay_ = preferActiveDisplayCenter;
    ScopeReset reset { launchingWinampFromTray_, centerNextPopOutOnActiveDisplay_ };
    juce::ignoreUnused (reset);

    auto* panel = workspace->addModuleByType (ModuleType::winampPlayer);
    if (panel == nullptr)
        return false;

    auto* wnd = findFloatingWindowFor (panel);
    if (wnd == nullptr)
    {
        centerNextPopOutOnActiveDisplay_ = preferActiveDisplayCenter;
        workspace->popOutModule (*panel, /*manuallyDetached=*/true);
        centerNextPopOutOnActiveDisplay_ = false;
        wnd = findFloatingWindowFor (panel);
    }

    if (wnd == nullptr)
        return false;

    if (wnd->isMinimised())
        wnd->setMinimised (false);
    if (! wnd->isVisible())
        wnd->setVisible (true);

    wnd->setAlwaysOnTop (false);
    wnd->setAlwaysOnTop (true);
    enforceAlwaysFloatingAboveMain();

   #if JUCE_WINDOWS
    if (auto* hwnd = reinterpret_cast<HWND> (wnd->getWindowHandle()))
    {
        if (IsIconic (hwnd))
            ShowWindow (hwnd, SW_RESTORE);
        else
            ShowWindow (hwnd, SW_SHOW);
        BringWindowToTop (hwnd);
        SetForegroundWindow (hwnd);
    }
   #elif JUCE_MAC
    juce::Process::makeForegroundProcess();
   #endif
    wnd->toFront (true);

    juce::Rectangle<int> persistBounds;
    if (wnd->tryGetPersistableScreenBounds (persistBounds))
        workspace->updateFloatingStateScreenBounds (panel->getModuleId(), persistBounds);
    persistCurrentLayoutToProcessor();
    notifyFloatingWindowsChanged();
    return true;
}

bool Y2KmeterAudioProcessorEditor::closeWinampFromTray()
{
    if (editorBeingDestructed || isPluginHost)
        return false;

    if (closingWinampFromTray_ || ! hasActiveWinampModule())
        return false;

    struct ScopeReset
    {
        bool& flag;
        ~ScopeReset() { flag = false; }
    };
    closingWinampFromTray_ = true;
    ScopeReset reset { closingWinampFromTray_ };
    juce::ignoreUnused (reset);

    bool closedAny = false;

    std::vector<ModulePanel*> floatingWinamps;
    for (const auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        if (auto* hosted = wnd->getHostedModule();
            hosted != nullptr && hosted->getModuleType() == ModuleType::winampPlayer)
        {
            floatingWinamps.push_back (hosted);
        }
    }
    for (auto* panel : floatingWinamps)
    {
        closeFloatingModule (panel);
        closedAny = true;
    }

    if (workspace != nullptr)
    {
        std::vector<ModulePanel*> embeddedWinamps;
        const int count = workspace->getNumModules();
        for (int i = 0; i < count; ++i)
        {
            if (auto* panel = workspace->getModule (i);
                panel != nullptr && panel->getModuleType() == ModuleType::winampPlayer)
            {
                embeddedWinamps.push_back (panel);
            }
        }
        for (auto* panel : embeddedWinamps)
        {
            workspace->removeModule (*panel);
            closedAny = true;
        }
    }

    if (closedAny)
    {
        enforceAlwaysFloatingAboveMain();
        persistCurrentLayoutToProcessor();
        notifyFloatingWindowsChanged();
    }

    return closedAny;
}

void Y2KmeterAudioProcessorEditor::handleAudioFilesDroppedOnMainWindow (const juce::StringArray& audioFiles)
{
    if (isPluginHost || editorBeingDestructed || isMilkdropExportBusy() || workspace == nullptr || audioFiles.isEmpty())
        return;

    juce::File firstSupportedAudio;
    bool anyWinampPlayable = false;
    for (const auto& f : audioFiles)
    {
        const juce::File file (f);
        if (firstSupportedAudio == juce::File{} && y2k::audio_formats::isSupportedAudioFile (file))
            firstSupportedAudio = file;
        if (! isPluginHost && y2k::winamp::WinampAudioEngine::isLikelyAudioOrPlaylistFile (file))
            anyWinampPlayable = true;
    }

    // PluginHost (VST3/AU), open ExportVideoDialog, or export-only formats -> route directly to ExportVideoDialog!
    if (isPluginHost
        || (exportVideoDialog_ != nullptr && exportVideoDialog_->isVisible())
        || (! anyWinampPlayable && firstSupportedAudio != juce::File{}))
    {
        if (firstSupportedAudio != juce::File{})
            openExportVideoDialogWithAudio (firstSupportedAudio);
        return;
    }

    if (! anyWinampPlayable)
        return;

    auto findActiveWinamp = [this]() -> std::pair<WinampModule*, FloatingModuleWindow*>
    {
        for (const auto& wnd : floatingWindows_)
        {
            if (wnd == nullptr)
                continue;
            if (auto* wm = dynamic_cast<WinampModule*> (wnd->getHostedModule()))
                return { wm, wnd.get() };
        }
        if (workspace != nullptr)
        {
            const int count = workspace->getNumModules();
            for (int i = 0; i < count; ++i)
            {
                if (auto* wm = dynamic_cast<WinampModule*> (workspace->getModule (i)))
                    return { wm, nullptr };
            }
        }
        return { nullptr, nullptr };
    };

    auto [existingWinamp, existingWnd] = findActiveWinamp();
    if (existingWinamp != nullptr)
    {
        if (existingWnd != nullptr)
        {
            if (existingWnd->isMinimised())
                existingWnd->setMinimised (false);
            if (! existingWnd->isVisible())
                existingWnd->setVisible (true);
            existingWnd->setAlwaysOnTop (false);
            existingWnd->setAlwaysOnTop (true);
            enforceAlwaysFloatingAboveMain();
           #if JUCE_WINDOWS
            if (auto* hwnd = reinterpret_cast<HWND> (existingWnd->getWindowHandle()))
            {
                if (IsIconic (hwnd))
                    ShowWindow (hwnd, SW_RESTORE);
                else
                    ShowWindow (hwnd, SW_SHOW);
                BringWindowToTop (hwnd);
                SetForegroundWindow (hwnd);
            }
           #elif JUCE_MAC
            juce::Process::makeForegroundProcess();
           #endif
            existingWnd->toFront (true);
        }

        existingWinamp->importDroppedAudioFiles (audioFiles, /*isFreshFirstLoad=*/false);
        persistCurrentLayoutToProcessor();
        return;
    }

    const bool isFreshFirstLoad = ! WinampModule::hasSavedStickyProfile();
    launchWinampFromTray (/*preferActiveDisplayCenter=*/true);

    auto [spawnedWinamp, spawnedWnd] = findActiveWinamp();
    juce::ignoreUnused (spawnedWnd);
    if (spawnedWinamp != nullptr)
    {
        spawnedWinamp->importDroppedAudioFiles (audioFiles, isFreshFirstLoad);
        persistCurrentLayoutToProcessor();
    }
}

// ==========================================================
// setMainWindowTrayState —— Standalone 主窗口隐藏/恢复托盘挂起控制
//
//   ★ 硬约束：绝不隐藏、移动、禁用、断开 GL 或改变任何 floatingWindows_ 的 Z 序！
//   · hiddenInTray=true, fullStandby=true（无任何脱离浮窗）：
//       暂停 Editor 10Hz Timer / FramePacingFallback / AnalyserHub FrameDispatcher /
//       analysisActive（主窗口 GL 由 mainWindow->setVisible(false) 自动卸载），
//       实现接近 0% CPU / 0% GPU 待机；Stick 模式下临时释放 AppBar 桌面占位。
//   · hiddenInTray=true, fullStandby=false（存在脱离态浮窗）：
//       立刻把 AnalyserHub 从主窗口 VBlank 切回内部 FrameDispatcher 定时泵
//       并关闭外部帧合并（syncExternalFramePacing(false)），确保所有脱离浮窗
//       零卡顿全速刷新；仅挂起主窗口自身的 chrome 轮询与 Stick AppBar 占位。
//   · hiddenInTray=false（从托盘恢复主窗口，在 mainWindow->setVisible(true) 后调用）：
//       恢复分析开关 / FrameDispatcher / 10Hz Timer / Hide 轮询 / Stick AppBar /
//       嵌入态 Milkdrop 预设 / 嵌入态 GlDirectModuleBase GL 宿主状态与快照。
// ==========================================================
void Y2KmeterAudioProcessorEditor::setMainWindowTrayState (bool hiddenInTray, bool fullStandby)
{
    if (editorBeingDestructed)
        return;

    const bool wasHidden = mainWindowHiddenInTray_;

    if (hiddenInTray)
    {
        if (! wasHidden)
        {
            // 在 mainWindow->setVisible(false) 触发 openGLContextClosing() 之前快照嵌入态 Milkdrop 预设索引
            if (hasEmbeddedMilkdropModule())
            {
                const int livePreset = milkdrop_current_preset_ui_.load();
                if (livePreset >= 0)
                    preTrayMilkdropPresetIndex_ = livePreset;
            }

            closeButtonHovered = closeButtonPressed = false;
            pinButtonHovered   = pinButtonPressed   = false;
            minButtonHovered   = minButtonPressed   = false;
            lockButtonHovered  = lockButtonPressed  = false;
            titleTextHovered   = false;

            chromeRevealPoller.stopTimer();
            resetTransparentGapPassThrough();
            if (chromeRevealed)
                setChromeRevealed (false);
            if (workspace != nullptr)
                workspace->setCornerShowButtonRevealed (false);

           #if JUCE_WINDOWS
            if (! stickStartupJournalChecked_)
                ensureStickStartupJournalChecked (/*willDockNow=*/false);

            // Stick AppBar 保护：主窗口进托盘期间临时撤销桌面工作区保留条并还原桌面图标位置，
            // 避免屏幕顶部/底部留下看不见的 AppBar 或被挤乱的桌面图标；恢复主窗时重新快照并驻留。
            if (stickActive && ! stickSuspendedForTray_)
            {
                releaseStickAppBarAndRestoreIconsLive();
                stickSuspendedForTray_ = true;
            }
           #endif
        }

        mainWindowHiddenInTray_ = true;
        trayFullStandbyActive_  = fullStandby;

        if (fullStandby)
        {
            stopTimer();
            if (framePacingFallback != nullptr)
                framePacingFallback->stopTimer();
            activeFallbackTimerMs_ = 0;

            processor.getAnalyserHub().stopFrameDispatcher();
            syncExternalFramePacing (false);
            processor.setAnalysisActive (false);

            y2k::diag::setChannelActive (y2k::diag::Channel::GlFrame, false);
            y2k::diag::setChannelActive (y2k::diag::Channel::UiMessage, false);
        }
        else
        {
            // 存在脱离态浮窗：保持 AnalyserHub 与浮窗全速运行！
            // 主窗口即将不可见（不再有 VBlank 回调），立即把帧时钟切回 Hub 内部定时器，
            // 并关闭外部帧合并，避免浮窗等待 250ms 看门狗或等待主窗口 flushPacedRepaint。
            processor.setAnalysisActive (true);
            auto& hub = processor.getAnalyserHub();
            hub.setExternalFrameClock (false);
            syncExternalFramePacing (false);
            updateFramePacingFallbackTimer();

            const int targetHz = (userRequestedFpsLimit == 0) ? 120 : userRequestedFpsLimit;
            activeDispatchHz = targetHz;
            hub.startFrameDispatcher (activeDispatchHz);

            if (! isTimerRunning())
                startTimerHz (10);

            y2k::diag::setChannelActive (y2k::diag::Channel::GlFrame, false);
        }

        return;
    }

    // ---- 从托盘恢复主窗口 ----
    mainWindowHiddenInTray_ = false;
    trayFullStandbyActive_  = false;
    powerThrottleMode_      = y2k::standalone::PowerThrottleMode::normal;
    markUiInteractionNow();
    for (auto& wnd : floatingWindows_)
        if (wnd != nullptr)
            wnd->setPowerFrozen (false);
    if (workspace != nullptr)
        workspace->setPowerStatusOverride ({});
    processor.setAnalysisActive (true);

    if (preTrayMilkdropPresetIndex_ >= 0)
    {
        if (hasEmbeddedMilkdropModule())
            RequestMilkdropPresetJump (preTrayMilkdropPresetIndex_);
        preTrayMilkdropPresetIndex_ = -1;
    }

    if (! isTimerRunning())
        startTimerHz (10);

    {
        auto& hub = processor.getAnalyserHub();
        const int targetHz = (userRequestedFpsLimit == 0) ? 120 : userRequestedFpsLimit;
        activeDispatchHz = targetHz;
        hub.startFrameDispatcher (activeDispatchHz);

        vblankLastWallMs = juce::Time::getMillisecondCounterHiRes();
        vblankLastSec    = 0.0;
        vblankPacer_.reset (false);
        syncToyExpectedFps();
        updateFramePacingFallbackTimer();
    }

    if (autoHideMode)
    {
        revealArmed = true;
        resetPureMeterHoverHintState (false);
        chromeRevealPoller.callback = [this] { updateChromeReveal(); };
        chromeRevealPoller.startTimerHz (30);
    }

   #if JUCE_WINDOWS
    if (stickActive && stickSuspendedForTray_)
    {
        stickSuspendedForTray_ = false;
        redockStickAfterGeometryChange();
    }
    syncTransparentGapPollerState();
   #endif

    // 仅重建【主窗口内嵌入态】GL 直渲染模块的宿主标记与首帧快照（绝不触碰 floatingWindows_）：
    //   · 规避主窗口隐藏期间用户停靠（Dock）浮窗回到主工作区后 glHostAvailable 仍为 false；
    //   · 强制清零纹理上传代次与残影 FBO，确保恢复首帧无黑屏/残影。
    {
        const bool editorGlReady = (openGLContext.isAttached()
                                    || openGLContext.getTargetComponent() != nullptr)
                                   && ! GlDirectRenderer::isGloballyDisabled()
                                  #if ! JUCE_WINDOWS
                                   && (isPluginHost || ! PinkXP::isTransparentBackdrop())
                                  #endif
                                   ;

        auto refreshEmbeddedGlModules = [editorGlReady] (auto& self, juce::Component* root) -> void
        {
            if (root == nullptr)
                return;
            for (int i = 0; i < root->getNumChildComponents(); ++i)
            {
                auto* ch = root->getChildComponent (i);
                if (ch == nullptr)
                    continue;
                if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (ch))
                {
                    gmod->setGlHostAvailable (editorGlReady);
                    gmod->glTexUploadedGen.store (0, std::memory_order_release);
                    gmod->glForceTrailClear.store (true, std::memory_order_release);
                    gmod->forceRebuildGlSnapshot();
                }
                else
                {
                    self (self, ch);
                }
            }
        };
        refreshEmbeddedGlModules (refreshEmbeddedGlModules, this);
    }

    invalidateDesktopCache();
    updateUiScaleForCurrentDisplay();
   #if JUCE_WINDOWS
    ensureWindowOnScreen();
   #endif
    repaint();
    RequestGlFrame();

    y2k::diag::setChannelActive (y2k::diag::Channel::UiMessage, true);
    y2k::diag::heartbeat (y2k::diag::Channel::UiMessage);
}

// ==========================================================
// 布局三槽（v2.8.5）
// ----------------------------------------------------------
//   stick 模式下窗口形状完全不同（屏幕宽 × 条高），模块布局与常驻态不兼容，
//   因此按"当前形态"分槽保存：
//       0 = 非 stick（常驻窗口）
//       0 = 非 stick
//       1 = stick 顶(T)
//       2 = stick 底(B)
//       3 = stick 左(L)
//       4 = stick 右(R)
//   保存时只写当前槽：切边只换槽，其他三侧调好的布局不会被覆盖。
// ==========================================================
int Y2KmeterAudioProcessorEditor::activeLayoutSlot() const noexcept
{
#if JUCE_WINDOWS
    if (stickActive)
        return (int) Y2KmeterAudioProcessor::layoutSlotForStickEdge (stickEdge);

    // 启动恢复窗口期：loadInitialModules 已按 stick 槽装载布局，但 AppBar 驻留
    //   要等窗口上屏（timerCallback → restoreSavedStickSession）。这段时间里
    //   任何 onLayoutChanged / persist 仍必须写 stick 槽 —— 否则会把条状布局
    //   覆盖进非 stick 槽，导致「退出 stick 后无法还原原布局」。
    if (pendingStickRestore)
        return (int) Y2KmeterAudioProcessor::layoutSlotForStickEdge (pendingStickEdge);
#endif
    return 0;
}

void Y2KmeterAudioProcessorEditor::persistCurrentLayoutToProcessor()
{
    if (workspace == nullptr) return;

#if JUCE_WINDOWS
    // 启动恢复窗口期：窗口还是普通窗口尺寸，模块可能已被 resized() 夹紧，
    //   此时布局只是过渡态 —— 一律不写回任何槽（否则会把过渡态固化：
    //   旧 bug 正是把条状布局写进非 stick 槽，或把夹紧后的条状布局写回 stick 槽）。
    if (pendingStickRestore)
        return;
#endif

    // 保存前同步浮动窗口的真实屏幕位置 / 模块状态
    syncFloatingWindowStatesToWorkspace();

    // 1) 当前布局槽：只存 canvas 内模块（不含浮动模块）
    processor.setSavedLayoutXml (
        static_cast<Y2KmeterAudioProcessor::LayoutSlot> (activeLayoutSlot()),
        workspace->saveLayoutAsXml());

    // 2) 脱离态模块独立存档：与布局槽解耦，切换 stick / 四边不会改动它。
    processor.setSavedFloatingModulesXml (workspace->saveFloatingModulesAsXml());

#if JUCE_WINDOWS
    // stick 驻留厚度随布局一起存档（四边独立）：退出 stick / 重启后按该边厚度恢复。
    if (stickActive && stickDockedThicknessPx > 0)
        processor.setSavedStickThickness (stickEdge, stickEditorThicknessForSave());
#endif
}

void Y2KmeterAudioProcessorEditor::syncStickSessionFlagToProcessor()
{
#if JUCE_WINDOWS
    processor.setSavedStickSession (stickActive, stickEdge);
#else
    processor.setSavedStickSession (false, Y2KmeterAudioProcessor::StickEdge::top);
#endif
}

void Y2KmeterAudioProcessorEditor::releaseStickAppBarForApplicationExit (bool isOsSessionEnding)
{
   #if JUCE_WINDOWS
    if (winStickAppBar_ != nullptr)
    {
        winStickAppBar_->releaseAppBarAndRestoreIcons (
            y2kGetWindowHwnd (getTopLevelComponent()),
            /*synchronousForExit=*/true,
            isOsSessionEnding);
    }
    else if (stickActive)
    {
        y2kAppBarUndock (getTopLevelComponent());
    }
   #else
    juce::ignoreUnused (isOsSessionEnding);
   #endif
}

#if JUCE_WINDOWS
// ==========================================================
// stick 模式（Windows 专属：AppBar 硬 stick 驻留，支持顶/底/左/右四边）
//   进入：快照桌面图标坐标 + 备份当前布局/窗口 bounds → 切到上次驻留边 → AppBar 驻留
//         （缩小工作区，其他窗口被挤走）→ 隐藏最小化/置顶按钮
//   退出：取消 AppBar → 自动还原桌面图标位置 + 恢复备份布局/窗口 bounds → 恢复按钮
//   切边：通过四边菜单在 顶(T) / 底(B) / 左(L) / 右(R) 之间任意切换
// ==========================================================
void Y2KmeterAudioProcessorEditor::ensureStickStartupJournalChecked (bool willDockNow)
{
    if (stickStartupJournalChecked_ || isPluginHost || winStickAppBar_ == nullptr)
        return;
    stickStartupJournalChecked_ = true;
    winStickAppBar_->recoverPendingJournalOnStartup (
        y2kGetWindowHwnd (getTopLevelComponent()), willDockNow);
}

bool Y2KmeterAudioProcessorEditor::dockStickWindowWithIconGuard (
    juce::Component* window,
    Y2KmeterAudioProcessor::StickEdge edge,
    bool reserveWorkArea,
    juce::Rectangle<int>* outDockedRectPx)
{
    ensureStickStartupJournalChecked (reserveWorkArea);

    if (winStickAppBar_ == nullptr)
        return y2kDockStickWindow (window, edge, reserveWorkArea, outDockedRectPx);

    HWND hwnd = y2kGetWindowHwnd (window);
    if (hwnd == nullptr)
        return false;

    if (reserveWorkArea)
    {
        y2k::stickicons::RectPx docked {};
        if (! winStickAppBar_->dockAppBar (hwnd, static_cast<int> (edge), &docked))
            return false;
        if (outDockedRectPx != nullptr)
            *outDockedRectPx = { docked.x, docked.y, docked.w, docked.h };
        return true;
    }

    // 非侵入式透明贴边悬浮：先释放旧 AppBar 占位让工作区恢复全尺寸，计算贴边矩形后再还原桌面图标。
    winStickAppBar_->undockTemporarilyForRedock (hwnd);
    const bool ok = y2kOverlayStickDock (window, edge, outDockedRectPx, /*performRawUndock=*/false);
    winStickAppBar_->releaseAppBarAndRestoreIcons (hwnd, /*synchronousForExit=*/false);
    return ok;
}

void Y2KmeterAudioProcessorEditor::undockStickAppBarTemporarily()
{
    if (winStickAppBar_ != nullptr)
        winStickAppBar_->undockTemporarilyForRedock (y2kGetWindowHwnd (getTopLevelComponent()));
    else
        y2kAppBarUndock (getTopLevelComponent());
}

void Y2KmeterAudioProcessorEditor::releaseStickAppBarAndRestoreIconsLive()
{
    if (winStickAppBar_ != nullptr)
        winStickAppBar_->releaseAppBarAndRestoreIcons (y2kGetWindowHwnd (getTopLevelComponent()),
                                                       /*synchronousForExit=*/false);
    else
        y2kAppBarUndock (getTopLevelComponent());
}
void Y2KmeterAudioProcessorEditor::setStickOnscreenRelaxed (bool relaxed)
{
    auto* rw = dynamic_cast<juce::ResizableWindow*> (getTopLevelComponent());
    if (rw == nullptr || rw == static_cast<juce::Component*> (this)) return;

    auto* c = rw->getConstrainer();
    if (c == nullptr) return;

    if (relaxed)
    {
        if (! stickOnscreenSaved)
        {
            stickSavedOnscreenTop    = c->getMinimumWhenOffTheTop();
            stickSavedOnscreenLeft   = c->getMinimumWhenOffTheLeft();
            stickSavedOnscreenBottom = c->getMinimumWhenOffTheBottom();
            stickSavedOnscreenRight  = c->getMinimumWhenOffTheRight();
            stickOnscreenSaved = true;
        }
        c->setMinimumOnscreenAmounts (0, 0, 0, 0);
    }
    else if (stickOnscreenSaved)
    {
        c->setMinimumOnscreenAmounts (stickSavedOnscreenTop, stickSavedOnscreenLeft,
                                      stickSavedOnscreenBottom, stickSavedOnscreenRight);
        stickOnscreenSaved = false;
    }
}

int Y2KmeterAudioProcessorEditor::stickEditorThicknessForSave() const noexcept
{
    if (Y2KmeterAudioProcessor::isVerticalStickEdge (stickEdge))
        return juce::jmax (1, getWidth());

    // v3.7：Hide 态不再收缩窗口高度，水平条 Editor 高度在 Hide/Show 间严格一致，直接保存即可。
    return juce::jmax (1, getHeight());
}

void Y2KmeterAudioProcessorEditor::applyStickBarGeometry (Y2KmeterAudioProcessor::StickEdge edge, int targetThickness)
{
    using SE = Y2KmeterAudioProcessor::StickEdge;
    const bool vertical = Y2KmeterAudioProcessor::isVerticalStickEdge (edge);

    auto* top = getTopLevelComponent();
    if (top == nullptr) top = this;

    // Standalone 下顶层窗口比 Editor 多出边框厚度；按"当前窗口 - 当前 Editor"实测差值补偿。
    int frameW = 0, frameH = 0;
    if (top != this)
    {
        frameW = juce::jmax (0, top->getWidth()  - getWidth());
        frameH = juce::jmax (0, top->getHeight() - getHeight());
    }

    relaxWindowResizeLimits();

   #if JUCE_WINDOWS
    // Windows：条尺寸/位置一律按物理工作区算（AppBar 占位本来就是物理 px），
    //   避免混合 DPI 下逻辑 userArea 原点错位把条摆到另一块屏上。
    if (top != this && ! y2kScreenSimulationActive())
    {
        Y2KMonitorPx monPx;
        if (y2kGetMonitorPxForWindow (top, monPx) && ! monPx.work.isEmpty())
        {
            const double s = monPx.scale;
            const int workWLog = y2kPxToLogical (monPx.work.getWidth(),  s);

            if (vertical)
            {
                const int windowWLogical = juce::jlimit (kStandaloneMinW, juce::jmax (360, workWLog * 2 / 3),
                                                         targetThickness + frameW);
                const int wPx = y2kLogicalToPx (windowWLogical, s);

                const int xPx = (edge == SE::right) ? (monPx.work.getRight() - wPx) : monPx.work.getX();
                y2kMoveWindowToRectPx (top, { xPx, monPx.work.getY(), wPx, monPx.work.getHeight() });
                return;
            }
            else
            {
                const int windowHLogical = juce::jmax (kStandaloneMinH, targetThickness + frameH);
                const int hPx            = y2kLogicalToPx (windowHLogical, s);

                const int yPx = (edge == SE::bottom) ? (monPx.work.getBottom() - hPx) : monPx.work.getY();
                y2kMoveWindowToRectPx (top, { monPx.work.getX(), yPx, monPx.work.getWidth(), hPx });
                return;
            }
        }
    }
   #endif

    const auto display = juce::Desktop::getInstance().getDisplays()
                             .getDisplayForPoint (top->getScreenBounds().getCentre());
    const auto userArea = resolveDisplayArea ((display != nullptr) ? display->userArea
                                                                   : juce::Rectangle<int> (1280, 720));

    if (vertical)
    {
        const int h       = userArea.getHeight();
        const int windowW = juce::jlimit (kStandaloneMinW, juce::jmax (360, userArea.getWidth() * 2 / 3),
                                          targetThickness + frameW);
        const int x       = (edge == SE::right) ? (userArea.getRight() - windowW) : userArea.getX();
        if (top == this)
            setSize (juce::jmax (kStandaloneMinW, targetThickness), h);
        else
            top->setBounds (x, userArea.getY(), windowW, h);
    }
    else
    {
        const int w       = userArea.getWidth();
        const int windowH = juce::jmax (kStandaloneMinH, targetThickness + frameH);
        const int y       = (edge == SE::bottom) ? (userArea.getBottom() - windowH) : userArea.getY();
        if (top == this)
            setSize (w, juce::jmax (kStandaloneMinH, targetThickness));
        else
            top->setBounds (userArea.getX(), y, w, windowH);
    }
}

void Y2KmeterAudioProcessorEditor::applyStickResizeLocks()
{
    if (! stickActive)
        return;

    auto* top = getTopLevelComponent();
    if (top == nullptr) top = this;
    auto* rw  = (top != this) ? dynamic_cast<juce::ResizableWindow*> (top) : nullptr;

    const bool vertical     = Y2KmeterAudioProcessor::isVerticalStickEdge (stickEdge);
    const bool chromeHidden = chromeDim || (workspace != nullptr && ! workspace->isChromeVisible());
    const int  stickMinH    = chromeHidden ? kStandaloneMinHHide : kStandaloneMinH;

    const int edW    = juce::jmax (1, getWidth());
    const int edH    = juce::jmax (1, getHeight());
    const int topW   = (rw != nullptr) ? juce::jmax (1, rw->getWidth())  : edW;
    const int topH   = (rw != nullptr) ? juce::jmax (1, rw->getHeight()) : edH;
    const int frameW = (rw != nullptr) ? juce::jmax (0, topW - edW) : 0;
    const int frameH = (rw != nullptr) ? juce::jmax (0, topH - edH) : 0;

    if (vertical)
    {
        // 左/右吸附：锁死高度到工作区高，宽度允许用户自由拖拽（240px .. 屏幕工作区宽 65%）
        int maxTopW = juce::jmax (topW, 960);
        if (! y2kScreenSimulationActive())
        {
            Y2KMonitorPx monPx;
            if (y2kGetMonitorPxForWindow (top, monPx) && ! monPx.work.isEmpty())
                maxTopW = juce::jmax (topW, y2kPxToLogical (monPx.work.getWidth(), monPx.scale) * 65 / 100);
        }
        const int minEdW = juce::jmin (kStandaloneMinW, edW);
        const int maxEdW = juce::jmax (edW, maxTopW - frameW);
        setResizeLimits (minEdW, edH, maxEdW, edH);
        if (rw != nullptr)
            rw->setResizeLimits (juce::jmin (minEdW + frameW, topW), topH, maxTopW, topH);
    }
    else
    {
        // 顶/底吸附：锁死宽度到工作区宽，高度允许用户自由拖拽（Show 120px / Hide 64px .. 屏幕工作区高 65%）
        int maxTopH = juce::jmax (topH, 900);
        if (! y2kScreenSimulationActive())
        {
            Y2KMonitorPx monPx;
            if (y2kGetMonitorPxForWindow (top, monPx) && ! monPx.work.isEmpty())
                maxTopH = juce::jmax (topH, y2kPxToLogical (monPx.work.getHeight(), monPx.scale) * 65 / 100);
        }
        const int minEdH = juce::jmin (stickMinH, edH);
        const int maxEdH = juce::jmax (edH, maxTopH - frameH);
        setResizeLimits (edW, minEdH, edW, maxEdH);
        if (rw != nullptr)
            rw->setResizeLimits (topW, juce::jmin (minEdH + frameH, topH), topW, maxTopH);
    }
}

void Y2KmeterAudioProcessorEditor::redockStickAfterGeometryChange()
{
    if (! stickActive) return;

    auto* top = getTopLevelComponent();
    const bool reserveWorkArea = y2k::winfs::shouldReserveStickAppBarWorkArea (PinkXP::isTransparentBackdrop());
    stickSuspendedForBackdrop_ = ! reserveWorkArea;
    if (dockStickWindowWithIconGuard (top, stickEdge, reserveWorkArea, &stickDockRectPx))
    {
        stickDockedThicknessPx  = y2kGetWindowThicknessPx (top, stickEdge);
        stickPendingThicknessPx = stickDockedThicknessPx;
        stickStableTicks        = 0;
    }
}

void Y2KmeterAudioProcessorEditor::enterStickMode()
{
    if (stickActive || workspace == nullptr) return;
    y2k::ach::reportStickDockUsed();

    // Hide 态下进入：先在当前几何（含伪全屏）下展开 chrome → 进入 stick → 再收起。
    //   注意：必须在展开并完成普通/全屏态备份之后再清除 pseudoFullScreen，
    //   绝不能先退出全屏导致窗口瞬间缩回小窗、把所有全屏模块永久夹小后再写进 0 槽！
    if (! workspace->isChromeVisible())
    {
        workspace->setChromeVisible (true);
        enterStickMode();
        if (stickActive)
        {
            workspace->setChromeVisible (false);
            revealArmed = true;
            if (! isVerticalStickActive())
                redockStickAfterGeometryChange();
        }
        return;
    }

    auto* top = getTopLevelComponent();
    setStickOnscreenRelaxed (true);

    // 1) 在改变任何窗口几何 / 伪全屏标志之前，先完整备份非 stick 布局（写 0 槽）
    //    + 完整窗口几何/伪全屏/尺寸约束快照 + 跨重启还原信息
    syncFloatingWindowStatesToWorkspace();
    persistCurrentLayoutToProcessor();                 // stickActive 仍 false → 0 槽
    stickBackupLayout          = workspace->saveLayoutTree();
    stickBackupHostWindowState = captureHostWindowState();
    stickBackupWasFullScreen   = pseudoFullScreen;
    if (top != nullptr)
        stickBackupWindowBounds = top->getScreenBounds();
    processor.setSavedStickRestoreBounds (stickBackupWindowBounds);
    processor.setSavedStickRestoreFullScreen (pseudoFullScreen);
    processor.setSavedStickRestorePreFsBounds (pseudoFullScreen ? preFullScreenBounds
                                                                : juce::Rectangle<int>{});

    // 1.5) 清除运行期伪全屏标志（所有伪全屏现场已完整保存在 stickBackupHostWindowState）：
    //      直接清空标志而不跳回 preFullScreenBounds，既避免闪跳，也杜绝旧模块在过渡期被缩窗夹坏。
    if (pseudoFullScreen)
    {
        pseudoFullScreen               = false;
        pseudoFullScreenRectPx         = {};
        pseudoFullScreenWorkPx         = {};
        pseudoFullScreenEdgeCheckTicks = 0;
        preFullScreenBounds            = {};
        preFullScreenRectPx            = {};
    }

    // 2) 标记激活（沿用上次驻留边）+ 持久化会话
    using SE = Y2KmeterAudioProcessor::StickEdge;
    stickActive = true;
    stickEdge   = processor.getSavedStickEdge();
    processor.setSavedStickSession (true, stickEdge);

    const bool vertical = Y2KmeterAudioProcessor::isVerticalStickEdge (stickEdge);
    const int defaultThickness = vertical ? 360 : 250;
    const int savedT = processor.getSavedStickThickness (stickEdge);

    // 切换几何到 stick 条期间暂停模块越界 clamp，避免仍停留在 workspace 的原普通/全屏模块
    // 在加载 stick 槽前被临时夹挤并触发多余的布局/撤回刷新。
    const bool prevRestorePending = workspace->isStartupRestorePending();
    if (savedT > 0)
    {
        if (! prevRestorePending)
            workspace->setStartupRestorePending (true);
        applyStickBarGeometry (stickEdge, savedT);
        if (! prevRestorePending)
            workspace->setStartupRestorePending (false);
    }

    const int enterSlot = (int) Y2KmeterAudioProcessor::layoutSlotForStickEdge (stickEdge);

    if (! loadSavedStickSlotLayout (enterSlot))
    {
        ModuleWorkspace::LayoutPreset defPreset = ModuleWorkspace::LayoutPreset::horizontalFull;
        switch (stickEdge)
        {
            case SE::bottom: defPreset = ModuleWorkspace::LayoutPreset::horizontalBottom; break;
            case SE::left:   defPreset = ModuleWorkspace::LayoutPreset::verticalLeft;     break;
            case SE::right:  defPreset = ModuleWorkspace::LayoutPreset::verticalRight;    break;
            case SE::top:
            default:         defPreset = ModuleWorkspace::LayoutPreset::horizontalFull;   break;
        }
        applyLayoutPreset ((int) defPreset);
    }
    else if (savedT <= 0)
    {
        applyStickBarGeometry (stickEdge, defaultThickness);
    }

    // 3.5) AppBar 驻留（透明背景下走非侵入式贴边悬浮，避免挤动桌面图标与 Godot 等挂机游戏）
    const bool reserveWorkArea = y2k::winfs::shouldReserveStickAppBarWorkArea (PinkXP::isTransparentBackdrop());
    stickSuspendedForBackdrop_ = ! reserveWorkArea;
    if (! dockStickWindowWithIconGuard (getTopLevelComponent(), stickEdge, reserveWorkArea, &stickDockRectPx))
    {
        const auto floatingStatesForRollback = workspace->getFloatingModuleStatesRaw();
        stickActive = false;
        processor.setSavedStickSession (false, stickEdge);

        const bool prevPending = workspace->isStartupRestorePending();
        if (! prevPending)
            workspace->setStartupRestorePending (true);

        if (stickBackupHostWindowState.isValid())
        {
            restoreHostWindowState (stickBackupHostWindowState);
        }
        else
        {
            relaxWindowResizeLimits();
            if (auto* t = getTopLevelComponent())
                if (! stickBackupWindowBounds.isEmpty())
                    t->setBounds (stickBackupWindowBounds);
            syncWindowResizeLimits();
        }

        bool layoutRestored = false;
        const auto normalXml = processor.getSavedLayoutXml (Y2KmeterAudioProcessor::LayoutSlot::normal);
        if (normalXml.isNotEmpty())
            layoutRestored = workspace->loadLayoutFromXml (normalXml, false, /*preserveVirtuPet=*/true);
        if (! layoutRestored && stickBackupLayout.isValid())
            workspace->loadLayoutFromTree (stickBackupLayout, false, /*preserveVirtuPet=*/true);

        if (! prevPending)
            workspace->setStartupRestorePending (false);
        workspace->resized();

        workspace->restoreFloatingModuleStates (floatingStatesForRollback);

        processor.setSavedStickRestoreBounds ({});
        processor.setSavedStickRestoreFullScreen (false);
        processor.setSavedStickRestorePreFsBounds ({});
        stickBackupHostWindowState = {};
        stickBackupWasFullScreen   = false;
        setStickOnscreenRelaxed (false);
        repaint();
        return;
    }

    stickDockedThicknessPx  = y2kGetWindowThicknessPx (getTopLevelComponent(), stickEdge);
    stickPendingThicknessPx = stickDockedThicknessPx;
    stickStableTicks        = 0;

    // 3.6) 锁定固定轴（T/B 锁宽放高，L/R 锁高放宽）
    applyStickResizeLocks();

    processor.setSavedStickThickness (stickEdge, stickEditorThicknessForSave());

    // 4) 更新 UI（隐藏最小化/置顶按钮；toolbar 切换到 X + 边选择按钮）
    repaint();
    workspace->setStickActive (true, (int) stickEdge);
    workspace->setStickPresetLabel (vertical ? "Side: Classic" : "Bar: Classic");
    workspace->resetUndoHistory();
}

void Y2KmeterAudioProcessorEditor::exitStickMode()
{
    if (! stickActive) return;

    // Hide 态下退出：先展开 → 退出 stick（恢复 Show 态备份）→ 再收起
    if (workspace != nullptr && ! workspace->isChromeVisible())
    {
        workspace->setChromeVisible (true);
        exitStickMode();
        workspace->setChromeVisible (false);
        revealArmed = true;
        return;
    }

    // 1) 先把当前 stick 槽布局与厚度存盘
    if (workspace != nullptr)
    {
        syncFloatingWindowStatesToWorkspace();
        persistCurrentLayoutToProcessor();
    }

    // 2) 取消 AppBar（恢复工作区并还原进入 Stick 前的桌面图标位置）
    releaseStickAppBarAndRestoreIconsLive();

    stickActive = false;
    stickSuspendedForTray_     = false;
    stickSuspendedForBackdrop_ = false;
    stickDockedThicknessPx     = 0;
    stickPendingThicknessPx = 0;
    stickStableTicks        = 0;
    stickDockRectPx         = {};

    // 3) 过渡保护：先还原完整窗口几何 / 伪全屏态 / 物理像素位置，再加载 0 槽布局。
    //    期间禁止 resized() 夹紧模块，确保原全屏/大窗布局 1:1 完美复原、绝不被临时小窗挤压。
    const bool prevPending = (workspace != nullptr) && workspace->isStartupRestorePending();
    if (workspace != nullptr && ! prevPending)
        workspace->setStartupRestorePending (true);

    auto* top = getTopLevelComponent();

    if (stickBackupHostWindowState.isValid())
    {
        // 会话内退出：直接复用进入 stick 前捕获的完整 HostWindowState
        // （含 pseudoFullScreen / preFullScreenBounds / 物理像素矩形）。
        restoreHostWindowState (stickBackupHostWindowState);
    }
    else
    {
        // 跨重启退出（由 restoreSavedStickSession 进入，内存无 HostWindowState 快照）：
        // 先彻底放宽 Editor + 顶层窗口限制，防止移动/放大窗口被旧 stick 锁夹回。
        relaxWindowResizeLimits();

        const bool restoreFullScreen = stickBackupWasFullScreen
                                    || processor.getSavedStickRestoreFullScreen();
        if (restoreFullScreen && top != nullptr && top != this)
        {
            const auto preFs = processor.getSavedStickRestorePreFsBounds();
            if (! preFs.isEmpty())
                top->setBounds (preFs);
            togglePseudoFullScreenGeometry();
        }
        else
        {
            auto restoreBounds = processor.getSavedStickRestoreBounds();
            if (restoreBounds.isEmpty())
                restoreBounds = stickBackupWindowBounds;

            if (! restoreBounds.isEmpty() && top != nullptr)
                top->setBounds (restoreBounds);

            syncWindowResizeLimits();
        }
    }

    // 4) 窗口几何与全屏状态已完全就位 → 再恢复非 stick 布局（0 槽优先，内存备份兜底）
    bool layoutRestored = false;
    if (workspace != nullptr)
    {
        const auto normalXml = processor.getSavedLayoutXml (Y2KmeterAudioProcessor::LayoutSlot::normal);
        if (normalXml.isNotEmpty())
            layoutRestored = workspace->loadLayoutFromXml (normalXml, false, /*preserveVirtuPet=*/true);

        if (! layoutRestored && stickBackupLayout.isValid())
            workspace->loadLayoutFromTree (stickBackupLayout, false, /*preserveVirtuPet=*/true);

        if (! prevPending)
            workspace->setStartupRestorePending (false);
        workspace->resized();
    }

    // 5) 清除 stick 会话存档（方向保留：下次进入仍从上次那一侧开始）
    processor.setSavedStickSession (false, stickEdge);
    processor.setSavedStickRestoreBounds ({});
    processor.setSavedStickRestoreFullScreen (false);
    processor.setSavedStickRestorePreFsBounds ({});

    // 6) 恢复浮动窗口
    restoreFloatingWindowsFromWorkspace();

    stickBackupLayout          = juce::ValueTree();
    stickBackupHostWindowState = {};
    stickBackupWindowBounds    = {};
    stickBackupWasFullScreen   = false;

    setStickOnscreenRelaxed (false);

    repaint();
    if (workspace != nullptr)
    {
        workspace->setStickActive (false);
        workspace->resetUndoHistory();
    }
}

void Y2KmeterAudioProcessorEditor::setStickEdge (Y2KmeterAudioProcessor::StickEdge newEdge)
{
    if (! stickActive || newEdge == stickEdge) return;

    // Hide 态下切边：先展开 → 切边 → 再收起
    if (workspace != nullptr && ! workspace->isChromeVisible())
    {
        workspace->setChromeVisible (true);
        setStickEdge (newEdge);
        workspace->setChromeVisible (false);
        revealArmed = true;
        if (! isVerticalStickActive())
            redockStickAfterGeometryChange();
        return;
    }

    using SE = Y2KmeterAudioProcessor::StickEdge;
    const bool oldVertical = Y2KmeterAudioProcessor::isVerticalStickEdge (stickEdge);
    const bool newVertical = Y2KmeterAudioProcessor::isVerticalStickEdge (newEdge);

    // 先撤销旧边 AppBar 占位（保留进入 Stick 前的原始桌面图标快照），避免新边计算工作区时把旧边占位算进去
    undockStickAppBarTemporarily();

    // 1) 保存当前边的布局与厚度到旧槽（此时 stickEdge 仍是旧边）
    if (workspace != nullptr)
    {
        syncFloatingWindowStatesToWorkspace();
        persistCurrentLayoutToProcessor();
    }

    // 2) 切换到目标边
    const int oldThickness = stickEditorThicknessForSave();
    stickEdge = newEdge;
    processor.setSavedStickSession (true, stickEdge);

    const int targetSlot = (int) Y2KmeterAudioProcessor::layoutSlotForStickEdge (stickEdge);
    const int savedT     = processor.getSavedStickThickness (stickEdge);
    const int fallbackT  = (oldVertical == newVertical && oldThickness > 0)
                               ? oldThickness
                               : (newVertical ? 360 : 250);
    const int targetT    = savedT > 0 ? savedT : fallbackT;

    // 先切换窗口几何到新边，再装载该边布局
    applyStickBarGeometry (stickEdge, targetT);

    if (! loadSavedStickSlotLayout (targetSlot))
    {
        ModuleWorkspace::LayoutPreset defPreset = ModuleWorkspace::LayoutPreset::horizontalFull;
        switch (stickEdge)
        {
            case SE::bottom: defPreset = ModuleWorkspace::LayoutPreset::horizontalBottom; break;
            case SE::left:   defPreset = ModuleWorkspace::LayoutPreset::verticalLeft;     break;
            case SE::right:  defPreset = ModuleWorkspace::LayoutPreset::verticalRight;    break;
            case SE::top:
            default:         defPreset = ModuleWorkspace::LayoutPreset::horizontalFull;   break;
        }
        applyLayoutPreset ((int) defPreset);
    }

    const bool reserveWorkArea = y2k::winfs::shouldReserveStickAppBarWorkArea (PinkXP::isTransparentBackdrop());
    stickSuspendedForBackdrop_ = ! reserveWorkArea;
    if (dockStickWindowWithIconGuard (getTopLevelComponent(), stickEdge, reserveWorkArea, &stickDockRectPx))
    {
        stickDockedThicknessPx  = y2kGetWindowThicknessPx (getTopLevelComponent(), stickEdge);
        stickPendingThicknessPx = stickDockedThicknessPx;
        stickStableTicks        = 0;
    }

    // 3) 锁定新方向的固定轴
    applyStickResizeLocks();

    // 4) 刷新工具栏边选择按钮与该方向对应的预设列表
    if (workspace != nullptr)
    {
        workspace->setStickActive (true, (int) stickEdge);
        workspace->setStickPresetLabel (newVertical ? "Side: Classic" : "Bar: Classic");
        workspace->resetUndoHistory();
    }

    processor.setSavedStickThickness (stickEdge, stickEditorThicknessForSave());
}

bool Y2KmeterAudioProcessorEditor::loadSavedStickSlotLayout (int slot)
{
    if (workspace == nullptr) return false;

    const auto xml = processor.getSavedLayoutXml (
        static_cast<Y2KmeterAudioProcessor::LayoutSlot> (slot));

    if (xml.isEmpty()) return false;
    if (! workspace->loadLayoutFromXml (xml, false, /*preserveVirtuPet=*/true)) return false;

    restoreFloatingWindowsFromWorkspace();
    return true;
}

void Y2KmeterAudioProcessorEditor::restoreSavedStickSession()
{
    const auto restoreEdge = pendingStickEdge;

    struct PendingReset
    {
        bool& flag;
        ModuleWorkspace* ws;
        ~PendingReset()
        {
            flag = false;
            if (ws != nullptr)
                ws->setStartupRestorePending (false);
        }
    } pendingReset { pendingStickRestore, workspace.get() };

    if (stickActive || workspace == nullptr || isPluginHost) return;

    auto* top = getTopLevelComponent();
    if (top == nullptr || getPeer() == nullptr) return;

    // 0) 先切到逻辑 stick 态，确保布局槽映射指向目标边
    stickActive = true;
    stickEdge   = restoreEdge;
    const bool vertical = Y2KmeterAudioProcessor::isVerticalStickEdge (stickEdge);

    // 1) 先展开 chrome（水平条的存档高度是 show 态等效高度）
    const bool wasHidden = ! workspace->isChromeVisible();
    if (wasHidden)
        workspace->setChromeVisible (true);

    // 2) 备份退出 stick 后的还原 bounds / 全屏标记
    stickBackupWindowBounds    = processor.getSavedStickRestoreBounds();
    stickBackupWasFullScreen   = processor.getSavedStickRestoreFullScreen();
    stickBackupHostWindowState = {};
    if (stickBackupWindowBounds.isEmpty())
        stickBackupWindowBounds = top->getScreenBounds();

    // 3) 按存档边/厚度铺条
    setStickOnscreenRelaxed (true);

    const int savedT = processor.getSavedStickThickness (stickEdge);
    applyStickBarGeometry (stickEdge, savedT > 0 ? savedT : (vertical ? 360 : 250));

    // 3.5) 窗口几何就位后重载该边布局，保证与上次退出逐像素一致
    loadSavedStickSlotLayout ((int) Y2KmeterAudioProcessor::layoutSlotForStickEdge (stickEdge));

    // 4) AppBar 驻留（透明背景下走非侵入式贴边悬浮）
    const bool reserveWorkArea = y2k::winfs::shouldReserveStickAppBarWorkArea (PinkXP::isTransparentBackdrop());
    stickSuspendedForBackdrop_ = ! reserveWorkArea;
    if (! dockStickWindowWithIconGuard (top, stickEdge, reserveWorkArea, &stickDockRectPx))
    {
        stickActive = false;
        setStickOnscreenRelaxed (false);
        relaxWindowResizeLimits();
        processor.setSavedStickSession (false, stickEdge);

        if (! stickBackupWindowBounds.isEmpty())
            top->setBounds (stickBackupWindowBounds);
        syncWindowResizeLimits();

        const auto normalXml = processor.getSavedLayoutXml (Y2KmeterAudioProcessor::LayoutSlot::normal);
        if (normalXml.isNotEmpty())
            workspace->loadLayoutFromXml (normalXml, false, /*preserveVirtuPet=*/true);
        restoreFloatingWindowsFromWorkspace();

        if (wasHidden)
        {
            workspace->setChromeVisible (false);
            revealArmed = true;
        }
        return;
    }

    stickDockedThicknessPx  = y2kGetWindowThicknessPx (top, stickEdge);
    stickPendingThicknessPx = stickDockedThicknessPx;
    stickStableTicks        = 0;

    // 5) 锁定固定轴
    applyStickResizeLocks();

    // 6) 更新 UI
    repaint();
    workspace->setStickActive (true, (int) stickEdge);
    workspace->setStickPresetLabel (vertical ? "Side: Classic" : "Bar: Classic");

    // 7) 存档是 hide 态：最后再收起
    if (wasHidden)
    {
        workspace->setChromeVisible (false);
        revealArmed = true;
        if (! vertical)
            redockStickAfterGeometryChange();
    }
}

void Y2KmeterAudioProcessorEditor::updateStickDockGeometry()
{
    if (! stickActive || stickSuspendedForTray_ || stickSuspendedForWallpaper_ || wallpaperModeActive_)
        return;

    auto* top = getTopLevelComponent();
    const auto winRect = y2kGetWindowRectPx (top);
    const int t = Y2KmeterAudioProcessor::isVerticalStickEdge (stickEdge)
                      ? winRect.getWidth()
                      : winRect.getHeight();
    if (t <= 0)
        return;

    // 1) 厚度变化（T/B 拖拽调高/调低，或 L/R 拖拽调宽/调窄）：
    //    等稳定 2 个 tick（10Hz → ~200ms）后重新 SETPOS，让系统工作区占位跟着走。
    if (t != stickDockedThicknessPx)
    {
        if (t != stickPendingThicknessPx)
        {
            stickPendingThicknessPx = t;
            stickStableTicks        = 0;
            return;
        }

        if (++stickStableTicks < 2)
            return;

        stickStableTicks = 0;

        const bool reserveWorkArea = y2k::winfs::shouldReserveStickAppBarWorkArea (PinkXP::isTransparentBackdrop());
        stickSuspendedForBackdrop_ = ! reserveWorkArea;
        if (dockStickWindowWithIconGuard (top, stickEdge, reserveWorkArea, &stickDockRectPx))
        {
            stickDockedThicknessPx  = y2kGetWindowThicknessPx (top, stickEdge);
            stickPendingThicknessPx = stickDockedThicknessPx;
            processor.setSavedStickThickness (stickEdge, stickEditorThicknessForSave());
        }

        return;
    }

    stickPendingThicknessPx = t;
    stickStableTicks        = 0;

    // 2) 厚度没变但窗口被挪走了：搬回上次提交的驻留矩形，保证窗口与占位始终重合。
    if (! stickDockRectPx.isEmpty() && winRect != stickDockRectPx)
        y2kMoveWindowToRectPx (top, stickDockRectPx);
}
#endif

// ==========================================================
// 窗口行为模型（v2.8.2 重构）
// ----------------------------------------------------------
//   ① L（布局锁定）—— 纯"交互闸门"：
//        · 禁止拖动窗口（mouseDown 不启动 windowDragger）
//        · 禁止用户缩放窗口（禁用 Editor / 顶层窗口上的缩放手柄）
//        · 禁止编辑模块 / 贴画（workspace->setLayoutLocked）
//      **不再**修改任何 resizeLimits、**不再**移动/缩放窗口。
//      旧实现靠 setResizeLimits(w,h,w,h) 锁尺寸，副作用是 setBoundsConstrained 会
//      把窗口夹进工作区（stick 下被推下去）、Hide 期间的尺寸快照与锁冲突（解锁后
//      拖不动 / 拖动后被拉回原位）。闸门模式从根上消除这些耦合。
//
//   ② Hide —— 标题栏 + 工具栏收起：
//        · 进入/退出：基于"当前"窗口一次性收缩/展开 chrome 高度（不再使用旧快照）。
//          锚点：stick 时固定驻留边；否则上半屏固定顶边、下半屏固定底边。
//        · 悬停：鼠标位于窗口内 → 标题栏/工具栏以浮层形式盖在内容之上；
//          离开 → 浮层收起。整个过程窗口几何**完全不变**。
//        · 进入 Hide 自动置顶（沿用旧行为）；不再强制 L。
//
//   ③ Stick —— AppBar 驻留：只有几何真正变化（进入/退出/切边/Hide 切换/
//      用户拖高度）才重新提交占位；悬停浮层不会触发任何占位变化。
//
//   存档兼容：ui.chromeVisible / layoutLocked / window.{x,y,w,h} 语义不变
//   （window bounds 仍按"Show 态等效尺寸"保存，见 Y2KStandaloneApp::saveMainWindowBounds）。
// ==========================================================
void Y2KmeterAudioProcessorEditor::handleLockClicked()
{
    applyLayoutLocked (! layoutLocked, /*initial*/ false);
}

bool Y2KmeterAudioProcessorEditor::isPureMeterLocked() const noexcept
{
    return workspace != nullptr && workspace->isPureMeterMode();
}

bool Y2KmeterAudioProcessorEditor::shouldLockFloatingWindow (const FloatingModuleWindow& wnd) const noexcept
{
    if (layoutLocked)
        return true;
    if (! isPureMeterLocked())
        return false;
    // 壁纸模式下自动开启的纯仪表隐藏仅针对嵌入桌面底层的壁纸画布，绝不锁定独立悬浮的 Winamp 模块
    if (wallpaperModeActive_)
    {
        if (const auto* hosted = wnd.getHostedModule())
            if (hosted->getModuleType() == ModuleType::winampPlayer)
                return false;
    }
    return true;
}

bool Y2KmeterAudioProcessorEditor::isFloatingModulePowerFrozenForTest (const ModulePanel* panel) const noexcept
{
    if (const auto* wnd = findFloatingWindowFor (panel))
        return wnd->isPowerFrozen();
    return false;
}

juce::PopupMenu::Options Y2KmeterAudioProcessorEditor::buildContextMenuOptionsAt (
    juce::Point<int> screenPos, ModulePanel* sourcePanel)
{
    auto opts = juce::PopupMenu::Options()
                    .withStandardItemHeight (juce::jmax (22, PinkXP::ui (24)))
                    .withDeletionCheck (*this);

    // 关键顺序：JUCE 中 withTargetComponent 会用该组件的整窗矩形覆盖 targetArea，
    // 因此必须先调用 withTargetComponent（保证伪全屏下 getInWindowMenuHost 正常挂载），
    // 紧接着再调用 withTargetScreenArea({ x, y, 1, 1 }) 精确锚定到鼠标点击位置！
    juce::Component* anchorComp = nullptr;
    if (sourcePanel != nullptr && sourcePanel->isFloating())
        anchorComp = sourcePanel;
    else if (getScreenBounds().contains (screenPos))
        anchorComp = this;

    if (anchorComp != nullptr)
    {
        opts = opts.withTargetComponent (*anchorComp);
        opts = opts.withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 });
        opts = PinkXP::withFullScreenMenuArea (opts, *anchorComp);
    }
    else
    {
        opts = opts.withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 });
        if (PinkXP::isStickDockActive())
        {
            if (const auto* disp = juce::Desktop::getInstance().getDisplays().getDisplayForPoint (screenPos))
                opts = opts.withParentAreaOverride (disp->safeAreaInsets.subtractedFrom (disp->totalArea));
        }
    }
    return opts;
}

juce::PopupMenu Y2KmeterAudioProcessorEditor::buildPureMeterContextMenu (ModulePanel* sourcePanel) const
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    menu.addItem (1, y2k::tr ("Exit Hide Mode (Show UI)   [Esc]"));

    const bool canRemoveFloating = (sourcePanel != nullptr
                                    && sourcePanel->isFloating()
                                    && findFloatingWindowFor (sourcePanel) != nullptr);
    if (canRemoveFloating)
        menu.addItem (4, y2k::tr ("Remove This Module"));

    if (! isPluginHost)
    {
        menu.addSeparator();
        menu.addItem (5, y2k::tr ("Export Video (MP4)..."));
        if (y2k::steam::workshop::anyWorkshopBackendLinked())
            menu.addItem (6, y2k::tr ("Upload to Workshop..."));

        menu.addSeparator();
        const bool isOnTopTicked = canRemoveFloating
                                       ? isFloatingModuleAlwaysOnTop (sourcePanel)
                                       : alwaysOnTopActive;
        menu.addItem (2, y2k::tr ("Always on Top"), true, isOnTopTicked);
        menu.addItem (3, y2k::tr ("Close Y2Kmeter"));
    }
    return menu;
}

juce::PopupMenu Y2KmeterAudioProcessorEditor::buildFloatingModuleContextMenu (ModulePanel& sourcePanel) const
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    if (sourcePanel.isFloating() && findFloatingWindowFor (&sourcePanel) != nullptr)
        menu.addItem (4, y2k::tr ("Remove This Module"));

    if (! isPluginHost)
    {
        menu.addSeparator();
        menu.addItem (2, y2k::tr ("Always on Top"), true, isFloatingModuleAlwaysOnTop (&sourcePanel));
        menu.addItem (5, y2k::tr ("Export Video (MP4)..."));
    }
    return menu;
}

void Y2KmeterAudioProcessorEditor::showPureMeterContextMenu (juce::Point<int> screenPos, ModulePanel* sourcePanel)
{
    if (editorBeingDestructed || ! isPureMeterLocked())
        return;

    auto menu = buildPureMeterContextMenu (sourcePanel);
    auto opts = buildContextMenuOptionsAt (screenPos, sourcePanel);

    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeThis (this);
    juce::Component::SafePointer<ModulePanel>                  safePanel (sourcePanel);
    menu.showMenuAsync (opts, [safeThis, safePanel] (int result)
    {
        auto* self = safeThis.getComponent();
        if (self == nullptr || self->editorBeingDestructed || result <= 0)
            return;

        if (result == 1)
        {
            self->setChromeVisible (true);
        }
        else if (result == 4)
        {
            juce::MessageManager::callAsync ([safeThis, safePanel]()
            {
                if (auto* ed = safeThis.getComponent())
                    if (auto* p = safePanel.getComponent())
                        if (! ed->editorBeingDestructed)
                            ed->closeFloatingModule (p);
            });
        }
        else if (result == 5 && ! self->isPluginHost)
        {
            self->openExportVideoDialog();
        }
        else if (result == 6 && ! self->isPluginHost)
        {
            self->openWorkshopWindow (3 /*Publish*/, 0 /*Full Setup*/);
        }
        else if (result == 2 && ! self->isPluginHost)
        {
            if (auto* p = safePanel.getComponent();
                p != nullptr && p->isFloating() && self->findFloatingWindowFor (p) != nullptr)
            {
                self->setFloatingModuleAlwaysOnTop (p, ! self->isFloatingModuleAlwaysOnTop (p));
            }
            else
            {
                self->setAlwaysOnTopActive (! self->alwaysOnTopActive);
            }
        }
        else if (result == 3 && ! self->isPluginHost)
        {
            self->handleCloseClicked();
        }
    });
}

void Y2KmeterAudioProcessorEditor::showFloatingModuleContextMenu (juce::Point<int> screenPos, ModulePanel& sourcePanel)
{
    if (editorBeingDestructed || ! sourcePanel.isFloating())
        return;

    auto menu = buildFloatingModuleContextMenu (sourcePanel);
    auto opts = buildContextMenuOptionsAt (screenPos, &sourcePanel);

    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeThis (this);
    juce::Component::SafePointer<ModulePanel>                  safePanel (&sourcePanel);
    menu.showMenuAsync (opts, [safeThis, safePanel] (int result)
    {
        auto* self = safeThis.getComponent();
        if (self == nullptr || self->editorBeingDestructed || result <= 0)
            return;

        if (result == 4)
        {
            juce::MessageManager::callAsync ([safeThis, safePanel]()
            {
                if (auto* ed = safeThis.getComponent())
                    if (auto* p = safePanel.getComponent())
                        if (! ed->editorBeingDestructed)
                            ed->closeFloatingModule (p);
            });
        }
        else if (result == 2 && ! self->isPluginHost)
        {
            if (auto* p = safePanel.getComponent())
                self->setFloatingModuleAlwaysOnTop (p, ! self->isFloatingModuleAlwaysOnTop (p));
        }
        else if (result == 5 && ! self->isPluginHost)
        {
            self->openExportVideoDialog();
        }
    });
}

bool Y2KmeterAudioProcessorEditor::isChromeHiddenOverlayVisibleForTest() const noexcept
{
    return chromeHiddenOverlay != nullptr && chromeHiddenOverlay->isVisible();
}

bool Y2KmeterAudioProcessorEditor::isUserResizeGateBlockedForTest() const noexcept
{
    return layoutLocked || isPureMeterLocked();
}

void Y2KmeterAudioProcessorEditor::applyLayoutLocked (bool locked, bool initial)
{
#ifdef Y2KMETER_MILKDROP_ONLY
    locked = true;
#else
    // v3.0.1：插件宿主模式一律视为"未锁定"。
    //   插件模式不绘制也不命中 L 按钮（见 getLockButtonBounds / drawTitleBar），
    //   任何来源的锁定（历史 settings、工程状态、布局预设里的 layoutLocked）
    //   都会变成无法解锁的死锁，因此在这里做最后一道闸门。
    if (isPluginHost)
        locked = false;
#endif

    layoutLocked = locked;

    // 复位任何进行中的窗口拖拽（避免用户按住鼠标切锁的边缘态）
    draggingWindow = false;

    // 同步 workspace（模块 tile / 贴画所在层）和所有浮动窗口（纯仪表隐藏态叠加生效）
    if (workspace != nullptr)
        workspace->setLayoutLocked (locked);
    for (auto& wnd : floatingWindows_)
        if (wnd != nullptr)
            wnd->setLayoutLocked (shouldLockFloatingWindow (*wnd));

    applyUserResizeGate();

    // 持久化：初次由 Processor state 驱动时不写回
    if (! initial)
        processor.setLayoutLocked (locked);

    repaint (getTitleBarBounds());
}

void Y2KmeterAudioProcessorEditor::applyUserResizeGate()
{
    // 插件宿主：窗口尺寸归宿主管理，模块尺寸锁定由 workspace->isLayoutLocked() 统一执行
    if (isPluginHost)
        return;

    // 显式锁定或纯仪表隐藏态均关闭外框缩放手柄/边条（隐藏右下角三角并防止贴边误拉伸），
    // 但不改写 resizeLimits，且纯仪表态仍允许通过悬停浮现的顶部标题栏平移窗口。
    const bool allow = ! layoutLocked && ! isPureMeterLocked();

    auto gate = [allow] (juce::Component& parent)
    {
        for (auto* c : parent.getChildren())
        {
            if (dynamic_cast<juce::ResizableCornerComponent*> (c) != nullptr
                || dynamic_cast<juce::ResizableBorderComponent*> (c) != nullptr)
            {
                c->setInterceptsMouseClicks (allow, false);
                c->setAlpha (allow ? 1.0f : 0.0f);
            }
        }
    };

    gate (*this);
    if (auto* top = getTopLevelComponent())
        if (top != this)
            gate (*top);
}

// AudioProcessorEditor::setResizeLimits 每次都会重建右下角缩放手柄 →
//   在子组件变化时重新套一次闸门，保证 L 状态始终生效。
void Y2KmeterAudioProcessorEditor::childrenChanged()
{
    juce::AudioProcessorEditor::childrenChanged();
    applyUserResizeGate();
}

int Y2KmeterAudioProcessorEditor::getChromeHeightPx() const noexcept
{
    // 必须与 Y2KStandaloneApp::saveMainWindowBounds 的 kChromeShrink 保持一致
    constexpr int kToolbarHeight = 36;   // == ModuleWorkspace::toolbarHeight
    return PinkXP::ui (titleBarHeight) + PinkXP::ui (kToolbarHeight);
}

void Y2KmeterAudioProcessorEditor::resetPureMeterHoverHintState (bool seedInsideWindow) noexcept
{
    hoverHintVisible_         = false;
    hoverHintArmed_           = ! seedInsideWindow;
    hoverHintWasInside_       = seedInsideWindow;
    hoverHintHasLastCursor_   = false;
    hoverHintLastCursorX_     = 0;
    hoverHintLastCursorY_     = 0;
    hoverHintLastActivityMs_  = 0;
    hoverHintLeaveStartMs_    = 0;
    hoverHintLeaving_         = false;
    hoverHintLeaveStartAlpha_ = 0.0f;
    hoverHintAlpha_           = 0.0f;
}

void Y2KmeterAudioProcessorEditor::setAutoHideMode (bool shouldHide)
{
    if (autoHideMode == shouldHide && chromeDim == shouldHide)
    {
        if (workspace != nullptr)
            workspace->setAutoHideActive (shouldHide);
        return;
    }

    // 切换态时清空按钮 hover/pressed 残留
    closeButtonHovered = closeButtonPressed = false;
    pinButtonHovered   = pinButtonPressed   = false;
    minButtonHovered   = minButtonPressed   = false;
    lockButtonHovered  = lockButtonPressed  = false;
    titleTextHovered   = false;
    draggingWindow     = false;

    // 浮层只属于 Hide 态：任何切换都先收起
    setChromeRevealed (false);

    autoHideMode = shouldHide;
    if (workspace != nullptr)
        workspace->setAutoHideActive (shouldHide);

    // v3.7：进入/退出纯仪表隐藏模式时，顶层窗口尺寸与位置**保持 100% 不变**（不再上下收缩 62px，
    //   也不触碰 ResizableWindow::setResizeLimits，杜绝 JUCE setBoundsConstrained 误移动贴边/跨屏窗口）。
    //   顶部标题栏与底部工具栏隐藏后释放出的竖直空间，交由 ModuleWorkspace 对所有模块做等比纵向拉伸铺满。
    chromeDim = shouldHide;
    hideAnchorKnown = false;
    hideAnchorBottom = false;

    // 纯仪表隐藏态：彻底隐藏顶部水印文字与悬浮关闭按钮（整个软件界面只保留仪表），
    // 不再通过鼠标悬停弹出顶部标题栏或底部任务栏；退出走右键菜单 / Esc / 右下角单颗 Show 按钮 / 系统托盘，
    // 悬停窗口时由顶部居中防迷路退出提示引导用户（静止 3 秒或移出窗口后自动淡出）。
    if (chromeHiddenOverlay != nullptr)
        chromeHiddenOverlay->setVisible (false);
    resetPureMeterHoverHintState (shouldHide);
    if (workspace != nullptr)
    {
        workspace->setCornerShowButtonRevealed (false);
        workspace->setPureMeterHoverHintAlpha (0.0f);
    }

    // 同步所有独立浮动窗口的纯仪表展开态与尺寸锁定态，以及主窗口缩放边框闸门
    const bool pureMeter = isPureMeterLocked();
    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr) continue;
        wnd->setLayoutLocked (shouldLockFloatingWindow (*wnd));
        if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && ! hosted->usesCustomFramelessChrome())
            hosted->setMeterOnlyMode (pureMeter);
        wnd->repaint();
        wnd->requestGlFrame();
    }
    applyUserResizeGate();

    if (shouldHide && tooltipWindow != nullptr)
        tooltipWindow->hideTip();

    desktopCacheDirty = true;
    resized();
    updateWorkspaceHitTestHoles();
    repaint();

    if (shouldHide)
    {
        if (! wallpaperModeActive_)
        {
            // 沿用旧行为：Standalone 进入常规 Hide 自动置顶；壁纸模式与插件宿主绝不加 TOPMOST
            if (! isPluginHost)
                setAlwaysOnTopActive (true);
            // 聚焦编辑器使 Esc 快捷键即时生效
            if (! isPluginHost && isShowing())
                grabKeyboardFocus();

            // 刚点完 Hide 鼠标还在右下角：需先移出该小热区一次再移回才显露单颗 Show 按钮
            revealArmed        = false;
            revealLastInsideMs = 0;
            chromeRevealPoller.callback = [this] { updateChromeReveal(); };
            chromeRevealPoller.startTimerHz (30);
        }
        else
        {
            chromeRevealPoller.stopTimer();
        }
    }
    else
    {
        chromeRevealPoller.stopTimer();
    }
}

void Y2KmeterAudioProcessorEditor::setChromeRevealed (bool shouldReveal)
{
    // 纯仪表隐藏态彻底禁止悬停浮现顶部抬头与底部任务栏
    if (! autoHideMode || ! chromeDim || isPureMeterLocked())
        shouldReveal = false;

    if (chromeRevealed == shouldReveal)
        return;

    chromeRevealed = shouldReveal;

    closeButtonHovered = closeButtonPressed = false;
    pinButtonHovered   = pinButtonPressed   = false;
    minButtonHovered   = minButtonPressed   = false;
    lockButtonHovered  = lockButtonPressed  = false;
    titleTextHovered   = false;

    if (workspace != nullptr)
    {
        workspace->setToolbarOverlayRevealed (shouldReveal);
        workspace->setOverlayPassThroughRect (shouldReveal
            ? getTitleBarBounds().withTrimmedBottom (-1) - workspace->getPosition()
            : juce::Rectangle<int>());
    }

    if (chromeHiddenOverlay != nullptr)
        chromeHiddenOverlay->setVisible (false);

    updateWorkspaceHitTestHoles();
    repaint();
}

void Y2KmeterAudioProcessorEditor::updateChromeReveal()
{
    if (! autoHideMode || PinkXP::isClickThroughBackdrop() || wallpaperModeActive_)
    {
        if (chromeRevealed)
            setChromeRevealed (false);
        resetPureMeterHoverHintState (false);
        if (workspace != nullptr)
        {
            workspace->setCornerShowButtonRevealed (false);
            workspace->setPureMeterHoverHintAlpha (0.0f);
        }
        chromeRevealPoller.stopTimer();
        return;
    }

    // 隐藏态永不弹出顶部抬头或底部完整工具栏；仅在鼠标悬停到原 Hide 按钮所在的
    // 右下角极小热区时显露单颗紧凑 Show 按钮，平时 0 像素打扰。
    if (chromeRevealed)
        setChromeRevealed (false);

    auto* top = getTopLevelComponent();
    if (top == nullptr || workspace == nullptr)
        return;

    const auto now = juce::Time::getMillisecondCounter();
    const bool showing = top->isShowing();

    bool inside = false;
    juce::Point<int> edLocal { -1, -1 };

   #if JUCE_WINDOWS
    bool resolvedWinPx = false;
    if (! y2kScreenSimulationActive())
    {
        const auto winPx = y2kGetWindowRectPx (top);
        juce::Point<int> cursorPx;
        Y2KMonitorPx mon;
        if (! winPx.isEmpty()
            && y2kGetCursorPosPx (cursorPx)
            && y2kGetMonitorPxForWindow (top, mon)
            && ! mon.total.isEmpty())
        {
            inside = showing && winPx.contains (cursorPx);
            if (inside)
            {
                const double scale = (mon.scale > 0.1) ? mon.scale : 1.0;
                const int lx = juce::jlimit (0, juce::jmax (0, getWidth()  - 1),
                                             y2kPxToLogical (cursorPx.x - winPx.getX(), scale));
                const int ly = juce::jlimit (0, juce::jmax (0, getHeight() - 1),
                                             y2kPxToLogical (cursorPx.y - winPx.getY(), scale));
                edLocal = { lx, ly };
            }
            resolvedWinPx = true;
        }
    }

    if (! resolvedWinPx)
   #endif
    {
        const auto area  = top->getScreenBounds();
        const auto mouse = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
        inside = showing && area.contains (mouse);
        if (inside)
            edLocal = getLocalPoint (nullptr, mouse);
    }

    const bool inCornerHotspot = inside
                                 && workspace->getCornerShowHotspotBounds()
                                               .contains (edLocal - workspace->getPosition());

    const bool mouseBtnDown = juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown();
    const bool modalOpen    = juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0;
    const bool busy         = mouseBtnDown || modalOpen;

    y2k::winfs::HideRevealState curState;
    curState.revealed     = workspace->isCornerShowButtonRevealed();
    curState.armed        = revealArmed;
    curState.lastActiveMs = revealLastInsideMs;

    y2k::winfs::HideRevealInput input;
    input.edgeBandMode     = true;
    input.insideWindow     = inside;
    input.inChromeEdgeZone = inCornerHotspot;
    input.busy             = busy;
    input.nowMs            = now;
    input.hideGraceMs      = 180;

    const auto nextState = y2k::winfs::stepHideChromeReveal (curState, input);
    revealArmed        = nextState.armed;
    revealLastInsideMs = nextState.lastActiveMs;

    workspace->setCornerShowButtonRevealed (nextState.revealed);

    // 悬停防迷路退出提示保护：鼠标移入窗口或移动时提示如何退出隐藏模式，
    // 移出窗口迅速淡出，光标在窗口内静止超 3 秒自动淡出（再次移动立即恢复）。
    y2k::winfs::PureMeterHoverHintState hintCur;
    hintCur.visible         = hoverHintVisible_;
    hintCur.armed           = hoverHintArmed_;
    hintCur.wasInsideWindow = hoverHintWasInside_;
    hintCur.hasLastCursor   = hoverHintHasLastCursor_;
    hintCur.lastCursorX     = hoverHintLastCursorX_;
    hintCur.lastCursorY     = hoverHintLastCursorY_;
    hintCur.lastActivityMs  = hoverHintLastActivityMs_;
    hintCur.leaveStartMs    = hoverHintLeaveStartMs_;
    hintCur.leaving         = hoverHintLeaving_;
    hintCur.leaveStartAlpha = hoverHintLeaveStartAlpha_;
    hintCur.alpha           = hoverHintAlpha_;

    y2k::winfs::PureMeterHoverHintInput hintIn;
    hintIn.insideWindow      = inside;
    hintIn.cursorX           = edLocal.x;
    hintIn.cursorY           = edLocal.y;
    hintIn.modalOpen         = modalOpen;
    hintIn.mouseButtonDown   = mouseBtnDown;
    hintIn.suppressedByToast = workspace->isStatusToastActive();
    hintIn.nowMs             = now;
    hintIn.idleHoldMs        = 3000;
    hintIn.leaveGraceMs      = 180;
    hintIn.fadeOutMs         = 350;
    hintIn.moveThresholdPx   = 3;

    const auto hintNext = y2k::winfs::stepPureMeterHoverHint (hintCur, hintIn);
    hoverHintVisible_         = hintNext.visible;
    hoverHintArmed_           = hintNext.armed;
    hoverHintWasInside_       = hintNext.wasInsideWindow;
    hoverHintHasLastCursor_   = hintNext.hasLastCursor;
    hoverHintLastCursorX_     = hintNext.lastCursorX;
    hoverHintLastCursorY_     = hintNext.lastCursorY;
    hoverHintLastActivityMs_  = hintNext.lastActivityMs;
    hoverHintLeaveStartMs_    = hintNext.leaveStartMs;
    hoverHintLeaving_         = hintNext.leaving;
    hoverHintLeaveStartAlpha_ = hintNext.leaveStartAlpha;
    hoverHintAlpha_           = hintNext.alpha;

    workspace->setPureMeterHoverHintAlpha (hintNext.alpha);
}
void Y2KmeterAudioProcessorEditor::RestoreFpsLimit (int hz)
{
    if (workspace == nullptr) return;

    // 先同步 workspace 内部的 fpsLimit 和按钮文案
    workspace->setFpsLimit (hz);

    // 再触发完整的 FPS 调度链路（等同用户手动点击按钮）
    if (workspace->onFpsLimitChanged)
        workspace->onFpsLimitChanged (workspace->getFpsLimit());
}

void Y2KmeterAudioProcessorEditor::RestoreFftSize (int size)
{
    if (workspace == nullptr) return;
    // 兼容旧版工程/设置文件读档（底部全局 FFT Size 控件已移除，不再覆盖各模块专属设置）
    workspace->setFftSize (size);
}

int Y2KmeterAudioProcessorEditor::GetUserRequestedFftSize() const noexcept
{
    return (workspace != nullptr) ? workspace->getFftSize() : 2048;
}

// ======================================================
// Toybox 档位（Off 已下线，钳制到 1..3）
// ======================================================
void Y2KmeterAudioProcessorEditor::setToyLevel (int level)
{
    const int l = juce::jlimit ((int) ToyLevel::Chill, (int) ToyLevel::Party, level);
    if (toyDirector) toyDirector->setLevel ((ToyLevel) l);
    if (workspace)   workspace->setToyLevel (l);
    processor.setSavedToyLevel (l);
}

int Y2KmeterAudioProcessorEditor::getToyLevel() const noexcept
{
    return toyDirector ? (int) toyDirector->getLevel() : (int) ToyLevel::Chill;
}


// 同步 workspace 的 hit-test 挖洞。
//   · chrome 可见时：无挖洞（workspace 占据 y=titleBarHeight 以下区域，顶部 26px 是
//     Editor 的标题栏范围，workspace 根本不覆盖那里，自然不需要挖洞）。
//   · chrome 隐藏时：workspace 扩到全窗口，顶部 26px 中存在"浮动关闭按钮矩形 +
//     标题文字矩形"两块区域需要冒泡给 Editor 处理；挖洞坐标已转换成 workspace
//     坐标系（workspace 此时 y=0，与 Editor 坐标系一致）。
void Y2KmeterAudioProcessorEditor::updateWorkspaceHitTestHoles()
{
    if (workspace == nullptr) return;

    // 插件宿主模式：没有自画浮动关闭按钮 / 标题文字，强制清空挖洞列表即可
    if (isPluginHost)
    {
        workspace->setHitTestHoles ({});
        return;
    }

    // 常驻态 / Hide 悬停浮层态 / 纯仪表隐藏态（ChromeHiddenOverlay 已完全关闭）：无需对 workspace 挖洞
    if (! chromeDim || chromeRevealed || chromeHiddenOverlay == nullptr || ! chromeHiddenOverlay->isVisible())
    {
        workspace->setHitTestHoles ({});
        return;
    }

    juce::Array<juce::Rectangle<int>> holes;

    // 1) 浮动关闭按钮矩形（固定位置，与 ChromeHiddenOverlay::getFloatingCloseButtonRect 保持一致）
    constexpr int floatMargin = 4;
    juce::Rectangle<int> closeRect (getWidth() - floatMargin - closeButtonSize,
                                     floatMargin,
                                     closeButtonSize, closeButtonSize);
    holes.add (closeRect);

    // 2) 标题文字矩形（实际像素宽度由 overlay paint 后回写；首次未 paint 时宽度为 0 不添加）
    if (chromeHiddenOverlay != nullptr)
    {
        const int textW = chromeHiddenOverlay->getCachedTitleTextWidth();
        if (textW > 0)
        {
            juce::Rectangle<int> textRect (28, 0, textW, titleBarHeight);
            holes.add (textRect);
        }
    }

    workspace->setHitTestHoles (holes);
}

// ==========================================================
// 鼠标事件：关闭按钮 hover/press/click + TitleBar 区拖动顶层窗口
//   · chromeDim 模式下，mouseEnter/Exit 控制 TitleBar 恢复/淡化
// ==========================================================
// ==========================================================
// 界面语言切换（y2k::i18n 广播回调，消息线程）
//   控件内部保存的是英文源文案，显示层在绘制时翻译 —— 所以这里不需要逐个
//   setText，只需把"会缓存字体 / 文字位图"的地方全部刷新一遍：
//     1) 换成新语言的字体（Typeface 进程内缓存，切回时零成本）；
//     2) 广播主题刷新：各模块订阅回调本就会失效静态文字层 / GL 快照 / 位图缓存；
//        Editor 自己的回调会失效桌面缓存并刷新所有浮动窗口；
//     3) sendLookAndFeelChange：ComboBox / Slider 数值框等重建内部 Label 并重取字体；
//     4) 工具栏语言按钮文案 + 重排；整窗重绘。
// ==========================================================
void Y2KmeterAudioProcessorEditor::applyLanguageChange()
{
    Y2K_LOG ("[i18n] language -> " + y2k::i18n::getCurrentLanguageCode());

    customTypeface = PinkXP::loadActiveTypeface();
    PinkXP::initCustomTypeface (customTypeface);

    PinkXP::notifyThemeSubscribers();

    sendLookAndFeelChange();
    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        // 浮动窗口标题（任务栏 / 窗口标题）在创建时按当时语言生成，这里同步刷新
        wnd->setName (y2k::tr (wnd->getModulePanel().getTitleText()) + " - Y2Kmeter");
        wnd->sendLookAndFeelChange();
        wnd->repaint();
    }

    if (workspace != nullptr)
        workspace->refreshLanguageUi();

    if (workshopWindow_ != nullptr && workshopWindow_->isVisible())
    {
        workshopWindow_->sendLookAndFeelChange();
        workshopWindow_->repaint();
    }

    if (onboardingChooser_ != nullptr)
        onboardingChooser_->refreshLanguageAndTheme();
    if (tutorialOverlay != nullptr && tutorialOverlay->isVisible())
        tutorialOverlay->refreshLanguageAndTheme();
    if (steamReviewBanner_ != nullptr && steamReviewBanner_->isVisible())
        steamReviewBanner_->refreshLanguageAndTheme();
    if (steamResidentHandoffDialog_ != nullptr)
        steamResidentHandoffDialog_->refreshLanguageAndTheme();
    if (obsGuideDialog_ != nullptr)
        obsGuideDialog_->refreshLanguageAndTheme();
    if (exportVideoDialog_ != nullptr)
        exportVideoDialog_->refreshLanguageAndTheme();
    if (shareCardDialog_ != nullptr)
        shareCardDialog_->refreshLanguageAndTheme();
    if (powerThrottleMode_ != y2k::standalone::PowerThrottleMode::normal)
        setPowerThrottleMode (powerThrottleMode_, powerEcoFps_);

    resized();
    repaint();
}

// ==========================================================
// 悬停提示（HoverHelp）：标题栏自绘按钮
//   直接复用 mouseMove 维护的 hover 状态，不重复做几何命中；
//   Y2KTooltipWindow 只在 Editor 本身位于鼠标下（标题栏 / 隐藏态浮层挖洞区）时
//   才会问到这里，其余区域的鼠标都被 workspace / 模块截走。
// ==========================================================
juce::String Y2KmeterAudioProcessorEditor::getTooltip()
{
    using y2k::help::make;

    if (titleTextHovered)
        return make ("Y2Kmeter website",
                     "Click to open the official website for updates, presets and news.");

    if (isPluginHost)
        return {};

    if (closeButtonHovered)
    {
        if (hasActiveWinampModule())
            return make ("Hide to tray",
                         "Winamp is loaded - closing the main window hides it to the system tray "
                         "while keeping Winamp open. Click the tray icon to restore, or right-click to quit all.");
        if (isClosePromptEnabled && isClosePromptEnabled())
            return make ("Close",
                         "Close the main window: choose whether to minimize to the system tray (default) "
                         "or quit Y2Kmeter completely.");
        if (isCloseToTrayEnabled && isCloseToTrayEnabled())
            return make ("Hide to tray",
                         "Hide the main window to the system tray (detached modules stay visible). "
                         "Right-click the tray icon to quit or change this setting.");
        return make ("Quit", "Close Y2Kmeter. Layout, theme and window position are saved "
                             "automatically and restored next time.");
    }

    if (pinButtonHovered)
        return make ("Always on top",
                     alwaysOnTopActive ? juce::String ("ON - the window floats above other apps. Click to release it.")
                                       : juce::String ("OFF - click to keep the window above other apps."));

    if (minButtonHovered)
    {
        if (onMinimizeRequested && isMinimizeToTrayEnabled && isMinimizeToTrayEnabled())
            return make ("Minimize to tray",
                         "Hide the main window to the system tray (detached modules stay visible). Click the tray icon to restore.");
        return make ("Minimise", "Send the window to the taskbar / Dock. Audio analysis keeps running.");
    }

    // 标题栏空白区：拖窗 / 双击伪全屏
    if (isTitleBarInteractive() && getTitleBarBounds().contains (getMouseXYRelative()))
        return make ("Title bar",
                     stickActive
                         ? juce::String ("Stick mode: the bar is docked to the screen edge. "
                                         "Use X and the edge button in the toolbar to leave or switch edges.")
                         : juce::String ("Drag to move the window. Double-click to fill the screen, "
                                         "double-click again to restore."));

    return {};
}

void Y2KmeterAudioProcessorEditor::mouseMove(const juce::MouseEvent& e)
{
    markUiInteractionNow();
    // 插件宿主模式：不处理按钮 hover 与 chromeDim 分支；但仍要处理"标题文字 hover"，
    //   让鼠标悬停到 "Y2Kmeter v1.1 iisaacbeats.cn" 上时出现手型光标和下划线，
    //   以便点击打开官网。
    if (isPluginHost)
    {
        mouseInsideEditor = true;

        auto tt = getTitleTextBounds();
        const int textW = juce::jmax (0, juce::jmin (cachedTitleTextW, tt.getWidth()));
        juce::Rectangle<int> hotspot (tt.getX(), tt.getY(), textW, tt.getHeight());
        const bool hovered = textW > 0 && hotspot.contains (e.getPosition());
        if (hovered != titleTextHovered)
        {
            titleTextHovered = hovered;
            setMouseCursor (hovered ? juce::MouseCursor::PointingHandCursor
                                    : juce::MouseCursor::NormalCursor);
            repaint (getTitleBarBounds());
        }
        return;
    }

    mouseInsideEditor = true;

    auto updateHover = [&] (bool& state, juce::Rectangle<int> rc)
    {
        const bool h = rc.contains (e.getPosition());
        if (h != state) { state = h; repaint (rc); }
    };

    if (chromeDim && ! chromeRevealed)
    {
        // 纯仪表隐藏态未悬停时顶部无任何隐藏浮层控件，直接清理残留 hover 并返回
        if (chromeHiddenOverlay == nullptr || ! chromeHiddenOverlay->isVisible())
        {
            closeButtonHovered = false;
            pinButtonHovered   = false;
            minButtonHovered   = false;
            if (titleTextHovered)
            {
                titleTextHovered = false;
                setMouseCursor (juce::MouseCursor::NormalCursor);
            }
            return;
        }

        const auto p = e.getPosition();
        const auto closeRc = chromeHiddenOverlay->getFloatingCloseButtonRect()
                                .translated (chromeHiddenOverlay->getX(),
                                             chromeHiddenOverlay->getY());
        const bool overClose = closeRc.contains (p);
        chromeHiddenOverlay->setCloseButtonHovered (overClose);
        closeButtonHovered = overClose; // 复用 Editor 的状态跟踪 press/click 流转

        // 标题文字 hover（宽度按 overlay 缓存的实际像素宽度计算，避免整条横条命中）
        const int textW = chromeHiddenOverlay->getCachedTitleTextWidth();
        juce::Rectangle<int> textRc (28 + chromeHiddenOverlay->getX(),
                                      chromeHiddenOverlay->getY(),
                                      juce::jmax (0, textW),
                                      titleBarHeight);
        const bool overText = textW > 0 && textRc.contains (p);
        chromeHiddenOverlay->setTitleTextHovered (overText);
        if (overText != titleTextHovered)
        {
            titleTextHovered = overText;
            setMouseCursor (overText ? juce::MouseCursor::PointingHandCursor
                                     : juce::MouseCursor::NormalCursor);
        }

        // 隐藏态下不再有 pin/minimise 按钮；强制清零以免切换回显示态时有残留 hover 视觉
        if (pinButtonHovered)   pinButtonHovered   = false;
        if (minButtonHovered)   minButtonHovered   = false;
    }
    else
    {
        updateHover (closeButtonHovered, getCloseButtonBounds());
        // stick 模式：pin/minimise 已隐藏，跳过 hover 检测（避免 cursor 变化）
        if (! stickActive)
        {
            updateHover (pinButtonHovered,   getPinButtonBounds());
            updateHover (minButtonHovered,   getMinimiseButtonBounds());
        }
        lockButtonHovered = false;

        // 标题文字 hover 检测（实际文字像素矩形，宽度由 paint 回写）
        auto tt = getTitleTextBounds();
        const int textW = juce::jmax (0, juce::jmin (cachedTitleTextW, tt.getWidth()));
        juce::Rectangle<int> hotspot (tt.getX(), tt.getY(), textW, tt.getHeight());
        const bool hovered = textW > 0 && hotspot.contains (e.getPosition());
        if (hovered != titleTextHovered)
        {
            titleTextHovered = hovered;
            setMouseCursor (hovered ? juce::MouseCursor::PointingHandCursor
                                    : juce::MouseCursor::NormalCursor);
            repaint (getTitleBarBounds());
        }
    }
}

// v2.8.2：Hide 悬停改由 updateChromeReveal 轮询，mouseEnter 只记录状态
void Y2KmeterAudioProcessorEditor::mouseEnter(const juce::MouseEvent&)
{
    mouseInsideEditor = true;
}

void Y2KmeterAudioProcessorEditor::mouseExit(const juce::MouseEvent& e)
{
    // 插件宿主模式：没有按钮 hover 要清理，但标题文字 hover 状态仍要复位
    //   （否则鼠标移出顶部抬头后，下划线和手型光标不会消失）。
    if (isPluginHost)
    {
        if (titleTextHovered)
        {
            titleTextHovered = false;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            repaint (getTitleBarBounds());
        }
        return;
    }

    auto clearHover = [&] (bool& state, juce::Rectangle<int> rc)
    {
        if (state) { state = false; repaint (rc); }
    };
    // 统一清理（两套 rect 都 repaint 一下开销可忽略）
    clearHover (closeButtonHovered, getCloseButtonBounds());
    clearHover (pinButtonHovered,   getPinButtonBounds());
    clearHover (minButtonHovered,   getMinimiseButtonBounds());
    lockButtonHovered = false;

    if (titleTextHovered)
    {
        titleTextHovered = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        repaint (getTitleBarBounds());
    }

    // 隐藏态：同步清空 overlay 的 hover 视觉
    if (chromeHiddenOverlay != nullptr)
    {
        chromeHiddenOverlay->setCloseButtonHovered (false);
        chromeHiddenOverlay->setTitleTextHovered (false);
    }

    juce::ignoreUnused (e);
    mouseInsideEditor = false;
}

// ==========================================================
// 标题文字点击 → 打开官网 + 成就 #7（ACH_ISAAC_DEPT_STORE）
//   三处调用点（插件宿主 / chrome 隐藏态 / 常规态）行为完全一致：
//   先起浏览器、再解锁。即使用户的系统没默认浏览器（launchInDefaultBrowser
//   返回 false），用户意图已经发生，成就照样给。
// ==========================================================
void Y2KmeterAudioProcessorEditor::openWebsiteFromTitleClick()
{
    juce::URL ("https://iisaacbeats.cn").launchInDefaultBrowser();
    y2k::ach::reportWebsiteVisited();
}

void Y2KmeterAudioProcessorEditor::mouseDown(const juce::MouseEvent& e)
{
    noteUserInteraction (true);
    // 纯仪表隐藏态：任意落到主窗口外壳/边缘的右键同样弹出解除隐藏菜单
    if (isPureMeterLocked() && e.mods.isPopupMenu())
    {
        showPureMeterContextMenu (e.getScreenPosition());
        return;
    }
    // 插件宿主模式：不处理右侧按钮（因为根本没画）和窗口拖拽（宿主负责），
    //   但允许"标题文字"点击打开官网。其他区域点击继续冒泡给子组件。
    if (isPluginHost)
    {
        auto tt = getTitleTextBounds();
        const int textW = juce::jmax (0, juce::jmin (cachedTitleTextW, tt.getWidth()));
        juce::Rectangle<int> hotspot (tt.getX(), tt.getY(), textW, tt.getHeight());
        if (textW > 0 && hotspot.contains (e.getPosition()))
        {
            openWebsiteFromTitleClick();
        }
        return;
    }

    // chrome 隐藏态（未悬停）：仅处理浮动关闭按钮 + 标题文字点击；
    //   悬停浮层显示时标题栏完整可用，走下方常规路径（可拖窗、可点 L/置顶/最小化/关闭）。
    if (chromeDim && ! chromeRevealed)
    {
        if (chromeHiddenOverlay == nullptr || ! chromeHiddenOverlay->isVisible())
            return;

        const auto p = e.getPosition();
        const auto closeRc = chromeHiddenOverlay->getFloatingCloseButtonRect()
                                .translated (chromeHiddenOverlay->getX(),
                                             chromeHiddenOverlay->getY());
        if (closeRc.contains (p))
        {
            closeButtonPressed = true;
            chromeHiddenOverlay->setCloseButtonPressed (true);
            return;
        }

        const int textW = chromeHiddenOverlay->getCachedTitleTextWidth();
        juce::Rectangle<int> textRc (28 + chromeHiddenOverlay->getX(),
                                      chromeHiddenOverlay->getY(),
                                      juce::jmax (0, textW),
                                      titleBarHeight);
        if (textW > 0 && textRc.contains (p))
        {
            openWebsiteFromTitleClick();
        }
        return;
    }

    // 1) 命中标题栏右侧三个按钮之一
    if (getCloseButtonBounds().contains (e.getPosition()))
    {
        closeButtonPressed = true;
        repaint (getCloseButtonBounds());
        return;
    }
    // stick 模式：最小化/置顶按钮已隐藏（paint 不画），这里也不再响应点击
    if (! stickActive && getPinButtonBounds().contains (e.getPosition()))
    {
        pinButtonPressed = true;
        repaint (getPinButtonBounds());
        return;
    }
    if (! stickActive && getMinimiseButtonBounds().contains (e.getPosition()))
    {
        minButtonPressed = true;
        repaint (getMinimiseButtonBounds());
        return;
    }

    // 2) 只有 TitleBar 区域才允许拖拽顶层窗口（模块 / toolbar 区不参与窗口拖拽）
    if (! getTitleBarBounds().contains(e.getPosition()))
        return;

    // 2.1) 命中标题文字热区 → 打开官网（iisaacbeats.cn），不启动窗口拖拽
    {
        auto tt = getTitleTextBounds();
        const int textW = juce::jmax (0, juce::jmin (cachedTitleTextW, tt.getWidth()));
        juce::Rectangle<int> hotspot (tt.getX(), tt.getY(), textW, tt.getHeight());
        if (textW > 0 && hotspot.contains (e.getPosition()))
        {
            openWebsiteFromTitleClick();
            return;
        }
    }

    if (juce::JUCEApplicationBase::isStandaloneApp())
    {
        // 若用户刚通过拖拽窗口边缘缩放退出了全屏几何，在按下抬头瞬间确保伪全屏标志已即时解除
        checkManualResizeExitFromPseudoFullScreen();

        // 锁定态 / stick 驻留态 / 伪全屏态：不启动顶层窗口拖拽。
        //   stick 驻留态的几何由 AppBar 管理，拖动会与占位脱节；双击全屏也会
        //   破坏贴边矩形，因此 mouseDoubleClick 里同样对 stickActive 早退。
        //   伪全屏态拖动会让"进入前的 bounds"与实际窗口脱节（退出还原时跳回去），
        //   演出场景里也容易误拖把全屏窗口拖走，因此直接禁止；双击仍可退出全屏。
        if (! layoutLocked && ! stickActive && ! pseudoFullScreen)
        {
            if (auto* top = getTopLevelComponent())
            {
               #if JUCE_WINDOWS
                // 混合 DPI 多屏：窗口拖动必须在物理像素上做（见 y2kSnapWindowToMonitorEdgesPx
                // 上方的说明）。ComponentDragger 的目标点 = 逻辑光标 - 按下偏移，而
                // "上下排布 + 缩放不同" 的桌面上逻辑光标坐标在中缝两侧不连续
                // （juce_Displays.cpp updateToLogical 的 on-bottom 分支用
                // physicalX / 父屏 scale 求逻辑 x），光标一过中缝窗口就整体瞬移。
                winDragStartRectPx = y2kGetWindowRectPx (top);
                winDragPxActive    = ! winDragStartRectPx.isEmpty()
                                     && y2kGetCursorPosPx (winDragStartCursorPx);
               #endif

                if (! winDragPxActive)
                    windowDragger.startDraggingComponent(top, e.getEventRelativeTo(top));

                draggingWindow = true;
            }
        }
    }
}

void Y2KmeterAudioProcessorEditor::mouseDrag(const juce::MouseEvent& e)
{
    // 插件宿主模式：无 chrome 拖窗需求
    if (isPluginHost) return;

    if (draggingWindow)
    {
        if (auto* top = getTopLevelComponent())
        {
           #if JUCE_WINDOWS
            // 绝对式物理拖动：目标 = 按下时窗口物理位置 + 光标物理位移。
            //   绝对式本身自带纠错 —— 跨 DPI 时 Windows 给的建议矩形（尺寸变化）
            //   不会累积漂移；只写位置不写尺寸，避免与 WM_DPICHANGED 互相覆盖。
            if (winDragPxActive)
            {
                juce::Point<int> cursorPx;
                if (y2kGetCursorPosPx (cursorPx))
                    y2kMoveWindowToPx (top, winDragStartRectPx.getTopLeft()
                                              + (cursorPx - winDragStartCursorPx));

                return;   // 物理路径失败也不回退：windowDragger 本次未启动
            }
           #endif

            windowDragger.dragComponent(top, e.getEventRelativeTo(top), nullptr);
        }
    }
}

void Y2KmeterAudioProcessorEditor::mouseUp(const juce::MouseEvent& e)
{
    noteUserInteraction (true);
    // 插件宿主模式：无 chrome 按钮点击处理
    if (isPluginHost) return;

    // 拖窗松手时做四边软吸附 + 防丢窗口：
    //   · Windows：全程物理像素，基准屏 = 光标所在显示器（详见
    //     y2kSnapWindowToMonitorEdgesPx 上方说明）。不再用
    //     getDisplayForRect（交集面积最大）判屏 —— 混合 DPI 的上下双屏上该判据
    //     会在窗口中心越过中缝时整体翻转，吸附基准线跳到另一块屏。
    //   · 其它平台：沿用 JUCE 逻辑坐标路径。
    if (draggingWindow)
    {
        if (auto* top = getTopLevelComponent())
        {
           #if JUCE_WINDOWS
            if (winDragPxActive)
            {
                winDragPxActive = false;

                if (! stickActive && top != static_cast<juce::Component*> (this))
                {
                    y2kSnapDebugDumpDisplays ("snap (first window drag release)");
                    y2kSnapWindowToMonitorEdgesPx (top, PinkXP::ui (titleBarHeight));
                }
            }
            else
           #endif
            {
                auto& displays = juce::Desktop::getInstance().getDisplays();
                auto  disp     = displays.getDisplayForRect (top->getScreenBounds());
                juce::Rectangle<int> area;
                if (disp != nullptr && ! disp->userArea.isEmpty())
                    area = disp->userArea;
                else if (auto primary = displays.getPrimaryDisplay())
                    area = primary->userArea;

                if (! area.isEmpty())
                {
                    const auto b = top->getScreenBounds();

                    // 顶部拖出回弹：标题栏拖出工作区顶部 → 强制弹回，
                    //   防止窗口"丢失"在屏幕上方（找不到标题栏拖回）。
                    if (b.getY() < area.getY())
                    {
                        top->setTopLeftPosition (b.getX(), area.getY());
                    }
                    else
                    {
                        // 四边边缘吸附（软 stick）：松手时任一边距工作区边缘
                        //   ≤ 阈值即贴到该边，方便把窗口精确调到屏幕边缘；
                        //   再次拖动窗口会自动脱离吸附（无"锁定"语义）。
                        constexpr int kStickThresholdPx = 8;
                        int x = b.getX();
                        int y = b.getY();

                        if (std::abs (b.getX() - area.getX()) <= kStickThresholdPx)
                            x = area.getX();
                        else if (std::abs (b.getRight() - area.getRight()) <= kStickThresholdPx)
                            x = area.getRight() - b.getWidth();

                        if (std::abs (b.getY() - area.getY()) <= kStickThresholdPx)
                            y = area.getY();
                        else if (std::abs (b.getBottom() - area.getBottom()) <= kStickThresholdPx)
                            y = area.getBottom() - b.getHeight();

                        if (x != b.getX() || y != b.getY())
                            top->setTopLeftPosition (x, y);
                    }
                }
            }
        }
    }

    winDragPxActive = false;
    draggingWindow = false;

    // 按下与抬起都落在同一按钮内才触发 click —— XP 风按钮的标准行为
    if (closeButtonPressed)
    {
        closeButtonPressed = false;

        // 根据当前 chrome 状态决定使用"浮动关闭按钮"还是"标题栏内的关闭按钮"的几何
        juce::Rectangle<int> rc;
        if (chromeDim && ! chromeRevealed && chromeHiddenOverlay != nullptr)
        {
            rc = chromeHiddenOverlay->getFloatingCloseButtonRect()
                    .translated (chromeHiddenOverlay->getX(),
                                 chromeHiddenOverlay->getY());
            chromeHiddenOverlay->setCloseButtonPressed (false);
        }
        else
        {
            rc = getCloseButtonBounds();
        }

        const bool stillOn = rc.contains (e.getPosition());
        repaint (rc);
        if (stillOn) handleCloseClicked();
        return;
    }
    if (pinButtonPressed)
    {
        pinButtonPressed = false;
        const bool stillOn = getPinButtonBounds().contains (e.getPosition());
        repaint (getPinButtonBounds());
        if (stillOn) handlePinClicked();
        return;
    }
    if (minButtonPressed)
    {
        minButtonPressed = false;
        const bool stillOn = getMinimiseButtonBounds().contains (e.getPosition());
        repaint (getMinimiseButtonBounds());
        if (stillOn) handleMinimiseClicked();
        return;
    }
    lockButtonPressed = false;
}

// ==========================================================
// 双击标题栏空白区 → 切换顶层窗口"伪最大化" / 还原（v2.5.8 修复）
//   · 参考 Windows 系统标题栏双击最大化的用户习惯；
//   · 命中矩形：抬头 titleBarHeight 高度内、避开右侧四个按钮和左侧标题文字热区；
//   · 仅 Standalone 有效，插件宿主模式下窗口由 DAW 管理，直接忽略；
//   · chrome 隐藏态下不响应（隐藏时"标题栏"实际不存在，浮层区域也不合适当"抬头"）；
//   · 【重要】不再使用 juce::ResizableWindow::setFullScreen —— JUCE 在 Windows 上
//     的实现是 ShowWindow(SW_SHOWMAXIMIZED)；对无原生标题栏窗口（Y2KMainWindow
//     使用 setUsingNativeTitleBar(false)）该 API 会把窗口撑到 monitor 物理边界
//     （覆盖任务栏），并且此时主窗口是 alwaysOnTop=true 与 PopupMenu / ComboBox
//     弹窗平级 topmost，主窗口铺满屏后 Popup 被 Z 序压住 → "右键添加模块"菜单、
//     底部 Toolbar 里 FPS/Source 下拉都看不见。
//   · 新方案：改走 toggleFakeFullScreen() —— Windows 手动 setBounds 到当前显示器的
//     userArea（已扣除任务栏），Popup 依然可以在主窗口内正常弹出且可视；
//     macOS 走原生 setFullScreen（覆盖菜单栏/Dock，完全全屏）。
//
// 踩坑记录：
//   · JUCE 双击流程是 mouseDown → mouseUp → mouseDoubleClick，中间的 mouseDown
//     会启动 windowDragger.startDraggingComponent()。这里进入全屏前要主动把
//     draggingWindow 复位，否则接下来任何 mouseDrag 都会尝试拖动窗口。
// ==========================================================
void Y2KmeterAudioProcessorEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isPluginHost) return;
    // Hide 态：浮现的标题栏只是浮层，全屏会与 Hide 的几何收缩互相干扰，不响应
    if (chromeDim)    return;
    // L 锁定：禁止改变窗口尺寸（但允许从伪全屏还原）
    if (layoutLocked && ! pseudoFullScreen) return;
    // stick 驻留态：全屏会破坏 AppBar 占位（窗口脱离贴边），禁止双击全屏
    if (stickActive)  return;

    // 命中区域：仅标题栏矩形，且不落在三个按钮 + 标题文字热区
    const auto pos = e.getPosition();
    if (! getTitleBarBounds().contains (pos)) return;

    if (getCloseButtonBounds()   .contains (pos)) return;
    if (getPinButtonBounds()     .contains (pos)) return;
    if (getMinimiseButtonBounds().contains (pos)) return;
    if (getLockButtonBounds()       .contains (pos)) return;

    {
        auto tt = getTitleTextBounds();
        const int textW = juce::jmax (0, juce::jmin (cachedTitleTextW, tt.getWidth()));
        juce::Rectangle<int> hotspot (tt.getX(), tt.getY(), textW, tt.getHeight());
        if (textW > 0 && hotspot.contains (pos)) return;
    }

    if (! juce::JUCEApplicationBase::isStandaloneApp()) return;

    // 前置的 mouseDown 已启动了 windowDragger —— 复位，避免全屏后残留拖动状态
    draggingWindow = false;

    toggleFakeFullScreen();
}

bool Y2KmeterAudioProcessorEditor::keyPressed(const juce::KeyPress& key) {
  if (isMilkdropExportBusy())
      return true;
  noteUserInteraction (true);
  // 纯仪表隐藏态：按 Esc 一键解除隐藏模式（壁纸模式下不解除壁纸纯仪表态；Standalone + VST3/AU 通用，不抢 TextEditor 或模态框）
  if (key == juce::KeyPress::escapeKey
      && isPureMeterLocked()
      && ! wallpaperModeActive_
      && juce::Component::getCurrentlyModalComponent() == nullptr
      && dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) == nullptr)
  {
      setChromeVisible (true);
      return true;
  }
  // P09: Ctrl+Shift+S (macOS Cmd+Shift+S) -> 3 秒桌搭分享卡（仅 Standalone，VST3/AU 绝不抢占宿主另存为快捷键）
  if (! isPluginHost && dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) == nullptr)
  {
      const auto mods = key.getModifiers();
      const int  code = key.getKeyCode();
     #if JUCE_MAC
      const bool isShareCombo = mods.isCommandDown() && mods.isShiftDown() && ! mods.isCtrlDown() && ! mods.isAltDown()
                             && (code == 'S' || code == 's');
     #else
      const bool isShareCombo = mods.isCtrlDown() && mods.isShiftDown() && ! mods.isAltDown()
                             && (code == 'S' || code == 's');
     #endif
      if (isShareCombo)
      {
          openShareCardDialog();
          return true;
      }
  }

  // Standalone 聚焦快捷切换：Ctrl+P 透明穿底
  if (! isPluginHost)
  {
      const auto mods = key.getModifiers();
      const int  code = key.getKeyCode();
      if (mods.isCtrlDown() && ! mods.isAltDown() && ! mods.isShiftDown()
          && (code == 'P' || code == 'p'))
      {
          if (onCtrlPShortcutPressed)
          {
              onCtrlPShortcutPressed();
              return true;
          }
      }
  }

  // ---- 全局撤回 / 重做：Ctrl(⌘)+Z / Ctrl(⌘)+Shift+Z / Ctrl+Y ----
  if (workspace != nullptr && workspace->handleUndoRedoKeyPress (key))
    return true;

  // ---- 诊断快捷键：Ctrl(⌘)+Shift+D ----
  //   导出"当前状态快照"并打开日志目录。用于用户反馈"偶尔卡一下但没卡死"
  //   的场景：让他在卡顿刚发生时按一下，日志里就留下当时的完整状态。
  if (! isPluginHost && y2k::diag::isEnabled())
  {
      const auto mods = key.getModifiers();
      if ((mods.isCtrlDown() || mods.isCommandDown()) && mods.isShiftDown()
          && key.getKeyCode() == 'D')
      {
          // 顺手把当前 z 序打进日志：图片被 GL 盖住时，这一行能直接说明
          //   "图片在模块下面"还是"合成没跑"。
          if (workspace != nullptr)
              Y2K_DIAG ("PAINT", juce::String ("[manual] z=") + workspace->diagDescribeZOrder());

          const auto snapshotPath = y2k::diag::exportSnapshot();
          y2k::diag::reportNow ("user pressed Ctrl+Shift+D");

          const auto dir = y2k::diag::getLogDirectory();
          dir.revealToUser();

          // 界面语言：标题 / 字段名走 y2k::tr（中文译文见 i18n/zh-CN.lang）
          y2k::ui::PinkXPAlertDialog::showAsync (
              y2k::ui::PinkAlertIcon::info,
              y2k::tr ("Diagnostics exported"),
              y2k::tr ("Log folder:") + "\n" + dir.getFullPathName()
                  + (snapshotPath.isNotEmpty()
                         ? "\n\n" + y2k::tr ("Snapshot:") + "\n" + snapshotPath
                         : juce::String()),
              { y2k::tr ("OK") });
          return true;
      }
  }

  // Milkdrop 键盘快捷键（v2.5.7）：← → 切预设，空格随机预设。
  // 只处理嵌入态 Milkdrop（脱离态由 FloatingModuleWindow::keyPressed 自行路由）。
  // 必须调用 MilkdropModule 的公开 API（prevPreset/nextPreset/randomPreset），
  // 它们内部会根据 isFloating() 正确路由到本地 GLView 或 Editor renderer；
  // 直接调 Editor 的 RequestMilkdropPreset* 在脱离态下会被挂起的 renderer 忽略。

#ifdef Y2KMETER_MILKDROP_ONLY
  // Milkdrop-only 插件变体：屏蔽 ← / → / 空格 键盘预设切换。
  // 该变体把预设切换暴露为宿主自动化参数（MD CC / automation）驱动，
  // 键盘控制会与宿主自动化产生冲突；完整版 Y2Kmeter（含 Standalone）仍保留。
  juce::ignoreUnused (key);
  return false;
#else

  MilkdropModule* milk = nullptr;
  if (workspace != nullptr) {
    for (int i = 0; i < workspace->getNumModules(); ++i) {
      if (auto* m = workspace->getModule(i)) {
        if (m->getModuleType() == ModuleType::milkdrop) {
          milk = dynamic_cast<MilkdropModule*>(m);
          break;
        }
      }
    }
  }

  if (milk == nullptr || ! milk->isKeyboardControlEnabled())
    return false;

  if (milk->isExportBusy())
    return false;

  if (key == juce::KeyPress::leftKey)  { milk->prevPreset();   return true; }
  if (key == juce::KeyPress::rightKey) { milk->nextPreset();   return true; }
  if (key == juce::KeyPress::spaceKey) { milk->randomPreset(); return true; }

  return false;
#endif
}

// ==========================================================
// 伪最大化 / 还原（v2.5.8）
//   替代 juce::ResizableWindow::setFullScreen，规避以下 Windows 下的两个副作用：
//     A) 无原生标题栏窗口（Y2KMainWindow 使用 setUsingNativeTitleBar(false)）
//        的 SW_SHOWMAXIMIZED 会撑到 monitor 物理边界（覆盖任务栏）；
//     B) 全屏后主窗口 alwaysOnTop=true 铺满屏，与 PopupMenu / ComboBox 弹窗平级
//        topmost，弹窗 Z 序被压住不可见。
//
// 方案（Windows）：手动 setBounds 到当前显示器 userArea（Windows 已扣除任务栏），
// 并暂时放宽 constrainer 的 resize limits；退出时把 bounds 与 limits 都还原。
// macOS：走原生 setFullScreen（toggleFullScreen → 独立 Space 覆盖菜单栏/Dock），
// 不受 Windows 伪最大化副作用影响，也不应使用 userArea 伪最大化。
//
// 与 layoutLocked 兼容：
//   · 若在锁定态进入，applyLayoutLocked 之前已把 constrainer min=max=当前尺寸
//     锁死，会阻止 setBounds 到 userArea。这里保存进入前的 limits，覆盖为
//     (0, 0, MAX, MAX)，setBounds 完再返回。退出时优先按锁定态重新 apply。
// ==========================================================
void Y2KmeterAudioProcessorEditor::toggleFakeFullScreen()
{
    auto* top = getTopLevelComponent();
    if (top == nullptr || top == this) return;

    auto* rw = dynamic_cast<juce::ResizableWindow*> (top);
    if (rw == nullptr) return;

#if JUCE_MAC
    if (onWindowGeometryChangeRequested)
        onWindowGeometryChangeRequested();
    // macOS 单独适配：默认走原生全屏（NSWindow toggleFullScreen → 进入独立 Space，
    // 覆盖菜单栏与 Dock），避免 v2.5.8 的伪最大化（setBounds 到 userArea）在
    // macOS 上留下系统菜单栏/Dock 空间。Windows 端仍走下方伪最大化路径。
    //   透明 / 透明穿底保护：原生全屏 Space 背后没有任何其他程序可透出（显示为纯黑），
    //   因此透明背景下进入全屏改走伪全屏（铺满 userArea，让开菜单栏与 Dock）；
    //   已处于伪全屏时同样走伪全屏分支退出。
    if (rw->isFullScreen() || (! pseudoFullScreen && ! PinkXP::isTransparentBackdrop()))
    {
        rw->setFullScreen (! rw->isFullScreen());
        return;
    }
#endif

    togglePseudoFullScreenGeometry();
}

void Y2KmeterAudioProcessorEditor::setPseudoFullScreenDirect (bool shouldBePseudoFullScreen)
{
    if (isPluginHost) return;
    if (shouldBePseudoFullScreen == pseudoFullScreen) return;

    auto* top = getTopLevelComponent();
    if (top == nullptr || top == this) return;

   #if JUCE_MAC
    if (auto* rw = dynamic_cast<juce::ResizableWindow*> (top))
        if (rw->isFullScreen())
            return; // 原生全屏中不叠加伪全屏几何
   #endif

    togglePseudoFullScreenGeometry();
}

void Y2KmeterAudioProcessorEditor::togglePseudoFullScreenGeometry()
{
    auto* top = getTopLevelComponent();
    if (top == nullptr || top == this) return;

    auto* rw = dynamic_cast<juce::ResizableWindow*> (top);
    if (rw == nullptr) return;

    const juce::ScopedValueSetter<bool> applyGuard (applyingPseudoFullScreenGeometry_, true);

    if (! pseudoFullScreen)
    {
        // -------- 进入伪全屏 --------
        // 1) 保存当前 bounds（逻辑；Windows 另存物理矩形，退出时优先用物理矩形还原）
        preFullScreenBounds = top->getBounds();
       #if JUCE_WINDOWS
        preFullScreenRectPx = y2kGetWindowRectPx (top);
       #endif

        // 2) 临时放宽双层 constrainer，保证 MoveWindow / setBounds 到 userArea 畅通无阻
        relaxWindowResizeLimits();

        // 3) 计算目标 bounds：当前显示器的 userArea（已扣除任务栏）
       #if JUCE_WINDOWS
        if (! y2kScreenSimulationActive())
        {
            Y2KMonitorPx mon;
            if (y2kGetMonitorPxForWindow (top, mon) && ! mon.work.isEmpty())
            {
                const auto targetRect = y2kComputeSafePseudoFullScreenRectPx (mon);
                y2kMoveWindowToRectPx (top, targetRect);
                pseudoFullScreen = true;
                syncWindowResizeLimits();
                // 必须在 syncWindowResizeLimits() 之后再次对齐物理像素矩形，防止 125%/150%/175% DPI 下
                // 逻辑 setBoundsConstrained 四舍五入抹掉 1px 防 FSO 缩进而误入 Windows 真全屏！
                if (y2kGetWindowRectPx (top) != targetRect)
                    y2kMoveWindowToRectPx (top, targetRect);
                y2kReapplyDwmTransparencyIfActive (top);
                const auto actualPx = y2kGetWindowRectPx (top);
                pseudoFullScreenRectPx = actualPx.isEmpty() ? targetRect : actualPx;
                pseudoFullScreenBounds = top->getBounds();
                pseudoFullScreenWorkPx = mon.work;
                pseudoFullScreenEdgeCheckTicks = 0;
                return;
            }
        }
       #endif

        auto& displays = juce::Desktop::getInstance().getDisplays();
        auto  disp     = displays.getDisplayForRect (top->getScreenBounds());
        juce::Rectangle<int> target;
        if (disp != nullptr && ! disp->userArea.isEmpty())
            target = disp->userArea;
        else if (auto primary = displays.getPrimaryDisplay())
            target = primary->userArea;
        else
            target = top->getScreenBounds(); // 兜底，理论上到不了

       #if JUCE_WINDOWS
        if (! y2kScreenSimulationActive() && disp != nullptr
            && target.contains (disp->totalArea) && target.getHeight() > 2)
            target = target.withTrimmedBottom (1);
       #endif

        // 4) 应用
        top->setBounds (target);
       #if JUCE_WINDOWS
        y2kReapplyDwmTransparencyIfActive (top);
       #endif

        pseudoFullScreen = true;
        syncWindowResizeLimits();
        pseudoFullScreenBounds = top->getBounds();
    }
    else
    {
        // -------- 退出伪全屏，恢复原 bounds 与统一 limits --------
        relaxWindowResizeLimits();

        pseudoFullScreenBounds = {};
       #if JUCE_WINDOWS
        pseudoFullScreenRectPx = {};
        pseudoFullScreenWorkPx = {};
        pseudoFullScreenEdgeCheckTicks = 0;
        if (! preFullScreenRectPx.isEmpty() && y2kIsRectOnAnyMonitorPx (preFullScreenRectPx))
        {
            auto restorePx = preFullScreenRectPx;
            if (! y2kScreenSimulationActive())
            {
                Y2KMonitorPx mon;
                if (y2kGetMonitorPxForPoint (restorePx.getCentre(), mon))
                    restorePx = y2kAvoidTrueFullScreenRectPx (restorePx, mon);
            }
            y2kMoveWindowToRectPx (top, restorePx);
            preFullScreenRectPx = {};
        }
        else
       #endif
        if (! preFullScreenBounds.isEmpty())
            top->setBounds (preFullScreenBounds);

       #if JUCE_WINDOWS
        y2kReapplyDwmTransparencyIfActive (top);
       #endif

        pseudoFullScreen = false;
        syncWindowResizeLimits();
    }
}

// ==========================================================
// 启动恢复伪全屏（v2.9.9 补充）
//   Standalone 读到 window.fullscreen=1 后，在窗口上屏后的 callAsync 里调用。
//   必须晚于 restoreMainWindowBounds()（普通几何先就位）与 peer 创建：
//   Windows 伪全屏按物理像素贴合当前显示器工作区（MonitorFromWindow）。
//
//   直接复用 toggleFakeFullScreen() 的"进入"分支，因此：
//     · preFullScreenBounds 记录的是刚恢复出来的普通窗口尺寸，落盘严格幂等；
//     · resize limits / 编辑器 constrainer 的放宽与双击进入完全同源；
//     · 若进入失败（拿不到显示器信息），pseudoFullScreen 保持 false，
//       下次退出写回 window.fullscreen=0，不会反复尝试。
// ==========================================================
void Y2KmeterAudioProcessorEditor::restorePseudoFullScreen()
{
    if (isPluginHost) return;
    if (pseudoFullScreen) return;
    if (! isShowing()) return;

    // stick 驻留态与全屏互斥：启动时若有待恢复的 stick 会话，
    //   restoreSavedStickSession() 会接管窗口几何，这里不能抢先搬窗口。
    //   pendingStickRestore 是 Windows 专属成员（见 PluginEditor.h 的
    //   #if JUCE_WINDOWS 块），非 Windows 上 stick 恒不激活，无需判断。
   #if JUCE_WINDOWS
    if (stickActive || pendingStickRestore) return;
   #endif

    auto* top = getTopLevelComponent();
    if (top == nullptr || top == this) return;

   #if JUCE_MAC
    // macOS 走系统原生全屏（不是本函数的伪全屏），恢复动作由
    //   Y2KStandaloneApp::initialise() 在窗口上屏后按 window.nativeFullScreen
    //   延迟调用 setFullScreen(true) —— 这里直接返回。
    return;
   #else
    toggleFakeFullScreen();
   #endif
}

void Y2KmeterAudioProcessorEditor::setBackdropWindowTransitionPending (bool pending)
{
    if (workspace == nullptr) return;
    workspace->setBackdropWindowTransitionPending (pending);
    if (! pending && ! workspace->isStartupRestorePending())
        workspace->resized();
}

void Y2KmeterAudioProcessorEditor::beginStartupWindowRestore() noexcept
{
    if (workspace != nullptr)
        workspace->setStartupRestorePending (true);
}

void Y2KmeterAudioProcessorEditor::endStartupWindowRestore()
{
   #if JUCE_WINDOWS
    // Stick 会话恢复延后到首个 10Hz timerCallback（restoreSavedStickSession）
    //   才把窗口切为条状并重载 stick 槽；此处保持保护，由 restoreSavedStickSession 收尾解除。
    if (pendingStickRestore)
        return;
   #endif

    if (workspace != nullptr)
    {
        if (! workspace->isStartupRestorePending())
            return;

        workspace->setStartupRestorePending (false);
        if (workspace->getWidth() > 0 && workspace->getHeight() > 0)
            workspace->resized();
    }
}

// ==========================================================
// 音频源下拉：Editor 对外 API → 转发到 Workspace
// ==========================================================
void Y2KmeterAudioProcessorEditor::setAudioSourceItems (
    const juce::Array<AudioSourceEntry>& items,
    const juce::String& selectedSourceId)
{
    if (workspace == nullptr) return;

    juce::Array<ModuleWorkspace::AudioSourceItem> ws;
    ws.ensureStorageAllocated (items.size());
    for (const auto& it : items)
        ws.add ({ it.displayName, it.sourceId, it.isLoopback, it.submenuPath, it.separatorBefore });

    workspace->setAudioSourceItems (ws, selectedSourceId);
}

// ==========================================================
// 持久化辅助：chrome 可见性（Standalone 在 save/restore 时使用）
// ==========================================================
bool Y2KmeterAudioProcessorEditor::isChromeVisible() const
{
    return workspace != nullptr ? workspace->isChromeVisible() : true;
}

void Y2KmeterAudioProcessorEditor::setChromeVisible (bool shouldBeVisible)
{
    if (workspace != nullptr)
    {
        workspace->setChromeVisible (shouldBeVisible);
        RequestGlFrame();
    }
}

void Y2KmeterAudioProcessorEditor::relaxWindowResizeLimits()
{
    if (isPluginHost)
    {
        setResizeLimits (kPluginMinW, kPluginMinH, kPluginMaxW, kPluginMaxH);
        return;
    }

    setResizeLimits (1, 1, kStandaloneMaxDim, kStandaloneMaxDim);
    if (auto* top = getTopLevelComponent())
        if (auto* rw = dynamic_cast<juce::ResizableWindow*> (top))
            rw->setResizeLimits (1, 1, kStandaloneMaxDim, kStandaloneMaxDim);
}

void Y2KmeterAudioProcessorEditor::syncWindowResizeLimits()
{
    if (isPluginHost)
    {
        setResizeLimits (kPluginMinW, kPluginMinH, kPluginMaxW, kPluginMaxH);
        return;
    }

   #if JUCE_WINDOWS
    if (stickActive)
    {
        applyStickResizeLocks();
        return;
    }
   #endif

    const int  baseMinW     = kStandaloneMinW;
    const int  baseMinH     = kStandaloneMinH;

    // 保护：仅当当前窗口已有有效尺寸且小于常规底限时才向下兼容，避免把用户现有小窗强行撑大
    const int curEdW = getWidth();
    const int curEdH = getHeight();

    if (windowSizeLocked_ && curEdW >= 64 && curEdH >= 32)
    {
        setResizeLimits (curEdW, curEdH, curEdW, curEdH);
        if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
            if (auto* rw = dynamic_cast<juce::ResizableWindow*> (top))
                rw->setResizeLimits (rw->getWidth(), rw->getHeight(), rw->getWidth(), rw->getHeight());
        return;
    }

    const int edMinW = (curEdW >= 64) ? juce::jmin (baseMinW, curEdW) : baseMinW;
    const int edMinH = (curEdH >= 32) ? juce::jmin (baseMinH, curEdH) : baseMinH;

    setResizeLimits (edMinW, edMinH, kStandaloneMaxDim, kStandaloneMaxDim);

    if (auto* top = getTopLevelComponent())
    {
        if (top != this)
        {
            if (auto* rw = dynamic_cast<juce::ResizableWindow*> (top))
            {
                const int frameW = (curEdW > 0) ? juce::jmax (0, rw->getWidth()  - curEdW) : 0;
                const int frameH = (curEdH > 0) ? juce::jmax (0, rw->getHeight() - curEdH) : 0;
                const int rwMinW = (rw->getWidth()  >= 64) ? juce::jmin (edMinW + frameW, rw->getWidth())  : (edMinW + frameW);
                const int rwMinH = (rw->getHeight() >= 32) ? juce::jmin (edMinH + frameH, rw->getHeight()) : (edMinH + frameH);
                if (auto* c = rw->getConstrainer())
                {
                    if (c->getMinimumWidth() != rwMinW || c->getMinimumHeight() != rwMinH
                        || c->getMaximumWidth() != kStandaloneMaxDim || c->getMaximumHeight() != kStandaloneMaxDim)
                        rw->setResizeLimits (rwMinW, rwMinH, kStandaloneMaxDim, kStandaloneMaxDim);
                }
                else
                {
                    rw->setResizeLimits (rwMinW, rwMinH, kStandaloneMaxDim, kStandaloneMaxDim);
                }
            }
        }
    }
}

void Y2KmeterAudioProcessorEditor::relaxConstrainerForWindowSize (int, int)
{
    syncWindowResizeLimits();
}

void Y2KmeterAudioProcessorEditor::prepareConstrainerForWindowRestore (int, int)
{
    relaxWindowResizeLimits();
}

// ==========================================================
// timerCallback —— 10Hz 拉 Processor 的 CPU 占用，广播给所有模块；
//                  同时按 1s 窗口换算实际 FPS，下发给 workspace 的 FPS 标签
// ==========================================================
void Y2KmeterAudioProcessorEditor::timerCallback()
{
    // v2.9.3：帧耗时统计周期性落盘（诊断构建；release 构建为空操作）
   #if Y2K_ENABLE_FRAME_PERF_LOG
    y2k::perflog::dumpIfDue();
   #endif

    if (wallpaperModeActive_)
        tickWallpaperSilenceFade (juce::Time::getMillisecondCounterHiRes() * 0.001);

    // 成就 #3（深潜）：每 ≈300ms 采样一次当前 Milkdrop 预设。
    //   · 采样而不是挂钩 GL 线程的切换点 —— 预设切换发生在 GL 线程，
    //     那里不能碰 Steam；而"当前预设路径"这个 getter 本身是线程安全的。
    //   · 未 attach（插件宿主 / 非 Steam 版）时 isActive() 为 false，直接跳过。
    if (y2k::ach::isActive() && ++achPresetPollTicks >= 3)
    {
        achPresetPollTicks = 0;
        y2k::ach::reportMilkdropPreset (GetMilkdropCurrentPresetFilePath());
    }

    // ---- 诊断：消息线程心跳 ----
    //   这个 Timer 是 10Hz 消息线程存活的最可靠标志。它停了 = 消息线程
    //   被卡住（无论是死在 GL 锁、音频锁还是绘制里），看门狗据此报警。
    if (y2k::diag::isEnabled())
    {
        y2k::diag::setThreadTag ("UI");
        y2k::diag::heartbeat (y2k::diag::Channel::UiMessage);
        y2k::diag::setChannelActive (y2k::diag::Channel::UiMessage, true);
        y2k::diag::addUiTick();

        // GL 通道：仅当窗口真的在屏幕上、且最近确实在出帧时才要求出帧。
        //   · 最小化 / 隐藏 / 上下文未 attach：JUCE 本来就不出帧，不能算卡死；
        //   · 窗口静止（空工作区、无任何重绘）：30s 内出帧计数不变 → 不再监视，
        //     否则"界面静止"会被误报成"卡死"。
        const juce::int64 glNow = glFrameCounter.load (std::memory_order_relaxed);
        const double nowWallMs  = juce::Time::getMillisecondCounterHiRes();
        if (glNow != diagLastGlCounter)
        {
            diagLastGlCounter         = glNow;
            diagGlCounterChangeWallMs = nowWallMs;
        }

        // 至少真正出过一帧才开始监视（从未出帧的窗口不算"卡死"，
        //   那种情况由看门狗的"attach 后 10s 无 GL 上下文"告警覆盖）。
        const bool glFlowing = glNow > 0
                                 && (nowWallMs - diagGlCounterChangeWallMs) < 30000.0;

        bool glActive = openGLContext.isAttached() && isShowing() && isVisible() && glFlowing;
        if (auto* peer = getPeer())
            if (peer->isMinimised())
                glActive = false;
        y2k::diag::setChannelActive (y2k::diag::Channel::GlFrame, glActive);

        // ---- v3.0.1：组件层合成健康度（每 5s 一行）----
        //   GL 每帧都会写后缓冲，但 JUCE 只在"存在组件脏区"时才重新合成组件层
        //   （juce_OpenGLContext.cpp: renderOpenGL → 仅 isUpdating 时 paintComponent）。
        //   所以一旦组件重绘链断了，GL 内容就会永久压住图片/其它模块。
        //   这里同时记录：GL 出帧数、组件合成数、各模块的重绘/合并/跳过计数、
        //   以及工作区 z 序（判断图片到底在模块上面还是下面）。
        {
            static juce::uint32 lastGlTicks   = 0;
            static juce::uint32 lastCompTicks = 0;
            static double       lastReportMs  = 0.0;

            const juce::uint32 glT   = (juce::uint32) glNow;
            // 用工作区的 paint 次数当"组件层合成次数"：
            //   Editor 自身的 paint 会被不透明子组件（模块）遮挡裁剪掉，读数偏小，
            //   工作区是模块的父级，几乎每次合成都会跑到。
            const juce::uint32 compT = (workspace != nullptr) ? workspace->diagGetPaintTicks() : 0;

            if (lastReportMs <= 0.0)
            {
                lastReportMs  = nowWallMs;
                lastGlTicks   = glT;
                lastCompTicks = compT;
            }
            else if (nowWallMs - lastReportMs >= 5000.0)
            {
                const double dt = juce::jmax (0.001, (nowWallMs - lastReportMs) / 1000.0);
                const juce::uint32 dGl   = glT   - lastGlTicks;
                const juce::uint32 dComp = compT - lastCompTicks;

                juce::String line;
                line << "gl=" << juce::String ((int) std::lround ((double) dGl / dt)) << "/s"
                     << " comp=" << juce::String ((double) dComp / dt, 1) << "/s";

                if (workspace != nullptr)
                    line << " | z=" << workspace->diagDescribeZOrder()
                         << " | "  << workspace->diagTakePaintStats();

                Y2K_DIAG ("PAINT", line);

                // 渲染线程分段耗时（JUCE 补丁 0006）：定位 GL 帧时间花在哪。
                //   每项为"每帧平均 ms"；paint 项按"实际重绘组件层的帧"平均。
                {
                    const auto rs = openGLContext.takeRenderStats();
                    if (rs.frames > 0)
                    {
                        const double f  = (double) rs.frames;
                        const double pf = (double) juce::jmax (1, rs.paintedFrames);
                        juce::String ph;
                        ph << "frames=" << rs.frames << " paint=" << rs.paintedFrames
                           << " | per-frame ms: preLock " << juce::String (rs.preLockMs / f, 2)
                           << " sleep " << juce::String (rs.sleepMs / f, 2)
                           << " lockWait " << juce::String (rs.lockWaitMs / f, 2)
                           << " renderOpenGL " << juce::String (rs.rendererMs / f, 2)
                           << " paintComp " << juce::String (rs.paintMs / f, 2)
                           << " draw " << juce::String (rs.drawMs / f, 2)
                           << " swap " << juce::String (rs.swapMs / f, 2)
                           << " | paintComp/painted-frame " << juce::String (rs.paintMs / pf, 2)
                           << "ms, " << juce::String (rs.paintedMPix / pf, 3) << "Mpx";
                        Y2K_DIAG ("GLPHASE", ph);
                        if (toyDirector != nullptr && toyDirector->clock != nullptr)
                        {
                            const auto ts = toyDirector->clock->takeDiagSnapshot();
                            juce::String tl;
                            tl << "free=" << ts.freeActors << " fullEmoji=" << ts.fullEmoji
                               << " target=" << ts.emojiTarget << " smoothedFps="
                               << juce::String (ts.smoothedFps, 1)
                               << " | overlay paints=" << ts.overlayPaints
                               << " actors=" << ts.overlayActorsPainted
                               << " ms=" << juce::String (ts.overlayPaintMs, 1)
                               << " glToy=" << (toyDirector->isGlToyActive() ? 1 : 0)
                               << " degraded=" << ts.degradedFreeActors;
                            Y2K_DIAG ("TOY", tl);
                        }
                    }
                }
                if (workspace != nullptr)
                {
                    for (int i = 0; i < workspace->getNumModules(); ++i)
                        if (auto* md = dynamic_cast<MilkdropModule*> (workspace->getModule (i)))
                        {
                            Y2K_DIAG ("PAINT", juce::String ("milkdrop ") + md->diagDescribeGlView());
                            break;
                        }
                }

                if (dGl > 0 && dComp == 0)
                    Y2K_DIAG ("PAINT", y2k::diag::u8 ("!! 5s 内 GL 出了 ")
                                        + juce::String ((int) dGl)
                                        + y2k::diag::u8 (" 帧但组件层零合成 —— GL 内容会永久压住所有组件"));

                lastReportMs  = nowWallMs;
                lastGlTicks   = glT;
                lastCompTicks = compT;
            }
        }

        y2k::diag::setEditorState (getWidth(), getHeight(),
                                   (float) openGLContext.getRenderingScale(),
                                   openGLContext.isAttached(),
                                   true,
                                   milkdrop_render_ready_.load(),
                                   (int) getNumChildComponents(),
                                   glFrameCounter.load (std::memory_order_relaxed));
    }

    if (workspace == nullptr) return;

    const bool powerFrozenNow = (powerThrottleMode_ == y2k::standalone::PowerThrottleMode::frozen);

    // 低分辨率适配（多屏）：10Hz 轮询当前窗口所在显示器，跨屏移动或显示器
    //   分辨率变化时自动校准 UI 密度缩放。Editor 是顶层窗口的子组件，窗口被
    //   拖到另一台显示器时 Editor::moved() 不会触发，因此必须用轮询兜底。
    //   主窗口隐藏到托盘或全屏遮挡冻结期间跳过窗口级几何/拓扑轮询（恢复时立即校准）。
    if (! mainWindowHiddenInTray_ && ! powerFrozenNow)
        updateUiScaleForCurrentDisplay();

#if JUCE_WINDOWS
    // v2.8.5：启动恢复 stick 会话（等窗口上屏、peer 就绪后再注册 AppBar）；
    //   若本次按普通窗口启动，顺带检查并恢复上次崩溃/强杀残留的 Stick 桌面图标快照日志。
    if (! mainWindowHiddenInTray_ && pendingStickRestore && isShowing() && getPeer() != nullptr)
        restoreSavedStickSession();
    else if (! pendingStickRestore && ! stickStartupJournalChecked_ && ! isPluginHost && getPeer() != nullptr)
        ensureStickStartupJournalChecked (/*willDockNow=*/false);

    // stick 驻留态：窗口高度被改动 / 窗口被挪走时，重新对齐 AppBar 占位。
    if (! powerFrozenNow && stickActive && ! stickSuspendedForTray_ && ! stickSuspendedForWallpaper_
        && ! mainWindowHiddenInTray_ && ! wallpaperModeActive_)
        updateStickDockGeometry();

    // 显示器拓扑兜底：窗口跑出所有显示器 / 伪全屏目标工作区变了（拔投影仪、切任务栏自动隐藏等）。
    if (! powerFrozenNow && ! mainWindowHiddenInTray_ && ! wallpaperModeActive_)
        ensureWindowOnScreen();

    // 独立浮窗同样做伪全屏同步与防真全屏 FSO 兜底（主窗收起在托盘期间浮窗仍独立运行）。
    if (! powerFrozenNow)
    {
        for (auto& wnd : floatingWindows_)
            if (wnd != nullptr)
                wnd->ensureWindowOnScreenWin();
    }
#endif

    // 10Hz 拉取宿主自动化参数 → 应用到 Milkdrop 渲染（仅插件宿主形态）。
    if (isPluginHost)
    {
        pullMilkdropAutomationParams();

        // 预设索引持久化：渲染索引变化时回写 md_preset_index。
        //   · 预设切换由 GL 线程异步消费并更新渲染索引，UI 线程无法在点击时立即
        //     拿到新索引，故在此轮询检测变化后 push；
        //   · 不在 pull 里做反向跳转，避免与"UI 切换后回写参数"产生双向竞争。
        {
            const int currentIdx = GetMilkdropCurrentPresetIndex();
            if (currentIdx >= 0 && currentIdx != lastSyncedPresetIndex_)
            {
                lastSyncedPresetIndex_ = currentIdx;
                pushMilkdropAutomationParams();
            }
        }
    }

#ifdef Y2KMETER_MILKDROP_ONLY
    // 同步右下角 resize 斜线（ResizableCornerComponent）的可见性，使其跟随
    // Milkdrop 顶部 overlay 控制栏的显隐：控制栏自动隐藏时斜线一起隐藏，
    // hover 重新显示时斜线恢复。（用轮询兜底，覆盖 editorResized 对可见性的重置）
    if (resizableCorner != nullptr)
    {
        bool milkdropFocused = false;
        for (int i = 0; i < workspace->getNumModules(); ++i)
            if (auto* md = dynamic_cast<MilkdropModule*> (workspace->getModule (i)))
            { milkdropFocused = md->isFocused(); break; }
        resizableCorner->setVisible (milkdropFocused);
    }
#endif

    // v3.7：四赛道新手引导进度轮询与聚光灯动态追踪
    if (! isPluginHost)
        checkOnboardingProgress();

    // 仅当存在 VirtuPet 模块（停靠态或独立浮窗脱离态）时，才保活/计算对应的音频信号（L4-06）。
    // 使用内联栈容量 Array + ModuleType 预过滤，彻底消除 10Hz 堆分配与全模块 dynamic_cast RTTI 扫描。
    const int n = workspace->getNumModules();
    juce::Array<VirtuPetModule*, juce::DummyCriticalSection, 4> virtuPetModules;

    for (int i = 0; i < n; ++i)
    {
        auto* m = workspace->getModule (i);
        if (m != nullptr && m->getModuleType() == ModuleType::virtuPet)
            if (auto* virtuPet = dynamic_cast<VirtuPetModule*> (m))
                virtuPetModules.add (virtuPet);
    }

    for (auto& wnd : floatingWindows_)
    {
        if (wnd != nullptr)
            if (auto* m = wnd->getHostedModule(); m != nullptr && m->getModuleType() == ModuleType::virtuPet)
                if (auto* virtuPet = dynamic_cast<VirtuPetModule*> (m))
                    virtuPetModules.addIfNotAlreadyThere (virtuPet);
    }

    const bool hasVirtuPet = ! virtuPetModules.isEmpty();
    if (hasVirtuPet != virtuPetSignalRetained)
    {
        if (hasVirtuPet)
        {
            processor.getAnalyserHub().retain (AnalyserHub::Kind::Loudness);
            processor.getAnalyserHub().retain (AnalyserHub::Kind::Spectrum);
            processor.getAnalyserHub().retain (AnalyserHub::Kind::Phase);
            if (! isPluginHost && ! PinkXP::RememberedFolder::detail::isTestModeActive() && virtuPetMediaSub_ == nullptr)
                virtuPetMediaSub_ = std::make_unique<y2k::media::SystemMediaService::Subscription>();
        }
        else
        {
            processor.getAnalyserHub().release (AnalyserHub::Kind::Loudness);
            processor.getAnalyserHub().release (AnalyserHub::Kind::Spectrum);
            processor.getAnalyserHub().release (AnalyserHub::Kind::Phase);
            virtuPetMediaSub_.reset();
        }

        virtuPetSignalRetained = hasVirtuPet;
    }

    VirtuPetModule::AudioTelemetry petTelemetry;
    if (hasVirtuPet)
    {
        if (auto frame = processor.getAnalyserHub().getLatestFrame())
        {
            if (frame->has (AnalyserHub::Kind::Loudness))
            {
                const float rmsL = juce::Decibels::decibelsToGain (frame->loudness.rmsL, -144.0f);
                const float rmsR = juce::Decibels::decibelsToGain (frame->loudness.rmsR, -144.0f);
                petTelemetry.rmsLevel01 = juce::jlimit (0.0f, 1.0f, juce::jmax (rmsL, rmsR));
                petTelemetry.truePeakDb = juce::jmax (frame->loudness.truePeakL, frame->loudness.truePeakR);
                const float sumLR = rmsL + rmsR;
                if (sumLR > 1.0e-5f)
                    petTelemetry.stereoBalance = juce::jlimit (-1.0f, 1.0f, (rmsR - rmsL) / sumLR);
            }
            else if (frame->has (AnalyserHub::Kind::Dynamics))
            {
                const float rmsDb = juce::jmax (frame->dynamics.rmsL, frame->dynamics.rmsR);
                petTelemetry.rmsLevel01 = juce::jlimit (0.0f, 1.0f, juce::Decibels::decibelsToGain (rmsDb, -144.0f));
                petTelemetry.truePeakDb = juce::jmax (frame->dynamics.peakL, frame->dynamics.peakR);
            }

            if (frame->has (AnalyserHub::Kind::Spectrum))
            {
                auto bandEnergy = [&] (int i0, int i1) -> float
                {
                    float sum = 0.0f;
                    float pk  = 0.0f;
                    const int lo = juce::jlimit (0, AnalyserHub::spectrumBins - 1, i0);
                    const int hi = juce::jlimit (lo, AnalyserHub::spectrumBins - 1, i1);
                    for (int bi = lo; bi <= hi; ++bi)
                    {
                        const float v = juce::jlimit (0.0f, 1.0f, frame->spectrumData[(size_t) bi]);
                        sum += v;
                        if (v > pk) pk = v;
                    }
                    const float avg = sum / (float) juce::jmax (1, hi - lo + 1);
                    return juce::jlimit (0.0f, 1.0f, pk * 0.55f + avg * 0.45f);
                };
                // AnalyserHub 160-bin 频谱采用 skew = pow(norm, 2.3) 幂律映射（nyq≈24kHz）：
                //   · bins 10..15 ≈ 47–94 Hz   真底鼓/超低频（严格低于人声基频 110–300 Hz，防看视频说话误触发！）
                //   · bins 20..64 ≈ 200–3000 Hz 人声/旋律中频
                //   · bins 75..118 ≈ 4.3k–12k Hz 军鼓脆响/踩镲高频
                petTelemetry.bassEnergy01 = bandEnergy (10, 15);
                petTelemetry.midEnergy01  = bandEnergy (20, 64);
                petTelemetry.highEnergy01 = bandEnergy (75, 118);
                petTelemetry.hasSpectrum  = true;
            }

            if (frame->has (AnalyserHub::Kind::Phase))
            {
                petTelemetry.phaseCorr     = frame->phase.correlation;
                petTelemetry.stereoBalance = frame->phase.balance;
                petTelemetry.hasPhase      = true;
            }

            if (frame->has (AnalyserHub::Kind::MusicAnalysis) && frame->musicAnalysis.bpmValid
                && frame->musicAnalysis.bpm >= 45.0f && frame->musicAnalysis.bpm <= 240.0f)
            {
                petTelemetry.bpm = frame->musicAnalysis.bpm;
            }
            else
            {
                const double hostBpm = processor.getHostPlayheadSnapshot().bpm;
                if (hostBpm >= 45.0 && hostBpm <= 240.0)
                    petTelemetry.bpm = (float) hostBpm;
            }
        }
    }

    if (! powerFrozenNow)
    {
        const float cpu01 = (float) processor.getCpuLoad();
        if (! mainWindowHiddenInTray_)
        {
            for (int i = 0; i < n; ++i)
                if (auto* m = workspace->getModule (i))
                    m->setCpuLoad (cpu01);
        }
        for (auto& wnd : floatingWindows_)
            if (wnd != nullptr)
                if (auto* m = wnd->getHostedModule())
                    m->setCpuLoad (cpu01);
    }

    for (auto* virtuPet : virtuPetModules)
        virtuPet->setAudioTelemetry (petTelemetry);

    // #1 VirtuPet SMTC / Winamp 曲目切歌吐槽与单曲循环检测（约 2Hz 零开销节流）
    if (hasVirtuPet && ! isPluginHost)
    {
        virtuPetMediaPollAccumSec_ += (1.0 / 60.0);
        if (virtuPetMediaPollAccumSec_ >= 0.50)
        {
            virtuPetMediaPollAccumSec_ = 0.0;
            juce::String trackTitle, trackArtist;
            bool isPlaying = false;
            bool trackRestarted = false;

            for (auto& wnd : floatingWindows_)
            {
                if (wnd == nullptr) continue;
                if (auto* wa = dynamic_cast<WinampModule*> (wnd->getHostedModule()))
                {
                    if (wa->tryGetPlayingLocalTrackForPet (trackTitle, trackArtist))
                    {
                        isPlaying = true;
                        break;
                    }
                }
            }

            if (! isPlaying && virtuPetMediaSub_ != nullptr)
            {
                const auto snap = y2k::media::SystemMediaService::getInstance().getSnapshot();
                if (snap.active && snap.playing && snap.title.isNotEmpty())
                {
                    trackTitle  = snap.title;
                    trackArtist = snap.artist;
                    isPlaying   = true;
                    const auto keyNow = (trackTitle + "|" + trackArtist).trim();
                    const double posNow = y2k::media::computeInterpolatedPositionSec (snap, juce::Time::getMillisecondCounterHiRes() * 0.001);
                    if (keyNow == virtuPetLastTrackKey_ && virtuPetLastTrackPlaying_
                        && virtuPetLastTrackPosSec_ > 25.0 && posNow < 6.0)
                    {
                        trackRestarted = true;
                    }
                    virtuPetLastTrackKey_     = keyNow;
                    virtuPetLastTrackPosSec_  = posNow;
                    virtuPetLastTrackPlaying_ = true;
                }
                else
                {
                    virtuPetLastTrackPlaying_ = false;
                }
            }

            if (isPlaying && trackTitle.isNotEmpty())
            {
                for (auto* virtuPet : virtuPetModules)
                    virtuPet->setNowPlayingTrack (trackTitle, trackArtist, true, trackRestarted);
            }
        }
    }

    // FPS 统计：每秒更新一次显示（使用高精度时戳防止 wall-clock 跨日问题）
    updateFrameClockWatchdog();

    const double nowMs   = juce::Time::getMillisecondCounterHiRes();
    const double deltaMs = nowMs - lastFpsTimeMs;
    if (deltaMs >= 1000.0)
    {
        const juce::int64 cur = frameCounter.load (std::memory_order_relaxed);
        const juce::int64 diff = cur - lastFrameCounterSample;
        const float dispatchFps = (float) (diff * 1000.0 / deltaMs);

        // v2.9：以 GL 线程真实出帧数为准。GL 跟不上时多次 repaint 会被合并，
        //   分发数仍是 120 但屏幕实际帧更少 —— 旧逻辑只看分发数，会把掉帧"藏"起来。
        //   v2.9.7：去掉 min()。mac 上 Editor GL 启用后，GL 线程持锁会吞掉消息
        //   线程的 vblank 回调（分发掉帧），但 GL 侧仍持续真实出帧；此时
        //   min(dispatch, gl) 会取到被低估的分发数，导致"显示帧率 < 实际帧率"。
        //   每次 renderOpenGL = 一次真实屏幕出帧提交，因此 GL attached 时直接以
        //   glFps 为准（GL 跟不上时 glFps 本身就是真实低值，无需再与分发数取小）。
        const juce::int64 glCur  = glFrameCounter.load (std::memory_order_relaxed);
        const juce::int64 glDiff = glCur - lastGlFrameCounterSample;
        lastGlFrameCounterSample = glCur;

        float fps = dispatchFps;
        if (glDiff > 0 && openGLContext.isAttached())
            fps = (float) (glDiff * 1000.0 / deltaMs);

        float displayedFps;
        if (userRequestedFpsLimit == 0)
            displayedFps = fps;  // 无限模式直接显示实际帧率
        else if (userRequestedFpsLimit == 30 && fps >= 28.0f)
            displayedFps = 30.0f;
        else if (userRequestedFpsLimit == 60 && fps >= 58.0f)
            displayedFps = 60.0f;
        else if (userRequestedFpsLimit == 120 && fps >= 116.0f)
            displayedFps = 120.0f;
        else
            displayedFps = juce::jmin ((float) userRequestedFpsLimit, fps);

        workspace->setMeasuredFps (displayedFps);
        applyAdaptiveFrameRate (fps);

        // 成就心跳：#2 长跑选手（累计运行 10h）。
        //   · 用真实 dt 而不是固定 1.0，掉帧 / 系统睡眠时不会虚增时长；
        //   · 非 Steam 版 / 插件宿主内 ach 未 attach → 立即返回，零开销。
        y2k::ach::sessionTick (deltaMs * 0.001);

        lastFrameCounterSample = cur;
        lastFpsTimeMs          = nowMs;
    }
}

// ==========================================================
// applyAdaptiveFrameRate —— 保持 FrameDispatcher 与用户设定上限一致
//   · 采用"封顶"语义：未触及上限前不做干预，触及上限时 FrameDispatcher 即起限制作用。
//   · 插件与 Standalone 统一逻辑，不再区分宿主模式。
// ==========================================================
void Y2KmeterAudioProcessorEditor::applyAdaptiveFrameRate (float /*measuredFps*/)
{
    auto& hub = processor.getAnalyserHub();

    if (powerThrottleMode_ == y2k::standalone::PowerThrottleMode::frozen)
    {
        hub.stopFrameDispatcher();
        if (framePacingFallback != nullptr && framePacingFallback->isTimerRunning())
            framePacingFallback->stopTimer();
        activeFallbackTimerMs_ = 0;
        return;
    }

    const int effCap   = effectiveRequestedFpsLimit();
    const int targetHz = (effCap == 0) ? 120 : effCap;

    if (activeDispatchHz != targetHz || hub.getFrameDispatcherHz() != targetHz)
    {
        activeDispatchHz = targetHz;
        hub.startFrameDispatcher (activeDispatchHz);
    }

    // v2.9.1：FPS 上限变化后同步兜底 Timer 的周期
    updateFramePacingFallbackTimer();
}

// ==========================================================
// v2.9.1 vblank 对齐帧时钟（credit 累加节流 + 兜底 Timer）
//
// 设计原则（v2.9.1 修正 v2.9 的两处问题）：
//   · v2.9 把分发完全押在 vblank 回调上。但 JUCE Windows VBlankThread 通过
//     AsyncUpdater 派发事件，消息线程没处理完上一个回调时新事件被直接丢弃
//     （flagPaintPending 合并）；GL 渲染线程又持锁执行 renderOpenGL +
//     swapBuffers（等 vsync）周期性阻塞消息线程 → 负反馈循环，分发频率
//     断崖式掉到吞吐平衡点（实测 ~30fps）。
//   · v2.9.1 改为"vblank 时间信用"模型：
//       每个 vblank 事件把"距上一个事件的真实时间"累加进 credit；
//       credit ≥ 目标间隔时消费一个间隔并分发。分数倍率（如 144Hz 显示器
//       限 120fps = 6/5 分频）由 credit 余量自动实现，且错过若干 vblank 后
//       下一次回调一定追帧（credit 已超额）。
//       同时启动兜底 Timer：vblank 被吞期间按墙钟维持分发频率 ≥ 上限，
//       两个入口共用 lastDispatchWallMs 去重（vblank 正常时兜底不触发）。
//   · 无上限模式（userRequestedFpsLimit==0）每个 vblank 都分发 = 跟随刷新率。
// ==========================================================
void Y2KmeterAudioProcessorEditor::syncExternalFramePacing (bool active)
{
#if ! JUCE_MAC
    openGLContext.setExternalFramePacing (active);
    for (auto& wnd : floatingWindows_)
        if (wnd != nullptr)
            wnd->setExternalFramePacing (active);
#else
    juce::ignoreUnused (active);
#endif
    if (onExternalVBlankPacingChanged)
        onExternalVBlankPacingChanged (active);
}

int Y2KmeterAudioProcessorEditor::effectiveRequestedFpsLimit() const noexcept
{
    if (powerThrottleMode_ == y2k::standalone::PowerThrottleMode::frozen)
        return 1; // VBlank/Fallback/FrameDispatcher 均由 frozen 显式短路；切勿返回 0（0 表示无上限）
    if (powerThrottleMode_ == y2k::standalone::PowerThrottleMode::silenceEco)
        return (userRequestedFpsLimit > 0) ? juce::jmin (userRequestedFpsLimit, powerEcoFps_) : powerEcoFps_;
    return userRequestedFpsLimit;
}

void Y2KmeterAudioProcessorEditor::syncToyExpectedFps()
{
    if (toyDirector == nullptr)
        return;

    const double target = vblankPacer_.effectiveTargetHz (effectiveRequestedFpsLimit());
    if (std::abs (target - lastSyncedExpectedFps_) > 0.25)
    {
        lastSyncedExpectedFps_ = target;
        toyDirector->setExpectedFps (target);
    }
}

void Y2KmeterAudioProcessorEditor::flushResizeOnlyRepaints()
{
    if (openGLContext.isAttached())
        openGLContext.flushPacedRepaint();
    for (auto& wnd : floatingWindows_)
        if (wnd != nullptr)
            wnd->flushPacedRepaint();
}

void Y2KmeterAudioProcessorEditor::onDisplayVBlank (double timestampSec)
{
    if (mainWindowHiddenInTray_
        || powerThrottleMode_ == y2k::standalone::PowerThrottleMode::frozen)
        return;

    // Windows 边界拖拽合帧：在每个 VBlank 起点一次性提交最新窗口几何，
    // 让 SetWindowPos / resized / 自适应模块布局与本帧 GL 渲染 1:1 同步。
    const bool flushedResize = (onBeforeVBlankFlushResize ? onBeforeVBlankFlushResize() : false);

    const double nowWallMs = juce::Time::getMillisecondCounterHiRes();
    vblankLastWallMs = nowWallMs;

    // 首个 vblank（或看门狗回退后 vblank 恢复）：接管帧时钟并立即出一帧
    if (! processor.getAnalyserHub().isUsingExternalFrameClock())
    {
        processor.getAnalyserHub().setExternalFrameClock (true);
        syncExternalFramePacing (true);
        vblankPacer_.reset (false);
        vblankLastSec = timestampSec;
        syncToyExpectedFps();
        updateFramePacingFallbackTimer();
        if (vblankPacer_.shouldDispatchOnVBlank (effectiveRequestedFpsLimit(), 0.0, nowWallMs))
            performFrameDispatch (true, timestampSec, nowWallMs);
        else if (flushedResize || PinkXP::isInteractiveWindowResizeActive())
            flushResizeOnlyRepaints();
        return;
    }

    const bool dispatched = tryDispatchFromVBlank (nowWallMs, timestampSec);
    // 拖拽窗口边界期间即使处于静音节能（15FPS）或 30/60FPS 限帧，也在每个显示器 VBlank 立刻刷新 GL，
    // 让窗口尺寸跟随显示器原生 60/120/144/240Hz 丝滑重绘，同时音频分析保持原节能节拍。
    if (! dispatched && (flushedResize || PinkXP::isInteractiveWindowResizeActive()))
        flushResizeOnlyRepaints();
}

void Y2KmeterAudioProcessorEditor::performFrameDispatch (bool fromVBlank, double vblankSec, double nowWallMs)
{
    const double dispatchSec = vblankPacer_.nextMonotonicTimeSec (fromVBlank, vblankSec, nowWallMs);
    if (wallpaperModeActive_)
    {
        tickWallpaperSilenceFade (nowWallMs * 0.001);
        const auto wpOpts = PinkXP::getWallpaperOptions();
        if (getEffectiveWallpaperMeterAlpha() <= 0.001f && ! wpOpts.audioReactivePulse)
        {
            if (wallpaperSilentZeroFpsSettled_)
                return;
            wallpaperSilentZeroFpsSettled_ = true;
        }
        else
        {
            wallpaperSilentZeroFpsSettled_ = false;
        }
    }
    else
    {
        wallpaperSilentZeroFpsSettled_ = false;
    }
    processor.getAnalyserHub().dispatchFrameNow (dispatchSec);

    // Win/非 macOS（JUCE 补丁 0010）：将本帧分发期间各模块与 ToyBox 产生的 repaint /
    //   RequestGlFrame 合并为一次统一唤醒，保持 1:1 VBlank 节奏并消除中途争锁。
    flushResizeOnlyRepaints();
}

bool Y2KmeterAudioProcessorEditor::tryDispatchFromVBlank (double nowWallMs, double timestampSec)
{
    double dtMs = 0.0;
    if (vblankLastSec > 0.0)
        dtMs = (timestampSec - vblankLastSec) * 1000.0;
    vblankLastSec = timestampSec;

    const bool shouldDispatch =
        vblankPacer_.shouldDispatchOnVBlank (effectiveRequestedFpsLimit(), dtMs, nowWallMs);

    // 显示器刷新率首次锁定或跨屏切换后，同步期望帧率与兜底 Timer 周期
    syncToyExpectedFps();
    updateFramePacingFallbackTimer();

    if (shouldDispatch)
    {
        performFrameDispatch (true, timestampSec, nowWallMs);
        return true;
    }
    return false;
}

void Y2KmeterAudioProcessorEditor::tryDispatchFromFallbackTimer (double nowWallMs)
{
    if (mainWindowHiddenInTray_
        || powerThrottleMode_ == y2k::standalone::PowerThrottleMode::frozen)
        return;

    if (vblankPacer_.shouldDispatchOnFallback (effectiveRequestedFpsLimit(), nowWallMs))
        performFrameDispatch (false, 0.0, nowWallMs);
}

void Y2KmeterAudioProcessorEditor::updateFramePacingFallbackTimer()
{
    if (framePacingFallback == nullptr)
        return;

    if (processor.getAnalyserHub().isUsingExternalFrameClock())
    {
        // 所有模式（含无上限 userRequestedFpsLimit==0）均挂兜底 Timer；
        //   仅当推荐周期改变时才重启定时器，避免每次 VBlank 重置倒计时。
        const int intervalMs = vblankPacer_.recommendedFallbackTimerMs (effectiveRequestedFpsLimit());
        if (intervalMs != activeFallbackTimerMs_ || ! framePacingFallback->isTimerRunning())
        {
            activeFallbackTimerMs_ = intervalMs;
            framePacingFallback->startTimer (intervalMs);
        }
    }
    else
    {
        if (framePacingFallback->isTimerRunning())
            framePacingFallback->stopTimer();
        activeFallbackTimerMs_ = 0;
    }
}

void Y2KmeterAudioProcessorEditor::updateFrameClockWatchdog()
{
    auto& hub = processor.getAnalyserHub();
    if (! hub.isUsingExternalFrameClock())
        return;

    // 250ms 内没有 vblank：显示器休眠 / 远程桌面 / 窗口被最小化到无输出 —— 交回内部 Timer
    if (juce::Time::getMillisecondCounterHiRes() - vblankLastWallMs > 250.0)
    {
        hub.setExternalFrameClock (false);
        // 立即关闭外部合并并 flush 任意挂起的重绘，避免 fallback timer 刚刚刷新过
        //   lastExternalPaceMs 导致切回内部 Timer 后 ~100ms 内的重绘被暂存丢失。
        syncExternalFramePacing (false);
        vblankPacer_.reset (false);
        vblankLastSec = 0.0;
        syncToyExpectedFps();
        updateFramePacingFallbackTimer();
    }
}

// ================================================================
// OpenGLRenderer — projectM 在 Editor GL 上下文中渲染
// ================================================================

namespace {
  constexpr int kMilkdropTargetFps        = 60;

  // MilkDrop 画质阶梯（GL 线程使用）。
  //   网格尺寸是 projectM 单帧 CPU 成本的主因：per_pixel_* 公式由解释器逐顶点执行，
  //   128x80 = 10240 次/帧，重预设直接吃掉 50ms+；降到 32x20（projectM 默认）≈1/16。
  //   只有在网格已经降到 24x16 仍然慢时，才继续降 FBO 分辨率（像素成本）。
  struct MilkdropQualityStep { int meshW, meshH, fboScale; };
  constexpr MilkdropQualityStep kMilkdropQualityLadder[] = {
      { 128, 80, 1 },   // 0：默认，最清晰
      {  64, 40, 1 },   // 1
      {  32, 20, 1 },   // 2：与 milkdrop / projectM 默认网格一致
      {  24, 16, 1 },   // 3
      {  24, 16, 2 },   // 4：极端弱机才用
      {  24, 16, 4 },   // 5
  };
  constexpr int kMilkdropQualityLevels =
      (int) (sizeof (kMilkdropQualityLadder) / sizeof (kMilkdropQualityLadder[0]));
  constexpr double kMilkdropPresetDuration = 20.0;
  constexpr double kMilkdropSoftCut        = 1.0;
  // 进程内 projectM handle 计数（libprojectM Windows/GLEW 全局指针表限制）
  std::atomic<int> gEditorProjectMInstances{0};

  // ----------------------------------------------------------------
  // Milkdrop 现场诊断（v3.0.5 诊断包）
  //   目的：一份用户日志就能判定"纯黑"卡在哪一环 ——
  //     ① projectM 手里没有有效预设（LoadMilkdropPresetInternal 早退）
  //     ② 渲染被 60fps 节流/预渲染复用跳过，离屏 FBO 里一直是分配时的空内容
  //     ③ 渲染了但 FBO→FBO 的 glBlitFramebuffer 被驱动丢弃（0x502）
  //     ④ 内容与 FBO 都正常，则问题在"搬到屏幕"那一步（矩形/GL 状态/组件层覆盖）
  //   约束：只在 GL 线程访问（匿名命名空间、无锁）；只在诊断开启时写入，
  //         关闭时每个埋点只剩一次 relaxed 原子读（Y2K_DIAG 宏内部）。
  //         glReadPixels 这类会同步等 GPU 的采样额外用 Y2K_ENABLE_LOGGING 做
  //         编译期隔离 —— 正式 Release 包里连代码都不存在。
  // ----------------------------------------------------------------
  struct MilkdropDiagState
  {
      double lastReportMs = 0.0;
      double lastProbeMs  = 0.0;
      int    rendered = 0, skipped = 0, blitErr = 0;        // 离屏渲染阶段
      int    screenBlit = 0, screenBlitErr = 0;             // blit 到后缓冲阶段
      int    allocCount = 0;                                // FBO 分配/重分配次数
      int    reportRendered = 0, reportSkipped = 0;         // 上次统计窗口的基线
      int    reportBlitErr = 0, reportScreenBlit = 0, reportScreenBlitErr = 0;
      juce::Rectangle<int> lastScreenRect;
      unsigned int lastScreenSrcFbo = 0xFFFFFFFFu;
      juce::String lastProbe = "(none)";
      int    lastFboW = 0, lastFboH = 0;
      bool   lastTintActive = false;
      bool   lastUseFboApi  = false;
  };
  MilkdropDiagState gMdDiag;

  // 亮度采样：从 FBO 采 3x3 个 4x4 小块（共 144 像素）。
  //   · 诊断用：把结果拼成字符串进日志；
  //   · 自愈用：maxLuma == 0 即"整块全黑"，用来判定"是不是该自救了"。
  //   glReadPixels 会同步等 GPU，调用方必须限流（渲染路径里 1Hz、诊断 2s）。
  //   这个函数**不**做诊断开关隔离 —— 黑帧自愈在正式包里也要靠它。
  struct MilkdropLumaSample
  {
      int maxLuma  = -1;
      int nonBlack = 0;
      int total    = 0;
      bool valid   = false;
  };

  MilkdropLumaSample MilkdropSampleLuma (unsigned int fbo, int w, int h)
  {
      using namespace juce::gl;

      MilkdropLumaSample out;
      if (fbo == 0 || w <= 0 || h <= 0)
          return out;

      constexpr int kPatch = 4;
      static constexpr double kPos[] = { 0.5, 0.2, 0.8 };

      unsigned char buf[kPatch * kPatch * 4];

      GLint prevRead = 0;
      glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &prevRead);
      glBindFramebuffer (GL_READ_FRAMEBUFFER, fbo);

      out.maxLuma = 0;
      for (double py : kPos)
      {
          for (double px : kPos)
          {
              const int x = juce::jlimit (0, juce::jmax (0, w - kPatch), (int) (px * (double) w));
              const int y = juce::jlimit (0, juce::jmax (0, h - kPatch), (int) (py * (double) h));
              glReadPixels (x, y, kPatch, kPatch, GL_RGBA, GL_UNSIGNED_BYTE, buf);

              for (int i = 0; i < kPatch * kPatch; ++i)
              {
                  const int luma = (buf[i * 4 + 0] * 299
                                    + buf[i * 4 + 1] * 587
                                    + buf[i * 4 + 2] * 114) / 1000;
                  out.maxLuma = juce::jmax (out.maxLuma, luma);
                  if (luma > 2)
                      ++out.nonBlack;
                  ++out.total;
              }
          }
      }

      glBindFramebuffer (GL_READ_FRAMEBUFFER,
                         (unsigned int) juce::jmax (0, (int) prevRead));
      for (int errIter = 0; errIter < 64 && glGetError() != GL_NO_ERROR; ++errIter) {}   // 采样自身的错误不要污染帧级检查

      out.valid = true;
      return out;
  }

  // 诊断字符串（Release + Y2K_DIAG_LOG_DEFAULT 的 DiagRel 包也要有 —— 上一版只按
  //   Y2K_ENABLE_LOGGING 隔离，导致那个包里 lumaMax 一直是 "(none)"，白丢一轮证据）。
#if defined (Y2K_ENABLE_LOGGING) || (defined (Y2K_DIAG_LOG_DEFAULT) && Y2K_DIAG_LOG_DEFAULT)
  juce::String MilkdropProbeFbo (unsigned int fbo, int w, int h)
  {
      const auto s = MilkdropSampleLuma (fbo, w, h);
      if (! s.valid)
          return "probe=skip(no fbo)";

      return "lumaMax=" + juce::String (s.maxLuma)
           + " nonBlack=" + juce::String (s.nonBlack) + "/" + juce::String (s.total);
  }
#endif
}  // namespace

juce::File Y2KmeterAudioProcessorEditor::FindMilkdropAssetsDir(
    const juce::String& subdir) {
  // 判空规则（与 MilkdropModule.cpp 内的 isValidAssetsDir 保持一致）：
  //   · milkdrop_presets: 至少存在 1 个 .milk 文件
  //   · milkdrop_textures: 至少存在 1 个子文件
  // 保证旧版本残留的空 AppData 目录不会屏蔽 bundle 内合法资源。
  auto isValidAssetsDir = [&](const juce::File& d) -> bool {
    if (!d.exists() || !d.isDirectory()) return false;
    if (subdir == "milkdrop_presets") {
      return d.findChildFiles(juce::File::findFiles, false, "*.milk").size() > 0;
    }
    return d.getNumberOfChildFiles(juce::File::findFiles) > 0;
  };

  // v2.3.1: 预设/纹理集中存放在用户数据目录（Windows: %APPDATA%\Y2Kmeter\；
  //   macOS: ~/Library/Application Support/Y2Kmeter/），Standalone 和 VST3/AU 共享同一份。
  //   AppData 路径在所有搜索策略中拥有最高优先级；必须"有效"（有 .milk / 子文件）才采纳，
  //   否则继续 fallback 到旧路径 / bundle，避免空目录屏蔽资源。
  auto appDataRoot = juce::File::getSpecialLocation (
      juce::File::userApplicationDataDirectory);
 #if JUCE_MAC
  const juce::File legacyAppDataDir = appDataRoot
      .getChildFile ("Y2Kmeter")
      .getChildFile (subdir);
  appDataRoot = appDataRoot.getChildFile ("Application Support");
 #endif
  juce::File appDataDir = appDataRoot
      .getChildFile ("Y2Kmeter")
      .getChildFile (subdir);
  if (isValidAssetsDir (appDataDir))
    return appDataDir;

 #if JUCE_MAC
  // 兼容旧版 macOS（曾落在 ~/Library/Y2Kmeter/<subdir>）：若新目录尚空且旧目录有效，
  //   同卷 O(1) 迁移至 ~/Library/Application Support/Y2Kmeter/<subdir>，失败则直接回退读旧目录。
  if (isValidAssetsDir (legacyAppDataDir))
  {
    if (! appDataDir.exists())
    {
      appDataDir.getParentDirectory().createDirectory();
      if (legacyAppDataDir.moveFileTo (appDataDir) && isValidAssetsDir (appDataDir))
        return appDataDir;
    }
    return legacyAppDataDir;
  }
 #endif

  const juce::String zipFileName = (subdir == "milkdrop_presets")
                                       ? juce::String ("milkdrop_presets.zip")
                                       : ((subdir == "milkdrop_textures")
                                              ? juce::String ("milkdrop_textures.zip")
                                              : juce::String());

  auto seedZipToAppDataIfNeeded = [&](const juce::File& zipFile) -> juce::File {
    static std::mutex sMilkdropEditorSeedMutex;
    std::lock_guard<std::mutex> lk (sMilkdropEditorSeedMutex);
    if (isValidAssetsDir (appDataDir))
      return appDataDir;
    auto parent = appDataDir.getParentDirectory();
    if (!parent.exists())
      parent.createDirectory();
    if (!appDataDir.exists())
      appDataDir.createDirectory();
    juce::ZipFile zf (zipFile);
    if (zf.uncompressTo (appDataDir, true).wasOk() && isValidAssetsDir (appDataDir))
      return appDataDir;
    // Handle archives packaged with a single top-level <subdir>/ directory
    const juce::File nestedDir = appDataDir.getChildFile (subdir);
    if (isValidAssetsDir (nestedDir))
      return nestedDir;
    return appDataDir;
  };

 #if defined (__APPLE__)
  // macOS Seed 机制（v2.4+）：Standalone / 插件 bundle 内的 milkdrop_presets 或 milkdrop_textures
  // 首次被查找命中时同步复制到 AppData，让 VST3/AU 与 Standalone 共享同一份 AppData 资源。
  auto seedToAppDataIfNeeded = [&](const juce::File& srcDir) -> juce::File {
    if (!isValidAssetsDir(srcDir))
      return srcDir;
    if (subdir != "milkdrop_presets" && subdir != "milkdrop_textures")
      return srcDir;
    auto parent = appDataDir.getParentDirectory();
    if (!parent.exists())
      parent.createDirectory();
    if (srcDir.copyDirectoryTo(appDataDir) && isValidAssetsDir(appDataDir))
      return appDataDir;
    return srcDir;
  };

  // macOS bundle 内置路径（优先级高于向上遍历）：
  //   可执行文件位于 Y2Kmeter.app/Contents/MacOS/Y2Kmeter，
  //   资源打包在    Y2Kmeter.app/Contents/Resources/assets/<subdir>
  //   currentExecutableFile → .../Contents/MacOS/Y2Kmeter
  //   getParentDirectory()  → .../Contents/MacOS/
  //   getParentDirectory()  → .../Contents/
  {
    auto contentsDir = juce::File::getSpecialLocation(
        juce::File::currentExecutableFile)
        .getParentDirectory()   // MacOS/
        .getParentDirectory();  // Contents/
    auto bundleCandidate = contentsDir
        .getChildFile("Resources")
        .getChildFile("assets")
        .getChildFile(subdir);
    if (isValidAssetsDir(bundleCandidate))
      return seedToAppDataIfNeeded(bundleCandidate);
    if (zipFileName.isNotEmpty())
    {
      auto zipCandidate = contentsDir
          .getChildFile("Resources")
          .getChildFile("assets")
          .getChildFile(zipFileName);
      if (zipCandidate.existsAsFile())
      {
        auto seeded = seedZipToAppDataIfNeeded(zipCandidate);
        if (isValidAssetsDir(seeded))
          return seeded;
      }
    }
  }
  // VST3 / AU bundle 内置路径：
  //   currentApplicationFile 在插件场景下指向 .vst3/.component bundle 根，
  //   资源打包在 <bundle>/Contents/Resources/assets/<subdir>
  {
    auto appFile = juce::File::getSpecialLocation(
        juce::File::currentApplicationFile);
    auto pluginContents = appFile.getChildFile("Contents");
    if (pluginContents.isDirectory())
    {
      auto pluginCandidate = pluginContents
          .getChildFile("Resources")
          .getChildFile("assets")
          .getChildFile(subdir);
      if (isValidAssetsDir(pluginCandidate))
        return seedToAppDataIfNeeded(pluginCandidate);
      if (zipFileName.isNotEmpty())
      {
        auto pluginZip = pluginContents
            .getChildFile("Resources")
            .getChildFile("assets")
            .getChildFile(zipFileName);
        if (pluginZip.existsAsFile())
        {
          auto seeded = seedZipToAppDataIfNeeded(pluginZip);
          if (isValidAssetsDir(seeded))
            return seeded;
        }
      }
    }
  }
#endif

  juce::File exeDir = juce::File::getSpecialLocation(
      juce::File::currentExecutableFile).getParentDirectory();
  juce::Array<juce::File> candidates;
  juce::Array<juce::File> zipCandidates;
  // 从 exe 所在目录向上逐层搜索 assets/<subdir>（及 assets/<subdir>.zip 兜底），最多 8 层，
  // 覆盖 CMake build tree、IDE 输出目录、安装目录等各种布局
  juce::File cur = exeDir;
  for (int i = 0; i < 8; ++i) {
    const auto assetsDir = cur.getChildFile("assets");
    candidates.add(assetsDir.getChildFile(subdir));
    if (zipFileName.isNotEmpty())
      zipCandidates.add(assetsDir.getChildFile(zipFileName));
    cur = cur.getParentDirectory();
  }
  for (auto& f : candidates) {
    if (isValidAssetsDir(f)) return f;
  }
  for (auto& zf : zipCandidates) {
    if (zf.existsAsFile()) {
      auto seeded = seedZipToAppDataIfNeeded(zf);
      if (isValidAssetsDir(seeded))
        return seeded;
    }
  }
  return {};
}

// 收藏库（like library）目录：固定位于用户数据目录 Y2Kmeter/milkdrop_presets_like
// （macOS 为 ~/Library/Application Support/Y2Kmeter/milkdrop_presets_like），
// 与内置 milkdrop_presets 同级。该目录只由"收藏"动作创建/写入，不参与 bundle
// seed，也不会因版本更新覆盖内置预设而被清空。
static juce::File FindMilkdropLikeDir()
{
  auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
 #if JUCE_MAC
  const juce::File legacyDir = base.getChildFile ("Y2Kmeter").getChildFile ("milkdrop_presets_like");
  const juce::File newDir    = base.getChildFile ("Application Support")
                                   .getChildFile ("Y2Kmeter")
                                   .getChildFile ("milkdrop_presets_like");

  const bool newHasLikes = newDir.isDirectory()
      && newDir.findChildFiles (juce::File::findFiles, false, "*.milk").size() > 0;
  if (! newHasLikes && legacyDir.isDirectory())
  {
    const auto legacyFiles = legacyDir.findChildFiles (juce::File::findFiles, false, "*.milk");
    if (! legacyFiles.isEmpty())
    {
      if (newDir.createDirectory().wasOk())
      {
        bool anyCopied = false;
        for (const auto& f : legacyFiles)
        {
          const auto dst = newDir.getChildFile (f.getFileName());
          if (dst.existsAsFile() || f.copyFileTo (dst))
            anyCopied = true;
        }
        if (anyCopied)
          return newDir;
      }
      return legacyDir;
    }
  }
  return newDir;
 #else
  return base.getChildFile ("Y2Kmeter").getChildFile ("milkdrop_presets_like");
 #endif
}

bool Y2KmeterAudioProcessorEditor::hasEmbeddedMilkdropModule() const
{
  if (workspace != nullptr)
  {
    for (int i = 0; i < workspace->getNumModules(); ++i)
      if (auto* m = workspace->getModule (i))
        if (m->getModuleType() == ModuleType::milkdrop)
          return true;
  }
  return false;
}

bool Y2KmeterAudioProcessorEditor::isFloatingModuleGlAttachedForTest (const ModulePanel* panel) const noexcept
{
  if (panel == nullptr)
    return false;
  if (const auto* milk = dynamic_cast<const MilkdropModule*> (panel))
    return milk->isLocalFloatingGlAttachedForTest();
  for (const auto& wnd : floatingWindows_)
    if (wnd != nullptr && wnd->getHostedModule() == panel)
      return wnd->isGlAttached();
  return false;
}

bool Y2KmeterAudioProcessorEditor::isFloatingModuleSwapChainFreeForTest (const ModulePanel* panel) const noexcept
{
  if (panel == nullptr)
    return false;
  if (const auto* milk = dynamic_cast<const MilkdropModule*> (panel))
    return milk->isLocalFloatingSwapChainFreeForTest();
  for (const auto& wnd : floatingWindows_)
    if (wnd != nullptr && wnd->getHostedModule() == panel)
      return wnd->isSwapChainFreeCompositionEnabled();
  return false;
}

juce::int64 Y2KmeterAudioProcessorEditor::getFloatingModuleGlFrameCountForTest (const ModulePanel* panel) const noexcept
{
  if (panel == nullptr)
    return 0;
  for (const auto& wnd : floatingWindows_)
    if (wnd != nullptr && wnd->getHostedModule() == panel)
      return wnd->getGlFrameCount();
  return 0;
}

juce::DocumentWindow* Y2KmeterAudioProcessorEditor::getFloatingWindowForModuleForTest (const ModulePanel* panel) const noexcept
{
  if (panel == nullptr)
    return nullptr;
  for (const auto& wnd : floatingWindows_)
    if (wnd != nullptr && wnd->getHostedModule() == panel)
      return wnd.get();
  return nullptr;
}

void Y2KmeterAudioProcessorEditor::stopMilkdropPresetScanThread()
{
  std::lock_guard<std::mutex> lock (milkdrop_scan_lifecycle_mutex_);
  milkdrop_scan_cancel_.store (true, std::memory_order_release);
  milkdrop_scan_generation_.fetch_add (1, std::memory_order_acq_rel);

  if (milkdrop_scan_thread_.joinable())
    milkdrop_scan_thread_.join();
  milkdrop_scan_in_flight_.store (false, std::memory_order_release);
}

void Y2KmeterAudioProcessorEditor::startMilkdropPresetScanAsync (bool useLike, bool forceRestart)
{
  std::lock_guard<std::mutex> lock (milkdrop_scan_lifecycle_mutex_);
  if (milkdrop_scan_shutdown_.load (std::memory_order_acquire)
      || editorBeingDestructed.load (std::memory_order_acquire))
    return;

  if (! forceRestart)
  {
    // 若用户刚刚切换了目标库，丢弃持有旧 useLike 的非强制请求，避免覆盖新库状态
    if (milkdrop_use_like_library_.load (std::memory_order_acquire) != useLike)
      return;

    // 若同库列表已经扫描完成，直接早退（防止 Message/GL 并发调用把 ready 误清为 false）
    if (milkdrop_presets_ready_.load (std::memory_order_acquire))
    {
      const std::lock_guard<std::mutex> stateLock (milkdrop_state_mutex_);
      if (milkdrop_scanned_use_like_ == useLike)
        return;
    }

    if (milkdrop_scan_in_flight_.load (std::memory_order_acquire)
        && milkdrop_scan_target_like_ == useLike)
      return;
  }

  // 严格持 milkdrop_scan_lifecycle_mutex_ 回收旧线程（worker 绝不碰该锁，不会死锁），
  // 杜绝对 joinable std::thread 做并发 move-assign 触发 std::terminate()。
  milkdrop_scan_cancel_.store (true, std::memory_order_release);
  milkdrop_scan_generation_.fetch_add (1, std::memory_order_acq_rel);
  if (milkdrop_scan_thread_.joinable())
    milkdrop_scan_thread_.join();
  milkdrop_scan_in_flight_.store (false, std::memory_order_release);

  const auto presetsDir = useLike
                              ? FindMilkdropLikeDir()
                              : FindMilkdropAssetsDir ("milkdrop_presets");

  milkdrop_scan_cancel_.store (false, std::memory_order_release);
  milkdrop_presets_ready_.store (false, std::memory_order_release);
  const uint64_t gen = milkdrop_scan_generation_.fetch_add (1, std::memory_order_acq_rel) + 1;

  milkdrop_scan_target_like_ = useLike;
  milkdrop_scan_in_flight_.store (true, std::memory_order_release);
  milkdrop_scan_thread_ = std::thread ([this, presetsDir, useLike, gen]()
  {
    const double t0 = y2k::diag::isEnabled() ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    juce::StringArray newPaths;
    if (presetsDir.isDirectory())
    {
      newPaths.ensureStorageAllocated (useLike ? 128 : 10240);
      for (const auto& entry : juce::RangedDirectoryIterator (
               presetsDir, false, "*.milk", juce::File::findFiles))
      {
        if (milkdrop_scan_cancel_.load (std::memory_order_acquire)
            || milkdrop_scan_generation_.load (std::memory_order_acquire) != gen)
          break;
        newPaths.add (entry.getFile().getFullPathName());
      }
      if (! milkdrop_scan_cancel_.load (std::memory_order_acquire)
          && milkdrop_scan_generation_.load (std::memory_order_acquire) == gen)
        newPaths.sort (false);
    }

    std::vector<uint32_t> newTags;
    if (! milkdrop_scan_cancel_.load (std::memory_order_acquire)
        && milkdrop_scan_generation_.load (std::memory_order_acquire) == gen)
    {
      newTags.reserve (static_cast<size_t> (newPaths.size()));
      for (int i = 0; i < newPaths.size(); ++i)
      {
        if (milkdrop_scan_cancel_.load (std::memory_order_acquire)
            || milkdrop_scan_generation_.load (std::memory_order_acquire) != gen)
          break;
        newTags.push_back (y2k::milkdrop::resolvePresetTagsForPath (newPaths[i].toStdString()));
      }
    }

    const bool cancelled = milkdrop_scan_cancel_.load (std::memory_order_acquire)
                           || milkdrop_scan_generation_.load (std::memory_order_acquire) != gen;
    if (! cancelled)
    {
      int count = 0;
      {
        const std::lock_guard<std::mutex> stateLock (milkdrop_state_mutex_);
        milkdrop_preset_paths_.swapWith (newPaths);
        milkdrop_preset_tags_.swap (newTags);
        milkdrop_scanned_use_like_ = useLike;
        count = milkdrop_preset_paths_.size();
      }
      milkdrop_presets_ready_.store (true, std::memory_order_release);
      milkdrop_needs_reconcile_.store (true, std::memory_order_release);

      if (t0 > 0.0)
      {
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        Y2K_DIAG ("MD", juce::String ("async rescan done useLike=")
                              + (useLike ? "1" : "0")
                              + " count=" + juce::String (count)
                              + " ms=" + juce::String (ms, 1));
      }
    }

    if (milkdrop_scan_generation_.load (std::memory_order_acquire) == gen)
      milkdrop_scan_in_flight_.store (false, std::memory_order_release);
  });
}

juce::String Y2KmeterAudioProcessorEditor::findFastInitialMilkdropPresetPath (
    bool useLike, int preferredIndex) const
{
  const auto presetsDir = useLike
                              ? FindMilkdropLikeDir()
                              : FindMilkdropAssetsDir ("milkdrop_presets");
  if (! presetsDir.isDirectory())
    return {};

  // 0) 若指定了安装包内置预设文件名（例如刚热应用创意工坊预设），首帧直接精准命中 (<0.2ms)
  if (! useLike && milkdrop_has_requested_filename_.load (std::memory_order_acquire))
  {
    juce::String targetFn;
    {
      const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
      targetFn = milkdrop_requested_preset_filename_;
    }
    if (y2k::preset::isSafeMilkdropPresetFileName (targetFn))
    {
      const auto exact = presetsDir.getChildFile (targetFn);
      if (exact.existsAsFile())
        return exact.getFullPathName();
    }
  }

  // 1) 若存在已保存的预设序号（内置库按 4 位数字前缀 0001_... 命名），单步通配符命中 (<0.5ms)
  if (! useLike && preferredIndex >= 0)
  {
    const auto pattern = juce::String::formatted ("%04d_*.milk", preferredIndex + 1);
    for (const auto& entry : juce::RangedDirectoryIterator (
             presetsDir, false, pattern, juce::File::findFiles))
      return entry.getFile().getFullPathName();
  }

  // 2) 兜底：单步目录迭代取首个 .milk 文件 (<0.5ms)，不扫描剩余 9,920 个文件
  for (const auto& entry : juce::RangedDirectoryIterator (
           presetsDir, false, "*.milk", juce::File::findFiles))
    return entry.getFile().getFullPathName();

  return {};
}

void Y2KmeterAudioProcessorEditor::initMilkdropEditorResources() {
  if (milkdrop_renderer_suspended_.load (std::memory_order_acquire)
      || milkdrop_pm_handle_ != nullptr)
    return;

  const double nowMs = juce::Time::getMillisecondCounterHiRes();
  if (milkdrop_last_init_fail_ms_ > 0.0 && (nowMs - milkdrop_last_init_fail_ms_) < 500.0)
    return;

  Y2K_DIAG_SLOW ("GL", "initMilkdropEditorResources (projectM init total)", 300.0);

  auto& api = projectm_api::Api::instance();
  if (!api.isAvailable()) {
    milkdrop_last_init_fail_ms_ = nowMs;
    SetMilkdropError (api.loadError());
    return;
  }

  // 单实例防护（对称 fetch_add/fetch_sub + ProjectMApi 跨 Editor/浮窗全局引用计数，L0-02D）
  if (!api.tryAcquireSingleInstanceSlot()) {
    milkdrop_last_init_fail_ms_ = nowMs;
    SetMilkdropError ("Only 1 Milkdrop instance allowed (libprojectM limit).");
    return;
  }
  if (gEditorProjectMInstances.fetch_add (1, std::memory_order_acq_rel) != 0) {
    gEditorProjectMInstances.fetch_sub (1, std::memory_order_acq_rel);
    api.releaseSingleInstanceSlot();
    milkdrop_last_init_fail_ms_ = nowMs;
    SetMilkdropError ("Only 1 Milkdrop instance allowed (libprojectM limit).");
    return;
  }

  // GLEW init（Editor GL 上下文中，一次性）
  if (!api.initGlew()) {
    SetMilkdropError (api.loadError());
    gEditorProjectMInstances.fetch_sub (1, std::memory_order_acq_rel);
    api.releaseSingleInstanceSlot();
    milkdrop_last_init_fail_ms_ = nowMs;
    return;
  }

  milkdrop_pm_handle_ = api.create();
  Y2K_LOG(juce::String("[EditorGL] projectm_create -> ")
          + juce::String(milkdrop_pm_handle_ != nullptr ? "OK" : "NULL")
          + " hasFboAPI=" + juce::String(api.hasOpenglRenderFrameFbo() ? 1 : 0));
  if (milkdrop_pm_handle_ == nullptr) {
    SetMilkdropError ("projectm_create() returned NULL.");
    gEditorProjectMInstances.fetch_sub (1, std::memory_order_acq_rel);
    api.releaseSingleInstanceSlot();
    milkdrop_last_init_fail_ms_ = nowMs;
    return;
  }
  milkdrop_last_init_fail_ms_ = 0.0;

  // 网格按当前画质档位设置：重预设可能已经把档位降下来了，重新初始化时不能被
  //   硬编码的 128x80 顶回去（否则降档信息丢失，又会掉回 15fps）。
  const int initMeshLevel = juce::jlimit (0, kMilkdropQualityLevels - 1, milkdrop_quality_level_);
  api.setMeshSize(milkdrop_pm_handle_,
                  (size_t) kMilkdropQualityLadder[initMeshLevel].meshW,
                  (size_t) kMilkdropQualityLadder[initMeshLevel].meshH);
  api.setFps(milkdrop_pm_handle_, kMilkdropTargetFps);
  api.setPresetDuration(milkdrop_pm_handle_, kMilkdropPresetDuration);
  api.setSoftCutDuration(milkdrop_pm_handle_, kMilkdropSoftCut);
  api.setHardCutEnabled(milkdrop_pm_handle_, false);

  // 纹理搜索路径（Windows 下转换为 8.3 短路径或 CP_ACP，兼容中文/非 ASCII 用户名目录，L0-06）
  auto texDir = FindMilkdropAssetsDir("milkdrop_textures");
  if (texDir.exists()) {
    std::vector<std::string> paths{
        projectm_api::toProjectMFilesystemPath (texDir.getFullPathName().toRawUTF8())};
    api.setTextureSearchPaths(milkdrop_pm_handle_, paths);
  }

  // 快速首帧预设加载（禁止在 GL 线程首帧同步遍历/排序 9,921 个 .milk 文件）：
  //   · 若后台线程已完成同库的完整扫描 → 直接按索引加载（0ms 扫描开销）；
  //   · 否则单步 <0.5ms 命中首个/目标预设立刻渲染首帧，后台扫描完成后在
  //     renderOpenGLPreLock() 中无锁对账真实索引并消费在途切换请求。
  const bool useLike = milkdrop_use_like_library_.load (std::memory_order_acquire);
  bool fullListReadyForLib = false;
  int totalCount = 0;
  if (milkdrop_presets_ready_.load (std::memory_order_acquire))
  {
    const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
    fullListReadyForLib = (milkdrop_scanned_use_like_ == useLike);
    totalCount = milkdrop_preset_paths_.size();
  }

  if (fullListReadyForLib)
  {
    milkdrop_startup_jump_fallback_ = -1;
    int pending = milkdrop_requested_preset_jump_.exchange (-1);
    if (! useLike && milkdrop_has_requested_filename_.exchange (false, std::memory_order_acq_rel))
    {
      const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
      const auto targetFn = milkdrop_requested_preset_filename_;
      milkdrop_requested_preset_filename_.clear();
      if (targetFn.isNotEmpty())
      {
        for (int i = 0; i < milkdrop_preset_paths_.size(); ++i)
        {
          if (juce::File (milkdrop_preset_paths_[i]).getFileName().equalsIgnoreCase (targetFn))
          {
            pending = i;
            break;
          }
        }
      }
    }
    if (pending >= 0 && pending < totalCount)
      milkdrop_current_preset_ = pending;
    else
      milkdrop_current_preset_ = (totalCount > 0) ? 0 : -1;

    if (milkdrop_current_preset_ >= 0)
      LoadMilkdropPresetInternal();
    milkdrop_current_preset_ui_.store (milkdrop_current_preset_);
    milkdrop_needs_reconcile_.store (false, std::memory_order_release);
  }
  else
  {
    startMilkdropPresetScanAsync (useLike);
    // 立即消费启动阶段队列中的保存预设序号（避免后续对账时用旧 startup jump 吞掉用户期间的 Next/Prev/Random），
    // 仅在扫描期间无用户切换操作时用 milkdrop_startup_jump_fallback_ 兜底恢复精确索引。
    const int preferred = milkdrop_requested_preset_jump_.exchange (-1);
    milkdrop_startup_jump_fallback_ = preferred;
    const juce::String fastPath = findFastInitialMilkdropPresetPath (useLike, preferred);
    if (fastPath.isNotEmpty())
    {
      loadMilkdropPresetPathInternal (fastPath, preferred >= 0 ? preferred : 0, 1);
      milkdrop_current_preset_ = (preferred >= 0) ? preferred : 0;
      milkdrop_current_preset_ui_.store (milkdrop_current_preset_);
    }
    else
    {
      milkdrop_current_preset_ = -1;
      milkdrop_current_preset_ui_.store (-1);
    }
    milkdrop_needs_reconcile_.store (true, std::memory_order_release);
  }

  // 创建 projectM 独立 offscreen FBO + 纹理附件。
  juce::gl::glGenFramebuffers(1, &milkdrop_render_fbo_);
  juce::gl::glGenTextures(1, &milkdrop_render_tex_);

  // 创建整体染色后处理着色器（master output colors）。
  milkdrop_tint_pass_.reset(new MilkdropTintPass(openGLContext));
  if (!milkdrop_tint_pass_->init())
  {
    Y2K_LOG("[EditorGL] Milkdrop tint pass init FAILED: "
            + milkdrop_tint_pass_->getLastError());
    milkdrop_tint_pass_.reset();
  }
  else
  {
    Y2K_LOG("[EditorGL] Milkdrop tint pass init OK");
  }

  SetMilkdropError ({});
  milkdrop_render_ready_.store (true, std::memory_order_release);

  // 立即通知消息线程重绘一次，清除模块在脱离→回靠过渡期显示的静态快照层，
  // 让重建完成的 Editor GL MilkDrop 首帧零延迟透出。
  juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
  juce::MessageManager::callAsync ([safeEd]()
  {
    if (auto* ed = safeEd.getComponent())
    {
      if (ed->workspace != nullptr)
        ed->workspace->repaint();
      ed->RequestGlFrame();
    }
  });

  Y2K_DIAGC ("MD", juce::String ("editor projectM init | fboAPI=")
                        + (api.hasOpenglRenderFrameFbo() ? "1" : "0")
                        + " loadPresetData=" + (api.hasLoadPresetData() ? "1" : "0")
                        + " likeLib=" + (useLike ? "1" : "0")
                        + " presets=" + juce::String (MilkdropPresetCount())
                        + " presetsReady=" + (fullListReadyForLib ? "1" : "0")
                        + " idx=" + juce::String (milkdrop_current_preset_)
                        + " tintPass=" + (milkdrop_tint_pass_ != nullptr ? "1" : "0")
                        + " mesh=" + juce::String (kMilkdropQualityLadder[initMeshLevel].meshW) + "x"
                                   + juce::String (kMilkdropQualityLadder[initMeshLevel].meshH)
                        + " qlevel=" + juce::String (initMeshLevel)
                        + " fps=" + juce::String (kMilkdropTargetFps));
}

void Y2KmeterAudioProcessorEditor::newOpenGLContextCreated() {
  Y2K_LOG("[EditorGL] newOpenGLContextCreated fired");

  // ---- 诊断：GL 线程身份 + 驱动能力 ----
  y2k::diag::setThreadTag ("GL");
  y2k::diag::setPhase ("Editor::newOpenGLContextCreated");
  y2k::diag::markGlContextCreated();
  milkdrop_gl_context_ready_.store (true, std::memory_order_release);
  // GL 上下文异步创建完成（例如 Standalone 窗口首次上屏）后，激活 ToyBox GL 批渲染宿主
  if (toyDirector != nullptr && glToyRenderer_ != nullptr)
    toyDirector->setGlToyHostActive (true);
  {
    using namespace juce::gl;
    const auto glString = [] (GLenum e) -> juce::String
    {
      const auto* s = reinterpret_cast<const char*> (glGetString (e));
      return s != nullptr ? juce::String (s) : juce::String ("(null)");
    };

    GLint maxTex = 0, maxViewport[2] = { 0, 0 };
    juce::gl::glGetIntegerv (GL_MAX_TEXTURE_SIZE, &maxTex);
    juce::gl::glGetIntegerv (GL_MAX_VIEWPORT_DIMS, maxViewport);

    const juce::String info =
        "vendor=" + glString (GL_VENDOR)
      + " | renderer=" + glString (GL_RENDERER)
      + " | version=" + glString (GL_VERSION)
      + " | glsl=" + glString (GL_SHADING_LANGUAGE_VERSION)
      + " | maxTex=" + juce::String (maxTex)
      + " | maxViewport=" + juce::String ((int) maxViewport[0]) + "x" + juce::String ((int) maxViewport[1])
      + " | renderScale=" + juce::String ((double) openGLContext.getRenderingScale(), 2)
      + " | editor=" + juce::String (getWidth()) + "x" + juce::String (getHeight())
      + " | imageCacheMB=96";

    y2k::diag::setGlInfo (info);

    const juce::String rendererLower = glString (GL_RENDERER).toLowerCase();
    if (rendererLower.contains ("gdi generic")
        || rendererLower.contains ("basic render")
        || rendererLower.contains ("llvmpipe")
        || rendererLower.contains ("swiftshader")
        || rendererLower.contains ("software"))
    {
      Y2K_DIAGC ("GL", "!! SOFTWARE RENDERER DETECTED -> GL 直渲染可能极慢或卡死");
    }
  }

  Y2K_DIAGC ("GL", "newOpenGLContextCreated enter");
  // v2.9.3：调大 GL 图片纹理缓存（JUCE 默认仅 8MB → 96MB，避免多模块 LRU 逐出）
  openGLContext.setImageCacheSize (96 * 1024 * 1024);

  // 仅当工作区实际存在嵌入态 Milkdrop 时才在首帧初始化 projectM；
  // 无 Milkdrop 模块时零 DLL / 零扫描 / 零着色器开销，后续用户添加时由 renderOpenGLPreLock 锁外懒创建。
  if (! milkdrop_renderer_suspended_.load (std::memory_order_acquire)
      && milkdrop_has_module_in_editor_.load (std::memory_order_acquire))
  {
    initMilkdropEditorResources();
  }

  Y2K_DIAGC ("GL", juce::String ("newOpenGLContextCreated done | milkdropRenderReady=")
                        + (milkdrop_render_ready_.load() ? "1" : "0")
                        + " projectM=" + (milkdrop_pm_handle_ != nullptr ? "ok" : "deferred")
                        + " presets=" + juce::String (MilkdropPresetCount()));
}

// ================================================================
// projectM 渲染一帧 + 整体染色后处理（GL 线程）
//   Win 性能优化：从 renderOpenGL() 抽出，既可在 JUCE 补丁的 renderOpenGLPreLock()
//   （未持消息锁、消息线程并行运行）里调用，也可在 renderOpenGL() 里同步调用。
//   只触碰 GL 线程私有状态与 PCM 互斥量，禁止访问组件树。
//   返回值：供各模块 blit 的源 FBO（染色后为 post FBO，否则为 render FBO）。
//   forceRender：忽略 60fps 节流强制渲染（FBO 尺寸变化后需要立刻有有效内容）。
// ================================================================
unsigned int Y2KmeterAudioProcessorEditor::renderMilkdropFrameCore (int fbo_w, int fbo_h, bool forceRender)
{
  if (milkdrop_export_active_.load (std::memory_order_acquire))
  {
    if (milkdrop_export_last_blit_fbo_ != 0 && milkdrop_export_w_ > 0 && milkdrop_export_h_ > 0)
      return milkdrop_export_last_blit_fbo_;
    return milkdrop_post_valid_ ? milkdrop_post_fbo_ : milkdrop_render_fbo_;
  }

  using namespace juce::gl;
  auto& api = projectm_api::Api::instance();

  // 消费 PCM
  {
    // 诊断：这把锁由 UI 线程（PushMilkdropPcm）与 GL 线程共同持有。
    //   若 GL 线程卡在 "wait milkdrop_pcm_mutex_"，说明 UI 线程持锁未放。
    Y2K_DIAG_PHASE ("gl:wait milkdrop_pcm_mutex_");
    std::lock_guard<std::mutex> lock(milkdrop_pcm_mutex_);
    Y2K_DIAG_PHASE ("gl:milkdrop pcm feed");
    if (milkdrop_pending_frames_ > 0) {
      api.addPcmFloat(milkdrop_pm_handle_,
                      milkdrop_pending_pcm_.data(),
                      milkdrop_pending_frames_, true);
      milkdrop_has_ever_received_pcm_ = true;
      milkdrop_last_real_pcm_ = milkdrop_pending_pcm_;
      milkdrop_last_real_frames_ = milkdrop_pending_frames_;
      milkdrop_pending_frames_ = 0;
    } else {
      // 无新音频 / 冷启动：送入静音，projectM 内部音频缓冲自然衰减，
      // bass/mid/treb → 0，驱动动画逐渐趋近静止（或渲染 idle 预设）。
      // v2.9：静音缓冲改为静态只读数组，避免 GL 线程每帧 16KB 堆分配 + 清零。
      constexpr unsigned int kSilenceFrames = 2048;
      static const std::array<float, kSilenceFrames * 2> kSilence {};
      api.addPcmFloat(milkdrop_pm_handle_, kSilence.data(),
                      kSilenceFrames, true);
    }
  }

  // projectM 渲染: openglRenderFrameFbo → offscreen FBO → 跨FBO blit 到各模块
  //   关键 API：openglRenderFrameFbo(fbo_id)——projectM 渲染到指定 FBO。
  //   openglRenderFrame() 内部 glBindFramebuffer(0)，外部 FBO 被绕过。
  //   使用 openglRenderFrameFbo 直接将 projectM 渲染到 offscreen FBO，
  //   再跨 FBO blit 到各模块在 FBO 0 (CachedImage) 上的正确位置。

  // 分配/重分配 offscreen FBO 纹理
  bool need_realloc = (milkdrop_render_fbo_ != 0 && milkdrop_last_fbo_w_ == 0);
  bool need_resize  = (milkdrop_render_fbo_ != 0
                       && (fbo_w != milkdrop_last_fbo_w_
                           || fbo_h != milkdrop_last_fbo_h_));
  if (need_realloc || need_resize) {
    // 诊断：projectM 离屏 FBO 的尺寸随最上层 Milkdrop 模块尺寸 × DPI / renderScale
    //   变化而重分配。4K + 150% DPI 时这里可能是 5000×3000 级别，弱显卡上
    //   glTexImage2D 会明显卡顿甚至失败。
    Y2K_DIAG ("GL", "milkdrop FBO resize -> " + juce::String (fbo_w) + "x" + juce::String (fbo_h)
                          + " (dpi=" + juce::String (openGLContext.getRenderingScale(), 2)
                          + " renderScale=1/" + juce::String (GetEffectiveMilkdropRenderScale()) + ")");
    Y2K_DIAG_PHASE ("gl:TexImage2D (milkdrop render FBO)");
  }
  if (need_realloc) {
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, milkdrop_render_fbo_);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, milkdrop_render_tex_);
    juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA8,
                           fbo_w, fbo_h, 0,
                           juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE,
                           nullptr);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D,
                              juce::gl::GL_TEXTURE_MIN_FILTER,
                              juce::gl::GL_LINEAR);
    juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D,
                              juce::gl::GL_TEXTURE_MAG_FILTER,
                              juce::gl::GL_LINEAR);
    juce::gl::glFramebufferTexture2D(juce::gl::GL_FRAMEBUFFER,
                                     juce::gl::GL_COLOR_ATTACHMENT0,
                                     juce::gl::GL_TEXTURE_2D,
                                     milkdrop_render_tex_, 0);
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, 0);
  } else if (need_resize) {
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, milkdrop_render_tex_);
    juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA8,
                           fbo_w, fbo_h, 0,
                           juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE,
                           nullptr);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, 0);
  }
  milkdrop_last_fbo_w_ = fbo_w;
  milkdrop_last_fbo_h_ = fbo_h;

  // 诊断：FBO 分配/重分配 —— 记录尺寸、对象 ID 与"帧缓冲是否完整"。
  //   status 不是 0x8CD5(GL_FRAMEBUFFER_COMPLETE) 时，后面所有 blit 都会返回
  //   GL_INVALID_FRAMEBUFFER_OPERATION，画面必然全黑，但旧日志一个字都看不到。
  if ((need_realloc || need_resize) && Y2K_DIAG_ENABLED())
  {
    ++gMdDiag.allocCount;
    juce::gl::glBindFramebuffer (juce::gl::GL_FRAMEBUFFER, milkdrop_render_fbo_);
    const auto st = juce::gl::glCheckFramebufferStatus (juce::gl::GL_FRAMEBUFFER);
    juce::gl::glBindFramebuffer (juce::gl::GL_FRAMEBUFFER, 0);
    for (int errIter = 0; errIter < 64 && juce::gl::glGetError() != juce::gl::GL_NO_ERROR; ++errIter) {}

    Y2K_DIAG ("MD", juce::String (need_realloc ? "fbo alloc " : "fbo resize ")
                          + juce::String (fbo_w) + "x" + juce::String (fbo_h)
                          + " fbo=" + juce::String ((int) milkdrop_render_fbo_)
                          + " tex=" + juce::String ((int) milkdrop_render_tex_)
                          + " status=0x" + juce::String::toHexString ((int) st)
                          + (st == juce::gl::GL_FRAMEBUFFER_COMPLETE ? " (complete)"
                                                                    : " (!! INCOMPLETE)")
                          + " scale=1/" + juce::String (GetEffectiveMilkdropRenderScale())
                          + " alloc#=" + juce::String (gMdDiag.allocCount));
  }

  bool use_fbo_api = api.hasOpenglRenderFrameFbo();

  // ================================================================
  // 渲染 projectM
  // v2.9.7：projectM 渲染按目标帧率（60fps）节流。Editor GL 单线程承担
  //   Milkdrop 渲染 + 直渲染模块 + CPE 组件合成，120Hz 下每帧重复渲染
  //   projectM 是纯浪费（projectM 内部动画按 setFps(60) 计时），尤其 mac
  //   上 NSOpenGL 驱动 draw call 成本高。节流后 blit 仍每帧执行，画面位置
  //   实时跟随模块拖动；FBO 保留上一帧内容，视觉无跳变。
  const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
  const double mdCoreT0Ms = juce::Time::getMillisecondCounterHiRes();
  // Win 性能优化：节流改为"相位累加"。旧写法（距上次渲染 < 1/60s 就跳过）在帧周期不能整除
  //   16.67ms 时会系统性偏低（例如 6.5ms 一帧 → 每 3 帧渲染一次 = 51fps）；
  //   按下一次到期时刻累加，长期平均严格等于 kMilkdropTargetFps。
  const double projectMIntervalSec = 1.0 / (double) kMilkdropTargetFps;
  const bool skipProjectMRender =
      ! forceRender && (nowSec + 0.0005 < milkdrop_next_render_sec_);
  if (! skipProjectMRender) {
    milkdrop_next_render_sec_ += projectMIntervalSec;
    if (milkdrop_next_render_sec_ < nowSec)
      milkdrop_next_render_sec_ = nowSec + projectMIntervalSec;   // 落后太多：重置相位
  }

  // ================================================================
  if (use_fbo_api) {
    // 主路径：projectM → offscreen FBO（openglRenderFrameFbo 接受 FBO ID）
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, milkdrop_render_fbo_);
    juce::gl::glViewport(0, 0, fbo_w, fbo_h);
    juce::gl::glScissor(0, 0, fbo_w, fbo_h);
    juce::gl::glEnable(juce::gl::GL_SCISSOR_TEST);
    if (! skipProjectMRender) {
      juce::gl::glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
      juce::gl::glClear(juce::gl::GL_COLOR_BUFFER_BIT);
      api.setWindowSize(milkdrop_pm_handle_,
                        static_cast<std::size_t>(fbo_w),
                        static_cast<std::size_t>(fbo_h));
      Y2K_DIAG_PHASE ("gl:projectM renderFrameFbo");
      api.openglRenderFrameFbo(milkdrop_pm_handle_, milkdrop_render_fbo_);
      milkdrop_last_render_sec_ = nowSec;
    }
    juce::gl::glDisable(juce::gl::GL_SCISSOR_TEST);
  } else if (! skipProjectMRender) {
    // 降级路径：projectM → FBO 0 (0,0)（openglRenderFrame 内部绑定 FBO 0）
    //   Win 性能优化：Windows 随包的 projectM-4.dll 没有 projectm_opengl_render_frame_fbo，
    //   一直走本路径。此前降级路径"每个 GL 帧都真渲染"（88fps 下渲染 88 次/秒、每次 ~3ms），
    //   现与主路径一样按 kMilkdropTargetFps 节流：跳过的帧 render FBO 保留上次内容
    //   （blit 目标是离屏 FBO，不受 FBO 0 被 JUCE 覆盖影响），视觉无变化。
    milkdrop_last_render_sec_ = nowSec;
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, 0);
    juce::gl::glViewport(0, 0, fbo_w, fbo_h);
    juce::gl::glScissor(0, 0, fbo_w, fbo_h);
    juce::gl::glEnable(juce::gl::GL_SCISSOR_TEST);
    juce::gl::glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    juce::gl::glClear(juce::gl::GL_COLOR_BUFFER_BIT);
    api.setWindowSize(milkdrop_pm_handle_,
                      static_cast<std::size_t>(fbo_w),
                      static_cast<std::size_t>(fbo_h));
    api.openglRenderFrame(milkdrop_pm_handle_);
    juce::gl::glDisable(juce::gl::GL_SCISSOR_TEST);

    // FBO 0 (0,0) → offscreen FBO。
    // ⚠ 不用 glBlitFramebuffer：外网 RTX 3070 / NVIDIA 595.79 现场实测，
    //   "默认后缓冲 → 纹理 FBO" 的 blit 会被驱动拒绝（GL_INVALID_OPERATION 0x502），
    //   离屏 FBO 于是一直是分配时的空内容 → 模块纯黑，而 ready/timer/md 耗时全正常。
    //   glCopyTexSubImage2D 是另一条拷贝路径（GL 1.1 起就有），同为 1:1 拷屏，且
    //   对默认帧缓冲的多重采样会自动 resolve，不会碰 blit 的那些限制。
    juce::gl::glBindFramebuffer(juce::gl::GL_READ_FRAMEBUFFER, 0);
    juce::gl::glBindFramebuffer(juce::gl::GL_DRAW_FRAMEBUFFER,
                                 milkdrop_render_fbo_);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, milkdrop_render_tex_);
    juce::gl::glCopyTexSubImage2D(juce::gl::GL_TEXTURE_2D, 0,
                                  0, 0,          // 目标偏移（纹理内）
                                  0, 0,          // 源左下角（后缓冲内）
                                  fbo_w, fbo_h);
    juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, 0);
    juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, 0);
  }

  // 诊断：离屏渲染这一步（projectM 渲染 + 降级路径的 FBO 0 → 离屏 FBO 复制）。
  //   降级路径的 blit 若被驱动拒绝（0x502），离屏 FBO 永远停在"分配时的空内容"，
  //   而画面所有健康指标（ready / timer / md 耗时 / gl fps）都是正常的 —— 这正是
  //   "纯黑但看不出异常"的典型现场。这里把它显式记下来。
  if (Y2K_DIAG_ENABLED())
  {
    if (skipProjectMRender)
      ++gMdDiag.skipped;
    else
      ++gMdDiag.rendered;

    const GLenum e = juce::gl::glGetError();
    if (e != juce::gl::GL_NO_ERROR)
    {
      ++gMdDiag.blitErr;
      // 限流：前 10 次全记，之后每 300 次记一次，避免刷爆日志
      if (gMdDiag.blitErr <= 10 || (gMdDiag.blitErr % 300) == 0)
      {
        Y2K_DIAG ("MD", juce::String ("!! offscreen stage GL error 0x")
                              + juce::String::toHexString ((int) e)
                              + " path=" + (use_fbo_api ? "renderFrameFbo" : "renderToFBO0+blit")
                              + " fbo=" + juce::String (fbo_w) + "x" + juce::String (fbo_h)
                              + " err#=" + juce::String (gMdDiag.blitErr));
      }
    }
  }

  // ================================================================
  // 整体染色后处理（master output colors）：projectM → render FBO → post FBO → 各模块
  // ================================================================
  const auto visual_state = GetMilkdropVisualState();
  const bool tint_active = !visual_state.isNeutral();

  // v2.9.9：后处理与 projectM 渲染同节流。
  //   · projectM 本帧被 60fps 节流跳过（skipProjectMRender）时，render FBO 内容
  //     与上一帧逐像素相同，后处理结果也相同 → 直接复用上次的 post FBO，
  //     省掉一次全屏采样 pass（120/144Hz 屏上相当于减半）。
  //   · 视觉状态变化（拖滑块 / 切效果，版本号自增）必须立即重算，保证预览跟手。
  //   · 降级路径（无 openglRenderFrameFbo）Win 性能优化 起同样节流。
  const bool projectMRenderedThisFrame = ! skipProjectMRender;
  const uint32_t visualVersion = milkdrop_visual_version_.load (std::memory_order_relaxed);

  GLuint blit_source_fbo = milkdrop_render_fbo_;
  if (tint_active) {
    // 分配 / 重分配 post FBO（与 render FBO 同尺寸）
    if (milkdrop_post_fbo_ == 0) {
      juce::gl::glGenFramebuffers(1, &milkdrop_post_fbo_);
      juce::gl::glGenTextures(1, &milkdrop_post_tex_);
    }
    if (milkdrop_post_w_ != fbo_w || milkdrop_post_h_ != fbo_h) {
      juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, milkdrop_post_tex_);
      juce::gl::glTexImage2D(juce::gl::GL_TEXTURE_2D, 0, juce::gl::GL_RGBA8,
                             fbo_w, fbo_h, 0,
                             juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE, nullptr);
      juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D,
                                juce::gl::GL_TEXTURE_MIN_FILTER,
                                juce::gl::GL_LINEAR);
      juce::gl::glTexParameteri(juce::gl::GL_TEXTURE_2D,
                                juce::gl::GL_TEXTURE_MAG_FILTER,
                                juce::gl::GL_LINEAR);
      juce::gl::glBindTexture(juce::gl::GL_TEXTURE_2D, 0);
      juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, milkdrop_post_fbo_);
      juce::gl::glFramebufferTexture2D(juce::gl::GL_FRAMEBUFFER,
                                       juce::gl::GL_COLOR_ATTACHMENT0,
                                       juce::gl::GL_TEXTURE_2D,
                                       milkdrop_post_tex_, 0);
      juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, 0);
      milkdrop_post_w_ = fbo_w;
      milkdrop_post_h_ = fbo_h;
      milkdrop_post_valid_ = false;   // 新分配的 FBO 内容无效
    }

    // 后处理：采样 render FBO 纹理 → post FBO，统一 pass 应用完整视觉状态。
    const bool needTintPass =
        milkdrop_tint_pass_ != nullptr && milkdrop_tint_pass_->isReady()
        && (! milkdrop_post_valid_
            || projectMRenderedThisFrame
            || visualVersion != milkdrop_tint_applied_version_);

    if (needTintPass) {
      Y2K_DIAG_PHASE ("gl:milkdrop tint pass");
      juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, milkdrop_post_fbo_);
      juce::gl::glViewport(0, 0, fbo_w, fbo_h);

      // 先清空错误队列：apply() 内部靠"画完查错"判断这一帧有没有真的落笔，
      //   不能让 projectM / 前面步骤残留的错误污染判定。
      for (int errIter = 0; errIter < 64 && juce::gl::glGetError() != juce::gl::GL_NO_ERROR; ++errIter) {}

      const bool tintOk = milkdrop_tint_pass_->apply(milkdrop_render_tex_, visual_state);
      juce::gl::glBindFramebuffer(juce::gl::GL_FRAMEBUFFER, 0);

      // 只有真的画成功才把 post FBO 当"有效画面"。
      //   旧实现无条件置 true：一旦 tint pass 没落笔，post FBO 里就是分配时的空内容，
      //   而 blit 会把它当成当前帧 → 整块纯黑，且没有任何环节会自愈。
      milkdrop_post_valid_ = tintOk;
      if (tintOk) {
        milkdrop_tint_applied_version_ = visualVersion;
      } else if (Y2K_DIAG_ENABLED()) {
        static int sTintFailLogs = 0;
        if (++sTintFailLogs <= 5 || (sTintFailLogs % 300) == 0)
          Y2K_DIAG ("MD", juce::String ("!! tint pass 未画成 → 回退到 projectM 原始输出 fail#=")
                                + juce::String (sTintFailLogs));
      }
    }

    if (milkdrop_post_valid_)
      blit_source_fbo = milkdrop_post_fbo_;
  }
  else
  {
    // 回到中性：post FBO 内容不再代表当前画面，下次启用时必须重算。
    milkdrop_post_valid_ = false;
  }

  // 自适应降采样采样点：本帧 projectM 的真实渲染耗时（被 60fps 节流跳过的帧为 0，
  //   updateMilkdropAutoRenderScale 会忽略，避免被"假便宜"的帧把均值拉低）。
  updateMilkdropAutoRenderScale (skipProjectMRender
                                     ? 0.0
                                     : juce::Time::getMillisecondCounterHiRes() - mdCoreT0Ms);

  // ================================================================
  // 诊断：内容自检 + 5s 汇总
  //   ① 采样 blit 源 FBO 的亮度 —— 直接回答"离屏 FBO 里到底是不是黑的"；
  //   ② 5s 一行汇总渲染/跳过/错误计数，和 [PAINT]/[STATS] 对齐看时序。
  //   采样会同步等 GPU，因此只在诊断构建（Y2K_ENABLE_LOGGING）里编译。
  // ================================================================
  if (Y2K_DIAG_ENABLED())
  {
    gMdDiag.lastFboW = fbo_w;
    gMdDiag.lastFboH = fbo_h;
    gMdDiag.lastTintActive = tint_active;
    gMdDiag.lastUseFboApi  = use_fbo_api;

   #if defined (Y2K_ENABLE_LOGGING) || (defined (Y2K_DIAG_LOG_DEFAULT) && Y2K_DIAG_LOG_DEFAULT)
    {
      const double nowMs = juce::Time::getMillisecondCounterHiRes();
      if (nowMs - gMdDiag.lastProbeMs >= 2000.0)
      {
        gMdDiag.lastProbeMs = nowMs;
        gMdDiag.lastProbe   = MilkdropProbeFbo (blit_source_fbo, fbo_w, fbo_h);
      }
    }
   #endif

    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    if (gMdDiag.lastReportMs <= 0.0)
      gMdDiag.lastReportMs = nowMs;

    if (nowMs - gMdDiag.lastReportMs >= 5000.0)
    {
      const double dt = juce::jmax (0.001, (nowMs - gMdDiag.lastReportMs) / 1000.0);
      const int dRender   = gMdDiag.rendered         - gMdDiag.reportRendered;
      const int dSkip     = gMdDiag.skipped          - gMdDiag.reportSkipped;
      const int dBlitErr  = gMdDiag.blitErr          - gMdDiag.reportBlitErr;
      const int dScreen   = gMdDiag.screenBlit       - gMdDiag.reportScreenBlit;
      const int dScreenErr= gMdDiag.screenBlitErr    - gMdDiag.reportScreenBlitErr;

      Y2K_DIAG ("MD", juce::String ("5s | path=")
                            + (use_fbo_api ? "fboAPI" : "fallback(fbo0+blit)")
                            + " tint=" + (tint_active ? "1" : "0")
                            + " fbo=" + juce::String (fbo_w) + "x" + juce::String (fbo_h)
                            + " src=" + juce::String ((int) blit_source_fbo)
                            + " | render " + juce::String ((int) std::lround (dRender / dt)) + "/s"
                            + " skip " + juce::String ((int) std::lround (dSkip / dt)) + "/s"
                            + " | offErr " + juce::String (dBlitErr)
                            + " | screenBlit " + juce::String ((int) std::lround (dScreen / dt)) + "/s"
                            + " screenErr " + juce::String (dScreenErr)
                            + " | " + gMdDiag.lastProbe
                            + " | alloc=" + juce::String (gMdDiag.allocCount));

      // 关键判定：屏幕 blit 在跑、但源 FBO 采样几乎全黑 → 内容侧（①②③）的问题；
      //   采样有内容、屏幕仍黑 → 合成侧（④：矩形/GL 状态/组件层覆盖）的问题。
      if (gMdDiag.lastProbe.contains ("lumaMax=0")
          || gMdDiag.lastProbe.contains ("lumaMax=1 ")
          || gMdDiag.lastProbe.contains ("lumaMax=2 "))
      {
        Y2K_DIAG ("MD", y2k::diag::u8 ("!! 源 FBO 采样接近全黑（")
                              + gMdDiag.lastProbe
                              + y2k::diag::u8 ("）→ 内容侧问题：无预设 / 渲染被跳过 / blit 被丢弃"));
      }

      gMdDiag.reportRendered         = gMdDiag.rendered;
      gMdDiag.reportSkipped          = gMdDiag.skipped;
      gMdDiag.reportBlitErr          = gMdDiag.blitErr;
      gMdDiag.reportScreenBlit       = gMdDiag.screenBlit;
      gMdDiag.reportScreenBlitErr    = gMdDiag.screenBlitErr;
      gMdDiag.lastReportMs           = nowMs;
    }
  }

  // ---- 黑帧自愈：判定需要时，本帧立刻改回 projectM 原始输出 ----
  if (milkdropTickBlackFrameSelfHeal (blit_source_fbo, fbo_w, fbo_h)
      && blit_source_fbo != milkdrop_render_fbo_)
  {
    blit_source_fbo = milkdrop_render_fbo_;
  }

  return blit_source_fbo;
}

// ================================================================
// 黑帧自愈
//   现场症状："启动后 Milkdrop 纯黑，删掉模块重加 / 切一次布局就恢复"。
//   这说明黑不是"每帧都在算错"，而是某个状态被固化了（离屏 FBO 没拿到数据、
//   染色 post FBO 是空内容、预设根本没加载成功……）。与其让用户手动重建模块，
//   不如按阶梯自动重建一次。
//   安全阀（避免误伤"本来就很暗"的预设）：
//     · 只在 projectM 就绪 + 有有效预设 + 收到过真实 PCM 时动作（排除静音黑屏）；
//     · 判定用 maxLuma == 0（144 个采样点全黑），不是"很暗"；
//     · 连续 3 次采样（≈3s）才动手，且最多 6s 一次；
//     · 画面一旦有内容立刻清零，不会反复折腾。
//   恢复阶梯：① 作废染色 post FBO → ② 重载当前预设 → ③ 重建离屏 FBO（循环）。
// ================================================================
bool Y2KmeterAudioProcessorEditor::milkdropTickBlackFrameSelfHeal (unsigned int blitSourceFbo,
                                                                  int fboW, int fboH)
{
  const double nowMs = juce::Time::getMillisecondCounterHiRes();

  // 采样限流 1Hz：glReadPixels 会同步等 GPU，不能每帧做。
  if (nowMs - milkdrop_lastLumaProbeMs_ < 1000.0)
    return false;
  milkdrop_lastLumaProbeMs_ = nowMs;

  const bool havePreset = milkdrop_current_preset_ >= 0
                          && milkdrop_current_preset_ < MilkdropPresetCount();

  if (! havePreset || ! milkdrop_has_ever_received_pcm_
      || blitSourceFbo == 0 || fboW <= 0 || fboH <= 0)
  {
    milkdrop_blackStreak_ = 0;
    return false;
  }

  const auto sample = MilkdropSampleLuma (blitSourceFbo, fboW, fboH);
  if (! sample.valid)
    return false;

  if (sample.maxLuma > 0)
  {
    // 有内容 → 一切正常，复位阶梯
    milkdrop_blackStreak_   = 0;
    milkdrop_selfHealStage_ = 0;
    return false;
  }

  ++milkdrop_blackStreak_;
  if (milkdrop_blackStreak_ < 3)          // ≈3s 连续全黑才动手
    return false;

  if (nowMs - milkdrop_lastHealMs_ < 6000.0)   // 限流：最多 6s 一次
    return false;

  milkdrop_lastHealMs_  = nowMs;
  milkdrop_blackStreak_ = 0;
  ++milkdrop_selfHealCount_;

  const juce::String tail = " idx=" + juce::String (milkdrop_current_preset_)
                          + " fbo=" + juce::String ((int) blitSourceFbo)
                          + " " + juce::String (fboW) + "x" + juce::String (fboH)
                          + " heal#=" + juce::String (milkdrop_selfHealCount_);

  switch (milkdrop_selfHealStage_)
  {
    case 0:
      // ① 染色 pass 没落笔是"整块黑"的常见来源：作废 post FBO，立即改回原始输出
      milkdrop_post_valid_ = false;
      milkdrop_tint_applied_version_ = 0xFFFFFFFFu;
      milkdrop_selfHealStage_ = 1;
      Y2K_DIAGC ("MD", y2k::diag::u8 ("!! 源 FBO 全黑 → 自愈① 作废染色后处理") + tail);
      return true;

    case 1:
      // ② 重载当前预设（等价于用户手动切一次预设）
      LoadMilkdropPresetInternal();
      milkdrop_post_valid_ = false;
      milkdrop_last_preset_switch_ms_.store (
          static_cast<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
              std::chrono::steady_clock::now().time_since_epoch()).count()));
      milkdrop_selfHealStage_ = 2;
      Y2K_DIAGC ("MD", y2k::diag::u8 ("!! 源 FBO 仍全黑 → 自愈② 重载当前预设") + tail);
      return true;

    default:
      // ③ 重建离屏 FBO：把尺寸标记清零，下一帧 need_realloc 会重新分配
      //    （等价于"删掉模块重新加"，但不动模块/布局）
      milkdrop_post_valid_ = false;
      milkdrop_last_fbo_w_ = 0;
      milkdrop_last_fbo_h_ = 0;
      milkdrop_selfHealStage_ = 0;
      Y2K_DIAGC ("MD", y2k::diag::u8 ("!! 源 FBO 依旧全黑 → 自愈③ 重建离屏 FBO") + tail);
      return true;
  }
}

// ================================================================
// 消费 Milkdrop 预设/库切换请求（GL 线程专用，无 MessageManager::Lock 依赖）
//   · Windows 上由 renderOpenGLPreLock() 在锁外优先消费，避免 50~150ms 的
//     磁盘读与 shader 编译阻塞消息线程；
//   · macOS 或恰好在 preLock 之后到达的请求由 renderOpenGL() 兜底消费。
// ================================================================
bool Y2KmeterAudioProcessorEditor::processPendingMilkdropPresetRequests()
{
  bool anySwitched = false;

  // 消费收藏库切换请求：在扫描生命周期锁内停掉在途异步扫描并完成同步重扫，
  // 消除 Message 线程并发 startMilkdropPresetScanAsync 与 GL 线程同步重扫之间的窗口竞态。
  if (milkdrop_requested_library_toggle_.exchange(false)) {
    const bool now_like = milkdrop_use_like_library_.load();
    if (now_like)
      milkdrop_builtin_preset_index_ = milkdrop_current_preset_;
    else
      milkdrop_like_preset_index_ = milkdrop_current_preset_;

    {
      std::lock_guard<std::mutex> lock (milkdrop_scan_lifecycle_mutex_);
      milkdrop_scan_cancel_.store (true, std::memory_order_release);
      milkdrop_scan_generation_.fetch_add (1, std::memory_order_acq_rel);
      if (milkdrop_scan_thread_.joinable())
        milkdrop_scan_thread_.join();
      milkdrop_scan_in_flight_.store (false, std::memory_order_release);
      milkdrop_startup_jump_fallback_ = -1;

      RescanMilkdropPresetPaths();
      milkdrop_presets_ready_.store (true, std::memory_order_release);
      milkdrop_needs_reconcile_.store (false, std::memory_order_release);
    }

    int target = now_like ? milkdrop_like_preset_index_
                          : milkdrop_builtin_preset_index_;
    if (target < 0 || target >= MilkdropPresetCount())
      target = 0;
    if (MilkdropPresetCount() > 0 && milkdrop_filter_mask_.load (std::memory_order_acquire) != 0u)
    {
      const int snapped = StepMilkdropFilteredPresetIndex (target, 0);
      if (snapped >= 0)
        target = snapped;
    }
    milkdrop_current_preset_ = (MilkdropPresetCount() == 0) ? -1 : target;

    if (milkdrop_current_preset_ >= 0) {
      LoadMilkdropPresetInternal();
      milkdrop_current_preset_ui_.store(milkdrop_current_preset_);
      milkdrop_last_preset_switch_ms_.store(
          static_cast<int64_t>(
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now().time_since_epoch()).count()));
      anySwitched = true;
    }
  }

  // 消费取消收藏触发的重扫请求：同上，在扫描生命周期锁内停掉异步扫描并完成同步重扫（此时位于 preLock 锁外）。
  if (milkdrop_requested_rescan_.exchange(false)) {
    {
      std::lock_guard<std::mutex> lock (milkdrop_scan_lifecycle_mutex_);
      milkdrop_scan_cancel_.store (true, std::memory_order_release);
      milkdrop_scan_generation_.fetch_add (1, std::memory_order_acq_rel);
      if (milkdrop_scan_thread_.joinable())
        milkdrop_scan_thread_.join();
      milkdrop_scan_in_flight_.store (false, std::memory_order_release);
      milkdrop_startup_jump_fallback_ = -1;

      RescanMilkdropPresetPaths();
      milkdrop_presets_ready_.store (true, std::memory_order_release);
      milkdrop_needs_reconcile_.store (false, std::memory_order_release);
    }

    if (MilkdropPresetCount() == 0) {
      SetMilkdropUseLikeLibrary(false);
      {
        std::lock_guard<std::mutex> lock (milkdrop_scan_lifecycle_mutex_);
        milkdrop_scan_cancel_.store (true, std::memory_order_release);
        milkdrop_scan_generation_.fetch_add (1, std::memory_order_acq_rel);
        if (milkdrop_scan_thread_.joinable())
          milkdrop_scan_thread_.join();
        milkdrop_scan_in_flight_.store (false, std::memory_order_release);

        RescanMilkdropPresetPaths();
        milkdrop_presets_ready_.store (true, std::memory_order_release);
        milkdrop_needs_reconcile_.store (false, std::memory_order_release);
      }
      int target = milkdrop_builtin_preset_index_;
      if (target < 0 || target >= MilkdropPresetCount())
        target = 0;
      milkdrop_current_preset_ = (MilkdropPresetCount() == 0) ? -1 : target;
    } else if (milkdrop_current_preset_ >= MilkdropPresetCount()) {
      milkdrop_current_preset_ = 0;
    }
    if (MilkdropPresetCount() > 0 && milkdrop_filter_mask_.load (std::memory_order_acquire) != 0u) {
      const int snapped = StepMilkdropFilteredPresetIndex (milkdrop_current_preset_, 0);
      if (snapped >= 0)
        milkdrop_current_preset_ = snapped;
    }

    if (milkdrop_current_preset_ >= 0) {
      LoadMilkdropPresetInternal();
      milkdrop_current_preset_ui_.store(milkdrop_current_preset_);
      milkdrop_last_preset_switch_ms_.store(
          static_cast<int64_t>(
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now().time_since_epoch()).count()));
      anySwitched = true;
    }
  }

  // 后台 9,921 预设扫描仍在途中（<80ms）：保留 jump/delta/random 原子不消费，等扫描就绪后一并精确对账
  if (! milkdrop_presets_ready_.load (std::memory_order_acquire))
    return anySwitched;

  // 后台扫描刚刚完成：将首帧快速加载的预设路径对账到完整有序表中的真实索引，
  // 并一并消费在途期间积累的 jump/delta/random/filename 请求。
  if (milkdrop_needs_reconcile_.exchange (false, std::memory_order_acq_rel)) {
    int        userJump     = milkdrop_requested_preset_jump_.exchange (-1);
    const int  delta        = milkdrop_requested_preset_delta_.exchange (0);
    const bool random       = milkdrop_requested_preset_random_.exchange (false);
    const int  fallbackJump = milkdrop_startup_jump_fallback_;
    milkdrop_startup_jump_fallback_ = -1;

    if (milkdrop_has_requested_filename_.exchange (false, std::memory_order_acq_rel)) {
      const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
      const auto targetFn = milkdrop_requested_preset_filename_;
      milkdrop_requested_preset_filename_.clear();
      if (targetFn.isNotEmpty() && ! milkdrop_scanned_use_like_) {
        for (int i = 0; i < milkdrop_preset_paths_.size(); ++i) {
          if (juce::File (milkdrop_preset_paths_[i]).getFileName().equalsIgnoreCase (targetFn)) {
            userJump = i;
            break;
          }
        }
      }
    }

    // 仅当用户在扫描期间没有发过任何 jump/delta/random 时，才用启动保存索引兜底，
    // 防止旧 startup jump 吞掉用户的 Next/Prev/Random 点击。
    const int effectiveJump = (userJump >= 0)
                                  ? userJump
                                  : ((! random && delta == 0) ? fallbackJump : -1);

    std::vector<std::string> sortedUtf8;
    std::string loadedUtf8;
    {
      const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
      sortedUtf8.reserve ((size_t) milkdrop_preset_paths_.size());
      for (const auto& s : milkdrop_preset_paths_)
        sortedUtf8.push_back (s.toStdString());
      loadedUtf8 = milkdrop_loaded_preset_path_.toStdString();
    }

    const uint32_t activeFilter = milkdrop_filter_mask_.load (std::memory_order_acquire);
    const std::size_t seed = sortedUtf8.empty()
                                 ? 0u
                                 : (std::size_t) juce::Random::getSystemRandom().nextInt (
                                       juce::jmax (1, (int) sortedUtf8.size()));
    auto rec = y2k::milkdrop::reconcileLoadedPresetIndex (
        sortedUtf8,
        loadedUtf8,
        effectiveJump,
        (activeFilter != 0u) ? 0 : delta,
        (activeFilter != 0u) ? false : random,
        seed);

    if (activeFilter != 0u && effectiveJump < 0 && rec.index >= 0 && (random || delta != 0))
    {
      const int filteredTarget = random
          ? PickRandomMilkdropFilteredPresetIndex (rec.index)
          : StepMilkdropFilteredPresetIndex (rec.index, delta);
      if (filteredTarget >= 0 && filteredTarget != rec.index)
      {
        rec.index = filteredTarget;
        rec.shouldReload = true;
      }
    }

    milkdrop_current_preset_ = rec.index;
    milkdrop_current_preset_ui_.store (rec.index);

    if (rec.shouldReload && rec.index >= 0) {
      LoadMilkdropPresetInternal();
      milkdrop_last_preset_switch_ms_.store (
          static_cast<int64_t>(
              std::chrono::duration_cast<std::chrono::milliseconds>(
                  std::chrono::steady_clock::now().time_since_epoch()).count()));
      anySwitched = true;
    }
    return anySwitched;
  }

  // 稳态消费预设切换请求
  int        jump_idx = milkdrop_requested_preset_jump_.exchange(-1);
  const int  delta    = milkdrop_requested_preset_delta_.exchange(0);
  const bool random   = milkdrop_requested_preset_random_.exchange(false);
  bool switched = false;

  if (milkdrop_has_requested_filename_.exchange (false, std::memory_order_acq_rel)) {
    juce::String targetFn;
    bool scannedLike = false;
    {
      const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
      targetFn    = milkdrop_requested_preset_filename_;
      scannedLike = milkdrop_scanned_use_like_;
      milkdrop_requested_preset_filename_.clear();
    }
    if (targetFn.isNotEmpty()) {
      if (scannedLike || milkdrop_use_like_library_.load (std::memory_order_acquire)) {
        SetMilkdropUseLikeLibrary (false);
        RescanMilkdropPresetPaths();
        milkdrop_presets_ready_.store (true, std::memory_order_release);
      }
      const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
      for (int i = 0; i < milkdrop_preset_paths_.size(); ++i) {
        if (juce::File (milkdrop_preset_paths_[i]).getFileName().equalsIgnoreCase (targetFn)) {
          jump_idx = i;
          break;
        }
      }
    }
  }

  if (jump_idx >= 0 && jump_idx < MilkdropPresetCount()) {
    milkdrop_current_preset_ = jump_idx;
    switched = true;
  } else if (random) {
    const int next = PickRandomMilkdropFilteredPresetIndex (milkdrop_current_preset_);
    if (next >= 0) {
      milkdrop_current_preset_ = next;
      switched = true;
    }
  } else if (delta != 0 && MilkdropPresetCount() > 0) {
    const int next = StepMilkdropFilteredPresetIndex (milkdrop_current_preset_, delta);
    if (next >= 0) {
      milkdrop_current_preset_ = next;
      switched = true;
    }
  }

  if (switched) {
    milkdrop_requested_wave_reload_.store (false, std::memory_order_release);
    LoadMilkdropPresetInternal();
    milkdrop_current_preset_ui_.store(milkdrop_current_preset_);
    milkdrop_last_preset_switch_ms_.store(
        static_cast<int64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count()));
    anySwitched = true;
  } else if (milkdrop_requested_wave_reload_.exchange (false, std::memory_order_acq_rel)) {
    if (! anySwitched && milkdrop_pm_handle_ != nullptr) {
      if (milkdrop_current_preset_ >= 0 && milkdrop_current_preset_ < MilkdropPresetCount()) {
        LoadMilkdropPresetInternal();
        anySwitched = true;
      } else {
        juce::String loadedPath;
        {
          const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
          loadedPath = milkdrop_loaded_preset_path_;
        }
        if (loadedPath.isNotEmpty()) {
          loadMilkdropPresetPathInternal (loadedPath, 0, 1);
          anySwitched = true;
        }
      }
    }
  }

  return anySwitched;
}

// ================================================================
// JUCE 补丁 renderOpenGLPreLock()（仅 Windows 调用）：未持消息锁时提前完成
//   projectM 按需懒初始化 + 预设切换 + 渲染 + 染色后处理。原先这 ~3ms（切预设时可达 128ms）
//   在持锁的 renderOpenGL() 里执行，整段时间消息线程被迫停转；挪到锁外后
//   两者并行，帧周期不再是"消息线程耗时 + GL 持锁耗时"的串行叠加。
//   FBO 尺寸取自上一帧持锁阶段的测量结果（milkdrop_pre_w_/h_）；
//   首帧或尺寸变化时由 renderOpenGL() 持锁阶段补渲染。
// ================================================================
void Y2KmeterAudioProcessorEditor::renderOpenGLPreLock()
{
  // 工作区运行时首次添加 Milkdrop 模块时，在锁外完成 projectM 懒初始化（零消息线程阻塞）
  if (! milkdrop_render_ready_.load (std::memory_order_acquire)
      && milkdrop_pm_handle_ == nullptr
      && ! milkdrop_renderer_suspended_.load (std::memory_order_acquire)
      && milkdrop_has_module_in_editor_.load (std::memory_order_acquire)
      && milkdrop_gl_context_ready_.load (std::memory_order_acquire))
  {
    initMilkdropEditorResources();
  }

  if (! milkdrop_render_ready_.load() || milkdrop_pm_handle_ == nullptr)
    return;

  y2k::diag::setThreadTag ("GL");
  y2k::diag::setPhase ("Editor::renderOpenGLPreLock");

  const double t0 = y2k::diag::isEnabled() ? juce::Time::getMillisecondCounterHiRes() : 0.0;

  const bool presetSwitched = processPendingMilkdropPresetRequests();

  if (milkdrop_pre_w_ > 0 && milkdrop_pre_h_ > 0)
  {
    milkdrop_pre_blit_fbo_ = renderMilkdropFrameCore (milkdrop_pre_w_, milkdrop_pre_h_, presetSwitched);
    milkdrop_pre_done_ = true;
    juce::gl::glBindFramebuffer (juce::gl::GL_FRAMEBUFFER, 0);
  }

  // 诊断：必须在返回前查一次 GL 错误。
  //   JUCE 补丁 0006 在本函数返回后立刻 clearGLError()（避免旧错误拖到下一帧），
  //   prelock 阶段产生的 0x502 会被它整段抹掉 —— 这正是"日志里一个 GL 错误都
  //   没有、画面却全黑"的原因。这里先自己看一眼再放行。
  if (Y2K_DIAG_ENABLED())
  {
    const GLenum e = juce::gl::glGetError();
    if (e != juce::gl::GL_NO_ERROR)
    {
      ++gMdDiag.blitErr;
      if (gMdDiag.blitErr <= 10 || (gMdDiag.blitErr % 300) == 0)
        Y2K_DIAG ("MD", juce::String ("!! prelock GL error 0x")
                              + juce::String::toHexString ((int) e)
                              + " fbo=" + juce::String (milkdrop_pre_w_) + "x"
                              + juce::String (milkdrop_pre_h_)
                              + " src=" + juce::String ((int) milkdrop_pre_blit_fbo_)
                              + " err#=" + juce::String (gMdDiag.blitErr));
    }
  }

  if (t0 > 0.0)
    milkdrop_pre_ms_ += juce::Time::getMillisecondCounterHiRes() - t0;
}

// ================================================================
// JUCE 补丁 0010 renderOpenGLPostComponentBuffer()：
//   在 drawComponentBuffer() 合成完所有 JUCE 组件层之后、已释放 MessageManager::Lock、
//   紧贴 SwapBuffers() 之前执行。用于单次 draw call 批渲染全部 ToyBox 粒子与光晕，
//   零消息线程持锁阻塞、零 ToyOverlay 组件重绘放大。
// ================================================================
void Y2KmeterAudioProcessorEditor::renderOpenGLPostComponentBuffer()
{
  if (toyDirector != nullptr && glToyRenderer_ != nullptr
      && toyDirector->isGlToyActive() && toyDirector->hasActiveGlToyFrame())
  {
    if (! glToyRenderer_->render (*toyDirector, openGLContext))
      toyDirector->setGlToyHostActive (false);
  }

  if (wallpaperModeActive_)
  {
    const float effAlpha = getEffectiveWallpaperMeterAlpha();
    if (effAlpha < 0.999f && glWallpaperBackdropPass_ != nullptr)
    {
      juce::Image wpImg;
      uint64_t wpGen = 0;
      getWallpaperGlBackdropSnapshot (wpImg, wpGen);
      if (wpImg.isValid())
        glWallpaperBackdropPass_->drawBackdrop (openGLContext, wpImg, wpGen, { 0.0f, 0.0f, 1.0f, 1.0f }, 1.0f - effAlpha,
                                                getEffectiveWallpaperBackdropGain());
    }
  }
  else if (PinkXP::isOsWindowTransparentBackdrop() && glOpacityPass_ != nullptr)
  {
    glOpacityPass_->apply (openGLContext, PinkXP::getTransparentOpacity());
  }

  // One-shot Steam Workshop preview screenshot readback (zero overhead when idle)
  if (workshopCapturePending_.exchange (false, std::memory_order_acq_rel))
  {
    using namespace juce::gl;
    glBindFramebuffer (GL_READ_FRAMEBUFFER, openGLContext.getFrameBufferID());
    GLint vp[4] { 0, 0, 0, 0 };
    glGetIntegerv (GL_VIEWPORT, vp);
    const int fbW = vp[2];
    const int fbH = vp[3];
    juce::Image captured;
    if (fbW >= 64 && fbH >= 64 && fbW <= 8192 && fbH <= 4320)
    {
      std::vector<uint8_t> rgba ((size_t) fbW * (size_t) fbH * 4u);
      glPixelStorei (GL_PACK_ALIGNMENT, 1);
      glReadPixels (vp[0], vp[1], fbW, fbH, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());

      captured = juce::Image (juce::Image::ARGB, fbW, fbH, true, juce::SoftwareImageType());
      {
        juce::Image::BitmapData bd (captured, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < fbH; ++y)
        {
          const uint8_t* srcRow = rgba.data() + (size_t) (fbH - 1 - y) * (size_t) fbW * 4u;
          for (int x = 0; x < fbW; ++x)
          {
            const uint8_t r = srcRow[x * 4 + 0];
            const uint8_t g = srcRow[x * 4 + 1];
            const uint8_t b = srcRow[x * 4 + 2];
            bd.setPixelColour (x, y, juce::Colour::fromRGB (r, g, b));
          }
        }
      }
    }

    std::function<void (juce::Image)> cb;
    {
      std::lock_guard<std::mutex> lk (workshopCaptureMutex_);
      cb = std::move (workshopCaptureCallback_);
    }
    if (cb)
    {
      juce::MessageManager::callAsync ([cb = std::move (cb), captured]() mutable
      {
        cb (captured);
      });
    }
  }

  // P09: One-shot Desk Share Card live workspace GL readback (zero overhead when idle;
  //      crops strictly to workspace->getCanvasArea() so zero window chrome/toolbar leaks,
  //      and preserves un-premultiplied alpha in Transparent mode).
  if (shareCardCapturePending_.exchange (false, std::memory_order_acq_rel))
  {
    std::function<void (juce::Image)> cb;
    juce::Rectangle<int> cropLogical;
    juce::Point<int>     editorLogicalSize;
    {
      std::lock_guard<std::mutex> lk (shareCardCaptureMutex_);
      cb                = std::move (shareCardCaptureCallback_);
      cropLogical       = shareCardCaptureCropLogical_;
      editorLogicalSize = shareCardCaptureEditorSize_;
    }

    using namespace juce::gl;
    glBindFramebuffer (GL_READ_FRAMEBUFFER, openGLContext.getFrameBufferID());
    GLint vp[4] { 0, 0, 0, 0 };
    glGetIntegerv (GL_VIEWPORT, vp);
    const int fbW = vp[2];
    const int fbH = vp[3];
    const bool preserveAlpha = PinkXP::isTransparentBackdrop();
    juce::Image captured;
    if (fbW >= 64 && fbH >= 64 && fbW <= 8192 && fbH <= 4320)
    {
      int cropX = 0;
      int cropY = 0;
      int cropW = fbW;
      int cropH = fbH;
      if (editorLogicalSize.x >= 64 && editorLogicalSize.y >= 64
          && cropLogical.getWidth() >= 32 && cropLogical.getHeight() >= 32)
      {
        const double sx = (double) fbW / (double) editorLogicalSize.x;
        const double sy = (double) fbH / (double) editorLogicalSize.y;
        const int x0 = juce::jlimit (0, fbW - 1, juce::roundToInt ((double) cropLogical.getX() * sx));
        const int y0 = juce::jlimit (0, fbH - 1, juce::roundToInt ((double) cropLogical.getY() * sy));
        const int x1 = juce::jlimit (x0 + 1, fbW, juce::roundToInt ((double) cropLogical.getRight() * sx));
        const int y1 = juce::jlimit (y0 + 1, fbH, juce::roundToInt ((double) cropLogical.getBottom() * sy));
        if ((x1 - x0) >= 64 && (y1 - y0) >= 64)
        {
          cropX = x0;
          cropY = y0;
          cropW = x1 - x0;
          cropH = y1 - y0;
        }
      }

      const int glReadX = vp[0] + cropX;
      const int glReadY = vp[1] + (fbH - (cropY + cropH));
      std::vector<uint8_t> rgba ((size_t) cropW * (size_t) cropH * 4u);
      glPixelStorei (GL_PACK_ALIGNMENT, 1);
      glReadPixels (glReadX, glReadY, cropW, cropH, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());

      captured = juce::Image (juce::Image::ARGB, cropW, cropH, true, juce::SoftwareImageType());
      {
        juce::Image::BitmapData bd (captured, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < cropH; ++y)
        {
          const uint8_t* srcRow = rgba.data() + (size_t) (cropH - 1 - y) * (size_t) cropW * 4u;
          for (int x = 0; x < cropW; ++x)
          {
            const uint8_t r = srcRow[x * 4 + 0];
            const uint8_t g = srcRow[x * 4 + 1];
            const uint8_t b = srcRow[x * 4 + 2];
            const uint8_t a = srcRow[x * 4 + 3];
            if (! preserveAlpha)
            {
              bd.setPixelColour (x, y, juce::Colour::fromRGB (r, g, b));
            }
            else if (a == 0u)
            {
              bd.setPixelColour (x, y, juce::Colour (0x00000000u));
            }
            else if (a == 255u)
            {
              bd.setPixelColour (x, y, juce::Colour::fromRGB (r, g, b));
            }
            else
            {
              const uint8_t ur = (uint8_t) juce::jmin (255u, ((uint32_t) r * 255u + a / 2u) / a);
              const uint8_t ug = (uint8_t) juce::jmin (255u, ((uint32_t) g * 255u + a / 2u) / a);
              const uint8_t ub = (uint8_t) juce::jmin (255u, ((uint32_t) b * 255u + a / 2u) / a);
              bd.setPixelColour (x, y, juce::Colour::fromRGBA (ur, ug, ub, a));
            }
          }
        }
      }
    }

    if (cb)
    {
      juce::MessageManager::callAsync ([cb = std::move (cb), captured]() mutable
      {
        cb (captured);
      });
    }
  }
}

void Y2KmeterAudioProcessorEditor::renderOpenGL() {
  using namespace juce::gl;

  // ---- 诊断：GL 帧入口 ----
  //   · heartbeat 让看门狗知道"GL 线程还在出帧"；
  //   · 后续每个大步骤都会 setPhase，卡死时日志最后一行就是卡住的位置。
  y2k::diag::setThreadTag ("GL");
  y2k::diag::setPhase ("Editor::renderOpenGL");
  y2k::diag::heartbeat (y2k::diag::Channel::GlFrame);

  // Bug 5: Consume any pending P08 MilkDrop GPU export request at the TOP of renderOpenGL()
  // (BEFORE JUCE paints UI components onto FBO 0, so Windows FBO-0 + glCopyTexSubImage2D never flickers
  //  the live Editor window and applies the user's exact active preset + milkdrop_tint_pass_!)
  processPendingMilkdropExportOnGl();

  const bool diagOn = y2k::diag::isEnabled();
  const double diagFrameStartMs = diagOn ? juce::Time::getMillisecondCounterHiRes() : 0.0;
  double diagMilkdropMs = 0.0, diagDirectMs = 0.0;

  // 诊断：帧间隔异常（500ms 以上但还没到看门狗 5s 阈值）也要留痕 ——
  //   现场常见的不是"彻底死住"，而是"卡 1~3 秒后恢复"，这种最容易被漏掉。
  if (diagOn)
  {
      static double s_lastGlFrameMs = 0.0;
      if (s_lastGlFrameMs > 0.0)
      {
          const double gapMs = diagFrameStartMs - s_lastGlFrameMs;
          if (gapMs > 500.0)
              Y2K_DIAG ("GL", "frame gap " + juce::String (gapMs, 0) + "ms");
      }
      s_lastGlFrameMs = diagFrameStartMs;
  }

  // v2.9：真实出帧计数（GL 线程每出一帧调用一次 renderOpenGL）
  glFrameCounter.fetch_add(1, std::memory_order_relaxed);

 #if JUCE_WINDOWS
  // 窗口边界实时拖拽期临时切到 swapInterval=0（由 VBlank + DWM 负责节奏与防撕裂），
  // 消除 WGL SwapBuffers 与外部 VBlank 双重等帧导致的掉半帧与黑边滞后；松手首帧立刻恢复 1。
  const bool wantZeroSwap = PinkXP::isInteractiveWindowResizeActive();
  if (wantZeroSwap != glSwapIntervalZeroForResize_)
  {
    openGLContext.setSwapInterval (wantZeroSwap ? 0 : 1);
    glSwapIntervalZeroForResize_ = wantZeroSwap;
  }
 #endif

  // v2.9.3：GL 帧耗时统计（诊断构建）
  Y2K_PERF_FRAME_SCOPE("glFrame");

  // 计算物理视口尺寸与 DPI 缩放（免除每帧同步 glGetIntegerv(GL_VIEWPORT) 驱动往返开销）
  float dpi_scale = static_cast<float>(openGLContext.getRenderingScale());
  int   editor_h  = getHeight();
  const GLint orig_viewport[4] = {
      0,
      0,
      static_cast<GLint> (juce::jmax (1, juce::roundToInt ((float) getWidth() * dpi_scale))),
      static_cast<GLint> (juce::jmax (1, juce::roundToInt ((float) editor_h * dpi_scale)))
  };

  // macOS 兜底（不走 renderOpenGLPreLock）：有嵌入态 Milkdrop 时按需懒初始化 projectM
  if (! milkdrop_render_ready_.load (std::memory_order_acquire)
      && milkdrop_pm_handle_ == nullptr
      && ! milkdrop_renderer_suspended_.load (std::memory_order_acquire)
      && milkdrop_has_module_in_editor_.load (std::memory_order_acquire)
      && milkdrop_gl_context_ready_.load (std::memory_order_acquire))
  {
    initMilkdropEditorResources();
  }

  if (milkdrop_render_ready_.load() && milkdrop_pm_handle_ != nullptr) {

  static bool editorMilkdropRenderLogged = false;
  if (! editorMilkdropRenderLogged)
  {
      editorMilkdropRenderLogged = true;
      Y2K_LOG("[EditorGL] Milkdrop render path active (FBO blit)");
  }

  auto& api = projectm_api::Api::instance();

  // 兜底消费预设切换请求（Windows 上已在 renderOpenGLPreLock 锁外消费，此处为快路径空操作；
  //   macOS 或恰好在 preLock 之后到达的请求在此即时生效）
  const bool latePresetSwitch = processPendingMilkdropPresetRequests();
  if (latePresetSwitch)
    milkdrop_pre_done_ = false;

  // 收集最大模块尺寸 → projectM 窗口和 offscreen FBO 大小
  int max_w = 256, max_h = 256;
  int floating_cw = 0, floating_ch = 0;  // 浮动 Milkdrop 模块 content 尺寸（独立追踪）
  {
    // 仅平面扫描 workspace（及顶层自身）直属子组件，避免在持 MessageManager::Lock 下递归进入按钮/滑块/抽屉子树
    auto scanContainer = [&] (juce::Component* container)
    {
      if (container == nullptr) return;
      for (int i = 0; i < container->getNumChildComponents(); ++i)
      {
        auto* child = container->getChildComponent (i);
        if (child == nullptr || child == workspace.get()) continue;
        if (auto* mp = dynamic_cast<ModulePanel*> (child); mp != nullptr && mp->getModuleType() == ModuleType::milkdrop)
        {
          if (auto* milk = dynamic_cast<MilkdropModule*> (mp); milk != nullptr && milk->isVisible() && milk->isShowing())
          {
            auto cl = milk->GetContentLocalBounds();
            if (cl.getWidth() > 0 && cl.getHeight() > 0)
            {
              max_w = (std::max) (max_w, cl.getWidth());
              max_h = (std::max) (max_h, cl.getHeight());
            }
          }
        }
      }
    };
    scanContainer (workspace.get());
    scanContainer (this);

    // 同时扫描未使用本地 GL 的浮动窗口，记录其 content 尺寸供共享帧捕获
    for (auto& wnd : floatingWindows_)
    {
        if (wnd != nullptr)
        {
            if (auto* content = dynamic_cast<MilkdropModule*>(wnd->getHostedModule());
                content != nullptr && ! content->usesLocalFloatingGl())
            {
                auto cl = content->GetContentLocalBounds();
                if (cl.getWidth() > 0 && cl.getHeight() > 0)
                {
                    floating_cw = std::max(floating_cw, cl.getWidth());
                    floating_ch = std::max(floating_ch, cl.getHeight());
                    max_w = std::max(max_w, cl.getWidth());
                    max_h = std::max(max_h, cl.getHeight());
                }
            }
        }
    }
  }

  const int mdScale = GetEffectiveMilkdropRenderScale();
  int fbo_w = static_cast<int>(max_w * dpi_scale) / mdScale;
  int fbo_h = static_cast<int>(max_h * dpi_scale) / mdScale;
  fbo_w = std::max(fbo_w, 1);
  fbo_h = std::max(fbo_h, 1);

  // 窗口边界实时拖拽缩放期：保持当前离屏 FBO 尺寸不变，使 renderOpenGLPreLock() 锁外预渲染
  // 100% 命中 reusePre，由硬件 glBlitFramebuffer(GL_LINEAR) 实时拉伸到新模块矩形，
  // 消除持 MessageManager 锁期 glTexImage2D 重分配与 projectM 双渲染卡顿；松手后首帧即重建精确分辨率。
  if (PinkXP::isInteractiveWindowResizeActive()
      && milkdrop_render_fbo_ != 0
      && milkdrop_last_fbo_w_ > 0 && milkdrop_last_fbo_h_ > 0)
  {
    fbo_w = milkdrop_last_fbo_w_;
    fbo_h = milkdrop_last_fbo_h_;
  }


  // Win 性能优化：projectM 渲染 + 染色后处理优先复用 renderOpenGLPreLock() 在锁外完成的结果；
  //   首帧 / FBO 尺寸变化 / 非 Windows 平台则在这里同步渲染。
  //   预渲染过但尺寸变了时必须强制渲染（否则 60fps 节流会让新 FBO 空一帧）。
  GLuint blit_source_fbo = 0;
  if (milkdrop_export_active_.load (std::memory_order_acquire))
  {
    // Item 1: Keep live MilkDrop visibly animated during export by blitting the latest valid export FBO!
    if (milkdrop_export_last_blit_fbo_ != 0 && milkdrop_export_w_ > 0 && milkdrop_export_h_ > 0)
      blit_source_fbo = milkdrop_export_last_blit_fbo_;
    else
      blit_source_fbo = milkdrop_post_valid_ ? milkdrop_post_fbo_ : milkdrop_render_fbo_;
    milkdrop_pre_done_ = false;
  }
  else
  {
    const bool reusePre = milkdrop_pre_done_
                          && fbo_w == milkdrop_pre_w_ && fbo_h == milkdrop_pre_h_;
    if (reusePre)
      blit_source_fbo = milkdrop_pre_blit_fbo_;
    else
      blit_source_fbo = renderMilkdropFrameCore (fbo_w, fbo_h, milkdrop_pre_done_ || latePresetSwitch);
    milkdrop_pre_done_ = false;
    milkdrop_pre_w_ = fbo_w;
    milkdrop_pre_h_ = fbo_h;

    // Item 2 + P0 hotfix: Non-intrusive 1-shot live MilkDrop snapshot for ExportVideoDialog idle preview
    if (milkdrop_preview_capture_pending_.exchange (false, std::memory_order_acq_rel))
    {
      if (blit_source_fbo != 0 && fbo_w >= 32 && fbo_h >= 32 && fbo_w <= 4096 && fbo_h <= 4096)
      {
        GLint prevReadFbo = 0;
        glGetIntegerv (GL_READ_FRAMEBUFFER_BINDING, &prevReadFbo);
        glBindFramebuffer (GL_READ_FRAMEBUFFER, blit_source_fbo);
        std::vector<uint8_t> rgba ((size_t) fbo_w * (size_t) fbo_h * 4u, 0);
        glPixelStorei (GL_PACK_ALIGNMENT, 1);
        glReadPixels (0, 0, fbo_w, fbo_h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glBindFramebuffer (GL_READ_FRAMEBUFFER, static_cast<GLuint> (prevReadFbo));

        juce::Image snapImg (juce::Image::ARGB, fbo_w, fbo_h, true, juce::SoftwareImageType {});
        {
          juce::Image::BitmapData bd (snapImg, juce::Image::BitmapData::writeOnly);
          for (int y = 0; y < fbo_h; ++y)
          {
            const uint8_t* srcRow = rgba.data() + static_cast<size_t> (fbo_h - 1 - y) * static_cast<size_t> (fbo_w) * 4u;
            for (int x = 0; x < fbo_w; ++x)
            {
              const uint8_t* px = srcRow + static_cast<size_t> (x) * 4u;
              bd.setPixelColour (x, y, juce::Colour::fromRGB (px[0], px[1], px[2]));
            }
          }
        }
        {
          std::lock_guard<std::mutex> lk (milkdrop_preview_snapshot_mutex_);
          milkdrop_live_preview_snapshot_ = snapImg;
        }
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
        juce::MessageManager::callAsync ([safeEd, snapImg]() mutable
        {
          if (auto* ed = safeEd.getComponent())
          {
            ed->milkdrop_preview_capture_in_flight_.store (false, std::memory_order_release);
            if (ed->exportVideoDialog_ != nullptr && ! ed->editorBeingDestructed.load (std::memory_order_acquire))
              ed->exportVideoDialog_->updateLiveMilkdropSnapshot (std::move (snapImg));
          }
        });
      }
      else
      {
        milkdrop_preview_capture_in_flight_.store (false, std::memory_order_release);
      }
    }
  }


  // ================================================================
  // v2.9.3：GL 直渲染 z 序统一遍历（Milkdrop blit + S3D 条带按组件树
  //   顺序绘制，重叠区域由 z 序决定遮挡 —— 聚焦模块覆盖另一个）
  // ================================================================
  if (diagOn)
    diagMilkdropMs = juce::Time::getMillisecondCounterHiRes() - diagFrameStartMs;

  if (wallpaperModeActive_)
  {
    rebuildWallpaperMatCacheIfNeeded();
    glBindFramebuffer (GL_FRAMEBUFFER, openGLContext.getFrameBufferID());
    glViewport (orig_viewport[0], orig_viewport[1], orig_viewport[2], orig_viewport[3]);
    juce::Image wpImg;
    uint64_t wpGen = 0;
    getWallpaperGlBackdropSnapshot (wpImg, wpGen);
    if (glWallpaperBackdropPass_ != nullptr && wpImg.isValid())
    {
      glWallpaperBackdropPass_->drawBackdrop (openGLContext, wpImg, wpGen, { 0.0f, 0.0f, 1.0f, 1.0f }, 1.0f,
                                              getEffectiveWallpaperBackdropGain());
    }
    else
    {
      const auto c = PinkXP::desktop;
      glDisable (GL_SCISSOR_TEST);
      glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      glClearColor (c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), 1.0f);
      glClear (GL_COLOR_BUFFER_BIT);
    }
  }
  else if (PinkXP::isOsWindowTransparentBackdrop())
  {
    glBindFramebuffer (GL_FRAMEBUFFER, openGLContext.getFrameBufferID());
    glViewport (orig_viewport[0], orig_viewport[1], orig_viewport[2], orig_viewport[3]);
    glDisable (GL_SCISSOR_TEST);
    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
    glClear (GL_COLOR_BUFFER_BIT);
  }

  y2k::diag::setPhase ("Editor::renderOpenGL -> zOrder walk");
  renderGlDirectModulesZOrdered(dpi_scale, editor_h,
                               (int)(editor_h * dpi_scale),
                               true, blit_source_fbo);

  if (diagOn)
    diagDirectMs = juce::Time::getMillisecondCounterHiRes() - diagFrameStartMs - diagMilkdropMs;

  // ================================================================
  // 浮动 Milkdrop 窗口共享帧捕获（仅 Windows Steam Overlay 单 GL 模式启用）
  //   离线 FBO（含后处理染色/特效）→ glReadPixels → Y 翻转 juce::Image（线程安全写入）
  //   脱离态 MilkdropModule::paintContent() 复制并绘制，零二次 SwapBuffers 冲突。
  // ================================================================
  if (floating_milkdrop_count_ > 0 && floating_cw > 0 && floating_ch > 0
      && y2k::winutil::shouldAvoidSecondaryGlForSteamOverlayNow())
  {
    const GLuint readFbo = (blit_source_fbo != 0) ? blit_source_fbo : milkdrop_render_fbo_;
    const int capture_w = juce::jmax (1, fbo_w);
    const int capture_h = juce::jmax (1, fbo_h);
    if (readFbo != 0 && capture_w <= 4096 && capture_h <= 4096)
    {
      juce::gl::glBindFramebuffer(juce::gl::GL_READ_FRAMEBUFFER, readFbo);
      {
        Y2K_DIAG_PHASE ("gl:wait milkdrop_shared_frame_mutex_");
        std::lock_guard<std::mutex> lock(milkdrop_shared_frame_mutex_);
        Y2K_DIAG_PHASE ("gl:floating milkdrop capture");

        const bool frameNeedsResize = (milkdrop_shared_frame_.getWidth() != capture_w
            || milkdrop_shared_frame_.getHeight() != capture_h
            || milkdrop_shared_frame_.isNull());
        if (frameNeedsResize)
        {
          milkdrop_shared_frame_ = juce::Image(juce::Image::ARGB, capture_w, capture_h, true, juce::SoftwareImageType());
          milkdrop_capture_buf_size_ = 0;
        }

        const int bufSize = capture_w * capture_h * 4;
        if (milkdrop_capture_buf_size_ < bufSize)
        {
          milkdrop_capture_buf_.reset(new uint8_t[bufSize]);
          milkdrop_capture_buf_size_ = bufSize;
        }

        Y2K_DIAG_PHASE ("gl:ReadPixels (floating milkdrop capture)");
        juce::gl::glPixelStorei(juce::gl::GL_PACK_ALIGNMENT, 1);
        juce::gl::glReadPixels(0, 0, capture_w, capture_h,
                                juce::gl::GL_RGBA, juce::gl::GL_UNSIGNED_BYTE,
                                milkdrop_capture_buf_.get());

        // GL 原点在左下角，BitmapData 行 0 在顶部：逐行 Y 翻转并写入 BGRA（Windows ARGB SoftwareImage 内存布局）
        {
          juce::Image::BitmapData bd(milkdrop_shared_frame_,
                                      juce::Image::BitmapData::writeOnly);
          const auto* src = milkdrop_capture_buf_.get();
          for (int y = 0; y < capture_h; ++y)
          {
            auto* dst = bd.data + (capture_h - 1 - y) * bd.lineStride;
            for (int x = 0; x < capture_w; ++x)
            {
              dst[0] = src[2];  // B
              dst[1] = src[1];  // G
              dst[2] = src[0];  // R
              dst[3] = 0xff;    // A：强制不透明
              src += 4;
              dst += 4;
            }
          }
        }
      }
      juce::gl::glBindFramebuffer(juce::gl::GL_READ_FRAMEBUFFER, 0);

      if (! milkdrop_shared_repaint_pending_.exchange (true, std::memory_order_acq_rel))
      {
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
        juce::MessageManager::callAsync([safeEd]() {
            auto* ed = safeEd.getComponent();
            if (ed == nullptr || ed->editorBeingDestructed)
                return;
            ed->milkdrop_shared_repaint_pending_.store (false, std::memory_order_release);
            for (auto& wnd : ed->floatingWindows_) {
                if (wnd != nullptr) {
                    if (auto* milk = dynamic_cast<MilkdropModule*>(wnd->getHostedModule())) {
                        milk->repaint();
                    }
                }
            }
        });
      }
    }
  }

  juce::gl::glBindFramebuffer(juce::gl::GL_READ_FRAMEBUFFER, 0);

  } // if Milkdrop ready
  else
  {
    // Milkdrop 未就绪/挂起：仍要画 S3D（glDirectActive 已接管的模块不能变透明）
    if (diagOn)
      diagMilkdropMs = juce::Time::getMillisecondCounterHiRes() - diagFrameStartMs;

    if (wallpaperModeActive_)
    {
      rebuildWallpaperMatCacheIfNeeded();
      glBindFramebuffer (GL_FRAMEBUFFER, openGLContext.getFrameBufferID());
      glViewport (orig_viewport[0], orig_viewport[1], orig_viewport[2], orig_viewport[3]);
      juce::Image wpImg;
      uint64_t wpGen = 0;
      getWallpaperGlBackdropSnapshot (wpImg, wpGen);
      if (glWallpaperBackdropPass_ != nullptr && wpImg.isValid())
      {
        glWallpaperBackdropPass_->drawBackdrop (openGLContext, wpImg, wpGen, { 0.0f, 0.0f, 1.0f, 1.0f }, 1.0f,
                                                getEffectiveWallpaperBackdropGain());
      }
      else
      {
        const auto c = PinkXP::desktop;
        glDisable (GL_SCISSOR_TEST);
        glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor (c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), 1.0f);
        glClear (GL_COLOR_BUFFER_BIT);
      }
    }
    else if (PinkXP::isOsWindowTransparentBackdrop())
    {
      glBindFramebuffer (GL_FRAMEBUFFER, openGLContext.getFrameBufferID());
      glViewport (orig_viewport[0], orig_viewport[1], orig_viewport[2], orig_viewport[3]);
      glDisable (GL_SCISSOR_TEST);
      glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
      glClearColor (0.0f, 0.0f, 0.0f, 0.0f);
      glClear (GL_COLOR_BUFFER_BIT);
    }

    y2k::diag::setPhase ("Editor::renderOpenGL -> zOrder walk (no milkdrop)");
    renderGlDirectModulesZOrdered(dpi_scale, editor_h,
                                  (int)(editor_h * dpi_scale),
                                  false, 0);

    if (diagOn)
      diagDirectMs = juce::Time::getMillisecondCounterHiRes() - diagFrameStartMs - diagMilkdropMs;
  }

  // 恢复原始 viewport，供 JUCE CPE 渲染子组件 CachedImage
  juce::gl::glViewport(orig_viewport[0], orig_viewport[1],
                        orig_viewport[2], orig_viewport[3]);

  // ---- 诊断：帧统计 + 状态镜像 + GL 错误码 ----
  //   注意：glGetError 每帧只查一次，避免逐模块查询带来的驱动往返开销。
  if (diagOn)
  {
    const double diagPreMs = milkdrop_pre_ms_;   // 锁外预渲染耗时也计入本帧统计
    milkdrop_pre_ms_ = 0.0;
    const double totalMs = juce::Time::getMillisecondCounterHiRes() - diagFrameStartMs + diagPreMs;
    y2k::diag::addFrameSample (totalMs, diagMilkdropMs + diagPreMs, diagDirectMs);

    // 诊断埋点（GL）：单帧耗时超过阈值时即时落一行（带毫秒时间戳）。与 UIPOPUP
    //   的"点击 → 弹菜单"时间戳对齐后，可判断点击后的卡顿是否夹在一条慢 GL 帧
    //   之间（即 GL 线程持消息锁渲染整帧、把 callAsync 的弹窗排队到帧后）。
    if (totalMs > 25.0)
        Y2K_DIAG ("GL", "slow frame total=" + juce::String (totalMs, 1)
                        + "ms milkdrop=" + juce::String (diagMilkdropMs, 1)
                        + "ms direct=" + juce::String (diagDirectMs, 1));

    y2k::diag::setEditorState (getWidth(), getHeight(),
                               (float) openGLContext.getRenderingScale(),
                               openGLContext.isAttached(),
                               true,
                               milkdrop_render_ready_.load(),
                               (int) getNumChildComponents(),
                               glFrameCounter.load (std::memory_order_relaxed));

    static int  s_glErrorCount = 0;      // 本会话累计（限流用）
    static bool s_glErrorActive = false; // 上一帧是否处于报错状态

    const GLenum glErr = juce::gl::glGetError();
    if (glErr != juce::gl::GL_NO_ERROR)
    {
      s_glErrorActive = true;
      if (s_glErrorCount < 40)
      {
        ++s_glErrorCount;
        Y2K_DIAG ("GL", "glGetError=0x" + juce::String::toHexString ((int) glErr)
                              + " (occurrence " + juce::String (s_glErrorCount) + ")");
      }
    }
    else if (s_glErrorActive)
    {
      s_glErrorActive = false;
      Y2K_DIAG ("GL", "glGetError clean again");
    }

    y2k::diag::setPhase ("Editor::renderOpenGL done");
  }
}

// ================================================================
// v2.9.3 / v3.5 GL 直渲染（z 序统一遍历）
//   复用共享 GlDirectRenderer（与 FloatingModuleWindow 100% 同源管线）：
//     · Milkdrop 模块 → projectM 帧 blit；
//     · GlDirectModuleBase 模块 → 统一通过 glDirectRenderer_->renderModule(...) 绘制。
// ================================================================
void Y2KmeterAudioProcessorEditor::renderGlDirectModulesZOrdered (float dpiScale, int editorLogicalH,
                                                                  int editorPhysH,
                                                                  bool milkdropReady,
                                                                  unsigned int milkdropBlitSourceFbo)
{
  using namespace juce::gl;

  if (glDirectRenderer_ == nullptr)
    glDirectRenderer_ = std::make_unique<GlDirectRenderer>();

  const bool s3dOk  = glDirectRenderer_->ensureInitialised (openGLContext);
  const bool milkOk = milkdropReady;

  if (! s3dOk && ! milkOk)
    return;

  const int vw = juce::jmax (1, juce::roundToInt ((float) getWidth() * dpiScale));
  const int vh = juce::jmax (1, editorPhysH);
  const bool isTransparentBackdrop = PinkXP::isTransparentBackdrop();

  const unsigned int targetFbo = openGLContext.getFrameBufferID();
  const auto frameGuard = glDirectRenderer_->beginFrame (vw, vh, targetFbo);

  // 底部工具栏防遮挡 GL 裁剪区（物理 px，左下原点）：
  //   当底部工具栏可见（正常常驻态，或 Hide 悬停浮层且非隐身透明态）时，
  //   把所有 Milkdrop / GlDirectModuleBase 的 FBO 0 输出严格裁剪在工具栏顶边之上，
  //   确保用户向上拖窄窗口下边缘时，即便在毛玻璃/真透明背景下也绝无 GPU 像素渗入底栏。
  bool clipToCanvas = false;
  juce::Rectangle<int> canvasClipPx;
  if (workspace != nullptr && workspace->isToolbarShown()
      && (workspace->isChromeVisible() || ! isTransparentBackdrop || PinkXP::isChromaRevealed (*workspace)))
  {
    const auto tbInWorkspace = workspace->getToolbarArea();
    if (! tbInWorkspace.isEmpty())
    {
      clipToCanvas = true;
      const auto tbTopInEditor = getLocalPoint (workspace.get(), tbInWorkspace.getTopLeft());
      const int toolbarTopGlY = juce::jlimit (0, vh,
          (int) std::ceil ((double) (editorLogicalH - tbTopInEditor.y) * dpiScale));
      if (vh > toolbarTopGlY)
        canvasClipPx = { 0, toolbarTopGlY, vw, vh - toolbarTopGlY };
    }
  }

  // 统一 z 序遍历：组件树先序（兄弟按索引序）即 z 从低到高，
  //   重叠区域后画的覆盖先画的 —— 聚焦（toFront）模块自然在上层。
  //   Milkdrop（FBO 渲染 + blit）与 GlDirectModuleBase（共享 GlDirectRenderer）在此同权参与。
  //   复用常驻 liveGlKeysScratch_（0 堆分配/帧），且仅在遇到 workspace 容器时下探一层，不递归按钮/滑块/抽屉子树。
  auto& liveGlKeys = liveGlKeysScratch_;
  liveGlKeys.clear();
  if (liveGlKeys.capacity() < 24)
    liveGlKeys.reserve (24);

  auto walk = [&] (auto& self, juce::Component* root) -> void
  {
    for (int i = 0; i < root->getNumChildComponents(); ++i)
    {
      auto* child = root->getChildComponent (i);
      if (child == nullptr)
        continue;

      if (auto* milk = dynamic_cast<MilkdropModule*> (child))
      {
        if (! milkOk && ! milkdrop_renderer_suspended_.load (std::memory_order_acquire))
          milkdrop_has_module_in_editor_.store (true, std::memory_order_release);
        if (milkOk && milk->isVisible() && milk->isShowing() && (! clipToCanvas || ! canvasClipPx.isEmpty()))
        {
          auto cl = milk->GetContentLocalBounds();
          auto tl = getLocalPoint (milk, cl.getPosition());
          auto br = getLocalPoint (milk, cl.getBottomRight());
          int lw = br.x - tl.x, lh = br.y - tl.y;
          if (lw > 0 && lh > 0)
          {
            const double fx0 = (double) tl.x * dpiScale;
            const double fx1 = (double) br.x * dpiScale;
            const double fy0 = (double) (editorLogicalH - br.y) * dpiScale;
            const double fy1 = (double) (editorLogicalH - tl.y) * dpiScale;

            int gx = (int) std::floor (fx0);
            int gy = (int) std::floor (fy0);
            int gw = juce::jmax (1, (int) std::ceil (fx1) - gx);
            int gh = juce::jmax (1, (int) std::ceil (fy1) - gy);

            const int mdSrcScale = GetEffectiveMilkdropRenderScale();
            int sw = std::max (gw / mdSrcScale, 1);
            int sh = std::max (gh / mdSrcScale, 1);
            if (milkdropBlitSourceFbo != 0
                && (milkdropBlitSourceFbo == milkdrop_export_fbo_ || milkdropBlitSourceFbo == milkdrop_export_post_fbo_)
                && milkdrop_export_w_ > 0 && milkdrop_export_h_ > 0)
            {
              sw = milkdrop_export_w_;
              sh = milkdrop_export_h_;
            }

            Y2K_DIAG_PHASE ("gl:BlitFramebuffer (milkdrop -> screen)");
            glBindFramebuffer (GL_READ_FRAMEBUFFER, milkdropBlitSourceFbo);
            glBindFramebuffer (GL_DRAW_FRAMEBUFFER, targetFbo);
            if (clipToCanvas)
            {
              glEnable (GL_SCISSOR_TEST);
              glScissor (canvasClipPx.getX(), canvasClipPx.getY(),
                         canvasClipPx.getWidth(), canvasClipPx.getHeight());
            }
            glBlitFramebuffer (0, 0, sw, sh,
                               gx, gy, gx + gw, gy + gh,
                               GL_COLOR_BUFFER_BIT, GL_LINEAR);
            if (clipToCanvas)
              glDisable (GL_SCISSOR_TEST);
            if (isTransparentBackdrop)
            {
              juce::Rectangle<int> alphaRect (gx, gy, gw, gh);
              if (clipToCanvas)
                alphaRect = alphaRect.getIntersection (canvasClipPx);
              if (! alphaRect.isEmpty())
              {
                glBindFramebuffer (GL_FRAMEBUFFER, targetFbo);
                glViewport (0, 0, vw, vh);
                glColorMask (GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
                glEnable (GL_SCISSOR_TEST);
                glScissor (alphaRect.getX(), alphaRect.getY(),
                           alphaRect.getWidth(), alphaRect.getHeight());
                glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
                glClear (GL_COLOR_BUFFER_BIT);
                glDisable (GL_SCISSOR_TEST);
                glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
              }
            }

            if (Y2K_DIAG_ENABLED())
            {
              ++gMdDiag.screenBlit;

              const juce::Rectangle<int> dstRect (gx, gy, gw, gh);
              if (dstRect != gMdDiag.lastScreenRect
                  || milkdropBlitSourceFbo != gMdDiag.lastScreenSrcFbo)
              {
                gMdDiag.lastScreenRect   = dstRect;
                gMdDiag.lastScreenSrcFbo = milkdropBlitSourceFbo;
                Y2K_DIAG ("MD", juce::String ("screen blit src=")
                                      + juce::String ((int) milkdropBlitSourceFbo)
                                      + " srcRect=0,0," + juce::String (sw) + "x" + juce::String (sh)
                                      + " dst=" + juce::String (gx) + "," + juce::String (gy)
                                      + " " + juce::String (gw) + "x" + juce::String (gh)
                                      + " | content=" + juce::String (lw) + "x" + juce::String (lh)
                                      + " viewport=" + juce::String (vw) + "x" + juce::String (vh)
                                      + " dpi=" + juce::String (dpiScale, 2));
              }

              const GLenum blitErr = glGetError();
              if (blitErr != GL_NO_ERROR)
              {
                ++gMdDiag.screenBlitErr;
                if (gMdDiag.screenBlitErr <= 10 || (gMdDiag.screenBlitErr % 300) == 0)
                  Y2K_DIAG ("MD", juce::String ("!! screen blit GL error 0x")
                                        + juce::String::toHexString ((int) blitErr)
                                        + " src=" + juce::String ((int) milkdropBlitSourceFbo)
                                        + " srcRect=" + juce::String (sw) + "x" + juce::String (sh)
                                        + " dst=" + juce::String (gx) + "," + juce::String (gy)
                                        + " " + juce::String (gw) + "x" + juce::String (gh)
                                        + " err#=" + juce::String (gMdDiag.screenBlitErr));
              }
            }
          }
        }
      }
      else if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (child))
      {
        liveGlKeys.push_back (gmod->glResourceKey);
        if (s3dOk && gmod->isVisible() && gmod->isShowing() && (! clipToCanvas || ! canvasClipPx.isEmpty()))
          glDirectRenderer_->renderModule (*this, *gmod, dpiScale, editorLogicalH, editorPhysH, vw, vh,
                                           clipToCanvas ? canvasClipPx : juce::Rectangle<int>{});
        else
          gmod->diagSetVisible (false);
      }
      else if (child == workspace.get())
      {
        self (self, child);
      }
    }
  };
  walk (walk, this);

  glDirectRenderer_->retainOnlyKeys (liveGlKeys.data(), liveGlKeys.size());
  glDirectRenderer_->endFrame (frameGuard);
}

void Y2KmeterAudioProcessorEditor::destroyMilkdropEditorResources() {
  // 只销毁 Editor 侧 Milkdrop 渲染资源。**不要**在这里动 GlDirectModule 直渲染
  // 模块的 VBO/FBO/shader——Milkdrop 脱离时 Editor GL 上下文仍然 attach、直渲染
  // 模块仍在渲染，误删会导致它们 glDirectActive 外壳透明但 GL 内容空白（残影）。
  if (milkdrop_pm_handle_ != nullptr) {
    auto& api = projectm_api::Api::instance();
    api.destroy(milkdrop_pm_handle_);
    milkdrop_pm_handle_ = nullptr;
    // Reset GLEW state BEFORE releasing the single-instance slot so a concurrent second
    // DAW instance can never acquire the slot before GLEW is clean.
    api.resetGlewInitialization();
    gEditorProjectMInstances.fetch_sub (1, std::memory_order_acq_rel);
    api.releaseSingleInstanceSlot();
  }
  milkdrop_last_init_fail_ms_ = 0.0;
  // 销毁整体染色后处理着色器与 post FBO
  if (milkdrop_tint_pass_ != nullptr) {
    milkdrop_tint_pass_->shutdown();
    milkdrop_tint_pass_.reset();
  }
  if (milkdrop_post_fbo_ != 0) {
    juce::gl::glDeleteFramebuffers(1, &milkdrop_post_fbo_);
    milkdrop_post_fbo_ = 0;
  }
  if (milkdrop_post_tex_ != 0) {
    juce::gl::glDeleteTextures(1, &milkdrop_post_tex_);
    milkdrop_post_tex_ = 0;
  }
  milkdrop_post_w_ = 0;
  milkdrop_post_h_ = 0;
  if (milkdrop_export_fbo_ != 0) {
    juce::gl::glDeleteFramebuffers(1, &milkdrop_export_fbo_);
    milkdrop_export_fbo_ = 0;
  }
  if (milkdrop_export_tex_ != 0) {
    juce::gl::glDeleteTextures(1, &milkdrop_export_tex_);
    milkdrop_export_tex_ = 0;
  }
  if (milkdrop_export_post_fbo_ != 0) {
    juce::gl::glDeleteFramebuffers(1, &milkdrop_export_post_fbo_);
    milkdrop_export_post_fbo_ = 0;
  }
  if (milkdrop_export_post_tex_ != 0) {
    juce::gl::glDeleteTextures(1, &milkdrop_export_post_tex_);
    milkdrop_export_post_tex_ = 0;
  }
  milkdrop_export_w_ = 0;
  milkdrop_export_h_ = 0;
  milkdrop_export_post_w_ = 0;
  milkdrop_export_post_h_ = 0;
  milkdrop_export_fps_ = 0;
  milkdrop_export_preset_locked_ = false;
  milkdrop_export_last_blit_fbo_ = 0;
  milkdrop_export_active_.store (false, std::memory_order_release);
  milkdrop_preview_capture_pending_.store (false, std::memory_order_release);
  milkdrop_preview_capture_in_flight_.store (false, std::memory_order_release);
  if (milkdrop_render_fbo_ != 0) {
    juce::gl::glDeleteFramebuffers(1, &milkdrop_render_fbo_);
    milkdrop_render_fbo_ = 0;
  }
  if (milkdrop_render_tex_ != 0) {
    juce::gl::glDeleteTextures(1, &milkdrop_render_tex_);
    milkdrop_render_tex_ = 0;
  }
  {
    const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
    milkdrop_loaded_preset_path_.clear();
  }
  milkdrop_current_preset_ = 0;
  milkdrop_current_preset_ui_.store(-1);
  milkdrop_startup_jump_fallback_ = -1;
  milkdrop_last_fbo_w_ = 0;
  milkdrop_last_fbo_h_ = 0;
  milkdrop_pre_done_ = false;
  milkdrop_pre_w_ = 0;
  milkdrop_pre_h_ = 0;
  milkdrop_pre_blit_fbo_ = 0;
  milkdrop_render_ready_.store (false, std::memory_order_release);
}

void Y2KmeterAudioProcessorEditor::openGLContextClosing() {
  // GL 上下文真正关闭（Editor 析构/重建）时才走这里：清理直渲染资源 + milkdrop。
  y2k::diag::setThreadTag ("GL");
  y2k::diag::setPhase ("Editor::openGLContextClosing");
  Y2K_DIAGC ("GL", "openGLContextClosing enter (释放 GL 资源)");
  milkdrop_gl_context_ready_.store (false, std::memory_order_release);
  glSwapIntervalZeroForResize_ = false;

  if (glToyRenderer_ != nullptr)
    glToyRenderer_->releaseResources();
  if (glOpacityPass_ != nullptr)
    glOpacityPass_->release();
  if (glWallpaperBackdropPass_ != nullptr)
    glWallpaperBackdropPass_->release();

  if (toyDirector != nullptr)
    toyDirector->setGlToyHostActive (false);

  if (glDirectRenderer_ != nullptr)
    glDirectRenderer_->releaseAll();

  {
    auto resetUploadedGen = [&] (auto& self, juce::Component* root) -> void
    {
      for (int i = 0; i < root->getNumChildComponents(); ++i)
      {
        auto* child = root->getChildComponent (i);
        if (child == nullptr) continue;
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (child))
        {
          gmod->glTexUploadedGen.store (0, std::memory_order_release);
        }
        else
        {
          self (self, child);
        }
      }
    };
    resetUploadedGen (resetUploadedGen, this);
  }

  destroyMilkdropEditorResources();
}

void Y2KmeterAudioProcessorEditor::SuspendMilkdropEditorRendererForFloating() {
  // 先置挂起标志：即便 Editor GL 上下文尚未 attach、Editor handle 尚未创建，
  // 也要阻止后续异步触发的 newOpenGLContextCreated 再创建 Editor handle，
  // 避免与 GLView 的本地 projectM handle 共存导致 GLEW 全局状态互相干扰。
  milkdrop_renderer_suspended_ = true;
  milkdrop_preview_capture_pending_.store (false, std::memory_order_release);
  milkdrop_preview_capture_in_flight_.store (false, std::memory_order_release);

  if (openGLContext.isAttached()) {
    openGLContext.executeOnGLThread([this](juce::OpenGLContext&) {
      // 只销毁 Editor 侧 Milkdrop 资源；直渲染模块的 VBO/FBO/shader 必须保留
      // （它们仍在 Editor GL 上下文里渲染，误删会导致残影/卡死）。
      destroyMilkdropEditorResources();
    }, true);
  }

  // Windows/GLEW：Editor handle 已销毁（若存在）。无论 Editor GL 是否 attached
  // 都必须彻底重载 projectM/GLEW DLL，让进程全局的 GL 函数指针表归零。否则
  // GLView 本地上下文再 create 时，projectM 内部仍残留 Editor HGLRC 的旧指针：
  //   · framebuffer 0 直接渲染碰巧兼容，所以"默认参数"正常；
  //   · 渲染到自定义 FBO（scale_fbo_）时 glBindFramebuffer 指向旧上下文，
  //     静默失败 → scale_fbo_ 全黑 → 后处理对黑纹理做偏移/反相，表现为纯色/纯黑/纯白。
  // 这正是"脱离模式下修改任意参数后画面异常"的根因。
#if defined(_WIN32)
  projectm_api::Api::instance().reload();
#endif
}

void Y2KmeterAudioProcessorEditor::ResumeMilkdropEditorRendererAfterFloating() {
  // 解除挂起：dock 回嵌入态后允许恢复 Editor renderer（可能重新创建 handle）。
  milkdrop_renderer_suspended_ = false;
  milkdrop_has_module_in_editor_.store (true, std::memory_order_release);

  if (editorBeingDestructed || !openGLContext.isAttached()) return;

  openGLContext.executeOnGLThread([this](juce::OpenGLContext&) {
    if (!editorBeingDestructed
        && !milkdrop_renderer_suspended_.load (std::memory_order_acquire)
        && milkdrop_has_module_in_editor_.load (std::memory_order_acquire)
        && !milkdrop_render_ready_.load (std::memory_order_acquire)
        && milkdrop_pm_handle_ == nullptr)
      initMilkdropEditorResources();
  }, false);
  RequestGlFrame();
}

// ----------------------------------------------------------
// RequestGlFrame —— 只驱动 GL 出帧，不标脏组件层
//   · 嵌入态 Milkdrop 的内容由 Editor GL 渲染，而 Editor 的 OpenGLContext
//     是 setContinuousRepainting(false)：没有组件脏区就不出帧。
//     整个界面只剩 Milkdrop 一块时，组件层唯一的重绘来源是 GLView 的
//     30Hz 兜底 Timer → FPS 标签被钉在 30（外网反馈）。
//   · triggerRepaint() 会置 pendingRender，GL 线程照常跑 renderOpenGL；
//     组件层没有脏区时 paintComponent 的 invalid 为空，不会重新光栅化，
//     所以这里比 repaint()（整块内容区重绘）便宜得多。
// ----------------------------------------------------------
void Y2KmeterAudioProcessorEditor::RequestGlFrame()
{
  if (editorBeingDestructed
      || mainWindowHiddenInTray_
      || powerThrottleMode_ == y2k::standalone::PowerThrottleMode::frozen
      || !openGLContext.isAttached())
    return;

  // 全平台（macOS 补丁 0005/0008 + 非 macOS 补丁 0010）：与组件重绘合并到下一次
  //   显示器刷新（macOS CVDisplayLink / Win performFrameDispatch flush）统一出帧。
  openGLContext.triggerRepaintPacedToDisplay();
}

void Y2KmeterAudioProcessorEditor::RescanMilkdropPresetPaths() {
  const bool useLike = milkdrop_use_like_library_.load();
  auto presetsDir = useLike
                        ? FindMilkdropLikeDir()
                        : FindMilkdropAssetsDir("milkdrop_presets");
  Y2K_LOG("[Rescan] useLike=" + juce::String(useLike ? 1 : 0)
          + " dir=" + presetsDir.getFullPathName()
          + " exists=" + juce::String(presetsDir.exists() ? 1 : 0));

  // 磁盘 IO 全部在锁外完成；最后一次性 swap 进成员表。
  //   旧写法是"先 clear 再逐个 add"，而消息线程此刻可能正在读这张表
  //   （预设名 / 总数 / 收藏按钮）→ 读到"清空到一半"的 StringArray。
  juce::StringArray newPaths;
  if (presetsDir.isDirectory()) {
    newPaths.ensureStorageAllocated (useLike ? 128 : 10240);
    for (const auto& entry : juce::RangedDirectoryIterator (
             presetsDir, false, "*.milk", juce::File::findFiles))
      newPaths.add (entry.getFile().getFullPathName());
    newPaths.sort(false);
  }

  std::vector<uint32_t> newTags;
  newTags.reserve (static_cast<size_t> (newPaths.size()));
  for (int i = 0; i < newPaths.size(); ++i)
    newTags.push_back (y2k::milkdrop::resolvePresetTagsForPath (newPaths[i].toStdString()));

  int count = 0;
  {
    const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
    milkdrop_preset_paths_.swapWith (newPaths);
    milkdrop_preset_tags_.swap (newTags);
    milkdrop_scanned_use_like_ = useLike;
    count = milkdrop_preset_paths_.size();
  }

  // 诊断：扫的是哪个目录、扫到几个预设。
  //   presets=0 时后续 LoadMilkdropPresetInternal 会早退（projectM 无预设 → 全黑），
  //   这是"启动就纯黑、且只有重建模块/重启才会变"的第一嫌疑人。
  Y2K_DIAG ("MD", juce::String ("rescan useLike=")
                        + (useLike ? "1" : "0")
                        + " dir=" + presetsDir.getFullPathName()
                        + " exists=" + (presetsDir.exists() ? "1" : "0")
                        + " count=" + juce::String (count)
                        + (count == 0
                               ? y2k::diag::u8 ("  << 空库！后续会渲染纯黑")
                               : juce::String()));
}

void Y2KmeterAudioProcessorEditor::SetMilkdropUseLikeLibrary(bool use_like) {
  milkdrop_use_like_library_.store(use_like);
  processor.setSavedMilkdropUseLikeLibrary(use_like);
  // 注：use_like_library 不再是宿主自动化参数，无需 push。
}

void Y2KmeterAudioProcessorEditor::ToggleMilkdropLibraryState() {
  // UI 线程：翻转收藏库标志并持久化。不触发 Editor GL 线程消费。
  SetMilkdropUseLikeLibrary(!milkdrop_use_like_library_.load());
}

void Y2KmeterAudioProcessorEditor::RequestMilkdropToggleLibrary() {
  // UI 线程：翻转收藏库状态，然后入队异步切换请求，由 GL 线程消费
  // （重扫 + 恢复到切换后库之前记录的预设）。
  ToggleMilkdropLibraryState();
  milkdrop_requested_library_toggle_.store(true);
  RequestGlFrame();
}

void Y2KmeterAudioProcessorEditor::RequestMilkdropUnlinkReload() {
  // UI 线程：取消收藏后入队重扫请求，由 GL 线程消费。
  milkdrop_requested_rescan_.store(true);
  RequestGlFrame();
}

bool Y2KmeterAudioProcessorEditor::HasMilkdropLikedPresets() const {
  juce::File likeDir = FindMilkdropLikeDir();
  if (!likeDir.isDirectory())
    return false;
  return likeDir.findChildFiles(juce::File::findFiles, false, "*.milk").size() > 0;
}

juce::String Y2KmeterAudioProcessorEditor::GetMilkdropCurrentPresetFilePath() const {
  // UI 线程：索引取原子镜像，路径走加锁访问器（GL 线程可能正在重扫）。
  // 若异步全量扫描尚未落盘，兜底返回首帧快速加载的预设路径。
  const juce::String p = MilkdropPresetPathAt (milkdrop_current_preset_ui_.load());
  if (p.isNotEmpty())
    return p;
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  return milkdrop_loaded_preset_path_;
}

bool Y2KmeterAudioProcessorEditor::loadMilkdropPresetPathInternal (
    const juce::String& path, int displayIdx, int displayTotal) {
  const bool dOn = Y2K_DIAG_ENABLED();

  if (milkdrop_pm_handle_ == nullptr) {
    if (dOn)
      Y2K_DIAG ("MD", "loadPreset SKIP: handle=null（projectM 未创建）");
    return false;
  }
  if (path.isEmpty()) {
    if (dOn)
      Y2K_DIAG ("MD", juce::String ("loadPreset SKIP: path empty idx=")
                            + juce::String (displayIdx));
    return false;
  }

  auto& api = projectm_api::Api::instance();
  if (api.hasLoadPresetData()) {
    juce::File f(path);
    if (f.existsAsFile()) {
      auto data = f.loadFileAsString().toStdString();
      const auto rawBytes = data.size();
      // 注入 wave 样式覆盖（wave_mode/x/y/r/g/b/a/...），启用时才生效。
      data = ApplyWaveParamsToPresetText(data, GetMilkdropWaveState());
      if (dOn)
        Y2K_DIAG ("MD", juce::String ("loadPreset data idx=")
                              + juce::String (displayIdx) + "/"
                              + juce::String (displayTotal)
                              + " bytes=" + juce::String ((int) rawBytes)
                              + " injected=" + juce::String ((int) data.size() - (int) rawBytes)
                              + " file=" + f.getFileName());
      api.loadPresetData(milkdrop_pm_handle_, data, true);
      {
        const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
        milkdrop_loaded_preset_path_ = path;
      }
      return true;
    } else if (dOn) {
      // 文件不见了：projectM 保持旧预设（或黑），但界面上仍然显示这个名字
      Y2K_DIAG ("MD", juce::String ("loadPreset SKIP: file missing → ") + path);
    }
    return false;
  }

  if (dOn)
    Y2K_DIAG ("MD", juce::String ("loadPreset file idx=")
                          + juce::String (displayIdx) + "/"
                          + juce::String (displayTotal)
                          + " file=" + path.fromLastOccurrenceOf("/", false, false));
  const auto fsPath = projectm_api::toProjectMFilesystemPath (path.toRawUTF8());
  api.loadPresetFile(milkdrop_pm_handle_, fsPath.c_str(), true);
  {
    const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
    milkdrop_loaded_preset_path_ = path;
  }
  return true;
}

void Y2KmeterAudioProcessorEditor::LoadMilkdropPresetInternal() {
  const bool dOn = Y2K_DIAG_ENABLED();

  if (milkdrop_pm_handle_ == nullptr) {
    if (dOn)
      Y2K_DIAG ("MD", "loadPreset SKIP: handle=null（projectM 未创建）");
    return;
  }
  const int total = MilkdropPresetCount();
  if (milkdrop_current_preset_ < 0 || milkdrop_current_preset_ >= total) {
    if (dOn)
      Y2K_DIAG ("MD", juce::String ("loadPreset SKIP: idx=")
                            + juce::String (milkdrop_current_preset_)
                            + " total=" + juce::String (total)
                            + " likeLib=" + (milkdrop_use_like_library_.load() ? "1" : "0")
                            + y2k::diag::u8 (" → 无有效预设（projectM 会渲染纯黑且不会自愈）"));
    return;
  }

  const juce::String path = MilkdropPresetPathAt (milkdrop_current_preset_);
  loadMilkdropPresetPathInternal (path, milkdrop_current_preset_, total);
}

// ---- Bridge APIs（供 MilkdropModule 调用）----

void Y2KmeterAudioProcessorEditor::PushMilkdropPcm(
    const float* interleaved_lr, unsigned int frame_count) {
  std::lock_guard<std::mutex> lock(milkdrop_pcm_mutex_);
  milkdrop_pending_pcm_.assign(interleaved_lr,
                               interleaved_lr + frame_count * 2);
  milkdrop_pending_frames_ = frame_count;
}

void Y2KmeterAudioProcessorEditor::RequestMilkdropPresetDelta(int delta) {
  if (isMilkdropExportBusy()) return;
  milkdrop_requested_preset_delta_.fetch_add(delta);
  RequestGlFrame();
}

void Y2KmeterAudioProcessorEditor::RequestMilkdropPresetJump(int index) {
  if (isMilkdropExportBusy()) return;
  milkdrop_requested_preset_jump_.store(index);
  RequestGlFrame();
}

bool Y2KmeterAudioProcessorEditor::RequestMilkdropPresetByFileName(const juce::String& fileName) {
  if (isMilkdropExportBusy()) return false;
  const auto clean = fileName.trim();
  if (! y2k::preset::isSafeMilkdropPresetFileName (clean))
    return false;

  const auto builtInDir = FindMilkdropAssetsDir ("milkdrop_presets");
  if (! builtInDir.isDirectory() || ! builtInDir.getChildFile (clean).existsAsFile())
    return false;

  if (milkdrop_use_like_library_.load (std::memory_order_acquire))
  {
    SetMilkdropUseLikeLibrary (false);
    milkdrop_requested_rescan_.store (true, std::memory_order_release);
  }
  {
    const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
    milkdrop_requested_preset_filename_ = clean;
  }
  milkdrop_has_requested_filename_.store (true, std::memory_order_release);
  RequestGlFrame();
  return true;
}

void Y2KmeterAudioProcessorEditor::RequestMilkdropPresetRandom() {
  if (isMilkdropExportBusy()) return;
  milkdrop_requested_preset_random_.store(true);
  RequestGlFrame();
}

juce::String Y2KmeterAudioProcessorEditor::GetMilkdropError() const {
  // UI 线程读、GL 线程写 → 加锁取一份拷贝
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  return milkdrop_error_;
}

// ---- 预设表的加锁访问器（UI 线程与 GL 线程都可调用）----

int Y2KmeterAudioProcessorEditor::MilkdropPresetCount() const {
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  return milkdrop_preset_paths_.size();
}

juce::String Y2KmeterAudioProcessorEditor::MilkdropPresetPathAt (int index) const {
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  if (index < 0 || index >= milkdrop_preset_paths_.size())
    return {};
  return milkdrop_preset_paths_[index];
}

void Y2KmeterAudioProcessorEditor::SetMilkdropError (const std::string& e) {
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  milkdrop_error_ = e;
}

HostPlayheadSnapshot Y2KmeterAudioProcessorEditor::getHostPlayheadSnapshot()
    const noexcept {
  return processor.getHostPlayheadSnapshot();
}

int Y2KmeterAudioProcessorEditor::GetMilkdropCurrentPresetIndex()
    const noexcept {
  const int live = milkdrop_current_preset_ui_.load();
  if (live >= 0)
    return live;
  return mainWindowHiddenInTray_ ? preTrayMilkdropPresetIndex_ : -1;
}

int Y2KmeterAudioProcessorEditor::GetMilkdropTotalPresets() const noexcept {
  return MilkdropPresetCount();
}

void Y2KmeterAudioProcessorEditor::SetMilkdropPresetFilter (uint32_t tagMask, bool matchAll)
{
  milkdrop_filter_mask_.store (tagMask & y2k::milkdrop::kAllPresetTagsMask, std::memory_order_release);
  milkdrop_filter_match_all_.store (matchAll, std::memory_order_release);
}

int Y2KmeterAudioProcessorEditor::GetMilkdropFilteredPresetCount() const
{
  const uint32_t mask     = milkdrop_filter_mask_.load (std::memory_order_acquire);
  const bool     matchAll = milkdrop_filter_match_all_.load (std::memory_order_acquire);
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  if (mask == 0u)
    return milkdrop_preset_paths_.size();
  return y2k::milkdrop::countFilteredPresets (milkdrop_preset_tags_, mask, matchAll);
}

int Y2KmeterAudioProcessorEditor::GetMilkdropCurrentFilteredPosition() const
{
  const int      cur      = GetMilkdropCurrentPresetIndex();
  const uint32_t mask     = milkdrop_filter_mask_.load (std::memory_order_acquire);
  const bool     matchAll = milkdrop_filter_match_all_.load (std::memory_order_acquire);
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  if (mask == 0u)
    return (cur >= 0 && cur < milkdrop_preset_paths_.size()) ? cur : -1;
  return y2k::milkdrop::rawIndexToFilteredPosition (milkdrop_preset_tags_, cur, mask, matchAll);
}

int Y2KmeterAudioProcessorEditor::ResolveMilkdropFilteredSlotToRawIndex (int filteredSlot) const
{
  const uint32_t mask     = milkdrop_filter_mask_.load (std::memory_order_acquire);
  const bool     matchAll = milkdrop_filter_match_all_.load (std::memory_order_acquire);
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  if (mask == 0u)
  {
    const int n = milkdrop_preset_paths_.size();
    return (n <= 0) ? -1 : juce::jlimit (0, n - 1, filteredSlot);
  }
  return y2k::milkdrop::filteredPositionToRawIndex (milkdrop_preset_tags_, filteredSlot, mask, matchAll);
}

uint32_t Y2KmeterAudioProcessorEditor::GetMilkdropCurrentPresetTags() const
{
  const int cur = GetMilkdropCurrentPresetIndex();
  juce::String fallbackPath;
  {
    const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
    if (cur >= 0 && static_cast<size_t> (cur) < milkdrop_preset_tags_.size())
      return milkdrop_preset_tags_[static_cast<size_t> (cur)];
    if (cur >= 0 && cur < milkdrop_preset_paths_.size())
      fallbackPath = milkdrop_preset_paths_[cur];
    else
      fallbackPath = milkdrop_loaded_preset_path_;
  }
  return fallbackPath.isNotEmpty()
             ? y2k::milkdrop::resolvePresetTagsForPath (fallbackPath.toStdString())
             : 0u;
}

int Y2KmeterAudioProcessorEditor::StepMilkdropFilteredPresetIndex (int fromRawIndex, int delta) const
{
  const uint32_t mask     = milkdrop_filter_mask_.load (std::memory_order_acquire);
  const bool     matchAll = milkdrop_filter_match_all_.load (std::memory_order_acquire);
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  if (mask == 0u)
    return y2k::milkdrop::wrapPresetIndex (fromRawIndex, delta, milkdrop_preset_paths_.size());
  return y2k::milkdrop::stepFilteredPresetIndex (milkdrop_preset_tags_, fromRawIndex, delta, mask, matchAll);
}

int Y2KmeterAudioProcessorEditor::PickRandomMilkdropFilteredPresetIndex (int fromRawIndex) const
{
  const uint32_t mask     = milkdrop_filter_mask_.load (std::memory_order_acquire);
  const bool     matchAll = milkdrop_filter_match_all_.load (std::memory_order_acquire);
  const std::size_t seed  = static_cast<std::size_t> (juce::Random::getSystemRandom().nextInt (0x7fffffff));
  const std::lock_guard<std::mutex> lock (milkdrop_state_mutex_);
  if (mask == 0u)
  {
    const int n = milkdrop_preset_paths_.size();
    if (n <= 0) return -1;
    if (n == 1) return 0;
    const bool validCur = (fromRawIndex >= 0 && fromRawIndex < n);
    const int span = validCur ? (n - 1) : n;
    int next = static_cast<int> (seed % static_cast<std::size_t> (span));
    if (validCur && next >= fromRawIndex)
      ++next;
    return next;
  }
  return y2k::milkdrop::pickRandomFilteredPresetIndex (milkdrop_preset_tags_, fromRawIndex, mask, matchAll, seed);
}

juce::String Y2KmeterAudioProcessorEditor::GetMilkdropCurrentPresetName()
    const {
  const juce::String path = GetMilkdropCurrentPresetFilePath();
  if (path.isEmpty())
    return {};
  return path.fromLastOccurrenceOf("/", false, false)
             .fromLastOccurrenceOf("\\", false, false)
             .upToLastOccurrenceOf(".milk", false, false);
}

int64_t Y2KmeterAudioProcessorEditor::GetMilkdropLastPresetSwitchTimeMs()
    const noexcept {
  return milkdrop_last_preset_switch_ms_.load();
}

void Y2KmeterAudioProcessorEditor::RequestMilkdropRenderScale() {
  // 循环 1 → 2 → 4 → 1
  int s = milkdrop_render_scale_;
  s = (s == 1) ? 2 : (s == 2) ? 4 : 1;
  milkdrop_render_scale_ = s;
}

void Y2KmeterAudioProcessorEditor::updateMilkdropAutoRenderScale (double projectMFrameMs)
{
  // 只在"本帧真的渲染了 projectM"时调用（跳过节流的帧传 0，直接忽略）。
  //
  // 现场实测（Intel Iris Plus / 预设在 1528x1082）：单帧 60ms 里 projectM 自己
  //   占 53ms，且**与 FBO 分辨率完全无关**（降到 382x270 仍是 53ms）。采样栈显示
  //   81% 的 GL 线程时间在 PerPixelMesh::CalculateMesh → projectm_eval_code_execute
  //   —— projectM 用解释器在 CPU 上按网格顶点逐条跑预设的 per_pixel_* 公式，
  //   128x80 网格 = 10240 次/帧。所以真正的杠杆是**网格尺寸**，不是像素数。
  //   降到 32x20（=projectM/milkdrop 默认）≈ 1/16 的 CPU 工作量。
  if (projectMFrameMs <= 0.0)
    return;

  constexpr double kBudgetMs = 1000.0 / 60.0;          // projectM 节流帧率对应的一帧时间
  constexpr double kSlowMs   = kBudgetMs * 1.6;        // ≈26.7ms：连着这么慢就是扛不住
  constexpr double kFastMs   = kBudgetMs * 0.5;        // ≈8.3ms：连续大幅富余才升回清晰度

  milkdrop_render_ms_ema_ = (milkdrop_render_ms_ema_ <= 0.0)
                                ? projectMFrameMs
                                : milkdrop_render_ms_ema_ * 0.8 + projectMFrameMs * 0.2;

  // 刚切完档的几帧包含网格/FBO 重建尖峰，只采样不动作。
  if (milkdrop_scale_grace_ > 0)
  {
    --milkdrop_scale_grace_;
    return;
  }

  if (milkdrop_render_ms_ema_ > kSlowMs)
  {
    milkdrop_fast_frames_ = 0;
    if (milkdrop_quality_level_ < kMilkdropQualityLevels - 1 && ++milkdrop_slow_frames_ >= 15)
    {
      milkdrop_slow_frames_ = 0;
      milkdrop_scale_grace_ = 8;
      applyMilkdropQualityLevel (milkdrop_quality_level_ + 1, milkdrop_render_ms_ema_);
    }
  }
  else if (milkdrop_quality_level_ > 0 && milkdrop_render_ms_ema_ < kFastMs)
  {
    milkdrop_slow_frames_ = 0;
    if (++milkdrop_fast_frames_ >= 240)   // 约 4s 连续富余才升档，避免来回抖
    {
      milkdrop_fast_frames_ = 0;
      milkdrop_scale_grace_ = 8;
      applyMilkdropQualityLevel (milkdrop_quality_level_ - 1, milkdrop_render_ms_ema_);
    }
  }
  else
  {
    milkdrop_slow_frames_ = 0;
    milkdrop_fast_frames_ = 0;
  }
}

void Y2KmeterAudioProcessorEditor::applyMilkdropQualityLevel (int level, double measuredMs)
{
  level = juce::jlimit (0, kMilkdropQualityLevels - 1, level);
  if (level == milkdrop_quality_level_)
    return;

  milkdrop_quality_level_     = level;
  milkdrop_auto_render_scale_ = kMilkdropQualityLadder[level].fboScale;

  auto& api = projectm_api::Api::instance();
  if (milkdrop_pm_handle_ != nullptr && api.isAvailable())
    api.setMeshSize (milkdrop_pm_handle_,
                     (size_t) kMilkdropQualityLadder[level].meshW,
                     (size_t) kMilkdropQualityLadder[level].meshH);

  Y2K_DIAG ("MD", "quality level -> " + juce::String (level)
           + " (mesh " + juce::String (kMilkdropQualityLadder[level].meshW) + "x"
           + juce::String (kMilkdropQualityLadder[level].meshH)
           + ", fbo 1/" + juce::String (kMilkdropQualityLadder[level].fboScale)
           + ", measured " + juce::String (measuredMs, 1) + "ms/frame)");
}

void Y2KmeterAudioProcessorEditor::updateMilkdropExportQuality (double frameMs, int exportFps)
{
  // 导出帧同样死在 projectM 的解释器上（与渲染尺寸无关），所以在导出期间单独按
  //   实测耗时降网格档位：不改 live 画质档位，导出结束后恢复。
  if (frameMs <= 0.0 || milkdrop_pm_handle_ == nullptr)
    return;

  auto& api = projectm_api::Api::instance();
  if (! api.isAvailable())
    return;

  if (milkdrop_export_quality_level_ < 0)
    milkdrop_export_quality_level_ = juce::jlimit (0, kMilkdropQualityLevels - 1, milkdrop_quality_level_);

  milkdrop_export_ms_ema_ = (milkdrop_export_ms_ema_ <= 0.0)
                                ? frameMs
                                : milkdrop_export_ms_ema_ * 0.7 + frameMs * 0.3;

  if (milkdrop_export_grace_ > 0)
  {
    --milkdrop_export_grace_;
    return;
  }

  // 预算：一帧的墙钟时间尽量别超过 50ms（60fps 导出 = 3 分钟歌约 10 分钟出片）。
  const double budget = juce::jmax (50.0, 1000.0 / (double) juce::jlimit (24, 120, exportFps));
  int lvl = milkdrop_export_quality_level_;

  if (milkdrop_export_ms_ema_ > budget && lvl < kMilkdropQualityLevels - 1)
  {
    milkdrop_export_fast_ = 0;
    if (++milkdrop_export_slow_ >= 3)
    {
      ++lvl;
      milkdrop_export_slow_ = 0;
      milkdrop_export_grace_ = 2;
      milkdrop_export_ms_ema_ = 0.0;
      api.setMeshSize (milkdrop_pm_handle_,
                       (size_t) kMilkdropQualityLadder[lvl].meshW,
                       (size_t) kMilkdropQualityLadder[lvl].meshH);
      Y2K_DIAG ("MD", "export mesh -> "
               + juce::String (kMilkdropQualityLadder[lvl].meshW) + "x"
               + juce::String (kMilkdropQualityLadder[lvl].meshH)
               + " (" + juce::String (frameMs, 0) + "ms/frame)");
    }
  }
  else if (lvl > 0 && milkdrop_export_ms_ema_ < budget * 0.35)
  {
    milkdrop_export_slow_ = 0;
    if (++milkdrop_export_fast_ >= 900)
    {
      --lvl;
      milkdrop_export_fast_ = 0;
      milkdrop_export_grace_ = 2;
      milkdrop_export_ms_ema_ = 0.0;
      api.setMeshSize (milkdrop_pm_handle_,
                       (size_t) kMilkdropQualityLadder[lvl].meshW,
                       (size_t) kMilkdropQualityLadder[lvl].meshH);
    }
  }
  else
  {
    milkdrop_export_slow_ = 0;
    milkdrop_export_fast_ = 0;
  }

  milkdrop_export_quality_level_ = lvl;
}

void Y2KmeterAudioProcessorEditor::SetMilkdropVisualState(const MilkdropVisualState& state) {
  if (state.follow_theme)
    MilkdropTintPass::refreshActiveThemeGradeFromUi();
  {
    std::lock_guard<std::mutex> lock(milkdrop_visual_mutex_);
    milkdrop_visual_state_ = state;
  }
  // 通知 GL 线程：状态变了，下一帧必须重算后处理（否则会被 60fps 节流跳过）。
  milkdrop_visual_version_.fetch_add(1, std::memory_order_relaxed);
  // 同步写回 Processor，作为 host state 顶层属性持久化（关闭→重开复原）。
  processor.setSavedMilkdropVisualState(state);
  // UI 改了视觉状态 → 回写宿主参数，保持参数与渲染一致（Standalone 下空操作）。
  pushMilkdropAutomationParams();
}

MilkdropVisualState Y2KmeterAudioProcessorEditor::GetMilkdropVisualState() const {
  std::lock_guard<std::mutex> lock(milkdrop_visual_mutex_);
  return milkdrop_visual_state_;
}

void Y2KmeterAudioProcessorEditor::SetMilkdropWaveState(const MilkdropWaveState& state) {
  {
    std::lock_guard<std::mutex> lock(milkdrop_wave_mutex_);
    milkdrop_wave_state_ = state;
  }
  processor.setSavedMilkdropWaveState(state);
  // UI 改了波形状态 → 回写宿主参数（Standalone 下空操作）。
  pushMilkdropAutomationParams();
}

MilkdropWaveState Y2KmeterAudioProcessorEditor::GetMilkdropWaveState() const {
  std::lock_guard<std::mutex> lock(milkdrop_wave_mutex_);
  return milkdrop_wave_state_;
}

// ==========================================================
// 宿主自动化参数 ↔ Milkdrop 渲染状态 双向同步（插件宿主形态）
//
//   · pullMilkdropAutomationParams：宿主（CC/automation）→ 渲染。
//     在 timerCallback 里 10Hz 轮询；参数值 ≠ 渲染状态 → 应用参数。
//   · pushMilkdropAutomationParams：渲染 → 宿主。
//     在 SetMilkdropVisualState / SetMilkdropWaveState /
//     SetMilkdropUseLikeLibrary 里调用；渲染状态 ≠ 参数 → 回写参数。
//
//   方向判断：pull 只在"参数 != 状态"时把参数写进状态；push 只在
//   "状态 != 参数"时把状态写进参数。二者互为镜像且幂等，不会形成循环：
//   · UI 改状态 → push 让参数=状态 → 下次 pull 无差异；
//   · 宿主改参数 → pull 让状态=参数 → 途中触发的 push 无差异。
//
//   · auto_mode / auto_interval：双向（宿主↔UI）。UI 修改后 MilkdropModule
//     会调 push 回写宿主参数，pull 只在参数 ≠ 状态时把参数写进模块状态。
//   · preset_next/prev/random：开关型，只做 off→on 上升沿触发一次动作。
//
//   仅插件宿主形态（isPluginHost）生效：Standalone 无宿主参数，各函数在
//   开头直接返回，避免无意义的参数树读写。
// ==========================================================

bool Y2KmeterAudioProcessorEditor::applyVisualAndWaveFromHostParams()
{
    if (! isPluginHost)
        return false;   // Standalone 无宿主参数，无需同步。

    // 只把宿主的 color / effects / tweak / wave 参数应用到渲染状态。
    //   · 不刷新 UI 控件（refreshStateFromEditor 由 10Hz pull 兜底）；
    //   · 不处理 auto / preset（离散操作，10Hz pull 足够）；
    //   · 调用方须已置 pullingParams_ = true（listener 回调 / pull 内部都会设置），
    //     以抑制 SetMilkdrop*State 内部的 push 反向覆盖宿主参数。
    auto& apvts = processor.getApvts();
    bool anyChanged = false;

    // ---- 1. Visual state（color + effects + tweak offset）----
    {
        auto vs = GetMilkdropVisualState();
        bool changed = false;

        auto f = [&](float& field, float v) {
            if (std::fabs (field - v) > 1e-6f) { field = v; changed = true; }
        };

        f (vs.tint_r,     apvts.getRawParameterValue (MilkdropParams::kTintR)->load());
        f (vs.tint_g,     apvts.getRawParameterValue (MilkdropParams::kTintG)->load());
        f (vs.tint_b,     apvts.getRawParameterValue (MilkdropParams::kTintB)->load());
        f (vs.brightness, apvts.getRawParameterValue (MilkdropParams::kBrightness)->load());
        if (auto* ft = apvts.getRawParameterValue (MilkdropParams::kFollowTheme))
        {
            const bool v = ft->load() >= 0.5f;
            if (vs.follow_theme != v) { vs.follow_theme = v; changed = true; }
        }

        for (const auto& def : GetMilkdropEffectDefs())
        {
            if (! def.implemented) continue;
            auto* p = apvts.getRawParameterValue (MilkdropParams::fxId (def));
            if (p == nullptr) continue;
            const bool v = p->load() >= 0.5f;
            if (def.get (vs) != v) { def.set (vs, v); changed = true; }
        }

        static const char* kOffIds[MilkdropVisualOffsetState::kParamCount] = {
            MilkdropParams::kTweakZoom, MilkdropParams::kTweakRot,  MilkdropParams::kTweakWarp,
            MilkdropParams::kTweakDx,   MilkdropParams::kTweakDy,   MilkdropParams::kTweakSx,
            MilkdropParams::kTweakSy,
        };
        for (int i = 0; i < MilkdropVisualOffsetState::kParamCount; ++i)
            f (vs.offset.value[i], apvts.getRawParameterValue (kOffIds[i])->load());

        static const char* kIntIds[MilkdropVisualOffsetState::kIntParamCount] = {
            MilkdropParams::kTweakKaleido, MilkdropParams::kTweakFoldX, MilkdropParams::kTweakFoldY,
        };
        for (int i = 0; i < MilkdropVisualOffsetState::kIntParamCount; ++i)
        {
            const int v = juce::roundToInt (apvts.getRawParameterValue (kIntIds[i])->load());
            if (v != vs.offset.ivalue[i]) { vs.offset.ivalue[i] = v; changed = true; }
        }

        if (changed)
        {
            SetMilkdropVisualState (vs);
            anyChanged = true;
        }
    }

    // ---- 2. Wave state ----
    {
        auto ws = GetMilkdropWaveState();
        bool changed = false;

        auto f = [&](float& field, float v) {
            if (std::fabs (field - v) > 1e-6f) { field = v; changed = true; }
        };
        auto b = [&](bool& field, float v) {
            const bool nv = v >= 0.5f; if (field != nv) { field = nv; changed = true; }
        };
        auto i = [&](int& field, float v) {
            const int nv = juce::roundToInt (v); if (field != nv) { field = nv; changed = true; }
        };

        b (ws.enabled,  apvts.getRawParameterValue (MilkdropParams::kWaveEnabled)->load());
        i (ws.mode,     apvts.getRawParameterValue (MilkdropParams::kWaveMode)->load());
        f (ws.x,        apvts.getRawParameterValue (MilkdropParams::kWaveX)->load());
        f (ws.y,        apvts.getRawParameterValue (MilkdropParams::kWaveY)->load());
        f (ws.r,        apvts.getRawParameterValue (MilkdropParams::kWaveR)->load());
        f (ws.g,        apvts.getRawParameterValue (MilkdropParams::kWaveG)->load());
        f (ws.b,        apvts.getRawParameterValue (MilkdropParams::kWaveB)->load());
        f (ws.a,        apvts.getRawParameterValue (MilkdropParams::kWaveA)->load());
        f (ws.mystery,  apvts.getRawParameterValue (MilkdropParams::kWaveMystery)->load());
        b (ws.usedots,  apvts.getRawParameterValue (MilkdropParams::kWaveDots)->load());
        b (ws.thick,    apvts.getRawParameterValue (MilkdropParams::kWaveThick)->load());
        b (ws.additive, apvts.getRawParameterValue (MilkdropParams::kWaveAdditive)->load());
        b (ws.brighten, apvts.getRawParameterValue (MilkdropParams::kWaveBrighten)->load());

        if (changed)
        {
            SetMilkdropWaveState (ws);
            milkdrop_requested_wave_reload_.store (true, std::memory_order_release);
            RequestGlFrame();
            if (workspace != nullptr)
            {
                for (int mi = 0; mi < workspace->getNumModules(); ++mi)
                    if (auto* md = dynamic_cast<MilkdropModule*> (workspace->getModule (mi)))
                    {
                       #if JUCE_MAC
                        md->reloadCurrentPresetForWave();
                       #else
                        if (md->isFloating())
                            md->reloadCurrentPresetForWave();
                       #endif
                    }
            }
            for (auto& wnd : floatingWindows_)
                if (wnd != nullptr)
                    if (auto* md = dynamic_cast<MilkdropModule*> (wnd->getHostedModule()))
                        md->reloadCurrentPresetForWave();
            anyChanged = true;
        }
    }

    return anyChanged;
}

void Y2KmeterAudioProcessorEditor::pullMilkdropAutomationParams()
{
    if (! isPluginHost)
        return;   // Standalone 无宿主参数，无需同步。
    if (isMilkdropExportBusy())
        return;   // 视频导出锁定期间，阻止宿主自动化切换预设或修改轮播状态。

    pullingParams_ = true;   // 抑制 pull 过程中 SetMilkdrop*State 内部触发的 push
    auto& apvts = processor.getApvts();

    // 从 workspace 或浮窗中找到唯一的 MilkdropModule。
    MilkdropModule* md = nullptr;
    if (workspace != nullptr)
        for (int i = 0; i < workspace->getNumModules(); ++i)
            if (auto* m = dynamic_cast<MilkdropModule*> (workspace->getModule (i)))
            { md = m; break; }
    if (md == nullptr)
        for (auto& wnd : floatingWindows_)
            if (wnd != nullptr)
                if (auto* m = dynamic_cast<MilkdropModule*> (wnd->getHostedModule()))
                { md = m; break; }

    // ---- 1+2. Visual + Wave 状态（color/effects/tweak/wave）----
    //   复用 applyVisualAndWaveFromHostParams（listener 高频也用它），
    //   pull 此处仅作为 10Hz 兜底 + 借机刷新二级面板控件。
    if (applyVisualAndWaveFromHostParams() && md != nullptr)
        md->refreshStateFromEditor();   // 刷新二级面板控件

    // ---- 3. Auto（模块级，双向：UI 改后 push 回写参数）----
    if (md != nullptr)
    {
        const bool autoParam = apvts.getRawParameterValue (MilkdropParams::kAutoMode)->load() >= 0.5f;
        if (autoParam != md->isAutoModeActive())
            md->setAutoModeEnabled (autoParam);

        const float interval = apvts.getRawParameterValue (MilkdropParams::kAutoInterval)->load();
        if (std::fabs (interval - md->getAutoIntervalSeconds()) > 1e-5f)
            md->applyAutoInterval (interval);

        const auto trigMode = clampMilkdropAutoTriggerMode (
            juce::roundToInt (apvts.getRawParameterValue (MilkdropParams::kAutoTriggerMode)->load()));
        const bool beatMode = apvts.getRawParameterValue (MilkdropParams::kAutoBeatMode)->load() >= 0.5f;
        if (trigMode != md->getAutoTriggerMode())
            md->setAutoTriggerMode (trigMode, false);
        else if (beatMode != md->isAutoBeatMode())
            md->setAutoBeatMode (beatMode);

        const int beats = juce::roundToInt (apvts.getRawParameterValue (MilkdropParams::kAutoBeats)->load());
        if (beats != md->getAutoBeats())
            md->setAutoBeats (beats);

        const float dropSens = apvts.getRawParameterValue (MilkdropParams::kAutoDropSens)->load();
        if (std::fabs (dropSens - md->getAutoDropSensitivity()) > 1e-5f)
            md->setAutoDropSensitivity (dropSens);

        const int kicks = juce::roundToInt (apvts.getRawParameterValue (MilkdropParams::kAutoKickCount)->load());
        if (kicks != md->getAutoKickCount())
            md->setAutoKickCount (kicks);

        const float songGap = apvts.getRawParameterValue (MilkdropParams::kAutoSongGap)->load();
        if (std::fabs (songGap - md->getAutoSongGapSeconds()) > 1e-5f)
            md->setAutoSongGapSeconds (songGap);

        const bool seq = apvts.getRawParameterValue (MilkdropParams::kAutoSequential)->load() >= 0.5f;
        if (seq != md->isAutoSequential())
            md->setAutoSequential (seq, false);

        const bool pauseSil = apvts.getRawParameterValue (MilkdropParams::kAutoPauseOnSilence)->load() >= 0.5f;
        if (pauseSil != md->isAutoPauseOnSilence())
            md->setAutoPauseOnSilence (pauseSil, false);
    }

    // ---- 4. 预设切换开关（宿主 off→on 触发一次，on→off 不触发）----
    {
        const bool next = apvts.getRawParameterValue (MilkdropParams::kPresetNext)->load() >= 0.5f;
        if (next && ! lastPresetNext_)  RequestMilkdropPresetDelta (+1);
        lastPresetNext_ = next;

        const bool prev = apvts.getRawParameterValue (MilkdropParams::kPresetPrev)->load() >= 0.5f;
        if (prev && ! lastPresetPrev_)  RequestMilkdropPresetDelta (-1);
        lastPresetPrev_ = prev;

        const bool rnd = apvts.getRawParameterValue (MilkdropParams::kPresetRandom)->load() >= 0.5f;
        if (rnd && ! lastPresetRandom_) RequestMilkdropPresetRandom();
        lastPresetRandom_ = rnd;
    }

    // 注：md_preset_index 不在此 pull（不做宿主 automation 绝对跳转），
    //   仅用于持久化：渲染索引变化时由 timerCallback 检测并 push 回写，
    //   初始化恢复由 Editor 构造末尾直接 RequestMilkdropPresetJump 完成。
    //   若在此 pull 会与"UI 切换预设后 push 回写"产生双向竞争，导致
    //   预设被跳回旧索引。

    pullingParams_ = false;
}

void Y2KmeterAudioProcessorEditor::pushMilkdropAutomationParams()
{
    if (! isPluginHost)
        return;   // Standalone 无宿主参数，无需同步。
    if (pullingParams_) return;   // pull 期间跳过，避免用未更新状态回滚宿主参数
    auto& apvts = processor.getApvts();

    auto setF = [&](juce::StringRef id, float value) {
        if (auto* p = apvts.getParameter (id))
        {
            const float normalized = p->convertTo0to1 (value);
            if (std::fabs (p->getValue() - normalized) > 1e-6f)
                p->setValueNotifyingHost (normalized);
        }
    };
    auto setB = [&](juce::StringRef id, bool v) {
        if (auto* p = apvts.getParameter (id))
        {
            const float target = v ? 1.0f : 0.0f;
            if (std::fabs (p->getValue() - target) > 1e-6f)
                p->setValueNotifyingHost (target);
        }
    };
    auto setI = [&](juce::StringRef id, int v) {
        if (auto* p = apvts.getParameter (id))
        {
            const float normalized = p->convertTo0to1 ((float) v);
            if (std::fabs (p->getValue() - normalized) > 1e-6f)
                p->setValueNotifyingHost (normalized);
        }
    };

    // ---- Visual state ----
    {
        auto vs = GetMilkdropVisualState();
        setF (MilkdropParams::kTintR,       vs.tint_r);
        setF (MilkdropParams::kTintG,       vs.tint_g);
        setF (MilkdropParams::kTintB,       vs.tint_b);
        setF (MilkdropParams::kBrightness,  vs.brightness);
        setB (MilkdropParams::kFollowTheme, vs.follow_theme);

        for (const auto& def : GetMilkdropEffectDefs())
            if (def.implemented)
                setB (MilkdropParams::fxId (def), def.get (vs));

        static const char* kOffIds[MilkdropVisualOffsetState::kParamCount] = {
            MilkdropParams::kTweakZoom, MilkdropParams::kTweakRot,  MilkdropParams::kTweakWarp,
            MilkdropParams::kTweakDx,   MilkdropParams::kTweakDy,   MilkdropParams::kTweakSx,
            MilkdropParams::kTweakSy,
        };
        for (int i = 0; i < MilkdropVisualOffsetState::kParamCount; ++i)
            setF (kOffIds[i], vs.offset.value[i]);

        static const char* kIntIds[MilkdropVisualOffsetState::kIntParamCount] = {
            MilkdropParams::kTweakKaleido, MilkdropParams::kTweakFoldX, MilkdropParams::kTweakFoldY,
        };
        for (int i = 0; i < MilkdropVisualOffsetState::kIntParamCount; ++i)
            setI (kIntIds[i], vs.offset.ivalue[i]);
    }

    // ---- Wave state ----
    {
        auto ws = GetMilkdropWaveState();
        setB (MilkdropParams::kWaveEnabled,  ws.enabled);
        setI (MilkdropParams::kWaveMode,     ws.mode);
        setF (MilkdropParams::kWaveX,        ws.x);
        setF (MilkdropParams::kWaveY,        ws.y);
        setF (MilkdropParams::kWaveR,        ws.r);
        setF (MilkdropParams::kWaveG,        ws.g);
        setF (MilkdropParams::kWaveB,        ws.b);
        setF (MilkdropParams::kWaveA,        ws.a);
        setF (MilkdropParams::kWaveMystery,  ws.mystery);
        setB (MilkdropParams::kWaveDots,     ws.usedots);
        setB (MilkdropParams::kWaveThick,    ws.thick);
        setB (MilkdropParams::kWaveAdditive, ws.additive);
        setB (MilkdropParams::kWaveBrighten, ws.brighten);
    }

    // ---- Auto（模块级）----
    {
        MilkdropModule* md = nullptr;
        if (workspace != nullptr)
            for (int i = 0; i < workspace->getNumModules(); ++i)
                if (auto* m = dynamic_cast<MilkdropModule*> (workspace->getModule (i)))
                { md = m; break; }
        if (md == nullptr)
            for (auto& wnd : floatingWindows_)
                if (wnd != nullptr)
                    if (auto* m = dynamic_cast<MilkdropModule*> (wnd->getHostedModule()))
                    { md = m; break; }
        if (md != nullptr)
        {
            setB (MilkdropParams::kAutoMode,           md->isAutoModeActive());
            setI (MilkdropParams::kAutoTriggerMode,    static_cast<int> (md->getAutoTriggerMode()));
            setF (MilkdropParams::kAutoInterval,       md->getAutoIntervalSeconds());
            setB (MilkdropParams::kAutoBeatMode,       md->isAutoBeatMode());
            setI (MilkdropParams::kAutoBeats,          md->getAutoBeats());
            setF (MilkdropParams::kAutoDropSens,       md->getAutoDropSensitivity());
            setI (MilkdropParams::kAutoKickCount,      md->getAutoKickCount());
            setF (MilkdropParams::kAutoSongGap,        md->getAutoSongGapSeconds());
            setB (MilkdropParams::kAutoSequential,     md->isAutoSequential());
            setB (MilkdropParams::kAutoPauseOnSilence, md->isAutoPauseOnSilence());
        }
    }

    // ---- 预设索引（持久化；-1 = 尚未加载，跳过以免覆盖宿主恢复值）----
    {
        const int idx = GetMilkdropCurrentPresetIndex();
        if (idx >= 0)
            setI (MilkdropParams::kPresetIndex, idx);
    }
}

// ============================================================================
// Steam Workshop 浏览器、脱敏快照打包、热应用与一键还原
// ============================================================================
y2k::preset::ThemeSnippet Y2KmeterAudioProcessorEditor::captureCurrentThemeSnippet() const
{
    y2k::preset::ThemeSnippet ts;
    ts.present            = true;
    ts.isCustom           = PinkXP::isCustomThemeActive();
    ts.themeId            = (int) PinkXP::getCurrentThemeId();
    ts.themeName          = ts.isCustom ? PinkXP::getCustomThemeName()
                                        : PinkXP::getCurrentTheme().displayName;
    ts.shareCode          = juce::String (PinkXP::getCurrentThemeSpec().shareCode());
    ts.skinId             = (int) PinkXP::getCurrentSkin();
    ts.includeSkin        = true;
    ts.transparentOpacity = PinkXP::getTransparentOpacity();

    const auto decor = PinkXP::getPresetDecor();
    ts.decorActive   = decor.active && ! ts.isCustom && decor.id == PinkXP::getCurrentThemeId();
    ts.presetPattern = ts.decorActive ? (int) decor.pattern : -1;
    ts.presetIcon    = ts.decorActive ? decor.titleIconIndex : -1;

    // 捕获背景模式（透明穿底出于防锁死安全自动降级为透明覆层）与 6 项元素保留掩码
    if (PinkXP::isGreenScreenBackdrop())
        ts.backdropHint = "green_screen";
    else if (PinkXP::isTransparentBackdrop())
        ts.backdropHint = "transparent";
    else
        ts.backdropHint = "normal";

    if (PinkXP::hasAnyBackdropVisibilityOverride())
    {
        const auto bv = PinkXP::getBackdropVisibility();
        ts.backdropVisMask = y2k::preset::packBackdropVisibilityMask (
            bv.appTitleBar, bv.bottomToolbar, bv.canvasBackdrop,
            bv.moduleChrome, bv.moduleBackplate, bv.moduleGuides);
    }
    return ts;
}

void Y2KmeterAudioProcessorEditor::applyThemeSnippet (const y2k::preset::ThemeSnippet& theme)
{
    if (! theme.present)
        return;

    y2kpal::ThemeSpec spec;
    const bool hasValidSpec = theme.shareCode.isNotEmpty()
                           && y2kpal::ThemeSpec::fromShareCode (theme.shareCode.toStdString(), spec);

    if (! theme.isCustom)
    {
        const auto& all = PinkXP::getAllThemes();
        bool foundBuiltIn = false;
        PinkXP::ThemeId target = PinkXP::ThemeId::blackPink;
        for (const auto& t : all)
        {
            if ((int) t.id == theme.themeId)
            {
                target = t.id;
                foundBuiltIn = true;
                break;
            }
        }

        if (foundBuiltIn)
        {
            PinkXP::PresetDecor decor;
            if (theme.decorActive && theme.presetPattern >= 0 && theme.presetPattern < y2kpal::kPatternCount)
            {
                decor.active         = true;
                decor.id             = target;
                decor.pattern        = static_cast<y2kpal::Pattern> (theme.presetPattern);
                decor.titleIconIndex = theme.presetIcon;
            }
            PinkXP::setPresetDecor (decor);
            PinkXP::applyTheme (target);
        }
        else if (hasValidSpec)
        {
            // Forward-compat fallback if preset references a newer built-in ThemeId
            PinkXP::applyThemeFromSpec (spec, theme.themeName.isNotEmpty() ? theme.themeName : "Workshop Theme");
        }
    }
    else if (hasValidSpec)
    {
        PinkXP::applyThemeFromSpec (spec, theme.themeName.isNotEmpty() ? theme.themeName : "Workshop Theme");
    }

    if (theme.includeSkin)
        PinkXP::applySkin (PinkXP::skinFromInt (theme.skinId));

    PinkXP::setTransparentOpacity (juce::jlimit (PinkXP::kMinTransparentOpacity, 1.0f, theme.transparentOpacity));

    // P06 / 短口令：便携工坊包可选背景提示（旧包为空 = 保持不变；显式 normal / transparent / green_screen 同步应用）
    if (! isPluginHost && theme.backdropHint.isNotEmpty())
    {
        if (theme.backdropHint.equalsIgnoreCase ("normal")
            && PinkXP::getBackdropMode() != PinkXP::BackdropMode::normal)
        {
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        }
        else if (theme.backdropHint.equalsIgnoreCase ("transparent")
            && PinkXP::getBackdropMode() != PinkXP::BackdropMode::transparent
            && ! PinkXP::isClickThroughBackdrop())
        {
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        }
        else if (theme.backdropHint.equalsIgnoreCase ("green_screen"))
        {
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        }
    }
    if (! isPluginHost && theme.backdropVisMask >= 0 && theme.backdropVisMask <= 63)
    {
        PinkXP::BackdropVisibility bv;
        bv.appTitleBar     = (theme.backdropVisMask & (1 << 0)) != 0;
        bv.bottomToolbar   = (theme.backdropVisMask & (1 << 1)) != 0;
        bv.canvasBackdrop  = (theme.backdropVisMask & (1 << 2)) != 0;
        bv.moduleChrome    = (theme.backdropVisMask & (1 << 3)) != 0;
        bv.moduleBackplate = (theme.backdropVisMask & (1 << 4)) != 0;
        bv.moduleGuides    = (theme.backdropVisMask & (1 << 5)) != 0;
        PinkXP::setBackdropVisibility (bv);
    }
    else if (! isPluginHost && theme.backdropHint.isNotEmpty())
    {
        // Explicit backdropHint without backdropVisMask (e.g. Revert to default visibility):
        // clear any prior preset's custom overlay element toggles.
        PinkXP::setBackdropVisibility (PinkXP::BackdropVisibility {});
    }

    if (PinkXP::activeTypefaceStale())
    {
        // 完整走与切皮肤/切语言一致的字体重载 + 广播 + sendLookAndFeelChange + 浮窗/工坊刷新路径，
        // 避免仅局部 initCustomTypeface 后吞掉异步 applyLanguageChange 导致浮窗/控件/抽屉停在旧字体。
        applyLanguageChange();
    }
    invalidateDesktopCache();
    repaint();
}

juce::String Y2KmeterAudioProcessorEditor::getBuiltInMilkdropPresetFileNameIfApplicable() const
{
    juce::String livePath;

    // 1) If a floating MilkDrop window is open, query its live preset file path
    for (const auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr) continue;
        if (auto* md = dynamic_cast<MilkdropModule*> (wnd->getHostedModule()))
        {
            const auto st = md->saveModuleSpecificState();
            const auto fn = st.getProperty ("presetFileName").toString().trim();
            if (y2k::preset::isSafeMilkdropPresetFileName (fn))
                return fn;
        }
    }

    // 2) Otherwise query Editor's embedded MilkDrop preset path
    livePath = GetMilkdropCurrentPresetFilePath();
    if (livePath.isEmpty())
        return {};

    const auto fileName = juce::File (livePath).getFileName();
    if (! y2k::preset::isSafeMilkdropPresetFileName (fileName))
        return {};

    // Verify the exact filename exists inside the installer's built-in milkdrop_presets folder
    // (works even when the author was browsing their Favorites/Like copy of a built-in preset,
    // while strictly excluding user-imported external .milk files).
    const auto builtInDir = FindMilkdropAssetsDir ("milkdrop_presets");
    if (builtInDir.isDirectory() && builtInDir.getChildFile (fileName).existsAsFile())
        return fileName;

    return {};
}

void Y2KmeterAudioProcessorEditor::closeAllFloatingWindowsForLayoutSwap (bool preserveVirtuPet)
{
    stopFloatingDragContinuation (false);

    bool hadFloatingMilkdrop = false;
    std::vector<std::unique_ptr<FloatingModuleWindow>> keptWindows;
    keptWindows.reserve (floatingWindows_.size());

    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        auto* hosted = wnd->getHostedModule();
        if (preserveVirtuPet && hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
        {
            keptWindows.push_back (std::move (wnd));
            continue;
        }

        wnd->cancelAsyncUpdates();
        wnd->detachGlContext (false, true);
        ModulePanel* contentToDelete = nullptr;
        if (auto* content = wnd->getHostedModule())
        {
            if (content->getModuleType() == ModuleType::milkdrop)
                hadFloatingMilkdrop = true;
            // Keep content->isFloating() == true during deletion so MilkdropModule::GLView
            // DetachOpenGL does not prematurely resume Editor GL before the new layout loads.
            wnd->detachHostedModule();
            contentToDelete = content;
        }
        // Must destroy FloatingModuleWindow BEFORE deleting content so
        // ~FloatingModuleWindow() / DestroyWindow callbacks never touch a freed ModulePanel.
        wnd.reset();
        delete contentToDelete;
    }
    floatingWindows_ = std::move (keptWindows);
    floating_milkdrop_count_ = 0;

    if (workspace != nullptr)
        workspace->loadFloatingModulesFromTree ({}, preserveVirtuPet);

    if (hadFloatingMilkdrop)
    {
       #if defined(_WIN32)
        projectm_api::Api::instance().reload();
       #endif
        milkdrop_renderer_suspended_.store (false, std::memory_order_release);
    }
}

void Y2KmeterAudioProcessorEditor::ensureMainWindowVisibleForWorkshop()
{
    if (isPluginHost || editorBeingDestructed)
        return;

    auto* top = getTopLevelComponent();
    const bool topMinimised = (top != nullptr && top->getPeer() != nullptr && top->getPeer()->isMinimised());
    const bool needsWake    = mainWindowHiddenInTray_
                           || ! isShowing()
                           || (top != nullptr && (! top->isVisible() || topMinimised));
    if (! needsWake)
        return;

    if (onShowMainWindowRequested)
    {
        onShowMainWindowRequested();
    }
    else if (top != nullptr)
    {
        if (auto* peer = top->getPeer())
            if (peer->isMinimised())
                peer->setMinimised (false);
        top->setVisible (true);
        top->toFront (true);
    }
}

void Y2KmeterAudioProcessorEditor::applyWorkshopWindowModes (bool wantStick,
                                                             int stickEdgeInt,
                                                             int stickThickness,
                                                             bool wantChromeHidden,
                                                             int refCanvasW,
                                                             int refCanvasH)
{
    if (workspace == nullptr || editorBeingDestructed)
        return;

    const bool targetChromeVisible = ! wantChromeHidden;

   #if JUCE_WINDOWS
    if (! isPluginHost)
    {
        using SE = Y2KmeterAudioProcessor::StickEdge;
        const SE targetEdge = static_cast<SE> (juce::jlimit (0, 3, stickEdgeInt));
        const bool vertical = Y2KmeterAudioProcessor::isVerticalStickEdge (targetEdge);

        int desiredThickness = stickThickness;
        if (wantStick && desiredThickness <= 0)
        {
            if (vertical)
                desiredThickness = (refCanvasW > 0) ? refCanvasW : 360;
            else
                desiredThickness = (refCanvasH > 0)
                                       ? (wantChromeHidden ? refCanvasH : (refCanvasH + getChromeHeightPx()))
                                       : 250;
        }
        if (wantStick && desiredThickness > 0)
            desiredThickness = vertical ? juce::jlimit (kStandaloneMinW, 960, desiredThickness)
                                        : juce::jlimit (kStandaloneMinH, 900, desiredThickness);

        const bool stickChanging = (wantStick != stickActive)
                                || (wantStick && stickEdge != targetEdge)
                                || (wantStick && desiredThickness > 0
                                    && std::abs (stickEditorThicknessForSave() - desiredThickness) > 4);

        // Expand chrome before Stick state/geometry transitions so Stick uses Show-state equivalent dimensions
        if (! isChromeVisible() && (stickChanging || targetChromeVisible))
            setChromeVisible (true);

        if (! wantStick && stickActive)
        {
            exitStickMode();
        }
        else if (wantStick)
        {
            if (desiredThickness > 0)
                processor.setSavedStickThickness (targetEdge, desiredThickness);

            if (! stickActive)
            {
                processor.setSavedStickSession (false, targetEdge);
                enterStickMode();
            }
            else if (stickEdge != targetEdge)
            {
                setStickEdge (targetEdge);
            }
            else if (desiredThickness > 0
                     && std::abs (stickEditorThicknessForSave() - desiredThickness) > 4)
            {
                applyStickBarGeometry (stickEdge, desiredThickness);
                redockStickAfterGeometryChange();
                applyStickResizeLocks();
                processor.setSavedStickThickness (stickEdge, stickEditorThicknessForSave());
            }
        }
    }
   #else
    juce::ignoreUnused (wantStick, stickEdgeInt, stickThickness, refCanvasW, refCanvasH);
   #endif

    if (isChromeVisible() != targetChromeVisible)
    {
        setChromeVisible (targetChromeVisible);
        if (! targetChromeVisible)
            revealArmed = true;
    }
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getWorkshopLogicalWorkArea()
{
    auto* top = getTopLevelComponent();
    if (top == nullptr)
        top = this;

   #if JUCE_WINDOWS
    Y2KMonitorPx monPx;
    if (top != this && ! y2kScreenSimulationActive()
        && y2kGetMonitorPxForWindow (top, monPx) && ! monPx.work.isEmpty())
    {
        return { y2kPxToLogical (monPx.work.getX(),      monPx.scale),
                 y2kPxToLogical (monPx.work.getY(),      monPx.scale),
                 juce::jmax (240, y2kPxToLogical (monPx.work.getWidth(),  monPx.scale)),
                 juce::jmax (120, y2kPxToLogical (monPx.work.getHeight(), monPx.scale)) };
    }
   #endif

    auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* display = displays.getDisplayForPoint (top->getScreenBounds().getCentre());
    if (display == nullptr)
        display = displays.getPrimaryDisplay();
    const auto realArea = (display != nullptr && ! display->userArea.isEmpty())
                              ? display->userArea
                              : juce::Rectangle<int> (0, 0, 1280, 720);
    return resolveDisplayArea (realArea);
}

void Y2KmeterAudioProcessorEditor::applyWorkshopAdaptiveWindowGeometry (
    const y2k::preset::AdaptiveWindowPlan& plan,
    bool wantChromeHidden)
{
    if (workspace == nullptr || editorBeingDestructed)
        return;

    // 1) Clear any prior pseudo-fullscreen state before transitioning window geometry
    if (pseudoFullScreen)
    {
        pseudoFullScreen               = false;
        pseudoFullScreenBounds         = {};
       #if JUCE_WINDOWS
        pseudoFullScreenRectPx         = {};
        pseudoFullScreenWorkPx         = {};
        pseudoFullScreenEdgeCheckTicks = 0;
       #endif
        preFullScreenBounds            = {};
        preFullScreenRectPx            = {};
    }

    // 2) Stick dock presets use dedicated AppBar geometry & chrome transition path
    if (plan.wantStick)
    {
        applyWorkshopWindowModes (true, plan.stickEdge, plan.stickThickness,
                                  wantChromeHidden, plan.expectedCanvasW, plan.expectedCanvasH);
        return;
    }

    // 3) Non-Stick path: exit Stick if currently active, then sync Hide/Show chrome
    applyWorkshopWindowModes (false, 0, 0, wantChromeHidden, 0, 0);

    if (! plan.shouldResizeWindow)
        return;

    auto* top = getTopLevelComponent();
    if (top == nullptr)
        top = this;

    // 4) Plugin host (VST3/AU): safely resize editor within DAW-friendly limits
    if (isPluginHost || top == this)
    {
        relaxWindowResizeLimits();
        setSize (juce::jmax (240, plan.targetWindowRect.getWidth()),
                 juce::jmax (120, plan.targetWindowRect.getHeight()));
        syncWindowResizeLimits();
        resized();
        if (workspace != nullptr)
            workspace->resized();
        return;
    }

    // 5) Standalone window resize (Windows physical-pixel DPI-safe & anti-FSO path)
    const auto preBounds = top->getBounds();
   #if JUCE_WINDOWS
    const auto preRectPx = ! y2kScreenSimulationActive() ? y2kGetWindowRectPx (top) : juce::Rectangle<int>{};
    Y2KMonitorPx monPx;
    const bool usePxTarget = ! y2kScreenSimulationActive()
                             && y2kGetMonitorPxForWindow (top, monPx)
                             && ! monPx.work.isEmpty();
   #endif

    const auto workArea = getWorkshopLogicalWorkArea();
    const int  workW    = juce::jmax (240, workArea.getWidth());
    const int  workH    = juce::jmax (120, workArea.getHeight());

    relaxWindowResizeLimits();

    if (plan.wantPseudoFullScreen)
    {
        const juce::ScopedValueSetter<bool> applyGuard (applyingPseudoFullScreenGeometry_, true);
       #if JUCE_WINDOWS
        if (usePxTarget)
        {
            const auto safeWorkPx = y2kComputeSafePseudoFullScreenRectPx (monPx);
            if (! safeWorkPx.isEmpty())
            {
                y2kMoveWindowToRectPx (top, safeWorkPx);
                pseudoFullScreen               = true;
                preFullScreenBounds            = preBounds;
                preFullScreenRectPx            = preRectPx;
                syncWindowResizeLimits();
                // Guard against 125%/150%/175% DPI rounding dropping the 1px anti-FSO inset
                if (y2kGetWindowRectPx (top) != safeWorkPx)
                    y2kMoveWindowToRectPx (top, safeWorkPx);
                y2kReapplyDwmTransparencyIfActive (top);
                const auto actualPx            = y2kGetWindowRectPx (top);
                pseudoFullScreenRectPx         = actualPx.isEmpty() ? safeWorkPx : actualPx;
                pseudoFullScreenBounds         = top->getBounds();
                pseudoFullScreenWorkPx         = monPx.work;
                pseudoFullScreenEdgeCheckTicks = 0;
            }
        }
        else
       #endif
        {
            top->setBounds (workArea);
            pseudoFullScreen       = true;
            preFullScreenBounds    = preBounds;
            pseudoFullScreenBounds = top->getBounds();
            syncWindowResizeLimits();
        }
    }
    else
    {
        auto placeAnchored = [&] (int winW, int winH)
        {
            const int clampedW = juce::jlimit (240, workW, winW);
            const int clampedH = juce::jlimit (120, workH, winH);

           #if JUCE_WINDOWS
            if (usePxTarget)
            {
                const int wPx = (clampedW >= workW - 2)
                                    ? monPx.work.getWidth()
                                    : juce::jlimit (1, monPx.work.getWidth(),  y2kLogicalToPx (clampedW, monPx.scale));
                const int hPx = (clampedH >= workH - 2)
                                    ? monPx.work.getHeight()
                                    : juce::jlimit (1, monPx.work.getHeight(), y2kLogicalToPx (clampedH, monPx.scale));

                int xPx = monPx.work.getX() + (monPx.work.getWidth()  - wPx) / 2;
                int yPx = monPx.work.getY() + (monPx.work.getHeight() - hPx) / 2;
                switch (plan.resolvedAnchor)
                {
                    case y2k::preset::WindowAnchor::top:    yPx = monPx.work.getY(); break;
                    case y2k::preset::WindowAnchor::bottom: yPx = monPx.work.getBottom() - hPx; break;
                    case y2k::preset::WindowAnchor::left:   xPx = monPx.work.getX(); break;
                    case y2k::preset::WindowAnchor::right:  xPx = monPx.work.getRight() - wPx; break;
                    case y2k::preset::WindowAnchor::center:
                    default:                                break;
                }

                const auto safePx = y2kAvoidTrueFullScreenRectPx ({ xPx, yPx, wPx, hPx }, monPx);
                if (y2kMoveWindowToRectPx (top, safePx))
                {
                    y2kReapplyDwmTransparencyIfActive (top);
                    return;
                }
            }
           #endif

            int lx = workArea.getX() + (workW - clampedW) / 2;
            int ly = workArea.getY() + (workH - clampedH) / 2;
            switch (plan.resolvedAnchor)
            {
                case y2k::preset::WindowAnchor::top:    ly = workArea.getY(); break;
                case y2k::preset::WindowAnchor::bottom: ly = workArea.getBottom() - clampedH; break;
                case y2k::preset::WindowAnchor::left:   lx = workArea.getX(); break;
                case y2k::preset::WindowAnchor::right:  lx = workArea.getRight() - clampedW; break;
                case y2k::preset::WindowAnchor::center:
                default:                                break;
            }
            top->setBounds (lx, ly, clampedW, clampedH);
           #if JUCE_WINDOWS
            y2kReapplyDwmTransparencyIfActive (top);
           #endif
        };

        // Two-pass overhead-exact resize (mirrors resizeToTargetCanvas):
        // Pass 1 applies estimated window size, probes actual chrome+border overheadH,
        // Pass 2 aligns canvas height cleanly to the planned 8px-grid canvas size.
        placeAnchored (plan.targetWindowRect.getWidth(), plan.targetWindowRect.getHeight());
        resized();
        if (workspace != nullptr)
            workspace->resized();

        const int overheadH = juce::jmax (0, top->getHeight() - workspace->getCanvasArea().getHeight());
        const int alignedH  = juce::jlimit (120, workH, plan.expectedCanvasH + overheadH);
        if (std::abs (alignedH - top->getHeight()) > 1)
            placeAnchored (plan.targetWindowRect.getWidth(), alignedH);

        syncWindowResizeLimits();
    }

    resized();
    if (workspace != nullptr)
        workspace->resized();

    // Re-assert Windows TopMost bit if pinned (major MoveWindow can drop HWND_TOPMOST)
    if (alwaysOnTopActive)
        setAlwaysOnTopActive (true);
}

void Y2KmeterAudioProcessorEditor::capturePreApplySnapshotIfEmpty()
{
    if (workshopPreApplySnapshot_.valid || workspace == nullptr)
        return;

    syncFloatingWindowStatesToWorkspace();
    workshopPreApplySnapshot_.valid                   = true;
    workshopPreApplySnapshot_.layoutTree              = workspace->saveLayoutTree();
    workshopPreApplySnapshot_.floatingTree            = workspace->saveFloatingModulesTree (/*includeVirtuPet=*/false);
    workshopPreApplySnapshot_.theme                   = captureCurrentThemeSnippet();
    workshopPreApplySnapshot_.milkdrop.hasVisual      = true;
    workshopPreApplySnapshot_.milkdrop.visual         = GetMilkdropVisualState();
    workshopPreApplySnapshot_.milkdrop.hasWave        = true;
    workshopPreApplySnapshot_.milkdrop.wave           = GetMilkdropWaveState();
    workshopPreApplySnapshot_.milkdrop.presetFileName = getBuiltInMilkdropPresetFileNameIfApplicable();
    workshopPreApplySnapshot_.isStickLayout           = isStickActive();
    workshopPreApplySnapshot_.chromeHidden            = ! isChromeVisible();
    workshopPreApplySnapshot_.activeWorkshopItemId    = getActiveWorkshopItemId();
    workshopPreApplySnapshot_.hostWindowState         = captureHostWindowState (false);
    workshopPreApplyVerticalSlug_                     = activeVerticalPresetSlug_;
   #if JUCE_WINDOWS
    workshopPreApplySnapshot_.stickEdge               = (int) stickEdge;
    workshopPreApplySnapshot_.stickThickness          = isStickActive() ? stickEditorThicknessForSave() : 0;
   #endif
}

y2k::preset::PresetPackage Y2KmeterAudioProcessorEditor::captureCurrentWorkshopPreset (
    y2k::preset::PresetKind kind,
    const juce::String& title,
    bool includeStickers)
{
    y2k::preset::PresetPackage pkg;
    pkg.kind       = kind;
    pkg.title      = title.trim().substring (0, y2k::preset::Limits::kMaxTitleLength);
    pkg.appVersion = JucePlugin_VersionString;

    if (workspace != nullptr)
    {
        syncFloatingWindowStatesToWorkspace();
        const auto canvas  = workspace->getCanvasArea();
        pkg.refCanvasW     = juce::jmax (240, canvas.getWidth());
        pkg.refCanvasH     = juce::jmax (120, canvas.getHeight());
        pkg.isStickLayout  = isStickActive();
        pkg.chromeHidden   = (kind != y2k::preset::PresetKind::paletteOnly) && ! isChromeVisible();
       #if JUCE_WINDOWS
        pkg.stickEdge      = (int) stickEdge;
        pkg.stickThickness = isStickActive() ? stickEditorThicknessForSave() : 0;
       #endif

        if (kind != y2k::preset::PresetKind::paletteOnly)
        {
            const auto perlerSnaps = workspace->exportPerlerSnapshots();
            auto provider = [&perlerSnaps] (const juce::String& origPath, int idx) -> juce::Image
            {
                if (idx >= 0 && idx < (int) perlerSnaps.size())
                    return perlerSnaps[(size_t) idx].second;
                for (const auto& pair : perlerSnaps)
                    if (pair.first == origPath)
                        return pair.second;
                return {};
            };

            auto rawLayout   = workspace->saveLayoutTree (/*preferNormalUnstretchedBounds=*/false);
            auto rawFloating = workspace->saveFloatingModulesTree (/*includeVirtuPet=*/false);

            // 1) Encode normalized relative desktop coordinates (0..1) on floating modules
            //    so they respawn in the exact relative desktop corner on any resolution/monitor.
            auto& displays = juce::Desktop::getInstance().getDisplays();
            const auto* primaryDisp = displays.getPrimaryDisplay();
            const auto fallbackArea = (primaryDisp != nullptr && ! primaryDisp->userArea.isEmpty())
                                          ? primaryDisp->userArea
                                          : juce::Rectangle<int> (0, 0, 1920, 1080);

            for (int i = 0; i < rawFloating.getNumChildren(); ++i)
            {
                auto mod = rawFloating.getChild (i);
                if (! mod.hasType ("Module"))
                    continue;
                if (mod.hasProperty ("sx") && mod.hasProperty ("sy"))
                {
                    const int sx = (int) mod.getProperty ("sx", 0);
                    const int sy = (int) mod.getProperty ("sy", 0);
                    const int sw = juce::jmax (50, (int) mod.getProperty ("sw", mod.getProperty ("w", 320)));
                    const int sh = juce::jmax (50, (int) mod.getProperty ("sh", mod.getProperty ("h", 220)));
                    const auto* disp = displays.getDisplayForRect ({ sx, sy, sw, sh });
                    const auto area  = (disp != nullptr && ! disp->userArea.isEmpty()) ? disp->userArea : fallbackArea;
                    const double rx  = juce::jlimit (0.0, 1.0,
                        (double) (sx - area.getX()) / (double) juce::jmax (1, area.getWidth() - sw));
                    const double ry  = juce::jlimit (0.0, 1.0,
                        (double) (sy - area.getY()) / (double) juce::jmax (1, area.getHeight() - sh));
                    mod.setProperty ("relScreenX", rx, nullptr);
                    mod.setProperty ("relScreenY", ry, nullptr);
                }
            }

            // 2) Bundle user's current Winamp skin (.wsz/.wmz/.zip) while protecting paid
            //    Supporter Pack DLC (5738650) skins via safe filename marker only.
            y2k::preset::WinampSkinBundleOptions skinOpts;
            skinOpts.isSupporterDlcFile = &y2k::winamp::isSupporterDlcSkinFile;
            y2k::preset::extractAndBundleWinampSkins (
                rawLayout, rawFloating, pkg.winampSkins, &pkg.supporterDlcSkins, skinOpts);

            // 3) Verify MilkDrop installer built-in preset filename on embedded/floating MilkDrop
            const auto builtInDir = FindMilkdropAssetsDir ("milkdrop_presets");
            const auto verifiedBuiltInFn = getBuiltInMilkdropPresetFileNameIfApplicable();
            auto verifyMilkdropTree = [&] (juce::ValueTree& tree)
            {
                for (int i = 0; i < tree.getNumChildren(); ++i)
                {
                    auto mod = tree.getChild (i);
                    if (! mod.hasType ("Module") || mod.getProperty ("type").toString() != "milkdrop")
                        continue;
                    auto st = mod.getChildWithName ("state");
                    if (! st.isValid())
                        continue;
                    const auto fn = st.getProperty ("presetFileName").toString().trim();
                    const bool ok = y2k::preset::isSafeMilkdropPresetFileName (fn)
                                 && builtInDir.isDirectory()
                                 && builtInDir.getChildFile (fn).existsAsFile();
                    if (! ok)
                    {
                        if (verifiedBuiltInFn.isNotEmpty())
                            st.setProperty ("presetFileName", verifiedBuiltInFn, nullptr);
                        else
                            st.removeProperty ("presetFileName", nullptr);
                    }
                }
            };
            verifyMilkdropTree (rawLayout);
            verifyMilkdropTree (rawFloating);

            pkg.layoutTree = y2k::preset::sanitizeLayoutTreeForShare (
                rawLayout, includeStickers, pkg.stickers, provider, &pkg.moduleTypes);

            pkg.floatingTree = y2k::preset::sanitizeFloatingTreeForShare (
                rawFloating, &pkg.moduleTypes);

            pkg.milkdrop.hasVisual      = true;
            pkg.milkdrop.visual         = GetMilkdropVisualState();
            pkg.milkdrop.hasWave        = true;
            pkg.milkdrop.wave           = GetMilkdropWaveState();
            pkg.milkdrop.presetFileName = verifiedBuiltInFn;

            // 4) Record monitor logical workArea + window form-factor & anchor so subscribers on
            //    any resolution / aspect ratio get faithful automatic window adaptation.
            const auto workArea = getWorkshopLogicalWorkArea();
            pkg.refWorkW        = workArea.getWidth();
            pkg.refWorkH        = workArea.getHeight();

            const auto eff = y2k::preset::computeEffectiveReferenceCanvas (
                pkg.layoutTree, pkg.refCanvasW, pkg.refCanvasH);

            if (pkg.isStickLayout)
            {
                pkg.windowMode = y2k::preset::WindowMode::stick;
                switch (juce::jlimit (0, 3, pkg.stickEdge))
                {
                    case 1:  pkg.windowAnchor = y2k::preset::WindowAnchor::bottom; break;
                    case 2:  pkg.windowAnchor = y2k::preset::WindowAnchor::left;   break;
                    case 3:  pkg.windowAnchor = y2k::preset::WindowAnchor::right;  break;
                    case 0:
                    default: pkg.windowAnchor = y2k::preset::WindowAnchor::top;    break;
                }
            }
            else
            {
                auto* top = getTopLevelComponent();
                if (top == nullptr) top = this;

                juce::Rectangle<int> winLogical = top->getScreenBounds();
               #if JUCE_WINDOWS
                Y2KMonitorPx monPx;
                if (top != this && ! y2kScreenSimulationActive()
                    && y2kGetMonitorPxForWindow (top, monPx) && ! monPx.work.isEmpty())
                {
                    const auto winPx = y2kGetWindowRectPx (top);
                    if (! winPx.isEmpty())
                    {
                        winLogical = { y2kPxToLogical (winPx.getX(),      monPx.scale),
                                       y2kPxToLogical (winPx.getY(),      monPx.scale),
                                       y2kPxToLogical (winPx.getWidth(),  monPx.scale),
                                       y2kPxToLogical (winPx.getHeight(), monPx.scale) };
                    }
                }
               #endif

                const int chromeH = pkg.chromeHidden ? 0 : getChromeHeightPx();
                const int maxCH   = juce::jmax (120, workArea.getHeight() - chromeH);
                const double effAR = (double) eff.effW / (double) juce::jmax (1, eff.effH);

                const bool fillsWidth  = (winLogical.getWidth()  >= (int) std::floor ((double) workArea.getWidth()  * 0.90));
                const bool fillsHeight = (winLogical.getHeight() >= (int) std::floor ((double) workArea.getHeight() * 0.90));
                const bool effFillsH   = (eff.effH >= (int) std::floor ((double) maxCH * 0.75));
                const bool effFillsW   = (eff.effW >= (int) std::floor ((double) workArea.getWidth() * 0.75));

                if ((pseudoFullScreen || (fillsWidth && fillsHeight)) && effFillsH && effFillsW)
                {
                    pkg.windowMode   = y2k::preset::WindowMode::fullscreen;
                    pkg.windowAnchor = y2k::preset::WindowAnchor::center;
                }
                else if (effAR >= 2.85 || (fillsWidth && eff.effH <= (int) std::floor ((double) maxCH * 0.72)))
                {
                    pkg.windowMode = y2k::preset::WindowMode::horizontalStrip;
                    const int distTop    = std::abs (winLogical.getY() - workArea.getY());
                    const int distBottom = std::abs (workArea.getBottom() - winLogical.getBottom());
                    if (distBottom <= 64 && distBottom <= distTop)
                        pkg.windowAnchor = y2k::preset::WindowAnchor::bottom;
                    else if (distTop <= 64 && distTop < distBottom)
                        pkg.windowAnchor = y2k::preset::WindowAnchor::top;
                    else if (std::abs (distTop - distBottom) <= 64)
                        pkg.windowAnchor = y2k::preset::WindowAnchor::center;
                    else
                        pkg.windowAnchor = (distBottom < distTop) ? y2k::preset::WindowAnchor::bottom
                                                                  : y2k::preset::WindowAnchor::top;
                }
                else if (effAR <= 0.45 || (fillsHeight && eff.effW <= (int) std::floor ((double) workArea.getWidth() * 0.55)))
                {
                    pkg.windowMode = y2k::preset::WindowMode::verticalStrip;
                    const int distLeft  = std::abs (winLogical.getX() - workArea.getX());
                    const int distRight = std::abs (workArea.getRight() - winLogical.getRight());
                    if (distRight <= 64 && distRight <= distLeft)
                        pkg.windowAnchor = y2k::preset::WindowAnchor::right;
                    else if (distLeft <= 64 && distLeft < distRight)
                        pkg.windowAnchor = y2k::preset::WindowAnchor::left;
                    else if (std::abs (distLeft - distRight) <= 64)
                        pkg.windowAnchor = y2k::preset::WindowAnchor::center;
                    else
                        pkg.windowAnchor = (distRight < distLeft) ? y2k::preset::WindowAnchor::right
                                                                  : y2k::preset::WindowAnchor::left;
                }
                else
                {
                    pkg.windowMode   = y2k::preset::WindowMode::windowed;
                    pkg.windowAnchor = y2k::preset::WindowAnchor::center;
                }
            }
        }
    }

    if (kind != y2k::preset::PresetKind::layoutOnly)
    {
        pkg.theme             = captureCurrentThemeSnippet();
        pkg.theme.includeSkin = (kind == y2k::preset::PresetKind::fullSetup);
    }

    return pkg;
}

bool Y2KmeterAudioProcessorEditor::applyWorkshopPresetPackage (const y2k::preset::PresetPackage& pkg,
                                                               juce::String& outError,
                                                               y2k::preset::ApplyOptions opts)
{
    if (workspace == nullptr)
    {
        outError = "Workspace is not ready.";
        return false;
    }
    if (isMilkdropExportBusy())
    {
        outError = y2k::tr ("Cannot switch presets while video export is running.");
        return false;
    }

    // Pre-validate layout tree BEFORE touching theme, metadata, or pre-apply snapshots so
    // a malformed package fails atomically with zero partial mutations.
    if (pkg.kind != y2k::preset::PresetKind::paletteOnly
        && pkg.layoutTree.isValid()
        && ! pkg.layoutTree.hasType ("PBEQ_Layout"))
    {
        outError = "Failed to load layout modules from Workshop preset.";
        return false;
    }

   #if JUCE_MAC
    // macOS 原生全屏（独立 Space）下应用"非全屏"工坊预设：必须先退出系统全屏。
    //   原生全屏里 setBounds 会被 AppKit 忽略，窗口会一直留在全屏 Space。
    //   退出动画是异步的：先抓取全屏态回退快照（Revert 可连原生全屏一起还原），
    //   发起退出后在 continueWorkshopPresetApplyAfterFullScreenExit 里等动画真正
    //   结束再重新进入本函数（与 applyLayoutPreset 的 bug4 修复同源）。
    //   仅 macOS 生效，Windows 伪全屏路径完全不受影响。
    if (! isPluginHost && opts.allowWindowResize
        && juce::JUCEApplicationBase::isStandaloneApp()
        && pkg.kind != y2k::preset::PresetKind::paletteOnly)
    {
        const bool hasLayoutOrFloatingPkg = pkg.layoutTree.isValid()
                                         || (pkg.floatingTree.isValid()
                                             && pkg.floatingTree.getNumChildren() > 0);
        if (hasLayoutOrFloatingPkg)
        {
            if (auto* rw = dynamic_cast<juce::ResizableWindow*> (getTopLevelComponent()))
            {
                const bool inNativeFullScreen =
                    rw->isFullScreen()
                    || y2k::maclifecycle::isWindowInFullScreenTransition (rw->getWindowHandle());
                if (inNativeFullScreen)
                {
                    const auto winPlan = y2k::preset::planAdaptiveWindowGeometry (
                        pkg, getWorkshopLogicalWorkArea(), getChromeHeightPx(),
                        isPluginHost, opts.allowWindowResize);
                    if (! winPlan.wantPseudoFullScreen)
                    {
                        if (onWindowGeometryChangeRequested)
                            onWindowGeometryChangeRequested();
                        capturePreApplySnapshotIfEmpty();

                        const uint64_t gen = ++workshopFsExitApplyGen_;
                        if (rw->isFullScreen())
                            rw->setFullScreen (false);

                        auto self = juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> (this);
                        y2k::preset::PresetPackage pkgCopy = pkg;
                        juce::Timer::callAfterDelay (80, [self, pkgCopy = std::move (pkgCopy), opts, gen]() mutable
                        {
                            continueWorkshopPresetApplyAfterFullScreenExit (
                                self, std::move (pkgCopy), opts, gen, 40);
                        });
                        return true;
                    }
                }
            }
        }
    }
   #endif

    // 0) If the main meter window was hidden to system tray or minimized while Workshop
    //    stayed open, automatically wake it (resuming audio capture, GL, timers, and Stick AppBar).
    ensureMainWindowVisibleForWorkshop();

    capturePreApplySnapshotIfEmpty();
    capturePrePresetSnapshotBeforeSwitch();
    activeLayoutPresetId_ = -1;
    workspace->setActiveLayoutPresetId (-1);

    if (pkg.kind != y2k::preset::PresetKind::paletteOnly)
    {
        juce::String detectedSlug = detectVerticalPresetSlugFromText (pkg.title);
        if (detectedSlug.isEmpty() && pkg.sourceDir != juce::File{})
            detectedSlug = detectVerticalPresetSlugFromText (pkg.sourceDir.getFileName());
        activeVerticalPresetSlug_ = detectedSlug;
        if (obsGuideDialog_ != nullptr)
            obsGuideDialog_->refreshState();
    }

    // 1) Apply color palette / skin (for Full Setup or Palette)
    if (pkg.kind != y2k::preset::PresetKind::layoutOnly && pkg.theme.present)
        applyThemeSnippet (pkg.theme);

    if (pkg.title.trim().isNotEmpty())
        activePresetDisplayName_ = pkg.title.trim();

    juce::String toastMsg = y2k::tr ("Workshop preset applied");

    // 2) Hot-apply adaptive window mode/size (or keep current window if opted out) +
    //    Hide bar state + edge-snapped scaled layout + validated stickers + bundled
    //    Winamp skins + cleanly replaced floating modules + MilkDrop preset & effects.
    const bool hasLayoutOrFloating = pkg.layoutTree.isValid()
                                  || (pkg.floatingTree.isValid() && pkg.floatingTree.getNumChildren() > 0);
    if (pkg.kind != y2k::preset::PresetKind::paletteOnly && hasLayoutOrFloating)
    {
        // Steam Workshop direct-apply isolation: newly created TrackCard / Notes modules apply
        // Workshop XML verbatim without restoring or overwriting user's local sticky backup.
        y2k::ui::ModuleStickyBackup::ScopedWorkshopApply workshopStickyGuard;

        // Pre-validate layout tree type before opening the undo transaction or closing floating windows
        if (pkg.layoutTree.isValid() && ! pkg.layoutTree.hasType ("PBEQ_Layout"))
        {
            outError = "Failed to load layout modules from Workshop preset.";
            return false;
        }

        // Open a single unified Undo transaction (captureWindow=true) BEFORE closing existing
        // floating windows so Ctrl+Z restores BOTH docked <PBEQ_Layout> modules AND all pre-existing
        // floating windows (<PBEQ_FloatingModules>, e.g. Notes & Winamp) + window bounds & modes.
        std::unique_ptr<ModuleWorkspace::ScopedUndoTransaction> undoTx =
            std::make_unique<ModuleWorkspace::ScopedUndoTransaction> (
                *workspace, y2k::tr ("Apply Workshop preset"),
                /*structural=*/true, /*captureWindow=*/true);

        // Cleanly close existing floating windows BEFORE transitioning window/Stick/Hide modes so
        // Winamp / detached modules never collide on module ID or leak stale windows.
        closeAllFloatingWindowsForLayoutSwap();

        // Plan adaptive window form-factor & geometry for the current display's workArea,
        // supporting both new presets (explicit windowMode/refWork) and legacy v1 Workshop items.
        const auto workArea = getWorkshopLogicalWorkArea();
        const auto winPlan  = y2k::preset::planAdaptiveWindowGeometry (
            pkg, workArea, getChromeHeightPx(), isPluginHost, opts.allowWindowResize);

        if (opts.allowWindowResize)
        {
            applyWorkshopAdaptiveWindowGeometry (winPlan, pkg.chromeHidden);
        }
        else
        {
            // Keep user's current window bounds/Stick state untouched; only sync Hide bar if needed
            const bool wantChromeVisible = ! pkg.chromeHidden;
            if (isChromeVisible() != wantChromeVisible)
            {
                setChromeVisible (wantChromeVisible);
                if (! wantChromeVisible)
                    revealArmed = true;
            }
        }

        // Stick mode transitions (enter/exit/edge switch) may reload old slot floating windows;
        // sweep them cleanly before loading this Workshop preset's exact modules.
        if (! floatingWindows_.empty() || ! workspace->getFloatingModuleStatesRaw().empty())
            closeAllFloatingWindowsForLayoutSwap();

        const auto canvas  = workspace->getCanvasArea();
        const int  targetW = juce::jmax (240, canvas.getWidth());
        const int  targetH = juce::jmax (120, canvas.getHeight());

        // Push MilkDrop global visual/wave/built-in preset BEFORE module creation so newly
        // created embedded/floating MilkDrop instances pick them up on Frame 1.
        if (pkg.milkdrop.hasVisual)
            SetMilkdropVisualState (pkg.milkdrop.visual);
        if (pkg.milkdrop.hasWave)
            SetMilkdropWaveState (pkg.milkdrop.wave);
        if (y2k::preset::isSafeMilkdropPresetFileName (pkg.milkdrop.presetFileName))
            RequestMilkdropPresetByFileName (pkg.milkdrop.presetFileName);

        // Load non-VirtuPet floating modules while preserving any active VirtuPet untouched.
        if (pkg.floatingTree.isValid() && pkg.floatingTree.getNumChildren() > 0)
        {
            auto& displays = juce::Desktop::getInstance().getDisplays();
            const auto* disp = displays.getDisplayForRect (getScreenBounds());
            if (disp == nullptr)
                disp = displays.getPrimaryDisplay();
            const auto targetArea = (disp != nullptr && ! disp->userArea.isEmpty())
                                        ? disp->userArea
                                        : juce::Rectangle<int> (0, 0, 1280, 720);

            const auto positionedFloat = y2k::preset::resolveFloatingTreeForDisplay (pkg.floatingTree, targetArea);
            const auto resolvedFloat   = y2k::preset::resolvePackageWinampSkinsForApply (
                positionedFloat, pkg.sourceDir, &y2k::winamp::findSupporterDlcSkinByFileName);

            workspace->loadFloatingModulesFromTree (resolvedFloat, /*preserveVirtuPet=*/true);
        }

        if (pkg.layoutTree.isValid())
        {
            const auto scaled   = y2k::preset::scaleLayoutTreeToCanvas (
                pkg.layoutTree, pkg.refCanvasW, pkg.refCanvasH, targetW, targetH);
            const auto withSt   = y2k::preset::resolvePackageStickersForApply (scaled, pkg.sourceDir);
            const auto resolved = y2k::preset::resolvePackageWinampSkinsForApply (
                withSt, pkg.sourceDir, &y2k::winamp::findSupporterDlcSkinByFileName);

            if (! workspace->loadLayoutFromTree (resolved, false, /*preserveVirtuPet=*/true))
            {
                outError = "Failed to load layout modules from Workshop preset.";
                return false;
            }
        }
        else
        {
            workspace->loadLayoutFromTree (juce::ValueTree ("PBEQ_Layout"), false, /*preserveVirtuPet=*/true);
        }

        if (! workspace->getFloatingModuleStatesRaw().empty())
        {
            restoreFloatingWindowsFromWorkspace();
            for (auto& wnd : floatingWindows_)
            {
                if (wnd == nullptr)
                    continue;
                if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
                    continue;
                if (wnd->isMinimised())
                    wnd->setMinimised (false);
                if (! wnd->isVisible())
                    wnd->setVisible (true);
            }
            enforceAlwaysFloatingAboveMain();
        }
        else if (hasEmbeddedMilkdropModule() && ! milkdrop_renderer_suspended_.load (std::memory_order_acquire))
        {
            ResumeMilkdropEditorRendererAfterFloating();
        }

        notifyFloatingWindowsChanged();
        undoTx.reset();

        // Re-apply MilkDrop preset & visual/wave after modules exist so live GL reload is guaranteed
        if (pkg.milkdrop.hasVisual)
            SetMilkdropVisualState (pkg.milkdrop.visual);
        if (pkg.milkdrop.hasWave)
            SetMilkdropWaveState (pkg.milkdrop.wave);
        if (y2k::preset::isSafeMilkdropPresetFileName (pkg.milkdrop.presetFileName))
            RequestMilkdropPresetByFileName (pkg.milkdrop.presetFileName);

        persistCurrentLayoutToProcessor();

        // Keep Workshop browser visible in front of the newly resized/fullscreen main window
        // so the user can immediately inspect the result, try another preset, or click Revert.
        if (workshopWindow_ != nullptr && workshopWindow_->isVisible())
            workshopWindow_->toFront (false);

        // Concise adaptation feedback toast
        if (opts.allowWindowResize && winPlan.shouldResizeWindow)
        {
            if (winPlan.aspectClamped)
                toastMsg = y2k::trf ("Applied! Adapted to {0}x{1} (centered to preserve proportions).", targetW, targetH);
            else if (winPlan.resolvedMode == y2k::preset::WindowMode::horizontalStrip)
                toastMsg = y2k::trf ("Applied! Adapted to {0}x{1} horizontal strip.", targetW, targetH);
            else if (winPlan.resolvedMode == y2k::preset::WindowMode::verticalStrip)
                toastMsg = y2k::trf ("Applied! Adapted to {0}x{1} vertical strip.", targetW, targetH);
            else if (winPlan.resolvedMode == y2k::preset::WindowMode::fullscreen)
                toastMsg = y2k::trf ("Applied! Adapted to full workspace ({0}x{1}).", targetW, targetH);
            else if (winPlan.resolvedMode == y2k::preset::WindowMode::windowed)
                toastMsg = y2k::trf ("Applied! Adapted to {0}x{1} window.", targetW, targetH);
        }
        else if (! opts.allowWindowResize)
        {
            const int effW = winPlan.effectiveCanvas.effW;
            const int effH = winPlan.effectiveCanvas.effH;
            const double refAspect = (double) effW / (double) juce::jmax (1, effH);
            const double curAspect = (double) targetW / (double) juce::jmax (1, targetH);
            const double ratioDiff = juce::jmax (refAspect / curAspect, curAspect / refAspect);
            if (ratioDiff > 2.2)
                toastMsg = y2k::trf ("Applied (kept window size). Designed for {0}x{1}.", effW, effH);
            else
                toastMsg = y2k::tr ("Workshop preset applied (kept window size)");
        }
        else if (pkg.isStickLayout && ! isStickActive())
        {
            toastMsg = y2k::trf ("Applied! Made for {0}x{1} Stick Bar - enable Stick mode for best proportions.",
                                 pkg.refCanvasW, pkg.refCanvasH);
        }
    }

    workspace->showStatusToast (toastMsg);
    if (hasLayoutOrFloating && pkg.kind != y2k::preset::PresetKind::paletteOnly)
        workspace->showPresetRestoreBanner (activePresetDisplayName_);
    repaint();
    return true;
}

#if JUCE_MAC
void Y2KmeterAudioProcessorEditor::continueWorkshopPresetApplyAfterFullScreenExit (
    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> self,
    y2k::preset::PresetPackage pkg,
    y2k::preset::ApplyOptions opts,
    uint64_t gen,
    int triesLeft)
{
    auto* ed = self.getComponent();
    if (ed == nullptr || ed->editorBeingDestructed || ed->workshopFsExitApplyGen_ != gen)
        return;

    if (auto* rw = dynamic_cast<juce::ResizableWindow*> (ed->getTopLevelComponent()))
    {
        const bool stillFullScreen =
            rw->isFullScreen()
            || y2k::maclifecycle::isWindowInFullScreenTransition (rw->getWindowHandle());
        if (stillFullScreen && triesLeft > 0)
        {
            juce::Timer::callAfterDelay (80, [self, pkg = std::move (pkg), opts, gen, triesLeft]() mutable
            {
                continueWorkshopPresetApplyAfterFullScreenExit (
                    self, std::move (pkg), opts, gen, triesLeft - 1);
            });
            return;
        }
    }

    juce::String err;
    if (! ed->applyWorkshopPresetPackage (pkg, err, opts))
    {
        if (ed->workspace != nullptr)
            ed->workspace->showStatusToast (
                err.isNotEmpty() ? err : y2k::tr ("Failed to apply Workshop preset."));
    }
}
#endif

bool Y2KmeterAudioProcessorEditor::revertWorkshopPreApplySnapshot()
{
    if (! workshopPreApplySnapshot_.valid || workspace == nullptr || isMilkdropExportBusy())
        return false;

    ensureMainWindowVisibleForWorkshop();

    const auto snap = workshopPreApplySnapshot_;
    workshopPreApplySnapshot_ = {};

    applyThemeSnippet (snap.theme);

    std::unique_ptr<ModuleWorkspace::ScopedUndoTransaction> undoTx =
        std::make_unique<ModuleWorkspace::ScopedUndoTransaction> (
            *workspace, y2k::tr ("Revert Workshop preset"),
            /*structural=*/true, /*captureWindow=*/true);

    // Cleanly close all Workshop-spawned floating windows before restoring Stick/Hide & original setup
    closeAllFloatingWindowsForLayoutSwap();

    if (snap.isStickLayout)
    {
        // Clear non-stick pseudo-fullscreen flag before re-docking Stick AppBar
        if (pseudoFullScreen)
        {
            pseudoFullScreen = false;
            pseudoFullScreenBounds = {};
           #if JUCE_WINDOWS
            pseudoFullScreenRectPx = {};
            pseudoFullScreenWorkPx = {};
            pseudoFullScreenEdgeCheckTicks = 0;
           #endif
            preFullScreenBounds = {};
            preFullScreenRectPx = {};
        }
        applyWorkshopWindowModes (true, snap.stickEdge, snap.stickThickness,
                                  /*wantChromeHidden=*/false, 0, 0);
    }
    else
    {
        applyWorkshopWindowModes (false, 0, 0, /*wantChromeHidden=*/false, 0, 0);
        if (snap.hostWindowState.isValid())
            restoreHostWindowState (snap.hostWindowState);
    }

    if (! floatingWindows_.empty() || ! workspace->getFloatingModuleStatesRaw().empty())
        closeAllFloatingWindowsForLayoutSwap();

    if (snap.milkdrop.hasVisual)
        SetMilkdropVisualState (snap.milkdrop.visual);
    if (snap.milkdrop.hasWave)
        SetMilkdropWaveState (snap.milkdrop.wave);
    if (y2k::preset::isSafeMilkdropPresetFileName (snap.milkdrop.presetFileName))
        RequestMilkdropPresetByFileName (snap.milkdrop.presetFileName);

    // Revert non-VirtuPet floating modules & layout while keeping live VirtuPet completely untouched.
    if (snap.floatingTree.isValid() && snap.floatingTree.getNumChildren() > 0)
    {
        workspace->loadFloatingModulesFromTree (snap.floatingTree, /*preserveVirtuPet=*/true);
    }

    if (snap.layoutTree.isValid())
    {
        workspace->loadLayoutFromTree (snap.layoutTree, false, /*preserveVirtuPet=*/true);
    }

    if (snap.chromeHidden && isChromeVisible())
    {
        setChromeVisible (false);
        revealArmed = true;
    }

    if (! workspace->getFloatingModuleStatesRaw().empty())
    {
        restoreFloatingWindowsFromWorkspace();
        for (auto& wnd : floatingWindows_)
        {
            if (wnd == nullptr)
                continue;
            if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
                continue;
            if (wnd->isMinimised())
                wnd->setMinimised (false);
            if (! wnd->isVisible())
                wnd->setVisible (true);
        }
        enforceAlwaysFloatingAboveMain();
    }
    else if (hasEmbeddedMilkdropModule() && ! milkdrop_renderer_suspended_.load (std::memory_order_acquire))
    {
        ResumeMilkdropEditorRendererAfterFloating();
    }

    notifyFloatingWindowsChanged();
    undoTx.reset();

    if (snap.milkdrop.hasVisual)
        SetMilkdropVisualState (snap.milkdrop.visual);
    if (snap.milkdrop.hasWave)
        SetMilkdropWaveState (snap.milkdrop.wave);
    if (y2k::preset::isSafeMilkdropPresetFileName (snap.milkdrop.presetFileName))
        RequestMilkdropPresetByFileName (snap.milkdrop.presetFileName);

    setActiveWorkshopItemId (snap.activeWorkshopItemId);
    activeLayoutPresetId_     = prePresetActivePresetId_;
    if (prePresetDisplayName_.isNotEmpty())
        activePresetDisplayName_ = prePresetDisplayName_;
    activeVerticalPresetSlug_ = workshopPreApplyVerticalSlug_;
    workshopPreApplyVerticalSlug_.clear();
    inPresetBrowseChain_ = false;
    workspace->setActiveLayoutPresetId (activeLayoutPresetId_);
    if (obsGuideDialog_ != nullptr)
        obsGuideDialog_->refreshState();
    persistCurrentLayoutToProcessor();

    if (alwaysOnTopActive)
        setAlwaysOnTopActive (true);
    if (workshopWindow_ != nullptr && workshopWindow_->isVisible())
        workshopWindow_->toFront (false);

    workspace->showStatusToast (y2k::tr ("Reverted to previous setup"));
    workspace->hidePresetRestoreBanner();
    repaint();
    return true;
}

void Y2KmeterAudioProcessorEditor::capturePrePresetSnapshotBeforeSwitch()
{
    if (workspace == nullptr || editorBeingDestructed || initialLayoutLoadActive_)
        return;

    if (! inPresetBrowseChain_ || ! prePresetUserSnapshot_.valid)
    {
        syncFloatingWindowStatesToWorkspace();
        prePresetUserSnapshot_                      = {};
        prePresetUserSnapshot_.valid                = true;
        prePresetUserSnapshot_.layoutTree           = workspace->saveLayoutTree();
        prePresetUserSnapshot_.floatingTree         = workspace->saveFloatingModulesTree (/*includeVirtuPet=*/false);
        prePresetUserSnapshot_.theme                = captureCurrentThemeSnippet();
        prePresetUserSnapshot_.milkdrop.hasVisual   = true;
        prePresetUserSnapshot_.milkdrop.visual      = GetMilkdropVisualState();
        prePresetUserSnapshot_.milkdrop.hasWave     = true;
        prePresetUserSnapshot_.milkdrop.wave        = GetMilkdropWaveState();
        prePresetUserSnapshot_.milkdrop.presetFileName = getBuiltInMilkdropPresetFileNameIfApplicable();
        prePresetUserSnapshot_.isStickLayout        = isStickActive();
        prePresetUserSnapshot_.chromeHidden         = ! isChromeVisible();
        prePresetUserSnapshot_.activeWorkshopItemId = getActiveWorkshopItemId();
        prePresetUserSnapshot_.hostWindowState      = captureHostWindowState (false);
       #if JUCE_WINDOWS
        prePresetUserSnapshot_.stickEdge            = (int) stickEdge;
        prePresetUserSnapshot_.stickThickness       = isStickActive() ? stickEditorThicknessForSave() : 0;
       #endif
        prePresetActivePresetId_ = activeLayoutPresetId_;
        prePresetDisplayName_    = activePresetDisplayName_;
        prePresetVerticalSlug_   = activeVerticalPresetSlug_;
    }

    inPresetBrowseChain_ = true;
}

bool Y2KmeterAudioProcessorEditor::restorePrePresetLayout()
{
    if (! prePresetUserSnapshot_.valid || workspace == nullptr || editorBeingDestructed || isMilkdropExportBusy())
        return false;

    ensureMainWindowVisibleForWorkshop();

    const auto snap          = prePresetUserSnapshot_;
    const int  restoredId    = prePresetActivePresetId_;
    const auto restoredTitle = prePresetDisplayName_;
    const auto restoredSlug  = prePresetVerticalSlug_;
    prePresetUserSnapshot_   = {};
    prePresetVerticalSlug_.clear();
    inPresetBrowseChain_     = false;

    workspace->hidePresetRestoreBanner();

    if (snap.theme.present)
        applyThemeSnippet (snap.theme);

    std::unique_ptr<ModuleWorkspace::ScopedUndoTransaction> undoTx =
        std::make_unique<ModuleWorkspace::ScopedUndoTransaction> (
            *workspace, y2k::tr ("Restore Pre-Preset Layout"),
            /*structural=*/true, /*captureWindow=*/true);

    closeAllFloatingWindowsForLayoutSwap();

    if (snap.isStickLayout)
    {
        if (pseudoFullScreen)
        {
            pseudoFullScreen = false;
            pseudoFullScreenBounds = {};
           #if JUCE_WINDOWS
            pseudoFullScreenRectPx = {};
            pseudoFullScreenWorkPx = {};
            pseudoFullScreenEdgeCheckTicks = 0;
           #endif
            preFullScreenBounds = {};
            preFullScreenRectPx = {};
        }
        applyWorkshopWindowModes (true, snap.stickEdge, snap.stickThickness,
                                  /*wantChromeHidden=*/false, 0, 0);
    }
    else
    {
        applyWorkshopWindowModes (false, 0, 0, /*wantChromeHidden=*/false, 0, 0);
        if (snap.hostWindowState.isValid())
            restoreHostWindowState (snap.hostWindowState);
    }

    if (! floatingWindows_.empty() || ! workspace->getFloatingModuleStatesRaw().empty())
        closeAllFloatingWindowsForLayoutSwap();

    if (snap.milkdrop.hasVisual)
        SetMilkdropVisualState (snap.milkdrop.visual);
    if (snap.milkdrop.hasWave)
        SetMilkdropWaveState (snap.milkdrop.wave);
    if (y2k::preset::isSafeMilkdropPresetFileName (snap.milkdrop.presetFileName))
        RequestMilkdropPresetByFileName (snap.milkdrop.presetFileName);

    if (snap.floatingTree.isValid() && snap.floatingTree.getNumChildren() > 0)
        workspace->loadFloatingModulesFromTree (snap.floatingTree, /*preserveVirtuPet=*/true);

    if (snap.layoutTree.isValid())
        workspace->loadLayoutFromTree (snap.layoutTree, false, /*preserveVirtuPet=*/true);

    if (snap.chromeHidden && isChromeVisible())
    {
        setChromeVisible (false);
        revealArmed = true;
    }

    if (! workspace->getFloatingModuleStatesRaw().empty())
    {
        restoreFloatingWindowsFromWorkspace();
        for (auto& wnd : floatingWindows_)
        {
            if (wnd == nullptr)
                continue;
            if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
                continue;
            if (wnd->isMinimised())
                wnd->setMinimised (false);
            if (! wnd->isVisible())
                wnd->setVisible (true);
        }
        enforceAlwaysFloatingAboveMain();
    }
    else if (hasEmbeddedMilkdropModule() && ! milkdrop_renderer_suspended_.load (std::memory_order_acquire))
    {
        ResumeMilkdropEditorRendererAfterFloating();
    }

    notifyFloatingWindowsChanged();
    undoTx.reset();

    if (snap.milkdrop.hasVisual)
        SetMilkdropVisualState (snap.milkdrop.visual);
    if (snap.milkdrop.hasWave)
        SetMilkdropWaveState (snap.milkdrop.wave);
    if (y2k::preset::isSafeMilkdropPresetFileName (snap.milkdrop.presetFileName))
        RequestMilkdropPresetByFileName (snap.milkdrop.presetFileName);

    activeLayoutPresetId_     = restoredId;
    activePresetDisplayName_  = restoredTitle.isNotEmpty() ? restoredTitle : juce::String ("Custom Layout");
    activeVerticalPresetSlug_ = restoredSlug.isNotEmpty() ? restoredSlug : verticalSlugForLayoutPresetId (restoredId);
    workspace->setActiveLayoutPresetId (activeLayoutPresetId_);
    if (obsGuideDialog_ != nullptr)
        obsGuideDialog_->refreshState();
    setActiveWorkshopItemId (snap.activeWorkshopItemId);
    persistCurrentLayoutToProcessor();

    if (alwaysOnTopActive)
        setAlwaysOnTopActive (true);

    workspace->showStatusToast (y2k::tr ("Restored layout from before switching presets"));
    repaint();
    return true;
}

bool Y2KmeterAudioProcessorEditor::exportLocalSettingsFileFromEditor (const juce::File& dest,
                                                                      juce::String& outError)
{
    if (dest == juce::File{})
    {
        outError = y2k::tr ("Invalid destination file path.");
        return false;
    }

    if (workspace != nullptr)
    {
        syncFloatingWindowStatesToWorkspace();
        workspace->flushPendingLayoutChange();
        persistCurrentLayoutToProcessor();
    }

    juce::XmlElement root ("PROPERTIES");
    auto addVal = [&root] (const char* name, const juce::String& val)
    {
        auto* el = root.createNewChildElement ("VALUE");
        el->setAttribute ("name", name);
        el->setAttribute ("val", val);
    };

    addVal ("settings.schemaVersion", "1");
    addVal ("ui.themeId", juce::String ((int) PinkXP::getCurrentThemeId()));
    addVal ("ui.skinId",  juce::String ((int) PinkXP::getCurrentSkin()));
    addVal ("ui.transparentOpacity", juce::String (PinkXP::getTransparentOpacity(), 3));
    addVal ("ui.chromeVisible", isChromeVisible() ? "1" : "0");
    addVal ("ui.alwaysOnTop",   isAlwaysOnTopActive() ? "1" : "0");
    addVal ("ui.fpsLimit",      juce::String (GetUserRequestedFpsLimit()));
    addVal ("ui.fftSize",       juce::String (GetUserRequestedFftSize()));

    const auto snippet = captureCurrentThemeSnippet();
    if (snippet.isCustom && snippet.shareCode.isNotEmpty())
    {
        addVal ("ui.customSpec", snippet.shareCode);
        addVal ("ui.customThemeName", snippet.themeName);
    }
    else if (snippet.decorActive)
    {
        addVal ("ui.presetPattern", juce::String (snippet.presetPattern));
        addVal ("ui.presetIcon",    juce::String (snippet.presetIcon));
    }

    if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
    {
        const auto b = top->getBounds();
        if (b.getWidth() >= 64 && b.getHeight() >= 32)
        {
            addVal ("window.x", juce::String (b.getX()));
            addVal ("window.y", juce::String (b.getY()));
            addVal ("window.w", juce::String (b.getWidth()));
            addVal ("window.h", juce::String (b.getHeight()));
        }
    }

    juce::MemoryBlock stateMb;
    processor.getStateInformation (stateMb);
    if (stateMb.getSize() > 0)
        addVal ("filterState", stateMb.toBase64Encoding());

    dest.getParentDirectory().createDirectory();
    if (! root.writeTo (dest))
    {
        outError = y2k::tr ("Could not write preset file to disk.");
        return false;
    }

    PinkXP::RememberedFolder::set ("preset", dest);
    if (workspace != nullptr)
        workspace->showStatusToast (y2k::trf ("Saved local preset: {0}", dest.getFileName()));
    return true;
}

bool Y2KmeterAudioProcessorEditor::hotLoadLocalArchiveFile (const juce::File& src,
                                                            juce::String& outError)
{
    if (workspace == nullptr || editorBeingDestructed)
    {
        outError = y2k::tr ("Workspace is not ready.");
        return false;
    }

    if (src == juce::File{} || (! src.existsAsFile() && ! src.isDirectory()))
    {
        outError = y2k::tr ("The selected preset file could not be found.");
        return false;
    }

    // 1) Support .y2kpreset package directory (or selecting manifest.json / payload.xml inside one)
    if (src.isDirectory()
        || src.getFileName().equalsIgnoreCase ("manifest.json")
        || src.getFileName().equalsIgnoreCase ("payload.xml"))
    {
        const juce::File pkgDir = src.isDirectory() ? src : src.getParentDirectory();
        if (pkgDir.getChildFile ("manifest.json").existsAsFile())
        {
            y2k::preset::PresetPackage pkg;
            if (! y2k::preset::loadPackageFromDirectory (pkgDir, pkg, outError))
                return false;
            return applyWorkshopPresetPackage (pkg, outError);
        }
    }

    // 2) Support .y2kpalette color theme files directly
    if (src.getFileExtension().equalsIgnoreCase (".y2kpalette"))
    {
        juce::String themeName;
        y2kpal::ThemeSpec spec;
        auto& lib = PinkXP::ThemeLibrary::instance();
        if (! lib.importFromFile (src, themeName, spec))
        {
            outError = y2k::tr ("Could not parse .y2kpalette theme file.");
            return false;
        }
        capturePrePresetSnapshotBeforeSwitch();
        lib.saveTheme (themeName, spec);
        PinkXP::applyThemeFromSpec (spec, themeName);
        if (PinkXP::activeTypefaceStale())
            applyLanguageChange();
        invalidateDesktopCache();
        workspace->showStatusToast (y2k::trf ("Loaded theme: {0}", themeName));
        repaint();
        return true;
    }

    // 3) Parse XML (.settings <PROPERTIES> from any v1.x/v2.x/v3.x version, or raw <PBEQ_Layout>)
    auto xml = juce::parseXML (src);
    if (xml == nullptr)
    {
        outError = y2k::tr ("Invalid or corrupted preset archive (XML parse failed).");
        return false;
    }

    // 3A) Raw <PBEQ_Layout> XML file compatibility
    if (xml->hasTagName ("PBEQ_Layout"))
    {
        const auto layoutTree = juce::ValueTree::fromXml (*xml);
        if (! layoutTree.isValid())
        {
            outError = y2k::tr ("Invalid layout XML file.");
            return false;
        }

        ensureMainWindowVisibleForWorkshop();
        capturePrePresetSnapshotBeforeSwitch();

        ModuleWorkspace::ScopedUndoTransaction undoTx (
            *workspace, y2k::tr ("Load Local Preset"), /*structural=*/true, /*captureWindow=*/true);

        closeAllFloatingWindowsForLayoutSwap (/*preserveVirtuPet=*/true);
        if (! workspace->loadLayoutFromTree (layoutTree, /*importLegacyFloating=*/true, /*preserveVirtuPet=*/true))
        {
            outError = y2k::tr ("Could not load modules from layout XML.");
            return false;
        }
        if (! workspace->getFloatingModuleStatesRaw().empty())
        {
            restoreFloatingWindowsFromWorkspace();
            enforceAlwaysFloatingAboveMain();
        }
        notifyFloatingWindowsChanged();
        activeLayoutPresetId_    = -1;
        activePresetDisplayName_ = src.getFileNameWithoutExtension();
        workspace->setActiveLayoutPresetId (-1);
        persistCurrentLayoutToProcessor();
        workspace->showStatusToast (y2k::trf ("Loaded preset: {0}", activePresetDisplayName_));
        workspace->showPresetRestoreBanner (activePresetDisplayName_);
        repaint();
        return true;
    }

    // 3B) Standard & legacy .settings (<PROPERTIES>) hot-load with ZERO process restart
    if (! xml->hasTagName ("PROPERTIES"))
    {
        outError = y2k::tr ("Unsupported preset file format.");
        return false;
    }

    std::unordered_map<juce::String, juce::String> props;
    juce::String themeLibXmlString;
    for (auto* child : xml->getChildIterator())
    {
        if (child == nullptr || ! child->hasTagName ("VALUE"))
            continue;
        const auto key = child->getStringAttribute ("name").trim();
        if (key.isEmpty())
            continue;
        if (key == "ui.themeLibrary")
        {
            if (auto* firstSub = child->getFirstChildElement())
                themeLibXmlString = firstSub->toString();
            else
                themeLibXmlString = child->getStringAttribute ("val");
        }
        props[key] = child->getStringAttribute ("val");
    }

    const auto hasKey = [&props] (const char* k) -> bool
    {
        return props.find (juce::String (k)) != props.end();
    };
    const auto getStr = [&props] (const char* k, const juce::String& defVal = {}) -> juce::String
    {
        const auto it = props.find (juce::String (k));
        return (it != props.end()) ? it->second : defVal;
    };
    const auto getInt = [&getStr] (const char* k, int defVal) -> int
    {
        const auto s = getStr (k, {});
        return s.isNotEmpty() ? s.getIntValue() : defVal;
    };
    const auto getBool = [&getStr] (const char* k, bool defVal) -> bool
    {
        const auto s = getStr (k, {}).trim();
        if (s.isEmpty())
            return defVal;
        return s == "1" || s.equalsIgnoreCase ("true") || s.equalsIgnoreCase ("yes");
    };

    const bool looksValidY2KSettings = hasKey ("filterState")
                                    || hasKey ("ui.themeId")
                                    || hasKey ("ui.skinId")
                                    || hasKey ("window.w")
                                    || hasKey ("settings.schemaVersion")
                                    || themeLibXmlString.isNotEmpty();
    if (! looksValidY2KSettings)
    {
        outError = y2k::tr ("This .settings file does not contain valid Y2Kmeter preset data.");
        return false;
    }

    // Pre-decode filterState (if present) before mutating live workspace so a corrupt base64/state aborts cleanly
    juce::MemoryBlock filterStateMb;
    const juce::String filterStateB64 = getStr ("filterState", {}).trim();
    const bool hasFilterState = filterStateB64.isNotEmpty();
    if (hasFilterState)
    {
        if (! filterStateMb.fromBase64Encoding (filterStateB64) || filterStateMb.getSize() == 0)
        {
            outError = y2k::tr ("Corrupted filterState layout data in .settings file.");
            return false;
        }
    }

    ensureMainWindowVisibleForWorkshop();
    capturePrePresetSnapshotBeforeSwitch();

    std::unique_ptr<ModuleWorkspace::ScopedUndoTransaction> undoTx =
        std::make_unique<ModuleWorkspace::ScopedUndoTransaction> (
            *workspace, y2k::tr ("Load Local Preset"),
            /*structural=*/true, /*captureWindow=*/true);

    // Step 1: Merge theme library (additive! Never wipes user's own saved color themes) + hot-apply Theme & Skin
    if (themeLibXmlString.isNotEmpty())
    {
        auto& themeLib = PinkXP::ThemeLibrary::instance();
        themeLib.ensureLoadedFromLibraryFile();
        themeLib.mergeFromXmlString (themeLibXmlString);
    }

    if (hasKey ("ui.themeId"))
    {
        const int savedThemeRaw = getInt ("ui.themeId", (int) PinkXP::ThemeId::blackPink);
        if (savedThemeRaw == (int) PinkXP::ThemeId::custom)
        {
            const juce::String specCode = getStr ("ui.customSpec", {}).trim();
            y2kpal::ThemeSpec spec;
            if (specCode.isNotEmpty() && y2kpal::ThemeSpec::fromShareCode (specCode.toStdString(), spec))
            {
                const juce::String customName = getStr ("ui.customThemeName", "Custom");
                PinkXP::applyThemeFromSpec (spec, customName.isNotEmpty() ? customName : "Custom");
            }
            else
            {
                // Legacy v1.x / v2.x dual-colour custom theme migration
                const juce::Colour primary   = juce::Colour::fromString (getStr ("ui.customPrimary",   "ffec4d85"));
                const juce::Colour secondary = juce::Colour::fromString (getStr ("ui.customSecondary", "ffffffff"));
                PinkXP::applyCustomTheme (primary, secondary);
            }
        }
        else
        {
            PinkXP::ThemeId targetId = PinkXP::ThemeId::blackPink;
            for (const auto& t : PinkXP::getAllThemes())
            {
                if ((int) t.id == savedThemeRaw)
                {
                    targetId = t.id;
                    break;
                }
            }

            PinkXP::PresetDecor decor;
            const int pat = getInt ("ui.presetPattern", -1);
            if (pat >= 0 && pat < y2kpal::kPatternCount)
            {
                decor.active         = true;
                decor.id             = targetId;
                decor.pattern        = static_cast<y2kpal::Pattern> (pat);
                decor.titleIconIndex = getInt ("ui.presetIcon", -1);
            }
            PinkXP::setPresetDecor (decor);
            PinkXP::applyTheme (targetId);
        }
    }

    if (hasKey ("ui.skinId"))
    {
        const int rawSkin = getInt ("ui.skinId", (int) PinkXP::SkinId::pinkXP);
        if (PinkXP::isLegacyGreenScreenSkinInt (rawSkin))
        {
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
            if (! isPluginHost)
                PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        }
        else
        {
            PinkXP::applySkin (PinkXP::skinFromInt (rawSkin));
        }
    }

    if (hasKey ("ui.transparentOpacity"))
    {
        const float op = (float) getStr ("ui.transparentOpacity", "1.0").getDoubleValue();
        PinkXP::setTransparentOpacity (juce::jlimit (PinkXP::kMinTransparentOpacity, 1.0f, op));
    }

    if (PinkXP::activeTypefaceStale())
        applyLanguageChange();

    // Step 2: Hot-apply runtime preferences (strictly preserving audioSetup, autostart, and Steam stats!)
    if (hasKey ("ui.fpsLimit"))
        RestoreFpsLimit (getInt ("ui.fpsLimit", 120));
    if (hasKey ("ui.fftSize"))
        RestoreFftSize (getInt ("ui.fftSize", 2048));
    if (! isPluginHost && hasKey ("ui.alwaysOnTop"))
        setAlwaysOnTopActive (getBool ("ui.alwaysOnTop", true));

    // Step 3: Decode processor filterState & hot-swap window geometry + layout + floating modules
    if (hasFilterState)
    {
        processor.setStateInformation (filterStateMb.getData(), (int) filterStateMb.getSize());

        // 立刻快照刚解包出来的存档数据（避免后续 exitStickMode / enterStickMode / resized 触发
        // persistCurrentLayoutToProcessor 覆盖掉 processor 里刚载入的浮窗与布局 XML！）
        const auto archiveFloatingXml    = processor.getSavedFloatingModulesXml();
        const auto archiveNormalLayout   = processor.getSavedLayoutXml (Y2KmeterAudioProcessor::LayoutSlot::normal);
        const auto archiveMdVisual       = processor.getSavedMilkdropVisualState();
        const auto archiveMdWave         = processor.getSavedMilkdropWaveState();
       #if JUCE_WINDOWS
        const bool wantStick             = ! isPluginHost && processor.isSavedStickActive();
        const auto savedStickEdge        = processor.getSavedStickEdge();
        const int  savedStickThick       = processor.getSavedStickThickness (savedStickEdge);
        const auto archiveStickLayout    = wantStick
            ? processor.getSavedLayoutXml (Y2KmeterAudioProcessor::layoutSlotForStickEdge (savedStickEdge))
            : juce::String{};
       #else
        const bool wantStick             = false;
        const int  savedStickThick       = 0;
        const juce::String archiveStickLayout;
       #endif

        // #16: Guarantee legacy archives saved with L=locked never trap the user in a locked workspace
       #ifndef Y2KMETER_MILKDROP_ONLY
        if (processor.getLayoutLocked())
            processor.setLayoutLocked (false);
        applyLayoutLocked (false, /*initial=*/true);
       #endif

        workspace->setInputGainDb (processor.getAnalysisInputGainDb());

        closeAllFloatingWindowsForLayoutSwap();

        const bool wantChromeVisible = getBool ("ui.chromeVisible", true);
        const bool wantPseudoFs      = ! isPluginHost && getBool ("window.fullscreen", false);

        const int savedWinX = getInt ("window.x", 0);
        const int savedWinY = getInt ("window.y", 0);
        const int savedWinW = getInt ("window.w", -1);
        const int savedWinH = getInt ("window.h", -1);
        const bool hasValidSavedWin = (savedWinW >= 64 && savedWinH >= 32
                                       && savedWinW <= 32768 && savedWinH <= 32768);

        if (wantStick)
        {
           #if JUCE_WINDOWS
            if (pseudoFullScreen)
            {
                pseudoFullScreen = false;
                pseudoFullScreenBounds = {};
                pseudoFullScreenRectPx = {};
                pseudoFullScreenWorkPx = {};
                pseudoFullScreenEdgeCheckTicks = 0;
                preFullScreenBounds = {};
                preFullScreenRectPx = {};
            }
            applyWorkshopWindowModes (true, (int) savedStickEdge, savedStickThick,
                                      /*wantChromeHidden=*/false, 0, 0);
           #endif
        }
        else
        {
            // Expand to Show-equivalent chrome first (matches saveMainWindowBounds Show-equivalent window.{w,h})
            applyWorkshopWindowModes (false, 0, 0, /*wantChromeHidden=*/false, 0, 0);

            if (pseudoFullScreen)
            {
                pseudoFullScreen = false;
                pseudoFullScreenBounds = {};
               #if JUCE_WINDOWS
                pseudoFullScreenRectPx = {};
                pseudoFullScreenWorkPx = {};
                pseudoFullScreenEdgeCheckTicks = 0;
               #endif
                preFullScreenBounds = {};
                preFullScreenRectPx = {};
            }

            auto* top = getTopLevelComponent();
            if (top == nullptr) top = this;

            if (! isPluginHost && top != this && hasValidSavedWin)
            {
                juce::Rectangle<int> target (savedWinX, savedWinY, savedWinW, savedWinH);
                const auto& disp = juce::Desktop::getInstance().getDisplays();
                const juce::Displays::Display* best = nullptr;
                int bestArea = 0;
                for (const auto& d : disp.displays)
                {
                    const auto inter = d.userArea.getIntersection (target);
                    const int  a     = inter.getWidth() * inter.getHeight();
                    if (a > bestArea) { bestArea = a; best = &d; }
                }
                if (best == nullptr)
                {
                    const auto centre = target.getCentre();
                    juce::int64 bestDist = (juce::int64) 1 << 62;
                    for (const auto& d : disp.displays)
                    {
                        const auto ua = d.userArea;
                        if (ua.isEmpty()) continue;
                        const juce::Point<int> nearest (juce::jlimit (ua.getX(), ua.getRight(),  centre.x),
                                                        juce::jlimit (ua.getY(), ua.getBottom(), centre.y));
                        const juce::int64 dx = (juce::int64) nearest.x - (juce::int64) centre.x;
                        const juce::int64 dy = (juce::int64) nearest.y - (juce::int64) centre.y;
                        const juce::int64 dist = dx * dx + dy * dy;
                        if (dist < bestDist) { bestDist = dist; best = &d; }
                    }
                }
                if (best != nullptr && ! best->userArea.isEmpty())
                {
                    const auto ua = best->userArea;
                    const int w2 = juce::jmin (target.getWidth(),  ua.getWidth());
                    const int h2 = juce::jmin (target.getHeight(), ua.getHeight());
                    const int x2 = juce::jlimit (ua.getX(), ua.getRight()  - w2, target.getX());
                    const int y2 = juce::jlimit (ua.getY(), ua.getBottom() - h2, target.getY());
                    target = { x2, y2, w2, h2 };
                }

                const bool prevLock = windowSizeLocked_;
                windowSizeLocked_ = false;
                prepareConstrainerForWindowRestore (target.getWidth(), target.getHeight());
                top->setBounds (target);
                relaxConstrainerForWindowSize (target.getWidth(), target.getHeight());
               #if JUCE_WINDOWS
                if (! y2kScreenSimulationActive())
                    if (const HWND hwnd = y2kGetWindowHwnd (top))
                        y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (hwnd);
                y2kReapplyDwmTransparencyIfActive (top);
               #endif
                windowSizeLocked_ = prevLock;
                syncWindowResizeLimits();
            }
            else if (isPluginHost && hasValidSavedWin)
            {
                const int w = juce::jlimit (400, 8192, savedWinW);
                const int h = juce::jlimit (300, 8192, savedWinH);
                relaxWindowResizeLimits();
                setSize (w, h);
                syncWindowResizeLimits();
            }

            if (wantPseudoFs)
                restorePseudoFullScreen();
        }

        if (! floatingWindows_.empty() || ! workspace->getFloatingModuleStatesRaw().empty())
            closeAllFloatingWindowsForLayoutSwap();

        resized();
        workspace->resized();

        // Push MilkDrop visual & wave state from archive snapshot BEFORE instantiating modules
        SetMilkdropVisualState (archiveMdVisual);
        SetMilkdropWaveState (archiveMdWave);
        if (hasKey ("milkdrop.currentPreset"))
        {
            const int savedMdIdx = getInt ("milkdrop.currentPreset", -1);
            if (savedMdIdx >= 0)
                RequestMilkdropPresetJump (savedMdIdx);
        }

        // Resolve active layout slot XML from archive snapshot (graceful fallback to normal slot if stick slot was empty)
        juce::String savedLayoutXml;
       #if JUCE_WINDOWS
        if (isStickActive() && archiveStickLayout.isNotEmpty())
            savedLayoutXml = archiveStickLayout;
       #endif
        if (savedLayoutXml.isEmpty())
            savedLayoutXml = archiveNormalLayout;

        // Load modern PBEQ_FloatingModules BEFORE layoutTree so legacy inline floating="true"
        // or legacy embedded <Module type="virtuPet"> migrated during loadLayoutFromTree() are
        // merged cleanly without ever being wiped by loadFloatingModulesFromTree().
        if (archiveFloatingXml.isNotEmpty())
        {
            if (auto floatXmlElem = juce::parseXML (archiveFloatingXml))
            {
                auto floatTree = juce::ValueTree::fromXml (*floatXmlElem);
                if (floatTree.isValid() && floatTree.getNumChildren() > 0)
                {
                    auto& displays = juce::Desktop::getInstance().getDisplays();
                    const auto* disp = displays.getDisplayForRect (getScreenBounds());
                    if (disp == nullptr) disp = displays.getPrimaryDisplay();
                    const auto targetArea = (disp != nullptr && ! disp->userArea.isEmpty())
                                                ? disp->userArea
                                                : juce::Rectangle<int> (0, 0, 1280, 720);
                    juce::Array<juce::Rectangle<int>> userAreas;
                    juce::Array<juce::Rectangle<int>> totalAreas;
                    for (const auto& d : displays.displays)
                    {
                        if (! d.userArea.isEmpty() || ! d.totalArea.isEmpty())
                        {
                            userAreas.add  (! d.userArea.isEmpty()  ? d.userArea  : d.totalArea);
                            totalAreas.add (! d.totalArea.isEmpty() ? d.totalArea : d.userArea);
                        }
                    }
                    const auto positioned = y2k::preset::resolveFloatingTreeForDisplays (
                        floatTree, userAreas, totalAreas, targetArea);
                    workspace->loadFloatingModulesFromTree (positioned, /*preserveVirtuPet=*/true);
                }
            }
        }

        bool loadedAnyLayout = false;
        if (savedLayoutXml.isNotEmpty())
        {
            if (auto layoutXmlElem = juce::parseXML (savedLayoutXml))
            {
                auto layoutTree = juce::ValueTree::fromXml (*layoutXmlElem);
                if (layoutTree.isValid() && layoutTree.hasType ("PBEQ_Layout"))
                {
                    // If archive came from a larger display (e.g. 4K) and window had to be clamped down,
                    // proportionally adapt module coordinates so nothing gets stranded off-canvas!
                    const auto canvas = workspace->getCanvasArea();
                    if (! isStickActive() && ! wantPseudoFs && hasValidSavedWin
                        && canvas.getWidth() >= 160 && canvas.getHeight() >= 100)
                    {
                        // 布局 XML 始终以常规 Show 画布坐标持久化，导入时先在 Show 态加载再切换 Hide 拉伸
                        const int chromeDeduct = getChromeHeightPx();
                        const int refCanvasW   = savedWinW;
                        const int refCanvasH   = juce::jmax (100, savedWinH - chromeDeduct);
                        if (canvas.getWidth() < refCanvasW - 24 || canvas.getHeight() < refCanvasH - 24)
                        {
                            layoutTree = y2k::preset::scaleLayoutTreeToCanvas (
                                layoutTree, refCanvasW, refCanvasH, canvas.getWidth(), canvas.getHeight());
                        }
                    }
                    loadedAnyLayout = workspace->loadLayoutFromTree (layoutTree,
                                                                     /*importLegacyFloating=*/true,
                                                                     /*preserveVirtuPet=*/true);
                }
            }
        }
        if (! loadedAnyLayout)
            seedDefaultModules();

        if (! wantChromeVisible && isChromeVisible())
        {
            setChromeVisible (false);
            revealArmed = true;
        }

        if (! workspace->getFloatingModuleStatesRaw().empty())
        {
            restoreFloatingWindowsFromWorkspace();
            for (auto& wnd : floatingWindows_)
            {
                if (wnd == nullptr) continue;
                if (auto* hosted = wnd->getHostedModule(); hosted != nullptr && hosted->getModuleType() == ModuleType::virtuPet)
                    continue;
                if (wnd->isMinimised()) wnd->setMinimised (false);
                if (! wnd->isVisible()) wnd->setVisible (true);
            }
            enforceAlwaysFloatingAboveMain();
        }
        else if (hasEmbeddedMilkdropModule() && ! milkdrop_renderer_suspended_.load (std::memory_order_acquire))
        {
            ResumeMilkdropEditorRendererAfterFloating();
        }

        notifyFloatingWindowsChanged();

        // Re-assert MilkDrop visual/wave after modules exist
        SetMilkdropVisualState (archiveMdVisual);
        SetMilkdropWaveState (archiveMdWave);
    }
    else if (hasKey ("milkdrop.currentPreset"))
    {
        const int savedMdIdx = getInt ("milkdrop.currentPreset", -1);
        if (savedMdIdx >= 0)
            RequestMilkdropPresetJump (savedMdIdx);
    }

    undoTx.reset();

    activeLayoutPresetId_    = -1;
    activePresetDisplayName_ = src.getFileNameWithoutExtension().trim();
    if (activePresetDisplayName_.isEmpty())
        activePresetDisplayName_ = "Local Preset";
    activeVerticalPresetSlug_ = detectVerticalPresetSlugFromText (activePresetDisplayName_);
    workspace->setActiveLayoutPresetId (-1);
    PinkXP::RememberedFolder::set ("preset", src);
    if (obsGuideDialog_ != nullptr)
        obsGuideDialog_->refreshState();

    persistCurrentLayoutToProcessor();
    invalidateDesktopCache();
    if (alwaysOnTopActive)
        setAlwaysOnTopActive (true);

    workspace->showStatusToast (y2k::trf ("Loaded preset: {0}", activePresetDisplayName_));
    workspace->showPresetRestoreBanner (activePresetDisplayName_);
    repaint();
    RequestGlFrame();
    return true;
}

void Y2KmeterAudioProcessorEditor::requestWorkshopWorkspacePreview (std::function<void (juce::Image)> onCaptured)
{
    if (! onCaptured)
        return;

    const uint64_t captureGen = workshopCaptureGen_.fetch_add (1, std::memory_order_acq_rel) + 1u;

    if (! mainWindowHiddenInTray_ && openGLContext.isAttached() && getWidth() >= 64 && getHeight() >= 64)
    {
        {
            std::lock_guard<std::mutex> lk (workshopCaptureMutex_);
            workshopCaptureCallback_ = std::move (onCaptured);
        }
        workshopCapturePending_.store (true, std::memory_order_release);
        openGLContext.triggerRepaint();
        repaint();

        // 250ms safety fallback: if the GL context is occluded/hidden and never renders,
        // fall back to CPU paint so Workshop preview never hangs forever.
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
        juce::Timer::callAfterDelay (250, [safeEd, captureGen]()
        {
            auto* ed = safeEd.getComponent();
            if (ed == nullptr || ed->editorBeingDestructed.load (std::memory_order_acquire))
                return;
            if (ed->workshopCaptureGen_.load (std::memory_order_acquire) != captureGen)
                return;
            if (! ed->workshopCapturePending_.exchange (false, std::memory_order_acq_rel))
                return;
            std::function<void (juce::Image)> cb;
            {
                std::lock_guard<std::mutex> lk (ed->workshopCaptureMutex_);
                cb = std::move (ed->workshopCaptureCallback_);
                ed->workshopCaptureCallback_ = nullptr;
            }
            if (! cb)
                return;
            const int sw = juce::jmax (1, ed->getWidth());
            const int sh = juce::jmax (1, ed->getHeight());
            juce::Image snap (juce::Image::ARGB, sw, sh, true, juce::SoftwareImageType());
            {
                juce::Graphics sg (snap);
                ed->paintEntireComponent (sg, true);
            }
            cb (snap);
        });
        return;
    }

    // Software fallback when OpenGL is not attached or main window is hidden in tray
    const int sw = juce::jmax (1, getWidth());
    const int sh = juce::jmax (1, getHeight());
    juce::Image snap (juce::Image::ARGB, sw, sh, true, juce::SoftwareImageType());
    {
        juce::Graphics sg (snap);
        paintEntireComponent (sg, true);
    }
    onCaptured (snap);
}

void Y2KmeterAudioProcessorEditor::setActiveWorkshopItemId (const juce::String& id)
{
    processor.setActiveWorkshopItemId (id);

    if (workspace != nullptr)
    {
        for (int i = 0; i < workspace->getNumModules(); ++i)
            if (auto* tc = dynamic_cast<TrackCardModule*> (workspace->getModule (i)))
                tc->repaint();
    }
    for (auto& wnd : floatingWindows_)
    {
        if (wnd == nullptr)
            continue;
        if (auto* tc = dynamic_cast<TrackCardModule*> (&wnd->getModulePanel()))
            tc->repaint();
    }
}

juce::String Y2KmeterAudioProcessorEditor::getActiveWorkshopItemId() const
{
    return processor.getActiveWorkshopItemId();
}

void Y2KmeterAudioProcessorEditor::applyVerticalFramePreset (y2k::preset::VerticalFramePresetId id)
{
    if (isPluginHost || isMilkdropExportBusy())
        return;

    // 严格遵守「预设只改布局」原则：仅切换 9:16 竖屏窗口尺寸与瓦片排布，
    // 绝不改动用户当前主题色、皮肤、背景模式或底栏状态！
    const auto lp = (id == y2k::preset::VerticalFramePresetId::crtUnderground)
                        ? ModuleWorkspace::LayoutPreset::verticalCrtUnderground
                  : (id == y2k::preset::VerticalFramePresetId::minimalVocal)
                        ? ModuleWorkspace::LayoutPreset::verticalMinimalVocal
                  : (id == y2k::preset::VerticalFramePresetId::fullBleedBeatMv)
                        ? ModuleWorkspace::LayoutPreset::verticalFullBleedBeatMv
                  : (id == y2k::preset::VerticalFramePresetId::milkdropShortsStage)
                        ? ModuleWorkspace::LayoutPreset::verticalMilkdropShorts
                        : ModuleWorkspace::LayoutPreset::verticalCyberBeat;
    const bool wasLocked = windowSizeLocked_;
    windowSizeLocked_ = false;
    capturePrePresetSnapshotBeforeSwitch();
   #if JUCE_WINDOWS
    if (stickActive)
        exitStickMode();
   #endif
    if (workspace != nullptr && ! floatingWindows_.empty())
    {
        std::vector<std::pair<ModulePanel*, juce::Rectangle<int>>> toDock;
        toDock.reserve (floatingWindows_.size());
        for (const auto& wnd : floatingWindows_)
        {
            if (wnd == nullptr) continue;
            auto* content = wnd->getHostedModule();
            if (content != nullptr && ! content->requiresAlwaysFloating())
                toDock.emplace_back (content, wnd->getSavedBounds());
        }
        for (const auto& item : toDock)
            dockFloatingModule (item.first, item.second);
    }
    if (workspace != nullptr)
    {
        ModuleWorkspace::ScopedUndoTransaction undoTx (
            *workspace, y2k::tr ("Switch layout preset"), /*structural=*/true, /*captureWindow=*/true);
        applyLayoutPreset ((int) lp);
    }
    else
    {
        applyLayoutPreset ((int) lp);
    }
    windowSizeLocked_ = wasLocked;
    syncWindowResizeLimits();

    if (workspace != nullptr)
        workspace->showPresetRestoreBanner (activePresetDisplayName_);

    if (obsGuideDialog_ != nullptr)
        obsGuideDialog_->refreshState();
}

void Y2KmeterAudioProcessorEditor::setWindowSizeLocked (bool locked)
{
    if (isPluginHost || windowSizeLocked_ == locked)
        return;

    windowSizeLocked_ = locked;
    syncWindowResizeLimits();
    if (auto cb = onWindowSizeLockedChanged)
        cb (windowSizeLocked_);
    if (obsGuideDialog_ != nullptr)
        obsGuideDialog_->refreshState();
    if (workspace != nullptr)
        workspace->showStatusToast (y2k::tr (windowSizeLocked_ ? "Window size locked" : "Window size unlocked"));
}

bool Y2KmeterAudioProcessorEditor::isObsGuideDialogOpen() const noexcept
{
    return obsGuideDialog_ != nullptr;
}

void Y2KmeterAudioProcessorEditor::openObsGuideDialog()
{
    if (isPluginHost)
        return;

    if (obsGuideDialog_ != nullptr)
    {
        obsGuideDialog_->refreshState();
        obsGuideDialog_->setVisible (true);
        obsGuideDialog_->toFront (true);
        return;
    }

    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
    y2k::obs::ObsGuideCallbacks cbs;
    cbs.queryState = [safeEd]() -> y2k::obs::ObsGuideState
    {
        y2k::obs::ObsGuideState st;
        if (auto* ed = safeEd.getComponent())
        {
            st.activeBackdrop         = PinkXP::getBackdropMode();
            st.windowSizeLocked       = ed->isWindowSizeLocked();
            st.activeLayoutPresetSlug = ed->getActiveLayoutPresetSlug();
        }
        return st;
    };
    cbs.onSelectBackdrop = [safeEd] (PinkXP::BackdropMode mode)
    {
        if (auto* ed = safeEd.getComponent())
        {
            PinkXP::applyBackdropMode (mode);
            if (ed->obsGuideDialog_ != nullptr)
                ed->obsGuideDialog_->refreshState();
        }
    };
    cbs.onToggleWindowSizeLock = [safeEd] (bool locked)
    {
        if (auto* ed = safeEd.getComponent())
            ed->setWindowSizeLocked (locked);
    };
    cbs.onApplyVerticalPreset = [safeEd] (y2k::preset::VerticalFramePresetId id)
    {
        if (auto* ed = safeEd.getComponent())
            ed->applyVerticalFramePreset (id);
    };
    cbs.onLanguageCycled = [safeEd]()
    {
        if (auto* ed = safeEd.getComponent())
            ed->repaint();
    };
    auto obsDlgToken = std::make_shared<juce::Component::SafePointer<y2k::obs::ObsGuideDialog>>();
    cbs.onCloseRequested = [safeEd, obsDlgToken]()
    {
        juce::MessageManager::callAsync ([safeEd, obsDlgToken]()
        {
            if (auto* ed = safeEd.getComponent())
                if (obsDlgToken->getComponent() != nullptr && ed->obsGuideDialog_.get() == obsDlgToken->getComponent())
                    ed->closeObsGuideDialog();
        });
    };

    const auto anchor = isShowing() ? getScreenBounds() : juce::Rectangle<int> (0, 0, 1280, 720);
    obsGuideDialog_ = std::make_unique<y2k::obs::ObsGuideDialog> (anchor, std::move (cbs));
    *obsDlgToken = obsGuideDialog_.get();
}

void Y2KmeterAudioProcessorEditor::closeObsGuideDialog()
{
    obsGuideDialog_.reset();
}

bool Y2KmeterAudioProcessorEditor::isShareCardDialogOpen() const noexcept
{
    return shareCardDialog_ != nullptr;
}

juce::Rectangle<int> Y2KmeterAudioProcessorEditor::getShareCardCaptureCropLogical() const
{
    const auto full = getLocalBounds();
    if (workspace != nullptr)
    {
        const auto canvasInEditor = workspace->getCanvasArea()
                                        .translated (workspace->getX(), workspace->getY())
                                        .getIntersection (full);
        if (canvasInEditor.getWidth() >= 64 && canvasInEditor.getHeight() >= 64)
            return canvasInEditor;
    }
    return full;
}

juce::Image Y2KmeterAudioProcessorEditor::captureShareCardWorkspaceCpu()
{
    struct ScopedBannerHide
    {
        ModuleWorkspace* ws = nullptr;
        explicit ScopedBannerHide (ModuleWorkspace* w) noexcept : ws (w)
        {
            if (ws != nullptr) ws->setHideRestoreBannerForCapture (true);
        }
        ~ScopedBannerHide()
        {
            if (ws != nullptr) ws->setHideRestoreBannerForCapture (false);
        }
    } hideBanner (workspace.get());
    juce::ignoreUnused (hideBanner);

    const auto crop = getShareCardCaptureCropLogical();
    const int sw = juce::jmax (1, crop.getWidth());
    const int sh = juce::jmax (1, crop.getHeight());
    juce::Image snap (juce::Image::ARGB, sw, sh, true, juce::SoftwareImageType {});
    {
        juce::Graphics sg (snap);
        sg.addTransform (juce::AffineTransform::translation ((float) -crop.getX(), (float) -crop.getY()));
        paintEntireComponent (sg, true);
    }
    return snap;
}

void Y2KmeterAudioProcessorEditor::requestShareCardWorkspaceCapture (std::function<void (juce::Image)> onCaptured)
{
    if (! onCaptured)
        return;

    const auto cropLogical = getShareCardCaptureCropLogical();

    if (openGLContext.isAttached() && getWidth() >= 64 && getHeight() >= 64)
    {
        const uint64_t gen = shareCardCaptureGen_.fetch_add (1, std::memory_order_acq_rel) + 1;
        {
            std::lock_guard<std::mutex> lk (shareCardCaptureMutex_);
            shareCardCaptureCallback_    = std::move (onCaptured);
            shareCardCaptureCropLogical_ = cropLogical;
            shareCardCaptureEditorSize_  = { getWidth(), getHeight() };
        }
        shareCardCapturePending_.store (true, std::memory_order_release);
        openGLContext.triggerRepaint();
        repaint();

        // Bounded 250ms timeout fallback: if GL is frozen/occluded/restoring from tray,
        // atomically clear pending flag and fall back cleanly to pure-CPU SoftwareImageType capture.
        juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
        juce::Timer::callAfterDelay (250, [safeEd, gen]()
        {
            auto* ed = safeEd.getComponent();
            if (ed == nullptr || ed->editorBeingDestructed.load (std::memory_order_acquire))
                return;
            if (ed->shareCardCaptureGen_.load (std::memory_order_acquire) != gen)
                return;
            if (! ed->shareCardCapturePending_.exchange (false, std::memory_order_acq_rel))
                return;

            std::function<void (juce::Image)> cb;
            {
                std::lock_guard<std::mutex> lk (ed->shareCardCaptureMutex_);
                cb = std::move (ed->shareCardCaptureCallback_);
            }
            if (cb)
                cb (ed->captureShareCardWorkspaceCpu());
        });
        return;
    }

    // Pure-CPU SoftwareImageType fallback (headless tests / non-GL environments; zero Direct2D)
    onCaptured (captureShareCardWorkspaceCpu());
}

void Y2KmeterAudioProcessorEditor::openShareCardDialog()
{
    if (isPluginHost || editorBeingDestructed)
        return;

    auto buildCurrentMeta = [this]()
    {
        auto m = y2k::sharecard::ShareCardMetadata::fromCurrentStyle();
        if (workspace != nullptr)
            m.activeModuleNames = workspace->getActiveModuleDisplayNames();

        const WinampModule* activeWinamp = nullptr;
        if (workspace != nullptr)
        {
            for (int i = 0; i < workspace->getNumModules(); ++i)
                if (auto* wa = dynamic_cast<const WinampModule*> (workspace->getModule (i)))
                    { activeWinamp = wa; break; }
        }
        for (const auto& wnd : floatingWindows_)
        {
            if (wnd == nullptr || ! wnd->isVisible())
                continue;
            if (auto* hosted = wnd->getHostedModule())
            {
                const auto disp = getModuleDisplayName (hosted->getModuleType());
                if (disp.isNotEmpty() && ! m.activeModuleNames.contains (disp))
                    m.activeModuleNames.add (disp);
                if (activeWinamp == nullptr)
                    if (auto* wa = dynamic_cast<const WinampModule*> (hosted))
                        activeWinamp = wa;
            }
        }
        if (activeWinamp != nullptr)
        {
            const auto wst = activeWinamp->captureOfflineExportState();
            m.winamp.present      = true;
            m.winamp.skinName     = wst.activeSkinDisplayName;
            m.winamp.trackTitle   = wst.activeTrackTitle;
            m.winamp.albumArt     = wst.coverArtwork;
            m.winamp.deckSnapshot = activeWinamp->captureSoftwareDeckSnapshot();
            m.winamp.hasEq        = wst.hasEq;
            m.winamp.hasPlaylist  = wst.hasPlaylist;
            m.winamp.hasArtDeck   = wst.hasArtDeck;
        }
        return m;
    };

    const auto meta = buildCurrentMeta();
    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);

    requestShareCardWorkspaceCapture ([safeEd, meta] (juce::Image captured) mutable
    {
        auto* ed = safeEd.getComponent();
        if (ed == nullptr || ed->editorBeingDestructed)
            return;

        if (! captured.isValid())
            captured = ed->captureShareCardWorkspaceCpu();

        if (ed->shareCardDialog_ != nullptr)
        {
            ed->shareCardDialog_->updateCapturedWorkspace (std::move (captured), meta);
            ed->shareCardDialog_->setVisible (true);
            ed->shareCardDialog_->toFront (true);
            ed->enforceAlwaysFloatingAboveMain();
            return;
        }

        y2k::sharecard::ShareCardCallbacks cbs;
        auto scCardToken = std::make_shared<juce::Component::SafePointer<y2k::sharecard::ShareCardDialog>>();
        cbs.onCloseRequested = [safeEd, scCardToken]()
        {
            juce::MessageManager::callAsync ([safeEd, scCardToken]()
            {
                if (auto* self = safeEd.getComponent())
                    if (scCardToken->getComponent() != nullptr && self->shareCardDialog_.get() == scCardToken->getComponent())
                        self->closeShareCardDialog();
            });
        };
        cbs.onRecaptureRequested = [safeEd]()
        {
            auto* self = safeEd.getComponent();
            if (self == nullptr || self->editorBeingDestructed)
                return;

            auto freshMeta = y2k::sharecard::ShareCardMetadata::fromCurrentStyle();
            if (self->workspace != nullptr)
                freshMeta.activeModuleNames = self->workspace->getActiveModuleDisplayNames();
            const WinampModule* activeWa = nullptr;
            if (self->workspace != nullptr)
                for (int i = 0; i < self->workspace->getNumModules(); ++i)
                    if (auto* wa = dynamic_cast<const WinampModule*> (self->workspace->getModule (i)))
                        { activeWa = wa; break; }
            for (const auto& wnd : self->floatingWindows_)
            {
                if (wnd == nullptr || ! wnd->isVisible()) continue;
                if (auto* hosted = wnd->getHostedModule())
                {
                    const auto disp = getModuleDisplayName (hosted->getModuleType());
                    if (disp.isNotEmpty() && ! freshMeta.activeModuleNames.contains (disp))
                        freshMeta.activeModuleNames.add (disp);
                    if (activeWa == nullptr)
                        if (auto* wa = dynamic_cast<const WinampModule*> (hosted))
                            activeWa = wa;
                }
            }
            if (activeWa != nullptr)
            {
                const auto wst = activeWa->captureOfflineExportState();
                freshMeta.winamp.present      = true;
                freshMeta.winamp.skinName     = wst.activeSkinDisplayName;
                freshMeta.winamp.trackTitle   = wst.activeTrackTitle;
                freshMeta.winamp.albumArt     = wst.coverArtwork;
                freshMeta.winamp.deckSnapshot = activeWa->captureSoftwareDeckSnapshot();
                freshMeta.winamp.hasEq        = wst.hasEq;
                freshMeta.winamp.hasPlaylist  = wst.hasPlaylist;
                freshMeta.winamp.hasArtDeck   = wst.hasArtDeck;
            }

            self->requestShareCardWorkspaceCapture ([safeEd, freshMeta] (juce::Image freshImg) mutable
            {
                auto* edNow = safeEd.getComponent();
                if (edNow == nullptr || edNow->editorBeingDestructed || edNow->shareCardDialog_ == nullptr)
                    return;
                if (! freshImg.isValid())
                    freshImg = edNow->captureShareCardWorkspaceCpu();
                edNow->shareCardDialog_->updateCapturedWorkspace (std::move (freshImg), std::move (freshMeta));
            });
        };
        cbs.onStatusFeedback = [safeEd] (const juce::String& msg)
        {
            if (auto* self = safeEd.getComponent())
                if (self->workspace != nullptr && msg.isNotEmpty())
                    self->workspace->showStatusToast (msg);
        };
        cbs.onCopyShortCodeRequested = [safeEd]() -> juce::String
        {
            if (auto* self = safeEd.getComponent())
                return self->copyCurrentDeskShortCode (true);
            return {};
        };

        const auto anchor = ed->isShowing() ? ed->getScreenBounds() : juce::Rectangle<int> (0, 0, 1280, 720);
        ed->shareCardDialog_ = std::make_unique<y2k::sharecard::ShareCardDialog> (
            anchor, std::move (captured), meta, std::move (cbs));
        *scCardToken = ed->shareCardDialog_.get();
        ed->enforceAlwaysFloatingAboveMain();
    });
}

void Y2KmeterAudioProcessorEditor::closeShareCardDialog()
{
    shareCardDialog_.reset();
}

bool Y2KmeterAudioProcessorEditor::isExportVideoDialogOpen() const noexcept
{
    return exportVideoDialog_ != nullptr;
}

void Y2KmeterAudioProcessorEditor::openExportVideoDialogWithAudio (const juce::File& audioFile)
{
    if (isPluginHost || editorBeingDestructed)
        return;

    openExportVideoDialog();
    if (audioFile != juce::File{} && audioFile.existsAsFile()
        && exportVideoDialog_ != nullptr
        && exportVideoDialog_->getExportVideoContent() != nullptr)
    {
        PinkXP::RememberedFolder::set ("audio", audioFile);
        exportVideoDialog_->getExportVideoContent()->loadAudioFile (audioFile);
    }
}

void Y2KmeterAudioProcessorEditor::openExportVideoDialog()
{
    if (isPluginHost || editorBeingDestructed)
        return;

    if (exportVideoDialog_ != nullptr)
    {
        exportVideoDialog_->setVisible (true);
        exportVideoDialog_->toFront (true);
        enforceAlwaysFloatingAboveMain();
        return;
    }

    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
    y2k::video_export::ExportVideoCallbacks cbs;
    cbs.queryWorkspaceSnapshot = [safeEd]() -> y2k::video_export::ExportVideoWorkspaceSnapshot
    {
        y2k::video_export::ExportVideoWorkspaceSnapshot snap;
        if (auto* self = safeEd.getComponent())
        {
            snap.backdropMode = PinkXP::getBackdropMode();
            snap.isPluginHost = self->isPluginHost;
            snap.inputGainDb  = self->processor.getAnalysisInputGainDb();
            snap.fftSize      = self->GetUserRequestedFftSize();
            juce::Rectangle<int> canvasScreenRc;
            if (self->workspace != nullptr)
            {
                snap.pureMeterMode = self->workspace->isPureMeterMode();
                snap.layoutXml = self->workspace->saveLayoutAsXml (/*preferNormalUnstretchedBounds=*/false);
                const auto ca  = self->workspace->getCanvasArea();
                if (ca.getWidth() >= 64 && ca.getHeight() >= 64)
                    snap.canvasSize = { ca.getWidth(), ca.getHeight() };
                canvasScreenRc = self->workspace->localAreaToGlobal (ca);

                for (int i = 0; i < self->workspace->getNumModules(); ++i)
                {
                    if (auto* wa = dynamic_cast<WinampModule*> (self->workspace->getModule (i)))
                    {
                        snap.hasWinampSnapshot = true;
                        snap.winampSnapshot    = wa->captureOfflineExportState();
                        break;
                    }
                }
            }

            // Capture ALL visible floating modules (e.g. always-floating Winamp, detached MilkDrop / meters)
            // mapped into workspace canvas coordinates so floating windows composite cleanly into the MP4!
            for (const auto& wnd : self->floatingWindows_)
            {
                if (wnd == nullptr || ! wnd->isVisible())
                    continue;
                auto* hosted = wnd->getHostedModule();
                if (hosted == nullptr || ! hosted->isVisible())
                    continue;

                y2k::video_export::FloatingModuleSnapshot fm;
                fm.type        = hosted->getModuleType();
                fm.moduleState = hosted->saveModuleSpecificState();

                const auto wScreen = wnd->getScreenBounds();
                if (! canvasScreenRc.isEmpty() && wScreen.getWidth() > 0 && wScreen.getHeight() > 0)
                {
                    const int relX = wScreen.getX() - canvasScreenRc.getX();
                    const int relY = wScreen.getY() - canvasScreenRc.getY();
                    fm.boundsInCanvas = { relX, relY, wScreen.getWidth(), wScreen.getHeight() };
                }
                else
                {
                    fm.boundsInCanvas = { 24, 24, juce::jmax (120, hosted->getWidth()), juce::jmax (80, hosted->getHeight()) };
                }

                if (auto* wa = dynamic_cast<WinampModule*> (hosted))
                {
                    snap.hasWinampSnapshot = true;
                    snap.winampSnapshot    = wa->captureOfflineExportState();
                }
                snap.floatingModules.push_back (std::move (fm));
            }

            // Wire strictly NON-BLOCKING async GPU projectM-4 frame provider (docked Editor OR floating/macOS MilkdropModule!)
            juce::Component::SafePointer<MilkdropModule> directMd;
            if (self->floating_milkdrop_count_ > 0)
            {
                for (const auto& wnd : self->floatingWindows_)
                {
                    if (wnd == nullptr || ! wnd->isVisible())
                        continue;
                    if (auto* md = dynamic_cast<MilkdropModule*> (wnd->getHostedModule()))
                    {
                        directMd = md;
                        break;
                    }
                }
            }
           #if JUCE_MAC
            // On macOS, docked MilkDrop runs in its own MilkdropModule::GLView OpenGL context (not Editor's).
            if (directMd == nullptr && self->workspace != nullptr)
            {
                for (int i = 0; i < self->workspace->getNumModules(); ++i)
                {
                    if (auto* md = dynamic_cast<MilkdropModule*> (self->workspace->getModule (i)))
                    {
                        directMd = md;
                        break;
                    }
                }
            }
           #endif

            snap.milkdropAsyncProvider.submit = [safeEd, directMd] (const y2k::video_export::MilkdropFrameRequest& req) -> bool
            {
                if (auto* fmd = directMd.getComponent())
                    if (fmd->submitExportFrameAsync (req.pcmInterleaved, req.numFrames, req.width, req.height, req.exportFps))
                        return true;
                if (auto* ed = safeEd.getComponent())
                    return ed->submitMilkdropExportFrameAsync (req.pcmInterleaved, req.numFrames,
                                                               req.width, req.height, req.exportFps);
                return false;
            };
            snap.milkdropAsyncProvider.poll = [safeEd, directMd] (juce::Image& outImg) -> y2k::video_export::MilkdropPollResult
            {
                if (auto* fmd = directMd.getComponent())
                {
                    const int st = fmd->pollExportFrameAsync (outImg);
                    if (st != 2)
                        return static_cast<y2k::video_export::MilkdropPollResult> (st);
                }
                if (auto* ed = safeEd.getComponent())
                    return static_cast<y2k::video_export::MilkdropPollResult> (ed->pollMilkdropExportFrameAsync (outImg));
                return y2k::video_export::MilkdropPollResult::unavailable;
            };
            snap.milkdropAsyncProvider.cancelPending = [safeEd, directMd]()
            {
                if (auto* fmd = directMd.getComponent())
                    fmd->cancelExportFrameAsync();
                if (auto* ed = safeEd.getComponent())
                    ed->cancelMilkdropExportFrameAsync();
            };
            snap.onMilkdropExportStarted = [safeEd, directMd]()
            {
                if (auto* fmd = directMd.getComponent())
                    fmd->beginExportSession();
                if (auto* ed = safeEd.getComponent())
                    ed->beginMilkdropExportSession();
            };
            snap.onMilkdropExportFinished = [safeEd, directMd]()
            {
                if (auto* fmd = directMd.getComponent())
                    fmd->endExportSession();
                if (auto* ed = safeEd.getComponent())
                    ed->endMilkdropExportSession();
            };
            // P0 hotfix: queryWorkspaceSnapshot MUST be 100% pure & side-effect-free (NEVER request a GL snapshot here!)
            snap.liveMilkdropSnapshot = self->getCachedLiveMilkdropSnapshot();
        }
        return snap;
    };
    cbs.requestLiveMilkdropSnapshot = [safeEd]()
    {
        if (auto* self = safeEd.getComponent())
            if (! self->milkdrop_export_active_.load (std::memory_order_acquire))
                self->requestLiveMilkdropPreviewSnapshot();
    };
    auto expDlgToken = std::make_shared<juce::Component::SafePointer<y2k::video_export::ExportVideoDialog>>();
    cbs.onCloseRequested = [safeEd, expDlgToken]()
    {
        juce::MessageManager::callAsync ([safeEd, expDlgToken]()
        {
            if (auto* self = safeEd.getComponent())
                if (expDlgToken->getComponent() != nullptr && self->exportVideoDialog_.get() == expDlgToken->getComponent())
                    self->closeExportVideoDialog();
        });
    };
    cbs.onStatusFeedback = [safeEd] (const juce::String& msg)
    {
        if (auto* self = safeEd.getComponent())
            if (self->workspace != nullptr && msg.isNotEmpty())
                self->workspace->showStatusToast (msg);
    };

    const auto anchor = isShowing() ? getScreenBounds() : juce::Rectangle<int> (0, 0, 1280, 720);
    exportVideoDialog_ = std::make_unique<y2k::video_export::ExportVideoDialog> (anchor, std::move (cbs));
    *expDlgToken = exportVideoDialog_.get();
    enforceAlwaysFloatingAboveMain();
}

void Y2KmeterAudioProcessorEditor::closeExportVideoDialog()
{
    exportVideoDialog_.reset();
    endMilkdropExportSession();
}

bool Y2KmeterAudioProcessorEditor::computeMilkdropExportRenderSizeForTest (bool hasFboApi,
                                                                           int reqW,
                                                                           int reqH,
                                                                           int physW,
                                                                           int physH,
                                                                           int& outW,
                                                                           int& outH) noexcept
{
    const int cw = juce::jlimit (64, 3840, reqW);
    const int ch = juce::jlimit (64, 2160, reqH);
    if (hasFboApi)
    {
        outW = cw;
        outH = ch;
        return true;
    }
    // Windows projectM-4.dll lacks projectm_opengl_render_frame_fbo -> renders to FBO 0 + glCopyTexSubImage2D!
    // Clamp strictly to live physical backbuffer dimensions so glCopyTexSubImage2D never reads black out-of-bounds strips.
    if (physW < 32 || physH < 32)
        return false;
    outW = juce::jlimit (32, physW, cw);
    outH = juce::jlimit (32, physH, ch);
    return true;
}

bool Y2KmeterAudioProcessorEditor::submitMilkdropExportFrameAsync (const float* pcmInterleaved,
                                                                   int numFrames,
                                                                   int width,
                                                                   int height,
                                                                   int exportFps)
{
    if (editorBeingDestructed.load (std::memory_order_acquire)
        || ! openGLContext.isAttached()
        || ! milkdrop_gl_context_ready_.load (std::memory_order_acquire)
        || ! milkdrop_render_ready_.load (std::memory_order_acquire)
        || milkdrop_export_slot_ == nullptr)
    {
        return false;
    }

    const int w   = juce::jlimit (64, 3840, width);
    const int h   = juce::jlimit (64, 2160, height);
    const int fps = juce::jlimit (24, 120, exportFps);
    milkdrop_export_active_.store (true, std::memory_order_release);
    milkdrop_preview_capture_pending_.store (false, std::memory_order_release);
    milkdrop_preview_capture_in_flight_.store (false, std::memory_order_release);

    auto slot = milkdrop_export_slot_;
    const uint64_t reqId = slot->activeReqId.fetch_add (1, std::memory_order_acq_rel) + 1;
    {
        std::lock_guard<std::mutex> lk (slot->mtx);
        slot->reqId        = reqId;
        slot->reqWidth     = w;
        slot->reqHeight    = h;
        slot->reqFps       = fps;
        slot->reqNumFrames = juce::jmax (0, numFrames);
        if (pcmInterleaved != nullptr && numFrames > 0)
            slot->reqPcm.assign (pcmInterleaved, pcmInterleaved + static_cast<size_t> (numFrames) * 2u);
        else
            slot->reqPcm.clear();
    }
    slot->state.store (1 /*pending*/, std::memory_order_release);

    // Strictly NON-BLOCKING: wake renderOpenGL() on the GL thread where processPendingMilkdropExportOnGl()
    // runs BEFORE JUCE component paint (supports BOTH openglRenderFrameFbo AND Windows FBO-0 + glCopyTexSubImage2D + milkdrop_tint_pass_!)
    RequestGlFrame();
    return true;
}

void Y2KmeterAudioProcessorEditor::processPendingMilkdropExportOnGl()
{
    auto slot = milkdrop_export_slot_;
    if (slot == nullptr || slot->state.load (std::memory_order_acquire) != 1)
        return;

    if (editorBeingDestructed.load (std::memory_order_acquire) || milkdrop_pm_handle_ == nullptr)
    {
        slot->state.store (3 /*failed*/, std::memory_order_release);
        return;
    }

    uint64_t reqId = 0;
    int reqW = 0, reqH = 0, fps = 60, numFrames = 0;
    std::vector<float> pcm;
    {
        std::lock_guard<std::mutex> lk (slot->mtx);
        reqId     = slot->reqId;
        reqW      = slot->reqWidth;
        reqH      = slot->reqHeight;
        fps       = slot->reqFps;
        numFrames = slot->reqNumFrames;
        pcm       = std::move (slot->reqPcm);
    }

    if (slot->activeReqId.load (std::memory_order_acquire) != reqId)
        return;

    using namespace juce::gl;
    auto& api = projectm_api::Api::instance();
    if (! api.isAvailable())
    {
        if (slot->activeReqId.load (std::memory_order_acquire) == reqId)
            slot->state.store (3 /*failed*/, std::memory_order_release);
        return;
    }

    const float dpiScale = static_cast<float> (openGLContext.getRenderingScale());
    const int physW = juce::jmax (1, juce::roundToInt ((float) getWidth()  * dpiScale));
    const int physH = juce::jmax (1, juce::roundToInt ((float) getHeight() * dpiScale));
    const bool useFboApi = api.hasOpenglRenderFrameFbo();

    int renderW = 0, renderH = 0;
    if (! computeMilkdropExportRenderSizeForTest (useFboApi, reqW, reqH, physW, physH, renderW, renderH))
    {
        if (slot->activeReqId.load (std::memory_order_acquire) == reqId)
            slot->state.store (3 /*failed*/, std::memory_order_release);
        return;
    }

    GLint prevFbo = 0;
    glGetIntegerv (GL_FRAMEBUFFER_BINDING, &prevFbo);
    GLint prevVp[4] { 0, 0, 0, 0 };
    glGetIntegerv (GL_VIEWPORT, prevVp);

    if (milkdrop_export_fbo_ == 0)
        glGenFramebuffers (1, &milkdrop_export_fbo_);
    if (milkdrop_export_tex_ == 0)
        glGenTextures (1, &milkdrop_export_tex_);

    if (milkdrop_export_w_ != renderW || milkdrop_export_h_ != renderH)
    {
        glBindFramebuffer (GL_FRAMEBUFFER, milkdrop_export_fbo_);
        glBindTexture (GL_TEXTURE_2D, milkdrop_export_tex_);
        glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, renderW, renderH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, milkdrop_export_tex_, 0);
        milkdrop_export_w_ = renderW;
        milkdrop_export_h_ = renderH;
    }

    bool ok = false;
    std::vector<uint8_t> pixels;
    const double mdExpT0Ms = juce::Time::getMillisecondCounterHiRes();
    glBindFramebuffer (GL_FRAMEBUFFER, milkdrop_export_fbo_);
    if (glCheckFramebufferStatus (GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
    {
        // Lock user's exact active preset for the entire export session (zero random auto-cuts!)
        if (! milkdrop_export_preset_locked_)
        {
            api.setPresetLocked   (milkdrop_pm_handle_, true);
            api.setPresetDuration (milkdrop_pm_handle_, 1e9);
            api.setHardCutEnabled (milkdrop_pm_handle_, false);
            milkdrop_export_preset_locked_ = true;
        }
        if (milkdrop_export_fps_ != fps)
        {
            api.setFps (milkdrop_pm_handle_, fps);
            milkdrop_export_fps_ = fps;
        }
        api.setWindowSize (milkdrop_pm_handle_, (size_t) renderW, (size_t) renderH);
        if (! pcm.empty() && numFrames > 0)
            api.addPcmFloat (milkdrop_pm_handle_, pcm.data(), (unsigned int) numFrames, true);

        if (useFboApi)
        {
            glBindFramebuffer (GL_FRAMEBUFFER, milkdrop_export_fbo_);
            glViewport (0, 0, renderW, renderH);
            glScissor (0, 0, renderW, renderH);
            glEnable (GL_SCISSOR_TEST);
            glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
            glClear (GL_COLOR_BUFFER_BIT);
            api.openglRenderFrameFbo (milkdrop_pm_handle_, milkdrop_export_fbo_);
            glDisable (GL_SCISSOR_TEST);
        }
        else
        {
            // Windows projectM-4.dll path: render to FBO 0 (before JUCE UI paint) -> glCopyTexSubImage2D into milkdrop_export_tex_
            const GLuint defaultFbo = 0;
            glBindFramebuffer (GL_FRAMEBUFFER, defaultFbo);
            glViewport (0, 0, renderW, renderH);
            glScissor (0, 0, renderW, renderH);
            glEnable (GL_SCISSOR_TEST);
            glClearColor (0.0f, 0.0f, 0.0f, 1.0f);
            glClear (GL_COLOR_BUFFER_BIT);
            api.openglRenderFrame (milkdrop_pm_handle_);
            glDisable (GL_SCISSOR_TEST);

            glBindFramebuffer (GL_READ_FRAMEBUFFER, defaultFbo);
            glBindFramebuffer (GL_DRAW_FRAMEBUFFER, milkdrop_export_fbo_);
            glBindTexture (GL_TEXTURE_2D, milkdrop_export_tex_);
            glCopyTexSubImage2D (GL_TEXTURE_2D, 0, 0, 0, 0, 0, renderW, renderH);
            glBindTexture (GL_TEXTURE_2D, 0);
        }

        // Apply user's EXACT live milkdrop_tint_pass_ (Color / Effects / CRT / VHS / Glow / Pixelate / Kaleido!)
        const auto visual_state = GetMilkdropVisualState();
        GLuint readFbo = milkdrop_export_fbo_;
        if (! visual_state.isNeutral() && milkdrop_tint_pass_ != nullptr && milkdrop_tint_pass_->isReady())
        {
            if (milkdrop_export_post_fbo_ == 0)
            {
                glGenFramebuffers (1, &milkdrop_export_post_fbo_);
                glGenTextures (1, &milkdrop_export_post_tex_);
            }
            if (milkdrop_export_post_w_ != renderW || milkdrop_export_post_h_ != renderH)
            {
                glBindTexture (GL_TEXTURE_2D, milkdrop_export_post_tex_);
                glTexImage2D (GL_TEXTURE_2D, 0, GL_RGBA8, renderW, renderH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri (GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glBindTexture (GL_TEXTURE_2D, 0);
                glBindFramebuffer (GL_FRAMEBUFFER, milkdrop_export_post_fbo_);
                glFramebufferTexture2D (GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, milkdrop_export_post_tex_, 0);
                milkdrop_export_post_w_ = renderW;
                milkdrop_export_post_h_ = renderH;
            }
            glBindFramebuffer (GL_FRAMEBUFFER, milkdrop_export_post_fbo_);
            if (glCheckFramebufferStatus (GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
            {
                glViewport (0, 0, renderW, renderH);
                for (int ei = 0; ei < 64 && glGetError() != GL_NO_ERROR; ++ei) {}
                if (milkdrop_tint_pass_->apply (milkdrop_export_tex_, visual_state))
                    readFbo = milkdrop_export_post_fbo_;
            }
        }

        pixels.resize (static_cast<size_t> (renderW) * static_cast<size_t> (renderH) * 4u, 0);
        glBindFramebuffer (GL_FRAMEBUFFER, readFbo);
        glPixelStorei (GL_PACK_ALIGNMENT, 1);
        glReadPixels (0, 0, renderW, renderH, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        milkdrop_export_last_blit_fbo_ = readFbo;
        ok = true;
    }

    // 导出帧耗时 → 网格档位自适应（瓶颈在 projectM 的 CPU per_pixel 解释执行）
    if (ok)
        updateMilkdropExportQuality (juce::Time::getMillisecondCounterHiRes() - mdExpT0Ms, fps);

    glBindFramebuffer (GL_FRAMEBUFFER, static_cast<GLuint> (prevFbo));
    glViewport (prevVp[0], prevVp[1], prevVp[2], prevVp[3]);

    if (slot->activeReqId.load (std::memory_order_acquire) == reqId)
    {
        if (ok)
        {
            std::lock_guard<std::mutex> lk (slot->mtx);
            slot->rgbaPixels = std::move (pixels);
            slot->width      = renderW;
            slot->height     = renderH;
            slot->state.store (2 /*ready*/, std::memory_order_release);
        }
        else
        {
            slot->state.store (3 /*failed*/, std::memory_order_release);
        }
    }
}

int Y2KmeterAudioProcessorEditor::pollMilkdropExportFrameAsync (juce::Image& outImage)
{
    if (milkdrop_export_slot_ == nullptr)
        return 2; // unavailable

    const int st = milkdrop_export_slot_->state.load (std::memory_order_acquire);
    if (st == 1)
        return 1; // pending (zero wait!)
    if (st != 2)
        return 2; // unavailable

    std::vector<uint8_t> rgba;
    int w = 0;
    int h = 0;
    {
        std::lock_guard<std::mutex> lk (milkdrop_export_slot_->mtx);
        rgba = std::move (milkdrop_export_slot_->rgbaPixels);
        w    = milkdrop_export_slot_->width;
        h    = milkdrop_export_slot_->height;
    }
    milkdrop_export_slot_->state.store (0 /*idle*/, std::memory_order_release);

    if (w <= 0 || h <= 0 || rgba.size() < static_cast<size_t> (w) * static_cast<size_t> (h) * 4u)
        return 2;

    // Vertically flip GL bottom-up RGBA buffer into pure SoftwareImageType juce::Image
    outImage = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    juce::Image::BitmapData dstBd (outImage, juce::Image::BitmapData::writeOnly);
    if (dstBd.pixelStride == 4)
    {
      // 逐像素 setPixelColour 在 2K/4K 上是 370 万~830 万次调用，单帧几十到上百毫秒，
      //   导出时每帧都做 → 看起来像"卡在一个地方导不完"。ARGB int 在小端内存里就是
      //   B,G,R,A，按行做一次 32bit 的 R/B 交换即可（上下翻转保持原样）。
      for (int y = 0; y < h; ++y)
      {
        const uint8_t* srcRow = rgba.data() + static_cast<size_t> (h - 1 - y) * static_cast<size_t> (w) * 4u;
        auto* dst32 = reinterpret_cast<juce::uint32*> (dstBd.getLinePointer (y));
        const auto* src32 = reinterpret_cast<const juce::uint32*> (srcRow);
        for (int x = 0; x < w; ++x)
        {
          const juce::uint32 p = src32[x];   // 0xAABBGGRR（字节序 R,G,B,A）
          dst32[x] = 0xFF000000u
                   | ((p & 0x000000FFu) << 16)   // R
                   | (p & 0x0000FF00u)           // G
                   | ((p & 0x00FF0000u) >> 16);  // B
        }
      }
    }
    else
    {
      for (int y = 0; y < h; ++y)
      {
        const uint8_t* srcRow = rgba.data() + static_cast<size_t> (h - 1 - y) * static_cast<size_t> (w) * 4u;
        for (int x = 0; x < w; ++x)
        {
          const uint8_t* px = srcRow + static_cast<size_t> (x) * 4u;
          dstBd.setPixelColour (x, y, juce::Colour::fromRGB (px[0], px[1], px[2]));
        }
      }
    }
    return 0; // ready
}

void Y2KmeterAudioProcessorEditor::cancelMilkdropExportFrameAsync()
{
    if (milkdrop_export_slot_ != nullptr)
    {
        milkdrop_export_slot_->activeReqId.fetch_add (1, std::memory_order_acq_rel);
        milkdrop_export_slot_->state.store (0 /*idle*/, std::memory_order_release);
    }
}

void Y2KmeterAudioProcessorEditor::notifyMilkdropExportStateChanged()
{
    const bool busy = isMilkdropExportBusy();
    auto applyTo = [busy] (MilkdropModule* md)
    {
        if (md == nullptr)
            return;
        if (busy)
            md->onExportSessionStarted();
        else
            md->onExportSessionEnded();
    };

    if (workspace != nullptr)
    {
        for (int i = 0; i < workspace->getNumModules(); ++i)
            applyTo (dynamic_cast<MilkdropModule*> (workspace->getModule (i)));
    }
    for (auto& wnd : floatingWindows_)
    {
        if (wnd != nullptr)
            applyTo (dynamic_cast<MilkdropModule*> (wnd->getHostedModule()));
    }
    repaint();
}

void Y2KmeterAudioProcessorEditor::setVideoExportBusyLockVisual (bool locked)
{
    if (editorBeingDestructed.load (std::memory_order_acquire))
        return;

    if (locked)
    {
        // #10-editor: If Win32 click-through (WS_EX_TRANSPARENT) or Transparent Click-Through backdrop
        // is active on the main window, temporarily suspend WS_EX_TRANSPARENT while the export shield
        // locks the main window so clicking the grayed-out window brings ExportVideoDialog to front!
        if (! isPluginHost && ! exportClickThroughSuspended_)
        {
            auto* top = getTopLevelComponent();
            if (top == nullptr)
                top = this;
           #if JUCE_WINDOWS
            const HWND topHwnd = y2kGetWindowHwnd (top);
            const LONG_PTR prevEx = (topHwnd != nullptr) ? GetWindowLongPtrW (topHwnd, GWL_EXSTYLE) : 0;
            const bool rawTransparent = ((prevEx & (LONG_PTR) WS_EX_TRANSPARENT) != 0);
            const bool rawLayered     = ((prevEx & (LONG_PTR) WS_EX_LAYERED) != 0);
            const bool backdropCt     = PinkXP::isClickThroughBackdrop();
            if (rawTransparent || backdropCt)
            {
                exportClickThroughSuspended_       = true;
                exportSuspendedFromBackdrop_       = backdropCt;
                exportSuspendedRawHwndTransparent_ = rawTransparent;
                exportSuspendedRawHwndWasLayered_  = rawLayered;
                if (topHwnd != nullptr)
                {
                    if (backdropCt || PinkXP::isTransparentBackdrop())
                        y2k::winutil::applyWindowsClickThrough (topHwnd, false, PinkXP::isTransparentBackdrop());
                    else
                        y2k::winutil::applyWindowsLayeredClickThrough (topHwnd, false);
                }
            }
           #elif JUCE_MAC
            if (PinkXP::isClickThroughBackdrop())
            {
                exportClickThroughSuspended_ = true;
                exportSuspendedFromBackdrop_ = true;
                if (void* handle = top->getWindowHandle())
                    y2k::winutil::applyNativeClickThrough (handle, false, PinkXP::isTransparentBackdrop());
            }
           #endif
        }

        // Close any open transient popups/drawers so no theme/palette/preset popup stays clickable while exporting!
        juce::PopupMenu::dismissAllActiveMenus();
        ModulePanel::closeOpenControlDrawers (nullptr, {});
        if (workspace != nullptr)
        {
            workspace->closePaletteForOnboarding();
            workspace->closePresetAccordionPopup();
        }
        closeObsGuideDialog();
        closeShareCardDialog();
        shortCodeInputDialog_.reset();
        if (workshopWindow_ != nullptr && workshopWindow_->isVisible())
            workshopWindow_->setVisible (false);

        if (videoExportBusyShield_ == nullptr)
        {
            juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safeEd (this);
            videoExportBusyShield_ = std::make_unique<y2k::video_export::VideoExportBusyShield> ([safeEd]()
            {
                if (auto* ed = safeEd.getComponent())
                    if (ed->exportVideoDialog_ != nullptr)
                        ed->exportVideoDialog_->toFront (true);
            });
            addChildComponent (*videoExportBusyShield_);
        }
        videoExportBusyShield_->setBounds (getLocalBounds());
        videoExportBusyShield_->setVisible (true);
        videoExportBusyShield_->toFront (false);
    }
    else
    {
        if (videoExportBusyShield_ != nullptr)
            videoExportBusyShield_->setVisible (false);

        if (exportClickThroughSuspended_)
        {
            const bool fromBackdrop = exportSuspendedFromBackdrop_;
            const bool rawTrans     = exportSuspendedRawHwndTransparent_;
            const bool rawLayered   = exportSuspendedRawHwndWasLayered_;
            exportClickThroughSuspended_       = false;
            exportSuspendedFromBackdrop_       = false;
            exportSuspendedRawHwndTransparent_ = false;
            exportSuspendedRawHwndWasLayered_  = false;

            if (! isPluginHost)
            {
                auto* top = getTopLevelComponent();
                if (top == nullptr)
                    top = this;
               #if JUCE_WINDOWS
                if (const HWND topHwnd = y2kGetWindowHwnd (top))
                {
                    if (fromBackdrop && PinkXP::isClickThroughBackdrop())
                    {
                        y2k::winutil::applyWindowsClickThrough (topHwnd, true, PinkXP::isTransparentBackdrop());
                    }
                    else if (! fromBackdrop && rawTrans)
                    {
                        if (rawLayered && ! top->isOpaque())
                            y2k::winutil::applyWindowsLayeredClickThrough (topHwnd, true);
                        else
                            y2k::winutil::applyWindowsClickThrough (topHwnd, true, PinkXP::isTransparentBackdrop());
                    }
                }
               #elif JUCE_MAC
                if (fromBackdrop && PinkXP::isClickThroughBackdrop())
                    if (void* handle = top->getWindowHandle())
                        y2k::winutil::applyNativeClickThrough (handle, true, PinkXP::isTransparentBackdrop());
               #endif
            }
        }
    }

    for (auto& wnd : floatingWindows_)
        if (wnd != nullptr)
            wnd->setExportBusyLocked (locked);

    repaint();
    RequestGlFrame();
}

void Y2KmeterAudioProcessorEditor::beginMilkdropExportSession()
{
    milkdrop_export_active_.store (true, std::memory_order_release);
    milkdrop_preview_capture_pending_.store (false, std::memory_order_release);
    milkdrop_preview_capture_in_flight_.store (false, std::memory_order_release);
    setVideoExportBusyLockVisual (true);
    notifyMilkdropExportStateChanged();
}

void Y2KmeterAudioProcessorEditor::endMilkdropExportSession()
{
    cancelMilkdropExportFrameAsync();
    const bool wasActive = milkdrop_export_active_.exchange (false, std::memory_order_acq_rel);
    if (! editorBeingDestructed.load (std::memory_order_acquire))
        setVideoExportBusyLockVisual (false);
    if (! wasActive)
        return;

    if (! editorBeingDestructed.load (std::memory_order_acquire)
        && openGLContext.isAttached()
        && milkdrop_gl_context_ready_.load (std::memory_order_acquire))
    {
        openGLContext.executeOnGLThread ([this] (juce::OpenGLContext&)
        {
            // Guard against a new export session starting or Editor teardown before this async job runs.
            if (milkdrop_export_active_.load (std::memory_order_acquire)
                || editorBeingDestructed.load (std::memory_order_acquire))
                return;
            using namespace juce::gl;
            if (milkdrop_export_fbo_ != 0)
            {
                glDeleteFramebuffers (1, &milkdrop_export_fbo_);
                milkdrop_export_fbo_ = 0;
            }
            if (milkdrop_export_tex_ != 0)
            {
                glDeleteTextures (1, &milkdrop_export_tex_);
                milkdrop_export_tex_ = 0;
            }
            if (milkdrop_export_post_fbo_ != 0)
            {
                glDeleteFramebuffers (1, &milkdrop_export_post_fbo_);
                milkdrop_export_post_fbo_ = 0;
            }
            if (milkdrop_export_post_tex_ != 0)
            {
                glDeleteTextures (1, &milkdrop_export_post_tex_);
                milkdrop_export_post_tex_ = 0;
            }
            milkdrop_export_w_             = 0;
            milkdrop_export_h_             = 0;
            milkdrop_export_post_w_        = 0;
            milkdrop_export_post_h_        = 0;
            milkdrop_export_fps_           = 0;
            milkdrop_export_preset_locked_ = false;
            milkdrop_export_last_blit_fbo_ = 0;
            milkdrop_export_quality_level_ = -1;
            milkdrop_export_ms_ema_        = 0.0;
            milkdrop_export_grace_         = 0;
            milkdrop_export_slow_          = 0;
            milkdrop_export_fast_          = 0;
            // Item 1: Reset frame throttle & post-tint validity so live real-time audio MilkDrop resumes in <16ms!
            milkdrop_next_render_sec_      = 0.0;
            milkdrop_post_valid_           = false;
            milkdrop_pre_done_             = false;

            if (milkdrop_pm_handle_ != nullptr)
            {
                auto& api = projectm_api::Api::instance();
                if (api.isAvailable())
                {
                    if (milkdrop_last_fbo_w_ > 0 && milkdrop_last_fbo_h_ > 0)
                        api.setWindowSize (milkdrop_pm_handle_, (size_t) milkdrop_last_fbo_w_, (size_t) milkdrop_last_fbo_h_);
                    // 导出期可能为了速度降过网格，退出时恢复 live 档位的网格。
                    api.setMeshSize (milkdrop_pm_handle_,
                                     (size_t) kMilkdropQualityLadder[juce::jlimit (0, kMilkdropQualityLevels - 1,
                                                                                   milkdrop_quality_level_)].meshW,
                                     (size_t) kMilkdropQualityLadder[juce::jlimit (0, kMilkdropQualityLevels - 1,
                                                                                   milkdrop_quality_level_)].meshH);
                    milkdrop_render_ms_ema_  = 0.0;
                    milkdrop_slow_frames_    = 0;
                    milkdrop_fast_frames_    = 0;
                    milkdrop_scale_grace_    = 8;
                    api.setFps (milkdrop_pm_handle_, kMilkdropTargetFps);
                    api.setPresetLocked (milkdrop_pm_handle_, false);
                    api.setPresetDuration (milkdrop_pm_handle_, kMilkdropPresetDuration);
                    api.setHardCutEnabled (milkdrop_pm_handle_, false);
                }
            }
        }, /*blockUntilFinished=*/ false);
        RequestGlFrame();
    }

    if (! editorBeingDestructed.load (std::memory_order_acquire))
        notifyMilkdropExportStateChanged();
}

juce::Image Y2KmeterAudioProcessorEditor::getCachedLiveMilkdropSnapshot()
{
    {
        std::lock_guard<std::mutex> lk (milkdrop_preview_snapshot_mutex_);
        if (milkdrop_live_preview_snapshot_.isValid())
            return milkdrop_live_preview_snapshot_;
    }
    if (floating_milkdrop_count_ > 0)
    {
        std::lock_guard<std::mutex> lk (milkdrop_shared_frame_mutex_);
        if (milkdrop_shared_frame_.isValid())
            return milkdrop_shared_frame_;
    }
    return {};
}

void Y2KmeterAudioProcessorEditor::requestLiveMilkdropPreviewSnapshot()
{
    if (editorBeingDestructed.load (std::memory_order_acquire)
        || milkdrop_export_active_.load (std::memory_order_acquire)
        || ! openGLContext.isAttached()
        || ! milkdrop_render_ready_.load (std::memory_order_acquire))
        return;

    // P0 hotfix: atomic in-flight guard guarantees duplicate GL preview requests can never stack
    if (milkdrop_preview_capture_in_flight_.exchange (true, std::memory_order_acq_rel))
        return;

    milkdrop_preview_capture_pending_.store (true, std::memory_order_release);
    RequestGlFrame();
}

void Y2KmeterAudioProcessorEditor::openWorkshopWindow (int initialTab, int initialPublishKind)
{
    if (isPluginHost || editorBeingDestructed)
        return;

    if (! isPluginHost)
        y2k::workshop_web::ensureRegistered();

    // 全平台工坊自动选源：非 Steam 构建或 Steam 离线无感常驻态自动切入社区全平台工坊（iisaacbeats.cn），
    // Steam 正常在线时默认使用原生 Steam 创意工坊（并可在窗口顶部自由切换双源）
    if (! y2k::steam::workshop::backendLinked() || ! y2k::steam::workshop::available())
    {
        if (y2k::steam::workshop::communityBackendLinked())
            y2k::steam::workshop::setActiveSource (y2k::steam::workshop::ActiveSource::communityWeb);
        else if (! isPluginHost && y2k::steam::backendLinked() && ! y2k::steam::available())
        {
            showSteamResidentHandoffDialog();
            return;
        }
    }

    const auto tab  = static_cast<y2k::workshop_ui::InitialTab> (juce::jlimit (0, 3, initialTab));
    const auto kind = static_cast<y2k::preset::PresetKind> (juce::jlimit (0, 2, initialPublishKind));

    if (workshopWindow_ != nullptr)
    {
        if (workshopWindow_->isMinimised())
            workshopWindow_->setMinimised (false);
        workshopWindow_->selectTab (tab, kind);
        workshopWindow_->setAlwaysOnTop (true);
        workshopWindow_->setVisible (true);
       #if JUCE_MAC
        juce::Process::makeForegroundProcess();
       #endif
        workshopWindow_->toFront (true);
       #if JUCE_WINDOWS
        if (auto* hwnd = reinterpret_cast<HWND> (workshopWindow_->getWindowHandle()))
        {
            BringWindowToTop (hwnd);
            SetForegroundWindow (hwnd);
        }
       #endif
        return;
    }

    y2k::workshop_ui::WorkshopBrowserWindow::HostCallbacks cbs;
    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safe (this);

    cbs.captureCurrentPreset = [safe] (y2k::preset::PresetKind k, const juce::String& title, bool incStickers)
    {
        if (safe == nullptr)
            return y2k::preset::PresetPackage {};
        return safe->captureCurrentWorkshopPreset (k, title, incStickers);
    };

    cbs.getStickerCount = [safe]() -> int
    {
        if (safe == nullptr || safe->workspace == nullptr)
            return 0;
        return safe->workspace->getNumPerlerImages();
    };

    cbs.captureWorkspacePreview = [safe] (std::function<void (juce::Image)> onCap)
    {
        if (safe == nullptr)
            return;
        safe->requestWorkshopWorkspacePreview (std::move (onCap));
    };

    cbs.applyPresetPackage = [safe] (const y2k::preset::PresetPackage& pkg,
                                     y2k::preset::ApplyOptions opts,
                                     juce::String& outErr) -> bool
    {
        if (safe == nullptr)
        {
            outErr = "Editor closed.";
            return false;
        }
        return safe->applyWorkshopPresetPackage (pkg, outErr, opts);
    };

    cbs.savePaletteToLibrary = [] (const y2k::preset::ThemeSnippet& theme,
                                   const juce::String& fallbackName,
                                   juce::String& outMsg) -> bool
    {
        y2kpal::ThemeSpec spec;
        if (theme.shareCode.isEmpty() || ! y2kpal::ThemeSpec::fromShareCode (theme.shareCode.toStdString(), spec))
        {
            outMsg = y2k::tr ("Invalid palette code in Workshop item.");
            return false;
        }
        const auto name = theme.themeName.trim().isNotEmpty() ? theme.themeName.trim() : fallbackName;
        auto& lib = PinkXP::ThemeLibrary::instance();
        lib.ensureLoadedFromLibraryFile();
        if (! lib.saveTheme (name, spec))
        {
            outMsg = y2k::trf ("Library full (max {0}). Delete a theme first.",
                               PinkXP::ThemeLibrary::kMaxUserThemes);
            return false;
        }
        outMsg = y2k::trf ("Saved palette '{0}' to My Themes!", name);
        return true;
    };

    cbs.canRevertPreApply = [safe]() -> bool
    {
        return safe != nullptr && safe->workshopPreApplySnapshot_.valid;
    };

    cbs.revertPreApply = [safe]() -> bool
    {
        return safe != nullptr && safe->revertWorkshopPreApplySnapshot();
    };

    cbs.onActiveWorkshopItemChanged = [safe] (y2k::steam::workshop::ItemId id)
    {
        if (safe != nullptr && id != 0)
        {
            const auto code = y2k::steam::workshop::formatWorkshopCodeId (id);
            safe->setActiveWorkshopItemId (code.empty()
                                               ? juce::String ((juce::uint64) id)
                                               : juce::String (code));
        }
    };

    auto wksDlgToken = std::make_shared<juce::Component::SafePointer<y2k::workshop_ui::WorkshopBrowserWindow>>();
    cbs.onWindowClosed = [safe, wksDlgToken]()
    {
        juce::MessageManager::callAsync ([safe, wksDlgToken]()
        {
            if (safe != nullptr
                && wksDlgToken->getComponent() != nullptr
                && safe->workshopWindow_.get() == wksDlgToken->getComponent())
                safe->workshopWindow_.reset();
        });
    };

    juce::Rectangle<int> anchor;
    if (isShowing())
    {
        anchor = getScreenBounds();
    }
    else
    {
        const auto mp = juce::Desktop::getInstance()
                            .getMainMouseSource()
                            .getScreenPosition()
                            .roundToInt();
        anchor = { mp.x, mp.y, 1, 1 };
    }
   #if JUCE_MAC
    juce::Process::makeForegroundProcess();
   #endif
    workshopWindow_ = std::make_unique<y2k::workshop_ui::WorkshopBrowserWindow> (
        anchor, std::move (cbs), tab, kind);
    *wksDlgToken = workshopWindow_.get();
    #if JUCE_WINDOWS
     if (workshopWindow_ != nullptr)
     {
         if (auto* hwnd = reinterpret_cast<HWND> (workshopWindow_->getWindowHandle()))
         {
             BringWindowToTop (hwnd);
             SetForegroundWindow (hwnd);
         }
     }
    #endif
 }

juce::String Y2KmeterAudioProcessorEditor::copyCurrentDeskShortCode (bool writeOsClipboard)
{
    if (isPluginHost)
        return {};
    const auto pkg = captureCurrentWorkshopPreset (
        y2k::preset::PresetKind::fullSetup,
        activePresetDisplayName_.trim(),
        /*includeStickers=*/false);

    const auto encoded = y2k::preset::encodeDeskShortCode (pkg);
    if (! encoded.ok)
    {
        if (workspace != nullptr)
            workspace->showStatusToast (encoded.errorMessage.isNotEmpty()
                                            ? encoded.errorMessage
                                            : y2k::tr ("Could not generate desk short code."));
        return {};
    }

    // Mark our own freshly generated code as dismissed so refocusing never prompts to re-import it
    const auto digest = y2k::preset::computeShortCodeDigest (encoded.code);
    if (! dismissedShortCodeDigests_.contains (digest))
        dismissedShortCodeDigests_.add (digest);

    if (writeOsClipboard && std::getenv ("Y2KM_TEST_MODE") == nullptr)
        juce::SystemClipboard::copyTextToClipboard (encoded.code);

    const juce::String feedback = encoded.warningMessage.isNotEmpty()
        ? encoded.warningMessage
        : y2k::trf ("Desk short code copied ({0} chars)! Paste into comments to share.",
                    encoded.code.length());
    if (workspace != nullptr)
        workspace->showStatusToast (feedback);
    return feedback;
}

void Y2KmeterAudioProcessorEditor::openShortCodeInputDialog (const juce::String& initialText)
{
    if (isPluginHost || editorBeingDestructed)
        return;
    if (shortCodeInputDialog_ != nullptr)
    {
        shortCodeInputDialog_->setVisible (true);
        shortCodeInputDialog_->toFront (true);
        return;
    }

    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safe (this);
    y2k::ui::ShortCodeInputDialog::Callbacks cbs;
    cbs.onApplyCode = [safe] (const y2k::preset::DecodedShortCode& decoded)
    {
        if (auto* self = safe.getComponent())
            self->applyDecodedDeskShortCode (decoded);
    };
    auto scDlgToken = std::make_shared<juce::Component::SafePointer<y2k::ui::ShortCodeInputDialog>>();
    cbs.onClosed = [safe, scDlgToken]()
    {
        juce::MessageManager::callAsync ([safe, scDlgToken]()
        {
            if (auto* self = safe.getComponent())
                if (scDlgToken->getComponent() != nullptr && self->shortCodeInputDialog_.get() == scDlgToken->getComponent())
                    self->shortCodeInputDialog_.reset();
        });
    };

    const auto anchor = isShowing() ? getScreenBounds() : juce::Rectangle<int> (0, 0, 1280, 720);
    shortCodeInputDialog_ = std::make_unique<y2k::ui::ShortCodeInputDialog> (
        anchor, std::move (cbs), initialText);
    *scDlgToken = shortCodeInputDialog_.get();
}

bool Y2KmeterAudioProcessorEditor::applyDeskShortCodeText (const juce::String& rawText, juce::String* outError)
{
    if (isPluginHost)
        return false;
    const auto decoded = y2k::preset::decodeDeskShortCode (rawText);
    if (! decoded.isValid())
    {
        if (outError != nullptr)
            *outError = decoded.errorMessage;
        if (workspace != nullptr)
            workspace->showStatusToast (decoded.errorMessage.isNotEmpty()
                                            ? decoded.errorMessage
                                            : y2k::tr ("Invalid desk short code."));
        return false;
    }
    return applyDecodedDeskShortCode (decoded, outError);
}

bool Y2KmeterAudioProcessorEditor::applyDecodedDeskShortCode (const y2k::preset::DecodedShortCode& decoded,
                                                              juce::String* outError)
{
    if (isPluginHost || ! decoded.isValid())
        return false;

    const auto digest = y2k::preset::computeShortCodeDigest (decoded.canonicalToken);
    if (! dismissedShortCodeDigests_.contains (digest))
        dismissedShortCodeDigests_.add (digest);

    if (decoded.kind == y2k::preset::DecodedShortCodeKind::offlineSetup)
    {
        juce::String err;
        y2k::preset::ApplyOptions opts;
        opts.allowWindowResize = y2k::prefs::getBool ("workshopAutoFitWindow", true);
        if (! applyWorkshopPresetPackage (decoded.package, err, opts))
        {
            if (outError != nullptr) *outError = err;
            if (workspace != nullptr)
                workspace->showStatusToast (err.isNotEmpty() ? err : y2k::tr ("Failed to apply desk short code."));
            return false;
        }
        return true;
    }

    if (decoded.isWorkshopPointer())
    {
        return applyCloudWorkshopPointer (
            decoded.kind == y2k::preset::DecodedShortCodeKind::workshopSteam,
            decoded.workshopItemId,
            outError);
    }

    return false;
}

bool Y2KmeterAudioProcessorEditor::applyCloudWorkshopPointer (bool isSteamSource,
                                                              uint64_t itemId,
                                                              juce::String* outError)
{
    if (isPluginHost || itemId == 0)
        return false;

    // 1) Fast local path: if Steam UGC already has this Steam item installed locally, apply instantly
    if (isSteamSource && y2k::steam::workshop::available())
    {
        const auto local = y2k::steam::workshop::getLocalItemState (itemId);
        if (local.installed && ! local.installFolder.empty())
        {
            y2k::preset::PresetPackage pkg;
            juce::String loadErr;
            if (y2k::preset::loadPackageFromDirectory (
                    juce::File (juce::String::fromUTF8 (local.installFolder.c_str())), pkg, loadErr))
            {
                y2k::preset::ApplyOptions opts;
                opts.allowWindowResize = y2k::prefs::getBool ("workshopAutoFitWindow", true);
                juce::String applyErr;
                if (applyWorkshopPresetPackage (pkg, applyErr, opts))
                    return true;
                if (outError != nullptr) *outError = applyErr;
                return false;
            }
        }
    }

    // 2) Cross-platform Community Web Workshop path (fetches synced Steam S<id> or Web W<id> package)
    const auto codeId = juce::String (isSteamSource ? "S" : "W") + juce::String ((juce::uint64) itemId);
    if (workspace != nullptr)
        workspace->showStatusToast (y2k::trf ("Downloading Workshop preset Y2K-WKS://{0}...", codeId));

    juce::Component::SafePointer<Y2KmeterAudioProcessorEditor> safe (this);
    y2k::workshop_web::fetchAndLoadPackageByCode (codeId, [safe] (y2k::workshop_web::FetchPackageResult res)
    {
        auto* self = safe.getComponent();
        if (self == nullptr || self->editorBeingDestructed)
            return;

        if (! res.ok)
        {
            if (self->workspace != nullptr)
                self->workspace->showStatusToast (
                    res.errorMessage.isNotEmpty() ? res.errorMessage
                                                  : y2k::tr ("Failed to download Workshop preset."));
            return;
        }

        juce::String applyErr;
        y2k::preset::ApplyOptions opts;
        opts.allowWindowResize = y2k::prefs::getBool ("workshopAutoFitWindow", true);
        if (! self->applyWorkshopPresetPackage (res.package, applyErr, opts))
        {
            if (self->workspace != nullptr)
                self->workspace->showStatusToast (
                    applyErr.isNotEmpty() ? applyErr : y2k::tr ("Failed to apply Workshop preset."));
        }
    });

    if (outError != nullptr)
        outError->clear();
    return true;
}

bool Y2KmeterAudioProcessorEditor::checkClipboardForDeskShortCode (const juce::String& overrideClipboardText)
{
    if (isPluginHost || editorBeingDestructed || workspace == nullptr || isExportVideoDialogOpen())
        return false;

    const bool isTestOverride = overrideClipboardText.isNotEmpty();
    if (! isTestOverride)
    {
        if (std::getenv ("Y2KM_TEST_MODE") != nullptr)
            return false;
    }

    const juce::String rawText = isTestOverride
        ? overrideClipboardText
        : juce::SystemClipboard::getTextFromClipboard();

    if (rawText.isEmpty() || rawText.length() > 16384)
        return false;

    const auto decoded = y2k::preset::decodeDeskShortCode (rawText);
    if (! decoded.isValid())
        return false;

    const auto digest = y2k::preset::computeShortCodeDigest (decoded.canonicalToken);
    if (dismissedShortCodeDigests_.contains (digest))
        return false;

    workspace->showShortCodeImportBanner (decoded.previewSummary, decoded.canonicalToken);
    return true;
}
