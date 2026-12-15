#pragma once

// ============================================================================
// source/export/Mp4VideoEncoder.h
//   P08 "WYSIWYG Beat Visual MV Exporter" — Native OS Hardware MP4 Encoder
//   (Windows Media Foundation IMFSinkWriter / macOS AVFoundation AVAssetWriter)
//   + Exact Pure-C++ ITU-R BT.709 (Studio/TV Range) RGB -> NV12 Converter.
//
//   Guarantees:
//     · Zero FFmpeg bundle, zero GPL/LGPL dependency, zero Steam symbols;
//     · Explicit BT.709 color tags (primaries, transfer, matrix, TV 16..235),
//       SAR 1:1, progressive H.264 High Profile + AAC stereo (192 kbps);
//     · Atomic `.y2kpart` temp file -> rename on clean Finish();
//     · Immediate Abort() releases OS handles & deletes `.y2kpart` (< 500ms);
//     · Windows paths use UTF-16 `.toWideCharPointer()` (100% L0-06 safe).
// ============================================================================

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace y2k::video_export
{

enum class VideoExportFormat : int
{
    landscape16x9 = 0, // 16:9 (Bilibili / YouTube / X / Reddit)
    portrait9x16  = 1, // 9:16 (Douyin / TikTok / Shorts / Reels)
    square1x1     = 2  // 1:1  (NetEase Cloud / Instagram / Beatstars)
};

enum class VideoExportResolution : int
{
    p1080 = 0, // FHD: 1920x1080 | 1080x1920 | 1080x1080
    p2k   = 1, // 2K:  2560x1440 | 1440x2560 | 1440x1440
    p4k   = 2  // 4K:  3840x2160 | 2160x3840 | 2160x2160
};

inline juce::Point<int> getFormatResolution (VideoExportFormat fmt,
                                             VideoExportResolution res = VideoExportResolution::p1080) noexcept
{
    int shortEdge = 1080;
    int longEdge  = 1920;
    if (res == VideoExportResolution::p2k)
    {
        shortEdge = 1440;
        longEdge  = 2560;
    }
    else if (res == VideoExportResolution::p4k)
    {
        shortEdge = 2160;
        longEdge  = 3840;
    }

    switch (fmt)
    {
        case VideoExportFormat::portrait9x16:  return { shortEdge, longEdge };
        case VideoExportFormat::square1x1:     return { shortEdge, shortEdge };
        case VideoExportFormat::landscape16x9:
        default:                               return { longEdge,  shortEdge };
    }
}

// H.264 Level 5.2 caps 4K (3840x2160 / 2160x3840) at 60 fps on standard OS MFTs.
inline int sanitizeExportFpsForResolution (int fps, VideoExportResolution res) noexcept
{
    if (res == VideoExportResolution::p4k)
        return (fps == 30) ? 30 : 60;
    return (fps == 120) ? 120 : ((fps == 30) ? 30 : 60);
}

// Generous VBR bitrate scaling so thin Y2K neon traces & pixel fonts stay razor-sharp with zero blockiness.
inline uint32_t recommendedVideoBitrateBps (VideoExportResolution res, int fps) noexcept
{
    const int safeFps = sanitizeExportFpsForResolution (fps, res);
    if (res == VideoExportResolution::p4k)
        return (safeFps >= 60) ? 60000000u : 40000000u;
    if (res == VideoExportResolution::p2k)
        return (safeFps >= 120) ? 52000000u : ((safeFps >= 60) ? 36000000u : 24000000u);
    return (safeFps >= 120) ? 36000000u : ((safeFps >= 60) ? 24000000u : 16000000u);
}

struct Mp4EncoderConfig
{
    juce::File outputFile;
    int        width           = 1920;
    int        height          = 1080;
    int        fps             = 60;
    int        sampleRate      = 48000;
    int        numChannels     = 2;
    uint32_t   videoBitrateBps = 14000000u;
    uint32_t   audioBitrateBps = 192000u;
};

// Atomic temporary output path next to the destination MP4.
// On macOS, AVAssetWriter with AVFileTypeMPEG4 expects an ".mp4" extension,
// so keep ".y2kpart.mp4" rather than trailing ".y2kpart".
inline juce::File makeTempPartFileForMp4 (const juce::File& outputFile)
{
    if (outputFile == juce::File {})
        return {};
   #if JUCE_MAC
    const auto stem = outputFile.getFileNameWithoutExtension();
    const auto base = stem.isNotEmpty() ? stem : juce::String ("export");
    return outputFile.getSiblingFile (base + ".y2kpart.mp4");
   #else
    return juce::File (outputFile.getFullPathName() + ".y2kpart");
   #endif
}

struct YuvPixel
{
    uint8_t y = 16;
    uint8_t u = 128;
    uint8_t v = 128;
};

// Exact ITU-R BT.709 Studio/TV range conversion (Y: 16..235, Cb/Cr: 16..240).
// Fixed-point 16-bit fractional arithmetic -> exact within +/- 1 LSB of IEEE float.
inline YuvPixel convertRgbToBt709Studio (uint8_t r, uint8_t g, uint8_t b) noexcept
{
    // Kr = 0.2126, Kg = 0.7152, Kb = 0.0722
    // Y  =  16 + ( 0.18258588*R + 0.61423059*G + 0.06200706*B)
    // Cb = 128 + (-0.10064373*R - 0.33857195*G + 0.43921569*B)
    // Cr = 128 + ( 0.43921569*R - 0.39894216*G - 0.04027352*B)
    const int ri = static_cast<int> (r);
    const int gi = static_cast<int> (g);
    const int bi = static_cast<int> (b);

    const int y  = 16  + (( 11966 * ri + 40254 * gi +  4064 * bi + 32768) >> 16);
    const int cb = 128 + (( -6596 * ri - 22189 * gi + 28784 * bi + 32768) >> 16);
    const int cr = 128 + (( 28784 * ri - 26145 * gi -  2639 * bi + 32768) >> 16);

    YuvPixel out;
    out.y = static_cast<uint8_t> (std::clamp (y,  16, 235));
    out.u = static_cast<uint8_t> (std::clamp (cb, 16, 240));
    out.v = static_cast<uint8_t> (std::clamp (cr, 16, 240));
    return out;
}

// Converts an opaque SoftwareImageType ARGB/RGB JUCE image (even width & height)
// directly into a contiguous BT.709 Studio-range NV12 buffer (size = w*h*3/2).
inline bool convertSoftwareImageToNv12Bt709 (const juce::Image& src,
                                             std::vector<uint8_t>& outNv12)
{
    if (! src.isValid())
        return false;

    const int w = src.getWidth();
    const int h = src.getHeight();
    if (w <= 0 || h <= 0 || (w & 1) != 0 || (h & 1) != 0)
        return false;

    const size_t yPlaneSize  = static_cast<size_t> (w) * static_cast<size_t> (h);
    const size_t uvPlaneSize = yPlaneSize / 2u;
    outNv12.resize (yPlaneSize + uvPlaneSize);

    uint8_t* yDst  = outNv12.data();
    uint8_t* uvDst = outNv12.data() + yPlaneSize;

    juce::Image::BitmapData bd (src, juce::Image::BitmapData::readOnly);

    const bool isArgb = (bd.pixelFormat == juce::Image::ARGB);
    const bool isRgb  = (bd.pixelFormat == juce::Image::RGB);
    if (! isArgb && ! isRgb)
        return false;

    for (int y = 0; y < h; y += 2)
    {
        const uint8_t* row0 = bd.getLinePointer (y);
        const uint8_t* row1 = bd.getLinePointer (y + 1);
        uint8_t* yOut0 = yDst + static_cast<size_t> (y) * static_cast<size_t> (w);
        uint8_t* yOut1 = yOut0 + static_cast<size_t> (w);
        uint8_t* uvOut = uvDst + static_cast<size_t> (y / 2) * static_cast<size_t> (w);

        for (int x = 0; x < w; x += 2)
        {
            uint8_t r00, g00, b00, r01, g01, b01;
            uint8_t r10, g10, b10, r11, g11, b11;

            if (isArgb)
            {
                const auto* p00 = reinterpret_cast<const juce::PixelARGB*> (row0 + x * bd.pixelStride);
                const auto* p01 = reinterpret_cast<const juce::PixelARGB*> (row0 + (x + 1) * bd.pixelStride);
                const auto* p10 = reinterpret_cast<const juce::PixelARGB*> (row1 + x * bd.pixelStride);
                const auto* p11 = reinterpret_cast<const juce::PixelARGB*> (row1 + (x + 1) * bd.pixelStride);
                r00 = p00->getRed(); g00 = p00->getGreen(); b00 = p00->getBlue();
                r01 = p01->getRed(); g01 = p01->getGreen(); b01 = p01->getBlue();
                r10 = p10->getRed(); g10 = p10->getGreen(); b10 = p10->getBlue();
                r11 = p11->getRed(); g11 = p11->getGreen(); b11 = p11->getBlue();
            }
            else
            {
                const auto* p00 = reinterpret_cast<const juce::PixelRGB*> (row0 + x * bd.pixelStride);
                const auto* p01 = reinterpret_cast<const juce::PixelRGB*> (row0 + (x + 1) * bd.pixelStride);
                const auto* p10 = reinterpret_cast<const juce::PixelRGB*> (row1 + x * bd.pixelStride);
                const auto* p11 = reinterpret_cast<const juce::PixelRGB*> (row1 + (x + 1) * bd.pixelStride);
                r00 = p00->getRed(); g00 = p00->getGreen(); b00 = p00->getBlue();
                r01 = p01->getRed(); g01 = p01->getGreen(); b01 = p01->getBlue();
                r10 = p10->getRed(); g10 = p10->getGreen(); b10 = p10->getBlue();
                r11 = p11->getRed(); g11 = p11->getGreen(); b11 = p11->getBlue();
            }

            const int y00 = 16 + ((11966 * (int) r00 + 40254 * (int) g00 + 4064 * (int) b00 + 32768) >> 16);
            const int y01 = 16 + ((11966 * (int) r01 + 40254 * (int) g01 + 4064 * (int) b01 + 32768) >> 16);
            const int y10 = 16 + ((11966 * (int) r10 + 40254 * (int) g10 + 4064 * (int) b10 + 32768) >> 16);
            const int y11 = 16 + ((11966 * (int) r11 + 40254 * (int) g11 + 4064 * (int) b11 + 32768) >> 16);

            yOut0[x]     = static_cast<uint8_t> (std::clamp (y00, 16, 235));
            yOut0[x + 1] = static_cast<uint8_t> (std::clamp (y01, 16, 235));
            yOut1[x]     = static_cast<uint8_t> (std::clamp (y10, 16, 235));
            yOut1[x + 1] = static_cast<uint8_t> (std::clamp (y11, 16, 235));

            // 2x2 box-averaged chroma for crisp NV12 subsampling
            const int rAvg = ((int) r00 + (int) r01 + (int) r10 + (int) r11 + 2) >> 2;
            const int gAvg = ((int) g00 + (int) g01 + (int) g10 + (int) g11 + 2) >> 2;
            const int bAvg = ((int) b00 + (int) b01 + (int) b10 + (int) b11 + 2) >> 2;

            const int cb = 128 + ((-6596 * rAvg - 22189 * gAvg + 28784 * bAvg + 32768) >> 16);
            const int cr = 128 + ((28784 * rAvg - 26145 * gAvg -  2639 * bAvg + 32768) >> 16);

            uvOut[x]     = static_cast<uint8_t> (std::clamp (cb, 16, 240));
            uvOut[x + 1] = static_cast<uint8_t> (std::clamp (cr, 16, 240));
        }
    }
    return true;
}

class Mp4VideoEncoder
{
public:
    Mp4VideoEncoder();
    ~Mp4VideoEncoder();

    bool open (const Mp4EncoderConfig& config);
    bool writeVideoFrameNv12 (const uint8_t* nv12Data,
                              size_t nv12SizeBytes,
                              int64_t frameIndex);
    bool writeAudioSamplesInt16 (const int16_t* interleavedStereo,
                                 int numFrames,
                                 int64_t startSampleIndex);
    bool finish();
    void abort();

    bool         isOpen() const noexcept;
    bool         usedHardwareEncoder() const noexcept;
    juce::String getLastError() const;
    juce::File   getPartFile() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Mp4VideoEncoder)
};

// Lightweight native MP4 inspection & frame-decode helper for CTest verification
// (Windows Media Foundation IMFSourceReader; returns false on platforms without probe).
struct ProbedMp4Info
{
    bool         valid           = false;
    bool         hasVideo        = false;
    bool         hasAudio        = false;
    bool         isH264          = false;
    bool         isAac           = false;
    int          width           = 0;
    int          height          = 0;
    int          fpsNum          = 0;
    int          fpsDen          = 1;
    int          audioSampleRate = 0;
    int          audioChannels   = 0;
    double       durationSec     = 0.0;
    double       videoDurationSec = 0.0;
    double       audioDurationSec = 0.0;
    int          decodedVideoFrames = 0;
    bool         bt709Tagged     = false;
    juce::Image  firstFrame;
    juce::Image  midFrame;
    juce::String error;
};

ProbedMp4Info probeAndDecodeMp4File (const juce::File& mp4File, double midTargetSec = 0.5);

} // namespace y2k::video_export
