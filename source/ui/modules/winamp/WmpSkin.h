#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace y2k::winamp
{

// ============================================================================
// WmpXmlNode
//   Tolerant DOM node parsed from a Windows Media Player .wms XML skin file.
//   - All tag names and attribute keys are stored lowercased (WMP is case-insensitive).
//   - Handles UTF-16 LE/BE, UTF-8, Windows-1252, and unescaped '&' / '<' / '>'
//     inside quoted JScript attributes common in 2000-2006 .wmz skins.
// ============================================================================
struct WmpXmlNode
{
    std::string tag; // lowercased tag name (e.g. "theme", "view", "subview", "buttongroup")
    std::unordered_map<std::string, juce::String> attrs;
    std::vector<std::unique_ptr<WmpXmlNode>> children;

    bool hasAttr (const char* lowerKey) const noexcept
    {
        return attrs.find (lowerKey) != attrs.end();
    }

    juce::String getAttr (const char* lowerKey, const juce::String& def = {}) const
    {
        auto it = attrs.find (lowerKey);
        return it != attrs.end() ? it->second : def;
    }
};

// Decode raw text bytes (UTF-16 LE/BE BOM, UTF-8 BOM/valid UTF-8, or Latin-1/Windows-1252 fallback)
juce::String decodeWmpTextBytes (const void* data, size_t sizeBytes);

// Tolerant parser for legacy WMP .wms XML documents
std::unique_ptr<WmpXmlNode> parseWmsXml (const juce::String& xmlText);

// Parse WMP color strings (#RRGGBB, #RGB, named CSS/HTML colors, "none").
// Returns true if valid opaque color parsed; false for empty / "none" / "auto".
bool parseWmpColor (const juce::String& text, juce::Colour& outColour) noexcept;

// True if text is a WMP resource URI (e.g. "res://wmploc.dll/RT_STRING/#1807" or "res://-/RT_STRING/#1812")
bool isWmpResourceUri (const juce::String& text) noexcept;

// Resolve standard Windows Media Player res://wmploc(.dll)/RT_STRING/#NNNN (or res://-/RT_STRING/#NNNN)
// resource URIs into human-readable English labels. Non-res:// strings are returned unchanged;
// unknown res:// URIs return an empty string so raw URI gibberish never leaks into tooltips/text.
juce::String resolveWmpResourceString (const juce::String& raw);

// Clean a cached skin filename or raw title (strips "<md5-hex>__" cache prefixes and replaces '_' with spaces).
juce::String cleanWmpSkinTitle (const juce::String& raw);

// Pre-composited multi-frame animated GIF (SoftwareImageType ARGB frames with color-key/clipping applied).
//   maxPlays == 0 -> infinite loop (NETSCAPE2.0 / ANIMEXTS1.0 loopCount == 0, e.g. XBOX nobang2.gif).
//   maxPlays == 1 -> one-shot animation (no loop tag, e.g. XBOX / Catwoman intro shutters): holds final frame.
//   maxPlays >  1 -> finite repeat (NETSCAPE2.0 loopCount == N -> N + 1 total plays, e.g. XBOX x_pulse.gif).
struct WmpAnimatedImage
{
    std::vector<juce::Image> frames;
    std::vector<int>         delaysMs;
    bool                     loops           = false;
    int                      maxPlays        = 1; // 0 = infinite, >= 1 = finite total play count
    int                      totalDurationMs = 0;

    bool isAnimated() const noexcept { return frames.size() > 1; }

    int getFrameIndexForElapsedMs (double elapsedMs) const noexcept
    {
        const int n = (int) frames.size();
        if (n <= 1)
            return 0;
        if (totalDurationMs <= 0)
            return n - 1;
        double t = elapsedMs;
        if (t < 0.0)
            t = 0.0;
        if (maxPlays == 0)
        {
            t = std::fmod (t, (double) totalDurationMs);
        }
        else
        {
            const double totalPlayMs = (double) totalDurationMs * (double) maxPlays;
            if (t >= totalPlayMs)
                return n - 1;
            t = std::fmod (t, (double) totalDurationMs);
        }
        double acc = 0.0;
        for (int i = 0; i < n; ++i)
        {
            acc += (double) delaysMs[(size_t) i];
            if (t < acc)
                return i;
        }
        return n - 1;
    }
};

// ============================================================================
// WmpSkin
//   Loaded Windows Media Player .wmz archive (renamed ZIP containing .wms XML,
//   optional .js scripts, and BMP/PNG/JPG/GIF image assets).
//   - Lazily decodes images on demand into SoftwareImageType ARGB juce::Image
//     so even 700-asset animated skins (e.g. Alienware Invader) open in <50ms.
//   - Applies color-key transparencyColor / clippingColor and clippingImage masks.
//   - Extracts pixel-exact arbitrary-shape button state overlays via mappingImage.
// ============================================================================
class WmpSkin
{
public:
    juce::String title       { "WMP Freeform Skin" };
    juce::String author;
    juce::String copyright;
    juce::String sourcePath;
    juce::String wmsEntryName;

    std::unique_ptr<WmpXmlNode> themeRoot;

    // Load a .wmz (or .zip containing a .wms file) from disk or memory
    static std::shared_ptr<WmpSkin> loadFromFile (const juce::File& wmzFile,
                                                  juce::String* errorOut = nullptr);
    static std::shared_ptr<WmpSkin> loadFromMemory (const void* zipBytes,
                                                    size_t sizeBytes,
                                                    const juce::String& displayName,
                                                    const juce::String& sourceId,
                                                    juce::String* errorOut = nullptr);

    // Quick detection: does a ZIP/WMZ archive contain a .wms skin descriptor?
    static bool isWmpSkinArchive (const juce::File& file);

    // Extract a crisp preview thumbnail for Local Cache display (preview.png or main background)
    static juce::Image extractPreviewImage (const juce::File& wmzFile);

    // Check if an embedded asset exists (case-insensitive)
    bool hasEntry (const juce::String& name) const;

    // Read raw bytes of an embedded asset (case-insensitive)
    bool readEntryBytes (const juce::String& name, juce::MemoryBlock& out) const;

    // Read decoded script/text file from archive (UTF-16/UTF-8/Latin-1 safe)
    juce::String readScriptText (const juce::String& name) const;

    // Fast header-only image dimensions lookup (PNG/BMP/GIF/JPEG) without decoding pixels
    juce::Point<int> getImageSize (const juce::String& name) const;

    // Decode & cache raw SoftwareImageType image (no color-keying applied)
    juce::Image getRawImage (const juce::String& name) const;

    // Decode & cache transparent/clipped SoftwareImageType image:
    //   - transparencyColor: pixels matching RGB become alpha=0
    //   - clippingImageName + clippingColor: mask pixels matching clippingColor become alpha=0
    //   - clippingColor without clippingImageName: pixels matching clippingColor also become alpha=0
    juce::Image getProcessedImage (const juce::String& name,
                                   const juce::String& transparencyColorStr = {},
                                   const juce::String& clippingImageName = {},
                                   const juce::String& clippingColorStr = {}) const;

    // Decode & cache multi-frame animated GIF (returns nullptr for non-GIF or 1-frame static GIFs).
    std::shared_ptr<const WmpAnimatedImage> getAnimatedImage (const juce::String& name,
                                                              const juce::String& transparencyColorStr = {},
                                                              const juce::String& clippingImageName = {},
                                                              const juce::String& clippingColorStr = {}) const;

    // Extract a pixel-masked cutout from `stateSheet` containing ONLY pixels where
    // `mappingImg` matches `mappingColor` (cached by sheet+map+color+trans key).
    juce::Image getMappedButtonOverlay (const juce::String& stateSheetName,
                                        const juce::String& mappingImageName,
                                        juce::Colour mappingColor,
                                        const juce::String& transparencyColorStr = {}) const;

    // Check if pixel (x, y) in `mappingImageName` matches `targetColor`
    static bool colorsMatchExactOrNear (juce::Colour a, juce::Colour b, int tol = 2) noexcept;

private:
    static std::string normalizeKey (const juce::String& raw);
    static std::shared_ptr<WmpSkin> loadFromMemoryBlock (juce::MemoryBlock&& archiveBytes,
                                                         const juce::String& displayName,
                                                         const juce::String& sourceId,
                                                         juce::String* errorOut);

    // Lazy ZIP archive backing store (avoids inflating 700+ unused PNG/WAV entries on load).
    // Member order ensures reverse destruction: zipFile_ -> zipStream_ -> zipArchiveBytes_.
    juce::MemoryBlock zipArchiveBytes_;
    mutable std::unique_ptr<juce::MemoryInputStream> zipStream_;
    mutable std::unique_ptr<juce::ZipFile> zipFile_;
    std::unordered_map<std::string, int> zipEntryIndices_;

    mutable std::mutex zipMutex_;
    mutable std::mutex imageCacheMutex_;
    mutable std::unordered_map<std::string, juce::Point<int>> imageSizeCache_;
    mutable std::unordered_map<std::string, juce::Image> rawImageCache_;
    mutable std::unordered_map<std::string, juce::Image> processedImageCache_;
    mutable std::unordered_map<std::string, juce::Image> mappedOverlayCache_;
    mutable std::unordered_map<std::string, std::shared_ptr<const WmpAnimatedImage>> animatedImageCache_;
    mutable std::atomic<size_t> totalInflatedBytes_ { 0 };
};

} // namespace y2k::winamp
