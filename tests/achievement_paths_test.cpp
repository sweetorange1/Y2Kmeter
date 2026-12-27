// Uses the public Steam dispatch table with a fake account in memory only.
// No Steam SDK, app settings, audio devices, or online client are needed.
#include <JuceHeader.h>

#include "source/steam/Y2KAchievements.h"
#include "source/steam/Y2KSteam.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/palette/ThemeLibrary.h"

#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace
{
using namespace y2k::ach;
constexpr auto pendingKey = "steam.pendingAchievements";
int failures = 0;

void check (bool ok, const char* description)
{
    if (! ok)
    {
        std::fprintf (stderr, "FAIL %s\n", description);
        ++failures;
    }
}

struct FakeSteam
{
    bool online = true, ready = true;
    int batches = 0, queries = 0, probes = 0;
    std::map<std::string, int> attempts;
    std::set<std::string> unlocked, rejected;
};

FakeSteam account;

bool grant (const char* name)
{
    check (account.online && account.ready, "unlock called before stats ready");
    ++account.attempts[name];
    if (! account.online || ! account.ready || account.rejected.count (name) != 0)
        return false;

    account.unlocked.insert (name);
    return true;
}

const auto mock = []
{
    y2k::steam::Backend backend;
    backend.available = [] { return account.online; };
    backend.userStatsReady = [] { ++account.probes; return account.online && account.ready; };
    backend.unlock = grant;
    backend.isUnlocked = [] (const char* name)
    {
        ++account.queries;
        return account.unlocked.count (name) != 0;
    };
    backend.unlockBatch = [] (const char* const* names, int count)
    {
        ++account.batches;
        int granted = 0;
        for (int i = 0; i < count; ++i)
            if (grant (names[i]))
                ++granted;
        return granted;
    };
    return backend;
}();

juce::PropertiesFile::Options options()
{
    juce::PropertiesFile::Options opts;
    opts.applicationName = "Y2KMeterAchievementTest";
    opts.storageFormat = juce::PropertiesFile::storeAsXML;
    opts.millisecondsBeforeSaving = -1;
    return opts;
}

void testIndividualPaths()
{
    account = {};
    juce::TemporaryFile temp, themeFile;
    juce::PropertiesFile props (temp.getFile(), options());
    auto& library = PinkXP::ThemeLibrary::instance();
    library.setLibraryFile (themeFile.getFile());
    check (library.saveTheme ("Existing", PinkXP::getCurrentThemeSpec()), "seed temporary theme");
    reportFirstBoot();
    check (account.attempts.empty(), "unattached app does not grant achievements");

    // Keep at least one original achievement locked until every expansion has
    // fired independently. Otherwise the historic 7/7 bonus could mask a broken path.
    attach (props);
    auto once = [] (const char* name, auto action)
    {
        const auto before = account.attempts.size();
        check (account.attempts.count (name) == 0, name);
        action();
        action();
        const bool ok = account.attempts.size() == before + 1
                     && account.attempts[name] == 1 && account.unlocked.count (name) == 1;
        check (ok, name);
        if (ok) std::printf ("PASS %s\n", name);
    };

    once ("ACH_SHARE_CARD", reportShareCardSaved);
    once ("ACH_BEAT_MV", reportVideoExported);
    once ("ACH_WINAMP_DJ", reportWinampUsed);
    once ("ACH_WINAMP_SKIN", reportWinampSkinApplied);
    once ("ACH_PET_HATCH", reportPetHatched);
    reportPetIntimacyLevel (2);
    once ("ACH_PET_BOND_LV3", [] { reportPetIntimacyLevel (3); });
    once ("ACH_PET_TOY_PLAY", reportPetToyPlayed);
    {
        auto analyser = std::make_unique<AnalyserHub>();
        TrackCardModule card (*analyser, true); // No real system media or sticky backup.
        card.setTrackTitle (card.getTrackTitle());
        once ("ACH_TRACK_CARD", [&] { card.setTrackTitle ("Achievement test"); });
        card.setProducerCredit ("Test");
        check (account.attempts[ids::trackCard] == 1, "title and credit award only once");
    }

    using PinkXP::SkinId;
    PinkXP::restoreSavedSkin ((int) SkinId::neon, 0, 0);
    PinkXP::restoreSavedSkin ((int) SkinId::chrome, 0, 1);
    check (props.getIntValue ("steam.skinsMask", 0) == 0, "restoring a saved appearance is not exploration");
    PinkXP::applySkinVariant (SkinId::pinkXP, 0);
    PinkXP::applySkinVariant (SkinId::pinkXP, 1);
    PinkXP::applySkinVariant (SkinId::pinkXP, 1);
    once ("ACH_SKIN_EXPLORER", [] { PinkXP::applySkin (SkinId::glass); });
    PinkXP::applySkinVariant (SkinId::chrome, 1);
    const int legacy = (1 << 0) | (1 << 9) | (1 << 3) | (1 << 10);
    check (props.getIntValue ("steam.skinsMask", 0) == legacy, "legacy variant bits remain stable");
    int expectedMask = legacy, bit = 11;
    for (const auto id : { SkinId::blueberryMD, SkinId::midnightVCD, SkinId::dolphinDeck,
                           SkinId::purikura, SkinId::basementRave, SkinId::flipPhone,
                           SkinId::airPop, SkinId::miniDV, SkinId::redline })
    {
        PinkXP::restoreSavedSkin ((int) id, -1, -1);
        check (props.getIntValue ("steam.skinsMask", 0) == expectedMask, "new saved styles never award exploration");
        PinkXP::restoreSavedSkin ((int) SkinId::glass, -1, -1);
        PinkXP::applySkin (id);
        expectedMask |= (1 << bit++);
        check (props.getIntValue ("steam.skinsMask", 0) == expectedMask, "new style gets its own bit");
    }
    check (account.attempts[ids::skinExplorer] == 1, "new styles preserve the single exploration award");
    reportBackdropSwitched (0);
    once ("ACH_TRANSPARENT_MODE", [] { PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent); });
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    for (int id : { -1, 0, 1, 1, 2, 3, 4 })
        reportLayoutPresetApplied (id);
    once ("ACH_PRESET_SWITCHER", [] { reportLayoutPresetApplied (5); });
    once ("ACH_STICK_DOCK", reportStickDockUsed);

    once ("ACH_FIRST_BOOT", reportFirstBoot);
    for (const auto* name : { "", "a/1.milk", "b/1.milk", "2.milk", "3.milk", "4.milk" })
        reportMilkdropPreset (name);
    once ("ACH_MILKDROP_DIVER", [] { reportMilkdropPreset ("5.milk"); });
    check (! library.saveTheme ("", PinkXP::getCurrentThemeSpec()), "invalid save is ignored");
    once ("ACH_PALETTE_SMITH", [&]
    {
        check (library.saveTheme ("Existing", PinkXP::getCurrentThemeSpec()), "overwrite temporary theme");
    });
    once ("ACH_CAPTURE", reportClipSaved);
    reportShortTermLufs (-14.0f, 5.0);
    reportShortTermLufs (-144.0f, 0.25);
    reportShortTermLufs (-24.0f, 0.25);
    reportShortTermLufs (-4.0f, 0.25);
    reportShortTermLufs (-14.0f, 0.25);
    once ("ACH_LOUDNESS_MASTER", [] { reportShortTermLufs (-14.0f, 0.25); });
    once ("ACH_ISAAC_DEPT_STORE", reportWebsiteVisited);
    for (int i = 0; i < 7199; ++i)
        sessionTick (5.0);
    sessionTick (4.0);
    check (getCumulativeRuntimeSeconds() == 35999.0, "marathon not earned a second early");
    once ("ACH_MARATHON", [] { sessionTick (1.0); });
    check (account.unlocked.size() == ids::kTotalAchievementCount && account.batches == 0,
           "all 19 unlocked individually without automatic backfill");
    detach();
}

void testReadinessAndRestart()
{
    account = {};
    account.online = false;
    juce::TemporaryFile temp;
    {
        juce::PropertiesFile props (temp.getFile(), options());
        props.setValue (pendingKey, "ACH_CAPTURE,ACH_UNKNOWN,ACH_CAPTURE");
        props.setValue ("steam.runtimeSeconds", 35994);
        attach (props);
        reportFirstBoot();
        reportClipSaved();
        sessionTick (500.0);
        check (getCumulativeRuntimeSeconds() == 35999.0, "suspended time capped at five seconds");
        check (props.getValue (pendingKey) == "ACH_CAPTURE", "pending names sanitized and boot kept in memory");
        for (int id : { 1, 2, 3, 4 })
        {
            reportMilkdropPreset (juce::String (id) + ".milk");
            reportLayoutPresetApplied (id);
        }
        reportSkinSwitched (0);
        reportSkinSwitched (1);
        detach();
    }
    account.online = true;
    account.ready = false;
    juce::PropertiesFile props (temp.getFile(), options());
    attach (props);
    reportFirstBoot();
    reportMilkdropPreset ("5.milk");
    reportLayoutPresetApplied (5);
    reportSkinSwitched (2);
    for (int i = 0; i < 200; ++i)
    {
        onSteamTick();
        sessionTick (1.0);
    }
    check (account.attempts.empty() && account.queries == 0, "queued without consuming attempts while stats load");
    account.ready = true;
    for (int i = 0; i < 10; ++i)
    {
        onSteamTick();
        sessionTick (1.0);
    }
    check (account.unlocked == std::set<std::string> { ids::firstBoot, ids::marathon, ids::capture,
                                                       ids::skinExplorer, ids::milkdropDiver, ids::presetSwitcher }
           && ! props.containsKey (pendingKey), "late stats replay boot, offline and cumulative progress");
    account.online = false;
    reportPetHatched();
    account.online = true;
    sessionTick (2.0);
    check (account.attempts[ids::petHatch] == 1 && ! props.containsKey (pendingKey),
           "in-session reconnect replays one-off events");
    detach();
}

void testFailures()
{
    account = {};
    juce::TemporaryFile temp;
    juce::PropertiesFile props (temp.getFile(), options());
    account.rejected = { ids::loudnessMaster, ids::firstBoot };
    attach (props);
    reportFirstBoot();
    for (int i = 0; i < 500; ++i)
        reportShortTermLufs (-14.0f, 0.25);
    sessionTick (1.0);
    check (account.attempts[ids::loudnessMaster] == 1 && account.attempts[ids::firstBoot] == 1
           && props.getValue (pendingKey) == ids::loudnessMaster, "high-rate reports latch once even on failure");
    account.rejected.erase (ids::firstBoot);
    for (int i = 0; i < 20; ++i)
        sessionTick (2.0);
    check (account.attempts[ids::loudnessMaster] == 4 && account.attempts[ids::firstBoot] == 2,
           "each item gets at most three retries");
    account.rejected.insert (ids::capture);
    reportClipSaved();
    account.rejected.clear();
    sessionTick (2.0);
    check (account.attempts[ids::capture] == 2 && account.attempts[ids::loudnessMaster] == 4
           && props.getValue (pendingKey) == ids::loudnessMaster, "separate budgets for unrelated achievements");
    detach();
    attach (props);
    check (account.attempts[ids::loudnessMaster] == 5 && ! props.containsKey (pendingKey),
           "exhausted events survive until next launch");
    detach();
}

void testCompletion()
{
    account = {};
    account.unlocked = { ids::firstBoot, ids::marathon, ids::milkdropDiver,
                         ids::paletteSmith, ids::capture, ids::loudnessMaster };
    juce::TemporaryFile temp;
    juce::PropertiesFile props (temp.getFile(), options());
    attach (props);
    account.online = false;
    reportWebsiteVisited();
    account.online = true;
    account.rejected = { ids::isaacDeptStore, ids::petToyPlay };
    sessionTick (2.0);
    check (account.unlocked.size() == 6 && account.batches == 0, "pending seventh cannot grant the bonus");
    account.rejected.erase (ids::isaacDeptStore);
    sessionTick (2.0);
    check (account.unlocked.size() == 18 && account.batches == 1, "confirmed seventh grants defined bonus IDs");
    account.rejected.clear();
    sessionTick (2.0);
    check (account.unlocked.size() == 19, "partial batch recovery");
    const auto probes = account.probes, queries = account.queries;
    for (int i = 0; i < 200; ++i)
    {
        onSteamTick();
        sessionTick (1.0);
    }
    check (account.probes == probes && account.queries == queries && account.batches == 1,
           "no further stats polling or bonuses after completion");
    detach();
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juce;
    y2k::steam::detail::installBackend (&mock);
    testIndividualPaths();
    testReadinessAndRestart();
    testFailures();
    testCompletion();
    y2k::steam::detail::installBackend (nullptr);
    juce::TemporaryFile temp;
    juce::PropertiesFile props (temp.getFile(), options());
    attach (props);
    reportPetHatched();
    detach();
    check (! props.containsKey (pendingKey), "non-Steam build never queues events");
    std::printf ("Achievement path failures: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
