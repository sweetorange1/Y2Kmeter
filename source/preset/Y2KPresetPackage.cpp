// ============================================================================
// Y2KPresetPackage.cpp
//   Implementation of Y2K Meter's portable, sanitized preset package layer.
// ============================================================================
#include "source/preset/Y2KPresetPackage.h"

#include "source/ui/modules/MilkdropEffect.h"
#include "source/ui/palette/PaletteGenerator.h"

#include <cmath>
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

    bool looksLikeAbsoluteLocalPath (const juce::String& value)
    {
        if (value.length() >= 3 && juce::CharacterFunctions::isLetter (value[0])
            && value[1] == ':' && (value[2] == '\\' || value[2] == '/'))
            return true;
        if (value.startsWith ("\\\\") || value.startsWith ("/Users/")
            || value.startsWith ("/home/") || value.startsWith ("C:/")
            || value.startsWith ("C:\\"))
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
            "winamp_player", "winamp"
        };
        return kAllowed.find (typeStr.toStdString()) != kAllowed.end();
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
        vis.tint_r     = juce::jlimit (0.0f, 3.0f, (float) el.getDoubleAttribute ("tintR", 1.0));
        vis.tint_g     = juce::jlimit (0.0f, 3.0f, (float) el.getDoubleAttribute ("tintG", 1.0));
        vis.tint_b     = juce::jlimit (0.0f, 3.0f, (float) el.getDoubleAttribute ("tintB", 1.0));
        vis.brightness = juce::jlimit (0.2f, 3.0f, (float) el.getDoubleAttribute ("brightness", 1.0));

        for (const auto& def : GetMilkdropEffectDefs())
            if (def.implemented && el.getBoolAttribute (def.display_name, false))
                def.set (vis, true);

        for (int i = 0; i < MilkdropVisualOffsetState::kParamCount; ++i)
            vis.offset.value[i] = juce::jlimit (-10.0f, 10.0f,
                (float) el.getDoubleAttribute ("off" + juce::String (i), 0.0));

        for (int i = 0; i < MilkdropVisualOffsetState::kIntParamCount; ++i)
            vis.offset.ivalue[i] = juce::jlimit (-16, 16,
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
        wv.mode     = juce::jlimit (0, 8, el.getIntAttribute ("mode", 0));
        wv.x        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("x", 0.5));
        wv.y        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("y", 0.5));
        wv.r        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("r", 1.0));
        wv.g        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("g", 1.0));
        wv.b        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("b", 1.0));
        wv.a        = juce::jlimit (0.0f, 1.0f, (float) el.getDoubleAttribute ("a", 1.0));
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

juce::ValueTree sanitizeModuleStateForShare (const juce::String& moduleType,
                                             const juce::ValueTree& rawState)
{
    if (! rawState.isValid())
        return {};

    juce::ValueTree copy = rawState.createCopy();

    // 1) Utility module: strip personal sticky notes text to prevent privacy leaks
    if (moduleType == "utility")
    {
        auto tools = copy.getChildWithName ("tools");
        if (tools.isValid())
        {
            for (int i = 0; i < tools.getNumChildren(); ++i)
            {
                auto t = tools.getChild (i);
                if (t.hasType ("notes") || t.hasProperty ("text"))
                    t.setProperty ("text", juce::String(), nullptr);
            }
        }
    }

    // 2) Winamp module: strip local skin path, local tracks/URLs, and per-track EQ auto keys
    if (moduleType == "winamp_player" || moduleType == "winamp" || moduleType == "winampPlayer")
    {
        copy.removeProperty ("skinPath", nullptr);
        copy.removeProperty ("currentIndex", nullptr);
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

    // 3) Generic defense-in-depth recursive strip for any accidental path/secret key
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
            if (! isKnownModuleTypeString (typeStr))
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

            if (typeStr == "virtuPet")
            {
                const auto role = child.getProperty ("virtuPetRoleName").toString().substring (0, 64);
                if (role.isNotEmpty() && ! looksLikeAbsoluteLocalPath (role))
                    mod.setProperty ("virtuPetRoleName", role, nullptr);
                mod.setProperty ("virtuPetHunger",
                                 juce::jlimit (0.0, 100.0, (double) child.getProperty ("virtuPetHunger", 75.0)),
                                 nullptr);
                mod.setProperty ("virtuPetHealth",
                                 juce::jlimit (0.0, 100.0, (double) child.getProperty ("virtuPetHealth", 75.0)),
                                 nullptr);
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
                    img = juce::ImageFileFormat::loadFrom (f);
            }

            img = normalizeSoftwareImage (img, Limits::kMaxStickerDimension);
            if (! img.isValid())
                continue;

            const auto relPath = "stickers/sticker_" + juce::String (stickerOutIdx) + ".png";
            outStickers.push_back ({ relPath, img });

            juce::ValueTree p ("Perler");
            p.setProperty ("relPath",  relPath, nullptr);
            p.setProperty ("x",        juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("x", 0)), nullptr);
            p.setProperty ("y",        juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("y", 0)), nullptr);
            p.setProperty ("cellsW",   juce::jlimit (1, 400, (int) child.getProperty ("cellsW", 32)), nullptr);
            p.setProperty ("cellsH",   juce::jlimit (1, 400, (int) child.getProperty ("cellsH", 32)), nullptr);
            p.setProperty ("cellSize", juce::jlimit (1, 15,  (int) child.getProperty ("cellSize", 4)), nullptr);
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
        if (! isKnownModuleTypeString (typeStr))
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
        // preserve only width/height hints so floating modules respawn inside subscriber screen.
        const int sw = juce::jlimit (kMinModuleW, 2560, (int) child.getProperty ("sw", mod.getProperty ("w")));
        const int sh = juce::jlimit (kMinModuleH, 1600, (int) child.getProperty ("sh", mod.getProperty ("h")));
        mod.setProperty ("sw", sw, nullptr);
        mod.setProperty ("sh", sh, nullptr);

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

juce::ValueTree scaleLayoutTreeToCanvas (const juce::ValueTree& layoutTree,
                                         int refW, int refH,
                                         int targetW, int targetH)
{
    if (! layoutTree.isValid())
        return {};

    juce::ValueTree out = layoutTree.createCopy();
    if (refW <= 0 || refH <= 0 || targetW <= 0 || targetH <= 0)
        return out;

    const double sx = (double) targetW / (double) refW;
    const double sy = (double) targetH / (double) refH;
    const bool   needsScale = (std::abs (sx - 1.0) > 0.03 || std::abs (sy - 1.0) > 0.03);

    auto mapRect = [sx, sy, targetW, targetH, needsScale] (int x, int y, int w, int h,
                                                           int& ox, int& oy, int& ow, int& oh)
    {
        if (needsScale)
        {
            ox = snapToGrid ((int) std::round (x * sx), 0);
            oy = snapToGrid ((int) std::round (y * sy), 0);
            ow = snapToGrid ((int) std::round (w * sx), kMinModuleW);
            oh = snapToGrid ((int) std::round (h * sy), kMinModuleH);
        }
        else
        {
            ox = juce::jmax (0, x);
            oy = juce::jmax (0, y);
            ow = juce::jmax (kMinModuleW, w);
            oh = juce::jmax (kMinModuleH, h);
        }

        ow = juce::jmin (ow, juce::jmax (kMinModuleW, targetW));
        oh = juce::jmin (oh, juce::jmax (kMinModuleH, targetH));
        ox = juce::jlimit (0, juce::jmax (0, targetW - ow), ox);
        oy = juce::jlimit (0, juce::jmax (0, targetH - oh), oy);
    };

    for (int i = 0; i < out.getNumChildren(); ++i)
    {
        auto node = out.getChild (i);
        if (node.hasType ("Module"))
        {
            int ox = 0, oy = 0, ow = 320, oh = 220;
            mapRect ((int) node.getProperty ("x", 0),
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
                mapRect ((int) node.getProperty ("rx", ox),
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
            const int nx = juce::jlimit (0, juce::jmax (0, targetW - 16),
                                         needsScale ? snapToGrid ((int) std::round (px * sx), 0) : px);
            const int ny = juce::jlimit (0, juce::jmax (0, targetH - 16),
                                         needsScale ? snapToGrid ((int) std::round (py * sy), 0) : py);
            node.setProperty ("x", nx, nullptr);
            node.setProperty ("y", ny, nullptr);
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
        return out;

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
        auto decoded = juce::ImageFileFormat::loadFrom (fullFile);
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

juce::String buildManifestJson (const PresetPackage& pkg)
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("schemaVersion", pkg.schemaVersion);
    obj->setProperty ("kind",          presetKindToSlug (pkg.kind));
    obj->setProperty ("kindTag",       presetKindToTag (pkg.kind));
    obj->setProperty ("title",         pkg.title.substring (0, Limits::kMaxTitleLength));
    obj->setProperty ("appVersion",    pkg.appVersion);
    obj->setProperty ("refCanvasW",    pkg.refCanvasW);
    obj->setProperty ("refCanvasH",    pkg.refCanvasH);
    obj->setProperty ("isStickLayout", pkg.isStickLayout);
    obj->setProperty ("stickEdge",     pkg.stickEdge);
    obj->setProperty ("stickerCount",  (int) pkg.stickers.size());

    int moduleCount = 0;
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
                ++moduleCount;
    }
    obj->setProperty ("moduleCount", moduleCount);

    juce::Array<juce::var> mods;
    for (const auto& m : pkg.moduleTypes)
        mods.add (m);
    obj->setProperty ("moduleTypes", mods);

    if (pkg.theme.present)
    {
        obj->setProperty ("themeName",   pkg.theme.themeName.substring (0, 64));
        obj->setProperty ("paletteCode", pkg.theme.shareCode);
        obj->setProperty ("skinId",      pkg.theme.skinId);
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
    root.setAttribute ("isStickLayout", pkg.isStickLayout ? 1 : 0);
    root.setAttribute ("stickEdge",     pkg.stickEdge);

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
        t->setAttribute ("includeSkin",        pkg.theme.includeSkin ? 1 : 0);
        t->setAttribute ("transparentOpacity", (double) pkg.theme.transparentOpacity);
        t->setAttribute ("decorActive",        pkg.theme.decorActive ? 1 : 0);
        t->setAttribute ("presetPattern",      pkg.theme.presetPattern);
        t->setAttribute ("presetIcon",         pkg.theme.presetIcon);
    }

    if (pkg.kind != PresetKind::paletteOnly && (pkg.milkdrop.hasVisual || pkg.milkdrop.hasWave))
    {
        auto* md = root.createNewChildElement ("Milkdrop");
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
    pkg.refCanvasW    = juce::jlimit (240, 8192, xml->getIntAttribute ("refCanvasW", 960));
    pkg.refCanvasH    = juce::jlimit (120, 4320, xml->getIntAttribute ("refCanvasH", 600));
    pkg.isStickLayout = xml->getBoolAttribute ("isStickLayout", false);
    pkg.stickEdge     = juce::jlimit (0, 3, xml->getIntAttribute ("stickEdge", 0));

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
                    if (! isKnownModuleTypeString (typeStr))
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
                    if (typeStr == "virtuPet")
                    {
                        const auto role = child.getProperty ("virtuPetRoleName").toString().substring (0, 64);
                        if (role.isNotEmpty() && ! looksLikeAbsoluteLocalPath (role))
                            m.setProperty ("virtuPetRoleName", role, nullptr);
                        m.setProperty ("virtuPetHunger", juce::jlimit (0.0, 100.0, (double) child.getProperty ("virtuPetHunger", 75.0)), nullptr);
                        m.setProperty ("virtuPetHealth", juce::jlimit (0.0, 100.0, (double) child.getProperty ("virtuPetHealth", 75.0)), nullptr);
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
                    juce::ValueTree p ("Perler");
                    p.setProperty ("relPath",  relPath, nullptr);
                    p.setProperty ("x",        juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("x", 0)), nullptr);
                    p.setProperty ("y",        juce::jlimit (-kMaxCoordAbs, kMaxCoordAbs, (int) child.getProperty ("y", 0)), nullptr);
                    p.setProperty ("cellsW",   juce::jlimit (1, 400, (int) child.getProperty ("cellsW", 32)), nullptr);
                    p.setProperty ("cellsH",   juce::jlimit (1, 400, (int) child.getProperty ("cellsH", 32)), nullptr);
                    p.setProperty ("cellSize", juce::jlimit (1, 15,  (int) child.getProperty ("cellSize", 4)), nullptr);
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
        pkg.theme.skinId             = juce::jlimit (0, 5, themeEl->getIntAttribute ("skinId", 0));
        pkg.theme.includeSkin        = themeEl->getBoolAttribute ("includeSkin", pkg.kind == PresetKind::fullSetup);
        pkg.theme.transparentOpacity = juce::jlimit (0.15f, 1.0f,
                                                     (float) themeEl->getDoubleAttribute ("transparentOpacity", 1.0));
        pkg.theme.decorActive        = themeEl->getBoolAttribute ("decorActive", false);
        pkg.theme.presetPattern      = juce::jlimit (-1, y2kpal::kPatternCount - 1,
                                                     themeEl->getIntAttribute ("presetPattern", -1));
        pkg.theme.presetIcon         = juce::jlimit (-1, y2kpal::kTitleIconCount - 1,
                                                     themeEl->getIntAttribute ("presetIcon", -1));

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

            juce::MemoryOutputStream mos;
            if (! pngFmt.writeImageToStream (st.image, mos))
                continue;
            if ((juce::int64) mos.getDataSize() > Limits::kMaxStickerFileBytes)
                continue;
            if (totalBytes + (juce::int64) mos.getDataSize() > Limits::kMaxTotalPackageBytes)
            {
                outError = "Total preset package exceeds 5 MB Workshop safety limit.";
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
            outError = "Workshop item exceeds safe file count or 5 MB limit.";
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
            summary.valid         = true;
            summary.kind          = presetKindFromSlug (obj->getProperty ("kind").toString());
            summary.title         = obj->getProperty ("title").toString();
            summary.appVersion    = obj->getProperty ("appVersion").toString();
            summary.moduleCount   = (int) obj->getProperty ("moduleCount");
            summary.stickerCount  = (int) obj->getProperty ("stickerCount");
            summary.refCanvasW    = (int) obj->getProperty ("refCanvasW");
            summary.refCanvasH    = (int) obj->getProperty ("refCanvasH");
            summary.isStickLayout = (bool) obj->getProperty ("isStickLayout");
            summary.paletteCode   = obj->getProperty ("paletteCode").toString();
            summary.themeName     = obj->getProperty ("themeName").toString();
            summary.skinId        = (int) obj->getProperty ("skinId");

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
        summary.valid         = true;
        summary.kind          = pkg.kind;
        summary.title         = pkg.title;
        summary.appVersion    = pkg.appVersion;
        summary.refCanvasW    = pkg.refCanvasW;
        summary.refCanvasH    = pkg.refCanvasH;
        summary.isStickLayout = pkg.isStickLayout;
        summary.paletteCode   = pkg.theme.shareCode;
        summary.themeName     = pkg.theme.themeName;
        summary.skinId        = pkg.theme.skinId;
        summary.moduleTypes   = pkg.moduleTypes;
        if (pkg.layoutTree.isValid())
        {
            for (int i = 0; i < pkg.layoutTree.getNumChildren(); ++i)
            {
                const auto ch = pkg.layoutTree.getChild (i);
                if (ch.hasType ("Module")) ++summary.moduleCount;
                else if (ch.hasType ("Perler")) ++summary.stickerCount;
            }
        }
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
    g.setFont (juce::Font (juce::FontOptions (16.0f, juce::Font::bold)));
    const auto displayTitle = title.trim().isNotEmpty() ? title.trim() : juce::String ("Y2K PALETTE");
    g.drawText (displayTitle, titleBar.reduced (12, 0), juce::Justification::centredLeft, true);

    g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    g.drawText ("PALETTE PRESET", titleBar.reduced (12, 0), juce::Justification::centredRight, false);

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
    g.setFont (juce::Font (juce::FontOptions (11.5f, juce::Font::bold)));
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
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText (swatches[i].name, ci.removeFromTop (ci.getHeight() / 2),
                    juce::Justification::centredLeft, false);
        g.setColour (ink.withAlpha (0.75f));
        g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::plain)));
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
    g.setFont (juce::Font (juce::FontOptions (14.0f, juce::Font::bold)));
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
        const double sx = (double) canvas.getWidth()  / (double) juce::jmax (1, pkg.refCanvasW);
        const double sy = (double) canvas.getHeight() / (double) juce::jmax (1, pkg.refCanvasH);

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
            g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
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
