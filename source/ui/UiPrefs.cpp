#include "source/ui/UiPrefs.h"

#include <cstdlib>
#include <mutex>
#include <string>
#include <unordered_map>

namespace y2k::prefs
{
    namespace
    {
        constexpr const char* kRootTag = "Y2KUiPrefs";

        bool isHermeticTestMode()
        {
            if (const char* env = std::getenv ("Y2KM_TEST_MODE"))
                if (env[0] != '\0' && std::strcmp (env, "0") != 0)
                    return true;
            const auto exeName = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                     .getFileNameWithoutExtension().toLowerCase();
            return exeName.endsWith ("_test") || exeName.endsWith ("_bench") || exeName.contains ("y2kmeter_tests");
        }

        std::mutex& testStoreMutex()
        {
            static std::mutex m;
            return m;
        }

        std::unordered_map<std::string, juce::String>& testStore()
        {
            static std::unordered_map<std::string, juce::String> store;
            return store;
        }

        std::unique_ptr<juce::XmlElement> loadRoot()
        {
            const auto f = getPrefsFile();
            if (f.existsAsFile())
                if (auto xml = juce::parseXML (f))
                    if (xml->hasTagName (kRootTag))
                        return xml;
            return {};
        }

        void writeAttribute (const char* key, const juce::String& value)
        {
            if (key == nullptr || key[0] == '\0')
                return;

            if (isHermeticTestMode())
            {
                const std::lock_guard<std::mutex> lock (testStoreMutex());
                testStore()[std::string (key)] = value;
                return;
            }

            auto xml = loadRoot();
            if (xml == nullptr)
                xml = std::make_unique<juce::XmlElement> (kRootTag);

            xml->setAttribute (key, value);

            const auto f = getPrefsFile();
            const auto parent = f.getParentDirectory();
            if (! parent.isDirectory())
                parent.createDirectory();
            xml->writeTo (f);
        }
    }

    juce::File getPrefsFile()
    {
        auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        dir = dir.getChildFile ("Application Support");
       #endif
        return dir.getChildFile ("Y2Kmeter.uiPrefs.xml");
    }

    juce::String getString (const char* key, const juce::String& defaultValue)
    {
        if (key == nullptr || key[0] == '\0')
            return defaultValue;

        if (isHermeticTestMode())
        {
            const std::lock_guard<std::mutex> lock (testStoreMutex());
            const auto& store = testStore();
            const auto it = store.find (std::string (key));
            return it != store.end() ? it->second : defaultValue;
        }

        if (auto xml = loadRoot())
            if (xml->hasAttribute (key))
                return xml->getStringAttribute (key);
        return defaultValue;
    }

    void setString (const char* key, const juce::String& value)
    {
        writeAttribute (key, value);
    }

    bool getBool (const char* key, bool defaultValue)
    {
        if (key == nullptr || key[0] == '\0')
            return defaultValue;

        if (isHermeticTestMode())
        {
            const std::lock_guard<std::mutex> lock (testStoreMutex());
            const auto& store = testStore();
            const auto it = store.find (std::string (key));
            if (it == store.end())
                return defaultValue;
            return it->second == "1" || it->second.equalsIgnoreCase ("true");
        }

        if (auto xml = loadRoot())
            if (xml->hasAttribute (key))
                return xml->getBoolAttribute (key, defaultValue);
        return defaultValue;
    }

    void setBool (const char* key, bool value)
    {
        writeAttribute (key, value ? "1" : "0");
    }
}
