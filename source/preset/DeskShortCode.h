// ============================================================================
// DeskShortCode.h
//   Unified One-Click Desk Setup Short Code protocol for Y2K Meter:
//     1) Offline self-contained setup code:  Y2K-SET://1-<base64url>
//        Carries full layout geometry, floating modules, ThemeSpec 33B palette,
//        skin, backdrop & 6-bit overlay visibility mask, window form-factor,
//        and MilkDrop built-in preset/visual state with CRC16 + optional zlib.
//     2) Cloud Workshop pointer code:        Y2K-WKS://S<steamId>
//                                            Y2K-WKS://W<webId>
//        Ultra-short pointer to full Steam-synced or iisaacbeats.cn community
//        packages (including Perler stickers & bundled Winamp .wsz/.wmz skins).
//
//   Zero Steamworks header dependency; safe for Standalone, VST3, AU, and tests.
// ============================================================================
#pragma once

#include <JuceHeader.h>
#include "source/preset/Y2KPresetPackage.h"

#include <cstdint>

namespace y2k::preset
{

struct ShortCodeEncodeResult
{
    bool         ok                 = false;
    juce::String code;
    bool         omittedStickers    = false;
    bool         omittedWinampSkins = false;
    int          encodedModules     = 0;
    int          encodedFloating    = 0;
    juce::String warningMessage;
    juce::String errorMessage;
};

enum class DecodedShortCodeKind : int
{
    invalid       = 0,
    offlineSetup  = 1,
    workshopSteam = 2,
    workshopWeb   = 3
};

struct DecodedShortCode
{
    DecodedShortCodeKind kind           = DecodedShortCodeKind::invalid;
    juce::String         canonicalToken; // Normalized "Y2K-SET://1-..." or "Y2K-WKS://S..." / "W..."
    uint64_t             workshopItemId = 0;
    PresetPackage        package;        // Valid when kind == offlineSetup
    juce::String         previewSummary; // Localized concise 1-line preview summary
    juce::String         errorMessage;

    bool isValid() const noexcept { return kind != DecodedShortCodeKind::invalid; }
    bool isWorkshopPointer() const noexcept
    {
        return kind == DecodedShortCodeKind::workshopSteam
            || kind == DecodedShortCodeKind::workshopWeb;
    }
};

// Encodes a sanitized PresetPackage into an offline Y2K-SET://1-... short code.
// Heavy binary assets (Perler stickers & custom Winamp skins) are intentionally
// omitted from text codes and flagged in omittedStickers / omittedWinampSkins.
ShortCodeEncodeResult encodeDeskShortCode (const PresetPackage& pkg);

// Formats a canonical 14-24 char cloud Workshop pointer code:
//   isSteamSource == true  -> "Y2K-WKS://S<id>"
//   isSteamSource == false -> "Y2K-WKS://W<id>"
juce::String makeWorkshopPointerCode (bool isSteamSource, uint64_t itemId);

// Scans arbitrary (potentially noisy CJK/Latin comment) text and extracts the
// first syntactically valid Y2K-SET:// or Y2K-WKS:// token (empty if none).
juce::String extractShortCodeToken (const juce::String& noisyText);

// Extracts and validates a short code from exact or noisy comment text.
// For Y2K-SET://, verifies CRC16, decompression limits, schema bounds, and
// produces a hot-applicable PresetPackage.
DecodedShortCode decodeDeskShortCode (const juce::String& rawOrNoisyText);

// Deterministic 32-char hex digest of a canonical token for clipboard deduplication.
juce::String computeShortCodeDigest (const juce::String& canonicalToken);

// Encodes/decodes PinkXP::BackdropVisibility <-> 6-bit mask [0..63].
int packBackdropVisibilityMask (bool appTitleBar,
                                bool bottomToolbar,
                                bool canvasBackdrop,
                                bool moduleChrome,
                                bool moduleBackplate,
                                bool moduleGuides) noexcept;

} // namespace y2k::preset
