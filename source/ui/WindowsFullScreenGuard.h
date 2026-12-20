#pragma once

// ==========================================================
// WindowsFullScreenGuard.h
//   Windows 无边框伪全屏（防真全屏 FSO）与满屏 Hide 悬停浮现纯逻辑。
//
//   根因背景：
//     1) Windows 10/11 下，当无边框顶层窗口（WS_POPUP，含主窗口与独立浮窗）
//        的物理矩形覆盖整块显示器（rcWindow >= rcMonitor）时，系统 Shell 与
//        GPU 驱动（NVIDIA/AMD/Intel WGL）会将其提升为真全屏（FSO / Direct Flip /
//        Independent Flip / RUDEAPP）：
//          · 绕过 DWM Alpha 合成 → 透明 / 透明穿底模式变纯黑；
//          · 压制自动隐藏任务栏弹出，且压住独立顶层弹窗/对话框 Z 序。
//        当用户开启「自动隐藏任务栏」或在无任务栏副屏上时，GetMonitorInfo 的
//        rcWork == rcMonitor，直接贴合 rcWork 就会误触真全屏。
//        解决：在物理像素层面对贴合整屏的矩形，沿自动隐藏任务栏所在边（默认底边）
//        让出 1 物理像素，在所有背景模式与所有入口统一保持"假全屏"（DWM 合成态）。
//     2) Hide 模式下（chromeVisible=false），若窗口铺满整屏（隐藏任务栏 / 无任务栏
//        副屏 / macOS 原生全屏），光标无法离开窗口外围，旧的"离开窗口才解锁
//        revealArmed"会导致工具栏与 Show 按钮永久无法呼出。
//        解决：检测到窗口四边贴满显示器时，自动切换为「顶/底边缘热区浮现」模式：
//        光标离开顶/底工具带即解锁，移回顶部标题带或底部工具带立即浮现 Show 与工具栏。
// ==========================================================

#include <cstdint>

#if defined(_WIN32) && ! defined(Y2K_WINFS_NO_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
#endif

namespace y2k::winfs
{
    enum class ScreenEdge
    {
        bottom = 0,
        top,
        left,
        right
    };

    struct RectPx
    {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;

        constexpr bool isEmpty() const noexcept { return w <= 0 || h <= 0; }
        constexpr int  right()   const noexcept { return x + w; }
        constexpr int  bottom()  const noexcept { return y + h; }

        constexpr bool operator== (const RectPx& o) const noexcept
        {
            return x == o.x && y == o.y && w == o.w && h == o.h;
        }
        constexpr bool operator!= (const RectPx& o) const noexcept
        {
            return ! (*this == o);
        }
    };

    // 窗口物理矩形是否完整覆盖目标显示器的物理总矩形（触发 Windows 真全屏/FSO 的充要条件）
    constexpr bool rectCoversMonitor (RectPx windowRect, RectPx monitorTotal) noexcept
    {
        if (windowRect.isEmpty() || monitorTotal.isEmpty())
            return false;

        return windowRect.x <= monitorTotal.x
            && windowRect.y <= monitorTotal.y
            && windowRect.right() >= monitorTotal.right()
            && windowRect.bottom() >= monitorTotal.bottom();
    }

    // 尝试将 windowRect 的指定边回缩到 monitorTotal 该边内侧 1px，前提是该边并未大幅跨出到邻屏
    constexpr bool tryTrimEdgeInsideMonitor (RectPx& rect,
                                             RectPx monitorTotal,
                                             ScreenEdge edge,
                                             int maxOverhangPx = 16) noexcept
    {
        switch (edge)
        {
            case ScreenEdge::bottom:
                if (rect.bottom() - monitorTotal.bottom() <= maxOverhangPx)
                {
                    const int newBottom = monitorTotal.bottom() - 1;
                    const int newH = newBottom - rect.y;
                    if (newH >= 2)
                    {
                        rect.h = newH;
                        return true;
                    }
                }
                return false;

            case ScreenEdge::top:
                if (monitorTotal.y - rect.y <= maxOverhangPx)
                {
                    const int oldBottom = rect.bottom();
                    const int newTop = monitorTotal.y + 1;
                    const int newH = oldBottom - newTop;
                    if (newH >= 2)
                    {
                        rect.y = newTop;
                        rect.h = newH;
                        return true;
                    }
                }
                return false;

            case ScreenEdge::left:
                if (monitorTotal.x - rect.x <= maxOverhangPx)
                {
                    const int oldRight = rect.right();
                    const int newLeft = monitorTotal.x + 1;
                    const int newW = oldRight - newLeft;
                    if (newW >= 2)
                    {
                        rect.x = newLeft;
                        rect.w = newW;
                        return true;
                    }
                }
                return false;

            case ScreenEdge::right:
                if (rect.right() - monitorTotal.right() <= maxOverhangPx)
                {
                    const int newRight = monitorTotal.right() - 1;
                    const int newW = newRight - rect.x;
                    if (newW >= 2)
                    {
                        rect.w = newW;
                        return true;
                    }
                }
                return false;
        }
        return false;
    }

    // 防止任意无边框窗口物理矩形完整覆盖 monitorTotal（触发 Windows FSO/真全屏）：
    //   · 未覆盖整块屏（常规窗口 / 任务栏可见时的 rcWork）→ 原样返回，零改动；
    //   · 完整覆盖整块屏（自动隐藏任务栏 / 无任务栏副屏 / 手动拉满）→ 优先沿
    //     preferredEdge 让出 1 物理像素（多屏跨屏时自动避开跨屏边，绝不截断另一块屏）。
    constexpr RectPx avoidTrueFullScreenRect (RectPx windowRect,
                                              RectPx monitorTotal,
                                              ScreenEdge preferredEdge = ScreenEdge::bottom) noexcept
    {
        if (! rectCoversMonitor (windowRect, monitorTotal))
            return windowRect;

        RectPx out = windowRect;
        if (tryTrimEdgeInsideMonitor (out, monitorTotal, preferredEdge))
            return out;

        // 首选边大幅跨到了邻屏（如跨双屏横铺时首选边为右/左）：依次尝试其余贴边方向
        const ScreenEdge fallbacks[4] = {
            ScreenEdge::bottom, ScreenEdge::top, ScreenEdge::right, ScreenEdge::left
        };
        for (const auto edge : fallbacks)
        {
            if (edge == preferredEdge)
                continue;
            if (tryTrimEdgeInsideMonitor (out, monitorTotal, edge))
                return out;
        }

        return windowRect;
    }

    // 计算 Windows 伪全屏的安全物理目标矩形（始终保持假全屏 / DWM 合成态）：
    //   · 任务栏常显时 monitorWork < monitorTotal → 原样返回 monitorWork；
    //   · 任务栏自动隐藏或无任务栏副屏时 monitorWork == monitorTotal → 沿隐藏任务栏所在边
    //     让出 1 物理像素，既彻底阻断 FSO 黑屏，也保留任务栏边缘唤醒像素。
    constexpr RectPx computeSafePseudoFullScreenRect (RectPx monitorWork,
                                                      RectPx monitorTotal,
                                                      ScreenEdge autoHideEdge = ScreenEdge::bottom) noexcept
    {
        if (monitorWork.isEmpty())
            return {};

        return avoidTrueFullScreenRect (monitorWork, monitorTotal, autoHideEdge);
    }

    // Stick 模式是否应向 Windows 注册 AppBar（SHAppBarMessage 压缩系统桌面工作区 rcWork）：
    //   · 透明覆层 / 透明穿底模式下不占用系统工作区，避免触发 SPI_SETWORKAREA 挤动桌面图标
    //     与 Godot 等基于可用工作区定位的桌面挂机游戏；改走非侵入式屏幕边缘贴边悬浮。
    //   · 普通/绿幕模式下默认保留既有 AppBar 行为（并允许用户显式关闭工作区挤占）。
    constexpr bool shouldReserveStickAppBarWorkArea (bool isTransparentBackdrop,
                                                     bool userWantsWorkAreaReserve = true) noexcept
    {
        return userWantsWorkAreaReserve && ! isTransparentBackdrop;
    }

    // 非侵入式 Stick 贴边物理矩形计算（不注册 AppBar、不压缩 rcWork，同时自动规避真全屏 FSO）：
    constexpr RectPx computeOverlayStickRectPx (RectPx monitorWork,
                                                RectPx monitorTotal,
                                                ScreenEdge stickEdge,
                                                int thicknessPx,
                                                ScreenEdge autoHideEdge = ScreenEdge::bottom) noexcept
    {
        if (monitorWork.isEmpty() || thicknessPx <= 0)
            return {};

        const bool vertical = (stickEdge == ScreenEdge::left || stickEdge == ScreenEdge::right);
        const int minT = vertical ? 160 : 80;
        const int maxT = vertical ? ((monitorWork.w * 2 / 3) > 200 ? (monitorWork.w * 2 / 3) : 200)
                                  : ((monitorWork.h * 2 / 3) > 120 ? (monitorWork.h * 2 / 3) : 120);
        int t = thicknessPx;
        if (t < minT) t = minT;
        if (t > maxT) t = maxT;
        if (vertical && t > monitorWork.w) t = monitorWork.w;
        if (! vertical && t > monitorWork.h) t = monitorWork.h;

        RectPx out {};
        switch (stickEdge)
        {
            case ScreenEdge::bottom:
                out = { monitorWork.x, monitorWork.bottom() - t, monitorWork.w, t };
                break;
            case ScreenEdge::left:
                out = { monitorWork.x, monitorWork.y, t, monitorWork.h };
                break;
            case ScreenEdge::right:
                out = { monitorWork.right() - t, monitorWork.y, t, monitorWork.h };
                break;
            case ScreenEdge::top:
            default:
                out = { monitorWork.x, monitorWork.y, monitorWork.w, t };
                break;
        }
        return avoidTrueFullScreenRect (out, monitorTotal, autoHideEdge);
    }

    // Windows 透明覆层模式（BackdropMode::transparent，非全窗穿底）空白画布缝隙跨进程点击穿透判定：
    //   仅当光标位于窗内纯透明空白缝隙（未命中任何模块/贴画/顶底栏热区/抽屉/缩放边带，且无弹窗/拖拽）时穿透，
    //   使底下的桌面图标与其他桌面挂机游戏可直接悬停和点击，同时保持模块与工具栏完整可交互。
    struct TransparentGapPassThroughInput
    {
        bool isTransparentOverlayMode    = false;
        bool canvasBackdropVisible       = false;
        bool cursorInsideWindow          = false;
        bool cursorOverInteractiveRegion = false;
        bool anyMouseButtonDown          = false;
        bool currentlyPassingThrough     = false; // 按住鼠标键期间保持当前穿透态，避免拖桌面或拖模块中途跳变
        bool draggingOrResizing          = false;
        bool modalOrTransientOverlayOpen = false;
    };

    constexpr bool shouldPassThroughTransparentGap (const TransparentGapPassThroughInput& in) noexcept
    {
        if (! in.isTransparentOverlayMode || in.canvasBackdropVisible)
            return false;
        if (in.draggingOrResizing || in.modalOrTransientOverlayOpen)
            return false;
        if (in.anyMouseButtonDown)
            return in.currentlyPassingThrough;
        return in.cursorInsideWindow && ! in.cursorOverInteractiveRegion;
    }

    // 判定窗口是否已四边贴满所在显示器（光标难以移出窗口外围，如隐藏任务栏伪全屏 /
    //   无任务栏副屏 / macOS 原生全屏）。用于 Hide 模式自动切换为「顶/底边缘热区浮现」。
    constexpr bool isWindowFillingMonitor (RectPx windowRect,
                                           RectPx monitorTotal,
                                           int edgeTolerancePx = 4) noexcept
    {
        if (windowRect.isEmpty() || monitorTotal.isEmpty())
            return false;

        return windowRect.x <= monitorTotal.x + edgeTolerancePx
            && windowRect.y <= monitorTotal.y + edgeTolerancePx
            && windowRect.right() >= monitorTotal.right() - edgeTolerancePx
            && windowRect.bottom() >= monitorTotal.bottom() - edgeTolerancePx;
    }

    // Hide 模式悬停浮现状态机单步更新（纯函数，便于单测验证所有边界条件）：
    //   · edgeBandMode=false（常规窗口 / 任务栏常显 / Stick 条）：
    //       以 insideWindow 作为触发域 —— 点 Hide 后移出窗口即解锁，移入即浮现，离开 > graceMs 收起。
    //   · edgeBandMode=true（铺满整屏的窗口：隐藏任务栏 / 无任务栏副屏 / macOS 原生全屏）：
    //       以 insideWindow && inChromeEdgeZone 作为触发域 —— 点 Hide 后光标移出顶/底工具带
    //       （进入画布中央或移出窗口）即立刻解锁，移回顶部标题带或底部工具带立刻浮现 Show 与工具栏，
    //       离开工具带 > graceMs 自动收起，彻底杜绝"看不到 Show 按钮"的死锁。
    struct HideRevealState
    {
        bool     revealed     = false;
        bool     armed        = false;
        uint32_t lastActiveMs = 0;
    };

    struct HideRevealInput
    {
        bool     edgeBandMode     = false;
        bool     insideWindow     = false;
        bool     inChromeEdgeZone = false;
        bool     busy             = false;
        uint32_t nowMs            = 0;
        uint32_t hideGraceMs      = 250;
    };

    constexpr HideRevealState stepHideChromeReveal (HideRevealState state,
                                                    const HideRevealInput& in) noexcept
    {
        const bool triggerActive = in.edgeBandMode
                                       ? (in.insideWindow && in.inChromeEdgeZone)
                                       : in.insideWindow;

        if (triggerActive)
            state.lastActiveMs = in.nowMs;
        else
            state.armed = true;

        if (in.busy)
            return state;

        if (triggerActive && state.armed)
            state.revealed = true;
        else if (! triggerActive && state.revealed
                 && (uint32_t) (in.nowMs - state.lastActiveMs) > in.hideGraceMs)
            state.revealed = false;

        return state;
    }

    // 纯仪表隐藏模式「鼠标悬停退出提示」状态机（纯函数，便于单测全覆盖）：
    //   · 目的：隐藏模式防迷路保护 —— 入场短暂 Toast 消失后，用户只要把鼠标悬停/移动到
    //     软件窗口内，界面顶部居中即显示如何退出隐藏模式的提示；移出窗口后迅速淡出；
    //     若光标在窗口内静止超过 idleHoldMs（默认 3000ms，例如全屏看奶滴或挂机忘移走鼠标），
    //     自动平滑淡出至 0 像素，再次移动光标（>= moveThresholdPx）立即重新提示。
    struct PureMeterHoverHintState
    {
        bool     visible         = false;
        bool     armed           = false;
        bool     wasInsideWindow = false;
        bool     hasLastCursor   = false;
        int      lastCursorX     = 0;
        int      lastCursorY     = 0;
        uint32_t lastActivityMs  = 0;
        uint32_t leaveStartMs    = 0;
        bool     leaving         = false;
        float    leaveStartAlpha = 1.0f;
        float    alpha           = 0.0f;
    };

    struct PureMeterHoverHintInput
    {
        bool     insideWindow      = false;
        int      cursorX           = 0;
        int      cursorY           = 0;
        bool     modalOpen         = false;  // 右键菜单/模态框打开时立即让位隐藏
        bool     mouseButtonDown   = false;  // 鼠标按键按下期间暂停计时避免闪烁
        bool     suppressedByToast = false;  // 入场 Toast 显示期间不重复叠画
        uint32_t nowMs             = 0;
        uint32_t idleHoldMs        = 3000;
        uint32_t leaveGraceMs      = 180;
        uint32_t fadeOutMs         = 350;
        int      moveThresholdPx   = 3;
    };

    constexpr PureMeterHoverHintState stepPureMeterHoverHint (PureMeterHoverHintState state,
                                                              const PureMeterHoverHintInput& in) noexcept
    {
        if (in.modalOpen)
        {
            state.visible         = false;
            state.leaving         = false;
            state.leaveStartAlpha = 0.0f;
            state.alpha           = 0.0f;
            state.wasInsideWindow = in.insideWindow;
            if (in.insideWindow)
            {
                state.hasLastCursor = true;
                state.lastCursorX   = in.cursorX;
                state.lastCursorY   = in.cursorY;
            }
            else
            {
                state.hasLastCursor = false;
            }
            return state;
        }

        const bool justEntered = in.insideWindow && ! state.wasInsideWindow;
        const bool justLeft    = ! in.insideWindow && state.wasInsideWindow;

        bool moved = false;
        if (in.insideWindow)
        {
            if (state.hasLastCursor)
            {
                int dx = in.cursorX - state.lastCursorX;
                int dy = in.cursorY - state.lastCursorY;
                if (dx < 0) dx = -dx;
                if (dy < 0) dy = -dy;
                moved = (dx >= in.moveThresholdPx || dy >= in.moveThresholdPx);
            }
            if (! state.hasLastCursor || moved || justEntered)
            {
                state.hasLastCursor = true;
                state.lastCursorX   = in.cursorX;
                state.lastCursorY   = in.cursorY;
            }
        }
        else
        {
            state.hasLastCursor = false;
        }

        // 入场短暂 Toast 展示期间：保持追踪坐标与离窗武装状态，但不重复叠画第二条横幅
        if (in.suppressedByToast)
        {
            if (! in.insideWindow)
                state.armed = true;
            state.visible         = false;
            state.leaving         = false;
            state.leaveStartAlpha = 0.0f;
            state.alpha           = 0.0f;
            state.wasInsideWindow = in.insideWindow;
            return state;
        }

        if (! in.insideWindow)
        {
            state.armed           = true;
            state.wasInsideWindow = false;

            if (justLeft && state.visible)
            {
                state.leaving         = true;
                state.leaveStartMs    = in.nowMs;
                state.leaveStartAlpha = (state.alpha > 0.0f) ? state.alpha : 1.0f;
            }

            if (in.mouseButtonDown)
                return state;

            if (state.visible)
            {
                if (! state.leaving)
                {
                    state.leaving         = true;
                    state.leaveStartMs    = in.nowMs;
                    state.leaveStartAlpha = (state.alpha > 0.0f) ? state.alpha : 1.0f;
                }
                const uint32_t sinceLeave = (uint32_t) (in.nowMs - state.leaveStartMs);
                if (sinceLeave <= in.leaveGraceMs)
                {
                    state.alpha = state.leaveStartAlpha;
                }
                else
                {
                    const uint32_t fadeElapsed = sinceLeave - in.leaveGraceMs;
                    if (in.fadeOutMs == 0 || fadeElapsed >= in.fadeOutMs)
                    {
                        state.visible         = false;
                        state.leaving         = false;
                        state.leaveStartAlpha = 0.0f;
                        state.alpha           = 0.0f;
                    }
                    else
                    {
                        const float ratio = 1.0f - (float) fadeElapsed / (float) in.fadeOutMs;
                        state.alpha = state.leaveStartAlpha * ratio;
                    }
                }
            }
            else
            {
                state.leaving         = false;
                state.leaveStartAlpha = 0.0f;
                state.alpha           = 0.0f;
            }
            return state;
        }

        // 光标在软件窗口内：
        state.wasInsideWindow = true;
        state.leaving         = false;

        if (in.mouseButtonDown)
            return state;

        // 只要移入窗口或在窗口内主动移动光标，立即武装并唤醒提示
        if (justEntered || moved)
        {
            state.armed           = true;
            state.visible         = true;
            state.lastActivityMs  = in.nowMs;
            state.leaveStartAlpha = 1.0f;
            state.alpha           = 1.0f;
            return state;
        }

        // 光标静止在窗口内：超过 idleHoldMs 自动平滑淡出，直到下次移动光标再唤醒
        if (! state.visible)
        {
            state.alpha = 0.0f;
            return state;
        }

        const uint32_t idleElapsed = (uint32_t) (in.nowMs - state.lastActivityMs);
        if (idleElapsed <= in.idleHoldMs)
        {
            state.alpha = 1.0f;
        }
        else
        {
            const uint32_t fadeElapsed = idleElapsed - in.idleHoldMs;
            if (in.fadeOutMs == 0 || fadeElapsed >= in.fadeOutMs)
            {
                state.visible         = false;
                state.leaveStartAlpha = 0.0f;
                state.alpha           = 0.0f;
            }
            else
            {
                state.alpha = 1.0f - (float) fadeElapsed / (float) in.fadeOutMs;
            }
        }
        return state;
    }

#if defined(_WIN32) && ! defined(Y2K_WINFS_NO_WIN32)
    inline ScreenEdge mapWinAppBarEdge (UINT uEdge) noexcept
    {
        switch (uEdge)
        {
            case ABE_TOP:   return ScreenEdge::top;
            case ABE_LEFT:  return ScreenEdge::left;
            case ABE_RIGHT: return ScreenEdge::right;
            default:        return ScreenEdge::bottom;
        }
    }

    // 查询指定显示器上自动隐藏任务栏所在的屏幕边（优先按显示器精确查询 ABM_GETAUTOHIDEBAREX，
    // 再回退主任务栏 ABM_GETTASKBARPOS，无任务栏副屏默认让出底边）。
    inline ScreenEdge detectAutoHideTaskbarEdgePx (RectPx monitorTotal) noexcept
    {
       #ifndef ABM_GETAUTOHIDEBAREX
        constexpr DWORD kAbmGetAutoHideBarEx = 0x0000000bu;
       #else
        constexpr DWORD kAbmGetAutoHideBarEx = ABM_GETAUTOHIDEBAREX;
       #endif

        const UINT edges[4] = { ABE_BOTTOM, ABE_TOP, ABE_LEFT, ABE_RIGHT };
        for (const UINT edge : edges)
        {
            APPBARDATA abd {};
            abd.cbSize   = sizeof (abd);
            abd.uEdge    = edge;
            abd.rc.left   = monitorTotal.x;
            abd.rc.top    = monitorTotal.y;
            abd.rc.right  = monitorTotal.right();
            abd.rc.bottom = monitorTotal.bottom();
            if (SHAppBarMessage (kAbmGetAutoHideBarEx, &abd) != 0)
                return mapWinAppBarEdge (edge);
        }

        APPBARDATA stateAbd {};
        stateAbd.cbSize = sizeof (stateAbd);
        const UINT_PTR state = SHAppBarMessage (ABM_GETSTATE, &stateAbd);
        if ((state & ABS_AUTOHIDE) != 0)
        {
            APPBARDATA posAbd {};
            posAbd.cbSize = sizeof (posAbd);
            if (SHAppBarMessage (ABM_GETTASKBARPOS, &posAbd) != FALSE)
            {
                const bool touchesMonitor =
                    posAbd.rc.right  >= monitorTotal.x && posAbd.rc.left <= monitorTotal.right()
                 && posAbd.rc.bottom >= monitorTotal.y && posAbd.rc.top  <= monitorTotal.bottom();
                if (touchesMonitor)
                    return mapWinAppBarEdge (posAbd.uEdge);
            }
        }

        return ScreenEdge::bottom;
    }

    inline bool getWin32MonitorRectsPx (HWND hwnd, RectPx& outWork, RectPx& outTotal) noexcept
    {
        if (hwnd == nullptr)
            return false;

        const HMONITOR mon = MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST);
        if (mon == nullptr)
            return false;

        MONITORINFO mi {};
        mi.cbSize = sizeof (mi);
        if (GetMonitorInfoW (mon, &mi) == FALSE)
            return false;

        outWork  = { (int) mi.rcWork.left,    (int) mi.rcWork.top,
                     (int) (mi.rcWork.right    - mi.rcWork.left),
                     (int) (mi.rcWork.bottom   - mi.rcWork.top) };
        outTotal = { (int) mi.rcMonitor.left, (int) mi.rcMonitor.top,
                     (int) (mi.rcMonitor.right - mi.rcMonitor.left),
                     (int) (mi.rcMonitor.bottom - mi.rcMonitor.top) };
        return ! outTotal.isEmpty();
    }

    inline bool getWin32WindowRectPx (HWND hwnd, RectPx& outRect) noexcept
    {
        if (hwnd == nullptr)
            return false;

        RECT r {};
        if (GetWindowRect (hwnd, &r) == FALSE)
            return false;

        outRect = { (int) r.left, (int) r.top,
                    (int) (r.right - r.left),
                    (int) (r.bottom - r.top) };
        return ! outRect.isEmpty();
    }

    // 检查顶层 HWND 当前是否真实覆盖其所在显示器的物理总矩形
    inline bool isWin32HwndCoveringMonitorPx (HWND hwnd) noexcept
    {
        RectPx winRect, monWork, monTotal;
        if (! getWin32WindowRectPx (hwnd, winRect)
            || ! getWin32MonitorRectsPx (hwnd, monWork, monTotal))
            return false;

        return rectCoversMonitor (winRect, monTotal);
    }

    // 若顶层无边框 HWND 意外覆盖了所在显示器的整块物理屏幕（例如历史存档、手动拉满、
    // 或切透明背景瞬间），立即将其收缩 1 物理像素退出真全屏态。返回 true 表示执行了修正。
    inline bool ensureWin32HwndAvoidsTrueFullScreen (HWND hwnd) noexcept
    {
        if (hwnd == nullptr || IsIconic (hwnd) != FALSE)
            return false;

        RectPx winRect, monWork, monTotal;
        if (! getWin32WindowRectPx (hwnd, winRect)
            || ! getWin32MonitorRectsPx (hwnd, monWork, monTotal))
            return false;

        if (! rectCoversMonitor (winRect, monTotal))
            return false;

        const ScreenEdge edge = detectAutoHideTaskbarEdgePx (monTotal);
        const RectPx safeRect = avoidTrueFullScreenRect (winRect, monTotal, edge);
        if (safeRect == winRect || safeRect.isEmpty())
            return false;

        return MoveWindow (hwnd, safeRect.x, safeRect.y, safeRect.w, safeRect.h, TRUE) != FALSE;
    }
#endif
} // namespace y2k::winfs
