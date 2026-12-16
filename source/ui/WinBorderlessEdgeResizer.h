#pragma once

// ==========================================================
// WinBorderlessEdgeResizer.h
//   Windows 无边框 WS_POPUP 窗口（setUsingNativeTitleBar(false) +
//   setDropShadowEnabled(false)）的全透明 8 向边界拖拽缩放器。
//
//   背景根因：
//     Windows 上 JUCE 对同时无标题栏且无系统阴影的窗口使用纯 WS_POPUP
//     （不含 WS_THICKFRAME，以避免 Win11 强制圆角与系统白边，同时保障
//     DirectComposition 硬件透明合成）。若保留 ComponentPeer::windowIsResizable，
//     JUCE 的 WM_NCHITTEST 会把四边 8px 判定为 HTLEFT..HTBOTTOMRIGHT 抢走鼠标，
//     但 Win32 DefWindowProc 因缺少 WS_THICKFRAME 直接忽略 WM_NCLBUTTONDOWN，
//     导致上下左右边界完全无法拖动改变窗口大小。
//
//   解决方案：
//     1) 顶层窗口在 Windows 上剥离 ComponentPeer::windowIsResizable，让鼠标消息
//        完整进入 JUCE 组件树；
//     2) 挂载本全透明、置顶（setAlwaysOnTop(true)）边缘组件覆盖顶层窗口，
//        仅在外围细边带（默认 5px，四角 12px）返回 hitTest=true，其余 99% 内部
//        区域与标题栏右上角按钮完全透传；
//     3) paint() 为空（0 像素绘制、0 边框、0 右下角斜线）；
//     4) 拖拽过程使用屏幕绝对坐标差值 + 顶层窗口 ComponentBoundsConstrainer
//        （自动锚定对边、遵守最小/最大尺寸与 Stick 轴锁），松手补跑 FSO 防护。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/WindowsFullScreenGuard.h"

#include <functional>

namespace y2k::winresize
{

enum EdgeBit : int
{
    kNone   = 0,
    kLeft   = 1 << 0,
    kRight  = 1 << 1,
    kTop    = 1 << 2,
    kBottom = 1 << 3,
    kAll    = kLeft | kRight | kTop | kBottom
};

inline int detectEdgeZone (juce::Rectangle<int> bounds,
                              juce::Point<int> pos,
                              int edgeThicknessPx,
                              int cornerSizePx,
                              int allowedMask) noexcept
{
    if (allowedMask == kNone || bounds.isEmpty() || ! bounds.contains (pos))
        return kNone;

    const int w = bounds.getWidth();
    const int h = bounds.getHeight();
    const int edgeX   = juce::jmin (juce::jmax (1, edgeThicknessPx), juce::jmax (1, w / 4));
    const int edgeY   = juce::jmin (juce::jmax (1, edgeThicknessPx), juce::jmax (1, h / 4));
    const int cornerX = juce::jmin (juce::jmax (edgeX, cornerSizePx), juce::jmax (1, w / 3));
    const int cornerY = juce::jmin (juce::jmax (edgeY, cornerSizePx), juce::jmax (1, h / 3));

    const int dxL = pos.x - bounds.getX();
    const int dxR = (bounds.getRight() - 1) - pos.x;
    const int dyT = pos.y - bounds.getY();
    const int dyB = (bounds.getBottom() - 1) - pos.y;

    const bool onL = ((allowedMask & kLeft)   != 0) && (dxL < edgeX);
    const bool onR = ((allowedMask & kRight)  != 0) && (dxR < edgeX);
    const bool onT = ((allowedMask & kTop)    != 0) && (dyT < edgeY);
    const bool onB = ((allowedMask & kBottom) != 0) && (dyB < edgeY);

    if (! onL && ! onR && ! onT && ! onB)
        return kNone;

    int zone = kNone;
    if (onL) zone |= kLeft;
    else if (onR) zone |= kRight;

    if (onT) zone |= kTop;
    else if (onB) zone |= kBottom;

    // 落在任一侧边且靠近相邻角（cornerX / cornerY）时，升级为对角线缩放（前提是相邻边也被允许）
    if ((zone & (kLeft | kRight)) != 0 && (zone & (kTop | kBottom)) == 0)
    {
        if (((allowedMask & kTop) != 0) && dyT < cornerY)
            zone |= kTop;
        else if (((allowedMask & kBottom) != 0) && dyB < cornerY)
            zone |= kBottom;
    }
    else if ((zone & (kTop | kBottom)) != 0 && (zone & (kLeft | kRight)) == 0)
    {
        if (((allowedMask & kLeft) != 0) && dxL < cornerX)
            zone |= kLeft;
        else if (((allowedMask & kRight) != 0) && dxR < cornerX)
            zone |= kRight;
    }

    return zone;
}

inline juce::Rectangle<int> computeDraggedBounds (juce::Rectangle<int> startBounds,
                                                     juce::Point<int> screenDelta,
                                                     int activeZone,
                                                     int minW,
                                                     int minH) noexcept
{
    int left   = startBounds.getX();
    int top    = startBounds.getY();
    int right  = startBounds.getRight();
    int bottom = startBounds.getBottom();

    const int safeMinW = juce::jmax (1, minW);
    const int safeMinH = juce::jmax (1, minH);

    if ((activeZone & kLeft) != 0)
        left = juce::jmin (startBounds.getX() + screenDelta.x, right - safeMinW);
    else if ((activeZone & kRight) != 0)
        right = juce::jmax (startBounds.getRight() + screenDelta.x, left + safeMinW);

    if ((activeZone & kTop) != 0)
        top = juce::jmin (startBounds.getY() + screenDelta.y, bottom - safeMinH);
    else if ((activeZone & kBottom) != 0)
        bottom = juce::jmax (startBounds.getBottom() + screenDelta.y, top + safeMinH);

    return { left, top, juce::jmax (1, right - left), juce::jmax (1, bottom - top) };
}

inline juce::MouseCursor cursorForEdgeZone (int zone) noexcept
{
    switch (zone)
    {
        case (kLeft | kTop):      return juce::MouseCursor::TopLeftCornerResizeCursor;
        case (kRight | kTop):     return juce::MouseCursor::TopRightCornerResizeCursor;
        case (kLeft | kBottom):   return juce::MouseCursor::BottomLeftCornerResizeCursor;
        case (kRight | kBottom):  return juce::MouseCursor::BottomRightCornerResizeCursor;
        case kLeft:               return juce::MouseCursor::LeftEdgeResizeCursor;
        case kRight:              return juce::MouseCursor::RightEdgeResizeCursor;
        case kTop:                return juce::MouseCursor::TopEdgeResizeCursor;
        case kBottom:             return juce::MouseCursor::BottomEdgeResizeCursor;
        default:                  return juce::MouseCursor::NormalCursor;
    }
}

class BorderlessEdgeResizer final : public juce::Component,
                                    private juce::Timer
{
public:
    explicit BorderlessEdgeResizer (juce::ResizableWindow& targetWindow,
                                    int edgeThicknessPx = 5,
                                    int cornerSizePx    = 12)
        : window_ (targetWindow),
          edgePx_ (juce::jmax (2, edgeThicknessPx)),
          cornerPx_ (juce::jmax (edgeThicknessPx, cornerSizePx))
    {
        setOpaque (false);
        setAlwaysOnTop (true);
        setRepaintsOnMouseActivity (false);
    }

    ~BorderlessEdgeResizer() override
    {
        stopTimer();
        if (dragging_)
        {
            dragging_             = false;
            activeZone_           = kNone;
            hasPendingDragBounds_ = false;
            if (onResizeEnded)
                onResizeEnded();
        }
    }

    // 返回当前允许拖拽的边掩码（kNone 表示禁止缩放，如全屏 / 锁定 / 纯仪表隐藏态；
    // Stick 驻留态只返回自由边，例如顶部吸附仅返回 kBottom）。
    std::function<int()> getAllowedEdgesMask;

    // 可选点位排除谓词（顶层窗口本地坐标）：返回 true 时完全透传给下层组件（如关闭/置顶/最小化按钮）。
    std::function<bool (juce::Point<int>)> isPointExcluded;

    // 拖拽开始 / 结束回调（用于进入/退出实时拖拽快路径、松手补建高清缓存与提交 Undo/落盘）
    std::function<void()> onResizeStarted;
    std::function<void()> onResizeEnded;

    // 外部 VBlank 节拍开关（主窗口 VBlank 活跃时设为 true，高回报率鼠标的 WM_MOUSEMOVE
    // 将合并到每个 VBlank 起点一次性提交 SetWindowPos + 布局，实现 1:1 零积压渲染）。
    void setExternalVBlankPacing (bool active) noexcept { externalVBlankPacing_ = active; }

    // 测试专用：强制使用 MouseEvent 内的合成坐标（不读取 OS GetCursorPos）
    void setUseSyntheticMouseCoordsForTest (bool synthetic) noexcept { useSyntheticMouseCoords_ = synthetic; }

    bool isDraggingResize() const noexcept { return dragging_; }

    // 立刻落盘挂起的拖拽目标矩形（由 VBlank 入口或 mouseUp 调用）；窗口几何实际变化时返回 true。
    bool flushPendingDragResize()
    {
        if (! dragging_ || activeZone_ == kNone)
            return false;

       #if JUCE_WINDOWS
        // 真实桌面窗口在 VBlank 起点即时采样最新 OS 光标位置（零旧消息队列延迟 & 零左/上边原点偏移抖动）
        if (window_.getPeer() != nullptr && ! useSyntheticMouseCoords_)
        {
            const auto liveProposed = computeProposedForScreenPos (queryLiveScreenPosition());
            if (liveProposed != lastProposedBounds_)
            {
                pendingDragBounds_    = liveProposed;
                hasPendingDragBounds_ = true;
            }
        }
       #endif

        if (! hasPendingDragBounds_)
            return false;
        stopTimer();
        return applyDragBoundsNow (pendingDragBounds_);
    }

    void paint (juce::Graphics&) override {}

    bool hitTest (int x, int y) override
    {
        if (dragging_)
            return true;

        const juce::Point<int> pt (x, y);
        if (isPointExcluded && isPointExcluded (pt))
            return false;

        return detectZoneAt (pt) != kNone;
    }

    void mouseEnter (const juce::MouseEvent& e) override
    {
        updateCursorAt (e.getPosition());
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        updateCursorAt (e.getPosition());
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (! dragging_)
        {
            hoverZone_ = kNone;
            setMouseCursor (juce::MouseCursor::NormalCursor);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isLeftButtonDown())
            return;

        const int zone = detectZoneAt (e.getPosition());
        if (zone == kNone)
            return;

        dragging_             = true;
        activeZone_           = zone;
        hoverZone_            = zone;
        dragStartScreen_      = resolveEventScreenPosition (e);
        dragStartBounds_      = window_.getBounds();
        lastProposedBounds_   = dragStartBounds_;
        pendingDragBounds_    = dragStartBounds_;
        hasPendingDragBounds_ = false;
        hasAppliedInDrag_     = false;
        lastApplyMs_          = 0.0;
        setMouseCursor (cursorForEdgeZone (activeZone_));

        if (onResizeStarted)
            onResizeStarted();

        if (auto* c = window_.getConstrainer())
            c->resizeStart();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging_ || activeZone_ == kNone)
            return;

        const auto proposed = computeProposedForScreenPos (resolveEventScreenPosition (e));
        const auto& prevTarget = hasPendingDragBounds_ ? pendingDragBounds_ : lastProposedBounds_;
        if (proposed == prevTarget)
            return;

        pendingDragBounds_    = proposed;
        hasPendingDragBounds_ = true;

        // 无原生窗口 peer（如无头单测）直接同步提交，保持测试确定性
        if (window_.getPeer() == nullptr)
        {
            applyDragBoundsNow (proposed);
            return;
        }

        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        constexpr double kNonVBlankMinIntervalMs  = 6.5;   // 无 VBlank 路径最高 ~150Hz，消除 1000Hz 鼠标风暴
        constexpr double kVBlankFallbackIntervalMs = 20.0; // VBlank 暂停/吞帧兜底，确保绝不卡滞

        const bool applyNow = (! hasAppliedInDrag_)
                           || (! externalVBlankPacing_ && (nowMs - lastApplyMs_) >= kNonVBlankMinIntervalMs)
                           || (externalVBlankPacing_   && (nowMs - lastApplyMs_) >= kVBlankFallbackIntervalMs);

        if (applyNow)
        {
            stopTimer();
            applyDragBoundsNow (proposed);
        }
        else if (! isTimerRunning())
        {
            startTimer (externalVBlankPacing_ ? 16 : 7);
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (! dragging_)
            return;

        stopTimer();
        // 松手前同步落盘最后 1px，确保最终尺寸与鼠标松手位置 100% 精确对齐
        flushPendingDragResize();

        dragging_             = false;
        activeZone_           = kNone;
        hasPendingDragBounds_ = false;

        if (auto* c = window_.getConstrainer())
            c->resizeEnd();

       #if JUCE_WINDOWS
        if (auto* hwnd = reinterpret_cast<HWND> (window_.getWindowHandle()))
            if (juce::SystemStats::getEnvironmentVariable ("Y2KM_SIMULATE_SCREEN", {}).isEmpty())
                y2k::winfs::ensureWin32HwndAvoidsTrueFullScreen (hwnd);
       #endif

        if (onResizeEnded)
            onResizeEnded();
    }

private:
    void timerCallback() override
    {
        stopTimer();
        flushPendingDragResize();
    }

    juce::Point<int> queryLiveScreenPosition() const
    {
        return juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
    }

    juce::Point<int> resolveEventScreenPosition (const juce::MouseEvent& e) const
    {
       #if JUCE_WINDOWS
        // 真实桌面窗口拖拽左/上边时会同步平移窗口原点 (x, y)：
        // 直接采样 OS 实时屏幕坐标，杜绝队列中旧 WM_MOUSEMOVE client lParam 与新窗口原点错位导致的左/上边抖动。
        if (window_.getPeer() != nullptr && ! useSyntheticMouseCoords_)
            return queryLiveScreenPosition();
       #endif
        return e.getScreenPosition();
    }

    juce::Rectangle<int> computeProposedForScreenPos (juce::Point<int> screenPos) const
    {
        const auto delta = screenPos - dragStartScreen_;

        int minW = 64;
        int minH = 32;
        if (auto* c = window_.getConstrainer())
        {
            minW = juce::jmax (1, c->getMinimumWidth());
            minH = juce::jmax (1, c->getMinimumHeight());
        }

        return computeDraggedBounds (dragStartBounds_, delta, activeZone_, minW, minH);
    }

    bool applyDragBoundsNow (juce::Rectangle<int> proposed)
    {
        hasPendingDragBounds_ = false;
        hasAppliedInDrag_     = true;
        lastProposedBounds_   = proposed;
        lastApplyMs_          = juce::Time::getMillisecondCounterHiRes();

        const auto beforeBounds = window_.getBounds();
        if (auto* c = window_.getConstrainer())
        {
            c->setBoundsForComponent (&window_,
                                      proposed,
                                      (activeZone_ & kTop)    != 0,
                                      (activeZone_ & kLeft)   != 0,
                                      (activeZone_ & kBottom) != 0,
                                      (activeZone_ & kRight)  != 0);
        }
        else
        {
            window_.setBounds (proposed);
        }
        return window_.getBounds() != beforeBounds;
    }

    int resolveAllowedMask() const
    {
        if (! window_.isResizable() || window_.isFullScreen() || window_.isKioskMode())
            return kNone;
        return getAllowedEdgesMask ? getAllowedEdgesMask() : kAll;
    }

    int detectZoneAt (juce::Point<int> pt) const
    {
        return detectEdgeZone (getLocalBounds(), pt, edgePx_, cornerPx_, resolveAllowedMask());
    }

    void updateCursorAt (juce::Point<int> pt)
    {
        const int zone = (isPointExcluded && isPointExcluded (pt)) ? kNone : detectZoneAt (pt);
        if (zone != hoverZone_)
        {
            hoverZone_ = zone;
            setMouseCursor (cursorForEdgeZone (hoverZone_));
        }
    }

    juce::ResizableWindow& window_;
    int                    edgePx_               = 5;
    int                    cornerPx_             = 12;
    bool                   dragging_                = false;
    bool                   externalVBlankPacing_    = false;
    bool                   useSyntheticMouseCoords_ = false;
    bool                   hasPendingDragBounds_    = false;
    bool                   hasAppliedInDrag_     = false;
    int                    hoverZone_            = kNone;
    int                    activeZone_           = kNone;
    double                 lastApplyMs_          = 0.0;
    juce::Point<int>       dragStartScreen_;
    juce::Rectangle<int>   dragStartBounds_;
    juce::Rectangle<int>   lastProposedBounds_;
    juce::Rectangle<int>   pendingDragBounds_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BorderlessEdgeResizer)
};

} // namespace y2k::winresize
