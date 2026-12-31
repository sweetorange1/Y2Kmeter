#include "WinStickDesktopIcons.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32) && ! defined(Y2K_STICKICONS_NO_WIN32)
 #if defined(Y2K_PETJAM_INTEGRATED)
  #include "source/PetJamProfile.h"
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX 1
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN 1
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #include <objbase.h>
 #include <oleauto.h>
 #include <shlobj.h>
 #include <exdisp.h>
 #include <wrl/client.h>
 #include <unordered_map>
#endif

namespace y2k::stickicons
{

// ==========================================================
// Minimal, dependency-free UTF-8 JSON serializer / parser
// ==========================================================
namespace
{
    void appendJsonEscaped (std::string& out, std::string_view s)
    {
        out.push_back ('"');
        for (unsigned char c : s)
        {
            switch (c)
            {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b";  break;
                case '\f': out += "\\f";  break;
                case '\n': out += "\\n";  break;
                case '\r': out += "\\r";  break;
                case '\t': out += "\\t";  break;
                default:
                    if (c < 0x20u)
                    {
                        char buf[8];
                        std::snprintf (buf, sizeof (buf), "\\u%04x", static_cast<unsigned int> (c));
                        out += buf;
                    }
                    else
                    {
                        out.push_back (static_cast<char> (c));
                    }
                    break;
            }
        }
        out.push_back ('"');
    }

    void appendRectJson (std::string& out, const char* name, const RectPx& r)
    {
        char buf[160];
        std::snprintf (buf, sizeof (buf),
                       "\"%s\":{\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d}",
                       name, r.x, r.y, r.w, r.h);
        out += buf;
    }

    struct JsonCursor
    {
        std::string_view src;
        std::size_t      pos = 0;

        void skipWs() noexcept
        {
            while (pos < src.size())
            {
                const unsigned char c = static_cast<unsigned char> (src[pos]);
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                    ++pos;
                else
                    break;
            }
        }

        bool consume (char expected) noexcept
        {
            skipWs();
            if (pos < src.size() && src[pos] == expected)
            {
                ++pos;
                return true;
            }
            return false;
        }

        bool parseString (std::string& out)
        {
            skipWs();
            if (pos >= src.size() || src[pos] != '"')
                return false;
            ++pos;
            out.clear();
            while (pos < src.size())
            {
                const char c = src[pos++];
                if (c == '"')
                    return true;
                if (c == '\\')
                {
                    if (pos >= src.size())
                        return false;
                    const char esc = src[pos++];
                    switch (esc)
                    {
                        case '"':  out.push_back ('"');  break;
                        case '\\': out.push_back ('\\'); break;
                        case '/':  out.push_back ('/');  break;
                        case 'b':  out.push_back ('\b'); break;
                        case 'f':  out.push_back ('\f'); break;
                        case 'n':  out.push_back ('\n'); break;
                        case 'r':  out.push_back ('\r'); break;
                        case 't':  out.push_back ('\t'); break;
                        case 'u':
                        {
                            if (pos + 4 > src.size())
                                return false;
                            unsigned int code = 0;
                            for (int i = 0; i < 4; ++i)
                            {
                                const char h = src[pos++];
                                code <<= 4;
                                if (h >= '0' && h <= '9')      code |= static_cast<unsigned int> (h - '0');
                                else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned int> (10 + h - 'a');
                                else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned int> (10 + h - 'A');
                                else return false;
                            }
                            if (code <= 0x7Fu)
                            {
                                out.push_back (static_cast<char> (code));
                            }
                            else if (code <= 0x7FFu)
                            {
                                out.push_back (static_cast<char> (0xC0u | (code >> 6)));
                                out.push_back (static_cast<char> (0x80u | (code & 0x3Fu)));
                            }
                            else
                            {
                                out.push_back (static_cast<char> (0xE0u | (code >> 12)));
                                out.push_back (static_cast<char> (0x80u | ((code >> 6) & 0x3Fu)));
                                out.push_back (static_cast<char> (0x80u | (code & 0x3Fu)));
                            }
                            break;
                        }
                        default:
                            return false;
                    }
                }
                else
                {
                    out.push_back (c);
                }
            }
            return false;
        }

        bool parseInt64 (std::int64_t& out) noexcept
        {
            skipWs();
            if (pos >= src.size())
                return false;
            bool neg = false;
            if (src[pos] == '-')
            {
                neg = true;
                ++pos;
            }
            if (pos >= src.size() || src[pos] < '0' || src[pos] > '9')
                return false;
            std::uint64_t acc = 0;
            while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
            {
                acc = acc * 10u + static_cast<std::uint64_t> (src[pos] - '0');
                ++pos;
            }
            out = neg ? -static_cast<std::int64_t> (acc) : static_cast<std::int64_t> (acc);
            return true;
        }

        bool parseInt (int& out) noexcept
        {
            std::int64_t v = 0;
            if (! parseInt64 (v))
                return false;
            out = static_cast<int> (v);
            return true;
        }

        bool parseBool (bool& out) noexcept
        {
            skipWs();
            if (src.substr (pos, 4) == "true")
            {
                pos += 4;
                out = true;
                return true;
            }
            if (src.substr (pos, 5) == "false")
            {
                pos += 5;
                out = false;
                return true;
            }
            return false;
        }

        bool skipValue()
        {
            skipWs();
            if (pos >= src.size())
                return false;
            const char c = src[pos];
            if (c == '"')
            {
                std::string tmp;
                return parseString (tmp);
            }
            if (c == '{')
            {
                ++pos;
                if (consume ('}'))
                    return true;
                for (;;)
                {
                    std::string k;
                    if (! parseString (k) || ! consume (':') || ! skipValue())
                        return false;
                    if (consume (','))
                        continue;
                    return consume ('}');
                }
            }
            if (c == '[')
            {
                ++pos;
                if (consume (']'))
                    return true;
                for (;;)
                {
                    if (! skipValue())
                        return false;
                    if (consume (','))
                        continue;
                    return consume (']');
                }
            }
            if (c == 't' || c == 'f')
            {
                bool b = false;
                return parseBool (b);
            }
            if (c == 'n' && src.substr (pos, 4) == "null")
            {
                pos += 4;
                return true;
            }
            std::int64_t num = 0;
            if (! parseInt64 (num))
                return false;
            if (pos < src.size() && src[pos] == '.')
            {
                ++pos;
                while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                    ++pos;
            }
            return true;
        }

        bool parseRect (RectPx& out)
        {
            if (! consume ('{'))
                return false;
            RectPx r {};
            if (consume ('}'))
            {
                out = r;
                return true;
            }
            for (;;)
            {
                std::string k;
                if (! parseString (k) || ! consume (':'))
                    return false;
                if (k == "x")      { if (! parseInt (r.x)) return false; }
                else if (k == "y") { if (! parseInt (r.y)) return false; }
                else if (k == "w") { if (! parseInt (r.w)) return false; }
                else if (k == "h") { if (! parseInt (r.h)) return false; }
                else               { if (! skipValue())    return false; }

                if (consume (','))
                    continue;
                if (! consume ('}'))
                    return false;
                out = r;
                return true;
            }
        }
    };
} // namespace

std::string serializeSnapshotToJson (const DesktopIconSnapshot& snapshot)
{
    std::string out;
    out.reserve (256 + snapshot.icons.size() * 96);

    char header[128];
    std::snprintf (header, sizeof (header),
                   "{\"version\":%d,\"capturedEpochMs\":%lld,\"autoArrange\":%s,",
                   snapshot.version,
                   static_cast<long long> (snapshot.capturedEpochMs),
                   snapshot.metrics.autoArrangeEnabled ? "true" : "false");
    out += header;

    appendRectJson (out, "virtualScreen", snapshot.metrics.virtualScreen);
    out.push_back (',');
    appendRectJson (out, "defViewRect", snapshot.metrics.defViewRect);
    out.push_back (',');
    appendRectJson (out, "monitorWork", snapshot.metrics.monitorWork);
    out += ",\"icons\":[";

    for (std::size_t i = 0; i < snapshot.icons.size(); ++i)
    {
        if (i > 0)
            out.push_back (',');
        out += "{\"key\":";
        appendJsonEscaped (out, snapshot.icons[i].key);
        char xy[64];
        std::snprintf (xy, sizeof (xy), ",\"x\":%d,\"y\":%d}",
                       snapshot.icons[i].x, snapshot.icons[i].y);
        out += xy;
    }

    out += "]}";
    return out;
}

bool deserializeSnapshotFromJson (std::string_view json, DesktopIconSnapshot& outSnapshot)
{
    // Strip optional UTF-8 BOM
    if (json.size() >= 3
        && static_cast<unsigned char> (json[0]) == 0xEFu
        && static_cast<unsigned char> (json[1]) == 0xBBu
        && static_cast<unsigned char> (json[2]) == 0xBFu)
    {
        json.remove_prefix (3);
    }

    JsonCursor cur { json, 0 };
    if (! cur.consume ('{'))
        return false;

    DesktopIconSnapshot parsed {};
    bool hasVersion = false;

    if (cur.consume ('}'))
        return false;

    for (;;)
    {
        std::string field;
        if (! cur.parseString (field) || ! cur.consume (':'))
            return false;

        if (field == "version")
        {
            if (! cur.parseInt (parsed.version))
                return false;
            hasVersion = true;
        }
        else if (field == "capturedEpochMs")
        {
            if (! cur.parseInt64 (parsed.capturedEpochMs))
                return false;
        }
        else if (field == "autoArrange")
        {
            if (! cur.parseBool (parsed.metrics.autoArrangeEnabled))
                return false;
        }
        else if (field == "virtualScreen")
        {
            if (! cur.parseRect (parsed.metrics.virtualScreen))
                return false;
        }
        else if (field == "defViewRect")
        {
            if (! cur.parseRect (parsed.metrics.defViewRect))
                return false;
        }
        else if (field == "monitorWork")
        {
            if (! cur.parseRect (parsed.metrics.monitorWork))
                return false;
        }
        else if (field == "icons")
        {
            if (! cur.consume ('['))
                return false;
            if (! cur.consume (']'))
            {
                for (;;)
                {
                    if (! cur.consume ('{'))
                        return false;
                    DesktopIconEntry entry {};
                    bool hasKey = false, hasX = false, hasY = false;
                    if (! cur.consume ('}'))
                    {
                        for (;;)
                        {
                            std::string ik;
                            if (! cur.parseString (ik) || ! cur.consume (':'))
                                return false;
                            if (ik == "key")
                            {
                                if (! cur.parseString (entry.key))
                                    return false;
                                hasKey = true;
                            }
                            else if (ik == "x")
                            {
                                if (! cur.parseInt (entry.x))
                                    return false;
                                hasX = true;
                            }
                            else if (ik == "y")
                            {
                                if (! cur.parseInt (entry.y))
                                    return false;
                                hasY = true;
                            }
                            else
                            {
                                if (! cur.skipValue())
                                    return false;
                            }
                            if (cur.consume (','))
                                continue;
                            if (! cur.consume ('}'))
                                return false;
                            break;
                        }
                    }
                    if (! hasKey || entry.key.empty() || ! hasX || ! hasY)
                        return false;
                    parsed.icons.push_back (std::move (entry));

                    if (cur.consume (','))
                        continue;
                    if (! cur.consume (']'))
                        return false;
                    break;
                }
            }
        }
        else
        {
            if (! cur.skipValue())
                return false;
        }

        if (cur.consume (','))
            continue;
        if (! cur.consume ('}'))
            return false;
        break;
    }

    if (! hasVersion || ! parsed.isValid())
        return false;

    outSnapshot = std::move (parsed);
    return true;
}

bool areMetricsRestoredAfterUndock (const DesktopMetrics& baseline,
                                    const DesktopMetrics& current,
                                    int tolerancePx) noexcept
{
    // If monitor layout / virtual desktop resolution changed while Stick was active,
    // do not wait for old monitorWork dimensions that no longer exist.
    if (! baseline.virtualScreen.isEmpty() && ! current.virtualScreen.isEmpty())
    {
        if (! rectNear (baseline.virtualScreen, current.virtualScreen, 16))
            return true;
    }

    if (! baseline.monitorWork.isEmpty() && ! current.monitorWork.isEmpty())
    {
        if (! rectNear (baseline.monitorWork, current.monitorWork, tolerancePx))
            return false;
    }

    if (! baseline.defViewRect.isEmpty() && ! current.defViewRect.isEmpty())
    {
        if (! rectNear (baseline.defViewRect, current.defViewRect, tolerancePx))
            return false;
    }

    return true;
}

std::vector<std::size_t> planRestoreOrder (const std::vector<DesktopIconEntry>& entries,
                                           bool reversePass)
{
    std::vector<std::size_t> order (entries.size());
    for (std::size_t i = 0; i < entries.size(); ++i)
        order[i] = i;

    std::stable_sort (order.begin(), order.end(),
        [&entries, reversePass] (std::size_t a, std::size_t b) noexcept
        {
            const auto& ea = entries[a];
            const auto& eb = entries[b];
            if (ea.y != eb.y)
                return reversePass ? (ea.y > eb.y) : (ea.y < eb.y);
            if (ea.x != eb.x)
                return reversePass ? (ea.x > eb.x) : (ea.x < eb.x);
            return a < b;
        });
    return order;
}

// ==========================================================
// StickDesktopIconCoordinator
// ==========================================================
StickDesktopIconCoordinator::StickDesktopIconCoordinator (IDesktopIconBackend& backend,
                                                          IDiskJournalStore& journal) noexcept
    : backend_ (backend),
      journal_ (journal)
{
}

void StickDesktopIconCoordinator::recoverPendingJournalOnStartup (void* mainWindowHwnd,
                                                                  bool willDockOnStartup)
{
    DesktopIconSnapshot loaded {};
    if (! journal_.load (loaded) || ! loaded.isValid())
        return;

    activeSnapshot_    = std::move (loaded);
    hasActiveSnapshot_ = true;
    ++generation_;

    if (willDockOnStartup)
    {
        // Previous session crashed or terminated while Stick AppBar was active, and we are
        // about to enter restoreSavedStickSession(). Lock this pre-crash clean snapshot so
        // onBeforeAppBarReserve() will NOT overwrite it with post-crash scrambled icons!
        preserveJournalOnFail_ = true;
        return;
    }

    // Starting into Normal mode or hidden in System Tray: ensure no stale AppBar remains
    // and immediately restore the user's desktop icons from the recovered journal.
    if (mainWindowHwnd != nullptr)
        backend_.removeAppBar (mainWindowHwnd);

    waitForWorkAreaExpansion (mainWindowHwnd, /*maxWaitMs=*/120, /*pollStepMs=*/10);
    const auto stats = backend_.restoreDesktopIcons (activeSnapshot_);
    if (stats.comAvailable)
    {
        hasActiveSnapshot_     = false;
        preserveJournalOnFail_ = false;
        activeSnapshot_        = {};
        journal_.clear();
    }
}

void StickDesktopIconCoordinator::onBeforeAppBarReserve (void* hwnd)
{
    // Bump generation to invalidate any pending delayed post-undock verification timers.
    ++generation_;

    // Crucial invariant: NEVER overwrite an already-active pre-Stick snapshot
    // (covers thickness resize, edge switch Top->Bottom->Left->Right, Hide/Show toggle,
    // and recovered pre-crash startup journals).
    if (hasActiveSnapshot_)
        return;

    DesktopIconSnapshot snap {};
    if (backend_.captureCurrentDesktop (hwnd, snap) && snap.isValid())
    {
        activeSnapshot_        = std::move (snap);
        hasActiveSnapshot_     = true;
        preserveJournalOnFail_ = false;
        journal_.save (activeSnapshot_);
    }
}

void StickDesktopIconCoordinator::onAppBarReserveCommitted (void* hwnd) noexcept
{
    appBarReserved_              = true;
    reservedHwnd_                = hwnd;
    preserveJournalOnFail_       = false;
    wasReservedBeforeTempUndock_ = false;
}

void StickDesktopIconCoordinator::onAppBarReserveFailed()
{
    if (appBarReserved_ || wasReservedBeforeTempUndock_)
    {
        // Previously docked AppBar failed to re-dock (and ABM_REMOVE already ran):
        // release session and restore desktop icons back to clean pre-Stick layout!
        wasReservedBeforeTempUndock_ = false;
        releaseAppBarAndRestoreIcons (reservedHwnd_, /*synchronousForExit=*/false);
        return;
    }

    if (hasActiveSnapshot_ && ! preserveJournalOnFail_)
    {
        // Initial ABM_NEW failed before ever reserving rcWork -> discard unused snapshot.
        hasActiveSnapshot_ = false;
        activeSnapshot_    = {};
        journal_.clear();
        ++generation_;
    }
}

void StickDesktopIconCoordinator::undockTemporarilyForRedock (void* explicitHwnd)
{
    const bool wasReserved = appBarReserved_;
    void* target = (explicitHwnd != nullptr) ? explicitHwnd : reservedHwnd_;
    if (target != nullptr && (appBarReserved_ || explicitHwnd != nullptr))
        backend_.removeAppBar (target);

    appBarReserved_ = false;
    reservedHwnd_   = nullptr;
    if (wasReserved)
        wasReservedBeforeTempUndock_ = true;
    // Intentionally keep hasActiveSnapshot_ & journal_ intact for the upcoming re-dock!
    // If the upcoming re-dock switches to non-AppBar overlay or fails, releaseAppBarAndRestoreIcons
    // will restore from activeSnapshot_.
    if (hasActiveSnapshot_)
        preserveJournalOnFail_ = true;
}

bool StickDesktopIconCoordinator::waitForWorkAreaExpansion (void* referenceHwnd,
                                                            int maxWaitMs,
                                                            int pollStepMs)
{
    if (! hasActiveSnapshot_)
        return true;

    const int step = (pollStepMs > 0) ? pollStepMs : 10;
    int elapsed = 0;
    for (;;)
    {
        DesktopMetrics cur {};
        if (backend_.queryCurrentMetrics (referenceHwnd, cur))
        {
            if (areMetricsRestoredAfterUndock (activeSnapshot_.metrics, cur))
                return true;
        }

        if (elapsed >= maxWaitMs)
            return false;

        backend_.sleepMilliseconds (step);
        elapsed += step;
    }
}

bool StickDesktopIconCoordinator::releaseAppBarAndRestoreIcons (void* explicitHwnd,
                                                                bool synchronousForExit,
                                                                bool isOsSessionEnding)
{
    (void) isOsSessionEnding;
    ++generation_;

    void* targetHwnd = (reservedHwnd_ != nullptr) ? reservedHwnd_ : explicitHwnd;
    if (appBarReserved_ || targetHwnd != nullptr)
    {
        if (targetHwnd != nullptr)
            backend_.removeAppBar (targetHwnd);
    }
    appBarReserved_              = false;
    reservedHwnd_                = nullptr;
    preserveJournalOnFail_       = false;
    wasReservedBeforeTempUndock_ = false;

    if (! hasActiveSnapshot_)
        return true;

    // Wait for Explorer's desktop thread (Progman/WorkerW -> SHELLDLL_DefView) to process
    // SPI_SETWORKAREA so SysListView32 expands back to full screen before placing icons.
    const int maxWaitMs  = synchronousForExit ? 260 : 80;
    const int pollStepMs = synchronousForExit ? 10  : 8;
    const bool expanded  = waitForWorkAreaExpansion (targetHwnd, maxWaitMs, pollStepMs);

    const auto stats = backend_.restoreDesktopIcons (activeSnapshot_);

    if (synchronousForExit)
    {
        // On app exit / OS shutdown, there are no future UI timers. Clear the journal if
        // Explorer COM responded and applied the restoration; if Explorer was hung/unreachable
        // (!comAvailable) or work area had not expanded yet and icons remained unresolved,
        // keep the disk journal so next launch recovers automatically.
        if (stats.comAvailable && (expanded || stats.succeededCleanly()))
        {
            hasActiveSnapshot_ = false;
            activeSnapshot_    = {};
            journal_.clear();
        }
        return stats.comAvailable;
    }

    // For live runtime transitions (exitStickMode / hide to tray / transparent switch),
    // keep activeSnapshot_ alive briefly for runDelayedRestoreVerification (+160ms / +420ms)
    // in case Explorer processes a delayed WM_SETTINGCHANGE reflow after returning.
    return stats.comAvailable;
}

void StickDesktopIconCoordinator::runDelayedRestoreVerification (void* referenceHwnd,
                                                                 bool finalPass)
{
    if (appBarReserved_ || ! hasActiveSnapshot_)
        return;

    DesktopMetrics cur {};
    const bool metricsOk = backend_.queryCurrentMetrics (referenceHwnd, cur)
                        && areMetricsRestoredAfterUndock (activeSnapshot_.metrics, cur);

    const auto stats = backend_.restoreDesktopIcons (activeSnapshot_);

    if (finalPass && stats.comAvailable && (metricsOk || stats.succeededCleanly()))
    {
        hasActiveSnapshot_     = false;
        preserveJournalOnFail_ = false;
        activeSnapshot_        = {};
        journal_.clear();
    }
}

// ==========================================================
// Win32 Production Implementation
// ==========================================================
#if defined(_WIN32) && ! defined(Y2K_STICKICONS_NO_WIN32)

namespace
{
    using Microsoft::WRL::ComPtr;

    struct CoInitScope
    {
        HRESULT hr = E_FAIL;
        CoInitScope() noexcept { hr = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED); }
        ~CoInitScope() noexcept
        {
            if (hr == S_OK || hr == S_FALSE)
                ::CoUninitialize();
        }
        bool usable() const noexcept
        {
            return hr == S_OK || hr == S_FALSE || hr == RPC_E_CHANGED_MODE;
        }
    };

    std::string wideToUtf8 (const wchar_t* wstr, int len = -1)
    {
        if (wstr == nullptr || *wstr == L'\0')
            return {};
        const int needed = ::WideCharToMultiByte (CP_UTF8, 0, wstr, len, nullptr, 0, nullptr, nullptr);
        if (needed <= 0)
            return {};
        std::string out (static_cast<std::size_t> (needed), '\0');
        ::WideCharToMultiByte (CP_UTF8, 0, wstr, len, out.data(), needed, nullptr, nullptr);
        if (! out.empty() && out.back() == '\0')
            out.pop_back();
        return out;
    }

    std::string asciiFoldLower (std::string_view s)
    {
        std::string out (s);
        for (char& c : out)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char> (c - 'A' + 'a');
        return out;
    }

    std::wstring strRetToWide (PCUITEMID_CHILD pidl, STRRET& sr)
    {
        switch (sr.uType)
        {
            case STRRET_WSTR:
            {
                std::wstring res = (sr.pOleStr != nullptr) ? std::wstring (sr.pOleStr) : std::wstring{};
                if (sr.pOleStr != nullptr)
                {
                    ::CoTaskMemFree (sr.pOleStr);
                    sr.pOleStr = nullptr;
                }
                return res;
            }
            case STRRET_OFFSET:
            {
                if (pidl == nullptr)
                    return {};
                const char* cstr = reinterpret_cast<const char*> (pidl) + sr.uOffset;
                const int wlen = ::MultiByteToWideChar (CP_ACP, 0, cstr, -1, nullptr, 0);
                if (wlen <= 1)
                    return {};
                std::wstring out (static_cast<std::size_t> (wlen - 1), L'\0');
                ::MultiByteToWideChar (CP_ACP, 0, cstr, -1, out.data(), wlen);
                return out;
            }
            case STRRET_CSTR:
            {
                const int wlen = ::MultiByteToWideChar (CP_ACP, 0, sr.cStr, -1, nullptr, 0);
                if (wlen <= 1)
                    return {};
                std::wstring out (static_cast<std::size_t> (wlen - 1), L'\0');
                ::MultiByteToWideChar (CP_ACP, 0, sr.cStr, -1, out.data(), wlen);
                return out;
            }
            default:
                return {};
        }
    }

    std::string extractDesktopItemParsingKey (IShellFolder* desktopFolder, PCUITEMID_CHILD pidl)
    {
        if (desktopFolder == nullptr || pidl == nullptr)
            return {};

        const SHGDNF flagsToTry[] = {
            SHGDN_FORPARSING,
            static_cast<SHGDNF> (SHGDN_INFOLDER | SHGDN_FORPARSING),
            SHGDN_NORMAL
        };

        for (SHGDNF flags : flagsToTry)
        {
            STRRET sr {};
            if (SUCCEEDED (desktopFolder->GetDisplayNameOf (pidl, flags, &sr)))
            {
                const std::wstring w = strRetToWide (pidl, sr);
                if (! w.empty())
                    return wideToUtf8 (w.c_str(), static_cast<int> (w.size()));
            }
        }
        return {};
    }

    std::string makeDisambiguatedKey (const std::string& rawKey,
                                      std::unordered_map<std::string, int>& counts)
    {
        const int n = ++counts[rawKey];
        if (n <= 1)
            return rawKey;
        return rawKey + "\x1F#" + std::to_string (n);
    }

    HWND findDesktopShellDefViewHwnd() noexcept
    {
        HWND progman = ::FindWindowW (L"Progman", nullptr);
        if (progman != nullptr)
        {
            if (HWND defView = ::FindWindowExW (progman, nullptr, L"SHELLDLL_DefView", nullptr))
                return defView;
        }

        HWND found = nullptr;
        ::EnumWindows ([] (HWND top, LPARAM lp) -> BOOL
        {
            wchar_t cls[64] {};
            if (::GetClassNameW (top, cls, 63) > 0 && std::wcscmp (cls, L"WorkerW") == 0)
            {
                if (HWND dv = ::FindWindowExW (top, nullptr, L"SHELLDLL_DefView", nullptr))
                {
                    *reinterpret_cast<HWND*> (lp) = dv;
                    return FALSE;
                }
            }
            return TRUE;
        }, reinterpret_cast<LPARAM> (&found));

        return found;
    }

    bool pingExplorerResponsive (HWND defViewOrProgman, DWORD timeoutMs = 100) noexcept
    {
        HWND target = defViewOrProgman;
        if (target == nullptr || ! ::IsWindow (target))
            target = ::FindWindowW (L"Progman", nullptr);
        if (target == nullptr || ! ::IsWindow (target))
            return false;

        DWORD_PTR dummy = 0;
        if (::SendMessageTimeoutW (target, WM_NULL, 0, 0,
                                   SMTO_ABORTIFHUNG | SMTO_NORMAL, timeoutMs, &dummy) == 0)
        {
            return false;
        }
        if (HWND parent = ::GetParent (target))
        {
            ::SendMessageTimeoutW (parent, WM_NULL, 0, 0,
                                   SMTO_ABORTIFHUNG | SMTO_NORMAL, timeoutMs, &dummy);
        }
        return true;
    }

    RectPx winRectToRectPx (const RECT& r) noexcept
    {
        return {
            static_cast<int> (r.left),
            static_cast<int> (r.top),
            static_cast<int> (r.right - r.left),
            static_cast<int> (r.bottom - r.top)
        };
    }

    bool queryWin32WorkAreaForHwnd (HWND hwnd, RECT& outWork) noexcept
    {
        HMONITOR mon = (hwnd != nullptr && ::IsWindow (hwnd))
                           ? ::MonitorFromWindow (hwnd, MONITOR_DEFAULTTONEAREST)
                           : ::MonitorFromPoint (POINT { 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        if (mon != nullptr)
        {
            MONITORINFO mi {};
            mi.cbSize = sizeof (mi);
            if (::GetMonitorInfoW (mon, &mi) != FALSE)
            {
                outWork = mi.rcWork;
                return true;
            }
        }
        return ::SystemParametersInfoW (SPI_GETWORKAREA, 0, &outWork, 0) != FALSE;
    }

    bool acquireDesktopFolderView (ComPtr<IFolderView2>& outFolderView2,
                                   ComPtr<IShellFolder>& outDesktopFolder,
                                   HWND& outDefViewHwnd)
    {
        outDefViewHwnd = findDesktopShellDefViewHwnd();
        if (! pingExplorerResponsive (outDefViewHwnd, 120))
            return false;

        ComPtr<IShellWindows> shellWindows;
        HRESULT hr = ::CoCreateInstance (CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
                                         IID_PPV_ARGS (&shellWindows));
        if (FAILED (hr) || shellWindows == nullptr)
            return false;

        VARIANT vtLoc {};
        vtLoc.vt   = VT_I4;
        vtLoc.lVal = CSIDL_DESKTOP;
        VARIANT vtEmpty {};
        vtEmpty.vt = VT_EMPTY;

        long lHwnd = 0;
        ComPtr<IDispatch> disp;
        hr = shellWindows->FindWindowSW (&vtLoc, &vtEmpty, SWC_DESKTOP, &lHwnd,
                                         SWFO_NEEDDISPATCH, &disp);
        if (hr != S_OK || disp == nullptr)
            return false;

        ComPtr<IServiceProvider> serviceProvider;
        if (FAILED (disp.As (&serviceProvider)) || serviceProvider == nullptr)
            return false;

        ComPtr<IShellBrowser> shellBrowser;
        if (FAILED (serviceProvider->QueryService (SID_STopLevelBrowser, IID_PPV_ARGS (&shellBrowser)))
            || shellBrowser == nullptr)
            return false;

        ComPtr<IShellView> shellView;
        if (FAILED (shellBrowser->QueryActiveShellView (&shellView)) || shellView == nullptr)
            return false;

        HWND oleDefView = nullptr;
        if (SUCCEEDED (shellView->GetWindow (&oleDefView)) && oleDefView != nullptr)
            outDefViewHwnd = oleDefView;

        if (FAILED (shellView.As (&outFolderView2)) || outFolderView2 == nullptr)
            return false;

        if (FAILED (outFolderView2->GetFolder (IID_PPV_ARGS (&outDesktopFolder)))
            || outDesktopFolder == nullptr)
            return false;

        return true;
    }

    class WinShellDesktopIconBackend final : public IDesktopIconBackend
    {
    public:
        static constexpr int   kMaxDesktopIcons      = 1024;
        static constexpr ULONGLONG kCaptureBudgetMs  = 180;
        static constexpr int   kAlreadyAlignedTolPx  = 2;
        static constexpr int   kPass2CollisionTolPx  = 4;

        bool queryCurrentMetrics (void* targetWindowHwnd, DesktopMetrics& outMetrics) override
        {
            HWND defView = findDesktopShellDefViewHwnd();
            if (! pingExplorerResponsive (defView, 60))
                return false;

            outMetrics = {};
            outMetrics.virtualScreen = {
                ::GetSystemMetrics (SM_XVIRTUALSCREEN),
                ::GetSystemMetrics (SM_YVIRTUALSCREEN),
                ::GetSystemMetrics (SM_CXVIRTUALSCREEN),
                ::GetSystemMetrics (SM_CYVIRTUALSCREEN)
            };

            if (defView != nullptr && ::IsWindow (defView))
            {
                RECT rcDv {};
                if (::GetWindowRect (defView, &rcDv) != FALSE)
                    outMetrics.defViewRect = winRectToRectPx (rcDv);
            }

            RECT rcWork {};
            HWND refHwnd = static_cast<HWND> (targetWindowHwnd);
            if (refHwnd == nullptr || ! ::IsWindow (refHwnd))
                refHwnd = defView;
            if (queryWin32WorkAreaForHwnd (refHwnd, rcWork))
                outMetrics.monitorWork = winRectToRectPx (rcWork);

            return true;
        }

        bool captureCurrentDesktop (void* targetWindowHwnd, DesktopIconSnapshot& outSnapshot) override
        {
            CoInitScope co;
            if (! co.usable())
                return false;

            ComPtr<IFolderView2> folderView2;
            ComPtr<IShellFolder> desktopFolder;
            HWND defViewHwnd = nullptr;
            if (! acquireDesktopFolderView (folderView2, desktopFolder, defViewHwnd))
                return false;

            DesktopIconSnapshot snap {};
            snap.version         = 1;
            snap.capturedEpochMs = static_cast<std::int64_t> (
                std::chrono::duration_cast<std::chrono::milliseconds> (
                    std::chrono::system_clock::now().time_since_epoch()).count());

            queryCurrentMetrics (targetWindowHwnd, snap.metrics);
            if (defViewHwnd != nullptr && ::IsWindow (defViewHwnd))
            {
                RECT rcDv {};
                if (::GetWindowRect (defViewHwnd, &rcDv) != FALSE)
                    snap.metrics.defViewRect = winRectToRectPx (rcDv);
            }

            DWORD folderFlags = 0;
            if (SUCCEEDED (folderView2->GetCurrentFolderFlags (&folderFlags)))
                snap.metrics.autoArrangeEnabled = (folderFlags & FWF_AUTOARRANGE) != 0;

            if (snap.metrics.autoArrangeEnabled)
            {
                outSnapshot = std::move (snap);
                return true;
            }

            // Respect user's "Show desktop icons" toggle: if hidden, nothing to capture.
            if (defViewHwnd != nullptr && ::IsWindowVisible (defViewHwnd) == FALSE)
                return false;

            ComPtr<IEnumIDList> enumList;
            if (FAILED (folderView2->Items (SVGIO_ALLVIEW, IID_PPV_ARGS (&enumList))) || enumList == nullptr)
                return false;

            const ULONGLONG startTick = ::GetTickCount64();
            std::unordered_map<std::string, int> keyCounts;
            snap.icons.reserve (64);

            for (int count = 0; count < kMaxDesktopIcons; ++count)
            {
                if ((count & 31) == 31 && (::GetTickCount64() - startTick) > kCaptureBudgetMs)
                    break;

                PITEMID_CHILD childPidl = nullptr;
                ULONG fetched = 0;
                const HRESULT nextHr = enumList->Next (1, &childPidl, &fetched);
                if (nextHr != S_OK || fetched == 0 || childPidl == nullptr)
                {
                    if (childPidl != nullptr)
                        ::CoTaskMemFree (childPidl);
                    break;
                }

                struct PidlGuard
                {
                    PITEMID_CHILD p;
                    ~PidlGuard() { if (p != nullptr) ::CoTaskMemFree (p); }
                } guard { childPidl };

                POINT pt {};
                if (FAILED (folderView2->GetItemPosition (childPidl, &pt)))
                    continue;

                const std::string rawKey = extractDesktopItemParsingKey (desktopFolder.Get(), childPidl);
                if (rawKey.empty())
                    continue;

                DesktopIconEntry entry {};
                entry.key = makeDisambiguatedKey (rawKey, keyCounts);
                entry.x   = static_cast<int> (pt.x);
                entry.y   = static_cast<int> (pt.y);
                snap.icons.push_back (std::move (entry));
            }

            if (snap.icons.empty())
                return false;

            outSnapshot = std::move (snap);
            return true;
        }

        RestoreStats restoreDesktopIcons (const DesktopIconSnapshot& snapshot) override
        {
            RestoreStats stats {};
            if (! snapshot.isValid())
                return stats;

            CoInitScope co;
            if (! co.usable())
                return stats;

            ComPtr<IFolderView2> folderView2;
            ComPtr<IShellFolder> desktopFolder;
            HWND defViewHwnd = nullptr;
            if (! acquireDesktopFolderView (folderView2, desktopFolder, defViewHwnd))
                return stats;

            stats.comAvailable = true;

            DWORD folderFlags = 0;
            if (SUCCEEDED (folderView2->GetCurrentFolderFlags (&folderFlags))
                && (folderFlags & FWF_AUTOARRANGE) != 0)
            {
                stats.autoArrangeSkipped = true;
                return stats;
            }

            if (snapshot.metrics.autoArrangeEnabled || snapshot.icons.empty())
            {
                stats.autoArrangeSkipped = snapshot.metrics.autoArrangeEnabled;
                return stats;
            }

            if (defViewHwnd != nullptr && ::IsWindowVisible (defViewHwnd) == FALSE)
                return stats;

            ComPtr<IEnumIDList> enumList;
            if (FAILED (folderView2->Items (SVGIO_ALLVIEW, IID_PPV_ARGS (&enumList))) || enumList == nullptr)
                return stats;

            struct LiveDesktopItem
            {
                PITEMID_CHILD pidl = nullptr;
                std::string   key;
                POINT         currentPt {};
            };

            struct LiveItemListGuard
            {
                std::vector<LiveDesktopItem> items;
                ~LiveItemListGuard()
                {
                    for (auto& it : items)
                        if (it.pidl != nullptr)
                            ::CoTaskMemFree (it.pidl);
                }
            } live;
            live.items.reserve (snapshot.icons.size() + 16);

            std::unordered_map<std::string, std::size_t> exactMap;
            std::unordered_map<std::string, std::size_t> lowerMap;
            std::unordered_map<std::string, int>         keyCounts;

            for (int count = 0; count < kMaxDesktopIcons; ++count)
            {
                PITEMID_CHILD childPidl = nullptr;
                ULONG fetched = 0;
                const HRESULT nextHr = enumList->Next (1, &childPidl, &fetched);
                if (nextHr != S_OK || fetched == 0 || childPidl == nullptr)
                {
                    if (childPidl != nullptr)
                        ::CoTaskMemFree (childPidl);
                    break;
                }

                const std::string rawKey = extractDesktopItemParsingKey (desktopFolder.Get(), childPidl);
                if (rawKey.empty())
                {
                    ::CoTaskMemFree (childPidl);
                    continue;
                }

                POINT curPt {};
                if (FAILED (folderView2->GetItemPosition (childPidl, &curPt)))
                {
                    ::CoTaskMemFree (childPidl);
                    continue;
                }

                LiveDesktopItem item {};
                item.pidl      = childPidl;
                item.key       = makeDisambiguatedKey (rawKey, keyCounts);
                item.currentPt = curPt;

                const std::size_t idx = live.items.size();
                exactMap.emplace (item.key, idx);
                lowerMap.emplace (asciiFoldLower (item.key), idx);
                live.items.push_back (std::move (item));
            }

            // Detect if a secondary monitor was unplugged while Stick was active so we clamp
            // off-screen targets back onto the remaining virtual screen. When virtualScreen is
            // unchanged (99.9% of sessions), preserve exact coordinates (including negative X/Y
            // on left/top secondary monitors).
            const RectPx curVirtual {
                ::GetSystemMetrics (SM_XVIRTUALSCREEN),
                ::GetSystemMetrics (SM_YVIRTUALSCREEN),
                ::GetSystemMetrics (SM_CXVIRTUALSCREEN),
                ::GetSystemMetrics (SM_CYVIRTUALSCREEN)
            };
            const bool topologyShrunk = ! snapshot.metrics.virtualScreen.isEmpty()
                                     && (curVirtual.w < snapshot.metrics.virtualScreen.w - 16
                                         || curVirtual.h < snapshot.metrics.virtualScreen.h - 16);

            struct PendingMove
            {
                PITEMID_CHILD    pidl = nullptr;
                DesktopIconEntry target;
            };

            std::vector<PendingMove> displaced;
            std::vector<DesktopIconEntry> displacedEntries;
            displaced.reserve (snapshot.icons.size());
            displacedEntries.reserve (snapshot.icons.size());

            std::vector<bool> liveMatched (live.items.size(), false);

            for (const auto& snapIcon : snapshot.icons)
            {
                std::size_t liveIdx = static_cast<std::size_t> (-1);
                if (auto it = exactMap.find (snapIcon.key); it != exactMap.end() && ! liveMatched[it->second])
                {
                    liveIdx = it->second;
                }
                else if (auto itLow = lowerMap.find (asciiFoldLower (snapIcon.key));
                         itLow != lowerMap.end() && ! liveMatched[itLow->second])
                {
                    liveIdx = itLow->second;
                }

                if (liveIdx == static_cast<std::size_t> (-1))
                    continue;

                liveMatched[liveIdx] = true;
                ++stats.matchedCount;

                int targetX = snapIcon.x;
                int targetY = snapIcon.y;
                if (topologyShrunk && ! curVirtual.isEmpty())
                {
                    const int minX = std::min (0, curVirtual.x);
                    const int minY = std::min (0, curVirtual.y);
                    const int maxX = std::max (curVirtual.right() - 48, curVirtual.w - 48);
                    const int maxY = std::max (curVirtual.bottom() - 48, curVirtual.h - 48);
                    targetX = std::clamp (targetX, minX, std::max (minX, maxX));
                    targetY = std::clamp (targetY, minY, std::max (minY, maxY));
                }

                const auto& liveItem = live.items[liveIdx];
                if (std::abs (static_cast<int> (liveItem.currentPt.x) - targetX) <= kAlreadyAlignedTolPx
                    && std::abs (static_cast<int> (liveItem.currentPt.y) - targetY) <= kAlreadyAlignedTolPx)
                {
                    ++stats.alreadyAligned;
                    continue;
                }

                DesktopIconEntry tgt { snapIcon.key, targetX, targetY };
                displaced.push_back ({ liveItem.pidl, tgt });
                displacedEntries.push_back (std::move (tgt));
            }

            if (displaced.empty())
                return stats;

            // Pass 1: Batch reposition in top-to-bottom, left-to-right order (SVSI_POSITIONITEM
            // without SVSI_SELECT so user's desktop icon selection is never altered).
            {
                const auto order1 = planRestoreOrder (displacedEntries, /*reversePass=*/false);
                std::vector<PCUITEMID_CHILD> pidls1 (order1.size());
                std::vector<POINT>           pts1   (order1.size());
                for (std::size_t i = 0; i < order1.size(); ++i)
                {
                    const auto& m = displaced[order1[i]];
                    pidls1[i] = m.pidl;
                    pts1[i]   = POINT { static_cast<LONG> (m.target.x), static_cast<LONG> (m.target.y) };
                }

                if (SUCCEEDED (folderView2->SelectAndPositionItems (
                        static_cast<UINT> (pidls1.size()), pidls1.data(), pts1.data(), SVSI_POSITIONITEM)))
                {
                    stats.movedPass1 = static_cast<int> (pidls1.size());
                }
            }

            // Pass 2: Readback verification & reverse-order retry for any item that collided
            // with an un-vacated FWF_SNAPTOGRID cell during Pass 1.
            std::vector<PendingMove>      retryMoves;
            std::vector<DesktopIconEntry> retryEntries;
            for (const auto& m : displaced)
            {
                POINT afterPt {};
                if (SUCCEEDED (folderView2->GetItemPosition (m.pidl, &afterPt)))
                {
                    if (std::abs (static_cast<int> (afterPt.x) - m.target.x) > kPass2CollisionTolPx
                        || std::abs (static_cast<int> (afterPt.y) - m.target.y) > kPass2CollisionTolPx)
                    {
                        retryMoves.push_back (m);
                        retryEntries.push_back (m.target);
                    }
                }
            }

            if (! retryMoves.empty())
            {
                const auto order2 = planRestoreOrder (retryEntries, /*reversePass=*/true);
                std::vector<PCUITEMID_CHILD> pidls2 (order2.size());
                std::vector<POINT>           pts2   (order2.size());
                for (std::size_t i = 0; i < order2.size(); ++i)
                {
                    const auto& m = retryMoves[order2[i]];
                    pidls2[i] = m.pidl;
                    pts2[i]   = POINT { static_cast<LONG> (m.target.x), static_cast<LONG> (m.target.y) };
                }

                if (SUCCEEDED (folderView2->SelectAndPositionItems (
                        static_cast<UINT> (pidls2.size()), pidls2.data(), pts2.data(), SVSI_POSITIONITEM)))
                {
                    stats.movedPass2 = static_cast<int> (pidls2.size());
                }

                for (const auto& m : retryMoves)
                {
                    POINT finalPt {};
                    if (SUCCEEDED (folderView2->GetItemPosition (m.pidl, &finalPt)))
                    {
                        if (std::abs (static_cast<int> (finalPt.x) - m.target.x) > kPass2CollisionTolPx
                            || std::abs (static_cast<int> (finalPt.y) - m.target.y) > kPass2CollisionTolPx)
                        {
                            ++stats.unresolvedCount;
                        }
                    }
                }
            }

            return stats;
        }

        bool removeAppBar (void* rawHwnd) override
        {
            HWND hwnd = static_cast<HWND> (rawHwnd);
            if (hwnd == nullptr)
                return false;

            APPBARDATA abd {};
            abd.cbSize = sizeof (abd);
            abd.hWnd   = hwnd;
            ::SHAppBarMessage (ABM_REMOVE, &abd);
            return true;
        }

        void sleepMilliseconds (int ms) override
        {
            if (ms > 0)
                ::Sleep (static_cast<DWORD> (ms));
        }
    };

    class WinFileJournalStore final : public IDiskJournalStore
    {
    public:
        explicit WinFileJournalStore (std::wstring path)
            : path_ (std::move (path))
        {
        }

        bool load (DesktopIconSnapshot& outSnapshot) override
        {
            if (path_.empty())
                return false;

            HANDLE h = ::CreateFileW (path_.c_str(), GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return false;

            LARGE_INTEGER sz {};
            if (::GetFileSizeEx (h, &sz) == FALSE || sz.QuadPart <= 0 || sz.QuadPart > (4LL * 1024LL * 1024LL))
            {
                ::CloseHandle (h);
                return false;
            }

            std::string buf (static_cast<std::size_t> (sz.QuadPart), '\0');
            DWORD readBytes = 0;
            const BOOL ok = ::ReadFile (h, buf.data(), static_cast<DWORD> (buf.size()), &readBytes, nullptr);
            ::CloseHandle (h);
            if (ok == FALSE || readBytes != buf.size())
                return false;

            return deserializeSnapshotFromJson (buf, outSnapshot);
        }

        bool save (const DesktopIconSnapshot& snapshot) override
        {
            if (path_.empty() || ! snapshot.isValid())
                return false;

            // Ensure parent directory exists
            if (const auto slash = path_.find_last_of (L"\\/"); slash != std::wstring::npos)
            {
                const std::wstring dir = path_.substr (0, slash);
                if (! dir.empty())
                    ::CreateDirectoryW (dir.c_str(), nullptr);
            }

            const std::string payload = serializeSnapshotToJson (snapshot);
            const std::wstring tmpPath = path_ + L".tmp";

            HANDLE h = ::CreateFileW (tmpPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                      CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
                return false;

            DWORD written = 0;
            const BOOL writeOk = ::WriteFile (h, payload.data(), static_cast<DWORD> (payload.size()),
                                              &written, nullptr);
            ::FlushFileBuffers (h);
            ::CloseHandle (h);

            if (writeOk == FALSE || written != payload.size())
            {
                ::DeleteFileW (tmpPath.c_str());
                return false;
            }

            if (::MoveFileExW (tmpPath.c_str(), path_.c_str(),
                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE)
            {
                ::DeleteFileW (tmpPath.c_str());
                return false;
            }
            return true;
        }

        void clear() override
        {
            if (path_.empty())
                return;
            ::DeleteFileW (path_.c_str());
            const std::wstring tmpPath = path_ + L".tmp";
            ::DeleteFileW (tmpPath.c_str());
        }

    private:
        std::wstring path_;
    };

    struct ComctlSubclassApi
    {
        using SubclassProcFn   = LRESULT (CALLBACK*) (HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
        using SetSubclassFn    = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR, DWORD_PTR);
        using RemoveSubclassFn = BOOL    (WINAPI*)   (HWND, SubclassProcFn, UINT_PTR);
        using DefSubclassFn    = LRESULT (WINAPI*)   (HWND, UINT, WPARAM, LPARAM);

        SetSubclassFn    setSubclass    = nullptr;
        RemoveSubclassFn removeSubclass = nullptr;
        DefSubclassFn    defSubclass    = nullptr;

        bool valid() const noexcept
        {
            return setSubclass != nullptr && removeSubclass != nullptr && defSubclass != nullptr;
        }

        static const ComctlSubclassApi& instance() noexcept
        {
            static const ComctlSubclassApi api = []()
            {
                ComctlSubclassApi out;
                HMODULE mod = ::GetModuleHandleW (L"comctl32.dll");
                if (mod == nullptr)
                    mod = ::LoadLibraryW (L"comctl32.dll");
                if (mod != nullptr)
                {
                    out.setSubclass    = reinterpret_cast<SetSubclassFn>    (::GetProcAddress (mod, "SetWindowSubclass"));
                    out.removeSubclass = reinterpret_cast<RemoveSubclassFn> (::GetProcAddress (mod, "RemoveWindowSubclass"));
                    out.defSubclass    = reinterpret_cast<DefSubclassFn>    (::GetProcAddress (mod, "DefSubclassProc"));
                }
                return out;
            }();
            return api;
        }
    };
} // namespace

struct WinStickAppBarController::Impl
{
    static constexpr UINT_PTR kSubclassId = 0x59324B53u; // "Y2KS"

    WinShellDesktopIconBackend       backend;
    WinFileJournalStore              journal;
    StickDesktopIconCoordinator      coordinator;
    DelayedTimerScheduler            timerScheduler;
    std::shared_ptr<int>             lifetimeToken = std::make_shared<int> (1);
    HWND                             subclassedHwnd = nullptr;
    bool                             inHookRelease  = false;

    Impl (std::wstring journalPath, DelayedTimerScheduler scheduler)
        : journal (std::move (journalPath)),
          coordinator (backend, journal),
          timerScheduler (std::move (scheduler))
    {
    }

    ~Impl()
    {
        detachSubclass();
    }

    void attachSubclass (HWND hwnd) noexcept
    {
        if (hwnd == nullptr || ! ::IsWindow (hwnd))
            return;
        if (subclassedHwnd == hwnd)
            return;

        detachSubclass();
        const auto& api = ComctlSubclassApi::instance();
        if (api.valid())
        {
            if (api.setSubclass (hwnd, &Impl::subclassProc, kSubclassId, reinterpret_cast<DWORD_PTR> (this)) != FALSE)
                subclassedHwnd = hwnd;
        }
    }

    void detachSubclass() noexcept
    {
        if (subclassedHwnd == nullptr)
            return;
        HWND h = subclassedHwnd;
        subclassedHwnd = nullptr;
        const auto& api = ComctlSubclassApi::instance();
        if (api.valid() && ::IsWindow (h))
            api.removeSubclass (h, &Impl::subclassProc, kSubclassId);
    }

    void scheduleLiveVerificationPasses (HWND refHwnd)
    {
        if (! timerScheduler || ! coordinator.hasActiveSnapshot())
            return;

        const std::uint64_t expectedGen = coordinator.generation();
        std::weak_ptr<int> weakAlive = lifetimeToken;

        timerScheduler (160, [this, weakAlive, expectedGen, refHwnd]()
        {
            if (weakAlive.expired() || coordinator.generation() != expectedGen)
                return;
            coordinator.runDelayedRestoreVerification (refHwnd, /*finalPass=*/false);
        });

        timerScheduler (440, [this, weakAlive, expectedGen, refHwnd]()
        {
            if (weakAlive.expired() || coordinator.generation() != expectedGen)
                return;
            coordinator.runDelayedRestoreVerification (refHwnd, /*finalPass=*/true);
        });
    }

    void releaseFromWindowHook (HWND hwnd, bool isOsSessionEnding) noexcept
    {
        if (inHookRelease)
            return;
        inHookRelease = true;
        if (coordinator.isAppBarReserved() || coordinator.hasActiveSnapshot())
            coordinator.releaseAppBarAndRestoreIcons (hwnd, /*synchronousForExit=*/true, isOsSessionEnding);
        inHookRelease = false;
    }

    static LRESULT CALLBACK subclassProc (HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                          UINT_PTR subclassId, DWORD_PTR refData)
    {
        auto* self = reinterpret_cast<Impl*> (refData);
        const auto& api = ComctlSubclassApi::instance();

        if (self != nullptr)
        {
            if (msg == WM_QUERYENDSESSION)
            {
                // Windows Logoff / Shutdown / Restart: synchronously release AppBar and restore
                // desktop icons BEFORE explorer.exe flushes Shell\Bags\1\Desktop to Registry!
                self->releaseFromWindowHook (hwnd, /*isOsSessionEnding=*/true);
            }
            else if (msg == WM_ENDSESSION && wParam != FALSE)
            {
                self->releaseFromWindowHook (hwnd, /*isOsSessionEnding=*/true);
            }
            else if (msg == WM_DESTROY)
            {
                // Last-line safety net: never allow a registered AppBar HWND to be destroyed
                // without sending ABM_REMOVE and restoring desktop icons.
                if (self->coordinator.isAppBarReserved())
                    self->releaseFromWindowHook (hwnd, /*isOsSessionEnding=*/false);
                self->detachSubclass();
            }
            else if (msg == WM_NCDESTROY)
            {
                if (api.removeSubclass != nullptr)
                    api.removeSubclass (hwnd, &Impl::subclassProc, subclassId);
                if (self->subclassedHwnd == hwnd)
                    self->subclassedHwnd = nullptr;
            }
        }

        return (api.defSubclass != nullptr)
                   ? api.defSubclass (hwnd, msg, wParam, lParam)
                   : ::DefWindowProcW (hwnd, msg, wParam, lParam);
    }
};

std::wstring WinStickAppBarController::defaultLocalJournalFilePath()
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    return y2k::profile::appDataRoot().getChildFile ("Y2Kmeter").getChildFile ("Y2Kmeter.stick_icons.json")
                                      .getFullPathName().toWideCharPointer();
   #else
    PWSTR roamingPath = nullptr;
    if (SUCCEEDED (::SHGetKnownFolderPath (FOLDERID_RoamingAppData, 0, nullptr, &roamingPath))
        && roamingPath != nullptr)
    {
        std::wstring dir (roamingPath);
        ::CoTaskMemFree (roamingPath);
        if (! dir.empty())
        {
            if (dir.back() != L'\\' && dir.back() != L'/')
                dir.push_back (L'\\');
            // Non-.settings extension stays 100% local to this PC (excluded from Steam Auto-Cloud
            // *.settings sync and exported .y2k preset archives).
            return dir + L"Y2Kmeter\\Y2Kmeter.stick_icons.json";
        }
    }
    return {};
   #endif
}

WinStickAppBarController::WinStickAppBarController (std::wstring journalFilePath,
                                                    DelayedTimerScheduler timerScheduler)
    : impl_ (std::make_unique<Impl> (
          journalFilePath.empty() ? defaultLocalJournalFilePath() : std::move (journalFilePath),
          std::move (timerScheduler)))
{
}

WinStickAppBarController::~WinStickAppBarController()
{
    if (impl_ != nullptr && impl_->coordinator.isAppBarReserved())
    {
        impl_->coordinator.releaseAppBarAndRestoreIcons (
            impl_->coordinator.getReservedHwnd(),
            /*synchronousForExit=*/true,
            /*isOsSessionEnding=*/false);
    }
}

void WinStickAppBarController::setDelayedTimerScheduler (DelayedTimerScheduler scheduler)
{
    if (impl_ != nullptr)
        impl_->timerScheduler = std::move (scheduler);
}

void WinStickAppBarController::recoverPendingJournalOnStartup (void* mainWindowHwnd,
                                                               bool willDockOnStartup)
{
    if (impl_ == nullptr)
        return;

    impl_->coordinator.recoverPendingJournalOnStartup (mainWindowHwnd, willDockOnStartup);
    if (! willDockOnStartup && impl_->coordinator.hasActiveSnapshot())
        impl_->scheduleLiveVerificationPasses (static_cast<HWND> (mainWindowHwnd));
}

bool WinStickAppBarController::dockAppBar (void* rawHwnd, int stickEdge, RectPx* outDockedRectPx)
{
    if (impl_ == nullptr || rawHwnd == nullptr)
        return false;

    HWND hwnd = static_cast<HWND> (rawHwnd);
    if (! ::IsWindow (hwnd))
        return false;

    // 1) Snapshot clean desktop icons BEFORE any ABM_NEW / ABM_SETPOS touches rcWork!
    //    (If already docked and re-docking for thickness/edge change, coordinator preserves
    //    the existing pre-Stick snapshot untouched.)
    impl_->coordinator.onBeforeAppBarReserve (hwnd);

    // 2) If already registered, remove prior AppBar slot first so queryWin32WorkAreaForHwnd
    //    reads the full monitor work area without accumulating previous reservation.
    APPBARDATA abd {};
    abd.cbSize = sizeof (abd);
    abd.hWnd   = hwnd;
    ::SHAppBarMessage (ABM_REMOVE, &abd);

    // 3) Measure physical thickness of window along target edge (0=top, 1=bottom, 2=left, 3=right)
    const bool vertical = (stickEdge == 2 || stickEdge == 3);
    RECT winRc {};
    if (::GetWindowRect (hwnd, &winRc) == FALSE)
    {
        impl_->coordinator.onAppBarReserveFailed();
        return false;
    }

    int thickness = vertical ? static_cast<int> (winRc.right - winRc.left)
                             : static_cast<int> (winRc.bottom - winRc.top);
    if (thickness <= 0)
    {
        impl_->coordinator.onAppBarReserveFailed();
        return false;
    }

    RECT work {};
    if (! queryWin32WorkAreaForHwnd (hwnd, work))
    {
        impl_->coordinator.onAppBarReserveFailed();
        return false;
    }

    const int workW = static_cast<int> (work.right - work.left);
    const int workH = static_cast<int> (work.bottom - work.top);
    if (workW <= 0 || workH <= 0)
    {
        impl_->coordinator.onAppBarReserveFailed();
        return false;
    }

    const int maxThickness = vertical ? std::max (200, workW * 2 / 3)
                                      : std::max (120, workH * 2 / 3);
    const int minThickness = vertical ? 160 : 80;
    thickness = std::clamp (thickness, minThickness, maxThickness);

    if (::SHAppBarMessage (ABM_NEW, &abd) == FALSE)
    {
        impl_->coordinator.onAppBarReserveFailed();
        return false;
    }

    switch (stickEdge)
    {
        case 1: // bottom
            abd.uEdge     = ABE_BOTTOM;
            abd.rc.left   = work.left;
            abd.rc.right  = work.right;
            abd.rc.bottom = work.bottom;
            abd.rc.top    = abd.rc.bottom - thickness;
            break;
        case 2: // left
            abd.uEdge     = ABE_LEFT;
            abd.rc.top    = work.top;
            abd.rc.bottom = work.bottom;
            abd.rc.left   = work.left;
            abd.rc.right  = abd.rc.left + thickness;
            break;
        case 3: // right
            abd.uEdge     = ABE_RIGHT;
            abd.rc.top    = work.top;
            abd.rc.bottom = work.bottom;
            abd.rc.right  = work.right;
            abd.rc.left   = abd.rc.right - thickness;
            break;
        case 0: // top
        default:
            abd.uEdge     = ABE_TOP;
            abd.rc.left   = work.left;
            abd.rc.right  = work.right;
            abd.rc.top    = work.top;
            abd.rc.bottom = abd.rc.top + thickness;
            break;
    }

    ::SHAppBarMessage (ABM_QUERYPOS, &abd);

    switch (stickEdge)
    {
        case 1: abd.rc.top    = abd.rc.bottom - thickness; break;
        case 2: abd.rc.right  = abd.rc.left + thickness;   break;
        case 3: abd.rc.left   = abd.rc.right - thickness;  break;
        case 0:
        default: abd.rc.bottom = abd.rc.top + thickness;   break;
    }

    ::SHAppBarMessage (ABM_SETPOS, &abd);

    const RectPx docked = winRectToRectPx (abd.rc);
    if (::IsZoomed (hwnd))
        ::ShowWindow (hwnd, SW_RESTORE);

    if (::MoveWindow (hwnd, docked.x, docked.y, docked.w, docked.h, TRUE) == FALSE)
    {
        ::SHAppBarMessage (ABM_REMOVE, &abd);
        impl_->coordinator.onAppBarReserveFailed();
        return false;
    }

    impl_->coordinator.onAppBarReserveCommitted (hwnd);
    impl_->attachSubclass (hwnd);

    if (outDockedRectPx != nullptr)
        *outDockedRectPx = docked;

    return true;
}

void WinStickAppBarController::undockTemporarilyForRedock (void* rawHwnd)
{
    if (impl_ == nullptr)
        return;
    impl_->detachSubclass();
    impl_->coordinator.undockTemporarilyForRedock (rawHwnd);
}

bool WinStickAppBarController::releaseAppBarAndRestoreIcons (void* rawHwnd,
                                                             bool synchronousForExit,
                                                             bool isOsSessionEnding)
{
    if (impl_ == nullptr)
        return true;

    HWND refHwnd = static_cast<HWND> (rawHwnd != nullptr ? rawHwnd : impl_->coordinator.getReservedHwnd());
    impl_->detachSubclass();

    const bool ok = impl_->coordinator.releaseAppBarAndRestoreIcons (
        refHwnd, synchronousForExit, isOsSessionEnding);

    if (! synchronousForExit && impl_->coordinator.hasActiveSnapshot())
        impl_->scheduleLiveVerificationPasses (refHwnd);

    return ok;
}

bool WinStickAppBarController::isAppBarReserved() const noexcept
{
    return impl_ != nullptr && impl_->coordinator.isAppBarReserved();
}

bool WinStickAppBarController::hasActiveSnapshot() const noexcept
{
    return impl_ != nullptr && impl_->coordinator.hasActiveSnapshot();
}

bool WinStickAppBarController::probeLiveDesktopSnapshotReadOnly (DesktopIconSnapshot& outSnapshot)
{
    WinShellDesktopIconBackend backend;
    return backend.captureCurrentDesktop (nullptr, outSnapshot);
}

#endif // _WIN32 && !Y2K_STICKICONS_NO_WIN32

} // namespace y2k::stickicons
