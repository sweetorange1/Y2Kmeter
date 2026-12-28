#pragma once

// ==========================================================
// source/standalone/WallpaperConsoleWindow.h
//   Windows 动态壁纸模式独立置顶控制台弹框 + 可最小化/可拖拽/可关闭的 Y2K 像素小悬浮球
//
//   交互闭环：
//     1) 用户点击底部工具栏独立 [壁纸] 按钮（位于 [吸附] 与 [布局预设 v] 之间）：
//        · 主窗口立即沉入桌面图标下方成为实时动态壁纸；
//        · 每次手动进入默认展开完整「壁纸模式控制台」弹框；
//        · 关闭弹框时通过平滑缩小变形动画收起为随主题变化的小悬浮球（零落地闪烁）。
//     2) 全控件配备 PinkXP 本地化悬停提示（独立置顶软件渲染提示窗，即使桌面 Explorer 在前台亦稳定响应）。
//     3) 多屏混合分辨率 / 混合 DPI 防跨缝保护：控制台与悬浮球严格锁定在单一显示器物理工作区内，绝不跨缝错位。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/PinkXPStyle.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/WindowTools.h"
#include "source/ui/palette/ThemeLibrary.h"
#include "WallpaperOrb.h"
#include "source/i18n/Localisation.h"

#include <cmath>
#include <functional>
#include <memory>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::standalone
{

class WallpaperConsoleWindow final : public juce::Component,
                                     private juce::Timer
{
public:
    struct Callbacks
    {
        std::function<void()>                  onExitWallpaperRequested;
        std::function<void (juce::Point<int>)> onOrbPositionChanged;
        std::function<void()>                  onAppearanceChanged;
    };

    static constexpr int    kOrbSizeLogical       = 50;
    static constexpr int    kDialogWidthBase      = 508;
    static constexpr int    kDialogHeightBase     = 522;
    static constexpr int    kMaxColorSwatches     = 16;
    static constexpr double kShrinkAnimDurationMs = 240.0;
    static constexpr int    kConsoleTipDelayMs    = 260;

    explicit WallpaperConsoleWindow (Callbacks callbacks)
        : callbacks_ (std::move (callbacks))
    {
        // The console and orb share one native peer, including during the
        // transition. JUCE must create it with per-pixel alpha from the start.
        setOpaque (false);
        setWantsKeyboardFocus (true);

        themeSubToken_ = PinkXP::subscribeThemeChanged ([this]()
        {
            syncControlsFromOptions();
            repaint();
            if (tooltipPopup_ != nullptr && tooltipPopup_->isVisible())
                hideHoverTooltip(); // Re-measure in the new shell on the next poll.
        });
        wpOptsSubToken_ = PinkXP::subscribeWallpaperOptionsChanged ([this] (const PinkXP::WallpaperOptions&)
        {
            syncControlsFromOptions();
            repaint();
        });
        langSubToken_ = y2k::i18n::subscribe ([this]()
        {
            hideHoverTooltip();
            refreshLocalizedTexts();
            resized();
            repaint();
        });
    }

    ~WallpaperConsoleWindow() override
    {
        stopTimer();
        hoverPollTimer_.stopTimer();
        hideHoverTooltip();
        tooltipPopup_.reset();
        if (themeSubToken_ != 0)
            PinkXP::unsubscribeThemeChanged (themeSubToken_);
        if (wpOptsSubToken_ != 0)
            PinkXP::unsubscribeWallpaperOptionsChanged (wpOptsSubToken_);
        if (langSubToken_ >= 0)
            y2k::i18n::unsubscribe (langSubToken_);
    }

    bool isExpandedConsole() const noexcept { return expanded_ && ! shrinkingToOrb_; }
    bool isOrbMode() const noexcept { return isVisible() && ! expanded_ && ! shrinkingToOrb_; }
    bool isAnimatingToOrbForTest() const noexcept { return shrinkingToOrb_; }
    bool isAnimTimerRunningForTest() const noexcept { return isTimerRunning(); }

    void showExpandedConsole (juce::Rectangle<int> monitorWorkArea = {},
                              void* explicitWin32HMonitor = nullptr)
    {
        stopTimer();
        resetOrbInteraction();
        hideHoverTooltip();
        if (explicitWin32HMonitor != nullptr)
            preferredWin32HMonitor_ = explicitWin32HMonitor;

        shrinkingToOrb_ = false;
        ensureDesktopPeerCreated();
        expanded_ = true;
        setAlpha (1.0f);

        const int w = PinkXP::ui (kDialogWidthBase);
        const int h = PinkXP::ui (kDialogHeightBase);
        const auto targetMon = resolveTargetSingleMonitor (monitorWorkArea);
        const auto work      = targetMon.logicalWorkArea;

        y2k::ui::popup_guard::pinWindowToSingleMonitor (*this, targetMon);

        juce::Rectangle<int> desired;
        if (! lastDialogBounds_.isEmpty() && work.intersects (lastDialogBounds_))
        {
            desired = lastDialogBounds_.withSize (w, h);
        }
        else if (! orbPos_.isOrigin() && work.contains (orbPos_))
        {
            desired = { orbPos_.x - w + PinkXP::ui (kOrbSizeLogical), orbPos_.y, w, h };
        }
        else
        {
            desired = work.withSizeKeepingCentre (w, h);
        }

        const auto target = y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (desired, work, 8);
        lastDialogBounds_ = target;
        setBounds (target);
        syncControlsFromOptions();
        setVisible (true);
        setAlwaysOnTop (true);
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon, false, 8);
        lastDialogBounds_ = getBounds();
        toFront (true);
        resized();
        repaint();
        enforceTopmostZOrder();
    }

    void minimizeToFloatingOrb (juce::Point<int> savedOrbPos = {},
                                juce::Rectangle<int> monitorWorkArea = {},
                                bool animate = false,
                                void* explicitWin32HMonitor = nullptr)
    {
        resetOrbInteraction();
        hideHoverTooltip();
        if (explicitWin32HMonitor != nullptr)
            preferredWin32HMonitor_ = explicitWin32HMonitor;

        ensureDesktopPeerCreated();
        const juce::Rectangle<int> fromBounds = getBounds();
        if (expanded_ && ! fromBounds.isEmpty())
            lastDialogBounds_ = fromBounds;

        setAlpha (1.0f); // Coverage comes from the painted shape, never a whole-window fade.
        const int sz         = PinkXP::ui (kOrbSizeLogical);
        const auto targetMon = resolveTargetSingleMonitor (monitorWorkArea);
        const auto work      = targetMon.logicalWorkArea;

        y2k::ui::popup_guard::pinWindowToSingleMonitor (*this, targetMon);

        juce::Point<int> pt = savedOrbPos;
        if (pt.isOrigin())
            pt = orbPos_;
        if (pt.isOrigin() || ! work.expanded (16).contains (pt))
        {
            pt = { work.getRight() - sz - PinkXP::ui (32), work.getBottom() - sz - PinkXP::ui (56) };
        }

        const auto targetOrbBounds = y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (
            { pt.x, pt.y, sz, sz }, work, 4);
        orbPos_ = targetOrbBounds.getPosition();

        if (animate && isVisible() && expanded_
            && fromBounds.getWidth() > sz + 24 && fromBounds.getHeight() > sz + 24)
        {
            expanded_        = false;
            shrinkingToOrb_  = true;
            animStartBounds_ = fromBounds;
            animEndBounds_   = targetOrbBounds;
            animTargetMon_   = targetMon;
            animStartMs_     = juce::Time::getMillisecondCounterHiRes();
            resized();
            setVisible (true);
            setAlwaysOnTop (true);
            enforceTopmostZOrder();
            startTimerHz (60);
            return;
        }

        stopTimer();
        expanded_       = false;
        shrinkingToOrb_ = false;
        setBounds (targetOrbBounds);
        setVisible (true);
        setAlwaysOnTop (true);
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon, false, 4);
        orbPos_ = getPosition();
        toFront (false);
        resized();
        repaint();
        enforceTopmostZOrder();
    }

    void finishOrbAnimationForTest()
    {
        if (! shrinkingToOrb_)
            return;
        stopTimer();
        shrinkingToOrb_ = false;
        expanded_       = false;
        setBounds (animEndBounds_);
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, animTargetMon_, false, 4);
        orbPos_ = getPosition();
        resized();
        repaint();
        flushImmediateWindowPaint();
    }

    void enforceTopmostZOrder()
    {
       #if JUCE_WINDOWS
        if (! isOnDesktop() || ! isVisible())
            return;
        if (auto* peer = getPeer())
        {
            if (auto* hwnd = reinterpret_cast<HWND> (peer->getNativeHandle()))
            {
                if (::IsWindow (hwnd))
                {
                    // JUCE's software renderer uses UpdateLayeredWindow.
                    // Changing WS_EX_LAYERED here breaks all subsequent alpha blits.
                    constexpr UINT swpFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW;
                    ::SetWindowPos (hwnd, HWND_TOPMOST, 0, 0, 0, 0, swpFlags);
                    ::RedrawWindow (hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                }
            }
        }
       #endif
    }

    void closeFloatingUi()
    {
        stopTimer();
        hoverPollTimer_.stopTimer();
        resetOrbInteraction();
        hideHoverTooltip();
        shrinkingToOrb_ = false;
        if (isOnDesktop())
            setVisible (false);
    }

    void setSavedOrbPosition (juce::Point<int> pos) noexcept
    {
        orbPos_ = pos;
    }

    juce::Point<int> getOrbPosition() const noexcept { return orbPos_; }

    // ---- 单测辅助接口 ----
    juce::Rectangle<int> getMinimizeToOrbButtonBoundsForTest() const noexcept       { return minToOrbBtnRect_; }
    juce::Rectangle<int> getFooterMinimizeToOrbButtonBoundsForTest() const noexcept { return footerOrbBtnRect_; }
    juce::Rectangle<int> getExitWallpaperButtonBoundsForTest() const noexcept       { return exitWallpaperBtnRect_; }
    juce::Rectangle<int> getResetDefaultsButtonBoundsForTest() const noexcept       { return resetBtnRect_; }
    juce::Rectangle<int> getOrbCloseBadgeBoundsForTest() const noexcept             { return getOrbCloseRect(); }
    juce::Rectangle<int> getStyleButtonBoundsForTest (int idx) const noexcept       { return (idx >= 0 && idx < 3) ? styleRects_[idx] : juce::Rectangle<int> {}; }
    juce::Rectangle<int> getFilterButtonBoundsForTest (int idx) const noexcept      { return (idx >= 0 && idx < 6) ? filterRects_[idx] : juce::Rectangle<int> {}; }
    juce::Rectangle<int> getSliderRowBoundsForTest (int idx) const noexcept         { return (idx >= 0 && idx < 4) ? sliders_[idx].rowRect : juce::Rectangle<int> {}; }
    juce::Rectangle<int> getToggleBoundsForTest (int idx) const noexcept            { return (idx >= 0 && idx < 4) ? toggles_[idx].hitRect : juce::Rectangle<int> {}; }
    juce::Rectangle<int> getGuideBannerBoundsForTest() const noexcept               { return guideBoxRect_; }
    juce::Rectangle<int> getPrevStyleButtonBoundsForTest() const noexcept           { return prevStyleBtnRect_; }
    juce::Rectangle<int> getStyleDropdownButtonBoundsForTest() const noexcept       { return styleMenuBtnRect_; }
    juce::Rectangle<int> getNextStyleButtonBoundsForTest() const noexcept           { return nextStyleBtnRect_; }
    juce::Rectangle<int> getPaletteDropdownButtonBoundsForTest() const noexcept     { return paletteMenuBtnRect_; }
    juce::Rectangle<int> getThemePaletteChipBoundsForTest() const noexcept          { return themePaletteChipRect_; }
    int                  getColorSwatchCountForTest() const noexcept                { return colorSwatchCount_; }
    juce::Rectangle<int> getColorSwatchBoundsForTest (int idx) const noexcept
    {
        return (idx >= 0 && idx < colorSwatchCount_) ? colorSwatchRects_[(size_t) idx] : juce::Rectangle<int> {};
    }

    int getTooltipSlotForLocalPoint (juce::Point<int> pt) const noexcept
    {
        if (shrinkingToOrb_ || ! y2k::help::isEnabled())
            return 0;

        if (! expanded_)
        {
            if (! getLocalBounds().contains (pt))
                return 0;
            return getOrbCloseRect().contains (pt) ? 1 : 2;
        }

        if (minToOrbBtnRect_.contains (pt) || footerOrbBtnRect_.contains (pt))
            return 3;
        if (resetBtnRect_.contains (pt))
            return 4;
        if (exitWallpaperBtnRect_.contains (pt))
            return 5;
        if (guideBoxRect_.contains (pt))
            return 6;

        if (prevStyleBtnRect_.contains (pt))
            return 50;
        if (styleMenuBtnRect_.contains (pt))
            return 51;
        if (nextStyleBtnRect_.contains (pt))
            return 52;
        if (paletteMenuBtnRect_.contains (pt))
            return 53;
        if (themePaletteChipRect_.contains (pt))
            return 54;
        for (int i = 0; i < colorSwatchCount_; ++i)
            if (colorSwatchRects_[(size_t) i].contains (pt))
                return 60 + i;

        for (int i = 0; i < 3; ++i)
            if (styleRects_[i].contains (pt))
                return 10 + i;

        for (int i = 0; i < 6; ++i)
            if (filterRects_[i].contains (pt))
                return 20 + i;

        for (int i = 0; i < 4; ++i)
            if (sliders_[i].rowRect.contains (pt))
                return 30 + i;

        for (int i = 0; i < 4; ++i)
            if (toggles_[i].hitRect.contains (pt))
                return 40 + i;

        return 0;
    }

    static juce::String buildTooltipForSlot (int slot)
    {
        switch (slot)
        {
            case 1:
                return y2k::help::make (
                    "Close Floating Ball",
                    "Hide this floating ball while keeping live wallpaper running (reopen anytime from the system tray).");
            case 2:
                return y2k::help::make (
                    "Y2Kmeter Wallpaper Console",
                    "Click to open wallpaper settings, drag to move, or right-click for quick exit.");
            case 3:
                return y2k::help::make (
                    "Minimize to Floating Ball",
                    "Collapse this console into a draggable desktop floating ball while keeping live wallpaper active.");
            case 4:
                return y2k::help::make (
                    "Reset Wallpaper Options",
                    "Restore all wallpaper backdrop, filter, slider, and behavior options back to factory defaults.");
            case 5:
                return y2k::help::make (
                    "Exit Wallpaper Mode",
                    "Detach Y2Kmeter from the desktop background and restore your normal desktop window.");
            case 6:
                return y2k::help::make (
                    "Live Wallpaper Active Below Desktop Icons",
                    "Meters are embedded below desktop icons. Minimize front windows or press Win+D to view; right-click desktop or use the tray icon anytime.");
            case 50:
                return y2k::help::make (
                    "Previous style",
                    "Switch to the previous visual style.");
            case 51:
                return y2k::help::make (
                    "Visual Style",
                    "Choose one of the 18 Y2Kmeter visual styles directly from Wallpaper Mode.");
            case 52:
                return y2k::help::make (
                    "Next style",
                    "Switch to the next visual style.");
            case 53:
                return y2k::help::make (
                    "Color Theme",
                    "Pick a preset color palette, Theme palette, or one of your saved custom themes.");
            case 54:
                return y2k::help::make (
                    "Theme palette",
                    "Match colors to the active visual style's signature palette.");
            default:
                break;
        }

        if (slot >= 60 && slot < 60 + kMaxColorSwatches)
        {
            const auto& themes = PinkXP::getAllThemes();
            const int idx = slot - 60;
            if (idx >= 0 && idx < (int) themes.size())
            {
                const auto name = y2k::tr (themes[(size_t) idx].displayName);
                return name + "\n"
                     + y2k::trf ("Apply the {0} color theme immediately to your live wallpaper and meters.", name);
            }
        }

        if (slot >= 10 && slot < 13)
        {
            static const char* const kStyleTitles[3] = {
                "Theme Backdrop",
                "Original / Clean Curves",
                "Original / With Backplates"
            };
            static const char* const kStyleBodies[3] = {
                "Fill the desktop background with the current Y2Kmeter theme texture and pixel showcase mat.",
                "Keep your original Windows desktop wallpaper and overlay pure floating audio curves without panel boxes.",
                "Keep your original Windows desktop wallpaper while retaining solid module panel backplates for contrast."
            };
            return y2k::help::make (kStyleTitles[slot - 10], kStyleBodies[slot - 10]);
        }

        if (slot >= 20 && slot < 26)
        {
            static const char* const kFilterTitles[6] = {
                "No Retro Filter",
                "CRT Scanlines",
                "Y2K Pixel Mosaic",
                "VHS Tape Bleed",
                "Theme Duotone",
                "Phosphor Terminal"
            };
            static const char* const kFilterBodies[6] = {
                "Display clean, unfiltered wallpaper colours and sharp meter pixels.",
                "Overlay classic horizontal cathode-ray scanlines across the wallpaper backdrop.",
                "Quantize the wallpaper image into crisp retro low-res pixel blocks.",
                "Add analog magnetic-tape RGB chroma offset and warm VHS tracking texture.",
                "Remap wallpaper luminance into the active Y2Kmeter theme palette so any photo matches your meters.",
                "Render the wallpaper in monochrome oscilloscope phosphor green with scanline glow."
            };
            return y2k::help::make (kFilterTitles[slot - 20], kFilterBodies[slot - 20]);
        }

        if (slot >= 30 && slot < 34)
        {
            static const char* const kSliderTitles[4] = {
                "Wallpaper Dimming",
                "Wallpaper Saturation",
                "Filter Intensity",
                "Meter Opacity"
            };
            static const char* const kSliderBodies[4] = {
                "Darken your original desktop photo (0%-85%) so bright wallpapers never wash out meter curves.",
                "Adjust original wallpaper colour saturation from monochrome (0%) to vivid (150%).",
                "Control the strength of the active retro wallpaper filter (10%-100%).",
                "Adjust live meter overlay opacity above the wallpaper (15%-100%)."
            };
            return y2k::help::make (kSliderTitles[slot - 30], kSliderBodies[slot - 30]);
        }

        if (slot >= 40 && slot < 44)
        {
            static const char* const kToggleTitles[4] = {
                "Always Fill Full Screen",
                "Show Chart Grids & Scale Labels",
                "Auto-Fade Meters on Silence",
                "Audio-Reactive Wallpaper Pulse"
            };
            static const char* const kToggleBodies[4] = {
                "Stretch the meter workspace across the entire monitor even if entered from a smaller window.",
                "Keep dB/Hz grid lines and numeric scale readouts visible in wallpaper mode.",
                "Gently dim idle meters when audio is silent and wake instantly when sound plays.",
                "Subtly pulse wallpaper brightness in sync with bass and loudness transients."
            };
            return y2k::help::make (kToggleTitles[slot - 40], kToggleBodies[slot - 40]);
        }

        return {};
    }

    juce::String getTooltipForLocalPoint (juce::Point<int> pt) const
    {
        return buildTooltipForSlot (getTooltipSlotForLocalPoint (pt));
    }

    bool isTooltipPopupVisibleForTest() const noexcept
    {
        return tooltipPopup_ != nullptr && tooltipPopup_->isVisible();
    }

    juce::String getActiveTooltipTextForTest() const
    {
        return (tooltipPopup_ != nullptr && tooltipPopup_->isVisible())
                   ? tooltipPopup_->getTipText()
                   : juce::String {};
    }

    void triggerHoverTooltipNowForTest (juce::Point<int> localPt)
    {
        const auto tip = getTooltipForLocalPoint (localPt);
        if (tip.isEmpty())
        {
            hideHoverTooltip();
            return;
        }
        showHoverTooltipAt (tip, localPointToGlobal (localPt));
    }

    void paint (juce::Graphics& g) override
    {
        if (shrinkingToOrb_)
        {
            paintShrinkingGuideFrame (g);
            return;
        }
        if (! expanded_)
        {
            paintFloatingOrb (g);
            return;
        }
        paintExpandedConsole (g);
    }

    void resized() override
    {
        if (! expanded_)
        {
            styleRects_[0] = styleRects_[1] = styleRects_[2] = {};
            prevStyleBtnRect_ = styleMenuBtnRect_ = nextStyleBtnRect_ = {};
            paletteMenuBtnRect_ = themePaletteChipRect_ = {};
            colorSwatchCount_ = 0;
            for (auto& r : colorSwatchRects_) r = {};
            for (auto& r : filterRects_) r = {};
            for (auto& s : sliders_) { s.rowRect = {}; s.labelRect = {}; s.trackRect = {}; s.valueRect = {}; }
            for (auto& t : toggles_) t.hitRect = {};
            guideBoxRect_         = {};
            resetBtnRect_         = {};
            footerOrbBtnRect_     = {};
            exitWallpaperBtnRect_ = {};
            minToOrbBtnRect_      = {};
            return;
        }

        const auto full = getLocalBounds();
        const int pad   = PinkXP::ui (10);
        const int tbH   = PinkXP::ui (28);

        titleBarRect_ = { 2, 2, full.getWidth() - 4, tbH };
        const int topBtnSz = PinkXP::ui (20);
        const int topBtnY  = titleBarRect_.getCentreY() - topBtnSz / 2;
        minToOrbBtnRect_ = { titleBarRect_.getRight() - PinkXP::ui (4) - topBtnSz, topBtnY, topBtnSz, topBtnSz };

        int curY = titleBarRect_.getBottom() + PinkXP::ui (6);
        const int innerX = pad;
        const int innerW = juce::jmax (120, full.getWidth() - pad * 2);

        // 1) 顶部壁纸引导提示卡
        guideBoxRect_ = { innerX, curY, innerW, PinkXP::ui (44) };
        curY = guideBoxRect_.getBottom() + PinkXP::ui (7);

        // 2) 底景与叠加方式（3 选 1 卡片按钮）
        sectionBackdropY_ = curY;
        curY += PinkXP::ui (16);
        const int styleGap = PinkXP::ui (6);
        const int styleW   = (innerW - styleGap * 2) / 3;
        const int styleH   = PinkXP::ui (26);
        for (int i = 0; i < 3; ++i)
        {
            const int x = innerX + i * (styleW + styleGap);
            const int w = (i == 2) ? (innerX + innerW - x) : styleW;
            styleRects_[i] = { x, curY, w, styleH };
        }
        curY += styleH + PinkXP::ui (8);

        // 3) 主题与配色（18 款视觉风格 + 12 款预设配色 + 主题调色 + 我的主题）
        sectionThemeY_ = curY;
        curY += PinkXP::ui (16);
        const int themeRow1H = PinkXP::ui (25);
        const int halfGap    = PinkXP::ui (6);
        const int leftHalfW  = (innerW - halfGap) / 2;
        const int stepBtnW   = PinkXP::ui (24);
        const int stepGap    = PinkXP::ui (3);
        prevStyleBtnRect_    = { innerX, curY, stepBtnW, themeRow1H };
        const int menuX      = prevStyleBtnRect_.getRight() + stepGap;
        const int menuW      = juce::jmax (40, leftHalfW - stepBtnW * 2 - stepGap * 2);
        styleMenuBtnRect_    = { menuX, curY, menuW, themeRow1H };
        nextStyleBtnRect_    = { styleMenuBtnRect_.getRight() + stepGap, curY,
                                 innerX + leftHalfW - (styleMenuBtnRect_.getRight() + stepGap), themeRow1H };
        const int palX       = innerX + leftHalfW + halfGap;
        paletteMenuBtnRect_  = { palX, curY, innerX + innerW - palX, themeRow1H };
        curY += themeRow1H + PinkXP::ui (5);

        const int swatchRowH = PinkXP::ui (20);
        const int swatchGap  = PinkXP::ui (4);
        const auto& allThemes = PinkXP::getAllThemes();
        colorSwatchCount_ = juce::jmin (kMaxColorSwatches, (int) allThemes.size());
        const int totalSlots = 1 + colorSwatchCount_;
        auto slotRect = [&] (int slotIdx) -> juce::Rectangle<int>
        {
            const int x0 = innerX + (slotIdx * (innerW + swatchGap)) / totalSlots;
            const int x1 = innerX + ((slotIdx + 1) * (innerW + swatchGap)) / totalSlots - swatchGap;
            return { x0, curY, juce::jmax (6, x1 - x0), swatchRowH };
        };
        themePaletteChipRect_ = slotRect (0);
        for (int i = 0; i < colorSwatchCount_; ++i)
            colorSwatchRects_[(size_t) i] = slotRect (i + 1);
        for (int i = colorSwatchCount_; i < kMaxColorSwatches; ++i)
            colorSwatchRects_[(size_t) i] = {};
        curY += swatchRowH + PinkXP::ui (8);

        // 4) 壁纸复古滤镜（2x3 矩阵）+ 4 条实时像素滑条
        sectionFilterY_ = curY;
        curY += PinkXP::ui (16);
        const int fltGapX = PinkXP::ui (6);
        const int fltGapY = PinkXP::ui (4);
        const int fltW    = (innerW - fltGapX * 2) / 3;
        const int fltH    = PinkXP::ui (23);
        for (int i = 0; i < 6; ++i)
        {
            const int col = i % 3;
            const int row = i / 3;
            const int x   = innerX + col * (fltW + fltGapX);
            const int w   = (col == 2) ? (innerX + innerW - x) : fltW;
            filterRects_[i] = { x, curY + row * (fltH + fltGapY), w, fltH };
        }
        curY += fltH * 2 + fltGapY + PinkXP::ui (6);

        const int sliderRowH = PinkXP::ui (22);
        const int sliderGap  = PinkXP::ui (2);
        const int labelW     = PinkXP::ui (118);
        const int valW       = PinkXP::ui (46);
        for (int i = 0; i < 4; ++i)
        {
            const juce::Rectangle<int> row (innerX, curY + i * (sliderRowH + sliderGap), innerW, sliderRowH);
            sliders_[i].rowRect   = row;
            sliders_[i].labelRect = { row.getX(), row.getY(), labelW, row.getHeight() };
            sliders_[i].valueRect = { row.getRight() - valW, row.getY(), valW, row.getHeight() };
            const int trkX = sliders_[i].labelRect.getRight() + PinkXP::ui (6);
            const int trkW = juce::jmax (32, sliders_[i].valueRect.getX() - PinkXP::ui (6) - trkX);
            const int trkH = PinkXP::ui (10);
            sliders_[i].trackRect = { trkX, row.getCentreY() - trkH / 2, trkW, trkH };
        }
        curY += (sliderRowH + sliderGap) * 4 + PinkXP::ui (5);

        // 5) 布局铺满与音频联动（2x2 像素复选框）
        sectionBehaviorY_ = curY;
        curY += PinkXP::ui (16);
        const int togColW = (innerW - PinkXP::ui (8)) / 2;
        const int togRowH = PinkXP::ui (20);
        const int togGap  = PinkXP::ui (2);
        for (int i = 0; i < 4; ++i)
        {
            const int col = i % 2;
            const int row = i / 2;
            toggles_[i].hitRect = {
                innerX + col * (togColW + PinkXP::ui (8)),
                curY + row * (togRowH + togGap),
                togColW,
                togRowH
            };
        }

        // 6) 底部操作栏：[恢复默认] ... [收起为悬浮球] [退出壁纸模式]
        const int footerH = PinkXP::ui (28);
        const int footerY = full.getHeight() - pad - footerH;
        footerSepY_ = footerY - PinkXP::ui (6);
        const int exitW = PinkXP::ui (158);
        const int orbW  = PinkXP::ui (158);
        const int rstW  = innerW - exitW - orbW - PinkXP::ui (12);
        resetBtnRect_         = { innerX, footerY, rstW, footerH };
        exitWallpaperBtnRect_ = { innerX + innerW - exitW, footerY, exitW, footerH };
        footerOrbBtnRect_     = { exitWallpaperBtnRect_.getX() - PinkXP::ui (6) - orbW, footerY, orbW, footerH };
    }

    void mouseEnter (const juce::MouseEvent& e) override
    {
        if (! expanded_)
            updateOrbHover (true, getOrbCloseRect().contains (e.getPosition()));
        scheduleHoverTooltipCheck (e.getPosition(), e.getScreenPosition());
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        const bool dirty = (hoveredBtnId_ != 0);
        hoveredBtnId_ = 0;
        if (! expanded_)
            updateOrbHover (false, false);
        if (pointingCursorActive_)
        {
            pointingCursorActive_ = false;
            setMouseCursor (juce::MouseCursor::NormalCursor);
        }
        hideHoverTooltip (true);
        hoverPollTimer_.stopTimer();
        if (dirty)
            repaint();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        scheduleHoverTooltipCheck (e.getPosition(), e.getScreenPosition());

        if (! expanded_)
        {
            updateOrbHover (true, getOrbCloseRect().contains (e.getPosition()));
            return;
        }

        const int nextHover = hitTestInteractiveId (e.getPosition());
        bool overEnabledSlider = false;
        if (nextHover == 0)
        {
            for (int i = 0; i < 4; ++i)
            {
                if (sliders_[i].trackRect.expanded (4, 6).contains (e.getPosition()) && isSliderEnabled (i))
                {
                    overEnabledSlider = true;
                    break;
                }
            }
        }
        const bool wantPointing = (nextHover != 0 || overEnabledSlider);
        if (wantPointing != pointingCursorActive_)
        {
            pointingCursorActive_ = wantPointing;
            setMouseCursor (wantPointing
                                ? juce::MouseCursor::PointingHandCursor
                                : juce::MouseCursor::NormalCursor);
        }
        if (nextHover != hoveredBtnId_)
        {
            hoveredBtnId_ = nextHover;
            repaint();
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        hideHoverTooltip();
        if (shrinkingToOrb_)
            return;
        if (! expanded_)
        {
            if (e.mods.isPopupMenu())
            {
                showOrbContextMenu();
                return;
            }
            if (! e.mods.isLeftButtonDown())
                return;

            if (getOrbCloseRect().contains (e.getPosition()))
            {
                orbClosePressed_ = true;
                repaint();
                return;
            }

            orbClosePressed_ = false;
            draggingWindow_  = true;
            orbMovedOnDrag_  = false;
            repaint();
            y2k::ui::popup_guard::unpinWindowSingleMonitorForInteractiveDrag (*this);
            dragStartMouseScreen_ = e.getScreenPosition();
            dragStartWinOrigin_   = getPosition();
            return;
        }

        if (! e.mods.isLeftButtonDown())
            return;

        const auto pos = e.getPosition();

        // 滑条点击/拖拽优先
        for (int i = 0; i < 4; ++i)
        {
            if (sliders_[i].trackRect.expanded (4, 6).contains (pos) && isSliderEnabled (i))
            {
                activeSliderIdx_ = i;
                applySliderFromX (i, pos.x);
                return;
            }
        }

        const int hit = hitTestInteractiveId (pos);
        if (hit != 0)
        {
            pressedBtnId_ = hit;
            repaint();
            return;
        }

        if (titleBarRect_.contains (pos))
        {
            draggingWindow_ = true;
            y2k::ui::popup_guard::unpinWindowSingleMonitorForInteractiveDrag (*this);
            dragStartMouseScreen_ = e.getScreenPosition();
            dragStartWinOrigin_   = getPosition();
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        hideHoverTooltip();
        if (shrinkingToOrb_)
            return;
        if (! expanded_)
        {
            if (! draggingWindow_)
                return;
            const auto delta = e.getScreenPosition() - dragStartMouseScreen_;
            if (! orbMovedOnDrag_ && (std::abs (delta.x) >= 4 || std::abs (delta.y) >= 4))
            {
                orbMovedOnDrag_ = true;
                setMouseCursor (juce::MouseCursor::DraggingHandCursor);
                repaint();
            }
            if (orbMovedOnDrag_)
            {
                const auto nextPos = dragStartWinOrigin_ + delta;
                setTopLeftPosition (nextPos);
                orbPos_ = getPosition();
            }
            return;
        }

        if (activeSliderIdx_ >= 0)
        {
            applySliderFromX (activeSliderIdx_, e.x);
            return;
        }

        if (draggingWindow_)
        {
            const auto nextPos = dragStartWinOrigin_ + (e.getScreenPosition() - dragStartMouseScreen_);
            setTopLeftPosition (nextPos);
            lastDialogBounds_ = getBounds();
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (shrinkingToOrb_)
            return;
        if (! expanded_)
        {
            if (orbClosePressed_)
            {
                const bool doClose = getOrbCloseRect().contains (e.getPosition());
                orbClosePressed_ = false;
                if (doClose)
                {
                    closeFloatingUi();
                    return;
                }
                repaint();
                return;
            }

            const bool wasDragging = draggingWindow_;
            const bool didMove     = orbMovedOnDrag_;
            draggingWindow_ = false;
            orbMovedOnDrag_ = false;
            if (wasDragging)
            {
                const bool inside = getLocalBounds().contains (e.getPosition());
                updateOrbHover (inside, inside && getOrbCloseRect().contains (e.getPosition()));
                setMouseCursor (inside ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
                repaint();
            }

            if (wasDragging && didMove)
            {
                y2k::ui::popup_guard::snapWin32WindowIfStraddlingMonitors (*this, 4);
                refreshPreferredMonitorFromCurrentWindow();
                orbPos_ = getPosition();
                if (callbacks_.onOrbPositionChanged)
                    callbacks_.onOrbPositionChanged (orbPos_);
                return;
            }

            if (wasDragging && ! didMove && getLocalBounds().contains (e.getPosition()))
                showExpandedConsole();
            return;
        }

        if (activeSliderIdx_ >= 0)
        {
            activeSliderIdx_ = -1;
            repaint();
            return;
        }

        if (draggingWindow_)
        {
            draggingWindow_ = false;
            y2k::ui::popup_guard::snapWin32WindowIfStraddlingMonitors (*this, 8);
            refreshPreferredMonitorFromCurrentWindow();
            lastDialogBounds_ = getBounds();
            return;
        }

        if (pressedBtnId_ != 0)
        {
            const int releasedOn = hitTestInteractiveId (e.getPosition());
            const int actionId   = pressedBtnId_;
            pressedBtnId_ = 0;
            repaint();
            if (releasedOn == actionId)
                triggerButtonAction (actionId);
        }
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (expanded_ && ! shrinkingToOrb_ && key == juce::KeyPress::escapeKey)
        {
            minimizeToFloatingOrb ({}, {}, /*animate=*/true);
            return true;
        }
        return false;
    }

private:
    class ConsoleTooltipPopup final : public juce::Component
    {
    public:
        ConsoleTooltipPopup()
        {
            setOpaque (false); // The Liquid Glass tooltip does not paint the outer corners.
            setInterceptsMouseClicks (false, false);
            setWantsKeyboardFocus (false);
            setAccessible (false);
            setAlwaysOnTop (true);
            getProperties().set ("toy.optOut", true);
            // Keep the HWND and its DPI anchor fixed throughout the transition.
            motion_.onDismiss = [this]
            {
                setVisible (false);
                if (isOnDesktop()) removeFromDesktop();
            };
        }

        ~ConsoleTooltipPopup() override
        {
            hideTip();
        }

        const juce::String& getTipText() const noexcept { return motion_.text; }

        void showTip (const juce::String& tip,
                      juce::Point<int> mouseScreenPos,
                      const y2k::ui::popup_guard::ResolvedSingleMonitor& mon)
        {
            if (tip.isEmpty())
            {
                hideTip();
                return;
            }

            const bool open = ! isVisible() || motion_.isLeaving() || ! motion_.isCurrent();
            const bool textChanged = (motion_.text != tip);
            motion_.text = tip;

            auto& lf = getPinkXPLookAndFeel();
            const auto rawBounds = lf.getTooltipBounds (motion_.text, mouseScreenPos, mon.logicalWorkArea);
            const auto clamped   = y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (
                rawBounds, mon.logicalWorkArea, 4);

            y2k::ui::popup_guard::pinWindowToSingleMonitor (*this, mon);
            setAlwaysOnTop (true);
            setBounds (clamped);

            if (! isOnDesktop())
            {
                const int flags = juce::ComponentPeer::windowIsTemporary
                                | juce::ComponentPeer::windowIgnoresKeyPresses
                                | juce::ComponentPeer::windowIgnoresMouseClicks;
                addToDesktop (flags);
               #if JUCE_WINDOWS
                if (auto* peer = getPeer())
                    if (peer->getAvailableRenderingEngines().size() > 1)
                        peer->setCurrentRenderingEngine (0);
                if (getBounds() != clamped)
                    setBounds (clamped);
               #endif
            }

            if (open)
                motion_.show (*this);
            if (! isVisible()) setVisible (true);

            y2k::ui::popup_guard::enforceWin32PhysicalSingleMonitorWorkArea (*this, &mon, 4);

           #if JUCE_WINDOWS
            if (auto* peer = getPeer())
                if (auto* hwnd = reinterpret_cast<HWND> (peer->getNativeHandle()))
                    if (::IsWindow (hwnd))
                        ::SetWindowPos (hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
           #endif

            if (textChanged)
                motion_.repaint();
        }

        void hideTip (bool animate = false)
        {
            if (isVisible())
                motion_.dismiss (*this, animate);
        }

        void resized() override { motion_.setBounds (getLocalBounds()); }

    private:
        y2k::help::TipMotion motion_;
    };

    class HoverTooltipPollTimer final : public juce::Timer
    {
    public:
        explicit HoverTooltipPollTimer (WallpaperConsoleWindow& owner) noexcept : owner_ (owner) {}
        void timerCallback() override { owner_.handleHoverTooltipPollTick(); }

    private:
        WallpaperConsoleWindow& owner_;
    };

    struct SliderRow
    {
        juce::Rectangle<int> rowRect;
        juce::Rectangle<int> labelRect;
        juce::Rectangle<int> trackRect;
        juce::Rectangle<int> valueRect;
    };

    struct ToggleCell
    {
        juce::Rectangle<int> hitRect;
    };

    enum InteractiveId : int
    {
        kBtnMinToOrb       = 1,
        kBtnFooterMinToOrb = 2,
        kBtnResetDefaults  = 3,
        kBtnExitWallpaper  = 4,
        kBtnPrevStyle      = 5,
        kBtnStyleMenu      = 6,
        kBtnNextStyle      = 7,
        kBtnPaletteMenu    = 8,
        kBtnThemePalette   = 9,
        kBtnStyleBase      = 10, // 10..12
        kBtnFilterBase     = 20, // 20..25
        kBtnToggleBase     = 30, // 30..33
        kBtnColorBase      = 50  // 50..65
    };

    void ensureDesktopPeerCreated()
    {
        if (! isOnDesktop())
        {
            addToDesktop (0);
           #if JUCE_WINDOWS
            if (auto* peer = getPeer())
                if (peer->getAvailableRenderingEngines().size() > 1)
                    peer->setCurrentRenderingEngine (0);
           #endif
        }
        refreshLocalizedTexts();
    }

    y2k::ui::popup_guard::ResolvedSingleMonitor resolveTargetSingleMonitor (juce::Rectangle<int> hintWorkArea = {}) const
    {
        auto mon = y2k::ui::popup_guard::resolveSingleMonitor (
            isOnDesktop() ? this : nullptr,
            hintWorkArea.isEmpty() ? getBounds() : hintWorkArea,
            preferredWin32HMonitor_);
        if (! hintWorkArea.isEmpty() && mon.logicalWorkArea.isEmpty())
            mon.logicalWorkArea = hintWorkArea;
        if (mon.logicalWorkArea.isEmpty())
            mon.logicalWorkArea = { 0, 0, 1920, 1040 };
        return mon;
    }

    void refreshPreferredMonitorFromCurrentWindow() noexcept
    {
       #if JUCE_WINDOWS
        if (isOnDesktop())
            if (auto* peer = getPeer())
                if (auto* hwnd = reinterpret_cast<HWND> (peer->getNativeHandle()))
                    if (::IsWindow (hwnd))
                        preferredWin32HMonitor_ = ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST);
       #endif
    }

    void flushImmediateWindowPaint() noexcept
    {
       #if JUCE_WINDOWS
        if (auto* peer = getPeer())
            if (auto* hwnd = reinterpret_cast<HWND> (peer->getNativeHandle()))
                if (::IsWindow (hwnd))
                    ::RedrawWindow (hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
       #endif
    }

    void scheduleHoverTooltipCheck (juce::Point<int> localPt, juce::Point<int> screenPt)
    {
        if (! isVisible() || shrinkingToOrb_ || draggingWindow_ || activeSliderIdx_ >= 0
            || ! y2k::help::isEnabled())
        {
            hideHoverTooltip();
            return;
        }

        const int slot = getTooltipSlotForLocalPoint (localPt);
        if (slot == 0)
        {
            hideHoverTooltip (true);
            return;
        }

        lastHoverScreenPt_ = screenPt;
        if (slot != pendingHoverTipSlot_ || pendingHoverTip_.isEmpty())
        {
            pendingHoverTipSlot_ = slot;
            pendingHoverTip_     = buildTooltipForSlot (slot);
            hoverCandidateMs_    = juce::Time::getMillisecondCounter();
            if (tooltipPopup_ != nullptr && tooltipPopup_->isVisible())
                showHoverTooltipAt (pendingHoverTip_, lastHoverScreenPt_);
        }

        if (! hoverPollTimer_.isTimerRunning())
            hoverPollTimer_.startTimer (60);
    }

    void showHoverTooltipAt (const juce::String& tip, juce::Point<int> mouseScreenPos)
    {
        if (tip.isEmpty() || ! y2k::help::isEnabled())
        {
            hideHoverTooltip();
            return;
        }
        if (tooltipPopup_ == nullptr)
            tooltipPopup_ = std::make_unique<ConsoleTooltipPopup>();

        const auto mon = resolveTargetSingleMonitor ({});
        tooltipPopup_->showTip (tip, mouseScreenPos, mon);
        shownTipSlot_     = pendingHoverTipSlot_;
        shownTipScreenPt_ = mouseScreenPos;
    }

    void hideHoverTooltip (bool animate = false)
    {
        pendingHoverTipSlot_ = 0;
        shownTipSlot_        = 0;
        pendingHoverTip_.clear();
        if (tooltipPopup_ != nullptr)
            tooltipPopup_->hideTip (animate);
    }

    void handleHoverTooltipPollTick()
    {
        if (! isVisible() || ! isOnDesktop() || shrinkingToOrb_ || draggingWindow_
            || activeSliderIdx_ >= 0 || ! y2k::help::isEnabled()
            || juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown())
        {
            hideHoverTooltip();
            hoverPollTimer_.stopTimer();
            return;
        }

        const auto mouseScreen = juce::Desktop::getMousePosition();
        if (! getScreenBounds().contains (mouseScreen))
        {
            if (! expanded_)
                updateOrbHover (false, false);
            hideHoverTooltip (true);
            hoverPollTimer_.stopTimer();
            return;
        }

        const auto localPt = getLocalPoint (nullptr, mouseScreen);
        const int  slot    = getTooltipSlotForLocalPoint (localPt);
        if (slot == 0)
        {
            hideHoverTooltip (true);
            return;
        }

        if (slot != pendingHoverTipSlot_ || pendingHoverTip_.isEmpty())
        {
            pendingHoverTipSlot_ = slot;
            pendingHoverTip_     = buildTooltipForSlot (slot);
            hoverCandidateMs_    = juce::Time::getMillisecondCounter();
        }

        const auto elapsed = juce::Time::getMillisecondCounter() - hoverCandidateMs_;
        if (elapsed >= (juce::uint32) kConsoleTipDelayMs)
        {
            const bool alreadyShownAtSamePos = (tooltipPopup_ != nullptr
                                                && tooltipPopup_->isVisible()
                                                && shownTipSlot_ == pendingHoverTipSlot_
                                                && shownTipScreenPt_ == mouseScreen);
            if (! alreadyShownAtSamePos)
                showHoverTooltipAt (pendingHoverTip_, mouseScreen);
        }
    }

    void refreshLocalizedTexts() {}
    void syncControlsFromOptions() {}

    void timerCallback() override
    {
        if (shrinkingToOrb_)
        {
            const double nowMs = juce::Time::getMillisecondCounterHiRes();
            const double rawT  = (nowMs - animStartMs_) / kShrinkAnimDurationMs;
            const float  t     = juce::jlimit (0.0f, 1.0f, static_cast<float> (rawT));
            const float  inv   = 1.0f - t;
            const float  eased = 1.0f - (inv * inv * inv); // cubic ease-out guiding trajectory

            auto lerpInt = [] (int a, int b, float u) noexcept -> int
            {
                return a + static_cast<int> (std::lround (static_cast<float> (b - a) * u));
            };

            if (t >= 1.0f)
            {
                // 纯变形收敛直达静止悬浮球，落地后立即停表，零闪烁动效、零 RDW_ERASE 擦除抖动
                stopTimer();
                shrinkingToOrb_ = false;
                expanded_       = false;
                setBounds (animEndBounds_);
                y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, animTargetMon_, false, 4);
                orbPos_ = getPosition();
                resized();
                repaint();
                flushImmediateWindowPaint();
                return;
            }

            const juce::Rectangle<int> cur (
                lerpInt (animStartBounds_.getX(),      animEndBounds_.getX(),      eased),
                lerpInt (animStartBounds_.getY(),      animEndBounds_.getY(),      eased),
                juce::jmax (animEndBounds_.getWidth(),  lerpInt (animStartBounds_.getWidth(),  animEndBounds_.getWidth(),  eased)),
                juce::jmax (animEndBounds_.getHeight(), lerpInt (animStartBounds_.getHeight(), animEndBounds_.getHeight(), eased)));
            setBounds (cur);
            repaint();
            flushImmediateWindowPaint();
            return;
        }

        if (! expanded_ && isVisible())
        {
            const auto now = juce::Time::getMillisecondCounterHiRes();
            const float delta = (float) (now - orbHoverTickMs_) / (orbHovered_ ? 148.f : 106.f);
            orbHoverTickMs_ = now;
            orbHeat_ = juce::jlimit (0.f, 1.f, orbHeat_ + (orbHovered_ ? delta : -delta));
            repaint();
            if (orbHeat_ > 0.f && orbHeat_ < 1.f)
                return;
        }
        stopTimer();
    }

    void resetOrbInteraction()
    {
        orbHovered_ = orbCloseHovered_ = orbClosePressed_ = false;
        draggingWindow_ = orbMovedOnDrag_ = pointingCursorActive_ = false;
        orbHeat_ = 0.f;
        setMouseCursor (juce::MouseCursor::NormalCursor);
    }

    void updateOrbHover (bool over, bool overClose)
    {
        if (shrinkingToOrb_ || (over == orbHovered_ && overClose == orbCloseHovered_))
            return;

        orbCloseHovered_ = overClose;
        if (over != orbHovered_)
        {
            orbHovered_ = pointingCursorActive_ = over;
            setMouseCursor (over ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            if (WindowTools::prefersReducedMotion())
            {
                stopTimer();
                orbHeat_ = over ? 1.f : 0.f;
            }
            else
            {
                // Expose the close badge on the first frame, even on a quick click.
                if (over)
                    orbHeat_ = juce::jmax (.01f, orbHeat_);
                orbHoverTickMs_ = juce::Time::getMillisecondCounterHiRes();
                startTimerHz (45);
            }
        }
        repaint();
    }

    juce::Rectangle<int> getOrbCloseRect() const noexcept
    {
        const int sz = juce::roundToInt ((float) getWidth() * .28f);
        const int inset = juce::roundToInt ((float) getWidth() * .04f);
        return { getWidth() - sz - inset, inset, sz, sz };
    }

    bool isSliderEnabled (int idx) const noexcept
    {
        const auto opts = PinkXP::getWallpaperOptions();
        if (idx == 0 || idx == 1) // 原壁纸压暗 / 饱和度
            return opts.backdropStyle != PinkXP::WallpaperBackdropStyle::themeBackdrop;
        if (idx == 2) // 滤镜强度
            return opts.retroFilter != PinkXP::WallpaperRetroFilter::none;
        return true; // 仪表透明度
    }

    float getSliderNorm (int idx) const noexcept
    {
        const auto opts = PinkXP::getWallpaperOptions();
        switch (idx)
        {
            case 0: return juce::jlimit (0.0f, 1.0f, opts.wallpaperDimming / 0.85f);
            case 1: return juce::jlimit (0.0f, 1.0f, opts.wallpaperSaturation / 1.50f);
            case 2: return juce::jlimit (0.0f, 1.0f, (opts.filterIntensity - 0.10f) / 0.90f);
            case 3:
            default:
                return juce::jlimit (0.0f, 1.0f, (opts.meterOpacity - 0.15f) / 0.85f);
        }
    }

    juce::String getSliderValueText (int idx) const
    {
        const auto opts = PinkXP::getWallpaperOptions();
        int pct = 100;
        switch (idx)
        {
            case 0: pct = juce::roundToInt (opts.wallpaperDimming    * 100.0f); break;
            case 1: pct = juce::roundToInt (opts.wallpaperSaturation * 100.0f); break;
            case 2: pct = juce::roundToInt (opts.filterIntensity     * 100.0f); break;
            case 3:
            default: pct = juce::roundToInt (opts.meterOpacity       * 100.0f); break;
        }
        return juce::String (pct) + "%";
    }

    void applySliderFromX (int idx, int localX)
    {
        const auto inner = sliders_[idx].trackRect.reduced (2);
        if (inner.getWidth() <= 1)
            return;
        const float t = juce::jlimit (0.0f, 1.0f, (float) (localX - inner.getX()) / (float) inner.getWidth());
        auto opts = PinkXP::getWallpaperOptions();
        bool changed = false;
        switch (idx)
        {
            case 0:
            {
                const float next = std::round (t * 85.0f) * 0.01f;
                changed = (std::abs (next - opts.wallpaperDimming) > 1.0e-5f);
                opts.wallpaperDimming = next;
                break;
            }
            case 1:
            {
                const float next = std::round (t * 150.0f) * 0.01f;
                changed = (std::abs (next - opts.wallpaperSaturation) > 1.0e-5f);
                opts.wallpaperSaturation = next;
                break;
            }
            case 2:
            {
                const float next = std::round ((0.10f + t * 0.90f) * 100.0f) * 0.01f;
                changed = (std::abs (next - opts.filterIntensity) > 1.0e-5f);
                opts.filterIntensity = next;
                break;
            }
            case 3:
            default:
            {
                const float next = std::round ((0.15f + t * 0.85f) * 100.0f) * 0.01f;
                changed = (std::abs (next - opts.meterOpacity) > 1.0e-5f);
                opts.meterOpacity = next;
                break;
            }
        }
        if (! changed)
            return;
        PinkXP::setWallpaperOptions (opts);
        repaint();
    }

    int hitTestInteractiveId (juce::Point<int> pt) const noexcept
    {
        if (minToOrbBtnRect_.contains (pt))      return kBtnMinToOrb;
        if (footerOrbBtnRect_.contains (pt))     return kBtnFooterMinToOrb;
        if (resetBtnRect_.contains (pt))         return kBtnResetDefaults;
        if (exitWallpaperBtnRect_.contains (pt)) return kBtnExitWallpaper;
        if (prevStyleBtnRect_.contains (pt))     return kBtnPrevStyle;
        if (styleMenuBtnRect_.contains (pt))     return kBtnStyleMenu;
        if (nextStyleBtnRect_.contains (pt))     return kBtnNextStyle;
        if (paletteMenuBtnRect_.contains (pt))   return kBtnPaletteMenu;
        if (themePaletteChipRect_.contains (pt)) return kBtnThemePalette;

        for (int i = 0; i < colorSwatchCount_; ++i)
            if (colorSwatchRects_[(size_t) i].contains (pt))
                return kBtnColorBase + i;
        for (int i = 0; i < 3; ++i)
            if (styleRects_[i].contains (pt))
                return kBtnStyleBase + i;
        for (int i = 0; i < 6; ++i)
            if (filterRects_[i].contains (pt))
                return kBtnFilterBase + i;
        for (int i = 0; i < 4; ++i)
            if (toggles_[i].hitRect.contains (pt))
                return kBtnToggleBase + i;
        return 0;
    }

    void notifyAppearanceChanged()
    {
        repaint();
        if (callbacks_.onAppearanceChanged)
            callbacks_.onAppearanceChanged();
    }

    void stepVisualStyle (int delta)
    {
        const auto& order = y2k::ui::skinMenu::browseOrder();
        if (order.empty())
            return;
        const int cur = y2k::ui::skinMenu::currentChoice();
        int idx = 0;
        for (int i = 0; i < (int) order.size(); ++i)
            if (order[(size_t) i] == cur) { idx = i; break; }
        const int n = (int) order.size();
        const int nextIdx = ((idx + delta) % n + n) % n;
        if (y2k::ui::skinMenu::applyChoice (order[(size_t) nextIdx]))
            notifyAppearanceChanged();
    }

    void showVisualStyleMenu()
    {
        hideHoverTooltip();
        juce::PopupMenu menu;
        menu.setLookAndFeel (&getPinkXPLookAndFeel());
        y2k::ui::skinMenu::addChoices (menu, false);

        const auto area = localAreaToGlobal (styleMenuBtnRect_);
        auto options = PinkXP::withFullScreenMenuArea (
            juce::PopupMenu::Options()
                .withTargetComponent (this)
                .withStandardItemHeight (y2k::ui::skinMenu::rowHeight())
                .withDeletionCheck (*this)
                .withTargetScreenArea (area),
            *this);

        juce::Component::SafePointer<WallpaperConsoleWindow> safe (this);
        menu.showMenuAsync (options, [safe] (int res)
        {
            auto* self = safe.getComponent();
            if (self == nullptr || res <= 0)
                return;
            if (y2k::ui::skinMenu::applyChoice (res))
                self->notifyAppearanceChanged();
        });
    }

    void showColorPaletteMenu()
    {
        hideHoverTooltip();
        auto& lib = PinkXP::ThemeLibrary::instance();
        lib.ensureLoadedFromLibraryFile();

        juce::PopupMenu menu;
        menu.setLookAndFeel (&getPinkXPLookAndFeel());
        y2k::ui::skinMenu::addThemePalette (menu);
        menu.addSeparator();

        const auto& themes = PinkXP::getAllThemes();
        const bool isCustom = PinkXP::isCustomThemeActive() && ! y2k::ui::skinMenu::themePaletteSelected();
        for (int i = 0; i < (int) themes.size(); ++i)
        {
            const auto& th = themes[(size_t) i];
            menu.addColouredItem (100 + i, y2k::tr (th.displayName), th.swatch, true,
                                  y2k::ui::skinMenu::fixedPaletteSelected (th.id));
        }

        if (lib.size() > 0)
        {
            menu.addSeparator();
            const juce::String curCustomName = PinkXP::getCustomThemeName().trim();
            for (int i = 0; i < lib.size(); ++i)
            {
                const auto& ut = lib.themes()[(size_t) i];
                const auto rgb = y2kpal::computeSwatchRgb (ut.spec);
                const bool ticked = isCustom && curCustomName == ut.name.trim();
                menu.addColouredItem (1000 + i, ut.name, juce::Colour (rgb.r, rgb.g, rgb.b), true, ticked);
            }
        }

        menu.addSeparator();
        menu.addItem (2000, y2k::tr ("Undo Palette"), PalettePanel::canUndoPreviousPalette());

        const auto area = localAreaToGlobal (paletteMenuBtnRect_);
        auto options = PinkXP::withFullScreenMenuArea (
            juce::PopupMenu::Options()
                .withTargetComponent (this)
                .withDeletionCheck (*this)
                .withTargetScreenArea (area),
            *this);

        juce::Component::SafePointer<WallpaperConsoleWindow> safe (this);
        menu.showMenuAsync (options, [safe] (int res)
        {
            auto* self = safe.getComponent();
            if (self == nullptr || res <= 0)
                return;
            if (res == y2k::ui::skinMenu::matchColoursItem)
            {
                if (y2k::ui::skinMenu::applyChoice (res))
                    self->notifyAppearanceChanged();
                return;
            }
            if (res == 2000)
            {
                if (PalettePanel::undoPreviousPalette())
                    self->notifyAppearanceChanged();
                return;
            }
            if (res >= 100 && res < 100 + (int) PinkXP::getAllThemes().size())
            {
                const auto id = PinkXP::getAllThemes()[(size_t) (res - 100)].id;
                if (! y2k::ui::skinMenu::matchColours() && PinkXP::getCurrentThemeId() == id)
                    return;
                PalettePanel::capturePreviousPaletteSnapshot();
                y2k::ui::skinMenu::setMatchColours (false);
                PinkXP::applyTheme (id);
                self->notifyAppearanceChanged();
                return;
            }
            if (res >= 1000 && res < 2000)
            {
                const int idx = res - 1000;
                auto& themeLib = PinkXP::ThemeLibrary::instance();
                if (idx >= 0 && idx < themeLib.size())
                {
                    PalettePanel::capturePreviousPaletteSnapshot();
                    y2k::ui::skinMenu::setMatchColours (false);
                    themeLib.applyThemeAt (idx);
                    self->notifyAppearanceChanged();
                }
            }
        });
    }

    void triggerButtonAction (int id)
    {
        hideHoverTooltip();
        if (id == kBtnMinToOrb || id == kBtnFooterMinToOrb)
        {
            minimizeToFloatingOrb ({}, {}, /*animate=*/true);
            return;
        }
        if (id == kBtnResetDefaults)
        {
            PinkXP::resetWallpaperOptions();
            repaint();
            return;
        }
        if (id == kBtnExitWallpaper)
        {
            closeFloatingUi();
            if (auto fn = callbacks_.onExitWallpaperRequested)
                fn();
            return;
        }
        if (id == kBtnPrevStyle)
        {
            stepVisualStyle (-1);
            return;
        }
        if (id == kBtnNextStyle)
        {
            stepVisualStyle (+1);
            return;
        }
        if (id == kBtnStyleMenu)
        {
            showVisualStyleMenu();
            return;
        }
        if (id == kBtnPaletteMenu)
        {
            showColorPaletteMenu();
            return;
        }
        if (id == kBtnThemePalette)
        {
            if (y2k::ui::skinMenu::applyChoice (y2k::ui::skinMenu::matchColoursItem))
                notifyAppearanceChanged();
            return;
        }
        if (id >= kBtnColorBase && id < kBtnColorBase + colorSwatchCount_)
        {
            const auto& themes = PinkXP::getAllThemes();
            const int idx = id - kBtnColorBase;
            if (idx >= 0 && idx < (int) themes.size())
            {
                const auto themeId = themes[(size_t) idx].id;
                if (! y2k::ui::skinMenu::matchColours() && PinkXP::getCurrentThemeId() == themeId)
                    return;
                PalettePanel::capturePreviousPaletteSnapshot();
                y2k::ui::skinMenu::setMatchColours (false);
                PinkXP::applyTheme (themeId);
                notifyAppearanceChanged();
            }
            return;
        }

        auto opts = PinkXP::getWallpaperOptions();
        if (id >= kBtnStyleBase && id < kBtnStyleBase + 3)
        {
            opts.backdropStyle = static_cast<PinkXP::WallpaperBackdropStyle> (id - kBtnStyleBase);
            PinkXP::setWallpaperOptions (opts);
            return;
        }
        if (id >= kBtnFilterBase && id < kBtnFilterBase + 6)
        {
            opts.retroFilter = static_cast<PinkXP::WallpaperRetroFilter> (id - kBtnFilterBase);
            PinkXP::setWallpaperOptions (opts);
            return;
        }
        if (id >= kBtnToggleBase && id < kBtnToggleBase + 4)
        {
            switch (id - kBtnToggleBase)
            {
                case 0: opts.alwaysFillFullScreen = ! opts.alwaysFillFullScreen; break;
                case 1: opts.showChartGuides      = ! opts.showChartGuides;      break;
                case 2: opts.autoFadeOnSilence    = ! opts.autoFadeOnSilence;    break;
                case 3: opts.audioReactivePulse   = ! opts.audioReactivePulse;   break;
                default: break;
            }
            PinkXP::setWallpaperOptions (opts);
        }
    }

    void showOrbContextMenu()
    {
        hideHoverTooltip();
        juce::PopupMenu menu;
        menu.setLookAndFeel (&getPinkXPLookAndFeel());
        menu.addItem (1, y2k::tr ("Open Wallpaper Console"));
        menu.addItem (2, y2k::tr ("Exit Wallpaper Mode"));
        menu.addSeparator();
        menu.addItem (3, y2k::tr ("Close Floating Ball"));

        juce::Component::SafePointer<WallpaperConsoleWindow> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options()
                                .withTargetComponent (this)
                                .withTargetScreenArea (getScreenBounds()),
                            [safe] (int res)
                            {
                                auto* self = safe.getComponent();
                                if (self == nullptr || res <= 0)
                                    return;
                                if (res == 1)
                                    self->showExpandedConsole();
                                else if (res == 2 && self->callbacks_.onExitWallpaperRequested)
                                    self->callbacks_.onExitWallpaperRequested();
                                else if (res == 3)
                                    self->closeFloatingUi();
                            });
    }

    void paintShrinkingGuideFrame (juce::Graphics& g)
    {
        // Track the moving window with a smaller version of the final face.
        // At touchdown it has exactly the resting size and no extra frame.
        const auto r = getLocalBounds();
        const int size = juce::roundToInt (std::sqrt ((float) juce::jmin (r.getWidth(), r.getHeight())
                                                       * (float) animEndBounds_.getWidth()));
        paintWallpaperOrb (g, r.withSizeKeepingCentre (size, size), 0.f, false, false);
    }

    void paintFloatingOrb (juce::Graphics& g)
    {
        const float eased = orbHeat_ * orbHeat_ * (3.f - 2.f * orbHeat_);
        paintWallpaperOrb (g, getLocalBounds(), eased, draggingWindow_, orbMovedOnDrag_,
                           orbCloseHovered_, orbClosePressed_);
    }

    static void drawConsoleLabel (juce::Graphics& g, const juce::String& label,
                                  juce::Rectangle<int> bounds, juce::Justification align, juce::Font font)
    {
        if (bounds.isEmpty()) return;
        const float width = PinkXP::SymbolGlyphs::getTextWidth (label, font);
        if (width > bounds.getWidth())
            font.setHorizontalScale (font.getHorizontalScale() * (float) bounds.getWidth() / (width + 1.f));
        PinkXP::SymbolGlyphs::drawText (g, label, bounds, align, font);
    }

    void paintPixelButton (juce::Graphics& g,
                           juce::Rectangle<int> rc,
                           const juce::String& text,
                           int btnId,
                           bool selected,
                           bool primaryAccent = false,
                           bool enabled = true)
    {
        if (rc.isEmpty())
            return;
        const bool isDown  = enabled && (pressedBtnId_ == btnId);
        const bool isHover = enabled && (hoveredBtnId_ == btnId);

        juce::Colour fill = PinkXP::btnFace;
        if (selected || primaryAccent)
            fill = isHover ? PinkXP::sel.brighter (0.10f) : PinkXP::sel;
        else if (isHover)
            fill = PinkXP::pink100;

        if (isDown || selected)
            PinkXP::drawPressed (g, rc, fill);
        else
            PinkXP::drawRaised (g, rc, fill);

        const auto font = PinkXP::SymbolGlyphs::getFont (text, 10.5f,
                                                         (selected || primaryAccent) ? juce::Font::bold : juce::Font::plain);
        auto inkCol = PinkXP::readableInkOn (fill);
        if (! enabled)
            inkCol = inkCol.withAlpha (0.45f);
        auto label = rc.reduced (4, 1);
        if (PinkXP::Millennium::enabled())
        {
            namespace panel = y2k::ui::devicePanel;
            using PinkXP::Millennium::Glyph;
            if (btnId == kBtnMinToOrb)
                return panel::glyph (g, rc.reduced (2), Glyph::minimise, inkCol, panel::detail (fill));
            if (btnId <= kBtnExitWallpaper
                && label.getWidth() > PinkXP::SymbolGlyphs::getTextWidth (text, font) + PinkXP::ui (22))
            {
                const auto type = btnId == kBtnResetDefaults ? Glyph::reset :
                                  btnId == kBtnExitWallpaper ? Glyph::close : Glyph::minimise;
                panel::glyph (g, label.removeFromLeft (PinkXP::ui (18)), type, inkCol, panel::detail (fill));
            }
        }
        g.setColour (inkCol);
        drawConsoleLabel (g, text, label, juce::Justification::centred, font);
    }

    void paintExpandedConsole (juce::Graphics& g)
    {
        const auto full = getLocalBounds();
        const auto bodyInk = PinkXP::readableInkOn (PinkXP::face);
        const auto guideInk = PinkXP::readableInkOn (PinkXP::content);
        // A clean wallpaper disables the meter backplates globally. This
        // separate, interactive window must retain its own material and mask.
        if (PinkXP::getCurrentSkin() == PinkXP::SkinId::glass)
        {
            PinkXP::Liquid::drawPopupPanel (g, full, PinkXP::face, PinkXP::accent2);
            juce::Graphics::ScopedSaveState clip (g);
            PinkXP::Liquid::clipPopupInterior (g, full);
            PinkXP::Liquid::drawBar (g, titleBarRect_, false);
            const auto title = y2k::tr ("Y2Kmeter Wallpaper Console");
            const auto area = titleBarRect_.withTrimmedLeft (PinkXP::ui (28))
                                           .withRight (minToOrbBtnRect_.getX() - PinkXP::ui (6));
            g.setColour (PinkXP::readableInkOn (PinkXP::face, 7.f));
            drawConsoleLabel (g, title, area, juce::Justification::centredLeft,
                                            PinkXP::captionFont (title, 11.5f));
        }
        else
        {
            PinkXP::drawRaised (g, full, PinkXP::face);
            PinkXP::drawPinkTitleBar (g, titleBarRect_, "Y2Kmeter Wallpaper Console", 11.5f);
        }

        // 右上角关闭按钮 [X]：关闭弹框时触发缩小变成小悬浮球的变形动画
        paintPixelButton (g, minToOrbBtnRect_, "X", kBtnMinToOrb, false);

        // 2) 顶部引导提示条（引导用户关闭/最小化遮挡窗口即可看到桌面图标下方的动态壁纸）
        PinkXP::drawSunken (g, guideBoxRect_, PinkXP::content);
        g.setColour (PinkXP::sel);
        g.fillRect (guideBoxRect_.getX() + 2, guideBoxRect_.getY() + 2, PinkXP::ui (4), guideBoxRect_.getHeight() - 4);

        const auto tipTitle = y2k::tr ("Live Wallpaper Active Below Desktop Icons");
        const auto tipBody  = y2k::tr ("Minimize or close windows in front to see your desktop wallpaper replaced by Y2Kmeter live meters.");
        const auto tipTitleFont = PinkXP::SymbolGlyphs::getFont (tipTitle, 10.5f, juce::Font::bold);
        const auto tipBodyFont  = PinkXP::SymbolGlyphs::getFont (tipBody,  10.0f, juce::Font::plain);

        auto tipTextArea = guideBoxRect_.reduced (PinkXP::ui (12), PinkXP::ui (5));
        g.setColour (guideInk);
        drawConsoleLabel (g, tipTitle, tipTextArea.removeFromTop (PinkXP::ui (18)),
                                        juce::Justification::centredLeft, tipTitleFont);
        g.setColour (guideInk.withAlpha (0.82f));
        drawConsoleLabel (g, tipBody, tipTextArea,
                                        juce::Justification::centredLeft, tipBodyFont);

        const auto opts = PinkXP::getWallpaperOptions();
        const int pad   = PinkXP::ui (10);
        const int innerW = full.getWidth() - pad * 2;

        auto drawSectionTitle = [&] (int y, const char* key)
        {
            const auto s = y2k::tr (key);
            const auto f = PinkXP::SymbolGlyphs::getFont (s, 10.5f, juce::Font::bold);
            g.setColour (bodyInk);
            drawConsoleLabel (g, s, { pad, y, innerW, PinkXP::ui (16) },
                                            juce::Justification::centredLeft, f);
        };

        // 3) 底景样式 3 选 1
        drawSectionTitle (sectionBackdropY_, "Wallpaper Backdrop");
        static const char* const kStyleLabels[3] = {
            "Theme Backdrop",
            "Original / Clean Curves",
            "Original / With Backplates"
        };
        for (int i = 0; i < 3; ++i)
        {
            paintPixelButton (g, styleRects_[i], y2k::tr (kStyleLabels[i]),
                              kBtnStyleBase + i,
                              static_cast<int> (opts.backdropStyle) == i);
        }

        // 3.5) 主题与配色（风格步进 + 下拉 + 配色下拉 + 13 枚快捷色票）
        drawSectionTitle (sectionThemeY_, "Theme & Colors");
        paintPixelButton (g, prevStyleBtnRect_, "<", kBtnPrevStyle, false);
        paintPixelButton (g, nextStyleBtnRect_, ">", kBtnNextStyle, false);

        auto paintDropdownButton = [&] (juce::Rectangle<int> rc, const juce::String& text,
                                        int btnId, bool showColourChip)
        {
            if (rc.isEmpty())
                return;
            const bool isDown  = (pressedBtnId_ == btnId);
            const bool isHover = (hoveredBtnId_ == btnId);
            const juce::Colour fill = isHover ? PinkXP::pink100 : PinkXP::btnFace;
            if (isDown) PinkXP::drawPressed (g, rc, fill);
            else        PinkXP::drawRaised  (g, rc, fill);

            const auto inkCol = PinkXP::readableInkOn (fill);
            auto inner = rc.reduced (PinkXP::ui (5), 2);
            const int arrowW = PinkXP::ui (10);
            const auto arrowBox = inner.removeFromRight (arrowW);
            const int cx = arrowBox.getCentreX();
            const int cy = arrowBox.getCentreY();
            g.setColour (inkCol);
            g.fillRect (cx - 3, cy - 1, 7, 1);
            g.fillRect (cx - 2, cy,     5, 1);
            g.fillRect (cx - 1, cy + 1, 3, 1);
            g.fillRect (cx,     cy + 2, 1, 1);

            if (showColourChip)
            {
                const int chipSz = juce::jmin (inner.getHeight() - 2, PinkXP::ui (14));
                const auto chipRc = inner.removeFromLeft (chipSz).withSizeKeepingCentre (chipSz, chipSz);
                if (y2k::ui::skinMenu::themePaletteSelected())
                    y2k::ui::paletteSelection::themeChip (g, chipRc, false, false);
                else
                    y2k::ui::paletteSelection::sample (g, chipRc, PinkXP::getCurrentTheme().swatch, false);
                inner.removeFromLeft (PinkXP::ui (5));
            }

            const auto font = PinkXP::SymbolGlyphs::getFont (text, 10.0f, juce::Font::bold);
            g.setColour (inkCol);
            drawConsoleLabel (g, text, inner, juce::Justification::centredLeft, font);
        };

        paintDropdownButton (styleMenuBtnRect_,
                             y2k::trf ("Style: {0}", y2k::ui::skinMenu::currentName()),
                             kBtnStyleMenu, false);
        paintDropdownButton (paletteMenuBtnRect_,
                             y2k::ui::skinMenu::activePaletteLabel(),
                             kBtnPaletteMenu, true);

        const bool themePalSelected = y2k::ui::skinMenu::themePaletteSelected();
        y2k::ui::paletteSelection::themeChip (g, themePaletteChipRect_,
                                              themePalSelected,
                                              hoveredBtnId_ == kBtnThemePalette || pressedBtnId_ == kBtnThemePalette);

        const auto& allThemes = PinkXP::getAllThemes();
        for (int i = 0; i < colorSwatchCount_ && i < (int) allThemes.size(); ++i)
        {
            const auto& th = allThemes[(size_t) i];
            const auto rc = colorSwatchRects_[(size_t) i];
            const bool selected = y2k::ui::skinMenu::fixedPaletteSelected (th.id);
            const bool hot      = (hoveredBtnId_ == kBtnColorBase + i) || (pressedBtnId_ == kBtnColorBase + i);
            y2k::ui::paletteSelection::sample (g, rc, th.swatch, selected);
            if (hot && ! selected)
            {
                g.setColour (PinkXP::readableInkOn (PinkXP::face));
                g.drawRect (rc.expanded (1), 1);
            }
        }

        // 4) 6 款壁纸复古滤镜 + 4 条像素滑条
        drawSectionTitle (sectionFilterY_, "Retro Filter & Tone");
        static const char* const kFilterLabels[6] = {
            "None",
            "CRT Scanlines",
            "Y2K Pixel Mosaic",
            "VHS Tape Bleed",
            "Theme Duotone",
            "Phosphor Terminal"
        };
        for (int i = 0; i < 6; ++i)
        {
            paintPixelButton (g, filterRects_[i], y2k::tr (kFilterLabels[i]),
                              kBtnFilterBase + i,
                              static_cast<int> (opts.retroFilter) == i);
        }

        static const char* const kSliderLabels[4] = {
            "Wallpaper Dimming",
            "Wallpaper Saturation",
            "Filter Intensity",
            "Meter Opacity"
        };
        for (int i = 0; i < 4; ++i)
        {
            const bool en       = isSliderEnabled (i);
            const auto lbl      = y2k::tr (kSliderLabels[i]);
            const auto val      = getSliderValueText (i);
            const auto lblFont  = PinkXP::SymbolGlyphs::getFont (lbl, 10.0f, juce::Font::plain);
            const auto valFont  = PinkXP::getFont (10.0f, juce::Font::bold);
            const auto textCol  = en ? bodyInk : bodyInk.withAlpha (0.45f);

            g.setColour (textCol);
            drawConsoleLabel (g, lbl, sliders_[i].labelRect, juce::Justification::centredLeft, lblFont);
            drawConsoleLabel (g, val, sliders_[i].valueRect, juce::Justification::centredRight, valFont);

            const auto trk = sliders_[i].trackRect;
            PinkXP::drawSunken (g, trk, PinkXP::content);
            const auto inner = trk.reduced (2);
            const float norm = getSliderNorm (i);
            const int fillW  = juce::jlimit (0, inner.getWidth(), (int) std::lround ((float) inner.getWidth() * norm));
            if (fillW > 0)
            {
                g.setColour (en ? PinkXP::sel : PinkXP::shdw);
                g.fillRect (inner.getX(), inner.getY(), fillW, inner.getHeight());
            }

            const int thumbW = juce::jmax (8, PinkXP::ui (9));
            const int thumbH = juce::jmax (14, trk.getHeight() + PinkXP::ui (4));
            const int travel = juce::jmax (1, inner.getWidth() - thumbW);
            const int thumbX = inner.getX() + (int) std::lround ((float) travel * norm);
            const juce::Rectangle<int> thumb (thumbX, trk.getCentreY() - thumbH / 2, thumbW, thumbH);
            if (PinkXP::Millennium::enabled())
                PinkXP::Millennium::drawGrip (g, thumb, PinkXP::btnFace, false, activeSliderIdx_ == i);
            else if (activeSliderIdx_ == i)
                PinkXP::drawPressed (g, thumb, PinkXP::btnFace);
            else
                PinkXP::drawRaised (g, thumb, PinkXP::btnFace);
        }

        // 5) 布局铺满与音频联动复选框
        drawSectionTitle (sectionBehaviorY_, "Wallpaper Layout & Behavior");
        const bool toggleVals[4] = {
            opts.alwaysFillFullScreen,
            opts.showChartGuides,
            opts.autoFadeOnSilence,
            opts.audioReactivePulse
        };
        static const char* const kToggleLabels[4] = {
            "Always Fill Full Screen",
            "Show Chart Grids & Scale Labels",
            "Auto-Fade Meters on Silence",
            "Audio-Reactive Wallpaper Pulse"
        };
        for (int i = 0; i < 4; ++i)
        {
            const auto rc = toggles_[i].hitRect;
            if (hoveredBtnId_ == kBtnToggleBase + i)
            {
                g.setColour (PinkXP::pink100.withAlpha (0.45f));
                g.fillRect (rc);
            }
            const int boxSz = juce::jmax (12, PinkXP::ui (13));
            const juce::Rectangle<int> box (rc.getX() + 2, rc.getCentreY() - boxSz / 2, boxSz, boxSz);
            const bool device = PinkXP::Millennium::enabled();
            if (device)
                y2k::ui::devicePanel::checkBox (g, box, toggleVals[i], hoveredBtnId_ == kBtnToggleBase + i);
            else
                PinkXP::drawSunken (g, box, toggleVals[i] ? PinkXP::sel : PinkXP::content);
            if (!device && toggleVals[i])
            {
                g.setColour (PinkXP::readableInkOn (PinkXP::sel));
                const float x0 = (float) box.getX() + (float) boxSz * 0.20f;
                const float y0 = (float) box.getY() + (float) boxSz * 0.52f;
                const float x1 = (float) box.getX() + (float) boxSz * 0.44f;
                const float y1 = (float) box.getY() + (float) boxSz * 0.76f;
                const float x2 = (float) box.getX() + (float) boxSz * 0.82f;
                const float y2 = (float) box.getY() + (float) boxSz * 0.24f;
                g.drawLine (x0, y0, x1, y1, 2.0f);
                g.drawLine (x1, y1, x2, y2, 2.0f);
            }

            const auto lbl = y2k::tr (kToggleLabels[i]);
            const auto f   = PinkXP::SymbolGlyphs::getFont (lbl, 10.0f, juce::Font::plain);
            g.setColour (hoveredBtnId_ == kBtnToggleBase + i
                         ? PinkXP::readableInkOn (PinkXP::face.overlaidWith (PinkXP::pink100.withAlpha (0.45f)))
                         : bodyInk);
            drawConsoleLabel (g, lbl,
                                            rc.withTrimmedLeft (box.getRight() - rc.getX() + PinkXP::ui (6)),
                                            juce::Justification::centredLeft, f);
        }

        // 6) 底部分隔硬线 + [恢复默认] + [收起为悬浮球] + [退出壁纸模式]
        if (PinkXP::Millennium::enabled())
            PinkXP::Millennium::drawDivider (g, { pad, footerSepY_, innerW, 2 }, PinkXP::face);
        else
        {
            g.setColour (PinkXP::shdw);
            g.fillRect (pad, footerSepY_, innerW, 1);
            g.setColour (PinkXP::hl);
            g.fillRect (pad, footerSepY_ + 1, innerW, 1);
        }

        paintPixelButton (g, resetBtnRect_, y2k::tr ("Reset Wallpaper Options"),
                          kBtnResetDefaults, false, false,
                          PinkXP::hasNonDefaultWallpaperOptions());
        paintPixelButton (g, footerOrbBtnRect_, y2k::tr ("Minimize to Floating Ball"),
                          kBtnFooterMinToOrb, false, false, true);
        paintPixelButton (g, exitWallpaperBtnRect_, y2k::tr ("Exit Wallpaper Mode"),
                          kBtnExitWallpaper, false, true, true);
    }

    Callbacks            callbacks_;
    bool                 expanded_               = true;
    bool                 shrinkingToOrb_         = false;
    double               animStartMs_            = 0.0;
    juce::Rectangle<int> animStartBounds_        {};
    juce::Rectangle<int> animEndBounds_          {};
    y2k::ui::popup_guard::ResolvedSingleMonitor animTargetMon_ {};
    void*                preferredWin32HMonitor_ = nullptr;
    double               orbHoverTickMs_         = 0.0;
    float                orbHeat_                = 0.f;
    bool                 orbHovered_             = false;
    bool                 orbCloseHovered_        = false;
    bool                 orbClosePressed_        = false;
    bool                 orbMovedOnDrag_         = false;
    bool                 draggingWindow_         = false;
    int                  activeSliderIdx_        = -1;
    int                  hoveredBtnId_           = 0;
    int                  pressedBtnId_           = 0;
    bool                 pointingCursorActive_   = false;
    juce::Point<int>     dragStartMouseScreen_   {};
    juce::Point<int>     dragStartWinOrigin_     {};
    juce::Point<int>     orbPos_                 {};
    juce::Rectangle<int> lastDialogBounds_       {};

    std::unique_ptr<ConsoleTooltipPopup> tooltipPopup_;
    HoverTooltipPollTimer                hoverPollTimer_      { *this };
    juce::String                         pendingHoverTip_;
    int                                  pendingHoverTipSlot_ = 0;
    int                                  shownTipSlot_        = 0;
    juce::Point<int>                     shownTipScreenPt_    {};
    juce::Point<int>                     lastHoverScreenPt_   {};
    juce::uint32                         hoverCandidateMs_    = 0;

    juce::Rectangle<int> titleBarRect_;
    juce::Rectangle<int> minToOrbBtnRect_;
    juce::Rectangle<int> guideBoxRect_;
    int                  sectionBackdropY_ = 0;
    int                  sectionThemeY_    = 0;
    int                  sectionFilterY_   = 0;
    int                  sectionBehaviorY_ = 0;
    int                  footerSepY_       = 0;
    juce::Rectangle<int> styleRects_[3];
    juce::Rectangle<int> prevStyleBtnRect_;
    juce::Rectangle<int> styleMenuBtnRect_;
    juce::Rectangle<int> nextStyleBtnRect_;
    juce::Rectangle<int> paletteMenuBtnRect_;
    juce::Rectangle<int> themePaletteChipRect_;
    std::array<juce::Rectangle<int>, kMaxColorSwatches> colorSwatchRects_ {};
    int                  colorSwatchCount_ = 0;
    juce::Rectangle<int> filterRects_[6];
    SliderRow            sliders_[4];
    ToggleCell           toggles_[4];
    juce::Rectangle<int> resetBtnRect_;
    juce::Rectangle<int> footerOrbBtnRect_;
    juce::Rectangle<int> exitWallpaperBtnRect_;

    int themeSubToken_  = 0;
    int wpOptsSubToken_ = 0;
    int langSubToken_   = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WallpaperConsoleWindow)
};

} // namespace y2k::standalone
