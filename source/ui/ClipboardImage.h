#pragma once

// ============================================================================
// source/ui/ClipboardImage.h
//   P09 Cross-Platform Native Image Clipboard Writer (Win32 CF_DIB + "PNG" /
//   macOS NSPasteboard PNG + TIFF) + Hermetic Pure-Memory Serializers.
//
//   Design guarantees:
//     · Pure-memory encodeOpaqueDibV3() & encodePngBytes() are 100% testable
//       without touching the real OS clipboard;
//     · Windows publishes BOTH opaque 32-bit bottom-up CF_DIB (universal
//       WeChat / QQ / Paint / Chrome / Xiaohongshu / Discord Ctrl+V support,
//       zero Y-flip or alpha premultiply artifacts) AND registered "PNG";
//     · macOS publishes NSPasteboardTypePNG + NSPasteboardTypeTIFF via .mm;
//     · allowOsClipboardMutation=false strictly guarantees zero OS side effects.
// ============================================================================

#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>

#include <cstdint>
#include <vector>

namespace y2k::clipboard
{

// Serialize any valid juce::Image into an opaque 32-bit bottom-up BITMAPINFOHEADER
// (40-byte v3 header, biHeight > 0, BI_RGB) + BGRX (alpha = 0xFF) pixel buffer.
// Transparent pixels are cleanly composited over opaque black so legacy Win32
// paste targets never display corrupted alpha or inverted rows.
bool encodeOpaqueDibV3 (const juce::Image& image, std::vector<uint8_t>& outDibBytes);

// Serialize any valid juce::Image into standard PNG bytes.
bool encodePngBytes (const juce::Image& image, std::vector<uint8_t>& outPngBytes);

// Write image to the OS system clipboard (Windows: CF_DIB + "PNG"; macOS: PNG + TIFF).
// Strictly respects allowOsClipboardMutation so headless/unit tests never clobber user clipboard.
bool copyImageToSystemClipboard (const juce::Image& image, bool allowOsClipboardMutation = true);

namespace detail
{
   #if JUCE_MAC
    bool copyPngAndTiffToMacPasteboard (const void* pngData, size_t pngSize) noexcept;
   #endif
}

} // namespace y2k::clipboard
