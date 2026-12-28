#pragma once

// ============================================================================
// source/ui/modules/VirtuPetDex.h
//   #10: 20-Species Tamagotchi Pixel Dex Store + Hard-Edged Retro Gallery Window
//
//   Invariants:
//     - Hermetic under Y2KM_TEST_MODE=1: purely in-memory, NEVER touches
//       real %APPDATA%\Y2Kmeter on disk.
//     - Pure CPU SoftwareImageType sprites (via y2k::winwic::decodeFileSafe),
//       ZERO Direct2D implicit image allocation (passes L0-01A/01B).
//     - Hard-edged 0px Pixel XP / PinkXP chrome with zero rounded corners,
//       zero gradients, zero blur (passes L0-08A & Charter aesthetics).
//     - All text uses PinkXP::getFont() + PinkXP::SymbolGlyphs::drawText()
//       so CJK (zh-CN) and symbols render razor-sharp with zero mojibake.
// ============================================================================

#include <JuceHeader.h>

#include <array>
#include <functional>
#include <map>
#include <memory>

namespace y2k::petdex
{

inline constexpr int kTotalSpeciesCount = 20;

const std::array<const char*, kTotalSpeciesCount>& getAllSpeciesNames() noexcept;
bool isKnownSpeciesName (const juce::String& name) noexcept;
juce::String canonicalizeSpeciesName (const juce::String& name);

struct DexEntry
{
    juce::String roleName;
    bool         unlocked              = false;
    int          maxIntimacyPoints     = 0;
    int          maxIntimacyLevel      = 1;
    double       companionSeconds      = 0.0;
    double       musicCompanionSeconds = 0.0;
    int          tastePersona          = 0;
    juce::String favoriteTrackTitle;
    float        lastHunger            = 85.0f;
    float        lastHealth            = 90.0f;
};

class DexStore
{
public:
    static DexStore& getInstance();

    void ensureLoaded();
    void save();

    void upsertEntry (const DexEntry& incoming, bool persistNow = true);
    DexEntry getEntry (const juce::String& roleName);
    std::vector<DexEntry> getAllEntries();
    int getUnlockedCount();
    juce::String pickNextAdoptSpeciesName (const juce::String& excludeActiveRole);

    juce::ValueTree toValueTree();
    void mergeFromValueTree (const juce::ValueTree& tree, bool persistNow = false);

    // Hermetic unit-test reset helper (only resets in-memory state under test mode)
    void resetInMemoryForTest();

private:
    DexStore() = default;
    juce::File resolveDexFile() const;
    void loadFromDiskLocked();
    void saveToDiskLocked() const;

    mutable std::mutex               mutex_;
    bool                             loaded_ = false;
    std::map<juce::String, DexEntry> entries_;
};

struct DexWindowCallbacks
{
    std::function<juce::Image (const juce::String& roleName)> loadThumbnail;
    std::function<juce::String (int personaId)>               formatTastePersona;
    std::function<void ()>                                    onCloseRequested;
};

struct PetProfileSnapshot
{
    juce::String roleName;
    bool         isEgg                = false;
    int          intimacyLevel        = 1;
    juce::String tierTitle;
    int          intimacyPoints       = 0;
    int          levelFloorPoints     = 0;
    int          nextLevelPoints      = 10;
    int          dailyPatEarned       = 0;
    int          dailyPatCap          = 3;
    int          dailyFeedEarned      = 0;
    int          dailyFeedCap         = 3;
    int          dailyCatchEarned     = 0;
    int          dailyCatchCap        = 2;
    double       companionSeconds     = 0.0;
    double       musicCompanionSeconds = 0.0;
    juce::String tastePersonaTitle;
    int          favoriteSnackIndex   = 0;
    juce::String favoriteSnackName;
    juce::String favoriteTrackTitle;
    int          unlockedDexCount     = 0;
    juce::Image  portrait;
};

struct PetProfileCallbacks
{
    std::function<void (juce::Rectangle<int>)> onOpenDexRequested;
    std::function<void ()> onCloseRequested;
};

int computeFavoriteSnackIndex (const juce::String& roleName) noexcept;
juce::String getSpeciesDexBio (const juce::String& roleName);

std::unique_ptr<juce::DocumentWindow> createPixelDexWindow (const juce::String& activeRoleName,
                                                            DexWindowCallbacks callbacks,
                                                            const juce::Component& source,
                                                            juce::Rectangle<int> anchorScreenRect);

std::unique_ptr<juce::DocumentWindow> createPetProfileWindow (PetProfileSnapshot snapshot,
                                                              PetProfileCallbacks callbacks,
                                                              const juce::Component& source,
                                                              juce::Rectangle<int> anchorScreenRect);

} // namespace y2k::petdex

// ============================================================================
// y2k::petui —— Shared rounded/chamfered chrome geometry & transparent-corner
//               rendering helpers for VirtuPet hover HUD, speech bubbles,
//               confirm overlay, Pet Profile, and Pixel Dex dialogs.
// ============================================================================
namespace y2k::petui
{

struct SurfaceInsets
{
    int   left             = 4;
    int   top              = 3;
    int   right            = 4;
    int   bottom           = 3;
    float cornerRadius     = 0.0f;
    bool  hasShapedCorners = false;
};

// Exact outer/inner clip path for a VirtuPet surface under the current skin.
// Empty path means the active skin uses sharp 90-degree rectangular corners.
juce::Path buildSurfaceClipPath (juce::Rectangle<int> rect, bool keyMode, float extraInset = 0.0f);

// True when the active skin has transparent cutouts outside the 4 (or TL/BR) corners.
bool skinHasTransparentCorners (juce::Rectangle<int> rect, bool keyMode) noexcept;
// True specifically when ALL 4 corners (TL, TR, BL, BR) are transparent cutouts (rounded,
// symmetric chamfer, or Luna stepped). Asymmetric chamfers (TL/BR only) return false here
// and true in skinHasTransparentCorners().
bool skinHasAllFourTransparentCorners (juce::Rectangle<int> rect, bool keyMode) noexcept;

// Exact safe inner content insets so rectangular controls never poke outside rounded/chamfered rims.
SurfaceInsets computeSafeContentInsets (juce::Rectangle<int> rect, bool keyMode) noexcept;

// Paints a VirtuPet dialog/window/card shell with 100% transparent outer corners (alpha == 0).
void drawDialogShell (juce::Graphics& g,
                      juce::Rectangle<int> rect,
                      juce::Colour fill,
                      bool recessed = false);

// Clips interior painting (title bar, dividers, cards) inside the dialog shell contour.
void clipDialogInterior (juce::Graphics& g, juce::Rectangle<int> rect);

// Paints the outer rim stroke over clipped interior contents so title bars never overwrite rounded rims.
void drawDialogShellRimOverlay (juce::Graphics& g,
                                juce::Rectangle<int> rect,
                                juce::Colour fill,
                                bool recessed = false);

// Paints a dialog title bar adapted for Liquid Glass, Millennium, Luna Desktop, and classic skins.
void drawDialogTitleBar (juce::Graphics& g,
                         juce::Rectangle<int> shellBounds,
                         juce::Rectangle<int> titleBarBounds,
                         const juce::String& titleText,
                         float fontHeight);

// Paints a VirtuPet hover pill / speech bubble card with zero square-corner bleed on all 18 skins.
void drawCardSurface (juce::Graphics& g,
                      juce::Rectangle<int> rect,
                      juce::Colour fill,
                      bool keyMode,
                      juce::Colour accentEdge,
                      juce::Colour accentGlint);

} // namespace y2k::petui
