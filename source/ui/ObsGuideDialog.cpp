#include "source/ui/ObsGuideDialog.h"
#include "source/i18n/Localisation.h"

namespace y2k::obs
{
namespace
{
    juce::String getNextLangLabel()
    {
        return y2k::i18n::getCurrentLanguage().code.startsWithIgnoreCase ("zh") ? "EN" : juce::String::fromUTF8 ("中");
    }

    void drawPixelButton (juce::Graphics& g,
                          juce::Rectangle<int> rc,
                          const juce::String& label,
                          bool active,
                          bool primary,
                          bool hovered,
                          bool pressed)
    {
        if (rc.isEmpty())
            return;

        juce::Colour bg = PinkXP::btnFace;
        juce::Colour fg = PinkXP::ink;

        if (active || primary)
        {
            bg = hovered ? PinkXP::sel.brighter (0.14f) : PinkXP::sel;
            fg = PinkXP::selInk;
        }
        else if (hovered)
        {
            bg = PinkXP::pink200;
        }

        if (pressed)
            PinkXP::drawSunken (g, rc, bg.darker (0.08f));
        else
            PinkXP::drawRaised (g, rc, bg);

        g.setColour (active ? PinkXP::dark : PinkXP::shdw);
        g.drawRect (rc, 1);

        const auto textRc = pressed ? rc.translated (1, 1) : rc;
        g.setFont (PinkXP::getNoteFont (9.0f, (active || primary) ? juce::Font::bold : juce::Font::plain));
        g.setColour (fg);
        g.drawText (label, textRc.reduced (PinkXP::ui (6), 0), juce::Justification::centred, true);
    }

    void drawSectionHeader (juce::Graphics& g,
                            juce::Rectangle<int> cardRc,
                            const char* badgeNum,
                            const juce::String& titleText)
    {
        const int pad = PinkXP::ui (10);
        const int bh  = PinkXP::ui (19);
        const int bw  = PinkXP::ui (26);
        const juce::Rectangle<int> badge (cardRc.getX() + pad, cardRc.getY() + PinkXP::ui (8), bw, bh);

        g.setColour (PinkXP::sel);
        g.fillRect (badge);
        g.setColour (PinkXP::dark);
        g.drawRect (badge, 1);

        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::bold));
        g.setColour (PinkXP::selInk);
        g.drawText (badgeNum, badge, juce::Justification::centred, false);

        const juce::Rectangle<int> titleRc (badge.getRight() + PinkXP::ui (8), badge.getY(),
                                            cardRc.getRight() - pad - (badge.getRight() + PinkXP::ui (8)), bh);
        g.setFont (PinkXP::getNoteFont (10.0f, juce::Font::bold));
        g.setColour (PinkXP::ink);
        g.drawText (titleText, titleRc, juce::Justification::centredLeft, true);
    }
} // namespace

ObsGuideContent::ObsGuideContent (ObsGuideCallbacks callbacks)
    : callbacks_ (std::move (callbacks))
{
    setWantsKeyboardFocus (true);
    setOpaque (true);
    refreshState();
}

ObsGuideContent::~ObsGuideContent() = default;

juce::Point<int> ObsGuideContent::computeRequiredSize() const
{
    return { PinkXP::ui (656), PinkXP::ui (420) };
}

void ObsGuideContent::refreshState()
{
    if (callbacks_.queryState)
        state_ = callbacks_.queryState();
    rebuildLayout();
    repaint();
}

juce::String ObsGuideContent::resolveStatusNote() const
{
    switch (statusKind_)
    {
        case StatusKind::locked:              return y2k::tr ("Window size locked - click again anytime to unlock.");
        case StatusKind::unlocked:            return y2k::tr ("Window size unlocked.");
        case StatusKind::backdropNormal:      return y2k::tr ("Switched to Normal (Opaque) backdrop.");
        case StatusKind::backdropTransparent: return y2k::tr ("Switched to True Transparent - check Allow Transparency in OBS.");
        case StatusKind::backdropGreen:       return y2k::tr ("Switched to Green Screen #00FF00 - add Chroma Key filter in OBS.");
        case StatusKind::presetCyber:         return y2k::tr ("Applied 9:16 Cyber Beat vertical frame!");
        case StatusKind::presetCrt:           return y2k::tr ("Applied 9:16 CRT Underground vertical frame!");
        case StatusKind::presetVocal:         return y2k::tr ("Applied 9:16 Minimal Vocal vertical frame!");
        case StatusKind::none:
        default:                              return {};
    }
}

juce::Rectangle<int> ObsGuideContent::getButtonBoundsByIdForTest (const juce::String& id) const
{
    for (const auto& b : buttons_)
        if (b.id == id)
            return b.bounds;
    return {};
}

juce::String ObsGuideContent::getButtonLabelByIdForTest (const juce::String& id) const
{
    for (const auto& b : buttons_)
        if (b.id == id)
            return b.label;
    return {};
}

juce::String ObsGuideContent::getLockCheckboxLabelForTest() const
{
    return y2k::tr ("Lock Window Size (Prevent Resize & Keep Full FPS)");
}

void ObsGuideContent::resized()
{
    rebuildLayout();
}

void ObsGuideContent::rebuildLayout()
{
    buttons_.clear();
    const auto b = getLocalBounds();
    if (b.getWidth() < 120 || b.getHeight() < 120)
        return;

    const int titleH = PinkXP::ui (26);
    titleBarRc_ = { b.getX() + 2, b.getY() + 2, b.getWidth() - 4, titleH };

    const int btnSz  = PinkXP::ui (20);
    const int langW  = PinkXP::ui (32);
    const int topPad = titleBarRc_.getY() + (titleBarRc_.getHeight() - btnSz) / 2;
    closeBtnRc_ = { titleBarRc_.getRight() - PinkXP::ui (4) - btnSz, topPad, btnSz, btnSz };
    langBtnRc_  = { closeBtnRc_.getX() - PinkXP::ui (4) - langW,     topPad, langW, btnSz };

    const int pad = PinkXP::ui (12);
    const int gap = PinkXP::ui (10);
    auto work = b.withTrimmedTop (titleBarRc_.getBottom() + PinkXP::ui (8))
                 .reduced (pad, 0)
                 .withTrimmedBottom (PinkXP::ui (10));

    const int footH = PinkXP::ui (30);
    footerRc_ = work.removeFromBottom (footH);
    work.removeFromBottom (PinkXP::ui (6));

    const int closeW = PinkXP::ui (92);
    buttons_.push_back ({
        "close", y2k::tr ("Close"),
        { footerRc_.getRight() - closeW, footerRc_.getY() + PinkXP::ui (2), closeW, PinkXP::ui (26) },
        false, false
    });

    const int quickH = PinkXP::ui (150);
    quickCardRc_ = work.removeFromTop (quickH);
    work.removeFromTop (gap);
    guideCardRc_ = work;

    // ---- Card 1: Quick Setup (Backdrop + Lock Window Size + 3x 9:16 Frames) ----
    {
        auto inner = quickCardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (26)); // header

        const int rowH = PinkXP::ui (24);
        const int lblW = PinkXP::ui (76);
        const int bgap = PinkXP::ui (6);

        // Row 1: Direct Backdrop Buttons (Normal / Transparent / Green Screen)
        auto r1 = inner.removeFromTop (rowH);
        inner.removeFromTop (PinkXP::ui (8));
        r1.removeFromLeft (lblW);
        const int bBtnW = juce::jmax (PinkXP::ui (110), (r1.getWidth() - bgap * 2) / 3);
        const bool isNormal = (state_.activeBackdrop == PinkXP::BackdropMode::normal);
        const bool isTrans  = (state_.activeBackdrop == PinkXP::BackdropMode::transparent
                            || state_.activeBackdrop == PinkXP::BackdropMode::transparentClickThrough);
        const bool isGreen  = (state_.activeBackdrop == PinkXP::BackdropMode::greenScreen);

        buttons_.push_back ({
            "backdrop_normal", y2k::tr ("Normal"),
            r1.removeFromLeft (bBtnW), isNormal, false
        });
        r1.removeFromLeft (bgap);
        buttons_.push_back ({
            "backdrop_transparent", y2k::tr ("True Transparent"),
            r1.removeFromLeft (bBtnW), isTrans, false
        });
        r1.removeFromLeft (bgap);
        buttons_.push_back ({
            "backdrop_green", y2k::tr ("Green Screen #00FF00"),
            r1, isGreen, false
        });

        // Row 2: Simple Checkbox — Lock Window Size (never hides toolbar!)
        lockRowRc_ = inner.removeFromTop (PinkXP::ui (24));
        inner.removeFromTop (PinkXP::ui (8));
        const int cbSz = PinkXP::ui (16);
        lockBoxRc_ = { lockRowRc_.getX() + lblW,
                       lockRowRc_.getY() + (lockRowRc_.getHeight() - cbSz) / 2,
                       cbSz, cbSz };

        // Row 3: 3 Official 9:16 Vertical DAW Recording Frames
        auto r3 = inner.removeFromTop (rowH);
        r3.removeFromLeft (lblW);
        const int pBtnW = juce::jmax (PinkXP::ui (110), (r3.getWidth() - bgap * 2) / 3);
        buttons_.push_back ({
            "preset_cyber", y2k::tr ("9:16 Cyber Beat"),
            r3.removeFromLeft (pBtnW), false, false
        });
        r3.removeFromLeft (bgap);
        buttons_.push_back ({
            "preset_crt", y2k::tr ("9:16 CRT Underground"),
            r3.removeFromLeft (pBtnW), false, false
        });
        r3.removeFromLeft (bgap);
        buttons_.push_back ({
            "preset_vocal", y2k::tr ("9:16 Minimal Vocal"),
            r3, false, false
        });
    }
}

void ObsGuideContent::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds();
    PinkXP::drawRaised (g, b, PinkXP::face);
    g.setColour (PinkXP::dark);
    g.drawRect (b, 2);

    // 1) Title Bar
    PinkXP::drawPinkTitleBar (g, titleBarRc_, y2k::tr ("Y2K METER // OBS CAPTURE HELP"), 10.5f);
    g.setColour (PinkXP::titleBarDividerColour());
    g.fillRect (b.getX() + 2, titleBarRc_.getBottom(), b.getWidth() - 4, 1);

    // Language toggle + close buttons
    PinkXP::drawRaised (g, langBtnRc_, langHovered_ ? PinkXP::pink200 : PinkXP::btnFace);
    g.setColour (PinkXP::ink);
    PinkXP::SymbolGlyphs::drawText (g, getNextLangLabel(), langBtnRc_,
                                    juce::Justification::centred, PinkXP::getFont (8.0f, juce::Font::bold));

    PinkXP::drawRaised (g, closeBtnRc_, closeHovered_ ? PinkXP::pink200 : PinkXP::btnFace);
    PinkXP::SymbolGlyphs::drawIconGlyph (g, "x", closeBtnRc_, 11.0f, PinkXP::ink, -1, -1);

    // 2) Two Clean Cards (0px corners, hard 2px border)
    auto drawCardFrame = [&] (juce::Rectangle<int> rc)
    {
        PinkXP::drawSunken (g, rc, PinkXP::content);
        g.setColour (PinkXP::dark);
        g.drawRect (rc, 2);
    };
    drawCardFrame (quickCardRc_);
    drawCardFrame (guideCardRc_);

    // ---- Card 1: Quick Setup ----
    drawSectionHeader (g, quickCardRc_, "01", y2k::tr ("Quick Setup"));
    {
        auto inner = quickCardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (26));
        const auto lblFont = PinkXP::getNoteFont (9.0f, juce::Font::bold);
        const int  lblW    = PinkXP::ui (76);

        auto r1 = inner.removeFromTop (PinkXP::ui (24));
        g.setFont (lblFont);
        g.setColour (PinkXP::ink);
        g.drawText (y2k::tr ("Backdrop"), r1.withWidth (lblW), juce::Justification::centredLeft, true);

        inner.removeFromTop (PinkXP::ui (8));
        auto r2 = inner.removeFromTop (PinkXP::ui (24));
        g.drawText (y2k::tr ("Window"), r2.withWidth (lblW), juce::Justification::centredLeft, true);

        // Lock Window Size pixel checkbox
        PinkXP::drawSunken (g, lockBoxRc_, state_.windowSizeLocked ? PinkXP::sel : (lockHovered_ ? PinkXP::pink100 : PinkXP::btnFace));
        g.setColour (PinkXP::dark);
        g.drawRect (lockBoxRc_, 1);
        if (state_.windowSizeLocked)
        {
            g.setColour (PinkXP::selInk);
            const auto ck = lockBoxRc_.reduced (PinkXP::ui (3));
            g.fillRect (ck.getX(),     ck.getCentreY(),     PinkXP::ui (3), PinkXP::ui (3));
            g.fillRect (ck.getX() + PinkXP::ui (3), ck.getBottom() - PinkXP::ui (4), PinkXP::ui (3), PinkXP::ui (3));
            g.fillRect (ck.getX() + PinkXP::ui (6), ck.getY() + PinkXP::ui (1), PinkXP::ui (3), PinkXP::ui (6));
        }

        const auto cbTextRc = lockRowRc_.withLeft (lockBoxRc_.getRight() + PinkXP::ui (8));
        g.setFont (PinkXP::getNoteFont (9.0f, state_.windowSizeLocked ? juce::Font::bold : juce::Font::plain));
        g.setColour (state_.windowSizeLocked ? PinkXP::sel : PinkXP::ink);
        g.drawText (y2k::tr ("Lock Window Size (Prevent Resize & Keep Full FPS)"),
                    cbTextRc, juce::Justification::centredLeft, true);

        inner.removeFromTop (PinkXP::ui (8));
        auto r3 = inner.removeFromTop (PinkXP::ui (24));
        g.setFont (lblFont);
        g.setColour (PinkXP::ink);
        g.drawText (y2k::tr ("9:16 Frames"), r3.withWidth (lblW), juce::Justification::centredLeft, true);
    }

    // ---- Card 2: Plain-Language OBS 3-Step Guide ----
    drawSectionHeader (g, guideCardRc_, "02", y2k::tr ("OBS 3-Step Plain-Language Guide"));
    {
        auto inner = guideCardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (28));

        const int gap   = PinkXP::ui (10);
        const int leftW = (inner.getWidth() - gap) * 56 / 100;
        auto leftCol  = inner.removeFromLeft (leftW);
        inner.removeFromLeft (gap);
        auto rightCol = inner;

        const auto lineFont = PinkXP::getNoteFont (9.0f, juce::Font::plain);
        const auto boldFont = PinkXP::getNoteFont (9.0f, juce::Font::bold);
        const int  lineH    = juce::jmax (PinkXP::ui (28), leftCol.getHeight() / 3);

        const juce::String steps[3] = {
            y2k::tr ("1. OBS Sources -> + -> Window Capture -> select Y2Kmeter.exe"),
            y2k::tr ("2. Capture Method: Windows 10 (1903 and up)"),
            state_.activeBackdrop == PinkXP::BackdropMode::greenScreen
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

        // Right sunken anti-black-screen box (2 plain tips)
        PinkXP::drawSunken (g, rightCol, PinkXP::face);
        g.setColour (PinkXP::sel.withAlpha (0.75f));
        g.drawRect (rightCol, 1);

        auto box = rightCol.reduced (PinkXP::ui (8), PinkXP::ui (6));
        g.setFont (boldFont);
        g.setColour (PinkXP::sel);
        g.drawText (y2k::tr ("Anti-Black-Screen Checklist"), box.removeFromTop (PinkXP::ui (18)),
                    juce::Justification::centredLeft, true);

        const auto tipFont = PinkXP::getNoteFont (8.6f, juce::Font::plain);
        const juce::String tips[2] = {
            y2k::tr ("- Do NOT minimize to taskbar (leave behind OBS or use Tray)"),
            y2k::tr ("- Put OBS & Y2Kmeter on the same GPU in Windows Graphics")
        };
        const int tipH = juce::jmax (PinkXP::ui (32), box.getHeight() / 2);
        g.setFont (tipFont);
        g.setColour (PinkXP::ink);
        for (int i = 0; i < 2; ++i)
            g.drawFittedText (tips[i], box.removeFromTop (tipH), juce::Justification::centredLeft, 3);
    }

    // 3) Pixel Action Buttons
    for (const auto& btn : buttons_)
    {
        drawPixelButton (g, btn.bounds, btn.label, btn.active, btn.primary,
                         hoveredId_ == btn.id, pressedId_ == btn.id);
    }

    // 4) Footer Status Note
    {
        auto msgRc = footerRc_.withTrimmedRight (PinkXP::ui (100));
        const juce::String activeStatus = resolveStatusNote();
        g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::plain));
        g.setColour (activeStatus.isNotEmpty() ? PinkXP::sel : PinkXP::ink.withAlpha (0.76f));
        const juce::String foot = activeStatus.isNotEmpty()
                                      ? activeStatus
                                      : y2k::tr ("Toolbar stays visible while you set up. Right-click Tray or Taskbar anytime to switch back to Normal.");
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
    const bool nextLock  = lockRowRc_.withLeft (lockBoxRc_.getX()).contains (p);
    const bool nextLang  = langBtnRc_.contains (p);
    const bool nextClose = closeBtnRc_.contains (p);

    if (nextHover != hoveredId_ || nextLock != lockHovered_ || nextLang != langHovered_ || nextClose != closeHovered_)
    {
        hoveredId_    = nextHover;
        lockHovered_  = nextLock;
        langHovered_  = nextLang;
        closeHovered_ = nextClose;
        setMouseCursor ((nextHover.isNotEmpty() || nextLock || nextLang || nextClose)
                            ? juce::MouseCursor::PointingHandCursor
                            : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void ObsGuideContent::mouseExit (const juce::MouseEvent&)
{
    if (hoveredId_.isNotEmpty() || lockHovered_ || langHovered_ || closeHovered_)
    {
        hoveredId_.clear();
        lockHovered_  = false;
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

    if (lockRowRc_.withLeft (lockBoxRc_.getX()).contains (p))
    {
        const bool nextLocked = ! state_.windowSizeLocked;
        state_.windowSizeLocked = nextLocked;
        if (auto cb = callbacks_.onToggleWindowSizeLock)
            cb (nextLocked);
        statusKind_ = nextLocked ? StatusKind::locked : StatusKind::unlocked;
        refreshState();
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

juce::String ObsGuideContent::getTooltip()
{
    if (lockHovered_)
        return y2k::help::make (y2k::tr ("Lock Window Size"), y2k::tr ("Prevent accidental resizing during OBS capture and keep full FPS without eco throttling."));
    if (langHovered_)
        return y2k::help::make (y2k::tr ("Language"), y2k::tr ("Switch the interface language (English / Chinese)."));
    if (hoveredId_ == "bg_normal" || hoveredId_ == "backdrop_normal")
        return y2k::help::make (y2k::tr ("Normal Backdrop"), y2k::tr ("Standard opaque Y2K window background."));
    if (hoveredId_ == "bg_transparent" || hoveredId_ == "backdrop_transparent")
        return y2k::help::make (y2k::tr ("True Transparent"), y2k::tr ("Per-pixel transparent background for OBS Window Capture (check Allow Transparency in OBS)."));
    if (hoveredId_ == "bg_green" || hoveredId_ == "backdrop_green")
        return y2k::help::make (y2k::tr ("Green Screen #00FF00"), y2k::tr ("Solid #00FF00 chroma-key backdrop for OBS Chroma Key filter."));
    if (hoveredId_.startsWith ("preset_"))
        return y2k::help::make (y2k::tr ("9:16 Vertical Frame"), y2k::tr ("Apply this 9:16 vertical recording layout without changing your theme or skin."));
    return {};
}

void ObsGuideContent::handleButtonClick (const juce::String& id)
{
    if (id == "close")
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return;
    }

    if (id == "backdrop_normal")
    {
        state_.activeBackdrop = PinkXP::BackdropMode::normal;
        if (auto cb = callbacks_.onSelectBackdrop)
            cb (PinkXP::BackdropMode::normal);
        statusKind_ = StatusKind::backdropNormal;
    }
    else if (id == "backdrop_transparent")
    {
        state_.activeBackdrop = PinkXP::BackdropMode::transparent;
        if (auto cb = callbacks_.onSelectBackdrop)
            cb (PinkXP::BackdropMode::transparent);
        statusKind_ = StatusKind::backdropTransparent;
    }
    else if (id == "backdrop_green")
    {
        state_.activeBackdrop = PinkXP::BackdropMode::greenScreen;
        if (auto cb = callbacks_.onSelectBackdrop)
            cb (PinkXP::BackdropMode::greenScreen);
        statusKind_ = StatusKind::backdropGreen;
    }
    else if (id == "preset_cyber")
    {
        if (auto cb = callbacks_.onApplyVerticalPreset)
            cb (y2k::preset::VerticalFramePresetId::cyberBeat);
        statusKind_ = StatusKind::presetCyber;
    }
    else if (id == "preset_crt")
    {
        if (auto cb = callbacks_.onApplyVerticalPreset)
            cb (y2k::preset::VerticalFramePresetId::crtUnderground);
        statusKind_ = StatusKind::presetCrt;
    }
    else if (id == "preset_vocal")
    {
        if (auto cb = callbacks_.onApplyVerticalPreset)
            cb (y2k::preset::VerticalFramePresetId::minimalVocal);
        statusKind_ = StatusKind::presetVocal;
    }

    refreshState();
}

// ============================================================================
// ObsGuideDialog
// ============================================================================
ObsGuideDialog::ObsGuideDialog (juce::Rectangle<int> anchorScreenBounds,
                                ObsGuideCallbacks callbacks)
    : juce::DocumentWindow (y2k::tr ("Y2K METER // OBS CAPTURE HELP"),
                            PinkXP::face,
                            0),
      anchorScreenBounds_ (anchorScreenBounds),
      onCloseRequested_ (callbacks.onCloseRequested)
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (false, false);
    setDropShadowEnabled (false);
    setOpaque (true);

    auto content = std::make_unique<ObsGuideContent> (std::move (callbacks));
    content_ = content.get();

    content_->onTitleDragStart = [this] (const juce::MouseEvent& e)
    {
        dragger_.startDraggingComponent (this, e.getEventRelativeTo (this));
    };
    content_->onTitleDragMove = [this] (const juce::MouseEvent& e)
    {
        dragger_.dragComponent (this, e.getEventRelativeTo (this), nullptr);
    };

    const auto req = content_->computeRequiredSize();
    setContentOwned (content.release(), false);
    setSize (req.x, req.y);
    recenterInAnchorDisplay (anchorScreenBounds_);
    setAlwaysOnTop (true);
    setVisible (true);

   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif

    toFront (true);
    if (content_ != nullptr)
        tooltipWindow_ = std::make_unique<Y2KTooltipWindow> (content_);
}

ObsGuideDialog::~ObsGuideDialog()
{
    tooltipWindow_.reset();
}

void ObsGuideDialog::refreshState()
{
    if (content_ != nullptr)
        content_->refreshState();
}

void ObsGuideDialog::refreshLanguageAndTheme()
{
    setName (y2k::tr ("Y2K METER // OBS CAPTURE HELP"));
    setBackgroundColour (PinkXP::face);
    if (content_ != nullptr)
        content_->refreshLanguageAndTheme();
    repaint();
}

void ObsGuideDialog::closeButtonPressed()
{
    if (auto cb = onCloseRequested_)
        cb();
}

void ObsGuideDialog::recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds)
{
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = ! anchorScreenBounds.isEmpty()
                           ? displays.getDisplayForRect (anchorScreenBounds)
                           : displays.getPrimaryDisplay();
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();

    const auto work = (disp != nullptr && ! disp->userArea.isEmpty())
                          ? disp->userArea
                          : juce::Rectangle<int> (0, 0, 1280, 720);

    const int w = juce::jmin (getWidth(),  juce::jmax (380, work.getWidth()  - 24));
    const int h = juce::jmin (getHeight(), juce::jmax (300, work.getHeight() - 24));
    setBounds (work.getCentreX() - w / 2, work.getCentreY() - h / 2, w, h);
}

} // namespace y2k::obs
