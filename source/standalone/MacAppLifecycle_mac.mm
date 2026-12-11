// ==========================================================
// MacAppLifecycle_mac.mm
//   macOS 专属 Objective-C++ 实现（兼容 MRC 与 ARC，不引入 JuceHeader.h，
//   避免 Carbon Point / Component 与 JUCE 命名冲突）。
// ==========================================================

#include "MacAppLifecycle.h"

#if defined (__APPLE__)

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <objc/runtime.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <unordered_map>

namespace y2k::maclifecycle
{
namespace
{
    std::mutex            gCallbackMutex;
    std::function<void()> gReopenCallback;
    IMP                   gOriginalReopenImp = nullptr;
    bool                  gHookInstalled     = false;

    // 原生全屏过渡跟踪（仅主线程访问：NSWindow 全屏通知均在主线程投递）
    //   key = NSWindow*，value = 过渡开始时间（CFAbsoluteTime）。
    //   AppKit 没有「进入/退出失败」通知，超过 kFsTransitionMaxSec 视为过渡已结束，防止状态永久卡住。
    constexpr double                            kFsTransitionMaxSec = 3.0;
    std::unordered_map<const void*, double>     gFsTransitions;
    bool                                        gFsTrackerInstalled = false;
    NSMutableArray*                             gFsObserverTokens   = nil;

    // 免辅助功能授权的系统级全局热键（Carbon RegisterEventHotKey: Ctrl+P）
    std::mutex            gHotKeyMutex;
    std::function<void()> gHotKeyCallback;
    EventHandlerRef       gHotKeyHandlerRef = nullptr;
    EventHotKeyRef        gHotKeyRef        = nullptr;

    // P02：macOS 桌面底层贴墙原属性快照 + 屏幕休眠/锁屏状态观察者
    struct SavedDesktopPinProps
    {
        NSWindowLevel              level = NSNormalWindowLevel;
        NSWindowCollectionBehavior behavior = NSWindowCollectionBehaviorDefault;
    };
    std::unordered_map<const void*, SavedDesktopPinProps> gSavedPinProps;
    std::atomic<bool> gMacScreenAsleepOrResigned { false };
    bool              gPowerObserversInstalled = false;
    NSMutableArray*   gPowerObserverTokens     = nil;

    OSStatus y2kCarbonHotKeyHandler (EventHandlerCallRef, EventRef event, void*)
    {
        EventHotKeyID hkId {};
        if (GetEventParameter (event, kEventParamDirectObject, typeEventHotKeyID,
                               nullptr, sizeof (hkId), nullptr, &hkId) != noErr)
            return eventNotHandledErr;

        if (hkId.signature != 'Y2KM' || hkId.id != 1)
            return eventNotHandledErr;

        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock (gHotKeyMutex);
            cb = gHotKeyCallback;
        }
        if (cb)
        {
            dispatch_async (dispatch_get_main_queue(), ^
            {
                cb();
            });
        }
        return noErr;
    }

    NSWindow* resolveNSWindow (void* nativeViewHandle)
    {
        if (nativeViewHandle == nullptr)
            return nil;
       #if __has_feature(objc_arc)
        id obj = (__bridge id) nativeViewHandle;
       #else
        id obj = static_cast<id> (nativeViewHandle);
       #endif
        if ([obj isKindOfClass: [NSWindow class]])
            return (NSWindow*) obj;
        if ([obj isKindOfClass: [NSView class]])
            return [(NSView*) obj window];
        return nil;
    }

    void applyIgnoresMouseRecursive (NSWindow* window, BOOL ignore)
    {
        if (window == nil)
            return;
        [window setIgnoresMouseEvents: ignore];
        for (NSWindow* child in [window childWindows])
            applyIgnoresMouseRecursive (child, ignore);
    }

    void applyOpacityRecursive (NSWindow* window, CGFloat alpha)
    {
        if (window == nil)
            return;
        [window setAlphaValue: alpha];
        for (NSWindow* child in [window childWindows])
            applyOpacityRecursive (child, alpha);
    }

    const void* windowKey (NSWindow* window)
    {
       #if __has_feature(objc_arc)
        return (__bridge const void*) window;
       #else
        return static_cast<const void*> (window);
       #endif
    }

    void addFsObserver (NSNotificationName name, bool transitionStarts)
    {
        id token = [[NSNotificationCenter defaultCenter]
                        addObserverForName: name
                                    object: nil
                                     queue: nil
                                usingBlock: ^(NSNotification* note)
                                {
                                    id obj = [note object];
                                    if (! [obj isKindOfClass: [NSWindow class]])
                                        return;

                                    const void* key = windowKey ((NSWindow*) obj);
                                    if (transitionStarts)
                                        gFsTransitions[key] = CFAbsoluteTimeGetCurrent();
                                    else
                                        gFsTransitions.erase (key);
                                }];

        if (token != nil)
            [gFsObserverTokens addObject: token];
    }

    BOOL y2kApplicationShouldHandleReopen (id self,
                                           SEL _cmd,
                                           NSApplication* sender,
                                           BOOL hasVisibleWindows)
    {
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock (gCallbackMutex);
            cb = gReopenCallback;
        }

        if (cb)
            cb();

        if (gOriginalReopenImp != nullptr)
        {
            using Fn = BOOL (*) (id, SEL, NSApplication*, BOOL);
            return reinterpret_cast<Fn> (gOriginalReopenImp) (self, _cmd, sender, hasVisibleWindows);
        }

        return YES;
    }
} // namespace

void installDockReopenHandler (std::function<void()> onReopen)
{
    {
        std::lock_guard<std::mutex> lock (gCallbackMutex);
        gReopenCallback = std::move (onReopen);
    }

    @autoreleasepool
    {
        if (NSApp == nil)
            return;

        id<NSApplicationDelegate> delegate = [NSApp delegate];
        if (delegate == nil)
            return;

        if (! gHookInstalled)
        {
            Class cls = object_getClass (delegate);
            if (cls == Nil)
                return;

            SEL sel = @selector (applicationShouldHandleReopen:hasVisibleWindows:);

            // 先查询是否已有实现（含父类继承），确保即使未来 JUCE 在基类实现也能链式转发
            IMP existingImp = nullptr;
            if (Method existingMethod = class_getInstanceMethod (cls, sel))
            {
                IMP cur = method_getImplementation (existingMethod);
                if (cur != reinterpret_cast<IMP> (&y2kApplicationShouldHandleReopen))
                    existingImp = cur;
            }

            // 使用 @encode(BOOL) 动态构造类型编码，同时兼容 x86_64 ("c@:@c") 与 arm64 ("B@:@B")
            char types[32] {};
            std::snprintf (types, sizeof (types), "%s@:@%s", @encode (BOOL), @encode (BOOL));

            const BOOL added = class_addMethod (cls,
                                                sel,
                                                reinterpret_cast<IMP> (&y2kApplicationShouldHandleReopen),
                                                types);
            if (added)
            {
                gOriginalReopenImp = existingImp;
            }
            else if (Method m = class_getInstanceMethod (cls, sel))
            {
                IMP cur = method_getImplementation (m);
                if (cur != reinterpret_cast<IMP> (&y2kApplicationShouldHandleReopen))
                    gOriginalReopenImp = method_setImplementation (
                        m, reinterpret_cast<IMP> (&y2kApplicationShouldHandleReopen));
            }

            // 关键：AppKit 在 [NSApp setDelegate:] 时缓存 delegate 响应的 selector 位图；
            // 运行时动态追加方法后必须重设一次 delegate 才能刷新缓存，使 Dock 点击真正回调。
           #if ! __has_feature(objc_arc)
            [delegate retain];
           #endif
            [NSApp setDelegate: nil];
            [NSApp setDelegate: delegate];
           #if ! __has_feature(objc_arc)
            [delegate release];
           #endif

            gHookInstalled = true;
        }
    }
}

void uninstallDockReopenHandler()
{
    std::lock_guard<std::mutex> lock (gCallbackMutex);
    gReopenCallback = {};
}

void setStatusItemTooltip (void* statusItemHandle, const char* utf8Tooltip)
{
    if (statusItemHandle == nullptr)
        return;

    @autoreleasepool
    {
       #if __has_feature(objc_arc)
        NSStatusItem* statusItem = (__bridge NSStatusItem*) statusItemHandle;
       #else
        NSStatusItem* statusItem = static_cast<NSStatusItem*> (statusItemHandle);
       #endif

        if (statusItem == nil)
            return;

        NSStatusBarButton* button = [statusItem button];
        if (button == nil)
            return;

        NSString* tip = (utf8Tooltip != nullptr && utf8Tooltip[0] != '\0')
                            ? [NSString stringWithUTF8String: utf8Tooltip]
                            : nil;
        [button setToolTip: tip];
    }
}

void installFullScreenTransitionTracker()
{
    if (gFsTrackerInstalled)
        return;

    @autoreleasepool
    {
        gFsObserverTokens = [[NSMutableArray alloc] init];

        addFsObserver (NSWindowWillEnterFullScreenNotification, true);
        addFsObserver (NSWindowWillExitFullScreenNotification,  true);
        addFsObserver (NSWindowDidEnterFullScreenNotification,  false);
        addFsObserver (NSWindowDidExitFullScreenNotification,   false);
        addFsObserver (NSWindowWillCloseNotification,           false);

        gFsTrackerInstalled = true;
    }
}

bool isWindowInFullScreenTransition (void* nativeViewHandle)
{
    if (nativeViewHandle == nullptr || gFsTransitions.empty())
        return false;

    @autoreleasepool
    {
       #if __has_feature(objc_arc)
        NSView* view = (__bridge NSView*) nativeViewHandle;
       #else
        NSView* view = static_cast<NSView*> (nativeViewHandle);
       #endif

        NSWindow* window = [view window];
        if (window == nil)
            return false;

        const auto it = gFsTransitions.find (windowKey (window));
        if (it == gFsTransitions.end())
            return false;

        if (CFAbsoluteTimeGetCurrent() - it->second > kFsTransitionMaxSec)
        {
            gFsTransitions.erase (it);
            return false;
        }

        return true;
    }
}

void setWindowIgnoresMouseEvents (void* nativeViewHandle, bool ignore)
{
    @autoreleasepool
    {
        if (NSWindow* window = resolveNSWindow (nativeViewHandle))
            applyIgnoresMouseRecursive (window, ignore ? YES : NO);
    }
}

void setWindowOpacity (void* nativeViewHandle, float opacity)
{
    @autoreleasepool
    {
        if (NSWindow* window = resolveNSWindow (nativeViewHandle))
        {
            const CGFloat clamped = (opacity < 0.15f) ? 0.15 : ((opacity > 1.0f) ? 1.0 : (CGFloat) opacity);
            applyOpacityRecursive (window, clamped);
        }
    }
}

void elevateWindowAboveFloating (void* nativeViewHandle)
{
    @autoreleasepool
    {
        if (NSWindow* window = resolveNSWindow (nativeViewHandle))
        {
            const NSWindowLevel target = NSFloatingWindowLevel + 1;
            if ([window level] < target)
                [window setLevel: target];
        }
    }
}

bool registerGlobalClickThroughHotkey (std::function<void()> onTriggered)
{
    unregisterGlobalClickThroughHotkey();

    {
        std::lock_guard<std::mutex> lock (gHotKeyMutex);
        gHotKeyCallback = std::move (onTriggered);
    }

    EventTypeSpec spec {};
    spec.eventClass = kEventClassKeyboard;
    spec.eventKind  = kEventHotKeyPressed;

    if (InstallApplicationEventHandler (&y2kCarbonHotKeyHandler, 1, &spec, nullptr, &gHotKeyHandlerRef) != noErr)
    {
        gHotKeyHandlerRef = nullptr;
        return false;
    }

    EventHotKeyID hkId {};
    hkId.signature = 'Y2KM';
    hkId.id        = 1;

    // Ctrl+P（macOS 上不与 Cmd+P 打印冲突，且免辅助功能权限）
    if (RegisterEventHotKey ((UInt32) kVK_ANSI_P, (UInt32) controlKey, hkId,
                             GetApplicationEventTarget(), 0, &gHotKeyRef) != noErr)
    {
        gHotKeyRef = nullptr;
        if (gHotKeyHandlerRef != nullptr)
        {
            RemoveEventHandler (gHotKeyHandlerRef);
            gHotKeyHandlerRef = nullptr;
        }
        return false;
    }

    return true;
}

void unregisterGlobalClickThroughHotkey()
{
    if (gHotKeyRef != nullptr)
    {
        UnregisterEventHotKey (gHotKeyRef);
        gHotKeyRef = nullptr;
    }
    if (gHotKeyHandlerRef != nullptr)
    {
        RemoveEventHandler (gHotKeyHandlerRef);
        gHotKeyHandlerRef = nullptr;
    }
    std::lock_guard<std::mutex> lock (gHotKeyMutex);
    gHotKeyCallback = {};
}

void setWindowPinnedToDesktop (void* nativeViewHandle, bool pinned)
{
    @autoreleasepool
    {
        NSWindow* window = resolveNSWindow (nativeViewHandle);
        if (window == nil)
            return;

        const void* key = windowKey (window);
        if (pinned)
        {
            if (gSavedPinProps.find (key) == gSavedPinProps.end())
                gSavedPinProps[key] = SavedDesktopPinProps { [window level], [window collectionBehavior] };

            [window setLevel: (NSWindowLevel) (kCGDesktopWindowLevel + 1)];
            [window setCollectionBehavior: NSWindowCollectionBehaviorCanJoinAllSpaces
                                         | NSWindowCollectionBehaviorStationary
                                         | NSWindowCollectionBehaviorIgnoresCycle];
        }
        else
        {
            auto it = gSavedPinProps.find (key);
            if (it != gSavedPinProps.end())
            {
                [window setLevel: it->second.level];
                [window setCollectionBehavior: it->second.behavior];
                gSavedPinProps.erase (it);
            }
            else
            {
                [window setLevel: NSNormalWindowLevel];
                [window setCollectionBehavior: NSWindowCollectionBehaviorDefault];
            }
        }
    }
}

bool openExternalUri (const char* utf8Uri)
{
    if (utf8Uri == nullptr || utf8Uri[0] == '\0')
        return false;

    @autoreleasepool
    {
        NSString* s = [NSString stringWithUTF8String: utf8Uri];
        if (s == nil)
            return false;
        NSURL* url = [NSURL URLWithString: s];
        if (url == nil)
            return false;
        return [[NSWorkspace sharedWorkspace] openURL: url] == YES;
    }
}

bool isSteamClientRunning()
{
    @autoreleasepool
    {
        NSArray<NSRunningApplication*>* apps =
            [NSRunningApplication runningApplicationsWithBundleIdentifier: @"com.valvesoftware.steam"];
        return apps != nil && [apps count] > 0;
    }
}

void installPowerSleepObservers()
{
    if (gPowerObserversInstalled)
        return;

    @autoreleasepool
    {
        gPowerObserverTokens = [[NSMutableArray alloc] init];
        NSNotificationCenter* nc = [[NSWorkspace sharedWorkspace] notificationCenter];
        auto addObs = [&] (NSNotificationName name, bool asleep)
        {
            id tok = [nc addObserverForName: name
                                     object: nil
                                      queue: nil
                                 usingBlock: ^(NSNotification*)
                                 {
                                     gMacScreenAsleepOrResigned.store (asleep, std::memory_order_release);
                                 }];
            if (tok != nil)
                [gPowerObserverTokens addObject: tok];
        };
        addObs (NSWorkspaceScreensDidSleepNotification,       true);
        addObs (NSWorkspaceScreensDidWakeNotification,        false);
        addObs (NSWorkspaceSessionDidResignActiveNotification, true);
        addObs (NSWorkspaceSessionDidBecomeActiveNotification, false);
        gPowerObserversInstalled = true;
    }
}

void uninstallPowerSleepObservers()
{
    if (! gPowerObserversInstalled)
        return;

    @autoreleasepool
    {
        NSNotificationCenter* nc = [[NSWorkspace sharedWorkspace] notificationCenter];
        for (id tok in gPowerObserverTokens)
            [nc removeObserver: tok];
        [gPowerObserverTokens removeAllObjects];
        gPowerObserversInstalled = false;
        gMacScreenAsleepOrResigned.store (false, std::memory_order_release);
    }
}

bool isMacScreenLockedOrCaptured (void* nativeViewHandle)
{
    if (gMacScreenAsleepOrResigned.load (std::memory_order_acquire))
        return true;

    @autoreleasepool
    {
        CGDirectDisplayID displayId = CGMainDisplayID();
        if (NSWindow* win = resolveNSWindow (nativeViewHandle))
        {
            if (NSScreen* scr = [win screen])
            {
                NSNumber* num = [[scr deviceDescription] objectForKey: @"NSScreenNumber"];
                if (num != nil)
                    displayId = (CGDirectDisplayID) [num unsignedIntValue];
            }
        }
        return CGDisplayIsCaptured (displayId) != 0;
    }
}

void orderWindowFrontNoActivate (void* nativeViewHandle)
{
    @autoreleasepool
    {
        if (NSWindow* win = resolveNSWindow (nativeViewHandle))
            [win orderFrontRegardless];
    }
}

} // namespace y2k::maclifecycle

#endif // defined(__APPLE__)
