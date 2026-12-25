#pragma once

#include <JuceHeader.h>
#include <mutex>

namespace y2k::milkdrop
{
// The full VST3 and AU share presets with the mandatory app. A DAW can load
// either plug-in before the app has ever opened a MilkDrop view. Only try this
// after the user, legacy and plug-in-local locations have been checked.
inline juce::File findInstalledMacPresets (const juce::File& applications,
                                         const juce::File& userPresets)
{
    if (applications == juce::File{} || userPresets == juce::File{})
        return {};

    const auto hasPresets = [] (const juce::File& dir)
    {
        if (! dir.isDirectory())
            return false;
        return juce::RangedDirectoryIterator (dir, false, "*.milk", juce::File::findFiles)
               != juce::RangedDirectoryIterator();
    };

    static std::mutex firstUse;
    const std::lock_guard<std::mutex> lock (firstUse);
    if (hasPresets (userPresets))
        return userPresets;
    const auto nested = userPresets.getChildFile ("milkdrop_presets");
    if (hasPresets (nested))
        return nested;

    const auto assets = applications.getChildFile ("Y2Kmeter.app/Contents/Resources/assets");
    const auto loose = assets.getChildFile ("milkdrop_presets");
    if (hasPresets (loose))
        return loose;

    // The installer compacts the loose build tree with ditto. Accept archives
    // with or without a parent directory, and never replace user files.
    const auto archive = assets.getChildFile ("milkdrop_presets.zip");
    if (! archive.existsAsFile())
        return {};

    juce::ZipFile zip (archive);
    if (zip.getNumEntries() == 0)
        return {};

    // Scanners accept a directory containing even one .milk. Publish a fresh
    // library in one rename so a second instance never sees a partial list.
    // Keep the temporary name within the length of "milkdrop_presets".
    const auto stage = userPresets.getParentDirectory().getNonexistentChildFile (
        ".md-" + juce::Uuid().toString().substring (0, 12), {});
    const juce::ScopeGuard cleanup { [&] { stage.deleteRecursively(); } };
    if (zip.uncompressTo (stage, false).failed())
        return {};

    auto library = stage;
    if (! hasPresets (library))
    {
        library = stage.getChildFile ("milkdrop_presets");
        if (! hasPresets (library))
            return {};
    }

    if (! userPresets.exists() && library.moveFileTo (userPresets))
        return userPresets;
    if (hasPresets (userPresets))
        return userPresets;

    // Keep unrelated files already in the user folder, including old metadata.
    if (userPresets.isDirectory() && ! nested.exists() && library.moveFileTo (nested))
        return nested;
    return hasPresets (nested) ? nested : juce::File{};
}
}
