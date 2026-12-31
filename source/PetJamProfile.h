#pragma once

#include <juce_core/juce_core.h>

namespace y2k::profile
{
#if defined(Y2K_PETJAM_INTEGRATED)
inline bool isQa()
{
    static const bool qa = juce::SystemStats::getEnvironmentVariable ("Y2K_JAM_QA", {}) == "1";
    return qa;
}

inline const char* previewFolder()
{
    return isQa() ? "Y2Kmeter_Rooms_R32_QA" : "Y2Kmeter_Rooms_R32";
}
#endif

// Keep the original relative paths under a private root. Do not redirect the
// process environment: native file pickers and child applications must still
// see the user's own Windows folders.
inline juce::File appDataRoot()
{
    auto root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (root != juce::File())
        root = root.getChildFile (previewFolder());
   #endif
    return root;
}
}
