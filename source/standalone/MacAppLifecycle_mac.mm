// ==========================================================
// MacAppLifecycle_mac.mm
//   macOS 专属 Objective-C++ 实现（兼容 MRC 与 ARC，不引入 JuceHeader.h，
//   避免 Carbon Point / Component 与 JUCE 命名冲突）。
// ==========================================================

#include "MacAppLifecycle.h"

#if defined (__APPLE__)

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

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

} // namespace y2k::maclifecycle

#endif // defined(__APPLE__)
