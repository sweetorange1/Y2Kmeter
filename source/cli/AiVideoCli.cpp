#include "source/cli/AiVideoCli.h"

#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/export/BackgroundVideoReader.h"
#include "source/export/Mp4VideoEncoder.h"
#include "source/export/OfflineVideoExporter.h"
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ShareCardRenderer.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/StereoFieldModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/StereoSpeakersModule.h"
#include "source/ui/modules/SystemMonitorModule.h"
#include "source/ui/modules/TempoKeyModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/ui/palette/ThemeSpec.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::cli
{
namespace
{

// ============================================================================
// 1. Reliable UTF-8 Console / Pipe I/O (Works under Win32 GUI + .com shim)
// ============================================================================
struct CliStreams
{
    juce::String* captureOut = nullptr;
    juce::String* captureErr = nullptr;

    void initConsoleIfNeeded() const
    {
       #if JUCE_WINDOWS
        if (captureOut != nullptr || captureErr != nullptr)
            return;
        HANDLE hOut = ::GetStdHandle (STD_OUTPUT_HANDLE);
        if (hOut == nullptr || hOut == INVALID_HANDLE_VALUE)
            ::AttachConsole (ATTACH_PARENT_PROCESS);
       #endif
    }

    static void writeRawHandle (bool isErr, const juce::String& text)
    {
        const auto utf8 = text.toRawUTF8();
        const size_t len = std::strlen (utf8);
        if (len == 0)
            return;

       #if JUCE_WINDOWS
        HANDLE h = ::GetStdHandle (isErr ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
        if (h != nullptr && h != INVALID_HANDLE_VALUE)
        {
            DWORD written = 0;
            ::WriteFile (h, utf8, (DWORD) len, &written, nullptr);
            return;
        }
       #endif
        FILE* f = isErr ? stderr : stdout;
        std::fwrite (utf8, 1, len, f);
        std::fflush (f);
    }

    void out (const juce::String& s) const
    {
        if (captureOut != nullptr)
            *captureOut += s;
        else
            writeRawHandle (false, s);
    }

    void outLine (const juce::String& s) const { out (s + "\n"); }

    void err (const juce::String& s) const
    {
        if (captureErr != nullptr)
            *captureErr += s;
        else
            writeRawHandle (true, s);
    }

    void errLine (const juce::String& s) const { err (s + "\n"); }
};

juce::String toCompactJson (const juce::var& v)
{
    return juce::JSON::toString (v, true);
}

juce::String toPrettyJson (const juce::var& v)
{
    return juce::JSON::toString (v, false);
}

juce::String normalizeKey (const juce::String& raw)
{
    juce::String out;
    for (auto p = raw.getCharPointer(); ! p.isEmpty();)
    {
        const auto ch = p.getAndAdvance();
        if (ch == '_' || ch == '-' || ch == ' ' || ch == '/' || ch == '.')
            continue;
        out += juce::String::charToString (juce::CharacterFunctions::toLowerCase (ch));
    }
    return out.replace ("colour", "color");
}

int snap8 (int v, int minV = 0) noexcept
{
    return juce::jmax (minV, ((v + 4) / 8) * 8);
}

juce::var getPropOr (const juce::DynamicObject& obj, const juce::Identifier& key, const juce::var& fallback)
{
    if (! obj.hasProperty (key))
        return fallback;
    const auto v = obj.getProperty (key);
    return v.isVoid() ? fallback : v;
}

// ============================================================================
// 2. Skin / Theme / Backdrop / Format Registries
// ============================================================================
struct SkinEntry
{
    PinkXP::SkinId id;
    const char*    slug;
    const char*    name;
    const char*    variant0;
    const char*    variant1;
};

const std::vector<SkinEntry>& getSkinEntries()
{
    static const std::vector<SkinEntry> kSkins = {
        { PinkXP::SkinId::pixelClassic, "pixel_classic", "Pixel Classic",   nullptr,   nullptr   },
        { PinkXP::SkinId::pinkXP,       "pink_xp",       "Windows Classic", "classic", "luna"    },
        { PinkXP::SkinId::chrome,       "chrome",        "Millennium Metal","ice",     "mercury" },
        { PinkXP::SkinId::modern,       "modern",        "Modern Minimal",  nullptr,   nullptr   },
        { PinkXP::SkinId::glass,        "glass",         "Liquid Glass",    nullptr,   nullptr   },
        { PinkXP::SkinId::neon,         "neon",          "Neon Cyber",      nullptr,   nullptr   },
        { PinkXP::SkinId::crt,          "crt",           "CRT Terminal",    nullptr,   nullptr   },
        { PinkXP::SkinId::blueberryMD,  "blueberry_md",  "Blueberry MD",    nullptr,   nullptr   },
        { PinkXP::SkinId::midnightVCD,  "midnight_vcd",  "Midnight VCD",    nullptr,   nullptr   },
        { PinkXP::SkinId::dolphinDeck,  "dolphin_deck",  "Dolphin Deck",    nullptr,   nullptr   },
        { PinkXP::SkinId::purikura,     "purikura",      "Purikura",        nullptr,   nullptr   },
        { PinkXP::SkinId::basementRave, "basement_rave", "Basement Rave",   nullptr,   nullptr   },
        { PinkXP::SkinId::flipPhone,    "flip_phone",    "Flip Phone",      nullptr,   nullptr   },
        { PinkXP::SkinId::airPop,       "air_pop",       "Air Pop",         nullptr,   nullptr   },
        { PinkXP::SkinId::miniDV,       "mini_dv",       "Mini DV",         nullptr,   nullptr   },
        { PinkXP::SkinId::redline,      "redline",       "Redline 02",      nullptr,   nullptr   }
    };
    return kSkins;
}

bool parseSkinSlug (const juce::String& raw, PinkXP::SkinId& outSkin)
{
    const auto k = normalizeKey (raw);
    if (k.isEmpty())
        return false;

    for (const auto& s : getSkinEntries())
        if (normalizeKey (s.slug) == k || normalizeKey (s.name) == k)
        {
            outSkin = s.id;
            return true;
        }

    // Friendly aliases
    if (k == "pixel" || k == "retro")              { outSkin = PinkXP::SkinId::pixelClassic; return true; }
    if (k == "xp" || k == "win95" || k == "winxp") { outSkin = PinkXP::SkinId::pinkXP;       return true; }
    if (k == "metal" || k == "y2kmetal")           { outSkin = PinkXP::SkinId::chrome;       return true; }
    if (k == "minimal" || k == "fluent")           { outSkin = PinkXP::SkinId::modern;       return true; }
    if (k == "cyber" || k == "neoncyber")          { outSkin = PinkXP::SkinId::neon;         return true; }
    if (k == "terminal" || k == "phosphor")        { outSkin = PinkXP::SkinId::crt;          return true; }
    if (k == "rave" || k == "b1rave")              { outSkin = PinkXP::SkinId::basementRave; return true; }
    if (k == "redline02")                          { outSkin = PinkXP::SkinId::redline;      return true; }
    return false;
}

juce::String skinToSlug (PinkXP::SkinId id)
{
    for (const auto& s : getSkinEntries())
        if (s.id == id)
            return s.slug;
    return "pixel_classic";
}

struct ThemeEntry
{
    PinkXP::ThemeId id;
    const char*     slug;
    const char*     name;
};

const std::vector<ThemeEntry>& getThemeEntries()
{
    static const std::vector<ThemeEntry> kThemes = {
        { PinkXP::ThemeId::blackPink,    "black_pink",    "Black Pink"    },
        { PinkXP::ThemeId::bubblegum,    "bubblegum",     "Bubblegum"     },
        { PinkXP::ThemeId::starlight,    "starlight",     "Starlight"     },
        { PinkXP::ThemeId::cyberLilac,   "cyber_lilac",   "Cyber Lilac"   },
        { PinkXP::ThemeId::tangerinePop, "tangerine_pop", "Tangerine Pop" },
        { PinkXP::ThemeId::aquaPearl,    "aqua_pearl",    "Aqua Pearl"    },
        { PinkXP::ThemeId::matchaSoda,   "matcha_soda",   "Matcha Soda"   },
        { PinkXP::ThemeId::jungle,       "jungle",        "Jungle"        },
        { PinkXP::ThemeId::winXP,        "win_xp",        "Windows XP"    },
        { PinkXP::ThemeId::crimsonNoir,  "crimson_noir",  "Crimson Noir"  },
        { PinkXP::ThemeId::voidGrey,     "void_grey",     "Void Grey"     },
        { PinkXP::ThemeId::paperGrey,    "paper_grey",    "Paper Grey"    }
    };
    return kThemes;
}

bool parseThemeSlug (const juce::String& raw, PinkXP::ThemeId& outTheme)
{
    const auto k = normalizeKey (raw);
    if (k.isEmpty())
        return false;
    for (const auto& t : getThemeEntries())
        if (normalizeKey (t.slug) == k || normalizeKey (t.name) == k)
        {
            outTheme = t.id;
            return true;
        }
    return false;
}

bool parseHexRgb (const juce::String& raw, y2kpal::Rgb8& out)
{
    auto s = raw.trim();
    if (s.startsWithChar ('#')) s = s.substring (1);
    if (s.startsWithIgnoreCase ("0x")) s = s.substring (2);
    if (s.length() == 8) s = s.substring (2); // AARRGGBB -> RRGGBB
    if (s.length() != 6) return false;
    const uint32_t rgb = (uint32_t) s.getHexValue32();
    out.r = (uint8_t) ((rgb >> 16) & 0xFFu);
    out.g = (uint8_t) ((rgb >> 8)  & 0xFFu);
    out.b = (uint8_t) (rgb         & 0xFFu);
    return true;
}

bool parseVideoFormat (const juce::String& raw, y2k::video_export::VideoExportFormat& out)
{
    const auto k = normalizeKey (raw);
    if (k == "16x9" || k == "16:9" || k == "landscape" || k == "landscape16x9" || k == "horizontal"
        || k == "widescreen" || k == "wide" || k == "youtube" || k == "1920x1080" || k == "2560x1440"
        || k == "3840x2160" || k == "1280x720")
    { out = y2k::video_export::VideoExportFormat::landscape16x9; return true; }
    if (k == "9x16" || k == "9:16" || k == "portrait" || k == "portrait9x16" || k == "vertical"
        || k == "shorts" || k == "short" || k == "reels" || k == "reel" || k == "tiktok" || k == "douyin"
        || k == "1080x1920" || k == "1440x2560" || k == "2160x3840" || k == "720x1280")
    { out = y2k::video_export::VideoExportFormat::portrait9x16; return true; }
    if (k == "1x1" || k == "1:1" || k == "square" || k == "square1x1" || k == "instagram" || k == "ig"
        || k == "1080x1080" || k == "1440x1440" || k == "2160x2160")
    { out = y2k::video_export::VideoExportFormat::square1x1; return true; }
    return false;
}

juce::String formatToSlug (y2k::video_export::VideoExportFormat fmt)
{
    switch (fmt)
    {
        case y2k::video_export::VideoExportFormat::portrait9x16: return "9x16";
        case y2k::video_export::VideoExportFormat::square1x1:    return "1x1";
        case y2k::video_export::VideoExportFormat::landscape16x9:
        default:                                                 return "16x9";
    }
}

bool parseResolution (const juce::String& raw, y2k::video_export::VideoExportResolution& out,
                      juce::StringArray* warnings = nullptr)
{
    const auto k = normalizeKey (raw);
    if (k == "1080p" || k == "1080" || k == "fhd" || k == "fullhd" || k == "hd" || k == "p1080"
        || k == "1920x1080" || k == "1080x1920" || k == "1080x1080")
    { out = y2k::video_export::VideoExportResolution::p1080; return true; }
    if (k == "2k" || k == "1440p" || k == "1440" || k == "qhd" || k == "p2k"
        || k == "2560x1440" || k == "1440x2560" || k == "1440x1440")
    { out = y2k::video_export::VideoExportResolution::p2k; return true; }
    if (k == "4k" || k == "2160p" || k == "2160" || k == "uhd" || k == "p4k"
        || k == "3840x2160" || k == "2160x3840" || k == "2160x2160")
    { out = y2k::video_export::VideoExportResolution::p4k; return true; }
    if (k == "720p" || k == "720" || k == "1280x720" || k == "720x1280" || k == "480p" || k == "sd")
    {
        out = y2k::video_export::VideoExportResolution::p1080;
        if (warnings != nullptr)
            warnings->add ("Resolution '" + raw + "' upgraded to minimum supported '1080p' (use --quality web for compact file size).");
        return true;
    }
    return false;
}

juce::String resolutionToSlug (y2k::video_export::VideoExportResolution res)
{
    switch (res)
    {
        case y2k::video_export::VideoExportResolution::p4k:   return "4k";
        case y2k::video_export::VideoExportResolution::p2k:   return "2k";
        case y2k::video_export::VideoExportResolution::p1080:
        default:                                              return "1080p";
    }
}

bool parseBackdropMode (const juce::String& raw, PinkXP::BackdropMode& out)
{
    const auto k = normalizeKey (raw);
    if (k == "normal" || k == "solid" || k == "default")          { out = PinkXP::BackdropMode::normal;      return true; }
    if (k == "transparent" || k == "alpha" || k == "overlay")     { out = PinkXP::BackdropMode::transparent; return true; }
    if (k == "greenscreen" || k == "chroma" || k == "chromakey")  { out = PinkXP::BackdropMode::greenScreen; return true; }
    return false;
}

juce::String backdropToSlug (PinkXP::BackdropMode mode)
{
    switch (mode)
    {
        case PinkXP::BackdropMode::greenScreen:             return "green_screen";
        case PinkXP::BackdropMode::transparent:
        case PinkXP::BackdropMode::transparentClickThrough: return "transparent";
        case PinkXP::BackdropMode::normal:
        default:                                            return "normal";
    }
}

bool parseBackgroundFit (const juce::String& raw, y2k::video_export::BackgroundFit& out)
{
    const auto k = normalizeKey (raw);
    if (k == "auto" || k == "smart" || k == "default")          { out = y2k::video_export::BackgroundFit::autoFit; return true; }
    if (k == "cover" || k == "fill" || k == "crop")             { out = y2k::video_export::BackgroundFit::cover;   return true; }
    if (k == "contain" || k == "fit" || k == "letterbox" || k == "pillarbox")
                                                                { out = y2k::video_export::BackgroundFit::contain; return true; }
    if (k == "stretch")                                         { out = y2k::video_export::BackgroundFit::stretch; return true; }
    return false;
}

juce::String backgroundFitToSlug (y2k::video_export::BackgroundFit fit)
{
    switch (fit)
    {
        case y2k::video_export::BackgroundFit::cover:   return "cover";
        case y2k::video_export::BackgroundFit::contain: return "contain";
        case y2k::video_export::BackgroundFit::stretch: return "stretch";
        case y2k::video_export::BackgroundFit::autoFit:
        default:                                        return "auto";
    }
}

int sanitizeCliFps (int rawFps, juce::StringArray* warnings = nullptr)
{
    if (rawFps == 30 || rawFps == 60 || rawFps == 120)
        return rawFps;
    const int snapped = (rawFps <= 45) ? 30 : ((rawFps <= 90) ? 60 : 120);
    if (warnings != nullptr)
        warnings->add ("FPS " + juce::String (rawFps) + " snapped to nearest supported rate " + juce::String (snapped) + " (supported: 30, 60, 120).");
    return snapped;
}

ModuleType parseModuleTypeWithAliases (const juce::String& raw, bool& outOk)
{
    bool directOk = false;
    const auto direct = stringToModuleType (raw.trim(), &directOk);
    if (directOk)
    {
        outOk = true;
        return direct;
    }

    const auto k = normalizeKey (raw);
    outOk = true;
    if (k == "spectrum" || k == "fft" || k == "eq" || k == "bars" || k == "analyzer" || k == "analyser" || k == "frequency")
        return ModuleType::spectrum;
    if (k == "oscilloscope" || k == "osc" || k == "scope" || k == "lissajous")
        return ModuleType::oscilloscope;
    if (k == "waveform" || k == "wave" || k == "waveformhistory" || k == "wavehistory")
        return ModuleType::waveform;
    if (k == "wovenscope" || k == "woven" || k == "ribbon" || k == "silk" || k == "loom")
        return ModuleType::wovenScope;
    if (k == "visualstage" || k == "polar" || k == "polarradar" || k == "radar" || k == "stage"
        || k == "polarstage" || k == "vortex" || k == "kaleidoscope")
        return ModuleType::visualStage;
    if (k == "spectrogram" || k == "spec" || k == "sonogram" || k == "waterfall")
        return ModuleType::spectrogram;
    if (k == "spectrogram3d" || k == "3dspectrogram" || k == "spec3d" || k == "3dspec" || k == "terrain")
        return ModuleType::spectrogram3d;
    if (k == "stereofield" || k == "vectorscope" || k == "goniometer" || k == "stereo" || k == "stereoscope")
        return ModuleType::stereoField;
    if (k == "stereomap" || k == "panmap" || k == "pan")
        return ModuleType::stereoMap;
    if (k == "loudness" || k == "lufs" || k == "loudnessmeter" || k == "dbmeter")
        return ModuleType::loudness;
    if (k == "vumeter" || k == "vu" || k == "vumeters" || k == "levelmeter" || k == "meter")
        return ModuleType::vuMeter;
    if (k == "phase" || k == "correlation" || k == "phasecorrelation")
        return ModuleType::phase;
    if (k == "dynamics" || k == "crest" || k == "compressor")
        return ModuleType::dynamics;
    if (k == "tempokey" || k == "bpm" || k == "tempo" || k == "key" || k == "bpmkey")
        return ModuleType::tempoKey;
    if (k == "harmonicroll" || k == "transcriber" || k == "piano" || k == "pianoroll" || k == "notes" || k == "harmonic")
        return ModuleType::harmonicRoll;
    if (k == "liquidchrome" || k == "chrome" || k == "liquid" || k == "metalblob" || k == "blob")
        return ModuleType::liquidChrome;
    if (k == "stereospeakers" || k == "speakers" || k == "speaker" || k == "boombox" || k == "woofer")
        return ModuleType::stereoSpeakers;
    if (k == "trackcard" || k == "card" || k == "titlecard" || k == "nowplaying" || k == "songcard" || k == "trackinfo")
        return ModuleType::trackCard;
    if (k == "milkdrop" || k == "shader")
        return ModuleType::milkdrop;
    if (k == "virtupet" || k == "pet" || k == "tamagotchi")
        return ModuleType::virtuPet;
    if (k == "recorder" || k == "record")
        return ModuleType::recorder;
    if (k == "systemmonitor" || k == "sysmon" || k == "cpu")
        return ModuleType::systemMonitor;
    if (k == "utility" || k == "tools")
        return ModuleType::utility;

    outOk = false;
    return ModuleType::spectrum;
}

juce::String stripUtf8Bom (const juce::String& text)
{
    if (text.isNotEmpty() && text[0] == (juce::juce_wchar) 0xFEFF)
        return text.substring (1);
    return text;
}

juce::String readStdinUtf8()
{
    juce::MemoryBlock mb;
    char buf[4096];
    for (;;)
    {
        const size_t n = std::fread (buf, 1, sizeof (buf), stdin);
        if (n > 0)
            mb.append (buf, n);
        if (n < sizeof (buf))
            break;
    }
    return stripUtf8Bom (juce::String::fromUTF8 (static_cast<const char*> (mb.getData()), (int) mb.getSize()));
}

void parseArtistTitleFromFilename (const juce::File& mediaFile,
                                   juce::String& outArtist,
                                   juce::String& outTitle)
{
    auto stem = mediaFile.getFileNameWithoutExtension().trim();
    if (stem.isEmpty())
    {
        outArtist = "Y2K METER";
        outTitle  = "UNTITLED";
        return;
    }

    // Strip common music-video noise tags from YouTube/Bilibili filenames
    static const char* kNoiseTags[] = {
        "(Official Music Video)", "[Official Music Video]",
        "(Official Video)",       "[Official Video]",
        "(Official Audio)",       "[Official Audio]",
        "(Official MV)",          "[Official MV]",
        "(Official Visualizer)",  "[Official Visualizer]",
        "(Official Lyric Video)", "[Official Lyric Video]",
        "(Music Video)",          "[Music Video]",
        "(Lyric Video)",          "[Lyric Video]",
        "(Visualizer)",           "[Visualizer]",
        "(MV)",                   "[MV]",
        "(4K)",                   "[4K]",
        "(4K Remaster)",          "[4K Remaster]",
        "(HD)",                   "[HD]",
        "(Audio)",                "[Audio]"
    };
    for (const char* tag : kNoiseTags)
        stem = stem.replace (tag, "", true);

    stem = stem.replace ("_", " ").trim();
    while (stem.contains ("  "))
        stem = stem.replace ("  ", " ");

    // Split "Artist - Title" (or em/en-dash variants)
    int sepIdx = stem.indexOf (" - ");
    int sepLen = 3;
    if (sepIdx < 0) { sepIdx = stem.indexOf (juce::String::fromUTF8 (" \xE2\x80\x94 ")); sepLen = 3; } // —
    if (sepIdx < 0) { sepIdx = stem.indexOf (juce::String::fromUTF8 (" \xE2\x80\x93 ")); sepLen = 3; } // –

    if (sepIdx > 0 && sepIdx + sepLen < stem.length())
    {
        outArtist = stem.substring (0, sepIdx).trim().substring (0, 48);
        outTitle  = stem.substring (sepIdx + sepLen).trim().substring (0, 64);
    }
    else
    {
        outArtist = "Y2K METER";
        outTitle  = stem.substring (0, 64);
    }
}

// ============================================================================
// 3. Active Module List & Offline Introspection Factory
// ============================================================================
const std::vector<ModuleType>& getActiveModuleTypes()
{
    static const std::vector<ModuleType> kTypes = {
        ModuleType::spectrum,
        ModuleType::oscilloscope,
        ModuleType::waveform,
        ModuleType::wovenScope,
        ModuleType::visualStage,
        ModuleType::spectrogram,
        ModuleType::spectrogram3d,
        ModuleType::stereoField,
        ModuleType::stereoMap,
        ModuleType::loudness,
        ModuleType::vuMeter,
        ModuleType::phase,
        ModuleType::dynamics,
        ModuleType::tempoKey,
        ModuleType::harmonicRoll,
        ModuleType::liquidChrome,
        ModuleType::stereoSpeakers,
        ModuleType::trackCard,
        ModuleType::milkdrop,
        ModuleType::virtuPet,
        ModuleType::recorder,
        ModuleType::systemMonitor,
        ModuleType::utility
    };
    return kTypes;
}

std::unique_ptr<ModulePanel> createIntrospectionModule (Y2KmeterAudioProcessor& proc, ModuleType type)
{
    auto& hub = proc.getAnalyserHub();
    std::unique_ptr<ModulePanel> p;
    switch (type)
    {
        case ModuleType::loudness:       p = std::make_unique<LoudnessModule> (hub); break;
        case ModuleType::oscilloscope:   p = std::make_unique<OscilloscopeModule> (hub); break;
        case ModuleType::spectrum:       p = std::make_unique<SpectrumModule> (hub); break;
        case ModuleType::phase:          p = std::make_unique<PhaseModule> (hub); break;
        case ModuleType::dynamics:       p = std::make_unique<DynamicsModule> (hub); break;
        case ModuleType::waveform:       p = std::make_unique<WaveformModule> (hub); break;
        case ModuleType::wovenScope:     p = std::make_unique<WovenScopeModule> (hub); break;
        case ModuleType::harmonicRoll:   p = std::make_unique<HarmonicRollModule> (hub); break;
        case ModuleType::visualStage:
        {
            p = std::make_unique<VisualStageModule> (hub);
            // Reset desktop random-curated spawn so headless CLI schema/preview/render are 100% deterministic
            p->setFullParamValue ("polar_mode",      0.0); // Orbital Ring
            p->setFullParamValue ("polar_wireShape", 0.0); // Icosahedron
            p->setFullParamValue ("polar_mirror",    0.0); // Mirrored
            p->setFullParamValue ("polar_folds",     1.0); // Mid folds
            p->setFullParamValue ("polar_bars",      2.0); // 64 spokes
            p->setFullParamValue ("polar_color",     1.0); // Dual Accent
            break;
        }
        case ModuleType::liquidChrome:   p = std::make_unique<LiquidChromeModule> (hub); break;
        case ModuleType::stereoSpeakers: p = std::make_unique<StereoSpeakersModule> (hub); break;
        case ModuleType::vuMeter:        p = std::make_unique<VuMeterModule> (hub); break;
        case ModuleType::spectrogram:    p = std::make_unique<SpectrogramModule> (hub); break;
        case ModuleType::spectrogram3d:  p = std::make_unique<Spectrogram3DModule> (hub); break;
        case ModuleType::stereoField:    p = std::make_unique<StereoFieldModule> (hub); break;
        case ModuleType::stereoMap:      p = std::make_unique<StereoMapModule> (hub); break;
        case ModuleType::tempoKey:       p = std::make_unique<TempoKeyModule> (hub); break;
        case ModuleType::recorder:       p = std::make_unique<RecorderModule> (hub); break;
        case ModuleType::systemMonitor:  p = std::make_unique<SystemMonitorModule>(); break;
        case ModuleType::utility:        p = std::make_unique<UtilityModule>(); break;
        case ModuleType::trackCard:      p = std::make_unique<TrackCardModule> (hub, false); break;
        case ModuleType::virtuPet:       p = std::make_unique<VirtuPetModule>(); break;
        default: break;
    }
    if (p != nullptr)
    {
        p->setSoftwarePaintTarget (true);
        p->setPopOutEnabled (false);
        if (auto* gm = dynamic_cast<GlDirectModuleBase*> (p.get()))
            gm->setGlHostAvailable (false);
    }
    return p;
}

// ============================================================================
// 4. Curated Visual Looks (--look) & Layout Presets (--preset)
//    Engineered so even weaker / older / text-only LLMs produce cohesive,
//    underground Y2K aesthetics in a single flag with zero custom JSON.
// ============================================================================
struct CliLookDef
{
    const char* slug;
    const char* title;
    const char* skinSlug;
    int         skinVariant;
    const char* themeSlug;      // Empty = skin's signature matching palette
    const char* colorMap;       // Cohesive meter colorMap applied across all modules
    float       recommendedDim; // Default background_dim when compositing over MV video
    const char* moods;          // Comma-separated genres / moods for LLM routing
    const char* description;
};

const std::vector<CliLookDef>& getCliLooks()
{
    static const std::vector<CliLookDef> kLooks = {
        {
            "cyber_pink", "Cyber Pink (Neon HUD)",
            "neon", 0, "black_pink", "Dual Accent", 0.20f,
            "kpop, dance, hyperpop, cyberpunk, electro, pop, neon",
            "High-contrast neon pink & electric cyan HUD on pitch black — flagship look for K-Pop, hyperpop & cyber MVs."
        },
        {
            "acid_chrome", "Acid Chrome (Millennium Metal)",
            "chrome", 1, "cyber_lilac", "Dual Accent", 0.22f,
            "trap, rage, y2k, hiphop, metallic, futuristic, lilac",
            "Brushed Y2K mercury liquid metal with cyber lilac accents — ideal for trap, rage, hip-hop & Y2K streetwear."
        },
        {
            "midnight_vcd", "Midnight VCD (Late-Night Retro)",
            "midnight_vcd", 0, "", "Dual Accent", 0.20f,
            "rnb, citypop, night, synthwave, cantopop, moody",
            "Late-night 2000s VCD player deck with signature nocturnal neon tones — ideal for R&B, city pop & synthwave."
        },
        {
            "redline_rave", "Redline Rave (Crimson Thermal)",
            "redline", 0, "crimson_noir", "Inferno", 0.22f,
            "phonk, drill, techno, metal, rock, rave, hard, red",
            "Aggressive crimson tactical HUD with Inferno thermal meters — built for phonk, drill, techno & metal."
        },
        {
            "crt_hacker", "CRT Hacker (Phosphor Terminal)",
            "crt", 0, "jungle", "Phosphor", 0.25f,
            "breakcore, glitch, idm, hacker, matrix, experimental, green",
            "Scanline CRT phosphor terminal glow — built for breakcore, glitch, IDM & underground hacker visuals."
        },
        {
            "ice_y2k", "Ice Y2K (Silver Aqua Frost)",
            "chrome", 0, "aqua_pearl", "Ice", 0.22f,
            "ambient, dreampop, chill, ballad, ice, winter, ethereal",
            "Frosty ice-silver millennium chrome with aqua meters — serene, clean look for ambient, dream pop & ballads."
        },
        {
            "dolphin_dream", "Dolphin Dream (Frutiger Aero)",
            "dolphin_deck", 0, "", "Plasma", 0.22f,
            "vaporwave, futurefunk, aero, dreamy, ocean, anime",
            "Glossy Frutiger Aero translucent deck with Plasma gradients — built for vaporwave, future funk & dreamy pop."
        },
        {
            "basement_rave", "Basement Rave (Underground Club)",
            "basement_rave", 0, "", "Heat", 0.22f,
            "club, dnb, ukg, bass, house, warehouse, underground",
            "Gritty underground club-flyer chrome with Heat meters — built for DnB, UKG, dubstep & warehouse bass."
        },
        {
            "purikura_pop", "Purikura Pop (Tokyo Sticker Booth)",
            "purikura", 0, "", "Dual Accent", 0.24f,
            "jpop, kawaii, cute, idol, sweet, colorful",
            "Playful 2000s Tokyo photo-booth pastel-pop frame — built for J-Pop, kawaii future bass & cute electro."
        },
        {
            "minidv_indie", "Mini-DV Indie (Camcorder Viewfinder)",
            "mini_dv", 0, "", "Theme", 0.18f,
            "indie, lofi, acoustic, vlog, skate, film, dv",
            "Raw Mini-DV camcorder viewfinder HUD with light dimming — built for indie, lo-fi, acoustic & live footage."
        },
        {
            "pixel_classic_pink", "Pixel Classic Pink (OG Y2Kmeter)",
            "pixel_classic", 0, "black_pink", "Dual Accent", 0.22f,
            "pixel, chiptune, 8bit, classic, retro, game",
            "Signature hard-edge pixel classic skin in iconic Black Pink — built for chiptune, 8-bit & classic Y2K vibes."
        },
        {
            "studio_noir", "Studio Noir (Clean Monochrome)",
            "modern", 0, "void_grey", "Ice", 0.22f,
            "minimal, studio, dark, monochrome, podcast, mastering",
            "Minimalist dark telemetry with crisp Ice highlights — built for mastering showcases, minimal techno & podcasts."
        }
    };
    return kLooks;
}

const CliLookDef* findCliLook (const juce::String& raw)
{
    const auto k = normalizeKey (raw);
    if (k.isEmpty())
        return nullptr;

    for (const auto& l : getCliLooks())
        if (normalizeKey (l.slug) == k || normalizeKey (l.title) == k)
            return &l;

    // Forgiving genre / mood / vibe aliases for older LLMs
    const char* mapped = nullptr;
    if (k == "cyber" || k == "cyberpunk" || k == "kpop" || k == "pink" || k == "neon" || k == "hyperpop" || k == "cool")
        mapped = "cyber_pink";
    else if (k == "y2k" || k == "chrome" || k == "metal" || k == "trap" || k == "hiphop" || k == "lilac" || k == "acid")
        mapped = "acid_chrome";
    else if (k == "vcd" || k == "rnb" || k == "citypop" || k == "night" || k == "midnight" || k == "synthwave")
        mapped = "midnight_vcd";
    else if (k == "red" || k == "rave" || k == "phonk" || k == "drill" || k == "techno" || k == "hard" || k == "rock" || k == "redline")
        mapped = "redline_rave";
    else if (k == "crt" || k == "hacker" || k == "matrix" || k == "glitch" || k == "green" || k == "breakcore" || k == "terminal")
        mapped = "crt_hacker";
    else if (k == "ice" || k == "chill" || k == "ambient" || k == "ballad" || k == "blue" || k == "aqua" || k == "winter")
        mapped = "ice_y2k";
    else if (k == "vaporwave" || k == "aero" || k == "dolphin" || k == "dream" || k == "dreamy" || k == "ocean")
        mapped = "dolphin_dream";
    else if (k == "club" || k == "bass" || k == "dnb" || k == "ukg" || k == "underground" || k == "basement")
        mapped = "basement_rave";
    else if (k == "cute" || k == "kawaii" || k == "jpop" || k == "sweet" || k == "anime" || k == "purikura")
        mapped = "purikura_pop";
    else if (k == "lofi" || k == "indie" || k == "dv" || k == "minidv" || k == "camcorder" || k == "film" || k == "vlog" || k == "retro")
        mapped = "minidv_indie";
    else if (k == "pixel" || k == "8bit" || k == "chiptune" || k == "classic")
        mapped = "pixel_classic_pink";
    else if (k == "minimal" || k == "studio" || k == "dark" || k == "noir" || k == "mono" || k == "clean")
        mapped = "studio_noir";

    if (mapped != nullptr)
        for (const auto& l : getCliLooks())
            if (std::strcmp (l.slug, mapped) == 0)
                return &l;
    return nullptr;
}

struct PresetTileItem
{
    const char* type;
    float x, y, w, h; // Normalized [0..1] on canvas
    bool themeExclusive = false;
    std::vector<std::pair<const char*, juce::var>> params;
};

struct CliPresetDef
{
    const char* slug;
    const char* title;
    const char* recommendedFormat;
    const char* recommendedLook;
    const char* recommendedSkin;
    const char* recommendedTheme;
    bool        designedForVideoOverlay;
    bool        defaultPureMeter;
    const char* description;
    std::vector<PresetTileItem> items;
};

const std::vector<CliPresetDef>& getCliPresets()
{
    static const std::vector<CliPresetDef> kPresets = {
        {
            "mv_cyber_cinema",
            "MV Cyber Cinema Frame (Flagship 10-Module HUD)",
            "16x9", "cyber_pink", "neon", "black_pink", true, false,
            "Flagship open-center 10-module cinema HUD leaving 66%x77% central window wide open for MV footage, with Liquid Chrome, 3D Cyber Grid, Polar Ring, 4D Hypercube, Speakers, Mirrored Spectrum & Cyber Loom framing the edges.",
            {
                { "track_card",      0.010f, 0.015f, 0.155f, 0.135f, false, { { "style", "Compact Bar" }, { "coverStyle", "Y2K CD-ROM" } } },
                { "liquid_chrome",   0.010f, 0.160f, 0.155f, 0.295f, false, { { "lcShape", "Original liquid" }, { "lcMaterial", "Iridescent film" } } },
                { "visual_stage",    0.010f, 0.465f, 0.155f, 0.295f, false, { { "polar_mode", "Orbital Ring" } } },
                { "stereo_speakers", 0.010f, 0.770f, 0.155f, 0.215f, false, { { "speakerModel", "Boombox" }, { "speakerMeters", true } } },
                { "vu_meter",        0.835f, 0.015f, 0.155f, 0.135f, false, { { "meterType", "Bar" }, { "barDialStyle", "LED ladder" }, { "barFinish", "Glow" } } },
                { "spectrogram3d",   0.835f, 0.160f, 0.155f, 0.295f, false, { { "renderStyle", "Cyber Grid" }, { "cameraPreset", "Auto Orbit" } } },
                { "visual_stage",    0.835f, 0.465f, 0.155f, 0.295f, false, { { "polar_mode", "Wireframe 3D" }, { "polar_wireShape", "4D Hypercube" } } },
                { "oscilloscope",    0.835f, 0.770f, 0.155f, 0.215f, false, { { "displayMode", "Waveform" }, { "waveSyncMode", "Pitch" } } },
                { "spectrum",        0.175f, 0.770f, 0.320f, 0.215f, false, { { "fillStyle", "Mirrored" } } },
                { "woven_scope",     0.505f, 0.770f, 0.320f, 0.215f, false, { { "stylePreset", "Cyber Loom" }, { "seamStyle", "Crisp" } } }
            }
        },
        {
            "mv_hud_overlay",
            "MV HUD Overlay (Light 5-Module Open Center)",
            "16x9", "acid_chrome", "chrome", "cyber_lilac", true, false,
            "Balanced 5-module open-center HUD over MV video: top Track Card & LED VU ladder, bottom Polar Radar + Mirrored Spectrum + Lissajous Scope.",
            {
                { "track_card",   0.015f, 0.020f, 0.320f, 0.135f, false, { { "style", "Compact Bar" }, { "coverStyle", "Y2K CD-ROM" } } },
                { "vu_meter",     0.815f, 0.020f, 0.170f, 0.135f, false, { { "meterType", "Bar" }, { "barDialStyle", "LED ladder" }, { "barFinish", "Glow" } } },
                { "visual_stage", 0.015f, 0.690f, 0.200f, 0.290f, false, { { "polar_mode", "Orbital Ring" } } },
                { "spectrum",     0.225f, 0.745f, 0.550f, 0.235f, false, { { "fillStyle", "Mirrored" } } },
                { "oscilloscope", 0.785f, 0.690f, 0.200f, 0.290f, false, { { "displayMode", "Lissajous" } } }
            }
        },
        {
            "mv_cinema_frame",
            "MV Edge Telemetry Frame (7-Module Symmetrical)",
            "16x9", "acid_chrome", "chrome", "cyber_lilac", true, false,
            "Symmetrical edge telemetry frame leaving the central 16:9 stage clear for MV footage.",
            {
                { "track_card",   0.015f, 0.020f, 0.310f, 0.140f, false, { { "style", "Studio Plate" }, { "coverStyle", "Spinning Vinyl" } } },
                { "loudness",     0.735f, 0.020f, 0.250f, 0.140f, false, {} },
                { "stereo_field", 0.015f, 0.280f, 0.155f, 0.360f, false, {} },
                { "vu_meter",     0.830f, 0.280f, 0.155f, 0.360f, false, { { "meterType", "Bar" }, { "barDialStyle", "LED ladder" }, { "barFinish", "Glow" } } },
                { "woven_scope",  0.015f, 0.740f, 0.355f, 0.240f, false, { { "stylePreset", "Cyber Loom" } } },
                { "spectrum",     0.380f, 0.740f, 0.425f, 0.240f, false, { { "fillStyle", "Mirrored" } } },
                { "visual_stage", 0.815f, 0.700f, 0.170f, 0.280f, false, { { "polar_mode", "Prism Kaleido" } } }
            }
        },
        {
            "mv_bottom_dock",
            "MV Bottom Dock (Minimal Lower-Third)",
            "16x9", "midnight_vcd", "midnight_vcd", "", true, false,
            "Clean lower-third visualizer dock + corner Track Card keeping ~78% of the MV video unobstructed.",
            {
                { "track_card",   0.020f, 0.025f, 0.290f, 0.130f, false, { { "style", "Compact Bar" }, { "coverStyle", "Y2K CD-ROM" } } },
                { "oscilloscope", 0.020f, 0.770f, 0.215f, 0.205f, false, { { "displayMode", "Lissajous" } } },
                { "spectrum",     0.245f, 0.770f, 0.510f, 0.205f, false, { { "fillStyle", "Mirrored" } } },
                { "waveform",     0.765f, 0.770f, 0.215f, 0.205f, false, { { "colorSource", "Pitch" }, { "symmetric", "Symmetric" } } }
            }
        },
        {
            "mv_floating_pure",
            "MV Floating Pure (Frameless Borderless Glow)",
            "16x9", "cyber_pink", "neon", "black_pink", true, true,
            "Zero-chrome borderless floating meters (pure_meter enabled) over clean cinematic MV footage.",
            {
                { "track_card",   0.020f, 0.025f, 0.280f, 0.125f, false, { { "style", "Compact Bar" }, { "coverStyle", "Y2K CD-ROM" } } },
                { "visual_stage", 0.020f, 0.720f, 0.175f, 0.255f, false, { { "polar_mode", "Orbital Ring" } } },
                { "spectrum",     0.205f, 0.765f, 0.430f, 0.210f, false, { { "fillStyle", "Mirrored" } } },
                { "woven_scope",  0.645f, 0.765f, 0.335f, 0.210f, false, { { "stylePreset", "Silk Ribbon" }, { "seamStyle", "Smooth" } } }
            }
        },
        {
            "mv_vertical_hud",
            "MV Vertical 9:16 HUD (Shorts/Reels/Douyin)",
            "9x16", "cyber_pink", "neon", "black_pink", true, false,
            "Vertical 9:16 frame with wide open center window (25%-73%) for video footage, framed by Track Card, Polar Radar, Cyber Loom & Mirrored Spectrum.",
            {
                { "track_card",   0.030f, 0.025f, 0.620f, 0.105f, false, { { "style", "Compact Bar" }, { "coverStyle", "Y2K CD-ROM" } } },
                { "visual_stage", 0.670f, 0.025f, 0.300f, 0.185f, false, { { "polar_mode", "Orbital Ring" } } },
                { "woven_scope",  0.030f, 0.140f, 0.620f, 0.095f, false, { { "stylePreset", "Cyber Loom" } } },
                { "spectrum",     0.030f, 0.740f, 0.940f, 0.120f, false, { { "fillStyle", "Mirrored" } } },
                { "oscilloscope", 0.030f, 0.870f, 0.460f, 0.105f, false, { { "displayMode", "Lissajous" } } },
                { "waveform",     0.510f, 0.870f, 0.460f, 0.105f, false, { { "colorSource", "Pitch" }, { "symmetric", "Symmetric" } } }
            }
        },
        {
            "mv_square_frame",
            "MV Square 1:1 Frame (Instagram/NetEase)",
            "1x1", "midnight_vcd", "midnight_vcd", "", true, false,
            "Square 1:1 video-overlay HUD leaving the central stage unobstructed for square MV loops.",
            {
                { "track_card",   0.025f, 0.025f, 0.640f, 0.130f, false, { { "style", "Compact Bar" }, { "coverStyle", "Spinning Vinyl" } } },
                { "vu_meter",     0.680f, 0.025f, 0.295f, 0.130f, false, { { "meterType", "Bar" }, { "barDialStyle", "LED ladder" }, { "barFinish", "Glow" } } },
                { "visual_stage", 0.025f, 0.765f, 0.220f, 0.210f, false, { { "polar_mode", "Orbital Ring" } } },
                { "spectrum",     0.260f, 0.765f, 0.480f, 0.210f, false, { { "fillStyle", "Mirrored" } } },
                { "oscilloscope", 0.755f, 0.765f, 0.220f, 0.210f, false, { { "displayMode", "Lissajous" } } }
            }
        },
        {
            "studio_showcase",
            "Y2K Studio Showcase (16:9 Full Canvas)",
            "16x9", "pixel_classic_pink", "pixel_classic", "black_pink", false, false,
            "Full-canvas 16:9 Y2K visual desk (no background video needed): Track Card, Liquid Chrome, Mirrored Spectrum, Polar Radar, Cyber Loom, Oscilloscope & 3D Cyber Grid.",
            {
                { "track_card",    0.015f, 0.020f, 0.305f, 0.220f, false, { { "style", "Studio Plate" }, { "coverStyle", "Y2K CD-ROM" } } },
                { "liquid_chrome", 0.015f, 0.255f, 0.305f, 0.235f, false, { { "lcShape", "Original liquid" }, { "lcMaterial", "Iridescent film" } } },
                { "spectrum",      0.330f, 0.020f, 0.440f, 0.470f, false, { { "fillStyle", "Mirrored" } } },
                { "visual_stage",  0.780f, 0.020f, 0.205f, 0.470f, false, { { "polar_mode", "Orbital Ring" } } },
                { "woven_scope",   0.015f, 0.505f, 0.450f, 0.475f, false, { { "stylePreset", "Cyber Loom" } } },
                { "oscilloscope",  0.475f, 0.505f, 0.245f, 0.475f, false, { { "displayMode", "Lissajous" } } },
                { "spectrogram3d", 0.730f, 0.505f, 0.255f, 0.475f, false, { { "renderStyle", "Cyber Grid" }, { "cameraPreset", "Auto Orbit" } } }
            }
        },
        {
            "rave_stage",
            "Rave Vortex Stage (16:9 Full Canvas)",
            "16x9", "redline_rave", "redline", "crimson_noir", false, false,
            "High-energy full-canvas rave centerpiece: giant Vortex Tunnel flanked by Star-Ring Liquid Chrome & Subwoofers, anchored by wide Mirrored Spectrum & Thermal Braid.",
            {
                { "track_card",      0.015f, 0.020f, 0.245f, 0.220f, false, { { "style", "Poster Hero" }, { "coverStyle", "Spinning Vinyl" } } },
                { "liquid_chrome",   0.015f, 0.255f, 0.245f, 0.445f, false, { { "lcShape", "Star ring" }, { "lcMaterial", "Iridescent alloy" } } },
                { "visual_stage",    0.270f, 0.020f, 0.460f, 0.680f, false, { { "polar_mode", "Vortex Tunnel" } } },
                { "vu_meter",        0.740f, 0.020f, 0.245f, 0.220f, false, { { "meterType", "Bar" }, { "barDialStyle", "LED ladder" }, { "barFinish", "Glow" } } },
                { "stereo_speakers", 0.740f, 0.255f, 0.245f, 0.445f, false, { { "speakerModel", "Car subwoofers" }, { "speakerMeters", true } } },
                { "spectrum",        0.015f, 0.715f, 0.615f, 0.265f, false, { { "fillStyle", "Mirrored" } } },
                { "woven_scope",     0.640f, 0.715f, 0.345f, 0.265f, false, { { "stylePreset", "Thermal Braid" } } }
            }
        },
        {
            "retro_console",
            "Retro Telemetry Console (16:9 Full Canvas)",
            "16x9", "crt_hacker", "crt", "jungle", false, false,
            "Dense multi-analyzer hardware wall: Cassette Track Card, LED Loudness, Spectrogram, 3D Joy Ridges, LED Spectrum, Pitch Scope, Stereo Field & Block VU.",
            {
                { "track_card",    0.015f, 0.020f, 0.280f, 0.200f, false, { { "style", "Cassette Tape" }, { "coverStyle", "CRT Monitor" } } },
                { "loudness",      0.015f, 0.235f, 0.280f, 0.255f, false, { { "style", "LED bars" } } },
                { "spectrogram",   0.305f, 0.020f, 0.380f, 0.470f, false, {} },
                { "spectrogram3d", 0.695f, 0.020f, 0.290f, 0.470f, false, { { "renderStyle", "Joy Ridges" }, { "cameraPreset", "Front Stage" } } },
                { "spectrum",      0.015f, 0.505f, 0.440f, 0.475f, false, { { "fillStyle", "LED" } } },
                { "oscilloscope",  0.465f, 0.505f, 0.210f, 0.475f, false, { { "displayMode", "Waveform" }, { "waveSyncMode", "Pitch" } } },
                { "stereo_field",  0.685f, 0.505f, 0.165f, 0.475f, false, {} },
                { "vu_meter",      0.860f, 0.505f, 0.125f, 0.475f, false, { { "meterType", "Bar" }, { "barDialStyle", "LED blocks" }, { "barFinish", "Notched" } } }
            }
        },
        {
            "cyber_vertical",
            "Cyber Beat MV (9:16 Full Canvas)",
            "9x16", "acid_chrome", "chrome", "cyber_lilac", false, false,
            "Full-bleed 9:16 vertical beat visualizer for YouTube Shorts / TikTok / Douyin.",
            {
                { "track_card",    0.030f, 0.025f, 0.940f, 0.130f, false, { { "style", "Poster Hero" }, { "coverStyle", "Spinning Vinyl" } } },
                { "visual_stage",  0.030f, 0.165f, 0.940f, 0.300f, false, { { "polar_mode", "Vortex Tunnel" } } },
                { "spectrum",      0.030f, 0.475f, 0.940f, 0.195f, false, { { "fillStyle", "Mirrored" } } },
                { "woven_scope",   0.030f, 0.680f, 0.940f, 0.145f, false, { { "stylePreset", "Cyber Loom" } } },
                { "oscilloscope",  0.030f, 0.835f, 0.460f, 0.140f, false, { { "displayMode", "Lissajous" } } },
                { "stereo_field",  0.510f, 0.835f, 0.460f, 0.140f, false, {} }
            }
        },
        {
            "square_album",
            "Square Album Visualizer (1:1)",
            "1x1", "ice_y2k", "chrome", "aqua_pearl", false, false,
            "1:1 square album cover visualizer for Instagram / NetEase Cloud / Beatstars.",
            {
                { "track_card",   0.030f, 0.030f, 0.940f, 0.200f, false, { { "style", "CD Jewel" }, { "coverStyle", "Y2K CD-ROM" } } },
                { "visual_stage", 0.030f, 0.245f, 0.460f, 0.380f, false, { { "polar_mode", "Orbital Ring" } } },
                { "oscilloscope", 0.510f, 0.245f, 0.460f, 0.380f, false, { { "displayMode", "Lissajous" } } },
                { "spectrum",     0.030f, 0.640f, 0.940f, 0.180f, false, { { "fillStyle", "Mirrored" } } },
                { "waveform",     0.030f, 0.835f, 0.940f, 0.135f, false, { { "colorSource", "Pitch" }, { "symmetric", "Symmetric" } } }
            }
        },
        {
            "minimal_bar",
            "Minimal Strip Visualizer (16:9)",
            "16x9", "studio_noir", "modern", "void_grey", false, false,
            "Clean studio minimalist 3-panel strip: Editorial Track Card + Glow Spectrum + Silk Ribbon.",
            {
                { "track_card",  0.040f, 0.080f, 0.920f, 0.180f, false, { { "style", "Editorial Minimal" } } },
                { "spectrum",    0.040f, 0.290f, 0.920f, 0.350f, false, { { "fillStyle", "Glow" } } },
                { "woven_scope", 0.040f, 0.670f, 0.920f, 0.250f, false, { { "stylePreset", "Silk Ribbon" } } }
            }
        }
    };
    return kPresets;
}

const CliPresetDef* findCliPreset (const juce::String& slug, bool hasBgMedia = false)
{
    const auto k = normalizeKey (slug);
    if (k.isEmpty())
        return nullptr;

    for (const auto& p : getCliPresets())
        if (normalizeKey (p.slug) == k || normalizeKey (p.title) == k)
            return &p;

    // Forgiving aliases for older / simpler LLMs
    const char* mapped = nullptr;
    if (k == "auto" || k == "default" || k == "cool" || k == "mv" || k == "cinema" || k == "cyber" || k == "mvcyber")
        mapped = hasBgMedia ? "mv_cyber_cinema" : "studio_showcase";
    else if (k == "hud" || k == "overlay" || k == "lighthud")
        mapped = "mv_hud_overlay";
    else if (k == "pure" || k == "floating" || k == "frameless" || k == "borderless")
        mapped = "mv_floating_pure";
    else if (k == "dock" || k == "bottom" || k == "lowerthird")
        mapped = "mv_bottom_dock";
    else if (k == "minimal" || k == "clean")
        mapped = hasBgMedia ? "mv_bottom_dock" : "minimal_bar";
    else if (k == "shorts" || k == "reels" || k == "tiktok" || k == "douyin" || k == "vertical")
        mapped = hasBgMedia ? "mv_vertical_hud" : "cyber_vertical";
    else if (k == "square" || k == "instagram" || k == "album")
        mapped = hasBgMedia ? "mv_square_frame" : "square_album";
    else if (k == "rave" || k == "club" || k == "stage" || k == "vortex")
        mapped = "rave_stage";
    else if (k == "retro" || k == "console" || k == "telemetry" || k == "wall")
        mapped = "retro_console";
    else if (k == "studio" || k == "showcase" || k == "desk")
        mapped = "studio_showcase";

    if (mapped != nullptr)
        for (const auto& p : getCliPresets())
            if (std::strcmp (p.slug, mapped) == 0)
                return &p;
    return nullptr;
}

// ============================================================================
// 5. Job Spec Data Structures & JSON/CLI Flag Parser
// ============================================================================
struct ResolvedModuleSpec
{
    ModuleType           type = ModuleType::spectrum;
    juce::String         typeStr;
    juce::Rectangle<int> bounds;
    juce::String         customTitle;
    bool                 themeExclusive = false;
    juce::var            paramsJson; // DynamicObject or void
};

struct ResolvedStickerSpec
{
    juce::File           file;
    juce::Rectangle<int> bounds;
    float                opacity = 1.0f;
    bool                 beads   = false;
};

struct ResolvedJob
{
    juce::File baseDir = juce::File::getCurrentWorkingDirectory();

    // Audio
    juce::File audioFile;
    bool       useDemoAudio  = false;
    double     demoDuration  = 5.0;
    double     startSec      = 0.0;
    double     endSec        = -1.0; // <0 = full track
    double     durationSec   = -1.0; // optional alternative to endSec
    float      gainDb        = 0.0f;
    int        fftSize       = 0;

    // Video
    y2k::video_export::VideoExportFormat     format       = y2k::video_export::VideoExportFormat::landscape16x9;
    y2k::video_export::VideoExportResolution resolution   = y2k::video_export::VideoExportResolution::p1080;
    int                                      fps          = 60;
    juce::Point<int>                         canvasSize   { 1920, 1080 };
    PinkXP::BackdropMode                     backdrop     = PinkXP::BackdropMode::normal;
    bool                                     backdropExplicit = false;
    bool                                     pureMeter    = false;
    bool                                     pureMeterExplicit = false;
    PinkXP::BackdropVisibility               backdropVis  {};
    bool                                     hasCustomBackdropVis = false;
    float                                    overlayOpacity = 1.0f;
    bool                                     overlayOpacityExplicit = false;
    uint32_t                                 videoBitrateBpsOverride = 0;

    // Optional background video / static image
    juce::File                        backgroundVideoFile;
    juce::File                        backgroundImageFile;
    y2k::video_export::BackgroundFit  backgroundFit  = y2k::video_export::BackgroundFit::autoFit;
    float                             backgroundDim  = -1.0f; // <0 = auto default (from look or 0.22)
    bool                              backgroundLoop = true;

    // Style & Curated Visual Look
    juce::String        lookSlug;
    juce::String        resolvedLookSlug;
    juce::String        defaultColorMap; // Applied to every module before explicit params overrides
    bool                useSkinMatchingPalette = false;
    PinkXP::SkinId      skinId          = PinkXP::SkinId::pixelClassic;
    bool                skinExplicit    = false;
    int                 skinVariant     = 0;
    bool                skinVariantExplicit = false;
    PinkXP::ThemeId     themeId         = PinkXP::ThemeId::blackPink;
    bool                themeExplicit   = false;
    bool                hasCustomSpec   = false;
    y2kpal::ThemeSpec   customThemeSpec {};
    juce::String        customThemeName { "AI Custom" };

    // Optional global TrackCard convenience metadata
    juce::String globalTitle;
    juce::String globalArtist;
    juce::String globalBpm;
    juce::String globalKey;
    juce::File   globalCoverFile;

    // Layout source
    juce::String presetSlug;
    juce::String shortCode;
    juce::File   presetPackageDir;
    std::vector<ResolvedModuleSpec>  modules;
    std::vector<ResolvedStickerSpec> stickers;
    bool         gridOverlay = false;

    // Output
    juce::File outputFile;
    double     previewAtSec    = -1.0;
    int        filmstripCount  = 0;
    int        previewMaxEdge  = 1280;
    bool       progressJsonl   = true;
};

juce::File resolvePath (const juce::File& baseDir, const juce::String& raw)
{
    const auto trimmed = raw.trim().unquoted();
    if (trimmed.isEmpty())
        return {};
    if (trimmed == "~")
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    if (trimmed.startsWith ("~/") || trimmed.startsWith ("~\\"))
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (trimmed.substring (2));
    if (juce::File::isAbsolutePath (trimmed))
        return juce::File (trimmed);
    return baseDir.getChildFile (trimmed);
}

std::vector<double> parseWeightsArray (const juce::var& v, int fallbackCount)
{
    std::vector<double> out;
    if (auto* arr = v.getArray())
    {
        for (const auto& el : *arr)
        {
            if (el.isString())
            {
                auto s = el.toString().trim();
                if (s.endsWithChar ('%')) s = s.dropLastCharacters (1);
                if (s.endsWithIgnoreCase ("fr")) s = s.dropLastCharacters (2);
                const double w = s.getDoubleValue();
                out.push_back (w > 0.0 ? w : 1.0);
            }
            else
            {
                const double w = (double) el;
                out.push_back (w > 0.0 ? w : 1.0);
            }
        }
    }
    if (out.empty())
        out.assign ((size_t) juce::jmax (1, fallbackCount), 1.0);
    return out;
}

std::vector<int> computeTrackEdges (int origin, int totalSpan, int gap, const std::vector<double>& weights)
{
    const int n = (int) weights.size();
    std::vector<int> starts ((size_t) n, origin);
    std::vector<int> sizes  ((size_t) n, 0);
    const int usable = juce::jmax (n * 16, totalSpan - gap * juce::jmax (0, n - 1));
    double sum = 0.0;
    for (double w : weights) sum += w;
    if (sum <= 0.0) sum = (double) n;

    int cursor = origin;
    int used   = 0;
    for (int i = 0; i < n; ++i)
    {
        starts[(size_t) i] = cursor;
        const int sz = (i + 1 == n)
                           ? juce::jmax (16, usable - used)
                           : juce::jmax (16, (int) std::lround ((double) usable * (weights[(size_t) i] / sum)));
        sizes[(size_t) i] = sz;
        used   += sz;
        cursor += sz + gap;
    }

    // Interleave [start0, end0, start1, end1, ...]
    std::vector<int> pairs;
    pairs.reserve ((size_t) n * 2u);
    for (int i = 0; i < n; ++i)
    {
        pairs.push_back (starts[(size_t) i]);
        pairs.push_back (starts[(size_t) i] + sizes[(size_t) i]);
    }
    return pairs;
}

bool parseCustomPaletteJson (const juce::DynamicObject& obj,
                             y2kpal::ThemeSpec& outSpec,
                             juce::String& outName,
                             juce::StringArray& errors,
                             juce::StringArray& warnings)
{
    outSpec = y2kpal::ThemeSpec {};
    if (obj.hasProperty ("share_code"))
    {
        const auto code = obj.getProperty ("share_code").toString().trim();
        if (! y2kpal::ThemeSpec::fromShareCode (code.toStdString(), outSpec))
        {
            errors.add ("Invalid custom_palette.share_code: " + code);
            return false;
        }
    }
    if (obj.hasProperty ("name"))
        outName = obj.getProperty ("name").toString().trim();
    if (obj.hasProperty ("hue"))
    {
        double h = std::fmod ((double) obj.getProperty ("hue"), 360.0);
        if (h < 0.0) h += 360.0;
        outSpec.hue = (float) h;
    }
    if (obj.hasProperty ("brightness"))
    {
        const auto b = normalizeKey (obj.getProperty ("brightness").toString());
        if (b == "light") outSpec.brightness = y2kpal::Brightness::Light;
        else if (b == "dark") outSpec.brightness = y2kpal::Brightness::Dark;
        else warnings.add ("Unknown custom_palette.brightness '" + obj.getProperty ("brightness").toString() + "', expected dark|light.");
    }
    if (obj.hasProperty ("vibe"))    outSpec.vibe   = juce::jlimit (0.0f, 2.0f, (float) (double) obj.getProperty ("vibe"));
    if (obj.hasProperty ("bg_tint")) outSpec.bgTint = juce::jlimit (0.0f, 2.0f, (float) (double) obj.getProperty ("bg_tint"));
    if (obj.hasProperty ("neon"))    outSpec.neon   = juce::jlimit (0.0f, 1.0f, (float) (double) obj.getProperty ("neon"));

    if (obj.hasProperty ("harmony"))
    {
        const auto h = normalizeKey (obj.getProperty ("harmony").toString());
        if (h == "mono")               outSpec.harmony = y2kpal::Harmony::Mono;
        else if (h == "analogous")     outSpec.harmony = y2kpal::Harmony::Analogous;
        else if (h == "complementary") outSpec.harmony = y2kpal::Harmony::Complementary;
        else if (h == "split")         outSpec.harmony = y2kpal::Harmony::Split;
        else if (h == "triad")         outSpec.harmony = y2kpal::Harmony::Triad;
        else warnings.add ("Unknown custom_palette.harmony: " + obj.getProperty ("harmony").toString());
    }

    if (obj.hasProperty ("pattern"))
    {
        const auto p = normalizeKey (obj.getProperty ("pattern").toString());
        static const std::pair<const char*, y2kpal::Pattern> kPats[] = {
            { "checker",     y2kpal::Pattern::Checker     },
            { "pixelstars",  y2kpal::Pattern::PixelStars  },
            { "scangrid",    y2kpal::Pattern::ScanGrid    },
            { "bigdots",     y2kpal::Pattern::BigDots     },
            { "bubbles",     y2kpal::Pattern::Bubbles     },
            { "diagstripes", y2kpal::Pattern::DiagStripes },
            { "hearts",      y2kpal::Pattern::Hearts      },
            { "zigzag",      y2kpal::Pattern::Zigzag      },
            { "crosshatch",  y2kpal::Pattern::CrossHatch  },
            { "pixelflower", y2kpal::Pattern::PixelFlower }
        };
        bool matched = false;
        for (const auto& kv : kPats)
            if (p == kv.first) { outSpec.pattern = kv.second; matched = true; break; }
        if (! matched)
            warnings.add ("Unknown custom_palette.pattern: " + obj.getProperty ("pattern").toString());
    }

    if (obj.hasProperty ("pattern_tint"))
    {
        const auto pt = normalizeKey (obj.getProperty ("pattern_tint").toString());
        if (pt == "subtle")       outSpec.patternTint = y2kpal::PatternTint::Subtle;
        else if (pt == "tinted")  outSpec.patternTint = y2kpal::PatternTint::Tinted;
        else if (pt == "neon")    outSpec.patternTint = y2kpal::PatternTint::Neon;
        else if (pt == "accent2") outSpec.patternTint = y2kpal::PatternTint::Accent2;
    }

    if (auto* ov = obj.getProperty ("overrides").getDynamicObject())
    {
        static const std::pair<const char*, y2kpal::Role> kRoles[] = {
            { "accent",     y2kpal::Role::Accent     },
            { "accent2",    y2kpal::Role::Accent2    },
            { "background", y2kpal::Role::Background },
            { "surface",    y2kpal::Role::Surface    },
            { "control",    y2kpal::Role::Control    },
            { "text",       y2kpal::Role::Text       },
            { "onaccent",   y2kpal::Role::OnAccent   },
            { "chart",      y2kpal::Role::Chart      }
        };
        for (const auto& kv : ov->getProperties())
        {
            const auto rk = normalizeKey (kv.name.toString());
            bool foundRole = false;
            for (const auto& r : kRoles)
            {
                if (rk == r.first)
                {
                    y2kpal::Rgb8 rgb {};
                    if (parseHexRgb (kv.value.toString(), rgb))
                    {
                        outSpec.overrides[(size_t) r.second].set = true;
                        outSpec.overrides[(size_t) r.second].rgb = rgb;
                    }
                    else
                    {
                        warnings.add ("Invalid hex colour for custom_palette.overrides." + kv.name.toString());
                    }
                    foundRole = true;
                    break;
                }
            }
            if (! foundRole)
                warnings.add ("Unknown custom_palette.overrides role: " + kv.name.toString());
        }
    }
    return true;
}

bool parseJobFromJson (const juce::var& rootVar,
                       const juce::File& specFile,
                       ResolvedJob& job,
                       juce::StringArray& errors,
                       juce::StringArray& warnings)
{
    auto* root = rootVar.getDynamicObject();
    if (root == nullptr)
    {
        errors.add ("Spec JSON root must be an object.");
        return false;
    }

    if (specFile != juce::File {})
        job.baseDir = specFile.getParentDirectory();

    // Helper: pick first present property among aliases
    auto firstProp = [] (const juce::DynamicObject& obj, std::initializer_list<const char*> keys) -> juce::var
    {
        for (const char* k : keys)
            if (obj.hasProperty (k) && ! obj.getProperty (k).isVoid())
                return obj.getProperty (k);
        return {};
    };

    // 1) Audio block (nested OR flat root aliases)
    if (auto* aud = root->getProperty ("audio").getDynamicObject())
    {
        if (auto p = firstProp (*aud, { "path", "file", "src", "input" }); p.isString())
            job.audioFile = resolvePath (job.baseDir, p.toString());
        if (aud->hasProperty ("demo"))
            job.useDemoAudio = (bool) aud->getProperty ("demo");
        if (aud->hasProperty ("demo_duration_sec"))
            job.demoDuration = juce::jlimit (0.5, 60.0, (double) aud->getProperty ("demo_duration_sec"));
        if (auto s = firstProp (*aud, { "start_sec", "start" }); ! s.isVoid())
            job.startSec = juce::jmax (0.0, (double) s);
        if (auto e = firstProp (*aud, { "end_sec", "end" }); ! e.isVoid())
            job.endSec = (double) e;
        if (auto d = firstProp (*aud, { "duration_sec", "duration" }); ! d.isVoid())
            job.durationSec = juce::jmax (0.1, (double) d);
        if (aud->hasProperty ("gain_db"))
            job.gainDb = juce::jlimit (-24.0f, 24.0f, (float) (double) aud->getProperty ("gain_db"));
        if (aud->hasProperty ("fft_size"))
            job.fftSize = (int) aud->getProperty ("fft_size");
    }
    else if (root->hasProperty ("audio") && root->getProperty ("audio").isString())
    {
        job.audioFile = resolvePath (job.baseDir, root->getProperty ("audio").toString());
    }
    if (job.audioFile == juce::File {})
        if (auto p = firstProp (*root, { "audio_path", "input", "music", "track" }); p.isString())
            job.audioFile = resolvePath (job.baseDir, p.toString());
    if (root->hasProperty ("demo"))
        job.useDemoAudio = (bool) root->getProperty ("demo");
    if (auto s = firstProp (*root, { "start_sec", "start" }); ! s.isVoid())
        job.startSec = juce::jmax (0.0, (double) s);
    if (auto e = firstProp (*root, { "end_sec", "end" }); ! e.isVoid())
        job.endSec = (double) e;
    if (auto d = firstProp (*root, { "duration_sec", "duration" }); ! d.isVoid())
        job.durationSec = juce::jmax (0.1, (double) d);

    // 2) Video block (nested OR flat root aliases)
    auto applyVideoFields = [&] (const juce::DynamicObject& vid, bool isRootFallback)
    {
        if (auto f = firstProp (vid, { "format", "aspect_ratio", "ratio" }); f.isString())
        {
            if (! parseVideoFormat (f.toString(), job.format))
                errors.add ("Invalid video.format: " + f.toString() + " (expected 16x9|9x16|1x1)");
        }
        if (auto r = firstProp (vid, { "resolution", "res" }); r.isString())
        {
            if (! parseResolution (r.toString(), job.resolution, &warnings))
                errors.add ("Invalid video.resolution: " + r.toString() + " (expected 1080p|2k|4k)");
        }
        if (auto fp = firstProp (vid, { "fps", "frame_rate" }); ! fp.isVoid())
            job.fps = sanitizeCliFps ((int) fp, &warnings);
        if (vid.hasProperty ("bitrate_mbps"))
            job.videoBitrateBpsOverride = (uint32_t) juce::jlimit (2, 120, (int) std::lround ((double) vid.getProperty ("bitrate_mbps"))) * 1000000u;
        if (vid.hasProperty ("quality"))
        {
            const auto q = normalizeKey (vid.getProperty ("quality").toString());
            if (q == "web" || q == "social" || q == "compact") job.videoBitrateBpsOverride = 10000000u;
            else if (q == "master" || q == "ultra")            job.videoBitrateBpsOverride = 40000000u;
        }
        if (vid.hasProperty ("backdrop"))
        {
            if (! parseBackdropMode (vid.getProperty ("backdrop").toString(), job.backdrop))
                errors.add ("Invalid video.backdrop: " + vid.getProperty ("backdrop").toString() + " (expected normal|transparent|green_screen)");
            else
                job.backdropExplicit = true;
        }
        if (vid.hasProperty ("pure_meter"))
        {
            job.pureMeter = (bool) vid.getProperty ("pure_meter");
            job.pureMeterExplicit = true;
        }
        if (vid.hasProperty ("grid_overlay"))
            job.gridOverlay = (bool) vid.getProperty ("grid_overlay");
        if (vid.hasProperty ("overlay_opacity"))
        {
            job.overlayOpacity = juce::jlimit (0.10f, 1.0f, (float) (double) vid.getProperty ("overlay_opacity"));
            job.overlayOpacityExplicit = true;
        }
        if (auto bv = firstProp (vid, { "background_video", "bg_video", "video_bg" }); bv.isString())
            job.backgroundVideoFile = resolvePath (job.baseDir, bv.toString());
        if (auto bi = firstProp (vid, { "background_image", "bg_image", "image_bg" }); bi.isString())
            job.backgroundImageFile = resolvePath (job.baseDir, bi.toString());
        if (auto bf = firstProp (vid, { "background_fit", "bg_fit", "fit" }); bf.isString())
        {
            if (! parseBackgroundFit (bf.toString(), job.backgroundFit))
                warnings.add ("Unknown video.background_fit: " + bf.toString());
        }
        if (auto bd = firstProp (vid, { "background_dim", "bg_dim", "dim" }); ! bd.isVoid())
            job.backgroundDim = juce::jlimit (0.0f, 0.95f, (float) (double) bd);
        if (vid.hasProperty ("background_loop"))
            job.backgroundLoop = (bool) vid.getProperty ("background_loop");

        if (! isRootFallback)
        {
            if (auto* vis = vid.getProperty ("backdrop_visibility").getDynamicObject())
            {
                job.hasCustomBackdropVis = true;
                if (vis->hasProperty ("app_title_bar"))    job.backdropVis.appTitleBar     = (bool) vis->getProperty ("app_title_bar");
                if (vis->hasProperty ("bottom_toolbar"))   job.backdropVis.bottomToolbar   = (bool) vis->getProperty ("bottom_toolbar");
                if (vis->hasProperty ("canvas_backdrop"))  job.backdropVis.canvasBackdrop  = (bool) vis->getProperty ("canvas_backdrop");
                if (vis->hasProperty ("module_chrome"))    job.backdropVis.moduleChrome    = (bool) vis->getProperty ("module_chrome");
                if (vis->hasProperty ("module_backplate")) job.backdropVis.moduleBackplate = (bool) vis->getProperty ("module_backplate");
                if (vis->hasProperty ("module_guides"))    job.backdropVis.moduleGuides    = (bool) vis->getProperty ("module_guides");
            }
        }
    };

    applyVideoFields (*root, /*isRootFallback=*/ true);
    if (auto* vid = root->getProperty ("video").getDynamicObject())
        applyVideoFields (*vid, /*isRootFallback=*/ false);

    // 3) Style block (nested OR flat root aliases)
    auto applyStyleFields = [&] (const juce::DynamicObject& st)
    {
        if (auto lk = firstProp (st, { "look", "aesthetic", "mood", "vibe" }); lk.isString())
            job.lookSlug = lk.toString().trim();
        if (st.hasProperty ("skin") && st.getProperty ("skin").isString())
        {
            if (! parseSkinSlug (st.getProperty ("skin").toString(), job.skinId))
                errors.add ("Invalid style.skin: " + st.getProperty ("skin").toString());
            else
                job.skinExplicit = true;
        }
        if (st.hasProperty ("skin_variant"))
        {
            const auto v = st.getProperty ("skin_variant");
            if (v.isString())
            {
                const auto k = normalizeKey (v.toString());
                job.skinVariant = (k == "luna" || k == "mercury" || k == "1") ? 1 : 0;
            }
            else
            {
                job.skinVariant = ((int) v == 1) ? 1 : 0;
            }
            job.skinVariantExplicit = true;
        }
        if (auto th = firstProp (st, { "theme", "palette" }); th.isString())
        {
            if (! parseThemeSlug (th.toString(), job.themeId))
                errors.add ("Invalid style.theme: " + th.toString());
            else
                job.themeExplicit = true;
        }
        if (auto* cp = st.getProperty ("custom_palette").getDynamicObject())
        {
            job.hasCustomSpec = parseCustomPaletteJson (*cp, job.customThemeSpec, job.customThemeName, errors, warnings);
        }
    };

    applyStyleFields (*root);
    if (auto* st = root->getProperty ("style").getDynamicObject())
        applyStyleFields (*st);

    // 4) Top-level metadata convenience fields (propagated to track_card modules)
    if (auto* meta = root->getProperty ("metadata").getDynamicObject())
    {
        if (meta->hasProperty ("title"))  job.globalTitle  = meta->getProperty ("title").toString();
        if (meta->hasProperty ("artist")) job.globalArtist = meta->getProperty ("artist").toString();
        if (meta->hasProperty ("bpm"))    job.globalBpm    = meta->getProperty ("bpm").toString();
        if (meta->hasProperty ("key"))    job.globalKey    = meta->getProperty ("key").toString();
        if (meta->hasProperty ("cover"))  job.globalCoverFile = resolvePath (job.baseDir, meta->getProperty ("cover").toString());
    }
    if (root->hasProperty ("title")  && job.globalTitle.isEmpty())  job.globalTitle  = root->getProperty ("title").toString();
    if (root->hasProperty ("artist") && job.globalArtist.isEmpty()) job.globalArtist = root->getProperty ("artist").toString();

    // 5) Output path if included in spec
    if (root->hasProperty ("output") && root->getProperty ("output").isString())
        job.outputFile = resolvePath (job.baseDir, root->getProperty ("output").toString());

    // 6) Layout sources (preset / short_code / preset_package / inline layout)
    if (root->hasProperty ("preset"))
        job.presetSlug = root->getProperty ("preset").toString().trim();
    if (root->hasProperty ("short_code"))
        job.shortCode = root->getProperty ("short_code").toString().trim();
    if (root->hasProperty ("preset_package"))
        job.presetPackageDir = resolvePath (job.baseDir, root->getProperty ("preset_package").toString());

    // Compute canonical canvas dimensions for layout solving (always 1080p aspect-matched logical space)
    const auto baseCanvas = y2k::video_export::getFormatResolution (job.format, y2k::video_export::VideoExportResolution::p1080);
    job.canvasSize = baseCanvas;

    if (auto* lay = root->getProperty ("layout").getDynamicObject())
    {
        if (lay->hasProperty ("preset"))
            job.presetSlug = lay->getProperty ("preset").toString().trim();
        if (lay->hasProperty ("short_code"))
            job.shortCode = lay->getProperty ("short_code").toString().trim();
        if (lay->hasProperty ("preset_package"))
            job.presetPackageDir = resolvePath (job.baseDir, lay->getProperty ("preset_package").toString());

        const auto kind = normalizeKey (lay->getProperty ("kind").toString());
        const bool isGrid = (kind == "grid") || (kind.isEmpty() && (lay->hasProperty ("rows") || lay->hasProperty ("cols")));

        if (auto* itemsArr = lay->getProperty ("items").getArray())
        {
            if (isGrid)
            {
                const int pad = juce::jlimit (0, 200, (int) getPropOr (*lay, "padding", 16));
                const int gap = juce::jlimit (0, 80,  (int) getPropOr (*lay, "gap", 10));
                const auto rowWeights = parseWeightsArray (lay->getProperty ("rows"), 3);
                const auto colWeights = parseWeightsArray (lay->getProperty ("cols"), 2);
                const int numRows = (int) rowWeights.size();
                const int numCols = (int) colWeights.size();

                const auto rowPairs = computeTrackEdges (pad, job.canvasSize.y - pad * 2, gap, rowWeights);
                const auto colPairs = computeTrackEdges (pad, job.canvasSize.x - pad * 2, gap, colWeights);

                for (int idx = 0; idx < itemsArr->size(); ++idx)
                {
                    auto* it = (*itemsArr)[idx].getDynamicObject();
                    if (it == nullptr) continue;

                    const auto typeStr = it->getProperty ("type").toString().trim();
                    bool typeOk = false;
                    const auto mtype = parseModuleTypeWithAliases (typeStr, typeOk);
                    if (! typeOk)
                    {
                        errors.add ("layout.items[" + juce::String (idx) + "]: unknown module type '" + typeStr + "'");
                        continue;
                    }

                    const int r0 = juce::jlimit (0, numRows - 1, (int) getPropOr (*it, "row", 0));
                    const int c0 = juce::jlimit (0, numCols - 1, (int) getPropOr (*it, "col", 0));
                    const int rs = juce::jlimit (1, numRows - r0, (int) getPropOr (*it, "row_span", 1));
                    const int cs = juce::jlimit (1, numCols - c0, (int) getPropOr (*it, "col_span", 1));

                    const int x0 = snap8 (colPairs[(size_t) c0 * 2u]);
                    const int x1 = snap8 (colPairs[(size_t) (c0 + cs - 1) * 2u + 1u]);
                    const int y0 = snap8 (rowPairs[(size_t) r0 * 2u]);
                    const int y1 = snap8 (rowPairs[(size_t) (r0 + rs - 1) * 2u + 1u]);

                    ResolvedModuleSpec ms;
                    ms.type           = mtype;
                    ms.typeStr        = moduleTypeToString (mtype);
                    ms.bounds         = { x0, y0, juce::jmax (56, x1 - x0), juce::jmax (56, y1 - y0) };
                    ms.customTitle    = it->getProperty ("title").toString();
                    ms.themeExclusive = (bool) getPropOr (*it, "theme_exclusive", false);
                    ms.paramsJson     = it->getProperty ("params");
                    job.modules.push_back (std::move (ms));
                }
            }
            else
            {
                // Absolute pixel or normalized [0..1] rects
                for (int idx = 0; idx < itemsArr->size(); ++idx)
                {
                    auto* it = (*itemsArr)[idx].getDynamicObject();
                    if (it == nullptr) continue;

                    const auto typeStr = it->getProperty ("type").toString().trim();
                    bool typeOk = false;
                    const auto mtype = parseModuleTypeWithAliases (typeStr, typeOk);
                    if (! typeOk)
                    {
                        errors.add ("layout.items[" + juce::String (idx) + "]: unknown module type '" + typeStr + "'");
                        continue;
                    }

                    double rx = 0, ry = 0, rw = 0, rh = 0;
                    if (auto* rectArr = it->getProperty ("rect").getArray(); rectArr != nullptr && rectArr->size() == 4)
                    {
                        rx = (double) (*rectArr)[0];
                        ry = (double) (*rectArr)[1];
                        rw = (double) (*rectArr)[2];
                        rh = (double) (*rectArr)[3];
                    }
                    else
                    {
                        rx = (double) getPropOr (*it, "x", 0.0);
                        ry = (double) getPropOr (*it, "y", 0.0);
                        rw = (double) getPropOr (*it, "w", 0.3);
                        rh = (double) getPropOr (*it, "h", 0.25);
                    }

                    const bool isNormalized = (rx >= 0.0 && rx <= 1.0 && ry >= 0.0 && ry <= 1.0
                                               && rw > 0.0 && rw <= 1.0 && rh > 0.0 && rh <= 1.0);
                    int px = isNormalized ? (int) std::lround (rx * job.canvasSize.x) : (int) std::lround (rx);
                    int py = isNormalized ? (int) std::lround (ry * job.canvasSize.y) : (int) std::lround (ry);
                    int pw = isNormalized ? (int) std::lround (rw * job.canvasSize.x) : (int) std::lround (rw);
                    int ph = isNormalized ? (int) std::lround (rh * job.canvasSize.y) : (int) std::lround (rh);

                    px = snap8 (juce::jlimit (0, juce::jmax (0, job.canvasSize.x - 56), px));
                    py = snap8 (juce::jlimit (0, juce::jmax (0, job.canvasSize.y - 56), py));
                    pw = snap8 (juce::jlimit (56, job.canvasSize.x - px, pw), 56);
                    ph = snap8 (juce::jlimit (56, job.canvasSize.y - py, ph), 56);

                    ResolvedModuleSpec ms;
                    ms.type           = mtype;
                    ms.typeStr        = moduleTypeToString (mtype);
                    ms.bounds         = { px, py, pw, ph };
                    ms.customTitle    = it->getProperty ("title").toString();
                    ms.themeExclusive = (bool) getPropOr (*it, "theme_exclusive", false);
                    ms.paramsJson     = it->getProperty ("params");
                    job.modules.push_back (std::move (ms));
                }
            }
        }
    }
    else if (auto* flatMods = root->getProperty ("modules").getArray())
    {
        // Forgiving flat root-level "modules": [ { "type": ..., "rect": [...] } ]
        for (int idx = 0; idx < flatMods->size(); ++idx)
        {
            auto* it = (*flatMods)[idx].getDynamicObject();
            if (it == nullptr) continue;

            const auto typeStr = it->getProperty ("type").toString().trim();
            bool typeOk = false;
            const auto mtype = parseModuleTypeWithAliases (typeStr, typeOk);
            if (! typeOk)
            {
                errors.add ("modules[" + juce::String (idx) + "]: unknown module type '" + typeStr + "'");
                continue;
            }

            double rx = 0, ry = 0, rw = 0.3, rh = 0.25;
            if (auto* rectArr = it->getProperty ("rect").getArray(); rectArr != nullptr && rectArr->size() == 4)
            {
                rx = (double) (*rectArr)[0]; ry = (double) (*rectArr)[1];
                rw = (double) (*rectArr)[2]; rh = (double) (*rectArr)[3];
            }
            else
            {
                rx = (double) getPropOr (*it, "x", 0.0);
                ry = (double) getPropOr (*it, "y", 0.0);
                rw = (double) getPropOr (*it, "w", 0.3);
                rh = (double) getPropOr (*it, "h", 0.25);
            }

            const bool isNormalized = (rx >= 0.0 && rx <= 1.0 && ry >= 0.0 && ry <= 1.0
                                       && rw > 0.0 && rw <= 1.0 && rh > 0.0 && rh <= 1.0);
            int px = isNormalized ? (int) std::lround (rx * job.canvasSize.x) : (int) std::lround (rx);
            int py = isNormalized ? (int) std::lround (ry * job.canvasSize.y) : (int) std::lround (ry);
            int pw = isNormalized ? (int) std::lround (rw * job.canvasSize.x) : (int) std::lround (rw);
            int ph = isNormalized ? (int) std::lround (rh * job.canvasSize.y) : (int) std::lround (rh);

            px = snap8 (juce::jlimit (0, juce::jmax (0, job.canvasSize.x - 56), px));
            py = snap8 (juce::jlimit (0, juce::jmax (0, job.canvasSize.y - 56), py));
            pw = snap8 (juce::jlimit (56, job.canvasSize.x - px, pw), 56);
            ph = snap8 (juce::jlimit (56, job.canvasSize.y - py, ph), 56);

            ResolvedModuleSpec ms;
            ms.type           = mtype;
            ms.typeStr        = moduleTypeToString (mtype);
            ms.bounds         = { px, py, pw, ph };
            ms.customTitle    = it->getProperty ("title").toString();
            ms.themeExclusive = (bool) getPropOr (*it, "theme_exclusive", false);
            ms.paramsJson     = it->getProperty ("params");
            job.modules.push_back (std::move (ms));
        }
    }

    // 7) Optional Perler / PNG stickers
    if (auto* stArr = root->getProperty ("stickers").getArray())
    {
        for (int idx = 0; idx < stArr->size(); ++idx)
        {
            auto* st = (*stArr)[idx].getDynamicObject();
            if (st == nullptr) continue;
            const auto f = resolvePath (job.baseDir, st->getProperty ("path").toString());
            double rx = 0, ry = 0, rw = 0.2, rh = 0.2;
            if (auto* rectArr = st->getProperty ("rect").getArray(); rectArr != nullptr && rectArr->size() == 4)
            {
                rx = (double) (*rectArr)[0]; ry = (double) (*rectArr)[1];
                rw = (double) (*rectArr)[2]; rh = (double) (*rectArr)[3];
            }
            const bool isNorm = (rx >= 0.0 && rx <= 1.0 && ry >= 0.0 && ry <= 1.0 && rw > 0.0 && rw <= 1.0 && rh > 0.0 && rh <= 1.0);
            ResolvedStickerSpec ss;
            ss.file    = f;
            ss.bounds  = { isNorm ? (int) std::lround (rx * job.canvasSize.x) : (int) std::lround (rx),
                           isNorm ? (int) std::lround (ry * job.canvasSize.y) : (int) std::lround (ry),
                           juce::jmax (16, isNorm ? (int) std::lround (rw * job.canvasSize.x) : (int) std::lround (rw)),
                           juce::jmax (16, isNorm ? (int) std::lround (rh * job.canvasSize.y) : (int) std::lround (rh)) };
            ss.opacity = juce::jlimit (0.05f, 1.0f, (float) (double) getPropOr (*st, "opacity", 1.0));
            ss.beads   = (bool) getPropOr (*st, "beads", false);
            job.stickers.push_back (std::move (ss));
        }
    }

    return errors.isEmpty();
}

// Parse CLI flags and optional --spec JSON into ResolvedJob
bool parseCliArgsIntoJob (const juce::StringArray& args,
                          ResolvedJob& job,
                          juce::StringArray& errors,
                          juce::StringArray& warnings)
{
    auto getFlagVal = [&] (int& i, const juce::String& arg, juce::String& outVal) -> bool
    {
        const int eq = arg.indexOfChar ('=');
        if (eq > 0)
        {
            outVal = arg.substring (eq + 1).unquoted();
            return true;
        }
        if (i + 1 < args.size())
        {
            outVal = args[++i].unquoted();
            return true;
        }
        errors.add ("Missing value for flag: " + arg);
        return false;
    };

    // First pass: find --spec so CLI flags can override spec values cleanly
    juce::String specArg;
    for (int i = 1; i < args.size(); ++i)
    {
        const auto& a = args[i];
        if (a == "--spec" || a.startsWith ("--spec="))
        {
            juce::String val;
            if (getFlagVal (i, a, val))
                specArg = val.trim();
        }
    }

    if (specArg.isNotEmpty())
    {
        juce::String jsonText;
        juce::File specFile;
        if (specArg == "-")
        {
            jsonText = readStdinUtf8();
        }
        else
        {
            specFile = resolvePath (juce::File::getCurrentWorkingDirectory(), specArg);
            if (! specFile.existsAsFile())
            {
                errors.add ("Spec file does not exist: " + specFile.getFullPathName());
                return false;
            }
            jsonText = stripUtf8Bom (specFile.loadFileAsString());
        }

        juce::var parsed;
        const auto res = juce::JSON::parse (jsonText, parsed);
        if (res.failed())
        {
            const auto label = (specArg == "-") ? juce::String ("stdin") : specFile.getFileName();
            errors.add ("Failed to parse spec JSON (" + label + "): " + res.getErrorMessage());
            return false;
        }
        parseJobFromJson (parsed, specFile, job, errors, warnings);
    }

    // Second pass: CLI flag overrides
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    for (int i = 1; i < args.size(); ++i)
    {
        const auto& a = args[i];
        auto flagName = a.upToFirstOccurrenceOf ("=", false, false);
        juce::String val;

        if (flagName == "--spec")             { getFlagVal (i, a, val); continue; }
        if (flagName == "--audio" || flagName == "--input")
                                              { if (getFlagVal (i, a, val)) job.audioFile = resolvePath (cwd, val); continue; }
        if (flagName == "--demo")             { job.useDemoAudio = true; continue; }
        if (flagName == "--bg-video")         { if (getFlagVal (i, a, val)) job.backgroundVideoFile = resolvePath (cwd, val); continue; }
        if (flagName == "--bg-image")         { if (getFlagVal (i, a, val)) job.backgroundImageFile = resolvePath (cwd, val); continue; }
        if (flagName == "--bg-dim")           { if (getFlagVal (i, a, val)) job.backgroundDim = juce::jlimit (0.0f, 0.95f, val.getFloatValue()); continue; }
        if (flagName == "--bg-fit")           { if (getFlagVal (i, a, val) && ! parseBackgroundFit (val, job.backgroundFit)) errors.add ("Invalid --bg-fit: " + val + " (expected auto|cover|contain|stretch)"); continue; }
        if (flagName == "--no-bg-loop")       { job.backgroundLoop = false; continue; }
        if (flagName == "--preset")           { if (getFlagVal (i, a, val)) job.presetSlug = val.trim(); continue; }
        if (flagName == "--look" || flagName == "--vibe" || flagName == "--aesthetic")
                                              { if (getFlagVal (i, a, val)) job.lookSlug = val.trim(); continue; }
        if (flagName == "--short-code")       { if (getFlagVal (i, a, val)) job.shortCode = val.trim(); continue; }
        if (flagName == "--preset-package")   { if (getFlagVal (i, a, val)) job.presetPackageDir = resolvePath (cwd, val); continue; }
        if (flagName == "--skin")             { if (getFlagVal (i, a, val)) { if (! parseSkinSlug (val, job.skinId)) errors.add ("Invalid --skin: " + val); else job.skinExplicit = true; } continue; }
        if (flagName == "--skin-variant")     { if (getFlagVal (i, a, val)) { job.skinVariant = (normalizeKey (val) == "luna" || normalizeKey (val) == "mercury" || val.getIntValue() == 1) ? 1 : 0; job.skinVariantExplicit = true; } continue; }
        if (flagName == "--theme" || flagName == "--palette")
                                              { if (getFlagVal (i, a, val)) { if (! parseThemeSlug (val, job.themeId)) errors.add ("Invalid --theme: " + val); else job.themeExplicit = true; } continue; }
        if (flagName == "--backdrop")         { if (getFlagVal (i, a, val)) { if (! parseBackdropMode (val, job.backdrop)) errors.add ("Invalid --backdrop: " + val); else job.backdropExplicit = true; } continue; }
        if (flagName == "--pure-meter")       { job.pureMeter = true; job.pureMeterExplicit = true; continue; }
        if (flagName == "--opacity")          { if (getFlagVal (i, a, val)) { job.overlayOpacity = juce::jlimit (0.10f, 1.0f, val.getFloatValue()); job.overlayOpacityExplicit = true; } continue; }
        if (flagName == "--format" || flagName == "--ratio")
                                              { if (getFlagVal (i, a, val) && ! parseVideoFormat (val, job.format)) errors.add ("Invalid --format: " + val); continue; }
        if (flagName == "--res" || flagName == "--resolution")
                                              { if (getFlagVal (i, a, val) && ! parseResolution (val, job.resolution, &warnings)) errors.add ("Invalid --res: " + val); continue; }
        if (flagName == "--fps")              { if (getFlagVal (i, a, val)) job.fps = sanitizeCliFps (val.getIntValue(), &warnings); continue; }
        if (flagName == "--bitrate")          { if (getFlagVal (i, a, val)) job.videoBitrateBpsOverride = (uint32_t) juce::jlimit (2, 120, juce::roundToInt (val.getDoubleValue())) * 1000000u; continue; }
        if (flagName == "--quality")
        {
            if (getFlagVal (i, a, val))
            {
                const auto q = normalizeKey (val);
                if (q == "web" || q == "social" || q == "compact") job.videoBitrateBpsOverride = 10000000u;
                else if (q == "master" || q == "ultra")            job.videoBitrateBpsOverride = 40000000u;
                else                                               job.videoBitrateBpsOverride = 0;
            }
            continue;
        }
        if (flagName == "--start")            { if (getFlagVal (i, a, val)) job.startSec = juce::jmax (0.0, val.getDoubleValue()); continue; }
        if (flagName == "--end")              { if (getFlagVal (i, a, val)) job.endSec = val.getDoubleValue(); continue; }
        if (flagName == "--duration")         { if (getFlagVal (i, a, val)) job.durationSec = juce::jmax (0.1, val.getDoubleValue()); continue; }
        if (flagName == "--gain")             { if (getFlagVal (i, a, val)) job.gainDb = juce::jlimit (-24.0f, 24.0f, val.getFloatValue()); continue; }
        if (flagName == "--title")            { if (getFlagVal (i, a, val)) job.globalTitle = val; continue; }
        if (flagName == "--artist")           { if (getFlagVal (i, a, val)) job.globalArtist = val; continue; }
        if (flagName == "--bpm")              { if (getFlagVal (i, a, val)) job.globalBpm = val; continue; }
        if (flagName == "--key")              { if (getFlagVal (i, a, val)) job.globalKey = val; continue; }
        if (flagName == "--cover")            { if (getFlagVal (i, a, val)) job.globalCoverFile = resolvePath (cwd, val); continue; }
        if (flagName == "--out" || flagName == "-o")
                                              { if (getFlagVal (i, a, val)) job.outputFile = resolvePath (cwd, val); continue; }
        if (flagName == "--at")               { if (getFlagVal (i, a, val)) job.previewAtSec = juce::jmax (0.0, val.getDoubleValue()); continue; }
        if (flagName == "--filmstrip")        { if (getFlagVal (i, a, val)) job.filmstripCount = juce::jlimit (2, 6, val.getIntValue()); continue; }
        if (flagName == "--max-edge")         { if (getFlagVal (i, a, val)) job.previewMaxEdge = juce::jlimit (240, 3840, val.getIntValue()); continue; }
        if (flagName == "--progress")         { if (getFlagVal (i, a, val)) job.progressJsonl = (normalizeKey (val) != "none" && normalizeKey (val) != "off"); continue; }
        if (flagName == "--json")             { continue; }

        warnings.add ("Ignoring unrecognized CLI flag: " + a);
    }

    // Apply --duration / duration_sec if explicit endSec was not provided
    if (job.endSec < 0.0 && job.durationSec > 0.0)
        job.endSec = job.startSec + job.durationSec;

    // Recompute logical canvas after CLI --format override
    job.canvasSize = y2k::video_export::getFormatResolution (job.format, y2k::video_export::VideoExportResolution::p1080);

    // Smart convenience: if --bg-video is given without --audio, pull audio directly from the background video!
    if (job.audioFile == juce::File {} && ! job.useDemoAudio && job.backgroundVideoFile != juce::File {})
        job.audioFile = job.backgroundVideoFile;

    // Smart defaults when compositing over a background video or image
    const bool hasBgMedia = (job.backgroundVideoFile != juce::File {} || job.backgroundImageFile != juce::File {});
    if (hasBgMedia)
    {
        if (! job.backdropExplicit)
            job.backdrop = PinkXP::BackdropMode::transparent;
        if (! job.hasCustomBackdropVis)
        {
            job.backdropVis.appTitleBar     = false;
            job.backdropVis.bottomToolbar   = false;
            job.backdropVis.canvasBackdrop  = false;
            job.backdropVis.moduleChrome    = ! job.pureMeter;
            job.backdropVis.moduleBackplate = false;
            job.backdropVis.moduleGuides    = true;
        }
    }
    else
    {
        if (job.backgroundDim < 0.0f)
            job.backgroundDim = 0.0f;
        if (! job.hasCustomBackdropVis && job.backdrop != PinkXP::BackdropMode::normal)
        {
            job.backdropVis.moduleChrome    = ! job.pureMeter;
            job.backdropVis.moduleBackplate = false;
            job.backdropVis.moduleGuides    = true;
        }
    }

    // Default layout preset when none specified (flagship MV Cyber Cinema for 16:9 video overlays!)
    if (job.modules.empty() && job.presetSlug.isEmpty() && job.shortCode.isEmpty() && job.presetPackageDir == juce::File {})
    {
        if (hasBgMedia)
        {
            if (job.format == y2k::video_export::VideoExportFormat::portrait9x16)
                job.presetSlug = "mv_vertical_hud";
            else if (job.format == y2k::video_export::VideoExportFormat::square1x1)
                job.presetSlug = "mv_square_frame";
            else
                job.presetSlug = "mv_cyber_cinema";
        }
        else if (job.format == y2k::video_export::VideoExportFormat::portrait9x16)
            job.presetSlug = "cyber_vertical";
        else if (job.format == y2k::video_export::VideoExportFormat::square1x1)
            job.presetSlug = "square_album";
        else
            job.presetSlug = "studio_showcase";
    }

    return errors.isEmpty();
}

// ============================================================================
// 6. Apply Style, Cohesive Look ColorMap, Reflect Module Params & ExportSpec
// ============================================================================
void applyDefaultColorMapToModule (ModulePanel& panel, const juce::String& colorMapName)
{
    if (colorMapName.isEmpty())
        return;

    std::vector<ParamDef> defs;
    panel.buildFullParamDefs (defs);

    const auto desired = normalizeKey (colorMapName);
    auto pickChoiceIndex = [] (const ParamDef& d, const juce::String& targetNorm) -> int
    {
        for (int ci = 0; ci < d.choices.size(); ++ci)
            if (normalizeKey (d.choices[ci]) == targetNorm)
                return ci;
        return -1;
    };

    for (const auto& d : defs)
    {
        if (d.kind != ParamDef::Kind::choice || d.choices.isEmpty())
            continue;
        const auto nid = normalizeKey (d.id);
        if (nid == "colormap" || nid == "colormode" || nid == "color"
            || nid == "polarcolor" || nid == "wavecolor" || nid == "scattercolor")
        {
            int idx = pickChoiceIndex (d, desired);
            if (idx < 0) idx = pickChoiceIndex (d, "dualaccent");
            if (idx < 0) idx = pickChoiceIndex (d, "theme");
            if (idx >= 0)
                panel.setFullParamValue (d.id, (double) idx);
        }
        else if (panel.getModuleType() == ModuleType::stereoSpeakers && nid == "speakercolors")
        {
            const juce::String spTarget = (desired == "theme") ? "theme" : "dualaccent";
            const int idx = pickChoiceIndex (d, spTarget);
            if (idx >= 0)
                panel.setFullParamValue (d.id, (double) idx);
        }
    }
}

void applyModuleParamsFromJson (ModulePanel& panel,
                                const juce::DynamicObject& paramsObj,
                                const juce::File& baseDir,
                                juce::StringArray& warnings)
{
    std::vector<ParamDef> defs;
    panel.buildFullParamDefs (defs);

    auto findByNormId = [&] (const juce::String& targetNorm) -> const ParamDef*
    {
        for (const auto& d : defs)
            if (normalizeKey (d.id) == targetNorm)
                return &d;
        return nullptr;
    };

    auto findParam = [&] (const juce::String& rawKey) -> const ParamDef*
    {
        const auto nk = normalizeKey (rawKey);
        for (const auto& d : defs)
            if (normalizeKey (d.id) == nk || normalizeKey (d.label) == nk)
                return &d;

        // Friendly TrackCard aliases
        if (panel.getModuleType() == ModuleType::trackCard)
        {
            if (nk == "title" || nk == "song" || nk == "name")             return findByNormId ("tracktitle");
            if (nk == "artist" || nk == "producer" || nk == "author")      return findByNormId ("producercredit");
            if (nk == "bpm")                                               return findByNormId ("custombpm");
            if (nk == "key")                                               return findByNormId ("customkey");
        }

        // Cross-module forgiving aliases for older / simpler LLMs
        if (nk == "color" || nk == "colormap" || nk == "colormode" || nk == "palette" || nk == "gradient")
        {
            for (const char* cid : { "colormap", "colormode", "color", "polarcolor", "wavecolor", "scattercolor" })
                if (const auto* found = findByNormId (cid))
                    return found;
        }
        if (nk == "mode" || nk == "visualmode")
        {
            if (panel.getModuleType() == ModuleType::visualStage)   return findByNormId ("polarmode");
            if (panel.getModuleType() == ModuleType::oscilloscope)  return findByNormId ("displaymode");
            if (panel.getModuleType() == ModuleType::spectrogram3d) return findByNormId ("renderstyle");
            if (panel.getModuleType() == ModuleType::vuMeter)       return findByNormId ("metertype");
        }
        if (nk == "style")
        {
            if (panel.getModuleType() == ModuleType::spectrum)      return findByNormId ("fillstyle");
            if (panel.getModuleType() == ModuleType::wovenScope)    return findByNormId ("stylepreset");
            if (panel.getModuleType() == ModuleType::spectrogram3d) return findByNormId ("renderstyle");
            if (panel.getModuleType() == ModuleType::vuMeter)       return findByNormId ("bardialstyle");
        }
        if (nk == "shape")
        {
            if (panel.getModuleType() == ModuleType::liquidChrome)  return findByNormId ("lcshape");
            if (panel.getModuleType() == ModuleType::visualStage)   return findByNormId ("polarwireshape");
            if (panel.getModuleType() == ModuleType::stereoField)   return findByNormId ("dotshape");
        }
        if (nk == "material" && panel.getModuleType() == ModuleType::liquidChrome)
            return findByNormId ("lcmaterial");
        if (nk == "model" && panel.getModuleType() == ModuleType::stereoSpeakers)
            return findByNormId ("speakermodel");
        if (nk == "camera" && panel.getModuleType() == ModuleType::spectrogram3d)
            return findByNormId ("camerapreset");

        return nullptr;
    };

    for (const auto& prop : paramsObj.getProperties())
    {
        const auto key = prop.name.toString();
        const auto nk  = normalizeKey (key);

        if (nk == "themeexclusive" || nk == "exclusive")
        {
            panel.setThemeExclusive ((bool) prop.value);
            continue;
        }

        if (panel.getModuleType() == ModuleType::trackCard && (nk == "cover" || nk == "coverpath" || nk == "coverimage"))
        {
            const auto coverFile = resolvePath (baseDir, prop.value.toString());
            if (auto* tc = dynamic_cast<TrackCardModule*> (&panel))
            {
                if (! coverFile.existsAsFile() || ! tc->loadCustomCoverFromFile (coverFile))
                    warnings.add ("track_card: failed to load cover image '" + prop.value.toString() + "'");
                else
                    tc->setShowCoverSlotEnabled (true);
            }
            continue;
        }

        const ParamDef* def = findParam (key);
        if (def == nullptr)
        {
            warnings.add ("Module '" + moduleTypeToString (panel.getModuleType()) + "': unknown param '" + key + "'");
            continue;
        }

        switch (def->kind)
        {
            case ParamDef::Kind::toggle:
            {
                bool b = false;
                if (prop.value.isString())
                {
                    const auto s = normalizeKey (prop.value.toString());
                    b = (s == "true" || s == "1" || s == "on" || s == "yes");
                }
                else
                {
                    b = (bool) prop.value;
                }
                panel.setFullParamValue (def->id, b ? 1.0 : 0.0);
                break;
            }

            case ParamDef::Kind::choice:
            {
                int chosenIdx = -1;
                if (prop.value.isString())
                {
                    const auto target = normalizeKey (prop.value.toString());
                    for (int ci = 0; ci < def->choices.size(); ++ci)
                    {
                        if (normalizeKey (def->choices[ci]) == target)
                        {
                            chosenIdx = ci;
                            break;
                        }
                    }
                    if (chosenIdx < 0 && prop.value.toString().containsOnly ("0123456789"))
                        chosenIdx = prop.value.toString().getIntValue();
                }
                else
                {
                    chosenIdx = (int) prop.value;
                }

                if (chosenIdx >= 0 && chosenIdx < def->choices.size())
                    panel.setFullParamValue (def->id, (double) chosenIdx);
                else
                    warnings.add ("Module '" + moduleTypeToString (panel.getModuleType()) + "' param '" + def->id
                                  + "': invalid choice '" + prop.value.toString() + "' (valid: "
                                  + def->choices.joinIntoString (", ") + ")");
                break;
            }

            case ParamDef::Kind::slider:
            {
                const double raw = (double) prop.value;
                const double clamped = juce::jlimit (def->minV, def->maxV, raw);
                if (std::abs (clamped - raw) > 1e-4)
                    warnings.add ("Module '" + moduleTypeToString (panel.getModuleType()) + "' param '" + def->id
                                  + "': value " + juce::String (raw) + " clamped to [" + juce::String (def->minV)
                                  + ", " + juce::String (def->maxV) + "]");
                panel.setFullParamValue (def->id, clamped);
                break;
            }

            case ParamDef::Kind::colour:
            {
                if (prop.value.isString())
                {
                    y2kpal::Rgb8 rgb {};
                    if (parseHexRgb (prop.value.toString(), rgb))
                    {
                        const uint32_t v24 = ((uint32_t) rgb.r << 16) | ((uint32_t) rgb.g << 8) | (uint32_t) rgb.b;
                        panel.setFullParamValue (def->id, (double) v24);
                    }
                    else
                    {
                        warnings.add ("Module '" + moduleTypeToString (panel.getModuleType()) + "' param '" + def->id + "': invalid hex colour");
                    }
                }
                else
                {
                    panel.setFullParamValue (def->id, (double) ((uint32_t) (int64_t) prop.value & 0xFFFFFFu));
                }
                break;
            }

            case ParamDef::Kind::text:
            {
                panel.setFullParamText (def->id, prop.value.toString());
                break;
            }
        }
    }
}

void applyJobStyleToPinkXP (const ResolvedJob& job, const y2k::preset::ThemeSnippet* pkgTheme = nullptr)
{
    PinkXP::setUiScale (1.0f);
    PinkXP::setPresetDecor ({});
    PinkXP::resetBackdropVisibility();

    if (pkgTheme != nullptr && pkgTheme->present && ! job.skinExplicit && ! job.themeExplicit
        && ! job.hasCustomSpec && job.lookSlug.isEmpty())
    {
        if (pkgTheme->includeSkin)
            PinkXP::applySkinVariant ((PinkXP::SkinId) pkgTheme->skinId, juce::jmax (0, pkgTheme->skinVariant));
        if (pkgTheme->isCustom && pkgTheme->shareCode.isNotEmpty())
        {
            y2kpal::ThemeSpec spec;
            if (y2kpal::ThemeSpec::fromShareCode (pkgTheme->shareCode.toStdString(), spec))
                PinkXP::applyThemeFromSpec (spec, pkgTheme->themeName);
        }
        else
        {
            PinkXP::applyTheme ((PinkXP::ThemeId) pkgTheme->themeId);
        }
        PinkXP::restoreThemeIconMode (pkgTheme->followThemeIcon);
    }
    else
    {
        PinkXP::applySkinVariant (job.skinId, job.skinVariant);
        if (job.hasCustomSpec)
            PinkXP::applyThemeFromSpec (job.customThemeSpec, job.customThemeName);
        else if (job.themeExplicit)
            PinkXP::applyTheme (job.themeId);
        else if (job.useSkinMatchingPalette || job.skinExplicit)
            PinkXP::applyMatchingSkinPalette();
        else
            PinkXP::applyTheme (job.themeId);
    }

    PinkXP::applyBackdropMode (job.backdrop);
    PinkXP::setBackdropVisibility (job.backdropVis);
    PinkXP::setTransparentOpacity (job.overlayOpacity);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
}

struct BuiltExportBundle
{
    y2k::video_export::OfflineExportSpec   exportSpec;
    juce::ValueTree                        layoutTree;
    y2k::video_export::BackgroundVideoInfo bgVideoInfo;
    juce::String                           shortCode;
    juce::StringArray                      errors;
    juce::StringArray                      warnings;
};

bool buildExportBundle (ResolvedJob& job,
                        bool probeMedia,
                        bool decodeAudioFull,
                        BuiltExportBundle& out)
{
    // 1) Resolve layout from preset_package / short_code / built-in preset / inline modules
    const bool hasBgMedia = (job.backgroundVideoFile != juce::File {} || job.backgroundImageFile != juce::File {});
    y2k::preset::PresetPackage loadedPkg;
    bool hasLoadedPkg = false;
    const CliPresetDef* matchedPreset = nullptr;

    if (job.presetPackageDir != juce::File {})
    {
        juce::String pkgErr;
        if (! y2k::preset::loadPackageFromDirectory (job.presetPackageDir, loadedPkg, pkgErr))
        {
            out.errors.add ("Failed to load preset_package: " + pkgErr);
            return false;
        }
        hasLoadedPkg = true;
    }
    else if (job.shortCode.isNotEmpty())
    {
        const auto dec = y2k::preset::decodeDeskShortCode (job.shortCode);
        if (! dec.isValid() || dec.kind != y2k::preset::DecodedShortCodeKind::offlineSetup)
        {
            out.errors.add ("Invalid or unsupported offline short_code (expected Y2K-SET://1-...): " + dec.errorMessage);
            return false;
        }
        loadedPkg    = dec.package;
        hasLoadedPkg = true;
    }
    else if (job.modules.empty() && job.presetSlug.isNotEmpty())
    {
        matchedPreset = findCliPreset (job.presetSlug, hasBgMedia);
        if (matchedPreset == nullptr)
        {
            out.errors.add ("Unknown layout preset '" + job.presetSlug + "'. Run 'y2kmeter presets' to list valid presets.");
            return false;
        }

        if (matchedPreset->defaultPureMeter && ! job.pureMeterExplicit)
        {
            job.pureMeter = true;
            if (! job.hasCustomBackdropVis)
                job.backdropVis.moduleChrome = false;
        }

        for (const auto& item : matchedPreset->items)
        {
            bool ok = false;
            const auto mt = stringToModuleType (item.type, &ok);
            if (! ok) continue;

            const int px = snap8 ((int) std::lround (item.x * job.canvasSize.x));
            const int py = snap8 ((int) std::lround (item.y * job.canvasSize.y));
            const int pw = snap8 ((int) std::lround (item.w * job.canvasSize.x), 56);
            const int ph = snap8 ((int) std::lround (item.h * job.canvasSize.y), 56);

            ResolvedModuleSpec ms;
            ms.type           = mt;
            ms.typeStr        = item.type;
            ms.bounds         = { px, py, juce::jmin (pw, job.canvasSize.x - px), juce::jmin (ph, job.canvasSize.y - py) };
            ms.themeExclusive = item.themeExclusive;
            if (! item.params.empty())
            {
                auto obj = std::make_unique<juce::DynamicObject>();
                for (const auto& kv : item.params)
                    obj->setProperty (kv.first, kv.second);
                ms.paramsJson = juce::var (obj.release());
            }
            job.modules.push_back (std::move (ms));
        }
    }

    // 1b) Resolve curated visual look (--look or preset's recommended_look)
    const CliLookDef* activeLook = nullptr;
    if (job.lookSlug.isNotEmpty())
    {
        activeLook = findCliLook (job.lookSlug);
        if (activeLook == nullptr)
        {
            out.errors.add ("Unknown look '" + job.lookSlug + "'. Run 'y2kmeter looks' to list valid curated looks.");
            return false;
        }
    }
    else if (matchedPreset != nullptr && matchedPreset->recommendedLook != nullptr && matchedPreset->recommendedLook[0] != '\0')
    {
        activeLook = findCliLook (matchedPreset->recommendedLook);
    }

    if (activeLook != nullptr)
    {
        job.resolvedLookSlug = activeLook->slug;
        if (! job.skinExplicit)
        {
            parseSkinSlug (activeLook->skinSlug, job.skinId);
            if (! job.skinVariantExplicit)
                job.skinVariant = activeLook->skinVariant;
        }
        if (! job.themeExplicit && ! job.hasCustomSpec)
        {
            if (activeLook->themeSlug != nullptr && activeLook->themeSlug[0] != '\0')
            {
                parseThemeSlug (activeLook->themeSlug, job.themeId);
                job.useSkinMatchingPalette = false;
            }
            else if (! job.skinExplicit)
            {
                job.useSkinMatchingPalette = true;
            }
        }
        if (activeLook->colorMap != nullptr && activeLook->colorMap[0] != '\0')
            job.defaultColorMap = activeLook->colorMap;
        if (hasBgMedia && job.backgroundDim < 0.0f)
            job.backgroundDim = activeLook->recommendedDim;
    }
    else if (matchedPreset != nullptr)
    {
        if (! job.skinExplicit)
            parseSkinSlug (matchedPreset->recommendedSkin, job.skinId);
        if (! job.themeExplicit && ! job.hasCustomSpec && matchedPreset->recommendedTheme != nullptr && matchedPreset->recommendedTheme[0] != '\0')
            parseThemeSlug (matchedPreset->recommendedTheme, job.themeId);
    }

    // Fallback background dim if still unset
    if (job.backgroundDim < 0.0f)
        job.backgroundDim = hasBgMedia ? 0.22f : 0.0f;

    // Resolve clean effective Title / Artist once (shared by TrackCard & short_code metadata)
    juce::String effectiveTitle  = job.globalTitle;
    juce::String effectiveArtist = job.globalArtist;
    if (effectiveTitle.isEmpty() && job.audioFile != juce::File {})
    {
        juce::String parsedArtist, parsedTitle;
        parseArtistTitleFromFilename (job.audioFile, parsedArtist, parsedTitle);
        effectiveTitle = parsedTitle;
        if (effectiveArtist.isEmpty())
            effectiveArtist = parsedArtist;
    }

    // Apply visual style before instantiating modules so theme-dependent defaults align
    applyJobStyleToPinkXP (job, hasLoadedPkg ? &loadedPkg.theme : nullptr);

    // 2) Build <PBEQ_Layout> ValueTree
    if (hasLoadedPkg && job.modules.empty())
    {
        auto scaled = y2k::preset::scaleLayoutTreeToCanvas (loadedPkg.layoutTree,
                                                            loadedPkg.refCanvasW, loadedPkg.refCanvasH,
                                                            job.canvasSize.x, job.canvasSize.y);
        if (loadedPkg.sourceDir != juce::File {})
            scaled = y2k::preset::resolvePackageStickersForApply (scaled, loadedPkg.sourceDir);
        out.layoutTree = scaled;
    }
    else
    {
        out.layoutTree = juce::ValueTree ("PBEQ_Layout");
        if (job.gridOverlay)
            out.layoutTree.setProperty ("gridVisible", true, nullptr);

        Y2KmeterAudioProcessor tmpProc;
        tmpProc.prepareToPlay (48000.0, 512);

        // Overlap check (advisory warning)
        for (size_t a = 0; a < job.modules.size(); ++a)
            for (size_t b = a + 1; b < job.modules.size(); ++b)
                if (job.modules[a].bounds.intersects (job.modules[b].bounds))
                    out.warnings.add ("Modules #" + juce::String ((int) a) + " (" + job.modules[a].typeStr
                                      + ") and #" + juce::String ((int) b) + " (" + job.modules[b].typeStr
                                      + ") overlap on canvas.");

        int nextId = 1;
        for (const auto& ms : job.modules)
        {
            juce::ValueTree node ("Module");
            node.setProperty ("type", ms.typeStr, nullptr);
            node.setProperty ("id",   juce::String (nextId++), nullptr);
            node.setProperty ("x",    ms.bounds.getX(), nullptr);
            node.setProperty ("y",    ms.bounds.getY(), nullptr);
            node.setProperty ("w",    ms.bounds.getWidth(), nullptr);
            node.setProperty ("h",    ms.bounds.getHeight(), nullptr);

            if (ms.type != ModuleType::milkdrop)
            {
                if (auto panel = createIntrospectionModule (tmpProc, ms.type))
                {
                    if (ms.themeExclusive)
                        panel->setThemeExclusive (true);

                    // Apply look-wide color cohesion first (explicit user params below can override any module)
                    if (job.defaultColorMap.isNotEmpty())
                        applyDefaultColorMapToModule (*panel, job.defaultColorMap);

                    // Prevent offline TrackCard from pulling whatever random song is playing on the user's desktop
                    bool trackCardLoadedCover = false;
                    if (auto* tc = dynamic_cast<TrackCardModule*> (panel.get()))
                    {
                        tc->setFollowSystemEnabled (false);
                        if (effectiveTitle.isNotEmpty())   tc->setTrackTitle (effectiveTitle);
                        if (effectiveArtist.isNotEmpty())  tc->setProducerCredit (effectiveArtist);
                        if (job.globalBpm.isNotEmpty())    tc->setCustomBpm (job.globalBpm);
                        if (job.globalKey.isNotEmpty())    tc->setCustomKey (job.globalKey);
                        if (job.globalBpm.isEmpty() && job.globalKey.isEmpty())
                            tc->setShowBpmKeyEnabled (false);
                        if (job.globalCoverFile.existsAsFile())
                        {
                            if (tc->loadCustomCoverFromFile (job.globalCoverFile))
                            {
                                tc->setShowCoverSlotEnabled (true);
                                trackCardLoadedCover = true;
                            }
                        }
                    }

                    bool explicitColorOverride = false;
                    bool explicitShowCoverSlot = false;
                    bool explicitCoverParam    = false;
                    if (auto* pobj = ms.paramsJson.getDynamicObject())
                    {
                        for (const auto& prop : pobj->getProperties())
                        {
                            const auto nk = normalizeKey (prop.name.toString());
                            if (nk == "colormap" || nk == "colormode" || nk == "color" || nk == "palette"
                                || nk == "gradient" || nk == "polarcolor" || nk == "wavecolor"
                                || nk == "scattercolor" || nk == "speakercolors")
                                explicitColorOverride = true;
                            if (nk == "showcoverslot")
                                explicitShowCoverSlot = true;
                            if (nk == "cover" || nk == "coverpath" || nk == "coverimage")
                                explicitCoverParam = true;
                        }
                        applyModuleParamsFromJson (*panel, *pobj, job.baseDir, out.warnings);
                    }

                    // Re-apply look colorMap AFTER stylePreset params (e.g. WovenScope Cyber Loom
                    // resets colorMap internally when stylePreset is applied) unless user explicitly overrode color.
                    if (job.defaultColorMap.isNotEmpty() && ! explicitColorOverride)
                        applyDefaultColorMapToModule (*panel, job.defaultColorMap);

                    // Hide empty "+ Drop cover" placeholder box in rendered videos when no cover file
                    // was supplied and coverStyle isn't a self-drawing graphic (Spinning Vinyl=1 / Y2K CD-ROM=2).
                    if (auto* tc = dynamic_cast<TrackCardModule*> (panel.get()))
                    {
                        if (! trackCardLoadedCover && ! explicitCoverParam && ! explicitShowCoverSlot)
                        {
                            const int cs = juce::roundToInt (tc->getFullParamValue ("coverStyle"));
                            if (cs != 1 && cs != 2)
                                tc->setShowCoverSlotEnabled (false);
                        }
                    }

                    auto state = panel->savePersistentState();
                    if (state.isValid())
                        node.addChild (state, -1, nullptr);
                }
            }
            else if (auto* pobj = ms.paramsJson.getDynamicObject())
            {
                juce::ValueTree st ("state");
                if (pobj->hasProperty ("presetFileName"))
                    st.setProperty ("presetFileName", pobj->getProperty ("presetFileName").toString(), nullptr);
                if (ms.themeExclusive)
                    st.setProperty ("themeExclusive", true, nullptr);
                node.addChild (st, -1, nullptr);
            }

            out.layoutTree.addChild (node, -1, nullptr);
        }

        // Stickers
        for (const auto& ss : job.stickers)
        {
            if (! ss.file.existsAsFile())
            {
                out.errors.add ("Sticker file does not exist: " + ss.file.getFullPathName());
                continue;
            }
            juce::ValueTree pnode ("Perler");
            pnode.setProperty ("path",          ss.file.getFullPathName(), nullptr);
            pnode.setProperty ("x",             ss.bounds.getX(), nullptr);
            pnode.setProperty ("y",             ss.bounds.getY(), nullptr);
            pnode.setProperty ("cellsW",        ss.bounds.getWidth(), nullptr);
            pnode.setProperty ("cellsH",        ss.bounds.getHeight(), nullptr);
            pnode.setProperty ("cellSize",      1, nullptr);
            pnode.setProperty ("perlerBeads",   ss.beads, nullptr);
            pnode.setProperty ("perlerOpacity", (double) ss.opacity, nullptr);
            out.layoutTree.addChild (pnode, -1, nullptr);
        }
    }

    // 3) Audio probe / load
    if (probeMedia)
    {
        if (job.useDemoAudio)
        {
            out.exportSpec.audio = y2k::video_export::generateBuiltInDemoTrack (job.demoDuration);
        }
        else if (job.audioFile == juce::File {})
        {
            out.errors.add ("No audio source specified. Provide audio.path / --audio <file> (or --bg-video <mp4>, or --demo).");
        }
        else if (! job.audioFile.existsAsFile())
        {
            out.errors.add ("Audio file does not exist: " + job.audioFile.getFullPathName());
        }
        else
        {
            juce::String audErr;
            if (decodeAudioFull)
            {
                out.exportSpec.audio = y2k::video_export::loadAudioFileForExport (job.audioFile, audErr);
                if (! out.exportSpec.audio.isValid())
                    out.errors.add ("Failed to decode audio: " + audErr);
            }
            else
            {
                if (! y2k::video_export::probeAudioFileMetadataForExport (job.audioFile, out.exportSpec.audio, audErr))
                    out.errors.add ("Failed to probe audio: " + audErr);
            }
        }

        // Background video / image probe
        if (job.backgroundVideoFile != juce::File {})
        {
            if (! job.backgroundVideoFile.existsAsFile())
            {
                out.errors.add ("Background video does not exist: " + job.backgroundVideoFile.getFullPathName());
            }
            else
            {
                y2k::video_export::BackgroundVideoReader probeReader;
                juce::String bgErr;
                if (! probeReader.open (job.backgroundVideoFile, bgErr))
                    out.errors.add ("Background video unreadable: " + bgErr);
                else
                    out.bgVideoInfo = probeReader.getInfo();
            }
        }
        if (job.backgroundImageFile != juce::File {} && ! job.backgroundImageFile.existsAsFile())
            out.errors.add ("Background image does not exist: " + job.backgroundImageFile.getFullPathName());
    }

    if (! out.errors.isEmpty())
        return false;

    // 4) Trim clamping & final OfflineExportSpec assembly
    double trimStart = job.startSec;
    double trimEnd   = (job.endSec > 0.0) ? job.endSec : out.exportSpec.audio.durationSeconds;
    if (out.exportSpec.audio.isValid())
        y2k::video_export::clampTrimRange (out.exportSpec.audio.durationSeconds, trimStart, trimEnd);

    if (auto xml = out.layoutTree.createXml())
        out.exportSpec.layoutXml = xml->toString();
    out.exportSpec.sourceCanvasSize    = job.canvasSize;
    out.exportSpec.sourceBackdrop      = job.backdrop;
    out.exportSpec.isPluginHost        = false;
    out.exportSpec.pureMeterMode       = job.pureMeter;
    out.exportSpec.inputGainDb         = job.gainDb;
    out.exportSpec.fftSize             = job.fftSize;
    out.exportSpec.format              = job.format;
    out.exportSpec.resolution          = job.resolution;
    out.exportSpec.fps                 = y2k::video_export::sanitizeExportFpsForResolution (job.fps, job.resolution);
    out.exportSpec.trimStartSec        = trimStart;
    out.exportSpec.trimEndSec          = trimEnd;
    out.exportSpec.backgroundVideoFile = job.backgroundVideoFile;
    out.exportSpec.backgroundImageFile = job.backgroundImageFile;
    out.exportSpec.backgroundFit       = job.backgroundFit;
    out.exportSpec.backgroundDim       = job.backgroundDim;
    out.exportSpec.backgroundLoop      = job.backgroundLoop;
    out.exportSpec.overlayOpacity      = job.overlayOpacity;
    out.exportSpec.videoBitrateBpsOverride = job.videoBitrateBpsOverride;
    out.exportSpec.outputFile          = job.outputFile;

    // 5) Generate portable Y2K-SET:// short code so the user can paste this AI layout straight into desktop Y2Kmeter!
    {
        y2k::preset::PresetPackage pkg;
        pkg.schemaVersion = y2k::preset::Limits::kSchemaVersion;
        pkg.kind          = y2k::preset::PresetKind::fullSetup;
        pkg.title         = effectiveTitle.isNotEmpty() ? effectiveTitle : "AI Visualizer Layout";
        pkg.appVersion    = JucePlugin_VersionString;
        pkg.refCanvasW    = job.canvasSize.x;
        pkg.refCanvasH    = job.canvasSize.y;
        pkg.chromeHidden  = job.pureMeter;
        std::vector<y2k::preset::BundledSticker> dummyStickers;
        pkg.layoutTree    = y2k::preset::sanitizeLayoutTreeForShare (out.layoutTree, false, dummyStickers);
        pkg.theme.present = true;
        pkg.theme.isCustom = PinkXP::isCustomThemeActive();
        pkg.theme.themeId  = (int) PinkXP::getCurrentThemeId();
        pkg.theme.themeName = PinkXP::isCustomThemeActive() ? PinkXP::getCustomThemeName() : PinkXP::getCurrentTheme().displayName;
        pkg.theme.shareCode = PinkXP::getCurrentThemeSpec().shareCode();
        pkg.theme.skinId    = (int) PinkXP::getCurrentSkin();
        pkg.theme.skinVariant = PinkXP::getSkinVariant (PinkXP::getCurrentSkin());
        pkg.theme.includeSkin = true;
        pkg.theme.transparentOpacity = PinkXP::getTransparentOpacity();
        pkg.theme.backdropHint = backdropToSlug (job.backdrop);
        pkg.theme.backdropVisMask = y2k::preset::packBackdropVisibilityMask (
            job.backdropVis.appTitleBar, job.backdropVis.bottomToolbar, job.backdropVis.canvasBackdrop,
            job.backdropVis.moduleChrome, job.backdropVis.moduleBackplate, job.backdropVis.moduleGuides);

        const auto enc = y2k::preset::encodeDeskShortCode (pkg);
        if (enc.ok)
            out.shortCode = enc.code;
    }

    return true;
}

// ============================================================================
// 7. Subcommand Handlers
// ============================================================================
int cmdHelp (const CliStreams& io)
{
    io.outLine (
        "Y2Kmeter CLI v" JucePlugin_VersionString " -- Headless Audio Visualizer & MV Engine (Zero FFmpeg)\n"
        "\n"
        "Usage:\n"
        "  y2kmeter schema   [--summary | --module <type>] Output machine-readable JSON capability schema\n"
        "  y2kmeter looks    [--json]                      List 12 curated visual looks (skin + theme + colormap)\n"
        "  y2kmeter presets  [--json]                      List 13 built-in layout & MV overlay presets\n"
        "  y2kmeter validate [--spec job.json|-] [flags]   Validate layout, params & media files\n"
        "  y2kmeter preview  [--spec job.json|-] [flags] --out preview.png [--at <sec>] [--filmstrip <2..6>]\n"
        "  y2kmeter render   [--spec job.json|-] [flags] --out output.mp4  [--progress jsonl|none]\n"
        "  y2kmeter --version                              Print version\n"
        "\n"
        "Easiest 1-Liner (works great with zero custom JSON):\n"
        "  y2kmeter render --bg-video \"mv.mp4\" --look cyber_pink --out \"out.mp4\"\n"
        "\n"
        "Quick Flags (work standalone or as overrides on top of --spec job.json / --spec - for stdin):\n"
        "  --audio <file>            Audio/video file (MP3/WAV/FLAC/M4A/OGG/MP4; auto-uses --bg-video if omitted)\n"
        "  --demo                    Use built-in 128 BPM demo beat track\n"
        "  --bg-video <mp4>          Composite transparent Y2K meters over a background video (auto transparent)\n"
        "  --bg-image <png/jpg>      Composite transparent Y2K meters over a static background image\n"
        "  --bg-dim <0..0.95>        Darken background media for meter contrast (default from look, ~0.20)\n"
        "  --bg-fit <auto|cover|contain|stretch>  Background framing (default auto: cover if close, contain if 4:3/vertical)\n"
        "  --look <slug>             Curated aesthetic bundle (cyber_pink, acid_chrome, midnight_vcd, redline_rave, ...)\n"
        "  --preset <slug>           Built-in preset (mv_cyber_cinema, mv_hud_overlay, mv_floating_pure, rave_stage, ...)\n"
        "  --short-code <code...>    Load a Y2K-SET://1-... desktop short code\n"
        "  --preset-package <dir>    Load a .y2kpreset Workshop folder\n"
        "  --skin <slug>             Override visual skin (pixel_classic, chrome, neon, glass, crt, redline, ...)\n"
        "  --theme <slug>            Override color theme (black_pink, cyber_lilac, starlight, crimson_noir, ...)\n"
        "  --backdrop <mode>         normal | transparent | green_screen\n"
        "  --opacity <0.1..1.0>      Overlay opacity in transparent mode\n"
        "  --pure-meter              Hide module titlebars & frames (pure floating meters)\n"
        "  --format <ratio>          16x9 | 9x16 | 1x1 (aliases: 16:9, 9:16, shorts, reels, douyin, square)\n"
        "  --res <res>               1080p | 2k | 4k\n"
        "  --fps <30|60|120>         Output frame rate (4K capped to 60)\n"
        "  --quality <web|high|master> / --bitrate <mbps>  Video bitrate preset (web=10M, high=default, master=40M)\n"
        "  --start <sec> --end <sec> / --duration <sec>    Trim window in seconds (omit for full track)\n"
        "  --title <str> --artist <str> --cover <imgfile>  Auto-fill Track Card (auto-parsed from filename if omitted)\n"
    );
    return 0;
}

int cmdSchema (const juce::StringArray& args, const CliStreams& io)
{
    juce::String filterModule;
    bool summaryOnly = false;
    for (int i = 1; i < args.size(); ++i)
    {
        if (args[i] == "--summary")
            summaryOnly = true;
        else if (args[i] == "--module" && i + 1 < args.size())
            filterModule = normalizeKey (args[++i]);
        else if (args[i].startsWith ("--module="))
            filterModule = normalizeKey (args[i].fromFirstOccurrenceOf ("=", false, false));
    }

    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty ("app", "Y2Kmeter");
    root->setProperty ("version", JucePlugin_VersionString);
    root->setProperty ("cli_schema_version", 1);

    // Formats / Resolutions / Backdrops
    root->setProperty ("formats",     juce::Array<juce::var> { "16x9", "9x16", "1x1" });
    root->setProperty ("resolutions", juce::Array<juce::var> { "1080p", "2k", "4k" });
    root->setProperty ("fps_options", juce::Array<juce::var> { 30, 60, 120 });
    root->setProperty ("backdrops",   juce::Array<juce::var> { "normal", "transparent", "green_screen" });
    root->setProperty ("background_fits", juce::Array<juce::var> { "auto", "cover", "contain", "stretch" });

    // Curated Looks (skin + theme + colormap bundles)
    juce::Array<juce::var> looksArr;
    for (const auto& l : getCliLooks())
    {
        auto o = std::make_unique<juce::DynamicObject>();
        o->setProperty ("slug", l.slug);
        o->setProperty ("title", l.title);
        o->setProperty ("skin", l.skinSlug);
        o->setProperty ("skin_variant", l.skinVariant);
        o->setProperty ("theme", (l.themeSlug != nullptr && l.themeSlug[0] != '\0') ? juce::String (l.themeSlug) : juce::String ("skin_default"));
        o->setProperty ("color_map", l.colorMap);
        o->setProperty ("recommended_dim", (double) l.recommendedDim);
        o->setProperty ("moods", l.moods);
        o->setProperty ("description", l.description);
        looksArr.add (juce::var (o.release()));
    }
    root->setProperty ("looks", looksArr);

    // Skins
    juce::Array<juce::var> skinsArr;
    for (const auto& s : getSkinEntries())
    {
        auto o = std::make_unique<juce::DynamicObject>();
        o->setProperty ("slug", s.slug);
        o->setProperty ("name", s.name);
        if (s.variant0 != nullptr && s.variant1 != nullptr)
            o->setProperty ("variants", juce::Array<juce::var> { s.variant0, s.variant1 });
        skinsArr.add (juce::var (o.release()));
    }
    root->setProperty ("skins", skinsArr);

    // Themes
    juce::Array<juce::var> themesArr;
    for (const auto& t : getThemeEntries())
    {
        auto o = std::make_unique<juce::DynamicObject>();
        o->setProperty ("slug", t.slug);
        o->setProperty ("name", t.name);
        themesArr.add (juce::var (o.release()));
    }
    root->setProperty ("themes", themesArr);

    // Presets summary
    juce::Array<juce::var> presetsArr;
    for (const auto& p : getCliPresets())
    {
        auto o = std::make_unique<juce::DynamicObject>();
        o->setProperty ("slug", p.slug);
        o->setProperty ("title", p.title);
        o->setProperty ("recommended_format", p.recommendedFormat);
        o->setProperty ("recommended_look", p.recommendedLook);
        o->setProperty ("recommended_skin", p.recommendedSkin);
        o->setProperty ("recommended_theme", (p.recommendedTheme != nullptr && p.recommendedTheme[0] != '\0') ? juce::String (p.recommendedTheme) : juce::String ("skin_default"));
        o->setProperty ("designed_for_video_overlay", p.designedForVideoOverlay);
        o->setProperty ("default_pure_meter", p.defaultPureMeter);
        o->setProperty ("description", p.description);
        presetsArr.add (juce::var (o.release()));
    }
    root->setProperty ("presets", presetsArr);

    // Modules (live reflection directly from C++ ParamDef tables!)
    Y2KmeterAudioProcessor tmpProc;
    tmpProc.prepareToPlay (48000.0, 512);
    PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

    juce::Array<juce::var> modsArr;
    for (const auto mt : getActiveModuleTypes())
    {
        const auto slug = moduleTypeToString (mt);
        if (filterModule.isNotEmpty() && normalizeKey (slug) != filterModule)
            continue;

        auto mo = std::make_unique<juce::DynamicObject>();
        mo->setProperty ("type", slug);
        mo->setProperty ("name", getModuleDisplayName (mt));
        mo->setProperty ("supports_theme_exclusive", true);

        if (summaryOnly)
        {
            modsArr.add (juce::var (mo.release()));
            continue;
        }

        if (auto panel = createIntrospectionModule (tmpProc, mt))
        {
            mo->setProperty ("default_size", juce::Array<juce::var> { panel->getDefaultWidth(), panel->getDefaultHeight() });
            mo->setProperty ("min_size",     juce::Array<juce::var> { panel->getMinWidth(),     panel->getMinHeight() });

            std::vector<ParamDef> defs;
            panel->buildFullParamDefs (defs);
            juce::Array<juce::var> paramsArr;
            for (const auto& d : defs)
            {
                if (d.id == ModulePanel::kParamToyInteract || d.id == ModulePanel::kParamToyEmojiBurst)
                    continue;
                auto po = std::make_unique<juce::DynamicObject>();
                po->setProperty ("id", d.id);
                po->setProperty ("label", d.label);
                if (d.group.isNotEmpty()) po->setProperty ("group", d.group);
                if (d.tip.isNotEmpty())   po->setProperty ("tip", d.tip);
                switch (d.kind)
                {
                    case ParamDef::Kind::choice:
                    {
                        po->setProperty ("kind", "choice");
                        juce::Array<juce::var> ch;
                        for (const auto& c : d.choices) ch.add (c);
                        po->setProperty ("choices", ch);
                        const int cur = juce::jlimit (0, juce::jmax (0, d.choices.size() - 1),
                                                      juce::roundToInt (panel->getFullParamValue (d.id)));
                        if (cur < d.choices.size())
                            po->setProperty ("default", d.choices[cur]);
                        break;
                    }
                    case ParamDef::Kind::toggle:
                        po->setProperty ("kind", "toggle");
                        po->setProperty ("default", panel->getFullParamValue (d.id) >= 0.5);
                        break;
                    case ParamDef::Kind::slider:
                        po->setProperty ("kind", "slider");
                        po->setProperty ("min", d.minV);
                        po->setProperty ("max", d.maxV);
                        if (d.step > 0.0) po->setProperty ("step", d.step);
                        if (d.suffix.isNotEmpty()) po->setProperty ("suffix", d.suffix);
                        po->setProperty ("default", panel->getFullParamValue (d.id));
                        break;
                    case ParamDef::Kind::colour:
                        po->setProperty ("kind", "colour");
                        po->setProperty ("default", "#" + juce::String::toHexString ((int) d.defaultRgb).paddedLeft ('0', 6));
                        break;
                    case ParamDef::Kind::text:
                        po->setProperty ("kind", "text");
                        po->setProperty ("max_length", d.maxLength);
                        po->setProperty ("default", panel->getFullParamText (d.id));
                        break;
                }
                paramsArr.add (juce::var (po.release()));
            }
            if (mt == ModuleType::trackCard)
            {
                auto cov = std::make_unique<juce::DynamicObject>();
                cov->setProperty ("id", "cover");
                cov->setProperty ("label", "Cover image file path");
                cov->setProperty ("kind", "file_path");
                cov->setProperty ("tip", "Path to PNG/JPG cover image (aliases: title->trackTitle, artist->producerCredit, bpm->customBpm, key->customKey).");
                paramsArr.add (juce::var (cov.release()));
            }
            mo->setProperty ("params", paramsArr);
        }
        else if (mt == ModuleType::milkdrop)
        {
            mo->setProperty ("note", "In headless CLI mode, MilkDrop renders the built-in beat-reactive shader fallback.");
        }

        modsArr.add (juce::var (mo.release()));
    }
    root->setProperty ("modules", modsArr);

    auto jobSpecDoc = std::make_unique<juce::DynamicObject>();
    jobSpecDoc->setProperty ("audio",    "object: { path, demo, demo_duration_sec, start_sec, end_sec, duration_sec, gain_db, fft_size }");
    jobSpecDoc->setProperty ("video",    "object: { format, resolution, fps, quality (web|high|master), bitrate_mbps, backdrop, pure_meter, overlay_opacity, background_video, background_image, background_fit (auto|cover|contain|stretch), background_dim (0..0.95), background_loop, backdrop_visibility: { app_title_bar, bottom_toolbar, canvas_backdrop, module_chrome, module_backplate, module_guides } }");
    jobSpecDoc->setProperty ("style",    "object: { look, skin, skin_variant (classic|luna / ice|mercury), theme, custom_palette: { share_code, hue, brightness, vibe, bg_tint, neon, harmony, pattern, pattern_tint, overrides } }");
    jobSpecDoc->setProperty ("metadata", "object: { title, artist, bpm, key, cover }");
    jobSpecDoc->setProperty ("layout",   "object: { kind: 'grid'|'rect', padding, gap, rows[], cols[], items: [{ type, row, col, row_span, col_span, rect: [x,y,w,h], theme_exclusive, params: {} }] } (or top-level preset / short_code / preset_package)");
    jobSpecDoc->setProperty ("stickers", "array: [{ path, rect: [x,y,w,h], opacity, beads }]");
    root->setProperty ("job_spec", juce::var (jobSpecDoc.release()));

    io.outLine (toPrettyJson (juce::var (root.release())));
    return 0;
}

int cmdLooks (const juce::StringArray& args, const CliStreams& io)
{
    const bool jsonOut = args.contains ("--json");
    if (jsonOut)
    {
        juce::Array<juce::var> arr;
        for (const auto& l : getCliLooks())
        {
            auto o = std::make_unique<juce::DynamicObject>();
            o->setProperty ("slug", l.slug);
            o->setProperty ("title", l.title);
            o->setProperty ("skin", l.skinSlug);
            o->setProperty ("skin_variant", l.skinVariant);
            o->setProperty ("theme", (l.themeSlug != nullptr && l.themeSlug[0] != '\0') ? juce::String (l.themeSlug) : juce::String ("skin_default"));
            o->setProperty ("color_map", l.colorMap);
            o->setProperty ("recommended_dim", (double) l.recommendedDim);
            o->setProperty ("moods", l.moods);
            o->setProperty ("description", l.description);
            arr.add (juce::var (o.release()));
        }
        io.outLine (toPrettyJson (juce::var (arr)));
        return 0;
    }

    for (const auto& l : getCliLooks())
    {
        io.outLine (juce::String (l.slug).paddedRight (' ', 20)
                    + " [" + juce::String (l.skinSlug).paddedRight (' ', 13) + " / "
                    + juce::String (l.colorMap).paddedRight (' ', 11) + "] "
                    + l.title + " (" + l.moods + ")");
    }
    return 0;
}

int cmdPresets (const juce::StringArray& args, const CliStreams& io)
{
    const bool jsonOut = args.contains ("--json");
    if (jsonOut)
    {
        juce::Array<juce::var> arr;
        for (const auto& p : getCliPresets())
        {
            auto o = std::make_unique<juce::DynamicObject>();
            o->setProperty ("slug", p.slug);
            o->setProperty ("title", p.title);
            o->setProperty ("recommended_format", p.recommendedFormat);
            o->setProperty ("recommended_look", p.recommendedLook);
            o->setProperty ("recommended_skin", p.recommendedSkin);
            o->setProperty ("recommended_theme", (p.recommendedTheme != nullptr && p.recommendedTheme[0] != '\0') ? juce::String (p.recommendedTheme) : juce::String ("skin_default"));
            o->setProperty ("designed_for_video_overlay", p.designedForVideoOverlay);
            o->setProperty ("default_pure_meter", p.defaultPureMeter);
            o->setProperty ("description", p.description);
            juce::Array<juce::var> mods;
            for (const auto& it : p.items) mods.add (it.type);
            o->setProperty ("modules", mods);
            arr.add (juce::var (o.release()));
        }
        io.outLine (toPrettyJson (juce::var (arr)));
        return 0;
    }

    for (const auto& p : getCliPresets())
    {
        io.outLine (juce::String (p.slug).paddedRight (' ', 18)
                    + " [" + p.recommendedFormat + "]"
                    + (p.designedForVideoOverlay ? " [VIDEO-OVERLAY] " : " [FULL-CANVAS]   ")
                    + "[look:" + p.recommendedLook + "] "
                    + p.title + " -- " + p.description);
    }
    return 0;
}

juce::var buildResolvedSummaryJson (const ResolvedJob& job, const BuiltExportBundle& bundle)
{
    auto res = std::make_unique<juce::DynamicObject>();
    const auto outDim = y2k::video_export::getFormatResolution (bundle.exportSpec.format, bundle.exportSpec.resolution);
    res->setProperty ("format", formatToSlug (bundle.exportSpec.format));
    res->setProperty ("resolution", resolutionToSlug (bundle.exportSpec.resolution));
    res->setProperty ("output_size", juce::Array<juce::var> { outDim.x, outDim.y });
    res->setProperty ("canvas_size", juce::Array<juce::var> { job.canvasSize.x, job.canvasSize.y });
    res->setProperty ("fps", bundle.exportSpec.fps);
    if (job.resolvedLookSlug.isNotEmpty())
        res->setProperty ("look", job.resolvedLookSlug);
    if (job.defaultColorMap.isNotEmpty())
        res->setProperty ("color_map", job.defaultColorMap);
    res->setProperty ("skin", skinToSlug (PinkXP::getCurrentSkin()));
    res->setProperty ("theme", PinkXP::isCustomThemeActive() ? PinkXP::getCustomThemeName() : PinkXP::getCurrentTheme().displayName);
    res->setProperty ("backdrop", backdropToSlug (bundle.exportSpec.sourceBackdrop));
    res->setProperty ("background_fit", backgroundFitToSlug (bundle.exportSpec.backgroundFit));
    res->setProperty ("pure_meter", bundle.exportSpec.pureMeterMode);
    res->setProperty ("overlay_opacity", (double) bundle.exportSpec.overlayOpacity);
    res->setProperty ("trim_start_sec", bundle.exportSpec.trimStartSec);
    res->setProperty ("trim_end_sec", bundle.exportSpec.trimEndSec);
    res->setProperty ("clip_duration_sec", juce::jmax (0.0, bundle.exportSpec.trimEndSec - bundle.exportSpec.trimStartSec));
    if (bundle.shortCode.isNotEmpty())
        res->setProperty ("short_code", bundle.shortCode);

    if (bundle.exportSpec.audio.isValid())
    {
        auto ao = std::make_unique<juce::DynamicObject>();
        ao->setProperty ("name", bundle.exportSpec.audio.displayName);
        ao->setProperty ("duration_sec", bundle.exportSpec.audio.durationSeconds);
        ao->setProperty ("original_rate", bundle.exportSpec.audio.originalRate);
        ao->setProperty ("original_channels", bundle.exportSpec.audio.originalChannels);
        res->setProperty ("audio", juce::var (ao.release()));
    }
    if (bundle.bgVideoInfo.valid)
    {
        auto bo = std::make_unique<juce::DynamicObject>();
        bo->setProperty ("width", bundle.bgVideoInfo.width);
        bo->setProperty ("height", bundle.bgVideoInfo.height);
        bo->setProperty ("fps", bundle.bgVideoInfo.fps);
        bo->setProperty ("duration_sec", bundle.bgVideoInfo.durationSec);
        bo->setProperty ("dim", (double) bundle.exportSpec.backgroundDim);
        res->setProperty ("background_video", juce::var (bo.release()));
    }

    juce::Array<juce::var> modArr;
    for (int i = 0; i < bundle.layoutTree.getNumChildren(); ++i)
    {
        const auto c = bundle.layoutTree.getChild (i);
        if (! c.hasType ("Module")) continue;
        auto mo = std::make_unique<juce::DynamicObject>();
        mo->setProperty ("type", c.getProperty ("type").toString());
        mo->setProperty ("rect", juce::Array<juce::var> { (int) c.getProperty ("x"), (int) c.getProperty ("y"),
                                                          (int) c.getProperty ("w"), (int) c.getProperty ("h") });
        modArr.add (juce::var (mo.release()));
    }
    res->setProperty ("modules", modArr);
    return juce::var (res.release());
}

int cmdValidate (const juce::StringArray& args, const CliStreams& io)
{
    ResolvedJob job;
    juce::StringArray errors, warnings;
    parseCliArgsIntoJob (args, job, errors, warnings);

    BuiltExportBundle bundle;
    bundle.errors.addArray (errors);
    bundle.warnings.addArray (warnings);

    const bool ok = errors.isEmpty() && buildExportBundle (job, /*probeMedia=*/ true, /*decodeAudioFull=*/ false, bundle);

    auto out = std::make_unique<juce::DynamicObject>();
    out->setProperty ("ok", ok);
    juce::Array<juce::var> errArr, warnArr;
    for (const auto& e : bundle.errors)   errArr.add (e);
    for (const auto& w : bundle.warnings) warnArr.add (w);
    out->setProperty ("errors", errArr);
    out->setProperty ("warnings", warnArr);
    if (ok)
        out->setProperty ("resolved", buildResolvedSummaryJson (job, bundle));

    io.outLine (toPrettyJson (juce::var (out.release())));
    return ok ? 0 : 1;
}

int cmdPreview (const juce::StringArray& args, const CliStreams& io)
{
    ResolvedJob job;
    juce::StringArray errors, warnings;
    parseCliArgsIntoJob (args, job, errors, warnings);

    BuiltExportBundle bundle;
    bundle.errors.addArray (errors);
    bundle.warnings.addArray (warnings);

    if (! errors.isEmpty() || ! buildExportBundle (job, /*probeMedia=*/ true, /*decodeAudioFull=*/ false, bundle))
    {
        auto out = std::make_unique<juce::DynamicObject>();
        out->setProperty ("ok", false);
        juce::Array<juce::var> errArr;
        for (const auto& e : bundle.errors) errArr.add (e);
        out->setProperty ("errors", errArr);
        io.outLine (toPrettyJson (juce::var (out.release())));
        return 1;
    }

    if (job.outputFile == juce::File {})
        job.outputFile = juce::File::getCurrentWorkingDirectory().getChildFile ("y2kmeter_preview.png");
    job.outputFile.getParentDirectory().createDirectory();

    const double clipStart = bundle.exportSpec.trimStartSec;
    const double clipEnd   = bundle.exportSpec.trimEndSec;
    const double clipDur   = juce::jmax (0.1, clipEnd - clipStart);

    juce::Image finalImg;
    juce::Array<juce::var> timestampsArr;

    if (job.filmstripCount >= 2)
    {
        const int count = juce::jlimit (2, 6, job.filmstripCount);
        const int cols  = 2;
        const int rows  = (count + 1) / 2;
        const int cellMaxEdge = juce::jlimit (320, 960, job.previewMaxEdge / 2);

        std::vector<juce::Image> frames;
        std::vector<double> times;
        frames.reserve ((size_t) count);
        times.reserve ((size_t) count);

        for (int i = 0; i < count; ++i)
        {
            const double frac = (double) (i + 1) / (double) (count + 1);
            const double tSec = clipStart + clipDur * frac;
            auto specCopy = bundle.exportSpec;
            specCopy.previewTimeSec = tSec;
            auto img = y2k::video_export::OfflineVideoExporter::renderSinglePreviewFrame (specCopy, cellMaxEdge);
            if (! img.isValid())
            {
                io.errLine ("Failed to render filmstrip frame #" + juce::String (i));
                return 1;
            }
            frames.push_back (std::move (img));
            times.push_back (tSec);
            timestampsArr.add (tSec);
        }

        const int cw  = frames[0].getWidth();
        const int ch  = frames[0].getHeight();
        const int pad = 8;
        finalImg = juce::Image (juce::Image::ARGB, cols * cw + (cols + 1) * pad,
                                rows * ch + (rows + 1) * pad, true, juce::SoftwareImageType {});
        juce::Graphics g (finalImg);
        g.fillAll (juce::Colour (0xff0b0810));

        for (int i = 0; i < count; ++i)
        {
            const int c = i % cols;
            const int r = i / cols;
            const int x = pad + c * (cw + pad);
            const int y = pad + r * (ch + pad);
            g.drawImageAt (frames[(size_t) i], x, y);

            // Crisp timestamp badge in top-right of each cell
            const auto label = juce::String (times[(size_t) i], 1) + "s";
            const juce::Rectangle<int> badge (x + cw - 62, y + 6, 56, 20);
            g.setColour (juce::Colour (0xd8000000));
            g.fillRect (badge);
            g.setColour (juce::Colours::white);
            g.drawRect (badge, 1);
            g.setFont (juce::Font (12.0f, juce::Font::bold));
            g.drawText (label, badge, juce::Justification::centred, false);
        }
    }
    else
    {
        const double tSec = (job.previewAtSec >= 0.0)
                                ? juce::jlimit (0.0, juce::jmax (0.0, bundle.exportSpec.audio.durationSeconds - 0.05), job.previewAtSec)
                                : (clipStart + juce::jmin (8.0, clipDur * 0.25));
        bundle.exportSpec.previewTimeSec = tSec;
        timestampsArr.add (tSec);
        finalImg = y2k::video_export::OfflineVideoExporter::renderSinglePreviewFrame (bundle.exportSpec, job.previewMaxEdge);
    }

    if (! finalImg.isValid())
    {
        io.errLine ("Preview frame rendering returned an invalid image.");
        return 1;
    }

    juce::MemoryOutputStream pngBytes;
    juce::PNGImageFormat pngFmt;
    if (! pngFmt.writeImageToStream (finalImg, pngBytes)
        || ! job.outputFile.replaceWithData (pngBytes.getData(), pngBytes.getDataSize()))
    {
        io.errLine ("Failed to write preview PNG to: " + job.outputFile.getFullPathName());
        return 1;
    }

    auto out = std::make_unique<juce::DynamicObject>();
    out->setProperty ("ok", true);
    out->setProperty ("output", job.outputFile.getFullPathName());
    out->setProperty ("width", finalImg.getWidth());
    out->setProperty ("height", finalImg.getHeight());
    out->setProperty ("timestamps", timestampsArr);
    if (bundle.shortCode.isNotEmpty())
        out->setProperty ("short_code", bundle.shortCode);
    juce::Array<juce::var> warnArr;
    for (const auto& w : bundle.warnings) warnArr.add (w);
    out->setProperty ("warnings", warnArr);

    io.outLine (toPrettyJson (juce::var (out.release())));
    return 0;
}

int cmdRender (const juce::StringArray& args, const CliStreams& io)
{
    ResolvedJob job;
    juce::StringArray errors, warnings;
    parseCliArgsIntoJob (args, job, errors, warnings);

    BuiltExportBundle bundle;
    bundle.errors.addArray (errors);
    bundle.warnings.addArray (warnings);

    if (! errors.isEmpty() || ! buildExportBundle (job, /*probeMedia=*/ true, /*decodeAudioFull=*/ false, bundle))
    {
        auto errObj = std::make_unique<juce::DynamicObject>();
        errObj->setProperty ("event", "error");
        errObj->setProperty ("ok", false);
        juce::Array<juce::var> errArr;
        for (const auto& e : bundle.errors) errArr.add (e);
        errObj->setProperty ("errors", errArr);
        io.outLine (toCompactJson (juce::var (errObj.release())));
        return 1;
    }

    if (job.outputFile == juce::File {})
    {
        const auto name = y2k::video_export::makeDefaultExportVideoFilenameForTrack (
            bundle.exportSpec.audio.displayName,
            bundle.exportSpec.format,
            bundle.exportSpec.resolution,
            bundle.exportSpec.fps);
        job.outputFile = juce::File::getCurrentWorkingDirectory().getChildFile (name);
    }
    job.outputFile.getParentDirectory().createDirectory();
    bundle.exportSpec.outputFile = job.outputFile;

    const auto outDim = y2k::video_export::getFormatResolution (bundle.exportSpec.format, bundle.exportSpec.resolution);
    const double clipDurSec = juce::jmax (0.0, bundle.exportSpec.trimEndSec - bundle.exportSpec.trimStartSec);

    if (job.progressJsonl)
    {
        auto st = std::make_unique<juce::DynamicObject>();
        st->setProperty ("event", "start");
        st->setProperty ("output", job.outputFile.getFullPathName());
        st->setProperty ("width", outDim.x);
        st->setProperty ("height", outDim.y);
        st->setProperty ("fps", bundle.exportSpec.fps);
        st->setProperty ("duration_sec", clipDurSec);
        if (! bundle.warnings.isEmpty())
        {
            juce::Array<juce::var> wa;
            for (const auto& w : bundle.warnings) wa.add (w);
            st->setProperty ("warnings", wa);
        }
        io.outLine (toCompactJson (juce::var (st.release())));
    }

    double lastEmitMs = 0.0;
    int    lastPctInt = -1;
    const double wallStartMs = juce::Time::getMillisecondCounterHiRes();

    y2k::video_export::OfflineVideoExporter exporter;
    const auto finalProg = exporter.runBlocking (bundle.exportSpec, [&] (const y2k::video_export::OfflineExportProgress& p)
    {
        if (! job.progressJsonl || ! p.running)
            return;
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        const int pctInt = (int) std::floor (p.fraction * 100.0);
        if (pctInt >= lastPctInt + 5 || (nowMs - lastEmitMs) >= 1000.0)
        {
            lastPctInt = pctInt;
            lastEmitMs = nowMs;
            auto ev = std::make_unique<juce::DynamicObject>();
            ev->setProperty ("event", "progress");
            ev->setProperty ("frame", p.currentFrame);
            ev->setProperty ("total_frames", p.totalFrames);
            ev->setProperty ("pct", juce::String (p.fraction * 100.0, 1).getDoubleValue());
            ev->setProperty ("eta_sec", juce::String (p.etaSeconds, 1).getDoubleValue());
            io.outLine (toCompactJson (juce::var (ev.release())));
        }
    });

    const double elapsedSec = juce::jmax (0.01, (juce::Time::getMillisecondCounterHiRes() - wallStartMs) * 0.001);

    if (finalProg.completed && ! finalProg.failed)
    {
        auto done = std::make_unique<juce::DynamicObject>();
        done->setProperty ("event", "done");
        done->setProperty ("ok", true);
        done->setProperty ("output", job.outputFile.getFullPathName());
        done->setProperty ("bytes", (juce::int64) job.outputFile.getSize());
        done->setProperty ("width", outDim.x);
        done->setProperty ("height", outDim.y);
        done->setProperty ("fps", bundle.exportSpec.fps);
        done->setProperty ("frames", finalProg.totalFrames);
        done->setProperty ("duration_sec", clipDurSec);
        done->setProperty ("elapsed_sec", std::round (elapsedSec * 100.0) * 0.01);
        done->setProperty ("hw_encoder", finalProg.usedHardwareEncoder);
        if (bundle.shortCode.isNotEmpty())
            done->setProperty ("short_code", bundle.shortCode);
        io.outLine (toCompactJson (juce::var (done.release())));
        return 0;
    }

    auto errObj = std::make_unique<juce::DynamicObject>();
    errObj->setProperty ("event", "error");
    errObj->setProperty ("ok", false);
    errObj->setProperty ("error", finalProg.errorMessage.isNotEmpty() ? finalProg.errorMessage : juce::String ("Video export failed."));
    io.outLine (toCompactJson (juce::var (errObj.release())));
    return 1;
}

} // namespace

bool isCliCommand (const juce::StringArray& args)
{
    if (args.isEmpty())
        return false;
    const auto cmd = args[0].trim().toLowerCase();
    return cmd == "schema"
        || cmd == "looks"
        || cmd == "presets"
        || cmd == "validate"
        || cmd == "preview"
        || cmd == "render"
        || cmd == "help"
        || cmd == "--help"
        || cmd == "-h"
        || cmd == "--version"
        || cmd == "-v";
}

int runCliWithStreams (const juce::StringArray& args,
                       juce::String* capturedStdout,
                       juce::String* capturedStderr)
{
    CliStreams io { capturedStdout, capturedStderr };
    io.initConsoleIfNeeded();

    if (args.isEmpty())
        return cmdHelp (io);

    const auto cmd = args[0].trim().toLowerCase();
    if (cmd == "help" || cmd == "--help" || cmd == "-h")
        return cmdHelp (io);
    if (cmd == "--version" || cmd == "-v")
    {
        io.outLine (JucePlugin_VersionString);
        return 0;
    }

    // Hermetic RAII isolation: zero disk mutations, clean LookAndFeel / typeface / tracker teardown
    struct CliRuntimeGuard
    {
        y2k::ui::ModuleStickyBackup::ScopedSuppress noDiskSticky;
        CliRuntimeGuard()
        {
            WinampModule::setStickyProfileEnabled (false);
            WinampModule::setAutoPlayOnLoadOverrideForTest (false);
            WinampModule::setSuppressDialogsForTest (true);
            juce::LookAndFeel::setDefaultLookAndFeel (&getPinkXPLookAndFeel());
        }
        ~CliRuntimeGuard()
        {
            juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
            PinkXP::releaseChromaHoverTracker();
            PinkXP::releaseTypefaceCache();
        }
    } runtimeGuard;

    if (cmd == "schema")   return cmdSchema   (args, io);
    if (cmd == "looks")    return cmdLooks    (args, io);
    if (cmd == "presets")  return cmdPresets  (args, io);
    if (cmd == "validate") return cmdValidate (args, io);
    if (cmd == "preview")  return cmdPreview  (args, io);
    if (cmd == "render")   return cmdRender   (args, io);

    io.errLine ("Unknown command '" + args[0] + "'. Run 'y2kmeter help' for usage.");
    return 2;
}

int runCli (const juce::StringArray& args)
{
    return runCliWithStreams (args, nullptr, nullptr);
}

} // namespace y2k::cli
