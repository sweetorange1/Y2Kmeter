#include "source/ui/modules/TrackCardModule.h"

#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#if JUCE_WINDOWS
 #include "source/ui/WinWicImageLoader.h"
#endif

#include <cmath>
#include <cstring>
#include <limits>

namespace
{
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

        // Cascade PNG 128 -> 96 -> 64 -> 48 -> JPEG 96 -> JPEG 64 so NO valid dropped cover
        // can ever silently drop to empty Base64 (<= 96 KB raw / <= 128 KB Base64).
        constexpr size_t kMaxRawBytes = 96u * 1024u;
        static constexpr int kPngSides[] = { 128, 96, 64, 48 };
        for (int side : kPngSides)
        {
            const auto thumb = makeSquareSoftwareCover (src, side);
            juce::MemoryOutputStream mos;
            juce::PNGImageFormat png;
            if (png.writeImageToStream (thumb, mos) && mos.getDataSize() > 0 && mos.getDataSize() <= kMaxRawBytes)
                return juce::Base64::toBase64 (mos.getData(), mos.getDataSize());
        }

        const struct JpegAttempt { int side; float quality; } kJpegAttempts[] = {
            { 96, 0.88f },
            { 64, 0.72f }
        };
        for (const auto& ja : kJpegAttempts)
        {
            const auto thumb = makeSquareSoftwareCover (src, ja.side);
            juce::MemoryOutputStream mos;
            juce::JPEGImageFormat jpg;
            jpg.setQuality (ja.quality);
            if (jpg.writeImageToStream (thumb, mos) && mos.getDataSize() > 0 && mos.getDataSize() <= kMaxRawBytes)
                return juce::Base64::toBase64 (mos.getData(), mos.getDataSize());
        }
        return {};
    }

    juce::Image decodeCoverFromBase64 (const juce::String& b64)
    {
        if (b64.isEmpty() || b64.length() > 163840)
            return {};

        juce::MemoryOutputStream decoded;
        if (! juce::Base64::convertFromBase64 (decoded, b64) || decoded.getDataSize() < 16)
            return {};

        if (! TrackCardModule::validateCoverImageHeaderBytes (decoded.getData(), decoded.getDataSize(), 4096, 2u * 1024u * 1024u))
            return {};

       #if JUCE_WINDOWS
        return y2k::winwic::decodeMemorySafe (decoded.getData(), decoded.getDataSize(), 512);
       #else
        juce::MemoryInputStream mis (decoded.getData(), decoded.getDataSize(), false);
        auto img = juce::ImageFileFormat::loadFrom (mis);
        return img.isValid() ? makeSquareSoftwareCover (img, 128) : juce::Image();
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

    void drawDropLogoPlaceholder (juce::Graphics& g,
                                  juce::Rectangle<int> inner,
                                  bool overlayMode,
                                  bool dropHighlight)
    {
        if (inner.getWidth() < 10 || inner.getHeight() < 10)
            return;

        // 1) 硬朗无渐变底板（深/浅色主题与透明/绿幕覆层均保持高对比）
        const juce::Colour bgCol = overlayMode
                                       ? juce::Colour (0xff150a14)
                                       : PinkXP::content.interpolatedWith (PinkXP::face, 0.35f);
        g.setColour (bgCol);
        g.fillRect (inner);

        const juce::Colour frameCol = dropHighlight
                                          ? PinkXP::sel
                                          : (overlayMode ? PinkXP::sel.withAlpha (0.72f)
                                                         : PinkXP::ink.withAlpha (0.42f));
        const juce::Colour fgCol    = dropHighlight
                                          ? PinkXP::sel
                                          : (overlayMode ? juce::Colour (0xffe8dce8)
                                                         : PinkXP::ink.withAlpha (0.78f));

        // 2) 内圈硬像素虚线框（4px 实 / 3px 空，纯直角零圆角）
        const auto dashRc = inner.reduced (juce::jlimit (3, 6, inner.getWidth() / 16));
        if (dashRc.getWidth() >= 10 && dashRc.getHeight() >= 10)
        {
            g.setColour (frameCol);
            constexpr int kDash = 4;
            constexpr int kStep = 7;
            for (int x = dashRc.getX(); x < dashRc.getRight(); x += kStep)
            {
                const int w = juce::jmin (kDash, dashRc.getRight() - x);
                g.fillRect (x, dashRc.getY(), w, 1);
                g.fillRect (x, dashRc.getBottom() - 1, w, 1);
            }
            for (int y = dashRc.getY(); y < dashRc.getBottom(); y += kStep)
            {
                const int h = juce::jmin (kDash, dashRc.getBottom() - y);
                g.fillRect (dashRc.getX(), y, 1, h);
                g.fillRect (dashRc.getRight() - 1, y, 1, h);
            }
        }

        // 3) 极简对称像素 "+" 图标 + 居中引导文案（拖入封面 / DROP LOGO）
        const bool showLabel = (inner.getWidth() >= 52 && inner.getHeight() >= 52);
        const int plusArm    = showLabel ? juce::jlimit (5, 8, inner.getWidth() / 14)
                                         : juce::jlimit (3, 5, inner.getWidth() / 6);
        const int cx = inner.getCentreX();
        const int cy = showLabel ? (inner.getY() + inner.getHeight() * 38 / 100) : inner.getCentreY();

        g.setColour (fgCol);
        g.fillRect (cx - plusArm, cy - 1, plusArm * 2, 2);
        g.fillRect (cx - 1, cy - plusArm, 2, plusArm * 2);

        if (showLabel)
        {
            const juce::Rectangle<int> lblRc (dashRc.getX() + 2, cy + plusArm + 5,
                                              juce::jmax (16, dashRc.getWidth() - 4),
                                              juce::jmax (14, dashRc.getBottom() - (cy + plusArm + 7)));
            g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
            g.setColour (fgCol);
            g.drawText (y2k::tr ("DROP LOGO"), lblRc, juce::Justification::centred, true);
        }
    }

    int measureTagPillWidth (const juce::String& text, const juce::Font& font, int padPx = -1)
    {
        const int pad = (padPx >= 0) ? padPx : PinkXP::ui (10);
        const int tw  = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, text));
        return juce::jmax (PinkXP::ui (28), tw + pad);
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

bool TrackCardModule::validateCoverImageHeaderBytes (const void* data,
                                                     size_t sizeBytes,
                                                     int maxDimension,
                                                     size_t maxFileBytes) noexcept
{
    if (data == nullptr || sizeBytes < 12 || sizeBytes > maxFileBytes || maxDimension <= 0)
        return false;

    const auto* b = static_cast<const uint8_t*> (data);
    const auto rdBE16 = [b] (size_t o) noexcept -> uint16_t
    {
        return (uint16_t) (((uint16_t) b[o] << 8) | (uint16_t) b[o + 1]);
    };
    const auto rdBE32 = [b] (size_t o) noexcept -> uint32_t
    {
        return ((uint32_t) b[o] << 24) | ((uint32_t) b[o + 1] << 16)
             | ((uint32_t) b[o + 2] << 8) | (uint32_t) b[o + 3];
    };
    const auto rdLE16 = [b] (size_t o) noexcept -> uint16_t
    {
        return (uint16_t) ((uint16_t) b[o] | ((uint16_t) b[o + 1] << 8));
    };
    const auto rdLE32 = [b] (size_t o) noexcept -> uint32_t
    {
        return (uint32_t) b[o] | ((uint32_t) b[o + 1] << 8)
             | ((uint32_t) b[o + 2] << 16) | ((uint32_t) b[o + 3] << 24);
    };
    const auto dimsOk = [maxDimension] (uint32_t w, uint32_t h) noexcept -> bool
    {
        return w >= 1u && h >= 1u
            && w <= (uint32_t) maxDimension
            && h <= (uint32_t) maxDimension;
    };

    // 1) PNG: 8-byte signature + IHDR width/height
    static constexpr uint8_t kPngSig[8] = { 0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au };
    if (sizeBytes >= 24 && std::memcmp (b, kPngSig, 8) == 0
        && b[12] == 'I' && b[13] == 'H' && b[14] == 'D' && b[15] == 'R')
    {
        return dimsOk (rdBE32 (16), rdBE32 (20));
    }

    // 2) GIF87a / GIF89a
    if (sizeBytes >= 10 && std::memcmp (b, "GIF8", 4) == 0 && (b[4] == '7' || b[4] == '9') && b[5] == 'a')
        return dimsOk (rdLE16 (6), rdLE16 (8));

    // 3) BMP
    if (sizeBytes >= 26 && b[0] == 'B' && b[1] == 'M')
    {
        const uint32_t dibSize = rdLE32 (14);
        if (dibSize == 12u)
            return dimsOk (rdLE16 (18), rdLE16 (20));
        if (dibSize >= 40u)
        {
            const int32_t sw = static_cast<int32_t> (rdLE32 (18));
            const int32_t sh = static_cast<int32_t> (rdLE32 (22));
            if (sw <= 0 || sh == 0 || sh == std::numeric_limits<int32_t>::min())
                return false;
            return dimsOk (static_cast<uint32_t> (sw), static_cast<uint32_t> (sh < 0 ? -sh : sh));
        }
        return false;
    }

    // 4) JPEG: scan SOF segments bounded to 256 markers (O(1) memory, zero decompression)
    if (b[0] == 0xFFu && b[1] == 0xD8u)
    {
        size_t pos = 2;
        for (int seg = 0; seg < 256 && pos + 2 <= sizeBytes; ++seg)
        {
            while (pos < sizeBytes && b[pos] != 0xFFu)
                ++pos;
            while (pos < sizeBytes && b[pos] == 0xFFu)
                ++pos;
            if (pos >= sizeBytes)
                return false;

            const uint8_t marker = b[pos++];
            if (marker == 0xD9u || marker == 0xDAu)
                break;
            if (marker == 0x01u || (marker >= 0xD0u && marker <= 0xD7u))
                continue;

            if (pos + 2 > sizeBytes)
                return false;
            const uint16_t segLen = rdBE16 (pos);
            if (segLen < 2u || pos + segLen > sizeBytes)
                return false;

            const bool isSof = (marker >= 0xC0u && marker <= 0xC3u)
                            || (marker >= 0xC5u && marker <= 0xC7u)
                            || (marker >= 0xC9u && marker <= 0xCBu)
                            || (marker >= 0xCDu && marker <= 0xCFu);
            if (isSof)
            {
                if (segLen < 7u)
                    return false;
                const uint32_t h = rdBE16 (pos + 3);
                const uint32_t w = rdBE16 (pos + 5);
                return dimsOk (w, h);
            }
            pos += segLen;
        }
        return false;
    }

    // 5) WebP (VP8X / VP8L / VP8 )
    if (sizeBytes >= 30 && std::memcmp (b, "RIFF", 4) == 0 && std::memcmp (b + 8, "WEBP", 4) == 0)
    {
        if (std::memcmp (b + 12, "VP8X", 4) == 0)
        {
            const uint32_t w = 1u + ((uint32_t) b[24] | ((uint32_t) b[25] << 8) | ((uint32_t) b[26] << 16));
            const uint32_t h = 1u + ((uint32_t) b[27] | ((uint32_t) b[28] << 8) | ((uint32_t) b[29] << 16));
            return dimsOk (w, h);
        }
        if (std::memcmp (b + 12, "VP8L", 4) == 0 && b[20] == 0x2Fu)
        {
            const uint32_t bits = rdLE32 (21);
            const uint32_t w = (bits & 0x3FFFu) + 1u;
            const uint32_t h = ((bits >> 14) & 0x3FFFu) + 1u;
            return dimsOk (w, h);
        }
        if (std::memcmp (b + 12, "VP8 ", 4) == 0 && b[23] == 0x9Du && b[24] == 0x01u && b[25] == 0x2Au)
        {
            return dimsOk (rdLE16 (26) & 0x3FFFu, rdLE16 (28) & 0x3FFFu);
        }
        return false;
    }

    return false;
}

TrackCardModule::PlayheadVisualKey TrackCardModule::computePlayheadVisualKey (const HostPlayheadSnapshot& ph)
{
    PlayheadVisualKey key;
    key.valid     = ph.valid;
    key.isPlaying = ph.isPlaying;
    if (ph.valid)
    {
        if (ph.bpm > 10.0 && ph.bpm < 400.0)
            key.roundedBpm = (int) std::lround (ph.bpm);
        float prog = 0.0f;
        key.barText      = formatBarBeatText (ph, &prog);
        key.progressStep = juce::roundToInt (prog * 100.0f);
    }
    return key;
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
    setDefaultSize (420, 152);
    setMinSize (260, 70);

    fromWorkshopApply_ = y2k::ui::ModuleStickyBackup::isWorkshopApplyActive();
    if (! y2k::ui::ModuleStickyBackup::isSuppressed())
    {
        stickyRegistered_ = true;
        const bool isPrimary = y2k::ui::ModuleStickyBackup::registerTrackCard (this);
        if (isPrimary && ! fromWorkshopApply_)
            tryRestoreStickyBackup();
    }

    updateSubscriptions();
}

TrackCardModule::~TrackCardModule()
{
    stopTimer();
    // Commit any active inline edit directly to sticky backup before unregistering (no UI callbacks in dtor!)
    commitInlineEdit (true, /*fromDestructor=*/true);

    // Pre-existing primary card seed-on-delete safety: if user loaded a card from Y2Kmeter.settings
    // and deleted it before making a new edit, seed sticky backup once (never overwrite an existing backup
    // and never save Workshop cards!).
    if (stickyRegistered_
        && ! fromWorkshopApply_
        && ! y2k::ui::ModuleStickyBackup::isSuppressed()
        && ! y2k::ui::ModuleStickyBackup::isWriteSuppressed()
        && ! y2k::ui::ModuleStickyBackup::isWorkshopApplyActive()
        && y2k::ui::ModuleStickyBackup::isPrimaryTrackCard (this)
        && ! y2k::ui::ModuleStickyBackup::hasSavedTrackCard()
        && hasNonDefaultContentForStickySeed())
    {
        saveStickyBackupIfPrimary();
    }

    if (stickyRegistered_)
    {
        y2k::ui::ModuleStickyBackup::unregisterTrackCard (this);
        stickyRegistered_ = false;
    }
    if (frameListenerAttached_)
    {
        hub_.removeFrameListener (this);
        frameListenerAttached_ = false;
    }
    mediaSub_.reset();
}

bool TrackCardModule::hasNonDefaultContentForStickySeed() const noexcept
{
    return (trackTitle_ != "UNTITLED PROJECT")
        || (producerCredit_ != "PROD. BY @Y2K")
        || customBpm_.isNotEmpty()
        || customKey_.isNotEmpty()
        || cachedCoverPngB64_.isNotEmpty()
        || (style_ != Style::studioPlate)
        || (! showBpmKey_)
        || (! showTransportBar_)
        || (! showCoverSlot_)
        || pixelCoverFilter_
        || followSystem_;
}

void TrackCardModule::tryRestoreStickyBackup()
{
    y2k::ui::ModuleStickyBackup::TrackCardData data;
    if (! y2k::ui::ModuleStickyBackup::loadTrackCard (data) || ! data.valid)
        return;

    const bool prevSuppress = suppressStickySave_;
    suppressStickySave_ = true;

    style_            = static_cast<Style> (juce::jlimit (0, 1, data.style));
    trackTitle_       = data.trackTitle.substring (0, 80);
    producerCredit_   = data.producerCredit.substring (0, 60);
    customBpm_        = data.customBpm.trim().substring (0, 16);
    customKey_        = data.customKey.trim().substring (0, 16);
    showBpmKey_       = data.showBpmKey;
    showTransportBar_ = data.showTransportBar;
    showCoverSlot_    = data.showCoverSlot;
    pixelCoverFilter_ = data.pixelCoverFilter;
    followSystem_     = (! isPluginHost_) && data.followSystem;

    customCoverSrc_     = {};
    customCoverDisplay_ = {};
    cachedCoverPngB64_.clear();
    if (data.coverArtPngB64.isNotEmpty())
    {
        auto decoded = decodeCoverFromBase64 (data.coverArtPngB64);
        if (decoded.isValid())
        {
            customCoverSrc_       = makeSquareSoftwareCover (decoded, 128);
            customCoverPixelFlag_ = ! pixelCoverFilter_;
            cachedCoverPngB64_    = data.coverArtPngB64;
            rebuildCachedCoversIfNeeded (latestMediaSnap_);
        }
    }

    suppressStickySave_ = prevSuppress;
}

void TrackCardModule::saveStickyBackupIfPrimary() const
{
    if (! stickyRegistered_
        || suppressStickySave_
        || y2k::ui::ModuleStickyBackup::isSuppressed()
        || y2k::ui::ModuleStickyBackup::isWriteSuppressed()
        || y2k::ui::ModuleStickyBackup::isWorkshopApplyActive()
        || ! y2k::ui::ModuleStickyBackup::isPrimaryTrackCard (this))
    {
        return;
    }

    y2k::ui::ModuleStickyBackup::TrackCardData data;
    data.valid            = true;
    data.trackTitle       = trackTitle_;
    data.producerCredit   = producerCredit_;
    data.customBpm        = customBpm_;
    data.customKey        = customKey_;
    data.style            = (int) style_;
    data.showBpmKey       = showBpmKey_;
    data.showTransportBar = showTransportBar_;
    data.showCoverSlot    = showCoverSlot_;
    data.pixelCoverFilter = pixelCoverFilter_;
    data.followSystem     = followSystem_;
    data.coverArtPngB64   = cachedCoverPngB64_;
    y2k::ui::ModuleStickyBackup::saveTrackCard (data);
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

    const bool wantFrame = active && showBpmKey_;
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

    const bool wantMedia       = active && ! isPluginHost_ && followSystem_;
    const bool wantPluginTimer = active && isPluginHost_ && (showTransportBar_ || showBpmKey_);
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
        if (wantPluginTimer)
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

bool TrackCardModule::pollPlayheadChangeForTest()
{
    if (! isPluginHost_)
        return false;
    const auto ph = playheadOverrideOn_ ? playheadOverride_
                                        : (playheadProvider ? playheadProvider() : HostPlayheadSnapshot {});
    const auto key = computePlayheadVisualKey (ph);
    if (key != lastPaintedPlayheadKey_)
    {
        lastPaintedPlayheadKey_ = key;
        return true;
    }
    return false;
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
        if (next.serial != latestMediaSnap_.serial)
        {
            latestMediaSnap_ = next;
            rebuildCachedCoversIfNeeded (latestMediaSnap_);
            dirty = true;
        }
    }

    // VST3/AU：同时捕获播放推进、停止态回拖时间线（BAR 跳转）与停止态改 BPM，稳定不变时跳过多余重绘
    if (isPluginHost_ && (showTransportBar_ || showBpmKey_))
    {
        if (pollPlayheadChangeForTest())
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
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setTrackTitle (const juce::String& title)
{
    const auto trimmed = title.substring (0, 80);
    if (trackTitle_ == trimmed) return;
    trackTitle_ = trimmed;
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setProducerCredit (const juce::String& credit)
{
    const auto trimmed = credit.substring (0, 60);
    if (producerCredit_ == trimmed) return;
    producerCredit_ = trimmed;
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setCustomBpm (const juce::String& bpmText)
{
    const auto clean = bpmText.trim().substring (0, 16);
    if (customBpm_ == clean) return;
    customBpm_ = clean;
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setCustomKey (const juce::String& keyText)
{
    const auto clean = keyText.trim().substring (0, 16);
    if (customKey_ == clean) return;
    customKey_ = clean;
    saveStickyBackupIfPrimary();
    repaint();
}

juce::String TrackCardModule::resolveDisplayBpmTextForTest() const
{
    const auto ph = isPluginHost_
                        ? (playheadOverrideOn_ ? playheadOverride_
                                               : (playheadProvider ? playheadProvider() : HostPlayheadSnapshot {}))
                        : HostPlayheadSnapshot {};
    juce::String t, p, bpm, key, tr;
    float prog = 0.0f;
    bool act = false;
    resolveLiveDisplayStrings (ph, latestMediaSnap_, t, p, bpm, key, tr, prog, act);
    return bpm;
}

juce::String TrackCardModule::resolveDisplayKeyTextForTest() const
{
    const auto ph = isPluginHost_
                        ? (playheadOverrideOn_ ? playheadOverride_
                                               : (playheadProvider ? playheadProvider() : HostPlayheadSnapshot {}))
                        : HostPlayheadSnapshot {};
    juce::String t, p, bpm, key, tr;
    float prog = 0.0f;
    bool act = false;
    resolveLiveDisplayStrings (ph, latestMediaSnap_, t, p, bpm, key, tr, prog, act);
    return key;
}

void TrackCardModule::setFollowSystemEnabled (bool enabled)
{
    const bool eff = (! isPluginHost_) && enabled;
    if (followSystem_ == eff) return;
    followSystem_ = eff;
    updateSubscriptions();
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setShowBpmKeyEnabled (bool enabled)
{
    if (showBpmKey_ == enabled) return;
    showBpmKey_ = enabled;
    updateSubscriptions();
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setShowTransportBarEnabled (bool enabled)
{
    if (showTransportBar_ == enabled) return;
    showTransportBar_ = enabled;
    updateSubscriptions();
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setShowCoverSlotEnabled (bool enabled)
{
    if (showCoverSlot_ == enabled) return;
    showCoverSlot_ = enabled;
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setPixelCoverFilterEnabled (bool enabled)
{
    if (pixelCoverFilter_ == enabled) return;
    pixelCoverFilter_ = enabled;
    customCoverPixelFlag_ = ! enabled;
    cachedMediaArtGen_    = 0;
    saveStickyBackupIfPrimary();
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
    saveStickyBackupIfPrimary();
    if (isControlPanelOpen())
        refreshControlPanel();
    repaint();
    return customCoverSrc_.isValid();
}

bool TrackCardModule::loadCustomCoverFromFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;

    const auto fileSize = file.getSize();
    if (fileSize <= 0 || fileSize > (juce::int64) (8u * 1024u * 1024u))
        return false;

    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb) || mb.getSize() < 12)
        return false;

    if (! validateCoverImageHeaderBytes (mb.getData(), mb.getSize(), 4096, 8u * 1024u * 1024u))
        return false;

   #if JUCE_WINDOWS
    auto img = y2k::winwic::decodeMemorySafe (mb.getData(), mb.getSize(), 4096);
   #else
    auto raw = juce::ImageFileFormat::loadFrom (mb.getData(), mb.getSize());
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
    saveStickyBackupIfPrimary();
    if (isControlPanelOpen())
        refreshControlPanel();
    repaint();
}

void TrackCardModule::setPlayheadOverrideForTest (bool enabled, const HostPlayheadSnapshot& snap)
{
    playheadOverrideOn_ = enabled;
    playheadOverride_   = snap;
    repaint();
}

void TrackCardModule::setPeakDbOverrideForTest (bool enabled, float peakDb)
{
    peakOverrideOn_ = enabled;
    peakOverrideDb_ = peakDb;
    repaint();
}

juce::ValueTree TrackCardModule::saveModuleSpecificState() const
{
    juce::ValueTree t ("state");
    t.setProperty ("style",             (int) style_,       nullptr);
    t.setProperty ("trackTitle",        trackTitle_,        nullptr);
    t.setProperty ("producerCredit",    producerCredit_,    nullptr);
    t.setProperty ("customBpm",         customBpm_,         nullptr);
    t.setProperty ("customKey",         customKey_,         nullptr);
    t.setProperty ("showBpmKey",        showBpmKey_,        nullptr);
    t.setProperty ("showTransportBar",  showTransportBar_,  nullptr);
    t.setProperty ("showCoverSlot",     showCoverSlot_,     nullptr);
    t.setProperty ("pixelCoverFilter",  pixelCoverFilter_,  nullptr);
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

    const bool prevSuppress = suppressStickySave_;
    suppressStickySave_ = true;

    const int rawStyle = juce::jlimit (0, 1, (int) state.getProperty ("style", (int) Style::studioPlate));
    style_             = static_cast<Style> (rawStyle);
    trackTitle_        = state.getProperty ("trackTitle",       "UNTITLED PROJECT").toString().substring (0, 80);
    producerCredit_    = state.getProperty ("producerCredit",   "PROD. BY @Y2K").toString().substring (0, 60);
    customBpm_         = state.getProperty ("customBpm",        "").toString().trim().substring (0, 16);
    customKey_         = state.getProperty ("customKey",        "").toString().trim().substring (0, 16);
    showBpmKey_        = (bool) state.getProperty ("showBpmKey",        true);
    showTransportBar_  = (bool) state.getProperty ("showTransportBar",  true);
    showCoverSlot_     = (bool) state.getProperty ("showCoverSlot",     true);
    pixelCoverFilter_  = (bool) state.getProperty ("pixelCoverFilter",  false);
    followSystem_      = (! isPluginHost_) && (bool) state.getProperty ("followSystem", false);

    customCoverSrc_     = {};
    customCoverDisplay_ = {};
    cachedCoverPngB64_.clear();
    const auto b64 = state.getProperty ("coverArtPngB64", "").toString();
    if (b64.isNotEmpty())
    {
        auto decoded = decodeCoverFromBase64 (b64);
        if (decoded.isValid())
        {
            customCoverSrc_       = makeSquareSoftwareCover (decoded, 128);
            customCoverPixelFlag_ = ! pixelCoverFilter_;
            cachedCoverPngB64_    = b64;
            rebuildCachedCoversIfNeeded (latestMediaSnap_);
        }
    }

    suppressStickySave_ = prevSuppress;
    updateSubscriptions();
    repaint();
}

void TrackCardModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    // 默认首页签「Card / 铭牌」直达编辑字段（Standalone 零 DAW 冗余提示，VST3/AU 保留 DAW BPM 跟随提示）
    out.push_back (ParamDef::text ("trackTitle", "Track / Project",
                                   "UNTITLED PROJECT", 80,
                                   "Track or DAW project title displayed on the card (double-click card to edit inline).")
                       .in ("Card"));
    out.push_back (ParamDef::text ("producerCredit", "Producer Credit",
                                   "PROD. BY @YOURNAME", 60,
                                   "Artist or producer credit line shown beneath the title.")
                       .in ("Card"));
    out.push_back (ParamDef::text ("customBpm", "BPM",
                                   isPluginHost_ ? "e.g. 142 (empty = DAW)" : "e.g. 128", 16,
                                   isPluginHost_
                                       ? "Manual BPM displayed on the card (leave empty to follow DAW host BPM; double-click BPM pill to edit inline)."
                                       : "Manual BPM displayed on the card (leave empty to hide; double-click BPM pill to edit inline).")
                       .in ("Card"));
    out.push_back (ParamDef::text ("customKey", "Key",
                                   "e.g. Am", 16,
                                   "Manual musical key displayed on the card (leave empty to hide; double-click Key pill to edit inline).")
                       .in ("Card"));
    if (! isPluginHost_)
    {
        out.push_back (ParamDef::toggle ("followSystem", "Follow System Playing",
                                         "Sync title, artist and cover art from active system player / Winamp.")
                           .in ("Card"));
    }

    out.push_back (ParamDef::choice ("style", "Layout style",
                                     { "Studio Plate", "Compact Bar" },
                                     "Choose between full Studio Plate (with cover slot & hardware strip) or slim Compact Bar.")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("showBpmKey", "Show BPM / Key / Peak",
                                     "Display BPM, musical key and peak level LEDs.")
                       .in ("Display"));
    if (isPluginHost_)
    {
        out.push_back (ParamDef::toggle ("showTransportBar", "Show BAR / Progress",
                                         "Display DAW BAR counter (e.g. BAR 017.2) and bar progress strip.")
                           .in ("Display"));
    }
    out.push_back (ParamDef::toggle ("showCoverSlot", "Show cover / logo",
                                     "Show the 1:1 cover / producer logo slot (drop any PNG/JPG onto the card).")
                       .in ("Display"));
    out.push_back (ParamDef::toggle ("pixelCoverFilter", "Pixel cover filter",
                                     "Quantize dropped or synced cover art into crisp retro pixel art.")
                       .in ("Display")
                       .when ([this] { return showCoverSlot_; }));
    out.push_back (ParamDef::choice ("clearCover", "Reset Cover Art",
                                     { "Reset" },
                                     "Clear custom dropped cover art and return to the drop-zone placeholder.")
                       .in ("Display")
                       .when ([this] { return showCoverSlot_ && hasCustomCoverImage(); }));
}

double TrackCardModule::getParamValue (const juce::String& id) const
{
    if (id == "style")             return (double) (int) style_;
    if (id == "showBpmKey")        return showBpmKey_        ? 1.0 : 0.0;
    if (id == "showTransportBar")  return (isPluginHost_ && showTransportBar_) ? 1.0 : 0.0;
    if (id == "showCoverSlot")     return showCoverSlot_     ? 1.0 : 0.0;
    if (id == "pixelCoverFilter")  return pixelCoverFilter_  ? 1.0 : 0.0;
    if (id == "clearCover")        return -1.0;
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
    else if (id == "clearCover")
        clearCustomCoverImage();
    else if (id == "followSystem")
        setFollowSystemEnabled (v >= 0.5);
}

juce::String TrackCardModule::getParamText (const juce::String& id) const
{
    if (id == "trackTitle")       return trackTitle_;
    if (id == "producerCredit")   return producerCredit_;
    if (id == "customBpm")        return customBpm_;
    if (id == "customKey")        return customKey_;
    return {};
}

void TrackCardModule::setParamText (const juce::String& id, const juce::String& text)
{
    if (id == "trackTitle")
        setTrackTitle (text);
    else if (id == "producerCredit")
        setProducerCredit (text);
    else if (id == "customBpm")
        setCustomBpm (text);
    else if (id == "customKey")
        setCustomKey (text);
}

ModulePanel::HoverHelp TrackCardModule::getHoverHelp (juce::Point<int> localPos) const
{
    if (! coverHitRc_.isEmpty() && coverHitRc_.contains (localPos))
        return { y2k::help::make (y2k::tr ("Album Cover / Logo Slot"),
                                  y2k::tr ("Drag and drop any PNG / JPG image here to set your custom cover or producer logo (clear anytime in the gear drawer).")), false };
    if (! bpmHitRc_.isEmpty() && bpmHitRc_.contains (localPos))
        return { y2k::help::make (y2k::tr ("BPM"),
                                  y2k::tr (isPluginHost_
                                               ? "Double-click to type BPM manually (Enter to save, Esc to cancel, empty to follow DAW)."
                                               : "Double-click to type BPM manually (Enter to save, Esc to cancel, leave empty to hide).")), false };
    if (! keyHitRc_.isEmpty() && keyHitRc_.contains (localPos))
        return { y2k::help::make (y2k::tr ("Key"),
                                  y2k::tr ("Double-click to type musical key manually (e.g. C#m; leave empty to hide).")), false };
    if (! titleHitRc_.isEmpty() && titleHitRc_.contains (localPos))
        return { y2k::help::make (y2k::tr ("Track / Project"),
                                  y2k::tr ("Double-click to edit the track or project title inline (Enter to save, Esc to cancel).")), false };
    if (! producerHitRc_.isEmpty() && producerHitRc_.contains (localPos))
        return { y2k::help::make (y2k::tr ("Producer Credit"),
                                  y2k::tr ("Double-click to edit your producer credit inline (e.g. PROD. BY @yourname).")), false };
    return ModulePanel::getHoverHelp (localPos);
}

void TrackCardModule::mouseEnter (const juce::MouseEvent& e)
{
    ModulePanel::mouseEnter (e);
    if (! cardHovered_)
    {
        cardHovered_ = true;
        repaint();
    }
}

void TrackCardModule::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    if (cardHovered_)
    {
        cardHovered_ = false;
        repaint();
    }
}

void TrackCardModule::mouseDown (const juce::MouseEvent& e)
{
    if (isInlineEditingActive() && inlineEditor_ != nullptr
        && ! inlineEditor_->getBounds().contains (e.getPosition()))
    {
        commitInlineEdit (true);
    }
    ModulePanel::mouseDown (e);
}

// ==========================================================
// 双击内联编辑（严控焦点释放，绝不劫持 DAW 空格走带）
// ==========================================================
void TrackCardModule::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto pos = e.getPosition();
    if (! bpmHitRc_.isEmpty() && bpmHitRc_.contains (pos))
    {
        beginInlineEdit (InlineEditField::bpm, bpmHitRc_);
        return;
    }
    if (! keyHitRc_.isEmpty() && keyHitRc_.contains (pos))
    {
        beginInlineEdit (InlineEditField::key, keyHitRc_);
        return;
    }

    const bool hitTitle    = ! titleHitRc_.isEmpty() && titleHitRc_.contains (pos);
    const bool hitProducer = ! producerHitRc_.isEmpty() && producerHitRc_.contains (pos);
    if (hitTitle || hitProducer)
    {
        // Standalone 下若正处于「跟随系统正在播放」，双击进入手动编辑时：
        // 自动预填当前正在显示的实时歌名/歌手并切回手动模式，避免改完看不见生效。
        if (! isPluginHost_ && followSystem_)
        {
            latestMediaSnap_ = y2k::media::SystemMediaService::getInstance().getSnapshot();
            if (latestMediaSnap_.active && latestMediaSnap_.title.isNotEmpty())
            {
                trackTitle_ = latestMediaSnap_.title.substring (0, 80);
                if (latestMediaSnap_.artist.isNotEmpty())
                    producerCredit_ = latestMediaSnap_.artist.substring (0, 60);
            }
            setFollowSystemEnabled (false);
            refreshControlPanel();
        }

        beginInlineEdit (hitTitle ? InlineEditField::title : InlineEditField::producer,
                         hitTitle ? titleHitRc_ : producerHitRc_);
        return;
    }
    ModulePanel::mouseDoubleClick (e);
}

void TrackCardModule::beginInlineEdit (InlineEditField field, juce::Rectangle<int> bounds)
{
    commitInlineEdit (true);
    if (field == InlineEditField::none || bounds.getWidth() < 20 || bounds.getHeight() < 12)
        return;

    const bool isTagField = (field == InlineEditField::bpm || field == InlineEditField::key);
    inlineField_  = field;
    inlineEditor_ = std::make_unique<juce::TextEditor>();
    inlineEditor_->setMultiLine (false);
    inlineEditor_->setReturnKeyStartsNewLine (false);
    inlineEditor_->setInputRestrictions (isTagField ? 16 : (field == InlineEditField::title ? 80 : 60));
    inlineEditor_->setFont (PinkXP::getNoteFont (isTagField ? 9.5f : (field == InlineEditField::title ? 13.0f : 10.5f),
                                                 (field == InlineEditField::title || isTagField) ? juce::Font::bold : juce::Font::plain));
    inlineEditor_->setColour (juce::TextEditor::backgroundColourId,     PinkXP::content);
    inlineEditor_->setColour (juce::TextEditor::textColourId,           PinkXP::ink);
    inlineEditor_->setColour (juce::TextEditor::outlineColourId,        PinkXP::sel);
    inlineEditor_->setColour (juce::TextEditor::focusedOutlineColourId, PinkXP::sel);
    inlineEditor_->setColour (juce::CaretComponent::caretColourId,      PinkXP::sel);

    juce::String initText;
    if (field == InlineEditField::title)         initText = trackTitle_;
    else if (field == InlineEditField::producer) initText = producerCredit_;
    else if (field == InlineEditField::bpm)      initText = customBpm_;
    else if (field == InlineEditField::key)      initText = customKey_;
    inlineOriginalText_ = initText;
    inlineEditor_->setText (initText, false);
    inlineEditor_->selectAll();

    inlineEditor_->onTextChange = [this]
    {
        if (inlineEditor_ == nullptr || inlineField_ == InlineEditField::none)
            return;
        applyInlineFieldValue (inlineField_, inlineEditor_->getText(), /*isFinalCommit=*/false);
    };
    inlineEditor_->onReturnKey = [this] { commitInlineEdit (true); };
    inlineEditor_->onEscapeKey = [this] { commitInlineEdit (false); };
    inlineEditor_->onFocusLost = [this] { commitInlineEdit (true); };

    auto editBounds = bounds.expanded (2, 1);
    if (isTagField)
    {
        const int minW = PinkXP::ui (64);
        const int minH = PinkXP::ui (18);
        if (editBounds.getWidth() < minW)
            editBounds.setWidth (minW);
        if (editBounds.getHeight() < minH)
            editBounds = editBounds.withSizeKeepingCentre (editBounds.getWidth(), minH);
        const auto lim = getLocalBounds().reduced (4);
        if (editBounds.getRight() > lim.getRight())
            editBounds.setX (juce::jmax (lim.getX(), lim.getRight() - editBounds.getWidth()));
    }

    addAndMakeVisible (*inlineEditor_);
    inlineEditor_->setBounds (editBounds);
    inlineEditor_->grabKeyboardFocus();
}

void TrackCardModule::applyInlineFieldValue (InlineEditField field, const juce::String& val, bool isFinalCommit)
{
    const auto trimmed = val.trim();
    if (field == InlineEditField::title)
        setTrackTitle (isFinalCommit ? (trimmed.isNotEmpty() ? trimmed : "UNTITLED PROJECT") : val);
    else if (field == InlineEditField::producer)
        setProducerCredit (isFinalCommit ? trimmed : val);
    else if (field == InlineEditField::bpm)
        setCustomBpm (trimmed);
    else if (field == InlineEditField::key)
        setCustomKey (trimmed);
}

void TrackCardModule::beginInlineEditForTest (int fieldIndex)
{
    const auto field = static_cast<InlineEditField> (juce::jlimit (1, 4, fieldIndex));
    juce::Rectangle<int> rc (12, 12, 160, 24);
    if (field == InlineEditField::title && ! titleHitRc_.isEmpty())       rc = titleHitRc_;
    else if (field == InlineEditField::producer && ! producerHitRc_.isEmpty()) rc = producerHitRc_;
    else if (field == InlineEditField::bpm && ! bpmHitRc_.isEmpty())      rc = bpmHitRc_;
    else if (field == InlineEditField::key && ! keyHitRc_.isEmpty())      rc = keyHitRc_;
    beginInlineEdit (field, rc);
}

void TrackCardModule::typeInlineTextForTest (const juce::String& txt)
{
    if (inlineEditor_ != nullptr)
        inlineEditor_->setText (txt, true);
}

void TrackCardModule::pressEscapeInlineForTest()
{
    commitInlineEdit (false);
}

void TrackCardModule::commitInlineEdit (bool saveChanges, bool fromDestructor)
{
    if (inlineEditor_ == nullptr)
    {
        inlineField_ = InlineEditField::none;
        return;
    }

    auto ed = std::move (inlineEditor_);
    const auto field     = inlineField_;
    const auto origText  = inlineOriginalText_;
    inlineField_         = InlineEditField::none;
    inlineOriginalText_.clear();

    ed->onTextChange = nullptr;
    ed->onReturnKey  = nullptr;
    ed->onEscapeKey  = nullptr;
    ed->onFocusLost  = nullptr;

    const juce::String nextVal = ed->getText().trim();
    if (! fromDestructor)
        ed->giveAwayKeyboardFocus();
    removeChildComponent (ed.get());

    if (saveChanges)
    {
        applyInlineFieldValue (field, nextVal, /*isFinalCommit=*/true);
        if (! fromDestructor)
        {
            refreshControlPanel();
            if (onParamChangedByUser)
                onParamChangedByUser (*this);
        }
    }
    else
    {
        // Escape: revert any live-typed changes back to original value & sticky backup cleanly
        applyInlineFieldValue (field, origText, /*isFinalCommit=*/false);
    }

    if (! fromDestructor)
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

    // Manual-First BPM 优先级：
    //   1) 用户手填 customBpm_ (非空)
    //   2) VST3/AU 模式下，留空则自动回退 DAW 宿主 Playhead BPM
    //   3) Standalone 模式下留空直接隐藏（绝不跑自动识别）
    const auto manualBpm = customBpm_.trim();
    if (manualBpm.isNotEmpty())
    {
        outBpmText = manualBpm.endsWithIgnoreCase ("bpm")
                         ? manualBpm.toUpperCase()
                         : (manualBpm + " BPM");
    }
    else if (isPluginHost_ && ph.valid && ph.bpm > 10.0 && ph.bpm < 400.0)
    {
        outBpmText = juce::String ((int) std::lround (ph.bpm)) + " BPM";
    }

    // Key 严格纯手动（留空隐藏，悬停可双击填写）
    const auto manualKey = customKey_.trim();
    if (manualKey.isNotEmpty())
        outKeyText = manualKey;

    // 走带小节号与进度条：仅 VST3/AU 保留 DAW BAR 017.2 与小节进度；Standalone 彻底移除！
    outProgress01      = 0.0f;
    outActiveTransport = false;
    outTransportText.clear();

    if (isPluginHost_)
    {
        if (ph.valid)
        {
            outTransportText   = formatBarBeatText (ph, &outProgress01);
            outActiveTransport = ph.isPlaying;
        }
        else
        {
            outTransportText   = "STANDBY";
            outProgress01      = 0.0f;
            outActiveTransport = false;
        }
    }
    else if (useMedia)
    {
        outActiveTransport = mediaSnap.playing;
    }
}

void TrackCardModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    if (contentBounds.isEmpty())
        return;

    const auto ph = isPluginHost_
                        ? (playheadOverrideOn_
                               ? playheadOverride_
                               : (playheadProvider ? playheadProvider() : HostPlayheadSnapshot {}))
                        : HostPlayheadSnapshot {};
    if (isPluginHost_)
        lastPaintedPlayheadKey_ = computePlayheadVisualKey (ph);

    if (! isPluginHost_ && followSystem_)
        latestMediaSnap_ = y2k::media::SystemMediaService::getInstance().getSnapshot();
    rebuildCachedCoversIfNeeded (latestMediaSnap_);

    coverHitRc_     = {};
    titleHitRc_     = {};
    producerHitRc_  = {};
    bpmHitRc_       = {};
    keyHitRc_       = {};
    hwBadgeRc_      = {};
    transportTagRc_ = {};
    progressBarRc_  = {};
    lastHwBadgeText_.clear();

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
                                    bool overlayMode,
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
        drawDropLogoPlaceholder (g, inner, overlayMode, dropHighlight);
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
    // 720p 手机端视频压缩抗糊字号：Studio Plate 10.0f bold (19px 铭牌)、Compact Bar 9.5f bold (17px 铭牌)
    float badgePt   = compact ? 9.5f : 10.0f;
    int   pillPad   = PinkXP::ui (10);
    int   pillGap   = PinkXP::ui (5);
    auto  badgeFont = PinkXP::getNoteFont (badgePt, juce::Font::bold);
    const int badgeH = juce::jmin (work.getHeight(), PinkXP::ui (compact ? 17 : 19));

    // 1) 右下角日式合成器硬件丝印：强制常驻显示 Y2K METER // FREE（窄卡 <320px 自动精简为 Y2K // FREE）
    juce::String hwText = (getWidth() < PinkXP::ui (320))
                              ? juce::String ("Y2K // FREE")
                              : juce::String ("Y2K METER // FREE");
    if (measureTagPillWidth (hwText, badgeFont, pillPad) > work.getWidth())
        hwText = "Y2K // FREE";
    if (measureTagPillWidth (hwText, badgeFont, pillPad) > work.getWidth())
    {
        badgePt   = 8.5f;
        pillPad   = PinkXP::ui (6);
        badgeFont = PinkXP::getNoteFont (badgePt, juce::Font::bold);
    }

    {
        const int hwW = juce::jmin (work.getWidth(), measureTagPillWidth (hwText, badgeFont, pillPad));
        if (hwW >= 24)
        {
            hwBadgeRc_       = work.removeFromRight (hwW).withSizeKeepingCentre (hwW, badgeH);
            lastHwBadgeText_ = hwText;
            const auto bg    = overlayMode ? juce::Colour (0xff160814) : PinkXP::dark;
            const auto bdr   = PinkXP::sel;
            const auto fg    = juce::Colours::white;
            drawTagPill (g, hwBadgeRc_, hwText, badgeFont, bg, bdr, fg);
            if (work.getWidth() > pillGap)
                work.removeFromRight (pillGap);
        }
    }

    // 2) 仅 VST3/AU 保留左侧硬像素分段 DAW 小节进度条（Standalone 彻底移除）
    if (isPluginHost_ && showTransportBar_ && work.getWidth() >= 32)
    {
        const int barH = juce::jlimit (6, 10, work.getHeight() - 4);
        const juce::Rectangle<int> track (work.getX(), work.getCentreY() - barH / 2, work.getWidth(), barH);
        progressBarRc_ = track;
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
    const int naturalH = PinkXP::ui (158);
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
        coverHitRc_       = artRc;
        drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (10));
    }

    const auto tagFont   = PinkXP::getNoteFont (9.0f,  juce::Font::bold);
    const auto titleFont = PinkXP::getNoteFont (14.5f, juce::Font::bold);
    const auto prodFont  = PinkXP::getNoteFont (10.5f, juce::Font::plain);

    const bool showTransportUi = isPluginHost_ && showTransportBar_;

    // 顶部遥测标签行：[VST3: BAR 017.2] | BPM | KEY | Peak LED
    if ((showBpmKey_ || showTransportUi) && work.getHeight() >= PinkXP::ui (68))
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
            const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
            drawPeakLedMeter (g, ledRc, peakDb, overlayMode);
        }

        auto addTag = [&] (const juce::String& txt, bool accent, bool dimmed, juce::Rectangle<int>* outHitRc)
        {
            if (txt.isEmpty()) return;
            const int w = measureTagPillWidth (txt, tagFont);
            if (topRow.getWidth() < w) return;
            const auto rc = topRow.removeFromLeft (w).withSizeKeepingCentre (w, PinkXP::ui (16));
            if (outHitRc != nullptr)
                *outHitRc = rc;
            const auto fgCol = accent ? PinkXP::selInk : (dimmed ? pillFg.withAlpha (0.55f) : pillFg);
            const auto bdCol = accent ? PinkXP::dark   : (dimmed ? pillBdr.withAlpha (0.50f) : pillBdr);
            drawTagPill (g, rc, txt, tagFont,
                         accent ? PinkXP::sel : pillBg,
                         bdCol, fgCol);
            topRow.removeFromLeft (PinkXP::ui (4));
        };

        if (showTransportUi)
            addTag (transportText, ph.valid && ph.isPlaying, false, &transportTagRc_);
        if (showBpmKey_)
        {
            const bool showBpmPlaceholder = bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
            const bool showKeyPlaceholder = keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
            if (bpmText.isNotEmpty() || showBpmPlaceholder)
                addTag (bpmText.isNotEmpty() ? bpmText : juce::String ("-- BPM"), false, showBpmPlaceholder, &bpmHitRc_);
            if (keyText.isNotEmpty() || showKeyPlaceholder)
                addTag (keyText.isNotEmpty() ? keyText : juce::String ("KEY +"), false, showKeyPlaceholder, &keyHitRc_);
        }
    }

    // 底部行：进度条 + WS #ID + Y2K METER // FREE 硬件丝印（22px 保证 10pt bold 抗 720p 压缩清晰）
    const auto footerRc = work.removeFromBottom (PinkXP::ui (22));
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

    // 底部 19px 紧凑丝印 + 进度条（9.5pt bold 抗 720p 视频压缩清晰）
    const auto footerRc = work.removeFromBottom (PinkXP::ui (19));
    work.removeFromBottom (PinkXP::ui (2));

    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (180))
    {
        const int side = juce::jlimit (PinkXP::ui (22), PinkXP::ui (36), work.getHeight());
        const auto artRc = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_      = artRc;
        drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (6));
    }

    const auto tagFont   = PinkXP::getNoteFont (8.5f, juce::Font::bold);
    const auto titleFont = PinkXP::getNoteFont (12.0f, juce::Font::bold);
    const auto pillBg    = overlayMode ? juce::Colour (0xff221020) : PinkXP::face;
    const auto pillBdr   = overlayMode ? PinkXP::pink400           : PinkXP::dark;
    const auto pillFg    = overlayMode ? juce::Colours::white      : PinkXP::ink;

    // 窄卡优先级：BAR（最高）-> BPM -> KEY，选定后保持与 Studio Plate 一致的 BAR | BPM | KEY 顺序
    enum class CompactTagKind { transport = 0, bpm = 1, key = 2 };
    struct PendingTag { juce::String text; int width = 0; bool accent = false; bool dimmed = false; CompactTagKind kind = CompactTagKind::transport; };
    std::vector<PendingTag> selectedTags;
    selectedTags.reserve (3);
    const int minTitleReserve = PinkXP::ui (72);
    const int tagGap          = PinkXP::ui (4);
    int budget = work.getWidth() - minTitleReserve;
    auto trySelectTag = [&] (const juce::String& txt, bool accent, bool dimmed, CompactTagKind kind)
    {
        if (txt.isEmpty()) return;
        const int w = measureTagPillWidth (txt, tagFont, PinkXP::ui (8));
        const int need = w + (selectedTags.empty() ? PinkXP::ui (6) : tagGap);
        if (budget < need) return;
        budget -= need;
        selectedTags.push_back ({ txt, w, accent, dimmed, kind });
    };

    if (isPluginHost_ && showTransportBar_)
        trySelectTag (transportText, ph.valid && ph.isPlaying, false, CompactTagKind::transport);
    if (showBpmKey_)
    {
        const bool showBpmPlaceholder = bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
        const bool showKeyPlaceholder = keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
        if (bpmText.isNotEmpty() || showBpmPlaceholder)
            trySelectTag (bpmText.isNotEmpty() ? bpmText : juce::String ("-- BPM"), false, showBpmPlaceholder, CompactTagKind::bpm);
        if (keyText.isNotEmpty() || showKeyPlaceholder)
            trySelectTag (keyText.isNotEmpty() ? keyText : juce::String ("KEY +"), false, showKeyPlaceholder, CompactTagKind::key);
    }

    if (! selectedTags.empty())
    {
        int totalTagsW = 0;
        for (size_t i = 0; i < selectedTags.size(); ++i)
            totalTagsW += selectedTags[i].width + (i > 0 ? tagGap : 0);
        auto tagsZone = work.removeFromRight (totalTagsW);
        work.removeFromRight (PinkXP::ui (6));

        for (size_t i = 0; i < selectedTags.size(); ++i)
        {
            const auto& t = selectedTags[i];
            const auto rc = tagsZone.removeFromLeft (t.width).withSizeKeepingCentre (t.width, PinkXP::ui (15));
            if (t.kind == CompactTagKind::transport)
                transportTagRc_ = rc;
            else if (t.kind == CompactTagKind::bpm)
                bpmHitRc_ = rc;
            else if (t.kind == CompactTagKind::key)
                keyHitRc_ = rc;
            const auto fgCol = t.accent ? PinkXP::selInk : (t.dimmed ? pillFg.withAlpha (0.55f) : pillFg);
            const auto bdCol = t.accent ? PinkXP::dark   : (t.dimmed ? pillBdr.withAlpha (0.50f) : pillBdr);
            drawTagPill (g, rc, t.text, tagFont,
                         t.accent ? PinkXP::sel : pillBg,
                         bdCol, fgCol);
            if (i + 1 < selectedTags.size())
                tagsZone.removeFromLeft (tagGap);
        }
    }

    titleHitRc_ = work;
    const juce::String line = prodText.isNotEmpty()
                                  ? (titleText + juce::String::fromUTF8 (" — ") + prodText)
                                  : titleText;
    if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
    {
        g.setFont (titleFont);
        g.setColour (overlayMode ? juce::Colours::white : PinkXP::ink);
        g.drawText (line, titleHitRc_, juce::Justification::centredLeft, true);
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, true);
}
