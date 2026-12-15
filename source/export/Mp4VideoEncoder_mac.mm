// 避免 JuceHeader.h 的全局 `using namespace juce;` 与随后 import 的
// AVFoundation/Foundation → MacTypes.h 里的 C 类型 Point / Component 撞名。
#define DONT_SET_USING_JUCE_NAMESPACE 1
#include "source/export/Mp4VideoEncoder.h"

#if JUCE_MAC

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include <atomic>
#include <cstring>

namespace y2k::video_export
{

struct Mp4VideoEncoder::Impl
{
    Mp4EncoderConfig                 config;
    juce::File                       partFile;
    AVAssetWriter*                   writer      = nil;
    AVAssetWriterInput*              videoInput  = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor = nil;
    AVAssetWriterInput*              audioInput  = nil;
    CMAudioFormatDescriptionRef      audioFmt    = nullptr;
    bool                             openFlag    = false;
    bool                             usedHardware = true;
    std::atomic<bool>                abortRequested { false };
    juce::String                     lastError;

    void releaseAll() noexcept
    {
        if (audioFmt != nullptr)
        {
            CFRelease (audioFmt);
            audioFmt = nullptr;
        }
       #if ! __has_feature(objc_arc)
        if (adaptor != nil)    { [adaptor release];    }
        if (videoInput != nil) { [videoInput release]; }
        if (audioInput != nil) { [audioInput release]; }
        if (writer != nil)     { [writer release];     }
       #endif
        adaptor    = nil;
        videoInput = nil;
        audioInput = nil;
        writer     = nil;
        openFlag   = false;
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
    @autoreleasepool
    {
        if (impl_->openFlag)
            abort();

        impl_->config = config;
        impl_->lastError.clear();
        impl_->abortRequested.store (false, std::memory_order_release);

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

        config.outputFile.getParentDirectory().createDirectory();
        impl_->partFile = juce::File (config.outputFile.getFullPathName() + ".y2kpart");
        if (impl_->partFile.existsAsFile())
            impl_->partFile.deleteFile();

        NSString* nsPath = [NSString stringWithUTF8String: impl_->partFile.getFullPathName().toRawUTF8()];
        NSURL* url = [NSURL fileURLWithPath: nsPath];

        NSError* err = nil;
        impl_->writer = [[AVAssetWriter alloc] initWithURL: url fileType: AVFileTypeMPEG4 error: &err];
        if (impl_->writer == nil || err != nil)
        {
            impl_->lastError = err != nil ? juce::String::fromUTF8 ([err.localizedDescription UTF8String])
                                          : juce::String ("AVAssetWriter init failed.");
            impl_->releaseAll();
            return false;
        }
        impl_->writer.shouldOptimizeForNetworkUse = YES;

        // Explicit BT.709 H.264 High Profile VideoToolbox settings
        NSDictionary* videoSettings = @{
            AVVideoCodecKey: AVVideoCodecTypeH264,
            AVVideoWidthKey: @(config.width),
            AVVideoHeightKey: @(config.height),
            AVVideoCompressionPropertiesKey: @{
                AVVideoAverageBitRateKey: @(config.videoBitrateBps),
                AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel,
                AVVideoExpectedSourceFrameRateKey: @(config.fps),
                AVVideoMaxKeyFrameIntervalKey: @(config.fps * 2)
            },
            AVVideoColorPropertiesKey: @{
                AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
                AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
                AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2
            }
        };

        impl_->videoInput = [AVAssetWriterInput assetWriterInputWithMediaType: AVMediaTypeVideo
                                                               outputSettings: videoSettings];
       #if ! __has_feature(objc_arc)
        [impl_->videoInput retain];
       #endif
        impl_->videoInput.expectsMediaDataInRealTime = NO;

        NSDictionary* pbAttrs = @{
            (NSString*) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
            (NSString*) kCVPixelBufferWidthKey: @(config.width),
            (NSString*) kCVPixelBufferHeightKey: @(config.height)
        };
        impl_->adaptor = [AVAssetWriterInputPixelBufferAdaptor
            assetWriterInputPixelBufferAdaptorWithAssetWriterInput: impl_->videoInput
                                       sourcePixelBufferAttributes: pbAttrs];
       #if ! __has_feature(objc_arc)
        [impl_->adaptor retain];
       #endif

        // AAC stereo audio stream
        NSDictionary* audioSettings = @{
            AVFormatIDKey: @(kAudioFormatMPEG4AAC),
            AVSampleRateKey: @(config.sampleRate),
            AVNumberOfChannelsKey: @(config.numChannels),
            AVEncoderBitRateKey: @(config.audioBitrateBps)
        };
        impl_->audioInput = [AVAssetWriterInput assetWriterInputWithMediaType: AVMediaTypeAudio
                                                               outputSettings: audioSettings];
       #if ! __has_feature(objc_arc)
        [impl_->audioInput retain];
       #endif
        impl_->audioInput.expectsMediaDataInRealTime = NO;

        AudioStreamBasicDescription asbd {};
        asbd.mSampleRate       = (Float64) config.sampleRate;
        asbd.mFormatID         = kAudioFormatLinearPCM;
        asbd.mFormatFlags      = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
        asbd.mFramesPerPacket  = 1;
        asbd.mChannelsPerFrame = (UInt32) config.numChannels;
        asbd.mBitsPerChannel   = 16;
        asbd.mBytesPerFrame    = (UInt32) (config.numChannels * 2);
        asbd.mBytesPerPacket   = asbd.mBytesPerFrame;

        if (CMAudioFormatDescriptionCreate (kCFAllocatorDefault, &asbd, 0, nullptr, 0, nullptr, nullptr, &impl_->audioFmt) != noErr)
        {
            impl_->lastError = "CMAudioFormatDescriptionCreate failed.";
            impl_->releaseAll();
            return false;
        }

        if (! [impl_->writer canAddInput: impl_->videoInput] || ! [impl_->writer canAddInput: impl_->audioInput])
        {
            impl_->lastError = "AVAssetWriter rejected video/audio input configuration.";
            impl_->releaseAll();
            return false;
        }

        [impl_->writer addInput: impl_->videoInput];
        [impl_->writer addInput: impl_->audioInput];

        if (! [impl_->writer startWriting])
        {
            impl_->lastError = impl_->writer.error != nil
                                   ? juce::String::fromUTF8 ([impl_->writer.error.localizedDescription UTF8String])
                                   : juce::String ("AVAssetWriter startWriting failed.");
            impl_->releaseAll();
            return false;
        }

        [impl_->writer startSessionAtSourceTime: kCMTimeZero];
        impl_->usedHardware = true;
        impl_->openFlag = true;
        return true;
    }
}

bool Mp4VideoEncoder::writeVideoFrameNv12 (const uint8_t* nv12Data,
                                           size_t nv12SizeBytes,
                                           int64_t frameIndex)
{
    @autoreleasepool
    {
        if (! impl_->openFlag || impl_->videoInput == nil || impl_->adaptor == nil || nv12Data == nullptr)
            return false;

        const size_t expected = static_cast<size_t> (impl_->config.width) * static_cast<size_t> (impl_->config.height) * 3u / 2u;
        if (nv12SizeBytes < expected)
            return false;

        const double deadlineMs = juce::Time::getMillisecondCounterHiRes() + 10000.0;
        while (! impl_->videoInput.readyForMoreMediaData)
        {
            if (impl_->abortRequested.load (std::memory_order_acquire)
                || impl_->writer.status == AVAssetWriterStatusFailed
                || impl_->writer.status == AVAssetWriterStatusCancelled)
                return false;
            if (juce::Time::getMillisecondCounterHiRes() >= deadlineMs)
            {
                impl_->lastError = "AVAssetWriter video input timed out waiting for readiness.";
                return false;
            }
            [NSThread sleepForTimeInterval: 0.001];
        }

        CVPixelBufferRef pb = nullptr;
        CVPixelBufferPoolRef pool = impl_->adaptor.pixelBufferPool;
        CVReturn cvr = (pool != nullptr)
                           ? CVPixelBufferPoolCreatePixelBuffer (kCFAllocatorDefault, pool, &pb)
                           : CVPixelBufferCreate (kCFAllocatorDefault,
                                                  (size_t) impl_->config.width,
                                                  (size_t) impl_->config.height,
                                                  kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                                                  nullptr, &pb);
        if (cvr != kCVReturnSuccess || pb == nullptr)
        {
            impl_->lastError = "Failed to allocate CVPixelBuffer.";
            return false;
        }

        CVPixelBufferLockBaseAddress (pb, 0);
        const int w = impl_->config.width;
        const int h = impl_->config.height;

        uint8_t* dstY = static_cast<uint8_t*> (CVPixelBufferGetBaseAddressOfPlane (pb, 0));
        const size_t strideY = CVPixelBufferGetBytesPerRowOfPlane (pb, 0);
        for (int row = 0; row < h; ++row)
            std::memcpy (dstY + (size_t) row * strideY, nv12Data + (size_t) row * (size_t) w, (size_t) w);

        const uint8_t* srcUV = nv12Data + (size_t) w * (size_t) h;
        uint8_t* dstUV = static_cast<uint8_t*> (CVPixelBufferGetBaseAddressOfPlane (pb, 1));
        const size_t strideUV = CVPixelBufferGetBytesPerRowOfPlane (pb, 1);
        for (int row = 0; row < h / 2; ++row)
            std::memcpy (dstUV + (size_t) row * strideUV, srcUV + (size_t) row * (size_t) w, (size_t) w);

        CVPixelBufferUnlockBaseAddress (pb, 0);

        const CMTime pts = CMTimeMake (frameIndex, impl_->config.fps);
        const BOOL ok = [impl_->adaptor appendPixelBuffer: pb withPresentationTime: pts];
        CVPixelBufferRelease (pb);
        if (! ok)
        {
            impl_->lastError = impl_->writer.error != nil
                                   ? juce::String::fromUTF8 ([impl_->writer.error.localizedDescription UTF8String])
                                   : juce::String ("appendPixelBuffer failed.");
            return false;
        }
        return true;
    }
}

bool Mp4VideoEncoder::writeAudioSamplesInt16 (const int16_t* interleavedStereo,
                                              int numFrames,
                                              int64_t startSampleIndex)
{
    @autoreleasepool
    {
        if (! impl_->openFlag || impl_->audioInput == nil || impl_->audioFmt == nullptr || numFrames <= 0)
            return numFrames == 0;

        const double deadlineMs = juce::Time::getMillisecondCounterHiRes() + 10000.0;
        while (! impl_->audioInput.readyForMoreMediaData)
        {
            if (impl_->abortRequested.load (std::memory_order_acquire)
                || impl_->writer.status == AVAssetWriterStatusFailed
                || impl_->writer.status == AVAssetWriterStatusCancelled)
                return false;
            if (juce::Time::getMillisecondCounterHiRes() >= deadlineMs)
            {
                impl_->lastError = "AVAssetWriter audio input timed out waiting for readiness.";
                return false;
            }
            [NSThread sleepForTimeInterval: 0.001];
        }

        const size_t byteCount = static_cast<size_t> (numFrames) * static_cast<size_t> (impl_->config.numChannels) * 2u;
        CMBlockBufferRef blockBuf = nullptr;
        if (CMBlockBufferCreateWithMemoryBlock (kCFAllocatorDefault, nullptr, byteCount, kCFAllocatorDefault,
                                                nullptr, 0, byteCount, 0, &blockBuf) != noErr || blockBuf == nullptr)
            return false;

        CMBlockBufferReplaceDataBytes (interleavedStereo, blockBuf, 0, byteCount);

        CMSampleBufferRef sampleBuf = nullptr;
        const CMTime pts = CMTimeMake (startSampleIndex, impl_->config.sampleRate);
        const OSStatus st = CMAudioSampleBufferCreateWithPacketDescriptions (
            kCFAllocatorDefault, blockBuf, TRUE, nullptr, nullptr,
            impl_->audioFmt, (CMItemCount) numFrames, pts, nullptr, &sampleBuf);
        CFRelease (blockBuf);
        if (st != noErr || sampleBuf == nullptr)
            return false;

        const BOOL ok = [impl_->audioInput appendSampleBuffer: sampleBuf];
        CFRelease (sampleBuf);
        return ok == YES;
    }
}

bool Mp4VideoEncoder::finish()
{
    @autoreleasepool
    {
        if (! impl_->openFlag || impl_->writer == nil)
            return false;

        [impl_->videoInput markAsFinished];
        [impl_->audioInput markAsFinished];

        dispatch_semaphore_t sem = dispatch_semaphore_create (0);
        [impl_->writer finishWritingWithCompletionHandler: ^{
            dispatch_semaphore_signal (sem);
        }];
        const long timedOut = dispatch_semaphore_wait (sem, dispatch_time (DISPATCH_TIME_NOW, (int64_t) 15 * NSEC_PER_SEC));
       #if ! __has_feature(objc_arc)
        dispatch_release (sem);
       #endif

        const bool ok = (timedOut == 0 && impl_->writer.status == AVAssetWriterStatusCompleted);
        if (timedOut != 0)
        {
            [impl_->writer cancelWriting];
            impl_->lastError = "AVAssetWriter finishWriting timed out.";
        }
        else if (! ok && impl_->writer.error != nil)
            impl_->lastError = juce::String::fromUTF8 ([impl_->writer.error.localizedDescription UTF8String]);

        impl_->releaseAll();
        if (! ok)
        {
            if (impl_->partFile.existsAsFile())
                impl_->partFile.deleteFile();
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
}

void Mp4VideoEncoder::abort()
{
    if (impl_ != nullptr)
        impl_->abortRequested.store (true, std::memory_order_release);
    @autoreleasepool
    {
        if (impl_->writer != nil)
            [impl_->writer cancelWriting];
        impl_->releaseAll();
        if (impl_->partFile.existsAsFile())
            impl_->partFile.deleteFile();
    }
}

bool Mp4VideoEncoder::isOpen() const noexcept { return impl_ != nullptr && impl_->openFlag; }
bool Mp4VideoEncoder::usedHardwareEncoder() const noexcept { return impl_ != nullptr && impl_->usedHardware; }
juce::String Mp4VideoEncoder::getLastError() const { return impl_ != nullptr ? impl_->lastError : juce::String(); }
juce::File Mp4VideoEncoder::getPartFile() const { return impl_ != nullptr ? impl_->partFile : juce::File {}; }

ProbedMp4Info probeAndDecodeMp4File (const juce::File&, double)
{
    ProbedMp4Info info;
    info.error = "probeAndDecodeMp4File is implemented on Windows Media Foundation.";
    return info;
}

} // namespace y2k::video_export

#endif // JUCE_MAC
