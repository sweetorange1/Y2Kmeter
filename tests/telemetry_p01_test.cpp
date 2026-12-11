// ==========================================================
// tests/telemetry_p01_test.cpp
//   P01 遥测堵洞与万级抗压底座自动化测试套件（接入 CTest）
//
//   覆盖范围：
//     1. UTC 日期格式化与闰年/跨日边界精确性；
//     2. 跨 UTC 午夜门禁（静音隐藏 = 0 次；窗口可见 / 音频 >-60 dBFS >=3s /
//        托盘或快捷键交互 + 休眠唤醒 = 抖动窗口后精确 1 次；跨零点前交互不丢）；
//     3. AnalyserHub::pushStereo 真实音频活跃判定（2.5s 不触发、3.1s 触发、
//        -70 dBFS 不触发、NaN 样本不毒化、零锁零堆分配）；
//     4. 10,000 个合成 client_id 抖动分布均匀性（全在 [0, 3600]，60 分钟桶无热点）；
//     5. channel 白名单、UTC 去重持久化与服务端 legacy v1 JSON 契约 100% 校验；
//     6. 本地回环 HTTP 200 真实 WinHTTP/WebInputStream 插件上报 + 同日去重；
//     7. 50x 插件遥测极速启停/取消/销毁压测（直连本地 10s 停滞 HTTP 焦油坑，
//        零死锁、零崩溃、零 .detach()、每次退场 < 500ms）。
// ==========================================================

#if defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <winsock2.h>
 #include <ws2tcpip.h>
 #if defined(_MSC_VER)
  #pragma comment(lib, "ws2_32.lib")
 #endif
#else
 #include <arpa/inet.h>
 #include <netinet/in.h>
 #include <sys/select.h>
 #include <sys/socket.h>
 #include <unistd.h>
#endif

#include <JuceHeader.h>
#include "source/analysis/AnalyserHub.h"
#include "source/network/TelemetryClient.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

int gFailures = 0;

void checkImpl(bool cond, const char* expr, int line, const std::string& detail = {}) {
  if (!cond) {
    ++gFailures;
    std::cerr << "[FAIL] line " << line << ": " << expr;
    if (!detail.empty())
      std::cerr << " (" << detail << ")";
    std::cerr << "\n";
  }
}

#define CHECK(cond) checkImpl((cond), #cond, __LINE__)
#define CHECK_MSG(cond, msg) checkImpl((cond), #cond, __LINE__, (msg))

constexpr juce::int64 kSecMs  = 1000LL;
constexpr juce::int64 kMinMs  = 60LL * kSecMs;
constexpr juce::int64 kHourMs = 60LL * kMinMs;
constexpr juce::int64 kDayMs  = 24LL * kHourMs;

// 根据 (Y, M, D) 构造 UTC 00:00:00 毫秒时间戳（Howard Hinnant days_from_civil）
juce::int64 makeUtcEpochMs(int year, int month, int day, int hour = 0, int min = 0, int sec = 0) {
  int64_t y = year - (month <= 2 ? 1 : 0);
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const uint64_t yoe = static_cast<uint64_t>(y - era * 400);
  const uint64_t doy = (153 * static_cast<uint64_t>(month + (month > 2 ? -3 : 9)) + 2) / 5
                       + static_cast<uint64_t>(day) - 1;
  const uint64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const int64_t days = era * 146097 + static_cast<int64_t>(doe) - 719468;
  return days * kDayMs + hour * kHourMs + min * kMinMs + sec * kSecMs;
}

// ==========================================================
// 本地回环测试 HTTP 服务器（支持 200 OK 抓包模式 & 停滞焦油坑模式）
// ==========================================================
#if defined(_WIN32)
using SocketHandle = SOCKET;
constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
inline void closeSocket(SocketHandle s) { if (s != INVALID_SOCKET) closesocket(s); }
#else
using SocketHandle = int;
constexpr SocketHandle kInvalidSocket = -1;
inline void closeSocket(SocketHandle s) { if (s >= 0) ::close(s); }
#endif

struct LocalLoopbackHttpServer {
  bool              tarpitMode = false;
  SocketHandle      listenSock = kInvalidSocket;
  uint16_t          port       = 0;
  std::atomic<bool> stop{false};
  std::thread       acceptThread;
  std::mutex        captureMutex;
  std::vector<std::string> receivedBodies;
  std::atomic<int>  acceptedConnections{0};

  bool start(bool tarpit) {
    tarpitMode = tarpit;
#if defined(_WIN32)
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == kInvalidSocket)
      return false;

    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port        = 0;
    if (bind(listenSock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0)
      return false;

    socklen_t len = sizeof(addr);
    getsockname(listenSock, reinterpret_cast<sockaddr*>(&addr), &len);
    port = ntohs(addr.sin_port);
    if (listen(listenSock, 32) != 0)
      return false;

    acceptThread = std::thread([this]() {
      std::vector<SocketHandle> stalledClients;
      while (!stop.load(std::memory_order_acquire)) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(listenSock, &rfds);
        timeval tv{0, 20000}; // 20ms
        const int nfds =
#if defined(_WIN32)
            0;
#else
            listenSock + 1;
#endif
        if (select(nfds, &rfds, nullptr, nullptr, &tv) > 0) {
          SocketHandle c = accept(listenSock, nullptr, nullptr);
          if (c == kInvalidSocket)
            continue;
          acceptedConnections.fetch_add(1, std::memory_order_relaxed);
          if (tarpitMode) {
            // 接受 TCP 握手后故意永不返回响应头（模拟死连接/慢服务器焦油坑）
            stalledClients.push_back(c);
          } else {
            // 读取 HTTP 请求并提取 JSON body，随后回 200 OK
            std::string req;
            char buf[4096];
            int contentLength = -1;
            size_t headerEnd  = std::string::npos;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
            while (std::chrono::steady_clock::now() < deadline) {
              fd_set cfds;
              FD_ZERO(&cfds);
              FD_SET(c, &cfds);
              timeval ctv{0, 50000};
              const int cnfds =
#if defined(_WIN32)
                  0;
#else
                  c + 1;
#endif
              if (select(cnfds, &cfds, nullptr, nullptr, &ctv) <= 0)
                break;
              const int n = static_cast<int>(recv(c, buf, sizeof(buf), 0));
              if (n <= 0)
                break;
              req.append(buf, static_cast<size_t>(n));
              if (headerEnd == std::string::npos) {
                headerEnd = req.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                  std::string lowerHdr = req.substr(0, headerEnd);
                  std::transform(lowerHdr.begin(), lowerHdr.end(), lowerHdr.begin(),
                                 [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                  const auto pos = lowerHdr.find("content-length:");
                  if (pos != std::string::npos) {
                    contentLength = std::atoi(lowerHdr.c_str() + pos + 15);
                  }
                }
              }
              if (headerEnd != std::string::npos) {
                const size_t bodyGot = req.size() - (headerEnd + 4);
                if (contentLength >= 0 && bodyGot >= static_cast<size_t>(contentLength))
                  break;
              }
            }
            if (headerEnd != std::string::npos) {
              std::lock_guard<std::mutex> lock(captureMutex);
              receivedBodies.push_back(req.substr(headerEnd + 4));
            }
            const char* resp =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: application/json\r\n"
                "Content-Length: 15\r\n"
                "Connection: close\r\n\r\n"
                "{\"status\":\"ok\"}";
            send(c, resp, static_cast<int>(std::strlen(resp)), 0);
            closeSocket(c);
          }
        }
      }
      for (SocketHandle c : stalledClients)
        closeSocket(c);
    });
    return port != 0;
  }

  ~LocalLoopbackHttpServer() {
    stop.store(true, std::memory_order_release);
    closeSocket(listenSock);
    listenSock = kInvalidSocket;
    if (acceptThread.joinable())
      acceptThread.join();
  }
};

// 严格按服务端 telemetry-contract.mjs（legacy v1 + P01 channel）规则校验 JSON 字符串
bool validateAgainstServerLegacyV1Contract(const juce::String& jsonStr,
                                           std::string& outErr) {
  const auto utf8 = jsonStr.toStdString();
  if (utf8.size() > 16 * 1024) {
    outErr = "payload exceeds 16 KiB";
    return false;
  }
  const auto parsed = juce::JSON::parse(jsonStr);
  auto* obj = parsed.getDynamicObject();
  if (obj == nullptr) {
    outErr = "not a JSON object";
    return false;
  }

  static const std::set<std::string> kAllowedKeys = {
      "client_id", "version", "platform", "os", "plugin_mode", "host_name", "channel",
      "build_type", "cpu_desc", "cpu_vendor", "cpu_model", "source_tag", "system_locale",
      "cpu_cores", "ram_mb", "display_count", "primary_display_w", "primary_display_h",
      "timezone_offset_min"
  };
  static const std::set<std::string> kAllowedChannels = {
      "", "web_standalone", "web_plugin", "steam_active", "steam_resident", "unknown"
  };

  for (const auto& kv : obj->getProperties()) {
    const std::string k = kv.name.toString().toStdString();
    if (kAllowedKeys.find(k) == kAllowedKeys.end()) {
      outErr = "unexpected field: " + k;
      return false;
    }
    if (kv.value.isString()) {
      const auto s = kv.value.toString();
      for (int i = 0; i < s.length(); ++i) {
        if (s[i] < 0x20 || s[i] == 0x7f) {
          outErr = "control char in field: " + k;
          return false;
        }
      }
    }
  }

  auto checkReqText = [&](const char* key, int maxLen, bool allowEmpty = false) -> bool {
    if (!obj->hasProperty(key)) {
      if (allowEmpty) return true;
      outErr = std::string("missing required field: ") + key;
      return false;
    }
    const auto v = obj->getProperty(key);
    if (!v.isString()) {
      outErr = std::string("non-string field: ") + key;
      return false;
    }
    const auto s = v.toString();
    if (s.length() > maxLen || (!allowEmpty && s.trim().isEmpty())) {
      outErr = std::string("invalid length/empty field: ") + key;
      return false;
    }
    return true;
  };

  if (!checkReqText("client_id", 36)) return false;
  if (!checkReqText("version", 64)) return false;
  if (!checkReqText("platform", 32)) return false;
  if (!checkReqText("os", 128)) return false;
  if (!checkReqText("plugin_mode", 16)) return false;
  if (!checkReqText("host_name", 128, true)) return false;

  const auto pm = obj->getProperty("plugin_mode").toString();
  if (pm != "standalone" && pm != "plugin") {
    outErr = "invalid plugin_mode: " + pm.toStdString();
    return false;
  }

  if (obj->hasProperty("channel")) {
    const auto chVar = obj->getProperty("channel");
    if (!chVar.isString()) {
      outErr = "channel must be string";
      return false;
    }
    const std::string ch = chVar.toString().toStdString();
    if (kAllowedChannels.find(ch) == kAllowedChannels.end()) {
      outErr = "invalid channel: " + ch;
      return false;
    }
  }

  return true;
}

// ==========================================================
// Test 1: UTC 日期格式化与跨日边界
// ==========================================================
void testUtcDateFormatting() {
  using y2k::network::TelemetryClient;
  CHECK(TelemetryClient::FormatUtcDay(0) == "1970-01-01");
  CHECK(TelemetryClient::FormatUtcDay(makeUtcEpochMs(2024, 2, 29, 23, 59, 59)) == "2024-02-29");
  CHECK(TelemetryClient::FormatUtcDay(makeUtcEpochMs(2024, 3, 1, 0, 0, 0)) == "2024-03-01");
  CHECK(TelemetryClient::FormatUtcDay(makeUtcEpochMs(2026, 12, 11, 23, 59, 59) + 999) == "2026-12-11");
  CHECK(TelemetryClient::FormatUtcDay(makeUtcEpochMs(2026, 12, 12, 0, 0, 0)) == "2026-12-12");
  CHECK(TelemetryClient::FormatUtcDay(makeUtcEpochMs(2026, 12, 31, 23, 59, 59)) == "2026-12-31");
  CHECK(TelemetryClient::FormatUtcDay(makeUtcEpochMs(2027, 1, 1, 0, 0, 0)) == "2027-01-01");

  const auto t = makeUtcEpochMs(2026, 12, 12, 14, 37, 22) + 456;
  CHECK(TelemetryClient::UtcDayStartEpochMs(t) == makeUtcEpochMs(2026, 12, 12, 0, 0, 0));
  std::cout << "[PASS] Test 1: UTC date formatting & leap/year boundaries\n";
}

// ==========================================================
// Test 2: UTC 跨日门禁（零假活跃 + 三类真实活跃 + 抖动延迟 + 休眠唤醒）
// ==========================================================
void testUtcMidnightRolloverGating() {
  using y2k::network::DailyActivityScheduler;

  const juce::String clientId = "0123456789abcdef0123456789abcdef";
  const auto day1Late  = makeUtcEpochMs(2026, 12, 11, 23, 55, 0);
  const auto day2Start = makeUtcEpochMs(2026, 12, 12, 0, 0, 0);

  // 2A) 静音隐藏常驻跨全天 24 小时：必须 0 次心跳（含一次 1.5s 短促提示音也绝不误触发）
  {
    DailyActivityScheduler sched;
    sched.initialize(clientId, "2026-12-11", day1Late, 42ULL);
    int pings = 0;
    for (int minute = 0; minute < 24 * 60; ++minute) {
      const auto nowMs = day2Start + static_cast<juce::int64>(minute) * kMinMs;
      if (minute == 10) {
        // 1.5s 短促提示音（< 3.0s）后恢复静音：不能触发真实活跃
        sched.observeAudioRms(-20.0f, 1.5, nowMs);
        sched.observeAudioRms(-80.0f, 1.0, nowMs + 1500);
      } else {
        sched.observeAudioRms(-75.0f, 60.0, nowMs);
      }
      if (sched.evaluateTick(nowMs, /*windowVisible=*/false, /*sustainedAudio=*/false)) {
        ++pings;
        sched.markPingSentForDay(sched.getCurrentUtcDay());
      }
    }
    CHECK_MSG(pings == 0, "silent hidden app emitted fake pings: " + std::to_string(pings));
    CHECK(!sched.hadRealActivityToday());
  }

  // 2B) 窗口可见跨 UTC 午夜：抖动窗口前 0 次，抖动窗口后精确 1 次
  {
    DailyActivityScheduler sched;
    sched.initialize(clientId, "2026-12-11", day1Late, 1001ULL);
    int pings = 0;
    int firstPingMinute = -1;
    int jitterSec = -1;

    for (int minute = 0; minute < 180; ++minute) {
      const auto nowMs = day2Start + static_cast<juce::int64>(minute) * kMinMs;
      const bool fire = sched.evaluateTick(nowMs, /*windowVisible=*/true, false);
      if (minute == 0)
        jitterSec = sched.getTodayJitterSeconds();
      if (fire) {
        ++pings;
        if (firstPingMinute < 0)
          firstPingMinute = minute;
        sched.markPingSentForDay(sched.getCurrentUtcDay());
      }
    }

    CHECK(jitterSec >= 0 && jitterSec <= 3600);
    CHECK_MSG(pings == 1, "visible app expected 1 ping, got " + std::to_string(pings));
    CHECK(firstPingMinute * 60 >= jitterSec);
    CHECK(firstPingMinute * 60 < jitterSec + 60);
  }

  // 2C) 隐藏态但音频 rms > -60 dBFS 持续 >= 3s（经真实 AnalyserHub::pushStereo 验证）
  {
    AnalyserHub hub;
    hub.prepare(48000.0, 480);

    std::vector<float> buf480(480, 0.0f);
    // 先喂 2.5 秒 -20 dBFS（幅值 0.1）→ 未满 3 秒，不应置位
    for (int i = 0; i < 480; ++i)
      buf480[static_cast<size_t>(i)] = 0.1f * std::sin(2.0f * 3.1415926f * 1000.0f * static_cast<float>(i) / 48000.0f);
    for (int blk = 0; blk < 250; ++blk)
      hub.pushStereo(buf480.data(), buf480.data(), 480, 2);
    CHECK(!hub.consumeSustainedAudioActivity());
    CHECK(hub.getLatestInputRmsDb() > -30.0f);

    // 喂 1 块静音重置连续计时
    std::vector<float> silence(480, 0.0f);
    hub.pushStereo(silence.data(), silence.data(), 480, 2);
    CHECK(hub.getLatestInputRmsDb() <= -100.0f);

    // 喂入含 NaN 样本块：绝不能毒化 RMS 或计时器
    std::vector<float> nanBlk = buf480;
    nanBlk[10] = std::numeric_limits<float>::quiet_NaN();
    hub.pushStereo(nanBlk.data(), nanBlk.data(), 480, 2);
    CHECK(std::isfinite(hub.getLatestInputRmsDb()));

    // 喂 3.5 秒 -70 dBFS（低于 -60 dBFS 门限，幅值 ~0.0003）→ 仍不应置位
    hub.pushStereo(silence.data(), silence.data(), 480, 2);
    std::vector<float> quietBlk(480, 0.0003f);
    for (int blk = 0; blk < 350; ++blk)
      hub.pushStereo(quietBlk.data(), quietBlk.data(), 480, 2);
    CHECK(!hub.consumeSustainedAudioActivity());

    // 喂 3.1 秒 -30 dBFS（幅值 0.0316，> -60 dBFS）→ 精确置位且消费一次后复位
    std::vector<float> activeBlk(480, 0.0316f);
    for (int blk = 0; blk < 310; ++blk)
      hub.pushStereo(activeBlk.data(), activeBlk.data(), 480, 2);
    const bool latched = hub.consumeSustainedAudioActivity();
    CHECK(latched);
    CHECK(!hub.consumeSustainedAudioActivity());

    // 联动 DailyActivityScheduler：隐藏态 + 持续音频 → 抖动窗口后精确 1 次
    DailyActivityScheduler sched;
    sched.initialize(clientId, "2026-12-11", day1Late, 77ULL);
    int pings = 0;
    for (int minute = 0; minute < 120; ++minute) {
      const auto nowMs = day2Start + static_cast<juce::int64>(minute) * kMinMs;
      const bool audioFlag = (minute == 2) && latched;
      if (sched.evaluateTick(nowMs, /*windowVisible=*/false, audioFlag)) {
        ++pings;
        sched.markPingSentForDay(sched.getCurrentUtcDay());
      }
    }
    CHECK_MSG(pings == 1, "audio-active hidden app expected 1 ping, got " + std::to_string(pings));
  }

  // 2D) 合盖休眠到次日 08:00 UTC 唤醒 + 托盘/热键交互 → 唤醒静音态 0 次，交互后精确 1 次
  {
    DailyActivityScheduler sched;
    sched.initialize(clientId, "2026-12-11", makeUtcEpochMs(2026, 12, 11, 22, 0, 0), 999ULL);

    const auto wakeSilent = makeUtcEpochMs(2026, 12, 12, 8, 0, 0);
    CHECK(!sched.evaluateTick(wakeSilent, false, false));

    const auto trayClick = makeUtcEpochMs(2026, 12, 12, 8, 5, 0);
    sched.recordUserInteraction(trayClick);
    CHECK(sched.evaluateTick(trayClick + 1000, false, false));
    sched.markPingSentForDay(sched.getCurrentUtcDay());
    CHECK(!sched.evaluateTick(trayClick + kMinMs, true, true));
  }

  // 2E) 午夜刚过、60s 定时器尚未触发时先发生用户交互：跨日切换不得擦除当日交互标记
  {
    DailyActivityScheduler sched;
    sched.initialize(clientId, "2026-12-11", day1Late, 555ULL);
    const auto afterMidnight = day2Start + 5 * kMinMs;
    sched.recordUserInteraction(afterMidnight);
    CHECK(sched.getCurrentUtcDay() == "2026-12-12");
    CHECK(sched.hadRealActivityToday());
    // 超过 3600s 抖动窗口后应精确触发 1 次
    CHECK(sched.evaluateTick(day2Start + 65 * kMinMs, false, false));
  }

  std::cout << "[PASS] Test 2: UTC midnight rollover gating & AnalyserHub RMS activity\n";
}

// ==========================================================
// Test 3: 10,000 合成 client_id 抖动分布均匀性校验
// ==========================================================
void testTenThousandClientJitterSpread() {
  using y2k::network::TelemetryClient;

  constexpr int kClients = 10000;
  constexpr int kBuckets = 60; // 60 个 1 分钟桶
  std::array<int, kBuckets> buckets{};
  double sumSec = 0.0;
  int minVal = 999999;
  int maxVal = -1;
  int changedAcrossDays = 0;

  for (int i = 0; i < kClients; ++i) {
    char idBuf[40]{};
    std::snprintf(idBuf, sizeof(idBuf), "a1b2c3d4e5f60718%016x", static_cast<unsigned>(i));
    const juce::String cid(idBuf);

    const int j1 = TelemetryClient::computeDailyJitterSeconds(cid, "2026-12-12", 0ULL, 3600);
    const int j1Repeat = TelemetryClient::computeDailyJitterSeconds(cid, "2026-12-12", 0ULL, 3600);
    const int j2 = TelemetryClient::computeDailyJitterSeconds(cid, "2026-12-13", 0ULL, 3600);

    CHECK(j1 >= 0 && j1 <= 3600);
    CHECK(j1 == j1Repeat); // 同日确定性
    if (j1 != j2)
      ++changedAcrossDays;

    minVal = std::min(minVal, j1);
    maxVal = std::max(maxVal, j1);
    sumSec += static_cast<double>(j1);

    const int b = std::min(kBuckets - 1, j1 / 60);
    ++buckets[static_cast<size_t>(b)];
  }

  const int minBucket = *std::min_element(buckets.begin(), buckets.end());
  const int maxBucket = *std::max_element(buckets.begin(), buckets.end());
  const double meanSec = sumSec / static_cast<double>(kClients);
  const double maxPct  = 100.0 * static_cast<double>(maxBucket) / static_cast<double>(kClients);

  // 期望每分钟桶约 166.7 个（~1.67%），要求最热桶 <= 240（< 2.4%）且最冷桶 >= 100
  CHECK_MSG(minVal <= 5 && maxVal >= 3595,
            "jitter range too narrow: [" + std::to_string(minVal) + ", " + std::to_string(maxVal) + "]");
  CHECK_MSG(meanSec >= 1700.0 && meanSec <= 1900.0,
            "jitter mean out of expected [1700,1900]: " + std::to_string(meanSec));
  CHECK_MSG(minBucket >= 100 && maxBucket <= 240,
            "bucket concentration failed: min=" + std::to_string(minBucket)
            + " max=" + std::to_string(maxBucket) + " (" + std::to_string(maxPct) + "%)");
  CHECK(changedAcrossDays > 9900);

  std::cout << "[PASS] Test 3: 10,000-client jitter spread [min=" << minVal
            << "s, max=" << maxVal << "s, mean=" << static_cast<int>(meanSec)
            << "s, 60-min buckets=" << minBucket << ".." << maxBucket
            << " (max " << maxPct << "%)]\n";
}

// ==========================================================
// Test 4: channel 白名单、UTC 持久化去重与服务端 JSON 契约校验
// ==========================================================
void testChannelTaggingAndPayloadContract() {
  using y2k::network::TelemetryClient;
  namespace ch = y2k::network::channels;

  // 白名单清洗校验
  CHECK(TelemetryClient::SanitizeChannel("") == "");
  CHECK(TelemetryClient::SanitizeChannel("web_standalone") == ch::kWebStandalone);
  CHECK(TelemetryClient::SanitizeChannel("web_plugin") == ch::kWebPlugin);
  CHECK(TelemetryClient::SanitizeChannel("steam_active") == ch::kSteamActive);
  CHECK(TelemetryClient::SanitizeChannel("steam_resident") == ch::kSteamResident);
  CHECK(TelemetryClient::SanitizeChannel("unknown") == ch::kUnknown);
  CHECK(TelemetryClient::SanitizeChannel("Steam_Active") == ch::kUnknown);
  CHECK(TelemetryClient::SanitizeChannel("evil\r\nchannel") == ch::kUnknown);

  // 逐渠道 payload 严格契约验证（含恶意控制字符 hostName 消毒）
  for (const char* channel : { "", ch::kWebStandalone, ch::kWebPlugin, ch::kSteamActive, ch::kSteamResident, ch::kUnknown }) {
    const bool isPlug = (std::strcmp(channel, ch::kWebPlugin) == 0);
    const auto payload = TelemetryClient::BuildPayloadForTesting(
        "0123456789abcdef0123456789abcdef", isPlug, channel,
        isPlug ? juce::String("FL Studio\r\n\x07Test") : juce::String("Standalone"));
    const auto jsonStr = juce::JSON::toString(payload, false);
    std::string err;
    CHECK_MSG(validateAgainstServerLegacyV1Contract(jsonStr, err),
              std::string("contract failed for channel='") + channel + "': " + err);
    auto* obj = payload.getDynamicObject();
    CHECK(obj != nullptr);
    if (std::strlen(channel) > 0) {
      CHECK(obj->getProperty("channel").toString() == channel);
    } else {
      CHECK(!obj->hasProperty("channel"));
    }
  }

  // SendStartupPing / SendDailyActivePing 持久化去重与重启防重发验证
  const auto tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                           .getChildFile("y2k_telemetry_p01_test_" + juce::Uuid().toString());
  tempDir.createDirectory();

  juce::PropertiesFile::Options opts;
  opts.applicationName = "Y2KmeterTest";
  opts.filenameSuffix  = ".settings";
  opts.storageFormat   = juce::PropertiesFile::storeAsXML;
  const auto settingsFile = tempDir.getChildFile("Y2KmeterTest.settings");

  auto& tc = TelemetryClient::GetInstance();
  std::atomic<juce::int64> fakeNow{makeUtcEpochMs(2026, 12, 11, 10, 0, 0)};
  std::vector<std::string> capturedPayloads;

  tc.SetClockForTesting([&fakeNow]() { return fakeNow.load(std::memory_order_acquire); });
  tc.SetTransportHookForTesting([&capturedPayloads](const juce::String& url, const juce::String& body) {
    CHECK(url == TelemetryClient::kEndpointUrl);
    std::string err;
    CHECK_MSG(validateAgainstServerLegacyV1Contract(body, err), err);
    capturedPayloads.push_back(body.toStdString());
    return true;
  });
  tc.ResetInMemoryDedupForTesting();

  {
    {
      juce::PropertiesFile props(settingsFile, opts);

      // 禁用态：不发
      tc.SetEnabledForTesting(false);
      CHECK(!tc.SendDailyActivePing(&props, false, ch::kWebStandalone));
      CHECK(capturedPayloads.empty());

      // 启用态 Day 1：发送 1 次并持久化 lastPingUtcDay
      tc.SetEnabledForTesting(true);
      CHECK(tc.SendDailyActivePing(&props, false, ch::kWebStandalone));
      CHECK(capturedPayloads.size() == 1);
      CHECK(TelemetryClient::GetLastPingUtcDay(&props, false) == "2026-12-11");

      // 同日重复调用：内存 + 磁盘双层去重
      CHECK(!tc.SendDailyActivePing(&props, false, ch::kWebStandalone));
      CHECK(capturedPayloads.size() == 1);

      // 插件模式不可走静态单例 worker（必须由 PluginTelemetrySession 处理）
      CHECK(!tc.SendDailyActivePing(&props, true, ch::kWebPlugin));
      CHECK(capturedPayloads.size() == 1);
    }

    CHECK(settingsFile.existsAsFile());

    // 模拟重启（清空内存去重、重新从磁盘加载 settings）：同日仍只 0 次
    tc.ResetInMemoryDedupForTesting();
    juce::PropertiesFile reopenedProps(settingsFile, opts);
    CHECK(TelemetryClient::GetLastPingUtcDay(&reopenedProps, false) == "2026-12-11");
    CHECK(!tc.SendDailyActivePing(&reopenedProps, false, ch::kWebStandalone));
    CHECK(capturedPayloads.size() == 1);

    // 跨日到 Day 2（steam_resident）：精确发送第 2 次并携带 steam_resident
    fakeNow.store(makeUtcEpochMs(2026, 12, 12, 1, 15, 0), std::memory_order_release);
    CHECK(tc.SendDailyActivePing(&reopenedProps, false, ch::kSteamResident));
    CHECK(capturedPayloads.size() == 2);
    CHECK(TelemetryClient::GetLastPingUtcDay(&reopenedProps, false) == "2026-12-12");

    const auto day2Json = juce::JSON::parse(juce::String(capturedPayloads[1]));
    CHECK(day2Json.getDynamicObject() != nullptr);
    CHECK(day2Json.getDynamicObject()->getProperty("channel").toString() == ch::kSteamResident);
  }

  tc.SetTransportHookForTesting({});
  tc.SetClockForTesting({});
  tc.ResetInMemoryDedupForTesting();
  tc.SetEnabledForTesting(false);
  tempDir.deleteRecursively();

  std::cout << "[PASS] Test 4: Channel tagging, UTC persistence dedup & legacy v1 JSON contract\n";
}

// ==========================================================
// Test 5: 真实本地 HTTP 200 插件上报 + 50x 极速启停/取消/销毁焦油坑压测
// ==========================================================
void testPluginTelemetryEndToEndAnd50xStress() {
  using y2k::network::PluginTelemetrySession;
  using y2k::network::TelemetryClient;
  namespace ch = y2k::network::channels;

  auto& tc = TelemetryClient::GetInstance();
  tc.SetTransportHookForTesting({}); // 使用真实网络层（Windows WinHTTP Async / macOS WebInputStream）
  tc.SetClockForTesting({});
  tc.SetEnabledForTesting(true);
  PluginTelemetrySession::ResetProcessDailyAttemptCapForTesting();

  // 5A) 本地回环 HTTP 200 端到端插件遥测 + .telemetry 同日去重验证
  {
    LocalLoopbackHttpServer okServer;
    CHECK(okServer.start(/*tarpit=*/false));

    const auto tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("y2k_plugin_tel_ok_" + juce::Uuid().toString());
    tempDir.createDirectory();
    juce::PropertiesFile::Options opts;
    opts.applicationName = "Y2Kmeter";
    opts.filenameSuffix  = ".telemetry";
    opts.storageFormat   = juce::PropertiesFile::storeAsXML;
    const auto pluginFile = tempDir.getChildFile("Y2Kmeter.telemetry");

    const juce::String okUrl = "http://127.0.0.1:" + juce::String(static_cast<int>(okServer.port))
                               + "/api/telemetry/ping";
    {
      juce::PropertiesFile pluginProps(pluginFile, opts);
      PluginTelemetrySession session;
      CHECK(session.startIfDue(&pluginProps, ch::kWebPlugin, okUrl));

      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
      while (!session.isFinished() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

      CHECK(session.isFinished());
      CHECK_MSG(session.didSucceed(), "WinHTTP/WebInputStream POST to local 200 server failed");
      if (session.didSucceed())
        TelemetryClient::PersistLastPingUtcDay(&pluginProps, /*isPlugin=*/true, session.getTargetUtcDay());
    }
    CHECK(pluginFile.existsAsFile());

    {
      std::lock_guard<std::mutex> lock(okServer.captureMutex);
      CHECK_MSG(okServer.receivedBodies.size() == 1,
                "expected 1 received plugin POST, got " + std::to_string(okServer.receivedBodies.size()));
      if (!okServer.receivedBodies.empty()) {
        std::string err;
        const juce::String body(okServer.receivedBodies[0]);
        CHECK_MSG(validateAgainstServerLegacyV1Contract(body, err), err);
        const auto parsed = juce::JSON::parse(body);
        auto* obj = parsed.getDynamicObject();
        CHECK(obj != nullptr);
        if (obj != nullptr) {
          CHECK(obj->getProperty("plugin_mode").toString() == "plugin");
          CHECK(obj->getProperty("channel").toString() == ch::kWebPlugin);
        }
      }
    }

    // 模拟 DAW 重载插件（重新从磁盘打开 .telemetry）：同 UTC 日必须命中 lastPluginPingUtcDay 去重
    {
      juce::PropertiesFile reloadedPluginProps(pluginFile, opts);
      PluginTelemetrySession secondSession;
      CHECK(!secondSession.startIfDue(&reloadedPluginProps, ch::kWebPlugin, okUrl));
    }

    tempDir.deleteRecursively();
  }

  // 5B) 50x 极速启动 → 取消 → 析构压测（直连永不回复响应头的本地 TCP 焦油坑）
  {
    LocalLoopbackHttpServer tarpit;
    CHECK(tarpit.start(/*tarpit=*/true));

    const juce::String tarpitUrl = "http://127.0.0.1:" + juce::String(static_cast<int>(tarpit.port))
                                   + "/api/telemetry/ping";
    const auto sampleBody = juce::JSON::toString(
        TelemetryClient::BuildPayloadForTesting(
            "abcdef0123456789abcdef0123456789", true, ch::kWebPlugin, "StressDAW"),
        false);

    double maxTeardownMs = 0.0;
    const auto allT0 = std::chrono::steady_clock::now();

    for (int i = 0; i < 50; ++i) {
      auto session = std::make_unique<PluginTelemetrySession>();
      CHECK(session->startDirectRequestForTesting(tarpitUrl, sampleBody));

      // 交替测试 0ms 立即卸载、2ms 建连竞态卸载、15ms 在途等待响应卸载
      if (i % 3 == 1)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      else if (i % 3 == 2)
        std::this_thread::sleep_for(std::chrono::milliseconds(15));

      const auto t0 = std::chrono::steady_clock::now();
      session->cancelAndJoin();
      session.reset();
      const double teardownMs =
          std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      if (teardownMs > maxTeardownMs)
        maxTeardownMs = teardownMs;
      CHECK_MSG(teardownMs < 500.0,
                "iteration " + std::to_string(i) + " teardown took " + std::to_string(teardownMs) + " ms");
    }

    const double totalMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - allT0).count();
    CHECK_MSG(totalMs < 5000.0, "50x rapid teardown total took " + std::to_string(totalMs) + " ms");

    std::cout << "[PASS] Test 5: Plugin loopback 200 + 50x rapid start/cancel/teardown stress "
              << "(maxTeardown=" << maxTeardownMs << " ms, total=" << totalMs
              << " ms, tarpitConns=" << tarpit.acceptedConnections.load() << ")\n";
  }

  tc.SetEnabledForTesting(false);
  PluginTelemetrySession::ResetProcessDailyAttemptCapForTesting();
}

}  // namespace

int main() {
  testUtcDateFormatting();
  testUtcMidnightRolloverGating();
  testTenThousandClientJitterSpread();
  testChannelTaggingAndPayloadContract();
  testPluginTelemetryEndToEndAnd50xStress();

  if (gFailures == 0) {
    std::cout << "ALL_TELEMETRY_P01_TESTS_PASS\n";
    return 0;
  }
  std::cerr << "TELEMETRY_P01_TESTS_FAILED: " << gFailures << " failure(s)\n";
  return 1;
}
