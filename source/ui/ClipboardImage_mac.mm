// ============================================================================
// source/ui/ClipboardImage_mac.mm
//   macOS native NSPasteboard image writer (writes BOTH PNG and TIFF so every
//   macOS app - WeChat, Discord, Preview, Notes, Safari/Chrome - pastes crisp).
// ============================================================================

#import <Cocoa/Cocoa.h>
#include <cstddef>

namespace y2k::clipboard::detail
{

bool copyPngAndTiffToMacPasteboard (const void* pngData, size_t pngSize) noexcept;

bool copyPngAndTiffToMacPasteboard (const void* pngData, size_t pngSize) noexcept
{
    if (pngData == nullptr || pngSize == 0)
        return false;

    @autoreleasepool
    {
        NSData* nsPng = [NSData dataWithBytes:pngData length:pngSize];
        if (nsPng == nil)
            return false;

        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        if (pb == nil)
            return false;

        [pb clearContents];
        NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
        [item setData:nsPng forType:NSPasteboardTypePNG];

        NSImage* nsImg = [[NSImage alloc] initWithData:nsPng];
        if (nsImg != nil)
        {
            NSData* nsTiff = [nsImg TIFFRepresentation];
            if (nsTiff != nil)
                [item setData:nsTiff forType:NSPasteboardTypeTIFF];
           #if ! __has_feature(objc_arc)
            [nsImg release];
           #endif
        }

        const BOOL ok = [pb writeObjects:@[ item ]];
       #if ! __has_feature(objc_arc)
        [item release];
       #endif
        return ok == YES;
    }
}

} // namespace y2k::clipboard::detail
