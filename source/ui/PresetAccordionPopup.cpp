#include "source/ui/PresetAccordionPopup.h"

#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPAlertDialog.h"
#include "source/ui/PinkXPStyle.h"

namespace y2k::ui
{

namespace
{
    constexpr int kBorderPx        = 2;
    constexpr int kPadPx           = 6;
    constexpr int kUtilRowH        = 30;
    constexpr int kSearchRowH      = 28;
    constexpr int kSearchGapPx     = 4;
    constexpr int kGroupRowH       = 32;
    constexpr int kPresetRowH      = 28;
    constexpr int kSepBandH        = 10;
    constexpr int kMinPopupW       = 310;
    constexpr int kMaxPopupW       = 430;
    constexpr int kMaxPopupH       = 680;

    // Crisp 14x14 pixel-snapped hard-edge Y2K icon drawer (pure integer geometry, 0px corners, zero gradients/tofu)
    void drawY2KPixelIcon (juce::Graphics& g,
                           juce::Rectangle<int> slot,
                           PresetAccordionIcon icon,
                           juce::Colour fg,
                           juce::Colour accent,
                           bool isHot)
    {
        if (icon == PresetAccordionIcon::none)
            return;

        const int s  = juce::jmax (12, PinkXP::ui (14));
        const int ox = slot.getCentreX() - s / 2;
        const int oy = slot.getCentreY() - s / 2;
        const auto px = [ox, oy, s] (int x, int y, int w, int h) -> juce::Rectangle<int>
        {
            const int x0 = ox + (x * s) / 14;
            const int y0 = oy + (y * s) / 14;
            const int x1 = ox + ((x + w) * s) / 14;
            const int y1 = oy + ((y + h) * s) / 14;
            return { x0, y0, juce::jmax (1, x1 - x0), juce::jmax (1, y1 - y0) };
        };
        const auto fill = [&] (int x, int y, int w, int h, juce::Colour col)
        {
            g.setColour (col);
            g.fillRect (px (x, y, w, h));
        };
        const juce::Colour hi = isHot ? fg : accent;

        switch (icon)
        {
            case PresetAccordionIcon::restorePrevious:
                // Crisp 14x14 pixel undo / restore curved arrow
                fill (2, 4, 4, 2, hi);       // arrow tip center
                fill (4, 2, 2, 2, hi);       // arrow upper wing
                fill (4, 6, 2, 2, hi);       // arrow lower wing
                fill (6, 4, 5, 2, fg);       // top horizontal shaft
                fill (10, 5, 2, 5, fg);      // right vertical turn
                fill (4, 10, 7, 2, fg);      // bottom return bar
                break;

            case PresetAccordionIcon::shareCard:
                // Retro pixel camera / snapshot card
                fill (4, 1, 5, 2, fg);       // top viewfinder bump
                fill (1, 3, 12, 9, fg);      // outer body
                fill (2, 4, 10, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 5, 4, 5, fg);       // lens frame
                fill (6, 6, 2, 3, hi);       // lens core
                fill (10, 5, 1, 1, hi);      // flash dot
                break;

            case PresetAccordionIcon::exportVideo:
                // Film clapperboard + play pixel
                fill (1, 2, 12, 3, fg);      // clapper top bar
                fill (3, 2, 2, 2, hi);       // stripe 1
                fill (7, 2, 2, 2, hi);       // stripe 2
                fill (11, 2, 1, 2, hi);      // stripe 3
                fill (1, 5, 12, 8, fg);      // frame body
                fill (2, 6, 10, 6, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 7, 1, 4, hi);       // pixel play triangle
                fill (6, 7, 1, 4, hi);
                fill (7, 8, 2, 2, hi);
                fill (9, 9, 1, 1, hi);
                break;

            case PresetAccordionIcon::quickWizard:
                // Y2K 4-point pixel sparkle star + twin twinkle
                fill (6, 1, 2, 12, hi);      // vertical beam
                fill (1, 6, 12, 2, hi);      // horizontal beam
                fill (4, 4, 6, 6, fg);       // inner diamond core
                fill (6, 6, 2, 2, hi);       // center glint
                fill (11, 2, 2, 2, fg);      // corner twinkle
                fill (1, 11, 2, 2, fg);
                break;

            case PresetAccordionIcon::obsGuide:
                // Retro CRT broadcast signal monitor with V-antennas
                fill (3, 1, 2, 2, hi);       // left antenna tip
                fill (5, 2, 1, 2, fg);
                fill (9, 1, 2, 2, hi);       // right antenna tip
                fill (8, 2, 1, 2, fg);
                fill (1, 4, 12, 8, fg);      // CRT body
                fill (2, 5, 8, 6, isHot ? PinkXP::dark : PinkXP::content);
                fill (4, 7, 4, 2, hi);       // broadcast wave
                fill (11, 6, 1, 1, hi);      // dial 1
                fill (11, 9, 1, 1, hi);      // dial 2
                fill (3, 12, 8, 1, fg);      // base
                break;

            case PresetAccordionIcon::saveLocal:
                // Classic 3.5" floppy disk
                fill (1, 1, 11, 12, fg);     // outer shell
                fill (12, 2, 1, 11, fg);     // bevel corner
                fill (4, 1, 6, 4, hi);       // top metal shutter
                fill (8, 2, 1, 2, fg);       // shutter slot
                fill (3, 7, 8, 5, isHot ? PinkXP::dark : PinkXP::content);
                fill (4, 9, 6, 1, fg);       // label line 1
                fill (4, 11, 4, 1, hi);      // label line 2
                break;

            case PresetAccordionIcon::loadLocal:
                // Open pixel folder
                fill (1, 2, 5, 2, hi);       // folder tab
                fill (1, 4, 11, 8, fg);      // back folder
                fill (2, 5, 9, 2, isHot ? PinkXP::dark : PinkXP::content);
                fill (2, 6, 11, 6, fg);      // front open flap
                fill (3, 7, 9, 4, hi);       // inner highlight flap
                break;

            case PresetAccordionIcon::workshopShare:
                // Upload crate arrow
                fill (6, 1, 2, 8, hi);       // arrow shaft
                fill (4, 3, 6, 2, hi);       // arrow head mid
                fill (5, 2, 4, 1, hi);       // arrow head tip
                fill (1, 8, 2, 5, fg);       // crate left wall
                fill (11, 8, 2, 5, fg);      // crate right wall
                fill (1, 11, 12, 2, fg);     // crate base
                break;

            case PresetAccordionIcon::workshopDownload:
                // Download crate arrow
                fill (6, 1, 2, 7, hi);       // arrow shaft
                fill (4, 5, 6, 2, hi);       // arrow head mid
                fill (5, 7, 4, 1, hi);       // arrow head tip
                fill (1, 8, 2, 5, fg);       // crate left wall
                fill (11, 8, 2, 5, fg);      // crate right wall
                fill (1, 11, 12, 2, fg);     // crate base
                break;

            case PresetAccordionIcon::copyCode:
                // Crisp dual-sheet pixel copy / short-code badge
                fill (1, 1, 8, 9, fg);       // back sheet
                fill (2, 2, 6, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 4, 8, 9, fg);       // front sheet
                fill (6, 5, 6, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (7, 6, 4, 1, hi);       // code bar 1
                fill (7, 8, 4, 1, hi);       // code bar 2
                fill (7, 10, 3, 1, fg);      // code bar 3
                break;

            case PresetAccordionIcon::pasteCode:
                // Pixel clipboard with bright import arrow
                fill (4, 1, 6, 2, hi);       // clipboard clip
                fill (2, 2, 10, 11, fg);     // board frame
                fill (3, 4, 8, 8, isHot ? PinkXP::dark : PinkXP::content);
                fill (6, 5, 2, 5, hi);       // arrow shaft
                fill (4, 8, 6, 2, hi);       // arrow head
                fill (5, 10, 4, 1, hi);
                break;

            case PresetAccordionIcon::grpEveryday:
                // CRT desktop monitor + stand
                fill (1, 1, 12, 9, fg);      // monitor bezel
                fill (2, 2, 10, 7, isHot ? PinkXP::dark : PinkXP::content);
                fill (3, 4, 4, 3, hi);       // mini meter tile 1
                fill (8, 3, 3, 5, fg);       // mini meter tile 2
                fill (5, 10, 4, 2, fg);      // neck
                fill (3, 12, 8, 1, fg);      // base
                break;

            case PresetAccordionIcon::grpMixing:
                // 3-fader pixel mixer
                fill (2, 1, 2, 12, fg);      // track 1
                fill (6, 1, 2, 12, fg);      // track 2
                fill (10, 1, 2, 12, fg);     // track 3
                fill (1, 3, 4, 3, hi);       // fader cap 1
                fill (5, 8, 4, 3, hi);       // fader cap 2
                fill (9, 5, 4, 3, hi);       // fader cap 3
                break;

            case PresetAccordionIcon::grpVertical:
                // 9:16 vertical phone frame
                fill (3, 0, 8, 14, fg);      // phone body
                fill (4, 2, 6, 9, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 4, 4, 4, hi);       // 9:16 stage visual
                fill (6, 12, 2, 1, hi);      // home bar
                break;

            case PresetAccordionIcon::grpVisuals:
                // Pixel stage eye / cyber prism
                fill (3, 2, 8, 2, fg);       // top lid
                fill (1, 4, 2, 6, fg);       // left corner
                fill (11, 4, 2, 6, fg);      // right corner
                fill (3, 10, 8, 2, fg);      // bottom lid
                fill (3, 4, 8, 6, isHot ? PinkXP::dark : PinkXP::content);
                fill (5, 5, 4, 4, hi);       // glowing pupil
                fill (6, 6, 2, 2, fg);       // center iris
                break;

            case PresetAccordionIcon::grpFullscreen:
                // 4-corner fullscreen brackets + center dot
                fill (1, 1, 4, 2, fg);  fill (1, 1, 2, 4, fg);    // TL
                fill (9, 1, 4, 2, fg);  fill (11, 1, 2, 4, fg);   // TR
                fill (1, 11, 4, 2, fg); fill (1, 9, 2, 4, fg);    // BL
                fill (9, 11, 4, 2, fg); fill (11, 9, 2, 4, fg);   // BR
                fill (5, 5, 4, 4, hi);                             // center stage
                break;

            case PresetAccordionIcon::grpStick:
                // Edge dock bar
                fill (1, 1, 12, 12, fg);
                fill (2, 2, 10, 10, isHot ? PinkXP::dark : PinkXP::content);
                fill (2, 2, 10, 4, hi);      // docked top strip
                fill (3, 3, 3, 2, fg);       // strip meter block
                fill (7, 3, 4, 2, fg);
                break;

            case PresetAccordionIcon::none:
                break;
        }
    }

    void drawSearchLensIcon (juce::Graphics& g, juce::Rectangle<int> slot, juce::Colour col)
    {
        const int s  = juce::jmax (10, PinkXP::ui (12));
        const int ox = slot.getCentreX() - s / 2;
        const int oy = slot.getCentreY() - s / 2;
        auto px = [ox, oy, s] (int x, int y, int w, int h) -> juce::Rectangle<int>
        {
            const int x0 = ox + (x * s) / 12;
            const int y0 = oy + (y * s) / 12;
            const int x1 = ox + ((x + w) * s) / 12;
            const int y1 = oy + ((y + h) * s) / 12;
            return { x0, y0, juce::jmax (1, x1 - x0), juce::jmax (1, y1 - y0) };
        };
        g.setColour (col);
        g.fillRect (px (2, 1, 5, 1));
        g.fillRect (px (2, 7, 5, 1));
        g.fillRect (px (1, 2, 1, 5));
        g.fillRect (px (7, 2, 1, 5));
        g.fillRect (px (7, 7, 2, 2));
        g.fillRect (px (9, 9, 2, 2));
    }
}

// ==========================================================
// Embedded CJK-safe search input forwarding Up/Down/Enter/Esc to PresetAccordionPopup
// ==========================================================
class PresetAccordionPopup::SearchInputEditor final : public PinkXP::SafeTextEditor
{
public:
    explicit SearchInputEditor (PresetAccordionPopup& owner)
        : owner_ (owner)
    {
        setMultiLine (false);
        setReturnKeyStartsNewLine (false);
        setScrollbarsShown (false);
        setPopupMenuEnabled (false);
        setInputRestrictions (64);
        getProperties().set ("toy.optOut", true);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey
            || key == juce::KeyPress::upKey
            || key == juce::KeyPress::downKey
            || key == juce::KeyPress::returnKey)
        {
            return owner_.keyPressed (key);
        }
        return PinkXP::SafeTextEditor::keyPressed (key);
    }

    void focusLost (FocusChangeType cause) override
    {
        PinkXP::SafeTextEditor::focusLost (cause);
        owner_.focusLost (cause);
    }

private:
    PresetAccordionPopup& owner_;
};

// ==========================================================
// Non-activating click-through wireframe preview card beside hovered preset row
// ==========================================================
class PresetAccordionPopup::WireframePreviewWindow final : public juce::Component
{
public:
    WireframePreviewWindow()
    {
        setOpaque (true);
        setInterceptsMouseClicks (false, false);
        setWantsKeyboardFocus (false);
        getProperties().set ("toy.optOut", true);
    }

    ~WireframePreviewWindow() override
    {
        if (isOnDesktop())
            removeFromDesktop();
    }

    void showForItem (const PresetAccordionItem& item,
                      juce::Rectangle<int> popupScreenRc,
                      juce::Rectangle<int> rowScreenRc,
                      juce::Rectangle<int> displayArea)
    {
        item_ = item;

        const int cardW = PinkXP::ui (236);
        const int cardH = PinkXP::ui (182);

        int x = popupScreenRc.getRight() + PinkXP::ui (6);
        if (! displayArea.isEmpty() && x + cardW > displayArea.getRight() - 4)
            x = popupScreenRc.getX() - cardW - PinkXP::ui (6);

        int y = rowScreenRc.getY() - PinkXP::ui (12);
        if (! displayArea.isEmpty())
        {
            x = juce::jlimit (displayArea.getX() + 4,
                              juce::jmax (displayArea.getX() + 4, displayArea.getRight() - cardW - 4),
                              x);
            y = juce::jlimit (displayArea.getY() + 4,
                              juce::jmax (displayArea.getY() + 4, displayArea.getBottom() - cardH - 4),
                              y);
        }

        setAlwaysOnTop (true);
        setBounds (x, y, cardW, cardH);

        if (! isOnDesktop())
        {
            const int flags = juce::ComponentPeer::windowIsTemporary
                            | juce::ComponentPeer::windowIgnoresMouseClicks
                            | juce::ComponentPeer::windowHasDropShadow;
            addToDesktop (flags);
           #if JUCE_WINDOWS
            // L0-01C: Force JUCE software renderer on Windows transient popup peers
            if (auto* peer = getPeer())
                if (peer->getAvailableRenderingEngines().size() > 1)
                    peer->setCurrentRenderingEngine (0);
           #endif
        }

        if (! isVisible())
            setVisible (true);
        toFront (false);
        repaint();
    }

    void hideCard()
    {
        if (isVisible())
            setVisible (false);
        if (isOnDesktop())
            removeFromDesktop();
    }

    juce::Image renderToSoftwareImage (const PresetAccordionItem& item)
    {
        item_ = item;
        const int cardW = PinkXP::ui (228);
        const int cardH = PinkXP::ui (168);
        setBounds (0, 0, cardW, cardH);
        juce::Image img (juce::Image::ARGB, cardW, cardH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (img);
            paintEntireComponent (g, true);
        }
        return img;
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds();
        if (b.isEmpty())
            return;

        PinkXP::drawRaised (g, b, PinkXP::face);
        g.setColour (PinkXP::dark);
        g.drawRect (b, 2);

        auto area = b.reduced (PinkXP::ui (8), PinkXP::ui (6));

        // 1) Top header: preset title + form-factor tag
        auto hdr = area.removeFromTop (PinkXP::ui (18));
        if (item_.formFactorTag.isNotEmpty())
        {
            const auto tagFont = PinkXP::getNoteFont (9.5f, juce::Font::bold);
            const int tagW = juce::GlyphArrangement::getStringWidthInt (tagFont, item_.formFactorTag) + PinkXP::ui (10);
            auto tagRc = hdr.removeFromRight (tagW).reduced (0, 1);
            g.setColour (PinkXP::sel);
            g.fillRect (tagRc);
            g.setColour (PinkXP::dark);
            g.drawRect (tagRc, 1);
            g.setColour (PinkXP::selInk);
            g.setFont (tagFont);
            g.drawText (item_.formFactorTag, tagRc, juce::Justification::centred, false);
            hdr.removeFromRight (PinkXP::ui (4));
        }

        g.setColour (PinkXP::readableInkOn (PinkXP::face));
        PinkXP::SymbolGlyphs::drawText (g, item_.label, hdr,
                                        juce::Justification::centredLeft,
                                        PinkXP::getNoteFont (11.5f, juce::Font::bold));

        area.removeFromTop (PinkXP::ui (4));

        // 2) Bottom 2-line module summary
        auto summaryRc = area.removeFromBottom (PinkXP::ui (30));
        area.removeFromBottom (PinkXP::ui (4));

        // 3) Wireframe stage well (proportional aspect fit inside sunken well)
        PinkXP::drawSunken (g, area, PinkXP::content);
        const auto stageOuter = area.reduced (PinkXP::ui (6));
        if (! stageOuter.isEmpty())
        {
            const float ar = juce::jlimit (0.32f, 5.60f, item_.previewAspect);
            int stageW = stageOuter.getWidth();
            int stageH = juce::roundToInt ((float) stageW / ar);
            if (stageH > stageOuter.getHeight())
            {
                stageH = stageOuter.getHeight();
                stageW = juce::roundToInt ((float) stageH * ar);
            }
            stageW = juce::jmax (PinkXP::ui (28), stageW);
            stageH = juce::jmax (PinkXP::ui (22), stageH);

            const juce::Rectangle<int> stage (stageOuter.getCentreX() - stageW / 2,
                                              stageOuter.getCentreY() - stageH / 2,
                                              stageW, stageH);

            g.setColour (PinkXP::face);
            g.fillRect (stage);
            g.setColour (PinkXP::dark);
            g.drawRect (stage, 1);

            const auto innerStage = stage.reduced (1);
            const auto tagFont = PinkXP::getNoteFont (8.5f, juce::Font::bold);
            g.setFont (tagFont);

            for (const auto& t : item_.wireframeTiles)
            {
                const int x0 = innerStage.getX() + juce::roundToInt (t.x0 * (float) innerStage.getWidth());
                const int y0 = innerStage.getY() + juce::roundToInt (t.y0 * (float) innerStage.getHeight());
                const int x1 = innerStage.getX() + juce::roundToInt (t.x1 * (float) innerStage.getWidth());
                const int y1 = innerStage.getY() + juce::roundToInt (t.y1 * (float) innerStage.getHeight());
                juce::Rectangle<int> tr (x0, y0, juce::jmax (3, x1 - x0), juce::jmax (3, y1 - y0));
                tr = tr.getIntersection (innerStage);
                if (tr.isEmpty())
                    continue;

                const auto tileBg = t.isPrimary
                                        ? PinkXP::sel.withAlpha (0.28f).overlaidWith (PinkXP::btnFace.withAlpha (0.72f))
                                        : PinkXP::btnFace;
                g.setColour (tileBg);
                g.fillRect (tr);

                // Top 2px mini module title strip
                if (tr.getHeight() >= 8)
                {
                    g.setColour (t.isPrimary ? PinkXP::sel : PinkXP::sel.withAlpha (0.62f));
                    g.fillRect (tr.getX(), tr.getY(), tr.getWidth(), 2);
                }

                g.setColour (PinkXP::dark);
                g.drawRect (tr, 1);

                if (t.shortTag.isNotEmpty() && tr.getWidth() >= 22 && tr.getHeight() >= 12)
                {
                    g.setColour (PinkXP::readableInkOn (tileBg).withAlpha (0.90f));
                    g.drawFittedText (t.shortTag, tr.reduced (2, 1), juce::Justification::centred, 1, 0.75f);
                }
            }
        }

        // 4) Module summary text
        if (item_.moduleSummary.isNotEmpty())
        {
            g.setColour (PinkXP::readableInkOn (PinkXP::face).withAlpha (0.86f));
            g.setFont (PinkXP::getNoteFont (9.8f, juce::Font::plain));
            g.drawFittedText (item_.moduleSummary, summaryRc, juce::Justification::topLeft, 2, 0.90f);
        }
    }

private:
    PresetAccordionItem item_;
};

// ==========================================================
// Scrollable preset group & item list hosted inside listViewport_ below sticky header
// ==========================================================
class PresetAccordionPopup::PresetListContent final : public juce::Component
{
public:
    explicit PresetListContent (PresetAccordionPopup& owner) noexcept
        : owner_ (owner)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
        getProperties().set ("toy.optOut", true);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (PinkXP::face);
        owner_.paintListRows (g, g.getClipBounds());
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        owner_.handlePointerMove (owner_.getLocalPoint (this, e.getPosition()));
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        owner_.handlePointerExit();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        owner_.handlePointerUp (owner_.getLocalPoint (this, e.getPosition()));
    }

private:
    PresetAccordionPopup& owner_;
};

PresetAccordionPopup::PresetAccordionPopup (PresetAccordionState initialState,
                                            std::function<void (int actionId)> onActionSelected,
                                            std::function<void()> onDismissed)
    : state_ (std::move (initialState)),
      onActionSelected_ (std::move (onActionSelected)),
      onDismissed_ (std::move (onDismissed))
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);
    setLookAndFeel (&getPinkXPLookAndFeel());
    getProperties().set ("toy.optOut", true);

    listContent_  = std::make_unique<PresetListContent> (*this);
    listViewport_ = std::make_unique<juce::Viewport> ("presetAccordionViewport");
    listViewport_->setLookAndFeel (&getPinkXPLookAndFeel());
    listViewport_->getVerticalScrollBar().setLookAndFeel (&getPinkXPLookAndFeel());
    listViewport_->setViewedComponent (listContent_.get(), false);
    listViewport_->setScrollBarsShown (true, false, true, false);
    listViewport_->setScrollBarThickness (PinkXP::ui (10));
    listViewport_->setWantsKeyboardFocus (false);
    listViewport_->getProperties().set ("toy.optOut", true);
    addAndMakeVisible (*listViewport_);

    if (! state_.groups.empty())
    {
        searchEditor_ = std::make_unique<SearchInputEditor> (*this);
        PinkXP::styleSafeTextEditor (*searchEditor_,
                                     PinkXP::getNoteFont (11.5f, juce::Font::plain),
                                     PinkXP::ink,
                                     juce::Colours::transparentBlack,
                                     PinkXP::sel,
                                     PinkXP::selInk);
        searchEditor_->setBorder (juce::BorderSize<int> (1, 2, 1, 2));
        searchEditor_->setTextToShowWhenEmpty (y2k::tr ("Search presets or modules..."),
                                               PinkXP::ink.withAlpha (0.45f));
        searchEditor_->onTextChange = [this]()
        {
            if (searchEditor_ != nullptr)
                setSearchQueryText (searchEditor_->getText());
        };
        addAndMakeVisible (*searchEditor_);
    }

    rebuildRowLayouts();
}

PresetAccordionPopup::~PresetAccordionPopup()
{
    hideHoverWireframePreview();
    previewWindow_.reset();
    if (globalListenerAdded_)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClickListener_);
        globalListenerAdded_ = false;
    }
    if (desktopPopup_)
        removeFromDesktop();
    if (listViewport_ != nullptr)
    {
        listViewport_->getVerticalScrollBar().setLookAndFeel (nullptr);
        listViewport_->setLookAndFeel (nullptr);
    }
    setLookAndFeel (nullptr);
}

juce::Point<int> PresetAccordionPopup::computeIdealSize() const noexcept
{
    const auto utilFont   = PinkXP::getNoteFont (11.8f, juce::Font::bold);
    const auto groupFont  = PinkXP::getNoteFont (12.5f, juce::Font::bold);
    const auto subFont    = PinkXP::getNoteFont (12.0f, juce::Font::plain);

    int maxTextW = PinkXP::ui (250);
    for (const auto& u : state_.utilityItems)
    {
        const int w = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (u.label, utilFont)) + PinkXP::ui (52);
        maxTextW = juce::jmax (maxTextW, w);
    }
    for (const auto& g : state_.groups)
    {
        const juce::String hdr = g.title + " (" + juce::String ((int) g.items.size()) + ")";
        const int gw = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (hdr, groupFont)) + PinkXP::ui (84);
        maxTextW = juce::jmax (maxTextW, gw);
        for (const auto& it : g.items)
        {
            const int iw = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (it.label, subFont)) + PinkXP::ui (68);
            maxTextW = juce::jmax (maxTextW, iw);
        }
    }

    const int w = juce::jlimit (PinkXP::ui (kMinPopupW), PinkXP::ui (kMaxPopupW), maxTextW + kBorderPx * 2 + kPadPx * 2);
    const int innerW = juce::jmax (40, w - (kBorderPx + kPadPx) * 2);
    const int colGap = PinkXP::ui (4);
    const int colW   = (innerW - colGap) / 2;
    const int utilH  = PinkXP::ui (state_.utilityItems.size() >= 4 ? 26 : kUtilRowH);
    const int utilGap = PinkXP::ui (2);

    auto utilNeedW = [&] (const PresetAccordionItem& u) -> int
    {
        return (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (u.label, utilFont)) + PinkXP::ui (34);
    };

    int totalH = kBorderPx * 2 + kPadPx * 2;
    for (int ui = 0; ui < (int) state_.utilityItems.size();)
    {
        const auto& u0 = state_.utilityItems[(size_t) ui];
        const bool canPair = state_.utilityItems.size() >= 4
                          && u0.icon != PresetAccordionIcon::restorePrevious
                          && u0.icon != PresetAccordionIcon::exportVideo
                          && (ui + 1) < (int) state_.utilityItems.size()
                          && state_.utilityItems[(size_t) (ui + 1)].icon != PresetAccordionIcon::restorePrevious
                          && state_.utilityItems[(size_t) (ui + 1)].icon != PresetAccordionIcon::exportVideo
                          && utilNeedW (u0) <= colW
                          && utilNeedW (state_.utilityItems[(size_t) (ui + 1)]) <= colW;
        totalH += utilH + utilGap;
        ui += canPair ? 2 : 1;
    }
    if (! state_.utilityItems.empty())
        totalH -= utilGap;

    const bool hasSearch = ! state_.groups.empty();
    if (! state_.utilityItems.empty() && hasSearch)
        totalH += PinkXP::ui (kSepBandH);
    if (hasSearch)
        totalH += PinkXP::ui (kSearchRowH) + PinkXP::ui (kSearchGapPx);

    const auto rows = state_.buildVisibleRows();
    for (const auto& r : rows)
    {
        if (r.kind == PresetAccordionVisibleRow::Kind::utilityItem)
            continue;
        totalH += PinkXP::ui (r.kind == PresetAccordionVisibleRow::Kind::groupHeader ? kGroupRowH : kPresetRowH);
    }

    const int maxH = ! displayAreaRc_.isEmpty()
                         ? juce::jmin (PinkXP::ui (kMaxPopupH), juce::jmax (PinkXP::ui (220), displayAreaRc_.getHeight() - 32))
                         : PinkXP::ui (kMaxPopupH);
    return { w, juce::jmin (totalH, maxH) };
}

void PresetAccordionPopup::showAtScreenAnchor (juce::Rectangle<int> anchorScreenRect,
                                               juce::Component* referenceComponent)
{
    anchorScreenRc_ = anchorScreenRect;

    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = displays.getDisplayForRect (anchorScreenRect);
    if (disp == nullptr && referenceComponent != nullptr)
        disp = displays.getDisplayForRect (referenceComponent->getScreenBounds());
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();

    displayAreaRc_ = (disp != nullptr) ? disp->userArea : juce::Rectangle<int> (0, 0, 1280, 720);

    desktopPopup_ = true;
    dismissed_    = false;

    setAlwaysOnTop (true);
    updatePopupDesktopBounds();

    const int flags = juce::ComponentPeer::windowIsTemporary
                    | juce::ComponentPeer::windowHasDropShadow;
    addToDesktop (flags);

   #if JUCE_WINDOWS
    // L0-01C: Force JUCE software renderer on Windows transient popup peers (avoid D2D teardown crashes)
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif

    juce::Desktop::getInstance().addGlobalMouseListener (&outsideClickListener_);
    globalListenerAdded_ = true;
    setVisible (true);
    toFront (true);
    grabKeyboardFocus();
    repaint();
}

void PresetAccordionPopup::updatePopupDesktopBounds()
{
    const auto sz = computeIdealSize();
    if (! desktopPopup_)
    {
        setSize (sz.x, sz.y);
        rebuildRowLayouts();
        return;
    }

    int x = anchorScreenRc_.getX();
    int y = anchorScreenRc_.getBottom() + 2;

    if (! displayAreaRc_.isEmpty())
    {
        // Flip above anchor button if opening downward would clip the taskbar / bottom edge
        if (y + sz.y > displayAreaRc_.getBottom() - 4
            && anchorScreenRc_.getY() - sz.y - 2 >= displayAreaRc_.getY() + 4)
        {
            y = anchorScreenRc_.getY() - sz.y - 2;
        }
        x = juce::jlimit (displayAreaRc_.getX() + 4,
                          juce::jmax (displayAreaRc_.getX() + 4, displayAreaRc_.getRight() - sz.x - 4),
                          x);
        y = juce::jlimit (displayAreaRc_.getY() + 4,
                          juce::jmax (displayAreaRc_.getY() + 4, displayAreaRc_.getBottom() - sz.y - 4),
                          y);
    }

    // Guard: resizing/moving the temporary desktop peer on group toggle must never be mistaken
    // for a focus loss / outside interaction that dismisses the popup.
    const bool wasUpdating = updatingBounds_;
    updatingBounds_ = true;
    setBounds (x, y, sz.x, sz.y);
    rebuildRowLayouts();
    updatingBounds_ = wasUpdating;
}

void PresetAccordionPopup::dismiss()
{
    if (dismissed_)
        return;
    dismissed_ = true;

    hideHoverWireframePreview();

    if (globalListenerAdded_)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClickListener_);
        globalListenerAdded_ = false;
    }

    if (desktopPopup_)
    {
        setVisible (false);
        removeFromDesktop();
        desktopPopup_ = false;
    }

    auto cb = std::move (onDismissed_);
    onDismissed_ = nullptr;
    if (cb)
        cb();
}

void PresetAccordionPopup::setSearchQueryText (const juce::String& query)
{
    const auto prev = state_.searchQuery;
    state_.setSearchQuery (query);
    if (searchEditor_ != nullptr && searchEditor_->getText() != query)
        searchEditor_->setText (query, juce::dontSendNotification);

    if (prev == state_.searchQuery)
        return;

    if (listViewport_ != nullptr)
        listViewport_->setViewPosition (0, 0);
    hoveredRow_           = state_.focusedRowIndex;
    hoveredHeaderUtilIdx_ = -1;
    if (desktopPopup_)
        updatePopupDesktopBounds();
    else
        rebuildRowLayouts();
    updateHoverWireframePreview();
    repaint();
    if (listContent_ != nullptr)
        listContent_->repaint();
}

void PresetAccordionPopup::toggleGroupAt (int groupIndex)
{
    state_.toggleGroup (groupIndex);
    if (listViewport_ != nullptr)
        listViewport_->setViewPosition (0, 0);
    if (desktopPopup_)
        updatePopupDesktopBounds();
    else
        rebuildRowLayouts();
    updateHoverWireframePreview();
    repaint();
    if (listContent_ != nullptr)
        listContent_->repaint();
}

int PresetAccordionPopup::currentScrollY() const noexcept
{
    return listViewport_ != nullptr ? listViewport_->getViewPositionY() : 0;
}

juce::Rectangle<int> PresetAccordionPopup::popupLocalRowBounds (int rowIdx) const noexcept
{
    if (rowIdx < 0 || rowIdx >= (int) rowLayouts_.size())
        return {};
    const auto& rl = rowLayouts_[(size_t) rowIdx];
    if (rl.inStickyHeader || listViewport_ == nullptr)
        return rl.bounds;
    return rl.bounds.translated (listViewport_->getX(), listViewport_->getY() - currentScrollY());
}

void PresetAccordionPopup::ensureRowVisible (int rowIdx)
{
    if (listViewport_ == nullptr || rowIdx < 0 || rowIdx >= (int) rowLayouts_.size())
        return;
    const auto& rl = rowLayouts_[(size_t) rowIdx];
    if (rl.inStickyHeader)
        return;

    const auto r    = rl.bounds;
    const int curY  = listViewport_->getViewPositionY();
    const int visH  = juce::jmax (1, listViewport_->getHeight());
    if (r.getY() < curY)
        listViewport_->setViewPosition (0, juce::jmax (0, r.getY()));
    else if (r.getBottom() > curY + visH)
        listViewport_->setViewPosition (0, juce::jmax (0, r.getBottom() - visH));
}

void PresetAccordionPopup::rebuildRowLayouts()
{
    rowLayouts_.clear();
    utilCells_.clear();
    separatorY_           = -1;
    stickyHeaderBottomY_  = 0;
    searchBarBounds_      = {};
    searchClearBtnBounds_ = {};
    contentHeight_        = 0;

    const auto rows      = state_.buildVisibleRows();
    const int innerX     = kBorderPx + kPadPx;
    const int innerW     = juce::jmax (40, getWidth() - (kBorderPx + kPadPx) * 2);
    const bool hasSearch = ! state_.groups.empty();
    const auto utilFont  = PinkXP::getNoteFont (11.8f, juce::Font::bold);
    const int colGap     = PinkXP::ui (4);
    const int colW       = (innerW - colGap) / 2;
    const int utilH      = PinkXP::ui (state_.utilityItems.size() >= 4 ? 26 : kUtilRowH);
    const int utilGap    = PinkXP::ui (2);

    auto utilNeedW = [&] (const PresetAccordionItem& u) -> int
    {
        return (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (u.label, utilFont)) + PinkXP::ui (34);
    };

    int y = kBorderPx + kPadPx;

    // 1) Fixed non-scrolling sticky top header: utility action buttons + separator + searchEditor_
    for (int ui = 0; ui < (int) state_.utilityItems.size();)
    {
        const auto& u0 = state_.utilityItems[(size_t) ui];
        const bool canPair = state_.utilityItems.size() >= 4
                          && u0.icon != PresetAccordionIcon::restorePrevious
                          && u0.icon != PresetAccordionIcon::exportVideo
                          && (ui + 1) < (int) state_.utilityItems.size()
                          && state_.utilityItems[(size_t) (ui + 1)].icon != PresetAccordionIcon::restorePrevious
                          && state_.utilityItems[(size_t) (ui + 1)].icon != PresetAccordionIcon::exportVideo
                          && utilNeedW (u0) <= colW
                          && utilNeedW (state_.utilityItems[(size_t) (ui + 1)]) <= colW;
        if (canPair)
        {
            const auto& u1 = state_.utilityItems[(size_t) (ui + 1)];
            utilCells_.push_back ({ u0, ui,     { innerX, y, colW, utilH }, true });
            utilCells_.push_back ({ u1, ui + 1, { innerX + colW + colGap, y, innerW - colW - colGap, utilH }, true });
            y += utilH + utilGap;
            ui += 2;
        }
        else
        {
            utilCells_.push_back ({ u0, ui, { innerX, y, innerW, utilH }, false });
            y += utilH + utilGap;
            ui += 1;
        }
    }
    if (! state_.utilityItems.empty())
        y -= utilGap;

    if (! state_.utilityItems.empty() && hasSearch)
    {
        separatorY_ = y + PinkXP::ui (kSepBandH) / 2;
        y += PinkXP::ui (kSepBandH);
    }

    if (hasSearch)
    {
        const int sh = PinkXP::ui (kSearchRowH);
        searchBarBounds_ = { innerX, y, innerW, sh };
        y += sh + PinkXP::ui (kSearchGapPx);
    }

    stickyHeaderBottomY_ = y;

    // Pin searchEditor_ inside the non-scrolling sticky header (NEVER hides when scrolling!)
    if (searchEditor_ != nullptr)
    {
        if (! searchBarBounds_.isEmpty())
        {
            const int iconW  = PinkXP::ui (22);
            const int clearW = state_.searchQuery.isNotEmpty() ? PinkXP::ui (20) : 0;
            if (clearW > 0)
                searchClearBtnBounds_ = searchBarBounds_.withLeft (searchBarBounds_.getRight() - clearW - 2).reduced (1, 3);
            else
                searchClearBtnBounds_ = {};

            const auto edRc = searchBarBounds_.reduced (2, 2).withTrimmedLeft (iconW).withTrimmedRight (clearW);
            searchEditor_->setBounds (edRc);
            searchEditor_->setVisible (true);
        }
        else
        {
            searchEditor_->setVisible (false);
        }
    }

    // 2) Scrollable preset list Viewport below stickyHeaderBottomY_
    int listHeight = 0;
    for (const auto& r : rows)
    {
        if (r.kind == PresetAccordionVisibleRow::Kind::utilityItem)
            continue;
        listHeight += PinkXP::ui (r.kind == PresetAccordionVisibleRow::Kind::groupHeader ? kGroupRowH : kPresetRowH);
    }

    const int vpTop = stickyHeaderBottomY_;
    const int vpH   = juce::jmax (0, getHeight() - kBorderPx - kPadPx - vpTop);
    const int prevScrollY = currentScrollY();

    const bool needsScrollBar = (vpH > 0 && listHeight > vpH);
    const int sbW = (needsScrollBar && listViewport_ != nullptr)
                        ? (listViewport_->getScrollBarThickness() + 2)
                        : 0;
    const int rowW = juce::jmax (32, innerW - sbW);

    int listY = 0;
    for (const auto& r : rows)
    {
        if (r.kind == PresetAccordionVisibleRow::Kind::utilityItem)
        {
            juce::Rectangle<int> cellRc;
            if (r.itemIndex >= 0 && r.itemIndex < (int) utilCells_.size())
                cellRc = utilCells_[(size_t) r.itemIndex].bounds;
            rowLayouts_.push_back ({ r, cellRc, true });
        }
        else
        {
            const int h = PinkXP::ui (r.kind == PresetAccordionVisibleRow::Kind::groupHeader ? kGroupRowH : kPresetRowH);
            rowLayouts_.push_back ({ r, { 0, listY, rowW, h }, false });
            listY += h;
        }
    }

    contentHeight_ = stickyHeaderBottomY_ + listY + kPadPx + kBorderPx;

    if (listViewport_ != nullptr && listContent_ != nullptr)
    {
        listViewport_->setBounds (innerX, vpTop, innerW, vpH);
        listViewport_->setVisible (vpH > 0 && hasSearch);
        listContent_->setSize (rowW, juce::jmax (1, listY));
        const int maxScroll = juce::jmax (0, listY - vpH);
        listViewport_->setViewPosition (0, juce::jlimit (0, maxScroll, prevScrollY));
        listContent_->repaint();
    }
}

const PresetAccordionItem* PresetAccordionPopup::resolvePresetItemForRow (int rowIdx) const noexcept
{
    if (rowIdx < 0 || rowIdx >= (int) rowLayouts_.size())
        return nullptr;
    const auto& r = rowLayouts_[(size_t) rowIdx].row;
    if (r.kind != PresetAccordionVisibleRow::Kind::presetItem || ! r.enabled)
        return nullptr;
    if (r.groupIndex < 0 || r.groupIndex >= (int) state_.groups.size())
        return nullptr;
    const auto& grp = state_.groups[(size_t) r.groupIndex];
    if (r.itemIndex < 0 || r.itemIndex >= (int) grp.items.size())
        return nullptr;
    return &grp.items[(size_t) r.itemIndex];
}

void PresetAccordionPopup::hideHoverWireframePreview()
{
    if (previewWindow_ != nullptr)
        previewWindow_->hideCard();
}

void PresetAccordionPopup::updateHoverWireframePreview()
{
    if (! desktopPopup_ || dismissed_ || ! isOnDesktop() || ! isVisible())
    {
        hideHoverWireframePreview();
        return;
    }

    const int targetIdx = (hoveredRow_ >= 0) ? hoveredRow_ : state_.focusedRowIndex;
    const auto* item = resolvePresetItemForRow (targetIdx);
    if (item == nullptr || item->wireframeTiles.empty())
    {
        hideHoverWireframePreview();
        return;
    }

    if (previewWindow_ == nullptr)
        previewWindow_ = std::make_unique<WireframePreviewWindow>();

    const auto localRowRc = popupLocalRowBounds (targetIdx);
    const auto rowScreenRc = localAreaToGlobal (localRowRc);
    previewWindow_->showForItem (*item, getScreenBounds(), rowScreenRc, displayAreaRc_);
}

int PresetAccordionPopup::headerUtilIndexAt (juce::Point<int> pt) const noexcept
{
    if (! getLocalBounds().reduced (kBorderPx).contains (pt) || pt.y >= stickyHeaderBottomY_)
        return -1;
    for (int i = 0; i < (int) utilCells_.size(); ++i)
        if (utilCells_[(size_t) i].bounds.contains (pt))
            return i;
    return -1;
}

int PresetAccordionPopup::rowIndexAt (juce::Point<int> pt) const noexcept
{
    if (! getLocalBounds().reduced (kBorderPx).contains (pt))
        return -1;

    if (pt.y < stickyHeaderBottomY_)
    {
        for (int i = 0; i < (int) rowLayouts_.size(); ++i)
            if (rowLayouts_[(size_t) i].inStickyHeader && rowLayouts_[(size_t) i].bounds.contains (pt))
                return i;
        return -1;
    }

    if (listViewport_ != nullptr && ! listViewport_->getBounds().contains (pt))
        return -1;

    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        if (rowLayouts_[(size_t) i].inStickyHeader)
            continue;
        if (popupLocalRowBounds (i).contains (pt))
            return i;
    }
    return -1;
}

juce::Rectangle<int> PresetAccordionPopup::getGroupHeaderBoundsForTest (int groupIndex) const noexcept
{
    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& rl = rowLayouts_[(size_t) i];
        if (rl.row.kind == PresetAccordionVisibleRow::Kind::groupHeader && rl.row.groupIndex == groupIndex)
            return popupLocalRowBounds (i);
    }
    return {};
}

juce::Rectangle<int> PresetAccordionPopup::getPresetItemBoundsForTest (int groupIndex, int itemIndex) const noexcept
{
    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& rl = rowLayouts_[(size_t) i];
        if (rl.row.kind == PresetAccordionVisibleRow::Kind::presetItem
            && rl.row.groupIndex == groupIndex && rl.row.itemIndex == itemIndex)
            return popupLocalRowBounds (i);
    }
    return {};
}

bool PresetAccordionPopup::hasSearchEditorFocusForTest() const noexcept
{
    return searchEditor_ != nullptr && searchEditor_->hasKeyboardFocus (true);
}

juce::String PresetAccordionPopup::getSearchEditorTextForTest() const
{
    return searchEditor_ != nullptr ? searchEditor_->getText() : juce::String {};
}

bool PresetAccordionPopup::isPointerInteractingInside() const noexcept
{
    if (! desktopPopup_ || ! isOnDesktop())
        return false;
    const auto mousePos = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
    return getScreenBounds().contains (mousePos);
}

void PresetAccordionPopup::resized()
{
    rebuildRowLayouts();
}

void PresetAccordionPopup::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    if (bounds.isEmpty())
        return;

    // 1) Crisp Charter-compliant hard chassis (2px border, 0px corners, zero gradients)
    g.setColour (PinkXP::face);
    g.fillRect (bounds);
    g.setColour (PinkXP::dark);
    g.drawRect (bounds, kBorderPx);

    const auto inner = bounds.reduced (kBorderPx);
    g.setColour (PinkXP::hl);
    g.fillRect (inner.getX(), inner.getY(), inner.getWidth(), 1);
    g.fillRect (inner.getX(), inner.getY(), 1, inner.getHeight());
    g.setColour (PinkXP::shdw);
    g.fillRect (inner.getX(), inner.getBottom() - 1, inner.getWidth(), 1);
    g.fillRect (inner.getRight() - 1, inner.getY(), 1, inner.getHeight());

    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (inner.reduced (1));

    const auto utilFont = PinkXP::getNoteFont (11.8f, juce::Font::bold);

    // 2) Sticky Top Header: Utility action buttons (never scroll out of view)
    for (int ui = 0; ui < (int) utilCells_.size(); ++ui)
    {
        const auto& cell = utilCells_[(size_t) ui];
        const auto& u    = cell.item;
        const auto  rc   = cell.bounds;

        int matchingRowIdx = -1;
        for (int ri = 0; ri < (int) rowLayouts_.size(); ++ri)
        {
            if (rowLayouts_[(size_t) ri].inStickyHeader && rowLayouts_[(size_t) ri].row.itemIndex == cell.utilIndex)
            {
                matchingRowIdx = ri;
                break;
            }
        }

        const bool isHot = u.enabled && (ui == hoveredHeaderUtilIdx_
                                         || (matchingRowIdx >= 0 && (matchingRowIdx == hoveredRow_
                                                                     || matchingRowIdx == state_.focusedRowIndex)));
        if (isHot)
        {
            g.setColour (PinkXP::sel);
            g.fillRect (rc);
            g.setColour (PinkXP::dark);
            g.drawRect (rc, 1);
        }
        else if (cell.paired || u.icon == PresetAccordionIcon::restorePrevious)
        {
            const auto cellBg = (u.icon == PresetAccordionIcon::restorePrevious)
                                    ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.16f)
                                    : PinkXP::btnFace;
            g.setColour (cellBg);
            g.fillRect (rc);
            g.setColour (PinkXP::dark.withAlpha (0.65f));
            g.drawRect (rc, 1);
        }

        const auto baseBg = isHot ? PinkXP::sel
                                  : ((cell.paired || u.icon == PresetAccordionIcon::restorePrevious) ? PinkXP::btnFace : PinkXP::face);
        const auto textCol = ! u.enabled ? PinkXP::ink.withAlpha (0.42f)
                                         : (isHot ? PinkXP::selInk : PinkXP::readableInkOn (baseBg));
        auto textRc = rc.reduced (PinkXP::ui (6), 0);
        if (u.icon != PresetAccordionIcon::none)
        {
            const auto iconSlot = textRc.removeFromLeft (PinkXP::ui (17));
            textRc.removeFromLeft (PinkXP::ui (5));
            drawY2KPixelIcon (g, iconSlot, u.icon, textCol,
                              u.enabled ? PinkXP::sel : PinkXP::ink.withAlpha (0.35f), isHot);
        }
        g.setColour (textCol);
        PinkXP::SymbolGlyphs::drawText (g, u.label, textRc, juce::Justification::centredLeft, utilFont);
    }

    // 2.2) Sticky Separator between utility strip and search / preset list
    if (separatorY_ >= 0)
    {
        g.setColour (PinkXP::dark);
        g.fillRect (inner.getX() + kPadPx, separatorY_ - 1, inner.getWidth() - kPadPx * 2, 2);
    }

    // 2.5) Sticky Search input bar frame + pixel lens icon + [x] clear button
    if (! searchBarBounds_.isEmpty())
    {
        PinkXP::drawSunken (g, searchBarBounds_, PinkXP::content);
        if (searchEditor_ != nullptr && searchEditor_->hasKeyboardFocus (true))
        {
            g.setColour (PinkXP::sel);
            g.drawRect (searchBarBounds_, 1);
        }
        const auto lensSlot = searchBarBounds_.withWidth (PinkXP::ui (22));
        drawSearchLensIcon (g, lensSlot, PinkXP::ink.withAlpha (0.72f));

        if (! searchClearBtnBounds_.isEmpty())
        {
            g.setColour (PinkXP::btnFace);
            g.fillRect (searchClearBtnBounds_);
            g.setColour (PinkXP::dark);
            g.drawRect (searchClearBtnBounds_, 1);
            g.setColour (PinkXP::ink);
            g.setFont (PinkXP::getNoteFont (10.0f, juce::Font::bold));
            g.drawText ("x", searchClearBtnBounds_, juce::Justification::centred, false);
        }
    }
}

void PresetAccordionPopup::paintListRows (juce::Graphics& g, juce::Rectangle<int> clipArea)
{
    const auto groupFont  = PinkXP::getNoteFont (12.5f, juce::Font::bold);
    const auto countFont  = PinkXP::getNoteFont (10.5f, juce::Font::bold);
    const auto presetFont = PinkXP::getNoteFont (12.0f, juce::Font::plain);
    const bool searching  = ! state_.groups.empty() && state_.searchQuery.trim().isNotEmpty();

    for (int i = 0; i < (int) rowLayouts_.size(); ++i)
    {
        const auto& rl = rowLayouts_[(size_t) i];
        if (rl.inStickyHeader)
            continue;

        const auto rc = rl.bounds;
        if (! clipArea.isEmpty() && (rc.getBottom() < clipArea.getY() || rc.getY() > clipArea.getBottom()))
            continue;

        const bool isHot = rl.row.enabled && (i == hoveredRow_ || i == state_.focusedRowIndex);

        if (rl.row.kind == PresetAccordionVisibleRow::Kind::groupHeader)
        {
            const auto bg = isHot
                                ? PinkXP::sel
                                : (rl.row.expanded ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.22f)
                                                   : PinkXP::btnFace);
            g.setColour (bg);
            g.fillRect (rc);
            g.setColour (PinkXP::dark);
            g.drawRect (rc, 1);

            const auto fg = isHot ? PinkXP::selInk : PinkXP::readableInkOn (bg);

            // Hard pixel disclosure triangle (▸ collapsed / ▾ expanded) — zero glyph tofu!
            const int triSize = juce::jmax (6, PinkXP::ui (7));
            const int triX    = rc.getX() + PinkXP::ui (8);
            const int triCy   = rc.getCentreY();
            juce::Path tri;
            if (rl.row.expanded)
            {
                tri.addTriangle ((float) triX, (float) (triCy - triSize / 2),
                                 (float) (triX + triSize), (float) (triCy - triSize / 2),
                                 (float) (triX + triSize / 2), (float) (triCy + triSize / 2));
            }
            else
            {
                tri.addTriangle ((float) (triX + 1), (float) (triCy - triSize / 2),
                                 (float) (triX + 1), (float) (triCy + triSize / 2),
                                 (float) (triX + triSize), (float) triCy);
            }
            g.setColour (fg);
            g.fillPath (tri);

            // Count badge on right: "(7)" + active preset dot indicator when collapsed
            auto work = rc.withTrimmedLeft (PinkXP::ui (22)).withTrimmedRight (PinkXP::ui (6));
            const juce::String countStr = "(" + juce::String (rl.row.childCount) + ")";
            const int countW = juce::jmax (PinkXP::ui (30),
                                           (int) std::ceil (juce::GlyphArrangement::getStringWidth (countFont, countStr)) + PinkXP::ui (10));
            const auto badgeRc = work.removeFromRight (countW).reduced (0, PinkXP::ui (5));
            g.setColour (isHot ? PinkXP::dark : (rl.row.hasActiveChild ? PinkXP::sel : PinkXP::content));
            g.fillRect (badgeRc);
            g.setColour (PinkXP::dark);
            g.drawRect (badgeRc, 1);
            g.setColour (isHot ? juce::Colours::white : (rl.row.hasActiveChild ? PinkXP::selInk : PinkXP::ink));
            g.setFont (countFont);
            g.drawText (countStr, badgeRc, juce::Justification::centred, false);

            work.removeFromRight (PinkXP::ui (5));
            if (rl.row.icon != PresetAccordionIcon::none)
            {
                const auto iconSlot = work.removeFromLeft (PinkXP::ui (18));
                work.removeFromLeft (PinkXP::ui (5));
                drawY2KPixelIcon (g, iconSlot, rl.row.icon, fg, PinkXP::sel, isHot);
            }
            g.setColour (fg);
            PinkXP::SymbolGlyphs::drawText (g, rl.row.label, work, juce::Justification::centredLeft, groupFont);
        }
        else // presetItem (indented inside expanded group, or flat search result)
        {
            if (! rl.row.enabled && rl.row.actionId == 0)
            {
                g.setColour (PinkXP::ink.withAlpha (0.55f));
                PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("No matching presets found"),
                                                rc.reduced (PinkXP::ui (8), 0),
                                                juce::Justification::centred, presetFont);
                continue;
            }

            const auto itemRc = searching ? rc : rc.withTrimmedLeft (PinkXP::ui (12));
            const auto bg = isHot
                                ? PinkXP::sel
                                : (rl.row.active ? PinkXP::content.interpolatedWith (PinkXP::sel, 0.20f)
                                                 : PinkXP::content);
            g.setColour (bg);
            g.fillRect (itemRc);

            if (! searching)
            {
                // Left hard vertical tree guide rail
                g.setColour (PinkXP::sel);
                g.fillRect (rc.getX() + PinkXP::ui (6), rc.getY(), 2, rc.getHeight());
            }

            if (isHot || rl.row.active || searching)
            {
                g.setColour (rl.row.active && ! isHot ? PinkXP::sel : PinkXP::dark);
                g.drawRect (itemRc, 1);
            }

            auto textRc = itemRc.reduced (PinkXP::ui (7), 0);
            const auto fg = isHot ? PinkXP::selInk : PinkXP::readableInkOn (bg);

            // Right compact form-factor / active badge
            if (rl.row.active || rl.row.badgeTag.isNotEmpty())
            {
                const juce::String tagStr = rl.row.active ? y2k::tr ("IN USE") : rl.row.badgeTag;
                const auto tagFont = PinkXP::getNoteFont (9.2f, juce::Font::bold);
                const int tagW = juce::GlyphArrangement::getStringWidthInt (tagFont, tagStr) + PinkXP::ui (8);
                if (textRc.getWidth() > tagW + PinkXP::ui (90))
                {
                    const auto tagRc = textRc.removeFromRight (tagW).reduced (0, PinkXP::ui (5));
                    textRc.removeFromRight (PinkXP::ui (4));
                    const auto tagBg = rl.row.active
                                           ? (isHot ? PinkXP::dark : PinkXP::sel)
                                           : (isHot ? PinkXP::dark : PinkXP::btnFace);
                    const auto tagFg = rl.row.active
                                           ? (isHot ? juce::Colours::white : PinkXP::selInk)
                                           : (isHot ? juce::Colours::white : PinkXP::ink.withAlpha (0.82f));
                    g.setColour (tagBg);
                    g.fillRect (tagRc);
                    g.setColour (PinkXP::dark);
                    g.drawRect (tagRc, 1);
                    g.setColour (tagFg);
                    g.setFont (tagFont);
                    g.drawText (tagStr, tagRc, juce::Justification::centred, false);
                }
            }

            if (searching && rl.row.icon != PresetAccordionIcon::none)
            {
                const auto iconSlot = textRc.removeFromLeft (PinkXP::ui (16));
                textRc.removeFromLeft (PinkXP::ui (5));
                drawY2KPixelIcon (g, iconSlot, rl.row.icon, fg, PinkXP::sel, isHot);
            }
            else
            {
                // Crisp mini layout-grid pixel glyph (accent-filled when active, clean pixel mini-grid when inactive)
                const auto dotRc = textRc.removeFromLeft (PinkXP::ui (14));
                textRc.removeFromLeft (PinkXP::ui (4));
                const int gSz = juce::jmax (8, PinkXP::ui (9));
                const juce::Rectangle<int> gridRc (dotRc.getCentreX() - gSz / 2, dotRc.getCentreY() - gSz / 2, gSz, gSz);
                if (rl.row.active)
                {
                    g.setColour (isHot ? PinkXP::selInk : PinkXP::sel);
                    g.fillRect (gridRc);
                    g.setColour (PinkXP::dark);
                    g.drawRect (gridRc, 1);
                }
                else
                {
                    g.setColour (fg.withAlpha (isHot ? 0.90f : 0.52f));
                    g.drawRect (gridRc, 1);
                    g.fillRect (gridRc.getX() + gSz / 2, gridRc.getY(), 1, gSz);
                    g.fillRect (gridRc.getX(), gridRc.getY() + gSz / 2, gSz, 1);
                }
            }

            g.setColour (fg);
            PinkXP::SymbolGlyphs::drawText (g, rl.row.label, textRc,
                                            juce::Justification::centredLeft,
                                            rl.row.active ? PinkXP::getNoteFont (12.0f, juce::Font::bold) : presetFont);
        }
    }
}

void PresetAccordionPopup::handlePointerMove (juce::Point<int> popupPt)
{
    const int utilIdx = headerUtilIndexAt (popupPt);
    const int idx     = rowIndexAt (popupPt);
    if (idx != hoveredRow_ || utilIdx != hoveredHeaderUtilIdx_)
    {
        hoveredRow_           = idx;
        hoveredHeaderUtilIdx_ = utilIdx;
        if (idx >= 0 && idx < (int) rowLayouts_.size() && rowLayouts_[(size_t) idx].row.enabled)
            state_.focusedRowIndex = idx;
        updateHoverWireframePreview();
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
    }
}

void PresetAccordionPopup::handlePointerExit()
{
    if (hoveredRow_ != -1 || hoveredHeaderUtilIdx_ != -1)
    {
        hoveredRow_           = -1;
        hoveredHeaderUtilIdx_ = -1;
        updateHoverWireframePreview();
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
    }
}

void PresetAccordionPopup::mouseMove (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    handlePointerMove (e.getPosition());
}

void PresetAccordionPopup::mouseExit (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    handlePointerExit();
}

void PresetAccordionPopup::OutsideClickDismissListener::mouseDown (const juce::MouseEvent& e)
{
    auto& o = owner_;
    if (o.dismissed_ || ! o.desktopPopup_)
        return;

    // Clicks delivered to the popup itself (or its children) are handled ONLY by the popup's own
    // mouseUp -> never dismiss, never toggle twice.
    if (e.eventComponent == &o || (e.eventComponent != nullptr && o.isParentOf (e.eventComponent)))
        return;

    if (o.getScreenBounds().contains (e.getScreenPosition()))
        return;

    o.dismiss();
}

void PresetAccordionPopup::handlePointerUp (juce::Point<int> popupPt)
{
    if (! searchClearBtnBounds_.isEmpty() && searchClearBtnBounds_.contains (popupPt))
    {
        setSearchQueryText ({});
        if (searchEditor_ != nullptr && searchEditor_->isVisible())
            searchEditor_->grabKeyboardFocus();
        return;
    }

    if (! searchBarBounds_.isEmpty() && searchBarBounds_.contains (popupPt))
    {
        if (searchEditor_ != nullptr && searchEditor_->isVisible())
            searchEditor_->grabKeyboardFocus();
        return;
    }

    const int hdrUtilIdx = headerUtilIndexAt (popupPt);
    if (hdrUtilIdx >= 0 && hdrUtilIdx < (int) utilCells_.size())
    {
        const auto& u = utilCells_[(size_t) hdrUtilIdx].item;
        if (u.enabled && u.id > 0)
            triggerActionAndDismiss (u.id);
        return;
    }

    const int idx = rowIndexAt (popupPt);
    if (idx < 0 || idx >= (int) rowLayouts_.size())
        return;

    const auto& row = rowLayouts_[(size_t) idx].row;
    if (! row.enabled)
        return;

    if (row.kind == PresetAccordionVisibleRow::Kind::groupHeader)
    {
        const int gIdx = row.groupIndex;
        toggleGroupAt (gIdx);
        // Keep keyboard focus aligned on the clicked group header
        for (int i = 0; i < (int) rowLayouts_.size(); ++i)
        {
            if (rowLayouts_[(size_t) i].row.kind == PresetAccordionVisibleRow::Kind::groupHeader
                && rowLayouts_[(size_t) i].row.groupIndex == gIdx)
            {
                state_.focusedRowIndex = i;
                hoveredRow_ = i;
                break;
            }
        }
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
        return;
    }

    if (row.actionId > 0)
        triggerActionAndDismiss (row.actionId);
}

void PresetAccordionPopup::mouseUp (const juce::MouseEvent& e)
{
    if (e.eventComponent != this)
        return;
    handlePointerUp (e.getPosition());
}

void PresetAccordionPopup::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.eventComponent != this && e.eventComponent != listContent_.get() && e.eventComponent != listViewport_.get())
        return;
    if (listViewport_ == nullptr || listContent_ == nullptr)
        return;

    const int maxScroll = juce::jmax (0, listContent_->getHeight() - listViewport_->getHeight());
    if (maxScroll <= 0)
        return;
    const int step = (int) std::lround (-wheel.deltaY * 72.0f);
    const int next = juce::jlimit (0, maxScroll, listViewport_->getViewPositionY() + step);
    if (next != listViewport_->getViewPositionY())
    {
        listViewport_->setViewPosition (0, next);
        updateHoverWireframePreview();
        repaint();
        listContent_->repaint();
    }
}

bool PresetAccordionPopup::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (state_.searchQuery.isNotEmpty())
        {
            setSearchQueryText ({});
            grabKeyboardFocus();
            return true;
        }
        dismiss();
        return true;
    }
    if (key == juce::KeyPress::upKey)
    {
        state_.moveFocus (-1);
        hoveredRow_ = state_.focusedRowIndex;
        ensureRowVisible (hoveredRow_);
        updateHoverWireframePreview();
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
        return true;
    }
    if (key == juce::KeyPress::downKey)
    {
        state_.moveFocus (1);
        hoveredRow_ = state_.focusedRowIndex;
        ensureRowVisible (hoveredRow_);
        updateHoverWireframePreview();
        repaint();
        if (listContent_ != nullptr)
            listContent_->repaint();
        return true;
    }
    if (key == juce::KeyPress::returnKey
        || (key == juce::KeyPress::spaceKey && (searchEditor_ == nullptr || ! searchEditor_->hasKeyboardFocus (true))))
    {
        if (state_.focusedRowIndex < 0 && state_.searchQuery.trim().isNotEmpty())
            state_.moveFocus (1);

        const int actionId = state_.activateFocusedRow();
        if (actionId > 0)
        {
            triggerActionAndDismiss (actionId);
        }
        else
        {
            if (desktopPopup_)
                updatePopupDesktopBounds();
            else
                rebuildRowLayouts();
            hoveredRow_ = state_.focusedRowIndex;
            ensureRowVisible (hoveredRow_);
            updateHoverWireframePreview();
            repaint();
            if (listContent_ != nullptr)
                listContent_->repaint();
        }
        return true;
    }

    // Type-to-search on open: printable chars, Backspace, or Paste while searchEditor_ doesn't yet have focus
    // automatically focuses searchEditor_ and inserts/edits the query!
    if (searchEditor_ != nullptr && searchEditor_->isVisible() && ! searchEditor_->hasKeyboardFocus (true))
    {
        const auto mods = key.getModifiers();
        const bool isPaste = ((mods.isCommandDown() || mods.isCtrlDown())
                              && ! mods.isAltDown()
                              && (key.getKeyCode() == 'V' || key.getKeyCode() == 'v'))
                          || (mods.isShiftDown() && key.getKeyCode() == juce::KeyPress::insertKey);
        if (isPaste)
        {
            const auto clip = juce::SystemClipboard::getTextFromClipboard()
                                  .replaceCharacters ("\r\n\t", "   ")
                                  .trim();
            searchEditor_->grabKeyboardFocus();
            if (clip.isNotEmpty())
            {
                const auto next = (state_.searchQuery + clip).substring (0, 64);
                setSearchQueryText (next);
                searchEditor_->setCaretPosition (next.length());
            }
            return true;
        }
        if (key == juce::KeyPress::backspaceKey)
        {
            const auto next = state_.searchQuery.dropLastCharacters (1);
            searchEditor_->grabKeyboardFocus();
            setSearchQueryText (next);
            searchEditor_->setCaretPosition (next.length());
            return true;
        }
        const juce::juce_wchar ch = key.getTextCharacter();
        if (ch >= 33 && ! mods.isCommandDown() && ! mods.isCtrlDown() && ! mods.isAltDown())
        {
            const auto next = (state_.searchQuery + juce::String::charToString (ch)).substring (0, 64);
            searchEditor_->grabKeyboardFocus();
            setSearchQueryText (next);
            searchEditor_->setCaretPosition (next.length());
            return true;
        }
    }

    return false;
}

void PresetAccordionPopup::focusLost (FocusChangeType)
{
    if (! desktopPopup_ || dismissed_ || updatingBounds_)
        return;

    juce::Component::SafePointer<PresetAccordionPopup> safe (this);
    juce::MessageManager::callAsync ([safe]
    {
        auto* self = safe.getComponent();
        if (self == nullptr || self->dismissed_ || ! self->desktopPopup_ || self->updatingBounds_)
            return;
        // Never dismiss while the user is clicking / hovering inside the popup itself
        // (Windows temporary peers may transiently report focus changes around mouseDown/Up).
        if (self->hasKeyboardFocus (true) || self->isPointerInteractingInside())
            return;
        self->dismiss();
    });
}

void PresetAccordionPopup::triggerActionAndDismiss (int actionId)
{
    auto cb = std::move (onActionSelected_);
    onActionSelected_ = nullptr;
    dismiss();
    if (cb)
        cb (actionId);
}

juce::Image PresetAccordionPopup::renderWireframePreviewForTest (const PresetAccordionItem& item) const
{
    WireframePreviewWindow preview;
    return preview.renderToSoftwareImage (item);
}

} // namespace y2k::ui
