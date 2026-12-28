/*
  ==============================================================================

   This file is part of the JUCE framework.
   Copyright (c) Raw Material Software Limited

   JUCE is an open source framework subject to commercial or open source
   licensing.

   By downloading, installing, or using the JUCE framework, or combining the
   JUCE framework with any other source code, object code, content or any other
   copyrightable work, you agree to the terms of the JUCE End User Licence
   Agreement, and all incorporated terms including the JUCE Privacy Policy and
   the JUCE Website Terms of Service, as applicable, which will bind you. If you
   do not agree to the terms of these agreements, we will not license the JUCE
   framework to you, and you must discontinue the installation or download
   process and cease use of the JUCE framework.

   JUCE End User Licence Agreement: https://juce.com/legal/juce-8-licence/
   JUCE Privacy Policy: https://juce.com/juce-privacy-policy
   JUCE Website Terms of Service: https://juce.com/juce-website-terms-of-service/

   Or:

   You may also use this code under the terms of the AGPLv3:
   https://www.gnu.org/licenses/agpl-3.0.en.html

   THE JUCE FRAMEWORK IS PROVIDED "AS IS" WITHOUT ANY WARRANTY, AND ALL
   WARRANTIES, WHETHER EXPRESSED OR IMPLIED, INCLUDING WARRANTY OF
   MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE, ARE DISCLAIMED.

  ==============================================================================
*/

#include <juce_gui_basics/detail/juce_ComponentHelpers.h>

#if JUCE_MAC
 #include <juce_gui_basics/native/juce_PerScreenDisplayLinks_mac.h>
#endif

namespace juce
{

#if JUCE_IOS
struct AppInactivityCallback // NB: this is a duplicate of an internal declaration in juce_core
{
    virtual ~AppInactivityCallback() {}
    virtual void appBecomingInactive() = 0;
};

extern Array<AppInactivityCallback*> appBecomingInactiveCallbacks;

// On iOS, all GL calls will crash when the app is running in the background, so
// this prevents them from happening (which some messy locking behaviour)
struct iOSBackgroundProcessCheck final : public AppInactivityCallback
{
    iOSBackgroundProcessCheck()              { isBackgroundProcess(); appBecomingInactiveCallbacks.add (this); }
    ~iOSBackgroundProcessCheck() override    { appBecomingInactiveCallbacks.removeAllInstancesOf (this); }

    bool isBackgroundProcess()
    {
        const bool b = Process::isForegroundProcess();
        isForeground.set (b ? 1 : 0);
        return ! b;
    }

    void appBecomingInactive() override
    {
        int counter = 2000;

        while (--counter > 0 && isForeground.get() != 0)
            Thread::sleep (1);
    }

private:
    Atomic<int> isForeground;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (iOSBackgroundProcessCheck)
};

#endif

#if JUCE_WINDOWS && JUCE_WIN_PER_MONITOR_DPI_AWARE
 extern JUCE_API double getScaleFactorForWindow (HWND);
#endif

static void copyTextureImpl (OpenGLContext& ctx,
                             bool hasAttachment,
                             const Rectangle<int>& targetClipArea,
                             const Rectangle<int>& anchorPosAndTextureSize,
                             int contextWidth, int contextHeight,
                             bool flippedVertically,
                             bool blend,
                             bool preserveBindings);

static bool contextHasTextureNpotFeature()
{
    if (getOpenGLVersion() >= Version (2))
        return true;

    // If the version is < 2, we can't use the newer extension-checking API
    // so we have to use glGetString
    const auto* extensionsBegin = glGetString (GL_EXTENSIONS);

    if (extensionsBegin == nullptr)
        return false;

    const auto* extensionsEnd = findNullTerminator (extensionsBegin);
    const std::string extensionsString (extensionsBegin, extensionsEnd);
    const auto stringTokens = StringArray::fromTokens (extensionsString.c_str(), false);
    return stringTokens.contains ("GL_ARB_texture_non_power_of_two");
}

//==============================================================================
class OpenGLContext::CachedImage final : public CachedComponentImage
{
    template <typename T, typename U>
    static constexpr bool isFlagSet (const T& t, const U& u) { return (t & u) != 0; }

    struct AreaAndScale
    {
        Rectangle<int> area;
        double scale;

        auto tie() const { return std::tie (area, scale); }

        auto operator== (const AreaAndScale& other) const { return tie() == other.tie(); }
        auto operator!= (const AreaAndScale& other) const { return tie() != other.tie(); }
    };

    class LockedAreaAndScale
    {
    public:
        auto get() const
        {
            const ScopedLock lock (mutex);
            return data;
        }

        template <typename Fn>
        void set (const AreaAndScale& d, Fn&& ifDifferent)
        {
            const auto old = [&]
            {
                const ScopedLock lock (mutex);
                return std::exchange (data, d);
            }();

            if (old != d)
                ifDifferent();
        }

    private:
        CriticalSection mutex;
        AreaAndScale data { {}, 1.0 };
    };

public:
    CachedImage (OpenGLContext& c, Component& comp,
                 const OpenGLPixelFormat& pixFormat, void* contextToShare)
        : context (c),
          component (comp)
    {
        if (c.useDedicatedRenderThread)
        {
            ownedRenderThread = std::make_unique<RenderThread>();
            renderThread = ownedRenderThread.get();
        }
        else
        {
            sharedRenderThread.emplace();
            renderThread = &sharedRenderThread->get();
        }

        nativeContext.reset (new NativeContext (component, pixFormat, contextToShare,
                                                c.useMultisampling, c.versionRequired));

        if (nativeContext->createdOk())
        {
            context.nativeContext = nativeContext.get();
            context.currentCachedImage.store (this, std::memory_order_release);
        }
        else
        {
            nativeContext.reset();
        }

        refreshDisplayLinkConnection();
    }

    ~CachedImage() override
    {
        stop();
        CachedImage* expected = this;
        context.currentCachedImage.compare_exchange_strong (expected, nullptr, std::memory_order_acq_rel);
    }

    //==============================================================================
    void start()
    {
        if (nativeContext != nullptr)
            resume();
    }

    void stop()
    {
        // make sure everything has finished executing: stop the render thread entry FIRST,
        // then clear any remaining unpopped async jobs (BlockingWorker::~BlockingWorker signals
        // any waiting caller), avoiding an infinite spin if wglMakeCurrent failed on RenderThread.
        state |= StateFlags::pendingDestruction;
        pause();
        workQueue.clear();
    }

    //==============================================================================
    void pause()
    {
        renderThread->remove (this);

        if ((state.fetch_and (~StateFlags::initialised) & StateFlags::initialised) == 0)
            return;

        ScopedContextActivator activator;
        activator.activate (context);

       #if JUCE_ANDROID
        nativeContext->notifyWillPause();
       #endif

        if (context.renderer != nullptr)
            context.renderer->openGLContextClosing();

        associatedObjectNames.clear();
        associatedObjects.clear();
        cachedImageFrameBuffer.release();
        nativeContext->shutdownOnRenderThread();
    }

    void resume()
    {
        renderThread->add (this);
    }

    //==============================================================================
    void paint (Graphics&) override
    {
        if (MessageManager::getInstance()->isThisTheMessageThread())
        {
            updateViewportSize();
        }
        else
        {
            // If you hit this assertion, it's because paint has been called from a thread other
            // than the message thread. This commonly happens when nesting OpenGL contexts, because
            // the 'outer' OpenGL renderer will attempt to call paint on the 'inner' context's
            // component from the OpenGL thread.
            // Nesting OpenGL contexts is not directly supported, however there is a workaround:
            // https://forum.juce.com/t/opengl-how-do-3d-with-custom-shaders-and-2d-with-juce-paint-methods-work-together/28026/7
            jassertfalse;
        }
    }

    bool invalidateAll() override
    {
        validArea.clear();
        requestComponentRepaint();
        return false;
    }

    bool invalidate (const Rectangle<int>& area) override
    {
        validArea.subtract (area.toFloat().transformedBy (transform).getSmallestIntegerContainer());
        requestComponentRepaint();
        return false;
    }

    // Y2Kmeter patch: component invalidations may be coalesced to the next display
    //   link tick (macOS) or external VBlank flush (non-macOS).
    void requestComponentRepaint()
    {
       #if JUCE_MAC
        if (context.componentRepaintsPacedToDisplay && ! context.continuousRepaint
            && connection.has_value() && lastDisplay.load() != 0)
        {
            // Watchdog: if the display link has not ticked recently (display asleep,
            //   screen reconfiguration...), fall back to an immediate render.
            const auto now = Time::getMillisecondCounter();
            const auto lastTick = lastDisplayTickMs.load();

            if (lastTick != 0 && now - lastTick < 100)
            {
                pacedRepaintPending = true;
                return;
            }
        }
       #else
        if (context.externalFramePacing.load (std::memory_order_acquire)
            && ! context.continuousRepaint.load (std::memory_order_acquire))
        {
            // Watchdog: if flushPacedRepaint() has not been called recently
            //   (startup, modal loop, sleep, hidden tab...), render immediately.
            const auto now = Time::getMillisecondCounter();
            const auto lastTick = lastExternalPaceMs.load (std::memory_order_acquire);

            if (lastTick != 0 && now - lastTick < 100)
            {
                externalPacedRepaintPending.store (true, std::memory_order_release);
                return;
            }
        }
        externalPacedRepaintPending.store (false, std::memory_order_release);
       #endif

        triggerRepaint();
    }

    void flushPacedRepaint (bool refreshWatchdog = true)
    {
       #if ! JUCE_MAC
        if (refreshWatchdog)
            lastExternalPaceMs.store (jmax ((uint32) 1, Time::getMillisecondCounter()), std::memory_order_release);
        else
            lastExternalPaceMs.store (0, std::memory_order_release);

        if (externalPacedRepaintPending.exchange (false, std::memory_order_acq_rel))
            triggerRepaint();
       #else
        ignoreUnused (refreshWatchdog);
       #endif
    }

    void releaseResources() override
    {
        stop();
    }

    void triggerRepaint()
    {
        state |= (StateFlags::pendingRender | StateFlags::paintComponents);
        renderThread->triggerRepaint();
    }

    //==============================================================================
    bool ensureFrameBufferSize (Rectangle<int> viewportArea)
    {
        JUCE_ASSERT_MESSAGE_MANAGER_IS_LOCKED

        auto fbW = cachedImageFrameBuffer.getWidth();
        auto fbH = cachedImageFrameBuffer.getHeight();

        if (fbW != viewportArea.getWidth() || fbH != viewportArea.getHeight() || ! cachedImageFrameBuffer.isValid())
        {
            if (! cachedImageFrameBuffer.initialise (context, viewportArea.getWidth(), viewportArea.getHeight()))
                return false;

            validArea.clear();
            JUCE_CHECK_OPENGL_ERROR
        }

        return true;
    }

    void clearRegionInFrameBuffer (const RectangleList<int>& list)
    {
        glClearColor (0, 0, 0, 0);
        glEnable (GL_SCISSOR_TEST);

        auto previousFrameBufferTarget = OpenGLFrameBuffer::getCurrentFrameBufferTarget();
        cachedImageFrameBuffer.makeCurrentRenderingTarget();
        auto imageH = cachedImageFrameBuffer.getHeight();

        for (auto& r : list)
        {
            glScissor (r.getX(), imageH - r.getBottom(), r.getWidth(), r.getHeight());
            glClear (GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        }

        glDisable (GL_SCISSOR_TEST);
        context.extensions.glBindFramebuffer (GL_FRAMEBUFFER, previousFrameBufferTarget);
        JUCE_CHECK_OPENGL_ERROR
    }

    struct ScopedContextActivator
    {
        bool activate (OpenGLContext& ctx)
        {
            if (! active)
                active = ctx.makeActive();

            return active;
        }

        ~ScopedContextActivator()
        {
            if (active)
                OpenGLContext::deactivateCurrentContext();
        }

    private:
        bool active = false;
    };

    enum class RenderStatus
    {
        nominal,
        messageThreadAborted,
        noWork,
    };

    RenderStatus renderFrame (MessageManager::Lock& mmLock)
    {
        const UICallbackContext::Scope uiScope (component.getUIContext());
        ScopedContextActivator contextActivator;

        if (! isFlagSet (state, StateFlags::initialised))
        {
            switch (initialiseOnThread (contextActivator))
            {
                case InitResult::fatal:
                case InitResult::retry: return RenderStatus::noWork;
                case InitResult::success: break;
            }
        }

        state |= StateFlags::initialised;

       #if JUCE_IOS
        if (backgroundProcessCheck.isBackgroundProcess())
            return RenderStatus::noWork;
       #endif

        std::optional<MessageManager::Lock::ScopedTryLockType> scopedLock;

        const auto stateToUse = state.fetch_and (StateFlags::persistent);

       #if JUCE_MAC
        // On macOS, we use a display link callback to trigger repaints, rather than
        // letting them run at full throttle
        const auto noAutomaticRepaint = true;
       #else
        const auto noAutomaticRepaint = ! context.continuousRepaint;
       #endif

        if (! isFlagSet (stateToUse, StateFlags::pendingRender) && noAutomaticRepaint)
            return RenderStatus::noWork;

        const auto isUpdating = isFlagSet (stateToUse, StateFlags::paintComponents);

        // Y2Kmeter patch: render thread phase timing
        using StatsClock = std::chrono::steady_clock;
        const auto usBetween = [] (StatsClock::time_point a, StatsClock::time_point b)
        {
            return (int64) std::chrono::duration_cast<std::chrono::microseconds> (b - a).count();
        };
        auto& stats = context.renderStatsAccum;
        auto tMark = StatsClock::now();

        const bool isPacedNonContinuous = ! context.continuousRepaint.load (std::memory_order_acquire)
            && (context.componentRepaintsPacedToDisplay.load (std::memory_order_acquire)
                || context.externalFramePacing.load (std::memory_order_acquire));

        if (context.renderComponents && isUpdating)
        {
            bool abortScope = false;
            // If we early-exit here, we need to restore these flags so that the render is
            // attempted again in the next time slice.
            const ScopeGuard scope { [&] { if (! abortScope) state |= stateToUse; } };

            // Y2Kmeter patch (Windows): let the renderer do lock-free work (offscreen FBO
            //   rendering that doesn't touch the component tree) while the message thread
            //   keeps running. It also counts towards the anti-hogging delay below.
           #if JUCE_WINDOWS
            if (context.renderer != nullptr && ! renderThread->isListChanging()
                && contextActivator.activate (context))
            {
                NativeContext::Locker locker (*nativeContext);
                OpenGLRendering::SavedBinding<OpenGLRendering::TraitsVAO> vaoBinding;

                const auto currentAreaAndScale = areaAndScale.get();
                glViewport (0, 0, currentAreaAndScale.area.getWidth(), currentAreaAndScale.area.getHeight());
                context.currentRenderScale = currentAreaAndScale.scale;
                context.renderer->renderOpenGLPreLock();
                clearGLError();

                const auto tNow = StatsClock::now();
                stats.preLockUs += usBetween (tMark, tNow);
                tMark = tNow;
            }
           #endif

            // This avoids hogging the message thread when doing intensive rendering.
            // Y2Kmeter patch: paced non-continuous contexts are already bounded by
            //   the display VBlank cadence; skip the hardcoded 2ms sleep (yield only
            //   if <250us since lock release) so burst/recovery frames stay inside 16.67ms.
            if (isPacedNonContinuous)
            {
                if (std::chrono::steady_clock::now() < lastMMLockReleaseTime + std::chrono::microseconds { 250 })
                    std::this_thread::yield();
            }
            else
            {
                std::this_thread::sleep_until (lastMMLockReleaseTime + std::chrono::milliseconds { 2 });
            }

            {
                const auto tNow = StatsClock::now();
                stats.sleepUs += usBetween (tMark, tNow);
                tMark = tNow;
            }

            if (renderThread->isListChanging())
                return RenderStatus::messageThreadAborted;

            doWorkWhileWaitingForLock (contextActivator);

            scopedLock.emplace (mmLock);

            // If we can't get the lock here, it's probably because a context has been removed
            // on the main thread.
            // We return, just in case this renderer needs to be removed from the rendering thread.
            // If another renderer is being removed instead, then we should be able to get the lock
            // next time round.
            if (! scopedLock->isLocked())
                return RenderStatus::messageThreadAborted;

            abortScope = true;
        }

        {
            const auto tNow = StatsClock::now();
            stats.lockWaitUs += usBetween (tMark, tNow);
            tMark = tNow;
        }

        {
            NativeContext::Locker locker (*nativeContext);

            if (! contextActivator.activate (context))
                return RenderStatus::noWork;

            JUCE_CHECK_OPENGL_ERROR

            doWorkWhileWaitingForLock (contextActivator);

            const auto currentAreaAndScale = areaAndScale.get();
            const auto viewportArea = currentAreaAndScale.area;

           #if JUCE_WINDOWS
            nativeContext->prepareFrameTarget (viewportArea.getWidth(),
                                               viewportArea.getHeight(),
                                               context.isTransparentCompositionEnabled(),
                                               context.isSwapChainFreeCompositionEnabled());
           #endif

            if (context.renderer != nullptr)
            {
                OpenGLRendering::SavedBinding<OpenGLRendering::TraitsVAO> vaoBinding;

                glViewport (0, 0, viewportArea.getWidth(), viewportArea.getHeight());
                context.currentRenderScale = currentAreaAndScale.scale;
                context.renderer->renderOpenGL();
                clearGLError();
            }

            {
                const auto tNow = StatsClock::now();
                stats.rendererUs += usBetween (tMark, tNow);
                tMark = tNow;
            }

            if (context.renderComponents)
            {
                if (isUpdating)
                {
                    paintComponent (currentAreaAndScale);

                    if (! isFlagSet (state, StateFlags::initialised))
                        return RenderStatus::noWork;

                    scopedLock.reset();
                    lastMMLockReleaseTime = std::chrono::steady_clock::now();

                    stats.paintedFrames += 1;
                    stats.paintUs += usBetween (tMark, lastMMLockReleaseTime);
                    tMark = lastMMLockReleaseTime;
                }

                glViewport (0, 0, viewportArea.getWidth(), viewportArea.getHeight());
                drawComponentBuffer();
            }

            // Y2Kmeter patch: post-component overlay hook (e.g. GL-batched ToyBox).
            // Runs AFTER drawComponentBuffer() and AFTER MessageManager lock release,
            // BEFORE bufferSwapper.swap(), even when isUpdating == false.
            if (context.renderer != nullptr)
            {
                OpenGLRendering::SavedBinding<OpenGLRendering::TraitsVAO> vaoBinding;

                glViewport (0, 0, viewportArea.getWidth(), viewportArea.getHeight());
                context.currentRenderScale = currentAreaAndScale.scale;
                context.renderer->renderOpenGLPostComponentBuffer();
                clearGLError();
            }

            {
                const auto tNow = StatsClock::now();
                stats.drawUs += usBetween (tMark, tNow);
                tMark = tNow;
            }
        }

        bufferSwapper.swap (isPacedNonContinuous);

        stats.swapUs += usBetween (tMark, StatsClock::now());
        stats.frames += 1;
        return RenderStatus::nominal;
    }

    void updateViewportSize()
    {
        JUCE_ASSERT_MESSAGE_THREAD

        if (auto* peer = component.getPeer())
        {
            auto& desktop = Desktop::getInstance();
            const auto localBounds = component.getLocalBounds();
            const auto globalArea = component.getScreenBounds() * desktop.getGlobalScaleFactor();

           #if JUCE_MAC
            updateScreen();

            const auto displayScale = std::invoke ([this]
            {
                if (auto* view = getCurrentView())
                {
                    if ([view respondsToSelector: @selector (backingScaleFactor)])
                        return [(id) view backingScaleFactor];

                    if (auto* window = [view window])
                        return [window backingScaleFactor];
                }

                return areaAndScale.get().scale;
            });

            const auto newArea = globalArea.withZeroOrigin() * displayScale;
           #else
            // [Y2Kmeter patch] 混合 DPI 多屏壁纸嵌入窗 / 防跨屏弹窗：若顶层窗口显式绑定了物理显示器原点，
            //   按该显示器精确换算 OpenGL 物理视口尺寸，防止主屏 Progman DPI 与副屏 Display::scale 失配导致左下角裁剪与黑边。
            const Displays::Display* pinnedDisplay = nullptr;
            if (auto* topComp = component.getTopLevelComponent())
            {
                const auto& props = topComp->getProperties();
                if (props.contains ("y2kAnchorMonitorPhysX") && props.contains ("y2kAnchorMonitorPhysY"))
                {
                    const Point<int> anchorPhys ((int) props["y2kAnchorMonitorPhysX"],
                                                 (int) props["y2kAnchorMonitorPhysY"]);
                    for (const auto& d : desktop.getDisplays().displays)
                    {
                        if (d.topLeftPhysical == anchorPhys)
                        {
                            pinnedDisplay = &d;
                            break;
                        }
                    }
                }
            }

            const auto newArea = desktop.getDisplays()
                                        .logicalToPhysical (globalArea, pinnedDisplay)
                                                       .withZeroOrigin();
           #endif

            // On Windows some hosts (Pro Tools 2022.7) do not take the current DPI into account
            // when sizing plugin editor windows.
            //
            // Also in plugins on Windows, the plugin HWND's DPI settings generally don't reflect
            // the desktop scaling setting and Displays::Display::scale will return an incorrect 1.0
            // value. Our plugin wrappers will use a combination of querying the plugin HWND's
            // parent HWND (the host HWND), and utilising the scale factor reported by the host
            // through the plugin API. This scale is then added as a transformation to the
            // AudioProcessorEditor.
            //
            // Hence, instead of querying the OS for the DPI of the editor window,
            // we approximate based on the physical size of the window that was actually provided
            // for the context to draw into. This may break if the OpenGL context's component is
            // scaled differently in its width and height - but in this case, a single scale factor
            // isn't that helpful anyway.
            const auto newScale = (float) newArea.getWidth() / (float) localBounds.getWidth();

            areaAndScale.set ({ newArea, newScale }, [&]
            {
                // Transform is only accessed when the message manager is locked
                transform = AffineTransform::scale ((float) newArea.getWidth()  / (float) localBounds.getWidth(),
                                                    (float) newArea.getHeight() / (float) localBounds.getHeight());

                nativeContext->updateWindowPosition (peer->getAreaCoveredBy (component));
                invalidateAll();
            });
        }
    }

    void checkViewportBounds()
    {
        auto screenBounds = component.getTopLevelComponent()->getScreenBounds();

        if (lastScreenBounds != screenBounds)
        {
            updateViewportSize();
            lastScreenBounds = screenBounds;
        }
    }

    void paintComponent (const AreaAndScale& currentAreaAndScale)
    {
        JUCE_ASSERT_MESSAGE_MANAGER_IS_LOCKED

        // you mustn't set your own cached image object when attaching a GL context!
        jassert (get (component) == this);

        if (! ensureFrameBufferSize (currentAreaAndScale.area))
            return;

        RectangleList<int> invalid (currentAreaAndScale.area);
        invalid.subtract (validArea);
        validArea = currentAreaAndScale.area;

        if (! invalid.isEmpty())
        {
            // Y2Kmeter patch: invalidated pixel count for the stats
            {
                int64 pixels = 0;

                for (auto& r : invalid)
                    pixels += (int64) r.getWidth() * (int64) r.getHeight();

                context.renderStatsAccum.paintedPixels += pixels;
            }

            clearRegionInFrameBuffer (invalid);

            {
                std::unique_ptr<LowLevelGraphicsContext> g (createOpenGLGraphicsContext (context, cachedImageFrameBuffer));
                g->clipToRectangleList (invalid);
                g->addTransform (transform);

                paintOwner (*g);
                JUCE_CHECK_OPENGL_ERROR
            }
        }

        JUCE_CHECK_OPENGL_ERROR
    }

    void drawComponentBuffer()
    {
        if (! OpenGLRendering::TraitsVAO::isCoreProfile())
            glEnable (GL_TEXTURE_2D);

       #if JUCE_WINDOWS
        // some old drivers are missing this function, so try to at least avoid a crash here,
        // but if you hit this assertion you may want to have your own version check before using the
        // component rendering stuff on such old drivers.
        jassert (context.extensions.glActiveTexture != nullptr);
        if (context.extensions.glActiveTexture != nullptr)
       #endif
        {
            context.extensions.glActiveTexture (GL_TEXTURE0);
        }

        glBindTexture (GL_TEXTURE_2D, cachedImageFrameBuffer.getTextureID());

        const Rectangle<int> cacheBounds (cachedImageFrameBuffer.getWidth(), cachedImageFrameBuffer.getHeight());
        copyTextureImpl (context, true, cacheBounds, cacheBounds, cacheBounds.getWidth(), cacheBounds.getHeight(), false, true, false);
        glBindTexture (GL_TEXTURE_2D, 0);
        JUCE_CHECK_OPENGL_ERROR
    }

    void paintOwner (LowLevelGraphicsContext& llgc)
    {
        Graphics g (llgc);

      #if JUCE_ENABLE_REPAINT_DEBUGGING
       #ifdef JUCE_IS_REPAINT_DEBUGGING_ACTIVE
        if (JUCE_IS_REPAINT_DEBUGGING_ACTIVE)
       #endif
        {
            g.saveState();
        }
       #endif

        JUCE_TRY
        {
            component.paintEntireComponent (g, false);
        }
        JUCE_CATCH_EXCEPTION

      #if JUCE_ENABLE_REPAINT_DEBUGGING
       #ifdef JUCE_IS_REPAINT_DEBUGGING_ACTIVE
        if (JUCE_IS_REPAINT_DEBUGGING_ACTIVE)
       #endif
        {
            // enabling this code will fill all areas that get repainted with a colour overlay, to show
            // clearly when things are being repainted.
            g.restoreState();

            static Random rng;
            g.fillAll (Colour ((uint8) rng.nextInt (255),
                               (uint8) rng.nextInt (255),
                               (uint8) rng.nextInt (255),
                               (uint8) 0x50));
        }
       #endif
    }

    void handleResize()
    {
        updateViewportSize();

       #if JUCE_MAC
        if (isFlagSet (state, StateFlags::initialised))
        {
            [nativeContext->view update];

            // We're already on the message thread, no need to lock it again.
            MessageManager::Lock mml;
            renderFrame (mml);
        }
       #endif
    }

    //==============================================================================
    InitResult initialiseOnThread (ScopedContextActivator& activator)
    {
        // On android, this can get called twice, so drop any previous state.
        associatedObjectNames.clear();
        associatedObjects.clear();
        cachedImageFrameBuffer.release();

        activator.activate (context);

        if (const auto nativeResult = nativeContext->initialiseOnRenderThread (context); nativeResult != InitResult::success)
            return nativeResult;

       #if JUCE_ANDROID
        // On android the context may be created in initialiseOnRenderThread
        // and we therefore need to call makeActive again
        context.makeActive();
       #endif

        gl::loadFunctions();

       #if JUCE_DEBUG && ! JUCE_DISABLE_ASSERTIONS
        if (getOpenGLVersion() >= Version { 4, 3 } && glDebugMessageCallback != nullptr)
        {
            glEnable (GL_DEBUG_OUTPUT);
            glEnable (GL_DEBUG_OUTPUT_SYNCHRONOUS);
            glDebugMessageCallback ([] (GLenum, GLenum type, GLuint, GLenum severity, GLsizei, const GLchar* message, const void*)
            {
                // This may reiterate issues that are also flagged by JUCE_CHECK_OPENGL_ERROR.
                // The advantage of this callback is that it will catch *all* errors, even if we
                // forget to check manually.
                DBG ("OpenGL DBG message: " << message);
                jassert (type != GL_DEBUG_TYPE_ERROR && severity != GL_DEBUG_SEVERITY_HIGH);
            }, nullptr);
        }
       #endif

        const auto currentViewportArea = areaAndScale.get().area;
        glViewport (0, 0, currentViewportArea.getWidth(), currentViewportArea.getHeight());

        nativeContext->setSwapInterval (1);

       #if ! JUCE_OPENGL_ES
        JUCE_CHECK_OPENGL_ERROR
        shadersAvailable = OpenGLShaderProgram::getLanguageVersion() > 0;
        clearGLError();
       #endif

        textureNpotSupported = contextHasTextureNpotFeature();

        if (context.renderer != nullptr)
            context.renderer->newOpenGLContextCreated();

       #if JUCE_ANDROID
        nativeContext->notifyDidResume();
       #endif

        return InitResult::success;
    }

    //==============================================================================
    struct BlockingWorker final : public OpenGLContext::AsyncWorker
    {
        BlockingWorker (OpenGLContext::AsyncWorker::Ptr && workerToUse)
            : originalWorker (std::move (workerToUse))
        {}

        ~BlockingWorker() override
        {
            finishedSignal.signal();
        }

        void operator() (OpenGLContext& calleeContext) override
        {
            if (originalWorker != nullptr)
                (*originalWorker) (calleeContext);

            finishedSignal.signal();
        }

        void block() noexcept  { finishedSignal.wait(); }

        OpenGLContext::AsyncWorker::Ptr originalWorker;
        WaitableEvent finishedSignal;
    };

    void doWorkWhileWaitingForLock (ScopedContextActivator& contextActivator)
    {
        while (workQueue.size() > 0)
        {
            if (renderThread->isListChanging() || ! contextActivator.activate (context))
                break;

            const auto work = workQueue.removeAndReturn (0);
            if (work == nullptr)
                break;

            NativeContext::Locker locker (*nativeContext);

            (*work) (context);
            clearGLError();
        }
    }

    void execute (OpenGLContext::AsyncWorker::Ptr workerToUse, bool shouldBlock)
    {
        if (! isFlagSet (state, StateFlags::pendingDestruction))
        {
            if (shouldBlock)
            {
                auto blocker = new BlockingWorker (std::move (workerToUse));
                OpenGLContext::AsyncWorker::Ptr worker (*blocker);
                workQueue.add (worker);

                renderThread->abortLock();
                context.triggerRepaint();

                blocker->block();
            }
            else
            {
                workQueue.add (std::move (workerToUse));

                renderThread->abortLock();
                context.triggerRepaint();
            }
        }
        else
        {
            jassertfalse; // you called execute AFTER you detached your OpenGLContext
        }
    }

    //==============================================================================
    static CachedImage* get (Component& c) noexcept
    {
        return dynamic_cast<CachedImage*> (c.getCachedComponentImage());
    }

    class RenderThread
    {
    public:
        RenderThread() = default;

        ~RenderThread()
        {
            flags.setDestructing();
            thread.join();
        }

        void add (CachedImage* x)
        {
            const std::scoped_lock lock { listMutex };
            images.push_back (x);
        }

        void remove (CachedImage* x)
        {
            JUCE_ASSERT_MESSAGE_THREAD;

            flags.setSafe (false);
            abortLock();

            {
                const std::scoped_lock lock { callbackMutex, listMutex };
                images.remove (x);
            }

            flags.setSafe (true);
        }

        bool contains (CachedImage* x)
        {
            const std::scoped_lock lock { listMutex };
            return std::find (images.cbegin(), images.cend(), x) != images.cend();
        }

        void triggerRepaint()   { flags.setRenderRequested(); }

        void abortLock()        { messageManagerLock.abort(); }

        bool isListChanging()   { return ! flags.isSafe(); }

    private:
        RenderStatus renderAll()
        {
            auto result = RenderStatus::noWork;

            const std::scoped_lock lock { callbackMutex, listMutex };

            for (auto* x : images)
            {
                listMutex.unlock();
                const ScopeGuard scope { [&] { listMutex.lock(); } };

                const auto status = x->renderFrame (messageManagerLock);

                switch (status)
                {
                    case RenderStatus::noWork: break;
                    case RenderStatus::nominal: result = RenderStatus::nominal; break;
                    case RenderStatus::messageThreadAborted: return RenderStatus::messageThreadAborted;
                }
            }

            return result;
        }

        /*  Allows the main thread to communicate changes to the render thread.

            When the render thread needs to change in some way (asked to resume rendering,
            a renderer is added/removed, or the thread needs to stop prior to destruction),
            the main thread can set the appropriate flag on this structure. The render thread
            will call waitForWork() repeatedly, pausing when the render thread has no work to do,
            and resuming when requested by the main thread.
        */
        class Flags
        {
        public:
            void setDestructing()       { update ([] (auto& f) { f |= destructorCalled; }); }
            void setRenderRequested()   { update ([] (auto& f) { f |= renderRequested;  }); }

            void setSafe (const bool safe)
            {
                update ([safe] (auto& f)
                {
                    if (safe)
                        f |= listSafe;
                    else
                        f &= ~listSafe;
                });
            }

            bool isSafe()
            {
                const std::scoped_lock lock { mutex };
                return (flags & listSafe) != 0;
            }

            /*  Blocks until the 'safe' flag is set, and at least one other flag is set.
                After returning, the renderRequested flag will be unset.
                Returns true if rendering should continue.
            */
            bool waitForWork (bool requestRender)
            {
                std::unique_lock lock { mutex };
                flags |= (requestRender ? renderRequested : 0);
                condvar.wait (lock, [this] { return flags > listSafe; });
                flags &= ~renderRequested;
                return ((flags & destructorCalled) == 0);
            }

        private:
            template <typename Fn>
            void update (Fn fn)
            {
                {
                    const std::scoped_lock lock { mutex };
                    fn (flags);
                }

                condvar.notify_one();
            }

            enum
            {
                renderRequested  = 1 << 0,
                destructorCalled = 1 << 1,
                listSafe         = 1 << 2
            };

            std::mutex mutex;
            std::condition_variable condvar;
            int flags = listSafe;
        };

        MessageManager::Lock messageManagerLock;
        std::mutex listMutex, callbackMutex;
        std::list<CachedImage*> images;
        Flags flags;

        std::thread thread { [this]
        {
            Thread::setCurrentThreadName ("OpenGL Renderer");
            while (flags.waitForWork (renderAll() != RenderStatus::noWork)) {}
        } };
    };

    void refreshDisplayLinkConnection()
    {
       #if JUCE_MAC
        if (context.continuousRepaint || context.componentRepaintsPacedToDisplay)
        {
            connection.emplace (sharedDisplayLinks->registerFactory ([this] (CGDirectDisplayID display)
            {
                return [this, display] (double)
                {
                    if (display != lastDisplay)
                        return;

                    if (context.continuousRepaint)
                    {
                        triggerRepaint();
                        return;
                    }

                    lastDisplayTickMs = jmax ((uint32) 1, Time::getMillisecondCounter());

                    if (pacedRepaintPending.exchange (false))
                        triggerRepaint();
                };
            }));
        }
        else
        {
            connection.reset();
        }
       #endif
    }

    //==============================================================================
    class BufferSwapper final : private AsyncUpdater
    {
    public:
        explicit BufferSwapper (CachedImage& img)
            : image (img) {}

        ~BufferSwapper() override
        {
            cancelPendingUpdate();
        }

        void swap (bool isPacedNonContinuous = false)
        {
            static const auto swapBuffersOnMainThread = []
            {
                const auto os = SystemStats::getOperatingSystemType();

                if ((os & SystemStats::MacOSX) != 0)
                    return (os != SystemStats::MacOSX && os < SystemStats::MacOSX_10_14);

                return false;
            }();

            if (swapBuffersOnMainThread && ! MessageManager::getInstance()->isThisTheMessageThread())
            {
                triggerAsyncUpdate();
            }
            else
            {
               #if JUCE_WINDOWS
                image.nativeContext->swapBuffers (isPacedNonContinuous);
               #else
                ignoreUnused (isPacedNonContinuous);
                image.nativeContext->swapBuffers();
               #endif
            }
        }

    private:
        void handleAsyncUpdate() override
        {
            ScopedContextActivator activator;
            activator.activate (image.context);

            NativeContext::Locker locker (*image.nativeContext);
            image.nativeContext->swapBuffers();
        }

        CachedImage& image;
    };

    //==============================================================================
    friend class NativeContext;
    std::unique_ptr<NativeContext> nativeContext;

    OpenGLContext& context;
    Component& component;

    // Y2Kmeter patch: optional dedicated RenderThread per context
    std::optional<SharedResourcePointer<RenderThread>> sharedRenderThread;
    std::unique_ptr<RenderThread> ownedRenderThread;
    RenderThread* renderThread = nullptr;

    OpenGLFrameBuffer cachedImageFrameBuffer;
    RectangleList<int> validArea;
    Rectangle<int> lastScreenBounds;
    AffineTransform transform;
    LockedAreaAndScale areaAndScale;

    StringArray associatedObjectNames;
    ReferenceCountedArray<ReferenceCountedObject> associatedObjects;

    WaitableEvent canPaintNowFlag, finishedPaintingFlag;
   #if JUCE_OPENGL_ES
    bool shadersAvailable = true;
   #else
    bool shadersAvailable = false;
   #endif
    bool textureNpotSupported = false;
    std::chrono::steady_clock::time_point lastMMLockReleaseTime{};
    BufferSwapper bufferSwapper { *this };

   #if JUCE_MAC
    NSView* getCurrentView() const
    {
        JUCE_ASSERT_MESSAGE_THREAD;

        if (auto* peer = component.getPeer())
            return static_cast<NSView*> (peer->getNativeHandle());

        return nullptr;
    }

    NSWindow* getCurrentWindow() const
    {
        JUCE_ASSERT_MESSAGE_THREAD;

        if (auto* view = getCurrentView())
            return [view window];

        return nullptr;
    }

    NSScreen* getCurrentScreen() const
    {
        JUCE_ASSERT_MESSAGE_THREAD;

        if (auto* window = getCurrentWindow())
            return [window screen];

        return nullptr;
    }

    void updateScreen()
    {
        const auto screen = getCurrentScreen();
        const auto display = ScopedDisplayLink::getDisplayIdForScreen (screen);

        if (lastDisplay.exchange (display) == display)
            return;

        const auto newRefreshPeriod = sharedDisplayLinks->getNominalVideoRefreshPeriodSForScreen (display);

        if (newRefreshPeriod != 0.0 && ! approximatelyEqual (std::exchange (refreshPeriod, newRefreshPeriod), newRefreshPeriod))
            nativeContext->setNominalVideoRefreshPeriodS (newRefreshPeriod);

        updateColourSpace();
    }

    void updateColourSpace()
    {
        if (auto* view = nativeContext->getNSView())
            if (auto* window = [view window])
                [window setColorSpace: [NSColorSpace sRGBColorSpace]];
    }

    std::atomic<CGDirectDisplayID> lastDisplay { 0 };
    double refreshPeriod = 0.0;

    // Y2Kmeter patch: display-paced component repaints
    std::atomic<bool> pacedRepaintPending { false };
    std::atomic<uint32> lastDisplayTickMs { 0 };

    FunctionNotificationCenterObserver observer { NSWindowDidChangeScreenNotification,
                                                  getCurrentWindow(),
                                                  [this] { updateScreen(); } };

    // Note: the NSViewComponentPeer also has a SharedResourcePointer<PerScreenDisplayLinks> to
    // avoid unnecessarily duplicating display-link threads.
    SharedResourcePointer<PerScreenDisplayLinks> sharedDisplayLinks;

    // On macOS, rather than letting swapBuffers block as appropriate, we use a display link
    // callback to mark the view as needing to repaint.
    std::optional<PerScreenDisplayLinks::Connection> connection;
   #else
    // Y2Kmeter patch: external display-paced component/GL repaints (Windows/Linux)
    std::atomic<bool> externalPacedRepaintPending { false };
    std::atomic<uint32> lastExternalPaceMs { 0 };
   #endif

    enum StateFlags
    {
        pendingRender           = 1 << 0,
        paintComponents         = 1 << 1,
        pendingDestruction      = 1 << 2,
        initialised             = 1 << 3,

        // Flags that should retain their state after each frame
        persistent              = initialised | pendingDestruction
    };

    std::atomic<int> state { 0 };
    ReferenceCountedArray<OpenGLContext::AsyncWorker, CriticalSection> workQueue;

   #if JUCE_IOS
    iOSBackgroundProcessCheck backgroundProcessCheck;
   #endif

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CachedImage)
};

//==============================================================================
class OpenGLContext::Attachment final : public ComponentMovementWatcher,
                                        private Timer
{
public:
    Attachment (OpenGLContext& c, Component& comp)
       : ComponentMovementWatcher (&comp), context (c)
    {
        if (canBeAttached (comp))
            attach();
    }

    ~Attachment() override
    {
        detach();
    }

    void detach()
    {
        if (auto* comp = getComponent())
        {
            stop();
            detail::ComponentHelpers::releaseAllCachedImageResources (*comp);
            comp->setCachedComponentImage (nullptr);
        }
        context.currentCachedImage.store (nullptr, std::memory_order_release);
        context.nativeContext = nullptr;
    }

    void componentMovedOrResized (bool /*wasMoved*/, bool /*wasResized*/) override
    {
        auto& comp = *getComponent();

        if (isAttached (comp) != canBeAttached (comp))
            componentVisibilityChanged();

        if (comp.getWidth() > 0 && comp.getHeight() > 0
             && context.nativeContext != nullptr)
        {
            if (auto* c = CachedImage::get (comp))
                c->handleResize();

            if (auto* peer = comp.getTopLevelComponent()->getPeer())
                context.nativeContext->updateWindowPosition (peer->getAreaCoveredBy (comp));
        }
    }

    using ComponentMovementWatcher::componentMovedOrResized;

    void componentPeerChanged() override
    {
        detach();
        componentVisibilityChanged();
    }

    void componentVisibilityChanged() override
    {
        auto& comp = *getComponent();

        if (canBeAttached (comp))
        {
            if (isAttached (comp))
                comp.repaint(); // (needed when windows are un-minimised)
            else
                attach();
        }
        else
        {
            detach();
        }
    }

    using ComponentMovementWatcher::componentVisibilityChanged;

   #if JUCE_DEBUG || JUCE_LOG_ASSERTIONS
    void componentBeingDeleted (Component& c) override
    {
        /* You must call detach() or delete your OpenGLContext to remove it
           from a component BEFORE deleting the component that it is using!
        */
        jassertfalse;

        ComponentMovementWatcher::componentBeingDeleted (c);
    }
   #endif

private:
    OpenGLContext& context;

    bool canBeAttached (const Component& comp) noexcept
    {
        return (! context.overrideCanAttach) && comp.getWidth() > 0 && comp.getHeight() > 0 && isShowingOrMinimised (comp);
    }

    static bool isShowingOrMinimised (const Component& c)
    {
        if (! c.isVisible())
            return false;

        if (auto* p = c.getParentComponent())
            return isShowingOrMinimised (*p);

        return c.getPeer() != nullptr;
    }

    static bool isAttached (const Component& comp) noexcept
    {
        return comp.getCachedComponentImage() != nullptr;
    }

    void attach()
    {
        auto& comp = *getComponent();
        auto* newCachedImage = new CachedImage (context, comp,
                                                context.openGLPixelFormat,
                                                context.contextToShareWith);
        comp.setCachedComponentImage (newCachedImage);

        start();
    }

    void stop()
    {
        stopTimer();

        auto& comp = *getComponent();

       #if JUCE_MAC
        #if ! JUCE_MAC_API_VERSION_MIN_REQUIRED_AT_LEAST (15, 0)
        // According to a warning triggered on macOS 15 and above this doesn't do anything!
        [[(NSView*) comp.getWindowHandle() window] disableScreenUpdatesUntilFlush];
        #endif
       #endif

        if (auto* oldCachedImage = CachedImage::get (comp))
            oldCachedImage->stop(); // (must stop this before detaching it from the component)
    }

    void start()
    {
        auto& comp = *getComponent();

        if (auto* cachedImage = CachedImage::get (comp))
        {
            cachedImage->start(); // (must wait until this is attached before starting its thread)
            cachedImage->updateViewportSize();

            startTimer (400);
        }
    }

    void timerCallback() override
    {
        if (auto* cachedImage = CachedImage::get (*getComponent()))
            cachedImage->checkViewportBounds();
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Attachment)
};

//==============================================================================
OpenGLContext::OpenGLContext()
{
}

OpenGLContext::~OpenGLContext()
{
    detach();
}

void OpenGLContext::setRenderer (OpenGLRenderer* rendererToUse) noexcept
{
    // This method must not be called when the context has already been attached!
    // Call it before attaching your context, or use detach() first, before calling this!
    jassert (nativeContext == nullptr);

    renderer = rendererToUse;
}

void OpenGLContext::setComponentPaintingEnabled (bool shouldPaintComponent) noexcept
{
    // This method must not be called when the context has already been attached!
    // Call it before attaching your context, or use detach() first, before calling this!
    jassert (nativeContext == nullptr);

    renderComponents = shouldPaintComponent;
}

void OpenGLContext::setContinuousRepainting (bool shouldContinuouslyRepaint) noexcept
{
    continuousRepaint = shouldContinuouslyRepaint;

   #if JUCE_MAC
    if (auto* component = getTargetComponent())
    {
        detach();
        attachment.reset (new Attachment (*this, *component));
    }

    if (auto* cachedImage = getCachedImage())
        cachedImage->refreshDisplayLinkConnection();
   #endif

    triggerRepaint();
}

void OpenGLContext::setComponentRepaintsPacedToDisplay (bool shouldPace) noexcept
{
    componentRepaintsPacedToDisplay = shouldPace;

   #if JUCE_MAC
    if (auto* cachedImage = getCachedImage())
        cachedImage->refreshDisplayLinkConnection();
   #endif
}

void OpenGLContext::triggerRepaintPacedToDisplay()
{
    if (auto* cachedImage = getCachedImage())
        cachedImage->requestComponentRepaint();
}

void OpenGLContext::setExternalFramePacing (bool shouldPace)
{
    externalFramePacing.store (shouldPace, std::memory_order_release);

    if (! shouldPace)
        if (auto* cachedImage = getCachedImage())
            cachedImage->flushPacedRepaint (false);
}

void OpenGLContext::flushPacedRepaint()
{
    if (auto* cachedImage = getCachedImage())
        cachedImage->flushPacedRepaint();
}

void OpenGLContext::setUseDedicatedRenderThread (bool shouldUseDedicated) noexcept
{
    // This method must not be called when the context has already been attached!
    jassert (nativeContext == nullptr);
    useDedicatedRenderThread = shouldUseDedicated;
}

OpenGLContext::RenderStats OpenGLContext::takeRenderStats() noexcept
{
    RenderStats s;
    auto& a = renderStatsAccum;
    const auto ms = [] (std::atomic<int64>& v) { return (double) v.exchange (0) / 1000.0; };

    s.frames        = (int) a.frames.exchange (0);
    s.paintedFrames = (int) a.paintedFrames.exchange (0);
    s.sleepMs       = ms (a.sleepUs);
    s.preLockMs     = ms (a.preLockUs);
    s.lockWaitMs    = ms (a.lockWaitUs);
    s.rendererMs    = ms (a.rendererUs);
    s.paintMs       = ms (a.paintUs);
    s.drawMs        = ms (a.drawUs);
    s.swapMs        = ms (a.swapUs);
    s.paintedMPix   = (double) a.paintedPixels.exchange (0) / 1.0e6;
    return s;
}

void OpenGLContext::setPixelFormat (const OpenGLPixelFormat& preferredPixelFormat) noexcept
{
    // This method must not be called when the context has already been attached!
    // Call it before attaching your context, or use detach() first, before calling this!
    jassert (nativeContext == nullptr);

    openGLPixelFormat = preferredPixelFormat;
}

void OpenGLContext::setTextureMagnificationFilter (OpenGLContext::TextureMagnificationFilter magFilterMode) noexcept
{
    texMagFilter = magFilterMode;
}

void OpenGLContext::setNativeSharedContext (void* nativeContextToShareWith) noexcept
{
    // This method must not be called when the context has already been attached!
    // Call it before attaching your context, or use detach() first, before calling this!
    jassert (nativeContext == nullptr);

    contextToShareWith = nativeContextToShareWith;
}

void OpenGLContext::setMultisamplingEnabled (bool b) noexcept
{
    // This method must not be called when the context has already been attached!
    // Call it before attaching your context, or use detach() first, before calling this!
    jassert (nativeContext == nullptr);

    useMultisampling = b;
}

void OpenGLContext::setOpenGLVersionRequired (OpenGLVersion v) noexcept
{
    versionRequired = v;
}

void OpenGLContext::attachTo (Component& component)
{
    component.repaint();

    if (getTargetComponent() != &component)
    {
        detach();
        attachment.reset (new Attachment (*this, component));
    }
}

void OpenGLContext::detach()
{
    if (auto* a = attachment.get())
    {
        a->detach(); // must detach before nulling our pointer
        attachment.reset();
    }

    currentCachedImage.store (nullptr, std::memory_order_release);
    nativeContext = nullptr;
}

bool OpenGLContext::isAttached() const noexcept
{
    return nativeContext != nullptr;
}

Component* OpenGLContext::getTargetComponent() const noexcept
{
    return attachment != nullptr ? attachment->getComponent() : nullptr;
}

OpenGLContext* OpenGLContext::getContextAttachedTo (Component& c) noexcept
{
    if (auto* ci = CachedImage::get (c))
        return &(ci->context);

    return nullptr;
}

thread_local OpenGLContext* currentThreadActiveContext = nullptr;

OpenGLContext* OpenGLContext::getCurrentContext()
{
    return currentThreadActiveContext;
}

bool OpenGLContext::makeActive() const noexcept
{
    auto& current = currentThreadActiveContext;

    if (nativeContext != nullptr && nativeContext->makeActive())
    {
        current = const_cast<OpenGLContext*> (this);
        return true;
    }

    current = nullptr;
    return false;
}

bool OpenGLContext::isActive() const noexcept
{
    return nativeContext != nullptr && nativeContext->isActive();
}

void OpenGLContext::deactivateCurrentContext()
{
    NativeContext::deactivateCurrentContext();
    currentThreadActiveContext = nullptr;
}

void OpenGLContext::setTransparentCompositionEnabled (bool shouldEnable) noexcept
{
    if (transparentCompositionEnabled.exchange (shouldEnable, std::memory_order_acq_rel) != shouldEnable)
        triggerRepaint();
}

bool OpenGLContext::isTransparentCompositionEnabled() const noexcept
{
    return transparentCompositionEnabled.load (std::memory_order_acquire);
}

void OpenGLContext::setSwapChainFreeCompositionEnabled (bool shouldEnable) noexcept
{
    if (swapChainFreeCompositionEnabled.exchange (shouldEnable, std::memory_order_acq_rel) != shouldEnable)
        triggerRepaint();
}

bool OpenGLContext::isSwapChainFreeCompositionEnabled() const noexcept
{
    return swapChainFreeCompositionEnabled.load (std::memory_order_acquire);
}

void OpenGLContext::triggerRepaint()
{
    if (auto* cachedImage = getCachedImage())
        cachedImage->triggerRepaint();
}

void OpenGLContext::swapBuffers()
{
    if (nativeContext != nullptr)
        nativeContext->swapBuffers();
}

unsigned int OpenGLContext::getFrameBufferID() const noexcept
{
    return nativeContext != nullptr ? nativeContext->getFrameBufferID() : 0;
}

bool OpenGLContext::setSwapInterval (int numFramesPerSwap)
{
    return nativeContext != nullptr && nativeContext->setSwapInterval (numFramesPerSwap);
}

int OpenGLContext::getSwapInterval() const
{
    return nativeContext != nullptr ? nativeContext->getSwapInterval() : 0;
}

void* OpenGLContext::getRawContext() const noexcept
{
    return nativeContext != nullptr ? nativeContext->getRawContext() : nullptr;
}

bool OpenGLContext::isCoreProfile() const
{
    auto* c = getCachedImage();
    return c != nullptr && OpenGLRendering::TraitsVAO::isCoreProfile();
}

OpenGLContext::CachedImage* OpenGLContext::getCachedImage() const noexcept
{
    if (auto* ci = currentCachedImage.load (std::memory_order_acquire))
        return ci;

    if (auto* comp = getTargetComponent())
        return CachedImage::get (*comp);

    return nullptr;
}

bool OpenGLContext::areShadersAvailable() const
{
    auto* c = getCachedImage();
    return c != nullptr && c->shadersAvailable;
}

bool OpenGLContext::isTextureNpotSupported() const
{
    auto* c = getCachedImage();
    return c != nullptr && c->textureNpotSupported;
}

ReferenceCountedObject* OpenGLContext::getAssociatedObject (const char* name) const
{
    jassert (name != nullptr);

    auto* c = getCachedImage();

    // This method must only be called from an openGL rendering callback.
    jassert (c != nullptr && nativeContext != nullptr);
    jassert (getCurrentContext() != nullptr);

    if (c == nullptr || name == nullptr)
        return nullptr;

    auto index = c->associatedObjectNames.indexOf (name);
    return index >= 0 ? c->associatedObjects.getUnchecked (index).get() : nullptr;
}

void OpenGLContext::setAssociatedObject (const char* name, ReferenceCountedObject* newObject)
{
    jassert (name != nullptr);

    if (auto* c = getCachedImage())
    {
        // This method must only be called from an openGL rendering callback.
        jassert (nativeContext != nullptr);
        jassert (getCurrentContext() != nullptr);

        const int index = c->associatedObjectNames.indexOf (name);

        if (index >= 0)
        {
            if (newObject != nullptr)
            {
                c->associatedObjects.set (index, newObject);
            }
            else
            {
                c->associatedObjectNames.remove (index);
                c->associatedObjects.remove (index);
            }
        }
        else if (newObject != nullptr)
        {
            c->associatedObjectNames.add (name);
            c->associatedObjects.add (newObject);
        }
    }
}

void OpenGLContext::setImageCacheSize (size_t newSize) noexcept     { imageCacheMaxSize = newSize; }
size_t OpenGLContext::getImageCacheSize() const noexcept            { return imageCacheMaxSize; }

void OpenGLContext::execute (OpenGLContext::AsyncWorker::Ptr workerToUse, bool shouldBlock)
{
    if (auto* c = getCachedImage())
        c->execute (std::move (workerToUse), shouldBlock);
    else
        jassertfalse; // You must have attached the context to a component
}

//==============================================================================
struct DepthTestDisabler
{
    DepthTestDisabler() noexcept
    {
        glGetBooleanv (GL_DEPTH_TEST, &wasEnabled);

        if (wasEnabled)
            glDisable (GL_DEPTH_TEST);
    }

    ~DepthTestDisabler() noexcept
    {
        if (wasEnabled)
            glEnable (GL_DEPTH_TEST);
    }

    GLboolean wasEnabled;
};

//==============================================================================
namespace
{
    // [Y2Kmeter patch] Y2K.PersistentOverlayQuad: per-context persistent overlay shader + quad VAO/VBO
    // eliminates per-frame glGetIntegerv, glIsEnabled, glGenBuffers/glDeleteBuffers,
    // glGenVertexArrays/glDeleteVertexArrays, and glCheckFramebufferStatus stalls in drawComponentBuffer()/copyTexture().
    struct OverlayShaderProgram final : public ReferenceCountedObject
    {
        explicit OverlayShaderProgram (OpenGLContext& ctx)
            : ownerContext (ctx), program (ctx), params (program)
        {
            ownerContext.extensions.glGenBuffers (1, &quadVbo);
            ownerContext.extensions.glBindBuffer (GL_ARRAY_BUFFER, quadVbo);
            ownerContext.extensions.glBufferData (GL_ARRAY_BUFFER, 8 * sizeof (GLshort), nullptr, GL_STREAM_DRAW);

            if (OpenGLRendering::TraitsVAO::shouldUseCustomVAO())
            {
                glGenVertexArrays (1, &quadVao);
                glBindVertexArray (quadVao);
                ownerContext.extensions.glBindBuffer (GL_ARRAY_BUFFER, quadVbo);
                const auto index = (GLuint) params.positionAttribute.attributeID;
                ownerContext.extensions.glVertexAttribPointer (index, 2, GL_SHORT, GL_FALSE, 4, nullptr);
                ownerContext.extensions.glEnableVertexAttribArray (index);
                glBindVertexArray (0);
            }

            ownerContext.extensions.glBindBuffer (GL_ARRAY_BUFFER, 0);
        }

        ~OverlayShaderProgram() override
        {
            if (OpenGLContext::getCurrentContext() == &ownerContext)
            {
                if (quadVao != 0) glDeleteVertexArrays (1, &quadVao);
                if (quadVbo != 0) ownerContext.extensions.glDeleteBuffers (1, &quadVbo);
            }
        }

        static ReferenceCountedObjectPtr<OverlayShaderProgram> select (OpenGLContext& context)
        {
            static const char programValueID[] = "juceGLComponentOverlayShader";
            ReferenceCountedObjectPtr<OverlayShaderProgram> prog (
                static_cast<OverlayShaderProgram*> (context.getAssociatedObject (programValueID)));

            if (prog == nullptr)
            {
                prog = new OverlayShaderProgram (context);
                context.setAssociatedObject (programValueID, prog.get());
            }

            prog->program.use();
            return prog;
        }

        struct BuiltProgram final : public OpenGLShaderProgram
        {
            explicit BuiltProgram (OpenGLContext& ctx)
                : OpenGLShaderProgram (ctx)
            {
                addVertexShader (OpenGLHelpers::translateVertexShaderToV3 (
                    "attribute " JUCE_HIGHP " vec2 position;"
                    "uniform " JUCE_HIGHP " vec2 screenSize;"
                    "uniform " JUCE_HIGHP " float textureBounds[4];"
                    "uniform " JUCE_HIGHP " vec2 vOffsetAndScale;"
                    "varying " JUCE_HIGHP " vec2 texturePos;"
                    "void main()"
                    "{"
                      JUCE_HIGHP " vec2 scaled = position / (0.5 * screenSize.xy);"
                      "gl_Position = vec4 (scaled.x - 1.0, 1.0 - scaled.y, 0, 1.0);"
                      "texturePos = (position - vec2 (textureBounds[0], textureBounds[1])) / vec2 (textureBounds[2], textureBounds[3]);"
                      "texturePos = vec2 (texturePos.x, vOffsetAndScale.x + vOffsetAndScale.y * texturePos.y);"
                    "}"));

                addFragmentShader (OpenGLHelpers::translateFragmentShaderToV3 (
                    "uniform sampler2D imageTexture;"
                    "varying " JUCE_HIGHP " vec2 texturePos;"
                    "void main()"
                    "{"
                      "gl_FragColor = texture2D (imageTexture, texturePos);"
                    "}"));

                link();
            }
        };

        struct Params
        {
            explicit Params (OpenGLShaderProgram& prog)
                : positionAttribute (prog, "position"),
                  screenSize (prog, "screenSize"),
                  imageTexture (prog, "imageTexture"),
                  textureBounds (prog, "textureBounds"),
                  vOffsetAndScale (prog, "vOffsetAndScale")
            {}

            void set (const float targetWidth, const float targetHeight, const Rectangle<float>& bounds, bool flipVertically) const
            {
                const GLfloat m[] = { bounds.getX(), bounds.getY(), bounds.getWidth(), bounds.getHeight() };
                textureBounds.set (m, 4);
                imageTexture.set (0);
                screenSize.set (targetWidth, targetHeight);

                vOffsetAndScale.set (flipVertically ? 0.0f : 1.0f,
                                     flipVertically ? 1.0f : -1.0f);
            }

            OpenGLShaderProgram::Attribute positionAttribute;
            OpenGLShaderProgram::Uniform screenSize, imageTexture, textureBounds, vOffsetAndScale;
        };

        OpenGLContext& ownerContext;
        BuiltProgram program;
        Params params;
        GLuint quadVbo = 0;
        GLuint quadVao = 0;
    };
}

static void copyTextureImpl (OpenGLContext& ctx,
                             const bool hasAttachment,
                             const Rectangle<int>& targetClipArea,
                             const Rectangle<int>& anchorPosAndTextureSize,
                             const int contextWidth, const int contextHeight,
                             const bool flippedVertically,
                             const bool blend,
                             const bool preserveBindings)
{
    if (contextWidth <= 0 || contextHeight <= 0)
        return;

    JUCE_CHECK_OPENGL_ERROR
    if (blend)
    {
        glBlendFunc (GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glEnable (GL_BLEND);
    }
    else
    {
        glDisable (GL_BLEND);
    }

    const GLboolean prevDepthTest = preserveBindings ? glIsEnabled (GL_DEPTH_TEST) : GL_FALSE;
    glDisable (GL_DEPTH_TEST);

    if (ctx.areShadersAvailable())
    {
        auto left   = (GLshort) targetClipArea.getX();
        auto top    = (GLshort) targetClipArea.getY();
        auto right  = (GLshort) targetClipArea.getRight();
        auto bottom = (GLshort) targetClipArea.getBottom();
        const GLshort vertices[] = { left, bottom, right, bottom, left, top, right, top };

        const bool customVaoMode = OpenGLRendering::TraitsVAO::shouldUseCustomVAO();
        GLint prevProgram = 0;
        GLint prevArrayBuffer = 0;
        GLint prevVao = 0;
        if (preserveBindings)
        {
            glGetIntegerv (GL_CURRENT_PROGRAM, &prevProgram);
            glGetIntegerv (GL_ARRAY_BUFFER_BINDING, &prevArrayBuffer);
            if (customVaoMode)
                glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &prevVao);
        }

        auto overlayPtr = OverlayShaderProgram::select (ctx);
        auto& overlay = *overlayPtr;
        overlay.params.set ((float) contextWidth, (float) contextHeight, anchorPosAndTextureSize.toFloat(), flippedVertically);

        const bool useVao = (overlay.quadVao != 0);
        if (useVao)
            glBindVertexArray (overlay.quadVao);

        ctx.extensions.glBindBuffer (GL_ARRAY_BUFFER, overlay.quadVbo);
        ctx.extensions.glBufferData (GL_ARRAY_BUFFER, sizeof (vertices), nullptr, GL_STREAM_DRAW);
        ctx.extensions.glBufferSubData (GL_ARRAY_BUFFER, 0, sizeof (vertices), vertices);

        const auto index = (GLuint) overlay.params.positionAttribute.attributeID;
        if (! useVao)
        {
            ctx.extensions.glVertexAttribPointer (index, 2, GL_SHORT, GL_FALSE, 4, nullptr);
            ctx.extensions.glEnableVertexAttribArray (index);
        }

       #if JUCE_MAC
        // Protect NSOpenGLView attach / miniaturize / fullscreen resize transitions where FBO 0
        // may momentarily report GL_FRAMEBUFFER_UNDEFINED during synchronous handleResize().
        if (ctx.extensions.glCheckFramebufferStatus (GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
        {
            glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);
        }
        else
        {
            clearGLError();
        }
       #else
        glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);
       #endif

        if (! useVao)
            ctx.extensions.glDisableVertexAttribArray (index);
        else
            glBindVertexArray (preserveBindings ? (GLuint) prevVao : 0);

        ctx.extensions.glBindBuffer (GL_ARRAY_BUFFER, preserveBindings ? (GLuint) prevArrayBuffer : 0);
        ctx.extensions.glUseProgram (preserveBindings ? (GLuint) prevProgram : 0);
    }
    else
    {
        jassert (! hasAttachment); // Running on an old graphics card!
        ignoreUnused (hasAttachment);
    }

    if (preserveBindings && prevDepthTest != GL_FALSE)
        glEnable (GL_DEPTH_TEST);

    JUCE_CHECK_OPENGL_ERROR
}

void OpenGLContext::copyTexture (const Rectangle<int>& targetClipArea,
                                 const Rectangle<int>& anchorPosAndTextureSize,
                                 const int contextWidth, const int contextHeight,
                                 bool flippedVertically,
                                 bool blend)
{
    copyTextureImpl (*this, attachment != nullptr,
                     targetClipArea, anchorPosAndTextureSize,
                     contextWidth, contextHeight,
                     flippedVertically, blend, true);
}

void OpenGLContext::NativeContextListener::addListener (OpenGLContext& ctx, NativeContextListener& l)
{
    ctx.nativeContext->addListener (l);
}

void OpenGLContext::NativeContextListener::removeListener (OpenGLContext& ctx, NativeContextListener& l)
{
    ctx.nativeContext->removeListener (l);
}

#if JUCE_ANDROID

void OpenGLContext::NativeContext::surfaceCreated (LocalRef<jobject> holder)
{
    {
        const std::lock_guard lock { nativeHandleMutex };

        jassert (hasInitialised);

        // has the context already attached?
        jassert (surface.get() == EGL_NO_SURFACE && context.get() == EGL_NO_CONTEXT);

        const auto window = getNativeWindowFromSurfaceHolder (holder);

        if (window == nullptr)
        {
            // failed to get a pointer to the native window so bail out
            jassertfalse;
            return;
        }

        // Reset the surface (only one window surface may be alive at a time)
        context.reset();
        surface.reset();

        // Create the surface
        surface.reset (eglCreateWindowSurface (display, config, window.get(), nullptr));
        jassert (surface.get() != EGL_NO_SURFACE);

        // create the OpenGL context
        EGLint contextAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
        context.reset (eglCreateContext (display, config, EGL_NO_CONTEXT, contextAttribs));
        jassert (context.get() != EGL_NO_CONTEXT);
    }

    if (auto* cached = CachedImage::get (component))
    {
        cached->resume();
        cached->triggerRepaint();
    }
}

void OpenGLContext::NativeContext::surfaceDestroyed (LocalRef<jobject>)
{
    if (auto* cached = CachedImage::get (component))
        cached->pause();

    {
        const std::lock_guard lock { nativeHandleMutex };

        context.reset (EGL_NO_CONTEXT);
        surface.reset (EGL_NO_SURFACE);
    }
}

#endif

} // namespace juce
