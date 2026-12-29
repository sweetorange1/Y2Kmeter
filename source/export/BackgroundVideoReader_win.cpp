#include "source/export/BackgroundVideoReader.h"

#if JUCE_WINDOWS

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <propvarutil.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "mf.lib")

#include <cmath>
#include <cstring>

namespace y2k::video_export
{
namespace
{

template <typename T>
void releaseComPtr (T*& ptr) noexcept
{
    if (ptr != nullptr)
    {
        ptr->Release();
        ptr = nullptr;
    }
}

juce::String hrMessage (const char* where, HRESULT hr)
{
    return juce::String (where) + " failed (HRESULT 0x" + juce::String::toHexString ((int) hr) + ")";
}

} // namespace

struct BackgroundVideoReader::Impl
{
    bool                comInitialized  = false;
    bool                mfStarted       = false;
    IMFSourceReader*    reader          = nullptr;
    BackgroundVideoInfo info;
    int                 codedWidth      = 0;
    int                 codedHeight     = 0;
    int                 cropX           = 0;
    int                 cropY           = 0;
    LONG                defaultStride   = 0;
    bool                hasCurrentFrame = false;
    double              currentFrameSec = -1.0;
    juce::Image         currentFrame;

    bool refreshMediaTypeInfo()
    {
        if (reader == nullptr)
            return false;

        IMFMediaType* curType = nullptr;
        if (FAILED (reader->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, &curType))
            || curType == nullptr)
            return false;

        UINT32 w = 0, h = 0;
        if (SUCCEEDED (MFGetAttributeSize (curType, MF_MT_FRAME_SIZE, &w, &h)) && w > 0 && h > 0)
        {
            codedWidth  = (int) w;
            codedHeight = (int) h;
            info.width  = codedWidth;
            info.height = codedHeight;
            cropX       = 0;
            cropY       = 0;
        }

        // Respect display aperture crop (avoids green YUV=0 padding pixels on non-mod-16 widths like 654px)
        MFVideoArea area {};
        UINT32 blobLen = 0;
        if (SUCCEEDED (curType->GetBlob (MF_MT_MINIMUM_DISPLAY_APERTURE,
                                         reinterpret_cast<UINT8*> (&area), sizeof (area), &blobLen))
            && blobLen == sizeof (area) && area.Area.cx > 0 && area.Area.cy > 0)
        {
            const int ax = juce::jlimit (0, juce::jmax (0, codedWidth  - 1), (int) area.OffsetX.value);
            const int ay = juce::jlimit (0, juce::jmax (0, codedHeight - 1), (int) area.OffsetY.value);
            const int aw = juce::jlimit (1, codedWidth  - ax, (int) area.Area.cx);
            const int ah = juce::jlimit (1, codedHeight - ay, (int) area.Area.cy);
            cropX       = ax;
            cropY       = ay;
            info.width  = aw;
            info.height = ah;
        }
        else if (SUCCEEDED (curType->GetBlob (MF_MT_GEOMETRIC_APERTURE,
                                              reinterpret_cast<UINT8*> (&area), sizeof (area), &blobLen))
                 && blobLen == sizeof (area) && area.Area.cx > 0 && area.Area.cy > 0)
        {
            const int ax = juce::jlimit (0, juce::jmax (0, codedWidth  - 1), (int) area.OffsetX.value);
            const int ay = juce::jlimit (0, juce::jmax (0, codedHeight - 1), (int) area.OffsetY.value);
            const int aw = juce::jlimit (1, codedWidth  - ax, (int) area.Area.cx);
            const int ah = juce::jlimit (1, codedHeight - ay, (int) area.Area.cy);
            cropX       = ax;
            cropY       = ay;
            info.width  = aw;
            info.height = ah;
        }

        // Guard against decoder chroma-padding columns on odd/non-mod-4 right/bottom edges
        if ((info.width & 3) != 0 && info.width > 16 && cropX + info.width == codedWidth)
            info.width &= ~3;

        UINT32 fpsNum = 0, fpsDen = 0;
        if (SUCCEEDED (MFGetAttributeRatio (curType, MF_MT_FRAME_RATE, &fpsNum, &fpsDen))
            && fpsNum > 0 && fpsDen > 0)
        {
            info.fps = (double) fpsNum / (double) fpsDen;
        }

        UINT32 rawStride = 0;
        if (SUCCEEDED (curType->GetUINT32 (MF_MT_DEFAULT_STRIDE, &rawStride)))
        {
            defaultStride = static_cast<LONG> (rawStride);
        }
        else
        {
            LONG calcStride = 0;
            if (SUCCEEDED (MFGetStrideForBitmapInfoHeader (MFVideoFormat_RGB32.Data1, (DWORD) codedWidth, &calcStride)))
                defaultStride = calcStride;
            else
                defaultStride = codedWidth * 4;
        }

        releaseComPtr (curType);
        return info.width > 0 && info.height > 0;
    }

    bool copySampleToImage (IMFSample* sample, juce::Image& dst)
    {
        if (sample == nullptr || info.width <= 0 || info.height <= 0 || codedWidth <= 0 || codedHeight <= 0)
            return false;

        IMFMediaBuffer* buf = nullptr;
        if (FAILED (sample->ConvertToContiguousBuffer (&buf)) || buf == nullptr)
            return false;

        BYTE* rawPtr = nullptr;
        DWORD rawLen = 0;
        bool ok = false;

        if (SUCCEEDED (buf->Lock (&rawPtr, nullptr, &rawLen)) && rawPtr != nullptr)
        {
            const int w = info.width;
            const int h = info.height;
            const int absStride = (defaultStride != 0) ? (int) std::abs (defaultStride) : (codedWidth * 4);
            const bool bottomUp = (defaultStride < 0);
            const size_t minRequired = (size_t) absStride * (size_t) codedHeight;

            if (rawLen >= minRequired && absStride >= (cropX + w) * 4)
            {
                if (! dst.isValid() || dst.getWidth() != w || dst.getHeight() != h
                    || dst.getFormat() != juce::Image::ARGB)
                {
                    dst = juce::Image (juce::Image::ARGB, w, h, false, juce::SoftwareImageType {});
                }

                juce::Image::BitmapData bd (dst, juce::Image::BitmapData::writeOnly);
                const size_t rowBytes = (size_t) w * 4u;
                for (int y = 0; y < h; ++y)
                {
                    const int codedRow = cropY + y;
                    const int srcRowIdx = bottomUp ? (codedHeight - 1 - codedRow) : codedRow;
                    const uint8_t* srcRow = rawPtr + (size_t) srcRowIdx * (size_t) absStride + (size_t) cropX * 4u;
                    uint8_t* dstRow = bd.getLinePointer (y);
                    std::memcpy (dstRow, srcRow, rowBytes);
                    // MF RGB32 leaves the top byte undefined/0 -> force opaque alpha = 255
                    for (int x = 0; x < w; ++x)
                        dstRow[x * 4 + 3] = 255u;
                }
                ok = true;
            }
            (void) buf->Unlock();
        }

        releaseComPtr (buf);
        return ok;
    }

    bool seekToSeconds (double sec)
    {
        if (reader == nullptr)
            return false;
        const int64_t hns = juce::jmax<int64_t> (0, static_cast<int64_t> (std::llround (sec * 10000000.0)));
        PROPVARIANT pv;
        ::PropVariantInit (&pv);
        pv.vt            = VT_I8;
        pv.hVal.QuadPart = hns;
        const HRESULT hr = reader->SetCurrentPosition (GUID_NULL, pv);
        ::PropVariantClear (&pv);
        return SUCCEEDED (hr);
    }

    bool decodeNextFrame (double& outSec, juce::Image& outImg, bool& outEof)
    {
        outEof = false;
        if (reader == nullptr)
            return false;

        for (int tries = 0; tries < 64; ++tries)
        {
            DWORD flags = 0;
            LONGLONG tsHns = 0;
            IMFSample* sample = nullptr;
            const HRESULT hr = reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                                   0, nullptr, &flags, &tsHns, &sample);
            if (FAILED (hr))
            {
                releaseComPtr (sample);
                return false;
            }

            if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0)
                refreshMediaTypeInfo();

            if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            {
                releaseComPtr (sample);
                outEof = true;
                return false;
            }

            if (sample != nullptr)
            {
                const bool copied = copySampleToImage (sample, outImg);
                releaseComPtr (sample);
                if (copied)
                {
                    outSec = (double) tsHns * 1e-7;
                    return true;
                }
            }
        }
        return false;
    }
};

BackgroundVideoReader::BackgroundVideoReader()
    : impl_ (std::make_unique<Impl>())
{
}

BackgroundVideoReader::~BackgroundVideoReader()
{
    close();
}

bool BackgroundVideoReader::open (const juce::File& file, juce::String& errorOut)
{
    close();
    errorOut.clear();

    if (! file.existsAsFile())
    {
        errorOut = "Background video file does not exist: " + file.getFullPathName();
        return false;
    }

    const HRESULT hrCom = ::CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED (hrCom))
        impl_->comInitialized = true;
    else if (hrCom != RPC_E_CHANGED_MODE)
    {
        errorOut = hrMessage ("CoInitializeEx", hrCom);
        return false;
    }

    const HRESULT hrMf = ::MFStartup (MF_VERSION, MFSTARTUP_LITE);
    if (FAILED (hrMf))
    {
        close();
        errorOut = hrMessage ("MFStartup", hrMf);
        return false;
    }
    impl_->mfStarted = true;

    IMFAttributes* attrs = nullptr;
    if (SUCCEEDED (MFCreateAttributes (&attrs, 2)) && attrs != nullptr)
    {
        attrs->SetUINT32 (MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        attrs->SetUINT32 (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
    }

    HRESULT hr = MFCreateSourceReaderFromURL (file.getFullPathName().toWideCharPointer(), attrs, &impl_->reader);
    releaseComPtr (attrs);
    if (FAILED (hr) || impl_->reader == nullptr)
    {
        close();
        errorOut = "Could not open background video (" + file.getFileName() + "): " + hrMessage ("MFCreateSourceReaderFromURL", hr);
        return false;
    }

    (void) impl_->reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE);
    hr = impl_->reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    if (FAILED (hr))
    {
        close();
        errorOut = "Background file contains no readable video stream: " + file.getFileName();
        return false;
    }

    IMFMediaType* reqType = nullptr;
    hr = MFCreateMediaType (&reqType);
    if (SUCCEEDED (hr) && reqType != nullptr)
    {
        reqType->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
        reqType->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = impl_->reader->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, reqType);
    }
    releaseComPtr (reqType);

    if (FAILED (hr))
    {
        close();
        errorOut = "Failed to configure RGB32 video decoder for " + file.getFileName() + ": " + hrMessage ("SetCurrentMediaType", hr);
        return false;
    }

    if (! impl_->refreshMediaTypeInfo())
    {
        close();
        errorOut = "Background video has invalid frame dimensions: " + file.getFileName();
        return false;
    }

    // Query duration
    PROPVARIANT durVar;
    ::PropVariantInit (&durVar);
    if (SUCCEEDED (impl_->reader->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &durVar)))
    {
        if (durVar.vt == VT_UI8)
            impl_->info.durationSec = (double) durVar.uhVal.QuadPart * 1e-7;
        else if (durVar.vt == VT_I8)
            impl_->info.durationSec = (double) durVar.hVal.QuadPart * 1e-7;
    }
    ::PropVariantClear (&durVar);

    if (impl_->info.fps <= 0.1 || impl_->info.fps > 240.0)
        impl_->info.fps = 30.0;

    impl_->info.valid = true;
    return true;
}

void BackgroundVideoReader::close()
{
    if (impl_ == nullptr)
        return;

    releaseComPtr (impl_->reader);
    impl_->info            = {};
    impl_->defaultStride   = 0;
    impl_->hasCurrentFrame = false;
    impl_->currentFrameSec = -1.0;
    impl_->currentFrame    = {};

    if (impl_->mfStarted)
    {
        ::MFShutdown();
        impl_->mfStarted = false;
    }
    if (impl_->comInitialized)
    {
        ::CoUninitialize();
        impl_->comInitialized = false;
    }
}

bool BackgroundVideoReader::isOpen() const noexcept
{
    return impl_ != nullptr && impl_->reader != nullptr && impl_->info.valid;
}

const BackgroundVideoInfo& BackgroundVideoReader::getInfo() const noexcept
{
    static const BackgroundVideoInfo kEmpty {};
    return impl_ != nullptr ? impl_->info : kEmpty;
}

bool BackgroundVideoReader::readFrameAtSeconds (double timeSec, bool loop, juce::Image& outImage)
{
    if (! isOpen())
        return false;

    double targetSec = juce::jmax (0.0, timeSec);
    if (impl_->info.durationSec > 0.05)
    {
        if (loop)
        {
            targetSec = std::fmod (targetSec, impl_->info.durationSec);
            if (targetSec < 0.0)
                targetSec += impl_->info.durationSec;
        }
        else
        {
            targetSec = juce::jmin (targetSec, juce::jmax (0.0, impl_->info.durationSec - 0.01));
        }
    }

    const double framePeriod = 1.0 / juce::jmax (1.0, impl_->info.fps);
    const double holdTolerance = framePeriod * 0.55;

    // Fast path: current frame still matches target timestamp (e.g., 24/30fps video on 60fps output)
    if (impl_->hasCurrentFrame
        && targetSec >= impl_->currentFrameSec - 0.01
        && targetSec <= impl_->currentFrameSec + holdTolerance)
    {
        outImage = impl_->currentFrame;
        return outImage.isValid();
    }

    // Seek if jumping backwards (loop wrap / random seek) or jumping far ahead (> 2s)
    const bool needSeek = (! impl_->hasCurrentFrame && targetSec > 0.25)
                       || (impl_->hasCurrentFrame && (targetSec < impl_->currentFrameSec - 0.02
                                                      || targetSec > impl_->currentFrameSec + 2.0));
    if (needSeek)
    {
        impl_->seekToSeconds (targetSec);
        impl_->hasCurrentFrame = false;
        impl_->currentFrameSec = -1.0;
    }

    // Step forward until we reach targetSec
    double decodedSec = impl_->currentFrameSec;
    bool eof = false;
    int steps = 0;
    constexpr int kMaxStepsPerCall = 300;

    while (steps < kMaxStepsPerCall)
    {
        if (impl_->hasCurrentFrame && decodedSec >= targetSec - holdTolerance)
            break;

        juce::Image nextImg;
        double nextSec = 0.0;
        if (! impl_->decodeNextFrame (nextSec, nextImg, eof))
        {
            if (eof && loop && impl_->hasCurrentFrame)
            {
                // Reached EOF near loop boundary; keep last valid frame until next wrap
                break;
            }
            if (eof && loop)
            {
                impl_->seekToSeconds (0.0);
                impl_->hasCurrentFrame = false;
                impl_->currentFrameSec = -1.0;
                if (impl_->decodeNextFrame (nextSec, nextImg, eof))
                {
                    impl_->currentFrame    = std::move (nextImg);
                    impl_->currentFrameSec = nextSec;
                    impl_->hasCurrentFrame = true;
                }
            }
            break;
        }

        impl_->currentFrame    = std::move (nextImg);
        impl_->currentFrameSec = nextSec;
        impl_->hasCurrentFrame = true;
        decodedSec             = nextSec;
        ++steps;
    }

    if (impl_->hasCurrentFrame && impl_->currentFrame.isValid())
    {
        outImage = impl_->currentFrame;
        return true;
    }
    return false;
}

} // namespace y2k::video_export

#endif // JUCE_WINDOWS
