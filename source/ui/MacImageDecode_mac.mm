// ============================================================================
// source/ui/MacImageDecode_mac.mm
//   macOS-only ImageIO decoder fallback for WinWicImageLoader.h.
//   JUCE's ImageFileFormat cannot decode WebP, but the Workshop server serves
//   WebP thumbnails/previews (Windows decodes them through WIC). This file is
//   only compiled on APPLE (Y2KM_PLUGIN_SOURCES_APPLE) and is never linked on
//   Windows, so the Windows WIC path stays untouched.
// ============================================================================

#define DONT_SET_USING_JUCE_NAMESPACE 1
#include "source/ui/WinWicImageLoader.h"

#if JUCE_MAC

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <cstddef>
#include <cstring>

namespace y2k::winwic
{

juce::Image decodeWithMacImageIO (const void* data, size_t sizeBytes, int maxDimension) noexcept
{
    if (data == nullptr || sizeBytes < 12 || maxDimension <= 0)
        return {};

    @autoreleasepool
    {
        CFDataRef cfData = CFDataCreate (kCFAllocatorDefault,
                                         static_cast<const UInt8*> (data),
                                         (CFIndex) sizeBytes);
        if (cfData == nullptr)
            return {};

        CGImageSourceRef src = CGImageSourceCreateWithData (cfData, nullptr);
        CFRelease (cfData);
        if (src == nullptr)
            return {};

        // Thumbnail path decodes directly at the capped size so huge images never
        // allocate a full-resolution intermediate bitmap.
        NSDictionary* thumbOpts = @{
            (NSString*) kCGImageSourceCreateThumbnailFromImageAlways : @YES,
            (NSString*) kCGImageSourceCreateThumbnailWithTransform  : @YES,
            (NSString*) kCGImageSourceThumbnailMaxPixelSize         : @(maxDimension)
        };
        CGImageRef cg = CGImageSourceCreateThumbnailAtIndex (src, 0,
                                                             (__bridge CFDictionaryRef) thumbOpts);
        if (cg == nullptr)
            cg = CGImageSourceCreateImageAtIndex (src, 0, nullptr);
        CFRelease (src);
        if (cg == nullptr)
            return {};

        const size_t w = CGImageGetWidth (cg);
        const size_t h = CGImageGetHeight (cg);
        if (w == 0 || h == 0
            || w > static_cast<size_t> (maxDimension)
            || h > static_cast<size_t> (maxDimension)
            || w * h > 32ull * 1024ull * 1024ull)
        {
            CGImageRelease (cg);
            return {};
        }

        juce::Image out (juce::Image::ARGB, (int) w, (int) h, true, juce::SoftwareImageType {});
        if (! out.isValid())
        {
            CGImageRelease (cg);
            return {};
        }

        // JUCE software ARGB on little-endian = memory bytes [B, G, R, A], which is
        // exactly kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little.
        const size_t bytesPerRow = w * 4u;
        CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = (cs != nullptr)
            ? CGBitmapContextCreate (nullptr, w, h, 8, bytesPerRow, cs,
                                     kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little)
            : nullptr;
        if (cs != nullptr)
            CGColorSpaceRelease (cs);
        if (ctx == nullptr)
        {
            CGImageRelease (cg);
            return {};
        }

        CGContextSetBlendMode (ctx, kCGBlendModeCopy);
        CGContextDrawImage (ctx, CGRectMake (0.0, 0.0, (CGFloat) w, (CGFloat) h), cg);

        const uint8_t* srcPixels = static_cast<const uint8_t*> (CGBitmapContextGetData (ctx));
        if (srcPixels == nullptr)
        {
            CGContextRelease (ctx);
            CGImageRelease (cg);
            return {};
        }

        {
            juce::Image::BitmapData bd (out, juce::Image::BitmapData::writeOnly);
            if (bd.pixelStride == 4)
            {
                const size_t rowCopy = juce::jmin ((size_t) bd.lineStride, bytesPerRow);
                for (size_t y = 0; y < h; ++y)
                    std::memcpy (bd.getLinePointer ((int) y),
                                 srcPixels + y * bytesPerRow, rowCopy);
            }
            else
            {
                for (size_t y = 0; y < h; ++y)
                {
                    for (size_t x = 0; x < w; ++x)
                    {
                        const uint8_t* p = srcPixels + y * bytesPerRow + x * 4u;
                        bd.setPixelColour ((int) x, (int) y,
                                           juce::Colour::fromRGBA (p[2], p[1], p[0], p[3]));
                    }
                }
            }
        }

        CGContextRelease (ctx);
        CGImageRelease (cg);
        return out;
    }
}

} // namespace y2k::winwic

#endif // JUCE_MAC
