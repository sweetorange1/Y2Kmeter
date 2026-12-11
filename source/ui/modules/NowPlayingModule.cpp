#include "source/ui/modules/NowPlayingModule.h"

#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/HoverHelp.h"
#include "source/i18n/Localisation.h"

#include <cmath>

namespace
{
    juce::String formatTimeMinSec (double seconds)
    {
        const int total = juce::jmax (0, (int) std::floor (seconds));
        const int mins  = total / 60;
        const int secs  = total % 60;
        return juce::String (mins) + ":" + (secs < 10 ? "0" : "") + juce::String (secs);
    }

    void drawOutlinedText (juce::Graphics& g,
                           const juce::String& text,
                           juce::Rectangle<int> area,
                           const juce::Font& font,
                           juce::Colour fg,
                           juce::Justification just,
                           bool outline)
    {
        g.setFont (font);
        if (outline)
        {
            g.setColour (juce::Colour (0xff0e050a));
            g.drawText (text, area.translated (1, 1), just, true);
            g.drawText (text, area.translated (-1, 0), just, true);
            g.drawText (text, area.translated (0, -1), just, true);
        }
        g.setColour (fg);
        g.drawText (text, area, just, true);
    }

    // 像素块播放/暂停/切歌图标（100% 硬边缘像素块，零系统 Emoji/字体回退差异）
    void drawPixelTransportGlyph (juce::Graphics& g,
                                  juce::Rectangle<int> rc,
                                  int kind, // 1=prev, 2=play, 3=pause, 4=next
                                  juce::Colour fg)
    {
        const int cx = rc.getCentreX();
        const int cy = rc.getCentreY();
        g.setColour (fg);

        if (kind == 1) // |<
        {
            g.fillRect (cx - 4, cy - 4, 2, 9);
            g.fillRect (cx - 1, cy,     1, 1);
            g.fillRect (cx,     cy - 1, 1, 3);
            g.fillRect (cx + 1, cy - 2, 1, 5);
            g.fillRect (cx + 2, cy - 3, 1, 7);
            g.fillRect (cx + 3, cy - 4, 1, 9);
        }
        else if (kind == 2) // play >
        {
            g.fillRect (cx - 3, cy - 4, 1, 9);
            g.fillRect (cx - 2, cy - 3, 1, 7);
            g.fillRect (cx - 1, cy - 2, 1, 5);
            g.fillRect (cx,     cy - 1, 1, 3);
            g.fillRect (cx + 1, cy,     2, 1);
        }
        else if (kind == 3) // pause ||
        {
            g.fillRect (cx - 3, cy - 4, 2, 9);
            g.fillRect (cx + 1, cy - 4, 2, 9);
        }
        else if (kind == 4) // >|
        {
            g.fillRect (cx - 4, cy - 4, 1, 9);
            g.fillRect (cx - 3, cy - 3, 1, 7);
            g.fillRect (cx - 2, cy - 2, 1, 5);
            g.fillRect (cx - 1, cy - 1, 1, 3);
            g.fillRect (cx,     cy,     1, 1);
            g.fillRect (cx + 2, cy - 4, 2, 9);
        }
    }

    // 无封面时的像素音符占位图（硬朗像素块）
    void drawFallbackMusicNotePixelArt (juce::Graphics& g, juce::Rectangle<int> inner)
    {
        g.setColour (PinkXP::content);
        g.fillRect (inner);

        // 微弱棋盘格像素底纹
        g.setColour (PinkXP::pink100.withAlpha (0.45f));
        const int cell = juce::jmax (4, inner.getWidth() / 8);
        for (int y = inner.getY(); y < inner.getBottom(); y += cell)
        {
            for (int x = inner.getX(); x < inner.getRight(); x += cell)
            {
                if (((x / cell + y / cell) & 1) == 0)
                    g.fillRect (x, y, juce::jmin (cell, inner.getRight() - x),
                                juce::jmin (cell, inner.getBottom() - y));
            }
        }

        // 10x10 双八分音符像素阵列
        static const char* const kNote[10] = {
            "....######",
            "...#######",
            "...##...##",
            "...##...##",
            "...##...##",
            "...##..###",
            ".####.####",
            "#####.####",
            ".###...##.",
            ".........."
        };
        const int px = juce::jmax (2, juce::jmin (inner.getWidth(), inner.getHeight()) / 14);
        const int ox = inner.getCentreX() - px * 5;
        const int oy = inner.getCentreY() - px * 5;
        g.setColour (PinkXP::sel);
        for (int r = 0; r < 10; ++r)
            for (int c = 0; c < 10; ++c)
                if (kNote[r][c] == '#')
                    g.fillRect (ox + c * px, oy + r * px, px, px);
    }
} // namespace

NowPlayingModule::NowPlayingModule()
    : ModulePanel (ModuleType::nowPlaying)
{
    setControlPanelEnabled (true);
    setDefaultSize (360, 128);
    setMinSize (220, 56);
    lastTickSec_ = juce::Time::getMillisecondCounterHiRes() * 0.001;
    updateSubscription();
}

NowPlayingModule::~NowPlayingModule()
{
    stopTimer();
    subscription_.reset();
}

void NowPlayingModule::setStyle (Style s)
{
    if (style_ == s)
        return;
    style_ = s;
    repaint();
}

void NowPlayingModule::setPixelFilterEnabled (bool enabled)
{
    if (pixelFilter_ == enabled)
        return;
    pixelFilter_ = enabled;
    cachedCoverGen_ = 0;
    repaint();
}

void NowPlayingModule::visibilityChanged()
{
    ModulePanel::visibilityChanged();
    updateSubscription();
}

void NowPlayingModule::parentHierarchyChanged()
{
    ModulePanel::parentHierarchyChanged();
    updateSubscription();
}

void NowPlayingModule::updateSubscription()
{
    const bool active = isShowing() && isVisuallyActiveInWorkspace();
    if (active)
    {
        if (subscription_ == nullptr)
            subscription_ = std::make_unique<y2k::media::SystemMediaService::Subscription>();
        latestSnap_ = y2k::media::SystemMediaService::getInstance().getSnapshot();
        refreshCachedCoverIfNeeded (latestSnap_);
        if (! isTimerRunning())
            startTimerHz (20);
    }
    else
    {
        stopTimer();
        subscription_.reset();
    }
}

void NowPlayingModule::refreshCachedCoverIfNeeded (const y2k::media::SystemMediaSnapshot& snap)
{
    if (! snap.artwork.isValid())
    {
        cachedDisplayCover_ = {};
        cachedCoverGen_     = snap.artworkGen;
        cachedCoverPixel_   = pixelFilter_;
        return;
    }

    if (cachedDisplayCover_.isValid()
        && cachedCoverGen_ == snap.artworkGen
        && cachedCoverPixel_ == pixelFilter_)
    {
        return;
    }

    cachedCoverGen_   = snap.artworkGen;
    cachedCoverPixel_ = pixelFilter_;
    if (pixelFilter_)
        cachedDisplayCover_ = y2k::media::pixelateAlbumCoverSoftware (snap.artwork, 28, 12);
    else
        cachedDisplayCover_ = snap.artwork;
}

void NowPlayingModule::timerCallback()
{
    if (! isShowing() || ! isVisuallyActiveInWorkspace())
    {
        updateSubscription();
        return;
    }

    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double dt     = juce::jlimit (0.0, 0.25, nowSec - lastTickSec_);
    lastTickSec_        = nowSec;

    const auto nextSnap = y2k::media::SystemMediaService::getInstance().getSnapshot();
    const bool trackChanged = (nextSnap.title != latestSnap_.title || nextSnap.artist != latestSnap_.artist);
    const bool visualDirty  = (nextSnap.serial != latestSnap_.serial)
                           || nextSnap.playing
                           || (nextSnap.active && nextSnap.title.length() > 14);

    latestSnap_ = nextSnap;
    if (trackChanged)
        marqueeScrollPx_ = 0.0f;

    refreshCachedCoverIfNeeded (latestSnap_);

    if (latestSnap_.active)
    {
        marqueeScrollPx_ += (float) (28.0 * dt);
        if (marqueeScrollPx_ > 100000.0f)
            marqueeScrollPx_ = 0.0f;
    }

    if (latestSnap_.active && latestSnap_.playing)
    {
        // 33⅓ RPM 黑胶旋转角速度
        constexpr double kVinylRadPerSec = 2.0 * juce::MathConstants<double>::pi * (33.333 / 60.0);
        vinylAngleRad_ = (float) std::fmod ((double) vinylAngleRad_ + kVinylRadPerSec * dt,
                                            2.0 * juce::MathConstants<double>::pi);
    }

    if (visualDirty)
        repaint (getContentBounds());
}

// ==========================================================
// 持久化与齿轮参数抽屉（严格脱敏：零歌名/歌手/封面落盘）
// ==========================================================
juce::ValueTree NowPlayingModule::saveModuleSpecificState() const
{
    juce::ValueTree t ("NowPlayingState");
    t.setProperty ("style",        (int) style_,   nullptr);
    t.setProperty ("pixelFilter",  pixelFilter_,   nullptr);
    t.setProperty ("showArtwork",  showArtwork_,   nullptr);
    t.setProperty ("showControls", showControls_,  nullptr);
    t.setProperty ("showSource",   showSource_,    nullptr);
    const bool aw = isAutoWakeEnabled ? isAutoWakeEnabled() : autoWakeCache_;
    t.setProperty ("autoWake",     aw,             nullptr);
    return t;
}

void NowPlayingModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    if (! state.isValid())
        return;

    const int rawStyle = juce::jlimit (0, 2, (int) state.getProperty ("style", (int) Style::classicCard));
    style_         = static_cast<Style> (rawStyle);
    pixelFilter_   = (bool) state.getProperty ("pixelFilter",  true);
    showArtwork_   = (bool) state.getProperty ("showArtwork",  true);
    showControls_  = (bool) state.getProperty ("showControls", true);
    showSource_    = (bool) state.getProperty ("showSource",   true);
    autoWakeCache_ = (bool) state.getProperty ("autoWake",     false);
    cachedCoverGen_ = 0;
    repaint();
}

void NowPlayingModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("style", "Layout style",
                                     { "Classic Card", "Compact Strip", "Retro Vinyl" },
                                     "Switch between Classic Card, slim Compact Strip, or spinning pixel Retro Vinyl.")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("pixelFilter", "Pixel cover filter",
                                     "Quantize album artwork into crisp retro Y2K pixel art (CPU SoftwareImageType).")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("showArtwork", "Show album cover",
                                     "Show or hide the album cover / vinyl disc slot.")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("showControls", "Show transport controls",
                                     "Show Previous / Play-Pause / Next buttons controlling the active system player.")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("showSource", "Show source app badge",
                                     "Display the active player badge (Spotify, NetEase Cloud, QQ Music, Chrome, etc.).")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("autoWake", "Auto-Wake on Music",
                                     "Automatically hide overlay when music is paused and silent, waking instantly on playback.")
                       .in ("Behavior"));
}

double NowPlayingModule::getParamValue (const juce::String& id) const
{
    if (id == "style")        return (double) (int) style_;
    if (id == "pixelFilter")  return pixelFilter_  ? 1.0 : 0.0;
    if (id == "showArtwork")  return showArtwork_  ? 1.0 : 0.0;
    if (id == "showControls") return showControls_ ? 1.0 : 0.0;
    if (id == "showSource")   return showSource_   ? 1.0 : 0.0;
    if (id == "autoWake")     return (isAutoWakeEnabled ? isAutoWakeEnabled() : autoWakeCache_) ? 1.0 : 0.0;
    return 0.0;
}

void NowPlayingModule::setParamValue (const juce::String& id, double v)
{
    if (id == "style")
    {
        style_ = static_cast<Style> (juce::jlimit (0, 2, juce::roundToInt (v)));
    }
    else if (id == "pixelFilter")
    {
        pixelFilter_    = (v >= 0.5);
        cachedCoverGen_ = 0;
    }
    else if (id == "showArtwork")
    {
        showArtwork_ = (v >= 0.5);
    }
    else if (id == "showControls")
    {
        showControls_ = (v >= 0.5);
    }
    else if (id == "showSource")
    {
        showSource_ = (v >= 0.5);
    }
    else if (id == "autoWake")
    {
        autoWakeCache_ = (v >= 0.5);
        if (onAutoWakeSettingChanged)
            onAutoWakeSettingChanged (autoWakeCache_);
    }

    repaint();
}

ModulePanel::HoverHelp NowPlayingModule::getHoverHelp (juce::Point<int> localPos) const
{
    const auto hit = hitTestTransport (localPos);
    if (hit == TransportBtn::prev)
        return { y2k::help::make (y2k::tr ("Previous Track"), y2k::tr ("Skip to the previous track in your active system player.")), false };
    if (hit == TransportBtn::playPause)
        return { y2k::help::make (y2k::tr ("Play / Pause"), y2k::tr ("Toggle playback in your active system media player.")), false };
    if (hit == TransportBtn::next)
        return { y2k::help::make (y2k::tr ("Next Track"), y2k::tr ("Skip to the next track in your active system player.")), false };
    return ModulePanel::getHoverHelp (localPos);
}

// ==========================================================
// 鼠标交互：|< / ▶|| / >| 反控系统播放器
// ==========================================================
NowPlayingModule::TransportBtn NowPlayingModule::hitTestTransport (juce::Point<int> localPos) const noexcept
{
    if (! showControls_)
        return TransportBtn::none;
    if (! prevBtnRc_.isEmpty() && prevBtnRc_.contains (localPos))
        return TransportBtn::prev;
    if (! playBtnRc_.isEmpty() && playBtnRc_.contains (localPos))
        return TransportBtn::playPause;
    if (! nextBtnRc_.isEmpty() && nextBtnRc_.contains (localPos))
        return TransportBtn::next;
    return TransportBtn::none;
}

void NowPlayingModule::triggerTransport (TransportBtn btn)
{
    auto& svc = y2k::media::SystemMediaService::getInstance();
    if (btn == TransportBtn::prev)
        svc.previousTrack();
    else if (btn == TransportBtn::playPause)
        svc.playPause();
    else if (btn == TransportBtn::next)
        svc.nextTrack();
}

void NowPlayingModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);
    const auto nextHover = hitTestTransport (e.getPosition());
    if (nextHover != hoveredBtn_)
    {
        hoveredBtn_ = nextHover;
        repaint (getContentBounds());
    }
}

void NowPlayingModule::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    if (hoveredBtn_ != TransportBtn::none)
    {
        hoveredBtn_ = TransportBtn::none;
        repaint (getContentBounds());
    }
}

void NowPlayingModule::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isLeftButtonDown())
    {
        const auto hit = hitTestTransport (e.getPosition());
        if (hit != TransportBtn::none)
        {
            pressedBtn_ = hit;
            repaint (getContentBounds());
            return;
        }
    }
    ModulePanel::mouseDown (e);
}

void NowPlayingModule::mouseUp (const juce::MouseEvent& e)
{
    if (pressedBtn_ != TransportBtn::none)
    {
        const auto was = pressedBtn_;
        pressedBtn_ = TransportBtn::none;
        repaint (getContentBounds());
        if (hitTestTransport (e.getPosition()) == was)
            triggerTransport (was);
        return;
    }
    ModulePanel::mouseUp (e);
}

// ==========================================================
// 绘制管线：3 种样式 + 全皮肤/透明镂空自适应
// ==========================================================
void NowPlayingModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    if (contentBounds.isEmpty())
        return;

    // 同步一次最新快照（支持无 Timer 的静态离屏截图路径）
    latestSnap_ = y2k::media::SystemMediaService::getInstance().getSnapshot();
    refreshCachedCoverIfNeeded (latestSnap_);

    prevBtnRc_ = {};
    playBtnRc_ = {};
    nextBtnRc_ = {};

    const bool overlayMode = PinkXP::isTransparentBackdrop() || PinkXP::isChromaKeySkin();
    if (! overlayMode)
    {
        g.setColour (PinkXP::content);
        g.fillRect (contentBounds);
    }

    const int pad = juce::jmax (4, PinkXP::ui (6));
    const auto inner = contentBounds.reduced (pad);
    if (inner.getWidth() < 40 || inner.getHeight() < 24)
        return;

    if (style_ == Style::compactStrip || inner.getHeight() < PinkXP::ui (60))
        paintCompactStrip (g, inner, latestSnap_);
    else if (style_ == Style::retroVinyl)
        paintRetroVinyl (g, inner, latestSnap_);
    else
        paintClassicCard (g, inner, latestSnap_);
}

void NowPlayingModule::drawAlbumArtBox (juce::Graphics& g,
                                        juce::Rectangle<int> box,
                                        const y2k::media::SystemMediaSnapshot& snap)
{
    if (box.getWidth() < 16 || box.getHeight() < 16)
        return;

    // 硬 2px 边框（0px 直角，遵循宪章红线）
    g.setColour (PinkXP::dark);
    g.fillRect (box);
    const auto inner = box.reduced (2);

    if (cachedDisplayCover_.isValid())
    {
        g.setImageResamplingQuality (pixelFilter_
                                         ? juce::Graphics::lowResamplingQuality
                                         : juce::Graphics::mediumResamplingQuality);
        g.drawImage (cachedDisplayCover_,
                     inner.getX(), inner.getY(), inner.getWidth(), inner.getHeight(),
                     0, 0, cachedDisplayCover_.getWidth(), cachedDisplayCover_.getHeight());
    }
    else
    {
        drawFallbackMusicNotePixelArt (g, inner);
    }

    // 播放中角落迷你 4x4 呼吸像素灯（硬边直角）
    if (snap.active && snap.playing && inner.getWidth() >= 28)
    {
        g.setColour (PinkXP::dark);
        g.fillRect (inner.getRight() - 8, inner.getBottom() - 8, 7, 7);
        g.setColour (PinkXP::ok);
        g.fillRect (inner.getRight() - 7, inner.getBottom() - 7, 5, 5);
    }
}

void NowPlayingModule::drawPixelVinylDisc (juce::Graphics& g,
                                           juce::Rectangle<int> box,
                                           const y2k::media::SystemMediaSnapshot& snap)
{
    const int side = juce::jmin (box.getWidth(), box.getHeight());
    if (side < 24)
        return;

    const juce::Rectangle<int> sq (box.getCentreX() - side / 2, box.getCentreY() - side / 2, side, side);

    // 48x48 硬边缘像素网格离线光栅（严格 SoftwareImageType，零模糊、零抗锯齿、0 渐变）
    constexpr int kGrid = 48;
    juce::Image disc (juce::Image::ARGB, kGrid, kGrid, true, juce::SoftwareImageType {});
    {
        juce::Image::BitmapData bd (disc, juce::Image::BitmapData::writeOnly);
        const float half   = (float) kGrid * 0.5f - 0.5f;
        const float outerR = (float) kGrid * 0.48f;
        const float labelR = (float) kGrid * 0.21f;
        const float holeR  = (float) kGrid * 0.055f;

        const float cosA = std::cos (-vinylAngleRad_);
        const float sinA = std::sin (-vinylAngleRad_);

        const bool hasCover = cachedDisplayCover_.isValid();
        const int  cw = hasCover ? cachedDisplayCover_.getWidth()  : 0;
        const int  ch = hasCover ? cachedDisplayCover_.getHeight() : 0;

        const juce::Colour colRim    = PinkXP::dark;
        const juce::Colour colVinyl  = juce::Colour (0xff161218);
        const juce::Colour colGroove = juce::Colour (0xff2b222c);
        const juce::Colour colSpec   = PinkXP::pink300;
        const juce::Colour colLabel  = PinkXP::sel;

        for (int y = 0; y < kGrid; ++y)
        {
            for (int x = 0; x < kGrid; ++x)
            {
                const float dx = (float) x - half;
                const float dy = (float) y - half;
                const float r  = std::sqrt (dx * dx + dy * dy);
                if (r > outerR)
                    continue;

                if (r <= holeR)
                {
                    bd.setPixelColour (x, y, PinkXP::content);
                    continue;
                }

                // 旋转坐标用于封面贴标与高光缺口
                const float rx = dx * cosA - dy * sinA;
                const float ry = dx * sinA + dy * cosA;

                if (r <= labelR)
                {
                    if (r >= labelR - 1.3f)
                    {
                        bd.setPixelColour (x, y, colRim);
                    }
                    else if (hasCover)
                    {
                        const float u = (rx / labelR) * 0.5f + 0.5f;
                        const float v = (ry / labelR) * 0.5f + 0.5f;
                        const int sx  = juce::jlimit (0, cw - 1, (int) std::floor (u * (float) cw));
                        const int sy  = juce::jlimit (0, ch - 1, (int) std::floor (v * (float) ch));
                        bd.setPixelColour (x, y, cachedDisplayCover_.getPixelAt (sx, sy));
                    }
                    else
                    {
                        bd.setPixelColour (x, y, colLabel);
                    }
                    continue;
                }

                if (r >= outerR - 1.6f)
                {
                    bd.setPixelColour (x, y, colRim);
                    continue;
                }

                // 像素高光斜纹（随黑胶旋转，视觉上立刻可见转动感）
                const float ang = std::atan2 (ry, rx);
                const bool onSpecular = (std::abs (ang - 0.7f) < 0.22f || std::abs (ang + 2.44f) < 0.22f)
                                     && (r > labelR + 3.0f && r < outerR - 3.0f);
                const bool onGroove = (((int) std::floor (r)) % 3 == 0);
                bd.setPixelColour (x, y, onSpecular ? colSpec : (onGroove ? colGroove : colVinyl));
            }
        }
    }

    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImage (disc, sq.getX(), sq.getY(), sq.getWidth(), sq.getHeight(), 0, 0, kGrid, kGrid);

    // 右上角极简像素唱臂（硬直折线，播放时贴近碟面，暂停时收起）
    if (side >= 48)
    {
        const int pivotX = sq.getRight() - 4;
        const int pivotY = sq.getY() + 6;
        g.setColour (PinkXP::dark);
        g.fillRect (pivotX - 4, pivotY - 4, 8, 8);
        g.setColour (PinkXP::btnFace);
        g.fillRect (pivotX - 2, pivotY - 2, 4, 4);

        const int tipX = snap.playing ? (sq.getCentreX() + side / 5) : (sq.getRight() - 5);
        const int tipY = snap.playing ? (sq.getCentreY() + side / 7) : (sq.getBottom() - 10);
        g.setColour (PinkXP::hl);
        g.drawLine ((float) pivotX, (float) pivotY, (float) tipX, (float) tipY, 2.0f);
        g.setColour (PinkXP::sel);
        g.fillRect (tipX - 2, tipY - 2, 5, 5);
    }
}

void NowPlayingModule::drawMarqueeText (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        const juce::String& text,
                                        const juce::Font& font,
                                        juce::Colour colour,
                                        float scrollPx,
                                        bool outlineForOverlay) const
{
    if (area.isEmpty() || text.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (area);

    const int textW = juce::jmax (1, (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, text)));
    if (textW <= area.getWidth())
    {
        drawOutlinedText (g, text, area, font, colour, juce::Justification::centredLeft, outlineForOverlay);
        return;
    }

    const juce::String loopStr = text + "   ///   ";
    const int loopW = juce::jmax (1, (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, loopStr)));
    const int off   = ((int) std::floor (scrollPx)) % loopW;

    const juce::Rectangle<int> r1 (area.getX() - off,         area.getY(), loopW + 16, area.getHeight());
    const juce::Rectangle<int> r2 (area.getX() - off + loopW, area.getY(), loopW + 16, area.getHeight());
    drawOutlinedText (g, loopStr, r1, font, colour, juce::Justification::centredLeft, outlineForOverlay);
    drawOutlinedText (g, loopStr, r2, font, colour, juce::Justification::centredLeft, outlineForOverlay);
}

void NowPlayingModule::drawSourceBadge (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        const juce::String& sourceName,
                                        bool playing,
                                        bool overlayMode) const
{
    if (area.getWidth() < 36 || area.getHeight() < 12)
        return;

    const juce::String label = sourceName.isNotEmpty()
                                   ? sourceName.toUpperCase()
                                   : y2k::tr ("SYSTEM MEDIA").toUpperCase();
    const auto font = PinkXP::getNoteFont (9.0f, juce::Font::bold);
    const int textW = juce::jmax (24, (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, label)));
    const int dotW  = 8;
    const int bw    = juce::jmin (area.getWidth(), dotW + textW + 10);
    const juce::Rectangle<int> pill (area.getX(), area.getY(), bw, juce::jmin (area.getHeight(), 16));

    g.setColour (overlayMode ? juce::Colour (0xd8180c14) : PinkXP::face);
    g.fillRect (pill);
    g.setColour (PinkXP::dark);
    g.drawRect (pill, 1);

    // 播放状态像素指示点
    g.setColour (playing ? PinkXP::ok : PinkXP::shdw);
    g.fillRect (pill.getX() + 4, pill.getCentreY() - 2, 4, 4);

    const auto textRc = pill.withTrimmedLeft (11).withTrimmedRight (3);
    g.setFont (font);
    g.setColour (overlayMode ? juce::Colours::white : PinkXP::ink);
    g.drawText (label, textRc, juce::Justification::centredLeft, true);
}

void NowPlayingModule::drawProgressBar (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        double posSec,
                                        double durSec,
                                        bool showTimecode,
                                        bool overlayMode) const
{
    if (area.getWidth() < 30 || area.getHeight() < 6)
        return;

    const float frac = (durSec > 0.5)
                           ? (float) juce::jlimit (0.0, 1.0, posSec / durSec)
                           : 0.0f;

    juce::Rectangle<int> barRc = area;
    if (showTimecode && area.getWidth() >= 120)
    {
        const juce::String timeStr = (durSec > 0.5)
                                         ? (formatTimeMinSec (posSec) + " / " + formatTimeMinSec (durSec))
                                         : "--:-- / --:--";
        const auto font = PinkXP::getNoteFont (9.5f, juce::Font::plain);
        const int tw    = juce::jmin (area.getWidth() / 2,
                                      (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, timeStr)) + 6);
        const auto timeRc = barRc.removeFromRight (tw);
        barRc.removeFromRight (6);
        drawOutlinedText (g, timeStr, timeRc, font,
                          overlayMode ? juce::Colours::white : PinkXP::ink,
                          juce::Justification::centredRight, overlayMode);
    }

    const int trackH = juce::jlimit (6, 10, barRc.getHeight());
    const juce::Rectangle<int> track (barRc.getX(), barRc.getCentreY() - trackH / 2, barRc.getWidth(), trackH);
    PinkXP::drawSunken (g, track, overlayMode ? juce::Colour (0xc8120810) : PinkXP::content);

    const auto fillArea = track.reduced (2);
    const int  filledW  = juce::roundToInt ((float) fillArea.getWidth() * frac);
    if (filledW > 0)
    {
        // 分段像素格进度条（4px 块 + 1px 暗缝）
        g.setColour (PinkXP::chartAnchor);
        for (int x = 0; x < filledW; x += 5)
        {
            const int segW = juce::jmin (4, filledW - x);
            g.fillRect (fillArea.getX() + x, fillArea.getY(), segW, fillArea.getHeight());
        }
    }
}

void NowPlayingModule::drawTransportRow (juce::Graphics& g,
                                         juce::Rectangle<int> area,
                                         bool playing,
                                         bool compact)
{
    if (! showControls_ || area.getWidth() < 60 || area.getHeight() < 16)
        return;

    const int btnH = juce::jmin (area.getHeight(), compact ? PinkXP::ui (20) : PinkXP::ui (22));
    const int btnW = compact ? PinkXP::ui (22) : PinkXP::ui (26);
    const int gap  = PinkXP::ui (4);

    const int totalW = btnW * 3 + gap * 2;
    const int x0     = compact ? (area.getRight() - totalW) : area.getX();
    const int y0     = area.getCentreY() - btnH / 2;

    prevBtnRc_ = { x0,                  y0, btnW, btnH };
    playBtnRc_ = { x0 + btnW + gap,     y0, btnW, btnH };
    nextBtnRc_ = { x0 + (btnW + gap)*2, y0, btnW, btnH };

    auto drawOne = [&] (juce::Rectangle<int> rc, TransportBtn id, int glyphKind, bool primary)
    {
        const bool pressed = (pressedBtn_ == id);
        const bool hovered = (hoveredBtn_ == id);
        if (pressed)
            PinkXP::drawPressed (g, rc, primary ? PinkXP::pink300 : PinkXP::pink100);
        else
            PinkXP::drawRaised  (g, rc, hovered ? PinkXP::pink200
                                                : (primary ? PinkXP::sel : PinkXP::btnFace));

        const auto fg = (primary && ! hovered && ! pressed) ? PinkXP::selInk : PinkXP::ink;
        drawPixelTransportGlyph (g, pressed ? rc.translated (1, 1) : rc, glyphKind, fg);
    };

    drawOne (prevBtnRc_, TransportBtn::prev,      1, false);
    drawOne (playBtnRc_, TransportBtn::playPause, playing ? 3 : 2, true);
    drawOne (nextBtnRc_, TransportBtn::next,      4, false);
}

void NowPlayingModule::paintClassicCard (juce::Graphics& g,
                                         juce::Rectangle<int> area,
                                         const y2k::media::SystemMediaSnapshot& snap)
{
    const bool overlayMode = PinkXP::isTransparentBackdrop() || PinkXP::isChromaKeySkin();
    auto work = area;

    if (showArtwork_ && work.getWidth() >= PinkXP::ui (160))
    {
        const int maxSide = juce::jmin (PinkXP::ui (208), juce::jmin (work.getHeight(), work.getWidth() / 3 + 16));
        const int artSide = juce::jlimit (44, juce::jmax (44, maxSide), work.getHeight());
        const auto artRc  = work.removeFromLeft (artSide).withSizeKeepingCentre (artSide, artSide);
        drawAlbumArtBox (g, artRc, snap);
        work.removeFromLeft (PinkXP::ui (10));
    }

    // 当卡片被用户拉得很高时，保持文字/进度/播控组紧凑垂直居中，避免大片空白松散感
    const int compactStackH = PinkXP::ui (148);
    if (work.getHeight() > compactStackH + PinkXP::ui (16))
        work = work.withSizeKeepingCentre (work.getWidth(), compactStackH);

    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double posSec = y2k::media::computeInterpolatedPositionSec (snap, nowSec);

    // 顶部：来源软件徽章（可选）
    if (showSource_ && work.getHeight() >= PinkXP::ui (72))
    {
        auto topRow = work.removeFromTop (18);
        drawSourceBadge (g, topRow, snap.active ? snap.sourceAppName : y2k::tr ("IDLE"), snap.playing, overlayMode);
        work.removeFromTop (3);
    }

    // 底部：控制按钮行 + 进度条
    juce::Rectangle<int> ctrlRc;
    if (showControls_ && work.getHeight() >= PinkXP::ui (48))
    {
        ctrlRc = work.removeFromBottom (PinkXP::ui (24));
        work.removeFromBottom (4);
    }

    const auto progRc = work.removeFromBottom (PinkXP::ui (14));
    work.removeFromBottom (4);

    // 中部：大号歌名（跑马灯）+ 歌手/专辑副标题
    const juce::String titleText = (snap.active && snap.title.isNotEmpty())
                                       ? snap.title
                                       : y2k::tr ("No media playing");
    juce::String subText;
    if (snap.active)
    {
        subText = snap.artist;
        if (snap.album.isNotEmpty() && snap.album != snap.title)
            subText = subText.isNotEmpty() ? (subText + juce::String::fromUTF8 (" · ") + snap.album) : snap.album;
        if (subText.isEmpty())
            subText = snap.sourceAppName.isNotEmpty() ? snap.sourceAppName : y2k::tr ("System Media");
    }
    else
    {
        subText = y2k::tr ("Play music in Spotify, NetEase, QQ Music, or browser");
    }

    const int titleH = juce::jmax (16, work.getHeight() * 58 / 100);
    const auto titleRc = work.removeFromTop (titleH);
    const auto subRc   = work;

    const auto titleFont = PinkXP::getNoteFont (14.0f, juce::Font::bold);
    const auto subFont   = PinkXP::getNoteFont (11.0f, juce::Font::plain);
    const auto titleCol  = overlayMode ? juce::Colours::white       : PinkXP::ink;
    const auto subCol    = overlayMode ? juce::Colour (0xffeae0ec)  : PinkXP::ink.withAlpha (0.76f);

    drawMarqueeText (g, titleRc, titleText, titleFont, titleCol, marqueeScrollPx_, overlayMode);
    if (! subRc.isEmpty())
        drawMarqueeText (g, subRc, subText, subFont, subCol, marqueeScrollPx_ * 0.75f, overlayMode);

    drawProgressBar (g, progRc, posSec, snap.durationSec, true, overlayMode);
    if (! ctrlRc.isEmpty())
        drawTransportRow (g, ctrlRc, snap.playing, false);
}

void NowPlayingModule::paintCompactStrip (juce::Graphics& g,
                                          juce::Rectangle<int> area,
                                          const y2k::media::SystemMediaSnapshot& snap)
{
    const bool overlayMode = PinkXP::isTransparentBackdrop() || PinkXP::isChromaKeySkin();
    auto work = area;

    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double posSec = y2k::media::computeInterpolatedPositionSec (snap, nowSec);

    // 底部 6px 极简进度条
    const auto progRc = work.removeFromBottom (6);
    work.removeFromBottom (3);

    // 左侧小封面
    if (showArtwork_ && work.getWidth() >= 150)
    {
        const int side = juce::jlimit (22, 40, work.getHeight());
        const auto artRc = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        drawAlbumArtBox (g, artRc, snap);
        work.removeFromLeft (6);
    }

    // 右侧紧凑控制按钮
    if (showControls_ && work.getWidth() >= 120)
    {
        const int ctrlW = PinkXP::ui (22) * 3 + PinkXP::ui (4) * 2 + 2;
        const auto ctrlRc = work.removeFromRight (ctrlW);
        drawTransportRow (g, ctrlRc, snap.playing, true);
        work.removeFromRight (6);
    }

    // 右侧可选来源徽章
    if (showSource_ && work.getWidth() >= 150)
    {
        const auto badgeRc = work.removeFromRight (74).withSizeKeepingCentre (74, 16);
        drawSourceBadge (g, badgeRc, snap.active ? snap.sourceAppName : y2k::tr ("IDLE"), snap.playing, overlayMode);
        work.removeFromRight (6);
    }

    juce::String line;
    if (snap.active && snap.title.isNotEmpty())
        line = snap.artist.isNotEmpty() ? (snap.title + juce::String::fromUTF8 (" — ") + snap.artist) : snap.title;
    else
        line = y2k::tr ("No media playing");

    const auto font = PinkXP::getNoteFont (12.0f, juce::Font::bold);
    drawMarqueeText (g, work, line, font,
                     overlayMode ? juce::Colours::white : PinkXP::ink,
                     marqueeScrollPx_, overlayMode);

    drawProgressBar (g, progRc, posSec, snap.durationSec, false, overlayMode);
}

void NowPlayingModule::paintRetroVinyl (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        const y2k::media::SystemMediaSnapshot& snap)
{
    const bool overlayMode = PinkXP::isTransparentBackdrop() || PinkXP::isChromaKeySkin();
    auto work = area;

    if (showArtwork_ && work.getWidth() >= PinkXP::ui (160))
    {
        const int maxSide  = juce::jmin (PinkXP::ui (208), juce::jmin (work.getHeight(), work.getWidth() / 3 + 22));
        const int discSide = juce::jlimit (52, juce::jmax (52, maxSide), work.getHeight());
        const auto discRc  = work.removeFromLeft (discSide).withSizeKeepingCentre (discSide, discSide);
        drawPixelVinylDisc (g, discRc, snap);
        work.removeFromLeft (PinkXP::ui (10));
    }

    const int compactStackH = PinkXP::ui (148);
    if (work.getHeight() > compactStackH + PinkXP::ui (16))
        work = work.withSizeKeepingCentre (work.getWidth(), compactStackH);

    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const double posSec = y2k::media::computeInterpolatedPositionSec (snap, nowSec);

    if (showSource_ && work.getHeight() >= PinkXP::ui (72))
    {
        auto topRow = work.removeFromTop (18);
        drawSourceBadge (g, topRow, snap.active ? snap.sourceAppName : y2k::tr ("VINYL IDLE"), snap.playing, overlayMode);
        work.removeFromTop (3);
    }

    juce::Rectangle<int> ctrlRc;
    if (showControls_ && work.getHeight() >= PinkXP::ui (48))
    {
        ctrlRc = work.removeFromBottom (PinkXP::ui (24));
        work.removeFromBottom (4);
    }

    const auto progRc = work.removeFromBottom (PinkXP::ui (14));
    work.removeFromBottom (4);

    const juce::String titleText = (snap.active && snap.title.isNotEmpty())
                                       ? snap.title
                                       : y2k::tr ("Drop a track or play system audio");
    const juce::String subText   = (snap.active && snap.artist.isNotEmpty())
                                       ? snap.artist
                                       : y2k::tr ("33 RPM // System SMTC Sync");

    const int titleH   = juce::jmax (16, work.getHeight() * 58 / 100);
    const auto titleRc = work.removeFromTop (titleH);
    const auto subRc   = work;

    const auto titleFont = PinkXP::getNoteFont (13.5f, juce::Font::bold);
    const auto subFont   = PinkXP::getNoteFont (10.5f, juce::Font::plain);
    const auto titleCol  = overlayMode ? juce::Colours::white       : PinkXP::ink;
    const auto subCol    = overlayMode ? juce::Colour (0xffeae0ec)  : PinkXP::ink.withAlpha (0.76f);

    drawMarqueeText (g, titleRc, titleText, titleFont, titleCol, marqueeScrollPx_, overlayMode);
    if (! subRc.isEmpty())
        drawMarqueeText (g, subRc, subText, subFont, subCol, marqueeScrollPx_ * 0.75f, overlayMode);

    drawProgressBar (g, progRc, posSec, snap.durationSec, true, overlayMode);
    if (! ctrlRc.isEmpty())
        drawTransportRow (g, ctrlRc, snap.playing, false);
}
