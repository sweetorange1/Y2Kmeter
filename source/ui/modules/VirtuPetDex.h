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
