#pragma once

#include <cstdlib>
#include <string>
#include <string_view>

namespace y2k::steam::detail
{
    // macOS launches from Steam inherit the application ID. Finder and
    // LaunchAgents can run the same signed bundle without joining Steam.
    inline bool hasSteamLaunchEnvironment (unsigned int appId)
    {
        if (appId == 0)
            return false;

        const auto expected = std::to_string (appId);
        const auto matches = [&expected] (const char* name)
        {
            const auto* raw = std::getenv (name);
            if (raw == nullptr)
                return false;

            const std::string_view value (raw);
            const auto start = value.find_first_not_of (" \t");
            if (start == std::string_view::npos)
                return false;
            const auto end = value.find_last_not_of (" \t");
            return value.substr (start, end - start + 1) == expected;
        };
        return matches ("SteamAppId") || matches ("SteamGameId");
    }
}
