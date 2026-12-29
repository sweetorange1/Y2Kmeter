// ============================================================================
// DeskShortCode.cpp
//   Compact, CRC16-verified offline Y2K-SET://1-... & cloud Y2K-WKS:// codec.
// ============================================================================
#include "source/preset/DeskShortCode.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/MilkdropEffect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace y2k::preset
{

namespace
{
    constexpr size_t   kMaxInputChars       = 4096;
    constexpr size_t   kMaxRawBodyBytes     = 16384; // Anti-zip-bomb ceiling
    constexpr size_t   kMaxEncodedBodyBytes = 2400;  // Keep text shareable in comments
    constexpr uint8_t  kMaxShortTitleBytes  = 48;
    constexpr uint8_t  kMaxThemeNameBytes   = 36;
    constexpr uint8_t  kMaxStatePropsPerMod = 12;
    constexpr uint8_t  kMaxStateKeyBytes    = 24;
    constexpr uint8_t  kMaxStateValBytes    = 64;
    constexpr uint8_t  kSkinVariantTag      = 'V';
    constexpr uint8_t  kFollowThemeIconTag  = 'I';
    // Floating records in v1 contain geometry only. Each optional E pair names a
    // wire slot (low nibble) and its two visual flags, without sharing other state.
    constexpr uint8_t  kFloatingStyleTag   = 'E';
    constexpr uint8_t  kFloatingSlotMask   = 0x0f;
    constexpr uint8_t  kFloatingExclusive  = 0x10;
    constexpr uint8_t  kFloatingVuBlocks   = 0x20;
    constexpr size_t   kMaxFloatingSlots   = kFloatingSlotMask + 1;

    // Optional v1 pairs. The low six bits select a wire slot (48 docked,
    // 16 floating), leaving two bits for direction or display order. This
    // keeps the original 12 visual properties intact on densely configured plots.
    constexpr uint8_t kPlotDirectionTag = 'D';
    constexpr uint8_t kPlotOrderTag     = 'O';
    constexpr size_t kDockedSlots = 48;
    static_assert (Limits::kMaxModules <= kDockedSlots && kDockedSlots + kMaxFloatingSlots == 64);

    bool isSpectrumPlot (const juce::String& type)
    {
        return type == "spectrum" || type == "stereo_map";
    }

    // Stable 1-byte module type table (append-only; 0xFF = literal string fallback)
    constexpr const char* const kModuleTypeTable[] = {
        "loudness",          // 0
        "oscilloscope",      // 1
        "spectrum",          // 2
        "phase",             // 3
        "dynamics",          // 4
        "lufs_realtime",     // 5
        "true_peak",         // 6
        "oscilloscope_wave", // 7
        "phase_correlation", // 8
        "phase_balance",     // 9
        "dynamics_meters",   // 10
        "dynamics_dr",       // 11
        "dynamics_crest",    // 12
        "waveform",          // 13
        "vu_meter",          // 14
        "spectrogram",       // 15
        "spectrogram3d",     // 16
        "stereo_field",      // 17
        "stereo_map",        // 18
        "virtuPet",          // 19 (retired from short codes; skipped on encode & dropped on decode for wire compat)
        "milkdrop",          // 20
        "tempo_key",         // 21
        "recorder",          // 22
        "system_monitor",    // 23
        "utility",           // 24
        "woven_scope",       // 25
        "harmonic_roll",     // 26
        "visual_stage",      // 27
        "polar_radar",       // 28
        "retro_deck",        // 29
        "beat_matrix",       // 30
        "glyph_matrix",      // 31
        "winamp_player",     // 32
        "track_card",        // 33
        "liquid_chrome",     // 34
        "stereo_speakers"    // 35
    };
    constexpr int kNumModuleTypeCodes = (int) (sizeof (kModuleTypeTable) / sizeof (kModuleTypeTable[0]));

    uint8_t moduleTypeToCode (const juce::String& typeStr) noexcept
    {
        for (int i = 0; i < kNumModuleTypeCodes; ++i)
            if (typeStr == kModuleTypeTable[i])
                return (uint8_t) i;
        return 0xFFu;
    }

    bool isKnownModuleTypeString (const juce::String& typeStr) noexcept
    {
        for (int i = 0; i < kNumModuleTypeCodes; ++i)
            if (typeStr == kModuleTypeTable[i])
                return true;
        return false;
    }

    bool isVirtuPetModuleType (const juce::String& typeStr) noexcept
    {
        return typeStr == "virtuPet" || typeStr.equalsIgnoreCase ("virtupet");
    }

    // v1 allows 12 key/value pairs per module. Keep the legacy VU properties
    // (including palette and toy options) and group the extra single-digit
    // selectors in one optional value. Older readers skip this unknown key.
    struct VuOption { const char* key; int maximum; };
    constexpr VuOption vuOptions[] {
        { "barDialStyle", 4 }, { "barDensity", 2 }, { "barFinish", 2 },
        { "channels", 3 }, { "scaleRange", 3 }, { "showLed", 1 },
        { "showReadout", 1 }, { "needleShape", 2 }, { "backlight", 1 }
    };
    constexpr const char* vuDisplayKey = "vuDisplay1";
    constexpr const char* vuCaptions[] { "vcdLineL", "vcdLineR" };

    juce::String encodeVuDisplay (const juce::ValueTree& state)
    {
        juce::String digits;
        bool present = false;
        for (auto option : vuOptions)
        {
            const int n = (int) state.getProperty (option.key, -1);
            if (n < 0 || n > option.maximum) digits += "-";
            else { digits += juce::String (n); present = true; }
        }
        return present ? digits : juce::String {};
    }

    void decodeVuDisplay (juce::ValueTree& state, const juce::String& digits)
    {
        if (digits.length() != (int) std::size (vuOptions)) return;
        int i = 0;
        for (auto option : vuOptions)
        {
            const int n = (int) digits[i++] - '0';
            if (n >= 0 && n <= option.maximum) state.setProperty (option.key, n, nullptr);
        }
    }

    juce::String vuCaption (const juce::String& value)
    {
        // Match the editor's sixteen-character limit. Even 16 four-byte
        // characters fit in kMaxStateValBytes without cutting a glyph.
        return value.substring (0, 16).replaceCharacters ("\t\n\r", "   ").trim();
    }

    // The v1 wire format has 12 slots per panel. Pack only the numeric
    // controls belonging to the indicated module. Palette IDs stay independent.
    // Values have at most two decimals in the parameter definitions. A dash
    // preserves an absent key, so partial presets still use the panel defaults.
    struct VisualGroup
    {
        const char* module;
        const char* key;
        std::array<const char*, 9> fields;
    };
    constexpr VisualGroup visualGroups[] {
        { "liquid_chrome", "lcLook1", { "lcShape", "lcMaterial", "lcPetals", "lcInclination",
            "lcScale", "lcDrops", "lcFlares", "lcSky", "lcDetail" } },
        { "liquid_chrome", "lcMotion1", { "lcBass", "lcStretch", "lcShine", "lcDamping",
            "lcSpeed", "lcRipple", "lcPull" } },
        { "stereo_speakers", "cabinet1", { "speakerModel", "speakerDriver", "speakerLayout",
            "speakerGap", "speakerBody", "speakerTreble", "speakerLabels" } },
        { "stereo_speakers", "driver1", { "speakerGain", "speakerTravel", "speakerReturn",
            "speakerColours", "speakerLight", "speakerRing", "speakerMeters" } },
        { "dynamics", "bands1", { "bandSpan", "bandFloor", "bandLowFloor", "bandMidFloor",
            "bandHighFloor", "bandLowHz", "bandHighHz", "bandSlow", "bandGrid" } }
    };

    juce::String packVisualGroup (const VisualGroup& group, const juce::ValueTree& state)
    {
        juce::StringArray parts;
        bool present = false;
        for (auto* field : group.fields)
        {
            if (field == nullptr) break;
            const double v = state.getProperty (field, 0);
            if (state.hasProperty (field) && std::isfinite (v) && v >= -100.0 && v <= 8000.0)
            {
                parts.add (juce::String (juce::roundToInt (v * 100.0)));
                present = true;
            }
            else parts.add ("-");
        }
        const auto text = parts.joinIntoString (",");
        return present && text.length() <= kMaxStateValBytes ? text : juce::String();
    }

    void unpackVisualGroup (const juce::String& module, juce::ValueTree& state,
                            const juce::String& key, const juce::String& text)
    {
        for (const auto& group : visualGroups)
        {
            if (key != group.key || module != group.module) continue;
            const auto parts = juce::StringArray::fromTokens (text, ",", "");
            const int n = (int) std::count_if (group.fields.begin(), group.fields.end(),
                                                [] (auto* field) { return field != nullptr; });
            if (parts.size() != n) return;
            for (int i = 0; i < n; ++i)
            {
                const auto& v = parts[i];
                if (v == "-") continue;
                if (v.isEmpty() || v.length() > 6 || juce::String (v.getIntValue()) != v) return;
            }
            for (int i = 0; i < n; ++i)
                if (parts[i] != "-")
                    state.setProperty (group.fields[(size_t) i], parts[i].getIntValue() / 100.0, nullptr);
            return;
        }
    }

    bool isSafeVisualStatePropKey (const juce::String& key)
    {
        static const std::unordered_set<std::string> kAllowed = {
            // Legacy & general visual keys
            "mode", "style", "subMode", "viewMode", "displayMode", "meterMode",
            "orientation", "scale", "bars", "fftSize", "window", "channel",
            "range", "speed", "gain", "peakHold", "decay", "glow", "mirror",
            "fill", "lineWidth", "tilt", "grid", "unit", "clockFormat",
            "activeTool", "showArtist", "showBpm", "showKey", "showCover",
            "vinylSpin", "presetFileName", "autoSwitch", "autoCycle",
            "paletteMode", "colorMode", "smoothing", "logScale", "dbRange",
            // Real persisted module state keys (Utility / TrackCard / Spectrum / Waveform / VU / Polar / Harmonic / 3D)
            "tool", "coverStyle", "showBpmKey", "showCoverSlot", "showTransportBar", "pixelCoverFilter", "fontScale",
            "fillStyle", "colorMap", "colorSource", "colourMode", "paletteId", "scatterPaletteId", "accentPaletteId",
            "meterType", "needleDialStyle", "ballistics", "showPeakLed",
            "fftScale", "freqRange", "curve", "slope", "sharp", "barBands",
            "floorDb", "ceilDb", "showGrid", "showLabels", "showGuides", "showRms", "showRidges",
            "pixelsPerSecond", "dual", "symmetric", "direction", "depthDir", "depthFade",
            "heightScale", "useThemeColours", "dotSize", "dotShape", "fadeSpeed", "showRings",
            "fanFillStyle", "fanPointerStyle", "fanPeakArc",
            "polar_mode", "polar_wireShape", "polar_mirror", "polar_folds", "polar_bars",
            "polar_color", "polar_speed", "polar_react", "polar_glitch", "polar_reticle",
            "shaper", "resolution", "fftMode", "polar_fft", "fftWindow",
            "renderStyle", "cameraPreset", "camYaw", "camPitch", "camZoom", "silkFlow",
            "itemRoll", "itemWheel", "itemTuner", "toyEmojiBurst", "themeExclusive", "exclusiveVuBlocks"
        };
        return kAllowed.find (key.toStdString()) != kAllowed.end();
    }

    // ---- CRC-16/CCITT-FALSE ----
    uint16_t computeCrc16 (const uint8_t* data, size_t len, uint16_t seed = 0xFFFFu) noexcept
    {
        uint16_t crc = seed;
        for (size_t i = 0; i < len; ++i)
        {
            crc ^= (uint16_t) ((uint16_t) data[i] << 8);
            for (int b = 0; b < 8; ++b)
            {
                if (crc & 0x8000u)
                    crc = (uint16_t) ((crc << 1) ^ 0x1021u);
                else
                    crc = (uint16_t) (crc << 1);
            }
        }
        return crc;
    }

    // ---- URL-safe Base64 (no padding) ----
    constexpr char kB64Table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

    std::string base64UrlEncode (const uint8_t* data, size_t len)
    {
        std::string out;
        out.reserve ((len + 2) / 3 * 4);
        for (size_t i = 0; i < len; i += 3)
        {
            const uint32_t a = data[i];
            const uint32_t b = (i + 1 < len) ? data[i + 1] : 0u;
            const uint32_t c = (i + 2 < len) ? data[i + 2] : 0u;
            const uint32_t v = (a << 16) | (b << 8) | c;
            out += kB64Table[(v >> 18) & 63u];
            out += kB64Table[(v >> 12) & 63u];
            if (i + 1 < len) out += kB64Table[(v >> 6) & 63u];
            if (i + 2 < len) out += kB64Table[v & 63u];
        }
        return out;
    }

    int base64UrlValue (char ch) noexcept
    {
        if (ch >= 'A' && ch <= 'Z') return ch - 'A';
        if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
        if (ch >= '0' && ch <= '9') return ch - '0' + 52;
        if (ch == '-') return 62;
        if (ch == '_') return 63;
        return -1;
    }

    bool base64UrlDecode (const std::string& text, std::vector<uint8_t>& out)
    {
        out.clear();
        if (text.empty() || text.size() > kMaxInputChars)
            return false;
        const size_t rem = text.size() % 4;
        if (rem == 1)
            return false;

        out.reserve ((text.size() * 3) / 4);
        for (size_t i = 0; i < text.size(); i += 4)
        {
            const int v0 = base64UrlValue (text[i]);
            const int v1 = (i + 1 < text.size()) ? base64UrlValue (text[i + 1]) : -1;
            if (v0 < 0 || v1 < 0)
                return false;

            const bool has2 = (i + 2 < text.size());
            const bool has3 = (i + 3 < text.size());
            const int v2 = has2 ? base64UrlValue (text[i + 2]) : 0;
            const int v3 = has3 ? base64UrlValue (text[i + 3]) : 0;
            if ((has2 && v2 < 0) || (has3 && v3 < 0))
                return false;

            const uint32_t triple = ((uint32_t) v0 << 18)
                                  | ((uint32_t) v1 << 12)
                                  | ((uint32_t) v2 << 6)
                                  | (uint32_t) v3;
            out.push_back ((uint8_t) ((triple >> 16) & 0xFFu));
            if (has2) out.push_back ((uint8_t) ((triple >> 8) & 0xFFu));
            if (has3) out.push_back ((uint8_t) (triple & 0xFFu));
        }
        return true;
    }

    // ---- Compact Byte Writer / Reader ----
    class ByteWriter
    {
    public:
        void u8 (uint8_t v)   { buf_.push_back (v); }
        void u16 (uint16_t v)
        {
            buf_.push_back ((uint8_t) (v & 0xFFu));
            buf_.push_back ((uint8_t) ((v >> 8) & 0xFFu));
        }
        void u32 (uint32_t v)
        {
            buf_.push_back ((uint8_t) (v & 0xFFu));
            buf_.push_back ((uint8_t) ((v >> 8) & 0xFFu));
            buf_.push_back ((uint8_t) ((v >> 16) & 0xFFu));
            buf_.push_back ((uint8_t) ((v >> 24) & 0xFFu));
        }
        void bytes (const void* p, size_t n)
        {
            const auto* b = static_cast<const uint8_t*> (p);
            buf_.insert (buf_.end(), b, b + n);
        }
        void shortStr (const juce::String& s, uint8_t maxBytes)
        {
            std::string u = s.toStdString();
            if (u.size() > maxBytes)
            {
                // Trim cleanly on UTF-8 boundary
                size_t cut = maxBytes;
                while (cut > 0 && ((uint8_t) u[cut] & 0xC0u) == 0x80u)
                    --cut;
                u.resize (cut);
            }
            u8 ((uint8_t) u.size());
            if (! u.empty())
                bytes (u.data(), u.size());
        }

        const std::vector<uint8_t>& data() const noexcept { return buf_; }

    private:
        std::vector<uint8_t> buf_;
    };

    class ByteReader
    {
    public:
        ByteReader (const uint8_t* p, size_t n) : p_ (p), n_ (n) {}

        bool ok() const noexcept { return ! err_; }
        size_t remaining() const noexcept { return pos_ <= n_ ? (n_ - pos_) : 0; }

        uint8_t u8()
        {
            if (pos_ + 1 > n_) { err_ = true; return 0; }
            return p_[pos_++];
        }
        uint16_t u16()
        {
            if (pos_ + 2 > n_) { err_ = true; return 0; }
            const uint16_t v = (uint16_t) p_[pos_] | (uint16_t) ((uint16_t) p_[pos_ + 1] << 8);
            pos_ += 2;
            return v;
        }
        uint32_t u32()
        {
            if (pos_ + 4 > n_) { err_ = true; return 0; }
            const uint32_t v = (uint32_t) p_[pos_]
                             | ((uint32_t) p_[pos_ + 1] << 8)
                             | ((uint32_t) p_[pos_ + 2] << 16)
                             | ((uint32_t) p_[pos_ + 3] << 24);
            pos_ += 4;
            return v;
        }
        bool readBytes (void* dst, size_t len)
        {
            if (pos_ + len > n_) { err_ = true; return false; }
            std::memcpy (dst, p_ + pos_, len);
            pos_ += len;
            return true;
        }
        juce::String shortStr (uint8_t maxBytes)
        {
            const uint8_t len = u8();
            if (err_ || len > maxBytes || pos_ + len > n_)
            {
                err_ = true;
                return {};
            }
            std::string raw (reinterpret_cast<const char*> (p_ + pos_), len);
            pos_ += len;
            return juce::String::fromUTF8 (raw.data(), (int) raw.size());
        }

    private:
        const uint8_t* p_   = nullptr;
        size_t         n_   = 0;
        size_t         pos_ = 0;
        bool           err_ = false;
    };

    bool compressZlib (const std::vector<uint8_t>& raw, std::vector<uint8_t>& out)
    {
        out.clear();
        juce::MemoryOutputStream mos;
        {
            juce::GZIPCompressorOutputStream gz (&mos, 9, false,
                                                 juce::GZIPCompressorOutputStream::windowBitsRaw);
            if (! gz.write (raw.data(), raw.size()))
                return false;
            gz.flush();
        }
        if (mos.getDataSize() == 0)
            return false;
        out.resize (mos.getDataSize());
        std::memcpy (out.data(), mos.getData(), mos.getDataSize());
        return true;
    }

    bool decompressZlibBounded (const uint8_t* data, size_t len, std::vector<uint8_t>& out)
    {
        out.clear();
        if (data == nullptr || len == 0 || len > kMaxRawBodyBytes)
            return false;

        juce::MemoryInputStream mis (data, len, false);
        juce::GZIPDecompressorInputStream gz (&mis, false,
                                              juce::GZIPDecompressorInputStream::deflateFormat);
        uint8_t chunk[1024];
        while (! gz.isExhausted())
        {
            const int got = gz.read (chunk, (int) sizeof (chunk));
            if (got < 0)
                return false;
            if (got == 0)
                break;
            if (out.size() + (size_t) got > kMaxRawBodyBytes)
                return false; // Anti-zip-bomb
            out.insert (out.end(), chunk, chunk + got);
        }
        return ! out.empty();
    }

    bool isVisualNonDefault (const MilkdropVisualState& v) noexcept
    {
        if (std::fabs (v.tint_r - 1.0f) > 0.01f || std::fabs (v.tint_g - 1.0f) > 0.01f
            || std::fabs (v.tint_b - 1.0f) > 0.01f || std::fabs (v.brightness - 1.0f) > 0.01f)
            return true;
        for (const auto& def : GetMilkdropEffectDefs())
            if (def.implemented && def.get (v))
                return true;
        return false;
    }

    juce::String buildDecodedSummary (const DecodedShortCode& d)
    {
        if (d.kind == DecodedShortCodeKind::workshopSteam
            || d.kind == DecodedShortCodeKind::workshopWeb)
            return y2k::trf ("Workshop Preset #{0}", juce::String (d.workshopItemId));
        if (d.kind != DecodedShortCodeKind::offlineSetup)
            return {};

        const auto& pkg = d.package;
        juce::String title = pkg.title.trim();
        if (title.isEmpty() && pkg.theme.present && pkg.theme.themeName.trim().isNotEmpty())
            title = pkg.theme.themeName.trim();
        if (title.isEmpty())
            title = y2k::tr ("Desk Setup");

        int modCount = 0;
        if (pkg.layoutTree.isValid())
        {
            for (int i = 0; i < pkg.layoutTree.getNumChildren(); ++i)
                if (pkg.layoutTree.getChild (i).hasType ("Module"))
                    ++modCount;
        }
        if (pkg.floatingTree.isValid())
        {
            for (int i = 0; i < pkg.floatingTree.getNumChildren(); ++i)
                if (pkg.floatingTree.getChild (i).hasType ("Module"))
                    ++modCount;
        }

        if (pkg.kind == PresetKind::paletteOnly)
            return y2k::trf ("'{0}' (Palette)", title);
        if (pkg.kind == PresetKind::layoutOnly)
            return y2k::trf ("'{0}' (Layout - {1} modules)", title, modCount);
        return y2k::trf ("'{0}' ({1} modules)", title, modCount);
    }

    bool isAsciiCaseInsensitivePrefixAt (const std::string& s, size_t pos, const char* prefix) noexcept
    {
        const size_t plen = std::strlen (prefix);
        if (pos + plen > s.size())
            return false;
        for (size_t i = 0; i < plen; ++i)
        {
            char a = s[pos + i];
            char b = prefix[i];
            if (a >= 'a' && a <= 'z') a = (char) (a - 'a' + 'A');
            if (b >= 'a' && b <= 'z') b = (char) (b - 'a' + 'A');
            if (a != b)
                return false;
        }
        return true;
    }

    bool isBase64UrlChar (char ch) noexcept
    {
        return (ch >= 'A' && ch <= 'Z')
            || (ch >= 'a' && ch <= 'z')
            || (ch >= '0' && ch <= '9')
            || ch == '-' || ch == '_';
    }

    bool tryDecodeOfflineToken (const std::string& canonicalToken,
                                PresetPackage& outPkg,
                                juce::String& outError)
    {
        constexpr const char* kPrefix = "Y2K-SET://1-";
        const size_t prefixLen = std::strlen (kPrefix);
        if (canonicalToken.size() <= prefixLen + 4
            || canonicalToken.compare (0, prefixLen, kPrefix) != 0)
        {
            outError = "Unsupported short code version or prefix.";
            return false;
        }

        std::vector<uint8_t> wire;
        if (! base64UrlDecode (canonicalToken.substr (prefixLen), wire) || wire.size() < 4)
        {
            outError = "Invalid Base64url encoding in desk short code.";
            return false;
        }

        const uint8_t flags = wire[0];
        const uint16_t storedCrc = (uint16_t) wire[1] | (uint16_t) ((uint16_t) wire[2] << 8);
        const uint8_t* payloadPtr = wire.data() + 3;
        const size_t   payloadLen = wire.size() - 3;

        uint16_t calcCrc = computeCrc16 (&flags, 1, 0xFFFFu);
        calcCrc = computeCrc16 (payloadPtr, payloadLen, calcCrc);
        if (calcCrc != storedCrc)
        {
            outError = "Desk short code checksum mismatch (code may be incomplete or corrupted).";
            return false;
        }

        std::vector<uint8_t> body;
        if (flags & 0x01u)
        {
            if (! decompressZlibBounded (payloadPtr, payloadLen, body))
            {
                outError = "Failed to decompress desk short code payload.";
                return false;
            }
        }
        else
        {
            body.assign (payloadPtr, payloadPtr + payloadLen);
        }

        ByteReader r (body.data(), body.size());
        PresetPackage pkg;
        pkg.schemaVersion = Limits::kSchemaVersion;
        const int kindRaw = (flags >> 1) & 0x03;
        if (kindRaw > 2)
        {
            outError = "Invalid preset kind inside desk short code.";
            return false;
        }
        pkg.kind          = static_cast<PresetKind> (kindRaw);
        const bool hasTheme    = (flags & 0x08u) != 0;
        const bool hasLayout   = (flags & 0x10u) != 0;
        const bool hasFloating = (flags & 0x20u) != 0;
        const bool hasMilkdrop = (flags & 0x40u) != 0;
        pkg.chromeHidden       = (flags & 0x80u) != 0;

        const uint8_t headerExt = r.u8();
        const uint8_t stickMeta = r.u8();
        const uint8_t optMask   = r.u8();
        pkg.refCanvasW = juce::jlimit (240, 8192, (int) r.u16());
        pkg.refCanvasH = juce::jlimit (120, 4320, (int) r.u16());

        pkg.windowMode    = static_cast<WindowMode>   (juce::jlimit (0, 5, (int) (headerExt & 0x07u)));
        pkg.windowAnchor  = static_cast<WindowAnchor> (juce::jlimit (0, 4, (int) ((headerExt >> 3) & 0x07u)));
        pkg.isStickLayout = (headerExt & 0x40u) != 0;
        const bool hasTitle = (headerExt & 0x80u) != 0;

        pkg.stickEdge      = (int) (stickMeta & 0x03u);
        pkg.stickThickness = (int) ((stickMeta >> 2) & 0x3Fu) * 8;

        if (optMask & 0x01u)
        {
            pkg.refWorkW = juce::jlimit (0, 16384, (int) r.u16());
            pkg.refWorkH = juce::jlimit (0, 8640,  (int) r.u16());
        }
        if (hasTitle)
            pkg.title = r.shortStr (kMaxShortTitleBytes);

        if (! r.ok())
        {
            outError = "Truncated desk short code header.";
            return false;
        }

        if (hasTheme)
        {
            const uint8_t tFlags = r.u8();
            pkg.theme.present     = true;
            pkg.theme.isCustom    = (tFlags & 0x01u) != 0;
            pkg.theme.includeSkin = (tFlags & 0x02u) != 0;
            pkg.theme.decorActive = (tFlags & 0x04u) != 0;
            const bool hasBackdropHint = (tFlags & 0x08u) != 0;
            const bool hasBackdropMask = (tFlags & 0x10u) != 0;
            const bool hasThemeName    = (tFlags & 0x20u) != 0;
            const bool hasOpacity      = (tFlags & 0x40u) != 0;
            const bool hasSpecBin      = (tFlags & 0x80u) != 0;

            pkg.theme.themeId = juce::jlimit (0, 64, (int) r.u8());
            pkg.theme.skinId  = (int) r.u8(); // Resolve the original ID after the optional suffix.

            if (pkg.theme.decorActive)
            {
                const uint8_t dByte = r.u8();
                pkg.theme.presetPattern = juce::jlimit (-1, y2kpal::kPatternCount - 1, (int) (dByte & 0x0Fu));
                pkg.theme.presetIcon    = juce::jlimit (-1, y2kpal::kTitleIconCount - 1, (int) ((dByte >> 4) & 0x0Fu));
            }
            if (hasOpacity)
            {
                const uint8_t op = r.u8();
                pkg.theme.transparentOpacity = juce::jlimit (0.15f, 1.0f, (float) op / 255.0f);
            }
            if (hasBackdropHint)
            {
                const uint8_t bh = r.u8();
                if (bh == 1)      pkg.theme.backdropHint = "normal";
                else if (bh == 2) pkg.theme.backdropHint = "transparent";
                else if (bh == 3) pkg.theme.backdropHint = "green_screen";
            }
            if (hasBackdropMask)
            {
                pkg.theme.backdropVisMask = (int) (r.u8() & 0x3Fu);
            }
            if (hasSpecBin)
            {
                std::string specBin (33, '\0');
                if (! r.readBytes (specBin.data(), 33))
                {
                    outError = "Truncated theme palette inside desk short code.";
                    return false;
                }
                y2kpal::ThemeSpec spec;
                if (! y2kpal::ThemeSpec::fromBinary (specBin, spec))
                {
                    outError = "Invalid ThemeSpec binary inside desk short code.";
                    return false;
                }
                pkg.theme.shareCode = juce::String (spec.shareCode());
            }
            if (hasThemeName)
                pkg.theme.themeName = r.shortStr (kMaxThemeNameBytes);

            if (! r.ok())
            {
                outError = "Truncated theme block inside desk short code.";
                return false;
            }
        }

        std::array<juce::ValueTree, kDockedSlots> dockedSlots;
        if (hasLayout)
        {
            const uint8_t layoutFlags = r.u8();
            const bool wideCoords = (layoutFlags & 0x01u) != 0;
            const bool gridVis    = (layoutFlags & 0x02u) != 0;
            const uint8_t count   = r.u8();
            if (count > Limits::kMaxModules)
            {
                outError = "Module count exceeds safety ceiling.";
                return false;
            }

            juce::ValueTree layout ("PBEQ_Layout");
            if (gridVis)
                layout.setProperty ("gridVisible", true, nullptr);

            for (int i = 0; i < (int) count; ++i)
            {
                const uint8_t typeRaw   = r.u8();
                const bool    hasState  = (typeRaw & 0x80u) != 0;
                const uint8_t typeCode  = (uint8_t) (typeRaw & 0x7Fu);

                juce::String typeStr;
                if (typeCode == 0x7Fu)
                {
                    typeStr = r.shortStr (32);
                    if (! isKnownModuleTypeString (typeStr))
                    {
                        outError = "Unknown module type name in desk short code.";
                        return false;
                    }
                }
                else if (typeCode < kNumModuleTypeCodes)
                    typeStr = kModuleTypeTable[typeCode];
                else
                {
                    outError = "Unknown module type code in desk short code.";
                    return false;
                }

                int mx = 0, my = 0, mw = 320, mh = 220;
                if (wideCoords)
                {
                    mx = (int) r.u16();
                    my = (int) r.u16();
                    mw = (int) r.u16();
                    mh = (int) r.u16();
                }
                else
                {
                    mx = (int) r.u8() * 8;
                    my = (int) r.u8() * 8;
                    mw = (int) r.u8() * 8;
                    mh = (int) r.u8() * 8;
                }

                juce::ValueTree stateTree;
                if (hasState)
                {
                    const uint8_t propCount = r.u8();
                    if (propCount > kMaxStatePropsPerMod)
                    {
                        outError = "Module state property count exceeds limit.";
                        return false;
                    }
                    stateTree = juce::ValueTree ("state");
                    for (int p = 0; p < (int) propCount; ++p)
                    {
                        const auto k = r.shortStr (kMaxStateKeyBytes);
                        const auto v = r.shortStr (kMaxStateValBytes);
                        if (typeStr == "vu_meter" && k == vuDisplayKey)
                            decodeVuDisplay (stateTree, v);
                        else if (typeStr == "vu_meter" && (k == vuCaptions[0] || k == vuCaptions[1]))
                            stateTree.setProperty (juce::Identifier (k), vuCaption (v), nullptr);
                        else if (isSafeVisualStatePropKey (k))
                        {
                            if (k == "presetFileName" && ! isSafeMilkdropPresetFileName (v))
                                continue;
                            stateTree.setProperty (juce::Identifier (k), v, nullptr);
                        }
                        else unpackVisualGroup (typeStr, stateTree, k, v);
                    }
                }

                if (! r.ok())
                {
                    outError = "Truncated layout module block.";
                    return false;
                }

                // VirtuPet is an independent companion feature decoupled from desk short codes;
                // bytes were already consumed cleanly above to preserve legacy wire stream alignment.
                if (isVirtuPetModuleType (typeStr))
                    continue;

                juce::ValueTree m ("Module");
                m.setProperty ("type", typeStr, nullptr);
                m.setProperty ("id",   juce::String (layout.getNumChildren() + 1), nullptr);
                m.setProperty ("x",    juce::jlimit (0, 16384, mx), nullptr);
                m.setProperty ("y",    juce::jlimit (0, 16384, my), nullptr);
                m.setProperty ("w",    juce::jlimit (50, 16384, mw), nullptr);
                m.setProperty ("h",    juce::jlimit (50, 16384, mh), nullptr);
                if (stateTree.isValid() && stateTree.getNumProperties() > 0)
                    m.appendChild (sanitizeModuleStateForShare (typeStr, stateTree), nullptr);
                layout.appendChild (m, nullptr);
                dockedSlots[(size_t) i] = m;
                if (! pkg.moduleTypes.contains (typeStr))
                    pkg.moduleTypes.add (typeStr);
            }
            pkg.layoutTree = layout;
        }

        // Keep the original wire indices even when a retired pet record is skipped.
        std::array<juce::ValueTree, kMaxFloatingSlots> floatingSlots;
        if (hasFloating)
        {
            const uint8_t fCount = r.u8();
            if (fCount > kMaxFloatingSlots)
            {
                outError = "Floating module count exceeds safety ceiling.";
                return false;
            }
            juce::ValueTree fl ("PBEQ_FloatingModules");
            for (int i = 0; i < (int) fCount; ++i)
            {
                const uint8_t typeCode = r.u8();
                juce::String typeStr;
                if (typeCode == 0xFFu)
                {
                    typeStr = r.shortStr (32);
                    if (! isKnownModuleTypeString (typeStr))
                    {
                        outError = "Unknown floating module type name.";
                        return false;
                    }
                }
                else if (typeCode < kNumModuleTypeCodes)
                    typeStr = kModuleTypeTable[typeCode];
                else
                {
                    outError = "Unknown floating module type code.";
                    return false;
                }
                const uint8_t rx = r.u8();
                const uint8_t ry = r.u8();
                const int sw = juce::jlimit (50, 4096, (int) r.u16());
                const int sh = juce::jlimit (50, 4096, (int) r.u16());
                if (! r.ok())
                {
                    outError = "Truncated floating module block.";
                    return false;
                }

                // VirtuPet is decoupled from desk short codes: drop legacy floating pet records cleanly.
                if (isVirtuPetModuleType (typeStr))
                    continue;

                juce::ValueTree m ("Module");
                m.setProperty ("id",           "f" + juce::String (fl.getNumChildren() + 1), nullptr);
                m.setProperty ("floating",     true, nullptr);
                m.setProperty ("manualDetach", true, nullptr);
                m.setProperty ("type",         typeStr, nullptr);
                m.setProperty ("w",            sw, nullptr);
                m.setProperty ("h",            sh, nullptr);
                m.setProperty ("sw",           sw, nullptr);
                m.setProperty ("sh",           sh, nullptr);
                m.setProperty ("relScreenX",   (double) rx / 255.0, nullptr);
                m.setProperty ("relScreenY",   (double) ry / 255.0, nullptr);
                fl.appendChild (m, nullptr);
                floatingSlots[(size_t) i] = m;
                if (! pkg.moduleTypes.contains (typeStr))
                    pkg.moduleTypes.add (typeStr);
            }
            pkg.floatingTree = fl;
        }

        if (hasMilkdrop)
        {
            const uint8_t mdFlags = r.u8();
            if (mdFlags & 0x01u)
            {
                const auto pfn = r.shortStr (128).trim();
                if (isSafeMilkdropPresetFileName (pfn))
                    pkg.milkdrop.presetFileName = pfn;
            }
            if (mdFlags & 0x02u)
            {
                pkg.milkdrop.hasVisual         = true;
                pkg.milkdrop.visual            = MilkdropVisualState {};
                pkg.milkdrop.visual.tint_r     = (float) r.u8() * (2.0f / 255.0f);
                pkg.milkdrop.visual.tint_g     = (float) r.u8() * (2.0f / 255.0f);
                pkg.milkdrop.visual.tint_b     = (float) r.u8() * (2.0f / 255.0f);
                pkg.milkdrop.visual.brightness = (float) r.u8() * (4.0f / 255.0f);
                const uint32_t fxMask = r.u32();
                int bit = 0;
                for (const auto& def : GetMilkdropEffectDefs())
                {
                    if (def.implemented && bit < 32)
                    {
                        if ((fxMask & (1u << bit)) != 0)
                            def.set (pkg.milkdrop.visual, true);
                        ++bit;
                    }
                }
            }
            if (mdFlags & 0x08u)
            {
                if (! pkg.milkdrop.hasVisual)
                {
                    pkg.milkdrop.hasVisual = true;
                    pkg.milkdrop.visual    = MilkdropVisualState {};
                }
                pkg.milkdrop.visual.follow_theme = true;
            }
            if (mdFlags & 0x04u)
            {
                pkg.milkdrop.hasWave = true;
                pkg.milkdrop.wave    = MilkdropWaveState {};
                const uint8_t wf = r.u8();
                pkg.milkdrop.wave.enabled  = (wf & 0x01u) != 0;
                pkg.milkdrop.wave.usedots  = (wf & 0x02u) != 0;
                pkg.milkdrop.wave.thick    = (wf & 0x04u) != 0;
                pkg.milkdrop.wave.additive = (wf & 0x08u) != 0;
                pkg.milkdrop.wave.brighten = (wf & 0x10u) != 0;
                pkg.milkdrop.wave.mode     = juce::jlimit (0, 15, (int) r.u8());
                pkg.milkdrop.wave.r        = (float) r.u8() / 255.0f;
                pkg.milkdrop.wave.g        = (float) r.u8() / 255.0f;
                pkg.milkdrop.wave.b        = (float) r.u8() / 255.0f;
                pkg.milkdrop.wave.a        = (float) r.u8() * (4.0f / 255.0f);
            }
            if (! r.ok())
            {
                outError = "Truncated MilkDrop block inside desk short code.";
                return false;
            }
        }

        // Optional tag/value pairs follow every variable-length block. v1 readers
        // stop before the suffix, or after the first V pair. Ignore unknown pairs.
        // Layout-only codes can carry E even when there is no theme block.
        while (r.remaining() >= 2)
        {
            const auto tag = r.u8();
            const int value = (int) r.u8();
            if (hasTheme && tag == kSkinVariantTag)
                pkg.theme.skinVariant = value;
            else if (hasTheme && tag == kFollowThemeIconTag && value <= 1)
                pkg.theme.followThemeIcon = value;
            else if (tag == kPlotDirectionTag || tag == kPlotOrderTag)
            {
                const auto slot = (size_t) (value & 63);
                const int setting = value >> 6;
                auto& m = slot < kDockedSlots ? dockedSlots[slot] : floatingSlots[slot - kDockedSlots];
                if (! m.isValid() || setting == 0) continue;
                const auto type = m.getProperty ("type").toString();
                if (tag == kPlotDirectionTag)
                {
                    if (isSpectrumPlot (type) || type == "waveform" || type == "spectrogram")
                        m.getOrCreateChildWithName ("state", nullptr).setProperty ("direction", setting, nullptr);
                }
                else if (type == "waveform")
                {
                    auto state = m.getOrCreateChildWithName ("state", nullptr);
                    if (setting & 1) state.setProperty ("swapChannels", true, nullptr);
                    if (setting & 2) state.setProperty ("dual", true, nullptr);
                }
                else if (setting == 1 && (isSpectrumPlot (type) || type == "spectrogram" || type == "spectrogram3d"))
                    m.getOrCreateChildWithName ("state", nullptr).setProperty ("freqOrder", 1, nullptr);
            }
            else if (tag == kFloatingStyleTag && hasFloating)
            {
                if ((value & ~(kFloatingSlotMask | kFloatingExclusive | kFloatingVuBlocks)) != 0)
                    continue;
                auto& m = floatingSlots[value & kFloatingSlotMask];
                if (! m.isValid())
                    continue;
                const bool exclusive = (value & kFloatingExclusive) != 0;
                const bool blocks = (value & kFloatingVuBlocks) != 0 && m.getProperty ("type").toString() == "vu_meter";
                if (exclusive || blocks)
                {
                    auto state = m.getOrCreateChildWithName ("state", nullptr);
                    if (exclusive) state.setProperty ("themeExclusive", true, nullptr);
                    if (blocks) state.setProperty ("exclusiveVuBlocks", true, nullptr);
                }
            }
        }
        if (hasTheme)
            pkg.theme.resolveImportedSkin();

        if (pkg.kind == PresetKind::paletteOnly && ! pkg.theme.present)
        {
            outError = "Palette short code is missing theme data.";
            return false;
        }
        if (pkg.kind == PresetKind::layoutOnly && ! pkg.layoutTree.isValid())
        {
            outError = "Layout short code is missing layout data.";
            return false;
        }

        outPkg = std::move (pkg);
        return true;
    }

} // namespace

int packBackdropVisibilityMask (bool appTitleBar,
                                bool bottomToolbar,
                                bool canvasBackdrop,
                                bool moduleChrome,
                                bool moduleBackplate,
                                bool moduleGuides) noexcept
{
    int mask = 0;
    if (appTitleBar)     mask |= (1 << 0);
    if (bottomToolbar)   mask |= (1 << 1);
    if (canvasBackdrop)  mask |= (1 << 2);
    if (moduleChrome)    mask |= (1 << 3);
    if (moduleBackplate) mask |= (1 << 4);
    if (moduleGuides)    mask |= (1 << 5);
    return mask;
}

juce::String makeWorkshopPointerCode (bool isSteamSource, uint64_t itemId)
{
    if (itemId == 0)
        return {};
    return juce::String (isSteamSource ? "Y2K-WKS://S" : "Y2K-WKS://W")
         + juce::String ((juce::uint64) itemId);
}

ShortCodeEncodeResult encodeDeskShortCode (const PresetPackage& pkg)
{
    ShortCodeEncodeResult res;

    // Detect heavy binary assets omitted from pure-text codes so UI can advise cleanly
    if (! pkg.stickers.empty())
        res.omittedStickers = true;
    if (pkg.layoutTree.isValid())
    {
        for (int i = 0; i < pkg.layoutTree.getNumChildren(); ++i)
        {
            const auto child = pkg.layoutTree.getChild (i);
            if (child.hasType ("Perler"))
                res.omittedStickers = true;
            else if (child.hasType ("Module") && child.getProperty ("type").toString() == "winamp_player")
            {
                const auto st = child.getChildWithName ("state");
                if (st.isValid() && st.getProperty ("workshopSkinRelPath").toString().isNotEmpty())
                    res.omittedWinampSkins = true;
            }
        }
    }
    if (! pkg.winampSkins.empty())
        res.omittedWinampSkins = true;

    const bool hasTheme = pkg.theme.present && pkg.kind != PresetKind::layoutOnly;

    std::vector<juce::ValueTree> mods;
    if (pkg.kind != PresetKind::paletteOnly && pkg.layoutTree.isValid())
    {
        for (int i = 0; i < pkg.layoutTree.getNumChildren() && (int) mods.size() < Limits::kMaxModules; ++i)
        {
            const auto child = pkg.layoutTree.getChild (i);
            if (child.hasType ("Module")
                && ! isVirtuPetModuleType (child.getProperty ("type").toString().trim()))
                mods.push_back (child);
        }
    }

    std::vector<juce::ValueTree> floats;
    if (pkg.kind != PresetKind::paletteOnly && pkg.floatingTree.isValid())
    {
        for (int i = 0; i < pkg.floatingTree.getNumChildren() && floats.size() < kMaxFloatingSlots; ++i)
        {
            const auto child = pkg.floatingTree.getChild (i);
            if (child.hasType ("Module")
                && ! isVirtuPetModuleType (child.getProperty ("type").toString().trim()))
                floats.push_back (child);
        }
    }

    const bool hasLayout   = ! mods.empty();
    const bool hasFloating = ! floats.empty();
    const bool hasMdPreset      = isSafeMilkdropPresetFileName (pkg.milkdrop.presetFileName);
    const bool hasMdVis         = pkg.milkdrop.hasVisual && isVisualNonDefault (pkg.milkdrop.visual);
    const bool hasMdFollowTheme = pkg.milkdrop.hasVisual && pkg.milkdrop.visual.follow_theme;
    const bool hasMdWave        = pkg.milkdrop.hasWave && pkg.milkdrop.wave.enabled;
    const bool hasMilkdrop      = pkg.kind != PresetKind::paletteOnly
                               && (hasMdPreset || hasMdVis || hasMdFollowTheme || hasMdWave);

    if (! hasTheme && ! hasLayout && ! hasFloating)
    {
        res.errorMessage = "Nothing to encode in desk short code.";
        return res;
    }

    ByteWriter w;

    // Header
    const juce::String cleanTitle = pkg.title.trim();
    const bool hasTitle = cleanTitle.isNotEmpty();
    uint8_t headerExt = (uint8_t) ((int) pkg.windowMode & 0x07)
                      | (uint8_t) (((int) pkg.windowAnchor & 0x07) << 3)
                      | (uint8_t) (pkg.isStickLayout ? 0x40u : 0u)
                      | (uint8_t) (hasTitle ? 0x80u : 0u);
    uint8_t stickMeta = (uint8_t) (juce::jlimit (0, 3, pkg.stickEdge) & 0x03)
                      | (uint8_t) ((juce::jlimit (0, 63, pkg.stickThickness / 8) & 0x3F) << 2);
    const bool hasRefWork = (pkg.refWorkW > 0 && pkg.refWorkH > 0);
    uint8_t optMask = hasRefWork ? 0x01u : 0x00u;

    w.u8 (headerExt);
    w.u8 (stickMeta);
    w.u8 (optMask);
    w.u16 ((uint16_t) juce::jlimit (240, 8192, pkg.refCanvasW));
    w.u16 ((uint16_t) juce::jlimit (120, 4320, pkg.refCanvasH));
    if (hasRefWork)
    {
        w.u16 ((uint16_t) juce::jlimit (0, 16384, pkg.refWorkW));
        w.u16 ((uint16_t) juce::jlimit (0, 8640,  pkg.refWorkH));
    }
    if (hasTitle)
        w.shortStr (cleanTitle, kMaxShortTitleBytes);

    // Theme block
    if (hasTheme)
    {
        y2kpal::ThemeSpec spec;
        const bool hasSpec = pkg.theme.shareCode.isNotEmpty()
                          && y2kpal::ThemeSpec::fromShareCode (pkg.theme.shareCode.toStdString(), spec);
        const bool writeSpecBin = hasSpec && (pkg.theme.isCustom || pkg.kind == PresetKind::paletteOnly);

        uint8_t bhEnum = 0;
        if (pkg.theme.backdropHint.equalsIgnoreCase ("normal"))             bhEnum = 1;
        else if (pkg.theme.backdropHint.equalsIgnoreCase ("transparent"))   bhEnum = 2;
        else if (pkg.theme.backdropHint.equalsIgnoreCase ("green_screen"))  bhEnum = 3;

        const bool hasMask    = (pkg.theme.backdropVisMask >= 0 && pkg.theme.backdropVisMask <= 63);
        const bool hasOpacity = std::fabs (pkg.theme.transparentOpacity - 1.0f) > 0.005f;
        const bool hasTName   = pkg.theme.isCustom && pkg.theme.themeName.trim().isNotEmpty();

        uint8_t tFlags = (pkg.theme.isCustom    ? 0x01u : 0u)
                       | (pkg.theme.includeSkin ? 0x02u : 0u)
                       | (pkg.theme.decorActive ? 0x04u : 0u)
                       | (bhEnum != 0           ? 0x08u : 0u)
                       | (hasMask               ? 0x10u : 0u)
                       | (hasTName              ? 0x20u : 0u)
                       | (hasOpacity            ? 0x40u : 0u)
                       | (writeSpecBin          ? 0x80u : 0u);
        w.u8 (tFlags);
        w.u8 ((uint8_t) juce::jlimit (0, 64, pkg.theme.themeId));
        w.u8 ((uint8_t) juce::jlimit (0, 32, pkg.theme.skinId));

        if (pkg.theme.decorActive)
        {
            const uint8_t pat = (uint8_t) juce::jlimit (0, 15, pkg.theme.presetPattern);
            const uint8_t ico = (uint8_t) juce::jlimit (0, 15, pkg.theme.presetIcon);
            w.u8 ((uint8_t) ((pat & 0x0Fu) | ((ico & 0x0Fu) << 4)));
        }
        if (hasOpacity)
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.theme.transparentOpacity * 255.0f)));
        if (bhEnum != 0)
            w.u8 (bhEnum);
        if (hasMask)
            w.u8 ((uint8_t) (pkg.theme.backdropVisMask & 0x3F));
        if (writeSpecBin)
        {
            const std::string bin = spec.toBinary();
            w.bytes (bin.data(), 33);
        }
        if (hasTName)
            w.shortStr (pkg.theme.themeName.trim(), kMaxThemeNameBytes);
    }

    // Layout modules block
    if (hasLayout)
    {
        bool wideCoords = false;
        for (const auto& m : mods)
        {
            const int x = (int) m.getProperty ("x", 0);
            const int y = (int) m.getProperty ("y", 0);
            const int mw = (int) m.getProperty ("w", 320);
            const int mh = (int) m.getProperty ("h", 220);
            if (x < 0 || y < 0 || x > 2040 || y > 2040 || mw > 2040 || mh > 2040
                || (x % 8) != 0 || (y % 8) != 0 || (mw % 8) != 0 || (mh % 8) != 0)
            {
                wideCoords = true;
                break;
            }
        }
        const bool gridVis = (bool) pkg.layoutTree.getProperty ("gridVisible", false);
        w.u8 ((uint8_t) ((wideCoords ? 0x01u : 0u) | (gridVis ? 0x02u : 0u)));
        w.u8 ((uint8_t) mods.size());

        for (const auto& m : mods)
        {
            const auto typeStr = m.getProperty ("type").toString().trim();
            const uint8_t code = moduleTypeToCode (typeStr);

            // Collect compact allowlisted visual state props
            std::vector<std::pair<juce::String, juce::String>> props;
            const auto rawState = m.getChildWithName ("state");
            const auto st = typeStr == "vu_meter" ? sanitizeModuleStateForShare (typeStr, rawState) : rawState;
            if (st.isValid())
            {
                // Prioritise the selected style within the fixed v1 property budget.
                if ((bool) st.getProperty ("themeExclusive", false))
                    props.emplace_back ("themeExclusive", "1");
                if (typeStr == "vu_meter")
                {
                    if ((bool) st.getProperty ("exclusiveVuBlocks", false))
                        props.emplace_back ("exclusiveVuBlocks", "1");
                    const auto display = encodeVuDisplay (st);
                    if (display.isNotEmpty()) props.emplace_back (vuDisplayKey, display);
                    // Only the two user-authored meter labels may leave this
                    // module. Never copy live track metadata or a local path.
                    for (auto caption : vuCaptions)
                    {
                        const auto value = vuCaption (st.getProperty (caption).toString());
                        if (value.isNotEmpty()) props.emplace_back (caption, value);
                    }
                }
                for (const auto& group : visualGroups)
                    if (typeStr == group.module)
                    {
                        const auto text = packVisualGroup (group, st);
                        if (text.isNotEmpty()) props.emplace_back (group.key, text);
                    }
                for (int p = 0; p < st.getNumProperties() && (int) props.size() < kMaxStatePropsPerMod; ++p)
                {
                    const auto k = st.getPropertyName (p).toString();
                    if (k == "direction" && isSpectrumPlot (typeStr)) continue; // v1 suffix, see below
                    if (k == "themeExclusive" || k == "exclusiveVuBlocks" || ! isSafeVisualStatePropKey (k))
                        continue;
                    const auto v = st.getProperty (st.getPropertyName (p)).toString().trim();
                    if (v.isEmpty() || v.getNumBytesAsUTF8() > kMaxStateValBytes)
                        continue;
                    if (k == "presetFileName" && ! isSafeMilkdropPresetFileName (v))
                        continue;
                    props.emplace_back (k, v);
                }
            }

            const uint8_t typeField = (uint8_t) ((code == 0xFFu ? 0x7Fu : (code & 0x7Fu))
                                                 | (props.empty() ? 0u : 0x80u));
            w.u8 (typeField);
            if (code == 0xFFu)
                w.shortStr (typeStr, 32);

            const int mx = juce::jlimit (0, 16384, (int) m.getProperty ("x", 0));
            const int my = juce::jlimit (0, 16384, (int) m.getProperty ("y", 0));
            const int mw = juce::jlimit (50, 16384, (int) m.getProperty ("w", 320));
            const int mh = juce::jlimit (50, 16384, (int) m.getProperty ("h", 220));
            if (wideCoords)
            {
                w.u16 ((uint16_t) mx);
                w.u16 ((uint16_t) my);
                w.u16 ((uint16_t) mw);
                w.u16 ((uint16_t) mh);
            }
            else
            {
                w.u8 ((uint8_t) (mx / 8));
                w.u8 ((uint8_t) (my / 8));
                w.u8 ((uint8_t) (mw / 8));
                w.u8 ((uint8_t) (mh / 8));
            }

            if (! props.empty())
            {
                w.u8 ((uint8_t) props.size());
                for (const auto& kv : props)
                {
                    w.shortStr (kv.first,  kMaxStateKeyBytes);
                    w.shortStr (kv.second, kMaxStateValBytes);
                }
            }
        }
    }

    // Floating modules block
    if (hasFloating)
    {
        w.u8 ((uint8_t) floats.size());
        for (const auto& m : floats)
        {
            const auto typeStr = m.getProperty ("type").toString().trim();
            const uint8_t code = moduleTypeToCode (typeStr);
            w.u8 (code);
            if (code == 0xFFu)
                w.shortStr (typeStr, 32);
            const double rx = juce::jlimit (0.0, 1.0, (double) m.getProperty ("relScreenX", 0.5));
            const double ry = juce::jlimit (0.0, 1.0, (double) m.getProperty ("relScreenY", 0.5));
            const int sw = juce::jlimit (50, 4096, (int) m.getProperty ("sw", m.getProperty ("w", 320)));
            const int sh = juce::jlimit (50, 4096, (int) m.getProperty ("sh", m.getProperty ("h", 220)));
            w.u8 ((uint8_t) std::round (rx * 255.0));
            w.u8 ((uint8_t) std::round (ry * 255.0));
            w.u16 ((uint16_t) sw);
            w.u16 ((uint16_t) sh);
        }
    }

    // Milkdrop block
    if (hasMilkdrop)
    {
        uint8_t mdFlags = (hasMdPreset      ? 0x01u : 0u)
                        | (hasMdVis         ? 0x02u : 0u)
                        | (hasMdWave        ? 0x04u : 0u)
                        | (hasMdFollowTheme ? 0x08u : 0u);
        w.u8 (mdFlags);
        if (hasMdPreset)
            w.shortStr (pkg.milkdrop.presetFileName.trim(), 128);
        if (hasMdVis)
        {
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.milkdrop.visual.tint_r * (255.0f / 2.0f))));
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.milkdrop.visual.tint_g * (255.0f / 2.0f))));
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.milkdrop.visual.tint_b * (255.0f / 2.0f))));
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.milkdrop.visual.brightness * (255.0f / 4.0f))));
            uint32_t fxMask = 0;
            int bit = 0;
            for (const auto& def : GetMilkdropEffectDefs())
            {
                if (def.implemented && bit < 32)
                {
                    if (def.get (pkg.milkdrop.visual))
                        fxMask |= (1u << bit);
                    ++bit;
                }
            }
            w.u32 (fxMask);
        }
        if (hasMdWave)
        {
            uint8_t wf = (pkg.milkdrop.wave.enabled  ? 0x01u : 0u)
                       | (pkg.milkdrop.wave.usedots  ? 0x02u : 0u)
                       | (pkg.milkdrop.wave.thick    ? 0x04u : 0u)
                       | (pkg.milkdrop.wave.additive ? 0x08u : 0u)
                       | (pkg.milkdrop.wave.brighten ? 0x10u : 0u);
            w.u8 (wf);
            w.u8 ((uint8_t) juce::jlimit (0, 15, pkg.milkdrop.wave.mode));
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.milkdrop.wave.r * 255.0f)));
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.milkdrop.wave.g * 255.0f)));
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.milkdrop.wave.b * 255.0f)));
            w.u8 ((uint8_t) juce::jlimit (0, 255, (int) std::round (pkg.milkdrop.wave.a * (255.0f / 4.0f))));
        }
    }

    // V must come first for existing variant-aware readers. I is independent
    // of the skin so a palette can retain its icon preference without a skin.
    if (hasTheme && pkg.theme.usesSkinVariant() && (pkg.theme.skinVariant == 0 || pkg.theme.skinVariant == 1))
    {
        w.u8 (kSkinVariantTag);
        w.u8 ((uint8_t) pkg.theme.skinVariant);
    }
    if (hasTheme && (pkg.theme.followThemeIcon == 0 || pkg.theme.followThemeIcon == 1))
    {
        w.u8 (kFollowThemeIconTag);
        w.u8 ((uint8_t) pkg.theme.followThemeIcon);
    }

    // Leave older short codes byte-identical when no floating styles are set.
    // Filtering to these two bits also excludes paths, captions and live metadata.
    for (size_t i = 0; i < floats.size(); ++i)
    {
        const auto& m = floats[i];
        const auto state = m.getChildWithName ("state");
        uint8_t flags = 0;
        if ((bool) state.getProperty ("themeExclusive", false))
            flags |= kFloatingExclusive;
        if (m.getProperty ("type").toString().trim() == "vu_meter" && (bool) state.getProperty ("exclusiveVuBlocks", false))
            flags |= kFloatingVuBlocks;
        if (flags != 0)
        {
            w.u8 (kFloatingStyleTag);
            w.u8 ((uint8_t) (i | flags));
        }
    }

    const auto writePlot = [&] (const juce::ValueTree& m, size_t slot, bool floating)
    {
        const auto state = m.getChildWithName ("state");
        if (! state.isValid()) return;
        const auto type = m.getProperty ("type").toString().trim();
        const bool wave = type == "waveform";
        const bool spectrum = isSpectrumPlot (type);
        // Docked waterfall/waveform directions already have a legacy property.
        if (spectrum || (floating && (wave || type == "spectrogram")))
        {
            const int dir = juce::jlimit (0, 3, (int) state.getProperty ("direction", 0));
            if (dir != 0)
            {
                w.u8 (kPlotDirectionTag);
                w.u8 ((uint8_t) (slot | (dir << 6)));
            }
        }
        int order = 0;
        if (wave)
            order = ((bool) state.getProperty ("swapChannels", false) ? 1 : 0)
                  | (floating && (bool) state.getProperty ("dual", false) ? 2 : 0);
        else if (spectrum || type == "spectrogram" || type == "spectrogram3d")
            order = (int) state.getProperty ("freqOrder", 0) > 0 ? 1 : 0;
        if (order != 0)
        {
            w.u8 (kPlotOrderTag);
            w.u8 ((uint8_t) (slot | (order << 6)));
        }
    };
    for (size_t i = 0; i < mods.size(); ++i)   writePlot (mods[i], i, false);
    for (size_t i = 0; i < floats.size(); ++i) writePlot (floats[i], kDockedSlots + i, true);

    const auto& rawBody = w.data();
    std::vector<uint8_t> compressed;
    const bool useCompress = compressZlib (rawBody, compressed)
                          && compressed.size() + 2 < rawBody.size();
    const auto& chosenBody = useCompress ? compressed : rawBody;

    if (chosenBody.size() > kMaxEncodedBodyBytes)
    {
        res.errorMessage = "Desk setup is too complex for a pure-text short code; publish to Workshop instead.";
        return res;
    }

    uint8_t flags = (useCompress         ? 0x01u : 0u)
                  | (uint8_t) (((int) pkg.kind & 0x03) << 1)
                  | (hasTheme            ? 0x08u : 0u)
                  | (hasLayout           ? 0x10u : 0u)
                  | (hasFloating         ? 0x20u : 0u)
                  | (hasMilkdrop         ? 0x40u : 0u)
                  | (pkg.chromeHidden    ? 0x80u : 0u);

    uint16_t crc = computeCrc16 (&flags, 1, 0xFFFFu);
    crc = computeCrc16 (chosenBody.data(), chosenBody.size(), crc);

    std::vector<uint8_t> wire;
    wire.reserve (3 + chosenBody.size());
    wire.push_back (flags);
    wire.push_back ((uint8_t) (crc & 0xFFu));
    wire.push_back ((uint8_t) ((crc >> 8) & 0xFFu));
    wire.insert (wire.end(), chosenBody.begin(), chosenBody.end());

    res.ok              = true;
    res.code            = juce::String ("Y2K-SET://1-") + juce::String (base64UrlEncode (wire.data(), wire.size()));
    res.encodedModules  = (int) mods.size();
    res.encodedFloating = (int) floats.size();

    if (res.omittedStickers || res.omittedWinampSkins)
    {
        res.warningMessage = y2k::tr (
            "Short code copied! Custom stickers/Winamp skins are excluded from text codes - publish to Workshop for full asset sharing.");
    }
    return res;
}

juce::String extractShortCodeToken (const juce::String& noisyText)
{
    if (noisyText.isEmpty())
        return {};

    // Bound scan length so pasting a huge 10 MB clipboard text never stalls the UI thread
    const std::string utf8 = noisyText.substring (0, (int) (kMaxInputChars * 2)).toStdString();
    const size_t n = utf8.size();

    for (size_t i = 0; i < n; ++i)
    {
        if (utf8[i] != 'Y' && utf8[i] != 'y')
            continue;

        if (isAsciiCaseInsensitivePrefixAt (utf8, i, "Y2K-SET://"))
        {
            const size_t start = i + 10;
            size_t end = start;
            while (end < n && isBase64UrlChar (utf8[end]) && (end - start) < kMaxInputChars)
                ++end;
            if (end - start >= 8)
                return juce::String ("Y2K-SET://") + juce::String (utf8.substr (start, end - start));
        }
        else if (isAsciiCaseInsensitivePrefixAt (utf8, i, "Y2K-WKS://"))
        {
            const size_t start = i + 10;
            if (start + 2 <= n)
            {
                char src = utf8[start];
                if (src == 's') src = 'S';
                if (src == 'w') src = 'W';
                if (src == 'S' || src == 'W')
                {
                    size_t end = start + 1;
                    while (end < n && utf8[end] >= '0' && utf8[end] <= '9' && (end - (start + 1)) < 20)
                        ++end;
                    if (end > start + 1)
                        return juce::String ("Y2K-WKS://") + juce::String::charToString ((juce::juce_wchar) src)
                             + juce::String (utf8.substr (start + 1, end - (start + 1)));
                }
            }
        }
    }
    return {};
}

DecodedShortCode decodeDeskShortCode (const juce::String& rawOrNoisyText)
{
    DecodedShortCode out;
    if (rawOrNoisyText.trim().isEmpty())
    {
        out.errorMessage = "Empty desk short code.";
        return out;
    }

    const std::string utf8 = rawOrNoisyText.substring (0, (int) (kMaxInputChars * 2)).toStdString();
    const size_t n = utf8.size();
    juce::String lastError;

    for (size_t i = 0; i < n; ++i)
    {
        if (utf8[i] != 'Y' && utf8[i] != 'y')
            continue;

        if (isAsciiCaseInsensitivePrefixAt (utf8, i, "Y2K-SET://"))
        {
            const size_t start = i + 10;
            size_t end = start;
            while (end < n && isBase64UrlChar (utf8[end]) && (end - start) < kMaxInputChars)
                ++end;
            if (end - start >= 8)
            {
                const std::string tok = "Y2K-SET://" + utf8.substr (start, end - start);
                PresetPackage pkg;
                juce::String err;
                if (tryDecodeOfflineToken (tok, pkg, err))
                {
                    out.kind           = DecodedShortCodeKind::offlineSetup;
                    out.canonicalToken = juce::String (tok);
                    out.package        = std::move (pkg);
                    out.previewSummary = buildDecodedSummary (out);
                    return out;
                }
                lastError = err;
            }
        }
        else if (isAsciiCaseInsensitivePrefixAt (utf8, i, "Y2K-WKS://"))
        {
            const size_t start = i + 10;
            if (start + 2 <= n)
            {
                char src = utf8[start];
                if (src == 's') src = 'S';
                if (src == 'w') src = 'W';
                if (src == 'S' || src == 'W')
                {
                    size_t end = start + 1;
                    while (end < n && utf8[end] >= '0' && utf8[end] <= '9' && (end - (start + 1)) < 20)
                        ++end;
                    if (end > start + 1)
                    {
                        const std::string numStr = utf8.substr (start + 1, end - (start + 1));
                        uint64_t idVal = 0;
                        bool overflow = false;
                        for (char d : numStr)
                        {
                            const uint64_t digit = (uint64_t) (d - '0');
                            if (idVal > (UINT64_MAX - digit) / 10ull)
                            {
                                overflow = true;
                                break;
                            }
                            idVal = idVal * 10ull + digit;
                        }
                        if (! overflow && idVal > 0)
                        {
                            out.kind           = (src == 'S') ? DecodedShortCodeKind::workshopSteam
                                                              : DecodedShortCodeKind::workshopWeb;
                            out.workshopItemId = idVal;
                            out.canonicalToken = makeWorkshopPointerCode (src == 'S', idVal);
                            out.previewSummary = buildDecodedSummary (out);
                            return out;
                        }
                    }
                }
            }
        }
    }

    out.errorMessage = lastError.isNotEmpty() ? lastError
                                              : y2k::tr ("No valid Y2K-SET:// or Y2K-WKS:// code detected.");
    return out;
}

juce::String computeShortCodeDigest (const juce::String& canonicalToken)
{
    const std::string s = canonicalToken.toStdString();
    uint64_t h1 = 14695981039346656037ull;
    uint64_t h2 = 0x9e3779b97f4a7c15ull;
    for (unsigned char c : s)
    {
        h1 ^= (uint64_t) c;
        h1 *= 1099511628211ull;
        h2 ^= (uint64_t) c + 0x9e3779b97f4a7c15ull + (h2 << 6) + (h2 >> 2);
    }
    h1 ^= (uint64_t) s.size();
    h2 ^= (uint64_t) s.size() * 0xbf58476d1ce4e5b9ull;
    return juce::String::toHexString ((juce::int64) h1).paddedLeft ('0', 16)
         + juce::String::toHexString ((juce::int64) h2).paddedLeft ('0', 16);
}

} // namespace y2k::preset
