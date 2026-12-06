// ============================================================================
// Y2KPresetPackage.h
//   Portable, privacy-sanitized, hot-applicable preset package format for
//   Y2K Meter (Steam Workshop ISteamUGC items & cross-platform sharing).
//
//   Zero Steamworks header dependency: compiles into Y2Kmeter_SharedCode and
//   standalone unit tests across Windows / macOS / VST3 / AU / Standalone.
//
//   Directory layout inside a Workshop item folder (schema v1):
//     manifest.json         - Lightweight metadata summary for browsing/audit
//     payload.xml           - Sanitized <Y2K_WorkshopPreset version="1" ...>
//     stickers/sticker_*.png - Optional re-encoded quantized Perler PNGs
// ============================================================================
#pragma once

#include <JuceHeader.h>
#include "source/ui/palette/ThemeSpec.h"
#include "source/ui/modules/MilkdropVisualState.h"
#include "source/ui/modules/MilkdropWaveState.h"

#include <functional>
#include <vector>

namespace y2k::preset
{

enum class PresetKind : int
{
    fullSetup   = 0,
    layoutOnly  = 1,
    paletteOnly = 2
};

juce::String presetKindToSlug (PresetKind kind);
juce::String presetKindToTag  (PresetKind kind);
PresetKind   presetKindFromSlug (const juce::String& slug);

// Security / resource limits (aligned with Valve Workshop security best practices)
struct Limits
{
    static constexpr int         kSchemaVersion         = 1;
    static constexpr juce::int64 kMaxTotalPackageBytes  = 5 * 1024 * 1024;   // 5 MB
    static constexpr juce::int64 kMaxManifestBytes      = 64 * 1024;         // 64 KB
    static constexpr juce::int64 kMaxPayloadXmlBytes    = 512 * 1024;        // 512 KB
    static constexpr juce::int64 kMaxStickerFileBytes   = 512 * 1024;        // 512 KB
    static constexpr juce::int64 kMaxPreviewFileBytes   = 960 * 1024;        // < 1 MB Valve limit
    static constexpr int         kMaxFilesInPackage     = 32;
    static constexpr int         kMaxModules            = 48;
    static constexpr int         kMaxStickers           = 16;
    static constexpr int         kMaxStickerDimension   = 1024;
    static constexpr int         kMaxTitleLength        = 120;
    static constexpr int         kMaxDescriptionLength  = 4000;
};

struct BundledSticker
{
    juce::String relPath;     // e.g. "stickers/sticker_0.png"
    juce::Image  image;       // Quantized software RGBA image (no EXIF)
};

struct ThemeSnippet
{
    bool         present            = false;
    bool         isCustom           = true;
    int          themeId            = 0;
    juce::String themeName;
    juce::String shareCode;         // Y2KT4-...
    int          skinId             = 0;
    bool         includeSkin        = true;
    float        transparentOpacity = 1.0f;
    bool         decorActive        = false;
    int          presetPattern      = -1;
    int          presetIcon         = -1;
};

struct MilkdropSnippet
{
    bool                hasVisual = false;
    MilkdropVisualState visual {};
    bool                hasWave   = false;
    MilkdropWaveState   wave {};
};

struct PresetPackage
{
    int                         schemaVersion = Limits::kSchemaVersion;
    PresetKind                  kind          = PresetKind::fullSetup;
    juce::String                title;
    juce::String                appVersion;
    int                         refCanvasW    = 960;
    int                         refCanvasH    = 600;
    bool                        isStickLayout = false;
    int                         stickEdge     = 0;
    juce::StringArray           moduleTypes;

    juce::ValueTree             layoutTree;    // Sanitized <PBEQ_Layout>
    juce::ValueTree             floatingTree;  // Sanitized <PBEQ_FloatingModules>
    ThemeSnippet                theme;
    MilkdropSnippet             milkdrop;

    std::vector<BundledSticker> stickers;      // Populated on publish when includeStickers=true
    juce::File                  sourceDir;     // Populated on loadPackageFromDirectory
};

// Complete runtime snapshot used for instant pre-apply backup & one-click Revert
struct WorkspaceUndoSnapshot
{
    bool            valid              = false;
    juce::ValueTree layoutTree;
    juce::ValueTree floatingTree;
    ThemeSnippet    theme;
    MilkdropSnippet milkdrop;
};

// ----------------------------------------------------------------------------
// Privacy & Security Sanitization
// ----------------------------------------------------------------------------

// Validates that a relative sticker path cannot escape the package root
// (no "..", no drive letters, no leading slashes, strictly inside stickers/*.png).
bool isSafeRelativeStickerPath (const juce::String& relPath);

// Sanitizes a single module's <state> ValueTree:
//   - utility      : strips personal Notes text
//   - winampPlayer : strips local skinPath and local track file paths
//   - general      : strips any unsafe file-path / device-handle properties
juce::ValueTree sanitizeModuleStateForShare (const juce::String& moduleType,
                                             const juce::ValueTree& rawState);

// Sanitizes <PBEQ_Layout> via strict allowlist.
// When includeStickers == true, resolves each <Perler>'s quantized bitmap via
// stickerProvider(origPath, stickerIndex) and writes relPath="stickers/sticker_N.png"
// while completely removing the local absolute "path" attribute.
juce::ValueTree sanitizeLayoutTreeForShare (
    const juce::ValueTree& rawLayout,
    bool includeStickers,
    std::vector<BundledSticker>& outStickers,
    const std::function<juce::Image (const juce::String& origPath, int idx)>& stickerProvider = nullptr,
    juce::StringArray* outModuleTypes = nullptr);

// Sanitizes <PBEQ_FloatingModules> via strict allowlist (strips absolute multi-monitor
// sx/sy screen coordinates and private module paths so floating modules respawn safely).
juce::ValueTree sanitizeFloatingTreeForShare (const juce::ValueTree& rawFloating,
                                              juce::StringArray* outModuleTypes = nullptr);

// ----------------------------------------------------------------------------
// Cross-Resolution Layout Adaptation
// ----------------------------------------------------------------------------

// Scales module & sticker coordinates proportionally from (refW x refH) to
// (targetW x targetH), snapping to 8px grid and enforcing safe minimum bounds.
juce::ValueTree scaleLayoutTreeToCanvas (const juce::ValueTree& layoutTree,
                                         int refW, int refH,
                                         int targetW, int targetH);

// Prepares a loaded layoutTree for ModuleWorkspace::loadLayoutFromTree() by
// resolving validated relative sticker paths inside packageRoot into canonical
// on-disk paths (rejecting symlinks, oversized files, or invalid images).
juce::ValueTree resolvePackageStickersForApply (const juce::ValueTree& sanitizedLayout,
                                                const juce::File& packageRoot);

// ----------------------------------------------------------------------------
// Serialization & Disk I/O (Workshop item content folder)
// ----------------------------------------------------------------------------

juce::String buildManifestJson (const PresetPackage& pkg);
juce::String buildPayloadXml   (const PresetPackage& pkg);
bool         parsePayloadXml   (const juce::String& xmlText,
                                PresetPackage& outPkg,
                                juce::String& outError);

bool writePackageToDirectory (const PresetPackage& pkg,
                              const juce::File& targetDir,
                              juce::String& outError);

bool loadPackageFromDirectory (const juce::File& dir,
                               PresetPackage& outPkg,
                               juce::String& outError);

// Quick metadata inspection without loading full layout/stickers
struct PackageSummary
{
    bool              valid         = false;
    PresetKind        kind          = PresetKind::fullSetup;
    juce::String      title;
    juce::String      appVersion;
    int               moduleCount   = 0;
    int               stickerCount  = 0;
    int               refCanvasW    = 0;
    int               refCanvasH    = 0;
    bool              isStickLayout = false;
    juce::String      paletteCode;
    juce::String      themeName;
    int               skinId        = 0;
    juce::StringArray moduleTypes;
};

PackageSummary inspectPackageDirectory (const juce::File& dir);

// ----------------------------------------------------------------------------
// 16:9 Workshop Preview Image Generation (Software, zero OpenGL required)
// ----------------------------------------------------------------------------

// Renders a crisp pixel-art 800x450 Theme Preview Card purely in software
// from ThemeSpec without mutating global PinkXP state.
juce::Image renderPalettePreviewCard (const y2kpal::ThemeSpec& spec,
                                      const juce::String& title,
                                      int width = 800,
                                      int height = 450);

// Renders a schematic 800x450 layout preview card (fallback when GL capture is unavailable).
juce::Image renderLayoutSchematicPreview (const PresetPackage& pkg,
                                          int width = 800,
                                          int height = 450);

// Scales/letterboxes any captured workspace image to crisp 800x450 16:9 preview.
juce::Image fitImageToWorkshopPreview (const juce::Image& src,
                                       int targetW = 800,
                                       int targetH = 450,
                                       juce::Colour bg = juce::Colour (0xff120a16));

// Saves preview image guaranteed under Valve's 1 MB preview file size limit
// (PNG first; falls back to high-quality JPEG if PNG exceeds kMaxPreviewFileBytes).
bool savePreviewImageUnderLimit (const juce::Image& img,
                                 const juce::File& destFile,
                                 juce::File& outActualFile,
                                 juce::String& outError);

} // namespace y2k::preset
