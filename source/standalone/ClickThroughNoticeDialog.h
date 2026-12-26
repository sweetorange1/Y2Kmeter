#pragma once

// ==========================================================
// ClickThroughNoticeDialog.h
//   切换「透明穿底模式」时弹出的独立 PinkXP 像素风提示对话框。
//   · 独立顶层 DocumentWindow（setAlwaysOnTop(true)、setOpaque(true)、永不穿透），
//     即使主窗口与脱离浮窗已进入鼠标穿透态，本弹窗依然可正常点击、拖拽与按 Enter/Esc 关闭；
//   · 构造时按当前语言字体与文本精确量算 TextLayout 高度，自动适配中英文及 6 套皮肤字号，
//     杜绝中文/高行框字体文本溢出显示区域。
//   · 跟随主窗口当前的视觉风格，像素复古的两种外观保持相同的按钮位置与交互。
// ==========================================================

#include <JuceHeader.h>
#include "source/ui/PinkXPStyle.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/PopupChrome.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/Paper.h"
#include "source/ui/SingleMonitorPopupGuard.h"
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

            // 定位到主窗口所在单一显示器的工作区中央（严禁跨在双屏接缝中间）
            const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
                *this, w, h, anchorScreenBounds, nullptr, false, 12);

            addToDesktop();
           #if JUCE_WINDOWS
            if (auto* peer = getPeer())
                if (peer->getAvailableRenderingEngines().size() > 1)
                    peer->setCurrentRenderingEngine (0);
           #endif
            setVisible (true);
            y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon, false, 8);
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

                closeBtn_.onClick = [this]() { owner_.dismiss(); };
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
                if (PinkXP::Desktop::enabled())
                    return desktopLayout (juce::jmax (440, PinkXP::ui (530))).size;

                const int pad      = PinkXP::ui (12);
                const int tbH      = titleHeight();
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
                const bool pixel = PinkXP::Desktop::enabled();
                const int pad = PinkXP::ui (pixel ? 19 : 12);
                const auto tb = getLocalBounds().withHeight (titleHeight());
                closeBtn_.setBounds (pixel ? PinkXP::computeTitleBarCloseButtonBounds (tb, 21, 6)
                                           : PinkXP::computeTitleBarCloseButtonBounds (tb));

                const int btnH = juce::jmax (26, PinkXP::ui (28));
                const int btnW = juce::jmax (92, PinkXP::ui (100));
                const int footY = getHeight() - pad - btnH;

                okBtn_.setBounds (getWidth() - pad - btnW, footY, btnW, btnH);
                dontShowBtn_.setBounds (pad, footY, getWidth() - pad * 3 - btnW, btnH);
            }

            void paint (juce::Graphics& g) override
            {
                const auto b = getLocalBounds();
                const bool glass = PinkXP::Liquid::enabled();
                const auto title = y2k::tr ("Transparent Click-Through");
                auto tb = b.withHeight (titleHeight());
                if (PinkXP::Desktop::enabled())
                {
                    paintDesktop (g, b, tb, title);
                    return;
                }
                if (PinkXP::Paper::enabled())
                {
                    using namespace PinkXP;
                    using PinkXP::ui;
                    g.fillAll (Paper::paper());
                    g.setColour (Paper::ruleColour());
                    g.drawRect (b);
                    g.fillRect (0, tb.getBottom(), b.getWidth(), 1);
                    const auto mark = tb.withSizeKeepingCentre (ui (12), ui (12)).withX (ui (12));
                    g.setColour (Paper::accent());
                    g.fillRect (mark);
                    const auto shortcut = tb.withRight (closeBtn_.getX() - ui (10))
                        .removeFromRight (ui (72)).reduced (0, ui (5));
                    g.setColour (Paper::ruleColour());
                    g.drawRect (shortcut);
                    g.setColour (Paper::textColour());
                    g.setFont (getNoteFont (10.f, juce::Font::bold));
                    g.drawText ("Ctrl + P", shortcut, juce::Justification::centred);
                    SymbolGlyphs::drawText (g, title, tb.withTrimmedLeft (ui (32))
                        .withRight (shortcut.getX() - ui (7)), juce::Justification::centredLeft,
                        SymbolGlyphs::getFont (title, 11.f, juce::Font::bold));
                }
                else if (glass)
                {
                    // The notice is an independent opaque window. Its surface must
                    // remain readable even when the desktop has no backplates.
                    PinkXP::Liquid::drawDeckShell (g, b, tb.getHeight(), PinkXP::face, PinkXP::accent2);
                    PinkXP::Liquid::drawMark (g, tb.withTrimmedLeft (PinkXP::ui (10)).withWidth (PinkXP::ui (16)));
                    const auto shortcut = tb.withRight (closeBtn_.getX() - PinkXP::ui (9))
                        .removeFromRight (PinkXP::ui (72)).reduced (0, PinkXP::ui (5));
                    PinkXP::Liquid::drawControl (g, shortcut, PinkXP::btnFace, false, false);
                    g.setColour (PinkXP::Liquid::textColour());
                    g.setFont (PinkXP::getFont (10.f, juce::Font::bold));
                    g.drawText ("Ctrl + P", shortcut, juce::Justification::centred);
                    PinkXP::SymbolGlyphs::drawText (g, title, tb.withTrimmedLeft (PinkXP::ui (31))
                        .withRight (shortcut.getX() - PinkXP::ui (8)), juce::Justification::centredLeft,
                        PinkXP::SymbolGlyphs::getFont (title, 11.f, juce::Font::bold));
                }
                else if (PinkXP::Millennium::enabled())
                {
                    y2k::ui::popup::drawFrame (g, b);
                    const auto shortcut = tb.withRight (closeBtn_.getX() - PinkXP::ui (9))
                        .removeFromRight (PinkXP::ui (72)).reduced (0, PinkXP::ui (5));
                    y2k::ui::popup::drawTitle (g, tb, title, 11.f, shortcut.getX());
                    PinkXP::Millennium::drawKey (g, shortcut, PinkXP::btnFace, PinkXP::Millennium::Relief::raised);
                    g.setColour (PinkXP::readableInkOn (PinkXP::btnFace));
                    g.setFont (PinkXP::getFont (10.f, juce::Font::bold));
                    g.drawText ("Ctrl + P", shortcut, juce::Justification::centred);
                }
                else
                {
                    PinkXP::drawRaised (g, b, PinkXP::face);
                    tb = PinkXP::drawPinkTitleBar (g, tb, title, 11.0f);
                    g.setColour (PinkXP::titleBarDividerColour());
                    g.fillRect (b.getX() + 2, tb.getBottom(), b.getWidth() - 4, 1);
                }

                // 中间说明凹槽卡片（高度由 computeRequiredHeight 精确预留，中英文零溢出）
                const int pad      = PinkXP::ui (12);
                const int btnH     = juce::jmax (26, PinkXP::ui (28));
                const int footArea = btnH + pad * 2;
                const auto card = b.withTrimmedTop (tb.getBottom() + 1 + pad)
                                   .withTrimmedBottom (footArea)
                                   .reduced (pad, 0);
                if (PinkXP::Paper::enabled())
                {
                    g.setColour (PinkXP::content);
                    g.fillRect (card);
                    g.setColour (PinkXP::Paper::ruleColour());
                    g.drawRect (card);
                }
                else if (glass)
                    PinkXP::Liquid::drawSurface (g, card.toFloat(), PinkXP::Liquid::Surface::well,
                                                 PinkXP::content, PinkXP::chartAnchor, (float) PinkXP::ui (12));
                else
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
                if (e.y <= titleHeight() && e.mods.isLeftButtonDown())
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
            static int titleHeight()
            {
                if (PinkXP::Desktop::enabled()) return PinkXP::ui (30);
                if (PinkXP::Paper::enabled()) return PinkXP::ui (32);
                return PinkXP::Liquid::enabled() ? PinkXP::ui (34) : PinkXP::ui (26) + 2;
            }

            enum class Section { full, lead, instructions };

            static juce::TextLayout buildNoticeLayout (int maxWidth, Section part = Section::full)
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

                const bool spacious = PinkXP::Liquid::enabled() || PinkXP::Paper::enabled();
                const auto bodyInk = part != Section::full ? PinkXP::Desktop::bodyInk()
                                   : spacious ? PinkXP::readableInkOn (PinkXP::content) : PinkXP::ink;
                const auto headInk = PinkXP::Paper::enabled() ? bodyInk
                                   : spacious ? bodyInk.interpolatedWith (PinkXP::sel, .33f) : PinkXP::sel;
                const auto bodyFont = PinkXP::SymbolGlyphs::getFont (leadStr, spacious ? 10.5f : 8.8f, juce::Font::plain);
                const auto boldFont = PinkXP::SymbolGlyphs::getFont (headStr, spacious ? 11.f : 9.0f, juce::Font::bold);

                juce::AttributedString as;
                as.setLineSpacing ((float) PinkXP::ui (part == Section::instructions ? 7 : 3));
                as.setJustification (juce::Justification::topLeft);
                as.setWordWrap (juce::AttributedString::byWord);

                auto appendLine = [&] (const juce::String& line, const juce::Font& f, juce::Colour col)
                {
                    PinkXP::SymbolGlyphs::appendRuns (as, line, f, col);
                };

                if (part == Section::lead)
                    appendLine (leadStr, bodyFont, bodyInk);
                else
                {
                    if (part == Section::full)
                    {
                        appendLine (leadStr + "\n\n", bodyFont, bodyInk);
                        appendLine (headStr + "\n", boldFont, headInk);
                    }
                   #if JUCE_MAC
                    appendLine (tip1Str, bodyFont, bodyInk);
                   #else
                    appendLine (tip1Str + "\n", bodyFont, bodyInk);
                    appendLine (tip2Str, bodyFont, bodyInk);
                   #endif
                }

                juce::TextLayout tl;
                tl.createLayout (as, (float) juce::jmax (100, maxWidth));
                return tl;
            }

            struct DesktopLayout
            {
                juce::Point<int> size;
                juce::Rectangle<int> leadArea, groupBox, instructionsArea;
                juce::TextLayout lead, instructions;
            };

            static DesktopLayout desktopLayout (int width)
            {
                using PinkXP::ui;
                const int pad = ui (19), iconSpace = ui (70), groupInset = ui (16);
                const int leadWidth = juce::jmax (100, width - iconSpace - pad);
                const int textWidth = juce::jmax (100, width - 2 * (pad + groupInset));
                DesktopLayout layout;
                layout.lead = buildNoticeLayout (leadWidth, Section::lead);
                layout.instructions = buildNoticeLayout (textWidth, Section::instructions);
                const int leadHeight = juce::jmax (ui (35), (int) std::ceil (layout.lead.getHeight()) + ui (4));
                const int textHeight = (int) std::ceil (layout.instructions.getHeight()) + ui (4);
                layout.leadArea = { iconSpace, titleHeight() + ui (14), leadWidth, leadHeight };
                layout.groupBox = { pad, layout.leadArea.getBottom() + ui (20), width - 2 * pad,
                                    juce::jmax (ui (80), ui (34) + textHeight) };
                layout.instructionsArea = layout.groupBox.reduced (groupInset, 0).withTrimmedTop (ui (20));
                layout.size = { width, layout.groupBox.getBottom() + pad * 2 + juce::jmax (26, ui (28)) };
                return layout;
            }

            void paintDesktop (juce::Graphics& g, juce::Rectangle<int> b, juce::Rectangle<int> tb,
                               const juce::String& title) const
            {
                using PinkXP::ui;
                using PinkXP::SymbolGlyphs;
                namespace Desk = PinkXP::Desktop;
                Desk::dialogFrame (g, b);
                Desk::drawBar (g, tb);
                Desk::drawMark (g, tb.withTrimmedLeft (ui (8)).withWidth (ui (16)));
                const auto label = tb.withTrimmedLeft (ui (30)).withRight (closeBtn_.getX() - ui (4));
                PinkXP::drawCachedSymbolText (g, title, label, juce::Justification::centredLeft,
                    10.f, juce::Font::bold, Desk::textColour(), PinkXP::StaticTextFont::symbolAuto,
                    Desk::menuHighlight(), false);

                const auto layout = desktopLayout (b.getWidth());
                const auto icon = layout.leadArea.withSizeKeepingCentre (ui (35), ui (35)).withX (ui (22));
                Desk::drawNoticeSymbol (g, icon);
                const int leadH = (int) std::ceil (layout.lead.getHeight());
                layout.lead.draw (g, layout.leadArea.withSizeKeepingCentre (layout.leadArea.getWidth(), leadH).toFloat());
                const auto box = layout.groupBox;
                if (! Desk::luna())
                {
                    g.setColour (juce::Colours::white);
                    g.drawRect (box.translated (1, 1));
                }
                g.setColour (juce::Colour (Desk::luna() ? 0xffb7b5a9 : 0xff84827e));
                g.drawRect (box);
                const auto heading = y2k::tr ("How to switch back:");
                const auto font = SymbolGlyphs::getFont (heading, 8.8f);
                const int captionW = juce::jmin (box.getWidth() - ui (22),
                    (int) std::ceil (SymbolGlyphs::getTextWidth (heading, font)) + ui (10));
                const auto strip = box.withSizeKeepingCentre (captionW, ui (20))
                                      .withX (box.getX() + ui (11)).withY (box.getY() - ui (10));
                g.setColour (Desk::dialogPaper());
                g.fillRect (strip);
                g.setColour (Desk::luna() ? Desk::menuHighlight() : Desk::bodyInk());
                SymbolGlyphs::drawText (g, heading, strip.reduced (ui (5), 0), juce::Justification::centredLeft, font);
                layout.instructions.draw (g, layout.instructionsArea.toFloat());
            }

            struct NoticeCheck final : juce::ToggleButton
            {
                void paintButton (juce::Graphics& g, bool hover, bool down) override
                {
                    if (! PinkXP::Desktop::enabled())
                        return juce::ToggleButton::paintButton (g, hover, down);
                    const int side = PinkXP::ui (14);
                    PinkXP::Desktop::drawCheck (g, getLocalBounds().withSizeKeepingCentre (side, side).withX (0),
                                                getToggleState(), down, hover);
                    g.setColour (PinkXP::Desktop::bodyInk());
                    PinkXP::SymbolGlyphs::drawText (g, getButtonText(), getLocalBounds().withTrimmedLeft (PinkXP::ui (21)),
                        juce::Justification::centredLeft, PinkXP::SymbolGlyphs::getFont (getButtonText(), 8.8f));
                }
            };

            struct NoticeOK final : juce::TextButton
            {
                void paintButton (juce::Graphics& g, bool hover, bool down) override
                {
                    if (! PinkXP::Desktop::enabled())
                        return juce::TextButton::paintButton (g, hover, down);
                    PinkXP::Desktop::drawControl (g, getLocalBounds(), PinkXP::Desktop::dialogPaper(), down, hover, true);
                    g.setColour (PinkXP::Desktop::bodyInk());
                    const int shift = down ? 1 : 0;
                    PinkXP::SymbolGlyphs::drawText (g, getButtonText(), getLocalBounds().translated (shift, shift),
                        juce::Justification::centred, PinkXP::SymbolGlyphs::getFont (getButtonText(), 8.8f));
                }
            };

            ClickThroughNoticeDialog& owner_;
            NoticeCheck               dontShowBtn_;
            NoticeOK                  okBtn_;
            PinkXP::TitleBarCloseButton closeBtn_;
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
