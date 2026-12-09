#include "source/ui/modules/winamp/WinampMediaSources.h"
#include "source/ui/modules/winamp/WinampRadioStream.h"

#include <algorithm>
#include <mutex>
#include <random>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace y2k::winamp
{

namespace
{
    constexpr int    kMediaHttpTimeoutMs = 5500;
    constexpr size_t kMaxRemoteJsonBytes = 1536 * 1024;

    struct ActiveStreamRegistry
    {
        struct WorkerSlot
        {
            std::thread                        thread;
            std::shared_ptr<std::atomic<bool>> done;
        };

        std::mutex mutex;
        bool       shuttingDown = false;
        std::vector<std::shared_ptr<juce::WebInputStream>> streams;

        std::mutex              workersMutex;
        std::vector<WorkerSlot> workers;

        bool tryAdd (const std::shared_ptr<juce::WebInputStream>& s,
                     const std::function<bool()>& isCancelled)
        {
            std::lock_guard<std::mutex> lock (mutex);
            if (shuttingDown || (isCancelled && isCancelled()))
                return false;
            streams.push_back (s);
            return true;
        }

        void remove (const juce::WebInputStream* raw)
        {
            std::lock_guard<std::mutex> lock (mutex);
            streams.erase (std::remove_if (streams.begin(), streams.end(),
                                           [raw] (const auto& p) { return p.get() == raw; }),
                           streams.end());
        }

        void reapFinishedWorkersLocked()
        {
            auto it = workers.begin();
            while (it != workers.end())
            {
                if (it->done != nullptr && it->done->load (std::memory_order_acquire))
                {
                    if (it->thread.joinable())
                        it->thread.join();
                    it = workers.erase (it);
                }
                else
                {
                    ++it;
                }
            }
        }

        void spawnWorker (std::function<void()> task)
        {
            std::lock_guard<std::mutex> lk (workersMutex);
            reapFinishedWorkersLocked();
            {
                std::lock_guard<std::mutex> slk (mutex);
                if (shuttingDown)
                    return;
            }
            auto doneFlag = std::make_shared<std::atomic<bool>> (false);
            WorkerSlot slot;
            slot.done = doneFlag;
            slot.thread = std::thread ([fn = std::move (task), doneFlag]() mutable
            {
                if (fn)
                    fn();
                doneFlag->store (true, std::memory_order_release);
            });
            workers.push_back (std::move (slot));
        }

        void cancelAllAsync()
        {
            std::vector<std::shared_ptr<juce::WebInputStream>> snap;
            {
                std::lock_guard<std::mutex> lock (mutex);
                snap.swap (streams);
            }
            if (! snap.empty())
            {
                spawnWorker ([snap = std::move (snap)]() mutable
                {
                    for (auto& s : snap)
                        if (s != nullptr)
                            s->cancel();
                });
            }
        }

        void shutdownAndJoinAll()
        {
            std::vector<std::shared_ptr<juce::WebInputStream>> snap;
            {
                std::lock_guard<std::mutex> lock (mutex);
                shuttingDown = true;
                snap.swap (streams);
            }
            for (auto& s : snap)
                if (s != nullptr)
                    s->cancel();

            for (;;)
            {
                std::vector<WorkerSlot> batch;
                {
                    std::lock_guard<std::mutex> lk (workersMutex);
                    if (workers.empty())
                        break;
                    batch.swap (workers);
                }
                for (auto& w : batch)
                    if (w.thread.joinable())
                        w.thread.join();
            }
        }
    };

    struct ScopedStreamReg
    {
        std::shared_ptr<ActiveStreamRegistry> reg;
        std::shared_ptr<juce::WebInputStream> stream;
        bool                                  registered = false;

        ScopedStreamReg (std::shared_ptr<ActiveStreamRegistry> r,
                         std::shared_ptr<juce::WebInputStream> s,
                         const std::function<bool()>& isCancelled)
            : reg (std::move (r)), stream (std::move (s))
        {
            if (reg != nullptr && stream != nullptr)
                registered = reg->tryAdd (stream, isCancelled);
        }

        ~ScopedStreamReg()
        {
            if (registered && reg != nullptr && stream != nullptr)
                reg->remove (stream.get());
        }
    };

    juce::String makeDisplayTitleFromUrl (const juce::String& url)
    {
        auto s = url.trim();
        const int schemeIdx = s.indexOf ("://");
        if (schemeIdx >= 0)
            s = s.substring (schemeIdx + 3);
        const int qIdx = s.indexOfChar ('?');
        if (qIdx >= 0)
            s = s.substring (0, qIdx);
        while (s.endsWithChar ('/'))
            s = s.dropLastCharacters (1);
        const int slashIdx = s.lastIndexOfChar ('/');
        if (slashIdx >= 0 && slashIdx + 1 < s.length())
        {
            const auto leaf = juce::URL::removeEscapeChars (s.substring (slashIdx + 1)).trim();
            if (leaf.isNotEmpty())
                return leaf;
        }
        return s.isNotEmpty() ? s : url.trim();
    }

    juce::String randomIdSuffix (int length = 6)
    {
        static constexpr char kChars[] = "abcdefghijklmnopqrstuvwxyz0123456789";
        std::random_device rd;
        std::mt19937 rng (rd());
        std::uniform_int_distribution<int> dist (0, (int) (sizeof (kChars) - 2));
        juce::String out;
        for (int i = 0; i < length; ++i)
            out += juce::String::charToString (kChars[dist (rng)]);
        return out;
    }

    bool httpGetJsonText (const juce::String& urlStr,
                          const std::shared_ptr<ActiveStreamRegistry>& reg,
                          const std::function<bool()>& isCancelled,
                          juce::String& bodyOut,
                          juce::String& errorOut)
    {
        bodyOut.clear();
        if (isCancelled && isCancelled())
        {
            errorOut = "Cancelled";
            return false;
        }

        auto stream = std::make_shared<juce::WebInputStream> (juce::URL (urlStr), false);
        stream->withConnectionTimeout (kMediaHttpTimeoutMs)
               .withExtraHeaders ("User-Agent: Y2Kmeter/3.6.5\r\nAccept: application/json, */*\r\n");

        ScopedStreamReg guard (reg, stream, isCancelled);
        if (! guard.registered)
        {
            errorOut = "Cancelled";
            return false;
        }
        if (! stream->connect (nullptr))
        {
            errorOut = "Connection failed";
            return false;
        }

        if (isCancelled && isCancelled())
        {
            errorOut = "Cancelled";
            return false;
        }

        const int statusCode = stream->getStatusCode();
        juce::MemoryBlock mb;
        char buf[4096];
        while (! stream->isExhausted())
        {
            if (isCancelled && isCancelled())
            {
                errorOut = "Cancelled";
                return false;
            }
            const int n = stream->read (buf, (int) sizeof (buf));
            if (n <= 0)
                break;
            mb.append (buf, (size_t) n);
            if (mb.getSize() >= kMaxRemoteJsonBytes)
                break;
        }

        bodyOut = juce::String::fromUTF8 ((const char*) mb.getData(), (int) mb.getSize());
        if (statusCode >= 400)
        {
            errorOut = "HTTP " + juce::String (statusCode);
            return false;
        }
        return true;
    }

    struct LibraryFileConfig
    {
        juce::SpinLock lock;
        juce::File     overrideFile;
    };

    LibraryFileConfig& libraryFileConfig()
    {
        static LibraryFileConfig cfg;
        return cfg;
    }
} // namespace

// ============================================================================
// Data Model Helpers
// ============================================================================
SavedPlaylistItem SavedPlaylistItem::fromTrackEntry (const TrackEntry& tr)
{
    SavedPlaylistItem item;
    item.isStream    = tr.isStream();
    item.target      = item.isStream ? tr.streamUrl : tr.file.getFullPathName();
    item.title       = tr.displayTitle;
    item.durationSec = tr.durationSec;
    return item;
}

TrackEntry SavedPlaylistItem::toTrackEntry() const
{
    TrackEntry tr;
    if (isStream || isHttpStreamUrl (target))
    {
        tr.streamUrl    = target.trim();
        tr.displayTitle = title.isNotEmpty() ? title : makeDisplayTitleFromUrl (target);
        tr.durationSec  = durationSec;
        tr.sampleRateHz = 44100;
        tr.numChannels  = 2;
    }
    else
    {
        tr.file         = juce::File (target);
        tr.displayTitle = title.isNotEmpty()
                              ? title
                              : tr.file.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
        tr.durationSec  = durationSec;
    }
    return tr;
}

// ============================================================================
// Pure Radio Parsers & Curated Catalog
// ============================================================================
bool isLikelyPlayableRadioCodec (const juce::String& codec, const juce::String& url)
{
    const auto c = codec.trim().toUpperCase();
    if (c.isNotEmpty())
    {
        if (c == "MP3" || c == "MPEG" || c == "OGG" || c == "VORBIS" || c == "WAV" || c == "FLAC")
            return true;
        if (c.contains ("AAC") || c.contains ("HLS") || c.contains ("OPUS") || c.contains ("WMA") || c.contains ("UNKNOWN"))
            return false;
    }

    const auto u = url.trim().toLowerCase();
    if (u.contains (".m3u8") || u.contains (".aac") || u.contains ("aacp"))
        return false;
    if (u.contains (".mp3") || u.contains (".ogg") || u.contains (".pls") || u.contains (".m3u")
        || u.contains ("icecast") || u.contains ("somafm") || u.contains ("stream"))
        return true;
    return c.isEmpty();
}

const std::vector<RadioStationInfo>& getCuratedFallbackRadioStations()
{
    static const std::vector<RadioStationInfo> kCurated = {
        { "curated-somafm-groovesalad", "SomaFM: Groove Salad",
          "https://ice1.somafm.com/groovesalad-128-mp3", "MP3", 128, "US",
          "ambient, chillout, downtempo, lo-fi", 9900, true },
        { "curated-somafm-vaporwaves", "SomaFM: Vaporwaves",
          "https://ice1.somafm.com/vaporwaves-128-mp3", "MP3", 128, "US",
          "vaporwave, y2k, retro, synthwave", 9400, true },
        { "curated-somafm-defcon", "SomaFM: DEF CON Radio",
          "https://ice1.somafm.com/defcon-128-mp3", "MP3", 128, "US",
          "cyberpunk, techno, hacker, electronic", 9200, true },
        { "curated-nightride-synthwave", "Nightride FM (Synthwave)",
          "https://stream.nightride.fm/nightride.mp3", "MP3", 192, "US",
          "synthwave, retrowave, outrun, cyberpunk", 9100, true },
        { "curated-nightride-chillsynth", "Nightride FM: Chillsynth",
          "https://stream.nightride.fm/chillsynth.mp3", "MP3", 192, "US",
          "chillsynth, lo-fi, vaporwave, ambient", 8700, true },
        { "curated-nightride-datawave", "Nightride FM: Datawave",
          "https://stream.nightride.fm/datawave.mp3", "MP3", 192, "US",
          "cyberpunk, electronic, darksynth, techno", 8400, true },
        { "curated-somafm-spacestation", "SomaFM: Space Station Soma",
          "https://ice1.somafm.com/spacestation-128-mp3", "MP3", 128, "US",
          "ambient, electronic, space, chill", 8300, true },
        { "curated-somafm-lush", "SomaFM: Lush",
          "https://ice1.somafm.com/lush-128-mp3", "MP3", 128, "US",
          "dream pop, vocal, electronic, indie", 8100, true },
        { "curated-somafm-dronezone", "SomaFM: Drone Zone",
          "https://ice1.somafm.com/dronezone-128-mp3", "MP3", 128, "US",
          "ambient, dark ambient, focus, study", 7900, true },
        { "curated-somafm-cliqhop", "SomaFM: cliqhop idm",
          "https://ice1.somafm.com/cliqhop-128-mp3", "MP3", 128, "US",
          "idm, glitch, electronic, beats", 7700, true },
        { "curated-somafm-sonicuniverse", "SomaFM: Sonic Universe",
          "https://ice1.somafm.com/sonicuniverse-128-mp3", "MP3", 128, "US",
          "jazz, nu-jazz, fusion, avant-garde", 7500, true },
        { "curated-somafm-indiepop", "SomaFM: Indie Pop Rocks!",
          "https://ice1.somafm.com/indiepop-128-mp3", "MP3", 128, "US",
          "indie, rock, pop, alternative", 7300, true },
        { "curated-rp-main", "Radio Paradise (Main Mix)",
          "https://stream.radioparadise.com/mp3-192", "MP3", 192, "US",
          "eclectic, rock, indie, electronic", 9600, true },
        { "curated-rp-mellow", "Radio Paradise (Mellow Mix)",
          "https://stream.radioparadise.com/mellow-192", "MP3", 192, "US",
          "mellow, chill, lo-fi, acoustic", 8800, true }
    };
    return kCurated;
}

std::vector<RadioStationInfo> parseRadioBrowserJson (const juce::String& jsonText,
                                                     bool playableCodecOnly)
{
    std::vector<RadioStationInfo> out;
    const auto parsed = juce::JSON::parse (jsonText);
    auto* arr = parsed.getArray();
    if (arr == nullptr)
        return out;

    std::unordered_set<std::string> seenUrls;
    out.reserve ((size_t) juce::jmin (128, arr->size()));

    for (const auto& item : *arr)
    {
        if (! item.isObject())
            continue;

        const bool lastCheckOk = ((int) item.getProperty ("lastcheckok", 1) != 0);
        if (! lastCheckOk)
            continue;

        juce::String url = item.getProperty ("url_resolved", juce::var()).toString().trim();
        if (url.isEmpty())
            url = item.getProperty ("url", juce::var()).toString().trim();
        if (! isHttpStreamUrl (url))
            continue;

        const juce::String codec = item.getProperty ("codec", juce::var()).toString().trim().toUpperCase();
        if (playableCodecOnly && ! isLikelyPlayableRadioCodec (codec, url))
            continue;

        const std::string normKey = url.toLowerCase().toStdString();
        if (! seenUrls.insert (normKey).second)
            continue;

        RadioStationInfo st;
        st.uuid        = item.getProperty ("stationuuid", juce::var()).toString().trim();
        st.name        = item.getProperty ("name", juce::var()).toString().trim();
        if (st.name.isEmpty())
            st.name = makeDisplayTitleFromUrl (url);
        st.urlResolved = url;
        st.codec       = codec.isNotEmpty() ? codec : "STREAM";
        st.bitrateKbps = (int) item.getProperty ("bitrate", 0);
        st.country     = item.getProperty ("countrycode", juce::var()).toString().trim().toUpperCase();
        if (st.country.isEmpty())
            st.country = item.getProperty ("country", juce::var()).toString().trim();
        st.tags        = item.getProperty ("tags", juce::var()).toString().trim();
        if (st.tags.length() > 72)
            st.tags = st.tags.substring (0, 72);
        st.votes       = (int) item.getProperty ("votes", 0);
        st.curated     = false;

        out.push_back (std::move (st));
    }
    return out;
}

// ============================================================================
// Persistent Multi-Playlist & Favorite Radio Library
// ============================================================================
void WinampPlaylistLibrary::setLibraryFileOverride (const juce::File& file)
{
    auto& cfg = libraryFileConfig();
    const juce::SpinLock::ScopedLockType sl (cfg.lock);
    cfg.overrideFile = file;
}

juce::File WinampPlaylistLibrary::getLibraryFile()
{
    auto& cfg = libraryFileConfig();
    {
        const juce::SpinLock::ScopedLockType sl (cfg.lock);
        if (cfg.overrideFile != juce::File())
            return cfg.overrideFile;
    }

    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    dir = dir.getChildFile ("Application Support");
   #endif
    return dir.getChildFile ("Y2Kmeter").getChildFile ("winamp_playlists.settings");
}

WinampPlaylistLibrary::WinampPlaylistLibrary()
{
    loadFromDisk();
}

juce::String WinampPlaylistLibrary::generatePlaylistId()
{
    return "pl_" + juce::String (juce::Time::getCurrentTime().toMilliseconds())
         + "_" + randomIdSuffix (6);
}

bool WinampPlaylistLibrary::loadFromDisk()
{
    const auto file = getLibraryFile();
    juce::File sourceFile = file;
    bool migratedFromLegacy = false;

    // Seamless one-time migration from legacy winamp_playlists.xml -> winamp_playlists.settings
    // so Steam Auto-Cloud (*.settings) syncs user playlists & favorite radio stations automatically.
    if (! sourceFile.existsAsFile() && file.hasFileExtension (".settings"))
    {
        const auto legacy = file.withFileExtension (".xml");
        if (legacy.existsAsFile())
        {
            sourceFile = legacy;
            migratedFromLegacy = true;
        }
    }

    if (! sourceFile.existsAsFile())
        return false;

    if (auto xml = juce::XmlDocument::parse (sourceFile))
    {
        const auto tree = juce::ValueTree::fromXml (*xml);
        if (tree.isValid())
        {
            fromValueTree (tree);
            if (migratedFromLegacy && saveToDisk() && file.existsAsFile() && file.getSize() > 0)
                sourceFile.deleteFile();
            return true;
        }
    }
    return false;
}

bool WinampPlaylistLibrary::saveToDisk() const
{
    const auto file = getLibraryFile();
    if (file == juce::File())
        return false;

    file.getParentDirectory().createDirectory();
    if (auto xml = toValueTree().createXml())
        return file.replaceWithText (xml->toString());
    return false;
}

void WinampPlaylistLibrary::clearAll()
{
    playlists_.clear();
    favoriteStations_.clear();
    saveToDisk();
}

const SavedPlaylist* WinampPlaylistLibrary::findPlaylistById (const juce::String& id) const noexcept
{
    for (const auto& p : playlists_)
        if (p.id == id)
            return &p;
    return nullptr;
}

SavedPlaylist* WinampPlaylistLibrary::findPlaylistById (const juce::String& id) noexcept
{
    for (auto& p : playlists_)
        if (p.id == id)
            return &p;
    return nullptr;
}

juce::String WinampPlaylistLibrary::createPlaylist (const juce::String& name,
                                                    const std::vector<TrackEntry>& initialTracks)
{
    SavedPlaylist pl;
    pl.id              = generatePlaylistId();
    pl.name            = name.trim().isNotEmpty() ? name.trim() : juce::String ("New Playlist");
    pl.updatedEpochSec = juce::Time::getCurrentTime().toMilliseconds() / 1000;
    pl.tracks.reserve (initialTracks.size());
    for (const auto& tr : initialTracks)
        pl.tracks.push_back (SavedPlaylistItem::fromTrackEntry (tr));

    const auto id = pl.id;
    playlists_.push_back (std::move (pl));
    saveToDisk();
    return id;
}

bool WinampPlaylistLibrary::renamePlaylist (const juce::String& id, const juce::String& newName)
{
    auto* pl = findPlaylistById (id);
    const auto clean = newName.trim();
    if (pl == nullptr || clean.isEmpty())
        return false;

    pl->name = clean;
    pl->updatedEpochSec = juce::Time::getCurrentTime().toMilliseconds() / 1000;
    saveToDisk();
    return true;
}

juce::String WinampPlaylistLibrary::duplicatePlaylist (const juce::String& id)
{
    const auto* src = findPlaylistById (id);
    if (src == nullptr)
        return {};

    SavedPlaylist copy = *src;
    copy.id              = generatePlaylistId();
    copy.name            = src->name + " (Copy)";
    copy.updatedEpochSec = juce::Time::getCurrentTime().toMilliseconds() / 1000;
    const auto newId     = copy.id;
    playlists_.push_back (std::move (copy));
    saveToDisk();
    return newId;
}

bool WinampPlaylistLibrary::deletePlaylist (const juce::String& id)
{
    const auto oldSize = playlists_.size();
    playlists_.erase (std::remove_if (playlists_.begin(), playlists_.end(),
                                      [&id] (const SavedPlaylist& p) { return p.id == id; }),
                      playlists_.end());
    if (playlists_.size() == oldSize)
        return false;
    saveToDisk();
    return true;
}

bool WinampPlaylistLibrary::replacePlaylistTracks (const juce::String& id,
                                                   const std::vector<TrackEntry>& tracks)
{
    auto* pl = findPlaylistById (id);
    if (pl == nullptr)
        return false;

    pl->tracks.clear();
    pl->tracks.reserve (tracks.size());
    for (const auto& tr : tracks)
        pl->tracks.push_back (SavedPlaylistItem::fromTrackEntry (tr));
    pl->updatedEpochSec = juce::Time::getCurrentTime().toMilliseconds() / 1000;
    saveToDisk();
    return true;
}

bool WinampPlaylistLibrary::appendTracksToPlaylist (const juce::String& id,
                                                    const std::vector<TrackEntry>& tracks)
{
    auto* pl = findPlaylistById (id);
    if (pl == nullptr)
        return false;

    for (const auto& tr : tracks)
        pl->tracks.push_back (SavedPlaylistItem::fromTrackEntry (tr));
    pl->updatedEpochSec = juce::Time::getCurrentTime().toMilliseconds() / 1000;
    saveToDisk();
    return true;
}

bool WinampPlaylistLibrary::removeTrackFromPlaylist (const juce::String& id, int trackIndex)
{
    auto* pl = findPlaylistById (id);
    if (pl == nullptr || trackIndex < 0 || trackIndex >= (int) pl->tracks.size())
        return false;

    pl->tracks.erase (pl->tracks.begin() + trackIndex);
    pl->updatedEpochSec = juce::Time::getCurrentTime().toMilliseconds() / 1000;
    saveToDisk();
    return true;
}

bool WinampPlaylistLibrary::moveTrackInPlaylist (const juce::String& id, int fromIndex, int toIndex)
{
    auto* pl = findPlaylistById (id);
    if (pl == nullptr)
        return false;

    const int n = (int) pl->tracks.size();
    if (fromIndex < 0 || fromIndex >= n || toIndex < 0 || toIndex >= n || fromIndex == toIndex)
        return false;

    auto moved = std::move (pl->tracks[(size_t) fromIndex]);
    pl->tracks.erase (pl->tracks.begin() + fromIndex);
    pl->tracks.insert (pl->tracks.begin() + toIndex, std::move (moved));
    pl->updatedEpochSec = juce::Time::getCurrentTime().toMilliseconds() / 1000;
    saveToDisk();
    return true;
}

bool WinampPlaylistLibrary::isFavoriteStation (const juce::String& urlOrUuid) const noexcept
{
    const auto key = urlOrUuid.trim();
    if (key.isEmpty())
        return false;
    for (const auto& st : favoriteStations_)
    {
        if ((st.uuid.isNotEmpty() && st.uuid == key)
            || st.urlResolved.equalsIgnoreCase (key))
            return true;
    }
    return false;
}

bool WinampPlaylistLibrary::toggleFavoriteStation (const RadioStationInfo& station)
{
    const auto it = std::find_if (favoriteStations_.begin(), favoriteStations_.end(),
                                  [&station] (const RadioStationInfo& s)
                                  {
                                      return (station.uuid.isNotEmpty() && s.uuid == station.uuid)
                                          || s.urlResolved.equalsIgnoreCase (station.urlResolved);
                                  });
    bool nowFav = false;
    if (it != favoriteStations_.end())
    {
        favoriteStations_.erase (it);
        nowFav = false;
    }
    else
    {
        favoriteStations_.push_back (station);
        nowFav = true;
    }
    saveToDisk();
    return nowFav;
}

juce::ValueTree WinampPlaylistLibrary::toValueTree() const
{
    juce::ValueTree root ("WinampPlaylistLibrary");
    root.setProperty ("version", 1, nullptr);

    juce::ValueTree pls ("Playlists");
    for (const auto& pl : playlists_)
    {
        juce::ValueTree plNode ("Playlist");
        plNode.setProperty ("id",      pl.id, nullptr);
        plNode.setProperty ("name",    pl.name, nullptr);
        plNode.setProperty ("updated", pl.updatedEpochSec, nullptr);

        for (const auto& item : pl.tracks)
        {
            juce::ValueTree tr ("Track");
            tr.setProperty ("isStream", item.isStream, nullptr);
            tr.setProperty ("target",   item.target, nullptr);
            tr.setProperty ("title",    item.title, nullptr);
            tr.setProperty ("duration", item.durationSec, nullptr);
            plNode.appendChild (tr, nullptr);
        }
        pls.appendChild (plNode, nullptr);
    }
    root.appendChild (pls, nullptr);

    juce::ValueTree favs ("FavoriteRadioStations");
    for (const auto& st : favoriteStations_)
    {
        juce::ValueTree node ("Station");
        node.setProperty ("uuid",    st.uuid, nullptr);
        node.setProperty ("name",    st.name, nullptr);
        node.setProperty ("url",     st.urlResolved, nullptr);
        node.setProperty ("codec",   st.codec, nullptr);
        node.setProperty ("bitrate", st.bitrateKbps, nullptr);
        node.setProperty ("country", st.country, nullptr);
        node.setProperty ("tags",    st.tags, nullptr);
        node.setProperty ("votes",   st.votes, nullptr);
        favs.appendChild (node, nullptr);
    }
    root.appendChild (favs, nullptr);
    return root;
}

void WinampPlaylistLibrary::fromValueTree (const juce::ValueTree& tree)
{
    playlists_.clear();
    favoriteStations_.clear();

    if (! tree.isValid())
        return;

    if (const auto pls = tree.getChildWithName ("Playlists"); pls.isValid())
    {
        for (int i = 0; i < pls.getNumChildren(); ++i)
        {
            const auto plNode = pls.getChild (i);
            if (! plNode.hasType ("Playlist"))
                continue;

            SavedPlaylist pl;
            pl.id              = plNode.getProperty ("id", generatePlaylistId()).toString();
            pl.name            = plNode.getProperty ("name", "Playlist").toString();
            pl.updatedEpochSec = (juce::int64) plNode.getProperty ("updated", 0);

            for (int j = 0; j < plNode.getNumChildren(); ++j)
            {
                const auto trNode = plNode.getChild (j);
                if (! trNode.hasType ("Track"))
                    continue;

                SavedPlaylistItem item;
                item.isStream    = (bool) trNode.getProperty ("isStream", false);
                item.target      = trNode.getProperty ("target", "").toString();
                item.title       = trNode.getProperty ("title", "").toString();
                item.durationSec = (double) trNode.getProperty ("duration", 0.0);
                if (item.target.isNotEmpty())
                    pl.tracks.push_back (std::move (item));
            }
            playlists_.push_back (std::move (pl));
        }
    }

    if (const auto favs = tree.getChildWithName ("FavoriteRadioStations"); favs.isValid())
    {
        for (int i = 0; i < favs.getNumChildren(); ++i)
        {
            const auto node = favs.getChild (i);
            if (! node.hasType ("Station"))
                continue;

            RadioStationInfo st;
            st.uuid        = node.getProperty ("uuid", "").toString();
            st.name        = node.getProperty ("name", "").toString();
            st.urlResolved = node.getProperty ("url", "").toString();
            st.codec       = node.getProperty ("codec", "MP3").toString();
            st.bitrateKbps = (int) node.getProperty ("bitrate", 0);
            st.country     = node.getProperty ("country", "").toString();
            st.tags        = node.getProperty ("tags", "").toString();
            st.votes       = (int) node.getProperty ("votes", 0);
            if (st.urlResolved.isNotEmpty())
                favoriteStations_.push_back (std::move (st));
        }
    }
}

// ============================================================================
// Non-Blocking Async Global Radio Search Client
// ============================================================================
namespace
{
    std::mutex& registryMapMutex()
    {
        static std::mutex m;
        return m;
    }

    std::unordered_map<const WinampMediaSourceClient*, std::shared_ptr<ActiveStreamRegistry>>& registryMap()
    {
        static std::unordered_map<const WinampMediaSourceClient*, std::shared_ptr<ActiveStreamRegistry>> m;
        return m;
    }

    std::shared_ptr<ActiveStreamRegistry> getRegistryFor (const WinampMediaSourceClient* self)
    {
        std::lock_guard<std::mutex> lock (registryMapMutex());
        auto& ptr = registryMap()[self];
        if (ptr == nullptr)
            ptr = std::make_shared<ActiveStreamRegistry>();
        return ptr;
    }

    void releaseRegistryFor (const WinampMediaSourceClient* self)
    {
        std::shared_ptr<ActiveStreamRegistry> reg;
        {
            std::lock_guard<std::mutex> lock (registryMapMutex());
            auto it = registryMap().find (self);
            if (it != registryMap().end())
            {
                reg = std::move (it->second);
                registryMap().erase (it);
            }
        }
        if (reg != nullptr)
            reg->shutdownAndJoinAll();
    }
} // namespace

WinampMediaSourceClient::WinampMediaSourceClient()
    : state_ (std::make_shared<SharedState>())
{
    (void) getRegistryFor (this);
}

WinampMediaSourceClient::~WinampMediaSourceClient()
{
    state_->alive.store (false, std::memory_order_release);
    state_->generation.fetch_add (1, std::memory_order_acq_rel);
    releaseRegistryFor (this);
}

void WinampMediaSourceClient::cancelPendingJobs() noexcept
{
    state_->generation.fetch_add (1, std::memory_order_acq_rel);
    if (auto reg = getRegistryFor (this))
        reg->cancelAllAsync();
}

void WinampMediaSourceClient::runDetachedTask (
    std::function<void (uint64_t gen, const std::shared_ptr<SharedState>& state)> fn)
{
    const uint64_t gen = state_->generation.fetch_add (1, std::memory_order_acq_rel) + 1;
    auto st  = state_;
    auto reg = getRegistryFor (this);
    if (reg == nullptr)
        return;
    reg->spawnWorker ([gen, st = std::move (st), fn = std::move (fn)]
    {
        fn (gen, st);
    });
}

void WinampMediaSourceClient::searchRadioStationsAsync (const juce::String& query,
                                                        const juce::String& tag,
                                                        bool playableCodecOnly,
                                                        bool topVoted,
                                                        RadioSearchCallback callback)
{
    auto reg = getRegistryFor (this);
    runDetachedTask ([query, tag, playableCodecOnly, topVoted, reg = std::move (reg), cb = std::move (callback)]
                     (uint64_t gen, const std::shared_ptr<SharedState>& st)
    {
        auto isCancelled = [gen, &st]() -> bool
        {
            return ! st->alive.load (std::memory_order_acquire)
                || st->generation.load (std::memory_order_acquire) != gen;
        };

        static const char* kMirrors[] = {
            "https://de1.api.radio-browser.info",
            "https://fi1.api.radio-browser.info",
            "https://at1.api.radio-browser.info"
        };

        std::vector<RadioStationInfo> stations;
        bool ok = false;
        juce::String lastErr;

        for (const char* mirror : kMirrors)
        {
            if (isCancelled())
                return;

            juce::URL url;
            const auto qTrim = query.trim();
            const auto tTrim = tag.trim();
            if (topVoted && qTrim.isEmpty() && tTrim.isEmpty())
            {
                url = juce::URL (juce::String (mirror) + "/json/stations/topvote/80")
                          .withParameter ("hidebroken", "true");
            }
            else
            {
                url = juce::URL (juce::String (mirror) + "/json/stations/search")
                          .withParameter ("hidebroken", "true")
                          .withParameter ("order", "votes")
                          .withParameter ("reverse", "true")
                          .withParameter ("limit", "80");
                if (qTrim.isNotEmpty())
                    url = url.withParameter ("name", qTrim);
                if (tTrim.isNotEmpty())
                    url = url.withParameter ("tag", tTrim.toLowerCase());
                if (playableCodecOnly)
                    url = url.withParameter ("codec", "MP3");
            }

            juce::String body, err;
            if (httpGetJsonText (url.toString (true), reg, isCancelled, body, err))
            {
                stations = parseRadioBrowserJson (body, playableCodecOnly);
                ok = true;
                break;
            }
            lastErr = err;
        }

        if (isCancelled())
            return;

        bool fromFallback = false;
        juce::String statusMsg;
        if (! ok)
        {
            fromFallback = true;
            const auto qLow = query.trim().toLowerCase();
            const auto tLow = tag.trim().toLowerCase();
            for (const auto& cur : getCuratedFallbackRadioStations())
            {
                if (qLow.isNotEmpty()
                    && ! cur.name.toLowerCase().contains (qLow)
                    && ! cur.tags.toLowerCase().contains (qLow))
                    continue;
                if (tLow.isNotEmpty()
                    && ! cur.tags.toLowerCase().contains (tLow)
                    && ! cur.name.toLowerCase().contains (tLow))
                    continue;
                stations.push_back (cur);
            }
            if (stations.empty())
                stations = getCuratedFallbackRadioStations();
            statusMsg = lastErr.isNotEmpty() ? lastErr : juce::String ("Connection failed");
        }
        else
        {
            statusMsg = "Found " + juce::String ((int) stations.size()) + " station(s)";
        }

        juce::MessageManager::callAsync ([gen, st, cb, ok, fromFallback,
                                          stations = std::move (stations), statusMsg]() mutable
        {
            if (! st->alive.load (std::memory_order_acquire)
                || st->generation.load (std::memory_order_acquire) != gen)
                return;
            if (cb)
                cb (ok || fromFallback, fromFallback, std::move (stations), statusMsg);
        });
    });
}

} // namespace y2k::winamp
