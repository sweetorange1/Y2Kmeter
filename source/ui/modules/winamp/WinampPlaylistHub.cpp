#include "source/ui/modules/winamp/WinampPlaylistHub.h"
#include "source/ui/modules/winamp/WinampRadioStream.h"

#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace y2k::winamp
{

namespace
{
    constexpr int kTitleBarH = 24;

    juce::String formatMinSec (double sec)
    {
        if (sec <= 0.0 || ! std::isfinite (sec))
            return "0:00";
        const int total = (int) std::llround (sec);
        const int hrs   = total / 3600;
        const int mins  = (total % 3600) / 60;
        const int secs  = total % 60;
        if (hrs > 0)
            return juce::String (hrs) + ":" + juce::String (mins).paddedLeft ('0', 2)
                 + ":" + juce::String (secs).paddedLeft ('0', 2);
        return juce::String (mins) + ":" + juce::String (secs).paddedLeft ('0', 2);
    }

    juce::String formatSpeedKBps (float kbps)
    {
        if (kbps < 0.05f || ! std::isfinite (kbps))
            return "0.0 KB/s";
        if (kbps >= 100.0f)
            return juce::String ((int) std::lround (kbps)) + " KB/s";
        return juce::String (kbps, 1) + " KB/s";
    }

    // Minimal TextEditor-only LookAndFeel: prevents JUCE 8 DirectWrite CJK garbling
    // under PinkXP's ASCII pixel typeface while preserving crisp Y2Kmeter theming.
    class HubEditorLookAndFeel final : public juce::LookAndFeel_V4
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

    void styleThemedEditor (juce::TextEditor& ed, const juce::String& placeholderEn)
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

        const auto f = PinkXP::getNoteFont (12.5f);
        ed.setFont (f);
        ed.applyFontToAllText (f, true);
        ed.applyColourToAllText (fg, true);
        ed.setTextToShowWhenEmpty (y2k::tr (placeholderEn), fg.withAlpha (0.46f));
    }

    juce::Font makeHubFont (float pt)
    {
        // Always bind live PinkXP::gTypeface via getAxisFont() so JUCE's glyph cache
        // never cross-contaminates across live language / skin switches.
        const bool isZh = y2k::i18n::getCurrentLanguageCode().startsWithIgnoreCase ("zh");
        float h = pt;
        if (! isZh && PinkXP::getSkinTokens().frameStyle == PinkXP::FrameStyle::pixelBevel)
            h = juce::jmax (8.5f, pt * 0.84f);
        return PinkXP::getAxisFont (h, juce::Font::plain);
    }

    void drawMiniActionChip (juce::Graphics& g,
                             juce::Rectangle<int> r,
                             const juce::String& label,
                             bool active,
                             bool hovered)
    {
        const auto bg = active  ? PinkXP::sel
                      : hovered ? PinkXP::face.interpolatedWith (PinkXP::sel, 0.28f)
                                : PinkXP::face;
        const auto fg = PinkXP::readableInkOn (bg);
        const auto bd = active ? PinkXP::sel : PinkXP::skinHairlineOn (PinkXP::content, 0.45f);

        g.setColour (bg);
        g.fillRect (r);
        g.setColour (bd);
        g.drawRect (r, 1);

        g.setColour (fg);
        g.setFont (makeHubFont (11.0f));
        g.drawText (label, r.reduced (2, 0), juce::Justification::centred, true);
    }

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

    // ========================================================================
    // 1) Left Sidebar: Live Queue + Saved Playlists
    // ========================================================================
    class PlaylistSidebarList final : public juce::Component
    {
    public:
        struct Row
        {
            juce::String id;      // empty == Live Queue
            juce::String name;
            int          count = 0;
            bool         isLiveQueue = false;
        };

        std::function<void (const juce::String& id)> onSelect;
        std::function<void (const juce::String& id)> onDoubleClick;

        void setRows (std::vector<Row> rows, const juce::String& selectedId, int widthPx)
        {
            rows_       = std::move (rows);
            selectedId_ = selectedId;
            hoverRow_   = -1;
            const int h = juce::jmax (120, (int) rows_.size() * kRowH + 4);
            setSize (juce::jmax (120, widthPx), h);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto bg  = PinkXP::content;
            const auto fg  = PinkXP::readableInkOn (bg);
            const auto sep = PinkXP::skinHairlineOn (bg, 0.16f);
            g.fillAll (bg);

            const auto font = makeHubFont (12.0f);
            g.setFont (font);

            for (int i = 0; i < (int) rows_.size(); ++i)
            {
                const auto& r = rows_[(size_t) i];
                const juce::Rectangle<int> rect (0, i * kRowH, getWidth(), kRowH);
                const bool sel = (r.id == selectedId_);
                const bool hov = (i == hoverRow_);

                if (sel)
                {
                    g.setColour (PinkXP::sel);
                    g.fillRect (rect);
                }
                else if (hov)
                {
                    g.setColour (PinkXP::sel.withAlpha (0.18f));
                    g.fillRect (rect);
                }

                const auto ink = sel ? PinkXP::readableInkOn (PinkXP::sel) : fg;

                const juce::String cntStr = juce::String (r.count);
                const int cntW = juce::jmax (24, cntStr.length() * 7 + 10);
                const auto cntRect = rect.withLeft (rect.getRight() - cntW - 6).withTrimmedRight (6).reduced (0, 5);
                g.setColour (sel ? ink.withAlpha (0.20f) : PinkXP::face.withAlpha (0.85f));
                g.fillRect (cntRect);
                g.setColour (sel ? ink : PinkXP::readableInkOn (PinkXP::face).withAlpha (0.80f));
                g.setFont (makeHubFont (10.5f));
                g.drawText (cntStr, cntRect, juce::Justification::centred, false);

                g.setFont (font);
                g.setColour (ink);
                const juce::String prefix = r.isLiveQueue ? juce::String (">> ") : juce::String ("# ");
                g.drawText (prefix + r.name,
                            rect.getX() + 7, rect.getY(),
                            juce::jmax (10, cntRect.getX() - rect.getX() - 10), rect.getHeight(),
                            juce::Justification::centredLeft, true);

                g.setColour (sep);
                g.fillRect (0, rect.getBottom() - 1, getWidth(), 1);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            const int next = (r >= 0 && r < (int) rows_.size()) ? r : -1;
            if (next != hoverRow_)
            {
                hoverRow_ = next;
                setMouseCursor (next >= 0 ? juce::MouseCursor::PointingHandCursor
                                          : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverRow_ != -1)
            {
                hoverRow_ = -1;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            if (r >= 0 && r < (int) rows_.size())
            {
                selectedId_ = rows_[(size_t) r].id;
                repaint();
                if (onSelect)
                    onSelect (selectedId_);
            }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            if (r >= 0 && r < (int) rows_.size() && onDoubleClick)
                onDoubleClick (rows_[(size_t) r].id);
        }

    private:
        static constexpr int kRowH = 28;
        std::vector<Row> rows_;
        juce::String     selectedId_;
        int              hoverRow_ = -1;
    };

    // ========================================================================
    // 2) Main Track List (Live Queue or Saved Playlist, filterable + inline actions)
    // ========================================================================
    class HubTrackList final : public juce::Component
    {
    public:
        struct DisplayRow
        {
            int          sourceIndex = 0;
            juce::String title;
            bool         isStream    = false;
            bool         isMissing   = false;
            bool         isPlaying   = false;
            double       durationSec = 0.0;
        };

        std::function<void (int sourceIdx)> onPlayRow;
        std::function<void (int sourceIdx)> onRemoveRow;
        std::function<void (int sourceIdx, int delta)> onMoveRow;

        void setRows (std::vector<DisplayRow> rows, bool canReorder, int widthPx)
        {
            rows_       = std::move (rows);
            canReorder_ = canReorder;
            hoverRow_   = -1;
            hoverBtn_   = 0;
            if (selectedDisplayRow_ >= (int) rows_.size())
                selectedDisplayRow_ = (int) rows_.size() - 1;
            const int h = juce::jmax (160, (int) rows_.size() * kRowH + 4);
            setSize (juce::jmax (260, widthPx), h);
            repaint();
        }

        void setEmptyHint (const juce::String& hint)
        {
            emptyHint_ = hint;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto bg  = PinkXP::content;
            const auto fg  = PinkXP::readableInkOn (bg);
            const auto sep = PinkXP::skinHairlineOn (bg, 0.14f);
            g.fillAll (bg);

            if (rows_.empty())
            {
                g.setColour (fg.withAlpha (0.58f));
                g.setFont (makeHubFont (12.5f));
                g.drawFittedText (emptyHint_, getLocalBounds().reduced (20, 24),
                                  juce::Justification::centred, 3);
                return;
            }

            const auto font = makeHubFont (12.0f);
            for (int i = 0; i < (int) rows_.size(); ++i)
            {
                const auto& r = rows_[(size_t) i];
                const juce::Rectangle<int> rowRect (0, i * kRowH, getWidth(), kRowH);
                const bool sel = (i == selectedDisplayRow_);
                const bool hov = (i == hoverRow_);

                if (sel)
                {
                    g.setColour (PinkXP::sel.withAlpha (0.26f));
                    g.fillRect (rowRect);
                }
                else if (hov)
                {
                    g.setColour (PinkXP::sel.withAlpha (0.14f));
                    g.fillRect (rowRect);
                }
                else if ((i & 1) == 1)
                {
                    g.setColour (fg.withAlpha (0.03f));
                    g.fillRect (rowRect);
                }

                const auto playR = actionRect (rowRect, 1);
                const auto upR   = actionRect (rowRect, 2);
                const auto dnR   = actionRect (rowRect, 3);
                const auto remR  = actionRect (rowRect, 4);

                const int actionsLeft = (hov || sel)
                                            ? (canReorder_ ? upR.getX() - 4 : playR.getX() - 4)
                                            : rowRect.getRight() - 4;
                const int durW = 48;
                const juce::Rectangle<int> durRect (actionsLeft - durW, rowRect.getY(), durW, rowRect.getHeight());

                g.setFont (makeHubFont (11.0f));
                g.setColour (r.isPlaying ? PinkXP::sel : fg.withAlpha (0.55f));
                g.drawText (r.isPlaying ? ">" : juce::String (r.sourceIndex + 1),
                            rowRect.getX() + 4, rowRect.getY(), 26, rowRect.getHeight(),
                            juce::Justification::centredRight, false);

                const juce::Rectangle<int> badgeR (rowRect.getX() + 34, rowRect.getY() + 5, 40, rowRect.getHeight() - 10);
                const auto badgeCol = r.isMissing ? juce::Colour (0xFFD94A4A)
                                    : r.isStream  ? PinkXP::sel
                                                  : PinkXP::face;
                g.setColour (r.isStream || r.isMissing ? badgeCol.withAlpha (0.24f) : badgeCol);
                g.fillRect (badgeR);
                g.setColour (r.isStream || r.isMissing ? badgeCol : PinkXP::skinHairlineOn (bg, 0.35f));
                g.drawRect (badgeR, 1);
                g.setColour (r.isMissing ? juce::Colour (0xFFFF6B6B)
                           : r.isStream  ? PinkXP::Craft::readableAccentOn (PinkXP::sel, bg, 3.0f)
                                         : fg.withAlpha (0.76f));
                g.setFont (makeHubFont (9.5f));
                g.drawText (r.isMissing ? "MISS" : (r.isStream ? "NET" : "FILE"),
                            badgeR, juce::Justification::centred, false);

                const int titleX = badgeR.getRight() + 7;
                const int titleW = juce::jmax (20, durRect.getX() - titleX - 4);
                g.setFont (font);
                g.setColour (r.isPlaying ? PinkXP::Craft::readableAccentOn (PinkXP::sel, bg, 3.2f)
                           : r.isMissing ? fg.withAlpha (0.48f)
                                         : fg);
                g.drawText (r.title, titleX, rowRect.getY(), titleW, rowRect.getHeight(),
                            juce::Justification::centredLeft, true);

                g.setFont (makeHubFont (11.0f));
                g.setColour (r.isStream ? PinkXP::Craft::readableAccentOn (PinkXP::sel, bg, 3.0f)
                                        : fg.withAlpha (0.68f));
                const juce::String durTxt = (r.isStream && r.durationSec <= 0.0)
                                                ? "LIVE"
                                                : (r.durationSec > 0.0 ? formatMinSec (r.durationSec) : "--:--");
                g.drawText (durTxt, durRect, juce::Justification::centredRight, false);

                if (hov || sel)
                {
                    if (canReorder_)
                    {
                        drawMiniActionChip (g, upR, "^", false, hov && hoverBtn_ == 2);
                        drawMiniActionChip (g, dnR, "v", false, hov && hoverBtn_ == 3);
                    }
                    drawMiniActionChip (g, playR, ">", r.isPlaying, hov && hoverBtn_ == 1);
                    drawMiniActionChip (g, remR,  "x", false, hov && hoverBtn_ == 4);
                }

                g.setColour (sep);
                g.fillRect (0, rowRect.getBottom() - 1, getWidth(), 1);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            const int nextRow = (r >= 0 && r < (int) rows_.size()) ? r : -1;
            const int nextBtn = (nextRow >= 0) ? hitActionButton (nextRow, e.getPosition()) : 0;
            if (nextRow != hoverRow_ || nextBtn != hoverBtn_)
            {
                hoverRow_ = nextRow;
                hoverBtn_ = nextBtn;
                setMouseCursor (nextRow >= 0 ? juce::MouseCursor::PointingHandCursor
                                             : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverRow_ != -1 || hoverBtn_ != 0)
            {
                hoverRow_ = -1;
                hoverBtn_ = 0;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            if (r < 0 || r >= (int) rows_.size())
                return;

            selectedDisplayRow_ = r;
            const int btn = hitActionButton (r, e.getPosition());
            const int srcIdx = rows_[(size_t) r].sourceIndex;
            repaint();

            if (btn == 1 && onPlayRow)            onPlayRow (srcIdx);
            else if (btn == 2 && onMoveRow)       onMoveRow (srcIdx, -1);
            else if (btn == 3 && onMoveRow)       onMoveRow (srcIdx, +1);
            else if (btn == 4 && onRemoveRow)     onRemoveRow (srcIdx);
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            if (r >= 0 && r < (int) rows_.size())
            {
                if (hitActionButton (r, e.getPosition()) == 0 && onPlayRow)
                    onPlayRow (rows_[(size_t) r].sourceIndex);
            }
        }

    private:
        static constexpr int kRowH = 26;

        juce::Rectangle<int> actionRect (juce::Rectangle<int> rowRect, int which) const noexcept
        {
            const int y = rowRect.getY() + 3;
            const int h = rowRect.getHeight() - 6;
            const int w = 22;
            const int gap = 3;
            const int rEdge = rowRect.getRight() - 6;
            if (which == 4) return { rEdge - w, y, w, h };
            if (which == 1) return { rEdge - w * 2 - gap, y, w, h };
            if (which == 3) return { rEdge - w * 3 - gap * 2, y, w, h };
            if (which == 2) return { rEdge - w * 4 - gap * 3, y, w, h };
            return {};
        }

        int hitActionButton (int rowIdx, juce::Point<int> pt) const noexcept
        {
            const juce::Rectangle<int> rr (0, rowIdx * kRowH, getWidth(), kRowH);
            if (actionRect (rr, 4).contains (pt)) return 4;
            if (actionRect (rr, 1).contains (pt)) return 1;
            if (canReorder_ && actionRect (rr, 3).contains (pt)) return 3;
            if (canReorder_ && actionRect (rr, 2).contains (pt)) return 2;
            return 0;
        }

        std::vector<DisplayRow> rows_;
        juce::String            emptyHint_;
        bool                    canReorder_         = true;
        int                     selectedDisplayRow_ = -1;
        int                     hoverRow_           = -1;
        int                     hoverBtn_           = 0;
    };

    // ========================================================================
    // 3) Global Radio Station List
    // ========================================================================
    class RadioStationList final : public juce::Component
    {
    public:
        std::function<void (const RadioStationInfo&)> onPlayStation;
        std::function<void (const RadioStationInfo&)> onQueueStation;
        std::function<void (const RadioStationInfo&)> onToggleFavorite;
        std::function<bool (const RadioStationInfo&)> isFavoriteCheck;

        void setStations (std::vector<RadioStationInfo> stations, int widthPx)
        {
            stations_ = std::move (stations);
            hoverRow_ = -1;
            hoverBtn_ = 0;
            const int h = juce::jmax (160, (int) stations_.size() * kRowH + 4);
            setSize (juce::jmax (300, widthPx), h);
            repaint();
        }

        void setEmptyMessage (const juce::String& msg)
        {
            emptyMsg_ = msg;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            const auto bg  = PinkXP::content;
            const auto fg  = PinkXP::readableInkOn (bg);
            const auto sep = PinkXP::skinHairlineOn (bg, 0.16f);
            g.fillAll (bg);

            if (stations_.empty())
            {
                g.setColour (fg.withAlpha (0.60f));
                g.setFont (makeHubFont (12.5f));
                g.drawFittedText (emptyMsg_, getLocalBounds().reduced (20, 24),
                                  juce::Justification::centred, 3);
                return;
            }

            const auto accentInk = PinkXP::Craft::readableAccentOn (PinkXP::sel, bg, 3.0f);

            for (int i = 0; i < (int) stations_.size(); ++i)
            {
                const auto& st = stations_[(size_t) i];
                const juce::Rectangle<int> rr (0, i * kRowH, getWidth(), kRowH);
                const bool hov = (i == hoverRow_);
                const bool fav = isFavoriteCheck ? isFavoriteCheck (st) : false;

                if (hov)
                {
                    g.setColour (PinkXP::sel.withAlpha (0.14f));
                    g.fillRect (rr);
                }
                else if ((i & 1) == 1)
                {
                    g.setColour (fg.withAlpha (0.03f));
                    g.fillRect (rr);
                }

                const auto playR = btnRect (rr, 1);
                const auto addR  = btnRect (rr, 2);
                const auto favR  = btnRect (rr, 3);

                drawMiniActionChip (g, playR, y2k::tr ("Play"),   false, hov && hoverBtn_ == 1);
                drawMiniActionChip (g, addR,  y2k::tr ("+Queue"), false, hov && hoverBtn_ == 2);
                drawMiniActionChip (g, favR,  fav ? "*" : "+",    fav,   hov && hoverBtn_ == 3);

                juce::String badge = st.codec.isNotEmpty() ? st.codec : "MP3";
                if (st.bitrateKbps > 0)
                    badge += " " + juce::String (st.bitrateKbps) + "k";
                if (st.country.isNotEmpty())
                    badge += " | " + st.country;

                const int badgeW = juce::jlimit (64, 128, badge.length() * 6 + 14);
                const juce::Rectangle<int> badgeR (playR.getX() - badgeW - 8, rr.getY() + 6, badgeW, 18);
                g.setColour (PinkXP::face);
                g.fillRect (badgeR);
                g.setColour (PinkXP::skinHairlineOn (bg, 0.35f));
                g.drawRect (badgeR, 1);
                g.setColour (accentInk);
                g.setFont (makeHubFont (10.0f));
                g.drawText (badge, badgeR, juce::Justification::centred, true);

                const int textW = juce::jmax (40, badgeR.getX() - rr.getX() - 14);
                g.setColour (fg);
                g.setFont (makeHubFont (12.5f));
                g.drawText (st.name, rr.getX() + 10, rr.getY() + 4, textW, 20,
                            juce::Justification::centredLeft, true);

                juce::String sub;
                if (st.curated)
                    sub = "[" + y2k::tr ("Curated") + "] ";
                if (st.tags.isNotEmpty())
                    sub += st.tags;
                if (st.votes > 0)
                    sub += (sub.isNotEmpty() ? "  |  " : "") + y2k::trf ("{0} votes", juce::String (st.votes));

                g.setColour (fg.withAlpha (0.62f));
                g.setFont (makeHubFont (10.5f));
                g.drawText (sub, rr.getX() + 10, rr.getY() + 24,
                            juce::jmax (40, playR.getX() - rr.getX() - 16), 16,
                            juce::Justification::centredLeft, true);

                g.setColour (sep);
                g.fillRect (0, rr.getBottom() - 1, getWidth(), 1);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            const int nr = (r >= 0 && r < (int) stations_.size()) ? r : -1;
            const int nb = (nr >= 0) ? hitBtn (nr, e.getPosition()) : 0;
            if (nr != hoverRow_ || nb != hoverBtn_)
            {
                hoverRow_ = nr;
                hoverBtn_ = nb;
                setMouseCursor (nr >= 0 ? juce::MouseCursor::PointingHandCursor
                                        : juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (hoverRow_ != -1 || hoverBtn_ != 0)
            {
                hoverRow_ = -1;
                hoverBtn_ = 0;
                setMouseCursor (juce::MouseCursor::NormalCursor);
                repaint();
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            if (r < 0 || r >= (int) stations_.size())
                return;
            const int b = hitBtn (r, e.getPosition());
            const auto st = stations_[(size_t) r];
            if (b == 1 && onPlayStation)          onPlayStation (st);
            else if (b == 2 && onQueueStation)    onQueueStation (st);
            else if (b == 3 && onToggleFavorite)  { onToggleFavorite (st); repaint(); }
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            const int r = e.y / kRowH;
            if (r >= 0 && r < (int) stations_.size() && hitBtn (r, e.getPosition()) == 0 && onPlayStation)
                onPlayStation (stations_[(size_t) r]);
        }

    private:
        static constexpr int kRowH = 44;

        juce::Rectangle<int> btnRect (juce::Rectangle<int> rr, int which) const noexcept
        {
            const int y = rr.getY() + 10;
            const int h = 24;
            const int rEdge = rr.getRight() - 8;
            const int favW = 26, addW = 60, playW = 52, gap = 4;
            if (which == 3) return { rEdge - favW, y, favW, h };
            if (which == 2) return { rEdge - favW - gap - addW, y, addW, h };
            if (which == 1) return { rEdge - favW - gap - addW - gap - playW, y, playW, h };
            return {};
        }

        int hitBtn (int rowIdx, juce::Point<int> pt) const noexcept
        {
            const juce::Rectangle<int> rr (0, rowIdx * kRowH, getWidth(), kRowH);
            if (btnRect (rr, 3).contains (pt)) return 3;
            if (btnRect (rr, 2).contains (pt)) return 2;
            if (btnRect (rr, 1).contains (pt)) return 1;
            return 0;
        }

        std::vector<RadioStationInfo> stations_;
        juce::String                  emptyMsg_;
        int                           hoverRow_ = -1;
        int                           hoverBtn_ = 0;
    };
} // namespace

// ============================================================================
// HubContent — Focused 2-Tab Playlists & Global Radio Hub
// ============================================================================
class WinampPlaylistHubWindow::HubContent final : public juce::Component,
                                                  public juce::FileDragAndDropTarget,
                                                  private juce::TextEditor::Listener,
                                                  private juce::Timer
{
public:
    HubContent (WinampPlaylistHubWindow& owner,
                WinampAudioEngine& engine,
                WinampPlaylistLibrary& library,
                WinampMediaSourceClient& client,
                int initialTabIndex,
                Callbacks callbacks)
        : owner_ (owner),
          engine_ (engine),
          library_ (library),
          client_ (client),
          callbacks_ (std::move (callbacks)),
          resizeCorner_ (&owner, owner.getConstrainer())
    {
        setOpaque (true);
        setWantsKeyboardFocus (true);
        setLookAndFeel (&getPinkXPLookAndFeel());

        auto prepBtn = [this] (juce::TextButton& b, const juce::String& enText)
        {
            b.setButtonText (enText);
            b.setWantsKeyboardFocus (false);
            b.setMouseClickGrabsKeyboardFocus (false);
            addAndMakeVisible (b);
        };

        // ---- Titlebar Close ----
        closeBtn_.setButtonText ("x");
        closeBtn_.getProperties().set ("y2k.iconFont", true);
        closeBtn_.setWantsKeyboardFocus (false);
        closeBtn_.onClick = [this] { owner_.closeButtonPressed(); };
        addAndMakeVisible (closeBtn_);

        // ---- Top 2 Tabs ----
        prepBtn (tabPlaylistsBtn_, "My Playlists");
        tabPlaylistsBtn_.onClick = [this] { selectTab (0); };

        prepBtn (tabRadioBtn_, "Global Radio");
        tabRadioBtn_.onClick = [this] { selectTab (1); };

        // ====================================================================
        // TAB 0: My Playlists & Live Queue
        // ====================================================================
        sidebarList_.onSelect = [this] (const juce::String& id)
        {
            selectedPlaylistId_ = id;
            cancelInlineRename();
            rebuildTrackList();
            updateTab0ButtonStates();
            resized();
        };
        sidebarList_.onDoubleClick = [this] (const juce::String& id)
        {
            selectedPlaylistId_ = id;
            if (id.isNotEmpty())
                loadSelectedPlaylistToQueue (true, 0);
        };
        sidebarViewport_.setViewedComponent (&sidebarList_, false);
        sidebarViewport_.setScrollBarsShown (true, false);
        addAndMakeVisible (sidebarViewport_);

        prepBtn (plNewBtn_,     "New");
        prepBtn (plRenameBtn_,  "Rename");
        prepBtn (plDupBtn_,     "Copy");
        prepBtn (plImportBtn_,  "Import");
        prepBtn (plExportBtn_,  "Export");
        prepBtn (plDeleteBtn_,  "Delete");

        plNewBtn_.onClick    = [this] { beginInlineNamePrompt (false); };
        plRenameBtn_.onClick = [this] { beginInlineNamePrompt (true); };
        plDupBtn_.onClick    = [this]
        {
            if (selectedPlaylistId_.isEmpty())
            {
                const auto id = library_.createPlaylist (y2k::tr ("Saved Queue"), engine_.getTracks());
                selectedPlaylistId_ = id;
                setStatus (y2k::tr ("Saved current queue as a new playlist."));
            }
            else
            {
                const auto copyId = library_.duplicatePlaylist (selectedPlaylistId_);
                if (copyId.isNotEmpty())
                {
                    selectedPlaylistId_ = copyId;
                    setStatus (y2k::tr ("Playlist duplicated."));
                }
            }
            rebuildSidebar();
            rebuildTrackList();
            updateTab0ButtonStates();
        };
        plImportBtn_.onClick = [this] { launchImportPlaylistDialog(); };
        plExportBtn_.onClick = [this] { launchExportPlaylistDialog(); };
        plDeleteBtn_.onClick = [this]
        {
            if (selectedPlaylistId_.isNotEmpty() && library_.deletePlaylist (selectedPlaylistId_))
            {
                selectedPlaylistId_.clear();
                rebuildSidebar();
                rebuildTrackList();
                updateTab0ButtonStates();
                setStatus (y2k::tr ("Playlist deleted."));
            }
        };

        // Inline Name Prompt (Create / Rename)
        inlineNameEditor_.setLookAndFeel (&editorLnf_);
        inlineNameEditor_.addListener (this);
        addChildComponent (inlineNameEditor_);
        inlineNameOkBtn_.setButtonText ("OK");
        inlineNameOkBtn_.setWantsKeyboardFocus (false);
        inlineNameOkBtn_.onClick = [this] { commitInlineNamePrompt(); };
        addChildComponent (inlineNameOkBtn_);
        inlineNameCancelBtn_.setButtonText ("x");
        inlineNameCancelBtn_.getProperties().set ("y2k.iconFont", true);
        inlineNameCancelBtn_.setWantsKeyboardFocus (false);
        inlineNameCancelBtn_.onClick = [this] { cancelInlineRename(); };
        addChildComponent (inlineNameCancelBtn_);

        // Right Track Pane controls
        trackFilterBox_.setLookAndFeel (&editorLnf_);
        trackFilterBox_.addListener (this);
        addAndMakeVisible (trackFilterBox_);

        prepBtn (trackClearFilterBtn_, "Reset");
        trackClearFilterBtn_.onClick = [this]
        {
            trackFilterBox_.clear();
            rebuildTrackList();
        };

        trackSummaryLabel_.setJustificationType (juce::Justification::centredRight);
        addAndMakeVisible (trackSummaryLabel_);

        prepBtn (qAddFilesBtn_,   "+ Files");
        prepBtn (qAddFolderBtn_,  "+ Folder");
        prepBtn (qSaveQueueBtn_,  "Save Queue");
        prepBtn (qPlayListBtn_,   "Play All");
        prepBtn (qAppendListBtn_, "+ Append");
        prepBtn (qSortNameBtn_,   "Sort A-Z");
        prepBtn (qSortDurBtn_,    "Sort Time");
        prepBtn (qDedupBtn_,      "Dedup");
        prepBtn (qCleanMissBtn_,  "Clean");
        prepBtn (qClearBtn_,      "Clear");

        qAddFilesBtn_.onClick   = [this] { launchAddAudioFilesDialog(); };
        qAddFolderBtn_.onClick  = [this] { launchAddFolderDialog(); };
        qSaveQueueBtn_.onClick  = [this] { beginInlineNamePrompt (false, true); };
        qPlayListBtn_.onClick   = [this] { loadSelectedPlaylistToQueue (true, 0); };
        qAppendListBtn_.onClick = [this] { loadSelectedPlaylistToQueue (false, 0); };
        qSortNameBtn_.onClick   = [this] { engine_.sortPlaylistByName(); notifyQueueChanged(); setStatus (y2k::tr ("Sorted queue by name.")); };
        qSortDurBtn_.onClick    = [this] { engine_.sortPlaylistByDuration(); notifyQueueChanged(); setStatus (y2k::tr ("Sorted queue by duration.")); };
        qDedupBtn_.onClick      = [this]
        {
            const int n = engine_.removeDuplicates();
            notifyQueueChanged();
            setStatus (n > 0 ? y2k::trf ("Removed {0} duplicate track(s).", juce::String (n))
                             : y2k::tr ("No duplicate tracks found."));
        };
        qCleanMissBtn_.onClick  = [this]
        {
            const int n = engine_.removeMissingLocalFiles();
            notifyQueueChanged();
            setStatus (n > 0 ? y2k::trf ("Removed {0} missing local file(s).", juce::String (n))
                             : y2k::tr ("All local track files exist."));
        };
        qClearBtn_.onClick      = [this]
        {
            if (selectedPlaylistId_.isEmpty())
            {
                engine_.clearPlaylist();
                notifyQueueChanged();
                setStatus (y2k::tr ("Live queue cleared."));
            }
            else
            {
                library_.replacePlaylistTracks (selectedPlaylistId_, {});
                rebuildSidebar();
                rebuildTrackList();
                setStatus (y2k::tr ("Saved playlist cleared."));
            }
        };

        trackList_.onPlayRow = [this] (int srcIdx)
        {
            if (selectedPlaylistId_.isEmpty())
            {
                engine_.selectAndPlay (srcIdx);
                notifyQueueChanged();
            }
            else
            {
                loadSelectedPlaylistToQueue (true, srcIdx);
            }
        };
        trackList_.onRemoveRow = [this] (int srcIdx)
        {
            if (selectedPlaylistId_.isEmpty())
            {
                engine_.removeTrack (srcIdx);
                notifyQueueChanged();
            }
            else
            {
                library_.removeTrackFromPlaylist (selectedPlaylistId_, srcIdx);
                rebuildSidebar();
                rebuildTrackList();
            }
        };
        trackList_.onMoveRow = [this] (int srcIdx, int delta)
        {
            const int dst = srcIdx + delta;
            if (selectedPlaylistId_.isEmpty())
            {
                engine_.moveTrack (srcIdx, dst);
                notifyQueueChanged();
            }
            else
            {
                library_.moveTrackInPlaylist (selectedPlaylistId_, srcIdx, dst);
                rebuildTrackList();
            }
        };
        trackViewport_.setViewedComponent (&trackList_, false);
        trackViewport_.setScrollBarsShown (true, false);
        addAndMakeVisible (trackViewport_);

        // ====================================================================
        // TAB 1: Global Free Radio (with Live Speed & Buffer Cache Monitor)
        // ====================================================================
        radioSearchBox_.setLookAndFeel (&editorLnf_);
        radioSearchBox_.addListener (this);
        addAndMakeVisible (radioSearchBox_);

        prepBtn (radioSearchBtn_, "Search");
        radioSearchBtn_.onClick = [this] { triggerRadioSearch (radioSearchBox_.getText(), {}); };

        prepBtn (radioCodecOnlyBtn_, "MP3 / OGG Only");
        radioCodecOnlyBtn_.setToggleState (true, juce::dontSendNotification);
        radioCodecOnlyBtn_.onClick = [this]
        {
            radioPlayableOnly_ = ! radioPlayableOnly_;
            radioCodecOnlyBtn_.setToggleState (radioPlayableOnly_, juce::dontSendNotification);
            refreshCurrentRadioView();
        };

        prepBtn (radioCuratedBtn_, "Curated Y2K");
        radioCuratedBtn_.onClick = [this] { showCuratedRadio(); };

        prepBtn (radioTopBtn_, "Top Voted");
        radioTopBtn_.onClick = [this] { triggerRadioTopVoted(); };

        prepBtn (radioFavBtn_, "Favorites");
        radioFavBtn_.onClick = [this] { showFavoriteRadio(); };

        prepBtn (radioRetryBtn_, "Retry");
        radioRetryBtn_.onClick = [this] { retryRadioConnection(); };
        radioRetryBtn_.setVisible (false);
        addChildComponent (radioRetryBtn_);

        // Cache / Pre-buffer depth preset buttons (2s / 4s / 8s / 15s)
        static constexpr float kBufPresets[4] = { 2.0f, 4.0f, 8.0f, 15.0f };
        static const char*     kBufLabels[4]  = { "2s", "4s", "8s", "15s" };
        for (int i = 0; i < 4; ++i)
        {
            auto& btn = radioBufBtns_[(size_t) i];
            prepBtn (btn, kBufLabels[i]);
            const float sec = kBufPresets[i];
            btn.onClick = [this, sec]
            {
                engine_.setRadioBufferSeconds (sec);
                if (callbacks_.onBufferSecondsChanged)
                    callbacks_.onBufferSecondsChanged (sec);
                updateBufferPresetButtons();
                setStatus (y2k::trf ("Radio cache buffer set to {0}s.", juce::String ((int) std::lround (sec))));
                repaint();
            };
        }
        updateBufferPresetButtons();

        static const char* kRadioTags[] = {
            "lo-fi", "vaporwave", "synthwave", "cyberpunk", "chiptune",
            "jazz", "anime", "techno", "ambient", "indie"
        };
        for (const char* t : kRadioTags)
        {
            auto btn = std::make_unique<juce::TextButton>();
            btn->setButtonText (t);
            btn->setWantsKeyboardFocus (false);
            btn->setMouseClickGrabsKeyboardFocus (false);
            const juce::String tag (t);
            btn->onClick = [this, tag]
            {
                radioSearchBox_.setText ({}, juce::dontSendNotification);
                triggerRadioSearch ({}, tag);
            };
            addAndMakeVisible (*btn);
            radioTagBtns_.push_back (std::move (btn));
        }

        radioList_.isFavoriteCheck = [this] (const RadioStationInfo& st)
        {
            return library_.isFavoriteStation (st.uuid.isNotEmpty() ? st.uuid : st.urlResolved);
        };
        radioList_.onPlayStation = [this] (const RadioStationInfo& st)
        {
            const int idx = engine_.addStreamUrl (st.urlResolved, st.name);
            if (idx >= 0)
            {
                engine_.selectAndPlay (idx);
                notifyQueueChanged();
                setStatus (y2k::trf ("Tuning in: {0}", st.name));
            }
        };
        radioList_.onQueueStation = [this] (const RadioStationInfo& st)
        {
            const int idx = engine_.addStreamUrl (st.urlResolved, st.name);
            if (idx >= 0)
            {
                notifyQueueChanged();
                setStatus (y2k::trf ("Added station to queue: {0}", st.name));
            }
        };
        radioList_.onToggleFavorite = [this] (const RadioStationInfo& st)
        {
            const bool nowFav = library_.toggleFavoriteStation (st);
            setStatus (nowFav ? y2k::trf ("Favorited station: {0}", st.name)
                              : y2k::trf ("Removed from favorites: {0}", st.name));
            if (radioViewMode_ == RadioViewMode::favorites)
                showFavoriteRadio();
        };
        radioViewport_.setViewedComponent (&radioList_, false);
        radioViewport_.setScrollBarsShown (true, false);
        addAndMakeVisible (radioViewport_);

        // ====================================================================
        // Persistent Bottom Now-Playing & Mini Transport Strip
        // ====================================================================
        statusLabel_.setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (statusLabel_);

        auto prepTransportBtn = [this] (juce::TextButton& b, const char* sym)
        {
            b.setButtonText (sym);
            b.getProperties().set ("y2k.iconFont", true);
            b.setWantsKeyboardFocus (false);
            b.setMouseClickGrabsKeyboardFocus (false);
            addAndMakeVisible (b);
        };
        prepTransportBtn (miniPrevBtn_, "|<");
        prepTransportBtn (miniPlayBtn_, ">||");
        prepTransportBtn (miniStopBtn_, "[]");
        prepTransportBtn (miniNextBtn_, ">|");

        miniPrevBtn_.onClick = [this] { if (callbacks_.onTransportPrev)      callbacks_.onTransportPrev(); };
        miniPlayBtn_.onClick = [this] { if (callbacks_.onTransportPlayPause) callbacks_.onTransportPlayPause(); };
        miniStopBtn_.onClick = [this] { if (callbacks_.onTransportStop)      callbacks_.onTransportStop(); };
        miniNextBtn_.onClick = [this] { if (callbacks_.onTransportNext)      callbacks_.onTransportNext(); };

        addAndMakeVisible (resizeCorner_);

        themeToken_ = PinkXP::subscribeThemeChanged ([this]
        {
            applyThemeStyling();
            repaint();
        });
        langToken_ = y2k::i18n::subscribe ([this]
        {
            applyThemeStyling();
            rebuildSidebar();
            rebuildTrackList();
            refreshCurrentRadioView (false);
            repaint();
        });

        applyThemeStyling();
        rebuildSidebar();
        rebuildTrackList();
        showCuratedRadio();
        selectTab (juce::jlimit (0, 1, initialTabIndex));
        if (activeTab_ == 0)
            setStatus (y2k::trf ("Ready - {0} track(s) in Live Queue.", juce::String (engine_.getTrackCount())));

        startTimer (250);
    }

    ~HubContent() override
    {
        stopTimer();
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

        for (auto* ed : allEditors())
        {
            ed->removeListener (this);
            ed->setLookAndFeel (nullptr);
        }
        setLookAndFeel (nullptr);
    }

    void selectTab (int tabIndex)
    {
        activeTab_ = juce::jlimit (0, 1, tabIndex);
        tabPlaylistsBtn_.setToggleState (activeTab_ == 0, juce::dontSendNotification);
        tabRadioBtn_.setToggleState     (activeTab_ == 1, juce::dontSendNotification);

        updateTabChildVisibility();
        if (activeTab_ == 0)
        {
            rebuildSidebar();
            rebuildTrackList();
        }
        else
        {
            updateBufferPresetButtons();
        }
        resized();
        repaint();
    }

    void refreshLiveQueueView()
    {
        rebuildSidebar();
        if (selectedPlaylistId_.isEmpty())
            rebuildTrackList();
        updateBufferPresetButtons();
        repaint();
    }

    void setRadioTelemetryOverrideForTest (const RadioStreamMetadata& meta)
    {
        hasTestRadioMeta_ = true;
        testRadioMeta_    = meta;
        updateBufferPresetButtons();
        resized();
        repaint();
    }

    void simulateRadioCatalogOfflineForTest (bool offline, const juce::String& errReason)
    {
        radioCatalogOffline_ = offline;
        radioCatalogError_   = errReason;
        if (offline)
            setStatus (y2k::trf ("Radio directory offline ({0}) - showing built-in curated MP3 stations",
                                 y2k::tr (errReason.isNotEmpty() ? errReason : juce::String ("Connection failed"))));
        resized();
        repaint();
    }

    // ---- Drag & Drop support straight onto the Hub ----
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        for (const auto& p : files)
        {
            juce::File f (p);
            if (f.isDirectory()
                || WinampAudioEngine::isSupportedAudioFile (f)
                || WinampAudioEngine::isPlaylistFile (f))
                return true;
        }
        return false;
    }

    void fileDragEnter (const juce::StringArray&, int, int) override
    {
        fileDragOver_ = true;
        repaint();
    }

    void fileDragExit (const juce::StringArray&) override
    {
        fileDragOver_ = false;
        repaint();
    }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        fileDragOver_ = false;
        juce::Array<juce::File> arr;
        for (const auto& p : files)
            arr.add (juce::File (p));

        if (selectedPlaylistId_.isEmpty())
        {
            const int added = engine_.addFiles (arr);
            if (added > 0)
            {
                notifyQueueChanged();
                setStatus (y2k::trf ("Added {0} track(s) to Live Queue.", juce::String (added)));
            }
        }
        else
        {
            const auto entries = engine_.scanFilesAndPlaylistsToEntries (arr);
            if (! entries.empty())
            {
                library_.appendTracksToPlaylist (selectedPlaylistId_, entries);
                rebuildSidebar();
                rebuildTrackList();
                setStatus (y2k::trf ("Added {0} track(s) to saved playlist.", juce::String ((int) entries.size())));
            }
        }
        selectTab (0);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            if (inlineRenameActive_)
            {
                cancelInlineRename();
                return true;
            }
            owner_.closeButtonPressed();
            return true;
        }
        return false;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (titleBarRect_.contains (e.getPosition()) && ! closeBtn_.getBounds().contains (e.getPosition()))
        {
            draggingTitle_   = true;
            dragStartScreen_ = e.getScreenPosition();
            dragStartWinPos_ = owner_.getPosition();
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (draggingTitle_)
            owner_.setTopLeftPosition (dragStartWinPos_ + (e.getScreenPosition() - dragStartScreen_));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        draggingTitle_ = false;
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds();
        PinkXP::drawRaised (g, bounds, PinkXP::face);

        if (! titleBarRect_.isEmpty())
        {
            PinkXP::drawPinkTitleBar (g, titleBarRect_, "Winamp Playlists & Global Radio", 11.0f);
            g.setColour (PinkXP::titleBarDividerColour());
            g.fillRect (titleBarRect_.getX(), titleBarRect_.getBottom(), titleBarRect_.getWidth(), 1);
        }

        const auto faceInk = PinkXP::readableInkOn (PinkXP::face);
        const auto divCol  = PinkXP::skinHairlineOn (PinkXP::face, 0.35f);

        g.setColour (divCol);
        g.fillRect (4, tabBarBottomY_, getWidth() - 8, 1);
        g.fillRect (4, footerTopY_,    getWidth() - 8, 1);

        if (activeTab_ == 0)
        {
            PinkXP::drawSunken (g, sidebarViewport_.getBounds().expanded (1), PinkXP::content);
            PinkXP::drawSunken (g, trackViewport_.getBounds().expanded (1), PinkXP::content);

            g.setColour (faceInk.withAlpha (0.85f));
            g.setFont (makeHubFont (11.5f));
            g.drawText (y2k::tr ("Saved Playlists"), sidebarHeaderRect_, juce::Justification::centredLeft, true);
        }
        else if (activeTab_ == 1)
        {
            paintRadioTelemetryBar (g);
            paintRadioNoticeBanner (g);
            PinkXP::drawSunken (g, radioViewport_.getBounds().expanded (1), PinkXP::content);
        }

        // Persistent bottom Now-Playing & Live Speed summary pill
        if (! nowPlayingChipRect_.isEmpty())
        {
            PinkXP::drawSunken (g, nowPlayingChipRect_, PinkXP::content);
            const auto npBg = PinkXP::content;
            const auto npFg = PinkXP::readableInkOn (npBg);
            const auto meta = currentRadioMetadata();
            const bool activeRadio = hasTestRadioMeta_ || (engine_.isCurrentTrackStream() && meta.status != RadioStreamStatus::idle);
            const bool radioErr    = activeRadio && (meta.status == RadioStreamStatus::error);

            const juce::Rectangle<int> tagR (nowPlayingChipRect_.getX() + 4,
                                             nowPlayingChipRect_.getY() + 4,
                                             48, nowPlayingChipRect_.getHeight() - 8);
            const auto tagBg = radioErr ? juce::Colour (0xFFD93848)
                                        : (activeRadio ? PinkXP::sel : PinkXP::face);
            g.setColour (tagBg);
            g.fillRect (tagR);
            g.setColour (radioErr ? juce::Colours::white
                                  : (activeRadio ? PinkXP::readableInkOn (PinkXP::sel) : PinkXP::readableInkOn (PinkXP::face)));
            g.setFont (makeHubFont (9.5f));
            const juce::String badgeText = radioErr ? "ERR"
                                                    : (activeRadio
                                                           ? (meta.status == RadioStreamStatus::buffering ? "BUF" : "RADIO")
                                                           : "LOCAL");
            g.drawText (badgeText, tagR, juce::Justification::centred, false);

            int textRight = nowPlayingChipRect_.getRight() - 6;
            if (activeRadio)
            {
                const juce::String spdStr = radioErr ? y2k::tr ("OFFLINE") : formatSpeedKBps (meta.downloadSpeedKBps);
                const int spdW = 72;
                const juce::Rectangle<int> spdR (textRight - spdW, nowPlayingChipRect_.getY(), spdW, nowPlayingChipRect_.getHeight());
                const auto spdCol = radioErr
                                        ? PinkXP::Craft::readableAccentOn (juce::Colour (0xFFFF6B6B), npBg, 4.5f)
                                        : PinkXP::Craft::readableAccentOn (PinkXP::sel, npBg, 4.5f);
                g.setColour (spdCol);
                g.setFont (makeHubFont (10.5f));
                g.drawText (spdStr, spdR, juce::Justification::centredRight, false);
                textRight = spdR.getX() - 6;
            }

            g.setColour (npFg);
            g.setFont (makeHubFont (11.5f));
            g.drawText (buildNowPlayingSummaryText(),
                        tagR.getRight() + 7, nowPlayingChipRect_.getY(),
                        juce::jmax (20, textRight - tagR.getRight() - 8),
                        nowPlayingChipRect_.getHeight(),
                        juce::Justification::centredLeft, true);
        }

        if (fileDragOver_)
        {
            g.setColour (PinkXP::sel.withAlpha (0.24f));
            g.fillRect (bounds);
            g.setColour (PinkXP::sel);
            g.drawRect (bounds.reduced (2), 3);
            g.setColour (juce::Colours::white);
            g.setFont (makeHubFont (15.0f));
            g.drawText (y2k::tr ("Drop Audio Files / Folders / .m3u / .pls to Import"),
                        bounds, juce::Justification::centred, true);
        }
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced (3);

        // 1) Titlebar
        titleBarRect_ = b.removeFromTop (kTitleBarH);
        const int cbSize = 18;
        closeBtn_.setBounds (titleBarRect_.getRight() - cbSize - 3,
                             titleBarRect_.getY() + (kTitleBarH - cbSize) / 2,
                             cbSize, cbSize);

        b.removeFromTop (4);

        // 2) Top 2-Tab Bar (spacious, equal split)
        auto tabRow = b.removeFromTop (30).reduced (6, 2);
        const int tabGap = 6;
        const int tabW   = (tabRow.getWidth() - tabGap) / 2;
        tabPlaylistsBtn_.setBounds (tabRow.removeFromLeft (tabW));
        tabRow.removeFromLeft (tabGap);
        tabRadioBtn_.setBounds (tabRow);

        tabBarBottomY_ = b.getY() + 2;
        b.removeFromTop (6);

        // 3) Persistent Bottom Footer
        auto footer = b.removeFromBottom (40);
        footerTopY_ = footer.getY();
        resizeCorner_.setBounds (getWidth() - 16, getHeight() - 16, 14, 14);
        auto fRow = footer.reduced (6, 6);
        fRow.removeFromRight (14);
        const int tBtnW = 30;
        miniNextBtn_.setBounds (fRow.removeFromRight (tBtnW));     fRow.removeFromRight (3);
        miniStopBtn_.setBounds (fRow.removeFromRight (tBtnW));     fRow.removeFromRight (3);
        miniPlayBtn_.setBounds (fRow.removeFromRight (tBtnW + 4)); fRow.removeFromRight (3);
        miniPrevBtn_.setBounds (fRow.removeFromRight (tBtnW));     fRow.removeFromRight (8);

        const int npW = juce::jmin (330, (fRow.getWidth() * 55) / 100);
        nowPlayingChipRect_ = fRow.removeFromLeft (npW);
        fRow.removeFromLeft (8);
        statusLabel_.setBounds (fRow);

        // 4) Active Tab Workspace
        auto content = b.reduced (6, 2);
        if (activeTab_ == 0)      layoutTabPlaylists (content);
        else                      layoutTabRadio (content);
    }

private:
    enum class RadioViewMode { curated, search, topVoted, favorites };

    std::vector<juce::TextEditor*> allEditors()
    {
        return { &inlineNameEditor_, &trackFilterBox_, &radioSearchBox_ };
    }

    RadioStreamMetadata currentRadioMetadata() const
    {
        if (hasTestRadioMeta_)
            return testRadioMeta_;
        return engine_.getRadioMetadata();
    }

    void notifyQueueChanged()
    {
        if (callbacks_.onQueueMutated)
            callbacks_.onQueueMutated();
        rebuildSidebar();
        rebuildTrackList();
        repaint();
    }

    void setStatus (const juce::String& text)
    {
        statusLabel_.setText (text, juce::dontSendNotification);
    }

    void updateBufferPresetButtons()
    {
        static constexpr float kBufPresets[4] = { 2.0f, 4.0f, 8.0f, 15.0f };
        const float activeSec = hasTestRadioMeta_ ? testRadioMeta_.targetBufferSec : engine_.getRadioBufferSeconds();
        int bestIdx = 1;
        float bestDiff = 999.0f;
        for (int i = 0; i < 4; ++i)
        {
            const float d = std::abs (activeSec - kBufPresets[i]);
            if (d < bestDiff)
            {
                bestDiff = d;
                bestIdx  = i;
            }
        }
        for (int i = 0; i < 4; ++i)
            radioBufBtns_[(size_t) i].setToggleState (i == bestIdx, juce::dontSendNotification);
    }

    juce::String buildNowPlayingSummaryText() const
    {
        if (const auto* tr = engine_.getCurrentTrack())
        {
            const auto live = engine_.getCurrentStreamLiveTitle();
            return live.isNotEmpty() ? (tr->displayTitle + " - " + live) : tr->displayTitle;
        }
        return y2k::tr ("Idle - select a track or radio station");
    }

    void paintRadioTelemetryBar (juce::Graphics& g)
    {
        if (radioTelemetryRect_.isEmpty())
            return;

        PinkXP::drawSunken (g, radioTelemetryRect_, PinkXP::content);
        const auto bg  = PinkXP::content;
        const auto fg  = PinkXP::readableInkOn (bg);
        const auto acc   = PinkXP::Craft::readableAccentOn (PinkXP::sel, bg, 4.5f);
        const auto amber = PinkXP::Craft::readableAccentOn (juce::Colour (0xFFFFB74D), bg, 4.5f);
        const auto errC  = PinkXP::Craft::readableAccentOn (juce::Colour (0xFFFF6B6B), bg, 4.5f);
        const auto meta  = currentRadioMetadata();

        auto inner = radioTelemetryRect_.reduced (8, 5);
        // Reserve right side for Cache preset label + 4 buttons
        inner.setRight (juce::jmax (inner.getX() + 120, radioBufLabelRect_.getX() - 8));

        // 1) Status pill
        juce::String stLabel = y2k::tr ("IDLE");
        juce::Colour stCol   = fg.withAlpha (0.55f);
        bool stActive        = false;
        if (meta.status == RadioStreamStatus::connecting)
        {
            stLabel  = y2k::tr ("CONNECTING");
            stCol    = acc;
            stActive = true;
        }
        else if (meta.status == RadioStreamStatus::buffering)
        {
            const int pct = juce::jlimit (0, 100, (int) std::lround (meta.bufferProgress01 * 100.0f));
            stLabel  = y2k::trf ("BUFFERING {0}%", juce::String (pct));
            stCol    = amber;
            stActive = true;
        }
        else if (meta.status == RadioStreamStatus::playing)
        {
            stLabel  = y2k::tr ("LIVE");
            stCol    = acc;
            stActive = true;
        }
        else if (meta.status == RadioStreamStatus::error)
        {
            stLabel = y2k::tr ("ERROR");
            stCol   = errC;
        }

        const int pillW = juce::jlimit (56, 118, stLabel.length() * 8 + 18);
        const auto pillR = inner.removeFromLeft (pillW);
        g.setColour (stActive ? stCol.withAlpha (0.18f) : PinkXP::face);
        g.fillRect (pillR);
        g.setColour (stActive ? stCol : PinkXP::skinHairlineOn (bg, 0.35f));
        g.drawRect (pillR, 1);
        g.setColour (stCol);
        g.setFont (makeHubFont (10.5f));
        g.drawText (stLabel, pillR, juce::Justification::centred, true);

        inner.removeFromLeft (10);

        // 2) Live Download Speed readout
        const auto spdArea = inner.removeFromLeft (128);
        const bool hasSpeed = (meta.downloadSpeedKBps > 0.05f);
        const auto spdCol = (meta.status == RadioStreamStatus::playing || meta.status == RadioStreamStatus::buffering)
                                ? (meta.downloadSpeedKBps >= 10.0f ? acc : amber)
                                : fg.withAlpha (0.55f);
        g.setColour (fg.withAlpha (0.66f));
        g.setFont (makeHubFont (10.5f));
        const auto spdPrefix = y2k::tr ("Speed: ");
        const int pfxW = juce::jlimit (36, 56, spdPrefix.length() * 8 + 4);
        g.drawText (spdPrefix, spdArea.getX(), spdArea.getY(), pfxW, spdArea.getHeight(),
                    juce::Justification::centredLeft, false);
        g.setColour (hasSpeed ? spdCol : fg.withAlpha (0.55f));
        g.drawText (formatSpeedKBps (meta.downloadSpeedKBps),
                    spdArea.getX() + pfxW, spdArea.getY(),
                    juce::jmax (20, spdArea.getWidth() - pfxW), spdArea.getHeight(),
                    juce::Justification::centredLeft, false);

        inner.removeFromLeft (8);

        // 3) Visual Audio Cache Runway Bar + seconds label
        if (inner.getWidth() >= 90)
        {
            const juce::String bufTxt = y2k::trf ("Cache: {0}s", juce::String (meta.bufferedSec, 1));
            const int txtW = 86;
            const auto txtR = inner.removeFromLeft (txtW);
            g.setColour (fg.withAlpha (0.82f));
            g.setFont (makeHubFont (10.5f));
            g.drawText (bufTxt, txtR, juce::Justification::centredLeft, true);

            const auto barR = inner.reduced (2, 6);
            if (barR.getWidth() >= 24 && barR.getHeight() >= 4)
            {
                g.setColour (PinkXP::face);
                g.fillRect (barR);
                g.setColour (PinkXP::skinHairlineOn (bg, 0.35f));
                g.drawRect (barR, 1);

                const float ratio = juce::jlimit (0.0f, 1.0f,
                                                  meta.bufferedSec / juce::jmax (2.0f, meta.targetBufferSec));
                const int fw = (int) std::lround (ratio * (float) juce::jmax (0, barR.getWidth() - 2));
                if (fw > 0)
                {
                    const auto barCol = (meta.status == RadioStreamStatus::buffering)
                                            ? juce::Colour (0xFFFFB74D)
                                            : PinkXP::sel;
                    g.setColour (barCol);
                    g.fillRect (barR.getX() + 1, barR.getY() + 1, fw, barR.getHeight() - 2);
                }
            }
        }

        // Right-side "Buffer:" label right next to the 2s / 4s / 8s / 15s preset buttons
        g.setColour (fg.withAlpha (0.76f));
        g.setFont (makeHubFont (10.5f));
        g.drawText (y2k::tr ("Buffer:"), radioBufLabelRect_, juce::Justification::centredRight, true);
    }

    bool isRadioNoticeBannerVisible() const
    {
        if (activeTab_ != 1)
            return false;
        return radioCatalogOffline_ || (currentRadioMetadata().status == RadioStreamStatus::error);
    }

    void paintRadioNoticeBanner (juce::Graphics& g)
    {
        if (radioNoticeBannerRect_.isEmpty())
            return;

        const auto meta        = currentRadioMetadata();
        const bool isStreamErr = (meta.status == RadioStreamStatus::error);
        const auto bg          = PinkXP::content;
        const auto fg          = PinkXP::readableInkOn (bg);
        const auto warnCol     = isStreamErr
                                     ? PinkXP::Craft::readableAccentOn (juce::Colour (0xFFFF6B6B), bg, 4.5f)
                                     : PinkXP::Craft::readableAccentOn (juce::Colour (0xFFFFB74D), bg, 4.5f);

        PinkXP::drawSunken (g, radioNoticeBannerRect_, bg);
        g.setColour (warnCol.withAlpha (0.14f));
        g.fillRect (radioNoticeBannerRect_.reduced (1));
        g.setColour (warnCol);
        g.drawRect (radioNoticeBannerRect_, 2);

        const auto badge = juce::Rectangle<int> (radioNoticeBannerRect_.getX() + 8,
                                                 radioNoticeBannerRect_.getCentreY() - 9,
                                                 18, 18);
        g.setColour (warnCol);
        g.fillRect (badge);
        g.setColour (PinkXP::readableInkOn (warnCol));
        g.setFont (makeHubFont (11.5f));
        g.drawText ("!", badge, juce::Justification::centred, false);

        const int textRight = radioRetryBtn_.isVisible()
                                  ? (radioRetryBtn_.getX() - 8)
                                  : (radioNoticeBannerRect_.getRight() - 8);
        const auto textRect = juce::Rectangle<int> (badge.getRight() + 8,
                                                    radioNoticeBannerRect_.getY() + 2,
                                                    juce::jmax (60, textRight - badge.getRight() - 8),
                                                    radioNoticeBannerRect_.getHeight() - 4);

        const juce::String msg = isStreamErr
                                     ? y2k::tr ("Unable to connect to radio stream (network or regional restriction). Check proxy, try a larger cache buffer, or pick another station.")
                                     : y2k::tr ("Global radio directory unreachable (network or IP restricted) - showing built-in curated stations.");
        g.setColour (fg);
        g.setFont (makeHubFont (11.0f));
        g.drawText (msg, textRect, juce::Justification::centredLeft, true);
    }

    void retryRadioConnection()
    {
        const auto meta = currentRadioMetadata();
        if (meta.status == RadioStreamStatus::error)
        {
            hasTestRadioMeta_ = false;
            const int cur = engine_.getCurrentIndex();
            if (cur >= 0)
                engine_.selectAndPlay (cur);
            else
                engine_.play();
            setStatus (y2k::tr ("Retrying radio stream connection..."));
            resized();
            repaint();
            return;
        }

        if (radioCatalogOffline_)
        {
            radioCatalogOffline_ = false;
            radioCatalogError_.clear();
            resized();
            refreshCurrentRadioView (true);
        }
    }

    void layoutTabPlaylists (juce::Rectangle<int> area)
    {
        auto left = area.removeFromLeft (220);
        area.removeFromLeft (8);

        sidebarHeaderRect_ = left.removeFromTop (20);

        auto sideBtns2 = left.removeFromBottom (26);
        left.removeFromBottom (4);
        auto sideBtns1 = left.removeFromBottom (26);
        left.removeFromBottom (5);

        const int bw = (sideBtns1.getWidth() - 8) / 3;
        plNewBtn_.setBounds    (sideBtns1.removeFromLeft (bw)); sideBtns1.removeFromLeft (4);
        plRenameBtn_.setBounds (sideBtns1.removeFromLeft (bw)); sideBtns1.removeFromLeft (4);
        plDupBtn_.setBounds    (sideBtns1);

        plImportBtn_.setBounds (sideBtns2.removeFromLeft (bw)); sideBtns2.removeFromLeft (4);
        plExportBtn_.setBounds (sideBtns2.removeFromLeft (bw)); sideBtns2.removeFromLeft (4);
        plDeleteBtn_.setBounds (sideBtns2);

        if (inlineRenameActive_)
        {
            auto renRow = left.removeFromBottom (26);
            left.removeFromBottom (4);
            inlineNameCancelBtn_.setBounds (renRow.removeFromRight (24));
            renRow.removeFromRight (3);
            inlineNameOkBtn_.setBounds (renRow.removeFromRight (38));
            renRow.removeFromRight (3);
            inlineNameEditor_.setBounds (renRow);
        }

        sidebarViewport_.setBounds (left.reduced (1));
        sidebarList_.setSize (juce::jmax (120, sidebarViewport_.getWidth() - sidebarViewport_.getScrollBarThickness()),
                              sidebarList_.getHeight());

        auto filterRow = area.removeFromTop (26);
        trackSummaryLabel_.setBounds (filterRow.removeFromRight (146));
        filterRow.removeFromRight (6);
        trackClearFilterBtn_.setBounds (filterRow.removeFromRight (56));
        filterRow.removeFromRight (5);
        trackFilterBox_.setBounds (filterRow);

        area.removeFromTop (5);

        auto toolRow = area.removeFromTop (25);
        const bool isLive = selectedPlaylistId_.isEmpty();
        qSaveQueueBtn_.setVisible  (isLive);
        qSortNameBtn_.setVisible   (isLive);
        qSortDurBtn_.setVisible    (isLive);
        qDedupBtn_.setVisible      (isLive);
        qCleanMissBtn_.setVisible  (isLive);
        qPlayListBtn_.setVisible   (! isLive);
        qAppendListBtn_.setVisible (! isLive);

        auto placeTool = [&toolRow] (juce::TextButton& btn, int w)
        {
            btn.setBounds (toolRow.removeFromLeft (w));
            toolRow.removeFromLeft (4);
        };

        if (isLive)
        {
            placeTool (qAddFilesBtn_,  78);
            placeTool (qAddFolderBtn_, 74);
            placeTool (qSaveQueueBtn_, 90);
            placeTool (qSortNameBtn_,  68);
            placeTool (qSortDurBtn_,   72);
            placeTool (qDedupBtn_,     54);
            placeTool (qCleanMissBtn_, 56);
            qClearBtn_.setBounds (toolRow.removeFromRight (52));
        }
        else
        {
            placeTool (qPlayListBtn_,   82);
            placeTool (qAppendListBtn_, 84);
            placeTool (qAddFilesBtn_,   78);
            placeTool (qAddFolderBtn_,  74);
            qClearBtn_.setBounds (toolRow.removeFromRight (58));
        }

        area.removeFromTop (6);
        trackViewport_.setBounds (area.reduced (1));
        trackList_.setSize (juce::jmax (260, trackViewport_.getWidth() - trackViewport_.getScrollBarThickness()),
                            trackList_.getHeight());
    }

    void layoutTabRadio (juce::Rectangle<int> area)
    {
        auto row1 = area.removeFromTop (28);
        radioCodecOnlyBtn_.setBounds (row1.removeFromRight (122));
        row1.removeFromRight (6);
        radioSearchBtn_.setBounds (row1.removeFromRight (74));
        row1.removeFromRight (6);
        radioSearchBox_.setBounds (row1);

        area.removeFromTop (5);

        auto row2 = area.removeFromTop (26);
        radioCuratedBtn_.setBounds (row2.removeFromLeft (102)); row2.removeFromLeft (5);
        radioTopBtn_.setBounds     (row2.removeFromLeft (90));  row2.removeFromLeft (5);
        radioFavBtn_.setBounds     (row2.removeFromLeft (92));  row2.removeFromLeft (10);

        for (auto& tb : radioTagBtns_)
        {
            const int tw = juce::jmax (50, tb->getButtonText().length() * 7 + 16);
            if (row2.getWidth() >= tw)
            {
                tb->setVisible (true);
                tb->setBounds (row2.removeFromLeft (tw));
                row2.removeFromLeft (4);
            }
            else
            {
                tb->setVisible (false);
            }
        }

        area.removeFromTop (6);

        // Live Radio Stream Telemetry & Cache Buffer Bar
        radioTelemetryRect_ = area.removeFromTop (34);
        auto telRight = radioTelemetryRect_.reduced (6, 5);
        const int bufBtnW = 34;
        for (int i = 3; i >= 0; --i)
        {
            radioBufBtns_[(size_t) i].setBounds (telRight.removeFromRight (bufBtnW));
            telRight.removeFromRight (3);
        }
        radioBufLabelRect_ = telRight.removeFromRight (52);

        area.removeFromTop (6);

        // Conditional Offline Directory / Stream Connection Failed notice banner
        lastRadioErrorVisible_ = isRadioNoticeBannerVisible();
        if (lastRadioErrorVisible_)
        {
            radioNoticeBannerRect_ = area.removeFromTop (34);
            auto bInner = radioNoticeBannerRect_.reduced (6, 4);
            radioRetryBtn_.setVisible (true);
            radioRetryBtn_.setBounds (bInner.removeFromRight (76));
            area.removeFromTop (6);
        }
        else
        {
            radioNoticeBannerRect_ = {};
            radioRetryBtn_.setVisible (false);
        }

        radioViewport_.setBounds (area.reduced (1));
        radioList_.setSize (juce::jmax (300, radioViewport_.getWidth() - radioViewport_.getScrollBarThickness()),
                            radioList_.getHeight());
    }

    void updateTabChildVisibility()
    {
        const bool t0 = (activeTab_ == 0);
        const bool t1 = (activeTab_ == 1);

        sidebarViewport_.setVisible (t0);
        plNewBtn_.setVisible (t0);
        plRenameBtn_.setVisible (t0);
        plDupBtn_.setVisible (t0);
        plImportBtn_.setVisible (t0);
        plExportBtn_.setVisible (t0);
        plDeleteBtn_.setVisible (t0);
        inlineNameEditor_.setVisible (t0 && inlineRenameActive_);
        inlineNameOkBtn_.setVisible (t0 && inlineRenameActive_);
        inlineNameCancelBtn_.setVisible (t0 && inlineRenameActive_);
        trackFilterBox_.setVisible (t0);
        trackClearFilterBtn_.setVisible (t0);
        trackSummaryLabel_.setVisible (t0);
        qAddFilesBtn_.setVisible (t0);
        qAddFolderBtn_.setVisible (t0);
        qSaveQueueBtn_.setVisible (t0 && selectedPlaylistId_.isEmpty());
        qPlayListBtn_.setVisible (t0 && selectedPlaylistId_.isNotEmpty());
        qAppendListBtn_.setVisible (t0 && selectedPlaylistId_.isNotEmpty());
        qSortNameBtn_.setVisible (t0 && selectedPlaylistId_.isEmpty());
        qSortDurBtn_.setVisible (t0 && selectedPlaylistId_.isEmpty());
        qDedupBtn_.setVisible (t0 && selectedPlaylistId_.isEmpty());
        qCleanMissBtn_.setVisible (t0 && selectedPlaylistId_.isEmpty());
        qClearBtn_.setVisible (t0);
        trackViewport_.setVisible (t0);

        radioSearchBox_.setVisible (t1);
        radioSearchBtn_.setVisible (t1);
        radioCodecOnlyBtn_.setVisible (t1);
        radioCuratedBtn_.setVisible (t1);
        radioTopBtn_.setVisible (t1);
        radioFavBtn_.setVisible (t1);
        for (auto& b : radioBufBtns_)
            b.setVisible (t1);
        for (auto& tb : radioTagBtns_)
            tb->setVisible (t1);
        radioRetryBtn_.setVisible (t1 && isRadioNoticeBannerVisible());
        radioViewport_.setVisible (t1);
    }

    void applyThemeStyling()
    {
        owner_.setBackgroundColour (PinkXP::face);

        styleThemedEditor (inlineNameEditor_, "Playlist name...");
        styleThemedEditor (trackFilterBox_,   "Filter tracks in this playlist...");
        styleThemedEditor (radioSearchBox_,   "Search 40,000+ free global radio stations...");

        const auto faceInk = PinkXP::readableInkOn (PinkXP::face);
        statusLabel_.setFont (makeHubFont (11.5f));
        statusLabel_.setColour (juce::Label::textColourId, faceInk.withAlpha (0.88f));
        trackSummaryLabel_.setFont (makeHubFont (11.0f));
        trackSummaryLabel_.setColour (juce::Label::textColourId, faceInk.withAlpha (0.80f));

        for (int i = 0; i < getNumChildComponents(); ++i)
            if (auto* c = getChildComponent (i))
                c->repaint();
        sidebarList_.repaint();
        trackList_.repaint();
        radioList_.repaint();
    }

    // ---- Tab 0 Helpers ----
    void rebuildSidebar()
    {
        std::vector<PlaylistSidebarList::Row> rows;
        rows.push_back ({ {}, y2k::tr ("Live Queue"), engine_.getTrackCount(), true });
        for (const auto& pl : library_.getPlaylists())
            rows.push_back ({ pl.id, pl.name, (int) pl.tracks.size(), false });

        if (selectedPlaylistId_.isNotEmpty() && library_.findPlaylistById (selectedPlaylistId_) == nullptr)
            selectedPlaylistId_.clear();

        const int w = juce::jmax (140, sidebarViewport_.getWidth() - sidebarViewport_.getScrollBarThickness());
        sidebarList_.setRows (std::move (rows), selectedPlaylistId_, w);
        updateTab0ButtonStates();
    }

    void updateTab0ButtonStates()
    {
        const bool hasSaved = selectedPlaylistId_.isNotEmpty();
        plRenameBtn_.setEnabled (hasSaved);
        plDeleteBtn_.setEnabled (hasSaved);
    }

    void rebuildTrackList()
    {
        const auto filter = trackFilterBox_.getText().trim().toLowerCase();
        std::vector<HubTrackList::DisplayRow> rows;
        double totalDur = 0.0;
        int totalCount  = 0;

        if (selectedPlaylistId_.isEmpty())
        {
            const auto& tracks = engine_.getTracks();
            totalCount = (int) tracks.size();
            const int curIdx = engine_.getCurrentIndex();
            const bool playing = (engine_.getPlayState() == PlayState::playing);

            for (int i = 0; i < (int) tracks.size(); ++i)
            {
                const auto& tr = tracks[(size_t) i];
                if (tr.durationSec > 0.0)
                    totalDur += tr.durationSec;
                if (filter.isNotEmpty() && ! tr.displayTitle.toLowerCase().contains (filter))
                    continue;

                HubTrackList::DisplayRow row;
                row.sourceIndex = i;
                row.title       = tr.displayTitle;
                row.isStream    = tr.isStream();
                row.isMissing   = (! tr.isStream() && tr.file != juce::File() && ! tr.file.existsAsFile());
                row.isPlaying   = (i == curIdx && playing);
                row.durationSec = tr.durationSec;
                rows.push_back (std::move (row));
            }
            trackList_.setEmptyHint (
                filter.isNotEmpty()
                    ? y2k::tr ("No tracks match the filter.")
                    : y2k::tr ("Live queue is empty.\nDrop audio files / folders here, click '+ Files', or tune in from Global Radio."));
        }
        else if (const auto* pl = library_.findPlaylistById (selectedPlaylistId_))
        {
            totalCount = (int) pl->tracks.size();
            for (int i = 0; i < (int) pl->tracks.size(); ++i)
            {
                const auto& it = pl->tracks[(size_t) i];
                if (it.durationSec > 0.0)
                    totalDur += it.durationSec;
                const auto title = it.title.isNotEmpty() ? it.title : it.target;
                if (filter.isNotEmpty() && ! title.toLowerCase().contains (filter))
                    continue;

                HubTrackList::DisplayRow row;
                row.sourceIndex = i;
                row.title       = title;
                row.isStream    = it.isStream;
                row.isMissing   = (! it.isStream && ! juce::File (it.target).existsAsFile());
                row.isPlaying   = false;
                row.durationSec = it.durationSec;
                rows.push_back (std::move (row));
            }
            trackList_.setEmptyHint (
                filter.isNotEmpty()
                    ? y2k::tr ("No tracks match the filter.")
                    : y2k::tr ("This saved playlist is empty.\nDrop audio files / folders here or click '+ Files' to populate it."));
        }

        const int w = juce::jmax (260, trackViewport_.getWidth() - trackViewport_.getScrollBarThickness());
        trackList_.setRows (std::move (rows), filter.isEmpty(), w);

        juce::String sum = y2k::trf ("{0} tracks", juce::String (totalCount));
        if (totalDur > 0.0)
            sum += "  |  " + formatMinSec (totalDur);
        trackSummaryLabel_.setText (sum, juce::dontSendNotification);
    }

    void beginInlineNamePrompt (bool isRename, bool seedFromLiveQueue = false)
    {
        inlineRenameActive_  = true;
        inlineRenameIsEdit_  = isRename;
        inlineSeedFromQueue_ = seedFromLiveQueue;

        juce::String defText;
        if (isRename && selectedPlaylistId_.isNotEmpty())
        {
            if (const auto* pl = library_.findPlaylistById (selectedPlaylistId_))
                defText = pl->name;
        }
        else if (seedFromLiveQueue)
        {
            defText = y2k::tr ("My Playlist ") + juce::String ((int) library_.getPlaylists().size() + 1);
        }
        else
        {
            defText = y2k::tr ("Playlist ") + juce::String ((int) library_.getPlaylists().size() + 1);
        }

        inlineNameEditor_.setText (defText, juce::dontSendNotification);
        updateTabChildVisibility();
        resized();
        inlineNameEditor_.grabKeyboardFocus();
        inlineNameEditor_.selectAll();
    }

    void commitInlineNamePrompt()
    {
        const auto name = inlineNameEditor_.getText().trim();
        if (name.isEmpty())
        {
            cancelInlineRename();
            return;
        }

        if (inlineRenameIsEdit_ && selectedPlaylistId_.isNotEmpty())
        {
            library_.renamePlaylist (selectedPlaylistId_, name);
            setStatus (y2k::trf ("Renamed playlist to: {0}", name));
        }
        else
        {
            const auto initial = inlineSeedFromQueue_ ? engine_.getTracks() : std::vector<TrackEntry> {};
            selectedPlaylistId_ = library_.createPlaylist (name, initial);
            setStatus (inlineSeedFromQueue_
                           ? y2k::trf ("Saved queue as playlist: {0}", name)
                           : y2k::trf ("Created playlist: {0}", name));
        }

        cancelInlineRename();
        rebuildSidebar();
        rebuildTrackList();
    }

    void cancelInlineRename()
    {
        inlineRenameActive_  = false;
        inlineRenameIsEdit_  = false;
        inlineSeedFromQueue_ = false;
        updateTabChildVisibility();
        resized();
    }

    void loadSelectedPlaylistToQueue (bool replaceAndPlay, int startIndex)
    {
        const auto* pl = library_.findPlaylistById (selectedPlaylistId_);
        if (pl == nullptr || pl->tracks.empty())
            return;

        std::vector<TrackEntry> entries;
        entries.reserve (pl->tracks.size());
        for (const auto& item : pl->tracks)
            entries.push_back (item.toTrackEntry());

        if (replaceAndPlay)
        {
            engine_.replacePlaylist (entries);
            const int idx = juce::jlimit (0, juce::jmax (0, engine_.getTrackCount() - 1), startIndex);
            engine_.selectAndPlay (idx);
            setStatus (y2k::trf ("Loaded & playing: {0}", pl->name));
        }
        else
        {
            const int added = engine_.addTracks (entries);
            setStatus (y2k::trf ("Appended {0} track(s) to Live Queue.", juce::String (added)));
        }
        notifyQueueChanged();
    }

    void launchAddAudioFilesDialog()
    {
        owner_.setAlwaysOnTop (false);
        fileChooser_ = std::make_unique<juce::FileChooser> (
            y2k::tr ("Add Audio Files or Playlists"),
            juce::File::getSpecialLocation (juce::File::userMusicDirectory),
            WinampAudioEngine::getAudioWildcardPattern() + ";*.m3u;*.m3u8;*.pls");

        juce::Component::SafePointer<HubContent> safe (this);
        fileChooser_->launchAsync (juce::FileBrowserComponent::openMode
                                       | juce::FileBrowserComponent::canSelectFiles
                                       | juce::FileBrowserComponent::canSelectMultipleItems,
                                   [safe] (const juce::FileChooser& fc)
                                   {
                                       auto* self = safe.getComponent();
                                       if (self == nullptr) return;
                                       self->owner_.setAlwaysOnTop (false);
                                       self->owner_.setAlwaysOnTop (true);
                                       const auto files = fc.getResults();
                                       if (files.isEmpty()) return;

                                       if (self->selectedPlaylistId_.isEmpty())
                                       {
                                           const int added = self->engine_.addFiles (files);
                                           if (added > 0)
                                           {
                                               self->notifyQueueChanged();
                                               self->setStatus (y2k::trf ("Added {0} track(s) to Live Queue.", juce::String (added)));
                                           }
                                       }
                                       else
                                       {
                                           const auto entries = self->engine_.scanFilesAndPlaylistsToEntries (files);
                                           if (! entries.empty())
                                           {
                                               self->library_.appendTracksToPlaylist (self->selectedPlaylistId_, entries);
                                               self->rebuildSidebar();
                                               self->rebuildTrackList();
                                               self->setStatus (y2k::trf ("Added {0} track(s) to saved playlist.", juce::String ((int) entries.size())));
                                           }
                                       }
                                   });
    }

    void launchAddFolderDialog()
    {
        owner_.setAlwaysOnTop (false);
        fileChooser_ = std::make_unique<juce::FileChooser> (
            y2k::tr ("Add Music Folder"),
            juce::File::getSpecialLocation (juce::File::userMusicDirectory));

        juce::Component::SafePointer<HubContent> safe (this);
        fileChooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                   [safe] (const juce::FileChooser& fc)
                                   {
                                       auto* self = safe.getComponent();
                                       if (self == nullptr) return;
                                       self->owner_.setAlwaysOnTop (false);
                                       self->owner_.setAlwaysOnTop (true);
                                       const auto dir = fc.getResult();
                                       if (! dir.isDirectory()) return;

                                       juce::Array<juce::File> one;
                                       one.add (dir);
                                       if (self->selectedPlaylistId_.isEmpty())
                                       {
                                           const int added = self->engine_.addFiles (one);
                                           if (added > 0)
                                           {
                                               self->notifyQueueChanged();
                                               self->setStatus (y2k::trf ("Added {0} track(s) from folder.", juce::String (added)));
                                           }
                                       }
                                       else
                                       {
                                           const auto entries = self->engine_.scanFilesAndPlaylistsToEntries (one);
                                           if (! entries.empty())
                                           {
                                               self->library_.appendTracksToPlaylist (self->selectedPlaylistId_, entries);
                                               self->rebuildSidebar();
                                               self->rebuildTrackList();
                                               self->setStatus (y2k::trf ("Added {0} track(s) from folder.", juce::String ((int) entries.size())));
                                           }
                                       }
                                   });
    }

    void launchImportPlaylistDialog()
    {
        owner_.setAlwaysOnTop (false);
        fileChooser_ = std::make_unique<juce::FileChooser> (
            y2k::tr ("Import Playlist (.m3u / .m3u8 / .pls)"),
            juce::File::getSpecialLocation (juce::File::userMusicDirectory),
            "*.m3u;*.m3u8;*.pls");

        juce::Component::SafePointer<HubContent> safe (this);
        fileChooser_->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                   [safe] (const juce::FileChooser& fc)
                                   {
                                       auto* self = safe.getComponent();
                                       if (self == nullptr) return;
                                       self->owner_.setAlwaysOnTop (false);
                                       self->owner_.setAlwaysOnTop (true);
                                       const auto f = fc.getResult();
                                       if (! f.existsAsFile()) return;

                                       juce::Array<juce::File> arr;
                                       arr.add (f);
                                       const auto entries = self->engine_.scanFilesAndPlaylistsToEntries (arr);
                                       if (entries.empty())
                                       {
                                           self->setStatus (y2k::tr ("No playable tracks found in playlist file."));
                                           return;
                                       }

                                       const auto name = f.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
                                       self->selectedPlaylistId_ = self->library_.createPlaylist (name, entries);
                                       self->rebuildSidebar();
                                       self->rebuildTrackList();
                                       self->setStatus (y2k::trf ("Imported playlist '{0}' ({1} tracks).",
                                                                  name, juce::String ((int) entries.size())));
                                   });
    }

    void launchExportPlaylistDialog()
    {
        std::vector<TrackEntry> tracks;
        juce::String defaultName = "Y2Kmeter_Playlist.m3u";
        if (selectedPlaylistId_.isEmpty())
        {
            tracks = engine_.getTracks();
        }
        else if (const auto* pl = library_.findPlaylistById (selectedPlaylistId_))
        {
            defaultName = pl->name + ".m3u";
            for (const auto& it : pl->tracks)
                tracks.push_back (it.toTrackEntry());
        }

        if (tracks.empty())
        {
            setStatus (y2k::tr ("Nothing to export - playlist is empty."));
            return;
        }

        owner_.setAlwaysOnTop (false);
        fileChooser_ = std::make_unique<juce::FileChooser> (
            y2k::tr ("Export Playlist (.m3u)"),
            juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile (defaultName),
            "*.m3u");

        juce::Component::SafePointer<HubContent> safe (this);
        fileChooser_->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                   [safe, tracks = std::move (tracks)] (const juce::FileChooser& fc)
                                   {
                                       auto* self = safe.getComponent();
                                       if (self == nullptr) return;
                                       self->owner_.setAlwaysOnTop (false);
                                       self->owner_.setAlwaysOnTop (true);
                                       auto dest = fc.getResult();
                                       if (dest == juce::File()) return;
                                       if (! dest.hasFileExtension (".m3u"))
                                           dest = dest.withFileExtension (".m3u");
                                       if (dest.replaceWithText (formatM3uPlaylistText (tracks)))
                                           self->setStatus (y2k::trf ("Exported playlist to: {0}", dest.getFileName()));
                                   });
    }

    // ---- Tab 1 Radio Helpers ----
    void updateRadioViewButtons()
    {
        radioCuratedBtn_.setToggleState (radioViewMode_ == RadioViewMode::curated,   juce::dontSendNotification);
        radioTopBtn_.setToggleState     (radioViewMode_ == RadioViewMode::topVoted,  juce::dontSendNotification);
        radioFavBtn_.setToggleState     (radioViewMode_ == RadioViewMode::favorites, juce::dontSendNotification);
    }

    void showCuratedRadio()
    {
        radioViewMode_ = RadioViewMode::curated;
        radioCatalogOffline_ = false;
        radioCatalogError_.clear();
        updateRadioViewButtons();
        resized();
        const int w = juce::jmax (300, radioViewport_.getWidth() - radioViewport_.getScrollBarThickness());
        radioList_.setStations (getCuratedFallbackRadioStations(), w);
        setStatus (y2k::trf ("Showing {0} curated MP3 radio stations.", juce::String ((int) getCuratedFallbackRadioStations().size())));
    }

    void showFavoriteRadio()
    {
        radioViewMode_ = RadioViewMode::favorites;
        radioCatalogOffline_ = false;
        radioCatalogError_.clear();
        updateRadioViewButtons();
        resized();
        const auto& favs = library_.getFavoriteStations();
        radioList_.setEmptyMessage (y2k::tr ("No favorite radio stations yet.\nClick '+' on any station to bookmark it here."));
        const int w = juce::jmax (300, radioViewport_.getWidth() - radioViewport_.getScrollBarThickness());
        radioList_.setStations (favs, w);
        setStatus (y2k::trf ("Favorites: {0} radio station(s).", juce::String ((int) favs.size())));
    }

    void triggerRadioTopVoted()
    {
        radioViewMode_ = RadioViewMode::topVoted;
        radioActiveQuery_.clear();
        radioActiveTag_.clear();
        radioCatalogOffline_ = false;
        radioCatalogError_.clear();
        updateRadioViewButtons();
        resized();
        setStatus (y2k::tr ("Fetching top-voted global radio stations..."));

        juce::Component::SafePointer<HubContent> safe (this);
        client_.searchRadioStationsAsync ({}, {}, radioPlayableOnly_, true,
                                          [safe] (bool, bool fromFallback, std::vector<RadioStationInfo> stations, juce::String msg)
                                          {
                                              auto* self = safe.getComponent();
                                              if (self == nullptr) return;
                                              self->radioCatalogOffline_ = fromFallback;
                                              self->radioCatalogError_   = fromFallback ? msg : juce::String();
                                              self->radioList_.setEmptyMessage (y2k::tr ("No matching radio stations found."));
                                              self->resized();
                                              const int w = juce::jmax (300, self->radioViewport_.getWidth() - self->radioViewport_.getScrollBarThickness());
                                              const int count = (int) stations.size();
                                              self->radioList_.setStations (std::move (stations), w);
                                              if (fromFallback)
                                                  self->setStatus (y2k::trf ("Radio directory offline ({0}) - showing built-in curated MP3 stations",
                                                                             y2k::tr (msg)));
                                              else
                                                  self->setStatus (y2k::trf ("Found {0} station(s)", juce::String (count)));
                                              self->repaint();
                                          });
    }

    void triggerRadioSearch (const juce::String& query, const juce::String& tag)
    {
        if (query.trim().isEmpty() && tag.trim().isEmpty())
        {
            showCuratedRadio();
            return;
        }
        radioViewMode_    = RadioViewMode::search;
        radioActiveQuery_ = query.trim();
        radioActiveTag_   = tag.trim();
        radioCatalogOffline_ = false;
        radioCatalogError_.clear();
        updateRadioViewButtons();
        resized();
        setStatus (y2k::trf ("Searching global radio: {0}...", radioActiveQuery_.isNotEmpty() ? radioActiveQuery_ : radioActiveTag_));

        juce::Component::SafePointer<HubContent> safe (this);
        client_.searchRadioStationsAsync (radioActiveQuery_, radioActiveTag_, radioPlayableOnly_, false,
                                          [safe] (bool, bool fromFallback, std::vector<RadioStationInfo> stations, juce::String msg)
                                          {
                                              auto* self = safe.getComponent();
                                              if (self == nullptr) return;
                                              self->radioCatalogOffline_ = fromFallback;
                                              self->radioCatalogError_   = fromFallback ? msg : juce::String();
                                              self->radioList_.setEmptyMessage (y2k::tr ("No matching radio stations found."));
                                              self->resized();
                                              const int w = juce::jmax (300, self->radioViewport_.getWidth() - self->radioViewport_.getScrollBarThickness());
                                              const int count = (int) stations.size();
                                              self->radioList_.setStations (std::move (stations), w);
                                              if (fromFallback)
                                                  self->setStatus (y2k::trf ("Radio directory offline ({0}) - showing built-in curated MP3 stations",
                                                                             y2k::tr (msg)));
                                              else
                                                  self->setStatus (y2k::trf ("Found {0} station(s)", juce::String (count)));
                                              self->repaint();
                                          });
    }

    void refreshCurrentRadioView (bool refetchNetwork = true)
    {
        if (radioViewMode_ == RadioViewMode::curated)        showCuratedRadio();
        else if (radioViewMode_ == RadioViewMode::favorites) showFavoriteRadio();
        else if (refetchNetwork && radioViewMode_ == RadioViewMode::topVoted) triggerRadioTopVoted();
        else if (refetchNetwork && radioViewMode_ == RadioViewMode::search)   triggerRadioSearch (radioActiveQuery_, radioActiveTag_);
    }

    // ---- TextEditor::Listener ----
    void textEditorTextChanged (juce::TextEditor& ed) override
    {
        if (&ed == &trackFilterBox_)
            rebuildTrackList();
    }

    void textEditorReturnKeyPressed (juce::TextEditor& ed) override
    {
        if (&ed == &inlineNameEditor_)    commitInlineNamePrompt();
        else if (&ed == &radioSearchBox_) triggerRadioSearch (radioSearchBox_.getText(), {});
    }

    void textEditorEscapeKeyPressed (juce::TextEditor& ed) override
    {
        if (&ed == &inlineNameEditor_)
            cancelInlineRename();
        else
            owner_.closeButtonPressed();
    }

    void timerCallback() override
    {
        const bool noticeNow = isRadioNoticeBannerVisible();
        if (noticeNow != lastRadioErrorVisible_)
            resized();

        // Continuously refresh live radio download speed (KB/s) & buffer cache bar
        if (engine_.isCurrentTrackStream() || activeTab_ == 1 || engine_.getPlayState() == PlayState::playing)
            repaint();
    }

    // ---- Members ----
    WinampPlaylistHubWindow& owner_;
    WinampAudioEngine&       engine_;
    WinampPlaylistLibrary&   library_;
    WinampMediaSourceClient& client_;
    Callbacks                callbacks_;
    HubEditorLookAndFeel     editorLnf_;

    juce::Rectangle<int> titleBarRect_;
    int                  tabBarBottomY_ = 0;
    int                  footerTopY_    = 0;
    juce::Rectangle<int> nowPlayingChipRect_;
    bool                 draggingTitle_ = false;
    juce::Point<int>     dragStartScreen_;
    juce::Point<int>     dragStartWinPos_;
    bool                 fileDragOver_  = false;

    juce::TextButton closeBtn_;
    juce::TextButton tabPlaylistsBtn_;
    juce::TextButton tabRadioBtn_;
    int              activeTab_ = 0;

    // Tab 0: Playlists
    juce::Rectangle<int> sidebarHeaderRect_;
    juce::Viewport       sidebarViewport_;
    PlaylistSidebarList  sidebarList_;
    juce::String         selectedPlaylistId_;
    juce::TextButton     plNewBtn_, plRenameBtn_, plDupBtn_, plImportBtn_, plExportBtn_, plDeleteBtn_;

    bool                 inlineRenameActive_  = false;
    bool                 inlineRenameIsEdit_  = false;
    bool                 inlineSeedFromQueue_ = false;
    juce::TextEditor     inlineNameEditor_;
    juce::TextButton     inlineNameOkBtn_, inlineNameCancelBtn_;

    juce::TextEditor     trackFilterBox_;
    juce::TextButton     trackClearFilterBtn_;
    juce::Label          trackSummaryLabel_;
    juce::TextButton     qAddFilesBtn_, qAddFolderBtn_, qSaveQueueBtn_, qPlayListBtn_, qAppendListBtn_;
    juce::TextButton     qSortNameBtn_, qSortDurBtn_, qDedupBtn_, qCleanMissBtn_, qClearBtn_;
    juce::Viewport       trackViewport_;
    HubTrackList         trackList_;

    // Tab 1: Global Radio + Live Speed & Cache Telemetry
    juce::TextEditor                radioSearchBox_;
    juce::TextButton                radioSearchBtn_, radioCodecOnlyBtn_;
    juce::TextButton                radioCuratedBtn_, radioTopBtn_, radioFavBtn_;
    juce::Rectangle<int>            radioTelemetryRect_;
    juce::Rectangle<int>            radioBufLabelRect_;
    juce::Rectangle<int>            radioNoticeBannerRect_;
    juce::TextButton                radioRetryBtn_;
    std::array<juce::TextButton, 4> radioBufBtns_;
    std::vector<std::unique_ptr<juce::TextButton>> radioTagBtns_;
    juce::Viewport                  radioViewport_;
    RadioStationList                radioList_;
    RadioViewMode                   radioViewMode_         = RadioViewMode::curated;
    bool                            radioPlayableOnly_     = true;
    bool                            radioCatalogOffline_   = false;
    bool                            lastRadioErrorVisible_ = false;
    juce::String                    radioCatalogError_;
    juce::String                    radioActiveQuery_, radioActiveTag_;
    bool                            hasTestRadioMeta_  = false;
    RadioStreamMetadata             testRadioMeta_;

    // Footer
    juce::Label        statusLabel_;
    juce::TextButton   miniPrevBtn_, miniPlayBtn_, miniStopBtn_, miniNextBtn_;
    ThemedResizeCorner resizeCorner_;

    int themeToken_ = -1;
    int langToken_  = -1;

    std::unique_ptr<juce::FileChooser> fileChooser_;
};

// ============================================================================
// WinampPlaylistHubWindow
// ============================================================================
WinampPlaylistHubWindow::WinampPlaylistHubWindow (WinampAudioEngine& engine,
                                                  WinampPlaylistLibrary& library,
                                                  WinampMediaSourceClient& client,
                                                  juce::Rectangle<int> anchorScreenBounds,
                                                  int initialTabIndex,
                                                  Callbacks callbacks)
    : juce::DocumentWindow (y2k::tr ("Winamp Playlists & Global Radio"),
                            PinkXP::face,
                            0,
                            false /*addToDesktop*/),
      client_ (client),
      callbacks_ (callbacks)
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (true, false);
    setResizeLimits (680, 460, 1440, 960);
    setDropShadowEnabled (false);
    setOpaque (true);
    setAlwaysOnTop (true);

    auto* content = new HubContent (*this, engine, library, client_, initialTabIndex, callbacks);
    setContentOwned (content, false);

    const int w = 820;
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
    // Force Software/GDI rendering on secondary Windows peer to prevent JUCE 8 D2D/OpenGL close deadlocks
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif
    setVisible (true);
    toFront (true);
}

WinampPlaylistHubWindow::~WinampPlaylistHubWindow()
{
    client_.cancelPendingJobs();
    clearContentComponent();
    removeFromDesktop();
}

void WinampPlaylistHubWindow::closeButtonPressed()
{
    if (closing_)
        return;
    closing_ = true;

    client_.cancelPendingJobs();
    setVisible (false);
    auto cb = std::move (callbacks_.onWindowClosed);
    if (cb)
        cb();
}

void WinampPlaylistHubWindow::selectTab (int tabIndex)
{
    if (auto* c = dynamic_cast<HubContent*> (getContentComponent()))
        c->selectTab (tabIndex);
}

void WinampPlaylistHubWindow::refreshLiveQueueView()
{
    if (auto* c = dynamic_cast<HubContent*> (getContentComponent()))
        c->refreshLiveQueueView();
}

void WinampPlaylistHubWindow::setRadioTelemetryOverrideForTest (const RadioStreamMetadata& meta)
{
    if (auto* c = dynamic_cast<HubContent*> (getContentComponent()))
        c->setRadioTelemetryOverrideForTest (meta);
}

void WinampPlaylistHubWindow::simulateRadioCatalogOfflineForTest (bool offline, const juce::String& errReason)
{
    if (auto* c = dynamic_cast<HubContent*> (getContentComponent()))
        c->simulateRadioCatalogOfflineForTest (offline, errReason);
}

} // namespace y2k::winamp
