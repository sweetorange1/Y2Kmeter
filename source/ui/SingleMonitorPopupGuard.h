#pragma once

// ==========================================================
// source/ui/SingleMonitorPopupGuard.h
//   多显示器（尤其是混合分辨率 / 混合 DPI 上下或左右拼接的三屏场景）
//   单屏防跨缝弹窗守卫 + 壁纸模式副屏物理缩放绑定工具：
//     1) 保证所有顶层弹窗 / 控制台 / 浮出层始终完整落入单一目标显示器的
//        工作区（rcWork / userArea），绝不跨在两块显示器接缝中间；
//     2) 若目标副屏分辨率较小（如右上小屏），自动收缩窗口尺寸并放宽最小尺寸约束，
//        杜绝越界跨入相邻不同 DPI 屏幕引发 WM_DPICHANGED 震荡与点击错位；
//     3) 为嵌入 Progman / WorkerW 的壁纸窗口绑定目标副屏真实缩放因子与物理原点，
//        消除主屏 Progman DPI 污染导致的 OpenGL 左下角矩形裁剪与黑边。
// ==========================================================

#include <JuceHeader.h>

#include <climits>
#include <cmath>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::ui::popup_guard
{

struct MonitorDescriptor
{
    juce::Rectangle<int> logicalTotal;
    juce::Rectangle<int> logicalWork;
    juce::Rectangle<int> physicalTotal;
    juce::Rectangle<int> physicalWork;
    juce::Point<int>     topLeftPhysical { 0, 0 };
    double               scale     = 1.0;
    bool                 isPrimary = false;
};

struct ResolvedSingleMonitor
{
    const juce::Displays::Display* display = nullptr;
    juce::Rectangle<int>           logicalWorkArea;
    juce::Rectangle<int>           logicalTotalArea;
    juce::Rectangle<int>           physicalWorkArea;
    juce::Rectangle<int>           physicalTotalArea;
    juce::Point<int>               topLeftPhysical { 0, 0 };
    double                         scale           = 1.0;
    bool                           hasPhysicalInfo = false;
    juce::Rectangle<int>           requestedPopupBounds;
};

// 纯几何单屏钳制（同时适用于逻辑 DIP 与物理像素，100% 单测可验证）：
//   返回矩形必满足 singleMonitorWorkArea.contains(result) == true。
inline juce::Rectangle<int> clampRectToSingleMonitorWorkArea (juce::Rectangle<int> desiredRect,
                                                              juce::Rectangle<int> singleMonitorWorkArea,
                                                              int marginPx = 8) noexcept
{
    if (singleMonitorWorkArea.isEmpty())
        return desiredRect;

    const int effMarginX = (singleMonitorWorkArea.getWidth()  > marginPx * 4) ? juce::jmax (0, marginPx) : 0;
    const int effMarginY = (singleMonitorWorkArea.getHeight() > marginPx * 4) ? juce::jmax (0, marginPx) : 0;
    const auto safeArea  = singleMonitorWorkArea.reduced (effMarginX, effMarginY);
    if (safeArea.isEmpty())
        return singleMonitorWorkArea;

    const int w = juce::jlimit (1, safeArea.getWidth(),  juce::jmax (1, desiredRect.getWidth()));
    const int h = juce::jlimit (1, safeArea.getHeight(), juce::jmax (1, desiredRect.getHeight()));
    const int x = juce::jlimit (safeArea.getX(), juce::jmax (safeArea.getX(), safeArea.getRight()  - w), desiredRect.getX());
    const int y = juce::jlimit (safeArea.getY(), juce::jmax (safeArea.getY(), safeArea.getBottom() - h), desiredRect.getY());
    return { x, y, w, h };
}

inline juce::Rectangle<int> centerRectInSingleMonitorWorkArea (int desiredW,
                                                               int desiredH,
                                                               juce::Rectangle<int> singleMonitorWorkArea,
                                                               juce::Rectangle<int> optionalAnchorRect = {},
                                                               int marginPx = 8) noexcept
{
    if (singleMonitorWorkArea.isEmpty())
        return { 0, 0, juce::jmax (1, desiredW), juce::jmax (1, desiredH) };

    const bool useAnchorCenter = ! optionalAnchorRect.isEmpty()
                              && optionalAnchorRect.intersects (singleMonitorWorkArea);
    const int cx = useAnchorCenter ? optionalAnchorRect.getCentreX() : singleMonitorWorkArea.getCentreX();
    const int cy = useAnchorCenter ? optionalAnchorRect.getCentreY() : singleMonitorWorkArea.getCentreY();
    const juce::Rectangle<int> raw (cx - desiredW / 2, cy - desiredH / 2, desiredW, desiredH);
    return clampRectToSingleMonitorWorkArea (raw, singleMonitorWorkArea, marginPx);
}

namespace detail
{
    inline long long squaredPointDistToRect (juce::Point<int> pt, juce::Rectangle<int> rc) noexcept
    {
        long long dx = 0;
        if (pt.x < rc.getX())           dx = (long long) rc.getX() - pt.x;
        else if (pt.x > rc.getRight())  dx = (long long) pt.x - rc.getRight();

        long long dy = 0;
        if (pt.y < rc.getY())           dy = (long long) rc.getY() - pt.y;
        else if (pt.y > rc.getBottom()) dy = (long long) pt.y - rc.getBottom();

        return dx * dx + dy * dy;
    }

   #if JUCE_WINDOWS
    inline double queryWin32MonitorScale (HMONITOR hMon) noexcept
    {
        if (hMon == nullptr)
            return 1.0;

        using GetDpiForMonitorFn = HRESULT (WINAPI*) (HMONITOR, int, UINT*, UINT*);
        static const GetDpiForMonitorFn fn = []() noexcept -> GetDpiForMonitorFn
        {
            HMODULE shcore = ::GetModuleHandleW (L"shcore.dll");
            if (shcore == nullptr)
                shcore = ::LoadLibraryW (L"shcore.dll");
            if (shcore != nullptr)
                return reinterpret_cast<GetDpiForMonitorFn> (::GetProcAddress (shcore, "GetDpiForMonitor"));
            return nullptr;
        }();

        if (fn != nullptr)
        {
            UINT dpiX = 96, dpiY = 96;
            if (SUCCEEDED (fn (hMon, 0 /*MDT_EFFECTIVE_DPI*/, &dpiX, &dpiY)) && dpiX >= 48)
                return static_cast<double> (dpiX) / 96.0;
        }
        return 1.0;
    }
   #endif
} // namespace detail

// 纯 C++ 单屏选择器（支持混合 DPI 逻辑重叠区消歧与物理原点直连，供单测直接驱动）
inline int selectBestSingleMonitorIndex (const std::vector<MonitorDescriptor>& monitors,
                                         juce::Rectangle<int> anchorLogicalBounds,
                                         juce::Point<int> knownMonitorPhysOrigin = { INT_MIN, INT_MIN }) noexcept
{
    if (monitors.empty())
        return -1;

    if (knownMonitorPhysOrigin.x != INT_MIN && knownMonitorPhysOrigin.y != INT_MIN)
    {
        for (int i = 0; i < (int) monitors.size(); ++i)
            if (monitors[(size_t) i].topLeftPhysical == knownMonitorPhysOrigin)
                return i;
    }

    if (! anchorLogicalBounds.isEmpty())
    {
        const auto anchorCenter = anchorLogicalBounds.getCentre();
        int       bestIdx       = -1;
        long long bestArea      = 0;
        bool      bestHasCenter = false;
        long long bestCenterD2  = LLONG_MAX;

        for (int i = 0; i < (int) monitors.size(); ++i)
        {
            const auto& m     = monitors[(size_t) i];
            const auto  inter = m.logicalTotal.getIntersection (anchorLogicalBounds);
            const long long area = (long long) inter.getWidth() * (long long) inter.getHeight();
            if (area <= 0)
                continue;

            const bool hasCenter = m.logicalTotal.contains (anchorCenter);
            const auto mc        = m.logicalTotal.getCentre();
            const long long dx   = (long long) anchorCenter.x - mc.x;
            const long long dy   = (long long) anchorCenter.y - mc.y;
            const long long d2   = dx * dx + dy * dy;

            const bool better = (area > bestArea)
                             || (area == bestArea && hasCenter && ! bestHasCenter)
                             || (area == bestArea && hasCenter == bestHasCenter && d2 < bestCenterD2);
            if (better)
            {
                bestIdx       = i;
                bestArea      = area;
                bestHasCenter = hasCenter;
                bestCenterD2  = d2;
            }
        }

        if (bestIdx >= 0)
            return bestIdx;

        // 锚点完全在所有逻辑屏外部：选距离最近的单屏
        long long nearestD2 = LLONG_MAX;
        for (int i = 0; i < (int) monitors.size(); ++i)
        {
            const long long d2 = detail::squaredPointDistToRect (anchorCenter, monitors[(size_t) i].logicalTotal);
            if (d2 < nearestD2)
            {
                nearestD2 = d2;
                bestIdx   = i;
            }
        }
        if (bestIdx >= 0)
            return bestIdx;
    }

    for (int i = 0; i < (int) monitors.size(); ++i)
        if (monitors[(size_t) i].isPrimary)
            return i;

    return 0;
}

inline ResolvedSingleMonitor resolveSingleMonitor (const juce::Component* anchorComponent = nullptr,
                                                   juce::Rectangle<int> anchorLogicalBounds = {},
                                                   void* explicitWin32HMonitor = nullptr) noexcept
{
    ResolvedSingleMonitor out;
    const auto& displays = juce::Desktop::getInstance().getDisplays();

    std::vector<MonitorDescriptor> table;
    table.reserve ((size_t) displays.displays.size());
    for (const auto& d : displays.displays)
    {
        const double sc = d.scale > 0.1 ? d.scale : 1.0;
        MonitorDescriptor md;
        md.logicalTotal    = d.totalArea;
        md.logicalWork     = ! d.userArea.isEmpty() ? d.userArea : d.totalArea;
        md.topLeftPhysical = d.topLeftPhysical;
        md.scale           = sc;
        md.isPrimary       = d.isMain;
        md.physicalTotal   = {
            d.topLeftPhysical.x,
            d.topLeftPhysical.y,
            juce::roundToInt ((double) d.totalArea.getWidth() * sc),
            juce::roundToInt ((double) d.totalArea.getHeight() * sc)
        };
        const auto relWork = d.userArea.toDouble() - d.totalArea.toDouble().getTopLeft();
        md.physicalWork = {
            d.topLeftPhysical.x + juce::roundToInt (relWork.getX() * sc),
            d.topLeftPhysical.y + juce::roundToInt (relWork.getY() * sc),
            juce::roundToInt (relWork.getWidth() * sc),
            juce::roundToInt (relWork.getHeight() * sc)
        };
        table.push_back (md);
    }

    juce::Point<int> knownPhysOrigin { INT_MIN, INT_MIN };

   #if JUCE_WINDOWS
    HMONITOR hMon = reinterpret_cast<HMONITOR> (explicitWin32HMonitor);

    if (hMon == nullptr && anchorComponent != nullptr)
    {
        const auto* top = anchorComponent->getTopLevelComponent();
        if (top != nullptr)
        {
            if (auto* hwnd = reinterpret_cast<HWND> (top->getWindowHandle()))
                if (::IsWindow (hwnd))
                    hMon = ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST);
        }
    }

    if (hMon == nullptr && ! anchorLogicalBounds.isEmpty())
    {
        // 若调用方仅传入了宿主窗口的 getScreenBounds()，优先匹配当前在屏的顶层窗口原生 HWND，
        //   直接以 Win32 MonitorFromWindow 获取物理显示器，彻底避开混合 DPI 逻辑重叠区歧义。
        auto& desk = juce::Desktop::getInstance();
        for (int i = 0; i < desk.getNumComponents(); ++i)
        {
            auto* comp = desk.getComponent (i);
            if (comp == nullptr || ! comp->isVisible())
                continue;
            const auto sb = comp->getScreenBounds();
            if (std::abs (sb.getX() - anchorLogicalBounds.getX()) <= 4
                && std::abs (sb.getY() - anchorLogicalBounds.getY()) <= 4
                && std::abs (sb.getWidth() - anchorLogicalBounds.getWidth()) <= 8
                && std::abs (sb.getHeight() - anchorLogicalBounds.getHeight()) <= 8)
            {
                if (auto* hwnd = reinterpret_cast<HWND> (comp->getWindowHandle()))
                {
                    if (::IsWindow (hwnd))
                    {
                        hMon = ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST);
                        break;
                    }
                }
            }
        }
    }

    if (hMon != nullptr)
    {
        MONITORINFO mi {};
        mi.cbSize = sizeof (mi);
        if (::GetMonitorInfoW (hMon, &mi))
        {
            knownPhysOrigin = { (int) mi.rcMonitor.left, (int) mi.rcMonitor.top };
            out.physicalTotalArea = {
                (int) mi.rcMonitor.left, (int) mi.rcMonitor.top,
                (int) (mi.rcMonitor.right - mi.rcMonitor.left),
                (int) (mi.rcMonitor.bottom - mi.rcMonitor.top)
            };
            out.physicalWorkArea = {
                (int) mi.rcWork.left, (int) mi.rcWork.top,
                (int) (mi.rcWork.right - mi.rcWork.left),
                (int) (mi.rcWork.bottom - mi.rcWork.top)
            };
            out.topLeftPhysical = knownPhysOrigin;
            out.scale           = detail::queryWin32MonitorScale (hMon);
            out.hasPhysicalInfo = ! out.physicalWorkArea.isEmpty();
        }
    }
   #else
    juce::ignoreUnused (explicitWin32HMonitor);
   #endif

    if (anchorLogicalBounds.isEmpty() && anchorComponent != nullptr)
        anchorLogicalBounds = anchorComponent->getScreenBounds();

    const int idx = selectBestSingleMonitorIndex (table, anchorLogicalBounds, knownPhysOrigin);
    if (idx >= 0 && idx < (int) displays.displays.size())
    {
        const auto& d      = displays.displays.getReference (idx);
        const auto& md     = table[(size_t) idx];
        out.display        = &d;
        out.logicalWorkArea  = md.logicalWork;
        out.logicalTotalArea = md.logicalTotal;
        out.topLeftPhysical  = d.topLeftPhysical;
        out.scale            = md.scale;
        if (! out.hasPhysicalInfo)
        {
            out.physicalTotalArea = md.physicalTotal;
            out.physicalWorkArea  = md.physicalWork;
            out.hasPhysicalInfo   = ! out.physicalWorkArea.isEmpty();
        }
        return out;
    }

    if (out.hasPhysicalInfo)
    {
        const double sc = out.scale > 0.1 ? out.scale : 1.0;
        out.logicalTotalArea = (out.physicalTotalArea.toDouble() / sc).toNearestInt();
        out.logicalWorkArea  = (out.physicalWorkArea.toDouble()  / sc).toNearestInt();
        return out;
    }

    out.logicalWorkArea   = { 0, 0, 1280, 720 };
    out.logicalTotalArea  = { 0, 0, 1280, 720 };
    out.physicalWorkArea  = { 0, 0, 1280, 720 };
    out.physicalTotalArea = { 0, 0, 1280, 720 };
    return out;
}

inline juce::Rectangle<int> toLogical (juce::Rectangle<int> physical, const ResolvedSingleMonitor& mon) noexcept
{
    const auto scale = mon.scale > 0.1 ? mon.scale : 1.0;
    return ((physical - mon.topLeftPhysical).toDouble() / scale).toNearestInt() + mon.logicalTotalArea.getPosition();
}

// The screen coordinates of a child are relative to its top-level HWND's DPI.
// Convert once, before choosing a side or clamping a popup to its display.
inline ResolvedSingleMonitor resolveAnchor (const juce::Component* source, juce::Rectangle<int>& screenRect)
{
   #if JUCE_WINDOWS
    if (source != nullptr && source->getWindowHandle() != nullptr)
    {
        if (screenRect.isEmpty())
            screenRect = source->getScreenBounds();
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        if (! screenRect.isEmpty())
            if (const auto* d = displays.getDisplayForScreenAnchor (source, screenRect))
            {
                const POINT point { d->topLeftPhysical.x, d->topLeftPhysical.y };
                auto* monitor = ::MonitorFromPoint (point, MONITOR_DEFAULTTONULL);
                auto mon = resolveSingleMonitor (source, screenRect, monitor);
                if (monitor != nullptr && mon.hasPhysicalInfo && mon.physicalTotalArea.getPosition() == mon.topLeftPhysical)
                    mon.logicalWorkArea = toLogical (mon.physicalWorkArea, mon);
                return mon;
            }
    }
   #endif
    return resolveSingleMonitor (source, screenRect);
}

inline void pinWindowToSingleMonitor (juce::Component& topWindow, const ResolvedSingleMonitor& mon)
{
    topWindow.getProperties().set ("y2kAnchorMonitorPhysX", mon.topLeftPhysical.x);
    topWindow.getProperties().set ("y2kAnchorMonitorPhysY", mon.topLeftPhysical.y);
}

inline void unpinWindowSingleMonitorForInteractiveDrag (juce::Component& topWindow)
{
    topWindow.getProperties().remove ("y2kAnchorMonitorPhysX");
    topWindow.getProperties().remove ("y2kAnchorMonitorPhysY");
}

// 壁纸模式专用：将嵌入 Progman / WorkerW 的子窗口绑定到目标副屏的真实物理缩放与物理原点
inline double bindWallpaperEmbeddedWindowToMonitor (juce::Component& topWindow,
                                                    void* win32HMonitor,
                                                    juce::Rectangle<int> monitorPhysTotal)
{
    const auto mon = resolveSingleMonitor (&topWindow, {}, win32HMonitor);
    double resolvedScale = mon.scale > 0.1 ? mon.scale : 1.0;
    juce::Point<int> physTopLeft = ! monitorPhysTotal.isEmpty() ? monitorPhysTotal.getPosition()
                                                                : mon.topLeftPhysical;

    const auto& displays = juce::Desktop::getInstance().getDisplays();
    for (const auto& d : displays.displays)
    {
        if (d.topLeftPhysical == physTopLeft && d.scale > 0.1)
        {
            resolvedScale = d.scale;
            break;
        }
    }

    topWindow.getProperties().set ("y2kWallpaperMonitorScale", resolvedScale);
    topWindow.getProperties().set ("y2kAnchorMonitorPhysX",    physTopLeft.x);
    topWindow.getProperties().set ("y2kAnchorMonitorPhysY",    physTopLeft.y);
    return resolvedScale;
}

inline void unbindWallpaperEmbeddedWindow (juce::Component& topWindow)
{
    topWindow.getProperties().remove ("y2kWallpaperMonitorScale");
    topWindow.getProperties().remove ("y2kAnchorMonitorPhysX");
    topWindow.getProperties().remove ("y2kAnchorMonitorPhysY");
}

// Win32 原生物理像素级单屏硬钳制（在 addToDesktop 之后执行）：
//   直接检查 HWND 真实 GetWindowRect 与单一 HMONITOR 的物理 rcWork，
//   若哪怕有 1 物理像素越界跨入相邻屏幕，立即收缩并拉回该单屏物理 rcWork 内部。
inline void enforceWin32PhysicalSingleMonitorWorkArea (juce::Component& topWindow,
                                                       const ResolvedSingleMonitor* preferredMon = nullptr,
                                                       int marginPhysPx = 6) noexcept
{
   #if JUCE_WINDOWS
    if (! topWindow.isOnDesktop())
        return;
    auto* peer = topWindow.getPeer();
    if (peer == nullptr)
        return;
    auto* hwnd = reinterpret_cast<HWND> (peer->getNativeHandle());
    if (hwnd == nullptr || ! ::IsWindow (hwnd))
        return;
    if ((::GetWindowLongPtrW (hwnd, GWL_STYLE) & WS_CHILD) != 0)
        return;

    RECT wr {};
    if (! ::GetWindowRect (hwnd, &wr) || wr.right <= wr.left || wr.bottom <= wr.top)
        return;

    juce::Rectangle<int> targetPhysWork;
    juce::Point<int>     targetPhysOrigin { 0, 0 };

    if (preferredMon != nullptr && preferredMon->hasPhysicalInfo && ! preferredMon->physicalWorkArea.isEmpty())
    {
        targetPhysWork   = preferredMon->physicalWorkArea;
        targetPhysOrigin = preferredMon->topLeftPhysical;
    }
    else if (HMONITOR hMon = ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST))
    {
        MONITORINFO mi {};
        mi.cbSize = sizeof (mi);
        if (::GetMonitorInfoW (hMon, &mi))
        {
            targetPhysOrigin = { (int) mi.rcMonitor.left, (int) mi.rcMonitor.top };
            targetPhysWork   = {
                (int) mi.rcWork.left, (int) mi.rcWork.top,
                (int) (mi.rcWork.right - mi.rcWork.left),
                (int) (mi.rcWork.bottom - mi.rcWork.top)
            };
        }
    }

    if (targetPhysWork.isEmpty())
        return;

    topWindow.getProperties().set ("y2kAnchorMonitorPhysX", targetPhysOrigin.x);
    topWindow.getProperties().set ("y2kAnchorMonitorPhysY", targetPhysOrigin.y);

    const juce::Rectangle<int> curPhys (
        (int) wr.left, (int) wr.top,
        (int) (wr.right - wr.left), (int) (wr.bottom - wr.top));
    const auto clampedPhys = clampRectToSingleMonitorWorkArea (curPhys, targetPhysWork, marginPhysPx);
    if (clampedPhys != curPhys)
    {
        ::SetWindowPos (hwnd, nullptr,
                        clampedPhys.getX(), clampedPhys.getY(),
                        clampedPhys.getWidth(), clampedPhys.getHeight(),
                        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
   #else
    juce::ignoreUnused (topWindow, preferredMon, marginPhysPx);
   #endif
}

// 统一顶层弹窗单屏定位入口（在 addToDesktop 前/后均可安全调用）：
//   自动锁定目标物理屏幕 -> 若遇低分辨率小屏自动放宽最小尺寸限制并收缩宽高 -> 居中/锚点钳制 -> 物理 rcWork 兜底校验。
inline ResolvedSingleMonitor placeTopLevelWindowOnSingleMonitor (juce::Component& topWindow,
                                                                 int desiredLogicalW,
                                                                 int desiredLogicalH,
                                                                 juce::Rectangle<int> anchorLogicalBounds = {},
                                                                 const juce::Component* anchorComponent = nullptr,
                                                                 bool centerAroundAnchor = false,
                                                                 int marginLogicalPx = 10,
                                                                 void* explicitWin32HMonitor = nullptr)
{
    auto mon = explicitWin32HMonitor != nullptr ? resolveSingleMonitor (anchorComponent, anchorLogicalBounds, explicitWin32HMonitor)
                                               : resolveAnchor (anchorComponent, anchorLogicalBounds);
    pinWindowToSingleMonitor (topWindow, mon);

    const auto targetBounds = centerRectInSingleMonitorWorkArea (
        desiredLogicalW,
        desiredLogicalH,
        mon.logicalWorkArea,
        centerAroundAnchor ? anchorLogicalBounds : juce::Rectangle<int> {},
        marginLogicalPx);

    if (auto* rw = dynamic_cast<juce::ResizableWindow*> (&topWindow))
    {
        if (auto* c = rw->getConstrainer())
        {
            if (targetBounds.getWidth() < c->getMinimumWidth()
                || targetBounds.getHeight() < c->getMinimumHeight())
            {
                rw->setResizeLimits (
                    juce::jmin (c->getMinimumWidth(),  juce::jmax (120, targetBounds.getWidth())),
                    juce::jmin (c->getMinimumHeight(), juce::jmax (80,  targetBounds.getHeight())),
                    juce::jmax (c->getMaximumWidth(),  targetBounds.getWidth()),
                    juce::jmax (c->getMaximumHeight(), targetBounds.getHeight()));
            }
        }
    }

    mon.requestedPopupBounds = targetBounds;
    topWindow.setBounds (targetBounds);
    if (topWindow.isOnDesktop())
        enforceWin32PhysicalSingleMonitorWorkArea (topWindow, &mon, juce::jmax (4, marginLogicalPx));

    return mon;
}

inline ResolvedSingleMonitor placeTopLevelWindowRectOnSingleMonitor (juce::Component& topWindow,
                                                                     juce::Rectangle<int> desiredLogicalRect,
                                                                     juce::Rectangle<int> anchorLogicalBounds = {},
                                                                     const juce::Component* anchorComponent = nullptr,
                                                                     int marginLogicalPx = 8,
                                                                     void* explicitWin32HMonitor = nullptr)
{
    auto mon = explicitWin32HMonitor != nullptr ? resolveSingleMonitor (anchorComponent, anchorLogicalBounds, explicitWin32HMonitor)
                                               : resolveAnchor (anchorComponent, anchorLogicalBounds);
    pinWindowToSingleMonitor (topWindow, mon);

    const auto targetBounds = clampRectToSingleMonitorWorkArea (desiredLogicalRect, mon.logicalWorkArea, marginLogicalPx);

    if (auto* rw = dynamic_cast<juce::ResizableWindow*> (&topWindow))
    {
        if (auto* c = rw->getConstrainer())
        {
            if (targetBounds.getWidth() < c->getMinimumWidth()
                || targetBounds.getHeight() < c->getMinimumHeight())
            {
                rw->setResizeLimits (
                    juce::jmin (c->getMinimumWidth(),  juce::jmax (120, targetBounds.getWidth())),
                    juce::jmin (c->getMinimumHeight(), juce::jmax (80,  targetBounds.getHeight())),
                    juce::jmax (c->getMaximumWidth(),  targetBounds.getWidth()),
                    juce::jmax (c->getMaximumHeight(), targetBounds.getHeight()));
            }
        }
    }

    mon.requestedPopupBounds = targetBounds;
    topWindow.setBounds (targetBounds);
    if (topWindow.isOnDesktop())
        enforceWin32PhysicalSingleMonitorWorkArea (topWindow, &mon, juce::jmax (4, marginLogicalPx));

    return mon;
}

// 在 addToDesktop + setVisible 完成后调用：
//   1) 执行 Win32 物理 rcWork 兜底校验，确保弹窗弹出瞬间 100% 落在单一屏幕内、零跨缝；
//   2) 若 keepMonitorPinned == false（可由用户手动跨屏拖拽的对话框），在物理位置锁定后解除属性钉死，
//      既保证初始弹出绝不跨屏，又保留用户手动把它拖去另一块屏幕的自由度。
inline void finalizeTopLevelPopupPlacement (juce::Component& topWindow,
                                            const ResolvedSingleMonitor& mon,
                                            bool keepMonitorPinned = false,
                                            int marginPhysPx = 8) noexcept
{
   #if JUCE_WINDOWS
    // Windows may shrink an already positioned window when its first peer
    // negotiates a different DPI. A work-area clamp alone won't recover it.
    if (topWindow.isOnDesktop() && ! mon.requestedPopupBounds.isEmpty()
        && topWindow.getBounds() != mon.requestedPopupBounds)
        topWindow.setBounds (mon.requestedPopupBounds);
   #endif
    enforceWin32PhysicalSingleMonitorWorkArea (topWindow, &mon, marginPhysPx);
    if (! keepMonitorPinned)
        unpinWindowSingleMonitorForInteractiveDrag (topWindow);
}

// 拖拽松手防跨缝保护：仅当窗口真实物理矩形跨出当前主归属 HMONITOR 的物理边界（即卡在两块屏幕接缝中间）时，
//   自动平滑收回该单一显示器的物理 rcWork 内；若已在任一单屏内部则原位不动。
inline bool snapWin32WindowIfStraddlingMonitors (juce::Component& topWindow,
                                                 int marginPhysPx = 6) noexcept
{
   #if JUCE_WINDOWS
    if (! topWindow.isOnDesktop())
        return false;
    auto* peer = topWindow.getPeer();
    if (peer == nullptr)
        return false;
    auto* hwnd = reinterpret_cast<HWND> (peer->getNativeHandle());
    if (hwnd == nullptr || ! ::IsWindow (hwnd))
        return false;
    if ((::GetWindowLongPtrW (hwnd, GWL_STYLE) & WS_CHILD) != 0)
        return false;

    RECT wr {};
    if (! ::GetWindowRect (hwnd, &wr) || wr.right <= wr.left || wr.bottom <= wr.top)
        return false;

    HMONITOR hMon = ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST);
    if (hMon == nullptr)
        return false;

    MONITORINFO mi {};
    mi.cbSize = sizeof (mi);
    if (! ::GetMonitorInfoW (hMon, &mi))
        return false;

    const juce::Rectangle<int> curPhys (
        (int) wr.left, (int) wr.top,
        (int) (wr.right - wr.left), (int) (wr.bottom - wr.top));
    const juce::Rectangle<int> monTotalPhys (
        (int) mi.rcMonitor.left, (int) mi.rcMonitor.top,
        (int) (mi.rcMonitor.right - mi.rcMonitor.left),
        (int) (mi.rcMonitor.bottom - mi.rcMonitor.top));
    const juce::Rectangle<int> monWorkPhys (
        (int) mi.rcWork.left, (int) mi.rcWork.top,
        (int) (mi.rcWork.right - mi.rcWork.left),
        (int) (mi.rcWork.bottom - mi.rcWork.top));

    if (monTotalPhys.contains (curPhys) && monWorkPhys.contains (curPhys))
        return false;

    const auto clampedPhys = clampRectToSingleMonitorWorkArea (curPhys, monWorkPhys, marginPhysPx);
    if (clampedPhys != curPhys)
    {
        ::SetWindowPos (hwnd, nullptr,
                        clampedPhys.getX(), clampedPhys.getY(),
                        clampedPhys.getWidth(), clampedPhys.getHeight(),
                        SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        return true;
    }
   #else
    juce::ignoreUnused (topWindow, marginPhysPx);
   #endif
    return false;
}

} // namespace y2k::ui::popup_guard
