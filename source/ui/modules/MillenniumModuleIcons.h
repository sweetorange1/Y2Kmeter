#pragma once

#include "source/ui/Millennium.h"

namespace PinkXP::Millennium
{
    // The Add menu and the window caption share the device's module symbol.
    // Caption overrides are user choices and are resolved only by the caption.
    void drawModuleMark (juce::Graphics&, Box, ModuleType, juce::Colour foreground, juce::Colour surface);
    void drawModuleCaption (juce::Graphics&, Box, const juce::String& title, float fontHeight,
                            ModuleType, int rightInsetAt100Percent);
}
