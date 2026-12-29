#pragma once

// ============================================================================
// source/export/BackgroundVideoReader.h
//   Native OS video frame decoder (Windows Media Foundation / macOS AVFoundation)
//   + static background image loader & software cover/contain/stretch compositor
//   with optional darkening dim. Zero FFmpeg dependency.
// ============================================================================

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace y2k::video_export
{

enum class BackgroundFit : int
{
    cover   = 0, // Fill entire frame, center-crop overflow
    contain = 1, // Fit inside frame with black letterbox/pillarbox bars
    stretch = 2, // Stretch to exact output frame size
    autoFit = 3  // Aspect-aware: cover when aspect ratio matches (<=15%), contain otherwise (never crops heads!)
};

struct BackgroundVideoInfo
{
    bool   valid       = false;
    int    width       = 0;
    int    height      = 0;
    double fps         = 0.0;
    double durationSec = 0.0;
};

class BackgroundVideoReader
{
public:
    BackgroundVideoReader();
    ~BackgroundVideoReader();

    bool open (const juce::File& file, juce::String& errorOut);
    void close();

    bool                       isOpen() const noexcept;
    const BackgroundVideoInfo& getInfo() const noexcept;

    // Reads the video frame closest to timeSec (seconds) into a SoftwareImageType ARGB image.
    // Fast sequential stepping during full render; seeks automatically on jump or loop wrap.
    bool readFrameAtSeconds (double timeSec, bool loop, juce::Image& outImage);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BackgroundVideoReader)
};

// Loads a static PNG/JPEG/BMP/GIF image into a SoftwareImageType opaque ARGB image.
inline juce::Image loadBackgroundImageFile (const juce::File& file, juce::String& errorOut)
{
    errorOut.clear();
    if (! file.existsAsFile())
    {
        errorOut = "Background image file does not exist: " + file.getFullPathName();
        return {};
    }

    juce::Image raw = juce::ImageFileFormat::loadFrom (file);
    if (! raw.isValid() || raw.getWidth() <= 0 || raw.getHeight() <= 0)
    {
        errorOut = "Unsupported or unreadable background image: " + file.getFileName();
        return {};
    }

    juce::Image sw (juce::Image::ARGB, raw.getWidth(), raw.getHeight(), true, juce::SoftwareImageType {});
    {
        juce::Graphics g (sw);
        g.fillAll (juce::Colours::black);
        g.drawImageAt (raw, 0, 0);
    }
    return sw;
}

// Scales/crops `src` onto `dst` according to `fit`, then applies darkening dim in [0.0, 0.95].
// Both images must use SoftwareImageType (dst is allocated/reused in place).
inline void renderBackgroundOntoFrame (const juce::Image& src,
                                       juce::Image& dst,
                                       int outW,
                                       int outH,
                                       BackgroundFit fit,
                                       float dim01)
{
    if (outW <= 0 || outH <= 0)
        return;

    if (! dst.isValid() || dst.getWidth() != outW || dst.getHeight() != outH
        || dst.getFormat() != juce::Image::ARGB)
    {
        dst = juce::Image (juce::Image::ARGB, outW, outH, true, juce::SoftwareImageType {});
    }

    if (! src.isValid() || src.getWidth() <= 0 || src.getHeight() <= 0)
    {
        dst.clear ({ 0, 0, outW, outH }, juce::Colours::black);
        return;
    }

    const int sw = src.getWidth();
    const int sh = src.getHeight();
    const float clampedDim = juce::jlimit (0.0f, 0.95f, dim01);
    const uint32_t mul256 = static_cast<uint32_t> (std::lround ((1.0f - clampedDim) * 256.0f));

    // Resolve aspect-aware autoFit: cover when aspect ratios align (<=15%), contain otherwise (never crops heads)
    BackgroundFit resolvedFit = fit;
    if (resolvedFit == BackgroundFit::autoFit)
    {
        const double srcAspect = (double) sw / (double) sh;
        const double dstAspect = (double) outW / (double) outH;
        const double diff = std::abs (srcAspect - dstAspect) / juce::jmax (0.01, dstAspect);
        resolvedFit = (diff <= 0.15) ? BackgroundFit::cover : BackgroundFit::contain;
    }

    // Compute source/destination mapping in floating-point space
    float srcX0 = 0.0f, srcY0 = 0.0f, srcW = (float) sw, srcH = (float) sh;
    int   dstX0 = 0, dstY0 = 0, dstW = outW, dstH = outH;

    if (resolvedFit == BackgroundFit::cover)
    {
        const double srcAspect = (double) sw / (double) sh;
        const double dstAspect = (double) outW / (double) outH;
        if (srcAspect > dstAspect)
        {
            srcW  = (float) (sh * dstAspect);
            srcX0 = 0.5f * ((float) sw - srcW);
        }
        else if (srcAspect < dstAspect)
        {
            srcH  = (float) (sw / dstAspect);
            srcY0 = 0.5f * ((float) sh - srcH);
        }
    }
    else if (resolvedFit == BackgroundFit::contain)
    {
        const double scale = juce::jmin ((double) outW / (double) sw, (double) outH / (double) sh);
        dstW  = juce::jmax (1, juce::roundToInt (sw * scale));
        dstH  = juce::jmax (1, juce::roundToInt (sh * scale));
        dstX0 = (outW - dstW) / 2;
        dstY0 = (outH - dstH) / 2;
        if (dstX0 > 0 || dstY0 > 0 || dstW < outW || dstH < outH)
            dst.clear ({ 0, 0, outW, outH }, juce::Colours::black);
    }

    // Fast bilinear / direct software blit + inline dim (single pass, zero extra allocation)
    const juce::Image::BitmapData srcBd (src, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData dstBd (dst, juce::Image::BitmapData::writeOnly);

    const bool fastArgb = (srcBd.pixelFormat == juce::Image::ARGB && srcBd.pixelStride == 4
                           && dstBd.pixelFormat == juce::Image::ARGB && dstBd.pixelStride == 4);

    if (fastArgb)
    {
        const double stepX = (double) srcW / (double) juce::jmax (1, dstW);
        const double stepY = (double) srcH / (double) juce::jmax (1, dstH);

        for (int dy = 0; dy < dstH; ++dy)
        {
            const double syF = (double) srcY0 + ((double) dy + 0.5) * stepY - 0.5;
            const int    sy0 = juce::jlimit (0, sh - 1, (int) std::floor (syF));
            const int    sy1 = juce::jmin (sh - 1, sy0 + 1);
            const uint32_t wy1 = (uint32_t) juce::jlimit (0, 256, juce::roundToInt ((syF - (double) sy0) * 256.0));
            const uint32_t wy0 = 256u - wy1;

            const auto* sRow0 = reinterpret_cast<const juce::PixelARGB*> (srcBd.getLinePointer (sy0));
            const auto* sRow1 = reinterpret_cast<const juce::PixelARGB*> (srcBd.getLinePointer (sy1));
            auto*       dRow  = reinterpret_cast<juce::PixelARGB*> (dstBd.getLinePointer (dstY0 + dy)) + dstX0;

            for (int dx = 0; dx < dstW; ++dx)
            {
                const double sxF = (double) srcX0 + ((double) dx + 0.5) * stepX - 0.5;
                const int    sx0 = juce::jlimit (0, sw - 1, (int) std::floor (sxF));
                const int    sx1 = juce::jmin (sw - 1, sx0 + 1);
                const uint32_t wx1 = (uint32_t) juce::jlimit (0, 256, juce::roundToInt ((sxF - (double) sx0) * 256.0));
                const uint32_t wx0 = 256u - wx1;

                const juce::PixelARGB p00 = sRow0[sx0];
                const juce::PixelARGB p10 = sRow0[sx1];
                const juce::PixelARGB p01 = sRow1[sx0];
                const juce::PixelARGB p11 = sRow1[sx1];

                const uint32_t w00 = (wx0 * wy0) >> 8;
                const uint32_t w10 = (wx1 * wy0) >> 8;
                const uint32_t w01 = (wx0 * wy1) >> 8;
                const uint32_t w11 = 256u - w00 - w10 - w01;

                uint32_t r = (p00.getRed()   * w00 + p10.getRed()   * w10 + p01.getRed()   * w01 + p11.getRed()   * w11 + 128u) >> 8;
                uint32_t g = (p00.getGreen() * w00 + p10.getGreen() * w10 + p01.getGreen() * w01 + p11.getGreen() * w11 + 128u) >> 8;
                uint32_t b = (p00.getBlue()  * w00 + p10.getBlue()  * w10 + p01.getBlue()  * w01 + p11.getBlue()  * w11 + 128u) >> 8;

                if (mul256 < 256u)
                {
                    r = (r * mul256) >> 8;
                    g = (g * mul256) >> 8;
                    b = (b * mul256) >> 8;
                }

                dRow[dx].setARGB (255u, (uint8_t) r, (uint8_t) g, (uint8_t) b);
            }
        }
        return;
    }

    // Fallback for uncommon pixel formats
    juce::Graphics g (dst);
    g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
    g.drawImage (src,
                 dstX0, dstY0, dstW, dstH,
                 juce::roundToInt (srcX0), juce::roundToInt (srcY0),
                 juce::jmax (1, juce::roundToInt (srcW)), juce::jmax (1, juce::roundToInt (srcH)));
    if (clampedDim > 0.001f)
    {
        g.setColour (juce::Colours::black.withAlpha (clampedDim));
        g.fillRect (0, 0, outW, outH);
    }
}

} // namespace y2k::video_export
