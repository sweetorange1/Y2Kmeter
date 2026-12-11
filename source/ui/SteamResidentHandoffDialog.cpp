#include "source/ui/SteamResidentHandoffDialog.h"
#include "source/i18n/Localisation.h"

#include <cmath>

namespace y2k::ui
{

namespace
{
    constexpr const char* kTitleKey    = "Y2K METER // STEAM WORKSHOP";
    constexpr const char* kHeadlineKey = "Running in Silent Resident Mode";
    constexpr const char* kBodyKey     =
        "Y2K Meter started silently without launching Steam so it won't hijack your \"In-Game\" status or Family Sharing.\n\n"
        "To browse or publish Steam Workshop presets, relaunch via Steam.";
    constexpr const char* kRelaunchKey = "Relaunch via Steam";
    constexpr const char* kStayKey     = "Stay in Silent Mode";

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
        as.setJustification (juce::Justification::topLeft);
        juce::TextLayout tl;
        tl.createLayout (as, (float) juce::jmax (120, maxWidth));
        return tl;
    }

    // 12x12 1-bit 像素 Steam 联动齿轮图标（零 Emoji 缺字）
    void drawPixelSteamLinkIcon (juce::Graphics& g, juce::Rectangle<int> area)
    {
        static const char* const kIcon[12] = {
            "....####....",
            "..##AAAA##..",
            ".#AA####AA#.",
            ".#A#....#A#.",
            "#A#..HH..#A#",
            "#A#.HHHH.#A#",
            "#A#.HHHH.#A#",
            "#A#..HH..#A#",
            ".#A#....#A#.",
            ".#AA####AA#.",
            "..##AAAA##..",
            "....####...."
        };

        const int cell  = juce::jmax (1, juce::jmin (area.getWidth() / 12, area.getHeight() / 12));
        const int drawW = cell * 12;
        const int drawH = cell * 12;
        const int ox    = area.getX() + (area.getWidth()  - drawW) / 2;
        const int oy    = area.getY() + (area.getHeight() - drawH) / 2;

        for (int r = 0; r < 12; ++r)
        {
            for (int c = 0; c < 12; ++c)
            {
                const char ch = kIcon[r][c];
                if (ch == '.')
                    continue;
                g.setColour (ch == '#' ? PinkXP::dark
                           : ch == 'H' ? PinkXP::chartAnchor
                                       : PinkXP::sel);
                g.fillRect (ox + c * cell, oy + r * cell, cell, cell);
            }
        }
    }
} // namespace

SteamResidentHandoffContent::SteamResidentHandoffContent()
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setLookAndFeel (&getPinkXPLookAndFeel());
    getProperties().set ("toy.optOut", true);
}

SteamResidentHandoffContent::~SteamResidentHandoffContent()
{
    setLookAndFeel (nullptr);
}

void SteamResidentHandoffContent::refreshLanguageAndTheme()
{
    repaint();
}

juce::Point<int> SteamResidentHandoffContent::computeRequiredSize() const
{
    const int pad   = PinkXP::ui (16);
    const int tbH   = PinkXP::ui (28);
    const int iconW = PinkXP::ui (36);
    const int btnH  = PinkXP::ui (30);

    const auto relaunchTxt  = y2k::tr (kRelaunchKey);
    const auto stayTxt      = y2k::tr (kStayKey);
    const auto relaunchFont = PinkXP::SymbolGlyphs::buttonFont (relaunchTxt, 9.0f, juce::Font::bold);
    const auto stayFont     = PinkXP::SymbolGlyphs::buttonFont (stayTxt, 9.0f, juce::Font::bold);
    const int  relaunchW    = juce::jmax (PinkXP::ui (154), measureSingleLineWidth (relaunchTxt, relaunchFont) + PinkXP::ui (26));
    const int  stayW        = juce::jmax (PinkXP::ui (142), measureSingleLineWidth (stayTxt, stayFont) + PinkXP::ui (24));

    const int minW = juce::jmax (PinkXP::ui (468), pad * 2 + relaunchW + PinkXP::ui (14) + stayW);
    const int w    = juce::jmin (PinkXP::ui (540), minW);

    const int textW = w - pad * 2 - iconW - PinkXP::ui (12);
    const auto bodyTl = buildWrappedTextLayout (y2k::tr (kBodyKey),
                                                PinkXP::getFont (9.0f, juce::Font::plain),
                                                PinkXP::ink, textW);
    const int bodyH = PinkXP::ui (24) + PinkXP::ui (6) + (int) std::ceil (bodyTl.getHeight()) + PinkXP::ui (10);
    const int h     = juce::jmax (PinkXP::ui (224),
                                  tbH + 1 + pad + juce::jmax (PinkXP::ui (96), bodyH) + PinkXP::ui (14) + btnH + pad);
    return { w, h };
}

juce::Rectangle<int> SteamResidentHandoffContent::getTitleBarBounds() const
{
    return getLocalBounds().withHeight (PinkXP::ui (28));
}

juce::Rectangle<int> SteamResidentHandoffContent::getCloseButtonBounds() const
{
    const auto tb  = getTitleBarBounds();
    const int  sz  = PinkXP::ui (18);
    const int  pad = PinkXP::ui (5);
    return { tb.getRight() - pad - sz, tb.getCentreY() - sz / 2, sz, sz };
}

juce::Rectangle<int> SteamResidentHandoffContent::getButtonRowBounds() const
{
    const int pad  = PinkXP::ui (16);
    const int btnH = PinkXP::ui (30);
    return { pad, getHeight() - pad - btnH, getWidth() - pad * 2, btnH };
}

juce::Rectangle<int> SteamResidentHandoffContent::getBodyBounds() const
{
    const int pad = PinkXP::ui (16);
    const int top = getTitleBarBounds().getBottom() + 1 + pad;
    const int bot = getButtonRowBounds().getY() - PinkXP::ui (12);
    return { pad, top, getWidth() - pad * 2, juce::jmax (48, bot - top) };
}

juce::Rectangle<int> SteamResidentHandoffContent::getStayButtonBounds() const
{
    const auto row  = getButtonRowBounds();
    const auto txt  = y2k::tr (kStayKey);
    const auto font = PinkXP::SymbolGlyphs::buttonFont (txt, 9.0f, juce::Font::bold);
    const int  w    = juce::jmax (PinkXP::ui (140), measureSingleLineWidth (txt, font) + PinkXP::ui (24));
    return { row.getRight() - w, row.getY(), w, row.getHeight() };
}

juce::Rectangle<int> SteamResidentHandoffContent::getRelaunchButtonBounds() const
{
    const auto row  = getButtonRowBounds();
    const auto stay = getStayButtonBounds();
    const auto txt  = y2k::tr (kRelaunchKey);
    const auto font = PinkXP::SymbolGlyphs::buttonFont (txt, 9.0f, juce::Font::bold);
    const int  w    = juce::jmax (PinkXP::ui (154), measureSingleLineWidth (txt, font) + PinkXP::ui (26));
    const int  x    = juce::jmax (row.getX(), stay.getX() - PinkXP::ui (10) - w);
    return { x, row.getY(), juce::jmin (w, stay.getX() - PinkXP::ui (10) - x), row.getHeight() };
}

void SteamResidentHandoffContent::resized()
{
    repaint();
}

void SteamResidentHandoffContent::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds();
    PinkXP::drawRaised (g, b, PinkXP::face);
    g.setColour (PinkXP::dark);
    g.drawRect (b, 2);

    // 1) 顶部 PinkXP 标题栏
    const auto tb = PinkXP::drawPinkTitleBar (g, getTitleBarBounds(), y2k::tr (kTitleKey), 10.0f);
    g.setColour (PinkXP::titleBarDividerColour());
    g.fillRect (b.getX() + 2, tb.getBottom(), b.getWidth() - 4, 1);

    // 关闭按钮 ×
    {
        const auto cb = getCloseButtonBounds();
        PinkXP::drawRaised (g, cb, closeHovered_ ? PinkXP::pink200 : PinkXP::btnFace);
        PinkXP::SymbolGlyphs::drawIconGlyph (g, "x", cb, 11.0f, PinkXP::ink, -1, -1);
    }

    // 2) 主体区域：左侧像素图标 + 右侧标题与正文
    auto body = getBodyBounds();
    const int iconSz = PinkXP::ui (36);
    const juce::Rectangle<int> iconBox (body.getX(), body.getY() + PinkXP::ui (2), iconSz, iconSz);
    PinkXP::drawSunken (g, iconBox, PinkXP::pink50);
    drawPixelSteamLinkIcon (g, iconBox.reduced (4));

    auto textCol = body.withTrimmedLeft (iconSz + PinkXP::ui (12));
    auto headRow = textCol.removeFromTop (PinkXP::ui (24));
    g.setColour (PinkXP::ink);
    PinkXP::SymbolGlyphs::drawText (g, y2k::tr (kHeadlineKey), headRow,
                                    juce::Justification::centredLeft,
                                    PinkXP::getFont (11.0f, juce::Font::bold));

    textCol.removeFromTop (PinkXP::ui (4));
    const auto tl = buildWrappedTextLayout (y2k::tr (kBodyKey),
                                            PinkXP::getFont (9.0f, juce::Font::plain),
                                            PinkXP::ink.withAlpha (0.88f),
                                            textCol.getWidth());
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (textCol);
        tl.draw (g, textCol.toFloat());
    }

    // 分割线
    const auto btnRow = getButtonRowBounds();
    g.setColour (PinkXP::shdw);
    g.fillRect (btnRow.getX(), btnRow.getY() - PinkXP::ui (7), btnRow.getWidth(), 1);
    g.setColour (PinkXP::hl);
    g.fillRect (btnRow.getX(), btnRow.getY() - PinkXP::ui (6), btnRow.getWidth(), 1);

    // 3) 主按钮：[Relaunch via Steam / 通过 Steam 重启并连接]
    {
        const auto rb = getRelaunchButtonBounds();
        const bool pressed = (pressedBtn_ == 1);
        if (relaunchHovered_ && ! pressed)
            PinkXP::drawHardShadow (g, rb, 2);

        const auto fill = (pressed || relaunchHovered_) ? PinkXP::sel : PinkXP::pink200;
        if (pressed)
            PinkXP::drawPressed (g, rb, fill);
        else
            PinkXP::drawRaised (g, rb, fill);

        g.setColour (PinkXP::dark);
        g.drawRect (rb, 2);

        const auto lbl = y2k::tr (kRelaunchKey);
        g.setColour ((pressed || relaunchHovered_) ? PinkXP::selInk : PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (g, lbl, rb, juce::Justification::centred,
                                        PinkXP::SymbolGlyphs::buttonFont (lbl, 9.0f, juce::Font::bold));
    }

    // 4) 次按钮：[Stay in Silent Mode / 继续无感常驻]
    {
        const auto sb = getStayButtonBounds();
        const bool pressed = (pressedBtn_ == 2);
        const auto fill = (pressed || stayHovered_) ? PinkXP::pink200 : PinkXP::btnFace;
        if (pressed)
            PinkXP::drawPressed (g, sb, fill);
        else
            PinkXP::drawRaised (g, sb, fill);

        g.setColour (PinkXP::shdw);
        g.drawRect (sb, 1);

        const auto lbl = y2k::tr (kStayKey);
        g.setColour (PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (g, lbl, sb, juce::Justification::centred,
                                        PinkXP::SymbolGlyphs::buttonFont (lbl, 9.0f, juce::Font::bold));
    }
}

void SteamResidentHandoffContent::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    const bool r = getRelaunchButtonBounds().contains (p);
    const bool s = getStayButtonBounds().contains (p);
    const bool c = getCloseButtonBounds().contains (p);
    if (r != relaunchHovered_ || s != stayHovered_ || c != closeHovered_)
    {
        relaunchHovered_ = r;
        stayHovered_     = s;
        closeHovered_    = c;
        repaint();
    }
}

void SteamResidentHandoffContent::mouseExit (const juce::MouseEvent&)
{
    if (relaunchHovered_ || stayHovered_ || closeHovered_ || pressedBtn_ != 0)
    {
        relaunchHovered_ = false;
        stayHovered_     = false;
        closeHovered_    = false;
        pressedBtn_      = 0;
        repaint();
    }
}

void SteamResidentHandoffContent::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;

    const auto p = e.getPosition();
    if (getCloseButtonBounds().contains (p))
    {
        invokeStay();
        return;
    }
    if (getRelaunchButtonBounds().contains (p))
    {
        pressedBtn_ = 1;
        repaint();
        return;
    }
    if (getStayButtonBounds().contains (p))
    {
        pressedBtn_ = 2;
        repaint();
        return;
    }
    if (getTitleBarBounds().contains (p))
    {
        draggingTitleBar_ = true;
        if (onTitleDragStart)
            onTitleDragStart (e);
    }
}

void SteamResidentHandoffContent::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingTitleBar_ && onTitleDragMove)
        onTitleDragMove (e);
}

void SteamResidentHandoffContent::mouseUp (const juce::MouseEvent& e)
{
    draggingTitleBar_ = false;
    const int btn = pressedBtn_;
    pressedBtn_ = 0;
    repaint();

    const auto p = e.getPosition();
    if (btn == 1 && getRelaunchButtonBounds().contains (p))
        invokeRelaunch();
    else if (btn == 2 && getStayButtonBounds().contains (p))
        invokeStay();
}

bool SteamResidentHandoffContent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        invokeStay();
        return true;
    }
    if (key == juce::KeyPress::returnKey)
    {
        invokeRelaunch();
        return true;
    }
    return false;
}

void SteamResidentHandoffContent::invokeRelaunch()
{
    if (auto cb = onRelaunchViaSteam)
        cb();
}

void SteamResidentHandoffContent::invokeStay()
{
    if (auto cb = onStayResident)
        cb();
}

// ==========================================================
// SteamResidentHandoffDialog
// ==========================================================

SteamResidentHandoffDialog::SteamResidentHandoffDialog (juce::Rectangle<int> anchorScreenBounds,
                                                        std::function<void ()> onRelaunchViaSteam,
                                                        std::function<void ()> onStayResident)
    : juce::DocumentWindow (y2k::tr (kTitleKey), PinkXP::face, 0, false),
      onRelaunchViaSteam_ (std::move (onRelaunchViaSteam)),
      onStayResident_ (std::move (onStayResident))
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (false, false);
    setDropShadowEnabled (false);
    setOpaque (true);
    setAlwaysOnTop (true);

    content_ = new SteamResidentHandoffContent();
    content_->onTitleDragStart = [this] (const juce::MouseEvent& e)
    {
        dragger_.startDraggingComponent (this, e.getEventRelativeTo (this));
    };
    content_->onTitleDragMove = [this] (const juce::MouseEvent& e)
    {
        dragger_.dragComponent (this, e.getEventRelativeTo (this), nullptr);
    };
    content_->onRelaunchViaSteam = [this]()
    {
        if (finished_)
            return;
        finished_ = true;
        auto cb = std::move (onRelaunchViaSteam_);
        onStayResident_ = nullptr;
        if (cb)
            cb();
    };
    content_->onStayResident = [this]()
    {
        if (finished_)
            return;
        finished_ = true;
        auto cb = std::move (onStayResident_);
        onRelaunchViaSteam_ = nullptr;
        if (cb)
            cb();
    };

    setContentOwned (content_, true);
    recenterInAnchorDisplay (anchorScreenBounds);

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

SteamResidentHandoffDialog::~SteamResidentHandoffDialog()
{
    setLookAndFeel (nullptr);
}

void SteamResidentHandoffDialog::recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds)
{
    if (content_ == nullptr)
        return;

    auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = ! anchorScreenBounds.isEmpty()
                           ? displays.getDisplayForRect (anchorScreenBounds)
                           : displays.getPrimaryDisplay();
    const auto area = (disp != nullptr && ! disp->userArea.isEmpty())
                          ? disp->userArea
                          : juce::Rectangle<int> (0, 0, 1280, 720);

    const auto req = content_->computeRequiredSize();
    const int w = juce::jmin (req.x, juce::jmax (380, area.getWidth()  - 32));
    const int h = juce::jmin (req.y, juce::jmax (200, area.getHeight() - 32));
    setSize (w, h);
    setBounds (area.getCentreX() - w / 2, area.getCentreY() - h / 2, w, h);
}

void SteamResidentHandoffDialog::refreshLanguageAndTheme()
{
    setName (y2k::tr (kTitleKey));
    setBackgroundColour (PinkXP::face);
    if (content_ != nullptr)
    {
        const auto curCentre = getBounds().getCentre();
        const auto req       = content_->computeRequiredSize();
        setBounds (curCentre.x - req.x / 2, curCentre.y - req.y / 2, req.x, req.y);
        content_->refreshLanguageAndTheme();
    }
    repaint();
}

void SteamResidentHandoffDialog::closeButtonPressed()
{
    if (finished_)
        return;
    finished_ = true;
    auto cb = std::move (onStayResident_);
    onRelaunchViaSteam_ = nullptr;
    if (cb)
        cb();
}

} // namespace y2k::ui
