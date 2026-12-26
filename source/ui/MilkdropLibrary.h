#pragma once

#include "source/ui/MilkdropPresetTags.h"
#include <JuceHeader.h>

namespace y2k::milkdrop
{
// Saved layouts and DAW automation address the original directory by slot.
// Its lexical order includes 13 five-digit outliers. A natural sort would
// change those slots too. Append just the new five-digit range after 9999.
inline void sortPresetPaths (juce::StringArray& paths, bool favourites)
{
    paths.sort (false);
    if (favourites || paths.size() < 2)
        return;
    std::stable_partition (paths.begin(), paths.end(), [] (const juce::String& path)
    {
        const auto name = extractPresetFileNameView (path.toRawUTF8());
        return name.size() < 6 || name[5] != '_' || name.substr (0, 5) < "10000"
               || name.substr (0, 5) > "21403" || ! lookupShippedPresetTags (name);
    });
}

// Only upgrade recognisable old bundles. Preserve private libraries, likes,
// edits and intentional deletions of old files. Write the sentinel last so
// interrupted upgrades can resume on the next launch.
inline bool needsLibraryExpansion (const juce::File& library, bool presets)
{
    return ! library.getChildFile (presets ? "21403_Zylot_Rovastar_Sullys_Trip_The_Worstest_Mix.milk"
                                           : "worms.jpg").existsAsFile()
        && library.getChildFile (presets ? "9921_doqumentalryphilm.milk" : "bw3.jpg").existsAsFile()
        && library.getChildFile (presets ? "58797_136.milk" : "fire_alpha.jpg").existsAsFile();
}

inline bool isExpansionAsset (const juce::String& name, bool presets)
{
    if (! presets)
    {
        static const juce::StringArray textures { "ADC.JPG", "Altfriends.jpg", "COVER.jpg", "M.tga",
            "OIchess1.jpg", "cartunemask1.png", "cells.png", "houscat.jpg", "mcode1.jpg",
            "noise_hq.png", "noise_lq.png", "notthat.png", "project.tga", "smokingdeath.jpg", "worms.jpg" };
        return textures.contains (name);
    }
    const int n = name.getIntValue();
    return n >= 9922 && n <= 21403 && lookupShippedPresetTags (name.toRawUTF8()) != 0;
}

inline bool expandLibraryFromAssets (const juce::File& library, const juce::File& assets, bool presets)
{
    const juce::String folder = presets ? "milkdrop_presets" : "milkdrop_textures";
    const juce::String sentinel = presets ? "21403_Zylot_Rovastar_Sullys_Trip_The_Worstest_Mix.milk" : "worms.jpg";
    const auto loose = assets.getChildFile (folder);
    if (loose.getChildFile (sentinel).existsAsFile())
    {
        auto copyMissing = [&] (const juce::File& src)
        {
            const auto dest = library.getChildFile (src.getFileName());
            return dest.exists() || src.copyFileTo (dest);
        };
        for (const auto& entry : juce::RangedDirectoryIterator (loose, false, "*", juce::File::findFiles))
        {
            const auto file = entry.getFile();
            const auto name = file.getFileName();
            if (name != sentinel && isExpansionAsset (name, presets) && ! copyMissing (file))
                return false;
        }
        return copyMissing (loose.getChildFile (sentinel));
    }

    const auto archive = assets.getChildFile (folder + ".zip");
    if (! archive.existsAsFile())
        return false;
    juce::ZipFile zip (archive);
    const auto prefix = zip.getIndexOfFileName (sentinel) >= 0 ? juce::String{} : folder + "/";
    const int last = zip.getIndexOfFileName (prefix + sentinel);
    if (last < 0)
        return false;
    const auto dest = prefix.isEmpty() ? library : library.getParentDirectory();
    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        const auto* item = zip.getEntry (i);
        const auto name = item->filename.substring (prefix.length());
        if (i != last && item->filename.startsWith (prefix) && ! item->isSymbolicLink
            && ! name.containsAnyOf ("/\\:") && isExpansionAsset (name, presets)
            && zip.uncompressEntry (i, dest, false).failed())
            return false;
    }
    return ! zip.getEntry (last)->isSymbolicLink && zip.uncompressEntry (last, dest, false).wasOk();
}

// Steam Standalone ships and updates loose assets/<subdir> directly beside
// Y2Kmeter.exe. Prefer it ahead of %APPDATA%\Y2Kmeter\<subdir> so stale
// non-Steam installer files cannot shadow Steam updates and launch never
// blocks copying 11k+ files onto C:. Non-Steam / VST3 pass steamLinked=false.
inline juce::File findSteamManagedAssetsDir (const juce::File& exeDir,
                                             const juce::String& subdir,
                                             bool steamLinked)
{
    if (! steamLinked || (subdir != "milkdrop_presets" && subdir != "milkdrop_textures"))
        return {};
    const auto candidate = exeDir.getChildFile ("assets").getChildFile (subdir);
    if (! candidate.isDirectory())
        return {};
    const bool valid = (subdir == "milkdrop_presets")
        ? (juce::RangedDirectoryIterator (candidate, false, "*.milk", juce::File::findFiles)
           != juce::RangedDirectoryIterator())
        : (candidate.getNumberOfChildFiles (juce::File::findFiles) > 0);
    return valid ? candidate : juce::File{};
}

inline juce::File existingMilkdropLibrary (const juce::File& dir, const juce::String& subdir)
{
    const bool presets = subdir == "milkdrop_presets";
    if (! needsLibraryExpansion (dir, presets))
        return dir;
    static std::mutex upgrade;
    const std::lock_guard<std::mutex> lock (upgrade);
    if (! needsLibraryExpansion (dir, presets))
        return dir;
    const auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
   #if JUCE_MAC
    const auto bundle = juce::File::getSpecialLocation (juce::File::currentApplicationFile);
    for (const auto& assets : { exeDir.getParentDirectory().getChildFile ("Resources/assets"),
                                bundle.getChildFile ("Contents/Resources/assets"),
                                juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory)
                                    .getChildFile ("Y2Kmeter.app/Contents/Resources/assets") })
        if (expandLibraryFromAssets (dir, assets, presets))
            break;
   #elif JUCE_WINDOWS
    // Steam ships both loose directories. The standalone installer already
    // deploys its archives directly into AppData. Never search parent folders.
    expandLibraryFromAssets (dir, exeDir.getChildFile ("assets"), presets);
   #endif
    return dir;
}
}
