#include "source/ui/ShareCardDialog.h"

#include "source/i18n/Localisation.h"
#include "source/steam/Y2KAchievements.h"
#include "source/ui/ClipboardImage.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/SkinCraft.h"

#include <array>
#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <objbase.h>
 #include <wincodec.h>
 #pragma comment(lib, "windowscodecs.lib")
#endif

namespace y2k::sharecard
{
namespace
{
    juce::String ratioButtonLabel (AspectRatio ratio)
    {
        switch (ratio)
        {
            case AspectRatio::landscape16x9: return y2k::tr ("16:9 Landscape");
            case AspectRatio::portrait3x4:   return y2k::tr ("3:4 Portrait");
            case AspectRatio::current:
            default:                         return y2k::tr ("Current");
        }
    }

    const char* formatChipLabel (ShareCardImageFormat fmt) noexcept
    {
        switch (fmt)
        {
            case ShareCardImageFormat::jpg:  return "JPG";
            case ShareCardImageFormat::webp: return "WEBP";
            case ShareCardImageFormat::png:
            default:                         return "PNG";
        }
    }

    const char* formatExtension (ShareCardImageFormat fmt) noexcept
    {
        switch (fmt)
        {
            case ShareCardImageFormat::jpg:  return ".jpg";
            case ShareCardImageFormat::webp: return ".webp";
            case ShareCardImageFormat::png:
            default:                         return ".png";
        }
    }

    const char* formatWildcard (ShareCardImageFormat fmt) noexcept
    {
        switch (fmt)
        {
            case ShareCardImageFormat::jpg:  return "*.jpg;*.jpeg";
            case ShareCardImageFormat::webp: return "*.webp";
            case ShareCardImageFormat::png:
            default:                         return "*.png";
        }
    }

    ShareCardImageFormat inferFormatFromExtension (const juce::File& file, ShareCardImageFormat fallback)
    {
        const auto ext = file.getFileExtension().toLowerCase();
        if (ext == ".jpg" || ext == ".jpeg") return ShareCardImageFormat::jpg;
        if (ext == ".webp")                  return ShareCardImageFormat::webp;
        if (ext == ".png")                   return ShareCardImageFormat::png;
        return fallback;
    }

    void drawCraftButton (juce::Graphics& g,
                          juce::Rectangle<int> rc,
                          const juce::String& label,
                          const juce::Font& font,
                          bool active,
                          bool primary,
                          bool disabled,
                          bool hovered,
                          bool pressed)
    {
        if (rc.isEmpty())
            return;

        const bool isPixelBevel = (PinkXP::getSkinTokens().frameStyle == PinkXP::FrameStyle::pixelBevel);
        juce::Colour fill = PinkXP::btnFace;
        juce::Colour fg   = PinkXP::readableInkOn (fill);
        auto state        = PinkXP::ControlState::normal;

        if (disabled)
        {
            fill  = PinkXP::btnFace;
            fg    = PinkXP::readableInkOn (PinkXP::face).withAlpha (0.40f);
            state = PinkXP::ControlState::disabled;
        }
        else if (primary || active)
        {
            fill  = pressed ? PinkXP::sel.darker (0.14f)
                            : (hovered ? PinkXP::sel.brighter (0.10f) : PinkXP::sel);
            fg    = PinkXP::readableInkOn (fill);
            state = pressed      ? PinkXP::ControlState::pressed
                  : isPixelBevel ? (active ? PinkXP::ControlState::pressed : PinkXP::ControlState::normal)
                                 : PinkXP::ControlState::active;
        }
        else
        {
            fill  = hovered ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.14f) : PinkXP::btnFace;
            fg    = PinkXP::readableInkOn (fill);
            state = pressed ? PinkXP::ControlState::pressed
                  : hovered ? PinkXP::ControlState::hover
                            : PinkXP::ControlState::normal;
        }

        PinkXP::Craft::drawControlChrome (g, rc, fill, state);

        const int nudge = juce::roundToInt (PinkXP::opticalNudge (font));
        auto textRc = rc.reduced (5, 0).translated ((pressed && ! disabled) ? 1 : 0,
                                                    nudge + ((pressed && ! disabled) ? 1 : 0));
        g.setFont (font);
        g.setColour (fg);
        g.drawText (label, textRc, juce::Justification::centred, true);
    }

    // ========================================================================
    // Self-contained RFC 9649 Lossless RIFF/WEBPVP8L Bitstream Writer
    // ========================================================================
    class Vp8lBitWriter
    {
    public:
        void reserve (size_t cap) { bytes_.reserve (cap); }

        void writeBits (uint32_t val, int nbits) noexcept
        {
            const uint64_t mask = (nbits >= 32) ? 0xFFFFFFFFull : ((1ull << nbits) - 1ull);
            acc_  |= (static_cast<uint64_t> (val) & mask) << bits_;
            bits_ += nbits;
            while (bits_ >= 8)
            {
                bytes_.push_back (static_cast<uint8_t> (acc_ & 0xFFu));
                acc_  >>= 8;
                bits_ -= 8;
            }
        }

        std::vector<uint8_t> finish()
        {
            if (bits_ > 0)
            {
                bytes_.push_back (static_cast<uint8_t> (acc_ & 0xFFu));
                acc_  = 0;
                bits_ = 0;
            }
            return std::move (bytes_);
        }

    private:
        std::vector<uint8_t> bytes_;
        uint64_t             acc_  = 0;
        int                  bits_ = 0;
    };

    uint8_t reverse8Bits (uint8_t v) noexcept
    {
        v = static_cast<uint8_t> (((v & 0xF0u) >> 4) | ((v & 0x0Fu) << 4));
        v = static_cast<uint8_t> (((v & 0xCCu) >> 2) | ((v & 0x33u) << 2));
        v = static_cast<uint8_t> (((v & 0xAAu) >> 1) | ((v & 0x55u) << 1));
        return v;
    }

    void writeFlat256Vp8lPrefixCode (Vp8lBitWriter& bw, int alphabetSize) noexcept
    {
        // Normal prefix code where code-length symbols 0 (len 1 -> code 0) and 8 (len 1 -> code 1)
        // form a complete binary Huffman tree (Kraft sum = 0.5 + 0.5 = 1.0), assigning length 8 to
        // symbols 0..255 (Kraft sum = 256 / 256 = 1.0) and length 0 to symbols 256..alphabetSize-1.
        bw.writeBits (0u, 1);         // simple_code = 0
        bw.writeBits (12u - 4u, 4);   // num_code_lengths = 12 (covers kCodeLengthCodeOrder[0..11], where [2]=0, [11]=8)
        static constexpr int kOrder12[12] = { 17, 18, 0, 1, 2, 3, 4, 5, 16, 6, 7, 8 };
        for (int sym : kOrder12)
            bw.writeBits ((sym == 0 || sym == 8) ? 1u : 0u, 3);
        bw.writeBits (0u, 1);         // use_max_symbol = 0 -> reads alphabetSize code lengths
        for (int i = 0; i < 256; ++i)
            bw.writeBits (1u, 1);     // symbol i has code length 8
        for (int i = 256; i < alphabetSize; ++i)
            bw.writeBits (0u, 1);     // symbol i has code length 0
    }

   #if JUCE_WINDOWS
    bool tryEncodeWebpViaWindowsWic (const juce::Image& image, std::vector<uint8_t>& outBytes)
    {
        outBytes.clear();
        const int w = image.getWidth();
        const int h = image.getHeight();
        if (! image.isValid() || w <= 0 || h <= 0)
            return false;

        // CLSID_WICWebpEncoder = {E094B0E2-67F2-45B3-B0EA-115337CA7CF3}
        static const GUID kClsidWicWebpEncoder =
            { 0xe094b0e2, 0x67f2, 0x45b3, { 0xb0, 0xea, 0x11, 0x53, 0x37, 0xca, 0x7c, 0xf3 } };

        const HRESULT hrCo = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const bool uninitCo = (hrCo == S_OK || hrCo == S_FALSE);
        struct CoGuard { bool active; ~CoGuard() { if (active) ::CoUninitialize(); } } coGuard { uninitCo };

        auto releaseCom = [] (auto*& p) noexcept { if (p != nullptr) { p->Release(); p = nullptr; } };

        IWICImagingFactory* factory = nullptr;
        if (FAILED (::CoCreateInstance (CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS (&factory))) || factory == nullptr)
            return false;

        IWICBitmapEncoder* encoder = nullptr;
        if (FAILED (factory->CreateEncoder (kClsidWicWebpEncoder, nullptr, &encoder)) || encoder == nullptr)
        {
            releaseCom (factory);
            return false;
        }

        IStream* memStream = nullptr;
        if (FAILED (::CreateStreamOnHGlobal (nullptr, TRUE, &memStream)) || memStream == nullptr)
        {
            releaseCom (encoder);
            releaseCom (factory);
            return false;
        }

        bool ok = false;
        IWICBitmapFrameEncode* frame = nullptr;
        IPropertyBag2* props = nullptr;
        if (SUCCEEDED (encoder->Initialize (memStream, WICBitmapEncoderNoCache))
            && SUCCEEDED (encoder->CreateNewFrame (&frame, &props))
            && frame != nullptr)
        {
            if (SUCCEEDED (frame->Initialize (props))
                && SUCCEEDED (frame->SetSize ((UINT) w, (UINT) h)))
            {
                WICPixelFormatGUID pixFmt = GUID_WICPixelFormat32bppBGRA;
                if (SUCCEEDED (frame->SetPixelFormat (&pixFmt))
                    && (IsEqualGUID (pixFmt, GUID_WICPixelFormat32bppBGRA)
                        || IsEqualGUID (pixFmt, GUID_WICPixelFormat32bppBGR)))
                {
                    const UINT stride = (UINT) w * 4u;
                    std::vector<uint8_t> bgra ((size_t) stride * (size_t) h);
                    const juce::Image::BitmapData bd (image, juce::Image::BitmapData::readOnly);
                    for (int y = 0; y < h; ++y)
                    {
                        uint8_t* dstRow = bgra.data() + (size_t) y * (size_t) stride;
                        for (int x = 0; x < w; ++x)
                        {
                            const auto c = bd.getPixelColour (x, y);
                            dstRow[x * 4 + 0] = c.getBlue();
                            dstRow[x * 4 + 1] = c.getGreen();
                            dstRow[x * 4 + 2] = c.getRed();
                            dstRow[x * 4 + 3] = c.getAlpha();
                        }
                    }

                    if (SUCCEEDED (frame->WritePixels ((UINT) h, stride, (UINT) bgra.size(), bgra.data()))
                        && SUCCEEDED (frame->Commit())
                        && SUCCEEDED (encoder->Commit()))
                    {
                        STATSTG st {};
                        if (SUCCEEDED (memStream->Stat (&st, STATFLAG_NONAME)) && st.cbSize.QuadPart >= 20)
                        {
                            LARGE_INTEGER zero {};
                            if (SUCCEEDED (memStream->Seek (zero, STREAM_SEEK_SET, nullptr)))
                            {
                                outBytes.resize ((size_t) st.cbSize.QuadPart);
                                ULONG readBytes = 0;
                                if (SUCCEEDED (memStream->Read (outBytes.data(), (ULONG) outBytes.size(), &readBytes))
                                    && readBytes == outBytes.size()
                                    && std::memcmp (outBytes.data(), "RIFF", 4) == 0
                                    && std::memcmp (outBytes.data() + 8, "WEBP", 4) == 0)
                                {
                                    ok = true;
                                }
                            }
                        }
                    }
                }
            }
        }

        releaseCom (props);
        releaseCom (frame);
        releaseCom (memStream);
        releaseCom (encoder);
        releaseCom (factory);
        if (! ok)
            outBytes.clear();
        return ok;
    }
   #endif
} // namespace

bool encodeLosslessWebpVp8lBytes (const juce::Image& image, std::vector<uint8_t>& outBytes)
{
    outBytes.clear();
    if (! image.isValid())
        return false;

    const int w = image.getWidth();
    const int h = image.getHeight();
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return false;

    const juce::Image::BitmapData bd (image, juce::Image::BitmapData::readOnly);
    bool hasAlpha = false;
    if (image.hasAlphaChannel())
    {
        for (int y = 0; y < h && ! hasAlpha; ++y)
            for (int x = 0; x < w; ++x)
                if (bd.getPixelColour (x, y).getAlpha() < 255u)
                    { hasAlpha = true; break; }
    }

    static const std::array<uint8_t, 256> kRev8 = []()
    {
        std::array<uint8_t, 256> lut {};
        for (int i = 0; i < 256; ++i)
            lut[(size_t) i] = reverse8Bits (static_cast<uint8_t> (i));
        return lut;
    }();

    Vp8lBitWriter bw;
    bw.reserve ((size_t) w * (size_t) h * (hasAlpha ? 4u : 3u) + 256u);

    // 5-byte VP8L header (RFC 9649 Section 5.1)
    bw.writeBits (0x2Fu, 8);                       // VP8L signature
    bw.writeBits (static_cast<uint32_t> (w - 1), 14);
    bw.writeBits (static_cast<uint32_t> (h - 1), 14);
    bw.writeBits (hasAlpha ? 1u : 0u, 1);
    bw.writeBits (0u, 3);                          // version_number = 0

    // No transforms, no color cache, single global prefix-code group
    bw.writeBits (0u, 1);
    bw.writeBits (0u, 1);
    bw.writeBits (0u, 1);

    // 5 prefix codes: Green (280), Red (256), Blue (256), Alpha (256), Distance (40)
    writeFlat256Vp8lPrefixCode (bw, 280);
    writeFlat256Vp8lPrefixCode (bw, 256);
    writeFlat256Vp8lPrefixCode (bw, 256);
    if (hasAlpha)
    {
        writeFlat256Vp8lPrefixCode (bw, 256);
    }
    else
    {
        // Simple 1-symbol prefix code for constant alpha = 255 (0 bits per pixel)
        bw.writeBits (1u, 1);
        bw.writeBits (0u, 1);
        bw.writeBits (1u, 1);
        bw.writeBits (255u, 8);
    }

    // Simple 1-symbol prefix code for unused Distance alphabet
    bw.writeBits (1u, 1);
    bw.writeBits (0u, 1);
    bw.writeBits (0u, 1);
    bw.writeBits (0u, 1);

    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const auto c = bd.getPixelColour (x, y);
            bw.writeBits (kRev8[c.getGreen()], 8);
            bw.writeBits (kRev8[c.getRed()],   8);
            bw.writeBits (kRev8[c.getBlue()],  8);
            if (hasAlpha)
                bw.writeBits (kRev8[c.getAlpha()], 8);
        }
    }

    const auto vp8lPayload = bw.finish();
    const uint32_t vp8lLen = static_cast<uint32_t> (vp8lPayload.size());
    const uint32_t padByte = (vp8lLen & 1u);
    const uint32_t riffLen = 4u + 8u + vp8lLen + padByte;

    outBytes.resize (20u + vp8lLen + padByte);
    auto writeLe32 = [] (uint8_t* dst, uint32_t v) noexcept
    {
        dst[0] = static_cast<uint8_t> (v & 0xFFu);
        dst[1] = static_cast<uint8_t> ((v >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t> ((v >> 16) & 0xFFu);
        dst[3] = static_cast<uint8_t> ((v >> 24) & 0xFFu);
    };

    std::memcpy (outBytes.data() + 0,  "RIFF", 4);
    writeLe32   (outBytes.data() + 4,  riffLen);
    std::memcpy (outBytes.data() + 8,  "WEBP", 4);
    std::memcpy (outBytes.data() + 12, "VP8L", 4);
    writeLe32   (outBytes.data() + 16, vp8lLen);
    std::memcpy (outBytes.data() + 20, vp8lPayload.data(), vp8lLen);
    if (padByte != 0u)
        outBytes[20u + vp8lLen] = 0u;

    return true;
}

bool writeShareCardImageToFile (const juce::Image& image,
                                const juce::File& destFile,
                                ShareCardImageFormat format)
{
    if (! image.isValid() || destFile == juce::File {})
        return false;

    const auto parent = destFile.getParentDirectory();
    if (parent != juce::File {} && ! parent.isDirectory())
        parent.createDirectory();

    if (destFile.existsAsFile())
        destFile.deleteFile();

    if (format == ShareCardImageFormat::png)
    {
        juce::FileOutputStream out (destFile);
        if (! out.openedOk())
            return false;
        juce::PNGImageFormat png;
        const bool ok = png.writeImageToStream (image, out);
        out.flush();
        return ok && destFile.existsAsFile() && destFile.getSize() > 32;
    }

    if (format == ShareCardImageFormat::jpg)
    {
        // Composite onto opaque RGB software surface so JPEGImageFormat never sees alpha artifacts
        juce::Image opaqueImg (juce::Image::RGB, image.getWidth(), image.getHeight(), true, juce::SoftwareImageType {});
        {
            juce::Graphics g (opaqueImg);
            g.fillAll (juce::Colours::black);
            g.drawImageAt (image, 0, 0);
        }
        juce::FileOutputStream out (destFile);
        if (! out.openedOk())
            return false;
        juce::JPEGImageFormat jpg;
        jpg.setQuality (0.94f);
        const bool ok = jpg.writeImageToStream (opaqueImg, out);
        out.flush();
        return ok && destFile.existsAsFile() && destFile.getSize() > 32;
    }

    // ShareCardImageFormat::webp: try Windows WIC CLSID_WICWebpEncoder first, fall back to lossless RIFF/WEBPVP8L
    std::vector<uint8_t> webpBytes;
   #if JUCE_WINDOWS
    if (! tryEncodeWebpViaWindowsWic (image, webpBytes))
        encodeLosslessWebpVp8lBytes (image, webpBytes);
   #else
    encodeLosslessWebpVp8lBytes (image, webpBytes);
   #endif

    if (webpBytes.size() < 20)
        return false;

    juce::FileOutputStream out (destFile);
    if (! out.openedOk())
        return false;
    const bool wrote = out.write (webpBytes.data(), webpBytes.size());
    out.flush();
    return wrote && destFile.existsAsFile() && destFile.getSize() >= 20;
}

// ============================================================================
// ShareCardContent
// ============================================================================
ShareCardContent::ShareCardContent (juce::Image capturedWorkspace,
                                    ShareCardMetadata meta,
                                    ShareCardCallbacks callbacks)
    : capturedWorkspace_ (std::move (capturedWorkspace)),
      meta_ (std::move (meta)),
      callbacks_ (std::move (callbacks))
{
    setOpaque (true);
    setWantsKeyboardFocus (true);

    ratioBtns_.push_back ({ AspectRatio::current,       {} });
    ratioBtns_.push_back ({ AspectRatio::landscape16x9, {} });
    ratioBtns_.push_back ({ AspectRatio::portrait3x4,   {} });

    formatChips_.push_back ({ ShareCardImageFormat::png,  {} });
    formatChips_.push_back ({ ShareCardImageFormat::jpg,  {} });
    formatChips_.push_back ({ ShareCardImageFormat::webp, {} });

    statusKind_ = StatusKind::defaultHint;
    regenerateCard();
}

ShareCardContent::~ShareCardContent()
{
    fileChooser_.reset();
}

juce::String ShareCardContent::resolveStatusNote() const
{
    switch (statusKind_)
    {
        case StatusKind::recapturing:
            return y2k::tr ("Recapturing live workspace frame...");
        case StatusKind::copiedOk:
           #if JUCE_MAC
            return y2k::tr ("Copied to clipboard! Press Cmd+V in WeChat / QQ / Discord / Xiaohongshu.");
           #else
            return y2k::tr ("Copied to clipboard! Press Ctrl+V in WeChat / QQ / Discord / Xiaohongshu.");
           #endif
        case StatusKind::copyError:
            return y2k::tr ("Could not write to clipboard - try Save PNG instead.");
        case StatusKind::codeCopiedOk:
            return statusCustomText_.isNotEmpty() ? statusCustomText_
                                                  : y2k::tr ("Desk short code copied! Paste into comments.");
        case StatusKind::codeCopyError:
            return statusCustomText_.isNotEmpty() ? statusCustomText_
                                                  : y2k::tr ("Could not generate desk short code.");
        case StatusKind::savedOk:
        {
            const juce::String prefix = (lastSavedFormat_ == ShareCardImageFormat::jpg)  ? y2k::tr ("Saved JPG:")
                                      : (lastSavedFormat_ == ShareCardImageFormat::webp) ? y2k::tr ("Saved WEBP:")
                                                                                         : y2k::tr ("Saved PNG:");
            return prefix + (statusSavedFile_.isNotEmpty() ? (" " + statusSavedFile_) : juce::String {});
        }
        case StatusKind::saveError:
            return (activeFormat_ == ShareCardImageFormat::png)
                       ? y2k::tr ("Failed to save PNG file - check folder permissions.")
                       : y2k::tr ("Failed to save image file - check folder permissions.");
        case StatusKind::defaultHint:
        default:
            return y2k::tr ("Workspace only - zero desktop wallpaper captured. 1 click to copy or save PNG.");
    }
}

juce::String ShareCardContent::getStatusNoteForTest() const
{
    return resolveStatusNote();
}

juce::String ShareCardContent::getWindowTitleTextForTest() const
{
    return y2k::tr ("Y2K METER // DESK SHARE CARD");
}

juce::String ShareCardContent::getCopyButtonTextForTest() const
{
    return y2k::tr ("Copy to Clipboard");
}

juce::String ShareCardContent::getSaveButtonTextForTest() const
{
    switch (activeFormat_)
    {
        case ShareCardImageFormat::jpg:  return y2k::tr ("Save JPG");
        case ShareCardImageFormat::webp: return y2k::tr ("Save WEBP");
        case ShareCardImageFormat::png:
        default:                         return y2k::tr ("Save PNG");
    }
}

void ShareCardContent::refreshLanguageAndTheme()
{
    auto fresh = ShareCardMetadata::fromCurrentStyle();
    fresh.activeModuleNames = meta_.activeModuleNames;
    fresh.winamp            = meta_.winamp;
    fresh.includeSteamBadge = meta_.includeSteamBadge;
    meta_ = std::move (fresh);
    regenerateCard();
    rebuildLayout();
    repaint();
}

juce::Point<int> ShareCardContent::computeRequiredSize() const
{
    const int w = juce::jlimit (640, 1140, PinkXP::ui (750));
    const int h = juce::jlimit (500, 880,  PinkXP::ui (584));
    return { w, h };
}

void ShareCardContent::setCapturedWorkspace (juce::Image capturedWorkspace, ShareCardMetadata meta)
{
    capturedWorkspace_ = std::move (capturedWorkspace);
    meta_              = std::move (meta);
    statusIsSuccess_   = false;
    statusIsError_     = false;
    statusKind_        = StatusKind::defaultHint;
    statusSavedFile_.clear();
    regenerateCard();
    rebuildPreviewCache();
    repaint();
}

void ShareCardContent::setAspectRatio (AspectRatio ratio)
{
    if (activeRatio_ == ratio && rendered_.image.isValid())
        return;
    activeRatio_ = ratio;
    regenerateCard();
    rebuildPreviewCache();
    repaint();
}

void ShareCardContent::setImageFormat (ShareCardImageFormat format)
{
    if (activeFormat_ == format)
        return;
    activeFormat_ = format;
    repaint();
}

void ShareCardContent::regenerateCard()
{
    rendered_ = renderShareCard (capturedWorkspace_, activeRatio_, meta_);
}

void ShareCardContent::rebuildPreviewCache()
{
    previewThumb_  = {};
    previewDrawRc_ = {};

    if (! rendered_.image.isValid() || previewWellRc_.getWidth() < 32 || previewWellRc_.getHeight() < 32)
        return;

    const auto inner = previewWellRc_.reduced (PinkXP::ui (10));
    if (inner.getWidth() < 16 || inner.getHeight() < 16)
        return;

    const double imgAspect  = (double) rendered_.image.getWidth() / (double) juce::jmax (1, rendered_.image.getHeight());
    const double wellAspect = (double) inner.getWidth() / (double) juce::jmax (1, inner.getHeight());

    int tw = inner.getWidth();
    int th = inner.getHeight();
    if (imgAspect > wellAspect)
        th = juce::jmax (16, juce::roundToInt ((double) tw / imgAspect));
    else
        tw = juce::jmax (16, juce::roundToInt ((double) th * imgAspect));

    previewDrawRc_ = inner.withSizeKeepingCentre (tw, th);
    previewThumb_  = juce::Image (juce::Image::ARGB, tw, th, true, juce::SoftwareImageType {});
    blitImageSoftwareCrisp (previewThumb_, previewThumb_.getBounds(), rendered_.image, false, false);
}

void ShareCardContent::rebuildLayout()
{
    auto area = getLocalBounds().reduced (2);
    if (area.getWidth() < 200 || area.getHeight() < 200)
        return;

    const int titleH = PinkXP::ui (26);
    titleBarRc_ = area.removeFromTop (titleH);
    const int btnSz = PinkXP::ui (20);
    closeBtnRc_ = juce::Rectangle<int> (titleBarRc_.getRight() - btnSz - PinkXP::ui (4),
                                        titleBarRc_.getCentreY() - btnSz / 2,
                                        btnSz, btnSz);

    const int padX = PinkXP::ui (12);
    const int padY = PinkXP::ui (10);
    auto body = area.reduced (padX, padY);

    // 1) Top ratio segmented bar (3 toggles + compact Recapture button + pixel resolution readout badge)
    const int ratioH = PinkXP::ui (28);
    ratioBarRc_ = body.removeFromTop (ratioH);
    body.removeFromTop (PinkXP::ui (8));

    auto rWork = ratioBarRc_;
    const int dimW = PinkXP::ui (98);
    dimBadgeRc_ = rWork.removeFromRight (dimW);
    rWork.removeFromRight (PinkXP::ui (6));

    const int recapW = PinkXP::ui (94);
    recaptureBtnRc_ = rWork.removeFromRight (recapW);
    rWork.removeFromRight (PinkXP::ui (6));

    const int rGap = PinkXP::ui (5);
    const int rBtnW = juce::jmax (PinkXP::ui (64), (rWork.getWidth() - rGap * 2) / 3);
    for (size_t i = 0; i < ratioBtns_.size(); ++i)
    {
        const int x = rWork.getX() + (int) i * (rBtnW + rGap);
        const int w = (i + 1 == ratioBtns_.size()) ? juce::jmax (PinkXP::ui (60), rWork.getRight() - x) : rBtnW;
        ratioBtns_[i].bounds = { x, rWork.getY(), w, ratioH };
    }

    // 2) Bottom footer row: [Copy to Clipboard] | [Save PNG/JPG/WEBP] | ([Copy Code]?) | [Open Folder]
    const int footerH = PinkXP::ui (36);
    footerRc_ = body.removeFromBottom (footerH);
    body.removeFromBottom (PinkXP::ui (6));

    auto fWork = footerRc_;
    const int fGap  = PinkXP::ui (8);
    const int openW = juce::jmin (PinkXP::ui (116), juce::jmax (PinkXP::ui (92), fWork.getWidth() * 19 / 100));
    openFolderBtnRc_ = fWork.removeFromRight (openW);
    fWork.removeFromRight (fGap);

    if (callbacks_.onCopyShortCodeRequested != nullptr)
    {
        const int codeW = juce::jmin (PinkXP::ui (132), juce::jmax (PinkXP::ui (102), fWork.getWidth() * 22 / 100));
        copyCodeBtnRc_ = fWork.removeFromRight (codeW);
        fWork.removeFromRight (fGap);
    }
    else
    {
        copyCodeBtnRc_ = {};
    }

    const int halfW = (fWork.getWidth() - fGap) / 2;
    copyBtnRc_ = { fWork.getX(), fWork.getY(), halfW, footerH };
    saveBtnRc_ = { fWork.getX() + halfW + fGap, fWork.getY(), fWork.getWidth() - halfW - fGap, footerH };

    // 3) Status strip + [PNG] [JPG] [WEBP] format selector chips right above footer
    const int statusH = PinkXP::ui (24);
    auto statusRow = body.removeFromBottom (statusH);
    body.removeFromBottom (PinkXP::ui (8));

    const int chipGap = PinkXP::ui (4);
    const int chipW   = PinkXP::ui (48);
    const int chipsTotalW = (int) formatChips_.size() * chipW + ((int) formatChips_.size() - 1) * chipGap;
    auto chipArea = statusRow.removeFromRight (chipsTotalW);
    statusRow.removeFromRight (PinkXP::ui (8));
    statusStripRc_ = statusRow;

    for (size_t i = 0; i < formatChips_.size(); ++i)
    {
        const int cx = chipArea.getX() + (int) i * (chipW + chipGap);
        const int cw = (i + 1 == formatChips_.size()) ? (chipArea.getRight() - cx) : chipW;
        formatChips_[i].bounds = { cx, chipArea.getY(), cw, statusH };
    }

    // 4) Center live preview well occupies all remaining space
    previewWellRc_ = body;
    rebuildPreviewCache();
}

void ShareCardContent::resized()
{
    rebuildLayout();
}

void ShareCardContent::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setColour (PinkXP::face);
    g.fillRect (bounds);

    // Outer hard 2px Y2K frame
    g.setColour (PinkXP::dark);
    g.drawRect (bounds, 2);

    // 1) Custom title bar
    PinkXP::drawPinkTitleBar (g, titleBarRc_, y2k::tr ("Y2K METER // DESK SHARE CARD"), 10.5f);
    g.setColour (PinkXP::titleBarDividerColour());
    g.fillRect (bounds.getX() + 2, titleBarRc_.getBottom(), bounds.getWidth() - 4, 1);

    // Close [X] button (unified via Craft::drawControlChrome + SymbolGlyphs::drawIconGlyph)
    {
        const auto closeFill  = closeHovered_ ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.16f) : PinkXP::btnFace;
        const auto closeState = (pressedId_ == "close") ? PinkXP::ControlState::pressed
                              : closeHovered_           ? PinkXP::ControlState::hover
                                                        : PinkXP::ControlState::normal;
        PinkXP::Craft::drawControlChrome (g, closeBtnRc_, closeFill, closeState);
        PinkXP::SymbolGlyphs::drawIconGlyph (g, "x", closeBtnRc_, 11.0f, PinkXP::readableInkOn (closeFill), -1, -1);
    }

    // 2) Top 3 aspect-ratio toggle buttons + Recapture + dimension readout
    const auto ratioFont = PinkXP::getNoteFont (10.0f, juce::Font::bold);
    for (size_t i = 0; i < ratioBtns_.size(); ++i)
    {
        const auto& rb = ratioBtns_[i];
        const juce::String pid = "ratio_" + juce::String ((int) i);
        drawCraftButton (g, rb.bounds, ratioButtonLabel (rb.ratio), ratioFont,
                         rb.ratio == activeRatio_, false, false,
                         hoveredRatioIdx_ == (int) i, pressedId_ == pid);
    }

    drawCraftButton (g, recaptureBtnRc_, y2k::tr ("Recapture"), ratioFont,
                     false, false, false, recaptureHovered_, pressedId_ == "recapture");

    // Pixel dimensions pill
    PinkXP::drawSunken (g, dimBadgeRc_, PinkXP::content);
    const juce::String dimText = rendered_.image.isValid()
                                     ? (juce::String (rendered_.image.getWidth()) + " x " + juce::String (rendered_.image.getHeight()))
                                     : juce::String ("--");
    g.setFont (PinkXP::getNoteFont (9.5f, juce::Font::bold));
    g.setColour (PinkXP::ink);
    g.drawText (dimText, dimBadgeRc_.reduced (4, 0), juce::Justification::centred, false);

    // 3) Center sunken preview well
    const bool isLightTheme = (PinkXP::content.getPerceivedBrightness() >= 0.50f);
    const juce::Colour wellBg   = isLightTheme ? PinkXP::content.interpolatedWith (juce::Colour (0xffe4e4ec), 0.45f)
                                               : juce::Colour (0xff0c0910);
    const juce::Colour wellGrid = isLightTheme ? PinkXP::dark.withAlpha (0.09f)
                                               : juce::Colour (0xff1a1424);
    PinkXP::drawSunken (g, previewWellRc_, wellBg);
    {
        const auto wellInner = previewWellRc_.reduced (2);
        g.setColour (wellGrid);
        for (int gx = wellInner.getX() + 16; gx < wellInner.getRight(); gx += 16)
            g.fillRect (gx, wellInner.getY(), 1, wellInner.getHeight());
        for (int gy = wellInner.getY() + 16; gy < wellInner.getBottom(); gy += 16)
            g.fillRect (wellInner.getX(), gy, wellInner.getWidth(), 1);
    }

    if (previewThumb_.isValid() && ! previewDrawRc_.isEmpty())
    {
        g.setColour (isLightTheme ? PinkXP::dark.withAlpha (0.35f) : juce::Colour (0xff040206));
        g.fillRect (previewDrawRc_.translated (4, 4));
        g.setOpacity (1.0f);
        g.drawImageAt (previewThumb_, previewDrawRc_.getX(), previewDrawRc_.getY());
        g.setColour (PinkXP::sel.withAlpha (0.80f));
        g.drawRect (previewDrawRc_.expanded (1), 1);
    }

    // 4) Inline feedback banner + [PNG] [JPG] [WEBP] format selector chips
    const juce::Colour stBg = statusIsError_   ? PinkXP::danger.withAlpha (0.18f)
                            : statusIsSuccess_ ? PinkXP::ok.withAlpha (0.18f)
                                               : PinkXP::content;
    const juce::Colour stBd = statusIsError_   ? PinkXP::danger
                            : statusIsSuccess_ ? PinkXP::ok
                                               : PinkXP::shdw;
    g.setColour (stBg);
    g.fillRect (statusStripRc_);
    g.setColour (stBd);
    g.drawRect (statusStripRc_, 1);
    g.setFont (PinkXP::getNoteFont (9.2f, statusIsSuccess_ || statusIsError_ ? juce::Font::bold : juce::Font::plain));
    g.setColour (statusIsError_ ? PinkXP::danger : PinkXP::ink);
    g.drawText (resolveStatusNote(), statusStripRc_.reduced (8, 0), juce::Justification::centredLeft, true);

    const auto chipFont = PinkXP::getNoteFont (9.0f, juce::Font::bold);
    for (size_t i = 0; i < formatChips_.size(); ++i)
    {
        const auto& fc = formatChips_[i];
        const juce::String fid = "fmt_" + juce::String ((int) i);
        drawCraftButton (g, fc.bounds, formatChipLabel (fc.format), chipFont,
                         fc.format == activeFormat_, false, false,
                         hoveredFormatIdx_ == (int) i, pressedId_ == fid);
    }

    // 5) Bottom action buttons: [Copy to Clipboard] | [Save PNG/JPG/WEBP] | [Open Folder]
    const auto actionFont = PinkXP::getNoteFont (11.0f, juce::Font::bold);
    const auto folderFont = PinkXP::getNoteFont (9.8f,  juce::Font::bold);
    const bool canOpenFolder = lastSavedFile_.existsAsFile();
    drawCraftButton (g, copyBtnRc_, y2k::tr ("Copy to Clipboard"), actionFont,
                     false, true, false, copyHovered_, pressedId_ == "copy");
    drawCraftButton (g, saveBtnRc_, getSaveButtonTextForTest(), actionFont,
                     false, false, false, saveHovered_, pressedId_ == "save");
    if (! copyCodeBtnRc_.isEmpty())
    {
        drawCraftButton (g, copyCodeBtnRc_, y2k::tr ("Copy Desk Code"), folderFont,
                         false, false, false, copyCodeHovered_, pressedId_ == "copy_code");
    }
    drawCraftButton (g, openFolderBtnRc_, y2k::tr ("Open Folder"), folderFont,
                     false, false, ! canOpenFolder, openFolderHovered_, pressedId_ == "open_folder");
}

void ShareCardContent::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    int nextRatio = -1;
    for (size_t i = 0; i < ratioBtns_.size(); ++i)
        if (ratioBtns_[i].bounds.contains (p))
            nextRatio = (int) i;

    int nextFmt = -1;
    for (size_t i = 0; i < formatChips_.size(); ++i)
        if (formatChips_[i].bounds.contains (p))
            nextFmt = (int) i;

    const bool nextClose      = closeBtnRc_.contains (p);
    const bool nextRecapture  = recaptureBtnRc_.contains (p);
    const bool nextCopy       = copyBtnRc_.contains (p);
    const bool nextSave       = saveBtnRc_.contains (p);
    const bool nextCopyCode   = ! copyCodeBtnRc_.isEmpty() && copyCodeBtnRc_.contains (p);
    const bool nextOpenFolder = openFolderBtnRc_.contains (p) && lastSavedFile_.existsAsFile();

    if (nextRatio != hoveredRatioIdx_ || nextFmt != hoveredFormatIdx_
        || nextClose != closeHovered_ || nextRecapture != recaptureHovered_
        || nextCopy != copyHovered_ || nextSave != saveHovered_
        || nextCopyCode != copyCodeHovered_ || nextOpenFolder != openFolderHovered_)
    {
        hoveredRatioIdx_   = nextRatio;
        hoveredFormatIdx_  = nextFmt;
        closeHovered_      = nextClose;
        recaptureHovered_  = nextRecapture;
        copyHovered_       = nextCopy;
        saveHovered_       = nextSave;
        copyCodeHovered_   = nextCopyCode;
        openFolderHovered_ = nextOpenFolder;
        repaint();
    }
}

void ShareCardContent::mouseExit (const juce::MouseEvent&)
{
    if (hoveredRatioIdx_ != -1 || hoveredFormatIdx_ != -1
        || closeHovered_ || recaptureHovered_
        || copyHovered_ || saveHovered_ || copyCodeHovered_ || openFolderHovered_)
    {
        hoveredRatioIdx_   = -1;
        hoveredFormatIdx_  = -1;
        closeHovered_      = false;
        recaptureHovered_  = false;
        copyHovered_       = false;
        saveHovered_       = false;
        copyCodeHovered_   = false;
        openFolderHovered_ = false;
        repaint();
    }
}

void ShareCardContent::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;

    const auto p = e.getPosition();
    if (closeBtnRc_.contains (p))
    {
        pressedId_ = "close";
        repaint();
        return;
    }

    for (size_t i = 0; i < ratioBtns_.size(); ++i)
    {
        if (ratioBtns_[i].bounds.contains (p))
        {
            pressedId_ = "ratio_" + juce::String ((int) i);
            repaint();
            return;
        }
    }

    for (size_t i = 0; i < formatChips_.size(); ++i)
    {
        if (formatChips_[i].bounds.contains (p))
        {
            pressedId_ = "fmt_" + juce::String ((int) i);
            repaint();
            return;
        }
    }

    if (recaptureBtnRc_.contains (p))
    {
        pressedId_ = "recapture";
        repaint();
        return;
    }

    if (copyBtnRc_.contains (p))
    {
        pressedId_ = "copy";
        repaint();
        return;
    }

    if (saveBtnRc_.contains (p))
    {
        pressedId_ = "save";
        repaint();
        return;
    }

    if (! copyCodeBtnRc_.isEmpty() && copyCodeBtnRc_.contains (p))
    {
        pressedId_ = "copy_code";
        repaint();
        return;
    }

    if (openFolderBtnRc_.contains (p) && lastSavedFile_.existsAsFile())
    {
        pressedId_ = "open_folder";
        repaint();
        return;
    }

    if (titleBarRc_.contains (p))
    {
        draggingTitleBar_ = true;
        if (onTitleDragStart)
            onTitleDragStart (e);
    }
}

void ShareCardContent::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingTitleBar_ && onTitleDragMove)
        onTitleDragMove (e);
}

void ShareCardContent::mouseUp (const juce::MouseEvent& e)
{
    draggingTitleBar_ = false;
    if (pressedId_.isEmpty())
        return;

    const auto id = pressedId_;
    pressedId_.clear();
    repaint();

    const auto p = e.getPosition();
    if (id == "close" && closeBtnRc_.contains (p))
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return;
    }

    for (size_t i = 0; i < ratioBtns_.size(); ++i)
    {
        if (id == ("ratio_" + juce::String ((int) i)) && ratioBtns_[i].bounds.contains (p))
        {
            setAspectRatio (ratioBtns_[i].ratio);
            return;
        }
    }

    for (size_t i = 0; i < formatChips_.size(); ++i)
    {
        if (id == ("fmt_" + juce::String ((int) i)) && formatChips_[i].bounds.contains (p))
        {
            setImageFormat (formatChips_[i].format);
            return;
        }
    }

    if (id == "recapture" && recaptureBtnRc_.contains (p))
    {
        triggerRecaptureAction();
        return;
    }

    if (id == "copy" && copyBtnRc_.contains (p))
    {
        triggerCopyAction();
        return;
    }

    if (id == "save" && saveBtnRc_.contains (p))
    {
        triggerSaveImageDialog();
        return;
    }

    if (id == "copy_code" && ! copyCodeBtnRc_.isEmpty() && copyCodeBtnRc_.contains (p))
    {
        triggerCopyShortCodeAction();
        return;
    }

    if (id == "open_folder" && openFolderBtnRc_.contains (p) && lastSavedFile_.existsAsFile())
    {
        openSavedFolder();
        return;
    }
}

bool ShareCardContent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return true;
    }

    const auto mods = key.getModifiers();
    const int  code = key.getKeyCode();
   #if JUCE_MAC
    const bool primaryMod = mods.isCommandDown() && ! mods.isCtrlDown() && ! mods.isAltDown();
   #else
    const bool primaryMod = mods.isCtrlDown() && ! mods.isAltDown();
   #endif
    if (primaryMod && ! mods.isShiftDown() && (code == 'C' || code == 'c'))
    {
        triggerCopyAction();
        return true;
    }
    if (primaryMod && ! mods.isShiftDown() && (code == 'S' || code == 's'))
    {
        triggerSaveImageDialog();
        return true;
    }
    const bool noMods = ! mods.isCtrlDown() && ! mods.isCommandDown() && ! mods.isAltDown();
    if (noMods && (code == 'R' || code == 'r' || code == juce::KeyPress::F5Key))
    {
        return triggerRecaptureAction();
    }
    return false;
}

juce::String ShareCardContent::getTooltip()
{
    if (recaptureHovered_)
        return y2k::help::make (y2k::tr ("Recapture"), y2k::tr ("Re-snapshot your live workspace layout and meters right now."));
    if (copyHovered_)
        return y2k::help::make (y2k::tr ("Copy to Clipboard"), y2k::tr ("Copy the rendered Share Card directly to your clipboard (Ctrl+C / Cmd+C)."));
    if (saveHovered_)
        return y2k::help::make (getSaveButtonTextForTest(), y2k::tr ("Save the full-resolution Share Card in the selected image format (Ctrl+S / Cmd+S)."));
    if (copyCodeHovered_)
        return y2k::help::make (y2k::tr ("Copy Desk Code"), y2k::tr ("Copy a compact Y2K-SET:// desk setup short code so viewers can replicate your layout & colors in 1 click."));
    if (openFolderHovered_)
        return y2k::help::make (y2k::tr ("Open Folder"), y2k::tr ("Reveal the saved Share Card image in your system file explorer."));
    if (hoveredFormatIdx_ >= 0 && hoveredFormatIdx_ < (int) formatChips_.size())
        return y2k::help::make (y2k::tr ("Image Format"), y2k::tr ("Choose lossless PNG, compact high-quality JPG (94%), or WebP image output."));
    if (hoveredRatioIdx_ >= 0 && hoveredRatioIdx_ < (int) ratioBtns_.size())
    {
        switch (ratioBtns_[(size_t) hoveredRatioIdx_].ratio)
        {
            case AspectRatio::landscape16x9:
                return y2k::help::make (y2k::tr ("16:9 Landscape"), y2k::tr ("Export at 1920x1080 widescreen (ideal for Bilibili, Reddit, and X)."));
            case AspectRatio::portrait3x4:
                return y2k::help::make (y2k::tr ("3:4 Portrait"), y2k::tr ("Export at 1440x1920 editorial poster (ideal for Xiaohongshu and Douyin)."));
            case AspectRatio::current:
            default:
                return y2k::help::make (y2k::tr ("Current"), y2k::tr ("Keep your workspace's exact current aspect ratio with crisp Y2K framing."));
        }
    }
    return {};
}

bool ShareCardContent::triggerRecaptureAction()
{
    if (auto cb = callbacks_.onRecaptureRequested)
    {
        statusIsSuccess_ = false;
        statusIsError_   = false;
        statusKind_      = StatusKind::recapturing;
        repaint();
        cb();
        return true;
    }
    regenerateCard();
    rebuildPreviewCache();
    repaint();
    return false;
}

bool ShareCardContent::triggerCopyAction()
{
    if (! rendered_.image.isValid())
        regenerateCard();

    const bool ok = y2k::clipboard::copyImageToSystemClipboard (
        rendered_.image, callbacks_.allowOsClipboardMutation);

    if (ok)
    {
        statusIsSuccess_ = true;
        statusIsError_   = false;
        statusKind_      = StatusKind::copiedOk;
        if (auto cb = callbacks_.onStatusFeedback)
            cb (y2k::tr ("Share card copied to clipboard!"));
        y2k::ach::reportShareCardSaved();
    }
    else
    {
        statusIsSuccess_ = false;
        statusIsError_   = true;
        statusKind_      = StatusKind::copyError;
    }
    repaint();
    return ok;
}

bool ShareCardContent::triggerCopyShortCodeAction()
{
    if (! callbacks_.onCopyShortCodeRequested)
        return false;

    const juce::String msg = callbacks_.onCopyShortCodeRequested();
    if (msg.isNotEmpty())
    {
        statusCustomText_ = msg;
        statusIsSuccess_  = true;
        statusIsError_    = false;
        statusKind_       = StatusKind::codeCopiedOk;
        repaint();
        return true;
    }
    statusCustomText_.clear();
    statusIsSuccess_ = false;
    statusIsError_   = true;
    statusKind_      = StatusKind::codeCopyError;
    repaint();
    return false;
}

bool ShareCardContent::saveCardToFile (const juce::File& rawDestFile)
{
    if (rawDestFile == juce::File {})
        return false;

    if (! rendered_.image.isValid())
        regenerateCard();

    const auto fmt = inferFormatFromExtension (rawDestFile, activeFormat_);
    juce::File dest = rawDestFile;
    if (fmt == ShareCardImageFormat::png && ! dest.hasFileExtension (".png"))
        dest = dest.withFileExtension (".png");
    else if (fmt == ShareCardImageFormat::jpg && ! (dest.hasFileExtension (".jpg") || dest.hasFileExtension (".jpeg")))
        dest = dest.withFileExtension (".jpg");
    else if (fmt == ShareCardImageFormat::webp && ! dest.hasFileExtension (".webp"))
        dest = dest.withFileExtension (".webp");

    const bool saved = writeShareCardImageToFile (rendered_.image, dest, fmt);
    if (saved)
    {
        PinkXP::RememberedFolder::set ("image", dest);
        lastSavedFile_   = dest;
        lastSavedFormat_ = fmt;
        statusIsSuccess_ = true;
        statusIsError_   = false;
        statusKind_      = StatusKind::savedOk;
        statusSavedFile_ = dest.getFileName();
        if (auto cb = callbacks_.onStatusFeedback)
        {
            const juce::String msg = (fmt == ShareCardImageFormat::jpg)  ? y2k::tr ("Saved Desk Share Card JPG!")
                                   : (fmt == ShareCardImageFormat::webp) ? y2k::tr ("Saved Desk Share Card WEBP!")
                                                                         : y2k::tr ("Saved Desk Share Card PNG!");
            cb (msg);
        }
        y2k::ach::reportShareCardSaved();
    }
    else
    {
        statusIsSuccess_ = false;
        statusIsError_   = true;
        statusKind_      = StatusKind::saveError;
        statusSavedFile_.clear();
    }
    repaint();
    return saved;
}

void ShareCardContent::openSavedFolder()
{
    if (lastSavedFile_.existsAsFile())
        lastSavedFile_.revealToUser();
}

void ShareCardContent::triggerSavePngDialog()
{
    triggerSaveImageDialog();
}

void ShareCardContent::triggerSaveImageDialog()
{
    if (! rendered_.image.isValid())
        regenerateCard();

    auto fallbackDir = juce::File::getSpecialLocation (juce::File::userPicturesDirectory);
    if (! fallbackDir.isDirectory())
        fallbackDir = juce::File::getSpecialLocation (juce::File::userDesktopDirectory);

    const auto baseDir = PinkXP::RememberedFolder::get ("image", fallbackDir);
    const auto basePngName = makeDefaultShareCardFilename();
    const auto stem = basePngName.upToLastOccurrenceOf (".", false, false);
    const auto defaultFile = baseDir.getChildFile (stem + formatExtension (activeFormat_));

    const juce::String dlgTitle = (activeFormat_ == ShareCardImageFormat::jpg)  ? y2k::tr ("Save Desk Share Card JPG")
                                : (activeFormat_ == ShareCardImageFormat::webp) ? y2k::tr ("Save Desk Share Card WEBP")
                                                                                : y2k::tr ("Save Desk Share Card PNG");

    fileChooser_ = std::make_unique<juce::FileChooser> (
        dlgTitle,
        defaultFile,
        formatWildcard (activeFormat_));

    juce::Component::SafePointer<ShareCardContent> safe (this);
    const ShareCardImageFormat chosenFmt = activeFormat_;
    const int flags = juce::FileBrowserComponent::saveMode
                    | juce::FileBrowserComponent::canSelectFiles
                    | juce::FileBrowserComponent::warnAboutOverwriting;

    fileChooser_->launchAsync (flags, [safe, chosenFmt] (const juce::FileChooser& chooser)
    {
        auto* self = safe.getComponent();
        if (self == nullptr)
            return;

        auto dest = chooser.getResult();
        if (dest == juce::File {})
            return;

        if (dest.getFileExtension().isEmpty())
            dest = dest.withFileExtension (formatExtension (chosenFmt));

        self->saveCardToFile (dest);
    });
}

juce::Rectangle<int> ShareCardContent::getRatioButtonBoundsForTest (AspectRatio ratio) const
{
    for (const auto& rb : ratioBtns_)
        if (rb.ratio == ratio)
            return rb.bounds;
    return {};
}

juce::Rectangle<int> ShareCardContent::getFormatChipBoundsForTest (ShareCardImageFormat fmt) const
{
    for (const auto& fc : formatChips_)
        if (fc.format == fmt)
            return fc.bounds;
    return {};
}

// ============================================================================
// ShareCardDialog
// ============================================================================
ShareCardDialog::ShareCardDialog (juce::Rectangle<int> anchorScreenBounds,
                                  juce::Image capturedWorkspace,
                                  ShareCardMetadata meta,
                                  ShareCardCallbacks callbacks)
    : juce::DocumentWindow (y2k::tr ("Y2K METER // DESK SHARE CARD"),
                            PinkXP::face,
                            0),
      anchorScreenBounds_ (anchorScreenBounds),
      onCloseRequested_ (callbacks.onCloseRequested)
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (false, false);
    setDropShadowEnabled (false);
    setOpaque (true);

    auto content = std::make_unique<ShareCardContent> (
        std::move (capturedWorkspace), std::move (meta), std::move (callbacks));
    content_ = content.get();

    content_->onTitleDragStart = [this] (const juce::MouseEvent& e)
    {
        dragger_.startDraggingComponent (this, e.getEventRelativeTo (this));
    };
    content_->onTitleDragMove = [this] (const juce::MouseEvent& e)
    {
        dragger_.dragComponent (this, e.getEventRelativeTo (this), nullptr);
    };

    const auto req = content_->computeRequiredSize();
    setContentOwned (content.release(), false);
    setSize (req.x, req.y);
    recenterInAnchorDisplay (anchorScreenBounds_);
    setAlwaysOnTop (true);
    setVisible (true);

   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif

    toFront (true);
    if (content_ != nullptr)
    {
        tooltipWindow_ = std::make_unique<Y2KTooltipWindow> (content_);
        content_->grabKeyboardFocus();
    }
}

ShareCardDialog::~ShareCardDialog()
{
    tooltipWindow_.reset();
}

void ShareCardDialog::updateCapturedWorkspace (juce::Image capturedWorkspace, ShareCardMetadata meta)
{
    if (content_ != nullptr)
        content_->setCapturedWorkspace (std::move (capturedWorkspace), std::move (meta));
}

void ShareCardDialog::refreshLanguageAndTheme()
{
    setName (y2k::tr ("Y2K METER // DESK SHARE CARD"));
    setBackgroundColour (PinkXP::face);
    if (content_ != nullptr)
        content_->refreshLanguageAndTheme();
    repaint();
}

void ShareCardDialog::closeButtonPressed()
{
    if (auto cb = onCloseRequested_)
        cb();
}

void ShareCardDialog::recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds)
{
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = ! anchorScreenBounds.isEmpty()
                           ? displays.getDisplayForRect (anchorScreenBounds)
                           : displays.getPrimaryDisplay();
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();

    const auto work = (disp != nullptr && ! disp->userArea.isEmpty())
                          ? disp->userArea
                          : juce::Rectangle<int> (0, 0, 1280, 720);

    const int w = juce::jmin (getWidth(),  juce::jmax (480, work.getWidth()  - 24));
    const int h = juce::jmin (getHeight(), juce::jmax (380, work.getHeight() - 24));
    setBounds (work.getCentreX() - w / 2, work.getCentreY() - h / 2, w, h);
}

} // namespace y2k::sharecard
