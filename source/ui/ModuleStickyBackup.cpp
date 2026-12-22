#include "source/ui/ModuleStickyBackup.h"

#include <algorithm>
#include <mutex>
#include <vector>

namespace y2k::ui
{

namespace
{
    struct StickyBackupConfig
    {
        std::mutex               mtx;
        bool                     enabled = true;
        juce::File               overrideFile;
        std::vector<const void*> trackCardInstances;
        std::vector<const void*> notesInstances;
    };

    StickyBackupConfig& config()
    {
        static StickyBackupConfig cfg;
        return cfg;
    }

    thread_local int gSuppressDepth      = 0;
    thread_local int gWriteSuppressDepth = 0;
    thread_local int gWorkshopApplyDepth = 0;

    bool isTestOrBenchExecutable()
    {
        static const bool sIsTestExe = []() -> bool
        {
            const auto exeName = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                     .getFileNameWithoutExtension()
                                     .toLowerCase();
            return exeName.endsWith ("_test") || exeName.endsWith ("_bench")
                || exeName.contains ("y2kmeter_tests");
        }();
        return sIsTestExe;
    }

    juce::File resolveDefaultBackupFile()
    {
        auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        dir = dir.getChildFile ("Application Support");
       #endif
        return dir.getChildFile ("Y2Kmeter").getChildFile ("module_sticky_backup.settings");
    }

    juce::ValueTree readRootTreeUnlocked (const juce::File& file)
    {
        if (file == juce::File() || ! file.existsAsFile())
            return juce::ValueTree ("Y2KModuleStickyBackup");

        if (auto xml = juce::parseXML (file))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            if (tree.isValid() && tree.hasType ("Y2KModuleStickyBackup"))
                return tree;
        }
        return juce::ValueTree ("Y2KModuleStickyBackup");
    }

    void writeRootTreeAtomicUnlocked (const juce::File& file, const juce::ValueTree& root)
    {
        if (file == juce::File())
            return;

        file.getParentDirectory().createDirectory();
        if (auto xml = root.createXml())
        {
            juce::TemporaryFile tmp (file);
            if (tmp.getFile().replaceWithText (xml->toString(), false, false, "\n"))
                tmp.overwriteTargetFileWithTemporary();
        }
    }
} // namespace

ModuleStickyBackup::ScopedSuppress::ScopedSuppress() noexcept
{
    ++gSuppressDepth;
}

ModuleStickyBackup::ScopedSuppress::~ScopedSuppress() noexcept
{
    if (gSuppressDepth > 0)
        --gSuppressDepth;
}

bool ModuleStickyBackup::isSuppressed() noexcept
{
    return gSuppressDepth > 0;
}

ModuleStickyBackup::ScopedWriteSuppress::ScopedWriteSuppress() noexcept
{
    ++gWriteSuppressDepth;
}

ModuleStickyBackup::ScopedWriteSuppress::~ScopedWriteSuppress() noexcept
{
    if (gWriteSuppressDepth > 0)
        --gWriteSuppressDepth;
}

bool ModuleStickyBackup::isWriteSuppressed() noexcept
{
    return gWriteSuppressDepth > 0;
}

ModuleStickyBackup::ScopedWorkshopApply::ScopedWorkshopApply() noexcept
{
    ++gWorkshopApplyDepth;
}

ModuleStickyBackup::ScopedWorkshopApply::~ScopedWorkshopApply() noexcept
{
    if (gWorkshopApplyDepth > 0)
        --gWorkshopApplyDepth;
}

bool ModuleStickyBackup::isWorkshopApplyActive() noexcept
{
    return gWorkshopApplyDepth > 0;
}

void ModuleStickyBackup::setEnabled (bool enabled) noexcept
{
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    c.enabled = enabled;
}

bool ModuleStickyBackup::isEnabled() noexcept
{
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    return c.enabled;
}

void ModuleStickyBackup::setFileOverride (const juce::File& file)
{
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    c.overrideFile = file;
}

juce::File ModuleStickyBackup::getFile()
{
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    if (c.overrideFile != juce::File())
        return c.overrideFile;
    return resolveDefaultBackupFile();
}

bool ModuleStickyBackup::isEffectiveDiskIoAllowed() noexcept
{
    if (isSuppressed())
        return false;

    bool hasOverride = false;
    {
        auto& c = config();
        std::lock_guard<std::mutex> lk (c.mtx);
        if (! c.enabled)
            return false;
        hasOverride = (c.overrideFile != juce::File());
    }

    if (hasOverride)
        return true;

    // Never touch real %APPDATA% when running under Y2KM_TEST_MODE=1 or headless CTest / benchmark binaries
    if (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", "").trim() == "1")
        return false;
    if (isTestOrBenchExecutable())
        return false;

    return true;
}

bool ModuleStickyBackup::hasSavedTrackCard()
{
    if (! isEffectiveDiskIoAllowed())
        return false;

    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    const auto file = (c.overrideFile != juce::File()) ? c.overrideFile : resolveDefaultBackupFile();
    const auto root = readRootTreeUnlocked (file);
    return root.getChildWithName ("TrackCard").isValid();
}

bool ModuleStickyBackup::loadTrackCard (TrackCardData& out)
{
    out = TrackCardData {};
    if (! isEffectiveDiskIoAllowed())
        return false;

    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    const auto file = (c.overrideFile != juce::File()) ? c.overrideFile : resolveDefaultBackupFile();
    const auto root = readRootTreeUnlocked (file);
    const auto tc   = root.getChildWithName ("TrackCard");
    if (! tc.isValid())
        return false;

    out.valid            = true;
    out.trackTitle       = tc.getProperty ("trackTitle",       "UNTITLED PROJECT").toString().substring (0, 80);
    out.producerCredit   = tc.getProperty ("producerCredit",   "PROD. BY @Y2K").toString().substring (0, 60);
    out.customBpm        = tc.getProperty ("customBpm",        "").toString().trim().substring (0, 16);
    out.customKey        = tc.getProperty ("customKey",        "").toString().trim().substring (0, 16);
    out.style            = juce::jlimit (0, 5, (int) tc.getProperty ("style", 0));
    out.coverStyle       = juce::jlimit (0, 5, (int) tc.getProperty ("coverStyle", 0));
    out.vinylSpin        = juce::jlimit (0, 2, (int) tc.getProperty ("vinylSpin", 0));
    out.fontScale        = juce::jlimit (70.0f, 180.0f, (float) (double) tc.getProperty ("fontScale", 100.0));
    out.showBpmKey       = (bool) tc.getProperty ("showBpmKey",       true);
    out.showTransportBar = (bool) tc.getProperty ("showTransportBar", true);
    out.showCoverSlot    = (bool) tc.getProperty ("showCoverSlot",    true);
    out.pixelCoverFilter = (bool) tc.getProperty ("pixelCoverFilter", false);
    out.followSystem     = (bool) tc.getProperty ("followSystem",     false);
    out.coverArtPngB64   = tc.getProperty ("coverArtPngB64", "").toString();
    return true;
}

void ModuleStickyBackup::saveTrackCard (const TrackCardData& data)
{
    if (! isEffectiveDiskIoAllowed() || isWriteSuppressed() || isWorkshopApplyActive())
        return;

    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    const auto file = (c.overrideFile != juce::File()) ? c.overrideFile : resolveDefaultBackupFile();
    auto root = readRootTreeUnlocked (file);

    auto existing = root.getChildWithName ("TrackCard");
    if (existing.isValid())
        root.removeChild (existing, nullptr);

    juce::ValueTree tc ("TrackCard");
    tc.setProperty ("trackTitle",       data.trackTitle.substring (0, 80),        nullptr);
    tc.setProperty ("producerCredit",   data.producerCredit.substring (0, 60),    nullptr);
    tc.setProperty ("customBpm",        data.customBpm.trim().substring (0, 16),  nullptr);
    tc.setProperty ("customKey",        data.customKey.trim().substring (0, 16),  nullptr);
    tc.setProperty ("style",            juce::jlimit (0, 5, data.style),          nullptr);
    tc.setProperty ("coverStyle",       juce::jlimit (0, 5, data.coverStyle),     nullptr);
    tc.setProperty ("vinylSpin",        juce::jlimit (0, 2, data.vinylSpin),      nullptr);
    tc.setProperty ("fontScale",        juce::jlimit (70.0f, 180.0f, data.fontScale), nullptr);
    tc.setProperty ("showBpmKey",       data.showBpmKey,                          nullptr);
    tc.setProperty ("showTransportBar", data.showTransportBar,                    nullptr);
    tc.setProperty ("showCoverSlot",    data.showCoverSlot,                       nullptr);
    tc.setProperty ("pixelCoverFilter", data.pixelCoverFilter,                    nullptr);
    tc.setProperty ("followSystem",     data.followSystem,                        nullptr);
    if (data.coverArtPngB64.isNotEmpty() && data.coverArtPngB64.length() <= 262144)
        tc.setProperty ("coverArtPngB64", data.coverArtPngB64, nullptr);
    root.appendChild (tc, nullptr);

    writeRootTreeAtomicUnlocked (file, root);
}

bool ModuleStickyBackup::hasSavedNotes()
{
    if (! isEffectiveDiskIoAllowed())
        return false;

    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    const auto file = (c.overrideFile != juce::File()) ? c.overrideFile : resolveDefaultBackupFile();
    const auto root = readRootTreeUnlocked (file);
    return root.getChildWithName ("Notes").isValid();
}

bool ModuleStickyBackup::loadNotes (NotesData& out)
{
    out = NotesData {};
    if (! isEffectiveDiskIoAllowed())
        return false;

    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    const auto file = (c.overrideFile != juce::File()) ? c.overrideFile : resolveDefaultBackupFile();
    const auto root = readRootTreeUnlocked (file);
    const auto nt   = root.getChildWithName ("Notes");
    if (! nt.isValid())
        return false;

    out.valid    = true;
    out.text     = nt.getProperty ("text", "").toString();
    out.noteSize = juce::jlimit (10.0f, 32.0f, (float) (double) nt.getProperty ("noteSize", 15.0));
    return true;
}

void ModuleStickyBackup::saveNotes (const NotesData& data)
{
    if (! isEffectiveDiskIoAllowed() || isWriteSuppressed() || isWorkshopApplyActive())
        return;

    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    const auto file = (c.overrideFile != juce::File()) ? c.overrideFile : resolveDefaultBackupFile();
    auto root = readRootTreeUnlocked (file);

    auto existing = root.getChildWithName ("Notes");
    if (existing.isValid())
        root.removeChild (existing, nullptr);

    juce::ValueTree nt ("Notes");
    nt.setProperty ("text",     data.text,                                nullptr);
    nt.setProperty ("noteSize", juce::jlimit (10.0f, 32.0f, data.noteSize), nullptr);
    root.appendChild (nt, nullptr);

    writeRootTreeAtomicUnlocked (file, root);
}

void ModuleStickyBackup::clearFileForTest()
{
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    if (c.overrideFile != juce::File() && c.overrideFile.existsAsFile())
        c.overrideFile.deleteFile();
}

bool ModuleStickyBackup::registerTrackCard (const void* instancePtr)
{
    if (instancePtr == nullptr)
        return false;
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    auto& vec = c.trackCardInstances;
    if (std::find (vec.begin(), vec.end(), instancePtr) == vec.end())
        vec.push_back (instancePtr);
    return (! vec.empty() && vec.front() == instancePtr);
}

void ModuleStickyBackup::unregisterTrackCard (const void* instancePtr)
{
    if (instancePtr == nullptr)
        return;
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    auto& vec = c.trackCardInstances;
    vec.erase (std::remove (vec.begin(), vec.end(), instancePtr), vec.end());
}

bool ModuleStickyBackup::isPrimaryTrackCard (const void* instancePtr)
{
    if (instancePtr == nullptr)
        return false;
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    return (! c.trackCardInstances.empty() && c.trackCardInstances.front() == instancePtr);
}

int ModuleStickyBackup::getLiveTrackCardCountForTest()
{
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    return (int) c.trackCardInstances.size();
}

bool ModuleStickyBackup::registerNotes (const void* instancePtr)
{
    if (instancePtr == nullptr)
        return false;
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    auto& vec = c.notesInstances;
    if (std::find (vec.begin(), vec.end(), instancePtr) == vec.end())
        vec.push_back (instancePtr);
    return (! vec.empty() && vec.front() == instancePtr);
}

void ModuleStickyBackup::unregisterNotes (const void* instancePtr)
{
    if (instancePtr == nullptr)
        return;
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    auto& vec = c.notesInstances;
    vec.erase (std::remove (vec.begin(), vec.end(), instancePtr), vec.end());
}

bool ModuleStickyBackup::isPrimaryNotes (const void* instancePtr)
{
    if (instancePtr == nullptr)
        return false;
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    return (! c.notesInstances.empty() && c.notesInstances.front() == instancePtr);
}

int ModuleStickyBackup::getLiveNotesCountForTest()
{
    auto& c = config();
    std::lock_guard<std::mutex> lk (c.mtx);
    return (int) c.notesInstances.size();
}

} // namespace y2k::ui
