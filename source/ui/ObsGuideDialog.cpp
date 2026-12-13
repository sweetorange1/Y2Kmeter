#include "source/ui/ObsGuideDialog.h"

#include "source/i18n/Localisation.h"
#include "source/ui/SkinCraft.h"

namespace y2k::obs
{
namespace
{
    juce::String getNextLangLabel()
    {
        return y2k::i18n::getCurrentLanguage().code.startsWithIgnoreCase ("zh")
                   ? "EN"
                   : juce::String::fromUTF8 ("中");
    }

    bool matchesVerticalPresetSlug (const juce::String& activeSlug,
                                    y2k::preset::VerticalFramePresetId id)
    {
        const auto clean = activeSlug.trim();
        if (clean.isEmpty())
            return false;

        const auto& meta = y2k::preset::getVerticalFramePresetMeta (id);
        if (clean.equalsIgnoreCase (meta.slug))
            return true;

        switch (id)
        {
            case y2k::preset::VerticalFramePresetId::cyberBeat:
                return clean.equalsIgnoreCase ("p08_cyber_beat_9x16")
                    || clean.equalsIgnoreCase ("verticalCyberBeat");
            case y2k::preset::VerticalFramePresetId::crtUnderground:
                return clean.equalsIgnoreCase ("p08_crt_underground_9x16")
                    || clean.equalsIgnoreCase ("verticalCrtUnderground");
            case y2k::preset::VerticalFramePresetId::minimalVocal:
                return clean.equalsIgnoreCase ("p08_minimal_vocal_9x16")
                    || clean.equalsIgnoreCase ("verticalMinimalVocal");
            case y2k::preset::VerticalFramePresetId::fullBleedBeatMv:
                return clean.equalsIgnoreCase ("p08_full_bleed_beat_mv_9x16")
                    || clean.equalsIgnoreCase ("verticalFullBleedBeatMv");
            case y2k::preset::VerticalFramePresetId::milkdropShortsStage:
                return clean.equalsIgnoreCase ("p08_milkdrop_shorts_stage_9x16")
                    || clean.equalsIgnoreCase ("verticalMilkdropShortsStage");
            default:
                return false;
        }
    }

    void drawCraftButton (juce::Graphics& g,
                          juce::Rectangle<int> rc,
                          const juce::String& label,
                          bool active,
                          bool primary,
                          bool hovered,
                          bool pressed)
    {
        if (rc.isEmpty())
            return;

        const bool isPixelBevel = (PinkXP::getSkinTokens().frameStyle == PinkXP::FrameStyle::pixelBevel);
        juce::Colour fill = PinkXP::btnFace;
        juce::Colour fg   = PinkXP::readableInkOn (fill);
        auto state        = PinkXP::ControlState::normal;

        if (active || primary)
        {
            fill  = pressed ? PinkXP::sel.darker (0.14f)
                            : (hovered ? PinkXP::sel.brighter (0.10f) : PinkXP::sel);
            fg    = PinkXP::readableInkOn (fill);
            state = pressed       ? PinkXP::ControlState::pressed
                  : isPixelBevel  ? (active ? PinkXP::ControlState::pressed : PinkXP::ControlState::normal)
                                  : PinkXP::ControlState::active;
        }
        else
        {
            fill  = hovered ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.14f) : PinkXP::btnFace;
            fg    = PinkXP::readableInkOn (fill);
            state = pressed ? PinkXP::ControlState::pressed
                  : hovered ? PinkXP::ControlState::hover
                            : PinkXP::ControlState::normal;
        }

        PinkXP::Craft::drawControlChrome (g, rc, fill, state);

        const auto font   = PinkXP::getNoteFont (9.0f, (active || primary) ? juce::Font::bold : juce::Font::plain);
        const int  nudge  = juce::roundToInt (PinkXP::opticalNudge (font));
        const auto textRc = rc.reduced (PinkXP::ui (5), 0).translated (pressed ? 1 : 0, nudge + (pressed ? 1 : 0));
        g.setFont (font);
        g.setColour (fg);
        g.drawText (label, textRc, juce::Justification::centred, true);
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
        g.setColour (PinkXP::readableInkOn (PinkXP::sel));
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
    return { PinkXP::ui (668), PinkXP::ui (468) };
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
        case StatusKind::locked:               return y2k::tr ("Window size locked - click again anytime to unlock.");
        case StatusKind::unlocked:             return y2k::tr ("Window size unlocked.");
        case StatusKind::backdropNormal:       return y2k::tr ("Switched to Normal (Opaque) backdrop.");
        case StatusKind::backdropTransparent:  return y2k::tr ("Switched to True Transparent - check Allow Transparency in OBS.");
        case StatusKind::backdropGreen:        return y2k::tr ("Switched to Green Screen #00FF00 - add Chroma Key filter in OBS.");
        case StatusKind::presetCyber:          return y2k::tr ("Applied 9:16 Cyber Beat vertical frame!");
        case StatusKind::presetCrt:            return y2k::tr ("Applied 9:16 CRT Underground vertical frame!");
        case StatusKind::presetVocal:          return y2k::tr ("Applied 9:16 Minimal Vocal vertical frame!");
        case StatusKind::presetFullBleedMv:    return y2k::tr ("Applied 9:16 Full-Bleed Beat MV vertical frame!");
        case StatusKind::presetMilkdropShorts: return y2k::tr ("Applied 9:16 MilkDrop Shorts Stage vertical frame!");
        case StatusKind::none:
        default:                               return {};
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

bool ObsGuideContent::isButtonActiveByIdForTest (const juce::String& id) const
{
    for (const auto& b : buttons_)
        if (b.id == id)
            return b.active;
    return false;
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

    const int quickH = PinkXP::ui (182);
    quickCardRc_ = work.removeFromTop (juce::jmin (quickH, juce::jmax (PinkXP::ui (156), work.getHeight() - PinkXP::ui (140))));
    work.removeFromTop (gap);
    guideCardRc_ = work;

    // ---- Card 1: Quick Setup (Backdrop + Lock Window Size + All 5 Official 9:16 Vertical Frames) ----
    {
        auto inner = quickCardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        inner.removeFromTop (PinkXP::ui (26)); // header

        const int rowH = PinkXP::ui (24);
        const int lblW = PinkXP::ui (72);
        const int bgap = PinkXP::ui (6);
        const int vgap = PinkXP::ui (7);

        // Row 1: Direct Backdrop Buttons (Normal / Transparent / Green Screen)
        auto r1 = inner.removeFromTop (rowH);
        inner.removeFromTop (vgap);
        r1.removeFromLeft (lblW);
        const int bBtnW = juce::jmax (PinkXP::ui (64), (r1.getWidth() - bgap * 2) / 3);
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
        lockRowRc_ = inner.removeFromTop (rowH);
        inner.removeFromTop (vgap);
        const int cbSz = PinkXP::ui (16);
        lockBoxRc_ = { lockRowRc_.getX() + lblW,
                       lockRowRc_.getY() + (lockRowRc_.getHeight() - cbSz) / 2,
                       cbSz, cbSz };

        // Row 3a & 3b: All 5 Official 9:16 Vertical Recording & MV Presets (3 + 2 non-clipping grid)
        using y2k::preset::VerticalFramePresetId;
        using y2k::preset::getVerticalFramePresetMeta;

        auto r3a = inner.removeFromTop (rowH);
        r3a.removeFromLeft (lblW);
        const int pBtnW3 = juce::jmax (PinkXP::ui (64), (r3a.getWidth() - bgap * 2) / 3);

        const auto& metaCyber   = getVerticalFramePresetMeta (VerticalFramePresetId::cyberBeat);
        const auto& metaCrt     = getVerticalFramePresetMeta (VerticalFramePresetId::crtUnderground);
        const auto& metaVocal   = getVerticalFramePresetMeta (VerticalFramePresetId::minimalVocal);
        const auto& metaBeatMv  = getVerticalFramePresetMeta (VerticalFramePresetId::fullBleedBeatMv);
        const auto& metaMdStage = getVerticalFramePresetMeta (VerticalFramePresetId::milkdropShortsStage);

        buttons_.push_back ({
            "preset_cyber",
            y2k::tr (metaCyber.shortTagKey),
            r3a.removeFromLeft (pBtnW3),
            matchesVerticalPresetSlug (state_.activeLayoutPresetSlug, VerticalFramePresetId::cyberBeat),
            false
        });
        r3a.removeFromLeft (bgap);
        buttons_.push_back ({
            "preset_crt",
            y2k::tr (metaCrt.shortTagKey),
            r3a.removeFromLeft (pBtnW3),
            matchesVerticalPresetSlug (state_.activeLayoutPresetSlug, VerticalFramePresetId::crtUnderground),
            false
        });
        r3a.removeFromLeft (bgap);
        buttons_.push_back ({
            "preset_vocal",
            y2k::tr (metaVocal.shortTagKey),
            r3a,
            matchesVerticalPresetSlug (state_.activeLayoutPresetSlug, VerticalFramePresetId::minimalVocal),
            false
        });

        inner.removeFromTop (PinkXP::ui (6));
        auto r3b = inner.removeFromTop (rowH);
        r3b.removeFromLeft (lblW);
        const int pBtnW2 = juce::jmax (PinkXP::ui (80), (r3b.getWidth() - bgap) / 2);

        buttons_.push_back ({
            "preset_beat_mv",
            y2k::tr (metaBeatMv.shortTagKey),
            r3b.removeFromLeft (pBtnW2),
            matchesVerticalPresetSlug (state_.activeLayoutPresetSlug, VerticalFramePresetId::fullBleedBeatMv),
            false
        });
        r3b.removeFromLeft (bgap);
        buttons_.push_back ({
            "preset_milkdrop_shorts",
            y2k::tr (metaMdStage.shortTagKey),
            r3b,
            matchesVerticalPresetSlug (state_.activeLayoutPresetSlug, VerticalFramePresetId::milkdropShortsStage),
            false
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

    // Language toggle + close buttons (unified via Craft::drawControlChrome)
    {
        const auto langFill  = langHovered_ ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.16f) : PinkXP::btnFace;
        const auto langState = langPressed_ ? PinkXP::ControlState::pressed
                             : langHovered_ ? PinkXP::ControlState::hover
                                            : PinkXP::ControlState::normal;
        PinkXP::Craft::drawControlChrome (g, langBtnRc_, langFill, langState);
        g.setColour (PinkXP::readableInkOn (langFill));
        PinkXP::SymbolGlyphs::drawText (g, getNextLangLabel(), langBtnRc_,
                                        juce::Justification::centred, PinkXP::getFont (8.0f, juce::Font::bold));

        const auto closeFill  = closeHovered_ ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.16f) : PinkXP::btnFace;
        const auto closeState = closePressed_ ? PinkXP::ControlState::pressed
                              : closeHovered_ ? PinkXP::ControlState::hover
                                              : PinkXP::ControlState::normal;
        PinkXP::Craft::drawControlChrome (g, closeBtnRc_, closeFill, closeState);
        PinkXP::SymbolGlyphs::drawIconGlyph (g, "x", closeBtnRc_, 11.0f, PinkXP::readableInkOn (closeFill), -1, -1);
    }

    // 2) Two Clean Cards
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
        const int  lblW    = PinkXP::ui (72);
        const int  vgap    = PinkXP::ui (7);

        auto r1 = inner.removeFromTop (PinkXP::ui (24));
        g.setFont (lblFont);
        g.setColour (PinkXP::ink);
        g.drawText (y2k::tr ("Backdrop"), r1.withWidth (lblW), juce::Justification::centredLeft, true);

        inner.removeFromTop (vgap);
        auto r2 = inner.removeFromTop (PinkXP::ui (24));
        g.drawText (y2k::tr ("Window"), r2.withWidth (lblW), juce::Justification::centredLeft, true);

        // Lock Window Size checkbox (via Craft::drawControlChrome for skin-consistent corners)
        const auto cbFill  = state_.windowSizeLocked
                                 ? PinkXP::sel
                                 : (lockHovered_ ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.16f) : PinkXP::btnFace);
        const auto cbState = state_.windowSizeLocked
                                 ? PinkXP::ControlState::pressed
                                 : (lockHovered_ ? PinkXP::ControlState::hover : PinkXP::ControlState::normal);
        PinkXP::Craft::drawControlChrome (g, lockBoxRc_, cbFill, cbState);
        if (state_.windowSizeLocked)
        {
            g.setColour (PinkXP::readableInkOn (cbFill));
            const auto ck = lockBoxRc_.reduced (PinkXP::ui (3));
            g.fillRect (ck.getX(),                  ck.getCentreY(),                  PinkXP::ui (3), PinkXP::ui (3));
            g.fillRect (ck.getX() + PinkXP::ui (3), ck.getBottom() - PinkXP::ui (4),  PinkXP::ui (3), PinkXP::ui (3));
            g.fillRect (ck.getX() + PinkXP::ui (6), ck.getY() + PinkXP::ui (1),       PinkXP::ui (3), PinkXP::ui (6));
        }

        const auto activeAccent = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 4.5f);
        const auto cbTextRc     = lockRowRc_.withLeft (lockBoxRc_.getRight() + PinkXP::ui (8));
        g.setFont (PinkXP::getNoteFont (9.0f, state_.windowSizeLocked ? juce::Font::bold : juce::Font::plain));
        g.setColour (state_.windowSizeLocked ? activeAccent : PinkXP::ink);
        g.drawText (y2k::tr ("Lock Window Size (Prevent Resize & Keep Full FPS)"),
                    cbTextRc, juce::Justification::centredLeft, true);

        inner.removeFromTop (vgap);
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

        const auto lineFont     = PinkXP::getNoteFont (9.0f, juce::Font::plain);
        const auto boldFont     = PinkXP::getNoteFont (9.0f, juce::Font::bold);
        const auto accentOnCard = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 4.5f);
        const int  lineH        = juce::jmax (PinkXP::ui (26), leftCol.getHeight() / 3);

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
            g.setColour (i == 1 ? accentOnCard : PinkXP::ink);
            g.drawFittedText (steps[i], row, juce::Justification::centredLeft, 2);
        }

        // Right sunken anti-black-screen box (2 plain tips)
        PinkXP::drawSunken (g, rightCol, PinkXP::face);
        g.setColour (PinkXP::sel.withAlpha (0.75f));
        g.drawRect (rightCol, 1);

        auto box = rightCol.reduced (PinkXP::ui (8), PinkXP::ui (6));
        const auto accentOnFace = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::face, 4.5f);
        g.setFont (boldFont);
        g.setColour (accentOnFace);
        g.drawText (y2k::tr ("Anti-Black-Screen Checklist"), box.removeFromTop (PinkXP::ui (18)),
                    juce::Justification::centredLeft, true);

        const auto tipFont = PinkXP::getNoteFont (8.6f, juce::Font::plain);
        const juce::String tips[2] = {
            y2k::tr ("- Do NOT minimize to taskbar (leave behind OBS or use Tray)"),
            y2k::tr ("- Put OBS & Y2Kmeter on the same GPU in Windows Graphics")
        };
        const int tipH = juce::jmax (PinkXP::ui (30), box.getHeight() / 2);
        g.setFont (tipFont);
        g.setColour (PinkXP::readableInkOn (PinkXP::face));
        for (int i = 0; i < 2; ++i)
            g.drawFittedText (tips[i], box.removeFromTop (tipH), juce::Justification::centredLeft, 3);
    }

    // 3) Action Buttons (unified via Craft::drawControlChrome)
    for (const auto& btn : buttons_)
    {
        drawCraftButton (g, btn.bounds, btn.label, btn.active, btn.primary,
                         hoveredId_ == btn.id, pressedId_ == btn.id);
    }

    // 4) Footer Status Note
    {
        auto msgRc = footerRc_.withTrimmedRight (PinkXP::ui (100));
        const juce::String activeStatus = resolveStatusNote();
        const auto statusCol = activeStatus.isNotEmpty()
                                   ? PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::face, 4.5f)
                                   : PinkXP::readableInkOn (PinkXP::face).withAlpha (0.80f);
        g.setFont (PinkXP::getNoteFont (8.5f, activeStatus.isNotEmpty() ? juce::Font::bold : juce::Font::plain));
        g.setColour (statusCol);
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
        langPressed_ = true;
        repaint();
        return;
    }

    if (closeBtnRc_.contains (p))
    {
        closePressed_ = true;
        repaint();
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
    const auto p = e.getPosition();

    if (langPressed_)
    {
        langPressed_ = false;
        if (langBtnRc_.contains (p))
        {
            y2k::i18n::cycleToNextLanguage();
            if (auto cb = callbacks_.onLanguageCycled)
                cb();
            rebuildLayout();
        }
        repaint();
        return;
    }

    if (closePressed_)
    {
        closePressed_ = false;
        repaint();
        if (closeBtnRc_.contains (p))
            if (auto cb = callbacks_.onCloseRequested)
                cb();
        return;
    }

    if (pressedId_.isEmpty())
        return;

    const auto id = pressedId_;
    pressedId_.clear();
    repaint();

    for (const auto& btn : buttons_)
    {
        if (btn.id == id && btn.bounds.contains (p))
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

    auto applyVertical = [this] (y2k::preset::VerticalFramePresetId presetId, StatusKind kind)
    {
        const auto& meta = y2k::preset::getVerticalFramePresetMeta (presetId);
        state_.activeLayoutPresetSlug = meta.slug;
        if (auto cb = callbacks_.onApplyVerticalPreset)
            cb (presetId);
        statusKind_ = kind;
        if (callbacks_.queryState)
        {
            auto queried = callbacks_.queryState();
            if (queried.activeLayoutPresetSlug.isEmpty())
                queried.activeLayoutPresetSlug = meta.slug;
            state_ = std::move (queried);
        }
        rebuildLayout();
        repaint();
    };

    if (id == "backdrop_normal")
    {
        state_.activeBackdrop = PinkXP::BackdropMode::normal;
        if (auto cb = callbacks_.onSelectBackdrop)
            cb (PinkXP::BackdropMode::normal);
        statusKind_ = StatusKind::backdropNormal;
        refreshState();
    }
    else if (id == "backdrop_transparent")
    {
        state_.activeBackdrop = PinkXP::BackdropMode::transparent;
        if (auto cb = callbacks_.onSelectBackdrop)
            cb (PinkXP::BackdropMode::transparent);
        statusKind_ = StatusKind::backdropTransparent;
        refreshState();
    }
    else if (id == "backdrop_green")
    {
        state_.activeBackdrop = PinkXP::BackdropMode::greenScreen;
        if (auto cb = callbacks_.onSelectBackdrop)
            cb (PinkXP::BackdropMode::greenScreen);
        statusKind_ = StatusKind::backdropGreen;
        refreshState();
    }
    else if (id == "preset_cyber")
    {
        applyVertical (y2k::preset::VerticalFramePresetId::cyberBeat, StatusKind::presetCyber);
    }
    else if (id == "preset_crt")
    {
        applyVertical (y2k::preset::VerticalFramePresetId::crtUnderground, StatusKind::presetCrt);
    }
    else if (id == "preset_vocal")
    {
        applyVertical (y2k::preset::VerticalFramePresetId::minimalVocal, StatusKind::presetVocal);
    }
    else if (id == "preset_beat_mv")
    {
        applyVertical (y2k::preset::VerticalFramePresetId::fullBleedBeatMv, StatusKind::presetFullBleedMv);
    }
    else if (id == "preset_milkdrop_shorts")
    {
        applyVertical (y2k::preset::VerticalFramePresetId::milkdropShortsStage, StatusKind::presetMilkdropShorts);
    }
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
