#include "source/ui/SteamReviewBanner.h"
#include "source/i18n/Localisation.h"
#include "source/steam/Y2KSteam.h"

#include <cmath>

namespace y2k::review
{

namespace
{
    constexpr const char* kBannerMessageKey =
        "Enjoying Y2K Meter? It's 100% free & open-source - an honest review on Steam really helps an indie dev!";
    constexpr const char* kReviewBtnKey  = "Leave a Review on Steam";
    constexpr const char* kDismissBtnKey = "Don't Ask Again";

    int measureSingleLineWidth (const juce::String& text, const juce::Font& font)
    {
        if (text.isEmpty())
            return 0;
        juce::AttributedString as;
        as.append (text, font, juce::Colours::black);
        as.setWordWrap (juce::AttributedString::none);
        juce::TextLayout tl;
        tl.createLayout (as, 10000.0f);
        return (int) std::ceil (tl.getWidth());
    }

    juce::TextLayout buildWrappedTextLayout (const juce::String& text,
                                             const juce::Font& font,
                                             juce::Colour colour,
                                             int maxWidth)
    {
        juce::AttributedString as;
        as.append (text, font, colour);
        as.setWordWrap (juce::AttributedString::byWord);
        as.setJustification (juce::Justification::centredLeft);
        juce::TextLayout tl;
        tl.createLayout (as, (float) juce::jmax (80, maxWidth));
        return tl;
    }

    // 12x12 1-bit 像素爱心徽章（零 Emoji，零跨平台缺字）
    void drawPixelHeartIcon (juce::Graphics& g, juce::Rectangle<int> area)
    {
        static const char* const kHeart[10] = {
            "..##....##..",
            ".#AA#..#AA#.",
            "#AHAA##AAAA#",
            "#AHAAAAAAAA#",
            "#AAAAAAAAAA#",
            ".#AAAAAAAA#.",
            "..#AAAAAA#..",
            "...#AAAA#...",
            "....#AA#....",
            ".....##....."
        };

        const int cell = juce::jmax (1, juce::jmin (area.getWidth() / 12, area.getHeight() / 10));
        const int drawW = cell * 12;
        const int drawH = cell * 10;
        const int ox = area.getX() + (area.getWidth()  - drawW) / 2;
        const int oy = area.getY() + (area.getHeight() - drawH) / 2;

        for (int r = 0; r < 10; ++r)
        {
            for (int c = 0; c < 12; ++c)
            {
                const char ch = kHeart[r][c];
                if (ch == '.')
                    continue;
                g.setColour (ch == '#' ? PinkXP::dark
                           : ch == 'H' ? PinkXP::hl
                                       : PinkXP::sel);
                g.fillRect (ox + c * cell, oy + r * cell, cell, cell);
            }
        }
    }
} // namespace

bool shouldShowReviewBanner (const ReviewPromptEligibility& s) noexcept
{
    if (! s.steamBackendLinked || s.isPluginHost || s.reviewPromptShown)
        return false;

    const bool isVeteran = (s.runtimeSeconds >= kVeteranMinRuntimeSeconds)
                        || (s.distinctActiveDays >= kVeteranMinDistinctDays);
    if (! isVeteran)
        return false;

    if (s.editorHeight < kMinEditorHeightPx || s.sessionVisibleSeconds < kMinSessionWarmupSeconds)
        return false;

    if (s.onboardingActive || s.isFullscreen || s.isClickThrough
        || s.isHiddenInTray || s.isMinimised || s.isChromeHidden)
        return false;

    return true;
}

juce::String formatLocalCalendarDay (juce::Time t)
{
    const int y = t.getYear();
    const int m = t.getMonth() + 1; // JUCE getMonth() is 0-based
    const int d = t.getDayOfMonth();
    return juce::String (y).paddedLeft ('0', 4) + "-"
         + juce::String (m).paddedLeft ('0', 2) + "-"
         + juce::String (d).paddedLeft ('0', 2);
}

int recordStandaloneLaunchCalendarDay (juce::PropertiesFile& settings, const juce::String& dayYmd)
{
    int count = juce::jmax (0, settings.getIntValue (kKeyActiveDayCount, 0));
    if (dayYmd.isEmpty())
        return count;

    const auto prevDay = settings.getValue (kKeyLastActiveDay, {});
    if (prevDay != dayYmd)
    {
        ++count;
        settings.setValue (kKeyLastActiveDay, dayYmd);
        settings.setValue (kKeyActiveDayCount, count);
    }
    return count;
}

bool openSteamReviewUrl (const juce::String& url,
                         std::function<bool (const char*)> overlayOpener,
                         std::function<bool (const juce::String&)> browserOpener)
{
    const auto trimmed = url.trim();
    if (! trimmed.startsWithIgnoreCase ("https://"))
        return false;

    const bool openedInOverlay = overlayOpener
                                     ? overlayOpener (trimmed.toRawUTF8())
                                     : y2k::steam::activateOverlayToWebPage (trimmed.toRawUTF8());
    if (openedInOverlay)
        return true;

    if (browserOpener)
        return browserOpener (trimmed);

    if (trimmed.startsWithIgnoreCase ("https://"))
        return juce::URL (trimmed).launchInDefaultBrowser();

    return false;
}

// ==========================================================
// SteamReviewBanner
// ==========================================================

SteamReviewBanner::SteamReviewBanner()
{
    // 非模态悬浮底条：透明底以绘制卡片右下 4px 硬偏移像素阴影（绝不裁切 workspace 工具栏与仪表）
    setOpaque (false);
    setLookAndFeel (&getPinkXPLookAndFeel());
    getProperties().set ("toy.optOut", true);
}

SteamReviewBanner::~SteamReviewBanner()
{
    setLookAndFeel (nullptr);
}

void SteamReviewBanner::refreshLanguageAndTheme()
{
    repaint();
}

juce::Rectangle<int> SteamReviewBanner::getCardBounds() const
{
    const auto b = getLocalBounds();
    if (b.getWidth() <= kShadowMargin * 2 || b.getHeight() <= kShadowMargin * 2)
        return b;
    return b.withTrimmedRight (kShadowMargin).withTrimmedBottom (kShadowMargin);
}

bool SteamReviewBanner::hitTest (int x, int y)
{
    return getCardBounds().contains (x, y);
}

int SteamReviewBanner::measureReviewBtnWidth() const
{
    const auto text = y2k::tr (kReviewBtnKey);
    const auto font = PinkXP::SymbolGlyphs::buttonFont (text, 8.5f, juce::Font::bold);
    return juce::jmax (PinkXP::ui (136), measureSingleLineWidth (text, font) + PinkXP::ui (22));
}

int SteamReviewBanner::measureDismissBtnWidth() const
{
    const auto text = y2k::tr (kDismissBtnKey);
    const auto font = PinkXP::SymbolGlyphs::buttonFont (text, 8.5f, juce::Font::bold);
    return juce::jmax (PinkXP::ui (102), measureSingleLineWidth (text, font) + PinkXP::ui (20));
}

bool SteamReviewBanner::usesStackedLayout (int cardWidth) const
{
    const int pad     = PinkXP::ui (12);
    const int iconW   = PinkXP::ui (24);
    const int btnGap  = PinkXP::ui (8);
    const int btnsW   = measureReviewBtnWidth() + btnGap + measureDismissBtnWidth();
    const auto msgFont = PinkXP::getFont (8.5f, juce::Font::plain);
    const int msgW    = measureSingleLineWidth (y2k::tr (kBannerMessageKey), msgFont);
    const int neededSingleRow = pad + iconW + PinkXP::ui (8) + msgW + PinkXP::ui (14) + btnsW + pad;
    return cardWidth < neededSingleRow;
}

int SteamReviewBanner::computeRequiredHeight (int availableCardWidth) const
{
    if (! usesStackedLayout (availableCardWidth))
        return PinkXP::ui (42);

    const int pad     = PinkXP::ui (12);
    const int iconW   = PinkXP::ui (24);
    const int textW   = juce::jmax (160, availableCardWidth - pad * 2 - iconW - PinkXP::ui (8));
    const auto tl     = buildWrappedTextLayout (y2k::tr (kBannerMessageKey),
                                                PinkXP::getFont (8.5f, juce::Font::plain),
                                                PinkXP::ink, textW);
    const int textH   = juce::jmax (PinkXP::ui (18), (int) std::ceil (tl.getHeight()) + PinkXP::ui (4));
    return PinkXP::ui (8) + textH + PinkXP::ui (6) + PinkXP::ui (26) + PinkXP::ui (8);
}

juce::Rectangle<int> SteamReviewBanner::getDismissButtonBounds() const
{
    const auto card = getCardBounds();
    const int pad  = PinkXP::ui (10);
    const int btnW = measureDismissBtnWidth();
    const int btnH = PinkXP::ui (24);

    if (! usesStackedLayout (card.getWidth()))
        return { card.getRight() - pad - btnW, card.getCentreY() - btnH / 2, btnW, btnH };

    return { card.getRight() - pad - btnW, card.getBottom() - PinkXP::ui (7) - btnH, btnW, btnH };
}

juce::Rectangle<int> SteamReviewBanner::getReviewButtonBounds() const
{
    const auto dismiss = getDismissButtonBounds();
    const int  btnGap  = PinkXP::ui (8);
    const int  btnW    = measureReviewBtnWidth();
    return { dismiss.getX() - btnGap - btnW, dismiss.getY(), btnW, dismiss.getHeight() };
}

juce::Rectangle<int> SteamReviewBanner::getMessageBounds() const
{
    const auto card = getCardBounds();
    const int pad   = PinkXP::ui (12);
    const int iconW = PinkXP::ui (24);
    const int leftX = card.getX() + pad + iconW + PinkXP::ui (8);

    if (! usesStackedLayout (card.getWidth()))
    {
        const auto reviewBtn = getReviewButtonBounds();
        const int rightEdge = juce::jmax (leftX + 40, reviewBtn.getX() - PinkXP::ui (10));
        return { leftX, card.getY() + PinkXP::ui (4), rightEdge - leftX, card.getHeight() - PinkXP::ui (8) };
    }

    const auto reviewBtn = getReviewButtonBounds();
    const int topY = card.getY() + PinkXP::ui (6);
    const int botY = juce::jmax (topY + PinkXP::ui (18), reviewBtn.getY() - PinkXP::ui (5));
    return { leftX, topY, juce::jmax (40, card.getRight() - pad - leftX), botY - topY };
}

void SteamReviewBanner::resized()
{
    repaint();
}

void SteamReviewBanner::paint (juce::Graphics& g)
{
    const auto card = getCardBounds();
    if (card.isEmpty())
        return;

    // 1) 硬偏移 4px 像素阴影 + 硬 2px 边框悬浮通知卡片（0px 直角，零渐变）
    PinkXP::drawHardShadow (g, card, kShadowMargin);
    PinkXP::drawRaised (g, card, PinkXP::pink100);
    g.setColour (PinkXP::sel);
    g.drawRect (card, 2);

    // 左侧 4px 强调竖条，一眼识别为克制的 Y2K 独立通知条
    g.setColour (PinkXP::sel);
    g.fillRect (card.getX() + 2, card.getY() + 2, 4, juce::jmax (0, card.getHeight() - 4));

    // 2) 左侧 22×22 像素爱心徽章盒
    const int pad   = PinkXP::ui (12);
    const int iconS = PinkXP::ui (22);
    const auto msgB = getMessageBounds();
    const juce::Rectangle<int> iconBox (card.getX() + pad,
                                        msgB.getCentreY() - iconS / 2,
                                        iconS, iconS);
    PinkXP::drawSunken (g, iconBox, PinkXP::pink50);
    drawPixelHeartIcon (g, iconBox.reduced (2));

    // 3) Valve 合规中英双语邀请文案
    const auto msgText = y2k::tr (kBannerMessageKey);
    const auto msgFont = PinkXP::getFont (8.5f, juce::Font::plain);
    g.setColour (PinkXP::ink);
    if (! usesStackedLayout (card.getWidth()))
    {
        PinkXP::SymbolGlyphs::drawText (g, msgText, msgB,
                                        juce::Justification::centredLeft, msgFont);
    }
    else
    {
        const auto tl = buildWrappedTextLayout (msgText, msgFont, PinkXP::ink, msgB.getWidth());
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (msgB);
        tl.draw (g, msgB.toFloat());
    }

    // 4) 主按钮：[Leave a Review on Steam / 去 Steam 写评价]
    {
        const auto rb = getReviewButtonBounds();
        const bool isPressed = (pressedBtn_ == 1);
        if (reviewHovered_ && ! isPressed)
            PinkXP::drawHardShadow (g, rb, 2);

        const auto fill = isPressed      ? PinkXP::sel
                        : reviewHovered_ ? PinkXP::sel
                                         : PinkXP::pink200;
        if (isPressed)
            PinkXP::drawPressed (g, rb, fill);
        else
            PinkXP::drawRaised (g, rb, fill);

        g.setColour (PinkXP::dark);
        g.drawRect (rb, 2);

        const auto label = y2k::tr (kReviewBtnKey);
        g.setColour ((reviewHovered_ || isPressed) ? PinkXP::selInk : PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (g, label, rb,
                                        juce::Justification::centred,
                                        PinkXP::SymbolGlyphs::buttonFont (label, 8.5f, juce::Font::bold));
    }

    // 5) 次按钮：[Don't Ask Again / 以后不再提示]
    {
        const auto db = getDismissButtonBounds();
        const bool isPressed = (pressedBtn_ == 2);
        const auto fill = isPressed       ? PinkXP::pink200
                        : dismissHovered_ ? PinkXP::pink200
                                          : PinkXP::btnFace;
        if (isPressed)
            PinkXP::drawPressed (g, db, fill);
        else
            PinkXP::drawRaised (g, db, fill);

        g.setColour (PinkXP::shdw);
        g.drawRect (db, 1);

        const auto label = y2k::tr (kDismissBtnKey);
        g.setColour (PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (g, label, db,
                                        juce::Justification::centred,
                                        PinkXP::SymbolGlyphs::buttonFont (label, 8.5f, juce::Font::bold));
    }
}

void SteamReviewBanner::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    const bool newRev = getReviewButtonBounds().contains (p);
    const bool newDis = getDismissButtonBounds().contains (p);
    if (newRev != reviewHovered_ || newDis != dismissHovered_)
    {
        reviewHovered_  = newRev;
        dismissHovered_ = newDis;
        repaint();
    }
}

void SteamReviewBanner::mouseExit (const juce::MouseEvent&)
{
    if (reviewHovered_ || dismissHovered_ || pressedBtn_ != 0)
    {
        reviewHovered_  = false;
        dismissHovered_ = false;
        pressedBtn_     = 0;
        repaint();
    }
}

void SteamReviewBanner::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;

    const auto p = e.getPosition();
    if (getReviewButtonBounds().contains (p))
    {
        pressedBtn_ = 1;
        repaint();
    }
    else if (getDismissButtonBounds().contains (p))
    {
        pressedBtn_ = 2;
        repaint();
    }
}

void SteamReviewBanner::mouseUp (const juce::MouseEvent& e)
{
    const int btn = pressedBtn_;
    pressedBtn_ = 0;
    repaint();

    const auto p = e.getPosition();
    if (btn == 1 && getReviewButtonBounds().contains (p))
    {
        if (auto cb = onReviewClicked)
            cb();
    }
    else if (btn == 2 && getDismissButtonBounds().contains (p))
    {
        if (auto cb = onDismissClicked)
            cb();
    }
}

juce::String SteamReviewBanner::getTooltip()
{
    if (reviewHovered_)
        return y2k::help::make ("Write a Steam Review", "Open the Steam store page to share your honest feedback on Y2K Meter.");
    if (dismissHovered_)
        return y2k::help::make ("Don't Show Again", "Dismiss this reminder permanently; it will never appear again.");
    return {};
}

} // namespace y2k::review
