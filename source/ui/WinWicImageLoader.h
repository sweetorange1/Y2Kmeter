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

inline juce::Image decodeMemorySafe (const void* data, size_t sizeBytes, int maxDimension = 16384)
{
   #if JUCE_WINDOWS
    if (auto img = decodeMemoryToSoftwareArgb (data, sizeBytes, maxDimension); img.isValid())
        return img;
   #else
    juce::ignoreUnused (maxDimension);
   #endif
    auto img = juce::ImageFileFormat::loadFrom (data, sizeBytes);
    if (! img.isValid())
        return {};
    return juce::SoftwareImageType().convert (img);
}

inline juce::Image decodeFileSafe (const juce::File& file, int maxDimension = 16384)
{
   #if JUCE_WINDOWS
    if (auto img = decodeFileToSoftwareArgb (file, maxDimension); img.isValid())
        return img;
   #else
    juce::ignoreUnused (maxDimension);
   #endif
    auto img = juce::ImageFileFormat::loadFrom (file);
    if (! img.isValid())
        return {};
    return juce::SoftwareImageType().convert (img);
}

} // namespace y2k::winwic
