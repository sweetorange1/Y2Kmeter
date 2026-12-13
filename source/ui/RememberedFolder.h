#pragma once

// ============================================================================
// source/ui/RememberedFolder.h
//   Unified per-slot last-used directory memory ("audio", "video", "preset",
//   "palette", "image").
//
//   Hermetic guarantee:
//     · Whenever Y2KM_TEST_MODE is active (non-empty and != "0"), stores and
//       reads strictly from an in-process static map — NEVER reads or writes
//       real %APPDATA%\Y2Kmeter or Y2Kmeter.uiPrefs.xml.
//     · In normal app runs, merges attribute `lastDir_<slot>` into
//       Y2Kmeter.uiPrefs.xml via y2k::prefs without clobbering sibling prefs.
// ============================================================================

#include <JuceHeader.h>

#include "source/ui/UiPrefs.h"

#include <cstdlib>
#include <map>
#include <mutex>

namespace PinkXP::RememberedFolder
{
namespace detail
{
    inline bool isTestOrBenchBinary() noexcept
    {
        static const bool sIsTestExe = []() -> bool
        {
            const auto exeName = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                     .getFileNameWithoutExtension()
                                     .toLowerCase();
            return exeName.endsWith ("_test")
                || exeName.endsWith ("_bench")
                || exeName == "y2kmeter_tests";
        }();
        return sIsTestExe;
    }

    inline bool isTestModeActive() noexcept
    {
        if (const char* env = std::getenv ("Y2KM_TEST_MODE"))
        {
            if (env[0] != '\0')
                return ! (env[0] == '0' && env[1] == '\0');
        }
        const auto jEnv = juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", "").trim();
        if (jEnv.isNotEmpty())
            return jEnv != "0";
        return isTestOrBenchBinary();
    }

    inline std::mutex& testMemoryMutex() noexcept
    {
        static std::mutex mtx;
        return mtx;
    }

    inline std::map<juce::String, juce::File>& testMemoryMap() noexcept
    {
        static std::map<juce::String, juce::File> mem;
        return mem;
    }

    inline juce::File resolveFallbackDir (const juce::File& fallbackDir)
    {
        if (fallbackDir != juce::File {})
        {
            if (fallbackDir.isDirectory())
                return fallbackDir;
            const auto parent = fallbackDir.getParentDirectory();
            if (parent != juce::File {} && parent.isDirectory())
                return parent;
        }
        const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
        if (home.isDirectory())
            return home;
        return fallbackDir;
    }

    inline juce::File getSubdirUiPrefsFile()
    {
        auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        dir = dir.getChildFile ("Application Support");
       #endif
        return dir.getChildFile ("Y2Kmeter").getChildFile ("Y2Kmeter.uiPrefs.xml");
    }

    inline juce::String readMergedUiPrefAttr (const juce::String& attrKey)
    {
        // Check canonical UiPrefs first, then <userApplicationDataDirectory>/Y2Kmeter/Y2Kmeter.uiPrefs.xml
        const auto v = y2k::prefs::getString (attrKey.toRawUTF8(), {}).trim();
        if (v.isNotEmpty())
            return v;

        const auto subFile = getSubdirUiPrefsFile();
        if (subFile.existsAsFile())
            if (auto xml = juce::parseXML (subFile))
                if (xml->hasAttribute (attrKey))
                    return xml->getStringAttribute (attrKey).trim();
        return {};
    }

    inline void writeMergedUiPrefAttr (const juce::String& attrKey, const juce::String& value)
    {
        // Merge into canonical Y2Kmeter.uiPrefs.xml without clobbering other XML attributes
        y2k::prefs::setString (attrKey.toRawUTF8(), value);

        // Also merge into <userApplicationDataDirectory>/Y2Kmeter/Y2Kmeter.uiPrefs.xml if that directory exists
        const auto subFile = getSubdirUiPrefsFile();
        const auto subDir  = subFile.getParentDirectory();
        if (subDir.isDirectory() || subDir.createDirectory())
        {
            std::unique_ptr<juce::XmlElement> xml;
            if (subFile.existsAsFile())
                xml = juce::parseXML (subFile);
            if (xml == nullptr || ! xml->hasTagName ("Y2KUiPrefs"))
                xml = std::make_unique<juce::XmlElement> ("Y2KUiPrefs");
            xml->setAttribute (attrKey, value);
            xml->writeTo (subFile);
        }
    }
} // namespace detail

// Slots: "audio", "video", "preset", "palette", "image"
inline juce::File get (const juce::String& slot, const juce::File& fallbackDir = {})
{
    const auto cleanSlot = slot.trim();
    if (cleanSlot.isEmpty())
        return detail::resolveFallbackDir (fallbackDir);

    if (detail::isTestModeActive())
    {
        std::lock_guard<std::mutex> lk (detail::testMemoryMutex());
        const auto& mem = detail::testMemoryMap();
        const auto it   = mem.find (cleanSlot);
        if (it != mem.end() && it->second != juce::File {} && it->second.isDirectory())
            return it->second;
        return detail::resolveFallbackDir (fallbackDir);
    }

    const juce::String attrKey = "lastDir_" + cleanSlot;
    const juce::String saved   = detail::readMergedUiPrefAttr (attrKey);
    if (saved.isNotEmpty() && juce::File::isAbsolutePath (saved))
    {
        const juce::File dir (saved);
        if (dir.isDirectory())
            return dir;
    }

    return detail::resolveFallbackDir (fallbackDir);
}

inline void set (const juce::String& slot, const juce::File& dirOrFile)
{
    const auto cleanSlot = slot.trim();
    if (cleanSlot.isEmpty() || dirOrFile == juce::File {})
        return;

    const juce::File dir = dirOrFile.isDirectory() ? dirOrFile : dirOrFile.getParentDirectory();
    if (dir == juce::File {} || ! dir.isDirectory())
        return;

    if (detail::isTestModeActive())
    {
        std::lock_guard<std::mutex> lk (detail::testMemoryMutex());
        detail::testMemoryMap()[cleanSlot] = dir;
        return;
    }

    const juce::String attrKey = "lastDir_" + cleanSlot;
    detail::writeMergedUiPrefAttr (attrKey, dir.getFullPathName());
}

inline void clearTestMemoryForTest()
{
    std::lock_guard<std::mutex> lk (detail::testMemoryMutex());
    detail::testMemoryMap().clear();
}

} // namespace PinkXP::RememberedFolder
