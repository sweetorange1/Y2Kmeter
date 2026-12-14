// ============================================================================
// WorkshopBrowserWindow.cpp
//   Implementation of Y2K Meter's 4-tab Steam Workshop Browser & Publisher UI.
// ============================================================================
#include "source/ui/WorkshopBrowserWindow.h"
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KWorkshopWeb.h"
#include "source/audio/SupportedAudioFormats.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/WinWicImageLoader.h"

#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/UiPrefs.h"

#include <atomic>
#include <cmath>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace y2k::workshop_ui
{

namespace
{
    constexpr int kTitleBarH   = 26;
    constexpr int kCardGap     = 10;
    constexpr int kCardW       = 256;
    constexpr int kCardH       = 248;
    constexpr int kSteamPageSize = 50; // Steam ISteamUGC fixed page size
    constexpr int kWebPageSize   = 24; // Community Web Workshop page size

    int activeExplorePageSize() noexcept
    {
        return y2k::steam::workshop::isCommunitySourceActive() ? kWebPageSize : kSteamPageSize;
    }

    const char* const kDiscoveryTags[] = {
        "Mixing & Mastering",
        "Streaming & OBS",
        "Desktop Companion",
        "Music Visuals",
        "Minimal",
        "Fullscreen",
        "Stick Bar",
        "Dark",
        "Light"
    };
    const char* const kDiscoveryTagTips[] = {
        "Tag this preset for studio mixing, mastering, loudness, and metering workflows.",
        "Tag this preset for live streaming overlays, OBS capture, or chroma-key setups.",
        "Tag this preset for everyday desktop audio monitoring and music playback.",
        "Tag this preset for Milkdrop, Visual Stage, oscilloscopes, and music-reactive visuals.",
        "Tag this preset as a clean, compact, or low-clutter setup.",
        "Tag this preset as designed for full-screen or multi-meter wall displays.",
        "Tag this preset as designed for docked edge-bar (Stick mode) layouts.",
        "Tag this preset as a dark-background color scheme.",
        "Tag this preset as a light-background color scheme."
    };
    constexpr int kNumDiscoveryTags = (int) (sizeof (kDiscoveryTags) / sizeof (kDiscoveryTags[0]));
    static_assert (sizeof (kDiscoveryTagTips) / sizeof (kDiscoveryTagTips[0]) == kNumDiscoveryTags,
                   "Discovery tag tooltip table must match kDiscoveryTags");

    void openSteamClientOrBrowser (WorkshopBrowserWindow& ownerWin,
                                   const std::string& steamClientUri,
                                   const std::string& fallbackWebUrl)
    {
        if (steamClientUri.empty() && fallbackWebUrl.empty())
            return;

        // Release AlwaysOnTop so the Steam desktop client or browser window
        // pops cleanly in front of WorkshopBrowserWindow instead of behind it.
        ownerWin.yieldTopmostForExternalWindow();

        // Prefer the standalone Steam Desktop Client window via steam:// URI
        // (already signed in, never injects Steam Overlay over a compact Y2K
        // Meter main window). Fall back cleanly to the system default browser
        // when offline or if the steam:// protocol handler is unavailable.
        if (! y2k::steam::workshop::isCommunitySourceActive()
            && y2k::steam::workshop::available() && ! steamClientUri.empty())
        {
            if (juce::Process::openDocument (juce::String::fromUTF8 (steamClientUri.c_str()), {}))
                return;
        }

        if (! fallbackWebUrl.empty())
            juce::Process::openDocument (juce::String::fromUTF8 (fallbackWebUrl.c_str()), {});
    }

    void openWorkshopHubExternal (WorkshopBrowserWindow& ownerWin)
    {
        if (y2k::steam::workshop::isCommunitySourceActive())
        {
            openSteamClientOrBrowser (ownerWin, {}, y2k::steam::workshop::getWorkshopHubWebUrl());
            return;
        }
        openSteamClientOrBrowser (ownerWin,
                                  y2k::steam::workshop::getWorkshopHubSteamClientUrl(),
                                  y2k::steam::workshop::getWorkshopHubWebUrl());
    }

    void openLegalAgreementExternal (WorkshopBrowserWindow& ownerWin)
    {
        openSteamClientOrBrowser (ownerWin,
                                  y2k::steam::workshop::getLegalAgreementSteamClientUrl(),
                                  y2k::steam::workshop::getLegalAgreementWebUrl());
    }

    void openItemExternal (WorkshopBrowserWindow& ownerWin, y2k::steam::workshop::ItemId id)
    {
        if (id == 0)
            return;
        if (y2k::steam::workshop::isCommunitySourceActive() || y2k::steam::workshop::isCommunityItemId (id))
        {
            openSteamClientOrBrowser (ownerWin, {}, y2k::steam::workshop::getItemWebUrl (id));
            return;
        }
        openSteamClientOrBrowser (ownerWin,
                                  y2k::steam::workshop::getItemSteamClientUrl (id),
                                  y2k::steam::workshop::getItemWebUrl (id));
    }

    juce::File getWorkshopCacheRoot()
    {
        auto root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                        .getChildFile ("Y2Kmeter")
                        .getChildFile ("workshop_cache");
        root.createDirectory();
        return root;
    }

    juce::File getThumbCacheFile (y2k::steam::workshop::ItemId id, const juce::String& url)
    {
        auto dir = getWorkshopCacheRoot().getChildFile ("thumbs");
        dir.createDirectory();
        uint64_t h = 14695981039346656037ull;
        const auto utf8 = url.toRawUTF8();
        for (const char* p = utf8; p != nullptr && *p != '\0'; ++p)
        {
            h ^= static_cast<uint64_t> (static_cast<unsigned char> (*p));
            h *= 1099511628211ull;
        }
        return dir.getChildFile (juce::String ((juce::uint64) id) + "_" + juce::String::toHexString ((juce::int64) h) + ".img");
    }

    juce::String detectKindBadge (const y2k::steam::workshop::ItemInfo& item)
    {
        for (const auto& t : item.tags)
        {
            const auto s = juce::String::fromUTF8 (t.c_str()).trim().toLowerCase();
            if (s == "palette")    return "PALETTE";
            if (s == "layout")     return "LAYOUT";
            if (s == "full setup") return "FULL SETUP";
        }
        if (! item.metadata.empty())
        {
            const auto parsed = juce::JSON::parse (juce::String::fromUTF8 (item.metadata.c_str()));
            if (auto* obj = parsed.getDynamicObject())
                return y2k::preset::presetKindToTag (
                           y2k::preset::presetKindFromSlug (obj->getProperty ("kind").toString()))
                    .toUpperCase();
        }
        return "PRESET";
    }

    bool itemHasPalette (const y2k::steam::workshop::ItemInfo& item)
    {
        const auto badge = detectKindBadge (item);
        return badge == "PALETTE" || badge == "FULL SETUP";
    }

    struct ParsedItemMeta
    {
        int                      refCanvasW        = 0;
        int                      refCanvasH        = 0;
        int                      refWorkW          = 0;
        int                      refWorkH          = 0;
        y2k::preset::WindowMode  windowMode        = y2k::preset::WindowMode::autoInfer;
        bool                     isStickLayout     = false;
        int                      stickEdge         = 0;
        bool                     chromeHidden      = false;
        int                      floatingCount     = 0;
        int                      winampSkinCount   = 0;
        bool                     hasMilkdropPreset = false;
    };

    juce::String formatStickEdgeLabel (int stickEdge)
    {
        switch (juce::jlimit (0, 3, stickEdge))
        {
            case 1:  return y2k::tr ("Stick Bottom");
            case 2:  return y2k::tr ("Stick Left");
            case 3:  return y2k::tr ("Stick Right");
            case 0:
            default: return y2k::tr ("Stick Top");
        }
    }

    juce::String formatWindowModeBadge (y2k::preset::WindowMode mode, bool isStick, int stickEdge)
    {
        if (isStick || mode == y2k::preset::WindowMode::stick)
            return formatStickEdgeLabel (stickEdge);
        switch (mode)
        {
            case y2k::preset::WindowMode::fullscreen:      return y2k::tr ("Fullscreen");
            case y2k::preset::WindowMode::horizontalStrip: return y2k::tr ("H-Strip");
            case y2k::preset::WindowMode::verticalStrip:   return y2k::tr ("V-Strip");
            case y2k::preset::WindowMode::windowed:        return y2k::tr ("Window");
            case y2k::preset::WindowMode::autoInfer:
            default:                                       return {};
        }
    }

    ParsedItemMeta parseItemMetadata (const y2k::steam::workshop::ItemInfo& item)
    {
        ParsedItemMeta m;
        if (item.metadata.empty())
            return m;
        const auto parsed = juce::JSON::parse (juce::String::fromUTF8 (item.metadata.c_str()));
        if (auto* obj = parsed.getDynamicObject())
        {
            m.refCanvasW        = (int) obj->getProperty ("refCanvasW");
            m.refCanvasH        = (int) obj->getProperty ("refCanvasH");
            m.refWorkW          = (int) obj->getProperty ("refWorkW");
            m.refWorkH          = (int) obj->getProperty ("refWorkH");
            m.windowMode        = y2k::preset::windowModeFromSlug (obj->getProperty ("windowMode").toString());
            m.isStickLayout     = (bool) obj->getProperty ("isStickLayout");
            m.stickEdge         = juce::jlimit (0, 3, (int) obj->getProperty ("stickEdge"));
            m.chromeHidden      = (bool) obj->getProperty ("chromeHidden");
            m.floatingCount     = (int) obj->getProperty ("floatingCount");
            m.winampSkinCount   = (int) obj->getProperty ("winampSkinCount");
            m.hasMilkdropPreset = (bool) obj->getProperty ("hasMilkdropPreset");
        }
        return m;
    }

    juce::String formatAspectLabel (int w, int h, bool isStick, int stickEdge = 0,
                                    y2k::preset::WindowMode mode = y2k::preset::WindowMode::autoInfer)
    {
        if (w <= 0 || h <= 0)
            return {};
        const auto explicitTag = formatWindowModeBadge (mode, isStick, stickEdge);
        if (explicitTag.isNotEmpty())
            return explicitTag;

        const auto inferred = y2k::preset::inferWindowModeFromCanvas (false, w, h, 0, 0, 62);
        return formatWindowModeBadge (inferred, false, 0);
    }

    juce::String formatCompactCanvasBadge (const ParsedItemMeta& m)
    {
        if (m.refCanvasW <= 0 || m.refCanvasH <= 0)
            return {};
        juce::String s = juce::String (m.refCanvasW) + "x" + juce::String (m.refCanvasH);
        const auto aspect = formatAspectLabel (m.refCanvasW, m.refCanvasH, m.isStickLayout, m.stickEdge, m.windowMode);
        if (aspect.isNotEmpty())
            s << " " << aspect;
        return s;
    }

    // Minimal TextEditor LookAndFeel: blocks PinkXP ASCII bitmap font override
    // so CJK + Latin editing inside JUCE 8 DirectWrite TextEditor never garbles.
    class WorkshopEditorLookAndFeel final : public juce::LookAndFeel_V4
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

    void styleThemedEditor (juce::TextEditor& ed, const juce::String& placeholderEn, float fontPt = 13.0f)
    {
        const auto bg = PinkXP::content;
        const auto fg = PinkXP::readableInkOn (bg);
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

        const auto f = PinkXP::getNoteFont (fontPt);
        ed.setFont (f);
        ed.applyFontToAllText (f, true);
        ed.applyColourToAllText (fg, true);
        ed.setTextToShowWhenEmpty (y2k::tr (placeholderEn), fg.withAlpha (0.45f));
    }

    class ThemedResizeCorner final : public juce::ResizableCornerComponent,
                                     public juce::SettableTooltipClient
    {
    public:
        using juce::ResizableCornerComponent::ResizableCornerComponent;

        void paint (juce::Graphics& g) override
        {
            const int w = getWidth();
            const int h = getHeight();
            const auto lineDark = PinkXP::skinHairlineOn (PinkXP::face, 0.55f);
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

    // ========================================================================
    // WorkshopCardGrid: scrollable 16:9 card grid for Explore / Subscribed / Mine
    // ========================================================================
    class WorkshopCardGrid final : public juce::Component,
                                   public juce::SettableTooltipClient
    {
    public:
        enum class Mode { explore, subscribed, myPublished };

        std::function<void (const y2k::steam::workshop::ItemInfo&)> onPrimaryAction;
        std::function<void (const y2k::steam::workshop::ItemInfo&)> onApplyPublishedAction;
        std::function<void (const y2k::steam::workshop::ItemInfo&)> onSecondaryAction;
        std::function<void (const y2k::steam::workshop::ItemInfo&)> onSteamLinkClicked;
        std::function<void (const y2k::steam::workshop::ItemInfo&)> onCopyCodeClicked;
        std::function<void (const y2k::steam::workshop::ItemInfo&)> onVoteUpClicked;

        void setMode (Mode m)
        {
            mode_ = m;
            pendingDeleteConfirmId_ = 0;
            hoverIndex_ = -1;
            hoverBtn_   = HitBtn::none;
            setTooltip ({});
            repaint();
        }

        void setEmptyMessage (const juce::String& msg)
        {
            emptyMsg_ = msg;
            repaint();
        }

        void setItems (std::vector<y2k::steam::workshop::ItemInfo> items)
        {
            items_ = std::move (items);
            hoverIndex_ = -1;
            hoverBtn_   = HitBtn::none;
            pendingDeleteConfirmId_ = 0;
            setTooltip ({});
            const int vw = (getParentComponent() != nullptr && getParentComponent()->getWidth() > 0)
                               ? getParentComponent()->getWidth()
                               : (getWidth() > 0 ? getWidth() : 860);
            const int vh = (getParentComponent() != nullptr && getParentComponent()->getHeight() > 0)
                               ? getParentComponent()->getHeight()
                               : 260;
            updateGridSize (vw, vh);
            repaint();
        }

        void refreshLocalStates()
        {
            for (auto& it : items_)
                it.local = y2k::steam::workshop::getLocalItemState (it.id);
            refreshHoverTooltip();
            repaint();
        }

        void clearHoverTooltip()
        {
            setTooltip ({});
        }

        void setThumbnail (y2k::steam::workshop::ItemId id, const juce::Image& img)
        {
            if (img.isValid())
                thumbs_[id] = img;
            repaint();
        }

        void clearThumbnail (y2k::steam::workshop::ItemId id)
        {
            thumbs_.erase (id);
            repaint();
        }

        void clearAllThumbnails()
        {
            thumbs_.clear();
            repaint();
        }

        bool hasThumbnail (y2k::steam::workshop::ItemId id) const
        {
            auto it = thumbs_.find (id);
            return it != thumbs_.end() && it->second.isValid();
        }

        void setPendingApplyId (y2k::steam::workshop::ItemId id)
        {
            pendingAutoApplyId_ = id;
            repaint();
        }

        void markVotedUp (y2k::steam::workshop::ItemId id)
        {
            if (id == 0)
                return;
            const bool firstVote = votedUpIds_.insert (id).second;
            if (firstVote)
            {
                for (auto& it : items_)
                    if (it.id == id)
                        ++it.votesUp;
            }
            repaint();
        }

        void updateGridSize (int viewportWidth, int viewportHeight = 260)
        {
            const int availW = juce::jmax (kCardW + kCardGap * 2, viewportWidth);
            cols_ = juce::jmax (1, (availW - kCardGap) / (kCardW + kCardGap));
            const int rows = ((int) items_.size() + cols_ - 1) / cols_;
            const int totalH = juce::jmax (juce::jmax (220, viewportHeight), rows * (kCardH + kCardGap) + kCardGap);
            setSize (availW, totalH);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PinkXP::content);
            const auto contentInk = PinkXP::readableInkOn (PinkXP::content);

            if (items_.empty())
            {
                g.setColour (contentInk.withAlpha (0.68f));
                g.setFont (PinkXP::getNoteFont (13.5f));
                g.drawFittedText (emptyMsg_, getLocalBounds().reduced (28),
                                  juce::Justification::centred, 4, 0.9f);
                return;
            }

            const int cardW = juce::jmax (210, (getWidth() - kCardGap * (cols_ + 1)) / cols_);
            const auto titleFont     = PinkXP::getNoteFont (12.5f, juce::Font::bold);
            const auto metaFont      = PinkXP::getNoteFont (10.5f);
            const auto badgeFont     = PinkXP::getNoteFont (9.5f);
            const auto badgeBoldFont = PinkXP::getNoteFont (9.5f, juce::Font::bold);
            const auto cardInk       = PinkXP::readableInkOn (PinkXP::btnFace);

            for (int i = 0; i < (int) items_.size(); ++i)
            {
                const auto card = cardRectFor (i, cardW);
                if (! g.getClipBounds().intersects (card))
                    continue;

                const auto& item   = items_[(size_t) i];
                const bool hovered = (i == hoverIndex_);
                const auto fill = hovered ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.12f)
                                          : PinkXP::btnFace;
                PinkXP::drawRaised (g, card, fill);

                if (hovered)
                {
                    g.setColour (PinkXP::sel);
                    g.drawRect (card, 2);
                }

                // 16:9 thumbnail box
                const auto thumbRect = card.reduced (6).removeFromTop ((cardW - 12) * 9 / 16);
                g.setColour (PinkXP::desktop.darker (0.25f));
                g.fillRect (thumbRect);

                auto thumbIt = thumbs_.find (item.id);
                if (thumbIt != thumbs_.end() && thumbIt->second.isValid())
                {
                    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
                    g.drawImageWithin (thumbIt->second,
                                       thumbRect.getX(), thumbRect.getY(),
                                       thumbRect.getWidth(), thumbRect.getHeight(),
                                       juce::RectanglePlacement::centred);
                }
                else
                {
                    g.setColour (PinkXP::readableInkOn (PinkXP::desktop.darker (0.25f)).withAlpha (0.55f));
                    g.setFont (metaFont);
                    g.drawText (item.previewUrl.empty() ? y2k::tr ("No preview")
                                                        : y2k::tr ("Loading preview..."),
                                thumbRect, juce::Justification::centred, false);
                }

                g.setColour (PinkXP::dark);
                g.drawRect (thumbRect, 1);

                // Top-left type badge
                const auto kindText = y2k::tr (detectKindBadge (item));
                const int kindW = juce::jlimit (46, thumbRect.getWidth() / 2,
                                                (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, kindText)) + 12);
                const juce::Rectangle<int> kindBadge (thumbRect.getX() + 4, thumbRect.getY() + 4, kindW, 17);
                g.setColour (PinkXP::sel);
                g.fillRect (kindBadge);
                g.setColour (PinkXP::dark);
                g.drawRect (kindBadge, 1);
                g.setColour (PinkXP::readableInkOn (PinkXP::sel));
                g.setFont (badgeFont);
                g.drawText (kindText, kindBadge, juce::Justification::centred, false);

                // Top-right state badge (PENDING REVIEW / REJECTED / DOWNLOADING / READY / SUB)
                const bool isPendingSub  = (item.submissionStatus == y2k::steam::workshop::SubmissionStatus::pending);
                const bool isRejectedSub = (item.submissionStatus == y2k::steam::workshop::SubmissionStatus::rejected);
                const bool isUnapproved  = isPendingSub || isRejectedSub;
                const bool isAutoApply   = (item.id != 0 && item.id == pendingAutoApplyId_);

                juce::String stateText;
                juce::Colour stateBg = PinkXP::ok;
                if (isPendingSub)
                {
                    stateText = y2k::tr ("PENDING REVIEW");
                    stateBg   = PinkXP::warn;
                }
                else if (isRejectedSub)
                {
                    stateText = y2k::tr ("REJECTED");
                    stateBg   = PinkXP::danger;
                }
                else if (item.local.downloading || isAutoApply)
                {
                    int pct = 0;
                    if (item.local.bytesTotal > 0)
                        pct = (int) juce::jlimit<uint64_t> (0, 100, item.local.bytesDownloaded * 100 / item.local.bytesTotal);
                    stateText = pct > 0 ? (juce::String (pct) + "%") : y2k::tr ("DL...");
                    stateBg   = PinkXP::accent2;
                }
                else if (item.local.installed)
                {
                    stateText = y2k::tr ("READY");
                    stateBg   = PinkXP::ok;
                }
                else if (item.local.subscribed)
                {
                    stateText = y2k::tr ("SUB");
                    stateBg   = PinkXP::warn;
                }

                int stateBadgeLeft = thumbRect.getRight() - 4;
                if (stateText.isNotEmpty())
                {
                    const int stW = juce::jlimit (38, 108,
                                                  (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, stateText)) + 10);
                    const juce::Rectangle<int> stBadge (thumbRect.getRight() - stW - 4, thumbRect.getY() + 4, stW, 17);
                    stateBadgeLeft = stBadge.getX() - 4;
                    g.setColour (stateBg);
                    g.fillRect (stBadge);
                    g.setColour (PinkXP::dark);
                    g.drawRect (stBadge, 1);
                    g.setColour (PinkXP::readableInkOn (stateBg));
                    g.setFont (badgeFont);
                    g.drawText (stateText, stBadge, juce::Justification::centred, false);
                }

                // Featured / Staff Pick badge next to type badge (hard-edge pixel badge)
                bool isFeatured = false;
                for (const auto& t : item.tags)
                {
                    if (juce::String::fromUTF8 (t.c_str()).trim().equalsIgnoreCase ("Featured"))
                    {
                        isFeatured = true;
                        break;
                    }
                }
                if (isFeatured && ! isUnapproved)
                {
                    const auto featText = juce::String::fromUTF8 ("\xe2\x98\x85 ") + y2k::tr ("STAFF PICK");
                    const int availW = stateBadgeLeft - (kindBadge.getRight() + 4);
                    const int featW = juce::jmin (availW,
                                                  (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, featText)) + 10);
                    if (featW >= 42)
                    {
                        const juce::Rectangle<int> featBadge (kindBadge.getRight() + 4, thumbRect.getY() + 4, featW, 17);
                        g.setColour (PinkXP::warn);
                        g.fillRect (featBadge);
                        g.setColour (PinkXP::dark);
                        g.drawRect (featBadge, 1);
                        g.setColour (PinkXP::readableInkOn (PinkXP::warn));
                        g.setFont (badgeFont);
                        g.drawText (featText, featBadge, juce::Justification::centred, true);
                    }
                }

                // Bottom-left automatic geometry/aspect pill & bundled Winamp skin pill
                const auto parsedMeta = parseItemMetadata (item);
                const auto kindUpper  = detectKindBadge (item);
                if (kindUpper != "PALETTE")
                {
                    int pillX = thumbRect.getX() + 4;
                    const int pillY = thumbRect.getBottom() - 19;
                    const auto geoText = formatCompactCanvasBadge (parsedMeta);
                    if (geoText.isNotEmpty())
                    {
                        const int gw = juce::jlimit (48, thumbRect.getWidth() - 56,
                                                     (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, geoText)) + 10);
                        const juce::Rectangle<int> geoBadge (pillX, pillY, gw, 15);
                        g.setColour (PinkXP::dark.withAlpha (0.86f));
                        g.fillRect (geoBadge);
                        g.setColour (PinkXP::hl.withAlpha (0.65f));
                        g.drawRect (geoBadge, 1);
                        g.setColour (juce::Colours::white);
                        g.setFont (badgeFont);
                        g.drawText (geoText, geoBadge, juce::Justification::centred, true);
                        pillX = geoBadge.getRight() + 4;
                    }
                    if (parsedMeta.winampSkinCount > 0 && pillX + 38 < thumbRect.getRight() - 4)
                    {
                        const auto skTxt = y2k::tr ("+SKIN");
                        const int sw = juce::jlimit (36, thumbRect.getRight() - 4 - pillX,
                                                     (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, skTxt)) + 8);
                        const juce::Rectangle<int> skBadge (pillX, pillY, sw, 15);
                        g.setColour (PinkXP::accent2);
                        g.fillRect (skBadge);
                        g.setColour (PinkXP::dark);
                        g.drawRect (skBadge, 1);
                        g.setColour (PinkXP::readableInkOn (PinkXP::accent2));
                        g.setFont (badgeFont);
                        g.drawText (skTxt, skBadge, juce::Justification::centred, true);
                    }
                }

                // Title & meta rows
                auto infoArea = card.reduced (6);
                infoArea.removeFromTop (thumbRect.getHeight() + 4);

                const auto titleStr = item.title.empty()
                                          ? ("#" + juce::String ((juce::uint64) item.id))
                                          : juce::String::fromUTF8 (item.title.c_str());
                g.setColour (cardInk);
                g.setFont (titleFont);
                g.drawText (titleStr, infoArea.removeFromTop (18), juce::Justification::centredLeft, true);

                juce::String metaLine;
                const auto sepDot = juce::String::fromUTF8 ("  \xc2\xb7  ");
                if (isPendingSub)
                {
                    metaLine = y2k::tr ("Pending Review");
                    if (! item.submissionCode.empty())
                        metaLine << sepDot << juce::String::fromUTF8 (item.submissionCode.c_str());
                }
                else if (isRejectedSub)
                {
                    metaLine = y2k::tr ("Rejected");
                    if (! item.rejectReason.empty())
                        metaLine << sepDot << juce::String::fromUTF8 (item.rejectReason.c_str());
                    else if (! item.submissionCode.empty())
                        metaLine << sepDot << juce::String::fromUTF8 (item.submissionCode.c_str());
                }
                else
                {
                    if (! item.authorName.empty())
                        metaLine << juce::String::fromUTF8 (item.authorName.c_str());
                    if (item.votesUp > 0 || item.subscriptions > 0)
                    {
                        if (metaLine.isNotEmpty()) metaLine << "  ";
                        metaLine << "+" << (int) item.votesUp << "  DL:" << (juce::int64) item.subscriptions;
                    }
                    if (metaLine.isEmpty())
                        metaLine = "ID: " + juce::String ((juce::uint64) item.id);
                }

                g.setColour (cardInk.withAlpha (0.72f));
                g.setFont (metaFont);
                g.drawText (metaLine, infoArea.removeFromTop (16), juce::Justification::centredLeft, true);

                // Action buttons row at bottom
                const auto btnRow = card.reduced (6).removeFromBottom (22);
                ButtonRects rects = computeButtons (btnRow, item);

                auto drawMiniBtn = [&] (juce::Rectangle<int> r, const juce::String& label,
                                        HitBtn kind, bool primary, bool dangerStyle = false)
                {
                    if (r.isEmpty())
                        return;
                    const bool isHov = hovered && (hoverBtn_ == kind);
                    juce::Colour bg = primary ? PinkXP::sel : PinkXP::face;
                    if (dangerStyle) bg = PinkXP::danger;
                    if (isHov) bg = bg.brighter (0.14f);
                    PinkXP::drawRaised (g, r, bg);
                    g.setColour (PinkXP::readableInkOn (bg));
                    g.setFont (badgeBoldFont);
                    g.drawText (label, r, juce::Justification::centred, true);
                };

                // My Published / My Submissions: pending/rejected cards show [Apply] [Edit & Resubmit] [Withdraw]
                if (mode_ == Mode::myPublished && isUnapproved)
                {
                    if (! rects.apply.isEmpty())
                        drawMiniBtn (rects.apply, y2k::tr ("Apply"), HitBtn::apply, false);
                    drawMiniBtn (rects.primary, y2k::tr ("Edit & Resubmit"), HitBtn::primary, true);
                }
                else if (mode_ == Mode::myPublished && ! rects.apply.isEmpty())
                {
                    const bool isDl = item.local.downloading || isAutoApply;
                    const juce::String applyLbl = isDl ? y2k::tr ("Downloading...") : y2k::tr ("Apply");
                    drawMiniBtn (rects.apply, applyLbl, HitBtn::apply, true);
                    drawMiniBtn (rects.primary, y2k::tr ("Update"), HitBtn::primary, false);
                }
                else
                {
                    // Primary button label (Explore / Subscribed)
                    juce::String primaryLbl;
                    if (item.local.downloading || isAutoApply)
                        primaryLbl = y2k::tr ("Downloading...");
                    else if (item.local.installed && ! item.local.needsUpdate)
                        primaryLbl = y2k::tr ("Apply");
                    else if (item.local.installed && item.local.needsUpdate)
                        primaryLbl = y2k::tr ("Update");
                    else if (item.local.subscribed)
                        primaryLbl = y2k::tr ("Download");
                    else
                        primaryLbl = y2k::tr ("Sub & Apply");

                    drawMiniBtn (rects.primary, primaryLbl, HitBtn::primary, true);
                }

                // Secondary button (+Theme in Explore, Unsub in Subscribed, Withdraw/Delete in My Published)
                if (! rects.secondary.isEmpty())
                {
                    juce::String secLbl;
                    bool isDanger = false;
                    if (mode_ == Mode::myPublished)
                    {
                        isDanger = (item.id != 0 && pendingDeleteConfirmId_ == item.id);
                        secLbl   = isDanger ? y2k::tr ("Confirm?")
                                            : y2k::tr (isUnapproved ? "Withdraw" : "Delete");
                    }
                    else if (mode_ == Mode::subscribed)
                    {
                        secLbl = y2k::tr ("Unsub");
                    }
                    else
                    {
                        secLbl = y2k::tr ("+Theme");
                    }
                    drawMiniBtn (rects.secondary, secLbl, HitBtn::secondary, false, isDanger);
                }

                // Permanent "+1" vote button (Explore & Subscribed — never displaced by "+Theme")
                if (! rects.vote.isEmpty())
                {
                    const bool voted = votedUpIds_.count (item.id) > 0;
                    const bool isHov = hovered && (hoverBtn_ == HitBtn::vote);
                    juce::Colour bg  = voted ? PinkXP::ok : PinkXP::face;
                    if (isHov) bg = bg.brighter (0.14f);
                    PinkXP::drawRaised (g, rects.vote, bg);
                    g.setColour (PinkXP::readableInkOn (bg));
                    g.setFont (badgeBoldFont);
                    g.drawText (y2k::tr ("+1"), rects.vote, juce::Justification::centred, true);
                }

                // Copy Y2K-WKS:// short code button (every card, both Steam & Community Web)
                if (! rects.copyCode.isEmpty())
                    drawMiniBtn (rects.copyCode, y2k::tr ("Code"), HitBtn::copyCode, false);

                // Steam client / Community Web link button (hidden on pending/rejected cards not yet live)
                if (! rects.steam.isEmpty())
                {
                    const bool isComm = y2k::steam::workshop::isCommunitySourceActive()
                                     || y2k::steam::workshop::isCommunityItemId (item.id);
                    drawMiniBtn (rects.steam, isComm ? y2k::tr ("Web") : juce::String ("Steam"), HitBtn::steam, false);
                }
            }
        }

        void mouseMove (const juce::MouseEvent& e) override { updateHover (e.getPosition()); }
        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverIndex_ != -1 || hoverBtn_ != HitBtn::none)
            {
                hoverIndex_ = -1;
                hoverBtn_   = HitBtn::none;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                setTooltip ({});
                repaint();
            }
            else if (getTooltip().isNotEmpty())
            {
                setTooltip ({});
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            updateHover (e.getPosition());
            if (hoverIndex_ < 0 || hoverIndex_ >= (int) items_.size())
                return;

            const auto item = items_[(size_t) hoverIndex_];
            if (hoverBtn_ == HitBtn::apply)
            {
                pendingDeleteConfirmId_ = 0;
                if (onApplyPublishedAction) onApplyPublishedAction (item);
                return;
            }
            if (hoverBtn_ == HitBtn::steam)
            {
                if (onSteamLinkClicked) onSteamLinkClicked (item);
                return;
            }
            if (hoverBtn_ == HitBtn::copyCode)
            {
                if (onCopyCodeClicked) onCopyCodeClicked (item);
                return;
            }
            if (hoverBtn_ == HitBtn::vote)
            {
                if (onVoteUpClicked) onVoteUpClicked (item);
                return;
            }
            if (hoverBtn_ == HitBtn::secondary)
            {
                if (mode_ == Mode::myPublished)
                {
                    if (item.id == 0 || pendingDeleteConfirmId_ != item.id)
                    {
                        pendingDeleteConfirmId_ = item.id;
                        refreshHoverTooltip();
                        repaint();
                        return;
                    }
                    pendingDeleteConfirmId_ = 0;
                    refreshHoverTooltip();
                    if (onSecondaryAction) onSecondaryAction (item);
                    return;
                }
                if (onSecondaryAction) onSecondaryAction (item);
                return;
            }

            // Clicking primary button or card body triggers primary action
            if (onPrimaryAction)
                onPrimaryAction (item);
        }

    private:
        enum class HitBtn { none, apply, primary, secondary, vote, copyCode, steam };

        struct ButtonRects
        {
            juce::Rectangle<int> apply;
            juce::Rectangle<int> primary;
            juce::Rectangle<int> secondary;
            juce::Rectangle<int> vote;
            juce::Rectangle<int> copyCode;
            juce::Rectangle<int> steam;
        };

        juce::Rectangle<int> cardRectFor (int index, int cardW) const
        {
            const int col = index % cols_;
            const int row = index / cols_;
            return { kCardGap + col * (cardW + kCardGap),
                     kCardGap + row * (kCardH + kCardGap),
                     cardW, kCardH };
        }

        ButtonRects computeButtons (juce::Rectangle<int> row, const y2k::steam::workshop::ItemInfo& item) const
        {
            ButtonRects r;
            const bool compact = row.getWidth() < 246;
            const int gap    = compact ? 2 : 4;
            const int steamW = compact ? 34 : 38;
            const int codeW  = compact ? 34 : 38;

            if (mode_ == Mode::myPublished)
            {
                const bool isUnapproved = (item.submissionStatus != y2k::steam::workshop::SubmissionStatus::published);
                if (isUnapproved)
                {
                    const int delW = compact ? 48 : 56;
                    r.secondary = row.removeFromRight (delW);
                    row.removeFromRight (gap);
                    if (item.local.installed)
                    {
                        const int applyW = compact ? 44 : 52;
                        r.apply = row.removeFromLeft (applyW);
                        row.removeFromLeft (gap);
                    }
                    r.primary = row;
                    return r;
                }

                const int delW = compact ? 40 : 46;
                const int updW = compact ? 44 : 52;
                r.steam     = row.removeFromRight (steamW); row.removeFromRight (gap);
                if (item.id != 0 && ! y2k::steam::workshop::isCommunitySubmissionId (item.id))
                {
                    r.copyCode = row.removeFromRight (codeW); row.removeFromRight (gap);
                }
                r.secondary = row.removeFromRight (delW);   row.removeFromRight (gap);
                r.primary   = row.removeFromRight (updW);   row.removeFromRight (gap);
                r.apply     = row;
                return r;
            }

            const int voteW = compact ? 26 : 30;
            r.steam    = row.removeFromRight (steamW); row.removeFromRight (gap);
            if (item.id != 0)
            {
                r.copyCode = row.removeFromRight (codeW); row.removeFromRight (gap);
            }
            r.vote     = row.removeFromRight (voteW);  row.removeFromRight (gap);

            if (mode_ == Mode::subscribed)
            {
                const int unsubW = compact ? 38 : 44;
                r.secondary = row.removeFromRight (unsubW);
                row.removeFromRight (gap);
                r.primary = row;
                return r;
            }

            // Explore: "+Theme" appears alongside (never replacing) the permanent "+1" vote button
            if (itemHasPalette (item))
            {
                const int themeW = compact ? 42 : 48;
                r.secondary = row.removeFromRight (themeW);
                row.removeFromRight (gap);
            }
            r.primary = row;
            return r;
        }

        void updateHover (juce::Point<int> p)
        {
            const int cardW = juce::jmax (210, (getWidth() - kCardGap * (cols_ + 1)) / cols_);
            int newIdx = -1;
            HitBtn newBtn = HitBtn::none;

            for (int i = 0; i < (int) items_.size(); ++i)
            {
                const auto card = cardRectFor (i, cardW);
                if (card.contains (p))
                {
                    newIdx = i;
                    const auto rects = computeButtons (card.reduced (6).removeFromBottom (22),
                                                       items_[(size_t) i]);
                    if (rects.steam.contains (p))          newBtn = HitBtn::steam;
                    else if (rects.copyCode.contains (p))  newBtn = HitBtn::copyCode;
                    else if (rects.vote.contains (p))      newBtn = HitBtn::vote;
                    else if (rects.secondary.contains (p)) newBtn = HitBtn::secondary;
                    else if (rects.primary.contains (p))   newBtn = HitBtn::primary;
                    else if (rects.apply.contains (p))     newBtn = HitBtn::apply;
                    break;
                }
            }

            if (newIdx != hoverIndex_ || newBtn != hoverBtn_)
            {
                hoverIndex_ = newIdx;
                hoverBtn_   = newBtn;
                setMouseCursor (newIdx >= 0 ? juce::MouseCursor::PointingHandCursor
                                            : juce::MouseCursor::NormalCursor);
                refreshHoverTooltip();
                repaint();
            }
        }

        void refreshHoverTooltip()
        {
            if (hoverIndex_ < 0 || hoverIndex_ >= (int) items_.size())
            {
                setTooltip ({});
                return;
            }

            const auto& item = items_[(size_t) hoverIndex_];

            if (hoverBtn_ == HitBtn::copyCode)
            {
                const auto ptr = y2k::steam::workshop::formatWorkshopPointer (item.id);
                setTooltip (y2k::help::make ("Copy Workshop Short Code",
                    "Copy " + juce::String (ptr) + " to clipboard so anyone can paste it into Y2K Meter to apply in 1 click."));
                return;
            }

            const bool isComm = y2k::steam::workshop::isCommunitySourceActive()
                             || y2k::steam::workshop::isCommunityItemId (item.id);

            if (hoverBtn_ == HitBtn::steam)
            {
                if (isComm)
                    setTooltip (y2k::help::make ("Open in Community Web",
                        "Open this preset on the Community Workshop web page in your browser to view details or share its link."));
                else
                    setTooltip (y2k::help::make ("Open Item on Steam",
                        "Open this preset's Steam Workshop page in a separate Steam client window (or your browser) to view comments, ratings, or report issues."));
                return;
            }

            if (hoverBtn_ == HitBtn::vote)
            {
                if (isComm)
                    setTooltip (y2k::help::make ("Upvote Preset",
                        "Give this preset a thumbs-up vote in the Community Workshop."));
                else
                    setTooltip (y2k::help::make ("Upvote on Steam",
                        "Give this Workshop preset a thumbs-up vote on Steam."));
                return;
            }

            const bool isPendingSub  = (item.submissionStatus == y2k::steam::workshop::SubmissionStatus::pending);
            const bool isRejectedSub = (item.submissionStatus == y2k::steam::workshop::SubmissionStatus::rejected);
            const bool isUnapproved  = isPendingSub || isRejectedSub;
            const bool isAutoApply   = (item.id != 0 && item.id == pendingAutoApplyId_);

            if (hoverBtn_ == HitBtn::secondary)
            {
                if (mode_ == Mode::myPublished)
                {
                    if (isUnapproved)
                    {
                        if (item.id != 0 && pendingDeleteConfirmId_ == item.id)
                            setTooltip (y2k::help::make ("Confirm Withdraw",
                                "Click again to withdraw this pending submission and remove its local draft."));
                        else
                            setTooltip (y2k::help::make ("Withdraw Submission",
                                "Cancel this pending review submission (requires a second click to confirm)."));
                    }
                    else if (item.id != 0 && pendingDeleteConfirmId_ == item.id)
                        setTooltip (y2k::help::make ("Confirm Permanent Delete",
                            "Click again to permanently delete this item from Steam Workshop. This cannot be undone."));
                    else
                        setTooltip (y2k::help::make ("Delete Workshop Item",
                            "Remove this published item from Steam Workshop (requires a second click to confirm)."));
                }
                else if (mode_ == Mode::subscribed)
                {
                    if (isComm)
                        setTooltip (y2k::help::make ("Remove Saved Preset",
                            "Remove this preset from your local saved list and clear its cached files."));
                    else
                        setTooltip (y2k::help::make ("Unsubscribe",
                            "Unsubscribe from this preset on Steam Workshop and remove it from your Subscribed list."));
                }
                else
                {
                    setTooltip (y2k::help::make ("Save Palette to My Themes",
                        "Save this preset's color theme into your local Palette Studio 'My Themes' library (subscribe/download first if needed)."));
                }
                return;
            }

            if (hoverBtn_ == HitBtn::apply)
            {
                if (isUnapproved)
                    setTooltip (y2k::help::make ("Apply Local Draft",
                        "Load this pending submission onto your live workspace so you can tweak it before clicking 'Edit & Resubmit'."));
                else if (item.local.downloading || isAutoApply)
                    setTooltip (y2k::help::make ("Downloading Preset",
                        isComm ? "Downloading this preset from the Community Workshop. It will be applied automatically once finished."
                               : "Steam is downloading this Workshop preset. It will be applied automatically once finished."));
                else if (item.local.installed && ! item.local.needsUpdate)
                    setTooltip (y2k::help::make ("Apply Preset",
                        "Hot-apply this published Workshop preset immediately with zero restart. Click Revert or press Ctrl+Z to undo."));
                else
                    setTooltip (y2k::help::make ("Apply Preset",
                        isComm ? "Download this preset from the Community Workshop and hot-apply it live (undoable with Revert or Ctrl+Z)."
                               : "Download this published preset from Steam Workshop and hot-apply it live (undoable with Revert or Ctrl+Z)."));
                return;
            }

            if (hoverBtn_ == HitBtn::primary)
            {
                if (mode_ == Mode::myPublished)
                {
                    if (isUnapproved)
                        setTooltip (y2k::help::make ("Edit & Resubmit",
                            "Open this submission in '+ Publish' to adjust your preset, title, description, tags, or cover and resubmit for review."));
                    else
                        setTooltip (y2k::help::make ("Update Published Item",
                            "Open this item in the '+ Publish' tab so you can upload an updated preset, preview, or change note."));
                }
                else if (item.local.installed)
                    setTooltip (y2k::help::make ("Apply Preset",
                        "Hot-apply this downloaded Workshop preset immediately with zero restart. Click Revert or press Ctrl+Z to undo."));
                else if (item.local.downloading || isAutoApply)
                    setTooltip (y2k::help::make ("Downloading Preset",
                        isComm ? "Downloading this preset from the Community Workshop. It will be applied automatically once finished."
                               : "Steam is downloading this Workshop preset. It will be applied automatically once finished."));
                else if (item.local.subscribed)
                    setTooltip (y2k::help::make ("Download & Apply",
                        isComm ? "Download this saved preset from the Community Workshop now and apply it automatically when ready."
                               : "Request Steam to download this subscribed preset now and apply it automatically when ready."));
                else
                    setTooltip (y2k::help::make (isComm ? "Download & Apply" : "Subscribe & Apply",
                        isComm ? "Save and download this preset from the Community Workshop, then hot-apply it live (undoable with Revert or Ctrl+Z)."
                               : "Subscribe to this preset on Steam Workshop, download it via Steam, and hot-apply it live (undoable with Revert or Ctrl+Z)."));
                return;
            }

            // Card body / thumbnail hover: show preset summary + click action hint
            const auto titleStr = item.title.empty()
                                      ? ("#" + juce::String ((juce::uint64) item.id))
                                      : juce::String::fromUTF8 (item.title.c_str());

            juce::String body;
            const auto kindUpper = detectKindBadge (item);
            body << y2k::tr ("Type: ") << y2k::tr (kindUpper);
            if (! item.authorName.empty())
                body << "  |  " << y2k::tr ("Author: ") << juce::String::fromUTF8 (item.authorName.c_str());

            const auto pm = parseItemMetadata (item);
            if (kindUpper != "PALETTE" && pm.refCanvasW > 0 && pm.refCanvasH > 0)
            {
                body << "\n" << y2k::tr ("Canvas: ") << formatCompactCanvasBadge (pm);
                juce::StringArray extras;
                if (pm.floatingCount > 0)
                    extras.add (y2k::trf ("{0} floating", pm.floatingCount));
                if (pm.chromeHidden)
                    extras.add (y2k::tr ("Auto-Hide Bar"));
                if (pm.winampSkinCount > 0)
                    extras.add (y2k::tr ("Winamp skin"));
                if (pm.hasMilkdropPreset)
                    extras.add (y2k::tr ("Built-in MilkDrop"));
                if (! extras.isEmpty())
                    body << "  |  " << extras.joinIntoString (", ");
            }

            if (! item.description.empty())
            {
                auto desc = juce::String::fromUTF8 (item.description.c_str())
                                .replaceCharacters ("\r\n\t", "   ")
                                .trim();
                while (desc.contains ("  "))
                    desc = desc.replace ("  ", " ");
                if (desc.length() > 120)
                    desc = desc.substring (0, 117).trimEnd() + "...";
                if (desc.isNotEmpty())
                    body << "\n" << desc;
            }

            body << "\n";
            if (isPendingSub)
                body << y2k::tr ("Awaiting manual review. Click card to adjust your preset and resubmit anytime.");
            else if (isRejectedSub)
                body << y2k::tr ("Not approved yet. Click card to adjust your preset and resubmit for review.");
            else if (mode_ == Mode::myPublished)
                body << y2k::tr ("Click card to open in '+ Publish' for editing or pushing an update.");
            else if (item.local.installed)
                body << y2k::tr ("Downloaded locally. Click card to hot-apply immediately.");
            else if (item.local.downloading || isAutoApply)
                body << y2k::tr (isComm ? "Downloading from Community Workshop..." : "Downloading via Steam...");
            else if (item.local.subscribed)
                body << y2k::tr ("Subscribed. Click card to download and apply.");
            else
                body << y2k::tr ("Click card to subscribe, download, and hot-apply.");

            setTooltip (y2k::help::make (titleStr, body));
        }

        Mode mode_ = Mode::explore;
        int  cols_ = 3;
        int  hoverIndex_ = -1;
        HitBtn hoverBtn_ = HitBtn::none;
        y2k::steam::workshop::ItemId pendingDeleteConfirmId_ = 0;
        y2k::steam::workshop::ItemId pendingAutoApplyId_     = 0;
        juce::String emptyMsg_;
        std::vector<y2k::steam::workshop::ItemInfo> items_;
        std::unordered_map<y2k::steam::workshop::ItemId, juce::Image> thumbs_;
        std::unordered_set<y2k::steam::workshop::ItemId> votedUpIds_;
    };

    // Simple 16:9 preview image display panel for the Publish tab
    class PublishPreviewPanel final : public juce::Component,
                                      public juce::SettableTooltipClient
    {
    public:
        void setImage (const juce::Image& img)
        {
            image_ = img;
            repaint();
        }

        const juce::Image& getImage() const noexcept { return image_; }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds();
            PinkXP::drawSunken (g, r, PinkXP::desktop.darker (0.2f));
            auto inner = r.reduced (3);
            if (image_.isValid())
            {
                g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
                g.drawImageWithin (image_, inner.getX(), inner.getY(),
                                   inner.getWidth(), inner.getHeight(),
                                   juce::RectanglePlacement::centred);
            }
            else
            {
                g.setColour (PinkXP::readableInkOn (PinkXP::desktop.darker (0.2f)).withAlpha (0.65f));
                g.setFont (PinkXP::getNoteFont (12.0f));
                g.drawText (y2k::tr ("Generating 16:9 preview..."), inner,
                            juce::Justification::centred, false);
            }
        }

    private:
        juce::Image image_;
    };

    struct ActiveThumbStreams
    {
        std::mutex mutex;
        bool       shuttingDown = false;
        std::vector<std::shared_ptr<juce::WebInputStream>> streams;

        bool tryAdd (const std::shared_ptr<juce::WebInputStream>& s)
        {
            if (s == nullptr) return false;
            std::lock_guard<std::mutex> lk (mutex);
            if (shuttingDown)
                return false;
            streams.push_back (s);
            return true;
        }

        void remove (const juce::WebInputStream* raw)
        {
            if (raw == nullptr) return;
            std::lock_guard<std::mutex> lk (mutex);
            streams.erase (std::remove_if (streams.begin(), streams.end(),
                                           [raw] (const auto& p) { return p.get() == raw; }),
                           streams.end());
        }

        std::vector<std::shared_ptr<juce::WebInputStream>> shutdownAndTakeAll()
        {
            std::vector<std::shared_ptr<juce::WebInputStream>> out;
            std::lock_guard<std::mutex> lk (mutex);
            shuttingDown = true;
            out.swap (streams);
            return out;
        }
    };

    // Background preview thumbnail downloader job (fast-abort on window close)
    class ThumbFetchJob final : public juce::ThreadPoolJob
    {
    public:
        ThumbFetchJob (y2k::steam::workshop::ItemId id,
                       juce::String url,
                       std::shared_ptr<std::atomic<bool>> alive,
                       std::shared_ptr<ActiveThumbStreams> activeStreams,
                       std::function<void (y2k::steam::workshop::ItemId, juce::Image)> onDone)
            : juce::ThreadPoolJob ("WorkshopThumb"),
              id_ (id), url_ (std::move (url)), alive_ (std::move (alive)),
              activeStreams_ (std::move (activeStreams)), onDone_ (std::move (onDone))
        {}

        JobStatus runJob() override
        {
            if (shouldExit() || ! alive_->load (std::memory_order_acquire))
                return jobHasFinished;

            juce::Image loaded;
            const bool isLocalFile = ! url_.startsWithIgnoreCase ("http")
                                  && juce::File::isAbsolutePath (url_);
            if (isLocalFile)
            {
                const juce::File localFile (url_);
                if (localFile.existsAsFile() && localFile.getSize() > 16
                    && localFile.getSize() <= 4 * 1024 * 1024)
                {
                    loaded = y2k::winwic::decodeFileSafe (localFile, 4096);
                }
            }
            else
            {
                const auto cacheFile = getThumbCacheFile (id_, url_);
                if (cacheFile.existsAsFile() && cacheFile.getSize() > 16
                    && cacheFile.getSize() <= 2 * 1024 * 1024)
                {
                    loaded = y2k::winwic::decodeFileSafe (cacheFile, 4096);
                }

                if (! loaded.isValid() && y2k::workshop_web::isAllowedMediaUrl (url_))
                {
                    auto web = std::make_shared<juce::WebInputStream> (juce::URL (url_), false);
                    web->withConnectionTimeout (6000).withNumRedirectsToFollow (3);
                    const bool registered = (activeStreams_ != nullptr) && activeStreams_->tryAdd (web);

                    struct StreamCleanup
                    {
                        std::shared_ptr<ActiveThumbStreams> reg;
                        juce::WebInputStream* raw;
                        bool active;
                        ~StreamCleanup() { if (active && reg != nullptr) reg->remove (raw); }
                    } cleanup { activeStreams_, web.get(), registered };

                    if (registered && ! shouldExit() && alive_->load (std::memory_order_acquire) && web->connect (nullptr))
                    {
                        if (! shouldExit() && alive_->load (std::memory_order_acquire) && ! web->isError())
                        {
                            juce::MemoryBlock mb;
                            web->readIntoMemoryBlock (mb, 2 * 1024 * 1024);
                            if (mb.getSize() > 16)
                            {
                                loaded = y2k::winwic::decodeMemorySafe (mb.getData(), mb.getSize(), 4096);
                                if (loaded.isValid())
                                    cacheFile.replaceWithData (mb.getData(), mb.getSize());
                            }
                        }
                    }
                }
            }

            if (loaded.isValid() && ! shouldExit() && alive_->load (std::memory_order_acquire))
            {
                // Normalize to software image so it is 100% safe across any graphics context
                auto fitted = y2k::preset::fitImageToWorkshopPreview (loaded, 320, 180);
                auto cb     = onDone_;
                auto alive  = alive_;
                const auto itemId = id_;
                juce::MessageManager::callAsync ([alive, cb, itemId, fitted]()
                {
                    if (alive->load (std::memory_order_acquire) && cb)
                        cb (itemId, fitted);
                });
            }
            return jobHasFinished;
        }

    private:
        y2k::steam::workshop::ItemId       id_;
        juce::String                       url_;
        std::shared_ptr<std::atomic<bool>> alive_;
        std::shared_ptr<ActiveThumbStreams> activeStreams_;
        std::function<void (y2k::steam::workshop::ItemId, juce::Image)> onDone_;
    };
} // namespace

// ============================================================================
// WorkshopBrowserWindow::Content
// ============================================================================
class WorkshopBrowserWindow::Content final : public juce::Component,
                                             public juce::SettableTooltipClient,
                                             private juce::Timer
{
public:
    Content (WorkshopBrowserWindow& ownerWin,
             HostCallbacks& cbs,
             InitialTab initialTab,
             y2k::preset::PresetKind initialPublishKind)
        : owner_ (ownerWin),
          callbacks_ (cbs),
          publishKind_ (initialPublishKind)
    {
        setLookAndFeel (&getPinkXPLookAndFeel());

        // Top action buttons (Revert / Steam Hub)
        revertBtn_.setButtonText ("Revert");
        revertBtn_.setTooltip (y2k::help::make ("Revert",
            "Restore your workspace and theme to how they were before applying a Workshop preset."));
        revertBtn_.onClick = [this]() { performRevert(); };
        addAndMakeVisible (revertBtn_);

        openHubBtn_.setButtonText ("Steam Hub");
        openHubBtn_.setTooltip (y2k::help::make ("Open Steam Workshop",
            "Open the Y2K Meter Steam Workshop page in a separate Steam client window (or your browser if offline)."));
        openHubBtn_.onClick = [this]()
        {
            openWorkshopHubExternal (owner_);
        };
        addAndMakeVisible (openHubBtn_);

        sourceSwitchBtn_.onClick = [this]()
        {
            const bool nextComm = ! y2k::steam::workshop::isCommunitySourceActive();
            y2k::steam::workshop::setActiveSource (
                nextComm ? y2k::steam::workshop::ActiveSource::communityWeb
                         : y2k::steam::workshop::ActiveSource::steam);
            explorePage_ = 1;
            exploreTotal_ = 0;
            updatePaginationButtons();
            myPublishedItems_.clear();
            targetSelectableItems_.clear();
            requestedThumbs_.clear();
            grid_.clearAllThumbnails();
            applyLiveLanguage();
            resized();
            refreshCurrentTab (true);
        };
        addAndMakeVisible (sourceSwitchBtn_);

        // 4 Navigation tabs
        auto setupTab = [this] (juce::TextButton& btn, const char* label, InitialTab tab)
        {
            btn.setButtonText (label);
            btn.setClickingTogglesState (false);
            btn.onClick = [this, tab]() { switchTab (tab); };
            addAndMakeVisible (btn);
        };
        setupTab (tabExploreBtn_,     "Explore",      InitialTab::explore);
        tabExploreBtn_.setTooltip (y2k::help::make ("Explore Workshop",
            "Browse and search community-published Y2K Meter layouts, full setups, and color palettes on Steam Workshop."));
        setupTab (tabSubscribedBtn_,  "Subscribed",   InitialTab::subscribed);
        tabSubscribedBtn_.setTooltip (y2k::help::make ("Subscribed Presets",
            "View presets you subscribed to on Steam Workshop, hot-apply them anytime, or unsubscribe."));
        setupTab (tabMyPublishedBtn_, "My Published", InitialTab::myPublished);
        tabMyPublishedBtn_.setTooltip (y2k::help::make ("My Published Items",
            "Manage presets you uploaded to Steam Workshop: push updates, open on Steam, or delete items."));
        setupTab (tabPublishBtn_,     "+ Publish",    InitialTab::publish);
        tabPublishBtn_.setTooltip (y2k::help::make ("Publish Preset",
            "Package and share your current workspace layout, color palette, or full setup to Steam Workshop."));

        // Explore filter bar
        auto setupFilter = [this] (juce::TextButton& btn, const char* label, int idx)
        {
            btn.setButtonText (label);
            btn.onClick = [this, idx]()
            {
                exploreKindFilter_ = idx;
                explorePage_       = 1;
                updateTabHighlights();
                fetchExplorePage();
            };
            addAndMakeVisible (btn);
        };
        setupFilter (filterAllBtn_,     "All",        0);
        filterAllBtn_.setTooltip (y2k::help::make ("All Presets",
            "Show all Steam Workshop presets regardless of type."));
        setupFilter (filterFullBtn_,    "Full Setup", 1);
        filterFullBtn_.setTooltip (y2k::help::make ("Filter: Full Setup",
            "Show only complete setups that include both module layout and color theme."));
        setupFilter (filterLayoutBtn_,  "Layout",     2);
        filterLayoutBtn_.setTooltip (y2k::help::make ("Filter: Layout",
            "Show only module layout presets (keeps your current color theme when applied)."));
        setupFilter (filterPaletteBtn_, "Palette",    3);
        filterPaletteBtn_.setTooltip (y2k::help::make ("Filter: Palette",
            "Show only color palette themes (keeps your current module layout when applied)."));

        sortBox_.setLookAndFeel (&getPinkXPLookAndFeel());
        sortBox_.addItem (y2k::tr ("Newest"),           3);
        sortBox_.addItem (y2k::tr ("Recently Updated"), 4);
        sortBox_.addItem (y2k::tr ("Popular"),          1);
        sortBox_.addItem (y2k::tr ("Most Subscribed"),  2);
        sortBox_.setSelectedId (3, juce::dontSendNotification);
        sortBox_.setTooltip (y2k::help::make ("Sort Order",
            "Sort Workshop results by Popular, Most Subscribed, Newest, or Recently Updated."));
        sortBox_.onChange = [this]()
        {
            explorePage_ = 1;
            fetchExplorePage();
        };
        addAndMakeVisible (sortBox_);

        searchEditor_.setLookAndFeel (&editorLnf_);
        searchEditor_.setMultiLine (false);
        searchEditor_.setTooltip (y2k::help::make ("Search Workshop",
            "Type keywords to search Workshop titles and descriptions. Press Enter or click Search."));
        searchEditor_.onReturnKey = [this]() { explorePage_ = 1; fetchExplorePage(); };
        addAndMakeVisible (searchEditor_);

        searchBtn_.setButtonText ("Search");
        searchBtn_.setTooltip (y2k::help::make ("Search",
            "Run the keyword search on Steam Workshop."));
        searchBtn_.onClick = [this]() { explorePage_ = 1; fetchExplorePage(); };
        addAndMakeVisible (searchBtn_);

        refreshBtn_.setButtonText ("Refresh");
        refreshBtn_.setTooltip (y2k::help::make ("Refresh",
            "Reload the current tab list and local subscription status from Steam Workshop."));
        refreshBtn_.onClick = [this]() { refreshCurrentTab (true); };
        addAndMakeVisible (refreshBtn_);

        // Grid viewport
        grid_.onPrimaryAction        = [this] (const auto& item) { handlePrimaryCardAction (item); };
        grid_.onApplyPublishedAction = [this] (const auto& item) { handleApplyPublishedCardAction (item); };
        grid_.onSecondaryAction      = [this] (const auto& item) { handleSecondaryCardAction (item); };
        grid_.onSteamLinkClicked     = [this] (const auto& item) { openItemExternal (owner_, item.id); };
        grid_.onCopyCodeClicked      = [this] (const auto& item)
        {
            const auto ptr = juce::String (y2k::steam::workshop::formatWorkshopPointer (item.id));
            if (ptr.isNotEmpty())
            {
                if (std::getenv ("Y2KM_TEST_MODE") == nullptr)
                    juce::SystemClipboard::copyTextToClipboard (ptr);
                setStatus (y2k::trf ("Copied short code: {0}", ptr));
            }
        };
        grid_.onVoteUpClicked        = [this] (const auto& item) { handleVoteUp (item); };

        viewport_.setViewedComponent (&grid_, false);
        viewport_.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport_);

        // Pagination footer
        prevPageBtn_.setButtonText ("< Prev");
        prevPageBtn_.setTooltip (y2k::help::make ("Previous Page",
            "Go to the previous page of Workshop presets."));
        prevPageBtn_.onClick = [this]()
        {
            if (explorePage_ > 1) { --explorePage_; fetchExplorePage(); }
        };
        addAndMakeVisible (prevPageBtn_);

        nextPageBtn_.setButtonText ("Next >");
        nextPageBtn_.setTooltip (y2k::help::make ("Next Page",
            "Load the next page of Workshop presets."));
        nextPageBtn_.onClick = [this]()
        {
            const int pageSize = activeExplorePageSize();
            const int totalPages = juce::jmax (1, (int) ((exploreTotal_ + (uint32_t) pageSize - 1u) / (uint32_t) pageSize));
            if ((int) explorePage_ < totalPages)
            {
                ++explorePage_;
                fetchExplorePage();
            }
        };
        addAndMakeVisible (nextPageBtn_);

        autoFitWindowToggle_.setButtonText (y2k::tr ("Auto-fit Window"));
        autoFitWindowToggle_.setToggleState (y2k::prefs::getBool ("workshopAutoFitWindow", true),
                                             juce::dontSendNotification);
        autoFitWindowToggle_.setTooltip (y2k::help::make ("Auto-fit Window Size",
            "Automatically adjust the main window size and form factor (fullscreen, horizontal/vertical strip, floating window, or Stick bar) to match each Workshop preset. Uncheck to keep your current window bounds."));
        autoFitWindowToggle_.onClick = [this]()
        {
            y2k::prefs::setBool ("workshopAutoFitWindow", autoFitWindowToggle_.getToggleState());
        };
        addAndMakeVisible (autoFitWindowToggle_);

        // ---- Publish tab controls ----
        previewPanel_.setTooltip (y2k::help::make ("Workshop Cover Preview (16:9)",
            "This 16:9 image will be uploaded as your Steam Workshop cover (auto-compressed under 1 MB). Use Recapture or Choose Image below to update it."));
        addChildComponent (previewPanel_);

        recaptureBtn_.setButtonText ("Recapture");
        recaptureBtn_.setTooltip (y2k::help::make ("Recapture preview",
            "Capture a fresh 16:9 preview from your live workspace (or regenerate the Palette card)."));
        recaptureBtn_.onClick = [this]() { regeneratePublishPreview(); };
        addChildComponent (recaptureBtn_);

        chooseImgBtn_.setButtonText ("Choose Image...");
        chooseImgBtn_.setTooltip (y2k::help::make ("Custom preview image",
            "Pick a local PNG/JPG image as the 16:9 Steam Workshop cover (auto-fitted under 1 MB)."));
        chooseImgBtn_.onClick = [this]() { chooseCustomPreviewImage(); };
        addChildComponent (chooseImgBtn_);

        auto setupKindBtn = [this] (juce::TextButton& btn, const char* lbl, y2k::preset::PresetKind k)
        {
            btn.setButtonText (lbl);
            btn.onClick = [this, k]()
            {
                publishKind_ = k;
                customPreviewChosen_ = false;
                updatePublishSummaryAndPreview();
                updateTabHighlights();
                resized();
                repaint();
            };
            addChildComponent (btn);
        };
        setupKindBtn (kindFullBtn_,    "Full Setup", y2k::preset::PresetKind::fullSetup);
        kindFullBtn_.setTooltip (y2k::help::make ("Publish Full Setup",
            "Bundle your complete module layout, active theme/palette, skin craft, and Milkdrop visual preset into one Workshop item."));
        setupKindBtn (kindLayoutBtn_,  "Layout",     y2k::preset::PresetKind::layoutOnly);
        kindLayoutBtn_.setTooltip (y2k::help::make ("Publish Layout Only",
            "Share only your module positions, sizes, and module settings. Subscribers keep their own color theme when applying."));
        setupKindBtn (kindPaletteBtn_, "Palette",    y2k::preset::PresetKind::paletteOnly);
        kindPaletteBtn_.setTooltip (y2k::help::make ("Publish Palette Only",
            "Share only your active color theme and generate a clean 16:9 palette swatch card. Subscribers keep their own module layout."));

        targetItemBox_.setLookAndFeel (&getPinkXPLookAndFeel());
        targetItemBox_.addItem (y2k::tr ("Create New Workshop Item"), 1);
        targetItemBox_.setSelectedId (1, juce::dontSendNotification);
        targetItemBox_.setTooltip (y2k::help::make ("Publish Target",
            "Choose 'Create New Workshop Item' to upload a new preset, or pick one of your published items to push an update to it."));
        targetItemBox_.onChange = [this]() { onTargetItemChanged(); };
        addChildComponent (targetItemBox_);

        titleEditor_.setLookAndFeel (&editorLnf_);
        titleEditor_.setMultiLine (false);
        titleEditor_.setInputRestrictions (y2k::preset::Limits::kMaxTitleLength);
        titleEditor_.setTooltip (y2k::help::make ("Preset Title",
            "Required title shown on Steam Workshop (up to 128 characters)."));
        addChildComponent (titleEditor_);

        descEditor_.setLookAndFeel (&editorLnf_);
        descEditor_.setMultiLine (true, true);
        descEditor_.setReturnKeyStartsNewLine (true);
        descEditor_.setInputRestrictions (y2k::preset::Limits::kMaxDescriptionLength);
        descEditor_.setTooltip (y2k::help::make ("Preset Description",
            "Optional description of your layout, recommended resolution, visual style, or usage tips."));
        addChildComponent (descEditor_);

        changeNoteEditor_.setLookAndFeel (&editorLnf_);
        changeNoteEditor_.setMultiLine (false);
        changeNoteEditor_.setInputRestrictions (256);
        changeNoteEditor_.setTooltip (y2k::help::make ("Update Change Note",
            "Optional changelog shown on Steam Workshop's Change Notes tab for this update."));
        addChildComponent (changeNoteEditor_);

        visBox_.setLookAndFeel (&getPinkXPLookAndFeel());
        visBox_.addItem (y2k::tr ("Public"),       1);
        visBox_.addItem (y2k::tr ("Friends Only"), 2);
        visBox_.addItem (y2k::tr ("Private"),      3);
        visBox_.setSelectedId (1, juce::dontSendNotification);
        visBox_.setTooltip (y2k::help::make ("Workshop Visibility",
            "Control who can see this item on Steam Workshop: Public (everyone), Friends Only, or Private (only you)."));
        addChildComponent (visBox_);

        includeStickersToggle_.setButtonText ("Include Perler stickers (re-encoded, no local paths)");
        includeStickersToggle_.setToggleState (false, juce::dontSendNotification);
        includeStickersToggle_.setTooltip (y2k::help::make ("Include Perler Stickers",
            "Re-encode canvas Perler bead stickers into clean PNGs with all local file paths stripped. Disabled when the canvas has no stickers."));
        includeStickersToggle_.onClick = [this]()
        {
            stickersToggleUserCustomized_ = true;
            updatePublishSummaryOnly();
        };
        addChildComponent (includeStickersToggle_);

        for (int i = 0; i < kNumDiscoveryTags; ++i)
        {
            tagBtns_[i].setButtonText (kDiscoveryTags[i]);
            tagBtns_[i].setClickingTogglesState (true);
            tagBtns_[i].setTooltip (y2k::help::make (kDiscoveryTags[i], kDiscoveryTagTips[i]));
            addChildComponent (tagBtns_[i]);
        }

        publishNowBtn_.setButtonText ("Publish to Steam Workshop");
        publishNowBtn_.onClick = [this]() { startPublishFlow(); };
        addChildComponent (publishNowBtn_);
        refreshPublishButtonTooltip();

        legalBtn_.setButtonText ("Open Legal Agreement");
        legalBtn_.setTooltip (y2k::help::make ("Steam Workshop Legal Agreement",
            "Open Steam's Subscriber & Workshop Legal Agreement page so your published items can become visible to other users."));
        legalBtn_.onClick = [this]()
        {
            openLegalAgreementExternal (owner_);
        };
        addChildComponent (legalBtn_);

        resizeCorner_ = std::make_unique<ThemedResizeCorner> (&owner_, owner_.getConstrainer());
        resizeCorner_->setTooltip (y2k::help::make ("Resize Window",
            "Drag this corner to resize the Workshop browser window."));
        addAndMakeVisible (*resizeCorner_);

        tooltipWindow_ = std::make_unique<Y2KTooltipWindow> (this);

        // Live theme, i18n, and Steam UGC event subscriptions
        themeSubToken_ = PinkXP::subscribeThemeChanged ([this]() { applyLiveTheme(); });
        langSubToken_  = y2k::i18n::subscribe ([this]() { applyLiveLanguage(); });
        ugcSubToken_   = y2k::steam::workshop::addItemsChangedListener (
            [this] (y2k::steam::workshop::ItemId id) { onWorkshopItemEvent (id); });

        applyLiveTheme();
        applyLiveLanguage();
        switchTab (initialTab);
        startTimerHz (4);
    }

    ~Content() override
    {
        stopTimer();
        activeFileChooser_.reset();
        tooltipWindow_.reset();
        alive_->store (false, std::memory_order_release);
        auto streamsToCancel = thumbStreams_ != nullptr
            ? thumbStreams_->shutdownAndTakeAll()
            : std::vector<std::shared_ptr<juce::WebInputStream>>{};
        if (thumbPool_ != nullptr)
        {
            // Cancel every in-flight WinHTTP / NSURLSession stream FIRST so active jobs
            // unblock in <5ms, then remove & join the ThreadPool cleanly (zero detached threads).
            thumbPool_->removeAllJobs (false, 0);
            for (auto& s : streamsToCancel)
                if (s != nullptr)
                    s->cancel();
            thumbPool_->removeAllJobs (true, 1500);
            thumbPool_.reset();
        }

        if (ugcSubToken_ > 0)
            y2k::steam::workshop::removeItemsChangedListener (ugcSubToken_);
        if (langSubToken_ > 0)
            y2k::i18n::unsubscribe (langSubToken_);
        if (themeSubToken_ >= 0)
            PinkXP::unsubscribeThemeChanged (themeSubToken_);

        searchEditor_.setLookAndFeel (nullptr);
        titleEditor_.setLookAndFeel (nullptr);
        descEditor_.setLookAndFeel (nullptr);
        changeNoteEditor_.setLookAndFeel (nullptr);
        sortBox_.setLookAndFeel (nullptr);
        targetItemBox_.setLookAndFeel (nullptr);
        visBox_.setLookAndFeel (nullptr);
        setLookAndFeel (nullptr);
    }

    void selectTabExternal (InitialTab tab, y2k::preset::PresetKind publishKind)
    {
        if (tab == InitialTab::publish)
        {
            publishKind_ = publishKind;
            customPreviewChosen_ = false;
        }
        switchTab (tab);
    }

    void refreshSubscribedExternal()
    {
        if (activeTab_ == InitialTab::subscribed)
            fetchSubscribedItems();
        else
            grid_.refreshLocalStates();
        updateSubscribedTabLabel();
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds();
        PinkXP::drawRaised (g, bounds, PinkXP::face);

        // Custom PinkXP title bar
        const auto tb = bounds.reduced (2).removeFromTop (kTitleBarH);
        const auto barTitle = y2k::steam::workshop::isCommunitySourceActive()
                                  ? y2k::tr ("Y2K Meter - Community Workshop")
                                  : y2k::tr ("Y2K METER - STEAM WORKSHOP");
        PinkXP::drawPinkTitleBar (g, tb, barTitle, 12.0f);
        g.setColour (PinkXP::titleBarDividerColour());
        g.fillRect (tb.getX(), tb.getBottom() - 1, tb.getWidth(), 1);

        // Unified theme/skin titlebar close button [x]
        PinkXP::drawTitleBarCloseButton (g, getCloseButtonBounds(), closeHovered_, closePressed_);

        // Offline / Steam unavailable warning banner
        if (! offlineBannerRect_.isEmpty())
        {
            PinkXP::drawSunken (g, offlineBannerRect_, PinkXP::warn.withAlpha (0.24f));
            g.setColour (PinkXP::readableInkOn (PinkXP::face));
            g.setFont (PinkXP::getNoteFont (11.5f));
            g.drawText (y2k::tr ("Steam is not connected. Launch Y2K Meter via Steam to browse, subscribe or publish Workshop presets."),
                        offlineBannerRect_.reduced (8, 0), juce::Justification::centredLeft, true);
        }

        // Publish tab labels & summary box & upload progress bar
        if (activeTab_ == InitialTab::publish)
        {
            const auto ink = PinkXP::readableInkOn (PinkXP::face);
            g.setColour (ink);
            g.setFont (PinkXP::getNoteFont (11.5f, juce::Font::bold));

            auto drawLbl = [&] (const juce::Rectangle<int>& r, const char* txt)
            {
                if (! r.isEmpty())
                    g.drawText (y2k::tr (txt), r, juce::Justification::centredLeft, true);
            };
            drawLbl (lblKindRect_,       "Preset Type:");
            if (! lblTargetRect_.isEmpty())
                drawLbl (lblTargetRect_,     "Publish Target:");
            drawLbl (lblTitleRect_,      "Title:");
            drawLbl (lblDescRect_,       "Description:");
            if (! lblVisRect_.isEmpty())
                drawLbl (lblVisRect_,        "Visibility:");
            drawLbl (lblTagsRect_,       "Tags (optional):");
            if (! lblChangeNoteRect_.isEmpty())
                drawLbl (lblChangeNoteRect_,
                         y2k::steam::workshop::isCommunitySourceActive() ? "Author:" : "Change Note:");

            if (! summaryBoxRect_.isEmpty())
            {
                PinkXP::drawSunken (g, summaryBoxRect_, PinkXP::content);
                g.setColour (PinkXP::readableInkOn (PinkXP::content));
                g.setFont (PinkXP::getNoteFont (11.0f));
                g.drawFittedText (publishSummaryText_, summaryBoxRect_.reduced (8, 6),
                                  juce::Justification::topLeft, 8, 0.85f);
            }

            if (! uploadBarRect_.isEmpty())
            {
                PinkXP::drawSunken (g, uploadBarRect_, PinkXP::content);
                if (uploadProgress_.active)
                {
                    float frac = 0.15f;
                    if (uploadProgress_.bytesTotal > 0)
                        frac = juce::jlimit (0.05f, 1.0f,
                            (float) uploadProgress_.bytesProcessed / (float) uploadProgress_.bytesTotal);
                    else
                        frac = juce::jlimit (0.1f, 0.95f, ((int) uploadProgress_.stage) / 5.0f);

                    auto fill = uploadBarRect_.reduced (2);
                    fill.setWidth (juce::jmax (4, (int) std::round (fill.getWidth() * frac)));
                    g.setColour (PinkXP::sel);
                    g.fillRect (fill);
                }
                g.setColour (PinkXP::readableInkOn (PinkXP::content));
                g.setFont (PinkXP::getNoteFont (11.0f, juce::Font::bold));
                g.drawText (publishStatusText_, uploadBarRect_.reduced (6, 0),
                            juce::Justification::centred, true);
            }
        }

        // Bottom status bar
        if (! statusBarRect_.isEmpty())
        {
            PinkXP::drawSunken (g, statusBarRect_, PinkXP::content);
            g.setColour (PinkXP::readableInkOn (PinkXP::content));
            g.setFont (PinkXP::getNoteFont (11.5f));
            g.drawText (statusText_, statusBarRect_.reduced (8, 0),
                        juce::Justification::centredLeft, true);
        }

        if (! pageInfoRect_.isEmpty() && activeTab_ == InitialTab::explore)
        {
            g.setColour (PinkXP::readableInkOn (PinkXP::face));
            g.setFont (PinkXP::getNoteFont (11.5f));
            const uint32_t pageSize = (uint32_t) activeExplorePageSize();
            const int totalPages = juce::jmax (1, (int) ((exploreTotal_ + pageSize - 1u) / pageSize));
            g.drawText (juce::String ((int) explorePage_) + " / " + juce::String (totalPages),
                        pageInfoRect_, juce::Justification::centred, false);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (4);

        // Pure PinkXP title bar (title text + self-drawn [x] close button only)
        area.removeFromTop (kTitleBarH + 4);

        // Optional offline notice banner
        if (! y2k::steam::workshop::activeSourceAvailable())
        {
            offlineBannerRect_ = area.removeFromTop (24);
            area.removeFromTop (4);
        }
        else
        {
            offlineBannerRect_ = {};
        }

        // Tab bar: 4 main tabs on the left, Revert + Source Switcher + Hub flush-right
        auto tabRow = area.removeFromTop (26);
        openHubBtn_.setBounds (tabRow.removeFromRight (96));
        const bool showSourceSwitch = y2k::steam::workshop::backendLinked()
                                   && y2k::steam::workshop::communityBackendLinked();
        sourceSwitchBtn_.setVisible (showSourceSwitch);
        if (showSourceSwitch)
        {
            tabRow.removeFromRight (5);
            sourceSwitchBtn_.setBounds (tabRow.removeFromRight (118));
        }
        const bool showRevert = (callbacks_.canRevertPreApply != nullptr && callbacks_.canRevertPreApply());
        revertBtn_.setVisible (showRevert);
        if (showRevert)
        {
            tabRow.removeFromRight (5);
            revertBtn_.setBounds (tabRow.removeFromRight (76));
        }
        tabRow.removeFromRight (8);

        const int tabW = juce::jlimit (80, 144, (tabRow.getWidth() - 18) / 4);
        tabExploreBtn_.setBounds     (tabRow.removeFromLeft (tabW)); tabRow.removeFromLeft (6);
        tabSubscribedBtn_.setBounds  (tabRow.removeFromLeft (tabW)); tabRow.removeFromLeft (6);
        tabMyPublishedBtn_.setBounds (tabRow.removeFromLeft (tabW)); tabRow.removeFromLeft (6);
        tabPublishBtn_.setBounds     (tabRow.removeFromLeft (tabW));
        area.removeFromTop (6);

        // Bottom footer
        auto footer = area.removeFromBottom (24);
        if (resizeCorner_ != nullptr)
            resizeCorner_->setBounds (getWidth() - 16, getHeight() - 16, 14, 14);
        footer.removeFromRight (16);

        const bool showPaging = (activeTab_ == InitialTab::explore);
        prevPageBtn_.setVisible (showPaging);
        nextPageBtn_.setVisible (showPaging);
        if (showPaging)
        {
            nextPageBtn_.setBounds (footer.removeFromRight (64));
            footer.removeFromRight (4);
            pageInfoRect_ = footer.removeFromRight (52);
            footer.removeFromRight (4);
            prevPageBtn_.setBounds (footer.removeFromRight (64));
            footer.removeFromRight (8);
            updatePaginationButtons();
        }
        else
        {
            pageInfoRect_ = {};
        }

        const bool showAutoFit = (activeTab_ != InitialTab::publish);
        autoFitWindowToggle_.setVisible (showAutoFit);
        if (showAutoFit)
        {
            autoFitWindowToggle_.setBounds (footer.removeFromRight (138));
            footer.removeFromRight (8);
        }

        statusBarRect_ = footer;
        area.removeFromBottom (6);

        const bool isPublish = (activeTab_ == InitialTab::publish);
        const bool isExplore = (activeTab_ == InitialTab::explore);

        // Explore filter bar visibility
        filterAllBtn_.setVisible (isExplore);
        filterFullBtn_.setVisible (isExplore);
        filterLayoutBtn_.setVisible (isExplore);
        filterPaletteBtn_.setVisible (isExplore);
        sortBox_.setVisible (isExplore);
        searchEditor_.setVisible (isExplore);
        searchBtn_.setVisible (isExplore);
        refreshBtn_.setVisible (! isPublish);

        viewport_.setVisible (! isPublish);

        // Publish controls visibility
        previewPanel_.setVisible (isPublish);
        recaptureBtn_.setVisible (isPublish);
        chooseImgBtn_.setVisible (isPublish);
        kindFullBtn_.setVisible (isPublish);
        kindLayoutBtn_.setVisible (isPublish);
        kindPaletteBtn_.setVisible (isPublish);
        const bool isCommSrc = y2k::steam::workshop::isCommunitySourceActive();
        const bool showTargetBox = isPublish && (! isCommSrc || ! targetSelectableItems_.empty());
        targetItemBox_.setVisible (showTargetBox);
        titleEditor_.setVisible (isPublish);
        descEditor_.setVisible (isPublish);
        visBox_.setVisible (isPublish && ! isCommSrc);
        includeStickersToggle_.setVisible (isPublish && publishKind_ != y2k::preset::PresetKind::paletteOnly);
        for (int i = 0; i < kNumDiscoveryTags; ++i)
            tagBtns_[i].setVisible (isPublish);
        publishNowBtn_.setVisible (isPublish);
        legalBtn_.setVisible (isPublish && ! isCommSrc && showLegalButton_);
        const bool isUpdatingExisting = (! isCommSrc && targetItemBox_.getSelectedId() > 1);
        changeNoteEditor_.setVisible (isPublish && (isCommSrc || isUpdatingExisting));

        if (! isPublish)
        {
            auto bar = area.removeFromTop (24);
            refreshBtn_.setBounds (bar.removeFromRight (72));
            if (isExplore)
            {
                bar.removeFromRight (6);
                searchBtn_.setBounds (bar.removeFromRight (62));
                bar.removeFromRight (4);
                searchEditor_.setBounds (bar.removeFromRight (juce::jlimit (100, 180, bar.getWidth() / 3)));
                bar.removeFromRight (6);
                sortBox_.setBounds (bar.removeFromRight (126));
                bar.removeFromRight (8);

                const int availFilterW = juce::jmax (180, bar.getWidth() - 12);
                const int wAll     = juce::jmin (48, availFilterW * 16 / 100);
                const int wFull    = juce::jmin (102, availFilterW * 33 / 100);
                const int wLayout  = juce::jmin (78, availFilterW * 25 / 100);
                const int wPalette = juce::jmin (84, juce::jmax (48, availFilterW - wAll - wFull - wLayout));
                filterAllBtn_.setBounds     (bar.removeFromLeft (wAll));     bar.removeFromLeft (4);
                filterFullBtn_.setBounds    (bar.removeFromLeft (wFull));    bar.removeFromLeft (4);
                filterLayoutBtn_.setBounds  (bar.removeFromLeft (wLayout));  bar.removeFromLeft (4);
                filterPaletteBtn_.setBounds (bar.removeFromLeft (wPalette));
            }
            area.removeFromTop (6);
            viewport_.setBounds (area);
            grid_.updateGridSize (viewport_.getMaximumVisibleWidth(), viewport_.getHeight());
        }
        else
        {
            // Two-column publish layout
            const int leftW = juce::jlimit (245, 315, area.getWidth() * 35 / 100);
            auto leftCol = area.removeFromLeft (leftW);
            area.removeFromLeft (12);
            auto rightCol = area;

            const int prevH = leftCol.getWidth() * 9 / 16;
            previewPanel_.setBounds (leftCol.removeFromTop (prevH));
            leftCol.removeFromTop (8);

            auto imgBtns = leftCol.removeFromTop (24);
            recaptureBtn_.setBounds (imgBtns.removeFromLeft ((imgBtns.getWidth() - 6) / 2));
            imgBtns.removeFromLeft (6);
            chooseImgBtn_.setBounds (imgBtns);
            leftCol.removeFromTop (8);

            summaryBoxRect_ = leftCol.removeFromTop (juce::jmax (90, leftCol.getHeight() - 32));
            leftCol.removeFromTop (6);
            if (showLegalButton_)
                legalBtn_.setBounds (leftCol.removeFromTop (24));

            // Right column form
            auto row1 = rightCol.removeFromTop (24);
            lblKindRect_ = row1.removeFromLeft (92);
            const int kw = (row1.getWidth() - 8) / 3;
            kindFullBtn_.setBounds    (row1.removeFromLeft (kw)); row1.removeFromLeft (4);
            kindLayoutBtn_.setBounds  (row1.removeFromLeft (kw)); row1.removeFromLeft (4);
            kindPaletteBtn_.setBounds (row1);
            rightCol.removeFromTop (6);

            if (showTargetBox)
            {
                auto row2 = rightCol.removeFromTop (24);
                lblTargetRect_ = row2.removeFromLeft (92);
                targetItemBox_.setBounds (row2);
                rightCol.removeFromTop (6);
            }
            else
            {
                lblTargetRect_ = {};
            }

            auto row3 = rightCol.removeFromTop (24);
            lblTitleRect_ = row3.removeFromLeft (92);
            titleEditor_.setBounds (row3);
            rightCol.removeFromTop (6);

            auto row4 = rightCol.removeFromTop (76);
            lblDescRect_ = row4.removeFromLeft (92).removeFromTop (22);
            descEditor_.setBounds (row4);
            rightCol.removeFromTop (6);

            if (isCommSrc || isUpdatingExisting)
            {
                auto rowCn = rightCol.removeFromTop (24);
                lblChangeNoteRect_ = rowCn.removeFromLeft (92);
                changeNoteEditor_.setBounds (rowCn);
                rightCol.removeFromTop (6);
            }
            else
            {
                lblChangeNoteRect_ = {};
            }

            auto rowVis = rightCol.removeFromTop (24);
            if (! isCommSrc)
            {
                lblVisRect_ = rowVis.removeFromLeft (92);
                visBox_.setBounds (rowVis.removeFromLeft (130));
                rowVis.removeFromLeft (8);
            }
            else
            {
                lblVisRect_ = {};
            }
            if (publishKind_ != y2k::preset::PresetKind::paletteOnly)
                includeStickersToggle_.setBounds (rowVis);
            rightCol.removeFromTop (6);

            lblTagsRect_ = rightCol.removeFromTop (18);
            rightCol.removeFromTop (2);
            // 3x3 tag pill grid
            const int tagCols = 3;
            const int tagRows = (kNumDiscoveryTags + tagCols - 1) / tagCols;
            const int tagW = (rightCol.getWidth() - 8) / tagCols;
            for (int r = 0; r < tagRows; ++r)
            {
                auto tr = rightCol.removeFromTop (22);
                for (int c = 0; c < tagCols; ++c)
                {
                    const int idx = r * tagCols + c;
                    if (idx < kNumDiscoveryTags)
                        tagBtns_[idx].setBounds (tr.removeFromLeft (tagW));
                    if (c < tagCols - 1)
                        tr.removeFromLeft (4);
                }
                rightCol.removeFromTop (4);
            }

            rightCol.removeFromTop (4);
            auto actionRow = rightCol.removeFromBottom (28);
            publishNowBtn_.setBounds (actionRow.removeFromRight (264));
            actionRow.removeFromRight (8);
            uploadBarRect_ = actionRow;
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (getCloseButtonBounds().contains (e.getPosition()))
        {
            closePressed_ = true;
            repaint (getCloseButtonBounds());
            return;
        }
        if (e.y <= kTitleBarH + 4)
        {
            draggingWindow_ = true;
            dragStartScreen_ = e.getScreenPosition();
            dragStartWinPos_ = owner_.getPosition();
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (draggingWindow_)
        {
            const auto delta = e.getScreenPosition() - dragStartScreen_;
            owner_.setTopLeftPosition (dragStartWinPos_ + delta);
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        draggingWindow_ = false;
        if (closePressed_)
        {
            closePressed_ = false;
            repaint (getCloseButtonBounds());
            if (getCloseButtonBounds().contains (e.getPosition()))
                owner_.closeButtonPressed();
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto p = e.getPosition();
        const bool hov = getCloseButtonBounds().contains (p);
        if (hov != closeHovered_)
        {
            closeHovered_ = hov;
            repaint (getCloseButtonBounds());
        }

        ContentHoverZone newZone = ContentHoverZone::none;
        if (hov)
            newZone = ContentHoverZone::closeBtn;
        else if (p.y <= kTitleBarH + 4)
            newZone = ContentHoverZone::titleBar;
        else if (! offlineBannerRect_.isEmpty() && offlineBannerRect_.contains (p))
            newZone = ContentHoverZone::offlineBanner;
        else if (activeTab_ == InitialTab::publish && ! summaryBoxRect_.isEmpty() && summaryBoxRect_.contains (p))
            newZone = ContentHoverZone::summaryBox;
        else if (activeTab_ == InitialTab::publish && ! uploadBarRect_.isEmpty() && uploadBarRect_.contains (p))
            newZone = ContentHoverZone::uploadBar;
        else if (activeTab_ == InitialTab::explore && ! pageInfoRect_.isEmpty() && pageInfoRect_.contains (p))
            newZone = ContentHoverZone::pageInfo;
        else if (! statusBarRect_.isEmpty() && statusBarRect_.contains (p))
            newZone = ContentHoverZone::statusBar;

        if (newZone != hoverZone_)
        {
            hoverZone_ = newZone;
            const bool isComm = y2k::steam::workshop::isCommunitySourceActive();
            switch (hoverZone_)
            {
                case ContentHoverZone::closeBtn:
                    setTooltip (y2k::help::make ("Close Workshop",
                        "Close the Workshop window. Your current workspace and applied presets remain active."));
                    break;
                case ContentHoverZone::titleBar:
                    setTooltip (y2k::help::make (isComm ? "Y2K Meter - Community Workshop" : "Y2K Meter - Steam Workshop",
                        "Drag the title bar to move this window."));
                    break;
                case ContentHoverZone::offlineBanner:
                    setTooltip (y2k::help::make ("Steam Not Connected",
                        "Launch Y2K Meter from your Steam Library with the Steam client running to browse, subscribe, or publish presets."));
                    break;
                case ContentHoverZone::summaryBox:
                    setTooltip (y2k::help::make ("Package & Privacy Summary",
                        "Shows what will be uploaded. Audio devices, achievements, playlist paths, and local file paths are automatically stripped before upload."));
                    break;
                case ContentHoverZone::uploadBar:
                    setTooltip (y2k::help::make ("Upload Progress",
                        isComm ? "Displays preset packaging and Community Workshop submission progress in real time."
                               : "Displays Steam Workshop packaging and SteamPipe upload progress in real time."));
                    break;
                case ContentHoverZone::pageInfo:
                    setTooltip (y2k::help::make ("Page Indicator",
                        "Shows the current page and total pages."));
                    break;
                case ContentHoverZone::statusBar:
                    setTooltip (y2k::help::make ("Workshop Status",
                        isComm ? "Shows the latest Community Workshop sync, download, apply, or submission message."
                               : "Shows the latest Steam Workshop sync, download, apply, or upload message."));
                    break;
                case ContentHoverZone::none:
                default:
                    setTooltip ({});
                    break;
            }
        }
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (closeHovered_)
        {
            closeHovered_ = false;
            repaint (getCloseButtonBounds());
        }
        if (hoverZone_ != ContentHoverZone::none || getTooltip().isNotEmpty())
        {
            hoverZone_ = ContentHoverZone::none;
            setTooltip ({});
        }
    }

private:
    juce::Rectangle<int> getCloseButtonBounds() const
    {
        const auto tb = getLocalBounds().reduced (2).removeFromTop (kTitleBarH);
        return PinkXP::computeTitleBarCloseButtonBounds (tb);
    }

    void timerCallback() override
    {
        // Poll active Steam upload progress and downloading items
        const auto prog = y2k::steam::workshop::getUploadProgress();
        if (prog.active || uploadProgress_.active)
        {
            uploadProgress_ = prog;
            if (prog.active)
            {
                switch (prog.stage)
                {
                    case y2k::steam::workshop::UploadStage::preparingConfig:   publishStatusText_ = y2k::tr ("Preparing config..."); break;
                    case y2k::steam::workshop::UploadStage::preparingContent:  publishStatusText_ = y2k::tr ("Preparing preset files..."); break;
                    case y2k::steam::workshop::UploadStage::uploadingContent:  publishStatusText_ = y2k::tr ("Uploading preset content..."); break;
                    case y2k::steam::workshop::UploadStage::uploadingPreview:  publishStatusText_ = y2k::tr ("Uploading preview image..."); break;
                    case y2k::steam::workshop::UploadStage::committingChanges:
                        publishStatusText_ = y2k::tr (y2k::steam::workshop::isCommunitySourceActive()
                                                          ? "Submitting to Community Workshop..."
                                                          : "Committing to Steam...");
                        break;
                    default:                                                   publishStatusText_ = y2k::tr ("Uploading..."); break;
                }
            }
            if (! uploadBarRect_.isEmpty())
                repaint (uploadBarRect_);
        }

        // Check if an item queued for "Sub & Apply" or My Published one-click Apply finished installing
        if (pendingAutoApplyId_ != 0)
        {
            const auto id = pendingAutoApplyId_;
            const auto st = y2k::steam::workshop::getLocalItemState (id);
            if (! st.downloading && ! st.needsUpdate && st.installed && ! st.installFolder.empty())
            {
                pendingAutoApplyId_ = 0;
                grid_.setPendingApplyId (0);
                y2k::workshop_web::clearLastDownloadError (id);
                applyInstalledFolder (juce::File (juce::String::fromUTF8 (st.installFolder.c_str())), id);
                grid_.refreshLocalStates();
            }
            else if (! st.downloading)
            {
                const auto dlErr = y2k::workshop_web::getLastDownloadError (id);
                if (dlErr.isNotEmpty())
                {
                    pendingAutoApplyId_ = 0;
                    grid_.setPendingApplyId (0);
                    y2k::workshop_web::clearLastDownloadError (id);
                    setStatus (y2k::tr ("Download failed: ") + dlErr);
                    grid_.refreshLocalStates();
                }
            }
            else
            {
                grid_.refreshLocalStates();
            }
        }
    }

    void onWorkshopItemEvent (y2k::steam::workshop::ItemId id)
    {
        updateSubscribedTabLabel();
        if (id != 0 && id == pendingAutoApplyId_)
        {
            const auto st = y2k::steam::workshop::getLocalItemState (id);
            if (! st.downloading && ! st.needsUpdate && st.installed && ! st.installFolder.empty())
            {
                pendingAutoApplyId_ = 0;
                grid_.setPendingApplyId (0);
                y2k::workshop_web::clearLastDownloadError (id);
                applyInstalledFolder (juce::File (juce::String::fromUTF8 (st.installFolder.c_str())), id);
            }
            else if (! st.downloading && ! st.installed
                     && (y2k::steam::workshop::isCommunitySourceActive()
                         || y2k::workshop_web::getLastDownloadError (id).isNotEmpty()))
            {
                const auto dlErr = y2k::workshop_web::getLastDownloadError (id);
                pendingAutoApplyId_ = 0;
                grid_.setPendingApplyId (0);
                y2k::workshop_web::clearLastDownloadError (id);
                setStatus (y2k::tr ("Download failed: ")
                           + (dlErr.isNotEmpty() ? dlErr : y2k::tr ("Unable to download preset.")));
            }
        }
        if (activeTab_ == InitialTab::subscribed)
            fetchSubscribedItems();
        else
            grid_.refreshLocalStates();
    }

    void applyLiveTheme()
    {
        owner_.setBackgroundColour (PinkXP::face);
        styleThemedEditor (searchEditor_,     "Search presets...", 12.5f);
        styleThemedEditor (titleEditor_,      "e.g. Cyber Mixing Wall", 13.0f);
        styleThemedEditor (descEditor_,       "Describe your layout, modules, or color theme...", 12.5f);
        styleThemedEditor (changeNoteEditor_, "What changed in this update?", 12.5f);

        includeStickersToggle_.setColour (juce::ToggleButton::textColourId, PinkXP::readableInkOn (PinkXP::face));
        includeStickersToggle_.setColour (juce::ToggleButton::tickColourId, PinkXP::sel);
        includeStickersToggle_.setColour (juce::ToggleButton::tickDisabledColourId, PinkXP::shdw);

        autoFitWindowToggle_.setColour (juce::ToggleButton::textColourId, PinkXP::readableInkOn (PinkXP::face));
        autoFitWindowToggle_.setColour (juce::ToggleButton::tickColourId, PinkXP::sel);
        autoFitWindowToggle_.setColour (juce::ToggleButton::tickDisabledColourId, PinkXP::shdw);

        sortBox_.sendLookAndFeelChange();
        targetItemBox_.sendLookAndFeelChange();
        visBox_.sendLookAndFeelChange();
        if (tooltipWindow_ != nullptr)
            tooltipWindow_->hideTip();
        updateTabHighlights();
        sendLookAndFeelChange();
        repaint();
    }

    void applyLiveLanguage()
    {
        if (tooltipWindow_ != nullptr)
            tooltipWindow_->hideTip();
        grid_.clearHoverTooltip();
        hoverZone_ = ContentHoverZone::none;
        setTooltip ({});
        const bool isComm = y2k::steam::workshop::isCommunitySourceActive();
        owner_.setName (isComm ? y2k::tr ("Y2K Meter - Community Workshop")
                               : y2k::tr ("Y2K Meter - Steam Workshop"));
        openHubBtn_.setButtonText (isComm ? y2k::tr ("Web Hub") : y2k::tr ("Steam Hub"));
        openHubBtn_.setTooltip (isComm
            ? y2k::help::make ("Open Community Workshop Web",
                "Open the Community Workshop gallery web page in your browser.")
            : y2k::help::make ("Open Steam Workshop",
                "Open the Y2K Meter Steam Workshop page in a separate Steam client window (or your browser if offline)."));
        sourceSwitchBtn_.setButtonText (isComm ? y2k::tr ("Src: Web <->") : y2k::tr ("Src: Steam <->"));
        tabExploreBtn_.setTooltip (y2k::help::make ("Explore Workshop",
            isComm ? "Browse and search Y2K Meter layouts, full setups, and color palettes from the Community Workshop server."
                   : "Browse and search community-published Y2K Meter layouts, full setups, and color palettes on Steam Workshop."));
        tabSubscribedBtn_.setTooltip (y2k::help::make (isComm ? "Saved Presets" : "Subscribed Presets",
            isComm ? "View presets you saved from the Community Workshop, hot-apply them anytime, or remove them."
                   : "View presets you subscribed to on Steam Workshop, hot-apply them anytime, or unsubscribe."));
        tabMyPublishedBtn_.setButtonText (isComm ? y2k::tr ("My Submissions") : y2k::tr ("My Published"));
        tabMyPublishedBtn_.setTooltip (y2k::help::make (isComm ? "My Submissions" : "My Published Items",
            isComm ? "Track review status of presets you submitted to the Community Workshop."
                   : "Manage presets you uploaded to Steam Workshop: push updates, open on Steam, or delete items."));
        tabPublishBtn_.setTooltip (y2k::help::make ("Publish Preset",
            isComm ? "Package and submit your current workspace layout, color palette, or full setup to the Community Workshop for review."
                   : "Package and share your current workspace layout, color palette, or full setup to Steam Workshop."));
        filterAllBtn_.setTooltip (y2k::help::make ("All Presets",
            isComm ? "Show all Community Workshop presets regardless of type."
                   : "Show all Steam Workshop presets regardless of type."));
        searchBtn_.setTooltip (y2k::help::make ("Search",
            isComm ? "Run the keyword search on the Community Workshop server."
                   : "Run the keyword search on Steam Workshop."));
        refreshBtn_.setTooltip (y2k::help::make ("Refresh",
            isComm ? "Reload the current tab list from the Community Workshop server."
                   : "Reload the current tab list and local subscription status from Steam Workshop."));
        previewPanel_.setTooltip (y2k::help::make ("Workshop Cover Preview (16:9)",
            isComm ? "This 16:9 image will be uploaded as your Community Workshop cover. Use Recapture or Choose Image below to update it."
                   : "This 16:9 image will be uploaded as your Steam Workshop cover (auto-compressed under 1 MB). Use Recapture or Choose Image below to update it."));
        chooseImgBtn_.setTooltip (y2k::help::make ("Custom preview image",
            isComm ? "Pick a local PNG/JPG image as the 16:9 Community Workshop cover."
                   : "Pick a local PNG/JPG image as the 16:9 Steam Workshop cover (auto-fitted under 1 MB)."));
        titleEditor_.setTooltip (y2k::help::make ("Preset Title",
            isComm ? "Required title shown in the Community Workshop (up to 120 characters)."
                   : "Required title shown on Steam Workshop (up to 128 characters)."));
        changeNoteEditor_.setTooltip (isComm
            ? y2k::help::make ("Author Nickname",
                "Optional creator nickname displayed on your Community Workshop preset card.")
            : y2k::help::make ("Update Change Note",
                "Optional changelog shown on Steam Workshop's Change Notes tab for this update."));
        publishNowBtn_.setButtonText (isComm ? y2k::tr ("Submit for Review")
                                             : y2k::tr ("Publish to Steam Workshop"));
        refreshPublishButtonTooltip();
        updateSubscribedTabLabel();

        const int prevSort = sortBox_.getSelectedId() > 0 ? sortBox_.getSelectedId() : 3;
        sortBox_.clear (juce::dontSendNotification);
        sortBox_.addItem (y2k::tr ("Newest"),           3);
        sortBox_.addItem (y2k::tr ("Recently Updated"), 4);
        sortBox_.addItem (y2k::tr ("Popular"),          1);
        sortBox_.addItem (y2k::tr ("Most Subscribed"),  2);
        sortBox_.setSelectedId (prevSort, juce::dontSendNotification);

        const int prevVis = juce::jmax (1, visBox_.getSelectedId());
        visBox_.clear (juce::dontSendNotification);
        visBox_.addItem (y2k::tr ("Public"),       1);
        visBox_.addItem (y2k::tr ("Friends Only"), 2);
        visBox_.addItem (y2k::tr ("Private"),      3);
        visBox_.setSelectedId (prevVis, juce::dontSendNotification);

        rebuildTargetItemCombo();

        const int stickerCount = callbacks_.getStickerCount ? callbacks_.getStickerCount() : 0;
        includeStickersToggle_.setButtonText (
            stickerCount > 0
                ? y2k::trf ("Include {0} Perler stickers (no local paths)", stickerCount)
                : y2k::tr ("No Perler stickers on canvas"));
        autoFitWindowToggle_.setButtonText (y2k::tr ("Auto-fit Window"));

        if (! uploadProgress_.active)
            publishStatusText_ = y2k::tr ("Ready to publish");

        if (! y2k::steam::workshop::activeSourceAvailable())
            statusText_ = y2k::tr ("Offline (Steam not connected)");

        styleThemedEditor (searchEditor_,     "Search presets...", 12.5f);
        styleThemedEditor (titleEditor_,      "e.g. Cyber Mixing Wall", 13.0f);
        styleThemedEditor (descEditor_,       "Describe your layout, modules, or color theme...", 12.5f);
        styleThemedEditor (changeNoteEditor_,
                           isComm ? "Your nickname (optional, e.g. MikuDev)"
                                  : "What changed in this update?",
                           12.5f);
        if (isComm && changeNoteEditor_.getText().trim().isEmpty())
        {
            const auto savedAuth = y2k::workshop_web::getSavedAuthorName();
            if (savedAuth.isNotEmpty() && savedAuth != "Anonymous")
                changeNoteEditor_.setText (savedAuth, juce::dontSendNotification);
        }

        if (activeTab_ == InitialTab::publish)
            updatePublishSummaryOnly();
        else if (! y2k::steam::workshop::activeSourceAvailable())
            refreshCurrentTab();

        repaint();
    }

    void updateSubscribedTabLabel()
    {
        const auto ids = y2k::steam::workshop::getSubscribedItemIds();
        juce::String lbl = y2k::tr ("Subscribed");
        if (! ids.empty())
            lbl << " (" << (int) ids.size() << ")";
        tabSubscribedBtn_.setButtonText (lbl);
    }

    void updateTabHighlights()
    {
        auto markBtn = [] (juce::TextButton& b, bool active)
        {
            b.setToggleState (active, juce::dontSendNotification);
            b.setColour (juce::TextButton::buttonColourId, active ? PinkXP::sel : PinkXP::btnFace);
            b.setColour (juce::TextButton::textColourOffId,
                         active ? PinkXP::readableInkOn (PinkXP::sel)
                                : PinkXP::readableInkOn (PinkXP::btnFace));
            b.repaint();
        };

        markBtn (tabExploreBtn_,     activeTab_ == InitialTab::explore);
        markBtn (tabSubscribedBtn_,  activeTab_ == InitialTab::subscribed);
        markBtn (tabMyPublishedBtn_, activeTab_ == InitialTab::myPublished);
        markBtn (tabPublishBtn_,     activeTab_ == InitialTab::publish);

        markBtn (filterAllBtn_,     exploreKindFilter_ == 0);
        markBtn (filterFullBtn_,    exploreKindFilter_ == 1);
        markBtn (filterLayoutBtn_,  exploreKindFilter_ == 2);
        markBtn (filterPaletteBtn_, exploreKindFilter_ == 3);

        markBtn (kindFullBtn_,    publishKind_ == y2k::preset::PresetKind::fullSetup);
        markBtn (kindLayoutBtn_,  publishKind_ == y2k::preset::PresetKind::layoutOnly);
        markBtn (kindPaletteBtn_, publishKind_ == y2k::preset::PresetKind::paletteOnly);
    }

    void switchTab (InitialTab tab)
    {
        if (tooltipWindow_ != nullptr)
            tooltipWindow_->hideTip();
        hoverZone_ = ContentHoverZone::none;
        setTooltip ({});
        activeTab_ = tab;
        ++querySeq_;
        updateTabHighlights();
        updateSubscribedTabLabel();
        resized();

        switch (tab)
        {
            case InitialTab::explore:
                grid_.setMode (WorkshopCardGrid::Mode::explore);
                fetchExplorePage();
                break;
            case InitialTab::subscribed:
                grid_.setMode (WorkshopCardGrid::Mode::subscribed);
                fetchSubscribedItems();
                break;
            case InitialTab::myPublished:
                grid_.setMode (WorkshopCardGrid::Mode::myPublished);
                fetchMyPublishedItems();
                break;
            case InitialTab::publish:
                preparePublishTab();
                break;
        }
        repaint();
    }

    void updatePaginationButtons()
    {
        const uint32_t pageSize = (uint32_t) activeExplorePageSize();
        const int totalPages = juce::jmax (1, (int) ((exploreTotal_ + pageSize - 1u) / pageSize));
        prevPageBtn_.setEnabled (explorePage_ > 1u);
        nextPageBtn_.setEnabled ((int) explorePage_ < totalPages);
    }

    void refreshCurrentTab (bool bypassCache = false)
    {
        if (activeTab_ == InitialTab::explore)          fetchExplorePage (bypassCache);
        else if (activeTab_ == InitialTab::subscribed)  fetchSubscribedItems();
        else if (activeTab_ == InitialTab::myPublished) fetchMyPublishedItems();
    }

    void setStatus (const juce::String& text)
    {
        statusText_ = text;
        if (! statusBarRect_.isEmpty())
            repaint (statusBarRect_);
    }

    void enqueueThumbnails (const std::vector<y2k::steam::workshop::ItemInfo>& items)
    {
        for (const auto& item : items)
        {
            if (item.id == 0 || item.previewUrl.empty() || grid_.hasThumbnail (item.id))
                continue;
            if (requestedThumbs_.count (item.id) > 0)
                continue;
            requestedThumbs_.insert (item.id);

            juce::Component::SafePointer<Content> safe (this);
            if (thumbPool_ != nullptr)
            {
                thumbPool_->addJob (new ThumbFetchJob (
                    item.id,
                    juce::String::fromUTF8 (item.previewUrl.c_str()),
                    alive_,
                    thumbStreams_,
                    [safe] (y2k::steam::workshop::ItemId id, juce::Image img)
                    {
                        if (safe != nullptr)
                            safe->grid_.setThumbnail (id, img);
                    }), true);
            }
        }
    }

    // ---- Explore tab ----
    void fetchExplorePage (bool bypassCache = false)
    {
        if (! y2k::steam::workshop::activeSourceAvailable())
        {
            grid_.setEmptyMessage (y2k::tr ("Launch Y2K Meter via Steam to explore community presets."));
            grid_.setItems ({});
            setStatus (y2k::tr ("Offline (Steam not connected)"));
            return;
        }

        const bool shouldBypassCache = bypassCache || exploreBypassCacheOnce_;
        exploreBypassCacheOnce_ = false;

        y2k::steam::workshop::QueryRequest req;
        req.page        = explorePage_;
        req.searchText  = searchEditor_.getText().trim().toStdString();
        req.bypassCache = shouldBypassCache;
        switch (sortBox_.getSelectedId())
        {
            case 1:  req.sort = y2k::steam::workshop::QuerySort::popular;        break;
            case 2:  req.sort = y2k::steam::workshop::QuerySort::mostSubscribed; break;
            case 4:  req.sort = y2k::steam::workshop::QuerySort::lastUpdated;    break;
            case 3:
            default: req.sort = y2k::steam::workshop::QuerySort::newest;         break;
        }
        if (exploreKindFilter_ == 1)      req.requiredTags.push_back ("Full Setup");
        else if (exploreKindFilter_ == 2) req.requiredTags.push_back ("Layout");
        else if (exploreKindFilter_ == 3) req.requiredTags.push_back ("Palette");

        const bool isComm = y2k::steam::workshop::isCommunitySourceActive();
        setStatus (isComm ? y2k::trf ("Querying Community Workshop ({0})...", y2k::workshop_web::getBaseUrl())
                          : y2k::tr ("Querying Steam Workshop..."));
        const uint32_t seq = ++querySeq_;
        juce::Component::SafePointer<Content> safe (this);
        y2k::steam::workshop::queryBrowse (req, [safe, seq, isComm] (y2k::steam::workshop::QueryResult res)
        {
            if (safe == nullptr || safe->querySeq_ != seq || safe->activeTab_ != InitialTab::explore)
                return;

            if (! res.ok)
            {
                const auto errMsg = juce::String::fromUTF8 (res.errorMessage.c_str());
                if (isComm)
                {
                    safe->grid_.setEmptyMessage (
                        y2k::tr ("Could not load Community Workshop items.") + "\n"
                        + y2k::workshop_web::getBaseUrl() + "  (" + errMsg + ")");
                }
                else
                {
                    safe->grid_.setEmptyMessage (
                        y2k::tr ("Could not load Steam Workshop items.") + "\n" + errMsg);
                }
                safe->grid_.setItems ({});
                safe->setStatus (errMsg);
                return;
            }

            safe->exploreTotal_ = res.totalMatching;
            safe->updatePaginationButtons();
            if (res.items.empty())
                safe->grid_.setEmptyMessage (y2k::tr ("No matching presets yet. Be the first to publish one in the '+ Publish' tab!"));
            safe->grid_.setItems (res.items);
            safe->enqueueThumbnails (res.items);
            safe->setStatus (y2k::trf ("Loaded {0} items (total {1})",
                                       (int) res.items.size(), (int) res.totalMatching));
            safe->repaint();
        });
    }

    // ---- Subscribed tab ----
    void fetchSubscribedItems()
    {
        const auto ids = y2k::steam::workshop::getSubscribedItemIds();
        updateSubscribedTabLabel();

        if (ids.empty())
        {
            const bool isComm = y2k::steam::workshop::isCommunitySourceActive();
            grid_.setEmptyMessage (isComm
                ? y2k::tr ("No saved Workshop presets yet.\nBrowse the 'Explore' tab to download and save presets.")
                : y2k::tr ("No subscribed Workshop presets yet.\nBrowse the 'Explore' tab or Steam Workshop to subscribe."));
            grid_.setItems ({});
            setStatus (y2k::tr ("0 subscribed items"));
            return;
        }

        // First populate immediately from local install folders so UI responds in <1ms
        std::vector<y2k::steam::workshop::ItemInfo> localItems;
        localItems.reserve (ids.size());
        for (const auto id : ids)
        {
            y2k::steam::workshop::ItemInfo info;
            info.id    = id;
            info.local = y2k::steam::workshop::getLocalItemState (id);
            if (info.local.installed && ! info.local.installFolder.empty())
            {
                const auto summary = y2k::preset::inspectPackageDirectory (
                    juce::File (juce::String::fromUTF8 (info.local.installFolder.c_str())));
                if (summary.valid)
                {
                    info.title = summary.title.toStdString();
                    info.tags.push_back (y2k::preset::presetKindToTag (summary.kind).toStdString());
                }
            }
            if (info.title.empty())
            {
                const auto idTag = y2k::steam::workshop::isCommunityItemId (id)
                                       ? y2k::steam::workshop::formatWorkshopCodeId (id)
                                       : std::to_string (id);
                info.title = "Workshop Item #" + idTag;
            }
            localItems.push_back (std::move (info));
        }

        grid_.setItems (localItems);
        setStatus (y2k::trf ("{0} subscribed items synced", (int) ids.size()));

        if (! y2k::steam::workshop::activeSourceAvailable())
            return;

        // Enrich with full Steam metadata + preview URLs asynchronously
        const uint32_t seq = ++querySeq_;
        juce::Component::SafePointer<Content> safe (this);
        y2k::steam::workshop::queryItemDetails (ids, [safe, seq] (y2k::steam::workshop::QueryResult res)
        {
            if (safe == nullptr || safe->querySeq_ != seq || safe->activeTab_ != InitialTab::subscribed)
                return;
            if (res.ok && ! res.items.empty())
            {
                safe->grid_.setItems (res.items);
                safe->enqueueThumbnails (res.items);
                safe->setStatus (y2k::trf ("{0} subscribed items ready", (int) res.items.size()));
            }
        });
    }

    // ---- My Published tab ----
    void fetchMyPublishedItems()
    {
        if (! y2k::steam::workshop::activeSourceAvailable())
        {
            grid_.setEmptyMessage (y2k::tr ("Launch Y2K Meter via Steam to view and update your published presets."));
            grid_.setItems ({});
            setStatus (y2k::tr ("Offline (Steam not connected)"));
            return;
        }

        setStatus (y2k::tr ("Loading your published Workshop presets..."));
        const uint32_t seq = ++querySeq_;
        juce::Component::SafePointer<Content> safe (this);
        y2k::steam::workshop::queryUserPublished (1, [safe, seq] (y2k::steam::workshop::QueryResult res)
        {
            if (safe == nullptr || safe->querySeq_ != seq || safe->activeTab_ != InitialTab::myPublished)
                return;
            if (! res.ok)
            {
                safe->grid_.setEmptyMessage (y2k::tr ("Could not load your published items.") + "\n"
                                             + juce::String::fromUTF8 (res.errorMessage.c_str()));
                safe->grid_.setItems ({});
                safe->setStatus (juce::String::fromUTF8 (res.errorMessage.c_str()));
                return;
            }
            safe->myPublishedItems_ = res.items;
            safe->rebuildTargetItemCombo();
            const bool isComm = y2k::steam::workshop::isCommunitySourceActive();
            if (res.items.empty())
                safe->grid_.setEmptyMessage (y2k::tr (isComm
                    ? "You have not submitted any presets yet.\nOpen the '+ Publish' tab to submit your current setup or palette for review!"
                    : "You have not published any Workshop presets yet.\nOpen the '+ Publish' tab to share your current setup or palette!"));
            safe->grid_.setItems (res.items);
            safe->enqueueThumbnails (res.items);
            int pendingCount = 0;
            for (const auto& it : res.items)
                if (it.submissionStatus == y2k::steam::workshop::SubmissionStatus::pending)
                    ++pendingCount;
            if (isComm && pendingCount > 0)
                safe->setStatus (y2k::trf ("{0} submissions ({1} pending review)", (int) res.items.size(), pendingCount));
            else
                safe->setStatus (y2k::trf ("{0} published items", (int) res.items.size()));
            safe->resized();
        });
    }

    // ---- Card action handlers ----
    void handleApplyPublishedCardAction (const y2k::steam::workshop::ItemInfo& item)
    {
        // Pending / rejected community submission: load directly from local draft folder (never download id=0)
        if (item.submissionStatus != y2k::steam::workshop::SubmissionStatus::published)
        {
            const auto local = y2k::steam::workshop::getLocalItemState (item.id);
            if (local.installed && ! local.installFolder.empty())
            {
                applyInstalledFolder (juce::File (juce::String::fromUTF8 (local.installFolder.c_str())), 0);
                const auto titleStr = juce::String::fromUTF8 (item.title.c_str());
                setStatus (y2k::trf ("Loaded pending preset '{0}' onto canvas. Adjust it, then click 'Edit & Resubmit'!",
                                     titleStr));
            }
            else
            {
                setStatus (y2k::tr ("Local draft unavailable; adjust your current canvas and click 'Edit & Resubmit'."));
            }
            return;
        }

        const auto local = y2k::steam::workshop::getLocalItemState (item.id);
        if (local.downloading || (pendingAutoApplyId_ != 0 && pendingAutoApplyId_ == item.id && ! local.installed))
            return;

        if (local.installed && ! local.downloading && ! local.needsUpdate && ! local.installFolder.empty())
        {
            applyInstalledFolder (juce::File (juce::String::fromUTF8 (local.installFolder.c_str())), item.id);
            return;
        }

        // ISteamUGC::DownloadItem supports direct cached download even for unsubscribed items
        pendingAutoApplyId_ = item.id;
        grid_.setPendingApplyId (item.id);
        if (y2k::steam::workshop::requestDownload (item.id, true))
        {
            setStatus (y2k::tr (y2k::steam::workshop::isCommunitySourceActive()
                                    ? "Downloading preset from Community Workshop..."
                                    : "Downloading preset from Steam Workshop..."));
            grid_.refreshLocalStates();
            return;
        }

        // Fallback: subscribe + download if direct download was declined by Steam
        setStatus (y2k::tr ("Subscribing and downloading preset..."));
        juce::Component::SafePointer<Content> safe (this);
        y2k::steam::workshop::subscribe (item.id, [safe] (y2k::steam::workshop::ActionResult res)
        {
            if (safe == nullptr)
                return;
            if (! res.ok)
            {
                if (safe->pendingAutoApplyId_ == res.itemId)
                {
                    safe->pendingAutoApplyId_ = 0;
                    safe->grid_.setPendingApplyId (0);
                }
                safe->setStatus (juce::String::fromUTF8 (res.errorMessage.c_str()));
                return;
            }
            safe->updateSubscribedTabLabel();
            safe->grid_.refreshLocalStates();
        });
    }

    void handlePrimaryCardAction (const y2k::steam::workshop::ItemInfo& item)
    {
        if (activeTab_ == InitialTab::myPublished)
        {
            // Jump to Publish tab pre-populated for updating this item
            prefillUpdateInPublishTab (item);
            return;
        }

        const auto local = y2k::steam::workshop::getLocalItemState (item.id);
        if (local.downloading || (pendingAutoApplyId_ != 0 && pendingAutoApplyId_ == item.id && ! local.installed))
            return;

        if (local.installed && ! local.downloading && ! local.needsUpdate && ! local.installFolder.empty())
        {
            applyInstalledFolder (juce::File (juce::String::fromUTF8 (local.installFolder.c_str())), item.id);
            return;
        }

        if (local.subscribed || local.needsUpdate)
        {
            pendingAutoApplyId_ = item.id;
            grid_.setPendingApplyId (item.id);
            if (y2k::steam::workshop::requestDownload (item.id, true))
            {
                setStatus (y2k::tr (y2k::steam::workshop::isCommunitySourceActive()
                                        ? "Downloading preset from Community Workshop..."
                                        : "Downloading preset from Steam Workshop..."));
                grid_.refreshLocalStates();
                return;
            }
            if (local.installed && ! local.downloading && ! local.installFolder.empty())
            {
                pendingAutoApplyId_ = 0;
                grid_.setPendingApplyId (0);
                applyInstalledFolder (juce::File (juce::String::fromUTF8 (local.installFolder.c_str())), item.id);
                return;
            }
            return;
        }

        // Subscribe + auto-download + auto-apply when installed
        pendingAutoApplyId_ = item.id;
        grid_.setPendingApplyId (item.id);
        setStatus (y2k::tr ("Subscribing and downloading preset..."));

        juce::Component::SafePointer<Content> safe (this);
        y2k::steam::workshop::subscribe (item.id, [safe] (y2k::steam::workshop::ActionResult res)
        {
            if (safe == nullptr)
                return;
            if (! res.ok)
            {
                if (safe->pendingAutoApplyId_ == res.itemId)
                {
                    safe->pendingAutoApplyId_ = 0;
                    safe->grid_.setPendingApplyId (0);
                }
                safe->setStatus (juce::String::fromUTF8 (res.errorMessage.c_str()));
                return;
            }
            safe->updateSubscribedTabLabel();
            safe->grid_.refreshLocalStates();
        });
    }

    void handleSecondaryCardAction (const y2k::steam::workshop::ItemInfo& item)
    {
        if (activeTab_ == InitialTab::myPublished)
        {
            const bool isPendingWithdraw = (item.submissionStatus != y2k::steam::workshop::SubmissionStatus::published);
            setStatus (y2k::tr (isPendingWithdraw ? "Withdrawing pending submission..."
                                                  : "Deleting Workshop item..."));
            juce::Component::SafePointer<Content> safe (this);
            y2k::steam::workshop::deleteItem (item.id, [safe, isPendingWithdraw] (y2k::steam::workshop::ActionResult res)
            {
                if (safe == nullptr)
                    return;
                if (res.ok)
                {
                    safe->exploreBypassCacheOnce_ = true;
                    safe->requestedThumbs_.erase (res.itemId);
                    safe->grid_.clearThumbnail (res.itemId);
                    safe->setStatus (y2k::tr (isPendingWithdraw ? "Pending submission withdrawn."
                                                                : "Workshop item deleted."));
                    safe->fetchMyPublishedItems();
                }
                else
                {
                    safe->setStatus (juce::String::fromUTF8 (res.errorMessage.c_str()));
                }
            });
            return;
        }

        if (activeTab_ == InitialTab::subscribed)
        {
            setStatus (y2k::tr ("Unsubscribing..."));
            juce::Component::SafePointer<Content> safe (this);
            y2k::steam::workshop::unsubscribe (item.id, [safe] (y2k::steam::workshop::ActionResult res)
            {
                if (safe == nullptr)
                    return;
                if (res.ok)
                {
                    safe->setStatus (y2k::tr ("Unsubscribed from preset."));
                    safe->fetchSubscribedItems();
                }
                else
                {
                    safe->setStatus (juce::String::fromUTF8 (res.errorMessage.c_str()));
                }
            });
            return;
        }

        // Explore tab: "+Theme" saves the palette into ThemeLibrary
        const auto local = y2k::steam::workshop::getLocalItemState (item.id);
        if (! local.installed || local.installFolder.empty())
        {
            setStatus (y2k::tr ("Subscribe first so the preset downloads locally, then save its palette."));
            return;
        }
        y2k::preset::PresetPackage pkg;
        juce::String err;
        if (! y2k::preset::loadPackageFromDirectory (
                juce::File (juce::String::fromUTF8 (local.installFolder.c_str())), pkg, err)
            || ! pkg.theme.present)
        {
            setStatus (err.isNotEmpty() ? err : y2k::tr ("This item does not contain a color palette."));
            return;
        }

        if (callbacks_.savePaletteToLibrary)
        {
            juce::String msg;
            const auto fallbackName = item.title.empty()
                                          ? juce::String ("Workshop Theme")
                                          : juce::String::fromUTF8 (item.title.c_str());
            callbacks_.savePaletteToLibrary (pkg.theme, fallbackName, msg);
            setStatus (msg);
        }
    }

    void handleVoteUp (const y2k::steam::workshop::ItemInfo& item)
    {
        juce::Component::SafePointer<Content> safe (this);
        y2k::steam::workshop::voteUp (item.id, true, [safe] (y2k::steam::workshop::ActionResult res)
        {
            if (safe == nullptr)
                return;
            if (res.ok)
            {
                safe->exploreBypassCacheOnce_ = true;
                safe->grid_.markVotedUp (res.itemId);
                safe->setStatus (y2k::tr (y2k::steam::workshop::isCommunitySourceActive()
                                              ? "Upvoted in Community Workshop!"
                                              : "Upvoted on Steam Workshop!"));
            }
            else
            {
                const auto msg = juce::String::fromUTF8 (res.errorMessage.c_str());
                if (msg == "Already upvoted.")
                {
                    safe->grid_.markVotedUp (res.itemId);
                    safe->setStatus (y2k::tr ("Already upvoted."));
                }
                else
                {
                    safe->setStatus (msg);
                }
            }
        });
    }

    void applyInstalledFolder (const juce::File& folder, y2k::steam::workshop::ItemId id)
    {
        y2k::preset::PresetPackage pkg;
        juce::String err;
        if (! y2k::preset::loadPackageFromDirectory (folder, pkg, err))
        {
            setStatus (y2k::tr ("Failed to load preset: ") + err);
            return;
        }

        if (callbacks_.applyPresetPackage == nullptr)
            return;

        y2k::preset::ApplyOptions applyOpts;
        applyOpts.allowWindowResize = autoFitWindowToggle_.getToggleState();

        if (! callbacks_.applyPresetPackage (pkg, applyOpts, err))
        {
            setStatus (y2k::tr ("Failed to apply preset: ") + err);
            return;
        }

        if (callbacks_.onActiveWorkshopItemChanged != nullptr && id != 0)
            callbacks_.onActiveWorkshopItemChanged (id);

        resized(); // Reveals the Revert button in the title bar
        const auto idDisplay = y2k::steam::workshop::isCommunityItemId (id)
                                   ? juce::String (y2k::steam::workshop::formatWorkshopCodeId (id))
                                   : juce::String ((juce::uint64) id);
        setStatus (y2k::trf ("Applied preset '{0}' (#{1}) - click Revert or Ctrl+Z to undo",
                             pkg.title.isNotEmpty() ? pkg.title : y2k::preset::presetKindToTag (pkg.kind),
                             idDisplay));
    }

    void performRevert()
    {
        if (callbacks_.revertPreApply != nullptr && callbacks_.revertPreApply())
        {
            resized();
            setStatus (y2k::tr ("Restored your previous workspace and theme."));
        }
    }

    // ---- Publish tab helpers ----
    void preparePublishTab()
    {
        if (titleEditor_.getText().trim().isEmpty())
        {
            if (publishKind_ == y2k::preset::PresetKind::paletteOnly)
                titleEditor_.setText (PinkXP::isCustomThemeActive()
                                          ? PinkXP::getCustomThemeName()
                                          : PinkXP::getCurrentTheme().displayName,
                                      juce::dontSendNotification);
            else
                titleEditor_.setText ("My Y2K Setup", juce::dontSendNotification);
        }

        const int stickerCount = callbacks_.getStickerCount ? callbacks_.getStickerCount() : 0;
        includeStickersToggle_.setEnabled (stickerCount > 0);
        if (stickerCount == 0)
        {
            includeStickersToggle_.setToggleState (false, juce::dontSendNotification);
            stickersToggleUserCustomized_ = false;
        }
        else if (! stickersToggleUserCustomized_)
        {
            includeStickersToggle_.setToggleState (true, juce::dontSendNotification);
        }
        includeStickersToggle_.setButtonText (
            stickerCount > 0
                ? y2k::trf ("Include {0} Perler stickers (no local paths)", stickerCount)
                : y2k::tr ("No Perler stickers on canvas"));

        // Populate existing published / pending items list for "Publish Target" dropdown
        if (y2k::steam::workshop::activeSourceAvailable() && myPublishedItems_.empty())
        {
            juce::Component::SafePointer<Content> safe (this);
            y2k::steam::workshop::queryUserPublished (1, [safe] (y2k::steam::workshop::QueryResult res)
            {
                if (safe != nullptr && res.ok)
                {
                    safe->myPublishedItems_ = res.items;
                    safe->rebuildTargetItemCombo();
                    safe->resized();
                    safe->repaint();
                }
            });
        }
        else
        {
            rebuildTargetItemCombo();
        }

        updatePublishSummaryAndPreview();
    }

    void rebuildTargetItemCombo()
    {
        const bool isCommSrc = y2k::steam::workshop::isCommunitySourceActive();
        const int prevSel = targetItemBox_.getSelectedId();
        y2k::steam::workshop::ItemId prevSelectedItemId = 0;
        if (prevSel >= 2 && (prevSel - 2) < (int) targetSelectableItems_.size())
            prevSelectedItemId = targetSelectableItems_[(size_t) (prevSel - 2)].id;

        targetSelectableItems_.clear();
        targetItemBox_.clear (juce::dontSendNotification);
        targetItemBox_.addItem (y2k::tr (isCommSrc ? "Create New Submission"
                                                   : "Create New Workshop Item"), 1);

        int restoredSel = 1;
        for (const auto& it : myPublishedItems_)
        {
            if (isCommSrc)
            {
                // Community Web: only pending / rejected submissions can be edited & resubmitted in-place
                if (it.submissionStatus == y2k::steam::workshop::SubmissionStatus::published || it.submissionCode.empty())
                    continue;
                const auto prefix = (it.submissionStatus == y2k::steam::workshop::SubmissionStatus::rejected)
                                        ? y2k::tr ("Resubmit: ")
                                        : y2k::tr ("Revise Pending: ");
                const auto label = prefix + juce::String::fromUTF8 (it.title.c_str())
                                 + " (" + juce::String::fromUTF8 (it.submissionCode.c_str()) + ")";
                targetSelectableItems_.push_back (it);
                const int comboId = (int) targetSelectableItems_.size() + 1;
                targetItemBox_.addItem (label, comboId);
                if (prevSelectedItemId != 0 && it.id == prevSelectedItemId)
                    restoredSel = comboId;
            }
            else
            {
                const auto label = y2k::tr ("Update: ")
                                 + juce::String::fromUTF8 (it.title.c_str())
                                 + " (#" + juce::String ((juce::uint64) it.id) + ")";
                targetSelectableItems_.push_back (it);
                const int comboId = (int) targetSelectableItems_.size() + 1;
                targetItemBox_.addItem (label, comboId);
                if (prevSelectedItemId != 0 && it.id == prevSelectedItemId)
                    restoredSel = comboId;
            }
        }

        targetItemBox_.setSelectedId (restoredSel, juce::dontSendNotification);
        refreshPublishButtonTooltip();
    }

    void prefillUpdateInPublishTab (const y2k::steam::workshop::ItemInfo& item)
    {
        const bool isCommSrc = y2k::steam::workshop::isCommunitySourceActive();
        titleEditor_.setText (juce::String::fromUTF8 (item.title.c_str()), juce::dontSendNotification);
        descEditor_.setText  (juce::String::fromUTF8 (item.description.c_str()), juce::dontSendNotification);
        if (isCommSrc && ! item.authorName.empty() && item.authorName != "Anonymous")
            changeNoteEditor_.setText (juce::String::fromUTF8 (item.authorName.c_str()), juce::dontSendNotification);

        switch (item.visibility)
        {
            case y2k::steam::workshop::Visibility::friendsOnly: visBox_.setSelectedId (2, juce::dontSendNotification); break;
            case y2k::steam::workshop::Visibility::privateVis:  visBox_.setSelectedId (3, juce::dontSendNotification); break;
            default:                                            visBox_.setSelectedId (1, juce::dontSendNotification); break;
        }
        for (int i = 0; i < kNumDiscoveryTags; ++i)
        {
            bool found = false;
            for (const auto& t : item.tags)
                if (t == kDiscoveryTags[i]) { found = true; break; }
            tagBtns_[i].setToggleState (found, juce::dontSendNotification);
        }

        const auto badge = detectKindBadge (item);
        if (badge == "PALETTE")     publishKind_ = y2k::preset::PresetKind::paletteOnly;
        else if (badge == "LAYOUT") publishKind_ = y2k::preset::PresetKind::layoutOnly;
        else                        publishKind_ = y2k::preset::PresetKind::fullSetup;

        // Ensure item is present in myPublishedItems_ so rebuildTargetItemCombo finds it
        bool foundInList = false;
        for (const auto& existing : myPublishedItems_)
            if (existing.id == item.id && item.id != 0)
                { foundInList = true; break; }
        if (! foundInList)
            myPublishedItems_.insert (myPublishedItems_.begin(), item);

        rebuildTargetItemCombo();
        for (int i = 0; i < (int) targetSelectableItems_.size(); ++i)
        {
            const auto& cand = targetSelectableItems_[(size_t) i];
            const bool match = (item.id != 0 && cand.id == item.id)
                            || (! item.submissionCode.empty() && cand.submissionCode == item.submissionCode);
            if (match)
            {
                targetItemBox_.setSelectedId (i + 2, juce::dontSendNotification);
                break;
            }
        }
        customPreviewChosen_ = false;
        refreshPublishButtonTooltip();
        switchTab (InitialTab::publish);
        if (isCommSrc && item.submissionStatus != y2k::steam::workshop::SubmissionStatus::published)
            setStatus (y2k::trf ("Editing pending submission ({0}) - tweak your preset or details, then click 'Resubmit for Review'.",
                                 juce::String::fromUTF8 (item.submissionCode.c_str())));
    }

    void onTargetItemChanged()
    {
        refreshPublishButtonTooltip();
        resized();
        repaint();
    }

    void refreshPublishButtonTooltip()
    {
        if (y2k::steam::workshop::isCommunitySourceActive())
        {
            const bool revisingPending = (targetItemBox_.getSelectedId() > 1);
            publishNowBtn_.setButtonText (y2k::tr (revisingPending ? "Resubmit for Review"
                                                                   : "Submit for Review"));
            if (revisingPending)
                publishNowBtn_.setTooltip (y2k::help::make ("Resubmit Pending Preset",
                    "Replace your pending submission with the updated preset, preview, title, description, or tags and resubmit it for review."));
            else
                publishNowBtn_.setTooltip (y2k::help::make ("Submit to Community Workshop",
                    "Sanitize your preset, compress the 16:9 preview, and submit it to the Community Workshop server for review."));
            return;
        }
        publishNowBtn_.setButtonText (y2k::tr ("Publish to Steam Workshop"));
        if (targetItemBox_.getSelectedId() > 1)
            publishNowBtn_.setTooltip (y2k::help::make ("Upload Workshop Update",
                "Package your current preset and push a new revision to the selected Steam Workshop item."));
        else
            publishNowBtn_.setTooltip (y2k::help::make ("Publish to Steam Workshop",
                "Sanitize your preset, compress the 16:9 preview under 1 MB, and upload it to Steam Workshop."));
    }

    void updatePublishSummaryOnly()
    {
        if (! callbacks_.captureCurrentPreset)
            return;

        const auto pkg = callbacks_.captureCurrentPreset (
            publishKind_,
            titleEditor_.getText().trim(),
            includeStickersToggle_.getToggleState());

        int modCount = 0;
        if (pkg.layoutTree.isValid())
            for (int i = 0; i < pkg.layoutTree.getNumChildren(); ++i)
                if (pkg.layoutTree.getChild (i).hasType ("Module"))
                    ++modCount;

        int floatCount = 0;
        if (pkg.floatingTree.isValid())
            for (int i = 0; i < pkg.floatingTree.getNumChildren(); ++i)
                if (pkg.floatingTree.getChild (i).hasType ("Module"))
                    ++floatCount;

        juce::String summary;
        summary << y2k::tr ("Type: ") << y2k::tr (y2k::preset::presetKindToTag (pkg.kind)) << "\n";
        if (pkg.kind != y2k::preset::PresetKind::paletteOnly)
        {
            const auto eff = y2k::preset::computeEffectiveReferenceCanvas (
                pkg.layoutTree, pkg.refCanvasW, pkg.refCanvasH);
            if (floatCount > 0)
                summary << y2k::trf ("Layout: {0} docked + {1} floating ({2}x{3})",
                                     modCount, floatCount, eff.effW, eff.effH);
            else
                summary << y2k::trf ("Layout: {0} modules ({1}x{2})", modCount, eff.effW, eff.effH);
            const auto modeLabel = formatWindowModeBadge (pkg.windowMode, pkg.isStickLayout, pkg.stickEdge);
            if (modeLabel.isNotEmpty())
                summary << " [" << modeLabel << "]";
            if (pkg.chromeHidden)
                summary << " [" << y2k::tr ("Auto-Hide Bar") << "]";
            summary << "\n";
            const int trimmedGap = juce::jmax (eff.trimmedBottom, eff.trimmedRight);
            if (trimmedGap > 16)
                summary << y2k::trf ("Trimmed {0}px empty margin on apply", trimmedGap) << "\n";
        }
        if (pkg.kind != y2k::preset::PresetKind::layoutOnly && pkg.theme.present)
            summary << y2k::tr ("Palette: ") << pkg.theme.themeName << "\n";
        if (pkg.kind != y2k::preset::PresetKind::paletteOnly)
        {
            if (! pkg.winampSkins.empty())
                summary << y2k::trf ("Winamp skin: {0} (bundled)", pkg.winampSkins[0].displayName) << "\n";
            else if (! pkg.supporterDlcSkins.isEmpty())
                summary << y2k::trf ("Winamp skin: {0} (Supporter DLC marker)", pkg.supporterDlcSkins[0]) << "\n";

            if (pkg.moduleTypes.contains ("milkdrop"))
            {
                if (y2k::preset::isSafeMilkdropPresetFileName (pkg.milkdrop.presetFileName))
                {
                    auto mdName = pkg.milkdrop.presetFileName.upToLastOccurrenceOf (".milk", false, true);
                    if (mdName.length() > 36)
                        mdName = mdName.substring (0, 33) + "...";
                    summary << y2k::trf ("MilkDrop: {0} (built-in + effects)", mdName) << "\n";
                }
                else
                {
                    summary << y2k::tr ("MilkDrop: effects only (external .milk skipped)") << "\n";
                }
            }
        }
        if (! pkg.stickers.empty())
            summary << y2k::trf ("Stickers: {0} sanitized PNGs", (int) pkg.stickers.size()) << "\n";
        summary << y2k::tr ("Privacy sanitized: no audio devices, achievements, Winamp playlists, or local paths.");

        publishSummaryText_ = summary;
        if (! summaryBoxRect_.isEmpty())
            repaint (summaryBoxRect_);
    }

    void updatePublishSummaryAndPreview()
    {
        updatePublishSummaryOnly();
        if (! customPreviewChosen_)
            regeneratePublishPreview();
    }

    void regeneratePublishPreview()
    {
        customPreviewChosen_ = false;

        if (publishKind_ == y2k::preset::PresetKind::paletteOnly)
        {
            const auto title = titleEditor_.getText().trim().isNotEmpty()
                                   ? titleEditor_.getText().trim()
                                   : PinkXP::getCustomThemeName();
            previewPanel_.setImage (y2k::preset::renderPalettePreviewCard (
                PinkXP::getCurrentThemeSpec(), title, 800, 450));
            return;
        }

        if (callbacks_.captureWorkspacePreview)
        {
            juce::Component::SafePointer<Content> safe (this);
            callbacks_.captureWorkspacePreview ([safe] (juce::Image captured)
            {
                if (safe == nullptr)
                    return;
                if (captured.isValid())
                {
                    safe->previewPanel_.setImage (
                        y2k::preset::fitImageToWorkshopPreview (captured, 800, 450));
                }
                else if (safe->callbacks_.captureCurrentPreset)
                {
                    const auto pkg = safe->callbacks_.captureCurrentPreset (
                        safe->publishKind_, safe->titleEditor_.getText().trim(), false);
                    safe->previewPanel_.setImage (
                        y2k::preset::renderLayoutSchematicPreview (pkg, 800, 450));
                }
            });
        }
        else if (callbacks_.captureCurrentPreset)
        {
            const auto pkg = callbacks_.captureCurrentPreset (
                publishKind_, titleEditor_.getText().trim(), false);
            previewPanel_.setImage (y2k::preset::renderLayoutSchematicPreview (pkg, 800, 450));
        }
    }

    void chooseCustomPreviewImage()
    {
        // Temporarily release AlwaysOnTop so the OS file picker is never hidden behind this popup
        owner_.setAlwaysOnTop (false);
        const auto fallbackDir = juce::File::getSpecialLocation (juce::File::userPicturesDirectory);
        const auto startDir    = PinkXP::RememberedFolder::get ("image", fallbackDir);
        activeFileChooser_ = std::make_unique<juce::FileChooser> (
            y2k::tr ("Select Workshop preview image (16:9 recommended)"),
            startDir,
            y2k::audio_formats::getImageFileWildcard());

        juce::Component::SafePointer<Content> safe (this);
        activeFileChooser_->launchAsync (juce::FileBrowserComponent::openMode
                                             | juce::FileBrowserComponent::canSelectFiles,
                                         [safe] (const juce::FileChooser& fc)
        {
            if (safe == nullptr)
                return;
            const auto f = fc.getResult();
            safe->activeFileChooser_.reset();
            safe->owner_.setAlwaysOnTop (true);
            if (! f.existsAsFile())
                return;
            PinkXP::RememberedFolder::set ("image", f);
            const auto img = y2k::winwic::decodeFileSafe (f, 8192);
            if (! img.isValid())
            {
                safe->setStatus (y2k::tr ("Selected file is not a valid image."));
                return;
            }
            safe->customPreviewChosen_ = true;
            safe->previewPanel_.setImage (y2k::preset::fitImageToWorkshopPreview (img, 800, 450));
        });
    }

    void startPublishFlow()
    {
        const bool isCommSrc = y2k::steam::workshop::isCommunitySourceActive();
        if (! y2k::steam::workshop::activeSourceAvailable())
        {
            publishStatusText_ = y2k::tr ("Steam is not connected.");
            setStatus (publishStatusText_);
            repaint();
            return;
        }
        if (isCommSrc)
            y2k::workshop_web::setSavedAuthorName (changeNoteEditor_.getText().trim());

        const auto title = titleEditor_.getText().trim();
        if (title.isEmpty())
        {
            publishStatusText_ = y2k::tr ("Please enter a title first.");
            setStatus (publishStatusText_);
            repaint();
            return;
        }

        if (! callbacks_.captureCurrentPreset)
            return;

        // 1) Build sanitized package
        const auto pkg = callbacks_.captureCurrentPreset (
            publishKind_, title, includeStickersToggle_.getToggleState());

        // 2) Stage content directory + <1 MB preview file in workshop_cache/staging
        const auto stageRoot = getWorkshopCacheRoot().getChildFile ("staging");
        const auto contentDir = stageRoot.getChildFile ("content");
        juce::String err;
        if (! y2k::preset::writePackageToDirectory (pkg, contentDir, err))
        {
            publishStatusText_ = err;
            setStatus (err);
            repaint();
            return;
        }

        juce::Image prevImg = previewPanel_.getImage();
        if (publishKind_ == y2k::preset::PresetKind::paletteOnly && ! customPreviewChosen_)
        {
            // Always match the user's final typed title on the auto-generated Palette card
            prevImg = y2k::preset::renderPalettePreviewCard (PinkXP::getCurrentThemeSpec(), title, 800, 450);
            previewPanel_.setImage (prevImg);
        }
        else if (! prevImg.isValid())
        {
            prevImg = (publishKind_ == y2k::preset::PresetKind::paletteOnly)
                          ? y2k::preset::renderPalettePreviewCard (PinkXP::getCurrentThemeSpec(), title, 800, 450)
                          : y2k::preset::renderLayoutSchematicPreview (pkg, 800, 450);
        }

        juce::File actualPreviewFile;
        if (! y2k::preset::savePreviewImageUnderLimit (
                prevImg, stageRoot.getChildFile ("preview.png"), actualPreviewFile, err))
        {
            publishStatusText_ = err;
            setStatus (err);
            repaint();
            return;
        }

        // 3) Assemble PublishRequest (Steam existingItemId OR Community Web existingSubmissionCode)
        y2k::steam::workshop::PublishRequest req;
        const int targetSel = targetItemBox_.getSelectedId();
        if (targetSel >= 2 && (targetSel - 2) < (int) targetSelectableItems_.size())
        {
            const auto& target = targetSelectableItems_[(size_t) (targetSel - 2)];
            if (isCommSrc && ! target.submissionCode.empty())
                req.existingSubmissionCode = target.submissionCode;
            else
                req.existingItemId = target.id;
        }
        const bool wasRevisingSubmission = ! req.existingSubmissionCode.empty();

        req.title         = title.toStdString();
        req.description   = descEditor_.getText().toStdString();
        req.changeNote    = changeNoteEditor_.getText().trim().toStdString();
        req.contentFolder = contentDir.getFullPathName().toStdString();
        req.previewFile   = actualPreviewFile.getFullPathName().toStdString();
        req.metadata      = y2k::preset::buildManifestJson (pkg).toStdString();

        switch (visBox_.getSelectedId())
        {
            case 2:  req.visibility = y2k::steam::workshop::Visibility::friendsOnly; break;
            case 3:  req.visibility = y2k::steam::workshop::Visibility::privateVis;  break;
            default: req.visibility = y2k::steam::workshop::Visibility::publicVis;   break;
        }

        req.tags.push_back (y2k::preset::presetKindToTag (publishKind_).toStdString());
        for (int i = 0; i < kNumDiscoveryTags; ++i)
            if (tagBtns_[i].getToggleState())
                req.tags.push_back (kDiscoveryTags[i]);

        publishNowBtn_.setEnabled (false);
        showLegalButton_   = false;
        publishStatusText_ = y2k::tr (isCommSrc
                                          ? (wasRevisingSubmission ? "Updating & resubmitting to Community Workshop..."
                                                                   : "Submitting to Community Workshop...")
                                          : "Uploading to Steam Workshop...");
        setStatus (publishStatusText_);
        repaint();

        juce::Component::SafePointer<Content> safe (this);
        y2k::steam::workshop::publishItem (req, [safe, wasRevisingSubmission] (y2k::steam::workshop::PublishResult res)
        {
            if (safe == nullptr)
                return;

            safe->publishNowBtn_.setEnabled (true);
            safe->uploadProgress_ = {};

            if (res.needsLegalAgreement)
            {
                safe->showLegalButton_ = true;
                openLegalAgreementExternal (safe->owner_);
            }

            if (res.ok)
            {
                safe->exploreBypassCacheOnce_ = true;
                if (safe->callbacks_.onActiveWorkshopItemChanged != nullptr
                    && res.itemId != 0
                    && ! y2k::steam::workshop::isCommunitySubmissionId (res.itemId))
                {
                    safe->callbacks_.onActiveWorkshopItemChanged (res.itemId);
                }
                const bool wasComm = y2k::steam::workshop::isCommunitySourceActive();
                if (wasComm)
                {
                    const auto subCode = juce::String::fromUTF8 (res.errorMessage.c_str());
                    safe->requestedThumbs_.erase (res.itemId);
                    safe->grid_.clearThumbnail (res.itemId);
                    if (wasRevisingSubmission)
                    {
                        safe->publishStatusText_ = y2k::trf ("Updated & resubmitted for review! Code: {0}", subCode);
                        safe->setStatus (y2k::trf ("Resubmitted ({0})! Check 'My Submissions' for review status.", subCode));
                    }
                    else
                    {
                        safe->publishStatusText_ = y2k::trf ("Submitted for review! Code: {0}", subCode);
                        safe->setStatus (y2k::trf ("Submitted ({0})! Check 'My Submissions' for approval status.", subCode));
                    }
                }
                else
                {
                    const auto idText = juce::String ((juce::uint64) res.itemId);
                    safe->publishStatusText_ = res.needsLegalAgreement
                        ? y2k::tr ("Published! Please accept the Steam Workshop Legal Agreement to make it public.")
                        : y2k::trf ("Published successfully! Item #{0}", idText);
                    safe->setStatus (res.needsLegalAgreement
                        ? safe->publishStatusText_
                        : y2k::trf ("Published #{0}! Visible now in 'My Published'; Steam's 'Explore' index syncs within ~1 min.", idText));
                }
                safe->myPublishedItems_.clear();
                safe->targetSelectableItems_.clear();
                safe->targetItemBox_.setSelectedId (1, juce::dontSendNotification);
                safe->refreshPublishButtonTooltip();
                safe->resized();
                safe->repaint();
            }
            else
            {
                safe->publishStatusText_ = y2k::tr ("Publish failed: ")
                                         + juce::String::fromUTF8 (res.errorMessage.c_str());
                safe->setStatus (safe->publishStatusText_);
                safe->resized();
                safe->repaint();
            }
        });
    }

    enum class ContentHoverZone
    {
        none,
        closeBtn,
        titleBar,
        offlineBanner,
        summaryBox,
        uploadBar,
        pageInfo,
        statusBar
    };

    WorkshopBrowserWindow&  owner_;
    HostCallbacks&          callbacks_;
    InitialTab              activeTab_          = InitialTab::explore;
    y2k::preset::PresetKind publishKind_        = y2k::preset::PresetKind::fullSetup;
    int                     exploreKindFilter_  = 0; // 0=All 1=Full 2=Layout 3=Palette
    uint32_t                explorePage_        = 1;
    uint32_t                exploreTotal_       = 0;
    uint32_t                querySeq_           = 0;
    bool                    exploreBypassCacheOnce_ = false;
    bool                    customPreviewChosen_= false;
    bool                    showLegalButton_    = false;
    bool                    closeHovered_       = false;
    bool                    closePressed_       = false;
    ContentHoverZone        hoverZone_          = ContentHoverZone::none;
    bool                    draggingWindow_     = false;
    juce::Point<int>        dragStartScreen_;
    juce::Point<int>        dragStartWinPos_;

    y2k::steam::workshop::ItemId         pendingAutoApplyId_ = 0;
    y2k::steam::workshop::UploadProgress uploadProgress_;
    std::vector<y2k::steam::workshop::ItemInfo> myPublishedItems_;
    std::vector<y2k::steam::workshop::ItemInfo> targetSelectableItems_;

    WorkshopEditorLookAndFeel editorLnf_;

    juce::TextButton revertBtn_, sourceSwitchBtn_, openHubBtn_;
    juce::TextButton tabExploreBtn_, tabSubscribedBtn_, tabMyPublishedBtn_, tabPublishBtn_;

    // Explore / Subscribed / My Published controls
    juce::TextButton filterAllBtn_, filterFullBtn_, filterLayoutBtn_, filterPaletteBtn_;
    juce::ComboBox   sortBox_;
    juce::TextEditor searchEditor_;
    juce::TextButton searchBtn_, refreshBtn_;
    juce::Viewport   viewport_;
    WorkshopCardGrid grid_;
    juce::TextButton prevPageBtn_, nextPageBtn_;
    juce::ToggleButton autoFitWindowToggle_;

    // Publish controls
    PublishPreviewPanel previewPanel_;
    juce::TextButton    recaptureBtn_, chooseImgBtn_;
    juce::TextButton    kindFullBtn_, kindLayoutBtn_, kindPaletteBtn_;
    juce::ComboBox      targetItemBox_;
    juce::TextEditor    titleEditor_, descEditor_, changeNoteEditor_;
    juce::ComboBox      visBox_;
    juce::ToggleButton  includeStickersToggle_;
    bool                stickersToggleUserCustomized_ = false;
    juce::TextButton    tagBtns_[kNumDiscoveryTags];
    juce::TextButton    publishNowBtn_, legalBtn_;

    juce::Rectangle<int> offlineBannerRect_, statusBarRect_, pageInfoRect_;
    juce::Rectangle<int> summaryBoxRect_, uploadBarRect_;
    juce::Rectangle<int> lblKindRect_, lblTargetRect_, lblTitleRect_, lblDescRect_;
    juce::Rectangle<int> lblChangeNoteRect_, lblVisRect_, lblTagsRect_;

    juce::String statusText_        { "Ready" };
    juce::String publishSummaryText_;
    juce::String publishStatusText_ { "Ready to publish" };

    std::unique_ptr<ThemedResizeCorner> resizeCorner_;
    std::unique_ptr<Y2KTooltipWindow>   tooltipWindow_;
    std::unique_ptr<juce::FileChooser>  activeFileChooser_;

    std::shared_ptr<std::atomic<bool>>   alive_        = std::make_shared<std::atomic<bool>> (true);
    std::shared_ptr<ActiveThumbStreams>  thumbStreams_ = std::make_shared<ActiveThumbStreams>();
    std::shared_ptr<juce::ThreadPool>    thumbPool_    = std::make_shared<juce::ThreadPool> (3);
    std::unordered_set<y2k::steam::workshop::ItemId> requestedThumbs_;

    int themeSubToken_ = -1;
    int langSubToken_  = 0;
    int ugcSubToken_   = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Content)
};

// ============================================================================
// WorkshopBrowserWindow
// ============================================================================
WorkshopBrowserWindow::WorkshopBrowserWindow (juce::Rectangle<int> anchorScreenBounds,
                                              HostCallbacks callbacks,
                                              InitialTab initialTab,
                                              y2k::preset::PresetKind initialPublishKind)
    : juce::DocumentWindow (y2k::steam::workshop::isCommunitySourceActive()
                                ? y2k::tr ("Y2K Meter - Community Workshop")
                                : y2k::tr ("Y2K Meter - Steam Workshop"),
                            PinkXP::face,
                            0,
                            false /*addToDesktop*/),
      callbacks_ (std::move (callbacks))
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (true, false);
    setResizeLimits (680, 480, 1440, 1020);
    setDropShadowEnabled (false);
    setOpaque (true);
    setAlwaysOnTop (true);

    auto* content = new Content (*this, callbacks_, initialTab, initialPublishKind);
    setContentOwned (content, false);

    const int w = 920;
    const int h = 620;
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
    // Critical: force Software/GDI rendering on secondary Windows peer (matching WinampSkinBrowserWindow)
    // to prevent JUCE 8 Direct2D / OpenGL teardown deadlocks on window close.
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif
    setVisible (true);
    toFront (true);
}

WorkshopBrowserWindow::~WorkshopBrowserWindow()
{
    clearContentComponent();
    removeFromDesktop();
}

void WorkshopBrowserWindow::closeButtonPressed()
{
    if (closing_)
        return;
    closing_ = true;
    setVisible (false);
    auto cb = std::move (callbacks_.onWindowClosed);
    if (cb)
        cb();
}

void WorkshopBrowserWindow::activeWindowStatusChanged()
{
    juce::DocumentWindow::activeWindowStatusChanged();
    if (closing_)
        return;

    if (! isActiveWindow())
    {
        if (yieldState_ == TopmostYieldState::waitingDeactivate)
            yieldState_ = TopmostYieldState::readyToRestore;
    }
    else if (yieldState_ == TopmostYieldState::readyToRestore)
    {
        yieldState_ = TopmostYieldState::none;
        setAlwaysOnTop (true);
    }
}

void WorkshopBrowserWindow::yieldTopmostForExternalWindow()
{
    if (! closing_)
    {
        yieldState_ = TopmostYieldState::waitingDeactivate;
        setAlwaysOnTop (false);
    }
}

void WorkshopBrowserWindow::selectTab (InitialTab tab, y2k::preset::PresetKind publishKind)
{
    if (auto* c = dynamic_cast<Content*> (getContentComponent()))
        c->selectTabExternal (tab, publishKind);
}

void WorkshopBrowserWindow::refreshSubscribedState()
{
    if (auto* c = dynamic_cast<Content*> (getContentComponent()))
        c->refreshSubscribedExternal();
}

} // namespace y2k::workshop_ui
