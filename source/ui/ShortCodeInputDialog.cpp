// ============================================================================
// source/ui/ShortCodeInputDialog.cpp
// ============================================================================
#include "source/ui/ShortCodeInputDialog.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#if JUCE_WINDOWS
 #include <windows.h>
#endif

namespace y2k::ui
{

namespace
{
    class ShortCodeEditorLookAndFeel final : public PinkXPLookAndFeel
    {
    public:
        juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override { return nullptr; }

        void fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor& ed) override
        {
            g.setColour (ed.findColour (juce::TextEditor::backgroundColourId));
            g.fillRect (0, 0, w, h);
        }

        void drawTextEditorOutline (juce::Graphics& g, int w, int h, juce::TextEditor& ed) override
        {
            const bool focused = ed.hasKeyboardFocus (true);
            const auto field = ed.findColour (juce::TextEditor::backgroundColourId);
            const auto outline = ed.findColour (focused ? juce::TextEditor::focusedOutlineColourId
                                                        : juce::TextEditor::outlineColourId);
            if (! field.isTransparent() && ! outline.isTransparent())
                y2k::ui::devicePanel::editorRim (g, { 0, 0, w, h }, field, focused);
        }
    };
} // namespace

class ShortCodeInputDialog::Content final : public juce::Component
{
public:
    Content (ShortCodeInputDialog& owner,
             Callbacks& cbs,
             const juce::String& initialText)
        : owner_ (owner), callbacks_ (cbs)
    {
        setLookAndFeel (&getPinkXPLookAndFeel());

        editor_.setLookAndFeel (&editorLnf_);
        editor_.setMultiLine (true, true);
        editor_.setReturnKeyStartsNewLine (false);
        editor_.setScrollbarsShown (true);
        editor_.setInputRestrictions (4096);
        editor_.onTextChange = [this]() { revalidateInput(); };
        editor_.onReturnKey  = [this]() { triggerApplyIfValid(); };
        editor_.onEscapeKey  = [this]() { owner_.closeButtonPressed(); };
        addAndMakeVisible (editor_);

        pasteBtn_.onClick  = [this]()
        {
            const auto clip = juce::SystemClipboard::getTextFromClipboard();
            if (clip.isNotEmpty())
            {
                editor_.setText (clip, true);
                revalidateInput();
            }
        };
        applyBtn_.onClick  = [this]() { triggerApplyIfValid(); };
        cancelBtn_.onClick = [this]() { owner_.closeButtonPressed(); };

        addAndMakeVisible (pasteBtn_);
        addAndMakeVisible (applyBtn_);
        addAndMakeVisible (cancelBtn_);

        themeSubToken_ = PinkXP::subscribeThemeChanged ([this]() { applyThemeAndLanguage(); });
        langSubToken_  = y2k::i18n::subscribe ([this]() { applyThemeAndLanguage(); });

        applyThemeAndLanguage();

        if (initialText.isNotEmpty())
            editor_.setText (initialText, false);
        else
        {
            const auto clip = juce::SystemClipboard::getTextFromClipboard();
            if (y2k::preset::extractShortCodeToken (clip).isNotEmpty())
                editor_.setText (clip, false);
        }
        revalidateInput();
    }

    ~Content() override
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken_);
        y2k::i18n::unsubscribe (langSubToken_);
        editor_.setLookAndFeel (nullptr);
        setLookAndFeel (nullptr);
    }

    void focusInput()
    {
        editor_.grabKeyboardFocus();
        editor_.selectAll();
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds();
        y2k::ui::devicePanel::panel (g, b, PinkXP::face, PinkXP::dark, 2, PinkXP::Millennium::Relief::raised);

        // Title bar (unified PinkXP title bar + unified close button)
        PinkXP::drawPinkTitleBar (g, titleBarRc_, y2k::tr ("Import Desk Short Code"), 10.5f);
        g.setColour (PinkXP::titleBarDividerColour());
        g.fillRect (titleBarRc_.getX(), titleBarRc_.getBottom(), titleBarRc_.getWidth(), 1);

        PinkXP::drawTitleBarCloseButton (g, closeRc_, closeHover_, false);

        // Subtitle hint
        g.setColour (PinkXP::readableInkOn (PinkXP::face).withAlpha (0.85f));
        g.setFont (PinkXP::getNoteFont (11.0f));
        g.drawText (y2k::tr ("Paste a Y2K-SET:// or Y2K-WKS:// code (full comments are auto-extracted):"),
                    hintRc_, juce::Justification::centredLeft, true);

        // Status / Live preview pill
        const bool hasText = editor_.getText().trim().isNotEmpty();
        const juce::Colour pillBg = decoded_.isValid()
                                        ? PinkXP::ok.withAlpha (0.16f)
                                        : (hasText ? PinkXP::danger.withAlpha (0.16f) : PinkXP::content);
        const juce::Colour pillBd = decoded_.isValid()
                                        ? PinkXP::ok
                                        : (hasText ? PinkXP::danger : PinkXP::shdw);
        y2k::ui::devicePanel::status (g, statusRc_, pillBg, pillBd);

        juce::String msg;
        if (decoded_.isValid())
        {
            msg = y2k::tr ("Ready: ") + decoded_.previewSummary;
            if (decoded_.isWorkshopPointer())
                msg << " (" << decoded_.canonicalToken << ")";
        }
        else if (hasText)
        {
            msg = decoded_.errorMessage.isNotEmpty()
                      ? decoded_.errorMessage
                      : y2k::tr ("No valid Y2K-SET:// or Y2K-WKS:// code detected.");
        }
        else
        {
            msg = y2k::tr ("Supports offline Y2K-SET:// codes and cloud Y2K-WKS:// Workshop pointers.");
        }

        g.setFont (PinkXP::getNoteFont (10.5f, decoded_.isValid() ? juce::Font::bold : juce::Font::plain));
        // The outline conveys status. Keep the message legible on its actual tinted surface.
        g.setColour (hasText ? PinkXP::readableInkOn (PinkXP::face.overlaidWith (pillBg))
                             : PinkXP::readableInkOn (PinkXP::content).withAlpha (0.78f));
        g.drawText (msg, statusRc_.reduced (PinkXP::ui (8), 0), juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (2);
        const int titleH = PinkXP::ui (26);
        titleBarRc_ = b.removeFromTop (titleH);
        closeRc_ = PinkXP::computeTitleBarCloseButtonBounds (titleBarRc_);

        auto body = b.reduced (PinkXP::ui (12), PinkXP::ui (10));
        hintRc_ = body.removeFromTop (PinkXP::ui (20));
        body.removeFromTop (PinkXP::ui (4));

        const int footerH = PinkXP::ui (30);
        auto footer = body.removeFromBottom (footerH);
        body.removeFromBottom (PinkXP::ui (8));

        statusRc_ = body.removeFromBottom (PinkXP::ui (26));
        body.removeFromBottom (PinkXP::ui (8));

        editor_.setBounds (body);

        const int gap = PinkXP::ui (8);
        const int pasteW  = PinkXP::ui (124);
        const int cancelW = PinkXP::ui (88);
        const int applyW  = PinkXP::ui (120);
        pasteBtn_.setBounds (footer.removeFromLeft (pasteW));
        cancelBtn_.setBounds (footer.removeFromRight (cancelW));
        footer.removeFromRight (gap);
        applyBtn_.setBounds (footer.removeFromRight (applyW));
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool ch = closeRc_.contains (e.getPosition());
        if (ch != closeHover_)
        {
            closeHover_ = ch;
            repaint (closeRc_.expanded (2));
        }
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (closeHover_)
        {
            closeHover_ = false;
            repaint (closeRc_.expanded (2));
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isLeftButtonDown())
            return;
        if (closeRc_.contains (e.getPosition()))
        {
            owner_.closeButtonPressed();
            return;
        }
        if (titleBarRc_.contains (e.getPosition()))
            dragger_.startDraggingComponent (&owner_, e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (titleBarRc_.contains (e.getMouseDownPosition()))
            dragger_.dragComponent (&owner_, e, nullptr);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            owner_.closeButtonPressed();
            return true;
        }
        return false;
    }

private:
    void applyThemeAndLanguage()
    {
        const auto bg = PinkXP::content;
        const auto fg = PinkXP::readableInkOn (bg);
        editor_.setColour (juce::TextEditor::backgroundColourId, bg);
        editor_.setColour (juce::TextEditor::textColourId, fg);
        editor_.setColour (juce::CaretComponent::caretColourId, fg);
        editor_.setColour (juce::TextEditor::outlineColourId, PinkXP::shdw);
        editor_.setColour (juce::TextEditor::focusedOutlineColourId, PinkXP::sel);
        // JUCE halves selection alpha on blur but leaves the selected ink unchanged.
        // Keep that ink readable on both the field and the fully focused selection.
        const auto selected = PinkXP::Craft::readableAccentOn (bg.interpolatedWith (PinkXP::sel, 0.45f), fg, 4.5f);
        editor_.setColour (juce::TextEditor::highlightColourId, selected);
        editor_.setColour (juce::TextEditor::highlightedTextColourId, fg);
        const auto f = PinkXP::getNoteFont (12.5f);
        editor_.setFont (f);
        editor_.applyFontToAllText (f, true);
        editor_.applyColourToAllText (fg, true);
        editor_.setTextToShowWhenEmpty (y2k::tr ("Paste Y2K-SET://1-... or Y2K-WKS://... here"),
                                        PinkXP::Craft::readableAccentOn (bg.interpolatedWith (fg, 0.58f), bg, 4.5f));

        pasteBtn_.setButtonText  (y2k::tr ("Paste Clipboard"));
        applyBtn_.setButtonText  (y2k::tr ("Apply Setup"));
        cancelBtn_.setButtonText (y2k::tr ("Cancel"));

        updateApplyButton();
        sendLookAndFeelChange();
        repaint();
    }

    void revalidateInput()
    {
        decoded_ = y2k::preset::decodeDeskShortCode (editor_.getText());
        updateApplyButton();
        repaint();
    }

    void updateApplyButton()
    {
        applyBtn_.setEnabled (decoded_.isValid());
        if (decoded_.isValid())
        {
            applyBtn_.setColour (juce::TextButton::buttonColourId, PinkXP::sel);
            const auto ink = PinkXP::readableInkOn (PinkXP::sel);
            applyBtn_.setColour (juce::TextButton::textColourOffId, ink);
            applyBtn_.setColour (juce::TextButton::textColourOnId, ink);
        }
        else
        {
            applyBtn_.removeColour (juce::TextButton::buttonColourId);
            applyBtn_.removeColour (juce::TextButton::textColourOffId);
            applyBtn_.removeColour (juce::TextButton::textColourOnId);
        }
    }

    void triggerApplyIfValid()
    {
        revalidateInput();
        if (! decoded_.isValid())
            return;
        auto copy = decoded_;
        auto cb = callbacks_.onApplyCode;
        owner_.closeButtonPressed();
        if (cb)
            cb (copy);
    }

    ShortCodeInputDialog&            owner_;
    Callbacks&                       callbacks_;
    ShortCodeEditorLookAndFeel       editorLnf_;
    juce::ComponentDragger           dragger_;

    juce::TextEditor                 editor_;
    juce::TextButton                 pasteBtn_;
    juce::TextButton                 applyBtn_;
    juce::TextButton                 cancelBtn_;

    juce::Rectangle<int>             titleBarRc_;
    juce::Rectangle<int>             closeRc_;
    juce::Rectangle<int>             hintRc_;
    juce::Rectangle<int>             statusRc_;
    bool                             closeHover_ = false;

    y2k::preset::DecodedShortCode    decoded_;
    int                              themeSubToken_ = 0;
    int                              langSubToken_  = 0;
};

ShortCodeInputDialog::ShortCodeInputDialog (juce::Rectangle<int> anchorScreenBounds,
                                            Callbacks callbacks,
                                            const juce::String& initialText,
                                            const juce::Component* owner)
    : juce::DocumentWindow ("Import Desk Short Code",
                            PinkXP::face,
                            0,
                            false),
      callbacks_ (std::move (callbacks))
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (false, false);
    setDropShadowEnabled (true);
    setOpaque (true);

    auto* content = new Content (*this, callbacks_, initialText);
    setContentOwned (content, false);

    const int w = PinkXP::ui (520);
    const int h = PinkXP::ui (236);
    const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
        *this, w, h, anchorScreenBounds, owner, true /*centerAroundAnchor*/, 10);

    addToDesktop (getDesktopWindowStyleFlags());
   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        peer->setCurrentRenderingEngine (0); // Software renderer (avoid secondary D2D/OpenGL deadlock)
   #endif
    setAlwaysOnTop (true);
    setVisible (true);
    y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon, false, 8);
    toFront (true);

    juce::Component::SafePointer<Content> safeContent (content);
    juce::MessageManager::callAsync ([safeContent]()
    {
        if (safeContent != nullptr)
            safeContent->focusInput();
    });
}

ShortCodeInputDialog::~ShortCodeInputDialog()
{
    clearContentComponent();
}

void ShortCodeInputDialog::closeButtonPressed()
{
    if (closing_)
        return;
    closing_ = true;
    setVisible (false);
    if (auto cb = callbacks_.onClosed)
        cb();
}

} // namespace y2k::ui
