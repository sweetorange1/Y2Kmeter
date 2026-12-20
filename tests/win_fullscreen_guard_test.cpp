#define Y2K_WINFS_NO_WIN32 1
#include "source/ui/WindowsFullScreenGuard.h"

#include <cstdio>

namespace
{
int failures = 0;

void check (bool condition, const char* message)
{
    if (! condition)
    {
        std::printf ("FAIL: %s\n", message);
        ++failures;
    }
}

using y2k::winfs::HideRevealInput;
using y2k::winfs::HideRevealState;
using y2k::winfs::PureMeterHoverHintInput;
using y2k::winfs::PureMeterHoverHintState;
using y2k::winfs::RectPx;
using y2k::winfs::ScreenEdge;
using y2k::winfs::TransparentGapPassThroughInput;
using y2k::winfs::avoidTrueFullScreenRect;
using y2k::winfs::computeOverlayStickRectPx;
using y2k::winfs::computeSafePseudoFullScreenRect;
using y2k::winfs::isWindowFillingMonitor;
using y2k::winfs::rectCoversMonitor;
using y2k::winfs::shouldPassThroughTransparentGap;
using y2k::winfs::shouldReserveStickAppBarWorkArea;
using y2k::winfs::stepHideChromeReveal;
using y2k::winfs::stepPureMeterHoverHint;

void testPseudoFullScreenRects()
{
    const RectPx mon1080 { 0, 0, 1920, 1080 };

    // 1) 可见任务栏：rcWork 已严格小于 rcMonitor → 原样返回，零修改
    const RectPx workVisible { 0, 0, 1920, 1040 };
    check (! rectCoversMonitor (workVisible, mon1080), "visible taskbar work area does not cover full monitor");
    check (computeSafePseudoFullScreenRect (workVisible, mon1080, ScreenEdge::bottom) == workVisible,
           "visible taskbar pseudo-fullscreen stays exact rcWork");

    // 2) 自动隐藏任务栏（底边）：rcWork == rcMonitor → 底边让出 1 物理像素
    const RectPx safeBottom = computeSafePseudoFullScreenRect (mon1080, mon1080, ScreenEdge::bottom);
    check (safeBottom == RectPx { 0, 0, 1920, 1079 }, "hidden bottom taskbar trims bottom by 1px");
    check (! rectCoversMonitor (safeBottom, mon1080), "trimmed bottom rect no longer covers full monitor");

    // 3) 自动隐藏任务栏（顶 / 左 / 右边）：沿对应边让出 1 物理像素
    const RectPx safeTop = computeSafePseudoFullScreenRect (mon1080, mon1080, ScreenEdge::top);
    check (safeTop == RectPx { 0, 1, 1920, 1079 }, "hidden top taskbar trims top by 1px");
    check (! rectCoversMonitor (safeTop, mon1080), "trimmed top rect avoids full monitor");

    const RectPx safeLeft = computeSafePseudoFullScreenRect (mon1080, mon1080, ScreenEdge::left);
    check (safeLeft == RectPx { 1, 0, 1919, 1080 }, "hidden left taskbar trims left by 1px");
    check (! rectCoversMonitor (safeLeft, mon1080), "trimmed left rect avoids full monitor");

    const RectPx safeRight = computeSafePseudoFullScreenRect (mon1080, mon1080, ScreenEdge::right);
    check (safeRight == RectPx { 0, 0, 1919, 1080 }, "hidden right taskbar trims right by 1px");
    check (! rectCoversMonitor (safeRight, mon1080), "trimmed right rect avoids full monitor");

    // 4) 左侧负坐标副屏（无任务栏，rcWork == rcMonitor）
    const RectPx leftSecondary { -2560, 0, 2560, 1440 };
    const RectPx safeSec = computeSafePseudoFullScreenRect (leftSecondary, leftSecondary, ScreenEdge::bottom);
    check (safeSec == RectPx { -2560, 0, 2560, 1439 }, "negative-coordinate secondary monitor trims bottom by 1px");
    check (! rectCoversMonitor (safeSec, leftSecondary), "secondary monitor safe rect avoids full monitor");

    // 5) 跨双屏横铺窗口：首选边若为跨屏边（right）时自动回退底边，绝不截断另一块屏
    const RectPx dualSpan { 0, 0, 3840, 1080 };
    const RectPx safeDual = avoidTrueFullScreenRect (dualSpan, mon1080, ScreenEdge::right);
    check (safeDual == RectPx { 0, 0, 3840, 1079 }, "dual-monitor spanning window preserves full width and trims bottom");
    check (! rectCoversMonitor (safeDual, mon1080), "dual-monitor trimmed rect avoids monitor 1 FSO");

    // 6) 普通小窗口不受任何影响
    const RectPx normalWin { 120, 80, 960, 640 };
    check (avoidTrueFullScreenRect (normalWin, mon1080, ScreenEdge::bottom) == normalWin,
           "normal window rect is untouched");
}

void testIsWindowFillingMonitor()
{
    const RectPx mon1080 { 0, 0, 1920, 1080 };

    check (isWindowFillingMonitor ({ 0, 0, 1920, 1080 }, mon1080), "exact full monitor counts as filling");
    check (isWindowFillingMonitor ({ 0, 0, 1920, 1079 }, mon1080), "1px-trimmed hidden-taskbar pseudo-fs counts as filling");
    check (isWindowFillingMonitor ({ 0, 1, 1920, 1079 }, mon1080), "1px-trimmed top edge counts as filling");
    check (! isWindowFillingMonitor ({ 0, 0, 1920, 1040 }, mon1080), "visible-taskbar 40px gap does not trigger edge-band mode");
    check (! isWindowFillingMonitor ({ 0, 0, 1920, 250 }, mon1080), "stick bar does not trigger edge-band mode");
    check (! isWindowFillingMonitor ({ 100, 100, 960, 640 }, mon1080), "normal window does not trigger edge-band mode");
}

void testHideRevealFullMonitorEdgeBand()
{
    // 场景 A：满屏（隐藏任务栏 1920x1079）下点击 Hide
    //   刚点完 Hide 时鼠标仍在底部工具带内（armed=false），不应立刻回弹浮现。
    HideRevealState st; // revealed=false, armed=false
    st = stepHideChromeReveal (st, { true /*edgeBand*/, true /*inside*/, true /*inEdge*/, false /*busy*/, 1000 });
    check (! st.revealed && ! st.armed, "full-monitor Hide stays hidden while cursor remains on Hide button");

    // 光标上移到画布中央（仍在窗口内，但已离开顶/底工具带）→ 立刻 armed=true，保持隐藏
    st = stepHideChromeReveal (st, { true, true, false, false, 1050 });
    check (! st.revealed && st.armed, "moving cursor into canvas center arms reveal without needing to leave screen");

    // 光标移回底部工具带（Show 按钮区）→ 立刻浮现！
    st = stepHideChromeReveal (st, { true, true, true, false, 1200 });
    check (st.revealed, "moving cursor to bottom toolbar edge reveals Show button immediately");

    // 光标移出工具带但未超过 250ms 宽限 → 保持浮现不闪烁
    st = stepHideChromeReveal (st, { true, true, false, false, 1400 });
    check (st.revealed, "grace period keeps toolbar visible within 250ms");

    // 正在打开菜单/拖滑块（busy=true）即使超过 250ms 也保持浮现
    st = stepHideChromeReveal (st, { true, true, false, true /*busy*/, 2000 });
    check (st.revealed, "busy interaction keeps toolbar visible");

    // 交互结束且鼠标仍在画布中央超过 250ms → 自动收起
    st = stepHideChromeReveal (st, { true, true, false, false, 2001 });
    check (! st.revealed, "toolbar auto-hides after cursor returns to canvas center past grace period");

    // 光标移到顶部标题带 → 同样立刻浮现（含底部 Show 按钮）
    st = stepHideChromeReveal (st, { true, true, true, false, 2200 });
    check (st.revealed, "hovering top titlebar band also reveals chrome");

    // 光标滑到屏幕外（如底边 1px 任务栏触发线或副屏）→ 超宽限后收起并保持 armed
    st = stepHideChromeReveal (st, { true, false, false, false, 2500 });
    check (! st.revealed && st.armed, "leaving window hides toolbar and keeps reveal armed");
}

void testHideRevealClassicWindow()
{
    // 场景 B：普通窗口 / 任务栏常显 / Stick 条（edgeBandMode=false）保持原有整窗交互
    HideRevealState st;
    st = stepHideChromeReveal (st, { false, true, false, false, 1000 });
    check (! st.revealed && ! st.armed, "classic window stays hidden until cursor leaves window once");

    st = stepHideChromeReveal (st, { false, false, false, false, 1100 });
    check (! st.revealed && st.armed, "leaving classic window arms reveal");

    st = stepHideChromeReveal (st, { false, true, false, false, 1200 });
    check (st.revealed, "re-entering anywhere in classic window reveals toolbar");

    st = stepHideChromeReveal (st, { false, false, false, false, 1400 });
    check (st.revealed, "classic window respects 250ms leave grace");

    st = stepHideChromeReveal (st, { false, false, false, false, 1500 });
    check (! st.revealed, "classic window hides after leaving > 250ms");
}

void testPureMeterHoverHintStateMachine()
{
    // 1) 刚进入 Hide（seed wasInsideWindow=true），入场 Toast 显示期间不叠画悬停提示
    PureMeterHoverHintState st;
    st.wasInsideWindow = true;
    PureMeterHoverHintInput in;
    in.insideWindow      = true;
    in.cursorX           = 1080;
    in.cursorY           = 650;
    in.suppressedByToast = true;
    in.nowMs             = 1000;
    st = stepPureMeterHoverHint (st, in);
    check (! st.visible && st.alpha == 0.0f, "hover hint stays hidden while entry toast is visible");

    // 2) 入场 Toast 结束但光标仍完全静止在原地 → 不突兀二次弹出
    in.suppressedByToast = false;
    in.nowMs             = 4000;
    st = stepPureMeterHoverHint (st, in);
    check (! st.visible && st.alpha == 0.0f, "stationary cursor after entry toast does not re-trigger hint");

    // 3) 用户主动移动光标（>= 3px）→ 立即显示退出提示
    in.cursorX = 900;
    in.cursorY = 400;
    in.nowMs   = 4100;
    st = stepPureMeterHoverHint (st, in);
    check (st.visible && st.alpha == 1.0f, "moving cursor inside window immediately shows exit hint");

    // 4) 光标静止在窗口内（如全屏模式）：3 秒内保持显示
    in.nowMs = 7000;
    st = stepPureMeterHoverHint (st, in);
    check (st.visible && st.alpha == 1.0f, "hint remains fully visible during 3s idle hold");

    // 5) 超过 3 秒进入平滑淡出，超过 3s + 350ms 彻底隐形（0 像素遮挡）
    in.nowMs = 7275; // 175ms into 350ms fade
    st = stepPureMeterHoverHint (st, in);
    check (st.visible && st.alpha > 0.2f && st.alpha < 0.8f, "hint smoothly fades out after 3s stationary cursor");

    in.nowMs = 7500;
    st = stepPureMeterHoverHint (st, in);
    check (! st.visible && st.alpha == 0.0f, "hint fully hides after idle hold + fadeout");

    // 6) 用户再次晃动光标 → 立即重新提示！
    in.cursorX = 906;
    in.cursorY = 400;
    in.nowMs   = 8000;
    st = stepPureMeterHoverHint (st, in);
    check (st.visible && st.alpha == 1.0f, "moving cursor again immediately re-shows exit hint");

    // 7) 鼠标移出窗口 → 宽限 180ms 后平滑淡出归零
    in.insideWindow = false;
    in.nowMs        = 8100;
    st = stepPureMeterHoverHint (st, in);
    check (st.visible && st.alpha == 1.0f, "leaving window keeps brief 180ms anti-jitter grace");

    in.nowMs = 8450; // 180ms grace + 170ms fade
    st = stepPureMeterHoverHint (st, in);
    check (st.visible && st.alpha > 0.2f && st.alpha < 0.8f, "leaving window fades out smoothly");

    in.nowMs = 8700;
    st = stepPureMeterHoverHint (st, in);
    check (! st.visible && st.alpha == 0.0f, "leaving window clears hover hint completely");

    // 8) 鼠标再次从外部移入软件窗口 → 立即显示提示
    in.insideWindow = true;
    in.cursorX      = 500;
    in.cursorY      = 300;
    in.nowMs        = 9000;
    st = stepPureMeterHoverHint (st, in);
    check (st.visible && st.alpha == 1.0f, "entering window from outside immediately shows exit hint");

    // 9) 打开右键菜单（modalOpen=true）→ 立即隐藏让位，不与菜单打架
    in.modalOpen = true;
    in.nowMs     = 9050;
    st = stepPureMeterHoverHint (st, in);
    check (! st.visible && st.alpha == 0.0f, "opening context menu immediately hides hover hint");
}

void testStickBackdropAppBarGuard()
{
    check (shouldReserveStickAppBarWorkArea (false, true),
           "normal/greenScreen backdrop reserves AppBar work area in stick mode");
    check (! shouldReserveStickAppBarWorkArea (true, true),
           "transparent backdrop never reserves AppBar work area (prevents shifting desktop icons & idle games)");
    check (! shouldReserveStickAppBarWorkArea (false, false),
           "explicit opt-out disables AppBar work area reservation");

    const RectPx mon1080  { 0, 0, 1920, 1080 };
    const RectPx work1040 { 0, 0, 1920, 1040 };

    check (computeOverlayStickRectPx (work1040, mon1080, ScreenEdge::top, 220) == RectPx { 0, 0, 1920, 220 },
           "overlay stick top snaps to top of work area");
    check (computeOverlayStickRectPx (work1040, mon1080, ScreenEdge::bottom, 220) == RectPx { 0, 820, 1920, 220 },
           "overlay stick bottom snaps above taskbar");
    check (computeOverlayStickRectPx (work1040, mon1080, ScreenEdge::left, 320) == RectPx { 0, 0, 320, 1040 },
           "overlay stick left snaps to left edge of work area");
    check (computeOverlayStickRectPx (work1040, mon1080, ScreenEdge::right, 320) == RectPx { 1600, 0, 320, 1040 },
           "overlay stick right snaps to right edge of work area");

    // 厚度下限 / 上限夹取
    check (computeOverlayStickRectPx (work1040, mon1080, ScreenEdge::top, 20).h == 80,
           "overlay stick clamps tiny vertical thickness to 80px");
    check (computeOverlayStickRectPx (work1040, mon1080, ScreenEdge::left, 40).w == 160,
           "overlay stick clamps tiny horizontal thickness to 160px");
    check (computeOverlayStickRectPx (work1040, mon1080, ScreenEdge::top, 9999).h == (1040 * 2 / 3),
           "overlay stick clamps oversized thickness to 2/3 work area");

    // 极端窄屏且隐藏任务栏时仍规避真全屏 FSO
    const RectPx tinyMon { 0, 0, 1920, 100 };
    const RectPx tinyOverlay = computeOverlayStickRectPx (tinyMon, tinyMon, ScreenEdge::top, 100, ScreenEdge::bottom);
    check (! rectCoversMonitor (tinyOverlay, tinyMon),
           "overlay stick never covers full monitor (avoids Windows FSO black screen)");
}

void testTransparentGapPassThroughDecision()
{
    TransparentGapPassThroughInput in;
    in.isTransparentOverlayMode    = true;
    in.canvasBackdropVisible       = false;
    in.cursorInsideWindow          = true;
    in.cursorOverInteractiveRegion = false;

    check (shouldPassThroughTransparentGap (in),
           "transparent overlay empty gap passes mouse events through to desktop/idle games");

    in.cursorOverInteractiveRegion = true;
    check (! shouldPassThroughTransparentGap (in),
           "hovering a module/toolbar/titlebar disables gap pass-through so Y2K remains interactive");

    in.cursorOverInteractiveRegion = false;
    in.canvasBackdropVisible       = true;
    check (! shouldPassThroughTransparentGap (in),
           "visible canvas backdrop disables gap pass-through");

    in.canvasBackdropVisible    = false;
    in.isTransparentOverlayMode = false;
    check (! shouldPassThroughTransparentGap (in),
           "non-transparent backdrop modes never enable transparent gap pass-through");

    // 鼠标按住期间锁定当前穿透态：防止拖桌面图标/挂机游戏或拖 Y2K 模块中途跳变
    in.isTransparentOverlayMode    = true;
    in.anyMouseButtonDown          = true;
    in.currentlyPassingThrough     = true;
    in.cursorOverInteractiveRegion = true;
    check (shouldPassThroughTransparentGap (in),
           "holding mouse button during desktop drag preserves pass-through even across a meter edge");

    in.currentlyPassingThrough     = false;
    in.cursorOverInteractiveRegion = false;
    check (! shouldPassThroughTransparentGap (in),
           "holding mouse button during Y2K interaction never flips to pass-through mid-drag");

    // Y2K 拖拽/缩放或模态弹窗打开时强制不穿透
    in.currentlyPassingThrough = true;
    in.draggingOrResizing      = true;
    check (! shouldPassThroughTransparentGap (in),
           "active Y2K drag or window resize forces pass-through off");

    in.draggingOrResizing          = false;
    in.anyMouseButtonDown          = false;
    in.modalOrTransientOverlayOpen = true;
    check (! shouldPassThroughTransparentGap (in),
           "open modal or transient overlay forces pass-through off");

    in.modalOrTransientOverlayOpen = false;
    in.cursorInsideWindow          = false;
    check (! shouldPassThroughTransparentGap (in),
           "cursor outside window resets gap pass-through to off");
}
} // namespace

int main()
{
    testPseudoFullScreenRects();
    testIsWindowFillingMonitor();
    testHideRevealFullMonitorEdgeBand();
    testHideRevealClassicWindow();
    testPureMeterHoverHintStateMachine();
    testStickBackdropAppBarGuard();
    testTransparentGapPassThroughDecision();

    std::printf (failures == 0 ? "ALL_OK\n" : "FAILED: %d checks\n", failures);
    return failures == 0 ? 0 : 1;
}
