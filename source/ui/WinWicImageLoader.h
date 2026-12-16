#pragma once

// ============================================================================
// WinWicImageLoader.h
//   Pure-CPU Windows WIC image decoder (PNG / JPEG / BMP / GIF / TIFF) that
//   outputs directly into juce::SoftwareImageType, completely avoiding JUCE 8's
//   Direct2D GPU factory initialization (~200ms+ per image) AND obeying the
//   Win32 COM rule:
//     - Reuses a thread-local IWICImagingFactory per calling thread (zero
//       per-image CoCreateInstance churn).
//     - NEVER calls CoUninitialize() on the JUCE MessageManager (UI) thread.
//     - On background worker threads, calls CoUninitialize() ONLY after the
//       thread-local IWICImagingFactory has been Released AND only if this
//       helper originally received S_OK / S_FALSE from CoInitializeEx.
// ============================================================================

#include <JuceHeader.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#if JUCE_WINDOWS
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <wincodec.h>
 #include <objbase.h>
 #include <cstring>
 #include <vector>
#endif

namespace y2k::winwic
{

#if JUCE_WINDOWS
namespace detail
{
    struct ThreadWicState
    {
        IWICImagingFactory* factory     = nullptr;
        bool                shouldUninit = false;
        bool                attempted    = false;

        IWICImagingFactory* getFactory() noexcept
        {
            if (factory != nullptr)
                return factory;
            if (attempted)
                return nullptr;
            attempted = true;

            const bool onMessageThread =
                (juce::MessageManager::getInstanceWithoutCreating() != nullptr
                 && juce::MessageManager::getInstanceWithoutCreating()->isThisTheMessageThread());

            const HRESULT hrInit = ::CoInitializeEx (
                nullptr,
                onMessageThread ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED);

            // Strictly forbid CoUninitialize on the UI/message thread (engineering-lessons §2).
            if (! onMessageThread && (hrInit == S_OK || hrInit == S_FALSE))
                shouldUninit = true;

            if (FAILED (hrInit) && hrInit != RPC_E_CHANGED_MODE)
                return nullptr;

            IWICImagingFactory* created = nullptr;
            const HRESULT hr = ::CoCreateInstance (
                CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS (&created));
            if (SUCCEEDED (hr) && created != nullptr)
                factory = created;
            return factory;
        }

        ~ThreadWicState()
        {
            if (factory != nullptr)
            {
                factory->Release();
                factory = nullptr;
            }
            if (shouldUninit)
            {
                ::CoUninitialize();
                shouldUninit = false;
            }
        }
    };

    inline IWICImagingFactory* getThreadFactory() noexcept
    {
        thread_local ThreadWicState state;
        return state.getFactory();
    }
} // namespace detail

inline juce::Image decodeMemoryToSoftwareArgb (const void* data,
                                               size_t sizeBytes,
                                               int maxDimension = 16384)
{
    if (data == nullptr || sizeBytes < 8 || sizeBytes > 64u * 1024u * 1024u)
        return {};

    auto* factory = detail::getThreadFactory();
    if (factory == nullptr)
        return {};

    IWICStream*            stream    = nullptr;
    IWICBitmapDecoder*     decoder   = nullptr;
    IWICBitmapFrameDecode* frame     = nullptr;
    IWICFormatConverter*   converter = nullptr;
    juce::Image            outImg;

    if (SUCCEEDED (factory->CreateStream (&stream)) && stream != nullptr
        && SUCCEEDED (stream->InitializeFromMemory (
               static_cast<WICInProcPointer> (const_cast<void*> (data)),
               static_cast<DWORD> (sizeBytes)))
        && SUCCEEDED (factory->CreateDecoderFromStream (
               stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder))
        && decoder != nullptr
        && SUCCEEDED (decoder->GetFrame (0, &frame)) && frame != nullptr)
    {
        UINT w = 0, h = 0;
        if (SUCCEEDED (frame->GetSize (&w, &h))
            && w > 0 && h > 0
            && (int) w <= maxDimension && (int) h <= maxDimension
            && (uint64_t) w * (uint64_t) h <= 32ull * 1024ull * 1024ull)
        {
            if (SUCCEEDED (factory->CreateFormatConverter (&converter)) && converter != nullptr
                && SUCCEEDED (converter->Initialize (
                       frame, GUID_WICPixelFormat32bppPBGRA,
                       WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
            {
                const int iw = (int) w;
                const int ih = (int) h;
                outImg = juce::Image (juce::Image::ARGB, iw, ih, true, juce::SoftwareImageType());
                juce::Image::BitmapData dst (outImg, juce::Image::BitmapData::writeOnly);

                const UINT stride = (UINT) (iw * 4);
                if (dst.lineStride == (int) stride)
                {
                    if (FAILED (converter->CopyPixels (nullptr, stride, stride * (UINT) ih, dst.data)))
                        outImg = {};
                }
                else
                {
                    std::vector<uint8_t> tmp ((size_t) stride * (size_t) ih);
                    if (SUCCEEDED (converter->CopyPixels (nullptr, stride, (UINT) tmp.size(), tmp.data())))
                    {
                        for (int y = 0; y < ih; ++y)
                            std::memcpy (dst.getLinePointer (y), tmp.data() + (size_t) y * stride, stride);
                    }
                    else
                    {
                        outImg = {};
                    }
                }
            }
        }
    }

    if (converter != nullptr) converter->Release();
    if (frame     != nullptr) frame->Release();
    if (decoder   != nullptr) decoder->Release();
    if (stream    != nullptr) stream->Release();
    return outImg;
}

inline juce::Image decodeFileToSoftwareArgb (const juce::File& file, int maxDimension = 16384)
{
    if (! file.existsAsFile())
        return {};
    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb) || mb.getSize() < 8)
        return {};
    return decodeMemoryToSoftwareArgb (mb.getData(), mb.getSize(), maxDimension);
}
#endif // JUCE_WINDOWS

namespace detail
{
    // Cross-platform O(1) header dimension/pixel-cap validator (PNG/JPEG/GIF/BMP/WebP).
    // Returns false ONLY when a recognized image format explicitly exceeds maxDimension or 32MP,
    // guaranteeing that image bombs NEVER bypass WIC into unbounded juce::ImageFileFormat::loadFrom().
    inline bool checkImageHeaderWithinLimits (const void* data,
                                              size_t sizeBytes,
                                              int maxDimension) noexcept
    {
        if (data == nullptr || sizeBytes < 10 || sizeBytes > 64u * 1024u * 1024u || maxDimension <= 0)
            return false;

        const auto* b = static_cast<const uint8_t*> (data);
        auto rdBE16 = [b] (size_t o) noexcept -> uint32_t { return ((uint32_t) b[o] << 8) | b[o + 1]; };
        auto rdBE32 = [b] (size_t o) noexcept -> uint32_t
        {
            return ((uint32_t) b[o] << 24) | ((uint32_t) b[o + 1] << 16)
                 | ((uint32_t) b[o + 2] << 8) | b[o + 3];
        };
        auto rdLE16 = [b] (size_t o) noexcept -> uint32_t { return (uint32_t) b[o] | ((uint32_t) b[o + 1] << 8); };
        auto rdLE24 = [b] (size_t o) noexcept -> uint32_t
        {
            return (uint32_t) b[o] | ((uint32_t) b[o + 1] << 8) | ((uint32_t) b[o + 2] << 16);
        };
        auto rdLE32 = [b] (size_t o) noexcept -> uint32_t
        {
            return (uint32_t) b[o] | ((uint32_t) b[o + 1] << 8)
                 | ((uint32_t) b[o + 2] << 16) | ((uint32_t) b[o + 3] << 24);
        };
        auto dimsOk = [maxDimension] (uint32_t w, uint32_t h) noexcept -> bool
        {
            return w >= 1u && h >= 1u
                && w <= (uint32_t) maxDimension && h <= (uint32_t) maxDimension
                && (uint64_t) w * (uint64_t) h <= 32ull * 1024ull * 1024ull;
        };

        // 1) PNG (IHDR)
        static constexpr uint8_t kPngSig[8] = { 0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au };
        if (sizeBytes >= 24 && std::memcmp (b, kPngSig, 8) == 0
            && b[12] == 'I' && b[13] == 'H' && b[14] == 'D' && b[15] == 'R')
            return dimsOk (rdBE32 (16), rdBE32 (20));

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

        // 4) WebP (VP8 / VP8L / VP8X)
        if (sizeBytes >= 30 && std::memcmp (b, "RIFF", 4) == 0 && std::memcmp (b + 8, "WEBP", 4) == 0)
        {
            if (std::memcmp (b + 12, "VP8X", 4) == 0)
                return dimsOk (rdLE24 (24) + 1u, rdLE24 (27) + 1u);
            if (std::memcmp (b + 12, "VP8L", 4) == 0 && b[20] == 0x2Fu)
            {
                const uint32_t bits = rdLE32 (21);
                return dimsOk ((bits & 0x3FFFu) + 1u, ((bits >> 14) & 0x3FFFu) + 1u);
            }
            if (std::memcmp (b + 12, "VP8 ", 4) == 0 && b[23] == 0x9Du && b[24] == 0x01u && b[25] == 0x2Au)
                return dimsOk (rdLE16 (26) & 0x3FFFu, rdLE16 (28) & 0x3FFFu);
        }

        // 5) JPEG (SOF markers bounded to 256 segments)
        if (b[0] == 0xFFu && b[1] == 0xD8u)
        {
            size_t pos = 2;
            for (int seg = 0; seg < 256 && pos + 2 <= sizeBytes; ++seg)
            {
                while (pos < sizeBytes && b[pos] != 0xFFu) ++pos;
                while (pos < sizeBytes && b[pos] == 0xFFu) ++pos;
                if (pos >= sizeBytes) return false;
                const uint8_t marker = b[pos++];
                if (marker == 0xD9u || marker == 0xDAu) break;
                if (marker == 0x01u || (marker >= 0xD0u && marker <= 0xD7u)) continue;
                if (pos + 2 > sizeBytes) return false;
                const uint16_t segLen = (uint16_t) rdBE16 (pos);
                if (segLen < 2u || pos + segLen > sizeBytes) return false;
                const bool isSof = (marker >= 0xC0u && marker <= 0xC3u)
                                || (marker >= 0xC5u && marker <= 0xC7u)
                                || (marker >= 0xC9u && marker <= 0xCBu)
                                || (marker >= 0xCDu && marker <= 0xCFu);
                if (isSof)
                {
                    if (segLen < 7u) return false;
                    return dimsOk (rdBE16 (pos + 5), rdBE16 (pos + 3));
                }
                pos += segLen;
            }
            return false;
        }

        return true;
    }
} // namespace detail

#if JUCE_MAC
// macOS-only ImageIO decoder (implemented in source/ui/MacImageDecode_mac.mm).
// JUCE's ImageFileFormat has no WebP decoder, while the Workshop server serves
// WebP thumbnails/previews; macOS decodes those via the system ImageIO.
juce::Image decodeWithMacImageIO (const void* data, size_t sizeBytes, int maxDimension = 16384) noexcept;
#endif

inline juce::Image decodeMemorySafe (const void* data, size_t sizeBytes, int maxDimension = 16384)
{
    if (! detail::checkImageHeaderWithinLimits (data, sizeBytes, maxDimension))
        return {};
   #if JUCE_WINDOWS
    if (auto img = decodeMemoryToSoftwareArgb (data, sizeBytes, maxDimension); img.isValid())
        return img;
   #elif JUCE_MAC
    {
        const auto* headerBytes = static_cast<const uint8_t*> (data);
        const bool isWebp = (headerBytes != nullptr && sizeBytes >= 12
                             && std::memcmp (headerBytes, "RIFF", 4) == 0
                             && std::memcmp (headerBytes + 8, "WEBP", 4) == 0);
        if (isWebp)
        {
            if (auto img = decodeWithMacImageIO (data, sizeBytes, maxDimension); img.isValid())
                return img;
        }
    }
   #endif
    auto img = juce::ImageFileFormat::loadFrom (data, sizeBytes);
    if (! img.isValid()
        || img.getWidth() > maxDimension || img.getHeight() > maxDimension
        || (uint64_t) img.getWidth() * (uint64_t) img.getHeight() > 32ull * 1024ull * 1024ull)
        return {};
    return juce::SoftwareImageType().convert (img);
}

inline juce::Image decodeFileSafe (const juce::File& file, int maxDimension = 16384)
{
    if (! file.existsAsFile())
        return {};
    const auto sz = file.getSize();
    if (sz < 10 || sz > (juce::int64) (64u * 1024u * 1024u))
        return {};
    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb) || mb.getSize() < 10)
        return {};
    return decodeMemorySafe (mb.getData(), mb.getSize(), maxDimension);
}

} // namespace y2k::winwic
