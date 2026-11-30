#pragma once

// ==========================================================
// BackdropMenuWidgets.h
//   背景模式子菜单内嵌的透明度控制条（PopupMenu::CustomComponent）。
//   · 严格复用 PinkXP 硬派 2px 边框 / 无渐变 / 像素风格；
//   · 拖动滑条不关闭菜单（isTriggeredAutomatically = false），实时生效；
//   · 同时供底部工具栏 [SKIN] -> Backdrop Mode 子菜单与 Windows 系统托盘菜单复用。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/PinkXPStyle.h"
#include "source/i18n/Localisation.h"

#include <cmath>
#include <functional>

namespace y2k::ui
{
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
            const bool active = PinkXP::isTransparentBackdrop();
            const float opacity = PinkXP::getTransparentOpacity();
            const int pct = juce::jlimit ((int) std::lround (PinkXP::kMinTransparentOpacity * 100.0f),
                                          100,
                                          (int) std::lround (opacity * 100.0f));

            // 轻微底纹区分（悬停/拖动时给出反馈）
            if (dragging_ || hovered_)
            {
                g.setColour (PinkXP::pink100.withAlpha (0.35f));
                g.fillRect (bounds.reduced (2, 1));
            }

            const auto labelStr = y2k::tr ("Opacity");
            const auto valueStr = juce::String (pct) + "%";
            const auto font = PinkXP::SymbolGlyphs::getFont (labelStr, 10.5f, juce::Font::plain);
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

            const auto textCol = active ? PinkXP::ink : PinkXP::ink.withAlpha (0.60f);

            g.setColour (textCol);
            PinkXP::SymbolGlyphs::drawText (g, labelStr, labelArea, juce::Justification::centredLeft, font);

            g.setColour (textCol);
            PinkXP::SymbolGlyphs::drawText (g, valueStr, valArea, juce::Justification::centredRight, valFont);

            // 硬边凹槽滑轨（2px 边框，无渐变）
            PinkXP::drawSunken (g, trackArea, PinkXP::content);

            const auto inner = trackArea.reduced (2);
            const float norm = juce::jlimit (0.0f, 1.0f,
                                             (opacity - PinkXP::kMinTransparentOpacity)
                                             / (1.0f - PinkXP::kMinTransparentOpacity));

            const int fillW = juce::jlimit (0, inner.getWidth(),
                                            (int) std::lround ((float) inner.getWidth() * norm));
            if (fillW > 0 && inner.getHeight() > 0)
            {
                g.setColour (active ? PinkXP::sel : PinkXP::shdw);
                g.fillRect (inner.getX(), inner.getY(), fillW, inner.getHeight());
            }

            // 硬边像素滑块把手
            const int thumbW = juce::jmax (8, PinkXP::ui (9));
            const int thumbH = juce::jmax (14, trackArea.getHeight() + PinkXP::ui (4));
            const int travel = juce::jmax (1, inner.getWidth() - thumbW);
            const int thumbX = inner.getX() + (int) std::lround ((float) travel * norm);
            const int thumbY = trackArea.getCentreY() - thumbH / 2;
            const juce::Rectangle<int> thumb (thumbX, thumbY, thumbW, thumbH);

            if (dragging_)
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
            const auto font = PinkXP::SymbolGlyphs::getFont (labelStr, 10.5f, juce::Font::plain);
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
} // namespace y2k::ui
