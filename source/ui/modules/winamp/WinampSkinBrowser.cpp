#include "source/ui/LiquidGlass.h"
#include "source/ui/modules/winamp/WinampSkinBrowser.h"
#include "source/ui/SingleMonitorPopupGuard.h"

#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/SkinCraft.h"

#include <cmath>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace y2k::winamp
{

namespace
{
    constexpr int kPageSize   = 24;
    constexpr int kCardGap    = 8;
    constexpr int kCardW      = 196;
    constexpr int kCardH      = 154;
    constexpr int kTitleBarH  = 24;

    // Minimal TextEditor-only LookAndFeel:
    //   Only blocks getTypefaceForFont so PinkXP's ASCII bitmap typeface never garbles
    //   CJK/Latin input inside JUCE 8 DirectWrite TextEditor; draws themed outline.
    class SearchEditorLookAndFeel final : public PinkXPLookAndFeel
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

    void styleThemedSearchBox (juce::TextEditor& ed, const juce::String& placeholderEn)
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
        ed.setTextToShowWhenEmpty (y2k::tr (placeholderEn), fg.withAlpha (0.48f));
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
            if (md5.isEmpty())
                return;
            if (img.isValid())
            {
                ThumbCacheEntry entry;
                entry.raw = img;
                thumbs_[md5] = std::move (entry);
                failedThumbs_.erase (md5);
            }
            else
            {
                failedThumbs_.insert (md5);
            }
            repaintCardsMatchingMd5 (md5);
        }

        void markThumbnailFailed (const juce::String& md5)
        {
            if (md5.isEmpty())
                return;
            failedThumbs_.insert (md5);
            repaintCardsMatchingMd5 (md5);
        }

        bool hasValidThumbnail (const juce::String& md5) const
        {
            if (md5.isEmpty())
                return false;
            const auto it = thumbs_.find (md5);
            return it != thumbs_.end() && it->second.raw.isValid();
        }

        void clearFailedThumbnails()
        {
            if (! failedThumbs_.empty())
            {
                failedThumbs_.clear();
                repaint();
            }
        }

        bool hasSameSkinOrder (const std::vector<MuseumSkinInfo>& other) const
        {
            if (items_.size() != other.size())
                return false;
            for (size_t i = 0; i < items_.size(); ++i)
                if (items_[i].md5 != other[i].md5)
                    return false;
            return true;
        }

        void updateItemsInPlace (const std::vector<MuseumSkinInfo>& updated)
        {
            if (items_.size() != updated.size())
            {
                setItems (updated);
                return;
            }
            bool visualChanged = false;
            for (size_t i = 0; i < items_.size(); ++i)
            {
                auto& dst = items_[i];
                const auto& src = updated[i];
                if (dst.displayName != src.displayName
                    || dst.fileSizeBytes != src.fileSizeBytes
                    || (dst.localFile == juce::File()) != (src.localFile == juce::File()))
                {
                    visualChanged = true;
                }
                const auto prevLocal = dst.localFile;
                dst = src;
                if (dst.localFile == juce::File() && prevLocal != juce::File())
                    dst.localFile = prevLocal;
            }
            if (visualChanged)
                repaint();
        }

        void setDownloadProgress (const juce::String& md5, float progress01)
        {
            if (md5.isEmpty())
                return;
            activeDownloads_[md5] = progress01;
            repaintCardsMatchingMd5 (md5);
        }

        void clearDownloadProgress (const juce::String& md5)
        {
            if (md5.isEmpty())
                return;
            if (activeDownloads_.erase (md5) > 0)
                repaintCardsMatchingMd5 (md5);
        }

        bool isDownloading (const juce::String& md5) const
        {
            return md5.isNotEmpty()
                && activeDownloads_.find (md5) != activeDownloads_.end();
        }

        int getActiveDownloadCount() const noexcept
        {
            return (int) activeDownloads_.size();
        }

        void markCached (const juce::String& md5, const juce::File& file)
        {
            for (int i = 0; i < (int) items_.size(); ++i)
            {
                if (items_[(size_t) i].md5 == md5)
                {
                    items_[(size_t) i].localFile = file;
                    repaintCardIndex (i);
                }
            }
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
                                          ? y2k::tr ("No cached skins yet.\nDownload skins from Winamp Classic or WMP Freeform, or click 'Import Skin' / drag .wsz / .wmz files onto Winamp.")
                                          : y2k::tr ("No skins to display.");
                g.drawFittedText (emptyMsg, getLocalBounds().reduced (24),
                                  juce::Justification::centred, 3, 0.9f);
                return;
            }

            const auto clip = g.getClipBounds();
            if (clip.isEmpty())
                return;

            const int cardW      = juce::jmax (150, (getWidth() - kCardGap * (cols_ + 1)) / cols_);
            const int rowStride  = kCardH + kCardGap;
            const int totalRows  = ((int) items_.size() + cols_ - 1) / cols_;
            const int firstRow   = juce::jlimit (0, juce::jmax (0, totalRows - 1),
                                                 juce::jmax (0, clip.getY() - kCardGap) / rowStride);
            const int lastRow    = juce::jlimit (0, juce::jmax (0, totalRows - 1),
                                                 juce::jmax (0, clip.getBottom() - 1 - kCardGap) / rowStride);
            const int startIdx   = firstRow * cols_;
            const int endIdx     = juce::jmin ((int) items_.size(), (lastRow + 1) * cols_);
            const float dpi      = (float) g.getInternalContext().getPhysicalPixelScaleFactor();
            const bool is1xDpi   = (std::abs (dpi - 1.0f) <= 0.001f);

            const auto noteFont  = PinkXP::getNoteFont (11.5f);
            const auto badgeFont = PinkXP::getNoteFont (10.0f);
            const auto cardInk   = PinkXP::readableInkOn (PinkXP::btnFace);

            for (int i = startIdx; i < endIdx; ++i)
            {
                const int col = i % cols_;
                const int row = i / cols_;
                const juce::Rectangle<int> card (kCardGap + col * (cardW + kCardGap),
                                                 kCardGap + row * rowStride,
                                                 cardW, kCardH);
                if (! clip.intersects (card))
                    continue;

                const auto& item   = items_[(size_t) i];
                const bool hovered = (i == hoverIndex_);
                const auto dlIt    = activeDownloads_.find (item.md5);
                const bool loading = (dlIt != activeDownloads_.end());
                const float dlProgress = loading ? dlIt->second : -1.0f;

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
                else if (item.isSupporterDlc)
                {
                    // Hard 2px collector gold accent border for Supporter Pack DLC gift skins
                    const auto dlcBorder = (PinkXP::btnFace.getPerceivedBrightness() > 0.62f)
                                               ? juce::Colour (0xFFD48800)
                                               : juce::Colour (0xFFFFC440);
                    g.setColour (dlcBorder);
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

                auto itThumb = thumbs_.find (item.md5);
                if (itThumb != thumbs_.end() && itThumb->second.raw.isValid())
                {
                    auto& entry    = itThumb->second;
                    const auto& im = entry.raw;
                    const float sx = (float) imgBox.getWidth()  / (float) juce::jmax (1, im.getWidth());
                    const float sy = (float) imgBox.getHeight() / (float) juce::jmax (1, im.getHeight());
                    const float s  = juce::jmin (sx, sy);
                    const int dw   = juce::jmax (1, (int) std::round ((float) im.getWidth() * s));
                    const int dh   = juce::jmax (1, (int) std::round ((float) im.getHeight() * s));
                    const int dx   = imgBox.getX() + (imgBox.getWidth() - dw) / 2;
                    const int dy   = imgBox.getY() + (imgBox.getHeight() - dh) / 2;
                    if (is1xDpi)
                    {
                        if (im.getWidth() == dw && im.getHeight() == dh)
                        {
                            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                            g.drawImageAt (im, dx, dy);
                        }
                        else
                        {
                            if (! entry.scaled.isValid() || entry.scaledW != dw || entry.scaledH != dh)
                            {
                                entry.scaled = juce::Image (juce::Image::ARGB, dw, dh, true, juce::SoftwareImageType());
                                entry.scaledW = dw;
                                entry.scaledH = dh;
                                juce::Graphics sg (entry.scaled);
                                sg.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
                                sg.drawImage (im, 0, 0, dw, dh, 0, 0, im.getWidth(), im.getHeight());
                            }
                            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                            g.drawImageAt (entry.scaled, dx, dy);
                        }
                    }
                    else
                    {
                        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
                        g.drawImage (im, dx, dy, dw, dh, 0, 0, im.getWidth(), im.getHeight());
                    }
                }
                else if (failedThumbs_.find (item.md5) != failedThumbs_.end())
                {
                    // Clean Y2K pixel-retro placeholder when remote preview is unavailable
                    const auto inner = imgBox.reduced (6, 18);
                    g.setColour (juce::Colour (0xFF13172B));
                    g.fillRect (inner);
                    g.setColour (item.isWmpFreeform ? juce::Colour (0xFF00B89C).withAlpha (0.70f)
                                                    : PinkXP::sel.withAlpha (0.65f));
                    g.drawRect (inner, 1);

                    const juce::String extTag = item.isWmpFreeform ? ".WMZ" : ".WSZ";
                    g.setFont (PinkXP::getNoteFont (12.0f));
                    g.setColour (item.isWmpFreeform ? juce::Colour (0xFF00DFBE) : juce::Colour (0xFFDCE4FF));
                    g.drawText (extTag, inner.getX(), inner.getY() + 6, inner.getWidth(), 18,
                                juce::Justification::centred, false);

                    const juce::String sizeStr = formatCompactFileSize (item.fileSizeBytes);
                    const juce::String subTag  = (item.source == SkinCatalogSource::wmpArchive)
                                                     ? (sizeStr.isNotEmpty() ? (sizeStr + " | ARCHIVE") : juce::String ("WMP ARCHIVE"))
                                                     : (sizeStr.isNotEmpty() ? sizeStr : y2k::tr ("No preview"));
                    g.setFont (badgeFont);
                    g.setColour (juce::Colour (0xFF9AA4C8));
                    g.drawText (subTag, inner.getX() + 4, inner.getY() + 26, inner.getWidth() - 8, 16,
                                juce::Justification::centred, true);

                    g.setColour (juce::Colour (0xFF6F789E));
                    g.drawText (item.displayName, inner.getX() + 6, inner.getY() + 44, inner.getWidth() - 12, 16,
                                juce::Justification::centred, true);
                }
                else
                {
                    g.setColour (juce::Colour (0xFF8A90B0));
                    g.setFont (badgeFont);
                    g.drawText (y2k::tr ("Loading preview..."), imgBox, juce::Justification::centred, false);
                }

                // Left corner type badge: WMZ (freeform WMP), OSS (Pling), or SHAPED (classic region.txt cutout)
                int leftBadgeRight = imgBox.getX() + 3;
                if (item.isWmpFreeform)
                {
                    const juce::String typeTag = y2k::tr ("WMZ");
                    const auto typeBg = juce::Colour (0xFF00B89C);
                    const juce::Rectangle<int> typeBadge (imgBox.getX() + 3, imgBox.getY() + 3, 36, 15);
                    g.setColour (typeBg);
                    g.fillRect (typeBadge);
                    g.setColour (PinkXP::readableInkOn (typeBg));
                    g.setFont (badgeFont);
                    g.drawText (typeTag, typeBadge, juce::Justification::centred, false);
                    leftBadgeRight = typeBadge.getRight() + 3;
                }
                else if (item.source == SkinCatalogSource::plingOss)
                {
                    const juce::String typeTag = y2k::tr ("OSS");
                    const auto typeBg = juce::Colour (0xFF2B8AE2);
                    const int bw = juce::jmax (34, (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, typeTag)) + 8);
                    const juce::Rectangle<int> typeBadge (imgBox.getX() + 3, imgBox.getY() + 3, bw, 15);
                    g.setColour (typeBg);
                    g.fillRect (typeBadge);
                    g.setColour (PinkXP::readableInkOn (typeBg));
                    g.setFont (badgeFont);
                    g.drawText (typeTag, typeBadge, juce::Justification::centred, false);
                    leftBadgeRight = typeBadge.getRight() + 3;
                }
                else if (item.isShaped())
                {
                    const juce::String typeTag = y2k::tr ("SHAPED");
                    const auto typeBg = PinkXP::accent2;
                    const int bw = juce::jmax (40, (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, typeTag)) + 8);
                    const juce::Rectangle<int> typeBadge (imgBox.getX() + 3, imgBox.getY() + 3, bw, 15);
                    g.setColour (typeBg);
                    g.fillRect (typeBadge);
                    g.setColour (PinkXP::readableInkOn (typeBg));
                    g.setFont (badgeFont);
                    g.drawText (typeTag, typeBadge, juce::Justification::centred, false);
                    leftBadgeRight = typeBadge.getRight() + 3;
                }

                // Crisp Y2K size warning tag for >50 MB archives (e.g. Alienware Invader 58 MB)
                if (item.isLargeSkin())
                {
                    const juce::String szTag = formatCompactFileSize (item.fileSizeBytes);
                    if (szTag.isNotEmpty())
                    {
                        const int sw = juce::jmax (42, (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, szTag)) + 10);
                        const int sy = imgBox.getBottom() - 18 - (loading ? 6 : 0);
                        const juce::Rectangle<int> szBadge (imgBox.getX() + 3, sy, sw, 15);
                        const auto warnBg = juce::Colour (0xFFE89818);
                        g.setColour (warnBg);
                        g.fillRect (szBadge);
                        g.setColour (juce::Colour (0xFF141008));
                        g.drawRect (szBadge, 1);
                        g.setFont (badgeFont);
                        g.drawText (szTag, szBadge, juce::Justification::centred, false);
                    }
                }

                // Cached / Downloading / Supporter DLC corner tag OR crisp [x] Delete button in Local Cache tab
                // (Uses pre-indexed localFile != File() to guarantee ZERO filesystem syscalls during paint)
                const bool isCachedLocally = (item.localFile != juce::File());
                if (item.isSupporterDlc && ! loading)
                {
                    // Hard-edged Y2K cyber-gold corner badge with 4-point pixel star + hard magenta shadow
                    const juce::String dlcTag = y2k::tr ("DLC GIFT");
                    const auto dlcFont = PinkXP::getNoteFont (9.5f);
                    const int maxRightBadgeW = juce::jmax (56, imgBox.getRight() - 4 - leftBadgeRight);
                    const int textW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (dlcFont, dlcTag));
                    const int badgeW = juce::jmin (maxRightBadgeW, juce::jmax (66, textW + 26));
                    const juce::Rectangle<int> dlcBadge (imgBox.getRight() - badgeW - 4,
                                                         imgBox.getY() + 3,
                                                         badgeW, 16);

                    // Crisp 2px hard magenta shadow (no Gaussian blur)
                    g.setColour (juce::Colour (0xFFF0508A));
                    g.fillRect (dlcBadge.translated (2, 2));

                    // Warm cyber-gold fill + 1px crisp obsidian border
                    g.setColour (juce::Colour (0xFFFFC440));
                    g.fillRect (dlcBadge);
                    g.setColour (juce::Colour (0xFF0A0614));
                    g.drawRect (dlcBadge, 1);

                    // Crisp geometric 4-point star vector icon (zero font/emoji tofu risk)
                    const float scx = (float) dlcBadge.getX() + 8.0f;
                    const float scy = (float) dlcBadge.getCentreY();
                    juce::Path star;
                    star.startNewSubPath (scx, scy - 4.5f);
                    star.lineTo (scx + 1.4f, scy - 1.4f);
                    star.lineTo (scx + 4.5f, scy);
                    star.lineTo (scx + 1.4f, scy + 1.4f);
                    star.lineTo (scx, scy + 4.5f);
                    star.lineTo (scx - 1.4f, scy + 1.4f);
                    star.lineTo (scx - 4.5f, scy);
                    star.lineTo (scx - 1.4f, scy - 1.4f);
                    star.closeSubPath();
                    g.setColour (juce::Colour (0xFFD41E6C));
                    g.fillPath (star);

                    // High-contrast obsidian text beside star (extra horizontal headroom for wide Neon/Orbitron glyphs)
                    const auto textBox = dlcBadge.withTrimmedLeft (15).withTrimmedRight (4);
                    g.setColour (juce::Colour (0xFF12081A));
                    g.setFont (dlcFont);
                    g.drawText (dlcTag, textBox, juce::Justification::centred, false);
                }
                else if (showDeleteButton_ && isCachedLocally && ! loading)
                {
                    const auto delRect = deleteButtonRectForImgBox (imgBox);
                    const bool delHot  = (i == hoverDeleteIndex_);
                    if (PinkXP::Millennium::enabled())
                        PinkXP::Millennium::drawKey (g, delRect, delHot ? juce::Colour (0xFFD93848) : PinkXP::btnFace,
                                                     PinkXP::Millennium::Relief::raised);
                    else if (delHot)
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
                    if (PinkXP::Millennium::enabled())
                        PinkXP::Millennium::drawGlyph (g, delRect.reduced (3), PinkXP::Millennium::Glyph::close, xCol, xCol);
                    else
                    {
                        const auto xr = delRect.toFloat().reduced (5.0f);
                        g.setColour (xCol);
                        g.drawLine (xr.getX(), xr.getY(), xr.getRight(), xr.getBottom(), delHot ? 1.8f : 1.4f);
                        g.drawLine (xr.getRight(), xr.getY(), xr.getX(), xr.getBottom(), delHot ? 1.8f : 1.4f);
                    }
                }
                else if (loading)
                {
                    const int maxRightBadgeW = juce::jmax (38, imgBox.getRight() - 3 - leftBadgeRight);
                    juce::String tag;
                    int tagW = 0;
                    if (dlProgress >= 0.0f)
                    {
                        const int pct = juce::jlimit (0, 100, (int) std::round (dlProgress * 100.0f));
                        const juce::String fullTag = y2k::tr ("DOWNLOADING") + " " + juce::String (pct) + "%";
                        const int fullW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, fullTag)) + 10;
                        if (fullW <= maxRightBadgeW)
                        {
                            tag  = fullTag;
                            tagW = fullW;
                        }
                        else
                        {
                            tag  = juce::String (pct) + "%";
                            tagW = juce::jmax (36, (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, tag)) + 10);
                        }
                    }
                    else
                    {
                        tag  = y2k::tr ("DOWNLOADING");
                        tagW = juce::jmin (maxRightBadgeW,
                                           juce::jmax (56, (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, tag)) + 10));
                    }

                    const auto tagBg = PinkXP::accent2;
                    const juce::Rectangle<int> badge (imgBox.getRight() - tagW - 3,
                                                      imgBox.getY() + 3,
                                                      tagW, 15);
                    g.setColour (tagBg);
                    g.fillRect (badge);
                    g.setColour (PinkXP::readableInkOn (tagBg));
                    g.setFont (badgeFont);
                    g.drawText (tag, badge, juce::Justification::centred, false);

                    // Hard-edged Y2K pixel progress bar flush at the bottom of the preview box
                    const juce::Rectangle<int> barTrack (imgBox.getX() + 1, imgBox.getBottom() - 6,
                                                         imgBox.getWidth() - 2, 5);
                    g.setColour (juce::Colour (0xFF0A0B14));
                    g.fillRect (barTrack);
                    g.setColour (PinkXP::skinHairlineOn (PinkXP::btnFace, 0.45f));
                    g.fillRect (barTrack.getX(), barTrack.getY(), barTrack.getWidth(), 1);
                    g.setColour (PinkXP::accent2);
                    if (dlProgress >= 0.0f)
                    {
                        const int fillW = juce::jlimit (2, barTrack.getWidth(),
                                                        (int) std::round ((float) barTrack.getWidth() * dlProgress));
                        g.fillRect (barTrack.getX(), barTrack.getY() + 1, fillW, barTrack.getHeight() - 1);
                    }
                    else
                    {
                        // Indeterminate / connecting: crisp 3-segment retro blocks
                        const int segW = juce::jmax (8, barTrack.getWidth() / 10);
                        for (int seg = 0; seg < 3; ++seg)
                        {
                            const int sx = barTrack.getX() + 2 + seg * (segW + 4);
                            if (sx + segW <= barTrack.getRight() - 2)
                                g.fillRect (sx, barTrack.getY() + 1, segW, barTrack.getHeight() - 1);
                        }
                    }
                }
                else if (isCachedLocally)
                {
                    const juce::String tag = y2k::tr ("LOCAL");
                    const auto tagBg = PinkXP::sel;
                    const int tagW = juce::jmax (44, (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, tag)) + 10);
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
                const int prevHover = hoverIndex_;
                const int prevDel   = hoverDeleteIndex_;
                hoverIndex_       = idx;
                hoverDeleteIndex_ = delIdx;
                setMouseCursor (idx >= 0 ? juce::MouseCursor::PointingHandCursor
                                         : juce::MouseCursor::NormalCursor);
                if (delIdx >= 0)
                {
                    setTooltip (y2k::help::make ("Delete Cached Skin", "Delete cached skin from local disk"));
                }
                else if (idx >= 0 && idx < (int) items_.size())
                {
                    const auto& hoveredItem = items_[(size_t) idx];
                    const bool isCached = (hoveredItem.localFile != juce::File());
                    if (hoveredItem.isSupporterDlc)
                        setTooltip (y2k::help::make ("Supporter DLC Gift Skin",
                                                     "Gifted for supporting the Y2K Meter Supporter Pack DLC. Click to apply immediately."));
                    else if (showDeleteButton_)
                        setTooltip (y2k::help::make ("Apply Cached Skin",
                                                     "Click to apply this cached skin. Click X in the top-right corner to delete it from disk."));
                    else if (isCached)
                        setTooltip (y2k::help::make ("Apply Cached Skin",
                                                     "Already cached locally. Click to apply immediately."));
                    else
                        setTooltip (y2k::help::make ("Download & Apply Skin",
                                                     "Click to download, cache locally, and apply this skin."));
                }
                else
                {
                    setTooltip ({});
                }
                repaintCardIndex (prevHover);
                if (idx != prevHover)
                    repaintCardIndex (idx);
                else if (delIdx != prevDel)
                    repaintCardIndex (idx);
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverIndex_ != -1 || hoverDeleteIndex_ != -1)
            {
                const int prevHover = hoverIndex_;
                hoverIndex_       = -1;
                hoverDeleteIndex_ = -1;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                setTooltip ({});
                repaintCardIndex (prevHover);
            }
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            const int idx = hitCard (e.getPosition());
            if (idx < 0 || idx >= (int) items_.size())
                return;

            // Copy by value BEFORE invoking callbacks: delete/apply may call
            // loadCurrentModePage() -> grid_.setItems(...) which reallocates/frees items_!
            const MuseumSkinInfo clickedItem = items_[(size_t) idx];

            if (showDeleteButton_ && hitDeleteOnCard (idx, e.getPosition()))
            {
                if (onCardDeleteClicked)
                    onCardDeleteClicked (clickedItem);
                return;
            }

            if (onCardClicked)
                onCardClicked (clickedItem);
        }

        bool triggerDeleteByFileForTest (const juce::File& skinFile)
        {
            for (size_t i = 0; i < items_.size(); ++i)
            {
                if (items_[i].localFile == skinFile)
                {
                    if (onCardDeleteClicked)
                        onCardDeleteClicked (items_[i]);
                    return true;
                }
            }
            return false;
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
            if (items_[(size_t) i].isSupporterDlc)
                return false;
            if (items_[(size_t) i].localFile == juce::File())
                return false;
            const auto card   = cardRectAt (i);
            const auto imgBox = card.reduced (5).removeFromTop (kCardH - 36);
            return deleteButtonRectForImgBox (imgBox).contains (p);
        }

        int hitCard (juce::Point<int> p) const noexcept
        {
            if (items_.empty() || cols_ <= 0 || p.x < kCardGap || p.y < kCardGap)
                return -1;
            const int cardW     = juce::jmax (150, (getWidth() - kCardGap * (cols_ + 1)) / cols_);
            const int colStride = cardW + kCardGap;
            const int rowStride = kCardH + kCardGap;
            const int col       = (p.x - kCardGap) / colStride;
            const int row       = (p.y - kCardGap) / rowStride;
            if (col < 0 || col >= cols_ || row < 0)
                return -1;
            const int idx = row * cols_ + col;
            if (idx < 0 || idx >= (int) items_.size())
                return -1;
            return cardRectAt (idx).contains (p) ? idx : -1;
        }

        void repaintCardIndex (int idx)
        {
            if (idx >= 0 && idx < (int) items_.size())
                repaint (cardRectAt (idx).expanded (2));
        }

        void repaintCardsMatchingMd5 (const juce::String& md5)
        {
            if (md5.isEmpty())
                return;
            for (int i = 0; i < (int) items_.size(); ++i)
                if (items_[(size_t) i].md5 == md5)
                    repaintCardIndex (i);
        }

        struct JuceStringHash
        {
            size_t operator() (const juce::String& s) const noexcept
            {
                return (size_t) s.hashCode64();
            }
        };

        struct ThumbCacheEntry
        {
            juce::Image         raw;
            mutable juce::Image scaled;
            mutable int         scaledW = 0;
            mutable int         scaledH = 0;
        };

        std::vector<MuseumSkinInfo> items_;
        std::unordered_map<juce::String, ThumbCacheEntry, JuceStringHash> thumbs_;
        std::unordered_set<juce::String, JuceStringHash> failedThumbs_;
        std::unordered_map<juce::String, float, JuceStringHash> activeDownloads_; // md5 -> progress01 (<0 = connecting)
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
            prep (importBtn_, "Import Local Skin");

            retryBtn_.setTooltip  (y2k::help::make ("Retry Connection",
                                                    "Retry connecting to the online skin catalog server."));
            localBtn_.setTooltip  (y2k::help::make ("Open Local Cache",
                                                    "Switch to the Local Cache tab to use downloaded or imported skins offline."));
            importBtn_.setTooltip (y2k::help::make ("Import Local Skin",
                                                    "Pick a local .wsz, .zip, or .wmz skin file from disk to apply."));

            retryBtn_.onClick  = [this] { if (onRetry)          onRetry(); };
            localBtn_.onClick  = [this] { if (onOpenLocalCache) onOpenLocalCache(); };
            importBtn_.onClick = [this] { if (onImportLocal)    onImportLocal(); };
        }

        void setErrorReason (const juce::String& err, SkinCatalogSource source = SkinCatalogSource::winampMuseum)
        {
            errorReason_ = err;
            source_      = source;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PinkXP::content);

            const auto card = cardBounds();
            const auto warnCol = PinkXP::Craft::readableAccentOn (juce::Colour (0xFFFF6B6B), PinkXP::face, 4.0f);
            juce::Graphics::ScopedSaveState clip (g);
            if (PinkXP::Liquid::enabled())
            {
                PinkXP::Liquid::drawPopupPanel (g, card, PinkXP::face, warnCol, 2);
                PinkXP::Liquid::clipPopupInterior (g, card);
            }
            else
            {
                PinkXP::drawRaised (g, card, PinkXP::face);
                g.setColour (warnCol);
                g.drawRect (card, 2);
            }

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
            juce::String bodyMsg;
            if (source_ == SkinCatalogSource::wmpClassic || source_ == SkinCatalogSource::wmpArchive)
            {
                bodyMsg = y2k::tr ("WMP freeform skin archive (archive.org) is currently unreachable.\nThis may be caused by network issues, firewall, or regional/IP access restrictions. Check your network/proxy, or use cached / local .wsz / .wmz skins below.");
            }
            else if (source_ == SkinCatalogSource::plingOss)
            {
                bodyMsg = y2k::tr ("Pling open-source skin catalog (api.pling.com) is currently unreachable.\nThis may be caused by network issues, firewall, or regional/IP access restrictions. Check your network/proxy, or use cached / local .wsz / .wmz skins below.");
            }
            else
            {
                bodyMsg = y2k::tr ("Online skin catalog (skins.webamp.org) is currently unreachable.\nThis may be caused by network issues, firewall, or regional/IP access restrictions. Check your network/proxy, or use cached / local .wsz / .wmz skins below.");
            }
            g.drawFittedText (bodyMsg, body, juce::Justification::topLeft, 4, 0.88f);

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

        juce::String      errorReason_;
        SkinCatalogSource source_ = SkinCatalogSource::winampMuseum;
        juce::TextButton  retryBtn_;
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

        // Titlebar close button (unified theme/skin close button)
        closeBtn_.setTooltip (y2k::help::make ("Close", "Close the Skin Store window (Esc)."));
        closeBtn_.onClick = [this] { owner_.closeButtonPressed(); };
        addAndMakeVisible (closeBtn_);

        // Top 5-Tab navigation bar
        prepBtn (tabMuseumBtn_, "Winamp Classic");
        tabMuseumBtn_.setTooltip (y2k::help::make ("Winamp Classic",
            "Browse 105,000+ classic Winamp .wsz skins and 2,477 shaped skins (skins.webamp.org)"));
        tabMuseumBtn_.onClick = [this] { switchMode (Mode::museum); };
        addAndMakeVisible (tabMuseumBtn_);

        prepBtn (tabWmpBtn_, "WMP Classic");
        tabWmpBtn_.setTooltip (y2k::help::make ("WMP Classic",
            "Browse 175 curated freeform WMP .wmz skins with previews (archive.org)"));
        tabWmpBtn_.onClick = [this] { switchMode (Mode::wmp); };
        addAndMakeVisible (tabWmpBtn_);

        prepBtn (tabWmpArchiveBtn_, "WMP Archive");
        tabWmpArchiveBtn_.setTooltip (y2k::help::make ("WMP Archive",
            "Browse 320+ rare deduplicated WMP .wmz skins from Archive.org collections"));
        tabWmpArchiveBtn_.onClick = [this] { switchMode (Mode::wmpArchive); };
        addAndMakeVisible (tabWmpArchiveBtn_);

        prepBtn (tabPlingBtn_, "Pling OSS");
        tabPlingBtn_.setTooltip (y2k::help::make ("Pling OSS",
            "Browse open-source XMMS / Audacious / QMMP .wsz / .zip skins (pling.com)"));
        tabPlingBtn_.onClick = [this] { switchMode (Mode::pling); };
        addAndMakeVisible (tabPlingBtn_);

        prepBtn (tabLocalBtn_, "Local Cache");
        tabLocalBtn_.setTooltip (y2k::help::make ("Local Cache",
            "Browse locally cached and imported .wsz / .zip / .wmz skins."));
        tabLocalBtn_.onClick = [this] { switchMode (Mode::local); };
        addAndMakeVisible (tabLocalBtn_);

        prepBtn (randomBtn_, "Random Skin");
        randomBtn_.setTooltip (y2k::help::make ("Random Skin",
            "Pick and apply a random skin from the active tab."));
        randomBtn_.onClick = [this] { triggerRandomSkin(); };
        addAndMakeVisible (randomBtn_);

        prepBtn (importBtn_, "Import Skin");
        importBtn_.setTooltip (y2k::help::make ("Import Skin",
            "Import a local .wsz, .zip, or .wmz skin file into local cache and apply it."));
        importBtn_.onClick = [this] { triggerImportLocal(); };
        addAndMakeVisible (importBtn_);

        prepBtn (resetBtn_, "Built-in");
        resetBtn_.setTooltip (y2k::help::make ("Built-in",
            "Switch back to the built-in iisaac Y2K Classic vector skin."));
        resetBtn_.onClick = [this]
        {
            latestRequestedMd5_ = "__manual__";
            if (callbacks_.onResetBuiltInSkin)
                callbacks_.onResetBuiltInSkin();
            setStatus (y2k::tr ("Switched to built-in iisaac Y2K Classic skin."));
        };
        addAndMakeVisible (resetBtn_);

        // Search input (uses isolated font pass-through LnF for crisp CJK typing)
        searchBox_.setLookAndFeel (&searchEditorLnf_);
        searchBox_.addListener (this);
        searchBox_.setTooltip (y2k::help::make ("Search Skins",
            "Type keywords and press Enter to search or filter skins in the current tab."));
        addAndMakeVisible (searchBox_);

        prepBtn (searchBtn_, "Search");
        searchBtn_.setTooltip (y2k::help::make ("Search",
            "Run search or filter on the current skin catalog."));
        searchBtn_.onClick = [this] { runSearch (searchBox_.getText()); };
        addAndMakeVisible (searchBtn_);

        prepBtn (shapedOnlyBtn_, "Shaped Only");
        shapedOnlyBtn_.setClickingTogglesState (true);
        shapedOnlyBtn_.setToggleState (false, juce::dontSendNotification);
        shapedOnlyBtn_.setTooltip (y2k::help::make ("Shaped Only",
            "Filter Winamp Classic skins to 2,477 non-rectangular shaped skins (server-side has:transparency)."));
        shapedOnlyBtn_.onClick = [this]
        {
            shapedOnly_ = shapedOnlyBtn_.getToggleState();
            pageIndex_ = 0;
            loadCurrentModePage();
        };
        addAndMakeVisible (shapedOnlyBtn_);

        // Quick curated Y2K / retro tag chips for Winamp Classic
        static const char* kWinampQuickTags[] = {
            "shaped", "anime", "cyber", "pink", "y2k", "matrix", "gameboy", "goth", "win95", "sony", "pixel"
        };
        for (const char* tag : kWinampQuickTags)
        {
            auto btn = std::make_unique<juce::TextButton>();
            prepBtn (*btn, tag);
            const juce::String q (tag);
            btn->setTooltip (q == "shaped"
                                 ? y2k::help::make ("Shaped Skins", "Show 2,477 non-rectangular shaped Winamp Classic skins.")
                                 : y2k::help::make ("Quick Tag Filter", "Click to filter this tab by this style tag."));
            btn->onClick = [this, q]
            {
                if (q == "shaped")
                {
                    searchBox_.clear();
                    activeQuery_.clear();
                    shapedOnly_ = true;
                    shapedOnlyBtn_.setToggleState (true, juce::dontSendNotification);
                    switchMode (Mode::museum);
                    return;
                }
                searchBox_.setText (q, juce::dontSendNotification);
                runSearch (q);
            };
            addAndMakeVisible (*btn);
            tagButtons_.push_back (std::move (btn));
        }

        // Quick curated tags for WMP Classic
        static const char* kWmpQuickTags[] = {
            "alienware", "headspace", "9 series", "halo", "xbox", "matrix", "metal", "classic", "age", "radio"
        };
        for (const char* tag : kWmpQuickTags)
        {
            auto btn = std::make_unique<juce::TextButton>();
            prepBtn (*btn, tag);
            btn->setTooltip (y2k::help::make ("Quick Tag Filter", "Click to filter this tab by this style tag."));
            const juce::String q (tag);
            btn->onClick = [this, q]
            {
                searchBox_.setText (q, juce::dontSendNotification);
                runSearch (q);
            };
            addChildComponent (*btn);
            wmpTagButtons_.push_back (std::move (btn));
        }

        // Quick curated tags for WMP Archive
        static const char* kWmpArchiveQuickTags[] = {
            "alienware", "sony", "xbox", "matrix", "cyber", "chrome", "metal", "halo", "blue", "mini"
        };
        for (const char* tag : kWmpArchiveQuickTags)
        {
            auto btn = std::make_unique<juce::TextButton>();
            prepBtn (*btn, tag);
            btn->setTooltip (y2k::help::make ("Quick Tag Filter", "Click to filter this tab by this style tag."));
            const juce::String q (tag);
            btn->onClick = [this, q]
            {
                searchBox_.setText (q, juce::dontSendNotification);
                runSearch (q);
            };
            addChildComponent (*btn);
            wmpArchiveTagButtons_.push_back (std::move (btn));
        }

        // Quick curated tags for Pling OSS
        static const char* kPlingQuickTags[] = {
            "blue", "dark", "winamp", "xmms", "audacious", "qmmp", "retro", "grey", "green"
        };
        for (const char* tag : kPlingQuickTags)
        {
            auto btn = std::make_unique<juce::TextButton>();
            prepBtn (*btn, tag);
            btn->setTooltip (y2k::help::make ("Quick Tag Filter", "Click to filter this tab by this style tag."));
            const juce::String q (tag);
            btn->onClick = [this, q]
            {
                searchBox_.setText (q, juce::dontSendNotification);
                runSearch (q);
            };
            addChildComponent (*btn);
            plingTagButtons_.push_back (std::move (btn));
        }

        // Scrollable card grid
        grid_.onCardClicked = [this] (const MuseumSkinInfo& info) { applySelectedSkin (info); };
        grid_.onCardDeleteClicked = [this] (const MuseumSkinInfo& info) { deleteLocalCachedSkin (info); };
        viewport_.setViewedComponent (&grid_, false);
        viewport_.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport_);

        // Offline / network error overlay panel (shown over viewport when online fetch fails)
        errorPanel_.onRetry          = [this] { loadCurrentModePage (true); };
        errorPanel_.onOpenLocalCache = [this] { switchMode (Mode::local); };
        errorPanel_.onImportLocal    = [this] { triggerImportLocal(); };
        errorPanel_.setVisible (false);
        addChildComponent (errorPanel_);

        // Footer controls
        prepBtn (refreshBtn_, "Refresh");
        refreshBtn_.setTooltip (y2k::help::make ("Refresh",
            "Force-refresh the current skin catalog from the online server (bypasses local cache)"));
        refreshBtn_.onClick = [this] { triggerManualRefresh(); };
        addAndMakeVisible (refreshBtn_);

        prepBtn (openCacheDirBtn_, "Open Cache Folder");
        openCacheDirBtn_.setTooltip (y2k::help::make ("Open Cache Folder",
            "Open the local winamp_skins cache folder in your file manager."));
        openCacheDirBtn_.onClick = [this]
        {
            const auto dir = getWinampSkinsDir();
            dir.createDirectory();
            dir.revealToUser();
        };
        addChildComponent (openCacheDirBtn_);

        prepBtn (prevBtn_, "< Prev");
        prevBtn_.setTooltip (y2k::help::make ("Previous Page", "Go to the previous page of skins."));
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
        nextBtn_.setTooltip (y2k::help::make ("Next Page", "Load the next page of skins."));
        nextBtn_.onClick = [this]
        {
            ++pageIndex_;
            loadCurrentModePage();
        };
        addAndMakeVisible (nextBtn_);

        statusLabel_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (statusLabel_);

        addAndMakeVisible (resizeCorner_);

        // In-window PinkXP tooltip overlay (created last so it always floats above all controls)
        tooltipWindow_ = std::make_unique<Y2KTooltipWindow> (this);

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
        syncExistingClientDownloads();
        switchMode (Mode::museum);
    }

    ~BrowserContent() override
    {
        tooltipWindow_.reset();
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

    void switchToWmpTabForTest (const std::vector<MuseumSkinInfo>& mockItems)
    {
        client_.cancelPendingJobs();
        mode_ = Mode::wmp;
        activeQuery_.clear();
        pageIndex_ = 0;
        errorPanel_.setVisible (false);
        updateTabToggleStates();
        if (! mockItems.empty())
        {
            MuseumPageResult res;
            res.ok = true;
            res.totalCount = (int) mockItems.size();
            res.hasMore = false;
            res.skins = mockItems;
            handlePageResult (std::move (res));
        }
        else
        {
            loadCurrentModePage();
        }
    }

    void switchToWmpArchiveTabForTest (const std::vector<MuseumSkinInfo>& mockItems)
    {
        client_.cancelPendingJobs();
        mode_ = Mode::wmpArchive;
        activeQuery_.clear();
        pageIndex_ = 0;
        errorPanel_.setVisible (false);
        updateTabToggleStates();
        if (! mockItems.empty())
        {
            MuseumPageResult res;
            res.ok = true;
            res.totalCount = (int) mockItems.size();
            res.hasMore = false;
            res.skins = mockItems;
            handlePageResult (std::move (res));
        }
        else
        {
            loadCurrentModePage();
        }
    }

    void switchToPlingTabForTest (const std::vector<MuseumSkinInfo>& mockItems)
    {
        client_.cancelPendingJobs();
        mode_ = Mode::pling;
        activeQuery_.clear();
        pageIndex_ = 0;
        errorPanel_.setVisible (false);
        updateTabToggleStates();
        if (! mockItems.empty())
        {
            MuseumPageResult res;
            res.ok = true;
            res.totalCount = (int) mockItems.size();
            res.hasMore = false;
            res.skins = mockItems;
            handlePageResult (std::move (res));
        }
        else
        {
            loadCurrentModePage();
        }
    }

    void setShapedOnlyForTest (bool enabled, const std::vector<MuseumSkinInfo>& mockItems)
    {
        client_.cancelPendingJobs();
        mode_ = Mode::museum;
        shapedOnly_ = enabled;
        shapedOnlyBtn_.setToggleState (enabled, juce::dontSendNotification);
        activeQuery_.clear();
        pageIndex_ = 0;
        errorPanel_.setVisible (false);
        updateTabToggleStates();
        if (! mockItems.empty())
        {
            MuseumPageResult res;
            res.ok = true;
            res.totalCount = (int) mockItems.size();
            res.hasMore = false;
            res.skins = mockItems;
            handlePageResult (std::move (res));
        }
        else
        {
            loadCurrentModePage();
        }
    }

    void setThumbnailForTest (const juce::String& md5, const juce::Image& img)
    {
        grid_.setThumbnail (md5, img);
    }

    void markThumbnailFailedForTest (const juce::String& md5)
    {
        grid_.markThumbnailFailed (md5);
    }

    void setDownloadProgressForTest (const juce::String& md5, float progress01)
    {
        grid_.setDownloadProgress (md5, progress01);
    }

    void clearDownloadProgressForTest (const juce::String& md5)
    {
        grid_.clearDownloadProgress (md5);
    }

    int getActiveDownloadBadgeCountForTest() const
    {
        return grid_.getActiveDownloadCount();
    }

    bool isCardDownloadingForTest (const juce::String& md5) const
    {
        return grid_.isDownloading (md5);
    }

    void triggerRefreshForTest()
    {
        triggerManualRefresh();
    }

    bool isRefreshButtonVisibleForTest() const
    {
        return refreshBtn_.isVisible();
    }

    juce::Rectangle<int> getRefreshButtonBoundsForTest() const
    {
        return refreshBtn_.getBounds();
    }

    bool hasTooltipWindowForTest() const
    {
        return tooltipWindow_ != nullptr && tooltipWindow_->getParentComponent() == this;
    }

    int getTooltipCountForTest() const
    {
        int count = 0;
        for (int i = 0; i < getNumChildComponents(); ++i)
        {
            if (auto* tc = dynamic_cast<juce::TooltipClient*> (getChildComponent (i)))
                if (tc->getTooltip().isNotEmpty())
                    ++count;
        }
        return count;
    }

    bool triggerDeleteLocalSkinByFileForTest (const juce::File& skinFile)
    {
        return grid_.triggerDeleteByFileForTest (skinFile);
    }

    juce::String getStatusTextForTest() const
    {
        return statusLabel_.getText();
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
            PinkXP::drawPinkTitleBar (g, titleBarRect_, "Winamp & WMP Skin Store", 11.0f);
            g.setColour (PinkXP::titleBarDividerColour());
            g.fillRect (titleBarRect_.getX(), titleBarRect_.getBottom(), titleBarRect_.getWidth(), 1);
        }

        // 3) Subtle divider lines framing the grid viewport
        const auto divCol = PinkXP::skinHairlineOn (PinkXP::face, 0.35f);
        g.setColour (divCol);
        const int topDivY = gridFrame_.getY() - 1;
        const int botDivY = gridFrame_.getBottom();
        g.fillRect (4, topDivY, getWidth() - 8, 1);
        g.fillRect (4, botDivY, getWidth() - 8, 1);

        // 4) Sunken frame around grid viewport
        PinkXP::drawSunken (g, gridFrame_, PinkXP::content);
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (3);

        // Titlebar row (custom draggable PinkXP bar)
        titleBarRect_ = b.removeFromTop (kTitleBarH);
        closeBtn_.setBounds (PinkXP::computeTitleBarCloseButtonBounds (titleBarRect_));

        b.removeFromTop (4);

        // Row 1: 5 equal-width navigation tabs (zero overlap at 660px min and 860px default in EN & ZH)
        auto row1 = b.removeFromTop (32).reduced (6, 3);
        const int tabGap = 4;
        const int tabW   = juce::jmax (90, (row1.getWidth() - tabGap * 4) / 5);
        juce::TextButton* tabs[5] = {
            &tabMuseumBtn_, &tabWmpBtn_, &tabWmpArchiveBtn_, &tabPlingBtn_, &tabLocalBtn_
        };
        for (int ti = 0; ti < 5; ++ti)
        {
            const int w = (ti == 4) ? row1.getWidth() : tabW;
            tabs[ti]->setBounds (row1.removeFromLeft (w));
            if (ti < 4)
                row1.removeFromLeft (tabGap);
        }

        // Row 2: Search box + Search button + Quick actions (Random Skin / Import Skin / Built-in)
        auto row2 = b.removeFromTop (30).reduced (6, 2);
        const bool compact = (row2.getWidth() < 700);
        resetBtn_.setBounds (row2.removeFromRight (compact ? 66 : 76));
        row2.removeFromRight (5);
        importBtn_.setBounds (row2.removeFromRight (compact ? 82 : 94));
        row2.removeFromRight (5);
        randomBtn_.setBounds (row2.removeFromRight (compact ? 84 : 98));
        row2.removeFromRight (6);
        searchBtn_.setBounds (row2.removeFromRight (compact ? 64 : 74));
        row2.removeFromRight (5);
        searchBox_.setBounds (row2);

        // Row 3: Contextual shaped-catalog filter + per-tab quick tag chips (collapsed on Local Cache)
        const bool showShapedOnly = (mode_ == Mode::museum || mode_ == Mode::search);
        shapedOnlyBtn_.setVisible (showShapedOnly);

        for (auto& tb : tagButtons_)           tb->setVisible (false);
        for (auto& tb : wmpTagButtons_)        tb->setVisible (false);
        for (auto& tb : wmpArchiveTagButtons_) tb->setVisible (false);
        for (auto& tb : plingTagButtons_)      tb->setVisible (false);

        if (mode_ != Mode::local)
        {
            auto row3 = b.removeFromTop (28).reduced (6, 3);
            if (showShapedOnly)
            {
                shapedOnlyBtn_.setBounds (row3.removeFromLeft (compact ? 92 : 102));
                row3.removeFromLeft (5);
            }

            auto& activeTags = (mode_ == Mode::wmp)        ? wmpTagButtons_
                             : (mode_ == Mode::wmpArchive) ? wmpArchiveTagButtons_
                             : (mode_ == Mode::pling)      ? plingTagButtons_
                                                           : tagButtons_;
            for (auto& tb : activeTags)
            {
                const int tw = juce::jmax (46, tb->getButtonText().length() * 8 + 14);
                if (row3.getWidth() >= tw)
                {
                    tb->setVisible (true);
                    tb->setBounds (row3.removeFromLeft (tw));
                    row3.removeFromLeft (4);
                }
                else
                {
                    tb->setVisible (false);
                }
            }
        }

        b.removeFromTop (4);

        // Footer bar
        auto footer = b.removeFromBottom (34).reduced (6, 4);
        resizeCorner_.setBounds (getWidth() - 16, getHeight() - 16, 14, 14);
        footer.removeFromRight (14); // clearance for resize grip
        const int refreshW = compact ? 64 : 74;
        if (mode_ == Mode::local)
        {
            openCacheDirBtn_.setBounds (footer.removeFromRight (compact ? 128 : 138));
            footer.removeFromRight (6);
            refreshBtn_.setBounds (footer.removeFromRight (refreshW));
            footer.removeFromRight (8);
        }
        else
        {
            const int pageBtnW = compact ? 72 : 84;
            nextBtn_.setBounds (footer.removeFromRight (pageBtnW));
            footer.removeFromRight (5);
            prevBtn_.setBounds (footer.removeFromRight (pageBtnW));
            footer.removeFromRight (6);
            refreshBtn_.setBounds (footer.removeFromRight (refreshW));
            footer.removeFromRight (8);
        }
        statusLabel_.setBounds (footer);

        // Grid viewport & offline error overlay
        const auto gridArea = b.reduced (6, 2);
        gridFrame_ = gridArea.expanded (1);
        viewport_.setBounds (PinkXP::isMillenniumSkin (PinkXP::getCurrentSkin())
                                 ? gridFrame_.reduced (4) : gridArea);
        errorPanel_.setBounds (gridArea);
        grid_.updateGridSize (juce::jmax (200, viewport_.getWidth() - viewport_.getScrollBarThickness()));
    }

private:
    enum class Mode { museum, search, wmp, wmpArchive, pling, local };

    SkinCatalogSource currentCatalogSource() const noexcept
    {
        switch (mode_)
        {
            case Mode::wmp:        return SkinCatalogSource::wmpClassic;
            case Mode::wmpArchive: return SkinCatalogSource::wmpArchive;
            case Mode::pling:      return SkinCatalogSource::plingOss;
            case Mode::local:      return SkinCatalogSource::localCache;
            case Mode::museum:
            case Mode::search:
            default:               return SkinCatalogSource::winampMuseum;
        }
    }

    juce::String currentSearchPlaceholder() const
    {
        if (mode_ == Mode::wmp)
            return "Filter 175 WMP Classic skins (e.g. alienware, headspace, halo, metal)...";
        if (mode_ == Mode::wmpArchive)
            return "Filter 320+ rare WMP Archive skins (e.g. alienware, sony, xbox, cyber)...";
        if (mode_ == Mode::pling)
            return "Filter Pling open-source XMMS/Audacious skins (e.g. blue, dark, retro)...";
        if (mode_ == Mode::local)
            return "Filter local cached skins (.wsz / .zip / .wmz)...";
        return "Search 105,000+ Winamp skins (e.g. anime, cyber, pink, matrix)...";
    }

    void applyThemeStyling()
    {
        owner_.setBackgroundColour (PinkXP::face);
        lastSearchPlaceholder_ = currentSearchPlaceholder();
        styleThemedSearchBox (searchBox_, lastSearchPlaceholder_);

        const auto faceInk = PinkXP::readableInkOn (PinkXP::face);
        statusLabel_.setFont (PinkXP::getNoteFont (11.5f));
        statusLabel_.setColour (juce::Label::textColourId, faceInk);

        // Repaint all children so PinkXPLookAndFeel picks up latest theme & skin (tooltips translate live in drawTooltip)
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

    void updatePaginationButtons()
    {
        const bool isLocal = (mode_ == Mode::local);
        prevBtn_.setEnabled (! isLocal && pageIndex_ > 0);
        nextBtn_.setEnabled (! isLocal && hasMorePages_);
    }

    void updateTabToggleStates()
    {
        const bool isMuseum     = (mode_ == Mode::museum || mode_ == Mode::search);
        const bool isWmp        = (mode_ == Mode::wmp);
        const bool isWmpArchive = (mode_ == Mode::wmpArchive);
        const bool isPling      = (mode_ == Mode::pling);
        const bool isLocal      = (mode_ == Mode::local);
        tabMuseumBtn_.setToggleState     (isMuseum,     juce::dontSendNotification);
        tabWmpBtn_.setToggleState        (isWmp,        juce::dontSendNotification);
        tabWmpArchiveBtn_.setToggleState (isWmpArchive, juce::dontSendNotification);
        tabPlingBtn_.setToggleState      (isPling,      juce::dontSendNotification);
        tabLocalBtn_.setToggleState      (isLocal,      juce::dontSendNotification);
        grid_.setShowDeleteButton        (isLocal);
        openCacheDirBtn_.setVisible      (isLocal);
        prevBtn_.setVisible              (! isLocal);
        nextBtn_.setVisible              (! isLocal);
        updatePaginationButtons();

        const auto ph = currentSearchPlaceholder();
        if (ph != lastSearchPlaceholder_)
        {
            lastSearchPlaceholder_ = ph;
            styleThemedSearchBox (searchBox_, ph);
        }

        const int layoutBucket = isMuseum ? 0 : (isWmp ? 1 : (isWmpArchive ? 2 : (isPling ? 3 : 4)));
        if (layoutBucket != lastLayoutBucket_)
        {
            lastLayoutBucket_ = layoutBucket;
            resized();
        }
    }

    void triggerManualRefresh()
    {
        if (mode_ != Mode::local)
        {
            grid_.clearFailedThumbnails();
            client_.clearFailedThumbnails();
        }
        loadCurrentModePage (true);
    }

    void switchMode (Mode newMode)
    {
        auto tabBucket = [] (Mode m) -> int
        {
            if (m == Mode::museum || m == Mode::search) return 0;
            if (m == Mode::wmp)        return 1;
            if (m == Mode::wmpArchive) return 2;
            if (m == Mode::pling)      return 3;
            return 4;
        };
        const bool tabChanged = (tabBucket (mode_) != tabBucket (newMode));
        mode_ = newMode;
        if (tabChanged)
        {
            activeQuery_.clear();
            searchBox_.clear();
        }
        pageIndex_ = 0;
        hasMorePages_ = (newMode != Mode::local);
        updateTabToggleStates();
        loadCurrentModePage();
    }

    void runSearch (const juce::String& q)
    {
        const auto trimmed = q.trim();
        if (mode_ == Mode::wmp || mode_ == Mode::wmpArchive || mode_ == Mode::pling)
        {
            activeQuery_ = trimmed;
            pageIndex_ = 0;
            hasMorePages_ = true;
            updateTabToggleStates();
            loadCurrentModePage();
            return;
        }
        if (mode_ == Mode::local)
        {
            activeQuery_ = trimmed;
            pageIndex_ = 0;
            loadCurrentModePage();
            return;
        }
        if (trimmed.isEmpty())
        {
            activeQuery_.clear();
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

    void loadCurrentModePage (bool forceRefresh = false)
    {
        client_.cancelPendingJobs();
        viewport_.setViewPosition (0, 0);
        errorPanel_.setVisible (false);
        refreshBtn_.setEnabled (! forceRefresh || mode_ == Mode::local);

        if (mode_ == Mode::local)
        {
            auto localList = WinampSkinMuseumClient::listLocalCachedSkins();
            const auto q = activeQuery_.trim().toLowerCase();
            if (q.isNotEmpty())
            {
                const bool matchesDlcTag = q.contains ("dlc") || q.contains ("supporter") || q.contains ("gift")
                                        || q.contains (juce::String::fromUTF8 ("\xe8\xb5\xa0\xe7\xa4\xbc"))   // 赠礼
                                        || q.contains (juce::String::fromUTF8 ("\xe8\xb5\x9e\xe8\xb5\x8f")); // 赞赏
                std::vector<MuseumSkinInfo> filtered;
                for (auto& s : localList)
                    if (s.displayName.toLowerCase().contains (q)
                        || s.filename.toLowerCase().contains (q)
                        || (s.isSupporterDlc && matchesDlcTag))
                        filtered.push_back (std::move (s));
                localList = std::move (filtered);
            }
            int dlcCount = 0;
            for (const auto& s : localList)
                if (s.isSupporterDlc)
                    ++dlcCount;

            hasMorePages_ = false;
            updatePaginationButtons();
            grid_.setItems (localList);
            if (dlcCount > 0)
            {
                setStatus (y2k::trf ("Local cache: {0} skin(s) ({1} Supporter DLC gift(s)) | Click any skin to apply",
                                     juce::String ((int) localList.size()), juce::String (dlcCount)));
            }
            else
            {
                setStatus (y2k::trf ("Local cache: {0} skin(s) | Click X on a card to delete, or drag .wsz / .wmz onto Winamp",
                                     juce::String ((int) localList.size())));
            }
            if (! trackedDownloads_.empty())
                updateDownloadStatusText();
            for (const auto& s : localList)
            {
                if (! forceRefresh && grid_.hasValidThumbnail (s.md5))
                    continue;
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

        auto onPageDone = [safe] (MuseumPageResult res)
        {
            if (auto* self = safe.getComponent())
                self->handlePageResult (std::move (res), false);
        };
        auto onBackgroundUpdated = [safe] (MuseumPageResult res)
        {
            if (auto* self = safe.getComponent())
                self->handlePageResult (std::move (res), true);
        };

        const bool warmInRam = ! forceRefresh
                            && (mode_ != Mode::search)
                            && client_.hasWarmCatalogInMemory (currentCatalogSource(), shapedOnly_, offset, kPageSize);

        if (mode_ == Mode::wmp)
        {
            if (forceRefresh)
                setStatus (y2k::tr ("Refreshing skin catalog from server..."));
            else if (! warmInRam)
                setStatus (activeQuery_.isEmpty()
                               ? y2k::tr ("Fetching 175 WMP Classic skins (archive.org)...")
                               : y2k::trf ("Filtering WMP Classic skins for \"{0}\"...", activeQuery_));
            client_.fetchWmpFreeformPageAsync (activeQuery_, kPageSize, offset, forceRefresh,
                                               std::move (onPageDone), std::move (onBackgroundUpdated));
            return;
        }

        if (mode_ == Mode::wmpArchive)
        {
            if (forceRefresh)
                setStatus (y2k::tr ("Refreshing skin catalog from server..."));
            else if (! warmInRam)
                setStatus (activeQuery_.isEmpty()
                               ? y2k::tr ("Fetching 320+ rare WMP Archive skins (archive.org)...")
                               : y2k::trf ("Filtering WMP Archive skins for \"{0}\"...", activeQuery_));
            client_.fetchWmpArchivePageAsync (activeQuery_, kPageSize, offset, forceRefresh,
                                              std::move (onPageDone), std::move (onBackgroundUpdated));
            return;
        }

        if (mode_ == Mode::pling)
        {
            if (forceRefresh)
                setStatus (y2k::tr ("Refreshing skin catalog from server..."));
            else if (! warmInRam)
                setStatus (activeQuery_.isEmpty()
                               ? y2k::tr ("Fetching open-source XMMS/Audacious skins (api.pling.com)...")
                               : y2k::trf ("Filtering Pling OSS skins for \"{0}\"...", activeQuery_));
            client_.fetchPlingOssPageAsync (activeQuery_, kPageSize, offset, forceRefresh,
                                            std::move (onPageDone), std::move (onBackgroundUpdated));
            return;
        }

        if (mode_ == Mode::museum)
        {
            if (forceRefresh)
                setStatus (y2k::tr ("Refreshing skin catalog from server..."));
            else if (! warmInRam)
                setStatus (shapedOnly_
                               ? y2k::tr ("Fetching 2,477 shaped .wsz skins from Winamp Skin Museum...")
                               : y2k::tr ("Fetching curated skins from Winamp Skin Museum (skins.webamp.org)..."));
            client_.fetchMuseumPageAsync (kPageSize, offset, shapedOnly_, forceRefresh,
                                          std::move (onPageDone), std::move (onBackgroundUpdated));
        }
        else
        {
            setStatus (forceRefresh
                           ? y2k::tr ("Refreshing skin catalog from server...")
                           : (shapedOnly_
                                  ? y2k::trf ("Searching shaped \"{0}\" skins on Winamp Skin Museum...", activeQuery_)
                                  : y2k::trf ("Searching \"{0}\" on Winamp Skin Museum...", activeQuery_)));
            client_.searchSkinsAsync (activeQuery_, kPageSize, offset, shapedOnly_, std::move (onPageDone));
        }
    }

    void updateStatusForLoadedPage (const MuseumPageResult& res)
    {
        if (mode_ == Mode::wmp)
        {
            if (activeQuery_.isEmpty())
            {
                setStatus (y2k::trf ("WMP Classic ({0} skins) | Page {1} | Click any skin to apply",
                                     juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
            }
            else
            {
                setStatus (y2k::trf ("WMP Classic \"{0}\": {1} skin(s) | Page {2} | Click to apply",
                                     activeQuery_, juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
            }
        }
        else if (mode_ == Mode::wmpArchive)
        {
            if (activeQuery_.isEmpty())
            {
                setStatus (y2k::trf ("WMP Archive ({0} unique skins) | Page {1} | Click any skin to apply",
                                     juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
            }
            else
            {
                setStatus (y2k::trf ("WMP Archive \"{0}\": {1} skin(s) | Page {2} | Click to apply",
                                     activeQuery_, juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
            }
        }
        else if (mode_ == Mode::pling)
        {
            if (activeQuery_.isEmpty())
            {
                setStatus (y2k::trf ("Pling OSS ({0} skins) | Page {1} | Click any skin to apply",
                                     juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
            }
            else
            {
                setStatus (y2k::trf ("Pling OSS \"{0}\": {1} skin(s) | Page {2} | Click to apply",
                                     activeQuery_, juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
            }
        }
        else if (mode_ == Mode::museum)
        {
            if (shapedOnly_)
            {
                setStatus (y2k::trf ("Shaped Classic Skins ({0} skins) | Page {1} | Click any skin to apply",
                                     juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
            }
            else
            {
                setStatus (y2k::trf ("Winamp Skin Museum ({0} skins) | Page {1} | Click any skin to apply",
                                     juce::String (res.totalCount), juce::String (pageIndex_ + 1)));
            }
        }
        else
        {
            setStatus (y2k::trf ("Search \"{0}\": {1} result(s) | Page {2} | Click to apply",
                                 activeQuery_, juce::String ((int) res.skins.size()), juce::String (pageIndex_ + 1)));
        }

        if (! trackedDownloads_.empty())
            updateDownloadStatusText();
    }

    void fetchMissingThumbnailsForSkins (const std::vector<MuseumSkinInfo>& skins)
    {
        juce::Component::SafePointer<BrowserContent> safe (this);
        for (const auto& s : skins)
        {
            if (grid_.hasValidThumbnail (s.md5))
                continue;
            client_.fetchThumbnailAsync (s, [safe] (juce::String md5, juce::Image img)
            {
                if (auto* self = safe.getComponent())
                    self->grid_.setThumbnail (md5, img);
            });
        }
    }

    void handlePageResult (MuseumPageResult res, bool isBackgroundUpdate = false)
    {
        if (isBackgroundUpdate)
        {
            // Silent stale-while-revalidate update: never show errors or disrupt scroll/flicker
            if (! res.ok)
                return;

            hasMorePages_ = res.hasMore;
            updatePaginationButtons();
            if (grid_.hasSameSkinOrder (res.skins))
            {
                grid_.updateItemsInPlace (res.skins);
            }
            else
            {
                const auto savedScroll = viewport_.getViewPosition();
                grid_.setItems (res.skins);
                viewport_.setViewPosition (savedScroll);
                fetchMissingThumbnailsForSkins (res.skins);
            }
            updateStatusForLoadedPage (res);
            return;
        }

        refreshBtn_.setEnabled (true);

        if (! res.ok)
        {
            hasMorePages_ = false;
            grid_.setItems ({});
            errorPanel_.setErrorReason (res.error, currentCatalogSource());
            errorPanel_.setVisible (true);
            errorPanel_.toFront (false);
            if (tooltipWindow_ != nullptr)
                tooltipWindow_->toFront (false);
            updatePaginationButtons();
            setStatus (y2k::trf ("Online skin fetch failed: {0}", y2k::tr (res.error)));
            return;
        }

        errorPanel_.setVisible (false);
        hasMorePages_ = res.hasMore;
        updatePaginationButtons();
        grid_.setItems (res.skins);
        updateStatusForLoadedPage (res);
        fetchMissingThumbnailsForSkins (res.skins);
    }

    void deleteLocalCachedSkin (MuseumSkinInfo info)
    {
        if (info.isSupporterDlc || grid_.isDownloading (info.md5))
            return;

        const auto deletedFile = info.localFile;
        const auto displayName = info.displayName;
        if (! WinampSkinMuseumClient::deleteCachedSkin (info))
        {
            setStatus (y2k::trf ("Failed to delete cached skin: {0}", displayName));
            return;
        }

        if (callbacks_.onSkinDeleted)
            callbacks_.onSkinDeleted (deletedFile);

        loadCurrentModePage();
        setStatus (y2k::trf ("Deleted cached skin: {0}", displayName));
    }

    void updateDownloadStatusText()
    {
        if (trackedDownloads_.empty())
            return;

        auto focusIt = trackedDownloads_.find (latestRequestedMd5_.toStdString());
        if (focusIt == trackedDownloads_.end())
            focusIt = trackedDownloads_.begin();

        const auto& dl = focusIt->second;
        const int otherCount = (int) trackedDownloads_.size() - 1;
        const auto sizeText = formatDownloadSizeProgress (dl.bytesDownloaded, dl.totalBytes);

        if (sizeText.isNotEmpty())
        {
            if (otherCount > 0)
            {
                setStatus (y2k::trf ("Downloading {0}: {1} (+{2} more)",
                                     dl.displayName, sizeText, juce::String (otherCount)));
            }
            else
            {
                setStatus (y2k::trf ("Downloading {0}: {1}", dl.displayName, sizeText));
            }
        }
        else
        {
            if (otherCount > 0)
            {
                setStatus (y2k::trf ("Downloading skin: {0}... (+{1} more)",
                                     dl.displayName, juce::String (otherCount)));
            }
            else
            {
                setStatus (y2k::trf ("Downloading skin: {0}...", dl.displayName));
            }
        }
    }

    void syncExistingClientDownloads()
    {
        const auto active = client_.getActiveDownloadsSnapshot();
        for (const auto& st : active)
        {
            if (st.info.md5.isEmpty())
                continue;
            const bool setLatest = latestRequestedMd5_.isEmpty();
            startOrAttachDownload (st.info, setLatest, st.bytesDownloaded, st.totalBytes);
        }
    }

    void startOrAttachDownload (const MuseumSkinInfo& info,
                                bool updateLatestRequest,
                                juce::int64 initialBytes = 0,
                                juce::int64 initialTotal = -1)
    {
        const std::string md5Key = info.md5.toStdString();
        if (updateLatestRequest)
            latestRequestedMd5_ = info.md5;

        // Deduplicate duplicate clicks on an already-downloading md5
        if (trackedDownloads_.find (md5Key) != trackedDownloads_.end())
        {
            updateDownloadStatusText();
            return;
        }

        TrackedDownloadUi uiState;
        uiState.displayName     = info.displayName;
        uiState.bytesDownloaded = initialBytes;
        uiState.totalBytes      = initialTotal;
        trackedDownloads_[md5Key] = uiState;

        const float initProgress = (initialTotal > 0)
                                       ? juce::jlimit (0.0f, 1.0f, (float) ((double) initialBytes / (double) initialTotal))
                                       : -1.0f;
        grid_.setDownloadProgress (info.md5, initProgress);
        updateDownloadStatusText();

        juce::Component::SafePointer<BrowserContent> safe (this);

        auto onProgress = [safe, md5Key, md5 = info.md5] (juce::int64 bytesDownloaded, juce::int64 totalBytes)
        {
            auto* self = safe.getComponent();
            if (self == nullptr)
                return;

            auto it = self->trackedDownloads_.find (md5Key);
            if (it == self->trackedDownloads_.end())
                return;

            it->second.bytesDownloaded = bytesDownloaded;
            it->second.totalBytes      = totalBytes;

            const float progress01 = (totalBytes > 0)
                                         ? juce::jlimit (0.0f, 1.0f,
                                                         (float) ((double) bytesDownloaded / (double) totalBytes))
                                         : -1.0f;
            self->grid_.setDownloadProgress (md5, progress01);

            if (md5 == self->latestRequestedMd5_ || self->trackedDownloads_.size() == 1)
                self->updateDownloadStatusText();
        };

        auto onDone = [safe, info, md5Key] (bool ok, juce::File localFile, juce::String err)
        {
            auto* self = safe.getComponent();
            if (self == nullptr)
                return;

            self->trackedDownloads_.erase (md5Key);
            self->grid_.clearDownloadProgress (info.md5);

            if (! ok || ! localFile.existsAsFile())
            {
                if (info.md5 == self->latestRequestedMd5_ || self->trackedDownloads_.empty())
                {
                    self->setStatus (y2k::trf ("Download failed ({0}): {1}",
                                               info.displayName, y2k::tr (err)));
                }
                else
                {
                    self->updateDownloadStatusText();
                }
                return;
            }

            self->grid_.markCached (info.md5, localFile);
            if (self->mode_ == Mode::local)
                self->loadCurrentModePage();

            const bool shouldAutoApply = (self->latestRequestedMd5_ == info.md5);
            if (shouldAutoApply)
            {
                if (self->callbacks_.onApplySkinFile)
                    self->callbacks_.onApplySkinFile (localFile, info.displayName);

                if (self->trackedDownloads_.empty())
                    self->setStatus (y2k::trf ("Applied skin: {0}", info.displayName));
                else
                    self->updateDownloadStatusText();
            }
            else
            {
                if (self->trackedDownloads_.empty())
                    self->setStatus (y2k::trf ("Cached skin: {0}", info.displayName));
                else
                    self->updateDownloadStatusText();
            }
        };

        client_.downloadSkinAsync (info, std::move (onDone), std::move (onProgress));
    }

    void applySelectedSkin (MuseumSkinInfo info)
    {
        latestRequestedMd5_ = info.md5;

        // Fast-path if already cached on disk (and not currently downloading)
        juce::File cached = info.localFile.existsAsFile()
                                ? info.localFile
                                : WinampSkinMuseumClient::findCachedSkinFile (info.md5);
        if (cached.existsAsFile() && ! grid_.isDownloading (info.md5))
        {
            grid_.markCached (info.md5, cached);
            if (callbacks_.onApplySkinFile)
                callbacks_.onApplySkinFile (cached, info.displayName);
            setStatus (y2k::trf ("Applied skin: {0}", info.displayName));
            return;
        }

        startOrAttachDownload (info, true);
    }

    void triggerRandomSkin()
    {
        if (mode_ == Mode::local)
        {
            auto localList = WinampSkinMuseumClient::listLocalCachedSkins();
            if (! localList.empty())
            {
                std::random_device rd;
                std::mt19937 rng (rd());
                std::uniform_int_distribution<size_t> dist (0, localList.size() - 1);
                const auto& chosen = localList[dist (rng)];
                latestRequestedMd5_ = "__manual__";
                if (callbacks_.onApplySkinFile)
                    callbacks_.onApplySkinFile (chosen.localFile, chosen.displayName);
                setStatus (y2k::trf ("Random skin applied: {0}", chosen.displayName));
                return;
            }
        }

        randomBtn_.setEnabled (false);
        if (mode_ == Mode::wmp)
            setStatus (y2k::tr ("Rolling a random WMP Classic skin from Archive.org..."));
        else if (mode_ == Mode::wmpArchive)
            setStatus (y2k::tr ("Rolling a random rare WMP Archive skin from Archive.org..."));
        else if (mode_ == Mode::pling)
            setStatus (y2k::tr ("Rolling a random open-source skin from Pling OSS..."));
        else
            setStatus (y2k::tr ("Rolling a random skin from Winamp Skin Museum..."));

        juce::Component::SafePointer<BrowserContent> safe (this);
        auto onRandomDone = [safe] (bool ok, MuseumSkinInfo info, juce::File localFile, juce::String err)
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

            self->latestRequestedMd5_ = "__manual__";
            self->grid_.markCached (info.md5, localFile);
            if (self->callbacks_.onApplySkinFile)
                self->callbacks_.onApplySkinFile (localFile, info.displayName);
            self->setStatus (y2k::trf ("Random skin applied: {0}", info.displayName));
            if (self->mode_ == Mode::local)
                self->loadCurrentModePage();
        };

        if (mode_ == Mode::wmp)
            client_.fetchRandomWmpSkinAsync (std::move (onRandomDone));
        else if (mode_ == Mode::wmpArchive)
            client_.fetchRandomWmpArchiveSkinAsync (std::move (onRandomDone));
        else if (mode_ == Mode::pling)
            client_.fetchRandomPlingSkinAsync (std::move (onRandomDone));
        else
            client_.fetchRandomSkinAsync (shapedOnly_, std::move (onRandomDone));
    }

    void triggerImportLocal()
    {
        // Temporarily drop AlwaysOnTop so the OS file dialog is never occluded behind this window
        owner_.setAlwaysOnTop (false);
        fileChooser_ = std::make_unique<juce::FileChooser> (
            y2k::tr ("Import Winamp (.wsz / .zip) or WMP Freeform (.wmz) Skin"),
            juce::File::getSpecialLocation (juce::File::userDesktopDirectory),
            "*.wsz;*.zip;*.wmz");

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
                                       self->latestRequestedMd5_ = "__manual__";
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

    PinkXP::TitleBarCloseButton closeBtn_;
    juce::TextButton tabMuseumBtn_;
    juce::TextButton tabWmpBtn_;
    juce::TextButton tabWmpArchiveBtn_;
    juce::TextButton tabPlingBtn_;
    juce::TextButton tabLocalBtn_;
    juce::TextButton randomBtn_;
    juce::TextButton importBtn_;
    juce::TextButton resetBtn_;

    juce::TextEditor searchBox_;
    juce::TextButton searchBtn_;
    juce::TextButton shapedOnlyBtn_;
    std::vector<std::unique_ptr<juce::TextButton>> tagButtons_;
    std::vector<std::unique_ptr<juce::TextButton>> wmpTagButtons_;
    std::vector<std::unique_ptr<juce::TextButton>> wmpArchiveTagButtons_;
    std::vector<std::unique_ptr<juce::TextButton>> plingTagButtons_;

    juce::Rectangle<int> gridFrame_;
    juce::Viewport    viewport_;
    SkinCardGrid      grid_;
    NetworkErrorPanel errorPanel_;

    juce::Label        statusLabel_;
    juce::TextButton   refreshBtn_;
    juce::TextButton   openCacheDirBtn_;
    juce::TextButton   prevBtn_;
    juce::TextButton   nextBtn_;
    ThemedResizeCorner resizeCorner_;

    Mode         mode_ = Mode::museum;
    bool         shapedOnly_ = false;
    juce::String activeQuery_;
    juce::String lastSearchPlaceholder_;
    int          lastLayoutBucket_ = -1;
    int          pageIndex_ = 0;
    bool         hasMorePages_ = true;

    struct TrackedDownloadUi
    {
        juce::String displayName;
        juce::int64  bytesDownloaded = 0;
        juce::int64  totalBytes      = -1;
    };
    std::unordered_map<std::string, TrackedDownloadUi> trackedDownloads_;
    juce::String latestRequestedMd5_;

    int themeToken_ = -1;
    int langToken_  = -1;

    std::unique_ptr<juce::FileChooser> fileChooser_;
    std::unique_ptr<Y2KTooltipWindow>  tooltipWindow_;
};

// ============================================================================
// WinampSkinBrowserWindow
// ============================================================================
WinampSkinBrowserWindow::WinampSkinBrowserWindow (WinampSkinMuseumClient& sharedClient,
                                                  juce::Rectangle<int> anchorScreenBounds,
                                                  Callbacks callbacks)
    : juce::DocumentWindow (y2k::tr ("Winamp & WMP Skin Store"),
                            PinkXP::face,
                            0,
                            false /*addToDesktop*/),
      client_ (sharedClient),
      callbacks_ (callbacks)
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (true, false);
    setResizeLimits (660, 460, 1400, 1000);
    setDropShadowEnabled (false);
    setOpaque (true);
    setAlwaysOnTop (true);

    auto* content = new BrowserContent (*this, client_, callbacks);
    setContentOwned (content, false);

    const int w = 860;
    const int h = 620;
    const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
        *this, w, h, anchorScreenBounds, nullptr, false, 12);

    addToDesktop();
   #if JUCE_WINDOWS
    // Critical: force Software/GDI rendering on secondary Windows peer (matching CloseActionDialog.h)
    // to eliminate JUCE 8 Direct2D / OpenGL teardown deadlocks on window close.
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif
    setVisible (true);
    y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon, false, 8);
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

void WinampSkinBrowserWindow::switchToWmpTabForTest (const std::vector<MuseumSkinInfo>& mockItems)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->switchToWmpTabForTest (mockItems);
}

void WinampSkinBrowserWindow::switchToWmpArchiveTabForTest (const std::vector<MuseumSkinInfo>& mockItems)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->switchToWmpArchiveTabForTest (mockItems);
}

void WinampSkinBrowserWindow::switchToPlingTabForTest (const std::vector<MuseumSkinInfo>& mockItems)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->switchToPlingTabForTest (mockItems);
}

void WinampSkinBrowserWindow::setShapedOnlyForTest (bool enabled, const std::vector<MuseumSkinInfo>& mockItems)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->setShapedOnlyForTest (enabled, mockItems);
}

void WinampSkinBrowserWindow::setThumbnailForTest (const juce::String& md5, const juce::Image& img)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->setThumbnailForTest (md5, img);
}

void WinampSkinBrowserWindow::markThumbnailFailedForTest (const juce::String& md5)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->markThumbnailFailedForTest (md5);
}

void WinampSkinBrowserWindow::setDownloadProgressForTest (const juce::String& md5, float progress01)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->setDownloadProgressForTest (md5, progress01);
}

void WinampSkinBrowserWindow::clearDownloadProgressForTest (const juce::String& md5)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->clearDownloadProgressForTest (md5);
}

int WinampSkinBrowserWindow::getActiveDownloadBadgeCountForTest() const
{
    if (const auto* c = dynamic_cast<const BrowserContent*> (getContentComponent()))
        return c->getActiveDownloadBadgeCountForTest();
    return 0;
}

bool WinampSkinBrowserWindow::isCardDownloadingForTest (const juce::String& md5) const
{
    if (const auto* c = dynamic_cast<const BrowserContent*> (getContentComponent()))
        return c->isCardDownloadingForTest (md5);
    return false;
}

void WinampSkinBrowserWindow::triggerRefreshForTest()
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        c->triggerRefreshForTest();
}

bool WinampSkinBrowserWindow::isRefreshButtonVisibleForTest() const
{
    if (const auto* c = dynamic_cast<const BrowserContent*> (getContentComponent()))
        return c->isRefreshButtonVisibleForTest();
    return false;
}

juce::Rectangle<int> WinampSkinBrowserWindow::getRefreshButtonBoundsForTest() const
{
    if (const auto* c = dynamic_cast<const BrowserContent*> (getContentComponent()))
        return c->getRefreshButtonBoundsForTest();
    return {};
}

bool WinampSkinBrowserWindow::hasTooltipWindowForTest() const
{
    if (const auto* c = dynamic_cast<const BrowserContent*> (getContentComponent()))
        return c->hasTooltipWindowForTest();
    return false;
}

int WinampSkinBrowserWindow::getTooltipCountForTest() const
{
    if (const auto* c = dynamic_cast<const BrowserContent*> (getContentComponent()))
        return c->getTooltipCountForTest();
    return 0;
}

bool WinampSkinBrowserWindow::triggerDeleteLocalSkinByFileForTest (const juce::File& skinFile)
{
    if (auto* c = dynamic_cast<BrowserContent*> (getContentComponent()))
        return c->triggerDeleteLocalSkinByFileForTest (skinFile);
    return false;
}

juce::String WinampSkinBrowserWindow::getStatusTextForTest() const
{
    if (const auto* c = dynamic_cast<const BrowserContent*> (getContentComponent()))
        return c->getStatusTextForTest();
    return {};
}

} // namespace y2k::winamp
