#include "PluginProcessor.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/palette/ThemeLibrary.h"

#include <cmath>
#include <cstdio>

namespace
{
int failures = 0;

void check (bool condition, const char* message)
{
    if (! condition)
    {
        std::printf ("FAIL: %s\n", message);
        ++failures;
    }
}

juce::MemoryBlock encode (const juce::ValueTree& state)
{
    juce::MemoryBlock data;
    if (auto xml = state.createXml())
        juce::AudioProcessor::copyXmlToBinary (*xml, data);
    return data;
}

juce::ValueTree decode (const juce::MemoryBlock& data)
{
    if (auto xml = juce::AudioProcessor::getXmlFromBinary (data.getData(), (int) data.getSize()))
        return juce::ValueTree::fromXml (*xml);
    return {};
}

void testBackgroundPersistence (juce::AudioProcessor::WrapperType wrapper)
{
    juce::AudioProcessor::setTypeOfNextNewPlugin (wrapper);
    Y2KmeterAudioProcessor processor;
    // Use the same appearance as getStateInformation/setStateInformation. Each hosted
    // plug-in has its own UI context, while the standalone app uses the default.
    check ((processor.editorStyle != nullptr) == (wrapper != juce::AudioProcessor::wrapperType_Standalone),
           "hosted plugins own a private appearance");
    const juce::UICallbackContext::Scope styleScope (processor.editorStyle);
    processor.setSavedEditorSize (1440, 900);
    processor.setLayoutLocked (true);
    processor.setSavedLayoutXml ("<PBEQ_Layout><Module id=\"regression\" x=\"800\" y=\"600\" w=\"320\" h=\"160\"/></PBEQ_Layout>");
    PinkXP::applySkin (PinkXP::SkinId::neon);
    PinkXP::setTransparentOpacity (0.55f);

    for (const auto mode : { PinkXP::BackdropMode::normal, PinkXP::BackdropMode::greenScreen,
                             PinkXP::BackdropMode::transparent, PinkXP::BackdropMode::transparentClickThrough })
    {
        PinkXP::applyBackdropMode (mode);
        juce::MemoryBlock data;
        processor.getStateInformation (data);
        auto saved = decode (data);
        check (saved.hasType ("PBEQ_State"), "valid processor state");
        check (! saved.hasProperty ("backdropMode"), "background mode is never saved");
        check (PinkXP::getBackdropMode() == mode, "saving does not change the running background");
        check ((int) saved.getProperty ("skinId") == (int) PinkXP::SkinId::neon, "skin remains saved");
        check (std::abs ((double) saved.getProperty ("transparentOpacity") - 0.55) < 0.001,
               "opacity remains saved");
        check (saved.getChildWithName ("PBEQ_Layout").getNumChildren() == 1, "layout remains saved");

        if (wrapper == juce::AudioProcessor::wrapperType_Standalone)
            continue;

        for (int legacyMode = -1; legacyMode <= 3; ++legacyMode)
        {
            auto legacy = saved.createCopy();
            if (legacyMode >= 0)
                legacy.setProperty ("backdropMode", legacyMode, nullptr);
            const auto encoded = encode (legacy);
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparentClickThrough);
            processor.setSavedEditorSize (640, 420);
            processor.setLayoutLocked (false);
            processor.setStateInformation (encoded.getData(), (int) encoded.getSize());
            check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal, "loading resets background to Normal");
            check (PinkXP::getCurrentSkin() == PinkXP::SkinId::neon, "loading preserves saved skin");
            check (processor.getSavedEditorWidth() == 1440 && processor.getSavedEditorHeight() == 900,
                   "loading preserves editor dimensions");
            check (processor.getLayoutLocked(), "loading preserves layout lock");
            check (processor.getSavedLayoutXml().contains ("regression"), "loading preserves module layout");
            check (std::abs (PinkXP::getTransparentOpacity() - 0.55f) < 0.001f, "loading preserves opacity");
        }
    }

    if (wrapper != juce::AudioProcessor::wrapperType_Standalone)
    {
        juce::ValueTree oldState ("PBEQ_State");
        oldState.setProperty ("skinId", 7, nullptr);
        const auto oldData = encode (oldState);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        processor.setStateInformation (oldData.getData(), (int) oldData.getSize());
        check (PinkXP::getCurrentSkin() == PinkXP::SkinId::pinkXP, "legacy green-screen skin becomes PinkXP");
        check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal, "legacy skin does not enable green screen");

        const auto invalidData = encode (juce::ValueTree ("InvalidState"));
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        processor.setStateInformation (invalidData.getData(), (int) invalidData.getSize());
        check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::transparent, "invalid state does not change background");
    }
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI initialise;
    PinkXP::ThemeLibrary::instance().setLibraryFile (
        juce::File::getCurrentWorkingDirectory().getChildFile ("background-state-test.themeLibrary.xml"));
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
    testBackgroundPersistence (juce::AudioProcessor::wrapperType_VST3);
    check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::greenScreen, "VST3 leaves the global backdrop intact");
    testBackgroundPersistence (juce::AudioProcessor::wrapperType_AudioUnit);
    check (PinkXP::getBackdropMode() == PinkXP::BackdropMode::greenScreen, "AU leaves the global backdrop intact");
    testBackgroundPersistence (juce::AudioProcessor::wrapperType_Standalone);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    std::printf (failures == 0 ? "ALL_OK\n" : "FAILED: %d checks\n", failures);
    return failures == 0 ? 0 : 1;
}
