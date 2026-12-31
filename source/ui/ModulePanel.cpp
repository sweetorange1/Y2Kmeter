#include "source/ui/ModuleGeometry.h"
#include "source/ui/Millennium.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/Paper.h"
#include "source/ui/SignalChrome.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/MetalGlint.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/ModulePanel.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/toys/ToyKit.h"
#include "source/perf/PerformanceCounterSystem.h"
#include "source/perf/FramePerfLog.h"
#include "source/diag/Y2KDiagLog.h"
#include <juce_opengl/juce_opengl.h>
#include <atomic>
#include <unordered_map>

#include "source/ui/modules/MillenniumModuleIcons.inl"

#if JUCE_WINDOWS
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

// ============================================================
// GlSafeComponentImageCache —— y2k::ui::setGlSafeImageCache 的实现
//   （设计说明见 ModuleWorkspace.h 的声明处）
//   与 JUCE 自带 setBufferedToImage（StandardCachedComponentImage）的区别：
//     · 只在绘制目标是 OpenGL 合成时启用，其它目标直接 paintEntireComponent，
//       行为与未缓存完全一致；
//     · 缓存固定 SoftwareImageType：JUCE 的 GL 渲染器与软件渲染器共用同一套
//       EdgeTable 光栅化，画面一致；且不持有 GL 帧缓冲 —— 自带实现在 GL 下会用
//       OpenGLImageType，Editor 的 GL 上下文重建（换 peer 等）后析构会在新上下文
//       里误删同名对象；
//     · 设备像素缩放 / 尺寸变化时自动重建。
// ============================================================
namespace
{
    class GlSafeComponentImageCache final : public juce::CachedComponentImage
    {
    public:
        explicit GlSafeComponentImageCache (juce::Component& c) noexcept : owner (c) {}

        void paint (juce::Graphics& g) override
        {
            if (cachedDuringResize && ! PinkXP::isInteractiveWindowResizeActive())
                releaseResources();

            // JUCE restores the clip between paint() and each child. Keep an
            // outer mask around cached panels with child controls as well.
            // Flip Phone and Air Pop seal their child viewports in paintOverChildren.
            // Reapplying the outer mask to the cached surface fades its arcs.
            if (PinkXP::ModuleGeometry::needsUnderlay() && owner.getNumChildComponents() > 1
                && PinkXP::getCurrentSkin() != PinkXP::SkinId::flipPhone
                && PinkXP::getCurrentSkin() != PinkXP::SkinId::airPop)
                if (auto* panel = dynamic_cast<ModulePanel*> (&owner))
                    if (! panel->isPanelChromeHidden()
                        && ! (PinkXP::isChromaKeySkin() && PinkXP::shouldHideModuleChrome (*panel)))
                        PinkXP::ModuleGeometry::clipShell (g, panel->getLocalBounds());

            auto& ctx = g.getInternalContext();

            // 判断绘制目标本身是否 GL 合成（不能用"当前线程有无 GL 上下文"：
            //   GL 线程上的离屏软件绘制同样有 current context，见 PROJECT_OVERVIEW §6.5）
            const auto preferredType = ctx.getPreferredImageTypeForTemporaryImages();
            const bool isGlTarget = (dynamic_cast<const juce::OpenGLImageType*> (preferredType.get()) != nullptr);
            bool useSwResizeCache = false;
            if (! isGlTarget && PinkXP::isInteractiveWindowResizeActive())
            {
                if (const auto* ws = dynamic_cast<const ModuleWorkspace*> (owner.getParentComponent()))
                    useSwResizeCache = ws->isExplicitSwResizeActive();
            }
            if (! isGlTarget && ! useSwResizeCache)
            {
                owner.paintEntireComponent (g, false);
                return;
            }

            const float scale = ctx.getPhysicalPixelScaleFactor();
            const auto compBounds = owner.getLocalBounds();

            if (compBounds.isEmpty() || ! (scale > 0.0f))
                return;

            // 位图按"设备像素"取整（向上）：图像像素与屏幕像素 1:1。绘制时用
            //   scale(1/scale) + 低质量采样 —— JUCE renderImage 判定为纯平移后四舍五入
            //   到整像素直接贴图（见 RenderingHelpers::renderImage）。Windows 125% /
            //   150% 等小数缩放下也不会因 w/iw 的取整误差退化成插值采样而发虚；
            //   多出的不足 1px 由父组件按子组件边界裁掉。
            const juce::Rectangle<int> imageBounds (0, 0,
                                                    (int) std::ceil ((float) compBounds.getWidth()  * scale - 0.001f),
                                                    (int) std::ceil ((float) compBounds.getHeight() * scale - 0.001f));

            if (imageBounds.isEmpty())
                return;

            // 窗口边界实时拖拽缩放期：
            //   · GL 合成目标维持无条件直绘到 OpenGLContext GPU FBO，杜绝缩放期 draft 视觉滞留进持久纹理；
            //   · 显式软件缩放期仅对尺寸恒定的小型工具栏控件缓存临时位图，缩放结束自动清空释放。
            if (PinkXP::isInteractiveWindowResizeActive())
            {
                if (isGlTarget)
                {
                    validArea.clear();
                    owner.paintEntireComponent (g, false);
                    return;
                }

                if (hasResizeBounds && lastResizeBounds.getWidth() != compBounds.getWidth())
                    resizingControl = true;
                lastResizeBounds = compBounds;
                hasResizeBounds  = true;

                if (resizingControl || compBounds.getHeight() > 48 || compBounds.getWidth() > 260)
                {
                    validArea.clear();
                    owner.paintEntireComponent (g, false);
                    return;
                }
            }

            // 超过 200 万物理像素（如被拉大到接近/全屏 4K 的模块）时自动旁路整组件软件位图缓存并释放旧图：
            //   JUCE OpenGLTexture::loadImage 不支持局部 glTexSubImage2D，哪怕只脏一个小区域也会触发
            //   8~32 MB 整图 malloc + CPU Y-flip + glTexImage2D；直接绘制到 OpenGLContext 自带 GPU FBO
            //   （按脏区裁剪 + 模块自有静态层常驻显存）可彻底消除大面积上传卡顿。
            constexpr juce::int64 kMaxCachedPhysPixels = 2000000;
            if ((juce::int64) imageBounds.getWidth() * (juce::int64) imageBounds.getHeight() > kMaxCachedPhysPixels)
            {
                if (! image.isNull())
                    image = {};
                validArea.clear();
                owner.paintEntireComponent (g, false);
                return;
            }

            // 外观代次（主题 / 皮肤 / 配色 / 字体 / 语言）或透明/悬停显露态变化 → 整张缓存作废：
            //   缓存只按"自己失效的区域"重画，主题、字体、语言或悬停显露变化时必须清空 validArea，
            //   避免透明模式下模块标题/底衬或横幅译文停在旧状态。
            const auto appearance = PinkXP::getAppearanceGeneration();
            const auto fontGen    = PinkXP::getFontGeneration();
            const auto langGen    = y2k::i18n::getGeneration();
            const bool opaqueNow  = owner.isOpaque();
            const bool chromaNow  = PinkXP::isChromaRevealed (owner);
            if (appearance != cachedAppearance
                || fontGen != cachedFontGen
                || langGen != cachedLangGen
                || opaqueNow != cachedOpaque
                || chromaNow != cachedChromaRevealed)
            {
                cachedAppearance     = appearance;
                cachedFontGen        = fontGen;
                cachedLangGen        = langGen;
                cachedOpaque         = opaqueNow;
                cachedChromaRevealed = chromaNow;
                validArea.clear();
            }

            // 严格按精确 imageBounds 分配整张位图（禁用临时 getClippedImage / SubsectionPixelData）：
            //   JUCE OpenGL CachedImageList 严格按 ImagePixelData* 指针地址缓存 GL 纹理，
            //   保持固定 pixelData 指针可确保未脏帧 100% 命中显存纹理（0 malloc / 0 Y-flip / 0 上传）。
            if (image.isNull() || image.getBounds() != imageBounds || cachedScale != scale)
            {
                // 恒用清空的 ARGB：小数缩放下右 / 下边不足 1px 的余量保持透明，
                //   不会露出未初始化像素（RGB 位图不清空）
                image = juce::Image (juce::Image::ARGB,
                                     imageBounds.getWidth(), imageBounds.getHeight(),
                                     true, juce::SoftwareImageType());
                cachedScale = scale;
                validArea.clear();
            }

            if (! validArea.containsRectangle (compBounds))
            {
                juce::Graphics imG (image);
                auto& lg = imG.getInternalContext();
                lg.addTransform (juce::AffineTransform::scale (scale));

                for (auto& r : validArea)
                    lg.excludeClipRectangle (r);

                if (! opaqueNow)
                {
                    lg.setFill (juce::Colours::transparentBlack);
                    lg.fillRect (compBounds, true);
                    lg.setFill (juce::Colours::black);
                }

                owner.paintEntireComponent (imG, true);
                validArea = compBounds;
                if (PinkXP::isInteractiveWindowResizeActive())
                    cachedDuringResize = true;
            }

            if (std::abs (scale - 1.0f) < 1.0e-3f && owner.getAlpha() >= 0.999f)
            {
                g.setOpacity (1.0f);
                g.drawImageAt (image, 0, 0);
            }
            else
            {
                g.setColour (juce::Colours::black.withAlpha (owner.getAlpha()));
                g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);   // 父组件已 ScopedSaveState
                g.drawImageTransformed (image, juce::AffineTransform::scale (1.0f / scale), false);
            }
        }

        bool invalidateAll() override                                 { validArea.clear(); return true; }
        bool invalidate (const juce::Rectangle<int>& area) override   { validArea.subtract (area); return true; }
        void releaseResources() override
        {
            image = {};
            validArea.clear();
            lastResizeBounds   = {};
            hasResizeBounds    = false;
            resizingControl    = false;
            cachedDuringResize = false;
        }

    private:
        juce::Component& owner;
        juce::Image image;
        juce::RectangleList<int> validArea;
        juce::Rectangle<int> lastResizeBounds;
        bool hasResizeBounds    = false;
        bool resizingControl    = false;
        bool cachedDuringResize = false;
        float cachedScale = 0.0f;
        juce::uint32 cachedAppearance = 0;
        juce::uint32 cachedFontGen = 0;
        juce::uint32 cachedLangGen = 0;
        bool cachedOpaque = true;
        bool cachedChromaRevealed = true;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GlSafeComponentImageCache)
    };
}

void y2k::ui::setGlSafeImageCache (juce::Component& c, bool enabled)
{
    const bool has = dynamic_cast<GlSafeComponentImageCache*> (c.getCachedComponentImage()) != nullptr;

    if (enabled && ! has)
        c.setCachedComponentImage (new GlSafeComponentImageCache (c));
    else if (! enabled && has)
        c.setCachedComponentImage (nullptr);
}

namespace
{
    // 按 ModulePanel 实例管理背景模式（Normal / Green Screen / Transparent）与悬停显露订阅：
    //   · 独立存放于翻译单元内，不修改 ModuleWorkspace.h 类布局。
    //   · 透明模式未悬停时切换 setOpaque(false) 并跳过外壳/标题栏/按钮绘制，保持纯 alpha=0。
    void repaintPanelAndParentIfNonOpaque (ModulePanel& panel)
    {
        if (auto* cache = panel.getCachedComponentImage())
            cache->invalidateAll();
        panel.repaint();
        if (! panel.isOpaque())
            if (auto* parent = panel.getParentComponent())
                parent->repaint (panel.getBoundsInParent());
    }

    // 从任一 ModulePanel 查取父 workspace 的布局锁定态。
    //   · 未挂到 workspace 上时默认"未锁定"，不会误拦临时孤立面板。
    //   · dynamic_cast 开销可忽略（仅在 mouseMove/Down 上下文发生）。
    bool isPanelLayoutLocked (const juce::Component& panel) noexcept
    {
        if (auto* module = dynamic_cast<const ModulePanel*> (&panel))
        {
            if (module->isFloatingLayoutLocked())
                return true;
        }
        if (auto* ws = dynamic_cast<const ModuleWorkspace*> (panel.getParentComponent()))
            return ws->isLayoutLocked();
        return false;
    }

    // 实时硬件 Alt 键检测（纯只读查询，绝不篡改 JUCE ModifierKeys::currentModifiers）：
    //   · Windows 用 GetAsyncKeyState(VK_MENU)，无 Alt+Tab 粘滞问题，未聚焦时也准确；
    //   · macOS / Linux 用 JUCE realtime modifiers；
    //   · 支持单元测试通过 ModulePanel::setAltDragTestOverride 确定性覆盖。
    std::atomic<int>& altDragTestOverrideState() noexcept
    {
        static std::atomic<int> mode { 0 };
        return mode;
    }

    bool isAltKeyDownNow() noexcept
    {
        const int overrideMode = altDragTestOverrideState().load (std::memory_order_relaxed);
        if (overrideMode > 0)
            return true;
        if (overrideMode < 0)
            return false;

       #if JUCE_WINDOWS
        // 2ms 线程内记忆化：500~1000Hz 鼠标移动跨多层子组件 hitTest 遍历时共享单次 win32u 调用
        thread_local ULONGLONG sLastTickMs = 0;
        thread_local bool      sLastAlt    = false;
        const ULONGLONG nowMs = ::GetTickCount64();
        if (nowMs - sLastTickMs >= 2ull)
        {
            sLastTickMs = nowMs;
            sLastAlt    = (GetAsyncKeyState (VK_MENU) & 0x8000) != 0;
        }
        return sLastAlt;
       #else
        return juce::ModifierKeys::getCurrentModifiersRealtime().isAltDown();
       #endif
    }

    const char* moduleTypeToCStr (ModuleType t) noexcept
    {
        switch (t)
        {
            case ModuleType::loudness:         return "loudness";
            case ModuleType::oscilloscope:     return "oscilloscope";
            case ModuleType::spectrum:         return "spectrum";
            case ModuleType::phase:            return "phase";
            case ModuleType::dynamics:         return "dynamics";
            case ModuleType::lufsRealtime:     return "lufs_realtime";
            case ModuleType::truePeak:         return "true_peak";
            case ModuleType::oscilloscopeWave: return "oscilloscope_wave";
            case ModuleType::phaseCorrelation: return "phase_correlation";
            case ModuleType::phaseBalance:     return "phase_balance";
            case ModuleType::dynamicsMeters:   return "dynamics_meters";
            case ModuleType::dynamicsDr:       return "dynamics_dr";
            case ModuleType::dynamicsCrest:    return "dynamics_crest";
            case ModuleType::waveform:         return "waveform";
            case ModuleType::vuMeter:          return "vu_meter";
            case ModuleType::spectrogram:      return "spectrogram";
            case ModuleType::spectrogram3d:    return "spectrogram_3d";
            case ModuleType::stereoField:      return "stereo_field";
            case ModuleType::stereoMap:        return "stereo_map";
            case ModuleType::virtuPet:         return "virtupet";
            case ModuleType::milkdrop:         return "milkdrop";
            case ModuleType::tempoKey:         return "tempo_key";
            case ModuleType::recorder:         return "recorder";
            case ModuleType::systemMonitor:    return "system_monitor";
            case ModuleType::utility:          return "utility";
            case ModuleType::wovenScope:       return "woven_scope";
            case ModuleType::harmonicRoll:     return "harmonic_roll";
            case ModuleType::visualStage:      return "visual_stage";
            case ModuleType::winampPlayer:     return "winamp_player";
            case ModuleType::trackCard:        return "track_card";
            case ModuleType::liquidChrome:     return "liquid_chrome";
            case ModuleType::stereoSpeakers:   return "stereo_speakers";
            default:                           return "module";
        }
    }

    bool isRootComponentShowingCached (const juce::Component& comp) noexcept
    {
        if (! comp.isVisible())
            return false;

        // 沿父链找顶层组件并对其 isShowing()（含 Win32 ::IsIconic 系统调用）按 8ms 帧时间片记忆化，
        // 让 15+ 模块在 120Hz onFrame() 顶部调用 isVisuallyActiveInWorkspace() 时零内核调用。
        const juce::Component* root = &comp;
        while (const auto* p = root->getParentComponent())
        {
            if (! p->isVisible())
                return false;
            root = p;
        }

        struct PeerShowSlot
        {
            const juce::Component* root    = nullptr;
            juce::ComponentPeer*   peer    = nullptr;
            juce::uint32           bucket  = 0;
            bool                   showing = false;
        };
        thread_local PeerShowSlot sSlots[8];

        auto* peer = root->getPeer();
        if (peer == nullptr)
            return false;

        const juce::uint32 bucket = (juce::Time::getMillisecondCounter() >> 3) | 1u;
        const size_t idx = ((uintptr_t) root >> 6) & 7u;
        auto& slot = sSlots[idx];
        if (slot.root == root && slot.peer == peer && slot.bucket == bucket)
            return slot.showing;

        const bool showing = ! peer->isMinimised() && root->isShowing();
        slot.root    = root;
        slot.peer    = peer;
        slot.bucket  = bucket;
        slot.showing = showing;
        return showing;
    }

    std::atomic<int>& ctrlWheelTestOverrideState() noexcept
    {
        static std::atomic<int> mode { 0 };
        return mode;
    }

    bool isCtrlKeyDownNow() noexcept
    {
        const int overrideMode = ctrlWheelTestOverrideState().load (std::memory_order_relaxed);
        if (overrideMode > 0)
            return true;
        if (overrideMode < 0)
            return false;

       #if JUCE_WINDOWS
        return (GetAsyncKeyState (VK_CONTROL) & 0x8000) != 0;
       #else
        const auto m = juce::ModifierKeys::getCurrentModifiersRealtime();
        return m.isCtrlDown() || m.isCommandDown();
       #endif
    }

    // 像素风小齿轮：4 根交叉齿条 + 圆盘 + 中心孔，按按钮尺寸自适应
    void drawGearIcon (juce::Graphics& g, juce::Rectangle<float> r,
                       juce::Colour ink, juce::Colour hole)
    {
        const float cx = r.getCentreX(), cy = r.getCentreY();
        const float R  = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f;
        const float toothW = juce::jmax (1.6f, R * 0.42f);

        g.setColour (ink);
        for (int i = 0; i < 4; ++i)
        {
            juce::Path tooth;
            tooth.addRectangle (-toothW * 0.5f, -R, toothW, R * 2.0f);
            g.fillPath (tooth, juce::AffineTransform::rotation (juce::MathConstants<float>::pi * 0.25f * (float) i)
                                   .translated (cx, cy));
        }
        g.fillEllipse (cx - R * 0.74f, cy - R * 0.74f, R * 1.48f, R * 1.48f);

        g.setColour (hole);
        const float h = R * 0.36f;
        g.fillEllipse (cx - h, cy - h, h * 2.0f, h * 2.0f);
    }
}

// ==========================================================
// 设置面板的"点空白处自动收起"（支持窗口内弹出与独立桌面悬浮两种宿主）
//   · openDrawerPanels：当前打开着设置面板的模块（策略：同时只允许一个）
//   · 窗口内弹出 → 监听挂在 topLevel 上；独立桌面窗口 → 挂 Desktop 全局监听；
//   · 抽屉打开时才挂、全关时摘掉，平时零开销。
// ==========================================================
namespace
{
    juce::Array<ModulePanel*>& openDrawerPanels()
    {
        static juce::Array<ModulePanel*> list;
        return list;
    }

    juce::Array<juce::Component::SafePointer<juce::Component>>& drawerListenerHosts()
    {
        static juce::Array<juce::Component::SafePointer<juce::Component>> hosts;
        return hosts;
    }

    bool& drawerListenerOnDesktop()
    {
        static bool onDesktop = false;
        return onDesktop;
    }

    struct DrawerDismissListener : public juce::MouseListener
    {
        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* src = (e.originalComponent != nullptr) ? e.originalComponent : e.eventComponent;
            const auto pos = (src != nullptr) ? e.getEventRelativeTo (src).getPosition() : e.getPosition();
            ModulePanel::closeOpenControlDrawers (src, pos);
        }
    };

    DrawerDismissListener& drawerDismissListener()
    {
        static DrawerDismissListener listener;
        return listener;
    }

    void detachDrawerDismissListener()
    {
        if (drawerListenerOnDesktop())
        {
            juce::Desktop::getInstance().removeGlobalMouseListener (&drawerDismissListener());
            drawerListenerOnDesktop() = false;
        }
        auto& hosts = drawerListenerHosts();
        for (int i = hosts.size(); --i >= 0;)
        {
            if (auto* h = hosts.getReference (i).getComponent())
                h->removeMouseListener (&drawerDismissListener());
        }
        hosts.clear();
    }

    void syncDrawerDismissListeners()
    {
        bool needDesktop = false;
        juce::Array<juce::Component*> neededTops;

        auto& panels = openDrawerPanels();
        for (int i = panels.size(); --i >= 0;)
        {
            auto* p = panels.getUnchecked (i);
            if (p == nullptr || ! p->isControlPanelOpen())
            {
                panels.remove (i);
                continue;
            }
            if (auto* top = p->getTopLevelComponent())
                neededTops.addIfNotAlreadyThere (top);
            // Check if any open drawer is a desktop floating window (top-level peer distinct from owner's top-level)
            for (int k = 0; k < juce::Desktop::getInstance().getNumComponents(); ++k)
            {
                if (auto* dc = juce::Desktop::getInstance().getComponent (k))
                    if (p->isComponentInControlDrawer (dc))
                        needDesktop = true;
            }
        }

        if (needDesktop && ! drawerListenerOnDesktop())
        {
            juce::Desktop::getInstance().addGlobalMouseListener (&drawerDismissListener());
            drawerListenerOnDesktop() = true;
        }
        else if (! needDesktop && drawerListenerOnDesktop())
        {
            juce::Desktop::getInstance().removeGlobalMouseListener (&drawerDismissListener());
            drawerListenerOnDesktop() = false;
        }

        auto& hosts = drawerListenerHosts();
        for (int i = hosts.size(); --i >= 0;)
        {
            auto* comp = hosts.getReference (i).getComponent();
            if (comp == nullptr || ! neededTops.contains (comp))
            {
                if (comp != nullptr)
                    comp->removeMouseListener (&drawerDismissListener());
                hosts.remove (i);
            }
        }

        for (auto* top : neededTops)
        {
            bool already = false;
            for (const auto& h : hosts)
            {
                if (h.getComponent() == top)
                {
                    already = true;
                    break;
                }
            }
            if (! already)
            {
                top->addMouseListener (&drawerDismissListener(), true);
                hosts.add (juce::Component::SafePointer<juce::Component> (top));
            }
        }
    }

    void attachDrawerDismissListener (juce::Component* owner, bool desktopFloating)
    {
        if (desktopFloating && ! drawerListenerOnDesktop())
        {
            juce::Desktop::getInstance().addGlobalMouseListener (&drawerDismissListener());
            drawerListenerOnDesktop() = true;
        }

        if (auto* top = (owner != nullptr) ? owner->getTopLevelComponent() : nullptr)
        {
            auto& hosts = drawerListenerHosts();
            bool already = false;
            for (const auto& h : hosts)
            {
                if (h.getComponent() == top)
                {
                    already = true;
                    break;
                }
            }
            if (! already)
            {
                top->addMouseListener (&drawerDismissListener(), true);
                hosts.add (juce::Component::SafePointer<juce::Component> (top));
            }
        }
    }
}

// ==========================================================
// getModuleDisplayName —— 模块类型 -> 默认标题
// ==========================================================
juce::String getModuleDisplayName(ModuleType t)
{
    switch (t)
    {
        case ModuleType::loudness:          return "Loudness";
        case ModuleType::oscilloscope:      return "Oscilloscope";
        case ModuleType::spectrum:          return "Spectrum";
        case ModuleType::phase:             return "Phase";
        case ModuleType::dynamics:          return "Dynamics";

        case ModuleType::lufsRealtime:      return "LUFS Real-time";
        case ModuleType::truePeak:          return "True Peak";
        case ModuleType::oscilloscopeWave:  return "Oscilloscope Wave";
        case ModuleType::phaseCorrelation:  return "Phase Correlation";
        case ModuleType::phaseBalance:      return "Phase Balance";
        case ModuleType::dynamicsMeters:    return "Dynamics Meters";
        case ModuleType::dynamicsDr:        return "Dynamics DR";
        case ModuleType::dynamicsCrest:     return "Dynamics Crest";
        case ModuleType::waveform:          return "Waveform History";
        case ModuleType::vuMeter:           return "VU Meter";
        case ModuleType::spectrogram:       return "Spectrogram";
        case ModuleType::spectrogram3d:    return "Spectrogram 3D";
        case ModuleType::stereoField:       return "Stereo Field";
        case ModuleType::stereoMap:         return "Stereo Map";
        case ModuleType::virtuPet:        return "VirtuPet";
        case ModuleType::milkdrop:         return "Milkdrop";
        case ModuleType::tempoKey:         return "Tempo / Key";
        case ModuleType::recorder:          return "Recorder";
        case ModuleType::systemMonitor:     return "System Monitor";
        case ModuleType::utility:           return "Tools";
        case ModuleType::wovenScope:        return "Woven Scope";
        case ModuleType::harmonicRoll:      return "Transcriber";
        case ModuleType::visualStage:       return "Polar Radar";
        case ModuleType::winampPlayer:      return "Winamp Player";
        case ModuleType::trackCard:         return "Track Card";
        case ModuleType::liquidChrome:      return "Liquid Chrome";
        case ModuleType::stereoSpeakers:    return "Speakers";

        default:                            return "Module";

    }
}

// ==========================================================
// ModulePanel::AltDragShield —— 按住 Alt 拖动任意模块（等价于拖动标题栏）
//   · 不自绘、非不透明、不抢焦点、退出 Toybox（toy.optOut = true）；
//   · 未按 Alt 且不在 Alt 拖动中时 hitTest 恒返 false，对一切子组件与派生类零干扰；
//   · 按住 Alt 时位于模块常规子组件最顶层（但避让内嵌控制抽屉与模态弹窗），
//     直接调用基类 ModulePanel::mouseDrag / mouseUp，彻底避免触发按钮、滑块、
//     TextEditor、录音红点、子弹时间、3D 拖拽等内部控件副作用。
// ==========================================================
class ModulePanel::AltDragShield final : public juce::Component,
                                         public juce::ComponentListener
{
public:
    explicit AltDragShield (ModulePanel& ownerPanel) noexcept
        : panel_ (ownerPanel)
    {
        setOpaque (false);
        setWantsKeyboardFocus (false);
        setInterceptsMouseClicks (true, false);
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        getProperties().set ("toy.optOut", true);
    }

    void paint (juce::Graphics&) override {}

    bool hitTest (int x, int y) override
    {
        if (panel_.isAltMoveDragging())
            return getLocalBounds().contains (x, y) && ! panel_.isPanelChromeHidden() && ! panel_.isLayoutLockedInHost();
        if (! isAltKeyDownNow())
            return false;
        if (! getLocalBounds().contains (x, y))
            return false;
        if (panel_.isPanelChromeHidden())
            return false;
        if (panel_.isLayoutLockedInHost())
            return false;
        if (juce::Component::getCurrentlyModalComponent() != nullptr)
            return false;

        const auto drawerBounds = panel_.getControlDrawerBounds();
        if (! drawerBounds.isEmpty() && drawerBounds.contains (x, y))
            return false;

        return true;
    }

    void mouseEnter (const juce::MouseEvent&) override
    {
        panel_.clearTitleButtonHoverStates();
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }

    void mouseMove (const juce::MouseEvent&) override
    {
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto panelEvent = e.getEventRelativeTo (&panel_);
        if (e.mods.isPopupMenu())
        {
            if (panel_.onRightClick)
                panel_.onRightClick (panel_, panelEvent.getPosition());
            return;
        }
        if (! e.mods.isLeftButtonDown())
            return;
        if (! (e.mods.isAltDown() || isAltKeyDownNow()))
            return;

        panel_.beginAltMoveDrag (panelEvent);
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! panel_.isAltMoveDragging())
            return;

        // 直接调用基类 ModulePanel::mouseDrag，绕过派生类（如 VisualStage/WovenScope/Milkdrop）的交互分支
        panel_.ModulePanel::mouseDrag (e.getEventRelativeTo (&panel_));
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! panel_.isAltMoveDragging())
            return;

        panel_.ModulePanel::mouseUp (e.getEventRelativeTo (&panel_));
    }

    void componentMovedOrResized (juce::Component& comp, bool /*wasMoved*/, bool wasResized) override
    {
        if (&comp == &panel_ && wasResized)
            panel_.syncAltDragShieldOrderAndBounds();
    }

private:
    ModulePanel& panel_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AltDragShield)
};

void ModulePanel::setAltDragTestOverride (int mode) noexcept
{
    altDragTestOverrideState().store (mode, std::memory_order_relaxed);
}

void ModulePanel::setCtrlWheelTestOverride (int mode) noexcept
{
    ctrlWheelTestOverrideState().store (mode, std::memory_order_relaxed);
}

bool ModulePanel::isCtrlWheelModifierDown (juce::ModifierKeys mods) noexcept
{
    const int overrideMode = ctrlWheelTestOverrideState().load (std::memory_order_relaxed);
    if (overrideMode > 0)
        return true;
    if (overrideMode < 0)
        return false;
    return mods.isCtrlDown() || mods.isCommandDown() || isCtrlKeyDownNow();
}

// ==========================================================
// ModulePanel
// ==========================================================
struct ModulePanel::PanelChromaState
{
    PinkXP::Liquid::Panel glass;
    std::unique_ptr<PinkXP::Metal::Glint> glint;
    PinkXP::SkinId skin = PinkXP::getCurrentSkin();
    int  themeSubToken         = -1;
    int  revealSubToken        = -1;
    bool forcedNonOpaque       = false;
    bool lastTransparentHidden = false;

    juce::Image  liveDesktopTitleImg;
    juce::Image  liveDesktopBtnsImg;
    juce::uint32 liveSpriteAppGen  = 0;
    juce::uint32 liveSpriteFontGen = 0;
    juce::uint32 liveSpriteLangGen = 0;
    juce::uint32 liveSpriteFlags   = 0;
    int          liveSpriteBarH    = 0;
    int          liveSpriteBtnsW   = 0;
    int          liveSpriteBtnsH   = 0;
    juce::String liveSpriteTitle;

    void clearSprites() noexcept
    {
        liveDesktopTitleImg = {};
        liveDesktopBtnsImg  = {};
        liveSpriteBarH      = 0;
    }
};

void ModulePanel::clearLiveResizeSprites() noexcept
{
    if (chromaState_ != nullptr)
        chromaState_->clearSprites();
}

void ModulePanel::syncPanelBackdropState (bool forceRepaint)
{
    if (chromaState_ == nullptr)
        return;

    auto& st = *chromaState_;
    const bool transparentBackdrop = PinkXP::isTransparentBackdrop() && ! isBareMode();
    // Rounded panels expose the real parent or a stacked module at their corners,
    // even on an opaque desktop. JUCE must paint those pixels first.
    const bool wantTransparent = transparentBackdrop || (PinkXP::ModuleGeometry::needsUnderlay() && ! isPanelChromeHidden());
    bool changed = false;

    if (wantTransparent)
    {
        if (isOpaque())
        {
            st.forcedNonOpaque = true;
            setOpaque (false);
            changed = true;
        }
    }
    else if (st.forcedNonOpaque)
    {
        st.forcedNonOpaque = false;
        if (getModuleType() != ModuleType::virtuPet && ! usesCustomFramelessChrome())
        {
            setOpaque (true);
            changed = true;
        }
    }

    const bool hidden = transparentBackdrop && PinkXP::shouldHideModuleChrome (*this);
    if (hidden != st.lastTransparentHidden)
    {
        st.lastTransparentHidden = hidden;
        changed = true;
    }

    if (changed || forceRepaint)
        repaintPanelAndParentIfNonOpaque (*this);
}

ModulePanel::ModulePanel(ModuleType type)
    : titleText(getModuleDisplayName(type)),
      moduleType(type),
      chromaState_(std::make_unique<PanelChromaState>())
{
    setMouseCursor(juce::MouseCursor::NormalCursor);
    setWantsKeyboardFocus(false);
    // 让整个面板接收鼠标事件（包括内容区边缘），子组件也能正常接收
    setInterceptsMouseClicks(true, true);

    // 性能优化（阶段1）：
    //   面板的 paint() 在第一行就用 PinkXP::drawRaised 填满了整块 face 底色，
    //   即面板对外是完全不透明的。告知 JUCE setOpaque(true)，可以省掉父容器
    //   为我们这块区域再刷一层背景，减少一次全区 fillRect 开销。
    //   子组件（各模块内容）内部该怎么重绘不受影响。
    //
    //   【例外】某些模块（如 VirtuPetModule）在构造时会显式 setOpaque(false)
    //   覆盖这里的默认值，以获得"透背景叠加"的效果；那类模块必须用自己的
    //   repaintSelfAndParent 机制来避免拖影，属于 per-module 决策。
    setOpaque (true);

    // 绿幕 / 透明背景模式：每个模块是独立的悬停显示区域（见 PinkXP::isChromaRevealed）
    PinkXP::markChromaRegion (*this);

    {
        auto& st = *chromaState_;
        juce::Component::SafePointer<ModulePanel> safe (this);
        st.themeSubToken = PinkXP::subscribeThemeChanged ([safe]()
        {
            if (auto* self = safe.getComponent())
            {
                if (PinkXP::isSkinVariantChange())
                {
                    self->repaint();
                    return;
                }
                // 色环实时拖动期仅改色相、绝不切换背景模式；跳过强制清光每块面板的软件位图缓存，
                // 避免 60Hz 全模块 SoftwareImage 重绘与 GL 纹理上传风暴（松手终帧会完整刷新）。
                if (PinkXP::isThemeLivePreviewActive() && self->chromaState_ != nullptr
                    && self->chromaState_->skin == PinkXP::getCurrentSkin())
                {
                    self->repaint();
                    return;
                }
                if (self->chromaState_ == nullptr)
                    return;
                auto& state = *self->chromaState_;
                const auto skin = PinkXP::getCurrentSkin();
                if (! PinkXP::Metal::enabled()) state.glint.reset();
                if (! PinkXP::Liquid::enabled()) state.glass = {};
                if (state.skin != skin)
                {
                    state.skin = skin;
                    if (! self->isPanelChromeHidden())
                    {
                        self->resized();
                        if (auto* direct = dynamic_cast<GlDirectModuleBase*> (self))
                            direct->forceRebuildGlSnapshot();
                    }
                }
                self->syncPanelBackdropState (true);
            }
        });
        st.revealSubToken = PinkXP::subscribeChromaRevealChanged ([safe] (juce::Component* prev, juce::Component* next)
        {
            if (auto* self = safe.getComponent())
            {
                if (prev == self || next == self || (prev == nullptr && next == nullptr))
                    self->syncPanelBackdropState (true);
            }
        });
        syncPanelBackdropState (false);
    }

    // Alt + 左键抓取层：VirtuPet 自带全区域物理拎起拖动、Winamp 自管多面板分区域拖动，其余标准模块统一接入
    if (type != ModuleType::virtuPet && type != ModuleType::winampPlayer)
    {
        altDragShield_ = std::make_unique<AltDragShield> (*this);
        addAndMakeVisible (*altDragShield_);
        addComponentListener (altDragShield_.get());
        syncAltDragShieldOrderAndBounds();
    }

    // bug1：点击内部子组件也要置顶（见头文件 ChildClickToFront 说明）
    addMouseListener (&childClickToFront, /*wantsEventsForAllNestedChildComponents=*/ true);
}

ModulePanel::~ModulePanel()
{
    // Clear user/workspace callbacks before tearing down drawer/children so no mid-drag or
    // mid-edit callback can touch an already-destroyed derived module subclass.
    onWillChangeParamByUser = nullptr;
    onParamChangedByUser    = nullptr;
    onParamGestureEnded     = nullptr;

    if (altDragShield_ != nullptr)
    {
        removeComponentListener (altDragShield_.get());
        removeChildComponent (altDragShield_.get());
        altDragShield_.reset();
    }

    if (chromaState_ != nullptr)
    {
        if (chromaState_->themeSubToken >= 0)
            PinkXP::unsubscribeThemeChanged (chromaState_->themeSubToken);
        if (chromaState_->revealSubToken > 0)
            PinkXP::unsubscribeChromaRevealChanged (chromaState_->revealSubToken);
        chromaState_.reset();
    }

    // 监听器是本对象的成员，先摘掉再析构，避免监听列表持有悬空指针
    removeMouseListener (&childClickToFront);

    // 析构前安全关闭并拆除外部设置面板（不回调已析构派生类的 commit/getParamValue）
    controlPanelOpen_ = false;
    if (controlDrawer_ != nullptr)
    {
        controlDrawer_->prepareForOwnerDestruction();
        if (auto* p = controlDrawer_->getParentComponent())
            p->removeChildComponent (controlDrawer_.get());
        controlDrawer_.reset();
    }

    openDrawerPanels().removeAllInstancesOf (this);
    if (openDrawerPanels().isEmpty())
        detachDrawerDismissListener();
    else
        syncDrawerDismissListeners();
}

namespace
{
    // The room overlay and its HUD forward these gestures to the pet. Keep
    // raising the host panel on press, but don't dispatch the gesture twice.
    bool isPetRoomInput (const juce::MouseEvent& e)
    {
       #if defined(Y2K_PETJAM_INTEGRATED)
        return e.originalComponent != nullptr
            && (bool) e.originalComponent->getProperties().getWithDefault ("petjam.roomInput", false);
       #else
        juce::ignoreUnused (e);
        return false;
       #endif
    }
}

void ModulePanel::ChildClickToFront::mouseDown (const juce::MouseEvent& e)
{
    auto* origin = e.originalComponent;

    // 落在面板自己或 AltDragShield 上的按下已有专门置顶逻辑，这里不重复执行
    if (origin == nullptr || origin == &panel || origin == panel.altDragShield_.get() || ! panel.isParentOf (origin))
        return;

    // 纯仪表隐藏态或独立浮动窗口下右键模块内部任意子组件（如计算器按键、MilkDrop GLView）
    // → 统一透传给 panel.onRightClick（保留 Winamp / VirtuPet 自定义无框模块的专属右键菜单，不干扰 TextEditor）
    if (e.mods.isPopupMenu() && ! isPetRoomInput (e)
        && (panel.isMeterOnlyMode() || panel.isFloating()
            || (PinkXP::isInteractiveOverlay (PinkXP::getBackdropMode())
                && panel.hostWorkspace_ != nullptr && panel.hostWorkspace_->onRestoreInterface
                && ! panel.isComponentInControlDrawer (origin)))
        && ! panel.usesCustomFramelessChrome()
        && panel.onRightClick)
    {
        if (dynamic_cast<juce::TextEditor*> (origin) == nullptr
            && origin->findParentComponentOfClass<juce::TextEditor>() == nullptr)
        {
            const auto panelPos = panel.getLocalPoint (origin, e.getPosition());
            panel.onRightClick (panel, panelPos);
            return;
        }
    }

    panel.bringToFrontFromChildClick();
}

void ModulePanel::ChildClickToFront::mouseDoubleClick (const juce::MouseEvent& e)
{
    auto* origin = e.originalComponent;
    if (origin == nullptr || origin == &panel || origin == panel.altDragShield_.get() || ! panel.isParentOf (origin))
        return;
    if (panel.isComponentInControlDrawer (origin) || isPetRoomInput (e))
        return;

    // 跳过标准交互子控件（按钮 / 滑块 / 文本框 / 下拉框 / 滚动条 / 列表），
    // 防止快速连点计算器按键、录制保存按钮或输入文本时误弹出设置抽屉
    for (const juce::Component* c = origin; c != nullptr && c != &panel; c = c->getParentComponent())
    {
        if (dynamic_cast<const juce::Button*> (c)     != nullptr
            || dynamic_cast<const juce::Slider*> (c)     != nullptr
            || dynamic_cast<const juce::TextEditor*> (c) != nullptr
            || dynamic_cast<const juce::ComboBox*> (c)   != nullptr
            || dynamic_cast<const juce::ScrollBar*> (c)  != nullptr
            || dynamic_cast<const juce::ListBox*> (c)    != nullptr)
        {
            return;
        }
    }

    panel.mouseDoubleClick (e.getEventRelativeTo (&panel));
}

void ModulePanel::ChildClickToFront::mouseWheelMove (const juce::MouseEvent& e,
                                                     const juce::MouseWheelDetails& wheel)
{
    if (isPetRoomInput (e))
        return;
    panel.tryHandleCtrlWheelEvent (e, wheel, /*fromChildListener=*/ true);
}

bool ModulePanel::tryHandleCtrlWheelEvent (const juce::MouseEvent& e,
                                           const juce::MouseWheelDetails& wheel,
                                           bool fromChildListener)
{
    if (! isCtrlWheelModifierDown (e.mods))
        return false;

    auto* origin = e.originalComponent;
    if (fromChildListener)
    {
        if (directWheelHandledPendingListener_
            && e.eventTime == lastHandledDirectWheelTime_
            && origin == lastHandledDirectWheelOrigin_)
        {
            directWheelHandledPendingListener_ = false;
            return true;
        }
        directWheelHandledPendingListener_ = false;

        // 落在面板自己身上的事件应由 mouseWheelMove 自己处理（避免覆写了 mouseWheelMove 的子类被重复触发）
        if (origin == nullptr || origin == this || ! isParentOf (origin))
            return false;
    }

    // 避让已打开的内嵌设置抽屉与模态弹窗，避免滚动抽屉参数时误缩放模块
    if (controlDrawer_ != nullptr
        && origin != nullptr
        && (origin == controlDrawer_.get() || controlDrawer_->isParentOf (origin)))
        return false;

    if (juce::Component::getCurrentlyModalComponent() != nullptr)
        return false;

    if (! fromChildListener)
    {
        directWheelHandledPendingListener_ = true;
        lastHandledDirectWheelTime_        = e.eventTime;
        lastHandledDirectWheelOrigin_      = origin;
    }

    const auto panelEvent = (origin == this) ? e : e.getEventRelativeTo (this);
    return handleCtrlWheelResize (panelEvent, wheel);
}

void ModulePanel::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (tryHandleCtrlWheelEvent (e, wheel, /*fromChildListener=*/ false))
        return;

    juce::Component::mouseWheelMove (e, wheel);
}

bool ModulePanel::handleCtrlWheelResize (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (bareMode_ || usesCustomFramelessChrome())
        return false;

    if (meterOnlyMode_ || isLayoutLockedInHost())
        return true; // 纯仪表隐藏态/布局锁定时吞掉 Ctrl+滚轮，禁止缩放且不误触底层滚轮

    const float deltaY = wheel.deltaY;
    if (std::abs (deltaY) < 1.0e-5f)
        return true;

    const juce::uint32 nowMs = juce::Time::getMillisecondCounter();

    auto computeScaledDims = [&] (int oldW, int oldH, int maxW, int maxH, int gridSnap,
                                  int& outW, int& outH)
    {
        const double factor = wheel.isSmooth
            ? std::exp (juce::jlimit (-0.35, 0.35, (double) deltaY * 0.45))
            : (deltaY > 0.0f ? 1.08 : (1.0 / 1.08));

        double nextW = wheelResizeExactW_ * factor;
        double nextH = wheelResizeExactH_ * factor;

        // 优先保持原宽高比做统一夹持，触达最小或最大边界时不把模块压扁变形
        const double minScaleNeeded = juce::jmax ((double) minW / juce::jmax (1.0, nextW),
                                                  (double) minH / juce::jmax (1.0, nextH));
        const double maxScaleAllowed = juce::jmin ((double) maxW / juce::jmax (1.0, nextW),
                                                   (double) maxH / juce::jmax (1.0, nextH));

        if (minScaleNeeded <= maxScaleAllowed + 1.0e-6)
        {
            if (minScaleNeeded > 1.0)
            {
                nextW *= minScaleNeeded;
                nextH *= minScaleNeeded;
            }
            else if (maxScaleAllowed < 1.0)
            {
                nextW *= maxScaleAllowed;
                nextH *= maxScaleAllowed;
            }
        }
        else
        {
            nextW = juce::jlimit ((double) minW, (double) maxW, nextW);
            nextH = juce::jlimit ((double) minH, (double) maxH, nextH);
        }

        auto quantize = [&] (double w, double h, int& qw, int& qh)
        {
            if (gridSnap > 1)
            {
                qw = juce::jlimit (minW, maxW, juce::roundToInt (w / (double) gridSnap) * gridSnap);
                qh = juce::jlimit (minH, maxH, juce::roundToInt (h / (double) gridSnap) * gridSnap);
            }
            else
            {
                qw = juce::jlimit (minW, maxW, juce::roundToInt (w));
                qh = juce::jlimit (minH, maxH, juce::roundToInt (h));
            }
        };

        quantize (nextW, nextH, outW, outH);

        // 非平滑滚轮每格确保至少变化一个步进，避免小尺寸模块按格滚动时卡在原地
        if (! wheel.isSmooth && outW == oldW && outH == oldH)
        {
            const int stepPx = juce::jmax (1, gridSnap);
            if (deltaY > 0.0f && (oldW < maxW || oldH < maxH))
            {
                const double bump = (oldW >= oldH)
                    ? ((double) (oldW + stepPx) / (double) juce::jmax (1, oldW))
                    : ((double) (oldH + stepPx) / (double) juce::jmax (1, oldH));
                nextW = wheelResizeExactW_ * bump;
                nextH = wheelResizeExactH_ * bump;
                const double cap = juce::jmin ((double) maxW / juce::jmax (1.0, nextW),
                                               (double) maxH / juce::jmax (1.0, nextH));
                if (cap < 1.0) { nextW *= cap; nextH *= cap; }
                quantize (nextW, nextH, outW, outH);
            }
            else if (deltaY < 0.0f && (oldW > minW || oldH > minH))
            {
                const double shrink = (oldW >= oldH)
                    ? ((double) juce::jmax (minW, oldW - stepPx) / (double) juce::jmax (1, oldW))
                    : ((double) juce::jmax (minH, oldH - stepPx) / (double) juce::jmax (1, oldH));
                nextW = wheelResizeExactW_ * shrink;
                nextH = wheelResizeExactH_ * shrink;
                const double floorF = juce::jmax ((double) minW / juce::jmax (1.0, nextW),
                                                  (double) minH / juce::jmax (1.0, nextH));
                if (floorF > 1.0) { nextW *= floorF; nextH *= floorF; }
                quantize (nextW, nextH, outW, outH);
            }
        }

        wheelResizeExactW_ = nextW;
        wheelResizeExactH_ = nextH;
        wheelResizeLastMs_ = nowMs;
    };

    // 1) 独立浮动窗口态：缩放顶层 FloatingModuleWindow
    if (isFloating_)
    {
        auto* topLevel = getTopLevelComponent();
        if (topLevel == nullptr)
            return false;

        if ((bool) topLevel->getProperties().getWithDefault ("y2k.pseudoFullScreen", false))
            return true;
        if (auto* rw = dynamic_cast<juce::ResizableWindow*> (topLevel))
            if (rw->isFullScreen())
                return true;

        const auto oldWin = topLevel->getBounds();
        if (oldWin.isEmpty())
            return true;

        if ((nowMs - wheelResizeLastMs_) > 1200u || oldWin != wheelResizeExpectedBounds_)
        {
            wheelResizeExactW_ = (double) oldWin.getWidth();
            wheelResizeExactH_ = (double) oldWin.getHeight();
        }

        const auto* disp = juce::Desktop::getInstance().getDisplays().getDisplayForComponent (topLevel);
        const juce::Rectangle<int> limArea = (disp != nullptr && ! disp->userArea.isEmpty())
                                                 ? disp->userArea
                                                 : juce::Rectangle<int> (0, 0, 3840, 2160);
        const int maxW = juce::jmax (oldWin.getWidth(),  juce::jmax (minW, limArea.getWidth()));
        const int maxH = juce::jmax (oldWin.getHeight(), juce::jmax (minH, limArea.getHeight()));

        int newW = oldWin.getWidth();
        int newH = oldWin.getHeight();
        computeScaledDims (oldWin.getWidth(), oldWin.getHeight(), maxW, maxH, 1, newW, newH);

        // 独立浮窗保持左上角原点不动（只改尺寸），规避 Windows DWM + 异步 GL 浮窗同时移动原点带来的帧跳抖动
        const juce::Rectangle<int> newWin (oldWin.getX(), oldWin.getY(), newW, newH);
        if (newWin != oldWin)
        {
            topLevel->setBounds (newWin);
            wheelResizeExpectedBounds_ = topLevel->getBounds();
        }
        return true;
    }

    // 2) 嵌入工作区态：围绕光标等比缩放 + 8px 网格对齐 + 严格裁剪在画布内（不越过底部工具栏）
    auto* parent = getParentComponent();
    if (parent == nullptr)
        return false;

    juce::Rectangle<int> canvas = parent->getLocalBounds();
    if (hostWorkspace_ != nullptr && hostWorkspace_ == parent)
        canvas = hostWorkspace_->getCanvasArea();
    else if (auto* ws = dynamic_cast<ModuleWorkspace*> (parent))
        canvas = ws->getCanvasArea();
    if (canvas.isEmpty())
        return true;

    const auto oldBounds = getBounds();
    if (oldBounds.isEmpty())
        return true;

    if ((nowMs - wheelResizeLastMs_) > 1200u || oldBounds != wheelResizeExpectedBounds_)
    {
        wheelResizeExactW_ = (double) oldBounds.getWidth();
        wheelResizeExactH_ = (double) oldBounds.getHeight();
    }

    const int maxW = juce::jmax (minW, canvas.getWidth());
    const int maxH = juce::jmax (minH, canvas.getHeight());
    constexpr int kGrid = ModuleWorkspace::getGridSize();

    int newW = oldBounds.getWidth();
    int newH = oldBounds.getHeight();
    computeScaledDims (oldBounds.getWidth(), oldBounds.getHeight(), maxW, maxH, kGrid, newW, newH);

    const double fx = juce::jlimit (0.0, 1.0, (double) e.x / (double) juce::jmax (1, oldBounds.getWidth()));
    const double fy = juce::jlimit (0.0, 1.0, (double) e.y / (double) juce::jmax (1, oldBounds.getHeight()));
    int nx = oldBounds.getX() + (int) std::lround ((double) (oldBounds.getWidth()  - newW) * fx);
    int ny = oldBounds.getY() + (int) std::lround ((double) (oldBounds.getHeight() - newH) * fy);
    nx = juce::roundToInt ((double) nx / (double) kGrid) * kGrid;
    ny = juce::roundToInt ((double) ny / (double) kGrid) * kGrid;
    nx = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - newW), nx);
    ny = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - newH), ny);

    const juce::Rectangle<int> newBounds (nx, ny, newW, newH);
    if (newBounds != oldBounds)
    {
        setBounds (newBounds);
        parent->repaint (oldBounds.getUnion (getBounds()));
        wheelResizeExpectedBounds_ = getBounds();
        if (onBoundsWheelResized)
            onBoundsWheelResized (*this);
    }
    return true;
}

void ModulePanel::bringToFrontFromChildClick()
{
    if (! isVisible())
        return;

    if (! isFloating_ && hostWorkspace_ != nullptr)
    {
        if (hostWorkspace_->isModuleTopmostAmongModules (*this))
        {
            hostWorkspace_->clearOtherFocusVisuals (*this);
            return;
        }
    }

    // 不抢键盘焦点：内部控件（便签 TextEditor / 计算器按钮）需要保留自己的焦点
    toFront (false);

    if (onBroughtToFront)
        onBroughtToFront (*this);
}

bool ModulePanel::isVisuallyActiveInWorkspace() const noexcept
{
    if (! isVisible() || getWidth() <= 0 || getHeight() <= 0)
        return false;

    if (const auto* p = getParentComponent())
    {
        if (! p->isVisible())
            return false;
        const auto parentArea = p->getLocalBounds();
        if (! getBounds().intersects (parentArea))
            return false;
        if (! isFloating_ && hostWorkspace_ == p && hostWorkspace_->hasOpaqueMaximizedModuleCovering (*this))
            return false;
    }

    return isRootComponentShowingCached (*this);
}

void ModulePanel::setTitleText(const juce::String& s)
{
    titleText = s;
    const auto tb = getTitleBarBounds();
    if (! tb.isEmpty())
        repaint (tb);
}

juce::Rectangle<int> ModulePanel::getTitleBarBounds() const
{
    if (isPanelChromeHidden()) return {};
    return PinkXP::ModuleGeometry::title (getLocalBounds());
}

juce::Rectangle<int> ModulePanel::getCloseButtonBounds() const
{
    auto tb = getTitleBarBounds();
    if (tb.isEmpty())
        return {};
    const int s = PinkXP::ui(closeButtonSize);
    const int y = tb.getY() + (tb.getHeight() - s) / 2;
    return juce::Rectangle<int>(tb.getRight() - 4 - s, y, s, s);
}

juce::Rectangle<int> ModulePanel::getPopOutButtonBounds() const
{
    auto cb = getCloseButtonBounds();
    if (cb.isEmpty())
        return {};
    constexpr int gap = 2;
    const int s = PinkXP::ui(popOutButtonSize);
    return juce::Rectangle<int>(cb.getX() - gap - s,
                                 cb.getY(), s, s);
}

// 控制面板（齿轮）按钮：紧挨在弹出按钮左侧；弹出按钮不显示时紧挨关闭按钮
juce::Rectangle<int> ModulePanel::getControlButtonBounds() const
{
    const auto anchor = (popOutEnabled_ || isFloating_) ? getPopOutButtonBounds()
                                                        : getCloseButtonBounds();
    if (anchor.isEmpty())
        return {};
    constexpr int gap = 2;
    const int s = PinkXP::ui(popOutButtonSize);
    return juce::Rectangle<int>(anchor.getX() - gap - s, anchor.getY(), s, s);
}

// ----------------------------------------------------------
// 控制面板（v3.5）：外部智能弹出式设置面板（工作区外部 → 桌面悬浮 → 全屏角落兜底）
// ----------------------------------------------------------
void ModulePanel::setControlPanelEnabled (bool enabled) noexcept
{
    controlPanelEnabled_ = enabled;
}

bool ModulePanel::isComponentInControlDrawer (const juce::Component* c) const noexcept
{
    return controlDrawer_ != nullptr && c != nullptr
        && (c == controlDrawer_.get() || controlDrawer_->isParentOf (c));
}

juce::Rectangle<int> ModulePanel::getControlDrawerBounds() const
{
    if (controlDrawer_ == nullptr || ! controlPanelOpen_ || controlDrawer_->isDesktopFloating())
        return {};

    auto* p = controlDrawer_->getParentComponent();
    if (p == nullptr)
        return {};
    if (p == this)
        return controlDrawer_->getBounds().getIntersection (getLocalBounds());

    // 若宿主在工作区（位于模块外部），转回本模块本地坐标后取交集（正常外部展开时交集为空）
    const auto tl = getLocalPoint (p, controlDrawer_->getPosition());
    const juce::Rectangle<int> inLocal (tl.x, tl.y, controlDrawer_->getWidth(), controlDrawer_->getHeight());
    return inLocal.getIntersection (getLocalBounds());
}

juce::Rectangle<int> ModulePanel::getOpenInWindowDrawerBoundsIn (const juce::Component& target)
{
    for (auto* panel : openDrawerPanels())
    {
        if (panel == nullptr || ! panel->isControlPanelOpen() || panel->controlDrawer_ == nullptr)
            continue;
        auto* drawer = panel->controlDrawer_.get();
        if (drawer->isDesktopFloating() || ! drawer->isVisible())
            continue;
        if (drawer->getTopLevelComponent() != target.getTopLevelComponent())
            continue;
        const auto tl = target.getLocalPoint (drawer, juce::Point<int> (0, 0));
        return { tl.x, tl.y, drawer->getWidth(), drawer->getHeight() };
    }
    return {};
}

void ModulePanel::relayoutOpenControlDrawers()
{
    const juce::Array<ModulePanel*> snapshot (openDrawerPanels());
    for (auto* p : snapshot)
    {
        if (p != nullptr && p->isControlPanelOpen())
            p->layoutControlDrawer();
    }
}

ModulePanel::ControlDrawerPlacement ModulePanel::computeControlDrawerPlacement (
    bool isFloating,
    juce::Rectangle<int> ownerInWorkspace,
    juce::Rectangle<int> workspaceCanvas,
    const std::vector<juce::Rectangle<int>>& otherModulesInWorkspace,
    juce::Rectangle<int> ownerOnScreen,
    juce::Rectangle<int> screenWorkArea,
    juce::Rectangle<int> ownerContentLocal,
    int prefW, int minW, int maxW, int gap, int minH,
    const std::function<int(int)>& heightForWidth)
{
    minW  = juce::jmax (80, minW);
    prefW = juce::jmax (minW, prefW);
    maxW  = juce::jmax (prefW, maxW);
    minH  = juce::jmax (40, minH);

    struct Candidate
    {
        bool                 valid = false;
        juce::Rectangle<int> rect;
        float                fitRatio = 0.0f;
        float                score    = -1.0e9f;
    };

    auto evalExternal = [&] (juce::Rectangle<int> target,
                             juce::Rectangle<int> container,
                             const std::vector<juce::Rectangle<int>>& obstacles) -> Candidate
    {
        Candidate best;
        if (container.isEmpty() || target.isEmpty())
            return best;

        auto pickSideSize = [&] (int availW, int availH) -> std::pair<int, int>
        {
            int w = juce::jmin (prefW, availW);
            int wantH = juce::jmax (minH, heightForWidth (w));

            // 高度不足且侧边仍有水平余量时，适度拉宽到 maxW 以减少多选项换行次数
            if (wantH > availH && availW > w && maxW > w)
            {
                const int wideW = juce::jmin (maxW, availW);
                const int wideH = juce::jmax (minH, heightForWidth (wideW));
                if (wideH < wantH)
                {
                    const int midW = w + (wideW - w) / 2;
                    const int midH = juce::jmax (minH, heightForWidth (midW));
                    if (midH <= wideH || midH <= availH)
                    {
                        w = midW;
                        wantH = midH;
                    }
                    else
                    {
                        w = wideW;
                        wantH = wideH;
                    }
                }
            }
            return { w, wantH };
        };

        auto scoreCand = [&] (juce::Rectangle<int> r, int wantH, float sideBonus)
        {
            if (r.getWidth() < minW || r.getHeight() < minH)
                return;
            // 硬约束：绝不越出容器边界，且绝不与所属模块自身重叠
            if (! container.contains (r) || r.intersects (target))
                return;

            const float fit = juce::jlimit (0.0f, 1.0f, (float) r.getHeight() / (float) juce::jmax (1, wantH));
            const float wBonus = (r.getWidth() >= prefW)
                                     ? 0.50f
                                     : 0.50f * (float) r.getWidth() / (float) juce::jmax (1, prefW);

            const float area = (float) juce::jmax (1, r.getWidth() * r.getHeight());
            float overlapArea = 0.0f;
            for (const auto& ob : obstacles)
            {
                const auto inter = r.getIntersection (ob);
                if (! inter.isEmpty())
                    overlapArea += (float) (inter.getWidth() * inter.getHeight());
            }
            const float overlapRatio = juce::jlimit (0.0f, 1.0f, overlapArea / area);

            const float sc = fit * 2.2f + (1.0f - overlapRatio) * 1.4f + wBonus + sideBonus;
            if (! best.valid || sc > best.score)
            {
                best.valid    = true;
                best.rect     = r;
                best.fitRatio = fit;
                best.score    = sc;
            }
        };

        // 1) 右侧（紧挨齿轮按钮，首选）
        {
            const int x = target.getRight() + gap;
            const int availW = container.getRight() - x;
            const int availH = container.getHeight();
            if (x >= container.getX() && availW >= minW && availH >= minH)
            {
                const auto [w, wantH] = pickSideSize (availW, availH);
                const int h = juce::jmin (wantH, availH);
                const int y = juce::jlimit (container.getY(),
                                            juce::jmax (container.getY(), container.getBottom() - h),
                                            target.getY());
                scoreCand ({ x, y, w, h }, wantH, 0.10f);
            }
        }

        // 2) 左侧
        {
            const int availW = target.getX() - gap - container.getX();
            const int availH = container.getHeight();
            if (availW >= minW && availH >= minH)
            {
                const auto [w, wantH] = pickSideSize (availW, availH);
                const int h = juce::jmin (wantH, availH);
                const int x = target.getX() - gap - w;
                const int y = juce::jlimit (container.getY(),
                                            juce::jmax (container.getY(), container.getBottom() - h),
                                            target.getY());
                scoreCand ({ x, y, w, h }, wantH, 0.07f);
            }
        }

        // 3) 下方（右缘对齐齿轮按钮所在侧）
        {
            const int y = target.getBottom() + gap;
            const int availH = container.getBottom() - y;
            const int availW = container.getWidth();
            if (y >= container.getY() && availH >= minH && availW >= minW)
            {
                const int w = juce::jlimit (minW, juce::jmin (maxW, availW), juce::jmax (prefW, target.getWidth()));
                const int wantH = juce::jmax (minH, heightForWidth (w));
                const int h = juce::jmin (wantH, availH);
                const int x = juce::jlimit (container.getX(),
                                            juce::jmax (container.getX(), container.getRight() - w),
                                            target.getRight() - w);
                scoreCand ({ x, y, w, h }, wantH, 0.04f);
            }
        }

        // 4) 上方
        {
            const int availH = target.getY() - gap - container.getY();
            const int availW = container.getWidth();
            if (availH >= minH && availW >= minW)
            {
                const int w = juce::jlimit (minW, juce::jmin (maxW, availW), juce::jmax (prefW, target.getWidth()));
                const int wantH = juce::jmax (minH, heightForWidth (w));
                const int h = juce::jmin (wantH, availH);
                const int y = target.getY() - gap - h;
                const int x = juce::jlimit (container.getX(),
                                            juce::jmax (container.getX(), container.getRight() - w),
                                            target.getRight() - w);
                scoreCand ({ x, y, w, h }, wantH, 0.00f);
            }
        }

        return best;
    };

    const std::vector<juce::Rectangle<int>> noObstacles;

    // Tier 1：嵌入态先在工作区外部空余区域择优
    if (! isFloating && ! workspaceCanvas.isEmpty() && ! ownerInWorkspace.isEmpty())
    {
        const auto wsCand = evalExternal (ownerInWorkspace, workspaceCanvas, otherModulesInWorkspace);

        // 若工作区里被压扁（例如超扁条状窗口导致可见高度 < 65%），检查桌面外部是否有显著更舒展的空间
        if (wsCand.valid)
        {
            if (wsCand.fitRatio < 0.65f && ! screenWorkArea.isEmpty() && ! ownerOnScreen.isEmpty())
            {
                const auto deskCand = evalExternal (ownerOnScreen, screenWorkArea, noObstacles);
                if (deskCand.valid && deskCand.fitRatio >= wsCand.fitRatio + 0.25f)
                    return { ControlDrawerPlacement::Host::desktop, deskCand.rect };
            }
            return { ControlDrawerPlacement::Host::workspace, wsCand.rect };
        }
    }

    // Tier 2：浮动模块 / 最大化模块 / 工作区放不下 → 提升到桌面工作区外侧
    if (! screenWorkArea.isEmpty() && ! ownerOnScreen.isEmpty())
    {
        const auto deskCand = evalExternal (ownerOnScreen, screenWorkArea, noObstacles);
        if (deskCand.valid)
            return { ControlDrawerPlacement::Host::desktop, deskCand.rect };
    }

    // Tier 3：极端全屏铺满显示器（四周物理上无任何外部空间）→ 紧凑右上角卡片，尽量保留左侧画面
    if (ownerContentLocal.getWidth() < 24 || ownerContentLocal.getHeight() < 24)
        return { ControlDrawerPlacement::Host::insideOwner, {} };

    const int margin = juce::jmin (4, juce::jmin (ownerContentLocal.getWidth(), ownerContentLocal.getHeight()) / 8);
    const int availW = juce::jmax (1, ownerContentLocal.getWidth()  - margin * 2);
    const int availH = juce::jmax (1, ownerContentLocal.getHeight() - margin * 2);

    int targetW = prefW;
    if (availW < prefW * 2)
    {
        const int compactW = juce::jmax (juce::jmin (minW, availW),
                                         (int) ((float) ownerContentLocal.getWidth() * 0.62f));
        targetW = juce::jmin (prefW, compactW);
    }
    const int w = juce::jlimit (juce::jmin (availW, 80), availW, targetW);
    const int wantH = heightForWidth (w);
    const int maxH  = juce::jmin (availH, juce::jmax (juce::jmin (availH, minH),
                                                      (int) ((float) availH * 0.88f)));
    const int h     = juce::jmin (wantH, maxH);
    const int x     = juce::jlimit (ownerContentLocal.getX(),
                                    juce::jmax (ownerContentLocal.getX(), ownerContentLocal.getRight() - w),
                                    ownerContentLocal.getRight() - margin - w);
    const int y     = juce::jlimit (ownerContentLocal.getY(),
                                    juce::jmax (ownerContentLocal.getY(), ownerContentLocal.getBottom() - h),
                                    ownerContentLocal.getY() + margin);
    return { ControlDrawerPlacement::Host::insideOwner,
             juce::Rectangle<int> (x, y, w, h).getIntersection (ownerContentLocal) };
}

void ModulePanel::layoutControlDrawer()
{
    if (controlDrawer_ == nullptr || ! controlPanelOpen_)
        return;

    auto* ws = dynamic_cast<ModuleWorkspace*> (getParentComponent());
    auto* top = getTopLevelComponent();
    const bool hasRealPeer = (top != nullptr && top->getPeer() != nullptr);
    auto ownerScreen = hasRealPeer ? getScreenBounds() : juce::Rectangle<int>();
    y2k::ui::popup_guard::ResolvedSingleMonitor targetMon;
    juce::Rectangle<int> screenWorkArea;
    if (hasRealPeer && ! ownerScreen.isEmpty())
    {
        // Placement, tab resizing and the final native peer must agree on
        // one display, including when the workspace straddles the seam.
        targetMon = y2k::ui::popup_guard::resolveAnchor (this, ownerScreen);
        const auto* rw = dynamic_cast<juce::ResizableWindow*> (top);
        const auto* disp = targetMon.display;
        const auto baseArea = rw != nullptr && rw->isFullScreen() && disp != nullptr
                                  ? disp->safeAreaInsets.subtractedFrom (disp->totalArea)
                                  : targetMon.logicalWorkArea;
        screenWorkArea = baseArea.reduced (6);
    }

    const int minW  = controlDrawer_->getMinimumOuterWidth();
    const int prefW = controlDrawer_->getPreferredOuterWidth();
    const int maxW  = controlDrawer_->getMaximumOuterWidth();
    const int gap   = PinkXP::ui (6);
    const int tallestPrefH = controlDrawer_->getTallestTabTotalHeight (prefW);
    const int minH  = juce::jmin (PinkXP::ui (120), juce::jmax (PinkXP::ui (72), tallestPrefH));

    // 用户已经手动拖动过设置面板位置：保留当前位置与宽度（仅在过窄/越界时修正），
    //   随可见参数变化调整高度并钳制在活动范围内
    if (controlDrawer_->hasUserMoved())
    {
        juce::Rectangle<int> clampRect;
        if (controlDrawer_->isDesktopFloating())
            clampRect = screenWorkArea;
        else if (controlDrawer_->getParentComponent() == ws && ws != nullptr)
            clampRect = ws->getCanvasArea().reduced (2);
        else
            clampRect = getContentBounds();

        if (! clampRect.isEmpty())
        {
            const int curW = juce::jlimit (juce::jmin (minW, clampRect.getWidth()),
                                           clampRect.getWidth(),
                                           juce::jmax (minW, controlDrawer_->getWidth()));
            const int wantH = controlDrawer_->getPreferredTotalHeight (curW);
            const int h = juce::jmin (wantH, clampRect.getHeight());
            const int x = juce::jlimit (clampRect.getX(), juce::jmax (clampRect.getX(), clampRect.getRight() - curW),
                                        controlDrawer_->getX());
            const int y = juce::jlimit (clampRect.getY(), juce::jmax (clampRect.getY(), clampRect.getBottom() - h),
                                        controlDrawer_->getY());
            if (controlDrawer_->isDesktopFloating())
                y2k::ui::popup_guard::pinWindowToSingleMonitor (*controlDrawer_, targetMon);
            controlDrawer_->setDragClampBounds (clampRect);
            controlDrawer_->setBounds (x, y, curW, h);
            if (controlDrawer_->isDesktopFloating())
                y2k::ui::popup_guard::enforceWin32PhysicalSingleMonitorWorkArea (*controlDrawer_, &targetMon, 4);
            controlDrawer_->ensureLayoutCurrent();
        }
        controlDrawer_->toFront (false);
        return;
    }

    std::vector<juce::Rectangle<int>> otherModules;
    juce::Rectangle<int> wsCanvas;
    if (! isFloating_ && ws != nullptr)
    {
        wsCanvas = ws->getCanvasArea().reduced (4);
        otherModules.reserve ((size_t) ws->getNumModules());
        for (int i = 0; i < ws->getNumModules(); ++i)
        {
            if (auto* m = ws->getModule (i))
                if (m != this && m->isVisible() && ! m->isFloating())
                    otherModules.push_back (m->getBounds());
        }
    }

    auto placement = computeControlDrawerPlacement (
        isFloating_,
        getBounds(),
        wsCanvas,
        otherModules,
        ownerScreen,
        screenWorkArea,
        getContentBounds(),
        prefW, minW, maxW, gap, minH,
        [this] (int w) { return controlDrawer_->getTallestTabTotalHeight (w); });

    // 多标签面板：用全标签最高高度锁定宿主、落位侧与宽度（切换标签 0 横向抖动），
    //   再将实际高度平滑贴合当前激活标签页的内容高度（避免出现多余空白或无谓滚动）。
    if (controlDrawer_->hasTabs() && ! placement.bounds.isEmpty())
    {
        const int w = placement.bounds.getWidth();
        const int activeWantH = controlDrawer_->getPreferredTotalHeight (w);

        juce::Rectangle<int> container;
        juce::Rectangle<int> ownerRef;
        if (placement.host == ControlDrawerPlacement::Host::desktop)
        {
            container = screenWorkArea;
            ownerRef  = ownerScreen;
        }
        else if (placement.host == ControlDrawerPlacement::Host::workspace && ws != nullptr)
        {
            container = wsCanvas;
            ownerRef  = getBounds();
        }
        else
        {
            container = getContentBounds();
        }

        const int maxAllowedH = placement.bounds.getHeight();
        const int finalH = juce::jlimit (1, juce::jmax (1, maxAllowedH), activeWantH);

        int finalY = placement.bounds.getY();
        if (! ownerRef.isEmpty() && placement.bounds.getBottom() <= ownerRef.getY())
        {
            // 位于模块上方：底边紧贴模块顶部
            finalY = placement.bounds.getBottom() - finalH;
        }
        else if (! ownerRef.isEmpty() && placement.bounds.getY() >= ownerRef.getBottom())
        {
            // 位于模块下方：顶边紧贴模块底部
            finalY = placement.bounds.getY();
        }
        else if (! ownerRef.isEmpty() && ! container.isEmpty())
        {
            // 位于模块左右两侧：尽量与模块顶缘齐平并钳制在容器内
            finalY = juce::jlimit (container.getY(),
                                   juce::jmax (container.getY(), container.getBottom() - finalH),
                                   ownerRef.getY());
        }

        if (! container.isEmpty())
            finalY = juce::jlimit (container.getY(),
                                   juce::jmax (container.getY(), container.getBottom() - finalH),
                                   finalY);

        placement.bounds.setY (finalY);
        placement.bounds.setHeight (finalH);
    }

    auto* oldParent = controlDrawer_->getParentComponent();
    const auto oldBounds = controlDrawer_->getBounds();

    if (placement.host == ControlDrawerPlacement::Host::desktop)
    {
        y2k::ui::popup_guard::pinWindowToSingleMonitor (*controlDrawer_, targetMon);
        controlDrawer_->setDesktopFloating (true, top);
        const auto singleWork = ! targetMon.logicalWorkArea.isEmpty() ? targetMon.logicalWorkArea : screenWorkArea;
        controlDrawer_->setDragClampBounds (singleWork);
        const auto clampedPlacement = y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (placement.bounds, singleWork, 4);
        controlDrawer_->setBounds (clampedPlacement);
        controlDrawer_->ensureLayoutCurrent();
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*controlDrawer_, targetMon, true /*keepMonitorPinned*/, 4);
        controlDrawer_->setVisible (true);
        controlDrawer_->toFront (false);
    }
    else
    {
        controlDrawer_->setDesktopFloating (false, nullptr);
        juce::Component* targetParent = (placement.host == ControlDrawerPlacement::Host::workspace && ws != nullptr)
                                            ? static_cast<juce::Component*> (ws)
                                            : static_cast<juce::Component*> (this);
        if (controlDrawer_->getParentComponent() != targetParent)
        {
            if (auto* curP = controlDrawer_->getParentComponent())
                curP->removeChildComponent (controlDrawer_.get());
            targetParent->addChildComponent (*controlDrawer_);
        }
        const auto clampRect = (targetParent == ws && ws != nullptr)
                                   ? ws->getCanvasArea().reduced (2)
                                   : getContentBounds();
        controlDrawer_->setDragClampBounds (clampRect);
        controlDrawer_->setBounds (placement.bounds);
        controlDrawer_->ensureLayoutCurrent();
        controlDrawer_->setVisible (! placement.bounds.isEmpty());
        controlDrawer_->toFront (false);
    }

    if (oldParent != nullptr && oldParent != controlDrawer_->getParentComponent() && ! oldBounds.isEmpty())
        oldParent->repaint (oldBounds);

    attachDrawerDismissListener (this, controlDrawer_->isDesktopFloating());
}

void ModulePanel::setControlPanelOpen (bool open)
{
    if (! hasControlPanel() || meterOnlyMode_)
        open = false;
    if (controlPanelOpen_ == open)
        return;

    // 打开前仅收起同一顶层编辑器实例内的其他设置面板（多 VST3 实例各自独立，互不干扰）
    if (open)
    {
        auto* myTop    = getTopLevelComponent();
        auto* myParent = getParentComponent();
        const juce::Array<ModulePanel*> snapshot (openDrawerPanels());
        for (auto* p : snapshot)
        {
            if (p == nullptr || p == this || ! p->isControlPanelOpen())
                continue;
            const bool sameEditor = (myTop != nullptr)
                                        ? (p->getTopLevelComponent() == myTop)
                                        : (myParent != nullptr && p->getParentComponent() == myParent);
            if (sameEditor)
                p->setControlPanelOpen (false);
        }
    }

    controlPanelOpen_ = open;

    if (open)
    {
        captureFactoryParamDefaultsIfNeeded();
        if (controlDrawer_ == nullptr)
            controlDrawer_ = std::make_unique<ModuleControlDrawer> (*this);
        else
            controlDrawer_->syncFromModule();

        controlDrawer_->resetUserMoved();
        openDrawerPanels().addIfNotAlreadyThere (this);
        layoutControlDrawer();
    }
    else
    {
        if (controlDrawer_ != nullptr)
        {
            auto* oldParent = controlDrawer_->getParentComponent();
            const auto oldBounds = controlDrawer_->getBounds();
            const bool wasDesktop = controlDrawer_->isDesktopFloating();

            controlDrawer_->setVisible (false);
            if (wasDesktop)
                controlDrawer_->setDesktopFloating (false, nullptr);
            if (oldParent != nullptr)
            {
                oldParent->removeChildComponent (controlDrawer_.get());
                if (! oldBounds.isEmpty())
                    oldParent->repaint (oldBounds);
            }
        }

        openDrawerPanels().removeAllInstancesOf (this);
        if (openDrawerPanels().isEmpty())
            detachDrawerDismissListener();
        else
            syncDrawerDismissListeners();
    }

    if (usesCustomFramelessChrome())
        repaint();
    else
        repaint (getTitleBarBounds());
}

// 点空白处自动收起：由顶层 / 桌面全局 MouseListener 调用（严格限定在触发点击的顶层编辑器实例内）
void ModulePanel::closeOpenControlDrawers (const juce::Component* source,
                                           juce::Point<int>       posInSource)
{
    if (openDrawerPanels().isEmpty())
        return;

    const juce::Component* srcTop = (source != nullptr) ? source->getTopLevelComponent() : nullptr;

    // 点在某个模块的齿轮按钮上 → 由该模块自己切换开合，这里不插手
    if (source != nullptr)
    {
        const ModulePanel* panel = dynamic_cast<const ModulePanel*> (source);
        if (panel == nullptr)
            panel = source->findParentComponentOfClass<ModulePanel>();

        if (panel != nullptr && panel->hasControlPanel()
            && panel->getControlButtonBounds()
                     .contains (panel->getLocalPoint (source, posInSource)))
            return;
    }

    const juce::Array<ModulePanel*> snapshot (openDrawerPanels());
    for (auto* p : snapshot)
    {
        if (p == nullptr || ! p->isControlPanelOpen())
            continue;

        // 多实例隔离：仅收起属于同一个顶层编辑器窗口的抽屉
        if (source != nullptr)
        {
            const auto* panelTop = p->getTopLevelComponent();
            const bool isDesktopDrawer = (p->controlDrawer_ != nullptr && p->controlDrawer_->isDesktopFloating());
            if (! isDesktopDrawer)
            {
                if (panelTop != srcTop)
                    continue;
            }
            else
            {
                const auto* drawerTop = p->controlDrawer_->getTopLevelComponent();
                if (srcTop != panelTop && srcTop != drawerTop)
                    continue;
            }
        }

        // 点在这个设置面板内部（含其滑块 / 按钮 / 标题条）→ 保留
        if (source != nullptr && p->isComponentInControlDrawer (source))
            continue;

        if (source != nullptr && p->controlDrawer_ != nullptr && p->controlDrawer_->isDesktopFloating())
        {
            const auto screenPt = source->localPointToGlobal (posInSource);
            if (p->controlDrawer_->getScreenBounds().contains (screenPt))
                continue;
        }

        p->setControlPanelOpen (false);
    }
}

void ModulePanel::refreshControlPanel()
{
    if (controlDrawer_ != nullptr && controlPanelOpen_)
    {
        controlDrawer_->syncFromModule();
        layoutControlDrawer();
    }
}

void ModulePanel::revealUndoTarget (const juce::String& focusHint)
{
    // 内嵌视图自带控件（如小工具模块内直接显示的便签/节拍器/换算器），无需弹出齿轮抽屉
    if (focusHint == "inline")
        return;

    if (! hasControlPanel())
        return;

    if (! controlPanelOpen_)
        setControlPanelOpen (true);
    else
        refreshControlPanel();

    if (controlDrawer_ != nullptr && focusHint.startsWith ("drawer:"))
    {
        const auto paramId = focusHint.fromFirstOccurrenceOf ("drawer:", false, false);
        if (paramId.isNotEmpty())
            controlDrawer_->revealParam (paramId);
    }
}

// ==========================================================
// 悬停提示（HoverHelp）默认实现
// ==========================================================
ModulePanel::HoverHelp ModulePanel::getHoverHelp (juce::Point<int> pos) const
{
    HoverHelp h;
    const bool locked = isPanelLayoutLocked (*this);

    if (! isPanelChromeHidden())
    {
        if (getCloseButtonBounds().contains (pos))
        {
            h.text = y2k::help::make ("Close module",
                locked ? juce::String ("Layout is locked - unlock it to remove modules.")
                       : juce::String ("Remove this module. Add it back any time with a right-click "
                                       "or double-click on the empty desktop."));
            return h;
        }

        if ((popOutEnabled_ || isFloating_) && getPopOutButtonBounds().contains (pos))
        {
            h.text = isFloating_
                ? y2k::help::make ("Dock", "Put this module back into the main window at its old place.")
                : y2k::help::make ("Pop out", "Detach this module into its own floating window "
                                              "(great for a second screen). Its settings travel with it.");
            return h;
        }

        if (hasControlPanel() && getControlButtonBounds().contains (pos))
        {
            h.text = y2k::help::make ("Controls",
                "Open the settings panel beside this module so you can tweak display modes, colours and speed while watching live. "
                "Drag its title bar to reposition, or click outside / Esc to close.");
            return h;
        }

        if (getTitleBarBounds().contains (pos))
        {
            h.text = y2k::help::moduleHelp (moduleType) + "\n\n"
                   + y2k::help::moduleTitleUsage (isFloating_, locked);
            return h;
        }
    }

    h.text = y2k::help::moduleHelp (moduleType);
    h.contentZone = true;
    return h;
}

void ModulePanel::setFloating(bool floating)
{
    if (isFloating_ == floating)
        return;
    if (controlPanelOpen_)
        setControlPanelOpen (false);
    altMoveDragging_ = false;
    isFloating_ = floating;
    if (!isFloating_)
        floatingLayoutLocked_ = false;
    resetRepaintCoalescing();
    if (usesCustomFramelessChrome())
        repaint();
    else
        repaint(getTitleBarBounds());
}

void ModulePanel::setFloatingLayoutLocked(bool locked) noexcept
{
    if (floatingLayoutLocked_ == locked)
        return;

    floatingLayoutLocked_ = locked;
    if (locked)
    {
        dragMode = DragMode::none;
        resizeEdge = Edge::none;
        isDraggingFloatingWindow_ = false;
        floatingDragMoved_ = false;
        altMoveDragging_ = false;
        closeButtonHovered = false;
        closeButtonPressed = false;
        popOutButtonHovered_ = false;
        popOutButtonPressed_ = false;
        setMouseCursor(juce::MouseCursor::NormalCursor);
    }
    repaint();
}

void ModulePanel::setPopOutEnabled(bool enabled) noexcept
{
    if (popOutEnabled_ == enabled)
        return;
    popOutEnabled_ = enabled;
    if (usesCustomFramelessChrome())
        repaint();
    else
    {
        const auto tb = getTitleBarBounds();
        if (! tb.isEmpty())
            repaint (tb);
    }
}

void ModulePanel::setMeterOnlyMode (bool enabled)
{
    if (meterOnlyMode_ == enabled)
        return;

    meterOnlyMode_ = enabled;
    syncPanelBackdropState (false);

    if (enabled)
    {
        if (controlPanelOpen_)
            setControlPanelOpen (false);

        dragMode = DragMode::none;
        resizeEdge = Edge::none;
        isDraggingFloatingWindow_ = false;
        floatingDragMoved_ = false;
        altMoveDragging_ = false;
        closeButtonHovered = false;
        closeButtonPressed = false;
        popOutButtonHovered_ = false;
        popOutButtonPressed_ = false;
        controlButtonHovered_ = false;
        controlButtonPressed_ = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
    }

    onMeterOnlyModeChanged (meterOnlyMode_);
    resized();
    if (auto* cache = getCachedComponentImage())
        cache->invalidateAll();
    forceRepaintImmediate();
}

juce::Rectangle<int> ModulePanel::getContentBounds() const
{
    return isPanelChromeHidden() ? getLocalBounds() : PinkXP::ModuleGeometry::plot (getLocalBounds());
}

// ----------------------------------------------------------
// Toybox（v3.0.0）默认实现（旧模块零改动可编译）
// ----------------------------------------------------------
bool ModulePanel::toyAccepts (juce::Point<int> panelPos) const
{
    if (! toyInteractionEnabled_)
        return false;

    // 仅内容区；常规模式排除 8px 边缘缩放热区（§6.1），纯仪表隐藏锁定态全区可交互
    if (! getContentBounds().contains (panelPos))
        return false;
    if (! isPanelChromeHidden())
    {
        const int hot = PinkXP::ui (edgeHotSize);
        if (panelPos.x < hot || panelPos.x >= getWidth()  - hot ||
            panelPos.y < hot || panelPos.y >= getHeight() - hot)
            return false;
    }
    return true;
}

void ModulePanel::setToyInteractionEnabled (bool enabled)
{
    if (toyInteractionEnabled_ == enabled)
        return;
    toyInteractionEnabled_ = enabled;
    if (! toyInteractionEnabled_ && toyState != nullptr)
        toyState->clear();
    onToyInteractionEnabledChanged (toyInteractionEnabled_);
    invalidateToyDirtyRect (getLocalBounds());
    repaint();
}

void ModulePanel::setToyEmojiBurstEnabled (bool enabled)
{
    if (toyEmojiBurstEnabled_ == enabled)
        return;
    toyEmojiBurstEnabled_ = enabled;
}

bool ModulePanel::usesAccentPalette() const noexcept
{
    switch (moduleType)
    {
        case ModuleType::systemMonitor:
        case ModuleType::trackCard:
        case ModuleType::recorder:
        case ModuleType::tempoKey:
        case ModuleType::utility:
        case ModuleType::milkdrop:
        case ModuleType::winampPlayer:
        case ModuleType::virtuPet: return true;
        default: return false;
    }
}

juce::Colour ModulePanel::moduleAccent (juce::Colour themeColour, float t) const
{
    if (accentPaletteIndex_ == 0) return themeColour;
    const auto id = y2k::palette::standardVizRoster()[(size_t) accentPaletteIndex_];
    return y2k::palette::samplePalette (id, t, ! y2k::palette::isDarkSurface (PinkXP::content))
        .withAlpha (themeColour.getFloatAlpha());
}

void ModulePanel::addAccentMenu (juce::PopupMenu& menu)
{
    if (! usesAccentPalette()) return;
    juce::PopupMenu choices;
    const auto labels = y2k::palette::standardVizLabels();
    for (int i = 0; i < labels.size(); ++i)
        choices.addItem (y2k::tr (labels[i]), true, i == accentPaletteIndex_,
                         [panel = juce::Component::SafePointer<ModulePanel> (this), i]
        {
            if (! panel || panel->accentPaletteIndex_ == i) return;
            panel->setFullParamValue ("colorMap", i);
            panel->refreshControlPanel();
            panel->setLastChangedParamActionLabel (y2k::tr ("Colour mode"));
            if (panel->onParamChangedByUser) panel->onParamChangedByUser (*panel);
        });
    menu.addSubMenu (y2k::tr ("Colour mode"), choices);
}

namespace
{
    struct PrimaryStyle
    {
        const char* id;
        int exclusive;
    };

    // Stable public choice indices. Never pass the extra entry through an
    // old enum setter (many of them clamp unknown indices to the last style).
    PrimaryStyle primaryStyle (ModuleType type)
    {
        using T = ModuleType;
        switch (type)
        {
            case T::spectrum:       return { "fillStyle", 7 };
            case T::vuMeter:        return { "meterType", 2 };
            case T::loudness:       return { "style", 2 };
            case T::oscilloscope:   return { "displayMode", 3 };
            case T::phase:          return { "gonioStyle", 2 };
            case T::dynamics:       return { "style", 3 };
            case T::waveform:       return { "symmetric", 2 };
            case T::wovenScope:     return { "stylePreset", 6 };
            case T::visualStage:    return { "polar_mode", 8 };
            case T::liquidChrome:   return { "lcShape", 6 };
            case T::stereoSpeakers: return { "speakerModel", 8 };
            case T::spectrogram:    return { "displayStyle", 1 };
            case T::spectrogram3d:  return { "renderStyle", 6 };
            case T::stereoField:    return { "dotShape", 3 };
            case T::stereoMap:      return { "style", 3 };
            case T::recorder:       return { "recorderDisplay", 4 };
            case T::systemMonitor:  return { "style", 4 };
            case T::trackCard:      return { "style", 6 };
            case T::harmonicRoll:
            case T::tempoKey:
            case T::utility:        return { "displayStyle", 1 };
            default:                return { "", -1 }; // Native menus.
        }
    }
}

void ModulePanel::randomiseBaseStyle (juce::Random& rng, bool exclusive)
{
    auto style = primaryStyle (moduleType);
    if (moduleType == ModuleType::utility && getParamValue ("tool") == 5)
        style = { "clkStyle", 2 };
    if (exclusive || style.exclusive <= 1)
        setThemeExclusive (exclusive);
    else
        setFullParamValue (style.id, rng.nextInt (style.exclusive));
}

void ModulePanel::setThemeExclusive (bool enabled)
{
    if (themeExclusive_ == enabled) return;
    captureFactoryParamDefaultsIfNeeded();
    themeExclusive_ = enabled;
    themeExclusiveChanged();
    // Presets can switch the style before the first setBounds(). A synthetic
    // layout at 0 x 0 would seed a one-pixel history that interactive resize
    // then stretches instead of allocating the real first frame.
    if (! getLocalBounds().isEmpty()) resized();
    refreshControlPanel();
    repaint();
}

void ModulePanel::buildFullParamDefs (std::vector<ParamDef>& out) const
{
    buildParamDefs (out);

    const auto style = primaryStyle (moduleType);
    if (style.exclusive > 0)
    {
        if (juce::String (style.id) == "displayStyle")
        {
            auto first = ParamDef::choice (style.id, "Display style", { "Standard" });
            if (! out.empty()) first.group = out.front().group;
            if (moduleType == ModuleType::utility)
                first.visibleIf = [this] { return getParamValue ("tool") != 5; };
            out.insert (out.begin(), std::move (first));
        }
        for (auto& d : out)
        {
            const bool clock = moduleType == ModuleType::utility && d.id == "clkStyle";
            if (! clock && d.id != style.id) continue;
            if (moduleType == ModuleType::waveform)
            {
                d.kind = ParamDef::Kind::choice;
                d.label = "Display style";
                d.choices = juce::StringArray { "Waveform", "Symmetric" };
            }
            if (moduleType == ModuleType::phase)
            {
                d.label = "Display style";
                d.visibleIf = {};
            }
            jassert (d.kind == ParamDef::Kind::choice && d.choices.size() == (clock ? 2 : style.exclusive));
            d.choices.add ("Theme exclusive");
            d.maxV = d.choices.size() - 1;
            d.tip = y2k::tr (d.tip) + (d.tip.isEmpty() ? juce::String() : juce::String ("\n"))
                + y2k::tr ("Theme exclusive follows the current visual style.");
        }
    }

    if (usesAccentPalette())
        out.push_back (ParamDef::choice ("colorMap", "Colour mode", y2k::palette::standardVizLabels(),
            "Apply a colour map to this module's accents and indicators.").in ("Colour"));

    out.push_back (ParamDef::toggle (kParamToyInteract, "Toybox interaction",
        "ON: clicking inside this module triggers interactive Toybox effects. "
        "OFF: disables all click interaction effects inside this module.")
        .in ("Interact"));
    out.push_back (ParamDef::toggle (kParamToyEmojiBurst, "Emoji burst on click",
        "ON: clicking inside this module also pops floating emojis like clicking empty background space.")
        .in ("Interact"));
}

double ModulePanel::getFullParamValue (const juce::String& id) const
{
    const auto style = primaryStyle (moduleType);
    if (style.exclusive > 0 && id == style.id)
    {
        if (isThemeExclusive()) return style.exclusive;
        if (id == "displayStyle") return 0;
    }
    if (moduleType == ModuleType::utility && id == "clkStyle" && isThemeExclusive()) return 2;
    if (id == "colorMap" && usesAccentPalette()) return (double) accentPaletteIndex_;
    if (id == kParamToyInteract)   return toyInteractionEnabled_ ? 1.0 : 0.0;
    if (id == kParamToyEmojiBurst) return toyEmojiBurstEnabled_  ? 1.0 : 0.0;
    return getParamValue (id);
}

void ModulePanel::setFullParamValue (const juce::String& id, double v)
{
    captureFactoryParamDefaultsIfNeeded();
    const auto style = primaryStyle (moduleType);
    const bool clock = moduleType == ModuleType::utility && id == "clkStyle";
    if (clock || (style.exclusive > 0 && id == style.id))
    {
        if (! std::isfinite (v)) return;
        const int last = clock ? 2 : style.exclusive;
        if (v < 0 || v > last) return;
        const bool exclusive = juce::roundToInt (v) == last;
        setThemeExclusive (exclusive);
        if (exclusive || id == "displayStyle") return;
    }
    if (id == "colorMap" && usesAccentPalette())
    {
        if (std::isfinite (v))
        {
            accentPaletteIndex_ = juce::roundToInt (juce::jlimit (0.0, (double) y2k::palette::kStandardVizCount - 1, v));
            onAccentPaletteChanged (accentPaletteIndex_);
            repaint();
        }
        return;
    }
    if (id == kParamToyInteract)
    {
        setToyInteractionEnabled (v >= 0.5);
        return;
    }
    if (id == kParamToyEmojiBurst)
    {
        setToyEmojiBurstEnabled (v >= 0.5);
        return;
    }
    setParamValue (id, v);
}

juce::String ModulePanel::getFullParamText (const juce::String& id) const
{
    return getParamText (id);
}

void ModulePanel::setFullParamText (const juce::String& id, const juce::String& text)
{
    setParamText (id, text);
}

void ModulePanel::appendCommonStateTo (juce::ValueTree& state) const
{
    if (! state.isValid())
        return;
    if (usesAccentPalette())
    {
        if (accentPaletteIndex_ != 0)
            y2k::palette::savePaletteId (state, "accentPaletteId", y2k::palette::standardVizRoster()[(size_t) accentPaletteIndex_]);
        else
            state.removeProperty ("accentPaletteId", nullptr);
    }
    if (isThemeExclusive())
        state.setProperty ("themeExclusive", true, nullptr);
    else
        state.removeProperty ("themeExclusive", nullptr);
    if (! toyInteractionEnabled_)
        state.setProperty (kParamToyInteract, false, nullptr);
    else
        state.removeProperty (kParamToyInteract, nullptr);

    if (toyEmojiBurstEnabled_)
        state.setProperty (kParamToyEmojiBurst, true, nullptr);
    else
        state.removeProperty (kParamToyEmojiBurst, nullptr);
}

void ModulePanel::restoreCommonStateFrom (const juce::ValueTree& state)
{
    setThemeExclusive ((bool) state.getProperty ("themeExclusive", false));
    if (usesAccentPalette())
    {
        y2k::palette::PaletteId id = y2k::palette::PaletteId::theme;
        y2k::palette::loadPaletteId (state, "accentPaletteId", id);
        const int index = y2k::palette::indexInRoster (y2k::palette::standardVizRoster().data(),
                                                       y2k::palette::kStandardVizCount, id, 0);
        if (index != accentPaletteIndex_)
        {
            accentPaletteIndex_ = index;
            onAccentPaletteChanged (accentPaletteIndex_);
            refreshControlPanel();
            repaint();
        }
    }
    const bool nextInteract = state.isValid()
                                  ? (bool) state.getProperty (kParamToyInteract, true)
                                  : true;
    const bool nextEmoji    = state.isValid()
                                  ? (bool) state.getProperty (kParamToyEmojiBurst, false)
                                  : false;
    const bool changed = (nextInteract != toyInteractionEnabled_)
                      || (nextEmoji    != toyEmojiBurstEnabled_);
    setToyInteractionEnabled (nextInteract);
    setToyEmojiBurstEnabled  (nextEmoji);
    if (changed)
        refreshControlPanel();
}

juce::ValueTree ModulePanel::savePersistentState() const
{
    auto state = saveModuleSpecificState();
    const bool hasCustomCommon = isThemeExclusive() || (! toyInteractionEnabled_) || toyEmojiBurstEnabled_ || accentPaletteIndex_ != 0;
    if (! state.isValid() && hasCustomCommon)
        state = juce::ValueTree ("state");
    if (state.isValid())
        appendCommonStateTo (state);
    return state;
}

void ModulePanel::restorePersistentState (const juce::ValueTree& state)
{
    captureFactoryParamDefaultsIfNeeded();
    restoreCommonStateFrom (state);
    if (state.isValid())
        restoreModuleSpecificState (state);
}

namespace
{
    double snapToStepAndClamp (double raw, const ParamDef& def) noexcept
    {
        double v = juce::jlimit (def.minV, def.maxV, raw);
        if (def.step > 1.0e-7)
        {
            const double steps = std::round ((v - def.minV) / def.step);
            v = juce::jlimit (def.minV, def.maxV, def.minV + steps * def.step);
        }
        return v;
    }

    double sampleSweetRange (juce::Random& rng, const ParamDef& def, double lo, double hi) noexcept
    {
        const double a = juce::jmax (def.minV, juce::jmin (lo, hi));
        const double b = juce::jmin (def.maxV, juce::jmax (lo, hi));
        if (b <= a)
            return snapToStepAndClamp (a, def);
        const double raw = a + rng.nextDouble() * (b - a);
        return snapToStepAndClamp (raw, def);
    }

    // 针对在首次 captureFactoryParamDefaultsIfNeeded() 前就被直接调用了 setParamValue() 的裸单测对象，
    // 提供关键参数的权威出厂默认值兜底（正常运行时在 createModule 构造完毕瞬间即已完成精确快照捕获）。
    bool lookupAuthoritativeFactoryDefault (ModuleType type, const ParamDef& def, double& outVal) noexcept
    {
        if (def.id == ModulePanel::kParamToyInteract)   { outVal = 1.0; return true; }
        if (def.id == ModulePanel::kParamToyEmojiBurst) { outVal = 0.0; return true; }
        if (def.kind == ParamDef::Kind::colour)         { outVal = (double) (def.defaultRgb & 0xFFFFFFu); return true; }

        if (type == ModuleType::spectrogram3d)
        {
            if (def.id == "viewDrag")     { outVal = 1.0;   return true; }
            if (def.id == "renderStyle")  { outVal = 1.0;   return true; } // Floating Silk
            if (def.id == "cameraPreset") { outVal = 5.0;   return true; } // Auto Orbit
            if (def.id == "zoom")         { outVal = 1.0;   return true; }
            if (def.id == "silkFlow")     { outVal = 55.0;  return true; }
            if (def.id == "fftMode")      { outVal = 0.0;   return true; }
            if (def.id == "heightScale")  { outVal = 1.0;   return true; }
            if (def.id == "showRidges")   { outVal = 1.0;   return true; }
            if (def.id == "speed")        { outVal = 60.0;  return true; }
            if (def.id == "colourMode")   { outVal = 0.0;   return true; }
            if (def.id == "floorDb")      { outVal = -90.0; return true; }
            if (def.id == "ceilDb")       { outVal = 0.0;   return true; }
            if (def.id == "slope")        { outVal = 0.0;   return true; }
            if (def.id == "depthFade")    { outVal = 65.0;  return true; }
            if (def.id == "fftScale")     { outVal = 0.0;   return true; }
            if (def.id == "freqRange")    { outVal = 0.0;   return true; }
            if (def.id == "showGrid")     { outVal = 1.0;   return true; }
            if (def.id == "showLabels")   { outVal = 1.0;   return true; }
        }
        else if (type == ModuleType::trackCard)
        {
            if (def.id == "style")            { outVal = 0.0;   return true; }
            if (def.id == "coverStyle")       { outVal = 0.0;   return true; }
            if (def.id == "vinylSpin")        { outVal = 0.0;   return true; }
            if (def.id == "fontScale")        { outVal = 100.0; return true; }
            if (def.id == "showBpmKey")       { outVal = 1.0;   return true; }
            if (def.id == "showTransportBar") { outVal = 1.0;   return true; }
            if (def.id == "showCoverSlot")    { outVal = 1.0;   return true; }
            if (def.id == "pixelCoverFilter") { outVal = 0.0;   return true; }
            if (def.id == "followSystem")     { outVal = 0.0;   return true; }
        }
        else if (type == ModuleType::stereoField)
        {
            if (def.id == "dotShape")        { outVal = 0.0; return true; }
            if (def.id == "fanFillStyle")    { outVal = 0.0; return true; }
            if (def.id == "fanPointerStyle") { outVal = 0.0; return true; }
            if (def.id == "fanPeakArc")      { outVal = 1.0; return true; }
            if (def.id == "dotSize")         { outVal = 2.0; return true; }
            if (def.id == "fadeSpeed")       { outVal = 1.0; return true; }
            if (def.id == "autoGain")        { outVal = 1.0; return true; }
            if (def.id == "manualGainDb")    { outVal = 0.0; return true; }
            if (def.id == "bandColour")      { outVal = 0.0; return true; }
            if (def.id == "scatterColor")    { outVal = 1.0; return true; }
            if (def.id == "showRings")       { outVal = 1.0; return true; }
            if (def.id == "showLabels")      { outVal = 1.0; return true; }
        }
        return false;
    }

    bool isProtectedFromRandomize (ModuleType type, const ParamDef& def, double currentValue) noexcept
    {
        if (def.kind == ParamDef::Kind::text)
            return true;
        if (def.kind == ParamDef::Kind::choice && currentValue < 0.0)
            return true; // 无状态动作按钮（如选择封面 / 重置封面 / 导入音频标签）

        if (def.id == ModulePanel::kParamToyInteract
            || def.id == ModulePanel::kParamToyEmojiBurst
            || def.id == "viewDrag"
            || def.id == "followSystem"
            || def.id == "outputFormat"
            || def.id == "tempUnit"
            || def.id == "cvA4"
            || def.id == "interval"
            || def.id == "holdFreeze"
            || def.id == "holdSlowdown")
        {
            return true;
        }

        if (def.id == "displayStyle"
            || (def.choices.contains ("Theme exclusive") && currentValue == def.choices.size() - 1))
            return true;
        if (type == ModuleType::utility && def.id == "tool")
            return true; // 保留用户当前正在使用的小工具种类，仅随机其视觉样式

        return false;
    }
} // namespace

void ModulePanel::captureFactoryParamDefaultsIfNeeded()
{
    if (factoryDefaultsCaptured_ || ! hasControlPanel())
        return;

    factoryDefaultsCaptured_ = true;
    factoryParamDefaults_.clear();

    std::vector<ParamDef> defs;
    buildFullParamDefs (defs);
    factoryParamDefaults_.reserve (defs.size());

    for (const auto& d : defs)
    {
        if (d.kind == ParamDef::Kind::text)
            continue;
        const double cur = getFullParamValue (d.id);
        if (d.kind == ParamDef::Kind::choice && cur < 0.0)
            continue;

        double val = cur;
        // 对 Spectrogram3D / TrackCard / 颜色类参数直接写入权威出厂值，
        // 保证即便裸实例先被 setParamValue 修改过也能 100% 精准还原默认。
        lookupAuthoritativeFactoryDefault (moduleType, d, val);
        factoryParamDefaults_.push_back ({ d.id, val });
    }
}

void ModulePanel::resetToDefaultSettings()
{
    if (! hasControlPanel())
        return;

    captureFactoryParamDefaultsIfNeeded();

    if (onWillChangeParamByUser)
        onWillChangeParamByUser (*this);

    auto savedParamChanged = std::move (onParamChangedByUser);
    auto savedGestureEnded = std::move (onParamGestureEnded);
    onParamChangedByUser = nullptr;
    onParamGestureEnded  = nullptr;

    // 1) 若为 WovenScopeModule，先回置 stylePreset=1 (Silk Ribbon) 或按捕获顺序还原，
    //    随后再逐项覆盖精确快照值，兼顾联动型与独立型参数。
    for (const auto& entry : factoryParamDefaults_)
    {
        if (moduleType == ModuleType::utility && entry.id == "tool")
            continue; // 不强制把用户的时钟/便签切回计算器
        setFullParamValue (entry.id, entry.value);
    }

    onResetExtraDefaults();

    onParamChangedByUser = std::move (savedParamChanged);
    onParamGestureEnded  = std::move (savedGestureEnded);

    refreshControlPanel();
    repaint();

    setLastChangedParamCoalesceKey ({});
    setLastChangedParamFocusHint ({});
    setLastChangedParamActionLabel (y2k::tr ("Reset Default"));
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
    setLastChangedParamActionLabel ({});
    if (onParamGestureEnded)
        onParamGestureEnded (*this);
}

void ModulePanel::randomizeSettings()
{
    randomizeSettings (juce::Random::getSystemRandom());
}

void ModulePanel::randomizeSettings (juce::Random& rng)
{
    if (! hasControlPanel())
        return;

    captureFactoryParamDefaultsIfNeeded();

    std::vector<ParamDef> defs;
    buildFullParamDefs (defs);
    if (defs.empty())
        return;

    struct PrevVal { juce::String id; double val = 0.0; ParamDef::Kind kind = ParamDef::Kind::choice; int numChoices = 0; };
    std::vector<PrevVal> before;
    before.reserve (defs.size());
    for (const auto& d : defs)
    {
        const double cur = getFullParamValue (d.id);
        if (! isProtectedFromRandomize (moduleType, d, cur))
            before.push_back ({ d.id, cur, d.kind, d.choices.size() - int (d.choices.contains ("Theme exclusive")) });
    }
    if (before.empty())
        return;

    if (onWillChangeParamByUser)
        onWillChangeParamByUser (*this);

    auto savedParamChanged = std::move (onParamChangedByUser);
    auto savedGestureEnded = std::move (onParamGestureEnded);
    onParamChangedByUser = nullptr;
    onParamGestureEnded  = nullptr;

    // ---- 1. 预先生成本轮和谐视觉基因（OKLCH/HSV 三分高饱和撞色 + 耦合动态范围窗口）----
    const bool isDarkCanvas = PinkXP::content.getPerceivedBrightness() < 0.48f;
    const float baseHue01   = rng.nextFloat();
    const float spread01    = (112.0f + rng.nextFloat() * 28.0f) / 360.0f; // 112°..140° 三分霓虹色相角
    auto makeHarmoniousTriadRgb = [&] (int bandIndex) -> juce::uint32
    {
        const float h = std::fmod (baseHue01 + (float) bandIndex * spread01 + 1.0f, 1.0f);
        const float s = isDarkCanvas ? (0.80f + rng.nextFloat() * 0.16f)
                                     : (0.84f + rng.nextFloat() * 0.14f);
        const float v = isDarkCanvas ? (0.92f + rng.nextFloat() * 0.08f)
                                     : (0.62f + rng.nextFloat() * 0.16f);
        const auto col = juce::Colour::fromHSV (h, s, v, 1.0f);
        return ((juce::uint32) col.getRed() << 16)
             | ((juce::uint32) col.getGreen() << 8)
             |  (juce::uint32) col.getBlue();
    };
    const juce::uint32 triadLowRgb  = makeHarmoniousTriadRgb (0);
    const juce::uint32 triadMidRgb  = makeHarmoniousTriadRgb (1);
    const juce::uint32 triadHighRgb = makeHarmoniousTriadRgb (2);

    const double coupledCeilDb  = -2.0 * (double) rng.nextInt (6);            // -10 .. 0 dB
    const double coupledFloorDb = -90.0 + 2.0 * (double) rng.nextInt (12);    // -90 .. -68 dB（跨度 >= 58 dB）
    const double orderedCrossLo = 140.0 + 10.0 * (double) rng.nextInt (19);   // 140 .. 320 Hz
    const double orderedCrossHi = 1800.0 + 100.0 * (double) rng.nextInt (28); // 1800 .. 4500 Hz

    const bool useCuratedWovenPreset = (moduleType == ModuleType::wovenScope) && (rng.nextFloat() < 0.52f);

    // ---- 2. 按声学与美学规则逐项赋值 ----
    for (const auto& d : defs)
    {
        const double cur = getFullParamValue (d.id);
        if (isProtectedFromRandomize (moduleType, d, cur))
            continue;

        if (moduleType == ModuleType::wovenScope && d.id == "stylePreset")
        {
            if (useCuratedWovenPreset)
            {
                const int curPreset = juce::roundToInt (cur);
                int pick = 1 + rng.nextInt (5); // 1..5 精选织物预设
                if (pick == curPreset)
                    pick = 1 + ((pick) % 5);
                setFullParamValue (d.id, (double) pick);
            }
            continue;
        }
        if (useCuratedWovenPreset
            && (d.id == "layer1Mode" || d.id == "layer2Mode" || d.id == "layer3Mode"
                || d.id == "weaveSymmetry" || d.id == "strandCount" || d.id == "smoothness"
                || d.id == "glowIntensity" || d.id == "historyStyle" || d.id == "seamStyle"))
        {
            continue; // 保留精选预设的黄金织物层配方，仅随机构图/速度/分屏细节
        }

        if (d.kind == ParamDef::Kind::colour)
        {
            const juce::uint32 rgb = d.id.containsIgnoreCase ("Low")  ? triadLowRgb
                                   : d.id.containsIgnoreCase ("Mid")  ? triadMidRgb
                                   : d.id.containsIgnoreCase ("High") ? triadHighRgb
                                                                      : makeHarmoniousTriadRgb (rng.nextInt (3));
            setFullParamValue (d.id, (double) rgb);
        }
        else if (d.kind == ParamDef::Kind::choice)
        {
            const int n = d.choices.size() - int (d.choices.contains ("Theme exclusive"));
            if (n <= 1)
                continue;

            int pick = rng.nextInt (n);
            if (d.id == "channels" && n == 4)
            {
                // VU 声道：75% 立体声 L/R (1)，25% 单声道混合 (0)，绝不随机锁死单左/单右声道
                pick = (rng.nextFloat() < 0.75f) ? 1 : 0;
            }
            else if (d.id == "waveChannel" && n == 3)
            {
                pick = 2; // 双声道 Both 最饱满美观
            }
            else if (d.id == "channel" && n == 3)
            {
                pick = (rng.nextFloat() < 0.72f) ? ((rng.nextBool()) ? 1 : 2) : 0; // 偏好 Mid+Side / L+R 立体层次
            }
            else if (d.id == "fftScale" && n >= 2)
            {
                pick = (rng.nextFloat() < 0.68f) ? 0 : 1; // Log (68%) / Mel (32%)，避免 Linear 低频挤成一线
            }
            else if (d.id == "freqRange" && n >= 2)
            {
                pick = (rng.nextFloat() < 0.72f) ? 0 : 1; // Full (72%) / Music (28%)
            }
            else if (d.id == "colorSource" && n == 3)
            {
                pick = (rng.nextFloat() < 0.55f) ? 0 : 1; // Pitch / Loudness（避免随机进入纯齿音检测灰波）
            }
            else if (d.id == "cameraPreset" && n == 6)
            {
                pick = (rng.nextFloat() < 0.45f) ? 5 : rng.nextInt (5); // 45% 自动环绕，55% 五大戏剧机位
            }
            else if (d.id == "vinylSpin" && n == 3)
            {
                pick = (rng.nextFloat() < 0.65f) ? 0 : 1; // 随音乐旋转 / 持续旋转（避免选到黑胶却静止不动）
            }
            else if (d.id == "layer1Mode" && n >= 2)
            {
                // 主编织层绝不能为 Off（choice 0 若为 Off 或有效模式均确保至少主层鲜活）
                pick = (d.choices[0].equalsIgnoreCase ("Off") && n > 1) ? (1 + rng.nextInt (n - 1)) : rng.nextInt (n);
            }

            setFullParamValue (d.id, (double) juce::jlimit (0, n - 1, pick));
        }
        else if (d.kind == ParamDef::Kind::toggle)
        {
            double onProb = 0.55;
            if (d.id == "showCoverSlot" || d.id == "showBpmKey" || d.id == "showTransportBar")
                onProb = 0.88; // 歌曲铭牌核心视觉信息保持高概率展示
            else if (d.id == "autoGain")
                onProb = (moduleType == ModuleType::wovenScope) ? 0.25 : 0.78;
            else if (d.id == "showGrid" || d.id == "showLabels" || d.id == "showGuides" || d.id == "showRings" || d.id == "polar_reticle")
                onProb = 0.62;
            else if (d.id == "backlight" || d.id == "showRidges" || d.id == "showRms" || d.id == "peakHold" || d.id == "fanPeakArc")
                onProb = 0.68;
            else if (d.id == "pixelCoverFilter")
                onProb = 0.30;

            setFullParamValue (d.id, (rng.nextDouble() < onProb) ? 1.0 : 0.0);
        }
        else if (d.kind == ParamDef::Kind::slider)
        {
            double val = d.minV;
            if (d.id == "ceilDb")
                val = snapToStepAndClamp (coupledCeilDb, d);
            else if (d.id == "floorDb")
                val = snapToStepAndClamp (juce::jmin (coupledFloorDb, coupledCeilDb - 48.0), d);
            else if (d.id == "crossLow")
                val = snapToStepAndClamp (orderedCrossLo, d);
            else if (d.id == "crossHigh")
                val = snapToStepAndClamp (orderedCrossHi, d);
            else if (d.id == "slope")
                val = sampleSweetRange (rng, d, 2.5, 6.0);
            else if (d.id == "gainDb" || d.id == "waveGainDb" || d.id == "scatterGainDb" || d.id == "manualGainDb" || d.id == "trimDb")
                val = sampleSweetRange (rng, d, -2.0, 5.0);
            else if (d.id == "polar_speed")
                val = sampleSweetRange (rng, d, 0.35, 1.45);
            else if (d.id == "polar_react")
                val = sampleSweetRange (rng, d, 0.75, 1.65);
            else if (d.id == "zoom")
                val = sampleSweetRange (rng, d, 0.85, 1.30);
            else if (d.id == "heightScale")
                val = sampleSweetRange (rng, d, 0.75, 1.45);
            else if (d.id == "silkFlow")
                val = sampleSweetRange (rng, d, 30.0, 90.0);
            else if (d.id == "depthFade")
                val = sampleSweetRange (rng, d, 35.0, 80.0);
            else if (d.id == "fontScale")
                val = sampleSweetRange (rng, d, 85.0, 125.0);
            else if (d.id == "noteSize")
                val = sampleSweetRange (rng, d, 13.0, 22.0);
            else if (d.id == "lineWidth" || d.id == "gonioSize")
                val = sampleSweetRange (rng, d, 1.2, 2.8);
            else if (d.id == "dotSize")
                val = sampleSweetRange (rng, d, 2.0, 4.0);
            else if (d.id == "splitRatio")
                val = sampleSweetRange (rng, d, 0.35, 0.65);
            else if (d.id == "scopeHeight")
                val = sampleSweetRange (rng, d, 0.65, 1.25);
            else if (d.id == "glowIntensity")
                val = sampleSweetRange (rng, d, 0.20, 0.85);
            else if (d.id == "smoothness")
                val = sampleSweetRange (rng, d, 0.20, 0.85);
            else if (d.id == "energyContrast")
                val = sampleSweetRange (rng, d, 0.9, 1.8);
            else if (d.id == "gonioGain")
                val = sampleSweetRange (rng, d, 0.9, 1.8);
            else if (d.id == "smoothing")
                val = sampleSweetRange (rng, d, 0.6, 1.8);
            else if (d.id == "timeScale")
                val = sampleSweetRange (rng, d, 0.25, 0.85);
            else if (d.id == "speed")
            {
                const double span = d.maxV - d.minV;
                val = sampleSweetRange (rng, d, d.minV + span * 0.22, d.minV + span * 0.65);
            }
            else
            {
                const double span = d.maxV - d.minV;
                val = sampleSweetRange (rng, d, d.minV + span * 0.18, d.maxV - span * 0.18);
            }

            setFullParamValue (d.id, val);
        }
    }

    // ---- 3. 多子面板可见性构图兜底（绝不允许随机后 0 个子视图亮起导致空面板！）----
    auto ensureAtLeastOnePanelVisible = [&] (std::initializer_list<const char*> panelIds,
                                             std::initializer_list<const char*> preferredPair)
    {
        bool hasAnyInModule = false;
        bool anyOn          = false;
        for (const char* pid : panelIds)
        {
            for (const auto& d : defs)
            {
                if (d.id == pid)
                {
                    hasAnyInModule = true;
                    if (getFullParamValue (d.id) >= 0.5)
                        anyOn = true;
                }
            }
        }
        if (hasAnyInModule && ! anyOn)
        {
            for (const char* pid : preferredPair)
                setFullParamValue (pid, 1.0);
        }
    };

    ensureAtLeastOnePanelVisible ({ "itemM", "itemS", "itemI", "itemTp", "itemRms" }, { "itemM", "itemS", "itemTp" });
    ensureAtLeastOnePanelVisible ({ "itemPeak", "itemRms", "itemDrShort", "itemDrInt", "itemCrest", "itemHist" },
                                  { "itemPeak", "itemRms", "itemHist" });
    ensureAtLeastOnePanelVisible ({ "itemGonio", "itemCorr", "itemWidth", "itemBal" }, { "itemGonio", "itemCorr" });
    ensureAtLeastOnePanelVisible ({ "itemRoll", "itemWheel", "itemTuner" }, { "itemRoll", "itemWheel" });
    ensureAtLeastOnePanelVisible ({ "showBpm", "showKey" }, { "showBpm", "showKey" });

    // ---- 4. 保证每次点击「随机」都有肉眼可见的变化（杜绝小选项模块撞到同值无反应）----
    bool anyChanged = false;
    for (const auto& pv : before)
    {
        if (std::abs (getFullParamValue (pv.id) - pv.val) > 1.0e-4)
        {
            anyChanged = true;
            break;
        }
    }
    if (! anyChanged)
    {
        for (const auto& pv : before)
        {
            if (pv.kind == ParamDef::Kind::choice && pv.numChoices >= 2)
            {
                const int nextIdx = (juce::roundToInt (pv.val) + 1) % pv.numChoices;
                setFullParamValue (pv.id, (double) nextIdx);
                break;
            }
            if (pv.kind == ParamDef::Kind::toggle)
            {
                setFullParamValue (pv.id, (pv.val >= 0.5) ? 0.0 : 1.0);
                break;
            }
        }
    }

    onParamChangedByUser = std::move (savedParamChanged);
    onParamGestureEnded  = std::move (savedGestureEnded);

    refreshControlPanel();
    repaint();

    setLastChangedParamCoalesceKey ({});
    setLastChangedParamFocusHint ({});
    setLastChangedParamActionLabel (y2k::tr ("Random"));
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
    setLastChangedParamActionLabel ({});
    if (onParamGestureEnded)
        onParamGestureEnded (*this);
}

bool ModulePanel::toyHitTest (juce::Point<int>, ToyHit&) const
{
    return false;
}

void ModulePanel::toyPoke (const ToyHit&, ToyContext&)
{
}

// 右下角 CPU 小字区域：贴着内容区右下角，宽 74px × 高 12px（留内邊 3px）
juce::Rectangle<int> ModulePanel::getCpuLabelBounds() const
{
    auto c = getContentBounds();
    constexpr int w = 74;
    constexpr int h = 12;
    constexpr int pad = 3;
    return juce::Rectangle<int>(c.getRight()  - w - pad,
                                 c.getBottom() - h - pad,
                                 w, h);
}

void ModulePanel::setCpuLoad (float load01) noexcept
{
    const float pct = juce::jlimit (0.0f, 100.0f, load01 * 100.0f);
    if (std::abs (pct - cpuPercent) < 0.1f)
        return;
    cpuPercent = pct;

    // paintOverChildren 中右下角 "CPU: x.x%" 小字处于禁用态（L2875 早退），
    // 此处不再以 10Hz 标脏 74×12 区域，避免无意义冲刷所有模块的 GlSafeComponentImageCache 与全纹理上传。
    static constexpr bool kDrawModuleCpuOverlay = false;
    if (kDrawModuleCpuOverlay)
        repaint (getCpuLabelBounds());
}

// ----------------------------------------------------------
// 绘制
// ----------------------------------------------------------
juce::Colour ModulePanel::getShellFillColour() const
{
    return PinkXP::face;
}

bool ModulePanel::contentCoversBoundsOpaquely (juce::Rectangle<int> contentBounds) const noexcept
{
    if (PinkXP::isChromaKeySkin() || contentBounds.isEmpty())
        return false;

    return moduleType == ModuleType::systemMonitor
        || moduleType == ModuleType::loudness
        || moduleType == ModuleType::dynamics
        || (moduleType == ModuleType::vuMeter
            && contentBounds.getWidth() >= 40 && contentBounds.getHeight() >= 40);
}

void ModulePanel::paint(juce::Graphics& g)
{
    // ---- 诊断：单模块绘制耗时 ----
    //   paint 跑在消息线程上，任一模块超过 40ms 都会造成肉眼可见的掉帧/卡顿；
    //   与 GL 直渲染卡死区分开（GL 卡死时日志会显示 GL 线程停摆而 paint 正常）。
    const bool diagPaint = y2k::diag::isEnabled();
    const double diagPaintStartMs = diagPaint ? juce::Time::getMillisecondCounterHiRes() : 0.0;
    this->diagPaintStartMs = diagPaintStartMs;
    if (diagPaint)
        y2k::diag::setPhase ("UI:ModulePanel::paint");

#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::PerformanceCounterSystem::instance().markCurrentThreadRole(y2k::perf::ThreadRole::ui, "UI-ModulePaint");
    const auto paintStartNs = y2k::perf::PerformanceCounterSystem::nowNs();
#endif
#if Y2K_ENABLE_FRAME_PERF_LOG
    Y2K_PERF_FRAME_SCOPE (moduleTypeToCStr (moduleType));
#endif

    const auto bounds = getLocalBounds();
    const bool transparentHidden = PinkXP::isTransparentBackdrop()
                                   && ! isBareMode()
                                   && PinkXP::shouldHideModuleChrome (*this);

    const bool framed = ! transparentHidden && ! isPanelChromeHidden();
    const bool liquid = framed && PinkXP::Liquid::enabled();
    if (framed) PinkXP::ModuleGeometry::clipShell (g, bounds);
    const bool metal = framed && PinkXP::Metal::enabled();
    const bool paper = framed && PinkXP::Paper::enabled();
    const bool signal = framed && PinkXP::SignalChrome::enabled();
    const bool wsSwResize = (hostWorkspace_ != nullptr && hostWorkspace_->isExplicitSwResizeActive());
    if (! wsSwResize && chromaState_ != nullptr && chromaState_->liveSpriteBarH != 0)
        chromaState_->clearSprites();

    if (liquid || metal || paper || signal || (framed && PinkXP::Desktop::enabled()))
    {
        const auto plot = getContentBounds();
        const auto shell = getShellFillColour();
        const bool milk = moduleType == ModuleType::milkdrop;
        // Glass lets JUCE paint the parent first. Open only the in-shell
        // region backed by the GPU, keeping all four corners composited.
        if (liquid && ! isSoftwarePaintTarget())
        {
            const bool direct = shell.isTransparent() && ! PinkXP::isTransparentBackdrop();
            const bool embeddedMilk = milk && ! isFloating();
            if (direct || embeddedMilk)
            {
                juce::Graphics::ScopedSaveState state (g);
                g.setColour (juce::Colours::transparentBlack);
                g.getInternalContext().fillRect (plot, true);
                if (direct && ! milk && PinkXP::Liquid::spacious (bounds))
                    g.getInternalContext().fillRect (getTitleBarBounds(), true);
            }
        }
        if (! PinkXP::shouldHideModuleBackplate() && ! shell.isTransparent()
            && (! milk || isFloating() || isSoftwarePaintTarget())
            && ! contentCoversBoundsOpaquely (plot))
        {
            g.setColour (PinkXP::Craft::panelSurfaceColour());
            g.fillRect (plot);
        }
        if (! plot.contains (g.getClipBounds()))
        {
            using PinkXP::Liquid::Glyph;
            const bool showDock = popOutEnabled_ || isFloating_;
            using PinkXP::Liquid::Button;
            const Button settings { hasControlPanel() ? getControlButtonBounds() : juce::Rectangle<int>(),
                                    Glyph::settings, controlButtonHovered_, controlButtonPressed_, controlPanelOpen_ };
            const Button dock { showDock ? getPopOutButtonBounds() : juce::Rectangle<int>(),
                                isFloating_ ? Glyph::dock : Glyph::popOut, popOutButtonHovered_, popOutButtonPressed_ };
            const Button close { getCloseButtonBounds(), Glyph::close, closeButtonHovered, closeButtonPressed };
            const bool dragging = dragMode != DragMode::none || isDraggingFloatingWindow_;
            const auto bar = getTitleBarBounds();
            if (chromaState_ != nullptr)
            {
                auto& state = *chromaState_;
                if (liquid)
                    state.glass.draw (g, bounds, bar, plot, getPosition(), moduleType, titleText, settings, dock, close,
                                      ! PinkXP::isTransparentBackdrop() && shell.isTransparent() && ! milk
                                          && PinkXP::Liquid::spacious (bounds), dragging);
                else if (metal)
                    PinkXP::Metal::drawPanel (g, bounds, bar, plot, moduleType, titleText, settings, dock, close, dragging,
                                              state.glint ? state.glint->pointerX() : -1.f,
                                              state.glint ? state.glint->phase() : 0.f);
                else if (signal)
                    PinkXP::SignalChrome::drawPanel (g, bounds, bar, plot, moduleType, titleText, settings, dock, close, dragging);
                else if (paper)
                {
                    // Sequence numbers belong to the active workspace, never to saved module IDs.
                    int position = 0;
                    if (hostWorkspace_ != nullptr && ! isFloating_ && bar.getWidth() >= PinkXP::ui (150))
                        for (int i = 0; i < hostWorkspace_->getNumModules(); ++i)
                            if (hostWorkspace_->getModule (i) == this)
                            {
                                position = i + 1;
                                break;
                            }
                    PinkXP::Paper::drawPanel (g, bounds, bar, plot, moduleType, position, titleText,
                                               settings, dock, close, dragging);
                }
                else
                {
                    const auto keys = settings.bounds.getUnion (dock.bounds).getUnion (close.bounds);
                    auto textSlot = bar.reduced (PinkXP::ui (5), 0);
                    if (! keys.isEmpty())
                        textSlot.setRight (juce::jmax (textSlot.getX(), keys.getX() - PinkXP::ui (3)));
                    const bool canUseDesktopSprites = (wsSwResize
                                                       && ! PinkXP::Desktop::luna()
                                                       && ! dragging
                                                       && ! bar.isEmpty()
                                                       && ! keys.isEmpty()
                                                       && textSlot.getWidth() >= PinkXP::ui (56)
                                                       && ! settings.hovered && ! settings.down
                                                       && ! dock.hovered && ! dock.down
                                                       && ! close.hovered && ! close.down
                                                       && std::abs ((float) g.getInternalContext().getPhysicalPixelScaleFactor() - 1.0f) < 1.0e-3f);
                    if (canUseDesktopSprites)
                    {
                        PinkXP::Desktop::drawPanel (g, bounds, bar, plot, moduleType, {}, {}, {}, {}, false);

                        const int side = juce::jmin (PinkXP::ui (16), textSlot.getHeight() - 2);
                        if (side >= 6)
                            textSlot.removeFromLeft (side);
                        textSlot.removeFromLeft (PinkXP::ui (4));

                        const juce::uint32 appGen  = PinkXP::getAppearanceGeneration();
                        const juce::uint32 fontGen = PinkXP::getFontGeneration();
                        const juce::uint32 langGen = y2k::i18n::getGeneration();
                        const juce::uint32 flags   = (showDock          ? 1u : 0u)
                                                   | (isFloating_       ? 2u : 0u)
                                                   | (hasControlPanel() ? 4u : 0u)
                                                   | (controlPanelOpen_ ? 8u : 0u);

                        if (! state.liveDesktopBtnsImg.isValid()
                            || state.liveSpriteAppGen  != appGen
                            || state.liveSpriteFontGen != fontGen
                            || state.liveSpriteLangGen != langGen
                            || state.liveSpriteFlags   != flags
                            || state.liveSpriteBarH    != bar.getHeight()
                            || state.liveSpriteBtnsW   != keys.getWidth()
                            || state.liveSpriteBtnsH   != keys.getHeight()
                            || state.liveSpriteTitle   != titleText)
                        {
                            state.liveDesktopBtnsImg = juce::Image (juce::Image::ARGB,
                                                                    juce::jmax (1, keys.getWidth()),
                                                                    juce::jmax (1, keys.getHeight()),
                                                                    true, juce::SoftwareImageType {});
                            {
                                juce::Graphics bg (state.liveDesktopBtnsImg);
                                const auto off = -keys.getPosition();
                                Button sB = settings; if (! sB.bounds.isEmpty()) sB.bounds += off;
                                Button dB = dock;     if (! dB.bounds.isEmpty()) dB.bounds += off;
                                Button cB = close;    if (! cB.bounds.isEmpty()) cB.bounds += off;
                                PinkXP::Desktop::drawAction (bg, sB);
                                PinkXP::Desktop::drawAction (bg, dB);
                                PinkXP::Desktop::drawAction (bg, cB);
                            }

                            const auto shown = y2k::tr (titleText);
                            const auto font  = PinkXP::captionFont (shown, 10.0f);
                            const int  tw    = juce::jmax (8, (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shown, font)) + 6);
                            const int  th    = juce::jmax (8, textSlot.getHeight() + 2);
                            state.liveDesktopTitleImg = juce::Image (juce::Image::ARGB, tw, th, true, juce::SoftwareImageType {});
                            {
                                juce::Graphics tg (state.liveDesktopTitleImg);
                                const juce::Rectangle<int> localText (0, 0, tw - 2, textSlot.getHeight());
                                tg.setColour (juce::Colours::black.withAlpha (0.3f));
                                PinkXP::SymbolGlyphs::drawText (tg, shown, localText.translated (1, 1),
                                                                juce::Justification::centredLeft, font);
                                tg.setColour (juce::Colours::white);
                                PinkXP::SymbolGlyphs::drawText (tg, shown, localText,
                                                                juce::Justification::centredLeft, font);
                            }

                            state.liveSpriteAppGen  = appGen;
                            state.liveSpriteFontGen = fontGen;
                            state.liveSpriteLangGen = langGen;
                            state.liveSpriteFlags   = flags;
                            state.liveSpriteBarH    = bar.getHeight();
                            state.liveSpriteBtnsW   = keys.getWidth();
                            state.liveSpriteBtnsH   = keys.getHeight();
                            state.liveSpriteTitle   = titleText;
                        }

                        if (textSlot.getWidth() > PinkXP::ui (7) && state.liveDesktopTitleImg.isValid())
                        {
                            juce::Graphics::ScopedSaveState ssTxt (g);
                            g.reduceClipRegion (textSlot.withHeight (textSlot.getHeight() + 2));
                            g.drawImageAt (state.liveDesktopTitleImg, textSlot.getX(), textSlot.getY());
                        }
                        if (state.liveDesktopBtnsImg.isValid())
                            g.drawImageAt (state.liveDesktopBtnsImg, keys.getX(), keys.getY());
                    }
                    else
                    {
                        PinkXP::Desktop::drawPanel (g, bounds, bar, plot, moduleType, titleText, settings, dock, close, dragging);
                    }
                }
            }
        }
    }
    else if (framed)
    {
        if (PinkXP::Millennium::enabled())
        {
            const auto plot = getContentBounds();
            const auto shell = getShellFillColour();
            const bool milk = moduleType == ModuleType::milkdrop && ! isFloating();
            // The parent was drawn into the rounded corners. Clear just the live GL
            // viewport before compositing the shell. Snapshots use the CPU surface.
            if (! isSoftwarePaintTarget() && (milk || (shell.isTransparent() && ! PinkXP::isTransparentBackdrop())))
            {
                juce::Graphics::ScopedSaveState restore (g);
                g.setColour (juce::Colours::transparentBlack);
                g.getInternalContext().fillRect (plot, true);
            }
            else if (! PinkXP::shouldHideModuleBackplate() && ! shell.isTransparent() && ! contentCoversBoundsOpaquely (plot))
            {
                g.setColour (shell);
                g.fillRect (plot);
            }
            if (! plot.contains (g.getClipBounds()))
            {
                PinkXP::Millennium::drawShell (g, bounds, getTitleBarBounds(), plot, (int) moduleType);
            }
        }
        else
        {
            // 1. 像素凸起窗口外壳
            //   v2.9.3：填充色走 getShellFillColour() 钩子 —— GL 直渲染模块返回
            //   transparentBlack，内容区透明以透出 FBO 0 的 GL 内容（边框/标题栏不变）。
            //   v2.9.5：透明外壳改为"face 填充（挖掉 contentBounds）+ 仅边框"——
            //   透明填充会让标题栏/分割线与内容区之间的缝隙行透出 FBO 0（抬头下方
            //   1px 透底），face 兜底后 canvas 外所有像素都不透明；canvas 区域由
            //   paintContent 的挖洞分支保持透明。
            if (getShellFillColour().isTransparent())
            {
                g.setColour (PinkXP::face);
                {
                    juce::Graphics::ScopedSaveState ss (g);
                    g.excludeClipRegion (getContentBounds());
                    g.fillRect (bounds);
                }
                PinkXP::drawRaisedFrame (g, bounds);
            }
            else
            {
                // 非抠像/透明模式下，以下 4 个纯 CPU 模块的 paintContent() 会用不透明底板/静态层
                // 100% 覆写整个 contentBounds；跳过/挖除 contentBounds 可避免 Chrome/Modern/Glass
                // 整面积渐变重绘（如 2000×1000 SystemMonitor 省 11~22ms/帧），像素输出 100% 一致。
                const auto contentBounds = getContentBounds();
                const bool opaqueContentCovers = contentCoversBoundsOpaquely (contentBounds);

                if (opaqueContentCovers)
                {
                    if (! contentBounds.contains (g.getClipBounds()))
                    {
                        juce::Graphics::ScopedSaveState ss (g);
                        g.excludeClipRegion (contentBounds);
                        PinkXP::drawRaised (g, bounds, getShellFillColour());
                    }
                }
                else
                {
                    PinkXP::drawRaised (g, bounds, getShellFillColour());
                }
            }
        }

        auto tb = getTitleBarBounds();
        if (g.clipRegionIntersects (tb.withHeight (tb.getHeight() + 1)))
        {
            const bool device = PinkXP::Millennium::enabled();
            juce::Graphics::ScopedSaveState captionState (g);
            const auto rimStyle = PinkXP::getCurrentSkin();
    if ((rimStyle == PinkXP::SkinId::flipPhone || PinkXP::hasTrioDisplayRim (rimStyle))
                || PinkXP::getCurrentSkin() == PinkXP::SkinId::airPop)
                g.reduceClipRegion (PinkXP::ModuleGeometry::outline (bounds,
                    PinkXP::ModuleGeometry::radius (PinkXP::getCurrentSkin(), bounds), 2.f));
            if (device)
            {
                const int actions = 1 + int (hasControlPanel()) + int (popOutEnabled_ || isFloating_);
                PinkXP::Millennium::drawModuleCaption (g, tb, titleText, 12.0f, moduleType, 10 + actions * 18);
            }
            else
            {
                const auto firstButton = hasControlPanel() ? getControlButtonBounds()
                    : (popOutEnabled_ || isFloating_) ? getPopOutButtonBounds() : getCloseButtonBounds();
                PinkXP::drawPinkTitleBar (g, tb, titleText, 12.0f, &moduleType,
                                          firstButton.getX() - PinkXP::ui (2));
            }

            // 标题栏下沿分割线（凸出边框外 1px；霓虹风格下是灯管亮色，让光漏进内容区）
            g.setColour (PinkXP::titleBarDividerColour());
            if (! PinkXP::Millennium::enabled()) g.fillRect (tb.getX(), tb.getBottom(), tb.getWidth(), 1);

            const auto titleFrameStyle = PinkXP::getSkinTokens().frameStyle;
            const bool useCraftTitleBtns = (device || titleFrameStyle == PinkXP::FrameStyle::machinedChrome
                                            || titleFrameStyle == PinkXP::FrameStyle::frostedGlass
                                            || titleFrameStyle == PinkXP::FrameStyle::neonTube
                                            || titleFrameStyle == PinkXP::FrameStyle::crtPhosphor);
            auto resolveCraftTitleFill = [&] (bool pressed, bool active) -> juce::Colour
            {
                if (device)
                {
                    if (pressed || active) return PinkXP::sel;
                    const auto skin = PinkXP::getCurrentSkin();
                    return skin == PinkXP::SkinId::miniDV || skin == PinkXP::SkinId::redline
                        ? PinkXP::face.interpolatedWith (juce::Colours::black, .69f) : PinkXP::btnFace;
                }
                if (titleFrameStyle == PinkXP::FrameStyle::machinedChrome)
                    return (pressed || active) ? PinkXP::pink100 : PinkXP::btnFace;
                if (titleFrameStyle == PinkXP::FrameStyle::crtPhosphor)
                    return (pressed || active) ? PinkXP::sel : PinkXP::btnFace;
                if (titleFrameStyle == PinkXP::FrameStyle::neonTube)
                {
                    if (pressed || active) return PinkXP::sel;
                    return (PinkXP::face.getPerceivedBrightness() < 0.45f)
                               ? PinkXP::face.interpolatedWith (juce::Colours::black, 0.26f)
                               : PinkXP::btnFace;
                }
                // frostedGlass：半透明晶透胶囊按钮
                return pressed ? PinkXP::sel : PinkXP::btnFace;
            };

            // 3. 关闭按钮（×）—— 统一走 PinkXP::drawTitleBarCloseButton
            PinkXP::drawTitleBarCloseButton (g, getCloseButtonBounds(),
                                             closeButtonHovered, closeButtonPressed);

            // 3.5. 弹出/停靠按钮（仅在 Standalone 模式或已处于浮动态时绘制）
            if (popOutEnabled_ || isFloating_)
            {
                PinkXP::drawTitleBarIconButton (g, getPopOutButtonBounds(),
                                                isFloating_ ? "=" : "-",
                                                popOutButtonHovered_, popOutButtonPressed_, false,
                                                11.0f, 0, -1);
            }

            // 3.6. 控制面板（齿轮）按钮：仅声明了控制面板的模块显示
            if (hasControlPanel())
            {
                auto ctl = getControlButtonBounds();
                const bool down = controlButtonPressed_ || controlPanelOpen_;
                juce::Colour ctlFill = down ? PinkXP::pink100 : PinkXP::btnFace;
                if (useCraftTitleBtns)
                {
                    ctlFill = resolveCraftTitleFill (controlButtonPressed_, controlPanelOpen_);
                    const auto st = controlButtonPressed_ ? PinkXP::ControlState::pressed
                                  : controlPanelOpen_     ? PinkXP::ControlState::active
                                  : controlButtonHovered_ ? PinkXP::ControlState::hover
                                                          : PinkXP::ControlState::normal;
                    PinkXP::Craft::drawControlChrome (g, ctl, ctlFill, st);
                }
                else if (down)
                    PinkXP::drawPressed (g, ctl, PinkXP::pink100);
                else
                    PinkXP::drawRaised (g, ctl, controlButtonHovered_ ? PinkXP::pink200 : PinkXP::btnFace);

                if (device)
                {
                    const int side = juce::jlimit (9, 16, ctl.getWidth() - 4);
                    auto icon = ctl.withSizeKeepingCentre (side, side);
                    if (controlButtonPressed_) icon.translate (1, 1);
                    PinkXP::Millennium::drawGlyph (g, icon, PinkXP::Millennium::Glyph::settings,
                                                   PinkXP::readableInkOn (ctlFill), PinkXP::Millennium::edgeInk (ctlFill));
                }
                else
                {
                    auto icon = ctl.toFloat().reduced (3.0f);
                    if (down) icon.translate (1.0f, 1.0f);
                    drawGearIcon (g, icon,
                                  useCraftTitleBtns ? PinkXP::readableInkOn (ctlFill) : PinkXP::ink,
                                  ctlFill);
                }
            }
        } // 标题栏区域
    } // ! transparentHidden && ! isPanelChromeHidden()
    else if (meterOnlyMode_ && ! transparentHidden && ! usesCustomFramelessChrome()
             && ! getShellFillColour().isTransparent())
    {
        // 纯仪表隐藏态：跳过 2px 外框与标题栏，但为非全覆写 CPU 模块的边缘留白打底，
        // 避免 isOpaque()==true 时内容内缩留白（如 2-4px padding）出现未初始化噪点。
        const bool opaqueContentCovers = ! PinkXP::isChromaKeySkin()
            && (moduleType == ModuleType::systemMonitor
                || moduleType == ModuleType::loudness
                || moduleType == ModuleType::dynamics
                || (moduleType == ModuleType::vuMeter
                    && bounds.getWidth() >= 40 && bounds.getHeight() >= 40));
        if (! opaqueContentCovers)
        {
            if (PinkXP::isGreenScreenBackdrop())
                g.setColour (PinkXP::chromaKeyGreen());
            else
                g.setColour (PinkXP::content);
            g.fillRect (bounds);
        }
    }

    // 4. 内容区（默认白底凹陷，子类可覆盖 paintContent 重绘）
    auto content = getContentBounds();
    if (content.getWidth() > 0 && content.getHeight() > 0
        && g.clipRegionIntersects (content))
        paintContent (g, content);

    // 注意：CPU 小字放到 paintOverChildren() 里绘制，确保处在所有子组件之上
    // （避免填满内容区的子组件把 paint() 绘制的文字遮挡）

#if Y2K_ENABLE_PERF_COUNTERS
    const auto paintEndNs = y2k::perf::PerformanceCounterSystem::nowNs();
    y2k::perf::PerformanceCounterSystem::instance().recordUiModulePaint((int) moduleType,
                                                                         paintEndNs - paintStartNs);

    const auto areaAll = juce::jmax(1, getWidth() * getHeight());
    double dirtyRatio = 1.0;
    if (pendingAreaRepaint && ! pendingRepaintArea.isEmpty())
    {
        const auto dirtyArea = juce::jmax(1, pendingRepaintArea.getWidth() * pendingRepaintArea.getHeight());
        dirtyRatio = juce::jlimit(0.0, 1.0, (double) dirtyArea / (double) areaAll);
    }
    y2k::perf::PerformanceCounterSystem::instance().recordUiDirtyAreaSample((int) moduleType, dirtyRatio);

    y2k::perf::PerformanceCounterSystem::instance().recordDuration(
        y2k::perf::FunctionId::uiModulePanelPaint,
        y2k::perf::Partition::uiRendering,
        y2k::perf::ThreadRole::ui,
        paintEndNs - paintStartNs,
        0);
#endif

    if (diagPaint)
    {
        const double elapsedMs = juce::Time::getMillisecondCounterHiRes() - diagPaintStartMs;
        if (elapsedMs > 40.0)
            Y2K_DIAG ("SLOW", "ModulePanel::paint " + moduleTypeToString (moduleType)
                                  + " " + juce::String (elapsedMs, 1) + "ms");
    }
}

void ModulePanel::paintOverChildren(juce::Graphics& g)
{
    // 诊断：paint() 起点 → 子组件绘制完毕（本函数入口）的耗时累计
    if (diagPaintStartMs > 0.0)
    {
        diagPaintMsAccum += juce::Time::getMillisecondCounterHiRes() - diagPaintStartMs;
        diagPaintStartMs = 0.0;
    }

    // 诊断：组件层真正被合成的次数（与 GL 出帧数对比，即可判断"合成饥饿"）
    ++diagPaints;

    // Hover and drag overlays must respect the same silhouette as the frame.
    // A hidden green-screen shell needs an unmasked final pass. Otherwise the
    // key colour blends with the anti-aliased case at the outer corners.
    if (! isPanelChromeHidden() && moduleType != ModuleType::virtuPet
        && ! (PinkXP::isChromaKeySkin() && PinkXP::shouldHideModuleChrome (*this)))
        PinkXP::ModuleGeometry::clipShell (g, getLocalBounds());

    // 重绘合并标记在这里统一清理：
    // 某些模块（如 VirtuPet）会重写 paint()，导致 ModulePanel::paint() 不一定执行；
    // 若仅在 paint() 里清理，pendingFullRepaint 可能长期为 true，后续 repaint 全被合并掉。
    pendingFullRepaint = false;
    pendingAreaRepaint = false;
    pendingRepaintArea = {};
    pendingRepaintStampMs = 0;

    // Toybox：模块内 actor 绘制（插在标志清零之后、早退 return 之前，§R5）
    //   设置抽屉是子组件，而 paintOverChildren 画在所有子组件之上 —— 不排除抽屉
    //   区域的话，点模块产生的 emoji / 粒子会盖住设置界面。抽屉打开时把这块裁掉，
    //   actor 进入抽屉范围就"钻到面板后面"。
    if (toyState != nullptr && ! paintsToyOverlayInChildView())
    {
        const auto drawer = getControlDrawerBounds();
        if (drawer.isEmpty())
        {
            toyState->paint (g);
        }
        else
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.excludeClipRegion (drawer);
            toyState->paint (g);
        }
    }

    const auto rimStyle = PinkXP::getCurrentSkin();
    if ((rimStyle == PinkXP::SkinId::flipPhone || PinkXP::hasTrioDisplayRim (rimStyle))
        && ! isPanelChromeHidden() && moduleType != ModuleType::virtuPet
        && ! PinkXP::shouldHideModuleBackplate() && ! PinkXP::shouldHideModuleChrome (*this))
    {
        if (rimStyle == PinkXP::SkinId::flipPhone)
            PinkXP::Millennium::drawPhoneDisplayRim (g, getLocalBounds(), getContentBounds());
        else
            PinkXP::Millennium::drawTrioDisplayRim (g, getLocalBounds(), getContentBounds());
    }

    // 绿幕：未悬停时把外壳（标题栏 / 边框 / 按钮 / 控件条 / 抽屉）整块盖成纯绿，
    //   只留 getChromaKeyCanvas() 返回的数据画布（不支持的模块返回空 = 整块纯绿）。
    //   透明模式下严禁刷绿（外壳已在 paint() 中跳过，保持 alpha=0）；
    //   VirtuPet 自身无外壳并在 VirtuPetModule::paint 内隐藏 HUD/聚焦框，不盖纯绿以免遮住宠物精灵。
    if (PinkXP::isGreenScreenBackdrop() && ! isBareMode()
        && moduleType != ModuleType::virtuPet && ! usesCustomFramelessChrome()
        && PinkXP::shouldHideModuleChrome (*this))
    {
        const auto green = PinkXP::chromaKeyGreen();
        {
            juce::Graphics::ScopedSaveState ss (g);
            const auto keep = getChromaKeyCanvas();
            if (! keep.isEmpty())
                g.excludeClipRegion (keep);
            g.setColour (green);
            g.fillRect (getLocalBounds());
        }

        const auto drawer = getControlDrawerBounds();
        if (! drawer.isEmpty())
        {
            g.setColour (green);
            g.fillRect (drawer);
        }
    }

    // 右下角 CPU 占用提示文字：暂时屏蔽（不再做视觉展示，但保留
    //   setCpuLoad / getCpuLabelBounds 等 API，方便后续测试时重新开启）
    juce::ignoreUnused (g);
    return;

    // 右下角 CPU 小字（方便定位卡顿原因）—— 所有模块共享同一个 Processor
    // CPU 占比；显示 1 位小数；系统默认字体 + 亮红色。
    auto content = getContentBounds();
    if (content.getWidth() <= 0 || content.getHeight() <= 0) return;

    auto cpuBox = getCpuLabelBounds();
    if (! content.contains (cpuBox)) return;

    const auto txt = juce::String ("CPU: ")
                         + juce::String (cpuPercent, 1)
                         + "%";

    // 显式锁定系统字体，10pt，bold（避免未锁定占位字体引发跨皮肤排版缓存串扰）
    g.setFont (PinkXP::getNoteFont (10.0f, juce::Font::bold));

    // 先画一层 65% 黑色阴影（文字下方 1px），保证在亮红不够醒目的背景上也能读
    g.setColour (juce::Colours::black.withAlpha (0.65f));
    g.drawText (y2k::tr (txt), cpuBox.translated (1, 1), juce::Justification::centredRight, false);

    // CPU 颜色：0% 深暗红 → 9% 及以上 纯亮红，线性插值
    //   · 低负载时字色偏暗，避免满屏都是亮红看不出差异
    //   · 9% 作为阈值：常规空载本机在 2–5% 附近，9% 以上代表有显著负载
    const float t = juce::jlimit (0.0f, 1.0f, cpuPercent / 9.0f);

    // 起点（t=0）：深暗红 #6E0000（亮度低、但仍能看出是红系）
    // 终点（t=1）：纯亮红 juce::Colours::red (#FF0000)
    const juce::Colour coldRed { (juce::uint8) 0x6E, (juce::uint8) 0x00, (juce::uint8) 0x00 };
    const juce::Colour hotRed  = juce::Colours::red;
    const auto fg = coldRed.interpolatedWith (hotRed, t);

    g.setColour (fg);
    g.drawText (y2k::tr (txt), cpuBox, juce::Justification::centredRight, false);
}

void ModulePanel::paintContent(juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    if (PinkXP::isTransparentBackdrop() && ! PinkXP::isChromaRevealed (*this))
        return;
    PinkXP::drawSunken(g, contentBounds, PinkXP::content);
}

ModulePanel::DiagPaintCounters ModulePanel::diagTakePaintCounters() noexcept
{
    DiagPaintCounters c;
    c.paints    = diagPaints;
    c.issued    = diagIssued;
    c.coalesced = diagCoalesced;
    c.skipped   = diagSkipped;
    c.paintMs   = diagPaintMsAccum;

    diagPaints = diagIssued = diagCoalesced = diagSkipped = 0;
    diagPaintMsAccum = 0.0;
    return c;
}

void ModulePanel::resetRepaintCoalescing() noexcept
{
    pendingFullRepaint = false;
    pendingAreaRepaint = false;
    pendingRepaintArea = {};
    pendingRepaintStampMs = 0;
}

void ModulePanel::forceRepaintImmediate()
{
    resetRepaintCoalescing();
    juce::Component::repaint();
}

void ModulePanel::repaint()
{
    if (! isVisuallyActiveInWorkspace())
    {
        ++diagSkipped;
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintSkippedInvisible((int) moduleType);
        y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintDroppedOffscreen((int) moduleType);
#endif
        return;
    }

    // 合并守卫 + 自愈：
    //   正常情况下上一次 repaint 会在几十毫秒内被 paint()/paintOverChildren() 消费，
    //   标记随之清零。但如果那次 damage 被 JUCE 丢弃了（窗口最小化/恢复、被完全
    //   遮挡、DPI 切换、移动窗口跨屏……），标记会**永久**停在 true，之后这个模块
    //   所有 repaint() 都被合并掉 → 该矩形内再也不会重新合成组件层。
    //   由于 GL 内容（Milkdrop 视频 / GL 直渲染模块）每帧都会覆盖后缓冲，而组件层
    //   不再重合成，视觉上就变成"GL 永远压在所有组件之上、图片和其他模块盖不住"。
    //   → 超时 120ms 仍未消费就强制再发一次，避免永久卡死。
    const auto stampNow = juce::Time::getMillisecondCounter();
    if (pendingFullRepaint && stampNow - pendingRepaintStampMs < 120)
    {
        ++diagCoalesced;
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintCoalesced((int) moduleType);
#endif
        return;
    }

#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintRequest((int) moduleType);
#endif
    ++diagIssued;
    pendingFullRepaint = true;
    pendingAreaRepaint = false;
    pendingRepaintArea = getLocalBounds();
    pendingRepaintStampMs = stampNow;
    juce::Component::repaint();
}

void ModulePanel::repaint(juce::Rectangle<int> area)
{
    if (! isVisuallyActiveInWorkspace())
    {
        ++diagSkipped;
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintSkippedInvisible((int) moduleType);
        y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintDroppedOffscreen((int) moduleType);
#endif
        return;
    }

    if (area.isEmpty())
        return;

    area = area.getIntersection(getLocalBounds());
    if (area.isEmpty())
        return;

    const auto stampNow = juce::Time::getMillisecondCounter();

    if (pendingFullRepaint && stampNow - pendingRepaintStampMs < 120)
    {
        ++diagCoalesced;
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintCoalesced((int) moduleType);
#endif
        return;
    }

    if (pendingAreaRepaint && stampNow - pendingRepaintStampMs < 120)
    {
        if (pendingRepaintArea.contains (area))
        {
            ++diagCoalesced;
#if Y2K_ENABLE_PERF_COUNTERS
            y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintCoalesced((int) moduleType);
#endif
            return;
        }
        // Only merge into pendingRepaintArea when the union introduces zero unsubmitted gap pixels
        // (i.e. area is a superset, or shares an exact axis span and touches/overlaps).
        // Disjoint sub-rects (e.g. left/right ToyFX surfers) replace pendingRepaintArea so a subsequent
        // middle sub-rect in the same frame is never falsely skipped by contains().
        const bool exactColinearMerge =
            area.contains (pendingRepaintArea)
            || (pendingRepaintArea.getX() == area.getX()
                && pendingRepaintArea.getRight() == area.getRight()
                && pendingRepaintArea.expanded (0, 1).intersects (area))
            || (pendingRepaintArea.getY() == area.getY()
                && pendingRepaintArea.getBottom() == area.getBottom()
                && pendingRepaintArea.expanded (1, 0).intersects (area));
        pendingRepaintArea = exactColinearMerge ? pendingRepaintArea.getUnion (area) : area;
        ++diagIssued;
#if Y2K_ENABLE_PERF_COUNTERS
        y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintCoalesced((int) moduleType);
#endif
        juce::Component::repaint(area);
        return;
    }

#if Y2K_ENABLE_PERF_COUNTERS
    y2k::perf::PerformanceCounterSystem::instance().recordUiRepaintRequest((int) moduleType);
#endif
    ++diagIssued;
    pendingAreaRepaint = true;
    pendingRepaintArea = area;
    pendingRepaintStampMs = stampNow;
    juce::Component::repaint(area);
}

juce::Rectangle<int> ModulePanel::getFrameRepaintBounds()
{
    return getContentBounds();
}

void ModulePanel::repaintFrameContent()
{
    // 浮动态：整帧内容都要在消息线程上软件重绘 → 与悬停重绘共享限流预算
    if (floatingRepaintThrottled())
        return;

    const auto area = getFrameRepaintBounds();
    if (area.isEmpty())
        repaint();
    else
        repaint (area);
}

void ModulePanel::repaintHover (juce::Rectangle<int> area)
{
    if (area.isEmpty())
        return;

    // 鼠标事件（高回报率鼠标悬停 / 拖拽）频率远高于显示器刷新率：
    //   软件浮动态按 floatingRepaintHz 限流，嵌入态 / GL 浮动态按 16ms (~60Hz) 限流并补齐尾帧，
    //   与 floatingRepaintThrottled() 完全解耦，不干扰逐帧内容刷新。
    if (! hoverRepaintThrottled())
    {
        repaint (area);
        return;
    }

    // 被限流掉的这一帧不能丢：累积区域，等节流窗口结束补一次 —— 否则鼠标
    //   快速拖拽后停住时，标尺会定格在上一帧的位置（最后一次事件被丢弃）。
    pendingHoverArea_ = pendingHoverArea_.getUnion (area);
    if (hoverCatchUpScheduled_)
        return;

    hoverCatchUpScheduled_ = true;
    juce::Component::SafePointer<ModulePanel> safeThis (this);
    const bool softFloating = isFloating_ && ! floatingGlHosted_;
    const int delayMs = softFloating
        ? juce::jmax (1, 1000 / juce::jmax (1, floatingRepaintHz))
        : 16;

    juce::Timer::callAfterDelay (delayMs, [safeThis]() mutable
    {
        if (auto* p = safeThis.getComponent())
        {
            p->hoverCatchUpScheduled_ = false;
            const auto pending = p->pendingHoverArea_;
            p->pendingHoverArea_ = {};
            if (! pending.isEmpty())
                p->repaint (pending);
        }
    });
}

bool ModulePanel::hoverRepaintThrottled() noexcept
{
    const bool softFloating = isFloating_ && ! floatingGlHosted_;
    const auto minGapMs = (juce::uint32) (softFloating
        ? juce::jmax (1, 1000 / juce::jmax (1, floatingRepaintHz))
        : 16);

    const auto now = juce::Time::getMillisecondCounter();
    if (lastHoverRepaintMs_ != 0 && now - lastHoverRepaintMs_ < minGapMs)
        return true;

    lastHoverRepaintMs_ = juce::jmax ((juce::uint32) 1, now);
    return false;
}

bool ModulePanel::floatingRepaintThrottled() noexcept
{
    if (! isFloating_ || floatingGlHosted_)
        return false;

    const auto now = juce::Time::getMillisecondCounter();
    // 预留 3 ms 整数毫秒容差（如 60 Hz 周期 16.67 ms 在 getMillisecondCounter 中可能落为 15–16 ms），
    //   防止与 VBlank 节拍打拍导致隔帧掉成 30 FPS。
    const int  rawGapMs = juce::jmax (1, 1000 / juce::jmax (1, floatingRepaintHz));
    const auto minGapMs = (juce::uint32) juce::jmax (1, rawGapMs - 3);

    if (lastFloatingRepaintMs != 0 && now - lastFloatingRepaintMs < minGapMs)
        return true;

    lastFloatingRepaintMs = juce::jmax ((juce::uint32) 1, now);
    return false;
}

void ModulePanel::resized()
{
    layoutContent(getContentBounds());
    layoutControlDrawer();
    syncAltDragShieldOrderAndBounds();
}

void ModulePanel::moved()
{
    if (controlPanelOpen_ && controlDrawer_ != nullptr && ! controlDrawer_->hasUserMoved())
        layoutControlDrawer();
}

void ModulePanel::parentHierarchyChanged()
{
    hostWorkspace_ = dynamic_cast<ModuleWorkspace*> (getParentComponent());
    // 面板在 workspace ↔ FloatingModuleWindow 间重新挂载时，旧父容器上记录的
    //   pendingFullRepaint 永远不会被旧父容器的 paintOverChildren 消费；
    //   若不清零，接下来 120ms（~7 帧）内所有 repaint 都会被合并守卫静默吞掉。
    resetRepaintCoalescing();
}

void ModulePanel::childrenChanged()
{
    syncAltDragShieldOrderAndBounds();
}

void ModulePanel::syncAltDragShieldOrderAndBounds()
{
    if (altDragShield_ == nullptr || reorderingAltDragShield_)
        return;

    const auto local = getLocalBounds();
    if (altDragShield_->getBounds() != local)
        altDragShield_->setBounds (local);

    const int numChildren = getNumChildComponents();
    if (numChildren <= 1)
        return;

    // 保持 AltDragShield 位于全部常规内容子组件（按钮、滑块、TextEditor、GLView）之上，
    //   但始终低于内嵌控制抽屉（Tier 3）与当前模态子对话框（如 MilkDrop 弹窗）。
    int firstOverlayIdx = -1;
    juce::Component* firstOverlay = nullptr;
    for (int i = 0; i < numChildren; ++i)
    {
        auto* ch = getChildComponent (i);
        if (ch == nullptr || ch == altDragShield_.get())
            continue;
        const bool keepAboveShield = (controlDrawer_ != nullptr && ch == controlDrawer_.get())
                                     || ch->isCurrentlyModal (false);
        if (keepAboveShield)
        {
            firstOverlayIdx = i;
            firstOverlay    = ch;
            break;
        }
    }

    const int curIndex = getIndexOfChildComponent (altDragShield_.get());
    if (curIndex < 0)
        return;

    if (firstOverlay == nullptr)
    {
        if (curIndex != numChildren - 1)
        {
            const juce::ScopedValueSetter<bool> guard (reorderingAltDragShield_, true);
            altDragShield_->toFront (false);
        }
    }
    else if (curIndex != firstOverlayIdx - 1)
    {
        const juce::ScopedValueSetter<bool> guard (reorderingAltDragShield_, true);
        altDragShield_->toBehind (firstOverlay);
    }
}

void ModulePanel::clearTitleButtonHoverStates()
{
    if (closeButtonHovered)
    {
        closeButtonHovered = false;
        repaint (getCloseButtonBounds());
    }
    if (popOutButtonHovered_)
    {
        popOutButtonHovered_ = false;
        if (popOutEnabled_ || isFloating_)
            repaint (getPopOutButtonBounds());
    }
    if (controlButtonHovered_)
    {
        controlButtonHovered_ = false;
        if (hasControlPanel())
            repaint (getControlButtonBounds());
    }
}

void ModulePanel::startMoveDragSession (const juce::MouseEvent& panelEvent, bool fromAltDrag)
{
    if (isFloating_)
    {
        if (auto* topLevel = getTopLevelComponent())
        {
            floatingDragStartHostBounds_ = topLevel->getBounds();
            floatingDragMoved_           = false;
            floatingWindowDragger_.startDraggingComponent (
                topLevel, panelEvent.getEventRelativeTo (topLevel));
            isDraggingFloatingWindow_ = true;
            altMoveDragging_          = fromAltDrag;
            if (fromAltDrag)
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }
        return;
    }

    dragMode               = DragMode::move;
    resizeEdge             = Edge::none;
    dragStartMouse         = panelEvent.getEventRelativeTo (getParentComponent()).getPosition();
    dragStartBounds        = getBounds();
    dragGrabOffsetInPanel_ = panelEvent.getPosition();
    altMoveDragging_       = fromAltDrag;
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
}

void ModulePanel::beginAltMoveDrag (const juce::MouseEvent& panelEvent)
{
    bringModuleToFront();

    if (isLayoutLockedInHost())
        return;

    clearTitleButtonHoverStates();
    startMoveDragSession (panelEvent, /*fromAltDrag=*/ true);
}

// ----------------------------------------------------------
// 鼠标事件：拖拽移动 / 边缘缩放 / 关闭按钮
// ----------------------------------------------------------
ModulePanel::Edge ModulePanel::detectEdge(juce::Point<int> pos) const
{
    const int hot = PinkXP::ui(edgeHotSize);
    const bool nearLeft   = pos.x < hot;
    const bool nearRight  = pos.x >= getWidth()  - hot;
    const bool nearTop    = pos.y < hot;
    const bool nearBottom = pos.y >= getHeight() - hot;

    // 角优先于边（四角同时命中两条边）
    if (nearLeft  && nearTop)    return Edge::topLeft;
    if (nearRight && nearTop)    return Edge::topRight;
    if (nearLeft  && nearBottom) return Edge::bottomLeft;
    if (nearRight && nearBottom) return Edge::bottomRight;
    if (nearLeft)                return Edge::left;
    if (nearRight)               return Edge::right;
    if (nearTop)                 return Edge::top;
    if (nearBottom)              return Edge::bottom;
    return Edge::none;
}

void ModulePanel::updateCursorFor(Edge e)
{
    switch (e)
    {
        case Edge::left:
        case Edge::right:        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);         break;
        case Edge::top:
        case Edge::bottom:       setMouseCursor(juce::MouseCursor::UpDownResizeCursor);            break;
        case Edge::topLeft:      setMouseCursor(juce::MouseCursor::TopLeftCornerResizeCursor);     break;
        case Edge::bottomRight:  setMouseCursor(juce::MouseCursor::BottomRightCornerResizeCursor); break;
        case Edge::topRight:     setMouseCursor(juce::MouseCursor::TopRightCornerResizeCursor);    break;
        case Edge::bottomLeft:   setMouseCursor(juce::MouseCursor::BottomLeftCornerResizeCursor);  break;
        default:                 setMouseCursor(juce::MouseCursor::NormalCursor);                  break;
    }
}

void ModulePanel::mouseEnter(const juce::MouseEvent& e)
{
    mouseMove(e);
}

void ModulePanel::mouseExit(const juce::MouseEvent&)
{
    auto* st = chromaState_.get();
    if (PinkXP::Metal::enabled() && st != nullptr)
        if (auto& glint = st->glint) glint->leave();
    if (PinkXP::Liquid::enabled() && ! isPanelChromeHidden() && st != nullptr && st->glass.pointerX != -1)
    {
        st->glass.pointerX = -1;
        repaint (getTitleBarBounds());
    }
    const bool hadCloseHover = closeButtonHovered;
    const bool hadPopHover   = popOutButtonHovered_;
    const bool hadCtlHover   = controlButtonHovered_;
    closeButtonHovered    = false;
    popOutButtonHovered_  = false;
    controlButtonHovered_ = false;
    setMouseCursor(juce::MouseCursor::NormalCursor);
    if (hadCloseHover)
        repaint(getCloseButtonBounds());
    if (hadPopHover && (popOutEnabled_ || isFloating_))
        repaint(getPopOutButtonBounds());
    if (hadCtlHover && hasControlPanel())
        repaint(getControlButtonBounds());
}

void ModulePanel::mouseMove(const juce::MouseEvent& e)
{
    if (PinkXP::Metal::enabled() && chromaState_ != nullptr)
        PinkXP::Metal::Glint::track (chromaState_->glint, *this, getTitleBarBounds(), e.getPosition());
    if (PinkXP::Liquid::enabled() && ! isPanelChromeHidden() && chromaState_ != nullptr)
    {
        auto& x = chromaState_->glass.pointerX;
        const auto tb = getTitleBarBounds();
        const int next = tb.contains (e.getPosition()) ? e.x : -1;
        if (next != x)
        {
            x = next;
            repaintHover (tb);
        }
    }
    // 锁定态或纯仪表隐藏态：不展示 resize 光标，也不展示标题栏按钮 hover。
    const bool locked = isLayoutLockedInHost() || meterOnlyMode_;

    if (isPanelChromeHidden())
    {
        clearTitleButtonHoverStates();
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    // 按住 Alt 悬停时提示整块可拖动（与拖动抬头等价），屏蔽按钮高亮与边缘缩放光标
    if (e.mods.isAltDown() && ! locked)
    {
        clearTitleButtonHoverStates();
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        return;
    }

    // 关闭按钮悬浮：锁定态下一律不高亮（确保与"不可点"视觉一致）
    const bool hovered = (! locked) && getCloseButtonBounds().contains(e.getPosition());
    if (hovered != closeButtonHovered)
    {
        closeButtonHovered = hovered;
        repaint(getCloseButtonBounds());
    }

    // 弹出按钮悬浮
    const bool popShow = (popOutEnabled_ || isFloating_);
    bool popHovered = false;
    if (popShow && ! locked)
    {
        popHovered = getPopOutButtonBounds().contains(e.getPosition());
        if (popHovered != popOutButtonHovered_)
        {
            popOutButtonHovered_ = popHovered;
            repaint(getPopOutButtonBounds());
        }
    }

    // 控制按钮悬浮（控制面板不是布局操作：锁定态下也可用）
    bool ctlHovered = false;
    if (hasControlPanel())
    {
        ctlHovered = getControlButtonBounds().contains(e.getPosition());
        if (ctlHovered != controlButtonHovered_)
        {
            controlButtonHovered_ = ctlHovered;
            repaint(getControlButtonBounds());
        }
    }

    // 边缘缩放 cursor（锁定态下不变光标；浮动态下也不启用模块自身 resize —— 由窗口边框处理）
    if (locked || isFloating_)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    if (!hovered && !popHovered && !ctlHovered)
        updateCursorFor(detectEdge(e.getPosition()));
    else
        setMouseCursor(juce::MouseCursor::NormalCursor);
}

bool ModulePanel::isLayoutLockedInHost() const noexcept
{
    if (floatingLayoutLocked_)
        return true;
    return hostWorkspace_ != nullptr && hostWorkspace_->isLayoutLocked();
}

bool ModulePanel::isResizeEdgePoint (juce::Point<int> localPos) const noexcept
{
    if (isPanelChromeHidden() || isFloating_ || isLayoutLockedInHost())
        return false;
    if (hasControlPanel() && getControlButtonBounds().contains (localPos))
        return false;
    if (getCloseButtonBounds().contains (localPos))
        return false;
    if (popOutEnabled_ && getPopOutButtonBounds().contains (localPos))
        return false;
    return detectEdge (localPos) != Edge::none;
}

bool ModulePanel::isPanelChromePointerActive() const noexcept
{
    return dragMode != DragMode::none
        || isDraggingFloatingWindow_
        || altMoveDragging_
        || closeButtonPressed
        || popOutButtonPressed_
        || controlButtonPressed_;
}

void ModulePanel::bringModuleToFront()
{
    // 提到顶层（若在工作区内已是最上层普通模块，则跳过无谓的 z-order 重排与整块重绘）
    bool alreadyTopmost = false;
    if (! isFloating_)
    {
        if (auto* ws = dynamic_cast<ModuleWorkspace*> (getParentComponent()))
        {
            if (ws->isModuleTopmostAmongModules (*this))
            {
                alreadyTopmost = true;
                ws->clearOtherFocusVisuals (*this);
                if (getWantsKeyboardFocus() && ! hasKeyboardFocus (true))
                    grabKeyboardFocus();
            }
        }
    }
    if (! alreadyTopmost)
    {
        toFront(true);
        if (onBroughtToFront)
            onBroughtToFront(*this);
    }
}

void ModulePanel::mouseDown(const juce::MouseEvent& e)
{
    if (PinkXP::Metal::enabled() && e.mods.isLeftButtonDown() && chromaState_ != nullptr)
        PinkXP::Metal::Glint::track (chromaState_->glint, *this, getTitleBarBounds(), e.getPosition(), true);
    // 右键：
    //   · 无论嵌入态还是独立浮窗、正常态还是纯仪表隐藏态，一律透传 onRightClick：
    //       - 隐藏态 → 解除隐藏 / 删除脱离模块 / 导出视频菜单
    //       - 正常态脱离浮窗 → 删除此模块 / 导出视频菜单
    //       - 正常态嵌入模块 → 添加模块菜单
    if (e.mods.isPopupMenu())
    {
        if (onRightClick)
            onRightClick (*this, e.getPosition());
        return;
    }

    bringModuleToFront();

    // Alt + 左键按下模块任意位置：直接启动与拖动标题栏完全一致的移动拖动
    //   （跳过齿轮 / 关闭 / 弹出按钮与边缘缩放热区；锁定态/纯仪表隐藏态静默早退）。
    if (e.mods.isAltDown() && e.mods.isLeftButtonDown() && ! isPanelChromeHidden())
    {
        if (! isPanelLayoutLocked (*this))
        {
            clearTitleButtonHoverStates();
            startMoveDragSession (e, /*fromAltDrag=*/ true);
        }
        return;
    }

    if (isPanelChromeHidden())
        return;

    const auto pos = e.getPosition();

    // 0) 控制按钮：不是布局操作，锁定态下也允许（放在锁定早退之前）
    if (hasControlPanel() && getControlButtonBounds().contains(pos))
    {
        controlButtonPressed_ = true;
        repaint(getControlButtonBounds());
        return;
    }

    // 布局锁定态：关闭 / resize / move 均不启动（锁定不允许删除子组件）。
    if (isLayoutLockedInHost())
        return;

    // 1) 点击关闭按钮
    if (getCloseButtonBounds().contains(pos))
    {
        closeButtonPressed = true;
        repaint(getCloseButtonBounds());
        return;
    }

    // 1.5) 点击弹出/停靠按钮
    if ((popOutEnabled_ || isFloating_) && getPopOutButtonBounds().contains(pos))
    {
        popOutButtonPressed_ = true;
        repaint(getPopOutButtonBounds());
        return;
    }

    // 浮动态：标题栏区域（非按钮）用于拖拽整个浮动窗口；边界缩放由顶层窗口边框/WinBorderlessEdgeResizer 接管
    if (isFloating_)
    {
        if (getTitleBarBounds().contains(pos))
            startMoveDragSession (e, /*fromAltDrag=*/ false);
        return;
    }

    // 2) 点击边缘 -> 开始缩放
    const auto edge = detectEdge(pos);
    if (edge != Edge::none)
    {
        dragMode = DragMode::resize;
        resizeEdge = edge;
        dragStartMouse = e.getEventRelativeTo(getParentComponent()).getPosition();
        dragStartBounds = getBounds();
        return;
    }

    // 3) 点击标题栏 -> 开始移动
    if (getTitleBarBounds().contains(pos))
        startMoveDragSession (e, /*fromAltDrag=*/ false);
}

void ModulePanel::mouseDrag(const juce::MouseEvent& e)
{
    if (PinkXP::Liquid::enabled() && (dragMode != DragMode::none || isDraggingFloatingWindow_) && chromaState_ != nullptr)
    {
        chromaState_->glass.pointerX = e.x;
        repaintHover (getTitleBarBounds());
    }
    if (isPanelLayoutLocked(*this))
        return;

    // 浮动态：标题栏拖拽 → 移动顶层窗口（仅当从标题栏 mouseDown 启动的拖拽）
    if (isFloating_)
    {
        if (isDraggingFloatingWindow_)
        {
            if (auto* topLevel = getTopLevelComponent())
            {
                floatingWindowDragger_.dragComponent(topLevel, e.getEventRelativeTo(topLevel), nullptr);
                if (topLevel->getBounds() != floatingDragStartHostBounds_
                    || e.getDistanceFromDragStart() >= 4)
                {
                    floatingDragMoved_ = true;
                }
            }
            if (floatingDragMoved_ && onFloatingDragMove)
                onFloatingDragMove (*this, e.getScreenPosition());
        }
        return;
    }

    if (dragMode == DragMode::none)
        return;

    const auto mouseInParent = e.getEventRelativeTo(getParentComponent()).getPosition();
    const auto delta = mouseInParent - dragStartMouse;

    if (dragMode == DragMode::move)
    {
        // 自动脱离：Standalone 下拖拽嵌入态模块时，鼠标完全移出模块显示区（带 8px 贴边防误触余量）立即无缝脱离
        if (popOutEnabled_ && ! bareMode_ && ! requiresAlwaysFloating() && onDragOutDetachRequested)
        {
            if (auto* ws = dynamic_cast<ModuleWorkspace*> (getParentComponent()))
            {
                constexpr int kDragOutMarginPx = 8;
                const auto canvas = ws->getCanvasArea();
                if (! ws->isMinimalMode() && ! canvas.isEmpty()
                    && ! canvas.expanded (kDragOutMarginPx).contains (mouseInParent))
                {
                    const auto grabOffset = dragGrabOffsetInPanel_;
                    const auto screenPos  = e.getScreenPosition();
                    // 结束嵌入态拖拽并恢复脱离前的原工作区 bounds（供后续停靠还原）
                    dragMode = DragMode::none;
                    resizeEdge = Edge::none;
                    altMoveDragging_ = false;
                    setBounds (dragStartBounds);
                    ws->clearDragPreview();
                    auto cb = onDragOutDetachRequested;
                    cb (*this, grabOffset, screenPos);
                    return;
                }
            }
        }

        auto newTopLeft = dragStartBounds.getTopLeft() + delta;
        // 不出父容器
        if (auto* parent = getParentComponent())
        {
            const int maxX = juce::jmax(0, parent->getWidth()  - getWidth());
            const int maxY = juce::jmax(0, parent->getHeight() - getHeight());
            newTopLeft.x = juce::jlimit(0, maxX, newTopLeft.x);
            newTopLeft.y = juce::jlimit(0, maxY, newTopLeft.y);
        }
        setTopLeftPosition(newTopLeft);
    }
    else if (dragMode == DragMode::resize)
    {
        // 四边 resize：锚点边固定，拖动边跟随鼠标（delta）。
        //   用 left/top/right/bottom 四条边统一表达，避免"只调宽高"无法处理
        //   左/上边（它们会移动 x/y，锚点在对面）。
        int left   = dragStartBounds.getX();
        int top    = dragStartBounds.getY();
        int right  = dragStartBounds.getRight();
        int bottom = dragStartBounds.getBottom();

        const bool touchLeft   = (resizeEdge == Edge::left   || resizeEdge == Edge::topLeft    || resizeEdge == Edge::bottomLeft);
        const bool touchRight  = (resizeEdge == Edge::right  || resizeEdge == Edge::topRight   || resizeEdge == Edge::bottomRight);
        const bool touchTop    = (resizeEdge == Edge::top    || resizeEdge == Edge::topLeft    || resizeEdge == Edge::topRight);
        const bool touchBottom = (resizeEdge == Edge::bottom || resizeEdge == Edge::bottomLeft || resizeEdge == Edge::bottomRight);

        if (touchLeft)   left   = dragStartBounds.getX()      + delta.x;
        if (touchRight)  right  = dragStartBounds.getRight()  + delta.x;
        if (touchTop)    top    = dragStartBounds.getY()      + delta.y;
        if (touchBottom) bottom = dragStartBounds.getBottom() + delta.y;

        // 最小尺寸约束
        if (touchLeft)   left   = juce::jmin (left,   right - minW);
        if (touchRight)  right  = juce::jmax (right,  left  + minW);
        if (touchTop)    top    = juce::jmin (top,    bottom - minH);
        if (touchBottom) bottom = juce::jmax (bottom, top   + minH);

        // 不出父容器
        if (auto* parent = getParentComponent())
        {
            left   = juce::jmax (0, left);
            top    = juce::jmax (0, top);
            right  = juce::jmin (parent->getWidth(),  right);
            bottom = juce::jmin (parent->getHeight(), bottom);
        }

        setBounds (juce::Rectangle<int> (left, top,
                                         juce::jmax (1, right - left),
                                         juce::jmax (1, bottom - top)));
    }

    // 拖拽过程中持续回调（workspace 用它更新吸附预览）
    if (onBoundsDragging)
        onBoundsDragging(*this);
}

void ModulePanel::mouseUp(const juce::MouseEvent& e)
{
    if (PinkXP::Metal::enabled() && (dragMode != DragMode::none || isDraggingFloatingWindow_))
        repaint (getTitleBarBounds());
    if (PinkXP::Liquid::enabled() && (dragMode != DragMode::none || isDraggingFloatingWindow_) && chromaState_ != nullptr)
    {
        chromaState_->glass.pointerX = -1;
        repaint();
    }
    // 控制按钮点击判定（锁定态下同样有效，所以放在锁定早退之前）
    if (controlButtonPressed_)
    {
        controlButtonPressed_ = false;
        const bool stillOnBtn = hasControlPanel() && getControlButtonBounds().contains(e.getPosition());
        repaint(getTitleBarBounds());
        if (stillOnBtn)
            setControlPanelOpen (! controlPanelOpen_);
        return;
    }

    if (isPanelLayoutLocked(*this))
    {
        closeButtonPressed = false;
        popOutButtonPressed_ = false;
        dragMode = DragMode::none;
        resizeEdge = Edge::none;
        isDraggingFloatingWindow_ = false;
        floatingDragMoved_ = false;
        altMoveDragging_ = false;
        setMouseCursor(juce::MouseCursor::NormalCursor);
        repaint(getTitleBarBounds());
        return;
    }

    // 关闭按钮点击判定：按下和抬起都在按钮上
    if (closeButtonPressed)
    {
        closeButtonPressed = false;
        const bool stillOnCloseBtn = getCloseButtonBounds().contains(e.getPosition());
        repaint(getCloseButtonBounds());

        if (stillOnCloseBtn && onCloseClicked)
        {
            // 先拷到本地栈再调用：防止回调内部重绑或销毁本面板导致正在执行的 std::function 自毁 UAF
            auto cb = onCloseClicked;
            cb(*this);
        }
        return;
    }

    // 弹出/停靠按钮点击判定
    if (popOutButtonPressed_)
    {
        popOutButtonPressed_ = false;
        const bool stillOnBtn = getPopOutButtonBounds().contains(e.getPosition());
        repaint(getPopOutButtonBounds());

        if (stillOnBtn && onPopOutClicked)
        {
            // 先拷到本地栈再调用：popOutModule / dockModule 会立刻覆写 panel.onPopOutClicked，
            //   直接调用成员会造成正在执行的闭包的 SBO 内存被原地覆写（UAF + 类型混淆）。
            auto cb = onPopOutClicked;
            cb(*this);
        }
        return;
    }

    if (dragMode != DragMode::none || isDraggingFloatingWindow_)
    {
        // v3.0.1：只有几何**真的变了**才回调。
        //   单纯点一下抬头时 dragMode 已经进入 move 态（但没移动），
        //   旧实现会照常触发 onBoundsChangedByUser → 工作区吸附 + 通知存档，
        //   顺带把"抬头双击最大化"的状态清掉，导致第二次双击无法恢复。
        const bool boundsChanged     = (getBounds() != dragStartBounds);
        const bool floatingDrag      = isDraggingFloatingWindow_;
        const bool floatingDidMove   = floatingDragMoved_;

        dragMode = DragMode::none;
        resizeEdge = Edge::none;
        isDraggingFloatingWindow_ = false;
        floatingDragMoved_ = false;
        altMoveDragging_ = false;
        setMouseCursor(juce::MouseCursor::NormalCursor);

        if (floatingDrag)
        {
            if (floatingDidMove && onFloatingDragEnd)
            {
                auto cb = onFloatingDragEnd;
                cb (*this, e.getScreenPosition());
            }
            else if (floatingDidMove && onBoundsChangedByUser)
            {
                onBoundsChangedByUser (*this);
            }
        }
        else if (boundsChanged && onBoundsChangedByUser)
        {
            onBoundsChangedByUser (*this);
        }
    }
}

// ----------------------------------------------------------
// v3.0.1 + v3.7.3：模块双击交互
//   1) 抬头（标题栏空白区）双击（未锁定时）：
//      · 嵌入式：工作区内最大化 / 恢复
//      · 浮动态：浮动窗口伪全屏 / 恢复
//   2) 内容区（非交互子控件、非缩放边、非纯仪表隐藏态）双击：
//      · 快捷打开本模块的设置界面（ModuleControlDrawer），即使布局已锁定也照常可用
// ----------------------------------------------------------
void ModulePanel::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isPanelChromeHidden() || ! e.mods.isLeftButtonDown())
        return;

    auto clearPendingDragState = [this]()
    {
        dragMode = DragMode::none;
        resizeEdge = Edge::none;
        isDraggingFloatingWindow_ = false;
        floatingDragMoved_ = false;
        altMoveDragging_ = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
    };

    if (e.mods.isAltDown())
    {
        clearPendingDragState();
        return;
    }

    const auto pos = e.getPosition();

    if (getTitleBarBounds().contains (pos))
    {
        if (isPanelLayoutLocked (*this))
            return;
        if (getCloseButtonBounds().contains (pos))
            return;
        if ((popOutEnabled_ || isFloating_) && getPopOutButtonBounds().contains (pos))
            return;
        if (hasControlPanel() && getControlButtonBounds().contains (pos))
            return;

        clearPendingDragState();
        if (onTitleDoubleClicked)
            onTitleDoubleClicked (*this);
        return;
    }

    if (! hasControlPanel() || meterOnlyMode_)
        return;
    if (isResizeEdgePoint (pos))
        return;
    if (! getContentBounds().contains (pos))
        return;
    if (getControlDrawerBounds().contains (pos))
        return;
    if (! canOpenControlPanelOnDoubleClick (pos))
        return;

    clearPendingDragState();
    setControlPanelOpen (true);
}
