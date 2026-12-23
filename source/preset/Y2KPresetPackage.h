// ============================================================================
// Y2KPresetPackage.h
//   Portable, privacy-sanitized, hot-applicable preset package format for
//   Y2K Meter (Steam Workshop ISteamUGC items & cross-platform sharing).
//
//   Zero Steamworks header dependency: compiles into Y2Kmeter_SharedCode and
//   standalone unit tests across Windows / macOS / VST3 / AU / Standalone.
//
//   Directory layout inside a Workshop item folder (schema v1):
//     manifest.json          - Lightweight metadata summary for browsing/audit
//     payload.xml            - Sanitized <Y2K_WorkshopPreset version="1" ...>
//     stickers/sticker_*.png - Optional re-encoded quantized Perler PNGs
//     skins/winamp_*.{wsz,wmz,zip} - Optional bundled Winamp/WMP skin archive
// ============================================================================
#pragma once

#include <JuceHeader.h>
#include "source/ui/palette/ThemeSpec.h"
#include "source/ui/modules/MilkdropVisualState.h"
#include "source/ui/modules/MilkdropWaveState.h"

#include <functional>
#include <utility>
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

// Window form-factor metadata (optional schema v1 extension — 100% backward/forward compatible).
// Legacy Workshop items without windowMode default to autoInfer and are classified by
// computeEffectiveReferenceCanvas() + inferWindowModeFromCanvas().
enum class WindowMode : int
{
    autoInfer       = 0,
    windowed        = 1,
    fullscreen      = 2,
    horizontalStrip = 3,
    verticalStrip   = 4,
    stick           = 5
};

enum class WindowAnchor : int
{
    center = 0,
    top    = 1,
    bottom = 2,
    left   = 3,
    right  = 4
};

juce::String windowModeToSlug     (WindowMode mode);
WindowMode   windowModeFromSlug   (const juce::String& slug);
juce::String windowAnchorToSlug   (WindowAnchor anchor);
WindowAnchor windowAnchorFromSlug (const juce::String& slug);

struct ApplyOptions
{
    bool allowWindowResize = true;
    juce::String workshopItemCode; // Runtime only. Commit with the layout, including deferred macOS applies.
};

// Security / resource limits (aligned with Valve Workshop security best practices)
struct Limits
{
    static constexpr int         kSchemaVersion            = 1;
    static constexpr juce::int64 kMaxTotalPackageBytes     = 25 * 1024 * 1024;  // 25 MB (supports .wmz/.wsz skins + stickers)
    static constexpr juce::int64 kMaxManifestBytes         = 64 * 1024;         // 64 KB
    static constexpr juce::int64 kMaxPayloadXmlBytes       = 512 * 1024;        // 512 KB
    static constexpr juce::int64 kMaxStickerFileBytes      = 4 * 1024 * 1024;   // 4 MB per sticker PNG (bounded by 25 MB package cap)
    static constexpr juce::int64 kMaxWinampSkinFileBytes   = 15 * 1024 * 1024;  // 15 MB per bundled skin archive
    static constexpr juce::int64 kMaxSkinUncompressedBytes = 64 * 1024 * 1024;  // 64 MB anti-zip-bomb ceiling
    static constexpr int         kMaxSkinArchiveEntries    = 2048;
    static constexpr juce::int64 kMaxPreviewFileBytes      = 960 * 1024;        // < 1 MB Valve limit
    static constexpr int         kMaxFilesInPackage        = 32;
    static constexpr int         kMaxModules               = 48;
    static constexpr int         kMaxStickers              = 16;
    static constexpr int         kMaxWinampSkins           = 4;
    static constexpr int         kMaxStickerDimension      = 2048;              // Crisp 1:1 PNG up to 2048px
    static constexpr int         kMaxStickerRenderDimension = 4096;             // Max cellsW*cellSize / cellsH*cellSize (4K safe)
    static constexpr int         kMaxTitleLength           = 120;
    static constexpr int         kMaxDescriptionLength     = 4000;
    static constexpr int         kMaxNoteTextLength        = 8000;
};

struct BundledSticker
{
    juce::String relPath;     // e.g. "stickers/sticker_0.png"
    juce::Image  image;       // Quantized software RGBA image (no EXIF)
};

struct BundledSkin
{
    juce::String      relPath;      // e.g. "skins/winamp_0.wsz" or "skins/winamp_0.wmz"
    juce::MemoryBlock data;         // Validated skin ZIP archive bytes
    juce::String      displayName;  // Original skin filename (no directory path) for UI summary
};

struct ThemeSnippet
{
    bool         present            = false;
    bool         isCustom           = true;
    int          themeId            = 0;
    juce::String themeName;
    juce::String shareCode;         // Y2KT4-...
    int          skinId             = 0;
    int          skinVariant        = -1;  // Omit on export. Included pixel/metal skins import missing or invalid variants as 0.
    bool         includeSkin        = true;
    float        transparentOpacity = 1.0f;
    bool         decorActive        = false;
    int          presetPattern      = -1;
    int          presetIcon         = -1;
    int          followThemeIcon    = -1;  // -1 = legacy/unspecified, 0 = manual icon, 1 = follow theme
    // 可选背景模式提示（空/keep = 保持用户当前背景，完全向后兼容旧版工坊包；
    // "normal" = 常规实体背景；"transparent" = 透明覆层；"green_screen" = 绿幕）
    juce::String backdropHint;
    // 可选透明/绿幕模式 6 项界面元素保留掩码（-1 = 保持用户当前开关；0..63 对应 BackdropVisibility 6 个布尔项）
    int          backdropVisMask    = -1;

    bool usesSkinVariant() const noexcept;
    void resolveImportedSkin() noexcept;  // Call after reading raw skin ID, variant and includeSkin.
};

struct MilkdropSnippet
{
    bool                hasVisual = false;
    MilkdropVisualState visual {};
    bool                hasWave   = false;
    MilkdropWaveState   wave {};
    // Pure filename of an installer built-in .milk preset (e.g. "0010_Phat_...milk").
    // Empty whenever the author's active .milk is external / not shipped in the installer.
    juce::String        presetFileName;
};

struct PresetPackage
{
    int                         schemaVersion = Limits::kSchemaVersion;
    PresetKind                  kind          = PresetKind::fullSetup;
    juce::String                title;
    juce::String                appVersion;
    int                         refCanvasW     = 960;
    int                         refCanvasH     = 600;
    int                         refWorkW       = 0;  // Author monitor workArea width (logical DIPs, 0 = legacy/unknown)
    int                         refWorkH       = 0;  // Author monitor workArea height (logical DIPs, 0 = legacy/unknown)
    WindowMode                  windowMode     = WindowMode::autoInfer;
    WindowAnchor                windowAnchor   = WindowAnchor::center;
    bool                        isStickLayout  = false;
    int                         stickEdge      = 0;
    int                         stickThickness = 0;
    bool                        chromeHidden   = false;
    juce::StringArray           moduleTypes;

    juce::ValueTree             layoutTree;    // Sanitized <PBEQ_Layout>
    juce::ValueTree             floatingTree;  // Sanitized <PBEQ_FloatingModules>
    ThemeSnippet                theme;
    MilkdropSnippet             milkdrop;

    std::vector<BundledSticker> stickers;          // Populated on publish when includeStickers=true
    std::vector<BundledSkin>    winampSkins;       // Populated on publish when Winamp uses a non-DLC skin
    juce::StringArray           supporterDlcSkins; // Filenames referenced as Supporter DLC markers (not bundled)
    juce::File                  sourceDir;         // Populated on loadPackageFromDirectory
};

// Complete runtime snapshot used for instant pre-apply backup & one-click Revert
struct WorkspaceUndoSnapshot
{
    bool            valid          = false;
    juce::ValueTree layoutTree;
    juce::ValueTree floatingTree;
    ThemeSnippet    theme;
    MilkdropSnippet milkdrop;
    bool            isStickLayout  = false;
    int             stickEdge      = 0;
    int             stickThickness = 0;
    bool            chromeHidden   = false;
    juce::String    activeWorkshopItemId;
    juce::ValueTree hostWindowState; // Captured HostWindowState for exact 1:1 Revert of window bounds & fullscreen
};

// ----------------------------------------------------------------------------
// Privacy & Security Sanitization
// ----------------------------------------------------------------------------

// Validates that a relative sticker path cannot escape the package root
// (no "..", no drive letters, no leading slashes, strictly inside stickers/*.png).
bool isSafeRelativeStickerPath (const juce::String& relPath);

// Validates that a relative Winamp/WMP skin path is strictly skins/<safe>.{wsz,wmz,zip}.
bool isSafeRelativeSkinPath (const juce::String& relPath);

// Validates a pure built-in MilkDrop preset filename (no directories, ends with .milk).
bool isSafeMilkdropPresetFileName (const juce::String& fileName);

// Validates a pure Supporter DLC skin filename marker (no directories, .wsz/.wmz/.zip).
bool isSafeDlcSkinFileName (const juce::String& fileName);

// Validates that raw bytes or a file on disk form a safe, non-bomb Winamp/WMP ZIP archive
// containing zero executable entries or path-traversal filenames.
bool isValidWinampSkinArchive (const void* data, size_t sizeBytes, juce::String* outError = nullptr);
bool isValidWinampSkinArchiveFile (const juce::File& file, juce::String* outError = nullptr);

// Options for Winamp skin bundling during publish capture.
struct WinampSkinBundleOptions
{
    // Returns true if the given skin file belongs to the paid Supporter Pack DLC
    // (protected: recorded by safe filename marker rather than uploading raw bytes).
    std::function<bool (const juce::File&)> isSupporterDlcFile;
};

// Inspects raw (unsanitized) layout & floating trees for winamp_player modules:
//   - Paid Supporter DLC skins -> replaces skinPath with safe "supporterDlcSkin" marker.
//   - Standard .wsz/.wmz/.zip skins -> validates archive, appends to outSkins, and
//     replaces skinPath with safe "workshopSkinRelPath" ("skins/winamp_N.<ext>").
//   - Built-in default vector skin (empty skinPath) -> left empty (no file bundled).
void extractAndBundleWinampSkins (juce::ValueTree& rawLayoutTree,
                                  juce::ValueTree& rawFloatingTree,
                                  std::vector<BundledSkin>& outSkins,
                                  juce::StringArray* outDlcSkinNames = nullptr,
                                  const WinampSkinBundleOptions& opts = {});

// Sanitizes a single module's <state> ValueTree:
//   - utility      : preserves sticky Notes text (clamped to Limits::kMaxNoteTextLength)
//   - winampPlayer : strips local skinPath, local track paths/URLs, and per-track EQ auto keys
//                    while preserving validated workshopSkinRelPath / supporterDlcSkin markers
//   - milkdrop     : preserves validated built-in presetFileName & all visual/wave/auto settings;
//                    strips presetIndex when presetFileName is absent (external .milk safety)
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
// Cross-Resolution Layout & Adaptive Window Geometry
// ----------------------------------------------------------------------------

// Per-module-type minimum size floor matching ModulePanel::setMinSize() defaults.
std::pair<int, int> getMinModuleSizeForType (const juce::String& typeStr) noexcept;

// Effective reference canvas after conservatively trimming accidental trailing
// whitespace on dense top-left-anchored tiled layouts (protects intentional
// whitespace, partial-quadrant layouts, and Perler stickers).
struct EffectiveCanvasInfo
{
    int effW          = 960;
    int effH          = 600;
    int trimmedRight  = 0;
    int trimmedBottom = 0;
    int reqMinW       = 240; // Minimum canvas width so scaled modules never violate minW
    int reqMinH       = 120; // Minimum canvas height so scaled modules never violate minH
    int moduleCount   = 0;
};

EffectiveCanvasInfo computeEffectiveReferenceCanvas (const juce::ValueTree& layoutTree,
                                                     int refW, int refH);

// Classifies a legacy (autoInfer) layout preset into its intended window form-factor.
WindowMode inferWindowModeFromCanvas (bool isStickLayout,
                                      int effW, int effH,
                                      int targetWorkW, int targetWorkH,
                                      int chromeHeightPx) noexcept;

// Complete, pure-logic window geometry plan for applying a Workshop preset on
// any display resolution / aspect ratio (16:9, 16:10, 21:9, 32:9, 4:3, 9:16).
struct AdaptiveWindowPlan
{
    EffectiveCanvasInfo  effectiveCanvas {};
    WindowMode           resolvedMode         = WindowMode::windowed;
    WindowAnchor         resolvedAnchor       = WindowAnchor::center;
    bool                 shouldResizeWindow   = false;
    bool                 wantStick            = false;
    int                  stickEdge            = 0;
    int                  stickThickness       = 0;
    bool                 wantPseudoFullScreen = false;
    bool                 aspectClamped        = false; // True when 32:9 / 9:16 extreme stretch was capped
    juce::Rectangle<int> targetWindowRect;             // Logical rect inside targetWorkArea
    int                  expectedCanvasW      = 960;
    int                  expectedCanvasH      = 600;
};

AdaptiveWindowPlan planAdaptiveWindowGeometry (const PresetPackage& pkg,
                                               juce::Rectangle<int> targetWorkArea,
                                               int chromeHeightPx,
                                               bool isPluginHost,
                                               bool allowWindowResize = true);

// Scales module & sticker coordinates proportionally from effective (refW x refH) to
// (targetW x targetH), using edge-coordinate 8px grid snapping so adjacent shared
// edges remain mathematically seamless (0px gap / 0px overlap).
juce::ValueTree scaleLayoutTreeToCanvas (const juce::ValueTree& layoutTree,
                                         int refW, int refH,
                                         int targetW, int targetH);

// Prepares a loaded layoutTree for ModuleWorkspace::loadLayoutFromTree() by
// resolving validated relative sticker paths inside packageRoot into canonical
// on-disk paths (rejecting symlinks, oversized files, or invalid images).
juce::ValueTree resolvePackageStickersForApply (const juce::ValueTree& sanitizedLayout,
                                                const juce::File& packageRoot);

// Prepares a loaded layoutTree or floatingTree for apply by resolving any bundled
// Winamp skin ("workshopSkinRelPath") or Supporter DLC skin marker ("supporterDlcSkin")
// into a validated local skinPath (or empty string to apply the built-in vector skin).
juce::ValueTree resolvePackageWinampSkinsForApply (
    const juce::ValueTree& sanitizedTree,
    const juce::File& packageRoot,
    const std::function<juce::File (const juce::String& dlcFileName)>& dlcSkinResolver = nullptr);

// Reconstructs safe on-screen sx/sy/sw/sh bounds for a floatingTree:
//   - Workshop packages with normalized relScreenX/relScreenY (0..1) map proportionally onto
//     targetDisplayUserArea (or fallbackArea).
//   - Local archives with absolute sx/sy/sw/sh preserve exact coordinates on any connected
//     display, clamping onto the nearest display only if saved off-screen (e.g. unplugged monitor).
//   - Legacy packages with neither relScreenX/Y nor valid sx/sy fall back to a safe cascade.
juce::ValueTree resolveFloatingTreeForDisplay (const juce::ValueTree& sanitizedFloating,
                                               juce::Rectangle<int> targetDisplayUserArea);

juce::ValueTree resolveFloatingTreeForDisplays (const juce::ValueTree& floatingTree,
                                                const juce::Array<juce::Rectangle<int>>& displayUserAreas,
                                                const juce::Array<juce::Rectangle<int>>& displayTotalAreas,
                                                juce::Rectangle<int> fallbackArea);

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

// Packs a validated Workshop package directory into a portable, allowlist-filtered
// .y2kpkg.zip byte buffer (manifest.json, payload.xml, stickers/*.png, skins/*).
bool packPackageDirectoryToZip (const juce::File& sourceDir,
                                juce::MemoryBlock& outZipBytes,
                                juce::String& outError);

// Safely unpacks a downloaded .y2kpkg.zip byte buffer into targetDir with full
// anti-zip-bomb, path-traversal, allowlist, and Winamp-skin archive validation.
bool unpackPackageZipToDirectory (const void* zipData,
                                  size_t zipSizeBytes,
                                  const juce::File& targetDir,
                                  juce::String& outError);

// Quick metadata inspection without loading full layout/stickers
struct PackageSummary
{
    bool              valid             = false;
    PresetKind        kind              = PresetKind::fullSetup;
    juce::String      title;
    juce::String      appVersion;
    int               moduleCount       = 0;
    int               floatingCount     = 0;
    int               stickerCount      = 0;
    int               winampSkinCount   = 0;
    bool              hasMilkdropPreset = false;
    int               refCanvasW        = 0;
    int               refCanvasH        = 0;
    int               refWorkW          = 0;
    int               refWorkH          = 0;
    WindowMode        windowMode        = WindowMode::autoInfer;
    WindowAnchor      windowAnchor      = WindowAnchor::center;
    bool              isStickLayout     = false;
    int               stickEdge         = 0;
    bool              chromeHidden      = false;
    juce::String      paletteCode;
    juce::String      themeName;
    int               skinId            = 0;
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
