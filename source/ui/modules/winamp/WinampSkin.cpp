#include "source/ui/modules/winamp/WinampSkin.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/WinWicImageLoader.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <objbase.h>
 #include <wincodec.h>
 #if defined (_MSC_VER)
  #pragma comment (lib, "windowscodecs.lib")
  #pragma comment (lib, "ole32.lib")
 #endif
#endif

namespace y2k::winamp
{

namespace
{
    inline uint16_t readU16LE (const uint8_t* p) noexcept
    {
        return (uint16_t) ((uint16_t) p[0] | ((uint16_t) p[1] << 8));
    }

    inline uint32_t readU32LE (const uint8_t* p) noexcept
    {
        return (uint32_t) p[0]
             | ((uint32_t) p[1] << 8)
             | ((uint32_t) p[2] << 16)
             | ((uint32_t) p[3] << 24);
    }

    inline uint16_t readU16BE (const uint8_t* p) noexcept
    {
        return (uint16_t) (((uint16_t) p[0] << 8) | (uint16_t) p[1]);
    }

    inline uint32_t readU32BE (const uint8_t* p) noexcept
    {
        return ((uint32_t) p[0] << 24)
             | ((uint32_t) p[1] << 16)
             | ((uint32_t) p[2] << 8)
             | (uint32_t) p[3];
    }

    constexpr size_t      kMaxWinampZipEntryBytes    = 16u * 1024u * 1024u; // 16 MB per skin entry
    constexpr size_t      kMaxWinampSkinTotalBytes   = 64u * 1024u * 1024u; // 64 MB total inflated per .wsz
    constexpr juce::int64 kMaxWinampArchiveFileBytes = 128ll * 1024ll * 1024ll;
    constexpr int         kMaxWinampImageDim         = 8192;
    constexpr uint64_t    kMaxWinampImagePixels      = 16ull * 1024ull * 1024ull; // <= 64 MB ARGB

    bool readStreamBounded (juce::InputStream& s, juce::MemoryBlock& out, size_t maxBytes)
    {
        out.reset();
        uint8_t chunk[32768];
        size_t total = 0;
        for (;;)
        {
            const int got = s.read (chunk, (int) sizeof (chunk));
            if (got <= 0)
                break;
            total += (size_t) got;
            if (total > maxBytes)
            {
                out.reset();
                return false;
            }
            out.append (chunk, (size_t) got);
        }
        return true;
    }

    inline int32_t readI32LE (const uint8_t* p) noexcept
    {
        return (int32_t) readU32LE (p);
    }

    // Fast O(1) header dimension pre-check to reject decompression bombs (e.g. 16384x16384 PNG = 1.07 GB)
    // before invoking WIC or cross-platform image decoders.
    bool isEncodedImageWithinBudget (const uint8_t* b, size_t n) noexcept
    {
        if (b == nullptr || n < 8 || n > kMaxWinampZipEntryBytes)
            return false;

        auto dimsOk = [] (int64_t w, int64_t h) noexcept -> bool
        {
            return w > 0 && h > 0
                && w <= kMaxWinampImageDim && h <= kMaxWinampImageDim
                && (uint64_t) w * (uint64_t) h <= kMaxWinampImagePixels;
        };

        // PNG
        if (n >= 24
            && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G'
            && b[4] == 0x0D && b[5] == 0x0A && b[6] == 0x1A && b[7] == 0x0A
            && b[12] == 'I' && b[13] == 'H' && b[14] == 'D' && b[15] == 'R')
        {
            return dimsOk ((int64_t) readU32BE (b + 16), (int64_t) readU32BE (b + 20));
        }

        // BMP
        if (b[0] == 'B' && b[1] == 'M')
        {
            if (n < 26)
                return false;
            const uint32_t dibSize = readU32LE (b + 14);
            if (dibSize < 12u || (size_t) dibSize > n - 14u)
                return false;
            if (dibSize == 12u)
                return dimsOk ((int64_t) readU16LE (b + 18), (int64_t) readU16LE (b + 20));
            if (dibSize >= 40u)
            {
                const int64_t rawW = (int64_t) readI32LE (b + 18);
                const int64_t rawH = (int64_t) readI32LE (b + 22);
                return dimsOk (rawW, rawH < 0 ? -rawH : rawH);
            }
            return false;
        }

        // GIF
        if (n >= 10 && b[0] == 'G' && b[1] == 'I' && b[2] == 'F'
            && b[3] == '8' && (b[4] == '7' || b[4] == '9') && b[5] == 'a')
        {
            return dimsOk ((int64_t) readU16LE (b + 6), (int64_t) readU16LE (b + 8));
        }

        // JPEG
        if (n >= 4 && b[0] == 0xFF && b[1] == 0xD8)
        {
            size_t pos = 2;
            while (pos + 4 <= n)
            {
                if (b[pos] != 0xFF)
                    break;
                while (pos < n && b[pos] == 0xFF)
                    ++pos;
                if (pos >= n)
                    break;
                const uint8_t marker = b[pos++];
                if (marker == 0xD9 || marker == 0xDA)
                    break;
                if (marker == 0x00 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8))
                    continue;
                if (pos + 2 > n)
                    break;
                const uint16_t segLen = readU16BE (b + pos);
                if (segLen < 2 || pos + segLen > n)
                    break;
                const bool isSof = (marker >= 0xC0 && marker <= 0xCF)
                                && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
                if (isSof && segLen >= 7 && pos + 7 <= n)
                    return dimsOk ((int64_t) readU16BE (b + pos + 5), (int64_t) readU16BE (b + pos + 3));
                pos += segLen;
            }
        }

        return true;
    }

    inline uint8_t extractMaskedChannel (uint32_t pixel, uint32_t mask) noexcept
    {
        if (mask == 0)
            return 0;
        int shift = 0;
        uint32_t m = mask;
        while ((m & 1u) == 0u)
        {
            m >>= 1u;
            ++shift;
        }
        uint32_t maxVal = m;
        if (maxVal == 0)
            return 0;
        uint32_t v = (pixel & mask) >> shift;
        return (uint8_t) ((v * 255u + (maxVal >> 1u)) / maxVal);
    }

    // Complete Windows / OS2 BMP decoder producing SoftwareImageType ARGB Image
    juce::Image decodeBmpToSoftwareImage (const uint8_t* bytes, size_t size)
    {
        if (bytes == nullptr || size < 26 || bytes[0] != 'B' || bytes[1] != 'M')
            return {};

        const uint32_t pixelOffset = readU32LE (bytes + 10);
        const uint32_t dibSize     = readU32LE (bytes + 14);
        if (dibSize < 12u || (size_t) dibSize > size - 14u)
            return {};

        int32_t  width       = 0;
        int32_t  height      = 0;
        uint16_t bpp         = 0;
        uint32_t compression = 0;
        uint32_t colorsUsed  = 0;
        bool     isOs2Core   = (dibSize == 12);

        if (isOs2Core)
        {
            width  = (int32_t) readU16LE (bytes + 18);
            height = (int32_t) readU16LE (bytes + 20);
            bpp    = readU16LE (bytes + 24);
        }
        else
        {
            if (dibSize < 40 || 14u + 40u > size)
                return {};
            width       = readI32LE (bytes + 18);
            height      = readI32LE (bytes + 22);
            bpp         = readU16LE (bytes + 28);
            compression = readU32LE (bytes + 30);
            colorsUsed  = readU32LE (bytes + 46);
        }

        const int64_t rawW = (int64_t) width;
        const int64_t rawH = (int64_t) height;
        const bool topDown = (rawH < 0);
        const int64_t absH = topDown ? -rawH : rawH;
        if (rawW <= 0 || absH <= 0 || rawW > kMaxWinampImageDim || absH > kMaxWinampImageDim
            || (uint64_t) rawW * (uint64_t) absH > kMaxWinampImagePixels)
            return {};
        const int w = (int) rawW;
        const int h = (int) absH;

        // BI_RGB=0, BI_RLE8=1, BI_RLE4=2, BI_BITFIELDS=3
        if (compression > 3)
            return {};
        if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
            return {};
        if (compression == 1 && (bpp != 8 || topDown || isOs2Core))
            return {};
        if (compression == 2 && (bpp != 4 || topDown || isOs2Core))
            return {};
        if (compression == 3 && (isOs2Core || (bpp != 16 && bpp != 32)))
            return {};

        // Bitfield masks (16-bit / 32-bit BI_BITFIELDS)
        uint32_t rMask = (bpp == 16) ? 0x7C00u : 0x00FF0000u;
        uint32_t gMask = (bpp == 16) ? 0x03E0u : 0x0000FF00u;
        uint32_t bMask = (bpp == 16) ? 0x001Fu : 0x000000FFu;
        if (compression == 3 && ! isOs2Core)
        {
            const size_t maskOff = (dibSize >= 52) ? 54u : (14u + dibSize);
            if (maskOff + 12u <= size)
            {
                rMask = readU32LE (bytes + maskOff);
                gMask = readU32LE (bytes + maskOff + 4);
                bMask = readU32LE (bytes + maskOff + 8);
            }
        }

        // Palette for <= 8 bpp
        std::array<juce::PixelARGB, 256> palette {};
        if (bpp <= 8)
        {
            const size_t palOff    = 14u + dibSize;
            const size_t entrySize = isOs2Core ? 3u : 4u;
            const uint32_t maxCols = (1u << bpp);
            const uint32_t numCols = (colorsUsed > 0 && colorsUsed <= maxCols) ? colorsUsed : maxCols;
            for (uint32_t i = 0; i < numCols && palOff + (i + 1) * entrySize <= size; ++i)
            {
                const uint8_t* e = bytes + palOff + i * entrySize;
                palette[i].setARGB (255, e[2], e[1], e[0]);
            }
        }

        const size_t minHeaderEnd = 14u + (size_t) dibSize;
        if ((size_t) pixelOffset < minHeaderEnd || (size_t) pixelOffset >= size)
            return {};

        juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);

        auto setPx = [&bd, w, h] (int x, int y, juce::PixelARGB px) noexcept
        {
            if (x < 0 || x >= w || y < 0 || y >= h)
                return;
            auto* dst = reinterpret_cast<juce::PixelARGB*> (bd.getPixelPointer (x, y));
            *dst = px;
        };

        // RLE8 / RLE4 compressed BMP
        if (compression == 1 && bpp == 8)
        {
            int x = 0;
            int y = h - 1;
            size_t pos = (size_t) pixelOffset;
            const size_t maxOps = (size_t) w * (size_t) h + 4096u;
            size_t ops = 0;
            while (pos + 1 < size && y >= 0 && y < h && ops++ < maxOps)
            {
                const uint8_t count = bytes[pos++];
                const uint8_t val   = bytes[pos++];
                if (count > 0)
                {
                    const auto px = palette[val];
                    for (int i = 0; i < (int) count && x < w; ++i)
                        setPx (x++, y, px);
                }
                else
                {
                    if (val == 0) { x = 0; --y; }
                    else if (val == 1) { break; }
                    else if (val == 2)
                    {
                        if (pos + 1 >= size) break;
                        const int dx = (int) bytes[pos++];
                        const int dy = (int) bytes[pos++];
                        x = (x > w - dx) ? w : (x + dx);
                        y -= dy;
                    }
                    else
                    {
                        if (pos + (size_t) val > size) break;
                        for (int i = 0; i < (int) val; ++i)
                        {
                            const uint8_t idx = bytes[pos++];
                            if (x < w)
                                setPx (x++, y, palette[idx]);
                        }
                        if ((val & 1u) != 0u && pos < size)
                            ++pos; // word align
                    }
                }
            }
            return img;
        }

        if (compression == 2 && bpp == 4)
        {
            int x = 0;
            int y = h - 1;
            size_t pos = (size_t) pixelOffset;
            const size_t maxOps = (size_t) w * (size_t) h + 4096u;
            size_t ops = 0;
            while (pos + 1 < size && y >= 0 && y < h && ops++ < maxOps)
            {
                const uint8_t count = bytes[pos++];
                const uint8_t val   = bytes[pos++];
                if (count > 0)
                {
                    const auto hi = palette[(val >> 4) & 0x0Fu];
                    const auto lo = palette[val & 0x0Fu];
                    for (int i = 0; i < (int) count && x < w; ++i)
                        setPx (x++, y, (i & 1) ? lo : hi);
                }
                else
                {
                    if (val == 0) { x = 0; --y; }
                    else if (val == 1) { break; }
                    else if (val == 2)
                    {
                        if (pos + 1 >= size) break;
                        const int dx = (int) bytes[pos++];
                        const int dy = (int) bytes[pos++];
                        x = (x > w - dx) ? w : (x + dx);
                        y -= dy;
                    }
                    else
                    {
                        const size_t numBytes = ((size_t) val + 1u) / 2u;
                        if (pos + numBytes > size) break;
                        for (int i = 0; i < (int) val; ++i)
                        {
                            const size_t bi = pos + (size_t) (i / 2);
                            const uint8_t idx = (i & 1) ? (bytes[bi] & 0x0Fu) : ((bytes[bi] >> 4) & 0x0Fu);
                            if (x < w)
                                setPx (x++, y, palette[idx]);
                        }
                        pos += numBytes;
                        if ((numBytes & 1u) != 0u && pos < size)
                            ++pos;
                    }
                }
            }
            return img;
        }

        // Uncompressed scanlines (row padded to 4-byte boundary)
        const size_t rowStride = ((((size_t) w * (size_t) bpp) + 31u) / 32u) * 4u;
        for (int row = 0; row < h; ++row)
        {
            const size_t srcOff = pixelOffset + (size_t) row * rowStride;
            if (srcOff >= size)
                break;

            const int dstY = topDown ? row : (h - 1 - row);
            const uint8_t* src = bytes + srcOff;
            const size_t avail = size - srcOff;

            if (bpp == 24)
            {
                for (int x = 0; x < w && (size_t) (x * 3 + 2) < avail; ++x)
                {
                    juce::PixelARGB px;
                    px.setARGB (255, src[x * 3 + 2], src[x * 3 + 1], src[x * 3 + 0]);
                    setPx (x, dstY, px);
                }
            }
            else if (bpp == 32)
            {
                for (int x = 0; x < w && (size_t) (x * 4 + 3) < avail; ++x)
                {
                    juce::PixelARGB px;
                    if (compression == 3)
                    {
                        const uint32_t v = readU32LE (src + x * 4);
                        px.setARGB (255,
                                    extractMaskedChannel (v, rMask),
                                    extractMaskedChannel (v, gMask),
                                    extractMaskedChannel (v, bMask));
                    }
                    else
                    {
                        // Winamp 2.x 32-bit BMPs commonly store 0 in the 4th byte (BGRX), so treat opaque
                        px.setARGB (255, src[x * 4 + 2], src[x * 4 + 1], src[x * 4 + 0]);
                    }
                    setPx (x, dstY, px);
                }
            }
            else if (bpp == 16)
            {
                for (int x = 0; x < w && (size_t) (x * 2 + 1) < avail; ++x)
                {
                    const uint32_t v = readU16LE (src + x * 2);
                    juce::PixelARGB px;
                    px.setARGB (255,
                                extractMaskedChannel (v, rMask),
                                extractMaskedChannel (v, gMask),
                                extractMaskedChannel (v, bMask));
                    setPx (x, dstY, px);
                }
            }
            else if (bpp == 8)
            {
                for (int x = 0; x < w && (size_t) x < avail; ++x)
                    setPx (x, dstY, palette[src[x]]);
            }
            else if (bpp == 4)
            {
                for (int x = 0; x < w && (size_t) (x / 2) < avail; ++x)
                {
                    const uint8_t b = src[x / 2];
                    const uint8_t idx = (x & 1) ? (b & 0x0Fu) : ((b >> 4) & 0x0Fu);
                    setPx (x, dstY, palette[idx]);
                }
            }
            else if (bpp == 1)
            {
                for (int x = 0; x < w && (size_t) (x / 8) < avail; ++x)
                {
                    const uint8_t idx = (src[x / 8] >> (7 - (x & 7))) & 1u;
                    setPx (x, dstY, palette[idx]);
                }
            }
        }

        return img;
    }

    // Ensure any JUCE-decoded image (PNG/GIF/JPEG) is converted to SoftwareImageType ARGB
    juce::Image toSoftwareArgb (const juce::Image& src)
    {
        if (! src.isValid())
            return {};
        juce::Image out (juce::Image::ARGB, src.getWidth(), src.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (out);
        g.drawImageAt (src, 0, 0);
        return out;
    }

   #if JUCE_WINDOWS
    template <typename T>
    struct WinampComPtr
    {
        T* ptr = nullptr;
        ~WinampComPtr() { if (ptr != nullptr) ptr->Release(); }
        T** put() noexcept { return &ptr; }
        T* operator->() const noexcept { return ptr; }
        explicit operator bool() const noexcept { return ptr != nullptr; }
    };

    juce::Image decodeWinampWithWicToSoftwareArgb (const uint8_t* bytes, size_t sizeBytes)
    {
        return y2k::winwic::decodeMemoryToSoftwareArgb (bytes, sizeBytes, 16384);
    }
   #endif

    // Parse "#RRGGBB" hex color
    bool parseHexColour (const juce::String& raw, juce::Colour& out)
    {
        auto s = raw.trim();
        if (s.startsWithChar ('#'))
            s = s.substring (1);
        if (s.length() >= 6)
            s = s.substring (0, 6);
        if (s.length() != 6 || ! s.containsOnly ("0123456789abcdefABCDEF"))
            return false;
        const uint32_t rgb = (uint32_t) s.getHexValue32();
        out = juce::Colour (0xFF000000u | (rgb & 0xFFFFFFu));
        return true;
    }

    // Helper: draw beveled Y2K metallic rectangle onto software bitmap
    void drawBevelBox (juce::Graphics& g, juce::Rectangle<int> r,
                       juce::Colour fill, juce::Colour hi, juce::Colour lo, bool sunken = false)
    {
        g.setColour (fill);
        g.fillRect (r);
        g.setColour (sunken ? lo : hi);
        g.fillRect (r.getX(), r.getY(), r.getWidth(), 1);
        g.fillRect (r.getX(), r.getY(), 1, r.getHeight());
        g.setColour (sunken ? hi : lo);
        g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
        g.fillRect (r.getRight() - 1, r.getY(), 1, r.getHeight());
    }

    // Tiny 3x5 pixel glyph bitmap table for procedural default text.bmp (5x6 cells)
    // Each entry is 5 rows of 4-bit masks (MSB = leftmost pixel)
    struct TinyGlyph { char ch; uint8_t rows[5]; };

    const uint8_t* findTinyGlyph (char c)
    {
        static const TinyGlyph table[] = {
            { 'A', { 0x6, 0x9, 0xF, 0x9, 0x9 } }, { 'B', { 0xE, 0x9, 0xE, 0x9, 0xE } },
            { 'C', { 0x7, 0x8, 0x8, 0x8, 0x7 } }, { 'D', { 0xE, 0x9, 0x9, 0x9, 0xE } },
            { 'E', { 0xF, 0x8, 0xE, 0x8, 0xF } }, { 'F', { 0xF, 0x8, 0xE, 0x8, 0x8 } },
            { 'G', { 0x7, 0x8, 0xB, 0x9, 0x7 } }, { 'H', { 0x9, 0x9, 0xF, 0x9, 0x9 } },
            { 'I', { 0xE, 0x4, 0x4, 0x4, 0xE } }, { 'J', { 0x7, 0x2, 0x2, 0xA, 0x4 } },
            { 'K', { 0x9, 0xA, 0xC, 0xA, 0x9 } }, { 'L', { 0x8, 0x8, 0x8, 0x8, 0xF } },
            { 'M', { 0x9, 0xF, 0xF, 0x9, 0x9 } }, { 'N', { 0x9, 0xD, 0xF, 0xB, 0x9 } },
            { 'O', { 0x6, 0x9, 0x9, 0x9, 0x6 } }, { 'P', { 0xE, 0x9, 0xE, 0x8, 0x8 } },
            { 'Q', { 0x6, 0x9, 0x9, 0xB, 0x7 } }, { 'R', { 0xE, 0x9, 0xE, 0xA, 0x9 } },
            { 'S', { 0x7, 0x8, 0x6, 0x1, 0xE } }, { 'T', { 0xE, 0x4, 0x4, 0x4, 0x4 } },
            { 'U', { 0x9, 0x9, 0x9, 0x9, 0x6 } }, { 'V', { 0x9, 0x9, 0x9, 0x6, 0x6 } },
            { 'W', { 0x9, 0x9, 0xF, 0xF, 0x9 } }, { 'X', { 0x9, 0x9, 0x6, 0x9, 0x9 } },
            { 'Y', { 0xA, 0xA, 0x4, 0x4, 0x4 } }, { 'Z', { 0xF, 0x2, 0x4, 0x8, 0xF } },
            { '0', { 0x6, 0xB, 0xD, 0x9, 0x6 } }, { '1', { 0x4, 0xC, 0x4, 0x4, 0xE } },
            { '2', { 0xE, 0x1, 0x6, 0x8, 0xF } }, { '3', { 0xE, 0x1, 0x6, 0x1, 0xE } },
            { '4', { 0x9, 0x9, 0xF, 0x1, 0x1 } }, { '5', { 0xF, 0x8, 0xE, 0x1, 0xE } },
            { '6', { 0x7, 0x8, 0xE, 0x9, 0x6 } }, { '7', { 0xF, 0x1, 0x2, 0x4, 0x4 } },
            { '8', { 0x6, 0x9, 0x6, 0x9, 0x6 } }, { '9', { 0x6, 0x9, 0x7, 0x1, 0xE } },
            { ':', { 0x0, 0x4, 0x0, 0x4, 0x0 } }, { '.', { 0x0, 0x0, 0x0, 0x0, 0x4 } },
            { '-', { 0x0, 0x0, 0xE, 0x0, 0x0 } }, { '+', { 0x0, 0x4, 0xE, 0x4, 0x0 } },
            { '(', { 0x2, 0x4, 0x4, 0x4, 0x2 } }, { ')', { 0x4, 0x2, 0x2, 0x2, 0x4 } },
            { '[', { 0x6, 0x4, 0x4, 0x4, 0x6 } }, { ']', { 0x6, 0x2, 0x2, 0x2, 0x6 } },
            { '/', { 0x1, 0x2, 0x4, 0x8, 0x0 } }, { '\\',{ 0x8, 0x4, 0x2, 0x1, 0x0 } },
            { '!', { 0x4, 0x4, 0x4, 0x0, 0x4 } }, { '?', { 0xE, 0x1, 0x6, 0x0, 0x4 } },
            { '_', { 0x0, 0x0, 0x0, 0x0, 0xF } }, { '*', { 0xA, 0x4, 0xE, 0x4, 0xA } },
            { '\'',{ 0x4, 0x4, 0x0, 0x0, 0x0 } }, { '"', { 0xA, 0xA, 0x0, 0x0, 0x0 } },
            { '@', { 0x6, 0x9, 0xB, 0x8, 0x7 } }, { '&', { 0x4, 0xA, 0x4, 0xA, 0x5 } },
            { '%', { 0x9, 0x2, 0x4, 0x8, 0x9 } }, { '=', { 0x0, 0xE, 0x0, 0xE, 0x0 } },
            { '$', { 0x7, 0xC, 0x6, 0x3, 0xE } }, { '#', { 0xA, 0xF, 0xA, 0xF, 0xA } },
            { '^', { 0x4, 0xA, 0x0, 0x0, 0x0 } }
        };
        for (const auto& entry : table)
            if (entry.ch == c)
                return entry.rows;
        return nullptr;
    }

    // Draw 7-segment 9x13 digit into numbers.bmp
    void drawSevenSegDigit (juce::Graphics& g, int x, int y, int digit, juce::Colour lit, juce::Colour dim)
    {
        // Segment mask bits: 0=top, 1=tr, 2=br, 3=bot, 4=bl, 5=tl, 6=mid
        static constexpr uint8_t kSegs[10] = {
            0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
        };
        const uint8_t m = (digit >= 0 && digit <= 9) ? kSegs[digit] : 0;

        auto seg = [&] (int bit, int sx, int sy, int sw, int sh)
        {
            g.setColour ((m & (1u << bit)) ? lit : dim);
            g.fillRect (x + sx, y + sy, sw, sh);
        };

        seg (0, 2, 1, 5, 1);  // top
        seg (5, 1, 2, 1, 4);  // top-left
        seg (1, 7, 2, 1, 4);  // top-right
        seg (6, 2, 6, 5, 1);  // mid
        seg (4, 1, 7, 1, 4);  // bot-left
        seg (2, 7, 7, 1, 4);  // bot-right
        seg (3, 2, 11, 5, 1); // bot
    }

    // Map ASCII / Latin-1 character to (col, row) inside Winamp text.bmp (5x6 grid)
    std::pair<int, int> mapCharToTextBmp (juce::juce_wchar ch) noexcept
    {
        if (ch >= 'a' && ch <= 'z')
            ch = (juce::juce_wchar) (ch - 'a' + 'A');

        if (ch >= 'A' && ch <= 'Z') return { (int) (ch - 'A'), 0 };
        if (ch == '"')              return { 26, 0 };
        if (ch == '@')              return { 27, 0 };

        if (ch >= '0' && ch <= '9') return { (int) (ch - '0'), 1 };
        switch (ch)
        {
            case ':':  return { 12, 1 };
            case ';':  return { 12, 1 };
            case '(':  return { 13, 1 };
            case ')':  return { 14, 1 };
            case '-':  return { 15, 1 };
            case '~':  return { 15, 1 };
            case '\'': return { 16, 1 };
            case '`':  return { 16, 1 };
            case '!':  return { 17, 1 };
            case '_':  return { 18, 1 };
            case '+':  return { 19, 1 };
            case '\\': return { 20, 1 };
            case '|':  return { 20, 1 };
            case '/':  return { 21, 1 };
            case '[':  return { 22, 1 };
            case '{':  return { 22, 1 };
            case ']':  return { 23, 1 };
            case '}':  return { 23, 1 };
            case '^':  return { 24, 1 };
            case '&':  return { 25, 1 };
            case '%':  return { 26, 1 };
            case '.':  return { 27, 1 };
            case ',':  return { 27, 1 };
            case '=':  return { 28, 1 };
            case '$':  return { 29, 1 };
            case '#':  return { 30, 1 };
            case 0x00C2: case 0x00E2: case 0x00C5: case 0x00E5: return { 0, 2 }; // Â/Å
            case 0x00D6: case 0x00F6:                           return { 1, 2 }; // Ö
            case 0x00C4: case 0x00E4:                           return { 2, 2 }; // Ä
            case '?':  return { 3, 2 };
            case '*':  return { 4, 2 };
            default:   return { 5, 2 }; // space
        }
    }

    juce::String stripLeadingBom (const juce::String& text)
    {
        if (text.startsWithChar ((juce::juce_wchar) 0xFEFF))
            return text.substring (1);
        return text;
    }

    juce::String decodeWinampTextBlock (const juce::MemoryBlock& mb)
    {
        const size_t sz = mb.getSize();
        if (sz == 0)
            return {};
        const auto* b = static_cast<const uint8_t*> (mb.getData());
        if (sz >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF)
            return juce::String::fromUTF8 (reinterpret_cast<const char*> (b + 3), (int) (sz - 3));
        if (sz >= 2 && b[0] == 0xFF && b[1] == 0xFE)
        {
            juce::String out;
            out.preallocateBytes (sz);
            for (size_t i = 2; i + 1 < sz; i += 2)
            {
                const juce::juce_wchar u = (juce::juce_wchar) ((uint16_t) b[i] | ((uint16_t) b[i + 1] << 8));
                if (u != 0) out += u;
            }
            return out;
        }
        if (sz >= 2 && b[0] == 0xFE && b[1] == 0xFF)
        {
            juce::String out;
            out.preallocateBytes (sz);
            for (size_t i = 2; i + 1 < sz; i += 2)
            {
                const juce::juce_wchar u = (juce::juce_wchar) (((uint16_t) b[i] << 8) | (uint16_t) b[i + 1]);
                if (u != 0) out += u;
            }
            return out;
        }
        return stripLeadingBom (mb.toString());
    }

    // Extract normalized lowercase basename from zip entry path (strips single folder prefix if any)
    juce::String normalizeSkinEntryName (const juce::String& entryName)
    {
        auto s = entryName.replaceCharacter ('\\', '/');
        const int slash = s.lastIndexOfChar ('/');
        if (slash >= 0)
            s = s.substring (slash + 1);
        return s.trim().toLowerCase();
    }
}

// ============================================================================
// Public decoding & text parsers
// ============================================================================
juce::Image decodeSkinImageData (const void* data, size_t sizeBytes)
{
    if (data == nullptr || sizeBytes < 8 || sizeBytes > kMaxWinampZipEntryBytes)
        return {};

    const auto* bytes = static_cast<const uint8_t*> (data);
    if (! isEncodedImageWithinBudget (bytes, sizeBytes))
        return {};

    if (bytes[0] == 'B' && bytes[1] == 'M')
    {
        auto bmp = decodeBmpToSoftwareImage (bytes, sizeBytes);
        if (bmp.isValid())
            return bmp;
        if (sizeBytes < 34 || readU32LE (bytes + 14) < 40u || readU32LE (bytes + 30) <= 3u)
            return {};
    }

    // Decode via WinWicImageLoader (pure-CPU WIC on Windows -> SoftwareImageType fallback)
    auto decoded = y2k::winwic::decodeMemorySafe (data, sizeBytes, kMaxWinampImageDim);
    if (! decoded.isValid())
        return {};
    if (decoded.getWidth() > kMaxWinampImageDim || decoded.getHeight() > kMaxWinampImageDim
        || (uint64_t) decoded.getWidth() * (uint64_t) decoded.getHeight() > kMaxWinampImagePixels)
        return {};
    return toSoftwareArgb (decoded);
}

std::array<juce::Colour, 24> parseVisColorText (const juce::String& text)
{
    // Default Y2K classic spectrum palette (red-hot top -> magenta -> cyan -> neon green bottom)
    std::array<juce::Colour, 24> colors = {
        juce::Colour (0xFF0A0B14), // 0: background
        juce::Colour (0xFF1F2438), // 1: grid dots
        juce::Colour (0xFFFF2E7E), // 2: spec top (hot pink)
        juce::Colour (0xFFFF4070), // 3
        juce::Colour (0xFFFF5E5B), // 4
        juce::Colour (0xFFFF8844), // 5
        juce::Colour (0xFFFFB833), // 6
        juce::Colour (0xFFE6E633), // 7
        juce::Colour (0xFFB0F038), // 8
        juce::Colour (0xFF70FA48), // 9
        juce::Colour (0xFF38FF68), // 10
        juce::Colour (0xFF22F588), // 11
        juce::Colour (0xFF18E8A8), // 12
        juce::Colour (0xFF14D8C8), // 13
        juce::Colour (0xFF10C4E0), // 14
        juce::Colour (0xFF18A8F0), // 15
        juce::Colour (0xFF2488F0), // 16
        juce::Colour (0xFF3068E8), // 17: spec bottom
        juce::Colour (0xFFFFFFFF), // 18: osc center
        juce::Colour (0xFF66FFE0), // 19
        juce::Colour (0xFF33E8C8), // 20
        juce::Colour (0xFF20B8B0), // 21
        juce::Colour (0xFF188898), // 22: osc edge
        juce::Colour (0xFFFFE6F5)  // 23: peak dot
    };

    juce::StringArray lines;
    lines.addLines (stripLeadingBom (text));
    int idx = 0;
    for (auto line : lines)
    {
        if (idx >= 24)
            break;
        const int commentPos = line.indexOf ("//");
        if (commentPos >= 0)
            line = line.substring (0, commentPos);
        line = line.trim();
        if (line.isEmpty())
            continue;

        // Parse 3 comma/space separated integers
        juce::StringArray toks;
        toks.addTokens (line, ", \t", "");
        toks.removeEmptyStrings();
        if (toks.size() >= 3)
        {
            const int r = juce::jlimit (0, 255, toks[0].getIntValue());
            const int g = juce::jlimit (0, 255, toks[1].getIntValue());
            const int b = juce::jlimit (0, 255, toks[2].getIntValue());
            colors[(size_t) idx] = juce::Colour::fromRGB ((uint8_t) r, (uint8_t) g, (uint8_t) b);
            ++idx;
        }
    }
    return colors;
}

PlaylistColors parsePleditText (const juce::String& text)
{
    PlaylistColors out;
    juce::StringArray lines;
    lines.addLines (stripLeadingBom (text));

    for (auto line : lines)
    {
        line = line.trim();
        if (line.isEmpty() || line.startsWithChar ('[') || line.startsWithChar (';'))
            continue;

        const int eq = line.indexOfChar ('=');
        if (eq <= 0)
            continue;

        const auto key = line.substring (0, eq).trim().toLowerCase();
        const auto val = line.substring (eq + 1).trim();

        if (key == "normal")          parseHexColour (val, out.normal);
        else if (key == "current")    parseHexColour (val, out.current);
        else if (key == "normalbg")   parseHexColour (val, out.normalBg);
        else if (key == "selectedbg") parseHexColour (val, out.selectedBg);
        else if (key == "font" && val.isNotEmpty()) out.fontName = val;
    }
    return out;
}

juce::Path parseRegionSection (const juce::String& text, const juce::String& sectionName)
{
    juce::Path path;
    // Per Winamp 2.x spec (region.txt / CombineRgn RGN_OR): every polygon in NumPoints is additive
    // ("Anything inside a polygon is drawn"). Using non-zero winding with normalized clockwise
    // sub-paths computes the exact geometric union of overlapping rectangles (e.g. Winamp5 Classified
    // [Equalizer] 6 overlapping rounded-corner rects, Bento Classified, Maxim's region.txt generator)
    // instead of even-odd cancelling overlapping regions to transparent!
    path.setUsingNonZeroWinding (true);
    juce::StringArray lines;
    lines.addLines (stripLeadingBom (text));

    enum class ActiveKey { none, numPoints, pointList };

    bool inSection = false;
    ActiveKey activeKey = ActiveKey::none;
    juce::String numPointsStr;
    juce::String pointListStr;

    for (auto line : lines)
    {
        const int semi = line.indexOfChar (';');
        if (semi >= 0)
            line = line.substring (0, semi);
        const int slashComment = line.indexOf ("//");
        if (slashComment >= 0)
            line = line.substring (0, slashComment);
        line = line.trim();
        if (line.endsWithChar ('\\'))
            line = line.dropLastCharacters (1).trim();
        if (line.isEmpty())
            continue;

        if (line.startsWithChar ('[') && line.endsWithChar (']'))
        {
            const auto sec = line.substring (1, line.length() - 1).trim();
            inSection = sec.equalsIgnoreCase (sectionName);
            activeKey = ActiveKey::none;
            continue;
        }

        if (! inSection)
            continue;

        const int eq = line.indexOfChar ('=');
        if (eq > 0)
        {
            const auto key = line.substring (0, eq).trim().toLowerCase();
            const auto val = line.substring (eq + 1).trim();
            if (key == "numpoints")
            {
                if (numPointsStr.isNotEmpty()) numPointsStr << ",";
                numPointsStr << val;
                activeKey = ActiveKey::numPoints;
            }
            else if (key == "pointlist")
            {
                if (pointListStr.isNotEmpty()) pointListStr << ",";
                pointListStr << val;
                activeKey = ActiveKey::pointList;
            }
            else
            {
                activeKey = ActiveKey::none;
            }
        }
        else if (eq < 0)
        {
            // Multi-line continuation of NumPoints= or PointList= (used by many real shaped .wsz skins)
            if (activeKey == ActiveKey::numPoints)
            {
                if (numPointsStr.isNotEmpty()) numPointsStr << ",";
                numPointsStr << line;
            }
            else if (activeKey == ActiveKey::pointList)
            {
                if (pointListStr.isNotEmpty()) pointListStr << ",";
                pointListStr << line;
            }
        }
    }

    if (numPointsStr.isEmpty() || pointListStr.isEmpty())
        return path;

    juce::StringArray countToks, ptToks;
    countToks.addTokens (numPointsStr, ", \t", "");
    countToks.removeEmptyStrings();
    ptToks.addTokens (pointListStr, ", \t", "");
    ptToks.removeEmptyStrings();

    int ptCursor = 0;
    for (const auto& ct : countToks)
    {
        const int numPts = ct.getIntValue();
        if (numPts < 3)
        {
            if (numPts > 0)
                ptCursor += numPts * 2;
            continue;
        }
        if (ptCursor + numPts * 2 > ptToks.size())
            break;

        std::vector<juce::Point<float>> poly;
        poly.reserve ((size_t) numPts);
        for (int i = 0; i < numPts; ++i)
        {
            const float x = (float) ptToks[ptCursor].getIntValue();
            const float y = (float) ptToks[ptCursor + 1].getIntValue();
            poly.emplace_back (x, y);
            ptCursor += 2;
        }

        // Normalize every additive polygon to clockwise (positive 2*area in Y-down coordinates)
        // so non-zero winding always produces their union (RGN_OR), never mutual cancellation.
        double area2 = 0.0;
        for (size_t i = 0; i < poly.size(); ++i)
        {
            const auto& p0 = poly[i];
            const auto& p1 = poly[(i + 1u) % poly.size()];
            area2 += (double) p0.x * (double) p1.y - (double) p1.x * (double) p0.y;
        }
        if (std::abs (area2) < 1.0e-5)
            continue;
        if (area2 < 0.0)
            std::reverse (poly.begin(), poly.end());

        path.startNewSubPath (poly[0]);
        for (size_t i = 1; i < poly.size(); ++i)
            path.lineTo (poly[i]);
        path.closeSubPath();
    }

    return path;
}

// ============================================================================
// Sprite drawing helpers
// ============================================================================
void WinampSkin::blitSprite (juce::Graphics& g,
                             const juce::Image& sheet,
                             juce::Rectangle<int> src,
                             juce::Rectangle<int> dst)
{
    if (! sheet.isValid() || src.isEmpty() || dst.isEmpty())
        return;

    const auto clippedSrc = src.getIntersection (sheet.getBounds());
    if (clippedSrc.isEmpty())
        return;

    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImage (sheet,
                 dst.getX(), dst.getY(), dst.getWidth(), dst.getHeight(),
                 clippedSrc.getX(), clippedSrc.getY(), clippedSrc.getWidth(), clippedSrc.getHeight());
}

void WinampSkin::drawBitmapText (juce::Graphics& g,
                                 const juce::String& asciiText,
                                 int destX, int destY,
                                 int maxChars) const
{
    if (! textBmp.isValid() || maxChars <= 0)
        return;

    const int n = juce::jmin (maxChars, asciiText.length());
    for (int i = 0; i < n; ++i)
    {
        const auto [col, row] = mapCharToTextBmp (asciiText[i]);
        blitSprite (g, textBmp,
                    { col * 5, row * 6, 5, 6 },
                    { destX + i * 5, destY, 5, 6 });
    }
}

void WinampSkin::drawTimeDigits (juce::Graphics& g,
                                 int totalSeconds,
                                 bool negative,
                                 bool showBlank) const
{
    if (! numbersBmp.isValid())
        return;

    const int blankX = (numbersBmp.getWidth() >= 99) ? 90 : 0;
    auto drawSlot = [&] (int digitOrBlank, int dx, int dy)
    {
        const int sx = (digitOrBlank >= 0 && digitOrBlank <= 9) ? (digitOrBlank * 9) : blankX;
        blitSprite (g, numbersBmp, { sx, 0, 9, 13 }, { dx, dy, 9, 13 });
    };

    if (showBlank)
    {
        if (numbersBmp.getWidth() >= 99)
        {
            drawSlot (-1, 48, 26);
            drawSlot (-1, 60, 26);
            drawSlot (-1, 78, 26);
            drawSlot (-1, 90, 26);
        }
        return;
    }

    const int clamped = juce::jlimit (0, 99 * 60 + 59, std::abs (totalSeconds));
    const int mins = (clamped / 60) % 100;
    const int secs = clamped % 60;

    if (negative)
    {
        if (hasNumbersMinus && numbersBmp.getWidth() >= 108)
        {
            blitSprite (g, numbersBmp, { 99, 0, 9, 13 }, { 36, 26, 9, 13 });
        }
        else
        {
            // Synthesize a crisp 5x1 minus bar from the viscolor top/mid accent
            g.setColour (visColors[10]);
            g.fillRect (39, 32, 5, 1);
        }
    }

    drawSlot (mins / 10, 48, 26);
    drawSlot (mins % 10, 60, 26);
    drawSlot (secs / 10, 78, 26);
    drawSlot (secs % 10, 90, 26);
}

// ============================================================================
// Procedural original built-in "iisaac Y2K Classic" skin (100% original art)
// ============================================================================
std::shared_ptr<WinampSkin> WinampSkin::createBuiltInDefault()
{
    auto skin = std::make_shared<WinampSkin>();
    skin->skinName = "iisaac Y2K Classic";
    skin->sourceId = "builtin";
    skin->visColors = parseVisColorText ({});

    // Palette: dark midnight slate + brushed steel + Y2K magenta & cyan phosphor
    const juce::Colour kBody      (0xFF212438);
    const juce::Colour kBodyDark  (0xFF151726);
    const juce::Colour kPanel     (0xFF2B2F4A);
    const juce::Colour kBevelHi   (0xFF565E8A);
    const juce::Colour kBevelLo   (0xFF0E101C);
    const juce::Colour kLcdBg     (0xFF090A13);
    const juce::Colour kCyan      (0xFF33FFD6);
    const juce::Colour kPink      (0xFFFF3E9D);
    const juce::Colour kGreen     (0xFF4CFF88);
    const juce::Colour kDimText   (0xFF4E5578);
    const juce::Colour kTitleAct  (0xFF6E236A);
    const juce::Colour kTitleIn   (0xFF2C2F44);

    // 1. main.bmp (275x116)
    {
        skin->mainBmp = juce::Image (juce::Image::ARGB, 275, 116, true, juce::SoftwareImageType());
        juce::Graphics g (skin->mainBmp);
        drawBevelBox (g, { 0, 0, 275, 116 }, kBody, kBevelHi, kBevelLo);
        // Subtle horizontal scanlines for retro hardware feel
        g.setColour (juce::Colour (0x18000000));
        for (int y = 16; y < 114; y += 2)
            g.fillRect (2, y, 271, 1);

        // LCD Display housing (left: play/time/vis)
        drawBevelBox (g, { 20, 22, 84, 42 }, kLcdBg, kBevelHi, kBevelLo, true);
        // Colon dots between MM:SS
        g.setColour (kCyan.withAlpha (0.85f));
        g.fillRect (73, 29, 2, 2);
        g.fillRect (73, 35, 2, 2);

        // Song title marquee housing
        drawBevelBox (g, { 109, 22, 158, 16 }, kLcdBg, kBevelHi, kBevelLo, true);
        // Bitrate & Sample rate LCD slots
        drawBevelBox (g, { 109, 41, 20, 11 }, kLcdBg, kBevelHi, kBevelLo, true);
        drawBevelBox (g, { 154, 41, 15, 11 }, kLcdBg, kBevelHi, kBevelLo, true);

        // Tiny static labels: kbps / kHz
        g.setColour (kDimText.brighter (0.35f));
        g.setFont (PinkXP::getNoteFont (8.0f, juce::Font::bold));
        g.drawText ("kbps", 131, 41, 22, 11, juce::Justification::centredLeft, false);
        g.drawText ("kHz",  171, 41, 20, 11, juce::Justification::centredLeft, false);

        // Seek groove housing
        drawBevelBox (g, { 15, 71, 250, 12 }, kBodyDark, kBevelHi, kBevelLo, true);

        // Bottom-right Y2K skin button badge (lightning/spark icon at 253,91)
        drawBevelBox (g, { 250, 88, 18, 18 }, kPanel, kBevelHi, kBevelLo);
        g.setColour (kPink);
        g.fillRect (258, 91, 3, 5);
        g.fillRect (256, 95, 6, 2);
        g.fillRect (257, 97, 3, 5);
    }

    // 2. titlebar.bmp (344x87)
    {
        skin->titlebarBmp = juce::Image (juce::Image::ARGB, 344, 87, true, juce::SoftwareImageType());
        juce::Graphics g (skin->titlebarBmp);

        // Active bar (27, 0, 275, 14) & Inactive bar (27, 15, 275, 14)
        auto drawTinyBtn = [&] (int x, int y, bool down, const char* sym)
        {
            drawBevelBox (g, { x, y, 9, 9 }, down ? kPink : kPanel, kBevelHi, kBevelLo, down);
            g.setColour (juce::Colours::white);
            if (std::strcmp (sym, "O") == 0)
            {
                g.fillRect (x + 2, y + 2, 5, 1);
                g.fillRect (x + 2, y + 4, 5, 1);
                g.fillRect (x + 2, y + 6, 5, 1);
            }
            else if (std::strcmp (sym, "_") == 0)
            {
                g.fillRect (x + 2, y + 6, 5, 1);
            }
            else if (std::strcmp (sym, "=") == 0)
            {
                g.fillRect (x + 2, y + 3, 5, 1);
                g.fillRect (x + 2, y + 5, 5, 1);
            }
            else if (std::strcmp (sym, "X") == 0)
            {
                for (int i = 0; i < 5; ++i)
                {
                    g.fillRect (x + 2 + i, y + 2 + i, 1, 1);
                    g.fillRect (x + 6 - i, y + 2 + i, 1, 1);
                }
            }
        };

        for (int state = 0; state < 2; ++state)
        {
            const int y = state * 15;
            const auto bg = (state == 0) ? kTitleAct : kTitleIn;
            drawBevelBox (g, { 27, y, 275, 14 }, bg, kBevelHi, kBevelLo);
            // Retro double pinstripe bars left & right of title
            g.setColour ((state == 0) ? kPink : kDimText);
            for (int row = 0; row < 3; ++row)
            {
                g.fillRect (46, y + 4 + row * 2, 66, 1);
                g.fillRect (192, y + 4 + row * 2, 74, 1);
            }
            g.setColour ((state == 0) ? juce::Colours::white : kDimText.brighter (0.3f));
            g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::bold));
            g.drawText ("Y2K AMP", 116, y + 1, 72, 12, juce::Justification::centred, false);

            // Bake unpressed mini-buttons directly onto titlebar (matching standard Winamp 2.x skins)
            drawTinyBtn (27 + 6,   y + 3, false, "O");
            drawTinyBtn (27 + 244, y + 3, false, "_");
            drawTinyBtn (27 + 254, y + 3, false, "=");
            drawTinyBtn (27 + 264, y + 3, false, "X");
        }

        // Mini titlebar buttons: menu (0,0), min (9,0), close (18,0), shade (0,18), unshade (0,27)
        drawTinyBtn (0,  0, false, "O"); drawTinyBtn (0,  9, true, "O");
        drawTinyBtn (9,  0, false, "_"); drawTinyBtn (9,  9, true, "_");
        drawTinyBtn (18, 0, false, "X"); drawTinyBtn (18, 9, true, "X");
        drawTinyBtn (0, 18, false, "="); drawTinyBtn (9, 18, true, "=");
        drawTinyBtn (0, 27, false, "="); drawTinyBtn (9, 27, true, "=");

        // Main Windowshade bars: inactive (27, 42, 275, 14) then active (27, 29, 275, 14)
        for (int state = 1; state >= 0; --state)
        {
            const int sy = (state == 0) ? 29 : 42;
            const auto bg = (state == 0) ? kTitleAct : kTitleIn;
            drawBevelBox (g, { 27, sy, 275, 14 }, bg, kBevelHi, kBevelLo);
            // Title / mini time recessed slots
            drawBevelBox (g, { 27 + 18,  sy + 2, 106, 10 }, kLcdBg, kBevelHi, kBevelLo, true);
            drawBevelBox (g, { 27 + 127, sy + 2,  38, 10 }, kLcdBg, kBevelHi, kBevelLo, true);
            // 6 mini transport glyphs (x = 169..225)
            const int tx[6] = { 169, 177, 187, 196, 205, 216 };
            const int tw[6] = {   8,   9,   9,   9,  10,   9 };
            for (int i = 0; i < 6; ++i)
            {
                const int bx = 27 + tx[i];
                drawBevelBox (g, { bx, sy + 2, tw[i], 10 }, kPanel, kBevelHi, kBevelLo);
                g.setColour (kCyan);
                const int cx = bx + tw[i] / 2;
                const int cy = sy + 7;
                if (i == 0)      { g.fillRect (cx - 2, cy - 2, 1, 5); g.fillRect (cx, cy - 1, 2, 3); }
                else if (i == 1) { g.fillRect (cx - 1, cy - 2, 2, 5); g.fillRect (cx + 1, cy - 1, 1, 3); }
                else if (i == 2) { g.fillRect (cx - 2, cy - 2, 1, 5); g.fillRect (cx + 1, cy - 2, 1, 5); }
                else if (i == 3) { g.fillRect (cx - 2, cy - 2, 4, 4); }
                else if (i == 4) { g.fillRect (cx - 2, cy - 1, 2, 3); g.fillRect (cx + 1, cy - 2, 1, 5); }
                else if (i == 5) { g.fillRect (cx - 2, cy - 1, 5, 2); g.fillRect (cx - 2, cy + 2, 5, 1); }
            }
            // Mini posbar recess (226, 4, 17, 7)
            drawBevelBox (g, { 27 + 226, sy + 4, 17, 7 }, kLcdBg, kBevelHi, kBevelLo, true);
            drawTinyBtn (27 + 6,   sy + 3, false, "O");
            drawTinyBtn (27 + 244, sy + 3, false, "_");
            drawTinyBtn (27 + 254, sy + 3, false, "=");
            drawTinyBtn (27 + 264, sy + 3, false, "X");
        }

        // Shade mini posbar sprites: bg (0, 36, 17, 7) + thumb L/C/R (17/20/23, 36, 3, 7)
        drawBevelBox (g, { 0, 36, 17, 7 }, kLcdBg, kBevelHi, kBevelLo, true);
        for (int t = 0; t < 3; ++t)
        {
            drawBevelBox (g, { 17 + t * 3, 36, 3, 7 }, kPanel, kBevelHi, kBevelLo);
            g.setColour (kCyan);
            g.fillRect (18 + t * 3, 38, 1, 3);
        }

        // Clutterbar (304, 0, 8, 43)
        drawBevelBox (g, { 304, 0, 8, 43 }, kBodyDark, kBevelHi, kBevelLo, true);
        g.setColour (kDimText.brighter (0.25f));
        g.setFont (PinkXP::getNoteFont (6.5f, juce::Font::bold));
        const char* clLetters[5] = { "O", "A", "I", "D", "V" };
        for (int i = 0; i < 5; ++i)
            g.drawText (clLetters[i], 304, 2 + i * 8, 8, 8, juce::Justification::centred, false);
    }

    // 3. cbuttons.bmp (136x36)
    {
        skin->cbuttonsBmp = juce::Image (juce::Image::ARGB, 136, 36, true, juce::SoftwareImageType());
        juce::Graphics g (skin->cbuttonsBmp);

        const int widths[6]  = { 23, 23, 23, 23, 22, 22 };
        const int heights[6] = { 18, 18, 18, 18, 18, 16 };
        const int xs[6]      = { 0, 23, 46, 69, 92, 114 };

        for (int pressed = 0; pressed < 2; ++pressed)
        {
            for (int i = 0; i < 6; ++i)
            {
                const int x = xs[i];
                const int y = pressed * heights[i];
                const int w = widths[i];
                const int h = heights[i];
                drawBevelBox (g, { x, y, w, h }, pressed ? kBodyDark : kPanel, kBevelHi, kBevelLo, pressed != 0);

                const int cx = x + w / 2 + (pressed ? 1 : 0);
                const int cy = y + h / 2 + (pressed ? 1 : 0);
                g.setColour (pressed ? kPink : kCyan);

                if (i == 0) // Prev |<<
                {
                    g.fillRect (cx - 5, cy - 3, 2, 7);
                    juce::Path p; p.addTriangle ((float) (cx - 3), (float) cy, (float) (cx + 2), (float) (cy - 3), (float) (cx + 2), (float) (cy + 3));
                    g.fillPath (p);
                    juce::Path p2; p2.addTriangle ((float) (cx + 1), (float) cy, (float) (cx + 6), (float) (cy - 3), (float) (cx + 6), (float) (cy + 3));
                    g.fillPath (p2);
                }
                else if (i == 1) // Play >
                {
                    juce::Path p; p.addTriangle ((float) (cx - 3), (float) (cy - 4), (float) (cx - 3), (float) (cy + 4), (float) (cx + 5), (float) cy);
                    g.fillPath (p);
                }
                else if (i == 2) // Pause ||
                {
                    g.fillRect (cx - 4, cy - 4, 3, 8);
                    g.fillRect (cx + 1, cy - 4, 3, 8);
                }
                else if (i == 3) // Stop []
                {
                    g.fillRect (cx - 4, cy - 4, 8, 8);
                }
                else if (i == 4) // Next >>|
                {
                    juce::Path p; p.addTriangle ((float) (cx - 6), (float) (cy - 3), (float) (cx - 6), (float) (cy + 3), (float) (cx - 1), (float) cy);
                    g.fillPath (p);
                    juce::Path p2; p2.addTriangle ((float) (cx - 2), (float) (cy - 3), (float) (cx - 2), (float) (cy + 3), (float) (cx + 3), (float) cy);
                    g.fillPath (p2);
                    g.fillRect (cx + 3, cy - 3, 2, 7);
                }
                else if (i == 5) // Eject ^_
                {
                    juce::Path p; p.addTriangle ((float) cx, (float) (cy - 4), (float) (cx - 4), (float) (cy + 1), (float) (cx + 4), (float) (cy + 1));
                    g.fillPath (p);
                    g.fillRect (cx - 4, cy + 2, 9, 2);
                }
            }
        }
    }

    // 4. shufrep.bmp (92x85)
    {
        skin->shufrepBmp = juce::Image (juce::Image::ARGB, 92, 85, true, juce::SoftwareImageType());
        juce::Graphics g (skin->shufrepBmp);
        g.setFont (PinkXP::getNoteFont (8.0f, juce::Font::bold));

        auto drawToggle = [&] (int x, int y, int w, int h, const char* lbl, bool on, bool down)
        {
            drawBevelBox (g, { x, y, w, h }, down ? kBodyDark : kPanel, kBevelHi, kBevelLo, down);
            g.setColour (on ? kPink : kDimText);
            g.fillRect (x + 3, y + 3, 3, h - 6);
            g.setColour (on ? juce::Colours::white : kDimText.brighter (0.4f));
            g.drawText (lbl, x + 6, y, w - 7, h, juce::Justification::centred, false);
        };

        // Repeat (0, 0..59, 28x15)
        drawToggle (0,  0, 28, 15, "REP", false, false);
        drawToggle (0, 15, 28, 15, "REP", false, true);
        drawToggle (0, 30, 28, 15, "REP", true,  false);
        drawToggle (0, 45, 28, 15, "REP", true,  true);

        // Shuffle (28, 0..59, 47x15)
        drawToggle (28,  0, 47, 15, "SHUFFLE", false, false);
        drawToggle (28, 15, 47, 15, "SHUFFLE", false, true);
        drawToggle (28, 30, 47, 15, "SHUFFLE", true,  false);
        drawToggle (28, 45, 47, 15, "SHUFFLE", true,  true);

        // EQ (0/46, 61/73, 23x12) & PL (23/69, 61/73, 23x12)
        drawToggle (0,  61, 23, 12, "EQ", false, false);
        drawToggle (46, 61, 23, 12, "EQ", false, true);
        drawToggle (0,  73, 23, 12, "EQ", true,  false);
        drawToggle (46, 73, 23, 12, "EQ", true,  true);

        drawToggle (23, 61, 23, 12, "PL", false, false);
        drawToggle (69, 61, 23, 12, "PL", false, true);
        drawToggle (23, 73, 23, 12, "PL", true,  false);
        drawToggle (69, 73, 23, 12, "PL", true,  true);
    }

    // 5. posbar.bmp (307x10)
    {
        skin->posbarBmp = juce::Image (juce::Image::ARGB, 307, 10, true, juce::SoftwareImageType());
        juce::Graphics g (skin->posbarBmp);
        drawBevelBox (g, { 0, 0, 248, 10 }, kLcdBg, kBevelHi, kBevelLo, true);
        g.setColour (kDimText.withAlpha (0.5f));
        g.fillRect (4, 4, 240, 2);

        drawBevelBox (g, { 248, 0, 29, 10 }, kPanel, kBevelHi, kBevelLo, false);
        g.setColour (kCyan);
        g.fillRect (252, 4, 21, 2);

        drawBevelBox (g, { 278, 0, 29, 10 }, kTitleAct, kBevelHi, kBevelLo, true);
        g.setColour (kPink);
        g.fillRect (282, 4, 21, 2);
    }

    // 6. volume.bmp (68x433) & balance.bmp (68x433)
    {
        skin->volumeBmp = juce::Image (juce::Image::ARGB, 68, 433, true, juce::SoftwareImageType());
        juce::Graphics g (skin->volumeBmp);
        for (int f = 0; f < 28; ++f)
        {
            const int y = f * 15;
            drawBevelBox (g, { 0, y, 68, 13 }, kLcdBg, kBevelHi, kBevelLo, true);
            const float ratio = (float) f / 27.0f;
            const juce::Colour barCol = kCyan.interpolatedWith (kPink, ratio);
            const int fillW = (int) std::round (ratio * 62.0f);
            g.setColour (barCol);
            g.fillRect (3, y + 4, fillW, 5);
        }
        drawBevelBox (g, { 0,  422, 14, 11 }, kPink,  kBevelHi, kBevelLo, true);
        drawBevelBox (g, { 15, 422, 14, 11 }, kPanel, kBevelHi, kBevelLo, false);
        g.setColour (kCyan);
        g.fillRect (21, 424, 2, 7);
        g.fillRect (6,  424, 2, 7);

        skin->balanceBmp = skin->volumeBmp.createCopy();
    }

    // 7. monoster.bmp (58x24)
    {
        skin->monosterBmp = juce::Image (juce::Image::ARGB, 58, 24, true, juce::SoftwareImageType());
        juce::Graphics g (skin->monosterBmp);
        g.setFont (PinkXP::getNoteFont (7.5f, juce::Font::bold));
        // Stereo active (0,0) / inactive (0,12)
        g.setColour (kBody); g.fillAll();
        g.setColour (kGreen);   g.drawText ("STEREO", 0,  0, 29, 12, juce::Justification::centred, false);
        g.setColour (kDimText); g.drawText ("STEREO", 0, 12, 29, 12, juce::Justification::centred, false);
        // Mono active (29,0) / inactive (29,12)
        g.setColour (kGreen);   g.drawText ("MONO", 29,  0, 27, 12, juce::Justification::centred, false);
        g.setColour (kDimText); g.drawText ("MONO", 29, 12, 27, 12, juce::Justification::centred, false);
    }

    // 8. playpaus.bmp (42x9)
    {
        skin->playpausBmp = juce::Image (juce::Image::ARGB, 42, 9, true, juce::SoftwareImageType());
        juce::Graphics g (skin->playpausBmp);
        g.fillAll (kLcdBg);
        // Play (0,0)
        g.setColour (kGreen);
        juce::Path playTri; playTri.addTriangle (2.0f, 1.0f, 2.0f, 8.0f, 8.0f, 4.5f);
        g.fillPath (playTri);
        // Pause (9,0)
        g.setColour (kCyan);
        g.fillRect (11, 1, 2, 7);
        g.fillRect (14, 1, 2, 7);
        // Stop (18,0)
        g.setColour (kPink);
        g.fillRect (20, 2, 5, 5);
    }

    // 9. numbers.bmp (108x13 with built-in minus)
    {
        skin->numbersBmp = juce::Image (juce::Image::ARGB, 108, 13, true, juce::SoftwareImageType());
        skin->hasNumbersMinus = true;
        juce::Graphics g (skin->numbersBmp);
        g.fillAll (kLcdBg);
        const auto dimSeg = kCyan.withAlpha (0.12f);
        for (int d = 0; d < 10; ++d)
            drawSevenSegDigit (g, d * 9, 0, d, kCyan, dimSeg);
        // Blank at 90, Minus at 99
        g.setColour (kCyan);
        g.fillRect (101, 6, 5, 1);
    }

    // 10. text.bmp (155x18 — 5x6 crisp pixel bitmap font)
    {
        skin->textBmp = juce::Image (juce::Image::ARGB, 155, 18, true, juce::SoftwareImageType());
        juce::Graphics g (skin->textBmp);
        g.fillAll (kLcdBg);
        g.setColour (kGreen);

        auto stamp = [&] (char ch, int col, int row)
        {
            const uint8_t* bits = findTinyGlyph (ch);
            if (bits == nullptr)
                return;
            const int ox = col * 5;
            const int oy = row * 6;
            for (int r = 0; r < 5; ++r)
                for (int c = 0; c < 4; ++c)
                    if (bits[r] & (1u << (3 - c)))
                        g.fillRect (ox + c, oy + r, 1, 1);
        };

        for (int i = 0; i < 26; ++i)
            stamp ((char) ('A' + i), i, 0);
        stamp ('"', 26, 0);
        stamp ('@', 27, 0);

        for (int i = 0; i < 10; ++i)
            stamp ((char) ('0' + i), i, 1);
        const char row1Extras[] = " :()-'!_+\\/[]^&%.=$#";
        // indices 11..30 map: 11='...', 12=':', 13='(', 14=')', 15='-', 16='\'', 17='!', ...
        for (int i = 0; row1Extras[i] != '\0' && (11 + i) < 31; ++i)
            stamp (row1Extras[i], 11 + i, 1);
        stamp ('?', 3, 2);
        stamp ('*', 4, 2);
    }

    // 11. eqmain.bmp (275x315)
    {
        skin->eqmainBmp = juce::Image (juce::Image::ARGB, 275, 315, true, juce::SoftwareImageType());
        juce::Graphics g (skin->eqmainBmp);

        // Main EQ backdrop (0, 0, 275, 116)
        drawBevelBox (g, { 0, 0, 275, 116 }, kBody, kBevelHi, kBevelLo);
        g.setColour (juce::Colour (0x18000000));
        for (int y = 16; y < 114; y += 2)
            g.fillRect (2, y, 271, 1);

        // Band labels underneath sliders
        g.setColour (kDimText.brighter (0.45f));
        g.setFont (PinkXP::getNoteFont (7.0f, juce::Font::bold));
        g.drawText ("PRE", 16, 102, 24, 10, juce::Justification::centred, false);
        static const char* bandLbls[10] = { "60", "170", "310", "600", "1K", "3K", "6K", "12K", "14K", "16K" };
        for (int i = 0; i < 10; ++i)
            g.drawText (bandLbls[i], 75 + i * 18, 102, 20, 10, juce::Justification::centred, false);
        g.drawText ("+12", 42, 37, 24, 9, juce::Justification::centredRight, false);
        g.drawText ("0dB", 42, 65, 24, 9, juce::Justification::centredRight, false);
        g.drawText ("-12", 42, 93, 24, 9, juce::Justification::centredRight, false);

        // Close button (0, 116/125, 9x9)
        drawBevelBox (g, { 0, 116, 9, 9 }, kPanel, kBevelHi, kBevelLo, false);
        drawBevelBox (g, { 0, 125, 9, 9 }, kPink,  kBevelHi, kBevelLo, true);
        g.setColour (juce::Colours::white);
        for (int p = 0; p < 2; ++p)
            for (int i = 0; i < 5; ++i)
            {
                g.fillRect (2 + i, 118 + p * 9 + i, 1, 1);
                g.fillRect (6 - i, 118 + p * 9 + i, 1, 1);
            }

        // ON / AUTO buttons (y=119)
        auto drawEqBtn = [&] (int x, int y, int w, int h, const char* lbl, bool on, bool down)
        {
            drawBevelBox (g, { x, y, w, h }, down ? kBodyDark : kPanel, kBevelHi, kBevelLo, down);
            g.setColour (on ? kPink : kDimText);
            g.fillRect (x + 2, y + 2, 3, h - 4);
            g.setColour (on ? juce::Colours::white : kDimText.brighter (0.4f));
            g.setFont (PinkXP::getNoteFont (7.5f, juce::Font::bold));
            g.drawText (lbl, x + 5, y, w - 6, h, juce::Justification::centred, false);
        };
        drawEqBtn (10,  119, 25, 12, "ON",   false, false);
        drawEqBtn (128, 119, 25, 12, "ON",   false, true);
        drawEqBtn (69,  119, 25, 12, "ON",   true,  false);
        drawEqBtn (187, 119, 25, 12, "ON",   true,  true);

        drawEqBtn (35,  119, 33, 12, "AUTO", false, false);
        drawEqBtn (153, 119, 33, 12, "AUTO", false, true);
        drawEqBtn (94,  119, 33, 12, "AUTO", true,  false);
        drawEqBtn (212, 119, 33, 12, "AUTO", true,  true);

        // EQ Titlebars (0, 134 active / 0, 149 inactive)
        for (int st = 0; st < 2; ++st)
        {
            const int ty = 134 + st * 15;
            drawBevelBox (g, { 0, ty, 275, 14 }, st == 0 ? kTitleAct : kTitleIn, kBevelHi, kBevelLo);
            g.setColour (st == 0 ? kPink : kDimText);
            for (int r = 0; r < 3; ++r)
            {
                g.fillRect (14, ty + 4 + r * 2, 74, 1);
                g.fillRect (186, ty + 4 + r * 2, 64, 1);
            }
            g.setColour (st == 0 ? juce::Colours::white : kDimText.brighter (0.3f));
            g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
            g.drawText ("EQUALIZER", 92, ty + 1, 90, 12, juce::Justification::centred, false);

            // Bake unpressed shade (=) and close (X) buttons directly onto EQ titlebar
            drawBevelBox (g, { 254, ty + 3, 9, 9 }, kPanel, kBevelHi, kBevelLo, false);
            g.setColour (juce::Colours::white);
            g.fillRect (256, ty + 6, 5, 1);
            g.fillRect (256, ty + 8, 5, 1);

            drawBevelBox (g, { 264, ty + 3, 9, 9 }, kPanel, kBevelHi, kBevelLo, false);
            g.setColour (juce::Colours::white);
            for (int i = 0; i < 5; ++i)
            {
                g.fillRect (266 + i, ty + 5 + i, 1, 1);
                g.fillRect (270 - i, ty + 5 + i, 1, 1);
            }
        }

        // PRESETS button (224, 164 normal / 176 pressed, 44x12)
        for (int p = 0; p < 2; ++p)
        {
            drawBevelBox (g, { 224, 164 + p * 12, 44, 12 }, p ? kTitleAct : kPanel, kBevelHi, kBevelLo, p != 0);
            g.setColour (juce::Colours::white);
            g.setFont (PinkXP::getNoteFont (7.5f, juce::Font::bold));
            g.drawText ("PRESETS", 224, 164 + p * 12, 44, 12, juce::Justification::centred, false);
        }

        // Slider thumbs (0, 164 normal / 176 pressed, 11x11)
        drawBevelBox (g, { 0, 164, 11, 11 }, kPanel, kBevelHi, kBevelLo, false);
        g.setColour (kCyan); g.fillRect (2, 169, 7, 1);
        drawBevelBox (g, { 0, 176, 11, 11 }, kPink,  kBevelHi, kBevelLo, true);
        g.setColour (juce::Colours::white); g.fillRect (2, 181, 7, 1);

        // 28 slider background frames (14x63)
        for (int f = 0; f < 28; ++f)
        {
            const int col = f % 14;
            const int row = f / 14;
            const int sx  = 13 + col * 15;
            const int sy  = (row == 0) ? 164 : 229;
            drawBevelBox (g, { sx, sy, 14, 63 }, kLcdBg, kBevelHi, kBevelLo, true);
            const float ratio = (float) f / 27.0f;
            const auto colBar = kCyan.interpolatedWith (kPink, std::abs (ratio * 2.0f - 1.0f));
            const int fillH = juce::jlimit (2, 57, (int) std::round (ratio * 57.0f));
            g.setColour (colBar.withAlpha (0.8f));
            g.fillRect (sx + 4, sy + 60 - fillH, 6, fillH);
        }

        // Mini EQ graph background (0, 294, 113x19) & preamp line (0, 314, 113x1)
        drawBevelBox (g, { 0, 294, 113, 19 }, kLcdBg, kBevelHi, kBevelLo, true);
        g.setColour (kDimText.withAlpha (0.5f));
        g.fillRect (2, 303, 109, 1);
        g.setColour (kPink);
        g.fillRect (0, 314, 113, 1);
    }

    // 12. pledit.bmp (280x186) & pledit.txt
    {
        skin->pleditBmp = juce::Image (juce::Image::ARGB, 280, 186, true, juce::SoftwareImageType());
        juce::Graphics g (skin->pleditBmp);
        g.fillAll (kBody);

        // Top bars: active y=0, inactive y=21 (seamless horizontal tiling)
        for (int st = 0; st < 2; ++st)
        {
            const int y = st * 21;
            const auto bg = (st == 0) ? kTitleAct : kTitleIn;
            const auto stripe = (st == 0) ? kPink : kDimText;

            auto drawTopStrip = [&] (int x, int w, bool leftEdge, bool rightEdge, bool drawStripes)
            {
                g.setColour (bg);
                g.fillRect (x, y, w, 20);
                g.setColour (kBevelHi);
                g.fillRect (x, y, w, 1);
                if (leftEdge) g.fillRect (x, y, 1, 20);
                g.setColour (kBevelLo);
                g.fillRect (x, y + 19, w, 1);
                if (rightEdge) g.fillRect (x + w - 1, y, 1, 20);
                if (drawStripes)
                {
                    g.setColour (stripe);
                    for (int r = 0; r < 3; ++r)
                        g.fillRect (x + (leftEdge ? 8 : 0), y + 7 + r * 2,
                                    w - (leftEdge ? 8 : 0) - (rightEdge ? 8 : 0), 1);
                }
            };

            drawTopStrip (0,   25, true,  false, true);
            drawTopStrip (26, 100, false, false, false);
            drawTopStrip (127, 25, false, false, true);
            drawTopStrip (153, 25, false, true,  true);

            // Bake unpressed shade (=) at 153+4=157 (-> W-21) & close (X) at 153+14=167 (-> W-11)
            drawBevelBox (g, { 157, y + 3, 9, 9 }, kPanel, kBevelHi, kBevelLo, false);
            g.setColour (juce::Colours::white);
            g.fillRect (159, y + 6, 5, 1);
            g.fillRect (159, y + 8, 5, 1);

            drawBevelBox (g, { 167, y + 3, 9, 9 }, kPanel, kBevelHi, kBevelLo, false);
            g.setColour (juce::Colours::white);
            for (int i = 0; i < 5; ++i)
            {
                g.fillRect (169 + i, y + 5 + i, 1, 1);
                g.fillRect (173 - i, y + 5 + i, 1, 1);
            }

            g.setColour (st == 0 ? juce::Colours::white : kDimText.brighter (0.3f));
            g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
            g.drawText ("PLAYLIST", 26, y + 3, 100, 14, juce::Justification::centred, false);
        }

        // Pressed close (52, 42, 9x9) & shade (62, 42, 9x9) & unshade (150, 42, 9x9) buttons
        drawBevelBox (g, { 52, 42, 9, 9 }, kPink, kBevelHi, kBevelLo, true);
        g.setColour (juce::Colours::white);
        for (int i = 0; i < 5; ++i)
        {
            g.fillRect (54 + i, 44 + i, 1, 1);
            g.fillRect (58 - i, 44 + i, 1, 1);
        }
        drawBevelBox (g, { 62, 42, 9, 9 }, kPink, kBevelHi, kBevelLo, true);
        g.setColour (juce::Colours::white);
        g.fillRect (64, 45, 5, 1);
        g.fillRect (64, 47, 5, 1);
        drawBevelBox (g, { 150, 42, 9, 9 }, kPink, kBevelHi, kBevelLo, true);
        g.setColour (juce::Colours::white);
        g.fillRect (152, 45, 5, 1);
        g.fillRect (152, 47, 5, 1);

        // Playlist Shade Mode bars (h = 14):
        //   Left cap (72, 42, 25, 14), Middle horizontal tile (72, 57, 25, 14),
        //   Right cap active (99, 42, 50, 14) & inactive (99, 57, 50, 14)
        auto drawShadeTile = [&] (int x, int y, int w, juce::Colour bg, bool leftEdge, bool rightEdge)
        {
            g.setColour (bg);
            g.fillRect (x, y, w, 14);
            g.setColour (kBevelHi);
            g.fillRect (x, y, w, 1);
            if (leftEdge) g.fillRect (x, y, 1, 14);
            g.setColour (kBevelLo);
            g.fillRect (x, y + 13, w, 1);
            if (rightEdge) g.fillRect (x + w - 1, y, 1, 14);
        };
        drawShadeTile (72, 42, 25, kTitleAct, true,  false);
        drawShadeTile (72, 57, 25, kTitleAct, false, false);
        for (int st = 0; st < 2; ++st)
        {
            const int sy = (st == 0) ? 42 : 57;
            drawShadeTile (99, sy, 50, (st == 0) ? kTitleAct : kTitleIn, false, true);
            // Width resize grip at +21 (maps to W-29), unshade at +29 (-> W-21), close at +39 (-> W-11)
            g.setColour (kBevelHi);
            g.fillRect (99 + 23, sy + 3, 1, 8);
            g.fillRect (99 + 25, sy + 3, 1, 8);
            drawBevelBox (g, { 99 + 29, sy + 3, 9, 9 }, kPanel, kBevelHi, kBevelLo, false);
            g.setColour (juce::Colours::white);
            g.fillRect (99 + 31, sy + 6, 5, 1);
            g.fillRect (99 + 31, sy + 8, 5, 1);
            drawBevelBox (g, { 99 + 39, sy + 3, 9, 9 }, kPanel, kBevelHi, kBevelLo, false);
            g.setColour (juce::Colours::white);
            for (int i = 0; i < 5; ++i)
            {
                g.fillRect (99 + 41 + i, sy + 5 + i, 1, 1);
                g.fillRect (99 + 45 - i, sy + 5 + i, 1, 1);
            }
        }

        // Left border (0, 42, 12x29) & Right border with scrollbar groove (31, 42, 20x29) — seamless vertical tiling
        g.setColour (kBody);
        g.fillRect (0, 42, 12, 29);
        g.setColour (kBevelHi); g.fillRect (0, 42, 1, 29);
        g.setColour (kBevelLo); g.fillRect (11, 42, 1, 29);

        g.setColour (kBody);
        g.fillRect (31, 42, 20, 29);
        g.setColour (kBevelHi); g.fillRect (31, 42, 1, 29);
        g.setColour (kBevelLo); g.fillRect (50, 42, 1, 29);
        g.setColour (kLcdBg);
        g.fillRect (36, 42, 8, 29);

        // Scrollbar thumb normal (52, 53, 8x18) & pressed (61, 53, 8x18)
        drawBevelBox (g, { 52, 53, 8, 18 }, kPanel, kBevelHi, kBevelLo, false);
        drawBevelBox (g, { 61, 53, 8, 18 }, kPink,  kBevelHi, kBevelLo, true);

        // Seamless Bottom Bar segments (h = 38):
        //   Bottom-left (0, 72, 125x38) — open right edge
        //   Bottom-right (126, 72, 150x38) — open left edge
        //   Bottom horizontal tile (179, 0, 25x38) — open left & right edges for seamless W > 275 tiling
        //   Optional wide center panel (205, 0, 75x38) — open left & right edges for W >= 350
        auto drawBottomStrip = [&] (int x, int y, int w, bool leftEdge, bool rightEdge)
        {
            g.setColour (kBody);
            g.fillRect (x, y, w, 38);
            g.setColour (kBevelHi);
            g.fillRect (x, y, w, 1);
            if (leftEdge) g.fillRect (x, y, 1, 38);
            g.setColour (kBevelLo);
            g.fillRect (x, y + 37, w, 1);
            if (rightEdge) g.fillRect (x + w - 1, y, 1, 38);
        };
        drawBottomStrip (0,   72, 125, true,  false);
        drawBottomStrip (126, 72, 150, false, true);
        drawBottomStrip (179,  0,  25, false, false);
        g.setColour (kBodyDark);
        g.fillRect (179, 12, 25, 14);
        g.setColour (kBevelLo);
        g.fillRect (179, 12, 25, 1);
        g.setColour (kBevelHi);
        g.fillRect (179, 25, 25, 1);

        drawBottomStrip (205,  0,  75, false, false);
        drawBevelBox (g, { 208, 8, 69, 22 }, kLcdBg, kBevelHi, kBevelLo, true);

        // Playlist bottom action buttons artwork (ADD / REM / SEL / MISC / LIST)
        auto drawPlBtn = [&] (int x, int y, int w, int h, const char* txt)
        {
            drawBevelBox (g, { x, y, w, h }, kPanel, kBevelHi, kBevelLo);
            g.setColour (kCyan);
            g.setFont (PinkXP::getNoteFont (7.0f, juce::Font::bold));
            g.drawText (txt, x, y, w, h, juce::Justification::centred, false);
        };
        drawPlBtn (12,  82, 24, 18, "ADD");
        drawPlBtn (41,  82, 24, 18, "REM");
        drawPlBtn (70,  82, 24, 18, "SEL");
        drawPlBtn (99,  82, 24, 18, "MSC");
        drawPlBtn (228, 82, 26, 18, "LST");

        // Classic Winamp 2.x bottom-right: upper total-time LCD + lower 6 mini transport buttons + mini time
        drawBevelBox (g, { 132, 79, 90, 12 }, kLcdBg, kBevelHi, kBevelLo, true);
        // 6 mini transport icons at x=132..185, y=95..105 (matches WinampModule hit-test y=bottomY+24..36)
        for (int i = 0; i < 6; ++i)
        {
            const int bx = 132 + i * 9;
            const int by = 95;
            drawBevelBox (g, { bx, by, 9, 10 }, kPanel, kBevelHi, kBevelLo);
            g.setColour (kCyan);
            const int cx = bx + 4;
            const int cy = by + 5;
            if (i == 0) // Prev |<
            {
                g.fillRect (bx + 2, by + 3, 1, 4);
                juce::Path p; p.addTriangle ((float) (cx - 1), (float) cy, (float) (cx + 3), (float) (cy - 2), (float) (cx + 3), (float) (cy + 2));
                g.fillPath (p);
            }
            else if (i == 1) // Play >
            {
                juce::Path p; p.addTriangle ((float) (cx - 2), (float) (cy - 2), (float) (cx - 2), (float) (cy + 2), (float) (cx + 3), (float) cy);
                g.fillPath (p);
            }
            else if (i == 2) // Pause ||
            {
                g.fillRect (cx - 2, cy - 2, 1, 5);
                g.fillRect (cx + 1, cy - 2, 1, 5);
            }
            else if (i == 3) // Stop []
            {
                g.fillRect (cx - 2, cy - 2, 4, 4);
            }
            else if (i == 4) // Next >|
            {
                juce::Path p; p.addTriangle ((float) (cx - 3), (float) (cy - 2), (float) (cx - 3), (float) (cy + 2), (float) (cx + 1), (float) cy);
                g.fillPath (p);
                g.fillRect (bx + 6, by + 3, 1, 4);
            }
            else if (i == 5) // Eject ^_
            {
                juce::Path p; p.addTriangle ((float) cx, (float) (cy - 2), (float) (cx - 2), (float) (cy + 1), (float) (cx + 2), (float) (cy + 1));
                g.fillPath (p);
                g.fillRect (cx - 2, cy + 2, 5, 1);
            }
        }
        // Mini elapsed time well next to mini transport icons
        drawBevelBox (g, { 189, 95, 33, 10 }, kLcdBg, kBevelHi, kBevelLo, true);

        // Resize corner grip lines
        g.setColour (kBevelHi);
        for (int i = 0; i < 3; ++i)
            g.drawLine ((float) (262 + i * 4), 107.0f, 273.0f, (float) (96 + i * 4), 1.0f);

        skin->pleditColors.normal     = kGreen;
        skin->pleditColors.current    = juce::Colours::white;
        skin->pleditColors.normalBg   = kLcdBg;
        skin->pleditColors.selectedBg = kTitleAct;
    }

    skin->precomputeDerivedFields();
    return skin;
}

void WinampSkin::precomputeDerivedFields()
{
    auto rgbL1 = [] (juce::Colour a, juce::Colour b) noexcept -> int
    {
        return std::abs ((int) a.getRed()   - (int) b.getRed())
             + std::abs ((int) a.getGreen() - (int) b.getGreen())
             + std::abs ((int) a.getBlue()  - (int) b.getBlue());
    };

    // 1) Precompute EQ graph spline 19-row color LUT (eliminates 2,147 getPixelAt() calls/frame!)
    eqSplineColorOff = visColors[1].brighter (0.4f);
    bool eqStripHasContrast = false;
    if (eqmainBmp.isValid() && eqmainBmp.getWidth() >= 116 && eqmainBmp.getHeight() >= 313)
    {
        const auto bg = eqmainBmp.getPixelAt (56, 303);
        for (int r = 0; r < 19; ++r)
        {
            const auto c = eqmainBmp.getPixelAt (115, 294 + r);
            if (c.getAlpha() > 128 && rgbL1 (c, bg) > 24)
            {
                eqStripHasContrast = true;
                break;
            }
        }
    }
    for (int row = 0; row < 19; ++row)
    {
        bool resolved = false;
        if (eqStripHasContrast)
        {
            const auto px = eqmainBmp.getPixelAt (115, 294 + row);
            if (px.getAlpha() > 128)
            {
                eqSplineColorsOn[(size_t) row] = px;
                resolved = true;
            }
        }
        if (! resolved)
        {
            const int visIdx = juce::jlimit (2, 17, 2 + (row * 15) / 18);
            eqSplineColorsOn[(size_t) row] = visColors[(size_t) visIdx];
        }
    }

    // 2) Precompute CJK fallback text foreground color from text.bmp
    textBmpFgColour = juce::Colour (0xFF4CFF88);
    if (textBmp.isValid())
    {
        float bestLum = 0.15f;
        const int w = juce::jmin (textBmp.getWidth(), 80);
        const int h = juce::jmin (textBmp.getHeight(), 12);
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                const auto c = textBmp.getPixelAt (x, y);
                const float lum = c.getPerceivedBrightness();
                if (lum > bestLum)
                {
                    bestLum = lum;
                    textBmpFgColour = c;
                }
            }
        }
    }

    // 3) Precompute baked time-colon flags
    auto checkBakedColon = [&rgbL1] (const juce::Image& sheet, int bgX, int bgY, int cx, int y1, int y2) noexcept -> bool
    {
        if (! sheet.isValid())
            return false;
        const auto b = sheet.getBounds();
        if (! b.contains (bgX, bgY) || ! b.contains (cx, y1) || ! b.contains (cx, y2))
            return false;
        const auto bg = sheet.getPixelAt (bgX, bgY);
        return rgbL1 (sheet.getPixelAt (cx, y1), bg) > 30
            || rgbL1 (sheet.getPixelAt (cx, y2), bg) > 30;
    };
    hasBakedMainShadeColon = checkBakedColon (titlebarBmp, 27 + 135, 29 + 6, 27 + 144, 29 + 6, 29 + 8);
    hasBakedPlTimeColon    = checkBakedColon (pleditBmp,  126 + 74, 72 + 25, 126 + 83, 72 + 24, 72 + 27);

    // 4) Precompute distinct playpaus.bmp work-LED flags
    auto checkDistinctRect = [&rgbL1] (const juce::Image& img, juce::Rectangle<int> region) noexcept -> bool
    {
        if (! img.isValid())
            return false;
        const auto r = region.getIntersection (img.getBounds());
        if (r.isEmpty())
            return false;
        const auto first = img.getPixelAt (r.getX(), r.getY());
        for (int y = r.getY(); y < r.getBottom(); ++y)
            for (int x = r.getX(); x < r.getRight(); ++x)
                if (rgbL1 (img.getPixelAt (x, y), first) > 12)
                    return true;
        return false;
    };
    hasDistinctWorkLedGreen = checkDistinctRect (playpausBmp, { 36, 0, 3, 9 });
    hasDistinctWorkLedRed   = checkDistinctRect (playpausBmp, { 39, 0, 3, 9 });

    // 5) Pre-bake 76x16 mini visualizer dot-grid backdrop (replaces 305 fillRect calls/frame with 1 blit!)
    visBgDotImg = juce::Image (juce::Image::ARGB, 76, 16, true, juce::SoftwareImageType());
    {
        juce::Graphics vg (visBgDotImg);
        vg.fillAll (visColors[0]);
        vg.setColour (visColors[1]);
        for (int y = 1; y < 16; y += 2)
            for (int x = 1; x < 76; x += 2)
                vg.fillRect (x, y, 1, 1);
    }
}

juce::Image WinampSkin::extractMainBitmapOnly (const juce::File& wszFile)
{
    if (! wszFile.existsAsFile())
        return {};
    const juce::int64 fileSz = wszFile.getSize();
    if (fileSz < 22 || fileSz > kMaxWinampArchiveFileBytes)
        return {};
    juce::MemoryBlock mb;
    if (! wszFile.loadFileAsData (mb) || mb.getSize() < 22)
        return {};

    auto extractFromZipBytes = [] (auto&& self, const void* bytes, size_t sz, int depth) -> juce::Image
    {
        if (bytes == nullptr || sz < 22 || depth > 1)
            return {};
        juce::MemoryInputStream memStream (bytes, sz, false);
        juce::ZipFile zip (&memStream, false);
        const int n = zip.getNumEntries();
        if (n <= 0)
            return {};

        auto findByBase = [&zip, n] (const juce::String& targetLower) -> int
        {
            for (int i = 0; i < n; ++i)
            {
                if (const auto* e = zip.getEntry (i))
                {
                    auto name = e->filename.replaceCharacter ('\\', '/');
                    if (name.endsWithChar ('/'))
                        continue;
                    const int slash = name.lastIndexOfChar ('/');
                    const auto base = (slash >= 0 ? name.substring (slash + 1) : name).toLowerCase();
                    if (base == targetLower)
                        return i;
                }
            }
            return -1;
        };

        for (const char* cand : { "main.bmp", "main.png" })
        {
            const int idx = findByBase (cand);
            if (idx >= 0)
            {
                const auto* entry = zip.getEntry (idx);
                if (entry == nullptr || entry->uncompressedSize < 0
                    || entry->uncompressedSize > (juce::int64) kMaxWinampZipEntryBytes)
                    continue;
                const size_t safeScaledSz = (sz > (std::numeric_limits<size_t>::max() / 1000u))
                                                ? std::numeric_limits<size_t>::max()
                                                : (sz * 1000u);
                const size_t entryCap = juce::jmin (kMaxWinampZipEntryBytes,
                                                    juce::jmax<size_t> (2u * 1024u * 1024u, safeScaledSz));
                if (auto s = std::unique_ptr<juce::InputStream> (zip.createStreamForEntry (idx)))
                {
                    juce::MemoryBlock imgMb;
                    if (readStreamBounded (*s, imgMb, entryCap) && imgMb.getSize() > 8)
                    {
                        auto img = decodeSkinImageData (imgMb.getData(), imgMb.getSize());
                        if (img.isValid())
                            return img;
                    }
                }
            }
        }

        if (depth == 0)
        {
            for (int i = 0; i < n; ++i)
            {
                if (const auto* e = zip.getEntry (i))
                {
                    const auto lower = e->filename.toLowerCase();
                    if (! lower.endsWith (".wsz"))
                        continue;
                    if (auto s = std::unique_ptr<juce::InputStream> (zip.createStreamForEntry (i)))
                    {
                        juce::MemoryBlock nested;
                        if (readStreamBounded (*s, nested, 32u * 1024u * 1024u)
                            && nested.getSize() >= 22)
                            return self (self, nested.getData(), nested.getSize(), 1);
                    }
                }
            }
        }
        return {};
    };

    return extractFromZipBytes (extractFromZipBytes, mb.getData(), mb.getSize(), 0);
}

// ============================================================================
// Load .wsz / .zip skin archive
// ============================================================================
std::shared_ptr<WinampSkin> WinampSkin::loadFromMemory (const void* zipBytes,
                                                        size_t sizeBytes,
                                                        const juce::String& displayName,
                                                        const juce::String& sourceId,
                                                        juce::String* errorOut)
{
    if (zipBytes == nullptr || sizeBytes < 22)
    {
        if (errorOut != nullptr) *errorOut = "Skin archive is empty or invalid.";
        return nullptr;
    }

    juce::MemoryInputStream memStream (zipBytes, sizeBytes, false);
    juce::ZipFile zip (&memStream, false);
    const int numEntries = zip.getNumEntries();
    if (numEntries <= 0 || numEntries > 8192)
    {
        if (errorOut != nullptr) *errorOut = "Failed to open .wsz archive (not a valid ZIP).";
        return nullptr;
    }

    uint64_t declaredTotalUncomp = 0;
    for (int i = 0; i < numEntries; ++i)
    {
        if (const auto* e = zip.getEntry (i))
        {
            if (e->uncompressedSize < 0)
            {
                if (errorOut != nullptr) *errorOut = "Corrupted ZIP entry size in .wsz archive.";
                return nullptr;
            }
            declaredTotalUncomp += (uint64_t) e->uncompressedSize;
            if (declaredTotalUncomp > 256ull * 1024ull * 1024ull
                || (declaredTotalUncomp > kMaxWinampSkinTotalBytes
                    && declaredTotalUncomp > (uint64_t) sizeBytes * 1000ull))
            {
                if (errorOut != nullptr) *errorOut = "Rejected .wsz archive exceeding decompression safety limits.";
                return nullptr;
            }
        }
    }

    // Start from built-in default so any missing optional sheets degrade gracefully
    auto skin = createBuiltInDefault();
    skin->skinName = displayName.isNotEmpty() ? displayName : juce::String ("Custom Skin");
    skin->sourceId = sourceId;

    // Index zip entries case-insensitively by normalized basename, preferring shallowest
    // folder depth and skipping macOS resource forks (__MACOSX / ._*) so nested Pling .zip
    // source folders (e.g. src/) never shadow primary root/top-level skin sprites.
    std::unordered_map<std::string, std::pair<int, int>> entryMap; // basename -> (zipIdx, depth)
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        if (auto* entry = zip.getEntry (i))
        {
            if (entry->filename.endsWithChar ('/') || entry->filename.endsWithChar ('\\'))
                continue;
            const auto slashed = entry->filename.replaceCharacter ('\\', '/');
            if (slashed.containsIgnoreCase ("__MACOSX/"))
                continue;
            const auto norm = normalizeSkinEntryName (slashed).toStdString();
            if (norm.empty() || norm.rfind ("._", 0) == 0)
                continue;
            int depth = 0;
            for (int k = 0; k < slashed.length(); ++k)
                if (slashed[k] == '/')
                    ++depth;
            auto it = entryMap.find (norm);
            if (it == entryMap.end() || depth < it->second.second)
                entryMap[norm] = { i, depth };
        }
    }

    size_t totalInflatedBytes = 0;
    auto readEntryBytes = [&] (const char* baseName) -> juce::MemoryBlock
    {
        auto it = entryMap.find (baseName);
        if (it == entryMap.end())
            return {};
        const auto* entry = zip.getEntry (it->second.first);
        if (entry == nullptr
            || entry->uncompressedSize < 0
            || entry->uncompressedSize > (juce::int64) kMaxWinampZipEntryBytes)
            return {};
        std::unique_ptr<juce::InputStream> s (zip.createStreamForEntry (it->second.first));
        if (s == nullptr)
            return {};
        if (totalInflatedBytes >= kMaxWinampSkinTotalBytes)
            return {};
        const size_t safeScaledArchive = (sizeBytes > (std::numeric_limits<size_t>::max() / 1000u))
                                             ? std::numeric_limits<size_t>::max()
                                             : (sizeBytes * 1000u);
        const size_t ratioCap = juce::jmax<size_t> (2u * 1024u * 1024u, safeScaledArchive);
        const size_t remainingBudget = juce::jmin (juce::jmin (kMaxWinampZipEntryBytes, ratioCap),
                                                   kMaxWinampSkinTotalBytes - totalInflatedBytes);
        juce::MemoryBlock mb;
        if (! readStreamBounded (*s, mb, remainingBudget))
            return {};
        totalInflatedBytes += mb.getSize();
        return mb;
    };

    auto loadSheet = [&] (std::initializer_list<const char*> candidates, juce::Image& target) -> bool
    {
        for (const char* name : candidates)
        {
            auto mb = readEntryBytes (name);
            if (mb.getSize() > 0)
            {
                auto img = decodeSkinImageData (mb.getData(), mb.getSize());
                if (img.isValid())
                {
                    target = img;
                    return true;
                }
            }
        }
        return false;
    };

    const bool gotMain = loadSheet ({ "main.bmp", "main.png" }, skin->mainBmp);
    if (! gotMain)
    {
        // Some Pling / community .zip packages wrap a .wsz (or inner .zip) archive inside a .zip container.
        // Safely unwrap the shallowest nested .wsz first, then .zip (depth-limited to 1, <= 32 MB).
        if (! sourceId.contains ("#nested-wsz:"))
        {
            auto findShallowestWithExt = [&entryMap] (const char* ext) -> int
            {
                const size_t extLen = std::strlen (ext);
                int bestIdx = -1;
                int bestDepth = 9999;
                for (const auto& kv : entryMap)
                {
                    if (kv.first.size() > extLen
                        && kv.first.compare (kv.first.size() - extLen, extLen, ext) == 0
                        && kv.second.second < bestDepth)
                    {
                        bestIdx   = kv.second.first;
                        bestDepth = kv.second.second;
                    }
                }
                return bestIdx;
            };

            int bestNestedIdx = findShallowestWithExt (".wsz");
            if (bestNestedIdx < 0)
                bestNestedIdx = findShallowestWithExt (".zip");

            if (bestNestedIdx >= 0)
            {
                if (std::unique_ptr<juce::InputStream> s (zip.createStreamForEntry (bestNestedIdx)); s != nullptr)
                {
                    juce::MemoryBlock nestedMb;
                    if (readStreamBounded (*s, nestedMb, 32u * 1024u * 1024u)
                        && nestedMb.getSize() >= 22)
                        return loadFromMemory (nestedMb.getData(), nestedMb.getSize(),
                                               displayName, sourceId + "#nested-wsz:1", errorOut);
                }
            }
        }
        if (errorOut != nullptr) *errorOut = "Archive does not contain main.bmp (not a Classic Winamp skin).";
        return nullptr;
    }
    skin->hasCustomMain = true;

    loadSheet ({ "titlebar.bmp", "titlebar.png" }, skin->titlebarBmp);
    loadSheet ({ "cbuttons.bmp", "cbuttons.png" }, skin->cbuttonsBmp);
    loadSheet ({ "shufrep.bmp",  "shufrep.png"  }, skin->shufrepBmp);
    loadSheet ({ "posbar.bmp",   "posbar.png"   }, skin->posbarBmp);
    const bool gotVol = loadSheet ({ "volume.bmp", "volume.png" }, skin->volumeBmp);
    const bool gotBal = loadSheet ({ "balance.bmp", "balance.png" }, skin->balanceBmp);
    if (! gotBal && gotVol)
        skin->balanceBmp = skin->volumeBmp; // Winamp 1.x fallback

    loadSheet ({ "monoster.bmp", "monoster.png" }, skin->monosterBmp);
    loadSheet ({ "playpaus.bmp", "playpaus.png" }, skin->playpausBmp);

    if (loadSheet ({ "nums_ex.bmp", "nums_ex.png" }, skin->numbersBmp))
    {
        skin->hasNumbersMinus = (skin->numbersBmp.getWidth() >= 108);
    }
    else if (loadSheet ({ "numbers.bmp", "numbers.png" }, skin->numbersBmp))
    {
        skin->hasNumbersMinus = (skin->numbersBmp.getWidth() >= 108);
    }

    loadSheet ({ "text.bmp",   "text.png"   }, skin->textBmp);
    const bool gotEq = loadSheet ({ "eqmain.bmp", "eqmain.png" }, skin->eqmainBmp);
    skin->hasCustomEq = gotEq && skin->eqmainBmp.getWidth() >= 275 && skin->eqmainBmp.getHeight() >= 116;

    const bool gotPl = loadSheet ({ "pledit.bmp", "pledit.png" }, skin->pleditBmp);
    skin->hasCustomPlaylist = gotPl && skin->pleditBmp.getWidth() >= 275 && skin->pleditBmp.getHeight() >= 110;

    if (auto mb = readEntryBytes ("viscolor.txt"); mb.getSize() > 0)
        skin->visColors = parseVisColorText (decodeWinampTextBlock (mb));

    if (auto mb = readEntryBytes ("pledit.txt"); mb.getSize() > 0)
        skin->pleditColors = parsePleditText (decodeWinampTextBlock (mb));

    if (auto mb = readEntryBytes ("region.txt"); mb.getSize() > 0)
    {
        const auto regText = decodeWinampTextBlock (mb);
        skin->mainRegionPath      = parseRegionSection (regText, "Normal");
        skin->hasMainRegion       = ! skin->mainRegionPath.isEmpty();
        skin->mainShadeRegionPath = parseRegionSection (regText, "WindowShade");
        skin->hasMainShadeRegion  = ! skin->mainShadeRegionPath.isEmpty();
        skin->eqRegionPath        = parseRegionSection (regText, "Equalizer");
        skin->hasEqRegion         = ! skin->eqRegionPath.isEmpty();
        skin->eqShadeRegionPath   = parseRegionSection (regText, "EqualizerWS");
        skin->hasEqShadeRegion    = ! skin->eqShadeRegionPath.isEmpty();
    }

    skin->precomputeDerivedFields();
    return skin;
}

std::shared_ptr<WinampSkin> WinampSkin::loadFromFile (const juce::File& wszFile,
                                                      juce::String* errorOut)
{
    if (! wszFile.existsAsFile())
    {
        if (errorOut != nullptr) *errorOut = "Skin file does not exist.";
        return nullptr;
    }
    const juce::int64 fileSz = wszFile.getSize();
    if (fileSz < 22 || fileSz > kMaxWinampArchiveFileBytes)
    {
        if (errorOut != nullptr) *errorOut = "Skin file size is invalid or exceeds 128 MB limit.";
        return nullptr;
    }

    juce::MemoryBlock mb;
    if (! wszFile.loadFileAsData (mb))
    {
        if (errorOut != nullptr) *errorOut = "Failed to read skin file.";
        return nullptr;
    }

    return loadFromMemory (mb.getData(), mb.getSize(),
                           wszFile.getFileNameWithoutExtension(),
                           wszFile.getFullPathName(),
                           errorOut);
}

} // namespace y2k::winamp
