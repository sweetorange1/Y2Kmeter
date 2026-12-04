#include "source/ui/modules/winamp/WinampSkinBrowser.h"

#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <cmath>
#include <unordered_map>
#include <vector>

namespace y2k::winamp
{

namespace
{
    constexpr int kPageSize   = 18;
    constexpr int kCardGap    = 8;
    constexpr int kCardW      = 196;
    constexpr int kCardH      = 154;
    constexpr int kTitleBarH  = 24;

    // Minimal TextEditor-only LookAndFeel:
    //   Only blocks getTypefaceForFont so PinkXP's ASCII bitmap typeface never garbles
    //   CJK/Latin input inside JUCE 8 DirectWrite TextEditor; draws themed outline.
    class SearchEditorLookAndFeel final : public juce::LookAndFeel_V4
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

    void styleThemedSearchBox (juce::TextEditor& ed)
    {
        const auto bg  = PinkXP::content;
        const auto fg  = PinkXP::readableInkOn (bg);
        const auto& tokens = PinkXP::getSkinTokens();
        const auto outline = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
                              || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
                                 ? PinkXP::skinHairlineOn (bg, 0.28f)
                             : (tokens.frameStyle == PinkXP::FrameStyle::neonTube
                                || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                                 ? PinkXP::sel.withAlpha (0.65f)
                                 : PinkXP::dark;

        ed.setColour (juce::TextEditor::backgroundColourId, bg);
        ed.setColour (juce::TextEditor::textColourId, fg);
        ed.setColour (juce::CaretComponent::caretColourId, fg);
        ed.setColour (juce::TextEditor::outlineColourId, outline);
        ed.setColour (juce::TextEditor::focusedOutlineColourId, PinkXP::sel);
        ed.setColour (juce::TextEditor::highlightColourId, PinkXP::sel.withAlpha (0.45f));
        ed.setColour (juce::TextEditor::highlightedTextColourId, PinkXP::readableInkOn (PinkXP::sel));

        const auto f = PinkXP::getNoteFont (13.0f);
        ed.setFont (f);
        ed.applyFontToAllText (f, true);
        ed.applyColourToAllText (fg, true);
        ed.setTextToShowWhenEmpty (
            y2k::tr ("Search 105,000+ Winamp skins (e.g. anime, cyber, pink, matrix)..."),
            fg.withAlpha (0.48f));
    }

    // Themed diagonal corner grip (replaces LookAndFeel_V4's hardcoded grey dots)
    class ThemedResizeCorner final : public juce::ResizableCornerComponent
    {
    public:
        using juce::ResizableCornerComponent::ResizableCornerComponent;

        void paint (juce::Graphics& g) override
        {
            const int w = getWidth();
            const int h = getHeight();
            const auto lineDark = PinkXP::skinHairlineOn (PinkXP::face, 0.50f);
            const auto lineLite = PinkXP::hl.withAlpha (0.55f);
            for (int off = 3; off <= 11; off += 4)
            {
                g.setColour (lineDark);
                g.drawLine ((float) (w - off), (float) h, (float) w, (float) (h - off), 1.0f);
                g.setColour (lineLite);
                g.drawLine ((float) (w - off + 1), (float) h, (float) w, (float) (h - off + 1), 1.0f);
            }
        }
    };

    // Scrollable 3-column skin thumbnail grid
    class SkinCardGrid final : public juce::Component,
                               public juce::SettableTooltipClient
    {
    public:
        std::function<void (const MuseumSkinInfo&)> onCardClicked;
        std::function<void (const MuseumSkinInfo&)> onCardDeleteClicked;

        void setShowDeleteButton (bool show)
        {
            if (showDeleteButton_ != show)
            {
                showDeleteButton_ = show;
                hoverDeleteIndex_ = -1;
                repaint();
            }
        }

        void setItems (std::vector<MuseumSkinInfo> items)
        {
            items_ = std::move (items);
            hoverIndex_ = -1;
            hoverDeleteIndex_ = -1;
            updateGridSize (getWidth() > 0 ? getWidth() : 620);
            repaint();
        }

        void setThumbnail (const juce::String& md5, const juce::Image& img)
        {
            thumbs_[md5.toStdString()] = img;
            repaint();
        }

        void setActiveDownloadingMd5 (const juce::String& md5)
        {
            downloadingMd5_ = md5;
            repaint();
        }

        void markCached (const juce::String& md5, const juce::File& file)
        {
            for (auto& it : items_)
                if (it.md5 == md5)
                    it.localFile = file;
            repaint();
        }

        void updateGridSize (int viewportWidth)
        {
            const int availW = juce::jmax (kCardW + kCardGap * 2, viewportWidth);
            cols_ = juce::jmax (1, (availW - kCardGap) / (kCardW + kCardGap));
            const int rows = ((int) items_.size() + cols_ - 1) / cols_;
            const int totalH = juce::jmax (180, rows * (kCardH + kCardGap) + kCardGap);
            setSize (availW, totalH);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PinkXP::content);

            const auto contentInk = PinkXP::readableInkOn (PinkXP::content);
            if (items_.empty())
            {
                g.setColour (contentInk.withAlpha (0.65f));
                g.setFont (PinkXP::getNoteFont (13.0f));
                const auto emptyMsg = showDeleteButton_
                                          ? y2k::tr ("No cached skins yet.\nDownload skins from Museum Online, or click 'Import .wsz' / drag .wsz files onto Winamp.")
                                          : y2k::tr ("No skins to display.");
                g.drawFittedText (emptyMsg, getLocalBounds().reduced (24),
                                  juce::Justification::centred, 3, 0.9f);
                return;
            }

            const int cardW = juce::jmax (150, (getWidth() - kCardGap * (cols_ + 1)) / cols_);
            const auto noteFont  = PinkXP::getNoteFont (11.5f);
            const auto badgeFont = PinkXP::getNoteFont (10.0f);
            const auto cardInk   = PinkXP::readableInkOn (PinkXP::btnFace);

            for (int i = 0; i < (int) items_.size(); ++i)
            {
                const int col = i % cols_;
                const int row = i / cols_;
                const juce::Rectangle<int> card (kCardGap + col * (cardW + kCardGap),
                                                 kCardGap + row * (kCardH + kCardGap),
                                                 cardW, kCardH);
                if (! g.getClipBounds().intersects (card))
                    continue;

                const auto& item   = items_[(size_t) i];
                const bool hovered = (i == hoverIndex_);
                const bool loading = (downloadingMd5_.isNotEmpty() && downloadingMd5_ == item.md5);

                // Theme & 6-skin consistent raised card surface
                const auto fill = hovered ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.14f)
                                          : PinkXP::btnFace;
                PinkXP::drawRaised (g, card, fill);

                if (loading || hovered)
                {
                    g.setColour (loading ? PinkXP::accent2 : PinkXP::sel);
                    g.fillRect (card.getX(), card.getY(), card.getWidth(), 2);
                    g.fillRect (card.getX(), card.getBottom() - 2, card.getWidth(), 2);
                    g.fillRect (card.getX(), card.getY(), 2, card.getHeight());
                    g.fillRect (card.getRight() - 2, card.getY(), 2, card.getHeight());
                }

                // Preview image well with crisp theme-adaptive 1px hairline border
                const auto imgBox = card.reduced (5).removeFromTop (kCardH - 36);
                g.setColour (juce::Colour (0xFF0A0B14));
                g.fillRect (imgBox);
                g.setColour (PinkXP::skinHairlineOn (PinkXP::btnFace, 0.35f));
                g.drawRect (imgBox, 1);

                auto itThumb = thumbs_.find (item.md5.toStdString());
                if (itThumb != thumbs_.end() && itThumb->second.isValid())
                {
                    const auto& im = itThumb->second;
                    const float sx = (float) imgBox.getWidth()  / (float) juce::jmax (1, im.getWidth());
                    const float sy = (float) imgBox.getHeight() / (float) juce::jmax (1, im.getHeight());
                    const float s  = juce::jmin (sx, sy);
                    const int dw   = juce::jmax (1, (int) std::round ((float) im.getWidth() * s));
                    const int dh   = juce::jmax (1, (int) std::round ((float) im.getHeight() * s));
                    const int dx   = imgBox.getX() + (imgBox.getWidth() - dw) / 2;
                    const int dy   = imgBox.getY() + (imgBox.getHeight() - dh) / 2;
                    g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
                    g.drawImage (im, dx, dy, dw, dh, 0, 0, im.getWidth(), im.getHeight());
                }
                else
                {
                    g.setColour (juce::Colour (0xFF8A90B0));
                    g.setFont (badgeFont);
                    g.drawText (y2k::tr ("Loading preview..."), imgBox, juce::Justification::centred, false);
                }

                // Cached / Downloading corner tag OR crisp [x] Delete button in Local Cache tab
                if (showDeleteButton_ && item.localFile.existsAsFile() && ! loading)
                {
                    const auto delRect = deleteButtonRectForImgBox (imgBox);
                    const bool delHot  = (i == hoverDeleteIndex_);
                    if (delHot)
                    {
                        g.setColour (juce::Colour (0xFFD93848));
                        g.fillRect (delRect);
                        g.setColour (juce::Colours::white.withAlpha (0.90f));
                        g.drawRect (delRect, 1);
                    }
                    else
                    {
                        PinkXP::drawRaised (g, delRect, PinkXP::btnFace);
                    }
                    const auto xCol = delHot ? juce::Colours::white
                                             : PinkXP::readableInkOn (PinkXP::btnFace);
                    const auto xr = delRect.toFloat().reduced (5.0f);
                    g.setColour (xCol);
                    g.drawLine (xr.getX(), xr.getY(), xr.getRight(), xr.getBottom(), delHot ? 1.8f : 1.4f);
                    g.drawLine (xr.getRight(), xr.getY(), xr.getX(), xr.getBottom(), delHot ? 1.8f : 1.4f);
                }
                else if (loading || item.localFile.existsAsFile())
                {
                    const juce::String tag = loading ? y2k::tr ("DOWNLOADING") : y2k::tr ("LOCAL");
                    const auto tagBg = loading ? PinkXP::accent2 : PinkXP::sel;
                    const int tagW = loading ? 76 : 44;
                    const juce::Rectangle<int> badge (imgBox.getRight() - tagW - 3,
                                                      imgBox.getY() + 3,
                                                      tagW, 15);
                    g.setColour (tagBg);
                    g.fillRect (badge);
                    g.setColour (PinkXP::readableInkOn (tagBg));
                    g.setFont (badgeFont);
                    g.drawText (tag, badge, juce::Justification::centred, false);
                }

                // Skin name footer
                const auto nameBox = juce::Rectangle<int> (card.getX() + 6, imgBox.getBottom() + 4,
                                                           card.getWidth() - 12, 22);
                g.setColour (cardInk);
                g.setFont (noteFont);
                g.drawText (item.displayName, nameBox, juce::Justification::centredLeft, true);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int idx    = hitCard (e.getPosition());
            const int delIdx = (showDeleteButton_ && idx >= 0 && hitDeleteOnCard (idx, e.getPosition())) ? idx : -1;
            if (idx != hoverIndex_ || delIdx != hoverDeleteIndex_)
            {
                hoverIndex_       = idx;
                hoverDeleteIndex_ = delIdx;
                setMouseCursor (idx >= 0 ? juce::MouseCursor::PointingHandCursor
                                         : juce::MouseCursor::NormalCursor);
                setTooltip (delIdx >= 0 ? y2k::tr ("Delete cached skin from local disk") : juce::String());
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverIndex_ != -1 || hoverDeleteIndex_ != -1)
            {
                hoverIndex_       = -1;
                hoverDeleteIndex_ = -1;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                setTooltip ({});
                repaint();
            }
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const int idx = hitCard (e.getPosition());
            if (idx < 0 || idx >= (int) items_.size())
                return;

            if (showDeleteButton_ && hitDeleteOnCard (idx, e.getPosition()))
            {
                if (onCardDeleteClicked)
                    onCardDeleteClicked (items_[(size_t) idx]);
                return;
            }

            if (onCardClicked)
                onCardClicked (items_[(size_t) idx]);
        }

    private:
        static juce::Rectangle<int> deleteButtonRectForImgBox (juce::Rectangle<int> imgBox) noexcept
        {
            return { imgBox.getRight() - 21, imgBox.getY() + 3, 18, 18 };
        }

        juce::Rectangle<int> cardRectAt (int i) const noexcept
        {
            const int cardW = juce::jmax (150, (getWidth() - kCardGap * (cols_ + 1)) / cols_);
            const int col = i % cols_;
            const int row = i / cols_;
            return { kCardGap + col * (cardW + kCardGap),
                     kCardGap + row * (kCardH + kCardGap),
                     cardW, kCardH };
        }

        bool hitDeleteOnCard (int i, juce::Point<int> p) const noexcept
        {
            if (i < 0 || i >= (int) items_.size())
                return false;
            if (! items_[(size_t) i].localFile.existsAsFile())
                return false;
            const auto card   = cardRectAt (i);
            const auto imgBox = card.reduced (5).removeFromTop (kCardH - 36);
            return deleteButtonRectForImgBox (imgBox).contains (p);
        }

        int hitCard (juce::Point<int> p) const noexcept
        {
            if (items_.empty() || cols_ <= 0)
                return -1;
            for (int i = 0; i < (int) items_.size(); ++i)
                if (cardRectAt (i).contains (p))
                    return i;
            return -1;
        }

        std::vector<MuseumSkinInfo> items_;
        std::unordered_map<std::string, juce::Image> thumbs_;
        juce::String downloadingMd5_;
        int  cols_ = 3;
        int  hoverIndex_ = -1;
        int  hoverDeleteIndex_ = -1;
        bool showDeleteButton_ = false;
    };

    // Centered offline / connection-restricted overlay panel with recovery actions
    class NetworkErrorPanel final : public juce::Component
    {
    public:
        std::function<void()> onRetry;
        std::function<void()> onOpenLocalCache;
        std::function<void()> onImportLocal;

        NetworkErrorPanel()
        {
            setOpaque (true);
            auto prep = [this] (juce::TextButton& b, const char* txt)
            {
                b.setButtonText (txt);
                b.setWantsKeyboardFocus (false);
                b.setMouseClickGrabsKeyboardFocus (false);
                addAndMakeVisible (b);
            };
            prep (retryBtn_,  "Retry Connection");
            prep (localBtn_,  "Open Local Cache");
            prep (importBtn_, "Import Local .wsz");

            retryBtn_.onClick  = [this] { if (onRetry)          onRetry(); };
            localBtn_.onClick  = [this] { if (onOpenLocalCache) onOpenLocalCache(); };
            importBtn_.onClick = [this] { if (onImportLocal)    onImportLocal(); };
        }

        void setErrorReason (const juce::String& err)
        {
            errorReason_ = err;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PinkXP::content);

            const auto card = cardBounds();
            PinkXP::drawRaised (g, card, PinkXP::face);

            // Hard 2px warning accent frame
            const auto warnCol = PinkXP::Craft::readableAccentOn (juce::Colour (0xFFFF6B6B), PinkXP::face, 4.0f);
            g.setColour (warnCol);
            g.drawRect (card, 2);

            // Header bar
            auto inner = card.reduced (2);
            const auto hdr = inner.removeFromTop (28);
            g.setColour (warnCol.withAlpha (0.20f));
            g.fillRect (hdr);
            g.setColour (warnCol);
            g.fillRect (hdr.getX(), hdr.getBottom() - 1, hdr.getWidth(), 1);

            const auto badge = juce::Rectangle<int> (hdr.getX() + 10, hdr.getY() + 5, 18, 18);
            g.setColour (warnCol);
            g.fillRect (badge);
            g.setColour (PinkXP::readableInkOn (warnCol));
            g.setFont (PinkXP::getNoteFont (12.0f));
            g.drawText ("!", badge, juce::Justification::centred, false);

            const auto faceInk = PinkXP::readableInkOn (PinkXP::face);
            g.setColour (faceInk);
            g.setFont (PinkXP::getNoteFont (13.0f));
            g.drawText (y2k::tr ("Unable to Connect to Online Skin Store"),
                        badge.getRight() + 8, hdr.getY(),
                        hdr.getRight() - badge.getRight() - 16, hdr.getHeight(),
                        juce::Justification::centredLeft, true);

            // Body explanation
            auto body = inner.reduced (14, 10);
            body.removeFromBottom (38); // space for 3 buttons
            const auto detailR = body.removeFromBottom (26);
            body.removeFromBottom (8);

            g.setColour (faceInk.withAlpha (0.90f));
            g.setFont (PinkXP::getNoteFont (12.0f));
            g.drawFittedText (
                y2k::tr ("Online skin catalog (skins.webamp.org) is currently unreachable.\nThis may be caused by network issues, firewall, or regional/IP access restrictions. Check your network/proxy, or use cached / local .wsz skins below."),
                body, juce::Justification::topLeft, 4, 0.88f);

            // Sunken technical detail strip
            PinkXP::drawSunken (g, detailR, PinkXP::content);
            const auto detailInk = PinkXP::readableInkOn (PinkXP::content);
            g.setColour (detailInk.withAlpha (0.80f));
            g.setFont (PinkXP::getNoteFont (11.0f));
            const auto detailText = errorReason_.isNotEmpty()
                                        ? y2k::trf ("Reason: {0}", y2k::tr (errorReason_))
                                        : y2k::tr ("Reason: Connection timed out or blocked");
            g.drawText (detailText, detailR.reduced (8, 0), juce::Justification::centredLeft, true);
        }

        void resized() override
        {
            const auto card = cardBounds();
            auto btnRow = card.reduced (14, 12).removeFromBottom (28);
            const int gap = 8;
            const int avail = btnRow.getWidth() - gap * 2;
            const int w1 = juce::jmin (148, avail / 3);
            const int w2 = juce::jmin (154, (avail - w1) / 2);
            const int w3 = juce::jmin (150, avail - w1 - w2);
            const int totalW = w1 + w2 + w3 + gap * 2;
            int x = btnRow.getCentreX() - totalW / 2;
            retryBtn_.setBounds  (x, btnRow.getY(), w1, btnRow.getHeight()); x += w1 + gap;
            localBtn_.setBounds  (x, btnRow.getY(), w2, btnRow.getHeight()); x += w2 + gap;
            importBtn_.setBounds (x, btnRow.getY(), w3, btnRow.getHeight());
        }

    private:
        juce::Rectangle<int> cardBounds() const noexcept
        {
            const int w = juce::jlimit (360, 540, getWidth() - 32);
            const int h = juce::jlimit (178, 196, getHeight() - 28);
            return { (getWidth() - w) / 2, (getHeight() - h) / 2, w, h };
        }

        juce::String     errorReason_;
        juce::TextButton retryBtn_;
        juce::TextButton localBtn_;
        juce::TextButton importBtn_;
    };
}

// ============================================================================
// BrowserContent (borderless PinkXP themed chrome + live theme/i18n sync)
// ============================================================================
class WinampSkinBrowserWindow::BrowserContent final : public juce::Component,
                                                      private juce::TextEditor::Listener
{
public:
    BrowserContent (WinampSkinBrowserWindow& owner,
                    WinampSkinMuseumClient& sharedClient,
                    Callbacks callbacks)
        : owner_ (owner),
          client_ (sharedClient),
          callbacks_ (std::move (callbacks)),
          resizeCorner_ (&owner, owner.getConstrainer())
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        setLookAndFeel (&getPinkXPLookAndFeel());

        auto prepBtn = [] (juce::TextButton& b, const juce::String& rawEnText)
        {
            b.setButtonText (rawEnText); // PinkXPLookAndFeel translates lazily via y2k::tr
            b.setWantsKeyboardFocus (false);
            b.setMouseClickGrabsKeyboardFocus (false);
        };

        // Titlebar close button (iconFont so 'x' stays crisp across languages)
        closeBtn_.setButtonText ("x");
        closeBtn_.getProperties().set ("y2k.iconFont", true);
        closeBtn_.setWantsKeyboardFocus (false);
        closeBtn_.onClick = [this] { owner_.closeButtonPressed(); };
        addAndMakeVisible (closeBtn_);

        // Top mode & action bar
        prepBtn (tabMuseumBtn_, "Museum Online");
        tabMuseumBtn_.onClick = [this] { switchMode (Mode::museum); };
        addAndMakeVisible (tabMuseumBtn_);

        prepBtn (tabLocalBtn_, "Local Cache");
        tabLocalBtn_.onClick = [this] { switchMode (Mode::local); };
        addAndMakeVisible (tabLocalBtn_);

        prepBtn (randomBtn_, "Random Skin");
        randomBtn_.onClick = [this] { triggerRandomSkin(); };
        addAndMakeVisible (randomBtn_);

        prepBtn (importBtn_, "Import .wsz");
        importBtn_.onClick = [this] { triggerImportLocal(); };
        addAndMakeVisible (importBtn_);

        prepBtn (resetBtn_, "Built-in");
        resetBtn_.onClick = [this]
        {
            if (callbacks_.onResetBuiltInSkin)
                callbacks_.onResetBuiltInSkin();
            setStatus (y2k::tr ("Switched to built-in iisaac Y2K Classic skin."));
        };
        addAndMakeVisible (resetBtn_);

        // Search input (uses isolated font pass-through LnF for crisp CJK typing)
        searchBox_.setLookAndFeel (&searchEditorLnf_);
        searchBox_.addListener (this);
        addAndMakeVisible (searchBox_);

        prepBtn (searchBtn_, "Search");
        searchBtn_.onClick = [this] { runSearch (searchBox_.getText()); };
        addAndMakeVisible (searchBtn_);

        prepBtn (skinMaskBtn_, "Shaped Cutout");
        skinMaskBtn_.setClickingTogglesState (true);
        skinMaskBtn_.setToggleState (callbacks_.initialSkinMaskEnabled, juce::dontSendNotification);
        skinMaskBtn_.setTooltip (y2k::tr ("Apply region.txt non-rectangular cutout mask from custom .wsz skins."));
        skinMaskBtn_.onClick = [this]
        {
            const bool enabled = skinMaskBtn_.getToggleState();
            if (callbacks_.onSetSkinMaskEnabled)
                callbacks_.onSetSkinMaskEnabled (enabled);
            setStatus (y2k::tr (enabled ? "Shaped skin cutout: ON" : "Shaped skin cutout: OFF"));
        };
        addAndMakeVisible (skinMaskBtn_);

        // Quick curated Y2K / retro tag chips (all pure search keywords, zero i18n key collisions)
        static const char* kQuickTags[] = {
            "anime", "cyber", "pink", "y2k", "matrix", "gameboy", "goth", "win95", "sony", "pixel"
        };
        for (const char* tag : kQuickTags)
        {
            auto btn = std::make_unique<juce::TextButton>();
            prepBtn (*btn, tag);
            const juce::String q (tag);
            btn->onClick = [this, q]
            {
                searchBox_.setText (q, juce::dontSendNotification);
                runSearch (q);
            };
            addAndMakeVisible (*btn);
            tagButtons_.push_back (std::move (btn));
        }

        // Scrollable card grid
        grid_.onCardClicked = [this] (const MuseumSkinInfo& info) { applySelectedSkin (info); };
        grid_.onCardDeleteClicked = [this] (const MuseumSkinInfo& info) { deleteLocalCachedSkin (info); };
        viewport_.setViewedComponent (&grid_, false);
        viewport_.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport_);

        // Offline / network error overlay panel (shown over viewport when online fetch fails)
        errorPanel_.onRetry          = [this] { loadCurrentModePage(); };
        errorPanel_.onOpenLocalCache = [this] { switchMode (Mode::local); };
        errorPanel_.onImportLocal    = [this] { triggerImportLocal(); };
        errorPanel_.setVisible (false);
        addChildComponent (errorPanel_);

        // Footer controls
        prepBtn (openCacheDirBtn_, "Open Cache Folder");
        openCacheDirBtn_.onClick = [this]
        {
            const auto dir = getWinampSkinsDir();
            dir.createDirectory();
            dir.revealToUser();
        };
        addChildComponent (openCacheDirBtn_);

        prepBtn (prevBtn_, "< Prev");
        prevBtn_.onClick = [this]
        {
            if (pageIndex_ > 0)
            {
                --pageIndex_;
                loadCurrentModePage();
            }
        };
        addAndMakeVisible (prevBtn_);

        prepBtn (nextBtn_, "Next >");
        nextBtn_.onClick = [this]
        {
            ++pageIndex_;
            loadCurrentModePage();
        };
        addAndMakeVisible (nextBtn_);

        statusLabel_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (statusLabel_);

        addAndMakeVisible (resizeCorner_);

        // Subscribe to live Y2Kmeter Theme / Skin & Language changes!
        themeToken_ = PinkXP::subscribeThemeChanged ([this]
        {
            applyThemeStyling();
            repaint();
        });
        langToken_ = y2k::i18n::subscribe ([this]
        {
            applyThemeStyling();
            repaint();
        });

        applyThemeStyling();
        switchMode (Mode::museum);
    }

    ~BrowserContent() override
    {
        if (themeToken_ >= 0)
        {
            PinkXP::unsubscribeThemeChanged (themeToken_);
            themeToken_ = -1;
        }
        if (langToken_ >= 0)
        {
            y2k::i18n::unsubscribe (langToken_);
            langToken_ = -1;
        }
        searchBox_.removeListener (this);
        searchBox_.setLookAndFeel (nullptr);
        setLookAndFeel (nullptr);
    }

    void refreshLocalTabIfActive()
    {
        if (mode_ == Mode::local)
            loadCurrentModePage();
    }

    void setSkinMaskEnabled (bool enabled)
    {
        skinMaskBtn_.setToggleState (enabled, juce::dontSendNotification);
        skinMaskBtn_.repaint();
    }

    void simulateNetworkErrorForTest (const juce::String& errorMessage)
    {
        client_.cancelPendingJobs();
        mode_ = Mode::museum;
        updateTabToggleStates();
        MuseumPageResult failRes;
        failRes.ok    = false;
        failRes.error = errorMessage;
        handlePageResult (std::move (failRes));
    }

    void switchToLocalTabForTest()
    {
        switchMode (Mode::local);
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

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (titleBarRect_.contains (e.getPosition()) && ! closeBtn_.getBounds().contains (e.getPosition()))
        {
            draggingTitle_ = true;
            dragStartScreen_ = e.getScreenPosition();
            dragStartWinPos_ = owner_.getPosition();
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (draggingTitle_)
        {
            const auto delta = e.getScreenPosition() - dragStartScreen_;
            owner_.setTopLeftPosition (dragStartWinPos_ + delta);
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        draggingTitle_ = false;
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds();
        // 1) Y2Kmeter themed outer window chassis (adapts to all 12+ themes & 6 visual skins)
        PinkXP::drawRaised (g, bounds, PinkXP::face);

        // 2) Authentic PinkXP titlebar (same look as main window & modules)
        if (! titleBarRect_.isEmpty())
        {
            PinkXP::drawPinkTitleBar (g, titleBarRect_, "Winamp Skin Store (skins.webamp.org)", 11.0f);
            g.setColour (PinkXP::titleBarDividerColour());
            g.fillRect (titleBarRect_.getX(), titleBarRect_.getBottom(), titleBarRect_.getWidth(), 1);
        }

        // 3) Subtle divider lines framing the grid viewport
        const auto divCol = PinkXP::skinHairlineOn (PinkXP::face, 0.35f);
        g.setColour (divCol);
        const int topDivY = viewport_.getY() - 2;
        const int botDivY = viewport_.getBottom() + 1;
        g.fillRect (4, topDivY, getWidth() - 8, 1);
        g.fillRect (4, botDivY, getWidth() - 8, 1);

        // 4) Sunken frame around grid viewport
        PinkXP::drawSunken (g, viewport_.getBounds().expanded (1), PinkXP::content);
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (3);

        // Titlebar row (custom draggable PinkXP bar)
        titleBarRect_ = b.removeFromTop (kTitleBarH);
        const int cbSize = 18;
        closeBtn_.setBounds (titleBarRect_.getRight() - cbSize - 3,
                             titleBarRect_.getY() + (kTitleBarH - cbSize) / 2,
                             cbSize, cbSize);

        b.removeFromTop (4);

        // Row 1: Tabs + Quick Actions
        auto row1 = b.removeFromTop (32).reduced (6, 3);
        tabMuseumBtn_.setBounds (row1.removeFromLeft (118));
        row1.removeFromLeft (6);
        tabLocalBtn_.setBounds (row1.removeFromLeft (104));
        row1.removeFromLeft (10);
        resetBtn_.setBounds (row1.removeFromRight (78));
        row1.removeFromRight (6);
        importBtn_.setBounds (row1.removeFromRight (96));
        row1.removeFromRight (6);
        randomBtn_.setBounds (row1.removeFromRight (102));

        // Row 2: Search input + Search button + Shaped Skin Cutout toggle
        auto row2 = b.removeFromTop (30).reduced (6, 2);
        skinMaskBtn_.setBounds (row2.removeFromRight (126));
        row2.removeFromRight (6);
        searchBtn_.setBounds (row2.removeFromRight (84));
        row2.removeFromRight (6);
        searchBox_.setBounds (row2);

        // Row 3: Quick tag chips
        auto row3 = b.removeFromTop (28).reduced (6, 3);
        for (auto& tb : tagButtons_)
        {
            const int tw = juce::jmax (48, tb->getButtonText().length() * 8 + 16);
            if (row3.getWidth() >= tw)
            {
                tb->setVisible (true);
                tb->setBounds (row3.removeFromLeft (tw));
                row3.removeFromLeft (5);
            }
            else
            {
                tb->setVisible (false);
            }
        }

        b.removeFromTop (4);

        // Footer bar
        auto footer = b.removeFromBottom (34).reduced (6, 4);
        resizeCorner_.setBounds (getWidth() - 16, getHeight() - 16, 14, 14);
        footer.removeFromRight (14); // clearance for resize grip
        if (mode_ == Mode::local)
        {
            openCacheDirBtn_.setBounds (footer.removeFromRight (138));
            footer.removeFromRight (10);
        }
        else
        {
            nextBtn_.setBounds (footer.removeFromRight (84));
            footer.removeFromRight (6);
            prevBtn_.setBounds (footer.removeFromRight (84));
            footer.removeFromRight (10);
        }
        statusLabel_.setBounds (footer);

        // Grid viewport & offline error overlay
        const auto gridArea = b.reduced (6, 2);
        viewport_.setBounds (gridArea);
        errorPanel_.setBounds (gridArea);
        grid_.updateGridSize (juce::jmax (200, viewport_.getWidth() - viewport_.getScrollBarThickness()));
    }

private:
    enum class Mode { museum, search, local };

    void applyThemeStyling()
    {
        owner_.setBackgroundColour (PinkXP::face);
        styleThemedSearchBox (searchBox_);

        const auto faceInk = PinkXP::readableInkOn (PinkXP::face);
        statusLabel_.setFont (PinkXP::getNoteFont (11.5f));
        statusLabel_.setColour (juce::Label::textColourId, faceInk);
        skinMaskBtn_.setTooltip (y2k::tr ("Apply region.txt non-rectangular cutout mask from custom .wsz skins."));

        // Repaint all children so PinkXPLookAndFeel picks up latest theme & skin
        for (int i = 0; i < getNumChildComponents(); ++i)
            if (auto* c = getChildComponent (i))
                c->repaint();
        grid_.repaint();
        errorPanel_.repaint();
    }

    void textEditorReturnKeyPressed (juce::TextEditor&) override
    {
        runSearch (searchBox_.getText());
    }

    void textEditorEscapeKeyPressed (juce::TextEditor&) override
    {
        owner_.closeButtonPressed();
    }

    void setStatus (const juce::String& text)
    {
        statusLabel_.setText (text, juce::dontSendNotification);
    }

    void updateTabToggleStates()
    {
        const bool isLocal = (mode_ == Mode::local);
        tabMuseumBtn_.setToggleState (! isLocal, juce::dontSendNotification);
        tabLocalBtn_.setToggleState  (isLocal, juce::dontSendNotification);
        grid_.setShowDeleteButton    (isLocal);
        openCacheDirBtn_.setVisible  (isLocal);
        prevBtn_.setVisible          (! isLocal);
        nextBtn_.setVisible          (! isLocal);
        prevBtn_.setEnabled          (! isLocal && pageIndex_ > 0);
        nextBtn_.setEnabled          (! isLocal && hasMorePages_);
        resized();
    }

    void switchMode (Mode newMode)
    {
        mode_ = newMode;
        pageIndex_ = 0;
        hasMorePages_ = (newMode != Mode::local);
        updateTabToggleStates();
        loadCurrentModePage();
    }

    void runSearch (const juce::String& q)
    {
        const auto trimmed = q.trim();
        if (trimmed.isEmpty())
        {
            switchMode (Mode::museum);
            return;
        }
        activeQuery_ = trimmed;
        mode_ = Mode::search;
        pageIndex_ = 0;
        hasMorePages_ = true;
        updateTabToggleStates();
        loadCurrentModePage();
    }

    void loadCurrentModePage()
    {
        client_.cancelPendingJobs();
        viewport_.setViewPosition (0, 0);
        errorPanel_.setVisible (false);

        if (mode_ == Mode::local)
        {
            auto localList = WinampSkinMuseumClient::listLocalCachedSkins();
            hasMorePages_ = false;
            updateTabToggleStates();
            grid_.setItems (localList);
            setStatus (y2k::trf ("Local cache: {0} skin(s) | Click X on a card to delete, or drag .wsz onto Winamp",
                                 juce::String ((int) localList.size())));
            for (const auto& s : localList)
            {
                juce::Component::SafePointer<BrowserContent> safe (this);
                client_.fetchThumbnailAsync (s, [safe] (juce::String md5, juce::Image img)
                {
                    if (auto* self = safe.getComponent())
                        self->grid_.setThumbnail (md5, img);
                });
            }
            return;
        }

        const int offset = pageIndex_ * kPageSize;
        juce::Component::SafePointer<BrowserContent> safe (this);

        if (mode_ == Mode::museum)
        {
            setStatus (y2k::tr ("Fetching curated skins from Winamp Skin Museum (skins.webamp.org)..."));
            client_.fetchMuseumPageAsync (kPageSize, offset, [safe] (MuseumPageResult res)
            {
                if (auto* self = safe.getComponent())
                    self->handlePageResult (std::move (res));
            });
        }
        else
        {
            setStatus (y2k::trf ("Searching \"{0}\" on Winamp Skin Museum...", activeQuery_));
            client_.searchSkinsAsync (activeQuery_, kPageSize, offset, [safe] (MuseumPageResult res)
            {
                if (auto* self = safe.getComponent())
                    self->handlePageResult (std::move (res));
            });
        }
    }

    void handlePageResult (MuseumPageResult res)
    {
        if (! res.ok)
        {
            hasMorePages_ = false;
            grid_.setItems ({});
            errorPanel_.setErrorReason (res.error);
            errorPanel_.setVisible (true);
            errorPanel_.toFront (false);
            updateTabToggleStates();
            setStatus (y2k::trf ("Online skin fetch failed: {0}", y2k::tr (res.error)));
            return;
        }

        errorPanel_.setVisible (false);
        hasMorePages_ = ((int) res.skins.size() >= kPageSize - 3);
        updateTabToggleStates();
        grid_.setItems (res.skins);

        if (mode_ == Mode::museum)
        {
            setStatus (y2k::trf ("Winamp Skin Museum ({0} skins) | Page {1} | Click any skin to apply",
                                 juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
        }
        else
        {
            setStatus (y2k::trf ("Search \"{0}\": {1} result(s) | Page {2} | Click to apply",
                                 activeQuery_, juce::String ((int) res.skins.size()), juce::String (pageIndex_ + 1)));
        }

        juce::Component::SafePointer<BrowserContent> safe (this);
        for (const auto& s : res.skins)
        {
            client_.fetchThumbnailAsync (s, [safe] (juce::String md5, juce::Image img)
            {
                if (auto* self = safe.getComponent())
                    self->grid_.setThumbnail (md5, img);
            });
        }
    }

    void deleteLocalCachedSkin (const MuseumSkinInfo& info)
    {
        const auto deletedFile = info.localFile;
        if (! WinampSkinMuseumClient::deleteCachedSkin (info))
        {
            setStatus (y2k::trf ("Failed to delete cached skin: {0}", info.displayName));
            return;
        }

        if (callbacks_.onSkinDeleted)
            callbacks_.onSkinDeleted (deletedFile);

        loadCurrentModePage();
        setStatus (y2k::trf ("Deleted cached skin: {0}", info.displayName));
    }

    void applySelectedSkin (const MuseumSkinInfo& info)
    {
        grid_.setActiveDownloadingMd5 (info.md5);
        setStatus (y2k::trf ("Downloading skin: {0}...", info.displayName));

        juce::Component::SafePointer<BrowserContent> safe (this);
        client_.downloadSkinAsync (info, [safe, info] (bool ok, juce::File localFile, juce::String err)
        {
            auto* self = safe.getComponent();
            if (self == nullptr)
                return;

            self->grid_.setActiveDownloadingMd5 ({});
            if (! ok || ! localFile.existsAsFile())
            {
                self->setStatus (y2k::trf ("Download failed: {0}", y2k::tr (err)));
                return;
            }

            self->grid_.markCached (info.md5, localFile);
            if (self->callbacks_.onApplySkinFile)
                self->callbacks_.onApplySkinFile (localFile, info.displayName);
            self->setStatus (y2k::trf ("Applied skin: {0}", info.displayName));
        });
    }

    void triggerRandomSkin()
    {
        randomBtn_.setEnabled (false);
        setStatus (y2k::tr ("Rolling a random skin from Winamp Skin Museum..."));

        juce::Component::SafePointer<BrowserContent> safe (this);
        client_.fetchRandomSkinAsync ([safe] (bool ok, MuseumSkinInfo info, juce::File localFile, juce::String err)
        {
            auto* self = safe.getComponent();
            if (self == nullptr)
                return;

            self->randomBtn_.setEnabled (true);
            if (! ok || ! localFile.existsAsFile())
            {
                self->setStatus (y2k::trf ("Random skin failed: {0}", y2k::tr (err)));
                return;
            }

            if (self->callbacks_.onApplySkinFile)
                self->callbacks_.onApplySkinFile (localFile, info.displayName);
            self->setStatus (y2k::trf ("Random skin applied: {0}", info.displayName));
            if (self->mode_ == Mode::local)
                self->loadCurrentModePage();
        });
    }

    void triggerImportLocal()
    {
        // Temporarily drop AlwaysOnTop so the OS file dialog is never occluded behind this window
        owner_.setAlwaysOnTop (false);
        fileChooser_ = std::make_unique<juce::FileChooser> (
            y2k::tr ("Import Classic Winamp Skin (.wsz / .zip)"),
            juce::File::getSpecialLocation (juce::File::userDesktopDirectory),
            "*.wsz;*.zip");

        juce::Component::SafePointer<BrowserContent> safe (this);
        fileChooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                   [safe] (const juce::FileChooser& fc)
                                   {
                                       auto* self = safe.getComponent();
                                       if (self == nullptr)
                                           return;
                                       self->owner_.setAlwaysOnTop (true);
                                       const auto chosen = fc.getResult();
                                       if (! chosen.existsAsFile())
                                           return;

                                       const auto cached = WinampSkinMuseumClient::importLocalSkinToCache (chosen);
                                       const auto dispName = formatSkinDisplayName (cached.getFileName());
                                       if (self->callbacks_.onApplySkinFile)
                                           self->callbacks_.onApplySkinFile (cached, dispName);
                                       self->setStatus (y2k::trf ("Imported & applied: {0}", dispName));
                                       if (self->mode_ == Mode::local)
                                           self->loadCurrentModePage();
                                   });
    }

    WinampSkinBrowserWindow& owner_;
    WinampSkinMuseumClient&  client_;
    Callbacks                callbacks_;
    SearchEditorLookAndFeel  searchEditorLnf_;

    juce::Rectangle<int> titleBarRect_;
    bool                 draggingTitle_ = false;
    juce::Point<int>     dragStartScreen_;
    juce::Point<int>     dragStartWinPos_;

    juce::TextButton closeBtn_;
    juce::TextButton tabMuseumBtn_;
    juce::TextButton tabLocalBtn_;
    juce::TextButton randomBtn_;
    juce::TextButton importBtn_;
    juce::TextButton resetBtn_;

    juce::TextEditor searchBox_;
    juce::TextButton searchBtn_;
    juce::TextButton skinMaskBtn_;
    std::vector<std::unique_ptr<juce::TextButton>> tagButtons_;

    juce::Viewport    viewport_;
    SkinCardGrid      grid_;
    NetworkErrorPanel errorPanel_;

    juce::Label        statusLabel_;
    juce::TextButton   openCacheDirBtn_;
    juce::TextButton   prevBtn_;
    juce::TextButton   nextBtn_;
    ThemedResizeCorner resizeCorner_;

    Mode         mode_ = Mode::museum;
    juce::String activeQuery_;
    int          pageIndex_ = 0;
    bool         hasMorePages_ = true;

    int themeToken_ = -1;
    int langToken_  = -1;

    std::unique_ptr<juce::FileChooser> fileChooser_;
};

// ============================================================================
// WinampSkinBrowserWindow
// ============================================================================
WinampSkinBrowserWindow::WinampSkinBrowserWindow (WinampSkinMuseumClient& sharedClient,
                                                  juce::Rectangle<int> anchorScreenBounds,
                                                  Callbacks callbacks)
    : juce::DocumentWindow (y2k::tr ("Winamp Skin Store (skins.webamp.org)"),
                            PinkXP::face,
                            0,
                            false /*addToDesktop*/),
      client_ (sharedClient),
      callbacks_ (callbacks)
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (true, false);
    setResizeLimits (560, 420, 1400, 1000);
    setDropShadowEnabled (false);
    setOpaque (true);
    setAlwaysOnTop (true);

    auto* content = new BrowserContent (*this, client_, callbacks);
    setContentOwned (content, false);

    const int w = 720;
    const int h = 560;
    auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = ! anchorScreenBounds.isEmpty()
                           ? displays.getDisplayForRect (anchorScreenBounds)
                           : displays.getPrimaryDisplay();
    const auto area = (disp != nullptr && ! disp->userArea.isEmpty())
                          ? disp->userArea
                          : juce::Rectangle<int> (0, 0, 1280, 720);
    setBounds (area.getCentreX() - w / 2,
               area.getCentreY() - h / 2,
               w, h);

    addToDesktop();
   #if JUCE_WINDOWS
    // Critical: force Software/GDI rendering on secondary Windows peer (matching CloseActionDialog.h)
    // to eliminate JUCE 8 Direct2D / OpenGL teardown deadlocks on window close.
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif
    setVisible (true);
    toFront (true);
}

WinampSkinBrowserWindow::~WinampSkinBrowserWindow()
{
    // Non-blocking cancel of any pending page/thumbnail jobs before tearing down UI
    client_.cancelPendingJobs();
    clearContentComponent();
    removeFromDesktop();
}

void WinampSkinBrowserWindow::closeButtonPressed()
{
    if (closing_)
        return;
    closing_ = true;

    // 1) Immediately abort any in-flight HTTP sockets (0ms non-blocking!)
    client_.cancelPendingJobs();
    // 2) Hide immediately for zero perceived latency
    setVisible (false);
    // 3) Notify owner to destroy asynchronously after current mouse event completes
    auto cb = std::move (callbacks_.onWindowClosed);
    if (cb)
        cb();
}

void WinampSkinBrowserWindow::refreshLocalTabIfActive()
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->refreshLocalTabIfActive();
}

void WinampSkinBrowserWindow::setSkinMaskEnabled (bool enabled)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->setSkinMaskEnabled (enabled);
}

void WinampSkinBrowserWindow::simulateNetworkErrorForTest (const juce::String& errorMessage)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->simulateNetworkErrorForTest (errorMessage);
}

void WinampSkinBrowserWindow::switchToLocalTabForTest()
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->switchToLocalTabForTest();
}

} // namespace y2k::winamp
