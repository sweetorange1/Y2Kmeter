#include "source/ui/modules/TrackCardModule.h"

#include "source/audio/SupportedAudioFormats.h"
#include "source/i18n/Localisation.h"
#include "source/steam/Y2KAchievements.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/SkinCraft.h"

#if JUCE_WINDOWS
 #include "source/ui/WinWicImageLoader.h"
#endif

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

        // 1) Try JUCE built-in ImageFileFormat first, then Windows WIC (IWICImagingFactory) fallback for .webp / .bmp
        if (auto raw = juce::ImageFileFormat::loadFrom (data, sizeBytes); raw.isValid())
            return makeSquareSoftwareCover (raw, resolveMasterCoverSide (raw));

       #if JUCE_WINDOWS
        if (auto wicImg = y2k::winwic::decodeMemoryToSoftwareArgb (data, sizeBytes, maxSide); wicImg.isValid())
            return makeSquareSoftwareCover (wicImg, resolveMasterCoverSide (wicImg));
       #endif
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
    const auto clamped = static_cast<Style> (juce::jlimit (0, kStyleCount - 1, (int) s));
    if (style_ == clamped) return;
    style_ = clamped;
    saveStickyBackupIfPrimary();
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

// ==========================================================
// 双击内联编辑（严控焦点释放，绝不劫持 DAW 空格走带）
// ==========================================================
void TrackCardModule::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (isMeterOnlyMode())
        return;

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
    inlineEditor_->setFont (PinkXP::getNoteFont (edPt,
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

float TrackCardModule::fontScaleFactor() const noexcept
{
    return juce::jlimit (kMinFontScalePct, kMaxFontScalePct, fontScalePct_) * 0.01f;
}

juce::Font TrackCardModule::makeScaledNoteFont (float basePt, int maxHeightPx, int styleFlags) const
{
    float targetPt = juce::jlimit (7.5f, 44.0f, basePt * fontScaleFactor());
    auto font = PinkXP::getNoteFont (targetPt, styleFlags);
    if (maxHeightPx > 0)
    {
        const float maxH = juce::jmax (9.0f, (float) maxHeightPx * 1.04f);
        const float curH = font.getHeight();
        if (curH > maxH && curH > 1.0f)
        {
            targetPt = juce::jmax (7.5f, targetPt * (maxH / curH));
            font = PinkXP::getNoteFont (targetPt, styleFlags);
        }
    }
    return font;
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
        PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
    }

    const int pad = juce::jmax (4, PinkXP::ui (6));
    const auto inner = contentBounds.reduced (pad);
    if (inner.getWidth() < 80 || inner.getHeight() < 34)
        return;

    if (style_ == Style::compactBar || inner.getHeight() < PinkXP::ui (68))
    {
        paintCompactBar (g, inner, ph, latestMediaSnap_, isTransparent, isGreenScreen);
        return;
    }

    switch (style_)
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

            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (*imgToDraw,
                         inner.getX(), inner.getY(), inner.getWidth(), inner.getHeight(),
                         0, 0, imgToDraw->getWidth(), imgToDraw->getHeight());
        }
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
    const float gentleScale = juce::jlimit (0.90f, 1.12f, 0.85f + 0.15f * fontScaleFactor());
    float badgePt   = (compact ? 9.5f : 10.0f) * gentleScale;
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

// ==========================================================
// Style 0: Studio Plate（升级版硬件工作室铭牌）
// ==========================================================
void TrackCardModule::paintStudioPlate (juce::Graphics& g,
                                        juce::Rectangle<int> area,
                                        const HostPlayheadSnapshot& ph,
                                        const y2k::media::SystemMediaSnapshot& mediaSnap,
                                        bool transparentOverlay,
                                        bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const float scale = fontScaleFactor();
    auto work = area;

    // 随字号缩放放宽高度上限，保证大字号下充分舒展
    const int naturalH = PinkXP::ui (juce::roundToInt (168.0f * juce::jmax (1.0f, scale * 0.92f)));
    if (work.getHeight() > naturalH + PinkXP::ui (24))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, greenScreenOverlay);
        work = work.reduced (PinkXP::ui (8), PinkXP::ui (7));
    }
    else
    {
        // 硬边工作室铭牌外框 + 左侧 3px 主题强调脊线 + 角落微像素铆钉
        g.setColour (PinkXP::ink.withAlpha (0.18f));
        g.drawRect (work, 1);
        g.setColour (PinkXP::sel);
        g.fillRect (work.getX(), work.getY(), PinkXP::ui (3), work.getHeight());
        g.setColour (PinkXP::sel.withAlpha (0.75f));
        g.fillRect (work.getRight() - 4, work.getY() + 2, 2, 2);
        g.fillRect (work.getRight() - 4, work.getBottom() - 4, 2, 2);
        work = work.withTrimmedLeft (PinkXP::ui (8)).reduced (PinkXP::ui (6), PinkXP::ui (6));
    }

    if (work.getWidth() < 70 || work.getHeight() < 40)
        return;

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    // 左侧 1:1 封面 / Logo 槽（硬像素偏移阴影）
    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (200))
    {
        const int maxSide = juce::jmin (PinkXP::ui (150), juce::jmin (work.getHeight() - 2, work.getWidth() * 34 / 100));
        const int side    = juce::jlimit (48, juce::jmax (48, maxSide), work.getHeight() - 2);
        const auto artRc  = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_       = artRc;
        g.setColour (overlayMode ? juce::Colour (0xcc000000) : PinkXP::dark.withAlpha (0.35f));
        g.fillRect (artRc.translated (2, 2));
        drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (11));
    }

    const float tagScale = juce::jlimit (0.85f, 1.25f, 0.78f + 0.22f * scale);
    const auto  tagFont  = PinkXP::getNoteFont (9.0f * tagScale, juce::Font::bold);
    const int   pillH    = juce::jlimit (PinkXP::ui (15), PinkXP::ui (22), juce::roundToInt (tagFont.getHeight() + 4.0f));

    const bool showTransportUi = isPluginHost_ && showTransportBar_;

    // 顶部遥测标签行：[VST3: BAR 017.2] | BPM | KEY | Peak LED + 1px 硬分隔线
    if ((showBpmKey_ || showTransportUi) && work.getHeight() >= PinkXP::ui (68))
    {
        auto topRow = work.removeFromTop (pillH + PinkXP::ui (2));
        work.removeFromTop (PinkXP::ui (3));

        const auto pillBg  = overlayMode ? juce::Colour (0xff221020) : PinkXP::face;
        const auto pillBdr = overlayMode ? PinkXP::pink400           : PinkXP::dark;
        const auto pillFg  = overlayMode ? juce::Colours::white      : PinkXP::ink;

        if (showBpmKey_ && topRow.getWidth() >= PinkXP::ui (140))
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
            const auto rc = topRow.removeFromLeft (w).withSizeKeepingCentre (w, pillH);
            if (outHitRc != nullptr)
                *outHitRc = rc;
            const auto fgCol = accent ? PinkXP::readableInkOn (PinkXP::sel) : (dimmed ? pillFg.withAlpha (0.55f) : pillFg);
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

        // 精细硬件分隔线（左端 18px 亮色强调 + 右侧 1px 淡线）
        const int sepY = work.getY();
        g.setColour (overlayMode ? PinkXP::sel.withAlpha (0.50f) : PinkXP::ink.withAlpha (0.14f));
        g.fillRect (work.getX(), sepY, work.getWidth(), 1);
        g.setColour (PinkXP::sel);
        g.fillRect (work.getX(), sepY, juce::jmin (PinkXP::ui (22), work.getWidth()), 1);
        work.removeFromTop (PinkXP::ui (4));
    }

    // 底部行：进度条（仅 VST3）+ Y2K METER // FREE 硬件丝印
    const auto footerRc = work.removeFromBottom (PinkXP::ui (21));
    work.removeFromBottom (PinkXP::ui (3));

    // 中部：歌曲名 / 工程名 + 制作人署名（紧凑锁组居中，杜绝过大行距，并按 fontScalePct_ 自由缩放）
    const int availTextH = work.getHeight();
    const int maxTitleH  = juce::jmax (PinkXP::ui (18), availTextH * 62 / 100);
    const int maxProdH   = juce::jmax (PinkXP::ui (12), availTextH - maxTitleH);
    const auto titleFont = makeScaledNoteFont (16.5f, maxTitleH, juce::Font::bold);
    const auto prodFont  = makeScaledNoteFont (11.0f, maxProdH,  juce::Font::plain);

    const int gapTp  = PinkXP::ui (3);
    const int realTH = juce::jmin (maxTitleH, juce::jmax (PinkXP::ui (16), (int) std::ceil (titleFont.getHeight() * 1.06f)));
    const int realPH = juce::jmin (maxProdH,  juce::jmax (PinkXP::ui (13), (int) std::ceil (prodFont.getHeight()  * 1.08f)));
    const int pairH  = juce::jmin (availTextH, realTH + gapTp + realPH);
    auto pairRc      = work.withSizeKeepingCentre (work.getWidth(), pairH);
    titleHitRc_      = pairRc.removeFromTop (juce::jmin (realTH, pairRc.getHeight()));
    if (pairRc.getHeight() > gapTp)
        pairRc.removeFromTop (gapTp);
    producerHitRc_   = pairRc;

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
        auto pRc = producerHitRc_;
        if (prodText.isNotEmpty() && pRc.getWidth() >= PinkXP::ui (40))
        {
            g.setColour (PinkXP::sel);
            g.fillRect (pRc.getX(), pRc.getCentreY() - 2, 4, 4);
            pRc.removeFromLeft (PinkXP::ui (8));
        }
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        g.setFont (prodFont);
        g.setColour (prodText.isNotEmpty() ? prodCol : prodCol.withAlpha (0.48f));
        g.drawText (showProd, pRc, juce::Justification::centredLeft, true);
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, false);
}

// ==========================================================
// Style 1: Compact Bar（极简横条 / 下三分之一条）
// ==========================================================
void TrackCardModule::paintCompactBar (juce::Graphics& g,
                                       juce::Rectangle<int> area,
                                       const HostPlayheadSnapshot& ph,
                                       const y2k::media::SystemMediaSnapshot& mediaSnap,
                                       bool transparentOverlay,
                                       bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const float scale = fontScaleFactor();
    auto work = area;

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, greenScreenOverlay);
        work = work.reduced (PinkXP::ui (6), PinkXP::ui (4));
    }
    else
    {
        g.setColour (PinkXP::sel);
        g.fillRect (work.getX(), work.getY(), PinkXP::ui (3), work.getHeight());
        work = work.withTrimmedLeft (PinkXP::ui (7));
    }

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    const auto footerRc = work.removeFromBottom (PinkXP::ui (19));
    work.removeFromBottom (PinkXP::ui (2));

    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (180))
    {
        const int side = juce::jlimit (PinkXP::ui (22), PinkXP::ui (44), work.getHeight());
        const auto artRc = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_      = artRc;
        drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (7));
    }

    const float tagScale = juce::jlimit (0.85f, 1.20f, 0.80f + 0.20f * scale);
    const auto  tagFont  = PinkXP::getNoteFont (8.5f * tagScale, juce::Font::bold);
    const int   pillH    = juce::jlimit (PinkXP::ui (14), juce::jmax (PinkXP::ui (15), work.getHeight() - 2),
                                         juce::roundToInt (tagFont.getHeight() + 4.0f));
    const auto pillBg    = overlayMode ? juce::Colour (0xff221020) : PinkXP::face;
    const auto pillBdr   = overlayMode ? PinkXP::pink400           : PinkXP::dark;
    const auto pillFg    = overlayMode ? juce::Colours::white      : PinkXP::ink;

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
            const auto fgCol = t.accent ? PinkXP::readableInkOn (PinkXP::sel) : (t.dimmed ? pillFg.withAlpha (0.55f) : pillFg);
            const auto bdCol = t.accent ? PinkXP::dark   : (t.dimmed ? pillBdr.withAlpha (0.50f) : pillBdr);
            drawTagPill (g, rc, t.text, tagFont,
                         t.accent ? PinkXP::sel : pillBg,
                         bdCol, fgCol);
            if (i + 1 < selectedTags.size())
                tagsZone.removeFromLeft (tagGap);
        }
    }

    const auto titleCol = overlayMode ? juce::Colours::white      : PinkXP::ink;
    const auto prodCol  = overlayMode ? juce::Colour (0xffe0d0e0) : PinkXP::ink.withAlpha (0.72f);

    if (work.getHeight() >= PinkXP::ui (36))
    {
        const int th = juce::jmax (PinkXP::ui (16), work.getHeight() * 58 / 100);
        titleHitRc_    = work.removeFromTop (th);
        producerHitRc_ = work;
        const auto titleFont = makeScaledNoteFont (13.0f, titleHitRc_.getHeight(), juce::Font::bold);
        const auto prodFont  = makeScaledNoteFont (9.8f,  juce::jmax (11, producerHitRc_.getHeight()), juce::Font::plain);

        if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
        {
            g.setFont (titleFont);
            g.setColour (titleCol);
            g.drawText (titleText, titleHitRc_, juce::Justification::centredLeft, true);
        }
        if (! producerHitRc_.isEmpty() && prodText.isNotEmpty()
            && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer))
        {
            g.setFont (prodFont);
            g.setColour (prodCol);
            g.drawText (prodText, producerHitRc_, juce::Justification::centredLeft, true);
        }
    }
    else
    {
        titleHitRc_ = work;
        const auto titleFont = makeScaledNoteFont (12.5f, titleHitRc_.getHeight(), juce::Font::bold);
        const juce::String line = prodText.isNotEmpty()
                                      ? (titleText + juce::String ("  //  ") + prodText)
                                      : titleText;
        if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
        {
            g.setFont (titleFont);
            g.setColour (titleCol);
            g.drawText (line, titleHitRc_, juce::Justification::centredLeft, true);
        }
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, true);
}

// ==========================================================
// Style 2: Poster Hero（竖屏海报 / 居中专辑展示卡）
// ==========================================================
void TrackCardModule::paintPosterHero (juce::Graphics& g,
                                       juce::Rectangle<int> area,
                                       const HostPlayheadSnapshot& ph,
                                       const y2k::media::SystemMediaSnapshot& mediaSnap,
                                       bool transparentOverlay,
                                       bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const float scale = fontScaleFactor();
    auto work = area;

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, greenScreenOverlay);
        work = work.reduced (PinkXP::ui (8), PinkXP::ui (7));
    }
    else
    {
        // 海报极细内框 + 四角十字对位准星（硬边零圆角）
        g.setColour (PinkXP::ink.withAlpha (0.20f));
        g.drawRect (work, 1);
        const auto tickCol = PinkXP::sel.withAlpha (0.85f);
        auto drawTick = [&] (int x, int y)
        {
            g.setColour (tickCol);
            g.fillRect (x - 3, y, 7, 1);
            g.fillRect (x, y - 3, 1, 7);
        };
        drawTick (work.getX() + 6,     work.getY() + 6);
        drawTick (work.getRight() - 7, work.getY() + 6);
        drawTick (work.getX() + 6,     work.getBottom() - 7);
        drawTick (work.getRight() - 7, work.getBottom() - 7);
        work = work.reduced (PinkXP::ui (10), PinkXP::ui (8));
    }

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
    const auto  tagFont  = PinkXP::getNoteFont (8.8f * tagScale, juce::Font::bold);
    const int   pillH    = juce::jlimit (PinkXP::ui (15), PinkXP::ui (21), juce::roundToInt (tagFont.getHeight() + 4.0f));

    // 计算文本区与标签区所需最小高度，避免小高卡下封面挤压歌名
    const bool wantTagRow = (showBpmKey_ || showTransportUi) && work.getHeight() >= PinkXP::ui (72);
    const int  tagRowH    = wantTagRow ? (pillH + PinkXP::ui (4)) : 0;
    const int  minTextH   = juce::jlimit (PinkXP::ui (36), PinkXP::ui (96),
                                          PinkXP::ui (juce::roundToInt (46.0f * juce::jlimit (0.85f, 1.55f, scale))));

    // 居中大封面（带硬像素阴影）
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
            g.setColour (overlayMode ? juce::Colour (0xd0000000) : PinkXP::dark.withAlpha (0.48f));
            g.fillRect (artRc.translated (3, 3));
            drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, fileDragOver_);
            work.removeFromTop (PinkXP::ui (8));
        }
    }

    // 底部居中遥测胶囊行（先预留，确保不和正文重叠）
    juce::Rectangle<int> tagRowRc;
    if (wantTagRow && work.getHeight() >= tagRowH + PinkXP::ui (28))
    {
        tagRowRc = work.removeFromBottom (pillH);
        work.removeFromBottom (PinkXP::ui (4));
    }

    // 居中标题 + 主题短杠 + 居中制作人（紧凑锁组居中）
    const int sepH       = PinkXP::ui (7);
    const int availTextH = juce::jmax (PinkXP::ui (24), work.getHeight() - sepH);
    const int maxTitleH  = juce::jmax (PinkXP::ui (18), availTextH * 62 / 100);
    const int maxProdH   = juce::jmax (PinkXP::ui (12), availTextH - maxTitleH);
    const auto titleFont = makeScaledNoteFont (18.5f, maxTitleH, juce::Font::bold);
    const auto prodFont  = makeScaledNoteFont (11.0f, maxProdH,  juce::Font::plain);

    const int realTH = juce::jmin (maxTitleH, juce::jmax (PinkXP::ui (16), (int) std::ceil (titleFont.getHeight() * 1.06f)));
    const int realPH = juce::jmin (maxProdH,  juce::jmax (PinkXP::ui (13), (int) std::ceil (prodFont.getHeight()  * 1.08f)));
    const int pairH  = juce::jmin (work.getHeight(), realTH + sepH + realPH);
    auto pairRc      = work.withSizeKeepingCentre (work.getWidth(), pairH);
    titleHitRc_      = pairRc.removeFromTop (juce::jmin (realTH, pairRc.getHeight()));

    const auto sepRc = pairRc.removeFromTop (juce::jmin (sepH, pairRc.getHeight()));
    const int barW = juce::jmin (PinkXP::ui (36), juce::jmax (PinkXP::ui (16), work.getWidth() / 6));
    g.setColour (PinkXP::sel);
    g.fillRect (sepRc.getCentreX() - barW / 2, sepRc.getCentreY() - 1, barW, 2);

    producerHitRc_ = pairRc;

    const auto titleCol = overlayMode ? juce::Colours::white       : PinkXP::ink;
    const auto prodCol  = overlayMode ? juce::Colour (0xffe8dce8)  : PinkXP::ink.withAlpha (0.78f);

    if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
    {
        g.setFont (titleFont);
        g.setColour (titleCol);
        g.drawText (titleText, titleHitRc_, juce::Justification::centred, true);
    }

    if (! producerHitRc_.isEmpty() && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer))
    {
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        g.setFont (prodFont);
        g.setColour (prodText.isNotEmpty() ? prodCol : prodCol.withAlpha (0.48f));
        g.drawText (showProd, producerHitRc_, juce::Justification::centred, true);
    }

    // 居中绘制遥测胶囊 + Peak LED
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
        const auto pillBg  = overlayMode ? juce::Colour (0xff221020) : PinkXP::face;
        const auto pillBdr = overlayMode ? PinkXP::pink400           : PinkXP::dark;
        const auto pillFg  = overlayMode ? juce::Colours::white      : PinkXP::ink;

        for (const auto& it : items)
        {
            if (x + it.w > tagRowRc.getRight()) break;
            const juce::Rectangle<int> rc (x, tagRowRc.getCentreY() - pillH / 2, it.w, pillH);
            if (it.hit != nullptr) *it.hit = rc;
            const auto fgCol = it.accent ? PinkXP::readableInkOn (PinkXP::sel) : (it.dimmed ? pillFg.withAlpha (0.55f) : pillFg);
            const auto bdCol = it.accent ? PinkXP::dark   : (it.dimmed ? pillBdr.withAlpha (0.50f) : pillBdr);
            drawTagPill (g, rc, it.txt, tagFont, it.accent ? PinkXP::sel : pillBg, bdCol, fgCol);
            x += it.w + gap;
        }
        if (drawLed && x + ledW <= tagRowRc.getRight())
        {
            const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
            drawPeakLedMeter (g, { x, tagRowRc.getY(), ledW, tagRowRc.getHeight() }, peakDb, overlayMode);
        }
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, false);
}

// ==========================================================
// Style 3: CD Jewel（千禧实体 CD 透明棱纹盒 + 日式 OBI 规格卡）
// ==========================================================
void TrackCardModule::paintCdJewel (juce::Graphics& g,
                                    juce::Rectangle<int> area,
                                    const HostPlayheadSnapshot& ph,
                                    const y2k::media::SystemMediaSnapshot& mediaSnap,
                                    bool transparentOverlay,
                                    bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const float scale = fontScaleFactor();
    auto work = area;

    const int naturalH = PinkXP::ui (juce::roundToInt (176.0f * juce::jmax (1.0f, scale * 0.92f)));
    if (work.getHeight() > naturalH + PinkXP::ui (24))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    const bool isDarkSurface = overlayMode || (PinkXP::content.getPerceivedBrightness() < 0.45f);
    const auto crispFrameCol = isDarkSurface ? PinkXP::ink.withAlpha (0.28f) : PinkXP::dark;

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, greenScreenOverlay);
        work = work.reduced (PinkXP::ui (7), PinkXP::ui (7));
    }
    else
    {
        g.setColour (crispFrameCol);
        g.drawRect (work, 2);
        work = work.reduced (PinkXP::ui (6), PinkXP::ui (6));
    }

    if (work.getWidth() < 80 || work.getHeight() < 46)
        return;

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    // 左侧：千禧 CD 棱纹透明脊 + 1:1 封面盒
    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (210))
    {
        const int spineW  = PinkXP::ui (10);
        const int maxSide = juce::jmin (PinkXP::ui (156), juce::jmin (work.getHeight(), work.getWidth() * 34 / 100));
        const int side    = juce::jlimit (48, juce::jmax (48, maxSide), work.getHeight());
        auto caseZone     = work.removeFromLeft (spineW + side).withSizeKeepingCentre (spineW + side, side);

        // 左侧垂直棱纹塑料托盘脊
        const auto spineRc = caseZone.removeFromLeft (spineW);
        g.setColour (overlayMode ? juce::Colour (0xff1c1020) : PinkXP::face);
        g.fillRect (spineRc);
        g.setColour (PinkXP::dark);
        g.drawRect (spineRc, 1);
        g.setColour (PinkXP::sel.withAlpha (0.85f));
        g.fillRect (spineRc.getX() + 1, spineRc.getY() + 1, 2, spineRc.getHeight() - 2);
        // 横向防滑塑料细纹（每 3px 一道硬边刻痕）
        g.setColour (overlayMode ? juce::Colours::white.withAlpha (0.28f) : PinkXP::dark.withAlpha (0.45f));
        for (int y = spineRc.getY() + 3; y < spineRc.getBottom() - 2; y += 3)
            g.fillRect (spineRc.getX() + 4, y, juce::jmax (1, spineRc.getWidth() - 6), 1);

        coverHitRc_ = caseZone;
        drawCoverBox (g, caseZone, displayCover, activeTransport, overlayMode, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (10));
    }

    // 右侧：日式 OBI 规格卡顶部黑底条（TRACK // 01 + Peak LED）
    const int hdrH = PinkXP::ui (18);
    if (work.getHeight() >= PinkXP::ui (72))
    {
        auto hdr = work.removeFromTop (hdrH);
        const auto hdrBg = overlayMode ? juce::Colour (0xff1a0a18) : PinkXP::dark;
        g.setColour (hdrBg);
        g.fillRect (hdr);
        g.setColour (PinkXP::sel);
        g.fillRect (hdr.getX(), hdr.getY(), PinkXP::ui (4), hdr.getHeight());
        hdr.removeFromLeft (PinkXP::ui (8));

        if (showBpmKey_ && hdr.getWidth() >= PinkXP::ui (130))
        {
            const auto ledRc = hdr.removeFromRight (PinkXP::ui (52));
            hdr.removeFromRight (PinkXP::ui (6));
            const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
            drawPeakLedMeter (g, ledRc.reduced (0, 2), peakDb, true);
        }

        const juce::String hdrLabel = activeTransport ? "COMPACT DISC // PLAY" : "COMPACT DISC // TRACK 01";
        g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
        g.setColour (juce::Colours::white);
        g.drawText (hdrLabel, hdr, juce::Justification::centredLeft, true);
        work.removeFromTop (PinkXP::ui (4));
    }

    const auto footerRc = work.removeFromBottom (PinkXP::ui (20));
    work.removeFromBottom (PinkXP::ui (4));

    const bool showTransportUi = isPluginHost_ && showTransportBar_;
    const float tagScale = juce::jlimit (0.85f, 1.22f, 0.78f + 0.22f * scale);
    const auto  specValFont = PinkXP::getNoteFont (9.2f * tagScale, juce::Font::bold);
    const auto  specKeyFont = PinkXP::getNoteFont (7.6f, juce::Font::bold);

    // 底部上方：日式 OBI 表格规格栏（BPM | KEY | BAR）
    juce::Rectangle<int> specRow;
    const bool showBpmPh = showBpmKey_ && bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
    const bool showKeyPh = showBpmKey_ && keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
    const bool hasAnySpec = (showTransportUi && transportText.isNotEmpty())
                         || (showBpmKey_ && (bpmText.isNotEmpty() || keyText.isNotEmpty() || showBpmPh || showKeyPh));
    const int specRowH = juce::jlimit (PinkXP::ui (18), PinkXP::ui (24), juce::roundToInt (specValFont.getHeight() + 6.0f));
    if (hasAnySpec && work.getHeight() >= specRowH + PinkXP::ui (30))
    {
        specRow = work.removeFromBottom (specRowH);
        work.removeFromBottom (PinkXP::ui (4));
    }

    // 歌曲标题 + 制作人署名（紧凑锁组居中）
    const int availTextH = work.getHeight();
    const int maxTitleH  = juce::jmax (PinkXP::ui (18), availTextH * 62 / 100);
    const int maxProdH   = juce::jmax (PinkXP::ui (12), availTextH - maxTitleH);
    const auto titleFont = makeScaledNoteFont (17.0f, maxTitleH, juce::Font::bold);
    const auto prodFont  = makeScaledNoteFont (10.8f, maxProdH,  juce::Font::plain);

    const int gapTp  = PinkXP::ui (3);
    const int realTH = juce::jmin (maxTitleH, juce::jmax (PinkXP::ui (16), (int) std::ceil (titleFont.getHeight() * 1.06f)));
    const int realPH = juce::jmin (maxProdH,  juce::jmax (PinkXP::ui (13), (int) std::ceil (prodFont.getHeight()  * 1.08f)));
    const int pairH  = juce::jmin (availTextH, realTH + gapTp + realPH);
    auto pairRc      = work.withSizeKeepingCentre (work.getWidth(), pairH);
    titleHitRc_      = pairRc.removeFromTop (juce::jmin (realTH, pairRc.getHeight()));
    if (pairRc.getHeight() > gapTp)
        pairRc.removeFromTop (gapTp);
    producerHitRc_   = pairRc;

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

    // 规格表格单元格绘制（硬边 1px 网格；BPM 单元格剥离冗余 "BPM" 后缀，呈现更利落的 BPM | 142）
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
            const auto cellBg  = overlayMode ? juce::Colour (0xff1d0d1c) : PinkXP::face;
            const auto cellBdr = overlayMode ? PinkXP::pink400.withAlpha (0.75f)
                                             : (isDarkSurface ? PinkXP::ink.withAlpha (0.28f) : PinkXP::dark);
            const auto cellFg  = overlayMode ? juce::Colours::white : PinkXP::ink;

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
                g.setColour (acc ? PinkXP::sel : cellBg);
                g.fillRect (rc);
                g.setColour (dim ? cellBdr.withAlpha (0.50f) : cellBdr);
                g.drawRect (rc, 1);

                // 左侧小色块键标
                const int keyW = juce::jmin (PinkXP::ui (26), rc.getWidth() / 3);
                const auto kRc = rc.removeFromLeft (keyW);
                g.setColour (acc ? PinkXP::dark : PinkXP::sel.withAlpha (0.22f));
                g.fillRect (kRc.reduced (1));
                g.setFont (specKeyFont);
                g.setColour (acc ? juce::Colours::white : cellFg.withAlpha (0.72f));
                g.drawText (cells[(size_t) i].key, kRc, juce::Justification::centred, false);

                g.setFont (specValFont);
                g.setColour (acc ? PinkXP::readableInkOn (PinkXP::sel) : (dim ? cellFg.withAlpha (0.52f) : cellFg));
                g.drawText (cells[(size_t) i].val, rc.reduced (PinkXP::ui (4), 0), juce::Justification::centredLeft, true);

                if (i + 1 < n && rowWork.getWidth() > gap)
                    rowWork.removeFromLeft (gap);
            }
        }
    }

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, false);
}

// ==========================================================
// Style 4: Cassette Tape（复古磁带 J-Card / MiniDisc 硬件标签）
// ==========================================================
void TrackCardModule::paintCassetteTape (juce::Graphics& g,
                                         juce::Rectangle<int> area,
                                         const HostPlayheadSnapshot& ph,
                                         const y2k::media::SystemMediaSnapshot& mediaSnap,
                                         bool transparentOverlay,
                                         bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const float scale = fontScaleFactor();
    auto work = area;

    const int naturalH = PinkXP::ui (juce::roundToInt (176.0f * juce::jmax (1.0f, scale * 0.92f)));
    if (work.getHeight() > naturalH + PinkXP::ui (24))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    const bool isDarkSurface = overlayMode || (PinkXP::content.getPerceivedBrightness() < 0.45f);
    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, greenScreenOverlay);
        work = work.reduced (PinkXP::ui (3), PinkXP::ui (3));
    }
    else
    {
        g.setColour (isDarkSurface ? PinkXP::ink.withAlpha (0.30f) : PinkXP::dark);
        g.drawRect (work, 2);
        work = work.reduced (2);
    }

    if (work.getWidth() < 80 || work.getHeight() < 52)
        return;

    juce::String titleText, prodText, bpmText, keyText, transportText;
    float progress01 = 0.0f;
    bool  activeTransport = false;
    resolveLiveDisplayStrings (ph, mediaSnap, titleText, prodText, bpmText, keyText, transportText, progress01, activeTransport);

    const bool useMediaArt = (! isPluginHost_) && followSystem_ && cachedMediaCover_.isValid();
    const juce::Image& displayCover = useMediaArt ? cachedMediaCover_ : customCoverDisplay_;

    // 顶部满幅磁带彩色标签带（SIDE A // TAPE + 像素螺丝孔 + Peak LED）
    const int bannerH = PinkXP::ui (20);
    {
        auto banner = work.removeFromTop (bannerH);
        g.setColour (PinkXP::sel);
        g.fillRect (banner);
        g.setColour (PinkXP::dark);
        g.fillRect (banner.getX(), banner.getBottom() - 1, banner.getWidth(), 1);

        const auto bannerInk = PinkXP::readableInkOn (PinkXP::sel);
        // 左右微像素磁带螺丝孔
        g.setColour (bannerInk.withAlpha (0.75f));
        g.fillRect (banner.getX() + PinkXP::ui (5), banner.getCentreY() - 2, 4, 4);
        banner.removeFromLeft (PinkXP::ui (13));

        if (showBpmKey_ && banner.getWidth() >= PinkXP::ui (130))
        {
            const auto ledRc = banner.removeFromRight (PinkXP::ui (54));
            banner.removeFromRight (PinkXP::ui (6));
            const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
            drawPeakLedMeter (g, ledRc.reduced (0, 3), peakDb, true);
        }

        const juce::String tapeLabel = activeTransport ? "SIDE A // REC" : "SIDE A // C-60 TYPE II";
        g.setFont (PinkXP::getNoteFont (8.8f, juce::Font::bold));
        g.setColour (bannerInk);
        g.drawText (tapeLabel, banner.withTrimmedRight (PinkXP::ui (4)), juce::Justification::centredLeft, true);
    }

    work = work.reduced (PinkXP::ui (7), PinkXP::ui (6));
    if (work.getWidth() < 70 || work.getHeight() < 36)
        return;

    // 左侧 MiniDisc 方形贴纸封面
    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (200))
    {
        const int maxSide = juce::jmin (PinkXP::ui (138), juce::jmin (work.getHeight(), work.getWidth() * 32 / 100));
        const int side    = juce::jlimit (46, juce::jmax (46, maxSide), work.getHeight());
        const auto artRc  = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_       = artRc;
        drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (10));
    }

    const auto footerRc = work.removeFromBottom (PinkXP::ui (20));
    work.removeFromBottom (PinkXP::ui (4));

    const bool showTransportUi = isPluginHost_ && showTransportBar_;
    const float tagScale = juce::jlimit (0.85f, 1.22f, 0.78f + 0.22f * scale);
    const auto  tagFont  = PinkXP::getNoteFont (8.8f * tagScale, juce::Font::bold);
    const int   pillH    = juce::jlimit (PinkXP::ui (15), PinkXP::ui (21), juce::roundToInt (tagFont.getHeight() + 4.0f));

    // 热敏打印规格签行（底行上方）
    juce::Rectangle<int> tagRow;
    const bool showBpmPh = showBpmKey_ && bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
    const bool showKeyPh = showBpmKey_ && keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
    if ((showTransportUi || (showBpmKey_ && (bpmText.isNotEmpty() || keyText.isNotEmpty() || showBpmPh || showKeyPh)))
        && work.getHeight() >= pillH + PinkXP::ui (30))
    {
        tagRow = work.removeFromBottom (pillH);
        work.removeFromBottom (PinkXP::ui (4));
    }

    // 手写感 J-Card 横格线 + 大标题 + 制作人
    const int titleH = juce::jmax (PinkXP::ui (18), work.getHeight() * 60 / 100);
    titleHitRc_    = work.removeFromTop (titleH);
    producerHitRc_ = work;

    const auto titleFont = makeScaledNoteFont (16.5f, titleHitRc_.getHeight(), juce::Font::bold);
    const auto prodFont  = makeScaledNoteFont (10.8f, juce::jmax (12, producerHitRc_.getHeight()), juce::Font::plain);

    const auto titleCol = overlayMode ? juce::Colours::white       : PinkXP::ink;
    const auto prodCol  = overlayMode ? juce::Colour (0xffe8dce8)  : PinkXP::ink.withAlpha (0.80f);
    const auto ruleCol  = overlayMode ? juce::Colours::white.withAlpha (0.24f) : PinkXP::ink.withAlpha (0.24f);

    if (! isInlineEditingActive() || inlineField_ != InlineEditField::title)
    {
        g.setFont (titleFont);
        g.setColour (titleCol);
        g.drawText (titleText, titleHitRc_, juce::Justification::centredLeft, true);
    }
    // 磁带内页标尺实线
    g.setColour (ruleCol);
    g.fillRect (titleHitRc_.getX(), titleHitRc_.getBottom() - 1, titleHitRc_.getWidth(), 1);

    if (! producerHitRc_.isEmpty() && (! isInlineEditingActive() || inlineField_ != InlineEditField::producer))
    {
        const juce::String showProd = prodText.isNotEmpty() ? prodText : y2k::tr ("Double-click to set producer");
        g.setFont (prodFont);
        g.setColour (prodText.isNotEmpty() ? prodCol : prodCol.withAlpha (0.48f));
        g.drawText (showProd, producerHitRc_, juce::Justification::centredLeft, true);

        // 虚线底格（纯 3px 硬像素虚线）
        g.setColour (ruleCol.withAlpha (0.70f));
        for (int x = producerHitRc_.getX(); x < producerHitRc_.getRight(); x += 6)
            g.fillRect (x, producerHitRc_.getBottom() - 1, juce::jmin (3, producerHitRc_.getRight() - x), 1);
    }

    if (! tagRow.isEmpty())
    {
        const auto pillBg  = overlayMode ? juce::Colour (0xff200e1e) : PinkXP::face;
        const auto pillBdr = overlayMode ? PinkXP::pink400           : PinkXP::dark;
        const auto pillFg  = overlayMode ? juce::Colours::white      : PinkXP::ink;

        auto addTapeTag = [&] (const juce::String& txt, bool accent, bool dimmed, juce::Rectangle<int>* outHit)
        {
            if (txt.isEmpty()) return;
            const int w = measureTagPillWidth (txt, tagFont);
            if (tagRow.getWidth() < w) return;
            const auto rc = tagRow.removeFromLeft (w).withSizeKeepingCentre (w, pillH);
            if (outHit != nullptr) *outHit = rc;
            const auto fgCol = accent ? PinkXP::readableInkOn (PinkXP::sel) : (dimmed ? pillFg.withAlpha (0.55f) : pillFg);
            const auto bdCol = accent ? PinkXP::dark : (dimmed ? pillBdr.withAlpha (0.50f) : pillBdr);
            drawTagPill (g, rc, txt, tagFont, accent ? PinkXP::sel : pillBg, bdCol, fgCol);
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

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, false);
}

// ==========================================================
// Style 5: Editorial Minimal（极简杂志 / 无框大字排版，隐藏与透明模式神器）
// ==========================================================
void TrackCardModule::paintEditorialMinimal (juce::Graphics& g,
                                             juce::Rectangle<int> area,
                                             const HostPlayheadSnapshot& ph,
                                             const y2k::media::SystemMediaSnapshot& mediaSnap,
                                             bool transparentOverlay,
                                             bool greenScreenOverlay)
{
    const bool overlayMode = transparentOverlay || greenScreenOverlay;
    const float scale = fontScaleFactor();
    auto work = area;

    const int naturalH = PinkXP::ui (juce::roundToInt (176.0f * juce::jmax (1.0f, scale * 0.95f)));
    if (work.getHeight() > naturalH + PinkXP::ui (24))
        work = work.withSizeKeepingCentre (work.getWidth(), naturalH);

    if (overlayMode)
    {
        drawCardOverlayPlaque (g, work, greenScreenOverlay);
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

    // 左侧极简细框封面（无重投影、极克制留白）
    if (showCoverSlot_ && work.getWidth() >= PinkXP::ui (196))
    {
        const int maxSide = juce::jmin (PinkXP::ui (154), juce::jmin (work.getHeight(), work.getWidth() * 34 / 100));
        const int side    = juce::jlimit (46, juce::jmax (46, maxSide), work.getHeight());
        const auto artRc  = work.removeFromLeft (side).withSizeKeepingCentre (side, side);
        coverHitRc_       = artRc;
        drawCoverBox (g, artRc, displayCover, activeTransport, overlayMode, fileDragOver_);
        work.removeFromLeft (PinkXP::ui (13));
    }

    const auto footerRc = work.removeFromBottom (PinkXP::ui (20));
    work.removeFromBottom (PinkXP::ui (3));

    const bool showTransportUi = isPluginHost_ && showTransportBar_;
    const float metaScale = juce::jlimit (0.85f, 1.30f, 0.76f + 0.24f * scale);
    const auto  metaFont  = PinkXP::getNoteFont (9.8f * metaScale, juce::Font::bold);
    const int   metaRowH  = juce::jlimit (PinkXP::ui (15), PinkXP::ui (22), juce::roundToInt (metaFont.getHeight() + 3.0f));

    const bool showBpmPh = showBpmKey_ && bpmText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::bpm);
    const bool showKeyPh = showBpmKey_ && keyText.isEmpty() && (cardHovered_ || inlineField_ == InlineEditField::key);
    const bool wantMetaRow = (showBpmKey_ || showTransportUi) && work.getHeight() >= metaRowH + PinkXP::ui (34);
    juce::Rectangle<int> metaRow;
    if (wantMetaRow)
    {
        metaRow = work.removeFromBottom (metaRowH);
        work.removeFromBottom (PinkXP::ui (5));
    }

    // 极简强调细线（左端 42px 主题强调色 + 右侧极淡延伸线）
    juce::Rectangle<int> accentLineRc;
    if (work.getHeight() >= PinkXP::ui (36))
    {
        accentLineRc = work.removeFromBottom (PinkXP::ui (6));
        work.removeFromBottom (PinkXP::ui (2));
    }

    // 超大号主标题 + 极简署名（紧凑锁组居中，强化视觉聚焦）
    const int availTextH = work.getHeight();
    const int maxTitleH  = juce::jmax (PinkXP::ui (20), availTextH * 64 / 100);
    const int maxProdH   = juce::jmax (PinkXP::ui (12), availTextH - maxTitleH);
    const auto titleFont = makeScaledNoteFont (19.5f, maxTitleH, juce::Font::bold);
    const auto prodFont  = makeScaledNoteFont (11.5f, maxProdH,  juce::Font::plain);

    const int gapTp  = PinkXP::ui (4);
    const int realTH = juce::jmin (maxTitleH, juce::jmax (PinkXP::ui (18), (int) std::ceil (titleFont.getHeight() * 1.06f)));
    const int realPH = juce::jmin (maxProdH,  juce::jmax (PinkXP::ui (13), (int) std::ceil (prodFont.getHeight()  * 1.08f)));
    const int pairH  = juce::jmin (availTextH, realTH + gapTp + realPH);
    auto pairRc      = work.withSizeKeepingCentre (work.getWidth(), pairH);
    titleHitRc_      = pairRc.removeFromTop (juce::jmin (realTH, pairRc.getHeight()));
    if (pairRc.getHeight() > gapTp)
        pairRc.removeFromTop (gapTp);
    producerHitRc_   = pairRc;

    const auto titleCol = overlayMode ? juce::Colours::white       : PinkXP::ink;
    const auto prodCol  = overlayMode ? juce::Colour (0xffe8dce8)  : PinkXP::ink.withAlpha (0.72f);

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
        g.setColour (prodText.isNotEmpty() ? prodCol : prodCol.withAlpha (0.45f));
        g.drawText (showProd, producerHitRc_, juce::Justification::centredLeft, true);
    }

    if (! accentLineRc.isEmpty())
    {
        const int ly = accentLineRc.getCentreY();
        g.setColour (overlayMode ? juce::Colours::white.withAlpha (0.18f) : PinkXP::ink.withAlpha (0.12f));
        g.fillRect (accentLineRc.getX(), ly, accentLineRc.getWidth(), 1);
        g.setColour (PinkXP::sel);
        g.fillRect (accentLineRc.getX(), ly - 1, juce::jmin (PinkXP::ui (46), accentLineRc.getWidth()), 2);
    }

    // 无笨重胶囊框的内联遥测文字（142 BPM  /  F#m  /  BAR 017.2 + 极简峰值 LED）
    if (! metaRow.isEmpty())
    {
        auto mWork = metaRow;
        if (showBpmKey_ && mWork.getWidth() >= PinkXP::ui (130))
        {
            const auto ledRc = mWork.removeFromRight (PinkXP::ui (48));
            mWork.removeFromRight (PinkXP::ui (6));
            const float peakDb = peakOverrideOn_ ? peakOverrideDb_ : livePeakDb_;
            drawPeakLedMeter (g, ledRc, peakDb, overlayMode);
        }

        const auto metaFg = overlayMode ? juce::Colour (0xfff0e4f0) : PinkXP::ink.withAlpha (0.86f);
        const auto sepFg  = PinkXP::sel.withAlpha (0.80f);
        bool drewAny = false;

        auto addInlineToken = [&] (const juce::String& txt, bool accent, bool dimmed, juce::Rectangle<int>* outHit)
        {
            if (txt.isEmpty()) return;
            const int sepW = drewAny ? PinkXP::ui (14) : 0;
            const int tw   = (int) std::ceil (juce::GlyphArrangement::getStringWidth (metaFont, txt)) + PinkXP::ui (4);
            if (mWork.getWidth() < sepW + tw) return;
            if (drewAny)
            {
                const auto sRc = mWork.removeFromLeft (sepW);
                g.setFont (metaFont);
                g.setColour (sepFg);
                g.drawText ("/", sRc, juce::Justification::centred, false);
            }
            const auto tRc = mWork.removeFromLeft (tw);
            if (outHit != nullptr) *outHit = tRc;
            g.setFont (metaFont);
            g.setColour (accent ? PinkXP::sel : (dimmed ? metaFg.withAlpha (0.45f) : metaFg));
            g.drawText (txt, tRc, juce::Justification::centredLeft, true);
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

    drawFooterStamps (g, footerRc, progress01, activeTransport, overlayMode, false);
}
