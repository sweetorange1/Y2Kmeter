#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/WinampExclusive.h"
#if defined(Y2K_PETJAM_INTEGRATED)
 #include "source/PetJamProfile.h"
#endif

#include "source/i18n/Localisation.h"
#include "source/steam/Y2KAchievements.h"
#include "source/standalone/MacAppLifecycle.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/toys/ToyKit.h"

#include <algorithm>
#include <cmath>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    constexpr bool requireExplicitPlayback = true;
   #else
    constexpr bool requireExplicitPlayback = false;
   #endif

    void drawDefaultActionRing (juce::Graphics& g, juce::Rectangle<int> bounds)
    {
        if (bounds.isEmpty())
            return;
        if (PinkXP::Millennium::enabled())
            PinkXP::Millennium::drawFrame (g, bounds.expanded (2), PinkXP::sel, PinkXP::Millennium::Relief::recessed);
        else
        {
            g.setColour (PinkXP::sel);
            g.drawRect (bounds.expanded (2), 2);
        }
    }

    // The native LCD and classic 76x16 visualizer share 16 intensity rows.
    // An empty ramp leaves every original colour, including viscolor.txt,
    // unchanged. The skin itself can be shared by several player instances.
    std::array<juce::Colour, 16> visualizerRamp (const ModulePanel& panel)
    {
        std::array<juce::Colour, 16> ramp {};
        if (panel.getFullParamValue ("colorMap") > 0)
            for (size_t i = 0; i < ramp.size(); ++i)
                ramp[i] = panel.moduleAccent (juce::Colours::white, .22f + .78f * (float) i / 15.f);
        return ramp;
    }

   #if JUCE_WINDOWS
    bool setWinampHostDwmCloak (juce::Component* top, bool cloak) noexcept
    {
        if (top == nullptr)
            return false;
        auto* hwnd = reinterpret_cast<HWND> (top->getWindowHandle());
        if (hwnd == nullptr || ! IsWindow (hwnd))
            return false;

        using FnDwmSetWindowAttribute = HRESULT (WINAPI*) (HWND, DWORD, LPCVOID, DWORD);
        static FnDwmSetWindowAttribute fnSetAttr = []() -> FnDwmSetWindowAttribute
        {
            HMODULE mod = GetModuleHandleW (L"dwmapi.dll");
            if (mod == nullptr)
                mod = LoadLibraryW (L"dwmapi.dll");
            if (mod == nullptr)
                return nullptr;
            return reinterpret_cast<FnDwmSetWindowAttribute> (GetProcAddress (mod, "DwmSetWindowAttribute"));
        }();
        if (fnSetAttr == nullptr)
            return false;

        constexpr DWORD kDwmwaCloak = 13;
        const BOOL val = cloak ? TRUE : FALSE;
        return SUCCEEDED (fnSetAttr (hwnd, kDwmwaCloak, &val, sizeof (val)));
    }

    // Ensure borderless WS_POPUP floating Winamp windows advertise standard minimize & taskbar
    // support on Windows without introducing any WS_CAPTION / WS_SYSMENU chrome or border.
    void ensureWin32FloatingWindowMinimizable (juce::Component* top) noexcept
    {
        if (top == nullptr)
            return;
        auto* hwnd = reinterpret_cast<HWND> (top->getWindowHandle());
        if (hwnd == nullptr || ! IsWindow (hwnd))
            return;

        const LONG_PTR style = GetWindowLongPtrW (hwnd, GWL_STYLE);
        if ((style & WS_MINIMIZEBOX) == 0)
            SetWindowLongPtrW (hwnd, GWL_STYLE, style | WS_MINIMIZEBOX);

        const LONG_PTR exStyle = GetWindowLongPtrW (hwnd, GWL_EXSTYLE);
        if ((exStyle & WS_EX_TOOLWINDOW) != 0 || (exStyle & WS_EX_APPWINDOW) == 0)
            SetWindowLongPtrW (hwnd, GWL_EXSTYLE, (exStyle & ~WS_EX_TOOLWINDOW) | WS_EX_APPWINDOW);
    }
   #else
    bool setWinampHostDwmCloak (juce::Component*, bool) noexcept { return false; }
    void ensureWin32FloatingWindowMinimizable (juce::Component*) noexcept {}
   #endif

    bool isWinampAltKeyDownNow() noexcept
    {
       #if JUCE_WINDOWS
        return (GetAsyncKeyState (VK_MENU) & 0x8000) != 0;
       #else
        return juce::ModifierKeys::getCurrentModifiersRealtime().isAltDown();
       #endif
    }

    juce::String formatDurationMinSec (double seconds)
    {
        if (seconds <= 0.0 || ! std::isfinite (seconds))
            return "0:00";
        const int total = (int) std::llround (seconds);
        const int mins  = total / 60;
        const int secs  = total % 60;
        return juce::String (mins) + ":" + juce::String (secs).paddedLeft ('0', 2);
    }

    bool isPureAscii (const juce::String& s) noexcept
    {
        for (auto ch : s)
            if (ch < 32 || ch > 126)
                return false;
        return true;
    }

    // Extract a bright foreground text color from text.bmp (for CJK fallback rendering)
    juce::Colour sampleTextBmpForeground (const juce::Image& textBmp)
    {
        if (! textBmp.isValid())
            return juce::Colour (0xFF4CFF88);

        juce::Colour best (0xFF4CFF88);
        float bestLum = 0.15f;
        const int w = juce::jmin (textBmp.getWidth(), 80);
        const int h = juce::jmin (textBmp.getHeight(), 12);
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                const auto c = textBmp.getPixelAt (x, y);
                const float lum = c.getPerceivedBrightness();
                if (lum > bestLum)
                {
                    bestLum = lum;
                    best = c;
                }
            }
        }
        return best;
    }

    int eqSliderFrameFromDb (float db) noexcept
    {
        // Winamp eqmain.bmp has 28 frames: 0 = -12 dB (bottom), 14 = 0 dB, 27 = +12 dB (top)
        const float norm = juce::jlimit (0.0f, 1.0f, (db + 12.0f) / 24.0f);
        return juce::jlimit (0, 27, (int) std::lround (norm * 27.0f));
    }

    int rgbL1Distance (juce::Colour a, juce::Colour b) noexcept
    {
        return std::abs ((int) a.getRed()   - (int) b.getRed())
             + std::abs ((int) a.getGreen() - (int) b.getGreen())
             + std::abs ((int) a.getBlue()  - (int) b.getBlue());
    }

    // Returns true iff the given sprite slice contains at least two distinct pixel colors
    // (guards against overlaying blank fallback regions from partial .wsz skins).
    bool hasDistinctPixelRegion (const juce::Image& img, juce::Rectangle<int> region) noexcept
    {
        if (! img.isValid())
            return false;
        const auto r = region.getIntersection (img.getBounds());
        if (r.isEmpty())
            return false;
        const auto first = img.getPixelAt (r.getX(), r.getY());
        for (int y = r.getY(); y < r.getBottom(); ++y)
            for (int x = r.getX(); x < r.getRight(); ++x)
                if (rgbL1Distance (img.getPixelAt (x, y), first) > 12)
                    return true;
        return false;
    }

    // Detects whether a Winamp sprite sheet (titlebar.bmp shade bar or pledit.bmp bottom-right
    // mini time) already bakes a colon at (colonX, dotY1/dotY2) relative to empty well (bgX, bgY).
    bool hasBakedTimeColon (const juce::Image& sheet,
                            int bgX, int bgY,
                            int colonX, int dotY1, int dotY2) noexcept
    {
        if (! sheet.isValid())
            return false;
        const auto bounds = sheet.getBounds();
        if (! bounds.contains (bgX, bgY)
            || ! bounds.contains (colonX, dotY1)
            || ! bounds.contains (colonX, dotY2))
            return false;

        const auto bg = sheet.getPixelAt (bgX, bgY);
        return rgbL1Distance (sheet.getPixelAt (colonX, dotY1), bg) > 30
            || rgbL1Distance (sheet.getPixelAt (colonX, dotY2), bg) > 30;
    }

    // Temporarily lowers top-level AlwaysOnTop while a native OS FileChooser is open
    // so Windows never hides the file picker behind a pinned Y2Kmeter window.
    struct ScopedAlwaysOnTopRestore
    {
        juce::Component::SafePointer<juce::Component> top;
        bool wasOnTop = false;

        explicit ScopedAlwaysOnTopRestore (juce::Component* owner)
        {
            if (owner != nullptr)
            {
                top = owner->getTopLevelComponent();
                if (auto* t = top.getComponent())
                {
                    wasOnTop = t->isAlwaysOnTop();
                    if (wasOnTop)
                        t->setAlwaysOnTop (false);
                }
            }
        }

        ~ScopedAlwaysOnTopRestore()
        {
            restore();
        }

        void restore()
        {
            if (wasOnTop)
            {
                wasOnTop = false;
                if (auto* t = top.getComponent())
                {
                    t->setAlwaysOnTop (false);
                    t->setAlwaysOnTop (true);
                }
            }
        }
    };

    // Process-wide sticky profile & auto-play / dialog test configuration
    struct StickyProfileConfig
    {
        juce::SpinLock        lock;
        bool                  enabled               = true;
        juce::File            overrideFile;
        int                   autoPlayOverride      = -1; // -1 = auto (standalone only), 0 = off, 1 = on
        bool                  suppressDialogs       = false;
        int                   externalAudioOverride = -1; // -1 = live probe + SMTC, 0 = forced silent, 1 = forced active
        std::function<bool()> externalAudioProbe;
    };

    StickyProfileConfig& stickyProfileConfig()
    {
        static StickyProfileConfig cfg;
        return cfg;
    }

    thread_local int gWinampPreviewModeDepth = 0;
    thread_local int gWinampWelcomeDepth = 0;
} // namespace

WinampModule::ScopedWelcomeLaunch::ScopedWelcomeLaunch() noexcept { ++gWinampWelcomeDepth; }
WinampModule::ScopedWelcomeLaunch::~ScopedWelcomeLaunch() noexcept { --gWinampWelcomeDepth; }

WinampModule::ScopedPreviewMode::ScopedPreviewMode() noexcept
{
    ++gWinampPreviewModeDepth;
}

WinampModule::ScopedPreviewMode::~ScopedPreviewMode() noexcept
{
    if (gWinampPreviewModeDepth > 0)
        --gWinampPreviewModeDepth;
}

// ============================================================================
// Custom PinkXP Y2K Dialogs (Radio Stream URL + Unsupported Audio Format)
// ============================================================================
class WinampModule::RadioUrlDialog final : public juce::DocumentWindow
{
public:
    RadioUrlDialog (const juce::Component& source, juce::Rectangle<int> anchorScreenBounds,
                    std::function<void (bool confirmed, juce::String url, juce::String title)> onFinished)
        : juce::DocumentWindow (y2k::tr ("Open Radio Stream URL"),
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

        const auto sz = content_->computeRequiredSize();
        const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
            *this, sz.x, sz.y, anchorScreenBounds, &source);

        addToDesktop();
       #if JUCE_WINDOWS
        if (auto* peer = getPeer())
            if (peer->getAvailableRenderingEngines().size() > 1)
                peer->setCurrentRenderingEngine (0);
       #endif
        setVisible (true);
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon);
        toFront (true);
        if (content_ != nullptr)
            content_->focusUrlEditor();
    }

    ~RadioUrlDialog() override
    {
        setLookAndFeel (nullptr);
    }

    void closeButtonPressed() override
    {
        finish (false);
    }

    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    void finish (bool confirmed)
    {
        if (finished_)
            return;
        finished_ = true;
        juce::String url;
        juce::String title;
        if (confirmed && content_ != nullptr)
        {
            url   = content_->getUrlText();
            title = content_->getTitleText();
        }
        auto cb = std::move (onFinished_);
        if (cb)
            cb (confirmed, std::move (url), std::move (title));
    }

    class Content final : public juce::Component
    {
    public:
        explicit Content (RadioUrlDialog& owner)
            : owner_ (owner)
        {
            setOpaque (true);
            setWantsKeyboardFocus (true);
            setLookAndFeel (&getPinkXPLookAndFeel());

            const auto bg = PinkXP::content;
            const auto fg = PinkXP::readableInkOn (bg);
            const auto edFont = PinkXP::getNoteFont (12.5f);

            auto styleEditor = [&] (juce::TextEditor& ed)
            {
                ed.setLookAndFeel (&editorLnf_);
                ed.setMultiLine (false);
                ed.setReturnKeyStartsNewLine (false);
                ed.setScrollbarsShown (false);
                ed.setCaretVisible (true);
                ed.setSelectAllWhenFocused (true);
                ed.setFont (edFont);
                ed.setColour (juce::TextEditor::backgroundColourId,       bg);
                ed.setColour (juce::TextEditor::textColourId,             fg);
                ed.setColour (juce::TextEditor::outlineColourId,          PinkXP::dark);
                ed.setColour (juce::TextEditor::focusedOutlineColourId,   PinkXP::sel);
                ed.setColour (juce::TextEditor::highlightColourId,        PinkXP::sel.withAlpha (0.45f));
                ed.setColour (juce::TextEditor::highlightedTextColourId,  PinkXP::readableInkOn (PinkXP::sel));
                ed.setColour (juce::CaretComponent::caretColourId,        fg);
            };

            styleEditor (urlEditor_);
            urlEditor_.setText ("https://somafm.com/groovesalad.pls", false);
            urlEditor_.applyFontToAllText (edFont, true);
            urlEditor_.applyColourToAllText (fg, true);
            urlEditor_.onReturnKey = [this] { owner_.finish (true); };
            urlEditor_.onEscapeKey = [this] { owner_.finish (false); };
            addAndMakeVisible (urlEditor_);

            styleEditor (titleEditor_);
            titleEditor_.setText ({}, false);
            titleEditor_.applyFontToAllText (edFont, true);
            titleEditor_.applyColourToAllText (fg, true);
            titleEditor_.onReturnKey = [this] { owner_.finish (true); };
            titleEditor_.onEscapeKey = [this] { owner_.finish (false); };
            addAndMakeVisible (titleEditor_);

            cancelBtn_.setButtonText (y2k::tr ("Cancel"));
            cancelBtn_.onClick = [this] { owner_.finish (false); };
            cancelBtn_.setWantsKeyboardFocus (false);
            addAndMakeVisible (cancelBtn_);

            playBtn_.setButtonText (y2k::tr ("Play"));
            playBtn_.onClick = [this] { owner_.finish (true); };
            playBtn_.setWantsKeyboardFocus (false);
            addAndMakeVisible (playBtn_);

            closeBtn_.onClick = [this] { owner_.finish (false); };
            addAndMakeVisible (closeBtn_);
        }

        ~Content() override
        {
            urlEditor_.setLookAndFeel (nullptr);
            titleEditor_.setLookAndFeel (nullptr);
            setLookAndFeel (nullptr);
        }

        void focusUrlEditor()
        {
            urlEditor_.grabKeyboardFocus();
            urlEditor_.selectAll();
        }

        juce::String getUrlText() const   { return urlEditor_.getText().trim(); }
        juce::String getTitleText() const { return titleEditor_.getText().trim(); }

        static int measureButtonWidth (const juce::String& label, int minW)
        {
            const auto f = PinkXP::SymbolGlyphs::buttonFont (label, 11.5f, juce::Font::bold);
            const int tw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, label));
            return juce::jmax (minW, tw + PinkXP::ui (26));
        }

        juce::Point<int> computeRequiredSize() const
        {
            const int pad     = PinkXP::ui (12);
            const int tbH     = PinkXP::ui (26) + 2;
            const int lblH    = juce::jmax (18, PinkXP::ui (18));
            const int editH   = juce::jmax (26, PinkXP::ui (26));
            const int btnH    = juce::jmax (28, PinkXP::ui (30));
            const int targetW = juce::jmax (440, PinkXP::ui (460));
            const auto desc   = buildLeadLayout (targetW - pad * 2 - PinkXP::ui (24));
            const int cardH   = (int) std::ceil (desc.getHeight()) + PinkXP::ui (22);
            const int formH   = (lblH + editH + PinkXP::ui (8)) * 2;
            const int finalH  = tbH + 1 + pad + cardH + PinkXP::ui (10) + formH + PinkXP::ui (8) + btnH + pad + 4;
            return { targetW, juce::jmax (PinkXP::ui (260), finalH) };
        }

        void resized() override
        {
            const int pad   = PinkXP::ui (12);
            const auto tb   = getLocalBounds().withHeight (PinkXP::ui (26) + 2);
            const int lblH  = juce::jmax (18, PinkXP::ui (18));
            const int editH = juce::jmax (26, PinkXP::ui (26));
            const int btnH  = juce::jmax (28, PinkXP::ui (30));
            const int gap   = PinkXP::ui (10);

            closeBtn_.setBounds (PinkXP::computeTitleBarCloseButtonBounds (tb));

            const int btnY  = getHeight() - pad - btnH - 2;
            const int playW = measureButtonWidth (playBtn_.getButtonText(),   PinkXP::ui (96));
            const int cancW = measureButtonWidth (cancelBtn_.getButtonText(), PinkXP::ui (96));
            playBtn_.setBounds   (getWidth() - pad - playW - 2, btnY, playW, btnH);
            cancelBtn_.setBounds (playBtn_.getX() - gap - cancW, btnY, cancW, btnH);

            const int titleEditY = btnY - PinkXP::ui (12) - editH;
            const int urlEditY   = titleEditY - lblH - PinkXP::ui (8) - editH;

            urlEditor_.setBounds   (pad, urlEditY,   getWidth() - pad * 2, editH);
            titleEditor_.setBounds (pad, titleEditY, getWidth() - pad * 2, editH);
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds();
            PinkXP::drawRaised (g, b, PinkXP::face);

            const auto tb = PinkXP::drawPinkTitleBar (
                g, b.withHeight (PinkXP::ui (26) + 2),
                y2k::tr ("Open Radio Stream URL"), 11.0f);
            g.setColour (PinkXP::titleBarDividerColour());
            g.fillRect (b.getX() + 2, tb.getBottom(), b.getWidth() - 4, 1);

            const int pad  = PinkXP::ui (12);
            const int lblH = juce::jmax (18, PinkXP::ui (18));

            const int cardTop    = tb.getBottom() + 1 + pad;
            const int cardBottom = juce::jmax (cardTop + 24, urlEditor_.getY() - lblH - PinkXP::ui (10));
            const juce::Rectangle<int> card (pad, cardTop, getWidth() - pad * 2, cardBottom - cardTop);
            PinkXP::drawSunken (g, card, PinkXP::content);

            const auto textArea = card.reduced (PinkXP::ui (10), PinkXP::ui (8));
            const auto tl = buildLeadLayout (textArea.getWidth());
            g.saveState();
            g.reduceClipRegion (textArea);
            tl.draw (g, textArea.toFloat());
            g.restoreState();

            // Field labels above each TextEditor
            const auto lblFont = PinkXP::SymbolGlyphs::getFont (y2k::tr ("Stream URL"), 8.6f, juce::Font::bold);
            g.setFont (lblFont);
            g.setColour (PinkXP::ink);
            g.drawText (y2k::tr ("Stream URL"),
                        pad, urlEditor_.getY() - lblH, getWidth() - pad * 2, lblH,
                        juce::Justification::centredLeft, true);
            g.drawText (y2k::tr ("Station Name (Optional)"),
                        pad, titleEditor_.getY() - lblH, getWidth() - pad * 2, lblH,
                        juce::Justification::centredLeft, true);

            drawDefaultActionRing (g, playBtn_.getBounds());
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

        void mouseUp (const juce::MouseEvent&) override { dragging_ = false; }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::returnKey)
            {
                owner_.finish (true);
                return true;
            }
            if (key == juce::KeyPress::escapeKey)
            {
                owner_.finish (false);
                return true;
            }
            return false;
        }

    private:
        static juce::TextLayout buildLeadLayout (int maxWidth)
        {
            const auto lead = y2k::tr ("Enter an HTTP / HTTPS radio stream URL (MP3 / OGG) or remote .pls / .m3u playlist:");
            const auto font = PinkXP::SymbolGlyphs::getFont (lead, 8.6f, juce::Font::plain);
            juce::AttributedString as;
            as.setLineSpacing ((float) PinkXP::ui (3));
            as.setJustification (juce::Justification::topLeft);
            as.setWordWrap (juce::AttributedString::byWord);
            PinkXP::SymbolGlyphs::appendRuns (as, lead, font, PinkXP::ink);
            juce::TextLayout tl;
            tl.createLayout (as, (float) juce::jmax (100, maxWidth));
            return tl;
        }

        class DialogEditorLookAndFeel final : public PinkXPLookAndFeel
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
                const auto col = ed.findColour (focused ? juce::TextEditor::focusedOutlineColourId
                                                        : juce::TextEditor::outlineColourId);
                g.setColour (col);
                const int bw = focused ? 2 : 1;
                g.fillRect (0, 0, w, bw);
                g.fillRect (0, h - bw, w, bw);
                g.fillRect (0, 0, bw, h);
                g.fillRect (w - bw, 0, bw, h);
            }
        };

        DialogEditorLookAndFeel editorLnf_;
        RadioUrlDialog&         owner_;
        juce::TextEditor       urlEditor_;
        juce::TextEditor       titleEditor_;
        juce::TextButton       cancelBtn_;
        juce::TextButton            playBtn_;
        PinkXP::TitleBarCloseButton closeBtn_;
        juce::ComponentDragger dragger_;
        bool                   dragging_ = false;
    };

    Content* content_ = nullptr;
    std::function<void (bool, juce::String, juce::String)> onFinished_;
    bool finished_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RadioUrlDialog)
};

class WinampModule::UnsupportedAudioDialog final : public juce::DocumentWindow
{
public:
    UnsupportedAudioDialog (const juce::Component& source, juce::Rectangle<int> anchorScreenBounds,
                            const juce::StringArray& unsupportedFiles,
                            std::function<void()> onDismissed)
        : juce::DocumentWindow (y2k::tr ("Unsupported Audio Format"),
                                PinkXP::face,
                                0,
                                false /*addToDesktop*/),
          onDismissed_ (std::move (onDismissed))
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (0);
        setResizable (false, false);
        setDropShadowEnabled (false);
        setOpaque (true);
        setAlwaysOnTop (true);

        content_ = new Content (*this, unsupportedFiles);
        setContentOwned (content_, true);

        const auto sz = content_->computeRequiredSize();
        const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
            *this, sz.x, sz.y, anchorScreenBounds, &source);

        addToDesktop();
       #if JUCE_WINDOWS
        if (auto* peer = getPeer())
            if (peer->getAvailableRenderingEngines().size() > 1)
                peer->setCurrentRenderingEngine (0);
       #endif
        setVisible (true);
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon);
        toFront (true);
        if (content_ != nullptr)
            content_->grabKeyboardFocus();
    }

    ~UnsupportedAudioDialog() override
    {
        setLookAndFeel (nullptr);
    }

    void closeButtonPressed() override { dismiss(); }
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    void dismiss()
    {
        if (dismissed_)
            return;
        dismissed_ = true;
        auto cb = std::move (onDismissed_);
        if (cb)
            cb();
    }

    class Content final : public juce::Component
    {
    public:
        Content (UnsupportedAudioDialog& owner, const juce::StringArray& files)
            : owner_ (owner), files_ (files)
        {
            setOpaque (true);
            setWantsKeyboardFocus (true);
            setLookAndFeel (&getPinkXPLookAndFeel());

            okBtn_.setButtonText (y2k::tr ("OK"));
            okBtn_.onClick = [this] { owner_.dismiss(); };
            okBtn_.setWantsKeyboardFocus (false);
            addAndMakeVisible (okBtn_);

            closeBtn_.onClick = [this] { owner_.dismiss(); };
            addAndMakeVisible (closeBtn_);
        }

        ~Content() override
        {
            setLookAndFeel (nullptr);
        }

        juce::Point<int> computeRequiredSize() const
        {
            const int pad     = PinkXP::ui (12);
            const int tbH     = PinkXP::ui (26) + 2;
            const int btnH    = juce::jmax (28, PinkXP::ui (30));
            const int targetW = juce::jmax (420, PinkXP::ui (450));
            const auto tl     = buildMessageLayout (targetW - pad * 2 - PinkXP::ui (24));
            const int cardH   = (int) std::ceil (tl.getHeight()) + PinkXP::ui (24);
            const int finalH  = tbH + 1 + pad + cardH + PinkXP::ui (12) + btnH + pad + 4;
            return { targetW, juce::jmax (PinkXP::ui (200), finalH) };
        }

        void resized() override
        {
            const int pad  = PinkXP::ui (12);
            const auto tb  = getLocalBounds().withHeight (PinkXP::ui (26) + 2);
            const int btnH = juce::jmax (28, PinkXP::ui (30));
            const int btnW = juce::jmax (96, PinkXP::ui (108));

            closeBtn_.setBounds (PinkXP::computeTitleBarCloseButtonBounds (tb));
            okBtn_.setBounds (getWidth() - pad - btnW - 2,
                              getHeight() - pad - btnH - 2,
                              btnW, btnH);
        }

        void paint (juce::Graphics& g) override
        {
            const auto b = getLocalBounds();
            PinkXP::drawRaised (g, b, PinkXP::face);

            const auto tb = PinkXP::drawPinkTitleBar (
                g, b.withHeight (PinkXP::ui (26) + 2),
                y2k::tr ("Unsupported Audio Format"), 11.0f);
            g.setColour (PinkXP::titleBarDividerColour());
            g.fillRect (b.getX() + 2, tb.getBottom(), b.getWidth() - 4, 1);

            const int pad  = PinkXP::ui (12);
            const int btnH = juce::jmax (28, PinkXP::ui (30));
            const auto card = b.withTrimmedTop (tb.getBottom() + 1 + pad)
                               .withTrimmedBottom (btnH + pad * 2 + 4)
                               .reduced (pad, 0);
            PinkXP::drawSunken (g, card, PinkXP::content);

            const auto textArea = card.reduced (PinkXP::ui (12), PinkXP::ui (10));
            const auto tl = buildMessageLayout (textArea.getWidth());
            g.saveState();
            g.reduceClipRegion (textArea);
            tl.draw (g, textArea.toFloat());
            g.restoreState();

            drawDefaultActionRing (g, okBtn_.getBounds());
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

        void mouseUp (const juce::MouseEvent&) override { dragging_ = false; }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::returnKey || key == juce::KeyPress::escapeKey)
            {
                owner_.dismiss();
                return true;
            }
            return false;
        }

    private:
        juce::TextLayout buildMessageLayout (int maxWidth) const
        {
            const auto leadStr = y2k::tr ("The following audio file(s) could not be decoded and were skipped:");
            const auto noteStr = y2k::tr ("Supported formats: MP3, WAV, FLAC, OGG, M4A, AAC, WMA, AIFF, Opus, M3U / PLS.");

            const auto bodyFont = PinkXP::SymbolGlyphs::getFont (leadStr, 8.8f, juce::Font::plain);
            const auto itemFont = PinkXP::SymbolGlyphs::getFont (leadStr, 8.6f, juce::Font::bold);
            const auto noteFont = PinkXP::SymbolGlyphs::getFont (noteStr, 8.2f, juce::Font::plain);

            juce::AttributedString as;
            as.setLineSpacing ((float) PinkXP::ui (3));
            as.setJustification (juce::Justification::topLeft);
            as.setWordWrap (juce::AttributedString::byWord);

            PinkXP::SymbolGlyphs::appendRuns (as, leadStr + "\n\n", bodyFont, PinkXP::ink);

            const int maxShown = juce::jmin (5, files_.size());
            for (int i = 0; i < maxShown; ++i)
                PinkXP::SymbolGlyphs::appendRuns (as, "- " + files_[i] + "\n", itemFont, PinkXP::sel);
            if (files_.size() > maxShown)
            {
                const juce::String moreLine = "(+" + juce::String (files_.size() - maxShown) + " "
                                            + y2k::tr ("more file(s)") + ")\n";
                PinkXP::SymbolGlyphs::appendRuns (as, moreLine, noteFont, PinkXP::ink.withAlpha (0.80f));
            }

            PinkXP::SymbolGlyphs::appendRuns (as, "\n" + noteStr, noteFont, PinkXP::ink.withAlpha (0.82f));

            juce::TextLayout tl;
            tl.createLayout (as, (float) juce::jmax (100, maxWidth));
            return tl;
        }

        UnsupportedAudioDialog& owner_;
        juce::StringArray       files_;
        juce::TextButton            okBtn_;
        PinkXP::TitleBarCloseButton closeBtn_;
        juce::ComponentDragger  dragger_;
        bool                    dragging_ = false;
    };

    Content* content_ = nullptr;
    std::function<void()> onDismissed_;
    bool dismissed_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UnsupportedAudioDialog)
};

// ============================================================================
// Sticky Profile Persistence Hooks
// ============================================================================
void WinampModule::setStickyProfileEnabled (bool enabled) noexcept
{
    auto& cfg = stickyProfileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    cfg.enabled = enabled;
}

void WinampModule::setStickyProfileFileOverride (const juce::File& file)
{
    auto& cfg = stickyProfileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    cfg.overrideFile = file;
}

juce::File WinampModule::getStickyProfileFile()
{
    auto& cfg = stickyProfileConfig();
    {
        const juce::SpinLock::ScopedLockType sl (cfg.lock);
        if (cfg.overrideFile != juce::File())
            return cfg.overrideFile;
    }

    // Tests may explicitly supply a disposable profile above. Never inherit
    // or overwrite the user's player settings during an integration run.
    if (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", {}) == "1")
        return {};

   #if defined(Y2K_PETJAM_INTEGRATED)
    auto dir = y2k::profile::appDataRoot();
    if (dir == juce::File()) return {};
   #else
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #endif
   #if JUCE_WINDOWS
    // An unavailable roaming folder must never turn this into a drive-root path.
    if (dir == juce::File())
    {
        const auto fallback = juce::SystemStats::getEnvironmentVariable ("APPDATA", {});
        if (! juce::File::isAbsolutePath (fallback))
            return {};
        dir = juce::File (fallback);
    }
   #elif JUCE_MAC
    dir = dir.getChildFile ("Application Support");
   #endif
    return dir.getChildFile ("Y2Kmeter").getChildFile ("winamp_profile.settings");
}

bool WinampModule::hasSavedStickyProfile()
{
    auto& cfg = stickyProfileConfig();
    {
        const juce::SpinLock::ScopedLockType sl (cfg.lock);
        if (! cfg.enabled)
            return false;
    }

    const auto file = getStickyProfileFile();
    if (file.existsAsFile() && file.getSize() > 0)
        return true;
    if (file.hasFileExtension (".settings"))
    {
        const auto legacy = file.withFileExtension (".xml");
        if (legacy.existsAsFile() && legacy.getSize() > 0)
            return true;
    }
    return false;
}

void WinampModule::setAutoPlayOnLoadOverrideForTest (bool enabled) noexcept
{
    auto& cfg = stickyProfileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    cfg.autoPlayOverride = enabled ? 1 : 0;
}

void WinampModule::clearAutoPlayOnLoadOverrideForTest() noexcept
{
    auto& cfg = stickyProfileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    cfg.autoPlayOverride = -1;
}

bool WinampModule::isAutoPlayOnLoadEffective() noexcept
{
    auto& cfg = stickyProfileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    if (cfg.autoPlayOverride >= 0)
        return cfg.autoPlayOverride != 0;
    return ! requireExplicitPlayback && juce::JUCEApplicationBase::isStandaloneApp();
}

void WinampModule::setExternalAudioActiveProbe (std::function<bool()> probe)
{
    auto& cfg = stickyProfileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    cfg.externalAudioProbe = std::move (probe);
}

void WinampModule::setExternalAudioActiveOverrideForTest (std::optional<bool> activeOverride) noexcept
{
    auto& cfg = stickyProfileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    if (activeOverride.has_value())
        cfg.externalAudioOverride = (*activeOverride) ? 1 : 0;
    else
        cfg.externalAudioOverride = -1;
}

bool WinampModule::isExternalAudioCurrentlyPlaying()
{
    std::function<bool()> probeCopy;
    {
        auto& cfg = stickyProfileConfig();
        const juce::SpinLock::ScopedLockType sl (cfg.lock);
        if (cfg.externalAudioOverride >= 0)
            return cfg.externalAudioOverride != 0;
        probeCopy = cfg.externalAudioProbe;
    }

    if (probeCopy && probeCopy())
        return true;

    const auto snap = y2k::media::SystemMediaService::getInstance().getSnapshot();
    if (snap.active && snap.playing)
        return true;

    return false;
}

void WinampModule::setSuppressDialogsForTest (bool suppress) noexcept
{
    auto& cfg = stickyProfileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    cfg.suppressDialogs = suppress;
}

bool WinampModule::isRadioUrlDialogOpenForTest() const noexcept
{
    return radioUrlDialog_ != nullptr;
}

void WinampModule::closeRadioUrlDialogForTest()
{
    radioUrlDialog_.reset();
}

bool WinampModule::deleteSelectedTrackForTest()
{
    return removePlaylistTrackAt (selectedTrackIdx_);
}

int WinampModule::findSystemFollowPlaylistIndex() const noexcept
{
    const auto& tracks = engine_.getTracks();
    for (int i = 0; i < (int) tracks.size(); ++i)
        if (tracks[(size_t) i].isSystemFollow())
            return i;
    return -1;
}

const y2k::media::SystemMediaSnapshot& WinampModule::getCachedSystemMediaSnapshot() const
{
    auto& svc = y2k::media::SystemMediaService::getInstance();
    // Serial zero denotes the default empty snapshot. Live updates, mock
    // updates and clearing the mock all publish a serial under the same lock.
    // Never read the contents and their serial in separate transactions.
    svc.getSnapshotIfChanged (cachedSysMediaSerial_, cachedSysMediaSnap_);
    return cachedSysMediaSnap_;
}

juce::String WinampModule::buildSystemFollowPlaylistRowText() const
{
    const juce::String prefix = y2k::tr ("[SYS]") + " ";
    const auto& sysSnap = getCachedSystemMediaSnapshot();
    if (sysSnap.active && sysSnap.title.isNotEmpty())
    {
        juce::String line = sysSnap.artist.isNotEmpty()
                                ? (sysSnap.artist + " - " + sysSnap.title)
                                : sysSnap.title;
        if (sysSnap.sourceAppName.isNotEmpty())
            line += " (" + sysSnap.sourceAppName + ")";
        return prefix + line;
    }
    return y2k::tr ("[SYS] Follow System Playing");
}

bool WinampModule::addSystemFollowEntryToPlaylist()
{
    userRemovedSystemFollowEntry_ = false;
    const int existingIdx = findSystemFollowPlaylistIndex();
    if (existingIdx >= 0)
    {
        selectedTrackIdx_ = existingIdx;
        syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/true, /*showStatusMarquee=*/true);
        repaintFrameContent();
        return false;
    }
    const int inserted = engine_.insertTrackAt (0, y2k::winamp::WinampAudioEngine::makeSystemFollowEntry());
    observeSteamDemoQueue (false);
    selectedTrackIdx_ = inserted;
    syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/true, /*showStatusMarquee=*/true);
    notifyUserStateChanged();
    repaintFrameContent();
    return true;
}

void WinampModule::activatePlaylistTrack (int idx)
{
    if (idx < 0 || idx >= engine_.getTrackCount())
        return;
    selectedTrackIdx_ = idx;
    const auto* tr = engine_.getTrack (idx);
    if (tr != nullptr && tr->isSystemFollow())
    {
        engine_.selectAndPlay (idx); // sets currentIndex_ = idx, stops local/radio playback, triggers onSystemFollowActivated
        setFollowSystemPlayingInternal (true, /*allowAutoOpenCover=*/true, /*showStatusMarquee=*/true);
        notifyUserStateChanged();
        repaintFrameContent();
        return;
    }
    engine_.selectAndPlay (idx);
}

bool WinampModule::removePlaylistTrackAt (int idx)
{
    if (idx < 0 || idx >= engine_.getTrackCount())
        return false;
    const auto* tr = engine_.getTrack (idx);
    const bool removingSys = (tr != nullptr && tr->isSystemFollow());
    if (removingSys)
        userRemovedSystemFollowEntry_ = true;
    engine_.removeTrack (idx);
    selectedTrackIdx_ = juce::jlimit (-1, engine_.getTrackCount() - 1, idx);
    syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/removingSys);
    notifyUserStateChanged();
    repaintFrameContent();
    return true;
}

void WinampModule::syncFollowSystemWithPlaylistEntry (bool allowAutoOpenCover, bool showStatusMarquee)
{
    const bool hasSys = hasSystemFollowPlaylistEntry();
    // In the private preview the [SYS] row is optional. Its presence must not
    // redirect Play/Pause to another application when a local song is queued.
    if (requireExplicitPlayback && hasSys && ! followSystemPlaying_ && ! allowAutoOpenCover)
        return;
    setFollowSystemPlayingInternal (hasSys, allowAutoOpenCover, showStatusMarquee);
}

WinampModule::OfflineExportState WinampModule::captureOfflineExportState() const
{
    OfflineExportState st;
    st.moduleState        = savePersistentState();
    st.hasEq              = dockLayout_.isDeckVisible (DeckId::eq);
    st.hasPlaylist        = dockLayout_.isDeckVisible (DeckId::playlist);
    st.hasArtDeck         = dockLayout_.isDeckVisible (DeckId::cover);
    st.logicalClusterSize = computeClusterPixelSize();

    if (isUsingWmpFreeformSkin() && wmpRuntime_ != nullptr)
        st.activeSkinDisplayName = wmpRuntime_->getSkin().title.isNotEmpty()
                                       ? wmpRuntime_->getSkin().title
                                       : juce::File (activeSkinPath_).getFileNameWithoutExtension();
    else if (! isUsingBuiltInSkin() && activeSkinPath_.isNotEmpty())
        st.activeSkinDisplayName = juce::File (activeSkinPath_).getFileNameWithoutExtension();
    else
        st.activeSkinDisplayName = "Y2K Vector Skin";

    const auto rs = buildRenderState();
    if (rs.coverArtwork.isValid())
    {
        st.coverArtwork = juce::Image (juce::Image::ARGB,
                                       rs.coverArtwork.getWidth(),
                                       rs.coverArtwork.getHeight(),
                                       true,
                                       juce::SoftwareImageType {});
        juce::Graphics cg (st.coverArtwork);
        cg.drawImageAt (rs.coverArtwork, 0, 0);
    }
    st.coverArtist      = rs.coverArtist;
    st.coverSourceBadge = rs.coverSourceBadge.isNotEmpty() ? rs.coverSourceBadge : juce::String ("LOCAL");
    if (rs.externalFollowMarquee.isNotEmpty())
        st.activeTrackTitle = rs.externalFollowMarquee;
    else if (rs.coverTitle.isNotEmpty())
        st.activeTrackTitle = rs.coverTitle;
    else if (const auto* cur = engine_.getCurrentTrack())
        st.activeTrackTitle = cur->displayTitle;
    else
        st.activeTrackTitle = "Y2K Meter Winamp 2.x";

    return st;
}

juce::Image WinampModule::captureSoftwareDeckSnapshot() const
{
    const auto sz = getLocalBounds().isEmpty() ? computeClusterPixelSize() : getLocalBounds().getBottomRight();
    const int w = juce::jmax (16, sz.x);
    const int h = juce::jmax (16, sz.y);
    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        const_cast<WinampModule*> (this)->paintEntireComponent (g, true);
    }
    return img;
}

void WinampModule::applyOfflineExportState (const OfflineExportState& st)
{
    if (st.moduleState.isValid())
        restorePersistentState (st.moduleState);

    offlineExportStepping_     = true;
    offlineExportElapsedSec_   = 0.0;
    offlineExportDurationSec_  = 0.0;
    offlineExportTrackTitle_   = st.activeTrackTitle;
    offlineExportCoverArtist_  = st.coverArtist;
    offlineExportSourceBadge_  = st.coverSourceBadge.isNotEmpty() ? st.coverSourceBadge : juce::String ("LOCAL");
    if (st.coverArtwork.isValid())
    {
        // Copy into pure SoftwareImageType so offline export never touches D2D
        offlineExportCoverArtwork_ = juce::Image (juce::Image::ARGB,
                                                  st.coverArtwork.getWidth(),
                                                  st.coverArtwork.getHeight(),
                                                  true,
                                                  juce::SoftwareImageType {});
        juce::Graphics cg (offlineExportCoverArtwork_);
        cg.drawImageAt (st.coverArtwork, 0, 0);
    }
    else
    {
        offlineExportCoverArtwork_ = {};
    }
}

void WinampModule::stepOfflineExportFrame (double dtSec,
                                           const float* pcmL,
                                           const float* pcmR,
                                           int numSamples,
                                           double elapsedSec)
{
    offlineExportStepping_   = true;
    offlineExportElapsedSec_ = juce::jmax (0.0, elapsedSec);

    const float dt = (float) juce::jlimit (0.001, 0.25, dtSec);
    marqueeScrollPx_ += dt * 22.0f;
    if (marqueeScrollPx_ > 20000.0f)
        marqueeScrollPx_ = 0.0f;

    if (coverArtMode_ == y2k::winamp::CoverArtMode::spinningVinyl)
        coverVinylAngleRad_ = std::fmod (coverVinylAngleRad_ + dt * 1.65f, juce::MathConstants<float>::twoPi);

    // Deterministic 76-point oscilloscope + 19-band spectrum driven directly from offline stereo PCM
    if (pcmL != nullptr && numSamples > 0)
    {
        const float* rPtr = (pcmR != nullptr) ? pcmR : pcmL;
        for (int i = 0; i < 76; ++i)
        {
            const int sIdx = juce::jlimit (0, numSamples - 1, (i * numSamples) / 76);
            visScope_[(size_t) i] = juce::jlimit (-1.0f, 1.0f, 0.5f * (pcmL[sIdx] + rPtr[sIdx]));
        }

        // Goertzel-like multi-band energy across 19 classic Winamp log-spaced bands (60Hz..14kHz)
        static constexpr float kBandHz[19] = {
            60.0f, 95.0f, 145.0f, 220.0f, 320.0f, 460.0f, 650.0f, 920.0f, 1280.0f, 1750.0f,
            2350.0f, 3100.0f, 4050.0f, 5200.0f, 6600.0f, 8200.0f, 10000.0f, 12000.0f, 14500.0f
        };
        const int evalN = juce::jmin (numSamples, 512);
        const float twoPiOverSr = juce::MathConstants<float>::twoPi / 48000.0f;
        for (int b = 0; b < 19; ++b)
        {
            const float w = twoPiOverSr * kBandHz[b];
            const float coeff = 2.0f * std::cos (w);
            float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
            for (int n = 0; n < evalN; ++n)
            {
                const float x = 0.5f * (pcmL[n] + rPtr[n]);
                s0 = x + coeff * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            const float power = juce::jmax (0.0f, s1 * s1 + s2 * s2 - coeff * s1 * s2);
            const float mag   = std::sqrt (power) / (float) juce::jmax (1, evalN);
            const float level = juce::jlimit (0.0f, 1.0f, std::pow (mag * (5.5f + (float) b * 0.45f), 0.58f));
            const float decay = juce::jmax (0.0f, visBars_[(size_t) b] - dt * 2.4f);
            visBars_[(size_t) b] = juce::jmax (level, decay);
            const float pkDecay = juce::jmax (0.0f, visPeaks_[(size_t) b] - dt * 0.9f);
            visPeaks_[(size_t) b] = juce::jmax (visBars_[(size_t) b], pkDecay);
        }
    }
    stepExclusiveDeck (dt);
}

void WinampModule::stepExclusiveDeck (float dt)
{
    // Keep the real analyser untouched. Both export and the live timer advance
    // the same gentle attack/release, even for a deck drawn into several skins.
    const float rise = 1.f-std::exp(-dt/.052f), fall = 1.f-std::exp(-dt/.096f);
    float force = 0.f;
    for (size_t i=0; i<deckBars_.size(); ++i)
    {
        auto& v = deckBars_[i];
        const float raw = juce::jlimit (0.f,1.f,visBars_[i]);
        v += (raw-v)*(raw>v ? rise : fall);
        if (v < .002f) v=0.f;
        force = juce::jmax (force,v);
    }
    deckPhase_ = std::fmod(deckPhase_+dt*force*3.4f,juce::MathConstants<float>::twoPi);
}

void WinampModule::scheduleStickyProfileSave()
{
    if (restoringState_)
        return;
    uncommittedWelcomeLaunch_ = false;
    stickySaveTimer_.startTimer (350);
}

void WinampModule::saveStickyProfile() const
{
    if (restoringState_)
        return;

    auto& cfg = stickyProfileConfig();
    {
        const juce::SpinLock::ScopedLockType sl (cfg.lock);
        if (! cfg.enabled)
            return;
    }

    const auto file = getStickyProfileFile();
    if (file == juce::File())
        return;

    file.getParentDirectory().createDirectory();
    auto state = savePersistentState();
    // Sticky player preferences cross layout boundaries. Toybox belongs to
    // each placement, so keep it in normal workspace and export states only.
    state.removeProperty (kParamToyInteract, nullptr);
    state.removeProperty (kParamToyEmojiBurst, nullptr);
    if (auto xml = state.createXml())
        file.replaceWithText (xml->toString());
}

bool WinampModule::loadStickyProfileIfPresent()
{
    auto& cfg = stickyProfileConfig();
    {
        const juce::SpinLock::ScopedLockType sl (cfg.lock);
        if (! cfg.enabled)
            return false;
    }

    const auto file = getStickyProfileFile();
    juce::File sourceFile = file;
    bool migratedFromLegacy = false;

    // Seamless one-time migration from legacy winamp_profile.xml -> winamp_profile.settings
    // so Steam Auto-Cloud (*.settings) syncs Winamp preferences & active queue automatically.
    if (! sourceFile.existsAsFile() && file.hasFileExtension (".settings"))
    {
        const auto legacy = file.withFileExtension (".xml");
        if (legacy.existsAsFile())
        {
            sourceFile = legacy;
            migratedFromLegacy = true;
        }
    }

    if (! sourceFile.existsAsFile())
        return false;

    if (auto xml = juce::XmlDocument::parse (sourceFile))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        if (tree.isValid())
        {
            tree.removeProperty (kParamToyInteract, nullptr);
            tree.removeProperty (kParamToyEmojiBurst, nullptr);
            restorePersistentState (tree);
            if (migratedFromLegacy)
            {
                saveStickyProfile();
                if (file.existsAsFile() && file.getSize() > 0)
                    sourceFile.deleteFile();
            }
            return true;
        }
    }
    return false;
}

void WinampModule::observeSteamDemoQueue (bool userEdit)
{
    if (steamDemoPath_ == juce::File {}) return;
    const auto& queue = engine_.getTracks();
    const bool present = std::any_of (queue.begin(), queue.end(), [this] (const auto& track)
    {
        return ! track.isStream() && track.file == steamDemoPath_;
    });
    observedQueueSize_ = engine_.getTrackCount();
    if (userEdit && present != steamDemoInQueue_)
    {
        userRemovedSteamDemo_ = ! present;
        // A removal before the initial timer fires must not accidentally start the radio.
        if (! present) externalSeedReceived_ = true;
    }
    steamDemoInQueue_ = present;
}

void WinampModule::playStartupTrack (int index)
{
    const auto* track = engine_.getTrack (index);
    if (track == nullptr || track->isSystemFollow()) return;
    const bool localOnce = steamDemoPath_ != juce::File {} && track->file == steamDemoPath_;
    if (startupPlaybackHook_) { startupPlaybackHook_ (index, localOnce); return; }
    if (localOnce)
        engine_.playLocalFileOnce (steamDemoPath_); // Don't roll into a saved Internet station.
    else
        engine_.selectAndPlay (index);
}

void WinampModule::scheduleAutoPlayOnLoad()
{
    juce::Component::SafePointer<WinampModule> safe (this);
    // Defer 80ms so the floating Winamp window paints & reveals smoothly BEFORE
    // selectAndPlay() opens WASAPI/DirectSound audio output on the UI thread.
    juce::Timer::callAfterDelay (80, [safe]
    {
        auto* self = safe.getComponent();
        if (self == nullptr)
            return;

        if (! shouldAutoPlayOnLoad (isAutoPlayOnLoadEffective(),
                                    self->engine_.getTrackCount(),
                                    self->engine_.getPlayState() == y2k::winamp::PlayState::playing,
                                    self->externalSeedReceived_))
            return;

        // Directive 3: If external audio is currently playing (AnalyserHub RMS > -52 dBFS or playing SMTC),
        // DO NOT auto-play the bundled demo track — stay on [SYS] Follow System Playing with zero audio clash!
        if (self->skipInitialAutoPlayForExternalAudio_ || isExternalAudioCurrentlyPlaying())
        {
            const int sysIdx = self->findSystemFollowPlaylistIndex();
            if (sysIdx >= 0)
            {
                self->selectedTrackIdx_ = sysIdx;
                self->engine_.selectAndPlay (sysIdx);
                self->syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/false);
            }
            return;
        }

        int startIdx = (self->selectedTrackIdx_ >= 0 && self->selectedTrackIdx_ < self->engine_.getTrackCount())
                           ? self->selectedTrackIdx_
                           : 0;
        if (const auto* tr = self->engine_.getTrack (startIdx); tr != nullptr && tr->isSystemFollow())
        {
            for (int i = 0; i < self->engine_.getTrackCount(); ++i)
            {
                if (const auto* cand = self->engine_.getTrack (i); cand != nullptr && ! cand->isSystemFollow())
                {
                    startIdx = i;
                    break;
                }
            }
        }
        self->selectedTrackIdx_ = startIdx;
        self->playStartupTrack (startIdx);
    });
}

void WinampModule::deleteStickyProfile() const
{
    auto& cfg = stickyProfileConfig();
    {
        const juce::SpinLock::ScopedLockType sl (cfg.lock);
        if (! cfg.enabled)
            return;
    }

    const auto file = getStickyProfileFile();
    if (file.existsAsFile())
        file.deleteFile();
    if (file.hasFileExtension (".settings"))
    {
        const auto legacy = file.withFileExtension (".xml");
        if (legacy.existsAsFile())
            legacy.deleteFile();
    }
}

// ============================================================================
// Lifecycle
// ============================================================================
WinampModule::WinampModule()
    : ModulePanel (ModuleType::winampPlayer)
{
    dockLayout_.resetToDefaultLayout();

    // Smallest valid cluster at minimum free scale (0.5x Main Shaded / compact WMP)
    setMinSize (64, juce::jmax (7, (int) std::floor ((double) y2k::winamp::kShadeHeight * (double) kMinRenderScale)));

    // Frameless multi-deck cluster: ALWAYS non-opaque so L-shape cutouts stay transparent
    // (never call setGlSafeImageCache here; 30Hz playback animation paints live).
    setOpaque (false);
    setControlPanelEnabled (false);
    setWantsKeyboardFocus (true);

    // Resolution-aware default scale: 1.25x on 2K/4K/HiDPI displays, 1x on low-resolution displays (e.g. 1080p/720p)
    renderScale_      = scaleForPresetIndex (computeDefaultScalePresetIndexForCurrentDisplay());
    wheelTargetScale_ = renderScale_;

    previewOnly_ = (gWinampPreviewModeDepth > 0);

    // Built-in HD vector skin uses skin_ == nullptr (skips building 12 unused classic BMPs on ctor!)
    lastTickSec_ = juce::Time::getMillisecondCounterHiRes() * 0.001;

    // Restore sticky user profile (playlist, skin, EQ, dock layout, scale, radio buffer) across delete/re-insert.
    // First load seeds the edition's playlist (local demo only on Steam).
    // with EQ enabled by default. Preview-only snapshots skip all disk I/O & audio init.
    if (! previewOnly_)
    {
        engine_.onSystemFollowActivated = [this]()
        {
            if (! followSystemPlaying_)
                setFollowSystemPlaying (true);
            repaintFrameContent();
        };

        steamDemoPath_ = y2k::winamp::WinampAudioEngine::steamDemoPath();
        if (steamDemoPath_ != juce::File {})
            userRemovedSteamDemo_ = false;
        const bool loadedSticky = loadStickyProfileIfPresent();
        uncommittedWelcomeLaunch_ = (gWinampWelcomeDepth > 0);
        if (! loadedSticky && ! uncommittedWelcomeLaunch_)
        {
            engine_.populateDefaultStarterPlaylist();
            engine_.setEqEnabled (true);
            // Issue 6 + Directive 2: seed [SYS] Follow System Playing entry by default & sync follow state from playlist
            if (! userRemovedSystemFollowEntry_ && ! hasSystemFollowPlaylistEntry())
                engine_.insertTrackAt (0, y2k::winamp::WinampAudioEngine::makeSystemFollowEntry());
            syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/false);

            // Directive 3: If external audio is already playing on first add, skip demo auto-play and follow system!
            if (! requireExplicitPlayback && isExternalAudioCurrentlyPlaying() && hasSystemFollowPlaylistEntry())
            {
                skipInitialAutoPlayForExternalAudio_ = true;
                const int sysIdx = findSystemFollowPlaylistIndex();
                selectedTrackIdx_ = sysIdx;
                engine_.selectAndPlay (sysIdx);
            }
            else
            {
                skipInitialAutoPlayForExternalAudio_ = false;
                const int firstPlayable = engine_.findFirstPlayableTrackIndex();
                selectedTrackIdx_ = (firstPlayable >= 0) ? firstPlayable : ((engine_.getTrackCount() > 0) ? 0 : -1);
            }
        }
        else
        {
            syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/false);
        }
    }

    const auto defSz = computeClusterPixelSize();
    setDefaultSize (defSz.x, defSz.y);
    setSize (defSz.x, defSz.y);

    if (! previewOnly_)
    {
        observeSteamDemoQueue (false);
        engine_.onStateChanged = [this]
        {
            if (engine_.getPlayState() == y2k::winamp::PlayState::playing) explicitTitleFollow_ = false;
            if (previousTitleIndex_ != engine_.getCurrentIndex() || previousTitleState_ != engine_.getPlayState())
            {
                previousTitleIndex_ = engine_.getCurrentIndex();
                previousTitleState_ = engine_.getPlayState();
                lastTransportTime_ = juce::Time::getMillisecondCounterHiRes() * 0.001;
            }
            if (! restoringState_ && steamDemoPath_ != juce::File {} && observedQueueSize_ != engine_.getTrackCount())
                observeSteamDemoQueue (true);
            if (! explicitTitleFollow_ && engine_.getCurrentIndex() >= 0)
                selectedTrackIdx_ = engine_.getCurrentIndex();
            if (! restoringState_)
                syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/false);
            refreshLocalArtworkCacheForCurrentTrack();
            if (playlistHub_ != nullptr)
                playlistHub_->refreshLiveQueueView();
            updateTimerCadence();
            repaint();
        };

        engine_.onUnsupportedFile = [this] (const juce::String& fileNameOrTitle)
        {
            juce::StringArray arr;
            if (fileNameOrTitle.isNotEmpty())
                arr.add (fileNameOrTitle);
            showUnsupportedAudioAlert (arr);
        };

        themeToken_ = PinkXP::subscribeThemeChanged ([this]
        {
            syncBackdropMode();
            repaint();
        });

        chromaRevealToken_ = PinkXP::subscribeChromaRevealChanged ([this] (juce::Component* prev, juce::Component* next)
        {
            if (prev == this || next == this || next == nullptr)
            {
                syncBackdropMode();
                repaint();
            }
        });

        langToken_ = y2k::i18n::subscribe ([this]
        {
            repaint();
        });
    }

    syncBackdropMode();
    if (! previewOnly_)
    {
        updateTimerCadence();
        if (! uncommittedWelcomeLaunch_)
            scheduleAutoPlayOnLoad();
    }
}

WinampModule::~WinampModule()
{
    wheelScaleTimer_.stopTimer();
    stickySaveTimer_.stopTimer();
    wheelScaleAnimating_     = false;
    wheelScaleGestureActive_ = false;
    uncloakHostAndDismissOverlay();
    stopTimer();
    if (! previewOnly_ && ! uncommittedWelcomeLaunch_)
        saveStickyProfile();
    engine_.onStateChanged          = nullptr;
    engine_.onUnsupportedFile       = nullptr;
    engine_.onSystemFollowActivated = nullptr;
    wmpRuntime_.reset();
    radioUrlDialog_.reset();
    unsupportedAudioDialog_.reset();
    playlistHub_.reset();
    mediaSourceClient_.reset();
    skinBrowser_.reset();
    museumClient_.reset();

    if (langToken_ >= 0)
    {
        y2k::i18n::unsubscribe (langToken_);
        langToken_ = -1;
    }
    if (chromaRevealToken_ >= 0)
    {
        PinkXP::unsubscribeChromaRevealChanged (chromaRevealToken_);
        chromaRevealToken_ = -1;
    }
    if (themeToken_ >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeToken_);
        themeToken_ = -1;
    }
}

void WinampModule::parentHierarchyChanged()
{
    ModulePanel::parentHierarchyChanged();

    if (isFloating())
    {
        auto* top = getTopLevelComponent();
        if (top != nullptr && top != this && top->isOnDesktop())
            ensureWin32FloatingWindowMinimizable (top);
    }
}

void WinampModule::visibilityChanged()
{
    if (! isShowing())
        return;

    // On initial desktop show AND when restoring from taskbar / Dock: ensure the floating Win32
    // HWND advertises WS_MINIMIZEBOX + WS_EX_APPWINDOW, clear stale press/hover state, ensure host
    // is uncloaked, reset repaint coalescing, and trigger an immediate crisp frame redraw.
    pressedZone_ = HitZone::none;
    pressedDeck_ = DeckId::none;
    if (auto* top = getTopLevelComponent(); top != nullptr && top != this)
    {
        if (isFloating() && top->isOnDesktop())
            ensureWin32FloatingWindowMinimizable (top);
        if (cloakedHostTop_.getComponent() == top)
            uncloakHostAndDismissOverlay();
    }

    resetRepaintCoalescing();
    updateTimerCadence();
    repaint();
}

void WinampModule::minimizeWinampWindow()
{
    ++minimizeRequestCount_;
    uncloakHostAndDismissOverlay();
    hoveredZone_ = HitZone::none;
    pressedZone_ = HitZone::none;
    pressedDeck_ = DeckId::none;

    if (testMinimizeHook_)
    {
        auto hook = testMinimizeHook_;
        hook();
    }

    auto* top = getTopLevelComponent();
    const bool hasHost = (top != nullptr && top != this);
    auto* peer = hasHost ? top->getPeer() : nullptr;
    const auto action = decideMinimizeAction (hasHost, peer != nullptr, isFloating());
    if (action == MinimizeTargetAction::none)
        return;

    if (action == MinimizeTargetAction::minimizeFloatingHostWindow)
        ensureWin32FloatingWindowMinimizable (top);

    if (auto* rw = dynamic_cast<juce::ResizableWindow*> (top))
        rw->setMinimised (true);
    else if (peer != nullptr)
        peer->setMinimised (true);
}

float WinampModule::quantizeRenderScale (float raw) noexcept
{
    const float clamped = juce::jlimit (kMinRenderScale, kMaxRenderScale, raw);
    return juce::jlimit (kMinRenderScale, kMaxRenderScale,
                         std::round (clamped * 100.0f) * 0.01f);
}

float WinampModule::scaleForPresetIndex (int idx) noexcept
{
    switch (juce::jlimit (0, 3, idx))
    {
        case 0:  return 1.00f;
        case 1:  return 1.25f;
        case 2:  return 1.50f;
        case 3:  return 2.00f;
        default: return 1.25f;
    }
}

int WinampModule::nearestScalePresetIndex (float scale) noexcept
{
    static constexpr float kPresets[4] = { 1.00f, 1.25f, 1.50f, 2.00f };
    int   bestIdx  = 1;
    float bestDist = 1.0e9f;
    for (int i = 0; i < 4; ++i)
    {
        const float d = std::abs (scale - kPresets[i]);
        if (d < bestDist)
        {
            bestDist = d;
            bestIdx  = i;
        }
    }
    return bestIdx;
}

void WinampModule::setRenderScale (float nextScale, bool recordUndo, bool coalesceUndo)
{
    cancelWheelScaleAnimation();
    flushWheelScaleGesture (false);
    applyRenderScale (nextScale, recordUndo, coalesceUndo, nullptr, false);
    wheelTargetScale_ = renderScale_;
}

int WinampModule::computeDefaultScalePresetIndexForDisplay (juce::Rectangle<int> logicalTotalArea,
                                                            double displayScaleFactor) noexcept
{
    const double s = (displayScaleFactor > 0.1) ? displayScaleFactor : 1.0;
    const int logicalW = logicalTotalArea.getWidth();
    const int logicalH = logicalTotalArea.getHeight();
    if (logicalW <= 0 || logicalH <= 0)
        return (int) ScalePreset::x125;

    const int physW = (int) std::lround ((double) logicalW * s);
    const int physH = (int) std::lround ((double) logicalH * s);

    // 4K (3840x2160) & 2K/QHD (2560x1440) / HiDPI Retina displays with >= 900 logical height -> 1.25x;
    // Lower-resolution screens (1080p / 900p / 768p / 720p) -> 1x so Winamp stays compact and unobtrusive.
    const bool isHighRes = (physW >= 2560 || physH >= 1440) && logicalH >= 900;
    return isHighRes ? (int) ScalePreset::x125 : (int) ScalePreset::x1;
}

int WinampModule::computeDefaultScalePresetIndexForCurrentDisplay() noexcept
{
    auto& desktop = juce::Desktop::getInstance();
    const auto& displays = desktop.getDisplays();
    const juce::Displays::Display* disp = nullptr;

    const auto cursor = desktop.getMainMouseSource().getScreenPosition().roundToInt();
   #if JUCE_WINDOWS
    auto pointer = juce::Rectangle<int>().withPosition (cursor);
    disp = displays.getDisplayForScreenAnchor (nullptr, pointer);
   #else
    disp = displays.getDisplayForPoint (cursor);
   #endif
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();
    if (disp == nullptr)
        return (int) ScalePreset::x125;

    return computeDefaultScalePresetIndexForDisplay (disp->totalArea, disp->scale);
}

void WinampModule::setScalePresetIndex (int idx, bool recordUndo)
{
    applyScalePreset ((ScalePreset) juce::jlimit (0, 3, idx), recordUndo);
}

void WinampModule::setSkinMaskEnabled (bool /*enabled*/, bool /*notifyUser*/)
{
    // Shaped skin cutout (region.txt) is now permanently enabled now that all classic & WMP shaped
    // skins are fully supported; legacy callers keep skinMaskEnabled_ = true.
    skinMaskEnabled_ = true;
}

bool WinampModule::areAllVisibleDecksShaded() const noexcept
{
    for (DeckId id : { DeckId::main, DeckId::eq, DeckId::playlist, DeckId::cover })
        if (dockLayout_.isDeckVisible (id) && ! dockLayout_.isDeckShaded (id))
            return false;
    return true;
}

void WinampModule::toggleAllDecksShadeWithUndo()
{
    const bool targetShaded = ! areAllVisibleDecksShaded();
    const auto oldMainTopLeft = dockLayout_.getDeckBounds (DeckId::main).getTopLeft();

    beginUndoGesture();
    bool anyChanged = false;
    for (DeckId id : { DeckId::main, DeckId::eq, DeckId::playlist, DeckId::cover })
    {
        if (dockLayout_.isDeckVisible (id) && dockLayout_.isDeckShaded (id) != targetShaded)
        {
            const auto c = dockLayout_.setDeckShaded (id, targetShaded);
            anyChanged = anyChanged || c.changed;
        }
    }

    if (anyChanged)
    {
        const auto newMainTopLeft = dockLayout_.getDeckBounds (DeckId::main).getTopLeft();
        LayoutChange combined;
        combined.changed               = true;
        combined.unionSize             = dockLayout_.getUnionSize();
        combined.originDelta           = oldMainTopLeft - newMainTopLeft;
        combined.cumulativeOriginDelta = combined.originDelta;

        syncBoundsToDockLayout (combined, false);
        setMarqueeStatus (targetShaded ? "SHADE ALL: ON" : "SHADE ALL: OFF", 1.5);
        commitInlineLayoutChange (targetShaded ? "Shade All Winamp Windows" : "Expand All Winamp Windows");
    }
}

bool WinampModule::isUsingBuiltInSkin() const noexcept
{
    return ! isUsingWmpFreeformSkin()
        && activeSkinPath_.isEmpty()
        && (skin_ == nullptr || skin_->sourceId == "builtin");
}

bool WinampModule::isDeckUsingBuiltInVector (DeckId deck) const noexcept
{
    if (isUsingBuiltInSkin() || skin_ == nullptr)
        return true;

    switch (deck)
    {
        case DeckId::main:     return ! skin_->hasCustomMain;
        case DeckId::eq:       return ! skin_->hasCustomEq;
        case DeckId::playlist: return ! skin_->hasCustomPlaylist;
        case DeckId::cover:    return true; // Cover deck uses vector renderer with .wsz auto-tinting
        default:               return true;
    }
}

juce::Point<int> WinampModule::computeClusterPixelSize() const noexcept
{
    if (isUsingWmpFreeformSkin())
    {
        const auto u  = wmpRuntime_->getLogicalSize();
        const float s = getRenderScale();
        return {
            juce::jmax (64, (int) std::lround ((double) u.x * (double) s)),
            juce::jmax (32, (int) std::lround ((double) u.y * (double) s))
        };
    }

    const auto u  = dockLayout_.getUnionSize();
    const float s = getRenderScale();
    return {
        juce::jmax (1, (int) std::lround ((double) u.x * (double) s)),
        juce::jmax (1, (int) std::lround ((double) u.y * (double) s))
    };
}

void WinampModule::syncBackdropMode()
{
    // Always non-opaque so empty L-shape cutouts remain transparent across all backdrop modes
    if (isOpaque())
        setOpaque (false);
}

void WinampModule::updateTimerCadence()
{
    const bool playing = (engine_.getPlayState() == y2k::winamp::PlayState::playing);
    const auto rs      = engine_.getRadioStatus();
    const bool radioActive = (rs == y2k::winamp::RadioStreamStatus::connecting
                              || rs == y2k::winamp::RadioStreamStatus::buffering
                              || rs == y2k::winamp::RadioStreamStatus::playing);
    bool barsMoving = false;
    for (float v : visBars_)
        if (v > 0.004f) { barsMoving = true; break; }
    if (! barsMoving)
        for (float v : visPeaks_)
            if (v > 0.004f) { barsMoving = true; break; }

    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const bool hasTransient = (now < transientMarqueeUntilSec_);
    const bool hasToast     = isStatusToastActive (now);
    const bool followSys    = isActivelyFollowingSystemMedia();
    bool sysPlaying         = false;
    if (followSys)
    {
        const auto& snap = getCachedSystemMediaSnapshot();
        sysPlaying = snap.active && snap.playing;
    }
    const bool coverVisible = dockLayout_.isDeckVisible (DeckId::cover) && ! dockLayout_.isDeckShaded (DeckId::cover);
    const bool coverVinylSpinning = coverVisible
                                 && coverArtMode_ == y2k::winamp::CoverArtMode::spinningVinyl
                                 && (playing || radioActive || sysPlaying);

    if (isUsingWmpFreeformSkin())
    {
        const bool wmpBusy = playing || radioActive || barsMoving || hasTransient || hasToast
                          || wmpRuntime_->hasActiveAnimations();
        const int targetHz = wmpBusy ? 30 : 4;
        const int targetMs = 1000 / targetHz;
        if (! isTimerRunning() || std::abs (getTimerInterval() - targetMs) > 4)
            startTimerHz (targetHz);
        return;
    }

    if (playing || radioActive || barsMoving || hasTransient || hasToast)
    {
        if (! isTimerRunning() || getTimerInterval() > 40)
            startTimerHz (30);
    }
    else if (coverVinylSpinning)
    {
        // P03 20Hz repaint gate for Spinning Vinyl while system media plays
        if (! isTimerRunning() || std::abs (getTimerInterval() - 50) > 10)
            startTimerHz (20);
    }
    else if (followSys)
    {
        // P03 1Hz low-power poll while following system media (Pixel Cover or paused SMTC)
        if (! isTimerRunning() || std::abs (getTimerInterval() - 1000) > 150)
            startTimerHz (1);
    }
    else
    {
        if (isTimerRunning())
            stopTimer();
    }
}

void WinampModule::setRadioBufferSeconds (float seconds, bool notifyUser)
{
    engine_.setRadioBufferSeconds (seconds);
    const float clamped = engine_.getRadioBufferSeconds();
    if (notifyUser)
    {
        setMarqueeStatus ("RADIO CACHE: " + juce::String ((int) std::lround (clamped)) + "S", 2.0);
        notifyUserStateChanged();
    }
    repaint();
}

void WinampModule::setRadioTelemetryOverrideForTest (const y2k::winamp::RadioStreamMetadata& meta)
{
    hasRadioTelemetryOverride_ = true;
    radioTelemetryOverride_    = meta;
    repaint();
}

void WinampModule::beginUndoGesture()
{
    if (onWillChangeParamByUser)
        onWillChangeParamByUser (*this);
}

void WinampModule::commitInlineLayoutChange (const juce::String& actionLabel,
                                             const juce::String& coalesceKey)
{
    scheduleStickyProfileSave();
    setLastChangedParamActionLabel (actionLabel);
    setLastChangedParamCoalesceKey (coalesceKey);
    setLastChangedParamFocusHint ("inline");
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
    setLastChangedParamFocusHint ({});
    setLastChangedParamCoalesceKey ({});
    setLastChangedParamActionLabel ({});
    if (coalesceKey.isEmpty() && onParamGestureEnded)
        onParamGestureEnded (*this);
}

void WinampModule::notifyUserStateChanged()
{
    scheduleStickyProfileSave();
    setLastChangedParamFocusHint ("inline");
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
    setLastChangedParamFocusHint ({});
}

void WinampModule::setMarqueeStatus (const juce::String& text, double holdSec)
{
    transientMarquee_ = text;
    transientMarqueeUntilSec_ = juce::Time::getMillisecondCounterHiRes() * 0.001 + holdSec;
    updateTimerCadence();
    repaintFrameContent();
}

bool WinampModule::showEqUnavailableForSystemAudioNotice()
{
    if (! isActivelyFollowingSystemMedia())
        return false;
    setMarqueeStatus (y2k::tr ("EQ N/A FOR SYSTEM AUDIO (LOCAL/RADIO ONLY)"), 2.8);
    return true;
}

juce::Point<int> WinampModule::getDeckLocalPointForTest (y2k::winamp::DeckId deck, float localX, float localY) const
{
    const auto r = dockLayout_.getDeckBounds (deck);
    const float sc = getRenderScale();
    return { juce::roundToInt (((float) r.getX() + localX) * sc),
             juce::roundToInt (((float) r.getY() + localY) * sc) };
}

juce::Colour WinampModule::sampleEqGraphSplineColor (const juce::Image& eqmainBmp,
                                                     const std::array<juce::Colour, 24>& visColors,
                                                     int row0to18,
                                                     bool eqEnabled) noexcept
{
    if (! eqEnabled)
        return visColors[1].brighter (0.4f);

    const int row = juce::jlimit (0, 18, row0to18);
    if (eqmainBmp.isValid() && eqmainBmp.getWidth() >= 116 && eqmainBmp.getHeight() >= 313)
    {
        struct SplineLutSlot
        {
            const void* key = nullptr;
            uint32_t    visSig = 0;
            std::array<juce::Colour, 19> lut {};
        };
        thread_local SplineLutSlot slots[4] {};
        thread_local int nextSlot = 0;

        const void* key = eqmainBmp.getPixelData();
        const uint32_t visSig = visColors[2].getARGB() ^ (visColors[17].getARGB() * 2654435761u);
        for (const auto& s : slots)
            if (s.key == key && s.visSig == visSig)
                return s.lut[(size_t) row];

        auto& dst = slots[nextSlot++ & 3];
        dst.key    = key;
        dst.visSig = visSig;

        const auto bg = eqmainBmp.getPixelAt (56, 303);
        bool anyContrast = false;
        for (int r = 0; r < 19; ++r)
        {
            const auto c = eqmainBmp.getPixelAt (115, 294 + r);
            if (c.getAlpha() > 128 && rgbL1Distance (c, bg) >= 15)
            {
                anyContrast = true;
                break;
            }
        }
        for (int r = 0; r < 19; ++r)
        {
            if (anyContrast)
            {
                const auto px = eqmainBmp.getPixelAt (115, 294 + r);
                if (px.getAlpha() > 128)
                {
                    dst.lut[(size_t) r] = px;
                    continue;
                }
            }
            const int ci = juce::jlimit (2, 17, 2 + (r * 15) / 18);
            dst.lut[(size_t) r] = visColors[(size_t) ci];
        }
        return dst.lut[(size_t) row];
    }

    const int ci = juce::jlimit (2, 17, 2 + (row * 15) / 18);
    return visColors[(size_t) ci];
}

juce::Rectangle<int> WinampModule::computeStatusToastBounds (juce::Rectangle<int> hostBounds,
                                                             int desiredTextWidthPx,
                                                             float renderScale) noexcept
{
    if (hostBounds.isEmpty())
        return {};

    const float sc     = juce::jlimit (kMinRenderScale, kMaxRenderScale, renderScale);
    const int   margin = juce::jmax (4, (int) std::lround (8.0f * sc));
    const int   badgeW = juce::jmax (14, (int) std::lround (16.0f * sc));
    const int   padX   = juce::jmax (8, (int) std::lround (10.0f * sc));
    const int   prefH  = juce::jmax (22, (int) std::lround (24.0f * sc));
    const int   h      = juce::jmin (juce::jmax (14, hostBounds.getHeight() - 4), prefH);
    const int   maxW   = juce::jmax (40, hostBounds.getWidth() - margin * 2);
    const int   minW   = juce::jmin (maxW, juce::jmax (96, (int) std::lround (120.0f * sc)));
    const int   w      = juce::jlimit (minW, maxW, badgeW + padX * 2 + juce::jmax (0, desiredTextWidthPx) + 6);
    const int   x      = hostBounds.getCentreX() - w / 2;

    int y = hostBounds.getY() + margin;
    if (hostBounds.getHeight() < h + margin * 2)
    {
        y = hostBounds.getCentreY() - h / 2;
    }
    else
    {
        const int maxTopOffset = juce::jmax (margin, (int) std::lround (14.0f * sc));
        y = hostBounds.getY() + juce::jlimit (margin, maxTopOffset, hostBounds.getHeight() / 8);
    }

    return juce::Rectangle<int> (x, y, w, h).getIntersection (hostBounds);
}

void WinampModule::handleExternalUrlBlocked (const juce::String& url)
{
    lastBlockedUrl_ = url.trim();
    ++blockedUrlToastCount_;
    setMarqueeStatus ("EXTERNAL LINK BLOCKED", kDefaultStatusToastDurationSec);
    showStatusToast (y2k::tr ("External website launch blocked"), kDefaultStatusToastDurationSec);
}

void WinampModule::triggerExternalUrlBlockedForTest (const juce::String& url)
{
    handleExternalUrlBlocked (url);
}

void WinampModule::showStatusToast (const juce::String& text, double durationSec)
{
    if (text.isEmpty() || durationSec <= 0.0)
    {
        dismissStatusToast();
        return;
    }

    statusToastText_        = text;
    statusToastStartSec_    = juce::Time::getMillisecondCounterHiRes() * 0.001;
    statusToastDurationSec_ = durationSec;
    updateTimerCadence();
    repaint();
}

void WinampModule::dismissStatusToast()
{
    if (statusToastText_.isEmpty() && statusToastStartSec_ <= 0.0)
        return;

    statusToastText_.clear();
    statusToastStartSec_ = 0.0;
    updateTimerCadence();
    repaint();
}

bool WinampModule::isStatusToastActive (double nowSec) const noexcept
{
    return statusToastText_.isNotEmpty()
        && statusToastStartSec_ > 0.0
        && computeStatusToastAlpha (nowSec - statusToastStartSec_, statusToastDurationSec_) > 0.001f;
}

bool WinampModule::isStatusToastActiveNow() const noexcept
{
    return isStatusToastActive (juce::Time::getMillisecondCounterHiRes() * 0.001);
}

bool WinampModule::isStatusToastVisibleForTest() const noexcept
{
    return isStatusToastActiveNow();
}

juce::String WinampModule::getStatusToastTextForTest() const
{
    return isStatusToastActiveNow() ? statusToastText_ : juce::String();
}

juce::Rectangle<int> WinampModule::computeCurrentStatusToastBounds (juce::Rectangle<int> hostBounds) const
{
    if (hostBounds.isEmpty() || statusToastText_.isEmpty())
        return {};

    const float sc   = getRenderScale();
    const auto  font = y2k::winamp::WinampVectorRenderer::makeUiTextFont (10.5f, sc, true);
    const int   tw   = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, statusToastText_));
    return computeStatusToastBounds (hostBounds, tw, sc);
}

juce::Rectangle<int> WinampModule::getStatusToastBoundsForTest() const
{
    if (! isStatusToastActiveNow())
        return {};
    return computeCurrentStatusToastBounds (getLocalBounds());
}

void WinampModule::paintStatusToast (juce::Graphics& g, juce::Rectangle<int> contentBounds) const
{
    if (contentBounds.isEmpty() || statusToastText_.isEmpty() || statusToastStartSec_ <= 0.0)
        return;

    const double now   = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float  alpha = computeStatusToastAlpha (now - statusToastStartSec_, statusToastDurationSec_);
    if (alpha <= 0.001f)
        return;

    const auto r = computeCurrentStatusToastBounds (contentBounds);
    if (r.isEmpty())
        return;

    const float sc     = juce::jlimit (kMinRenderScale, kMaxRenderScale, getRenderScale());
    const int   badgeW = juce::jmin (r.getWidth() / 4, juce::jmax (14, (int) std::lround (16.0f * sc)));

    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (contentBounds);

    // Hard 2px Y2K offset drop shadow (no blur, no gradients, no rounded corners)
    const auto shadowRect = r.translated (2, 2).getIntersection (contentBounds);
    if (! shadowRect.isEmpty())
    {
        g.setColour (juce::Colour (0xD8000000).withMultipliedAlpha (alpha));
        g.fillRect (shadowRect);
    }

    // High-contrast dark retro plaque so toast stays razor-sharp over both light and dark skins
    g.setColour (juce::Colour (0xF212101B).withMultipliedAlpha (alpha));
    g.fillRect (r);

    // Left accent warning block with pixel-crisp '!' glyph
    const auto inner = r.reduced (2);
    if (! inner.isEmpty())
    {
        const juce::Rectangle<int> badgeRect (inner.getX(), inner.getY(),
                                              juce::jmin (badgeW, inner.getWidth()),
                                              inner.getHeight());
        g.setColour (PinkXP::sel.withMultipliedAlpha (alpha));
        g.fillRect (badgeRect);

        const int cx = badgeRect.getCentreX();
        const int cy = badgeRect.getCentreY();
        const int strokeW = juce::jmax (2, (int) std::lround (2.0f * sc));
        const int stemH   = juce::jmax (5, badgeRect.getHeight() / 2 - 2);
        const int dotH    = juce::jmax (2, strokeW);
        const int totalH  = stemH + 2 + dotH;
        const int topY    = cy - totalH / 2;

        g.setColour (PinkXP::selInk.withMultipliedAlpha (alpha));
        g.fillRect (cx - strokeW / 2, topY, strokeW, stemH);
        g.fillRect (cx - strokeW / 2, topY + stemH + 2, strokeW, dotH);

        const auto textArea = inner.withTrimmedLeft (badgeRect.getWidth() + juce::jmax (6, (int) std::lround (7.0f * sc)))
                                   .withTrimmedRight (juce::jmax (4, (int) std::lround (6.0f * sc)));
        if (! textArea.isEmpty())
        {
            g.setColour (juce::Colours::white.withMultipliedAlpha (alpha));
            g.setFont (y2k::winamp::WinampVectorRenderer::makeUiTextFont (10.5f, sc, true));
            g.drawFittedText (statusToastText_, textArea, juce::Justification::centredLeft, 1, 0.72f);
        }
    }

    // Hard 2px accent frame
    g.setColour (PinkXP::sel.withMultipliedAlpha (alpha));
    g.drawRect (r, 2);
}

// ============================================================================
// Floating Sub-Deck Drag Proxy & Atomic Commit Cover
//   Keeps FloatingModuleWindow 100% frozen (zero SetWindowPos / zero async
//   OpenGL resize tearing) while dragging EQ / Playlist across magnetic snap
//   boundaries, then hands off the final committed layout behind an atomic
//   layered cover so stationary decks never jitter by even a single pixel.
// ============================================================================
class WinampModule::SubDeckDragOverlay final : public juce::Component
{
public:
    static constexpr int kSeamPadPx = 2;

    SubDeckDragOverlay (WinampModule& owner,
                        DeckId singleDeck,
                        bool fullCluster,
                        juce::Rectangle<int> screenBounds)
        : owner_ (owner),
          singleDeck_ (singleDeck),
          fullCluster_ (fullCluster)
    {
        setOpaque (false);
        setInterceptsMouseClicks (false, false);
        setWantsKeyboardFocus (false);
        setAlwaysOnTop (true);
        setBounds (screenBounds);

        const int peerFlags = juce::ComponentPeer::windowIsTemporary
                            | juce::ComponentPeer::windowIgnoresMouseClicks
                            | juce::ComponentPeer::windowIgnoresKeyPresses
                            | juce::ComponentPeer::windowIsSemiTransparent;
        addToDesktop (peerFlags);

       #if JUCE_WINDOWS
        // Software renderer uses atomic UpdateLayeredWindow (pos + size + ARGB bitmap in 1 syscall)
        // and avoids JUCE 8 D2D/OpenGL teardown hazards on transient overlay windows.
        if (auto* peer = getPeer())
            if (peer->getAvailableRenderingEngines().size() > 1)
                peer->setCurrentRenderingEngine (0);
       #elif JUCE_MAC
        y2k::maclifecycle::elevateWindowAboveFloating (getWindowHandle());
       #endif

        setVisible (true);
        toFront (false);
        repaint();
        if (auto* peer = getPeer())
            peer->performAnyPendingRepaintsNow();
    }

    ~SubDeckDragOverlay() override
    {
        setVisible (false);
        removeFromDesktop();
    }

    void paint (juce::Graphics& g) override
    {
        if (fullCluster_)
            owner_.paintFullClusterForOverlay (g);
        else
            owner_.paintSingleDeckAndSeamsForOverlay (g, singleDeck_, kSeamPadPx);
    }

private:
    WinampModule& owner_;
    DeckId        singleDeck_  = DeckId::none;
    bool          fullCluster_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SubDeckDragOverlay)
};

juce::Point<int> WinampModule::computeAnchoredHostTopLeftForTest (juce::Point<int> fixedMainScreenPx) const noexcept
{
    const float sc = getRenderScale();
    const auto curMain = dockLayout_.getDeckBounds (DeckId::main).getPosition();
    const juce::Point<int> curMainPx {
        (int) std::lround ((double) curMain.x * (double) sc),
        (int) std::lround ((double) curMain.y * (double) sc)
    };
    return fixedMainScreenPx - curMainPx;
}

void WinampModule::uncloakHostAndDismissOverlay()
{
    ++overlayDismissGen_;
    subDeckProxyActive_ = false;
    subDeckProxyDeck_   = DeckId::none;

    if (auto* host = cloakedHostTop_.getComponent())
    {
        setWinampHostDwmCloak (host, false);
        cloakedHostTop_ = nullptr;
    }
    subDeckOverlay_.reset();
}

void WinampModule::beginFloatingSubDeckDragProxy (DeckId deck)
{
    if (deck == DeckId::none || deck == DeckId::main || ! dockLayout_.isDeckVisible (deck))
        return;

    uncloakHostAndDismissOverlay();

    const float sc = getRenderScale();
    const auto curMain = dockLayout_.getDeckBounds (DeckId::main);
    const auto curDrag = dockLayout_.getDeckBounds (deck);
    const auto relLog  = curDrag.getPosition() - curMain.getPosition();
    const auto deckSz  = y2k::winamp::WinampDockLayout::toScaledPixelRect (
        { 0, 0, curDrag.getWidth(), curDrag.getHeight() }, sc);
    const juce::Point<int> dragScreenTopLeft {
        sessionFixedMainScreenPx_.x + (int) std::lround ((double) relLog.x * (double) sc),
        sessionFixedMainScreenPx_.y + (int) std::lround ((double) relLog.y * (double) sc)
    };

    const int pad = SubDeckDragOverlay::kSeamPadPx;
    const juce::Rectangle<int> overlayBounds (
        dragScreenTopLeft.x - pad,
        dragScreenTopLeft.y - pad,
        deckSz.getWidth()  + pad * 2,
        deckSz.getHeight() + pad * 2);

    subDeckProxyDeck_ = deck;
    subDeckOverlay_   = std::make_unique<SubDeckDragOverlay> (*this, deck, false, overlayBounds);
    subDeckProxyActive_ = true;
    repaint();
}

void WinampModule::updateFloatingSubDeckDragProxyPosition()
{
    if (! subDeckProxyActive_ || subDeckOverlay_ == nullptr)
        return;
    if (subDeckProxyDeck_ == DeckId::none || ! dockLayout_.isDeckVisible (subDeckProxyDeck_))
        return;

    const float sc     = getRenderScale();
    const auto curMain = dockLayout_.getDeckBounds (DeckId::main);
    const auto curDrag = dockLayout_.getDeckBounds (subDeckProxyDeck_);
    const auto relLog  = curDrag.getPosition() - curMain.getPosition();
    const int pad      = SubDeckDragOverlay::kSeamPadPx;

    const juce::Point<int> nextTopLeft {
        sessionFixedMainScreenPx_.x + (int) std::lround ((double) relLog.x * (double) sc) - pad,
        sessionFixedMainScreenPx_.y + (int) std::lround ((double) relLog.y * (double) sc) - pad
    };

    if (subDeckOverlay_->getPosition() != nextTopLeft)
        subDeckOverlay_->setTopLeftPosition (nextTopLeft);
    subDeckOverlay_->repaint();
}

void WinampModule::finishFloatingSubDeckDragProxy()
{
    auto* top = getTopLevelComponent();
    if (top == nullptr)
    {
        uncloakHostAndDismissOverlay();
        return;
    }

    const auto newSize = computeClusterPixelSize();
    auto finalTopLeft  = computeAnchoredHostTopLeftForTest (sessionFixedMainScreenPx_);

    const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds (true);
    if (! total.isEmpty())
    {
        const int minVisible = 40;
        finalTopLeft.x = juce::jlimit (total.getX() - newSize.x + minVisible,
                                       total.getRight() - minVisible, finalTopLeft.x);
        finalTopLeft.y = juce::jlimit (total.getY(),
                                       juce::jmax (total.getY(), total.getBottom() - minVisible), finalTopLeft.y);
    }

    const juce::Rectangle<int> finalWinBounds (finalTopLeft.x, finalTopLeft.y, newSize.x, newSize.y);
    const auto oldWinBounds     = top->getBounds();
    const bool hostTopLeftMoved = (finalWinBounds.getTopLeft() != oldWinBounds.getTopLeft());
    const int  gen              = ++overlayDismissGen_;

    // Flip proxy flag OFF first so commit overlay & host paint the complete cluster cleanly.
    subDeckProxyActive_ = false;
    subDeckProxyDeck_   = DeckId::none;

    if (hostTopLeftMoved)
    {
        // Present an exact full-cluster atomic layered cover at finalWinBounds BEFORE
        // cloaking and moving FloatingModuleWindow so the async GL resize swap is 100% hidden.
        auto commitCover = std::make_unique<SubDeckDragOverlay> (*this, DeckId::none, true, finalWinBounds);
        subDeckOverlay_  = std::move (commitCover);

        if (setWinampHostDwmCloak (top, true))
            cloakedHostTop_ = top;

        top->setBounds (finalWinBounds);
        repaint();

        juce::Component::SafePointer<WinampModule> safe (this);
        juce::Timer::callAfterDelay (60, [safe, gen]
        {
            auto* self = safe.getComponent();
            if (self == nullptr || self->overlayDismissGen_ != gen)
                return;

            if (auto* host = self->cloakedHostTop_.getComponent())
            {
                setWinampHostDwmCloak (host, false);
                self->cloakedHostTop_ = nullptr;
            }

            // Wait 1 extra compositor tick after uncloak so the uncloaked GL frame is on screen
            // before removing the layered cover (guarantees zero 1-frame empty flash).
            juce::Timer::callAfterDelay (16, [safe, gen]
            {
                if (auto* s2 = safe.getComponent())
                    if (s2->overlayDismissGen_ == gen)
                        s2->subDeckOverlay_.reset();
            });
        });
    }
    else
    {
        // Top-left stayed fixed (e.g. docked on right/bottom or flush back under EQ):
        // keep single-deck proxy visible briefly while GL paints the deck back into FloatingModuleWindow.
        if (finalWinBounds != oldWinBounds)
            top->setBounds (finalWinBounds);
        else if (getWidth() != newSize.x || getHeight() != newSize.y)
            setSize (newSize.x, newSize.y);
        repaint();

        juce::Component::SafePointer<WinampModule> safe (this);
        juce::Timer::callAfterDelay (55, [safe, gen]
        {
            if (auto* self = safe.getComponent())
                if (self->overlayDismissGen_ == gen)
                    self->subDeckOverlay_.reset();
        });
    }
}

void WinampModule::paintSingleDeckAndSeamsForOverlay (juce::Graphics& g, DeckId deck, int padPx)
{
    if (deck == DeckId::none || ! dockLayout_.isDeckVisible (deck))
        return;

    const float sc = getRenderScale();
    const auto& ds = dockLayout_.getDeck (deck);
    const auto deckPx = y2k::winamp::WinampDockLayout::toScaledPixelRect (
        { 0, 0, ds.rect.getWidth(), ds.rect.getHeight() }, sc);
    const juce::Rectangle<int> dstPx (padPx, padPx, deckPx.getWidth(), deckPx.getHeight());

    if (isDeckUsingBuiltInVector (deck))
    {
        const auto renderState = buildRenderState();
        const float ox = (float) padPx;
        const float oy = (float) padPx;

        if (deck == DeckId::main)
        {
            y2k::winamp::WinampVectorRenderer::paintMainDeck (g, renderState, ox, oy, ds.shaded);
            if (!ds.shaded && isThemeExclusive()) paintExclusiveVis (g, ox, oy, sc);
        }
        else if (deck == DeckId::eq)
        {
            y2k::winamp::WinampVectorRenderer::paintEqDeck (g, renderState, ox, oy, ds.shaded);
        }
        else if (deck == DeckId::playlist)
        {
            int clampedScroll = plScrollRow_;
            y2k::winamp::WinampVectorRenderer::paintPlaylistDeck (
                g, renderState, ox, oy,
                ds.rect.getWidth(),
                ds.shaded ? dockLayout_.getPlaylistNormalHeight() : ds.rect.getHeight(),
                ds.shaded,
                &clampedScroll);
            plScrollRow_ = clampedScroll;
        }
        else if (deck == DeckId::cover)
        {
            y2k::winamp::WinampVectorRenderer::paintCoverDeck (g, renderState, ox, oy, ds.shaded);
        }
    }
    else if (skin_ != nullptr)
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (dstPx);
        const float sx = (float) dstPx.getWidth()  / (float) juce::jmax (1, ds.rect.getWidth());
        const float sy = (float) dstPx.getHeight() / (float) juce::jmax (1, ds.rect.getHeight());
        g.addTransform (juce::AffineTransform::scale (sx, sy)
                            .translated ((float) dstPx.getX(), (float) dstPx.getY()));
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);

        if (deck == DeckId::main)
            paintWszMainDeck (g, ds.shaded);
        else if (deck == DeckId::eq)
            paintWszEqDeck (g, ds.shaded);
        else if (deck == DeckId::playlist)
            paintWszPlaylistDeck (g, ds.rect.getWidth(), ds.rect.getHeight(), ds.shaded);
    }

    // Crisp magnetic contact seam highlight along shared edges with stationary decks
    const auto dragLog = ds.rect;
    const auto accent  = PinkXP::sel;
    const auto core    = PinkXP::selInk;

    for (DeckId otherId : { DeckId::main, DeckId::eq, DeckId::playlist, DeckId::cover })
    {
        if (otherId == deck || ! dockLayout_.isDeckVisible (otherId))
            continue;
        const auto otherLog = dockLayout_.getDeckBounds (otherId);
        if (! y2k::winamp::WinampDockLayout::rectsShareEdge (dragLog, otherLog))
            continue;

        const auto otherPx = y2k::winamp::WinampDockLayout::toScaledPixelRect (
            { otherLog.getX() - dragLog.getX(), otherLog.getY() - dragLog.getY(),
              otherLog.getWidth(), otherLog.getHeight() },
            sc, { (float) padPx, (float) padPx });

        if (dragLog.getRight() == otherLog.getX() || dragLog.getX() == otherLog.getRight())
        {
            const int x  = (dragLog.getRight() == otherLog.getX()) ? dstPx.getRight() : dstPx.getX();
            const int y0 = juce::jmax (dstPx.getY(), otherPx.getY());
            const int y1 = juce::jmin (dstPx.getBottom(), otherPx.getBottom());
            if (y1 > y0)
            {
                g.setColour (accent);
                g.fillRect (x - 1, y0, 3, y1 - y0);
                g.setColour (core.withAlpha (0.85f));
                g.fillRect (x, y0 + 1, 1, juce::jmax (1, y1 - y0 - 2));
            }
        }
        else if (dragLog.getBottom() == otherLog.getY() || dragLog.getY() == otherLog.getBottom())
        {
            const int y  = (dragLog.getBottom() == otherLog.getY()) ? dstPx.getBottom() : dstPx.getY();
            const int x0 = juce::jmax (dstPx.getX(), otherPx.getX());
            const int x1 = juce::jmin (dstPx.getRight(), otherPx.getRight());
            if (x1 > x0)
            {
                g.setColour (accent);
                g.fillRect (x0, y - 1, x1 - x0, 3);
                g.setColour (core.withAlpha (0.85f));
                g.fillRect (x0 + 1, y, juce::jmax (1, x1 - x0 - 2), 1);
            }
        }
    }
}

void WinampModule::paintFullClusterForOverlay (juce::Graphics& g)
{
    const auto sz = computeClusterPixelSize();
    paintContent (g, { 0, 0, sz.x, sz.y });
}

// ============================================================================
// Tight Cluster Bounds Synchronization (Workspace + Floating Window)
// ============================================================================
void WinampModule::syncBoundsToDockLayout (const LayoutChange& change, bool useSessionAnchor)
{
    const float sc      = getRenderScale();
    const auto  newSize = computeClusterPixelSize();
    const auto  deltaLogical = useSessionAnchor ? change.cumulativeOriginDelta : change.originDelta;
    const juce::Point<int> deltaPx {
        (int) std::lround ((double) deltaLogical.x * (double) sc),
        (int) std::lround ((double) deltaLogical.y * (double) sc)
    };

    if (isFloating())
    {
        if (auto* top = getTopLevelComponent())
        {
            const auto oldWin = top->getBounds();
            auto newTopLeft = useSessionAnchor
                                  ? computeAnchoredHostTopLeftForTest (sessionFixedMainScreenPx_)
                                  : (oldWin.getTopLeft() + deltaPx);

            // Keep at least part of the cluster reachable on desktop displays
            const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds (true);
            if (! total.isEmpty())
            {
                const int minVisible = 40;
                newTopLeft.x = juce::jlimit (total.getX() - newSize.x + minVisible,
                                             total.getRight() - minVisible, newTopLeft.x);
                newTopLeft.y = juce::jlimit (total.getY(),
                                             juce::jmax (total.getY(), total.getBottom() - minVisible), newTopLeft.y);
            }

            const juce::Rectangle<int> nextWin (newTopLeft.x, newTopLeft.y, newSize.x, newSize.y);
            if (nextWin != oldWin)
                top->setBounds (nextWin);
            else if (getWidth() != newSize.x || getHeight() != newSize.y)
                setSize (newSize.x, newSize.y);
        }
        else
        {
            setSize (newSize.x, newSize.y);
        }
        repaint();
        return;
    }

    const auto oldBounds = getBounds();
    auto* parent = getParentComponent();
    if (parent == nullptr)
    {
        const auto nextPos = (useSessionAnchor ? sessionStartHostTopLeft_ : oldBounds.getTopLeft()) + deltaPx;
        setBounds (nextPos.x, nextPos.y, newSize.x, newSize.y);
        repaint();
        return;
    }

    juce::Rectangle<int> canvas = parent->getLocalBounds();
    if (auto* ws = dynamic_cast<ModuleWorkspace*> (parent))
        canvas = ws->getCanvasArea();

    auto newTopLeft = useSessionAnchor
                          ? computeAnchoredHostTopLeftForTest (sessionFixedMainScreenPx_)
                          : (oldBounds.getTopLeft() + deltaPx);
    if (! canvas.isEmpty())
    {
        const int maxX = juce::jmax (canvas.getX(), canvas.getRight()  - newSize.x);
        const int maxY = juce::jmax (canvas.getY(), canvas.getBottom() - newSize.y);
        newTopLeft.x = juce::jlimit (canvas.getX(), maxX, newTopLeft.x);
        newTopLeft.y = juce::jlimit (canvas.getY(), maxY, newTopLeft.y);
    }

    const juce::Rectangle<int> nextBounds (newTopLeft.x, newTopLeft.y, newSize.x, newSize.y);
    if (nextBounds != oldBounds)
    {
        setBounds (nextBounds);
        // Critical non-opaque anti-ghost-trail repaint across union of old and new bounds
        parent->repaint (oldBounds.getUnion (nextBounds));
    }
    repaint();
}

void WinampModule::syncBoundsToCurrentLayout (bool anchorMain)
{
    const auto oldMainTopLeft = dockLayout_.getDeckBounds (DeckId::main).getTopLeft();
    const auto change = dockLayout_.computeUnionBounds();
    if (! anchorMain)
    {
        LayoutChange sizeOnly = change;
        sizeOnly.originDelta = { 0, 0 };
        sizeOnly.cumulativeOriginDelta = { 0, 0 };
        syncBoundsToDockLayout (sizeOnly, false);
        return;
    }
    juce::ignoreUnused (oldMainTopLeft);
    syncBoundsToDockLayout (change, false);
}

void WinampModule::applyRenderScale (float nextScale,
                                     bool recordUndo,
                                     bool coalesceUndo,
                                     const juce::Point<int>* zoomAnchorLocalPx,
                                     bool keepFloatingOriginFixed)
{
    const float newScale = quantizeRenderScale (nextScale);
    if (std::abs (renderScale_ - newScale) < 1.0e-4f)
        return;

    uncloakHostAndDismissOverlay();
    if (recordUndo)
        beginUndoGesture();

    const float oldScale = renderScale_;
    const auto  mainLogicalPos = isUsingWmpFreeformSkin()
                                     ? juce::Point<int> { 0, 0 }
                                     : dockLayout_.getDeckBounds (DeckId::main).getTopLeft();

    renderScale_ = newScale;
    const auto newSize = computeClusterPixelSize();

    // On Windows DWM + async OpenGL FloatingModuleWindow, changing HWND (x, y) and (w, h)
    // simultaneously produces a 1-frame origin-vs-GL-surface bounce ("jitter"). Keep floating
    // top-left origin fixed during interactive wheel & slider scaling for silky-smooth frames.
    juce::Point<int> anchorShiftPx { 0, 0 };
    if (! (keepFloatingOriginFixed && isFloating()))
    {
        anchorShiftPx = {
            (int) std::lround ((double) mainLogicalPos.x * (double) (oldScale - newScale)),
            (int) std::lround ((double) mainLogicalPos.y * (double) (oldScale - newScale))
        };
        if (zoomAnchorLocalPx != nullptr && oldScale > 0.01f)
        {
            const double ratio = (double) newScale / (double) oldScale;
            anchorShiftPx = {
                (int) std::lround ((double) zoomAnchorLocalPx->x * (1.0 - ratio)),
                (int) std::lround ((double) zoomAnchorLocalPx->y * (1.0 - ratio))
            };
        }
    }

    if (isFloating())
    {
        if (auto* top = getTopLevelComponent())
        {
            const auto oldWin = top->getBounds();
            int nx = oldWin.getX() + anchorShiftPx.x;
            int ny = oldWin.getY() + anchorShiftPx.y;

            if (anchorShiftPx.x != 0 || anchorShiftPx.y != 0)
            {
                const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds (true);
                if (! total.isEmpty())
                {
                    const int minVisible = 40;
                    nx = juce::jlimit (total.getX() - newSize.x + minVisible,
                                       total.getRight() - minVisible, nx);
                    const int minTop = juce::jmin (oldWin.getY(), total.getY());
                    ny = juce::jlimit (minTop,
                                       juce::jmax (minTop, total.getBottom() - minVisible), ny);
                }
            }

            top->setBounds ({ nx, ny, newSize.x, newSize.y });
        }
        else
        {
            setSize (newSize.x, newSize.y);
        }
    }
    else
    {
        const auto oldBounds = getBounds();
        int nx = oldBounds.getX() + anchorShiftPx.x;
        int ny = oldBounds.getY() + anchorShiftPx.y;
        if (auto* parent = getParentComponent())
        {
            juce::Rectangle<int> canvas = parent->getLocalBounds();
            if (auto* ws = dynamic_cast<ModuleWorkspace*> (parent))
                canvas = ws->getCanvasArea();
            if (! canvas.isEmpty())
            {
                nx = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - newSize.x), nx);
                ny = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - newSize.y), ny);
            }
            setBounds (nx, ny, newSize.x, newSize.y);
            parent->repaint (oldBounds.getUnion (getBounds()));
        }
        else
        {
            setBounds (nx, ny, newSize.x, newSize.y);
        }
    }

    const int pct = (int) std::lround (newScale * 100.0f);
    setMarqueeStatus ("SCALE: " + juce::String (pct) + "%", 1.8);
    repaint();

    if (recordUndo)
    {
        commitInlineLayoutChange ("Scale Winamp Player",
                                  coalesceUndo ? ("winamp:scale:" + getModuleId()) : juce::String());
    }
}

void WinampModule::cancelWheelScaleAnimation() noexcept
{
    wheelScaleAnimating_ = false;
    wheelTargetScale_    = renderScale_;
    wheelScaleRemainder_ = 0.0f;
    if (! wheelScaleGestureActive_)
        wheelScaleTimer_.stopTimer();
}

void WinampModule::flushWheelScaleGesture (bool commitUndo)
{
    if (! wheelScaleGestureActive_)
        return;

    wheelScaleGestureActive_ = false;
    wheelScaleAnimating_     = false;
    wheelTargetScale_        = renderScale_;
    wheelScaleTimer_.stopTimer();

    if (commitUndo && std::abs (renderScale_ - wheelScaleGestureStart_) > 1.0e-4f)
        commitInlineLayoutChange ("Scale Winamp Player");
    else if (onParamGestureEnded)
        onParamGestureEnded (*this);
}

void WinampModule::onWheelScaleTimerTick()
{
    if (wheelScaleAnimating_)
    {
        const float diff = wheelTargetScale_ - renderScale_;
        if (std::abs (diff) <= 0.012f)
        {
            wheelScaleAnimating_ = false;
            applyRenderScale (wheelTargetScale_, /*recordUndo=*/ false, /*coalesceUndo=*/ false,
                              nullptr, /*keepFloatingOriginFixed=*/ true);
        }
        else
        {
            float step = diff * 0.42f;
            if (std::abs (step) < 0.01f)
                step = (diff > 0.0f) ? 0.01f : -0.01f;
            const float next = quantizeRenderScale (renderScale_ + step);
            if (std::abs (next - renderScale_) < 1.0e-4f)
            {
                wheelScaleAnimating_ = false;
                applyRenderScale (wheelTargetScale_, /*recordUndo=*/ false, /*coalesceUndo=*/ false,
                                  nullptr, /*keepFloatingOriginFixed=*/ true);
            }
            else
            {
                applyRenderScale (next, /*recordUndo=*/ false, /*coalesceUndo=*/ false,
                                  nullptr, /*keepFloatingOriginFixed=*/ true);
            }
        }
    }

    if (! wheelScaleAnimating_)
    {
        if (wheelScaleGestureActive_)
        {
            const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
            if ((nowMs - wheelScaleLastMs_) >= 350u)
                flushWheelScaleGesture (true);
        }
        else
        {
            wheelScaleTimer_.stopTimer();
        }
    }
}

void WinampModule::stepRenderScaleByWheel (const juce::MouseWheelDetails& wheel,
                                           bool animateIfVisible)
{
    if (std::abs (wheel.deltaY) < 1.0e-5f)
        return;

    const juce::uint32 nowMs = juce::Time::getMillisecondCounter();
    if (! wheelScaleGestureActive_)
    {
        beginUndoGesture();
        wheelScaleGestureActive_ = true;
        wheelScaleGestureStart_  = renderScale_;
        wheelTargetScale_        = renderScale_;
    }

    const float baseScale = wheelScaleAnimating_ ? wheelTargetScale_ : renderScale_;
    float targetScale = baseScale;

    if (wheel.isSmooth)
    {
        if ((nowMs - wheelScaleLastMs_) > 400u)
            wheelScaleRemainder_ = 0.0f;
        wheelScaleRemainder_ += wheel.deltaY * 0.40f;
        const float quantizedDelta = std::trunc (wheelScaleRemainder_ * 100.0f) * 0.01f;
        if (std::abs (quantizedDelta) < 0.01f)
            return;
        wheelScaleRemainder_ -= quantizedDelta;
        targetScale = quantizeRenderScale (baseScale + quantizedDelta);
    }
    else
    {
        wheelScaleRemainder_ = 0.0f;
        if (wheel.deltaY > 0.0f)
            targetScale = quantizeRenderScale (std::floor (baseScale / kWheelScaleStep + 1.0e-4f) * kWheelScaleStep + kWheelScaleStep);
        else
            targetScale = quantizeRenderScale (std::ceil (baseScale / kWheelScaleStep - 1.0e-4f) * kWheelScaleStep - kWheelScaleStep);
    }

    wheelScaleLastMs_ = nowMs;
    wheelTargetScale_ = targetScale;

    // Live visible window: smoothly glide at 60Hz with fixed floating origin & zero per-tick disk I/O;
    // headless unit tests (!isShowing()): apply synchronously & flush immediately for determinism.
    if (animateIfVisible && isShowing())
    {
        wheelScaleAnimating_ = (std::abs (wheelTargetScale_ - renderScale_) >= 1.0e-4f);
        onWheelScaleTimerTick();
        if (wheelScaleAnimating_ || wheelScaleGestureActive_)
            wheelScaleTimer_.startTimer (16);
    }
    else
    {
        wheelScaleAnimating_ = false;
        applyRenderScale (wheelTargetScale_, /*recordUndo=*/ false, /*coalesceUndo=*/ false,
                          nullptr, /*keepFloatingOriginFixed=*/ true);
        flushWheelScaleGesture (true);
    }
}

void WinampModule::applyScalePreset (ScalePreset nextPreset, bool recordUndo)
{
    cancelWheelScaleAnimation();
    flushWheelScaleGesture (false);
    applyRenderScale (scaleForPresetIndex ((int) nextPreset), recordUndo, false, nullptr, false);
    wheelTargetScale_ = renderScale_;
}

void WinampModule::setDeckVisibleWithUndo (DeckId deck, bool visible)
{
    if (deck == DeckId::main || dockLayout_.isDeckVisible (deck) == visible)
        return;

    beginUndoGesture();
    compactSavedLayout_ = {};
    const auto change = dockLayout_.setDeckVisible (deck, visible);
    if (change.changed)
    {
        syncBoundsToDockLayout (change, false);
        commitInlineLayoutChange (deck == DeckId::eq ? "Toggle Equalizer Deck" : "Toggle Playlist Deck");
    }
}

void WinampModule::toggleDeckShadeWithUndo (DeckId deck)
{
    if (! dockLayout_.isDeckVisible (deck))
        return;

    beginUndoGesture();
    const auto change = dockLayout_.toggleDeckShaded (deck);
    if (change.changed)
    {
        syncBoundsToDockLayout (change, false);
        const bool nowShaded = dockLayout_.isDeckShaded (deck);
        if (deck == DeckId::main)
            setMarqueeStatus (nowShaded ? "SHADE MODE: ON" : "SHADE MODE: OFF", 1.5);
        commitInlineLayoutChange ("Toggle Winamp Shade");
    }
}

void WinampModule::toggleCompactCollapse()
{
    const bool eqVis = dockLayout_.isDeckVisible (DeckId::eq);
    const bool plVis = dockLayout_.isDeckVisible (DeckId::playlist);

    beginUndoGesture();
    LayoutChange finalChange;
    if (eqVis || plVis)
    {
        // Losslessly snapshot exact 3-deck magnetic layout (horizontal, L-shape, custom PL size, shade states)
        // before collapsing to Main-only so clicking [_] again restores pixel-for-pixel!
        compactSavedLayout_ = dockLayout_.saveToValueTree();
        prevShowEq_ = eqVis;
        prevShowPl_ = plVis;

        const auto oldMainTopLeft = dockLayout_.getDeckBounds (DeckId::main).getTopLeft();
        auto c1 = dockLayout_.setDeckVisible (DeckId::eq, false);
        auto c2 = dockLayout_.setDeckVisible (DeckId::playlist, false);
        const auto newMainTopLeft = dockLayout_.getDeckBounds (DeckId::main).getTopLeft();

        finalChange.changed     = c1.changed || c2.changed;
        finalChange.unionSize   = dockLayout_.getUnionSize();
        finalChange.originDelta = oldMainTopLeft - newMainTopLeft;
    }
    else
    {
        const auto oldMainTopLeft = dockLayout_.getDeckBounds (DeckId::main).getTopLeft();

        if (compactSavedLayout_.isValid())
        {
            const bool mainShadedNow = dockLayout_.isDeckShaded (DeckId::main);
            dockLayout_.restoreFromValueTree (compactSavedLayout_);
            if (dockLayout_.isDeckShaded (DeckId::main) != mainShadedNow)
                dockLayout_.setDeckShaded (DeckId::main, mainShadedNow);
            dockLayout_.repairInvariant();
            compactSavedLayout_ = {};

            const auto newMainTopLeft = dockLayout_.getDeckBounds (DeckId::main).getTopLeft();
            finalChange.changed     = true;
            finalChange.unionSize   = dockLayout_.getUnionSize();
            finalChange.originDelta = oldMainTopLeft - newMainTopLeft;
        }
        else
        {
            const bool restoreEq = prevShowEq_;
            const bool restorePl = (prevShowEq_ || prevShowPl_) ? prevShowPl_ : true;
            auto c1 = dockLayout_.setDeckVisible (DeckId::eq, restoreEq);
            auto c2 = dockLayout_.setDeckVisible (DeckId::playlist, restorePl);
            const auto newMainTopLeft = dockLayout_.getDeckBounds (DeckId::main).getTopLeft();
            finalChange.changed     = c1.changed || c2.changed;
            finalChange.unionSize   = dockLayout_.getUnionSize();
            finalChange.originDelta = oldMainTopLeft - newMainTopLeft;
        }
    }

    if (finalChange.changed)
    {
        syncBoundsToDockLayout (finalChange, false);
        commitInlineLayoutChange ("Toggle Winamp Compact View");
    }
}

void WinampModule::resetMagneticLayoutWithUndo()
{
    uncloakHostAndDismissOverlay();
    beginUndoGesture();
    compactSavedLayout_ = {};
    const auto change = dockLayout_.resetToDefaultLayout();
    syncBoundsToDockLayout (change, false);
    setMarqueeStatus ("LAYOUT RESET", 1.8);
    commitInlineLayoutChange ("Reset Winamp Layout");
}

void WinampModule::resetAllSettingsAndPlaylist()
{
    const bool wasSelfPlaying = (engine_.getPlayState() == y2k::winamp::PlayState::playing);
    engine_.clearEqTrackPresets();
    engine_.setVolume (0.85f);
    engine_.setBalance (0.0f);
    engine_.setShuffle (false);
    engine_.setRepeat (true);
    engine_.setEqAuto (false);
    engine_.resetEqFlat();
    engine_.populateDefaultStarterPlaylist();
    // The explicit factory reset is allowed to restore the edition's starter song.
    if (steamDemoPath_ != juce::File {})
        userRemovedSteamDemo_ = false;
    engine_.setEqEnabled (true);
    userRemovedSystemFollowEntry_ = false;
    engine_.insertTrackAt (0, y2k::winamp::WinampAudioEngine::makeSystemFollowEntry());
    observeSteamDemoQueue (false);

    selectedTrackIdx_  = (engine_.getTrackCount() > 1) ? 1 : 0;
    plScrollRow_       = 0;
    showRemaining_     = false;
    skinMaskEnabled_   = true;
    setThemeExclusive (false);
    visMode_           = VisMode::spectrum;
    setFullParamValue ("colorMap", 0);
    renderScale_       = scaleForPresetIndex (computeDefaultScalePresetIndexForCurrentDisplay());
    wheelTargetScale_  = renderScale_;
    cancelWheelScaleAnimation();
    wheelScaleGestureActive_ = false;
    prevShowEq_        = true;
    prevShowPl_        = true;
    compactSavedLayout_ = {};
    coverArtMode_      = y2k::winamp::CoverArtMode::pixelCover;
    coverVinylAngleRad_ = 0.0f;
    cachedLocalArtworkPath_.clear();
    cachedLocalArtwork_ = {};
    engine_.setRadioBufferSeconds (4.0f);

    wmpRuntime_.reset();
    wmpDraggingControl_ = false;
    activeSkinPath_.clear();
    skin_.reset();

    const auto change = dockLayout_.resetToDefaultLayout();
    LayoutChange sizeOnly = change;
    sizeOnly.originDelta = { 0, 0 };
    sizeOnly.cumulativeOriginDelta = { 0, 0 };
    syncBoundsToDockLayout (sizeOnly, false);

    stickySaveTimer_.stopTimer();
    deleteStickyProfile();

    // Directive 2: [SYS] is present in the starter playlist -> followSystemPlaying_ automatically becomes true
    syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/false);

    // Directive 3: If external audio is currently playing on Reset All, DO NOT play bundled demo track!
    // Select [SYS] (row 0) while preserving the current edition's starter playlist.
    // When Winamp itself was playing right before Reset All, skip loopback RMS (which still holds Winamp's
    // own decay tail) and rely on SMTC (while honoring test overrides).
    bool extAudioActive = false;
    {
        int overrideVal = -1;
        {
            auto& cfg = stickyProfileConfig();
            const juce::SpinLock::ScopedLockType sl (cfg.lock);
            overrideVal = cfg.externalAudioOverride;
        }
        if (overrideVal >= 0)
        {
            extAudioActive = (overrideVal != 0);
        }
        else if (wasSelfPlaying)
        {
            const auto snap = y2k::media::SystemMediaService::getInstance().getSnapshot();
            extAudioActive = (snap.active && snap.playing);
        }
        else
        {
            extAudioActive = isExternalAudioCurrentlyPlaying();
        }
    }
    if (! requireExplicitPlayback && extAudioActive && hasSystemFollowPlaylistEntry())
    {
        skipInitialAutoPlayForExternalAudio_ = true;
        const int sysIdx = findSystemFollowPlaylistIndex();
        selectedTrackIdx_ = sysIdx;
        engine_.selectAndPlay (sysIdx); // stops playback & points currentIndex_ to [SYS]
        setMarqueeStatus ("FOLLOW SYSTEM PLAYING", 2.2);
    }
    else
    {
        skipInitialAutoPlayForExternalAudio_ = false;
        const int firstPlayable = engine_.findFirstPlayableTrackIndex();
        selectedTrackIdx_ = (firstPlayable >= 0) ? firstPlayable : ((engine_.getTrackCount() > 0) ? 0 : -1);
        if (isAutoPlayOnLoadEffective() && firstPlayable >= 0)
            playStartupTrack (firstPlayable);
        setMarqueeStatus ("ALL SETTINGS RESET", 2.2);
    }
    repaint();
}

void WinampModule::resetAllSettingsAndPlaylistWithUndo()
{
    beginUndoGesture();
    resetAllSettingsAndPlaylist();
    // Persist the freshly reset baseline & record undo
    commitInlineLayoutChange ("Reset All Winamp Options");
}

// ============================================================================
// L-Shape Hit-Testing (empty cutouts return false for click-through!)
// ============================================================================
bool WinampModule::hitTest (int x, int y)
{
    if (! getLocalBounds().contains (x, y))
        return false;

    if (isStatusToastActiveNow() && getStatusToastBoundsForTest().contains (x, y))
        return true;

    if (isUsingWmpFreeformSkin())
        return wmpRuntime_->hitTestPixel ({ x, y }, getRenderScale());

    const float sc = getRenderScale();
    const juce::Point<float> lp { (float) x / sc, (float) y / sc };
    const auto deck = dockLayout_.hitTestDeck (lp);
    if (deck == DeckId::none)
        return false;

    if (! isDeckUsingBuiltInVector (deck) && skinMaskEnabled_ && skin_ != nullptr)
    {
        const auto& ds = dockLayout_.getDeck (deck);
        const juce::Point<float> dp { lp.x - (float) ds.rect.getX(),
                                      lp.y - (float) ds.rect.getY() };
        if (deck == DeckId::main)
        {
            if (ds.shaded && skin_->hasMainShadeRegion)
                return skin_->mainShadeRegionPath.contains (dp);
            if (! ds.shaded && skin_->hasMainRegion)
                return skin_->mainRegionPath.contains (dp);
        }
        if (deck == DeckId::eq)
        {
            if (ds.shaded && skin_->hasEqShadeRegion)
                return skin_->eqShadeRegionPath.contains (dp);
            if (! ds.shaded && skin_->hasEqRegion)
                return skin_->eqRegionPath.contains (dp);
        }
    }

    return true;
}

WinampModule::ClusterHit WinampModule::hitTestCluster (juce::Point<int> localPos) const noexcept
{
    ClusterHit out;
    if (! getLocalBounds().contains (localPos))
        return out;

    const float sc = getRenderScale();
    const juce::Point<float> lp { (float) localPos.x / sc, (float) localPos.y / sc };

    const auto deck = dockLayout_.hitTestDeck (lp);
    if (deck == DeckId::none)
        return out;

    const auto& ds = dockLayout_.getDeck (deck);
    const juce::Point<float> dp { lp.x - (float) ds.rect.getX(),
                                  lp.y - (float) ds.rect.getY() };

    out.deck      = deck;
    out.deckLocal = dp;

    if (deck == DeckId::main)
    {
        out.zone = y2k::winamp::WinampVectorRenderer::hitTestMainLocal (dp, ds.shaded);
    }
    else if (deck == DeckId::eq)
    {
        out.zone = y2k::winamp::WinampVectorRenderer::hitTestEqLocal (dp, ds.shaded);
    }
    else if (deck == DeckId::playlist)
    {
        const int W = ds.rect.getWidth();
        const int H = ds.rect.getHeight();
        out.zone = y2k::winamp::WinampVectorRenderer::hitTestPlaylistLocal (dp, W, H, ds.shaded);

        if (ds.shaded)
        {
            if (out.zone == HitZone::plResizeGrip)
                out.resizeAxis = ResizeAxis::widthOnly;
        }
        else
        {
            if (out.zone == HitZone::plResizeGrip)
            {
                out.resizeAxis = ResizeAxis::both;
            }
            else if (dp.x >= (float) (W - 5) && dp.y >= (float) y2k::winamp::kPlTitleHeight && dp.y < (float) (H - 18))
            {
                out.zone       = HitZone::plResizeGrip;
                out.resizeAxis = ResizeAxis::widthOnly;
            }
            else if (dp.y >= (float) (H - 4) && dp.x >= 0.0f && dp.x < (float) (W - 18))
            {
                out.zone       = HitZone::plResizeGrip;
                out.resizeAxis = ResizeAxis::heightOnly;
            }
        }
    }
    else if (deck == DeckId::cover)
    {
        out.zone = y2k::winamp::WinampVectorRenderer::hitTestCoverLocal (dp, ds.shaded);
    }

    return out;
}

juce::Rectangle<int> WinampModule::screenRectForDeckLocal (DeckId deck, float lx, float ly,
                                                           float lw, float lh) const noexcept
{
    const auto r = dockLayout_.getDeckBounds (deck);
    const float sc = getRenderScale();
    const int x0 = (int) std::lround (((float) r.getX() + lx) * sc);
    const int y0 = (int) std::lround (((float) r.getY() + ly) * sc);
    const int x1 = (int) std::lround (((float) r.getX() + lx + lw) * sc);
    const int y1 = (int) std::lround (((float) r.getY() + ly + lh) * sc);
    return localAreaToGlobal (juce::Rectangle<int> (x0, y0, juce::jmax (1, x1 - x0), juce::jmax (1, y1 - y0)));
}

int WinampModule::currentPlaylistVisibleRows() const noexcept
{
    const auto& pl = dockLayout_.getDeck (DeckId::playlist);
    const int plH  = pl.shaded ? dockLayout_.getPlaylistNormalHeight() : pl.rect.getHeight();
    if (isDeckUsingBuiltInVector (DeckId::playlist))
        return y2k::winamp::WinampVectorRenderer::playlistVisibleRows (plH, getRenderScale());

    return juce::jmax (1, (plH - y2k::winamp::kPlTitleHeight - y2k::winamp::kPlBottomHeight)
                              / y2k::winamp::kPlRowHeight);
}

// ============================================================================
// Persistence (missing key = keep default)
// ============================================================================
juce::ValueTree WinampModule::saveModuleSpecificState() const
{
    juce::ValueTree state ("state");
    state.setProperty ("skinPath",      activeSkinPath_, nullptr);
    state.setProperty ("showEq",        dockLayout_.isDeckVisible (DeckId::eq), nullptr);
    state.setProperty ("showPl",        dockLayout_.isDeckVisible (DeckId::playlist), nullptr);
    state.setProperty ("showCover",     dockLayout_.isDeckVisible (DeckId::cover), nullptr);
    state.setProperty ("coverArtMode",  (int) coverArtMode_, nullptr);
    state.setProperty ("showRemaining", showRemaining_, nullptr);
    state.setProperty ("skinMask",      skinMaskEnabled_, nullptr);
    state.setProperty ("visMode",       (int) visMode_, nullptr);
    state.setProperty ("renderScale",   (double) renderScale_, nullptr);
    state.setProperty ("scaleMode",     nearestScalePresetIndex (renderScale_), nullptr);
    state.setProperty ("scalePresetV2", true, nullptr);

    state.setProperty ("volume",        (double) engine_.getVolume(), nullptr);
    state.setProperty ("balance",       (double) engine_.getBalance(), nullptr);
    state.setProperty ("shuffle",       engine_.isShuffle(), nullptr);
    state.setProperty ("repeat",        engine_.isRepeat(), nullptr);
    state.setProperty ("eqEnabled",     engine_.isEqEnabled(), nullptr);
    state.setProperty ("eqAuto",        engine_.isEqAuto(), nullptr);
    state.setProperty ("eqPreamp",      (double) engine_.getPreampDb(), nullptr);
    for (int i = 0; i < y2k::winamp::kEqBandCount; ++i)
        state.setProperty ("eqBand" + juce::String (i), (double) engine_.getEqBandDb (i), nullptr);

    state.setProperty ("currentIndex",  engine_.getCurrentIndex(), nullptr);
    state.setProperty ("prevShowEq",    prevShowEq_, nullptr);
    state.setProperty ("prevShowPl",    prevShowPl_, nullptr);
    state.setProperty ("radioBufferSec", (double) engine_.getRadioBufferSeconds(), nullptr);
    state.setProperty ("followSystem",  followSystemPlaying_, nullptr);
    state.setProperty ("userRemovedSystemFollowEntry", userRemovedSystemFollowEntry_, nullptr);
    // Absence means a pre-upgrade queue. A saved false also marks a new,
    // deliberately radio-only list as already handled.
    if (userRemovedSteamDemo_.has_value())
        state.setProperty ("userRemovedSteamDemo", *userRemovedSteamDemo_, nullptr);

    state.appendChild (dockLayout_.saveToValueTree(), nullptr);
    state.appendChild (engine_.saveStateToValueTree(), nullptr);
    if (compactSavedLayout_.isValid())
    {
        juce::ValueTree compactWrap ("compactSavedLayout");
        compactWrap.appendChild (compactSavedLayout_.createCopy(), nullptr);
        state.appendChild (compactWrap, nullptr);
    }

    juce::ValueTree tracksNode ("tracks");
    for (const auto& t : engine_.getTracks())
    {
        juce::ValueTree tn ("t");
        if (t.isSystemFollow())
        {
            tn.setProperty ("url",   y2k::winamp::kSystemFollowPlaylistUri, nullptr);
            tn.setProperty ("title", t.displayTitle, nullptr);
        }
        else if (t.isStream())
        {
            tn.setProperty ("url",   t.streamUrl, nullptr);
            tn.setProperty ("title", t.displayTitle, nullptr);
        }
        else
        {
            tn.setProperty ("path", t.file.getFullPathName(), nullptr);
            if (steamDemoPath_ != juce::File {} && t.file == steamDemoPath_)
                tn.setProperty ("steamDemo", true, nullptr); // Portable across Steam library locations.
            if (t.displayTitle.isNotEmpty())
                tn.setProperty ("title", t.displayTitle, nullptr);
            if (t.durationSec > 0.0)
                tn.setProperty ("dur", t.durationSec, nullptr);
            if (t.sampleRateHz > 0)
                tn.setProperty ("sr", t.sampleRateHz, nullptr);
            if (t.bitrateKbps > 0)
                tn.setProperty ("kbps", t.bitrateKbps, nullptr);
            if (t.numChannels > 0)
                tn.setProperty ("ch", t.numChannels, nullptr);
        }
        tracksNode.appendChild (tn, nullptr);
    }
    state.appendChild (tracksNode, nullptr);
    return state;
}

void WinampModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    if (! state.isValid())
        return;

    uncloakHostAndDismissOverlay();
    const juce::ScopedValueSetter<bool> guard (restoringState_, true);

    if (state.hasProperty ("showRemaining")) showRemaining_   = (bool) state.getProperty ("showRemaining");
    // Always keep shaped skin cutout enabled even when loading older presets saved with skinMask=false
    skinMaskEnabled_ = true;
    if (state.hasProperty ("visMode"))       visMode_         = (VisMode) juce::jlimit (0, 2, (int) state.getProperty ("visMode"));
    if (state.hasProperty ("prevShowEq"))    prevShowEq_      = (bool) state.getProperty ("prevShowEq");
    if (state.hasProperty ("prevShowPl"))    prevShowPl_      = (bool) state.getProperty ("prevShowPl");
    if (state.hasProperty ("radioBufferSec"))
        engine_.setRadioBufferSeconds ((float) (double) state.getProperty ("radioBufferSec"));
    if (state.hasProperty ("coverArtMode"))
        coverArtMode_ = ((int) state.getProperty ("coverArtMode") == 1)
                            ? y2k::winamp::CoverArtMode::spinningVinyl
                            : y2k::winamp::CoverArtMode::pixelCover;
    if (! requireExplicitPlayback && state.hasProperty ("followSystem"))
        setFollowSystemPlaying ((bool) state.getProperty ("followSystem"));
    const bool hasSysRemovedFlag = state.hasProperty ("userRemovedSystemFollowEntry");
    if (hasSysRemovedFlag)
        userRemovedSystemFollowEntry_ = (bool) state.getProperty ("userRemovedSystemFollowEntry");
    else
        userRemovedSystemFollowEntry_ = false;

    const bool hasRenderScale = state.hasProperty ("renderScale");
    const bool hasScaleMode   = state.hasProperty ("scaleMode");
    if (hasRenderScale)
    {
        const float rs = quantizeRenderScale ((float) (double) state.getProperty ("renderScale"));
        if (hasScaleMode && (bool) state.getProperty ("scalePresetV2", false))
        {
            const int modeIdx = juce::jlimit (0, 3, (int) state.getProperty ("scaleMode"));
            renderScale_ = (nearestScalePresetIndex (rs) == modeIdx)
                               ? rs
                               : scaleForPresetIndex (modeIdx);
        }
        else
        {
            renderScale_ = rs;
        }
    }
    else if (hasScaleMode)
    {
        const int raw = (int) state.getProperty ("scaleMode");
        if ((bool) state.getProperty ("scalePresetV2", false))
        {
            renderScale_ = scaleForPresetIndex (juce::jlimit (0, 3, raw));
        }
        else
        {
            // Migrate legacy v1 ScaleMode (0=autoFit, 1=x1, 2=x2)
            if (raw == 1)      renderScale_ = 1.00f;
            else if (raw == 2) renderScale_ = 2.00f;
            else               renderScale_ = 1.25f;
        }
    }
    wheelTargetScale_ = renderScale_;
    cancelWheelScaleAnimation();
    wheelScaleGestureActive_ = false;

    if (state.hasProperty ("volume"))        engine_.setVolume ((float) (double) state.getProperty ("volume"));
    if (state.hasProperty ("balance"))       engine_.setBalance ((float) (double) state.getProperty ("balance"));
    if (state.hasProperty ("shuffle"))       engine_.setShuffle ((bool) state.getProperty ("shuffle"));
    if (state.hasProperty ("repeat"))        engine_.setRepeat ((bool) state.getProperty ("repeat"));
    if (state.hasProperty ("eqEnabled"))     engine_.setEqEnabled ((bool) state.getProperty ("eqEnabled"));
    if (state.hasProperty ("eqAuto"))        engine_.setEqAuto ((bool) state.getProperty ("eqAuto"));
    if (state.hasProperty ("eqPreamp"))      engine_.setPreampDb ((float) (double) state.getProperty ("eqPreamp"));

    for (int i = 0; i < y2k::winamp::kEqBandCount; ++i)
    {
        const juce::String key = "eqBand" + juce::String (i);
        if (state.hasProperty (key))
            engine_.setEqBandDb (i, (float) (double) state.getProperty (key));
    }
    engine_.loadStateFromValueTree (state);

    if (state.hasProperty ("skinPath"))
    {
        wmpRuntime_.reset();
        wmpDraggingControl_ = false;
        const auto savedSkin = state.getProperty ("skinPath").toString();
        if (savedSkin.isEmpty())
        {
            skin_.reset();
            activeSkinPath_.clear();
        }
        else
        {
            juce::File f (savedSkin);
            if (f.existsAsFile())
            {
                if (f.hasFileExtension (".wmz") || y2k::winamp::WmpSkin::isWmpSkinArchive (f))
                {
                    if (! loadWmpSkinInternal (f, {}))
                    {
                        skin_.reset();
                        activeSkinPath_.clear();
                    }
                }
                else if (auto loaded = y2k::winamp::WinampSkin::loadFromFile (f))
                {
                    skin_ = std::move (loaded);
                    activeSkinPath_ = f.getFullPathName();
                }
            }
        }
    }

    // Restore magnetic deck layout (supports both new "dockLayout" child and legacy flat showEq/showPl)
    dockLayout_.restoreFromValueTree (state);
    dockLayout_.repairInvariant();

    compactSavedLayout_ = {};
    if (auto cw = state.getChildWithName ("compactSavedLayout"); cw.isValid())
    {
        if (auto inner = cw.getChildWithName ("dockLayout"); inner.isValid())
            compactSavedLayout_ = inner.createCopy();
    }

    auto tracksNode = state.getChildWithName ("tracks");
    if (tracksNode.isValid())
    {
        const bool steam = steamDemoPath_ != juce::File {};
        // Both editions write winamp_profile.settings. Pass a Steam preference
        // through the ordinary edition without changing its playlist behaviour.
        const bool hasPreference = state.hasProperty ("userRemovedSteamDemo");
        const bool optedOut = userRemovedSteamDemo_.value_or (false)
                           || (bool) state.getProperty ("userRemovedSteamDemo", false);
        if (steam || hasPreference)
            userRemovedSteamDemo_ = optedOut; // Older layouts cannot undo removal.
        bool legacyRadioOnly = ! requireExplicitPlayback && steam && ! optedOut && ! hasPreference;
        int radioIndex = -1;
        // Batch restore playlist cleanly in ONE pass (avoids O(N) UI-thread file reader probes + O(N^2) shuffle rebuilds!)
        selectedTrackIdx_ = -1;
        plScrollRow_ = 0;

        const int numChild = tracksNode.getNumChildren();
        std::vector<y2k::winamp::TrackEntry> restored;
        restored.reserve ((size_t) juce::jmax (0, numChild));

        for (int i = 0; i < numChild; ++i)
        {
            const auto tn = tracksNode.getChild (i);
            const auto url = tn.getProperty ("url").toString().trim();
            if (url.equalsIgnoreCase (y2k::winamp::kSystemFollowPlaylistUri))
            {
                restored.push_back (y2k::winamp::WinampAudioEngine::makeSystemFollowEntry());
                continue;
            }
            if (y2k::winamp::isHttpStreamUrl (url))
            {
                if (radioIndex >= 0) legacyRadioOnly = false;
                radioIndex = (int) restored.size();
                y2k::winamp::TrackEntry e;
                e.streamUrl    = url;
                e.displayTitle = tn.getProperty ("title").toString().trim();
                if (e.displayTitle.isEmpty())
                    e.displayTitle = url;
                e.sampleRateHz = 44100;
                e.numChannels  = 2;
                restored.push_back (std::move (e));
                continue;
            }
            // Count saved rows before resolving paths. A missing user file still
            // makes this a custom playlist, even when only the station can open.
            legacyRadioOnly = false;
            y2k::winamp::TrackEntry e;
            if (steam && (bool) tn.getProperty ("steamDemo", false))
            {
                if (! optedOut && engine_.readSteamDemo (e))
                    restored.push_back (std::move (e));
                continue;
            }
            e.file         = juce::File (tn.getProperty ("path").toString());
            e.displayTitle = tn.getProperty ("title").toString().trim();
            if (e.displayTitle.isEmpty())
                e.displayTitle = e.file.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
            e.durationSec  = (double) tn.getProperty ("dur", 0.0);
            e.sampleRateHz = (int) tn.getProperty ("sr", 44100);
            e.bitrateKbps  = (int) tn.getProperty ("kbps", 0);
            e.numChannels  = (int) tn.getProperty ("ch", 2);
            if (engine_.resolveSavedLocalTrack (e)
                && ! (steam && optedOut && e.file == steamDemoPath_))
                restored.push_back (std::move (e));
        }
        int savedCur = (int) state.getProperty ("currentIndex", 0);
        if (legacyRadioOnly && radioIndex >= 0)
        {
            y2k::winamp::TrackEntry demo;
            if (engine_.readSteamDemo (demo))
            {
                restored.insert (restored.begin() + radioIndex, std::move (demo));
                savedCur = radioIndex;
            }
            else
                userRemovedSteamDemo_.reset(); // Retry this legacy migration after a repair.
        }
        engine_.restoreSavedPlaylistBatch (restored, savedCur);
        // Round 2 Challenge 2: Auto-migrate existing users upgrading from pre-Issue-6 profiles
        // (legacy winamp_profile.settings has NO "userRemovedSystemFollowEntry" attribute)
        if (! hasSysRemovedFlag && ! userRemovedSystemFollowEntry_ && ! hasSystemFollowPlaylistEntry())
            engine_.insertTrackAt (0, y2k::winamp::WinampAudioEngine::makeSystemFollowEntry());
        observeSteamDemoQueue (false);
        if (engine_.getTrackCount() > 0)
        {
            const int restoredIdx = engine_.getCurrentIndex();
            selectedTrackIdx_ = juce::jlimit (0, engine_.getTrackCount() - 1,
                                              restoredIdx >= 0 ? restoredIdx : savedCur);
        }
    }

    // Directive 2: Playlist [SYS] presence is the single source of truth for followSystemPlaying_
    syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/false);

    // Apply exact cluster pixel (w, h) while preserving saved (x, y) without firing user callbacks
    const auto sz = computeClusterPixelSize();
    if (isFloating())
    {
        if (auto* top = getTopLevelComponent())
        {
            const auto b = top->getBounds();
            if (b.getWidth() != sz.x || b.getHeight() != sz.y)
                top->setBounds (b.getX(), b.getY(), sz.x, sz.y);
        }
        else if (getWidth() != sz.x || getHeight() != sz.y)
        {
            setSize (sz.x, sz.y);
        }
    }
    else
    {
        const auto oldB = getBounds();
        if (oldB.getWidth() != sz.x || oldB.getHeight() != sz.y)
        {
            setBounds (oldB.getX(), oldB.getY(), sz.x, sz.y);
            if (auto* parent = getParentComponent())
                parent->repaint (oldB.getUnion (getBounds()));
        }
    }

    updateTimerCadence();
    repaint();
}

// ============================================================================
// Hover Help Tooltips (complete coverage across every button, slider & deck)
// ============================================================================
ModulePanel::HoverHelp WinampModule::getHoverHelp (juce::Point<int> localPos) const
{
    if (isStatusToastActiveNow() && getStatusToastBoundsForTest().contains (localPos))
        return {};

    if (isUsingWmpFreeformSkin())
    {
        const auto title = wmpRuntime_->getSkin().title.isNotEmpty()
                               ? wmpRuntime_->getSkin().title
                               : juce::String ("WMP Freeform Skin");
        const auto tip = wmpRuntime_->getTooltipAt (localPos, getRenderScale());
        if (tip.isNotEmpty())
            return { y2k::help::make (title, tip), false };
        return { y2k::help::make (title,
                                  "Hold Alt and drag anywhere to move the player. Right-click for Window Scale, Online Skin Store, Restore Built-in Skin, or Playlists & Global Radio."), false };
    }

    const auto hit = hitTestCluster (localPos);
    if (hit.deck == DeckId::none)
        return {};

    switch (hit.zone)
    {
        // ---- Deck Titlebars & Window Chrome ----
        case HitZone::mainTitleBar:
            return { y2k::help::make ("Winamp Main Window",
                                      "Drag to move the connected Winamp cluster. Double-click to toggle 14px Shade Mode. Right-click for Scale, Skins, Playlists & Radio, or Reset."), false };
        case HitZone::eqTitleBar:
            return { y2k::help::make ("Equalizer",
                                      "Drag to magnetically snap around Main or Playlist. Double-click to toggle 14px Shade Mode."), false };
        case HitZone::plTitleBar:
            return { y2k::help::make ("Playlist Editor",
                                      "Drag to magnetically snap around Main or Equalizer. Double-click to toggle 14px Shade Mode."), false };
        case HitZone::plResizeGrip:
            return { y2k::help::make ("Resize Playlist",
                                      "Drag to resize Playlist width and height in classic Winamp steps."), false };
        case HitZone::mainMenu:
            return { y2k::help::make ("Winamp Menu",
                                      "Open Scale, Shade All Windows, Online Skin Store, Playlists & Global Radio, and Reset options."), false };
        case HitZone::mainMin:
            return { y2k::help::make ("Minimize",
                                      "Minimize the Winamp window to the taskbar without stopping playback."), false };
        case HitZone::mainShade:
        case HitZone::eqShade:
        case HitZone::plShade:
            return { y2k::help::make ("Window Shade Mode",
                                      "Collapse or expand this sub-deck to a compact 14px bar."), false };
        case HitZone::mainClose:
            return { y2k::help::make ("Close Winamp Player",
                                      "Remove Winamp Player from the workspace (your playlist and settings stay saved for next insert)."), false };
        case HitZone::eqClose:
        case HitZone::plClose:
            return { y2k::help::make ("Hide Deck",
                                      "Hide this sub-deck. Remaining decks stay magnetically connected."), false };

        // ---- Main Deck Displays, Sliders & Clutterbar ----
        case HitZone::mainVis:
            return { y2k::help::make ("Mini Visualizer", "Cycle the mini visualizer through Spectrum, Oscilloscope, Off and Theme exclusive."), false };
        case HitZone::mainTime:
            return { y2k::help::make ("Time Display", "Click to toggle Elapsed / Remaining time."), false };
        case HitZone::mainMarquee:
            return { y2k::help::make ("Track Ticker", "Displays the active track or live internet radio title. Click when empty to load audio files."), false };
        case HitZone::mainVolume:
        case HitZone::eqShadeVol:
            return { y2k::help::make ("Volume", "Drag to adjust Winamp playback volume (0-100%)."), false };
        case HitZone::mainBalance:
        case HitZone::eqShadeBal:
            return { y2k::help::make ("Balance", "Drag to pan stereo output Left / Center / Right."), false };
        case HitZone::mainEqToggle:
            return { y2k::help::make ("Equalizer Toggle", "Show or hide the 10-band classic EQ deck."), false };
        case HitZone::mainPlToggle:
            return { y2k::help::make ("Playlist Toggle", "Show or hide the classic playlist editor."), false };
        case HitZone::mainArtToggle:
            return { y2k::help::make ("Album Art Deck (ART)", "Show or hide the magnetic square album cover & spinning vinyl deck."), false };
        case HitZone::coverTitleBar:
            return { y2k::help::make ("Album Cover Deck", "Drag to magnetically dock around Main, EQ, or Playlist. Double-click to toggle 14px Shade Mode."), false };
        case HitZone::coverShade:
            return { y2k::help::make ("Window Shade Mode", "Collapse or expand the Album Cover deck to a compact 14px bar."), false };
        case HitZone::coverClose:
            return { y2k::help::make ("Hide Album Cover", "Hide the Album Cover deck. Click ART on Main or right-click to re-open anytime."), false };
        case HitZone::coverModeToggle:
        case HitZone::coverArtArea:
            return { y2k::help::make ("Cover Style (Pixel / Vinyl)", "Click to switch between crisp Pixel Cover and Spinning Pixel Vinyl."), false };
        case HitZone::mainSeek:
            return { y2k::help::make ("Seek Bar", "Drag or click to scrub track position (disabled on live radio streams)."), false };
        case HitZone::clutterO:
            return { y2k::help::make ("Options Menu (O)", "Open the Winamp menu for Scale, Skins, Playlists & Global Radio, and Reset."), false };
        case HitZone::clutterA:
            return { y2k::help::make ("Always On Top (A)", "Winamp Player always floats on top of other windows so you can always find it and control playback."), false };
        case HitZone::clutterI:
            return { y2k::help::make ("Skin Info (I)", "Show the active Winamp skin name in the track ticker."), false };
        case HitZone::clutterD:
            return { y2k::help::make ("Double Size (D)", "Quickly toggle between 1x and 2x Winamp scale."), false };
        case HitZone::clutterV:
            return { y2k::help::make ("Visualizer Mode (V)", "Cycle the mini visualizer through Spectrum, Oscilloscope, Off and Theme exclusive."), false };

        // ---- Transport & Skin Store (Main + Playlist Mini Transport) ----
        case HitZone::btnPrev:
            return { y2k::help::make ("Previous Track", "Jump to the previous track or radio station (shortcut: Z)."), false };
        case HitZone::btnPlay:
            return { y2k::help::make ("Play", "Start playback or restart the current track (shortcut: X)."), false };
        case HitZone::btnPause:
            return { y2k::help::make ("Pause / Resume", "Pause or resume audio playback (shortcut: C / Space)."), false };
        case HitZone::btnStop:
            return { y2k::help::make ("Stop", "Stop playback and disconnect active internet radio stream (shortcut: V)."), false };
        case HitZone::btnNext:
            return { y2k::help::make ("Next Track", "Skip to the next track or radio station (shortcut: B)."), false };
        case HitZone::btnEject:
            return { y2k::help::make ("Open Audio Files",
                                      "Add MP3 / FLAC / WAV / OGG / M4A files or playlists (.m3u / .pls). You can also drag and drop audio, radio playlists, or .wsz skins directly onto the player."), false };
        case HitZone::btnShuffle:
            return { y2k::help::make ("Shuffle", "Toggle randomized playlist playback order."), false };
        case HitZone::btnRepeat:
            return { y2k::help::make ("Repeat", "Loop the playlist automatically after the last track."), false };
        case HitZone::btnSkinStore:
            return { y2k::help::make ("Online Skin Store",
                                      "Browse and search 105,000+ classic Winamp .wsz skins online (skins.webamp.org), roll a random skin, or import local .wsz files."), false };

        // ---- Equalizer Controls ----
        case HitZone::eqOn:
        case HitZone::eqAuto:
        case HitZone::eqPresets:
        case HitZone::eqPreamp:
        case HitZone::eqBand0:
        case HitZone::eqBand1:
        case HitZone::eqBand2:
        case HitZone::eqBand3:
        case HitZone::eqBand4:
        case HitZone::eqBand5:
        case HitZone::eqBand6:
        case HitZone::eqBand7:
        case HitZone::eqBand8:
        case HitZone::eqBand9:
        {
            if (isActivelyFollowingSystemMedia())
            {
                return { y2k::help::make (
                             y2k::tr ("Equalizer (Unavailable for System Audio)"),
                             y2k::tr ("External system audio cannot be filtered by Winamp EQ. Play a local file or radio stream in Winamp to use the 10-band EQ.")),
                         false };
            }
            if (hit.zone == HitZone::eqOn)
                return { y2k::help::make ("Equalizer Power (ON)", "Enable or bypass the 10-band classic Winamp equalizer."), false };
            if (hit.zone == HitZone::eqAuto)
                return { y2k::help::make ("EQ Auto (Per-Track)",
                                          "Automatically remembers a separate EQ curve for each song or radio station and switches when tracks change."), false };
            if (hit.zone == HitZone::eqPresets)
                return { y2k::help::make ("EQ Presets", "Choose from 14 classic Winamp equalizer presets or reset flat."), false };
            if (hit.zone == HitZone::eqPreamp)
                return { y2k::help::make ("EQ Preamp", "Drag to adjust master equalizer preamp gain (-12 dB to +12 dB)."), false };
            const int b = (int) hit.zone - (int) HitZone::eqBand0;
            const juce::String freq = (b >= 0 && b < y2k::winamp::kEqBandCount)
                                          ? (juce::String (y2k::winamp::kEqBandLabels[(size_t) b]) + " Hz")
                                          : juce::String ("EQ");
            return { y2k::help::make ("EQ Band (" + freq + ")",
                                      "Drag to boost or cut this frequency band (-12 dB to +12 dB)."), false };
        }

        // ---- Playlist Controls ----
        case HitZone::plAdd:
            return { y2k::help::make ("Add Tracks / Radio (ADD)", "Add local audio files, a music folder, or open an HTTP/HTTPS internet radio URL."), false };
        case HitZone::plRem:
            return { y2k::help::make ("Remove Tracks (REM)", "Remove the selected track or clear the entire playlist."), false };
        case HitZone::plSel:
            return { y2k::help::make ("Select Track (SEL)", "Jump playlist selection to the currently playing track or station."), false };
        case HitZone::plMisc:
            return { y2k::help::make ("Playlist Misc (MSC)", "Sort, reverse, or randomize playlist order, or open the Online Skin Store."), false };
        case HitZone::plListMenu:
            return { y2k::help::make ("Playlist File (LST)", "Load (.m3u / .pls, including internet radio streams) or save (.m3u) a playlist."), false };
        case HitZone::plListArea:
        {
            const int hovIdx = playlistTrackIndexAtLocalPos (localPos, hit);
            if (const auto* hovTr = engine_.getTrack (hovIdx); hovTr != nullptr && hovTr->isSystemFollow())
                return { y2k::help::make ("Follow System Playing (Playlist Entry)",
                                          "Double-click to mirror system media (Spotify / NetEase / QQ Music / Browser). Right-click -> Delete to remove, or re-add anytime from the Winamp menu."), false };
            return { y2k::help::make ("Playlist Tracks", "Click to select, double-click to play, Delete to remove, or drag-and-drop audio / .m3u / .pls / .wsz files here."), false };
        }
        case HitZone::plScrollbar:
            return { y2k::help::make ("Playlist Scrollbar", "Drag or use the mouse wheel to scroll through playlist tracks."), false };

        default:
            if (hit.deck == DeckId::eq && isActivelyFollowingSystemMedia())
            {
                return { y2k::help::make (
                             y2k::tr ("Equalizer (Unavailable for System Audio)"),
                             y2k::tr ("External system audio cannot be filtered by Winamp EQ. Play a local file or radio stream in Winamp to use the 10-band EQ.")),
                         false };
            }
            break;
    }

    return { y2k::help::moduleHelp (ModuleType::winampPlayer), true };
}

// ============================================================================
// Painting (Frameless Multi-Deck Cluster: Built-in 6-Skin HD Vector + Classic .wsz)
// ============================================================================
void WinampModule::layoutContent (juce::Rectangle<int>)
{
    // Never distort dockLayout_ on host resized(); sub-deck geometry is authoritative.
    repaint();
}

juce::Rectangle<int> WinampModule::getChromaKeyCanvas()
{
    return getLocalBounds();
}

y2k::winamp::RenderState WinampModule::buildRenderState() const
{
    y2k::winamp::RenderState st;
    st.playState          = engine_.getPlayState();
    st.positionSec        = engine_.getCurrentPositionSec();
    st.durationSec        = engine_.getCurrentDurationSec();
    st.isDraggingSeek     = isDraggingSeek_;
    st.seekDragNorm       = seekDragNorm_;
    st.volume             = engine_.getVolume();
    st.balance            = engine_.getBalance();
    st.shuffle            = engine_.isShuffle();
    st.repeat             = engine_.isRepeat();
    st.showRemaining      = showRemaining_;

    st.showEq             = dockLayout_.isDeckVisible (DeckId::eq);
    st.showPl             = dockLayout_.isDeckVisible (DeckId::playlist);
    st.showCover          = dockLayout_.isDeckVisible (DeckId::cover);
    st.showTitleSticker   = ! isMeterOnlyMode() && ! isBareMode();
    st.activeFocus        = true;
    st.coverArtMode       = coverArtMode_;
    st.coverVinylAngleRad = coverVinylAngleRad_;
    st.coverUseWszTint    = (! isUsingBuiltInSkin() && skin_ != nullptr);
    if (st.coverUseWszTint)
        st.coverWszColors = skin_->pleditColors;

    st.currentTrackIndex  = engine_.getCurrentIndex();
    st.currentTrack       = engine_.getCurrentTrack();
    st.tracks             = &engine_.getTracks();
    st.selectedTrackIndex = selectedTrackIdx_;
    st.playlistScrollRow  = plScrollRow_;

    const auto rmeta = hasRadioTelemetryOverride_ ? radioTelemetryOverride_ : engine_.getRadioMetadata();
    st.radioStatus            = rmeta.status;
    st.radioLiveTitle         = hasRadioTelemetryOverride_ ? rmeta.liveTitle : engine_.getCurrentStreamLiveTitle();
    st.radioDownloadSpeedKBps = rmeta.downloadSpeedKBps;
    st.radioBufferedSec       = rmeta.bufferedSec;
    st.radioBufferProgress01  = rmeta.bufferProgress01;
    if (hasRadioTelemetryOverride_ && rmeta.status == y2k::winamp::RadioStreamStatus::playing)
        st.playState = y2k::winamp::PlayState::playing;

    st.visMode            = isThemeExclusive() ? VisMode::off : visMode_;
    st.visBars            = visBars_;
    st.visPeaks           = visPeaks_;
    st.visScope           = visScope_;
    st.visRamp            = visualizerRamp (*this);

    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (now < transientMarqueeUntilSec_ && transientMarquee_.isNotEmpty())
        st.transientMarquee = transientMarquee_;
    st.marqueeScrollPx             = marqueeScrollPx_;
    st.followSystemActive          = isActivelyFollowingSystemMedia();
    st.eqUnavailableForSystemAudio = st.followSystemActive;
    st.systemFollowRowLabel        = buildSystemFollowPlaylistRowText();

    if (offlineExportStepping_)
    {
        st.playState             = y2k::winamp::PlayState::playing;
        st.positionSec           = offlineExportElapsedSec_;
        st.durationSec           = offlineExportDurationSec_;
        st.externalFollowMarquee = offlineExportTrackTitle_.isNotEmpty()
                                       ? offlineExportTrackTitle_
                                       : juce::String ("Y2K Meter // Offline Beat MV");
        st.coverArtwork          = offlineExportCoverArtwork_;
        st.coverTitle            = offlineExportTrackTitle_;
        st.coverArtist           = offlineExportCoverArtist_;
        st.coverSourceBadge      = offlineExportSourceBadge_.isNotEmpty() ? offlineExportSourceBadge_ : juce::String ("LOCAL");
        st.coverPlaying                = true;
        st.eqEnabled                   = engine_.isEqEnabled();
        st.eqAuto                      = engine_.isEqAuto();
        st.eqUnavailableForSystemAudio = false;
        st.preampDb                    = engine_.getPreampDb();
        st.eqBandsDb             = engine_.getAllEqBandsDb();
        st.pressedZone           = pressedZone_;
        st.hoveredZone           = hoveredZone_;
        st.scale                 = getRenderScale();
        return st;
    }

    // P03：系统「正在播放」跟随模式（本地与电台均未播放时接管滚屏歌名、时长、封面与播放状态）
    bool populatedCoverFromSystem = false;
    if (isActivelyFollowingSystemMedia())
    {
        const auto& sysSnap = getCachedSystemMediaSnapshot();
        const auto sysLine = buildFollowSystemMarqueeText();
        if (sysLine.isNotEmpty())
        {
            st.externalFollowMarquee = sysLine;
            st.playState   = sysSnap.playing ? y2k::winamp::PlayState::playing
                                             : y2k::winamp::PlayState::paused;
            st.durationSec = sysSnap.durationSec;
            st.positionSec = y2k::media::computeInterpolatedPositionSec (sysSnap, now);

            st.coverArtwork     = sysSnap.artwork;
            st.coverTitle       = sysSnap.title;
            st.coverArtist      = sysSnap.artist;
            st.coverSourceBadge = resolveSourceBadge (sysSnap.sourceAppName, false);
            st.coverPlaying     = sysSnap.playing;
            populatedCoverFromSystem = true;
        }
    }

    if (! populatedCoverFromSystem)
    {
        // Round 2 Challenge 2: NEVER label the [SYS] Follow System Playing sentinel as "LOCAL"!
        if (followSystemPlaying_ && engine_.getPlayState() != y2k::winamp::PlayState::playing)
        {
            st.coverArtwork     = {};
            st.coverTitle       = buildSystemFollowPlaylistRowText();
            st.coverSourceBadge = "SYS";
            st.coverPlaying     = false;
        }
        else if (st.currentTrack != nullptr && st.currentTrack->isSystemFollow())
        {
            if (followSystemPlaying_)
            {
                st.coverArtwork     = {};
                st.coverTitle       = buildSystemFollowPlaylistRowText();
                st.coverSourceBadge = "SYS";
                st.coverPlaying     = false;
            }
            else
            {
                const y2k::winamp::TrackEntry* fallbackTrack = nullptr;
                if (const auto* sel = engine_.getTrack (selectedTrackIdx_); sel != nullptr && ! sel->isSystemFollow())
                    fallbackTrack = sel;
                else if (const int playableIdx = engine_.findFirstPlayableTrackIndex(); playableIdx >= 0)
                    fallbackTrack = engine_.getTrack (playableIdx);

                if (fallbackTrack != nullptr)
                {
                    st.coverArtwork     = cachedLocalArtwork_;
                    st.coverTitle       = fallbackTrack->displayTitle;
                    st.coverSourceBadge = resolveSourceBadge ({}, fallbackTrack->isStream());
                    st.coverPlaying     = false;
                }
                else
                {
                    st.coverArtwork     = {};
                    st.coverTitle       = buildSystemFollowPlaylistRowText();
                    st.coverSourceBadge = "SYS";
                    st.coverPlaying     = false;
                }
            }
        }
        else if (st.currentTrack != nullptr)
        {
            st.coverArtwork     = cachedLocalArtwork_;
            st.coverTitle       = st.currentTrack->isStream() && st.radioLiveTitle.isNotEmpty()
                                      ? st.radioLiveTitle
                                      : st.currentTrack->displayTitle;
            st.coverSourceBadge = resolveSourceBadge ({}, st.currentTrack->isStream());
            st.coverPlaying     = (st.playState == y2k::winamp::PlayState::playing);
        }
        else
        {
            st.coverSourceBadge = followSystemPlaying_ ? "SYS" : "LOCAL";
            st.coverPlaying     = false;
        }
    }

    st.eqEnabled          = engine_.isEqEnabled();
    st.eqAuto             = engine_.isEqAuto();
    st.preampDb           = engine_.getPreampDb();
    st.eqBandsDb          = engine_.getAllEqBandsDb();

    st.pressedZone        = pressedZone_;
    st.hoveredZone        = hoveredZone_;
    st.scale              = getRenderScale();
    return st;
}

void WinampModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    if (contentBounds.isEmpty())
        return;

    const float sc = getRenderScale();
    if (isUsingWmpFreeformSkin())
    {
        wmpRuntime_->paint (g, sc, isThemeExclusive() ? deckBars_ : visBars_, visPeaks_,
                            visualizerRamp (*this), isThemeExclusive(), deckPhase_);

        if (fileDragOver_)
        {
            g.setColour (PinkXP::sel.withAlpha (0.25f));
            g.fillRect (contentBounds);
            g.setColour (PinkXP::sel);
            g.drawRect (contentBounds, 2);
            g.setColour (juce::Colours::white);
            g.setFont (y2k::winamp::WinampVectorRenderer::makeUiTextFont (11.0f, sc, false));
            g.drawFittedText (y2k::tr ("Drop Audio / Playlist / .wsz / .wmz Skin"),
                              contentBounds.reduced (8), juce::Justification::centred, 2);
        }

        paintStatusToast (g, contentBounds);
        return;
    }

    const auto dragId  = dockLayout_.isDraggingDeck() ? dockLayout_.getDraggingDeck() : DeckId::none;
    const auto curMainLog = dockLayout_.getDeckBounds (DeckId::main).getPosition();
    const juce::Point<float> originShiftPx = subDeckProxyActive_
        ? juce::Point<float> {
            ((float) sessionStartMainLogical_.x - (float) curMainLog.x) * sc,
            ((float) sessionStartMainLogical_.y - (float) curMainLog.y) * sc
          }
        : juce::Point<float> { 0.0f, 0.0f };

    // Draw order: stationary visible decks first, actively dragged sub-deck on top
    std::array<DeckId, 4> order { DeckId::main, DeckId::eq, DeckId::playlist, DeckId::cover };
    if (dragId != DeckId::none)
    {
        std::stable_partition (order.begin(), order.end(),
                               [dragId] (DeckId id) { return id != dragId; });
    }

    // Build RenderState lazily once if ANY visible deck renders with our HD built-in vector renderer
    // (covers both full built-in skin AND partial .wsz/.zip skins that omit eqmain.bmp / pledit.bmp!)
    bool hasVectorState = false;
    y2k::winamp::RenderState renderState;

    for (DeckId id : order)
    {
        if (! dockLayout_.isDeckVisible (id))
            continue;
        if (subDeckProxyActive_ && id == subDeckProxyDeck_)
            continue;
        const auto& ds = dockLayout_.getDeck (id);
        const auto dstPx = y2k::winamp::WinampDockLayout::toScaledPixelRect (ds.rect, sc, originShiftPx);
        if (dstPx.isEmpty() || ! g.clipRegionIntersects (dstPx))
            continue;

        if (isDeckUsingBuiltInVector (id))
        {
            if (! hasVectorState)
            {
                renderState = buildRenderState();
                hasVectorState = true;
            }

            // Exact unrounded origin so adjacent shared edges round to identical integer pixels
            const float ox = originShiftPx.x + (float) ds.rect.getX() * sc;
            const float oy = originShiftPx.y + (float) ds.rect.getY() * sc;

            if (id == DeckId::main)
            {
                y2k::winamp::WinampVectorRenderer::paintMainDeck (g, renderState, ox, oy, ds.shaded);
                if (!ds.shaded && isThemeExclusive()) paintExclusiveVis (g, ox, oy, sc);
            }
            else if (id == DeckId::eq)
            {
                y2k::winamp::WinampVectorRenderer::paintEqDeck (g, renderState, ox, oy, ds.shaded);
            }
            else if (id == DeckId::playlist)
            {
                int clampedScroll = plScrollRow_;
                y2k::winamp::WinampVectorRenderer::paintPlaylistDeck (
                    g, renderState, ox, oy,
                    ds.rect.getWidth(),
                    ds.shaded ? dockLayout_.getPlaylistNormalHeight() : ds.rect.getHeight(),
                    ds.shaded,
                    &clampedScroll);
                plScrollRow_ = clampedScroll;
            }
            else if (id == DeckId::cover)
            {
                y2k::winamp::WinampVectorRenderer::paintCoverDeck (g, renderState, ox, oy, ds.shaded);
            }
        }
        else if (skin_ != nullptr)
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (dstPx);
            const float sx = (float) dstPx.getWidth()  / (float) juce::jmax (1, ds.rect.getWidth());
            const float sy = (float) dstPx.getHeight() / (float) juce::jmax (1, ds.rect.getHeight());
            g.addTransform (juce::AffineTransform::scale (sx, sy)
                                .translated ((float) dstPx.getX(), (float) dstPx.getY()));
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);

            if (id == DeckId::main)
                paintWszMainDeck (g, ds.shaded);
            else if (id == DeckId::eq)
                paintWszEqDeck (g, ds.shaded);
            else if (id == DeckId::playlist)
                paintWszPlaylistDeck (g, ds.rect.getWidth(), ds.rect.getHeight(), ds.shaded);
        }
    }

    // Crisp magnetic contact seam highlight while actively re-docking EQ or Playlist
    // (In floating proxy mode, SubDeckDragOverlay renders the seam directly on the dragged deck.)
    if (interactionMode_ == InteractionMode::dragSubDeck && dragId != DeckId::none && ! subDeckProxyActive_)
        paintMagneticSnapSeams (g);

    // Drag-and-drop highlight clipped strictly to visible decks (never paints over L-shape cutouts)
    if (fileDragOver_)
    {
        juce::RectangleList<int> deckMask;
        for (DeckId id : order)
        {
            if (dockLayout_.isDeckVisible (id))
                deckMask.add (y2k::winamp::WinampDockLayout::toScaledPixelRect (dockLayout_.getDeckBounds (id), sc));
        }

        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (deckMask);
        g.setColour (PinkXP::sel.withAlpha (0.28f));
        g.fillRect (contentBounds);

        g.setColour (PinkXP::sel);
        for (const auto& dr : deckMask)
        {
            g.fillRect (dr.getX(), dr.getY(), dr.getWidth(), 2);
            g.fillRect (dr.getX(), dr.getBottom() - 2, dr.getWidth(), 2);
            g.fillRect (dr.getX(), dr.getY(), 2, dr.getHeight());
            g.fillRect (dr.getRight() - 2, dr.getY(), 2, dr.getHeight());
        }

        const auto mainPx = y2k::winamp::WinampDockLayout::toScaledPixelRect (
            dockLayout_.getDeckBounds (DeckId::main), sc);
        g.setColour (juce::Colours::white);
        g.setFont (y2k::winamp::WinampVectorRenderer::makeUiTextFont (11.0f, sc, false));
        g.drawFittedText (y2k::tr ("Drop Audio / Playlist / .wsz / .wmz Skin"),
                          mainPx.reduced (8), juce::Justification::centred, 2);
    }

    paintStatusToast (g, contentBounds);
}

void WinampModule::paintMagneticSnapSeams (juce::Graphics& g)
{
    const auto dragId = dockLayout_.getDraggingDeck();
    if (dragId == DeckId::none || ! dockLayout_.isDeckVisible (dragId))
        return;

    const float sc = getRenderScale();
    const auto dragLog = dockLayout_.getDeckBounds (dragId);
    const auto dragPx  = y2k::winamp::WinampDockLayout::toScaledPixelRect (dragLog, sc);
    const auto accent  = PinkXP::sel;
    const auto core    = PinkXP::selInk;

    for (DeckId otherId : { DeckId::main, DeckId::eq, DeckId::playlist, DeckId::cover })
    {
        if (otherId == dragId || ! dockLayout_.isDeckVisible (otherId))
            continue;
        const auto otherLog = dockLayout_.getDeckBounds (otherId);
        if (! y2k::winamp::WinampDockLayout::rectsShareEdge (dragLog, otherLog))
            continue;

        const auto otherPx = y2k::winamp::WinampDockLayout::toScaledPixelRect (otherLog, sc);
        if (dragLog.getRight() == otherLog.getX() || dragLog.getX() == otherLog.getRight())
        {
            const int x  = (dragLog.getRight() == otherLog.getX()) ? dragPx.getRight() : dragPx.getX();
            const int y0 = juce::jmax (dragPx.getY(), otherPx.getY());
            const int y1 = juce::jmin (dragPx.getBottom(), otherPx.getBottom());
            if (y1 > y0)
            {
                g.setColour (accent);
                g.fillRect (x - 1, y0, 3, y1 - y0);
                g.setColour (core.withAlpha (0.85f));
                g.fillRect (x, y0 + 1, 1, juce::jmax (1, y1 - y0 - 2));
            }
        }
        else if (dragLog.getBottom() == otherLog.getY() || dragLog.getY() == otherLog.getBottom())
        {
            const int y  = (dragLog.getBottom() == otherLog.getY()) ? dragPx.getBottom() : dragPx.getY();
            const int x0 = juce::jmax (dragPx.getX(), otherPx.getX());
            const int x1 = juce::jmin (dragPx.getRight(), otherPx.getRight());
            if (x1 > x0)
            {
                g.setColour (accent);
                g.fillRect (x0, y - 1, x1 - x0, 3);
                g.setColour (core.withAlpha (0.85f));
                g.fillRect (x0 + 1, y, juce::jmax (1, x1 - x0 - 2), 1);
            }
        }
    }
}

// ============================================================================
// Classic .wsz Bitmap Skin Painters (Normal + Shade + Wide/Tall Playlist Tiling)
// ============================================================================
void WinampModule::paintWszMainDeck (juce::Graphics& g, bool shaded)
{
    if (skin_ == nullptr)
        return;

    using y2k::winamp::WinampSkin;

    if (shaded)
    {
        juce::Graphics::ScopedSaveState ssShade (g);
        if (skinMaskEnabled_ && skin_->hasMainShadeRegion)
            g.reduceClipRegion (skin_->mainShadeRegionPath);

        // Classic 275x14 Main Shade Bar (titlebar.bmp)
        const bool hasShadeBg = (skin_->titlebarBmp.getHeight() >= 43 && skin_->titlebarBmp.getWidth() >= 302);
        if (hasShadeBg)
            WinampSkin::blitSprite (g, skin_->titlebarBmp, { 27, 29, 275, 14 }, { 0, 0, 275, 14 });
        else
            WinampSkin::blitSprite (g, skin_->titlebarBmp, { 27, 0, 275, 14 }, { 0, 0, 275, 14 });

        if (pressedZone_ == HitZone::mainMenu)
            WinampSkin::blitSprite (g, skin_->titlebarBmp, { 0, 9, 9, 9 }, { 6, 3, 9, 9 });
        if (pressedZone_ == HitZone::mainMin)
            WinampSkin::blitSprite (g, skin_->titlebarBmp, { 9, 9, 9, 9 }, { 244, 3, 9, 9 });
        if (skin_->titlebarBmp.getHeight() >= 36)
        {
            const int unshadeSrcX = (pressedZone_ == HitZone::mainShade) ? 9 : 0;
            WinampSkin::blitSprite (g, skin_->titlebarBmp, { unshadeSrcX, 27, 9, 9 }, { 254, 3, 9, 9 });
        }
        if (pressedZone_ == HitZone::mainClose)
            WinampSkin::blitSprite (g, skin_->titlebarBmp, { 18, 9, 9, 9 }, { 264, 3, 9, 9 });

        // Compact time digits aligned around titlebar.bmp's baked shade colon at x=144..145:
        //   '-' at x=128 (only when negative), MM at 133..142, SS at 147..156.
        //   For the subset of skins without a baked colon in titlebar.bmp, draw ':' at x=143.
        const double dur = engine_.getCurrentDurationSec();
        const double pos = isDraggingSeek_ ? (seekDragNorm_ * dur) : engine_.getCurrentPositionSec();
        const bool neg   = showRemaining_ && dur > 0.0;
        const int dispSec = neg ? (int) std::max (0.0, std::ceil (dur - pos)) : (int) std::floor (pos);
        const int mins = juce::jmin (99, dispSec / 60);
        const int secs = dispSec % 60;
        if (neg)
            skin_->drawBitmapText (g, "-", 128, 4, 1);
        skin_->drawBitmapText (g, juce::String (mins).paddedLeft ('0', 2), 133, 4, 2);
        const bool bakedShadeColon = hasShadeBg && skin_->hasBakedMainShadeColon;
        if (! bakedShadeColon)
            skin_->drawBitmapText (g, ":", 143, 4, 1);
        skin_->drawBitmapText (g, juce::String (secs).paddedLeft ('0', 2), 147, 4, 2);

        // Mini posbar at (226, 4, 17x7) + thumb L/C/R (17/20/23, 36, 3x7)
        if (skin_->titlebarBmp.getHeight() >= 43)
        {
            WinampSkin::blitSprite (g, skin_->titlebarBmp, { 0, 36, 17, 7 }, { 226, 4, 17, 7 });
            if (engine_.getTrackCount() > 0 && dur > 0.0)
            {
                const double norm = juce::jlimit (0.0, 1.0, isDraggingSeek_ ? seekDragNorm_ : (pos / dur));
                const int thumbSrcX = (norm < 0.33) ? 17 : (norm < 0.67 ? 20 : 23);
                const int thumbX    = 226 + (int) std::lround (norm * 14.0);
                WinampSkin::blitSprite (g, skin_->titlebarBmp, { thumbSrcX, 36, 3, 7 }, { thumbX, 4, 3, 7 });
            }
        }
        return;
    }

    juce::Graphics::ScopedSaveState ss (g);
    if (skinMaskEnabled_ && skin_->hasMainRegion)
        g.reduceClipRegion (skin_->mainRegionPath);

    // 1) Main chassis background
    WinampSkin::blitSprite (g, skin_->mainBmp, { 0, 0, 275, 116 }, { 0, 0, 275, 116 });

    // 2) Active titlebar + pressed-state mini buttons
    WinampSkin::blitSprite (g, skin_->titlebarBmp, { 27, 0, 275, 14 }, { 0, 0, 275, 14 });
    if (pressedZone_ == HitZone::mainMenu)
        WinampSkin::blitSprite (g, skin_->titlebarBmp, { 0, 9, 9, 9 }, { 6, 3, 9, 9 });
    if (pressedZone_ == HitZone::mainMin)
        WinampSkin::blitSprite (g, skin_->titlebarBmp, { 9, 9, 9, 9 }, { 244, 3, 9, 9 });
    if (pressedZone_ == HitZone::mainShade)
        WinampSkin::blitSprite (g, skin_->titlebarBmp, { 9, 18, 9, 9 }, { 254, 3, 9, 9 });
    if (pressedZone_ == HitZone::mainClose)
        WinampSkin::blitSprite (g, skin_->titlebarBmp, { 18, 9, 9, 9 }, { 264, 3, 9, 9 });

    // Crisp .wsz-tinted ART toggle pill in titlebar (216, 2, 26x10) so Cover deck is 1-click on classic skins too
    {
        const bool coverOn = dockLayout_.isDeckVisible (DeckId::cover);
        const auto artBg = coverOn ? skin_->pleditColors.selectedBg : skin_->pleditColors.normalBg;
        const auto artFg = coverOn ? skin_->pleditColors.current    : skin_->pleditColors.normal;
        g.setColour (artBg);
        g.fillRect (216, 2, 26, 10);
        g.setColour (artFg);
        g.drawRect (216, 2, 26, 10, 1);
        skin_->drawBitmapText (g, "ART", 221, 4, 3);
    }

    // Clutterbar (10, 22, 8x43) with classic pressed O/A/I/D/V states from titlebar.bmp (y=44)
    if (skin_->titlebarBmp.getWidth() >= 312)
    {
        const auto clutterSrc = computeClassicClutterbarSrcRect (
            pressedZone_, skin_->titlebarBmp.getWidth(), skin_->titlebarBmp.getHeight());
        WinampSkin::blitSprite (g, skin_->titlebarBmp, clutterSrc, { 10, 22, 8, 43 });
    }

    // 3) Play/Pause/Stop LED (24, 28, 9x9) + classic 3x9 working/buffering LED (36/39, 0, 3x9)
    int playIconX = 18;
    const auto effState = engine_.getPlayState();
    if (effState == y2k::winamp::PlayState::playing)     playIconX = 0;
    else if (effState == y2k::winamp::PlayState::paused) playIconX = 9;
    WinampSkin::blitSprite (g, skin_->playpausBmp, { playIconX, 0, 9, 9 }, { 24, 28, 9, 9 });
    {
        const auto rs = hasRadioTelemetryOverride_ ? radioTelemetryOverride_.status : engine_.getRadioStatus();
        const auto workSrc = computeClassicPlayPausWorkLedSrcRect (effState, rs, skin_->playpausBmp.getWidth());
        if (! workSrc.isEmpty() && skin_->hasDistinctWorkLedGreen)
            WinampSkin::blitSprite (g, skin_->playpausBmp, workSrc, { 24, 28, 3, 9 });
    }

    // 4) Time display digits (MM:SS)
    const bool stopped = (effState == y2k::winamp::PlayState::stopped);
    const double dur   = engine_.getCurrentDurationSec();
    const double pos   = isDraggingSeek_ ? (seekDragNorm_ * dur) : engine_.getCurrentPositionSec();
    const bool neg     = showRemaining_ && dur > 0.0;
    const int dispSec  = neg ? (int) std::max (0.0, std::ceil (dur - pos)) : (int) std::floor (pos);
    skin_->drawTimeDigits (g, dispSec, neg, stopped && engine_.getTrackCount() == 0);

    // 5) Mini Visualizer & Marquee
    paintWszMiniVisualizer (g);
    paintWszMarqueeText (g);

    // 7) Bitrate & Sample Rate
    if (const auto* tr = engine_.getCurrentTrack())
    {
        if (tr->bitrateKbps > 0)
            skin_->drawBitmapText (g, juce::String (juce::jmin (999, tr->bitrateKbps)).paddedLeft (' ', 3), 111, 43, 3);
        if (tr->sampleRateHz > 0)
            skin_->drawBitmapText (g, juce::String (tr->sampleRateHz / 1000).paddedLeft (' ', 2), 156, 43, 2);
    }

    // 8) Mono (left: 212,41 27x12) & Stereo (right: 239,41 29x12) indicators
    //    Per Winamp 2.x / Webamp spec, monoster.bmp stores STEREO at x=0 (29x12) and MONO at x=29 (27x12),
    //    while on main.bmp MONO sits on the left and STEREO on the right.
    const auto* tr = engine_.getCurrentTrack();
    const bool isStereo = (tr != nullptr && tr->numChannels >= 2);
    const bool isMono   = (tr != nullptr && tr->numChannels == 1);
    const auto ms = computeClassicMonosterSprites (isMono, isStereo);
    WinampSkin::blitSprite (g, skin_->monosterBmp, ms.monoSrc,   ms.monoDst);
    WinampSkin::blitSprite (g, skin_->monosterBmp, ms.stereoSrc, ms.stereoDst);

    // 9) Volume Slider
    {
        const float vol = engine_.getVolume();
        const int frame = juce::jlimit (0, 27, (int) std::lround (vol * 27.0f));
        WinampSkin::blitSprite (g, skin_->volumeBmp, { 0, frame * 15, 68, 13 }, { 107, 57, 68, 13 });
        if (skin_->volumeBmp.getHeight() >= 428)
        {
            const int thumbX = 107 + (int) std::lround (vol * 54.0f);
            const int srcX   = (pressedZone_ == HitZone::mainVolume) ? 0 : 15;
            WinampSkin::blitSprite (g, skin_->volumeBmp, { srcX, 422, 14, 11 }, { thumbX, 58, 14, 11 });
        }
    }

    // 10) Balance Slider
    {
        const float bal = engine_.getBalance();
        const int frame = juce::jlimit (0, 27, (int) std::lround (std::abs (bal) * 27.0f));
        WinampSkin::blitSprite (g, skin_->balanceBmp, { 9, frame * 15, 38, 13 }, { 177, 57, 38, 13 });
        if (skin_->balanceBmp.getHeight() >= 428)
        {
            const int thumbX = 177 + (int) std::lround ((bal * 0.5f + 0.5f) * 24.0f);
            const int srcX   = (pressedZone_ == HitZone::mainBalance) ? 0 : 15;
            WinampSkin::blitSprite (g, skin_->balanceBmp, { srcX, 422, 14, 11 }, { thumbX, 58, 14, 11 });
        }
    }

    // 11) EQ & PL Toggle Buttons
    const bool showEq = dockLayout_.isDeckVisible (DeckId::eq);
    const bool showPl = dockLayout_.isDeckVisible (DeckId::playlist);
    WinampSkin::blitSprite (g, skin_->shufrepBmp,
                            { pressedZone_ == HitZone::mainEqToggle ? 46 : 0, showEq ? 73 : 61, 23, 12 },
                            { 219, 58, 23, 12 });
    WinampSkin::blitSprite (g, skin_->shufrepBmp,
                            { pressedZone_ == HitZone::mainPlToggle ? 69 : 23, showPl ? 73 : 61, 23, 12 },
                            { 242, 58, 23, 12 });

    // 12) Seek Position Bar
    WinampSkin::blitSprite (g, skin_->posbarBmp, { 0, 0, 248, 10 }, { 16, 72, 248, 10 });
    if (engine_.getTrackCount() > 0 && dur > 0.0)
    {
        const double norm = isDraggingSeek_ ? seekDragNorm_ : juce::jlimit (0.0, 1.0, pos / dur);
        const int thumbX  = 16 + (int) std::lround (juce::jlimit (0.0, 1.0, norm) * (248.0 - 29.0));
        const int srcX    = isDraggingSeek_ ? 278 : 248;
        WinampSkin::blitSprite (g, skin_->posbarBmp, { srcX, 0, 29, 10 }, { thumbX, 72, 29, 10 });
    }

    // 13) Transport Buttons
    auto drawCBtn = [&] (HitZone z, int sx, int dx, int dy, int w, int h)
    {
        const int sy = (pressedZone_ == z) ? h : 0;
        WinampSkin::blitSprite (g, skin_->cbuttonsBmp, { sx, sy, w, h }, { dx, dy, w, h });
    };
    drawCBtn (HitZone::btnPrev,  0,   16,  88, 23, 18);
    drawCBtn (HitZone::btnPlay,  23,  39,  88, 23, 18);
    drawCBtn (HitZone::btnPause, 46,  62,  88, 23, 18);
    drawCBtn (HitZone::btnStop,  69,  85,  88, 23, 18);
    drawCBtn (HitZone::btnNext,  92,  108, 88, 22, 18);
    drawCBtn (HitZone::btnEject, 114, 136, 89, 22, 16);

    // 14) Shuffle & Repeat
    const int shufY = (engine_.isShuffle() ? 30 : 0) + (pressedZone_ == HitZone::btnShuffle ? 15 : 0);
    const int repY  = (engine_.isRepeat()  ? 30 : 0) + (pressedZone_ == HitZone::btnRepeat  ? 15 : 0);
    WinampSkin::blitSprite (g, skin_->shufrepBmp, { 28, shufY, 47, 15 }, { 164, 89, 47, 15 });
    WinampSkin::blitSprite (g, skin_->shufrepBmp, { 0,  repY,  28, 15 }, { 210, 89, 28, 15 });
}

void WinampModule::selectVisualizer (int choice)
{
    if (choice == (isThemeExclusive() ? 3 : (int) visMode_)) return;
    beginUndoGesture();
    setThemeExclusive (choice == 3);
    if (choice != 3) visMode_ = static_cast<VisMode> (choice);
    static constexpr const char* label[] = { "VIS: SPECTRUM", "VIS: OSCILLOSCOPE", "VIS: OFF", "VIS: THEME EXCLUSIVE" };
    setMarqueeStatus (label[choice]);
    commitInlineLayoutChange (y2k::tr ("Mini Visualizer"));
}

void WinampModule::paintExclusiveVis (juce::Graphics& g, float x, float y, float scale) const
{
    y2k::exclusive::deck (g, {x+24.f*scale, y+43.f*scale, 76.f*scale, 16.f*scale},
                          deckBars_, visPeaks_, visualizerRamp (*this), true, deckPhase_);
}

void WinampModule::paintWszMiniVisualizer (juce::Graphics& g)
{
    if (isThemeExclusive()) return paintExclusiveVis (g, 0.f, 0.f, 1.f);
    const juce::Rectangle<int> vr (24, 43, 76, 16);
    auto vc = skin_->visColors;

    if (skin_->visBgDotImg.isValid())
    {
        g.drawImageAt (skin_->visBgDotImg, vr.getX(), vr.getY());
    }
    else
    {
        g.setColour (vc[0]);
        g.fillRect (vr);
        g.setColour (vc[1]);
        for (int y = vr.getY() + 1; y < vr.getBottom(); y += 2)
            for (int x = vr.getX() + 1; x < vr.getRight(); x += 2)
                g.fillRect (x, y, 1, 1);
    }

    if (visMode_ == VisMode::off)
        return;

    const auto ramp = visualizerRamp (*this);
    if (! ramp.front().isTransparent())
    {
        for (size_t i = 0; i < ramp.size(); ++i)
            vc[17 - i] = PinkXP::Craft::readableAccentOn (ramp[i], vc[0], 2.9f);
        for (size_t i = 0; i < 5; ++i)
            vc[18 + i] = PinkXP::Craft::readableAccentOn (ramp[6 + 2 * i], vc[0], 4.2f);
        vc[23] = PinkXP::Craft::readableAccentOn (ramp.back(), vc[0], 4.5f);
    }

    if (visMode_ == VisMode::spectrum)
    {
        for (int b = 0; b < 19; ++b)
        {
            const int bx = vr.getX() + b * 4;
            const int h  = juce::jlimit (0, 16, (int) std::lround (visBars_[(size_t) b] * 16.0f));
            for (int row = 0; row < h; ++row)
            {
                const int colorIdx = juce::jlimit (2, 17, 17 - row);
                g.setColour (vc[(size_t) colorIdx]);
                g.fillRect (bx, vr.getBottom() - 1 - row, 3, 1);
            }

            const int ph = juce::jlimit (0, 15, (int) std::lround (visPeaks_[(size_t) b] * 15.0f));
            if (ph > 0 || visPeaks_[(size_t) b] > 0.02f)
            {
                g.setColour (vc[23]);
                g.fillRect (bx, vr.getBottom() - 1 - ph, 3, 1);
            }
        }
    }
    else if (visMode_ == VisMode::oscilloscope)
    {
        int prevY = vr.getY() + 8;
        for (int x = 0; x < 76; ++x)
        {
            const float s = juce::jlimit (-1.0f, 1.0f, visScope_[(size_t) x]);
            const int cy = vr.getY() + juce::jlimit (0, 15, (int) std::lround ((0.5f - s * 0.48f) * 15.0f));
            const int y0 = (x == 0) ? cy : juce::jmin (prevY, cy);
            const int y1 = (x == 0) ? cy : juce::jmax (prevY, cy);
            for (int py = y0; py <= y1; ++py)
            {
                const int dist = std::abs (py - (vr.getY() + 8));
                const int ci   = juce::jlimit (18, 22, 18 + (dist * 4) / 8);
                g.setColour (vc[(size_t) ci]);
                g.fillRect (vr.getX() + x, py, 1, 1);
            }
            prevY = cy;
        }
    }
}

void WinampModule::paintWszMarqueeText (juce::Graphics& g)
{
    const juce::Rectangle<int> mr (111, 25, 154, 10);
    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (mr);

    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    juce::String text;
    bool allowScroll = true;

    if (now < transientMarqueeUntilSec_ && transientMarquee_.isNotEmpty())
    {
        text = transientMarquee_;
        allowScroll = false;
    }
    else if (isActivelyFollowingSystemMedia() && buildFollowSystemMarqueeText().isNotEmpty())
    {
        text = buildFollowSystemMarqueeText();
    }
    else if (const auto* tr = engine_.getCurrentTrack())
    {
        if (tr->isStream())
        {
            const auto rmeta = hasRadioTelemetryOverride_ ? radioTelemetryOverride_ : engine_.getRadioMetadata();
            juce::String prefix;
            if (rmeta.status == y2k::winamp::RadioStreamStatus::connecting)
            {
                prefix = "[CONNECTING...] ";
            }
            else if (rmeta.status == y2k::winamp::RadioStreamStatus::buffering)
            {
                const int pct = juce::jlimit (0, 99, (int) std::lround (rmeta.bufferProgress01 * 100.0f));
                prefix = rmeta.downloadSpeedKBps >= 0.05f
                             ? ("[BUF " + juce::String (pct) + "% | " + juce::String (rmeta.downloadSpeedKBps, 1) + " KB/s] ")
                             : ("[BUF " + juce::String (pct) + "%] ");
            }
            else if (engine_.getPlayState() == y2k::winamp::PlayState::playing || rmeta.status == y2k::winamp::RadioStreamStatus::playing)
            {
                prefix = rmeta.downloadSpeedKBps >= 0.05f
                             ? ("[LIVE " + juce::String (rmeta.downloadSpeedKBps, 1) + " KB/s] ")
                             : "[LIVE] ";
            }

            const auto live = hasRadioTelemetryOverride_ ? rmeta.liveTitle : engine_.getCurrentStreamLiveTitle();
            text = live.isNotEmpty()
                       ? (prefix + live + " (" + tr->displayTitle + ")")
                       : (prefix + tr->displayTitle);
        }
        else
        {
            text = juce::String (engine_.getCurrentIndex() + 1) + ". " + tr->displayTitle;
            if (tr->durationSec > 0.0)
                text += " (" + formatDurationMinSec (tr->durationSec) + ")";
        }
    }
    else
    {
        text = "Y2K AMP  -  DROP AUDIO / .M3U / .PLS / .WSZ  ***  ";
    }

    if (isPureAscii (text))
    {
        const int maxVisibleChars = 30;
        if (! allowScroll || text.length() <= maxVisibleChars)
        {
            skin_->drawBitmapText (g, text, 111, 27, maxVisibleChars);
        }
        else
        {
            const juce::String loopStr = text + "   ***   ";
            const int loopPx = loopStr.length() * 5;
            const int offsetPx = ((int) std::floor (marqueeScrollPx_)) % juce::jmax (1, loopPx);
            const juce::String doubled = loopStr + loopStr;
            const int startChar = offsetPx / 5;
            const int subPx     = offsetPx % 5;
            skin_->drawBitmapText (g, doubled.substring (startChar), 111 - subPx, 27, maxVisibleChars + 2);
        }
    }
    else
    {
        const auto fg = skin_->textBmpFgColour;
        const auto font = y2k::winamp::WinampVectorRenderer::makeUiTextFont (9.0f, 1.0f, false);
        g.setColour (fg);
        g.setFont (font);

        const int textW = juce::jmax (1, (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, text)));
        if (! allowScroll || textW <= mr.getWidth())
        {
            g.drawText (text, mr, juce::Justification::centredLeft, false);
        }
        else
        {
            const juce::String loopStr = text + "   ***   ";
            const int loopW = juce::jmax (1, (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, loopStr)));
            const int off   = ((int) std::floor (marqueeScrollPx_)) % loopW;
            g.drawText (loopStr, mr.getX() - off, mr.getY(), loopW + 16, mr.getHeight(), juce::Justification::centredLeft, false);
            g.drawText (loopStr, mr.getX() - off + loopW, mr.getY(), loopW + 16, mr.getHeight(), juce::Justification::centredLeft, false);
        }
    }
}

void WinampModule::paintWszEqDeck (juce::Graphics& g, bool shaded)
{
    if (skin_ == nullptr)
        return;

    using y2k::winamp::WinampSkin;

    if (shaded)
    {
        juce::Graphics::ScopedSaveState ssShade (g);
        if (skinMaskEnabled_ && skin_->hasEqShadeRegion)
            g.reduceClipRegion (skin_->eqShadeRegionPath);

        // Classic 275x14 EQ Shade Bar (uses eqmain.bmp titlebar + crisp mini vol/bal/ON overlay)
        WinampSkin::blitSprite (g, skin_->eqmainBmp, { 0, 134, 275, 14 }, { 0, 0, 275, 14 });

        // Mini Volume track (61, 4, 97x7)
        const auto wellBg = skin_->visColors[0];
        const auto hiCol  = skin_->visColors[10];
        const auto pkCol  = skin_->visColors[23];

        g.setColour (wellBg);
        g.fillRect (61, 4, 97, 7);
        const float vol = engine_.getVolume();
        g.setColour (hiCol);
        g.fillRect (62, 6, juce::jmax (1, (int) std::lround (vol * 95.0f)), 3);
        const int volThumbX = 61 + (int) std::lround (vol * 93.0f);
        g.setColour (pressedZone_ == HitZone::eqShadeVol ? pkCol : juce::Colours::white);
        g.fillRect (volThumbX, 4, 4, 7);

        // Mini Balance track (164, 4, 43x7)
        g.setColour (wellBg);
        g.fillRect (164, 4, 43, 7);
        const float bal = engine_.getBalance();
        const int balThumbX = 164 + (int) std::lround ((bal * 0.5f + 0.5f) * 39.0f);
        g.setColour (pressedZone_ == HitZone::eqShadeBal ? pkCol : juce::Colours::white);
        g.fillRect (balThumbX, 4, 4, 7);

        // Compact EQ ON badge (212, 3, 36x8) — show localized "EQ N/A" when following system audio
        const bool eqUnavailShade = isActivelyFollowingSystemMedia();
        g.setColour (wellBg);
        g.fillRect (212, 3, 36, 8);
        if (eqUnavailShade)
        {
            g.setColour (pkCol);
            g.drawRect (212, 3, 36, 8, 1);
            g.setFont (PinkXP::getNoteFont (6.6f, juce::Font::bold));
            g.drawFittedText (y2k::tr ("EQ N/A"), juce::Rectangle<int> (213, 3, 34, 8),
                              juce::Justification::centred, 1, 0.70f);
        }
        else
        {
            g.setColour (engine_.isEqEnabled() ? hiCol : skin_->visColors[1].brighter (0.35f));
            g.fillRect (214, 5, 4, 4);
            skin_->drawBitmapText (g, engine_.isEqEnabled() ? "ON" : "OFF", 221, 4, 3);
        }

        if (pressedZone_ == HitZone::eqClose)
            WinampSkin::blitSprite (g, skin_->eqmainBmp, { 0, 125, 9, 9 }, { 264, 3, 9, 9 });
        return;
    }

    juce::Graphics::ScopedSaveState ss (g);
    if (skinMaskEnabled_ && skin_->hasEqRegion)
        g.reduceClipRegion (skin_->eqRegionPath);

    // 1) EQ backdrop & active titlebar
    WinampSkin::blitSprite (g, skin_->eqmainBmp, { 0, 0,   275, 116 }, { 0, 0, 275, 116 });
    WinampSkin::blitSprite (g, skin_->eqmainBmp, { 0, 134, 275, 14  }, { 0, 0, 275, 14 });
    if (pressedZone_ == HitZone::eqClose)
        WinampSkin::blitSprite (g, skin_->eqmainBmp, { 0, 125, 9, 9 }, { 264, 3, 9, 9 });

    // 2) ON / AUTO / PRESETS buttons
    const bool eqOn   = engine_.isEqEnabled();
    const bool eqAuto = engine_.isEqAuto();
    const int onSrcX   = (eqOn   ? 69 : 10) + (pressedZone_ == HitZone::eqOn   ? 118 : 0);
    const int autoSrcX = (eqAuto ? 94 : 35) + (pressedZone_ == HitZone::eqAuto ? 118 : 0);
    WinampSkin::blitSprite (g, skin_->eqmainBmp, { onSrcX,   119, 25, 12 }, { 14, 18, 25, 12 });
    WinampSkin::blitSprite (g, skin_->eqmainBmp, { autoSrcX, 119, 33, 12 }, { 39, 18, 33, 12 });
    WinampSkin::blitSprite (g, skin_->eqmainBmp,
                            { 224, pressedZone_ == HitZone::eqPresets ? 176 : 164, 44, 12 },
                            { 217, 18, 44, 12 });

    // 3) Mini EQ frequency curve graph (86, 17, 113x19)
    if (skin_->eqmainBmp.getHeight() >= 313)
        WinampSkin::blitSprite (g, skin_->eqmainBmp, { 0, 294, 113, 19 }, { 86, 17, 113, 19 });
    else
    {
        g.setColour (skin_->visColors[0]);
        g.fillRect (86, 17, 113, 19);
    }

    {
        const float preNorm = juce::jlimit (0.0f, 1.0f, (engine_.getPreampDb() + 12.0f) / 24.0f);
        const int py = 17 + (int) std::lround ((1.0f - preNorm) * 18.0f);
        if (skin_->eqmainBmp.getHeight() >= 315)
            WinampSkin::blitSprite (g, skin_->eqmainBmp, { 0, 314, 113, 1 }, { 86, py, 113, 1 });
        else
        {
            g.setColour (skin_->visColors[23].withAlpha (0.7f));
            g.fillRect (86, py, 113, 1);
        }
    }

    std::array<float, 113> curve {};
    y2k::winamp::sampleEqGraphCurve (engine_.getPreampDb(), engine_.getAllEqBandsDb(), eqOn, curve.data(), 113);
    int prevCy = 26;
    for (int x = 0; x < 113; ++x)
    {
        const int cy = 17 + juce::jlimit (0, 18, (int) std::lround ((0.5f - curve[(size_t) x] * 0.48f) * 18.0f));
        const int y0 = (x == 0) ? cy : juce::jmin (prevCy, cy);
        const int y1 = (x == 0) ? cy : juce::jmax (prevCy, cy);
        for (int py = y0; py <= y1; ++py)
        {
            const int row = juce::jlimit (0, 18, py - 17);
            g.setColour (eqOn ? skin_->eqSplineColorsOn[(size_t) row] : skin_->eqSplineColorOff);
            g.fillRect (86 + x, py, 1, 1);
        }
        if (y1 == y0 && cy + 1 < 36)
        {
            const int row = juce::jlimit (0, 18, (cy + 1) - 17);
            g.setColour (eqOn ? skin_->eqSplineColorsOn[(size_t) row] : skin_->eqSplineColorOff);
            g.fillRect (86 + x, cy + 1, 1, 1);
        }
        prevCy = cy;
    }

    // 4) Preamp + 10 frequency sliders
    auto drawEqSlider = [&] (int destX, float db, HitZone zone)
    {
        const int frame = eqSliderFrameFromDb (db);
        const int col   = frame % 14;
        const int row   = frame / 14;
        const int sx    = 13 + col * 15;
        const int sy    = (row == 0) ? 164 : 229;
        WinampSkin::blitSprite (g, skin_->eqmainBmp, { sx, sy, 14, 63 }, { destX, 38, 14, 63 });

        const int thumbY    = y2k::winamp::WinampVectorRenderer::eqThumbYFromDb (db);
        const int thumbSrcY = (pressedZone_ == zone) ? 176 : 164;
        WinampSkin::blitSprite (g, skin_->eqmainBmp, { 0, thumbSrcY, 11, 11 }, { destX + 1, thumbY, 11, 11 });
    };

    drawEqSlider (21, engine_.getPreampDb(), HitZone::eqPreamp);
    for (int i = 0; i < y2k::winamp::kEqBandCount; ++i)
        drawEqSlider (78 + i * 18, engine_.getEqBandDb (i), (HitZone) ((int) HitZone::eqBand0 + i));

    if (isActivelyFollowingSystemMedia())
    {
        // Dim EQ sliders subtly and show crisp hard-bordered "SYS AUDIO: EQ N/A" banner over the EQ graph
        g.setColour (juce::Colours::black.withAlpha (0.44f));
        g.fillRect (18, 36, 244, 67);

        const juce::Rectangle<int> bannerRc (86, 17, 113, 19);
        g.setColour (skin_->visColors[0].withAlpha (0.92f));
        g.fillRect (bannerRc);
        g.setColour (skin_->visColors[23]);
        g.drawRect (bannerRc, 1);
        g.setFont (PinkXP::getNoteFont (7.4f, juce::Font::bold));
        g.drawFittedText (y2k::tr ("SYS AUDIO: EQ N/A"), bannerRc.reduced (2, 1),
                          juce::Justification::centred, 1, 0.70f);
    }
}

void WinampModule::paintWszPlaylistDeck (juce::Graphics& g, int logicalW, int logicalH, bool shaded)
{
    if (skin_ == nullptr)
        return;

    using y2k::winamp::WinampSkin;

    const int W = juce::jmax (y2k::winamp::kPlMinWidth, logicalW);
    const auto& pl = skin_->pleditBmp;

    if (shaded)
    {
        // Classic Wx14 Playlist Shade Bar (pledit.bmp)
        const bool hasShadeSprites = (pl.getWidth() >= 149 && pl.getHeight() >= 71);
        if (hasShadeSprites)
        {
            WinampSkin::blitSprite (g, pl, { 72, 42, 25, 14 }, { 0, 0, 25, 14 });
            for (int x = 25; x < W - 50; x += 25)
            {
                const int sw = juce::jmin (25, (W - 50) - x);
                WinampSkin::blitSprite (g, pl, { 72, 57, sw, 14 }, { x, 0, sw, 14 });
            }
            WinampSkin::blitSprite (g, pl, { 99, 42, 50, 14 }, { W - 50, 0, 50, 14 });
            if (pressedZone_ == HitZone::plShade && pl.getWidth() >= 159 && pl.getHeight() >= 51)
                WinampSkin::blitSprite (g, pl, { 150, 42, 9, 9 }, { W - 21, 3, 9, 9 });
            if (pressedZone_ == HitZone::plClose && pl.getWidth() >= 61 && pl.getHeight() >= 51)
                WinampSkin::blitSprite (g, pl, { 52, 42, 9, 9 }, { W - 11, 3, 9, 9 });
        }
        else
        {
            g.setColour (skin_->pleditColors.normalBg);
            g.fillRect (0, 0, W, 14);
        }

        // Track title + mini duration readout
        const auto* cur = engine_.getCurrentTrack();
        const juce::String title = (cur != nullptr)
            ? (cur->isStream()
                   ? ("[LIVE] " + (engine_.getCurrentStreamLiveTitle().isNotEmpty()
                                       ? engine_.getCurrentStreamLiveTitle()
                                       : cur->displayTitle))
                   : (juce::String (engine_.getCurrentIndex() + 1) + ". " + cur->displayTitle))
            : juce::String ("PLAYLIST");
        g.setColour (skin_->pleditColors.normal);
        g.setFont (y2k::winamp::WinampVectorRenderer::makeUiTextFont (9.0f, 1.0f, false));
        g.drawText (title, 5, 1, juce::jmax (10, W - 70), 12, juce::Justification::centredLeft, true);

        const juce::String durStr = formatDurationMinSec (engine_.getCurrentPositionSec());
        g.setColour (skin_->pleditColors.current);
        g.drawText (durStr, W - 62, 1, 30, 12, juce::Justification::centredRight, false);
        return;
    }

    const int H = juce::jmax (y2k::winamp::kPlMinHeight, logicalH);

    // 1) Top titlebar (height 20): Left (0,0,25,20), Center (26,0,100,20), Right (153,0,25,20),
    //    tiled seamlessly with (127,0,25,20) across [25..tx) and [tx+100..W-25)
    const int tx = (W - 100) / 2;
    WinampSkin::blitSprite (g, pl, { 0, 0, 25, 20 }, { 0, 0, 25, 20 });
    for (int x = 25; x < tx; x += 25)
    {
        const int sw = juce::jmin (25, tx - x);
        WinampSkin::blitSprite (g, pl, { 127, 0, sw, 20 }, { x, 0, sw, 20 });
    }
    WinampSkin::blitSprite (g, pl, { 26, 0, 100, 20 }, { tx, 0, 100, 20 });
    {
        int rx = tx + 100;
        const int rightEnd = W - 25;
        const int rem = (tx - 25) % 25;
        if (rem > 0 && rx < rightEnd)
        {
            const int firstW = juce::jmin (25 - rem, rightEnd - rx);
            WinampSkin::blitSprite (g, pl, { 127 + rem, 0, firstW, 20 }, { rx, 0, firstW, 20 });
            rx += firstW;
        }
        for (; rx < rightEnd; rx += 25)
        {
            const int sw = juce::jmin (25, rightEnd - rx);
            WinampSkin::blitSprite (g, pl, { 127, 0, sw, 20 }, { rx, 0, sw, 20 });
        }
    }
    WinampSkin::blitSprite (g, pl, { 153, 0, 25, 20 }, { W - 25, 0, 25, 20 });

    if (pressedZone_ == HitZone::plClose && pl.getHeight() >= 51)
        WinampSkin::blitSprite (g, pl, { 52, 42, 9, 9 }, { W - 11, 3, 9, 9 });
    if (pressedZone_ == HitZone::plShade && pl.getHeight() >= 51)
        WinampSkin::blitSprite (g, pl, { 62, 42, 9, 9 }, { W - 21, 3, 9, 9 });

    // 2) Side borders (y = 20 .. H - 38)
    const int midBottom = H - 38;
    for (int y = 20; y < midBottom; y += 29)
    {
        const int sliceH = juce::jmin (29, midBottom - y);
        WinampSkin::blitSprite (g, pl, { 0,  42, 12, sliceH }, { 0,      y, 12, sliceH });
        WinampSkin::blitSprite (g, pl, { 31, 42, 20, sliceH }, { W - 20, y, 20, sliceH });
    }

    // 3) Bottom bar (height 38): Left (0,72,125,38), middle tile (179,0,25,38),
    //    optional wide vis panel (205,0,75,38) at W-225 when W>=350, Right (126,72,150,38) at W-150
    WinampSkin::blitSprite (g, pl, { 0, 72, 125, 38 }, { 0, midBottom, 125, 38 });
    if (W > 275)
    {
        int fillEnd = W - 150;
        if (W >= 350 && pl.getWidth() >= 280)
        {
            WinampSkin::blitSprite (g, pl, { 205, 0, 75, 38 }, { W - 225, midBottom, 75, 38 });
            fillEnd = W - 225;
        }
        for (int x = 125; x < fillEnd; x += 25)
        {
            const int sw = juce::jmin (25, fillEnd - x);
            WinampSkin::blitSprite (g, pl, { 179, 0, sw, 38 }, { x, midBottom, sw, 38 });
        }
    }
    WinampSkin::blitSprite (g, pl, { 126, 72, 150, 38 }, { W - 150, midBottom, 150, 38 });

    // 4) Playlist content area
    const juce::Rectangle<int> listRect (12, 20, W - 32, juce::jmax (1, midBottom - 20));
    g.setColour (skin_->pleditColors.normalBg);
    g.fillRect (listRect);

    const int visibleRows = juce::jmax (1, listRect.getHeight() / y2k::winamp::kPlRowHeight);
    const int count       = engine_.getTrackCount();
    const int maxScroll   = juce::jmax (0, count - visibleRows);
    plScrollRow_          = juce::jlimit (0, maxScroll, plScrollRow_);

    // Scrollbar thumb anchored at x = W - 15
    {
        const int trackH = juce::jmax (0, listRect.getHeight() - 18);
        const float ratio = (maxScroll > 0) ? ((float) plScrollRow_ / (float) maxScroll) : 0.0f;
        const int thumbY  = 20 + (int) std::lround (ratio * (float) trackH);
        const int thumbX  = (pressedZone_ == HitZone::plScrollbar) ? 61 : 52;
        WinampSkin::blitSprite (g, pl, { thumbX, 53, 8, 18 }, { W - 15, thumbY, 8, 18 });
    }

    // Track rows
    {
        juce::Graphics::ScopedSaveState listClip (g);
        g.reduceClipRegion (listRect);
        const bool nonEn = ! y2k::i18n::isSourceLanguage();
        const auto rowFont = y2k::winamp::WinampVectorRenderer::makeUiTextFont (9.5f, 1.0f, false);
        g.setFont (rowFont);

        if (count == 0)
        {
            g.setColour (skin_->pleditColors.normal.withAlpha (0.78f));
            const auto hint = y2k::tr ("Drop MP3 / FLAC / WAV / .wsz here\nClick EJECT or ADD to load tracks");
            juce::StringArray hintLines;
            hintLines.addLines (hint);
            hintLines.removeEmptyStrings();

            const auto box = listRect.reduced (6, 3);
            const int numLines = juce::jmax (1, hintLines.size());
            const int lineH = juce::jmax ((int) std::ceil (rowFont.getHeight() * 1.15f),
                                          juce::jmin (box.getHeight() / numLines, 14));
            int y = box.getY() + juce::jmax (0, (box.getHeight() - lineH * numLines) / 2);
            for (const auto& line : hintLines)
            {
                auto lf = rowFont;
                const float lw = juce::GlyphArrangement::getStringWidth (lf, line);
                if (lw > (float) box.getWidth() && lw > 1.0f)
                    lf = lf.withHeight (juce::jmax (nonEn ? 9.5f : 7.5f, lf.getHeight() * ((float) box.getWidth() / lw)));
                g.setFont (lf);
                g.drawText (line, box.getX(), y, box.getWidth(), lineH, juce::Justification::centred, true);
                y += lineH;
            }
        }
        else
        {
            const int curIdx = engine_.getCurrentIndex();
            for (int r = 0; r < visibleRows; ++r)
            {
                const int idx = plScrollRow_ + r;
                if (idx >= count)
                    break;

                const auto* tr = engine_.getTrack (idx);
                if (tr == nullptr)
                    continue;

                const juce::Rectangle<int> rowRect (listRect.getX(),
                                                    listRect.getY() + r * y2k::winamp::kPlRowHeight,
                                                    listRect.getWidth(),
                                                    y2k::winamp::kPlRowHeight);

                if (idx == selectedTrackIdx_)
                {
                    g.setColour (skin_->pleditColors.selectedBg);
                    g.fillRect (rowRect);
                }

                const bool isSys = tr->isSystemFollow();
                g.setColour ((idx == curIdx || (isSys && isActivelyFollowingSystemMedia()))
                                 ? skin_->pleditColors.current
                                 : skin_->pleditColors.normal);
                const juce::String durStr = isSys
                                                ? y2k::tr ("[SYS]").trimCharactersAtStart ("[").trimCharactersAtEnd ("]")
                                                : (tr->isStream()
                                                       ? juce::String ("LIVE")
                                                       : ((tr->durationSec > 0.0) ? formatDurationMinSec (tr->durationSec) : juce::String()));
                const int durW = durStr.isNotEmpty() ? 32 : 0;

                const juce::String label = isSys
                                               ? buildSystemFollowPlaylistRowText()
                                               : (juce::String (idx + 1) + ". " + tr->displayTitle);
                g.drawText (label, rowRect.getX() + 3, rowRect.getY(),
                            rowRect.getWidth() - durW - 6, rowRect.getHeight(),
                            juce::Justification::centredLeft, true);

                if (durW > 0)
                {
                    g.drawText (durStr, rowRect.getRight() - durW - 2, rowRect.getY(),
                                durW, rowRect.getHeight(),
                                juce::Justification::centredRight, false);
                }
            }
        }
    }

    // Right-anchored total time & mini elapsed time readouts
    {
        const int rx = W - 150;
        double totalDur = 0.0;
        for (const auto& t : engine_.getTracks())
            if (t.durationSec > 0.0)
                totalDur += t.durationSec;

        juce::String totalStr;
        if (engine_.isCurrentTrackStream())
        {
            const auto rmeta = hasRadioTelemetryOverride_ ? radioTelemetryOverride_ : engine_.getRadioMetadata();
            if (rmeta.status == y2k::winamp::RadioStreamStatus::buffering)
            {
                const int pct = juce::jlimit (0, 99, (int) std::lround (rmeta.bufferProgress01 * 100.0f));
                totalStr = "BUF " + juce::String (pct) + "% " + juce::String (rmeta.downloadSpeedKBps, 1) + "K";
            }
            else if (rmeta.downloadSpeedKBps >= 0.05f || rmeta.bufferedSec > 0.05f)
            {
                totalStr = juce::String (rmeta.downloadSpeedKBps, 1) + "KB/S " + juce::String (rmeta.bufferedSec, 1) + "S";
            }
            else
            {
                totalStr = "LIVE RADIO";
            }
        }
        else
        {
            totalStr = formatDurationMinSec (engine_.getCurrentPositionSec())
                     + "/" + formatDurationMinSec (totalDur);
        }
        {
            juce::Graphics::ScopedSaveState clipTotal (g);
            g.reduceClipRegion (rx + 8, H - 30, 86, 9);
            skin_->drawBitmapText (g, totalStr, rx + 10, H - 29, 16);
        }
        // Mini elapsed / remaining time aligned around pledit.bmp's baked colon at rel x=83..84, y=H-15
        {
            juce::Graphics::ScopedSaveState clipMini (g);
            g.reduceClipRegion (rx + 64, H - 16, 33, 8);
            const double dur = engine_.getCurrentDurationSec();
            const double pos = isDraggingSeek_ ? (seekDragNorm_ * dur) : engine_.getCurrentPositionSec();
            const bool neg   = showRemaining_ && dur > 0.0;
            const int dispSec = neg ? (int) std::max (0.0, std::ceil (dur - pos)) : (int) std::floor (pos);
            const int mins = juce::jmin (99, dispSec / 60);
            const int secs = dispSec % 60;
            if (neg)
                skin_->drawBitmapText (g, "-", rx + 67, H - 15, 1);
            skin_->drawBitmapText (g, juce::String (mins).paddedLeft ('0', 2), rx + 72, H - 15, 2);
            const bool bakedPlColon = skin_->hasBakedPlTimeColon;
            if (! bakedPlColon)
                skin_->drawBitmapText (g, ":", rx + 82, H - 15, 1);
            skin_->drawBitmapText (g, juce::String (secs).paddedLeft ('0', 2), rx + 86, H - 15, 2);
        }
    }
}

// ============================================================================
// Timer animation (30Hz while active, stopped when idle)
// ============================================================================
void WinampModule::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float dt = (float) juce::jlimit (0.005, 0.1, now - lastTickSec_);
    lastTickSec_ = now;

    engine_.computeVisualizer (visBars_, visPeaks_, visScope_, dt);
    stepExclusiveDeck (dt);

    const bool usingWmp = isUsingWmpFreeformSkin();
    bool wmpChanged = false;
    if (usingWmp)
        wmpChanged = wmpRuntime_->tick ((double) dt);

    const auto ps = engine_.getPlayState();
    const auto rs = engine_.getRadioStatus();
    const bool followSys = isActivelyFollowingSystemMedia();
    bool sysPlaying = false;
    bool sysChanged = false;
    if (followSys)
    {
        const auto& sysSnap = getCachedSystemMediaSnapshot();
        sysPlaying = sysSnap.active && sysSnap.playing;
        const int sysSec = (int) std::floor (y2k::media::computeInterpolatedPositionSec (sysSnap, now));
        const uint64_t sig = ((uint64_t) (sysSnap.active ? 1u : 0u)
                           | ((uint64_t) (sysSnap.playing ? 1u : 0u) << 1)
                           | ((uint64_t) sysSnap.artworkGen << 2)
                           | ((uint64_t) (uint32_t) sysSec << 32))
                           ^ sysSnap.artworkHash
                           ^ (uint64_t) sysSnap.title.hashCode64()
                           ^ ((uint64_t) sysSnap.artist.hashCode64() * 11400714819323198485ull);
        if (sig != lastSysMediaSig_)
        {
            lastSysMediaSig_ = sig;
            sysChanged = true;
        }
    }

    const bool playingOrBuffering = (ps == y2k::winamp::PlayState::playing
                                     || rs == y2k::winamp::RadioStreamStatus::connecting
                                     || rs == y2k::winamp::RadioStreamStatus::buffering);
    const bool anyPlaying = playingOrBuffering || sysPlaying;
    if (anyPlaying)
        marqueeScrollPx_ += 22.0f * dt;

    bool coverNeedsRepaint = sysChanged;
    const bool coverVisible = dockLayout_.isDeckVisible (DeckId::cover)
                           && ! (subDeckProxyActive_ && subDeckProxyDeck_ == DeckId::cover);
    if (coverVisible && ! dockLayout_.isDeckShaded (DeckId::cover)
        && coverArtMode_ == y2k::winamp::CoverArtMode::spinningVinyl && anyPlaying)
    {
        coverVinylAngleRad_ = std::fmod (coverVinylAngleRad_ + dt * 1.65f, juce::MathConstants<float>::twoPi);
        if (now - coverLastRepaintSec_ >= 0.048) // 20Hz repaint gate
        {
            coverLastRepaintSec_ = now;
            coverNeedsRepaint = true;
        }
    }

    bool toastNeedsRepaint = false;
    const bool toastActiveNow = isStatusToastActive (now);
    if (statusToastText_.isNotEmpty() && ! toastActiveNow)
    {
        statusToastText_.clear();
        statusToastStartSec_ = 0.0;
        toastNeedsRepaint = true;
    }
    if (toastActiveNow || hadActiveToast_)
        toastNeedsRepaint = true;
    hadActiveToast_ = toastActiveNow;

    if (usingWmp)
    {
        bool barsMoving = false;
        for (float v : visBars_)
            if (v > 0.004f) { barsMoving = true; break; }
        if (! barsMoving)
            for (float v : visPeaks_)
                if (v > 0.004f) { barsMoving = true; break; }

        const bool visActive = wmpRuntime_->hasVisibleContinuousVisualizer()
                               && (playingOrBuffering || barsMoving);
        if (wmpChanged || visActive || toastNeedsRepaint)
            repaintFrameContent();
    }
    else
    {
        // Dirty-rect partial repaint at 30Hz: ONLY Main deck animated area (vis, marquee, time, seek)
        // repaints at 30Hz; EQ deck is NEVER repainted by timer, and Playlist bottom-right time LCD
        // repaints ONLY when the displayed second or radio speed changes (~1Hz)!
        const float sc = getRenderScale();
        if (dockLayout_.isDeckVisible (DeckId::main)
            && ! (subDeckProxyActive_ && subDeckProxyDeck_ == DeckId::main))
        {
            const auto& mainDs = dockLayout_.getDeck (DeckId::main);
            if (mainDs.shaded)
            {
                repaint (y2k::winamp::WinampDockLayout::toScaledPixelRect (mainDs.rect, sc).expanded (1));
            }
            else
            {
                const juce::Rectangle<int> animLog (
                    mainDs.rect.getX() + 14,
                    mainDs.rect.getY() + 20,
                    254,
                    64);
                repaint (y2k::winamp::WinampDockLayout::toScaledPixelRect (animLog, sc).expanded (2));
            }
        }

        if (dockLayout_.isDeckVisible (DeckId::playlist)
            && ! (subDeckProxyActive_ && subDeckProxyDeck_ == DeckId::playlist))
        {
            const auto& plDs = dockLayout_.getDeck (DeckId::playlist);
            const double dur = engine_.getCurrentDurationSec();
            const double pos = isDraggingSeek_ ? (seekDragNorm_ * dur) : engine_.getCurrentPositionSec();
            const bool neg   = showRemaining_ && dur > 0.0;
            const int dispSec = neg ? (int) std::max (0.0, std::ceil (dur - pos)) : (int) std::floor (pos);
            uint32_t radioSig = (uint32_t) rs;
            if (engine_.isCurrentTrackStream())
            {
                const auto rmeta = hasRadioTelemetryOverride_ ? radioTelemetryOverride_ : engine_.getRadioMetadata();
                radioSig ^= (uint32_t) juce::roundToInt (rmeta.downloadSpeedKBps * 10.0f) * 2654435761u
                          ^ (uint32_t) juce::roundToInt (rmeta.bufferProgress01 * 100.0f) * 2246822519u;
            }
            if (dispSec != lastPlTimeDispSec_ || neg != lastPlTimeNeg_ || radioSig != lastPlRadioSig_)
            {
                lastPlTimeDispSec_ = dispSec;
                lastPlTimeNeg_     = neg;
                lastPlRadioSig_    = radioSig;
                if (plDs.shaded)
                {
                    repaint (y2k::winamp::WinampDockLayout::toScaledPixelRect (plDs.rect, sc).expanded (1));
                }
                else
                {
                    const int plW = plDs.rect.getWidth();
                    const int plH = plDs.rect.getHeight();
                    const juce::Rectangle<int> plFootLog (
                        plDs.rect.getX() + juce::jmax (0, plW - 150),
                        plDs.rect.getY() + juce::jmax (0, plH - 36),
                        juce::jmin (plW, 150),
                        juce::jmin (plH, 36));
                    repaint (y2k::winamp::WinampDockLayout::toScaledPixelRect (plFootLog, sc).expanded (2));
                }
            }
        }

        if (coverVisible && coverNeedsRepaint)
        {
            const auto& covDs = dockLayout_.getDeck (DeckId::cover);
            repaint (y2k::winamp::WinampDockLayout::toScaledPixelRect (covDs.rect, sc).expanded (1));
        }

        if (toastNeedsRepaint)
            repaint();
    }

    if (subDeckOverlay_ != nullptr && subDeckProxyActive_)
        subDeckOverlay_->repaint();
    updateTimerCadence();
}

// ============================================================================
// Mouse & Keyboard Interaction
// ============================================================================
void WinampModule::repaintHoverTransition (HitZone oldZone, HitZone newZone)
{
    if (oldZone == newZone)
        return;

    auto zoneHasHoverVisual = [] (HitZone z) noexcept -> bool
    {
        switch (z)
        {
            case HitZone::none:
            case HitZone::mainTitleBar:
            case HitZone::mainVis:
            case HitZone::mainTime:
            case HitZone::mainMarquee:
            case HitZone::eqTitleBar:
            case HitZone::plTitleBar:
            case HitZone::plListArea:
            case HitZone::coverTitleBar:
                return false;
            default:
                return true;
        }
    };

    if (! zoneHasHoverVisual (oldZone) && ! zoneHasHoverVisual (newZone))
        return;

    if (isUsingWmpFreeformSkin() || subDeckProxyActive_)
    {
        repaintFrameContent();
        return;
    }

    bool dirtyMain  = false;
    bool dirtyEq    = false;
    bool dirtyPl    = false;
    bool dirtyCover = false;

    auto markForZone = [&] (HitZone z) noexcept
    {
        if (! zoneHasHoverVisual (z))
            return;

        if ((int) z >= (int) HitZone::btnPrev && (int) z <= (int) HitZone::btnEject)
        {
            if (dockLayout_.isDeckVisible (DeckId::main) && isDeckUsingBuiltInVector (DeckId::main))
                dirtyMain = true;
            if (dockLayout_.isDeckVisible (DeckId::playlist)
                && ! dockLayout_.isDeckShaded (DeckId::playlist)
                && isDeckUsingBuiltInVector (DeckId::playlist))
                dirtyPl = true;
            return;
        }

        if ((int) z >= (int) HitZone::mainTitleBar && (int) z <= (int) HitZone::clutterV)
        {
            if (dockLayout_.isDeckVisible (DeckId::main) && isDeckUsingBuiltInVector (DeckId::main))
                dirtyMain = true;
        }
        else if ((int) z >= (int) HitZone::eqTitleBar && (int) z <= (int) HitZone::eqShadeBal)
        {
            if (dockLayout_.isDeckVisible (DeckId::eq) && isDeckUsingBuiltInVector (DeckId::eq))
                dirtyEq = true;
        }
        else if ((int) z >= (int) HitZone::plTitleBar && (int) z <= (int) HitZone::plResizeGrip)
        {
            if (dockLayout_.isDeckVisible (DeckId::playlist) && isDeckUsingBuiltInVector (DeckId::playlist))
                dirtyPl = true;
        }
        else if ((int) z >= (int) HitZone::coverTitleBar && (int) z <= (int) HitZone::coverModeToggle)
        {
            if (dockLayout_.isDeckVisible (DeckId::cover))
                dirtyCover = true;
        }
    };

    markForZone (oldZone);
    markForZone (newZone);

    const float sc = getRenderScale();
    auto repaintDeckIf = [&] (bool flag, DeckId deck)
    {
        if (flag)
        {
            const auto r = dockLayout_.getDeckBounds (deck);
            repaint (y2k::winamp::WinampDockLayout::toScaledPixelRect (r, sc).expanded (2));
        }
    };

    repaintDeckIf (dirtyMain,  DeckId::main);
    repaintDeckIf (dirtyEq,    DeckId::eq);
    repaintDeckIf (dirtyPl,    DeckId::playlist);
    repaintDeckIf (dirtyCover, DeckId::cover);
}

void WinampModule::updateCursorForHit (const ClusterHit& hit)
{
    if (hit.zone == HitZone::plResizeGrip && ! isLayoutLockedInHost())
    {
        if (hit.resizeAxis == ResizeAxis::widthOnly)
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        else if (hit.resizeAxis == ResizeAxis::heightOnly)
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        else
            setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor);
        return;
    }

    if (hit.zone == HitZone::mainTitleBar || hit.zone == HitZone::eqTitleBar
        || hit.zone == HitZone::plTitleBar || hit.zone == HitZone::coverTitleBar)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    setMouseCursor (hit.zone != HitZone::none ? juce::MouseCursor::PointingHandCursor
                                              : juce::MouseCursor::NormalCursor);
}

void WinampModule::mouseMove (const juce::MouseEvent& e)
{
    const bool locked      = isLayoutLockedInHost() && ! moveAsUnitInFocus();
    const bool altMoveHint = (e.mods.isAltDown() || (isShowing() && isWinampAltKeyDownNow())) && ! locked;

    if (! altMoveHint && isStatusToastActiveNow() && getStatusToastBoundsForTest().contains (e.getPosition()))
    {
        if (isUsingWmpFreeformSkin())
            wmpRuntime_->handleMouseExit();
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        return;
    }

    if (isUsingWmpFreeformSkin())
    {
        const float sc = getRenderScale();
        if (altMoveHint)
        {
            wmpRuntime_->handleMouseExit();
            const bool overOpaque = wmpRuntime_->hitTestPixel (e.getPosition(), sc);
            setMouseCursor (overOpaque ? juce::MouseCursor::DraggingHandCursor
                                       : juce::MouseCursor::NormalCursor);
            return;
        }
        const bool interactive = wmpRuntime_->handleMouseMove (e.getPosition(), sc);
        setMouseCursor (interactive ? juce::MouseCursor::PointingHandCursor
                                    : juce::MouseCursor::NormalCursor);
        return;
    }

    const auto hit = hitTestCluster (e.getPosition());
    if (altMoveHint)
    {
        setMouseCursor (hit.deck != DeckId::none ? juce::MouseCursor::DraggingHandCursor
                                                 : juce::MouseCursor::NormalCursor);
        if (hoveredZone_ != HitZone::none)
        {
            const auto prevHover = hoveredZone_;
            hoveredZone_ = HitZone::none;
            repaintHoverTransition (prevHover, HitZone::none);
        }
        return;
    }

    updateCursorForHit (hit);

    if (hit.zone != hoveredZone_)
    {
        const auto prevHover = hoveredZone_;
        hoveredZone_ = hit.zone;
        repaintHoverTransition (prevHover, hit.zone);
    }
}

void WinampModule::mouseExit (const juce::MouseEvent&)
{
    setMouseCursor (juce::MouseCursor::NormalCursor);
    if (isUsingWmpFreeformSkin())
    {
        wmpRuntime_->handleMouseExit();
        return;
    }

    if (hoveredZone_ != HitZone::none)
    {
        const auto prevHover = hoveredZone_;
        hoveredZone_ = HitZone::none;
        repaintHoverTransition (prevHover, HitZone::none);
    }
}

void WinampModule::handleSliderDrag (HitZone zone, DeckId deck, juce::Point<float> dp)
{
    if (zone == HitZone::mainVolume || zone == HitZone::eqShadeVol)
    {
        const bool fromShade = (zone == HitZone::eqShadeVol);
        const float v = y2k::winamp::WinampVectorRenderer::mainVolumeFromLocalX (dp.x, fromShade);
        engine_.setVolume (v);
        setMarqueeStatus ("VOLUME: " + juce::String ((int) std::lround (v * 100.0f)) + "%", 1.5);
    }
    else if (zone == HitZone::mainBalance || zone == HitZone::eqShadeBal)
    {
        const bool fromShade = (zone == HitZone::eqShadeBal);
        const float b = y2k::winamp::WinampVectorRenderer::mainBalanceFromLocalX (dp.x, fromShade);
        engine_.setBalance (b);
        const int pct = (int) std::lround (std::abs (b) * 100.0f);
        if (pct == 0)       setMarqueeStatus ("BALANCE: CENTER", 1.5);
        else if (b < 0.0f)  setMarqueeStatus ("BALANCE: " + juce::String (pct) + "% LEFT", 1.5);
        else                setMarqueeStatus ("BALANCE: " + juce::String (pct) + "% RIGHT", 1.5);
    }
    else if (zone == HitZone::mainSeek)
    {
        seekDragNorm_ = y2k::winamp::WinampVectorRenderer::seekNormFromLocalX (dp.x, seekDragInShade_);
        const double dur = engine_.getCurrentDurationSec();
        const int pct = (int) std::lround (seekDragNorm_ * 100.0);
        setMarqueeStatus ("SEEK TO: " + formatDurationMinSec (seekDragNorm_ * dur)
                          + "/" + formatDurationMinSec (dur) + " (" + juce::String (pct) + "%)", 1.5);
    }
    else if (zone == HitZone::eqPreamp)
    {
        if (showEqUnavailableForSystemAudioNotice())
            return;
        const float db = y2k::winamp::WinampVectorRenderer::eqDbFromLocalY (dp.y);
        engine_.setPreampDb (db);
        setMarqueeStatus ("EQ PREAMP: " + juce::String (db, 1) + " dB", 1.5);
    }
    else if ((int) zone >= (int) HitZone::eqBand0 && (int) zone <= (int) HitZone::eqBand9)
    {
        if (showEqUnavailableForSystemAudioNotice())
            return;
        const int b = (int) zone - (int) HitZone::eqBand0;
        const float db = y2k::winamp::WinampVectorRenderer::eqDbFromLocalY (dp.y);
        engine_.setEqBandDb (b, db);
        setMarqueeStatus ("EQ " + juce::String (y2k::winamp::kEqBandLabels[(size_t) b])
                          + "Hz: " + (db >= 0.0f ? "+" : "") + juce::String (db, 1) + " dB", 1.5);
    }
    else if (zone == HitZone::plScrollbar && deck == DeckId::playlist)
    {
        const auto plRect = dockLayout_.getDeckBounds (DeckId::playlist);
        const int listH   = juce::jmax (1, plRect.getHeight() - y2k::winamp::kPlTitleHeight - y2k::winamp::kPlBottomHeight);
        const int visRows = currentPlaylistVisibleRows();
        const int maxScroll = juce::jmax (0, engine_.getTrackCount() - visRows);
        const float py = dp.y - (float) y2k::winamp::kPlTitleHeight - 9.0f;
        const float ratio = juce::jlimit (0.0f, 1.0f, py / (float) juce::jmax (1, listH - 18));
        plScrollRow_ = (int) std::lround (ratio * (float) maxScroll);
        repaintFrameContent();
    }
}

int WinampModule::playlistTrackIndexAtLocalPos (juce::Point<int> localPos, const ClusterHit& hit) const noexcept
{
    int row = -1;
    if (isDeckUsingBuiltInVector (DeckId::playlist))
    {
        const float sc      = getRenderScale();
        const auto plLog    = dockLayout_.getDeckBounds (DeckId::playlist);
        const int listTopPx = (int) std::lround ((float) (plLog.getY() + y2k::winamp::kPlTitleHeight) * sc) + 2;
        const int rowHPx    = juce::jmax (13, (int) std::round ((float) y2k::winamp::kPlRowHeight * sc));
        row = (int) std::floor ((float) (localPos.y - listTopPx) / (float) rowHPx);
    }
    else
    {
        row = (int) std::floor ((hit.deckLocal.y - (float) y2k::winamp::kPlTitleHeight)
                                / (float) y2k::winamp::kPlRowHeight);
    }
    const int idx = plScrollRow_ + row;
    return (idx >= 0 && idx < engine_.getTrackCount()) ? idx : -1;
}

void WinampModule::mouseDown (const juce::MouseEvent& e)
{
    bringModuleToFront();
    grabKeyboardFocus();

    if (e.mods.isPopupMenu())
    {
        bool includeDeleteTrack = false;
        if (! isUsingWmpFreeformSkin())
        {
            const auto hit = hitTestCluster (e.getPosition());
            if (hit.deck == DeckId::playlist && hit.zone == HitZone::plListArea)
            {
                includeDeleteTrack = true;
                const int clickedIdx = playlistTrackIndexAtLocalPos (e.getPosition(), hit);
                const int targetIdx  = resolvePlaylistRightClickDeleteIndex (
                    selectedTrackIdx_, clickedIdx, engine_.getTrackCount());
                if (targetIdx >= 0 && targetIdx != selectedTrackIdx_)
                {
                    selectedTrackIdx_ = targetIdx;
                    repaintFrameContent();
                }
            }
        }
        const auto sp = e.getScreenPosition();
        showMainPopupMenu ({ sp.x, sp.y, 1, 1 }, includeDeleteTrack);
        return;
    }

    const bool locked  = isLayoutLockedInHost();
    const bool moveAsUnit = moveAsUnitInFocus();
    const bool altDrag = (e.mods.isAltDown() || (isShowing() && isWinampAltKeyDownNow()))
                         && e.mods.isLeftButtonDown();

    if (! altDrag && isStatusToastActiveNow() && getStatusToastBoundsForTest().contains (e.getPosition()))
    {
        dismissStatusToast();
        return;
    }

    if (isUsingWmpFreeformSkin())
    {
        const float sc = getRenderScale();
        if (altDrag)
        {
            // Alt + Left-Drag anywhere on an opaque pixel moves the freeform window
            // (bypassing buttons, sliders, <EFFECTS>, and <PLAYLIST>).
            if ((locked && ! moveAsUnit) || ! wmpRuntime_->hitTestPixel (e.getPosition(), sc))
                return;
            wmpRuntime_->handleMouseExit();
        }
        else if (wmpRuntime_->handleMouseDown (e.getPosition(), sc))
        {
            wmpDraggingControl_ = true;
            interactionMode_ = InteractionMode::control;
            repaintFrameContent();
            return;
        }

        // Clicking an opaque non-control area (or Alt+Left-Click anywhere opaque) drags the entire freeform floating window
        if (locked && ! moveAsUnit)
            return;

        uncloakHostAndDismissOverlay();
        interactionMode_      = InteractionMode::dragMainCluster;
        dragStartMouseScreen_ = e.getScreenPosition();
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        if (isFloating())
        {
            if (auto* top = getTopLevelComponent())
            {
                sessionStartHostBounds_ = top->getBounds();
                floatingDragMoved_      = false;
                floatingWindowDragger_.startDraggingComponent (top, e.getEventRelativeTo (top));
            }
        }
        else if (auto* parent = getParentComponent())
        {
            dragStartMouseInParent_ = e.getEventRelativeTo (parent).getPosition();
            sessionStartHostBounds_ = getBounds();
        }
        return;
    }

    const auto hit = hitTestCluster (e.getPosition());
    pressedDeck_   = hit.deck;
    pressedZone_   = hit.zone;
    sessionMutatedLayout_ = false;

    const auto dragTarget = decideClassicMouseDownTarget (hit.deck, hit.zone, altDrag, locked, moveAsUnit);

    // Alt + Left-Drag anywhere on ANY deck (Main, EQ, or Playlist) always drags the entire
    // Winamp assembly together as one rigid cluster (never detaching/re-docking a sub-deck
    // and never firing underlying buttons, sliders, or playlist actions).
    if (altDrag)
    {
        pressedZone_ = HitZone::none;
        if (hoveredZone_ != HitZone::none)
        {
            const auto prevHover = hoveredZone_;
            hoveredZone_ = HitZone::none;
            repaintHoverTransition (prevHover, HitZone::none);
        }
    }

    if (dragTarget == ClassicDragTarget::none)
    {
        pressedDeck_ = DeckId::none;
        pressedZone_ = HitZone::none;
        return;
    }

    // 1) Main Titlebar OR Alt+Drag anywhere on Main / EQ / Playlist -> drag entire Winamp cluster together
    if (dragTarget == ClassicDragTarget::moveEntireCluster)
    {
        uncloakHostAndDismissOverlay();
        interactionMode_      = InteractionMode::dragMainCluster;
        dragStartMouseScreen_ = e.getScreenPosition();
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);

        if (isFloating())
        {
            if (auto* top = getTopLevelComponent())
            {
                sessionStartHostBounds_ = top->getBounds();
                floatingDragMoved_      = false;
                floatingWindowDragger_.startDraggingComponent (top, e.getEventRelativeTo (top));
            }
        }
        else if (auto* parent = getParentComponent())
        {
            dragStartMouseInParent_ = e.getEventRelativeTo (parent).getPosition();
            sessionStartHostBounds_ = getBounds();
        }
        return;
    }

    // 2) Normal (non-Alt) EQ or Playlist Titlebar -> live magnetic re-docking around connected cluster
    if (dragTarget == ClassicDragTarget::redockSubDeck)
    {
        uncloakHostAndDismissOverlay();
        beginUndoGesture();
        compactSavedLayout_   = {};
        interactionMode_      = InteractionMode::dragSubDeck;
        dragStartMouseScreen_ = e.getScreenPosition();
        sessionStartHostTopLeft_ = isFloating()
            ? (getTopLevelComponent() != nullptr ? getTopLevelComponent()->getBounds().getTopLeft() : juce::Point<int>())
            : getBounds().getTopLeft();
        sessionStartMainLogical_ = dockLayout_.getDeckBounds (DeckId::main).getPosition();
        {
            const float sc = getRenderScale();
            sessionFixedMainScreenPx_ = sessionStartHostTopLeft_ + juce::Point<int> {
                (int) std::lround ((double) sessionStartMainLogical_.x * (double) sc),
                (int) std::lround ((double) sessionStartMainLogical_.y * (double) sc)
            };
        }
        dockLayout_.beginDeckDrag (hit.deck);
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        repaint();
        return;
    }

    // 3) Playlist Resize Grip or Right/Bottom edge -> live Winamp grid resize
    if (dragTarget == ClassicDragTarget::resizePlaylist)
    {
        uncloakHostAndDismissOverlay();
        beginUndoGesture();
        compactSavedLayout_   = {};
        interactionMode_      = InteractionMode::resizePlaylist;
        activeResizeAxis_     = (hit.resizeAxis != ResizeAxis::none) ? hit.resizeAxis : ResizeAxis::both;
        dragStartMouseScreen_ = e.getScreenPosition();
        sessionStartHostTopLeft_ = isFloating()
            ? (getTopLevelComponent() != nullptr ? getTopLevelComponent()->getBounds().getTopLeft() : juce::Point<int>())
            : getBounds().getTopLeft();
        sessionStartMainLogical_ = dockLayout_.getDeckBounds (DeckId::main).getPosition();
        {
            const float sc = getRenderScale();
            sessionFixedMainScreenPx_ = sessionStartHostTopLeft_ + juce::Point<int> {
                (int) std::lround ((double) sessionStartMainLogical_.x * (double) sc),
                (int) std::lround ((double) sessionStartMainLogical_.y * (double) sc)
            };
        }
        dockLayout_.beginPlaylistResize();
        repaint();
        return;
    }

    // 4) Standard interactive controls (playback, sliders, playlist rows)
    interactionMode_ = InteractionMode::control;

    if (hit.zone == HitZone::mainSeek)
    {
        if (engine_.isCurrentTrackStream())
        {
            setMarqueeStatus ("LIVE RADIO STREAM", 1.5);
        }
        else if (engine_.getCurrentDurationSec() > 0.0)
        {
            isDraggingSeek_  = true;
            seekDragInShade_ = dockLayout_.isDeckShaded (DeckId::main);
            handleSliderDrag (hit.zone, hit.deck, hit.deckLocal);
        }
    }
    else if (hit.zone == HitZone::mainVolume || hit.zone == HitZone::mainBalance
             || hit.zone == HitZone::eqShadeVol || hit.zone == HitZone::eqShadeBal
             || hit.zone == HitZone::eqPreamp || hit.zone == HitZone::plScrollbar
             || ((int) hit.zone >= (int) HitZone::eqBand0 && (int) hit.zone <= (int) HitZone::eqBand9))
    {
        handleSliderDrag (hit.zone, hit.deck, hit.deckLocal);
    }
    else if (hit.zone == HitZone::plListArea)
    {
        const int idx = playlistTrackIndexAtLocalPos (e.getPosition(), hit);
        if (idx >= 0)
            selectedTrackIdx_ = idx;
    }

    repaintFrameContent();
}

void WinampModule::mouseDrag (const juce::MouseEvent& e)
{
    if (isUsingWmpFreeformSkin() && wmpDraggingControl_)
    {
        wmpRuntime_->handleMouseDrag (e.getPosition(), getRenderScale());
        repaintFrameContent();
        return;
    }

    if (interactionMode_ == InteractionMode::dragMainCluster)
    {
        if (isLayoutLockedInHost() && ! moveAsUnitInFocus())
            return;

        if (isFloating())
        {
            if (auto* top = getTopLevelComponent())
            {
                floatingWindowDragger_.dragComponent (top, e.getEventRelativeTo (top), nullptr);
                if (top->getBounds() != sessionStartHostBounds_ || e.getDistanceFromDragStart() >= 4)
                    floatingDragMoved_ = true;
            }
            if (floatingDragMoved_ && onFloatingDragMove)
                onFloatingDragMove (*this, e.getScreenPosition());
            return;
        }

        if (auto* parent = getParentComponent())
        {
            const auto mouseInParent = e.getEventRelativeTo (parent).getPosition();
            auto newTopLeft = computeGroupDragTopLeft (sessionStartHostBounds_.getTopLeft(),
                                                       dragStartMouseInParent_,
                                                       mouseInParent);

            juce::Rectangle<int> canvas = parent->getLocalBounds();
            if (auto* ws = dynamic_cast<ModuleWorkspace*> (parent))
                canvas = ws->getCanvasArea();

            const int maxX = juce::jmax (canvas.getX(), canvas.getRight()  - getWidth());
            const int maxY = juce::jmax (canvas.getY(), canvas.getBottom() - getHeight());
            newTopLeft.x = juce::jlimit (canvas.getX(), maxX, newTopLeft.x);
            newTopLeft.y = juce::jlimit (canvas.getY(), maxY, newTopLeft.y);

            const auto oldBounds = getBounds();
            if (newTopLeft != oldBounds.getTopLeft())
            {
                setTopLeftPosition (newTopLeft);
                parent->repaint (oldBounds.getUnion (getBounds()));
            }
            if (onBoundsDragging)
                onBoundsDragging (*this);
        }
        return;
    }

    if (interactionMode_ == InteractionMode::dragSubDeck)
    {
        const auto screenDelta = e.getScreenPosition() - dragStartMouseScreen_;
        const float sc = getRenderScale();
        const juce::Point<int> logicalDelta {
            (int) std::lround ((double) screenDelta.x / (double) sc),
            (int) std::lround ((double) screenDelta.y / (double) sc)
        };

        // In floating desktop mode, keep FloatingModuleWindow 100% frozen (zero SetWindowPos
        // and zero async OpenGL resize tearing) by rendering the dragged sub-deck on a
        // click-through atomic layered proxy until mouseUp.
        const bool canUseFloatingProxy = isFloating()
            && getTopLevelComponent() != nullptr
            && getTopLevelComponent()->isOnDesktop();
        if (canUseFloatingProxy && ! subDeckProxyActive_ && (logicalDelta.x != 0 || logicalDelta.y != 0))
            beginFloatingSubDeckDragProxy (dockLayout_.getDraggingDeck());

        const auto change = dockLayout_.updateDeckDrag (logicalDelta);
        if (change.changed)
        {
            sessionMutatedLayout_ = true;
            if (subDeckProxyActive_)
            {
                updateFloatingSubDeckDragProxyPosition();
                repaint();
            }
            else
            {
                syncBoundsToDockLayout (change, true);
            }
        }
        else if (subDeckProxyActive_)
        {
            updateFloatingSubDeckDragProxyPosition();
        }
        else
        {
            repaint();
        }
        return;
    }

    if (interactionMode_ == InteractionMode::resizePlaylist)
    {
        const auto screenDelta = e.getScreenPosition() - dragStartMouseScreen_;
        const float sc = getRenderScale();
        int dx = (int) std::lround ((double) screenDelta.x / (double) sc);
        int dy = (int) std::lround ((double) screenDelta.y / (double) sc);
        if (activeResizeAxis_ == ResizeAxis::widthOnly)  dy = 0;
        if (activeResizeAxis_ == ResizeAxis::heightOnly) dx = 0;

        const auto change = dockLayout_.updatePlaylistResize ({ dx, dy }, true);
        if (change.changed)
        {
            sessionMutatedLayout_ = true;
            syncBoundsToDockLayout (change, true);
            const auto plR = dockLayout_.getDeckBounds (DeckId::playlist);
            setMarqueeStatus ("PLAYLIST: " + juce::String (plR.getWidth()) + "x" + juce::String (plR.getHeight()), 1.2);
        }
        return;
    }

    if (interactionMode_ == InteractionMode::control && pressedZone_ != HitZone::none && pressedDeck_ != DeckId::none)
    {
        const float sc = getRenderScale();
        const auto deckR = dockLayout_.getDeckBounds (pressedDeck_);
        const juce::Point<float> dp {
            (float) e.getPosition().x / sc - (float) deckR.getX(),
            (float) e.getPosition().y / sc - (float) deckR.getY()
        };

        if (isDraggingSeek_
            || pressedZone_ == HitZone::mainVolume || pressedZone_ == HitZone::mainBalance
            || pressedZone_ == HitZone::eqShadeVol || pressedZone_ == HitZone::eqShadeBal
            || pressedZone_ == HitZone::eqPreamp   || pressedZone_ == HitZone::plScrollbar
            || ((int) pressedZone_ >= (int) HitZone::eqBand0 && (int) pressedZone_ <= (int) HitZone::eqBand9))
        {
            handleSliderDrag (pressedZone_, pressedDeck_, dp);
        }
    }
}

void WinampModule::mouseUp (const juce::MouseEvent& e)
{
    if (isUsingWmpFreeformSkin() && wmpDraggingControl_)
    {
        wmpDraggingControl_ = false;
        interactionMode_    = InteractionMode::none;
        wmpRuntime_->handleMouseUp (e.getPosition(), getRenderScale());
        repaintFrameContent();
        return;
    }

    const auto mode = interactionMode_;
    interactionMode_  = InteractionMode::none;
    activeResizeAxis_ = ResizeAxis::none;

    if (mode == InteractionMode::dragMainCluster)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        const bool floating = isFloating();
        const bool moved = floating
            ? (floatingDragMoved_
               || (getTopLevelComponent() != nullptr && getTopLevelComponent()->getBounds() != sessionStartHostBounds_))
            : (getBounds() != sessionStartHostBounds_);
        floatingDragMoved_ = false;
        pressedZone_ = HitZone::none;
        pressedDeck_ = DeckId::none;
        if (floating && moved && onFloatingDragEnd)
        {
            auto cb = onFloatingDragEnd;
            cb (*this, e.getScreenPosition());
        }
        else if (moved && onBoundsChangedByUser)
        {
            onBoundsChangedByUser (*this);
        }
        return;
    }

    if (mode == InteractionMode::dragSubDeck)
    {
        const bool hadProxy = subDeckProxyActive_;
        dockLayout_.endDeckDrag();
        setMouseCursor (juce::MouseCursor::NormalCursor);
        pressedZone_ = HitZone::none;
        pressedDeck_ = DeckId::none;
        if (hadProxy)
            finishFloatingSubDeckDragProxy();
        if (sessionMutatedLayout_)
            commitInlineLayoutChange ("Re-dock Winamp Deck");
        repaint();
        return;
    }

    if (mode == InteractionMode::resizePlaylist)
    {
        dockLayout_.endPlaylistResize();
        setMouseCursor (juce::MouseCursor::NormalCursor);
        pressedZone_ = HitZone::none;
        pressedDeck_ = DeckId::none;
        if (sessionMutatedLayout_)
            commitInlineLayoutChange ("Resize Winamp Playlist");
        repaint();
        return;
    }

    const HitZone zone = pressedZone_;
    const DeckId  deck = pressedDeck_;
    pressedZone_ = HitZone::none;
    pressedDeck_ = DeckId::none;

    if (isDraggingSeek_)
    {
        isDraggingSeek_ = false;
        seekDragInShade_ = false;
        engine_.setNormalizedPosition (seekDragNorm_);
        repaintFrameContent();
        return;
    }

    if (zone == HitZone::mainVolume || zone == HitZone::mainBalance
        || zone == HitZone::eqShadeVol || zone == HitZone::eqShadeBal
        || zone == HitZone::eqPreamp
        || ((int) zone >= (int) HitZone::eqBand0 && (int) zone <= (int) HitZone::eqBand9))
    {
        notifyUserStateChanged();
        repaintFrameContent();
        return;
    }

    const auto hit = hitTestCluster (e.getPosition());
    if (hit.zone == zone && hit.deck == deck)
    {
        const auto plRect = dockLayout_.getDeckBounds (DeckId::playlist);
        switch (zone)
        {
            case HitZone::mainMenu:
                showMainPopupMenu (screenRectForDeckLocal (DeckId::main, 6.0f, 3.0f, 9.0f, 9.0f));
                break;
            case HitZone::clutterO:
                showMainPopupMenu (screenRectForDeckLocal (DeckId::main, 10.0f, 22.0f, 8.0f, 9.0f));
                break;
            case HitZone::mainClose:
                // 永久脱离态 Winamp 始终允许通过右上角 [x] 关闭（即使主界面处于纯仪表隐藏态尺寸锁定）
                if (onCloseClicked)
                {
                    // Copy callback locally to prevent self-destruction UAF
                    auto cb = onCloseClicked;
                    cb (*this);
                    return;
                }
                break;
            case HitZone::mainMin:
                minimizeWinampWindow();
                break;
            case HitZone::mainShade:
                toggleDeckShadeWithUndo (DeckId::main);
                break;
            case HitZone::eqShade:
                toggleDeckShadeWithUndo (DeckId::eq);
                break;
            case HitZone::plShade:
                toggleDeckShadeWithUndo (DeckId::playlist);
                break;
            case HitZone::coverShade:
                toggleDeckShadeWithUndo (DeckId::cover);
                break;
            case HitZone::coverClose:
                setDeckVisibleWithUndo (DeckId::cover, false);
                break;
            case HitZone::mainArtToggle:
                setDeckVisibleWithUndo (DeckId::cover, ! dockLayout_.isDeckVisible (DeckId::cover));
                break;
            case HitZone::coverModeToggle:
            case HitZone::coverArtArea:
                setCoverArtMode (coverArtMode_ == y2k::winamp::CoverArtMode::pixelCover
                                     ? y2k::winamp::CoverArtMode::spinningVinyl
                                     : y2k::winamp::CoverArtMode::pixelCover);
                notifyUserStateChanged();
                break;
            case HitZone::clutterA:
                if (auto* top = getTopLevelComponent())
                {
                    top->setAlwaysOnTop (false);
                    top->setAlwaysOnTop (true);
                }
                setMarqueeStatus ("ALWAYS ON TOP: LOCKED ON", 2.0);
                break;
            case HitZone::clutterD:
                if (! isLayoutLockedInHost())
                {
                    cancelWheelScaleAnimation();
                    flushWheelScaleGesture (false);
                    applyRenderScale (std::abs (renderScale_ - 2.0f) < 0.01f ? 1.0f : 2.0f, true, false, nullptr, true);
                    wheelTargetScale_ = renderScale_;
                }
                break;
            case HitZone::clutterI:
            {
                juce::String skinLabel = "IISAAC Y2K HD VECTOR";
                if (skin_ != nullptr && skin_->skinName.isNotEmpty())
                    skinLabel = skin_->skinName;
                else if (wmpRuntime_ != nullptr && wmpRuntime_->getSkin().title.isNotEmpty())
                    skinLabel = wmpRuntime_->getSkin().title;
                setMarqueeStatus ("SKIN: " + skinLabel.toUpperCase(), 3.0);
                break;
            }
            case HitZone::clutterV:
            case HitZone::mainVis:
                selectVisualizer (isThemeExclusive() ? 0 : (int) visMode_ + 1);
                break;
            case HitZone::mainTime:
                showRemaining_ = ! showRemaining_;
                notifyUserStateChanged();
                break;
            case HitZone::mainMarquee:
                if (engine_.getTrackCount() == 0)
                    openPlaylistHub (0);
                break;
            case HitZone::mainEqToggle:
                setDeckVisibleWithUndo (DeckId::eq, ! dockLayout_.isDeckVisible (DeckId::eq));
                break;
            case HitZone::mainPlToggle:
                setDeckVisibleWithUndo (DeckId::playlist, ! dockLayout_.isDeckVisible (DeckId::playlist));
                break;
            case HitZone::btnPrev:
                if (dispatchFollowSystemTransportForTest (HitZone::btnPrev))
                    break;
                engine_.prevTrack();
                break;
            case HitZone::btnPlay:
                y2k::ach::reportWinampUsed();
                if (dispatchFollowSystemTransportForTest (HitZone::btnPlay))
                    break;
                if (engine_.getTrackCount() == 0)
                    openPlaylistHub (0);
                else if (shouldPlayActionRestartAudio (engine_.isCurrentTrackStream(), engine_.getPlayState()))
                    engine_.play();
                break;
            case HitZone::btnPause:
                if (dispatchFollowSystemTransportForTest (HitZone::btnPause))
                    break;
                engine_.pause();
                break;
            case HitZone::btnStop:
                engine_.stop();
                break;
            case HitZone::btnNext:
                if (dispatchFollowSystemTransportForTest (HitZone::btnNext))
                    break;
                engine_.nextTrack();
                break;
            case HitZone::btnEject:
                launchAddAudioFilesDialog (localAreaToGlobal (juce::Rectangle<int> (e.x, e.y, 1, 1)));
                break;
            case HitZone::btnShuffle:
                engine_.setShuffle (! engine_.isShuffle());
                setMarqueeStatus (engine_.isShuffle() ? "SHUFFLE: ON" : "SHUFFLE: OFF");
                notifyUserStateChanged();
                break;
            case HitZone::btnRepeat:
                engine_.setRepeat (! engine_.isRepeat());
                setMarqueeStatus (engine_.isRepeat() ? "REPEAT: ON" : "REPEAT: OFF");
                notifyUserStateChanged();
                break;
            case HitZone::btnSkinStore:
                openSkinBrowser();
                break;
            case HitZone::eqOn:
                if (showEqUnavailableForSystemAudioNotice())
                    break;
                engine_.setEqEnabled (! engine_.isEqEnabled());
                setMarqueeStatus (engine_.isEqEnabled() ? "EQUALIZER: ON" : "EQUALIZER: OFF");
                notifyUserStateChanged();
                break;
            case HitZone::eqAuto:
                if (showEqUnavailableForSystemAudioNotice())
                    break;
                engine_.setEqAuto (! engine_.isEqAuto());
                setMarqueeStatus (engine_.isEqAuto() ? "EQ AUTO: ON" : "EQ AUTO: OFF");
                notifyUserStateChanged();
                break;
            case HitZone::eqPresets:
                if (showEqUnavailableForSystemAudioNotice())
                    break;
                showEqPresetsMenu (screenRectForDeckLocal (DeckId::eq, 217.0f, 18.0f, 44.0f, 12.0f));
                break;
            case HitZone::eqClose:
                setDeckVisibleWithUndo (DeckId::eq, false);
                break;
            case HitZone::plClose:
                setDeckVisibleWithUndo (DeckId::playlist, false);
                break;
            case HitZone::plAdd:
            {
                const auto br = y2k::winamp::WinampVectorRenderer::playlistActionButtonRect (
                    HitZone::plAdd, plRect.getWidth(), plRect.getHeight());
                showPlAddMenu (screenRectForDeckLocal (DeckId::playlist, br.getX(), br.getY(), br.getWidth(), br.getHeight()));
                break;
            }
            case HitZone::plRem:
            {
                const auto br = y2k::winamp::WinampVectorRenderer::playlistActionButtonRect (
                    HitZone::plRem, plRect.getWidth(), plRect.getHeight());
                showPlRemMenu (screenRectForDeckLocal (DeckId::playlist, br.getX(), br.getY(), br.getWidth(), br.getHeight()));
                break;
            }
            case HitZone::plSel:
            {
                const auto br = y2k::winamp::WinampVectorRenderer::playlistActionButtonRect (
                    HitZone::plSel, plRect.getWidth(), plRect.getHeight());
                showPlSelMenu (screenRectForDeckLocal (DeckId::playlist, br.getX(), br.getY(), br.getWidth(), br.getHeight()));
                break;
            }
            case HitZone::plMisc:
            {
                const auto br = y2k::winamp::WinampVectorRenderer::playlistActionButtonRect (
                    HitZone::plMisc, plRect.getWidth(), plRect.getHeight());
                showPlMiscMenu (screenRectForDeckLocal (DeckId::playlist, br.getX(), br.getY(), br.getWidth(), br.getHeight()));
                break;
            }
            case HitZone::plListMenu:
            {
                const auto br = y2k::winamp::WinampVectorRenderer::playlistActionButtonRect (
                    HitZone::plListMenu, plRect.getWidth(), plRect.getHeight());
                showPlListMenu (screenRectForDeckLocal (DeckId::playlist, br.getX(), br.getY(), br.getWidth(), br.getHeight()));
                break;
            }
            default:
                break;
        }
    }

    repaint();
}

void WinampModule::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown() || (isShowing() && isWinampAltKeyDownNow()))
    {
        if (dockLayout_.isDraggingDeck())
            dockLayout_.endDeckDrag();
        if (subDeckProxyActive_)
            uncloakHostAndDismissOverlay();
        interactionMode_ = InteractionMode::none;
        pressedZone_     = HitZone::none;
        pressedDeck_     = DeckId::none;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    if (isUsingWmpFreeformSkin())
    {
        wmpRuntime_->handleMouseDoubleClick (e.getPosition(), getRenderScale());
        repaintFrameContent();
        return;
    }

    const auto hit = hitTestCluster (e.getPosition());
    if (hit.deck == DeckId::none)
        return;

    // Double-clicking any sub-deck titlebar toggles that sub-deck's 14px Shade Mode
    if (hit.zone == HitZone::mainTitleBar || hit.zone == HitZone::eqTitleBar
        || hit.zone == HitZone::plTitleBar || hit.zone == HitZone::coverTitleBar)
    {
        // Cancel drag started by the second click's mouseDown
        if (dockLayout_.isDraggingDeck())
            dockLayout_.endDeckDrag();
        interactionMode_ = InteractionMode::none;
        pressedZone_     = HitZone::none;
        pressedDeck_     = DeckId::none;
        setMouseCursor (juce::MouseCursor::NormalCursor);

        toggleDeckShadeWithUndo (hit.deck);
        return;
    }

    if (hit.zone == HitZone::plListArea)
    {
        const int idx = playlistTrackIndexAtLocalPos (e.getPosition(), hit);
        if (idx >= 0)
        {
            activatePlaylistTrack (idx);
        }
        else if (engine_.getTrackCount() == 0)
        {
            launchAddAudioFilesDialog (localAreaToGlobal (juce::Rectangle<int> (e.x, e.y, 1, 1)));
        }
    }
    else if (hit.zone == HitZone::mainBalance || hit.zone == HitZone::eqShadeBal)
    {
        engine_.setBalance (0.0f);
        setMarqueeStatus ("BALANCE: CENTER");
        notifyUserStateChanged();
    }
    else if (hit.zone == HitZone::eqPreamp)
    {
        if (showEqUnavailableForSystemAudioNotice())
            return;
        engine_.setPreampDb (0.0f);
        setMarqueeStatus ("EQ PREAMP: 0.0 dB");
        notifyUserStateChanged();
    }
    else if ((int) hit.zone >= (int) HitZone::eqBand0 && (int) hit.zone <= (int) HitZone::eqBand9)
    {
        if (showEqUnavailableForSystemAudioNotice())
            return;
        const int b = (int) hit.zone - (int) HitZone::eqBand0;
        engine_.setEqBandDb (b, 0.0f);
        setMarqueeStatus ("EQ " + juce::String (y2k::winamp::kEqBandLabels[(size_t) b]) + "Hz: 0.0 dB");
        notifyUserStateChanged();
    }
}

bool WinampModule::handleCtrlWheelResize (const juce::MouseEvent& /*e*/, const juce::MouseWheelDetails& wheel)
{
    if (isLayoutLockedInHost())
        return true;

    if (std::abs (wheel.deltaY) < 1.0e-5f)
        return true;

    stepRenderScaleByWheel (wheel, /*animateIfVisible=*/ true);
    return true;
}

void WinampModule::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (ModulePanel::isCtrlWheelModifierDown (e.mods))
    {
        handleCtrlWheelResize (e, wheel);
        return;
    }

    if (isUsingWmpFreeformSkin())
    {
        const float sc = getRenderScale();
        if (! wmpRuntime_->handleMouseWheel (e.getPosition(), sc, wheel.deltaY))
        {
            const int dir = (wheel.deltaY > 0.0f) ? 1 : (wheel.deltaY < 0.0f ? -1 : 0);
            if (dir != 0)
            {
                const float v = juce::jlimit (0.0f, 1.0f, engine_.getVolume() + (float) dir * 0.05f);
                engine_.setVolume (v);
                notifyUserStateChanged();
            }
        }
        repaintFrameContent();
        return;
    }

    const auto hit = hitTestCluster (e.getPosition());
    if (hit.deck == DeckId::none)
        return;

    const int dir = (wheel.deltaY > 0.0f) ? 1 : (wheel.deltaY < 0.0f ? -1 : 0);
    if (dir == 0)
        return;

    if (hit.zone == HitZone::plListArea || hit.zone == HitZone::plScrollbar)
    {
        const int visRows   = currentPlaylistVisibleRows();
        const int maxScroll = juce::jmax (0, engine_.getTrackCount() - visRows);
        plScrollRow_ = juce::jlimit (0, maxScroll, plScrollRow_ - dir * 2);
        repaintFrameContent();
    }
    else if (hit.zone == HitZone::eqPreamp)
    {
        if (showEqUnavailableForSystemAudioNotice())
            return;
        const float next = juce::jlimit (-12.0f, 12.0f, engine_.getPreampDb() + (float) dir);
        engine_.setPreampDb (next);
        setMarqueeStatus ("EQ PREAMP: " + juce::String (next, 1) + " dB", 1.2);
        notifyUserStateChanged();
    }
    else if ((int) hit.zone >= (int) HitZone::eqBand0 && (int) hit.zone <= (int) HitZone::eqBand9)
    {
        if (showEqUnavailableForSystemAudioNotice())
            return;
        const int b = (int) hit.zone - (int) HitZone::eqBand0;
        const float next = juce::jlimit (-12.0f, 12.0f, engine_.getEqBandDb (b) + (float) dir);
        engine_.setEqBandDb (b, next);
        setMarqueeStatus ("EQ " + juce::String (y2k::winamp::kEqBandLabels[(size_t) b]) + "Hz: " + juce::String (next, 1) + " dB", 1.2);
        notifyUserStateChanged();
    }
    else if (hit.deck == DeckId::main || hit.zone == HitZone::eqShadeVol)
    {
        const float v = juce::jlimit (0.0f, 1.0f, engine_.getVolume() + (float) dir * 0.05f);
        engine_.setVolume (v);
        setMarqueeStatus ("VOLUME: " + juce::String ((int) std::lround (v * 100.0f)) + "%", 1.2);
        notifyUserStateChanged();
    }
}

bool WinampModule::keyPressed (const juce::KeyPress& key)
{
    // Never hijack Ctrl/Cmd shortcuts (Ctrl+Z, Ctrl+Y, Ctrl+P, etc.)
    if (key.getModifiers().isCommandDown() || key.getModifiers().isCtrlDown() || key.getModifiers().isAltDown())
        return false;

    const auto ch = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
    if (ch == 'h')
    {
        openPlaylistHub (0);
        return true;
    }
    if (key == juce::KeyPress::spaceKey || ch == 'c')
    {
        y2k::ach::reportWinampUsed();
        if (dispatchFollowSystemTransportForTest (HitZone::btnPause))
            return true;
        engine_.togglePlayPause();
        return true;
    }
    if (ch == 'z')
    {
        if (dispatchFollowSystemTransportForTest (HitZone::btnPrev))
            return true;
        engine_.prevTrack();
        return true;
    }
    if (ch == 'x')
    {
        if (dispatchFollowSystemTransportForTest (HitZone::btnPlay))
            return true;
        if (shouldPlayActionRestartAudio (engine_.isCurrentTrackStream(), engine_.getPlayState()))
            engine_.play();
        return true;
    }
    if (ch == 'v') { engine_.stop();      return true; }
    if (ch == 'b')
    {
        if (dispatchFollowSystemTransportForTest (HitZone::btnNext))
            return true;
        engine_.nextTrack();
        return true;
    }
    if (ch == 's')
    {
        engine_.setShuffle (! engine_.isShuffle());
        setMarqueeStatus (engine_.isShuffle() ? "SHUFFLE: ON" : "SHUFFLE: OFF");
        notifyUserStateChanged();
        return true;
    }
    if (ch == 'r')
    {
        engine_.setRepeat (! engine_.isRepeat());
        setMarqueeStatus (engine_.isRepeat() ? "REPEAT: ON" : "REPEAT: OFF");
        notifyUserStateChanged();
        return true;
    }

    if (key == juce::KeyPress::upKey && engine_.getTrackCount() > 0)
    {
        selectedTrackIdx_ = juce::jlimit (0, engine_.getTrackCount() - 1,
                                          selectedTrackIdx_ <= 0 ? 0 : selectedTrackIdx_ - 1);
        ensurePlaylistSelectionVisible (currentPlaylistVisibleRows());
        repaintFrameContent();
        return true;
    }
    if (key == juce::KeyPress::downKey && engine_.getTrackCount() > 0)
    {
        selectedTrackIdx_ = juce::jlimit (0, engine_.getTrackCount() - 1, selectedTrackIdx_ + 1);
        ensurePlaylistSelectionVisible (currentPlaylistVisibleRows());
        repaintFrameContent();
        return true;
    }
    if (key == juce::KeyPress::returnKey && selectedTrackIdx_ >= 0 && selectedTrackIdx_ < engine_.getTrackCount())
    {
        activatePlaylistTrack (selectedTrackIdx_);
        return true;
    }
    if ((key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        && selectedTrackIdx_ >= 0 && selectedTrackIdx_ < engine_.getTrackCount())
    {
        removePlaylistTrackAt (selectedTrackIdx_);
        return true;
    }

    return false;
}

void WinampModule::ensurePlaylistSelectionVisible (int visibleRows)
{
    if (selectedTrackIdx_ < 0)
        return;
    if (selectedTrackIdx_ < plScrollRow_)
        plScrollRow_ = selectedTrackIdx_;
    else if (selectedTrackIdx_ >= plScrollRow_ + visibleRows)
        plScrollRow_ = selectedTrackIdx_ - visibleRows + 1;
}

// ============================================================================
// Drag & Drop (audio files / folders / playlists / .wsz skins)
// ============================================================================
bool WinampModule::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& path : files)
    {
        juce::File f (path);
        if (f.isDirectory())
            return true;
        const auto ext = f.getFileExtension().toLowerCase();
        if (ext == ".wsz" || ext == ".zip" || ext == ".wmz"
            || y2k::winamp::WinampAudioEngine::isLikelyAudioOrPlaylistFile (f))
            return true;
    }
    return false;
}

void WinampModule::fileDragEnter (const juce::StringArray&, int, int)
{
    fileDragOver_ = true;
    repaint();
}

void WinampModule::fileDragExit (const juce::StringArray&)
{
    fileDragOver_ = false;
    repaint();
}

bool WinampModule::playWelcomeFile (const juce::File& file)
{
    if (previewOnly_)
        return false;
    // A pre-existing deck may still have its delayed startup callback pending.
    externalSeedReceived_ = true;
    const bool addSystemRow = uncommittedWelcomeLaunch_ && steamDemoPath_ != juce::File {}
                           && ! userRemovedSystemFollowEntry_ && engine_.getTrackCount() == 0;
    if (! engine_.playLocalFileOnce (file))
        return false;
    if (file == steamDemoPath_) userRemovedSteamDemo_ = false;
    if (addSystemRow)
    {
        engine_.insertTrackAt (0, y2k::winamp::WinampAudioEngine::makeSystemFollowEntry());
        syncFollowSystemWithPlaylistEntry (false, false);
        observeSteamDemoQueue (false);
    }
    selectedTrackIdx_ = engine_.getCurrentIndex();
    ensurePlaylistSelectionVisible (currentPlaylistVisibleRows());
    notifyUserStateChanged();
    return true;
}

int WinampModule::importDroppedAudioFiles (const juce::StringArray& files, bool isFreshFirstLoad)
{
    externalSeedReceived_ = true;

    juce::Array<juce::File> audioItems;
    for (const auto& path : files)
    {
        juce::File f (path);
        const auto ext = f.getFileExtension().toLowerCase();
        if (ext == ".wsz" || ext == ".zip" || ext == ".wmz")
            continue;
        audioItems.add (f);
    }

    if (audioItems.isEmpty())
        return 0;

    y2k::winamp::WinampAudioEngine::AddFilesResult res;
    if (isFreshFirstLoad && ! requireExplicitPlayback)
    {
        engine_.populateDefaultStarterPlaylist (audioItems, &res);
        engine_.setEqEnabled (true);
        plScrollRow_ = 0;
        if (res.addedCount > 0)
        {
            selectedTrackIdx_ = 0;
            setMarqueeStatus ("ADDED " + juce::String (res.addedCount) + " TRACK(S)", 2.0);
            engine_.selectAndPlay (0);
            notifyUserStateChanged();
        }
        else if (engine_.getTrackCount() > 0)
        {
            selectedTrackIdx_ = 0;
        }
    }
    else
    {
        res = engine_.addFilesChecked (audioItems);
        if (res.addedCount > 0)
        {
            const int playIdx = (res.firstAddedIndex >= 0 && res.firstAddedIndex < engine_.getTrackCount())
                                    ? res.firstAddedIndex
                                    : 0;
            selectedTrackIdx_ = playIdx;
            ensurePlaylistSelectionVisible (currentPlaylistVisibleRows());
            setMarqueeStatus ("ADDED " + juce::String (res.addedCount) + " TRACK(S)", 2.0);
            if (! requireExplicitPlayback)
                engine_.selectAndPlay (playIdx);
            notifyUserStateChanged();
        }
    }

    if (! res.unsupportedFiles.isEmpty())
        showUnsupportedAudioAlert (res.unsupportedFiles);

    repaint();
    return res.addedCount;
}

void WinampModule::filesDropped (const juce::StringArray& files, int x, int y)
{
    fileDragOver_ = false;
    juce::Array<juce::File> audioItems;
    juce::File skinFile;

    for (const auto& path : files)
    {
        juce::File f (path);
        const auto ext = f.getFileExtension().toLowerCase();
        if (ext == ".wsz" || ext == ".zip" || ext == ".wmz")
            skinFile = f;
        else
            audioItems.add (f);
    }

    if (skinFile.existsAsFile())
    {
        const auto cached = y2k::winamp::WinampSkinMuseumClient::importLocalSkinToCache (skinFile);
        applySkinFile (cached, y2k::winamp::formatSkinDisplayName (cached.getFileName()));
        if (skinBrowser_ != nullptr)
            skinBrowser_->refreshLocalTabIfActive();
    }

    if (! audioItems.isEmpty())
    {
        const bool wasEmpty = (engine_.getTrackCount() == 0);
        const auto res = engine_.addFilesChecked (audioItems);
        if (res.addedCount > 0)
        {
            setMarqueeStatus ("ADDED " + juce::String (res.addedCount) + " TRACK(S)", 2.0);
            if (wasEmpty)
            {
                const int playIdx = (res.firstAddedIndex >= 0 && res.firstAddedIndex < engine_.getTrackCount())
                                        ? res.firstAddedIndex
                                        : 0;
                selectedTrackIdx_ = playIdx;
                if (! requireExplicitPlayback)
                    engine_.selectAndPlay (playIdx);
            }
            notifyUserStateChanged();
        }
        if (! res.unsupportedFiles.isEmpty())
            showUnsupportedAudioAlert (res.unsupportedFiles, localAreaToGlobal (juce::Rectangle<int> (x, y, 1, 1)));
    }

    repaint();
}

// ============================================================================
// Skins & Popups (ALL PopupMenus styled with PinkXP LookAndFeel + Fullscreen Safe Area)
// ============================================================================
void WinampModule::openPlaylistHub (int initialTab)
{
    const int clampedTab = juce::jlimit (0, 1, initialTab);
    if (playlistHub_ != nullptr)
    {
        playlistHub_->selectTab (clampedTab);
        playlistHub_->refreshLiveQueueView();
        playlistHub_->setVisible (true);
        playlistHub_->toFront (true);
        return;
    }

    if (mediaSourceClient_ == nullptr)
        mediaSourceClient_ = std::make_unique<y2k::winamp::WinampMediaSourceClient>();

    juce::Component::SafePointer<WinampModule> safe (this);
    y2k::winamp::WinampPlaylistHubWindow::Callbacks cbs;
    cbs.onQueueMutated = [safe]
    {
        if (auto* self = safe.getComponent())
        {
            self->observeSteamDemoQueue (true); // Includes same-size queue replacement.
            if (self->followSystemPlaying_ && ! self->hasSystemFollowPlaylistEntry())
            {
                self->userRemovedSystemFollowEntry_ = true;
                self->syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/false);
            }
            self->selectedTrackIdx_ = self->engine_.getCurrentIndex();
            self->updateTimerCadence();
            self->notifyUserStateChanged();
            self->repaint();
        }
    };
    cbs.onBufferSecondsChanged = [safe] (float sec)
    {
        if (auto* self = safe.getComponent())
            self->setRadioBufferSeconds (sec, true);
    };
    cbs.onTransportPrev = [safe]
    {
        if (auto* self = safe.getComponent())
            if (! self->dispatchFollowSystemTransportForTest (HitZone::btnPrev))
                self->engine_.prevTrack();
    };
    cbs.onTransportPlayPause = [safe]
    {
        if (auto* self = safe.getComponent())
            if (! self->dispatchFollowSystemTransportForTest (HitZone::btnPause))
                self->engine_.togglePlayPause();
    };
    cbs.onTransportStop = [safe]
    {
        if (auto* self = safe.getComponent())
            self->engine_.stop();
    };
    cbs.onTransportNext = [safe]
    {
        if (auto* self = safe.getComponent())
            if (! self->dispatchFollowSystemTransportForTest (HitZone::btnNext))
                self->engine_.nextTrack();
    };
    cbs.onWindowClosed = [safe]
    {
        juce::MessageManager::callAsync ([safe]
        {
            if (auto* self = safe.getComponent())
                self->playlistHub_.reset();
        });
    };

    const auto anchorBounds = (getTopLevelComponent() != nullptr)
                                  ? getTopLevelComponent()->getScreenBounds()
                                  : getScreenBounds();
    playlistHub_ = std::make_unique<y2k::winamp::WinampPlaylistHubWindow> (
        engine_, playlistLibrary_, *mediaSourceClient_, anchorBounds, clampedTab, std::move (cbs));
}

void WinampModule::openSkinBrowser()
{
    if (skinBrowser_ != nullptr)
    {
        skinBrowser_->setVisible (true);
        skinBrowser_->toFront (true);
        return;
    }

    if (museumClient_ == nullptr)
        museumClient_ = std::make_unique<y2k::winamp::WinampSkinMuseumClient>();

    juce::Component::SafePointer<WinampModule> safe (this);
    y2k::winamp::WinampSkinBrowserWindow::Callbacks cbs;
    cbs.onApplySkinFile = [safe] (const juce::File& wsz, const juce::String& dispName)
    {
        if (auto* self = safe.getComponent())
            self->applySkinFile (wsz, dispName);
    };
    cbs.onResetBuiltInSkin = [safe]
    {
        if (auto* self = safe.getComponent())
            self->resetToBuiltInSkin();
    };
    cbs.onSkinDeleted = [safe] (const juce::File& deletedFile)
    {
        if (auto* self = safe.getComponent())
        {
            if (self->activeSkinPath_.isNotEmpty()
                && juce::File (self->activeSkinPath_) == deletedFile)
            {
                self->resetToBuiltInSkin();
                self->setMarqueeStatus ("SKIN DELETED -> BUILT-IN", 2.5);
            }
        }
    };
    cbs.onWindowClosed = [safe]
    {
        juce::MessageManager::callAsync ([safe]
        {
            if (auto* self = safe.getComponent())
                self->skinBrowser_.reset();
        });
    };

    const auto anchorBounds = (getTopLevelComponent() != nullptr)
                                  ? getTopLevelComponent()->getScreenBounds()
                                  : getScreenBounds();
    skinBrowser_ = std::make_unique<y2k::winamp::WinampSkinBrowserWindow> (
        *museumClient_, anchorBounds, std::move (cbs));
}

void WinampModule::rollRandomSkinDirect()
{
    if (museumClient_ == nullptr)
        museumClient_ = std::make_unique<y2k::winamp::WinampSkinMuseumClient>();

    setMarqueeStatus ("FETCHING RANDOM SKIN...", 10.0);
    juce::Component::SafePointer<WinampModule> safe (this);
    museumClient_->fetchRandomSkinAsync ([safe] (bool ok,
                                                 y2k::winamp::MuseumSkinInfo info,
                                                 juce::File localWsz,
                                                 juce::String err)
    {
        auto* self = safe.getComponent();
        if (self == nullptr)
            return;

        if (! ok || ! localWsz.existsAsFile())
        {
            self->setMarqueeStatus ("SKIN ERR: " + err.toUpperCase(), 3.0);
            return;
        }
        self->applySkinFile (localWsz, info.displayName);
        if (self->skinBrowser_ != nullptr)
            self->skinBrowser_->refreshLocalTabIfActive();
    });
}

void WinampModule::syncWmpRuntimeBounds()
{
    if (! isUsingWmpFreeformSkin())
        return;

    const auto newSize = computeClusterPixelSize();
    if (isFloating())
    {
        if (auto* top = getTopLevelComponent())
        {
            const auto oldWin = top->getBounds();
            auto tl = oldWin.getTopLeft();
            const auto total = juce::Desktop::getInstance().getDisplays().getTotalBounds (true);
            if (! total.isEmpty())
            {
                const int minVisible = 40;
                tl.x = juce::jlimit (total.getX() - newSize.x + minVisible,
                                     total.getRight() - minVisible, tl.x);
                tl.y = juce::jlimit (total.getY(),
                                     juce::jmax (total.getY(), total.getBottom() - minVisible), tl.y);
            }
            const juce::Rectangle<int> nextWin (tl.x, tl.y, newSize.x, newSize.y);
            if (nextWin != oldWin)
                top->setBounds (nextWin);
            else if (getWidth() != newSize.x || getHeight() != newSize.y)
                setSize (newSize.x, newSize.y);
        }
        else
        {
            setSize (newSize.x, newSize.y);
        }
    }
    else
    {
        const auto oldB = getBounds();
        int nx = oldB.getX();
        int ny = oldB.getY();
        if (auto* parent = getParentComponent())
        {
            juce::Rectangle<int> canvas = parent->getLocalBounds();
            if (auto* ws = dynamic_cast<ModuleWorkspace*> (parent))
                canvas = ws->getCanvasArea();
            if (! canvas.isEmpty())
            {
                nx = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - newSize.x), nx);
                ny = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - newSize.y), ny);
            }
            const juce::Rectangle<int> nextB (nx, ny, newSize.x, newSize.y);
            if (nextB != oldB)
            {
                setBounds (nextB);
                parent->repaint (oldB.getUnion (nextB));
            }
        }
        else
        {
            setSize (newSize.x, newSize.y);
        }
    }
    repaint();
}

bool WinampModule::loadWmpSkinInternal (const juce::File& wmzFile, const juce::String& displayName)
{
    juce::String err;
    auto wmpSkin = y2k::winamp::WmpSkin::loadFromFile (wmzFile, &err);
    if (wmpSkin == nullptr)
        return false;

    if (displayName.isNotEmpty() && wmpSkin->title.isEmpty())
        wmpSkin->title = displayName;

    juce::Component::SafePointer<WinampModule> safe (this);
    y2k::winamp::WmpSkinRuntime::Callbacks cbs;
    cbs.onRequestClose = [safe]
    {
        // 严禁在 QuickJS 脚本栈帧（如 view.close()）内同步销毁 WinampModule 自身，
        // 统一异步投递到下一轮消息循环执行关闭。
        juce::MessageManager::callAsync ([safe]
        {
            if (auto* self = safe.getComponent())
            {
                if (self->onCloseClicked)
                {
                    auto cb = self->onCloseClicked;
                    cb (*self);
                }
            }
        });
    };
    cbs.onRequestMinimize = [safe]
    {
        if (auto* self = safe.getComponent())
            self->minimizeWinampWindow();
    };
    cbs.onRequestOpenPlaylistHub = [safe]
    {
        if (auto* self = safe.getComponent())
            self->openPlaylistHub (0);
    };
    cbs.onBoundsChanged = [safe]
    {
        if (auto* self = safe.getComponent())
            self->syncWmpRuntimeBounds();
    };
    cbs.onNeedsRepaint = [safe]
    {
        if (auto* self = safe.getComponent())
            self->repaintFrameContent();
    };
    cbs.onAudioStateMutated = [safe]
    {
        if (auto* self = safe.getComponent())
            self->notifyUserStateChanged();
    };
    cbs.onExternalUrlBlocked = [safe] (const juce::String& url)
    {
        if (auto* self = safe.getComponent())
            self->handleExternalUrlBlocked (url);
    };

    auto runtime = std::make_unique<y2k::winamp::WmpSkinRuntime> (std::move (wmpSkin), engine_, std::move (cbs));
    if (! runtime->isValid())
        return false;

    uncloakHostAndDismissOverlay();
    wmpDraggingControl_ = false;
    wmpRuntime_ = std::move (runtime);
    activeSkinPath_ = wmzFile.getFullPathName();
    return true;
}

bool WinampModule::applySkinFileForTest (const juce::File& file, const juce::String& displayName)
{
    applySkinFile (file, displayName);
    return activeSkinPath_ == file.getFullPathName();
}

void WinampModule::applySkinFile (const juce::File& skinFile, const juce::String& displayName)
{
    if (skinFile.hasFileExtension (".wmz") || y2k::winamp::WmpSkin::isWmpSkinArchive (skinFile))
    {
        if (! loadWmpSkinInternal (skinFile, displayName))
        {
            setMarqueeStatus ("WMP SKIN LOAD FAILED", 3.0);
            return;
        }

        syncWmpRuntimeBounds();
        updateTimerCadence();
        repaint();
        notifyUserStateChanged();
        y2k::ach::reportWinampSkinApplied();
        return;
    }

    juce::String err;
    auto loaded = y2k::winamp::WinampSkin::loadFromFile (skinFile, &err);
    if (loaded == nullptr)
    {
        setMarqueeStatus ("SKIN LOAD FAILED", 3.0);
        return;
    }

    const bool wasWmp = isUsingWmpFreeformSkin();
    wmpRuntime_.reset();
    wmpDraggingControl_ = false;

    if (displayName.isNotEmpty())
        loaded->skinName = displayName;
    skin_ = std::move (loaded);
    activeSkinPath_ = skinFile.getFullPathName();
    y2k::ach::reportWinampSkinApplied();
    if (wasWmp)
        syncBoundsToCurrentLayout (false);
    setMarqueeStatus ("SKIN: " + skin_->skinName.toUpperCase(), 2.5);
    updateTimerCadence();
    repaint();
    notifyUserStateChanged();
}

void WinampModule::resetToBuiltInSkin()
{
    const bool wasWmp = isUsingWmpFreeformSkin();
    wmpRuntime_.reset();
    wmpDraggingControl_ = false;

    skin_.reset();
    activeSkinPath_.clear();
    if (wasWmp)
        syncBoundsToCurrentLayout (false);
    setMarqueeStatus ("SKIN: IISAAC Y2K HD", 2.5);
    updateTimerCadence();
    repaint();
    notifyUserStateChanged();
}

void WinampModule::resetToBuiltInDefaultSkinForLayoutPreset (juce::Rectangle<int> targetTileBounds)
{
    // Directive 1: Switching to any layout preset containing Winamp automatically resets Winamp
    // to its original built-in default vector skin (preventing shaped .wsz/.wmz skin clipping),
    // WITHOUT deleting the user's playlist and WITHOUT modifying global app theme/skin/backdrop!
    uncloakHostAndDismissOverlay();
    wmpRuntime_.reset();
    wmpDraggingControl_ = false;
    skin_.reset();
    activeSkinPath_.clear();
    compactSavedLayout_ = {};
    dockLayout_.resetToDefaultLayout();

    // Fit scale cleanly into targetTileBounds if provided so Main + EQ + PL render with zero clipping
    if (! targetTileBounds.isEmpty() && targetTileBounds.getWidth() > 0 && targetTileBounds.getHeight() > 0)
    {
        const float baseW = (float) y2k::winamp::kMainWidth;
        const float baseH = (float) (y2k::winamp::kMainHeight + y2k::winamp::kEqHeight + 116);
        const float fitX  = (float) targetTileBounds.getWidth()  / juce::jmax (1.0f, baseW);
        const float fitY  = (float) targetTileBounds.getHeight() / juce::jmax (1.0f, baseH);
        const float fit   = juce::jlimit (0.50f, 1.50f, juce::jmin (fitX, fitY));
        renderScale_      = quantizeRenderScale (fit);
        wheelTargetScale_ = renderScale_;
        cancelWheelScaleAnimation();
        wheelScaleGestureActive_ = false;
    }

    syncBoundsToCurrentLayout (false);
    setMarqueeStatus ("SKIN: IISAAC Y2K HD", 2.0);
    updateTimerCadence();
    repaint();
    notifyUserStateChanged();
}

// ============================================================================
// Right-click PopupMenu Free-Scale Slider (PinkXP 2px hard-border pixel style)
// ============================================================================
class WinampModule::ScaleSliderMenuItem final : public juce::PopupMenu::CustomComponent
{
public:
    ScaleSliderMenuItem (WinampModule& owner, bool enabled)
        : juce::PopupMenu::CustomComponent (false /*isTriggeredAutomatically*/),
          owner_ (&owner),
          enabled_ (enabled)
    {
        setMouseCursor (enabled_ ? juce::MouseCursor::PointingHandCursor
                                 : juce::MouseCursor::NormalCursor);
    }

    ~ScaleSliderMenuItem() override
    {
        finishDragCommit();
    }

    void getIdealSize (int& idealWidth, int& idealHeight) override
    {
        idealWidth  = juce::jmax (232, PinkXP::ui (248));
        idealHeight = juce::jmax (30,  PinkXP::ui (32));
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds();
        const auto* self = owner_.getComponent();
        const float scale = (self != nullptr) ? self->getRenderScale() : 1.0f;
        const int pct = (int) std::lround (scale * 100.0f);

        if (enabled_ && (dragging_ || hovered_))
        {
            g.setColour (PinkXP::pink100.withAlpha (0.35f));
            g.fillRect (bounds.reduced (2, 1));
        }

        const auto labelStr = y2k::tr ("Zoom");
        const auto valueStr = juce::String (pct) + "%";
        const auto font     = PinkXP::SymbolGlyphs::getFont (labelStr, 10.5f, juce::Font::bold);
        const auto valFont  = PinkXP::getFont (10.5f, juce::Font::bold);

        const int padX   = PinkXP::ui (10);
        const int labelW = juce::jmax (PinkXP::ui (42),
                                       (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (labelStr, font)) + PinkXP::ui (6));
        const int valW   = juce::jmax (PinkXP::ui (40),
                                       (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth ("300%", valFont)) + PinkXP::ui (4));

        auto row = bounds.reduced (padX, 0);
        const auto labelArea = row.removeFromLeft (labelW);
        const auto valArea   = row.removeFromRight (valW);
        const auto trackArea = computeTrackBounds (row);

        const auto textCol = enabled_ ? PinkXP::ink : PinkXP::ink.withAlpha (0.45f);
        g.setColour (textCol);
        PinkXP::SymbolGlyphs::drawText (g, labelStr, labelArea, juce::Justification::centredLeft, font);
        g.setColour (textCol);
        PinkXP::SymbolGlyphs::drawText (g, valueStr, valArea, juce::Justification::centredRight, valFont);

        // Hard 2px sunken pixel track (no gradients, no rounded corners)
        PinkXP::drawSunken (g, trackArea, PinkXP::content);

        const auto inner = trackArea.reduced (2);
        const float span = WinampModule::kMaxRenderScale - WinampModule::kMinRenderScale;
        const float norm = juce::jlimit (0.0f, 1.0f, (scale - WinampModule::kMinRenderScale) / span);

        const int fillW = juce::jlimit (0, inner.getWidth(),
                                        (int) std::lround ((float) inner.getWidth() * norm));
        if (fillW > 0 && inner.getHeight() > 0)
        {
            const auto fill = enabled_ ? PinkXP::sel : PinkXP::shdw;
            if (PinkXP::Millennium::enabled())
                PinkXP::Millennium::drawCell (g, inner.withWidth (fillW), fill, true);
            else
            {
                g.setColour (fill);
                g.fillRect (inner.getX(), inner.getY(), fillW, inner.getHeight());
            }
        }

        // Subtle 100% (1.0x) reference tick mark on the track
        const float oneXNorm = (1.0f - WinampModule::kMinRenderScale) / span;
        const int   oneX     = inner.getX() + (int) std::lround ((float) inner.getWidth() * oneXNorm);
        g.setColour (PinkXP::dark.withAlpha (0.55f));
        g.fillRect (oneX, trackArea.getY() - 2, 1, 2);
        g.fillRect (oneX, trackArea.getBottom(), 1, 2);

        // Crisp raised/pressed pixel thumb
        const int thumbW = PinkXP::Millennium::enabled() ? juce::jmax (10, PinkXP::ui (12))
                                                         : juce::jmax (8, PinkXP::ui (9));
        const int thumbH = juce::jmax (14, trackArea.getHeight() + PinkXP::ui (4));
        const int travel = juce::jmax (1, inner.getWidth() - thumbW);
        const int thumbX = inner.getX() + (int) std::lround ((float) travel * norm);
        const int thumbY = trackArea.getCentreY() - thumbH / 2;
        const juce::Rectangle<int> thumb (thumbX, thumbY, thumbW, thumbH);

        if (PinkXP::Millennium::enabled())
            PinkXP::Millennium::drawGrip (g, thumb, enabled_ && hovered_
                ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, .22f) : PinkXP::btnFace, false, dragging_);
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
        if (! enabled_ || ! e.mods.isLeftButtonDown())
            return;
        if (auto* self = owner_.getComponent())
        {
            self->cancelWheelScaleAnimation();
            self->flushWheelScaleGesture (true);
            dragging_       = true;
            dragStartScale_ = self->getRenderScale();
            self->beginUndoGesture();
            applyFromX (e.x);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! enabled_ || ! dragging_)
            return;
        applyFromX (e.x);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        finishDragCommit();
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! enabled_ || ! e.mods.isLeftButtonDown())
            return;
        dragging_ = false;
        if (auto* self = owner_.getComponent())
        {
            self->cancelWheelScaleAnimation();
            self->flushWheelScaleGesture (false);
            self->applyRenderScale (1.0f, /*recordUndo=*/ true, /*coalesceUndo=*/ false,
                                    nullptr, /*keepFloatingOriginFixed=*/ true);
            self->wheelTargetScale_ = self->renderScale_;
            repaint();
        }
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel) override
    {
        if (! enabled_ || std::abs (wheel.deltaY) < 1.0e-5f)
            return;
        if (auto* self = owner_.getComponent())
        {
            self->stepRenderScaleByWheel (wheel, /*animateIfVisible=*/ false);
            repaint();
        }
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
        const auto labelStr = y2k::tr ("Zoom");
        const auto font     = PinkXP::SymbolGlyphs::getFont (labelStr, 10.5f, juce::Font::bold);
        const auto valFont  = PinkXP::getFont (10.5f, juce::Font::bold);

        const int padX   = PinkXP::ui (10);
        const int labelW = juce::jmax (PinkXP::ui (42),
                                       (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (labelStr, font)) + PinkXP::ui (6));
        const int valW   = juce::jmax (PinkXP::ui (40),
                                       (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth ("300%", valFont)) + PinkXP::ui (4));

        auto row = bounds.reduced (padX, 0);
        row.removeFromLeft (labelW);
        row.removeFromRight (valW);
        return computeTrackBounds (row);
    }

    void applyFromX (int localX)
    {
        auto* self = owner_.getComponent();
        if (self == nullptr)
            return;
        const auto inner = getTrackArea().reduced (2);
        if (inner.getWidth() <= 1)
            return;
        const float t = juce::jlimit (0.0f, 1.0f,
                                      (float) (localX - inner.getX()) / (float) inner.getWidth());
        float next = WinampModule::kMinRenderScale
                   + t * (WinampModule::kMaxRenderScale - WinampModule::kMinRenderScale);
        // Gentle magnetic snap onto exact 100% (1.0x) when dragging right over the 1x tick
        if (std::abs (next - 1.0f) <= 0.015f)
            next = 1.0f;
        self->applyRenderScale (next, /*recordUndo=*/ false, /*coalesceUndo=*/ false,
                                nullptr, /*keepFloatingOriginFixed=*/ true);
        self->wheelTargetScale_ = self->renderScale_;
        repaint();
    }

    void finishDragCommit()
    {
        if (! dragging_)
            return;
        dragging_ = false;
        if (auto* self = owner_.getComponent())
        {
            if (std::abs (self->getRenderScale() - dragStartScale_) > 1.0e-4f)
                self->commitInlineLayoutChange ("Scale Winamp Player");
            else if (self->onParamGestureEnded)
                self->onParamGestureEnded (*self);
        }
    }

    juce::Component::SafePointer<WinampModule> owner_;
    bool  enabled_        = true;
    bool  hovered_        = false;
    bool  dragging_       = false;
    float dragStartScale_ = 1.0f;
};

bool WinampModule::toyAccepts (juce::Point<int> panelPos) const
{
    if (! ModulePanel::toyAccepts (panelPos))
        return false;
    if (isStatusToastActiveNow() && getStatusToastBoundsForTest().contains (panelPos))
        return false;

    if (isUsingWmpFreeformSkin())
    {
        const float sc = getRenderScale();
        return wmpRuntime_ != nullptr
            && wmpRuntime_->hitTestPixel (panelPos, sc)
            && ! wmpRuntime_->isInteractiveControlAt (panelPos, sc);
    }

    const auto ch = hitTestCluster (panelPos);
    if (ch.deck == DeckId::none)
        return false;

    return ch.zone == HitZone::mainVis
        || ch.zone == HitZone::mainTime
        || ch.zone == HitZone::mainMarquee
        || ch.zone == HitZone::coverArtArea
        || ch.zone == HitZone::none;
}

bool WinampModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (! toyAccepts (panelPos))
        return false;

    if (isUsingWmpFreeformSkin())
    {
        out.kind = 0;
        out.rect = getLocalBounds().toFloat();
        out.pos  = panelPos.toFloat();
        return true;
    }

    const auto ch = hitTestCluster (panelPos);
    const auto deckRc = y2k::winamp::WinampDockLayout::toScaledPixelRect (
        dockLayout_.getDeckBounds (ch.deck), getRenderScale());
    if (ch.zone == HitZone::mainVis)
        out.kind = 0;
    else if (ch.zone == HitZone::mainMarquee || ch.zone == HitZone::mainTime)
        out.kind = 1;
    else if (ch.deck == DeckId::cover || ch.zone == HitZone::coverArtArea)
        out.kind = 3;
    else
        out.kind = 2;
    out.rect = (deckRc.isEmpty() ? getLocalBounds() : deckRc).toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void WinampModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto zr = hit.rect.toNearestInt();
    if (zr.getWidth() < 12 || zr.getHeight() < 10)
        return;

    const bool playing = (engine_.getPlayState() == y2k::winamp::PlayState::playing);
    ctx.addModuleActorCapped (
        makeWinampDeckToyActor (hit.pos, zr, hit.kind, playing),
        6);
}

void WinampModule::populateMainPopupMenuItems (juce::PopupMenu& menu, bool isWmp, bool locked) const
{
    // Free Window Scale slider (50% - 300%, live drag, double-click for 100%, wheel supported)
    auto& owner = const_cast<WinampModule&> (*this);
    menu.addCustomItem (30, std::make_unique<ScaleSliderMenuItem> (owner, ! locked));
    menu.addSeparator();

    if (! isWmp)
    {
        menu.addItem (20, y2k::tr ("Show Equalizer"),    true, dockLayout_.isDeckVisible (DeckId::eq));
        menu.addItem (21, y2k::tr ("Show Playlist"),     true, dockLayout_.isDeckVisible (DeckId::playlist));
        menu.addItem (22, y2k::tr ("Show Album Art"),    true, dockLayout_.isDeckVisible (DeckId::cover));
        menu.addItem (24, y2k::tr ("Cover Style: Spinning Vinyl"),
                      dockLayout_.isDeckVisible (DeckId::cover),
                      coverArtMode_ == y2k::winamp::CoverArtMode::spinningVinyl);
        menu.addItem (23, y2k::tr ("Shade All Windows"), true, areAllVisibleDecksShaded());
    }

    menu.addSeparator();

    menu.addItem (1, y2k::tr ("Online Skin Store..."));
    menu.addItem (4, y2k::tr ("Restore Built-in Skin"), ! isUsingBuiltInSkin());
    juce::PopupMenu vis;
    static constexpr const char* items[] = { "Spectrum", "Oscilloscope", "Off", "Theme exclusive" };
    for (int i = 0; i < 4; ++i)
    {
        // Freeform players specify their own effects canvas in the skin.
        if (isWmp && (i == 1 || i == 2)) continue;
        vis.addItem (y2k::tr (isWmp && i == 0 ? "Skin" : items[i]), true,
                     isThemeExclusive() ? i == 3 : isWmp ? i == 0 : i == (int) visMode_,
                     [weak = juce::Component::SafePointer<WinampModule>(&owner), i]
                     {
                         if (weak) weak->selectVisualizer(i);
                     });
    }
    menu.addSubMenu (y2k::tr ("Mini Visualizer"), vis);
    owner.addAccentMenu (menu);

    menu.addSeparator();

    menu.addItem (15, y2k::tr ("Playlists & Global Radio..."));
    // Directive 2: Right-click Follow System toggle (item 16) removed completely;
    // playlist [SYS] entry is the single automatic source of truth (item 17 re-adds it whenever absent).
    if (! hasSystemFollowPlaylistEntry())
        menu.addItem (17, y2k::tr ("Add \"Follow System Playing\" to Playlist"));

    menu.addSeparator();
    menu.addItem (25, y2k::tr ("Toybox interaction"), true, isToyInteractionEnabled());

    menu.addSeparator();

    // 永久脱离态 Winamp 在纯仪表隐藏态下也始终允许关闭
    menu.addItem (109, y2k::tr ("Close Winamp Player"), true);
}

void WinampModule::populateMainPopupMenuForTest (juce::PopupMenu& menu) const
{
    populateMainPopupMenuItems (menu, isUsingWmpFreeformSkin(), isLayoutLockedInHost());
}

void WinampModule::showMainPopupMenu (juce::Rectangle<int> anchorScreenRect, bool includeDeleteSelectedTrack)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());

    if (onPopulateBackdropMenu)
        onPopulateBackdropMenu (menu);

    const bool locked = isLayoutLockedInHost();
    const bool isWmp  = isUsingWmpFreeformSkin();

    if (! isWmp && includeDeleteSelectedTrack)
    {
        const bool canDelete = (selectedTrackIdx_ >= 0 && selectedTrackIdx_ < engine_.getTrackCount());
        menu.addItem (110, y2k::tr ("Delete Selected Track"), canDelete);
        menu.addSeparator();
    }

    if (! isWmp)
        menu.addItem (102, y2k::tr ("Reset Magnetic Stack Layout"), ! locked);
    menu.addItem (103, y2k::tr ("Reset All Options & Playlist"), ! locked);

    menu.addSeparator();

    populateMainPopupMenuItems (menu, isWmp, locked);

    juce::Component::SafePointer<WinampModule> safe (this);
    menu.showMenuAsync (PinkXP::withFullScreenMenuArea (
                            juce::PopupMenu::Options()
                                .withTargetComponent (*this)
                                .withTargetScreenArea (anchorScreenRect),
                            *this),
                        [safe] (int r)
                        {
                            auto* self = safe.getComponent();
                            if (self == nullptr || r == 0) return;

                            switch (r)
                            {
                                case 110:
                                    self->removePlaylistTrackAt (self->selectedTrackIdx_);
                                    break;
                                case 102:
                                    if (! self->isLayoutLockedInHost())
                                        self->resetMagneticLayoutWithUndo();
                                    break;
                                case 103:
                                    if (! self->isLayoutLockedInHost())
                                        self->resetAllSettingsAndPlaylistWithUndo();
                                    break;
                                case 109:
                                    if (self->onCloseClicked)
                                    {
                                        auto cb = self->onCloseClicked;
                                        cb (*self);
                                        return;
                                    }
                                    break;

                                case 1:  self->openSkinBrowser(); break;
                                case 4:  self->resetToBuiltInSkin(); break;
                                case 15: self->openPlaylistHub (0); break;
                                case 17:
                                    self->addSystemFollowEntryToPlaylist();
                                    break;

                                case 20: self->setDeckVisibleWithUndo (DeckId::eq,       ! self->dockLayout_.isDeckVisible (DeckId::eq)); break;
                                case 21: self->setDeckVisibleWithUndo (DeckId::playlist, ! self->dockLayout_.isDeckVisible (DeckId::playlist)); break;
                                case 22: self->setDeckVisibleWithUndo (DeckId::cover,    ! self->dockLayout_.isDeckVisible (DeckId::cover)); break;
                                case 24:
                                    self->setCoverArtMode (self->coverArtMode_ == y2k::winamp::CoverArtMode::pixelCover
                                                               ? y2k::winamp::CoverArtMode::spinningVinyl
                                                               : y2k::winamp::CoverArtMode::pixelCover);
                                    self->notifyUserStateChanged();
                                    break;
                                case 25:
                                    self->setToyInteractionEnabled (! self->isToyInteractionEnabled());
                                    self->notifyUserStateChanged();
                                    break;
                                case 23: self->toggleAllDecksShadeWithUndo(); break;
                                default: break;
                            }
                        });
}

void WinampModule::showEqPresetsMenu (juce::Rectangle<int> anchorScreenRect)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    menu.addSectionHeader (y2k::tr ("EQ Presets"));

    const auto& presets = y2k::winamp::getBuiltInEqPresets();
    for (int i = 0; i < (int) presets.size(); ++i)
    {
        const auto& p = presets[(size_t) i];
        bool matched = (std::abs (engine_.getPreampDb() - p.preampDb) < 0.25f);
        if (matched)
        {
            for (int b = 0; b < y2k::winamp::kEqBandCount; ++b)
            {
                if (std::abs (engine_.getEqBandDb (b) - p.bandsDb[(size_t) b]) >= 0.25f)
                {
                    matched = false;
                    break;
                }
            }
        }
        menu.addItem (i + 1, y2k::tr (p.name), true, matched);
    }

    juce::Component::SafePointer<WinampModule> safe (this);
    menu.showMenuAsync (PinkXP::withFullScreenMenuArea (
                            juce::PopupMenu::Options()
                                .withTargetComponent (*this)
                                .withTargetScreenArea (anchorScreenRect),
                            *this),
                        [safe] (int r)
                        {
                            auto* self = safe.getComponent();
                            if (self == nullptr || r <= 0) return;
                            const auto& list = y2k::winamp::getBuiltInEqPresets();
                            if (r - 1 < (int) list.size())
                            {
                                self->engine_.applyEqPreset (list[(size_t) (r - 1)]);
                                self->engine_.setEqEnabled (true);
                                self->setMarqueeStatus ("EQ PRESET: " + juce::String (list[(size_t) (r - 1)].name).toUpperCase(), 2.0);
                                self->repaintFrameContent();
                                self->notifyUserStateChanged();
                            }
                        });
}

void WinampModule::showPlAddMenu (juce::Rectangle<int> anchorScreenRect)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    menu.addItem (10, y2k::tr ("Playlists & Global Radio..."));
    menu.addItem (11, y2k::tr ("Browse Global Radio..."));
    menu.addSeparator();
    menu.addItem (1, y2k::tr ("Add Audio Files..."));
    menu.addItem (2, y2k::tr ("Add Folder..."));
    menu.addItem (3, y2k::tr ("Open Radio Stream URL..."));

    juce::Component::SafePointer<WinampModule> safe (this);
    menu.showMenuAsync (PinkXP::withFullScreenMenuArea (
                            juce::PopupMenu::Options()
                                .withTargetComponent (*this)
                                .withTargetScreenArea (anchorScreenRect),
                            *this),
                        [safe, anchorScreenRect] (int r)
                        {
                            auto* self = safe.getComponent();
                            if (self == nullptr) return;
                            if (r == 10)      self->openPlaylistHub (0);
                            else if (r == 11) self->openPlaylistHub (1);
                            else if (r == 1)  self->launchAddAudioFilesDialog (anchorScreenRect);
                            else if (r == 2)  self->launchAddFolderDialog (anchorScreenRect);
                            else if (r == 3)  self->launchOpenRadioUrlDialog (anchorScreenRect);
                        });
}

void WinampModule::showPlRemMenu (juce::Rectangle<int> anchorScreenRect)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    menu.addItem (1, y2k::tr ("Remove Selected Track"),
                  selectedTrackIdx_ >= 0 && selectedTrackIdx_ < engine_.getTrackCount());
    menu.addItem (2, y2k::tr ("Clear Playlist"), engine_.getTrackCount() > 0);

    juce::Component::SafePointer<WinampModule> safe (this);
    menu.showMenuAsync (PinkXP::withFullScreenMenuArea (
                            juce::PopupMenu::Options()
                                .withTargetComponent (*this)
                                .withTargetScreenArea (anchorScreenRect),
                            *this),
                        [safe] (int r)
                        {
                            auto* self = safe.getComponent();
                            if (self == nullptr) return;
                            if (r == 1)
                            {
                                self->removePlaylistTrackAt (self->selectedTrackIdx_);
                            }
                            else if (r == 2)
                            {
                                if (self->hasSystemFollowPlaylistEntry())
                                    self->userRemovedSystemFollowEntry_ = true;
                                self->engine_.clearPlaylist();
                                self->selectedTrackIdx_ = -1;
                                self->plScrollRow_ = 0;
                                self->syncFollowSystemWithPlaylistEntry (/*allowAutoOpenCover=*/false, /*showStatusMarquee=*/true);
                                self->notifyUserStateChanged();
                            }
                        });
}

void WinampModule::showPlSelMenu (juce::Rectangle<int> anchorScreenRect)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    menu.addItem (1, y2k::tr ("Jump to Current Track"), engine_.getCurrentIndex() >= 0);

    juce::Component::SafePointer<WinampModule> safe (this);
    menu.showMenuAsync (PinkXP::withFullScreenMenuArea (
                            juce::PopupMenu::Options()
                                .withTargetComponent (*this)
                                .withTargetScreenArea (anchorScreenRect),
                            *this),
                        [safe] (int r)
                        {
                            auto* self = safe.getComponent();
                            if (self == nullptr || r != 1) return;
                            self->selectedTrackIdx_ = self->engine_.getCurrentIndex();
                            self->ensurePlaylistSelectionVisible (self->currentPlaylistVisibleRows());
                            self->repaintFrameContent();
                        });
}

void WinampModule::showPlMiscMenu (juce::Rectangle<int> anchorScreenRect)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    menu.addItem (1, y2k::tr ("Sort Playlist by Name"), engine_.getTrackCount() > 1);
    menu.addItem (2, y2k::tr ("Reverse Playlist"), engine_.getTrackCount() > 1);
    menu.addItem (3, y2k::tr ("Randomize Playlist"), engine_.getTrackCount() > 1);
    menu.addSeparator();
    menu.addItem (4, y2k::tr ("Online Skin Store..."));
    menu.addItem (5, y2k::tr ("Random Online Skin"));

    juce::Component::SafePointer<WinampModule> safe (this);
    menu.showMenuAsync (PinkXP::withFullScreenMenuArea (
                            juce::PopupMenu::Options()
                                .withTargetComponent (*this)
                                .withTargetScreenArea (anchorScreenRect),
                            *this),
                        [safe] (int r)
                        {
                            auto* self = safe.getComponent();
                            if (self == nullptr) return;
                            if (r == 1)      { self->engine_.sortPlaylistByName();     self->notifyUserStateChanged(); }
                            else if (r == 2) { self->engine_.reversePlaylist();        self->notifyUserStateChanged(); }
                            else if (r == 3) { self->engine_.randomizePlaylistOrder(); self->notifyUserStateChanged(); }
                            else if (r == 4) { self->openSkinBrowser(); }
                            else if (r == 5) { self->rollRandomSkinDirect(); }
                        });
}

void WinampModule::showPlListMenu (juce::Rectangle<int> anchorScreenRect)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    menu.addItem (10, y2k::tr ("Playlists & Global Radio..."));
    menu.addItem (11, y2k::tr ("Global Free Radio..."));

    const auto& savedLists = playlistLibrary_.getPlaylists();
    if (! savedLists.empty())
    {
        juce::PopupMenu savedSub;
        savedSub.setLookAndFeel (&getPinkXPLookAndFeel());
        for (int i = 0; i < (int) savedLists.size() && i < 40; ++i)
        {
            const auto& pl = savedLists[(size_t) i];
            savedSub.addItem (1000 + i, pl.name + " (" + juce::String ((int) pl.tracks.size()) + ")");
        }
        menu.addSubMenu (y2k::tr ("Saved Playlists"), savedSub);
    }

    menu.addSeparator();
    menu.addItem (1, y2k::tr ("Load Playlist (.m3u / .pls)..."));
    menu.addItem (2, y2k::tr ("Save Playlist (.m3u)..."), engine_.getTrackCount() > 0);
    menu.addItem (3, y2k::tr ("Open Radio Stream URL..."));

    juce::Component::SafePointer<WinampModule> safe (this);
    menu.showMenuAsync (PinkXP::withFullScreenMenuArea (
                            juce::PopupMenu::Options()
                                .withTargetComponent (*this)
                                .withTargetScreenArea (anchorScreenRect),
                            *this),
                        [safe, anchorScreenRect] (int r)
                        {
                            auto* self = safe.getComponent();
                            if (self == nullptr) return;
                            if (r == 10)      self->openPlaylistHub (0);
                            else if (r == 11) self->openPlaylistHub (1);
                            else if (r == 1)  self->launchLoadPlaylistDialog();
                            else if (r == 2)  self->launchSavePlaylistDialog();
                            else if (r == 3)  self->launchOpenRadioUrlDialog (anchorScreenRect);
                            else if (r >= 1000)
                            {
                                const int idx = r - 1000;
                                const auto& lists = self->playlistLibrary_.getPlaylists();
                                if (idx >= 0 && idx < (int) lists.size())
                                {
                                    const auto& pl = lists[(size_t) idx];
                                    std::vector<y2k::winamp::TrackEntry> entries;
                                    entries.reserve (pl.tracks.size());
                                    for (const auto& item : pl.tracks)
                                        entries.push_back (item.toTrackEntry());
                                    if (! entries.empty())
                                    {
                                        self->engine_.replacePlaylist (entries);
                                        self->observeSteamDemoQueue (true);
                                        if (! requireExplicitPlayback)
                                            self->engine_.selectAndPlay (0);
                                        self->setMarqueeStatus ("PLAYLIST: " + pl.name.toUpperCase(), 2.2);
                                        self->notifyUserStateChanged();
                                    }
                                }
                            }
                        });
}

void WinampModule::launchAddAudioFilesDialog (juce::Rectangle<int> anchorScreenRect)
{
    auto aot = std::make_shared<ScopedAlwaysOnTopRestore> (this);
    const auto startDir = PinkXP::RememberedFolder::get (
        "audio", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Add Audio Files or Playlists"),
        startDir,
        y2k::winamp::WinampAudioEngine::getAudioWildcardPattern());

    juce::Component::SafePointer<WinampModule> safe (this);
    fileChooser_->launchAsync (juce::FileBrowserComponent::openMode
                               | juce::FileBrowserComponent::canSelectFiles
                               | juce::FileBrowserComponent::canSelectMultipleItems,
                               [safe, aot, anchorScreenRect] (const juce::FileChooser& fc)
                               {
                                   aot->restore();
                                   auto* self = safe.getComponent();
                                   if (self == nullptr) return;
                                   const auto results = fc.getResults();
                                   if (results.isEmpty()) return;
                                   PinkXP::RememberedFolder::set ("audio", results.getFirst());

                                   const bool wasEmpty = (self->engine_.getTrackCount() == 0);
                                   const auto res = self->engine_.addFilesChecked (results);
                                   if (res.addedCount > 0)
                                   {
                                       self->setMarqueeStatus ("ADDED " + juce::String (res.addedCount) + " TRACK(S)", 2.0);
                                       if (wasEmpty)
                                       {
                                           const int playIdx = (res.firstAddedIndex >= 0 && res.firstAddedIndex < self->engine_.getTrackCount())
                                                                   ? res.firstAddedIndex
                                                                   : 0;
                                           self->selectedTrackIdx_ = playIdx;
                                           if (! requireExplicitPlayback)
                                               self->engine_.selectAndPlay (playIdx);
                                       }
                                       self->notifyUserStateChanged();
                                   }
                                   if (! res.unsupportedFiles.isEmpty())
                                       self->showUnsupportedAudioAlert (res.unsupportedFiles, anchorScreenRect);
                               });
}

void WinampModule::launchAddFolderDialog (juce::Rectangle<int> anchorScreenRect)
{
    auto aot = std::make_shared<ScopedAlwaysOnTopRestore> (this);
    const auto startDir = PinkXP::RememberedFolder::get (
        "audio", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Add Music Folder"),
        startDir);

    juce::Component::SafePointer<WinampModule> safe (this);
    fileChooser_->launchAsync (juce::FileBrowserComponent::openMode
                               | juce::FileBrowserComponent::canSelectDirectories,
                               [safe, aot, anchorScreenRect] (const juce::FileChooser& fc)
                               {
                                   aot->restore();
                                   auto* self = safe.getComponent();
                                   if (self == nullptr) return;
                                   const auto dir = fc.getResult();
                                   if (! dir.isDirectory()) return;
                                   PinkXP::RememberedFolder::set ("audio", dir);

                                   const bool wasEmpty = (self->engine_.getTrackCount() == 0);
                                   juce::Array<juce::File> arr;
                                   arr.add (dir);
                                   const auto res = self->engine_.addFilesChecked (arr);
                                   if (res.addedCount > 0)
                                   {
                                       self->setMarqueeStatus ("ADDED " + juce::String (res.addedCount) + " TRACK(S)", 2.0);
                                       if (wasEmpty)
                                       {
                                           const int playIdx = (res.firstAddedIndex >= 0 && res.firstAddedIndex < self->engine_.getTrackCount())
                                                                   ? res.firstAddedIndex
                                                                   : 0;
                                           self->selectedTrackIdx_ = playIdx;
                                           if (! requireExplicitPlayback)
                                               self->engine_.selectAndPlay (playIdx);
                                       }
                                       self->notifyUserStateChanged();
                                   }
                                   if (! res.unsupportedFiles.isEmpty())
                                       self->showUnsupportedAudioAlert (res.unsupportedFiles, anchorScreenRect);
                               });
}

void WinampModule::launchLoadPlaylistDialog()
{
    auto aot = std::make_shared<ScopedAlwaysOnTopRestore> (this);
    const auto startDir = PinkXP::RememberedFolder::get (
        "audio", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Load Playlist (.m3u / .pls)"),
        startDir,
        "*.m3u;*.m3u8;*.pls");

    juce::Component::SafePointer<WinampModule> safe (this);
    fileChooser_->launchAsync (juce::FileBrowserComponent::openMode
                               | juce::FileBrowserComponent::canSelectFiles,
                               [safe, aot] (const juce::FileChooser& fc)
                               {
                                   aot->restore();
                                   auto* self = safe.getComponent();
                                   if (self == nullptr) return;
                                   const auto f = fc.getResult();
                                   if (! f.existsAsFile()) return;
                                   PinkXP::RememberedFolder::set ("audio", f);
                                   if (self->engine_.loadPlaylistFile (f))
                                   {
                                       self->setMarqueeStatus ("PLAYLIST LOADED", 2.0);
                                       if (! requireExplicitPlayback && self->engine_.getTrackCount() > 0)
                                           self->engine_.selectAndPlay (0);
                                       self->notifyUserStateChanged();
                                   }
                               });
}

void WinampModule::launchSavePlaylistDialog()
{
    auto aot = std::make_shared<ScopedAlwaysOnTopRestore> (this);
    const auto startDir = PinkXP::RememberedFolder::get (
        "audio", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Save Playlist (.m3u)"),
        startDir.getChildFile ("playlist.m3u"),
        "*.m3u");

    juce::Component::SafePointer<WinampModule> safe (this);
    fileChooser_->launchAsync (juce::FileBrowserComponent::saveMode
                               | juce::FileBrowserComponent::canSelectFiles
                               | juce::FileBrowserComponent::warnAboutOverwriting,
                               [safe, aot] (const juce::FileChooser& fc)
                               {
                                   aot->restore();
                                   auto* self = safe.getComponent();
                                   if (self == nullptr) return;
                                   auto f = fc.getResult();
                                   if (f == juce::File()) return;
                                   if (! f.hasFileExtension (".m3u;.m3u8"))
                                       f = f.withFileExtension (".m3u");
                                   PinkXP::RememberedFolder::set ("audio", f);
                                   if (self->engine_.savePlaylistM3u (f))
                                       self->setMarqueeStatus ("PLAYLIST SAVED", 2.0);
                               });
}

void WinampModule::showUnsupportedAudioAlert (const juce::StringArray& unsupportedFiles,
                                               juce::Rectangle<int> anchorScreenRect)
{
    if (unsupportedFiles.isEmpty())
        return;

    lastUnsupportedAudioFiles_ = unsupportedFiles;
    ++unsupportedAudioAlertCount_;
    setMarqueeStatus ("UNSUPPORTED AUDIO FORMAT", 2.8);

    bool suppressed = false;
    {
        auto& cfg = stickyProfileConfig();
        const juce::SpinLock::ScopedLockType sl (cfg.lock);
        suppressed = cfg.suppressDialogs;
    }
    if (suppressed || ! isShowing())
        return;

    unsupportedAudioDialog_.reset();
    juce::Component::SafePointer<WinampModule> safe (this);
    unsupportedAudioDialog_ = std::make_unique<UnsupportedAudioDialog> (
        *this, anchorScreenRect.isEmpty() ? getScreenBounds() : anchorScreenRect,
        unsupportedFiles,
        [safe]
        {
            juce::MessageManager::callAsync ([safe]
            {
                if (auto* self = safe.getComponent())
                    self->unsupportedAudioDialog_.reset();
            });
        });
}

void WinampModule::launchOpenRadioUrlDialog (juce::Rectangle<int> anchorScreenRect)
{
    if (radioUrlDialog_ != nullptr)
    {
        radioUrlDialog_->toFront (true);
        return;
    }

    auto aot = std::make_shared<ScopedAlwaysOnTopRestore> (this);

    juce::Component::SafePointer<WinampModule> safe (this);
    radioUrlDialog_ = std::make_unique<RadioUrlDialog> (
        *this, anchorScreenRect.isEmpty() ? getScreenBounds() : anchorScreenRect,
        [safe, aot] (bool confirmed, juce::String urlText, juce::String titleText)
        {
            aot->restore();
            juce::MessageManager::callAsync ([safe, confirmed, urlText, titleText]
            {
                auto* self = safe.getComponent();
                if (self == nullptr)
                    return;

                self->radioUrlDialog_.reset();

                if (! confirmed)
                    return;

                if (y2k::winamp::isHttpStreamUrl (urlText))
                {
                    const int idx = self->engine_.addStreamUrl (urlText, titleText);
                    if (idx >= 0)
                    {
                        self->selectedTrackIdx_ = idx;
                        self->ensurePlaylistSelectionVisible (self->currentPlaylistVisibleRows());
                        self->setMarqueeStatus ("CONNECTING RADIO...", 2.5);
                        self->engine_.selectAndPlay (idx);
                        self->notifyUserStateChanged();
                    }
                }
                else if (urlText.isNotEmpty())
                {
                    self->setMarqueeStatus ("INVALID URL (USE HTTP/HTTPS)", 2.5);
                }
            });
        });
}

// ============================================================================
// P03：系统「正在播放」歌名联动与反控（SMTC / macOS NowPlaying）
// ============================================================================
void WinampModule::setFollowSystemPlaying (bool enabled)
{
    setFollowSystemPlayingInternal (enabled, /*allowAutoOpenCover=*/true, /*showStatusMarquee=*/true);
}

void WinampModule::setFollowSystemPlayingInternal (bool enabled, bool allowAutoOpenCover, bool showStatusMarquee)
{
    const bool stateChanged = (followSystemPlaying_ != enabled);
    followSystemPlaying_ = enabled;
    if (! enabled) explicitTitleFollow_ = false;
    if (followSystemPlaying_ && ! previewOnly_)
    {
        if (systemMediaSub_ == nullptr)
            systemMediaSub_ = std::make_unique<y2k::media::SystemMediaService::Subscription>();
        // Default ON for magnetic Album Cover deck when explicitly activated by user (not silently on fresh ctor/restore)
        if (allowAutoOpenCover && ! restoringState_ && ! dockLayout_.isDeckVisible (DeckId::cover))
            setShowCoverDeck (true, false);

        if (stateChanged && showStatusMarquee)
        {
            if (buildFollowSystemMarqueeText().isNotEmpty())
            {
                transientMarquee_.clear();
                transientMarqueeUntilSec_ = 0.0;
            }
            else
            {
                setMarqueeStatus ("FOLLOW SYSTEM: ON", 2.0);
            }
        }
    }
    else
    {
        systemMediaSub_.reset();
        if (stateChanged && showStatusMarquee)
            setMarqueeStatus ("FOLLOW SYSTEM: OFF", 2.0);
    }
    if (stateChanged || allowAutoOpenCover)
    {
        updateTimerCadence();
        repaintFrameContent();
    }
}

void WinampModule::setShowCoverDeck (bool visible, bool recordUndo)
{
    if (dockLayout_.isDeckVisible (DeckId::cover) == visible)
        return;

    if (recordUndo)
    {
        setDeckVisibleWithUndo (DeckId::cover, visible);
        return;
    }

    const auto change = dockLayout_.setDeckVisible (DeckId::cover, visible);
    if (change.changed)
        syncBoundsToDockLayout (change, false);
    updateTimerCadence();
    repaint();
}

void WinampModule::setCoverArtMode (y2k::winamp::CoverArtMode mode)
{
    if (coverArtMode_ == mode)
        return;
    coverArtMode_ = mode;
    setMarqueeStatus (coverArtMode_ == y2k::winamp::CoverArtMode::spinningVinyl
                          ? "COVER: SPINNING VINYL"
                          : "COVER: PIXEL ART",
                      1.8);
    updateTimerCadence();
    repaintFrameContent();
}

juce::String WinampModule::resolveSourceBadge (const juce::String& rawSourceApp, bool isLocalStream)
{
    const auto low = rawSourceApp.trim().toLowerCase();
    if (low.isNotEmpty())
    {
        if (low.contains ("netease") || low.contains ("cloudmusic") || rawSourceApp.contains (juce::String::fromUTF8 ("\xe7\xbd\x91\xe6\x98\x93")))
            return "NETEASE";
        if (low.contains ("spotify"))
            return "SPOTIFY";
        if (low.contains ("qqmusic") || low.contains ("qq"))
            return "QQ";
        if (low.contains ("apple") || low.contains ("itunes") || low.contains ("music.app"))
            return "APPLE";
        if (low.contains ("foobar"))
            return "FOOBAR";
        if (low.contains ("youtube"))
            return "YT";
        if (low.contains ("edge") || low.contains ("chrome") || low.contains ("firefox") || low.contains ("safari"))
            return "WEB";
        if (low.contains ("kugou"))
            return "KUGOU";
        if (low.contains ("kuwo"))
            return "KUWO";
        if (low.contains ("vlc"))
            return "VLC";
        return rawSourceApp.trim().toUpperCase().substring (0, 7);
    }
    return isLocalStream ? "RADIO" : "LOCAL";
}

juce::Image WinampModule::extractEmbeddedCoverFromAudioBytes (const void* data, size_t sizeBytes)
{
    if (data == nullptr || sizeBytes < 32)
        return {};

    const auto* b = static_cast<const uint8_t*> (data);

    // Lightweight ID3v2.3 / ID3v2.4 APIC parser (strict bounds checking, zero disk I/O)
    if (sizeBytes >= 10 && b[0] == 'I' && b[1] == 'D' && b[2] == '3')
    {
        const uint8_t verMajor = b[3];
        const size_t tagSize = (size_t) (((b[6] & 0x7Fu) << 21) | ((b[7] & 0x7Fu) << 14)
                                       | ((b[8] & 0x7Fu) << 7)  |  (b[9] & 0x7Fu));
        const size_t tagEnd = juce::jmin (sizeBytes, (size_t) 10 + tagSize);
        size_t pos = 10;

        while (pos + 10 <= tagEnd)
        {
            if (b[pos] == 0)
                break;
            size_t frameSize = 0;
            if (verMajor == 4)
            {
                frameSize = (size_t) (((b[pos + 4] & 0x7Fu) << 21) | ((b[pos + 5] & 0x7Fu) << 14)
                                    | ((b[pos + 6] & 0x7Fu) << 7)  |  (b[pos + 7] & 0x7Fu));
            }
            else
            {
                frameSize = (size_t) ((b[pos + 4] << 24) | (b[pos + 5] << 16)
                                    | (b[pos + 6] << 8)  |  b[pos + 7]);
            }
            const size_t bodyStart = pos + 10;
            if (frameSize == 0 || bodyStart + frameSize > tagEnd)
                break;

            if (b[pos] == 'A' && b[pos + 1] == 'P' && b[pos + 2] == 'I' && b[pos + 3] == 'C')
            {
                const uint8_t encoding = b[bodyStart];
                size_t cur = bodyStart + 1;
                while (cur < bodyStart + frameSize && b[cur] != 0)
                    ++cur;
                if (cur + 2 < bodyStart + frameSize)
                {
                    cur += 2;
                    if (encoding == 1 || encoding == 2)
                    {
                        while (cur + 1 < bodyStart + frameSize && ! (b[cur] == 0 && b[cur + 1] == 0))
                            cur += 2;
                        cur += 2;
                    }
                    else
                    {
                        while (cur < bodyStart + frameSize && b[cur] != 0)
                            ++cur;
                        cur += 1;
                    }
                    if (cur < bodyStart + frameSize)
                    {
                        const size_t imgLen = (bodyStart + frameSize) - cur;
                        auto img = y2k::winamp::decodeSkinImageData (b + cur, imgLen);
                        if (img.isValid())
                            return img;
                    }
                }
                break;
            }
            pos = bodyStart + frameSize;
        }
    }

    return {};
}

void WinampModule::refreshLocalArtworkCacheForCurrentTrack()
{
    const auto* tr = engine_.getCurrentTrack();
    if (tr == nullptr || tr->isStream() || ! tr->file.existsAsFile())
    {
        cachedLocalArtworkPath_.clear();
        cachedLocalArtwork_ = {};
        return;
    }

    const auto path = tr->file.getFullPathName();
    if (path == cachedLocalArtworkPath_)
        return;

    cachedLocalArtworkPath_ = path;
    cachedLocalArtwork_ = {};

    if (auto stream = tr->file.createInputStream())
    {
        const auto toRead = (size_t) juce::jmin<int64_t> (stream->getTotalLength(), 512 * 1024);
        if (toRead >= 32)
        {
            juce::MemoryBlock mb (toRead);
            const int got = stream->read (mb.getData(), (int) toRead);
            if (got >= 32)
                cachedLocalArtwork_ = extractEmbeddedCoverFromAudioBytes (mb.getData(), (size_t) got);
        }
    }

    if (! cachedLocalArtwork_.isValid())
    {
        const auto dir = tr->file.getParentDirectory();
        static const char* kCoverNames[] = {
            "cover.jpg", "cover.jpeg", "cover.png", "cover.webp", "cover.bmp", "cover.gif",
            "folder.jpg", "folder.png", "folder.webp", "album.jpg", "album.png", "album.webp"
        };
        for (const char* name : kCoverNames)
        {
            const auto candidate = dir.getChildFile (name);
            if (candidate.existsAsFile() && candidate.getSize() > 32 && candidate.getSize() <= 4 * 1024 * 1024)
            {
                juce::MemoryBlock mb;
                if (candidate.loadFileAsData (mb) && mb.getSize() >= 32)
                {
                    cachedLocalArtwork_ = y2k::winamp::decodeSkinImageData (mb.getData(), mb.getSize());
                    if (cachedLocalArtwork_.isValid())
                        break;
                }
            }
        }
    }
}

y2k::media::SystemMediaSnapshot WinampModule::titlePlaybackSnapshot() const
{
    using namespace y2k::winamp;
    y2k::media::SystemMediaSnapshot result;
    const auto* track = engine_.getCurrentTrack();
    if (previewOnly_ || explicitTitleFollow_ || track == nullptr || track->isSystemFollow() || engine_.getPlayState() == PlayState::stopped)
        return result;

    result.title = track->isStream() ? engine_.getCurrentStreamLiveTitle().trim() : juce::String();
    if (result.title.isEmpty()) result.title = track->displayTitle.trim();
    if (result.title.isEmpty() || result.title.startsWithIgnoreCase ("http://")
        || result.title.startsWithIgnoreCase ("https://"))
        return {};

    result.sessionId = titlePlayerId_;
    result.serial = static_cast<uint32_t> (engine_.getCurrentIndex() + 1);
    result.sourceAppId = "y2k:winamp";
    result.sourceAppName = "Winamp";
    const int playable = engine_.getTrackCount() - (hasSystemFollowPlaylistEntry() ? 1 : 0);
    result.canSkipNext = result.canSkipPrevious = playable > 1;
    result.snapshotWallSec = lastTransportTime_;
    result.playing = engine_.getPlayState() == PlayState::playing;
    result.active = true;
    result.canControl = ! track->isStream() || engine_.getRadioStatus() == RadioStreamStatus::playing
                       || (! result.playing && engine_.getRadioStatus() == RadioStreamStatus::buffering);
    return result;
}

bool WinampModule::followFromTitle()
{
    if (previewOnly_) return false;
    // Cancel the deck's deferred startup even when the external session is
    // paused. Never start a demo or erase a queued or paused local track.
    externalSeedReceived_ = true;
    if (engine_.getPlayState() == y2k::winamp::PlayState::playing) return false;
    if (! hasSystemFollowPlaylistEntry()) addSystemFollowEntryToPlaylist();
    if (! hasSystemFollowPlaylistEntry()) return false;
    if (engine_.getPlayState() == y2k::winamp::PlayState::paused)
    {
        if (requireExplicitPlayback)
            setFollowSystemPlayingInternal (true, false, false);
        else
            syncFollowSystemWithPlaylistEntry (false, false);
    }
    else
        activatePlaylistTrack (findSystemFollowPlaylistIndex());
    explicitTitleFollow_ = isActivelyFollowingSystemMedia();
    if (explicitTitleFollow_) selectedTrackIdx_ = findSystemFollowPlaylistIndex();
    return explicitTitleFollow_;
}

bool WinampModule::changeTitlePlayback (const y2k::media::SystemMediaSnapshot& expected,
                                        y2k::media::TransportCommand command)
{
    const auto current = titlePlaybackSnapshot();
    if (! current.permits (command) || ! expected.permits (command) || expected.sourceAppId != current.sourceAppId
        || expected.sessionId != current.sessionId || expected.serial != current.serial
        || expected.title != current.title || expected.playing != current.playing)
        return false;
    if (command == y2k::media::TransportCommand::nextTrack) return engine_.nextTrack();
    if (command == y2k::media::TransportCommand::prevTrack) return engine_.prevTrack();
    // pause() resumes only the existing reader or stream. play() could open
    // another entry if the reader disappeared while the user was clicking.
    engine_.pause();
    return engine_.getPlayState() == (expected.playing ? y2k::winamp::PlayState::paused
                                                       : y2k::winamp::PlayState::playing);
}

bool WinampModule::isActivelyFollowingSystemMedia() const noexcept
{
    if (! followSystemPlaying_ || previewOnly_)
        return false;
    // 本地音频或网络电台正在播放时优先展示 Winamp 自身曲目；空闲/暂停时无缝接管系统媒体
    return engine_.getPlayState() != y2k::winamp::PlayState::playing;
}

juce::String WinampModule::buildFollowSystemMarqueeText() const
{
    if (! isActivelyFollowingSystemMedia())
        return {};

    const auto& snap = getCachedSystemMediaSnapshot();
    if (! snap.active || snap.title.isEmpty())
        return {};

    const juce::String appTag = snap.sourceAppName.isNotEmpty()
                                    ? ("[SYS / " + snap.sourceAppName + "] ")
                                    : "[SYS] ";
    juce::String line = snap.artist.isNotEmpty()
                            ? (snap.artist + " - " + snap.title)
                            : snap.title;
    if (snap.durationSec > 0.5)
    {
        const int tot = (int) std::floor (snap.durationSec);
        line += " (" + juce::String (tot / 60) + ":" + ((tot % 60) < 10 ? "0" : "") + juce::String (tot % 60) + ")";
    }
    return appTag + line;
}

bool WinampModule::dispatchFollowSystemTransportForTest (y2k::winamp::HitZone zone)
{
    if (! isActivelyFollowingSystemMedia())
        return false;

    auto& svc = y2k::media::SystemMediaService::getInstance();
    const auto snap = svc.getSnapshot();
    using y2k::winamp::HitZone;
    if (explicitTitleFollow_)
    {
        // Never resume a paused local playlist when the followed app closes.
        using Command = y2k::media::TransportCommand;
        if (zone != HitZone::btnPrev && zone != HitZone::btnNext
            && zone != HitZone::btnPlay && zone != HitZone::btnPause) return false;
        const auto command = zone == HitZone::btnPrev ? Command::prevTrack :
                             zone == HitZone::btnNext ? Command::nextTrack : Command::playPause;
        if (! svc.commandFor (snap, command))
            setMarqueeStatus (y2k::tr ("No response from player"), 1.5);
        return true;
    }
    if (! snap.active) return false;
    if (zone == HitZone::btnPrev)
    {
        svc.previousTrack();
        setMarqueeStatus ("SYS: PREV TRACK", 1.5);
        return true;
    }
    if (zone == HitZone::btnNext)
    {
        svc.nextTrack();
        setMarqueeStatus ("SYS: NEXT TRACK", 1.5);
        return true;
    }
    if (zone == HitZone::btnPlay || zone == HitZone::btnPause)
    {
        svc.playPause();
        setMarqueeStatus (snap.playing ? "SYS: PAUSE" : "SYS: PLAY", 1.5);
        return true;
    }
    return false;
}
