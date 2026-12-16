// 避免 JuceHeader.h 的全局 `using namespace juce;` 与随后 import 的
// AVFoundation/Foundation -> MacTypes.h 里的 C 类型 Point / Component 撞名。
#define DONT_SET_USING_JUCE_NAMESPACE 1
#include "source/export/Mp4VideoEncoder.h"
#include "source/diag/Y2KDiagLog.h"

#if JUCE_MAC

#import <AVFoundation/AVFoundation.h>
#import <CoreAudio/CoreAudioTypes.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>

namespace y2k::video_export
{
namespace
{

juce::String nsStringToJuceSafe (NSString* s)
{
    if (s == nil)
        return {};
    const char* utf8 = [s UTF8String];
    return utf8 != nullptr ? juce::String::fromUTF8 (utf8) : juce::String {};
}

juce::String formatNsError (NSError* err, const char* fallback)
{
    if (err == nil)
        return juce::String (fallback);

    juce::String msg = nsStringToJuceSafe (err.localizedDescription);
    if (err.localizedFailureReason != nil)
    {
        const auto reason = nsStringToJuceSafe (err.localizedFailureReason);
        if (reason.isNotEmpty())
            msg << " (" << reason << ")";
    }
    if (err.domain != nil)
        msg << " [" << nsStringToJuceSafe (err.domain) << ":" << juce::String ((long long) err.code) << "]";
    return msg.isNotEmpty() ? msg : juce::String (fallback);
}

juce::String formatNsException (NSException* ex, const char* where)
{
    juce::String msg (where);
    msg << " exception: ";
    if (ex != nil)
    {
        msg << nsStringToJuceSafe ([ex name]);
        const auto reason = nsStringToJuceSafe ([ex reason]);
        if (reason.isNotEmpty())
            msg << " - " << reason;
    }
    else
    {
        msg << "unknown";
    }
    return msg;
}

NSDictionary* makeStereoChannelLayoutDict (int numChannels)
{
    if (numChannels != 1 && numChannels != 2)
        return nil;
    AudioChannelLayout acl {};
    acl.mChannelLayoutTag = (numChannels == 1) ? kAudioChannelLayoutTag_Mono
                                               : kAudioChannelLayoutTag_Stereo;
    NSData* aclData = [NSData dataWithBytes: &acl length: sizeof (acl)];
    if (aclData == nil)
        return nil;
    return @{ AVChannelLayoutKey: aclData };
}

} // namespace

struct Mp4VideoEncoder::Impl
{
    Mp4EncoderConfig                      config;
    juce::File                            partFile;
    AVAssetWriter*                        writer       = nil;
    AVAssetWriterInput*                   videoInput   = nil;
    AVAssetWriterInputPixelBufferAdaptor* adaptor      = nil;
    AVAssetWriterInput*                   audioInput   = nil;
    CMAudioFormatDescriptionRef           audioFmt     = nullptr;
    bool                                  openFlag     = false;
    bool                                  usedHardware = true;
    std::atomic<bool>                     abortRequested { false };
    juce::String                          lastError;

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
        @try
        {
            if (impl_->openFlag)
                abort();

            impl_->config = config;
            impl_->lastError.clear();
            impl_->abortRequested.store (false, std::memory_order_release);

            if (config.outputFile == juce::File {})
            {
                impl_->lastError = "Output MP4 file path is empty.";
                return false;
            }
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
            if (config.sampleRate < 8000 || config.numChannels <= 0 || config.numChannels > 2)
            {
                impl_->lastError = "Audio configuration must be mono or stereo PCM >= 8 kHz.";
                return false;
            }

            config.outputFile.getParentDirectory().createDirectory();
            impl_->partFile = makeTempPartFileForMp4 (config.outputFile);
            if (impl_->partFile.isDirectory())
            {
                impl_->lastError = "Temporary MP4 path is blocked by an existing directory.";
                return false;
            }
            if (impl_->partFile.existsAsFile() && ! impl_->partFile.deleteFile())
            {
                impl_->lastError = "Could not replace existing temporary MP4 file.";
                return false;
            }

            const auto utf8Path = impl_->partFile.getFullPathName().toRawUTF8();
            NSString* nsPath = (utf8Path != nullptr) ? [NSString stringWithUTF8String: utf8Path] : nil;
            if (nsPath == nil || [nsPath length] == 0)
            {
                impl_->lastError = "Invalid UTF-8 output path for AVAssetWriter.";
                return false;
            }

            NSURL* url = [NSURL fileURLWithPath: nsPath];
            if (url == nil || ! [url isFileURL])
            {
                impl_->lastError = "Could not construct file URL for AVAssetWriter.";
                return false;
            }

            NSError* err = nil;
            impl_->writer = [[AVAssetWriter alloc] initWithURL: url fileType: AVFileTypeMPEG4 error: &err];
            if (impl_->writer == nil || err != nil)
            {
                impl_->lastError = formatNsError (err, "AVAssetWriter init failed.");
                Y2K_DIAGC ("VIDEXP", "macOS AVAssetWriter init failed: " + impl_->lastError);
                impl_->releaseAll();
                return false;
            }
            impl_->writer.shouldOptimizeForNetworkUse = YES;

            // Multi-tier H.264 outputSettings validation cascade so no Mac / GPU / 2K / 4K / 120fps
            // configuration can ever throw an unhandled NSInvalidArgumentException.
            NSDictionary* bt709Color = @{
                AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
                AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
                AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2
            };

            NSArray<NSDictionary*>* videoCandidates = @[
                // Tier 1: Full BT.709 + H.264 High AutoLevel + expected source FPS + bitrate
                @{
                    AVVideoCodecKey: AVVideoCodecTypeH264,
                    AVVideoWidthKey: @(config.width),
                    AVVideoHeightKey: @(config.height),
                    AVVideoCompressionPropertiesKey: @{
                        AVVideoAverageBitRateKey: @(config.videoBitrateBps),
                        AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel,
                        AVVideoExpectedSourceFrameRateKey: @(config.fps),
                        AVVideoMaxKeyFrameIntervalKey: @(config.fps * 2)
                    },
                    AVVideoColorPropertiesKey: bt709Color
                },
                // Tier 2: BT.709 + bitrate + keyframe interval (without ProfileLevel / ExpectedSourceFrameRate)
                @{
                    AVVideoCodecKey: AVVideoCodecTypeH264,
                    AVVideoWidthKey: @(config.width),
                    AVVideoHeightKey: @(config.height),
                    AVVideoCompressionPropertiesKey: @{
                        AVVideoAverageBitRateKey: @(config.videoBitrateBps),
                        AVVideoMaxKeyFrameIntervalKey: @(config.fps * 2)
                    },
                    AVVideoColorPropertiesKey: bt709Color
                },
                // Tier 3: Standard H.264 + bitrate (no explicit color properties)
                @{
                    AVVideoCodecKey: AVVideoCodecTypeH264,
                    AVVideoWidthKey: @(config.width),
                    AVVideoHeightKey: @(config.height),
                    AVVideoCompressionPropertiesKey: @{
                        AVVideoAverageBitRateKey: @(config.videoBitrateBps)
                    }
                },
                // Tier 4: Bare minimum Apple H.264
                @{
                    AVVideoCodecKey: AVVideoCodecTypeH264,
                    AVVideoWidthKey: @(config.width),
                    AVVideoHeightKey: @(config.height)
                }
            ];

            juce::String lastVideoRejection;
            for (NSUInteger idx = 0; idx < [videoCandidates count]; ++idx)
            {
                NSDictionary* candidate = [videoCandidates objectAtIndex: idx];
                @try
                {
                    if (! [impl_->writer canApplyOutputSettings: candidate forMediaType: AVMediaTypeVideo])
                    {
                        lastVideoRejection = "Tier " + juce::String ((int) idx + 1) + " rejected by canApplyOutputSettings";
                        continue;
                    }
                    AVAssetWriterInput* vIn = [AVAssetWriterInput assetWriterInputWithMediaType: AVMediaTypeVideo
                                                                                 outputSettings: candidate];
                    if (vIn != nil && [impl_->writer canAddInput: vIn])
                    {
                        impl_->videoInput = vIn;
                       #if ! __has_feature(objc_arc)
                        [impl_->videoInput retain];
                       #endif
                        Y2K_DIAG ("VIDEXP", "macOS H.264 video settings selected tier " + juce::String ((int) idx + 1)
                                            + " (" + juce::String (config.width) + "x" + juce::String (config.height)
                                            + "@" + juce::String (config.fps) + "fps)");
                        break;
                    }
                }
                @catch (NSException* ex)
                {
                    lastVideoRejection = formatNsException (ex, "VideoInput");
                }
            }

            if (impl_->videoInput == nil)
            {
                impl_->lastError = "AVAssetWriter rejected all H.264 video settings. " + lastVideoRejection;
                Y2K_DIAGC ("VIDEXP", "macOS open failed: " + impl_->lastError);
                impl_->releaseAll();
                return false;
            }
            impl_->videoInput.expectsMediaDataInRealTime = NO;

            NSDictionary* pbAttrs = @{
                (NSString*) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
                (NSString*) kCVPixelBufferWidthKey: @(config.width),
                (NSString*) kCVPixelBufferHeightKey: @(config.height),
                (NSString*) kCVPixelBufferIOSurfacePropertiesKey: @{}
            };
            impl_->adaptor = [AVAssetWriterInputPixelBufferAdaptor
                assetWriterInputPixelBufferAdaptorWithAssetWriterInput: impl_->videoInput
                                           sourcePixelBufferAttributes: pbAttrs];
            if (impl_->adaptor == nil)
            {
                impl_->lastError = "AVAssetWriterInputPixelBufferAdaptor creation failed.";
                impl_->releaseAll();
                return false;
            }
           #if ! __has_feature(objc_arc)
            [impl_->adaptor retain];
           #endif

            // Linear PCM input format description (interleaved 16-bit signed integer)
            AudioStreamBasicDescription asbd {};
            asbd.mSampleRate       = (Float64) config.sampleRate;
            asbd.mFormatID         = kAudioFormatLinearPCM;
            asbd.mFormatFlags      = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked | kAudioFormatFlagsNativeEndian;
            asbd.mFramesPerPacket  = 1;
            asbd.mChannelsPerFrame = (UInt32) config.numChannels;
            asbd.mBitsPerChannel   = 16;
            asbd.mBytesPerFrame    = (UInt32) (config.numChannels * 2);
            asbd.mBytesPerPacket   = asbd.mBytesPerFrame;

            const OSStatus fmtSt = CMAudioFormatDescriptionCreate (
                kCFAllocatorDefault, &asbd, 0, nullptr, 0, nullptr, nullptr, &impl_->audioFmt);
            if (fmtSt != noErr || impl_->audioFmt == nullptr)
            {
                impl_->lastError = "CMAudioFormatDescriptionCreate failed (OSStatus=" + juce::String ((int) fmtSt) + ").";
                impl_->releaseAll();
                return false;
            }

            // Multi-tier AAC audio outputSettings cascade
            NSMutableDictionary* audioTier1 = [NSMutableDictionary dictionaryWithDictionary: @{
                AVFormatIDKey: @(kAudioFormatMPEG4AAC),
                AVSampleRateKey: @(config.sampleRate),
                AVNumberOfChannelsKey: @(config.numChannels),
                AVEncoderBitRateKey: @(config.audioBitrateBps)
            }];
            if (NSDictionary* aclDict = makeStereoChannelLayoutDict (config.numChannels))
                [audioTier1 addEntriesFromDictionary: aclDict];

            NSDictionary* audioTier2 = @{
                AVFormatIDKey: @(kAudioFormatMPEG4AAC),
                AVSampleRateKey: @(config.sampleRate),
                AVNumberOfChannelsKey: @(config.numChannels),
                AVEncoderBitRateKey: @(config.audioBitrateBps)
            };

            NSDictionary* audioTier3 = @{
                AVFormatIDKey: @(kAudioFormatMPEG4AAC),
                AVSampleRateKey: @(config.sampleRate),
                AVNumberOfChannelsKey: @(config.numChannels),
                AVEncoderBitRateKey: @(128000u)
            };

            NSArray<NSDictionary*>* audioCandidates = @[ audioTier1, audioTier2, audioTier3 ];
            juce::String lastAudioRejection;
            for (NSUInteger idx = 0; idx < [audioCandidates count]; ++idx)
            {
                NSDictionary* candidate = [audioCandidates objectAtIndex: idx];
                @try
                {
                    if (! [impl_->writer canApplyOutputSettings: candidate forMediaType: AVMediaTypeAudio])
                    {
                        lastAudioRejection = "Tier " + juce::String ((int) idx + 1) + " rejected by canApplyOutputSettings";
                        continue;
                    }
                    AVAssetWriterInput* aIn = [AVAssetWriterInput assetWriterInputWithMediaType: AVMediaTypeAudio
                                                                                 outputSettings: candidate
                                                                               sourceFormatHint: impl_->audioFmt];
                    if (aIn != nil && [impl_->writer canAddInput: aIn])
                    {
                        impl_->audioInput = aIn;
                       #if ! __has_feature(objc_arc)
                        [impl_->audioInput retain];
                       #endif
                        break;
                    }
                }
                @catch (NSException* ex)
                {
                    lastAudioRejection = formatNsException (ex, "AudioInput");
                }
            }

            if (impl_->audioInput == nil)
            {
                impl_->lastError = "AVAssetWriter rejected all AAC audio settings. " + lastAudioRejection;
                Y2K_DIAGC ("VIDEXP", "macOS open failed: " + impl_->lastError);
                impl_->releaseAll();
                return false;
            }
            // 音频输入必须声明"实时喂数据"，否则 AVAssetWriter 会用有界前瞻去等音频轨
            //   追上视频轨：本机实测视频输入在约 1.1s 处 readyForMoreMediaData 永久转 false
            //   （writer 仍是 Writing、无 error、压缩线程全空闲），导出就此卡死。
            //   我们是离线全速灌数据，声明实时即让 writer 按到达顺序直接落盘，
            //   2K/4K 长片实测均能完整走完且音轨时长精确。
            impl_->audioInput.expectsMediaDataInRealTime = YES;

            [impl_->writer addInput: impl_->videoInput];
            [impl_->writer addInput: impl_->audioInput];

            if (! [impl_->writer startWriting])
            {
                impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter startWriting failed.");
                Y2K_DIAGC ("VIDEXP", "macOS startWriting failed: " + impl_->lastError);
                impl_->releaseAll();
                if (impl_->partFile.existsAsFile())
                    impl_->partFile.deleteFile();
                return false;
            }

            [impl_->writer startSessionAtSourceTime: kCMTimeZero];
            if (impl_->writer.status != AVAssetWriterStatusWriting)
            {
                impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter did not enter Writing status.");
                Y2K_DIAGC ("VIDEXP", "macOS session start failed: " + impl_->lastError);
                impl_->releaseAll();
                if (impl_->partFile.existsAsFile())
                    impl_->partFile.deleteFile();
                return false;
            }

            impl_->usedHardware = true;
            impl_->openFlag = true;
            return true;
        }
        @catch (NSException* ex)
        {
            impl_->lastError = formatNsException (ex, "Mp4VideoEncoder::open");
            Y2K_DIAGC ("VIDEXP", "macOS open exception: " + impl_->lastError);
            impl_->releaseAll();
            if (impl_->partFile.existsAsFile())
                impl_->partFile.deleteFile();
            return false;
        }
    }
}

bool Mp4VideoEncoder::writeVideoFrameNv12 (const uint8_t* nv12Data,
                                           size_t nv12SizeBytes,
                                           int64_t frameIndex)
{
    @autoreleasepool
    {
        @try
        {
            if (! impl_->openFlag || impl_->writer == nil || impl_->videoInput == nil
                || impl_->adaptor == nil || nv12Data == nullptr)
                return false;

            const size_t expected = static_cast<size_t> (impl_->config.width)
                                  * static_cast<size_t> (impl_->config.height) * 3u / 2u;
            if (nv12SizeBytes < expected)
                return false;

            const double deadlineMs = juce::Time::getMillisecondCounterHiRes() + 15000.0;
            while (! impl_->videoInput.readyForMoreMediaData)
            {
                if (impl_->abortRequested.load (std::memory_order_acquire)
                    || impl_->writer.status != AVAssetWriterStatusWriting)
                {
                    if (impl_->writer.error != nil)
                        impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter failed while waiting for video readiness.");
                    return false;
                }
                if (juce::Time::getMillisecondCounterHiRes() >= deadlineMs)
                {
                    impl_->lastError = "AVAssetWriter video input timed out waiting for readiness.";
                    return false;
                }
                [NSThread sleepForTimeInterval: 0.001];
            }

            if (impl_->writer.status != AVAssetWriterStatusWriting)
            {
                impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter is no longer writing video.");
                return false;
            }

            CVPixelBufferRef pb = nullptr;
            CVPixelBufferPoolRef pool = impl_->adaptor.pixelBufferPool;
            CVReturn cvr = kCVReturnError;
            if (pool != nullptr)
            {
                cvr = CVPixelBufferPoolCreatePixelBuffer (kCFAllocatorDefault, pool, &pb);
            }
            if (cvr != kCVReturnSuccess || pb == nullptr)
            {
                NSDictionary* fallbackAttrs = @{
                    (NSString*) kCVPixelBufferIOSurfacePropertiesKey: @{}
                };
               #if __has_feature(objc_arc)
                CFDictionaryRef cfAttrs = (__bridge CFDictionaryRef) fallbackAttrs;
               #else
                CFDictionaryRef cfAttrs = (CFDictionaryRef) fallbackAttrs;
               #endif
                cvr = CVPixelBufferCreate (kCFAllocatorDefault,
                                           (size_t) impl_->config.width,
                                           (size_t) impl_->config.height,
                                           kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                                           cfAttrs, &pb);
            }
            if (cvr != kCVReturnSuccess || pb == nullptr)
            {
                impl_->lastError = "Failed to allocate CVPixelBuffer (CVReturn=" + juce::String ((int) cvr) + ").";
                return false;
            }

            if (CVPixelBufferLockBaseAddress (pb, 0) != kCVReturnSuccess)
            {
                CVPixelBufferRelease (pb);
                impl_->lastError = "CVPixelBufferLockBaseAddress failed.";
                return false;
            }

            const int w = impl_->config.width;
            const int h = impl_->config.height;

            uint8_t* dstY = static_cast<uint8_t*> (CVPixelBufferGetBaseAddressOfPlane (pb, 0));
            const size_t strideY = CVPixelBufferGetBytesPerRowOfPlane (pb, 0);
            uint8_t* dstUV = static_cast<uint8_t*> (CVPixelBufferGetBaseAddressOfPlane (pb, 1));
            const size_t strideUV = CVPixelBufferGetBytesPerRowOfPlane (pb, 1);

            if (dstY == nullptr || dstUV == nullptr || strideY < (size_t) w || strideUV < (size_t) w)
            {
                CVPixelBufferUnlockBaseAddress (pb, 0);
                CVPixelBufferRelease (pb);
                impl_->lastError = "CVPixelBuffer bi-planar base address or stride is invalid.";
                return false;
            }

            for (int row = 0; row < h; ++row)
                std::memcpy (dstY + (size_t) row * strideY, nv12Data + (size_t) row * (size_t) w, (size_t) w);

            const uint8_t* srcUV = nv12Data + (size_t) w * (size_t) h;
            for (int row = 0; row < h / 2; ++row)
                std::memcpy (dstUV + (size_t) row * strideUV, srcUV + (size_t) row * (size_t) w, (size_t) w);

            CVPixelBufferUnlockBaseAddress (pb, 0);

            if (impl_->writer.status != AVAssetWriterStatusWriting)
            {
                CVPixelBufferRelease (pb);
                impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter exited writing state before appendPixelBuffer.");
                return false;
            }

            const CMTime pts = CMTimeMake (frameIndex, impl_->config.fps);
            const BOOL ok = [impl_->adaptor appendPixelBuffer: pb withPresentationTime: pts];
            CVPixelBufferRelease (pb);
            if (! ok)
            {
                impl_->lastError = formatNsError (impl_->writer.error, "appendPixelBuffer failed.");
                Y2K_DIAGC ("VIDEXP", "macOS appendPixelBuffer failed at frame " + juce::String ((long long) frameIndex)
                                     + ": " + impl_->lastError);
                return false;
            }
            return true;
        }
        @catch (NSException* ex)
        {
            impl_->lastError = formatNsException (ex, "Mp4VideoEncoder::writeVideoFrameNv12");
            Y2K_DIAGC ("VIDEXP", "macOS writeVideoFrameNv12 exception: " + impl_->lastError);
            return false;
        }
    }
}

bool Mp4VideoEncoder::writeAudioSamplesInt16 (const int16_t* interleavedStereo,
                                              int numFrames,
                                              int64_t startSampleIndex)
{
    @autoreleasepool
    {
        @try
        {
            if (numFrames <= 0)
                return numFrames == 0;
            if (! impl_->openFlag || impl_->writer == nil || impl_->audioInput == nil
                || impl_->audioFmt == nullptr || interleavedStereo == nullptr)
                return false;

            const double deadlineMs = juce::Time::getMillisecondCounterHiRes() + 15000.0;
            while (! impl_->audioInput.readyForMoreMediaData)
            {
                if (impl_->abortRequested.load (std::memory_order_acquire)
                    || impl_->writer.status != AVAssetWriterStatusWriting)
                {
                    if (impl_->writer.error != nil)
                        impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter failed while waiting for audio readiness.");
                    return false;
                }
                if (juce::Time::getMillisecondCounterHiRes() >= deadlineMs)
                {
                    impl_->lastError = "AVAssetWriter audio input timed out waiting for readiness.";
                    return false;
                }
                [NSThread sleepForTimeInterval: 0.001];
            }

            if (impl_->writer.status != AVAssetWriterStatusWriting)
            {
                impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter is no longer writing audio.");
                return false;
            }

            const size_t byteCount = static_cast<size_t> (numFrames)
                                   * static_cast<size_t> (impl_->config.numChannels) * 2u;
            CMBlockBufferRef blockBuf = nullptr;
            OSStatus st = CMBlockBufferCreateWithMemoryBlock (
                kCFAllocatorDefault, nullptr, byteCount, kCFAllocatorDefault,
                nullptr, 0, byteCount, kCMBlockBufferAssureMemoryNowFlag, &blockBuf);
            if (st != noErr || blockBuf == nullptr)
            {
                impl_->lastError = "CMBlockBufferCreateWithMemoryBlock failed (OSStatus=" + juce::String ((int) st) + ").";
                return false;
            }

            st = CMBlockBufferAssureBlockMemory (blockBuf);
            if (st != noErr)
            {
                CFRelease (blockBuf);
                impl_->lastError = "CMBlockBufferAssureBlockMemory failed (OSStatus=" + juce::String ((int) st) + ").";
                return false;
            }

            st = CMBlockBufferReplaceDataBytes (interleavedStereo, blockBuf, 0, byteCount);
            if (st != noErr)
            {
                CFRelease (blockBuf);
                impl_->lastError = "CMBlockBufferReplaceDataBytes failed (OSStatus=" + juce::String ((int) st) + ").";
                return false;
            }

            CMSampleBufferRef sampleBuf = nullptr;
            const CMTime pts = CMTimeMake (startSampleIndex, impl_->config.sampleRate);
            st = CMAudioSampleBufferCreateReadyWithPacketDescriptions (
                kCFAllocatorDefault, blockBuf, impl_->audioFmt,
                (CMItemCount) numFrames, pts, nullptr, &sampleBuf);
            CFRelease (blockBuf);
            if (st != noErr || sampleBuf == nullptr)
            {
                impl_->lastError = "CMAudioSampleBufferCreateReadyWithPacketDescriptions failed (OSStatus="
                                 + juce::String ((int) st) + ").";
                return false;
            }

            if (impl_->writer.status != AVAssetWriterStatusWriting)
            {
                CFRelease (sampleBuf);
                impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter exited writing state before appendSampleBuffer.");
                return false;
            }

            const BOOL ok = [impl_->audioInput appendSampleBuffer: sampleBuf];
            CFRelease (sampleBuf);
            if (! ok)
            {
                impl_->lastError = formatNsError (impl_->writer.error, "appendSampleBuffer (audio) failed.");
                Y2K_DIAGC ("VIDEXP", "macOS appendSampleBuffer failed: " + impl_->lastError);
                return false;
            }
            return true;
        }
        @catch (NSException* ex)
        {
            impl_->lastError = formatNsException (ex, "Mp4VideoEncoder::writeAudioSamplesInt16");
            Y2K_DIAGC ("VIDEXP", "macOS writeAudioSamplesInt16 exception: " + impl_->lastError);
            return false;
        }
    }
}

bool Mp4VideoEncoder::finish()
{
    @autoreleasepool
    {
        @try
        {
            if (! impl_->openFlag || impl_->writer == nil)
                return false;

            if (impl_->writer.status != AVAssetWriterStatusWriting)
            {
                impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter was not in Writing state at finish().");
                impl_->releaseAll();
                if (impl_->partFile.existsAsFile())
                    impl_->partFile.deleteFile();
                return false;
            }

            if (impl_->videoInput != nil)
                [impl_->videoInput markAsFinished];
            if (impl_->audioInput != nil)
                [impl_->audioInput markAsFinished];

            struct FinishWaitState
            {
                std::mutex              mtx;
                std::condition_variable cv;
                bool                    done = false;
            };
            auto waitState = std::make_shared<FinishWaitState>();

            [impl_->writer finishWritingWithCompletionHandler: ^{
                {
                    std::lock_guard<std::mutex> lk (waitState->mtx);
                    waitState->done = true;
                }
                waitState->cv.notify_all();
            }];

            // Generous 60s timeout because shouldOptimizeForNetworkUse=YES relocates moov atom on large 4K files.
            bool finishedInTime = false;
            {
                std::unique_lock<std::mutex> lk (waitState->mtx);
                finishedInTime = waitState->cv.wait_for (
                    lk, std::chrono::seconds (60), [&waitState]() { return waitState->done; });
            }

            const bool ok = (finishedInTime && impl_->writer.status == AVAssetWriterStatusCompleted);
            if (! finishedInTime)
            {
                if (impl_->writer.status == AVAssetWriterStatusWriting)
                    [impl_->writer cancelWriting];
                impl_->lastError = "AVAssetWriter finishWriting timed out.";
            }
            else if (! ok)
            {
                impl_->lastError = formatNsError (impl_->writer.error, "AVAssetWriter did not complete writing.");
            }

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
        @catch (NSException* ex)
        {
            impl_->lastError = formatNsException (ex, "Mp4VideoEncoder::finish");
            Y2K_DIAGC ("VIDEXP", "macOS finish exception: " + impl_->lastError);
            impl_->releaseAll();
            if (impl_->partFile.existsAsFile())
                impl_->partFile.deleteFile();
            return false;
        }
    }
}

void Mp4VideoEncoder::abort()
{
    if (impl_ != nullptr)
        impl_->abortRequested.store (true, std::memory_order_release);
    @autoreleasepool
    {
        @try
        {
            if (impl_ != nullptr && impl_->writer != nil)
            {
                const AVAssetWriterStatus st = impl_->writer.status;
                if (st == AVAssetWriterStatusWriting || st == AVAssetWriterStatusUnknown)
                    [impl_->writer cancelWriting];
            }
        }
        @catch (NSException*)
        {
        }
        if (impl_ != nullptr)
        {
            impl_->releaseAll();
            if (impl_->partFile.existsAsFile())
                impl_->partFile.deleteFile();
        }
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
