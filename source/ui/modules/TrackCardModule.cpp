#include "source/ui/modules/TrackCardModule.h"

#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#if JUCE_WINDOWS
 #include "source/ui/WinWicImageLoader.h"
#endif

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

    // 强制转换为 SoftwareImageType 并等比中心裁切缩放到 maxSide x maxSide（零 Direct2D、零 Image::rescaled）
    juce::Image makeSquareSoftwareCover (const juce::Image& src, int targetSide)
    {
        if (! src.isValid() || src.getWidth() <= 0 || src.getHeight() <= 0)
            return {};

        const int side = juce::jlimit (16, 256, targetSide);
        const int sw   = src.getWidth();
        const int sh   = src.getHeight();
        const int crop = juce::jmin (sw, sh);
        const int ox   = (sw - crop) / 2;
        const int oy   = (sh - crop) / 2;

        juce::Image out (juce::Image::ARGB, side, side, true, juce::SoftwareImageType {});
        {
            juce::Image::BitmapData dstBd (out, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < side; ++y)
            {
                const int sy = juce::jlimit (0, sh - 1, oy + (y * crop) / side);
                for (int x = 0; x < side; ++x)
                {
                    const int sx = juce::jlimit (0, sw - 1, ox + (x * crop) / side);
                    dstBd.setPixelColour (x, y, src.getPixelAt (sx, sy));
                }
            }
        }
        return out;
    }

    juce::String encodeCoverToCompactBase64 (const juce::Image& src)
    {
        if (! src.isValid())
            return {};

        const auto thumb = makeSquareSoftwareCover (src, 64);
        juce::MemoryOutputStream mos;
        juce::PNGImageFormat png;
        if (! png.writeImageToStream (thumb, mos))
            return {};

        // 防膨胀红线：单张工程本地封面 Base64 严格限制 <= 48 KB
        if (mos.getDataSize() == 0 || mos.getDataSize() > 36u * 1024u)
            return {};

        return juce::Base64::toBase64 (mos.getData(), mos.getDataSize());
    }

    juce::Image decodeCoverFromBase64 (const juce::String& b64)
    {
        if (b64.isEmpty() || b64.length() > 65536)
            return {};

        juce::MemoryOutputStream decoded;
        if (! juce::Base64::convertFromBase64 (decoded, b64) || decoded.getDataSize() < 16)
            return {};

       #if JUCE_WINDOWS
        return y2k::winwic::decodeMemorySafe (decoded.getData(), decoded.getDataSize(), 128);
       #else
        juce::MemoryInputStream mis (decoded.getData(), decoded.getDataSize(), false);
        auto img = juce::ImageFileFormat::loadFrom (mis);
        return img.isValid() ? makeSquareSoftwareCover (img, 96) : juce::Image();
       #endif
    }

    // 透明/绿幕覆层托板：
    //   · 透明模式：硬 2px 边框 + 暗色半透明（0xe2100810）单遍文字渲染，彻底消灭 Color Emoji 糊团；
    //   · 绿幕模式：100% 不透明暗底（0xff100810）+ 2px 硬黑外框，OBS 色度键扣像零绿边锯齿！
    void drawCardOverlayPlaque (juce::Graphics& g,
                                juce::Rectangle<int> bounds,
                                bool opaqueForGreenScreen)
    {
        if (bounds.getWidth() < 8 || bounds.getHeight() < 8)
            return;

        g.setColour (opaqueForGreenScreen ? juce::Colour (0xff100810) : juce::Colour (0xe2100810));
        g.fillRect (bounds);
        g.setColour (PinkXP::dark);
        g.drawRect (bounds, 2);
        const auto inner = bounds.reduced (2);
        if (! inner.isEmpty())
        {
            g.setColour (PinkXP::sel.withAlpha (opaqueForGreenScreen ? 0.72f : 0.55f));
            g.drawRect (inner, 1);
        }
    }

    void drawFallbackSynthLogoArt (juce::Graphics& g, juce::Rectangle<int> inner)
    {
        g.setColour (juce::Colour (0xff180a16));
        g.fillRect (inner);

        // 复古合成器像素波形槽（纯直角像素格）
        g.setColour (PinkXP::pink600.withAlpha (0.45f));
        const int grid = juce::jmax (5, inner.getWidth() / 6);
        for (int y = inner.getY() + grid; y < inner.getBottom(); y += grid)
            g.fillRect (inner.getX(), y, inner.getWidth(), 1);
        for (int x = inner.getX() + grid; x < inner.getRight(); x += grid)
            g.fillRect (x, inner.getY(), 1, inner.getHeight());

        // 9 列对称像素均衡条（硬朗千禧合成器标志）
        static constexpr int kHeights[9] = { 2, 5, 8, 6, 10, 7, 9, 4, 3 };
        const int barGap = juce::jmax (1, inner.getWidth() / 28);
        const int pad    = juce::jmax (4, inner.getWidth() / 9);
        const auto zone  = inner.reduced (pad);
        if (zone.getWidth() < 12 || zone.getHeight() < 12)
            return;

        const int barW = juce::jmax (2, (zone.getWidth() - barGap * 8) / 9);
        const int totalW = barW * 9 + barGap * 8;
        const int x0 = zone.getCentreX() - totalW / 2;

        for (int i = 0; i < 9; ++i)
        {
            const int h = juce::jmax (3, (zone.getHeight() * kHeights[i]) / 11);
            const int x = x0 + i * (barW + barGap);
            const int y = zone.getBottom() - h;
            g.setColour ((i == 4 || i == 2 || i == 6) ? PinkXP::sel : PinkXP::pink300);
            g.fillRect (x, y, barW, h);
            g.setColour (PinkXP::hl);
            g.fillRect (x, y, barW, juce::jmin (2, h));
        }
    }

    int measureTagPillWidth (const juce::String& text, const juce::Font& font)
    {
        const int tw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, text));
        return juce::jmax (PinkXP::ui (32), tw + PinkXP::ui (10));
    }

    void drawTagPill (juce::Graphics& g,
                      juce::Rectangle<int> rc,
                      const juce::String& text,
                      const juce::Font& font,
                      juce::Colour bg,
                      juce::Colour border,
                      juce::Colour fg)
    {
        if (rc.getWidth() < 14 || rc.getHeight() < 10)
            return;
        g.setColour (bg);
        g.fillRect (rc);
        g.setColour (border);
        g.drawRect (rc, 1);
        g.setFont (font);
        g.setColour (fg);
        g.drawText (text, rc.reduced (2, 0), juce::Justification::centred, true);
    }
} // namespace

// ==========================================================
// 静态辅助方法（支持全拍号 BAR 格式化、调性格式化与工坊 ID 清洗）
// ==========================================================
juce::String TrackCardModule::formatBarBeatText (const HostPlayheadSnapshot& snap,
                                                 float* outBarProgress01)
{
    if (outBarProgress01 != nullptr)
        *outBarProgress01 = 0.0f;

    if (! snap.valid)
        return {};

    const int num = (snap.timeSigNumerator   > 0 && snap.timeSigNumerator   <= 32) ? snap.timeSigNumerator   : 4;
    const int den = (snap.timeSigDenominator > 0 && snap.timeSigDenominator <= 32) ? snap.timeSigDenominator : 4;

    // JUCE ppqPosition 以四分音符为单位：1 拍 = 4.0 / den 个四分音符，1 小节 = num * (4.0 / den)
    const double beatPpq = 4.0 / (double) den;
    const double barPpq  = (double) num * beatPpq;
    const double ppq     = std::isfinite (snap.ppqPosition) ? juce::jmax (0.0, snap.ppqPosition) : 0.0;

    int64_t bar1Based  = 1;
    double  inBarPpq   = 0.0;

    if (snap.barCount >= 0 && snap.ppqPositionOfLastBarStart >= 0.0 && ppq >= snap.ppqPositionOfLastBarStart - 1e-4)
    {
        bar1Based = snap.barCount + 1;
        inBarPpq  = juce::jmax (0.0, ppq - snap.ppqPositionOfLastBarStart);
        if (inBarPpq >= barPpq)
        {
            const int64_t extraBars = (int64_t) std::floor (inBarPpq / barPpq);
            bar1Based += extraBars;
            inBarPpq  -= (double) extraBars * barPpq;
        }
    }
    else
    {
        const double rawBars = std::floor (ppq / barPpq + 1e-9);
        bar1Based = (int64_t) rawBars + 1;
        inBarPpq  = juce::jmax (0.0, ppq - rawBars * barPpq);
    }

    const int beat1Based = juce::jlimit (1, num, (int) std::floor (inBarPpq / beatPpq + 1e-9) + 1);
    if (outBarProgress01 != nullptr)
        *outBarProgress01 = (float) juce::jlimit (0.0, 1.0, inBarPpq / barPpq);

    const int clampedBar = (int) juce::jlimit<int64_t> (1, 9999, bar1Based);
    juce::String barDigits = juce::String (clampedBar);
    while (barDigits.length() < 3)
        barDigits = "0" + barDigits;

    return "BAR " + barDigits + "." + juce::String (beat1Based);
}

juce::String TrackCardModule::formatMusicKeyText (const y2k::music::Result& res)
{
    if (! res.keyValid || res.keyRoot < 0 || res.keyRoot > 11)
        return {};
    const auto sp = y2k::music::keySpelling (res.keyRoot, res.keyMode);
    if (sp.name == nullptr)
        return {};
    return juce::String (sp.name) + (y2k::music::isMinorMode (res.keyMode) ? "m" : "");
}

juce::String TrackCardModule::sanitizeWorkshopDigits (const juce::String& raw)
{
    return raw.retainCharacters ("0123456789").substring (0, 16);
}

// ==========================================================
// 构造 / 析构与生命周期
// ==========================================================
TrackCardModule::TrackCardModule (AnalyserHub& analyserHub, bool isPluginHost)
    : ModulePanel (ModuleType::trackCard),
      hub_ (analyserHub),
      isPluginHost_ (isPluginHost)
{
    setControlPanelEnabled (true);
    setWantsKeyboardFocus (false);
    setDefaultSize (420, 146);
    setMinSize (260, 66);
    updateSubscriptions();
}

TrackCardModule::~TrackCardModule()
{
    stopTimer();
    commitInlineEdit (false);
    if (frameListenerAttached_)
    {
        hub_.removeFrameListener (this);
        frameListenerAttached_ = false;
    }
    if (musicAnalysisRetained_)
    {
        hub_.release (AnalyserHub::Kind::MusicAnalysis);
        musicAnalysisRetained_ = false;
    }
    mediaSub_.reset();
}

void TrackCardModule::visibilityChanged()
{
    ModulePanel::visibilityChanged();
    if ((! isVisible() || ! isShowing()) && isInlineEditingActive())
        commitInlineEdit (true);
    updateSubscriptions();
}

void TrackCardModule::parentHierarchyChanged()
{
    ModulePanel::parentHierarchyChanged();
    updateSubscriptions();
}

void TrackCardModule::resized()
{
    ModulePanel::resized();
    if (isInlineEditingActive())
        commitInlineEdit (true);
}

void TrackCardModule::updateSubscriptions()
{
    const bool active = isShowing() && isVisuallyActiveInWorkspace();

    const bool wantFrame = active && (showBpmKey_ || showTransportBar_);
    if (wantFrame && ! frameListenerAttached_)
    {
        hub_.addFrameListener (this);
        frameListenerAttached_ = true;
    }
    else if (! wantFrame && frameListenerAttached_)
    {
        hub_.removeFrameListener (this);
        frameListenerAttached_ = false;
    }

    const bool wantMusic = active && showBpmKey_;
    if (wantMusic && ! musicAnalysisRetained_)
    {
        hub_.retain (AnalyserHub::Kind::MusicAnalysis);
        musicAnalysisRetained_ = true;
    }
    else if (! wantMusic && musicAnalysisRetained_)
    {
        hub_.release (AnalyserHub::Kind::MusicAnalysis);
        musicAnalysisRetained_ = false;
    }

    const bool wantMedia = active && ! isPluginHost_ && followSystem_;
    if (wantMedia)
    {
        if (mediaSub_ == nullptr)
            mediaSub_ = std::make_unique<y2k::media::SystemMediaService::Subscription>();
        latestMediaSnap_ = y2k::media::SystemMediaService::getInstance().getSnapshot();
        rebuildCachedCoversIfNeeded (latestMediaSnap_);
        if (! isTimerRunning())
            startTimerHz (10);
    }
    else
    {
        mediaSub_.reset();
        if (active && isPluginHost_ && showTransportBar_)
        {
            if (! isTimerRunning())
                startTimerHz (15);
        }
        else
        {
            stopTimer();
        }
    }
}

void TrackCardModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    bool dirty = false;

    if (frame.has (AnalyserHub::Kind::MusicAnalysis))
    {
        const auto& ma = frame.musicAnalysis;
        if (ma.bpmValid && std::abs (ma.bpm - liveBpm_) >= 0.25f)
        {
            liveBpm_      = ma.bpm;
            liveBpmValid_ = true;
            dirty = true;
        }
        else if (! ma.bpmValid && liveBpmValid_)
        {
            liveBpmValid_ = false;
            dirty = true;
        }

        const auto nextKey = formatMusicKeyText (ma);
        if (nextKey != liveKeyText_)
        {
            liveKeyText_ = nextKey;
            dirty = true;
        }
    }

    float nextPeak = hub_.getLatestInputRmsDb();
    if (frame.has (AnalyserHub::Kind::Loudness))
        nextPeak = juce::jmax (nextPeak, juce::jmax (frame.loudness.truePeakL, frame.loudness.truePeakR));
    else if (frame.has (AnalyserHub::Kind::Dynamics))
        nextPeak = juce::jmax (nextPeak, juce::jmax (frame.dynamics.peakL, frame.dynamics.peakR));

    if (std::abs (nextPeak - livePeakDb_) >= 1.2f)
    {
        livePeakDb_ = nextPeak;
        dirty = true;
    }

    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (dirty && (nowSec - lastFramePaintSec_) >= 0.065)
    {
        lastFramePaintSec_ = nowSec;
        repaintFrameContent();
    }
}

void TrackCardModule::timerCallback()
{
    if (! isShowing() || ! isVisuallyActiveInWorkspace())
    {
        updateSubscriptions();
        return;
    }

    bool dirty = false;
    if (! isPluginHost_ && followSystem_)
    {
        const auto next = y2k::media::SystemMediaService::getInstance().getSnapshot();
        if (next.serial != latestMediaSnap_.serial || (next.active && next.playing))
        {
            latestMediaSnap_ = next;
            rebuildCachedCoversIfNeeded (latestMediaSnap_);
            dirty = true;
        }
    }

    if (isPluginHost_ && showTransportBar_)
    {
        const auto ph = playheadOverrideOn_ ? playheadOverride_
                                            : (playheadProvider ? playheadProvider() : HostPlayheadSnapshot {});
        if (ph.valid && ph.isPlaying)
            dirty = true;
    }

    if (dirty)
        repaintFrameContent();
}

void TrackCardModule::rebuildCachedCoversIfNeeded (const y2k::media::SystemMediaSnapshot& snap)
{
    if (customCoverSrc_.isValid()
        && (! customCoverDisplay_.isValid() || customCoverPixelFlag_ != pixelCoverFilter_))
    {
        customCoverPixelFlag_ = pixelCoverFilter_;
        customCoverDisplay_ = pixelCoverFilter_
                                  ? y2k::media::pixelateAlbumCoverSoftware (customCoverSrc_, 28, 12)
                                  : customCoverSrc_;
    }

    if (! isPluginHost_ && followSystem_)
    {
        if (! snap.artwork.isValid())
        {
            cachedMediaCover_    = {};
            cachedMediaArtGen_   = snap.artworkGen;
            cachedMediaArtPixel_ = pixelCoverFilter_;
        }
        else if (! cachedMediaCover_.isValid()
                 || cachedMediaArtGen_ != snap.artworkGen
                 || cachedMediaArtPixel_ != pixelCoverFilter_)
        {
            cachedMediaArtGen_   = snap.artworkGen;
            cachedMediaArtPixel_ = pixelCoverFilter_;
            cachedMediaCover_    = pixelCoverFilter_
                                       ? y2k::media::pixelateAlbumCoverSoftware (snap.artwork, 28, 12)
                                       : snap.artwork;
        }
    }
}

// ==========================================================
// 状态存取与齿轮抽屉参数
// ==========================================================
void TrackCardModule::setStyle (Style s)
{
    if (style_ == s) return;
    style_ = s;
    repaint();
}

void TrackCardModule::setTrackTitle (const juce::String& title)
{
    const auto trimmed = title.substring (0, 80);
    if (trackTitle_ == trimmed) return;
    trackTitle_ = trimmed;
    repaint();
}

void TrackCardModule::setProducerCredit (const juce::String& credit)
{
    const auto trimmed = credit.substring (0, 60);
    if (producerCredit_ == trimmed) return;
    producerCredit_ = trimmed;
    repaint();
}

void TrackCardModule::setHardwareBadgeShown (bool shown)
{
    if (showHardwareBadge_ == shown) return;
    showHardwareBadge_ = shown;
    repaint();
}

void TrackCardModule::setWorkshopBadgeShown (bool shown)
{
    if (showWorkshopBadge_ == shown) return;
    showWorkshopBadge_ = shown;
    repaint();
}

void TrackCardModule::setCustomWorkshopId (const juce::String& idText)
{
    const auto clean = sanitizeWorkshopDigits (idText);
    if (customWorkshopId_ == clean) return;
    customWorkshopId_ = clean;
    repaint();
}

juce::String TrackCardModule::resolveDisplayWorkshopId() const
{
    if (customWorkshopId_.isNotEmpty())
        return customWorkshopId_;
    if (activeWorkshopIdProvider)
        return sanitizeWorkshopDigits (activeWorkshopIdProvider());
    return {};
}

void TrackCardModule::setFollowSystemEnabled (bool enabled)
{
    const bool eff = (! isPluginHost_) && enabled;
    if (followSystem_ == eff) return;
    followSystem_ = eff;
    updateSubscriptions();
    repaint();
}

void TrackCardModule::setShowBpmKeyEnabled (bool enabled)
{
    if (showBpmKey_ == enabled) return;
    showBpmKey_ = enabled;
    updateSubscriptions();
    repaint();
}

void TrackCardModule::setShowTransportBarEnabled (bool enabled)
{
    if (showTransportBar_ == enabled) return;
    showTransportBar_ = enabled;
    updateSubscriptions();
    repaint();
}

void TrackCardModule::setShowCoverSlotEnabled (bool enabled)
{
    if (showCoverSlot_ == enabled) return;
    showCoverSlot_ = enabled;
    repaint();
}

void TrackCardModule::setPixelCoverFilterEnabled (bool enabled)
{
    if (pixelCoverFilter_ == enabled) return;
    pixelCoverFilter_ = enabled;
    customCoverPixelFlag_ = ! enabled;
    cachedMediaArtGen_    = 0;
    repaint();
}

bool TrackCardModule::setCustomCoverImage (const juce::Image& image)
{
    if (! image.isValid() || image.getWidth() <= 0 || image.getHeight() <= 0)
        return false;

    customCoverSrc_       = makeSquareSoftwareCover (image, 128);
    customCoverDisplay_   = {};
    customCoverPixelFlag_ = ! pixelCoverFilter_;
    cachedCoverPngB64_    = encodeCoverToCompactBase64 (customCoverSrc_);
    rebuildCachedCoversIfNeeded (latestMediaSnap_);
    repaint();
    return customCoverSrc_.isValid();
}

bool TrackCardModule::loadCustomCoverFromFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;

   #if JUCE_WINDOWS
    auto img = y2k::winwic::decodeFileSafe (file, 256);
   #else
    auto raw = juce::ImageFileFormat::loadFrom (file);
    auto img = raw.isValid() ? makeSquareSoftwareCover (raw, 128) : juce::Image();
   #endif
    if (! img.isValid())
        return false;
    return setCustomCoverImage (img);
}

void TrackCardModule::clearCustomCoverImage()
{
    customCoverSrc_     = {};
    customCoverDisplay_ = {};
    cachedCoverPngB64_.clear();
    repaint();
}

void TrackCardModule::setPlayheadOverrideForTest (bool enabled, const HostPlayheadSnapshot& snap)
{
    playheadOverrideOn_ = enabled;
    playheadOverride_   = snap;
    repaint();
}

void TrackCardModule::setMusicAnalysisOverrideForTest (bool enabled, float bpm, const juce::String& keyText, float peakDb)
{
    musicOverrideOn_     = enabled;
    musicOverrideBpm_    = bpm;
    musicOverrideKey_    = keyText;
    musicOverridePeakDb_ = peakDb;
    repaint();
}

juce::ValueTree TrackCardModule::saveModuleSpecificState() const
{
    juce::ValueTree t ("TrackCardState");
    t.setProperty ("style",             (int) style_,       nullptr);
    t.setProperty ("trackTitle",        trackTitle_,        nullptr);
    t.setProperty ("producerCredit",    producerCredit_,    nullptr);
    t.setProperty ("customWorkshopId",  customWorkshopId_,  nullptr);
    t.setProperty ("showBpmKey",        showBpmKey_,        nullptr);
    t.setProperty ("showTransportBar",  showTransportBar_,  nullptr);
    t.setProperty ("showCoverSlot",     showCoverSlot_,     nullptr);
    t.setProperty ("pixelCoverFilter",  pixelCoverFilter_,  nullptr);
    t.setProperty ("showHardwareBadge", showHardwareBadge_, nullptr);
    t.setProperty ("showWorkshopBadge", showWorkshopBadge_, nullptr);
    t.setProperty ("followSystem",      followSystem_,      nullptr);
    // 仅在本地工程/软件存档保留紧凑 Base64 缩略图；Y2KPresetPackage 分享时自动脱敏剥离
    if (cachedCoverPngB64_.isNotEmpty())
        t.setProperty ("coverArtPngB64", cachedCoverPngB64_, nullptr);
    return t;
}

void TrackCardModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    if (! state.isValid())
        return;

    const int rawStyle = juce::jlimit (0, 1, (int) state.getProperty ("style", (int) Style::studioPlate));
    style_             = static_cast<Style> (rawStyle);
    trackTitle_        = state.getProperty ("trackTitle",       "UNTITLED PROJECT").toString().substring (0, 80);
    producerCredit_    = state.getProperty ("producerCredit",   "PROD. BY @Y2K").toString().substring (0, 60);
    customWorkshopId_  = sanitizeWorkshopDigits (state.getProperty ("customWorkshopId", "").toString());
    showBpmKey_        = (bool) state.getProperty ("showBpmKey",        true);
    showTransportBar_  = (bool) state.getProperty ("showTransportBar",  true);
    showCoverSlot_     = (bool) state.getProperty ("showCoverSlot",     true);
    pixelCoverFilter_  = (bool) state.getProperty ("pixelCoverFilter",  true);
    showHardwareBadge_ = (bool) state.getProperty ("showHardwareBadge", true);
    showWorkshopBadge_ = (bool) state.getProperty ("showWorkshopBadge", true);
    followSystem_      = (! isPluginHost_) && (bool) state.getProperty ("followSystem", false);

    const auto b64 = state.getProperty ("coverArtPngB64", "").toString();
    if (b64.isNotEmpty())
    {
        auto decoded = decodeCoverFromBase64 (b64);
        if (decoded.isValid())
        {
            customCoverSrc_       = makeSquareSoftwareCover (decoded, 128);
            customCoverDisplay_   = {};
            customCoverPixelFlag_ = ! pixelCoverFilter_;
            cachedCoverPngB64_    = b64;
        }
    }
    else
    {
        customCoverSrc_     = {};
        customCoverDisplay_ = {};
        cachedCoverPngB64_.clear();
    }

    updateSubscriptions();
    repaint();
}

void TrackCardModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    // 默认首页签「Card / 铭牌」直达编辑字段与丝印/工坊编号开关，减少点击层级
    out.push_back (ParamDef::text ("trackTitle", "Track / Project",
                                   "UNTITLED PROJECT", 80,
                                   "Track or DAW project title displayed on the card (double-click card to edit inline).")
                       .in ("Card"));
    out.push_back (ParamDef::text ("producerCredit", "Producer Credit",
                                   "PROD. BY @YOURNAME", 60,
                                   "Artist or producer credit line shown beneath the title.")
                       .in ("Card"));
    if (! isPluginHost_)
    {
        out.push_back (ParamDef::toggle ("followSystem", "Follow System Playing",
                                         "Sync title, artist, cover art and progress from active system player / Winamp.")
                           .in ("Card"));
    }
    out.push_back (ParamDef::toggle ("showHardwareBadge", "Show Hardware Badge",
                                     "Show the retro synth silkscreen badge (Y2K METER // FREE) on the bottom-right corner.")
                       .in ("Card"));
    out.push_back (ParamDef::toggle ("showWorkshopBadge", "Show Workshop ID",
                                     "Display your Steam Workshop preset code (WS #...) so viewers can grab your exact desk.")
                       .in ("Card"));
    out.push_back (ParamDef::text ("customWorkshopId", "Workshop ID",
                                   "Auto / e.g. 3852817930", 16,
                                   "Optional numeric Steam Workshop ID override (leave empty to auto-fill active Workshop preset).")
                       .in ("Card")
                       .when ([this] { return showWorkshopBadge_; }));

    out.push_back (ParamDef::choice ("style", "Layout style",
                                     { "Studio Plate", "Compact Bar" },
                                     "Choose between full Studio Plate (with cover slot & hardware strip) or slim Compact Bar.")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("showBpmKey", "Show BPM / Key / Peak",
                                     "Display live DAW or AnalyserHub BPM, musical key and peak level LEDs.")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("showTransportBar", "Show BAR / Progress",
                                     "Display DAW BAR counter (e.g. BAR 017.2) or Standalone playback progress.")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("showCoverSlot", "Show cover / logo",
                                     "Show the 1:1 cover / producer logo slot (drop any PNG/JPG onto the card).")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("pixelCoverFilter", "Pixel cover filter",
                                     "Quantize dropped or synced cover art into crisp retro pixel art.")
                       .in ("Display")
                       .when ([this] { return showCoverSlot_; }));
}

double TrackCardModule::getParamValue (const juce::String& id) const
{
    if (id == "style")             return (double) (int) style_;
    if (id == "showBpmKey")        return showBpmKey_        ? 1.0 : 0.0;
    if (id == "showTransportBar")  return showTransportBar_  ? 1.0 : 0.0;
    if (id == "showCoverSlot")     return showCoverSlot_     ? 1.0 : 0.0;
    if (id == "pixelCoverFilter")  return pixelCoverFilter_  ? 1.0 : 0.0;
    if (id == "showHardwareBadge") return showHardwareBadge_ ? 1.0 : 0.0;
    if (id == "showWorkshopBadge") return showWorkshopBadge_ ? 1.0 : 0.0;
    if (id == "followSystem")      return followSystem_      ? 1.0 : 0.0;
    return 0.0;
}

void TrackCardModule::setParamValue (const juce::String& id, double v)
{
    if (id == "style")
        setStyle (static_cast<Style> (juce::jlimit (0, 1, juce::roundToInt (v))));
    else if (id == "showBpmKey")
        setShowBpmKeyEnabled (v >= 0.5);
    else if (id == "showTransportBar")
        setShowTransportBarEnabled (v >= 0.5);
    else if (id == "showCoverSlot")
        setShowCoverSlotEnabled (v >= 0.5);
    else if (id == "pixelCoverFilter")
        setPixelCoverFilterEnabled (v >= 0.5);
    else if (id == "showHardwareBadge")
        setHardwareBadgeShown (v >= 0.5);
    else if (id == "showWorkshopBadge")
        setWorkshopBadgeShown (v >= 0.5);
    else if (id == "followSystem")
        setFollowSystemEnabled (v >= 0.5);
}

juce::String TrackCardModule::getParamText (const juce::String& id) const
{
    if (id == "trackTitle")       return trackTitle_;
    if (id == "producerCredit")   return producerCredit_;
    if (id == "customWorkshopId") return customWorkshopId_;
    return {};
}

void TrackCardModule::setParamText (const juce::String& id, const juce::String& text)
{
    if (id == "trackTitle")
        setTrackTitle (text);
    else if (id == "producerCredit")
        setProducerCredit (text);
    else if (id == "customWorkshopId")
        setCustomWorkshopId (text);
}

ModulePanel::HoverHelp TrackCardModule::getHoverHelp (juce::Point<int> localPos) const
{
    if (! titleHitRc_.isEmpty() && titleHitRc_.contains (localPos))
        return { y2k::help::make (y2k::tr ("Track / Project"),
                                  y2k::tr ("Double-click to edit the track or project title inline (Enter to save, Esc to cancel).")), false };
    if (! producerHitRc_.isEmpty() && producerHitRc_.contains (localPos))
        return { y2k::help::make (y2k::tr ("Producer Credit"),
                                  y2k::tr ("Double-click to edit your producer credit inline (e.g. PROD. BY @yourname).")), false };
    return ModulePanel::getHoverHelp (localPos);
}

// ==========================================================
// 双击内联编辑（严控焦点释放，绝不劫持 DAW 空格走带）
// ==========================================================
void TrackCardModule::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto pos = e.getPosition();
    if (! titleHitRc_.isEmpty() && titleHitRc_.contains (pos))
    {
        beginInlineEdit (InlineEditField::title, titleHitRc_);
        return;
    }
    if (! producerHitRc_.isEmpty() && producerHitRc_.contains (pos))
    {
        beginInlineEdit (InlineEditField::producer, producerHitRc_);
        return;
    }
    ModulePanel::mouseDoubleClick (e);
}

void TrackCardModule::beginInlineEdit (InlineEditField field, juce::Rectangle<int> bounds)
{
    commitInlineEdit (true);
    if (field == InlineEditField::none || bounds.getWidth() < 40 || bounds.getHeight() < 14)
        return;

    inlineField_  = field;
    inlineEditor_ = std::make_unique<juce::TextEditor>();
    inlineEditor_->setMultiLine (false);
    inlineEditor_->setReturnKeyStartsNewLine (false);
    inlineEditor_->setInputRestrictions (field == InlineEditField::title ? 80 : 60);
    inlineEditor_->setFont (PinkXP::getNoteFont (field == InlineEditField::title ? 13.0f : 10.5f,
                                                 field == InlineEditField::title ? juce::Font::bold : juce::Font::plain));
    inlineEditor_->setColour (juce::TextEditor::backgroundColourId,     PinkXP::content);
    inlineEditor_->setColour (juce::TextEditor::textColourId,           PinkXP::ink);
    inlineEditor_->setColour (juce::TextEditor::outlineColourId,        PinkXP::sel);
    inlineEditor_->setColour (juce::TextEditor::focusedOutlineColourId, PinkXP::sel);
    inlineEditor_->setColour (juce::CaretComponent::caretColourId,      PinkXP::sel);
    inlineEditor_->setText (field == InlineEditField::title ? trackTitle_ : producerCredit_, false);
    inlineEditor_->selectAll();

    inlineEditor_->onReturnKey = [this] { commitInlineEdit (true); };
    inlineEditor_->onEscapeKey = [this] { commitInlineEdit (false); };
    inlineEditor_->onFocusLost = [this] { commitInlineEdit (true); };

    addAndMakeVisible (*inlineEditor_);
    inlineEditor_->setBounds (bounds.expanded (2, 1));
    inlineEditor_->grabKeyboardFocus();
}

void TrackCardModule::commitInlineEdit (bool saveChanges)
{
    if (inlineEditor_ == nullptr)
    {
        inlineField_ = InlineEditField::none;
        return;
    }

    auto ed = std::move (inlineEditor_);
    const auto field = inlineField_;
    inlineField_ = InlineEditField::none;

    ed->onReturnKey = nullptr;
    ed->onEscapeKey = nullptr;
    ed->onFocusLost = nullptr;

    const juce::String nextVal = ed->getText().trim();
    ed->giveAwayKeyboardFocus();
    removeChildComponent (ed.get());

    if (saveChanges)
    {
        if (field == InlineEditField::title)
            setTrackTitle (nextVal.isNotEmpty() ? nextVal : "UNTITLED PROJECT");
        else if (field == InlineEditField::producer)
            setProducerCredit (nextVal);

        refreshControlPanel();
        if (onParamChangedByUser)
            onParamChangedByUser (*this);
    }
    repaint();
}

// ==========================================================
// 拖放图片封面（仅接受常见图片扩展名，WIC 安全解码）
// ==========================================================
bool TrackCardModule::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
    {
        const auto ext = juce::File (f).getFileExtension().toLowerCase();
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".gif" || ext == ".webp")
            return true;
    }
    return false;
}

void TrackCardModule::fileDragEnter (const juce::StringArray&, int, int)
{
    fileDragOver_ = true;
    repaint();
}

void TrackCardModule::fileDragExit (const juce::StringArray&)
{
    fileDragOver_ = false;
    repaint();
}

void TrackCardModule::filesDropped (const juce::StringArray& files, int, int)
{
    fileDragOver_ = false;
    for (const auto& f : files)
    {
        if (loadCustomCoverFromFile (juce::File (f)))
        {
            if (onParamChangedByUser)
                onParamChangedByUser (*this);
            break;
        }
    }
    repaint();
}

// ==========================================================
// 数据解析与绘制管线
// ==========================================================
void TrackCardModule::resolveLiveDisplayStrings (const HostPlayheadSnapshot& ph,
                                                 const y2k::media::SystemMediaSnapshot& mediaSnap,
                                                 juce::String& outTitle,
                                                 juce::String& outProducer,
                                                 juce::String& outBpmText,
                                                 juce::String& outKeyText,
                                                 juce::String& outTransportText,
                                                 float& outProgress01,
                                                 bool& outActiveTransport) const
{
    const bool useMedia = (! isPluginHost_) && followSystem_ && mediaSnap.active && mediaSnap.title.isNotEmpty();

    outTitle = useMedia
                   ? mediaSnap.title
                   : (trackTitle_.isNotEmpty() ? trackTitle_ : y2k::tr ("UNTITLED PROJECT"));

    if (useMedia)
    {
        if (mediaSnap.artist.isNotEmpty())
            outProducer = mediaSnap.artist;
        else if (producerCredit_.isNotEmpty())
            outProducer = producerCredit_;
        else
            outProducer = mediaSnap.sourceAppName;
    }
    else
    {
        outProducer = producerCredit_;
    }

    // BPM 优先级：DAW 宿主 Playhead > 测试覆写 > AnalyserHub 实时估算
    double effectiveBpm = 0.0;
    if (ph.valid && ph.bpm > 10.0 && ph.bpm < 400.0)
        effectiveBpm = ph.bpm;
    else if (musicOverrideOn_ && musicOverrideBpm_ > 10.0f)
        effectiveBpm = musicOverrideBpm_;
    else if (liveBpmValid_ && liveBpm_ > 10.0f)
        effectiveBpm = liveBpm_;

    outBpmText = (effectiveBpm > 0.0)
                     ? (juce::String ((int) std::lround (effectiveBpm)) + " BPM")
                     : "--- BPM";

    // Key 优先级：测试覆写 > AnalyserHub 实时估算
    if (musicOverrideOn_ && musicOverrideKey_.isNotEmpty())
        outKeyText = musicOverrideKey_;
    else if (liveKeyText_.isNotEmpty())
        outKeyText = liveKeyText_;
    else
        outKeyText = "KEY --";

    // 走带/进度：DAW Playhead -> BAR 017.2；Standalone SMTC -> mm:ss / mm:ss；否则静音/待机条
    outProgress01      = 0.0f;
    outActiveTransport = false;

    if (ph.valid)
    {
        outTransportText   = formatBarBeatText (ph, &outProgress01);
        outActiveTransport = ph.isPlaying;
    }
    else if (useMedia)
    {
        const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const double posSec = y2k::media::computeInterpolatedPositionSec (mediaSnap, nowSec);
        outTransportText    = (mediaSnap.durationSec > 0.5)
                                  ? (formatTimeMinSec (posSec) + " / " + formatTimeMinSec (mediaSnap.durationSec))
                                  : "LIVE";
        outProgress01       = (mediaSnap.durationSec > 0.5)
                                  ? (float) juce::jlimit (0.0, 1.0, posSec / mediaSnap.durationSec)
                                  : 0.0f;
        outActiveTransport  = mediaSnap.playing;
    }
    else
    {
        const float peakDb = musicOverrideOn_ ? musicOverridePeakDb_ : livePeakDb_;
        outTransportText   = (peakDb > -60.0f) ? "LIVE AUDIO" : "STANDBY";
        outProgress01      = juce::jlimit (0.0f, 1.0f, (peakDb + 60.0f) / 60.0f);
        outActiveTransport = (peakDb > -60.0f);
    }
}

void TrackCardModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    if (contentBounds.isEmpty())
        return;

    const auto ph = playheadOverrideOn_
                        ? playheadOverride_
                        : (playheadProvider ? playheadProvider() : HostPlayheadSnapshot {});

    if (! isPluginHost_ && followSystem_)
        latestMediaSnap_ = y2k::media::SystemMediaService::getInstance().getSnapshot();
    rebuildCachedCoversIfNeeded (latestMediaSnap_);

    titleHitRc_    = {};
    producerHitRc_ = {};
    hwBadgeRc_     = {};
    wsBadgeRc_     = {};

    const bool isTransparent = PinkXP::isTransparentBackdrop();
    const bool isGreenScreen = PinkXP::isGreenScreenBackdrop();
    const bool overlayMode   = isTransparent || isGreenScreen;

    if (! overlayMode)
    {
        g.setColour (PinkXP::content);
        g.fillRect (contentBounds);
    }

    const int pad = juce::jmax (4, PinkXP::ui (6));
    const auto inner = contentBounds.reduced (pad);
    if (inner.getWidth() < 80 || inner.getHeight() < 34)
        return;

    if (style_ == Style::compactBar || inner.getHeight() < PinkXP::ui (72))
        paintCompactBar (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
    else
        paintStudioPlate (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
}

void TrackCardModule::drawCoverBox (juce::Graphics& g,
                                    juce::Rectangle<int> box,
                                    const juce::Image& coverImg,
                                    bool playingIndicator,
                                    bool dropHighlight) const
{
    if (box.getWidth() < 16 || box.getHeight() < 16)
        return;

    g.setColour (dropHighlight ? PinkXP::sel : PinkXP::dark);
    g.fillRect (box);
    const auto inner = box.reduced (2);

    if (coverImg.isValid())
    {
        g.setImageResamplingQuality (pixelCoverFilter_
                                         ? juce::Graphics::lowResamplingQuality
                                         : juce::Graphics::mediumResamplingQuality);
        g.drawImage (coverImg,
                     inner.getX(), inner.getY(), inner.getWidth(), inner.getHeight(),
                     0, 0, coverImg.getWidth(), coverImg.getHeight());
    }
    else
    {
        drawFallbackSynthLogoArt (g, inner);
    }

    if (playingIndicator && inner.getWidth() >= 28)
    {
        g.setColour (PinkXP::dark);
        g.fillRect (inner.getRight() - 8, inner.getBottom() - 8, 7, 7);
        g.setColour (PinkXP::ok);
        g.fillRect (inner.getRight() - 7, inner.getBottom() - 7, 5, 5);
    }
}

void TrackCardModule::drawPeakLedMeter (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        float peakDb,
                                        bool overlayMode) const
{
    if (area.getWidth() < 28 || area.getHeight() < 8)
        return;

    const int ledH = juce::jlimit (6, 10, area.getHeight());
    const juce::Rectangle<int> strip (area.getX(), area.getCentreY() - ledH / 2, area.getWidth(), ledH);
    g.setColour (overlayMode ? juce::Colour (0xff160a14) : PinkXP::dark);
    g.fillRect (strip);
    const auto inner = strip.reduced (1);
    if (inner.getWidth() < 16)
        return;

    constexpr int kSegs = 8;
    const float norm = juce::jlimit (0.0f, 1.0f, (peakDb + 54.0f) / 54.0f);
    const int litCount = juce::roundToInt (norm * (float) kSegs);
    const int gap = 1;
    const int segW = juce::jmax (2, (inner.getWidth() - gap * (kSegs - 1)) / kSegs);

    for (int i = 0; i < kSegs; ++i)
    {
        const int x = inner.getX() + i * (segW + gap);
        const int w = juce::jmin (segW, inner.getRight() - x);
        if (w <= 0) break;

        juce::Colour c = (i >= 7) ? PinkXP::danger
                       : (i >= 5) ? PinkXP::warn
                                  : PinkXP::ok;
        g.setColour (i < litCount ? c : c.withAlpha (0.20f));
        g.fillRect (x, inner.getY(), w, inner.getHeight());
    }
}

void TrackCardModule::drawFooterStamps (juce::Graphics& g,
                                        juce::Rectangle<int> row,
                                        float progress01,
                                        bool activeTransport,
                                        bool overlayMode,
                                        bool compact)
{
    if (row.getWidth() < 60 || row.getHeight() < 12)
        return;

    auto work = row;
    const auto badgeFont = PinkXP::getNoteFont (compact ? 8.5f : 9.0f, juce::Font::bold);
    const int badgeH     = juce::jmin (work.getHeight(), PinkXP::ui (16));

    // 1) 右下角日式合成器硬件丝印：Y2K METER // FREE（默认开启，可自由关闭）
    if (showHardwareBadge_)
    {
        const juce::String hwText ("Y2K METER // FREE");
        const int hwW = measureTagPillWidth (hwText, badgeFont);
        if (work.getWidth() >= hwW + 8)
        {
            hwBadgeRc_ = work.removeFromRight (hwW).withSizeKeepingCentre (hwW, badgeH);
            const auto bg  = overlayMode ? juce::Colour (0xff1a0a16) : PinkXP::dark;
            const auto bdr = PinkXP::sel;
            const auto fg  = juce::Colours::white;
            drawTagPill (g, hwBadgeRc_, hwText, badgeFont, bg, bdr, fg);
            work.removeFromRight (PinkXP::ui (5));
        }
    }

    // 2) 可选 Steam 创意工坊抄作业码：WS #3852817930
    if (showWorkshopBadge_)
    {
        const auto wsId = resolveDisplayWorkshopId();
        if (wsId.isNotEmpty())
        {
            const juce::String wsText = "WS #" + wsId;
            const int wsW = measureTagPillWidth (wsText, badgeFont);
            if (work.getWidth() >= wsW + 8)
            {
                wsBadgeRc_ = work.removeFromRight (wsW).withSizeKeepingCentre (wsW, badgeH);
                const auto bg  = overlayMode ? juce::Colour (0xff261028) : PinkXP::face;
                const auto bdr = overlayMode ? juce::Colour (0xffff7eb8) : PinkXP::dark;
                const auto fg  = overlayMode ? juce::Colour (0xffffc8e8) : PinkXP::ink;
                drawTagPill (g, wsBadgeRc_, wsText, badgeFont, bg, bdr, fg);
                work.removeFromRight (PinkXP::ui (6));
            }
        }
    }

    // 3) 左侧剩余空间绘制硬像素分段节拍/进度条
    if (showTransportBar_ && work.getWidth() >= 32)
    {
        const int barH = juce::jlimit (6, 10, work.getHeight() - 4);
        const juce::Rectangle<int> track (work.getX(), work.getCentreY() - barH / 2, work.getWidth(), barH);
        PinkXP::drawSunken (g, track, overlayMode ? juce::Colour (0xff140914) : PinkXP::content);
        const auto fill = track.reduced (2);
        const int litW  = juce::roundToInt ((float) fill.getWidth() * juce::jlimit (0.0f, 1.0f, progress01));
        if (litW > 0)
        {
            g.setColour (activeTransport ? PinkXP::chartAnchor : PinkXP::shdw);
            for (int x = 0; x < litW; x += 5)
            {
                const int sw = juce::jmin (4, litW - x);
                g.fillRect (fill.getX() + x, fill.getY(), sw, fill.getHeight());
            }
        }
    }
}

void TrackCardModule::paintStudioPlate (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        const HostPlayheadSnapshot& ph,
                                        const y2k::media::SystemMediaSnapshot& mediaSnap,
                                        bool transparentOverlay,
                                        bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    auto work = area;

    // 当卡片被拉高时保持紧凑居中，维持工作室铭牌比例
    const int naturalH = PinkXP::ui (152);
    if (work.getHeight() > naturalH + PinkXP::ui (18))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, greenScreenOverlay);
        work = work.reduced (PinkXP::ui (8), PinkXP::ui (7));
    }

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    // 左侧 1:1 封面 / Logo 槽
    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (200))
    {
        const int maxSide = juce::jmin (PinkXP::ui (124), juce::jmin (work.getHeight(), work.getWidth() / 3));
        const int side    = juce::jlimit (48, juce::jmax (48, maxSide), work.getHeight());
        const auto artRc  = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        drawCoverBox (g, artRc, displayCover, activeTransport, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (10));
    }

    const auto tagFont   = PinkXP::getNoteFont (9.0f,  juce::Font::bold);
    const auto titleFont = PinkXP::getNoteFont (14.5f, juce::Font::bold);
    const auto prodFont  = PinkXP::getNoteFont (10.5f, juce::Font::plain);

    // 顶部遥测标签行：BPM | KEY | BAR 017.2 | Peak LED
    if ((showBpmKey_ || showTransportBar_) && work.getHeight() >= PinkXP::ui (68))
    {
        auto topRow = work.removeFromTop (PinkXP::ui (18));
        work.removeFromTop (PinkXP::ui (4));

        const auto pillBg  = overlayMode ? juce::Colour (0xff221020) : PinkXP::face;
        const auto pillBdr = overlayMode ? PinkXP::pink400           : PinkXP::dark;
        const auto pillFg  = overlayMode ? juce::Colours::white      : PinkXP::ink;

        // 最右侧放紧凑峰值电平 LED 灯（仅空间充足且开启 BPM/Key/Peak）
        if (showBpmKey_ && topRow.getWidth() >= PinkXP::ui (150))
        {
            const auto ledRc = topRow.removeFromRight (PinkXP::ui (54));
            topRow.removeFromRight (PinkXP::ui (5));
            const float peakDb = musicOverrideOn_ ? musicOverridePeakDb_ : livePeakDb_;
            drawPeakLedMeter (g, ledRc, peakDb, overlayMode);
        }

        auto addTag = [&] (const juce::String& txt, bool accent)
        {
            if (txt.isEmpty()) return;
            const int w = measureTagPillWidth (txt, tagFont);
            if (topRow.getWidth() < w) return;
            const auto rc = topRow.removeFromLeft (w).withSizeKeepingCentre (w, PinkXP::ui (16));
            drawTagPill (g, rc, txt, tagFont,
                         accent ? PinkXP::sel    : pillBg,
                         accent ? PinkXP::dark   : pillBdr,
                         accent ? PinkXP::selInk : pillFg);
            topRow.removeFromLeft (PinkXP::ui (4));
        };

        if (showTransportBar_)
            addTag (transportText, ph.valid && ph.isPlaying);
        if (showBpmKey_)
        {
            addTag (bpmText, false);
            addTag (keyText, false);
        }
    }

    // 底部行：进度条 + WS #ID + Y2K METER // FREE 硬件丝印
    const auto footerRc = work.removeFromBottom (PinkXP::ui (20));
    work.removeFromBottom (PinkXP::ui (4));

    // 中部：歌曲名 / 工程名 + 制作人署名（单遍渲染，零 Emoji 糊团）
    const int titleH = juce::jmax (PinkXP::ui (18), work.getHeight() * 58 / 100);
    titleHitRc_    = work.removeFromTop (titleH);
    producerHitRc_ = work;

    const auto titleCol = overlayMode ? juce::Colours::white       : PinkXP::ink;
    const auto prodCol  = overlayMode ? juce::Colour (0xffe8dce8)  : PinkXP::ink.withAlpha (0.78f);

    if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
    {
        g.setFont (titleFont);
        g.setColour (titleCol);
        g.drawText (titleText, titleHitRc_, juce::Justification::centredLeft, true);
    }

    if (! producerHitRc_.isEmpty() && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer))
    {
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        g.setFont (prodFont);
        g.setColour (prodText.isNotEmpty() ? prodCol : prodCol.withAlpha (0.48f));
        g.drawText (showProd, producerHitRc_, juce::Justification::centredLeft, true);
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, false);
}

void TrackCardModule::paintCompactBar (juce::Graphics& g,
                                       juce::Rectangle<int> area,
                                       const HostPlayheadSnapshot& ph,
                                       const y2k::media::SystemMediaSnapshot& mediaSnap,
                                       bool transparentOverlay,
                                       bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    auto work = area;

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, greenScreenOverlay);
        work = work.reduced (PinkXP::ui (6), PinkXP::ui (4));
    }

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    // 底部 16px 紧凑丝印 + 进度条
    const auto footerRc = work.removeFromBottom (PinkXP::ui (16));
    work.removeFromBottom (PinkXP::ui (2));

    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (180))
    {
        const int side = juce::jlimit (PinkXP::ui (22), PinkXP::ui (36), work.getHeight());
        const auto artRc = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        drawCoverBox (g, artRc, displayCover, activeTransport, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (6));
    }

    const auto tagFont   = PinkXP::getNoteFont (8.5f, juce::Font::bold);
    const auto titleFont = PinkXP::getNoteFont (12.0f, juce::Font::bold);
    const auto pillBg    = overlayMode ? juce::Colour (0xff221020) : PinkXP::face;
    const auto pillBdr   = overlayMode ? PinkXP::pink400           : PinkXP::dark;
    const auto pillFg    = overlayMode ? juce::Colours::white      : PinkXP::ink;

    // 右侧放紧凑 BAR / BPM / KEY 标签
    auto addRightTag = [&] (const juce::String& txt, bool accent)
    {
        if (txt.isEmpty()) return;
        const int w = measureTagPillWidth (txt, tagFont);
        if (work.getWidth() < w + PinkXP::ui (80)) return;
        const auto rc = work.removeFromRight (w).withSizeKeepingCentre (w, PinkXP::ui (15));
        drawTagPill (g, rc, txt, tagFont,
                     accent ? PinkXP::sel    : pillBg,
                     accent ? PinkXP::dark   : pillBdr,
                     accent ? PinkXP::selInk : pillFg);
        work.removeFromRight (PinkXP::ui (4));
    };

    if (showBpmKey_)
    {
        addRightTag (keyText, false);
        addRightTag (bpmText, false);
    }
    if (showTransportBar_)
        addRightTag (transportText, ph.valid && ph.isPlaying);

    titleHitRc_ = work;
    const juce::String line = prodText.isNotEmpty()
                                  ? (titleText + juce::String::fromUTF8 (" — ") + prodText)
                                  : titleText;
    if (! isInlineEditingActive())
    {
        g.setFont (titleFont);
        g.setColour (overlayMode ? juce::Colours::white : PinkXP::ink);
        g.drawText (line, titleHitRc_, juce::Justification::centredLeft, true);
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, true);
}
