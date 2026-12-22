#include "source/ui/modules/winamp/WmpSkin.h"
#include "source/ui/WinWicImageLoader.h"
#include "source/ui/modules/winamp/WinampSkin.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <limits>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <objbase.h>
 #include <wincodec.h>
 #if defined (_MSC_VER)
  #pragma comment (lib, "windowscodecs.lib")
  #pragma comment (lib, "ole32.lib")
 #endif
#endif

namespace y2k::winamp
{

namespace
{
    std::string toLowerAscii (const std::string& s)
    {
        std::string out = s;
        for (char& c : out)
            if (c >= 'A' && c <= 'Z')
                c = (char) (c - 'A' + 'a');
        return out;
    }

    inline void appendUtf8 (std::string& out, uint32_t cp)
    {
        if (cp == 0 || cp > 0x10FFFFu)
            return;
        if (cp < 0x80u)
        {
            out.push_back ((char) cp);
        }
        else if (cp < 0x800u)
        {
            out.push_back ((char) (0xC0u | (cp >> 6)));
            out.push_back ((char) (0x80u | (cp & 0x3Fu)));
        }
        else if (cp < 0x10000u)
        {
            out.push_back ((char) (0xE0u | (cp >> 12)));
            out.push_back ((char) (0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back ((char) (0x80u | (cp & 0x3Fu)));
        }
        else
        {
            out.push_back ((char) (0xF0u | (cp >> 18)));
            out.push_back ((char) (0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back ((char) (0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back ((char) (0x80u | (cp & 0x3Fu)));
        }
    }

    // Strict O(N) XML entity decoder operating directly on UTF-8 std::string bytes
    juce::String decodeXmlEntitiesUtf8 (const std::string& in)
    {
        if (in.find ('&') == std::string::npos)
            return juce::String::fromUTF8 (in.data(), (int) in.size());

        std::string out;
        out.reserve (in.size() + 4);
        const size_t len = in.size();
        for (size_t i = 0; i < len; ++i)
        {
            if (in[i] == '&')
            {
                const size_t semi = in.find (';', i + 1);
                if (semi != std::string::npos && semi > i + 1 && semi - i <= 10)
                {
                    const std::string ent = in.substr (i + 1, semi - i - 1);
                    const std::string low = toLowerAscii (ent);
                    if (low == "amp")       { out.push_back ('&');  i = semi; continue; }
                    if (low == "lt")        { out.push_back ('<');  i = semi; continue; }
                    if (low == "gt")        { out.push_back ('>');  i = semi; continue; }
                    if (low == "quot")      { out.push_back ('"');  i = semi; continue; }
                    if (low == "apos")      { out.push_back ('\''); i = semi; continue; }
                    if (low == "nbsp")      { out.push_back (' ');  i = semi; continue; }
                    if (low == "copy")      { appendUtf8 (out, 0x00A9u); i = semi; continue; }
                    if (! ent.empty() && ent[0] == '#')
                    {
                        uint32_t code = 0;
                        bool valid = false;
                        if (ent.size() > 2 && (ent[1] == 'x' || ent[1] == 'X'))
                        {
                            valid = true;
                            for (size_t k = 2; k < ent.size(); ++k)
                            {
                                const char c = ent[k];
                                code <<= 4;
                                if (c >= '0' && c <= '9')      code |= (uint32_t) (c - '0');
                                else if (c >= 'a' && c <= 'f') code |= (uint32_t) (c - 'a' + 10);
                                else if (c >= 'A' && c <= 'F') code |= (uint32_t) (c - 'A' + 10);
                                else { valid = false; break; }
                            }
                        }
                        else if (ent.size() > 1)
                        {
                            valid = true;
                            for (size_t k = 1; k < ent.size(); ++k)
                            {
                                const char c = ent[k];
                                if (c >= '0' && c <= '9') code = code * 10u + (uint32_t) (c - '0');
                                else { valid = false; break; }
                            }
                        }
                        if (valid && code > 0 && code <= 0x10FFFFu)
                        {
                            appendUtf8 (out, code);
                            i = semi;
                            continue;
                        }
                    }
                }
            }
            out.push_back (in[i]);
        }
        return juce::String::fromUTF8 (out.data(), (int) out.size());
    }

    inline bool isNameCharByte (unsigned char ch) noexcept
    {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
            || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == ':' || ch == '.';
    }

    inline bool isWsByte (unsigned char ch) noexcept
    {
        return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
    }

    bool isValidUtf8 (const uint8_t* p, size_t n) noexcept
    {
        size_t i = 0;
        while (i < n)
        {
            const uint8_t c = p[i];
            if (c < 0x80) { ++i; continue; }
            int need = 0;
            if ((c & 0xE0) == 0xC0 && c >= 0xC2)      need = 1;
            else if ((c & 0xF0) == 0xE0)              need = 2;
            else if ((c & 0xF8) == 0xF0 && c <= 0xF4) need = 3;
            else return false;
            if (i + (size_t) need >= n)
                return false;
            for (int k = 1; k <= need; ++k)
                if ((p[i + (size_t) k] & 0xC0) != 0x80)
                    return false;
            i += (size_t) need + 1;
        }
        return true;
    }

    bool isHexString (const juce::String& s) noexcept
    {
        if (s.isEmpty())
            return false;
        for (int i = 0; i < s.length(); ++i)
        {
            const auto c = s[i];
            if (! ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
                return false;
        }
        return true;
    }

    juce::Image ensureSoftwareArgb (const juce::Image& src)
    {
        if (! src.isValid())
            return {};
        juce::Image out (juce::Image::ARGB, src.getWidth(), src.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (out);
        g.drawImageAt (src, 0, 0);
        return out;
    }

    inline uint16_t readU16LE (const uint8_t* p) noexcept
    {
        return (uint16_t) ((uint16_t) p[0] | ((uint16_t) p[1] << 8));
    }

    inline uint32_t readU32LE (const uint8_t* p) noexcept
    {
        return (uint32_t) p[0] | ((uint32_t) p[1] << 8)
             | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
    }

    inline uint16_t readU16BE (const uint8_t* p) noexcept
    {
        return (uint16_t) (((uint16_t) p[0] << 8) | (uint16_t) p[1]);
    }

    inline uint32_t readU32BE (const uint8_t* p) noexcept
    {
        return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16)
             | ((uint32_t) p[2] << 8)  | (uint32_t) p[3];
    }

    constexpr size_t      kMaxWmpEntryInflateBytes    = 32u * 1024u * 1024u;  // 32 MB max single entry stream
    constexpr size_t      kMaxWmpTotalInflateBytes    = 256u * 1024u * 1024u; // 256 MB max cumulative inflation per .wmz
    constexpr juce::int64 kMaxWmpArchiveFileBytes     = 128ll * 1024ll * 1024ll;
    constexpr size_t      kMaxWmsXmlInflateBytes      = 8u * 1024u * 1024u;   // 8 MB max .wms XML stream
    constexpr int      kMaxWmpSingleImageDim       = 8192;
    constexpr uint64_t kMaxWmpSingleImagePixels    = 16ull * 1024ull * 1024ull; // <= 64 MB ARGB per decoded bitmap
    constexpr uint64_t kMaxAnimatedGifTotalBytes   = 32ull * 1024ull * 1024ull; // <= 32 MB total across all GIF frames
    constexpr size_t   kMaxGifLzwCompressedBytes   = 16u * 1024u * 1024u;

    bool readWmpStreamBounded (juce::InputStream& s, juce::MemoryBlock& out, size_t maxBytes)
    {
        out.reset();
        uint8_t chunk[32768];
        size_t total = 0;
        for (;;)
        {
            const int got = s.read (chunk, (int) sizeof (chunk));
            if (got <= 0)
                break;
            total += (size_t) got;
            if (total > maxBytes)
            {
                out.reset();
                return false;
            }
            out.append (chunk, (size_t) got);
        }
        return true;
    }

    // Parse image (width, height) directly from header bytes in O(1) without decoding pixels.
    // Sets outRejected=true when a recognized header exceeds safe dimension/memory limits.
    bool parseImageDimensionsFromHeader (const uint8_t* b, size_t n, int& outW, int& outH,
                                         bool* outRejected = nullptr) noexcept
    {
        if (outRejected != nullptr)
            *outRejected = false;
        if (b == nullptr || n < 10)
            return false;

        auto acceptDims = [&] (int64_t w, int64_t h) noexcept -> bool
        {
            if (w > 0 && h > 0
                && w <= kMaxWmpSingleImageDim && h <= kMaxWmpSingleImageDim
                && (uint64_t) w * (uint64_t) h <= kMaxWmpSingleImagePixels)
            {
                outW = (int) w;
                outH = (int) h;
                return true;
            }
            if (outRejected != nullptr)
                *outRejected = true;
            return false;
        };

        // PNG: 8-byte signature + IHDR chunk (w at 16..19, h at 20..23, big-endian)
        if (n >= 24
            && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G'
            && b[4] == 0x0D && b[5] == 0x0A && b[6] == 0x1A && b[7] == 0x0A
            && b[12] == 'I' && b[13] == 'H' && b[14] == 'D' && b[15] == 'R')
        {
            return acceptDims ((int64_t) readU32BE (b + 16), (int64_t) readU32BE (b + 20));
        }

        // BMP: "BM", DIB header size at 14..17
        if (n >= 26 && b[0] == 'B' && b[1] == 'M')
        {
            const uint32_t dibSize = readU32LE (b + 14);
            if (dibSize < 12u || (dibSize != 12u && dibSize < 40u) || dibSize > 512u)
            {
                if (outRejected != nullptr)
                    *outRejected = true;
                return false;
            }
            int64_t w = 0, h = 0;
            if (dibSize == 12u)
            {
                w = (int64_t) readU16LE (b + 18);
                h = (int64_t) readU16LE (b + 20);
            }
            else
            {
                w = (int64_t) (int32_t) readU32LE (b + 18);
                const int64_t rawH = (int64_t) (int32_t) readU32LE (b + 22);
                h = (rawH < 0) ? -rawH : rawH;
            }
            return acceptDims (w, h);
        }

        // GIF: "GIF87a" / "GIF89a", little-endian u16 at [6..9]
        if (n >= 10 && b[0] == 'G' && b[1] == 'I' && b[2] == 'F'
            && b[3] == '8' && (b[4] == '7' || b[4] == '9') && b[5] == 'a')
        {
            return acceptDims ((int64_t) readU16LE (b + 6), (int64_t) readU16LE (b + 8));
        }

        // JPEG: SOI (FF D8) -> scan markers for SOF0..SOF3 / SOF5..SOF7 / SOF9..SOF11 / SOF13..SOF15
        if (n >= 4 && b[0] == 0xFF && b[1] == 0xD8)
        {
            size_t pos = 2;
            while (pos + 4 <= n)
            {
                if (b[pos] != 0xFF)
                    break;
                while (pos < n && b[pos] == 0xFF)
                    ++pos;
                if (pos >= n)
                    break;
                const uint8_t marker = b[pos++];
                if (marker == 0xD9 || marker == 0xDA) // EOI or SOS
                    break;
                if (marker == 0x00 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8))
                    continue;
                if (pos + 2 > n)
                    break;
                const uint16_t segLen = readU16BE (b + pos);
                if (segLen < 2 || pos + segLen > n)
                    break;
                const bool isSof = (marker >= 0xC0 && marker <= 0xCF)
                                && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
                if (isSof && segLen >= 7 && pos + 7 <= n)
                {
                    const int64_t h = (int64_t) readU16BE (b + pos + 3);
                    const int64_t w = (int64_t) readU16BE (b + pos + 5);
                    return acceptDims (w, h);
                }
                pos += segLen;
            }
        }

        return false;
    }

   #if JUCE_WINDOWS
    // Pure-CPU Windows WIC decoder -> direct SoftwareImageType premultiplied ARGB (32bppPBGRA).
    // Bypasses JUCE 8's Direct2DImageType GPU allocation & readback (~226ms/PNG -> ~0.2ms/PNG!).
    template <typename T>
    struct ScopedComPtr
    {
        T* ptr = nullptr;
        ~ScopedComPtr() { if (ptr != nullptr) ptr->Release(); }
        T** put() noexcept { return &ptr; }
        T* operator->() const noexcept { return ptr; }
        explicit operator bool() const noexcept { return ptr != nullptr; }
    };

    juce::Image decodeWithWicToSoftwareArgb (const uint8_t* bytes, size_t sizeBytes)
    {
        return y2k::winwic::decodeMemoryToSoftwareArgb (bytes, sizeBytes, kMaxWmpSingleImageDim);
    }
   #endif

    // Cross-platform RFC GIF87a/89a multi-frame LZW decoder -> pre-composited SoftwareImageType ARGB frames.
    // Returns nullptr if bytes are not a valid multi-frame (>= 2 frames) animated GIF.
    std::shared_ptr<WmpAnimatedImage> decodeAnimatedGifToSoftwareArgb (const uint8_t* b, size_t n)
    {
        if (b == nullptr || n < 14
            || b[0] != 'G' || b[1] != 'I' || b[2] != 'F'
            || b[3] != '8' || (b[4] != '7' && b[4] != '9') || b[5] != 'a')
            return {};

        const int screenW = (int) readU16LE (b + 6);
        const int screenH = (int) readU16LE (b + 8);
        if (screenW <= 0 || screenH <= 0 || screenW > 2048 || screenH > 2048
            || (uint64_t) screenW * (uint64_t) screenH > 1024ull * 1024ull)
            return {};

        const uint8_t lsdPacked = b[10];
        const bool hasGct       = (lsdPacked & 0x80u) != 0;
        const int  gctEntries   = hasGct ? (1 << ((lsdPacked & 0x07u) + 1)) : 0;

        size_t pos = 13;
        struct Rgb { uint8_t r = 0, g = 0, b = 0; };
        std::array<Rgb, 256> gct {};
        if (hasGct)
        {
            if (pos + (size_t) gctEntries * 3u > n)
                return {};
            for (int i = 0; i < gctEntries; ++i)
            {
                gct[(size_t) i] = { b[pos], b[pos + 1], b[pos + 2] };
                pos += 3;
            }
        }

        // Fast pre-scan: count Image Descriptors (0x2C) so 1-frame static GIFs bail out immediately!
        auto skipSubBlocks = [b, n] (size_t& p) noexcept
        {
            while (p < n)
            {
                const uint8_t len = b[p++];
                if (len == 0)
                    break;
                if (p + len > n) { p = n; break; }
                p += len;
            }
        };

        auto anim = std::make_shared<WmpAnimatedImage>();
        juce::Image canvas (juce::Image::ARGB, screenW, screenH, true, juce::SoftwareImageType());
        juce::Image prevCanvas;

        bool hasTrans = false;
        uint8_t transIdx = 0;
        int disposal = 0;
        int delayMs  = 100;

        std::vector<uint8_t> lzwData;
        std::vector<uint8_t> indices;
        std::array<int, 4096> prefix {};
        std::array<uint8_t, 4096> suffix {};
        std::array<uint8_t, 4096> stack {};

        constexpr int kMaxGifFrames = 256;
        const uint64_t frameBytes = (uint64_t) screenW * (uint64_t) screenH * 4ull;
        const int maxAllowedFrames = (frameBytes > 0)
            ? (int) juce::jmin<uint64_t> ((uint64_t) kMaxGifFrames, kMaxAnimatedGifTotalBytes / frameBytes)
            : 0;
        if (maxAllowedFrames < 2)
            return {};

        int zeroPadBytes = 0;
        while (pos < n && (int) anim->frames.size() < maxAllowedFrames)
        {
            const uint8_t intro = b[pos++];
            if (intro == 0x3B) // Trailer
                break;

            if (intro == 0x21) // Extension
            {
                if (pos >= n)
                    break;
                const uint8_t label = b[pos++];
                if (label == 0xF9 && pos + 5 <= n && b[pos] == 4)
                {
                    const uint8_t gcePacked = b[pos + 1];
                    disposal = (gcePacked >> 2) & 0x07;
                    hasTrans = (gcePacked & 0x01) != 0;
                    const uint16_t delayCs = readU16LE (b + pos + 2);
                    // Windows / WMP / GDI+ clamps 0cs and 1cs (0-10ms) delays to ~20ms so 30Hz playback
                    // smoothly renders fast shutter/intro GIFs (e.g. XBOX intro_anim.gif & x_intro_anim.gif).
                    delayMs  = (delayCs <= 1) ? 20 : juce::jlimit (20, 10000, (int) delayCs * 10);
                    transIdx = b[pos + 4];
                    pos += 5;
                    skipSubBlocks (pos);
                }
                else if (label == 0xFF && pos + 12 <= n && b[pos] == 11)
                {
                    const bool isNetscape = (std::memcmp (b + pos + 1, "NETSCAPE2.0", 11) == 0)
                                         || (std::memcmp (b + pos + 1, "ANIMEXTS1.0", 11) == 0);
                    pos += 12;
                    if (isNetscape && pos < n)
                    {
                        const uint8_t subLen = b[pos++];
                        if (subLen >= 3 && pos + subLen <= n && b[pos] == 1)
                        {
                            const uint16_t loopCount = readU16LE (b + pos + 1);
                            anim->maxPlays = (loopCount == 0) ? 0 : ((int) loopCount + 1);
                            anim->loops    = (anim->maxPlays == 0 || anim->maxPlays > 1);
                        }
                        if (pos + subLen <= n) pos += subLen; else pos = n;
                    }
                    skipSubBlocks (pos);
                }
                else
                {
                    skipSubBlocks (pos);
                }
                continue;
            }

            if (intro == 0x00)
            {
                if (++zeroPadBytes > 64)
                    break;
                continue;
            }

            if (intro != 0x2C)
                break;

            // Image Descriptor
            if (pos + 9 > n)
                break;
            const int fx = (int) readU16LE (b + pos + 0);
            const int fy = (int) readU16LE (b + pos + 2);
            const int fw = (int) readU16LE (b + pos + 4);
            const int fh = (int) readU16LE (b + pos + 6);
            const uint8_t imgPacked = b[pos + 8];
            pos += 9;

            const bool hasLct     = (imgPacked & 0x80u) != 0;
            const bool interlaced = (imgPacked & 0x40u) != 0;
            const int  lctEntries = hasLct ? (1 << ((imgPacked & 0x07u) + 1)) : 0;

            std::array<Rgb, 256> lct {};
            const std::array<Rgb, 256>* pal = &gct;
            if (hasLct)
            {
                if (pos + (size_t) lctEntries * 3u > n)
                    break;
                for (int i = 0; i < lctEntries; ++i)
                {
                    lct[(size_t) i] = { b[pos], b[pos + 1], b[pos + 2] };
                    pos += 3;
                }
                pal = &lct;
            }

            if (pos >= n)
                break;
            const int minCodeSize = (int) b[pos++];
            lzwData.clear();
            bool lzwOverflow = false;
            while (pos < n)
            {
                const uint8_t subLen = b[pos++];
                if (subLen == 0)
                    break;
                if (pos + subLen > n) { pos = n; break; }
                if (lzwData.size() + subLen > kMaxGifLzwCompressedBytes)
                {
                    lzwOverflow = true;
                    pos += subLen;
                    skipSubBlocks (pos);
                    break;
                }
                lzwData.insert (lzwData.end(), b + pos, b + pos + subLen);
                pos += subLen;
            }

            if (lzwOverflow || fw <= 0 || fh <= 0 || fw > 2048 || fh > 2048
                || (uint64_t) fw * (uint64_t) fh > 1024ull * 1024ull
                || minCodeSize < 2 || minCodeSize > 8)
            {
                hasTrans = false; disposal = 0; delayMs = 100;
                continue;
            }

            const size_t expectedPixels = (size_t) fw * (size_t) fh;
            indices.assign (expectedPixels, 0);

            const int clearCode = 1 << minCodeSize;
            const int eoiCode   = clearCode + 1;
            int codeSize = minCodeSize + 1;
            int nextCode = eoiCode + 1;
            int prevCode = -1;
            uint8_t firstChar = 0;

            for (int i = 0; i < clearCode; ++i)
            {
                prefix[(size_t) i] = -1;
                suffix[(size_t) i] = (uint8_t) i;
            }

            size_t bitPos    = 0;
            const size_t totalBits = lzwData.size() * 8u;
            size_t outIdx    = 0;

            while (outIdx < expectedPixels && bitPos + (size_t) codeSize <= totalBits)
            {
                int code = 0;
                for (int k = 0; k < codeSize; ++k)
                {
                    const size_t bp = bitPos + (size_t) k;
                    if ((lzwData[bp >> 3] >> (bp & 7u)) & 1u)
                        code |= (1 << k);
                }
                bitPos += (size_t) codeSize;

                if (code == clearCode)
                {
                    codeSize = minCodeSize + 1;
                    nextCode = eoiCode + 1;
                    prevCode = -1;
                    continue;
                }
                if (code == eoiCode)
                    break;

                int stackTop = 0;
                int cur = code;
                if (cur >= nextCode)
                {
                    if (cur > nextCode || prevCode < 0)
                        break;
                    stack[(size_t) stackTop++] = firstChar;
                    cur = prevCode;
                }
                while (cur >= clearCode && stackTop < 4096)
                {
                    stack[(size_t) stackTop++] = suffix[(size_t) cur];
                    cur = prefix[(size_t) cur];
                    if (cur < 0)
                        break;
                }
                if (cur < 0 || cur >= clearCode || stackTop >= 4096)
                    break;

                firstChar = suffix[(size_t) cur];
                stack[(size_t) stackTop++] = firstChar;

                while (stackTop > 0 && outIdx < expectedPixels)
                    indices[outIdx++] = stack[(size_t) --stackTop];

                if (prevCode >= 0 && nextCode < 4096)
                {
                    prefix[(size_t) nextCode] = prevCode;
                    suffix[(size_t) nextCode] = firstChar;
                    ++nextCode;
                    if (nextCode == (1 << codeSize) && codeSize < 12)
                        ++codeSize;
                }
                prevCode = code;
            }

            if (disposal == 3)
                prevCanvas = canvas.createCopy();

            {
                juce::Image::BitmapData bd (canvas, juce::Image::BitmapData::readWrite);
                static constexpr int kInterlaceStart[4] = { 0, 4, 2, 1 };
                static constexpr int kInterlaceStep[4]  = { 8, 8, 4, 2 };

                auto paintRow = [&] (int srcRow, int dstRow)
                {
                    const int cy = fy + dstRow;
                    if (cy < 0 || cy >= screenH)
                        return;
                    const uint8_t* rowPtr = indices.data() + (size_t) srcRow * (size_t) fw;
                    for (int x = 0; x < fw; ++x)
                    {
                        const int cx = fx + x;
                        if (cx < 0 || cx >= screenW)
                            continue;
                        const uint8_t idx = rowPtr[x];
                        if (hasTrans && idx == transIdx)
                            continue;
                        const auto& c = (*pal)[idx];
                        juce::PixelARGB px;
                        px.setARGB (255, c.r, c.g, c.b);
                        *reinterpret_cast<juce::PixelARGB*> (bd.getPixelPointer (cx, cy)) = px;
                    }
                };

                if (interlaced)
                {
                    int srcRow = 0;
                    for (int pass = 0; pass < 4 && srcRow < fh; ++pass)
                        for (int dy = kInterlaceStart[pass]; dy < fh && srcRow < fh; dy += kInterlaceStep[pass])
                            paintRow (srcRow++, dy);
                }
                else
                {
                    for (int y = 0; y < fh; ++y)
                        paintRow (y, y);
                }
            }

            anim->frames.push_back (canvas.createCopy());
            anim->delaysMs.push_back (delayMs);
            anim->totalDurationMs += delayMs;

            if (disposal == 2)
            {
                juce::Image::BitmapData bd (canvas, juce::Image::BitmapData::readWrite);
                const int x0 = juce::jmax (0, fx);
                const int y0 = juce::jmax (0, fy);
                const int x1 = juce::jmin (screenW, fx + fw);
                const int y1 = juce::jmin (screenH, fy + fh);
                juce::PixelARGB clearPx;
                clearPx.setARGB (0, 0, 0, 0);
                for (int cy = y0; cy < y1; ++cy)
                    for (int cx = x0; cx < x1; ++cx)
                        *reinterpret_cast<juce::PixelARGB*> (bd.getPixelPointer (cx, cy)) = clearPx;
            }
            else if (disposal == 3 && prevCanvas.isValid())
            {
                canvas = prevCanvas;
            }

            hasTrans = false;
            transIdx = 0;
            disposal = 0;
            delayMs  = 100;
        }

        if (anim->frames.size() <= 1)
            return {};
        return anim;
    }

    void applyColorKeyAndClipMask (juce::Image& out,
                                   bool hasTransCol, juce::Colour transCol,
                                   bool hasClipCol,  juce::Colour clipCol,
                                   const juce::Image& clipImg,
                                   int tol)
    {
        if (! out.isValid() || (! hasTransCol && ! hasClipCol && ! clipImg.isValid()))
            return;

        const int w = out.getWidth();
        const int h = out.getHeight();
        juce::Image::BitmapData dstData (out, juce::Image::BitmapData::readWrite);

        if (clipImg.isValid())
        {
            const int cw = clipImg.getWidth();
            const int ch = clipImg.getHeight();
            const juce::Colour maskKey = hasClipCol ? clipCol : juce::Colours::black;
            juce::Image::BitmapData clipData (clipImg, juce::Image::BitmapData::readOnly);

            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    bool cut = false;
                    if (x < cw && y < ch)
                    {
                        const auto cp = clipData.getPixelColour (x, y);
                        if (cp.getAlpha() == 0 || WmpSkin::colorsMatchExactOrNear (cp, maskKey, 2))
                            cut = true;
                    }
                    if (! cut && hasTransCol)
                    {
                        const auto dp = dstData.getPixelColour (x, y);
                        if (WmpSkin::colorsMatchExactOrNear (dp, transCol, tol))
                            cut = true;
                    }
                    if (cut)
                        dstData.setPixelColour (x, y, juce::Colours::transparentBlack);
                }
            }
        }
        else
        {
            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    const auto dp = dstData.getPixelColour (x, y);
                    if (dp.getAlpha() == 0)
                        continue;
                    if ((hasTransCol && WmpSkin::colorsMatchExactOrNear (dp, transCol, tol))
                        || (hasClipCol && WmpSkin::colorsMatchExactOrNear (dp, clipCol, tol)))
                    {
                        dstData.setPixelColour (x, y, juce::Colours::transparentBlack);
                    }
                }
            }
        }
    }

    // Standard Windows-1252 mapping for 0x80..0x9F
    static constexpr uint16_t kCp1252Table[32] = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
    };

    const char* lookupWmpLocStringById (int id) noexcept
    {
        switch (id)
        {
            case 217:  return "Playlist";
            case 1273: return "Quick Access Panel";

            case 1790: return "Opera";
            case 1791: return "Swing";
            case 1792: return "Voice";
            case 1793: return "Music 56K";
            case 1794: return "Music 28K";
            case 1795: return "Custom";
            case 1796: return "Headphones";
            case 1797: return "Normal Speakers";
            case 1798: return "Large Speakers";
            case 1799: return "File Name";

            case 1800: return "Play";
            case 1801: return "Pause";
            case 1802: return "Stop";
            case 1803: return "Rewind";
            case 1804: return "Fast Forward";
            case 1805: return "Previous";
            case 1806: return "Next";
            case 1807: return "Mute";
            case 1808: return "Sound";
            case 1809: return "Seek";
            case 1810: return "Volume";
            case 1811: return "Minimize";
            case 1812: return "Close";
            case 1813: return "Switch to Full Mode";
            case 1814: return "Turn Shuffle On";
            case 1815: return "Turn Shuffle Off";
            case 1816: return "Turn Repeat On";
            case 1817: return "Turn Repeat Off";
            case 1818: return "Resume (Normal Speed)";
            case 1819: return "Ambience";
            case 1820: return "No media loaded";
            case 1821: return "Media Information";
            case 1822: return "Open/Close Settings";
            case 1823: return "Open Volume Controls";
            case 1824: return "Close Volume Controls";
            case 1825: return "Turn On SRS WOW Effects";
            case 1826: return "Turn Off SRS WOW Effects";
            case 1827: return "SRS WOW Effects";
            case 1828: return "Speaker Size";
            case 1829: return "Next Speaker Size";
            case 1830: return "TruBass";
            case 1831: return "WOW Effect";
            case 1832: return "On";
            case 1833: return "Off";
            case 1834: return "Next Preset";
            case 1835: return "Current Preset";
            case 1836: return "Reset Video Settings";
            case 1837: return "Brightness";
            case 1838: return "Contrast";
            case 1839: return "Hue";
            case 1840: return "Saturation";
            case 1841: return "Open/Close Playlist";
            case 1842: return "Previous Visualization";
            case 1843: return "Next Visualization";
            case 1844: return "Visualization Name";
            case 1845: return "Balance";
            case 1846: return "On";
            case 1847: return "Reset";
            case 1848: return "Graphic Equalizer";
            case 1849: return "Video Settings";
            case 1850: return "Captions";
            case 1851: return "Off";
            case 1852: return "Play Speed Settings";
            case 1853: return "Close";
            case 1854: return "Full Screen";
            case 1859: return "Select Visualization";
            case 1863: return "Fit Video to Original Size";
            case 1864: return "Minimize Status Area";
            case 1865: return "Select Preset";
            case 1866: return "Maximize Status Area";
            case 1867: return "Lyrics";
            case 1868: return "Quiet Mode";
            case 1870: return "Maximize";
            case 1871: return "Restore Down";
            case 1875: return "Show Playlist";
            case 1876: return "Hide Playlist";
            case 1877: return "Reset slider to default";
            case 1880: return "Show Video & Visualization";
            case 1881: return "Hide Video & Visualization";

            // Localized skin typography / direction tokens
            case 1882: return "Marlett";
            case 1883: case 1889: case 1892: return "9";
            case 1884: case 1890: case 1896: case 1899: return "normal";
            case 1887: case 1910: return "left";
            case 1888: case 1891: case 1894: case 1897: case 2100: return "Tahoma";
            case 1893: return "bold";
            case 1895: return "12";
            case 1898: return "14";
            case 1900: return "Unknown";
            case 1911: return "Turn On Auto Volume Leveling";
            case 1912: return "Turn Off Auto Volume Leveling";
            case 1915: return "Turn On Crossfading";
            case 1916: return "Turn Off Crossfading";
            case 1919: return "Toggle Controls";

            // Status / metadata / reception format strings
            case 2050: return "Ready";
            case 2051: return "Reconnecting";
            case 2059: return "Buffering: %d%";
            case 2060: return "Playing %s: %d%% downloaded";
            case 2061: return "Playing %s: %d Kbps";
            case 2062: return "Play (Menu)";
            case 2063: return "Buffering: %d%%";
            case 2064: return "Disconnected";
            case 2065: return "Playing %s: %d Kbps (VBR)";
            case 2066: return "%sKbps";
            case 2070: return "Album: %s";
            case 2071: return "Song: %s";
            case 2072: return "Artist: %s";
            case 2073: return "Playlist: %s";
            case 2074: return "Clip: %s";
            case 2075: return "Author: %s";
            case 2076: return "Copyright: %s";
            case 2077: return "Protected Content";
            case 2078: return "Trusted Content from %s";
            case 2079: return "Optimal Reception";
            case 2080: return "Network Congestion";
            case 2081: return "Poor Reception";
            case 2082: return "Director: %s";
            case 2083: return "Studio: %s";
            case 2084: return "Chapter %s";
            case 2085: return "Title %s";
            case 2086: return "%1, %2";
            case 2089: return "More...";
            case 2090: return "No Information Available";
            case 2091: return "%1 / %2";
            case 2092: return "Network too busy";
            case 2097: return "Playing HDCD Audio CD";
            case 2098: return "HDCD Audio CD Detected";
            case 2099: return "%s% complete";

            // Accessibility names & labels
            case 2101: return "Text";
            case 2102: return "Status";
            case 2103: return "Current Position";
            case 2104: return "Duration";
            case 2105: return "Track Name";
            case 2106: return "Progress Bar";
            case 2107: return "Slider";
            case 2108: return ""; // Keyboard shortcut metadata (accKeyboardShortcut)
            case 2109: return "Seek";
            case 2110: return "Volume";
            case 2112: return "Balance";
            case 2114: return ""; // Keyboard shortcut metadata (accKeyboardShortcut)
            case 2115: return "Play";
            case 2116: return "Pause";
            case 2118: return "Stop";
            case 2120: return "Fast Forward";
            case 2122: return "Rewind";
            case 2124: return "Next";
            case 2126: return "Previous";
            case 2128: return "Library";
            case 2130: return "Mute";
            case 2132: return "Minimize Window";
            case 2134: return "Close Window";
            case 2136: return "Shuffle Playlist";
            case 2138: return "Repeat";
            case 2141: return "Now Playing";
            case 2142: return "Guide";
            case 2143: return "Rip";
            case 2144: return "Play";
            case 2145: return "Radio";
            case 2146: return "Burn";
            case 2147: return "Video";
            case 2150: return "Now Playing Menu";
            case 2151: return "Hide Taskbar Button";
            case 2152: return "Show Taskbar Button";
            case 2156: return "Restore";
            case 2157: return "Music";
            case 2158: return "Maximize Window";
            case 2160: return "Restore Down";
            case 3904: return "Return to Full Mode";
            case 3905: return "Volume";
            case 3906: return "Turn Graphic Equalizer On";
            case 3907: return "Turn Graphic Equalizer Off";
            case 3908: return "Graphic Equalizer";
            case 3909: return "Select Equalizer Preset";
            default:   return nullptr;
        }
    }
} // namespace

// ============================================================================
// Text Decoding (Strict O(N) UTF-16 LE/BE, UTF-8, Windows-1252 / Latin-1)
// ============================================================================
juce::String decodeWmpTextBytes (const void* data, size_t sizeBytes)
{
    if (data == nullptr || sizeBytes == 0)
        return {};

    const auto* bytes = static_cast<const uint8_t*> (data);

    // UTF-16 LE BOM
    if (sizeBytes >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE)
    {
        std::string utf8;
        utf8.reserve (sizeBytes);
        for (size_t i = 2; i + 1 < sizeBytes; i += 2)
        {
            uint32_t u = (uint32_t) bytes[i] | ((uint32_t) bytes[i + 1] << 8);
            if (u == 0) continue;
            if (u >= 0xD800u && u <= 0xDBFFu && i + 3 < sizeBytes)
            {
                const uint32_t lo = (uint32_t) bytes[i + 2] | ((uint32_t) bytes[i + 3] << 8);
                if (lo >= 0xDC00u && lo <= 0xDFFFu)
                {
                    u = 0x10000u + (((u - 0xD800u) << 10) | (lo - 0xDC00u));
                    i += 2;
                }
            }
            appendUtf8 (utf8, u);
        }
        return juce::String::fromUTF8 (utf8.data(), (int) utf8.size());
    }

    // UTF-16 BE BOM
    if (sizeBytes >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF)
    {
        std::string utf8;
        utf8.reserve (sizeBytes);
        for (size_t i = 2; i + 1 < sizeBytes; i += 2)
        {
            uint32_t u = ((uint32_t) bytes[i] << 8) | (uint32_t) bytes[i + 1];
            if (u == 0) continue;
            if (u >= 0xD800u && u <= 0xDBFFu && i + 3 < sizeBytes)
            {
                const uint32_t lo = ((uint32_t) bytes[i + 2] << 8) | (uint32_t) bytes[i + 3];
                if (lo >= 0xDC00u && lo <= 0xDFFFu)
                {
                    u = 0x10000u + (((u - 0xD800u) << 10) | (lo - 0xDC00u));
                    i += 2;
                }
            }
            appendUtf8 (utf8, u);
        }
        return juce::String::fromUTF8 (utf8.data(), (int) utf8.size());
    }

    // UTF-8 BOM
    size_t start = 0;
    if (sizeBytes >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
        start = 3;

    if (isValidUtf8 (bytes + start, sizeBytes - start))
        return juce::String::fromUTF8 (reinterpret_cast<const char*> (bytes + start),
                                       (int) (sizeBytes - start));

    // Windows-1252 / ISO-8859-1 fallback (very common in 2000-2006 Microsoft .wms / .js files)
    std::string utf8;
    utf8.reserve ((sizeBytes - start) + 64);
    for (size_t i = start; i < sizeBytes; ++i)
    {
        const uint8_t b = bytes[i];
        if (b == 0) continue;
        if (b < 0x80u)
            utf8.push_back ((char) b);
        else if (b < 0xA0u)
            appendUtf8 (utf8, kCp1252Table[b - 0x80u]);
        else
            appendUtf8 (utf8, b);
    }
    return juce::String::fromUTF8 (utf8.data(), (int) utf8.size());
}

// ============================================================================
// Tolerant Strict-O(N) .wms XML Parser
//   Operates directly on UTF-8 std::string bytes so 100KB+ .wms files (e.g.
//   Disney Mix Central / Alienware Invader) parse in <1ms instead of O(N^2)
//   CharPointer_UTF8 random indexing!
// ============================================================================
std::unique_ptr<WmpXmlNode> parseWmsXml (const juce::String& xmlText)
{
    const std::string utf8 = xmlText.toStdString();
    const size_t len = utf8.size();

    auto root = std::make_unique<WmpXmlNode>();
    root->tag = "__doc__";

    std::vector<WmpXmlNode*> stack;
    stack.reserve (32);
    stack.push_back (root.get());

    constexpr size_t kMaxNodes      = 16384;
    constexpr size_t kMaxStackDepth = 128;
    size_t nodeCount = 0;
    size_t i = 0;

    auto skipWs = [&]() noexcept
    {
        while (i < len && isWsByte ((unsigned char) utf8[i]))
            ++i;
    };

    while (i < len && nodeCount < kMaxNodes)
    {
        const size_t lt = utf8.find ('<', i);
        if (lt == std::string::npos)
            break;
        i = lt;

        // Comment <!-- ... -->
        if (i + 3 < len && utf8[i + 1] == '!' && utf8[i + 2] == '-' && utf8[i + 3] == '-')
        {
            const size_t endC = utf8.find ("-->", i + 4);
            i = (endC != std::string::npos) ? (endC + 3) : len;
            continue;
        }

        // CDATA <![CDATA[ ... ]]>
        if (i + 8 < len && utf8.compare (i, 9, "<![CDATA[") == 0)
        {
            const size_t endCd = utf8.find ("]]>", i + 9);
            i = (endCd != std::string::npos) ? (endCd + 3) : len;
            continue;
        }

        // Processing instruction <? ... ?> or declaration <! ... >
        if (i + 1 < len && (utf8[i + 1] == '?' || utf8[i + 1] == '!'))
        {
            const size_t gt = utf8.find ('>', i + 2);
            i = (gt != std::string::npos) ? (gt + 1) : len;
            continue;
        }

        // Closing tag </tag>
        if (i + 1 < len && utf8[i + 1] == '/')
        {
            i += 2;
            skipWs();
            const size_t startName = i;
            while (i < len && isNameCharByte ((unsigned char) utf8[i]))
                ++i;
            const std::string closeTag = toLowerAscii (utf8.substr (startName, i - startName));
            const size_t gt = utf8.find ('>', i);
            i = (gt != std::string::npos) ? (gt + 1) : len;

            // Pop back to matching tag (tolerant of unclosed inner tags)
            for (size_t s = stack.size(); s-- > 1; )
            {
                if (stack[s]->tag == closeTag)
                {
                    stack.resize (s);
                    break;
                }
            }
            continue;
        }

        // Opening tag <tag attr="val" ... [/]>
        ++i;
        skipWs();
        const size_t startName = i;
        while (i < len && isNameCharByte ((unsigned char) utf8[i]))
            ++i;
        if (i == startName)
        {
            ++i;
            continue;
        }

        auto node = std::make_unique<WmpXmlNode>();
        node->tag = toLowerAscii (utf8.substr (startName, i - startName));
        ++nodeCount;

        bool selfClosing = false;
        while (i < len)
        {
            skipWs();
            if (i >= len)
                break;

            if (utf8[i] == '>')
            {
                ++i;
                break;
            }
            if (utf8[i] == '/' && i + 1 < len && utf8[i + 1] == '>')
            {
                selfClosing = true;
                i += 2;
                break;
            }

            // Attribute name
            const size_t attrStart = i;
            while (i < len && isNameCharByte ((unsigned char) utf8[i]))
                ++i;
            if (i == attrStart)
            {
                ++i;
                continue;
            }
            const std::string key = toLowerAscii (utf8.substr (attrStart, i - attrStart));

            skipWs();
            juce::String val;
            if (i < len && utf8[i] == '=')
            {
                ++i;
                skipWs();
                if (i < len && (utf8[i] == '"' || utf8[i] == '\''))
                {
                    const char quote = utf8[i++];
                    const size_t vStart = i;
                    const size_t vEnd = utf8.find (quote, vStart);
                    if (vEnd != std::string::npos)
                    {
                        val = decodeXmlEntitiesUtf8 (utf8.substr (vStart, vEnd - vStart));
                        i = vEnd + 1;
                    }
                    else
                    {
                        val = decodeXmlEntitiesUtf8 (utf8.substr (vStart));
                        i = len;
                    }
                }
                else
                {
                    const size_t vStart = i;
                    while (i < len && ! isWsByte ((unsigned char) utf8[i]) && utf8[i] != '>' && utf8[i] != '/')
                        ++i;
                    val = decodeXmlEntitiesUtf8 (utf8.substr (vStart, i - vStart));
                }
            }

            // Duplicate XML attribute precedence (real-world WMP .wms compatibility):
            //   - For `id`, keep the FIRST non-empty value (e.g. Official_Xbox_MP71.wmz has
            //     `<subview id="mainIntro" ... id="introPNG">` where scripts reference `mainIntro`!).
            //   - For other attributes, never overwrite a non-empty value with an empty duplicate
            //     (e.g. Chameleon2 `<PLAYLIST backgroundColor="#000000" ... backgroundColor="">`),
            //     while allowing non-empty dynamic overrides (e.g. `max="100" ... max="wmpprop:..."`).
            auto existingIt = node->attrs.find (key);
            if (existingIt == node->attrs.end())
            {
                node->attrs[key] = std::move (val);
            }
            else if (key == "id")
            {
                if (existingIt->second.trim().isEmpty() && val.trim().isNotEmpty())
                    existingIt->second = std::move (val);
            }
            else if (val.trim().isNotEmpty())
            {
                existingIt->second = std::move (val);
            }
        }

        WmpXmlNode* rawPtr = node.get();
        stack.back()->children.push_back (std::move (node));
        if (! selfClosing && stack.size() < kMaxStackDepth)
            stack.push_back (rawPtr);
    }

    // Return the <theme> node if present; otherwise first element child
    for (auto& ch : root->children)
        if (ch->tag == "theme")
            return std::move (ch);
    if (! root->children.empty())
        return std::move (root->children[0]);
    return {};
}

// ============================================================================
// Resource String Resolution & Title Cleaning
// ============================================================================
bool isWmpResourceUri (const juce::String& text) noexcept
{
    return text.trim().startsWithIgnoreCase ("res://");
}

juce::String resolveWmpResourceString (const juce::String& raw)
{
    const auto trimmed = raw.trim();
    if (! trimmed.startsWithIgnoreCase ("res://"))
        return raw;

    // Strip optional trailing semicolon
    auto s = trimmed;
    while (s.endsWithChar (';'))
        s = s.dropLastCharacters (1).trim();

    // Parse "res://<module>/RT_STRING/#<id>" (also tolerates "RT_STRING/<id>" without '#')
    const auto low = s.toLowerCase();
    const int rtPos = low.indexOf ("/rt_string/");
    if (rtPos >= 0)
    {
        auto idPart = s.substring (rtPos + 11).trim();
        if (idPart.startsWithChar ('#'))
            idPart = idPart.substring (1).trim();
        // Extract leading decimal digits
        int numLen = 0;
        while (numLen < idPart.length() && idPart[numLen] >= '0' && idPart[numLen] <= '9')
            ++numLen;
        if (numLen > 0)
        {
            const int id = idPart.substring (0, numLen).getIntValue();
            if (const char* mapped = lookupWmpLocStringById (id))
                return juce::String (mapped);
        }
    }

    // Never leak raw "res://..." URI gibberish into visible tooltips/text!
    return {};
}

juce::String cleanWmpSkinTitle (const juce::String& raw)
{
    auto s = resolveWmpResourceString (raw).trim();
    if (s.isEmpty())
        return {};

    // Strip Online Skin Store cache prefix "<32-char-md5-hex>__" (or any >=16-char hex prefix + "__")
    const int sep = s.indexOf ("__");
    if (sep >= 16 && isHexString (s.substring (0, sep)))
        s = s.substring (sep + 2).trim();

    if (s.endsWithIgnoreCase (".wmz") || s.endsWithIgnoreCase (".zip"))
        s = s.dropLastCharacters (4).trim();

    s = s.replaceCharacter ('_', ' ').trim();
    while (s.contains ("  "))
        s = s.replace ("  ", " ");

    // If still purely a long hex hash (no human-readable title), reject so caller falls back cleanly
    if (s.length() >= 16 && isHexString (s))
        return {};

    return s;
}

// ============================================================================
// Color Parsing
// ============================================================================
bool parseWmpColor (const juce::String& text, juce::Colour& outColour) noexcept
{
    auto t = text.trim().toLowerCase();
    if (t.isEmpty() || t == "none" || t == "transparent" || t == "auto")
        return false;

    if (t.startsWithChar ('#'))
        t = t.substring (1);

    if (t.length() == 3 && isHexString (t))
    {
        const auto expand = [] (juce::juce_wchar c) noexcept -> uint8_t
        {
            const uint8_t n = (c >= '0' && c <= '9') ? (uint8_t) (c - '0')
                                                     : (uint8_t) (c - 'a' + 10);
            return (uint8_t) ((n << 4) | n);
        };
        outColour = juce::Colour (expand (t[0]), expand (t[1]), expand (t[2]));
        return true;
    }

    if (t.length() == 6 && isHexString (t))
    {
        const uint32_t rgb = (uint32_t) t.getHexValue32();
        outColour = juce::Colour ((uint8_t) ((rgb >> 16) & 0xFFu),
                                  (uint8_t) ((rgb >> 8) & 0xFFu),
                                  (uint8_t) (rgb & 0xFFu));
        return true;
    }

    static const std::pair<const char*, uint32_t> kNamed[] = {
        { "black",     0x000000u }, { "white",     0xFFFFFFu }, { "red",       0xFF0000u },
        { "lime",      0x00FF00u }, { "green",     0x008000u }, { "blue",      0x0000FFu },
        { "yellow",    0xFFFF00u }, { "cyan",      0x00FFFFu }, { "aqua",      0x00FFFFu },
        { "magenta",   0xFF00FFu }, { "fuchsia",   0xFF00FFu }, { "silver",    0xC0C0C0u },
        { "gray",      0x808080u }, { "grey",      0x808080u }, { "maroon",    0x800000u },
        { "olive",     0x808000u }, { "purple",    0x800080u }, { "teal",      0x008080u },
        { "navy",      0x000080u }, { "orange",    0xFFA500u }, { "darkgray",  0xA9A9A9u },
        { "darkgrey",  0xA9A9A9u }, { "lightgray", 0xD3D3D3u }, { "lightgrey", 0xD3D3D3u }
    };
    for (const auto& kv : kNamed)
    {
        if (t == kv.first)
        {
            outColour = juce::Colour ((uint8_t) ((kv.second >> 16) & 0xFFu),
                                      (uint8_t) ((kv.second >> 8) & 0xFFu),
                                      (uint8_t) (kv.second & 0xFFu));
            return true;
        }
    }
    return false;
}

bool WmpSkin::colorsMatchExactOrNear (juce::Colour a, juce::Colour b, int tol) noexcept
{
    return std::abs ((int) a.getRed()   - (int) b.getRed())   <= tol
        && std::abs ((int) a.getGreen() - (int) b.getGreen()) <= tol
        && std::abs ((int) a.getBlue()  - (int) b.getBlue())  <= tol;
}

// ============================================================================
// Archive Loading & Entry Indexing
// ============================================================================
std::string WmpSkin::normalizeKey (const juce::String& raw)
{
    auto s = raw.trim().replaceCharacter ('\\', '/');
    while (s.startsWithChar ('/'))
        s = s.substring (1);
    if (s.startsWithIgnoreCase ("./"))
        s = s.substring (2);
    const int slash = s.lastIndexOfChar ('/');
    if (slash >= 0)
        s = s.substring (slash + 1);
    return s.toLowerCase().toStdString();
}

bool WmpSkin::isWmpSkinArchive (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;
    const juce::int64 fileSz = file.getSize();
    if (fileSz < 22 || fileSz > kMaxWmpArchiveFileBytes)
        return false;
    if (file.hasFileExtension (".wmz"))
        return true;
    juce::ZipFile zip (file);
    const int n = juce::jmin (zip.getNumEntries(), 4096);
    for (int i = 0; i < n; ++i)
    {
        if (const auto* e = zip.getEntry (i))
            if (! e->filename.endsWithChar ('/') && ! e->filename.endsWithChar ('\\')
                && e->filename.endsWithIgnoreCase (".wms"))
                return true;
    }
    return false;
}

std::shared_ptr<WmpSkin> WmpSkin::loadFromFile (const juce::File& wmzFile, juce::String* errorOut)
{
    if (! wmzFile.existsAsFile())
    {
        if (errorOut != nullptr) *errorOut = "WMP skin file does not exist";
        return {};
    }
    const juce::int64 fileSz = wmzFile.getSize();
    if (fileSz < 22 || fileSz > kMaxWmpArchiveFileBytes)
    {
        if (errorOut != nullptr) *errorOut = "WMP skin file size is invalid or exceeds 128 MB limit";
        return {};
    }

    juce::MemoryBlock mb;
    if (! wmzFile.loadFileAsData (mb) || mb.getSize() < 22)
    {
        if (errorOut != nullptr) *errorOut = "Failed to read .wmz skin archive";
        return {};
    }

    return loadFromMemoryBlock (std::move (mb),
                                wmzFile.getFileNameWithoutExtension(),
                                wmzFile.getFullPathName(),
                                errorOut);
}

std::shared_ptr<WmpSkin> WmpSkin::loadFromMemory (const void* zipBytes,
                                                  size_t sizeBytes,
                                                  const juce::String& displayName,
                                                  const juce::String& sourceId,
                                                  juce::String* errorOut)
{
    if (zipBytes == nullptr || sizeBytes < 22)
    {
        if (errorOut != nullptr) *errorOut = "Invalid .wmz archive bytes";
        return {};
    }

    juce::MemoryBlock mb (zipBytes, sizeBytes);
    return loadFromMemoryBlock (std::move (mb), displayName, sourceId, errorOut);
}

std::shared_ptr<WmpSkin> WmpSkin::loadFromMemoryBlock (juce::MemoryBlock&& archiveBytes,
                                                       const juce::String& displayName,
                                                       const juce::String& sourceId,
                                                       juce::String* errorOut)
{
    if (archiveBytes.getSize() < 22)
    {
        if (errorOut != nullptr) *errorOut = "Invalid .wmz archive bytes";
        return {};
    }

    auto skin = std::make_shared<WmpSkin>();
    skin->sourcePath = sourceId;
    const auto cleanedDisplay = cleanWmpSkinTitle (displayName);
    skin->title = cleanedDisplay.isNotEmpty() ? cleanedDisplay : juce::String ("WMP Freeform Skin");

    // Keep raw archive bytes + ZipFile central directory index; inflate individual assets lazily on demand.
    skin->zipArchiveBytes_ = std::move (archiveBytes);
    skin->zipStream_ = std::make_unique<juce::MemoryInputStream> (skin->zipArchiveBytes_.getData(),
                                                                  skin->zipArchiveBytes_.getSize(),
                                                                  false);
    skin->zipFile_   = std::make_unique<juce::ZipFile> (skin->zipStream_.get(), false);

    const int numEntries = skin->zipFile_->getNumEntries();
    if (numEntries <= 0)
    {
        if (errorOut != nullptr) *errorOut = "Empty or corrupted .wmz ZIP archive";
        return {};
    }

    const int cappedEntries = juce::jmin (numEntries, 4096);
    const size_t archiveSize = skin->zipArchiveBytes_.getSize();
    uint64_t declaredTotalUncomp = 0;
    int primaryWmsIndex = -1;
    skin->zipEntryIndices_.reserve ((size_t) cappedEntries);
    for (int i = 0; i < cappedEntries; ++i)
    {
        const auto* entry = skin->zipFile_->getEntry (i);
        if (entry == nullptr)
            continue;
        if (entry->uncompressedSize < 0)
        {
            if (errorOut != nullptr) *errorOut = "Corrupted negative entry size in .wmz archive";
            return {};
        }
        declaredTotalUncomp += (uint64_t) entry->uncompressedSize;
        if (declaredTotalUncomp > kMaxWmpTotalInflateBytes
            && declaredTotalUncomp > juce::jmax<uint64_t> (64ull * 1024ull * 1024ull, (uint64_t) archiveSize * 1000ull))
        {
            if (errorOut != nullptr) *errorOut = "Rejected .wmz archive exceeding decompression safety limits";
            return {};
        }
        if (entry->filename.endsWithChar ('/') || entry->filename.endsWithChar ('\\'))
            continue;
        if (entry->filename.containsIgnoreCase ("__MACOSX/"))
            continue;
        if (entry->uncompressedSize > (juce::int64) kMaxWmpEntryInflateBytes)
            continue;

        const std::string key = normalizeKey (entry->filename);
        if (key.empty() || key.rfind ("._", 0) == 0)
            continue;

        if (primaryWmsIndex < 0 && entry->filename.endsWithIgnoreCase (".wms"))
        {
            primaryWmsIndex = i;
            skin->wmsEntryName = entry->filename;
        }
        skin->zipEntryIndices_[key] = i;
    }

    if (primaryWmsIndex < 0)
    {
        if (errorOut != nullptr) *errorOut = "Archive does not contain a .wms WMP skin descriptor";
        return {};
    }

    juce::MemoryBlock wmsBytes;
    const size_t wmsCap = juce::jmin (kMaxWmsXmlInflateBytes,
                                      juce::jmax<size_t> (1024u * 1024u, archiveSize * 1000u));
    if (auto stream = std::unique_ptr<juce::InputStream> (skin->zipFile_->createStreamForEntry (primaryWmsIndex)))
        readWmpStreamBounded (*stream, wmsBytes, wmsCap);
    skin->totalInflatedBytes_.store (wmsBytes.getSize(), std::memory_order_relaxed);

    if (wmsBytes.getSize() == 0)
    {
        if (errorOut != nullptr) *errorOut = "Failed to extract .wms WMP skin descriptor";
        return {};
    }

    const auto wmsText = decodeWmpTextBytes (wmsBytes.getData(), wmsBytes.getSize());
    skin->themeRoot = parseWmsXml (wmsText);
    if (skin->themeRoot == nullptr)
    {
        if (errorOut != nullptr) *errorOut = "Failed to parse .wms XML layout";
        return {};
    }

    const auto xmlTitle = cleanWmpSkinTitle (skin->themeRoot->getAttr ("title"));
    if (xmlTitle.isNotEmpty())
        skin->title = xmlTitle;
    else if (cleanedDisplay.isEmpty())
    {
        const auto xmlId = cleanWmpSkinTitle (skin->themeRoot->getAttr ("id"));
        if (xmlId.isNotEmpty())
            skin->title = xmlId;
    }
    skin->author    = resolveWmpResourceString (skin->themeRoot->getAttr ("author"));
    skin->copyright = resolveWmpResourceString (skin->themeRoot->getAttr ("copyright"));

    return skin;
}

bool WmpSkin::hasEntry (const juce::String& name) const
{
    if (name.trim().isEmpty())
        return false;
    return zipEntryIndices_.find (normalizeKey (name)) != zipEntryIndices_.end();
}

bool WmpSkin::readEntryBytes (const juce::String& name, juce::MemoryBlock& out) const
{
    if (name.trim().isEmpty() || zipFile_ == nullptr)
        return false;
    auto it = zipEntryIndices_.find (normalizeKey (name));
    if (it == zipEntryIndices_.end())
        return false;

    std::lock_guard<std::mutex> lk (zipMutex_);
    const auto* entry = zipFile_->getEntry (it->second);
    if (entry == nullptr
        || entry->uncompressedSize < 0
        || entry->uncompressedSize > (juce::int64) kMaxWmpEntryInflateBytes)
        return false;

    const size_t archiveSz = zipArchiveBytes_.getSize();
    const size_t safeScaledArchive = (archiveSz > (std::numeric_limits<size_t>::max() / 1000u))
                                         ? std::numeric_limits<size_t>::max()
                                         : (archiveSz * 1000u);
    const size_t maxTotal  = juce::jmin (kMaxWmpTotalInflateBytes,
                                         juce::jmax<size_t> (16u * 1024u * 1024u, safeScaledArchive));
    const size_t curTotal  = totalInflatedBytes_.load (std::memory_order_relaxed);
    if (curTotal >= maxTotal)
        return false;

    const size_t ratioCap = juce::jmax<size_t> (2u * 1024u * 1024u, safeScaledArchive);
    const size_t entryBudget = juce::jmin (juce::jmin (kMaxWmpEntryInflateBytes, ratioCap),
                                           maxTotal - curTotal);

    auto stream = std::unique_ptr<juce::InputStream> (zipFile_->createStreamForEntry (it->second));
    if (stream == nullptr)
        return false;
    if (! readWmpStreamBounded (*stream, out, entryBudget))
        return false;
    totalInflatedBytes_.fetch_add (out.getSize(), std::memory_order_relaxed);
    return out.getSize() > 0;
}

juce::String WmpSkin::readScriptText (const juce::String& name) const
{
    juce::MemoryBlock mb;
    if (! readEntryBytes (name, mb))
        return {};
    return decodeWmpTextBytes (mb.getData(), mb.getSize());
}

// ============================================================================
// Lazy SoftwareImageType Image Decoding, Header-Only Dimensions & Mapping Masks
// ============================================================================
juce::Point<int> WmpSkin::getImageSize (const juce::String& name) const
{
    if (name.trim().isEmpty())
        return {};
    const std::string key = normalizeKey (name);

    {
        std::lock_guard<std::mutex> lk (imageCacheMutex_);
        auto szIt = imageSizeCache_.find (key);
        if (szIt != imageSizeCache_.end())
            return szIt->second;
        auto it = rawImageCache_.find (key);
        if (it != rawImageCache_.end() && it->second.isValid())
        {
            const juce::Point<int> sz (it->second.getWidth(), it->second.getHeight());
            imageSizeCache_[key] = sz;
            return sz;
        }
    }

    auto itIdx = zipEntryIndices_.find (key);
    if (itIdx == zipEntryIndices_.end() || zipFile_ == nullptr)
        return {};

    // Read only the first 64 bytes from the ZIP entry stream (enough for PNG/BMP/GIF headers
    // without inflating the rest of the image!). Fall back to full entry for JPEG with EXIF.
    uint8_t headerBuf[64] {};
    int gotBytes = 0;
    {
        std::lock_guard<std::mutex> lk (zipMutex_);
        if (auto stream = std::unique_ptr<juce::InputStream> (zipFile_->createStreamForEntry (itIdx->second)))
            gotBytes = stream->read (headerBuf, (int) sizeof (headerBuf));
    }

    int w = 0, h = 0;
    bool parsed = (gotBytes > 0) && parseImageDimensionsFromHeader (headerBuf, (size_t) gotBytes, w, h);

    if (! parsed)
    {
        juce::MemoryBlock fullEntry;
        if (readEntryBytes (name, fullEntry))
            parsed = parseImageDimensionsFromHeader (static_cast<const uint8_t*> (fullEntry.getData()),
                                                     fullEntry.getSize(), w, h);
    }

    juce::Point<int> result;
    if (parsed)
    {
        result = { w, h };
    }
    else
    {
        auto im = getRawImage (name);
        if (im.isValid())
            result = { im.getWidth(), im.getHeight() };
    }

    {
        std::lock_guard<std::mutex> lk (imageCacheMutex_);
        imageSizeCache_[key] = result;
    }
    return result;
}

juce::Image WmpSkin::getRawImage (const juce::String& name) const
{
    if (name.trim().isEmpty())
        return {};
    const std::string key = normalizeKey (name);

    {
        std::lock_guard<std::mutex> lk (imageCacheMutex_);
        auto it = rawImageCache_.find (key);
        if (it != rawImageCache_.end())
            return it->second;
    }

    juce::MemoryBlock mb;
    if (! readEntryBytes (name, mb))
        return {};

    const auto* bytes = static_cast<const uint8_t*> (mb.getData());
    const size_t sz   = mb.getSize();

    int hdrW = 0, hdrH = 0;
    bool hdrRejected = false;
    parseImageDimensionsFromHeader (bytes, sz, hdrW, hdrH, &hdrRejected);
    if (hdrRejected)
        return {};

    juce::Image img;
    bool alreadySoftwareArgb = false;

    // 1) BMP: decodeSkinImageData uses our pure-CPU SoftwareImageType BMP decoder directly
    if (sz >= 26 && bytes[0] == 'B' && bytes[1] == 'M')
    {
        img = decodeSkinImageData (bytes, sz);
        alreadySoftwareArgb = img.isValid();
    }
   #if JUCE_WINDOWS
    // 2) Windows PNG/JPEG/GIF: pure-CPU WIC decoder -> SoftwareImageType 32bppPBGRA (~0.2ms vs ~226ms Direct2D!)
    if (! img.isValid())
    {
        img = decodeWithWicToSoftwareArgb (bytes, sz);
        alreadySoftwareArgb = img.isValid();
    }
   #endif
    // 3) Cross-platform fallback
    if (! img.isValid())
    {
        img = decodeSkinImageData (bytes, sz);
        alreadySoftwareArgb = img.isValid();
    }

    if (img.isValid() && (img.getWidth() > kMaxWmpSingleImageDim || img.getHeight() > kMaxWmpSingleImageDim
                          || (uint64_t) img.getWidth() * (uint64_t) img.getHeight() > kMaxWmpSingleImagePixels))
    {
        img = {};
    }

    if (img.isValid() && ! alreadySoftwareArgb)
        img = ensureSoftwareArgb (img);

    std::lock_guard<std::mutex> lk (imageCacheMutex_);
    if (rawImageCache_.size() >= 192)
        rawImageCache_.clear();
    rawImageCache_[key] = img;
    if (img.isValid())
        imageSizeCache_[key] = { img.getWidth(), img.getHeight() };
    return img;
}

juce::Image WmpSkin::getProcessedImage (const juce::String& name,
                                        const juce::String& transparencyColorStr,
                                        const juce::String& clippingImageName,
                                        const juce::String& clippingColorStr) const
{
    if (name.trim().isEmpty())
        return {};

    const std::string normName = normalizeKey (name);
    const std::string normClip = clippingImageName.trim().isNotEmpty() ? normalizeKey (clippingImageName) : std::string();

    const bool autoTrans = transparencyColorStr.trim().equalsIgnoreCase ("auto");
    const bool autoClip  = clippingColorStr.trim().equalsIgnoreCase ("auto");

    juce::Colour transCol, clipCol;
    bool hasTransCol = parseWmpColor (transparencyColorStr, transCol);
    bool hasClipCol  = parseWmpColor (clippingColorStr, clipCol);
    const bool hasClipImg  = ! normClip.empty();

    if (! hasTransCol && ! autoTrans && ! hasClipCol && ! autoClip && ! hasClipImg)
        return getRawImage (name);

    const std::string cacheKey = normName + "|"
        + (autoTrans ? std::string ("auto") : (hasTransCol ? transCol.toDisplayString (false).toStdString() : std::string())) + "|"
        + normClip + "|"
        + (autoClip  ? std::string ("auto") : (hasClipCol  ? clipCol.toDisplayString (false).toStdString()  : std::string()));

    {
        std::lock_guard<std::mutex> lk (imageCacheMutex_);
        auto it = processedImageCache_.find (cacheKey);
        if (it != processedImageCache_.end())
            return it->second;
    }

    juce::Image raw = getRawImage (name);
    if (! raw.isValid())
        return {};

    juce::Image clipImg = hasClipImg ? getRawImage (clippingImageName) : juce::Image();

    // WMP "Auto" color-key: sample pixel (0, 0) of the target/clipping bitmap
    if (autoTrans && raw.getWidth() > 0 && raw.getHeight() > 0)
    {
        const auto p00 = raw.getPixelAt (0, 0);
        if (p00.getAlpha() > 0)
        {
            transCol    = p00.withAlpha ((uint8_t) 255);
            hasTransCol = true;
        }
    }
    if (autoClip)
    {
        const auto& src = clipImg.isValid() ? clipImg : raw;
        if (src.getWidth() > 0 && src.getHeight() > 0)
        {
            const auto p00 = src.getPixelAt (0, 0);
            if (p00.getAlpha() > 0)
            {
                clipCol    = p00.withAlpha ((uint8_t) 255);
                hasClipCol = true;
            }
        }
    }

    if (! hasTransCol && ! hasClipCol && ! clipImg.isValid())
    {
        std::lock_guard<std::mutex> lk (imageCacheMutex_);
        processedImageCache_[cacheKey] = raw;
        return raw;
    }

    juce::Image out = raw.createCopy();
    const bool isJpeg = normName.size() >= 4
        && (normName.compare (normName.size() - 4, 4, ".jpg") == 0
            || (normName.size() >= 5 && normName.compare (normName.size() - 5, 5, ".jpeg") == 0));
    const int tol = isJpeg ? 6 : 0;

    applyColorKeyAndClipMask (out, hasTransCol, transCol, hasClipCol, clipCol, clipImg, tol);

    std::lock_guard<std::mutex> lk (imageCacheMutex_);
    if (processedImageCache_.size() >= 192)
        processedImageCache_.clear();
    processedImageCache_[cacheKey] = out;
    return out;
}

std::shared_ptr<const WmpAnimatedImage> WmpSkin::getAnimatedImage (const juce::String& name,
                                                                   const juce::String& transparencyColorStr,
                                                                   const juce::String& clippingImageName,
                                                                   const juce::String& clippingColorStr) const
{
    const auto trimmed = name.trim();
    if (trimmed.isEmpty() || ! trimmed.endsWithIgnoreCase (".gif"))
        return {};

    const std::string normName = normalizeKey (trimmed);
    const std::string normClip = clippingImageName.trim().isNotEmpty() ? normalizeKey (clippingImageName) : std::string();

    const bool autoTrans = transparencyColorStr.trim().equalsIgnoreCase ("auto");
    const bool autoClip  = clippingColorStr.trim().equalsIgnoreCase ("auto");

    juce::Colour transCol, clipCol;
    bool hasTransCol = parseWmpColor (transparencyColorStr, transCol);
    bool hasClipCol  = parseWmpColor (clippingColorStr, clipCol);
    const bool hasClipImg = ! normClip.empty();

    const std::string cacheKey = normName + "|"
        + (autoTrans ? std::string ("auto") : (hasTransCol ? transCol.toDisplayString (false).toStdString() : std::string())) + "|"
        + normClip + "|"
        + (autoClip  ? std::string ("auto") : (hasClipCol  ? clipCol.toDisplayString (false).toStdString()  : std::string()));

    {
        std::lock_guard<std::mutex> lk (imageCacheMutex_);
        auto it = animatedImageCache_.find (cacheKey);
        if (it != animatedImageCache_.end())
            return it->second;
    }

    juce::MemoryBlock mb;
    std::shared_ptr<WmpAnimatedImage> anim;
    if (readEntryBytes (trimmed, mb))
        anim = decodeAnimatedGifToSoftwareArgb (static_cast<const uint8_t*> (mb.getData()), mb.getSize());

    if (anim != nullptr && anim->isAnimated())
    {
        juce::Image clipImg = hasClipImg ? getRawImage (clippingImageName) : juce::Image();
        const auto& f0 = anim->frames.front();
        if (autoTrans && f0.isValid() && f0.getWidth() > 0 && f0.getHeight() > 0)
        {
            const auto p00 = f0.getPixelAt (0, 0);
            if (p00.getAlpha() > 0) { transCol = p00.withAlpha ((uint8_t) 255); hasTransCol = true; }
        }
        if (autoClip)
        {
            const auto& src = clipImg.isValid() ? clipImg : f0;
            if (src.isValid() && src.getWidth() > 0 && src.getHeight() > 0)
            {
                const auto p00 = src.getPixelAt (0, 0);
                if (p00.getAlpha() > 0) { clipCol = p00.withAlpha ((uint8_t) 255); hasClipCol = true; }
            }
        }
        if (hasTransCol || hasClipCol || clipImg.isValid())
        {
            for (auto& fr : anim->frames)
                applyColorKeyAndClipMask (fr, hasTransCol, transCol, hasClipCol, clipCol, clipImg, 0);
        }
    }

    std::shared_ptr<const WmpAnimatedImage> result = anim;
    std::lock_guard<std::mutex> lk (imageCacheMutex_);
    if (animatedImageCache_.size() >= 48)
        animatedImageCache_.clear();
    animatedImageCache_[cacheKey] = result;
    return result;
}

juce::Image WmpSkin::getMappedButtonOverlay (const juce::String& stateSheetName,
                                             const juce::String& mappingImageName,
                                             juce::Colour mappingColor,
                                             const juce::String& transparencyColorStr) const
{
    if (stateSheetName.trim().isEmpty() || mappingImageName.trim().isEmpty())
        return {};

    const auto cleanTrans = transparencyColorStr.trim().toLowerCase();
    const std::string cacheKey = normalizeKey (stateSheetName) + "|"
                               + normalizeKey (mappingImageName) + "|"
                               + mappingColor.toDisplayString (false).toStdString() + "|"
                               + cleanTrans.toStdString();

    {
        std::lock_guard<std::mutex> lk (imageCacheMutex_);
        auto it = mappedOverlayCache_.find (cacheKey);
        if (it != mappedOverlayCache_.end())
            return it->second;
    }

    juce::Image sheet = (cleanTrans.isNotEmpty() && cleanTrans != "none")
                            ? getProcessedImage (stateSheetName, transparencyColorStr)
                            : getRawImage (stateSheetName);
    juce::Image mapIm = getRawImage (mappingImageName);
    if (! sheet.isValid() || ! mapIm.isValid())
        return {};

    const int w = juce::jmin (sheet.getWidth(), mapIm.getWidth());
    const int h = juce::jmin (sheet.getHeight(), mapIm.getHeight());
    juce::Image out (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());

    juce::Image::BitmapData srcData (sheet, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData mapData (mapIm, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData dstData (out, juce::Image::BitmapData::readWrite);

    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const auto mp = mapData.getPixelColour (x, y);
            if (mp.getAlpha() > 0 && colorsMatchExactOrNear (mp, mappingColor, 2))
                dstData.setPixelColour (x, y, srcData.getPixelColour (x, y));
        }
    }

    std::lock_guard<std::mutex> lk (imageCacheMutex_);
    if (mappedOverlayCache_.size() >= 192)
        mappedOverlayCache_.clear();
    mappedOverlayCache_[cacheKey] = out;
    return out;
}

juce::Image WmpSkin::extractPreviewImage (const juce::File& wmzFile)
{
    auto skin = loadFromFile (wmzFile);
    if (skin == nullptr)
        return {};

    auto trimTransparent = [] (const juce::Image& src) -> juce::Image
    {
        if (! src.isValid())
            return {};
        const int w = src.getWidth();
        const int h = src.getHeight();
        int minX = w, minY = h, maxX = -1, maxY = -1;
        juce::Image::BitmapData bd (src, juce::Image::BitmapData::readOnly);
        for (int y = 0; y < h; ++y)
        {
            for (int x = 0; x < w; ++x)
            {
                if (bd.getPixelColour (x, y).getAlpha() > 16)
                {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    if (y < minY) minY = y;
                    if (y > maxY) maxY = y;
                }
            }
        }
        if (maxX < minX || maxY < minY)
            return src;
        return src.getClippedImage ({ minX, minY, maxX - minX + 1, maxY - minY + 1 }).createCopy();
    };

    // 1) Prefer dedicated preview.png / preview.bmp if bundled (e.g. Alienware skins)
    for (const char* cand : { "preview.png", "preview.bmp", "preview.jpg", "preview.gif" })
        if (skin->hasEntry (cand))
            if (auto im = skin->getRawImage (cand); im.isValid())
                return trimTransparent (im);

    // 2) Otherwise scan first view/subview background image with color-key transparency
    if (skin->themeRoot != nullptr)
    {
        std::function<juce::Image (const WmpXmlNode&)> findBg = [&] (const WmpXmlNode& n) -> juce::Image
        {
            const auto bg = n.getAttr ("backgroundimage");
            if (bg.isNotEmpty())
            {
                auto im = skin->getProcessedImage (bg,
                                                   n.getAttr ("transparencycolor"),
                                                   n.getAttr ("clippingimage"),
                                                   n.getAttr ("clippingcolor"));
                if (im.isValid() && im.getWidth() >= 64 && im.getHeight() >= 48)
                    return trimTransparent (im);
            }
            for (const auto& ch : n.children)
                if (auto im = findBg (*ch); im.isValid())
                    return im;
            return {};
        };
        if (auto im = findBg (*skin->themeRoot); im.isValid())
            return im;
    }

    return {};
}

} // namespace y2k::winamp
