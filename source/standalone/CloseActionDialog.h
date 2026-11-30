#pragma once

// ==========================================================
// CloseActionDialog.h
//   点击主窗口右上角 [×] 时弹出的独立 PinkXP 像素风关闭确认对话框。
//   · 默认操作为「收起到系统托盘」（Enter 直接确认，按钮带 2px 主色硬框强调），
//     同时提供「彻底关闭软件」选项与「记住我的选择（不再提醒）」复选框；
//   · 按 Esc 或点击弹窗右上角 × 仅取消本次关闭操作，返回主窗口；
//   · 独立顶层 DocumentWindow（setAlwaysOnTop(true)、setOpaque(true)），
//     构造时按当前语言字体与文本双轴精确量算尺寸，零截断、零溢出；
//   · 严格遵循 Y2K / PinkXP 美学：硬 2px 边框、无渐变、禁圆角柔化。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/PinkXPStyle.h"
#include "source/i18n/Localisation.h"

#include <cmath>
#include <functional>

namespace y2k
{
    class CloseActionDialog final : public juce::DocumentWindow
    {
    public:
        enum class Choice
        {
            cancel = 0,
            minimizeToTray = 1,
            quit = 2
        };

        CloseActionDialog (juce::Rectangle<int> anchorScreenBounds,
                           std::function<void (Choice choice, bool rememberChoice)> onFinished)
            : juce::DocumentWindow (y2k::tr ("Close Y2Kmeter"),
                                    PinkXP::face,
                                    0,
                                    false /*addToDesktop*/),
              onFinished_ (std::move (onFinished))
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (0);
            setResizable (false, false);
            setDropShadowEnabled (false);
            setOpaque (true);
            setAlwaysOnTop (true);

            content_ = new Content (*this);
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

        ~CloseActionDialog() override
        {
            setLookAndFeel (nullptr);
        }

        void closeButtonPressed() override
        {
            finish (Choice::cancel);
        }

        juce::BorderSize<int> getBorderThickness() const override
        {
            return {};
        }

    private:
        void finish (Choice choice)
        {
            if (finished_)
                return;
            finished_ = true;
            const bool remember = (choice != Choice::cancel)
                                  && (content_ != nullptr)
                                  && content_->isRememberChecked();
            auto cb = std::move (onFinished_);
            if (cb)
                cb (choice, remember);
        }

        class Content final : public juce::Component
        {
        public:
            explicit Content (CloseActionDialog& owner)
                : owner_ (owner)
            {
                setOpaque (true);
                setWantsKeyboardFocus (true);
                setLookAndFeel (&getPinkXPLookAndFeel());

                rememberBtn_.setButtonText (y2k::tr ("Remember my choice (don't ask again)"));
                rememberBtn_.setClickingTogglesState (true);
                rememberBtn_.setColour (juce::ToggleButton::textColourId, PinkXP::ink);
                rememberBtn_.setColour (juce::ToggleButton::tickColourId, PinkXP::sel);
                rememberBtn_.setColour (juce::ToggleButton::tickDisabledColourId, PinkXP::pink300);
                rememberBtn_.setWantsKeyboardFocus (false);
                addAndMakeVisible (rememberBtn_);

                quitBtn_.setButtonText (y2k::tr ("Quit Completely"));
                quitBtn_.onClick = [this]() { owner_.finish (Choice::quit); };
                quitBtn_.setWantsKeyboardFocus (false);
                addAndMakeVisible (quitBtn_);

                trayBtn_.setButtonText (y2k::tr ("Hide to System Tray"));
                trayBtn_.onClick = [this]() { owner_.finish (Choice::minimizeToTray); };
                trayBtn_.setWantsKeyboardFocus (false);
                addAndMakeVisible (trayBtn_);

                closeBtn_.setButtonText ("x");
                closeBtn_.onClick = [this]() { owner_.finish (Choice::cancel); };
                closeBtn_.setWantsKeyboardFocus (false);
                addAndMakeVisible (closeBtn_);
            }

            ~Content() override
            {
                setLookAndFeel (nullptr);
            }

            bool isRememberChecked() const noexcept
            {
                return rememberBtn_.getToggleState();
            }

            static int measureButtonWidth (const juce::String& label, int minW)
            {
                const auto f = PinkXP::SymbolGlyphs::buttonFont (label, 12.0f, juce::Font::bold);
                const int textW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, label));
                return juce::jmax (minW, textW + PinkXP::ui (26));
            }

            juce::Point<int> computeRequiredSize() const
            {
                const int pad      = PinkXP::ui (12);
                const int tbH      = PinkXP::ui (26) + 2;
                const int chkH     = juce::jmax (24, PinkXP::ui (24));
                const int btnH     = juce::jmax (28, PinkXP::ui (30));
                const int gap      = PinkXP::ui (10);
                const int footArea = chkH + PinkXP::ui (8) + btnH + pad * 2 + 4;
                const int cardPadX = PinkXP::ui (12);
                const int cardPadY = PinkXP::ui (10);

                const int quitW = measureButtonWidth (quitBtn_.getButtonText(), PinkXP::ui (112));
                const int trayW = measureButtonWidth (trayBtn_.getButtonText(), PinkXP::ui (136));
                const int buttonsRowW = quitW + trayW + gap + pad * 2 + 8;

                const auto chkLabel = rememberBtn_.getButtonText();
                const auto chkFont  = PinkXP::SymbolGlyphs::getFont (chkLabel, 9.0f, juce::Font::plain);
                const int  chkRowW  = (int) std::ceil (juce::GlyphArrangement::getStringWidth (chkFont, chkLabel))
                                      + PinkXP::ui (36) + pad * 2;

                const int targetW   = juce::jmax (juce::jmax (440, PinkXP::ui (468)),
                                                  juce::jmax (buttonsRowW, chkRowW));
                const int initTextW = juce::jmax (220, targetW - pad * 2 - cardPadX * 2 - 4);
                auto tl = buildPromptLayout (initTextW);

                const int measuredW  = (int) std::ceil (tl.getWidth()) + PinkXP::ui (8);
                const int finalTextW = juce::jmax (initTextW, measuredW);
                if (finalTextW > initTextW)
                    tl = buildPromptLayout (finalTextW);

                const int finalW = juce::jmax (targetW, finalTextW + pad * 2 + cardPadX * 2 + 4);
                const int textH  = (int) std::ceil (tl.getHeight()) + PinkXP::ui (8);
                const int cardH  = textH + cardPadY * 2 + 4;
                const int finalH = juce::jmax (PinkXP::ui (240), tbH + 1 + pad + cardH + footArea);

                return { finalW, finalH };
            }

            void resized() override
            {
                const int pad     = PinkXP::ui (12);
                const int tbH     = PinkXP::ui (26);
                const int closeSz = PinkXP::ui (18);

                closeBtn_.setBounds (getWidth() - closeSz - PinkXP::ui (5),
                                     (tbH - closeSz) / 2 + 1,
                                     closeSz, closeSz);

                const int chkH  = juce::jmax (24, PinkXP::ui (24));
                const int btnH  = juce::jmax (28, PinkXP::ui (30));
                const int gap   = PinkXP::ui (10);
                const int btnY  = getHeight() - pad - btnH - 2;
                const int chkY  = btnY - PinkXP::ui (8) - chkH;

                rememberBtn_.setBounds (pad, chkY, getWidth() - pad * 2, chkH);

                const int trayW = measureButtonWidth (trayBtn_.getButtonText(), PinkXP::ui (136));
                const int quitW = measureButtonWidth (quitBtn_.getButtonText(), PinkXP::ui (112));

                trayBtn_.setBounds (getWidth() - pad - trayW - 2, btnY, trayW, btnH);
                quitBtn_.setBounds (trayBtn_.getX() - gap - quitW, btnY, quitW, btnH);
            }

            void paint (juce::Graphics& g) override
            {
                const auto b = getLocalBounds();
                PinkXP::drawRaised (g, b, PinkXP::face);

                // 顶部 PinkXP 标题栏
                const auto tb = PinkXP::drawPinkTitleBar (
                    g, b.withHeight (PinkXP::ui (26) + 2),
                    y2k::tr ("Close Y2Kmeter"), 11.0f);
                g.setColour (PinkXP::titleBarDividerColour());
                g.fillRect (b.getX() + 2, tb.getBottom(), b.getWidth() - 4, 1);

                // 中间说明凹槽卡片
                const int pad      = PinkXP::ui (12);
                const int chkH     = juce::jmax (24, PinkXP::ui (24));
                const int btnH     = juce::jmax (28, PinkXP::ui (30));
                const int footArea = chkH + PinkXP::ui (8) + btnH + pad * 2 + 4;
                const auto card = b.withTrimmedTop (tb.getBottom() + 1 + pad)
                                   .withTrimmedBottom (footArea)
                                   .reduced (pad, 0);
                PinkXP::drawSunken (g, card, PinkXP::content);

                const auto textArea = card.reduced (PinkXP::ui (12), PinkXP::ui (10));
                const auto tl = buildPromptLayout (textArea.getWidth());

                g.saveState();
                g.reduceClipRegion (textArea);
                tl.draw (g, textArea.toFloat());
                g.restoreState();

                // 默认主操作「收起到系统托盘」按钮外圈绘制 2px 硬高亮边框（Win95/XP 默认按钮风格）
                if (! trayBtn_.getBounds().isEmpty())
                {
                    g.setColour (PinkXP::sel);
                    g.drawRect (trayBtn_.getBounds().expanded (2), 2);
                }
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
                if (key == juce::KeyPress::returnKey)
                {
                    owner_.finish (Choice::minimizeToTray);
                    return true;
                }
                if (key == juce::KeyPress::escapeKey)
                {
                    owner_.finish (Choice::cancel);
                    return true;
                }
                return false;
            }

        private:
            static juce::TextLayout buildPromptLayout (int maxWidth)
            {
                const auto leadStr = y2k::tr ("By default, closing the window minimizes Y2Kmeter to the system tray.");
                const auto headStr = y2k::tr ("Choose what to do:");
                const auto opt1Str = y2k::tr ("1. Hide to System Tray (Default): hides the main window to the tray. Click the tray icon to restore.");
                const auto opt2Str = y2k::tr ("2. Quit Completely: saves all settings and exits Y2Kmeter.");
                const auto noteStr = y2k::tr ("You can change this anytime from the system tray right-click menu.");

                const auto bodyFont = PinkXP::SymbolGlyphs::getFont (leadStr, 8.8f, juce::Font::plain);
                const auto boldFont = PinkXP::SymbolGlyphs::getFont (headStr, 9.0f, juce::Font::bold);
                const auto noteFont = PinkXP::SymbolGlyphs::getFont (noteStr, 8.2f, juce::Font::plain);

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
                appendLine (opt1Str + "\n",   bodyFont, PinkXP::ink);
                appendLine (opt2Str + "\n\n", bodyFont, PinkXP::ink);
                appendLine (noteStr,          noteFont, PinkXP::ink.withAlpha (0.80f));

                juce::TextLayout tl;
                tl.createLayout (as, (float) juce::jmax (100, maxWidth));
                return tl;
            }

            CloseActionDialog&     owner_;
            juce::ToggleButton     rememberBtn_;
            juce::TextButton       quitBtn_;
            juce::TextButton       trayBtn_;
            juce::TextButton       closeBtn_;
            juce::ComponentDragger dragger_;
            bool                   dragging_ = false;
        };

        Content* content_ = nullptr;
        std::function<void (Choice, bool)> onFinished_;
        bool finished_ = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CloseActionDialog)
    };
} // namespace y2k
