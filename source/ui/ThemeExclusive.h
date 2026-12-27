#pragma once
#include "source/ui/PinkXPStyle.h"

namespace y2k::exclusive
{
    // Visible style order, including both desktop and chrome variants.
    inline int index() noexcept
    {
        using Id = PinkXP::SkinId;
        const auto id = PinkXP::getCurrentSkin();
        switch (id)
        {
            case Id::pixelClassic: return 0;
            case Id::pinkXP: return PinkXP::getSkinVariant (id) == 1 ? 2 : 1;
            case Id::chrome: return PinkXP::getSkinVariant (id) == 1 ? 4 : 3;
            case Id::modern: return 5;
            case Id::glass: return 6;
            case Id::neon: return 7;
            case Id::crt: return 8;
            default: return PinkXP::isMillenniumSkin (id) ? static_cast<int> (id) : 0;
        }
    }
}
