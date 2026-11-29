// ==========================================================
// MacAppLifecycle.h
//   macOS Standalone 专属 AppKit 生命周期辅助（纯 C++ 接口，
//   非 macOS 平台内联为空实现，零 Objective-C 头污染）：
//     1) installDockReopenHandler / uninstallDockReopenHandler:
//        在 [NSApp delegate] 上挂载 applicationShouldHandleReopen:hasVisibleWindows:，
//        解决「主窗口隐藏到托盘后，点击 Dock 图标 / Spotlight / Finder 无法唤醒主窗」的问题。
//     2) setStatusItemTooltip:
//        直接给 JUCE SystemTrayIconComponent 底层 NSStatusItem 的 button 设置原生 tooltip
//        （JUCE 8.0.12 在 macOS 上将 SystemTrayIconComponent::setIconTooltip 留空）。
// ==========================================================

#pragma once

#include <functional>

namespace y2k::maclifecycle
{

#if defined (__APPLE__)
void installDockReopenHandler (std::function<void()> onReopen);
void uninstallDockReopenHandler();
void setStatusItemTooltip (void* statusItemHandle, const char* utf8Tooltip);
#else
inline void installDockReopenHandler (std::function<void()>) {}
inline void uninstallDockReopenHandler() {}
inline void setStatusItemTooltip (void*, const char*) {}
#endif

} // namespace y2k::maclifecycle
