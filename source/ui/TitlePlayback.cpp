#include "source/ui/TitlePlayback.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/WindowTools.h"
#include "source/i18n/Localisation.h"
#include <algorithm>

namespace
{
    using Track = y2k::media::SystemMediaSnapshot;
    using Rect = juce::Rectangle<int>;
    using Colour = juce::Colour;
    using Skin = PinkXP::SkinId;
    using PinkXP::ui;

    bool localPlayer (const Track& t) { return t.sourceAppId == "y2k:winamp"; }

    Rect cassetteBounds (int width, int height)
    {
        const int h = juce::jmin (height - 4, ui (15)), w = juce::jmin (ui (36), h * 3);
        if (width < ui (176) || h < 8 || w < 20) return {};
        return { width-ui (7)-w, (height-h)/2, w, h };
    }

    bool sameTrack (const Track& a, const Track& b)
    {
        return a.active && b.active && a.sessionId == b.sessionId && a.sourceAppId == b.sourceAppId
            && a.title == b.title && a.artist == b.artist && (! localPlayer (a) || a.serial == b.serial);
    }

    Track selectTrack (const Track& shown, const std::vector<Track>& tracks,
                       const std::vector<Track>& previous)
    {
        const Track* best = nullptr;
        const Track* resume = nullptr;
        bool newlyPlaying = false;
        for (const auto& track : tracks)
        {
            if (track.playing && std::none_of (previous.begin(), previous.end(),
                    [&] (const Track& old) { return old.playing && sameTrack (track, old); }))
                newlyPlaying = true;
            if (! track.playing && sameTrack (track, shown)) resume = &track;

            auto score = [&] (const Track& t)
            {
                return (t.playing ? 4 : 0) + (localPlayer (t) ? 2 : 0) + (sameTrack (shown, t) ? 1 : 0);
            };
            if (best == nullptr || score (track) > score (*best)
                || (score (track) == score (*best) && track.snapshotWallSec > best->snapshotWallSec))
                best = &track;
        }
        if (resume != nullptr && ! newlyPlaying) return *resume;
        return best != nullptr ? *best : Track {};
    }

    juce::String oneLine (const juce::String& value)
    {
        return value.replaceCharacters ("\r\n\t", "   ").trim();
    }

    // Preserve the preferred swatch if it is readable. Correct only glyphs,
    // never the user's chosen panel, key or window colours.
    Colour readable (Colour preferred, Colour background)
    {
        auto luminance = [] (Colour c)
        {
            auto linear = [] (float v) { return v <= 0.04045f ? v / 12.92f : std::pow ((v + 0.055f) / 1.055f, 2.4f); };
            return 0.2126f * linear (c.getFloatRed()) + 0.7152f * linear (c.getFloatGreen())
                 + 0.0722f * linear (c.getFloatBlue());
        };
        const auto a = luminance (preferred), b = luminance (background);
        if ((juce::jmax (a, b) + 0.05f) >= 4.5f * (juce::jmin (a, b) + 0.05f)) return preferred;
        return b > 0.179f ? juce::Colours::black : juce::Colours::white;
    }

    void clippedPanel (juce::Graphics& g, Rect bounds, Colour colour, int cut, bool slash)
    {
        const float l = (float) bounds.getX(), r = (float) bounds.getRight();
        const float t = (float) bounds.getY(), b = (float) bounds.getBottom();
        const float c = (float) cut;
        juce::Path p;
        p.startNewSubPath (l + c, t);
        p.lineTo (r - (slash ? 0.0f : c), t);
        p.lineTo (r, t + c);
        p.lineTo (r, b - c);
        p.lineTo (r - c, b);
        p.lineTo (l + (slash ? 0.0f : c), b);
        p.lineTo (l, b - c);
        p.lineTo (l, t + c);
        p.closeSubPath();
        g.setColour (colour);
        g.fillPath (p);
    }

    void drawGlyph (juce::Graphics& g, Rect key, bool controllable, bool playing, bool waiting)
    {
        const int x = key.getCentreX(), y = key.getCentreY();
        const int half = juce::jmin (ui (6), key.getHeight() / 3);
        const int stroke = juce::jmax (2, half / 2);
        if (! controllable)
        {
            g.fillRect (x - 1, y - half, 2, 2 * half - 1);
            g.fillRect (x, y - half, half, stroke);
            g.fillRect (x - half, y + half - stroke, half, stroke + 1);
        }
        else if (waiting)
        {
            for (int i = -1; i <= 1; ++i)
                g.fillRect (x + i * half - stroke / 2, y - stroke / 2, stroke, stroke);
        }
        else if (playing)
        {
            g.fillRect (x - half + 1, y - half, stroke, 2 * half);
            g.fillRect (x + half - stroke - 1, y - half, stroke, 2 * half);
        }
        else
        {
            juce::Path p;
            p.addTriangle ((float) (x - half + 1), (float) (y - half),
                           (float) (x + half), (float) y, (float) (x - half + 1), (float) (y + half));
            g.fillPath (p);
        }
    }
}

TitlePlayback::TitlePlayback() : juce::Button ("")
{
    setWantsKeyboardFocus (false);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    onClick = [this] { if (! cancelClick_) requestChange(); };
}

void TitlePlayback::setListening (bool active)
{
    if (active == (subscription_ != nullptr)) return;
    if (active)
        subscription_ = std::make_unique<y2k::media::SystemMediaService::Subscription>();
    else
    {
        subscription_.reset();
        shown_ = {};
        previous_.clear();
        pendingUntil_ = errorUntil_ = 0.0;
        sendLocal_ = false;
        if (isDown()) cancelClick_ = true;
        updateDescription();
    }
}

void TitlePlayback::refresh (const std::vector<WinampModule*>& players)
{
    if (! subscription_) return;
    const auto now = juce::Time::getMillisecondCounterHiRes();
    // Keep the two buffers but release old snapshots after each arbitration.
    auto& tracks = candidates_;
    tracks.reserve (players.size() + 1);
    WinampModule* localTarget = nullptr;
    for (auto* player : players)
    {
        if (player == nullptr) continue;
        auto candidate = player->titlePlaybackSnapshot();
        if (! candidate.active) continue;
        // No Winamp pointer is retained across ticks, even for a pending click.
        if (sendLocal_ && sameTrack (shown_, candidate) && pendingUntil_ > now)
            localTarget = player;
        tracks.push_back (std::move (candidate));
    }
    sendLocal_ = false;

    auto system = y2k::media::SystemMediaService::getInstance().getSnapshot();
    if (system.active && system.title.trim().isNotEmpty() && ! y2k::media::isSelfY2KMeterApp (system.sourceAppId))
    {
        system.artwork = {};
        if (system.sessionId == 0 || system.sourceAppId.isEmpty())
            system.canControl = system.canSkipNext = system.canSkipPrevious = false;
        tracks.push_back (std::move (system));
    }

    auto next = selectTrack (shown_, tracks, previous_);
    // Re-arbitrate before executing the pending click. A user may have started
    // a new source, replaced a module, or resumed the old track elsewhere.
    if (localTarget != nullptr && sameTrack (shown_, next) && next.playing == shown_.playing)
    {
        if (! localTarget->changeTitlePlayback (shown_, pendingCommand_)) showError();
        else { pendingUntil_ = 0.0; repaint(); } // Previous may rewind the same track.
        next = localTarget->titlePlaybackSnapshot();
        for (auto& candidate : tracks)
            if (sameTrack (candidate, shown_)) candidate = next;
    }
    previous_.swap (tracks);
    tracks.clear();
    const bool changed = shown_.active != next.active || (next.active && ! sameTrack (shown_, next))
                      || shown_.playing != next.playing || shown_.canControl != next.canControl
                      || shown_.canSkipNext != next.canSkipNext || shown_.canSkipPrevious != next.canSkipPrevious
                      || shown_.sourceAppName != next.sourceAppName;
    const bool clearError = errorUntil_ > 0.0 && now >= errorUntil_;
    if (changed)
    {
        if (isDown()) cancelClick_ = true;
        pendingUntil_ = 0.0;
        errorUntil_ = 0.0;
    }
    if (clearError) errorUntil_ = 0.0;
    shown_ = std::move (next);
    if (pendingUntil_ > 0.0 && now >= pendingUntil_)
    {
        if (pendingCommand_ == Command::playPause) showError();
        else { pendingUntil_ = 0.0; repaint(); }
    }
    if (changed || clearError || appearance_ != PinkXP::getAppearanceGeneration()
        || language_ != y2k::i18n::getGeneration())
        updateDescription();
    else if (shown_.active && shown_.playing && PinkXP::getCurrentSkin() == Skin::miniDV && isShowing())
    {
        // Reuse the media poll. Only the tape moves while the title is steady.
        const auto tape = cassetteBounds (getWidth(), getHeight());
        if (!tape.isEmpty() && !WindowTools::prefersReducedMotion()) repaint (tape);
    }
}

void TitlePlayback::updateDescription()
{
    caption_.reset();
    appearance_ = PinkXP::getAppearanceGeneration();
    language_ = y2k::i18n::getGeneration();
    setWantsKeyboardFocus (shown_.active);
    juce::String action, full;
    if (shown_.active)
    {
        action = ! shown_.canControl ? y2k::tr ("Read only")
               : shown_.playing ? y2k::tr ("Pause") : y2k::tr ("Play");
        full = action + "   " + oneLine (shown_.title);
        if (shown_.artist.isNotEmpty()) full += " - " + oneLine (shown_.artist);
        if (shown_.sourceAppName.isNotEmpty()) full += "  [" + oneLine (shown_.sourceAppName) + "]";
    }
    setTitle (full);
    setButtonText (action);
    if (shown_.active && onShowWinamp) full += "\n" + y2k::tr ("Double-click the song for Winamp. Right-click for more.");
    setTooltip (errorUntil_ > 0.0 ? y2k::tr ("No response from player") : full);
    repaint();
}

void TitlePlayback::showError()
{
    pendingUntil_ = 0.0;
    errorUntil_ = juce::Time::getMillisecondCounterHiRes() + 1800.0;
    updateDescription();
}

void TitlePlayback::showInWinamp()
{
    if (! shown_.active || ! onShowWinamp) return;
    const auto expected = shown_;
    if ((! localPlayer (expected) && ! sameTrack (expected, y2k::media::SystemMediaService::getInstance().getSnapshot()))
        || ! onShowWinamp (expected))
        showError();
}

void TitlePlayback::showTrackMenu()
{
    if (! shown_.active) return;
    const auto expected = shown_;
    using DeviceIcon = PinkXP::Millennium::Glyph;
    using PinkXP::Millennium::menuGlyph;
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getLookAndFeel());
    menu.addItem (1, y2k::tr (localPlayer (expected) ? "Show in Winamp" : "Follow in Winamp"), (bool) onShowWinamp, false,
                  menuGlyph (DeviceIcon::note));
    menu.addSeparator();
    const bool ready = pendingUntil_ <= 0;
    menu.addItem (2, y2k::tr ("Previous track"), ready && expected.canSkipPrevious, false,
                  menuGlyph (DeviceIcon::previous));
    menu.addItem (3, y2k::tr (expected.playing ? "Pause" : "Play"), ready && expected.canControl, false,
                  menuGlyph (expected.playing ? DeviceIcon::pause : DeviceIcon::play));
    menu.addItem (4, y2k::tr ("Next track"), ready && expected.canSkipNext, false,
                  menuGlyph (DeviceIcon::next));
    menu.addSeparator();
    menu.addItem (5, y2k::tr ("Copy track info"), true, false,
                  menuGlyph (DeviceIcon::backdrop));
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                            .withDeletionCheck (*this),
        [safe = juce::Component::SafePointer<TitlePlayback> (this), expected] (int choice)
        {
            if (! safe || choice == 0 || ! sameTrack (safe->shown_, expected)) return;
            if (choice == 5)
            {
                auto text = oneLine (expected.title);
                if (expected.artist.isNotEmpty()) text = oneLine (expected.artist) + " - " + text;
                juce::SystemClipboard::copyTextToClipboard (text);
            }
            else if (choice == 1) safe->showInWinamp();
            else if (expected.playing == safe->shown_.playing)
                safe->requestChange (choice == 2 ? Command::prevTrack : choice == 4 ? Command::nextTrack : Command::playPause);
        });
}

void TitlePlayback::requestChange (Command command)
{
    if (! shown_.active || ! shown_.permits (command) || pendingUntil_ > 0.0) return;
    pendingCommand_ = command;
    pendingUntil_ = juce::Time::getMillisecondCounterHiRes() + (command == Command::playPause ? 2000.0 : 450.0);
    errorUntil_ = 0.0;
    sendLocal_ = localPlayer (shown_);
    if (! sendLocal_ && ! y2k::media::SystemMediaService::getInstance().commandFor (shown_, command))
        showError();
    else
        updateDescription();
}

Rect TitlePlayback::keyBounds() const
{
    const auto skin = PinkXP::getCurrentSkin();
    const int w = skin == Skin::chrome || (skin == Skin::pinkXP && PinkXP::getSkinVariant (skin) == 1) ? 40 : 32;
    return getLocalBounds().withWidth (juce::jmin (getWidth(), ui (getWidth() < ui (110) ? 26 : w)));
}

bool TitlePlayback::hitTest (int x, int y)
{
    return shown_.canControl && keyBounds().contains (x, y);
}

void TitlePlayback::mouseDown (const juce::MouseEvent& e)
{
    cancelClick_ = ! e.mods.isLeftButtonDown() || e.mods.isPopupMenu() || pendingUntil_ > 0.0;
    if (e.mods.isPopupMenu()) { showTrackMenu(); return; }
    juce::Button::mouseDown (e);
}

void TitlePlayback::mouseUp (const juce::MouseEvent& e)
{
    cancelClick_ = cancelClick_ || e.mouseWasDraggedSinceMouseDown() || ! hitTest (e.x, e.y);
    juce::Button::mouseUp (e);
    cancelClick_ = false;
}

bool TitlePlayback::keyPressed (const juce::KeyPress& key)
{
    if (hasKeyboardFocus (false) && key.getModifiers().isShiftDown() && key.isKeyCode (juce::KeyPress::F10Key))
    {
        showTrackMenu();
        return true;
    }
    if (! hasKeyboardFocus (false) || ! shown_.active || key.getModifiers().isAnyModifierKeyDown())
        return false;
    if (! key.isKeyCode (juce::KeyPress::spaceKey) && ! key.isKeyCode (juce::KeyPress::returnKey)) return false;
    if (shown_.canControl) requestChange();
    else showTrackMenu();
    return true;
}

void TitlePlayback::paintButton (juce::Graphics& g, bool hovered, bool pressed)
{
    if (! shown_.active || getWidth() < 16 || getHeight() < 12) return;
    const auto skin = PinkXP::getCurrentSkin();
    const bool variant = PinkXP::getSkinVariant (skin) == 1;
    const bool wide = getWidth() >= ui (176);
    const auto box = getLocalBounds();
    const auto key = keyBounds();
    const int h = getHeight(), w = getWidth(), mid = h / 2;
    const auto panel = PinkXP::content, primary = PinkXP::sel;
    // The default Black Pink palette is monochrome. Use the same mint partner
    // as the dual-accent meters; user-edited accent slots always take priority.
    const auto accent = PinkXP::getCurrentThemeId() == PinkXP::ThemeId::blackPink
                      ? y2k::palette::synthDualSecondaryOn (panel) : PinkXP::accent2;
    auto screen = panel, cap = accent, edge = PinkXP::skinHairlineOn (panel, 0.52f);
    int start = key.getRight() + ui (5), end = w - ui (7);
    auto fill = [&] (Rect rect, Colour c) { g.setColour (c); g.fillRect (rect); };
    auto frame = [&] (Rect rect, Colour c, int stroke) { g.setColour (c); g.drawRect (rect, stroke); };
    auto stripes = [&] (int x, int n, Colour c)
    {
        g.setColour (c);
        for (int i = 0; i < n; ++i)
            g.drawLine ((float) (x + i * 5), (float) (h - 5), (float) (x + 7 + i * 5), 5.0f, 2.5f);
    };
    auto glyph = key.reduced (2);

    switch (skin)
    {
        case Skin::blueberryMD:
        case Skin::midnightVCD:
        case Skin::dolphinDeck:
        case Skin::purikura:
        case Skin::basementRave:
        case Skin::flipPhone:
        case Skin::airPop:
        case Skin::miniDV:
        case Skin::redline:
        {
            using namespace PinkXP::Millennium;
            drawKey (g, box, screen, Relief::recessed);
            const bool second = skin == Skin::midnightVCD || skin == Skin::purikura || skin == Skin::airPop;
            cap = readable (second ? accent : primary, screen);
            drawKey (g, glyph, cap, pressed ? Relief::pressed : Relief::raised);
            const auto tape = cassetteBounds (w, h);
            if (skin == Skin::miniDV && !tape.isEmpty())
            {
                drawCassette (g, tape, shown_.playing);
                end = tape.getX() - ui (5);
            }
            else if (wide)
            {
                const int side = juce::jmin (h - 6, ui (14));
                const auto indicator = skin == Skin::airPop ? primary : accent;
                drawMark (g, { end - side, (h - side) / 2, side, side }, readable (indicator, screen), shown_.playing);
                end -= side + ui (5);
            }
            break;
        }
        case Skin::pinkXP:
            if (! variant)
            {
                cap = PinkXP::btnFace;
                PinkXP::drawSunken (g, box, screen);
                if (pressed) PinkXP::drawPressed (g, key.reduced (2), cap);
                else PinkXP::drawRaised (g, key.reduced (2), cap);
                if (wide)
                {
                    fill ({ w - 10, 6, 2, h - 12 }, edge);
                    end -= ui (9);
                }
            }
            else
            {
                if (PinkXP::usesDesktopPair()) screen = primary.darker (0.37f);
                fill (box, screen);
                fill (key.reduced (2), cap);
                for (int y = 2; y < h - 2; ++y)
                {
                    const int cut = y * ui (8) / h;
                    fill ({ key.getRight() - cut - 2, y, cut, 1 }, screen);
                }
                frame (box, PinkXP::hl, 2);
                glyph = glyph.translated (-2, 0);
            }
            break;

        case Skin::chrome:
            if (! variant)
            {
                cap = panel.getPerceivedBrightness() > 0.5f ? primary : accent;
                fill (box, screen);
                frame (box, edge, 2);
                fill ({ 2, h - 3, w - 4, 1 }, PinkXP::hl);
                fill (glyph, cap);
                for (int i = 0; i < 5; ++i)
                    fill ({ key.getRight() - 7 + i, i + 2, 5 - i, 1 }, screen);
                if (wide)
                {
                    for (int offset : { -3, 1 })
                    {
                        fill ({ start, mid + offset, 11, 2 }, edge);
                        fill ({ end - 12, mid + offset, 11, 2 }, edge);
                    }
                    start += ui (17); end -= ui (17);
                }
            }
            else
            {
                clippedPanel (g, box, screen, ui (5), false);
                clippedPanel (g, key.reduced (3), cap, ui (5), false);
                if (wide)
                {
                    fill ({ start, 5, 3, h - 10 }, edge);
                    fill ({ start, 5, 3, 4 }, cap);
                    fill ({ end - 11, mid - 5, 10, 10 }, edge);
                    fill ({ end - 9, mid - 3, 6, 6 }, shown_.playing ? cap : screen);
                    start += ui (10); end -= ui (17);
                }
            }
            break;

        case Skin::modern:
            screen = PinkXP::usesPaperPair() ? PinkXP::desktop : primary;
            edge = PinkXP::skinHairlineOn (screen, 0.4f);
            fill (box, screen);
            fill ({ 0, 1, 2, h - 2 }, edge);
            glyph = key.reduced (4, 2).translated (2, 0);
            fill (glyph, cap);
            break;

        case Skin::glass:
            cap = screen;
            {
                const float radius = (float) PinkXP::Liquid::shellRadius (box);
                g.setColour (screen);
                g.fillRoundedRectangle (box.toFloat(), radius);
                g.setColour (primary.withAlpha (0.70f));
                g.drawRoundedRectangle (box.toFloat().reduced (0.5f), radius, 1.0f);
                g.setColour (accent.withAlpha (0.85f));
                g.drawHorizontalLine (1, radius, w * 0.33f);
            }
            fill ({ key.getRight(), 2, 2, h - 4 }, edge);
            if (wide)
            {
                fill ({ w - 12, 6, 2, h - 12 }, primary);
                end -= ui (11);
            }
            break;

        case Skin::neon:
            clippedPanel (g, box, screen, ui (9), true);
            clippedPanel (g, glyph, cap, ui (7), true);
            fill ({ 2, h - 2, w - 12, 2 }, accent);
            if (wide)
            {
                stripes (start, 1, accent);
                stripes (start + 6, 2, primary);
                start += ui (24);
                end -= ui (7);
            }
            break;

        case Skin::crt:
            cap = screen;
            fill (box, screen);
            for (int y = 1; y < h; y += 3)
                fill ({ 0, y, w, 1 }, accent.withAlpha (0.08f));
            for (int x : { 4, key.getRight() - 6 })
            {
                fill ({ x, 4, 2, h - 8 }, readable (primary, screen));
                for (int y : { 4, h - 6 })
                    fill ({ x == 4 ? x : x - 3, y, 5, 2 }, readable (primary, screen));
            }
            if (wide)
            {
                for (int y = h - 7; y >= (shown_.playing ? 6 : h - 7); y -= 3)
                    fill ({ end - 8, y, 8, 2 }, readable (primary, screen));
                end -= ui (17);
            }
            break;

        default:
            fill (box, screen);
            frame (box, PinkXP::dark, 2);
            fill (glyph, cap);
            if (wide)
            {
                for (int i = 0; i < 3; ++i)
                {
                    const int height = ! shown_.playing ? 2 : (i == 1 ? 12 : (i == 2 ? 8 : 5));
                    fill ({ start + i * 5, mid + 6 - height, 3, height }, readable (cap, screen));
                }
                start += ui (20);
            }
            break;
    }

    const auto symbol = readable (skin == Skin::crt ? primary : (cap == screen ? accent : PinkXP::ink), cap);
    if ((hovered && shown_.canControl) || hasKeyboardFocus (false))
    {
        if (PinkXP::Millennium::enabled())
        {
            const int n = juce::jmax (2, glyph.getWidth() / 4);
            g.setColour (symbol);
            g.fillRect (glyph.getCentreX() - n, glyph.getBottom()-3, n*2, hasKeyboardFocus (false) ? 2 : 1);
        }
        else if (skin == Skin::glass)
        {
            g.setColour (symbol);
            g.drawRoundedRectangle (glyph.toFloat().reduced (1.f), 0.45f * glyph.getHeight(), 1.f);
        }
        else frame (glyph.reduced (1), symbol, hasKeyboardFocus (false) ? 2 : 1);
    }
    g.setColour (symbol);
    if (PinkXP::Millennium::enabled())
    {
        using Icon = PinkXP::Millennium::Glyph;
        const auto which = !shown_.canControl ? Icon::note : pendingUntil_ > 0.0 ? Icon::more
                         : shown_.playing ? Icon::pause : Icon::play;
        const int s = juce::jmin (ui (12), glyph.getHeight() - 5);
        const int shift = pressed ? 1 : 0;
        PinkXP::Millennium::drawGlyph (g, glyph.withSizeKeepingCentre (s,s).translated (shift,shift),
                                       which, symbol, readable (accent, cap));
    }
    else drawGlyph (g, pressed ? glyph.translated (1, 1) : glyph, shown_.canControl, shown_.playing, pendingUntil_ > 0.0);

    // A resize, hover or transport repaint normally changes only the space
    // available. Keep glyph selection and measurement out of those frames.
    const auto fonts = PinkXP::getFontGeneration();
    const auto language = y2k::i18n::getGeneration();
    if (! caption_ || caption_->height != h || caption_->fonts != fonts
        || caption_->language != language || caption_->scale != PinkXP::uiScale())
    {
        const auto title = errorUntil_ > 0.0 ? y2k::tr ("No response from player") : oneLine (shown_.title);
        const auto source = ! shown_.canControl ? y2k::tr ("Read only") : oneLine (shown_.sourceAppName);
        const auto font = PinkXP::fitFontToHeight (PinkXP::captionFont (title, skin == Skin::chrome ? 14.0f : 12.5f), (float) h - 4.0f);
        const auto sourceFont = PinkXP::fitFontToHeight (PinkXP::captionFont (source, 10.0f), (float) h - 5.0f);
        const auto titleWidth = PinkXP::SymbolGlyphs::getTextWidth (title, font);
        const int sourceWidth = juce::roundToInt (std::ceil (PinkXP::SymbolGlyphs::getTextWidth (source, sourceFont))) + 2;
        caption_ = Caption { title, source, font, sourceFont, titleWidth, sourceWidth, h,
                             fonts, language, PinkXP::uiScale() };
    }
    const auto& text = *caption_;
    if (! wide) { start = key.getRight() + 2; end = w - 3; }
    const bool canFit = end - start - text.sourceWidth - ui (18) >= text.titleWidth;
    if (text.source.isNotEmpty() && errorUntil_ == 0.0 &&
        ((wide && canFit) || (! shown_.canControl && end - start >= text.sourceWidth + ui (60))))
    {
        const int x = end - text.sourceWidth;
        if (skin == Skin::modern || (skin == Skin::pinkXP && ! variant))
            fill ({ x - ui (8), 6, 2, juce::jmax (1, h - 12) }, edge);
        if (skin == Skin::glass && x - start > text.titleWidth + ui (42))
            stripes (x - ui (27), 3, readable (PinkXP::ink, screen).withAlpha (0.14f));
        const auto sourceColour = skin == Skin::crt ? primary
                                : skin == Skin::modern || (skin == Skin::pinkXP && ! variant) ? PinkXP::ink
                                : skin == Skin::chrome && ! variant ? cap : accent;
        g.setColour (readable (sourceColour, screen));
        g.setFont (text.sourceFont);
        g.drawText (text.source, x, 0, text.sourceWidth, h, juce::Justification::centredRight, false);
        end = x - ui (16);
    }
    if (end > start)
    {
        g.setColour (readable (skin == Skin::crt ? primary : PinkXP::ink, screen));
        g.setFont (text.font);
        g.drawText (text.title, start, 0, end - start, h, juce::Justification::centredLeft, true);
    }
}
