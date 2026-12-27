#include "source/ui/modules/winamp/WmpSkinRuntime.h"
#include "source/ui/modules/WinampExclusive.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/i18n/Localisation.h"
#include "source/Y2KLogging.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <optional>

namespace y2k::winamp
{

namespace
{
    std::string toLower (const juce::String& s)
    {
        return s.toLowerCase().toStdString();
    }

    bool parseBoolAttr (const juce::String& s, bool defVal) noexcept
    {
        const auto t = s.trim().toLowerCase();
        if (t.isEmpty()) return defVal;
        if (t == "true" || t == "1" || t == "yes")  return true;
        if (t == "false" || t == "0" || t == "no")  return false;
        return defVal;
    }

    double parseNumAttr (const juce::String& s, double defVal) noexcept
    {
        const auto t = s.trim();
        if (t.isEmpty()) return defVal;
        const auto low = t.toLowerCase();
        if (low.startsWith ("jscript:") || low.startsWith ("wmpprop:")
            || low.startsWith ("wmpenabled:") || low.startsWith ("wmpdisabled:"))
            return defVal;
        return t.getDoubleValue();
    }

    bool isBindablePropertyAttr (const std::string& attrLower) noexcept
    {
        return attrLower == "left" || attrLower == "top"
            || attrLower == "width" || attrLower == "height"
            || attrLower == "visible" || attrLower == "enabled" || attrLower == "down"
            || attrLower == "value" || attrLower == "min" || attrLower == "max"
            || attrLower == "foregroundprogress"
            || attrLower == "tooltip" || attrLower == "uptooltip" || attrLower == "downtooltip"
            || attrLower == "cursor"
            || attrLower == "image" || attrLower == "hoverimage"
            || attrLower == "downimage" || attrLower == "disabledimage"
            || attrLower == "backgroundimage"
            || attrLower == "backgroundcolor" || attrLower == "foregroundcolor"
            || attrLower == "itemplayingcolor" || attrLower == "itemplayingbackgroundcolor"
            || attrLower == "disableditemcolor"
            || attrLower == "scrolling"
            || attrLower == "alphablend" || attrLower == "zindex";
    }

    bool isDynamicBindingValue (const juce::String& val) noexcept
    {
        const auto low = val.trim().toLowerCase();
        return low.startsWith ("wmpprop:")
            || low.startsWith ("wmppprop:") // real-world typo in Disney Mix Central disney.wms:460
            || low.startsWith ("wmpenabled:")
            || low.startsWith ("wmpdisabled:")
            || low.startsWith ("jscript:");
    }

    juce::String stripJScriptPrefix (const juce::String& s)
    {
        auto t = s.trim();
        if (t.startsWithIgnoreCase ("jscript:"))
            return t.substring (8).trim();
        if (t.startsWithIgnoreCase ("wmpprop:"))
            return t.substring (8).trim();
        return t;
    }

    bool parseFiniteJsNumber (const juce::var& val, double& outNum) noexcept
    {
        if (val.isVoid() || val.isUndefined())
            return false;
        if (val.isInt() || val.isInt64() || val.isDouble())
        {
            const double d = (double) val;
            if (! std::isfinite (d))
                return false;
            outNum = d;
            return true;
        }
        if (val.isString())
        {
            const auto s = val.toString().trim();
            if (s.isEmpty() || s == "--")
                return false;
            const auto ch = s[0];
            if (! ((ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == '.'))
                return false;
            if (s.length() == 1 && (ch == '-' || ch == '+' || ch == '.'))
                return false;
            const double d = s.getDoubleValue();
            if (! std::isfinite (d))
                return false;
            outNum = d;
            return true;
        }
        return false;
    }

    juce::String formatTrackTime (double sec)
    {
        if (! std::isfinite (sec) || sec < 0.0)
            sec = 0.0;
        const int total = (int) std::floor (sec);
        const int mins  = total / 60;
        const int secs  = total % 60;
        return juce::String::formatted ("%02d:%02d", mins, secs);
    }

    bool parseJsBool (const juce::var& val) noexcept
    {
        if (val.isBool())
            return (bool) val;
        if (val.isString())
        {
            const auto t = val.toString().trim().toLowerCase();
            if (t == "true" || t == "yes" || t == "on" || t == "1")
                return true;
            if (t == "false" || t == "no" || t == "off" || t == "0" || t.isEmpty())
                return false;
            return t.getDoubleValue() != 0.0;
        }
        return (bool) val;
    }

    bool isButtonTag (const std::string& t) noexcept
    {
        return t == "button" || t == "playbutton" || t == "pausebutton" || t == "stopbutton"
            || t == "prevbutton" || t == "nextbutton" || t == "rewbutton" || t == "ffwdbutton"
            || t == "returnbutton" || t == "shufflebutton" || t == "repeatbutton" || t == "mutebutton"
            || t == "equalizerbutton" || t == "playlistbutton"
            || t == "minimizebutton" || t == "closebutton";
    }

    bool isButtonElementTag (const std::string& t) noexcept
    {
        return t == "buttonelement" || t == "playelement" || t == "pauseelement" || t == "stopelement"
            || t == "prevelement" || t == "nextelement" || t == "rewelement" || t == "ffwdelement";
    }

    bool isSliderTag (const std::string& t) noexcept
    {
        return t == "slider" || t == "seekslider" || t == "volumeslider"
            || t == "balanceslider" || t == "customslider" || t == "progressbar";
    }

    bool isTextTag (const std::string& t) noexcept
    {
        return t == "text" || t == "statustext" || t == "statusbar"
            || t == "currentpositiontext" || t == "durationtext"
            || t == "titletext" || t == "authortext" || t == "artisttext"
            || t == "albumtext" || t == "bitratetext" || t == "mediainfotext";
    }

    bool isEffectsOrVideoTag (const std::string& t) noexcept
    {
        return t == "effects" || t == "wmpeffects" || t == "video" || t == "wmpvideo" || t == "bars";
    }

    bool isPlaylistTag (const std::string& t) noexcept
    {
        return t == "playlist" || t == "currentplaylist" || t == "itemsplaylist"
            || t == "dropdownplaylist" || t == "listbox";
    }

    bool isContainerTag (const std::string& t) noexcept
    {
        return t == "view" || t == "subview" || t == "buttongroup";
    }

    bool isNonVisualTag (const std::string& t) noexcept
    {
        return t == "player" || t == "controls" || t == "network" || t == "settings"
            || t == "mediacenter" || t == "equalizersettings" || t == "videosettings"
            || t == "metadata" || t == "popup" || t == "automenu"
            || t == "currentmedia" || t == "editbox";
    }

    bool hasEffectiveColorKeyOrClip (const juce::String& transCol,
                                     const juce::String& clipImg,
                                     const juce::String& clipCol) noexcept
    {
        const auto isActive = [] (const juce::String& s) noexcept
        {
            const auto t = s.trim().toLowerCase();
            return t.isNotEmpty() && t != "none";
        };
        return isActive (transCol) || isActive (clipImg) || isActive (clipCol);
    }

    bool hasExplicitClipMask (const juce::String& clipImg,
                              const juce::String& clipCol) noexcept
    {
        const auto isActive = [] (const juce::String& s) noexcept
        {
            const auto t = s.trim().toLowerCase();
            return t.isNotEmpty() && t != "none";
        };
        return isActive (clipImg) || isActive (clipCol);
    }

    // Rewrite legacy JScript 5.5 COM indexed-property setter syntax used by official WMP 9/10 skins
    // (e.g. `eq.gainLevels(level) = newVal;` in compact.js / netgen.js) into standard ES5 method calls
    // `eq.gainLevels(level, newVal)` so QuickJS parses the entire script cleanly.
    juce::String preprocessJScriptForQuickJs (const juce::String& src)
    {
        if (! src.containsIgnoreCase ("gainlevel"))
            return src;

        const std::string s = src.toStdString();
        const size_t n = s.size();
        std::string out;
        out.reserve (n + 16);

        bool inSingle = false, inDouble = false, inLineComment = false, inBlockComment = false;
        size_t i = 0;
        while (i < n)
        {
            const char c = s[i];
            if (inLineComment)
            {
                out.push_back (c);
                if (c == '\n') inLineComment = false;
                ++i;
                continue;
            }
            if (inBlockComment)
            {
                out.push_back (c);
                if (c == '*' && i + 1 < n && s[i + 1] == '/') { out.push_back ('/'); inBlockComment = false; i += 2; }
                else ++i;
                continue;
            }
            if (inSingle)
            {
                out.push_back (c);
                if (c == '\\' && i + 1 < n) { out.push_back (s[i + 1]); i += 2; }
                else { if (c == '\'') inSingle = false; ++i; }
                continue;
            }
            if (inDouble)
            {
                out.push_back (c);
                if (c == '\\' && i + 1 < n) { out.push_back (s[i + 1]); i += 2; }
                else { if (c == '"') inDouble = false; ++i; }
                continue;
            }

            if (c == '/' && i + 1 < n && s[i + 1] == '/') { inLineComment = true; out.append ("//"); i += 2; continue; }
            if (c == '/' && i + 1 < n && s[i + 1] == '*') { inBlockComment = true; out.append ("/*"); i += 2; continue; }
            if (c == '\'') { inSingle = true; out.push_back (c); ++i; continue; }
            if (c == '"')  { inDouble = true; out.push_back (c); ++i; continue; }

            // Match `.gainLevel(` or `.gainLevels(` followed by `(...) = <rhs>`
            if (c == '.' && i + 10 < n)
            {
                size_t p = i + 1;
                while (p < n && (s[p] == ' ' || s[p] == '\t')) ++p;
                std::string tok;
                size_t tokStart = p;
                while (p < n && std::isalpha ((unsigned char) s[p]))
                    tok.push_back ((char) std::tolower ((unsigned char) s[p++]));

                if (tok == "gainlevel" || tok == "gainlevels")
                {
                    size_t lp = p;
                    while (lp < n && (s[lp] == ' ' || s[lp] == '\t')) ++lp;
                    if (lp < n && s[lp] == '(')
                    {
                        int depth = 1;
                        size_t rp = lp + 1;
                        while (rp < n && depth > 0)
                        {
                            if (s[rp] == '(') ++depth;
                            else if (s[rp] == ')') --depth;
                            if (depth > 0) ++rp;
                        }
                        if (rp < n && depth == 0)
                        {
                            size_t eqPos = rp + 1;
                            while (eqPos < n && (s[eqPos] == ' ' || s[eqPos] == '\t')) ++eqPos;
                            if (eqPos < n && s[eqPos] == '=' && (eqPos + 1 >= n || s[eqPos + 1] != '='))
                            {
                                size_t rhsStart = eqPos + 1;
                                size_t rhsEnd = rhsStart;
                                int bDepth = 0;
                                while (rhsEnd < n)
                                {
                                    const char rc = s[rhsEnd];
                                    if (rc == '(' || rc == '[') ++bDepth;
                                    else if ((rc == ')' || rc == ']') && bDepth > 0) --bDepth;
                                    else if (bDepth == 0 && (rc == ';' || rc == '\r' || rc == '\n' || rc == '}'))
                                        break;
                                    ++rhsEnd;
                                }
                                out.push_back ('.');
                                out.append (s, tokStart, rp - tokStart);
                                out.append (", ");
                                out.append (s, rhsStart, rhsEnd - rhsStart);
                                out.push_back (')');
                                i = rhsEnd;
                                continue;
                            }
                        }
                    }
                }
            }

            out.push_back (c);
            ++i;
        }
        return juce::String::fromUTF8 (out.data(), (int) out.size());
    }

    // Strict JS string literal escaper (prevents quote breakout / code injection when embedding XML IDs or strings)
    juce::String escapeJsStringLiteral (const juce::String& s)
    {
        juce::String out;
        out.preallocateBytes ((size_t) s.length() * 2u + 8u);
        for (int i = 0; i < s.length(); ++i)
        {
            const juce::juce_wchar ch = s[i];
            switch (ch)
            {
                case '\\':   out << "\\\\"; break;
                case '"':    out << "\\\""; break;
                case '\'':   out << "\\'";  break;
                case '\r':   out << "\\r";  break;
                case '\n':   out << "\\n";  break;
                case '\t':   out << "\\t";  break;
                case '\b':   out << "\\b";  break;
                case '\f':   out << "\\f";  break;
                case 0x2028: out << "\\u2028"; break;
                case 0x2029: out << "\\u2029"; break;
                default:
                    if (ch < 0x20)
                        out << "\\u" << juce::String::toHexString ((int) ch).paddedLeft ('0', 4);
                    else
                        out << juce::String::charToString (ch);
                    break;
            }
        }
        return out;
    }

    // Standard WMP JScript bootstrap injected into every ViewInstance QuickJS context:
    //   - Defines all WMP OpenState / PlayState constants (replaces res://wmploc.dll/RT_TEXT/#132)
    //   - Wraps every DOM object in a case-insensitive ES6 Proxy matching Windows COM IDispatch
    //   - Provides __wmpEvalIn(handle, expr) / __wmpExecIn(handle, code) using non-strict `with (proxy)`
    static const char* kWmpJsBootstrap = R"JS(
var osUndefined = 0, osPlaylistChanging = 1, osPlaylistLocating = 2, osPlaylistConnecting = 3,
    osPlaylistLoading = 4, osPlaylistOpening = 5, osPlaylistOpenNoMedia = 6, osPlaylistChanged = 7,
    osMediaChanging = 8, osMediaLocating = 9, osMediaConnecting = 10, osMediaLoading = 11,
    osMediaOpening = 12, osMediaOpen = 13, osBeginCodecAcquisition = 14, osEndCodecAcquisition = 15,
    osBeginLicenseAcquisition = 16, osEndLicenseAcquisition = 17, osBeginIndividualization = 18,
    osEndIndividualization = 19, osMediaWaiting = 20, osOpeningUnknownURL = 21;

var psUndefined = 0, psStopped = 1, psPaused = 2, psPlaying = 3, psScanForward = 4,
    psScanReverse = 5, psBuffering = 6, psWaiting = 7, psMediaEnded = 8,
    psTransitioning = 9, psReady = 10, psReconnecting = 11, psLast = 12;

var __wmpProxyCache = Object.create(null);

var __wmpEmptyCollection = {
    count: 0,
    Count: 0,
    getAll: function() { return __wmpEmptyCollection; },
    getByName: function() { return __wmpEmptyCollection; },
    getByAttribute: function() { return __wmpEmptyCollection; },
    getMediaAtom: function() { return 0; },
    appendItem: function() {},
    item: function() {
        return {
            driveSpecifier: '',
            playlist: { name: '', Name: '', count: 0, item: function() { return { getItemInfo: function() { return ''; } }; } },
            Playlist: { name: '', Name: '', count: 0, item: function() { return { getItemInfo: function() { return ''; } }; } },
            getItemInfo: function() { return ''; },
            getItemInfoByAtom: function() { return ''; }
        };
    }
};

var __wmpKnownMethods = {
    moveto: 1, movesizeto: 1, alphablendto: 1, openview: 1, closeview: 1, openviewrelative: 1,
    savepreference: 1, loadpreference: 1, loadstring: 1, opendialog: 1,
    playsound: 1, logstring: 1,
    minimize: 1, close: 1, returntomediacenter: 1, size: 1, show: 1, hide: 1,
    play: 1, pause: 1, stop: 1, previous: 1, next: 1, fastforward: 1, fastreverse: 1,
    isavailable: 1, getmode: 1, setmode: 1, getiteminfo: 1, setiteminfo: 1,
    getiteminfobyatom: 1,
    setcolumnresizemode: 1, nexteffect: 1, previouseffect: 1, nextpreset: 1, previouspreset: 1,
    presettitle: 1, gainlevel: 1, gainlevels: 1,
    reset: 1, movetoview: 1, launchurl: 1, openurl: 1,
    isidentical: 1, getproperty: 1, setproperty: 1,
    deleteall: 1, appenditem: 1, deleteitem: 1, getitem: 1,
    copy: 1, abortcopy: 1, newplaylist: 1
};

function __makeWmpProxy(handle) {
    if (__wmpProxyCache[handle]) return __wmpProxyCache[handle];
    var target = Object.create(null);
    target.__handle = handle;
    var proxy = new Proxy(target, {
        has: function(t, prop) {
            if (typeof prop !== 'string') return false;
            var lp = prop.toLowerCase();
            return !!__wmp.has(handle, lp);
        },
        get: function(t, prop) {
            if (typeof prop === 'symbol') return undefined;
            if (prop === '__handle') return handle;
            var lp = String(prop).toLowerCase();
            if (handle === 'player') {
                if (lp === 'controls')           return __makeWmpProxy('controls');
                if (lp === 'settings')           return __makeWmpProxy('settings');
                if (lp === 'currentmedia')       return __makeWmpProxy('currentmedia');
                if (lp === 'network')            return __makeWmpProxy('network');
                if (lp === 'currentplaylist')    return __makeWmpProxy('currentplaylist');
                if (lp === 'playlistcollection') return __wmpEmptyCollection;
                if (lp === 'cdromcollection')    return __wmpEmptyCollection;
                if (lp === 'mediacollection')    return __wmpEmptyCollection;
                if (lp === 'dvd')                return __makeWmpProxy('dvd');
            }
            if (handle === 'currentplaylist' && lp === 'item') {
                return function(idx) { return __makeWmpProxy('track:' + (idx | 0)); };
            }
            if (lp === 'playlist' && handle.indexOf('el:') === 0) {
                return __makeWmpProxy('currentplaylist');
            }
            if (__wmpKnownMethods[lp]) {
                return function() {
                    var arr = [];
                    for (var i = 0; i < arguments.length; ++i) arr.push(arguments[i]);
                    return __wmp.call(handle, lp, arr);
                };
            }
            var v = __wmp.get(handle, lp);
            return v;
        },
        set: function(t, prop, val) {
            if (typeof prop === 'symbol') return true;
            var lp = String(prop).toLowerCase();
            __wmp.set(handle, lp, val);
            return true;
        }
    });
    __wmpProxyCache[handle] = proxy;
    return proxy;
}

var theme       = __makeWmpProxy('theme');
var view        = __makeWmpProxy('view');
var player      = __makeWmpProxy('player');
var controls    = __makeWmpProxy('controls');
var settings    = __makeWmpProxy('settings');
var network     = __makeWmpProxy('network');
var mediacenter = __makeWmpProxy('mediacenter');
var eq          = __makeWmpProxy('eq');
var videosettings = __makeWmpProxy('videosettings');
var event       = { x: 0, y: 0, keyCode: 0, keycode: 0, altKey: false, ctrlKey: false, shiftKey: false, screenWidth: 1920, screenHeight: 1080 };
var Theme = theme, View = view, Player = player, Controls = controls, Settings = settings;
var Network = network, MediaCenter = mediacenter, Mediacenter = mediacenter;
var EQ = eq, Eq = eq, VideoSettings = videosettings, Event = event;
var NewState = 0, newState = 0, newstate = 0;

function __wmpBindId(name, handle) {
    if (name === '__proto__' || name === 'constructor' || name === 'prototype') return;
    var p = __makeWmpProxy(handle);
    globalThis[name] = p;
    var low = String(name).toLowerCase();
    if (low !== name && low !== '__proto__' && low !== 'constructor' && low !== 'prototype' && globalThis[low] === undefined)
        globalThis[low] = p;
}

var __wmpErrors = [];
function __wmpRecordErr(ctx, e) {
    if (__wmpErrors.length < 24)
        __wmpErrors.push(ctx + ': ' + (e && e.message ? e.message : String(e)));
}

var __wmpExecCache = Object.create(null);
var __wmpExecCacheCount = 0;
var __wmpEvalCache = Object.create(null);
var __wmpEvalCacheCount = 0;

function __wmpExecIn(handle, code) {
    var selfObj = __makeWmpProxy(handle);
    try {
        var key = String(code);
        var fn = __wmpExecCache[key];
        if (!fn) {
            fn = new Function('__self', 'with (__self) { ' + key + ' }');
            if (__wmpExecCacheCount >= 512) { __wmpExecCache = Object.create(null); __wmpExecCacheCount = 0; }
            __wmpExecCache[key] = fn;
            __wmpExecCacheCount++;
        }
        return fn.call(selfObj, selfObj);
    } catch (e) {
        __wmpRecordErr('exec(' + handle + ')', e);
        return undefined;
    }
}

function __wmpEvalIn(handle, expr) {
    var selfObj = __makeWmpProxy(handle);
    var key = String(expr);
    var fn = __wmpEvalCache[key];
    if (!fn) {
        try {
            var cleaned = key.replace(/;+\s*$/, '');
            fn = new Function('__self', 'with (__self) { return (' + cleaned + '); }');
        } catch (eCompile) {
            try {
                fn = new Function('__self', 'with (__self) { ' + key + ' }');
            } catch (eCompile2) {
                __wmpRecordErr('eval(' + handle + ')', eCompile2);
                return undefined;
            }
        }
        if (__wmpEvalCacheCount >= 512) { __wmpEvalCache = Object.create(null); __wmpEvalCacheCount = 0; }
        __wmpEvalCache[key] = fn;
        __wmpEvalCacheCount++;
    }
    try {
        return fn.call(selfObj, selfObj);
    } catch (eRun) {
        __wmpRecordErr('eval(' + handle + ')', eRun);
        return undefined;
    }
}
)JS";

    inline uint32_t wmpFloatBits (float f) noexcept
    {
        uint32_t b = 0;
        std::memcpy (&b, &f, sizeof (b));
        return b;
    }

    inline uint64_t wmpDoubleBits (double d) noexcept
    {
        uint64_t b = 0;
        std::memcpy (&b, &d, sizeof (b));
        return b;
    }

    inline uint64_t wmpHashMix64 (uint64_t h, uint64_t v) noexcept
    {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }
} // namespace

// ============================================================================
// Internal DOM & View State Structs
// ============================================================================
struct WmpSkinRuntime::ElementInstance
{
    int         index       = -1;
    int         parentIdx   = -1;
    int         groupIdx    = -1; // enclosing <buttongroup> index for <buttonelement>
    std::string tag;
    std::string id;
    std::string idLower;

    // Geometry (relative to parent, logical skin pixels)
    double left   = 0.0;
    double top    = 0.0;
    double width  = 0.0;
    double height = 0.0;
    double designLeft     = 0.0;
    double designTop      = 0.0;
    double designWidth    = 0.0;
    double designHeight   = 0.0;
    double appliedLayoutW = 0.0;
    double appliedLayoutH = 0.0;
    double minWidth  = 0.0;
    double minHeight = 0.0;
    double maxWidth  = 0.0;
    double maxHeight = 0.0;
    int    zIndex = 0;
    bool   hasExplicitZIndex = false;
    bool   visible = true;
    bool   enabled = true;
    double alphaBlend = 255.0; // 0..255
    bool   hasExplicitLeft        = false;
    bool   hasExplicitTop         = false;
    bool   hasExplicitWidth       = false;
    bool   hasExplicitHeight      = false;
    bool   hasDynamicLeft         = false;
    bool   hasDynamicTop          = false;
    bool   hasDynamicWidth        = false;
    bool   hasDynamicHeight       = false;
    bool   jsMovedLeft            = false;
    bool   jsMovedTop             = false;
    bool   jsSizedWidth           = false;
    bool   jsSizedHeight          = false;
    bool   hasExplicitFontOrColor = false;
    bool   passThrough            = false;
    juce::String horizontalAlignment;
    juce::String verticalAlignment;

    // Visual properties
    juce::String backgroundImage;
    juce::String backgroundColor;
    bool         backgroundTiled       = false;
    bool         resizeBackgroundImage = false;
    bool         showBackground        = false;
    juce::String image;
    juce::String hoverImage;
    juce::String downImage;
    juce::String hoverDownImage;
    juce::String disabledImage;
    juce::String mappingImage;
    juce::String mappingColorStr;
    juce::Colour mappingColour;
    bool         hasMappingColour = false;
    juce::String transparencyColor;
    bool         hasExplicitTransparencyColor = false;
    juce::String clippingImage;
    juce::String clippingColor;

    // Slider / Text / Button specifics
    juce::String foregroundImage;
    juce::String positionImage;
    mutable juce::Image  cachedCustomSliderMaskImg;
    mutable juce::String cachedCustomSliderImgKey;
    mutable juce::String cachedCustomSliderPosKey;
    mutable int          cachedCustomSliderThresh = -1;
    juce::String thumbImage;
    juce::String thumbHoverImage;
    juce::String thumbDownImage;
    juce::String thumbDisabledImage;
    juce::String direction;      // "left", "right", "up", "down"
    double       borderSize = 0.0;
    double       minVal     = 0.0;
    double       maxVal     = 100.0;
    double       valueNum   = 0.0;
    juce::String valueStr;
    bool         sticky     = false;
    bool         down       = false;
    bool         slide      = true;
    bool         useForegroundProgress = false;
    double       foregroundProgress    = 0.0;

    // Text styling
    juce::String fontFace;
    double       fontSize = 10.0;
    juce::String fontStyle;
    juce::String foregroundColor;
    juce::String justification; // "left", "center", "right"
    bool         scrolling = false;

    // Cached <text> string width (eliminates 30Hz GlyphArrangement::getStringWidth allocations & layout)
    mutable juce::String cachedStrWidthText;
    mutable double       cachedStrWidthFontSize  = -1.0;
    mutable juce::String cachedStrWidthFontStyle;
    mutable juce::uint32 cachedStrWidthFontGen   = 0;
    mutable juce::uint32 cachedStrWidthAppGen    = 0;
    mutable float        cachedStrWidth1x        = -1.0f;
    mutable float        cachedStrWidthScale     = -1.0f;
    mutable float        cachedStrWidthScaled    = -1.0f;

    // Precompiled 1-byte container & <effects>/<bars> clip masks (1 = clipped out, 0 = kept)
    struct CompiledClipMask
    {
        juce::String         maskImgKey;
        const void*          rawMaskPixelData = nullptr;
        int                  mw               = 0;
        int                  mh               = 0;
        int                  bw               = 0;
        int                  bh               = 0;
        int                  bx0              = 0;
        int                  by0              = 0;
        uint32_t             originXBits      = 0;
        uint32_t             originYBits      = 0;
        uint32_t             invScXBits       = 0;
        uint32_t             invScYBits       = 0;
        uint32_t             clipKeyArgb      = 0;
        bool                 hasClipKey       = false;
        bool                 usesClipImg      = false;
        bool                 stretchMask      = false;
        bool                 tileMask         = false;
        std::vector<uint8_t> mask;
        std::vector<int16_t> rowFirstX;
        std::vector<int16_t> rowLastX;
    };
    mutable CompiledClipMask compiledClipMask_;

    struct CompiledEffectsClipMask
    {
        juce::String         clipImgKey;
        const void*          clipPixelData = nullptr;
        int                  mw            = 0;
        int                  mh            = 0;
        int                  rw            = 0;
        int                  rh            = 0;
        uint32_t             maskKeyArgb   = 0;
        std::vector<uint8_t> mask;
        std::vector<int16_t> rowFirstX;
        std::vector<int16_t> rowLastX;
    };
    mutable CompiledEffectsClipMask effectsClipMask_;

    struct CompiledEffectsChassisMask
    {
        int                  rx       = 0;
        int                  ry       = 0;
        int                  rw       = 0;
        int                  rh       = 0;
        uint32_t             scBits   = 0;
        uint64_t             layerSig = 0;
        bool                 valid    = false;
        std::vector<uint8_t> mask;
        std::vector<int16_t> rowFirstX;
        std::vector<int16_t> rowLastX;
    };
    mutable CompiledEffectsChassisMask effectsChassisMask_;

    // Playlist & <BARS> visualization styling
    juce::String itemPlayingColor;
    juce::String itemPlayingBackgroundColor;
    juce::String disabledItemColor;
    bool         columnsVisible  = false;
    juce::String levelColor;
    juce::String peakColor;
    int          barsDisplayMode = 0;
    bool         barsTransparent = false;

    // Animated GIF playback state (reset when JS swaps image/backgroundImage)
    double       animElapsedMs   = 0.0;
    int          animLastFrame   = -1;
    juce::String animActiveImgKey;

    // Tooltips, accessibility & cursor
    juce::String toolTip;
    juce::String upToolTip;
    juce::String downToolTip;
    juce::String accName;
    juce::String cursor;

    // Event script handlers
    juce::String onClick;
    juce::String onMouseOver;
    juce::String onMouseOut;
    juce::String onMouseDown;
    juce::String onMouseUp;
    juce::String onMouseMove;
    juce::String onDblClick;
    juce::String onDragBegin;
    juce::String onDragEnd;
    juce::String onPositionChange;
    juce::String onValueChange;
    juce::String onEndMove;
    juce::String onEndAlphaBlend;
    juce::String onResize;
    juce::String onPlayStateChange;
    juce::String onOpenStateChange;
    juce::String onStatusChange;
    juce::String onCurrentPositionChange;
    juce::String onCurrentItemChange;
    juce::String onCurrentPlaylistChange;
    juce::String onModeChange;
    juce::String onUrlChange;

    // Listbox state (used by skins like Disney Mix Central)
    std::vector<juce::String> listItems;
    int                       listSelectedItem = 0;

    // Dynamic bindings (attrNameLower -> raw binding string like "wmpprop:...", "jscript:...", "wmpenabled:...")
    std::vector<std::pair<std::string, juce::String>> bindings;
    int  consecutiveJsBindingTimeouts = 0;
    bool jsBindingsTripped            = false;

    // Child indices (sorted by zIndex for painting)
    std::vector<int> children;

    // Active moveTo / alphaBlendTo animations
    bool   moveAnimActive   = false;
    double moveStartX       = 0.0;
    double moveStartY       = 0.0;
    double moveEndX         = 0.0;
    double moveEndY         = 0.0;
    double moveElapsedMs    = 0.0;
    double moveDurationMs   = 0.0;

    bool   sizeAnimActive   = false;
    double sizeStartW       = 0.0;
    double sizeStartH       = 0.0;
    double sizeEndW         = 0.0;
    double sizeEndH         = 0.0;
    double sizeElapsedMs    = 0.0;
    double sizeDurationMs   = 0.0;

    bool   alphaAnimActive  = false;
    double alphaStart       = 255.0;
    double alphaEnd         = 255.0;
    double alphaElapsedMs   = 0.0;
    double alphaDurationMs  = 0.0;

    // Extra arbitrary JS expando properties (skins sometimes attach custom fields like btn.myFlag = 1)
    std::unordered_map<std::string, juce::var> extraProps;
};

struct WmpSkinRuntime::ViewInstance
{
    std::string id;
    std::string idLower;
    juce::String scriptFileAttr;
    juce::String onLoadScript;
    juce::String onCloseScript;
    juce::String onTimerScript;
    double       timerIntervalMs = 0.0;
    double       timerAccumMs    = 0.0;
    double       xmlInitialWidth  = 0.0;
    double       xmlInitialHeight = 0.0;
    int          consecutiveTimerTimeouts   = 0;
    bool         timerTripped               = false;
    int          consecutiveBindingTimeouts = 0;
    bool         bindingsTripped            = false;
    bool         isPrimary       = false;
    bool         designCaptured  = false;
    bool         layoutDirty     = true;
    juce::Point<float> dockOffset { 0.0f, 0.0f }; // layout offset in composite canvas

    std::vector<ElementInstance> elements; // index 0 is always the <view> root itself
    std::unordered_map<std::string, int> idToIndex;

    std::unique_ptr<juce::JavascriptEngine> jsEngine;

    int findElementById (const std::string& lowerId) const noexcept
    {
        auto it = idToIndex.find (lowerId);
        return it != idToIndex.end() ? it->second : -1;
    }

    ElementInstance& root() noexcept { return elements[0]; }
    const ElementInstance& root() const noexcept { return elements[0]; }
};

struct WmpSkinRuntime::HitTarget
{
    int viewIdx = -1;
    int elemIdx = -1;
    juce::Point<float> elemLocal { 0.0f, 0.0f };
    bool isControl = false;
};

// ============================================================================
// Lifecycle
// ============================================================================
WmpSkinRuntime::WmpSkinRuntime (std::shared_ptr<WmpSkin> skin,
                                WinampAudioEngine& engine,
                                Callbacks callbacks)
    : skin_ (std::move (skin)),
      engine_ (engine),
      callbacks_ (std::move (callbacks))
{
    if (skin_ == nullptr || skin_->themeRoot == nullptr)
        return;

    initThemePreferences();

    // Per Microsoft WMP SDK (THEME.currentViewID): if <theme> explicitly specifies
    // currentViewID, open that view first; otherwise fall back to the first <view>.
    const std::string requestedViewId = toLower (skin_->themeRoot->getAttr ("currentviewid").trim());
    const WmpXmlNode* initialView = nullptr;
    if (! requestedViewId.empty())
        initialView = findViewXmlById (requestedViewId);

    if (initialView == nullptr)
    {
        for (const auto& ch : skin_->themeRoot->children)
        {
            if (ch->tag == "view")
            {
                initialView = ch.get();
                break;
            }
        }
    }

    if (initialView != nullptr)
    {
        const std::string vid = toLower (initialView->getAttr ("id", "__view0"));
        openViewById (vid, true);
    }

    // If initial view's onLoad collapsed an open view to 0x0 or switched to a headless controller
    // that didn't open a visible view, gracefully recover or fall back to the first sized <view>.
    if (getVisibleViewCount() == 0)
    {
        for (auto& ov : openViews_)
        {
            if (! ov->elements.empty() && ov->xmlInitialWidth > 10.0 && ov->xmlInitialHeight > 10.0)
            {
                ov->root().width   = ov->xmlInitialWidth;
                ov->root().height  = ov->xmlInitialHeight;
                ov->root().visible = true;
                break;
            }
        }
    }
    if (getVisibleViewCount() == 0)
    {
        for (const auto& ch : skin_->themeRoot->children)
        {
            if (ch->tag == "view")
            {
                const double w = parseNumAttr (ch->getAttr ("width"), 0.0);
                const double h = parseNumAttr (ch->getAttr ("height"), 0.0);
                if (w > 10.0 && h > 10.0)
                {
                    openViewById (toLower (ch->getAttr ("id", "__view0")), false);
                    break;
                }
            }
        }
    }

    layoutOpenViews();
    syncAudioEventsToViews();
}

WmpSkinRuntime::~WmpSkinRuntime()
{
    closing_ = true;
    closeAllViews();
}

bool WmpSkinRuntime::isValid() const noexcept
{
    return skin_ != nullptr && ! openViews_.empty() && getVisibleViewCount() > 0;
}

void WmpSkinRuntime::initThemePreferences()
{
    preferences_["vidviewer"]  = "false";
    preferences_["plviewer"]   = "false";
    preferences_["eqviewer"]   = "false";
    preferences_["visviewer"]  = "false";
    preferences_["infoviewer"] = "false";
    preferences_["exitview"]   = "false";
    preferences_["soundpref"]  = "false";
}

const WmpXmlNode* WmpSkinRuntime::findViewXmlById (const std::string& viewIdLower) const
{
    if (skin_ == nullptr || skin_->themeRoot == nullptr)
        return nullptr;

    int idx = 0;
    for (const auto& ch : skin_->themeRoot->children)
    {
        if (ch->tag == "view")
        {
            const std::string cid = toLower (ch->getAttr ("id", "__view" + juce::String (idx)));
            if (cid == viewIdLower)
                return ch.get();
            ++idx;
        }
    }
    return nullptr;
}

WmpSkinRuntime::ViewInstance* WmpSkinRuntime::openViewById (const std::string& viewIdLower, bool replacePrimary)
{
    if (closing_ || viewIdLower.empty() || openViewDepth_ >= 16)
        return nullptr;

    // Already open?
    for (auto& v : openViews_)
    {
        if (v->idLower == viewIdLower)
        {
            if (replacePrimary)
                primaryViewId_ = viewIdLower;
            return v.get();
        }
    }

    if (openViews_.size() >= 16 || (jsCallDepth_ > 0 && ++openViewCallsThisExec_ > 16))
        return nullptr;

    const WmpXmlNode* xml = findViewXmlById (viewIdLower);
    if (xml == nullptr)
        return nullptr;

    struct DepthGuard { int& d; DepthGuard (int& x) : d (x) { ++d; } ~DepthGuard() { --d; } } depthGuard { openViewDepth_ };

    if (replacePrimary)
    {
        // Close previous primary view if switching theme.currentViewID (e.g. previewView -> controlView)
        const auto oldPrimary = primaryViewId_;
        primaryViewId_ = viewIdLower;
        if (! oldPrimary.empty() && oldPrimary != viewIdLower)
            closeViewById (oldPrimary);
    }

    auto inst = std::make_unique<ViewInstance>();
    inst->id        = xml->getAttr ("id", viewIdLower).toStdString();
    inst->idLower   = viewIdLower;
    inst->isPrimary = replacePrimary;

    buildViewDom (*inst, *xml);
    setupViewJsEngine (*inst);

    ViewInstance* raw = inst.get();
    openViews_.push_back (std::move (inst));

    // 1) Seed zero-size views from minWidth/minHeight when XML width/height was an unevaluated expression
    if (! raw->elements.empty())
    {
        auto& root = raw->root();
        if (root.width <= 0.0 && root.minWidth > 0.0)   root.width  = root.minWidth;
        if (root.height <= 0.0 && root.minHeight > 0.0) root.height = root.minHeight;
    }

    // 2) Evaluate initial bindings at XML design size and capture design-time geometry
    evaluateBindingsForView (*raw, false);
    captureDesignGeometry (*raw);

    // 3) Clamp root view to [minWidth, maxWidth] x [minHeight, maxHeight] (native WMP SDK behavior)
    if (! raw->elements.empty())
    {
        auto& root = raw->root();
        const double prevW = root.width;
        const double prevH = root.height;
        if (root.width > 0.0)
        {
            if (root.minWidth > 0.0) root.width = juce::jmax (root.width, root.minWidth);
            if (root.maxWidth > 0.0) root.width = juce::jmin (root.width, root.maxWidth);
        }
        if (root.height > 0.0)
        {
            if (root.minHeight > 0.0) root.height = juce::jmax (root.height, root.minHeight);
            if (root.maxHeight > 0.0) root.height = juce::jmin (root.height, root.maxHeight);
        }
        if (std::abs (root.width - prevW) > 0.5 || std::abs (root.height - prevH) > 0.5)
            evaluateBindingsForView (*raw, false);
        else
            applyAlignmentLayout (*raw);
    }

    if (raw->onLoadScript.isNotEmpty())
    {
        if (raw->jsEngine != nullptr)
        {
            const int initOs = currentWmpOpenState();
            raw->jsEngine->execute ("NewState = newState = newstate = " + juce::String (initOs) + ";");
        }
        const auto scriptCopy = raw->onLoadScript;
        const std::string idCopy = raw->idLower;
        execElementScript (*raw, 0, scriptCopy);

        // Note: onLoad may have called theme.currentViewID = "..." and closed `raw`!
        ViewInstance* stillAlive = nullptr;
        for (auto& v : openViews_)
            if (v->idLower == idCopy)
                stillAlive = v.get();
        if (stillAlive != nullptr)
        {
            evaluateBindingsForView (*stillAlive, false);
            layoutOpenViews();
        }
        return stillAlive;
    }

    layoutOpenViews();
    return raw;
}

void WmpSkinRuntime::closeViewById (const std::string& viewIdLower)
{
    std::unique_ptr<ViewInstance> victim;
    for (size_t i = 0; i < openViews_.size(); ++i)
    {
        if (openViews_[i]->idLower == viewIdLower)
        {
            victim = std::move (openViews_[i]);
            openViews_.erase (openViews_.begin() + (ptrdiff_t) i);
            break;
        }
    }

    if (victim != nullptr)
    {
        // Invalidate cached view indices immediately so paint/mouse never index OOB or wrong view
        hoverViewIdx_   = -1;
        hoverElemIdx_   = -1;
        pressedViewIdx_ = -1;
        pressedElemIdx_ = -1;
        draggingSlider_ = false;

        if (! closing_ && victim->onCloseScript.isNotEmpty())
        {
            const auto closeScript = victim->onCloseScript;
            execElementScript (*victim, 0, closeScript);
        }

        // Never destroy a ViewInstance's QuickJS runtime while JS is actively executing on the call stack!
        if (jsCallDepth_ > 0)
            deferredDestroyViews_.push_back (std::move (victim));
    }

    if (! closing_)
        layoutOpenViews();
}

void WmpSkinRuntime::closeAllViews()
{
    hoverViewIdx_   = -1;
    hoverElemIdx_   = -1;
    pressedViewIdx_ = -1;
    pressedElemIdx_ = -1;
    draggingSlider_ = false;
    openViews_.clear();
    deferredDestroyViews_.clear();
}

// ============================================================================
// DOM Construction from .wms XML
// ============================================================================
void WmpSkinRuntime::buildViewDom (ViewInstance& v, const WmpXmlNode& viewNode)
{
    v.elements.clear();
    v.idToIndex.clear();
    v.scriptFileAttr  = viewNode.getAttr ("scriptfile");
    v.onLoadScript    = stripJScriptPrefix (viewNode.getAttr ("onload"));
    v.onCloseScript   = stripJScriptPrefix (viewNode.getAttr ("onclose"));
    v.onTimerScript   = stripJScriptPrefix (viewNode.getAttr ("ontimer"));
    v.timerIntervalMs = parseNumAttr (viewNode.getAttr ("timerinterval"), 0.0);

    buildElementRecursive (v, viewNode, -1, -1);

    // If <view> omitted width/height, infer from its backgroundImage or primary subviews
    if (! v.elements.empty())
    {
        auto& root = v.root();
        if (root.width <= 0.0 || root.height <= 0.0)
        {
            if (root.backgroundImage.isNotEmpty())
            {
                const auto sz = skin_->getImageSize (root.backgroundImage);
                if (sz.x > 0 && sz.y > 0)
                {
                    if (root.width <= 0.0)  root.width  = (double) sz.x;
                    if (root.height <= 0.0) root.height = (double) sz.y;
                }
            }
        }
        v.xmlInitialWidth  = root.width;
        v.xmlInitialHeight = root.height;

        // Per WMP layered window compositing (VIEW.backgroundColor="none"):
        // In windowless #FF00FF chroma-keyed views, controls (<button>/<buttongroup>/<customslider>)
        // that omit transparencyColor composite onto WMP's RGB(255,0,255) key canvas, so exact
        // #FF00FF background pixels drop out unless the element explicitly sets transparencyColor="none".
        if (root.backgroundColor.trim().equalsIgnoreCase ("none"))
        {
            bool viewUsesMagentaKey = false;
            for (const auto& el : v.elements)
            {
                juce::Colour tc, cc;
                if ((parseWmpColor (el.transparencyColor, tc) && tc == juce::Colour (0xFFFF00FFu))
                    || (parseWmpColor (el.clippingColor, cc) && cc == juce::Colour (0xFFFF00FFu)))
                {
                    viewUsesMagentaKey = true;
                    break;
                }
            }
            if (viewUsesMagentaKey)
            {
                for (auto& el : v.elements)
                {
                    if (! el.hasExplicitTransparencyColor && el.transparencyColor.isEmpty()
                        && (isButtonTag (el.tag) || el.tag == "buttongroup" || el.tag == "customslider"))
                    {
                        el.transparencyColor = "#ff00ff";
                    }
                }
            }
        }
    }
}

int WmpSkinRuntime::buildElementRecursive (ViewInstance& v,
                                           const WmpXmlNode& xml,
                                           int parentIdx,
                                           int parentGroupIdx)
{
    const int myIdx = (int) v.elements.size();
    v.elements.emplace_back();
    ElementInstance el;
    el.index     = myIdx;
    el.parentIdx = parentIdx;
    el.groupIdx  = parentGroupIdx;
    el.tag       = xml.tag;
    el.id        = xml.getAttr ("id").toStdString();
    el.idLower   = toLower (el.id);

    // Register dynamic bindings ONLY for bindable property attributes (never event handlers like onClick/onLoad/onTimer!)
    for (const auto& kv : xml.attrs)
    {
        if (isBindablePropertyAttr (kv.first) && isDynamicBindingValue (kv.second))
        {
            el.bindings.emplace_back (kv.first, kv.second);
            if (kv.first == "left")        el.hasDynamicLeft   = true;
            else if (kv.first == "top")    el.hasDynamicTop    = true;
            else if (kv.first == "width")  el.hasDynamicWidth  = true;
            else if (kv.first == "height") el.hasDynamicHeight = true;
        }
    }

    el.hasExplicitLeft   = xml.hasAttr ("left");
    el.hasExplicitTop    = xml.hasAttr ("top");
    el.hasExplicitWidth  = xml.hasAttr ("width");
    el.hasExplicitHeight = xml.hasAttr ("height");
    el.hasExplicitFontOrColor = xml.hasAttr ("fontsize") || xml.hasAttr ("fontface")
                             || xml.hasAttr ("foregroundcolor") || xml.hasAttr ("fontstyle")
                             || xml.hasAttr ("fontweight") || xml.hasAttr ("justification")
                             || xml.hasAttr ("horizontalalignment");

    el.left      = parseNumAttr (xml.getAttr ("left"), 0.0);
    el.top       = parseNumAttr (xml.getAttr ("top"), 0.0);
    el.minWidth  = parseNumAttr (xml.getAttr ("minwidth"), 0.0);
    el.minHeight = parseNumAttr (xml.getAttr ("minheight"), 0.0);
    el.maxWidth  = parseNumAttr (xml.getAttr ("maxwidth"), 0.0);
    el.maxHeight = parseNumAttr (xml.getAttr ("maxheight"), 0.0);
    el.width     = parseNumAttr (xml.getAttr ("width"), 0.0);
    el.height    = parseNumAttr (xml.getAttr ("height"), 0.0);
    el.hasExplicitZIndex = xml.hasAttr ("zindex");
    el.zIndex    = (int) std::lround (parseNumAttr (xml.getAttr ("zindex"), 0.0));
    el.visible   = parseBoolAttr (xml.getAttr ("visible"), true);
    el.enabled   = parseBoolAttr (xml.getAttr ("enabled"), true);
    el.alphaBlend = juce::jlimit (0.0, 255.0, parseNumAttr (xml.getAttr ("alphablend"), 255.0));
    el.passThrough = parseBoolAttr (xml.getAttr ("passthrough"), false);
    el.horizontalAlignment = xml.getAttr ("horizontalalignment").trim().toLowerCase();
    el.verticalAlignment   = xml.getAttr ("verticalalignment").trim().toLowerCase();

    el.backgroundImage       = xml.getAttr ("backgroundimage");
    el.backgroundColor       = xml.getAttr ("backgroundcolor");
    el.backgroundTiled       = parseBoolAttr (xml.getAttr ("backgroundtiled"), false);
    el.resizeBackgroundImage = parseBoolAttr (xml.getAttr ("resizebackgroundimage"), false);
    el.showBackground        = parseBoolAttr (xml.getAttr ("showbackground"), false);
    el.image                 = xml.getAttr ("image");
    el.hoverImage            = xml.getAttr ("hoverimage");
    el.downImage             = xml.getAttr ("downimage", xml.getAttr ("donwimage"));
    el.hoverDownImage        = xml.getAttr ("hoverdownimage", xml.getAttr ("downhoverimage"));
    el.disabledImage         = xml.getAttr ("disabledimage");
    el.mappingImage      = xml.getAttr ("mappingimage");
    el.mappingColorStr   = xml.getAttr ("mappingcolor");
    el.hasMappingColour  = parseWmpColor (el.mappingColorStr, el.mappingColour);
    el.hasExplicitTransparencyColor = xml.hasAttr ("transparencycolor");
    el.transparencyColor            = xml.getAttr ("transparencycolor");
    if (! el.hasExplicitTransparencyColor && parentIdx >= 0 && parentIdx < (int) v.elements.size())
    {
        juce::Colour parTransCol;
        if (parseWmpColor (v.elements[(size_t) parentIdx].transparencyColor, parTransCol)
            && parTransCol == juce::Colour (0xFFFF00FFu)
            && (el.tag == "subview" || el.tag == "buttongroup" || isButtonTag (el.tag) || isSliderTag (el.tag)))
        {
            el.transparencyColor = "#ff00ff";
        }
    }
    el.clippingImage     = xml.getAttr ("clippingimage");
    el.clippingColor     = xml.getAttr ("clippingcolor");

    el.foregroundImage    = xml.getAttr ("foregroundimage");
    el.positionImage      = xml.getAttr ("positionimage");
    el.thumbImage         = xml.getAttr ("thumbimage");
    el.thumbHoverImage    = xml.getAttr ("thumbhoverimage");
    el.thumbDownImage     = xml.getAttr ("thumbdownimage");
    el.thumbDisabledImage = xml.getAttr ("thumbdisabledimage");
    el.direction          = xml.getAttr ("direction").toLowerCase();
    el.borderSize         = parseNumAttr (xml.getAttr ("bordersize"), 0.0);
    el.minVal             = parseNumAttr (xml.getAttr ("min"), 0.0);
    el.maxVal             = parseNumAttr (xml.getAttr ("max"), 100.0);

    auto sanitizeStaticTextAttr = [] (const juce::String& raw) -> juce::String
    {
        if (isDynamicBindingValue (raw))
            return {};
        return resolveWmpResourceString (raw);
    };

    const auto rawValueAttr = xml.getAttr ("value");
    el.valueStr           = sanitizeStaticTextAttr (rawValueAttr);
    el.valueNum           = parseNumAttr (rawValueAttr, 0.0);
    el.sticky             = parseBoolAttr (xml.getAttr ("sticky"),
                                           el.tag == "shufflebutton" || el.tag == "repeatbutton" || el.tag == "mutebutton");
    el.down               = parseBoolAttr (xml.getAttr ("down"), false);
    el.slide              = parseBoolAttr (xml.getAttr ("slide"), true);
    el.useForegroundProgress = parseBoolAttr (xml.getAttr ("useforegroundprogress"), false);

    el.fontFace        = resolveWmpResourceString (xml.getAttr ("fontface"));
    el.fontSize        = juce::jmax (6.0, parseNumAttr (xml.getAttr ("fontsize"), 10.0));
    el.fontStyle       = (xml.getAttr ("fontstyle") + " " + xml.getAttr ("fontweight")).trim().toLowerCase();
    el.foregroundColor = xml.getAttr ("foregroundcolor");
    el.justification   = xml.getAttr ("justification", "left").toLowerCase();
    el.scrolling       = parseBoolAttr (xml.getAttr ("scrolling"), false);

    el.itemPlayingColor           = xml.getAttr ("itemplayingcolor");
    el.itemPlayingBackgroundColor = xml.getAttr ("itemplayingbackgroundcolor");
    el.disabledItemColor          = xml.getAttr ("disableditemcolor");
    el.columnsVisible             = parseBoolAttr (xml.getAttr ("columnsvisible"), false);
    el.levelColor                 = xml.getAttr ("levelcolor");
    el.peakColor                  = xml.getAttr ("peakcolor");
    el.barsDisplayMode            = (int) std::lround (parseNumAttr (xml.getAttr ("displaymode"), 0.0));
    el.barsTransparent            = parseBoolAttr (xml.getAttr ("transparent"), false);

    el.toolTip     = sanitizeStaticTextAttr (xml.getAttr ("tooltip"));
    el.upToolTip   = sanitizeStaticTextAttr (xml.getAttr ("uptooltip"));
    el.downToolTip = sanitizeStaticTextAttr (xml.getAttr ("downtooltip"));
    el.accName     = sanitizeStaticTextAttr (xml.getAttr ("accname"));
    el.cursor      = xml.getAttr ("cursor").toLowerCase();

    el.onClick                 = stripJScriptPrefix (xml.getAttr ("onclick"));
    el.onMouseOver             = stripJScriptPrefix (xml.getAttr ("onmouseover"));
    el.onMouseOut              = stripJScriptPrefix (xml.getAttr ("onmouseout"));
    el.onMouseDown             = stripJScriptPrefix (xml.getAttr ("onmousedown"));
    el.onMouseUp               = stripJScriptPrefix (xml.getAttr ("onmouseup"));
    el.onMouseMove             = stripJScriptPrefix (xml.getAttr ("onmousemove"));
    el.onDblClick              = stripJScriptPrefix (xml.getAttr ("ondblclick"));
    el.onDragBegin             = stripJScriptPrefix (xml.getAttr ("ondragbegin"));
    el.onDragEnd               = stripJScriptPrefix (xml.getAttr ("ondragend"));
    el.onPositionChange        = stripJScriptPrefix (xml.getAttr ("onpositionchange"));
    el.onValueChange           = stripJScriptPrefix (xml.getAttr ("value_onchange"));
    el.onEndMove               = stripJScriptPrefix (xml.getAttr ("onendmove"));
    el.onEndAlphaBlend         = stripJScriptPrefix (xml.getAttr ("onendalphablend"));
    el.onResize                = stripJScriptPrefix (xml.getAttr ("onresize"));
    el.onPlayStateChange       = stripJScriptPrefix (xml.getAttr ("playstatechange", xml.getAttr ("playstate_onchange")));
    el.onOpenStateChange       = stripJScriptPrefix (xml.getAttr ("openstatechange", xml.getAttr ("openstate_onchange")));
    el.onStatusChange          = stripJScriptPrefix (xml.getAttr ("status_onchange"));
    el.onCurrentPositionChange = stripJScriptPrefix (xml.getAttr ("currentposition_onchange"));
    el.onCurrentItemChange     = stripJScriptPrefix (xml.getAttr ("currentitemchange"));
    el.onCurrentPlaylistChange = stripJScriptPrefix (xml.getAttr ("currentplaylistchange", xml.getAttr ("currentplaylist_onchange")));
    el.onModeChange            = stripJScriptPrefix (xml.getAttr ("modechange"));
    el.onUrlChange             = stripJScriptPrefix (xml.getAttr ("url_onchange"));

    // Auto-size from primary image when width/height omitted.
    // Note: <customSlider> uses `positionImage` for its single-frame bounds (`image` may be a 20-frame sprite strip!).
    juce::String sizeImgName;
    if (el.tag == "customslider" && el.positionImage.isNotEmpty())
        sizeImgName = el.positionImage;
    else if (el.backgroundImage.isNotEmpty())
        sizeImgName = el.backgroundImage;
    else if (el.image.isNotEmpty())
        sizeImgName = el.image;
    else if (el.mappingImage.isNotEmpty())
        sizeImgName = el.mappingImage;
    else if (el.positionImage.isNotEmpty())
        sizeImgName = el.positionImage;

    if ((el.width <= 0.0 || el.height <= 0.0) && sizeImgName.isNotEmpty())
    {
        const auto sz = skin_->getImageSize (sizeImgName);
        if (sz.x > 0 && sz.y > 0)
        {
            if (el.width <= 0.0)  el.width  = (double) sz.x;
            if (el.height <= 0.0) el.height = (double) sz.y;
        }
    }

    // Auto-size omitted height on <text> & shorthand text elements from fontSize (per WMP SDK)
    if (isTextTag (el.tag) && ! el.hasExplicitHeight && el.height <= 0.0)
        el.height = juce::jmax (12.0, std::ceil (el.fontSize * 1.45) + 3.0);

    // Default semantic bindings for shorthand slider tags
    if (el.tag == "seekslider")
    {
        el.bindings.emplace_back ("max",   "wmpprop:player.currentmedia.duration");
        el.bindings.emplace_back ("value", "wmpprop:player.controls.currentposition");
    }
    else if (el.tag == "volumeslider")
    {
        el.minVal = 0.0;
        el.maxVal = 100.0;
        el.bindings.emplace_back ("value", "wmpprop:player.settings.volume");
    }
    else if (el.tag == "balanceslider")
    {
        el.minVal = -100.0;
        el.maxVal = 100.0;
        el.bindings.emplace_back ("value", "wmpprop:player.settings.balance");
    }

    // Default semantic bindings for shorthand text tags (<statusText>, <currentPositionText>, etc.)
    if (! xml.hasAttr ("value"))
    {
        if (el.tag == "statustext" || el.tag == "statusbar")
            el.bindings.emplace_back ("value", "wmpprop:player.status");
        else if (el.tag == "currentpositiontext")
            el.bindings.emplace_back ("value", "wmpprop:player.controls.currentpositionstring");
        else if (el.tag == "durationtext")
            el.bindings.emplace_back ("value", "wmpprop:player.currentmedia.durationstring");
        else if (el.tag == "titletext")
            el.bindings.emplace_back ("value", "wmpprop:player.currentmedia.name");
        else if (el.tag == "authortext" || el.tag == "artisttext")
            el.bindings.emplace_back ("value", "jscript:player.currentmedia.getiteminfo('author')");
        else if (el.tag == "albumtext")
            el.bindings.emplace_back ("value", "jscript:player.currentmedia.getiteminfo('WM/AlbumTitle')");
        else if (el.tag == "bitratetext")
            el.bindings.emplace_back ("value", "jscript:Math.round(player.network.bitrate/1000)+' Kbps'");
    }

    // Default wmpenabled: bindings for shorthand transport tags when XML didn't specify `enabled`
    if (! xml.hasAttr ("enabled"))
    {
        if (el.tag == "playelement" || el.tag == "playbutton")
            el.bindings.emplace_back ("enabled", "wmpenabled:player.controls.play");
        else if (el.tag == "pauseelement" || el.tag == "pausebutton")
            el.bindings.emplace_back ("enabled", "wmpenabled:player.controls.pause");
        else if (el.tag == "stopelement" || el.tag == "stopbutton")
            el.bindings.emplace_back ("enabled", "wmpenabled:player.controls.stop");
        else if (el.tag == "prevelement" || el.tag == "prevbutton")
            el.bindings.emplace_back ("enabled", "wmpenabled:player.controls.previous");
        else if (el.tag == "nextelement" || el.tag == "nextbutton")
            el.bindings.emplace_back ("enabled", "wmpenabled:player.controls.next");
        else if (el.tag == "rewelement" || el.tag == "rewbutton")
            el.bindings.emplace_back ("enabled", "wmpenabled:player.controls.fastreverse");
        else if (el.tag == "ffwdelement" || el.tag == "ffwdbutton")
            el.bindings.emplace_back ("enabled", "wmpenabled:player.controls.fastforward");
    }

    v.elements[(size_t) myIdx] = std::move (el);
    if (! v.elements[(size_t) myIdx].idLower.empty())
        v.idToIndex[v.elements[(size_t) myIdx].idLower] = myIdx;

    if (parentIdx >= 0)
        v.elements[(size_t) parentIdx].children.push_back (myIdx);

    const int nextGroupIdx = (xml.tag == "buttongroup") ? myIdx : parentGroupIdx;
    for (const auto& ch : xml.children)
        buildElementRecursive (v, *ch, myIdx, nextGroupIdx);

    // Sort children stably by zIndex ascending so lower zIndex paints first
    auto& kids = v.elements[(size_t) myIdx].children;
    std::stable_sort (kids.begin(), kids.end(),
                      [&v] (int a, int b)
                      {
                          return v.elements[(size_t) a].zIndex < v.elements[(size_t) b].zIndex;
                      });

    return myIdx;
}

// ============================================================================
// QuickJS Engine Setup & Native Bridge
// ============================================================================
void WmpSkinRuntime::setupViewJsEngine (ViewInstance& v)
{
    v.jsEngine = std::make_unique<juce::JavascriptEngine>();
    v.jsEngine->maximumExecutionTime = juce::RelativeTime::milliseconds (50);

    auto* bridge = new juce::DynamicObject();
    ViewInstance* viewPtr = &v;

    bridge->setMethod ("has", [this, viewPtr] (const juce::var::NativeFunctionArgs& a) -> juce::var
    {
        if (a.numArguments < 2) return false;
        if (++bridgeCallsThisExec_ > 2048)
        {
            if (viewPtr->jsEngine != nullptr) viewPtr->jsEngine->stop();
            return false;
        }
        const auto handle = a.arguments[0].toString();
        const auto prop   = a.arguments[1].toString().toLowerCase();
        // Claim known element/view properties so `with(__self)` doesn't shadow JS globals like Math/parseInt/var!
        if (handle == "view" || handle.startsWith ("el:"))
        {
            static const char* kElemProps[] = {
                "left", "top", "width", "height", "minwidth", "minheight",
                "visible", "enabled", "value", "min", "max",
                "down", "sticky", "zindex", "alphablend", "passthrough",
                "image", "hoverimage", "downimage", "disabledimage",
                "backgroundimage", "backgroundcolor", "foregroundcolor",
                "tooltip", "uptooltip", "downtooltip", "accname", "cursor", "id",
                "fontsize", "textwidth", "scrolling", "timerinterval",
                "foregroundprogress", "moveto", "alphablendto", "setcolumnresizemode",
                "currenteffecttype", "currentpreset", "currenteffecttitle", "currentpresettitle",
                "next", "previous", "nexteffect", "previouseffect",
                "nextpreset", "previouspreset",
                "itemcount", "selecteditem", "playlist",
                "deleteall", "appenditem", "deleteitem", "getitem",
                "minimize", "close", "returntomediacenter", "size", "focusobjectid"
            };
            for (const char* kp : kElemProps)
                if (prop == kp)
                    return true;
            const int idx = (handle == "view") ? 0 : handle.substring (3).getIntValue();
            if (idx >= 0 && idx < (int) viewPtr->elements.size())
                if (viewPtr->elements[(size_t) idx].extraProps.count (prop.toStdString()) > 0)
                    return true;
            return false;
        }
        return false;
    });

    bridge->setMethod ("get", [this, viewPtr] (const juce::var::NativeFunctionArgs& a) -> juce::var
    {
        if (a.numArguments < 2) return {};
        if (++bridgeCallsThisExec_ > 2048)
        {
            if (viewPtr->jsEngine != nullptr) viewPtr->jsEngine->stop();
            return {};
        }
        return jsBridgeGet (*viewPtr, a.arguments[0].toString(), a.arguments[1].toString());
    });

    bridge->setMethod ("set", [this, viewPtr] (const juce::var::NativeFunctionArgs& a) -> juce::var
    {
        if (a.numArguments < 3) return {};
        if (++bridgeCallsThisExec_ > 2048)
        {
            if (viewPtr->jsEngine != nullptr) viewPtr->jsEngine->stop();
            return {};
        }
        jsBridgeSet (*viewPtr, a.arguments[0].toString(), a.arguments[1].toString(), a.arguments[2]);
        return {};
    });

    bridge->setMethod ("call", [this, viewPtr] (const juce::var::NativeFunctionArgs& a) -> juce::var
    {
        if (a.numArguments < 2) return {};
        if (++bridgeCallsThisExec_ > 2048)
        {
            if (viewPtr->jsEngine != nullptr) viewPtr->jsEngine->stop();
            return {};
        }
        return jsBridgeCall (*viewPtr, a.arguments[0].toString(), a.arguments[1].toString(),
                             a.numArguments >= 3 ? a.arguments[2] : juce::var());
    });

    v.jsEngine->registerNativeObject ("__wmp", bridge);
    v.jsEngine->execute (kWmpJsBootstrap);

    if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
    {
        const auto area = disp->totalArea;
        if (area.getWidth() > 0 && area.getHeight() > 0)
        {
            v.jsEngine->execute ("event.screenWidth = " + juce::String (area.getWidth())
                                 + "; event.screenHeight = " + juce::String (area.getHeight()) + ";");
        }
    }

    // Expose every named element id in this view as a global case-insensitive Proxy
    juce::String bindCode;
    for (const auto& el : v.elements)
    {
        if (el.id.empty())
            continue;
        // Skip reserved global names already wired to system proxies
        if (el.idLower == "theme" || el.idLower == "view" || el.idLower == "player"
            || el.idLower == "controls" || el.idLower == "settings" || el.idLower == "network"
            || el.idLower == "mediacenter")
            continue;

        const auto escapedId = escapeJsStringLiteral (juce::String::fromUTF8 (el.id.data(), (int) el.id.size()));

        // Bind <view id="ErectorView"> / <view id="vwPlayer"> (index 0) directly to "view"
        // so scripts calling ErectorView.minimize()/close()/returnToMediaCenter() work cleanly!
        if (el.index == 0)
        {
            bindCode << "__wmpBindId(\"" << escapedId << "\", \"view\");\n";
            continue;
        }

        // Bind special WMP control tags (<EQUALIZERSETTINGS id="...">, <VIDEOSETTINGS id="...">) to their native handles
        if (el.tag == "equalizersettings")
        {
            bindCode << "__wmpBindId(\"" << escapedId << "\", \"eq\");\n";
            continue;
        }
        if (el.tag == "videosettings")
        {
            bindCode << "__wmpBindId(\"" << escapedId << "\", \"videosettings\");\n";
            continue;
        }

        bindCode << "__wmpBindId(\"" << escapedId << "\", \"el:" << el.index << "\");\n";
    }
    if (bindCode.isNotEmpty())
        v.jsEngine->execute (bindCode);

    // Load semicolon-separated scriptFile list (e.g. "headspace.js;res://wmploc.dll/RT_TEXT/#132;").
    // Per Microsoft WMP SDK (VIEW.scriptFile): if <view> omits scriptFile, check <theme scriptFile>,
    // then implicitly look for `<wmsBaseName>.js` in the archive (e.g. cubist.wms -> cubist.js, winamp.wms -> winamp.js).
    juce::String effectiveScriptFiles = v.scriptFileAttr.trim();
    if (effectiveScriptFiles.isEmpty() && skin_ != nullptr && skin_->themeRoot != nullptr)
        effectiveScriptFiles = skin_->themeRoot->getAttr ("scriptfile").trim();
    if (effectiveScriptFiles.isEmpty() && skin_ != nullptr && skin_->wmsEntryName.isNotEmpty())
    {
        auto base = skin_->wmsEntryName.replaceCharacter ('\\', '/');
        const int slash = base.lastIndexOfChar ('/');
        if (slash >= 0) base = base.substring (slash + 1);
        const int dot = base.lastIndexOfChar ('.');
        if (dot > 0)
        {
            const auto implicitJs = base.substring (0, dot) + ".js";
            if (skin_->hasEntry (implicitJs))
                effectiveScriptFiles = implicitJs;
        }
    }

    if (effectiveScriptFiles.isNotEmpty())
    {
        juce::StringArray files;
        files.addTokens (effectiveScriptFiles, ";,", "");
        for (auto sf : files)
        {
            sf = sf.trim();
            if (sf.isEmpty() || sf.startsWithIgnoreCase ("res://"))
                continue;
            const auto rawJs = skin_->readScriptText (sf);
            if (rawJs.getNumBytesAsUTF8() > 1024u * 1024u)
            {
                if (jsLoadErrors_.size() < 24)
                    jsLoadErrors_.push_back ("load(" + sf + "): script exceeds 1 MB sandbox limit");
                continue;
            }
            const auto code = preprocessJScriptForQuickJs (rawJs);
            if (code.isNotEmpty())
            {
                bridgeCallsThisExec_   = 0;
                openViewCallsThisExec_ = 0;
                const auto res = v.jsEngine->execute (code);
                if (res.failed())
                {
                    Y2K_LOG ("[WmpSkin] JS load warning (" + sf + "): " + res.getErrorMessage());
                    if (jsLoadErrors_.size() < 24)
                        jsLoadErrors_.push_back ("load(" + sf + "): " + res.getErrorMessage());
                }
            }
        }
    }
}

juce::var WmpSkinRuntime::jsBridgeGet (ViewInstance& v,
                                       const juce::String& handle,
                                       const juce::String& propLower)
{
    const auto h = handle.toStdString();
    const auto p = propLower.toStdString();

    if (h == "theme")
    {
        if (p == "currentviewid") return juce::String (primaryViewId_);
        if (p == "title")         return skin_->title;
        if (p == "author")        return skin_->author;
        return {};
    }

    if (h == "player")
    {
        if (p == "playstate") return currentWmpPlayState();
        if (p == "openstate") return currentWmpOpenState();
        if (p == "fullscreen") return fullScreen_;
        if (p == "versioninfo") return juce::String ("11.0.5721.5280");
        if (p == "status")
        {
            const int ps = currentWmpPlayState();
            if (ps == 3) return juce::String ("Playing");
            if (ps == 2) return juce::String ("Paused");
            if (ps == 6) return juce::String ("Buffering...");
            return juce::String ("Ready");
        }
        if (p == "url")
        {
            if (const auto* tr = engine_.getCurrentTrack())
                return tr->isStream() ? tr->streamUrl : tr->file.getFullPathName();
            return juce::String();
        }
        return {};
    }

    if (h == "currentplaylist")
    {
        if (p == "count") return engine_.getTrackCount();
        if (p == "name")  return juce::String ("Now Playing");
        return {};
    }

    if (h == "controls")
    {
        if (p == "currentposition")       return engine_.getCurrentPositionSec();
        if (p == "currentpositionstring") return formatTrackTime (engine_.getCurrentPositionSec());
        return {};
    }

    if (h == "settings")
    {
        if (p == "volume")  return juce::roundToInt (engine_.getVolume() * 100.0f);
        if (p == "balance") return juce::roundToInt (engine_.getBalance() * 100.0f);
        if (p == "mute")    return muted_;
        return {};
    }

    if (h == "currentmedia" || h.rfind ("track:", 0) == 0)
    {
        const bool isCurrent = (h == "currentmedia");
        const TrackEntry* tr = nullptr;
        if (isCurrent)
        {
            tr = engine_.getCurrentTrack();
        }
        else
        {
            const int ti = juce::String (h.substr (6)).getIntValue();
            const auto& tracks = engine_.getTracks();
            if (ti >= 0 && ti < (int) tracks.size())
                tr = &tracks[(size_t) ti];
        }

        if (p == "duration")
        {
            if (tr == nullptr) return 0.0;
            const double dur = isCurrent ? engine_.getCurrentDurationSec() : tr->durationSec;
            return juce::jmax (0.0, dur);
        }
        if (p == "durationstring")
        {
            const double dur = (tr == nullptr) ? 0.0
                                               : (isCurrent ? engine_.getCurrentDurationSec() : tr->durationSec);
            return formatTrackTime (dur);
        }
        if (p == "name")
        {
            if (tr == nullptr)
                return isCurrent ? juce::String ("Y2K AMP") : juce::String();
            if (isCurrent)
            {
                const auto live = engine_.getCurrentStreamLiveTitle();
                if (live.isNotEmpty())
                    return live;
            }
            return tr->displayTitle;
        }
        if (p == "sourceurl")
        {
            if (tr == nullptr) return juce::String();
            return tr->isStream() ? tr->streamUrl : tr->file.getFullPathName();
        }
        if (p == "imagesourcewidth" || p == "imagesourceheight")
            return 0; // audio-only player (keeps skins in visualizer mode, never video-only mode)
        return {};
    }

    if (h == "network")
    {
        const auto meta = engine_.getRadioMetadata();
        if (p == "bufferingprogress") return juce::roundToInt (meta.bufferProgress01 * 100.0f);
        if (p == "downloadprogress")  return engine_.isCurrentTrackStream()
                                                 ? juce::roundToInt (meta.bufferProgress01 * 100.0f)
                                                 : 100;
        if (p == "receptionquality")  return 100;
        if (p == "bitrate")
        {
            if (const auto* tr = engine_.getCurrentTrack())
                return juce::jmax (128, tr->bitrateKbps) * 1000;
            return 128000;
        }
        return {};
    }

    if (h == "eq")
    {
        if (p == "enhancedaudio" || p == "enable" || p == "enabled")
            return engine_.isEqEnabled();
        if (p == "bypass")
            return ! engine_.isEqEnabled();
        if (p.rfind ("gainlevel", 0) == 0)
        {
            const int band1Based = juce::String (p.substr (9)).getIntValue();
            if (band1Based >= 1 && band1Based <= 10)
                return (double) engine_.getEqBandDb (band1Based - 1);
        }
        if (p == "presetcount")   return 6;
        if (p == "currentpreset") return eqPresetIdx_;
        if (p == "currentpresettitle")
        {
            static const char* kPresets[] = { "Custom", "Rock", "Pop", "Electronic", "Jazz", "Flat" };
            return juce::String (kPresets[eqPresetIdx_ % 6]);
        }
        if (p == "speakersize") return eqSpeakerSize_;
        if (p == "currentspeakername")
        {
            static const char* kSpeakers[] = { "Headphones", "Normal Speakers", "Large Speakers" };
            return juce::String (kSpeakers[juce::jlimit (0, 2, eqSpeakerSize_)]);
        }
        if (p == "wowlevel")            return eqWowLevel_;
        if (p == "trubasslevel")        return eqTruBassLevel_;
        if (p == "crossfade")           return eqCrossFade_;
        if (p == "crossfadewindow")     return eqCrossFadeWindow_;
        if (p == "normalization")       return eqNormalization_;
        if (p == "enablesplinetension") return false;
        if (p == "splinetension")       return 2.5;
        return {};
    }

    if (h == "videosettings")
    {
        if (p == "brightness") return videoBrightness_;
        if (p == "contrast")   return videoContrast_;
        if (p == "hue")        return videoHue_;
        if (p == "saturation") return videoSaturation_;
        return {};
    }

    if (h == "mediacenter")
    {
        if (p == "effecttype")        return juce::String ("Bars and Waves");
        if (p == "effectpreset")      return effectStyleIdx_;
        if (p == "videozoom")         return videoZoom_;
        if (p == "videostretchtofit") return videoStretchToFit_;
        if (p == "videoshrinktofit")  return videoShrinkToFit_;
        if (p == "brightness")        return videoBrightness_;
        if (p == "contrast")     return videoContrast_;
        if (p == "hue")          return videoHue_;
        if (p == "saturation")   return videoSaturation_;
        if (p == "showtitles")   return showTitles_;
        if (p == "contrastmode") return contrastMode_;
        return {};
    }

    // Element or `view` (element 0)
    int elemIdx = -1;
    if (h == "view")
        elemIdx = 0;
    else if (h.rfind ("el:", 0) == 0)
        elemIdx = juce::String (h.substr (3)).getIntValue();

    if (elemIdx >= 0 && elemIdx < (int) v.elements.size())
    {
        const auto& el = v.elements[(size_t) elemIdx];
        if (p == "left")       return el.left;
        if (p == "top")        return el.top;
        if (p == "width")      return el.width;
        if (p == "height")     return el.height;
        if (p == "minwidth")   return el.minWidth;
        if (p == "minheight")  return el.minHeight;
        if (p == "maxwidth")   return el.maxWidth;
        if (p == "maxheight")  return el.maxHeight;
        if (p == "visible")    return el.visible;
        if (p == "enabled")    return el.enabled;
        if (p == "down")       return el.down;
        if (p == "sticky")     return el.sticky;
        if (p == "zindex")     return el.zIndex;
        if (p == "alphablend") return el.alphaBlend;
        if (p == "passthrough") return el.passThrough;
        if (p == "min")        return el.minVal;
        if (p == "max")        return el.maxVal;
        if (p == "value")      return isSliderTag (el.tag) ? juce::var (el.valueNum) : juce::var (el.valueStr);
        if (p == "image")      return el.image;
        if (p == "hoverimage") return el.hoverImage;
        if (p == "downimage")  return el.downImage;
        if (p == "hoverdownimage" || p == "downhoverimage") return el.hoverDownImage;
        if (p == "disabledimage")   return el.disabledImage;
        if (p == "backgroundimage") return el.backgroundImage;
        if (p == "backgroundcolor") return el.backgroundColor;
        if (p == "foregroundcolor") return el.foregroundColor;
        if (p == "itemplayingcolor")           return el.itemPlayingColor;
        if (p == "itemplayingbackgroundcolor") return el.itemPlayingBackgroundColor;
        if (p == "disableditemcolor")          return el.disabledItemColor;
        if (p == "tooltip")         return el.toolTip;
        if (p == "uptooltip")       return el.upToolTip;
        if (p == "downtooltip")     return el.downToolTip;
        if (p == "accname")         return el.accName;
        if (p == "cursor")          return el.cursor;
        if (p == "scrolling")       return el.scrolling;
        if (p == "textwidth")       return (double) measureElementTextWidth (el);
        if (p == "timerinterval")   return v.timerIntervalMs;
        if (p == "focusobjectid" && elemIdx == 0) return focusObjectId_;
        if (p == "id")              return juce::String (el.id);
        if (p == "itemcount")       return (isPlaylistTag (el.tag) && el.tag != "listbox") ? engine_.getTrackCount() : (int) el.listItems.size();
        if (p == "selecteditem")    return el.listSelectedItem;
        if (p == "currenteffecttype")  return juce::String ("Bars and Waves");
        if (p == "currentpreset")      return effectStyleIdx_;
        if (p == "currenteffecttitle") return juce::String ("Y2K Bars");
        if (p == "currentpresettitle")
        {
            static const char* kVisNames[] = { "Retro LED Bars", "Neon Scope", "Peak Fire", "Dual Mirror" };
            return juce::String (kVisNames[effectStyleIdx_ % 4]);
        }

        auto itEx = el.extraProps.find (p);
        if (itEx != el.extraProps.end())
            return itEx->second;
    }
    return {};
}

void WmpSkinRuntime::jsBridgeSet (ViewInstance& v,
                                  const juce::String& handle,
                                  const juce::String& propLower,
                                  const juce::var& val)
{
    const auto h = handle.toStdString();
    const auto p = propLower.toStdString();

    if (h == "theme")
    {
        if (p == "currentviewid")
        {
            const auto nextId = toLower (val.toString());
            if (! nextId.empty() && nextId != primaryViewId_)
                openViewById (nextId, true);
        }
        return;
    }

    if (h == "player")
    {
        if (p == "fullscreen")
        {
            fullScreen_ = parseJsBool (val);
            return;
        }
        if (p == "url")
        {
            const auto url = val.toString().trim();
            if (url.isNotEmpty() && callbacks_.onRequestOpenPlaylistHub)
                callbacks_.onRequestOpenPlaylistHub();
        }
        return;
    }

    if (h == "controls")
    {
        if (p == "currentposition")
        {
            double pos = 0.0;
            if (parseFiniteJsNumber (val, pos))
            {
                engine_.setPositionSec (juce::jmax (0.0, pos));
                if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
            }
        }
        return;
    }

    if (h == "settings")
    {
        if (p == "volume")
        {
            double volVal = 0.0;
            if (parseFiniteJsNumber (val, volVal))
            {
                const float norm = juce::jlimit (0.0f, 1.0f, (float) (volVal / 100.0));
                muted_ = false;
                engine_.setVolume (norm);
                if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
            }
        }
        else if (p == "balance")
        {
            double balVal = 0.0;
            if (parseFiniteJsNumber (val, balVal))
            {
                const float bal = juce::jlimit (-1.0f, 1.0f, (float) (balVal / 100.0));
                engine_.setBalance (bal);
                if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
            }
        }
        else if (p == "mute")
        {
            const bool nextMute = parseJsBool (val);
            if (nextMute != muted_)
            {
                if (nextMute)
                {
                    preMuteVolume_ = engine_.getVolume();
                    engine_.setVolume (0.0f);
                }
                else
                {
                    engine_.setVolume (preMuteVolume_ > 0.01f ? preMuteVolume_ : 0.85f);
                }
                muted_ = nextMute;
                if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
            }
        }
        return;
    }

    if (h == "eq")
    {
        if (p == "enhancedaudio" || p == "enable" || p == "enabled")
        {
            engine_.setEqEnabled (parseJsBool (val));
            if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
        }
        else if (p == "bypass")
        {
            engine_.setEqEnabled (! parseJsBool (val));
            if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
        }
        else if (p == "currentpreset")
        {
            double pv = 0.0;
            if (parseFiniteJsNumber (val, pv))
            {
                eqPresetIdx_ = (((int) std::lround (pv)) % 6 + 6) % 6;
                static constexpr float kPresetCurves[6][10] = {
                    {  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f },
                    {  4.5f,  3.0f,  1.5f, -0.5f, -1.0f,  0.5f,  2.5f,  3.5f,  4.0f,  4.0f },
                    { -1.0f,  1.5f,  3.0f,  3.5f,  2.0f,  0.0f, -1.0f, -1.0f,  0.5f,  1.5f },
                    {  5.0f,  4.0f,  1.5f,  0.0f, -1.5f,  1.5f,  3.0f,  4.0f,  5.0f,  4.5f },
                    {  2.5f,  1.5f,  0.5f,  1.0f, -1.0f, -1.0f,  0.5f,  1.5f,  2.5f,  3.0f },
                    {  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f }
                };
                for (int b = 0; b < 10; ++b)
                    engine_.setEqBandDb (b, kPresetCurves[eqPresetIdx_][b]);
                if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
                if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
            }
        }
        else if (p.rfind ("gainlevel", 0) == 0)
        {
            const int band1Based = juce::String (p.substr (9)).getIntValue();
            double dbVal = 0.0;
            if (band1Based >= 1 && band1Based <= 10 && parseFiniteJsNumber (val, dbVal))
            {
                const float db = juce::jlimit (-12.0f, 12.0f, (float) dbVal);
                engine_.setEqBandDb (band1Based - 1, db);
                if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
            }
        }
        else if (p == "speakersize")     { eqSpeakerSize_ = juce::jlimit (0, 2, (int) val); }
        else if (p == "wowlevel")        { eqWowLevel_ = juce::jlimit (0, 100, (int) val); }
        else if (p == "trubasslevel")    { eqTruBassLevel_ = juce::jlimit (0, 100, (int) val); }
        else if (p == "crossfade")       { eqCrossFade_ = parseJsBool (val); }
        else if (p == "crossfadewindow") { eqCrossFadeWindow_ = juce::jlimit (0, 10000, (int) val); }
        else if (p == "normalization")   { eqNormalization_ = parseJsBool (val); }
        return;
    }

    if (h == "videosettings")
    {
        if (p == "brightness") videoBrightness_ = juce::jlimit (-127, 127, (int) val);
        else if (p == "contrast")   videoContrast_   = juce::jlimit (-127, 127, (int) val);
        else if (p == "hue")        videoHue_        = juce::jlimit (-127, 127, (int) val);
        else if (p == "saturation") videoSaturation_ = juce::jlimit (-127, 127, (int) val);
        return;
    }

    if (h == "mediacenter")
    {
        if (p == "effectpreset")           { effectStyleIdx_ = ((int) val % 4 + 4) % 4; }
        else if (p == "videozoom")         { videoZoom_ = juce::jlimit (25, 400, (int) val); }
        else if (p == "videostretchtofit") { videoStretchToFit_ = parseJsBool (val); }
        else if (p == "videoshrinktofit")  { videoShrinkToFit_  = parseJsBool (val); }
        else if (p == "brightness")        videoBrightness_ = juce::jlimit (-127, 127, (int) val);
        else if (p == "contrast")   videoContrast_   = juce::jlimit (-127, 127, (int) val);
        else if (p == "hue")          videoHue_        = juce::jlimit (-127, 127, (int) val);
        else if (p == "saturation")   videoSaturation_ = juce::jlimit (-127, 127, (int) val);
        else if (p == "showtitles")   showTitles_      = parseJsBool (val);
        else if (p == "contrastmode") contrastMode_    = (int) val;
        return;
    }

    int elemIdx = -1;
    if (h == "view")
        elemIdx = 0;
    else if (h.rfind ("el:", 0) == 0)
        elemIdx = juce::String (h.substr (3)).getIntValue();

    if (elemIdx >= 0 && elemIdx < (int) v.elements.size())
    {
        auto& el = v.elements[(size_t) elemIdx];
        bool boundsTouched = false;
        bool viewResized   = false;
        double num = 0.0;
        if (p == "left")
        {
            if (parseFiniteJsNumber (val, num)) { el.left = num; el.jsMovedLeft = true; boundsTouched = (elemIdx == 0); }
        }
        else if (p == "top")
        {
            if (parseFiniteJsNumber (val, num)) { el.top = num; el.jsMovedTop = true; boundsTouched = (elemIdx == 0); }
        }
        else if (p == "width")
        {
            if (parseFiniteJsNumber (val, num))
            {
                double nw = juce::jmax (0.0, num);
                if (elemIdx == 0 && nw > 0.0)
                {
                    if (el.minWidth > 0.0) nw = juce::jmax (el.minWidth, nw);
                    if (el.maxWidth > 0.0) nw = juce::jmin (el.maxWidth, nw);
                }
                viewResized = (elemIdx == 0 && std::abs (el.width - nw) > 0.5);
                el.width = nw;
                el.hasExplicitWidth = true;
                if (elemIdx != 0) el.jsSizedWidth = true;
                boundsTouched = (elemIdx == 0);
            }
        }
        else if (p == "height")
        {
            if (parseFiniteJsNumber (val, num))
            {
                double nh = juce::jmax (0.0, num);
                if (elemIdx == 0 && nh > 0.0)
                {
                    if (el.minHeight > 0.0) nh = juce::jmax (el.minHeight, nh);
                    if (el.maxHeight > 0.0) nh = juce::jmin (el.maxHeight, nh);
                }
                viewResized = (elemIdx == 0 && std::abs (el.height - nh) > 0.5);
                el.height = nh;
                el.hasExplicitHeight = true;
                if (elemIdx != 0) el.jsSizedHeight = true;
                boundsTouched = (elemIdx == 0);
            }
        }
        else if (p == "minwidth")   { if (parseFiniteJsNumber (val, num)) el.minWidth = juce::jmax (0.0, num); }
        else if (p == "minheight")  { if (parseFiniteJsNumber (val, num)) el.minHeight = juce::jmax (0.0, num); }
        else if (p == "maxwidth")   { if (parseFiniteJsNumber (val, num)) el.maxWidth = juce::jmax (0.0, num); }
        else if (p == "maxheight")  { if (parseFiniteJsNumber (val, num)) el.maxHeight = juce::jmax (0.0, num); }
        else if (p == "visible")    { el.visible = parseJsBool (val); }
        else if (p == "enabled")    { el.enabled = parseJsBool (val); }
        else if (p == "down")       { el.down = parseJsBool (val); }
        else if (p == "passthrough") { el.passThrough = parseJsBool (val); }
        else if (p == "scrolling")  { el.scrolling = parseJsBool (val); }
        else if (p == "zindex")
        {
            if (parseFiniteJsNumber (val, num))
            {
                el.zIndex = (int) std::lround (num);
                el.hasExplicitZIndex = true;
                if (el.parentIdx >= 0 && el.parentIdx < (int) v.elements.size())
                {
                    auto& siblings = v.elements[(size_t) el.parentIdx].children;
                    std::stable_sort (siblings.begin(), siblings.end(), [&v] (int a, int b)
                    {
                        return v.elements[(size_t) a].zIndex < v.elements[(size_t) b].zIndex;
                    });
                }
            }
        }
        else if (p == "alphablend") { if (parseFiniteJsNumber (val, num)) el.alphaBlend = juce::jlimit (0.0, 255.0, num); }
        else if (p == "min")        { if (parseFiniteJsNumber (val, num)) el.minVal = num; }
        else if (p == "max")        { if (parseFiniteJsNumber (val, num)) el.maxVal = num; }
        else if (p == "value")
        {
            if (isSliderTag (el.tag))
            {
                if (parseFiniteJsNumber (val, num))
                    el.valueNum = num;
            }
            else
            {
                el.valueStr = resolveWmpResourceString (val.toString());
            }
        }
        else if (p == "image")
        {
            const auto nextImg = val.toString();
            if (el.image != nextImg || nextImg.endsWithIgnoreCase (".gif"))
            {
                el.image = nextImg;
                el.animElapsedMs = 0.0;
                el.animLastFrame = -1;
                el.animActiveImgKey.clear();
            }
        }
        else if (p == "hoverimage")      { el.hoverImage = val.toString(); }
        else if (p == "downimage")       { el.downImage = val.toString(); }
        else if (p == "hoverdownimage" || p == "downhoverimage") { el.hoverDownImage = val.toString(); }
        else if (p == "disabledimage")   { el.disabledImage = val.toString(); }
        else if (p == "backgroundimage")
        {
            const auto nextBg = val.toString();
            if (el.backgroundImage != nextBg || nextBg.endsWithIgnoreCase (".gif"))
            {
                el.backgroundImage = nextBg;
                el.animElapsedMs = 0.0;
                el.animLastFrame = -1;
                el.animActiveImgKey.clear();
            }
        }
        else if (p == "backgroundcolor")            { el.backgroundColor = val.toString(); }
        else if (p == "foregroundcolor")            { el.foregroundColor = val.toString(); }
        else if (p == "itemplayingcolor")           { el.itemPlayingColor = val.toString(); }
        else if (p == "itemplayingbackgroundcolor") { el.itemPlayingBackgroundColor = val.toString(); }
        else if (p == "disableditemcolor")          { el.disabledItemColor = val.toString(); }
        else if (p == "resizebackgroundimage")      { el.resizeBackgroundImage = parseJsBool (val); }
        else if (p == "backgroundtiled")            { el.backgroundTiled = parseJsBool (val); }
        else if (p == "tooltip")         { el.toolTip = resolveWmpResourceString (val.toString()); }
        else if (p == "uptooltip")       { el.upToolTip = resolveWmpResourceString (val.toString()); }
        else if (p == "downtooltip")     { el.downToolTip = resolveWmpResourceString (val.toString()); }
        else if (p == "accname")         { el.accName = resolveWmpResourceString (val.toString()); }
        else if (p == "cursor")          { el.cursor = val.toString().toLowerCase(); }
        else if (p == "selecteditem")    { el.listSelectedItem = (int) val; }
        else if (p == "currentpreset")   { effectStyleIdx_ = ((int) val % 4 + 4) % 4; }
        else if (p == "timerinterval" && elemIdx == 0)
        {
            if (parseFiniteJsNumber (val, num))
            {
                v.timerIntervalMs = juce::jmax (0.0, num);
                v.timerTripped = false;
            }
        }
        else if (p == "focusobjectid" && elemIdx == 0)
        {
            focusObjectId_ = val.toString();
        }
        else
        {
            el.extraProps[p] = val;
        }

        v.layoutDirty = true;
        if (viewResized)
        {
            evaluateBindingsForView (v, false);
            if (v.elements[0].onResize.isNotEmpty() && jsCallDepth_ < 8)
                execElementScript (v, 0, v.elements[0].onResize);
        }
        else if (v.designCaptured && (p == "width" || p == "height"))
        {
            applyAlignmentLayout (v);
        }
        if (boundsTouched)
            layoutOpenViews();
        if (callbacks_.onNeedsRepaint)
            callbacks_.onNeedsRepaint();
    }
}

juce::var WmpSkinRuntime::jsBridgeCall (ViewInstance& v,
                                        const juce::String& handle,
                                        const juce::String& methodLower,
                                        const juce::var& argsVar)
{
    const auto h = handle.toStdString();
    const auto m = methodLower.toStdString();
    const auto* arr = argsVar.getArray();
    auto argAt = [arr] (int i) -> juce::var
    {
        return (arr != nullptr && i >= 0 && i < arr->size()) ? (*arr)[i] : juce::var();
    };

    if (h == "theme")
    {
        if (m == "openview" || m == "openviewrelative")
        {
            openViewById (toLower (argAt (0).toString()), false);
            return {};
        }
        if (m == "closeview")
        {
            closeViewById (toLower (argAt (0).toString()));
            return {};
        }
        if (m == "savepreference")
        {
            preferences_[toLower (argAt (0).toString())] = argAt (1).toString();
            return {};
        }
        if (m == "loadpreference")
        {
            auto it = preferences_.find (toLower (argAt (0).toString()));
            // Official Microsoft WMP SDK spec: loadPreference returns "--" when key is not saved!
            return it != preferences_.end() ? juce::var (it->second) : juce::var (juce::String ("--"));
        }
        if (m == "loadstring")
        {
            return resolveWmpResourceString (argAt (0).toString());
        }
        if (m == "opendialog")
        {
            if (callbacks_.onRequestOpenPlaylistHub)
                callbacks_.onRequestOpenPlaylistHub();
            return juce::String();
        }
        return {};
    }

    if (h == "view" || h == "el:0")
    {
        if (m == "close")
        {
            // Closing a secondary opened view (e.g. eqView/plView) just closes that view;
            // closing the primary/only visible view requests closing Winamp cleanly.
            if (getVisibleViewCount() > 1 && ! v.isPrimary)
                closeViewById (v.idLower);
            else if (callbacks_.onRequestClose)
                callbacks_.onRequestClose();
            return {};
        }
        if (m == "minimize")
        {
            if (callbacks_.onRequestMinimize)
                callbacks_.onRequestMinimize();
            return {};
        }
        if (m == "returntomediacenter")
        {
            if (callbacks_.onRequestOpenPlaylistHub)
                callbacks_.onRequestOpenPlaylistHub();
            return {};
        }
        return {};
    }

    if (h == "player")
    {
        if (m == "launchurl" || m == "openurl")
        {
            // External website launches from WMP skins are unconditionally blocked (never spawn a browser).
            // Only notify the host UI toast when triggered by an explicit user click (ignore onLoad/onTimer noise).
            const auto urlStr = argAt (0).toString().trim();
            const bool safeScheme = urlStr.startsWithIgnoreCase ("http://")
                                 || urlStr.startsWithIgnoreCase ("https://");
            bool hasBadChar = (urlStr.length() > 2048);
            for (int ci = 0; ! hasBadChar && ci < urlStr.length(); ++ci)
                if ((int) urlStr[ci] < 0x20 || (int) urlStr[ci] == 0x7F)
                    hasBadChar = true;

            if (safeScheme && ! hasBadChar && inUserInteraction_)
            {
                lastBlockedUrl_ = urlStr;
                ++blockedUrlCount_;
                if (callbacks_.onExternalUrlBlocked)
                    callbacks_.onExternalUrlBlocked (urlStr);
            }
            return {};
        }
        return {};
    }

    if (h == "dvd")
    {
        if (m == "isavailable")
            return false;
        return {};
    }

    if (h == "controls")
    {
        if (m == "play")
        {
            if (engine_.getTrackCount() == 0)
            {
                if (callbacks_.onRequestOpenPlaylistHub)
                    callbacks_.onRequestOpenPlaylistHub();
            }
            else if (engine_.getPlayState() != PlayState::playing)
            {
                // Per Microsoft WMP SDK (IWMPControls::play): calling play() while already playing/buffering
                // MUST be a no-op so skins like Plus! Plasma Ball (which invoke player.controls.play() inside
                // PlayState_onchange on psPlaying) never tear down & re-buffer active live radio streams!
                engine_.play();
            }
            syncAudioEventsToViews();
            return {};
        }
        if (m == "pause")        { engine_.pause(); syncAudioEventsToViews(); return {}; }
        if (m == "stop")         { engine_.stop();  syncAudioEventsToViews(); return {}; }
        if (m == "previous")     { engine_.prevTrack(); syncAudioEventsToViews(); return {}; }
        if (m == "next")         { engine_.nextTrack();     syncAudioEventsToViews(); return {}; }
        if (m == "fastforward")  { engine_.setPositionSec (engine_.getCurrentPositionSec() + 5.0); return {}; }
        if (m == "fastreverse")  { engine_.setPositionSec (juce::jmax (0.0, engine_.getCurrentPositionSec() - 5.0)); return {}; }
        if (m == "isavailable")  { return isWmpActionAvailable (argAt (0).toString().toLowerCase()); }
        return {};
    }

    if (h == "settings")
    {
        if (m == "getmode")
        {
            const auto mode = argAt (0).toString().toLowerCase();
            if (mode == "shuffle") return engine_.isShuffle();
            if (mode == "loop")    return engine_.isRepeat();
            return false;
        }
        if (m == "setmode")
        {
            const auto mode = argAt (0).toString().toLowerCase();
            const bool on   = parseJsBool (argAt (1));
            if (mode == "shuffle") engine_.setShuffle (on);
            if (mode == "loop")    engine_.setRepeat (on);
            if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
            return {};
        }
        return {};
    }

    if (h == "currentmedia" || h.rfind ("track:", 0) == 0)
    {
        if (m == "getiteminfo" || m == "getiteminfobyatom")
        {
            auto attr = argAt (0).toString().trim().toLowerCase();
            if (attr.startsWithChar ('#'))
                attr = attr.substring (1);
            const TrackEntry* tr = nullptr;
            if (h == "currentmedia")
            {
                tr = engine_.getCurrentTrack();
            }
            else
            {
                const int ti = juce::String (h.substr (6)).getIntValue();
                const auto& tracks = engine_.getTracks();
                if (ti >= 0 && ti < (int) tracks.size())
                    tr = &tracks[(size_t) ti];
            }

            if (attr == "mediatype")
                return juce::String ("audio");
            if (attr == "filetype")
            {
                if (tr != nullptr && ! tr->isStream())
                {
                    auto ext = tr->file.getFileExtension().trimCharactersAtStart (".").toUpperCase();
                    if (ext.isNotEmpty())
                        return ext;
                }
                return juce::String ("Audio");
            }
            if (attr == "bitrate")
            {
                const int kbps = (tr != nullptr && tr->bitrateKbps > 0) ? tr->bitrateKbps : 128;
                return juce::String (kbps * 1000);
            }
            if (attr == "userrating" || attr == "usereffectiverating")
                return juce::String ("0");
            if (attr == "filesize")
            {
                if (tr != nullptr && ! tr->isStream() && tr->file.existsAsFile())
                    return juce::String (tr->file.getSize());
                return juce::String ("0");
            }

            if (tr != nullptr)
            {
                if (attr == "title" || attr == "name")
                {
                    if (h == "currentmedia")
                    {
                        const auto live = engine_.getCurrentStreamLiveTitle();
                        if (live.isNotEmpty()) return live;
                    }
                    return tr->displayTitle;
                }
                if (attr == "author" || attr == "artist" || attr == "wm/albumartist")
                {
                    if (tr->isStream())
                        return juce::String ("Global Radio");
                    const int sep = tr->displayTitle.indexOf (" - ");
                    if (sep > 0)
                        return tr->displayTitle.substring (0, sep).trim();
                    return juce::String();
                }
                if (attr == "duration")
                    return juce::String (tr->durationSec > 0.0 ? tr->durationSec : engine_.getCurrentDurationSec());
            }
            return juce::String();
        }
        return {};
    }

    if (h == "eq")
    {
        if (m == "reset")
        {
            engine_.resetEqFlat();
            eqPresetIdx_ = 0;
            if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
            if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
            return {};
        }
        if (m == "nextpreset" || m == "previouspreset")
        {
            eqPresetIdx_ = (eqPresetIdx_ + (m == "nextpreset" ? 1 : 5)) % 6;
            static constexpr float kPresetCurves[6][10] = {
                {  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f }, // Custom
                {  4.5f,  3.0f,  1.5f, -0.5f, -1.0f,  0.5f,  2.5f,  3.5f,  4.0f,  4.0f }, // Rock
                { -1.0f,  1.5f,  3.0f,  3.5f,  2.0f,  0.0f, -1.0f, -1.0f,  0.5f,  1.5f }, // Pop
                {  5.0f,  4.0f,  1.5f,  0.0f, -1.5f,  1.5f,  3.0f,  4.0f,  5.0f,  4.5f }, // Electronic
                {  2.5f,  1.5f,  0.5f,  1.0f, -1.0f, -1.0f,  0.5f,  1.5f,  2.5f,  3.0f }, // Jazz
                {  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f }  // Flat
            };
            engine_.setEqEnabled (true);
            for (int b = 0; b < 10; ++b)
                engine_.setEqBandDb (b, kPresetCurves[eqPresetIdx_][b]);
            if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
            if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
            return {};
        }
        if (m == "presettitle")
        {
            static const char* kPresets[] = { "Custom", "Rock", "Pop", "Electronic", "Jazz", "Flat" };
            const int idx = (((int) argAt (0)) % 6 + 6) % 6;
            return juce::String (kPresets[idx]);
        }
        if (m == "gainlevel" || m == "gainlevels")
        {
            const int band0 = juce::jlimit (0, 9, (int) argAt (0));
            if (arr != nullptr && arr->size() >= 2)
            {
                double dbVal = 0.0;
                if (parseFiniteJsNumber (argAt (1), dbVal))
                {
                    engine_.setEqBandDb (band0, juce::jlimit (-12.0f, 12.0f, (float) dbVal));
                    if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
                }
            }
            return (double) engine_.getEqBandDb (band0);
        }
        return {};
    }

    if (h == "videosettings")
    {
        if (m == "reset")
        {
            videoBrightness_ = videoContrast_ = videoHue_ = videoSaturation_ = 0;
            return {};
        }
        return {};
    }

    // Element methods (moveTo, alphaBlendTo, effects next/previous, listbox ops, etc.)
    if (h.rfind ("el:", 0) == 0)
    {
        const int elemIdx = juce::String (h.substr (3)).getIntValue();
        if (elemIdx >= 0 && elemIdx < (int) v.elements.size())
        {
            auto& el = v.elements[(size_t) elemIdx];
            if (m == "moveto")
            {
                const double nx = (double) argAt (0);
                const double ny = (double) argAt (1);
                const double ms = juce::jmax (0.0, (double) argAt (2));
                el.jsMovedLeft = true;
                el.jsMovedTop  = true;
                if (ms <= 1.0)
                {
                    el.left = nx;
                    el.top  = ny;
                    el.moveAnimActive = false;
                    if (el.onEndMove.isNotEmpty())
                        execElementScript (v, elemIdx, el.onEndMove);
                }
                else
                {
                    el.moveAnimActive = true;
                    el.moveStartX     = el.left;
                    el.moveStartY     = el.top;
                    el.moveEndX       = nx;
                    el.moveEndY       = ny;
                    el.moveElapsedMs  = 0.0;
                    el.moveDurationMs = ms;
                }
                if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
                return {};
            }
            if (m == "movesizeto")
            {
                const double nx = (double) argAt (0);
                const double ny = (double) argAt (1);
                const double nw = juce::jmax (0.0, (double) argAt (2));
                const double nh = juce::jmax (0.0, (double) argAt (3));
                const double ms = juce::jmax (0.0, (double) argAt (4));
                el.jsMovedLeft = true;
                el.jsMovedTop  = true;
                if (elemIdx != 0)
                {
                    el.jsSizedWidth  = true;
                    el.jsSizedHeight = true;
                }
                el.hasExplicitWidth  = true;
                el.hasExplicitHeight = true;
                if (ms <= 1.0)
                {
                    el.left   = nx;
                    el.top    = ny;
                    el.width  = nw;
                    el.height = nh;
                    el.moveAnimActive = false;
                    el.sizeAnimActive = false;
                    if (v.designCaptured) applyAlignmentLayout (v);
                    if (elemIdx == 0) layoutOpenViews();
                    if (el.onEndMove.isNotEmpty())
                        execElementScript (v, elemIdx, el.onEndMove);
                }
                else
                {
                    el.moveAnimActive = true;
                    el.moveStartX     = el.left;
                    el.moveStartY     = el.top;
                    el.moveEndX       = nx;
                    el.moveEndY       = ny;
                    el.moveElapsedMs  = 0.0;
                    el.moveDurationMs = ms;

                    el.sizeAnimActive = true;
                    el.sizeStartW     = el.width;
                    el.sizeStartH     = el.height;
                    el.sizeEndW       = nw;
                    el.sizeEndH       = nh;
                    el.sizeElapsedMs  = 0.0;
                    el.sizeDurationMs = ms;
                }
                if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
                return {};
            }
            if (m == "alphablendto")
            {
                const double targetA = juce::jlimit (0.0, 255.0, (double) argAt (0));
                const double ms      = juce::jmax (0.0, (double) argAt (1));
                if (ms <= 1.0)
                {
                    el.alphaBlend = targetA;
                    el.alphaAnimActive = false;
                    if (el.onEndAlphaBlend.isNotEmpty())
                        execElementScript (v, elemIdx, el.onEndAlphaBlend);
                }
                else
                {
                    el.alphaAnimActive = true;
                    el.alphaStart      = el.alphaBlend;
                    el.alphaEnd        = targetA;
                    el.alphaElapsedMs  = 0.0;
                    el.alphaDurationMs = ms;
                }
                if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
                return {};
            }
            if (m == "next" || m == "nexteffect" || m == "nextpreset")
            {
                effectStyleIdx_ = (effectStyleIdx_ + 1) % 4;
                if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
                return {};
            }
            if (m == "previous" || m == "previouseffect" || m == "previouspreset")
            {
                effectStyleIdx_ = (effectStyleIdx_ + 3) % 4;
                if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
                return {};
            }
            if (m == "deleteall")
            {
                el.listItems.clear();
                el.listSelectedItem = 0;
                return {};
            }
            if (m == "appenditem")
            {
                if (el.listItems.size() < 4096)
                    el.listItems.push_back (argAt (0).toString());
                return {};
            }
            if (m == "deleteitem")
            {
                const int idx = (int) argAt (0);
                if (idx >= 0 && idx < (int) el.listItems.size())
                    el.listItems.erase (el.listItems.begin() + idx);
                return {};
            }
            if (m == "getitem")
            {
                const int idx = (int) argAt (0);
                if (idx >= 0 && idx < (int) el.listItems.size())
                    return el.listItems[(size_t) idx];
                return juce::String();
            }
        }
    }

    return {};
}

void WmpSkinRuntime::execElementScript (ViewInstance& v, int elemIdx, const juce::String& script)
{
    if (v.jsEngine == nullptr || script.trim().isEmpty() || jsCallDepth_ >= 16)
        return;
    if (script.getNumBytesAsUTF8() > 65536u)
    {
        if (jsLoadErrors_.size() < 24)
            jsLoadErrors_.push_back ("exec: script exceeds 64 KB sandbox limit");
        return;
    }

    if (jsCallDepth_ == 0)
    {
        bridgeCallsThisExec_   = 0;
        openViewCallsThisExec_ = 0;
    }

    ++jsCallDepth_;
    const juce::String handle = (elemIdx == 0) ? juce::String ("view")
                                               : ("el:" + juce::String (elemIdx));
    juce::var args[2] = { handle, script };
    juce::Result err = juce::Result::ok();
    v.jsEngine->callFunction ("__wmpExecIn", juce::var::NativeFunctionArgs (juce::var(), args, 2), &err);
    --jsCallDepth_;

    if (err.failed() && jsLoadErrors_.size() < 24)
        jsLoadErrors_.push_back ("exec(" + handle + "): " + err.getErrorMessage());

    if (jsCallDepth_ == 0 && ! deferredDestroyViews_.empty())
    {
        auto toFree = std::move (deferredDestroyViews_);
        deferredDestroyViews_.clear();
    }
}

juce::var WmpSkinRuntime::evalElementExpression (ViewInstance& v, int elemIdx, const juce::String& expr)
{
    if (v.jsEngine == nullptr || expr.trim().isEmpty() || jsCallDepth_ >= 16)
        return {};
    if (expr.getNumBytesAsUTF8() > 65536u)
    {
        if (jsLoadErrors_.size() < 24)
            jsLoadErrors_.push_back ("eval: expression exceeds 64 KB sandbox limit");
        return {};
    }

    if (jsCallDepth_ == 0)
    {
        bridgeCallsThisExec_   = 0;
        openViewCallsThisExec_ = 0;
    }

    ++jsCallDepth_;
    const juce::String handle = (elemIdx == 0) ? juce::String ("view")
                                               : ("el:" + juce::String (elemIdx));
    juce::var args[2] = { handle, expr };
    juce::Result err = juce::Result::ok();
    auto out = v.jsEngine->callFunction ("__wmpEvalIn", juce::var::NativeFunctionArgs (juce::var(), args, 2), &err);
    --jsCallDepth_;

    if (err.failed() && jsLoadErrors_.size() < 24)
        jsLoadErrors_.push_back ("eval(" + handle + "): " + err.getErrorMessage());

    if (jsCallDepth_ == 0 && ! deferredDestroyViews_.empty())
    {
        auto toFree = std::move (deferredDestroyViews_);
        deferredDestroyViews_.clear();
    }
    return out;
}

bool WmpSkinRuntime::isWmpActionAvailable (const juce::String& actionLower) const
{
    const auto ps = engine_.getPlayState();
    const bool hasTracks = engine_.getTrackCount() > 0;
    if (actionLower == "play")        return ps != PlayState::playing;
    if (actionLower == "pause")       return ps == PlayState::playing;
    if (actionLower == "stop")        return ps == PlayState::playing || ps == PlayState::paused;
    if (actionLower == "previous")    return hasTracks;
    if (actionLower == "next")        return hasTracks;
    if (actionLower == "fastforward") return hasTracks && ! engine_.isCurrentTrackStream();
    if (actionLower == "fastreverse") return hasTracks && ! engine_.isCurrentTrackStream();
    if (actionLower == "currentposition") return hasTracks && ! engine_.isCurrentTrackStream();
    return true;
}

bool WmpSkinRuntime::evaluateBindingsForView (ViewInstance& v, bool playerOnly)
{
    if (v.jsEngine == nullptr || closing_)
        return false;

    // 固定外层 jsCallDepth_ > 0，防止任意元素绑定表达式（如切 view / closeView）在循环中途
    // 清空 deferredDestroyViews_ 把当前 ViewInstance v 与 v.elements 提前释放（UAF 闪退）。
    struct JsDepthScope
    {
        WmpSkinRuntime& self;
        explicit JsDepthScope (WmpSkinRuntime& r) : self (r)
        {
            if (self.jsCallDepth_ == 0)
            {
                self.bridgeCallsThisExec_   = 0;
                self.openViewCallsThisExec_ = 0;
            }
            ++self.jsCallDepth_;
        }
        ~JsDepthScope()
        {
            --self.jsCallDepth_;
            if (self.jsCallDepth_ == 0 && ! self.deferredDestroyViews_.empty())
            {
                auto toFree = std::move (self.deferredDestroyViews_);
                self.deferredDestroyViews_.clear();
            }
        }
    } depthGuard (*this);

    const std::string targetViewId = v.idLower;
    auto isTargetViewStillOpen = [this, &targetViewId]() -> bool
    {
        if (closing_)
            return false;
        for (const auto& ov : openViews_)
            if (ov != nullptr && ov->idLower == targetViewId)
                return true;
        return false;
    };

    const double passStartMs    = juce::Time::getMillisecondCounterHiRes();
    const double passDeadlineMs = passStartMs + 15.0;
    bool budgetExceeded = false;
    bool ranJsBinding   = false;
    bool singleBindingTimedOut = false;
    bool anyMutated     = false;

    auto setDoubleIfChanged = [&anyMutated] (double& dst, double next) noexcept
    {
        if (std::abs (dst - next) > 1e-6)
        {
            dst = next;
            anyMutated = true;
        }
    };
    auto setBoolIfChanged = [&anyMutated] (bool& dst, bool next) noexcept
    {
        if (dst != next)
        {
            dst = next;
            anyMutated = true;
        }
    };
    auto setIntIfChanged = [&anyMutated] (int& dst, int next) noexcept
    {
        if (dst != next)
        {
            dst = next;
            anyMutated = true;
        }
    };
    auto setStrIfChanged = [&anyMutated] (juce::String& dst, const juce::String& next)
    {
        if (dst != next)
        {
            dst = next;
            anyMutated = true;
        }
    };

    for (size_t ei = 0; ei < v.elements.size() && ! budgetExceeded; ++ei)
    {
        if (! isTargetViewStillOpen())
            return anyMutated;

        const size_t numBindings = v.elements[ei].bindings.size();
        for (size_t bi = 0; bi < numBindings; ++bi)
        {
            if (ei >= v.elements.size() || bi >= v.elements[ei].bindings.size())
                break;

            const auto attr = v.elements[ei].bindings[bi].first;
            const auto raw  = v.elements[ei].bindings[bi].second.trim();
            const auto low  = raw.toLowerCase();
            const int  elemIndex = v.elements[ei].index;

            if (playerOnly
                && ! low.contains ("player.")
                && ! low.contains ("eq.")
                && ! low.startsWith ("wmpenabled:")
                && ! low.startsWith ("wmpdisabled:"))
            {
                continue;
            }

            juce::var val;
            if (low.startsWith ("wmpenabled:"))
            {
                auto target = raw.substring (11).trim().toLowerCase();
                const int dot = target.lastIndexOfChar ('.');
                if (dot >= 0) target = target.substring (dot + 1);
                val = isWmpActionAvailable (target);
            }
            else if (low.startsWith ("wmpdisabled:"))
            {
                auto target = raw.substring (12).trim().toLowerCase();
                const int dot = target.lastIndexOfChar ('.');
                if (dot >= 0) target = target.substring (dot + 1);
                val = ! isWmpActionAvailable (target);
            }
            else if (low.startsWith ("wmpprop:") || low.startsWith ("wmppprop:") || low.startsWith ("jscript:"))
            {
                if (v.bindingsTripped || v.elements[ei].jsBindingsTripped)
                    continue;
                if (juce::Time::getMillisecondCounterHiRes() >= passDeadlineMs)
                {
                    budgetExceeded = true;
                    break;
                }
                ranJsBinding = true;
                const double exprStartMs = juce::Time::getMillisecondCounterHiRes();
                const int prefixLen = low.startsWith ("wmppprop:") ? 9 : 8;
                val = evalElementExpression (v, elemIndex, raw.substring (prefixLen).trim());
                const double exprElapsedMs = juce::Time::getMillisecondCounterHiRes() - exprStartMs;
                if (! isTargetViewStillOpen() || ei >= v.elements.size())
                    return true;

                if (exprElapsedMs > 40.0 || bridgeCallsThisExec_ > 2048)
                {
                    singleBindingTimedOut = true;
                    budgetExceeded = true;
                    if (++v.elements[ei].consecutiveJsBindingTimeouts >= 3)
                    {
                        v.elements[ei].jsBindingsTripped = true;
                        Y2K_LOG ("[WmpSkin] Disabled runaway element JS binding (el:"
                                 + juce::String (elemIndex) + ") in view: " + juce::String (v.id));
                    }
                    break;
                }
                else
                {
                    v.elements[ei].consecutiveJsBindingTimeouts = 0;
                }
            }

            if (val.isUndefined() || val.isVoid())
                continue;

            auto& el = v.elements[ei];

            // Avoid overwriting slider value while user is actively dragging that slider!
            if (draggingSlider_ && pressedElemIdx_ == el.index && attr == "value")
                continue;

            double num = 0.0;
            if (attr == "left")            { if (parseFiniteJsNumber (val, num)) setDoubleIfChanged (el.left, num); }
            else if (attr == "top")        { if (parseFiniteJsNumber (val, num)) setDoubleIfChanged (el.top, num); }
            else if (attr == "width")      { if (parseFiniteJsNumber (val, num)) setDoubleIfChanged (el.width, juce::jmax (0.0, num)); }
            else if (attr == "height")     { if (parseFiniteJsNumber (val, num)) setDoubleIfChanged (el.height, juce::jmax (0.0, num)); }
            else if (attr == "visible")    setBoolIfChanged (el.visible, parseJsBool (val));
            else if (attr == "enabled")    setBoolIfChanged (el.enabled, parseJsBool (val));
            else if (attr == "down")       setBoolIfChanged (el.down, parseJsBool (val));
            else if (attr == "scrolling")  setBoolIfChanged (el.scrolling, parseJsBool (val));
            else if (attr == "min")        { if (parseFiniteJsNumber (val, num)) setDoubleIfChanged (el.minVal, num); }
            else if (attr == "max")        { if (parseFiniteJsNumber (val, num)) setDoubleIfChanged (el.maxVal, num); }
            else if (attr == "alphablend") { if (parseFiniteJsNumber (val, num)) setDoubleIfChanged (el.alphaBlend, juce::jlimit (0.0, 255.0, num)); }
            else if (attr == "zindex")     { if (parseFiniteJsNumber (val, num)) setIntIfChanged (el.zIndex, (int) std::lround (num)); }
            else if (attr == "foregroundprogress") { if (parseFiniteJsNumber (val, num)) setDoubleIfChanged (el.foregroundProgress, num); }
            else if (attr == "value")
            {
                if (isSliderTag (el.tag))
                {
                    if (parseFiniteJsNumber (val, num))
                        setDoubleIfChanged (el.valueNum, num);
                }
                else
                {
                    setStrIfChanged (el.valueStr, resolveWmpResourceString (val.toString()));
                }
            }
            else if (attr == "tooltip")         el.toolTip     = resolveWmpResourceString (val.toString());
            else if (attr == "uptooltip")       el.upToolTip   = resolveWmpResourceString (val.toString());
            else if (attr == "downtooltip")     el.downToolTip = resolveWmpResourceString (val.toString());
            else if (attr == "cursor")          el.cursor      = val.toString().toLowerCase();
            else if (attr == "image")
            {
                const auto nextImg = val.toString();
                if (el.image != nextImg) { el.image = nextImg; el.animElapsedMs = 0.0; el.animLastFrame = -1; anyMutated = true; }
            }
            else if (attr == "hoverimage")      setStrIfChanged (el.hoverImage, val.toString());
            else if (attr == "downimage")       setStrIfChanged (el.downImage, val.toString());
            else if (attr == "disabledimage")   setStrIfChanged (el.disabledImage, val.toString());
            else if (attr == "backgroundimage")
            {
                const auto nextBg = val.toString();
                if (el.backgroundImage != nextBg) { el.backgroundImage = nextBg; el.animElapsedMs = 0.0; el.animLastFrame = -1; anyMutated = true; }
            }
            else if (attr == "backgroundcolor") setStrIfChanged (el.backgroundColor, val.toString());
            else if (attr == "foregroundcolor") setStrIfChanged (el.foregroundColor, val.toString());
        }

        if (! isTargetViewStillOpen() || ei >= v.elements.size())
            return true;

        auto& el = v.elements[ei];
        // Sync shorthand built-in toggle button states
        if (el.tag == "shufflebutton") setBoolIfChanged (el.down, engine_.isShuffle());
        else if (el.tag == "repeatbutton") setBoolIfChanged (el.down, engine_.isRepeat());
        else if (el.tag == "mutebutton") setBoolIfChanged (el.down, muted_);
    }

    if (! isTargetViewStillOpen())
        return true;

    const double passElapsedMs = juce::Time::getMillisecondCounterHiRes() - passStartMs;
    if (singleBindingTimedOut || budgetExceeded || passElapsedMs > 40.0 || bridgeCallsThisExec_ > 2048)
    {
        if (++v.consecutiveBindingTimeouts >= 3)
        {
            v.bindingsTripped = true;
            Y2K_LOG ("[WmpSkin] Disabled runaway JS expression bindings in view: " + juce::String (v.id));
        }
    }
    else if (ranJsBinding)
    {
        v.consecutiveBindingTimeouts = 0;
    }

    if (v.designCaptured && ! playerOnly)
        applyAlignmentLayout (v);

    v.layoutDirty = false;
    return anyMutated;
}

void WmpSkinRuntime::captureDesignGeometry (ViewInstance& v)
{
    for (auto& el : v.elements)
    {
        el.designLeft     = el.left;
        el.designTop      = el.top;
        el.designWidth    = el.width;
        el.designHeight   = el.height;
        el.appliedLayoutW = el.width;
        el.appliedLayoutH = el.height;
    }
    v.designCaptured = true;
}

void WmpSkinRuntime::applyAlignmentLayout (ViewInstance& v)
{
    if (! v.designCaptured || v.elements.empty())
        return;

    std::function<void (int)> walk = [&] (int idx)
    {
        auto& par = v.elements[(size_t) idx];
        if (par.tag == "view" || par.tag == "subview")
        {
            const double dW  = par.width  - par.designWidth;
            const double dH  = par.height - par.designHeight;
            const double ddW = par.width  - par.appliedLayoutW;
            const double ddH = par.height - par.appliedLayoutH;

            for (int ci : par.children)
            {
                auto& ch = v.elements[(size_t) ci];

                // Horizontal stretch / anchor (native Microsoft WMP SDK delta-anchoring)
                if (! ch.hasDynamicWidth && ! ch.jsSizedWidth && ch.horizontalAlignment == "stretch")
                    ch.width = juce::jmax (0.0, ch.designWidth + dW);

                if (! ch.hasDynamicLeft)
                {
                    if (! ch.hasExplicitLeft && ! ch.jsMovedLeft && ch.horizontalAlignment == "center" && par.width > 0.0)
                        ch.left = (par.width - ch.width) * 0.5;
                    else if (! ch.hasExplicitLeft && ! ch.jsMovedLeft && ch.horizontalAlignment == "right" && par.width > 0.0)
                        ch.left = par.width - ch.width;
                    else if (std::abs (ddW) > 1e-6)
                    {
                        if (ch.horizontalAlignment == "right")       ch.left += ddW;
                        else if (ch.horizontalAlignment == "center") ch.left += ddW * 0.5;
                    }
                }

                // Vertical stretch / anchor (native Microsoft WMP SDK delta-anchoring)
                if (! ch.hasDynamicHeight && ! ch.jsSizedHeight && ch.verticalAlignment == "stretch")
                    ch.height = juce::jmax (0.0, ch.designHeight + dH);

                if (! ch.hasDynamicTop)
                {
                    if (! ch.hasExplicitTop && ! ch.jsMovedTop && ch.verticalAlignment == "center" && par.height > 0.0)
                        ch.top = (par.height - ch.height) * 0.5;
                    else if (! ch.hasExplicitTop && ! ch.jsMovedTop && ch.verticalAlignment == "bottom" && par.height > 0.0)
                        ch.top = par.height - ch.height;
                    else if (std::abs (ddH) > 1e-6)
                    {
                        if (ch.verticalAlignment == "bottom")      ch.top += ddH;
                        else if (ch.verticalAlignment == "center") ch.top += ddH * 0.5;
                    }
                }

                walk (ci);
            }

            par.appliedLayoutW = par.width;
            par.appliedLayoutH = par.height;
        }
    };

    walk (0);
}

void WmpSkinRuntime::layoutOpenViews()
{
    if (reentrantLayout_)
        return;
    reentrantLayout_ = true;

    float curRight = 0.0f;
    float secY     = 0.0f;
    float maxW     = 0.0f;
    float maxH     = 0.0f;
    bool  placedFirst = false;

    for (auto& v : openViews_)
    {
        if (v->elements.empty())
            continue;
        const auto& r = v->root();
        if (r.width <= 4.0 || r.height <= 4.0 || ! r.visible)
            continue;

        if (! placedFirst)
        {
            v->dockOffset = { 0.0f, 0.0f };
            curRight = (float) r.width + 6.0f;
            maxW     = (float) r.width;
            maxH     = (float) r.height;
            placedFirst = true;
        }
        else
        {
            v->dockOffset = { curRight, secY };
            secY += (float) r.height + 6.0f;
            maxW = juce::jmax (maxW, curRight + (float) r.width);
            maxH = juce::jmax (maxH, secY - 6.0f);
        }
    }

    const juce::Point<int> nextSize {
        juce::jmax (64, (int) std::ceil (maxW)),
        juce::jmax (32, (int) std::ceil (maxH))
    };

    reentrantLayout_ = false;
    if (nextSize != totalLogicalSize_)
    {
        totalLogicalSize_ = nextSize;
        if (callbacks_.onBoundsChanged)
            callbacks_.onBoundsChanged();
    }
}

// ============================================================================
// Audio State Sync & 30Hz Tick (Animations + Timers + Bindings)
// ============================================================================
int WmpSkinRuntime::currentWmpPlayState() const noexcept
{
    if (engine_.isCurrentTrackStream())
    {
        const auto rs = engine_.getRadioStatus();
        if (rs == RadioStreamStatus::connecting || rs == RadioStreamStatus::buffering)
            return 6; // psBuffering
    }
    switch (engine_.getPlayState())
    {
        case PlayState::playing: return 3; // psPlaying
        case PlayState::paused:  return 2; // psPaused
        case PlayState::stopped:
        default:                 return 1; // psStopped
    }
}

int WmpSkinRuntime::currentWmpOpenState() const noexcept
{
    return engine_.getTrackCount() > 0 ? 13 : 0; // osMediaOpen : osUndefined
}

bool WmpSkinRuntime::syncAudioEventsToViews()
{
    const int ps = currentWmpPlayState();
    const int os = currentWmpOpenState();
    const int ti = engine_.getCurrentIndex();
    const int tc = engine_.getTrackCount();
    const double pos = engine_.getCurrentPositionSec();

    const bool psChanged  = (ps != lastPlayState_);
    const bool osChanged  = (os != lastOpenState_);
    const bool tiChanged  = (ti != lastTrackIndex_);
    const bool tcChanged  = (tc != lastTrackCount_);
    const bool posChanged = (std::abs (pos - lastPosSec_) >= 0.25);

    lastPlayState_  = ps;
    lastOpenState_  = os;
    lastTrackIndex_ = ti;
    lastTrackCount_ = tc;
    lastPosSec_     = pos;

    if (! psChanged && ! osChanged && ! tiChanged && ! tcChanged && ! posChanged)
        return false;

    bool anyChanged = (psChanged || osChanged || tiChanged || tcChanged);

    auto findAliveView = [this] (const std::string& idLower) -> ViewInstance*
    {
        for (auto& ov : openViews_)
            if (ov->idLower == idLower)
                return ov.get();
        return nullptr;
    };

    // Snapshot view IDs because event handlers may open/close views and free deferredDestroyViews_
    std::vector<std::string> viewIds;
    viewIds.reserve (openViews_.size());
    for (const auto& ov : openViews_)
        viewIds.push_back (ov->idLower);

    const double syncDeadlineMs = juce::Time::getMillisecondCounterHiRes() + 20.0;
    bool syncBudgetExceeded = false;

    for (const auto& vid : viewIds)
    {
        if (closing_ || syncBudgetExceeded)
            break;
        auto* vp = findAliveView (vid);
        if (vp == nullptr)
            continue;

        const int numElems = (int) vp->elements.size();
        for (int ei = 0; ei < numElems && ! syncBudgetExceeded; ++ei)
        {
            auto runIfPresent = [&] (bool cond, const juce::String ElementInstance::* field, int newStateArg = -1)
            {
                if (! cond || closing_ || syncBudgetExceeded)
                    return;
                auto* curV = findAliveView (vid);
                if (curV == nullptr || ei >= (int) curV->elements.size())
                    return;
                const auto scriptCopy = curV->elements[(size_t) ei].*field;
                if (scriptCopy.isNotEmpty())
                {
                    if (juce::Time::getMillisecondCounterHiRes() >= syncDeadlineMs)
                    {
                        syncBudgetExceeded = true;
                        return;
                    }
                    if (newStateArg >= 0 && curV->jsEngine != nullptr)
                        curV->jsEngine->execute ("NewState = newState = newstate = " + juce::String (newStateArg) + ";");
                    execElementScript (*curV, ei, scriptCopy);
                    anyChanged = true;
                }
            };

            runIfPresent (psChanged,                &ElementInstance::onPlayStateChange, ps);
            runIfPresent (osChanged,                &ElementInstance::onOpenStateChange, os);
            runIfPresent (tiChanged,                &ElementInstance::onCurrentItemChange);
            runIfPresent (tcChanged,                &ElementInstance::onCurrentPlaylistChange);
            runIfPresent (tiChanged,                &ElementInstance::onUrlChange);
            runIfPresent (psChanged || tiChanged,   &ElementInstance::onStatusChange);
            runIfPresent (posChanged,               &ElementInstance::onCurrentPositionChange);
        }

        if (auto* curV = findAliveView (vid))
        {
            const bool wasDirty    = curV->layoutDirty;
            const bool bindMutated = evaluateBindingsForView (*curV, ! (psChanged || osChanged || tiChanged || tcChanged));
            if (wasDirty || curV->layoutDirty || bindMutated)
                anyChanged = true;
        }
        else
        {
            anyChanged = true;
        }
    }

    return anyChanged;
}

bool WmpSkinRuntime::tick (double deltaSec)
{
    if (closing_ || openViews_.empty())
        return false;

    const double tickStartMs = juce::Time::getMillisecondCounterHiRes();
    const double dtMs = juce::jlimit (1.0, 120.0, deltaSec * 1000.0);
    bool changed = false;
    ++tickCounter_;
    marqueePhase_ += deltaSec;

    auto findAliveView = [this] (const std::string& idLower) -> ViewInstance*
    {
        for (auto& ov : openViews_)
            if (ov->idLower == idLower)
                return ov.get();
        return nullptr;
    };

    // Snapshot view IDs in inline stack storage so closing/switching views inside callbacks never heap-allocates at 30Hz
    juce::Array<std::string, juce::DummyCriticalSection, 8> viewIds;
    for (const auto& ov : openViews_)
        viewIds.add (ov->idLower);

    // 1) Advance moveTo / alphaBlendTo animations & view timers
    for (const auto& vid : viewIds)
    {
        auto* vp = findAliveView (vid);
        if (vp == nullptr)
            continue;

        std::vector<int> finishedMoveIndices;
        std::vector<int> finishedAlphaIndices;

        for (auto& el : vp->elements)
        {
            if (el.moveAnimActive)
            {
                el.moveElapsedMs += dtMs;
                const double t = juce::jlimit (0.0, 1.0, el.moveElapsedMs / juce::jmax (1.0, el.moveDurationMs));
                const double ease = t * (2.0 - t); // smooth quadratic ease-out
                el.left = el.moveStartX + (el.moveEndX - el.moveStartX) * ease;
                el.top  = el.moveStartY + (el.moveEndY - el.moveStartY) * ease;
                changed = true;
                if (t >= 1.0)
                {
                    el.left = el.moveEndX;
                    el.top  = el.moveEndY;
                    el.moveAnimActive = false;
                    if (el.onEndMove.isNotEmpty())
                        finishedMoveIndices.push_back (el.index);
                }
            }

            if (el.sizeAnimActive)
            {
                el.sizeElapsedMs += dtMs;
                const double t = juce::jlimit (0.0, 1.0, el.sizeElapsedMs / juce::jmax (1.0, el.sizeDurationMs));
                const double ease = t * (2.0 - t);
                el.width  = el.sizeStartW + (el.sizeEndW - el.sizeStartW) * ease;
                el.height = el.sizeStartH + (el.sizeEndH - el.sizeStartH) * ease;
                if (vp->designCaptured)
                    applyAlignmentLayout (*vp);
                changed = true;
                if (t >= 1.0)
                {
                    el.width  = el.sizeEndW;
                    el.height = el.sizeEndH;
                    el.sizeAnimActive = false;
                    if (vp->designCaptured)
                        applyAlignmentLayout (*vp);
                }
            }

            if (el.alphaAnimActive)
            {
                el.alphaElapsedMs += dtMs;
                const double t = juce::jlimit (0.0, 1.0, el.alphaElapsedMs / juce::jmax (1.0, el.alphaDurationMs));
                el.alphaBlend = el.alphaStart + (el.alphaEnd - el.alphaStart) * t;
                changed = true;
                if (t >= 1.0)
                {
                    el.alphaBlend = el.alphaEnd;
                    el.alphaAnimActive = false;
                    if (el.onEndAlphaBlend.isNotEmpty())
                        finishedAlphaIndices.push_back (el.index);
                }
            }

            // Advance animated GIFs (both container intro/looping shutters like XBOX/Catwoman AND active button hover/down/normal GIFs)
            if (el.visible && el.alphaBlend >= 4.0)
            {
                const juce::String* activeImgPtr = nullptr;
                if (el.tag == "view" || el.tag == "subview")
                {
                    activeImgPtr = &el.backgroundImage;
                }
                else if (isButtonTag (el.tag))
                {
                    const bool eHover = (hoverViewIdx_ >= 0 && hoverViewIdx_ < (int) openViews_.size()
                                         && vp == openViews_[(size_t) hoverViewIdx_].get() && hoverElemIdx_ == el.index);
                    const bool ePress = (pressedViewIdx_ >= 0 && pressedViewIdx_ < (int) openViews_.size()
                                         && vp == openViews_[(size_t) pressedViewIdx_].get() && pressedElemIdx_ == el.index);
                    activeImgPtr = &el.image;
                    if (! el.enabled && el.disabledImage.isNotEmpty())            activeImgPtr = &el.disabledImage;
                    else if (ePress && el.downImage.isNotEmpty())                 activeImgPtr = &el.downImage;
                    else if (el.down && eHover && el.hoverDownImage.isNotEmpty()) activeImgPtr = &el.hoverDownImage;
                    else if (el.down && el.downImage.isNotEmpty())                activeImgPtr = &el.downImage;
                    else if (eHover && el.hoverImage.isNotEmpty())                activeImgPtr = &el.hoverImage;
                }
                else
                {
                    activeImgPtr = el.backgroundImage.endsWithIgnoreCase (".gif") ? &el.backgroundImage : &el.image;
                }

                const bool isGif = (activeImgPtr != nullptr
                                    && activeImgPtr->length() > 4
                                    && activeImgPtr->endsWithIgnoreCase (".gif"));
                if (isGif)
                {
                    const juce::String& gifName = *activeImgPtr;
                    bool chainVis = true;
                    int p = el.parentIdx;
                    int guard = 0;
                    while (p >= 0 && p < (int) vp->elements.size() && guard++ < 32)
                    {
                        if (! vp->elements[(size_t) p].visible || vp->elements[(size_t) p].alphaBlend < 4.0)
                        {
                            chainVis = false;
                            break;
                        }
                        p = vp->elements[(size_t) p].parentIdx;
                    }
                    if (chainVis)
                    {
                        if (auto anim = skin_->getAnimatedImage (gifName, el.transparencyColor,
                                                                 el.clippingImage, el.clippingColor);
                            anim != nullptr && anim->isAnimated())
                        {
                            if (el.animActiveImgKey != gifName)
                            {
                                el.animActiveImgKey = gifName;
                                el.animElapsedMs    = 0.0;
                                el.animLastFrame    = -1;
                            }
                            const double maxPlayMs = (anim->maxPlays == 0)
                                                         ? 1.0e15
                                                         : (double) anim->totalDurationMs * (double) anim->maxPlays;
                            if (anim->maxPlays == 0 || el.animElapsedMs <= maxPlayMs)
                            {
                                el.animElapsedMs += dtMs;
                                if (anim->maxPlays > 0 && el.animElapsedMs > maxPlayMs + 1.0)
                                    el.animElapsedMs = maxPlayMs + 1.0;
                                const int nextFrame = anim->getFrameIndexForElapsedMs (el.animElapsedMs);
                                if (nextFrame != el.animLastFrame)
                                {
                                    el.animLastFrame = nextFrame;
                                    changed = true;
                                }
                            }
                        }
                    }
                }
                else if (el.animActiveImgKey.isNotEmpty())
                {
                    // Switched from animated hover/down GIF back to static image; reset so next hover replays from frame 0
                    el.animActiveImgKey.clear();
                    el.animElapsedMs = 0.0;
                    el.animLastFrame = -1;
                }
            }
        }

        for (int idx : finishedMoveIndices)
        {
            if (auto* curV = findAliveView (vid))
            {
                if (idx >= 0 && idx < (int) curV->elements.size())
                {
                    const auto scriptCopy = curV->elements[(size_t) idx].onEndMove;
                    if (scriptCopy.isNotEmpty())
                        execElementScript (*curV, idx, scriptCopy);
                }
            }
        }

        for (int idx : finishedAlphaIndices)
        {
            if (auto* curV = findAliveView (vid))
            {
                if (idx >= 0 && idx < (int) curV->elements.size())
                {
                    const auto scriptCopy = curV->elements[(size_t) idx].onEndAlphaBlend;
                    if (scriptCopy.isNotEmpty())
                        execElementScript (*curV, idx, scriptCopy);
                }
            }
        }

        // Fire view timer if scheduled (guarded with wall-clock budget, runaway circuit breaker, & safe re-lookup)
        if ((juce::Time::getMillisecondCounterHiRes() - tickStartMs) < 18.0)
        {
            if (auto* curV = findAliveView (vid))
            {
                if (! curV->timerTripped && curV->timerIntervalMs > 0.0 && curV->onTimerScript.isNotEmpty())
                {
                    curV->timerAccumMs += dtMs;
                    if (curV->timerAccumMs >= curV->timerIntervalMs)
                    {
                        curV->timerAccumMs = 0.0;
                        const auto scriptCopy = curV->onTimerScript;
                        const double tBefore = juce::Time::getMillisecondCounterHiRes();
                        execElementScript (*curV, 0, scriptCopy);
                        const double elapsed = juce::Time::getMillisecondCounterHiRes() - tBefore;

                        // Re-lookup by ID: onTimerScript may have closed/replaced this view!
                        if (auto* postV = findAliveView (vid))
                        {
                            if (elapsed > 45.0 || bridgeCallsThisExec_ > 2048)
                            {
                                if (++postV->consecutiveTimerTimeouts >= 3)
                                {
                                    postV->timerTripped = true;
                                    Y2K_LOG ("[WmpSkin] Disabled runaway onTimer in view: " + juce::String (postV->id));
                                }
                            }
                            else
                            {
                                postV->consecutiveTimerTimeouts = 0;
                            }
                        }
                        changed = true;
                    }
                }
            }
        }
    }

    // 2) Sync audio state transitions & periodic player bindings (budget-capped to never stall UI)
    if ((juce::Time::getMillisecondCounterHiRes() - tickStartMs) < 18.0)
        if (syncAudioEventsToViews())
            changed = true;

    if ((tickCounter_ % 3) == 0 && (juce::Time::getMillisecondCounterHiRes() - tickStartMs) < 18.0)
    {
        std::vector<std::string> bindViewIds;
        bindViewIds.reserve (openViews_.size());
        for (const auto& ov : openViews_)
            bindViewIds.push_back (ov->idLower);

        for (const auto& vid : bindViewIds)
        {
            if ((juce::Time::getMillisecondCounterHiRes() - tickStartMs) >= 18.0)
                break;
            if (auto* curV = findAliveView (vid))
            {
                const bool wasDirty    = curV->layoutDirty;
                const bool bindChanged = evaluateBindingsForView (*curV, ! wasDirty);
                if (wasDirty || curV->layoutDirty || bindChanged)
                    changed = true;
            }
            else
            {
                changed = true;
            }
        }
    }

    layoutOpenViews();
    return changed;
}

bool WmpSkinRuntime::hasActiveAnimations() const noexcept
{
    for (const auto& vp : openViews_)
    {
        if (vp == nullptr)
            continue;
        if (! vp->timerTripped && vp->timerIntervalMs > 0.0 && vp->onTimerScript.isNotEmpty())
            return true;
        if (vp->layoutDirty)
            return true;
        for (const auto& el : vp->elements)
        {
            if (el.moveAnimActive || el.sizeAnimActive || el.alphaAnimActive)
                return true;
            if (el.visible && el.alphaBlend >= 4.0 && el.animActiveImgKey.isNotEmpty())
                return true;
        }
    }
    return false;
}

bool WmpSkinRuntime::hasVisibleContinuousVisualizer() const noexcept
{
    try
    {
        for (const auto& vp : openViews_)
        {
            if (vp == nullptr || vp->elements.empty())
                continue;
            const auto& root = vp->root();
            if (! root.visible || root.width <= 4.0 || root.height <= 4.0 || root.alphaBlend <= 2.5)
                continue;

            auto checkTree = [&] (auto& self, int idx, int depth) -> bool
            {
                if (idx < 0 || idx >= (int) vp->elements.size() || depth > 32)
                    return false;
                const auto& el = vp->elements[(size_t) idx];
                if (! el.visible || el.alphaBlend <= 2.5 || isNonVisualTag (el.tag))
                    return false;

                if (isEffectsOrVideoTag (el.tag) && el.width > 0.0 && el.height > 0.0)
                    return true;

                if (isTextTag (el.tag) && el.scrolling && el.valueStr.isNotEmpty() && ! isHiddenLocText (*vp, el))
                {
                    const auto logRect = computeEffectiveTextRect (*vp, el, 0.0f, 0.0f);
                    if (! logRect.isEmpty() && measureElementTextWidth (el) > logRect.getWidth() + 1.0f)
                        return true;
                }

                if (el.tag == "view" || el.tag == "subview")
                {
                    for (int ci : el.children)
                        if (self (self, ci, depth + 1))
                            return true;
                }
                return false;
            };

            if (checkTree (checkTree, 0, 0))
                return true;
        }
    }
    catch (...)
    {
    }
    return false;
}

// ============================================================================
// Coordinate Math & Pixel-Accurate Hit Testing
// ============================================================================
juce::Point<float> WmpSkinRuntime::computeElementAbsPos (const ViewInstance& v, int elemIdx) const noexcept
{
    float x = v.dockOffset.x;
    float y = v.dockOffset.y;
    int cur = elemIdx;
    int guard = 0;
    while (cur >= 0 && cur < (int) v.elements.size() && guard++ < 32)
    {
        const auto& el = v.elements[(size_t) cur];
        if (cur > 0) // view root sits at dockOffset
        {
            x += (float) el.left;
            y += (float) el.top;
        }
        cur = el.parentIdx;
    }
    return { x, y };
}

juce::Rectangle<float> WmpSkinRuntime::computeElementAbsRect (const ViewInstance& v, int elemIdx) const noexcept
{
    if (elemIdx < 0 || elemIdx >= (int) v.elements.size())
        return {};
    const auto& el = v.elements[(size_t) elemIdx];
    const auto pos = computeElementAbsPos (v, elemIdx);
    return { pos.x, pos.y, (float) el.width, (float) el.height };
}

bool WmpSkinRuntime::isPointOpaqueInElement (const ViewInstance& v,
                                             const ElementInstance& el,
                                             juce::Point<float> localPt) const
{
    if (el.alphaBlend < 4.0)
        return false;

    if (isTextTag (el.tag))
    {
        if (isHiddenLocText (v, el))
            return false;
        const auto tr = computeEffectiveTextRect (v, el, 0.0f, 0.0f);
        return ! tr.isEmpty() && tr.contains (localPt);
    }

    if (localPt.x < 0.0f || localPt.y < 0.0f || localPt.x >= (float) el.width || localPt.y >= (float) el.height)
        return false;

    // ButtonGroup with mappingImage delegates per-button hits to mapped child regions;
    // check base image if mappingImage is absent OR showBackground="true" (e.g. Plus! Plasma Ball straps).
    if (el.tag == "buttongroup")
    {
        if ((el.mappingImage.isNotEmpty() && ! el.showBackground) || el.image.isEmpty())
            return false;
        auto im = skin_->getProcessedImage (el.image, el.transparencyColor, el.clippingImage, el.clippingColor);
        if (im.isValid())
        {
            const int ix = (int) localPt.x;
            const int iy = (int) localPt.y;
            if (ix >= 0 && iy >= 0 && ix < im.getWidth() && iy < im.getHeight())
                return im.getPixelAt (ix, iy).getAlpha() > 16;
        }
        return false;
    }

    // Standard buttons check image alpha
    if (isButtonTag (el.tag))
    {
        auto im = resolveElementFrame (el, el.image, el.transparencyColor, el.clippingImage, el.clippingColor);
        if (im.isValid())
        {
            const int ix = juce::jlimit (0, im.getWidth() - 1, (int) localPt.x);
            const int iy = juce::jlimit (0, im.getHeight() - 1, (int) localPt.y);
            return im.getPixelAt (ix, iy).getAlpha() > 16;
        }
        return el.width > 0.0 && el.height > 0.0;
    }

    // Per WMP SDK: <customSlider> positionImage uses ONLY grayscale pixels (R==G==B) for its active track;
    // colored pixels (#FF00FF / #0000FF) are click-through so curved arc sliders never block nearby buttons!
    if (el.tag == "customslider" && el.positionImage.isNotEmpty())
    {
        auto posIm = skin_->getRawImage (el.positionImage);
        if (posIm.isValid() && el.width > 0.0 && el.height > 0.0)
        {
            const int ix = juce::jlimit (0, posIm.getWidth()  - 1, (int) std::floor (localPt.x * (float) posIm.getWidth()  / (float) el.width));
            const int iy = juce::jlimit (0, posIm.getHeight() - 1, (int) std::floor (localPt.y * (float) posIm.getHeight() / (float) el.height));
            const auto c = posIm.getPixelAt (ix, iy);
            if (c.getAlpha() <= 16)
                return false;
            return std::abs ((int) c.getRed() - (int) c.getGreen()) <= 3
                && std::abs ((int) c.getGreen() - (int) c.getBlue()) <= 3;
        }
    }

    if (isEffectsOrVideoTag (el.tag) && el.clippingImage.isNotEmpty())
    {
        auto clipIm = skin_->getRawImage (el.clippingImage);
        if (clipIm.isValid() && el.width > 0.0 && el.height > 0.0)
        {
            juce::Colour maskKey = juce::Colours::black;
            parseWmpColor (el.clippingColor, maskKey);
            const int ix = juce::jlimit (0, clipIm.getWidth()  - 1, (int) std::floor (localPt.x * (float) clipIm.getWidth()  / (float) el.width));
            const int iy = juce::jlimit (0, clipIm.getHeight() - 1, (int) std::floor (localPt.y * (float) clipIm.getHeight() / (float) el.height));
            const auto cp = clipIm.getPixelAt (ix, iy);
            if (cp.getAlpha() <= 16 || WmpSkin::colorsMatchExactOrNear (cp, maskKey, 2))
                return false;
        }
        return true;
    }

    if (isEffectsOrVideoTag (el.tag) && shouldMaskTransparentViewEffects (v, el.index))
    {
        const juce::Point<float> viewLocalPt { (float) el.left + localPt.x, (float) el.top + localPt.y };
        return isPointInViewGraphicSubviews (v, viewLocalPt);
    }

    if (isSliderTag (el.tag) || isEffectsOrVideoTag (el.tag) || isPlaylistTag (el.tag))
        return true;

    // View / Subview:
    //   When a backgroundImage has transparencyColor / clippingColor / clippingImage, the image's alpha
    //   mask governs the shape (backgroundColor is NOT an opaque full-box fill behind clipped regions!).
    const bool imgHasMask = el.backgroundImage.isNotEmpty()
                         && hasEffectiveColorKeyOrClip (el.transparencyColor, el.clippingImage, el.clippingColor);

    if (! imgHasMask)
    {
        juce::Colour bgCol;
        if (parseWmpColor (el.backgroundColor, bgCol))
            return true;
    }

    if (el.backgroundImage.isNotEmpty())
    {
        auto im = resolveElementFrame (el, el.backgroundImage, el.transparencyColor,
                                       el.clippingImage, el.clippingColor);
        if (im.isValid())
        {
            int ix = (int) localPt.x;
            int iy = (int) localPt.y;
            if (el.backgroundTiled)
            {
                ix = ix % juce::jmax (1, im.getWidth());
                iy = iy % juce::jmax (1, im.getHeight());
            }
            else if (el.resizeBackgroundImage && el.width > 0.0 && el.height > 0.0)
            {
                ix = (int) std::floor (localPt.x * (float) im.getWidth()  / (float) el.width);
                iy = (int) std::floor (localPt.y * (float) im.getHeight() / (float) el.height);
            }
            if (ix >= 0 && iy >= 0 && ix < im.getWidth() && iy < im.getHeight())
                return im.getPixelAt (ix, iy).getAlpha() > 16;
        }
    }

    return false;
}

bool WmpSkinRuntime::shouldMaskTransparentViewEffects (const ViewInstance& v, int effElemIdx) const noexcept
{
    if (effElemIdx <= 0 || effElemIdx >= (int) v.elements.size())
        return false;
    const auto& el = v.elements[(size_t) effElemIdx];
    if (! isEffectsOrVideoTag (el.tag) || el.parentIdx != 0 || el.zIndex >= 0 || el.clippingImage.isNotEmpty())
        return false;
    if (el.width <= 0.0 || el.height <= 0.0)
        return false;

    const auto& root = v.elements[0];
    if (root.tag != "view" || root.backgroundImage.isNotEmpty()
        || hasExplicitClipMask (root.clippingImage, root.clippingColor))
        return false;

    juce::Colour rootBgCol;
    if (parseWmpColor (root.backgroundColor, rootBgCol))
        return false;

    // Require an overlapping behind-or-coplanar graphic <subview> (e.g. anemone.wmz blback.bmp z=-1,
    // ExtremeSports.wms drawer_wmp.bmp z=-2) whose opaque pixels establish the window HRGN for the VIS hole.
    const juce::Rectangle<double> effRect (el.left, el.top, el.width, el.height);
    for (int ci : root.children)
    {
        if (ci == effElemIdx || ci <= 0 || ci >= (int) v.elements.size())
            continue;
        const auto& sib = v.elements[(size_t) ci];
        if (sib.tag != "subview" || ! sib.visible || sib.alphaBlend <= 2.5 || sib.zIndex > el.zIndex)
            continue;

        juce::Colour sibBgCol;
        const bool sibGraphic = sib.backgroundImage.isNotEmpty() || parseWmpColor (sib.backgroundColor, sibBgCol);
        if (! sibGraphic)
            continue;

        const double sw = sib.width  > 0.0 ? sib.width  : root.width;
        const double sh = sib.height > 0.0 ? sib.height : root.height;
        const juce::Rectangle<double> sibRect (sib.left, sib.top, sw, sh);
        if (sibRect.intersects (effRect))
            return true;
    }
    return false;
}

bool WmpSkinRuntime::isPointInViewGraphicSubviews (const ViewInstance& v, juce::Point<float> viewLocalPt) const
{
    if (v.elements.empty())
        return false;
    const auto& root = v.elements[0];
    for (int ci : root.children)
    {
        if (ci <= 0 || ci >= (int) v.elements.size())
            continue;
        const auto& sib = v.elements[(size_t) ci];
        if (sib.tag != "subview" || ! sib.visible || sib.alphaBlend <= 2.5)
            continue;
        const juce::Point<float> sibLocal { viewLocalPt.x - (float) sib.left, viewLocalPt.y - (float) sib.top };
        if (sibLocal.x < 0.0f || sibLocal.y < 0.0f)
            continue;
        if (sib.width > 0.0 && sibLocal.x >= (float) sib.width)
            continue;
        if (sib.height > 0.0 && sibLocal.y >= (float) sib.height)
            continue;
        if (isPointOpaqueInElement (v, sib, sibLocal))
            return true;
    }
    return false;
}

WmpSkinRuntime::HitTarget WmpSkinRuntime::findHitTarget (juce::Point<float> logicalPt, bool interactiveOnly) const
{
    HitTarget best;

    std::function<bool (int, const ViewInstance&, int, float, float)> walk =
        [&] (int vi, const ViewInstance& v, int elemIdx, float parentX, float parentY) -> bool
    {
        const auto& el = v.elements[(size_t) elemIdx];
        if (! el.visible || el.alphaBlend < 4.0 || isNonVisualTag (el.tag))
            return false;

        const float absX = (elemIdx == 0) ? v.dockOffset.x : (parentX + (float) el.left);
        const float absY = (elemIdx == 0) ? v.dockOffset.y : (parentY + (float) el.top);
        const juce::Point<float> local { logicalPt.x - absX, logicalPt.y - absY };

        if (el.tag == "buttongroup")
        {
            if (interactiveOnly && el.passThrough)
                return false;
            if (local.x >= 0.0f && local.y >= 0.0f && local.x < (float) el.width && local.y < (float) el.height)
            {
                auto mapIm = skin_->getRawImage (el.mappingImage);
                if (mapIm.isValid())
                {
                    const int mx = (int) local.x;
                    const int my = (int) local.y;
                    if (mx >= 0 && my >= 0 && mx < mapIm.getWidth() && my < mapIm.getHeight())
                    {
                        const auto mp = mapIm.getPixelAt (mx, my);
                        for (int ci = (int) el.children.size() - 1; ci >= 0; --ci)
                        {
                            const auto& child = v.elements[(size_t) el.children[(size_t) ci]];
                            if (! child.visible || ! isButtonElementTag (child.tag) || ! child.hasMappingColour)
                                continue;
                            if (interactiveOnly && child.passThrough)
                                continue;
                            if (WmpSkin::colorsMatchExactOrNear (mp, child.mappingColour, 2))
                            {
                                best = { vi, child.index, local, true };
                                return true;
                            }
                        }
                    }
                }
                if (! interactiveOnly && isPointOpaqueInElement (v, el, local))
                {
                    best = { vi, elemIdx, local, false };
                    return true;
                }
            }
            return false;
        }

        // Per Microsoft WMP SDK (AmbientAttributes.zIndex):
        //   - Controls use zIndex relative to their container (< 0 behind backgroundImage, >= 0 above).
        //   - Nested <SUBVIEW>s with an explicit zIndex compare directly against their parent <SUBVIEW>'s
        //     zIndex (e.g. Xbox screenCover z=20 framing child xIntro z=19 & introAnim z=18).
        auto isBehindParentBg = [&el] (const ElementInstance& ch) noexcept -> bool
        {
            if (ch.zIndex < 0)
                return true;
            if (el.tag == "subview" && ch.tag == "subview" && ch.hasExplicitZIndex && ch.zIndex < el.zIndex)
                return true;
            return false;
        };

        // Per Microsoft WMP SDK (VIEW/SUBVIEW.clippingImage vs clippingColor):
        //   - Explicit clippingImage clips the ENTIRE container (both front and behind-bg children).
        //   - clippingColor without clippingImage clips behind-bg children against rawMask, while
        //     allowing front children painting non-clipKey pixels (e.g. Gorillaz / Nexus3) to remain clickable!
        auto isClippedOutByContainer = [&] (bool requireExplicitClipImg) -> bool
        {
            if ((el.tag != "view" && el.tag != "subview")
                || ! hasExplicitClipMask (el.clippingImage, el.clippingColor)
                || el.width <= 0.0 || el.height <= 0.0)
                return false;

            const bool usesClipImg = el.clippingImage.isNotEmpty();
            if (requireExplicitClipImg && ! usesClipImg)
                return false;
            if (! usesClipImg && el.backgroundImage.isEmpty())
                return false;

            auto rawMask = usesClipImg ? skin_->getRawImage (el.clippingImage)
                                       : skin_->getRawImage (el.backgroundImage);
            if (! rawMask.isValid() || rawMask.getWidth() <= 0 || rawMask.getHeight() <= 0)
                return false;

            if (local.x < 0.0f || local.y < 0.0f || local.x >= (float) el.width || local.y >= (float) el.height)
                return true;

            juce::Colour clipKey = juce::Colours::black;
            bool hasClipKey = parseWmpColor (el.clippingColor, clipKey);
            if (! hasClipKey && (el.clippingColor.trim().equalsIgnoreCase ("auto") || usesClipImg))
            {
                const auto p00 = rawMask.getPixelAt (0, 0);
                if (p00.getAlpha() > 16)
                {
                    clipKey = p00.withAlpha ((uint8_t) 255);
                    hasClipKey = true;
                }
            }
            const int mw = rawMask.getWidth();
            const int mh = rawMask.getHeight();
            int mx = 0, my = 0;
            if (usesClipImg || el.resizeBackgroundImage)
            {
                mx = (int) std::floor (local.x * (float) mw / (float) el.width);
                my = (int) std::floor (local.y * (float) mh / (float) el.height);
            }
            else if (el.backgroundTiled)
            {
                mx = ((int) std::floor (local.x) % mw + mw) % mw;
                my = ((int) std::floor (local.y) % mh + mh) % mh;
            }
            else
            {
                mx = (int) std::floor (local.x);
                my = (int) std::floor (local.y);
            }

            if (mx < 0 || my < 0 || mx >= mw || my >= mh)
                return true;
            const auto cp = rawMask.getPixelAt (mx, my);
            return usesClipImg
                ? (cp.getAlpha() <= 16 || (hasClipKey && WmpSkin::colorsMatchExactOrNear (cp, clipKey, 2)))
                : (hasClipKey && cp.getAlpha() > 16 && WmpSkin::colorsMatchExactOrNear (cp, clipKey, 2));
        };

        if (isClippedOutByContainer (true))
            return false;

        // Visit front children (above container background) first, then container itself,
        // then behind-background children (e.g. Headspace ears, Cerulean eye vis, Xbox intro GIFs behind screenCover).
        for (int ci = (int) el.children.size() - 1; ci >= 0; --ci)
        {
            const int childIdx = el.children[(size_t) ci];
            if (! isBehindParentBg (v.elements[(size_t) childIdx]))
                if (walk (vi, v, childIdx, absX, absY))
                    return true;
        }

        const bool ctrl = ! el.passThrough
                       && ((isButtonTag (el.tag) && el.enabled)
                           || (isSliderTag (el.tag) && el.enabled)
                           || isPlaylistTag (el.tag)
                           || ((isTextTag (el.tag) || isEffectsOrVideoTag (el.tag)) && el.enabled && el.onClick.isNotEmpty()));
        if (! (interactiveOnly && (! ctrl || el.passThrough)) && isPointOpaqueInElement (v, el, local))
        {
            best = { vi, elemIdx, local, ctrl };
            return true;
        }

        if (! isClippedOutByContainer (false))
        {
            for (int ci = (int) el.children.size() - 1; ci >= 0; --ci)
            {
                const int childIdx = el.children[(size_t) ci];
                if (isBehindParentBg (v.elements[(size_t) childIdx]))
                    if (walk (vi, v, childIdx, absX, absY))
                        return true;
            }
        }
        return false;
    };

    for (int vi = (int) openViews_.size() - 1; vi >= 0; --vi)
    {
        const auto& v = *openViews_[(size_t) vi];
        if (v.elements.empty() || v.root().width <= 4.0 || v.root().height <= 4.0)
            continue;
        if (walk (vi, v, 0, 0.0f, 0.0f))
            return best;
    }
    return best;
}

bool WmpSkinRuntime::hitTestPixel (juce::Point<int> localPx, float renderScale) const
{
    if (renderScale <= 0.0f || openViews_.empty())
        return false;
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };
    return findHitTarget (lp, false).elemIdx >= 0;
}

bool WmpSkinRuntime::isInteractiveControlAt (juce::Point<int> localPx, float renderScale) const
{
    if (renderScale <= 0.0f || openViews_.empty())
        return false;
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };
    const auto hit = findHitTarget (lp, true);
    return hit.elemIdx >= 0 && hit.isControl;
}

// ============================================================================
// Mouse Interaction & Built-in Control Dispatch
// ============================================================================
bool WmpSkinRuntime::handleMouseMove (juce::Point<int> localPx, float renderScale)
{
    if (renderScale <= 0.0f) return false;
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };
    const auto hit = findHitTarget (lp, true);
    const bool isInteractive = (hit.elemIdx >= 0 && hit.isControl);

    if (hit.viewIdx != hoverViewIdx_ || hit.elemIdx != hoverElemIdx_)
    {
        std::string nextViewId;
        if (hit.viewIdx >= 0 && hit.viewIdx < (int) openViews_.size())
            nextViewId = openViews_[(size_t) hit.viewIdx]->idLower;

        if (hoverViewIdx_ >= 0 && hoverViewIdx_ < (int) openViews_.size()
            && hoverElemIdx_ >= 0 && hoverElemIdx_ < (int) openViews_[(size_t) hoverViewIdx_]->elements.size())
        {
            auto& oldV  = *openViews_[(size_t) hoverViewIdx_];
            const auto outCode = oldV.elements[(size_t) hoverElemIdx_].onMouseOut;
            if (outCode.isNotEmpty())
                execElementScript (oldV, hoverElemIdx_, outCode);
        }

        // Re-resolve target view index in case onMouseOut mutated openViews_
        hoverViewIdx_ = -1;
        hoverElemIdx_ = -1;
        if (! nextViewId.empty())
        {
            for (int i = 0; i < (int) openViews_.size(); ++i)
            {
                if (openViews_[(size_t) i]->idLower == nextViewId
                    && hit.elemIdx >= 0 && hit.elemIdx < (int) openViews_[(size_t) i]->elements.size())
                {
                    hoverViewIdx_ = i;
                    hoverElemIdx_ = hit.elemIdx;
                    break;
                }
            }
        }

        if (hoverViewIdx_ >= 0 && hoverViewIdx_ < (int) openViews_.size()
            && hoverElemIdx_ >= 0 && hoverElemIdx_ < (int) openViews_[(size_t) hoverViewIdx_]->elements.size())
        {
            auto& newV  = *openViews_[(size_t) hoverViewIdx_];
            const auto overCode = newV.elements[(size_t) hoverElemIdx_].onMouseOver;
            if (overCode.isNotEmpty())
                execElementScript (newV, hoverElemIdx_, overCode);
        }

        if (callbacks_.onNeedsRepaint)
            callbacks_.onNeedsRepaint();
    }
    else if (hoverViewIdx_ >= 0 && hoverViewIdx_ < (int) openViews_.size()
             && hoverElemIdx_ >= 0 && hoverElemIdx_ < (int) openViews_[(size_t) hoverViewIdx_]->elements.size())
    {
        auto& curV  = *openViews_[(size_t) hoverViewIdx_];
        const auto moveCode = curV.elements[(size_t) hoverElemIdx_].onMouseMove;
        if (moveCode.isNotEmpty())
            execElementScript (curV, hoverElemIdx_, moveCode);
    }
    return isInteractive;
}

void WmpSkinRuntime::handleMouseExit()
{
    if (hoverElemIdx_ >= 0)
    {
        hoverViewIdx_ = -1;
        hoverElemIdx_ = -1;
        if (callbacks_.onNeedsRepaint)
            callbacks_.onNeedsRepaint();
    }
}

void WmpSkinRuntime::applySliderValue (ViewInstance& v, ElementInstance& el, double newVal, bool fromDragEnd)
{
    const std::string viewId = v.idLower;
    const int elemIdx        = el.index;
    const std::string tagCopy = el.tag;

    auto findAliveView = [this] (const std::string& idLower) -> ViewInstance*
    {
        for (auto& ov : openViews_)
            if (ov->idLower == idLower)
                return ov.get();
        return nullptr;
    };

    const double lo = juce::jmin (el.minVal, el.maxVal);
    const double hi = juce::jmax (el.minVal, el.maxVal);
    el.valueNum = juce::jlimit (lo, hi, newVal);
    const double clampedVal = el.valueNum;

    // Direct built-in bindings (e.g. wmpprop:player.settings.volume / eq.gainLevel1..10)
    bool handledDirectly = false;
    const auto bindingsCopy = el.bindings;
    const auto posCode  = el.onPositionChange;
    const auto valCode  = el.onValueChange;
    const auto dragCode = el.onDragEnd;

    for (const auto& b : bindingsCopy)
    {
        if (b.first != "value") continue;
        const auto low = b.second.trim().toLowerCase();
        if (! low.startsWith ("wmpprop:")) continue;
        const auto prop = low.substring (8).trim();
        auto* curV = findAliveView (viewId);
        if (curV == nullptr)
            break;
        if (prop == "player.settings.volume")
        {
            jsBridgeSet (*curV, "settings", "volume", clampedVal);
            handledDirectly = true;
        }
        else if (prop == "player.settings.balance")
        {
            jsBridgeSet (*curV, "settings", "balance", clampedVal);
            handledDirectly = true;
        }
        else if (prop == "player.controls.currentposition" && fromDragEnd)
        {
            jsBridgeSet (*curV, "controls", "currentposition", clampedVal);
            handledDirectly = true;
        }
        else if (prop.startsWith ("eq.gainlevel"))
        {
            jsBridgeSet (*curV, "eq", prop.substring (3), clampedVal);
            handledDirectly = true;
        }
    }

    if (posCode.isNotEmpty())
        if (auto* curV = findAliveView (viewId))
            execElementScript (*curV, elemIdx, posCode);
    if (valCode.isNotEmpty())
        if (auto* curV = findAliveView (viewId))
            execElementScript (*curV, elemIdx, valCode);
    if (fromDragEnd && dragCode.isNotEmpty())
    {
        if (auto* curV = findAliveView (viewId))
            execElementScript (*curV, elemIdx, dragCode);
    }
    else if (fromDragEnd && tagCopy == "seekslider" && ! handledDirectly)
    {
        if (auto* curV = findAliveView (viewId))
            jsBridgeSet (*curV, "controls", "currentposition", clampedVal);
    }

    if (callbacks_.onNeedsRepaint)
        callbacks_.onNeedsRepaint();
}

static double computeSliderValueFromPoint (const WmpSkin& skin,
                                           const juce::String& positionImage,
                                           const juce::String& direction,
                                           double width, double height,
                                           double borderSize, double minVal, double maxVal,
                                           double currentVal,
                                           juce::Point<float> localPt)
{
    if (positionImage.isNotEmpty())
    {
        auto posIm = skin.getRawImage (positionImage);
        if (posIm.isValid() && posIm.getWidth() > 0 && posIm.getHeight() > 0)
        {
            const int pw = posIm.getWidth();
            const int ph = posIm.getHeight();
            const int px = juce::jlimit (0, pw - 1,
                                         (width > 0.0) ? (int) std::floor (localPt.x * (float) pw / (float) width) : (int) localPt.x);
            const int py = juce::jlimit (0, ph - 1,
                                         (height > 0.0) ? (int) std::floor (localPt.y * (float) ph / (float) height) : (int) localPt.y);

            auto isGrayTrack = [] (juce::Colour c) noexcept -> bool
            {
                return c.getAlpha() > 16
                    && std::abs ((int) c.getRed() - (int) c.getGreen()) <= 3
                    && std::abs ((int) c.getGreen() - (int) c.getBlue()) <= 3;
            };

            const auto c0 = posIm.getPixelAt (px, py);
            if (isGrayTrack (c0))
                return minVal + ((double) c0.getRed() / 255.0) * (maxVal - minVal);

            // When dragging slightly off a curved/thin track onto colored non-track pixels (#FF00FF/#0000FF),
            // snap to the nearest grayscale track pixel within a small radius instead of jumping to 0% or 100%.
            for (int r = 1; r <= 12; ++r)
            {
                static constexpr int kDx[8] = { 1, -1, 0, 0, 1, -1, 1, -1 };
                static constexpr int kDy[8] = { 0, 0, 1, -1, 1, 1, -1, -1 };
                for (int d = 0; d < 8; ++d)
                {
                    const int nx = px + kDx[d] * r;
                    const int ny = py + kDy[d] * r;
                    if (nx >= 0 && ny >= 0 && nx < pw && ny < ph)
                    {
                        const auto cn = posIm.getPixelAt (nx, ny);
                        if (isGrayTrack (cn))
                            return minVal + ((double) cn.getRed() / 255.0) * (maxVal - minVal);
                    }
                }
            }
            return currentVal;
        }
    }

    const bool vertical = (direction == "up" || direction == "down" || direction == "vertical")
                       || (direction.isEmpty() && height > width * 1.25);
    const double pad = juce::jmax (0.0, borderSize);
    double t = 0.0;
    if (vertical)
    {
        const double span = juce::jmax (1.0, height - pad * 2.0);
        t = juce::jlimit (0.0, 1.0, ((double) localPt.y - pad) / span);
        if (direction != "down") // WMP vertical sliders default bottom=min, top=max
            t = 1.0 - t;
    }
    else
    {
        const double span = juce::jmax (1.0, width - pad * 2.0);
        t = juce::jlimit (0.0, 1.0, ((double) localPt.x - pad) / span);
        if (direction == "left")
            t = 1.0 - t;
    }
    return minVal + t * (maxVal - minVal);
}

bool WmpSkinRuntime::viewHasVisibleInteractiveControls (const ViewInstance& v) const noexcept
{
    for (int i = 1; i < (int) v.elements.size(); ++i)
    {
        const auto& el = v.elements[(size_t) i];
        if (! el.visible || el.passThrough || el.alphaBlend < 4.0)
            continue;
        const bool isCtrl = isButtonTag (el.tag) || isButtonElementTag (el.tag)
                         || isSliderTag (el.tag) || isPlaylistTag (el.tag);
        if (! isCtrl)
            continue;
        // Walk ancestors to confirm visible chain
        bool chainVis = true;
        int p = el.parentIdx;
        int guard = 0;
        while (p >= 0 && p < (int) v.elements.size() && guard++ < 32)
        {
            if (! v.elements[(size_t) p].visible || v.elements[(size_t) p].alphaBlend < 4.0)
            {
                chainVis = false;
                break;
            }
            p = v.elements[(size_t) p].parentIdx;
        }
        if (chainVis)
            return true;
    }
    return false;
}

bool WmpSkinRuntime::handleMouseDown (juce::Point<int> localPx, float renderScale)
{
    if (renderScale <= 0.0f) return false;
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };
    const auto hit = findHitTarget (lp, true);
    if (hit.elemIdx < 0 || ! hit.isControl)
    {
        // If user clicks an intro splash view (e.g. Disney Mix Central's 3s closed-pod intro)
        // that has a pending startup timer and zero visible controls yet, wake the intro immediately!
        for (auto& ov : openViews_)
        {
            if (! ov->timerTripped && ov->timerIntervalMs >= 1000.0 && ov->onTimerScript.isNotEmpty()
                && ! viewHasVisibleInteractiveControls (*ov))
            {
                ov->timerAccumMs = ov->timerIntervalMs;
            }
        }
        return false;
    }

    if (hit.viewIdx < 0 || hit.viewIdx >= (int) openViews_.size()
        || hit.elemIdx < 0 || hit.elemIdx >= (int) openViews_[(size_t) hit.viewIdx]->elements.size())
        return false;

    const std::string targetViewId = openViews_[(size_t) hit.viewIdx]->idLower;
    const int targetElemIdx        = hit.elemIdx;

    auto findViewIndexById = [this] (const std::string& idLower) -> int
    {
        for (int i = 0; i < (int) openViews_.size(); ++i)
            if (openViews_[(size_t) i]->idLower == idLower)
                return i;
        return -1;
    };

    pressedViewIdx_ = hit.viewIdx;
    pressedElemIdx_ = targetElemIdx;
    draggingSlider_ = false;

    {
        struct UserInteractGuard { bool& f; bool prev; UserInteractGuard (bool& b) : f (b), prev (b) { f = true; } ~UserInteractGuard() { f = prev; } } uiGuard { inUserInteraction_ };
        auto& v0 = *openViews_[(size_t) hit.viewIdx];
        const auto mdCode = v0.elements[(size_t) targetElemIdx].onMouseDown;
        if (mdCode.isNotEmpty())
            execElementScript (v0, targetElemIdx, mdCode);
    }

    int curVi = findViewIndexById (targetViewId);
    if (curVi < 0 || targetElemIdx >= (int) openViews_[(size_t) curVi]->elements.size())
    {
        pressedViewIdx_ = -1;
        pressedElemIdx_ = -1;
        return true;
    }
    pressedViewIdx_ = curVi;

    if (isSliderTag (openViews_[(size_t) curVi]->elements[(size_t) targetElemIdx].tag))
    {
        if (! openViews_[(size_t) curVi]->elements[(size_t) targetElemIdx].enabled)
            return true;
        draggingSlider_ = true;
        const auto dragBeginCode = openViews_[(size_t) curVi]->elements[(size_t) targetElemIdx].onDragBegin;
        if (dragBeginCode.isNotEmpty())
            execElementScript (*openViews_[(size_t) curVi], targetElemIdx, dragBeginCode);

        curVi = findViewIndexById (targetViewId);
        if (curVi < 0 || targetElemIdx >= (int) openViews_[(size_t) curVi]->elements.size())
        {
            pressedViewIdx_ = -1;
            pressedElemIdx_ = -1;
            draggingSlider_ = false;
            return true;
        }
        pressedViewIdx_ = curVi;
        auto& v  = *openViews_[(size_t) curVi];
        auto& el = v.elements[(size_t) targetElemIdx];
        const double nv = computeSliderValueFromPoint (*skin_, el.positionImage, el.direction,
                                                       el.width, el.height, el.borderSize,
                                                       el.minVal, el.maxVal, el.valueNum, hit.elemLocal);
        applySliderValue (v, el, nv, false);
        return true;
    }

    if (isPlaylistTag (openViews_[(size_t) curVi]->elements[(size_t) targetElemIdx].tag))
    {
        const auto& plEl = openViews_[(size_t) curVi]->elements[(size_t) targetElemIdx];
        const float headerOffset = (plEl.columnsVisible && plEl.height >= 48.0) ? 17.0f : 2.0f;
        if (hit.elemLocal.y < headerOffset)
            return true;
        const float rowH = 16.0f;
        const int row = plScrollRow_ + (int) std::floor ((hit.elemLocal.y - headerOffset) / rowH);
        if (row >= 0 && row < engine_.getTrackCount())
        {
            engine_.selectAndPlay (row);
            syncAudioEventsToViews();
            if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
        }
        return true;
    }

    if (callbacks_.onNeedsRepaint)
        callbacks_.onNeedsRepaint();
    return true;
}

bool WmpSkinRuntime::handleMouseDrag (juce::Point<int> localPx, float renderScale)
{
    if (! draggingSlider_ || renderScale <= 0.0f)
        return pressedElemIdx_ >= 0;

    if (pressedViewIdx_ < 0 || pressedViewIdx_ >= (int) openViews_.size())
        return false;
    auto& v = *openViews_[(size_t) pressedViewIdx_];
    if (pressedElemIdx_ < 0 || pressedElemIdx_ >= (int) v.elements.size())
        return false;

    auto& el = v.elements[(size_t) pressedElemIdx_];
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };
    const auto absPos = computeElementAbsPos (v, pressedElemIdx_);
    const juce::Point<float> elemLocal = lp - absPos;

    const double nv = computeSliderValueFromPoint (*skin_, el.positionImage, el.direction,
                                                   el.width, el.height, el.borderSize,
                                                   el.minVal, el.maxVal, el.valueNum, elemLocal);
    applySliderValue (v, el, nv, false);
    return true;
}

bool WmpSkinRuntime::handleMouseUp (juce::Point<int> localPx, float renderScale)
{
    if (pressedElemIdx_ < 0)
        return false;

    const int vi = pressedViewIdx_;
    const int ei = pressedElemIdx_;
    const bool wasSlider = draggingSlider_;
    pressedViewIdx_ = -1;
    pressedElemIdx_ = -1;
    draggingSlider_ = false;

    if (vi < 0 || vi >= (int) openViews_.size() || renderScale <= 0.0f)
        return true;

    if (ei < 0 || ei >= (int) openViews_[(size_t) vi]->elements.size())
        return true;

    const std::string targetViewId = openViews_[(size_t) vi]->idLower;
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };

    auto findViewIndexById = [this] (const std::string& idLower) -> int
    {
        for (int i = 0; i < (int) openViews_.size(); ++i)
            if (openViews_[(size_t) i]->idLower == idLower)
                return i;
        return -1;
    };

    {
        auto& v0 = *openViews_[(size_t) vi];
        const auto upCode = v0.elements[(size_t) ei].onMouseUp;
        if (upCode.isNotEmpty())
            execElementScript (v0, ei, upCode);
    }

    int curVi = findViewIndexById (targetViewId);
    if (curVi < 0 || ei >= (int) openViews_[(size_t) curVi]->elements.size())
    {
        if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
        return true;
    }

    if (wasSlider)
    {
        auto& curV  = *openViews_[(size_t) curVi];
        auto& curEl = curV.elements[(size_t) ei];
        const auto absPos = computeElementAbsPos (curV, ei);
        const double nv = computeSliderValueFromPoint (*skin_, curEl.positionImage, curEl.direction,
                                                       curEl.width, curEl.height, curEl.borderSize,
                                                       curEl.minVal, curEl.maxVal, curEl.valueNum, lp - absPos);
        applySliderValue (curV, curEl, nv, true);
        return true;
    }

    const auto hit = findHitTarget (lp, true);
    if (hit.viewIdx == curVi && hit.elemIdx == ei)
    {
        auto& curV  = *openViews_[(size_t) curVi];
        auto& curEl = curV.elements[(size_t) ei];
        if (curEl.enabled)
        {
            if (curEl.sticky)
                curEl.down = ! curEl.down;

            const auto clickCode = curEl.onClick;
            const auto clickLow  = clickCode.toLowerCase();
            // Avoid double-firing transport/settings when shorthand tag ALSO defines explicit onClick calling controls.*/settings.*
            const bool clickHandlesTransport = clickLow.contains ("controls.")
                                            || clickLow.contains ("settings.");
            if (! clickHandlesTransport)
                triggerBuiltinControlAction (curV, curEl);

            if (clickCode.isNotEmpty())
            {
                struct UserInteractGuard { bool& f; bool prev; UserInteractGuard (bool& b) : f (b), prev (b) { f = true; } ~UserInteractGuard() { f = prev; } } uiGuard { inUserInteraction_ };
                const int postVi = findViewIndexById (targetViewId);
                if (postVi >= 0 && ei < (int) openViews_[(size_t) postVi]->elements.size())
                    execElementScript (*openViews_[(size_t) postVi], ei, clickCode);
            }

            // Re-sync bindings across all still-open views after user action
            std::vector<std::string> viewIds;
            viewIds.reserve (openViews_.size());
            for (const auto& ov : openViews_)
                viewIds.push_back (ov->idLower);
            for (const auto& vid : viewIds)
            {
                const int idx = findViewIndexById (vid);
                if (idx >= 0)
                    evaluateBindingsForView (*openViews_[(size_t) idx], false);
            }
            layoutOpenViews();
        }
    }

    if (callbacks_.onNeedsRepaint)
        callbacks_.onNeedsRepaint();
    return true;
}

bool WmpSkinRuntime::handleMouseDoubleClick (juce::Point<int> localPx, float renderScale)
{
    if (renderScale <= 0.0f) return false;
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };
    const auto hit = findHitTarget (lp, true);
    if (hit.elemIdx >= 0 && hit.viewIdx >= 0 && hit.viewIdx < (int) openViews_.size()
        && hit.elemIdx < (int) openViews_[(size_t) hit.viewIdx]->elements.size())
    {
        auto& v            = *openViews_[(size_t) hit.viewIdx];
        const int elemIdx  = hit.elemIdx;
        const auto elemTag = v.elements[(size_t) elemIdx].tag;
        const auto dblCode = v.elements[(size_t) elemIdx].onDblClick;
        if (dblCode.isNotEmpty())
        {
            struct UserInteractGuard { bool& f; bool prev; UserInteractGuard (bool& b) : f (b), prev (b) { f = true; } ~UserInteractGuard() { f = prev; } } uiGuard { inUserInteraction_ };
            execElementScript (v, elemIdx, dblCode);
            return true;
        }
        if (isPlaylistTag (elemTag))
        {
            if (callbacks_.onRequestOpenPlaylistHub)
                callbacks_.onRequestOpenPlaylistHub();
            return true;
        }
    }
    return false;
}

bool WmpSkinRuntime::handleMouseWheel (juce::Point<int> localPx, float renderScale, float wheelDeltaY)
{
    if (renderScale <= 0.0f) return false;
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };
    const auto hit = findHitTarget (lp, true);
    if (hit.elemIdx >= 0 && hit.viewIdx >= 0 && hit.viewIdx < (int) openViews_.size())
    {
        const auto& el = openViews_[(size_t) hit.viewIdx]->elements[(size_t) hit.elemIdx];
        if (isPlaylistTag (el.tag))
        {
            const int step = wheelDeltaY > 0.0f ? -2 : 2;
            const int maxScroll = juce::jmax (0, engine_.getTrackCount() - 4);
            plScrollRow_ = juce::jlimit (0, maxScroll, plScrollRow_ + step);
            if (callbacks_.onNeedsRepaint) callbacks_.onNeedsRepaint();
            return true;
        }
    }
    return false;
}

void WmpSkinRuntime::triggerBuiltinControlAction (ViewInstance& v, ElementInstance& el)
{
    const auto& t = el.tag;
    if (t == "playbutton" || t == "playelement")
    {
        if (engine_.getTrackCount() == 0)
        {
            if (callbacks_.onRequestOpenPlaylistHub) callbacks_.onRequestOpenPlaylistHub();
        }
        else if (engine_.getPlayState() != PlayState::playing)
            engine_.play();
        syncAudioEventsToViews();
    }
    else if (t == "pausebutton" || t == "pauseelement")
    {
        engine_.pause();
        syncAudioEventsToViews();
    }
    else if (t == "stopbutton" || t == "stopelement")
    {
        engine_.stop();
        syncAudioEventsToViews();
    }
    else if (t == "prevbutton" || t == "prevelement")
    {
        engine_.prevTrack();
        syncAudioEventsToViews();
    }
    else if (t == "nextbutton" || t == "nextelement")
    {
        engine_.nextTrack();
        syncAudioEventsToViews();
    }
    else if (t == "rewbutton" || t == "rewelement")
    {
        engine_.setPositionSec (juce::jmax (0.0, engine_.getCurrentPositionSec() - 5.0));
    }
    else if (t == "ffwdbutton" || t == "ffwdelement")
    {
        engine_.setPositionSec (engine_.getCurrentPositionSec() + 5.0);
    }
    else if (t == "shufflebutton")
    {
        engine_.setShuffle (el.down);
        if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
    }
    else if (t == "repeatbutton")
    {
        engine_.setRepeat (el.down);
        if (callbacks_.onAudioStateMutated) callbacks_.onAudioStateMutated();
    }
    else if (t == "mutebutton")
    {
        jsBridgeSet (v, "settings", "mute", el.down);
    }
    else if (t == "returnbutton" || t == "playlistbutton")
    {
        if (el.onClick.isEmpty() && callbacks_.onRequestOpenPlaylistHub)
            callbacks_.onRequestOpenPlaylistHub();
    }
    else if (t == "minimizebutton")
    {
        if (el.onClick.isEmpty() && callbacks_.onRequestMinimize)
            callbacks_.onRequestMinimize();
    }
    else if (t == "closebutton")
    {
        if (el.onClick.isEmpty())
            jsBridgeCall (v, "view", "close", {});
    }
}

juce::String WmpSkinRuntime::resolveDisplayTooltip (const juce::String& raw) const
{
    auto s = raw.trim();
    if (s.isEmpty() || isDynamicBindingValue (s))
        return {};
    if (isWmpResourceUri (s))
        s = resolveWmpResourceString (s).trim();
    if (s.isEmpty())
        return {};

    // Localize common standard WMP control tooltips cleanly via y2k::tr
    const auto low = s.toLowerCase();
    if (low == "play")                         return y2k::tr ("Play");
    if (low == "pause")                        return y2k::tr ("Pause");
    if (low == "stop")                         return y2k::tr ("Stop");
    if (low == "previous")                     return y2k::tr ("Previous Track");
    if (low == "next")                         return y2k::tr ("Next Track");
    if (low == "rewind")                       return y2k::tr ("Rewind");
    if (low == "fast forward")                 return y2k::tr ("Fast Forward");
    if (low == "mute")                         return y2k::tr ("Mute");
    if (low == "sound")                        return y2k::tr ("Sound");
    if (low == "volume")                       return y2k::tr ("Volume");
    if (low == "balance")                      return y2k::tr ("Balance");
    if (low == "seek")                         return y2k::tr ("Seek");
    if (low == "minimize")                     return y2k::tr ("Minimize");
    if (low == "close")                        return y2k::tr ("Close");
    if (low == "shuffle")                      return y2k::tr ("Shuffle");
    if (low == "repeat")                       return y2k::tr ("Repeat");
    if (low == "reset")                        return y2k::tr ("Reset");
    if (low == "playlist")                     return y2k::tr ("Playlist");
    if (low == "equalizer")                    return y2k::tr ("Equalizer");
    if (low == "graphic equalizer")            return y2k::tr ("Graphic Equalizer");
    if (low == "video settings")               return y2k::tr ("Video Settings");
    if (low == "open media file")              return y2k::tr ("Open Media File");
    if (low == "switch to full mode")          return y2k::tr ("Switch to Full Mode");
    if (low == "return to full mode")          return y2k::tr ("Return to Full Mode");
    if (low == "toggle mini mode")             return y2k::tr ("Toggle Mini Mode");
    if (low == "return to main mode")          return y2k::tr ("Return to Main Mode");
    if (low == "show playlist")                return y2k::tr ("Show Playlist");
    if (low == "hide playlist")                return y2k::tr ("Hide Playlist");
    if (low == "show equalizer")               return y2k::tr ("Show Equalizer");
    if (low == "hide equalizer")               return y2k::tr ("Hide Equalizer");
    if (low == "show visualizations")          return y2k::tr ("Show Visualizations");
    if (low == "hide visualizations")          return y2k::tr ("Hide Visualizations");
    if (low == "next visualization")           return y2k::tr ("Next Visualization");
    if (low == "previous visualization")       return y2k::tr ("Previous Visualization");
    if (low == "audio controls")               return y2k::tr ("Audio Controls");
    if (low == "turn shuffle on")              return y2k::tr ("Turn Shuffle On");
    if (low == "turn shuffle off")             return y2k::tr ("Turn Shuffle Off");
    if (low == "turn repeat on")               return y2k::tr ("Turn Repeat On");
    if (low == "turn repeat off")              return y2k::tr ("Turn Repeat Off");
    return s;
}

juce::String WmpSkinRuntime::getTooltipAt (juce::Point<int> localPx, float renderScale) const
{
    if (renderScale <= 0.0f) return {};
    const juce::Point<float> lp { (float) localPx.x / renderScale, (float) localPx.y / renderScale };
    const auto hit = findHitTarget (lp, true);
    if (hit.elemIdx < 0 || hit.viewIdx < 0 || hit.viewIdx >= (int) openViews_.size())
        return {};
    const auto& el = openViews_[(size_t) hit.viewIdx]->elements[(size_t) hit.elemIdx];

    if (el.down)
        if (const auto t = resolveDisplayTooltip (el.downToolTip); t.isNotEmpty())
            return t;
    if (const auto t = resolveDisplayTooltip (el.upToolTip); t.isNotEmpty())
        return t;
    if (const auto t = resolveDisplayTooltip (el.toolTip); t.isNotEmpty())
        return t;
    if (const auto t = resolveDisplayTooltip (el.accName); t.isNotEmpty())
        return t;

    // Semantic fallback from shorthand WMP element tag
    if (el.tag == "playelement" || el.tag == "playbutton")   return y2k::tr ("Play");
    if (el.tag == "pauseelement" || el.tag == "pausebutton") return y2k::tr ("Pause");
    if (el.tag == "stopelement" || el.tag == "stopbutton")   return y2k::tr ("Stop");
    if (el.tag == "prevelement" || el.tag == "prevbutton")   return y2k::tr ("Previous Track");
    if (el.tag == "nextelement" || el.tag == "nextbutton")   return y2k::tr ("Next Track");
    if (el.tag == "rewelement" || el.tag == "rewbutton")     return y2k::tr ("Rewind");
    if (el.tag == "ffwdelement" || el.tag == "ffwdbutton")   return y2k::tr ("Fast Forward");
    if (el.tag == "shufflebutton")                           return y2k::tr ("Shuffle");
    if (el.tag == "repeatbutton")                            return y2k::tr ("Repeat");
    if (el.tag == "mutebutton")                              return y2k::tr ("Mute");
    if (el.tag == "returnbutton" || el.tag == "playlistbutton") return y2k::tr ("Return to Full Mode");
    if (el.tag == "minimizebutton")                             return y2k::tr ("Minimize");
    if (el.tag == "closebutton")                                return y2k::tr ("Close");
    if (el.tag == "equalizerbutton")                         return y2k::tr ("Equalizer");
    if (el.tag == "volumeslider")                            return y2k::tr ("Volume");
    if (el.tag == "balanceslider")                           return y2k::tr ("Balance");
    if (el.tag == "seekslider")                              return y2k::tr ("Seek");

    // Semantic fallback from onClick script when skin omitted tooltip
    const auto oc = el.onClick.toLowerCase();
    if (oc.contains (".close("))                return y2k::tr ("Close");
    if (oc.contains (".minimize("))             return y2k::tr ("Minimize");
    if (oc.contains ("returntomediacenter"))    return y2k::tr ("Return to Full Mode");
    if (oc.contains ("opendialog"))             return y2k::tr ("Open Media File");
    if (oc.contains ("controls.play"))          return y2k::tr ("Play");
    if (oc.contains ("controls.pause"))         return y2k::tr ("Pause");
    if (oc.contains ("controls.stop"))          return y2k::tr ("Stop");
    if (oc.contains ("controls.previous"))      return y2k::tr ("Previous Track");
    if (oc.contains ("controls.next"))          return y2k::tr ("Next Track");
    return {};
}

// ============================================================================
// Text Measurement & Layout Helpers
// ============================================================================
juce::Font WmpSkinRuntime::makeElementTextFont (const ElementInstance& el, float sc) const
{
    const float pxSize = juce::jmax (8.0f, (float) el.fontSize * 1.25f * sc);
    int styleFlags = juce::Font::plain;
    if (el.fontStyle.contains ("bold"))
        styleFlags |= juce::Font::bold;
    if (el.fontStyle.contains ("italic"))
        styleFlags |= juce::Font::italic;
    if (el.fontStyle.contains ("underline"))
        styleFlags |= juce::Font::underlined;
    return PinkXP::getNoteFont (pxSize, styleFlags);
}

float WmpSkinRuntime::measureElementTextWidth (const ElementInstance& el) const
{
    if (el.valueStr.isEmpty())
        return 0.0f;

    const auto fontGen = PinkXP::getFontGeneration();
    const auto appGen  = PinkXP::getAppearanceGeneration();
    if (el.cachedStrWidth1x >= 0.0f
        && el.cachedStrWidthFontGen == fontGen
        && el.cachedStrWidthAppGen == appGen
        && el.cachedStrWidthFontSize == el.fontSize
        && el.cachedStrWidthFontStyle == el.fontStyle
        && el.cachedStrWidthText == el.valueStr)
    {
        return el.cachedStrWidth1x;
    }

    const float w1x = juce::GlyphArrangement::getStringWidth (makeElementTextFont (el, 1.0f), el.valueStr);
    el.cachedStrWidthText      = el.valueStr;
    el.cachedStrWidthFontSize  = el.fontSize;
    el.cachedStrWidthFontStyle = el.fontStyle;
    el.cachedStrWidthFontGen   = fontGen;
    el.cachedStrWidthAppGen    = appGen;
    el.cachedStrWidth1x        = w1x;
    el.cachedStrWidthScale     = -1.0f;
    el.cachedStrWidthScaled    = -1.0f;
    return w1x;
}

bool WmpSkinRuntime::isHiddenLocText (const ViewInstance& v, const ElementInstance& el) const noexcept
{
    // TheSkinsFactory skins (Disney Mix Central, Alienware*) store localized string constants inside
    // bare <subview><text id="loc*" value="..." /></subview> blocks that specify NO geometry or styling.
    if (el.tag != "text")
        return false;
    if (el.hasExplicitLeft || el.hasExplicitTop || el.hasExplicitWidth || el.hasExplicitHeight
        || el.hasExplicitFontOrColor || el.onClick.isNotEmpty())
        return false;
    if (el.parentIdx > 0 && el.parentIdx < (int) v.elements.size())
    {
        const auto& p = v.elements[(size_t) el.parentIdx];
        if (p.tag == "subview" && ! p.hasExplicitWidth && ! p.hasExplicitHeight
            && ! p.hasExplicitLeft && ! p.hasExplicitTop
            && p.backgroundImage.isEmpty() && p.backgroundColor.isEmpty())
        {
            return true;
        }
    }
    return false;
}

juce::Rectangle<float> WmpSkinRuntime::computeEffectiveTextRect (const ViewInstance& v,
                                                                 const ElementInstance& el,
                                                                 float absX,
                                                                 float absY) const
{
    if (isHiddenLocText (v, el))
        return {};

    float h = (float) el.height;
    if (h <= 0.0f)
        h = juce::jmax (12.0f, std::ceil ((float) el.fontSize * 1.45f) + 3.0f);

    float w = (float) el.width;
    if (w <= 0.0f)
    {
        const bool stretchOrCenter = (el.horizontalAlignment == "center" || el.horizontalAlignment == "stretch");
        if (stretchOrCenter && el.parentIdx >= 0 && el.parentIdx < (int) v.elements.size()
            && v.elements[(size_t) el.parentIdx].width > 1.0)
        {
            w = juce::jmax (1.0f, (float) (v.elements[(size_t) el.parentIdx].width - el.left));
        }
        else if (el.valueStr.isNotEmpty())
        {
            w = juce::jmin (juce::jmax (16.0f, measureElementTextWidth (el) + 6.0f),
                            juce::jmax (64.0f, (float) v.root().width));
        }
    }

    if (w <= 0.0f || h <= 0.0f)
        return {};
    return { absX, absY, w, h };
}

// ============================================================================
// Rendering Pipeline (Scaled Freeform Transparency + Live Visualizer + Playlist)
// ============================================================================
void WmpSkinRuntime::paint (juce::Graphics& g,
                            float renderScale,
                            const std::array<float, 19>& visBars,
                            const std::array<float, 19>& visPeaks,
                            const std::array<juce::Colour, 16>& visRamp, bool exclusive, float deckPhase)
{
    if (openViews_.empty() || renderScale <= 0.0f)
        return;

    effectsRamp_ = visRamp;
    exclusiveEffects_ = exclusive;
    deckPhase_ = deckPhase;
    g.setImageResamplingQuality (renderScale == 1.0f ? juce::Graphics::lowResamplingQuality
                                                     : juce::Graphics::mediumResamplingQuality);

    for (const auto& v : openViews_)
    {
        if (v->elements.empty())
            continue;
        if (v->root().width <= 4.0 || v->root().height <= 4.0 || ! v->root().visible)
            continue;
        paintView (g, *v, renderScale, visBars, visPeaks);
    }
}

juce::Image WmpSkinRuntime::resolveElementFrame (const ElementInstance& el,
                                                 const juce::String& imgName,
                                                 const juce::String& transCol,
                                                 const juce::String& clipImg,
                                                 const juce::String& clipCol) const
{
    if (imgName.isEmpty())
        return {};
    if (imgName.endsWithIgnoreCase (".gif"))
    {
        if (auto anim = skin_->getAnimatedImage (imgName, transCol, clipImg, clipCol);
            anim != nullptr && anim->isAnimated())
        {
            const int idx = anim->getFrameIndexForElapsedMs (el.animElapsedMs);
            if (idx >= 0 && idx < (int) anim->frames.size())
                return anim->frames[(size_t) idx];
        }
    }
    return skin_->getProcessedImage (imgName, transCol, clipImg, clipCol);
}

void WmpSkinRuntime::paintView (juce::Graphics& g,
                                const ViewInstance& v,
                                float sc,
                                const std::array<float, 19>& visBars,
                                const std::array<float, 19>& visPeaks) const
{
    // Pass 1: windowless WMP element tree (including any <playlist> tucked inside a zIndex < 0 drawer like Headspace)
    paintElementTree (g, v, 0, v.dockOffset.x, v.dockOffset.y, 1.0f, sc, visBars, visPeaks, false);

    // Pass 2: windowed Win32 <playlist> controls whose ancestor chain all have zIndex >= 0 (e.g. Catwoman plView).
    // Fast O(E) skip when the view contains no visible non-listbox <playlist> with non-negative zIndex.
    bool hasAnyWindowedPlaylist = false;
    for (const auto& el : v.elements)
    {
        if (el.visible && el.alphaBlend > 2.5 && isPlaylistTag (el.tag) && el.tag != "listbox" && el.zIndex >= 0)
        {
            hasAnyWindowedPlaylist = true;
            break;
        }
    }
    if (hasAnyWindowedPlaylist)
        paintElementTree (g, v, 0, v.dockOffset.x, v.dockOffset.y, 1.0f, sc, visBars, visPeaks, true);
}

void WmpSkinRuntime::paintElementTree (juce::Graphics& g,
                                       const ViewInstance& v,
                                       int elemIdx,
                                       float parentAbsX,
                                       float parentAbsY,
                                       float parentAlpha,
                                       float sc,
                                       const std::array<float, 19>& visBars,
                                       const std::array<float, 19>& visPeaks,
                                       bool paintWindowedPlaylistsPass) const
{
    const auto& el = v.elements[(size_t) elemIdx];
    if (! el.visible || isNonVisualTag (el.tag))
        return;

    // Pass 2 only promotes <playlist> controls whose entire ancestor chain has zIndex >= 0
    // (preserving tucked zIndex < 0 drawers like Headspace sPlEar behind the main face!).
    if (paintWindowedPlaylistsPass && elemIdx != 0 && el.zIndex < 0)
        return;

    const float alpha = parentAlpha * (float) juce::jlimit (0.0, 1.0, el.alphaBlend / 255.0);
    if (alpha <= 0.01f)
        return;

    const float absX = (elemIdx == 0) ? parentAbsX : (parentAbsX + (float) el.left);
    const float absY = (elemIdx == 0) ? parentAbsY : (parentAbsY + (float) el.top);
    const juce::Rectangle<float> dst { absX * sc, absY * sc, (float) el.width * sc, (float) el.height * sc };

    const bool isHovered = (hoverViewIdx_ >= 0 && hoverViewIdx_ < (int) openViews_.size()
                            && &v == openViews_[(size_t) hoverViewIdx_].get() && hoverElemIdx_ == elemIdx);
    const bool isPressed = (pressedViewIdx_ >= 0 && pressedViewIdx_ < (int) openViews_.size()
                            && &v == openViews_[(size_t) pressedViewIdx_].get() && pressedElemIdx_ == elemIdx);

    auto drawImgScaled = [&] (const juce::Image& im, juce::Rectangle<float> target)
    {
        if (! im.isValid() || target.isEmpty())
            return;
        g.setOpacity (alpha);
        g.drawImage (im, target, juce::RectanglePlacement::stretchToFit, false);
    };

    // 1) Container (<view> / <subview>)
    if (el.tag == "view" || el.tag == "subview")
    {
        juce::Graphics::ScopedSaveState subviewClip (g);
        if (el.tag == "subview" && el.hasExplicitWidth && el.hasExplicitHeight && ! dst.isEmpty())
            g.reduceClipRegion (dst.toNearestInt());

        // Per Microsoft WMP SDK (AmbientAttributes.zIndex):
        //   - Controls use zIndex relative to their container (< 0 behind backgroundImage, >= 0 above).
        //   - Nested <SUBVIEW>s with an explicit zIndex compare directly against their parent <SUBVIEW>'s
        //     zIndex (e.g. Official_Xbox_XP / Official_Xbox_MP71 screenCover z=20 framing child xIntro z=19
        //     & introAnim z=18 so the glossy curved visor cleanly masks the rectangular intro GIFs!).
        auto isBehindParentBg = [&el] (const ElementInstance& ch) noexcept -> bool
        {
            if (ch.zIndex < 0)
                return true;
            if (el.tag == "subview" && ch.tag == "subview" && ch.hasExplicitZIndex && ch.zIndex < el.zIndex)
                return true;
            return false;
        };

        auto paintContainerContents = [&] (juce::Graphics& cg, float contentAlpha)
        {
            if (paintWindowedPlaylistsPass)
            {
                for (int ci : el.children)
                    if (v.elements[(size_t) ci].zIndex >= 0)
                        paintElementTree (cg, v, ci, absX, absY, contentAlpha, sc, visBars, visPeaks, true);
                return;
            }

            // Per WMP SDK: solid backgroundColor (when NOT masked by color-key/clipping backgroundImage)
            // is the bottom-most canvas fill of the container, painted BEFORE zIndex < 0 children
            // (e.g. Plus! Professional <subview backgroundColor="#b7ba8c"><playlist zIndex="-10"/></subview>).
            const bool imgHasMask = el.backgroundImage.isNotEmpty()
                                 && hasEffectiveColorKeyOrClip (el.transparencyColor, el.clippingImage, el.clippingColor);
            if (! imgHasMask)
            {
                juce::Colour bgCol;
                if (parseWmpColor (el.backgroundColor, bgCol) && ! dst.isEmpty())
                {
                    cg.setColour (bgCol.withMultipliedAlpha (contentAlpha));
                    cg.fillRect (dst);
                }
            }

            for (int ci : el.children)
                if (isBehindParentBg (v.elements[(size_t) ci]))
                    paintElementTree (cg, v, ci, absX, absY, contentAlpha, sc, visBars, visPeaks, false);

            if (el.backgroundImage.isNotEmpty())
            {
                auto im = resolveElementFrame (el, el.backgroundImage, el.transparencyColor,
                                               el.clippingImage, el.clippingColor);
                if (im.isValid())
                {
                    auto drawBgScaled = [&] (juce::Rectangle<float> target)
                    {
                        if (target.isEmpty())
                            return;
                        cg.setOpacity (contentAlpha);
                        cg.drawImage (im, target, juce::RectanglePlacement::stretchToFit, false);
                    };

                    if (el.backgroundTiled)
                    {
                        if (! dst.isEmpty())
                        {
                            juce::Graphics::ScopedSaveState ss (cg);
                            cg.reduceClipRegion (dst.toNearestInt());
                            const float tw = (float) im.getWidth() * sc;
                            const float th = (float) im.getHeight() * sc;
                            if (tw >= 1.0f && th >= 1.0f)
                            {
                                for (float ty = dst.getY(); ty < dst.getBottom(); ty += th)
                                    for (float tx = dst.getX(); tx < dst.getRight(); tx += tw)
                                        drawBgScaled ({ tx, ty, tw, th });
                            }
                        }
                    }
                    else if (el.resizeBackgroundImage && ! dst.isEmpty())
                    {
                        drawBgScaled (dst);
                    }
                    else
                    {
                        // WMP draws non-tiled, non-resized view/subview backgroundImage at native 1:1 dimensions
                        drawBgScaled ({ absX * sc, absY * sc, (float) im.getWidth() * sc, (float) im.getHeight() * sc });
                    }
                }
            }

            for (int ci : el.children)
                if (! isBehindParentBg (v.elements[(size_t) ci]))
                    paintElementTree (cg, v, ci, absX, absY, contentAlpha, sc, visBars, visPeaks, false);
        };

        // Per Microsoft WMP SDK (VIEW.clippingColor / SUBVIEW.clippingColor / clippingImage):
        // Container clipping defines the entire container region (SetWindowRgn), masking backgroundColor,
        // behind-background children, backgroundImage, AND front children (e.g. Hexagon.wmz #FFFFFF corners,
        // US Navy infomask.gif, Cerulean face.bmp #FF0000), while preserving native PNG alpha==0 glass cutouts
        // when clippingColor is applied directly to backgroundImage (e.g. Plus! Professional vis_mask_w.png).
        const bool hasContainerClip = (el.clippingImage.isNotEmpty() || el.backgroundImage.isNotEmpty())
                                   && hasExplicitClipMask (el.clippingImage, el.clippingColor)
                                   && el.width > 0.0 && el.height > 0.0;

        bool needClipPass = hasContainerClip;
        if (needClipPass && paintWindowedPlaylistsPass)
        {
            std::function<bool (int)> hasVisiblePlaylist = [&] (int idx) -> bool
            {
                const auto& n = v.elements[(size_t) idx];
                if (! n.visible || n.alphaBlend <= 2.5 || (idx != elemIdx && n.zIndex < 0))
                    return false;
                if (isPlaylistTag (n.tag) && n.tag != "listbox" && n.width > 0.0 && n.height > 0.0)
                    return true;
                for (int ci : n.children)
                    if (hasVisiblePlaylist (ci))
                        return true;
                return false;
            };
            needClipPass = hasVisiblePlaylist (elemIdx);
        }

        if (needClipPass)
        {
            const bool usesClipImg = el.clippingImage.isNotEmpty();
            auto rawMask = usesClipImg ? skin_->getRawImage (el.clippingImage)
                                       : skin_->getRawImage (el.backgroundImage);
            if (rawMask.isValid() && rawMask.getWidth() > 0 && rawMask.getHeight() > 0)
            {
                juce::Colour clipKey = juce::Colours::black;
                bool hasClipKey = parseWmpColor (el.clippingColor, clipKey);
                if (! hasClipKey && (el.clippingColor.trim().equalsIgnoreCase ("auto") || usesClipImg))
                {
                    const auto p00 = rawMask.getPixelAt (0, 0);
                    if (p00.getAlpha() > 16)
                    {
                        clipKey = p00.withAlpha ((uint8_t) 255);
                        hasClipKey = true;
                    }
                }

                const int bx0 = (int) std::floor (absX * sc);
                const int by0 = (int) std::floor (absY * sc);
                const int bx1 = (int) std::ceil  ((absX + (float) el.width) * sc);
                const int by1 = (int) std::ceil  ((absY + (float) el.height) * sc);
                const int bw  = bx1 - bx0;
                const int bh  = by1 - by0;

                if (bw > 0 && bh > 0 && bw <= 2048 && bh <= 2048)
                {
                    const juce::Rectangle<int> fullBox (bx0, by0, bw, bh);
                    const auto rawClip = g.getClipBounds();
                    if (! rawClip.intersects (fullBox))
                        return;

                    const auto expandedClip = rawClip.expanded (2).getIntersection (fullBox);
                    const juce::Rectangle<int> localVis (expandedClip.getX() - bx0,
                                                         expandedClip.getY() - by0,
                                                         expandedClip.getWidth(),
                                                         expandedClip.getHeight());
                    if (localVis.isEmpty())
                        return;

                    const int mw = rawMask.getWidth();
                    const int mh = rawMask.getHeight();
                    const bool stretchMask = usesClipImg || el.resizeBackgroundImage;
                    const bool tileMask    = ! stretchMask && el.backgroundTiled;
                    const float invScX  = stretchMask ? ((float) mw / ((float) el.width * sc)) : (1.0f / sc);
                    const float invScY  = stretchMask ? ((float) mh / ((float) el.height * sc)) : (1.0f / sc);
                    const float originX = absX * sc;
                    const float originY = absY * sc;

                    const juce::String& maskImgKey = usesClipImg ? el.clippingImage : el.backgroundImage;
                    const void* rawMaskPtr   = rawMask.getPixelData().get();
                    const uint32_t origXBits = wmpFloatBits (originX);
                    const uint32_t origYBits = wmpFloatBits (originY);
                    const uint32_t invXBits  = wmpFloatBits (invScX);
                    const uint32_t invYBits  = wmpFloatBits (invScY);
                    const uint32_t keyArgb   = hasClipKey ? clipKey.getARGB() : 0u;

                    auto& cm = el.compiledClipMask_;
                    if (cm.rawMaskPixelData != rawMaskPtr
                        || cm.mw != mw || cm.mh != mh
                        || cm.bw != bw || cm.bh != bh
                        || cm.bx0 != bx0 || cm.by0 != by0
                        || cm.originXBits != origXBits || cm.originYBits != origYBits
                        || cm.invScXBits != invXBits || cm.invScYBits != invYBits
                        || cm.clipKeyArgb != keyArgb
                        || cm.hasClipKey != hasClipKey
                        || cm.usesClipImg != usesClipImg
                        || cm.stretchMask != stretchMask
                        || cm.tileMask != tileMask
                        || cm.maskImgKey != maskImgKey
                        || cm.mask.size() != (size_t) bw * (size_t) bh)
                    {
                        cm.maskImgKey       = maskImgKey;
                        cm.rawMaskPixelData = rawMaskPtr;
                        cm.mw               = mw;
                        cm.mh               = mh;
                        cm.bw               = bw;
                        cm.bh               = bh;
                        cm.bx0              = bx0;
                        cm.by0              = by0;
                        cm.originXBits      = origXBits;
                        cm.originYBits      = origYBits;
                        cm.invScXBits       = invXBits;
                        cm.invScYBits       = invYBits;
                        cm.clipKeyArgb      = keyArgb;
                        cm.hasClipKey       = hasClipKey;
                        cm.usesClipImg      = usesClipImg;
                        cm.stretchMask      = stretchMask;
                        cm.tileMask         = tileMask;
                        cm.mask.assign ((size_t) bw * (size_t) bh, 0u);
                        cm.rowFirstX.assign ((size_t) bh, (int16_t) bw);
                        cm.rowLastX.assign  ((size_t) bh, (int16_t) -1);

                        juce::Image::BitmapData maskBd (rawMask, juce::Image::BitmapData::readOnly);
                        maskMxScratch_.resize ((size_t) bw);
                        int* mxLut = maskMxScratch_.data();
                        for (int px = 0; px < bw; ++px)
                        {
                            int mx = (int) std::floor (((float) (bx0 + px) + 0.5f - originX) * invScX);
                            if (tileMask) mx = (mx % mw + mw) % mw;
                            mxLut[px] = (mx >= 0 && mx < mw) ? mx : -1;
                        }

                        const int keyR = (int) clipKey.getRed();
                        const int keyG = (int) clipKey.getGreen();
                        const int keyB = (int) clipKey.getBlue();
                        const bool fast4ByteMask = (maskBd.pixelFormat == juce::Image::ARGB && maskBd.pixelStride == 4);

                        for (int py = 0; py < bh; ++py)
                        {
                            int my = (int) std::floor (((float) (by0 + py) + 0.5f - originY) * invScY);
                            if (tileMask) my = (my % mh + mh) % mh;
                            const bool yValid = (my >= 0 && my < mh);
                            const uint8_t* maskLine = yValid ? maskBd.getLinePointer (my) : nullptr;
                            uint8_t* outRow = cm.mask.data() + (size_t) py * (size_t) bw;
                            int firstX = bw;
                            int lastX  = -1;

                            for (int px = 0; px < bw; ++px)
                            {
                                bool maskClippedOut = true;
                                const int mx = mxLut[px];
                                if (maskLine != nullptr && mx >= 0)
                                {
                                    int mA = 0, mR = 0, mG = 0, mB = 0;
                                    if (fast4ByteMask)
                                    {
                                        const auto* mp = reinterpret_cast<const juce::PixelARGB*> (maskLine + mx * 4);
                                        mA = (int) mp->getAlpha();
                                        if (mA > 16 && hasClipKey)
                                        {
                                            if (mA == 255)
                                            {
                                                mR = (int) mp->getRed();
                                                mG = (int) mp->getGreen();
                                                mB = (int) mp->getBlue();
                                            }
                                            else
                                            {
                                                juce::PixelARGB u (*mp);
                                                u.unpremultiply();
                                                mR = (int) u.getRed();
                                                mG = (int) u.getGreen();
                                                mB = (int) u.getBlue();
                                            }
                                        }
                                    }
                                    else
                                    {
                                        const auto cp = maskBd.getPixelColour (mx, my);
                                        mA = (int) cp.getAlpha();
                                        mR = (int) cp.getRed();
                                        mG = (int) cp.getGreen();
                                        mB = (int) cp.getBlue();
                                    }
                                    const bool matchesKey = hasClipKey
                                        && std::abs (mR - keyR) <= 2
                                        && std::abs (mG - keyG) <= 2
                                        && std::abs (mB - keyB) <= 2;
                                    maskClippedOut = usesClipImg
                                        ? (mA <= 16 || matchesKey)
                                        : (mA > 16 && matchesKey);
                                }

                                if (maskClippedOut)
                                {
                                    outRow[px] = 1u;
                                    if (px < firstX) firstX = px;
                                    lastX = px;
                                }
                            }
                            cm.rowFirstX[(size_t) py] = (int16_t) firstX;
                            cm.rowLastX[(size_t) py]  = (int16_t) lastX;
                        }
                    }

                    auto applyRawMaskToBuf = [&] (juce::Image& buf, bool onlyKnockOutMatchingDstKey)
                    {
                        if (onlyKnockOutMatchingDstKey && ! hasClipKey)
                            return;

                        juce::Image::BitmapData dstBd (buf, juce::Image::BitmapData::readWrite);
                        const int keyR = (int) clipKey.getRed();
                        const int keyG = (int) clipKey.getGreen();
                        const int keyB = (int) clipKey.getBlue();
                        const bool fast4ByteDst = (dstBd.pixelFormat == juce::Image::ARGB && dstBd.pixelStride == 4);

                        const int y0 = localVis.getY();
                        const int y1 = localVis.getBottom();
                        const int x0 = localVis.getX();
                        const int x1 = localVis.getRight();

                        for (int py = y0; py < y1; ++py)
                        {
                            const int rx0 = juce::jmax (x0, (int) cm.rowFirstX[(size_t) py]);
                            const int rx1 = juce::jmin (x1 - 1, (int) cm.rowLastX[(size_t) py]);
                            if (rx0 > rx1)
                                continue;

                            uint8_t* dstLine = dstBd.getLinePointer (py);
                            const uint8_t* maskRow = cm.mask.data() + (size_t) py * (size_t) bw;

                            if (fast4ByteDst && ! onlyKnockOutMatchingDstKey)
                            {
                                auto* dstRow32 = reinterpret_cast<uint32_t*> (dstLine);
                                for (int px = rx0; px <= rx1; ++px)
                                    if (maskRow[px] != 0u && dstRow32[px] != 0u)
                                        dstRow32[px] = 0u;
                            }
                            else if (fast4ByteDst)
                            {
                                for (int px = rx0; px <= rx1; ++px)
                                {
                                    if (maskRow[px] == 0u)
                                        continue;
                                    auto* p = reinterpret_cast<juce::PixelARGB*> (dstLine + px * 4);
                                    const uint8_t dA = p->getAlpha();
                                    if (dA == 0)
                                        continue;
                                    int dR = 0, dG = 0, dB = 0;
                                    if (dA == 255)
                                    {
                                        dR = (int) p->getRed();
                                        dG = (int) p->getGreen();
                                        dB = (int) p->getBlue();
                                    }
                                    else
                                    {
                                        juce::PixelARGB u (*p);
                                        u.unpremultiply();
                                        dR = (int) u.getRed();
                                        dG = (int) u.getGreen();
                                        dB = (int) u.getBlue();
                                    }
                                    if (std::abs (dR - keyR) <= 2
                                        && std::abs (dG - keyG) <= 2
                                        && std::abs (dB - keyB) <= 2)
                                    {
                                        *reinterpret_cast<uint32_t*> (p) = 0u;
                                    }
                                }
                            }
                            else
                            {
                                for (int px = rx0; px <= rx1; ++px)
                                {
                                    if (maskRow[px] == 0u)
                                        continue;
                                    const auto dp = dstBd.getPixelColour (px, py);
                                    if (dp.getAlpha() == 0)
                                        continue;
                                    if (! onlyKnockOutMatchingDstKey
                                        || (std::abs ((int) dp.getRed()   - keyR) <= 2
                                            && std::abs ((int) dp.getGreen() - keyG) <= 2
                                            && std::abs ((int) dp.getBlue()  - keyB) <= 2))
                                    {
                                        dstBd.setPixelColour (px, py, juce::Colours::transparentBlack);
                                    }
                                }
                            }
                        }
                    };

                    // Borrow a persistent SoftwareImageType scratch buffer from the 8-slot pool
                    // (eliminates multi-MB Image allocations even for nested/multi-size clipped <view>/<subview> trees!)
                    int borrowedSlotIdx = -1;
                    for (int si = 0; si < (int) clipBufPool_.size(); ++si)
                    {
                        auto& sl = clipBufPool_[(size_t) si];
                        if (! sl.inUse && sl.img.isValid() && sl.img.getWidth() == bw && sl.img.getHeight() == bh)
                        {
                            borrowedSlotIdx = si;
                            break;
                        }
                    }
                    if (borrowedSlotIdx < 0)
                    {
                        uint32_t oldestSeq = UINT32_MAX;
                        for (int si = 0; si < (int) clipBufPool_.size(); ++si)
                        {
                            auto& sl = clipBufPool_[(size_t) si];
                            if (! sl.inUse && sl.lastUseSeq < oldestSeq)
                            {
                                oldestSeq       = sl.lastUseSeq;
                                borrowedSlotIdx = si;
                                if (! sl.img.isValid())
                                    break;
                            }
                        }
                    }

                    juce::Image localClipBuf;
                    juce::Image* clipBufPtr = nullptr;
                    if (borrowedSlotIdx >= 0)
                    {
                        auto& sl = clipBufPool_[(size_t) borrowedSlotIdx];
                        sl.inUse      = true;
                        sl.lastUseSeq = ++clipBufUseSeq_;
                        if (! sl.img.isValid() || sl.img.getWidth() != bw || sl.img.getHeight() != bh)
                            sl.img = juce::Image (juce::Image::ARGB, bw, bh, true, juce::SoftwareImageType());
                        else
                            sl.img.clear (localVis);
                        clipBufPtr = &sl.img;
                    }
                    else
                    {
                        localClipBuf = juce::Image (juce::Image::ARGB, bw, bh, true, juce::SoftwareImageType());
                        clipBufPtr   = &localClipBuf;
                    }

                    struct ClipPoolGuard
                    {
                        ClipBufScratchSlot* slot = nullptr;
                        ~ClipPoolGuard() { if (slot != nullptr) slot->inUse = false; }
                    } poolGuard { borrowedSlotIdx >= 0 ? &clipBufPool_[(size_t) borrowedSlotIdx] : nullptr };

                    juce::Image& clipBuf = *clipBufPtr;
                    const bool fullLocalVis = (localVis.getX() == 0 && localVis.getY() == 0
                                               && localVis.getWidth() == bw && localVis.getHeight() == bh);

                    if (usesClipImg || paintWindowedPlaylistsPass)
                    {
                        {
                            juce::Graphics cg (clipBuf);
                            cg.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                            if (! fullLocalVis)
                                cg.reduceClipRegion (localVis);
                            cg.addTransform (juce::AffineTransform::translation ((float) -bx0, (float) -by0));
                            paintContainerContents (cg, 1.0f);
                        }
                        applyRawMaskToBuf (clipBuf, ! usesClipImg);
                    }
                    else
                    {
                        // Stage 1: Paint behind-background children (e.g. Cerulean / Plus! Professional <effects zIndex="-1">)
                        // and clip them against rawMask (preserving native PNG alpha==0 holes!).
                        bool hasNegVisible = false;
                        for (int ci : el.children)
                        {
                            const auto& ch = v.elements[(size_t) ci];
                            if (isBehindParentBg (ch) && ch.visible && ch.alphaBlend > 2.5 && ! isNonVisualTag (ch.tag))
                            {
                                hasNegVisible = true;
                                break;
                            }
                        }
                        if (hasNegVisible)
                        {
                            {
                                juce::Graphics cg (clipBuf);
                                cg.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                                if (! fullLocalVis)
                                    cg.reduceClipRegion (localVis);
                                cg.addTransform (juce::AffineTransform::translation ((float) -bx0, (float) -by0));
                                for (int ci : el.children)
                                    if (isBehindParentBg (v.elements[(size_t) ci]))
                                        paintElementTree (cg, v, ci, absX, absY, 1.0f, sc, visBars, visPeaks, false);
                            }
                            applyRawMaskToBuf (clipBuf, false);
                        }

                        // Stage 2: Paint container backgroundImage + front children onto clipBuf
                        {
                            juce::Graphics cg (clipBuf);
                            cg.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                            if (! fullLocalVis)
                                cg.reduceClipRegion (localVis);
                            cg.addTransform (juce::AffineTransform::translation ((float) -bx0, (float) -by0));

                            if (el.backgroundImage.isNotEmpty())
                            {
                                auto im = resolveElementFrame (el, el.backgroundImage, el.transparencyColor,
                                                               el.clippingImage, el.clippingColor);
                                if (im.isValid())
                                {
                                    auto drawBgScaled = [&] (juce::Rectangle<float> target)
                                    {
                                        if (target.isEmpty()) return;
                                        cg.setOpacity (1.0f);
                                        cg.drawImage (im, target, juce::RectanglePlacement::stretchToFit, false);
                                    };
                                    if (el.backgroundTiled)
                                    {
                                        if (! dst.isEmpty())
                                        {
                                            juce::Graphics::ScopedSaveState ss (cg);
                                            cg.reduceClipRegion (dst.toNearestInt());
                                            const float tw = (float) im.getWidth() * sc;
                                            const float th = (float) im.getHeight() * sc;
                                            if (tw >= 1.0f && th >= 1.0f)
                                                for (float ty = dst.getY(); ty < dst.getBottom(); ty += th)
                                                    for (float tx = dst.getX(); tx < dst.getRight(); tx += tw)
                                                        drawBgScaled ({ tx, ty, tw, th });
                                        }
                                    }
                                    else if (el.resizeBackgroundImage && ! dst.isEmpty())
                                        drawBgScaled (dst);
                                    else
                                        drawBgScaled ({ absX * sc, absY * sc, (float) im.getWidth() * sc, (float) im.getHeight() * sc });
                                }
                            }

                            for (int ci : el.children)
                                if (! isBehindParentBg (v.elements[(size_t) ci]))
                                    paintElementTree (cg, v, ci, absX, absY, 1.0f, sc, visBars, visPeaks, false);
                        }

                        // Stage 3: Final Win32 VIEW/SUBVIEW.clippingColor pass — knock out pixels that match
                        // BOTH clipKey in the composited output AND clipKey in rawMask (fixes Hexagon #FFFFFF
                        // outer corners while preserving Gorillaz / Nexus3 / Radio front subviews 100%!).
                        if (hasClipKey)
                            applyRawMaskToBuf (clipBuf, true);
                    }

                    g.setOpacity (alpha);
                    if (fullLocalVis)
                    {
                        g.drawImageAt (clipBuf, bx0, by0);
                    }
                    else
                    {
                        g.drawImage (clipBuf,
                                     expandedClip.getX(), expandedClip.getY(),
                                     expandedClip.getWidth(), expandedClip.getHeight(),
                                     localVis.getX(), localVis.getY(),
                                     localVis.getWidth(), localVis.getHeight());
                    }
                    return;
                }
            }
        }

        paintContainerContents (g, alpha);
        return;
    }

    if (paintWindowedPlaylistsPass)
    {
        if (isPlaylistTag (el.tag) && el.tag != "listbox" && ! dst.isEmpty())
            paintEmbeddedPlaylist (g, el, dst, sc);
        return;
    }
    // 2) <buttongroup> masked per-element normal/hover/down/disabled overlays (clips out unmapped #FF00FF backgrounds!)
    else if (el.tag == "buttongroup")
    {
        // Per WMP SDK (BUTTONGROUP.showBackground): draw clipped base `image` when mappingImage is absent
        // OR showBackground="true" (e.g. Plus! Plasma Ball screen_normal.jpg + screen_MASK.gif!).
        if ((el.mappingImage.isEmpty() || el.showBackground) && el.image.isNotEmpty())
        {
            auto baseIm = skin_->getProcessedImage (el.image, el.transparencyColor,
                                                    el.clippingImage, el.clippingColor);
            if (baseIm.isValid())
                drawImgScaled (baseIm, { absX * sc, absY * sc, (float) baseIm.getWidth() * sc, (float) baseIm.getHeight() * sc });
        }
        if (el.mappingImage.isEmpty())
            return;

        for (int ci : el.children)
        {
            const auto& child = v.elements[(size_t) ci];
            if (! child.visible || ! isButtonElementTag (child.tag) || ! child.hasMappingColour)
                continue;

            const bool cHover = (hoverViewIdx_ >= 0 && hoverViewIdx_ < (int) openViews_.size()
                                 && &v == openViews_[(size_t) hoverViewIdx_].get() && hoverElemIdx_ == ci);
            const bool cPress = (pressedViewIdx_ >= 0 && pressedViewIdx_ < (int) openViews_.size()
                                 && &v == openViews_[(size_t) pressedViewIdx_].get() && pressedElemIdx_ == ci);

            juce::String sheet = el.image;
            if (! child.enabled && el.disabledImage.isNotEmpty())
                sheet = el.disabledImage;
            else if ((cPress || child.down) && el.downImage.isNotEmpty())
                sheet = el.downImage;
            else if (cHover && el.hoverImage.isNotEmpty())
                sheet = el.hoverImage;

            if (sheet.isNotEmpty())
            {
                auto ov = skin_->getMappedButtonOverlay (sheet, el.mappingImage, child.mappingColour, el.transparencyColor);
                if (ov.isValid())
                    drawImgScaled (ov, { absX * sc, absY * sc, (float) ov.getWidth() * sc, (float) ov.getHeight() * sc });
            }
        }
        return; // children already rendered via mapping overlays
    }
    // 3) Standalone <button> & shorthand transport buttons
    else if (isButtonTag (el.tag))
    {
        juce::String imgName = el.image;
        if (! el.enabled && el.disabledImage.isNotEmpty())
            imgName = el.disabledImage;
        else if (isPressed && el.downImage.isNotEmpty())
            imgName = el.downImage;
        else if (el.down && isHovered && el.hoverDownImage.isNotEmpty())
            imgName = el.hoverDownImage;
        else if (el.down && el.downImage.isNotEmpty())
            imgName = el.downImage;
        else if (isHovered && el.hoverImage.isNotEmpty())
            imgName = el.hoverImage;

        if (imgName.isNotEmpty())
        {
            auto im = resolveElementFrame (el, imgName, el.transparencyColor,
                                           el.clippingImage, el.clippingColor);
            drawImgScaled (im, dst);
        }
    }
    // 4) <slider> / <customslider>
    else if (isSliderTag (el.tag))
    {
        const double span = el.maxVal - el.minVal;
        const double t = (std::abs (span) > 1e-6)
                             ? juce::jlimit (0.0, 1.0, (el.valueNum - el.minVal) / span)
                             : 0.0;

        if (el.backgroundImage.isNotEmpty())
        {
            auto bgIm = skin_->getProcessedImage (el.backgroundImage, el.transparencyColor,
                                                  el.clippingImage, el.clippingColor);
            drawImgScaled (bgIm, dst);
        }

        // Foreground progress fill
        if (el.foregroundImage.isNotEmpty())
        {
            auto fgIm = skin_->getProcessedImage (el.foregroundImage, el.transparencyColor,
                                                  el.clippingImage, el.clippingColor);
            if (fgIm.isValid() && ! dst.isEmpty())
            {
                const double fillT = el.useForegroundProgress
                                         ? juce::jlimit (0.0, 1.0, el.foregroundProgress / 100.0)
                                         : t;
                const bool vertical = (el.direction == "up" || el.direction == "down" || el.direction == "vertical")
                                   || (el.direction.isEmpty() && el.height > el.width * 1.25);
                juce::Graphics::ScopedSaveState ss (g);
                if (vertical)
                {
                    const float fh = dst.getHeight() * (float) fillT;
                    const float fy = (el.direction == "down") ? dst.getY() : (dst.getBottom() - fh);
                    g.reduceClipRegion (juce::Rectangle<float> (dst.getX(), fy, dst.getWidth(), fh).toNearestInt());
                }
                else
                {
                    const float fw = dst.getWidth() * (float) fillT;
                    g.reduceClipRegion (juce::Rectangle<float> (dst.getX(), dst.getY(), fw, dst.getHeight()).toNearestInt());
                }
                drawImgScaled (fgIm, dst);
            }
        }

        // CustomSlider image:
        //   Mode A (Sprite-strip, e.g. Disney Mix Central volume.png 110x300 vs volume_map.png 110x15):
        //     `image` stacks N discrete frames vertically or horizontally; draw the single frame for `t`.
        //   Mode B (Single-frame gauge):
        //     mask `image` pixels where `positionImage` grayscale <= t * 255.
        if (el.tag == "customslider" && el.image.isNotEmpty() && el.positionImage.isNotEmpty())
        {
            auto fgIm  = skin_->getProcessedImage (el.image, el.transparencyColor);
            auto posIm = skin_->getRawImage (el.positionImage);
            if (fgIm.isValid() && posIm.isValid() && posIm.getWidth() > 0 && posIm.getHeight() > 0)
            {
                const int pw = posIm.getWidth();
                const int ph = posIm.getHeight();
                const int fw = fgIm.getWidth();
                const int fh = fgIm.getHeight();
                const bool isVertStrip  = (fh >= ph * 2 && fw <= pw + 4);
                const bool isHorizStrip = (! isVertStrip && fw >= pw * 2 && fh <= ph + 4);

                if (isVertStrip)
                {
                    const int numFrames = juce::jmax (1, fh / ph);
                    const int frameIdx  = juce::jlimit (0, numFrames - 1, (int) std::lround (t * (double) (numFrames - 1)));
                    // Direct sub-rect draw avoids fgIm.getClippedImage() GL texture cache thrashing!
                    if (! dst.isEmpty())
                    {
                        g.setOpacity (alpha);
                        g.drawImage (fgIm,
                                     (int) std::lround (dst.getX()), (int) std::lround (dst.getY()),
                                     juce::jmax (1, (int) std::lround (dst.getWidth())),
                                     juce::jmax (1, (int) std::lround (dst.getHeight())),
                                     0, frameIdx * ph, juce::jmin (fw, pw), ph);
                    }
                }
                else if (isHorizStrip)
                {
                    const int numFrames = juce::jmax (1, fw / pw);
                    const int frameIdx  = juce::jlimit (0, numFrames - 1, (int) std::lround (t * (double) (numFrames - 1)));
                    if (! dst.isEmpty())
                    {
                        g.setOpacity (alpha);
                        g.drawImage (fgIm,
                                     (int) std::lround (dst.getX()), (int) std::lround (dst.getY()),
                                     juce::jmax (1, (int) std::lround (dst.getWidth())),
                                     juce::jmax (1, (int) std::lround (dst.getHeight())),
                                     frameIdx * pw, 0, pw, juce::jmin (fh, ph));
                    }
                }
                else
                {
                    const int w = juce::jmin (fw, pw);
                    const int h = juce::jmin (fh, ph);
                    const int thresh = juce::jlimit (0, 255, (int) std::lround (t * 255.0));
                    if (! el.cachedCustomSliderMaskImg.isValid()
                        || el.cachedCustomSliderMaskImg.getWidth() != w
                        || el.cachedCustomSliderMaskImg.getHeight() != h
                        || el.cachedCustomSliderThresh != thresh
                        || el.cachedCustomSliderImgKey != el.image
                        || el.cachedCustomSliderPosKey != el.positionImage)
                    {
                        if (! el.cachedCustomSliderMaskImg.isValid()
                            || el.cachedCustomSliderMaskImg.getWidth() != w
                            || el.cachedCustomSliderMaskImg.getHeight() != h)
                        {
                            el.cachedCustomSliderMaskImg = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
                        }
                        else
                        {
                            el.cachedCustomSliderMaskImg.clear ({ 0, 0, w, h });
                        }
                        if (thresh > 0)
                        {
                            juce::Image::BitmapData sD (fgIm,  juce::Image::BitmapData::readOnly);
                            juce::Image::BitmapData pD (posIm, juce::Image::BitmapData::readOnly);
                            juce::Image::BitmapData dD (el.cachedCustomSliderMaskImg, juce::Image::BitmapData::readWrite);
                            for (int y = 0; y < h; ++y)
                                for (int x = 0; x < w; ++x)
                                {
                                    const auto pc = pD.getPixelColour (x, y);
                                    const bool isGray = (pc.getAlpha() > 16
                                                         && std::abs ((int) pc.getRed() - (int) pc.getGreen()) <= 3
                                                         && std::abs ((int) pc.getGreen() - (int) pc.getBlue()) <= 3);
                                    if (isGray && pc.getRed() <= thresh)
                                        dD.setPixelColour (x, y, sD.getPixelColour (x, y));
                                }
                        }
                        el.cachedCustomSliderThresh = thresh;
                        el.cachedCustomSliderImgKey = el.image;
                        el.cachedCustomSliderPosKey = el.positionImage;
                    }
                    drawImgScaled (el.cachedCustomSliderMaskImg, dst);
                }
            }
        }

        // Thumb image
        juce::String thumbName = el.thumbImage;
        if (! el.enabled && el.thumbDisabledImage.isNotEmpty()) thumbName = el.thumbDisabledImage;
        else if (isPressed && el.thumbDownImage.isNotEmpty())   thumbName = el.thumbDownImage;
        else if (isHovered && el.thumbHoverImage.isNotEmpty())  thumbName = el.thumbHoverImage;

        if (thumbName.isNotEmpty())
        {
            auto thIm = skin_->getProcessedImage (thumbName, el.transparencyColor);
            if (thIm.isValid())
            {
                const float tw = (float) thIm.getWidth() * sc;
                const float th = (float) thIm.getHeight() * sc;
                const bool vertical = (el.direction == "up" || el.direction == "down" || el.direction == "vertical")
                                   || (el.direction.isEmpty() && el.height > el.width * 1.25);
                const float pad = (float) el.borderSize * sc;
                float tx = dst.getCentreX() - tw * 0.5f;
                float ty = dst.getCentreY() - th * 0.5f;
                if (vertical)
                {
                    const float track = juce::jmax (0.0f, dst.getHeight() - pad * 2.0f - th);
                    const float frac  = (el.direction == "down") ? (float) t : (1.0f - (float) t);
                    ty = dst.getY() + pad + frac * track;
                }
                else
                {
                    const float track = juce::jmax (0.0f, dst.getWidth() - pad * 2.0f - tw);
                    const float frac  = (el.direction == "left") ? (1.0f - (float) t) : (float) t;
                    tx = dst.getX() + pad + frac * track;
                }
                drawImgScaled (thIm, { tx, ty, tw, th });
            }
        }
    }
    // 5) <text> / <statusText> / <currentPositionText> / <durationText> / etc.
    else if (isTextTag (el.tag))
    {
        if (el.valueStr.isNotEmpty() && ! isHiddenLocText (v, el))
        {
            const auto logRect = computeEffectiveTextRect (v, el, absX, absY);
            const juce::Rectangle<float> textDst {
                logRect.getX() * sc, logRect.getY() * sc,
                logRect.getWidth() * sc, logRect.getHeight() * sc
            };
            if (! textDst.isEmpty())
            {
                juce::Colour bgCol;
                if (parseWmpColor (el.backgroundColor, bgCol))
                {
                    g.setColour (bgCol.withMultipliedAlpha (alpha));
                    g.fillRect (textDst);
                }
                // Official WMP SDK default foregroundColor for <TEXT> is black (#000000)
                juce::Colour fgCol = juce::Colours::black;
                parseWmpColor (el.foregroundColor, fgCol);
                g.setColour (fgCol.withMultipliedAlpha (alpha));
                const auto font = makeElementTextFont (el, sc);
                g.setFont (font);

                juce::Justification just = juce::Justification::centredLeft;
                if (el.justification == "center" || el.horizontalAlignment == "center")
                    just = juce::Justification::centred;
                else if (el.justification == "right")
                    just = juce::Justification::centredRight;

                juce::Graphics::ScopedSaveState ss (g);
                const auto clipI = textDst.toNearestInt();
                g.reduceClipRegion (clipI);

                const auto fontGen = PinkXP::getFontGeneration();
                const auto appGen  = PinkXP::getAppearanceGeneration();
                float strW = 0.0f;
                if (el.cachedStrWidthScaled >= 0.0f
                    && el.cachedStrWidthScale == sc
                    && el.cachedStrWidthFontGen == fontGen
                    && el.cachedStrWidthAppGen == appGen
                    && el.cachedStrWidthFontSize == el.fontSize
                    && el.cachedStrWidthFontStyle == el.fontStyle
                    && el.cachedStrWidthText == el.valueStr)
                {
                    strW = el.cachedStrWidthScaled;
                }
                else
                {
                    strW = juce::GlyphArrangement::getStringWidth (font, el.valueStr);
                    if (el.cachedStrWidthText != el.valueStr
                        || el.cachedStrWidthFontSize != el.fontSize
                        || el.cachedStrWidthFontStyle != el.fontStyle
                        || el.cachedStrWidthFontGen != fontGen
                        || el.cachedStrWidthAppGen != appGen)
                    {
                        el.cachedStrWidthText      = el.valueStr;
                        el.cachedStrWidthFontSize  = el.fontSize;
                        el.cachedStrWidthFontStyle = el.fontStyle;
                        el.cachedStrWidthFontGen   = fontGen;
                        el.cachedStrWidthAppGen    = appGen;
                        el.cachedStrWidth1x        = (sc == 1.0f) ? strW : -1.0f;
                    }
                    el.cachedStrWidthScale  = sc;
                    el.cachedStrWidthScaled = strW;
                }
                if (el.scrolling && strW > textDst.getWidth() + 2.0f)
                {
                    const float gap   = 28.0f * sc;
                    const float cycle = strW + gap;
                    const float offset = std::fmod ((float) marqueePhase_ * 26.0f * sc, cycle);
                    const int yI = clipI.getY();
                    const int hI = clipI.getHeight();
                    const int wI = (int) std::ceil (strW) + 4;
                    g.drawText (el.valueStr, (int) std::round (textDst.getX() - offset), yI, wI, hI,
                                juce::Justification::centredLeft, false);
                    g.drawText (el.valueStr, (int) std::round (textDst.getX() - offset + cycle), yI, wI, hI,
                                juce::Justification::centredLeft, false);
                }
                else
                {
                    g.drawText (el.valueStr, clipI, just, true);
                }
            }
        }
    }
    // 6) <effects> / <wmpeffects> / <video> / <wmpvideo> / <bars> -> Live spectrum & oscilloscope visualizer!
    else if (isEffectsOrVideoTag (el.tag))
    {
        if (! dst.isEmpty())
        {
            const auto r = dst.toNearestInt();
            if (shouldMaskTransparentViewEffects (v, elemIdx)
                && ! r.isEmpty() && r.getWidth() <= 2048 && r.getHeight() <= 2048)
            {
                // Per Microsoft WMP SDK (<VIEW backgroundColor="none"> SetWindowRgn semantics):
                // windowless zIndex < 0 <effects> (e.g. anemone.wmz 240x190 visEffects over blback.bmp
                // & behind background.bmp) cannot extend outside the view's graphic subview silhouette.
                const int rw = r.getWidth();
                const int rh = r.getHeight();
                const auto& root = v.elements[0];
                const juce::Rectangle<float> effLogical ((float) el.left, (float) el.top,
                                                         (float) el.width, (float) el.height);

                uint64_t layerSig = 14695981039346656037ull;
                layerSig = wmpHashMix64 (layerSig, wmpFloatBits (parentAbsX));
                layerSig = wmpHashMix64 (layerSig, wmpFloatBits (parentAbsY));

                struct SiblingLayerDesc
                {
                    juce::Image img;
                    float left = 0.0f, top = 0.0f, width = 0.0f, height = 0.0f;
                    bool  tiled = false, resized = false, solidFill = false;
                };
                std::array<SiblingLayerDesc, 16> stackLayers {};
                std::vector<SiblingLayerDesc>    heapLayers;
                int layerCount = 0;
                auto pushLayer = [&] (SiblingLayerDesc&& d)
                {
                    if (layerCount < (int) stackLayers.size())
                        stackLayers[(size_t) layerCount] = std::move (d);
                    else
                        heapLayers.push_back (std::move (d));
                    ++layerCount;
                };

                for (int ci : root.children)
                {
                    if (ci == elemIdx || ci <= 0 || ci >= (int) v.elements.size())
                        continue;
                    const auto& sib = v.elements[(size_t) ci];
                    if (sib.tag != "subview" || ! sib.visible || sib.alphaBlend <= 2.5)
                        continue;

                    SiblingLayerDesc layer;
                    layer.left    = (float) sib.left;
                    layer.top     = (float) sib.top;
                    layer.tiled   = sib.backgroundTiled;
                    layer.resized = sib.resizeBackgroundImage;

                    const bool imgHasMask = sib.backgroundImage.isNotEmpty()
                                         && hasEffectiveColorKeyOrClip (sib.transparencyColor,
                                                                        sib.clippingImage, sib.clippingColor);
                    juce::Colour sibBgCol;
                    if (! imgHasMask && parseWmpColor (sib.backgroundColor, sibBgCol))
                    {
                        layer.solidFill = true;
                        layer.width     = (float) (sib.width  > 0.0 ? sib.width  : root.width);
                        layer.height    = (float) (sib.height > 0.0 ? sib.height : root.height);
                        if (juce::Rectangle<float> (layer.left, layer.top, layer.width, layer.height).intersects (effLogical))
                        {
                            layerSig = wmpHashMix64 (layerSig, (uint64_t) (uint32_t) ci);
                            layerSig = wmpHashMix64 (layerSig, 1u);
                            layerSig = wmpHashMix64 (layerSig, wmpFloatBits (layer.left));
                            layerSig = wmpHashMix64 (layerSig, wmpFloatBits (layer.top));
                            layerSig = wmpHashMix64 (layerSig, wmpFloatBits (layer.width));
                            layerSig = wmpHashMix64 (layerSig, wmpFloatBits (layer.height));
                            pushLayer (std::move (layer));
                        }
                        continue;
                    }

                    if (sib.backgroundImage.isNotEmpty())
                    {
                        auto im = resolveElementFrame (sib, sib.backgroundImage, sib.transparencyColor,
                                                       sib.clippingImage, sib.clippingColor);
                        if (im.isValid() && im.getWidth() > 0 && im.getHeight() > 0)
                        {
                            layer.width  = (float) (sib.width  > 0.0 ? sib.width  : (double) im.getWidth());
                            layer.height = (float) (sib.height > 0.0 ? sib.height : (double) im.getHeight());
                            if (juce::Rectangle<float> (layer.left, layer.top, layer.width, layer.height).intersects (effLogical))
                            {
                                layerSig = wmpHashMix64 (layerSig, (uint64_t) (uint32_t) ci);
                                layerSig = wmpHashMix64 (layerSig, (uint64_t) (uintptr_t) im.getPixelData().get());
                                layerSig = wmpHashMix64 (layerSig, wmpFloatBits (layer.left));
                                layerSig = wmpHashMix64 (layerSig, wmpFloatBits (layer.top));
                                layerSig = wmpHashMix64 (layerSig, wmpFloatBits (layer.width));
                                layerSig = wmpHashMix64 (layerSig, wmpFloatBits (layer.height));
                                layerSig = wmpHashMix64 (layerSig, (uint64_t) ((layer.tiled ? 2u : 0u) | (layer.resized ? 4u : 0u)));
                                layer.img = std::move (im);
                                pushLayer (std::move (layer));
                            }
                        }
                    }
                }

                const uint32_t scBits = wmpFloatBits (sc);
                auto& cm = el.effectsChassisMask_;
                if (! cm.valid
                    || cm.rx != r.getX() || cm.ry != r.getY()
                    || cm.rw != rw || cm.rh != rh
                    || cm.scBits != scBits
                    || cm.layerSig != layerSig
                    || cm.mask.size() != (size_t) rw * (size_t) rh)
                {
                    cm.rx       = r.getX();
                    cm.ry       = r.getY();
                    cm.rw       = rw;
                    cm.rh       = rh;
                    cm.scBits   = scBits;
                    cm.layerSig = layerSig;
                    cm.valid    = true;
                    cm.mask.assign ((size_t) rw * (size_t) rh, 0u);
                    cm.rowFirstX.assign ((size_t) rh, (int16_t) rw);
                    cm.rowLastX.assign  ((size_t) rh, (int16_t) -1);

                    if (layerCount > 0)
                    {
                        std::vector<std::optional<juce::Image::BitmapData>> layerBds ((size_t) layerCount);
                        auto getLayer = [&] (int li) -> const SiblingLayerDesc&
                        {
                            return (li < (int) stackLayers.size()) ? stackLayers[(size_t) li]
                                                                   : heapLayers[(size_t) (li - (int) stackLayers.size())];
                        };
                        for (int li = 0; li < layerCount; ++li)
                        {
                            const auto& ml = getLayer (li);
                            if (! ml.solidFill && ml.img.isValid())
                                layerBds[(size_t) li].emplace (ml.img, juce::Image::BitmapData::readOnly);
                        }

                        const float invSc = 1.0f / juce::jmax (0.05f, sc);
                        for (int py = 0; py < rh; ++py)
                        {
                            const float viewY = ((float) (r.getY() + py) + 0.5f) * invSc - parentAbsY;
                            uint8_t* outRow = cm.mask.data() + (size_t) py * (size_t) rw;
                            int firstX = rw;
                            int lastX  = -1;

                            for (int px = 0; px < rw; ++px)
                            {
                                const float viewX = ((float) (r.getX() + px) + 0.5f) * invSc - parentAbsX;
                                bool insideChassis = false;
                                for (int li = 0; li < layerCount; ++li)
                                {
                                    const auto& ml = getLayer (li);
                                    const float sx = viewX - ml.left;
                                    const float sy = viewY - ml.top;
                                    if (sx < 0.0f || sy < 0.0f || sx >= ml.width || sy >= ml.height)
                                        continue;
                                    if (ml.solidFill)
                                    {
                                        insideChassis = true;
                                        break;
                                    }
                                    const int mw = ml.img.getWidth();
                                    const int mh = ml.img.getHeight();
                                    int mx = (int) std::floor (sx);
                                    int my = (int) std::floor (sy);
                                    if (ml.tiled)
                                    {
                                        mx = ((mx % mw) + mw) % mw;
                                        my = ((my % mh) + mh) % mh;
                                    }
                                    else if (ml.resized && ml.width > 0.0f && ml.height > 0.0f)
                                    {
                                        mx = (int) std::floor (sx * (float) mw / ml.width);
                                        my = (int) std::floor (sy * (float) mh / ml.height);
                                    }
                                    if (mx >= 0 && my >= 0 && mx < mw && my < mh && layerBds[(size_t) li].has_value())
                                    {
                                        const auto& bd = *layerBds[(size_t) li];
                                        const uint8_t mA = (bd.pixelFormat == juce::Image::ARGB && bd.pixelStride == 4)
                                            ? reinterpret_cast<const juce::PixelARGB*> (bd.getLinePointer (my) + mx * 4)->getAlpha()
                                            : bd.getPixelColour (mx, my).getAlpha();
                                        if (mA > 16)
                                        {
                                            insideChassis = true;
                                            break;
                                        }
                                    }
                                }

                                if (! insideChassis)
                                {
                                    outRow[px] = 1u;
                                    if (px < firstX) firstX = px;
                                    lastX = px;
                                }
                            }
                            cm.rowFirstX[(size_t) py] = (int16_t) firstX;
                            cm.rowLastX[(size_t) py]  = (int16_t) lastX;
                        }
                    }
                }

                if (! effectsOuterBufScratch_.isValid()
                    || effectsOuterBufScratch_.getWidth() != rw
                    || effectsOuterBufScratch_.getHeight() != rh)
                {
                    effectsOuterBufScratch_ = juce::Image (juce::Image::ARGB, rw, rh, true, juce::SoftwareImageType());
                }
                else
                {
                    effectsOuterBufScratch_.clear ({ 0, 0, rw, rh });
                }

                {
                    juce::Graphics bg (effectsOuterBufScratch_);
                    paintEffectsCanvas (bg, el, { 0.0f, 0.0f, (float) rw, (float) rh },
                                        1.0f, visBars, visPeaks);
                }

                if (layerCount > 0)
                {
                    juce::Image::BitmapData dstBd (effectsOuterBufScratch_, juce::Image::BitmapData::readWrite);
                    const bool fast4ByteDst = (dstBd.pixelFormat == juce::Image::ARGB && dstBd.pixelStride == 4);
                    for (int py = 0; py < rh; ++py)
                    {
                        const int rx0 = (int) cm.rowFirstX[(size_t) py];
                        const int rx1 = (int) cm.rowLastX[(size_t) py];
                        if (rx0 > rx1)
                            continue;
                        const uint8_t* maskRow = cm.mask.data() + (size_t) py * (size_t) rw;
                        if (fast4ByteDst)
                        {
                            auto* dstRow32 = reinterpret_cast<uint32_t*> (dstBd.getLinePointer (py));
                            for (int px = rx0; px <= rx1; ++px)
                                if (maskRow[px] != 0u && dstRow32[px] != 0u)
                                    dstRow32[px] = 0u;
                        }
                        else
                        {
                            for (int px = rx0; px <= rx1; ++px)
                                if (maskRow[px] != 0u)
                                    dstBd.setPixelColour (px, py, juce::Colours::transparentBlack);
                        }
                    }
                }

                g.setOpacity (juce::jlimit (0.0f, 1.0f, alpha));
                g.drawImageAt (effectsOuterBufScratch_, r.getX(), r.getY());
            }
            else
            {
                paintEffectsCanvas (g, el, dst, alpha, visBars, visPeaks);
            }
        }
    }
    // 7) <playlist> -> Embedded live WinampAudioEngine track list
    //    (Non-listbox playlists with all-non-negative ancestor chain paint in windowed Pass 2!)
    else if (isPlaylistTag (el.tag))
    {
        bool promotedToPass2 = (el.tag != "listbox" && el.zIndex >= 0);
        if (promotedToPass2)
        {
            int p = el.parentIdx;
            int guard = 0;
            while (p > 0 && p < (int) v.elements.size() && guard++ < 32)
            {
                if (v.elements[(size_t) p].zIndex < 0)
                {
                    promotedToPass2 = false;
                    break;
                }
                p = v.elements[(size_t) p].parentIdx;
            }
        }
        if (! promotedToPass2 && ! dst.isEmpty())
            paintEmbeddedPlaylist (g, el, dst, sc);
    }

    // Recurse into children
    if (isContainerTag (el.tag))
    {
        for (int ci : el.children)
            paintElementTree (g, v, ci, absX, absY, alpha, sc, visBars, visPeaks, paintWindowedPlaylistsPass);
    }
}

void WmpSkinRuntime::paintEffectsCanvas (juce::Graphics& g,
                                         const ElementInstance& el,
                                         juce::Rectangle<float> dst,
                                         float alpha,
                                         const std::array<float, 19>& visBars,
                                         const std::array<float, 19>& visPeaks) const
{
    auto paintUnmasked = [&] (juce::Graphics& cg, juce::Rectangle<int> r)
    {
        cg.reduceClipRegion (r);
        juce::Colour bg (0xFF080A12);
        if (! (el.tag == "bars" && el.barsTransparent))
        {
            parseWmpColor (el.backgroundColor, bg);
            cg.setColour (bg);
            cg.fillRect (r);

            cg.setColour (juce::Colours::white.withAlpha (0.04f));
            for (int y = r.getY(); y < r.getBottom(); y += 3)
                cg.fillRect (r.getX(), y, r.getWidth(), 1);
        }

        const auto inner = r.reduced (4, 4);
        if (inner.getWidth() < 16 || inner.getHeight() < 12)
            return;

        if (exclusiveEffects_)
            return y2k::exclusive::deck (cg, inner.toFloat(), visBars, visPeaks, effectsRamp_, false, deckPhase_);

        const int nBars = (int) visBars.size();
        const float slotW = (float) inner.getWidth() / (float) nBars;
        const float barW  = juce::jmax (2.0f, slotW - 2.0f);
        const int style   = (el.tag == "bars" && el.barsDisplayMode == 3) ? 1 : (effectStyleIdx_ % 4);

        juce::Colour barCol = (style == 2) ? juce::Colour (0xFFFF8800)
                            : (style == 3) ? juce::Colour (0xFF00E5FF)
                                           : PinkXP::sel;
        juce::Colour pkCol  = (style == 2) ? juce::Colour (0xFFFF2244)
                            : (style == 3) ? juce::Colour (0xFFFF44CC)
                                           : PinkXP::accent2;
        if (el.tag == "bars")
        {
            parseWmpColor (el.levelColor, barCol);
            if (! parseWmpColor (el.peakColor, pkCol))
                pkCol = barCol.brighter (0.35f);
        }

        auto ramp = effectsRamp_;
        const bool mapped = ! ramp.front().isTransparent();
        if (mapped)
        {
            for (auto& row : ramp)
                row = PinkXP::Craft::readableAccentOn (row, bg, 2.9f);
            barCol = ramp[9];
            pkCol = ramp.back();
        }
        const bool playing = (engine_.getPlayState() == PlayState::playing);

        if (style == 1) // Neon Oscilloscope Wave
        {
            juce::Path wave;
            const float midY = (float) inner.getCentreY();
            const float amp  = (float) inner.getHeight() * 0.44f;
            for (int i = 0; i < nBars; ++i)
            {
                float lvl = visBars[(size_t) i];
                if (! playing && lvl < 0.02f)
                    lvl = 0.25f + 0.20f * std::sin ((float) marqueePhase_ * 2.6f + (float) i * 0.55f);
                const float sgn = ((i & 1) == 0) ? 1.0f : -1.0f;
                const float px = (float) inner.getX() + ((float) i + 0.5f) * slotW;
                const float py = midY + sgn * lvl * amp * std::sin ((float) marqueePhase_ * 4.5f + (float) i * 0.6f);
                if (i == 0) wave.startNewSubPath (px, py);
                else        wave.lineTo (px, py);
            }
            const juce::Colour waveCol = (mapped || el.tag == "bars") ? barCol : juce::Colour (0xFF66FFE0);
            cg.setColour (waveCol.withAlpha (0.30f));
            cg.strokePath (wave, juce::PathStrokeType (4.0f));
            cg.setColour (waveCol);
            cg.strokePath (wave, juce::PathStrokeType (1.5f));
            return;
        }

        for (int i = 0; i < nBars; ++i)
        {
            float lvl = visBars[(size_t) i];
            float pk  = visPeaks[(size_t) i];
            if (! playing && lvl < 0.02f)
            {
                lvl = 0.08f + 0.06f * std::sin ((float) marqueePhase_ * 2.2f + (float) i * 0.45f);
                pk  = lvl + 0.04f;
            }
            const float bx = (float) inner.getX() + (float) i * slotW + 1.0f;
            if (style == 3 && el.tag != "bars") // Dual-Mirror Center Synth Bars
            {
                const float halfH = juce::jlimit (2.0f, (float) inner.getHeight() * 0.48f, lvl * (float) inner.getHeight() * 0.48f);
                const float midY  = (float) inner.getCentreY();
                cg.setColour (mapped ? ramp[(size_t) (i * 15 / (nBars - 1))] : barCol);
                cg.fillRect (bx, midY - halfH, barW, halfH * 2.0f);
                cg.setColour (pkCol);
                cg.fillRect (bx, midY - halfH, barW, 2.0f);
                cg.fillRect (bx, midY + halfH - 2.0f, barW, 2.0f);
                continue;
            }

            const float bh = juce::jlimit (2.0f, (float) inner.getHeight(), lvl * (float) inner.getHeight());
            const float by = (float) inner.getBottom() - bh;

            const int segH = 3;
            const int segGap = 1;
            for (float sy = (float) inner.getBottom() - segH; sy >= by; sy -= (float) (segH + segGap))
            {
                const float normY = ((float) inner.getBottom() - sy) / (float) inner.getHeight();
                cg.setColour (mapped ? ramp[(size_t) juce::roundToInt (normY * 15.f)]
                                     : (normY > 0.72f ? pkCol : barCol));
                cg.fillRect (bx, sy, barW, (float) segH);
            }

            const float py = (float) inner.getBottom() - juce::jlimit (2.0f, (float) inner.getHeight(), pk * (float) inner.getHeight());
            cg.setColour (mapped || el.tag == "bars" ? pkCol : juce::Colours::white.withAlpha (0.85f));
            cg.fillRect (bx, py, barW, 2.0f);
        }
    };

    const auto r = dst.toNearestInt();
    if (r.isEmpty())
        return;

    // Apply clippingImage mask on <effects>/<video>/<bars> (e.g. Plus! Plasma Ball vis_MASK.gif, Chameleon2 EyeMask.bmp)
    if (el.clippingImage.isNotEmpty() && r.getWidth() <= 2048 && r.getHeight() <= 2048)
    {
        auto clipIm = skin_->getRawImage (el.clippingImage);
        if (clipIm.isValid() && clipIm.getWidth() > 0 && clipIm.getHeight() > 0)
        {
            juce::Colour maskKey = juce::Colours::black;
            if (! parseWmpColor (el.clippingColor, maskKey) && el.clippingColor.trim().equalsIgnoreCase ("auto"))
            {
                const auto p00 = clipIm.getPixelAt (0, 0);
                if (p00.getAlpha() > 16)
                    maskKey = p00.withAlpha ((uint8_t) 255);
            }

            const int rw = r.getWidth();
            const int rh = r.getHeight();
            const int mw = clipIm.getWidth();
            const int mh = clipIm.getHeight();
            const void* clipPtr = clipIm.getPixelData().get();
            const uint32_t keyArgb = maskKey.getARGB();

            auto& cm = el.effectsClipMask_;
            if (cm.clipPixelData != clipPtr
                || cm.mw != mw || cm.mh != mh
                || cm.rw != rw || cm.rh != rh
                || cm.maskKeyArgb != keyArgb
                || cm.clipImgKey != el.clippingImage
                || cm.mask.size() != (size_t) rw * (size_t) rh)
            {
                cm.clipImgKey    = el.clippingImage;
                cm.clipPixelData = clipPtr;
                cm.mw            = mw;
                cm.mh            = mh;
                cm.rw            = rw;
                cm.rh            = rh;
                cm.maskKeyArgb   = keyArgb;
                cm.mask.assign ((size_t) rw * (size_t) rh, 0u);
                cm.rowFirstX.assign ((size_t) rh, (int16_t) rw);
                cm.rowLastX.assign  ((size_t) rh, (int16_t) -1);

                juce::Image::BitmapData maskBd (clipIm, juce::Image::BitmapData::readOnly);
                for (int py = 0; py < rh; ++py)
                {
                    const int my = juce::jlimit (0, mh - 1, (int) ((float) py * (float) mh / (float) rh));
                    uint8_t* outRow = cm.mask.data() + (size_t) py * (size_t) rw;
                    int firstX = rw;
                    int lastX  = -1;
                    for (int px = 0; px < rw; ++px)
                    {
                        const int mx = juce::jlimit (0, mw - 1, (int) ((float) px * (float) mw / (float) rw));
                        const auto cp = maskBd.getPixelColour (mx, my);
                        if (cp.getAlpha() <= 16 || WmpSkin::colorsMatchExactOrNear (cp, maskKey, 2))
                        {
                            outRow[px] = 1u;
                            if (px < firstX) firstX = px;
                            lastX = px;
                        }
                    }
                    cm.rowFirstX[(size_t) py] = (int16_t) firstX;
                    cm.rowLastX[(size_t) py]  = (int16_t) lastX;
                }
            }

            if (! effectsInnerBufScratch_.isValid()
                || effectsInnerBufScratch_.getWidth() != rw
                || effectsInnerBufScratch_.getHeight() != rh)
            {
                effectsInnerBufScratch_ = juce::Image (juce::Image::ARGB, rw, rh, true, juce::SoftwareImageType());
            }
            else
            {
                effectsInnerBufScratch_.clear ({ 0, 0, rw, rh });
            }

            {
                juce::Graphics bg (effectsInnerBufScratch_);
                paintUnmasked (bg, { 0, 0, rw, rh });
            }

            juce::Image::BitmapData dstBd (effectsInnerBufScratch_, juce::Image::BitmapData::readWrite);
            const bool fast4ByteDst = (dstBd.pixelFormat == juce::Image::ARGB && dstBd.pixelStride == 4);
            for (int py = 0; py < rh; ++py)
            {
                const int rx0 = (int) cm.rowFirstX[(size_t) py];
                const int rx1 = (int) cm.rowLastX[(size_t) py];
                if (rx0 > rx1)
                    continue;
                const uint8_t* maskRow = cm.mask.data() + (size_t) py * (size_t) rw;
                if (fast4ByteDst)
                {
                    auto* dstRow32 = reinterpret_cast<uint32_t*> (dstBd.getLinePointer (py));
                    for (int px = rx0; px <= rx1; ++px)
                        if (maskRow[px] != 0u && dstRow32[px] != 0u)
                            dstRow32[px] = 0u;
                }
                else
                {
                    for (int px = rx0; px <= rx1; ++px)
                        if (maskRow[px] != 0u)
                            dstBd.setPixelColour (px, py, juce::Colours::transparentBlack);
                }
            }
            g.setOpacity (juce::jlimit (0.0f, 1.0f, alpha));
            g.drawImageAt (effectsInnerBufScratch_, r.getX(), r.getY());
            return;
        }
    }

    if (alpha < 0.995f && r.getWidth() <= 2048 && r.getHeight() <= 2048)
    {
        const int rw = r.getWidth();
        const int rh = r.getHeight();
        if (! effectsInnerBufScratch_.isValid()
            || effectsInnerBufScratch_.getWidth() != rw
            || effectsInnerBufScratch_.getHeight() != rh)
        {
            effectsInnerBufScratch_ = juce::Image (juce::Image::ARGB, rw, rh, true, juce::SoftwareImageType());
        }
        else
        {
            effectsInnerBufScratch_.clear ({ 0, 0, rw, rh });
        }
        {
            juce::Graphics bg (effectsInnerBufScratch_);
            paintUnmasked (bg, { 0, 0, rw, rh });
        }
        g.setOpacity (juce::jlimit (0.0f, 1.0f, alpha));
        g.drawImageAt (effectsInnerBufScratch_, r.getX(), r.getY());
        return;
    }

    juce::Graphics::ScopedSaveState ss (g);
    paintUnmasked (g, r);
}

void WmpSkinRuntime::paintEmbeddedPlaylist (juce::Graphics& g,
                                            const ElementInstance& el,
                                            juce::Rectangle<float> dst,
                                            float sc) const
{
    juce::Graphics::ScopedSaveState ss (g);
    const auto r = dst.toNearestInt();
    g.reduceClipRegion (r);

    juce::Colour bgCol (0xFF0C0E16);
    juce::Colour fgCol (0xFF9AF7C2);
    juce::Colour playBgCol = PinkXP::sel.withAlpha (0.35f);
    juce::Colour playFgCol = juce::Colours::white;
    parseWmpColor (el.backgroundColor, bgCol);
    parseWmpColor (el.foregroundColor, fgCol);
    parseWmpColor (el.itemPlayingBackgroundColor, playBgCol);
    parseWmpColor (el.itemPlayingColor, playFgCol);

    g.setColour (bgCol);
    g.fillRect (r);

    const auto& tracks = engine_.getTracks();
    const int curIdx   = engine_.getCurrentIndex();
    const int rowH     = juce::jmax (14, (int) std::round (16.0f * sc));
    g.setFont (PinkXP::getNoteFont (juce::jmax (9.0f, 11.0f * sc)));

    int y = r.getY() + 2;
    if (el.columnsVisible && r.getHeight() >= rowH * 3)
    {
        const int hdrH = juce::jmax (13, (int) std::round (15.0f * sc));
        const juce::Rectangle<int> hdrR (r.getX(), r.getY(), r.getWidth(), hdrH);
        const bool darkBg = bgCol.getPerceivedBrightness() < 0.5f;
        g.setColour (darkBg ? bgCol.brighter (0.14f) : bgCol.darker (0.12f));
        g.fillRect (hdrR);
        g.setColour (fgCol.withAlpha (0.28f));
        g.fillRect (r.getX(), hdrR.getBottom() - 1, r.getWidth(), 1);
        g.setColour (fgCol.withAlpha (0.85f));
        g.drawText ("#",     hdrR.getX() + 4,  hdrR.getY(), 20, hdrH, juce::Justification::centredLeft, false);
        g.drawText ("Title", hdrR.getX() + 24, hdrR.getY(), juce::jmax (24, hdrR.getWidth() - 72), hdrH, juce::Justification::centredLeft, true);
        g.drawText ("Time",  hdrR.getRight() - 46, hdrR.getY(), 42, hdrH, juce::Justification::centredRight, false);
        y = hdrR.getBottom() + 2;
    }

    if (tracks.empty())
    {
        g.setColour (fgCol.withAlpha (0.65f));
        g.drawFittedText (y2k::tr ("Double-click or drop audio / .m3u / .pls"),
                          r.withTop (y).reduced (6), juce::Justification::centred, 2);
        return;
    }

    for (int i = plScrollRow_; i < (int) tracks.size() && y < r.getBottom(); ++i)
    {
        const juce::Rectangle<int> rowR (r.getX() + 2, y, r.getWidth() - 4, rowH);
        const bool isCur = (i == curIdx);
        if (isCur)
        {
            g.setColour (playBgCol);
            g.fillRect (rowR);
        }
        g.setColour (isCur ? playFgCol : fgCol);
        const auto& tr = tracks[(size_t) i];
        const juce::String line = juce::String (i + 1) + ". " + tr.displayTitle;
        if (tr.durationSec > 0.5 && rowR.getWidth() >= 110)
        {
            const juce::String durStr = formatTrackTime (tr.durationSec);
            g.drawText (line,   rowR.withTrimmedRight (42).reduced (3, 0),            juce::Justification::centredLeft, true);
            g.drawText (durStr, rowR.withLeft (rowR.getRight() - 42).reduced (2, 0),  juce::Justification::centredRight, false);
        }
        else
        {
            g.drawText (line, rowR.reduced (3, 0), juce::Justification::centredLeft, true);
        }
        y += rowH;
    }
}

// ============================================================================
// Diagnostic / Test Helpers
// ============================================================================
int WmpSkinRuntime::getVisibleViewCount() const noexcept
{
    int count = 0;
    for (const auto& v : openViews_)
        if (! v->elements.empty() && v->root().width > 4.0 && v->root().height > 4.0 && v->root().visible)
            ++count;
    return count;
}

juce::String WmpSkinRuntime::getActiveViewId() const
{
    for (const auto& v : openViews_)
        if (! v->elements.empty() && v->root().width > 4.0 && v->root().height > 4.0 && v->root().visible)
            return v->id;
    return primaryViewId_;
}

bool WmpSkinRuntime::invokeScriptForTest (const juce::String& jsCode)
{
    ViewInstance* target = nullptr;
    for (auto& v : openViews_)
    {
        if (! v->elements.empty() && v->root().width > 4.0 && v->root().height > 4.0 && v->jsEngine != nullptr)
        {
            target = v.get();
            break;
        }
    }
    if (target == nullptr)
        return false;

    {
        struct UserInteractGuard
        {
            bool& f;
            bool  prev;
            explicit UserInteractGuard (bool& b) noexcept : f (b), prev (b) { f = true; }
            ~UserInteractGuard() { f = prev; }
        } uiGuard { inUserInteraction_ };
        execElementScript (*target, 0, jsCode);
    }

    // Snapshot alive view IDs: jsCode may have opened/closed views and reallocated openViews_!
    std::vector<std::string> aliveIds;
    aliveIds.reserve (openViews_.size());
    for (const auto& ov : openViews_)
        aliveIds.push_back (ov->idLower);

    for (const auto& vid : aliveIds)
    {
        for (auto& ov : openViews_)
        {
            if (ov->idLower == vid)
            {
                evaluateBindingsForView (*ov, false);
                break;
            }
        }
    }
    layoutOpenViews();
    return true;
}

juce::var WmpSkinRuntime::evaluateScriptForTest (const juce::String& jsExpr)
{
    ViewInstance* target = nullptr;
    for (auto& v : openViews_)
    {
        if (! v->elements.empty() && v->root().width > 4.0 && v->root().height > 4.0 && v->jsEngine != nullptr)
        {
            target = v.get();
            break;
        }
    }
    if (target == nullptr)
        return {};
    return evalElementExpression (*target, 0, jsExpr);
}

juce::StringArray WmpSkinRuntime::getJsErrorsForTest() const
{
    juce::StringArray out;
    for (const auto& e : jsLoadErrors_)
        out.add (e);
    for (const auto& v : openViews_)
    {
        if (v->jsEngine == nullptr)
            continue;
        juce::Result res = juce::Result::ok();
        const auto joined = v->jsEngine->evaluate ("__wmpErrors.join('\\n')", &res);
        if (res.wasOk())
        {
            const auto s = joined.toString();
            if (s.isNotEmpty())
            {
                juce::StringArray lines;
                lines.addLines (s);
                for (const auto& ln : lines)
                    if (ln.isNotEmpty())
                        out.add (ln);
            }
        }
    }
    return out;
}

} // namespace y2k::winamp
