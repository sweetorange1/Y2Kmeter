#include "source/ui/ObsGuideDialog.h"

#include "source/i18n/Localisation.h"
#include "source/standalone/ObsIntegrationService.h"

#include <cmath>

namespace y2k::obs
{
namespace
{
    int measureTextW (const juce::String& text, const juce::Font& font)
    {
        if (text.isEmpty())
            return 0;
        return (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (text, font));
    }

    juce::String getNextLangLabel()
    {
        return y2k::i18n::getCurrentLanguage().code.startsWithIgnoreCase ("zh") ? "EN"
                                                                                : juce::String::fromUTF8 ("中");
    }

    void drawStepBadge (juce::Graphics& g,
                        juce::Rectangle<int> cardBounds,
                        const juce::String& stepNum,
                        const juce::String& stepTitle)
    {
        const auto badgeFont = PinkXP::getNoteFont (9.5f, juce::Font::bold);
        const auto titleFont = PinkXP::getNoteFont (10.5f, juce::Font::bold);

        auto hdr = cardBounds.reduced (PinkXP::ui (10), 0).withY (cardBounds.getY() + PinkXP::ui (7)).withHeight (PinkXP::ui (20));
        const int numW = PinkXP::ui (30);
        const auto numRc = hdr.removeFromLeft (numW).withSizeKeepingCentre (numW, PinkXP::ui (18));
        g.setColour (PinkXP::sel);
        g.fillRect (numRc);
        g.setColour (PinkXP::dark);
        g.drawRect (numRc, 1);
        g.setFont (badgeFont);
        g.setColour (PinkXP::selInk);
        g.drawText (stepNum, numRc, juce::Justification::centred, false);

        hdr.removeFromLeft (PinkXP::ui (7));
        g.setFont (titleFont);
        g.setColour (PinkXP::ink);
        g.drawText (stepTitle, hdr, juce::Justification::centredLeft, true);

        g.setColour (PinkXP::shdw.withAlpha (0.55f));
        g.fillRect (cardBounds.getX() + PinkXP::ui (10), hdr.getBottom() + PinkXP::ui (3),
                    cardBounds.getWidth() - PinkXP::ui (20), 1);
    }

    void drawPixelButton (juce::Graphics& g,
                          juce::Rectangle<int> rc,
                          const juce::String& label,
                          bool active,
                          bool primary,
                          bool hovered,
                          bool pressed)
    {
        if (rc.getWidth() < 8 || rc.getHeight() < 8)
            return;

        if ((hovered || primary) && ! pressed)
            PinkXP::drawHardShadow (g, rc, 2);

        juce::Colour bg = PinkXP::btnFace;
        juce::Colour fg = PinkXP::ink;
        if (primary)
        {
            bg = pressed ? PinkXP::pink400 : (hovered ? PinkXP::pink300 : PinkXP::sel);
            fg = PinkXP::selInk;
        }
        else if (active)
        {
            bg = PinkXP::sel;
            fg = PinkXP::selInk;
        }
        else if (pressed)
        {
            bg = PinkXP::pink200;
        }
        else if (hovered)
        {
            bg = PinkXP::pink100;
        }

        if (pressed)
            PinkXP::drawPressed (g, rc, bg);
        else
            PinkXP::drawRaised (g, rc, bg);

        g.setColour (active || primary ? PinkXP::dark : PinkXP::shdw);
        g.drawRect (rc, (active || primary) ? 2 : 1);

        const auto font = PinkXP::getNoteFont (primary ? 9.5f : 8.5f, juce::Font::bold);
        g.setFont (font);
        g.setColour (fg);
        auto txtRc = rc.reduced (PinkXP::ui (4), 0);
        if (pressed) txtRc.translate (1, 1);
        g.drawText (label, txtRc, juce::Justification::centred, true);
    }
} // namespace

// ==========================================================
// ObsGuideContent
// ==========================================================
ObsGuideContent::ObsGuideContent (ObsGuideCallbacks callbacks)
    : callbacks_ (std::move (callbacks))
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setLookAndFeel (&getPinkXPLookAndFeel());
    getProperties().set ("toy.optOut", true);
    refreshState();
}

ObsGuideContent::~ObsGuideContent()
{
    setLookAndFeel (nullptr);
}

juce::Point<int> ObsGuideContent::computeRequiredSize() const
{
    return { PinkXP::ui (760), PinkXP::ui (556) };
}

void ObsGuideContent::refreshState()
{
    if (callbacks_.queryState)
        state_ = callbacks_.queryState();
    rebuildLayout();
    repaint();
}

void ObsGuideContent::resized()
{
    rebuildLayout();
    repaint();
}

juce::Rectangle<int> ObsGuideContent::getButtonBoundsByIdForTest (const juce::String& id) const
{
    for (const auto& b : buttons_)
        if (b.id == id)
            return b.bounds;
    return {};
}

void ObsGuideContent::rebuildLayout()
{
    buttons_.clear();
    const auto b = getLocalBounds();
    if (b.getWidth() < 300 || b.getHeight() < 300)
        return;

    const int pad = PinkXP::ui (12);
    const int gap = PinkXP::ui (8);

    titleBarRc_ = b.withHeight (PinkXP::ui (28));
    const int closeSz = PinkXP::ui (18);
    closeBtnRc_ = { titleBarRc_.getRight() - PinkXP::ui (5) - closeSz,
                    titleBarRc_.getCentreY() - closeSz / 2, closeSz, closeSz };
    const int langW = PinkXP::ui (40);
    langBtnRc_ = { closeBtnRc_.getX() - PinkXP::ui (5) - langW, closeBtnRc_.getY(), langW, closeSz };

    auto work = b.withTrimmedTop (titleBarRc_.getHeight() + 1).reduced (pad, PinkXP::ui (8));

    // Footer
    footerRc_ = work.removeFromBottom (PinkXP::ui (30));
    work.removeFromBottom (gap);

    const int closeW = PinkXP::ui (92);
    buttons_.push_back ({
        "close", y2k::tr ("Close"),
        { footerRc_.getRight() - closeW, footerRc_.getY() + PinkXP::ui (2), closeW, PinkXP::ui (26) },
        false, false
    });

    // 3 等比例硬框卡片：Step 1 (154px), Step 2 (148px), Step 3 (remaining ~154px)
    const int s1H = PinkXP::ui (154);
    const int s2H = PinkXP::ui (148);
    step1CardRc_ = work.removeFromTop (s1H);
    work.removeFromTop (gap);
    step2CardRc_ = work.removeFromTop (s2H);
    work.removeFromTop (gap);
    step3CardRc_ = work;

    // ---- Step 1 buttons ----
    {
        auto inner = step1CardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (26)); // header

        const int rowH = PinkXP::ui (24);
        const int lblW = PinkXP::ui (72);
        const int bgap = PinkXP::ui (6);

        // Row 1: Backdrop + Size separator label + Resolution chips
        auto r1 = inner.removeFromTop (rowH);
        inner.removeFromTop (PinkXP::ui (6));
        r1.removeFromLeft (lblW);

        const int transW = PinkXP::ui (112);
        const int greenW = PinkXP::ui (126);
        buttons_.push_back ({
            "backdrop_transparent", y2k::tr ("True Transparent"),
            r1.removeFromLeft (transW),
            state_.obsBackdrop != PinkXP::BackdropMode::greenScreen, false
        });
        r1.removeFromLeft (bgap);
        buttons_.push_back ({
            "backdrop_green", y2k::tr ("Green Screen #00FF00"),
            r1.removeFromLeft (greenW),
            state_.obsBackdrop == PinkXP::BackdropMode::greenScreen, false
        });
        r1.removeFromLeft (PinkXP::ui (10));
        sizeLblRc_ = r1.removeFromLeft (PinkXP::ui (32));
        r1.removeFromLeft (PinkXP::ui (4));

        // 3 resolution chips right side of Row 1
        const int resW = juce::jmax (PinkXP::ui (68), (r1.getWidth() - bgap * 2) / 3);
        buttons_.push_back ({
            "res_bar", "1920x300",
            r1.removeFromLeft (resW),
            state_.obsResolution == ObsResolutionPreset::streamerBar1920x300, false
        });
        r1.removeFromLeft (bgap);
        buttons_.push_back ({
            "res_9x16", "9:16",
            r1.removeFromLeft (resW),
            state_.obsResolution == ObsResolutionPreset::vertical9x16, false
        });
        r1.removeFromLeft (bgap);
        buttons_.push_back ({
            "res_720p", "1280x720",
            r1,
            state_.obsResolution == ObsResolutionPreset::overlay1280x720, false
        });

        // Row 2: 3 official 9:16 vertical presets
        auto r2 = inner.removeFromTop (rowH);
        inner.removeFromTop (PinkXP::ui (8));
        r2.removeFromLeft (lblW);
        const int pBtnW = juce::jmax (PinkXP::ui (120), (r2.getWidth() - bgap * 2) / 3);
        buttons_.push_back ({
            "preset_cyber", y2k::tr ("9:16 Cyber Beat"),
            r2.removeFromLeft (pBtnW), false, false
        });
        r2.removeFromLeft (bgap);
        buttons_.push_back ({
            "preset_crt", y2k::tr ("9:16 CRT Underground"),
            r2.removeFromLeft (pBtnW), false, false
        });
        r2.removeFromLeft (bgap);
        buttons_.push_back ({
            "preset_vocal", y2k::tr ("9:16 Minimal Vocal"),
            r2, false, false
        });

        // Row 3: Primary CTA Enter / Exit OBS Overlay Mode
        auto r3 = inner.removeFromTop (PinkXP::ui (28));
        const int ctaW = juce::jmin (r3.getWidth(), PinkXP::ui (336));
        buttons_.push_back ({
            "toggle_obs_mode",
            state_.obsModeActive
                ? y2k::tr ("Exit OBS Overlay Mode & Restore")
                : y2k::tr ("Enter OBS Overlay Mode (Lock Size)"),
            r3.removeFromLeft (ctaW),
            state_.obsModeActive, true
        });
    }

    // ---- Step 3 buttons ----
    {
        auto inner = step3CardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (26));

        const int rowH = PinkXP::ui (24);
        const int togW = PinkXP::ui (54);
        const int bgap = PinkXP::ui (6);

        // Local Text Export row
        auto r1 = inner.removeFromTop (rowH);
        inner.removeFromTop (PinkXP::ui (5));
        buttons_.push_back ({
            "toggle_local_export",
            state_.localExportEnabled ? y2k::tr ("ON") : y2k::tr ("OFF"),
            r1.removeFromLeft (togW),
            state_.localExportEnabled, false
        });
        const int openW = PinkXP::ui (94);
        const int copyW = PinkXP::ui (84);
        buttons_.push_back ({
            "open_export_folder", y2k::tr ("Open Folder"),
            r1.removeFromRight (openW), false, false
        });
        r1.removeFromRight (bgap);
        buttons_.push_back ({
            "copy_export_path", y2k::tr ("Copy Path"),
            r1.removeFromRight (copyW), false, false
        });

        // Path box
        exportPathBoxRc_ = inner.removeFromTop (PinkXP::ui (22));
        inner.removeFromTop (PinkXP::ui (8));

        // WebSocket row
        auto r2 = inner.removeFromTop (rowH);
        buttons_.push_back ({
            "toggle_ws",
            state_.webSocketEnabled ? y2k::tr ("ON") : y2k::tr ("OFF"),
            r2.removeFromLeft (togW),
            state_.webSocketEnabled, false
        });
        buttons_.push_back ({
            "copy_ws_url", y2k::tr ("Copy URL"),
            r2.removeFromRight (copyW), false, false
        });
        r2.removeFromRight (bgap);
        const int badgeW = PinkXP::ui (220);
        wsStatusBadgeRc_ = r2.removeFromRight (juce::jmin (badgeW, r2.getWidth()));
    }
}

void ObsGuideContent::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds();
    PinkXP::drawRaised (g, b, PinkXP::face);
    g.setColour (PinkXP::dark);
    g.drawRect (b, 2);

    // 1) Title Bar
    PinkXP::drawPinkTitleBar (g, titleBarRc_, y2k::tr ("Y2K METER // OBS CAPTURE GUIDE"), 10.5f);
    g.setColour (PinkXP::titleBarDividerColour());
    g.fillRect (b.getX() + 2, titleBarRc_.getBottom(), b.getWidth() - 4, 1);

    // Language toggle + close buttons
    PinkXP::drawRaised (g, langBtnRc_, langHovered_ ? PinkXP::pink200 : PinkXP::btnFace);
    g.setColour (PinkXP::ink);
    PinkXP::SymbolGlyphs::drawText (g, getNextLangLabel(), langBtnRc_,
                                    juce::Justification::centred, PinkXP::getFont (8.0f, juce::Font::bold));

    PinkXP::drawRaised (g, closeBtnRc_, closeHovered_ ? PinkXP::pink200 : PinkXP::btnFace);
    PinkXP::SymbolGlyphs::drawIconGlyph (g, "x", closeBtnRc_, 11.0f, PinkXP::ink, -1, -1);

    // 2) Step Cards Backdrop (0px sharp corners, hard 2px border)
    auto drawCardFrame = [&] (juce::Rectangle<int> rc)
    {
        PinkXP::drawSunken (g, rc, PinkXP::content);
        g.setColour (PinkXP::dark);
        g.drawRect (rc, 2);
    };
    drawCardFrame (step1CardRc_);
    drawCardFrame (step2CardRc_);
    drawCardFrame (step3CardRc_);

    // Step 1 Header & Labels
    drawStepBadge (g, step1CardRc_, "01", y2k::tr ("Pick Overlay Mode, Size & 9:16 Vertical Frame"));
    {
        auto inner = step1CardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (26));
        const auto lblFont  = PinkXP::getNoteFont (9.0f, juce::Font::bold);
        const auto hintFont = PinkXP::getNoteFont (8.5f, juce::Font::plain);
        const int  lblW     = PinkXP::ui (72);

        auto r1 = inner.removeFromTop (PinkXP::ui (24));
        g.setFont (lblFont);
        g.setColour (PinkXP::ink);
        g.drawText (y2k::tr ("Backdrop"), r1.withWidth (lblW), juce::Justification::centredLeft, true);
        if (! sizeLblRc_.isEmpty())
            g.drawText (y2k::tr ("Size"), sizeLblRc_, juce::Justification::centredRight, true);

        inner.removeFromTop (PinkXP::ui (6));
        auto r2 = inner.removeFromTop (PinkXP::ui (24));
        g.drawText (y2k::tr ("9:16 Frames"), r2.withWidth (lblW), juce::Justification::centredLeft, true);

        inner.removeFromTop (PinkXP::ui (8));
        auto r3 = inner.removeFromTop (PinkXP::ui (28));
        r3.removeFromLeft (PinkXP::ui (346));
        if (r3.getWidth() > 40)
        {
            g.setFont (hintFont);
            g.setColour (PinkXP::ink.withAlpha (0.76f));
            g.drawText (y2k::tr ("Shortcut: Ctrl+Shift+O or System Tray to toggle anytime"),
                        r3, juce::Justification::centredLeft, true);
        }
    }

    // Step 2 Header & Concrete OBS Capture Instructions + Anti-Black-Screen Box
    drawStepBadge (g, step2CardRc_, "02", y2k::tr ("Add to OBS Studio & Anti-Black-Screen Checklist"));
    {
        auto inner = step2CardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (28));

        const int gap = PinkXP::ui (10);
        const int leftW = (inner.getWidth() - gap) * 53 / 100;
        auto leftCol  = inner.removeFromLeft (leftW);
        inner.removeFromLeft (gap);
        auto rightCol = inner;

        const auto lineFont = PinkXP::getNoteFont (9.0f, juce::Font::plain);
        const auto boldFont = PinkXP::getNoteFont (9.0f, juce::Font::bold);
        const int  lineH    = juce::jmax (PinkXP::ui (28), leftCol.getHeight() / 3);

        const juce::String steps[3] = {
            y2k::tr ("1. OBS Sources -> + -> Window Capture -> select Y2Kmeter.exe"),
            y2k::tr ("2. Capture Method: Windows 10 (1903 and up)"),
            state_.obsBackdrop == PinkXP::BackdropMode::greenScreen
                ? y2k::tr ("3. Add Filter -> Chroma Key -> Key Color Green (#00FF00)")
                : y2k::tr ("3. Check Allow Transparency (or use Green Screen #00FF00)")
        };
        for (int i = 0; i < 3; ++i)
        {
            const auto row = leftCol.removeFromTop (lineH);
            g.setFont (i == 1 ? boldFont : lineFont);
            g.setColour (i == 1 ? PinkXP::sel : PinkXP::ink);
            g.drawFittedText (steps[i], row, juce::Justification::centredLeft, 2);
        }

        // Right sunken anti-black-screen box
        PinkXP::drawSunken (g, rightCol, PinkXP::face);
        g.setColour (PinkXP::sel.withAlpha (0.75f));
        g.drawRect (rightCol, 1);

        auto box = rightCol.reduced (PinkXP::ui (8), PinkXP::ui (5));
        g.setFont (boldFont);
        g.setColour (PinkXP::sel);
        g.drawText (y2k::tr ("Anti-Black-Screen Checklist"), box.removeFromTop (PinkXP::ui (17)),
                    juce::Justification::centredLeft, true);

        const auto checkFont = PinkXP::getNoteFont (8.3f, juce::Font::plain);
        const juce::String checks[3] = {
            y2k::tr ("- Do NOT minimize to taskbar (leave behind OBS or use Tray)"),
            y2k::tr ("- Put OBS & Y2Kmeter on the same GPU in Windows Graphics"),
            y2k::tr ("- If transparent shows black, switch Step 1 to Green Screen")
        };
        const int chkH = juce::jmax (PinkXP::ui (22), box.getHeight() / 3);
        g.setFont (checkFont);
        g.setColour (PinkXP::ink);
        for (int i = 0; i < 3; ++i)
            g.drawFittedText (checks[i], box.removeFromTop (chkH), juce::Justification::centredLeft, 2);
    }

    // Step 3 Header, Labels, Export Path Box & WebSocket Status Pill
    drawStepBadge (g, step3CardRc_, "03", y2k::tr ("Streamer Text Files & Localhost WebSocket (Opt-In)"));
    {
        auto inner = step3CardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (26));

        const auto lblFont  = PinkXP::getNoteFont (9.0f, juce::Font::bold);
        const auto monoFont = PinkXP::getNoteFont (8.5f, juce::Font::plain);

        auto r1 = inner.removeFromTop (PinkXP::ui (24));
        r1.removeFromLeft (PinkXP::ui (62));
        r1.removeFromRight (PinkXP::ui (190));
        g.setFont (lblFont);
        g.setColour (PinkXP::ink);
        g.drawText (y2k::tr ("Atomic Text Export (now_playing.txt & current_preset.txt)"),
                    r1, juce::Justification::centredLeft, true);

        // Path box
        PinkXP::drawSunken (g, exportPathBoxRc_, PinkXP::face);
        g.setColour (PinkXP::shdw);
        g.drawRect (exportPathBoxRc_, 1);
        g.setFont (monoFont);
        g.setColour (PinkXP::ink.withAlpha (0.88f));
        const auto shownPath = state_.exportFolderPath.isNotEmpty()
                                   ? state_.exportFolderPath
                                   : getDefaultObsExportDirectory().getFullPathName();
        g.drawText (shownPath, exportPathBoxRc_.reduced (PinkXP::ui (6), 0),
                    juce::Justification::centredLeft, true);

        inner.removeFromTop (PinkXP::ui (35));
        auto r2 = inner.removeFromTop (PinkXP::ui (24));
        r2.removeFromLeft (PinkXP::ui (62));
        r2.removeFromRight (PinkXP::ui (316));
        g.setFont (lblFont);
        g.setColour (PinkXP::ink);
        g.drawText (y2k::tr ("Read-Only Local WebSocket (127.0.0.1)"),
                    r2, juce::Justification::centredLeft, true);

        // WebSocket live status badge (normal / fallback port / bind error / OFF)
        const bool wsLive     = state_.webSocketEnabled && state_.webSocketRunning;
        const bool wsFallback = wsLive && state_.webSocketPortFallback;
        const bool wsErr      = (! wsLive) && state_.webSocketError.isNotEmpty();

        const juce::Colour badgeBg = wsErr      ? juce::Colour (0xff2b1014)
                                   : wsFallback ? juce::Colour (0xff28200c)
                                   : wsLive     ? juce::Colour (0xff102618)
                                                : PinkXP::face;
        const juce::Colour badgeFg = wsErr      ? PinkXP::danger
                                   : wsFallback ? PinkXP::warn
                                   : wsLive     ? PinkXP::ok
                                                : PinkXP::ink.withAlpha (0.72f);
        const juce::Colour badgeBd = wsErr      ? PinkXP::danger
                                   : wsFallback ? PinkXP::warn
                                   : wsLive     ? PinkXP::ok
                                                : PinkXP::shdw;

        g.setColour (badgeBg);
        g.fillRect (wsStatusBadgeRc_);
        g.setColour (badgeBd);
        g.drawRect (wsStatusBadgeRc_, 1);
        g.setFont (PinkXP::getNoteFont (8.3f, juce::Font::bold));
        g.setColour (badgeFg);

        juce::String wsTxt;
        if (wsErr)
            wsTxt = state_.webSocketError;
        else if (wsFallback)
            wsTxt = state_.webSocketUrl + " [" + y2k::tr ("fallback") + "] (" + juce::String (state_.webSocketClients) + ")";
        else if (wsLive)
            wsTxt = state_.webSocketUrl + " (" + juce::String (state_.webSocketClients) + ")";
        else
            wsTxt = state_.webSocketUrl + " [" + y2k::tr ("OFF") + "]";

        g.drawText (wsTxt, wsStatusBadgeRc_.reduced (PinkXP::ui (5), 0),
                    juce::Justification::centred, true);
    }

    // 3) All Pixel Action Buttons
    for (const auto& btn : buttons_)
    {
        drawPixelButton (g, btn.bounds, btn.label, btn.active, btn.primary,
                         hoveredId_ == btn.id, pressedId_ == btn.id);
    }

    // 4) Footer Status Note
    {
        auto msgRc = footerRc_.withTrimmedRight (PinkXP::ui (102));
        g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::plain));
        const bool showWsErr = statusNote_.isEmpty() && state_.webSocketError.isNotEmpty()
                            && ! (state_.webSocketEnabled && state_.webSocketRunning);
        g.setColour (showWsErr ? PinkXP::danger
                               : (statusNote_.isNotEmpty() ? PinkXP::sel : PinkXP::ink.withAlpha (0.75f)));
        const juce::String foot = statusNote_.isNotEmpty()
                                      ? statusNote_
                                      : (showWsErr ? state_.webSocketError
                                                   : y2k::tr ("All OBS export features stay OFF until enabled (zero background CPU/disk/network)."));
        g.drawText (foot, msgRc, juce::Justification::centredLeft, true);
    }
}

void ObsGuideContent::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    juce::String nextHover;
    for (const auto& btn : buttons_)
    {
        if (btn.bounds.contains (p))
        {
            nextHover = btn.id;
            break;
        }
    }
    const bool nextLang  = langBtnRc_.contains (p);
    const bool nextClose = closeBtnRc_.contains (p);

    if (nextHover != hoveredId_ || nextLang != langHovered_ || nextClose != closeHovered_)
    {
        hoveredId_    = nextHover;
        langHovered_  = nextLang;
        closeHovered_ = nextClose;
        setMouseCursor ((nextHover.isNotEmpty() || nextLang || nextClose)
                            ? juce::MouseCursor::PointingHandCursor
                            : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void ObsGuideContent::mouseExit (const juce::MouseEvent&)
{
    if (hoveredId_.isNotEmpty() || langHovered_ || closeHovered_)
    {
        hoveredId_.clear();
        langHovered_  = false;
        closeHovered_ = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void ObsGuideContent::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;

    const auto p = e.getPosition();
    if (langBtnRc_.contains (p))
    {
        y2k::i18n::cycleToNextLanguage();
        if (auto cb = callbacks_.onLanguageCycled)
            cb();
        rebuildLayout();
        repaint();
        return;
    }

    if (closeBtnRc_.contains (p))
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return;
    }

    for (const auto& btn : buttons_)
    {
        if (btn.bounds.contains (p))
        {
            pressedId_ = btn.id;
            repaint();
            return;
        }
    }

    if (titleBarRc_.contains (p))
    {
        draggingTitleBar_ = true;
        if (onTitleDragStart)
            onTitleDragStart (e);
    }
}

void ObsGuideContent::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingTitleBar_ && onTitleDragMove)
        onTitleDragMove (e);
}

void ObsGuideContent::mouseUp (const juce::MouseEvent& e)
{
    draggingTitleBar_ = false;
    if (pressedId_.isEmpty())
        return;

    const auto id = pressedId_;
    pressedId_.clear();
    repaint();

    for (const auto& btn : buttons_)
    {
        if (btn.id == id && btn.bounds.contains (e.getPosition()))
        {
            handleButtonClick (id);
            break;
        }
    }
}

bool ObsGuideContent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return true;
    }
    return false;
}

void ObsGuideContent::handleButtonClick (const juce::String& id)
{
    if (id == "close")
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return;
    }

    if (id == "backdrop_transparent")
    {
        state_.obsBackdrop = PinkXP::BackdropMode::transparent;
        if (auto cb = callbacks_.onSelectObsBackdrop)
            cb (PinkXP::BackdropMode::transparent);
    }
    else if (id == "backdrop_green")
    {
        state_.obsBackdrop = PinkXP::BackdropMode::greenScreen;
        if (auto cb = callbacks_.onSelectObsBackdrop)
            cb (PinkXP::BackdropMode::greenScreen);
    }
    else if (id == "res_bar")
    {
        state_.obsResolution = ObsResolutionPreset::streamerBar1920x300;
        if (auto cb = callbacks_.onSelectObsResolution)
            cb (state_.obsResolution);
    }
    else if (id == "res_9x16")
    {
        state_.obsResolution = ObsResolutionPreset::vertical9x16;
        if (auto cb = callbacks_.onSelectObsResolution)
            cb (state_.obsResolution);
    }
    else if (id == "res_720p")
    {
        state_.obsResolution = ObsResolutionPreset::overlay1280x720;
        if (auto cb = callbacks_.onSelectObsResolution)
            cb (state_.obsResolution);
    }
    else if (id == "preset_cyber")
    {
        state_.obsResolution = ObsResolutionPreset::vertical9x16;
        if (auto cb = callbacks_.onApplyVerticalPreset)
            cb (y2k::preset::VerticalFramePresetId::cyberBeat);
        statusNote_ = y2k::tr ("Applied 9:16 Cyber Beat vertical frame!");
    }
    else if (id == "preset_crt")
    {
        state_.obsResolution = ObsResolutionPreset::vertical9x16;
        if (auto cb = callbacks_.onApplyVerticalPreset)
            cb (y2k::preset::VerticalFramePresetId::crtUnderground);
        statusNote_ = y2k::tr ("Applied 9:16 CRT Underground vertical frame!");
    }
    else if (id == "preset_vocal")
    {
        state_.obsResolution = ObsResolutionPreset::vertical9x16;
        if (auto cb = callbacks_.onApplyVerticalPreset)
            cb (y2k::preset::VerticalFramePresetId::minimalVocal);
        statusNote_ = y2k::tr ("Applied 9:16 Minimal Vocal vertical frame!");
    }
    else if (id == "toggle_obs_mode")
    {
        ObsOverlayConfig cfg;
        cfg.backdrop       = state_.obsBackdrop;
        cfg.resolution     = state_.obsResolution;
        cfg.lockDimensions = true;
        cfg.hideChrome     = true;
        if (auto cb = callbacks_.onToggleObsOverlayMode)
            cb (cfg);
    }
    else if (id == "toggle_local_export")
    {
        const bool next = ! state_.localExportEnabled;
        state_.localExportEnabled = next;
        if (auto cb = callbacks_.onToggleLocalExport)
            cb (next);
    }
    else if (id == "copy_export_path")
    {
        const auto p = state_.exportFolderPath.isNotEmpty()
                           ? state_.exportFolderPath
                           : getDefaultObsExportDirectory().getFullPathName();
        juce::SystemClipboard::copyTextToClipboard (p);
        statusNote_ = y2k::tr ("Copied OBS export folder path to clipboard!");
    }
    else if (id == "open_export_folder")
    {
        if (auto cb = callbacks_.onOpenExportFolder)
            cb();
    }
    else if (id == "toggle_ws")
    {
        const bool next = ! state_.webSocketEnabled;
        state_.webSocketEnabled = next;
        if (auto cb = callbacks_.onToggleWebSocket)
            cb (next);
    }
    else if (id == "copy_ws_url")
    {
        juce::SystemClipboard::copyTextToClipboard (state_.webSocketUrl);
        statusNote_ = y2k::tr ("Copied localhost WebSocket URL to clipboard!");
    }

    refreshState();
}

// ==========================================================
// ObsGuideDialog
// ==========================================================
ObsGuideDialog::ObsGuideDialog (juce::Rectangle<int> anchorScreenBounds,
                                ObsGuideCallbacks callbacks)
    : juce::DocumentWindow (y2k::tr ("Y2K METER // OBS CAPTURE GUIDE"),
                            PinkXP::face,
                            0,
                            false),
      anchorScreenBounds_ (anchorScreenBounds),
      onCloseRequested_ (callbacks.onCloseRequested)
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (false, false);
    setDropShadowEnabled (false);
    setOpaque (true);
    setAlwaysOnTop (true);

    callbacks.onCloseRequested = [this]() { closeButtonPressed(); };

    content_ = new ObsGuideContent (std::move (callbacks));
    content_->onTitleDragStart = [this] (const juce::MouseEvent& e)
    {
        dragger_.startDraggingComponent (this, e.getEventRelativeTo (this));
    };
    content_->onTitleDragMove = [this] (const juce::MouseEvent& e)
    {
        dragger_.dragComponent (this, e.getEventRelativeTo (this), nullptr);
    };

    setContentOwned (content_, false);
    recenterInAnchorDisplay (anchorScreenBounds_);

    addToDesktop (juce::ComponentPeer::windowHasDropShadow);
   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif
    setVisible (true);
    toFront (true);
    content_->grabKeyboardFocus();
}

ObsGuideDialog::~ObsGuideDialog()
{
    removeFromDesktop();
}

void ObsGuideDialog::refreshState()
{
    if (content_ != nullptr)
        content_->refreshState();
}

void ObsGuideDialog::recenterInAnchorDisplay (juce::Rectangle<int> anchor)
{
    const auto req = (content_ != nullptr) ? content_->computeRequiredSize() : juce::Point<int> (760, 556);
    auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = anchor.isEmpty() ? displays.getPrimaryDisplay()
                                        : displays.getDisplayForRect (anchor);
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();

    const auto area = (disp != nullptr && ! disp->userArea.isEmpty())
                          ? disp->userArea
                          : juce::Rectangle<int> (0, 0, 1280, 720);
    const int w = juce::jmin (req.x, area.getWidth()  - 24);
    const int h = juce::jmin (req.y, area.getHeight() - 24);
    const int x = area.getX() + (area.getWidth()  - w) / 2;
    const int y = area.getY() + (area.getHeight() - h) / 2;
    setBounds (x, y, w, h);
    if (content_ != nullptr)
        content_->setBounds (0, 0, w, h);
}

void ObsGuideDialog::closeButtonPressed()
{
    if (auto cb = onCloseRequested_)
        cb();
}

} // namespace y2k::obs
