#include "source/ui/modules/ExclusiveFaces.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/modules/LabRenderUtils.h"

#include "source/audio/SupportedAudioFormats.h"
#include "source/i18n/Localisation.h"
#include "source/steam/Y2KAchievements.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/Millennium.h"
#include "source/ui/WinWicImageLoader.h"
#include "source/ui/toys/ToyKit.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace
{
    constexpr int    kTrackCardCoverMaxSide  = 512;
    constexpr size_t kMaxCoverRawBytes       = 192u * 1024u;
    constexpr int    kMaxCoverBase64Length   = 262144;

    int resolveMasterCoverSide (const juce::Image& src) noexcept
    {
        if (! src.isValid())
            return kTrackCardCoverMaxSide;
        const int crop = juce::jmin (src.getWidth(), src.getHeight());
        return juce::jlimit (16, kTrackCardCoverMaxSide, crop);
    }

    bool imageHasNonOpaquePixels (const juce::Image& img)
    {
        if (! img.isValid() || ! img.hasAlphaChannel())
            return false;
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        const int w = img.getWidth();
        const int h = img.getHeight();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (bd.getPixelColour (x, y).getAlpha() < 252)
                    return true;
        return false;
    }

    // 强制转换为 SoftwareImageType 并等比中心裁切高质量重采样到 side x side（纯 CPU，零 Direct2D、零 Image::rescaled）：
    //   · 降采样（crop > side）：预乘 Alpha 面积盒式滤波（INTER_AREA 级抗锯齿，细线条/插画边缘锐利零锯齿、透明 Logo 零黑边）；
    //   · 1:1（crop == side）：无损逐像素拷贝；
    //   · 升采样（crop < side）：预乘 Alpha 双线性插值。
    juce::Image makeSquareSoftwareCover (const juce::Image& src, int targetSide)
    {
        if (! src.isValid() || src.getWidth() <= 0 || src.getHeight() <= 0)
            return {};

        const int side = juce::jlimit (16, kTrackCardCoverMaxSide, targetSide);
        const int sw   = src.getWidth();
        const int sh   = src.getHeight();
        const int crop = juce::jmin (sw, sh);
        const int ox   = (sw - crop) / 2;
        const int oy   = (sh - crop) / 2;

        juce::Image out (juce::Image::ARGB, side, side, true, juce::SoftwareImageType {});
        {
            juce::Image::BitmapData srcBd (src, juce::Image::BitmapData::readOnly);
            juce::Image::BitmapData dstBd (out, juce::Image::BitmapData::writeOnly);

            if (crop == side)
            {
                for (int y = 0; y < side; ++y)
                    for (int x = 0; x < side; ++x)
                        dstBd.setPixelColour (x, y, srcBd.getPixelColour (ox + x, oy + y));
            }
            else if (crop > side)
            {
                const double scale = (double) crop / (double) side;
                for (int y = 0; y < side; ++y)
                {
                    const double sy0 = (double) oy + (double) y * scale;
                    const double sy1 = (double) oy + (double) (y + 1) * scale;
                    const int    iy0 = juce::jlimit (0, sh - 1, (int) std::floor (sy0));
                    const int    iy1 = juce::jlimit (iy0, sh - 1, (int) std::ceil (sy1) - 1);

                    for (int x = 0; x < side; ++x)
                    {
                        const double sx0 = (double) ox + (double) x * scale;
                        const double sx1 = (double) ox + (double) (x + 1) * scale;
                        const int    ix0 = juce::jlimit (0, sw - 1, (int) std::floor (sx0));
                        const int    ix1 = juce::jlimit (ix0, sw - 1, (int) std::ceil (sx1) - 1);

                        double sumW = 0.0, sumA = 0.0, sumR = 0.0, sumG = 0.0, sumB = 0.0;
                        for (int iy = iy0; iy <= iy1; ++iy)
                        {
                            const double wy = juce::jmin (sy1, (double) (iy + 1)) - juce::jmax (sy0, (double) iy);
                            if (wy <= 0.0)
                                continue;
                            for (int ix = ix0; ix <= ix1; ++ix)
                            {
                                const double wx = juce::jmin (sx1, (double) (ix + 1)) - juce::jmax (sx0, (double) ix);
                                if (wx <= 0.0)
                                    continue;
                                const double w = wx * wy;
                                const auto   c = srcBd.getPixelColour (ix, iy);
                                const double af = (double) c.getAlpha() * (1.0 / 255.0);
                                const double wa = w * af;
                                sumW += w;
                                sumA += wa;
                                sumR += wa * (double) c.getRed();
                                sumG += wa * (double) c.getGreen();
                                sumB += wa * (double) c.getBlue();
                            }
                        }

                        if (sumW > 0.0 && sumA > 1.0e-7)
                        {
                            const int a = juce::jlimit (0, 255, (int) std::lround ((sumA / sumW) * 255.0));
                            const int r = juce::jlimit (0, 255, (int) std::lround (sumR / sumA));
                            const int g = juce::jlimit (0, 255, (int) std::lround (sumG / sumA));
                            const int b = juce::jlimit (0, 255, (int) std::lround (sumB / sumA));
                            dstBd.setPixelColour (x, y, juce::Colour::fromRGBA ((uint8_t) r, (uint8_t) g, (uint8_t) b, (uint8_t) a));
                        }
                        else
                        {
                            dstBd.setPixelColour (x, y, juce::Colour ((juce::uint32) 0));
                        }
                    }
                }
            }
            else
            {
                const double scale = (double) crop / (double) side;
                for (int y = 0; y < side; ++y)
                {
                    const double sy = (double) oy + ((double) y + 0.5) * scale - 0.5;
                    const int    y0 = juce::jlimit (0, sh - 1, (int) std::floor (sy));
                    const int    y1 = juce::jlimit (0, sh - 1, y0 + 1);
                    const double fy = juce::jlimit (0.0, 1.0, sy - (double) y0);

                    for (int x = 0; x < side; ++x)
                    {
                        const double sx = (double) ox + ((double) x + 0.5) * scale - 0.5;
                        const int    x0 = juce::jlimit (0, sw - 1, (int) std::floor (sx));
                        const int    x1 = juce::jlimit (0, sw - 1, x0 + 1);
                        const double fx = juce::jlimit (0.0, 1.0, sx - (double) x0);

                        const double w00 = (1.0 - fx) * (1.0 - fy);
                        const double w10 = fx * (1.0 - fy);
                        const double w01 = (1.0 - fx) * fy;
                        const double w11 = fx * fy;

                        const auto c00 = srcBd.getPixelColour (x0, y0);
                        const auto c10 = srcBd.getPixelColour (x1, y0);
                        const auto c01 = srcBd.getPixelColour (x0, y1);
                        const auto c11 = srcBd.getPixelColour (x1, y1);

                        const double a00 = w00 * (double) c00.getAlpha() * (1.0 / 255.0);
                        const double a10 = w10 * (double) c10.getAlpha() * (1.0 / 255.0);
                        const double a01 = w01 * (double) c01.getAlpha() * (1.0 / 255.0);
                        const double a11 = w11 * (double) c11.getAlpha() * (1.0 / 255.0);
                        const double sumA = a00 + a10 + a01 + a11;

                        if (sumA > 1.0e-7)
                        {
                            const int a = juce::jlimit (0, 255, (int) std::lround (sumA * 255.0));
                            const int r = juce::jlimit (0, 255, (int) std::lround ((a00 * c00.getRed()   + a10 * c10.getRed()   + a01 * c01.getRed()   + a11 * c11.getRed())   / sumA));
                            const int g = juce::jlimit (0, 255, (int) std::lround ((a00 * c00.getGreen() + a10 * c10.getGreen() + a01 * c01.getGreen() + a11 * c11.getGreen()) / sumA));
                            const int b = juce::jlimit (0, 255, (int) std::lround ((a00 * c00.getBlue()  + a10 * c10.getBlue()  + a01 * c01.getBlue()  + a11 * c11.getBlue())  / sumA));
                            dstBd.setPixelColour (x, y, juce::Colour::fromRGBA ((uint8_t) r, (uint8_t) g, (uint8_t) b, (uint8_t) a));
                        }
                        else
                        {
                            dstBd.setPixelColour (x, y, juce::Colour ((juce::uint32) 0));
                        }
                    }
                }
            }
        }
        return out;
    }

    juce::String encodeCoverToCompactBase64 (const juce::Image& src)
    {
        if (! src.isValid())
            return {};

        const int nativeSide = resolveMasterCoverSide (src);
        const bool hasAlpha  = imageHasNonOpaquePixels (src);

        auto tryPng = [&] (int side, size_t maxBytes) -> juce::String
        {
            const int effSide = juce::jmin (nativeSide, side);
            const auto thumb = (src.getWidth() == effSide && src.getHeight() == effSide)
                                   ? src
                                   : makeSquareSoftwareCover (src, effSide);
            juce::MemoryOutputStream mos;
            juce::PNGImageFormat png;
            if (png.writeImageToStream (thumb, mos) && mos.getDataSize() > 0 && mos.getDataSize() <= maxBytes)
                return juce::Base64::toBase64 (mos.getData(), mos.getDataSize());
            return {};
        };

        auto tryJpeg = [&] (int side, float quality, size_t maxBytes) -> juce::String
        {
            const int effSide = juce::jmin (nativeSide, side);
            const auto thumb = (src.getWidth() == effSide && src.getHeight() == effSide)
                                   ? src
                                   : makeSquareSoftwareCover (src, effSide);
            juce::MemoryOutputStream mos;
            juce::JPEGImageFormat jpg;
            jpg.setQuality (quality);
            if (jpg.writeImageToStream (thumb, mos) && mos.getDataSize() > 0 && mos.getDataSize() <= maxBytes)
                return juce::Base64::toBase64 (mos.getData(), mos.getDataSize());
            return {};
        };

        if (hasAlpha)
        {
            // 带透明通道的制作人 Logo：优先保留无损 PNG（512 -> 384 -> 256 -> 192 -> 128 -> 96 -> 64）
            static constexpr int kAlphaPngSides[] = { 512, 384, 256, 192, 128, 96, 64 };
            int lastSide = -1;
            for (int side : kAlphaPngSides)
            {
                const int eff = juce::jmin (nativeSide, side);
                if (eff == lastSide) continue;
                lastSide = eff;
                if (auto b64 = tryPng (eff, kMaxCoverRawBytes); b64.isNotEmpty())
                    return b64;
            }
        }
        else
        {
            // 不透明小图/像素 Logo（<=256px 且无损 PNG <= 96 KB）：优先无损 PNG
            if (nativeSide <= 256)
            {
                if (auto b64 = tryPng (nativeSide, 96u * 1024u); b64.isNotEmpty())
                    return b64;
            }

            // 不透明高清封面/插画：优先高画质 512px JPEG（4K 导出与 200% DPI 下依然锐利，体积仅 ~50-110 KB）
            const struct JpegAttempt { int side; float quality; } kHighResJpeg[] = {
                { 512, 0.94f },
                { 512, 0.88f },
                { 384, 0.90f },
                { 256, 0.88f },
                { 192, 0.84f },
                { 128, 0.80f },
                {  96, 0.78f },
                {  64, 0.72f }
            };
            for (const auto& ja : kHighResJpeg)
            {
                if (auto b64 = tryJpeg (ja.side, ja.quality, kMaxCoverRawBytes); b64.isNotEmpty())
                    return b64;
            }
        }

        // 兜底：极端情况压缩回低尺寸 JPEG，确保绝不静默丢图
        if (auto b64 = tryJpeg (128, 0.78f, kMaxCoverRawBytes); b64.isNotEmpty())
            return b64;
        return tryJpeg (64, 0.72f, kMaxCoverRawBytes);
    }

    juce::Image decodeRawCoverBytes (const void* data, size_t sizeBytes, int maxSide = 4096)
    {
        if (! TrackCardModule::validateCoverImageHeaderBytes (data, sizeBytes, maxSide, 8u * 1024u * 1024u))
            return {};

        // 1) Try JUCE built-in ImageFileFormat first, then cross-platform native fallback
        //    (Windows WIC / macOS ImageIO via decodeMemorySafe) for .webp / .bmp cover art.
        if (auto raw = juce::ImageFileFormat::loadFrom (data, sizeBytes); raw.isValid())
            return makeSquareSoftwareCover (raw, resolveMasterCoverSide (raw));

        if (auto nativeImg = y2k::winwic::decodeMemorySafe (data, sizeBytes, maxSide); nativeImg.isValid())
            return makeSquareSoftwareCover (nativeImg, resolveMasterCoverSide (nativeImg));

        return {};
    }

    juce::Image decodeCoverFromBase64 (const juce::String& b64)
    {
        if (b64.isEmpty() || b64.length() > kMaxCoverBase64Length)
            return {};

        juce::MemoryOutputStream decoded;
        if (! juce::Base64::convertFromBase64 (decoded, b64) || decoded.getDataSize() < 16)
            return {};

        if (! TrackCardModule::validateCoverImageHeaderBytes (decoded.getData(), decoded.getDataSize(), 4096, 2u * 1024u * 1024u))
            return {};

        return decodeRawCoverBytes (decoded.getData(), decoded.getDataSize(), 1024);
    }

    // ------------------------------------------------------------------
    // 音频标签与内嵌封面解析器（ID3v2.2/2.3/2.4、FLAC、MP4/M4A、WAV RIFF、Ogg/Opus）
    // ------------------------------------------------------------------
    struct ParsedAudioMetadata
    {
        juce::String title;
        juce::String artist;
        juce::Image  coverArt;
    };

    uint16_t readBE16 (const uint8_t* p) noexcept
    {
        return (uint16_t) (((uint16_t) p[0] << 8) | (uint16_t) p[1]);
    }

    uint32_t readBE24 (const uint8_t* p) noexcept
    {
        return ((uint32_t) p[0] << 16) | ((uint32_t) p[1] << 8) | (uint32_t) p[2];
    }

    uint32_t readBE32 (const uint8_t* p) noexcept
    {
        return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16)
             | ((uint32_t) p[2] << 8)  | (uint32_t) p[3];
    }

    uint64_t readBE64 (const uint8_t* p) noexcept
    {
        return ((uint64_t) readBE32 (p) << 32) | (uint64_t) readBE32 (p + 4);
    }

    uint32_t readLE32 (const uint8_t* p) noexcept
    {
        return (uint32_t) p[0] | ((uint32_t) p[1] << 8)
             | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
    }

    uint32_t readSyncsafe32 (const uint8_t* p) noexcept
    {
        return ((uint32_t) (p[0] & 0x7Fu) << 21)
             | ((uint32_t) (p[1] & 0x7Fu) << 14)
             | ((uint32_t) (p[2] & 0x7Fu) << 7)
             |  (uint32_t) (p[3] & 0x7Fu);
    }

    juce::String cleanMetadataText (const juce::String& s)
    {
        juce::String out;
        out.preallocateBytes ((size_t) s.getNumBytesAsUTF8() + 4);
        for (auto it = s.getCharPointer(); ! it.isEmpty(); ++it)
        {
            const juce::juce_wchar ch = *it;
            if (ch == 0)
                break;
            if (ch >= 0x20 || ch == '\t')
                out << juce::String::charToString (ch);
        }
        return out.trim();
    }

    juce::String decodeId3TextPayload (const uint8_t* data, size_t len)
    {
        if (data == nullptr || len < 2)
            return {};

        const uint8_t enc = data[0];
        const uint8_t* ptr = data + 1;
        size_t rem = len - 1;

        if (enc == 3) // UTF-8
        {
            while (rem > 0 && ptr[rem - 1] == 0)
                --rem;
            return cleanMetadataText (juce::String::fromUTF8 ((const char*) ptr, (int) rem));
        }

        if (enc == 1 || enc == 2) // UTF-16 with BOM (1) or UTF-16BE (2)
        {
            bool littleEndian = false;
            if (enc == 1 && rem >= 2)
            {
                if (ptr[0] == 0xFFu && ptr[1] == 0xFEu)
                {
                    littleEndian = true;
                    ptr += 2;
                    rem -= 2;
                }
                else if (ptr[0] == 0xFEu && ptr[1] == 0xFFu)
                {
                    littleEndian = false;
                    ptr += 2;
                    rem -= 2;
                }
            }

            juce::MemoryOutputStream utf8Out;
            for (size_t i = 0; i + 1 < rem; i += 2)
            {
                uint16_t u16 = littleEndian
                                   ? (uint16_t) ((uint16_t) ptr[i] | ((uint16_t) ptr[i + 1] << 8))
                                   : (uint16_t) (((uint16_t) ptr[i] << 8) | (uint16_t) ptr[i + 1]);
                if (u16 == 0)
                    break;

                uint32_t cp = u16;
                if (u16 >= 0xD800u && u16 <= 0xDBFFu && i + 3 < rem)
                {
                    const uint16_t lo = littleEndian
                                            ? (uint16_t) ((uint16_t) ptr[i + 2] | ((uint16_t) ptr[i + 3] << 8))
                                            : (uint16_t) (((uint16_t) ptr[i + 2] << 8) | (uint16_t) ptr[i + 3]);
                    if (lo >= 0xDC00u && lo <= 0xDFFFu)
                    {
                        cp = 0x10000u + (((uint32_t) (u16 - 0xD800u) << 10) | (uint32_t) (lo - 0xDC00u));
                        i += 2;
                    }
                }
                const auto chStr = juce::String::charToString ((juce::juce_wchar) cp);
                utf8Out.write (chStr.toRawUTF8(), strlen (chStr.toRawUTF8()));
            }
            return cleanMetadataText (juce::String::fromUTF8 ((const char*) utf8Out.getData(), (int) utf8Out.getDataSize()));
        }

        // enc == 0 (ISO-8859-1; if valid UTF-8, prefer UTF-8)
        while (rem > 0 && ptr[rem - 1] == 0)
            --rem;
        if (juce::CharPointer_UTF8::isValidString ((const char*) ptr, (int) rem))
            return cleanMetadataText (juce::String::fromUTF8 ((const char*) ptr, (int) rem));

        juce::String latin;
        for (size_t i = 0; i < rem && ptr[i] != 0; ++i)
            latin << juce::String::charToString ((juce::juce_wchar) ptr[i]);
        return cleanMetadataText (latin);
    }

    std::vector<uint8_t> removeId3Unsync (const uint8_t* src, size_t len)
    {
        std::vector<uint8_t> out;
        out.reserve (len);
        for (size_t i = 0; i < len; ++i)
        {
            out.push_back (src[i]);
            if (src[i] == 0xFFu && i + 1 < len && src[i + 1] == 0x00u)
                ++i;
        }
        return out;
    }

    bool looksLikeId3FrameHeaderOrEnd (const uint8_t* buf, size_t totalLen, size_t offset) noexcept
    {
        if (offset == totalLen)
            return true;
        if (offset > totalLen)
            return false;
        if (buf[offset] == 0)
            return true;
        if (offset + 10 > totalLen)
            return false;
        for (size_t k = 0; k < 4; ++k)
        {
            const uint8_t c = buf[offset + k];
            if (! ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
                return false;
        }
        return true;
    }

    void parseId3v2Bytes (const uint8_t* tagBuf, size_t tagTotalLen, ParsedAudioMetadata& out, bool& outHasFrontCover)
    {
        if (tagBuf == nullptr || tagTotalLen < 10 || std::memcmp (tagBuf, "ID3", 3) != 0)
            return;

        const uint8_t verMajor = tagBuf[3];
        const uint8_t hdrFlags = tagBuf[5];
        if (verMajor < 2 || verMajor > 4)
            return;

        const uint32_t declaredSize = readSyncsafe32 (tagBuf + 6);
        const size_t bodyEnd = juce::jmin (tagTotalLen, (size_t) 10u + (size_t) declaredSize);
        if (bodyEnd <= 10)
            return;

        std::vector<uint8_t> globalUnsyncStorage;
        const uint8_t* body = tagBuf + 10;
        size_t bodyLen = bodyEnd - 10;

        if ((hdrFlags & 0x80u) != 0 && verMajor <= 3)
        {
            globalUnsyncStorage = removeId3Unsync (body, bodyLen);
            body    = globalUnsyncStorage.data();
            bodyLen = globalUnsyncStorage.size();
        }

        size_t pos = 0;
        if ((hdrFlags & 0x40u) != 0 && bodyLen >= 4)
        {
            if (verMajor == 4)
            {
                const uint32_t extLen = readSyncsafe32 (body);
                if (extLen >= 6 && extLen <= bodyLen)
                    pos = extLen;
            }
            else if (verMajor == 3)
            {
                const uint32_t extLen = readBE32 (body);
                if (extLen + 4u <= bodyLen)
                    pos = (size_t) extLen + 4u;
            }
        }

        juce::String albumArtistFallback;

        if (verMajor == 2)
        {
            while (pos + 6 <= bodyLen)
            {
                if (body[pos] == 0)
                    break;
                const char id[4] = { (char) body[pos], (char) body[pos + 1], (char) body[pos + 2], '\0' };
                const uint32_t frameLen = readBE24 (body + pos + 3);
                pos += 6;
                if (frameLen == 0 || pos + frameLen > bodyLen)
                    break;

                const uint8_t* fp = body + pos;
                if (std::strcmp (id, "TT2") == 0 && out.title.isEmpty())
                    out.title = decodeId3TextPayload (fp, frameLen);
                else if (std::strcmp (id, "TP1") == 0 && out.artist.isEmpty())
                    out.artist = decodeId3TextPayload (fp, frameLen);
                else if (std::strcmp (id, "TP2") == 0 && albumArtistFallback.isEmpty())
                    albumArtistFallback = decodeId3TextPayload (fp, frameLen);
                else if (std::strcmp (id, "PIC") == 0 && frameLen > 6 && (! out.coverArt.isValid() || ! outHasFrontCover))
                {
                    const uint8_t enc = fp[0];
                    const uint8_t picType = fp[4];
                    size_t dPos = 5;
                    if (enc == 1 || enc == 2)
                    {
                        while (dPos + 1 < frameLen && ! (fp[dPos] == 0 && fp[dPos + 1] == 0))
                            dPos += 2;
                        dPos += 2;
                    }
                    else
                    {
                        while (dPos < frameLen && fp[dPos] != 0)
                            ++dPos;
                        ++dPos;
                    }
                    if (dPos < frameLen)
                    {
                        auto img = decodeRawCoverBytes (fp + dPos, frameLen - dPos);
                        if (img.isValid())
                        {
                            out.coverArt = img;
                            if (picType == 3)
                                outHasFrontCover = true;
                        }
                    }
                }
                pos += frameLen;
            }
        }
        else
        {
            while (pos + 10 <= bodyLen)
            {
                if (body[pos] == 0)
                    break;

                const char id[5] = {
                    (char) body[pos], (char) body[pos + 1],
                    (char) body[pos + 2], (char) body[pos + 3], '\0'
                };
                const uint8_t* szBytes = body + pos + 4;
                uint32_t frameLen = 0;
                if (verMajor == 4)
                {
                    const bool hasHighBit = ((szBytes[0] | szBytes[1] | szBytes[2] | szBytes[3]) & 0x80u) != 0;
                    const uint32_t syncLen = readSyncsafe32 (szBytes);
                    const uint32_t beLen   = readBE32 (szBytes);
                    if (hasHighBit && pos + 10u + (size_t) beLen <= bodyLen)
                    {
                        frameLen = beLen;
                    }
                    else if (! looksLikeId3FrameHeaderOrEnd (body, bodyLen, pos + 10u + (size_t) syncLen)
                             && pos + 10u + (size_t) beLen <= bodyLen
                             && looksLikeId3FrameHeaderOrEnd (body, bodyLen, pos + 10u + (size_t) beLen))
                    {
                        frameLen = beLen;
                    }
                    else
                    {
                        frameLen = syncLen;
                    }
                }
                else
                {
                    frameLen = readBE32 (szBytes);
                }

                const uint8_t flag1 = body[pos + 9];
                pos += 10;
                if (frameLen == 0 || pos + frameLen > bodyLen)
                    break;

                const uint8_t* fp = body + pos;
                size_t fLen = frameLen;
                std::vector<uint8_t> frameUnsync;

                if (verMajor == 4)
                {
                    if ((flag1 & 0x01u) != 0) // Data length indicator
                    {
                        if (fLen < 4) { pos += frameLen; continue; }
                        fp   += 4;
                        fLen -= 4;
                    }
                    if ((flag1 & 0x02u) != 0 || (hdrFlags & 0x80u) != 0)
                    {
                        frameUnsync = removeId3Unsync (fp, fLen);
                        fp   = frameUnsync.data();
                        fLen = frameUnsync.size();
                    }
                }

                if (std::strcmp (id, "TIT2") == 0 && out.title.isEmpty())
                {
                    out.title = decodeId3TextPayload (fp, fLen);
                }
                else if (std::strcmp (id, "TPE1") == 0 && out.artist.isEmpty())
                {
                    out.artist = decodeId3TextPayload (fp, fLen);
                }
                else if (std::strcmp (id, "TPE2") == 0 && albumArtistFallback.isEmpty())
                {
                    albumArtistFallback = decodeId3TextPayload (fp, fLen);
                }
                else if (std::strcmp (id, "APIC") == 0 && fLen > 4 && (! out.coverArt.isValid() || ! outHasFrontCover))
                {
                    const uint8_t enc = fp[0];
                    size_t cursor = 1;
                    while (cursor < fLen && fp[cursor] != 0)
                        ++cursor;
                    const juce::String mime = juce::String::fromUTF8 ((const char*) (fp + 1), (int) (cursor - 1)).trim();
                    if (cursor < fLen && mime != "-->")
                    {
                        ++cursor; // skip mime NUL
                        if (cursor < fLen)
                        {
                            const uint8_t picType = fp[cursor++];
                            if (enc == 1 || enc == 2)
                            {
                                while (cursor + 1 < fLen && ! (fp[cursor] == 0 && fp[cursor + 1] == 0))
                                    cursor += 2;
                                cursor += 2;
                            }
                            else
                            {
                                while (cursor < fLen && fp[cursor] != 0)
                                    ++cursor;
                                ++cursor;
                            }

                            if (cursor < fLen)
                            {
                                auto img = decodeRawCoverBytes (fp + cursor, fLen - cursor);
                                if (img.isValid())
                                {
                                    out.coverArt = img;
                                    if (picType == 3)
                                        outHasFrontCover = true;
                                }
                            }
                        }
                    }
                }

                pos += frameLen;
            }
        }

        if (out.artist.isEmpty() && albumArtistFallback.isNotEmpty())
            out.artist = albumArtistFallback;
    }

    void parseFlacPictureBlock (const uint8_t* data, size_t len, ParsedAudioMetadata& out, bool& outHasFrontCover)
    {
        if (data == nullptr || len < 32)
            return;
        if (out.coverArt.isValid() && outHasFrontCover)
            return;

        size_t pos = 0;
        const uint32_t picType = readBE32 (data + pos); pos += 4;
        const uint32_t mimeLen = readBE32 (data + pos); pos += 4;
        if (mimeLen > len - pos)
            return;
        const juce::String mime = juce::String::fromUTF8 ((const char*) (data + pos), (int) mimeLen).trim();
        pos += mimeLen;
        if (mime == "-->" || pos + 4 > len)
            return;

        const uint32_t descLen = readBE32 (data + pos); pos += 4;
        if (descLen > len - pos)
            return;
        pos += descLen;
        if (pos + 20 > len)
            return;

        pos += 16; // width, height, color depth, indexed color count
        const uint32_t imgLen = readBE32 (data + pos); pos += 4;
        if (imgLen == 0 || imgLen > len - pos)
            return;

        auto img = decodeRawCoverBytes (data + pos, imgLen);
        if (img.isValid())
        {
            out.coverArt = img;
            if (picType == 3)
                outHasFrontCover = true;
        }
    }

    void parseVorbisCommentBytes (const uint8_t* data, size_t len, ParsedAudioMetadata& out, bool& outHasFrontCover)
    {
        if (data == nullptr || len < 8)
            return;

        size_t pos = 0;
        const uint32_t vendorLen = readLE32 (data + pos); pos += 4;
        if (vendorLen > len - pos)
            return;
        pos += vendorLen;
        if (pos + 4 > len)
            return;

        const uint32_t count = juce::jmin<uint32_t> (readLE32 (data + pos), 4096u);
        pos += 4;

        juce::String albumArtistFallback;
        for (uint32_t i = 0; i < count && pos + 4 <= len; ++i)
        {
            const uint32_t cLen = readLE32 (data + pos); pos += 4;
            if (cLen > len - pos)
                break;

            const uint8_t* cPtr = data + pos;
            pos += cLen;

            const void* eqPtr = std::memchr (cPtr, '=', cLen);
            if (eqPtr == nullptr)
                continue;

            const size_t keyLen = (size_t) ((const uint8_t*) eqPtr - cPtr);
            const size_t valLen = cLen - keyLen - 1;
            const auto key = juce::String::fromUTF8 ((const char*) cPtr, (int) keyLen).trim().toUpperCase();

            if (key == "METADATA_BLOCK_PICTURE" && (! out.coverArt.isValid() || ! outHasFrontCover))
            {
                const auto b64 = juce::String::fromUTF8 ((const char*) cPtr + (int) keyLen + 1, (int) valLen).trim();
                juce::MemoryOutputStream picBytes;
                if (b64.length() <= 12 * 1024 * 1024 && juce::Base64::convertFromBase64 (picBytes, b64))
                    parseFlacPictureBlock ((const uint8_t*) picBytes.getData(), picBytes.getDataSize(), out, outHasFrontCover);
                continue;
            }

            const auto val = cleanMetadataText (
                juce::String::fromUTF8 ((const char*) cPtr + (int) keyLen + 1, (int) valLen));
            if (val.isEmpty())
                continue;

            if (key == "TITLE" && out.title.isEmpty())
                out.title = val;
            else if (key == "ARTIST" && out.artist.isEmpty())
                out.artist = val;
            else if ((key == "ALBUMARTIST" || key == "ALBUM ARTIST") && albumArtistFallback.isEmpty())
                albumArtistFallback = val;
        }

        if (out.artist.isEmpty() && albumArtistFallback.isNotEmpty())
            out.artist = albumArtistFallback;
    }

    void parseFlacStream (juce::FileInputStream& fin, int64_t flacMagicOffset, ParsedAudioMetadata& out, bool& outHasFrontCover)
    {
        const int64_t totalLen = fin.getTotalLength();
        if (flacMagicOffset + 8 > totalLen)
            return;

        fin.setPosition (flacMagicOffset);
        uint8_t magic[4] {};
        if (fin.read (magic, 4) != 4 || std::memcmp (magic, "fLaC", 4) != 0)
            return;

        for (int blk = 0; blk < 128 && ! fin.isExhausted(); ++blk)
        {
            uint8_t hdr[4] {};
            if (fin.read (hdr, 4) != 4)
                break;

            const bool isLast     = (hdr[0] & 0x80u) != 0;
            const uint8_t blkType = (hdr[0] & 0x7Fu);
            const uint32_t blkLen = readBE24 (hdr + 1);
            const int64_t blkPos  = fin.getPosition();
            if (blkPos + (int64_t) blkLen > totalLen)
                break;

            if ((blkType == 4 || blkType == 6) && blkLen > 0 && blkLen <= 12u * 1024u * 1024u)
            {
                std::vector<uint8_t> buf (blkLen);
                if (fin.read (buf.data(), (int) blkLen) == (int) blkLen)
                {
                    if (blkType == 4)
                        parseVorbisCommentBytes (buf.data(), buf.size(), out, outHasFrontCover);
                    else
                        parseFlacPictureBlock (buf.data(), buf.size(), out, outHasFrontCover);
                }
            }

            if (isLast)
                break;
            fin.setPosition (blkPos + (int64_t) blkLen);
        }
    }

    void parseMp4IlstBytes (const uint8_t* data, size_t len, ParsedAudioMetadata& out)
    {
        size_t pos = 0;
        juce::String albumArtistFallback;

        while (pos + 8 <= len)
        {
            uint64_t atomSize = readBE32 (data + pos);
            const uint8_t* type = data + pos + 4;
            size_t hdrLen = 8;
            if (atomSize == 1)
            {
                if (pos + 16 > len) break;
                atomSize = readBE64 (data + pos + 8);
                hdrLen = 16;
            }
            else if (atomSize == 0)
            {
                atomSize = len - pos;
            }
            if (atomSize < hdrLen || pos + atomSize > len)
                break;

            const bool isNam  = (type[0] == 0xA9u && type[1] == 'n' && type[2] == 'a' && type[3] == 'm');
            const bool isArt  = (type[0] == 0xA9u && type[1] == 'A' && type[2] == 'R' && type[3] == 'T');
            const bool isAArt = (std::memcmp (type, "aART", 4) == 0);
            const bool isCovr = (std::memcmp (type, "covr", 4) == 0);

            if (isNam || isArt || isAArt || isCovr)
            {
                size_t inner = pos + hdrLen;
                const size_t itemEnd = pos + (size_t) atomSize;
                while (inner + 16 <= itemEnd)
                {
                    const uint32_t dSize = readBE32 (data + inner);
                    if (dSize < 16 || inner + dSize > itemEnd)
                        break;

                    if (std::memcmp (data + inner + 4, "data", 4) == 0)
                    {
                        const uint32_t dataType = readBE32 (data + inner + 8);
                        const uint8_t* valPtr   = data + inner + 16;
                        const size_t   valLen   = dSize - 16;

                        if ((isNam || isArt || isAArt) && valLen > 0)
                        {
                            juce::String txt;
                            if (dataType == 2) // UTF-16BE
                            {
                                std::vector<uint8_t> tmp (valLen + 1);
                                tmp[0] = 2; // ID3 UTF-16BE marker
                                std::memcpy (tmp.data() + 1, valPtr, valLen);
                                txt = decodeId3TextPayload (tmp.data(), tmp.size());
                            }
                            else
                            {
                                txt = cleanMetadataText (juce::String::fromUTF8 ((const char*) valPtr, (int) valLen));
                            }

                            if (isNam && out.title.isEmpty())
                                out.title = txt;
                            else if (isArt && out.artist.isEmpty())
                                out.artist = txt;
                            else if (isAArt && albumArtistFallback.isEmpty())
                                albumArtistFallback = txt;
                        }
                        else if (isCovr && valLen >= 12 && ! out.coverArt.isValid())
                        {
                            auto img = decodeRawCoverBytes (valPtr, valLen);
                            if (img.isValid())
                                out.coverArt = img;
                        }
                    }
                    inner += dSize;
                }
            }

            pos += (size_t) atomSize;
        }

        if (out.artist.isEmpty() && albumArtistFallback.isNotEmpty())
            out.artist = albumArtistFallback;
    }

    void walkMp4Atoms (juce::FileInputStream& fin, int64_t start, int64_t end, int depth, ParsedAudioMetadata& out)
    {
        if (depth > 6 || start >= end)
            return;

        int64_t pos = start;
        for (int iter = 0; iter < 256 && pos + 8 <= end; ++iter)
        {
            fin.setPosition (pos);
            uint8_t hdr[16] {};
            if (fin.read (hdr, 8) != 8)
                break;

            int64_t boxSize = (int64_t) readBE32 (hdr);
            int64_t hdrSize = 8;
            if (boxSize == 1)
            {
                if (fin.read (hdr + 8, 8) != 8)
                    break;
                const uint64_t ext = readBE64 (hdr + 8);
                if (ext > (uint64_t) (end - pos))
                    break;
                boxSize = (int64_t) ext;
                hdrSize = 16;
            }
            else if (boxSize == 0)
            {
                boxSize = end - pos;
            }

            if (boxSize < hdrSize || pos + boxSize > end)
                break;

            const char* t = (const char*) (hdr + 4);
            if (std::memcmp (t, "moov", 4) == 0 || std::memcmp (t, "udta", 4) == 0)
            {
                walkMp4Atoms (fin, pos + hdrSize, pos + boxSize, depth + 1, out);
            }
            else if (std::memcmp (t, "meta", 4) == 0)
            {
                // FullBox meta has 4-byte version/flags unless QuickTime child box starts immediately
                int64_t childStart = pos + hdrSize + 4;
                if (pos + hdrSize + 8 <= pos + boxSize)
                {
                    fin.setPosition (pos + hdrSize + 4);
                    uint8_t peek4[4] {};
                    if (fin.read (peek4, 4) == 4
                        && (std::memcmp (peek4, "hdlr", 4) == 0 || std::memcmp (peek4, "ilst", 4) == 0))
                    {
                        childStart = pos + hdrSize;
                    }
                }
                if (childStart < pos + boxSize)
                    walkMp4Atoms (fin, childStart, pos + boxSize, depth + 1, out);
            }
            else if (std::memcmp (t, "ilst", 4) == 0)
            {
                const int64_t payloadLen = boxSize - hdrSize;
                if (payloadLen > 0 && payloadLen <= 16ll * 1024ll * 1024ll)
                {
                    fin.setPosition (pos + hdrSize);
                    std::vector<uint8_t> ilst ((size_t) payloadLen);
                    if (fin.read (ilst.data(), (int) payloadLen) == (int) payloadLen)
                        parseMp4IlstBytes (ilst.data(), ilst.size(), out);
                }
                return;
            }

            pos += boxSize;
        }
    }

    void parseRiffWavMetadata (juce::FileInputStream& fin, ParsedAudioMetadata& out, bool& outHasFrontCover)
    {
        const int64_t totalLen = fin.getTotalLength();
        if (totalLen < 12)
            return;

        fin.setPosition (0);
        uint8_t riff[12] {};
        if (fin.read (riff, 12) != 12 || std::memcmp (riff, "RIFF", 4) != 0 || std::memcmp (riff + 8, "WAVE", 4) != 0)
            return;

        int64_t pos = 12;
        for (int ck = 0; ck < 64 && pos + 8 <= totalLen; ++ck)
        {
            fin.setPosition (pos);
            uint8_t chdr[8] {};
            if (fin.read (chdr, 8) != 8)
                break;

            const uint32_t cSize = readLE32 (chdr + 4);
            const int64_t dataStart = pos + 8;
            if (dataStart + (int64_t) cSize > totalLen)
                break;

            if ((std::memcmp (chdr, "ID3 ", 4) == 0 || std::memcmp (chdr, "id3 ", 4) == 0)
                && cSize >= 10 && cSize <= 16u * 1024u * 1024u)
            {
                std::vector<uint8_t> id3Buf (cSize);
                if (fin.read (id3Buf.data(), (int) cSize) == (int) cSize)
                    parseId3v2Bytes (id3Buf.data(), id3Buf.size(), out, outHasFrontCover);
            }
            else if (std::memcmp (chdr, "LIST", 4) == 0 && cSize >= 4 && cSize <= 256u * 1024u)
            {
                std::vector<uint8_t> listBuf (cSize);
                if (fin.read (listBuf.data(), (int) cSize) == (int) cSize
                    && std::memcmp (listBuf.data(), "INFO", 4) == 0)
                {
                    size_t lp = 4;
                    while (lp + 8 <= listBuf.size())
                    {
                        const uint32_t subLen = readLE32 (listBuf.data() + lp + 4);
                        if (lp + 8 + subLen > listBuf.size())
                            break;
                        const auto val = cleanMetadataText (
                            juce::String::fromUTF8 ((const char*) (listBuf.data() + lp + 8), (int) subLen));
                        if (std::memcmp (listBuf.data() + lp, "INAM", 4) == 0 && out.title.isEmpty() && val.isNotEmpty())
                            out.title = val;
                        else if (std::memcmp (listBuf.data() + lp, "IART", 4) == 0 && out.artist.isEmpty() && val.isNotEmpty())
                            out.artist = val;
                        lp += 8 + subLen + (subLen & 1u);
                    }
                }
            }

            pos = dataStart + (int64_t) cSize + ((int64_t) cSize & 1ll);
        }
    }

    ParsedAudioMetadata extractAudioFileMetadata (const juce::File& audioFile)
    {
        ParsedAudioMetadata out;
        juce::FileInputStream fin (audioFile);
        if (! fin.openedOk())
            return out;

        const int64_t totalLen = fin.getTotalLength();
        if (totalLen < 10)
            return out;

        uint8_t head[12] {};
        const int headRead = fin.read (head, (int) juce::jmin<int64_t> (12, totalLen));
        if (headRead < 10)
            return out;

        bool hasFrontCover = false;
        int64_t postId3Offset = 0;

        // 1) Leading ID3v2 header (MP3, or ID3-prefixed FLAC/AAC/WAV)
        if (std::memcmp (head, "ID3", 3) == 0 && head[3] >= 2 && head[3] <= 4
            && ((head[6] | head[7] | head[8] | head[9]) & 0x80u) == 0)
        {
            const uint32_t id3Payload = readSyncsafe32 (head + 6);
            const int64_t id3Total = 10ll + (int64_t) id3Payload + ((head[5] & 0x10u) ? 10ll : 0ll);
            const int64_t toRead = juce::jmin<int64_t> (juce::jmin<int64_t> (totalLen, 10ll + (int64_t) id3Payload),
                                                        16ll * 1024ll * 1024ll);
            if (toRead >= 10)
            {
                fin.setPosition (0);
                std::vector<uint8_t> id3Buf ((size_t) toRead);
                if (fin.read (id3Buf.data(), (int) toRead) == (int) toRead)
                    parseId3v2Bytes (id3Buf.data(), id3Buf.size(), out, hasFrontCover);
            }
            if (id3Total < totalLen)
                postId3Offset = id3Total;
        }

        // 2) FLAC (at offset 0 or right after an ID3v2 prefix)
        if (std::memcmp (head, "fLaC", 4) == 0)
        {
            parseFlacStream (fin, 0, out, hasFrontCover);
        }
        else if (postId3Offset > 0 && postId3Offset + 8 <= totalLen)
        {
            fin.setPosition (postId3Offset);
            uint8_t fMagic[4] {};
            if (fin.read (fMagic, 4) == 4 && std::memcmp (fMagic, "fLaC", 4) == 0)
                parseFlacStream (fin, postId3Offset, out, hasFrontCover);
        }

        // 3) ISO BMFF / MP4 / M4A (ftyp / moov at top level)
        if (headRead >= 8 && (std::memcmp (head + 4, "ftyp", 4) == 0
                              || std::memcmp (head + 4, "moov", 4) == 0
                              || std::memcmp (head + 4, "wide", 4) == 0
                              || std::memcmp (head + 4, "free", 4) == 0))
        {
            walkMp4Atoms (fin, 0, totalLen, 0, out);
        }

        // 4) RIFF WAVE (ID3 / LIST INFO chunks)
        if (headRead >= 12 && std::memcmp (head, "RIFF", 4) == 0 && std::memcmp (head + 8, "WAVE", 4) == 0)
        {
            parseRiffWavMetadata (fin, out, hasFrontCover);
        }

        // 5) Ogg Vorbis / Opus (first OggS pages assemble comment packet)
        if (headRead >= 4 && std::memcmp (head, "OggS", 4) == 0)
        {
            fin.setPosition (0);
            const int64_t oggScan = juce::jmin<int64_t> (totalLen, 512ll * 1024ll);
            std::vector<uint8_t> oggRaw ((size_t) oggScan);
            if (fin.read (oggRaw.data(), (int) oggScan) == (int) oggScan)
            {
                std::vector<uint8_t> pkt;
                size_t p = 0;
                while (p + 27 <= oggRaw.size() && std::memcmp (oggRaw.data() + p, "OggS", 4) == 0)
                {
                    const uint8_t segs = oggRaw[p + 26];
                    if (p + 27 + segs > oggRaw.size()) break;
                    size_t dataOff = p + 27 + segs;
                    for (uint8_t s = 0; s < segs; ++s)
                    {
                        const uint8_t lace = oggRaw[p + 27 + s];
                        if (dataOff + lace > oggRaw.size()) { p = oggRaw.size(); break; }
                        pkt.insert (pkt.end(), oggRaw.data() + dataOff, oggRaw.data() + dataOff + lace);
                        dataOff += lace;
                        if (lace < 255)
                        {
                            if (pkt.size() > 7 && pkt[0] == 0x03u && std::memcmp (pkt.data() + 1, "vorbis", 6) == 0)
                            {
                                parseVorbisCommentBytes (pkt.data() + 7, pkt.size() - 7, out, hasFrontCover);
                                p = oggRaw.size();
                                break;
                            }
                            if (pkt.size() > 8 && std::memcmp (pkt.data(), "OpusTags", 8) == 0)
                            {
                                parseVorbisCommentBytes (pkt.data() + 8, pkt.size() - 8, out, hasFrontCover);
                                p = oggRaw.size();
                                break;
                            }
                            pkt.clear();
                        }
                    }
                    if (p < oggRaw.size())
                        p = dataOff;
                }
            }
        }

        // 6) ID3v1 fallback at last 128 bytes if title/artist still empty
        if ((out.title.isEmpty() || out.artist.isEmpty()) && totalLen >= 128)
        {
            fin.setPosition (totalLen - 128);
            uint8_t v1[128] {};
            if (fin.read (v1, 128) == 128 && std::memcmp (v1, "TAG", 3) == 0)
            {
                auto readV1Field = [] (const uint8_t* ptr) -> juce::String
                {
                    size_t n = 0;
                    while (n < 30 && ptr[n] != 0) ++n;
                    if (juce::CharPointer_UTF8::isValidString ((const char*) ptr, (int) n))
                        return cleanMetadataText (juce::String::fromUTF8 ((const char*) ptr, (int) n));
                    juce::String s;
                    for (size_t i = 0; i < n; ++i)
                        s << juce::String::charToString ((juce::juce_wchar) ptr[i]);
                    return cleanMetadataText (s);
                };
                if (out.title.isEmpty())  out.title  = readV1Field (v1 + 3);
                if (out.artist.isEmpty()) out.artist = readV1Field (v1 + 33);
            }
        }

        return out;
    }

    // ==========================================================
    // 皮肤 & 主题 100% 正交绘制原语（严格读取 PinkXP::getSkinTokens() 与 Craft::*）
    //   · 轴 1 Theme：全部颜色由 PinkXP::* + Craft::readableAccentOn / secondaryAccentOn 动态派生，
    //     彻底消除任何写死的暗紫/暗粉硬编码（#100810 / #221020）；
    //   · 轴 2 Skin ：6 套视觉皮肤（Pixel XP / Millennium Chrome / Modern Minimal /
    //     Frosted Glass / Neon Cyber / CRT Terminal）决定圆角、材质渐变、光泽、发光、
    //     LED 形态、分割线、角标与字体族；
    //   · 轴 3 Layout：6 套歌曲铭牌版式（工作室铭牌 / 极简横条 / 竖屏海报 / 千禧 CD 盒 /
    //     复古磁带签 / 极简杂志）保持各自清晰的结构骨架，与 Theme × Skin 完全正交组合。
    // ==========================================================
    struct CardPalette
    {
        juce::Colour surface;       // 卡片承载底色（对比度基准）
        juce::Colour cardFill;      // 内嵌卡片底色
        juce::Colour pillBg;        // 胶囊 / 规格格底色
        juce::Colour pillBorder;    // 胶囊 / 规格格描边
        juce::Colour titleInk;      // 主标题墨色
        juce::Colour prodInk;       // 副标题 / 署名墨色
        juce::Colour accent;        // 可读主强调色
        juce::Colour accentHot;     // 霓虹 / 磷光亮芯强调色
        juce::Colour accent2;       // 双色主题次强调色（单色主题零串色）
        juce::Colour selection;    // Solid badge fill and heading glow
        juce::Colour hairline;      // 细边框 / 分割线基准色
        bool         isDark      = false;
        bool         overlay     = false;
        bool         greenScreen = false;
    };

    CardPalette resolveCardPalette (const ModulePanel& owner, bool overlayMode, bool greenScreenOverlay) noexcept
    {
        CardPalette p;
        p.overlay     = overlayMode;
        p.greenScreen = greenScreenOverlay;
        p.selection  = owner.moduleAccent (PinkXP::sel, .74f);

        if (! overlayMode)
        {
            p.surface    = PinkXP::content;
            p.isDark     = p.surface.getPerceivedBrightness() < 0.45f;
            p.cardFill   = p.isDark
                               ? p.surface.interpolatedWith (PinkXP::face, 0.24f)
                               : p.surface.interpolatedWith (PinkXP::face, 0.14f);
            p.pillBg     = PinkXP::face;
            p.titleInk   = PinkXP::ink;
            p.prodInk    = PinkXP::ink.withAlpha (0.76f);
            p.accent     = PinkXP::Craft::readableAccentOn (p.selection, p.surface, 3.2f);
            p.accentHot  = p.isDark ? PinkXP::Craft::adaptiveNeonCore (p.selection, 0.36f) : p.accent;
            p.accent2    = PinkXP::Craft::secondaryAccentOn (p.surface, p.accent, 3.0f);
            p.hairline   = p.isDark ? PinkXP::ink.withAlpha (0.24f) : PinkXP::dark.withAlpha (0.32f);
            p.pillBorder = p.isDark ? PinkXP::ink.withAlpha (0.28f) : PinkXP::dark.withAlpha (0.72f);
        }
        else
        {
            // 按当前 Theme 动态派生深邃托板底色（绝不硬编码紫色）：
            //   · 暗色主题沿用 content 压暗；亮色主题沿用 dark 压暗，保留当前主题色相气质
            const juce::Colour baseDark = (PinkXP::content.getPerceivedBrightness() < 0.32f)
                                              ? PinkXP::content.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.34f)
                                              : PinkXP::dark.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.72f);
            p.isDark     = true;
            p.surface    = baseDark.withAlpha (greenScreenOverlay ? 1.0f : 0.89f);
            p.cardFill   = baseDark.withAlpha (greenScreenOverlay ? 1.0f : 0.92f);
            p.pillBg     = baseDark.interpolatedWith (PinkXP::face.withAlpha (1.0f), 0.14f).withAlpha (1.0f);
            p.titleInk   = PinkXP::readableInkOn (baseDark);
            p.prodInk    = p.titleInk.withAlpha (0.78f);
            p.accent     = PinkXP::Craft::readableAccentOn (p.selection, baseDark, 3.4f);
            p.accentHot  = PinkXP::Craft::adaptiveNeonCore (p.selection, 0.40f);
            p.accent2    = PinkXP::Craft::secondaryAccentOn (baseDark, p.accent, 3.0f);
            p.hairline   = p.titleInk.withAlpha (0.24f);
            p.pillBorder = p.accent.withAlpha (0.68f);
        }
        const auto secondary = owner.moduleAccent (p.accent2, .42f);
        if (secondary != p.accent2)
            p.accent2 = PinkXP::Craft::readableAccentOn (secondary, p.surface, 3.0f);
        return p;
    }

    inline float resolvedCardRadius (juce::Rectangle<int> r, float maxRadius = 99.0f) noexcept
    {
        const auto& tok = PinkXP::getSkinTokens();
        if (tok.pixelSnapped || tok.cardRadius <= 0.5f)
            return 0.0f;
        const float lim = juce::jmin ((float) r.getWidth(), (float) r.getHeight()) * 0.25f;
        return juce::jmin (juce::jmin (tok.cardRadius, maxRadius), lim);
    }

    inline float resolvedBadgeRadius (juce::Rectangle<int> r) noexcept
    {
        const auto& tok = PinkXP::getSkinTokens();
        if (tok.pixelSnapped || tok.badgeRadius <= 0.5f)
            return 0.0f;
        return juce::jmin (tok.badgeRadius, juce::jmin ((float) r.getWidth(), (float) r.getHeight()) * 0.48f);
    }

    void drawCardTextOptically (juce::Graphics& g,
                                const juce::String& text,
                                juce::Rectangle<int> bounds,
                                juce::Justification just,
                                const juce::Font& font,
                                juce::Colour col,
                                bool useEllipses = true,
                                bool heroTitleTreatment = false,
                                juce::Colour halo = PinkXP::sel)
    {
        if (bounds.isEmpty() || text.isEmpty())
            return;

        const float nudge = PinkXP::opticalNudge (font);
        const auto  rf    = bounds.toFloat().translated (0.0f, nudge);
        g.setFont (font);

        if (heroTitleTreatment)
        {
            const auto& tok = PinkXP::getSkinTokens();
            const bool isDark = PinkXP::isTransparentBackdrop() || PinkXP::isGreenScreenBackdrop()
                                || (PinkXP::content.getPerceivedBrightness() < 0.45f);
            if (tok.frameStyle == PinkXP::FrameStyle::neonTube && isDark && ! PinkXP::isGreenScreenBackdrop())
            {
                g.setColour (halo.withAlpha (0.26f));
                g.drawText (text, rf.translated (0.0f, 1.0f), just, useEllipses);
            }
            else if (tok.frameStyle == PinkXP::FrameStyle::crtPhosphor && isDark && ! PinkXP::isGreenScreenBackdrop())
            {
                g.setColour (halo.withAlpha (0.22f));
                g.drawText (text, rf.translated (1.0f, 0.0f), just, useEllipses);
            }
            else if (tok.frameStyle == PinkXP::FrameStyle::machinedChrome && ! PinkXP::isGreenScreenBackdrop())
            {
                g.setColour ((isDark ? juce::Colours::black : juce::Colours::white).withAlpha (isDark ? 0.36f : 0.50f));
                g.drawText (text, rf.translated (0.0f, 1.0f), just, useEllipses);
            }
        }

        g.setColour (col);
        g.drawText (text, rf, just, useEllipses);
    }

    // 透明 / 绿幕覆层托板（100% 跟随当前视觉风格与主题色相）：
    //   · 绿幕模式：内部像素 100% 不透明（alpha == 255），跳过外溢光晕与玻璃反光，OBS 抠像零绿边；
    //   · 透明模式：保留各风格专属材质（Pixel XP 硬框 / Chrome 阳极金属 / Modern 圆角 /
    //     Glass 烟熏玻璃穹顶光 / Neon 双线灯管 + 次强调角标 / CRT 磷光准星框）。
    void drawCardOverlayPlaque (juce::Graphics& g,
                                juce::Rectangle<int> bounds,
                                const CardPalette& pal)
    {
        if (bounds.getWidth() < 8 || bounds.getHeight() < 8)
            return;

        juce::Graphics::ScopedSaveState ss (g);
        const auto& tok   = PinkXP::getSkinTokens();
        const auto  rf    = bounds.toFloat();
        const float rad   = resolvedCardRadius (bounds);
        const bool  round = (rad > 0.5f);
        const float fa    = pal.surface.getFloatAlpha();

        if (PinkXP::Millennium::enabled())
            return PinkXP::Millennium::drawKey (g, bounds, pal.surface, PinkXP::Millennium::Relief::raised);

        switch (tok.frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome:
            {
                juce::ColourGradient grad (pal.surface.interpolatedWith (juce::Colours::white, 0.12f).withAlpha (fa),
                                           0.0f, rf.getY(),
                                           pal.surface.interpolatedWith (juce::Colours::black, 0.16f).withAlpha (fa),
                                           0.0f, rf.getBottom(), false);
                grad.addColour (0.38, pal.surface.interpolatedWith (juce::Colours::white, 0.06f).withAlpha (fa));
                g.setGradientFill (grad);
                g.fillRect (bounds);
                g.setColour (juce::Colours::black.withAlpha (0.85f));
                g.drawRect (bounds, 1);
                const auto in = bounds.reduced (1);
                g.setColour (juce::Colours::white.withAlpha (0.28f));
                g.fillRect (in.getX(), in.getY(), in.getWidth(), 1);
                g.fillRect (in.getX(), in.getY(), 1, in.getHeight());
                g.setColour (pal.accent.withAlpha (0.55f));
                g.fillRect (in.getX(), in.getBottom() - 1, in.getWidth(), 1);
                g.fillRect (in.getRight() - 1, in.getY(), 1, in.getHeight());
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            {
                juce::ColourGradient grad (pal.surface.interpolatedWith (juce::Colours::white, 0.05f).withAlpha (fa),
                                           0.0f, rf.getY(),
                                           pal.surface, 0.0f, rf.getBottom(), false);
                g.setGradientFill (grad);
                if (round) g.fillRoundedRectangle (rf, rad);
                else       g.fillRect (bounds);
                g.setColour (pal.titleInk.withAlpha (0.20f));
                if (round) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                else       g.drawRect (bounds, 1);
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                if (PinkXP::Liquid::enabled())
                {
                    PinkXP::Liquid::drawSurface (g, rf, PinkXP::Liquid::Surface::panel,
                                                pal.surface, pal.accent, round ? rad : 0.f);
                    break;
                }
                juce::ColourGradient grad (pal.surface.interpolatedWith (juce::Colours::white, 0.14f).withAlpha (fa),
                                           0.0f, rf.getY(),
                                           pal.surface.interpolatedWith (juce::Colours::black, 0.08f).withAlpha (fa),
                                           0.0f, rf.getBottom(), false);
                grad.addColour (0.48, pal.surface.interpolatedWith (juce::Colours::white, 0.05f).withAlpha (fa));
                g.setGradientFill (grad);
                if (round) g.fillRoundedRectangle (rf, rad);
                else       g.fillRect (bounds);

                if (! pal.greenScreen && bounds.getHeight() >= 12)
                {
                    auto sheen = rf.reduced (1.5f, 1.0f);
                    sheen.setHeight (juce::jmax (4.0f, rf.getHeight() * 0.38f));
                    juce::ColourGradient dome (juce::Colours::white.withAlpha (0.14f * fa), 0.0f, sheen.getY(),
                                               juce::Colours::white.withAlpha (0.01f * fa), 0.0f, sheen.getBottom(), false);
                    g.setGradientFill (dome);
                    if (round) g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.25f));
                    else       g.fillRect (sheen);
                }

                g.setColour (juce::Colours::black.withAlpha (0.46f));
                if (round) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                else       g.drawRect (bounds, 1);
                g.setColour (juce::Colours::white.withAlpha (0.28f));
                if (round) g.drawRoundedRectangle (rf.reduced (1.35f), juce::jmax (0.5f, rad - 0.85f), 0.85f);
                else       g.drawRect (bounds.reduced (1), 1);
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                g.setColour (pal.surface);
                if (round) g.fillRoundedRectangle (rf, rad);
                else       g.fillRect (bounds);

                g.setColour (pal.accent.withAlpha (pal.greenScreen ? 0.85f : 0.42f));
                if (round) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.6f);
                else       g.drawRect (bounds, 2);

                g.setColour (pal.accentHot.withAlpha (0.92f));
                if (round) g.drawRoundedRectangle (rf.reduced (1.4f), juce::jmax (0.5f, rad - 0.8f), 0.9f);
                else       g.drawRect (bounds.reduced (1), 1);

                if (bounds.getWidth() >= 18 && bounds.getHeight() >= 18)
                    PinkXP::drawPixelCorners (g, bounds, pal.accent2.withAlpha (0.90f), 5, 1);
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
            {
                g.setColour (pal.surface);
                g.fillRect (bounds);
                g.setColour (pal.accent.withAlpha (0.82f));
                g.drawRect (bounds, 1);
                if (bounds.getWidth() >= 16 && bounds.getHeight() >= 16)
                    PinkXP::drawPixelCorners (g, bounds, pal.accentHot, 5, 1);
                break;
            }

            case PinkXP::FrameStyle::pixelBevel:
            case PinkXP::FrameStyle::chromaNone:
            default:
            {
                g.setColour (pal.surface);
                g.fillRect (bounds);
                g.setColour (PinkXP::dark);
                g.drawRect (bounds, 2);
                const auto inner = bounds.reduced (2);
                if (! inner.isEmpty())
                {
                    g.setColour (pal.accent.withAlpha (pal.greenScreen ? 0.78f : 0.58f));
                    g.drawRect (inner, 1);
                }
                break;
            }
        }
    }

    // 通用内嵌卡片容器：正常模式走 SkinCraft::drawPanelWell(..., WellKind::card) 获得 6 套原生工艺，
    // 透明 / 绿幕模式走 drawCardOverlayPlaque 保持同样 6 套风格几何与可读性。
    void drawSkinCardContainer (juce::Graphics& g,
                                juce::Rectangle<int> bounds,
                                const CardPalette& pal,
                                bool heavyBorderOnPixel = false)
    {
        if (bounds.getWidth() < 8 || bounds.getHeight() < 8)
            return;

        if (pal.overlay)
        {
            drawCardOverlayPlaque (g, bounds, pal);
            return;
        }

        if (PinkXP::Millennium::enabled())
        {
            if (heavyBorderOnPixel)
                PinkXP::Millennium::drawFrame (g, bounds, pal.cardFill, PinkXP::Millennium::Relief::raised);
            else
                PinkXP::Millennium::drawKey (g, bounds, pal.cardFill, PinkXP::Millennium::Relief::recessed);
            return;
        }

        const auto& tok = PinkXP::getSkinTokens();
        if (tok.frameStyle == PinkXP::FrameStyle::pixelBevel)
        {
            if (heavyBorderOnPixel)
            {
                g.setColour (pal.isDark ? PinkXP::ink.withAlpha (0.30f) : PinkXP::dark);
                g.drawRect (bounds, 2);
            }
            else
            {
                PinkXP::Craft::drawPanelWell (g, bounds, pal.cardFill, PinkXP::WellKind::card);
            }
            return;
        }

        if (PinkXP::Liquid::enabled())
        {
            PinkXP::Liquid::drawSurface (g, bounds.toFloat(), PinkXP::Liquid::Surface::panel,
                                         pal.cardFill, pal.accent, resolvedCardRadius (bounds));
            return;
        }

        if (tok.frameStyle == PinkXP::FrameStyle::frostedGlass)
        {
            const auto rf  = bounds.toFloat();
            const float rad = resolvedCardRadius (bounds);
            const auto body = pal.isDark
                                  ? pal.cardFill.interpolatedWith (juce::Colours::white, 0.04f)
                                  : pal.cardFill.interpolatedWith (juce::Colours::white, 0.16f);
            g.setColour (body);
            if (rad > 0.5f) g.fillRoundedRectangle (rf, rad);
            else            g.fillRect (bounds);

            const auto outer = pal.isDark ? juce::Colours::black.withAlpha (0.44f)
                                          : PinkXP::dark.withAlpha (0.28f);
            g.setColour (outer);
            if (rad > 0.5f) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            else            g.drawRect (bounds, 1);

            const auto iceRim = juce::Colours::white.withAlpha (pal.isDark ? 0.20f : 0.65f);
            g.setColour (iceRim);
            if (rad > 0.5f) g.drawRoundedRectangle (rf.reduced (1.35f), juce::jmax (0.5f, rad - 0.85f), 0.85f);
            else            g.drawRect (bounds.reduced (1), 1);
            return;
        }

        PinkXP::Craft::drawPanelWell (g, bounds, pal.cardFill, PinkXP::WellKind::card);
    }

    // 左侧垂直强调脊线（Studio Plate / Compact Bar）：随 6 套风格变换材质与端形
    void drawSkinAccentSpine (juce::Graphics& g,
                              juce::Rectangle<int> spineRc,
                              const CardPalette& pal)
    {
        if (spineRc.isEmpty())
            return;

        juce::Graphics::ScopedSaveState ss (g);
        const auto& tok = PinkXP::getSkinTokens();
        const auto  rf  = spineRc.toFloat();

        if (PinkXP::Millennium::enabled())
        {
            for (int y = spineRc.getY(); y < spineRc.getBottom(); y += 9)
                PinkXP::Millennium::drawCell (g, spineRc.withY (y).withHeight (juce::jmin (8, spineRc.getBottom() - y)),
                                              y == spineRc.getY() ? pal.accent2 : pal.accent, true);
            return;
        }

        switch (tok.frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome:
            {
                juce::ColourGradient grad (pal.accent.interpolatedWith (juce::Colours::white, 0.36f), 0.0f, rf.getY(),
                                           pal.accent.darker (0.24f), 0.0f, rf.getBottom(), false);
                grad.addColour (0.38, pal.accent);
                g.setGradientFill (grad);
                g.fillRect (spineRc);
                g.setColour (juce::Colours::white.withAlpha (0.45f));
                g.fillRect (spineRc.getX(), spineRc.getY(), 1, spineRc.getHeight());
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            {
                const float r = juce::jmin (rf.getWidth() * 0.5f, 2.0f);
                g.setColour (pal.accent);
                g.fillRoundedRectangle (rf, r);
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                const float r = juce::jmin (rf.getWidth() * 0.5f, 2.5f);
                juce::ColourGradient grad (pal.accent.interpolatedWith (juce::Colours::white, 0.34f), 0.0f, rf.getY(),
                                           pal.accent, 0.0f, rf.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (rf, r);
                if (! pal.greenScreen && spineRc.getHeight() >= 8)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.42f));
                    g.fillRoundedRectangle (rf.withHeight (juce::jmin (5.f, rf.getHeight() * .38f)), r);
                }
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                if (! pal.greenScreen)
                {
                    g.setColour (pal.accent.withAlpha (0.30f));
                    g.fillRoundedRectangle (rf.expanded (1.5f, 0.5f), 2.0f);
                }
                juce::ColourGradient grad (pal.accentHot, 0.0f, rf.getY(),
                                           PinkXP::interpolateOkLab (pal.accent, pal.accent2, 0.45f), 0.0f, rf.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (rf, 1.2f);
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
            {
                g.setColour (pal.accentHot);
                g.fillRect (spineRc);
                if (! pal.greenScreen)
                {
                    g.setColour (juce::Colours::black.withAlpha (0.28f));
                    for (int y = spineRc.getY() + 1; y < spineRc.getBottom(); y += 2)
                        g.fillRect (spineRc.getX(), y, spineRc.getWidth(), 1);
                }
                break;
            }

            case PinkXP::FrameStyle::pixelBevel:
            case PinkXP::FrameStyle::chromaNone:
            default:
                g.setColour (pal.accent);
                g.fillRect (spineRc);
                break;
        }
    }

    // 水平分隔轨线（带左端主题强调短条）：与 TempoKeyModule 风格语汇严格统一
    void drawSkinDivider (juce::Graphics& g,
                          int x, int y, int width,
                          int accentLen,
                          const CardPalette& pal,
                          bool thickerAccent = false)
    {
        if (width < 8)
            return;

        juce::Graphics::ScopedSaveState ss (g);
        const auto& tok = PinkXP::getSkinTokens();
        const int   acW = juce::jmin (accentLen, width);
        const int   acH = thickerAccent ? 2 : 1;
        const int   acY = thickerAccent ? (y - 1) : y;

        switch (tok.frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome:
            {
                // 2px 刻蚀金属细缝（1px 暗槽 + 1px 镜面高光）
                g.setColour (PinkXP::dark.withAlpha (pal.isDark ? 0.54f : 0.30f));
                g.fillRect (x, y, width, 1);
                g.setColour (juce::Colours::white.withAlpha (pal.isDark ? 0.16f : 0.56f));
                g.fillRect (x, y + 1, width, 1);
                if (acW > 0)
                {
                    g.setColour (pal.accent.interpolatedWith (juce::Colours::white, 0.25f));
                    g.fillRect (x, acY, acW, acH);
                }
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            {
                g.setColour (pal.hairline.withAlpha (0.55f));
                g.fillRect (x, y, width, 1);
                if (acW > 0)
                {
                    g.setColour (pal.accent);
                    g.fillRoundedRectangle ((float) x, (float) acY, (float) acW, (float) juce::jmax (2, acH), 1.0f);
                }
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                g.setColour (pal.isDark ? juce::Colours::white.withAlpha (0.14f) : juce::Colours::black.withAlpha (0.10f));
                g.fillRect (x, y, width, 1);
                g.setColour (juce::Colours::white.withAlpha (pal.isDark ? 0.06f : 0.45f));
                g.fillRect (x, y + 1, width, 1);
                if (acW > 0)
                {
                    g.setColour (pal.accent.interpolatedWith (juce::Colours::white, 0.18f));
                    g.fillRoundedRectangle ((float) x, (float) acY, (float) acW, (float) juce::jmax (2, acH), 1.0f);
                }
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                if (! pal.greenScreen)
                {
                    g.setColour (pal.accent.withAlpha (0.18f));
                    g.fillRect (x, y - 1, width, 3);
                }
                g.setColour (pal.accent.withAlpha (0.45f));
                g.fillRect (x, y, width, 1);
                if (acW > 0)
                {
                    g.setColour (pal.accentHot);
                    g.fillRect (x, acY, acW, juce::jmax (2, acH));
                }
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
            {
                g.setColour (pal.accent.withAlpha (0.46f));
                g.fillRect (x, y, width, 1);
                const int tickStep = juce::jmax (18, width / 8);
                for (int tx = x + tickStep; tx < x + width - 4; tx += tickStep)
                    g.fillRect (tx, y - 1, 1, 3);
                if (acW > 0)
                {
                    g.setColour (pal.accentHot);
                    g.fillRect (x, acY, acW, acH);
                }
                break;
            }

            case PinkXP::FrameStyle::pixelBevel:
            case PinkXP::FrameStyle::chromaNone:
            default:
            {
                g.setColour (pal.overlay ? pal.accent.withAlpha (0.42f) : pal.hairline.withAlpha (0.58f));
                g.fillRect (x, y, width, 1);
                if (acW > 0)
                {
                    g.setColour (pal.accent);
                    g.fillRect (x, acY, acW, acH);
                }
                break;
            }
        }
    }

    // 卡片四角微装饰（Studio Plate 铆钉 / Poster Hero 四角对位标）：随 6 套皮肤形态正交
    void drawSkinCornerDecor (juce::Graphics& g,
                              juce::Rectangle<int> bounds,
                              const CardPalette& pal,
                              bool fourCornerCrosshairs)
    {
        if (bounds.getWidth() < 32 || bounds.getHeight() < 32)
            return;

        const auto& tok = PinkXP::getSkinTokens();
        const auto  col = (tok.frameStyle == PinkXP::FrameStyle::neonTube)
                              ? pal.accent2.withAlpha (0.90f)
                              : pal.accent.withAlpha (0.82f);

        if (! fourCornerCrosshairs)
        {
            // Studio Plate 右侧双微点（Pixel/CRT 像素铆钉，Chrome 金属圆钉，Modern/Glass 极克制微点，Neon 发光角标）
            if (tok.frameStyle == PinkXP::FrameStyle::neonTube)
            {
                PinkXP::drawPixelCorners (g, bounds, col, 5, 1);
                return;
            }
            if (tok.frameStyle == PinkXP::FrameStyle::modernStudio)
                return; // Modern Minimal 追求纯净无多余铆钉

            const int rx = bounds.getRight() - 5;
            const int y0 = bounds.getY() + 4;
            const int y1 = bounds.getBottom() - 6;
            if (tok.statusDotCircular)
            {
                g.setColour (col.withAlpha (0.72f));
                g.fillEllipse ((float) rx, (float) y0, 3.0f, 3.0f);
                g.fillEllipse ((float) rx, (float) y1, 3.0f, 3.0f);
                if (tok.frameStyle == PinkXP::FrameStyle::machinedChrome)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.55f));
                    g.fillEllipse ((float) rx, (float) y0, 1.3f, 1.3f);
                    g.fillEllipse ((float) rx, (float) y1, 1.3f, 1.3f);
                }
            }
            else
            {
                g.setColour (col);
                g.fillRect (bounds.getRight() - 4, bounds.getY() + 2, 2, 2);
                g.fillRect (bounds.getRight() - 4, bounds.getBottom() - 4, 2, 2);
            }
            return;
        }

        // Poster Hero 四角定位标
        const int inset = 7;
        const int xs[2] = { bounds.getX() + inset, bounds.getRight() - inset - 1 };
        const int ys[2] = { bounds.getY() + inset, bounds.getBottom() - inset - 1 };

        switch (tok.frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome:
            {
                for (int ix : xs)
                    for (int iy : ys)
                    {
                        g.setColour (PinkXP::dark.withAlpha (0.65f));
                        g.fillEllipse ((float) ix - 2.0f, (float) iy - 2.0f, 4.0f, 4.0f);
                        g.setColour (juce::Colours::white.withAlpha (0.70f));
                        g.fillEllipse ((float) ix - 1.5f, (float) iy - 1.5f, 2.2f, 2.2f);
                    }
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            case PinkXP::FrameStyle::frostedGlass:
            {
                // 精致细角标 L 线（不破坏 Modern / Glass 圆角美感）
                const auto c = (tok.frameStyle == PinkXP::FrameStyle::frostedGlass)
                                   ? juce::Colours::white.withAlpha (pal.isDark ? 0.42f : 0.65f)
                                   : pal.accent.withAlpha (0.55f);
                g.setColour (c);
                const int arm = 5;
                g.fillRect (bounds.getX() + 6, bounds.getY() + 6, arm, 1);
                g.fillRect (bounds.getX() + 6, bounds.getY() + 6, 1, arm);
                g.fillRect (bounds.getRight() - 6 - arm, bounds.getY() + 6, arm, 1);
                g.fillRect (bounds.getRight() - 7, bounds.getY() + 6, 1, arm);
                g.fillRect (bounds.getX() + 6, bounds.getBottom() - 7, arm, 1);
                g.fillRect (bounds.getX() + 6, bounds.getBottom() - 6 - arm, 1, arm);
                g.fillRect (bounds.getRight() - 6 - arm, bounds.getBottom() - 7, arm, 1);
                g.fillRect (bounds.getRight() - 7, bounds.getBottom() - 6 - arm, 1, arm);
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                for (int ix : xs)
                    for (int iy : ys)
                    {
                        if (! pal.greenScreen)
                        {
                            g.setColour (col.withAlpha (0.28f));
                            g.fillRect (ix - 4, iy - 1, 9, 3);
                            g.fillRect (ix - 1, iy - 4, 3, 9);
                        }
                        g.setColour (pal.accentHot);
                        g.fillRect (ix - 3, iy, 7, 1);
                        g.fillRect (ix, iy - 3, 1, 7);
                    }
                break;
            }

            case PinkXP::FrameStyle::pixelBevel:
            case PinkXP::FrameStyle::crtPhosphor:
            case PinkXP::FrameStyle::chromaNone:
            default:
            {
                g.setColour (col);
                for (int ix : xs)
                    for (int iy : ys)
                    {
                        g.fillRect (ix - 3, iy, 7, 1);
                        g.fillRect (ix, iy - 3, 1, 7);
                    }
                break;
            }
        }
    }

    // 皮肤正交顶条（CD Jewel OBI 头条 / Cassette Tape 磁带标签带）：与 PinkXPStyle 标题栏工艺 100% 对齐
    void drawSkinHeaderStrip (juce::Graphics& g,
                              juce::Rectangle<int> strip,
                              juce::Colour baseFill,
                              const CardPalette& pal,
                              bool accentStyle)
    {
        if (strip.isEmpty())
            return;

        juce::Graphics::ScopedSaveState ss (g);
        const auto& tok   = PinkXP::getSkinTokens();
        const auto  rf    = strip.toFloat();
        const float rad   = resolvedBadgeRadius (strip);
        const bool  round = (rad > 0.5f);

        if (PinkXP::Millennium::enabled())
            return PinkXP::Millennium::drawKey (g, strip, baseFill, accentStyle
                ? PinkXP::Millennium::Relief::raised : PinkXP::Millennium::Relief::recessed);

        switch (tok.frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome:
            {
                juce::ColourGradient grad (baseFill.interpolatedWith (juce::Colours::white, 0.30f), 0.0f, rf.getY(),
                                           baseFill.interpolatedWith (juce::Colours::black, 0.14f), 0.0f, rf.getBottom(), false);
                grad.addColour (0.38, baseFill.interpolatedWith (juce::Colours::white, 0.16f));
                grad.addColour (0.42, baseFill.interpolatedWith (juce::Colours::black, 0.08f));
                g.setGradientFill (grad);
                g.fillRect (strip);
                g.setColour (juce::Colours::white.withAlpha (0.42f));
                g.fillRect (strip.getX(), strip.getY(), strip.getWidth(), 1);
                g.setColour (PinkXP::dark.withAlpha (0.72f));
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            {
                juce::ColourGradient grad (baseFill.interpolatedWith (juce::Colours::white, 0.07f), 0.0f, rf.getY(),
                                           baseFill, 0.0f, rf.getBottom(), false);
                g.setGradientFill (grad);
                if (round) g.fillRoundedRectangle (rf, rad);
                else       g.fillRect (strip);
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                if (PinkXP::Liquid::enabled())
                {
                    PinkXP::Liquid::drawSurface (g, rf, PinkXP::Liquid::Surface::band,
                                                baseFill, pal.accent2, round ? rad : 0.f);
                    break;
                }
                juce::ColourGradient grad (baseFill.interpolatedWith (juce::Colours::white, 0.28f), 0.0f, rf.getY(),
                                           baseFill.darker (0.08f), 0.0f, rf.getBottom(), false);
                grad.addColour (0.48, baseFill);
                g.setGradientFill (grad);
                if (round) g.fillRoundedRectangle (rf, rad);
                else       g.fillRect (strip);

                if (! pal.greenScreen && strip.getHeight() >= 8)
                {
                    auto sheen = rf.reduced (1.0f, 0.5f);
                    sheen.setHeight (rf.getHeight() * 0.44f);
                    g.setColour (juce::Colours::white.withAlpha (0.18f));
                    if (round) g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.0f));
                    else       g.fillRect (sheen);
                }
                g.setColour (juce::Colours::white.withAlpha (0.32f));
                if (round) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 0.85f);
                else       g.drawRect (strip, 1);
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                if (accentStyle)
                {
                    juce::ColourGradient grad (baseFill, 0.0f, rf.getY(),
                                               PinkXP::interpolateOkLab (baseFill, pal.accent2, 0.36f), 0.0f, rf.getBottom(), false);
                    g.setGradientFill (grad);
                }
                else
                {
                    g.setColour (baseFill);
                }
                if (round) g.fillRoundedRectangle (rf, rad);
                else       g.fillRect (strip);
                g.setColour (pal.accentHot.withAlpha (0.85f));
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
            {
                g.setColour (baseFill);
                g.fillRect (strip);
                if (! pal.greenScreen)
                {
                    g.setColour (juce::Colours::black.withAlpha (0.20f));
                    for (int sy = strip.getY() + 1; sy < strip.getBottom(); sy += 2)
                        g.fillRect (strip.getX(), sy, strip.getWidth(), 1);
                }
                g.setColour (pal.accentHot.withAlpha (0.65f));
                g.fillRect (strip.getX(), strip.getY(), strip.getWidth(), 1);
                g.setColour (PinkXP::dark.withAlpha (0.75f));
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::pixelBevel:
            case PinkXP::FrameStyle::chromaNone:
            default:
            {
                g.setColour (baseFill);
                g.fillRect (strip);
                g.setColour (PinkXP::dark);
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;
            }
        }
    }

    void drawDropLogoPlaceholder (juce::Graphics& g,
                                  juce::Rectangle<int> inner,
                                  const CardPalette& pal,
                                  bool dropHighlight)
    {
        if (inner.getWidth() < 10 || inner.getHeight() < 10)
            return;

        const auto& tok = PinkXP::getSkinTokens();
        const float rad = juce::jmin (resolvedCardRadius (inner, 5.0f), 4.0f);

        // 1) 主题一致底板（透明/绿幕走主题派生深底，彻底告别硬编码紫色）
        const juce::Colour bgCol = pal.overlay
                                       ? pal.pillBg.interpolatedWith (juce::Colours::black, 0.25f)
                                       : PinkXP::content.interpolatedWith (PinkXP::face, 0.35f);
        g.setColour (bgCol);
        if (rad > 0.5f) g.fillRoundedRectangle (inner.toFloat(), rad);
        else            g.fillRect (inner);

        const juce::Colour frameCol = dropHighlight
                                          ? pal.accent
                                          : (pal.overlay ? pal.accent.withAlpha (0.72f)
                                                         : PinkXP::ink.withAlpha (0.42f));
        const juce::Colour fgCol    = dropHighlight
                                          ? pal.accent
                                          : (pal.overlay ? pal.titleInk.withAlpha (0.85f)
                                                         : PinkXP::ink.withAlpha (0.78f));

        // 2) 内圈边框（Pixel/CRT/Neon 走虚线像素框，Modern/Glass/Chrome 走精致描边）
        const auto dashRc = inner.reduced (juce::jlimit (3, 6, inner.getWidth() / 16));
        if (dashRc.getWidth() >= 10 && dashRc.getHeight() >= 10)
        {
            g.setColour (frameCol);
            if (! tok.pixelSnapped && (tok.frameStyle == PinkXP::FrameStyle::modernStudio
                                       || tok.frameStyle == PinkXP::FrameStyle::frostedGlass))
            {
                juce::Path p;
                p.addRoundedRectangle (dashRc.toFloat().reduced (0.5f), juce::jmax (1.5f, rad - 1.0f));
                const float dashes[2] = { 4.0f, 3.0f };
                juce::Path dashed;
                juce::PathStrokeType (1.0f).createDashedStroke (dashed, p, dashes, 2);
                g.fillPath (dashed);
            }
            else
            {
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
        }

        // 3) 对称 "+" 图标 + 皮肤字体居中引导文案
        const bool showLabel = (inner.getWidth() >= 52 && inner.getHeight() >= 52);
        const int plusArm    = showLabel ? juce::jlimit (5, 8, inner.getWidth() / 14)
                                         : juce::jlimit (3, 5, inner.getWidth() / 6);
        const int cx = inner.getCentreX();
        const int cy = showLabel ? (inner.getY() + inner.getHeight() * 38 / 100) : inner.getCentreY();

        g.setColour (fgCol);
        if (tok.frameStyle == PinkXP::FrameStyle::modernStudio || tok.frameStyle == PinkXP::FrameStyle::frostedGlass)
        {
            g.fillRoundedRectangle ((float) (cx - plusArm), (float) (cy - 1), (float) (plusArm * 2), 2.0f, 1.0f);
            g.fillRoundedRectangle ((float) (cx - 1), (float) (cy - plusArm), 2.0f, (float) (plusArm * 2), 1.0f);
        }
        else
        {
            g.fillRect (cx - plusArm, cy - 1, plusArm * 2, 2);
            g.fillRect (cx - 1, cy - plusArm, 2, plusArm * 2);
        }

        if (showLabel)
        {
            const juce::Rectangle<int> lblRc (dashRc.getX() + 2, cy + plusArm + 5,
                                              juce::jmax (16, dashRc.getWidth() - 4),
                                              juce::jmax (14, dashRc.getBottom() - (cy + plusArm + 7)));
            const auto lblFont = PinkXP::fitFontToHeight (
                PinkXP::getAxisFont (8.8f * PinkXP::uiScale(), juce::Font::bold), (float) lblRc.getHeight());
            drawCardTextOptically (g, y2k::tr ("DROP LOGO"), lblRc, juce::Justification::centred, lblFont, fgCol, true);
        }
    }

    float cachedGlyphStringWidth (const juce::Font& font, const juce::String& text)
    {
        if (text.isEmpty())
            return 0.0f;

        struct Entry
        {
            bool           valid       = false;
            juce::uint32   appGen      = 0;
            juce::uint32   fontGen     = 0;
            juce::uint32   langGen     = 0;
            std::uintptr_t typefaceId  = 0;
            float          height      = 0.0f;
            float          hScale      = 1.0f;
            int            styleFlags  = 0;
            juce::String   text;
            float          width       = 0.0f;
        };

        static constexpr size_t kSlots = 32;
        thread_local std::array<Entry, kSlots> table {};

        const auto           aGen   = PinkXP::getAppearanceGeneration();
        const auto           fGen   = PinkXP::getFontGeneration();
        const auto           lGen   = y2k::i18n::getGeneration();
        const std::uintptr_t tfId   = reinterpret_cast<std::uintptr_t> (font.getTypefacePtr().get());
        const float          fH     = font.getHeight();
        const float          hSc    = font.getHorizontalScale();
        const int            sFlags = font.getStyleFlags();

        const uint32_t tfMix = (uint32_t) (tfId ^ (tfId >> 32)) * 2654435761u;
        uint32_t h = (uint32_t) text.hashCode()
                   ^ (uint32_t) (aGen * 3266489917u)
                   ^ (uint32_t) (fGen * 2654435761u)
                   ^ tfMix
                   ^ (uint32_t) (sFlags * 2246822519u)
                   ^ (uint32_t) juce::roundToInt (fH * 100.0f);
        const size_t idx0 = (size_t) (h & (kSlots - 1));
        const size_t idx1 = (size_t) ((idx0 + 1) & (kSlots - 1));

        for (size_t idx : { idx0, idx1 })
        {
            const auto& e = table[idx];
            if (e.valid
                && e.appGen == aGen
                && e.fontGen == fGen
                && e.langGen == lGen
                && e.typefaceId == tfId
                && e.styleFlags == sFlags
                && e.height == fH
                && e.hScale == hSc
                && e.text == text)
            {
                return e.width;
            }
        }

        const float measured = juce::GlyphArrangement::getStringWidth (font, text);
        auto& dst = (! table[idx0].valid) ? table[idx0]
                  : (! table[idx1].valid) ? table[idx1]
                                          : table[idx0];
        dst.valid      = true;
        dst.appGen     = aGen;
        dst.fontGen    = fGen;
        dst.langGen    = lGen;
        dst.typefaceId = tfId;
        dst.height     = fH;
        dst.hScale     = hSc;
        dst.styleFlags = sFlags;
        dst.text       = text;
        dst.width      = measured;
        return measured;
    }

    int measureTagPillWidth (const juce::String& text, const juce::Font& font, int padPx = -1)
    {
        const int pad = (padPx >= 0) ? padPx : PinkXP::ui (10);
        const int tw  = (int) std::ceil (cachedGlyphStringWidth (font, text));
        return juce::jmax (PinkXP::ui (28), tw + pad);
    }

    // 皮肤正交徽章胶囊：
    //   · 正常模式直接复用 PinkXP::Craft::drawBadgePill（6 套视觉工艺与全软件 100% 同步）；
    //   · 透明/绿幕模式下因 SkinCraft::drawBadgePill 在 isChromaKey 时会跳过绘制，
    //     这里按同样的 6 套 FrameStyle 绘出不透明托底，保持圆角/金属/霓虹/磷光风格正交。
    void drawTagPill (juce::Graphics& g,
                      juce::Rectangle<int> rc,
                      const juce::String& text,
                      const juce::Font& font,
                      juce::Colour bg,
                      juce::Colour border,
                      juce::Colour fg,
                      bool overlayMode = false)
    {
        if (rc.getWidth() < 14 || rc.getHeight() < 10)
            return;

        if (! overlayMode && ! PinkXP::getSkinTokens().isChromaKey)
        {
            PinkXP::Craft::drawBadgePill (g, rc, bg, border);
        }
        else if (PinkXP::Millennium::enabled())
        {
            PinkXP::Millennium::drawKey (g, rc, bg, PinkXP::Millennium::Relief::raised);
        }
        else
        {
            juce::Graphics::ScopedSaveState ss (g);
            const auto& tok   = PinkXP::getSkinTokens();
            const auto  rf    = rc.toFloat();
            const float rad   = resolvedBadgeRadius (rc);
            const bool  round = (rad > 0.5f);

            switch (tok.frameStyle)
            {
                case PinkXP::FrameStyle::machinedChrome:
                {
                    juce::ColourGradient grad (bg.interpolatedWith (juce::Colours::white, 0.16f), 0.0f, rf.getY(),
                                               bg.interpolatedWith (juce::Colours::black, 0.12f), 0.0f, rf.getBottom(), false);
                    grad.addColour (0.40, bg);
                    g.setGradientFill (grad);
                    g.fillRect (rc);
                    g.setColour (border);
                    g.drawRect (rc, 1);
                    break;
                }
                case PinkXP::FrameStyle::modernStudio:
                case PinkXP::FrameStyle::frostedGlass:
                {
                    g.setColour (bg);
                    if (round) g.fillRoundedRectangle (rf, rad);
                    else       g.fillRect (rc);
                    g.setColour (border);
                    if (round) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                    else       g.drawRect (rc, 1);
                    break;
                }
                case PinkXP::FrameStyle::neonTube:
                {
                    g.setColour (bg);
                    if (round) g.fillRoundedRectangle (rf, rad);
                    else       g.fillRect (rc);
                    g.setColour (PinkXP::Craft::adaptiveNeonCore (border, 0.30f));
                    if (round) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                    else       g.drawRect (rc, 1);
                    break;
                }
                case PinkXP::FrameStyle::crtPhosphor:
                {
                    g.setColour (bg);
                    g.fillRect (rc);
                    g.setColour (border);
                    g.drawRect (rc, 1);
                    if (rc.getWidth() >= 14 && rc.getHeight() >= 10)
                        PinkXP::drawPixelCorners (g, rc, PinkXP::Craft::adaptiveNeonCore (border, 0.25f), 3, 1);
                    break;
                }
                case PinkXP::FrameStyle::pixelBevel:
                case PinkXP::FrameStyle::chromaNone:
                default:
                {
                    g.setColour (bg);
                    g.fillRect (rc);
                    g.setColour (border);
                    g.drawRect (rc, 1);
                    break;
                }
            }
        }

        drawCardTextOptically (g, text, rc.reduced (2, 0), juce::Justification::centred, font, fg, true);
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
    if (sizeBytes >= 25 && std::memcmp (b, "RIFF", 4) == 0 && std::memcmp (b + 8, "WEBP", 4) == 0)
    {
        if (sizeBytes >= 30 && std::memcmp (b + 12, "VP8X", 4) == 0)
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
        if (sizeBytes >= 30 && std::memcmp (b + 12, "VP8 ", 4) == 0 && b[23] == 0x9Du && b[24] == 0x01u && b[25] == 0x2Au)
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
    captureFactoryParamDefaultsIfNeeded();

    fromWorkshopApply_ = y2k::ui::ModuleStickyBackup::isWorkshopApplyActive();
    if (! isPluginHost_ && ! y2k::ui::ModuleStickyBackup::isSuppressed())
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
        && ! isPluginHost_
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
        || (coverStyle_ != CoverStyle::squareSleeve)
        || (spinMode_ != SpinMode::autoAudio)
        || (std::abs (fontScalePct_ - kDefaultFontScale) > 0.5f)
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

    style_            = static_cast<Style> (juce::jlimit (0, kStyleCount - 1, data.style));
    coverStyle_       = static_cast<CoverStyle> (juce::jlimit (0, kCoverStyleCount - 1, data.coverStyle));
    spinMode_         = static_cast<SpinMode> (juce::jlimit (0, kSpinModeCount - 1, data.vinylSpin));
    fontScalePct_     = juce::jlimit (kMinFontScalePct, kMaxFontScalePct, data.fontScale);
    trackTitle_       = data.trackTitle.substring (0, 80);
    producerCredit_   = data.producerCredit.substring (0, 60);
    customBpm_        = data.customBpm.trim().substring (0, 16);
    customKey_        = data.customKey.trim().substring (0, 16);
    showBpmKey_       = data.showBpmKey;
    showTransportBar_ = data.showTransportBar;
    showCoverSlot_    = data.showCoverSlot;
    pixelCoverFilter_ = data.pixelCoverFilter;
    followSystem_     = (! isPluginHost_) && data.followSystem;

    customCoverSrc_         = {};
    customCoverDisplay_     = {};
    customCoverScaledCache_ = {};
    customCoverScaledSide_  = 0;
    cachedCoverPngB64_.clear();
    if (data.coverArtPngB64.isNotEmpty())
    {
        auto decoded = decodeCoverFromBase64 (data.coverArtPngB64);
        if (decoded.isValid())
        {
            customCoverSrc_       = makeSquareSoftwareCover (decoded, resolveMasterCoverSide (decoded));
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
        || isPluginHost_
        || fromWorkshopApply_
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
    data.coverStyle       = (int) coverStyle_;
    data.vinylSpin        = (int) spinMode_;
    data.fontScale        = fontScalePct_;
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

bool TrackCardModule::computeDesiredSpinActive() const noexcept
{
    if (! showCoverSlot_ || ! isSpinCapableCoverStyle (coverStyle_))
        return false;
    if (spinMode_ == SpinMode::paused)
        return false;
    if (spinMode_ == SpinMode::alwaysSpin)
        return true;

    if (isPluginHost_)
    {
        const auto ph = playheadOverrideOn_ ? playheadOverride_
                                            : (playheadProvider ? playheadProvider() : HostPlayheadSnapshot {});
        if (ph.valid && ph.isPlaying)
            return true;
    }
    else if (followSystem_ && latestMediaSnap_.active && latestMediaSnap_.playing)
    {
        return true;
    }

    const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
    if (peakDb > -54.0f)
        return true;

    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    return (nowSec - lastAudioActiveSec_) < 0.48;
}

bool TrackCardModule::advanceSpinPhysics (double dtSec, bool wantSpin) noexcept
{
    const float dt = (float) juce::jlimit (0.0, 0.12, dtSec);
    if (dt <= 1.0e-5f)
        return false;

    // 33 1/3 RPM = 0.5556 rev/s ≈ 3.49 rad/s (vinyl), slightly brisker 4.2 rad/s for Mini-CD, gentle 2.1 rad/s for cassette hubs
    const float targetVel = ! wantSpin
                                ? 0.0f
                                : (coverStyle_ == CoverStyle::spinningMiniCd
                                       ? 4.10f
                                       : (coverStyle_ == CoverStyle::cassetteReel ? 2.15f : 3.49f));

    const float rate = wantSpin ? 6.5f : 4.2f;
    const float alpha = 1.0f - std::exp (-rate * dt);
    discAngularVel_ += (targetVel - discAngularVel_) * alpha;
    if (! wantSpin && std::abs (discAngularVel_) < 0.03f)
        discAngularVel_ = 0.0f;

    if (std::abs (discAngularVel_) < 1.0e-4f)
        return false;

    constexpr float kTwoPi = juce::MathConstants<float>::twoPi;
    discAngleRad_ = std::fmod (discAngleRad_ + discAngularVel_ * dt, kTwoPi);
    if (discAngleRad_ < 0.0f)
        discAngleRad_ += kTwoPi;
    return true;
}

void TrackCardModule::stepSpinForTest (double dtSec, bool forceActive)
{
    if (advanceSpinPhysics (dtSec, forceActive))
        repaintFrameContent();
}

void TrackCardModule::updateSubscriptions()
{
    const bool offline = isSoftwarePaintTarget();
    const bool active  = (isShowing() && isVisuallyActiveInWorkspace()) || offline;
    const bool wantSpin = active && showCoverSlot_ && isSpinCapableCoverStyle (coverStyle_) && spinMode_ != SpinMode::paused;

    const bool wantFrame = active && (showBpmKey_ || wantSpin || isThemeExclusive());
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

    const bool wantMedia = active && ! offline && ! isPluginHost_ && followSystem_;
    if (wantMedia && mediaSub_ == nullptr)
    {
        mediaSub_ = std::make_unique<y2k::media::SystemMediaService::Subscription>();
        latestMediaSnap_       = y2k::media::SystemMediaService::getInstance().getSnapshot();
        lastPolledMediaSerial_ = latestMediaSnap_.serial;
        rebuildCachedCoversIfNeeded (latestMediaSnap_);
    }
    else if (! wantMedia)
    {
        mediaSub_.reset();
    }

    if (offline)
    {
        if (isTimerRunning())
            stopTimer();
        activeTimerHz_ = 0;
        return;
    }

    const bool spinRunning = wantSpin && (computeDesiredSpinActive() || discAngularVel_ > 0.02f);
    const bool wantPluginTimer = active && isPluginHost_ && (showTransportBar_ || showBpmKey_);
    const int desiredHz = spinRunning     ? 30
                        : wantPluginTimer ? 15
                        : wantMedia       ? 10
                        : (wantSpin       ? 8 : 0);

    if (desiredHz <= 0)
    {
        if (isTimerRunning())
            stopTimer();
        activeTimerHz_   = 0;
        lastSpinTickSec_ = 0.0;
    }
    else if (! isTimerRunning() || activeTimerHz_ != desiredHz)
    {
        activeTimerHz_   = desiredHz;
        lastSpinTickSec_ = juce::Time::getMillisecondCounterHiRes() * 0.001;
        startTimerHz (desiredHz);
    }
}

void TrackCardModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    bool ledDirty  = false;
    bool spinDirty = false;

    float nextPeak = hub_.getLatestInputRmsDb();
    if (frame.has (AnalyserHub::Kind::Loudness))
        nextPeak = juce::jmax (nextPeak, juce::jmax (frame.loudness.truePeakL, frame.loudness.truePeakR));
    else if (frame.has (AnalyserHub::Kind::Dynamics))
        nextPeak = juce::jmax (nextPeak, juce::jmax (frame.dynamics.peakL, frame.dynamics.peakR));

    const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (nextPeak > -54.0f)
        lastAudioActiveSec_ = nowSec;

    livePeakDb_ = nextPeak;
    const float effectivePeak = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
    const int nextLit = juce::roundToInt (juce::jlimit (0.0f, 1.0f, (effectivePeak + 54.0f) / 54.0f) * 8.0f);
    if (nextLit != lastPaintedPeakLit_)
    {
        lastPaintedPeakLit_ = nextLit;
        ledDirty = true;
    }

    if (isSoftwarePaintTarget() && showCoverSlot_ && isSpinCapableCoverStyle (coverStyle_) && spinMode_ != SpinMode::paused)
    {
        const bool offlineSpin = (spinMode_ == SpinMode::alwaysSpin) || (nextPeak > -60.0f) || (discAngularVel_ > 0.02f);
        if (advanceSpinPhysics (1.0 / 60.0, offlineSpin))
            spinDirty = true;
    }
    else if (activeTimerHz_ > 0 && activeTimerHz_ < 30 && computeDesiredSpinActive())
    {
        updateSubscriptions();
    }

    // The numeric track moves between LED thresholds. Compare with the
    // last repainted value so throttling cannot drop the final quiet frame.
    const int tenth = std::isfinite (effectivePeak)
                      ? juce::roundToInt (juce::jlimit (-60.f, 100.f, effectivePeak) * 10.f) : -600;
    const bool trackDirty = isThemeExclusive() && tenth != lastExclusiveTenth_;
    if ((ledDirty || spinDirty || trackDirty) && (isSoftwarePaintTarget() || (nowSec - lastFramePaintSec_) >= 0.065))
    {
        if (isThemeExclusive()) lastExclusiveTenth_ = tenth;
        lastFramePaintSec_ = nowSec;
        if (! isThemeExclusive() && ! isSoftwarePaintTarget() && ! spinDirty && ledDirty && ! peakLedRc_.isEmpty())
            repaint (peakLedRc_.expanded (2));
        else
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
    if (key != lastPolledPlayheadKey_)
    {
        lastPolledPlayheadKey_ = key;
        return true;
    }
    return false;
}

bool TrackCardModule::pollMediaChange()
{
    if (isPluginHost_ || ! followSystem_)
        return false;
    auto& svc = y2k::media::SystemMediaService::getInstance();
    if (! y2k::lab::pollMediaSnapshotIfChanged (svc, lastPolledMediaSerial_, latestMediaSnap_))
        return false;
    rebuildCachedCoversIfNeeded (latestMediaSnap_);
    return true;
}

void TrackCardModule::timerCallback()
{
    if (! isShowing() || ! isVisuallyActiveInWorkspace())
    {
        updateSubscriptions();
        return;
    }

    bool fullDirty = pollMediaChange();
    bool spinDirty = false;

    // VST3/AU：同时捕获播放推进、停止态回拖时间线（BAR 跳转）与停止态改 BPM，稳定不变时跳过多余重绘
    if (isPluginHost_ && (showTransportBar_ || showBpmKey_))
    {
        if (pollPlayheadChangeForTest())
            fullDirty = true;
    }

    if (showCoverSlot_ && isSpinCapableCoverStyle (coverStyle_) && spinMode_ != SpinMode::paused)
    {
        const double nowSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const double dtSec  = (lastSpinTickSec_ > 0.0) ? (nowSec - lastSpinTickSec_) : (1.0 / 30.0);
        lastSpinTickSec_    = nowSec;

        const bool wantSpin = computeDesiredSpinActive();
        if (advanceSpinPhysics (dtSec, wantSpin))
            spinDirty = true;

        const bool needFast = wantSpin || discAngularVel_ > 0.02f;
        if ((needFast && activeTimerHz_ != 30) || (! needFast && activeTimerHz_ == 30))
            updateSubscriptions();
    }

    if (fullDirty)
        repaintFrameContent();
    else if (spinDirty)
    {
        if (! coverHitRc_.isEmpty())
            repaint (coverHitRc_.expanded (4));
        else
            repaintFrameContent();
    }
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
    const auto clamped = static_cast<Style> (juce::jlimit (0, kStyleCount - 1, (int) s));
    if (style_ == clamped) return;
    style_ = clamped;
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setCoverStyle (CoverStyle cs)
{
    const auto clamped = static_cast<CoverStyle> (juce::jlimit (0, kCoverStyleCount - 1, (int) cs));
    if (coverStyle_ == clamped) return;
    coverStyle_ = clamped;
    if (! isSpinCapableCoverStyle (coverStyle_))
        discAngularVel_ = 0.0f;
    saveStickyBackupIfPrimary();
    updateSubscriptions();
    refreshControlPanel();
    repaint();
}

void TrackCardModule::setSpinMode (SpinMode sm)
{
    const auto clamped = static_cast<SpinMode> (juce::jlimit (0, kSpinModeCount - 1, (int) sm));
    if (spinMode_ == clamped) return;
    spinMode_ = clamped;
    if (spinMode_ == SpinMode::paused)
        discAngularVel_ = 0.0f;
    saveStickyBackupIfPrimary();
    updateSubscriptions();
    repaint();
}

void TrackCardModule::setFontScalePercent (float percent)
{
    const float clamped = juce::jlimit (kMinFontScalePct, kMaxFontScalePct, percent);
    if (std::abs (fontScalePct_ - clamped) < 0.05f) return;
    fontScalePct_ = clamped;
    saveStickyBackupIfPrimary();
    repaint();
}

void TrackCardModule::setTrackTitle (const juce::String& title)
{
    const auto trimmed = title.substring (0, 80);
    if (trackTitle_ == trimmed) return;
    trackTitle_ = trimmed;
    saveStickyBackupIfPrimary();
    y2k::ach::reportTrackCardEdited();
    repaint();
}

void TrackCardModule::setProducerCredit (const juce::String& credit)
{
    const auto trimmed = credit.substring (0, 60);
    if (producerCredit_ == trimmed) return;
    producerCredit_ = trimmed;
    saveStickyBackupIfPrimary();
    y2k::ach::reportTrackCardEdited();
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

    customCoverSrc_         = makeSquareSoftwareCover (image, resolveMasterCoverSide (image));
    customCoverDisplay_     = {};
    customCoverScaledCache_ = {};
    customCoverScaledSide_  = 0;
    customCoverPixelFlag_   = ! pixelCoverFilter_;
    cachedCoverPngB64_      = encodeCoverToCompactBase64 (customCoverSrc_);
    rebuildCachedCoversIfNeeded (latestMediaSnap_);
    saveStickyBackupIfPrimary();
    if (isControlPanelOpen())
        refreshControlPanel();
    repaint();
    return customCoverSrc_.isValid();
}

bool TrackCardModule::loadCustomCoverFromFile (const juce::File& file)
{
    if (! file.existsAsFile() || ! y2k::audio_formats::isSupportedImageFile (file))
        return false;

    const auto fileSize = file.getSize();
    if (fileSize <= 0 || fileSize > (juce::int64) (8u * 1024u * 1024u))
        return false;

    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb) || mb.getSize() < 12)
        return false;

    auto img = decodeRawCoverBytes (mb.getData(), mb.getSize(), 4096);
    if (! img.isValid())
        return false;

    PinkXP::RememberedFolder::set ("image", file);
    return setCustomCoverImage (img);
}

bool TrackCardModule::importMetadataFromAudioFile (const juce::File& audioFile)
{
    if (! audioFile.existsAsFile() || audioFile.getSize() <= 0
        || ! y2k::audio_formats::isSupportedAudioFile (audioFile))
    {
        return false;
    }

    const auto meta = extractAudioFileMetadata (audioFile);
    const juce::String resolvedTitle = meta.title.isNotEmpty()
                                           ? meta.title
                                           : audioFile.getFileNameWithoutExtension().trim();
    if (resolvedTitle.isEmpty() && meta.artist.isEmpty() && ! meta.coverArt.isValid())
        return false;

    if (! isPluginHost_ && followSystem_)
        setFollowSystemEnabled (false);

    if (resolvedTitle.isNotEmpty())
        setTrackTitle (resolvedTitle);
    if (meta.artist.isNotEmpty())
        setProducerCredit (meta.artist);
    if (meta.coverArt.isValid())
    {
        if (! showCoverSlot_)
            setShowCoverSlotEnabled (true);
        setCustomCoverImage (meta.coverArt);
    }

    PinkXP::RememberedFolder::set ("audio", audioFile);
    if (isControlPanelOpen())
        refreshControlPanel();
    repaint();
    return true;
}

void TrackCardModule::launchChooseCoverDialog()
{
    const auto startDir = PinkXP::RememberedFolder::get (
        "image", juce::File::getSpecialLocation (juce::File::userPicturesDirectory));
    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Select Cover Image"),
        startDir,
        y2k::audio_formats::getImageFileWildcard());

    juce::Component::SafePointer<TrackCardModule> safeThis (this);
    fileChooser_->launchAsync (juce::FileBrowserComponent::openMode
                               | juce::FileBrowserComponent::canSelectFiles,
                               [safeThis] (const juce::FileChooser& fc)
                               {
                                   auto* self = safeThis.getComponent();
                                   if (self == nullptr)
                                       return;
                                   const auto f = fc.getResult();
                                   if (f.existsAsFile() && self->loadCustomCoverFromFile (f))
                                   {
                                       if (self->onParamChangedByUser)
                                           self->onParamChangedByUser (*self);
                                   }
                               });
}

void TrackCardModule::launchImportAudioMetadataDialog()
{
    const auto startDir = PinkXP::RememberedFolder::get (
        "audio", juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Import Track Info from Audio File"),
        startDir,
        y2k::audio_formats::getAudioFileWildcard());

    juce::Component::SafePointer<TrackCardModule> safeThis (this);
    fileChooser_->launchAsync (juce::FileBrowserComponent::openMode
                               | juce::FileBrowserComponent::canSelectFiles,
                               [safeThis] (const juce::FileChooser& fc)
                               {
                                   auto* self = safeThis.getComponent();
                                   if (self == nullptr)
                                       return;
                                   const auto f = fc.getResult();
                                   if (f.existsAsFile() && self->importMetadataFromAudioFile (f))
                                   {
                                       if (self->onParamChangedByUser)
                                           self->onParamChangedByUser (*self);
                                   }
                               });
}

void TrackCardModule::clearCustomCoverImage()
{
    customCoverSrc_         = {};
    customCoverDisplay_     = {};
    customCoverScaledCache_ = {};
    customCoverScaledSide_  = 0;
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
    t.setProperty ("coverStyle",        (int) coverStyle_,  nullptr);
    t.setProperty ("vinylSpin",         (int) spinMode_,    nullptr);
    t.setProperty ("fontScale",         (double) fontScalePct_, nullptr);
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

    const int rawStyle = juce::jlimit (0, kStyleCount - 1, (int) state.getProperty ("style", (int) Style::studioPlate));
    style_             = static_cast<Style> (rawStyle);
    coverStyle_        = static_cast<CoverStyle> (juce::jlimit (0, kCoverStyleCount - 1,
                                                                (int) state.getProperty ("coverStyle", (int) CoverStyle::squareSleeve)));
    spinMode_          = static_cast<SpinMode> (juce::jlimit (0, kSpinModeCount - 1,
                                                              (int) state.getProperty ("vinylSpin", (int) SpinMode::autoAudio)));
    fontScalePct_      = juce::jlimit (kMinFontScalePct, kMaxFontScalePct,
                                       (float) (double) state.getProperty ("fontScale", (double) kDefaultFontScale));
    trackTitle_        = state.getProperty ("trackTitle",       "UNTITLED PROJECT").toString().substring (0, 80);
    producerCredit_    = state.getProperty ("producerCredit",   "PROD. BY @Y2K").toString().substring (0, 60);
    customBpm_         = state.getProperty ("customBpm",        "").toString().trim().substring (0, 16);
    customKey_         = state.getProperty ("customKey",        "").toString().trim().substring (0, 16);
    showBpmKey_        = (bool) state.getProperty ("showBpmKey",        true);
    showTransportBar_  = (bool) state.getProperty ("showTransportBar",  true);
    showCoverSlot_     = (bool) state.getProperty ("showCoverSlot",     true);
    pixelCoverFilter_  = (bool) state.getProperty ("pixelCoverFilter",  false);
    followSystem_      = (! isPluginHost_) && (bool) state.getProperty ("followSystem", false);

    customCoverSrc_         = {};
    customCoverDisplay_     = {};
    customCoverScaledCache_ = {};
    customCoverScaledSide_  = 0;
    cachedCoverPngB64_.clear();
    const auto b64 = state.getProperty ("coverArtPngB64", "").toString();
    if (b64.isNotEmpty())
    {
        auto decoded = decodeCoverFromBase64 (b64);
        if (decoded.isValid())
        {
            customCoverSrc_       = makeSquareSoftwareCover (decoded, resolveMasterCoverSide (decoded));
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
                                     { "Studio Plate", "Compact Bar", "Poster Hero", "CD Jewel", "Cassette Tape", "Editorial Minimal" },
                                     "Choose between 6 visual card layouts: Studio Plate, Compact Bar, Poster Hero, CD Jewel, Cassette Tape, or Editorial Minimal.")
                       .in ("Display"));
    out.push_back (ParamDef::slider ("fontScale", "Font size",
                                     (double) kMinFontScalePct, (double) kMaxFontScalePct, 5.0, "%",
                                     "Scale the track title, producer credit, and metadata text size (70% - 180%).")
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
                                     "Show the 1:1 cover / producer logo slot (drop any image or audio file onto the card).")
                       .in ("Display"));
    out.push_back (ParamDef::choice ("coverStyle", "Image style",
                                     { "Square Sleeve", "Spinning Vinyl", "Y2K CD-ROM", "CRT Monitor", "Instant Photo", "Cassette Window" },
                                     "Choose how cover art or your producer logo is displayed: classic square sleeve, spinning vinyl record with tonearm, holographic Y2K CD-ROM, CRT scanline monitor, taped instant photo, or twin cassette reels.")
                       .in ("Display")
                       .when ([this] { return showCoverSlot_; }));
    out.push_back (ParamDef::choice ("vinylSpin", "Disc spin",
                                     { "Auto (Audio)", "Always Spin", "Static" },
                                     "Control turntable / CD / cassette reel rotation: automatically spin up on audio/playback with inertia coast-down, spin continuously, or freeze as a static frame.")
                       .in ("Display")
                       .when ([this] { return showCoverSlot_ && isSpinCapableCoverStyle (coverStyle_); }));
    out.push_back (ParamDef::toggle ("pixelCoverFilter", "Pixel cover filter",
                                     "Quantize dropped or synced cover art into crisp retro pixel art.")
                       .in ("Display")
                       .when ([this] { return showCoverSlot_; }));
    out.push_back (ParamDef::choice ("chooseCover", "Cover Image",
                                     { "Choose Image..." },
                                     "Pick a PNG, JPG, WebP, BMP or GIF image as your cover or producer logo.")
                       .in ("Display")
                       .when ([this] { return showCoverSlot_; }));
    out.push_back (ParamDef::choice ("importAudioMeta", "Import Audio Tags",
                                     { "From Audio File..." },
                                     "Import track title, artist and embedded cover art from an MP3, FLAC, M4A, WAV or OGG file.")
                       .in ("Card"));
    out.push_back (ParamDef::choice ("clearCover", "Reset Cover Art",
                                     { "Reset" },
                                     "Clear custom dropped cover art and return to the drop-zone placeholder.")
                       .in ("Display")
                       .when ([this] { return showCoverSlot_ && hasCustomCoverImage(); }));
}

double TrackCardModule::getParamValue (const juce::String& id) const
{
    if (id == "style")             return (double) (int) style_;
    if (id == "coverStyle")        return (double) (int) coverStyle_;
    if (id == "vinylSpin")         return (double) (int) spinMode_;
    if (id == "fontScale")         return (double) fontScalePct_;
    if (id == "showBpmKey")        return showBpmKey_        ? 1.0 : 0.0;
    if (id == "showTransportBar")  return (isPluginHost_ && showTransportBar_) ? 1.0 : 0.0;
    if (id == "showCoverSlot")     return showCoverSlot_     ? 1.0 : 0.0;
    if (id == "pixelCoverFilter")  return pixelCoverFilter_  ? 1.0 : 0.0;
    if (id == "chooseCover")       return -1.0;
    if (id == "importAudioMeta")   return -1.0;
    if (id == "clearCover")        return -1.0;
    if (id == "followSystem")      return followSystem_      ? 1.0 : 0.0;
    return 0.0;
}

void TrackCardModule::setParamValue (const juce::String& id, double v)
{
    if (id == "style")
        setStyle (static_cast<Style> (juce::jlimit (0, kStyleCount - 1, juce::roundToInt (v))));
    else if (id == "coverStyle")
        setCoverStyle (static_cast<CoverStyle> (juce::jlimit (0, kCoverStyleCount - 1, juce::roundToInt (v))));
    else if (id == "vinylSpin")
        setSpinMode (static_cast<SpinMode> (juce::jlimit (0, kSpinModeCount - 1, juce::roundToInt (v))));
    else if (id == "fontScale")
        setFontScalePercent ((float) v);
    else if (id == "showBpmKey")
        setShowBpmKeyEnabled (v >= 0.5);
    else if (id == "showTransportBar")
        setShowTransportBarEnabled (v >= 0.5);
    else if (id == "showCoverSlot")
        setShowCoverSlotEnabled (v >= 0.5);
    else if (id == "pixelCoverFilter")
        setPixelCoverFilterEnabled (v >= 0.5);
    else if (id == "chooseCover")
        launchChooseCoverDialog();
    else if (id == "importAudioMeta")
        launchImportAudioMetadataDialog();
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
                                  y2k::tr ("Drag and drop any PNG / JPG / WebP / BMP / GIF image or audio file (MP3 / FLAC / M4A / WAV / OGG) here to populate cover art and track info.")), false };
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

bool TrackCardModule::toyAccepts (juce::Point<int> panelPos) const
{
    if (! ModulePanel::toyAccepts (panelPos) || getControlDrawerBounds().contains (panelPos))
        return false;
    if (isInlineEditingActive())
        return false;
    return true;
}

bool TrackCardModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (! toyAccepts (panelPos))
        return false;

    if (showCoverSlot_ && ! coverHitRc_.isEmpty() && coverHitRc_.contains (panelPos))
    {
        out.kind = 0;
        out.rect = coverHitRc_.toFloat();
    }
    else
    {
        out.kind = 1;
        out.rect = getContentBounds().toFloat();
    }
    out.pos = panelPos.toFloat();
    return true;
}

void TrackCardModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto zr = hit.rect.toNearestInt();
    if (zr.getWidth() < 8 || zr.getHeight() < 8)
        return;

    ctx.addModuleActorCapped (
        makeTrackCardToyActor (hit.pos, zr, hit.kind, static_cast<int> (coverStyle_), moduleAccent (PinkXP::sel, .74f)),
        6);
}

// ==========================================================
// 双击内联编辑（严控焦点释放，绝不劫持 DAW 空格走带）
// ==========================================================
void TrackCardModule::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isMeterOnlyMode())
        return;

    if (isResizeEdgePoint (e.getPosition()))
    {
        ModulePanel::mouseDoubleClick (e);
        return;
    }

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
    const float edScale = fontScaleFactor();
    const float edPt = isTagField
                           ? juce::jlimit (8.5f, 14.0f, 9.5f * (0.78f + 0.22f * edScale))
                           : juce::jlimit (9.5f, 24.0f, (field == InlineEditField::title ? 14.0f : 11.0f) * edScale);
    inlineEditor_->setFont (PinkXP::getAxisFont (edPt * PinkXP::uiScale(),
                                                 (field == InlineEditField::title || isTagField) ? juce::Font::bold : juce::Font::plain));
    inlineEditor_->setColour (juce::TextEditor::backgroundColourId,     PinkXP::content);
    inlineEditor_->setColour (juce::TextEditor::textColourId,           PinkXP::ink);
    inlineEditor_->setColour (juce::TextEditor::outlineColourId,        moduleAccent (PinkXP::sel, .74f));
    inlineEditor_->setColour (juce::TextEditor::focusedOutlineColourId, moduleAccent (PinkXP::sel, .74f));
    inlineEditor_->setColour (juce::CaretComponent::caretColourId,      moduleAccent (PinkXP::sel, .74f));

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
        // Only grow into spare space. Shifting a right-aligned editor back to
        // the left can obscure its preceding tag in the compact layout.
        int right = getLocalBounds().reduced (4).getRight();
        for (const auto& neighbour : { keyHitRc_, peakLedRc_ })
            if (! neighbour.isEmpty() && neighbour.getX() >= bounds.getRight()
                && neighbour.getY() < bounds.getBottom() && neighbour.getBottom() > bounds.getY())
                right = juce::jmin (right, neighbour.getX() - PinkXP::ui (2));
        const int desiredW = juce::jmax (editBounds.getWidth(), PinkXP::ui (64));
        editBounds.setWidth (juce::jmax (bounds.getWidth(), juce::jmin (desiredW, right - editBounds.getX())));
        const int minH = PinkXP::ui (18);
        if (editBounds.getHeight() < minH)
            editBounds = editBounds.withSizeKeepingCentre (editBounds.getWidth(), minH);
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
// 拖放图片封面或音频文件（自动提取 ID3v2 / FLAC / MP4 元数据与内嵌封面，#11/#12）
// ==========================================================
bool TrackCardModule::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
    {
        if (y2k::audio_formats::isSupportedImagePath (f)
            || y2k::audio_formats::isSupportedAudioPath (f))
        {
            return true;
        }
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
    bool appliedAny = false;
    bool loadedImage = false;
    bool loadedAudio = false;

    for (const auto& f : files)
    {
        const juce::File file (f);
        if (! loadedImage && y2k::audio_formats::isSupportedImageFile (file))
        {
            if (loadCustomCoverFromFile (file))
            {
                loadedImage = true;
                appliedAny  = true;
            }
        }
        else if (! loadedAudio && y2k::audio_formats::isSupportedAudioFile (file))
        {
            if (importMetadataFromAudioFile (file))
            {
                loadedAudio = true;
                appliedAny  = true;
            }
        }

        if (loadedImage && loadedAudio)
            break;
    }

    if (appliedAny && onParamChangedByUser)
        onParamChangedByUser (*this);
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
    // Keep the underlying row at its original width while typing. The editor
    // shows the live text and updates the stored value, including on Escape.
    const auto manualBpm = (inlineField_ == InlineEditField::bpm ? inlineOriginalText_ : customBpm_).trim();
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
    const auto manualKey = (inlineField_ == InlineEditField::key ? inlineOriginalText_ : customKey_).trim();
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

float TrackCardModule::fontScaleFactor() const noexcept
{
    return juce::jlimit (kMinFontScalePct, kMaxFontScalePct, fontScalePct_) * 0.01f;
}

juce::Font TrackCardModule::makeScaledCardFont (float basePt, int maxHeightPx, int styleFlags) const
{
    float targetPt = juce::jlimit (7.5f, 48.0f, basePt * PinkXP::uiScale() * fontScaleFactor());
    auto font = PinkXP::getAxisFont (targetPt, styleFlags);
    if (maxHeightPx > 0)
    {
        const float maxH = juce::jmax (9.0f, (float) maxHeightPx * 1.04f);
        const float curH = font.getHeight();
        if (curH > maxH && curH > 1.0f)
        {
            targetPt = juce::jmax (7.5f, targetPt * (maxH / curH));
            font = PinkXP::getAxisFont (targetPt, styleFlags);
        }
    }
    return font;
}

#if defined(Y2K_PETJAM_INTEGRATED)
juce::Rectangle<float> TrackCardModule::RoomLabel::ink() const
{
    if (! font || row.isEmpty() || text.isEmpty()) return {};
    // This work is lazy. Cards with no pets never measure labels here.
    if (measured < 0.f) measured = juce::GlyphArrangement::getStringWidth (*font, text);
    const auto rect = row.toFloat();
    const float w = std::min (rect.getWidth(), measured);
    const float h = std::min (rect.getHeight(), font->getHeight());
    const float x = centred ? rect.getCentreX() - .5f * w : rect.getX();
    return { x, rect.getCentreY() - .5f * h + PinkXP::opticalNudge (*font), w, h };
}
#endif

void TrackCardModule::drawCardLabel (juce::Graphics& g, const juce::String& text,
                                     juce::Rectangle<int> row, juce::Justification just,
                                     const juce::Font& font, juce::Colour col,
                                     bool useEllipses, bool title, juce::Colour halo)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    auto& label = title ? titleLabel_ : creditLabel_;
    if (! label.font || *label.font != font || label.text != text)
    {
        label.measured = -1.f;
        label.text = text;
        label.font = font;
    }
    label.row = row;
    label.centred = just.testFlags (juce::Justification::horizontallyCentred);
   #endif
    drawCardTextOptically (g, text, row, just, font, col, useEllipses, title, halo);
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
    // A paint may cover only the peak LEDs or spinning disc. Leave both change
    // cursors to the timer so it still repaints the title, transport and cover.
    if (! isPluginHost_ && followSystem_)
    {
        auto& svc = y2k::media::SystemMediaService::getInstance();
        auto paintSerial = latestMediaSnap_.serial;
        y2k::lab::pollMediaSnapshotIfChanged (svc, paintSerial, latestMediaSnap_);
    }
    rebuildCachedCoversIfNeeded (latestMediaSnap_);

    coverHitRc_     = {};
    peakLedRc_      = {};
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
        PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
    }

    const int skin = y2k::exclusive::index();
    const bool special = isThemeExclusive();
    static constexpr Style layouts[] = {
        Style::cassetteTape, Style::studioPlate, Style::posterHero, Style::cdJewel,
        Style::cdJewel, Style::editorialMinimal, Style::posterHero, Style::cassetteTape,
        Style::studioPlate, Style::cdJewel, Style::cassetteTape, Style::studioPlate,
        Style::posterHero, Style::editorialMinimal, Style::studioPlate, Style::posterHero,
        Style::studioPlate, Style::cassetteTape
    };
    const auto selected = special ? layouts[skin] : style_;
    const int pad = juce::jmax (4, PinkXP::ui (6));
    // The minimum 70 px framed card has just 43 px of content at 1x.
    const int padY = juce::jlimit (1, pad, (contentBounds.getHeight() - PinkXP::ui (42)) / 2);
    auto inner = contentBounds.reduced (pad, padY);
    if (special && inner.getHeight()>95)
    {
        auto rail=inner.removeFromBottom(juce::jmin(22,inner.getHeight()/7));
        const float level = y2k::exclusive::unit(1.f+(peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_)/60.f);
        const auto c=y2k::exclusive::pigment(moduleAccent(PinkXP::chartAnchor));
        const int d = rail.getHeight();
        const auto badge = rail.removeFromLeft (d*2);
        y2k::exclusive::head (g, badge.getCentre().toFloat(), .41f*d, c);
        if (rail.getWidth() >= 182)
        {
            auto value = rail.removeFromRight (juce::jmin (83, rail.getWidth()/4));
            const auto db = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
            const auto label = (db > -60.f && std::isfinite (db) ? juce::String (db,1) : juce::String ("--")) + " dB";
            g.setFont (PinkXP::instrumentFont (juce::jmin (16.f, d*.84f)));
            g.setColour (db >= 0.f ? PinkXP::danger : PinkXP::readableInkOn (PinkXP::content));
            g.drawFittedText (label, value, juce::Justification::centredRight, 1);
        }
        y2k::exclusive::levelTrack (g, rail.reduced (1,2).toFloat(), level, c);
        inner.removeFromBottom(2);
    }
    if (inner.getWidth() >= 80 && inner.getHeight() >= 16)
    {
        // Account for fixed-pixel guards as well as scaled padding. A cassette
        // also needs room for its banner, footer and two lines of track info.
        int fullHeight = juce::jmax (68, PinkXP::ui (68));
        if (selected == Style::posterHero)
            fullHeight = juce::jmax (fullHeight, 56 + 2 * PinkXP::ui (8));
        else if (selected == Style::cassetteTape)
            fullHeight = juce::jmax (fullHeight, 8 + 2 * PinkXP::ui (6) + 2 * PinkXP::ui (20)
                                                 + PinkXP::ui (4) + PinkXP::ui (30));
        if (selected == Style::compactBar || inner.getHeight() < fullHeight)
        {
            paintCompactBar (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
        }
        else
        {
            switch (selected)
            {
                case Style::posterHero:
                    paintPosterHero (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
                    break;
                case Style::cdJewel:
                    paintCdJewel (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
                    break;
                case Style::cassetteTape:
                    paintCassetteTape (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
                    break;
                case Style::editorialMinimal:
                    paintEditorialMinimal (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
                    break;
                case Style::studioPlate:
                case Style::compactBar:
                default:
                    paintStudioPlate (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
                    break;
            }
        }
    }

    // 与全软件其他模块保持一致：Glass 顶玻璃反光穹顶 / Neon 内沿辉光 / CRT 扫描线+暗角
    // （Pixel XP / Chrome / Modern / Green Screen 下严格 no-op，零额外开销）
    if (! overlayMode)
    {
        PinkXP::Craft::drawCanvasFinishOverlay (g, contentBounds.reduced (2));
    }
}

const juce::Image* TrackCardModule::resolveScaledCoverForSize (const juce::Image& coverImg,
                                                               int targetPhysSide) const
{
    if (! coverImg.isValid())
        return nullptr;
    if (pixelCoverFilter_)
        return &coverImg;

    const int clampedSide = juce::jlimit (16, kTrackCardCoverMaxSide, targetPhysSide);
    const juce::Image* imgToDraw = &coverImg;
    if (coverImg.getWidth() > clampedSide || coverImg.getHeight() > clampedSide)
    {
        const bool isCustom = (&coverImg == &customCoverDisplay_);
        if (isCustom)
        {
            if (! customCoverScaledCache_.isValid() || customCoverScaledSide_ != clampedSide)
            {
                customCoverScaledCache_ = makeSquareSoftwareCover (coverImg, clampedSide);
                customCoverScaledSide_  = clampedSide;
            }
            if (customCoverScaledCache_.isValid())
                imgToDraw = &customCoverScaledCache_;
        }
        else
        {
            if (! mediaCoverScaledCache_.isValid()
                || mediaCoverScaledSide_ != clampedSide
                || mediaCoverScaledGen_ != cachedMediaArtGen_)
            {
                mediaCoverScaledCache_ = makeSquareSoftwareCover (coverImg, clampedSide);
                mediaCoverScaledSide_  = clampedSide;
                mediaCoverScaledGen_   = cachedMediaArtGen_;
            }
            if (mediaCoverScaledCache_.isValid())
                imgToDraw = &mediaCoverScaledCache_;
        }
    }
    return imgToDraw;
}

void TrackCardModule::drawCoverBox (juce::Graphics& g,
                                    juce::Rectangle<int> box,
                                    const juce::Image& coverImg,
                                    bool playingIndicator,
                                    bool overlayMode,
                                    bool greenScreenOverlay,
                                    bool dropHighlight,
                                    bool withDropShadow) const
{
    if (box.getWidth() < 16 || box.getHeight() < 16)
        return;

    const auto  pal   = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const auto& tok   = PinkXP::getSkinTokens();
    const float physScale = juce::jlimit (1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const bool  spinningNow = playingIndicator || (discAngularVel_ > 0.08f) || computeDesiredSpinActive();

    auto drawRotatedSquareCoverInCircle = [&] (juce::Point<float> centre, float radius, float angleRad)
    {
        if (! coverImg.isValid() || radius < 2.0f)
            return false;

        const int targetSide = juce::jlimit (16, kTrackCardCoverMaxSide,
                                             juce::roundToInt ((radius * 2.0f + 2.0f) * physScale));
        const auto* imgToDraw = resolveScaledCoverForSize (coverImg, targetSide);
        if (imgToDraw == nullptr || ! imgToDraw->isValid())
            return false;

        juce::Graphics::ScopedSaveState circleClip (g);
        juce::Path discClip;
        discClip.addEllipse (centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f);
        g.reduceClipRegion (discClip);
        g.setOpacity (1.0f);
        g.setImageResamplingQuality (pixelCoverFilter_
                                         ? juce::Graphics::lowResamplingQuality
                                         : juce::Graphics::mediumResamplingQuality);

        const float srcW  = (float) juce::jmax (1, imgToDraw->getWidth());
        const float srcH  = (float) juce::jmax (1, imgToDraw->getHeight());
        const float scale = (radius * 2.0f + 1.2f) / juce::jmin (srcW, srcH);
        const auto xf = juce::AffineTransform::translation (-srcW * 0.5f, -srcH * 0.5f)
                            .scaled (scale, scale)
                            .rotated (angleRad)
                            .translated (centre.x, centre.y);
        g.drawImageTransformed (*imgToDraw, xf, false);
        return true;
    };

    auto drawFlatCoverInRect = [&] (juce::Rectangle<int> rc)
    {
        if (rc.isEmpty())
            return;
        if (! coverImg.isValid())
        {
            drawDropLogoPlaceholder (g, rc, pal, dropHighlight);
            return;
        }
        const int targetSide = juce::jlimit (16, kTrackCardCoverMaxSide,
                                             juce::roundToInt ((float) juce::jmax (rc.getWidth(), rc.getHeight()) * physScale));
        const auto* imgToDraw = resolveScaledCoverForSize (coverImg, targetSide);
        if (imgToDraw == nullptr || ! imgToDraw->isValid())
            return;

        g.setOpacity (1.0f);
        const bool preFilteredExact = (! pixelCoverFilter_)
                                   && (imgToDraw->getWidth() == targetSide && imgToDraw->getHeight() == targetSide);
        g.setImageResamplingQuality (pixelCoverFilter_
                                         ? juce::Graphics::lowResamplingQuality
                                         : (preFilteredExact && std::abs (physScale - 1.0f) < 1.0e-3f
                                                ? juce::Graphics::lowResamplingQuality
                                                : juce::Graphics::mediumResamplingQuality));
        g.drawImage (*imgToDraw,
                     rc.getX(), rc.getY(), rc.getWidth(), rc.getHeight(),
                     0, 0, imgToDraw->getWidth(), imgToDraw->getHeight());
    };

    // ---- 样式 1：旋转黑胶唱盘（Spinning Vinyl + 复古唱臂 + 同心声槽 + 棱面反光）----
    if (coverStyle_ == CoverStyle::spinningVinyl)
    {
        if (withDropShadow)
        {
            g.setColour (overlayMode ? juce::Colours::black.withAlpha (0.80f) : PinkXP::dark.withAlpha (0.42f));
            g.fillRect (box.translated (2, 2));
        }

        const auto deckBg = pal.surface.interpolatedWith (juce::Colours::black, pal.isDark ? 0.42f : 0.22f);
        g.setColour (deckBg);
        g.fillRect (box);
        g.setColour (dropHighlight ? pal.accent : PinkXP::dark);
        g.drawRect (box, 2);

        const auto inner = box.reduced (2);
        if (inner.getWidth() >= 44)
        {
            const auto screwCol = pal.hairline.withAlpha (0.75f);
            g.setColour (screwCol);
            g.fillRect (inner.getX() + 2,     inner.getY() + 2,      2, 2);
            g.fillRect (inner.getX() + 2,     inner.getBottom() - 4, 2, 2);
            g.fillRect (inner.getRight() - 4, inner.getBottom() - 4, 2, 2);
        }

        const float side = (float) juce::jmin (inner.getWidth(), inner.getHeight());
        const juce::Point<float> c ((float) inner.getCentreX() - side * 0.03f, (float) inner.getCentreY());
        const float rOuter = juce::jmax (6.0f, side * 0.46f);
        const float rLabel = rOuter * 0.47f;
        const float rHole  = juce::jmax (2.0f, rOuter * 0.075f);

        // 唱片外盘（深黑胶底 + 硬边亮环）
        g.setColour (juce::Colour (0xff121217));
        g.fillEllipse (c.x - rOuter, c.y - rOuter, rOuter * 2.0f, rOuter * 2.0f);
        g.setColour (juce::Colour (0xff343442));
        g.drawEllipse (c.x - rOuter, c.y - rOuter, rOuter * 2.0f, rOuter * 2.0f, 1.3f);

        // 旋转棱面高光扇区（纯几何扇片，零高斯模糊）
        if (rOuter >= 14.0f)
        {
            const float sheenBase = discAngleRad_ * 0.35f + 0.58f;
            for (int w = 0; w < 2; ++w)
            {
                const float a0 = sheenBase + (float) w * juce::MathConstants<float>::pi;
                juce::Path wedge;
                wedge.addPieSegment (c.x - rOuter + 1.5f, c.y - rOuter + 1.5f,
                                     (rOuter - 1.5f) * 2.0f, (rOuter - 1.5f) * 2.0f,
                                     a0 - 0.22f, a0 + 0.22f, 0.48f);
                g.setColour (juce::Colours::white.withAlpha (0.11f));
                g.fillPath (wedge);
            }

            // 同心微纹音槽
            const int grooveCount = (rOuter >= 42.0f) ? 5 : 3;
            for (int gi = 0; gi < grooveCount; ++gi)
            {
                const float t  = (float) (gi + 1) / (float) (grooveCount + 1);
                const float rg = rLabel + 2.0f + t * (rOuter - rLabel - 3.5f);
                if (rg > rLabel + 1.5f && rg < rOuter - 1.5f)
                {
                    g.setColour ((gi % 2 == 0) ? juce::Colours::white.withAlpha (0.09f)
                                               : juce::Colours::black.withAlpha (0.45f));
                    g.drawEllipse (c.x - rg, c.y - rg, rg * 2.0f, rg * 2.0f, 0.85f);
                }
            }
        }

        // 中心旋转黑胶盘芯贴纸（优先旋转用户封面，空态旋转复古双色 RPM 盘标）
        if (! drawRotatedSquareCoverInCircle (c, rLabel, discAngleRad_))
        {
            juce::Path topHalf, botHalf;
            topHalf.addPieSegment (c.x - rLabel, c.y - rLabel, rLabel * 2.0f, rLabel * 2.0f,
                                   discAngleRad_ - juce::MathConstants<float>::halfPi,
                                   discAngleRad_ + juce::MathConstants<float>::halfPi, 0.0f);
            botHalf.addPieSegment (c.x - rLabel, c.y - rLabel, rLabel * 2.0f, rLabel * 2.0f,
                                   discAngleRad_ + juce::MathConstants<float>::halfPi,
                                   discAngleRad_ + juce::MathConstants<float>::pi * 1.5f, 0.0f);
            g.setColour (pal.accent);
            g.fillPath (topHalf);
            g.setColour (pal.surface);
            g.fillPath (botHalf);
        }
        g.setColour (dropHighlight ? pal.accentHot : pal.accent);
        g.drawEllipse (c.x - rLabel, c.y - rLabel, rLabel * 2.0f, rLabel * 2.0f, 1.3f);

        // 中心金属轴领与唱针主轴孔
        g.setColour (juce::Colour (0xff1c1c24));
        g.fillEllipse (c.x - rHole * 1.85f, c.y - rHole * 1.85f, rHole * 3.7f, rHole * 3.7f);
        g.setColour (deckBg);
        g.fillEllipse (c.x - rHole, c.y - rHole, rHole * 2.0f, rHole * 2.0f);

        // 右上角复古金属唱臂（播放/旋转时搭在黑胶声槽上，静止时微抬至外缘）
        if (side >= 32.0f)
        {
            const juce::Point<float> pivot ((float) inner.getRight() - side * 0.14f,
                                            (float) inner.getY()     + side * 0.15f);
            const float armAngle = spinningNow ? 0.44f : 0.16f;
            const juce::Point<float> elbow (pivot.x - std::sin (armAngle) * side * 0.46f,
                                            pivot.y + std::cos (armAngle) * side * 0.46f);
            const juce::Point<float> head  (elbow.x - std::sin (armAngle + 0.42f) * side * 0.14f,
                                            elbow.y + std::cos (armAngle + 0.42f) * side * 0.14f);

            const float baseR = juce::jmax (2.5f, side * 0.065f);
            g.setColour (PinkXP::dark);
            g.fillRect (juce::Rectangle<float> (pivot.x - baseR, pivot.y - baseR, baseR * 2.0f, baseR * 2.0f).toNearestInt());
            g.setColour (pal.titleInk.withAlpha (0.86f));
            g.drawLine (pivot.x, pivot.y, elbow.x, elbow.y, juce::jmax (1.4f, side * 0.028f));
            g.setColour (pal.accentHot);
            g.drawLine (elbow.x, elbow.y, head.x, head.y, juce::jmax (2.0f, side * 0.044f));
        }

        if (spinningNow && inner.getWidth() >= 28)
        {
            const juce::Rectangle<int> ledRc (inner.getRight() - 9, inner.getBottom() - 9, 7, 7);
            g.setColour (juce::Colours::black.withAlpha (0.78f));
            g.fillRect (ledRc);
            PinkXP::Craft::drawStatusLed (g, ledRc.toFloat().reduced (1.0f), PinkXP::ok, true, ! greenScreenOverlay);
        }
        return;
    }

    // ---- 样式 2：千禧旋转光盘（Y2K CD-ROM 全盘彩印 + 全息折射扇面 + 透明内夹环）----
    if (coverStyle_ == CoverStyle::spinningMiniCd)
    {
        if (withDropShadow)
        {
            g.setColour (overlayMode ? juce::Colours::black.withAlpha (0.80f) : PinkXP::dark.withAlpha (0.42f));
            g.fillRect (box.translated (2, 2));
        }

        const auto trayBg = pal.surface.interpolatedWith (juce::Colours::black, pal.isDark ? 0.30f : 0.10f);
        g.setColour (trayBg);
        g.fillRect (box);
        g.setColour (dropHighlight ? pal.accent : PinkXP::dark);
        g.drawRect (box, 2);

        const auto inner = box.reduced (2);
        const float side = (float) juce::jmin (inner.getWidth(), inner.getHeight());
        const juce::Point<float> c ((float) inner.getCentreX(), (float) inner.getCentreY());
        const float rOuter = juce::jmax (6.0f, side * 0.465f);
        const float rArt   = rOuter * 0.93f;
        const float rHub   = rOuter * 0.31f;
        const float rHole  = juce::jmax (2.5f, rOuter * 0.145f);

        // 聚碳酸酯银亮外圈
        g.setColour (juce::Colour (0xffd6dce8));
        g.fillEllipse (c.x - rOuter, c.y - rOuter, rOuter * 2.0f, rOuter * 2.0f);
        g.setColour (PinkXP::dark);
        g.drawEllipse (c.x - rOuter, c.y - rOuter, rOuter * 2.0f, rOuter * 2.0f, 1.2f);

        // 全盘旋转封面（空态为千禧金属银数据光盘 + 旋转轨道弧）
        if (! drawRotatedSquareCoverInCircle (c, rArt, discAngleRad_))
        {
            g.setColour (juce::Colour (0xffc8d0df));
            g.fillEllipse (c.x - rArt, c.y - rArt, rArt * 2.0f, rArt * 2.0f);
            for (int ri = 0; ri < 3; ++ri)
            {
                const float rr = rHub + (rArt - rHub) * (0.28f + 0.25f * (float) ri);
                juce::Path arc;
                arc.addCentredArc (c.x, c.y, rr, rr, 0.0f,
                                   discAngleRad_ + (float) ri * 0.9f,
                                   discAngleRad_ + (float) ri * 0.9f + 1.35f, true);
                g.setColour ((ri % 2 == 0) ? pal.accent.withAlpha (0.55f) : pal.accent2.withAlpha (0.55f));
                g.strokePath (arc, juce::PathStrokeType (1.2f));
            }
        }

        // 千禧全息棱镜折射十字扇光（青 + 品红硬边光学扇区）
        if (rArt >= 14.0f)
        {
            const float prismBase = -0.62f;
            for (int w = 0; w < 2; ++w)
            {
                const float a = prismBase + (float) w * juce::MathConstants<float>::pi;
                juce::Path cyanWedge, pinkWedge;
                cyanWedge.addPieSegment (c.x - rArt, c.y - rArt, rArt * 2.0f, rArt * 2.0f,
                                         a - 0.20f, a - 0.02f, 0.31f);
                pinkWedge.addPieSegment (c.x - rArt, c.y - rArt, rArt * 2.0f, rArt * 2.0f,
                                         a - 0.02f, a + 0.16f, 0.31f);
                g.setColour (juce::Colour (0xff00f0ff).withAlpha (0.18f));
                g.fillPath (cyanWedge);
                g.setColour (juce::Colour (0xffff3cb8).withAlpha (0.16f));
                g.fillPath (pinkWedge);
            }
        }

        // CD 内圈透明夹持环 + 镜面反射带 + 中心卡扣孔
        g.setColour (juce::Colour (0xffe4e9f2).withAlpha (0.86f));
        g.fillEllipse (c.x - rHub, c.y - rHub, rHub * 2.0f, rHub * 2.0f);
        g.setColour (PinkXP::dark.withAlpha (0.65f));
        g.drawEllipse (c.x - rHub, c.y - rHub, rHub * 2.0f, rHub * 2.0f, 1.0f);
        g.setColour (pal.accent.withAlpha (0.72f));
        g.drawEllipse (c.x - rHub * 0.72f, c.y - rHub * 0.72f, rHub * 1.44f, rHub * 1.44f, 1.1f);

        g.setColour (trayBg);
        g.fillEllipse (c.x - rHole, c.y - rHole, rHole * 2.0f, rHole * 2.0f);
        g.setColour (PinkXP::dark);
        g.drawEllipse (c.x - rHole, c.y - rHole, rHole * 2.0f, rHole * 2.0f, 1.1f);
        return;
    }

    // ---- 样式 3：CRT 监视器框（扫描线 + 荧光色差边 + 取景框角标 + REC 状态标）----
    if (coverStyle_ == CoverStyle::crtMonitor)
    {
        if (withDropShadow)
        {
            g.setColour (overlayMode ? juce::Colours::black.withAlpha (0.80f) : PinkXP::dark.withAlpha (0.42f));
            g.fillRect (box.translated (2, 2));
        }

        g.setColour (juce::Colour (0xff15171c));
        g.fillRect (box);
        g.setColour (dropHighlight ? pal.accentHot : PinkXP::dark);
        g.drawRect (box, 2);

        const int bezel = (box.getWidth() >= 56) ? 4 : 2;
        const auto screen = box.reduced (bezel);
        drawFlatCoverInRect (screen);

        // 1px 硬边水平扫描线 + 左右微色差磷光边
        g.setColour (juce::Colours::black.withAlpha (0.26f));
        for (int y = screen.getY() + 1; y < screen.getBottom(); y += 2)
            g.fillRect (screen.getX(), y, screen.getWidth(), 1);

        if (screen.getWidth() >= 24)
        {
            g.setColour (juce::Colour (0xff00f0ff).withAlpha (0.32f));
            g.fillRect (screen.getX(), screen.getY(), 1, screen.getHeight());
            g.setColour (juce::Colour (0xffff2e9a).withAlpha (0.32f));
            g.fillRect (screen.getRight() - 1, screen.getY(), 1, screen.getHeight());
            PinkXP::drawPixelCorners (g, screen.reduced (2), pal.accentHot, juce::jmin (6, screen.getWidth() / 5), 1);
        }

        if (screen.getWidth() >= 46 && screen.getHeight() >= 36)
        {
            const juce::Rectangle<int> osdRc (screen.getX() + 4, screen.getY() + 4,
                                              juce::jmin (36, screen.getWidth() - 8), 11);
            g.setColour (juce::Colours::black.withAlpha (0.76f));
            g.fillRect (osdRc);
            g.setColour (playingIndicator ? juce::Colour (0xffff3355) : pal.accent);
            g.fillRect (osdRc.getX() + 2, osdRc.getCentreY() - 2, 4, 4);
            g.setColour (juce::Colours::white);
            g.setFont (PinkXP::getAxisFont (7.5f, juce::Font::bold));
            g.drawText (playingIndicator ? "REC" : "CRT",
                        osdRc.withTrimmedLeft (7), juce::Justification::centredLeft, false);
        }
        g.setColour (pal.accent.withAlpha (0.70f));
        g.drawRect (screen, 1);
        return;
    }

    // ---- 样式 4：拍立得贴纸框（硬边相纸白框 + 顶部斜贴胶带 + 底栏像素刻标）----
    if (coverStyle_ == CoverStyle::polaroidSticker)
    {
        g.setColour (overlayMode ? juce::Colours::black.withAlpha (0.82f) : PinkXP::dark.withAlpha (0.52f));
        g.fillRect (box.translated (2, 2));

        const juce::Colour paperCol (0xfff6f2e9);
        const juce::Colour inkCol   (0xff18151e);
        g.setColour (paperCol);
        g.fillRect (box);
        g.setColour (dropHighlight ? pal.accent : inkCol);
        g.drawRect (box, 2);

        const int margin = juce::jmax (3, box.getWidth() / 14);
        const int chinH  = juce::jmax (7, box.getHeight() * 21 / 100);
        const juce::Rectangle<int> photoRc (box.getX() + margin,
                                            box.getY() + margin,
                                            juce::jmax (8, box.getWidth() - margin * 2),
                                            juce::jmax (8, box.getHeight() - margin - chinH));
        drawFlatCoverInRect (photoRc);
        g.setColour (inkCol);
        g.drawRect (photoRc, 1);

        // 底栏复古胶片刻度与色块签
        const juce::Rectangle<int> chinRc (photoRc.getX(), photoRc.getBottom() + 1,
                                           photoRc.getWidth(), juce::jmax (4, box.getBottom() - 2 - (photoRc.getBottom() + 1)));
        if (chinRc.getHeight() >= 5 && chinRc.getWidth() >= 20)
        {
            const int barY = chinRc.getCentreY() - 1;
            g.setColour (pal.accent);
            g.fillRect (chinRc.getX(), barY, juce::jmin (10, chinRc.getWidth() / 3), 3);
            g.setColour (inkCol.withAlpha (0.72f));
            for (int bx = chinRc.getRight() - 2; bx >= chinRc.getX() + 14; bx -= 3)
                g.fillRect (bx, barY - (bx % 2), 1, 3 + (bx % 2));
        }

        // 顶部拼贴和纸胶带条
        if (box.getWidth() >= 30)
        {
            const int tapeW = juce::jmax (14, box.getWidth() * 38 / 100);
            const int tapeH = juce::jmax (4, juce::jmin (7, margin + 2));
            const juce::Rectangle<int> tapeRc (box.getCentreX() - tapeW / 2, box.getY() + 1, tapeW, tapeH);
            g.setColour (pal.accent.withAlpha (0.78f));
            g.fillRect (tapeRc);
            g.setColour (inkCol);
            g.drawRect (tapeRc, 1);
        }
        return;
    }

    // ---- 样式 5：磁带双轮视窗（封面衬底 + 机械透明视窗 + 同步旋转双六齿带轮）----
    if (coverStyle_ == CoverStyle::cassetteReel)
    {
        if (withDropShadow)
        {
            g.setColour (overlayMode ? juce::Colours::black.withAlpha (0.80f) : PinkXP::dark.withAlpha (0.42f));
            g.fillRect (box.translated (2, 2));
        }

        const auto shellCol = pal.surface.interpolatedWith (juce::Colours::black, pal.isDark ? 0.25f : 0.08f);
        g.setColour (shellCol);
        g.fillRect (box);
        const auto inner = box.reduced (2);
        drawFlatCoverInRect (inner);

        // 卡带上下压边机械护板 + 中央透明带轮观察窗
        const int winH = juce::jmax (10, inner.getHeight() * 44 / 100);
        const juce::Rectangle<int> winRc (inner.getX() + juce::jmax (2, inner.getWidth() / 10),
                                          inner.getCentreY() - winH / 2,
                                          juce::jmax (12, inner.getWidth() - 2 * juce::jmax (2, inner.getWidth() / 10)),
                                          winH);
        g.setColour (juce::Colour (0xff12131a).withAlpha (0.82f));
        g.fillRect (winRc);
        g.setColour (pal.accent);
        g.drawRect (winRc, 1);

        const float reelR = juce::jmax (3.0f, (float) juce::jmin (winRc.getHeight() * 0.36f, winRc.getWidth() * 0.19f));
        const juce::Point<float> leftC  ((float) winRc.getX()     + (float) winRc.getWidth() * 0.27f, (float) winRc.getCentreY());
        const juce::Point<float> rightC ((float) winRc.getRight() - (float) winRc.getWidth() * 0.27f, (float) winRc.getCentreY());

        auto drawReel = [&] (juce::Point<float> rc, float packScale)
        {
            const float packR = reelR * packScale;
            g.setColour (juce::Colour (0xff2a1e1c).withAlpha (0.88f));
            g.fillEllipse (rc.x - packR, rc.y - packR, packR * 2.0f, packR * 2.0f);
            g.setColour (juce::Colour (0xfff0eee8));
            g.fillEllipse (rc.x - reelR, rc.y - reelR, reelR * 2.0f, reelR * 2.0f);
            g.setColour (juce::Colour (0xff12131a));
            g.fillEllipse (rc.x - reelR * 0.52f, rc.y - reelR * 0.52f, reelR * 1.04f, reelR * 1.04f);

            // 6 颗同步旋转驱动卡齿
            g.setColour (juce::Colour (0xfff0eee8));
            for (int ti = 0; ti < 6; ++ti)
            {
                const float a = discAngleRad_ + (float) ti * (juce::MathConstants<float>::twoPi / 6.0f);
                const float tx = rc.x + std::cos (a) * reelR * 0.56f;
                const float ty = rc.y + std::sin (a) * reelR * 0.56f;
                g.fillRect (juce::Rectangle<float> (tx - 1.0f, ty - 1.0f, 2.0f, 2.0f));
            }
        };

        drawReel (leftC,  1.28f);
        drawReel (rightC, 1.12f);

        if (winRc.getWidth() >= 44)
        {
            const int midX0 = juce::roundToInt (leftC.x  + reelR + 3.0f);
            const int midX1 = juce::roundToInt (rightC.x - reelR - 3.0f);
            if (midX1 > midX0 + 4)
            {
                g.setColour (pal.accentHot.withAlpha (0.75f));
                for (int tx = midX0; tx <= midX1; tx += 3)
                    g.fillRect (tx, winRc.getCentreY() - 1, 1, 3);
            }
        }

        // 底部梯形磁头螺孔座
        if (inner.getHeight() >= 40)
        {
            const int trapW = inner.getWidth() * 58 / 100;
            const juce::Rectangle<int> trapRc (inner.getCentreX() - trapW / 2, inner.getBottom() - 6, trapW, 6);
            g.setColour (shellCol.interpolatedWith (juce::Colours::black, 0.35f));
            g.fillRect (trapRc);
            g.setColour (PinkXP::dark);
            g.drawRect (trapRc, 1);
        }

        g.setColour (dropHighlight ? pal.accentHot : PinkXP::dark);
        g.drawRect (box, 2);
        return;
    }

    const auto  bf    = box.toFloat();
    const float rad   = resolvedCardRadius (box, 5.0f);
    const bool  round = (rad > 0.5f);

    // 1) 皮肤正交封面阴影 / 霓虹外晕
    if (withDropShadow)
    {
        switch (tok.frameStyle)
        {
            case PinkXP::FrameStyle::neonTube:
                if (! greenScreenOverlay)
                {
                    g.setColour (pal.accent.withAlpha (0.28f));
                    g.drawRoundedRectangle (bf.expanded (1.2f), rad + 1.0f, 2.4f);
                }
                break;

            case PinkXP::FrameStyle::modernStudio:
            case PinkXP::FrameStyle::frostedGlass:
                if (! greenScreenOverlay)
                {
                    const auto shCol = juce::Colours::black.withAlpha (pal.isDark ? 0.34f : 0.16f);
                    g.setColour (shCol);
                    g.fillRoundedRectangle (bf.translated (1.5f, 2.5f), rad);
                }
                break;

            case PinkXP::FrameStyle::machinedChrome:
                g.setColour (juce::Colours::black.withAlpha (overlayMode ? 0.55f : 0.30f));
                g.fillRect (box.translated (2, 2));
                break;

            case PinkXP::FrameStyle::pixelBevel:
            case PinkXP::FrameStyle::crtPhosphor:
            case PinkXP::FrameStyle::chromaNone:
            default:
                g.setColour (overlayMode ? juce::Colours::black.withAlpha (0.80f) : PinkXP::dark.withAlpha (0.42f));
                g.fillRect (box.translated (2, 2));
                break;
        }
    }

    // 2) 外框底衬
    const int frameInset = (tok.frameStyle == PinkXP::FrameStyle::modernStudio
                            || tok.frameStyle == PinkXP::FrameStyle::frostedGlass) ? 1 : 2;
    const auto inner     = box.reduced (frameInset);
    const float innerRad = juce::jmax (0.0f, rad - (float) frameInset);

    const auto baseFrameCol = dropHighlight
                                  ? pal.accent
                                  : (tok.frameStyle == PinkXP::FrameStyle::crtPhosphor
                                         ? pal.accent.withAlpha (0.82f)
                                         : (tok.frameStyle == PinkXP::FrameStyle::neonTube
                                                ? pal.accent.withAlpha (0.78f)
                                                : (pal.isDark ? PinkXP::ink.withAlpha (0.26f) : PinkXP::dark)));
    if (frameInset == 2)
    {
        g.setColour (baseFrameCol);
        if (round) g.fillRoundedRectangle (bf, rad);
        else       g.fillRect (box);
    }

    // 3) 封面图像 / 拖放占位框（圆角皮肤自动裁切封面四角，零硬角穿出）
    {
        juce::Graphics::ScopedSaveState clipGuard (g);
        if (innerRad > 0.5f)
        {
            juce::Path clipPath;
            clipPath.addRoundedRectangle (inner.toFloat(), innerRad);
            g.reduceClipRegion (clipPath);
        }

        if (coverImg.isValid())
        {
            // 关键：前面的阴影/边框绘制可能调用了带 alpha < 1 的 setColour，
            // JUCE 的 g.drawImage 会乘以当前 Graphics 不透明度，必须先重置为 1.0f 保证封面 100% 饱满清晰！
            g.setOpacity (1.0f);
            if (pixelCoverFilter_)
            {
                g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                g.drawImage (coverImg,
                             inner.getX(), inner.getY(), inner.getWidth(), inner.getHeight(),
                             0, 0, coverImg.getWidth(), coverImg.getHeight());
            }
            else
            {
                const float physScale = juce::jlimit (1.0f, 4.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
                const int targetPhysSide = juce::jlimit (16, kTrackCardCoverMaxSide,
                    juce::roundToInt ((float) juce::jmax (inner.getWidth(), inner.getHeight()) * physScale));

                const juce::Image* imgToDraw = &coverImg;
                if (coverImg.getWidth() > targetPhysSide || coverImg.getHeight() > targetPhysSide)
                {
                    const bool isCustom = (&coverImg == &customCoverDisplay_);
                    if (isCustom)
                    {
                        if (! customCoverScaledCache_.isValid() || customCoverScaledSide_ != targetPhysSide)
                        {
                            customCoverScaledCache_ = makeSquareSoftwareCover (coverImg, targetPhysSide);
                            customCoverScaledSide_  = targetPhysSide;
                        }
                        if (customCoverScaledCache_.isValid())
                            imgToDraw = &customCoverScaledCache_;
                    }
                    else
                    {
                        if (! mediaCoverScaledCache_.isValid()
                            || mediaCoverScaledSide_ != targetPhysSide
                            || mediaCoverScaledGen_ != cachedMediaArtGen_)
                        {
                            mediaCoverScaledCache_ = makeSquareSoftwareCover (coverImg, targetPhysSide);
                            mediaCoverScaledSide_  = targetPhysSide;
                            mediaCoverScaledGen_   = cachedMediaArtGen_;
                        }
                        if (mediaCoverScaledCache_.isValid())
                            imgToDraw = &mediaCoverScaledCache_;
                    }
                }

                const bool preFilteredExact = (imgToDraw->getWidth() == targetPhysSide
                                               && imgToDraw->getHeight() == targetPhysSide);
                g.setImageResamplingQuality (preFilteredExact
                                                 ? (std::abs (physScale - 1.0f) < 1.0e-3f
                                                        ? juce::Graphics::lowResamplingQuality
                                                        : juce::Graphics::mediumResamplingQuality)
                                                 : juce::Graphics::mediumResamplingQuality);
                g.drawImage (*imgToDraw,
                             inner.getX(), inner.getY(), inner.getWidth(), inner.getHeight(),
                             0, 0, imgToDraw->getWidth(), imgToDraw->getHeight());
            }

            // Frosted Glass：极克制的顶部 20% 玻璃反光边（避免洗白封面）
            if (tok.frameStyle == PinkXP::FrameStyle::frostedGlass && ! greenScreenOverlay && inner.getHeight() >= 24)
            {
                auto sheen = inner.toFloat();
                sheen.setHeight (juce::jmin (4.f, sheen.getHeight() * .14f));
                juce::ColourGradient gloss (juce::Colours::white.withAlpha (0.08f), 0.0f, sheen.getY(),
                                            juce::Colours::white.withAlpha (0.0f),  0.0f, sheen.getBottom(), false);
                g.setGradientFill (gloss);
                g.fillRect (sheen);
            }
        }
        else
        {
            drawDropLogoPlaceholder (g, inner, pal, dropHighlight);
        }
    }

    // 4) 皮肤正交表框精修边
    switch (tok.frameStyle)
    {
        case PinkXP::FrameStyle::machinedChrome:
        {
            g.setColour (dropHighlight ? pal.accent : (pal.isDark ? juce::Colours::black.withAlpha (0.72f) : PinkXP::dark));
            g.drawRect (box, 1);
            const auto bIn = box.reduced (1);
            g.setColour (juce::Colours::white.withAlpha (pal.isDark ? 0.34f : 0.68f));
            g.fillRect (bIn.getX(), bIn.getY(), bIn.getWidth(), 1);
            g.fillRect (bIn.getX(), bIn.getY(), 1, bIn.getHeight());
            g.setColour (juce::Colours::black.withAlpha (pal.isDark ? 0.50f : 0.34f));
            g.fillRect (bIn.getX(), bIn.getBottom() - 1, bIn.getWidth(), 1);
            g.fillRect (bIn.getRight() - 1, bIn.getY(), 1, bIn.getHeight());
            break;
        }
        case PinkXP::FrameStyle::modernStudio:
        {
            g.setColour (dropHighlight ? pal.accent : pal.hairline.withAlpha (0.72f));
            g.drawRoundedRectangle (bf.reduced (0.5f), rad, 1.0f);
            break;
        }
        case PinkXP::FrameStyle::frostedGlass:
        {
            g.setColour (dropHighlight ? pal.accent : (pal.isDark ? juce::Colours::black.withAlpha (0.48f) : PinkXP::dark.withAlpha (0.36f)));
            g.drawRoundedRectangle (bf.reduced (0.5f), rad, 1.0f);
            g.setColour (juce::Colours::white.withAlpha (pal.isDark ? 0.30f : 0.60f));
            g.drawRoundedRectangle (bf.reduced (1.35f), juce::jmax (0.5f, rad - 0.85f), 0.85f);
            break;
        }
        case PinkXP::FrameStyle::neonTube:
        {
            g.setColour (dropHighlight ? pal.accentHot : pal.accentHot.withAlpha (0.90f));
            g.drawRoundedRectangle (bf.reduced (1.0f), juce::jmax (0.5f, rad - 0.5f), 0.95f);
            break;
        }
        case PinkXP::FrameStyle::crtPhosphor:
        {
            PinkXP::drawPixelCorners (g, box, pal.accentHot, 4, 1);
            break;
        }
        case PinkXP::FrameStyle::pixelBevel:
        case PinkXP::FrameStyle::chromaNone:
        default:
            break;
    }

    // 5) 播放态指示灯：走 SkinCraft::drawStatusLed（PixelXP/CRT 方形像素灯；Chrome/Modern/Glass/Neon 精致圆灯）
    if (playingIndicator && inner.getWidth() >= 28)
    {
        const juce::Rectangle<float> ledCollar ((float) (inner.getRight() - 10), (float) (inner.getBottom() - 10), 8.0f, 8.0f);
        g.setColour (juce::Colours::black.withAlpha (0.72f));
        if (tok.statusDotCircular) g.fillEllipse (ledCollar);
        else                       g.fillRect (ledCollar.toNearestInt());
        PinkXP::Craft::drawStatusLed (g, ledCollar.reduced (1.25f), PinkXP::ok, true, ! greenScreenOverlay);
    }
}

void TrackCardModule::drawPeakLedMeter (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        float peakDb,
                                        bool overlayMode,
                                        bool greenScreenOverlay) const
{
    if (area.getWidth() < 28 || area.getHeight() < 8)
        return;

    const auto  pal = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const auto& tok = PinkXP::getSkinTokens();
    const int ledH  = juce::jlimit (7, 11, area.getHeight());
    const juce::Rectangle<int> strip (area.getX(), area.getCentreY() - ledH / 2, area.getWidth(), ledH);

    // 电平槽：正常模式走 SkinCraft::drawPanelWell(..., WellKind::trough)，透明/绿幕走同风格深槽
    if (! overlayMode && ! tok.isChromaKey)
    {
        PinkXP::Craft::drawPanelWell (g, strip, PinkXP::content.darker (pal.isDark ? 0.16f : 0.08f), PinkXP::WellKind::trough);
    }
    else
    {
        const float trRad = (! tok.pixelSnapped && tok.barCellRadius > 0.5f)
                                ? juce::jmin (tok.barCellRadius + 1.25f, (float) strip.getHeight() * 0.42f)
                                : 0.0f;
        const auto troughFill = pal.surface.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.35f);
        g.setColour (troughFill);
        if (trRad > 0.5f) g.fillRoundedRectangle (strip.toFloat(), trRad);
        else              g.fillRect (strip);
        g.setColour (pal.hairline.withAlpha (0.55f));
        if (trRad > 0.5f) g.drawRoundedRectangle (strip.toFloat().reduced (0.5f), trRad, 0.85f);
        else              g.drawRect (strip, 1);
    }

    const int inset = (tok.frameStyle == PinkXP::FrameStyle::pixelBevel || tok.frameStyle == PinkXP::FrameStyle::machinedChrome) ? 2 : 1;
    const auto inner = strip.reduced (inset);
    if (inner.getWidth() < 16 || inner.getHeight() < 3)
        return;

    constexpr int kSegs = 8;
    const float norm     = juce::jlimit (0.0f, 1.0f, (peakDb + 54.0f) / 54.0f);
    const int   litCount = juce::roundToInt (norm * (float) kSegs);
    const int   gap      = juce::jlimit (1, 2, tok.defaultCellGapPx);
    const int   segW     = juce::jmax (2, (inner.getWidth() - gap * (kSegs - 1)) / kSegs);

    for (int i = 0; i < kSegs; ++i)
    {
        const int x = inner.getX() + i * (segW + gap);
        const int w = juce::jmin (segW, inner.getRight() - x);
        if (w <= 0) break;

        const juce::Colour c = (i >= 7) ? PinkXP::danger
                             : (i >= 5) ? PinkXP::warn
                                        : PinkXP::ok;
        const bool isLit = (i < litCount);
        const juce::Rectangle<int> cellRc (x, inner.getY(), w, inner.getHeight());
        if (isLit)
        {
            PinkXP::Craft::drawMeterCell (g, cellRc, c, true, (i == litCount - 1) ? 0.35f : 0.0f);
        }
        else if (! greenScreenOverlay)
        {
            if (! overlayMode && ! tok.isChromaKey)
            {
                PinkXP::Craft::drawMeterCell (g, cellRc, c, false, 0.0f);
            }
            else
            {
                g.setColour (c.withAlpha (0.18f));
                if (! tok.pixelSnapped && tok.barCellRadius > 0.5f)
                    g.fillRoundedRectangle (cellRc.toFloat(), juce::jmin (tok.barCellRadius, (float) cellRc.getHeight() * 0.45f));
                else
                    g.fillRect (cellRc);
            }
        }
    }
}

void TrackCardModule::drawFooterStamps (juce::Graphics& g,
                                        juce::Rectangle<int> row,
                                        float progress01,
                                        bool activeTransport,
                                        bool overlayMode,
                                        bool greenScreenOverlay,
                                        bool compact)
{
    if (row.getWidth() < 60 || row.getHeight() < 12)
        return;

    const auto  pal = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const auto& tok = PinkXP::getSkinTokens();
    auto work = row;
    const float gentleScale = juce::jlimit (0.90f, 1.12f, 0.85f + 0.15f * fontScaleFactor());
    float badgePt   = (compact ? 9.5f : 10.0f) * gentleScale;
    int   pillPad   = PinkXP::ui (10);
    int   pillGap   = PinkXP::ui (5);
    const int badgeH = juce::jmin (work.getHeight(), PinkXP::ui (compact ? 17 : 19));
    auto  badgeFont = PinkXP::fitFontToHeight (
        PinkXP::getAxisFont (badgePt * PinkXP::uiScale(), juce::Font::bold), (float) juce::jmax (10, badgeH - 3));

    // 1) 右下角硬件丝印：强制常驻 Y2K METER // FREE（样式与 6 套皮肤完全正交）
    juce::String hwText = (getWidth() < PinkXP::ui (320))
                              ? juce::String ("Y2K // FREE")
                              : juce::String ("Y2K METER // FREE");
    int hwPillW = measureTagPillWidth (hwText, badgeFont, pillPad);
    if (hwPillW > work.getWidth() && hwText != "Y2K // FREE")
    {
        hwText  = "Y2K // FREE";
        hwPillW = measureTagPillWidth (hwText, badgeFont, pillPad);
    }
    if (hwPillW > work.getWidth())
    {
        badgePt   = 8.2f;
        pillPad   = PinkXP::ui (6);
        badgeFont = PinkXP::fitFontToHeight (
            PinkXP::getAxisFont (badgePt * PinkXP::uiScale(), juce::Font::bold), (float) juce::jmax (10, badgeH - 3));
        hwPillW   = measureTagPillWidth (hwText, badgeFont, pillPad);
    }

    {
        const int hwW = juce::jmin (work.getWidth(), hwPillW);
        if (hwW >= 24)
        {
            hwBadgeRc_       = work.removeFromRight (hwW).withSizeKeepingCentre (hwW, badgeH);
            lastHwBadgeText_ = hwText;
            const auto bg    = overlayMode
                                   ? pal.surface.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.25f)
                                   : (pal.isDark ? PinkXP::face.interpolatedWith (juce::Colours::black, 0.35f) : PinkXP::dark);
            const auto bdr   = pal.accent;
            const auto fg    = PinkXP::readableInkOn (bg);
            drawTagPill (g, hwBadgeRc_, hwText, badgeFont, bg, bdr, fg, overlayMode);
            if (work.getWidth() > pillGap)
                work.removeFromRight (pillGap);
        }
    }

    // 2) 仅 VST3/AU 保留左侧 DAW 小节进度条（走 SkinCraft::drawContinuousBar，6 皮肤工艺 100% 统一）
    if (isPluginHost_ && showTransportBar_ && work.getWidth() >= 32)
    {
        const int barH = juce::jlimit (6, 10, work.getHeight() - 4);
        const juce::Rectangle<int> track (work.getX(), work.getCentreY() - barH / 2, work.getWidth(), barH);
        progressBarRc_ = track;

        if (overlayMode)
        {
            const float trRad = (! tok.pixelSnapped && tok.barCellRadius > 0.5f)
                                    ? juce::jmin (tok.barCellRadius + 1.0f, (float) track.getHeight() * 0.45f)
                                    : 0.0f;
            g.setColour (pal.surface.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.35f));
            if (trRad > 0.5f) g.fillRoundedRectangle (track.toFloat(), trRad);
            else              g.fillRect (track);
            g.setColour (pal.hairline.withAlpha (0.55f));
            if (trRad > 0.5f) g.drawRoundedRectangle (track.toFloat().reduced (0.5f), trRad, 0.85f);
            else              g.drawRect (track, 1);
        }

        const auto innerBar = track.reduced (tok.frameStyle == PinkXP::FrameStyle::pixelBevel ? 2 : 1);
        const float litW = (float) innerBar.getWidth() * juce::jlimit (0.0f, 1.0f, progress01);
        const auto barCol = activeTransport ? moduleAccent (PinkXP::chartAnchor, .7f) : PinkXP::shdw;
        if (! overlayMode && ! tok.isChromaKey)
            PinkXP::Craft::drawPanelWell (g, track, PinkXP::content.darker (pal.isDark ? 0.14f : 0.05f), PinkXP::WellKind::trough);
        if (litW > 0.5f)
        {
            if (tok.hardPixelSteps)
            {
                const int intLitW = juce::roundToInt (litW);
                for (int x = 0; x < intLitW; x += 5)
                {
                    const int sw = juce::jmin (4, intLitW - x);
                    PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (innerBar.getX() + x, innerBar.getY(), sw, innerBar.getHeight()),
                                                  barCol, true, 0.0f);
                }
            }
            else
            {
                PinkXP::Craft::drawContinuousBar (g, innerBar.toFloat(), innerBar.toFloat().withWidth (litW),
                                                  barCol, false, false);
            }
        }
    }
}

// ==========================================================
// Style 0: Studio Plate（皮肤正交硬件工作室铭牌）
// ==========================================================
void TrackCardModule::paintStudioPlate (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        const HostPlayheadSnapshot& ph,
                                        const y2k::media::SystemMediaSnapshot& mediaSnap,
                                        bool transparentOverlay,
                                        bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const auto pal = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const auto& tok = PinkXP::getSkinTokens();
    const float scale = fontScaleFactor();
    auto work = area;

    const int naturalH = PinkXP::ui (juce::roundToInt (168.0f * juce::jmax (1.0f, scale * 0.92f)));
    if (work.getHeight() > naturalH + PinkXP::ui (24))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    drawSkinCardContainer (g, work, pal, /*heavyBorderOnPixel=*/false);
    if (! overlayMode)
    {
        const int spineW  = PinkXP::ui (3);
        const int spineY  = (tok.frameStyle == PinkXP::FrameStyle::modernStudio || tok.frameStyle == PinkXP::FrameStyle::frostedGlass)
                                ? (work.getY() + PinkXP::ui (5)) : (work.getY() + 1);
        const int spineH  = juce::jmax (8, work.getHeight() - (spineY - work.getY()) * 2);
        const int spineX  = (tok.frameStyle == PinkXP::FrameStyle::modernStudio || tok.frameStyle == PinkXP::FrameStyle::frostedGlass)
                                ? (work.getX() + PinkXP::ui (3)) : work.getX();
        drawSkinAccentSpine (g, { spineX, spineY, spineW, spineH }, pal);
        drawSkinCornerDecor (g, work, pal, false);
        work = work.withTrimmedLeft (PinkXP::ui (9)).reduced (PinkXP::ui (6), PinkXP::ui (6));
    }
    else
    {
        const int spineW = PinkXP::ui (3);
        drawSkinAccentSpine (g, { work.getX() + PinkXP::ui (4), work.getY() + PinkXP::ui (6), spineW, juce::jmax (8, work.getHeight() - PinkXP::ui (12)) }, pal);
        work = work.withTrimmedLeft (PinkXP::ui (10)).reduced (PinkXP::ui (7), PinkXP::ui (7));
    }

    if (work.getWidth() < 70 || work.getHeight() < 40)
        return;

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    // 左侧 1:1 封面 / Logo 槽（阴影、圆角与表框完全跟随当前皮肤）
    const auto clipRc = g.getClipBounds();
    peakLedRc_ = {};
    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (200))
    {
        const int maxSide = juce::jmin (PinkXP::ui (150), juce::jmin (work.getHeight() - 2, work.getWidth() * 34 / 100));
        const int side    = juce::jlimit (48, juce::jmax (48, maxSide), work.getHeight() - 2);
        const auto artRc  = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_       = artRc;
        if (clipRc.intersects (artRc.expanded (6)))
            drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, greenScreenOverlay, fileDragOver_, true);
        work.removeFromLeft (PinkXP::ui (11));
    }

    const float tagScale = juce::jlimit (0.85f, 1.25f, 0.78f + 0.22f * scale);
    const int   pillH    = juce::jlimit (PinkXP::ui (15), PinkXP::ui (22),
                                         PinkXP::ui (juce::roundToInt (16.5f * tagScale)));
    const auto  tagFont  = PinkXP::fitFontToHeight (
        PinkXP::getAxisFont (9.4f * PinkXP::uiScale() * tagScale, juce::Font::bold), (float) juce::jmax (10, pillH - 4));

    const bool showTransportUi = isPluginHost_ && showTransportBar_;

    // 顶部遥测标签行：[VST3: BAR 017.2] | BPM | KEY | Peak LED + 皮肤正交分隔轨线
    if ((showBpmKey_ || showTransportUi) && work.getHeight() >= pillH + PinkXP::ui (68))
    {
        auto topRow = work.removeFromTop (pillH + PinkXP::ui (2));
        work.removeFromTop (PinkXP::ui (3));

        if (showBpmKey_ && topRow.getWidth() >= PinkXP::ui (140))
        {
            const auto ledRc = topRow.removeFromRight (PinkXP::ui (54));
            peakLedRc_       = ledRc;
            topRow.removeFromRight (PinkXP::ui (5));
            if (clipRc.intersects (ledRc.expanded (2)))
            {
                const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
                drawPeakLedMeter (g, ledRc, peakDb, overlayMode, greenScreenOverlay);
            }
        }

        auto addTag = [&] (const juce::String& txt, bool accent, bool dimmed, juce::Rectangle<int>* outHitRc)
        {
            if (txt.isEmpty()) return;
            const int w = measureTagPillWidth (txt, tagFont);
            if (topRow.getWidth() < w) return;
            const auto rc = topRow.removeFromLeft (w).withSizeKeepingCentre (w, pillH);
            if (outHitRc != nullptr)
                *outHitRc = rc;
            if (clipRc.intersects (rc.expanded (2)))
            {
                const auto fgCol = accent ? PinkXP::readableInkOn (pal.selection) : (dimmed ? pal.titleInk.withAlpha (0.55f) : pal.titleInk);
                const auto bdCol = accent ? pal.accent : (dimmed ? pal.pillBorder.withAlpha (0.45f) : pal.pillBorder);
                drawTagPill (g, rc, txt, tagFont,
                             accent ? pal.selection : pal.pillBg,
                             bdCol, fgCol, overlayMode);
            }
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

        drawSkinDivider (g, work.getX(), work.getY(), work.getWidth(), PinkXP::ui (24), pal, false);
        work.removeFromTop (PinkXP::ui (5));
    }

    const auto footerRc = work.removeFromBottom (PinkXP::ui (21));
    work.removeFromBottom (PinkXP::ui (3));

    const int availTextH = work.getHeight();
    const int maxTitleH  = juce::jmax (PinkXP::ui (18), availTextH * 62 / 100);
    const int maxProdH   = juce::jmax (PinkXP::ui (12), availTextH - maxTitleH);
    const auto titleFont = makeScaledCardFont (16.5f, maxTitleH, juce::Font::bold);
    const auto prodFont  = makeScaledCardFont (11.0f, maxProdH,  juce::Font::plain);

    const int gapTp  = PinkXP::ui (3);
    const int realTH = juce::jmin (maxTitleH, juce::jmax (PinkXP::ui (16), (int) std::ceil (titleFont.getHeight() * 1.06f)));
    const int realPH = juce::jmin (maxProdH,  juce::jmax (PinkXP::ui (13), (int) std::ceil (prodFont.getHeight()  * 1.08f)));
    const int pairH  = juce::jmin (availTextH, realTH + gapTp + realPH);
    auto pairRc      = work.withSizeKeepingCentre (work.getWidth(), pairH);
    titleHitRc_      = pairRc.removeFromTop (juce::jmin (realTH, pairRc.getHeight()));
    if (pairRc.getHeight() > gapTp)
        pairRc.removeFromTop (gapTp);
    producerHitRc_   = pairRc;

    if ((! isInlineEditingActive() || inlineField_ != InlineEditField::title)
        && clipRc.intersects (titleHitRc_.expanded (4)))
        drawCardLabel (g, titleText, titleHitRc_, juce::Justification::centredLeft, titleFont, pal.titleInk, true, true, pal.selection);

    if (! producerHitRc_.isEmpty() && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer)
        && clipRc.intersects (producerHitRc_.expanded (4)))
    {
        auto pRc = producerHitRc_;
        if (prodText.isNotEmpty() && pRc.getWidth() >= PinkXP::ui (40))
        {
            const juce::Rectangle<float> dot ((float) pRc.getX(), (float) (pRc.getCentreY() - 2), 4.0f, 4.0f);
            PinkXP::Craft::drawStatusLed (g, dot, pal.accent, true, ! greenScreenOverlay);
            pRc.removeFromLeft (PinkXP::ui (8));
        }
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        drawCardLabel (g, showProd, pRc, juce::Justification::centredLeft, prodFont,
                               prodText.isNotEmpty() ? pal.prodInk : pal.prodInk.withAlpha (0.48f), true);
    }

    if (clipRc.intersects (footerRc.expanded (4)))
        drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, greenScreenOverlay, false);
}

// ==========================================================
// Style 1: Compact Bar（皮肤正交极简横条 / 下三分之一条）
// ==========================================================
void TrackCardModule::paintCompactBar (juce::Graphics& g,
                                       juce::Rectangle<int> area,
                                       const HostPlayheadSnapshot& ph,
                                       const y2k::media::SystemMediaSnapshot& mediaSnap,
                                       bool transparentOverlay,
                                       bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const auto pal = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const auto& tok = PinkXP::getSkinTokens();
    const float scale = fontScaleFactor();
    auto work = area;

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, pal);
        work = work.reduced (PinkXP::ui (6), PinkXP::ui (4));
    }
    else
    {
        const int insetY = (tok.frameStyle == PinkXP::FrameStyle::modernStudio || tok.frameStyle == PinkXP::FrameStyle::frostedGlass) ? 2 : 0;
        drawSkinAccentSpine (g, { work.getX(), work.getY() + insetY, PinkXP::ui (3), juce::jmax (8, work.getHeight() - insetY * 2) }, pal);
        work = work.withTrimmedLeft (PinkXP::ui (7));
    }

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    const auto clipRc = g.getClipBounds();
    // Keep the title and the mandatory hardware stamp on a single line when
    // there isn't enough height for both rows, including overlay insets.
    const bool oneRow = work.getHeight() < PinkXP::ui (42);
    const auto footerRc = oneRow ? work.removeFromRight (juce::jmin (work.getWidth() / 2, PinkXP::ui (142)))
                                 : work.removeFromBottom (PinkXP::ui (19));
    if (oneRow)
        work.removeFromRight (PinkXP::ui (6));
    else
        work.removeFromBottom (PinkXP::ui (2));

    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (180) && work.getHeight() >= PinkXP::ui (22))
    {
        const int side = juce::jlimit (PinkXP::ui (22), PinkXP::ui (44), work.getHeight());
        const auto artRc = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_      = artRc;
        if (clipRc.intersects (artRc.expanded (4)))
            drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, greenScreenOverlay, fileDragOver_, false);
        work.removeFromLeft (PinkXP::ui (7));
    }

    const float tagScale = juce::jlimit (0.85f, 1.20f, 0.80f + 0.20f * scale);
    const int   pillH    = juce::jlimit (PinkXP::ui (14), juce::jmax (PinkXP::ui (15), work.getHeight() - 2),
                                         PinkXP::ui (juce::roundToInt (15.5f * tagScale)));
    const auto  tagFont  = PinkXP::fitFontToHeight (
        PinkXP::getAxisFont (8.8f * PinkXP::uiScale() * tagScale, juce::Font::bold), (float) juce::jmax (9, pillH - 4));

    enum class CompactTagKind { transport = 0, bpm = 1, key = 2 };
    struct PendingTag { juce::String text; int width = 0; bool accent = false; bool dimmed = false; CompactTagKind kind = CompactTagKind::transport; };
    std::vector<PendingTag> selectedTags;
    selectedTags.reserve (3);
    const int minTitleReserve = PinkXP::ui (80);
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
            const auto rc = tagsZone.removeFromLeft (t.width).withSizeKeepingCentre (t.width, pillH);
            if (t.kind == CompactTagKind::transport)
                transportTagRc_ = rc;
            else if (t.kind == CompactTagKind::bpm)
                bpmHitRc_ = rc;
            else if (t.kind == CompactTagKind::key)
                keyHitRc_ = rc;
            const auto fgCol = t.accent ? PinkXP::readableInkOn (pal.selection) : (t.dimmed ? pal.titleInk.withAlpha (0.55f) : pal.titleInk);
            const auto bdCol = t.accent ? pal.accent : (t.dimmed ? pal.pillBorder.withAlpha (0.45f) : pal.pillBorder);
            drawTagPill (g, rc, t.text, tagFont,
                         t.accent ? pal.selection : pal.pillBg,
                         bdCol, fgCol, overlayMode);
            if (i + 1 < selectedTags.size())
                tagsZone.removeFromLeft (tagGap);
        }
    }

    if (work.getHeight() >= PinkXP::ui (36))
    {
        const int th = juce::jmax (PinkXP::ui (16), work.getHeight() * 58 / 100);
        titleHitRc_    = work.removeFromTop (th);
        producerHitRc_ = work;
        const auto titleFont = makeScaledCardFont (13.0f, titleHitRc_.getHeight(), juce::Font::bold);
        const auto prodFont  = makeScaledCardFont (9.8f,  juce::jmax (11, producerHitRc_.getHeight()), juce::Font::plain);

        if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
            drawCardLabel (g, titleText, titleHitRc_, juce::Justification::centredLeft, titleFont, pal.titleInk, true, true, pal.selection);
        if (! producerHitRc_.isEmpty() && prodText.isNotEmpty()
            && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer))
        {
            drawCardLabel (g, prodText, producerHitRc_, juce::Justification::centredLeft, prodFont, pal.prodInk, true);
        }
    }
    else
    {
        titleHitRc_ = work;
        const auto titleFont = makeScaledCardFont (12.5f, titleHitRc_.getHeight(), juce::Font::bold);
        const juce::String line = prodText.isNotEmpty()
                                      ? (titleText + juce::String ("  //  ") + prodText)
                                      : titleText;
        if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
            drawCardLabel (g, line, titleHitRc_, juce::Justification::centredLeft, titleFont, pal.titleInk, true, true, pal.selection);
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, greenScreenOverlay, true);
}

// ==========================================================
// Style 2: Poster Hero（皮肤正交竖屏海报 / 居中专辑展示卡）
// ==========================================================
void TrackCardModule::paintPosterHero (juce::Graphics& g,
                                       juce::Rectangle<int> area,
                                       const HostPlayheadSnapshot& ph,
                                       const y2k::media::SystemMediaSnapshot& mediaSnap,
                                       bool transparentOverlay,
                                       bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const auto pal = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const float scale = fontScaleFactor();
    auto work = area;

    drawSkinCardContainer (g, work, pal, /*heavyBorderOnPixel=*/false);
    drawSkinCornerDecor (g, work, pal, /*fourCornerCrosshairs=*/true);
    work = work.reduced (PinkXP::ui (10), PinkXP::ui (8));

    if (work.getWidth() < 70 || work.getHeight() < 56)
        return;

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    const bool showTransportUi = isPluginHost_ && showTransportBar_;
    const auto footerRc = work.removeFromBottom (PinkXP::ui (20));
    work.removeFromBottom (PinkXP::ui (4));

    const float tagScale = juce::jlimit (0.85f, 1.22f, 0.78f + 0.22f * scale);
    const int   pillH    = juce::jlimit (PinkXP::ui (15), PinkXP::ui (21),
                                         PinkXP::ui (juce::roundToInt (16.0f * tagScale)));
    const auto  tagFont  = PinkXP::fitFontToHeight (
        PinkXP::getAxisFont (9.0f * PinkXP::uiScale() * tagScale, juce::Font::bold), (float) juce::jmax (10, pillH - 4));

    const bool wantTagRow = (showBpmKey_ || showTransportUi) && work.getHeight() >= PinkXP::ui (72);
    const int  tagRowH    = wantTagRow ? (pillH + PinkXP::ui (4)) : 0;
    const int  minTextH   = juce::jlimit (PinkXP::ui (36), PinkXP::ui (96),
                                          PinkXP::ui (juce::roundToInt (46.0f * juce::jlimit (0.85f, 1.55f, scale))));

    const auto clipRc = g.getClipBounds();
    if (showCoverSlot_)
    {
        const int availForArt = work.getHeight() - minTextH - tagRowH - PinkXP::ui (8);
        if (availForArt >= PinkXP::ui (44))
        {
            const int side = juce::jlimit (PinkXP::ui (44),
                                           juce::jmin (PinkXP::ui (210), juce::jmin (availForArt, work.getWidth() - PinkXP::ui (24))),
                                           juce::jmin (availForArt, work.getWidth() * 68 / 100));
            const auto artRow = work.removeFromTop (side);
            const auto artRc  = artRow.withSizeKeepingCentre (side, side);
            coverHitRc_       = artRc;
            if (clipRc.intersects (artRc.expanded (6)))
                drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, greenScreenOverlay, fileDragOver_, true);
            work.removeFromTop (PinkXP::ui (8));
        }
    }

    juce::Rectangle<int> tagRowRc;
    if (wantTagRow && work.getHeight() >= tagRowH + PinkXP::ui (28))
    {
        tagRowRc = work.removeFromBottom (pillH);
        work.removeFromBottom (PinkXP::ui (4));
    }

    const int sepH       = PinkXP::ui (7);
    const int availTextH = juce::jmax (PinkXP::ui (24), work.getHeight() - sepH);
    const int maxTitleH  = juce::jmax (PinkXP::ui (18), availTextH * 62 / 100);
    const int maxProdH   = juce::jmax (PinkXP::ui (12), availTextH - maxTitleH);
    const auto titleFont = makeScaledCardFont (18.5f, maxTitleH, juce::Font::bold);
    const auto prodFont  = makeScaledCardFont (11.0f, maxProdH,  juce::Font::plain);

    const int realTH = juce::jmin (maxTitleH, juce::jmax (PinkXP::ui (16), (int) std::ceil (titleFont.getHeight() * 1.06f)));
    const int realPH = juce::jmin (maxProdH,  juce::jmax (PinkXP::ui (13), (int) std::ceil (prodFont.getHeight()  * 1.08f)));
    const int pairH  = juce::jmin (work.getHeight(), realTH + sepH + realPH);
    auto pairRc      = work.withSizeKeepingCentre (work.getWidth(), pairH);
    titleHitRc_      = pairRc.removeFromTop (juce::jmin (realTH, pairRc.getHeight()));

    const auto sepRc = pairRc.removeFromTop (juce::jmin (sepH, pairRc.getHeight()));
    const int  barW  = juce::jmin (PinkXP::ui (36), juce::jmax (PinkXP::ui (16), work.getWidth() / 6));
    drawSkinDivider (g, sepRc.getCentreX() - barW / 2, sepRc.getCentreY(), barW, barW, pal, true);

    producerHitRc_ = pairRc;

    if ((! isInlineEditingActive() || inlineField_ != InlineEditField::title)
        && clipRc.intersects (titleHitRc_.expanded (4)))
        drawCardLabel (g, titleText, titleHitRc_, juce::Justification::centred, titleFont, pal.titleInk, true, true, pal.selection);

    if (! producerHitRc_.isEmpty() && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer)
        && clipRc.intersects (producerHitRc_.expanded (4)))
    {
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        drawCardLabel (g, showProd, producerHitRc_, juce::Justification::centred, prodFont,
                               prodText.isNotEmpty() ? pal.prodInk : pal.prodInk.withAlpha (0.48f), true);
    }

    if (! tagRowRc.isEmpty())
    {
        struct TagItem { juce::String txt; int w = 0; bool accent = false; bool dimmed = false; juce::Rectangle<int>* hit = nullptr; };
        std::vector<TagItem> items;
        if (showTransportUi && transportText.isNotEmpty())
            items.push_back ({ transportText, measureTagPillWidth (transportText, tagFont), ph.valid && ph.isPlaying, false, &transportTagRc_ });
        if (showBpmKey_)
        {
            const bool showBpmPh = bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
            const bool showKeyPh = keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
            if (bpmText.isNotEmpty() || showBpmPh)
            {
                const juce::String t = bpmText.isNotEmpty() ? bpmText : juce::String ("-- BPM");
                items.push_back ({ t, measureTagPillWidth (t, tagFont), false, showBpmPh, &bpmHitRc_ });
            }
            if (keyText.isNotEmpty() || showKeyPh)
            {
                const juce::String t = keyText.isNotEmpty() ? keyText : juce::String ("KEY +");
                items.push_back ({ t, measureTagPillWidth (t, tagFont), false, showKeyPh, &keyHitRc_ });
            }
        }

        const int gap = PinkXP::ui (5);
        int totalW = 0;
        for (size_t i = 0; i < items.size(); ++i)
            totalW += items[i].w + (i > 0 ? gap : 0);

        const int ledW = PinkXP::ui (48);
        const bool drawLed = showBpmKey_ && (totalW + (items.empty() ? 0 : gap) + ledW <= tagRowRc.getWidth());
        if (drawLed)
            totalW += (items.empty() ? 0 : gap) + ledW;

        int x = tagRowRc.getCentreX() - juce::jmin (totalW, tagRowRc.getWidth()) / 2;
        for (const auto& it : items)
        {
            if (x + it.w > tagRowRc.getRight()) break;
            const juce::Rectangle<int> rc (x, tagRowRc.getCentreY() - pillH / 2, it.w, pillH);
            if (it.hit != nullptr) *it.hit = rc;
            const auto fgCol = it.accent ? PinkXP::readableInkOn (pal.selection) : (it.dimmed ? pal.titleInk.withAlpha (0.55f) : pal.titleInk);
            const auto bdCol = it.accent ? pal.accent : (it.dimmed ? pal.pillBorder.withAlpha (0.45f) : pal.pillBorder);
            drawTagPill (g, rc, it.txt, tagFont, it.accent ? pal.selection : pal.pillBg, bdCol, fgCol, overlayMode);
            x += it.w + gap;
        }
        if (drawLed && x + ledW <= tagRowRc.getRight())
        {
            const juce::Rectangle<int> ledRc (x, tagRowRc.getY(), ledW, tagRowRc.getHeight());
            peakLedRc_ = ledRc;
            if (clipRc.intersects (ledRc.expanded (2)))
            {
                const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
                drawPeakLedMeter (g, ledRc, peakDb, overlayMode, greenScreenOverlay);
            }
        }
    }

    if (clipRc.intersects (footerRc.expanded (4)))
        drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, greenScreenOverlay, false);
}

// ==========================================================
// Style 3: CD Jewel（皮肤正交千禧实体 CD 盒 + 日式 OBI 规格卡）
// ==========================================================
void TrackCardModule::paintCdJewel (juce::Graphics& g,
                                    juce::Rectangle<int> area,
                                    const HostPlayheadSnapshot& ph,
                                    const y2k::media::SystemMediaSnapshot& mediaSnap,
                                    bool transparentOverlay,
                                    bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const auto pal = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const auto& tok = PinkXP::getSkinTokens();
    const float scale = fontScaleFactor();
    auto work = area;

    const int naturalH = PinkXP::ui (juce::roundToInt (176.0f * juce::jmax (1.0f, scale * 0.92f)));
    if (work.getHeight() > naturalH + PinkXP::ui (24))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    drawSkinCardContainer (g, work, pal, /*heavyBorderOnPixel=*/true);
    work = work.reduced (PinkXP::ui (7), PinkXP::ui (7));

    if (work.getWidth() < 80 || work.getHeight() < 46)
        return;

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    const auto clipRc = g.getClipBounds();
    // 左侧：皮肤正交 CD 托盘棱纹脊 + 1:1 封面盒
    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (210))
    {
        const int spineW  = PinkXP::ui (10);
        const int maxSide = juce::jmin (PinkXP::ui (156), juce::jmin (work.getHeight(), work.getWidth() * 34 / 100));
        const int side    = juce::jlimit (48, juce::jmax (48, maxSide), work.getHeight());
        auto caseZone     = work.removeFromLeft (spineW + side).withSizeKeepingCentre (spineW + side, side);

        // 左侧垂直棱纹托盘脊（圆角皮肤下与封面之间留 2px 呼吸缝，视觉更精致）
        const int spineGap = (! tok.pixelSnapped && tok.cardRadius > 2.0f) ? 2 : 0;
        const auto spineRc = caseZone.removeFromLeft (spineW);
        if (spineGap > 0)
            caseZone.removeFromLeft (spineGap);
        if (! overlayMode && ! tok.isChromaKey)
            PinkXP::Craft::drawPanelWell (g, spineRc, pal.pillBg, PinkXP::WellKind::trough);
        else
        {
            const float spRad = resolvedCardRadius (spineRc, 3.0f);
            g.setColour (pal.pillBg);
            if (spRad > 0.5f) g.fillRoundedRectangle (spineRc.toFloat(), spRad);
            else              g.fillRect (spineRc);
            g.setColour (pal.hairline);
            if (spRad > 0.5f) g.drawRoundedRectangle (spineRc.toFloat().reduced (0.5f), spRad, 1.0f);
            else              g.drawRect (spineRc, 1);
        }
        drawSkinAccentSpine (g, { spineRc.getX() + 1, spineRc.getY() + 2, 2, juce::jmax (4, spineRc.getHeight() - 4) }, pal);

        const auto ribCol = (tok.frameStyle == PinkXP::FrameStyle::neonTube || tok.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                                ? pal.accent.withAlpha (0.48f)
                                : (pal.isDark ? juce::Colours::white.withAlpha (0.24f) : PinkXP::dark.withAlpha (0.40f));
        g.setColour (ribCol);
        for (int y = spineRc.getY() + 3; y < spineRc.getBottom() - 2; y += 3)
        {
            g.fillRect (spineRc.getX() + 4, y, juce::jmax (1, spineRc.getWidth() - 6), 1);
            if (tok.frameStyle == PinkXP::FrameStyle::machinedChrome && y + 1 < spineRc.getBottom() - 2)
            {
                g.setColour (juce::Colours::white.withAlpha (pal.isDark ? 0.14f : 0.45f));
                g.fillRect (spineRc.getX() + 4, y + 1, juce::jmax (1, spineRc.getWidth() - 6), 1);
                g.setColour (ribCol);
            }
        }

        coverHitRc_ = caseZone;
        if (clipRc.intersects (caseZone.expanded (4)))
            drawCoverBox (g, caseZone, displayCover, activeTransport, overlayMode, greenScreenOverlay, fileDragOver_, false);
        work.removeFromLeft (PinkXP::ui (10));
    }

    // 右侧：日式 OBI 规格卡顶部条（皮肤正交材质）
    const int hdrH = PinkXP::ui (18);
    if (work.getHeight() >= PinkXP::ui (72))
    {
        auto hdr = work.removeFromTop (hdrH);
        const auto hdrBg = overlayMode
                               ? pal.surface.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.25f)
                               : (pal.isDark ? PinkXP::face.interpolatedWith (juce::Colours::black, 0.32f) : PinkXP::dark);
        drawSkinHeaderStrip (g, hdr, hdrBg, pal, false);
        drawSkinAccentSpine (g, { hdr.getX(), hdr.getY(), PinkXP::ui (4), hdr.getHeight() }, pal);
        hdr.removeFromLeft (PinkXP::ui (8));

        if (showBpmKey_ && hdr.getWidth() >= PinkXP::ui (130))
        {
            const auto ledRc = hdr.removeFromRight (PinkXP::ui (52)).reduced (0, 2);
            peakLedRc_       = ledRc;
            hdr.removeFromRight (PinkXP::ui (6));
            if (clipRc.intersects (ledRc.expanded (2)))
            {
                const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
                drawPeakLedMeter (g, ledRc, peakDb, true, greenScreenOverlay);
            }
        }

        const juce::String hdrLabel = activeTransport ? "COMPACT DISC // PLAY" : "COMPACT DISC // TRACK 01";
        const auto hdrFont = PinkXP::fitFontToHeight (
            PinkXP::getAxisFont (8.6f * PinkXP::uiScale(), juce::Font::bold), (float) juce::jmax (10, hdr.getHeight() - 3));
        drawCardTextOptically (g, hdrLabel, hdr, juce::Justification::centredLeft, hdrFont, PinkXP::readableInkOn (hdrBg), true);
        work.removeFromTop (PinkXP::ui (4));
    }

    const auto footerRc = work.removeFromBottom (PinkXP::ui (20));
    work.removeFromBottom (PinkXP::ui (4));

    const bool showTransportUi = isPluginHost_ && showTransportBar_;
    const float tagScale = juce::jlimit (0.85f, 1.22f, 0.78f + 0.22f * scale);
    const int specRowH = juce::jlimit (PinkXP::ui (18), PinkXP::ui (24),
                                       PinkXP::ui (juce::roundToInt (18.5f * tagScale)));
    const auto specValFont = PinkXP::fitFontToHeight (
        PinkXP::getAxisFont (9.4f * PinkXP::uiScale() * tagScale, juce::Font::bold), (float) juce::jmax (10, specRowH - 4));
    const auto specKeyFont = PinkXP::fitFontToHeight (
        PinkXP::getAxisFont (7.8f * PinkXP::uiScale(), juce::Font::bold), (float) juce::jmax (9, specRowH - 6));

    juce::Rectangle<int> specRow;
    const bool showBpmPh = showBpmKey_ && bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
    const bool showKeyPh = showBpmKey_ && keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
    const bool hasAnySpec = (showTransportUi && transportText.isNotEmpty())
                         || (showBpmKey_ && (bpmText.isNotEmpty() || keyText.isNotEmpty() || showBpmPh || showKeyPh));
    if (hasAnySpec && work.getHeight() >= specRowH + PinkXP::ui (30))
    {
        specRow = work.removeFromBottom (specRowH);
        work.removeFromBottom (PinkXP::ui (4));
    }

    const int availTextH = work.getHeight();
    const int maxTitleH  = juce::jmax (PinkXP::ui (18), availTextH * 62 / 100);
    const int maxProdH   = juce::jmax (PinkXP::ui (12), availTextH - maxTitleH);
    const auto titleFont = makeScaledCardFont (17.0f, maxTitleH, juce::Font::bold);
    const auto prodFont  = makeScaledCardFont (10.8f, maxProdH,  juce::Font::plain);

    const int gapTp  = PinkXP::ui (3);
    const int realTH = juce::jmin (maxTitleH, juce::jmax (PinkXP::ui (16), (int) std::ceil (titleFont.getHeight() * 1.06f)));
    const int realPH = juce::jmin (maxProdH,  juce::jmax (PinkXP::ui (13), (int) std::ceil (prodFont.getHeight()  * 1.08f)));
    const int pairH  = juce::jmin (availTextH, realTH + gapTp + realPH);
    auto pairRc      = work.withSizeKeepingCentre (work.getWidth(), pairH);
    titleHitRc_      = pairRc.removeFromTop (juce::jmin (realTH, pairRc.getHeight()));
    if (pairRc.getHeight() > gapTp)
        pairRc.removeFromTop (gapTp);
    producerHitRc_   = pairRc;

    if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
        drawCardLabel (g, titleText, titleHitRc_, juce::Justification::centredLeft, titleFont, pal.titleInk, true, true, pal.selection);

    if (! producerHitRc_.isEmpty() && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer))
    {
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        drawCardLabel (g, showProd, producerHitRc_, juce::Justification::centredLeft, prodFont,
                               prodText.isNotEmpty() ? pal.prodInk : pal.prodInk.withAlpha (0.48f), true);
    }

    // 规格表格单元格（背景/边框/圆角全部走 SkinCraft::drawBadgePill 正交工艺）
    if (! specRow.isEmpty())
    {
        struct SpecCell { juce::String key; juce::String val; bool accent = false; bool dimmed = false; juce::Rectangle<int>* hit = nullptr; };
        std::vector<SpecCell> cells;
        if (showTransportUi && transportText.isNotEmpty())
            cells.push_back ({ "POS", transportText, ph.valid && ph.isPlaying, false, &transportTagRc_ });
        if (showBpmKey_ && (bpmText.isNotEmpty() || showBpmPh))
        {
            juce::String bpmNum = bpmText;
            if (bpmNum.endsWithIgnoreCase (" bpm"))
                bpmNum = bpmNum.dropLastCharacters (4).trim();
            else if (bpmNum.endsWithIgnoreCase ("bpm"))
                bpmNum = bpmNum.dropLastCharacters (3).trim();
            cells.push_back ({ "BPM", bpmNum.isNotEmpty() ? bpmNum : "--", false, showBpmPh, &bpmHitRc_ });
        }
        if (showBpmKey_ && (keyText.isNotEmpty() || showKeyPh))
            cells.push_back ({ "KEY", keyText.isNotEmpty() ? keyText : "+", false, showKeyPh, &keyHitRc_ });

        if (! cells.empty())
        {
            const int n = (int) cells.size();
            const int gap = PinkXP::ui (4);
            const int cellW = juce::jmax (PinkXP::ui (44), (specRow.getWidth() - gap * (n - 1)) / n);
            auto rowWork = specRow;
            for (int i = 0; i < n; ++i)
            {
                const int w = (i + 1 == n) ? rowWork.getWidth() : juce::jmin (cellW, rowWork.getWidth());
                if (w < PinkXP::ui (36)) break;
                auto rc = rowWork.removeFromLeft (w);
                if (cells[(size_t) i].hit != nullptr)
                    *cells[(size_t) i].hit = rc;

                const bool acc = cells[(size_t) i].accent;
                const bool dim = cells[(size_t) i].dimmed;
                const auto bgCol = acc ? pal.selection : pal.pillBg;
                const auto bdCol = acc ? pal.accent : (dim ? pal.pillBorder.withAlpha (0.45f) : pal.pillBorder);
                drawTagPill (g, rc, {}, specValFont, bgCol, bdCol, pal.titleInk, overlayMode);

                // 左侧小色块键标
                const int keyW = juce::jmin (PinkXP::ui (26), rc.getWidth() / 3);
                const auto kRc = rc.removeFromLeft (keyW);
                const auto kIn = kRc.reduced (2);
                const float kRad = resolvedBadgeRadius (kIn);
                const auto kFill = acc ? PinkXP::dark.withAlpha (0.85f) : pal.accent.withAlpha (0.20f);
                g.setColour (kFill);
                if (kRad > 0.5f) g.fillRoundedRectangle (kIn.toFloat(), juce::jmax (1.0f, kRad - 1.0f));
                else             g.fillRect (kIn);

                const auto kInk = acc ? juce::Colours::white : pal.titleInk.withAlpha (0.76f);
                drawCardTextOptically (g, cells[(size_t) i].key, kRc, juce::Justification::centred, specKeyFont, kInk, false);

                const auto vInk = acc ? PinkXP::readableInkOn (pal.selection)
                                      : (dim ? pal.titleInk.withAlpha (0.50f) : pal.titleInk);
                drawCardTextOptically (g, cells[(size_t) i].val, rc.reduced (PinkXP::ui (4), 0),
                                       juce::Justification::centredLeft, specValFont, vInk, true);

                if (i + 1 < n && rowWork.getWidth() > gap)
                    rowWork.removeFromLeft (gap);
            }
        }
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, greenScreenOverlay, false);
}

// ==========================================================
// Style 4: Cassette Tape（皮肤正交复古磁带 J-Card / MiniDisc 标签）
// ==========================================================
void TrackCardModule::paintCassetteTape (juce::Graphics& g,
                                         juce::Rectangle<int> area,
                                         const HostPlayheadSnapshot& ph,
                                         const y2k::media::SystemMediaSnapshot& mediaSnap,
                                         bool transparentOverlay,
                                         bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const auto pal = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const auto& tok = PinkXP::getSkinTokens();
    const float scale = fontScaleFactor();
    auto work = area;

    const int naturalH = PinkXP::ui (juce::roundToInt (176.0f * juce::jmax (1.0f, scale * 0.92f)));
    if (work.getHeight() > naturalH + PinkXP::ui (24))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    drawSkinCardContainer (g, work, pal, /*heavyBorderOnPixel=*/true);
    const int outerInset = (tok.frameStyle == PinkXP::FrameStyle::modernStudio || tok.frameStyle == PinkXP::FrameStyle::frostedGlass) ? 4 : 2;
    work = work.reduced (outerInset);

    if (work.getWidth() < 80 || work.getHeight() < 52)
        return;

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    const auto clipRc = g.getClipBounds();
    // 顶部满幅磁带标签带（皮肤正交材质 + 皮肤正交螺丝孔）
    const int bannerH = PinkXP::ui (20);
    {
        auto banner = work.removeFromTop (bannerH);
        drawSkinHeaderStrip (g, banner, pal.selection, pal, /*accentStyle=*/true);

        const auto bannerInk = PinkXP::readableInkOn (pal.selection);
        const int sx = banner.getX() + PinkXP::ui (5);
        const int sy = banner.getCentreY() - 2;
        g.setColour (bannerInk.withAlpha (0.78f));
        if (tok.statusDotCircular)
            g.fillEllipse ((float) sx, (float) sy, 4.0f, 4.0f);
        else
            g.fillRect (sx, sy, 4, 4);
        banner.removeFromLeft (PinkXP::ui (13));

        if (showBpmKey_ && banner.getWidth() >= PinkXP::ui (130))
        {
            const auto ledRc = banner.removeFromRight (PinkXP::ui (54)).reduced (0, 3);
            peakLedRc_       = ledRc;
            banner.removeFromRight (PinkXP::ui (6));
            if (clipRc.intersects (ledRc.expanded (2)))
            {
                const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
                drawPeakLedMeter (g, ledRc, peakDb, true, greenScreenOverlay);
            }
        }

        const juce::String tapeLabel = activeTransport ? "SIDE A // REC" : "SIDE A // C-60 TYPE II";
        const auto tapeFont = PinkXP::fitFontToHeight (
            PinkXP::getAxisFont (8.8f * PinkXP::uiScale(), juce::Font::bold), (float) juce::jmax (10, banner.getHeight() - 4));
        drawCardTextOptically (g, tapeLabel, banner.withTrimmedRight (PinkXP::ui (4)),
                               juce::Justification::centredLeft, tapeFont, bannerInk, true);
    }

    work = work.reduced (PinkXP::ui (7), PinkXP::ui (6));
    if (work.getWidth() < 70 || work.getHeight() < 36)
        return;

    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (200))
    {
        const int maxSide = juce::jmin (PinkXP::ui (138), juce::jmin (work.getHeight(), work.getWidth() * 32 / 100));
        const int side    = juce::jlimit (46, juce::jmax (46, maxSide), work.getHeight());
        const auto artRc  = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_       = artRc;
        if (clipRc.intersects (artRc.expanded (4)))
            drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, greenScreenOverlay, fileDragOver_, false);
        work.removeFromLeft (PinkXP::ui (10));
    }

    const auto footerRc = work.removeFromBottom (PinkXP::ui (20));
    work.removeFromBottom (PinkXP::ui (4));

    const bool showTransportUi = isPluginHost_ && showTransportBar_;
    const float tagScale = juce::jlimit (0.85f, 1.22f, 0.78f + 0.22f * scale);
    const int   pillH    = juce::jlimit (PinkXP::ui (15), PinkXP::ui (21),
                                         PinkXP::ui (juce::roundToInt (16.0f * tagScale)));
    const auto  tagFont  = PinkXP::fitFontToHeight (
        PinkXP::getAxisFont (9.0f * PinkXP::uiScale() * tagScale, juce::Font::bold), (float) juce::jmax (10, pillH - 4));

    juce::Rectangle<int> tagRow;
    const bool showBpmPh = showBpmKey_ && bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
    const bool showKeyPh = showBpmKey_ && keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
    if ((showTransportUi || (showBpmKey_ && (bpmText.isNotEmpty() || keyText.isNotEmpty() || showBpmPh || showKeyPh)))
        && work.getHeight() >= pillH + PinkXP::ui (30))
    {
        tagRow = work.removeFromBottom (pillH);
        work.removeFromBottom (PinkXP::ui (4));
    }

    const int titleH = juce::jmax (PinkXP::ui (18), work.getHeight() * 60 / 100);
    titleHitRc_    = work.removeFromTop (titleH);
    producerHitRc_ = work;

    const auto titleFont = makeScaledCardFont (16.5f, titleHitRc_.getHeight(), juce::Font::bold);
    const auto prodFont  = makeScaledCardFont (10.8f, juce::jmax (12, producerHitRc_.getHeight()), juce::Font::plain);

    if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
        drawCardLabel (g, titleText, titleHitRc_, juce::Justification::centredLeft, titleFont, pal.titleInk, true, true, pal.selection);

    // 磁带 J-Card 标尺实线（随皮肤正交）
    drawSkinDivider (g, titleHitRc_.getX(), titleHitRc_.getBottom() - 1, titleHitRc_.getWidth(), 0, pal, false);

    if (! producerHitRc_.isEmpty() && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer))
    {
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        drawCardLabel (g, showProd, producerHitRc_, juce::Justification::centredLeft, prodFont,
                               prodText.isNotEmpty() ? pal.prodInk : pal.prodInk.withAlpha (0.48f), true);

        // 第二条格线：复用 SkinCraft::drawGridLine（PixelXP 点阵 / Chrome&Modern&Glass 细实线 / Neon 虚线 / CRT 磷光准星线）
        if (! overlayMode && ! tok.isChromaKey)
        {
            PinkXP::Craft::drawGridLine (g,
                                         (float) producerHitRc_.getX(), (float) (producerHitRc_.getBottom() - 1),
                                         (float) producerHitRc_.getRight(), (float) (producerHitRc_.getBottom() - 1),
                                         true, pal.titleInk);
        }
        else
        {
            g.setColour (pal.hairline.withAlpha (0.65f));
            for (int x = producerHitRc_.getX(); x < producerHitRc_.getRight(); x += 6)
                g.fillRect (x, producerHitRc_.getBottom() - 1, juce::jmin (3, producerHitRc_.getRight() - x), 1);
        }
    }

    if (! tagRow.isEmpty())
    {
        auto addTapeTag = [&] (const juce::String& txt, bool accent, bool dimmed, juce::Rectangle<int>* outHit)
        {
            if (txt.isEmpty()) return;
            const int w = measureTagPillWidth (txt, tagFont);
            if (tagRow.getWidth() < w) return;
            const auto rc = tagRow.removeFromLeft (w).withSizeKeepingCentre (w, pillH);
            if (outHit != nullptr) *outHit = rc;
            const auto fgCol = accent ? PinkXP::readableInkOn (pal.selection) : (dimmed ? pal.titleInk.withAlpha (0.55f) : pal.titleInk);
            const auto bdCol = accent ? pal.accent : (dimmed ? pal.pillBorder.withAlpha (0.45f) : pal.pillBorder);
            drawTagPill (g, rc, txt, tagFont, accent ? pal.selection : pal.pillBg, bdCol, fgCol, overlayMode);
            tagRow.removeFromLeft (PinkXP::ui (4));
        };

        if (showTransportUi)
            addTapeTag (transportText, ph.valid && ph.isPlaying, false, &transportTagRc_);
        if (showBpmKey_)
        {
            if (bpmText.isNotEmpty() || showBpmPh)
                addTapeTag (bpmText.isNotEmpty() ? bpmText : juce::String ("-- BPM"), false, showBpmPh, &bpmHitRc_);
            if (keyText.isNotEmpty() || showKeyPh)
                addTapeTag (keyText.isNotEmpty() ? keyText : juce::String ("KEY +"), false, showKeyPh, &keyHitRc_);
        }
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, greenScreenOverlay, false);
}

// ==========================================================
// Style 5: Editorial Minimal（皮肤正交极简杂志 / 无框大字排版）
// ==========================================================
void TrackCardModule::paintEditorialMinimal (juce::Graphics& g,
                                             juce::Rectangle<int> area,
                                             const HostPlayheadSnapshot& ph,
                                             const y2k::media::SystemMediaSnapshot& mediaSnap,
                                             bool transparentOverlay,
                                             bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const auto pal = resolveCardPalette (*this, overlayMode, greenScreenOverlay);
    const float scale = fontScaleFactor();
    auto work = area;

    const int naturalH = PinkXP::ui (juce::roundToInt (176.0f * juce::jmax (1.0f, scale * 0.95f)));
    if (work.getHeight() > naturalH + PinkXP::ui (24))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, pal);
        work = work.reduced (PinkXP::ui (9), PinkXP::ui (8));
    }
    else
    {
        work = work.reduced (PinkXP::ui (4), PinkXP::ui (4));
    }

    if (work.getWidth() < 70 || work.getHeight() < 44)
        return;

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    const auto clipRc = g.getClipBounds();
    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (196))
    {
        const int maxSide = juce::jmin (PinkXP::ui (154), juce::jmin (work.getHeight(), work.getWidth() * 34 / 100));
        const int side    = juce::jlimit (46, juce::jmax (46, maxSide), work.getHeight());
        const auto artRc  = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_       = artRc;
        if (clipRc.intersects (artRc.expanded (4)))
            drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, greenScreenOverlay, fileDragOver_, false);
        work.removeFromLeft (PinkXP::ui (13));
    }

    const auto footerRc = work.removeFromBottom (PinkXP::ui (20));
    work.removeFromBottom (PinkXP::ui (3));

    const bool showTransportUi = isPluginHost_ && showTransportBar_;
    const float metaScale = juce::jlimit (0.85f, 1.30f, 0.76f + 0.24f * scale);
    const int   metaRowH  = juce::jlimit (PinkXP::ui (15), PinkXP::ui (22),
                                          PinkXP::ui (juce::roundToInt (16.5f * metaScale)));
    const auto  metaFont  = PinkXP::fitFontToHeight (
        PinkXP::getAxisFont (9.8f * PinkXP::uiScale() * metaScale, juce::Font::bold), (float) juce::jmax (10, metaRowH - 2));

    const bool showBpmPh = showBpmKey_ && bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
    const bool showKeyPh = showBpmKey_ && keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
    const bool wantMetaRow = (showBpmKey_ || showTransportUi) && work.getHeight() >= metaRowH + PinkXP::ui (34);
    juce::Rectangle<int> metaRow;
    if (wantMetaRow)
    {
        metaRow = work.removeFromBottom (metaRowH);
        work.removeFromBottom (PinkXP::ui (5));
    }

    juce::Rectangle<int> accentLineRc;
    if (work.getHeight() >= PinkXP::ui (36))
    {
        accentLineRc = work.removeFromBottom (PinkXP::ui (6));
        work.removeFromBottom (PinkXP::ui (2));
    }

    const int availTextH = work.getHeight();
    const int maxTitleH  = juce::jmax (PinkXP::ui (20), availTextH * 64 / 100);
    const int maxProdH   = juce::jmax (PinkXP::ui (12), availTextH - maxTitleH);
    const auto titleFont = makeScaledCardFont (19.5f, maxTitleH, juce::Font::bold);
    const auto prodFont  = makeScaledCardFont (11.5f, maxProdH,  juce::Font::plain);

    const int gapTp  = PinkXP::ui (4);
    const int realTH = juce::jmin (maxTitleH, juce::jmax (PinkXP::ui (18), (int) std::ceil (titleFont.getHeight() * 1.06f)));
    const int realPH = juce::jmin (maxProdH,  juce::jmax (PinkXP::ui (13), (int) std::ceil (prodFont.getHeight()  * 1.08f)));
    const int pairH  = juce::jmin (availTextH, realTH + gapTp + realPH);
    auto pairRc      = work.withSizeKeepingCentre (work.getWidth(), pairH);
    titleHitRc_      = pairRc.removeFromTop (juce::jmin (realTH, pairRc.getHeight()));
    if (pairRc.getHeight() > gapTp)
        pairRc.removeFromTop (gapTp);
    producerHitRc_   = pairRc;

    if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
        drawCardLabel (g, titleText, titleHitRc_, juce::Justification::centredLeft, titleFont, pal.titleInk, true, true, pal.selection);

    if (! producerHitRc_.isEmpty() && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer))
    {
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        drawCardLabel (g, showProd, producerHitRc_, juce::Justification::centredLeft, prodFont,
                               prodText.isNotEmpty() ? pal.prodInk : pal.prodInk.withAlpha (0.45f), true);
    }

    if (! accentLineRc.isEmpty())
    {
        drawSkinDivider (g, accentLineRc.getX(), accentLineRc.getCentreY(), accentLineRc.getWidth(),
                         PinkXP::ui (46), pal, /*thickerAccent=*/true);
    }

    if (! metaRow.isEmpty())
    {
        auto mWork = metaRow;
        if (showBpmKey_ && mWork.getWidth() >= PinkXP::ui (130))
        {
            const auto ledRc = mWork.removeFromRight (PinkXP::ui (48));
            peakLedRc_       = ledRc;
            mWork.removeFromRight (PinkXP::ui (6));
            if (clipRc.intersects (ledRc.expanded (2)))
            {
                const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
                drawPeakLedMeter (g, ledRc, peakDb, overlayMode, greenScreenOverlay);
            }
        }

        const auto metaFg = pal.titleInk.withAlpha (0.88f);
        const auto sepFg  = pal.accent.withAlpha (0.82f);
        bool drewAny = false;

        auto addInlineToken = [&] (const juce::String& txt, bool accent, bool dimmed, juce::Rectangle<int>* outHit)
        {
            if (txt.isEmpty()) return;
            const int sepW = drewAny ? PinkXP::ui (14) : 0;
            const int tw   = (int) std::ceil (cachedGlyphStringWidth (metaFont, txt)) + PinkXP::ui (4);
            if (mWork.getWidth() < sepW + tw) return;
            if (drewAny)
            {
                const auto sRc = mWork.removeFromLeft (sepW);
                drawCardTextOptically (g, "/", sRc, juce::Justification::centred, metaFont, sepFg, false);
            }
            const auto tRc = mWork.removeFromLeft (tw);
            if (outHit != nullptr) *outHit = tRc;
            drawCardTextOptically (g, txt, tRc, juce::Justification::centredLeft, metaFont,
                                   accent ? pal.accent : (dimmed ? metaFg.withAlpha (0.45f) : metaFg), true);
            drewAny = true;
        };

        if (showTransportUi)
            addInlineToken (transportText, ph.valid && ph.isPlaying, false, &transportTagRc_);
        if (showBpmKey_)
        {
            if (bpmText.isNotEmpty() || showBpmPh)
                addInlineToken (bpmText.isNotEmpty() ? bpmText : juce::String ("-- BPM"), false, showBpmPh, &bpmHitRc_);
            if (keyText.isNotEmpty() || showKeyPh)
                addInlineToken (keyText.isNotEmpty() ? keyText : juce::String ("KEY +"), false, showKeyPh, &keyHitRc_);
        }
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, greenScreenOverlay, false);
}
