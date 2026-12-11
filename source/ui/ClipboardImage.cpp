#include "source/ui/ClipboardImage.h"

#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::clipboard
{
namespace
{
    void writeLe16 (uint8_t* dst, uint16_t v) noexcept
    {
        dst[0] = static_cast<uint8_t> (v & 0xFFu);
        dst[1] = static_cast<uint8_t> ((v >> 8) & 0xFFu);
    }

    void writeLe32 (uint8_t* dst, uint32_t v) noexcept
    {
        dst[0] = static_cast<uint8_t> (v & 0xFFu);
        dst[1] = static_cast<uint8_t> ((v >> 8) & 0xFFu);
        dst[2] = static_cast<uint8_t> ((v >> 16) & 0xFFu);
        dst[3] = static_cast<uint8_t> ((v >> 24) & 0xFFu);
    }
} // namespace

bool encodeOpaqueDibV3 (const juce::Image& image, std::vector<uint8_t>& outDibBytes)
{
    outDibBytes.clear();
    if (! image.isValid())
        return false;

    const int w = image.getWidth();
    const int h = image.getHeight();
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return false;

    constexpr size_t kHeaderBytes = 40u;
    const size_t pixelBytes = static_cast<size_t> (w) * static_cast<size_t> (h) * 4u;
    outDibBytes.resize (kHeaderBytes + pixelBytes, 0u);

    uint8_t* hdr = outDibBytes.data();
    writeLe32 (hdr + 0,  40u);                            // biSize (BITMAPINFOHEADER)
    writeLe32 (hdr + 4,  static_cast<uint32_t> (w));      // biWidth
    writeLe32 (hdr + 8,  static_cast<uint32_t> (h));      // biHeight (>0 = bottom-up DIB)
    writeLe16 (hdr + 12, 1u);                             // biPlanes
    writeLe16 (hdr + 14, 32u);                            // biBitCount
    writeLe32 (hdr + 16, 0u);                             // biCompression (BI_RGB)
    writeLe32 (hdr + 20, static_cast<uint32_t> (pixelBytes)); // biSizeImage
    writeLe32 (hdr + 24, 3780u);                          // biXPelsPerMeter (~96 DPI)
    writeLe32 (hdr + 28, 3780u);                          // biYPelsPerMeter (~96 DPI)
    writeLe32 (hdr + 32, 0u);                             // biClrUsed
    writeLe32 (hdr + 36, 0u);                             // biClrImportant

    const juce::Image::BitmapData src (image, juce::Image::BitmapData::readOnly);
    uint8_t* dst = outDibBytes.data() + kHeaderBytes;

    // Bottom-up scanline order (row 0 in DIB = bottom row h-1 of image)
    for (int dstRow = 0; dstRow < h; ++dstRow)
    {
        const int srcY = h - 1 - dstRow;
        uint8_t* outRow = dst + static_cast<size_t> (dstRow) * static_cast<size_t> (w) * 4u;
        for (int x = 0; x < w; ++x)
        {
            const juce::Colour c = src.getPixelColour (x, srcY);
            const uint8_t a = c.getAlpha();
            uint8_t r = c.getRed();
            uint8_t g = c.getGreen();
            uint8_t b = c.getBlue();
            if (a < 255u)
            {
                r = static_cast<uint8_t> ((static_cast<uint32_t> (r) * a + 127u) / 255u);
                g = static_cast<uint8_t> ((static_cast<uint32_t> (g) * a + 127u) / 255u);
                b = static_cast<uint8_t> ((static_cast<uint32_t> (b) * a + 127u) / 255u);
            }
            outRow[x * 4 + 0] = b;
            outRow[x * 4 + 1] = g;
            outRow[x * 4 + 2] = r;
            outRow[x * 4 + 3] = 0xFFu;
        }
    }
    return true;
}

bool encodePngBytes (const juce::Image& image, std::vector<uint8_t>& outPngBytes)
{
    outPngBytes.clear();
    if (! image.isValid() || image.getWidth() <= 0 || image.getHeight() <= 0)
        return false;

    juce::MemoryOutputStream mos;
    juce::PNGImageFormat png;
    if (! png.writeImageToStream (image, mos) || mos.getDataSize() == 0)
        return false;

    const auto* bytes = static_cast<const uint8_t*> (mos.getData());
    outPngBytes.assign (bytes, bytes + mos.getDataSize());
    return true;
}

bool copyImageToSystemClipboard (const juce::Image& image, bool allowOsClipboardMutation)
{
    if (! allowOsClipboardMutation || ! image.isValid())
        return false;

   #if JUCE_WINDOWS
    std::vector<uint8_t> dibBytes;
    std::vector<uint8_t> pngBytes;
    if (! encodeOpaqueDibV3 (image, dibBytes))
        return false;
    encodePngBytes (image, pngBytes);

    bool opened = false;
    for (int attempt = 0; attempt < 5; ++attempt)
    {
        if (::OpenClipboard (nullptr) != FALSE)
        {
            opened = true;
            break;
        }
        ::Sleep (10);
    }
    if (! opened)
        return false;

    bool ok = false;
    if (::EmptyClipboard() != FALSE)
    {
        if (HGLOBAL hDib = ::GlobalAlloc (GMEM_MOVEABLE, dibBytes.size()))
        {
            if (void* ptr = ::GlobalLock (hDib))
            {
                std::memcpy (ptr, dibBytes.data(), dibBytes.size());
                ::GlobalUnlock (hDib);
                if (::SetClipboardData (CF_DIB, hDib) != nullptr)
                    ok = true;
                else
                    ::GlobalFree (hDib);
            }
            else
            {
                ::GlobalFree (hDib);
            }
        }

        if (! pngBytes.empty())
        {
            const UINT cfPng = ::RegisterClipboardFormatW (L"PNG");
            if (cfPng != 0u)
            {
                if (HGLOBAL hPng = ::GlobalAlloc (GMEM_MOVEABLE, pngBytes.size()))
                {
                    if (void* ptr = ::GlobalLock (hPng))
                    {
                        std::memcpy (ptr, pngBytes.data(), pngBytes.size());
                        ::GlobalUnlock (hPng);
                        if (::SetClipboardData (cfPng, hPng) == nullptr)
                            ::GlobalFree (hPng);
                    }
                    else
                    {
                        ::GlobalFree (hPng);
                    }
                }
            }
        }
    }

    ::CloseClipboard();
    return ok;
   #elif JUCE_MAC
    std::vector<uint8_t> pngBytes;
    if (! encodePngBytes (image, pngBytes))
        return false;
    return detail::copyPngAndTiffToMacPasteboard (pngBytes.data(), pngBytes.size());
   #else
    return false;
   #endif
}

} // namespace y2k::clipboard
