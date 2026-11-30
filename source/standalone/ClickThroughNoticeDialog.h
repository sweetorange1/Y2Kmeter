#pragma once

// ==========================================================
// ClickThroughNoticeDialog.h
//   切换「透明穿底模式」时弹出的独立 PinkXP 像素风提示对话框。
//   · 独立顶层 DocumentWindow（setAlwaysOnTop(true)、setOpaque(true)、永不穿透），
//     即使主窗口与脱离浮窗已进入鼠标穿透态，本弹窗依然可正常点击、拖拽与按 Enter/Esc 关闭；
//   · 构造时按当前语言字体与文本精确量算 TextLayout 高度，自动适配中英文及 6 套皮肤字号，
//     杜绝中文/高行框字体文本溢出显示区域。
//   · 严格遵循 Y2K / PinkXP 美学：硬 2px 边框、无渐变、禁圆角柔化。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/PinkXPStyle.h"
#include "source/i18n/Localisation.h"

#include <cmath>
#include <functional>

namespace y2k
{
    class ClickThroughNoticeDialog final : public juce::DocumentWindow
    {
    public:
        ClickThroughNoticeDialog (juce::Rectangle<int> anchorScreenBounds,
                                  std::function<void (bool dontShowAgain)> onDismiss,
                                  std::function<void()> onCtrlP = {},
                                  bool initialDontShowAgain = false)
            : juce::DocumentWindow (y2k::tr ("Transparent Click-Through"),
                                    PinkXP::face,
                                    0,
                                    false /*addToDesktop*/),
              onDismiss_ (std::move (onDismiss)),
              onCtrlP_   (std::move (onCtrlP))
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (0);
            setResizable (false, false);
            setDropShadowEnabled (false);
            setOpaque (true);
            setAlwaysOnTop (true);

            content_ = new Content (*this, initialDontShowAgain);
            setContentOwned (content_, true);

            const auto size = content_->computeRequiredSize();
            const int w = size.x;
            const int h = size.y;
            setSize (w, h);

            // 定位到主窗口所在显示器的工作区中央
            auto& displays = juce::Desktop::getInstance().getDisplays();
            const auto* disp = ! anchorScreenBounds.isEmpty()
                                   ? displays.getDisplayForRect (anchorScreenBounds)
                                   : displays.getPrimaryDisplay();
            const auto area = (disp != nullptr && ! disp->userArea.isEmpty())
                                  ? disp->userArea
                                  : juce::Rectangle<int> (0, 0, 1280, 720);
            setBounds (area.getCentreX() - w / 2,
                       area.getCentreY() - h / 2,
                       w, h);

            addToDesktop();
           #if JUCE_WINDOWS
            if (auto* peer = getPeer())
                if (peer->getAvailableRenderingEngines().size() > 1)
                    peer->setCurrentRenderingEngine (0);
           #endif
            setVisible (true);
            toFront (true);
            if (content_ != nullptr)
                content_->grabKeyboardFocus();
        }

        ~ClickThroughNoticeDialog() override
        {
            setLookAndFeel (nullptr);
        }

        void closeButtonPressed() override
        {
            dismiss();
        }

        juce::BorderSize<int> getBorderThickness() const override
        {
            return {};
        }

    private:
        void dismiss()
        {
            if (dismissed_)
                return;
            dismissed_ = true;
            const bool muted = (content_ != nullptr) && content_->isDontShowAgainChecked();
            auto cb = std::move (onDismiss_);
            if (cb)
                cb (muted);
        }

        void triggerCtrlP()
        {
            if (auto cb = onCtrlP_)
                cb();
        }

        class Content final : public juce::Component
        {
        public:
            Content (ClickThroughNoticeDialog& owner, bool initialDontShowAgain)
                : owner_ (owner)
            {
                setOpaque (true);
                setWantsKeyboardFocus (true);
                setLookAndFeel (&getPinkXPLookAndFeel());

                dontShowBtn_.setButtonText (y2k::tr ("Don't show again"));
                dontShowBtn_.setClickingTogglesState (true);
                dontShowBtn_.setToggleState (initialDontShowAgain, juce::dontSendNotification);
                dontShowBtn_.setColour (juce::ToggleButton::textColourId, PinkXP::ink);
                dontShowBtn_.setColour (juce::ToggleButton::tickColourId, PinkXP::sel);
                dontShowBtn_.setColour (juce::ToggleButton::tickDisabledColourId, PinkXP::pink300);
                dontShowBtn_.setWantsKeyboardFocus (false);
                addAndMakeVisible (dontShowBtn_);

                okBtn_.setButtonText (y2k::tr ("Got it"));
                okBtn_.onClick = [this]() { owner_.dismiss(); };
                okBtn_.setWantsKeyboardFocus (false);
                addAndMakeVisible (okBtn_);

                closeBtn_.setButtonText ("x");
                closeBtn_.onClick = [this]() { owner_.dismiss(); };
                closeBtn_.setWantsKeyboardFocus (false);
                addAndMakeVisible (closeBtn_);
            }

            ~Content() override
            {
                setLookAndFeel (nullptr);
            }

            bool isDontShowAgainChecked() const noexcept
            {
                return dontShowBtn_.getToggleState();
            }

            juce::Point<int> computeRequiredSize() const
            {
                const int pad      = PinkXP::ui (12);
                const int tbH      = PinkXP::ui (26) + 2;
                const int btnH     = juce::jmax (26, PinkXP::ui (28));
                const int footArea = btnH + pad * 2;
                const int cardPadX = PinkXP::ui (12);
                const int cardPadY = PinkXP::ui (10);

                // 先按目标宽度排版，再根据实测宽度与高度双轴自适应（彻底防止中文像素字体横/纵向溢出）
                const int targetW = juce::jmax (440, PinkXP::ui (460));
                const int initTextW = juce::jmax (220, targetW - pad * 2 - cardPadX * 2 - 4);
                auto tl = buildNoticeLayout (initTextW);

                const int measuredW = (int) std::ceil (tl.getWidth()) + PinkXP::ui (8);
                const int finalTextW = juce::jmax (initTextW, measuredW);
                if (finalTextW > initTextW)
                    tl = buildNoticeLayout (finalTextW);

                const int finalW = finalTextW + pad * 2 + cardPadX * 2 + 4;
                const int textH  = (int) std::ceil (tl.getHeight()) + PinkXP::ui (8);
                const int cardH  = textH + cardPadY * 2 + 4;
                const int finalH = juce::jmax (PinkXP::ui (210), tbH + 1 + pad + cardH + footArea);

                return { finalW, finalH };
            }

            void resized() override
            {
                const int pad = PinkXP::ui (12);
                const int tbH = PinkXP::ui (26);
                const int closeSz = PinkXP::ui (18);

                closeBtn_.setBounds (getWidth() - closeSz - PinkXP::ui (5),
                                     (tbH - closeSz) / 2 + 1,
                                     closeSz, closeSz);

                const int btnH = juce::jmax (26, PinkXP::ui (28));
                const int btnW = juce::jmax (92, PinkXP::ui (100));
                const int footY = getHeight() - pad - btnH;

                okBtn_.setBounds (getWidth() - pad - btnW, footY, btnW, btnH);
                dontShowBtn_.setBounds (pad, footY, getWidth() - pad * 3 - btnW, btnH);
            }

            void paint (juce::Graphics& g) override
            {
                const auto b = getLocalBounds();
                PinkXP::drawRaised (g, b, PinkXP::face);

                // 顶部 PinkXP 标题栏
                const auto tb = PinkXP::drawPinkTitleBar (
                    g, b.withHeight (PinkXP::ui (26) + 2),
                    y2k::tr ("Transparent Click-Through"), 11.0f);
                g.setColour (PinkXP::titleBarDividerColour());
                g.fillRect (b.getX() + 2, tb.getBottom(), b.getWidth() - 4, 1);

                // 中间说明凹槽卡片（高度由 computeRequiredHeight 精确预留，中英文零溢出）
                const int pad      = PinkXP::ui (12);
                const int btnH     = juce::jmax (26, PinkXP::ui (28));
                const int footArea = btnH + pad * 2;
                const auto card = b.withTrimmedTop (tb.getBottom() + 1 + pad)
                                   .withTrimmedBottom (footArea)
                                   .reduced (pad, 0);
                PinkXP::drawSunken (g, card, PinkXP::content);

                const auto textArea = card.reduced (PinkXP::ui (12), PinkXP::ui (10));
                const auto tl = buildNoticeLayout (textArea.getWidth());

                g.saveState();
                g.reduceClipRegion (textArea);
                tl.draw (g, textArea.toFloat());
                g.restoreState();
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                if (e.y <= PinkXP::ui (28) && e.mods.isLeftButtonDown())
                {
                    dragging_ = true;
                    dragger_.startDraggingComponent (&owner_, e.getEventRelativeTo (&owner_));
                }
            }

            void mouseDrag (const juce::MouseEvent& e) override
            {
                if (dragging_)
                    dragger_.dragComponent (&owner_, e.getEventRelativeTo (&owner_), nullptr);
            }

            void mouseUp (const juce::MouseEvent&) override
            {
                dragging_ = false;
            }

            bool keyPressed (const juce::KeyPress& key) override
            {
                const auto mods = key.getModifiers();
                const int  code = key.getKeyCode();
                if (mods.isCtrlDown() && ! mods.isAltDown() && ! mods.isShiftDown()
                    && (code == 'P' || code == 'p'))
                {
                    owner_.triggerCtrlP();
                    return true;
                }
                if (key == juce::KeyPress::returnKey || key == juce::KeyPress::escapeKey)
                {
                    owner_.dismiss();
                    return true;
                }
                return false;
            }

        private:
            static juce::TextLayout buildNoticeLayout (int maxWidth)
            {
                const auto leadStr = y2k::tr ("Click-Through Mode is active. Mouse clicks now pass straight through Y2Kmeter to windows underneath.");
                const auto headStr = y2k::tr ("How to switch back:");
               #if JUCE_MAC
                // macOS 不向用户暴露系统托盘切回途径，仅保留 Ctrl+P 一条方法
                const auto tip1Str = y2k::tr ("Press Ctrl+P to switch to Normal (Opaque); press Ctrl+P again to switch back.");
               #else
                const auto tip1Str = y2k::tr ("1. Press Ctrl+P to switch to Normal (Opaque); press Ctrl+P again to switch back.");
                const auto tip2Str = y2k::tr ("2. Right-click the system tray icon -> Backdrop Mode.");
               #endif

                const auto bodyFont = PinkXP::SymbolGlyphs::getFont (leadStr, 8.8f, juce::Font::plain);
                const auto boldFont = PinkXP::SymbolGlyphs::getFont (headStr, 9.0f, juce::Font::bold);

                juce::AttributedString as;
                as.setLineSpacing ((float) PinkXP::ui (3));
                as.setJustification (juce::Justification::topLeft);
                as.setWordWrap (juce::AttributedString::byWord);

                auto appendLine = [&] (const juce::String& line, const juce::Font& f, juce::Colour col)
                {
                    PinkXP::SymbolGlyphs::appendRuns (as, line, f, col);
                };

                appendLine (leadStr + "\n\n", bodyFont, PinkXP::ink);
                appendLine (headStr + "\n",   boldFont, PinkXP::sel);
               #if JUCE_MAC
                appendLine (tip1Str,          bodyFont, PinkXP::ink);
               #else
                appendLine (tip1Str + "\n",   bodyFont, PinkXP::ink);
                appendLine (tip2Str,          bodyFont, PinkXP::ink);
               #endif

                juce::TextLayout tl;
                tl.createLayout (as, (float) juce::jmax (100, maxWidth));
                return tl;
            }

            ClickThroughNoticeDialog& owner_;
            juce::ToggleButton        dontShowBtn_;
            juce::TextButton          okBtn_;
            juce::TextButton          closeBtn_;
            juce::ComponentDragger    dragger_;
            bool                      dragging_ = false;
        };

        Content* content_ = nullptr;
        std::function<void (bool)> onDismiss_;
        std::function<void()>      onCtrlP_;
        bool dismissed_ = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClickThroughNoticeDialog)
    };
} // namespace y2k
