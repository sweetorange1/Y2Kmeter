// SDK-free. Environment changes are confined to this test process.
#include "source/steam/SteamLaunchEnvironment.h"
#include "source/steam/Y2KSteam.h"
#include "source/steam/Y2KWorkshop.h"

#include <cstdio>

namespace
{
    bool setVariable (const char* name, const char* value)
    {
       #if defined(_WIN32)
        return ::_putenv_s (name, value != nullptr ? value : "") == 0;
       #else
        return (value != nullptr ? ::setenv (name, value, 1) : ::unsetenv (name)) == 0;
       #endif
    }
}

int main()
{
    namespace steam = y2k::steam;
    constexpr unsigned int appId = steam::workshop::kAppId;
    struct Launch { const char* app; const char* game; bool connect; };
    const Launch cases[] {
        { nullptr, nullptr, false },
        { "4972120", nullptr, true },
        { nullptr, "4972120", true },
        { "4972120", "4972120", true },
        { " 4972120\t", nullptr, true },
        { "730", "730", false },
        { "49721201", "04972120", false },
        { "4972120\n", "4972120abc", false },
        { " ", "\t", false }
    };
    int count = 0;
    for (const auto& launch : cases)
    {
        ++count;
        if (! setVariable ("SteamAppId", launch.app) || ! setVariable ("SteamGameId", launch.game)
            || steam::detail::hasSteamLaunchEnvironment (appId) != launch.connect)
        {
            std::fprintf (stderr, "Steam launch environment case %d failed\n", count);
            return 1;
        }
        // A host inheriting Steam variables cannot activate an unlinked plug-in.
        if (steam::backendLinked() || steam::initialise() || steam::available()
            || steam::workshop::backendLinked() || steam::workshop::available())
            return 2;
    }
    if (! setVariable ("SteamAppId", "4972120"))
        return 3;
    steam::Backend backend {};
    backend.initialise = [] { return steam::detail::hasSteamLaunchEnvironment (steam::workshop::kAppId); };
    steam::detail::installBackend (&backend);
    const bool ok = steam::initialise() && ! steam::initialise (true);
    steam::detail::installBackend (nullptr);
    if (! ok)
        return 4;
    std::printf ("PASS %d launch environments, Steam and Workshop isolation, explicit skip\n", count);
    return 0;
}
