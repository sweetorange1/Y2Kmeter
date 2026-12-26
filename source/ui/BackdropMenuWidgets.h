#pragma once

// ==========================================================
// BackdropMenuWidgets.h
//   背景模式子菜单内嵌的透明度控制条（PopupMenu::CustomComponent）。
//   · 与布局预设侧窗共用样式，随当前主题和调色盘绘制；
//   · 拖动滑条不关闭菜单（isTriggeredAutomatically = false），实时生效；
//   · 同时供底部工具栏 [SKIN] -> Backdrop Mode 子菜单与 Windows 系统托盘菜单复用。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/AcidMetal.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/PinkXPStyle.h"
#include "source/i18n/Localisation.h"

#include <cmath>
#include <functional>

namespace y2k::ui
{
    inline juce::Font backdropLabelFont (const juce::String& label, int style = juce::Font::plain)
    {
        return PinkXP::controlLabelFont (label, PinkXP::SymbolGlyphs::getFont (label, 10.5f, style));
    }

    inline juce::Colour backdropOptionInk (juce::Graphics& g, juce::Rectangle<int> r, bool hot, float alpha = .45f)
    {
        const auto ink = PinkXP::Desktop::enabled() ? PinkXP::Desktop::bodyInk() : PinkXP::ink;
        if (! hot)
            return ink;
        r.reduce (2, 1);
        if (PinkXP::Millennium::enabled())
        {
            const auto base = PinkXP::btnFace.interpolatedWith (PinkXP::sel, alpha);
            PinkXP::Millennium::drawKey (g, r, base, PinkXP::Millennium::Relief::pressed);
            return PinkXP::readableInkOn (base);
        }
        if (PinkXP::Desktop::enabled())
        {
            const auto highlight = PinkXP::Desktop::menuHighlight();
            g.setColour (highlight);
            g.fillRect (r);
            return PinkXP::readableInkOn (highlight);
        }
        if (PinkXP::Liquid::enabled() || PinkXP::Metal::enabled())
        {
            g.setColour (PinkXP::sel.withAlpha (.16f));
            g.fillRoundedRectangle (r.toFloat(), (float) PinkXP::ui (5));
        }
        else
        {
            g.setColour (PinkXP::pink100.withAlpha (alpha));
            g.fillRect (r);
        }
        return ink;
    }

    class BackdropOpacitySliderItem final : public juce::PopupMenu::CustomComponent
    {
    public:
        explicit BackdropOpacitySliderItem (std::function<void (float)> onChanged = {})
            : juce::PopupMenu::CustomComponent (false /*isTriggeredAutomatically*/),
              onChanged_ (std::move (onChanged))
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void getIdealSize (int& idealWidth, int& idealHeight) override
        {
            idealWidth  = juce::jmax (220, PinkXP::ui (236));
            idealHeight = juce::jmax (28,  PinkXP::ui (30));
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds();
            const bool active = PinkXP::isOsWindowTransparentBackdrop();
            const float opacity = PinkXP::getTransparentOpacity();
            const int pct = juce::jlimit ((int) std::lround (PinkXP::kMinTransparentOpacity * 100.0f),
                                          100,
                                          (int) std::lround (opacity * 100.0f));

            // 轻微底纹区分（悬停/拖动时给出反馈）
            const auto ink = backdropOptionInk (g, bounds, dragging_ || hovered_, .35f);

            const auto labelStr = y2k::tr ("Opacity");
            const auto valueStr = juce::String (pct) + "%";
            const auto font = backdropLabelFont (labelStr);
            const auto valFont = PinkXP::getFont (10.5f, juce::Font::plain);

            const int padX = PinkXP::ui (10);
            const int labelW = juce::jmax (PinkXP::ui (48),
                                           (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (labelStr, font)) + PinkXP::ui (6));
            const int valW   = juce::jmax (PinkXP::ui (38),
                                           (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth ("100%", valFont)) + PinkXP::ui (4));

            auto row = bounds.reduced (padX, 0);
            const auto labelArea = row.removeFromLeft (labelW);
            const auto valArea   = row.removeFromRight (valW);
            const auto trackArea = computeTrackBounds (row);

            const auto textCol = active ? ink : ink.withAlpha (0.60f);

            g.setColour (textCol);
            PinkXP::SymbolGlyphs::drawText (g, labelStr, labelArea, juce::Justification::centredLeft, font);

            g.setColour (textCol);
            PinkXP::SymbolGlyphs::drawText (g, valueStr, valArea, juce::Justification::centredRight, valFont);

            const float norm = juce::jlimit (0.0f, 1.0f,
                                             (opacity - PinkXP::kMinTransparentOpacity)
                                             / (1.0f - PinkXP::kMinTransparentOpacity));
            if (PinkXP::Liquid::enabled())
            {
                PinkXP::Liquid::drawSlider (g, trackArea, norm, active ? PinkXP::sel : PinkXP::shdw, dragging_);
                return;
            }
            const bool desktop = PinkXP::Desktop::enabled();
            const bool metal = PinkXP::Metal::enabled();
            const auto accent = desktop ? PinkXP::Desktop::menuHighlight() : PinkXP::sel;
            if (metal)
                PinkXP::Metal::drawReadout (g, trackArea);
            else
                PinkXP::drawSunken (g, trackArea, desktop ? PinkXP::Desktop::menuPaper() : PinkXP::content);
            const auto inner = trackArea.reduced (2);

            const int fillW = juce::jlimit (0, inner.getWidth(),
                                            (int) std::lround ((float) inner.getWidth() * norm));
            if (fillW > 0 && inner.getHeight() > 0)
            {
                g.setColour (active ? accent : PinkXP::shdw);
                if (PinkXP::Millennium::enabled())
                    PinkXP::Millennium::drawCell (g, inner.withWidth (fillW), active ? accent : PinkXP::shdw, true);
                else if (metal)
                    g.fillRoundedRectangle (inner.withWidth (fillW).toFloat(), inner.getHeight() * .5f);
                else
                    g.fillRect (inner.getX(), inner.getY(), fillW, inner.getHeight());
            }

            // 硬边像素滑块把手
            const int thumbW = juce::jmax (8, PinkXP::ui (9));
            const int thumbH = juce::jmax (14, trackArea.getHeight() + PinkXP::ui (4));
            const int travel = juce::jmax (1, inner.getWidth() - thumbW);
            const int thumbX = inner.getX() + (int) std::lround ((float) travel * norm);
            const int thumbY = trackArea.getCentreY() - thumbH / 2;
            const juce::Rectangle<int> thumb (thumbX, thumbY, thumbW, thumbH);

            if (PinkXP::Millennium::enabled())
                PinkXP::Millennium::drawGrip (g, thumb.expanded (1, 0), PinkXP::btnFace, false, dragging_);
            else if (metal)
                PinkXP::Metal::drawControl (g, thumb.expanded (2, 0), PinkXP::btnFace, dragging_, hovered_);
            else if (desktop)
                PinkXP::Desktop::drawControl (g, thumb, PinkXP::Desktop::dialogPaper(), dragging_, hovered_);
            else if (dragging_)
                PinkXP::drawPressed (g, thumb, PinkXP::btnFace);
            else
                PinkXP::drawRaised (g, thumb, PinkXP::btnFace);
        }

        void mouseEnter (const juce::MouseEvent&) override
        {
            hovered_ = true;
            repaint();
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            hovered_ = false;
            repaint();
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            dragging_ = true;
            applyFromX (e.x);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging_)
                return;
            applyFromX (e.x);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging_)
            {
                dragging_ = false;
                repaint();
            }
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f)
                return;
            const float step = (wheel.deltaY > 0.0f) ? 0.05f : -0.05f;
            const float next = quantisePercent (PinkXP::getTransparentOpacity() + step);
            applyOpacity (next);
        }

    private:
        juce::Rectangle<int> computeTrackBounds (juce::Rectangle<int> midArea) const noexcept
        {
            const auto trackHost = midArea.reduced (PinkXP::ui (6), 0);
            const int trackH = juce::jmax (10, PinkXP::ui (10));
            return { trackHost.getX(), trackHost.getCentreY() - trackH / 2,
                     juce::jmax (24, trackHost.getWidth()), trackH };
        }

        juce::Rectangle<int> getTrackArea() const
        {
            const auto bounds = getLocalBounds();
            const auto labelStr = y2k::tr ("Opacity");
            const auto font = backdropLabelFont (labelStr);
            const auto valFont = PinkXP::getFont (10.5f, juce::Font::plain);

            const int padX = PinkXP::ui (10);
            const int labelW = juce::jmax (PinkXP::ui (48),
                                           (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (labelStr, font)) + PinkXP::ui (6));
            const int valW   = juce::jmax (PinkXP::ui (38),
                                           (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth ("100%", valFont)) + PinkXP::ui (4));

            auto row = bounds.reduced (padX, 0);
            row.removeFromLeft (labelW);
            row.removeFromRight (valW);
            return computeTrackBounds (row);
        }

        static float quantisePercent (float raw) noexcept
        {
            const float clamped = juce::jlimit (PinkXP::kMinTransparentOpacity, 1.0f, raw);
            return juce::jlimit (PinkXP::kMinTransparentOpacity, 1.0f,
                                 std::round (clamped * 100.0f) * 0.01f);
        }

        void applyFromX (int localX)
        {
            const auto inner = getTrackArea().reduced (2);
            if (inner.getWidth() <= 1)
                return;
            const float t = juce::jlimit (0.0f, 1.0f,
                                          (float) (localX - inner.getX()) / (float) inner.getWidth());
            const float v = PinkXP::kMinTransparentOpacity + t * (1.0f - PinkXP::kMinTransparentOpacity);
            applyOpacity (quantisePercent (v));
        }

        void applyOpacity (float v)
        {
            PinkXP::setTransparentOpacity (v);
            if (onChanged_)
                onChanged_ (v);
            repaint();
        }

        std::function<void (float)> onChanged_;
        bool hovered_  = false;
        bool dragging_ = false;
    };

    inline void addBackdropOpacitySliderItem (juce::PopupMenu& menu,
                                              int itemId = 199,
                                              std::function<void (float)> onChanged = {})
    {
        menu.addCustomItem (itemId,
                            std::make_unique<BackdropOpacitySliderItem> (std::move (onChanged)));
    }

    // ----------------------------------------------------------
    // BackdropVisibilityCheckboxItem —— 不关菜单的硬边像素复选框项
    //   用于在「透明 / 绿幕 / 透明穿底」下自由组合需要保留的界面元素，
    //   连续勾选多个元素无需反复重新打开菜单，实时生效。
    // ----------------------------------------------------------
    class BackdropVisibilityCheckboxItem final : public juce::PopupMenu::CustomComponent
    {
    public:
        BackdropVisibilityCheckboxItem (juce::String labelKey,
                                        std::function<bool()> getter,
                                        std::function<void (bool)> setter)
            : juce::PopupMenu::CustomComponent (false /*isTriggeredAutomatically*/),
              labelKey_ (std::move (labelKey)),
              getter_ (std::move (getter)),
              setter_ (std::move (setter))
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void getIdealSize (int& idealWidth, int& idealHeight) override
        {
            const auto text = y2k::tr (labelKey_);
            const auto font = backdropLabelFont (text);
            const int textW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (text, font));
            idealWidth  = juce::jmax (PinkXP::ui (216), textW + PinkXP::ui (42));
            idealHeight = juce::jmax (24, PinkXP::ui (25));
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds();
            const bool checked = getter_ ? getter_() : false;

            const auto ink = backdropOptionInk (g, bounds, hovered_);

            const int boxSz = juce::jmax (12, PinkXP::ui (13));
            const int boxX  = bounds.getX() + PinkXP::ui (10);
            const int boxY  = bounds.getCentreY() - boxSz / 2;
            const juce::Rectangle<int> box (boxX, boxY, boxSz, boxSz);

            const auto fill = checked ? PinkXP::sel : PinkXP::content;
            if (PinkXP::Millennium::enabled())
                devicePanel::checkBox (g, box, checked, hovered_);
            else if (PinkXP::Desktop::enabled())
                PinkXP::Desktop::drawCheck (g, box, checked, isMouseButtonDown(), hovered_);
            else if (PinkXP::Liquid::enabled())
                PinkXP::Liquid::drawSurface (g, box.toFloat(), checked ? PinkXP::Liquid::Surface::key
                                                                       : PinkXP::Liquid::Surface::well,
                                              fill, PinkXP::chartAnchor, boxSz * .34f);
            else if (PinkXP::Metal::enabled())
                PinkXP::Metal::drawControl (g, box, fill, isMouseButtonDown(), hovered_, checked);
            else
                PinkXP::drawSunken (g, box, fill);
            if (checked && ! PinkXP::Desktop::enabled() && ! PinkXP::Millennium::enabled())
            {
                const auto checkCol = PinkXP::readableInkOn (PinkXP::sel);
                g.setColour (checkCol);
                const float x0 = (float) box.getX() + (float) boxSz * 0.22f;
                const float y0 = (float) box.getY() + (float) boxSz * 0.52f;
                const float x1 = (float) box.getX() + (float) boxSz * 0.43f;
                const float y1 = (float) box.getY() + (float) boxSz * 0.74f;
                const float x2 = (float) box.getX() + (float) boxSz * 0.80f;
                const float y2 = (float) box.getY() + (float) boxSz * 0.26f;
                g.drawLine (x0, y0, x1, y1, 2.0f);
                g.drawLine (x1, y1, x2, y2, 2.0f);
            }

            const auto text = y2k::tr (labelKey_);
            const auto font = backdropLabelFont (text);
            const auto textArea = bounds.withTrimmedLeft (box.getRight() + PinkXP::ui (8))
                                        .withTrimmedRight (PinkXP::ui (8));
            g.setColour (ink);
            PinkXP::SymbolGlyphs::drawText (g, text, textArea, juce::Justification::centredLeft, font);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            if (getter_ && setter_)
                setter_ (! getter_());
            if (auto* parent = getParentComponent())
                parent->repaint();
            else
                repaint();
        }

    private:
        juce::String labelKey_;
        std::function<bool()> getter_;
        std::function<void (bool)> setter_;
        bool hovered_ = false;
    };

    class BackdropVisibilityResetItem final : public juce::PopupMenu::CustomComponent
    {
    public:
        BackdropVisibilityResetItem()
            : juce::PopupMenu::CustomComponent (false /*isTriggeredAutomatically*/)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setRepaintsOnMouseActivity (true);
        }

        void getIdealSize (int& idealWidth, int& idealHeight) override
        {
            const auto text = y2k::tr ("Reset to Clean Overlay");
            const auto font = backdropLabelFont (text);
            idealWidth  = juce::jmax (PinkXP::ui (216),
                                      (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (text, font)) + PinkXP::ui (24));
            idealHeight = juce::jmax (24, PinkXP::ui (25));
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds();
            const bool active = PinkXP::hasAnyBackdropVisibilityOverride();
            const bool hot = hovered_ && active;
            const bool down = hot && isMouseButtonDown();
            const auto r = bounds.reduced (2, 1);
            auto ink = PinkXP::readableInkOn (PinkXP::btnFace);
            if (PinkXP::Desktop::enabled())
            {
                PinkXP::Desktop::drawControl (g, r, PinkXP::Desktop::dialogPaper(), down, hot);
                ink = PinkXP::Desktop::bodyInk();
            }
            else if (PinkXP::Liquid::enabled())
                PinkXP::Liquid::drawControl (g, r, PinkXP::btnFace, down, hot);
            else if (PinkXP::Metal::enabled())
                PinkXP::Metal::drawControl (g, r, PinkXP::btnFace, down, hot);
            else
                ink = backdropOptionInk (g, bounds, hot);
            const auto text = y2k::tr ("Reset to Clean Overlay");
            const auto font = backdropLabelFont (text);
            g.setColour (active ? ink : ink.withAlpha (0.45f));
            PinkXP::SymbolGlyphs::drawText (g, text, bounds.reduced (PinkXP::ui (10), 0),
                                            juce::Justification::centredLeft, font);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown() || ! PinkXP::hasAnyBackdropVisibilityOverride())
                return;
            PinkXP::resetBackdropVisibility();
            if (auto* parent = getParentComponent())
                parent->repaint();
            else
                repaint();
        }

    private:
        bool hovered_ = false;
    };

    inline bool hasNonDefaultBackdropOptions() noexcept
    {
        return PinkXP::hasAnyBackdropVisibilityOverride()
            || (PinkXP::getTransparentOpacity() < 0.999f);
    }

    inline void populateBackdropVisibilityMenu (juce::PopupMenu& visSub,
                                                int baseItemId = 200,
                                                std::function<void (float)> onOpacityChanged = {})
    {
        visSub.setLookAndFeel (&getPinkXPLookAndFeel());

        // 透明度滑条内聚至「透明/绿幕选项」顶部（实时拖动不关菜单）
        visSub.addCustomItem (baseItemId + 10,
                              std::make_unique<BackdropOpacitySliderItem> (std::move (onOpacityChanged)));
        visSub.addSeparator();

        auto addToggle = [&] (int offset, const char* labelKey, bool PinkXP::BackdropVisibility::* field)
        {
            visSub.addCustomItem (baseItemId + offset,
                std::make_unique<BackdropVisibilityCheckboxItem> (
                    juce::String (labelKey),
                    [field]() { return PinkXP::getBackdropVisibility().*field; },
                    [field] (bool next)
                    {
                        auto v = PinkXP::getBackdropVisibility();
                        v.*field = next;
                        PinkXP::setBackdropVisibility (v);
                    }));
        };

        visSub.addSectionHeader (y2k::tr ("Window Chrome"));
        addToggle (0, "Top Title Bar",                 &PinkXP::BackdropVisibility::appTitleBar);
        addToggle (1, "Bottom Toolbar",                &PinkXP::BackdropVisibility::bottomToolbar);
        addToggle (2, "Canvas Background & Stickers",  &PinkXP::BackdropVisibility::canvasBackdrop);

        visSub.addSeparator();
        visSub.addSectionHeader (y2k::tr ("Module Appearance"));
        addToggle (3, "Module Title Bars & Controls",  &PinkXP::BackdropVisibility::moduleChrome);
        addToggle (4, "Module Panel Backplates",       &PinkXP::BackdropVisibility::moduleBackplate);
        addToggle (5, "Chart Grids & Scale Labels",    &PinkXP::BackdropVisibility::moduleGuides);

        visSub.addSeparator();
        visSub.addCustomItem (baseItemId + 6, std::make_unique<BackdropVisibilityResetItem>());
    }

    inline void addBackdropVisibilitySubMenu (juce::PopupMenu& parentMenu,
                                              int baseItemId = 200,
                                              std::function<void (float)> onOpacityChanged = {})
    {
        juce::PopupMenu visSub;
        populateBackdropVisibilityMenu (visSub, baseItemId, std::move (onOpacityChanged));
        parentMenu.addSubMenu (y2k::tr ("Transparent / Green Screen Options"), visSub, true,
                               std::unique_ptr<juce::Drawable>(),
                               hasNonDefaultBackdropOptions());
    }

    // ==========================================================
    // 壁纸模式专属选项子菜单（不关闭菜单实时预览：底景模式 / 压暗度 / 仪表透明度 / 复古滤镜 / 铺满与静音淡出）
    // ==========================================================
    class WallpaperMenuRadioItem final : public juce::PopupMenu::CustomComponent
    {
    public:
        WallpaperMenuRadioItem (juce::String labelKey,
                                std::function<bool()> isSelectedFn,
                                std::function<void()> onSelectFn)
            : juce::PopupMenu::CustomComponent (false /*isTriggeredAutomatically*/),
              labelKey_ (std::move (labelKey)),
              isSelected_ (std::move (isSelectedFn)),
              onSelect_ (std::move (onSelectFn))
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void getIdealSize (int& idealWidth, int& idealHeight) override
        {
            const auto text = y2k::tr (labelKey_);
            const auto font = backdropLabelFont (text);
            const int textW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (text, font));
            idealWidth  = juce::jmax (PinkXP::ui (244), textW + PinkXP::ui (42));
            idealHeight = juce::jmax (24, PinkXP::ui (25));
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds   = getLocalBounds();
            const bool selected = isSelected_ ? isSelected_() : false;

            auto ink = PinkXP::ink;
            if (PinkXP::Millennium::enabled())
                ink = backdropOptionInk (g, bounds, hovered_);
            else if (hovered_)
            {
                g.setColour (PinkXP::pink100.withAlpha (0.45f));
                g.fillRect (bounds.reduced (2, 1));
            }

            const int boxSz = juce::jmax (12, PinkXP::ui (12));
            const int boxX  = bounds.getX() + PinkXP::ui (10);
            const int boxY  = bounds.getCentreY() - boxSz / 2;
            const juce::Rectangle<int> box (boxX, boxY, boxSz, boxSz);

            if (PinkXP::Millennium::enabled())
                devicePanel::checkBox (g, box, selected, hovered_);
            else
                PinkXP::drawSunken (g, box, PinkXP::content);
            if (selected && ! PinkXP::Millennium::enabled())
            {
                g.setColour (PinkXP::sel);
                g.fillRect (box.reduced (3));
            }

            const auto text = y2k::tr (labelKey_);
            const auto font = backdropLabelFont (text, selected ? juce::Font::bold : juce::Font::plain);
            const auto textArea = bounds.withTrimmedLeft (box.getRight() + PinkXP::ui (8))
                                        .withTrimmedRight (PinkXP::ui (8));
            g.setColour (ink);
            PinkXP::SymbolGlyphs::drawText (g, text, textArea, juce::Justification::centredLeft, font);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            if (onSelect_)
                onSelect_();
            if (auto* top = getTopLevelComponent())
                top->repaint();
            else if (auto* parent = getParentComponent())
                parent->repaint();
            else
                repaint();
        }

    private:
        juce::String labelKey_;
        std::function<bool()> isSelected_;
        std::function<void()> onSelect_;
        bool hovered_ = false;
    };

    class WallpaperMenuSliderItem final : public juce::PopupMenu::CustomComponent
    {
    public:
        WallpaperMenuSliderItem (juce::String labelKey,
                                 float minVal,
                                 float maxVal,
                                 std::function<float()> getter,
                                 std::function<void (float)> setter,
                                 std::function<bool()> activePred = {})
            : juce::PopupMenu::CustomComponent (false /*isTriggeredAutomatically*/),
              labelKey_ (std::move (labelKey)),
              minVal_ (minVal),
              maxVal_ (juce::jmax (minVal + 0.01f, maxVal)),
              getter_ (std::move (getter)),
              setter_ (std::move (setter)),
              activePred_ (std::move (activePred))
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void getIdealSize (int& idealWidth, int& idealHeight) override
        {
            const auto labelStr = y2k::tr (labelKey_);
            const auto font = backdropLabelFont (labelStr);
            const int labelW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (labelStr, font));
            idealWidth  = juce::jmax (PinkXP::ui (244), labelW + PinkXP::ui (154));
            idealHeight = juce::jmax (28, PinkXP::ui (30));
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds();
            const bool active = activePred_ ? activePred_() : true;
            const float val   = juce::jlimit (minVal_, maxVal_, getter_ ? getter_() : minVal_);
            const int pct     = juce::jlimit (0, 100, (int) std::lround (val * 100.0f));

            auto ink = PinkXP::ink;
            if (PinkXP::Millennium::enabled())
                ink = backdropOptionInk (g, bounds, dragging_ || hovered_, .35f);
            else if (dragging_ || hovered_)
            {
                g.setColour (PinkXP::pink100.withAlpha (0.35f));
                g.fillRect (bounds.reduced (2, 1));
            }

            const auto labelStr = y2k::tr (labelKey_);
            const auto valueStr = juce::String (pct) + "%";
            const auto font     = backdropLabelFont (labelStr);
            const auto valFont  = PinkXP::getFont (10.5f, juce::Font::plain);

            const int padX   = PinkXP::ui (10);
            const int labelW = juce::jmax (PinkXP::ui (68),
                                           (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (labelStr, font)) + PinkXP::ui (6));
            const int valW   = juce::jmax (PinkXP::ui (38),
                                           (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth ("100%", valFont)) + PinkXP::ui (4));

            auto row = bounds.reduced (padX, 0);
            const auto labelArea = row.removeFromLeft (labelW);
            const auto valArea   = row.removeFromRight (valW);
            const auto trackArea = computeTrackBounds (row);

            const auto textCol = active ? ink : ink.withAlpha (0.55f);
            g.setColour (textCol);
            PinkXP::SymbolGlyphs::drawText (g, labelStr, labelArea, juce::Justification::centredLeft, font);
            PinkXP::SymbolGlyphs::drawText (g, valueStr, valArea,   juce::Justification::centredRight, valFont);

            PinkXP::drawSunken (g, trackArea, PinkXP::content);

            const auto inner = trackArea.reduced (2);
            const float norm = juce::jlimit (0.0f, 1.0f, (val - minVal_) / (maxVal_ - minVal_));
            const int fillW  = juce::jlimit (0, inner.getWidth(),
                                             (int) std::lround ((float) inner.getWidth() * norm));
            if (fillW > 0 && inner.getHeight() > 0)
            {
                const auto fill = active ? PinkXP::sel : PinkXP::shdw;
                if (PinkXP::Millennium::enabled())
                    PinkXP::Millennium::drawCell (g, inner.withWidth (fillW), fill, true);
                else
                {
                    g.setColour (fill);
                    g.fillRect (inner.getX(), inner.getY(), fillW, inner.getHeight());
                }
            }

            const int thumbW = juce::jmax (8, PinkXP::ui (9));
            const int thumbH = juce::jmax (14, trackArea.getHeight() + PinkXP::ui (4));
            const int travel = juce::jmax (1, inner.getWidth() - thumbW);
            const int thumbX = inner.getX() + (int) std::lround ((float) travel * norm);
            const int thumbY = trackArea.getCentreY() - thumbH / 2;
            const juce::Rectangle<int> thumb (thumbX, thumbY, thumbW, thumbH);

            if (PinkXP::Millennium::enabled())
                PinkXP::Millennium::drawGrip (g, thumb.expanded (1, 0), PinkXP::btnFace, false, dragging_);
            else if (dragging_)
                PinkXP::drawPressed (g, thumb, PinkXP::btnFace);
            else
                PinkXP::drawRaised (g, thumb, PinkXP::btnFace);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown())
                return;
            dragging_ = true;
            applyFromX (e.x);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (! dragging_)
                return;
            applyFromX (e.x);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging_)
            {
                dragging_ = false;
                repaint();
            }
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
        {
            if (std::abs (wheel.deltaY) < 1.0e-4f || ! getter_ || ! setter_)
                return;
            const float step = (wheel.deltaY > 0.0f) ? 0.05f : -0.05f;
            applyValue (quantisePercent (getter_() + step));
        }

    private:
        juce::Rectangle<int> computeTrackBounds (juce::Rectangle<int> midArea) const noexcept
        {
            const auto trackHost = midArea.reduced (PinkXP::ui (6), 0);
            const int trackH = juce::jmax (10, PinkXP::ui (10));
            return { trackHost.getX(), trackHost.getCentreY() - trackH / 2,
                     juce::jmax (24, trackHost.getWidth()), trackH };
        }

        juce::Rectangle<int> getTrackArea() const
        {
            const auto bounds   = getLocalBounds();
            const auto labelStr = y2k::tr (labelKey_);
            const auto font     = backdropLabelFont (labelStr);
            const auto valFont  = PinkXP::getFont (10.5f, juce::Font::plain);
            const int padX      = PinkXP::ui (10);
            const int labelW    = juce::jmax (PinkXP::ui (68),
                                              (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (labelStr, font)) + PinkXP::ui (6));
            const int valW      = juce::jmax (PinkXP::ui (38),
                                              (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth ("100%", valFont)) + PinkXP::ui (4));
            auto row = bounds.reduced (padX, 0);
            row.removeFromLeft (labelW);
            row.removeFromRight (valW);
            return computeTrackBounds (row);
        }

        float quantisePercent (float raw) const noexcept
        {
            const float clamped = juce::jlimit (minVal_, maxVal_, raw);
            return juce::jlimit (minVal_, maxVal_, std::round (clamped * 100.0f) * 0.01f);
        }

        void applyFromX (int localX)
        {
            const auto inner = getTrackArea().reduced (2);
            if (inner.getWidth() <= 1)
                return;
            const float t = juce::jlimit (0.0f, 1.0f,
                                          (float) (localX - inner.getX()) / (float) inner.getWidth());
            applyValue (quantisePercent (minVal_ + t * (maxVal_ - minVal_)));
        }

        void applyValue (float v)
        {
            if (setter_)
                setter_ (v);
            repaint();
        }

        juce::String labelKey_;
        float minVal_ = 0.0f;
        float maxVal_ = 1.0f;
        std::function<float()> getter_;
        std::function<void (float)> setter_;
        std::function<bool()> activePred_;
        bool hovered_  = false;
        bool dragging_ = false;
    };

    class WallpaperOptionsResetItem final : public juce::PopupMenu::CustomComponent
    {
    public:
        WallpaperOptionsResetItem()
            : juce::PopupMenu::CustomComponent (false /*isTriggeredAutomatically*/)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void getIdealSize (int& idealWidth, int& idealHeight) override
        {
            const auto text = y2k::tr ("Reset Wallpaper Options");
            const auto font = backdropLabelFont (text);
            idealWidth  = juce::jmax (PinkXP::ui (244),
                                      (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (text, font)) + PinkXP::ui (24));
            idealHeight = juce::jmax (24, PinkXP::ui (25));
        }

        void paint (juce::Graphics& g) override
        {
            const auto bounds = getLocalBounds();
            const bool active = PinkXP::hasNonDefaultWallpaperOptions();
            auto ink = PinkXP::ink;
            if (PinkXP::Millennium::enabled())
                ink = backdropOptionInk (g, bounds, hovered_ && active);
            else if (hovered_ && active)
            {
                g.setColour (PinkXP::pink100.withAlpha (0.45f));
                g.fillRect (bounds.reduced (2, 1));
            }
            const auto text = y2k::tr ("Reset Wallpaper Options");
            const auto font = backdropLabelFont (text);
            g.setColour (active ? ink : ink.withAlpha (0.45f));
            PinkXP::SymbolGlyphs::drawText (g, text, bounds.reduced (PinkXP::ui (10), 0),
                                            juce::Justification::centredLeft, font);
        }

        void mouseEnter (const juce::MouseEvent&) override { hovered_ = true;  repaint(); }
        void mouseExit  (const juce::MouseEvent&) override { hovered_ = false; repaint(); }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (! e.mods.isLeftButtonDown() || ! PinkXP::hasNonDefaultWallpaperOptions())
                return;
            PinkXP::resetWallpaperOptions();
            if (auto* top = getTopLevelComponent())
                top->repaint();
            else if (auto* parent = getParentComponent())
                parent->repaint();
            else
                repaint();
        }

    private:
        bool hovered_ = false;
    };

    inline void populateWallpaperModeOptionsMenu (juce::PopupMenu& sub, int baseItemId = 300)
    {
        sub.setLookAndFeel (&getPinkXPLookAndFeel());

        auto addStyleRadio = [&] (int offset, const char* labelKey, PinkXP::WallpaperBackdropStyle style)
        {
            sub.addCustomItem (baseItemId + offset,
                std::make_unique<WallpaperMenuRadioItem> (
                    juce::String (labelKey),
                    [style]() { return PinkXP::getWallpaperOptions().backdropStyle == style; },
                    [style]()
                    {
                        auto o = PinkXP::getWallpaperOptions();
                        o.backdropStyle = style;
                        PinkXP::setWallpaperOptions (o);
                    }));
        };

        auto addFilterRadio = [&] (int offset, const char* labelKey, PinkXP::WallpaperRetroFilter filter)
        {
            sub.addCustomItem (baseItemId + offset,
                std::make_unique<WallpaperMenuRadioItem> (
                    juce::String (labelKey),
                    [filter]() { return PinkXP::getWallpaperOptions().retroFilter == filter; },
                    [filter]()
                    {
                        auto o = PinkXP::getWallpaperOptions();
                        o.retroFilter = filter;
                        PinkXP::setWallpaperOptions (o);
                    }));
        };

        auto addBoolToggle = [&] (int offset, const char* labelKey, bool PinkXP::WallpaperOptions::* field)
        {
            sub.addCustomItem (baseItemId + offset,
                std::make_unique<BackdropVisibilityCheckboxItem> (
                    juce::String (labelKey),
                    [field]() { return PinkXP::getWallpaperOptions().*field; },
                    [field] (bool next)
                    {
                        auto o = PinkXP::getWallpaperOptions();
                        o.*field = next;
                        PinkXP::setWallpaperOptions (o);
                    }));
        };

        sub.addSectionHeader (y2k::tr ("Wallpaper Backdrop"));
        addStyleRadio (0, "Theme Backdrop",
                       PinkXP::WallpaperBackdropStyle::themeBackdrop);
        addStyleRadio (1, "Keep Desktop Wallpaper (Clean Overlay)",
                       PinkXP::WallpaperBackdropStyle::originalCleanOverlay);
        addStyleRadio (2, "Keep Desktop Wallpaper (With Backplates)",
                       PinkXP::WallpaperBackdropStyle::originalWithBackplates);

        sub.addCustomItem (baseItemId + 3,
            std::make_unique<WallpaperMenuSliderItem> (
                "Wallpaper Dimming",
                0.00f,
                0.85f,
                []() { return PinkXP::getWallpaperOptions().wallpaperDimming; },
                [] (float v)
                {
                    auto o = PinkXP::getWallpaperOptions();
                    o.wallpaperDimming = v;
                    PinkXP::setWallpaperOptions (o);
                },
                []() { return PinkXP::getWallpaperOptions().backdropStyle != PinkXP::WallpaperBackdropStyle::themeBackdrop; }));

        sub.addCustomItem (baseItemId + 4,
            std::make_unique<WallpaperMenuSliderItem> (
                "Meter Opacity",
                0.15f,
                1.00f,
                []() { return PinkXP::getWallpaperOptions().meterOpacity; },
                [] (float v)
                {
                    auto o = PinkXP::getWallpaperOptions();
                    o.meterOpacity = v;
                    PinkXP::setWallpaperOptions (o);
                }));

        sub.addSeparator();
        sub.addSectionHeader (y2k::tr ("Retro Filter"));
        addFilterRadio (5, "Filter: None",             PinkXP::WallpaperRetroFilter::none);
        addFilterRadio (6, "Filter: CRT Scanlines",    PinkXP::WallpaperRetroFilter::crtScanlines);
        addFilterRadio (7, "Filter: Y2K Pixel Mosaic", PinkXP::WallpaperRetroFilter::y2kPixelMosaic);

        sub.addSeparator();
        sub.addSectionHeader (y2k::tr ("Wallpaper Layout & Behavior"));
        addBoolToggle (8,  "Always Fill Full Screen",        &PinkXP::WallpaperOptions::alwaysFillFullScreen);
        addBoolToggle (9,  "Show Chart Grids & Scale Labels", &PinkXP::WallpaperOptions::showChartGuides);
        addBoolToggle (10, "Auto-Fade Meters on Silence",    &PinkXP::WallpaperOptions::autoFadeOnSilence);

        sub.addSeparator();
        sub.addCustomItem (baseItemId + 11, std::make_unique<WallpaperOptionsResetItem>());
    }

    inline void addWallpaperModeOptionsSubMenu (juce::PopupMenu& parentMenu, int baseItemId = 300)
    {
        juce::PopupMenu wpSub;
        populateWallpaperModeOptionsMenu (wpSub, baseItemId);
        parentMenu.addSubMenu (y2k::tr ("Wallpaper Mode Options"), wpSub, true,
                               std::unique_ptr<juce::Drawable>(),
                               PinkXP::hasNonDefaultWallpaperOptions());
    }
} // namespace y2k::ui
