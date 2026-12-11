#include "source/standalone/ObsIntegrationService.h"

#include <array>
#include <cmath>
#include <cstring>
#include <vector>

#if JUCE_WINDOWS
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
#else
 #include <arpa/inet.h>
 #include <cerrno>
 #include <fcntl.h>
 #include <netinet/in.h>
 #include <sys/select.h>
 #include <sys/socket.h>
 #include <unistd.h>
#endif

namespace y2k::obs
{
namespace
{
#if JUCE_WINDOWS
    using NativeSocket = SOCKET;
    constexpr NativeSocket kInvalidSock = INVALID_SOCKET;

    void closeNativeSocket (NativeSocket s) noexcept
    {
        if (s != kInvalidSock)
            ::closesocket (s);
    }

    void setSocketNonBlocking (NativeSocket s) noexcept
    {
        u_long mode = 1;
        ::ioctlsocket (s, FIONBIO, &mode);
    }

    bool isWouldBlockError() noexcept
    {
        const int err = ::WSAGetLastError();
        return err == WSAEWOULDBLOCK || err == WSAEINTR;
    }
#else
    using NativeSocket = int;
    constexpr NativeSocket kInvalidSock = -1;

    void closeNativeSocket (NativeSocket s) noexcept
    {
        if (s != kInvalidSock)
            ::close (s);
    }

    void setSocketNonBlocking (NativeSocket s) noexcept
    {
        const int flags = ::fcntl (s, F_GETFL, 0);
        if (flags >= 0)
            ::fcntl (s, F_SETFL, flags | O_NONBLOCK);
    }

    bool isWouldBlockError() noexcept
    {
        return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR;
    }
#endif

    // 纯 C++17 RFC 3174 SHA-1（零外部加密库依赖，专供 RFC 6455 Sec-WebSocket-Accept 握手计算）
    std::array<uint8_t, 20> computeSha1 (const void* data, size_t len) noexcept
    {
        auto rotl32 = [] (uint32_t v, unsigned int bits) noexcept -> uint32_t
        {
            return (v << bits) | (v >> (32u - bits));
        };

        std::vector<uint8_t> msg;
        msg.reserve (len + 72);
        const auto* bytes = static_cast<const uint8_t*> (data);
        msg.insert (msg.end(), bytes, bytes + len);
        msg.push_back (0x80u);
        while ((msg.size() % 64u) != 56u)
            msg.push_back (0x00u);

        const uint64_t bitLen = static_cast<uint64_t> (len) * 8ull;
        for (int shift = 56; shift >= 0; shift -= 8)
            msg.push_back (static_cast<uint8_t> ((bitLen >> shift) & 0xFFu));

        uint32_t h0 = 0x67452301u;
        uint32_t h1 = 0xEFCDAB89u;
        uint32_t h2 = 0x98BADCFEu;
        uint32_t h3 = 0x10325476u;
        uint32_t h4 = 0xC3D2E1F0u;

        for (size_t chunk = 0; chunk < msg.size(); chunk += 64u)
        {
            uint32_t w[80];
            for (int i = 0; i < 16; ++i)
            {
                const size_t o = chunk + (size_t) i * 4u;
                w[i] = ((uint32_t) msg[o] << 24)
                     | ((uint32_t) msg[o + 1] << 16)
                     | ((uint32_t) msg[o + 2] << 8)
                     | ((uint32_t) msg[o + 3]);
            }
            for (int i = 16; i < 80; ++i)
                w[i] = rotl32 (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1u);

            uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
            for (int i = 0; i < 80; ++i)
            {
                uint32_t f = 0, k = 0;
                if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
                else if (i < 40) { f = b ^ c ^ d;            k = 0x6ED9EBA1u; }
                else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
                else             { f = b ^ c ^ d;            k = 0xCA62C1D6u; }

                const uint32_t temp = rotl32 (a, 5u) + f + e + k + w[i];
                e = d;
                d = c;
                c = rotl32 (b, 30u);
                b = a;
                a = temp;
            }
            h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
        }

        std::array<uint8_t, 20> out {};
        const uint32_t hs[5] = { h0, h1, h2, h3, h4 };
        for (int i = 0; i < 5; ++i)
        {
            out[(size_t) i * 4u + 0u] = static_cast<uint8_t> ((hs[i] >> 24) & 0xFFu);
            out[(size_t) i * 4u + 1u] = static_cast<uint8_t> ((hs[i] >> 16) & 0xFFu);
            out[(size_t) i * 4u + 2u] = static_cast<uint8_t> ((hs[i] >> 8)  & 0xFFu);
            out[(size_t) i * 4u + 3u] = static_cast<uint8_t> (hs[i]         & 0xFFu);
        }
        return out;
    }

    juce::String jsonEscape (const juce::String& s)
    {
        juce::String out;
        out.preallocateBytes ((size_t) s.getNumBytesAsUTF8() + 16u);
        for (auto ptr = s.getCharPointer(); ! ptr.isEmpty(); ++ptr)
        {
            const juce::juce_wchar ch = *ptr;
            switch (ch)
            {
                case '\"': out << "\\\""; break;
                case '\\': out << "\\\\"; break;
                case '\b': out << "\\b";  break;
                case '\f': out << "\\f";  break;
                case '\n': out << "\\n";  break;
                case '\r': out << "\\r";  break;
                case '\t': out << "\\t";  break;
                default:
                    if (ch < 0x20)
                        out << juce::String::formatted ("\\u%04x", (unsigned int) ch);
                    else
                        out << juce::String::charToString (ch);
                    break;
            }
        }
        return out;
    }

    std::vector<uint8_t> encodeWsServerFrame (uint8_t opcode, const void* payload, size_t len)
    {
        std::vector<uint8_t> frame;
        frame.reserve (len + 10u);
        frame.push_back (static_cast<uint8_t> (0x80u | (opcode & 0x0Fu))); // FIN=1
        if (len <= 125u)
        {
            frame.push_back (static_cast<uint8_t> (len));
        }
        else if (len <= 65535u)
        {
            frame.push_back (126u);
            frame.push_back (static_cast<uint8_t> ((len >> 8) & 0xFFu));
            frame.push_back (static_cast<uint8_t> (len & 0xFFu));
        }
        else
        {
            frame.push_back (127u);
            const uint64_t l64 = static_cast<uint64_t> (len);
            for (int shift = 56; shift >= 0; shift -= 8)
                frame.push_back (static_cast<uint8_t> ((l64 >> shift) & 0xFFu));
        }
        if (payload != nullptr && len > 0)
        {
            const auto* p = static_cast<const uint8_t*> (payload);
            frame.insert (frame.end(), p, p + len);
        }
        return frame;
    }

    bool sendAllNonBlockingBounded (NativeSocket s, const uint8_t* data, size_t len) noexcept
    {
        size_t sent = 0;
        int retries = 0;
        while (sent < len)
        {
            const int chunk = static_cast<int> (juce::jmin<size_t> (len - sent, 16384u));
           #if JUCE_WINDOWS
            const int n = ::send (s, reinterpret_cast<const char*> (data + sent), chunk, 0);
           #else
            const ssize_t n = ::send (s, data + sent, (size_t) chunk, MSG_NOSIGNAL);
           #endif
            if (n > 0)
            {
                sent += static_cast<size_t> (n);
                retries = 0;
            }
            else if (n < 0 && isWouldBlockError() && retries < 8)
            {
                ++retries;
                std::this_thread::sleep_for (std::chrono::milliseconds (1));
            }
            else
            {
                return false;
            }
        }
        return true;
    }

    struct WsClientState
    {
        NativeSocket         sock = kInvalidSock;
        bool                 upgraded = false;
        uint64_t             lastSentVersion = 0;
        int64_t              connectedAtMs = 0;
        std::vector<uint8_t> rxBuf;
    };

    bool tryExtractHttpHeader (const std::string& req, const char* headerNameLower, std::string& outVal)
    {
        std::string lower = req;
        for (auto& ch : lower)
            if (ch >= 'A' && ch <= 'Z')
                ch = static_cast<char> (ch - 'A' + 'a');

        const std::string needle = std::string ("\r\n") + headerNameLower + ":";
        size_t pos = lower.find (needle);
        if (pos == std::string::npos)
            return false;
        pos += needle.size();
        const size_t eol = req.find ("\r\n", pos);
        if (eol == std::string::npos)
            return false;
        size_t s = pos;
        while (s < eol && (req[s] == ' ' || req[s] == '\t'))
            ++s;
        size_t e = eol;
        while (e > s && (req[e - 1] == ' ' || req[e - 1] == '\t'))
            --e;
        outVal = req.substr (s, e - s);
        return ! outVal.empty();
    }

    std::atomic<uint64_t> gTempFileSeq { 0 };
} // namespace

juce::File getDefaultObsExportDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Y2Kmeter")
               .getChildFile ("obs_export");
}

bool writeAtomicUtf8File (const juce::File& targetFile, const juce::String& utf8Content)
{
    if (targetFile == juce::File())
        return false;

    const auto parent = targetFile.getParentDirectory();
    if (! parent.exists() && ! parent.createDirectory())
        return false;

    const auto seq = gTempFileSeq.fetch_add (1u, std::memory_order_relaxed);
    const auto tmp = targetFile.getSiblingFile (
        targetFile.getFileName() + ".tmp." + juce::String (seq));

    bool wroteOk = false;
    {
        juce::FileOutputStream fos (tmp);
        if (fos.openedOk())
        {
            const auto* raw = utf8Content.toRawUTF8();
            const size_t n  = utf8Content.getNumBytesAsUTF8();
            wroteOk = (n == 0) || fos.write (raw, n);
            fos.flush();
        }
    }

    if (! wroteOk)
    {
        tmp.deleteFile();
        return false;
    }

    if (! tmp.replaceFileIn (targetFile))
    {
        tmp.deleteFile();
        return false;
    }
    return true;
}

juce::String formatNowPlayingText (const ObsBroadcastSnapshot& snap)
{
    const auto title  = snap.title.trim();
    const auto artist = snap.artist.trim();
    if (title.isEmpty() && artist.isEmpty())
        return {};
    if (artist.isNotEmpty() && title.isNotEmpty())
        return artist + " - " + title;
    return title.isNotEmpty() ? title : artist;
}

juce::String formatCurrentPresetText (const ObsBroadcastSnapshot& snap)
{
    const auto preset = snap.presetName.trim();
    const auto wsId   = snap.workshopId.retainCharacters ("0123456789").substring (0, 16);
    if (preset.isNotEmpty() && wsId.isNotEmpty())
        return preset + " | WS #" + wsId;
    if (wsId.isNotEmpty())
        return "WS #" + wsId;
    return preset;
}

juce::String buildSnapshotJson (const ObsBroadcastSnapshot& snap)
{
    const double safeBpm = (std::isfinite (snap.bpm) && snap.bpm > 0.0 && snap.bpm < 999.0) ? snap.bpm : 0.0;
    const int64_t ts = (snap.timestampMs > 0) ? snap.timestampMs : juce::Time::currentTimeMillis();

    juce::String j;
    j.preallocateBytes (320);
    j << "{\"type\":\"snapshot\""
      << ",\"playing\":"     << (snap.playing ? "true" : "false")
      << ",\"title\":\""     << jsonEscape (snap.title)      << "\""
      << ",\"artist\":\""    << jsonEscape (snap.artist)     << "\""
      << ",\"sourceApp\":\"" << jsonEscape (snap.sourceApp)  << "\""
      << ",\"bpm\":"         << juce::String (safeBpm, 1)
      << ",\"key\":\""       << jsonEscape (snap.key)        << "\""
      << ",\"bar\":\""       << jsonEscape (snap.bar)        << "\""
      << ",\"presetName\":\"" << jsonEscape (snap.presetName) << "\""
      << ",\"workshopId\":\"" << jsonEscape (snap.workshopId.retainCharacters ("0123456789").substring (0, 16)) << "\""
      << ",\"obsMode\":"     << (snap.obsMode ? "true" : "false")
      << ",\"ts\":"          << juce::String (ts)
      << "}";
    return j;
}

juce::String computeWebSocketAcceptKey (const juce::String& clientKey)
{
    const std::string combined = clientKey.trim().toStdString() + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    const auto digest = computeSha1 (combined.data(), combined.size());
    return juce::Base64::toBase64 (digest.data(), digest.size());
}

int clampObsWebSocketPort (int port, bool allowEphemeralZero) noexcept
{
    if (allowEphemeralZero && port == 0)
        return 0;
    return juce::jlimit (1024, 65535, port);
}

ObsIntegrationService::ObsIntegrationService()
{
    exportDir_  = getDefaultObsExportDirectory();
    latestJson_ = buildSnapshotJson (latestSnap_);
    jsonVersion_ = 1u;
}

ObsIntegrationService::~ObsIntegrationService()
{
    stop();
}

void ObsIntegrationService::setExportDirectory (const juce::File& dir)
{
    std::lock_guard<std::mutex> lk (stateMutex_);
    exportDir_ = (dir != juce::File()) ? dir : getDefaultObsExportDirectory();
    hasWrittenNowPlaying_ = false;
    hasWrittenPreset_     = false;
}

juce::File ObsIntegrationService::getExportDirectory() const
{
    std::lock_guard<std::mutex> lk (stateMutex_);
    return exportDir_;
}

juce::File ObsIntegrationService::getNowPlayingFile() const
{
    return getExportDirectory().getChildFile ("now_playing.txt");
}

juce::File ObsIntegrationService::getCurrentPresetFile() const
{
    return getExportDirectory().getChildFile ("current_preset.txt");
}

void ObsIntegrationService::setLocalExportEnabled (bool enabled)
{
    const bool prev = localExportEnabled_.exchange (enabled, std::memory_order_acq_rel);
    if (enabled && ! prev)
    {
        ObsBroadcastSnapshot snapCopy;
        {
            std::lock_guard<std::mutex> lk (stateMutex_);
            snapCopy = latestSnap_;
        }
        writeLocalFilesIfChanged (snapCopy, /*forceWrite=*/true);
    }
}

juce::String ObsIntegrationService::getWebSocketUrl() const
{
    const int p = isWebSocketRunning() ? boundPort_.load (std::memory_order_acquire)
                                       : configuredPort_.load (std::memory_order_acquire);
    return "ws://127.0.0.1:" + juce::String (p > 0 ? p : kDefaultObsWebSocketPort);
}

bool ObsIntegrationService::setWebSocketEnabled (bool enabled, int port, bool allowEphemeralZero)
{
    const int clampedPort = clampObsWebSocketPort (port, allowEphemeralZero);
    configuredPort_.store (clampedPort, std::memory_order_release);

    if (! enabled)
    {
        wsStopRequested_.store (true, std::memory_order_release);
        if (wsThread_.joinable())
            wsThread_.join();
        wsRunning_.store (false, std::memory_order_release);
        boundPort_.store (0, std::memory_order_release);
        connectedClients_.store (0, std::memory_order_release);
        return true;
    }

    if (wsRunning_.load (std::memory_order_acquire))
    {
        if (clampedPort != 0 && boundPort_.load (std::memory_order_acquire) == clampedPort)
            return true;
        // 端口变化：平滑重启监听套接字
        wsStopRequested_.store (true, std::memory_order_release);
        if (wsThread_.joinable())
            wsThread_.join();
        wsRunning_.store (false, std::memory_order_release);
    }

   #if JUCE_WINDOWS
    if (! wsaStarted_)
    {
        WSADATA wd {};
        if (::WSAStartup (MAKEWORD (2, 2), &wd) != 0)
            return false;
        wsaStarted_ = true;
    }
   #endif

    NativeSocket listenSock = ::socket (AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == kInvalidSock)
        return false;

   #if ! JUCE_WINDOWS
    int reuse = 1;
    ::setsockopt (listenSock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof (reuse));
   #else
    int excl = 1;
    ::setsockopt (listenSock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*> (&excl), sizeof (excl));
   #endif

    sockaddr_in addr {};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK); // 铁律：严格仅绑定 127.0.0.1，绝不暴露 0.0.0.0
    addr.sin_port        = htons (static_cast<uint16_t> (clampedPort));

    if (::bind (listenSock, reinterpret_cast<const sockaddr*> (&addr), sizeof (addr)) != 0
        || ::listen (listenSock, 8) != 0)
    {
        closeNativeSocket (listenSock);
        return false;
    }

    sockaddr_in boundAddr {};
   #if JUCE_WINDOWS
    int boundLen = sizeof (boundAddr);
   #else
    socklen_t boundLen = sizeof (boundAddr);
   #endif
    int actualPort = clampedPort;
    if (::getsockname (listenSock, reinterpret_cast<sockaddr*> (&boundAddr), &boundLen) == 0)
        actualPort = (int) ntohs (boundAddr.sin_port);

    setSocketNonBlocking (listenSock);

    wsStopRequested_.store (false, std::memory_order_release);
    boundPort_.store (actualPort, std::memory_order_release);
    connectedClients_.store (0, std::memory_order_release);
    wsRunning_.store (true, std::memory_order_release);

    const intptr_t sockRaw = static_cast<intptr_t> (listenSock);
    wsThread_ = std::thread ([this, sockRaw]() { wsServerLoop (sockRaw); });
    return true;
}

void ObsIntegrationService::updateSnapshot (const ObsBroadcastSnapshot& snap)
{
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk (stateMutex_);
        if (! latestSnap_.contentEquals (snap))
        {
            latestSnap_ = snap;
            if (latestSnap_.timestampMs <= 0)
                latestSnap_.timestampMs = juce::Time::currentTimeMillis();
            latestJson_ = buildSnapshotJson (latestSnap_);
            ++jsonVersion_;
            changed = true;
        }
    }

    if (changed && localExportEnabled_.load (std::memory_order_acquire))
        writeLocalFilesIfChanged (snap, /*forceWrite=*/false);
}

void ObsIntegrationService::writeLocalFilesIfChanged (const ObsBroadcastSnapshot& snap, bool forceWrite)
{
    const auto npText     = formatNowPlayingText (snap);
    const auto presetText = formatCurrentPresetText (snap);

    juce::File npFile, presetFile;
    bool writeNp = false;
    bool writePr = false;
    {
        std::lock_guard<std::mutex> lk (stateMutex_);
        npFile     = exportDir_.getChildFile ("now_playing.txt");
        presetFile = exportDir_.getChildFile ("current_preset.txt");

        if (forceWrite || ! hasWrittenNowPlaying_ || npText != lastNowPlayingTxt_)
            writeNp = true;
        if (forceWrite || ! hasWrittenPreset_ || presetText != lastPresetTxt_)
            writePr = true;
    }

    if (writeNp && writeAtomicUtf8File (npFile, npText))
    {
        std::lock_guard<std::mutex> lk (stateMutex_);
        lastNowPlayingTxt_    = npText;
        hasWrittenNowPlaying_ = true;
    }
    if (writePr && writeAtomicUtf8File (presetFile, presetText))
    {
        std::lock_guard<std::mutex> lk (stateMutex_);
        lastPresetTxt_    = presetText;
        hasWrittenPreset_ = true;
    }
}

void ObsIntegrationService::stop()
{
    wsStopRequested_.store (true, std::memory_order_release);
    if (wsThread_.joinable())
        wsThread_.join();
    wsRunning_.store (false, std::memory_order_release);
    boundPort_.store (0, std::memory_order_release);
    connectedClients_.store (0, std::memory_order_release);
   #if JUCE_WINDOWS
    if (wsaStarted_)
    {
        ::WSACleanup();
        wsaStarted_ = false;
    }
   #endif
}

void ObsIntegrationService::wsServerLoop (intptr_t listenSocketRaw)
{
    NativeSocket listenSock = static_cast<NativeSocket> (listenSocketRaw);
    std::vector<WsClientState> clients;
    clients.reserve (kMaxObsWebSocketClients);

    auto syncClientCount = [&]()
    {
        int upgradedCount = 0;
        for (const auto& c : clients)
            if (c.upgraded)
                ++upgradedCount;
        connectedClients_.store (upgradedCount, std::memory_order_release);
    };

    auto removeClientAt = [&] (size_t idx)
    {
        closeNativeSocket (clients[idx].sock);
        clients.erase (clients.begin() + (ptrdiff_t) idx);
        syncClientCount();
    };

    while (! wsStopRequested_.load (std::memory_order_acquire))
    {
        fd_set readSet;
        FD_ZERO (&readSet);
        FD_SET (listenSock, &readSet);
       #if ! JUCE_WINDOWS
        int maxFd = listenSock;
       #endif
        for (const auto& c : clients)
        {
            FD_SET (c.sock, &readSet);
           #if ! JUCE_WINDOWS
            if (c.sock > maxFd) maxFd = c.sock;
           #endif
        }

        timeval tv {};
        tv.tv_sec  = 0;
        tv.tv_usec = 25000; // 25ms 轮询上限，保证 stop()/join() < 50ms 退出

       #if JUCE_WINDOWS
        const int ready = ::select (0, &readSet, nullptr, nullptr, &tv);
       #else
        const int ready = ::select (maxFd + 1, &readSet, nullptr, nullptr, &tv);
       #endif

        if (wsStopRequested_.load (std::memory_order_acquire))
            break;

        // 1) 接受新连接（严格客户端上限 <= kMaxObsWebSocketClients）
        if (ready > 0 && FD_ISSET (listenSock, &readSet))
        {
            for (int acceptStep = 0; acceptStep < 4; ++acceptStep)
            {
                sockaddr_in peerAddr {};
               #if JUCE_WINDOWS
                int peerLen = sizeof (peerAddr);
               #else
                socklen_t peerLen = sizeof (peerAddr);
               #endif
                NativeSocket cli = ::accept (listenSock, reinterpret_cast<sockaddr*> (&peerAddr), &peerLen);
                if (cli == kInvalidSock)
                    break;

                // 二次防线：仅允许 loopback 来源，且严格执行最大连接数上限
                const uint32_t peerIpHost = ntohl (peerAddr.sin_addr.s_addr);
                if (peerIpHost != INADDR_LOOPBACK || (int) clients.size() >= kMaxObsWebSocketClients)
                {
                    static constexpr char k503[] = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\n\r\n";
                    setSocketNonBlocking (cli);
                    sendAllNonBlockingBounded (cli, reinterpret_cast<const uint8_t*> (k503), sizeof (k503) - 1u);
                    closeNativeSocket (cli);
                    continue;
                }

                setSocketNonBlocking (cli);
                WsClientState st;
                st.sock          = cli;
                st.connectedAtMs = juce::Time::currentTimeMillis();
                clients.push_back (std::move (st));
            }
        }

        // 读取最新 JSON 快照（供新握手成功客户端及增量广播）
        std::string curJsonUtf8;
        uint64_t    curVersion = 0;
        {
            std::lock_guard<std::mutex> lk (stateMutex_);
            curJsonUtf8 = latestJson_.toStdString();
            curVersion  = jsonVersion_;
        }

        const int64_t nowMs = juce::Time::currentTimeMillis();

        // 2) 处理已有客户端读事件（握手、Ping/Pong、Close；严格只读忽略客户端业务数据）
        for (size_t i = clients.size(); i > 0; --i)
        {
            const size_t idx = i - 1u;
            auto& cli = clients[idx];

            if (! cli.upgraded && (nowMs - cli.connectedAtMs) > 2500)
            {
                removeClientAt (idx);
                continue;
            }

            if (ready > 0 && FD_ISSET (cli.sock, &readSet))
            {
                uint8_t tmp[1024];
               #if JUCE_WINDOWS
                const int n = ::recv (cli.sock, reinterpret_cast<char*> (tmp), (int) sizeof (tmp), 0);
               #else
                const ssize_t n = ::recv (cli.sock, tmp, sizeof (tmp), 0);
               #endif
                if (n == 0 || (n < 0 && ! isWouldBlockError()))
                {
                    removeClientAt (idx);
                    continue;
                }
                if (n > 0)
                {
                    if (cli.rxBuf.size() + (size_t) n > 8192u)
                    {
                        removeClientAt (idx);
                        continue;
                    }
                    cli.rxBuf.insert (cli.rxBuf.end(), tmp, tmp + n);
                }
            }

            if (! cli.upgraded)
            {
                const std::string req (reinterpret_cast<const char*> (cli.rxBuf.data()), cli.rxBuf.size());
                const size_t hdrEnd = req.find ("\r\n\r\n");
                if (hdrEnd != std::string::npos)
                {
                    std::string wsKey;
                    std::string upgradeHdr;
                    const bool validUpgrade = req.rfind ("GET ", 0) == 0
                                           && tryExtractHttpHeader (req.substr (0, hdrEnd + 2u), "sec-websocket-key", wsKey)
                                           && tryExtractHttpHeader (req.substr (0, hdrEnd + 2u), "upgrade", upgradeHdr)
                                           && juce::String (upgradeHdr).equalsIgnoreCase ("websocket");
                    if (! validUpgrade)
                    {
                        static constexpr char k400[] = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\n";
                        sendAllNonBlockingBounded (cli.sock, reinterpret_cast<const uint8_t*> (k400), sizeof (k400) - 1u);
                        removeClientAt (idx);
                        continue;
                    }

                    const auto acceptKey = computeWebSocketAcceptKey (juce::String (wsKey)).toStdString();
                    const std::string resp =
                        "HTTP/1.1 101 Switching Protocols\r\n"
                        "Upgrade: websocket\r\n"
                        "Connection: Upgrade\r\n"
                        "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";

                    if (! sendAllNonBlockingBounded (cli.sock, reinterpret_cast<const uint8_t*> (resp.data()), resp.size()))
                    {
                        removeClientAt (idx);
                        continue;
                    }

                    cli.rxBuf.erase (cli.rxBuf.begin(), cli.rxBuf.begin() + (ptrdiff_t) (hdrEnd + 4u));
                    cli.upgraded = true;
                    syncClientCount();

                    // 握手完成后立即推送初始 JSON 快照帧
                    const auto frame = encodeWsServerFrame (0x01u, curJsonUtf8.data(), curJsonUtf8.size());
                    if (! sendAllNonBlockingBounded (cli.sock, frame.data(), frame.size()))
                    {
                        removeClientAt (idx);
                        continue;
                    }
                    cli.lastSentVersion = curVersion;
                }
            }
            else
            {
                // 解析客户端控制帧（Ping -> Pong；Close -> Close & 断开；其余文本/二进制严格只读忽略）
                bool closed = false;
                while (cli.rxBuf.size() >= 2u)
                {
                    const uint8_t b0 = cli.rxBuf[0];
                    const uint8_t b1 = cli.rxBuf[1];
                    const uint8_t opcode = b0 & 0x0Fu;
                    const bool masked    = (b1 & 0x80u) != 0u;
                    uint64_t plen        = b1 & 0x7Fu;
                    size_t   hdrSz       = 2u;

                    if (plen == 126u)
                    {
                        if (cli.rxBuf.size() < 4u) break;
                        plen  = ((uint64_t) cli.rxBuf[2] << 8) | (uint64_t) cli.rxBuf[3];
                        hdrSz = 4u;
                    }
                    else if (plen == 127u)
                    {
                        // 仅支持只读轻量控制帧，拒绝超大帧防止 DoS
                        closed = true;
                        break;
                    }

                    const size_t maskOff = hdrSz;
                    if (masked) hdrSz += 4u;
                    if (plen > 4096u) { closed = true; break; }
                    if (cli.rxBuf.size() < hdrSz + (size_t) plen) break;

                    std::vector<uint8_t> payload ((size_t) plen);
                    for (size_t p = 0; p < (size_t) plen; ++p)
                    {
                        uint8_t byte = cli.rxBuf[hdrSz + p];
                        if (masked)
                            byte ^= cli.rxBuf[maskOff + (p & 3u)];
                        payload[p] = byte;
                    }
                    cli.rxBuf.erase (cli.rxBuf.begin(), cli.rxBuf.begin() + (ptrdiff_t) (hdrSz + (size_t) plen));

                    if (opcode == 0x08u) // Close
                    {
                        const auto closeFrame = encodeWsServerFrame (0x08u, nullptr, 0);
                        sendAllNonBlockingBounded (cli.sock, closeFrame.data(), closeFrame.size());
                        closed = true;
                        break;
                    }
                    if (opcode == 0x09u && payload.size() <= 125u) // Ping -> Pong
                    {
                        const auto pongFrame = encodeWsServerFrame (0x0Au, payload.data(), payload.size());
                        if (! sendAllNonBlockingBounded (cli.sock, pongFrame.data(), pongFrame.size()))
                        {
                            closed = true;
                            break;
                        }
                    }
                    // opcode 0x01 / 0x02 / 0x0A 等：严格只读，安全丢弃
                }
                if (closed)
                {
                    removeClientAt (idx);
                    continue;
                }

                // 3) 若状态版本已递增，向已握手客户端推送最新 JSON 帧
                if (cli.lastSentVersion != curVersion)
                {
                    const auto frame = encodeWsServerFrame (0x01u, curJsonUtf8.data(), curJsonUtf8.size());
                    if (! sendAllNonBlockingBounded (cli.sock, frame.data(), frame.size()))
                    {
                        removeClientAt (idx);
                        continue;
                    }
                    cli.lastSentVersion = curVersion;
                }
            }
        }
    }

    // 优雅关闭全部客户端与监听套接字
    const auto closeFrame = encodeWsServerFrame (0x08u, nullptr, 0);
    for (auto& cli : clients)
    {
        if (cli.upgraded)
            sendAllNonBlockingBounded (cli.sock, closeFrame.data(), closeFrame.size());
        closeNativeSocket (cli.sock);
    }
    clients.clear();
    connectedClients_.store (0, std::memory_order_release);
    closeNativeSocket (listenSock);
    wsRunning_.store (false, std::memory_order_release);
}

} // namespace y2k::obs
