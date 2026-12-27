// ============================================================================
// Y2KPresetPackage.cpp
//   Implementation of Y2K Meter's portable, sanitized preset package layer.
// ============================================================================
#include "source/preset/Y2KPresetPackage.h"
#include "source/i18n/Localisation.h"
#include "source/ui/MilkdropPresetTags.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/WinWicImageLoader.h"

#include "source/ui/modules/MilkdropEffect.h"
#include "source/ui/palette/PaletteGenerator.h"

#include <cmath>
#include <limits>
#include <map>
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace y2k::preset
{

namespace
{
    constexpr int kGridSize       = 8;
    constexpr int kMinModuleW     = 50;
    constexpr int kMinModuleH     = 50;
    constexpr int kMaxCoordAbs    = 16384;

    juce::Colour toJuce (y2kpal::Rgb8 c) noexcept
    {
        return juce::Colour::fromRGB (c.r, c.g, c.b);
    }

    int snapToGrid (int v, int minVal) noexcept
    {
        const int snapped = ((v + kGridSize / 2) / kGridSize) * kGridSize;
        return juce::jmax (minVal, snapped);
    }

    // Preserve exact user-scaled Perler sticker dimensions (including high-detail
    // cellSize=1/2 stickers enlarged past 400 cells on 1440p/4K canvases) while
    // proportionally bounding final rendered pixel size against malicious XMLs.
    void clampPerlerGridForSecurity (int& cellsW, int& cellsH, int& cellSize) noexcept
    {
        cellSize = juce::jlimit (1, 15, cellSize);
        cellsW   = juce::jmax (1, cellsW);
        cellsH   = juce::jmax (1, cellsH);

        const int maxCells = juce::jmax (1, Limits::kMaxStickerRenderDimension / cellSize);
        if (cellsW > maxCells || cellsH > maxCells)
        {
            const double s = juce::jmin ((double) maxCells / (double) cellsW,
                                         (double) maxCells / (double) cellsH);
            cellsW = juce::jmax (1, (int) std::floor ((double) cellsW * s));
            cellsH = juce::jmax (1, (int) std::floor ((double) cellsH * s));
        }
    }

    bool isUnsafeGenericPropertyKey (const juce::String& key)
    {
        const auto lower = key.toLowerCase();
        if (lower == "path" || lower == "filepath" || lower == "sourcepath"
            || lower == "skinpath" || lower == "audiopath" || lower == "folderpath"
            || lower == "savedir" || lower == "outputdir" || lower == "recorddir"
            || lower == "exportdir" || lower == "hwnd" || lower == "windowhandle"
            || lower == "clientid" || lower == "token" || lower == "password")
        {
            return true;
        }
        return false;
    }

    bool looksLikeAbsoluteLocalPath (const juce::String& rawValue)
    {
        const auto value = rawValue.trim();
        if (value.length() >= 3 && juce::CharacterFunctions::isLetter (value[0])
            && value[1] == ':' && (value[2] == '\\' || value[2] == '/'))
            return true;
        if (value.startsWith ("\\\\")
            || value.startsWith ("~/")
            || value.startsWith ("~\\")
            || value.startsWithIgnoreCase ("file://")
            || value.startsWithIgnoreCase ("/Users/")
            || value.startsWithIgnoreCase ("/home/")
            || value.startsWithIgnoreCase ("/Volumes/")
            || value.startsWithIgnoreCase ("/Applications/")
            || value.startsWithIgnoreCase ("/Library/")
            || value.startsWithIgnoreCase ("/private/")
            || value.startsWithIgnoreCase ("/tmp/")
            || value.startsWithIgnoreCase ("/var/")
            || value.startsWithIgnoreCase ("/opt/")
            || value.startsWithIgnoreCase ("/etc/"))
            return true;
        return false;
    }

    void stripUnsafePropsRecursive (juce::ValueTree& tree, int depth)
    {
        if (! tree.isValid() || depth > 8)
            return;

        juce::Array<juce::Identifier> toRemove;
        for (int i = 0; i < tree.getNumProperties(); ++i)
        {
            const auto name = tree.getPropertyName (i);
            const auto keyStr = name.toString();
            if (isUnsafeGenericPropertyKey (keyStr))
            {
                toRemove.add (name);
                continue;
            }
            const auto val = tree.getProperty (name);
            if (val.isString() && looksLikeAbsoluteLocalPath (val.toString()))
                toRemove.add (name);
        }
        for (const auto& id : toRemove)
            tree.removeProperty (id, nullptr);

        for (int i = 0; i < tree.getNumChildren(); ++i)
        {
            auto child = tree.getChild (i);
            stripUnsafePropsRecursive (child, depth + 1);
        }
    }

    bool isKnownModuleTypeString (const juce::String& typeStr)
    {
        // Must match ModuleWorkspace.cpp moduleTypeToString() / stringToModuleType() exactly
        static const std::unordered_set<std::string> kAllowed = {
            "loudness", "oscilloscope", "spectrum", "phase", "dynamics",
            "lufs_realtime", "true_peak",
            "oscilloscope_wave", "oscilloscope_left", "oscilloscope_right",
            "phase_correlation", "phase_balance",
            "dynamics_meters", "dynamics_dr", "dynamics_crest",
            "waveform", "vu_meter", "spectrogram", "spectrogram3d",
            "stereo_field", "stereo_map", "virtuPet", "milkdrop",
            "tempo_key", "recorder", "system_monitor", "utility",
            "woven_scope", "harmonic_roll",
            "visual_stage", "polar_radar", "retro_deck", "beat_matrix", "glyph_matrix",
            "winamp_player", "winamp", "track_card", "liquid_chrome", "stereo_speakers"
        };
        return kAllowed.find (typeStr.toStdString()) != kAllowed.end();
    }

    bool isVirtuPetModuleType (const juce::String& typeStr) noexcept
    {
        return typeStr == "virtuPet" || typeStr.equalsIgnoreCase ("virtupet");
    }

    juce::Image normalizeSoftwareImage (const juce::Image& src, int maxDim)
    {
        if (! src.isValid() || src.getWidth() <= 0 || src.getHeight() <= 0)
            return {};

        int w = src.getWidth();
        int h = src.getHeight();
        if (w > maxDim || h > maxDim)
        {
            const double scale = (double) maxDim / (double) juce::jmax (w, h);
            w = juce::jmax (1, (int) std::round (w * scale));
            h = juce::jmax (1, (int) std::round (h * scale));
        }

        juce::Image out (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        juce::Graphics g (out);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality); // Crisp pixel art
        g.drawImage (src, 0, 0, w, h, 0, 0, src.getWidth(), src.getHeight());
        return out;
    }

    void writeMilkdropVisualToXml (juce::XmlElement& el, const MilkdropVisualState& vis)
    {
        el.setAttribute ("tintR", (double) vis.tint_r);
        el.setAttribute ("tintG", (double) vis.tint_g);
        el.setAttribute ("tintB", (double) vis.tint_b);
        el.setAttribute ("brightness", (double) vis.brightness);
        if (vis.follow_theme)
            el.setAttribute ("followTheme", 1);

        for (const auto& def : GetMilkdropEffectDefs())
            if (def.implemented && def.get (vis))
                el.setAttribute (def.display_name, 1);

        for (int i = 0; i < MilkdropVisualOffsetState::kParamCount; ++i)
            if (std::fabs (vis.offset.value[i]) > 1e-6f)
                el.setAttribute ("off" + juce::String (i), (double) vis.offset.value[i]);

        for (int i = 0; i < MilkdropVisualOffsetState::kIntParamCount; ++i)
            if (vis.offset.ivalue[i] != 0)
                el.setAttribute ("ioff" + juce::String (i), vis.offset.ivalue[i]);
    }

    void readMilkdropVisualFromXml (const juce::XmlElement& el, MilkdropVisualState& vis)
    {
        vis = MilkdropVisualState {};
        vis.tint_r       = juce::jlimit (0.0f, 2.0f, (float) el.getDoubleAttribute ("tintR", 1.0));
        vis.tint_g       = juce::jlimit (0.0f, 2.0f, (float) el.getDoubleAttribute ("tintG", 1.0));
        vis.tint_b       = juce::jlimit (0.0f, 2.0f, (float) el.getDoubleAttribute ("tintB", 1.0));
        vis.brightness   = juce::jlimit (0.0f, 8.0f, (float) el.getDoubleAttribute ("brightness", 1.0));
        vis.follow_theme = el.getBoolAttribute ("followTheme", false);

        for (const auto& def : GetMilkdropEffectDefs())
            if (def.implemented && el.getBoolAttribute (def.display_name, false))
                def.set (vis, true);

        for (int i = 0; i < MilkdropVisualOffsetState::kParamCount; ++i)
            vis.offset.value[i] = juce::jlimit (-10.0f, 10.0f,
                (float) el.getDoubleAttribute ("off" + juce::String (i), 0.0));

        for (int i = 0; i < MilkdropVisualOffsetState::kIntParamCount; ++i)
            vis.offset.ivalue[i] = juce::jlimit (0, 16,
                el.getIntAttribute ("ioff" + juce::String (i), 0));
    }

    void writeMilkdropWaveToXml (juce::XmlElement& el, const MilkdropWaveState& wv)
    {
        el.setAttribute ("enabled",  wv.enabled ? 1 : 0);
        el.setAttribute ("mode",     wv.mode);
        el.setAttribute ("x",        (double) wv.x);
        el.setAttribute ("y",        (double) wv.y);
        el.setAttribute ("r",        (double) wv.r);
        el.setAttribute ("g",        (double) wv.g);
        el.setAttribute ("b",        (double) wv.b);
        el.setAttribute ("a",        (double) wv.a);
        el.setAttribute ("mystery",  (double) wv.mystery);
        el.setAttribute ("usedots",  wv.usedots ? 1 : 0);
        el.setAttribute ("thick",    wv.thick ? 1 : 0);
        el.setAttribute ("additive", wv.additive ? 1 : 0);
        el.setAttribute ("brighten", wv.brighten ? 1 : 0);
    }

    void readMilkdropWaveFromXml (const juce::XmlElement& el, MilkdropWaveState& wv)
    {
        wv = MilkdropWaveState {};
        wv.enabled  = el.getBoolAttribute ("enabled", false);
        wv.mode     = juce::jlimit (0, 15, el.getIntAttribute ("mode", 6));
        wv.x        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("x", 0.5));
        wv.y        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("y", 0.5));
        wv.r        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("r", 1.0));
        wv.g        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("g", 1.0));
        wv.b        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("b", 1.0));
        wv.a        = juce::jlimit (0.0f, 4.0f, (float) el.getDoubleAttribute ("a", 1.0));
        wv.mystery  = juce::jlimit (-1.0f, 1.0f, (float) el.getDoubleAttribute ("mystery", 0.0));
        wv.usedots  = el.getBoolAttribute ("usedots", false);
        wv.thick    = el.getBoolAttribute ("thick", false);
        wv.additive = el.getBoolAttribute ("additive", false);
        wv.brighten = el.getBoolAttribute ("brighten", false);
    }

    void drawPreviewPattern (juce::Graphics& g,
                             juce::Rectangle<int> area,
                             y2kpal::Pattern pat,
                             juce::Colour bg,
                             juce::Colour fg)
    {
        g.setColour (bg);
        g.fillRect (area);
        g.setColour (fg);

        const int x0 = area.getX();
        const int y0 = area.getY();
        const int x1 = area.getRight();
        const int y1 = area.getBottom();

        switch (pat)
        {
            case y2kpal::Pattern::Checker:
                for (int y = y0; y < y1; y += 8)
                    for (int x = x0; x < x1; x += 8)
                        if (((x / 8) + (y / 8)) % 2 == 0)
                            g.fillRect (x, y, 8, 8);
                break;

            case y2kpal::Pattern::ScanGrid:
                for (int y = y0; y < y1; y += 12)
                    g.fillRect (x0, y, area.getWidth(), 1);
                for (int x = x0; x < x1; x += 12)
                    g.fillRect (x, y0, 1, area.getHeight());
                break;

            case y2kpal::Pattern::BigDots:
            case y2kpal::Pattern::Bubbles:
                for (int y = y0 + 8; y < y1; y += 20)
                    for (int x = x0 + 8; x < x1; x += 20)
                    {
                        if (pat == y2kpal::Pattern::Bubbles)
                            g.drawRect (x - 4, y - 4, 8, 8, 2);
                        else
                            g.fillRect (x - 3, y - 3, 6, 6);
                    }
                break;

            case y2kpal::Pattern::DiagStripes:
            case y2kpal::Pattern::CrossHatch:
                for (int d = -area.getHeight(); d < area.getWidth(); d += 14)
                {
                    g.drawLine ((float) (x0 + d), (float) y0,
                                (float) (x0 + d + area.getHeight()), (float) y1, 2.0f);
                    if (pat == y2kpal::Pattern::CrossHatch)
                        g.drawLine ((float) (x0 + d), (float) y1,
                                    (float) (x0 + d + area.getHeight()), (float) y0, 1.5f);
                }
                break;

            case y2kpal::Pattern::Hearts:
            case y2kpal::Pattern::PixelFlower:
            case y2kpal::Pattern::PixelStars:
            case y2kpal::Pattern::Zigzag:
            default:
                for (int y = y0 + 10; y < y1; y += 24)
                {
                    for (int x = x0 + 10 + ((y / 24) % 2) * 12; x < x1; x += 24)
                    {
                        if (pat == y2kpal::Pattern::PixelStars)
                        {
                            g.fillRect (x - 3, y, 7, 1);
                            g.fillRect (x, y - 3, 1, 7);
                        }
                        else if (pat == y2kpal::Pattern::Hearts)
                        {
                            g.fillRect (x - 3, y - 2, 3, 3);
                            g.fillRect (x + 1, y - 2, 3, 3);
                            g.fillRect (x - 2, y + 1, 5, 2);
                            g.fillRect (x - 1, y + 3, 3, 2);
                        }
                        else if (pat == y2kpal::Pattern::PixelFlower)
                        {
                            g.fillRect (x - 3, y, 2, 2);
                            g.fillRect (x + 3, y, 2, 2);
                            g.fillRect (x, y - 3, 2, 2);
                            g.fillRect (x, y + 3, 2, 2);
                        }
                        else
                        {
                            g.fillRect (x, y, 6, 2);
                            g.fillRect (x + 6, y + 4, 6, 2);
                        }
                    }
                }
                break;
        }
    }

    void drawBevelFrame (juce::Graphics& g,
                         juce::Rectangle<int> r,
                         juce::Colour fill,
                         juce::Colour hl,
                         juce::Colour shdw,
                         juce::Colour dark)
    {
        g.setColour (fill);
        g.fillRect (r);

        // Outer dark 2px pixel border
        g.setColour (dark);
        g.drawRect (r, 2);

        // Inner highlight / shadow bevel
        const auto in = r.reduced (2);
        g.setColour (hl);
        g.fillRect (in.getX(), in.getY(), in.getWidth(), 2);
        g.fillRect (in.getX(), in.getY(), 2, in.getHeight());

        g.setColour (shdw);
        g.fillRect (in.getX(), in.getBottom() - 2, in.getWidth(), 2);
        g.fillRect (in.getRight() - 2, in.getY(), 2, in.getHeight());
    }
} // namespace

bool ThemeSnippet::usesSkinVariant() const noexcept
{
    return includeSkin && (skinId == (int) PinkXP::SkinId::pinkXP || skinId == (int) PinkXP::SkinId::chrome);
}

void ThemeSnippet::resolveImportedSkin() noexcept
{
    // Check the original ID first. skinFromInt maps missing/unknown IDs and
    // legacy green screen to pinkXP, which must not reset a local desktop choice.
    if (skinId < 0 || (skinId != (int) PinkXP::SkinId::fluent
                       && (int) PinkXP::skinFromInt (skinId) != skinId))
        includeSkin = false;
    skinVariant = usesSkinVariant() ? (skinVariant == 1 ? 1 : 0) : -1;
    skinId = (int) PinkXP::skinFromInt (skinId);
}

juce::String presetKindToSlug (PresetKind kind)
{
    switch (kind)
    {
        case PresetKind::layoutOnly:  return "layout";
        case PresetKind::paletteOnly: return "palette";
        case PresetKind::fullSetup:
        default:                      return "full";
    }
}

juce::String presetKindToTag (PresetKind kind)
{
    switch (kind)
    {
        case PresetKind::layoutOnly:  return "Layout";
        case PresetKind::paletteOnly: return "Palette";
        case PresetKind::fullSetup:
        default:                      return "Full Setup";
    }
}

PresetKind presetKindFromSlug (const juce::String& slug)
{
    const auto s = slug.trim().toLowerCase();
    if (s == "layout" || s == "layoutonly")   return PresetKind::layoutOnly;
    if (s == "palette" || s == "paletteonly") return PresetKind::paletteOnly;
    return PresetKind::fullSetup;
}

juce::String windowModeToSlug (WindowMode mode)
{
    switch (mode)
    {
        case WindowMode::windowed:        return "windowed";
        case WindowMode::fullscreen:      return "fullscreen";
        case WindowMode::horizontalStrip: return "horizontal_strip";
        case WindowMode::verticalStrip:   return "vertical_strip";
        case WindowMode::stick:           return "stick";
        case WindowMode::autoInfer:
        default:                          return {};
    }
}

WindowMode windowModeFromSlug (const juce::String& slug)
{
    const auto s = slug.trim().toLowerCase();
    if (s == "windowed" || s == "window")                           return WindowMode::windowed;
    if (s == "fullscreen" || s == "full")                           return WindowMode::fullscreen;
    if (s == "horizontal_strip" || s == "horizontalstrip" || s == "hstrip") return WindowMode::horizontalStrip;
    if (s == "vertical_strip" || s == "verticalstrip" || s == "vstrip")     return WindowMode::verticalStrip;
    if (s == "stick")                                               return WindowMode::stick;
    return WindowMode::autoInfer;
}

juce::String windowAnchorToSlug (WindowAnchor anchor)
{
    switch (anchor)
    {
        case WindowAnchor::top:    return "top";
        case WindowAnchor::bottom: return "bottom";
        case WindowAnchor::left:   return "left";
        case WindowAnchor::right:  return "right";
        case WindowAnchor::center:
        default:                   return "center";
    }
}

WindowAnchor windowAnchorFromSlug (const juce::String& slug)
{
    const auto s = slug.trim().toLowerCase();
    if (s == "top")    return WindowAnchor::top;
    if (s == "bottom") return WindowAnchor::bottom;
    if (s == "left")   return WindowAnchor::left;
    if (s == "right")  return WindowAnchor::right;
    return WindowAnchor::center;
}

bool isSafeRelativeStickerPath (const juce::String& relPath)
{
    if (relPath.isEmpty() || relPath.length() > 96)
        return false;
    if (relPath.contains ("..") || relPath.containsChar ('\\')
        || relPath.containsChar (':') || relPath.startsWithChar ('/'))
        return false;
    if (! relPath.startsWith ("stickers/"))
        return false;
    if (! relPath.endsWithIgnoreCase (".png"))
        return false;

    const auto fileName = relPath.substring (9); // after "stickers/"
    if (fileName.isEmpty() || fileName.containsChar ('/'))
        return false;

    for (auto ch : fileName)
    {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                     || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        if (! ok)
            return false;
    }
    return true;
}

bool isSafeRelativeSkinPath (const juce::String& relPath)
{
    if (relPath.isEmpty() || relPath.length() > 96)
        return false;
    if (relPath.contains ("..") || relPath.containsChar ('\\')
        || relPath.containsChar (':') || relPath.startsWithChar ('/'))
        return false;
    if (! relPath.startsWith ("skins/"))
        return false;
    if (! relPath.endsWithIgnoreCase (".wsz")
        && ! relPath.endsWithIgnoreCase (".wmz")
        && ! relPath.endsWithIgnoreCase (".zip"))
    {
        return false;
    }

    const auto fileName = relPath.substring (6); // after "skins/"
    if (fileName.isEmpty() || fileName.containsChar ('/'))
        return false;

    for (auto ch : fileName)
    {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
                     || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.';
        if (! ok)
            return false;
    }
    return true;
}

bool isSafeMilkdropPresetFileName (const juce::String& fileName)
{
    const auto s = fileName.trim();
    if (s.isEmpty() || s.length() > 255)
        return false;
    if (! s.endsWithIgnoreCase (".milk"))
        return false;
    if (s.containsChar ('/') || s.containsChar ('\\') || s.containsChar (':'))
        return false;
    for (auto p = s.getCharPointer(); ! p.isEmpty();)
    {
        const auto ch = p.getAndAdvance();
        if (ch < 0x20 || ch == 0x7f)
            return false;
    }
    // Some shipped titles contain ellipses. Check the entire path above
    // before querying the catalogue, since its lookup extracts the basename.
    return ! s.contains ("..") || y2k::milkdrop::lookupShippedPresetTags (s.toStdString()) != 0;
}

bool isSafeDlcSkinFileName (const juce::String& fileName)
{
    const auto s = fileName.trim();
    if (s.isEmpty() || s.length() > 200)
        return false;
    if (! s.endsWithIgnoreCase (".wsz")
        && ! s.endsWithIgnoreCase (".wmz")
        && ! s.endsWithIgnoreCase (".zip"))
    {
        return false;
    }
    if (s.contains ("..") || s.containsChar ('/') || s.containsChar ('\\') || s.containsChar (':'))
        return false;
    for (auto p = s.getCharPointer(); ! p.isEmpty();)
    {
        const auto ch = p.getAndAdvance();
        if (ch < 0x20 || ch == 0x7f)
            return false;
    }
    return true;
}

namespace
{
    bool isDangerousArchiveEntryName (const juce::String& entryName)
    {
        if (entryName.isEmpty())
            return true;
        if (entryName.contains ("..") || entryName.containsChar (':')
            || entryName.startsWithChar ('/') || entryName.startsWithChar ('\\'))
        {
            return true;
        }
        const auto lower = entryName.toLowerCase();
        static const char* const kBlockedExts[] = {
            ".exe", ".dll", ".com", ".bat", ".cmd", ".ps1",
            ".vbs", ".vbe", ".scr", ".msi", ".pif", ".hta",
            ".sh",  ".dylib", ".so"
        };
        for (const auto* ext : kBlockedExts)
            if (lower.endsWith (ext))
                return true;
        return false;
    }

    bool isWinampModuleType (const juce::String& typeStr)
    {
        return typeStr == "winamp_player" || typeStr == "winamp" || typeStr == "winampPlayer";
    }
} // namespace

bool isValidWinampSkinArchive (const void* data, size_t sizeBytes, juce::String* outError)
{
    if (data == nullptr || sizeBytes < 22 || (juce::int64) sizeBytes > Limits::kMaxWinampSkinFileBytes)
    {
        if (outError != nullptr)
            *outError = "Winamp skin archive is empty or exceeds the 15 MB safety limit.";
        return false;
    }

    juce::MemoryInputStream mis (data, sizeBytes, false);
    juce::ZipFile zip (mis);
    const int n = zip.getNumEntries();
    if (n <= 0 || n > Limits::kMaxSkinArchiveEntries)
    {
        if (outError != nullptr)
            *outError = "Winamp skin archive is invalid or has too many entries.";
        return false;
    }

    juce::int64 totalUncompressed = 0;
    for (int i = 0; i < n; ++i)
    {
        const auto* entry = zip.getEntry (i);
        if (entry == nullptr)
            continue;
        if (isDangerousArchiveEntryName (entry->filename))
        {
            if (outError != nullptr)
                *outError = "Winamp skin archive contains an unsafe entry path or executable file.";
            return false;
        }
        if (entry->uncompressedSize < 0)
        {
            if (outError != nullptr)
                *outError = "Winamp skin archive contains a corrupted entry size.";
            return false;
        }
        totalUncompressed += entry->uncompressedSize;
        if (totalUncompressed > Limits::kMaxSkinUncompressedBytes)
        {
            if (outError != nullptr)
                *outError = "Winamp skin archive exceeds safe uncompressed size limit.";
            return false;
        }
    }
    return true;
}

bool isValidWinampSkinArchiveFile (const juce::File& file, juce::String* outError)
{
    if (! file.existsAsFile() || file.isSymbolicLink())
    {
        if (outError != nullptr)
            *outError = "Winamp skin file does not exist or is a symlink.";
        return false;
    }
    const auto sz = file.getSize();
    if (sz < 22 || sz > Limits::kMaxWinampSkinFileBytes)
    {
        if (outError != nullptr)
            *outError = "Winamp skin file exceeds the 15 MB safety limit.";
        return false;
    }
    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb))
    {
        if (outError != nullptr)
            *outError = "Failed to read Winamp skin file.";
        return false;
    }
    return isValidWinampSkinArchive (mb.getData(), mb.getSize(), outError);
}

void extractAndBundleWinampSkins (juce::ValueTree& rawLayoutTree,
                                  juce::ValueTree& rawFloatingTree,
                                  std::vector<BundledSkin>& outSkins,
                                  juce::StringArray* outDlcSkinNames,
                                  const WinampSkinBundleOptions& opts)
{
    outSkins.clear();
    if (outDlcSkinNames != nullptr)
        outDlcSkinNames->clear();

    std::unordered_map<std::string, juce::String> pathToRelPath;

    auto processTree = [&] (juce::ValueTree& tree)
    {
        if (! tree.isValid())
            return;

        for (int i = 0; i < tree.getNumChildren(); ++i)
        {
            auto mod = tree.getChild (i);
            if (! mod.hasType ("Module"))
                continue;
            if (! isWinampModuleType (mod.getProperty ("type").toString().trim()))
                continue;

            auto state = mod.getChildWithName ("state");
            if (! state.isValid())
                continue;

            const auto rawSkinPath = state.getProperty ("skinPath").toString().trim();
            state.removeProperty ("skinPath", nullptr);
            state.removeProperty ("workshopSkinRelPath", nullptr);
            state.removeProperty ("supporterDlcSkin", nullptr);

            if (rawSkinPath.isEmpty())
                continue;

            const juce::File skinFile (rawSkinPath);
            if (! skinFile.existsAsFile() || skinFile.isSymbolicLink())
                continue;

            const auto extLower = skinFile.getFileExtension().toLowerCase();
            if (extLower != ".wsz" && extLower != ".wmz" && extLower != ".zip")
                continue;

            // Paid Supporter Pack DLC skins are protected: record a safe filename
            // marker so DLC owners auto-load locally while non-DLC users fall back.
            if (opts.isSupporterDlcFile != nullptr && opts.isSupporterDlcFile (skinFile))
            {
                const auto dlcName = skinFile.getFileName();
                if (isSafeDlcSkinFileName (dlcName))
                {
                    state.setProperty ("supporterDlcSkin", dlcName, nullptr);
                    if (outDlcSkinNames != nullptr && ! outDlcSkinNames->contains (dlcName))
                        outDlcSkinNames->add (dlcName);
                }
                continue;
            }

            const std::string canonicalKey = skinFile.getFullPathName().toStdString();
            if (auto it = pathToRelPath.find (canonicalKey); it != pathToRelPath.end())
            {
                state.setProperty ("workshopSkinRelPath", it->second, nullptr);
                continue;
            }

            if ((int) outSkins.size() >= Limits::kMaxWinampSkins)
                continue;

            const auto fileSize = skinFile.getSize();
            if (fileSize < 22 || fileSize > Limits::kMaxWinampSkinFileBytes)
                continue;

            juce::MemoryBlock mb;
            if (! skinFile.loadFileAsData (mb))
                continue;
            if (! isValidWinampSkinArchive (mb.getData(), mb.getSize()))
                continue;

            const auto relPath = "skins/winamp_" + juce::String ((int) outSkins.size()) + extLower;
            if (! isSafeRelativeSkinPath (relPath))
                continue;

            BundledSkin bs;
            bs.relPath     = relPath;
            bs.data        = std::move (mb);
            bs.displayName = skinFile.getFileName();
            outSkins.push_back (std::move (bs));
            pathToRelPath[canonicalKey] = relPath;
            state.setProperty ("workshopSkinRelPath", relPath, nullptr);
        }
    };

    processTree (rawLayoutTree);
    processTree (rawFloatingTree);
}

juce::ValueTree sanitizeModuleStateForShare (const juce::String& moduleType,
                                             const juce::ValueTree& rawState)
{
    if (! rawState.isValid())
        return {};

    juce::ValueTree copy = rawState.createCopy();

    // 1) Utility module: preserve sticky notes text (clamped to safe length) so authors can
    //    share setup notes, checklists, chord charts, or credits in Workshop presets.
    if (moduleType == "utility")
    {
        auto tools = copy.getChildWithName ("tools");
        if (tools.isValid())
        {
            for (int i = 0; i < tools.getNumChildren(); ++i)
            {
                auto t = tools.getChild (i);
                if (t.hasType ("notes") && t.hasProperty ("text"))
                {
                    const auto noteText = t.getProperty ("text").toString();
                    if (noteText.length() > Limits::kMaxNoteTextLength)
                        t.setProperty ("text", noteText.substring (0, Limits::kMaxNoteTextLength), nullptr);
                }
            }
        }
    }

    // 2) Winamp module: strip local skin path, local tracks/URLs, live SMTC/cover metadata, and per-track EQ auto keys;
    //    preserve showCover / coverArtMode / followSystem & validated workshopSkinRelPath / supporterDlcSkin markers.
    if (isWinampModuleType (moduleType))
    {
        copy.removeProperty ("skinPath", nullptr);
        copy.removeProperty ("currentIndex", nullptr);
        static const char* const kPrivateWinampCoverKeys[] = {
            "title", "artist", "album", "artwork", "cover", "coverBase64",
            "artworkBase64", "coverArtPngB64", "coverTitle", "coverArtist",
            "liveTitle", "liveArtist", "sourceApp", "sourceAppId", "sourceAppName"
        };
        for (const char* k : kPrivateWinampCoverKeys)
            copy.removeProperty (k, nullptr);

        if (copy.hasProperty ("workshopSkinRelPath"))
        {
            const auto rel = copy.getProperty ("workshopSkinRelPath").toString();
            if (! isSafeRelativeSkinPath (rel))
                copy.removeProperty ("workshopSkinRelPath", nullptr);
        }
        if (copy.hasProperty ("supporterDlcSkin"))
        {
            const auto dlc = copy.getProperty ("supporterDlcSkin").toString();
            if (! isSafeDlcSkinFileName (dlc))
                copy.removeProperty ("supporterDlcSkin", nullptr);
        }

        for (int i = copy.getNumChildren(); --i >= 0;)
        {
            auto child = copy.getChild (i);
            if (child.hasType ("tracks"))
            {
                copy.removeChild (i, nullptr);
            }
            else if (child.hasType ("eqAutoState"))
            {
                for (int j = child.getNumChildren(); --j >= 0;)
                    if (child.getChild (j).hasType ("trackPresets"))
                        child.removeChild (j, nullptr);
            }
        }
    }

    // 3) MilkDrop module: preserve verified built-in presetFileName & all visual/wave/auto
    //    settings; strip presetIndex when presetFileName is absent (external .milk safety).
    if (moduleType == "milkdrop")
    {
        bool hasValidBuiltIn = false;
        if (copy.hasProperty ("presetFileName"))
        {
            const auto fn = copy.getProperty ("presetFileName").toString().trim();
            if (isSafeMilkdropPresetFileName (fn))
            {
                copy.setProperty ("presetFileName", fn, nullptr);
                hasValidBuiltIn = true;
            }
            else
            {
                copy.removeProperty ("presetFileName", nullptr);
            }
        }
        if (! hasValidBuiltIn)
            copy.removeProperty ("presetIndex", nullptr);
    }

    // 3.5) P05 Track Card module: preserve visual toggles and bounded user-authored display fields;
    //      strip absolute local file paths, local base64 cover blobs, and live SMTC private fields.
    if (moduleType == "track_card" || moduleType == "trackcard")
    {
        static const char* const kStripTrackCardKeys[] = {
            "coverPath", "imagePath", "filePath", "coverArtPngB64",
            "artwork", "artworkBase64", "coverBase64",
            "liveTitle", "liveArtist", "liveAlbum", "sourceApp", "sourceAppId", "sourceAppName",
            "customWorkshopId", "showWorkshopBadge", "showHardwareBadge", "autoDetectBpmKey"
        };
        for (const char* k : kStripTrackCardKeys)
            copy.removeProperty (k, nullptr);

        // If followSystem was active, never leak private listening titles into shared Workshop packages
        if ((bool) copy.getProperty ("followSystem", false))
        {
            copy.removeProperty ("trackTitle", nullptr);
            copy.removeProperty ("producerCredit", nullptr);
        }
        else
        {
            if (copy.hasProperty ("trackTitle"))
                copy.setProperty ("trackTitle", copy.getProperty ("trackTitle").toString().substring (0, 80), nullptr);
            if (copy.hasProperty ("producerCredit"))
                copy.setProperty ("producerCredit", copy.getProperty ("producerCredit").toString().substring (0, 60), nullptr);
        }

        if (copy.hasProperty ("customBpm"))
            copy.setProperty ("customBpm", copy.getProperty ("customBpm").toString().trim().substring (0, 16), nullptr);
        if (copy.hasProperty ("customKey"))
            copy.setProperty ("customKey", copy.getProperty ("customKey").toString().trim().substring (0, 16), nullptr);
    }

    // 4) Generic defense-in-depth recursive strip for any accidental path/secret key
    stripUnsafePropsRecursive (copy, 0);
    return copy;
}

juce::ValueTree sanitizeLayoutTreeForShare (
    const juce::ValueTree& rawLayout,
    bool includeStickers,
    std::vector<BundledSticker>& outStickers,
    const std::function<juce::Image (const juce::String& origPath, int idx)>& stickerProvider,
    juce::StringArray* outModuleTypes)
{
    outStickers.clear();
    if (outModuleTypes != nullptr)
        outModuleTypes->clear();

    juce::ValueTree clean ("PBEQ_Layout");
    if (! rawLayout.isValid() || ! rawLayout.hasType ("PBEQ_Layout"))
        return clean;

    if (rawLayout.hasProperty ("gridVisible"))
        clean.setProperty ("gridVisible", (bool) rawLayout.getProperty ("gridVisible", false), nullptr);

    if (rawLayout.hasProperty ("inputGainDb"))
    {
        const double gain = juce::jlimit (-12.0, 36.0,
                                          (double) rawLayout.getProperty ("inputGainDb", 0.0));
        clean.setProperty ("inputGainDb", gain, nullptr);
    }

    int moduleCount  = 0;
    int stickerInputIdx = 0;
    int stickerOutIdx   = 0;

    for (int i = 0; i < rawLayout.getNumChildren(); ++i)
    {
        const auto child = rawLayout.getChild (i);

        if (child.hasType ("Module"))
        {
            if (moduleCount >= Limits::kMaxModules)
                continue;
            if ((bool) child.getProperty ("floating", false))
                continue;

            const auto typeStr = child.getProperty ("type").toString().trim();
            if (! isKnownModuleTypeString (typeStr) || isVirtuPetModuleType (typeStr))
                continue;

            juce::ValueTree mod ("Module");
            mod.setProperty ("type", typeStr, nullptr);
            mod.setProperty ("id",   juce::String (moduleCount + 1), nullptr);
            mod.setProperty ("x",    juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("x", 0)), nullptr);
            mod.setProperty ("y",    juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("y", 0)), nullptr);
            mod.setProperty ("w",    juce::jlimit (kMinModuleW, kMaxCoordAbs,   (int) child.getProperty ("w", 320)), nullptr);
            mod.setProperty ("h",    juce::jlimit (kMinModuleH, kMaxCoordAbs,   (int) child.getProperty ("h", 220)), nullptr);

            if ((bool) child.getProperty ("maximized", false))
            {
                mod.setProperty ("maximized", true, nullptr);
                mod.setProperty ("rx", juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("rx", 0)), nullptr);
                mod.setProperty ("ry", juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("ry", 0)), nullptr);
                mod.setProperty ("rw", juce::jlimit (kMinModuleW, kMaxCoordAbs,   (int) child.getProperty ("rw", 320)), nullptr);
                mod.setProperty ("rh", juce::jlimit (kMinModuleH, kMaxCoordAbs,   (int) child.getProperty ("rh", 220)), nullptr);
            }

            const auto rawState = child.getChildWithName ("state");
            if (rawState.isValid())
            {
                auto cleanState = sanitizeModuleStateForShare (typeStr, rawState);
                if (cleanState.isValid())
                    mod.appendChild (cleanState, nullptr);
            }

            clean.appendChild (mod, nullptr);
            ++moduleCount;

            if (outModuleTypes != nullptr && ! outModuleTypes->contains (typeStr))
                outModuleTypes->add (typeStr);
            continue;
        }

        if (child.hasType ("Perler"))
        {
            const int curInputIdx = stickerInputIdx++;
            if (! includeStickers || stickerOutIdx >= Limits::kMaxStickers)
                continue;

            const auto origPath = child.getProperty ("path").toString();
            juce::Image img;
            if (stickerProvider != nullptr)
                img = stickerProvider (origPath, curInputIdx);

            if (! img.isValid() && origPath.isNotEmpty())
            {
                const juce::File f (origPath);
                if (f.existsAsFile() && f.getSize() <= Limits::kMaxTotalPackageBytes)
                    img = y2k::winwic::decodeFileSafe (f, 8192);
            }

            img = normalizeSoftwareImage (img, Limits::kMaxStickerDimension);
            if (! img.isValid())
                continue;

            const auto relPath = "stickers/sticker_" + juce::String (stickerOutIdx) + ".png";
            outStickers.push_back ({ relPath, img });

            int cellsW   = (int) child.getProperty ("cellsW", 32);
            int cellsH   = (int) child.getProperty ("cellsH", 32);
            int cellSize = (int) child.getProperty ("cellSize", 4);
            clampPerlerGridForSecurity (cellsW, cellsH, cellSize);

            juce::ValueTree p ("Perler");
            p.setProperty ("relPath",  relPath, nullptr);
            p.setProperty ("x",        juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("x", 0)), nullptr);
            p.setProperty ("y",        juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("y", 0)), nullptr);
            p.setProperty ("cellsW",   cellsW,   nullptr);
            p.setProperty ("cellsH",   cellsH,   nullptr);
            p.setProperty ("cellSize", cellSize, nullptr);
            if ((bool) child.getProperty ("perlerBeads", false))
                p.setProperty ("perlerBeads", true, nullptr);
            const double op = juce::jlimit (0.05, 1.0, (double) child.getProperty ("perlerOpacity", 1.0));
            if (std::abs (op - 1.0) > 1e-4)
                p.setProperty ("perlerOpacity", op, nullptr);

            clean.appendChild (p, nullptr);
            ++stickerOutIdx;
        }
    }

    return clean;
}

juce::ValueTree sanitizeFloatingTreeForShare (const juce::ValueTree& rawFloating,
                                              juce::StringArray* outModuleTypes)
{
    juce::ValueTree clean ("PBEQ_FloatingModules");
    if (! rawFloating.isValid() || ! rawFloating.hasType ("PBEQ_FloatingModules"))
        return clean;

    int count = 0;
    for (int i = 0; i < rawFloating.getNumChildren(); ++i)
    {
        if (count >= 12)
            break;

        const auto child = rawFloating.getChild (i);
        if (! child.hasType ("Module"))
            continue;

        const auto typeStr = child.getProperty ("type").toString().trim();
        if (! isKnownModuleTypeString (typeStr) || isVirtuPetModuleType (typeStr))
            continue;

        juce::ValueTree mod ("Module");
        mod.setProperty ("floating",     true, nullptr);
        mod.setProperty ("manualDetach", (bool) child.getProperty ("manualDetach", true), nullptr);
        mod.setProperty ("type",         typeStr, nullptr);
        mod.setProperty ("id",           "f" + juce::String (count + 1), nullptr);
        mod.setProperty ("x",            juce::jlimit (0, kMaxCoordAbs, (int) child.getProperty ("x", 0)), nullptr);
        mod.setProperty ("y",            juce::jlimit (0, kMaxCoordAbs, (int) child.getProperty ("y", 0)), nullptr);
        mod.setProperty ("w",            juce::jlimit (kMinModuleW, kMaxCoordAbs, (int) child.getProperty ("w", 320)), nullptr);
        mod.setProperty ("h",            juce::jlimit (kMinModuleH, kMaxCoordAbs, (int) child.getProperty ("h", 220)), nullptr);

        // Intentionally strip sx / sy absolute multi-monitor screen coordinates;
        // preserve width/height hints and optional normalized relScreenX/Y (0..1)
        // so floating modules respawn in the exact relative desktop corner on any display.
        const int sw = juce::jlimit (kMinModuleW, 2560, (int) child.getProperty ("sw", mod.getProperty ("w")));
        const int sh = juce::jlimit (kMinModuleH, 1600, (int) child.getProperty ("sh", mod.getProperty ("h")));
        mod.setProperty ("sw", sw, nullptr);
        mod.setProperty ("sh", sh, nullptr);

        if (child.hasProperty ("relScreenX") && child.hasProperty ("relScreenY"))
        {
            const double rx = juce::jlimit (0.0, 1.0, (double) child.getProperty ("relScreenX", 0.5));
            const double ry = juce::jlimit (0.0, 1.0, (double) child.getProperty ("relScreenY", 0.5));
            mod.setProperty ("relScreenX", rx, nullptr);
            mod.setProperty ("relScreenY", ry, nullptr);
        }

        const auto rawState = child.getChildWithName ("state");
        if (rawState.isValid())
        {
            auto cleanState = sanitizeModuleStateForShare (typeStr, rawState);
            if (cleanState.isValid())
                mod.appendChild (cleanState, nullptr);
        }

        clean.appendChild (mod, nullptr);
        ++count;

        if (outModuleTypes != nullptr && ! outModuleTypes->contains (typeStr))
            outModuleTypes->add (typeStr);
    }

    return clean;
}

std::pair<int, int> getMinModuleSizeForType (const juce::String& typeStr) noexcept
{
    if (typeStr == "spectrogram3d")                                     return { 128, 96  };
    if (typeStr == "milkdrop")                                          return { 160, 70  };
    if (typeStr == "recorder")                                          return { 160, 170 };
    if (typeStr == "virtuPet")                                          return { 128, 128 };
    if (typeStr == "spectrogram" || typeStr == "stereo_map"
        || typeStr == "vu_meter")                                       return { 96,  80  };
    if (typeStr == "system_monitor")                                    return { 96,  64  };
    if (typeStr == "track_card")                                        return { 260, 70  };
    if (typeStr == "utility")                                           return { 120, 96  };
    if (typeStr == "tempo_key")                                         return { 160, 96  };
    if (typeStr == "woven_scope")                                       return { 160, 64  };
    return { 64, 64 };
}

namespace
{
    // All panels that shared an edge in the source must still share one after scaling.
    // Reserve room for each following panel before snapping the current edge.
    struct LayoutAxis
    {
        struct Edge
        {
            std::vector<std::pair<int, int>> following;
            int remaining = 0, position = 0;
        };
        std::map<int, Edge> edges;
        std::map<int, int> canonical;

        int sharedEdge (int coord)
        {
            // Legacy packages round the two sides of a join separately (up to 2 px).
            // Collapse those seams before an 8 px snap can amplify them.
            auto it = edges.lower_bound (coord - 2);
            const int key = it != edges.end() && it->first <= coord + 2 ? it->first : coord;
            edges.try_emplace (key);
            canonical[coord] = key;
            return key;
        }

        LayoutAxis (const juce::ValueTree& layout, bool horizontal)
        {
            for (const auto& node : layout)
            {
                if (! node.hasType ("Module"))
                    continue;
                const int start = (int) node.getProperty (horizontal ? "x" : "y", 0);
                const int size = (int) node.getProperty (horizontal ? "w" : "h", horizontal ? 320 : 220);
                if (size <= 0 || size > kMaxCoordAbs || start < 0 || start > kMaxCoordAbs)
                    continue;
                const auto minimum = getMinModuleSizeForType (node.getProperty ("type").toString().trim());
                const int left = sharedEdge (start);
                const int right = sharedEdge (start + size);
                if (right > left)
                    edges.at (left).following.emplace_back (right, horizontal ? minimum.first : minimum.second);
            }

            int need = 0;
            for (auto it = edges.rbegin(); it != edges.rend(); ++it)
            {
                for (const auto& [end, minimum] : it->second.following)
                    need = juce::jmax (need, edges.at (end).remaining + minimum);
                it->second.remaining = need;
            }
        }

        int required() const { return edges.empty() ? 0 : edges.begin()->second.remaining; }

        void fit (int source, int target)
        {
            if (required() > target)
            {
                edges.clear(); // Fixed canvas too small. Fall back to individually bounded panels.
                return;
            }
            int previous = 0;
            for (auto& [coord, edge] : edges)
            {
                const auto desired = snap (coord, source, target);
                previous = edge.position = juce::jlimit (juce::jmax (previous, edge.position),
                                                        target - edge.remaining, desired);
                for (const auto& [end, minimum] : edge.following)
                    edges.at (end).position = juce::jmax (edges.at (end).position, previous + minimum);
            }
        }

        static int snap (int coord, int source, int target)
        {
            if (coord <= 2) return 0;
            if (coord >= source - 2) return target;
            return juce::jlimit (0, target, snapToGrid (juce::roundToInt ((double) coord * target / source), 0));
        }

        int map (int coord, int source, int target) const
        {
            const auto key = canonical.find (coord);
            const auto it = key != canonical.end() ? edges.find (key->second) : edges.end();
            return it != edges.end() ? it->second.position : snap (coord, source, target);
        }
    };
}

EffectiveCanvasInfo computeEffectiveReferenceCanvas (const juce::ValueTree& layoutTree,
                                                     int refW, int refH)
{
    EffectiveCanvasInfo info;
    info.effW = juce::jmax (240, refW);
    info.effH = juce::jmax (120, refH);

    if (! layoutTree.isValid())
        return info;

    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxR = 0;
    int maxB = 0;
    double areaSum = 0.0;
    int modCount = 0;

    int stickerMaxR = 0;
    int stickerMaxB = 0;

    for (int i = 0; i < layoutTree.getNumChildren(); ++i)
    {
        const auto node = layoutTree.getChild (i);
        if (node.hasType ("Module"))
        {
            const int x = juce::jmax (0, (int) node.getProperty ("x", 0));
            const int y = juce::jmax (0, (int) node.getProperty ("y", 0));
            const int w = juce::jmax (kMinModuleW, (int) node.getProperty ("w", 320));
            const int h = juce::jmax (kMinModuleH, (int) node.getProperty ("h", 220));
            minX = juce::jmin (minX, x);
            minY = juce::jmin (minY, y);
            maxR = juce::jmax (maxR, x + w);
            maxB = juce::jmax (maxB, y + h);
            areaSum += (double) w * (double) h;
            ++modCount;
        }
        else if (node.hasType ("Perler"))
        {
            const int px = juce::jmax (0, (int) node.getProperty ("x", 0));
            const int py = juce::jmax (0, (int) node.getProperty ("y", 0));
            int cw = (int) node.getProperty ("cellsW", 32);
            int ch = (int) node.getProperty ("cellsH", 32);
            int cs = (int) node.getProperty ("cellSize", 4);
            clampPerlerGridForSecurity (cw, ch, cs);
            stickerMaxR = juce::jmax (stickerMaxR, px + cw * cs);
            stickerMaxB = juce::jmax (stickerMaxB, py + ch * cs);
        }
    }

    info.moduleCount = modCount;
    if (modCount == 0)
        return info;

    const int bboxW = juce::jmax (1, maxR - minX);
    const int bboxH = juce::jmax (1, maxB - minY);
    const double fillRatio = areaSum / ((double) bboxW * (double) bboxH);

    // Conservative dense-grid trailing-whitespace trim:
    //   1) Anchored flush to top-left (minX <= 8, minY <= 8) and densely tiled (fillRatio >= 0.85).
    //   2) Tiny outer grid slack (<= 16px) is trimmed on either axis when no sticker sits in the slack.
    //   3) Larger single-axis trailing whitespace (e.g. Ableton Meter Classic: 2550x400 modules inside
    //      a 2550x543 window) is ONLY trimmed when modCount >= 2 AND the perpendicular axis spans
    //      >= 90% of the canvas — strictly preserving single-module or partial-quadrant layouts!
    const bool denseTopLeft = (minX <= 8 && minY <= 8 && fillRatio >= 0.85);
    const bool spansWidth   = (maxR >= (int) std::floor ((double) info.effW * 0.90));
    const bool spansHeight  = (maxB >= (int) std::floor ((double) info.effH * 0.90));

    int effW = info.effW;
    int effH = info.effH;

    if (denseTopLeft)
    {
        const int gapR = effW - maxR;
        if (gapR > 0 && maxR >= 240 && stickerMaxR <= maxR + 8)
        {
            if (gapR <= 16 || (modCount >= 2 && spansHeight))
            {
                info.trimmedRight = gapR;
                effW = maxR;
            }
        }

        const int gapB = effH - maxB;
        if (gapB > 0 && maxB >= 120 && stickerMaxB <= maxB + 8)
        {
            if (gapB <= 16 || (modCount >= 2 && spansWidth))
            {
                info.trimmedBottom = gapB;
                effH = maxB;
            }
        }
    }

    // Absorb minor 1..16px module overshoot (e.g. 528px module in 526px refCanvas)
    if (maxR > effW && maxR <= effW + 16)
        effW = maxR;
    if (maxB > effH && maxB <= effH + 16)
        effH = maxB;

    info.effW = juce::jmax (240, effW);
    info.effH = juce::jmax (120, effH);

    info.reqMinW = juce::jmax (240, LayoutAxis (layoutTree, true).required());
    info.reqMinH = juce::jmax (120, LayoutAxis (layoutTree, false).required());
    return info;
}

WindowMode inferWindowModeFromCanvas (bool isStickLayout,
                                      int effW, int effH,
                                      int targetWorkW, int targetWorkH,
                                      int chromeHeightPx) noexcept
{
    if (isStickLayout)
        return WindowMode::stick;

    const int safeW = juce::jmax (240, effW);
    const int safeH = juce::jmax (120, effH);
    const double ar = (double) safeW / (double) safeH;

    if (ar >= 2.85)
        return WindowMode::horizontalStrip;
    if (ar <= 0.45)
        return WindowMode::verticalStrip;

    const int maxCH = juce::jmax (120, targetWorkH - juce::jmax (0, chromeHeightPx));
    if ((safeW >= 1800 && safeH >= 850)
        || (targetWorkW > 0 && targetWorkH > 0
            && safeW >= (int) std::floor ((double) targetWorkW * 0.92)
            && safeH >= (int) std::floor ((double) maxCH * 0.85)))
    {
        return WindowMode::fullscreen;
    }

    return WindowMode::windowed;
}

AdaptiveWindowPlan planAdaptiveWindowGeometry (const PresetPackage& pkg,
                                               juce::Rectangle<int> targetWorkArea,
                                               int chromeHeightPx,
                                               bool isPluginHost,
                                               bool allowWindowResize)
{
    AdaptiveWindowPlan plan;
    const auto work = targetWorkArea.isEmpty()
                          ? juce::Rectangle<int> (0, 0, 1920, 1040)
                          : targetWorkArea;
    const int chromeH = pkg.chromeHidden ? 0 : juce::jmax (0, chromeHeightPx);
    const int workW   = juce::jmax (240, work.getWidth());
    const int workH   = juce::jmax (120, work.getHeight());
    const int maxCW   = juce::jmax (240, workW);
    const int maxCH   = juce::jmax (120, workH - chromeH);

    plan.effectiveCanvas = computeEffectiveReferenceCanvas (pkg.layoutTree, pkg.refCanvasW, pkg.refCanvasH);
    const int effW = plan.effectiveCanvas.effW;
    const int effH = plan.effectiveCanvas.effH;
    const double effAR = (double) effW / (double) juce::jmax (1, effH);

    // 1) Resolve form-factor mode (explicit metadata takes precedence; legacy v1 auto-infers)
    if (pkg.isStickLayout || pkg.windowMode == WindowMode::stick)
        plan.resolvedMode = WindowMode::stick;
    else if (pkg.windowMode != WindowMode::autoInfer)
        plan.resolvedMode = pkg.windowMode;
    else
        plan.resolvedMode = inferWindowModeFromCanvas (false, effW, effH, workW, workH, chromeH);

    // Resolve anchor (explicit metadata takes precedence; sensible defaults for legacy strips)
    if (pkg.windowMode != WindowMode::autoInfer)
    {
        plan.resolvedAnchor = pkg.windowAnchor;
    }
    else if (plan.resolvedMode == WindowMode::horizontalStrip)
    {
        plan.resolvedAnchor = WindowAnchor::bottom;
    }
    else if (plan.resolvedMode == WindowMode::verticalStrip)
    {
        plan.resolvedAnchor = WindowAnchor::right;
    }
    else
    {
        plan.resolvedAnchor = WindowAnchor::center;
    }

    if (! allowWindowResize)
    {
        plan.shouldResizeWindow   = false;
        plan.wantStick            = false;
        plan.wantPseudoFullScreen = false;
        plan.expectedCanvasW      = maxCW;
        plan.expectedCanvasH      = maxCH;
        return plan;
    }

    // 2) Plugin host mode (VST3/AU): never enter Stick or OS Fullscreen; keep safe DAW bounds
    if (isPluginHost)
    {
        constexpr int kPluginCapW = 2400;
        constexpr int kPluginCapH = 1400;
        const int capW = juce::jmax (320, juce::jmin (kPluginCapW, (int) std::floor ((double) workW * 0.88)));
        const int capH = juce::jmax (200, juce::jmin (kPluginCapH, (int) std::floor ((double) workH * 0.85)) - chromeH);

        int cw = effW;
        int ch = effH;
        const double fit = juce::jmin (1.0,
                                       (double) capW / (double) juce::jmax (1, cw),
                                       (double) capH / (double) juce::jmax (1, ch));
        cw = juce::jlimit (240, capW, snapToGrid ((int) std::round ((double) cw * fit), 240));
        ch = juce::jlimit (120, capH, snapToGrid ((int) std::round ((double) ch * fit), 120));

        plan.shouldResizeWindow   = true;
        plan.wantStick            = false;
        plan.wantPseudoFullScreen = false;
        plan.expectedCanvasW      = cw;
        plan.expectedCanvasH      = ch;
        plan.targetWindowRect     = { work.getX(), work.getY(), cw, ch + chromeH };
        return plan;
    }

    // 3) Stick mode (Windows AppBar dock)
    if (plan.resolvedMode == WindowMode::stick)
    {
        const int edge = juce::jlimit (0, 3, pkg.stickEdge);
        const bool vertical = (edge == 2 || edge == 3);
        int thick = pkg.stickThickness;
        if (thick <= 0)
            thick = vertical ? effW : (effH + chromeH);

        // Gently scale Stick thickness if author's screen workArea was recorded and differs greatly
        if (pkg.refWorkW > 0 && pkg.refWorkH > 0)
        {
            const int refAxis  = vertical ? pkg.refWorkW : pkg.refWorkH;
            const int workAxis = vertical ? workW        : workH;
            const double ratio = juce::jlimit (0.70, 1.25, (double) workAxis / (double) juce::jmax (1, refAxis));
            if (std::abs (ratio - 1.0) > 0.12)
                thick = snapToGrid ((int) std::round ((double) thick * ratio), vertical ? 240 : 120);
        }

        const int maxThick = vertical ? juce::jmax (240, juce::jmin (960, (int) std::floor ((double) workW * 0.60)))
                                      : juce::jmax (120, juce::jmin (900, (int) std::floor ((double) workH * 0.65)));
        const int minThick = vertical ? 240 : 120;
        const auto minimum = vertical ? plan.effectiveCanvas.reqMinW : plan.effectiveCanvas.reqMinH + chromeH;
        thick = juce::jlimit (minThick, maxThick, juce::jmax (minimum, thick));

        plan.shouldResizeWindow = true;
        plan.wantStick          = true;
        plan.stickEdge          = edge;
        plan.stickThickness     = thick;
        plan.expectedCanvasW    = vertical ? thick : workW;
        plan.expectedCanvasH    = vertical ? (workH - chromeH) : juce::jmax (120, thick - chromeH);
        return plan;
    }

    // 4) Non-Stick Standalone window sizing
    int cw = effW;
    int ch = effH;
    const double workAR = (double) maxCW / (double) juce::jmax (1, maxCH);

    if (plan.resolvedMode == WindowMode::fullscreen)
    {
        constexpr double kMaxFullscreenStretch = 1.65;
        const double ratioDiff = juce::jmax (workAR / effAR, effAR / workAR);
        if (ratioDiff <= kMaxFullscreenStretch)
        {
            // Covers 4:3 <-> 16:10 <-> 16:9 <-> 21:9 seamlessly: true full workArea!
            plan.shouldResizeWindow   = true;
            plan.wantPseudoFullScreen = true;
            plan.expectedCanvasW      = maxCW;
            plan.expectedCanvasH      = maxCH;
            plan.targetWindowRect     = work;
            return plan;
        }

        // Extreme aspect mismatch (32:9 super-ultrawide or 9:16 portrait): cap stretch & center
        plan.aspectClamped = true;
        if (workAR > effAR)
        {
            ch = maxCH;
            cw = juce::jlimit (240, maxCW, snapToGrid ((int) std::round ((double) ch * effAR * kMaxFullscreenStretch), 240));
        }
        else
        {
            cw = maxCW;
            ch = juce::jlimit (120, maxCH, snapToGrid ((int) std::round ((double) cw / (effAR / kMaxFullscreenStretch)), 120));
        }
        plan.resolvedAnchor = WindowAnchor::center;
    }
    else if (plan.resolvedMode == WindowMode::horizontalStrip)
    {
        // Cap comfortable strip height so ultra-wide 32:9 screens never inflate a 2-row DAW bar into fullscreen
        double capFrac = (effAR >= 5.0) ? 0.50 : 0.72;
        if (pkg.refWorkH > 0)
        {
            const double authorFrac = juce::jlimit (0.14, 0.72, (double) (effH + chromeH) / (double) pkg.refWorkH);
            capFrac = juce::jlimit (0.20, 0.75, authorFrac * 1.25);
        }
        const int capH = juce::jmax (120, juce::jmin (maxCH, (int) std::floor ((double) maxCH * capFrac)));
        const int floorH = juce::jmin (plan.effectiveCanvas.reqMinH, capH);

        cw = maxCW;
        const double idealH = (double) cw / effAR;
        if (idealH <= (double) capH)
        {
            ch = juce::jlimit (floorH, capH, snapToGrid ((int) std::round (idealH), 120));
        }
        else
        {
            // Target monitor is dramatically wider than author's (e.g. 32:9 5120px)
            ch = juce::jlimit (floorH, maxCH, snapToGrid (capH, 120));
            const double maxAllowedW = (double) ch * effAR * 1.45;
            if ((double) cw > maxAllowedW)
            {
                cw = juce::jlimit (240, maxCW, snapToGrid ((int) std::round (maxAllowedW), 240));
                plan.aspectClamped = true;
            }
        }
        cw = juce::jmin (maxCW, cw);
        ch = juce::jmin (maxCH, ch);
    }
    else if (plan.resolvedMode == WindowMode::verticalStrip)
    {
        double capFrac = (effAR <= 0.30) ? 0.35 : 0.52;
        if (pkg.refWorkW > 0)
        {
            const double authorFrac = juce::jlimit (0.14, 0.55, (double) effW / (double) pkg.refWorkW);
            capFrac = juce::jlimit (0.18, 0.60, authorFrac * 1.25);
        }
        const int capW = juce::jmax (240, juce::jmin (maxCW, (int) std::floor ((double) maxCW * capFrac)));
        const int floorW = juce::jmin (plan.effectiveCanvas.reqMinW, capW);

        ch = maxCH;
        const double idealW = (double) ch * effAR;
        if (idealW <= (double) capW)
        {
            cw = juce::jlimit (floorW, capW, snapToGrid ((int) std::round (idealW), 240));
        }
        else
        {
            cw = juce::jlimit (floorW, maxCW, snapToGrid (capW, 240));
            const double maxAllowedH = (double) cw / (effAR / 1.45);
            if ((double) ch > maxAllowedH)
            {
                ch = juce::jlimit (120, maxCH, snapToGrid ((int) std::round (maxAllowedH), 120));
                plan.aspectClamped = true;
            }
        }
        cw = juce::jmin (maxCW, cw);
        ch = juce::jmin (maxCH, ch);
    }
    else // WindowMode::windowed
    {
        double scale = 1.0;
        if (pkg.refWorkW > 0 && pkg.refWorkH > 0)
        {
            const double sx = (double) workW / (double) pkg.refWorkW;
            const double sy = (double) workH / (double) pkg.refWorkH;
            scale = juce::jlimit (0.55, 1.35, juce::jmin (sx, sy));
        }
        const double rawW = (double) effW * scale;
        const double rawH = (double) effH * scale;
        const double fit  = juce::jmin (1.0,
                                        ((double) maxCW * 0.90) / juce::jmax (1.0, rawW),
                                        ((double) maxCH * 0.90) / juce::jmax (1.0, rawH));
        cw = juce::jlimit (240, maxCW, snapToGrid ((int) std::round (rawW * fit), 240));
        ch = juce::jlimit (120, maxCH, snapToGrid ((int) std::round (rawH * fit), 120));
    }

    cw = juce::jmin (maxCW, juce::jmax (cw, plan.effectiveCanvas.reqMinW));
    ch = juce::jmin (maxCH, juce::jmax (ch, plan.effectiveCanvas.reqMinH));
    const int winW = juce::jmin (workW, cw);
    const int winH = juce::jmin (workH, ch + chromeH);

    int wx = work.getX() + (workW - winW) / 2;
    int wy = work.getY() + (workH - winH) / 2;
    switch (plan.resolvedAnchor)
    {
        case WindowAnchor::top:    wy = work.getY(); break;
        case WindowAnchor::bottom: wy = work.getBottom() - winH; break;
        case WindowAnchor::left:   wx = work.getX(); break;
        case WindowAnchor::right:  wx = work.getRight() - winW; break;
        case WindowAnchor::center:
        default:                   break;
    }

    plan.shouldResizeWindow = true;
    plan.expectedCanvasW    = juce::jmax (240, winW);
    plan.expectedCanvasH    = juce::jmax (120, winH - chromeH);
    plan.targetWindowRect   = { wx, wy, winW, winH };
    return plan;
}

juce::ValueTree scaleLayoutTreeToCanvas (const juce::ValueTree& layoutTree,
                                         int refW, int refH,
                                         int targetW, int targetH)
{
    if (! layoutTree.isValid())
        return {};

    juce::ValueTree out = layoutTree.createCopy();
    if (refW <= 0 || refH <= 0 || targetW <= 0 || targetH <= 0)
        return out;

    // 1) Resolve effective reference canvas (conservatively trims accidental single-axis empty tails
    //    on dense top-left tiled presets while preserving intentional whitespace and stickers).
    const auto eff = computeEffectiveReferenceCanvas (out, refW, refH);
    const int effW = eff.effW;
    const int effH = eff.effH;

    const double sx = (double) targetW / (double) effW;
    const double sy = (double) targetH / (double) effH;
    const bool   needsScale = (std::abs (targetW - effW) > 2 || std::abs (targetH - effH) > 2);

    LayoutAxis columns (out, true), rows (out, false);
    if (needsScale)
    {
        columns.fit (effW, targetW);
        rows.fit (effH, targetH);
    }

    auto mapRect = [&] (const juce::String& typeStr,
                        int x, int y, int w, int h,
                        int& ox, int& oy, int& ow, int& oh)
    {
        const auto [minW, minH] = getMinModuleSizeForType (typeStr);
        const int safeMinW = juce::jmin (minW, juce::jmax (kMinModuleW, targetW));
        const int safeMinH = juce::jmin (minH, juce::jmax (kMinModuleH, targetH));

        if (needsScale)
        {
            const int x0 = columns.map (x,     effW, targetW);
            const int x1 = columns.map (x + w, effW, targetW);
            const int y0 = rows.map (y,        effH, targetH);
            const int y1 = rows.map (y + h,    effH, targetH);

            ow = juce::jlimit (safeMinW, juce::jmax (safeMinW, targetW), x1 - x0);
            oh = juce::jlimit (safeMinH, juce::jmax (safeMinH, targetH), y1 - y0);
            ox = juce::jlimit (0, juce::jmax (0, targetW - ow), x0);
            oy = juce::jlimit (0, juce::jmax (0, targetH - oh), y0);
        }
        else
        {
            ox = juce::jmax (0, x);
            oy = juce::jmax (0, y);
            ow = juce::jlimit (safeMinW, juce::jmax (safeMinW, targetW), w);
            oh = juce::jlimit (safeMinH, juce::jmax (safeMinH, targetH), h);
            ox = juce::jlimit (0, juce::jmax (0, targetW - ow), ox);
            oy = juce::jlimit (0, juce::jmax (0, targetH - oh), oy);
        }
    };

    for (int i = 0; i < out.getNumChildren(); ++i)
    {
        auto node = out.getChild (i);
        if (node.hasType ("Module"))
        {
            const auto typeStr = node.getProperty ("type").toString().trim();
            int ox = 0, oy = 0, ow = 320, oh = 220;
            mapRect (typeStr,
                     (int) node.getProperty ("x", 0),
                     (int) node.getProperty ("y", 0),
                     (int) node.getProperty ("w", 320),
                     (int) node.getProperty ("h", 220),
                     ox, oy, ow, oh);
            node.setProperty ("x", ox, nullptr);
            node.setProperty ("y", oy, nullptr);
            node.setProperty ("w", ow, nullptr);
            node.setProperty ("h", oh, nullptr);

            if ((bool) node.getProperty ("maximized", false))
            {
                int rx = 0, ry = 0, rw = 320, rh = 220;
                mapRect (typeStr,
                         (int) node.getProperty ("rx", ox),
                         (int) node.getProperty ("ry", oy),
                         (int) node.getProperty ("rw", ow),
                         (int) node.getProperty ("rh", oh),
                         rx, ry, rw, rh);
                node.setProperty ("rx", rx, nullptr);
                node.setProperty ("ry", ry, nullptr);
                node.setProperty ("rw", rw, nullptr);
                node.setProperty ("rh", rh, nullptr);
            }
        }
        else if (node.hasType ("Perler"))
        {
            const int px = (int) node.getProperty ("x", 0);
            const int py = (int) node.getProperty ("y", 0);
            int cw = (int) node.getProperty ("cellsW", 32);
            int ch = (int) node.getProperty ("cellsH", 32);
            int cs = (int) node.getProperty ("cellSize", 4);
            clampPerlerGridForSecurity (cw, ch, cs);

            if (needsScale)
            {
                const int origPxW = cw * cs;
                const int origPxH = ch * cs;

                // Uniform scale preserves sticker aspect ratio so imported art/logos never stretch
                const double uniScale = juce::jmin (sx, sy);
                int newCw = juce::jmax (1, (int) std::round ((double) cw * uniScale));
                int newCh = juce::jmax (1, (int) std::round ((double) ch * uniScale));

                if (newCw * cs > targetW || newCh * cs > targetH)
                {
                    const double fit = juce::jmin ((double) juce::jmax (cs, targetW) / (double) juce::jmax (1, newCw * cs),
                                                   (double) juce::jmax (cs, targetH) / (double) juce::jmax (1, newCh * cs));
                    newCw = juce::jmax (1, (int) std::floor ((double) newCw * fit));
                    newCh = juce::jmax (1, (int) std::floor ((double) newCh * fit));
                }
                clampPerlerGridForSecurity (newCw, newCh, cs);

                const int newPxW = newCw * cs;
                const int newPxH = newCh * cs;
                const double mappedCenterX = ((double) px + (double) origPxW * 0.5) * sx;
                const double mappedCenterY = ((double) py + (double) origPxH * 0.5) * sy;
                const int rawX = snapToGrid ((int) std::round (mappedCenterX - (double) newPxW * 0.5), 0);
                const int rawY = snapToGrid ((int) std::round (mappedCenterY - (double) newPxH * 0.5), 0);

                node.setProperty ("x",        juce::jlimit (0, juce::jmax (0, targetW - newPxW), rawX), nullptr);
                node.setProperty ("y",        juce::jlimit (0, juce::jmax (0, targetH - newPxH), rawY), nullptr);
                node.setProperty ("cellsW",   newCw, nullptr);
                node.setProperty ("cellsH",   newCh, nullptr);
                node.setProperty ("cellSize", cs,    nullptr);
            }
            else
            {
                const int nx = juce::jlimit (0, juce::jmax (0, targetW - 16), px);
                const int ny = juce::jlimit (0, juce::jmax (0, targetH - 16), py);
                node.setProperty ("x",        nx, nullptr);
                node.setProperty ("y",        ny, nullptr);
                node.setProperty ("cellsW",   cw, nullptr);
                node.setProperty ("cellsH",   ch, nullptr);
                node.setProperty ("cellSize", cs, nullptr);
            }
        }
    }

    return out;
}

juce::ValueTree resolvePackageStickersForApply (const juce::ValueTree& sanitizedLayout,
                                                const juce::File& packageRoot)
{
    if (! sanitizedLayout.isValid())
        return {};

    juce::ValueTree out = sanitizedLayout.createCopy();
    if (! packageRoot.isDirectory())
    {
        for (int i = out.getNumChildren(); --i >= 0;)
            if (out.getChild (i).hasType ("Perler"))
                out.removeChild (i, nullptr);
        return out;
    }

    for (int i = out.getNumChildren(); --i >= 0;)
    {
        auto node = out.getChild (i);
        if (! node.hasType ("Perler"))
            continue;

        const auto relPath = node.getProperty ("relPath").toString();
        if (! isSafeRelativeStickerPath (relPath))
        {
            out.removeChild (i, nullptr);
            continue;
        }

        const auto fullFile = packageRoot.getChildFile (relPath);
        if (! fullFile.existsAsFile()
            || ! fullFile.isAChildOf (packageRoot)
            || fullFile.isSymbolicLink()
            || fullFile.getSize() <= 0
            || fullFile.getSize() > Limits::kMaxStickerFileBytes)
        {
            out.removeChild (i, nullptr);
            continue;
        }

        // Verify image header/dimensions before handing path to workspace
        auto decoded = y2k::winwic::decodeFileSafe (fullFile, Limits::kMaxStickerDimension);
        if (! decoded.isValid()
            || decoded.getWidth() <= 0 || decoded.getHeight() <= 0
            || decoded.getWidth() > Limits::kMaxStickerDimension
            || decoded.getHeight() > Limits::kMaxStickerDimension)
        {
            out.removeChild (i, nullptr);
            continue;
        }

        node.setProperty ("path", fullFile.getFullPathName(), nullptr);
    }

    return out;
}

juce::ValueTree resolvePackageWinampSkinsForApply (
    const juce::ValueTree& sanitizedTree,
    const juce::File& packageRoot,
    const std::function<juce::File (const juce::String& dlcFileName)>& dlcSkinResolver)
{
    if (! sanitizedTree.isValid())
        return {};

    juce::ValueTree out = sanitizedTree.createCopy();
    for (int i = 0; i < out.getNumChildren(); ++i)
    {
        auto mod = out.getChild (i);
        if (! mod.hasType ("Module"))
            continue;
        if (! isWinampModuleType (mod.getProperty ("type").toString().trim()))
            continue;

        auto state = mod.getChildWithName ("state");
        if (! state.isValid())
        {
            state = juce::ValueTree ("state");
            mod.appendChild (state, nullptr);
        }

        const auto relSkin = state.getProperty ("workshopSkinRelPath").toString().trim();
        const auto dlcSkin = state.getProperty ("supporterDlcSkin").toString().trim();
        state.removeProperty ("workshopSkinRelPath", nullptr);
        state.removeProperty ("supporterDlcSkin", nullptr);

        juce::String resolvedSkinPath;
        if (relSkin.isNotEmpty() && isSafeRelativeSkinPath (relSkin) && packageRoot.isDirectory())
        {
            const auto fullFile = packageRoot.getChildFile (relSkin);
            if (fullFile.existsAsFile()
                && fullFile.isAChildOf (packageRoot)
                && ! fullFile.isSymbolicLink()
                && isValidWinampSkinArchiveFile (fullFile))
            {
                resolvedSkinPath = fullFile.getFullPathName();
            }
        }
        else if (dlcSkin.isNotEmpty() && isSafeDlcSkinFileName (dlcSkin) && dlcSkinResolver != nullptr)
        {
            const auto dlcFile = dlcSkinResolver (dlcSkin);
            if (dlcFile.existsAsFile() && ! dlcFile.isSymbolicLink())
                resolvedSkinPath = dlcFile.getFullPathName();
        }

        // Always write skinPath (empty = built-in vector default) so subscriber sees
        // the exact intended skin while tracks remain absent (playlist untouched).
        state.setProperty ("skinPath", resolvedSkinPath, nullptr);
    }

    return out;
}

juce::ValueTree resolveFloatingTreeForDisplays (const juce::ValueTree& floatingTree,
                                                const juce::Array<juce::Rectangle<int>>& displayUserAreas,
                                                const juce::Array<juce::Rectangle<int>>& displayTotalAreas,
                                                juce::Rectangle<int> fallbackArea)
{
    if (! floatingTree.isValid())
        return {};

    juce::ValueTree out = floatingTree.createCopy();
    const auto area = fallbackArea.isEmpty()
                          ? juce::Rectangle<int> (0, 0, 1280, 720)
                          : fallbackArea;

    auto getTotalForIdx = [&] (int idx) -> juce::Rectangle<int>
    {
        if (idx >= 0 && idx < displayTotalAreas.size() && ! displayTotalAreas[idx].isEmpty())
            return displayTotalAreas[idx];
        if (idx >= 0 && idx < displayUserAreas.size() && ! displayUserAreas[idx].isEmpty())
            return displayUserAreas[idx];
        return area;
    };

    auto getUserForIdx = [&] (int idx) -> juce::Rectangle<int>
    {
        if (idx >= 0 && idx < displayUserAreas.size() && ! displayUserAreas[idx].isEmpty())
            return displayUserAreas[idx];
        return getTotalForIdx (idx);
    };

    const int numDisplays = juce::jmax (displayUserAreas.size(), displayTotalAreas.size());

    int fallbackIdx = 0;
    for (int i = 0; i < out.getNumChildren(); ++i)
    {
        auto mod = out.getChild (i);
        if (! mod.hasType ("Module"))
            continue;

        const int rawW = (int) mod.getProperty ("sw", mod.getProperty ("w", 320));
        const int rawH = (int) mod.getProperty ("sh", mod.getProperty ("h", 220));

        if (mod.hasProperty ("relScreenX") && mod.hasProperty ("relScreenY"))
        {
            const int sw         = juce::jlimit (kMinModuleW, juce::jmax (kMinModuleW, area.getWidth()),  rawW);
            const int sh         = juce::jlimit (kMinModuleH, juce::jmax (kMinModuleH, area.getHeight()), rawH);
            const int maxOffsetX = juce::jmax (0, area.getWidth()  - sw);
            const int maxOffsetY = juce::jmax (0, area.getHeight() - sh);
            const double rx = juce::jlimit (0.0, 1.0, (double) mod.getProperty ("relScreenX", 0.5));
            const double ry = juce::jlimit (0.0, 1.0, (double) mod.getProperty ("relScreenY", 0.5));
            const int sx = area.getX() + (int) std::round (rx * (double) maxOffsetX);
            const int sy = area.getY() + (int) std::round (ry * (double) maxOffsetY);

            mod.removeProperty ("relScreenX", nullptr);
            mod.removeProperty ("relScreenY", nullptr);
            mod.setProperty ("sx", juce::jlimit (area.getX(), area.getX() + maxOffsetX, sx), nullptr);
            mod.setProperty ("sy", juce::jlimit (area.getY(), area.getY() + maxOffsetY, sy), nullptr);
            mod.setProperty ("sw", sw, nullptr);
            mod.setProperty ("sh", sh, nullptr);
            ++fallbackIdx;
            continue;
        }

        const bool hasSavedAbs = mod.hasProperty ("sx") && mod.hasProperty ("sy");
        const int  savedSx     = hasSavedAbs ? (int) mod.getProperty ("sx", 0) : 0;
        const int  savedSy     = hasSavedAbs ? (int) mod.getProperty ("sy", 0) : 0;
        const bool validSavedAbs = hasSavedAbs
                                && savedSx > -16000 && savedSy > -16000
                                && savedSx <  32768 && savedSy <  32768;

        if (validSavedAbs)
        {
            const int desiredW = juce::jmax (kMinModuleW, rawW);
            const int desiredH = juce::jmax (kMinModuleH, rawH);
            const juce::Rectangle<int> savedRect (savedSx, savedSy, desiredW, desiredH);

            int bestIdx  = -1;
            juce::int64 bestInterArea = 0;
            for (int d = 0; d < numDisplays; ++d)
            {
                const auto tot = getTotalForIdx (d);
                if (tot.isEmpty()) continue;
                const auto inter = tot.getIntersection (savedRect);
                const juce::int64 a = (juce::int64) inter.getWidth() * (juce::int64) inter.getHeight();
                if (a > bestInterArea)
                {
                    bestInterArea = a;
                    bestIdx       = d;
                }
            }

            if (bestIdx >= 0)
            {
                const auto tot = getTotalForIdx (bestIdx);
                const auto ua  = getUserForIdx (bestIdx);
                const int sw   = juce::jlimit (kMinModuleW, juce::jmax (kMinModuleW, tot.getWidth()),  desiredW);
                const int sh   = juce::jlimit (kMinModuleH, juce::jmax (kMinModuleH, tot.getHeight()), desiredH);
                const juce::Rectangle<int> candidate (savedSx, savedSy, sw, sh);
                const auto inter = tot.getIntersection (candidate);

                const int minVisibleW = juce::jmin (64, sw);
                const int minVisibleH = juce::jmin (32, sh);
                const bool titlebarReachable = (savedSy >= tot.getY())
                                            && (savedSy <= tot.getBottom() - juce::jmin (24, sh));

                int finalX = savedSx;
                int finalY = savedSy;
                if (inter.getWidth() < minVisibleW || inter.getHeight() < minVisibleH || ! titlebarReachable)
                {
                    const int maxX = juce::jmax (ua.getX(), ua.getRight()  - sw);
                    const int maxY = juce::jmax (ua.getY(), ua.getBottom() - sh);
                    finalX = juce::jlimit (ua.getX(), maxX, savedSx);
                    finalY = juce::jlimit (ua.getY(), maxY, savedSy);
                }

                mod.removeProperty ("relScreenX", nullptr);
                mod.removeProperty ("relScreenY", nullptr);
                mod.setProperty ("sx", finalX, nullptr);
                mod.setProperty ("sy", finalY, nullptr);
                mod.setProperty ("sw", sw, nullptr);
                mod.setProperty ("sh", sh, nullptr);
                ++fallbackIdx;
                continue;
            }

            // Saved coordinates fell completely outside all connected monitors (e.g. unplugged monitor):
            // clamp cleanly onto the nearest connected display's userArea.
            juce::Rectangle<int> nearestUa = area;
            if (numDisplays > 0)
            {
                const auto centre = savedRect.getCentre();
                juce::int64 bestDist = (juce::int64) 1 << 62;
                for (int d = 0; d < numDisplays; ++d)
                {
                    const auto ua = getUserForIdx (d);
                    if (ua.isEmpty()) continue;
                    const juce::Point<int> nearest (juce::jlimit (ua.getX(), ua.getRight(),  centre.x),
                                                    juce::jlimit (ua.getY(), ua.getBottom(), centre.y));
                    const juce::int64 dx = (juce::int64) nearest.x - (juce::int64) centre.x;
                    const juce::int64 dy = (juce::int64) nearest.y - (juce::int64) centre.y;
                    const juce::int64 dist = dx * dx + dy * dy;
                    if (dist < bestDist)
                    {
                        bestDist  = dist;
                        nearestUa = ua;
                    }
                }
            }

            const int sw   = juce::jlimit (kMinModuleW, juce::jmax (kMinModuleW, nearestUa.getWidth()),  desiredW);
            const int sh   = juce::jlimit (kMinModuleH, juce::jmax (kMinModuleH, nearestUa.getHeight()), desiredH);
            const int maxX = juce::jmax (nearestUa.getX(), nearestUa.getRight()  - sw);
            const int maxY = juce::jmax (nearestUa.getY(), nearestUa.getBottom() - sh);

            mod.removeProperty ("relScreenX", nullptr);
            mod.removeProperty ("relScreenY", nullptr);
            mod.setProperty ("sx", juce::jlimit (nearestUa.getX(), maxX, savedSx), nullptr);
            mod.setProperty ("sy", juce::jlimit (nearestUa.getY(), maxY, savedSy), nullptr);
            mod.setProperty ("sw", sw, nullptr);
            mod.setProperty ("sh", sh, nullptr);
            ++fallbackIdx;
            continue;
        }

        const int sw         = juce::jlimit (kMinModuleW, juce::jmax (kMinModuleW, area.getWidth()),  rawW);
        const int sh         = juce::jlimit (kMinModuleH, juce::jmax (kMinModuleH, area.getHeight()), rawH);
        const int maxOffsetX = juce::jmax (0, area.getWidth()  - sw);
        const int maxOffsetY = juce::jmax (0, area.getHeight() - sh);
        const int step = 44 * fallbackIdx;
        const int sx = area.getX() + juce::jmin (maxOffsetX, 48 + (step % juce::jmax (1, maxOffsetX + 1)));
        const int sy = area.getY() + juce::jmin (maxOffsetY, 48 + (step % juce::jmax (1, maxOffsetY + 1)));
        ++fallbackIdx;

        mod.removeProperty ("relScreenX", nullptr);
        mod.removeProperty ("relScreenY", nullptr);
        mod.setProperty ("sx", juce::jlimit (area.getX(), area.getX() + maxOffsetX, sx), nullptr);
        mod.setProperty ("sy", juce::jlimit (area.getY(), area.getY() + maxOffsetY, sy), nullptr);
        mod.setProperty ("sw", sw, nullptr);
        mod.setProperty ("sh", sh, nullptr);
    }

    return out;
}

juce::ValueTree resolveFloatingTreeForDisplay (const juce::ValueTree& sanitizedFloating,
                                               juce::Rectangle<int> targetDisplayUserArea)
{
    const auto area = targetDisplayUserArea.isEmpty()
                          ? juce::Rectangle<int> (0, 0, 1280, 720)
                          : targetDisplayUserArea;
    juce::Array<juce::Rectangle<int>> areas;
    areas.add (area);
    return resolveFloatingTreeForDisplays (sanitizedFloating, areas, areas, area);
}

juce::String buildManifestJson (const PresetPackage& pkg)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("schemaVersion", pkg.schemaVersion);
    obj->setProperty ("kind",          presetKindToSlug (pkg.kind));
    obj->setProperty ("kindTag",       presetKindToTag (pkg.kind));
    obj->setProperty ("title",         pkg.title.substring (0, Limits::kMaxTitleLength));
    obj->setProperty ("appVersion",    pkg.appVersion);
    obj->setProperty ("refCanvasW",        pkg.refCanvasW);
    obj->setProperty ("refCanvasH",        pkg.refCanvasH);
    if (pkg.refWorkW > 0 && pkg.refWorkH > 0)
    {
        obj->setProperty ("refWorkW",      pkg.refWorkW);
        obj->setProperty ("refWorkH",      pkg.refWorkH);
    }
    const auto modeSlug = windowModeToSlug (pkg.windowMode);
    if (modeSlug.isNotEmpty())
        obj->setProperty ("windowMode",    modeSlug);
    if (pkg.windowMode != WindowMode::autoInfer)
        obj->setProperty ("windowAnchor",  windowAnchorToSlug (pkg.windowAnchor));
    obj->setProperty ("isStickLayout",     pkg.isStickLayout);
    obj->setProperty ("stickEdge",         pkg.stickEdge);
    obj->setProperty ("stickThickness",    pkg.stickThickness);
    obj->setProperty ("chromeHidden",      pkg.chromeHidden);
    obj->setProperty ("stickerCount",      (int) pkg.stickers.size());
    obj->setProperty ("winampSkinCount",   (int) pkg.winampSkins.size());
    obj->setProperty ("hasMilkdropPreset", isSafeMilkdropPresetFileName (pkg.milkdrop.presetFileName));

    int moduleCount   = 0;
    int floatingCount = 0;
    if (pkg.layoutTree.isValid())
    {
        for (int i = 0; i < pkg.layoutTree.getNumChildren(); ++i)
            if (pkg.layoutTree.getChild (i).hasType ("Module"))
                ++moduleCount;
    }
    if (pkg.floatingTree.isValid())
    {
        for (int i = 0; i < pkg.floatingTree.getNumChildren(); ++i)
            if (pkg.floatingTree.getChild (i).hasType ("Module"))
            {
                ++moduleCount;
                ++floatingCount;
            }
    }
    obj->setProperty ("moduleCount",   moduleCount);
    obj->setProperty ("floatingCount", floatingCount);

    juce::Array<juce::var> mods;
    for (const auto& m : pkg.moduleTypes)
        mods.add (m);
    obj->setProperty ("moduleTypes", mods);

    if (pkg.theme.present)
    {
        obj->setProperty ("themeName",   pkg.theme.themeName.substring (0, 64));
        obj->setProperty ("paletteCode", pkg.theme.shareCode);
        obj->setProperty ("skinId",      pkg.theme.skinId);
        if (pkg.theme.backdropHint.isNotEmpty())
            obj->setProperty ("backdropHint", pkg.theme.backdropHint);
    }

    return juce::JSON::toString (juce::var (obj), false);
}

juce::String buildPayloadXml (const PresetPackage& pkg)
{
    juce::XmlElement root ("Y2K_WorkshopPreset");
    root.setAttribute ("version",       pkg.schemaVersion);
    root.setAttribute ("kind",          presetKindToSlug (pkg.kind));
    root.setAttribute ("title",         pkg.title.substring (0, Limits::kMaxTitleLength));
    root.setAttribute ("appVersion",    pkg.appVersion);
    root.setAttribute ("refCanvasW",    pkg.refCanvasW);
    root.setAttribute ("refCanvasH",    pkg.refCanvasH);
    if (pkg.refWorkW > 0 && pkg.refWorkH > 0)
    {
        root.setAttribute ("refWorkW",  pkg.refWorkW);
        root.setAttribute ("refWorkH",  pkg.refWorkH);
    }
    const auto modeSlug = windowModeToSlug (pkg.windowMode);
    if (modeSlug.isNotEmpty())
        root.setAttribute ("windowMode", modeSlug);
    if (pkg.windowMode != WindowMode::autoInfer)
        root.setAttribute ("windowAnchor", windowAnchorToSlug (pkg.windowAnchor));
    root.setAttribute ("isStickLayout", pkg.isStickLayout ? 1 : 0);
    root.setAttribute ("stickEdge",     pkg.stickEdge);
    if (pkg.stickThickness > 0)
        root.setAttribute ("stickThickness", pkg.stickThickness);
    root.setAttribute ("chromeHidden",  pkg.chromeHidden ? 1 : 0);

    if (pkg.kind != PresetKind::paletteOnly)
    {
        if (pkg.layoutTree.isValid())
        {
            if (auto layoutXml = pkg.layoutTree.createXml())
                root.addChildElement (layoutXml.release());
        }
        if (pkg.floatingTree.isValid() && pkg.floatingTree.getNumChildren() > 0)
        {
            if (auto floatXml = pkg.floatingTree.createXml())
                root.addChildElement (floatXml.release());
        }
    }

    if (pkg.theme.present && pkg.kind != PresetKind::layoutOnly)
    {
        auto* t = root.createNewChildElement ("Theme");
        t->setAttribute ("isCustom",           pkg.theme.isCustom ? 1 : 0);
        t->setAttribute ("themeId",            pkg.theme.themeId);
        t->setAttribute ("themeName",          pkg.theme.themeName.substring (0, 64));
        t->setAttribute ("shareCode",          pkg.theme.shareCode);
        t->setAttribute ("skinId",             pkg.theme.skinId);
        if (pkg.theme.usesSkinVariant() && (pkg.theme.skinVariant == 0 || pkg.theme.skinVariant == 1))
            t->setAttribute ("skinVariant", pkg.theme.skinVariant);
        if (pkg.theme.followThemeIcon == 0 || pkg.theme.followThemeIcon == 1)
            t->setAttribute ("followThemeIcon", pkg.theme.followThemeIcon);
        t->setAttribute ("includeSkin",        pkg.theme.includeSkin ? 1 : 0);
        t->setAttribute ("transparentOpacity", (double) pkg.theme.transparentOpacity);
        t->setAttribute ("decorActive",        pkg.theme.decorActive ? 1 : 0);
        t->setAttribute ("presetPattern",      pkg.theme.presetPattern);
        t->setAttribute ("presetIcon",         pkg.theme.presetIcon);
        if (pkg.theme.backdropHint.isNotEmpty())
            t->setAttribute ("backdropHint",   pkg.theme.backdropHint);
        if (pkg.theme.backdropVisMask >= 0 && pkg.theme.backdropVisMask <= 63)
            t->setAttribute ("backdropVisMask", pkg.theme.backdropVisMask);
    }

    if (pkg.kind != PresetKind::paletteOnly
        && (pkg.milkdrop.hasVisual || pkg.milkdrop.hasWave || isSafeMilkdropPresetFileName (pkg.milkdrop.presetFileName)))
    {
        auto* md = root.createNewChildElement ("Milkdrop");
        if (isSafeMilkdropPresetFileName (pkg.milkdrop.presetFileName))
            md->setAttribute ("presetFileName", pkg.milkdrop.presetFileName.trim());
        if (pkg.milkdrop.hasVisual)
            writeMilkdropVisualToXml (*md->createNewChildElement ("Visual"), pkg.milkdrop.visual);
        if (pkg.milkdrop.hasWave)
            writeMilkdropWaveToXml (*md->createNewChildElement ("Wave"), pkg.milkdrop.wave);
    }

    return root.toString ();
}

bool parsePayloadXml (const juce::String& xmlText,
                      PresetPackage& outPkg,
                      juce::String& outError)
{
    if (xmlText.isEmpty() || (juce::int64) xmlText.getNumBytesAsUTF8() > Limits::kMaxPayloadXmlBytes)
    {
        outError = "Preset payload XML is empty or exceeds size limit.";
        return false;
    }

    auto xml = juce::parseXML (xmlText);
    if (xml == nullptr || ! xml->hasTagName ("Y2K_WorkshopPreset"))
    {
        outError = "Invalid Y2K Workshop preset XML.";
        return false;
    }

    const int ver = xml->getIntAttribute ("version", 0);
    if (ver < 1 || ver > Limits::kSchemaVersion)
    {
        outError = "Unsupported preset schema version.";
        return false;
    }

    PresetPackage pkg;
    pkg.schemaVersion = ver;
    pkg.kind          = presetKindFromSlug (xml->getStringAttribute ("kind", "full"));
    pkg.title         = xml->getStringAttribute ("title").substring (0, Limits::kMaxTitleLength);
    pkg.appVersion    = xml->getStringAttribute ("appVersion").substring (0, 32);
    pkg.refCanvasW     = juce::jlimit (240, 8192, xml->getIntAttribute ("refCanvasW", 960));
    pkg.refCanvasH     = juce::jlimit (120, 4320, xml->getIntAttribute ("refCanvasH", 600));
    pkg.refWorkW       = juce::jlimit (0, 16384,  xml->getIntAttribute ("refWorkW", 0));
    pkg.refWorkH       = juce::jlimit (0, 8640,   xml->getIntAttribute ("refWorkH", 0));
    pkg.windowMode     = windowModeFromSlug   (xml->getStringAttribute ("windowMode"));
    pkg.windowAnchor   = windowAnchorFromSlug (xml->getStringAttribute ("windowAnchor"));
    pkg.isStickLayout  = xml->getBoolAttribute ("isStickLayout", false);
    pkg.stickEdge      = juce::jlimit (0, 3, xml->getIntAttribute ("stickEdge", 0));
    pkg.stickThickness = juce::jlimit (0, 2000, xml->getIntAttribute ("stickThickness", 0));
    pkg.chromeHidden   = xml->getBoolAttribute ("chromeHidden", false);

    if (pkg.kind != PresetKind::paletteOnly)
    {
        if (auto* layoutEl = xml->getChildByName ("PBEQ_Layout"))
        {
            const auto rawTree = juce::ValueTree::fromXml (*layoutEl);
            if (! rawTree.isValid() || ! rawTree.hasType ("PBEQ_Layout"))
            {
                outError = "Corrupted layout tree in preset.";
                return false;
            }

            // Re-validate and strip any untrusted/unsafe keys on read
            juce::ValueTree validated ("PBEQ_Layout");
            if (rawTree.hasProperty ("gridVisible"))
                validated.setProperty ("gridVisible", (bool) rawTree.getProperty ("gridVisible", false), nullptr);
            if (rawTree.hasProperty ("inputGainDb"))
                validated.setProperty ("inputGainDb",
                                       juce::jlimit (-12.0, 36.0, (double) rawTree.getProperty ("inputGainDb", 0.0)),
                                       nullptr);

            int modCount = 0;
            int stickerCount = 0;
            for (int i = 0; i < rawTree.getNumChildren(); ++i)
            {
                const auto child = rawTree.getChild (i);
                if (child.hasType ("Module"))
                {
                    if (modCount >= Limits::kMaxModules)
                        continue;
                    const auto typeStr = child.getProperty ("type").toString().trim();
                    if (! isKnownModuleTypeString (typeStr) || isVirtuPetModuleType (typeStr))
                        continue;

                    juce::ValueTree m ("Module");
                    m.setProperty ("type", typeStr, nullptr);
                    m.setProperty ("id",   juce::String (modCount + 1), nullptr);
                    m.setProperty ("x",    juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("x", 0)), nullptr);
                    m.setProperty ("y",    juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("y", 0)), nullptr);
                    m.setProperty ("w",    juce::jlimit (kMinModuleW, kMaxCoordAbs,   (int) child.getProperty ("w", 320)), nullptr);
                    m.setProperty ("h",    juce::jlimit (kMinModuleH, kMaxCoordAbs,   (int) child.getProperty ("h", 220)), nullptr);

                    if ((bool) child.getProperty ("maximized", false))
                    {
                        m.setProperty ("maximized", true, nullptr);
                        m.setProperty ("rx", juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("rx", 0)), nullptr);
                        m.setProperty ("ry", juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("ry", 0)), nullptr);
                        m.setProperty ("rw", juce::jlimit (kMinModuleW, kMaxCoordAbs,   (int) child.getProperty ("rw", 320)), nullptr);
                        m.setProperty ("rh", juce::jlimit (kMinModuleH, kMaxCoordAbs,   (int) child.getProperty ("rh", 220)), nullptr);
                    }
                    const auto state = child.getChildWithName ("state");
                    if (state.isValid())
                    {
                        auto cleanState = sanitizeModuleStateForShare (typeStr, state);
                        if (cleanState.isValid())
                            m.appendChild (cleanState, nullptr);
                    }
                    validated.appendChild (m, nullptr);
                    ++modCount;
                    if (! pkg.moduleTypes.contains (typeStr))
                        pkg.moduleTypes.add (typeStr);
                }
                else if (child.hasType ("Perler"))
                {
                    if (stickerCount >= Limits::kMaxStickers)
                        continue;
                    const auto relPath = child.getProperty ("relPath").toString();
                    if (! isSafeRelativeStickerPath (relPath))
                        continue;
                    int cellsW   = (int) child.getProperty ("cellsW", 32);
                    int cellsH   = (int) child.getProperty ("cellsH", 32);
                    int cellSize = (int) child.getProperty ("cellSize", 4);
                    clampPerlerGridForSecurity (cellsW, cellsH, cellSize);

                    juce::ValueTree p ("Perler");
                    p.setProperty ("relPath",  relPath, nullptr);
                    p.setProperty ("x",        juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("x", 0)), nullptr);
                    p.setProperty ("y",        juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("y", 0)), nullptr);
                    p.setProperty ("cellsW",   cellsW,   nullptr);
                    p.setProperty ("cellsH",   cellsH,   nullptr);
                    p.setProperty ("cellSize", cellSize, nullptr);
                    if ((bool) child.getProperty ("perlerBeads", false))
                        p.setProperty ("perlerBeads", true, nullptr);
                    p.setProperty ("perlerOpacity",
                                   juce::jlimit (0.05, 1.0, (double) child.getProperty ("perlerOpacity", 1.0)),
                                   nullptr);
                    validated.appendChild (p, nullptr);
                    ++stickerCount;
                }
            }
            pkg.layoutTree = validated;
        }

        if (auto* floatEl = xml->getChildByName ("PBEQ_FloatingModules"))
        {
            const auto rawFloat = juce::ValueTree::fromXml (*floatEl);
            pkg.floatingTree = sanitizeFloatingTreeForShare (rawFloat, &pkg.moduleTypes);
        }
    }

    if (auto* themeEl = xml->getChildByName ("Theme"))
    {
        const auto code = themeEl->getStringAttribute ("shareCode").trim();
        y2kpal::ThemeSpec parsedSpec;
        const bool codeValid = code.isNotEmpty()
                            && y2kpal::ThemeSpec::fromShareCode (code.toStdString(), parsedSpec);

        pkg.theme.present            = true;
        pkg.theme.isCustom           = themeEl->getBoolAttribute ("isCustom", true);
        pkg.theme.themeId            = juce::jlimit (0, 64, themeEl->getIntAttribute ("themeId", 0));
        pkg.theme.themeName          = themeEl->getStringAttribute ("themeName", "Workshop Theme").substring (0, 64);
        pkg.theme.shareCode          = codeValid ? code : juce::String (y2kpal::ThemeSpec{}.shareCode());
        // JUCE getIntAttribute accepts a numeric prefix and reads malformed text as 0.
        // Require a complete value so a malformed icon flag cannot select manual mode.
        const auto readChoice = [themeEl] (juce::StringRef key)
        {
            const auto value = themeEl->getStringAttribute (key).trim();
            return value == "0" ? 0 : value == "1" ? 1 : -1;
        };
        const auto skin = themeEl->getStringAttribute ("skinId").trim();
        const bool canonicalId = skin.isNotEmpty() && skin.length() <= 2 && skin.containsOnly ("0123456789")
                              && (skin.length() == 1 || ! skin.startsWithChar ('0'));
        pkg.theme.skinId             = canonicalId ? skin.getIntValue() : -1;
        pkg.theme.skinVariant        = readChoice ("skinVariant");
        pkg.theme.followThemeIcon    = readChoice ("followThemeIcon");
        pkg.theme.includeSkin        = themeEl->getBoolAttribute ("includeSkin", pkg.kind == PresetKind::fullSetup);
        pkg.theme.resolveImportedSkin();
        pkg.theme.transparentOpacity = juce::jlimit (0.15f, 1.0f,
                                                     (float) themeEl->getDoubleAttribute ("transparentOpacity", 1.0));
        pkg.theme.decorActive        = themeEl->getBoolAttribute ("decorActive", false);
        pkg.theme.presetPattern      = juce::jlimit (-1, y2kpal::kPatternCount - 1,
                                                     themeEl->getIntAttribute ("presetPattern", -1));
        pkg.theme.presetIcon         = juce::jlimit (-1, y2kpal::kTitleIconCount - 1,
                                                     themeEl->getIntAttribute ("presetIcon", -1));
        {
            const auto rawHint = themeEl->getStringAttribute ("backdropHint").trim().toLowerCase();
            if (rawHint == "normal" || rawHint == "transparent" || rawHint == "green_screen")
                pkg.theme.backdropHint = rawHint;
            else
                pkg.theme.backdropHint.clear();
        }
        {
            const int rawMask = themeEl->getIntAttribute ("backdropVisMask", -1);
            pkg.theme.backdropVisMask = (rawMask >= 0 && rawMask <= 63) ? rawMask : -1;
        }

        if (pkg.kind == PresetKind::paletteOnly && ! codeValid)
        {
            outError = "Palette preset contains an invalid ThemeSpec share code.";
            return false;
        }
    }
    else if (pkg.kind == PresetKind::paletteOnly)
    {
        outError = "Palette preset is missing <Theme> data.";
        return false;
    }

    if (auto* mdEl = xml->getChildByName ("Milkdrop"))
    {
        const auto pfn = mdEl->getStringAttribute ("presetFileName").trim();
        if (isSafeMilkdropPresetFileName (pfn))
            pkg.milkdrop.presetFileName = pfn;
        if (auto* vEl = mdEl->getChildByName ("Visual"))
        {
            pkg.milkdrop.hasVisual = true;
            readMilkdropVisualFromXml (*vEl, pkg.milkdrop.visual);
        }
        if (auto* wEl = mdEl->getChildByName ("Wave"))
        {
            pkg.milkdrop.hasWave = true;
            readMilkdropWaveFromXml (*wEl, pkg.milkdrop.wave);
        }
    }

    if (pkg.kind == PresetKind::layoutOnly && ! pkg.layoutTree.isValid())
    {
        outError = "Layout preset is missing <PBEQ_Layout> data.";
        return false;
    }

    outPkg = std::move (pkg);
    return true;
}

bool writePackageToDirectory (const PresetPackage& pkg,
                              const juce::File& targetDir,
                              juce::String& outError)
{
    if (targetDir == juce::File{})
    {
        outError = "Target directory is empty.";
        return false;
    }

    if (targetDir.exists())
        targetDir.deleteRecursively();

    if (! targetDir.createDirectory())
    {
        outError = "Failed to create staging directory.";
        return false;
    }

    const auto manifestText = buildManifestJson (pkg);
    const auto payloadText  = buildPayloadXml (pkg);

    if ((juce::int64) manifestText.getNumBytesAsUTF8() > Limits::kMaxManifestBytes)
    {
        outError = "Manifest JSON exceeds size limit.";
        return false;
    }
    if ((juce::int64) payloadText.getNumBytesAsUTF8() > Limits::kMaxPayloadXmlBytes)
    {
        outError = "Preset XML exceeds size limit (512 KB).";
        return false;
    }

    if (! targetDir.getChildFile ("manifest.json").replaceWithText (manifestText))
    {
        outError = "Failed to write manifest.json.";
        return false;
    }
    if (! targetDir.getChildFile ("payload.xml").replaceWithText (payloadText))
    {
        outError = "Failed to write payload.xml.";
        return false;
    }

    juce::int64 totalBytes = (juce::int64) manifestText.getNumBytesAsUTF8()
                           + (juce::int64) payloadText.getNumBytesAsUTF8();

    if (! pkg.stickers.empty() && pkg.kind != PresetKind::paletteOnly)
    {
        auto stickersDir = targetDir.getChildFile ("stickers");
        stickersDir.createDirectory();
        juce::PNGImageFormat pngFmt;

        for (const auto& st : pkg.stickers)
        {
            if (! isSafeRelativeStickerPath (st.relPath) || ! st.image.isValid())
                continue;

            auto dest = targetDir.getChildFile (st.relPath);
            if (! dest.isAChildOf (targetDir))
                continue;

            juce::Image encodeImg = st.image;
            juce::MemoryOutputStream mos;
            bool encodedOk = false;
            for (int attempt = 0; attempt < 6; ++attempt)
            {
                mos.reset();
                if (! pngFmt.writeImageToStream (encodeImg, mos))
                    break;
                if ((juce::int64) mos.getDataSize() <= Limits::kMaxStickerFileBytes)
                {
                    encodedOk = true;
                    break;
                }
                const int curMax = juce::jmax (encodeImg.getWidth(), encodeImg.getHeight());
                const int nextMax = (int) std::round ((double) curMax * 0.75);
                if (nextMax < 64)
                    break;
                encodeImg = normalizeSoftwareImage (encodeImg, nextMax);
                if (! encodeImg.isValid())
                    break;
            }
            if (! encodedOk || mos.getDataSize() == 0)
                continue;
            if (totalBytes + (juce::int64) mos.getDataSize() > Limits::kMaxTotalPackageBytes)
            {
                outError = "Total preset package exceeds 25 MB Workshop safety limit.";
                return false;
            }
            if (! dest.replaceWithData (mos.getData(), mos.getDataSize()))
            {
                outError = "Failed to write bundled sticker image.";
                return false;
            }
            totalBytes += (juce::int64) mos.getDataSize();
        }
    }

    if (! pkg.winampSkins.empty() && pkg.kind != PresetKind::paletteOnly)
    {
        auto skinsDir = targetDir.getChildFile ("skins");
        skinsDir.createDirectory();

        for (const auto& sk : pkg.winampSkins)
        {
            if (! isSafeRelativeSkinPath (sk.relPath) || sk.data.getSize() < 22)
                continue;
            if (! isValidWinampSkinArchive (sk.data.getData(), sk.data.getSize()))
                continue;

            auto dest = targetDir.getChildFile (sk.relPath);
            if (! dest.isAChildOf (targetDir))
                continue;
            if (totalBytes + (juce::int64) sk.data.getSize() > Limits::kMaxTotalPackageBytes)
            {
                outError = "Total preset package exceeds 25 MB Workshop safety limit.";
                return false;
            }
            if (! dest.replaceWithData (sk.data.getData(), sk.data.getSize()))
            {
                outError = "Failed to write bundled Winamp skin archive.";
                return false;
            }
            totalBytes += (juce::int64) sk.data.getSize();
        }
    }

    return true;
}

bool loadPackageFromDirectory (const juce::File& dir,
                               PresetPackage& outPkg,
                               juce::String& outError)
{
    if (! dir.isDirectory())
    {
        outError = "Workshop item directory does not exist.";
        return false;
    }

    // Walk directory with strict count and total-size limits (defend against zip-bomb / huge junk)
    juce::int64 totalSize = 0;
    int fileCount = 0;
    for (const auto& entry : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findFiles))
    {
        const auto f = entry.getFile();
        if (f.isSymbolicLink())
        {
            outError = "Refused symlink inside Workshop package.";
            return false;
        }
        ++fileCount;
        totalSize += f.getSize();
        if (fileCount > Limits::kMaxFilesInPackage || totalSize > Limits::kMaxTotalPackageBytes)
        {
            outError = "Workshop item exceeds safe file count or 25 MB limit.";
            return false;
        }
    }

    const auto payloadFile = dir.getChildFile ("payload.xml");
    if (! payloadFile.existsAsFile())
    {
        // Graceful fallback: support single .y2kpalette file if someone uploaded one manually
        auto palettes = dir.findChildFiles (juce::File::findFiles, false, "*.y2kpalette");
        if (! palettes.isEmpty() && palettes[0].getSize() <= Limits::kMaxPayloadXmlBytes)
        {
            auto xml = juce::parseXML (palettes[0]);
            if (xml != nullptr && xml->hasTagName ("Y2KPALETTE"))
            {
                const auto specCode = xml->getStringAttribute ("spec").trim();
                y2kpal::ThemeSpec spec;
                if (y2kpal::ThemeSpec::fromShareCode (specCode.toStdString(), spec))
                {
                    PresetPackage pkg;
                    pkg.kind            = PresetKind::paletteOnly;
                    pkg.title           = xml->getStringAttribute ("name", palettes[0].getFileNameWithoutExtension());
                    pkg.theme.present   = true;
                    pkg.theme.isCustom  = true;
                    pkg.theme.themeName = pkg.title;
                    pkg.theme.shareCode = specCode;
                    pkg.theme.includeSkin = false;
                    pkg.sourceDir       = dir;
                    outPkg = std::move (pkg);
                    return true;
                }
            }
        }
        outError = "Missing payload.xml in Workshop item folder.";
        return false;
    }

    if (payloadFile.getSize() > Limits::kMaxPayloadXmlBytes)
    {
        outError = "payload.xml exceeds 512 KB limit.";
        return false;
    }

    const auto xmlText = payloadFile.loadFileAsString();
    if (! parsePayloadXml (xmlText, outPkg, outError))
        return false;

    outPkg.sourceDir = dir;
    return true;
}

bool packPackageDirectoryToZip (const juce::File& sourceDir,
                                juce::MemoryBlock& outZipBytes,
                                juce::String& outError)
{
    outZipBytes.reset();
    if (! sourceDir.isDirectory())
    {
        outError = "Source package directory does not exist.";
        return false;
    }

    PresetPackage validatedPkg;
    if (! loadPackageFromDirectory (sourceDir, validatedPkg, outError))
        return false;

    juce::ZipFile::Builder builder;
    int fileCount = 0;
    juce::int64 totalBytes = 0;

    auto addCheckedFile = [&] (const juce::File& f, const juce::String& relPath, juce::int64 maxSingleBytes) -> bool
    {
        if (! f.existsAsFile() || f.isSymbolicLink())
            return false;
        const auto sz = f.getSize();
        if (sz <= 0 || sz > maxSingleBytes)
        {
            outError = "File exceeds allowed size limit: " + relPath;
            return false;
        }
        if (fileCount >= Limits::kMaxFilesInPackage)
        {
            outError = "Package exceeds maximum file count.";
            return false;
        }
        totalBytes += sz;
        if (totalBytes > Limits::kMaxTotalPackageBytes)
        {
            outError = "Package exceeds 25 MB size limit.";
            return false;
        }
        builder.addFile (f, 6, relPath);
        ++fileCount;
        return true;
    };

    const auto payloadFile = sourceDir.getChildFile ("payload.xml");
    if (! addCheckedFile (payloadFile, "payload.xml", Limits::kMaxPayloadXmlBytes))
    {
        if (outError.isEmpty())
            outError = "Missing payload.xml.";
        return false;
    }

    const auto manifestFile = sourceDir.getChildFile ("manifest.json");
    if (manifestFile.existsAsFile())
    {
        if (! addCheckedFile (manifestFile, "manifest.json", Limits::kMaxManifestBytes))
            return false;
    }

    const auto stickersDir = sourceDir.getChildFile ("stickers");
    if (stickersDir.isDirectory() && ! stickersDir.isSymbolicLink())
    {
        for (const auto& entry : juce::RangedDirectoryIterator (stickersDir, false, "*.png", juce::File::findFiles))
        {
            const auto f = entry.getFile();
            const auto rel = "stickers/" + f.getFileName();
            if (! isSafeRelativeStickerPath (rel))
                continue;
            if (! addCheckedFile (f, rel, Limits::kMaxStickerFileBytes))
                return false;
        }
    }

    const auto skinsDir = sourceDir.getChildFile ("skins");
    if (skinsDir.isDirectory() && ! skinsDir.isSymbolicLink())
    {
        for (const auto& entry : juce::RangedDirectoryIterator (skinsDir, false, "*", juce::File::findFiles))
        {
            const auto f = entry.getFile();
            const auto rel = "skins/" + f.getFileName();
            if (! isSafeRelativeSkinPath (rel))
                continue;
            juce::String skinErr;
            if (! isValidWinampSkinArchiveFile (f, &skinErr))
            {
                outError = "Bundled Winamp skin rejected: " + skinErr;
                return false;
            }
            if (! addCheckedFile (f, rel, Limits::kMaxWinampSkinFileBytes))
                return false;
        }
    }

    juce::MemoryOutputStream mos (outZipBytes, false);
    if (! builder.writeToStream (mos, nullptr))
    {
        outZipBytes.reset();
        outError = "Failed to serialize package ZIP archive.";
        return false;
    }

    if ((juce::int64) outZipBytes.getSize() > Limits::kMaxTotalPackageBytes)
    {
        outZipBytes.reset();
        outError = "Compressed package exceeds 25 MB limit.";
        return false;
    }
    return true;
}

bool unpackPackageZipToDirectory (const void* zipData,
                                  size_t zipSizeBytes,
                                  const juce::File& targetDir,
                                  juce::String& outError)
{
    if (zipData == nullptr || zipSizeBytes == 0 || (juce::int64) zipSizeBytes > Limits::kMaxTotalPackageBytes)
    {
        outError = "Package ZIP is empty or exceeds size limit.";
        return false;
    }
    if (targetDir == juce::File{})
    {
        outError = "Target unpack directory is empty.";
        return false;
    }

    juce::MemoryInputStream mis (zipData, zipSizeBytes, false);
    juce::ZipFile zip (mis);
    const int numEntries = zip.getNumEntries();
    if (numEntries <= 0 || numEntries > Limits::kMaxFilesInPackage * 2)
    {
        outError = "Package ZIP entry count is invalid.";
        return false;
    }

    // Stage into a clean temporary sibling folder first, validate fully, then swap atomically.
    const auto parentDir = targetDir.getParentDirectory();
    if (! parentDir.isDirectory() && ! parentDir.createDirectory())
    {
        outError = "Cannot create package cache parent directory.";
        return false;
    }
    const auto stageDir = parentDir.getNonexistentChildFile (".unpack_" + targetDir.getFileName(), "", false);
    if (! stageDir.createDirectory())
    {
        outError = "Cannot create temporary unpack directory.";
        return false;
    }

    auto cleanupStage = [&stageDir]() { stageDir.deleteRecursively(); };

    int extractedFiles = 0;
    juce::int64 totalUncompressed = 0;
    bool hasPayload = false;

    for (int i = 0; i < numEntries; ++i)
    {
        const auto* entry = zip.getEntry (i);
        if (entry == nullptr)
            continue;

        const auto norm = entry->filename.replaceCharacter ('\\', '/').trim();
        if (norm.endsWith ("/"))
            continue; // Directory entry

        if (norm.isEmpty() || norm.startsWith ("/") || norm.contains ("..") || norm.contains (":"))
        {
            cleanupStage();
            outError = "Unsafe path inside package ZIP: " + norm;
            return false;
        }

        juce::int64 maxEntryBytes = 0;
        bool isSkin = false;
        if (norm == "payload.xml")
        {
            maxEntryBytes = Limits::kMaxPayloadXmlBytes;
            hasPayload = true;
        }
        else if (norm == "manifest.json")
        {
            maxEntryBytes = Limits::kMaxManifestBytes;
        }
        else if (isSafeRelativeStickerPath (norm))
        {
            maxEntryBytes = Limits::kMaxStickerFileBytes;
        }
        else if (isSafeRelativeSkinPath (norm))
        {
            maxEntryBytes = Limits::kMaxWinampSkinFileBytes;
            isSkin = true;
        }
        else
        {
            cleanupStage();
            outError = "Disallowed file inside package ZIP: " + norm;
            return false;
        }

        if (++extractedFiles > Limits::kMaxFilesInPackage)
        {
            cleanupStage();
            outError = "Too many files inside package ZIP.";
            return false;
        }
        if (entry->uncompressedSize < 0 || entry->uncompressedSize > maxEntryBytes)
        {
            cleanupStage();
            outError = "Entry exceeds allowed uncompressed size: " + norm;
            return false;
        }

        std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (i));
        if (stream == nullptr)
        {
            cleanupStage();
            outError = "Failed to open ZIP stream for: " + norm;
            return false;
        }

        juce::MemoryBlock fileBytes;
        constexpr size_t kChunkSize = 16384;
        char chunk[kChunkSize];
        while (! stream->isExhausted())
        {
            const int n = stream->read (chunk, (int) kChunkSize);
            if (n <= 0)
                break;
            if ((juce::int64) fileBytes.getSize() + n > maxEntryBytes)
            {
                cleanupStage();
                outError = "ZIP bomb / entry size overflow: " + norm;
                return false;
            }
            totalUncompressed += n;
            if (totalUncompressed > Limits::kMaxTotalPackageBytes)
            {
                cleanupStage();
                outError = "ZIP bomb / total package size overflow.";
                return false;
            }
            fileBytes.append (chunk, (size_t) n);
        }

        if (isSkin)
        {
            juce::String skinErr;
            if (! isValidWinampSkinArchive (fileBytes.getData(), fileBytes.getSize(), &skinErr))
            {
                cleanupStage();
                outError = "Invalid bundled Winamp skin: " + skinErr;
                return false;
            }
        }

        const auto destFile = stageDir.getChildFile (norm);
        if (! destFile.isAChildOf (stageDir))
        {
            cleanupStage();
            outError = "Resolved path escaped stage directory.";
            return false;
        }
        if (! destFile.getParentDirectory().createDirectory())
        {
            cleanupStage();
            outError = "Cannot create subdirectory for: " + norm;
            return false;
        }
        if (! destFile.replaceWithData (fileBytes.getData(), fileBytes.getSize()))
        {
            cleanupStage();
            outError = "Failed to write unpacked file: " + norm;
            return false;
        }
    }

    if (! hasPayload)
    {
        cleanupStage();
        outError = "Package ZIP is missing payload.xml.";
        return false;
    }

    // Final schema validation on staged directory before touching targetDir
    PresetPackage verifyPkg;
    if (! loadPackageFromDirectory (stageDir, verifyPkg, outError))
    {
        cleanupStage();
        return false;
    }

    if (targetDir.exists())
        targetDir.deleteRecursively();
    if (! stageDir.moveFileTo (targetDir))
    {
        // Fallback: copy recursively if cross-volume or Windows handle hiccup
        if (! stageDir.copyDirectoryTo (targetDir))
        {
            cleanupStage();
            outError = "Failed to commit unpacked package directory.";
            return false;
        }
        cleanupStage();
    }

    return true;
}

PackageSummary inspectPackageDirectory (const juce::File& dir)
{
    PackageSummary summary;
    if (! dir.isDirectory())
        return summary;

    const auto manifestFile = dir.getChildFile ("manifest.json");
    if (manifestFile.existsAsFile() && manifestFile.getSize() <= Limits::kMaxManifestBytes)
    {
        const auto parsed = juce::JSON::parse (manifestFile.loadFileAsString());
        if (auto* obj = parsed.getDynamicObject())
        {
            summary.valid             = true;
            summary.kind              = presetKindFromSlug (obj->getProperty ("kind").toString());
            summary.title             = obj->getProperty ("title").toString();
            summary.appVersion        = obj->getProperty ("appVersion").toString();
            summary.moduleCount       = (int) obj->getProperty ("moduleCount");
            summary.floatingCount     = (int) obj->getProperty ("floatingCount");
            summary.stickerCount      = (int) obj->getProperty ("stickerCount");
            summary.winampSkinCount   = (int) obj->getProperty ("winampSkinCount");
            summary.hasMilkdropPreset = (bool) obj->getProperty ("hasMilkdropPreset");
            summary.refCanvasW        = (int) obj->getProperty ("refCanvasW");
            summary.refCanvasH        = (int) obj->getProperty ("refCanvasH");
            summary.refWorkW          = juce::jlimit (0, 16384, (int) obj->getProperty ("refWorkW"));
            summary.refWorkH          = juce::jlimit (0, 8640,  (int) obj->getProperty ("refWorkH"));
            summary.windowMode        = windowModeFromSlug   (obj->getProperty ("windowMode").toString());
            summary.windowAnchor      = windowAnchorFromSlug (obj->getProperty ("windowAnchor").toString());
            summary.isStickLayout     = (bool) obj->getProperty ("isStickLayout");
            summary.stickEdge         = juce::jlimit (0, 3, (int) obj->getProperty ("stickEdge"));
            summary.chromeHidden      = (bool) obj->getProperty ("chromeHidden");
            summary.paletteCode       = obj->getProperty ("paletteCode").toString();
            summary.themeName         = obj->getProperty ("themeName").toString();
            summary.skinId            = static_cast<int> (PinkXP::skinFromInt ((int) obj->getProperty ("skinId")));

            if (auto* arr = obj->getProperty ("moduleTypes").getArray())
                for (const auto& v : *arr)
                    summary.moduleTypes.add (v.toString());
            return summary;
        }
    }

    // Fallback: parse payload.xml directly
    PresetPackage pkg;
    juce::String err;
    if (loadPackageFromDirectory (dir, pkg, err))
    {
        summary.valid             = true;
        summary.kind              = pkg.kind;
        summary.title             = pkg.title;
        summary.appVersion        = pkg.appVersion;
        summary.hasMilkdropPreset = isSafeMilkdropPresetFileName (pkg.milkdrop.presetFileName);
        summary.refCanvasW        = pkg.refCanvasW;
        summary.refCanvasH        = pkg.refCanvasH;
        summary.refWorkW          = pkg.refWorkW;
        summary.refWorkH          = pkg.refWorkH;
        summary.windowMode        = pkg.windowMode;
        summary.windowAnchor      = pkg.windowAnchor;
        summary.isStickLayout     = pkg.isStickLayout;
        summary.stickEdge         = pkg.stickEdge;
        summary.chromeHidden      = pkg.chromeHidden;
        summary.paletteCode       = pkg.theme.shareCode;
        summary.themeName         = pkg.theme.themeName;
        summary.skinId            = pkg.theme.skinId;
        summary.moduleTypes       = pkg.moduleTypes;
        if (pkg.layoutTree.isValid())
        {
            for (int i = 0; i < pkg.layoutTree.getNumChildren(); ++i)
            {
                const auto ch = pkg.layoutTree.getChild (i);
                if (ch.hasType ("Module")) ++summary.moduleCount;
                else if (ch.hasType ("Perler")) ++summary.stickerCount;
            }
        }
        if (pkg.floatingTree.isValid())
        {
            for (int i = 0; i < pkg.floatingTree.getNumChildren(); ++i)
            {
                if (pkg.floatingTree.getChild (i).hasType ("Module"))
                {
                    ++summary.moduleCount;
                    ++summary.floatingCount;
                }
            }
        }
        auto skinsDir = dir.getChildFile ("skins");
        if (skinsDir.isDirectory())
            summary.winampSkinCount = skinsDir.findChildFiles (juce::File::findFiles, false, "*.wsz;*.wmz;*.zip").size();
    }
    return summary;
}

juce::Image renderPalettePreviewCard (const y2kpal::ThemeSpec& spec,
                                      const juce::String& title,
                                      int width,
                                      int height)
{
    width  = juce::jlimit (320, 1600, width);
    height = juce::jlimit (180, 900, height);

    const auto gen = y2kpal::generate (spec);
    juce::Image img (juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
    juce::Graphics g (img);

    const auto desktop  = toJuce (gen.desktop);
    const auto desktop2 = toJuce (gen.desktop2);
    const auto face     = toJuce (gen.face);
    const auto hl       = toJuce (gen.hl);
    const auto shdw     = toJuce (gen.shdw);
    const auto dark     = toJuce (gen.dark);
    const auto sel      = toJuce (gen.sel);
    const auto selInk   = toJuce (gen.selInk);
    const auto content  = toJuce (gen.content);
    const auto ink      = toJuce (gen.ink);
    const auto accent2  = toJuce (gen.accent2);

    // 1) Pixel desktop pattern
    drawPreviewPattern (g, img.getBounds(), spec.pattern, desktop, desktop2);

    // 2) Main Y2K framed card with hard shadow
    const auto winRect = img.getBounds().reduced (28, 22);
    g.setColour (dark.withAlpha (0.85f));
    g.fillRect (winRect.translated (6, 6));
    drawBevelFrame (g, winRect, face, hl, shdw, dark);

    // 3) Title bar
    auto inner = winRect.reduced (4);
    auto titleBar = inner.removeFromTop (34);
    g.setColour (sel);
    g.fillRect (titleBar);
    g.setColour (dark);
    g.fillRect (titleBar.getX(), titleBar.getBottom() - 2, titleBar.getWidth(), 2);

    g.setColour (selInk);
    g.setFont (PinkXP::getNoteFont (16.0f, juce::Font::bold));
    const auto displayTitle = title.trim().isNotEmpty() ? title.trim() : juce::String ("Y2K PALETTE");
    g.drawText (displayTitle, titleBar.reduced (12, 0), juce::Justification::centredLeft, true);

    const auto presetBadge = y2k::tr ("PALETTE PRESET");
    g.setFont (PinkXP::SymbolGlyphs::getFont (presetBadge, 12.0f, juce::Font::bold));
    g.drawText (presetBadge, titleBar.reduced (12, 0), juce::Justification::centredRight, false);

    inner.removeFromTop (10);
    auto body = inner.reduced (12, 4);

    // 4) Left: live-style spectrum & waveform mockup using chartRamp[0..7] + accent2
    auto leftPane = body.removeFromLeft (body.getWidth() * 54 / 100);
    body.removeFromLeft (14);

    auto specBox = leftPane.removeFromTop (leftPane.getHeight() * 62 / 100);
    drawBevelFrame (g, specBox, content, shdw, hl, dark);
    auto specIn = specBox.reduced (10);

    // Subtle grid inside spectrum mockup
    g.setColour (ink.withAlpha (0.12f));
    for (int gy = 1; gy < 4; ++gy)
        g.fillRect (specIn.getX(), specIn.getY() + specIn.getHeight() * gy / 4, specIn.getWidth(), 1);

    constexpr int kBars = 24;
    static constexpr float kBarHeights[kBars] = {
        0.38f, 0.58f, 0.82f, 0.94f, 0.86f, 0.72f, 0.64f, 0.78f,
        0.90f, 0.76f, 0.60f, 0.52f, 0.68f, 0.84f, 0.70f, 0.56f,
        0.48f, 0.62f, 0.50f, 0.42f, 0.34f, 0.28f, 0.22f, 0.18f
    };
    const int gap = 3;
    const int barW = juce::jmax (4, (specIn.getWidth() - gap * (kBars - 1)) / kBars);
    for (int i = 0; i < kBars; ++i)
    {
        const int bx = specIn.getX() + i * (barW + gap);
        const int bh = juce::jmax (6, (int) std::round (specIn.getHeight() * kBarHeights[i]));
        const int by = specIn.getBottom() - bh;
        const int rampIdx = juce::jlimit (0, 7, (int) std::round ((1.0f - kBarHeights[i]) * 7.0f));
        g.setColour (toJuce (gen.chartRamp[(size_t) rampIdx]));
        g.fillRect (bx, by, barW, bh);
        // Peak cap in accent2
        g.setColour (accent2);
        g.fillRect (bx, juce::jmax (specIn.getY(), by - 4), barW, 3);
    }

    leftPane.removeFromTop (10);

    // 8-step OKLab chartRamp strip
    auto rampBox = leftPane.removeFromTop (44);
    drawBevelFrame (g, rampBox, content, shdw, hl, dark);
    auto rampIn = rampBox.reduced (6);
    const int swW = rampIn.getWidth() / 8;
    for (int i = 0; i < 8; ++i)
    {
        g.setColour (toJuce (gen.chartRamp[(size_t) i]));
        g.fillRect (rampIn.getX() + i * swW, rampIn.getY(),
                    (i == 7) ? (rampIn.getRight() - (rampIn.getX() + i * swW)) : swW,
                    rampIn.getHeight());
    }

    leftPane.removeFromTop (10);

    // Share code badge bar
    auto codeBox = leftPane;
    drawBevelFrame (g, codeBox, content, shdw, hl, dark);
    g.setColour (ink);
    g.setFont (PinkXP::getNoteFont (11.5f, juce::Font::bold));
    g.drawFittedText (juce::String (spec.shareCode()), codeBox.reduced (8, 2),
                      juce::Justification::centredLeft, 1, 0.85f);

    // 5) Right: 8 semantic color swatches (2x4 grid)
    struct SwatchItem { const char* name; juce::Colour col; };
    const SwatchItem swatches[8] = {
        { "ACCENT",  sel },
        { "ACCENT2", accent2 },
        { "DESKTOP", desktop },
        { "SURFACE", content },
        { "CONTROL", face },
        { "TEXT",    ink },
        { "ON-ACC",  selInk },
        { "CHART",   toJuce (gen.chartAnchor) }
    };

    const int cols = 2;
    const int rows = 4;
    const int cellGap = 8;
    const int cellW = (body.getWidth() - cellGap) / cols;
    const int cellH = (body.getHeight() - cellGap * (rows - 1)) / rows;

    for (int i = 0; i < 8; ++i)
    {
        const int c = i % cols;
        const int r = i / cols;
        const juce::Rectangle<int> cell (body.getX() + c * (cellW + cellGap),
                                         body.getY() + r * (cellH + cellGap),
                                         cellW, cellH);
        drawBevelFrame (g, cell, content, shdw, hl, dark);
        auto ci = cell.reduced (5);
        auto chip = ci.removeFromLeft (ci.getHeight());
        g.setColour (swatches[i].col);
        g.fillRect (chip);
        g.setColour (dark);
        g.drawRect (chip, 1);

        ci.removeFromLeft (6);
        g.setColour (ink);
        g.setFont (PinkXP::getNoteFont (11.0f, juce::Font::bold));
        g.drawText (swatches[i].name, ci.removeFromTop (ci.getHeight() / 2),
                    juce::Justification::centredLeft, false);
        g.setColour (ink.withAlpha (0.75f));
        g.setFont (PinkXP::getNoteFont (10.5f, juce::Font::plain));
        g.drawText ("#" + swatches[i].col.toDisplayString (false).toUpperCase(),
                    ci, juce::Justification::centredLeft, false);
    }

    return img;
}

juce::Image renderLayoutSchematicPreview (const PresetPackage& pkg,
                                          int width,
                                          int height)
{
    width  = juce::jlimit (320, 1600, width);
    height = juce::jlimit (180, 900, height);

    y2kpal::ThemeSpec spec;
    if (pkg.theme.present && pkg.theme.shareCode.isNotEmpty())
        y2kpal::ThemeSpec::fromShareCode (pkg.theme.shareCode.toStdString(), spec);
    const auto gen = y2kpal::generate (spec);

    juce::Image img (juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
    juce::Graphics g (img);

    const auto desktop  = toJuce (gen.desktop);
    const auto desktop2 = toJuce (gen.desktop2);
    const auto face     = toJuce (gen.face);
    const auto hl       = toJuce (gen.hl);
    const auto shdw     = toJuce (gen.shdw);
    const auto dark     = toJuce (gen.dark);
    const auto sel      = toJuce (gen.sel);
    const auto selInk   = toJuce (gen.selInk);
    const auto content  = toJuce (gen.content);
    const auto ink      = toJuce (gen.ink);

    drawPreviewPattern (g, img.getBounds(), spec.pattern, desktop, desktop2);

    auto frame = img.getBounds().reduced (16);
    drawBevelFrame (g, frame, face, hl, shdw, dark);

    auto inner = frame.reduced (4);
    auto topBar = inner.removeFromTop (28);
    g.setColour (sel);
    g.fillRect (topBar);
    g.setColour (selInk);
    g.setFont (PinkXP::getNoteFont (14.0f, juce::Font::bold));
    g.drawText (pkg.title.isNotEmpty() ? pkg.title : "Y2K METER LAYOUT",
                topBar.reduced (10, 0), juce::Justification::centredLeft, true);
    g.drawText (presetKindToTag (pkg.kind).toUpperCase(),
                topBar.reduced (10, 0), juce::Justification::centredRight, false);

    auto canvas = inner.reduced (8);
    g.setColour (desktop.darker (0.25f));
    g.fillRect (canvas);
    g.setColour (dark);
    g.drawRect (canvas, 2);

    if (pkg.layoutTree.isValid())
    {
        const auto eff = computeEffectiveReferenceCanvas (pkg.layoutTree, pkg.refCanvasW, pkg.refCanvasH);
        const double sx = (double) canvas.getWidth()  / (double) juce::jmax (1, eff.effW);
        const double sy = (double) canvas.getHeight() / (double) juce::jmax (1, eff.effH);

        for (int i = 0; i < pkg.layoutTree.getNumChildren(); ++i)
        {
            const auto node = pkg.layoutTree.getChild (i);
            if (! node.hasType ("Module"))
                continue;

            const int mx = canvas.getX() + (int) std::round ((int) node.getProperty ("x", 0) * sx);
            const int my = canvas.getY() + (int) std::round ((int) node.getProperty ("y", 0) * sy);
            const int mw = juce::jmax (24, (int) std::round ((int) node.getProperty ("w", 320) * sx));
            const int mh = juce::jmax (20, (int) std::round ((int) node.getProperty ("h", 220) * sy));
            auto mr = juce::Rectangle<int> (mx, my, mw, mh).getIntersection (canvas.reduced (2));
            if (mr.isEmpty())
                continue;

            drawBevelFrame (g, mr, content, hl, shdw, dark);
            auto hdr = mr.reduced (2).removeFromTop (juce::jmin (16, mr.getHeight() / 3));
            g.setColour (sel);
            g.fillRect (hdr);
            g.setColour (ink);
            g.setFont (PinkXP::getNoteFont (11.0f, juce::Font::bold));
            g.drawFittedText (node.getProperty ("type").toString().toUpperCase(),
                              mr.reduced (4).withTop (hdr.getBottom() + 2),
                              juce::Justification::centred, 2, 0.8f);
        }
    }

    return img;
}

juce::Image fitImageToWorkshopPreview (const juce::Image& src,
                                       int targetW,
                                       int targetH,
                                       juce::Colour bg)
{
    targetW = juce::jlimit (320, 1600, targetW);
    targetH = juce::jlimit (180, 900, targetH);

    juce::Image dst (juce::Image::ARGB, targetW, targetH, true, juce::SoftwareImageType());
    juce::Graphics g (dst);
    g.fillAll (bg);

    if (! src.isValid() || src.getWidth() <= 0 || src.getHeight() <= 0)
        return dst;

    const double scale = juce::jmin ((double) targetW / (double) src.getWidth(),
                                     (double) targetH / (double) src.getHeight());
    const int drawW = juce::jmax (1, (int) std::round (src.getWidth() * scale));
    const int drawH = juce::jmax (1, (int) std::round (src.getHeight() * scale));
    const int drawX = (targetW - drawW) / 2;
    const int drawY = (targetH - drawH) / 2;

    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (src, drawX, drawY, drawW, drawH, 0, 0, src.getWidth(), src.getHeight());
    return dst;
}

bool savePreviewImageUnderLimit (const juce::Image& img,
                                 const juce::File& destFile,
                                 juce::File& outActualFile,
                                 juce::String& outError)
{
    if (! img.isValid())
    {
        outError = "Preview image is invalid.";
        return false;
    }

    const auto fitted = fitImageToWorkshopPreview (img, 800, 450);
    destFile.getParentDirectory().createDirectory();

    // Try lossless PNG first (best for crisp Y2K pixel art)
    {
        juce::MemoryOutputStream mos;
        juce::PNGImageFormat png;
        if (png.writeImageToStream (fitted, mos)
            && (juce::int64) mos.getDataSize() <= Limits::kMaxPreviewFileBytes)
        {
            auto target = destFile.withFileExtension ("png");
            if (target.replaceWithData (mos.getData(), mos.getDataSize()))
            {
                outActualFile = target;
                return true;
            }
        }
    }

    // Fallback to JPEG at descending quality if PNG > 960 KB (e.g., dense MilkDrop frame)
    for (float q : { 0.90f, 0.80f, 0.68f })
    {
        juce::MemoryOutputStream mos;
        juce::JPEGImageFormat jpg;
        jpg.setQuality (q);
        if (jpg.writeImageToStream (fitted, mos)
            && (juce::int64) mos.getDataSize() <= Limits::kMaxPreviewFileBytes)
        {
            auto target = destFile.withFileExtension ("jpg");
            if (target.replaceWithData (mos.getData(), mos.getDataSize()))
            {
                outActualFile = target;
                return true;
            }
        }
    }

    outError = "Failed to encode preview image under 1 MB limit.";
    return false;
}

} // namespace y2k::preset
