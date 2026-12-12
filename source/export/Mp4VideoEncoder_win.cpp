#include "source/export/Mp4VideoEncoder.h"

#if JUCE_WINDOWS

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <strmif.h>
#include <codecapi.h>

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
void safeRelease (T*& ptr) noexcept
{
    if (ptr != nullptr)
    {
        ptr->Release();
        ptr = nullptr;
    }
}

juce::String formatHresult (const char* step, HRESULT hr)
{
    return juce::String (step) + " failed (HRESULT 0x" + juce::String::toHexString ((int) hr) + ")";
}

int64_t frameIndexToHns (int64_t frameIdx, int fps) noexcept
{
    return (frameIdx * 10000000LL + (fps / 2)) / juce::jmax (1, fps);
}

int64_t sampleIndexToHns (int64_t sampleIdx, int sampleRate) noexcept
{
    return (sampleIdx * 10000000LL + (sampleRate / 2)) / juce::jmax (1, sampleRate);
}

bool configureSinkWriter (const juce::File& partFile,
                          const Mp4EncoderConfig& cfg,
                          bool enableHardware,
                          IMFSinkWriter*& outWriter,
                          DWORD& outVideoStream,
                          DWORD& outAudioStream,
                          juce::String& outError)
{
    IMFAttributes* attrs = nullptr;
    HRESULT hr = MFCreateAttributes (&attrs, 4);
    if (FAILED (hr))
    {
        outError = formatHresult ("MFCreateAttributes", hr);
        return false;
    }

    attrs->SetGUID (MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
    attrs->SetUINT32 (MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, enableHardware ? TRUE : FALSE);
    attrs->SetUINT32 (MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);

    IMFSinkWriter* writer = nullptr;
    hr = MFCreateSinkWriterFromURL (partFile.getFullPathName().toWideCharPointer(),
                                    nullptr,
                                    attrs,
                                    &writer);
    safeRelease (attrs);
    if (FAILED (hr) || writer == nullptr)
    {
        outError = formatHresult ("MFCreateSinkWriterFromURL", hr);
        return false;
    }

    // 1) Configure H.264 High Profile BT.709 video output stream
    DWORD videoIdx = 0;
    {
        IMFMediaType* outType = nullptr;
        hr = MFCreateMediaType (&outType);
        if (SUCCEEDED (hr))
        {
            outType->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
            outType->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_H264);
            outType->SetUINT32 (MF_MT_AVG_BITRATE, cfg.videoBitrateBps);
            outType->SetUINT32 (MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            outType->SetUINT32 (MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
            // H.264 Level selection: 4.2 (<=1080p@60), 5.1 (1080p@120 / 2K@30-60 / 4K@30), 5.2 (2K@120 & 4K@60)
            const int64_t pixelsPerFrame = static_cast<int64_t> (cfg.width) * static_cast<int64_t> (cfg.height);
            const int64_t pixelsPerSec   = pixelsPerFrame * static_cast<int64_t> (cfg.fps);
            UINT32 h264Level = 42u;
            if (pixelsPerFrame > 2228224LL && cfg.fps > 30)
                h264Level = (pixelsPerSec > 250000000LL) ? 52u : 51u;
            else if (pixelsPerFrame > 2228224LL || cfg.fps > 60)
                h264Level = 51u;
            outType->SetUINT32 (MF_MT_MPEG2_LEVEL, h264Level);
            MFSetAttributeSize (outType, MF_MT_FRAME_SIZE, (UINT32) cfg.width, (UINT32) cfg.height);
            MFSetAttributeRatio (outType, MF_MT_FRAME_RATE, (UINT32) cfg.fps, 1u);
            MFSetAttributeRatio (outType, MF_MT_PIXEL_ASPECT_RATIO, 1u, 1u);
            outType->SetUINT32 (MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
            outType->SetUINT32 (MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
            outType->SetUINT32 (MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
            outType->SetUINT32 (MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
            hr = writer->AddStream (outType, &videoIdx);
        }
        safeRelease (outType);
        if (FAILED (hr))
        {
            outError = formatHresult ("AddStream(H264)", hr);
            safeRelease (writer);
            return false;
        }
    }

    // 2) Configure NV12 BT.709 video input type
    {
        IMFMediaType* inType = nullptr;
        hr = MFCreateMediaType (&inType);
        if (SUCCEEDED (hr))
        {
            inType->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
            inType->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_NV12);
            inType->SetUINT32 (MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            inType->SetUINT32 (MF_MT_DEFAULT_STRIDE, (UINT32) cfg.width);
            MFSetAttributeSize (inType, MF_MT_FRAME_SIZE, (UINT32) cfg.width, (UINT32) cfg.height);
            MFSetAttributeRatio (inType, MF_MT_FRAME_RATE, (UINT32) cfg.fps, 1u);
            MFSetAttributeRatio (inType, MF_MT_PIXEL_ASPECT_RATIO, 1u, 1u);
            inType->SetUINT32 (MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
            inType->SetUINT32 (MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
            inType->SetUINT32 (MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
            inType->SetUINT32 (MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
            hr = writer->SetInputMediaType (videoIdx, inType, nullptr);
        }
        safeRelease (inType);
        if (FAILED (hr))
        {
            outError = formatHresult ("SetInputMediaType(NV12)", hr);
            safeRelease (writer);
            return false;
        }
    }

    // 2b) Best-effort high-sharpness ICodecAPI tuning (quality=90, quality-vs-speed=75; non-fatal fallback)
    {
        ICodecAPI* codecApi = nullptr;
        if (SUCCEEDED (writer->GetServiceForStream (videoIdx, GUID_NULL, IID_PPV_ARGS (&codecApi))) && codecApi != nullptr)
        {
            VARIANT vQuality {};
            vQuality.vt    = VT_UI4;
            vQuality.ulVal = 90u;
            codecApi->SetValue (&CODECAPI_AVEncCommonQuality, &vQuality);

            VARIANT vQvs {};
            vQvs.vt    = VT_UI4;
            vQvs.ulVal = 75u;
            codecApi->SetValue (&CODECAPI_AVEncCommonQualityVsSpeed, &vQvs);

            VARIANT vRate {};
            vRate.vt    = VT_UI4;
            vRate.ulVal = cfg.videoBitrateBps;
            codecApi->SetValue (&CODECAPI_AVEncCommonMeanBitRate, &vRate);
        }
        safeRelease (codecApi);
    }

    // 3) Configure AAC stereo audio output stream (Windows MF AAC accepts 12000/16000/20000/24000 B/s)
    DWORD audioIdx = 0;
    {
        const UINT32 avgBytesPerSec = (cfg.audioBitrateBps >= 192000u) ? 24000u
                                    : (cfg.audioBitrateBps >= 160000u) ? 20000u
                                                                       : 16000u;
        IMFMediaType* outAudio = nullptr;
        hr = MFCreateMediaType (&outAudio);
        if (SUCCEEDED (hr))
        {
            outAudio->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            outAudio->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_AAC);
            outAudio->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16u);
            outAudio->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) cfg.sampleRate);
            outAudio->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, (UINT32) cfg.numChannels);
            outAudio->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, avgBytesPerSec);
            outAudio->SetUINT32 (MF_MT_AAC_PAYLOAD_TYPE, 0u); // Raw AAC frames for MP4 container
            outAudio->SetUINT32 (MF_MT_AAC_AUDIO_PROFILE_LEVEL_INDICATION, 0x29u);
            hr = writer->AddStream (outAudio, &audioIdx);
        }
        safeRelease (outAudio);
        if (FAILED (hr))
        {
            outError = formatHresult ("AddStream(AAC)", hr);
            safeRelease (writer);
            return false;
        }
    }

    // 4) Configure 16-bit stereo PCM audio input type
    {
        const UINT32 blockAlign = (UINT32) (cfg.numChannels * 2);
        IMFMediaType* inAudio = nullptr;
        hr = MFCreateMediaType (&inAudio);
        if (SUCCEEDED (hr))
        {
            inAudio->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            inAudio->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
            inAudio->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16u);
            inAudio->SetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32) cfg.sampleRate);
            inAudio->SetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, (UINT32) cfg.numChannels);
            inAudio->SetUINT32 (MF_MT_AUDIO_BLOCK_ALIGNMENT, blockAlign);
            inAudio->SetUINT32 (MF_MT_AUDIO_AVG_BYTES_PER_SECOND, (UINT32) cfg.sampleRate * blockAlign);
            hr = writer->SetInputMediaType (audioIdx, inAudio, nullptr);
        }
        safeRelease (inAudio);
        if (FAILED (hr))
        {
            outError = formatHresult ("SetInputMediaType(PCM)", hr);
            safeRelease (writer);
            return false;
        }
    }

    hr = writer->BeginWriting();
    if (FAILED (hr))
    {
        outError = formatHresult ("BeginWriting", hr);
        safeRelease (writer);
        return false;
    }

    outWriter      = writer;
    outVideoStream = videoIdx;
    outAudioStream = audioIdx;
    return true;
}

} // namespace

struct Mp4VideoEncoder::Impl
{
    Mp4EncoderConfig config;
    juce::File       partFile;
    IMFSinkWriter*   sinkWriter      = nullptr;
    DWORD            videoStreamIdx  = 0;
    DWORD            audioStreamIdx  = 0;
    bool             comInitialized  = false;
    bool             mfStarted       = false;
    bool             openFlag        = false;
    bool             usedHardware    = false;
    juce::String     lastError;

    void shutdownComAndMf() noexcept
    {
        safeRelease (sinkWriter);
        if (mfStarted)
        {
            MFShutdown();
            mfStarted = false;
        }
        if (comInitialized)
        {
            CoUninitialize();
            comInitialized = false;
        }
        openFlag = false;
    }
};

Mp4VideoEncoder::Mp4VideoEncoder()
    : impl_ (std::make_unique<Impl>())
{
}

Mp4VideoEncoder::~Mp4VideoEncoder()
{
    if (impl_ != nullptr && impl_->openFlag)
        abort();
}

bool Mp4VideoEncoder::open (const Mp4EncoderConfig& config)
{
    if (impl_->openFlag)
        abort();

    impl_->config = config;
    impl_->lastError.clear();
    impl_->usedHardware = false;

    if (config.width <= 0 || config.height <= 0 || (config.width & 1) != 0 || (config.height & 1) != 0)
    {
        impl_->lastError = "Video dimensions must be positive even integers.";
        return false;
    }
    if (config.fps != 30 && config.fps != 60 && config.fps != 120)
    {
        impl_->lastError = "FPS must be 30, 60, or 120.";
        return false;
    }
    if (config.sampleRate != 44100 && config.sampleRate != 48000)
    {
        impl_->lastError = "MP4 AAC sample rate must be 44100 or 48000 Hz.";
        return false;
    }
    if (config.outputFile == juce::File {} || config.outputFile.isDirectory())
    {
        impl_->lastError = "Output file path is empty or is a directory.";
        return false;
    }

    config.outputFile.getParentDirectory().createDirectory();
    impl_->partFile = juce::File (config.outputFile.getFullPathName() + ".y2kpart");
    if (impl_->partFile.isDirectory())
    {
        impl_->lastError = "Temporary export path is blocked by an existing directory.";
        return false;
    }
    if (impl_->partFile.existsAsFile())
        impl_->partFile.deleteFile();

    const HRESULT hrCom = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED (hrCom))
        impl_->comInitialized = true;
    else if (hrCom != RPC_E_CHANGED_MODE)
    {
        impl_->lastError = formatHresult ("CoInitializeEx", hrCom);
        return false;
    }

    const HRESULT hrMf = MFStartup (MF_VERSION, MFSTARTUP_NOSOCKET);
    if (FAILED (hrMf))
    {
        impl_->lastError = formatHresult ("MFStartup", hrMf);
        impl_->shutdownComAndMf();
        return false;
    }
    impl_->mfStarted = true;

    // Try hardware MFT first, then gracefully fall back to software H.264 MFT (headless/VM/RDP safe).
    juce::String hwErr;
    if (configureSinkWriter (impl_->partFile, config, /*enableHardware=*/true,
                             impl_->sinkWriter, impl_->videoStreamIdx, impl_->audioStreamIdx, hwErr))
    {
        impl_->usedHardware = true;
        impl_->openFlag = true;
        return true;
    }

    if (impl_->partFile.existsAsFile())
        impl_->partFile.deleteFile();

    juce::String swErr;
    if (configureSinkWriter (impl_->partFile, config, /*enableHardware=*/false,
                             impl_->sinkWriter, impl_->videoStreamIdx, impl_->audioStreamIdx, swErr))
    {
        impl_->usedHardware = false;
        impl_->openFlag = true;
        return true;
    }

    impl_->lastError = "Hardware MFT (" + hwErr + "); Software MFT (" + swErr + ")";
    if (impl_->partFile.existsAsFile())
        impl_->partFile.deleteFile();
    impl_->shutdownComAndMf();
    return false;
}

bool Mp4VideoEncoder::writeVideoFrameNv12 (const uint8_t* nv12Data,
                                           size_t nv12SizeBytes,
                                           int64_t frameIndex)
{
    if (! impl_->openFlag || impl_->sinkWriter == nullptr || nv12Data == nullptr)
        return false;

    const int w = impl_->config.width;
    const int h = impl_->config.height;
    const size_t expected = static_cast<size_t> (w) * static_cast<size_t> (h) * 3u / 2u;
    if (nv12SizeBytes < expected)
    {
        impl_->lastError = "NV12 frame buffer smaller than expected.";
        return false;
    }

    // Use MFCreate2DMediaBuffer + IMF2DBuffer::Lock2D so non-16-aligned widths (e.g. 1080px in 9:16 / 1:1)
    // ALWAYS supply exact row pitch to hardware & software H.264 MFTs with ZERO diagonal stride shear!
    IMFMediaBuffer* buf = nullptr;
    HRESULT hr = MFCreate2DMediaBuffer (static_cast<DWORD> (w),
                                        static_cast<DWORD> (h),
                                        MFVideoFormat_NV12.Data1,
                                        FALSE,
                                        &buf);
    if (SUCCEEDED (hr) && buf != nullptr)
    {
        IMF2DBuffer* buf2d = nullptr;
        hr = buf->QueryInterface (__uuidof (IMF2DBuffer), reinterpret_cast<void**> (&buf2d));
        if (SUCCEEDED (hr) && buf2d != nullptr)
        {
            BYTE* scan0 = nullptr;
            LONG  pitch = 0;
            hr = buf2d->Lock2D (&scan0, &pitch);
            if (SUCCEEDED (hr) && scan0 != nullptr)
            {
                const int absPitch = std::abs ((int) pitch);
                for (int y = 0; y < h; ++y)
                    std::memcpy (scan0 + static_cast<size_t> (y) * static_cast<size_t> (absPitch),
                                 nv12Data + static_cast<size_t> (y) * static_cast<size_t> (w),
                                 static_cast<size_t> (w));

                const uint8_t* uvSrc = nv12Data + static_cast<size_t> (w) * static_cast<size_t> (h);
                BYTE* uvDst = scan0 + static_cast<size_t> (h) * static_cast<size_t> (absPitch);
                for (int y = 0; y < h / 2; ++y)
                    std::memcpy (uvDst + static_cast<size_t> (y) * static_cast<size_t> (absPitch),
                                 uvSrc + static_cast<size_t> (y) * static_cast<size_t> (w),
                                 static_cast<size_t> (w));

                buf2d->Unlock2D();
                buf->SetCurrentLength (static_cast<DWORD> (static_cast<size_t> (absPitch) * static_cast<size_t> (h + h / 2)));
            }
            safeRelease (buf2d);
        }
        if (FAILED (hr))
        {
            safeRelease (buf);
            impl_->lastError = formatHresult ("IMF2DBuffer::Lock2D(NV12)", hr);
            return false;
        }
    }
    else
    {
        hr = MFCreateMemoryBuffer (static_cast<DWORD> (expected), &buf);
        if (FAILED (hr) || buf == nullptr)
        {
            impl_->lastError = formatHresult ("MFCreateMemoryBuffer(video)", hr);
            return false;
        }
        BYTE* dst = nullptr;
        hr = buf->Lock (&dst, nullptr, nullptr);
        if (SUCCEEDED (hr) && dst != nullptr)
        {
            std::memcpy (dst, nv12Data, expected);
            buf->Unlock();
            buf->SetCurrentLength (static_cast<DWORD> (expected));
        }
        else
        {
            safeRelease (buf);
            impl_->lastError = formatHresult ("IMFMediaBuffer::Lock(video)", hr);
            return false;
        }
    }

    IMFSample* sample = nullptr;
    hr = MFCreateSample (&sample);
    if (SUCCEEDED (hr) && sample != nullptr)
    {
        sample->AddBuffer (buf);
        const int64_t t0 = frameIndexToHns (frameIndex, impl_->config.fps);
        const int64_t t1 = frameIndexToHns (frameIndex + 1, impl_->config.fps);
        sample->SetSampleTime (t0);
        sample->SetSampleDuration (juce::jmax<int64_t> (1, t1 - t0));
        hr = impl_->sinkWriter->WriteSample (impl_->videoStreamIdx, sample);
    }
    safeRelease (sample);
    safeRelease (buf);

    if (FAILED (hr))
    {
        impl_->lastError = formatHresult ("WriteSample(video)", hr);
        return false;
    }
    return true;
}

bool Mp4VideoEncoder::writeAudioSamplesInt16 (const int16_t* interleavedStereo,
                                              int numFrames,
                                              int64_t startSampleIndex)
{
    if (! impl_->openFlag || impl_->sinkWriter == nullptr || interleavedStereo == nullptr || numFrames <= 0)
        return numFrames == 0;

    const DWORD byteCount = static_cast<DWORD> (numFrames * impl_->config.numChannels * 2);
    IMFMediaBuffer* buf = nullptr;
    HRESULT hr = MFCreateMemoryBuffer (byteCount, &buf);
    if (FAILED (hr) || buf == nullptr)
    {
        impl_->lastError = formatHresult ("MFCreateMemoryBuffer(audio)", hr);
        return false;
    }

    BYTE* dst = nullptr;
    hr = buf->Lock (&dst, nullptr, nullptr);
    if (SUCCEEDED (hr) && dst != nullptr)
    {
        std::memcpy (dst, interleavedStereo, byteCount);
        buf->Unlock();
        buf->SetCurrentLength (byteCount);
    }
    else
    {
        safeRelease (buf);
        impl_->lastError = formatHresult ("IMFMediaBuffer::Lock(audio)", hr);
        return false;
    }

    IMFSample* sample = nullptr;
    hr = MFCreateSample (&sample);
    if (SUCCEEDED (hr) && sample != nullptr)
    {
        sample->AddBuffer (buf);
        const int64_t t0 = sampleIndexToHns (startSampleIndex, impl_->config.sampleRate);
        const int64_t t1 = sampleIndexToHns (startSampleIndex + numFrames, impl_->config.sampleRate);
        sample->SetSampleTime (t0);
        sample->SetSampleDuration (juce::jmax<int64_t> (1, t1 - t0));
        hr = impl_->sinkWriter->WriteSample (impl_->audioStreamIdx, sample);
    }
    safeRelease (sample);
    safeRelease (buf);

    if (FAILED (hr))
    {
        impl_->lastError = formatHresult ("WriteSample(audio)", hr);
        return false;
    }
    return true;
}

bool Mp4VideoEncoder::finish()
{
    if (! impl_->openFlag || impl_->sinkWriter == nullptr)
        return false;

    const HRESULT hr = impl_->sinkWriter->Finalize();
    impl_->shutdownComAndMf();

    if (FAILED (hr))
    {
        impl_->lastError = formatHresult ("IMFSinkWriter::Finalize", hr);
        if (impl_->partFile.existsAsFile())
            impl_->partFile.deleteFile();
        return false;
    }

    if (! impl_->partFile.existsAsFile() || impl_->partFile.getSize() <= 0)
    {
        impl_->lastError = "Finalized MP4 temp file is missing or empty.";
        return false;
    }

    if (impl_->config.outputFile.existsAsFile())
        impl_->config.outputFile.deleteFile();

    if (! impl_->partFile.moveFileTo (impl_->config.outputFile))
    {
        impl_->lastError = "Could not move finalized MP4 into destination path.";
        impl_->partFile.deleteFile();
        return false;
    }
    return true;
}

void Mp4VideoEncoder::abort()
{
    impl_->shutdownComAndMf();
    if (impl_->partFile.existsAsFile())
        impl_->partFile.deleteFile();
}

bool Mp4VideoEncoder::isOpen() const noexcept
{
    return impl_ != nullptr && impl_->openFlag;
}

bool Mp4VideoEncoder::usedHardwareEncoder() const noexcept
{
    return impl_ != nullptr && impl_->usedHardware;
}

juce::String Mp4VideoEncoder::getLastError() const
{
    return impl_ != nullptr ? impl_->lastError : juce::String();
}

juce::File Mp4VideoEncoder::getPartFile() const
{
    return impl_ != nullptr ? impl_->partFile : juce::File {};
}

// ============================================================================
// Native Windows Media Foundation MP4 Probe & Frame Decoder (for CTest & QA)
// ============================================================================
ProbedMp4Info probeAndDecodeMp4File (const juce::File& mp4File, double midTargetSec)
{
    ProbedMp4Info info;
    if (! mp4File.existsAsFile())
    {
        info.error = "MP4 file does not exist.";
        return info;
    }

    const HRESULT hrCom = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    const bool didCom = SUCCEEDED (hrCom);
    const HRESULT hrMf = MFStartup (MF_VERSION, MFSTARTUP_NOSOCKET);
    if (FAILED (hrMf))
    {
        info.error = formatHresult ("MFStartup(probe)", hrMf);
        if (didCom) CoUninitialize();
        return info;
    }

    IMFAttributes* attrs = nullptr;
    MFCreateAttributes (&attrs, 2);
    if (attrs != nullptr)
        attrs->SetUINT32 (MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

    IMFSourceReader* reader = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL (mp4File.getFullPathName().toWideCharPointer(), attrs, &reader);
    safeRelease (attrs);
    if (FAILED (hr) || reader == nullptr)
    {
        info.error = formatHresult ("MFCreateSourceReaderFromURL", hr);
        MFShutdown();
        if (didCom) CoUninitialize();
        return info;
    }

    // Container duration
    PROPVARIANT varDur;
    PropVariantInit (&varDur);
    if (SUCCEEDED (reader->GetPresentationAttribute (MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &varDur)))
    {
        if (varDur.vt == VT_UI8)
            info.durationSec = static_cast<double> (varDur.uhVal.QuadPart) / 10000000.0;
        else if (varDur.vt == VT_I8)
            info.durationSec = static_cast<double> (varDur.hVal.QuadPart) / 10000000.0;
    }
    PropVariantClear (&varDur);

    // Inspect native video stream
    {
        IMFMediaType* nativeV = nullptr;
        if (SUCCEEDED (reader->GetNativeMediaType (MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &nativeV))
            && nativeV != nullptr)
        {
            info.hasVideo = true;
            GUID sub {};
            if (SUCCEEDED (nativeV->GetGUID (MF_MT_SUBTYPE, &sub)))
                info.isH264 = (sub == MFVideoFormat_H264);

            UINT32 w = 0, h = 0;
            if (SUCCEEDED (MFGetAttributeSize (nativeV, MF_MT_FRAME_SIZE, &w, &h)))
            {
                info.width  = (int) w;
                info.height = (int) h;
            }
            UINT32 fNum = 0, fDen = 1;
            if (SUCCEEDED (MFGetAttributeRatio (nativeV, MF_MT_FRAME_RATE, &fNum, &fDen)) && fDen > 0)
            {
                info.fpsNum = (int) fNum;
                info.fpsDen = (int) fDen;
            }

            UINT32 yuvMat = 0, prim = 0, trans = 0;
            const bool hasMat   = SUCCEEDED (nativeV->GetUINT32 (MF_MT_YUV_MATRIX, &yuvMat)) && yuvMat == MFVideoTransferMatrix_BT709;
            const bool hasPrim  = SUCCEEDED (nativeV->GetUINT32 (MF_MT_VIDEO_PRIMARIES, &prim)) && prim == MFVideoPrimaries_BT709;
            const bool hasTrans = SUCCEEDED (nativeV->GetUINT32 (MF_MT_TRANSFER_FUNCTION, &trans)) && trans == MFVideoTransFunc_709;
            info.bt709Tagged = (hasMat || hasPrim || hasTrans);
            safeRelease (nativeV);
        }
    }

    // Inspect native audio stream
    {
        IMFMediaType* nativeA = nullptr;
        if (SUCCEEDED (reader->GetNativeMediaType (MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &nativeA))
            && nativeA != nullptr)
        {
            info.hasAudio = true;
            GUID sub {};
            if (SUCCEEDED (nativeA->GetGUID (MF_MT_SUBTYPE, &sub)))
                info.isAac = (sub == MFAudioFormat_AAC);
            UINT32 sr = 0, ch = 0;
            if (SUCCEEDED (nativeA->GetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, &sr)))
                info.audioSampleRate = (int) sr;
            if (SUCCEEDED (nativeA->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &ch)))
                info.audioChannels = (int) ch;
            safeRelease (nativeA);
        }
    }

    // Configure RGB32 output for video decoding & PCM output for audio duration measurement
    if (info.hasVideo && info.width > 0 && info.height > 0)
    {
        IMFMediaType* rgbType = nullptr;
        if (SUCCEEDED (MFCreateMediaType (&rgbType)) && rgbType != nullptr)
        {
            rgbType->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Video);
            rgbType->SetGUID (MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            reader->SetCurrentMediaType (MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, rgbType);
            safeRelease (rgbType);
        }

        // Query actual stride of decoded RGB32
        LONG stride = info.width * 4;
        {
            IMFMediaType* curType = nullptr;
            if (SUCCEEDED (reader->GetCurrentMediaType (MF_SOURCE_READER_FIRST_VIDEO_STREAM, &curType)) && curType != nullptr)
            {
                UINT32 s32 = 0;
                if (SUCCEEDED (curType->GetUINT32 (MF_MT_DEFAULT_STRIDE, &s32)))
                    stride = static_cast<LONG> (s32);
                safeRelease (curType);
            }
        }

        auto copyRgb32SampleToImage = [&] (IMFSample* sample) -> juce::Image
        {
            juce::Image out (juce::Image::ARGB, info.width, info.height, true, juce::SoftwareImageType {});
            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED (sample->GetBufferByIndex (0, &buf)) && buf != nullptr)
            {
                IMF2DBuffer* buf2d = nullptr;
                if (SUCCEEDED (buf->QueryInterface (__uuidof (IMF2DBuffer), reinterpret_cast<void**> (&buf2d)))
                    && buf2d != nullptr)
                {
                    BYTE* scan0 = nullptr;
                    LONG  pitch = 0;
                    if (SUCCEEDED (buf2d->Lock2D (&scan0, &pitch)) && scan0 != nullptr)
                    {
                        juce::Image::BitmapData bd (out, juce::Image::BitmapData::writeOnly);
                        for (int y = 0; y < info.height; ++y)
                        {
                            const uint8_t* sp = scan0 + static_cast<ptrdiff_t> (y) * static_cast<ptrdiff_t> (pitch);
                            for (int x = 0; x < info.width; ++x)
                                bd.setPixelColour (x, y, juce::Colour::fromRGB (sp[x * 4 + 2], sp[x * 4 + 1], sp[x * 4 + 0]));
                        }
                        buf2d->Unlock2D();
                        safeRelease (buf2d);
                        safeRelease (buf);
                        return out;
                    }
                    safeRelease (buf2d);
                }
                safeRelease (buf);
            }

            if (SUCCEEDED (sample->ConvertToContiguousBuffer (&buf)) && buf != nullptr)
            {
                BYTE* src = nullptr;
                DWORD curLen = 0;
                if (SUCCEEDED (buf->Lock (&src, nullptr, &curLen)) && src != nullptr)
                {
                    int absStride = std::abs ((int) stride);
                    if (info.height > 0 && curLen >= static_cast<DWORD> (info.width * 4 * info.height)
                        && (curLen % static_cast<DWORD> (info.height)) == 0u)
                    {
                        const int derivedStride = static_cast<int> (curLen / static_cast<DWORD> (info.height));
                        if (derivedStride >= info.width * 4)
                            absStride = derivedStride;
                    }
                    const bool bottomUp = (stride < 0);
                    juce::Image::BitmapData bd (out, juce::Image::BitmapData::writeOnly);
                    for (int y = 0; y < info.height; ++y)
                    {
                        const int srcY = bottomUp ? (info.height - 1 - y) : y;
                        const size_t rowOff = static_cast<size_t> (srcY) * static_cast<size_t> (absStride);
                        if (rowOff + static_cast<size_t> (info.width) * 4u > static_cast<size_t> (curLen))
                            break;
                        const uint8_t* sp = src + rowOff;
                        for (int x = 0; x < info.width; ++x)
                            bd.setPixelColour (x, y, juce::Colour::fromRGB (sp[x * 4 + 2], sp[x * 4 + 1], sp[x * 4 + 0]));
                    }
                    buf->Unlock();
                }
                safeRelease (buf);
            }
            return out;
        };

        const int64_t midTargetHns = static_cast<int64_t> (midTargetSec * 10000000.0);
        int64_t maxVideoEndHns = 0;
        for (;;)
        {
            DWORD streamIdx = 0, flags = 0;
            LONGLONG ts = 0;
            IMFSample* sample = nullptr;
            hr = reader->ReadSample (MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &streamIdx, &flags, &ts, &sample);
            if (FAILED (hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            {
                safeRelease (sample);
                break;
            }
            if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0)
            {
                IMFMediaType* curType = nullptr;
                if (SUCCEEDED (reader->GetCurrentMediaType (MF_SOURCE_READER_FIRST_VIDEO_STREAM, &curType)) && curType != nullptr)
                {
                    UINT32 s32 = 0;
                    if (SUCCEEDED (curType->GetUINT32 (MF_MT_DEFAULT_STRIDE, &s32)))
                        stride = static_cast<LONG> (s32);
                    safeRelease (curType);
                }
            }
            if (sample != nullptr)
            {
                LONGLONG dur = 0;
                sample->GetSampleDuration (&dur);
                maxVideoEndHns = juce::jmax (maxVideoEndHns, ts + dur);
                ++info.decodedVideoFrames;
                if (! info.firstFrame.isValid())
                    info.firstFrame = copyRgb32SampleToImage (sample);
                if (! info.midFrame.isValid() && ts >= midTargetHns)
                    info.midFrame = copyRgb32SampleToImage (sample);
                safeRelease (sample);
            }
        }
        info.videoDurationSec = static_cast<double> (maxVideoEndHns) / 10000000.0;
        if (! info.midFrame.isValid() && info.firstFrame.isValid())
            info.midFrame = info.firstFrame;
    }

    // Measure audio stream end timestamp cleanly
    if (info.hasAudio)
    {
        PROPVARIANT posZero;
        PropVariantInit (&posZero);
        posZero.vt = VT_I8;
        posZero.hVal.QuadPart = 0;
        reader->SetCurrentPosition (GUID_NULL, posZero);
        PropVariantClear (&posZero);

        int64_t maxAudioEndHns = 0;
        for (;;)
        {
            DWORD streamIdx = 0, flags = 0;
            LONGLONG ts = 0;
            IMFSample* sample = nullptr;
            hr = reader->ReadSample (MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &streamIdx, &flags, &ts, &sample);
            if (FAILED (hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
            {
                safeRelease (sample);
                break;
            }
            if (sample != nullptr)
            {
                LONGLONG dur = 0;
                sample->GetSampleDuration (&dur);
                maxAudioEndHns = juce::jmax (maxAudioEndHns, ts + dur);
                safeRelease (sample);
            }
        }
        info.audioDurationSec = static_cast<double> (maxAudioEndHns) / 10000000.0;
    }

    safeRelease (reader);
    MFShutdown();
    if (didCom) CoUninitialize();

    info.valid = info.hasVideo && info.isH264 && info.width > 0 && info.height > 0 && info.decodedVideoFrames > 0;
    return info;
}

} // namespace y2k::video_export

#endif // JUCE_WINDOWS
