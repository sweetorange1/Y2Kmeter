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
//     3) installFullScreenTransitionTracker / isWindowInFullScreenTransition:
//        跟踪 NSWindow 原生全屏进入/退出动画。AppKit 在动画一开始就切换
//        NSWindowStyleMaskFullScreen 位，仅凭 isFullScreen() 判断会在动画进行中
//        误判「已退出全屏」；此时 orderOut / miniaturize 会被 AppKit 静默忽略。
// ==========================================================

#pragma once

#include <functional>

namespace y2k::maclifecycle
{

#if defined (__APPLE__)
void installDockReopenHandler (std::function<void()> onReopen);
void uninstallDockReopenHandler();
void setStatusItemTooltip (void* statusItemHandle, const char* utf8Tooltip);
void installFullScreenTransitionTracker();
bool isWindowInFullScreenTransition (void* nativeViewHandle);
void setWindowIgnoresMouseEvents (void* nativeViewHandle, bool ignore);
void setWindowOpacity (void* nativeViewHandle, float opacity);
void elevateWindowAboveFloating (void* nativeViewHandle);
bool registerGlobalClickThroughHotkey (std::function<void()> onTriggered);
void unregisterGlobalClickThroughHotkey();
void setWindowPinnedToDesktop (void* nativeViewHandle, bool pinned);
bool openExternalUri (const char* utf8Uri);
bool isSteamClientRunning();
void installPowerSleepObservers();
void uninstallPowerSleepObservers();
bool isMacScreenLockedOrCaptured (void* nativeViewHandle = nullptr);
void orderWindowFrontNoActivate (void* nativeViewHandle);
#else
inline void installDockReopenHandler (std::function<void()>) {}
inline void uninstallDockReopenHandler() {}
inline void setStatusItemTooltip (void*, const char*) {}
inline void installFullScreenTransitionTracker() {}
inline bool isWindowInFullScreenTransition (void*) { return false; }
inline void setWindowIgnoresMouseEvents (void*, bool) {}
inline void setWindowOpacity (void*, float) {}
inline void elevateWindowAboveFloating (void*) {}
inline bool registerGlobalClickThroughHotkey (std::function<void()>) { return false; }
inline void unregisterGlobalClickThroughHotkey() {}
inline void setWindowPinnedToDesktop (void*, bool) {}
inline bool openExternalUri (const char*) { return false; }
inline bool isSteamClientRunning() { return false; }
inline void installPowerSleepObservers() {}
inline void uninstallPowerSleepObservers() {}
inline bool isMacScreenLockedOrCaptured (void* = nullptr) { return false; }
inline void orderWindowFrontNoActivate (void*) {}
#endif

} // namespace y2k::maclifecycle
