#pragma once

#include "source/ui/PinkXPStyle.h"

namespace y2k::test
{
// GUI tests may create controls without opening an editor, or load more
// fonts after the last editor closed. Drop the references while JUCE's
// CoreText locks are still alive, including on early returns.
struct ScopedTestGui final
{
    ~ScopedTestGui()
    {
        PinkXP::initCustomTypeface (nullptr);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        PinkXP::releaseTypefaceCache();
    }

private:
    juce::ScopedJuceInitialiser_GUI initialiser;
};
}
