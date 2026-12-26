#pragma once

// ============================================================================
// source/ui/PinkXPAlertDialog.h
//   1. PinkXP::SafeTextEditorLookAndFeel & PinkXP::SafeTextEditor:
//      Blocks PinkXPLookAndFeel's global ASCII bitmap font override inside
//      JUCE 8 DirectWrite/CoreText TextEditor (eliminating R-006 HarfBuzz
//      glyph-ID corruption on skin/language/DPI transitions) while painting
//      crisp Y2K PinkXP 0px-corner hard borders.
//   2. y2k::ui::PinkXPAlertDialog:
//      Replaces JUCE LookAndFeel_V4 dark-gray rounded AlertWindow and OS
//      NativeMessageBox with an authentic Y2K PinkXP hard-2px top-level dialog
//      (CJK-safe multi-line copyable body, 1..3 pixel buttons, Enter/Esc,
//      optional keep-open action buttons for macOS TCC system settings jump,
//      and zero-block safety under Y2KM_TEST_MODE=1).
// ============================================================================

#include <JuceHeader.h>
#include "source/ui/PinkXPStyle.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/i18n/Localisation.h"

#include <cmath>
#include <functional>
#include <memory>
#include <vector>

namespace PinkXP
{
    class SafeTextEditorLookAndFeel final : public PinkXPLookAndFeel
    {
    public:
        juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override
        {
            return nullptr;
        }

        void fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor& ed) override
        {
            g.setColour (ed.findColour (juce::TextEditor::backgroundColourId));
            g.fillRect (0, 0, w, h);
        }

        void drawTextEditorOutline (juce::Graphics& g, int w, int h, juce::TextEditor& ed) override
        {
            if (! ed.isEnabled())
                return;

            const bool focused = ed.hasKeyboardFocus (true) && ! ed.isReadOnly();
            const auto col = ed.findColour (focused ? juce::TextEditor::focusedOutlineColourId
                                                    : juce::TextEditor::outlineColourId);
            if (col.isTransparent())
                return;

            if (Millennium::enabled())
                return y2k::ui::devicePanel::editorRim (g, {0, 0, w, h},
                                                       ed.findColour (juce::TextEditor::backgroundColourId), focused);
            g.setColour (col);
            g.drawRect (0, 0, w, h, focused ? 2 : 1);
        }
    };

    inline SafeTextEditorLookAndFeel& getSafeTextEditorLookAndFeel()
    {
        static SafeTextEditorLookAndFeel instance;
        return instance;
    }

    inline void styleSafeTextEditor (juce::TextEditor& ed,
                                     float fontHeightPt = 13.0f,
                                     int styleFlags = juce::Font::plain,
                                     bool attachSafeLnf = true)
    {
        if (attachSafeLnf && &ed.getLookAndFeel() != &getSafeTextEditorLookAndFeel())
            ed.setLookAndFeel (&getSafeTextEditorLookAndFeel());

        const auto bg = PinkXP::content;
        const auto fg = PinkXP::readableInkOn (bg);
        const auto font = PinkXP::getNoteFont (fontHeightPt, styleFlags);

        ed.setColour (juce::TextEditor::backgroundColourId,      bg);
        ed.setColour (juce::TextEditor::textColourId,            fg);
        ed.setColour (juce::CaretComponent::caretColourId,       PinkXP::sel);
        ed.setColour (juce::TextEditor::outlineColourId,         PinkXP::dark);
        ed.setColour (juce::TextEditor::focusedOutlineColourId,  PinkXP::sel);
        ed.setColour (juce::TextEditor::highlightColourId,       PinkXP::sel.withAlpha (0.45f));
        ed.setColour (juce::TextEditor::highlightedTextColourId, PinkXP::readableInkOn (PinkXP::sel));

        ed.setFont (font);
        ed.applyFontToAllText (font, true);
        ed.applyColourToAllText (fg, true);
    }

    inline void styleSafeTextEditor (juce::TextEditor& ed,
                                     const juce::Font& font,
                                     juce::Colour textCol,
                                     juce::Colour bgCol,
                                     juce::Colour selCol,
                                     juce::Colour selTextCol,
                                     bool attachSafeLnf = true)
    {
        if (attachSafeLnf && &ed.getLookAndFeel() != &getSafeTextEditorLookAndFeel())
            ed.setLookAndFeel (&getSafeTextEditorLookAndFeel());

        ed.setColour (juce::TextEditor::backgroundColourId,      bgCol);
        ed.setColour (juce::TextEditor::textColourId,            textCol);
        ed.setColour (juce::CaretComponent::caretColourId,       selCol);
        ed.setColour (juce::TextEditor::outlineColourId,         bgCol.isTransparent() ? juce::Colours::transparentBlack : PinkXP::dark);
        ed.setColour (juce::TextEditor::focusedOutlineColourId,  bgCol.isTransparent() ? juce::Colours::transparentBlack : selCol);
        ed.setColour (juce::TextEditor::highlightColourId,       selCol.withAlpha (0.45f));
        ed.setColour (juce::TextEditor::highlightedTextColourId, selTextCol);

        ed.setFont (font);
        ed.applyFontToAllText (font, true);
        ed.applyColourToAllText (textCol, true);
    }

    class SafeTextEditor : public juce::TextEditor
    {
    public:
        explicit SafeTextEditor (const juce::String& componentName = {})
            : juce::TextEditor (componentName)
        {
            setLookAndFeel (&getSafeTextEditorLookAndFeel());
        }

        ~SafeTextEditor() override
        {
            setLookAndFeel (nullptr);
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SafeTextEditor)
    };
} // namespace PinkXP

namespace y2k::ui
{
    enum class PinkAlertIcon
    {
        info = 0,
        warning,
        question
    };

    class PinkXPAlertDialog final : public juce::DocumentWindow
    {
    public:
        using IconKind = PinkAlertIcon;

        // result passed to onResult is 1-based button index (1..N), or 0 if closed via [x]/Esc.
        // If keepOpenForNonLastButtons == true and buttons.size() > 1, clicking buttons 0..N-2
        // invokes onResult(i + 1) WITHOUT closing the dialog; clicking the last button closes it.
        static void showAsync (PinkAlertIcon icon,
                               const juce::String& title,
                               const juce::String& message,
                               const juce::StringArray& buttonTexts = {},
                               std::function<void (int)> onResult = {},
                               bool keepOpenForNonLastButtons = false,
                               juce::Rectangle<int> anchorScreenBounds = {})
        {
            if (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", "").trim() == "1")
            {
                if (onResult)
                    juce::MessageManager::callAsync ([cb = std::move (onResult)]() { cb (0); });
                return;
            }

            if (auto* mm = juce::MessageManager::getInstanceWithoutCreating())
            {
                if (! mm->isThisTheMessageThread())
                {
                    juce::MessageManager::callAsync ([=]() mutable
                    {
                        showAsync (icon, title, message, buttonTexts,
                                   std::move (onResult), keepOpenForNonLastButtons, anchorScreenBounds);
                    });
                    return;
                }
            }

            // Self-managed desktop window; tracked in live registry & deletes itself safely on dismiss.
            auto* dlg = new PinkXPAlertDialog (icon, title, message, buttonTexts,
                                               std::move (onResult), keepOpenForNonLastButtons, anchorScreenBounds);
            liveDialogs().push_back (juce::Component::SafePointer<PinkXPAlertDialog> (dlg));
        }

        static void closeAll()
        {
            auto snap = std::move (liveDialogs());
            liveDialogs().clear();
            for (auto& sp : snap)
            {
                if (auto* dlg = sp.getComponent())
                {
                    dlg->dismissed_ = true;
                    dlg->onResult_  = nullptr;
                    dlg->setVisible (false);
                    if (dlg->isOnDesktop())
                        dlg->removeFromDesktop();
                    delete dlg;
                }
            }
        }

        // Offscreen SoftwareImageType renderer for headless tests & zero-mouse visual verification
        static juce::Image renderOffscreenPreviewForTest (PinkAlertIcon icon,
                                                          const juce::String& rawTitle,
                                                          const juce::String& rawMessage,
                                                          const juce::StringArray& rawButtons = {})
        {
            PinkXPAlertDialog dummyOwner (false /*addToDesktopNow*/, icon, rawTitle, rawMessage, rawButtons);
            if (dummyOwner.content_ == nullptr)
                return {};
            const auto sz = dummyOwner.content_->computeIdealSize();
            dummyOwner.content_->setBounds (0, 0, sz.x, sz.y);
            dummyOwner.content_->resized();
            juce::Image img (juce::Image::ARGB, sz.x, sz.y, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                dummyOwner.content_->paintEntireComponent (g, true);
            }
            return img;
        }

        ~PinkXPAlertDialog() override
        {
            auto& live = liveDialogs();
            live.erase (std::remove_if (live.begin(), live.end(),
                                        [this] (const juce::Component::SafePointer<PinkXPAlertDialog>& p)
                                        {
                                            return p == nullptr || p.getComponent() == this;
                                        }),
                        live.end());
            setLookAndFeel (nullptr);
        }

        void closeButtonPressed() override
        {
            dismissWithResult (0);
        }

        juce::BorderSize<int> getBorderThickness() const override
        {
            return {};
        }

    private:
        PinkXPAlertDialog (bool /*headlessPreviewTag*/,
                           PinkAlertIcon icon,
                           const juce::String& rawTitle,
                           const juce::String& rawMessage,
                           const juce::StringArray& rawButtons)
            : juce::DocumentWindow (rawTitle.isNotEmpty() ? y2k::tr (rawTitle) : juce::String ("Y2Kmeter"),
                                    PinkXP::face,
                                    0,
                                    false /*addToDesktop*/)
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (0);
            setResizable (false, false);
            setDropShadowEnabled (false);

            juce::StringArray resolvedBtns;
            if (rawButtons.isEmpty())
                resolvedBtns.add (y2k::tr ("OK"));
            else
                for (const auto& b : rawButtons)
                    resolvedBtns.add (y2k::tr (b));

            const juce::String displayTitle = rawTitle.isNotEmpty()
                                                  ? y2k::tr (rawTitle)
                                                  : juce::String ("Y2K METER // NOTICE");
            const juce::String displayBody  = y2k::tr (rawMessage);
            content_ = new Content (*this, icon, displayTitle, displayBody, resolvedBtns);
            setContentOwned (content_, true);
        }

        PinkXPAlertDialog (PinkAlertIcon icon,
                           const juce::String& rawTitle,
                           const juce::String& rawMessage,
                           const juce::StringArray& rawButtons,
                           std::function<void (int)> onResult,
                           bool keepOpenForNonLastButtons,
                           juce::Rectangle<int> anchorScreenBounds)
            : juce::DocumentWindow (rawTitle.isNotEmpty() ? y2k::tr (rawTitle) : juce::String ("Y2Kmeter"),
                                    PinkXP::face,
                                    0,
                                    false /*addToDesktop*/),
              onResult_ (std::move (onResult)),
              keepOpenForNonLast_ (keepOpenForNonLastButtons)
        {
            setUsingNativeTitleBar (false);
            setTitleBarHeight (0);
            setResizable (false, false);
            setDropShadowEnabled (false);
            setOpaque (true);
            setAlwaysOnTop (true);

            juce::StringArray resolvedBtns;
            if (rawButtons.isEmpty())
            {
                resolvedBtns.add (y2k::tr ("OK"));
            }
            else
            {
                for (const auto& b : rawButtons)
                    resolvedBtns.add (y2k::tr (b));
            }

            const juce::String displayTitle = rawTitle.isNotEmpty()
                                                  ? y2k::tr (rawTitle)
                                                  : juce::String ("Y2K METER // NOTICE");
            const juce::String displayBody  = y2k::tr (rawMessage);

            content_ = new Content (*this, icon, displayTitle, displayBody, resolvedBtns);
            setContentOwned (content_, true);

            const auto sz = content_->computeIdealSize();
            setSize (sz.x, sz.y);

            const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
                *this, sz.x, sz.y, anchorScreenBounds, nullptr, false, 12);

            addToDesktop ();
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

        void handleButtonClicked (int buttonIdx, int totalButtons)
        {
            const int resultCode = buttonIdx + 1;
            if (keepOpenForNonLast_ && totalButtons > 1 && buttonIdx < totalButtons - 1)
            {
                if (onResult_)
                    onResult_ (resultCode);
                return;
            }
            dismissWithResult (resultCode);
        }

        void dismissWithResult (int resultCode)
        {
            if (dismissed_)
                return;
            dismissed_ = true;

            setVisible (false);
            if (isOnDesktop())
                removeFromDesktop();

            auto cb = std::move (onResult_);
            onResult_ = nullptr;
            juce::Component::SafePointer<PinkXPAlertDialog> safeSelf (this);
            if (cb)
                cb (resultCode);

            juce::MessageManager::callAsync ([safeSelf]()
            {
                if (auto* self = safeSelf.getComponent())
                    delete self;
            });
        }

        static std::vector<juce::Component::SafePointer<PinkXPAlertDialog>>& liveDialogs()
        {
            static std::vector<juce::Component::SafePointer<PinkXPAlertDialog>> list;
            return list;
        }

        class Content final : public juce::Component
        {
        public:
            Content (PinkXPAlertDialog& owner,
                     PinkAlertIcon icon,
                     const juce::String& titleText,
                     const juce::String& bodyText,
                     const juce::StringArray& buttons)
                : owner_ (owner),
                  icon_ (icon),
                  titleText_ (titleText),
                  bodyText_ (bodyText)
            {
                setOpaque (true);
                setWantsKeyboardFocus (true);
                setLookAndFeel (&getPinkXPLookAndFeel());

                bodyEditor_.setMultiLine (true, true);
                bodyEditor_.setReadOnly (true);
                bodyEditor_.setCaretVisible (false);
                bodyEditor_.setScrollbarsShown (true);
                bodyEditor_.setPopupMenuEnabled (true);
                PinkXP::styleSafeTextEditor (bodyEditor_, 12.5f, juce::Font::plain, false);
                bodyEditor_.setColour (juce::TextEditor::outlineColourId,        juce::Colours::transparentBlack);
                bodyEditor_.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
                bodyEditor_.setText (bodyText_, juce::dontSendNotification);
                const auto font = PinkXP::getNoteFont (12.5f, juce::Font::plain);
                bodyEditor_.applyFontToAllText (font, true);
                bodyEditor_.applyColourToAllText (PinkXP::readableInkOn (PinkXP::content), true);
                addAndMakeVisible (bodyEditor_);

                closeBtn_.onClick = [this]() { owner_.dismissWithResult (0); };
                addAndMakeVisible (closeBtn_);

                const int n = buttons.size();
                for (int i = 0; i < n; ++i)
                {
                    auto btn = std::make_unique<juce::TextButton> (buttons[i]);
                    btn->getProperties().set ("y2k.dialogButton", true);
                    btn->setWantsKeyboardFocus (false);
                    btn->onClick = [this, i, n]() { owner_.handleButtonClicked (i, n); };
                    addAndMakeVisible (*btn);
                    actionBtns_.push_back (std::move (btn));
                }
            }

            ~Content() override
            {
                setLookAndFeel (nullptr);
            }

            juce::Point<int> computeIdealSize() const
            {
                const int pad   = PinkXP::ui (12);
                const int tbH   = PinkXP::ui (26) + 2;
                const int btnH  = juce::jmax (28, PinkXP::ui (28));
                const int btnGap = PinkXP::ui (8);
                const auto btnFont = PinkXP::getNoteFont (11.5f, juce::Font::bold);

                int totalBtnW = 0;
                for (const auto& b : actionBtns_)
                {
                    const int bw = juce::jmax (PinkXP::ui (88),
                                               (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (b->getButtonText(), btnFont)) + PinkXP::ui (26));
                    totalBtnW += bw;
                }
                if (actionBtns_.size() > 1)
                    totalBtnW += btnGap * ((int) actionBtns_.size() - 1);

                const int targetW = juce::jlimit (PinkXP::ui (420), PinkXP::ui (580),
                                                  juce::jmax (PinkXP::ui (450), totalBtnW + pad * 2));

                juce::AttributedString attr;
                attr.setJustification (juce::Justification::topLeft);
                attr.setWordWrap (juce::AttributedString::byWord);
                attr.append (bodyText_, PinkXP::getNoteFont (12.5f, juce::Font::plain), PinkXP::ink);
                juce::TextLayout tl;
                tl.createLayout (attr, (float) (targetW - pad * 2 - PinkXP::ui (28)));

                const int textH = juce::jlimit (PinkXP::ui (68), PinkXP::ui (280),
                                                (int) std::ceil (tl.getHeight()) + PinkXP::ui (24));
                const int totalH = tbH + 1 + pad + textH + pad + btnH + pad;
                return { targetW, totalH };
            }

            void resized() override
            {
                const int pad = PinkXP::ui (12);
                const auto tb = getLocalBounds().withHeight (PinkXP::ui (26) + 2);
                closeBtn_.setBounds (PinkXP::computeTitleBarCloseButtonBounds (tb));

                const int btnH   = juce::jmax (28, PinkXP::ui (28));
                const int btnGap = PinkXP::ui (8);
                const int footY  = getHeight() - pad - btnH;
                const auto btnFont = PinkXP::getNoteFont (11.5f, juce::Font::bold);

                int rightX = getWidth() - pad;
                for (int i = (int) actionBtns_.size() - 1; i >= 0; --i)
                {
                    auto& b = *actionBtns_[(size_t) i];
                    const int bw = juce::jmax (PinkXP::ui (88),
                                               (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (b.getButtonText(), btnFont)) + PinkXP::ui (24));
                    rightX -= bw;
                    b.setBounds (rightX, footY, bw, btnH);
                    rightX -= btnGap;
                }

                const auto well = getBodyWellBounds();
                bodyEditor_.setBounds (well.reduced (PinkXP::ui (8), PinkXP::ui (6)));
            }

            void paint (juce::Graphics& g) override
            {
                const auto b = getLocalBounds();
                if (PinkXP::Desktop::enabled())
                    PinkXP::Desktop::dialogFrame (g, b);
                else
                    PinkXP::drawRaised (g, b, PinkXP::face);

                const auto tb = PinkXP::drawPinkTitleBar (
                    g, b.withHeight (PinkXP::ui (26) + 2),
                    titleText_, 11.0f);
                g.setColour (PinkXP::titleBarDividerColour());
                g.fillRect (b.getX() + 2, tb.getBottom(), b.getWidth() - 4, 1);

                // Pixel badge on left of sunken content well
                const auto well = getBodyWellBounds();
                PinkXP::drawSunken (g, well, PinkXP::content);

                // Accent corner stripe indicating warning vs info
                const juce::Colour stripeCol = (icon_ == PinkAlertIcon::warning) ? PinkXP::warn : PinkXP::sel;
                g.setColour (stripeCol);
                g.fillRect (well.getX() + 2, well.getY() + 2, 3, juce::jmax (4, well.getHeight() - 4));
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
                if (key == juce::KeyPress::escapeKey)
                {
                    owner_.dismissWithResult (0);
                    return true;
                }
                if (key == juce::KeyPress::returnKey && ! actionBtns_.empty())
                {
                    owner_.handleButtonClicked (0, (int) actionBtns_.size());
                    return true;
                }
                return false;
            }

        private:
            juce::Rectangle<int> getBodyWellBounds() const
            {
                const int pad   = PinkXP::ui (12);
                const int tbBot = PinkXP::ui (26) + 3;
                const int btnH  = juce::jmax (28, PinkXP::ui (28));
                return getLocalBounds()
                    .withTrimmedTop (tbBot + pad)
                    .withTrimmedBottom (btnH + pad * 2)
                    .reduced (pad, 0);
            }

            PinkXPAlertDialog&                         owner_;
            PinkAlertIcon                              icon_ = PinkAlertIcon::info;
            juce::String                               titleText_;
            juce::String                               bodyText_;
            PinkXP::SafeTextEditor                     bodyEditor_ { "pinkAlertBody" };
            PinkXP::TitleBarCloseButton                closeBtn_;
            std::vector<std::unique_ptr<juce::TextButton>> actionBtns_;
            juce::ComponentDragger                     dragger_;
            bool                                       dragging_ = false;
        };

        std::function<void (int)> onResult_;
        Content*                  content_            = nullptr;
        bool                      keepOpenForNonLast_ = false;
        bool                      dismissed_          = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PinkXPAlertDialog)
    };
} // namespace y2k::ui
