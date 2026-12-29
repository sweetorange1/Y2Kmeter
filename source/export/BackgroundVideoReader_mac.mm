#define DONT_SET_USING_JUCE_NAMESPACE 1
#include "source/export/BackgroundVideoReader.h"

#if JUCE_MAC

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include <cmath>
#include <cstring>

namespace y2k::video_export
{

struct BackgroundVideoReader::Impl
{
    AVURLAsset*               asset           = nil;
    AVAssetTrack*             videoTrack      = nil;
    AVAssetReader*            reader          = nil;
    AVAssetReaderTrackOutput* output          = nil;
    BackgroundVideoInfo       info;
    bool                      hasCurrentFrame = false;
    double                    currentFrameSec = -1.0;
    juce::Image               currentFrame;

    void releaseReader()
    {
        if (reader != nil)
        {
            [reader cancelReading];
            reader = nil;
        }
        output = nil;
    }

    bool startReaderAtSeconds (double startSec)
    {
        releaseReader();
        if (asset == nil || videoTrack == nil)
            return false;

        NSError* err = nil;
        reader = [[AVAssetReader alloc] initWithAsset: asset error: &err];
        if (reader == nil || err != nil)
        {
            reader = nil;
            return false;
        }

        if (startSec > 0.001)
        {
            const CMTime start = CMTimeMakeWithSeconds (startSec, 600);
            const CMTime dur   = asset.duration;
            if (CMTIME_IS_VALID (dur) && CMTimeCompare (start, dur) < 0)
                reader.timeRange = CMTimeRangeMake (start, CMTimeSubtract (dur, start));
        }

        NSDictionary* settings = @{
            (NSString*) kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)
        };
        output = [[AVAssetReaderTrackOutput alloc] initWithTrack: videoTrack outputSettings: settings];
        output.alwaysCopiesSampleData = NO;
        if (! [reader canAddOutput: output])
        {
            releaseReader();
            return false;
        }
        [reader addOutput: output];
        if (! [reader startReading])
        {
            releaseReader();
            return false;
        }
        return true;
    }

    bool decodeNextFrame (double& outSec, juce::Image& outImg, bool& outEof)
    {
        outEof = false;
        if (reader == nil || output == nil)
            return false;

        @autoreleasepool
        {
            CMSampleBufferRef sb = [output copyNextSampleBuffer];
            if (sb == nullptr)
            {
                outEof = true;
                return false;
            }

            const CMTime pts = CMSampleBufferGetPresentationTimeStamp (sb);
            outSec = CMTIME_IS_VALID (pts) ? CMTimeGetSeconds (pts) : 0.0;

            CVImageBufferRef imgBuf = CMSampleBufferGetImageBuffer (sb);
            bool ok = false;
            if (imgBuf != nullptr)
            {
                CVPixelBufferLockBaseAddress (imgBuf, kCVPixelBufferLock_ReadOnly);
                const int w = (int) CVPixelBufferGetWidth (imgBuf);
                const int h = (int) CVPixelBufferGetHeight (imgBuf);
                const size_t bpr = CVPixelBufferGetBytesPerRow (imgBuf);
                const uint8_t* srcBase = static_cast<const uint8_t*> (CVPixelBufferGetBaseAddress (imgBuf));

                if (srcBase != nullptr && w > 0 && h > 0 && bpr >= (size_t) w * 4u)
                {
                    outImg = juce::Image (juce::Image::ARGB, w, h, false, juce::SoftwareImageType {});
                    juce::Image::BitmapData bd (outImg, juce::Image::BitmapData::writeOnly);
                    const size_t rowBytes = (size_t) w * 4u;
                    for (int y = 0; y < h; ++y)
                    {
                        const uint8_t* srcRow = srcBase + (size_t) y * bpr;
                        uint8_t* dstRow = bd.getLinePointer (y);
                        std::memcpy (dstRow, srcRow, rowBytes);
                        for (int x = 0; x < w; ++x)
                            dstRow[x * 4 + 3] = 255u;
                    }
                    ok = true;
                }
                CVPixelBufferUnlockBaseAddress (imgBuf, kCVPixelBufferLock_ReadOnly);
            }
            CFRelease (sb);
            return ok;
        }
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

    @autoreleasepool
    {
        NSString* nsPath = [NSString stringWithUTF8String: file.getFullPathName().toRawUTF8()];
        if (nsPath == nil)
        {
            errorOut = "Invalid UTF-8 path for background video.";
            return false;
        }
        NSURL* url = [NSURL fileURLWithPath: nsPath];
        impl_->asset = [AVURLAsset URLAssetWithURL: url options: @{ AVURLAssetPreferPreciseDurationAndTimingKey : @YES }];
        if (impl_->asset == nil)
        {
            errorOut = "Failed to open background video asset: " + file.getFileName();
            return false;
        }

        NSArray<AVAssetTrack*>* tracks = [impl_->asset tracksWithMediaType: AVMediaTypeVideo];
        if (tracks == nil || tracks.count == 0)
        {
            close();
            errorOut = "Background file contains no video track: " + file.getFileName();
            return false;
        }

        impl_->videoTrack = tracks[0];
        const CGSize natSize = impl_->videoTrack.naturalSize;
        impl_->info.width  = (int) std::llround (std::abs (natSize.width));
        impl_->info.height = (int) std::llround (std::abs (natSize.height));
        impl_->info.fps    = impl_->videoTrack.nominalFrameRate > 0.1f ? (double) impl_->videoTrack.nominalFrameRate : 30.0;
        const CMTime dur   = impl_->asset.duration;
        impl_->info.durationSec = CMTIME_IS_VALID (dur) ? CMTimeGetSeconds (dur) : 0.0;

        if (impl_->info.width <= 0 || impl_->info.height <= 0)
        {
            close();
            errorOut = "Background video has invalid dimensions: " + file.getFileName();
            return false;
        }

        if (! impl_->startReaderAtSeconds (0.0))
        {
            close();
            errorOut = "Failed to start AVAssetReader for background video: " + file.getFileName();
            return false;
        }

        impl_->info.valid = true;
        return true;
    }
}

void BackgroundVideoReader::close()
{
    if (impl_ == nullptr)
        return;
    @autoreleasepool
    {
        impl_->releaseReader();
        impl_->videoTrack      = nil;
        impl_->asset           = nil;
        impl_->info            = {};
        impl_->hasCurrentFrame = false;
        impl_->currentFrameSec = -1.0;
        impl_->currentFrame    = {};
    }
}

bool BackgroundVideoReader::isOpen() const noexcept
{
    return impl_ != nullptr && impl_->info.valid && impl_->asset != nil;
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

    if (impl_->hasCurrentFrame
        && targetSec >= impl_->currentFrameSec - 0.01
        && targetSec <= impl_->currentFrameSec + holdTolerance)
    {
        outImage = impl_->currentFrame;
        return outImage.isValid();
    }

    const bool needSeek = (! impl_->hasCurrentFrame && targetSec > 0.25)
                       || (impl_->hasCurrentFrame && (targetSec < impl_->currentFrameSec - 0.02
                                                      || targetSec > impl_->currentFrameSec + 2.0));
    if (needSeek)
    {
        impl_->startReaderAtSeconds (targetSec);
        impl_->hasCurrentFrame = false;
        impl_->currentFrameSec = -1.0;
    }

    bool eof = false;
    int steps = 0;
    constexpr int kMaxStepsPerCall = 300;
    while (steps < kMaxStepsPerCall)
    {
        if (impl_->hasCurrentFrame && impl_->currentFrameSec >= targetSec - holdTolerance)
            break;

        juce::Image nextImg;
        double nextSec = 0.0;
        if (! impl_->decodeNextFrame (nextSec, nextImg, eof))
        {
            if (eof && loop && ! impl_->hasCurrentFrame)
            {
                impl_->startReaderAtSeconds (0.0);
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

#endif // JUCE_MAC
