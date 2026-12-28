#include "source/ui/modules/VirtuPetDex.h"

#include "source/i18n/Localisation.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/Millennium.h"
#include "source/ui/ModuleGeometry.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/SkinCraft.h"

#include <cmath>
#include <vector>

namespace y2k::petdex
{

const std::array<const char*, kTotalSpeciesCount>& getAllSpeciesNames() noexcept
{
    static const std::array<const char*, kTotalSpeciesCount> kNames = {
        "Ginjirotchi",  "Hashitamatchi", "Hashizotchi", "Kuchipatchi",  "Kuchitamatchi",
        "Kusatchi",     "Mametchi",      "Marutchi",    "Masukutchi",   "Mimitchi",
        "Nyorotchi",    "Oyajitchi",     "Pochitchi",   "Sekitoritchi", "Takotchi",
        "Tamatchi",     "Tarakotchi",    "Tongaritchi", "Tonmarutchi",  "Zukitchi"
    };
    return kNames;
}

juce::String canonicalizeSpeciesName (const juce::String& name)
{
    const auto trimmed = name.trim();
    if (trimmed.isEmpty())
        return {};
    for (const char* s : getAllSpeciesNames())
        if (trimmed.equalsIgnoreCase (s))
            return juce::String (s);
    return {};
}

bool isKnownSpeciesName (const juce::String& name) noexcept
{
    const auto trimmed = name.trim();
    if (trimmed.isEmpty())
        return false;
    for (const char* s : getAllSpeciesNames())
        if (trimmed.equalsIgnoreCase (s))
            return true;
    return false;
}

int computeFavoriteSnackIndex (const juce::String& roleName) noexcept
{
    if (roleName.isEmpty())
        return 2; // berryCake fallback (matches VirtuPetModule::getFavoriteSnackKind)
    juce::uint32 h = 2166136261u;
    const auto lower = roleName.toLowerCase();
    for (int i = 0; i < lower.length(); ++i)
    {
        h ^= (juce::uint32) lower[i];
        h *= 16777619u;
    }
    return (int) (h % 5u);
}

juce::String getSpeciesDexBio (const juce::String& rawRoleName)
{
    const auto canonical = canonicalizeSpeciesName (rawRoleName);
    const auto& roleName = canonical.isNotEmpty() ? canonical : rawRoleName;
    if (roleName == "Mametchi")      return y2k::tr ("Diligent honor-roll studio perfectionist who counts every dB.");
    if (roleName == "Kuchipatchi")   return y2k::tr ("Laid-back snack connoisseur who vibes to warm basslines.");
    if (roleName == "Mimitchi")      return y2k::tr ("Sharp-eared rabbit prodigy with lightning-fast groove hops.");
    if (roleName == "Ginjirotchi")   return y2k::tr ("Warm-hearted friend who cheers loudest during big chorus drops.");
    if (roleName == "Pochitchi")     return y2k::tr ("Loyal pup who trots along the taskbar chasing every kick drum.");
    if (roleName == "Oyajitchi")     return y2k::tr ("Vintage analog uncle who swears cassette hiss sounds warmer.");
    if (roleName == "Masukutchi")    return y2k::tr ("Mysterious night-owl masked DJ who thrives past midnight.");
    if (roleName == "Nyorotchi")     return y2k::tr ("Swaying noodle soul with fluid stereo-width choreography.");
    if (roleName == "Tarakotchi")    return y2k::tr ("Sassy groove critic with bold opinions on snare punch.");
    if (roleName == "Kusatchi")      return y2k::tr ("Shy potted sprout that blooms when chill melodies play.");
    if (roleName == "Takotchi")      return y2k::tr ("Eight-beat cosmic octopus juggling synth arpeggios.");
    if (roleName == "Sekitoritchi")  return y2k::tr ("Heavyweight sub-bass champion built for 808 earthquakes.");
    if (roleName == "Zukitchi")      return y2k::tr ("Spiky punk rebel who headbangs at the slightest distortion.");
    if (roleName == "Hashizotchi")   return y2k::tr ("Curious wide-eyed wanderer fascinated by shimmering hi-hats.");
    if (roleName == "Hashitamatchi") return y2k::tr ("Bouncy teen with endless stamina for late-night playlists.");
    if (roleName == "Kuchitamatchi") return y2k::tr ("Plump little rookie still discovering its favorite genre.");
    if (roleName == "Tongaritchi")   return y2k::tr ("Pointy-hat daydreamer tuned into retro chiptune frequencies.");
    if (roleName == "Tamatchi")      return y2k::tr ("Classic round youngster eager to grow up beside your music.");
    if (roleName == "Marutchi")      return y2k::tr ("Tiny freshly hatched blob full of curiosity and mini hops.");
    if (roleName == "Tonmarutchi")   return y2k::tr ("Energetic mini-hopper who bounces twice for every beat.");
    return y2k::tr ("Retro pixel companion synced to your desktop audio.");
}

DexStore& DexStore::getInstance()
{
    static DexStore sInstance;
    return sInstance;
}

juce::File DexStore::resolveDexFile() const
{
    auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    auto dir = appData.getChildFile ("Application Support").getChildFile ("Y2Kmeter");
   #else
    auto dir = appData.getChildFile ("Y2Kmeter");
   #endif
    return dir.getChildFile ("virtupet_dex.xml");
}

void DexStore::loadFromDiskLocked()
{
    if (loaded_)
        return;
    loaded_ = true;

    if (PinkXP::RememberedFolder::detail::isTestModeActive())
        return;

    const auto file = resolveDexFile();
    if (! file.existsAsFile())
        return;

    if (auto xml = juce::parseXML (file))
    {
        const auto tree = juce::ValueTree::fromXml (*xml);
        if (tree.isValid() && tree.hasType ("VirtuPetDex"))
        {
            for (int i = 0; i < tree.getNumChildren(); ++i)
            {
                const auto child = tree.getChild (i);
                if (! child.hasType ("Species"))
                    continue;
                const auto rn = canonicalizeSpeciesName (child.getProperty ("roleName").toString());
                if (rn.isEmpty())
                    continue;
                DexEntry e;
                e.roleName              = rn;
                e.unlocked              = (bool) child.getProperty ("unlocked", true);
                e.maxIntimacyPoints     = juce::jlimit (0, 9999, (int) child.getProperty ("maxIntimacyPoints", 0));
                e.maxIntimacyLevel      = juce::jlimit (1, 9, (int) child.getProperty ("maxIntimacyLevel", 1));
                e.companionSeconds      = juce::jmax (0.0, (double) child.getProperty ("companionSeconds", 0.0));
                e.musicCompanionSeconds = juce::jmax (0.0, (double) child.getProperty ("musicCompanionSeconds", 0.0));
                e.tastePersona          = juce::jlimit (0, 5, (int) child.getProperty ("tastePersona", 0));
                e.favoriteTrackTitle    = child.getProperty ("favoriteTrackTitle").toString().substring (0, 48);
                e.lastHunger            = juce::jlimit (10.0f, 100.0f, (float) (double) child.getProperty ("lastHunger", 85.0));
                e.lastHealth            = juce::jlimit (10.0f, 100.0f, (float) (double) child.getProperty ("lastHealth", 90.0));
                entries_[rn] = e;
            }
        }
    }
}

void DexStore::saveToDiskLocked() const
{
    if (PinkXP::RememberedFolder::detail::isTestModeActive())
        return;

    juce::ValueTree root ("VirtuPetDex");
    root.setProperty ("schemaVersion", 1, nullptr);
    for (const auto& [rn, e] : entries_)
    {
        if (! e.unlocked)
            continue;
        juce::ValueTree c ("Species");
        c.setProperty ("roleName",              e.roleName, nullptr);
        c.setProperty ("unlocked",              true, nullptr);
        c.setProperty ("maxIntimacyPoints",     e.maxIntimacyPoints, nullptr);
        c.setProperty ("maxIntimacyLevel",      e.maxIntimacyLevel, nullptr);
        c.setProperty ("companionSeconds",      e.companionSeconds, nullptr);
        c.setProperty ("musicCompanionSeconds", e.musicCompanionSeconds, nullptr);
        c.setProperty ("tastePersona",          e.tastePersona, nullptr);
        if (e.favoriteTrackTitle.isNotEmpty())
            c.setProperty ("favoriteTrackTitle", e.favoriteTrackTitle.substring (0, 48), nullptr);
        c.setProperty ("lastHunger",            (double) e.lastHunger, nullptr);
        c.setProperty ("lastHealth",            (double) e.lastHealth, nullptr);
        root.appendChild (c, nullptr);
    }

    const auto file = resolveDexFile();
    if (! file.getParentDirectory().exists())
        file.getParentDirectory().createDirectory();

    if (auto xml = root.createXml())
    {
        const auto tmp = file.getSiblingFile (file.getFileName() + ".tmp");
        if (xml->writeTo (tmp))
        {
            if (! tmp.moveFileTo (file))
                xml->writeTo (file);
        }
    }
}

void DexStore::ensureLoaded()
{
    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();
}

void DexStore::save()
{
    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();
    saveToDiskLocked();
}

void DexStore::upsertEntry (const DexEntry& incoming, bool persistNow)
{
    const auto canonicalName = canonicalizeSpeciesName (incoming.roleName);
    if (canonicalName.isEmpty())
        return;

    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();

    auto& dst = entries_[canonicalName];
    dst.roleName              = canonicalName;
    dst.unlocked              = dst.unlocked || incoming.unlocked;
    dst.maxIntimacyPoints     = juce::jmax (dst.maxIntimacyPoints, incoming.maxIntimacyPoints);
    dst.maxIntimacyLevel      = juce::jmax (dst.maxIntimacyLevel, juce::jlimit (1, 9, incoming.maxIntimacyLevel));
    dst.companionSeconds      = juce::jmax (dst.companionSeconds, incoming.companionSeconds);
    dst.musicCompanionSeconds = juce::jmax (dst.musicCompanionSeconds, incoming.musicCompanionSeconds);
    if (incoming.tastePersona != 0)
        dst.tastePersona = incoming.tastePersona;
    if (incoming.favoriteTrackTitle.isNotEmpty())
        dst.favoriteTrackTitle = incoming.favoriteTrackTitle.substring (0, 48);
    dst.lastHunger = juce::jlimit (10.0f, 100.0f, incoming.lastHunger);
    dst.lastHealth = juce::jlimit (10.0f, 100.0f, incoming.lastHealth);

    if (persistNow)
        saveToDiskLocked();
}

DexEntry DexStore::getEntry (const juce::String& roleName)
{
    const auto canonicalName = canonicalizeSpeciesName (roleName);
    const auto lookupKey = canonicalName.isNotEmpty() ? canonicalName : roleName;
    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();
    if (auto it = entries_.find (lookupKey); it != entries_.end())
        return it->second;
    DexEntry empty;
    empty.roleName = lookupKey;
    return empty;
}

std::vector<DexEntry> DexStore::getAllEntries()
{
    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();
    std::vector<DexEntry> out;
    out.reserve (kTotalSpeciesCount);
    for (const char* rn : getAllSpeciesNames())
    {
        const juce::String key (rn);
        if (auto it = entries_.find (key); it != entries_.end())
        {
            out.push_back (it->second);
        }
        else
        {
            DexEntry locked;
            locked.roleName = key;
            out.push_back (locked);
        }
    }
    return out;
}

int DexStore::getUnlockedCount()
{
    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();
    int count = 0;
    for (const auto& [rn, e] : entries_)
        if (e.unlocked)
            ++count;
    return count;
}

juce::String DexStore::pickNextAdoptSpeciesName (const juce::String& excludeActiveRole)
{
    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();

    juce::StringArray lockedPool;
    juce::StringArray fallbackPool;
    for (const char* rn : getAllSpeciesNames())
    {
        const juce::String key (rn);
        if (key.equalsIgnoreCase (excludeActiveRole.trim()))
            continue;
        fallbackPool.add (key);
        auto it = entries_.find (key);
        if (it == entries_.end() || ! it->second.unlocked)
            lockedPool.add (key);
    }

    auto& rng = juce::Random::getSystemRandom();
    if (! lockedPool.isEmpty())
        return lockedPool[rng.nextInt (lockedPool.size())];
    if (! fallbackPool.isEmpty())
        return fallbackPool[rng.nextInt (fallbackPool.size())];
    return "Mametchi";
}

juce::ValueTree DexStore::toValueTree()
{
    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();

    juce::ValueTree root ("dex");
    for (const auto& [rn, e] : entries_)
    {
        if (! e.unlocked)
            continue;
        juce::ValueTree c ("Species");
        c.setProperty ("roleName",              e.roleName, nullptr);
        c.setProperty ("maxIntimacyPoints",     e.maxIntimacyPoints, nullptr);
        c.setProperty ("maxIntimacyLevel",      e.maxIntimacyLevel, nullptr);
        c.setProperty ("companionSeconds",      e.companionSeconds, nullptr);
        c.setProperty ("musicCompanionSeconds", e.musicCompanionSeconds, nullptr);
        c.setProperty ("tastePersona",          e.tastePersona, nullptr);
        if (e.favoriteTrackTitle.isNotEmpty())
            c.setProperty ("favoriteTrackTitle", e.favoriteTrackTitle.substring (0, 48), nullptr);
        c.setProperty ("lastHunger",            (double) e.lastHunger, nullptr);
        c.setProperty ("lastHealth",            (double) e.lastHealth, nullptr);
        root.appendChild (c, nullptr);
    }
    return root;
}

void DexStore::mergeFromValueTree (const juce::ValueTree& tree, bool persistNow)
{
    if (! tree.isValid())
        return;

    std::lock_guard<std::mutex> lock (mutex_);
    loadFromDiskLocked();

    bool changed = false;
    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto c = tree.getChild (i);
        if (! c.hasType ("Species"))
            continue;
        const auto rn = canonicalizeSpeciesName (c.getProperty ("roleName").toString());
        if (rn.isEmpty())
            continue;
        auto& dst = entries_[rn];
        dst.roleName              = rn;
        dst.unlocked              = true;
        dst.maxIntimacyPoints     = juce::jmax (dst.maxIntimacyPoints,
                                                juce::jlimit (0, 9999, (int) c.getProperty ("maxIntimacyPoints", 0)));
        dst.maxIntimacyLevel      = juce::jmax (dst.maxIntimacyLevel,
                                                juce::jlimit (1, 9, (int) c.getProperty ("maxIntimacyLevel", 1)));
        dst.companionSeconds      = juce::jmax (dst.companionSeconds,
                                                juce::jmax (0.0, (double) c.getProperty ("companionSeconds", 0.0)));
        dst.musicCompanionSeconds = juce::jmax (dst.musicCompanionSeconds,
                                                juce::jmax (0.0, (double) c.getProperty ("musicCompanionSeconds", 0.0)));
        const int persona = juce::jlimit (0, 5, (int) c.getProperty ("tastePersona", 0));
        if (persona != 0)
            dst.tastePersona = persona;
        const auto favTrack = c.getProperty ("favoriteTrackTitle").toString().substring (0, 48);
        if (favTrack.isNotEmpty())
            dst.favoriteTrackTitle = favTrack;
        dst.lastHunger = juce::jlimit (10.0f, 100.0f, (float) (double) c.getProperty ("lastHunger", 85.0));
        dst.lastHealth = juce::jlimit (10.0f, 100.0f, (float) (double) c.getProperty ("lastHealth", 90.0));
        changed = true;
    }

    if (changed && persistNow)
        saveToDiskLocked();
}

void DexStore::resetInMemoryForTest()
{
    std::lock_guard<std::mutex> lock (mutex_);
    entries_.clear();
    loaded_ = true;
}

namespace
{

juce::String formatSnackNameByIndex (int idx)
{
    switch (idx)
    {
        case 0: return y2k::tr ("Rice Ball");
        case 1: return y2k::tr ("Cyber Burger");
        case 2: return y2k::tr ("Berry Cake");
        case 3: return y2k::tr ("Pixel Soda");
        case 4: return y2k::tr ("Star Cookie");
        default: return y2k::tr ("Berry Cake");
    }
}

void drawDexPixelSnack (juce::Graphics& g, int snackIdx, int leftX, int topY, int scale)
{
    const int p = juce::jmax (1, scale);
    auto px = [&] (int ox, int oy, int w, int h)
    {
        g.fillRect (leftX + ox * p, topY + oy * p, w * p, h * p);
    };
    const auto outline = juce::Colour (0xff2b1628);

    switch (snackIdx)
    {
        case 0: // Onigiri
            g.setColour (outline);
            px (4, 1, 4, 1); px (3, 2, 6, 2); px (2, 4, 8, 2); px (1, 6, 10, 4); px (2, 10, 8, 1);
            g.setColour (juce::Colour (0xfffffafc));
            px (4, 2, 4, 2); px (3, 4, 6, 2); px (2, 6, 8, 4);
            g.setColour (juce::Colour (0xffff5c9e));
            px (5, 4, 2, 2);
            g.setColour (juce::Colour (0xff26352c));
            px (4, 7, 4, 3);
            break;

        case 1: // Cyber Burger
            g.setColour (outline);
            px (2, 1, 8, 10); px (1, 3, 10, 6);
            g.setColour (juce::Colour (0xfff2a949));
            px (3, 2, 6, 2); px (2, 4, 8, 1); px (2, 8, 8, 2);
            g.setColour (juce::Colour (0xff4ce06b));
            px (2, 5, 8, 1);
            g.setColour (juce::Colour (0xff8a3b2a));
            px (2, 6, 8, 2);
            g.setColour (juce::Colour (0xffffdf4d));
            px (4, 6, 4, 1);
            break;

        case 2: // Berry Cake
            g.setColour (outline);
            px (2, 2, 8, 9); px (4, 1, 4, 2);
            g.setColour (juce::Colour (0xfffffafc));
            px (3, 3, 6, 2);
            g.setColour (juce::Colour (0xffff8cc6));
            px (3, 5, 6, 2);
            g.setColour (juce::Colour (0xfff7d488));
            px (3, 7, 6, 3);
            g.setColour (juce::Colour (0xffff2e63));
            px (5, 1, 2, 2);
            break;

        case 3: // Pixel Soda
            g.setColour (outline);
            px (3, 1, 6, 10);
            g.setColour (juce::Colour (0xffd8f5ff));
            px (4, 2, 4, 1);
            g.setColour (juce::Colour (0xff38cfff));
            px (4, 3, 4, 7);
            g.setColour (juce::Colours::white);
            px (5, 4, 1, 4);
            g.setColour (juce::Colour (0xffff5c9e));
            px (4, 6, 4, 2);
            break;

        default: // Star Cookie
            g.setColour (outline);
            px (5, 1, 2, 10); px (1, 4, 10, 3); px (3, 3, 6, 6); px (2, 7, 3, 3); px (7, 7, 3, 3);
            g.setColour (juce::Colour (0xffffd24d));
            px (5, 2, 2, 7); px (2, 5, 8, 1); px (4, 4, 4, 4); px (3, 8, 2, 1); px (7, 8, 2, 1);
            g.setColour (juce::Colour (0xfffff7d6));
            px (5, 4, 1, 2);
            break;
    }
}

// 纯 CPU 剪影烘焙（SoftwareImageType，零 Direct2D，确保未解锁精灵轮廓清晰可见）
juce::Image makeSilhouetteSoftware (const juce::Image& src, juce::Colour tint)
{
    if (! src.isValid() || src.getWidth() <= 0 || src.getHeight() <= 0)
        return {};

    const int w = src.getWidth();
    const int h = src.getHeight();
    juce::Image out (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    const juce::Image::BitmapData srcData (src, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData dstData (out, juce::Image::BitmapData::writeOnly);

    const uint8_t tr = tint.getRed();
    const uint8_t tg = tint.getGreen();
    const uint8_t tb = tint.getBlue();
    const float   ta = tint.getFloatAlpha();

    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const auto px = srcData.getPixelColour (x, y);
            const uint8_t a = (uint8_t) juce::jlimit (0, 255, (int) std::round ((float) px.getAlpha() * ta));
            if (a > 0)
                dstData.setPixelColour (x, y, juce::Colour::fromRGBA (tr, tg, tb, a));
        }
    }
    return out;
}

// 裁出精灵真实不透明边界框，让矮小角色也能在图鉴格内居中大号清晰显示
juce::Rectangle<int> findOpaqueCropBounds (const juce::Image& img)
{
    if (! img.isValid())
        return {};
    const int w = img.getWidth();
    const int h = img.getHeight();
    int minX = w, minY = h, maxX = -1, maxY = -1;
    const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            if (bd.getPixelColour (x, y).getAlpha() >= 16)
            {
                if (x < minX) minX = x;
                if (y < minY) minY = y;
                if (x > maxX) maxX = x;
                if (y > maxY) maxY = y;
            }
        }
    }
    if (maxX < minX || maxY < minY)
        return img.getBounds();
    return { minX, minY, maxX - minX + 1, maxY - minY + 1 };
}

class PixelDexContent : public juce::Component
{
public:
    PixelDexContent (const juce::String& activeRole, DexWindowCallbacks cbs)
        : activeRole_ (canonicalizeSpeciesName (activeRole).isNotEmpty()
                           ? canonicalizeSpeciesName (activeRole)
                           : activeRole),
          callbacks_ (std::move (cbs))
    {
        setOpaque (false);
        entries_ = DexStore::getInstance().getAllEntries();
        selectedIdx_ = 0;
        for (int i = 0; i < (int) entries_.size(); ++i)
        {
            if (entries_[(size_t) i].roleName == activeRole_)
            {
                selectedIdx_ = i;
                break;
            }
        }

        if (callbacks_.loadThumbnail)
        {
            const auto silTint = PinkXP::ink.withAlpha (0.34f);
            for (const auto& e : entries_)
            {
                auto img = callbacks_.loadThumbnail (e.roleName);
                if (img.isValid())
                {
                    const auto crop = findOpaqueCropBounds (img);
                    juce::Image trimmed (juce::Image::ARGB, crop.getWidth(), crop.getHeight(), true, juce::SoftwareImageType {});
                    {
                        juce::Graphics tg (trimmed);
                        tg.drawImage (img, 0, 0, crop.getWidth(), crop.getHeight(),
                                      crop.getX(), crop.getY(), crop.getWidth(), crop.getHeight());
                    }
                    thumbnails_[e.roleName]  = trimmed;
                    silhouettes_[e.roleName] = makeSilhouetteSoftware (trimmed, silTint);
                }
            }
        }

        closeBtn_.onClick = [this]()
        {
            if (callbacks_.onCloseRequested)
                callbacks_.onCloseRequested();
        };
        addAndMakeVisible (closeBtn_);

        setSize (640, 588);
    }

    void resized() override
    {
        const auto b = getLocalBounds();
        const auto safe = y2k::petui::computeSafeContentInsets (b, false);
        const auto titleBar = b.withHeight (28).reduced (2, 2);
        const int closeRightMargin = juce::jmax (4, safe.right - 2);
        closeBtn_.setBounds (PinkXP::computeTitleBarCloseButtonBounds (
            titleBar, PinkXP::kDefaultTitleBarCloseSizePx, closeRightMargin));
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds();
        y2k::petui::drawDialogShell (g, b, PinkXP::face, false);

        {
            juce::Graphics::ScopedSaveState interiorState (g);
            y2k::petui::clipDialogInterior (g, b);

            // 标题栏（全 ASCII 占位符键，经 PinkXP::getFont 自动匹配 CJK 像素字，零乱码）
            const auto titleBar = b.withHeight (28).reduced (2, 2);
            const int unlockedCount = DexStore::getInstance().getUnlockedCount();
            const auto titleText = y2k::trf ("VirtuPet Pixel Dex - {0}/{1}",
                                             juce::String (unlockedCount),
                                             juce::String (kTotalSpeciesCount));
            y2k::petui::drawDialogTitleBar (g, b, titleBar, titleText, 10.5f);
            g.setColour (PinkXP::titleBarDividerColour());
            g.fillRect (titleBar.getX(), titleBar.getBottom(), titleBar.getWidth(), 1);

            // 4x5 精灵图鉴网格
            const auto gridArea = getGridArea();
            y2k::petui::drawDialogShell (g, gridArea, PinkXP::content, true);

            {
                juce::Graphics::ScopedSaveState gridClip (g);
                y2k::petui::clipDialogInterior (g, gridArea);

                constexpr int kCols = 5;
                constexpr int kRows = 4;
                const auto inner = gridArea.reduced (6);
                const int cellW = inner.getWidth() / kCols;
                const int cellH = inner.getHeight() / kRows;

                const auto badgeFont = PinkXP::getFont (7.0f, juce::Font::bold);
                const auto nameFont  = PinkXP::getFont (8.0f, juce::Font::plain);
                const auto nameBold  = PinkXP::getFont (8.0f, juce::Font::bold);

                for (int idx = 0; idx < (int) entries_.size() && idx < kCols * kRows; ++idx)
                {
                    const int col = idx % kCols;
                    const int row = idx / kCols;
                    const auto cell = juce::Rectangle<int> (inner.getX() + col * cellW,
                                                            inner.getY() + row * cellH,
                                                            cellW,
                                                            cellH).reduced (3);
                    const auto& e = entries_[(size_t) idx];
                    const bool isSelected = (idx == selectedIdx_);
                    const bool isActive   = (e.roleName == activeRole_);

                    const auto bg = isSelected ? PinkXP::sel.withAlpha (0.20f)
                                               : (e.unlocked ? PinkXP::face : PinkXP::shdw.withAlpha (0.16f));
                    g.setColour (bg);
                    g.fillRect (cell);

                    g.setColour (isSelected ? PinkXP::sel : (isActive ? PinkXP::pink500 : PinkXP::shdw));
                    g.drawRect (cell, isSelected ? 2 : 1);

                    // 统一 2x 整数像素比例绘制全部 20 种精灵（保证每颗原图像素格完全等大、高矮胖瘦严格还原拓麻歌子原比例！）
                    const auto spriteBox = cell.withTrimmedTop (15).withTrimmedBottom (18).reduced (4, 2);
                    const auto& srcMap = e.unlocked ? thumbnails_ : silhouettes_;
                    if (auto it = srcMap.find (e.roleName); it != srcMap.end() && it->second.isValid())
                    {
                        const auto& img = it->second;
                        constexpr int kUniformDexScale = 2;
                        const int fitScale = juce::jmax (1, juce::jmin (spriteBox.getWidth()  / juce::jmax (1, img.getWidth()),
                                                                        spriteBox.getHeight() / juce::jmax (1, img.getHeight())));
                        const int mult  = juce::jmin (kUniformDexScale, fitScale);
                        const int drawW = img.getWidth()  * mult;
                        const int drawH = img.getHeight() * mult;
                        const int drawX = spriteBox.getCentreX() - drawW / 2;
                        const int drawY = spriteBox.getBottom()  - drawH;
                        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                        g.drawImage (img, drawX, drawY, drawW, drawH, 0, 0, img.getWidth(), img.getHeight());
                    }

                    // 顶部小徽章：当前在岗（值班）或最高等级（Lv.X）
                    if (isActive)
                    {
                        const auto badge = juce::Rectangle<int> (cell.getX() + 3, cell.getY() + 3, 34, 14);
                        g.setColour (PinkXP::pink500);
                        g.fillRect (badge);
                        g.setColour (PinkXP::isMillenniumSkin (PinkXP::getCurrentSkin())
                                         ? PinkXP::readableInkOn (PinkXP::pink500) : juce::Colours::white);
                        PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("NOW"), badge, juce::Justification::centred, badgeFont);
                    }
                    else if (e.unlocked)
                    {
                        const auto lvBadge = juce::Rectangle<int> (cell.getRight() - 34, cell.getY() + 3, 31, 14);
                        g.setColour (PinkXP::sel);
                        g.fillRect (lvBadge);
                        g.setColour (PinkXP::isMillenniumSkin (PinkXP::getCurrentSkin())
                                         ? PinkXP::readableInkOn (PinkXP::sel) : juce::Colours::white);
                        PinkXP::SymbolGlyphs::drawText (g, "Lv." + juce::String (e.maxIntimacyLevel),
                                                        lvBadge, juce::Justification::centred, badgeFont);
                    }

                    // 精灵名称
                    const auto nameArea = juce::Rectangle<int> (cell.getX() + 2, cell.getBottom() - 18, cell.getWidth() - 4, 16);
                    g.setColour (e.unlocked ? PinkXP::ink : PinkXP::ink.withAlpha (0.50f));
                    const auto shownName = e.unlocked ? y2k::tr (e.roleName) : juce::String ("???");
                    PinkXP::SymbolGlyphs::drawText (g, shownName, nameArea, juce::Justification::centred,
                                                    isSelected ? nameBold : nameFont);
                }
            }

            // 底部全宽详情栏（纯净展示：左侧档案与角色短评，右侧最爱零食 2x 像素图标）
            const auto footer = b.withTop (b.getBottom() - 90).reduced (10, 6);
            y2k::petui::drawDialogShell (g, footer, PinkXP::content, true);

            if (selectedIdx_ >= 0 && selectedIdx_ < (int) entries_.size())
            {
                juce::Graphics::ScopedSaveState footerClip (g);
                y2k::petui::clipDialogInterior (g, footer);

                const auto& sel = entries_[(size_t) selectedIdx_];
                auto tx = footer.reduced (10, 5);
                const auto titleFont = PinkXP::getFont (9.5f, juce::Font::bold);
                const auto bodyFont  = PinkXP::getFont (8.3f, juce::Font::plain);
                const auto smallFont = PinkXP::getFont (7.6f, juce::Font::bold);

                if (! sel.unlocked)
                {
                    g.setColour (PinkXP::ink);
                    PinkXP::SymbolGlyphs::drawText (g, "??? - " + y2k::tr ("Undiscovered Species"),
                                                    tx.removeFromTop (21), juce::Justification::centredLeft, titleFont);
                    g.setColour (PinkXP::ink.withAlpha (0.78f));
                    PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("Each newly hatched egg discovers a random species - all unlocked pets stay in your Dex forever!"),
                                                    tx, juce::Justification::centredLeft, bodyFont);
                }
                else
                {
                    // 右侧「最爱零食 2x 像素图」展示卡片
                    const auto snackPanel = tx.removeFromRight (126).reduced (2, 1);
                    tx.removeFromRight (8);
                    y2k::petui::drawDialogShell (g, snackPanel, PinkXP::face, false);
                    const int favIdx = computeFavoriteSnackIndex (sel.roleName);
                    auto spInner = snackPanel.reduced (4, 3);
                    g.setColour (PinkXP::pink500);
                    PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("FAVORITE (2x)"),
                                                    spInner.removeFromTop (13), juce::Justification::centred, smallFont);
                    const auto iconBox = spInner.removeFromTop (28);
                    drawDexPixelSnack (g, favIdx, iconBox.getCentreX() - 12, iconBox.getCentreY() - 12, 2);
                    g.setColour (PinkXP::ink);
                    PinkXP::SymbolGlyphs::drawText (g, formatSnackNameByIndex (favIdx),
                                                    spInner, juce::Justification::centred, smallFont);

                    const auto compHrs  = juce::String (sel.companionSeconds / 3600.0, 1);
                    const auto musicHrs = juce::String (sel.musicCompanionSeconds / 3600.0, 1);
                    const auto persona  = callbacks_.formatTastePersona
                                              ? callbacks_.formatTastePersona (sel.tastePersona)
                                              : juce::String {};
                    const auto headerLine = y2k::tr (sel.roleName) + "   Lv." + juce::String (sel.maxIntimacyLevel)
                                            + (persona.isNotEmpty() ? ("   [" + persona + "]") : "");
                    g.setColour (PinkXP::ink);
                    PinkXP::SymbolGlyphs::drawText (g, headerLine, tx.removeFromTop (20),
                                                    juce::Justification::centredLeft, titleFont);

                    g.setColour (PinkXP::ink.withAlpha (0.86f));
                    const auto statsLine = y2k::trf ("Companion: {0}h  |  Music: {1}h", compHrs, musicHrs)
                                           + (sel.favoriteTrackTitle.isNotEmpty()
                                                  ? ("   |   " + y2k::trf ("Favorite Track: {0}", sel.favoriteTrackTitle))
                                                  : juce::String {});
                    PinkXP::SymbolGlyphs::drawText (g, statsLine, tx.removeFromTop (18),
                                                    juce::Justification::centredLeft, bodyFont);

                    g.setColour (PinkXP::sel);
                    PinkXP::SymbolGlyphs::drawText (g, getSpeciesDexBio (sel.roleName),
                                                    tx, juce::Justification::centredLeft, bodyFont);
                }
            }
        }

        y2k::petui::drawDialogShellRimOverlay (g, b, PinkXP::face, false);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.y < 28 && ! closeBtn_.getBounds().contains (e.getPosition()))
        {
            if (auto* top = getTopLevelComponent())
            {
                draggingWindow_  = true;
                dragStartWin_    = top->getPosition();
                dragStartScreen_ = e.getScreenPosition();
            }
            return;
        }

        const auto gridArea = getGridArea().reduced (6);
        if (gridArea.contains (e.getPosition()))
        {
            constexpr int kCols = 5;
            constexpr int kRows = 4;
            const int cellW = juce::jmax (1, gridArea.getWidth() / kCols);
            const int cellH = juce::jmax (1, gridArea.getHeight() / kRows);
            const int col = juce::jlimit (0, kCols - 1, (e.x - gridArea.getX()) / cellW);
            const int row = juce::jlimit (0, kRows - 1, (e.y - gridArea.getY()) / cellH);
            const int idx = row * kCols + col;
            if (idx >= 0 && idx < (int) entries_.size())
            {
                selectedIdx_ = idx;
                repaint();
            }
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (draggingWindow_)
            if (auto* top = getTopLevelComponent())
                top->setTopLeftPosition (dragStartWin_ + (e.getScreenPosition() - dragStartScreen_));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        draggingWindow_ = false;
    }

private:
    juce::Rectangle<int> getGridArea() const
    {
        return getLocalBounds().withTrimmedTop (34).withTrimmedBottom (94).reduced (10, 0);
    }

    juce::String                        activeRole_;
    DexWindowCallbacks                  callbacks_;
    std::vector<DexEntry>               entries_;
    std::map<juce::String, juce::Image> thumbnails_;
    std::map<juce::String, juce::Image> silhouettes_;
    int                                 selectedIdx_ = 0;

    bool                                draggingWindow_ = false;
    juce::Point<int>                    dragStartWin_;
    juce::Point<int>                    dragStartScreen_;

    PinkXP::TitleBarCloseButton         closeBtn_;
};

class PixelDexWindow : public juce::DocumentWindow
{
public:
    PixelDexWindow (const juce::String& activeRole, DexWindowCallbacks cbs,
                    const juce::Component& source, juce::Rectangle<int> anchorScreenRect)
        : juce::DocumentWindow (y2k::tr ("VirtuPet Pixel Dex"),
                                juce::Colours::transparentBlack,
                                0,
                                false /*addToDesktop*/),
          onClose_ (cbs.onCloseRequested)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (0);
        setResizable (false, false);
        setDropShadowEnabled (false);
        setOpaque (false);
        setAlwaysOnTop (true);
        setLookAndFeel (&getPinkXPLookAndFeel());

        setContentOwned (new PixelDexContent (activeRole, std::move (cbs)), true);
        const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
            *this, getWidth(), getHeight(), anchorScreenRect, &source);
        addToDesktop();
       #if JUCE_WINDOWS
        if (auto* peer = getPeer())
            if (peer->getAvailableRenderingEngines().size() > 1)
                peer->setCurrentRenderingEngine (0);
       #endif
        themeSubToken_ = PinkXP::subscribeThemeChanged ([this]()
        {
            setBackgroundColour (juce::Colours::transparentBlack);
            setOpaque (false);
            if (auto* c = getContentComponent())
                c->resized();
            sendLookAndFeelChange();
            repaint();
        });
        langSubToken_ = y2k::i18n::subscribe ([this]()
        {
            setName (y2k::tr ("VirtuPet Pixel Dex"));
            repaint();
        });
        setVisible (true);
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon);
    }

    ~PixelDexWindow() override
    {
        if (langSubToken_ > 0)
            y2k::i18n::unsubscribe (langSubToken_);
        if (themeSubToken_ >= 0)
            PinkXP::unsubscribeThemeChanged (themeSubToken_);
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics&) override {}

    void closeButtonPressed() override
    {
        if (onClose_)
            onClose_();
    }

private:
    std::function<void ()> onClose_;
    int themeSubToken_ = -1;
    int langSubToken_  = 0;
};

class PetProfileContent : public juce::Component
{
public:
    PetProfileContent (PetProfileSnapshot snap, PetProfileCallbacks cbs)
        : snap_ (std::move (snap)), callbacks_ (std::move (cbs))
    {
        setOpaque (false);
        if (snap_.portrait.isValid())
        {
            const auto crop = findOpaqueCropBounds (snap_.portrait);
            juce::Image trimmed (juce::Image::ARGB, crop.getWidth(), crop.getHeight(), true, juce::SoftwareImageType {});
            {
                juce::Graphics tg (trimmed);
                tg.drawImage (snap_.portrait, 0, 0, crop.getWidth(), crop.getHeight(),
                              crop.getX(), crop.getY(), crop.getWidth(), crop.getHeight());
            }
            trimmedPortrait_ = trimmed;
        }

        closeBtn_.onClick = [this]()
        {
            if (callbacks_.onCloseRequested)
                callbacks_.onCloseRequested();
        };
        addAndMakeVisible (closeBtn_);

        dexBtn_.setButtonText (y2k::trf ("Open Pixel Dex ({0}/{1})",
                                         juce::String (snap_.unlockedDexCount),
                                         juce::String (kTotalSpeciesCount)));
        dexBtn_.onClick = [this]()
        {
            if (callbacks_.onOpenDexRequested)
                callbacks_.onOpenDexRequested (dexBtn_.getScreenBounds());
        };
        addAndMakeVisible (dexBtn_);

        setSize (356, 250);
    }

    void resized() override
    {
        const auto b = getLocalBounds();
        const auto safe = y2k::petui::computeSafeContentInsets (b, false);
        const auto titleBar = b.withHeight (28).reduced (2, 2);
        const int closeRightMargin = juce::jmax (4, safe.right - 2);
        closeBtn_.setBounds (PinkXP::computeTitleBarCloseButtonBounds (
            titleBar, PinkXP::kDefaultTitleBarCloseSizePx, closeRightMargin));
        const int btnMarginX = juce::jmax (12, safe.left + 2);
        dexBtn_.setBounds (btnMarginX, getHeight() - 32, juce::jmax (24, getWidth() - btnMarginX * 2), 22);
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds();
        y2k::petui::drawDialogShell (g, b, PinkXP::face, false);

        {
            juce::Graphics::ScopedSaveState interiorState (g);
            y2k::petui::clipDialogInterior (g, b);

            const auto titleBar = b.withHeight (28).reduced (2, 2);
            y2k::petui::drawDialogTitleBar (g, b, titleBar, y2k::tr ("VirtuPet Profile"), 10.0f);
            g.setColour (PinkXP::titleBarDividerColour());
            g.fillRect (titleBar.getX(), titleBar.getBottom(), titleBar.getWidth(), 1);

            auto body = b.withTrimmedTop (34).withTrimmedBottom (40).reduced (10, 0);

            // 左侧 2x 像素立绘卡片
            auto leftCol = body.removeFromLeft (104);
            body.removeFromLeft (8);
            y2k::petui::drawDialogShell (g, leftCol, PinkXP::content, true);

            const auto titleFont = PinkXP::getFont (9.2f, juce::Font::bold);
            const auto bodyFont  = PinkXP::getFont (8.2f, juce::Font::plain);
            const auto smallFont = PinkXP::getFont (7.6f, juce::Font::bold);

            {
                juce::Graphics::ScopedSaveState leftClip (g);
                y2k::petui::clipDialogInterior (g, leftCol);
                auto spriteBox = leftCol.reduced (6).withTrimmedBottom (34);
                if (trimmedPortrait_.isValid())
                {
                    const int mult = juce::jmin (2, juce::jmax (1, juce::jmin (spriteBox.getWidth()  / juce::jmax (1, trimmedPortrait_.getWidth()),
                                                                               spriteBox.getHeight() / juce::jmax (1, trimmedPortrait_.getHeight()))));
                    const int dw = trimmedPortrait_.getWidth()  * mult;
                    const int dh = trimmedPortrait_.getHeight() * mult;
                    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                    g.drawImage (trimmedPortrait_,
                                 spriteBox.getCentreX() - dw / 2,
                                 spriteBox.getBottom() - dh,
                                 dw, dh,
                                 0, 0, trimmedPortrait_.getWidth(), trimmedPortrait_.getHeight());
                }
                auto nameBox = leftCol.reduced (4).removeFromBottom (34);
                g.setColour (PinkXP::ink);
                const auto dispName = snap_.isEgg ? y2k::tr ("Mystery Egg")
                                                  : (snap_.roleName.isNotEmpty() ? y2k::tr (snap_.roleName) : y2k::tr ("VirtuPet"));
                PinkXP::SymbolGlyphs::drawText (g, dispName, nameBox.removeFromTop (16), juce::Justification::centred, titleFont);
                g.setColour (PinkXP::pink500);
                PinkXP::SymbolGlyphs::drawText (g, "Lv." + juce::String (snap_.intimacyLevel) + " " + snap_.tierTitle,
                                                nameBox, juce::Justification::centred, smallFont);
            }

            // 右侧数据档案面板
            y2k::petui::drawDialogShell (g, body, PinkXP::content, true);
            {
                juce::Graphics::ScopedSaveState bodyClip (g);
                y2k::petui::clipDialogInterior (g, body);
                auto tx = body.reduced (8, 6);

                // 好感度硬边像素经验条
                const bool isMax = (snap_.intimacyLevel >= 9);
                const int span = juce::jmax (1, snap_.nextLevelPoints - snap_.levelFloorPoints);
                const float ratio = isMax ? 1.0f
                                          : juce::jlimit (0.0f, 1.0f, (float) (snap_.intimacyPoints - snap_.levelFloorPoints) / (float) span);
                const auto xpLabel = isMax
                                         ? y2k::trf ("Bond: Lv.9 MAX ({0} pts)", juce::String (snap_.intimacyPoints))
                                         : y2k::trf ("Bond XP: {0}/{1} pts",
                                                     juce::String (snap_.intimacyPoints),
                                                     juce::String (snap_.nextLevelPoints));
                g.setColour (PinkXP::ink);
                PinkXP::SymbolGlyphs::drawText (g, xpLabel, tx.removeFromTop (15), juce::Justification::centredLeft, smallFont);
                const auto barRc = tx.removeFromTop (10);
                tx.removeFromTop (6);
                g.setColour (PinkXP::face);
                g.fillRect (barRc);
                const int fillW = (int) std::round ((float) juce::jmax (0, barRc.getWidth() - 2) * ratio);
                if (fillW > 0)
                {
                    g.setColour (isMax ? juce::Colour (0xffffb830) : PinkXP::pink500);
                    g.fillRect (barRc.getX() + 1, barRc.getY() + 1, fillW, juce::jmax (2, barRc.getHeight() - 2));
                }
                g.setColour (PinkXP::ink);
                g.drawRect (barRc, 1);

                // 今日互动上限进度
                g.setColour (PinkXP::ink.withAlpha (0.88f));
                PinkXP::SymbolGlyphs::drawText (g, y2k::trf ("Today: Pat {0}/{1} | Feed {2}/{3} | Catch {4}/{5}",
                                                             juce::String (snap_.dailyPatEarned),
                                                             juce::String (snap_.dailyPatCap),
                                                             juce::String (snap_.dailyFeedEarned),
                                                             juce::String (snap_.dailyFeedCap),
                                                             juce::String (snap_.dailyCatchEarned),
                                                             juce::String (snap_.dailyCatchCap)),
                                                tx.removeFromTop (18), juce::Justification::centredLeft, bodyFont);

                // 陪伴与听歌时长
                const auto compHrs  = juce::String (snap_.companionSeconds / 3600.0, 1);
                const auto musicHrs = juce::String (snap_.musicCompanionSeconds / 3600.0, 1);
                PinkXP::SymbolGlyphs::drawText (g, y2k::trf ("Companion: {0}h  |  Music: {1}h", compHrs, musicHrs),
                                                tx.removeFromTop (18), juce::Justification::centredLeft, bodyFont);

                // 听歌口味人设
                if (snap_.tastePersonaTitle.isNotEmpty())
                {
                    g.setColour (PinkXP::sel);
                    PinkXP::SymbolGlyphs::drawText (g, y2k::trf ("Music Taste: {0}", snap_.tastePersonaTitle),
                                                    tx.removeFromTop (18), juce::Justification::centredLeft, bodyFont);
                }

                tx.removeFromTop (4);
                // 最爱零食（2x 像素图标 + 名称）
                auto favRow = tx.removeFromTop (28);
                y2k::petui::drawDialogShell (g, favRow, PinkXP::face, false);
                const auto favSafe = y2k::petui::computeSafeContentInsets (favRow, false);
                auto favIn = favRow.reduced (juce::jmax (4, favSafe.left), 2);
                drawDexPixelSnack (g, snap_.favoriteSnackIndex, favIn.getX() + 2, favIn.getCentreY() - 12, 2);
                favIn.removeFromLeft (30);
                g.setColour (PinkXP::ink);
                PinkXP::SymbolGlyphs::drawText (g, y2k::trf ("Favorite: {0} (2x)", snap_.favoriteSnackName),
                                                favIn, juce::Justification::centredLeft, smallFont);

                if (tx.getHeight() >= 16)
                {
                    tx.removeFromTop (4);
                    g.setColour (PinkXP::ink.withAlpha (0.76f));
                    const auto bottomLine = snap_.isEgg
                                                ? y2k::tr ("Play music or any audio to hatch this egg!")
                                                : (snap_.favoriteTrackTitle.isNotEmpty()
                                                       ? y2k::trf ("Favorite Track: {0}", snap_.favoriteTrackTitle)
                                                       : getSpeciesDexBio (snap_.roleName));
                    PinkXP::SymbolGlyphs::drawText (g, bottomLine, tx, juce::Justification::centredLeft, bodyFont);
                }
            }
        }

        y2k::petui::drawDialogShellRimOverlay (g, b, PinkXP::face, false);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.y < 28 && ! closeBtn_.getBounds().contains (e.getPosition()))
        {
            if (auto* top = getTopLevelComponent())
            {
                draggingWindow_  = true;
                dragStartWin_    = top->getPosition();
                dragStartScreen_ = e.getScreenPosition();
            }
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (draggingWindow_)
            if (auto* top = getTopLevelComponent())
                top->setTopLeftPosition (dragStartWin_ + (e.getScreenPosition() - dragStartScreen_));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        draggingWindow_ = false;
    }

private:
    PetProfileSnapshot  snap_;
    PetProfileCallbacks callbacks_;
    juce::Image         trimmedPortrait_;
    bool                draggingWindow_ = false;
    juce::Point<int>    dragStartWin_;
    juce::Point<int>    dragStartScreen_;
    PinkXP::TitleBarCloseButton closeBtn_;
    juce::TextButton            dexBtn_;
};

class PetProfileWindow : public juce::DocumentWindow
{
public:
    PetProfileWindow (PetProfileSnapshot snap, PetProfileCallbacks cbs,
                      const juce::Component& source, juce::Rectangle<int> anchorScreenRect)
        : juce::DocumentWindow (y2k::tr ("VirtuPet Profile"),
                                juce::Colours::transparentBlack,
                                0,
                                false /*addToDesktop*/),
          onClose_ (cbs.onCloseRequested)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (0);
        setResizable (false, false);
        setDropShadowEnabled (false);
        setOpaque (false);
        setAlwaysOnTop (true);
        setLookAndFeel (&getPinkXPLookAndFeel());

        setContentOwned (new PetProfileContent (std::move (snap), std::move (cbs)), true);
        const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
            *this, getWidth(), getHeight(), anchorScreenRect, &source);
        addToDesktop();
       #if JUCE_WINDOWS
        if (auto* peer = getPeer())
            if (peer->getAvailableRenderingEngines().size() > 1)
                peer->setCurrentRenderingEngine (0);
       #endif
        themeSubToken_ = PinkXP::subscribeThemeChanged ([this]()
        {
            setBackgroundColour (juce::Colours::transparentBlack);
            setOpaque (false);
            if (auto* c = getContentComponent())
                c->resized();
            sendLookAndFeelChange();
            repaint();
        });
        langSubToken_ = y2k::i18n::subscribe ([this]()
        {
            setName (y2k::tr ("VirtuPet Profile"));
            repaint();
        });
        setVisible (true);
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon);
    }

    ~PetProfileWindow() override
    {
        if (langSubToken_ > 0)
            y2k::i18n::unsubscribe (langSubToken_);
        if (themeSubToken_ >= 0)
            PinkXP::unsubscribeThemeChanged (themeSubToken_);
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics&) override {}

    void closeButtonPressed() override
    {
        if (onClose_)
            onClose_();
    }

private:
    std::function<void ()> onClose_;
    int themeSubToken_ = -1;
    int langSubToken_  = 0;
};

} // namespace

std::unique_ptr<juce::DocumentWindow> createPixelDexWindow (const juce::String& activeRoleName,
                                                            DexWindowCallbacks callbacks,
                                                            const juce::Component& source,
                                                            juce::Rectangle<int> anchorScreenRect)
{
    return std::make_unique<PixelDexWindow> (activeRoleName, std::move (callbacks), source, anchorScreenRect);
}

std::unique_ptr<juce::DocumentWindow> createPetProfileWindow (PetProfileSnapshot snapshot,
                                                              PetProfileCallbacks callbacks,
                                                              const juce::Component& source,
                                                              juce::Rectangle<int> anchorScreenRect)
{
    return std::make_unique<PetProfileWindow> (std::move (snapshot), std::move (callbacks), source, anchorScreenRect);
}

} // namespace y2k::petdex

namespace y2k::petui
{

namespace
{
juce::Path makeRoundedRectPath (juce::Rectangle<float> r, float radius)
{
    juce::Path p;
    if (r.isEmpty())
        return p;
    const float clamped = juce::jlimit (0.0f, juce::jmin (r.getWidth(), r.getHeight()) * 0.5f, radius);
    if (clamped > 0.01f)
        p.addRoundedRectangle (r, clamped);
    else
        p.addRectangle (r);
    return p;
}

float computeChordSafeHorizontalInset (float radius, float borderAllowance, int padY, float minRatio) noexcept
{
    if (radius <= 0.5f)
        return 4.0f;
    const float rEff = juce::jmax (1.0f, radius - borderAllowance);
    const float dy   = juce::jmax (0.0f, radius - (float) padY);
    float chordX = radius;
    if (dy < rEff)
        chordX = radius - std::sqrt (juce::jmax (0.0f, rEff * rEff - dy * dy)) + 1.0f;
    return juce::jmax (std::ceil (radius * minRatio), std::ceil (chordX));
}
} // namespace

juce::Path buildSurfaceClipPath (juce::Rectangle<int> rect, bool keyMode, float extraInset)
{
    if (rect.isEmpty())
        return {};

    const auto f = rect.toFloat();
    const float w = f.getWidth();
    const float h = f.getHeight();
    const auto skin = PinkXP::getCurrentSkin();
    const auto& tokens = PinkXP::getSkinTokens();
    const bool useKeyShape = keyMode && rect.getHeight() <= 48;

    if (PinkXP::Liquid::enabled())
    {
        const float baseRad = useKeyShape
                                  ? juce::jmin (tokens.cardRadius, juce::jmin (w, h) * 0.45f)
                                  : (float) PinkXP::Liquid::shellRadius (rect);
        return makeRoundedRectPath (f.reduced (extraInset), juce::jmax (0.0f, baseRad - extraInset));
    }

    if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
    {
        const float baseRad = juce::jmin (tokens.cardRadius, juce::jmin (w, h) * 0.45f);
        return makeRoundedRectPath (f.reduced (extraInset), juce::jmax (0.0f, baseRad - extraInset));
    }

    if (PinkXP::Millennium::enabled())
    {
        if (skin == PinkXP::SkinId::midnightVCD)
            return {};

        if (skin == PinkXP::SkinId::miniDV)
        {
            if (useKeyShape)
            {
                if (extraInset <= 0.01f)
                    return makeRoundedRectPath (f.reduced (0.5f), 2.3f);
                return makeRoundedRectPath (f.reduced (0.5f + extraInset), juce::jmax (0.0f, 2.3f - extraInset));
            }
            return {};
        }

        if (useKeyShape)
        {
            const auto bb = f.reduced (0.8f + extraInset);
            if (skin == PinkXP::SkinId::flipPhone)
                return makeRoundedRectPath (bb, juce::jmax (0.0f, (h * 0.5f) - 0.8f - extraInset));
            if (skin == PinkXP::SkinId::airPop)
                return makeRoundedRectPath (bb, juce::jmax (0.0f, 13.0f - extraInset));
            if (skin == PinkXP::SkinId::purikura)
                return makeRoundedRectPath (bb, juce::jmax (0.0f, juce::jmin (8.0f, h * 0.42f) - extraInset));
        }

        if (extraInset <= 0.01f)
        {
            // Outer silhouette clip: leaves 100% alpha=0 outside all rounded/chamfered corners
            // (including clipping Purikura's +1.6px offset shadow cleanly at the 4 corners).
            if (skin == PinkXP::SkinId::purikura)
                return makeRoundedRectPath (f, juce::jmin (7.0f, w * 0.5f, h * 0.5f));
            if (skin == PinkXP::SkinId::flipPhone)
                return makeRoundedRectPath (f, juce::jmin (9.5f, w * 0.5f, h * 0.5f));
            if (skin == PinkXP::SkinId::airPop)
                return makeRoundedRectPath (f, juce::jmin (juce::jmax (4.0f, (float) PinkXP::ui (10) - 0.8f),
                                                           w * 0.5f, h * 0.5f));
            return PinkXP::Millennium::frameOutline (rect, 0.0f);
        }

        return PinkXP::Millennium::frameOutline (rect, 0.85f + extraInset);
    }

    if (skin == PinkXP::SkinId::pinkXP && PinkXP::Desktop::luna())
    {
        const float baseRad = useKeyShape ? 3.0f : 4.0f;
        return makeRoundedRectPath (f.reduced (extraInset), juce::jmax (0.0f, baseRad - extraInset));
    }

    if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
    {
        const float baseRad = juce::jmin (2.0f, juce::jmin (w, h) * 0.25f);
        return makeRoundedRectPath (f.reduced (extraInset), juce::jmax (0.0f, baseRad - extraInset));
    }

    return {};
}

bool skinHasTransparentCorners (juce::Rectangle<int> rect, bool keyMode) noexcept
{
    if (rect.getWidth() < 12 || rect.getHeight() < 10)
        return false;

    const auto skin = PinkXP::getCurrentSkin();
    const auto& tokens = PinkXP::getSkinTokens();
    const bool useKeyShape = keyMode && rect.getHeight() <= 48;

    if (PinkXP::Liquid::enabled() || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
        return true;

    if (PinkXP::Millennium::enabled())
    {
        if (skin == PinkXP::SkinId::midnightVCD)
            return false;
        if (skin == PinkXP::SkinId::miniDV)
            return useKeyShape;
        return true;
    }

    if (skin == PinkXP::SkinId::pinkXP && PinkXP::Desktop::luna())
        return true;

    return false;
}

bool skinHasAllFourTransparentCorners (juce::Rectangle<int> rect, bool keyMode) noexcept
{
    if (! skinHasTransparentCorners (rect, keyMode))
        return false;

    const auto skin = PinkXP::getCurrentSkin();
    // Blueberry MD, Basement Rave, and Redline 02 have asymmetric chamfers (TL + BR cut, TR + BL near-square).
    if (skin == PinkXP::SkinId::blueberryMD
        || skin == PinkXP::SkinId::basementRave
        || skin == PinkXP::SkinId::redline)
        return false;

    return true;
}

SurfaceInsets computeSafeContentInsets (juce::Rectangle<int> rect, bool keyMode) noexcept
{
    SurfaceInsets in;
    const int w = juce::jmax (1, rect.getWidth());
    const int h = juce::jmax (1, rect.getHeight());
    const auto skin = PinkXP::getCurrentSkin();
    const auto& tokens = PinkXP::getSkinTokens();
    const bool useKeyShape = keyMode && h <= 48;

    if (PinkXP::Millennium::enabled())
    {
        switch (skin)
        {
            case PinkXP::SkinId::flipPhone:
            {
                in.hasShapedCorners = true;
                if (useKeyShape)
                {
                    const float R = juce::jmin ((float) h * 0.5f, (float) w * 0.5f);
                    in.cornerRadius = R;
                    in.top = in.bottom = juce::jlimit (4, 6, h / 8);
                    const int px = (int) computeChordSafeHorizontalInset (R, 3.0f, in.top, 0.68f);
                    in.left = in.right = juce::jmin (px, w / 4);
                }
                else
                {
                    const float R = juce::jmin (11.0f, (float) w * 0.45f, (float) h * 0.45f);
                    in.cornerRadius = R;
                    in.top = in.bottom = 5;
                    const int px = (int) computeChordSafeHorizontalInset (R, 2.6f, in.top, 0.72f);
                    in.left = in.right = juce::jmin (juce::jmax (8, px), w / 4);
                }
                return in;
            }

            case PinkXP::SkinId::airPop:
            {
                in.hasShapedCorners = true;
                if (useKeyShape)
                {
                    const float R = juce::jmin (13.0f, (float) w * 0.5f, (float) h * 0.5f);
                    in.cornerRadius = R;
                    in.top = in.bottom = 5;
                    const int px = (int) computeChordSafeHorizontalInset (R, 2.5f, in.top, 0.75f);
                    in.left = in.right = juce::jmin (juce::jmax (10, px), w / 4);
                }
                else
                {
                    const float R = juce::jmin ((float) PinkXP::ui (10), (float) w * 0.45f, (float) h * 0.45f);
                    in.cornerRadius = R;
                    in.top = in.bottom = 5;
                    const int px = (int) computeChordSafeHorizontalInset (R, 2.5f, in.top, 0.75f);
                    in.left = in.right = juce::jmin (juce::jmax (8, px), w / 4);
                }
                return in;
            }

            case PinkXP::SkinId::purikura:
            {
                in.hasShapedCorners = true;
                if (useKeyShape)
                {
                    const float R = juce::jmin (8.0f, (float) h * 0.42f, (float) w * 0.5f);
                    in.cornerRadius = R;
                    in.top    = 5;
                    in.bottom = 6; // +1px sticker drop shadow clearance
                    const int px = (int) computeChordSafeHorizontalInset (R, 2.6f, in.top, 0.75f);
                    in.left  = juce::jmin (juce::jmax (8, px), w / 4);
                    in.right = juce::jmin (in.left + 1, w / 4);
                }
                else
                {
                    const float R = juce::jmin (7.0f, (float) w * 0.45f, (float) h * 0.45f);
                    in.cornerRadius = R;
                    in.top    = 5;
                    in.bottom = 6;
                    in.left   = juce::jmin (8, w / 4);
                    in.right  = juce::jmin (9, w / 4);
                }
                return in;
            }

            case PinkXP::SkinId::redline:
            {
                in.hasShapedCorners = true;
                in.cornerRadius = (float) PinkXP::ui (7);
                in.top = in.bottom = 4;
                in.left = in.right = juce::jmin (juce::jmax (8, PinkXP::ui (7) + 1), w / 4);
                return in;
            }

            case PinkXP::SkinId::basementRave:
            {
                in.hasShapedCorners = true;
                in.cornerRadius = useKeyShape ? 5.0f : 6.0f;
                in.top = in.bottom = 4;
                in.left = in.right = juce::jmin (8, w / 4);
                return in;
            }

            case PinkXP::SkinId::blueberryMD:
            case PinkXP::SkinId::dolphinDeck:
            {
                in.hasShapedCorners = true;
                in.cornerRadius = 4.0f;
                in.top = in.bottom = 4;
                in.left = in.right = juce::jmin (7, w / 4);
                return in;
            }

            case PinkXP::SkinId::miniDV:
            {
                in.hasShapedCorners = useKeyShape;
                in.cornerRadius = useKeyShape ? 1.7f : 0.0f;
                in.top = in.bottom = 4;
                in.left = in.right = 5;
                return in;
            }

            case PinkXP::SkinId::midnightVCD:
            default:
            {
                in.top = 3;
                in.left = 4;
                in.bottom = 5;
                in.right = 5;
                return in;
            }
        }
    }

    if (PinkXP::Liquid::enabled() || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
    {
        in.hasShapedCorners = true;
        const float R = useKeyShape
                            ? juce::jmin (tokens.cardRadius, juce::jmin ((float) w, (float) h) * 0.45f)
                            : (float) PinkXP::Liquid::shellRadius (rect);
        in.cornerRadius = R;
        in.top = in.bottom = useKeyShape ? 4 : 5;
        const int px = useKeyShape ? juce::jmax (7, (int) std::ceil (R) + 1)
                                   : (int) computeChordSafeHorizontalInset (R, 2.2f, in.top, 0.75f);
        in.left = in.right = juce::jmin (juce::jmax (7, px), w / 4);
        return in;
    }

    if (skin == PinkXP::SkinId::pinkXP && PinkXP::Desktop::luna())
    {
        in.hasShapedCorners = true;
        in.cornerRadius = useKeyShape ? 3.0f : 4.0f;
        in.top = in.bottom = 4;
        in.left = in.right = 5;
        return in;
    }

    if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
    {
        in.cornerRadius = 2.0f;
        in.top = in.bottom = 4;
        in.left = in.right = 5;
        return in;
    }

    return in;
}

void drawDialogShell (juce::Graphics& g,
                      juce::Rectangle<int> rect,
                      juce::Colour fill,
                      bool recessed)
{
    if (rect.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    const auto skin = PinkXP::getCurrentSkin();
    const auto& tokens = PinkXP::getSkinTokens();

    if (PinkXP::Liquid::enabled())
    {
        if (recessed)
        {
            const float rad = juce::jmin (6.0f, juce::jmin ((float) rect.getWidth(), (float) rect.getHeight()) * 0.35f);
            PinkXP::Liquid::drawSurface (g, rect.toFloat(), PinkXP::Liquid::Surface::well,
                                         fill, PinkXP::accent2, rad);
        }
        else
        {
            PinkXP::Liquid::drawPopupPanel (g, rect, fill, PinkXP::sel);
        }
        return;
    }

    if (PinkXP::Millennium::enabled())
    {
        if (const auto outerClip = buildSurfaceClipPath (rect, false, 0.0f); ! outerClip.isEmpty())
            g.reduceClipRegion (outerClip);

        const auto contour = PinkXP::Millennium::frameOutline (rect);
        g.setColour (fill);
        if (! contour.isEmpty())
            g.fillPath (contour);
        else
            g.fillRect (rect);

        PinkXP::Millennium::drawFrame (g, rect, fill,
                                       recessed ? PinkXP::Millennium::Relief::recessed
                                                : PinkXP::Millennium::Relief::raised);
        return;
    }

    if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
    {
        const auto rf = rect.toFloat();
        const float rad = juce::jmin (tokens.cardRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.45f);
        const bool isDark = fill.getPerceivedBrightness() < 0.45f;
        g.setColour (fill);
        g.fillRoundedRectangle (rf, rad);
        if (! recessed && rf.getHeight() >= 10.0f)
        {
            auto sheen = rf.reduced (1.5f);
            sheen.setHeight (sheen.getHeight() * 0.35f);
            juce::ColourGradient dome (juce::Colours::white.withAlpha (isDark ? 0.14f : 0.30f),
                                       0.0f, sheen.getY(),
                                       juce::Colours::white.withAlpha (0.02f),
                                       0.0f, sheen.getBottom(), false);
            g.setGradientFill (dome);
            g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.5f));
        }
        g.setColour (PinkXP::dark.withAlpha (isDark ? 0.44f : 0.34f));
        g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
        return;
    }

    if (skin == PinkXP::SkinId::pinkXP && PinkXP::Desktop::luna())
    {
        if (const auto outerClip = buildSurfaceClipPath (rect, false, 0.0f); ! outerClip.isEmpty())
            g.reduceClipRegion (outerClip);

        if (recessed)
        {
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::dark.withAlpha (0.45f));
            g.drawRoundedRectangle (rect.toFloat().reduced (0.5f), 4.0f, 1.0f);
        }
        else
        {
            PinkXP::Desktop::dialogFrame (g, rect);
        }
        return;
    }

    if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
    {
        const auto rf = rect.toFloat();
        const float rad = juce::jmin (2.0f, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.25f);
        const bool isDark = fill.getPerceivedBrightness() < 0.45f;
        g.setColour (recessed ? fill.interpolatedWith (juce::Colours::black, isDark ? 0.16f : 0.06f) : fill);
        g.fillRoundedRectangle (rf, rad);
        g.setColour (PinkXP::sel.withAlpha (recessed ? 0.55f : 0.85f));
        g.drawRoundedRectangle (rf.reduced (0.75f), juce::jmax (0.5f, rad - 0.5f), 1.25f);
        return;
    }

    if (recessed)
        PinkXP::drawSunken (g, rect, fill);
    else
        PinkXP::drawRaised (g, rect, fill);
}

void clipDialogInterior (juce::Graphics& g, juce::Rectangle<int> rect)
{
    if (rect.isEmpty())
        return;

    if (PinkXP::Liquid::enabled())
    {
        PinkXP::Liquid::clipPopupInterior (g, rect);
        return;
    }

    if (const auto inner = buildSurfaceClipPath (rect, false, 1.4f); ! inner.isEmpty())
        g.reduceClipRegion (inner);
}

void drawDialogShellRimOverlay (juce::Graphics& g,
                                juce::Rectangle<int> rect,
                                juce::Colour fill,
                                bool recessed)
{
    if (rect.isEmpty())
        return;

    const auto skin = PinkXP::getCurrentSkin();
    const auto& tokens = PinkXP::getSkinTokens();

    if (PinkXP::Millennium::enabled())
    {
        juce::Graphics::ScopedSaveState ss (g);
        if (const auto outerClip = buildSurfaceClipPath (rect, false, 0.0f); ! outerClip.isEmpty())
            g.reduceClipRegion (outerClip);
        PinkXP::Millennium::drawFrame (g, rect, fill,
                                       recessed ? PinkXP::Millennium::Relief::recessed
                                                : PinkXP::Millennium::Relief::raised);
        return;
    }

    if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass && ! PinkXP::Liquid::enabled())
    {
        const auto rf = rect.toFloat();
        const float rad = juce::jmin (tokens.cardRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.45f);
        const bool isDark = fill.getPerceivedBrightness() < 0.45f;
        g.setColour (PinkXP::dark.withAlpha (isDark ? 0.44f : 0.34f));
        g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
        return;
    }

    if (skin == PinkXP::SkinId::pinkXP && PinkXP::Desktop::luna())
    {
        juce::Graphics::ScopedSaveState ss (g);
        if (const auto outerClip = buildSurfaceClipPath (rect, false, 0.0f); ! outerClip.isEmpty())
            g.reduceClipRegion (outerClip);
        g.setColour (PinkXP::sel.darker (0.38f));
        g.drawRoundedRectangle (rect.toFloat().reduced (0.75f), 3.5f, 1.5f);
    }
}

void drawDialogTitleBar (juce::Graphics& g,
                         juce::Rectangle<int> shellBounds,
                         juce::Rectangle<int> titleBarBounds,
                         const juce::String& titleText,
                         float fontHeight)
{
    if (titleBarBounds.isEmpty())
        return;

    using PinkXP::ui;
    if (PinkXP::Liquid::enabled())
    {
        // Fill flush to the clipped glass shell rim (no double rounded inner title bar).
        const auto band = titleBarBounds.withTop (shellBounds.getY())
                                        .withLeft (shellBounds.getX())
                                        .withRight (shellBounds.getRight());
        PinkXP::Liquid::drawSurface (g, band.toFloat(), PinkXP::Liquid::Surface::band,
                                     PinkXP::face, PinkXP::sel, 0.0f);
        PinkXP::Liquid::drawMark (g, titleBarBounds.withTrimmedLeft (ui (8)).withWidth (ui (16)));
        g.setColour (PinkXP::Liquid::textColour());
        PinkXP::SymbolGlyphs::drawText (g, titleText,
                                        titleBarBounds.withTrimmedLeft (ui (28)).withTrimmedRight (ui (30)),
                                        juce::Justification::centredLeft,
                                        PinkXP::captionFont (titleText, fontHeight));
        return;
    }

    if (PinkXP::Millennium::enabled())
    {
        const auto band = titleBarBounds.withTop (shellBounds.getY() + 1)
                                        .withLeft (shellBounds.getX() + 1)
                                        .withRight (shellBounds.getRight() - 1);
        PinkXP::drawPinkTitleBar (g, band, titleText, fontHeight);
        return;
    }

    if (PinkXP::getCurrentSkin() == PinkXP::SkinId::pinkXP && PinkXP::Desktop::luna())
    {
        const auto band = titleBarBounds.withTop (shellBounds.getY())
                                        .withLeft (shellBounds.getX())
                                        .withRight (shellBounds.getRight());
        PinkXP::drawPinkTitleBar (g, band, titleText, fontHeight);
        return;
    }

    PinkXP::drawPinkTitleBar (g, titleBarBounds, titleText, fontHeight);
}

void drawCardSurface (juce::Graphics& g,
                      juce::Rectangle<int> rect,
                      juce::Colour fill,
                      bool keyMode,
                      juce::Colour accentEdge,
                      juce::Colour accentGlint)
{
    if (rect.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    const auto skin = PinkXP::getCurrentSkin();
    const auto& tokens = PinkXP::getSkinTokens();
    const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;

    if (PinkXP::Millennium::enabled())
    {
        if (keyMode && rect.getHeight() <= 48)
        {
            if (skin == PinkXP::SkinId::miniDV)
                if (const auto outerClip = buildSurfaceClipPath (rect, true, 0.0f); ! outerClip.isEmpty())
                    g.reduceClipRegion (outerClip);
            PinkXP::Millennium::drawKey (g, rect, fill, PinkXP::Millennium::Relief::raised);
            return;
        }
        drawDialogShell (g, rect, fill, false);
        return;
    }

    if (skin == PinkXP::SkinId::pinkXP)
    {
        PinkXP::Desktop::drawControl (g, rect, fill, false, false);
        return;
    }

    switch (tokens.frameStyle)
    {
        case PinkXP::FrameStyle::pixelBevel:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::shdw.withAlpha (isDark ? 0.62f : 0.48f));
            g.drawRect (rect, 1);
            if (rect.getWidth() >= 4 && rect.getHeight() >= 4)
            {
                g.setColour (PinkXP::hl.withAlpha (isDark ? 0.16f : 0.65f));
                g.fillRect (rect.getX() + 1, rect.getY() + 1, rect.getWidth() - 2, 1);
                g.fillRect (rect.getX() + 1, rect.getY() + 1, 1, rect.getHeight() - 2);
            }
            break;

        case PinkXP::FrameStyle::machinedChrome:
        {
            juce::ColourGradient grad (fill.interpolatedWith (juce::Colours::white, isDark ? 0.14f : 0.24f),
                                       0.0f, (float) rect.getY(),
                                       fill.interpolatedWith (juce::Colours::black, isDark ? 0.12f : 0.08f),
                                       0.0f, (float) rect.getBottom(), false);
            grad.addColour (0.38, fill.interpolatedWith (juce::Colours::white, isDark ? 0.05f : 0.10f));
            grad.addColour (0.42, fill.interpolatedWith (juce::Colours::black, isDark ? 0.05f : 0.03f));
            g.setGradientFill (grad);
            g.fillRect (rect);
            g.setColour (PinkXP::dark.withAlpha (isDark ? 0.88f : 0.75f));
            g.drawRect (rect, 1);
            if (rect.getWidth() >= 4 && rect.getHeight() >= 4)
            {
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.48f)
                                       .withAlpha (isDark ? 0.28f : 0.72f));
                g.fillRect (rect.getX() + 1, rect.getY() + 1, rect.getWidth() - 2, 1);
                g.fillRect (rect.getX() + 1, rect.getY() + 1, 1, rect.getHeight() - 2);
            }
            break;
        }

        case PinkXP::FrameStyle::frostedGlass:
        {
            const auto rf = rect.toFloat();
            const float rad = keyMode
                                  ? juce::jmin (tokens.cardRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.45f)
                                  : (float) PinkXP::Liquid::shellRadius (rect);
            if (PinkXP::Liquid::enabled())
            {
                PinkXP::Liquid::drawSurface (g, rf, PinkXP::Liquid::Surface::panel, fill, accentGlint, rad);
                break;
            }
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            if (rf.getHeight() >= 10.0f)
            {
                auto sheen = rf.reduced (1.5f);
                sheen.setHeight (sheen.getHeight() * 0.40f);
                juce::ColourGradient dome (juce::Colours::white.withAlpha (isDark ? 0.16f : 0.34f),
                                           0.0f, sheen.getY(),
                                           juce::Colours::white.withAlpha (0.02f),
                                           0.0f, sheen.getBottom(), false);
                g.setGradientFill (dome);
                g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.5f));
            }
            g.setColour (PinkXP::dark.withAlpha (isDark ? 0.40f : 0.32f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            if (rect.getWidth() >= 10 && rect.getHeight() >= 8)
            {
                const int inset = juce::jmax (3, (int) std::round (rad * 0.60f));
                g.setColour (juce::Colours::white.withAlpha (isDark ? 0.30f : 0.72f));
                g.fillRect (rect.getX() + inset, rect.getY() + 1, juce::jmax (1, rect.getWidth() - inset * 2), 1);
            }
            break;
        }

        case PinkXP::FrameStyle::neonTube:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (2.0f, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.25f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            g.setColour (accentEdge.withAlpha (0.32f));
            g.drawRoundedRectangle (rf.reduced (1.0f), juce::jmax (0.5f, rad - 0.5f), 2.0f);
            g.setColour (accentEdge.interpolatedWith (juce::Colours::white, 0.32f).withAlpha (0.88f));
            g.drawRoundedRectangle (rf.reduced (1.0f), juce::jmax (0.5f, rad - 0.5f), 1.0f);
            PinkXP::drawPixelCorners (g, rect.reduced (1),
                                      accentEdge.interpolatedWith (juce::Colours::white, 0.52f), 4, 1);
            break;
        }

        case PinkXP::FrameStyle::crtPhosphor:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (accentEdge.withAlpha (0.82f));
            g.drawRect (rect, 1);
            if (rect.getWidth() >= 6 && rect.getHeight() >= 6)
            {
                g.setColour (accentEdge.withAlpha (0.20f));
                g.drawRect (rect.reduced (1), 1);
            }
            break;

        case PinkXP::FrameStyle::modernStudio:
        default:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (tokens.cardRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.45f);
            g.setColour (fill);
            if (rad > 0.01f)
            {
                g.fillRoundedRectangle (rf, rad);
                g.setColour (PinkXP::skinHairlineOn (PinkXP::face, 0.20f));
                g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            }
            else
            {
                g.fillRect (rect);
                g.setColour (PinkXP::skinHairlineOn (PinkXP::face, 0.20f));
                g.drawRect (rect, 1);
            }
            break;
        }
    }
}

} // namespace y2k::petui
