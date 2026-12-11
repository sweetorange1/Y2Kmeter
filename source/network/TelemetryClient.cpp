// ==========================================================
// source/network/TelemetryClient.cpp
//   匿名遥测客户端实现（P01 Round 2：统一 .telemetry / Steam 无键 opt-out /
//   HTTP 2xx 后落盘 + 有界退避重试 / 渠道单调晋升 / NTP 回拨 + 休眠二次抖动 /
//   插件后台组装与 WinHTTP 异步零死锁）。
// ==========================================================

#include "TelemetryClient.h"
#include "../steam/Y2KSteam.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_audio_processors/juce_audio_processors.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <winhttp.h>
 #if defined(_MSC_VER)
  #pragma comment(lib, "winhttp.lib")
 #endif
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

namespace y2k {
namespace network {

namespace {

constexpr const char* kClientIdKey           = "telemetry.clientId";
constexpr const char* kLastPingUtcDayKey     = "telemetry.lastPingUtcDay";
constexpr const char* kLastPingChannelKey    = "telemetry.lastPingChannel";
constexpr const char* kLastPluginPingDayKey  = "telemetry.lastPluginPingUtcDay";
constexpr juce::int64 kMillisPerDay          = 86400000LL;
constexpr int         kMaxPluginAttemptsDay  = 3;

// 串行化 .telemetry 文件的后台持久化写入，避免 Standalone 与 Plugin 并发写同一 XML
std::mutex& getTelemetryFileIoMutex() {
  static std::mutex mtx;
  return mtx;
}

// 校验 32 位连续 hex 或 36 位带连字符 UUID（与服务端 telemetry-contract.mjs UUID 正则一致）
bool isValidUuidString(const juce::String& s) noexcept {
  const int len = s.length();
  if (len == 32) {
    for (int i = 0; i < 32; ++i) {
      const auto c = s[i];
      const bool hex = (c >= '0' && c <= '9')
                    || (c >= 'a' && c <= 'f')
                    || (c >= 'A' && c <= 'F');
      if (!hex) return false;
    }
    return true;
  }
  if (len == 36) {
    for (int i = 0; i < 36; ++i) {
      const auto c = s[i];
      if (i == 8 || i == 13 || i == 18 || i == 23) {
        if (c != '-') return false;
      } else {
        const bool hex = (c >= '0' && c <= '9')
                      || (c >= 'a' && c <= 'f')
                      || (c >= 'A' && c <= 'F');
        if (!hex) return false;
      }
    }
    return true;
  }
  return false;
}

// 剔除 JSON 协议禁止的 ASCII 控制字符并按服务端长度上限截断，防止异常系统字符串触发 HTTP 400
juce::String sanitizeProtocolText(const juce::String& raw,
                                  int maxLen,
                                  const char* fallbackIfEmpty = "") {
  juce::String cleaned;
  cleaned.preallocateBytes(static_cast<size_t>(juce::jmin(raw.length(), maxLen)) + 1);
  for (int i = 0; i < raw.length() && cleaned.length() < maxLen; ++i) {
    const juce::juce_wchar ch = raw[i];
    if (ch < 0x20 || ch == 0x7f)
      continue;
    cleaned += ch;
  }
  cleaned = cleaned.trim();
  if (cleaned.isEmpty() && fallbackIfEmpty != nullptr && fallbackIfEmpty[0] != '\0')
    return juce::String(fallbackIfEmpty).substring(0, maxLen);
  return cleaned;
}

// SplitMix64 混合器（全 64 位雪崩均匀分布）
uint64_t splitMix64(uint64_t x) noexcept {
  x += 0x9e3779b97f4a7c15ULL;
  x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
  x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
  return x ^ (x >> 31);
}

// 进程内插件遥测每日尝试计数（避免离线环境下反复开关编辑器高频建连）
struct PluginDailyAttemptTracker {
  std::mutex   mutex;
  juce::String utcDay;
  int          attempts = 0;
};

PluginDailyAttemptTracker& getPluginAttemptTracker() {
  static PluginDailyAttemptTracker tracker;
  return tracker;
}

bool tryReservePluginAttemptForDay(const juce::String& utcDay) {
  auto& tracker = getPluginAttemptTracker();
  std::lock_guard<std::mutex> lock(tracker.mutex);
  if (tracker.utcDay != utcDay) {
    tracker.utcDay   = utcDay;
    tracker.attempts = 0;
  }
  if (tracker.attempts >= kMaxPluginAttemptsDay)
    return false;
  ++tracker.attempts;
  return true;
}

juce::File getUiPrefsFile() {
  auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
#if JUCE_MAC
  dir = dir.getChildFile("Application Support");
#endif
  return dir.getChildFile("Y2Kmeter.uiPrefs.xml");
}

#if JUCE_WINDOWS
// ==========================================================
// Windows WinHTTP 异步 POST（WINHTTP_FLAG_ASYNC）
//   · 1.5s 短超时（resolve / connect / send / receive）；
//   · 仅在 hRequest 上注册状态回调，析构/取消时在工作线程内部关闭句柄并等待
//     WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING，保证回调绝不会在 DLL 卸载后触发。
// ==========================================================
struct WinHttpAsyncContext {
  HANDLE             hStepEvent   = nullptr;
  HANDLE             hClosedEvent = nullptr;
  std::atomic<bool>  requestError{false};
  std::atomic<DWORD> lastError{0};
};

void CALLBACK winHttpStatusCallback(HINTERNET /*hInternet*/,
                                    DWORD_PTR dwContext,
                                    DWORD dwInternetStatus,
                                    LPVOID lpvStatusInformation,
                                    DWORD /*dwStatusInformationLength*/) {
  auto* ctx = reinterpret_cast<WinHttpAsyncContext*>(dwContext);
  if (ctx == nullptr)
    return;

  switch (dwInternetStatus) {
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
      if (ctx->hStepEvent != nullptr)
        SetEvent(ctx->hStepEvent);
      break;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
      if (lpvStatusInformation != nullptr) {
        const auto* res =
            reinterpret_cast<const WINHTTP_ASYNC_RESULT*>(lpvStatusInformation);
        ctx->lastError.store(res->dwError, std::memory_order_release);
      }
      ctx->requestError.store(true, std::memory_order_release);
      if (ctx->hStepEvent != nullptr)
        SetEvent(ctx->hStepEvent);
      break;
    case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
      if (ctx->hClosedEvent != nullptr)
        SetEvent(ctx->hClosedEvent);
      break;
    default:
      break;
  }
}

bool executeWinHttpAsyncPost(const juce::String& urlStr,
                             const std::string& utf8Body,
                             HANDLE hCancelEvent,
                             const std::atomic<bool>& cancelFlag) {
  if (cancelFlag.load(std::memory_order_acquire))
    return false;

  const std::wstring wideUrl = urlStr.toWideCharPointer();
  if (wideUrl.empty())
    return false;

  URL_COMPONENTSW uc{};
  uc.dwStructSize      = sizeof(uc);
  uc.dwHostNameLength  = static_cast<DWORD>(-1);
  uc.dwUrlPathLength   = static_cast<DWORD>(-1);
  uc.dwExtraInfoLength = static_cast<DWORD>(-1);

  if (!WinHttpCrackUrl(wideUrl.c_str(),
                       static_cast<DWORD>(wideUrl.size()),
                       0,
                       &uc)) {
    return false;
  }

  if (uc.nScheme != INTERNET_SCHEME_HTTPS && uc.nScheme != INTERNET_SCHEME_HTTP)
    return false;

  const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
  std::wstring path;
  if (uc.lpszUrlPath != nullptr && uc.dwUrlPathLength > 0)
    path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);
  else
    path = L"/";
  if (uc.lpszExtraInfo != nullptr && uc.dwExtraInfoLength > 0)
    path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);

  constexpr DWORD kTimeoutMs = 1500;
  HINTERNET hSession = WinHttpOpen(L"Y2Kmeter-Telemetry/1.0",
                                   WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS,
                                   WINHTTP_FLAG_ASYNC);
  if (hSession == nullptr) {
    hSession = WinHttpOpen(L"Y2Kmeter-Telemetry/1.0",
                           WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                           WINHTTP_NO_PROXY_NAME,
                           WINHTTP_NO_PROXY_BYPASS,
                           WINHTTP_FLAG_ASYNC);
  }
  if (hSession == nullptr)
    return false;

  WinHttpSetTimeouts(hSession,
                     static_cast<int>(kTimeoutMs),
                     static_cast<int>(kTimeoutMs),
                     static_cast<int>(kTimeoutMs),
                     static_cast<int>(kTimeoutMs));

  bool succeeded = false;
  HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
  if (hConnect != nullptr && !cancelFlag.load(std::memory_order_acquire)) {
    const DWORD reqFlags =
        (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect,
                                            L"POST",
                                            path.c_str(),
                                            nullptr,
                                            WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            reqFlags);
    if (hRequest != nullptr) {
      WinHttpAsyncContext ctx;
      ctx.hStepEvent   = CreateEventW(nullptr, FALSE, FALSE, nullptr);
      ctx.hClosedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

      bool callbackInstalled = false;
      if (ctx.hStepEvent != nullptr && ctx.hClosedEvent != nullptr) {
        DWORD_PTR ctxPtr = reinterpret_cast<DWORD_PTR>(&ctx);
        WinHttpSetOption(hRequest,
                         WINHTTP_OPTION_CONTEXT_VALUE,
                         &ctxPtr,
                         sizeof(ctxPtr));
        const auto prevCb = WinHttpSetStatusCallback(
            hRequest,
            &winHttpStatusCallback,
            WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES,
            0);
        callbackInstalled = (prevCb != WINHTTP_INVALID_STATUS_CALLBACK);
      }

      auto waitStep = [&](DWORD waitMs) -> bool {
        if (cancelFlag.load(std::memory_order_acquire))
          return false;
        HANDLE waitHandles[2] = {ctx.hStepEvent, hCancelEvent};
        const DWORD nHandles  = (hCancelEvent != nullptr) ? 2u : 1u;
        const DWORD wr =
            WaitForMultipleObjects(nHandles, waitHandles, FALSE, waitMs);
        return wr == WAIT_OBJECT_0
            && !cancelFlag.load(std::memory_order_acquire)
            && !ctx.requestError.load(std::memory_order_acquire);
      };

      if (callbackInstalled && !cancelFlag.load(std::memory_order_acquire)) {
        const wchar_t* headers =
            L"Content-Type: application/json\r\n"
            L"Accept: application/json\r\n";
        const DWORD bodyLen = static_cast<DWORD>(utf8Body.size());
        LPVOID bodyPtr = bodyLen > 0
                             ? const_cast<char*>(utf8Body.data())
                             : WINHTTP_NO_REQUEST_DATA;

        ResetEvent(ctx.hStepEvent);
        if (WinHttpSendRequest(hRequest,
                               headers,
                               static_cast<DWORD>(-1L),
                               bodyPtr,
                               bodyLen,
                               bodyLen,
                               reinterpret_cast<DWORD_PTR>(&ctx))
            || GetLastError() == ERROR_IO_PENDING) {
          if (waitStep(kTimeoutMs + 500)) {
            ResetEvent(ctx.hStepEvent);
            if (WinHttpReceiveResponse(hRequest, nullptr)
                || GetLastError() == ERROR_IO_PENDING) {
              if (waitStep(kTimeoutMs + 500)) {
                DWORD statusCode = 0;
                DWORD statusSize = sizeof(statusCode);
                if (WinHttpQueryHeaders(hRequest,
                                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX,
                                        &statusCode,
                                        &statusSize,
                                        WINHTTP_NO_HEADER_INDEX)) {
                  succeeded = (statusCode >= 200 && statusCode < 300);
                }
              }
            }
          }
        }
      }

      // 关闭请求句柄并等待 WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING，
      // 严格保证退出前不会有任何残留异步回调访问栈上 ctx 或本 DLL 代码页。
      WinHttpCloseHandle(hRequest);
      if (callbackInstalled && ctx.hClosedEvent != nullptr) {
        WaitForSingleObject(ctx.hClosedEvent, INFINITE);
      }

      if (ctx.hStepEvent != nullptr)
        CloseHandle(ctx.hStepEvent);
      if (ctx.hClosedEvent != nullptr)
        CloseHandle(ctx.hClosedEvent);
    }
    WinHttpCloseHandle(hConnect);
  }
  WinHttpCloseHandle(hSession);
  return succeeded;
}
#endif

}  // namespace

// ==========================================================
// DailyActivityScheduler
// ==========================================================
void DailyActivityScheduler::initialize(const juce::String& clientId,
                                        const juce::String& persistedLastPingUtcDay,
                                        juce::int64 nowEpochMs,
                                        uint64_t sessionRandomSalt,
                                        const juce::String& persistedLastPingChannel) {
  clientId_             = clientId;
  lastPingUtcDay_       = persistedLastPingUtcDay.trim();
  lastPingChannel_      = TelemetryClient::SanitizeChannel(persistedLastPingChannel);
  sessionRandomSalt_    = sessionRandomSalt;
  lastTickEpochMs_      = nowEpochMs;
  resumeEarliestSendMs_ = 0;
  currentUtcDay_.clear();
  accumulatedAudioSec_ = 0.0;
  hadRealActivityToday_.store(false, std::memory_order_release);
  syncUtcDay(nowEpochMs);
}

void DailyActivityScheduler::syncUtcDay(juce::int64 nowEpochMs) {
  const auto todayUtc = TelemetryClient::FormatUtcDay(nowEpochMs);
  if (todayUtc == currentUtcDay_)
    return;

  currentUtcDay_       = todayUtc;
  dayStartEpochMs_     = TelemetryClient::UtcDayStartEpochMs(nowEpochMs);
  accumulatedAudioSec_ = 0.0;
  hadRealActivityToday_.store(false, std::memory_order_release);
  todayJitterSeconds_ = TelemetryClient::computeDailyJitterSeconds(
      clientId_, currentUtcDay_, sessionRandomSalt_, kMaxDailyJitterSeconds);
}

void DailyActivityScheduler::recordUserInteraction(juce::int64 nowEpochMs) {
  syncUtcDay(nowEpochMs);
  hadRealActivityToday_.store(true, std::memory_order_release);
}

void DailyActivityScheduler::recordSustainedAudioActivity(juce::int64 nowEpochMs) {
  syncUtcDay(nowEpochMs);
  hadRealActivityToday_.store(true, std::memory_order_release);
}

void DailyActivityScheduler::observeAudioRms(float rmsDb,
                                             double elapsedSeconds,
                                             juce::int64 nowEpochMs) {
  syncUtcDay(nowEpochMs);
  if (elapsedSeconds <= 0.0 || !std::isfinite(elapsedSeconds))
    return;

  if (std::isfinite(rmsDb) && rmsDb > kAudioActivityThresholdDb) {
    accumulatedAudioSec_ += elapsedSeconds;
    if (accumulatedAudioSec_ >= kAudioSustainedSeconds) {
      hadRealActivityToday_.store(true, std::memory_order_release);
    }
  } else {
    accumulatedAudioSec_ = 0.0;
  }
}

bool DailyActivityScheduler::evaluateTick(juce::int64 nowEpochMs,
                                          bool windowVisible,
                                          bool sustainedAudioActivity,
                                          const juce::String& currentChannel) {
  // 1) 休眠唤醒大跳变检测：相邻 tick 间隔 >10 分钟时追加 [0, 300]s 二次散列抖动，
  //    避免跨夜休眠的数千台设备在次日唤醒首个 tick 齐射打满 3Mbps 官网带宽。
  if (lastTickEpochMs_ > 0
      && nowEpochMs > lastTickEpochMs_
      && (nowEpochMs - lastTickEpochMs_) > kSleepResumeGapThresholdMs) {
    const auto wakeDay = TelemetryClient::FormatUtcDay(nowEpochMs);
    const int resumeJitterSec = TelemetryClient::computeDailyJitterSeconds(
        clientId_,
        wakeDay + ":resume:" + juce::String(nowEpochMs / 60000LL),
        sessionRandomSalt_,
        kMaxResumeJitterSeconds);
    const juce::int64 candidateEarliest =
        nowEpochMs + static_cast<juce::int64>(resumeJitterSec) * 1000LL;
    if (candidateEarliest > resumeEarliestSendMs_)
      resumeEarliestSendMs_ = candidateEarliest;
  }
  lastTickEpochMs_ = nowEpochMs;

  // 2) UTC 日期切换与活跃标记
  syncUtcDay(nowEpochMs);

  if (windowVisible || sustainedAudioActivity)
    hadRealActivityToday_.store(true, std::memory_order_release);

  // 3) NTP 时钟回拨守卫：若系统时钟被回拨到 lastPingUtcDay_ 之前，绝不重复补报
  if (lastPingUtcDay_.isNotEmpty() && currentUtcDay_ < lastPingUtcDay_)
    return false;

  // 4) 同日去重 + 单调渠道升级（允许 steam_resident -> steam_active 补报 1 次）
  if (lastPingUtcDay_ == currentUtcDay_) {
    if (!TelemetryClient::CanUpgradeChannel(lastPingChannel_, currentChannel))
      return false;
  }

  if (!hadRealActivityToday_.load(std::memory_order_acquire))
    return false;

  // 5) 午夜 [0, 3600]s 主抖动门禁 + 休眠唤醒 [0, 300]s 二次抖动门禁均须满足
  const juce::int64 elapsedSinceMidnightSec =
      (nowEpochMs - dayStartEpochMs_) / 1000LL;
  if (elapsedSinceMidnightSec < static_cast<juce::int64>(todayJitterSeconds_))
    return false;

  if (nowEpochMs < resumeEarliestSendMs_)
    return false;

  return true;
}

void DailyActivityScheduler::markPingSentForDay(const juce::String& utcDay,
                                                const juce::String& channel) {
  const auto trimmedDay = utcDay.trim();
  if (trimmedDay.isEmpty())
    return;
  if (lastPingUtcDay_.isEmpty() || trimmedDay >= lastPingUtcDay_) {
    if (trimmedDay != lastPingUtcDay_)
      lastPingChannel_.clear();
    lastPingUtcDay_ = trimmedDay;
    const auto cleanChannel = TelemetryClient::SanitizeChannel(channel);
    if (cleanChannel.isNotEmpty())
      lastPingChannel_ = cleanChannel;
  }
}

// ==========================================================
// PluginTelemetrySession
// ==========================================================
struct PluginTelemetrySession::Impl {
  std::mutex                         mutex;
  std::thread                        worker;
  std::atomic<bool>                  cancelRequested{false};
  std::atomic<bool>                  succeeded{false};
  std::atomic<bool>                  finished{true};
  juce::String                       targetUtcDay;

#if JUCE_WINDOWS
  HANDLE                             hCancelEvent = nullptr;
#else
  juce::WebInputStream*              activeStream = nullptr;
#endif

  Impl() {
#if JUCE_WINDOWS
    hCancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
#endif
  }

  ~Impl() {
    cancelAndJoin();
#if JUCE_WINDOWS
    if (hCancelEvent != nullptr) {
      CloseHandle(hCancelEvent);
      hCancelEvent = nullptr;
    }
#endif
  }

  void cancelAndJoin() noexcept {
    cancelRequested.store(true, std::memory_order_release);

    std::thread toJoin;
    {
      std::lock_guard<std::mutex> lock(mutex);
#if JUCE_WINDOWS
      if (hCancelEvent != nullptr)
        SetEvent(hCancelEvent);
#else
      if (activeStream != nullptr)
        activeStream->cancel();
#endif
      toJoin = std::move(worker);
    }

    if (toJoin.joinable())
      toJoin.join();

    finished.store(true, std::memory_order_release);
  }

  bool startRequestWithBodyBuilder(const juce::String& urlStr,
                                   std::function<std::string()> bodyBuilder,
                                   const juce::String& utcDay,
                                   const juce::File& targetTelemetryFile,
                                   bool persistOnSuccess) {
    cancelAndJoin();

    {
      std::lock_guard<std::mutex> lock(mutex);
      cancelRequested.store(false, std::memory_order_release);
      succeeded.store(false, std::memory_order_release);
      finished.store(false, std::memory_order_release);
      targetUtcDay = utcDay;
#if JUCE_WINDOWS
      if (hCancelEvent != nullptr)
        ResetEvent(hCancelEvent);
#endif
    }

    std::lock_guard<std::mutex> lock(mutex);
    worker = std::thread([this,
                          urlStr,
                          bodyBuilder = std::move(bodyBuilder),
                          utcDay,
                          targetTelemetryFile,
                          persistOnSuccess]() {
      bool ok = false;

      if (!cancelRequested.load(std::memory_order_acquire)) {
        // 全部 SystemStats 查询与 JSON 序列化均在后台线程执行，零阻塞 DAW UI 线程
        const std::string utf8Body = bodyBuilder ? bodyBuilder() : std::string{};

        TelemetryClient::TransportHook hook;
        {
          auto& tc = TelemetryClient::GetInstance();
          std::lock_guard<std::mutex> hlock(tc.testHookMutex_);
          hook = tc.testTransportHook_;
        }

        if (hook) {
          if (!cancelRequested.load(std::memory_order_acquire)) {
            ok = hook(urlStr,
                      juce::String::fromUTF8(utf8Body.data(),
                                             static_cast<int>(utf8Body.size())));
          }
        } else {
#if JUCE_WINDOWS
          ok = executeWinHttpAsyncPost(urlStr, utf8Body, hCancelEvent, cancelRequested);
#else
          if (!cancelRequested.load(std::memory_order_acquire)) {
            const auto postUrl = juce::URL(urlStr).withPOSTData(
                juce::String::fromUTF8(utf8Body.data(), static_cast<int>(utf8Body.size())));
            auto stream = std::make_unique<juce::WebInputStream>(postUrl, true);
            stream->withConnectionTimeout(3000)
                  .withExtraHeaders(
                      "Content-Type: application/json\r\n"
                      "Accept: application/json\r\n")
                  .withCustomRequestCommand("POST");

            {
              std::lock_guard<std::mutex> slock(mutex);
              if (!cancelRequested.load(std::memory_order_acquire))
                activeStream = stream.get();
            }

            struct ClearGuard {
              Impl* self;
              juce::WebInputStream* raw;
              ~ClearGuard() {
                std::lock_guard<std::mutex> slock(self->mutex);
                if (self->activeStream == raw)
                  self->activeStream = nullptr;
              }
            } clearGuard{this, stream.get()};

            if (!cancelRequested.load(std::memory_order_acquire)
                && stream->connect(nullptr)
                && !stream->isError()
                && !cancelRequested.load(std::memory_order_acquire)) {
              const int statusCode = stream->getStatusCode();
              stream->readEntireStreamAsString();
              ok = (statusCode >= 200 && statusCode < 300);
            }
          }
#endif
        }
      }

      if (ok && !cancelRequested.load(std::memory_order_acquire)) {
        if (persistOnSuccess && utcDay.isNotEmpty()) {
          TelemetryClient::PersistPluginPingUtcDay(utcDay, targetTelemetryFile);
        }
        succeeded.store(true, std::memory_order_release);
      }
      finished.store(true, std::memory_order_release);
    });
    return true;
  }
};

PluginTelemetrySession::PluginTelemetrySession()
    : impl_(std::make_unique<Impl>()) {}

PluginTelemetrySession::~PluginTelemetrySession() {
  cancelAndJoin();
}

bool PluginTelemetrySession::startIfDue(juce::PropertiesFile* telemetrySettings,
                                        const juce::String& channel,
                                        const juce::String& endpointUrlOverride) {
  auto& tc = TelemetryClient::GetInstance();
  if (!tc.IsEnabled())
    return false;

  const auto todayUtc = TelemetryClient::FormatUtcDay(tc.GetCurrentEpochMs());
  const auto lastDay  = TelemetryClient::GetLastPingUtcDay(telemetrySettings, /*isPlugin=*/true);
  // 同日去重 + NTP 时钟回拨守卫
  if (lastDay.isNotEmpty() && todayUtc <= lastDay)
    return false;

  if (!tryReservePluginAttemptForDay(todayUtc))
    return false;

  const auto effectiveChannel = channel.isNotEmpty()
                                    ? TelemetryClient::SanitizeChannel(channel)
                                    : juce::String(channels::kWebPlugin);
  // UI 线程仅拍轻量快照 + 按值记录目标 .telemetry 文件路径（零 SystemStats 调用、零原始指针跨线程）
  const auto snap = TelemetryClient::CaptureUiSnapshot(telemetrySettings,
                                                       /*isPlugin=*/true,
                                                       effectiveChannel);
  const juce::File targetFile =
      (telemetrySettings != nullptr) ? telemetrySettings->getFile() : juce::File{};
  const auto url = endpointUrlOverride.isNotEmpty()
                       ? endpointUrlOverride
                       : juce::String(TelemetryClient::kEndpointUrl);

  return impl_->startRequestWithBodyBuilder(
      url,
      [snap]() {
        const auto payload = TelemetryClient::BuildSystemInfoPayload(snap);
        return juce::JSON::toString(payload, false).toStdString();
      },
      todayUtc,
      targetFile,
      /*persistOnSuccess=*/true);
}

bool PluginTelemetrySession::startDirectRequestForTesting(const juce::String& url,
                                                          const juce::String& jsonBody) {
  const std::string bodyCopy = jsonBody.toStdString();
  return impl_->startRequestWithBodyBuilder(
      url,
      [bodyCopy]() { return bodyCopy; },
      {},
      juce::File{},
      /*persistOnSuccess=*/false);
}

void PluginTelemetrySession::cancelAndJoin() noexcept {
  if (impl_ != nullptr)
    impl_->cancelAndJoin();
}

bool PluginTelemetrySession::didSucceed() const noexcept {
  return impl_ != nullptr && impl_->succeeded.load(std::memory_order_acquire);
}

bool PluginTelemetrySession::isFinished() const noexcept {
  return impl_ == nullptr || impl_->finished.load(std::memory_order_acquire);
}

juce::String PluginTelemetrySession::getTargetUtcDay() const {
  if (impl_ == nullptr)
    return {};
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->targetUtcDay;
}

void PluginTelemetrySession::ResetProcessDailyAttemptCapForTesting() noexcept {
  auto& tracker = getPluginAttemptTracker();
  std::lock_guard<std::mutex> lock(tracker.mutex);
  tracker.utcDay.clear();
  tracker.attempts = 0;
}

// ==========================================================
// TelemetryClient 单例与核心方法
// ==========================================================
TelemetryClient& TelemetryClient::GetInstance() {
  static TelemetryClient instance;
  return instance;
}

TelemetryClient::TelemetryClient()
    : state_(std::make_shared<WorkerState>()) {}

TelemetryClient::~TelemetryClient() {
  if (state_ != nullptr) {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->stop.store(true, std::memory_order_release);
    state_->tasks.clear();
    if (state_->activeStream != nullptr)
      state_->activeStream->cancel();
    state_->cv.notify_all();
  }
  // 注意：static 单例析构在 Windows VST3 FreeLibrary 时运行于 DllMain(DLL_PROCESS_DETACH)，
  //   此时 OS 持有 LdrpLoaderLock，绝不能在此调用 workerThread_.join()（否则必现 Loader-Lock 永久死锁）。
  //   Standalone 已在 Y2KStandaloneApp::shutdown() 中显式调用 Shutdown() 完成安全 join；
  //   VST3/AU 插件模式已改走 Editor 作用域的 PluginTelemetrySession，不会启动本静态 workerThread_。
  if (workerThread_.joinable())
    workerThread_.detach();
}

void TelemetryClient::Shutdown() noexcept {
  if (state_ != nullptr) {
    std::lock_guard<std::mutex> lock(state_->mutex);
    state_->stop.store(true, std::memory_order_release);
    state_->tasks.clear();
    if (state_->activeStream != nullptr)
      state_->activeStream->cancel();
    state_->cv.notify_all();
  }
  if (workerThread_.joinable())
    workerThread_.join();
}

int TelemetryClient::ReadUiPrefsTelemetryOpt(const juce::File& prefsFile) {
  if (!prefsFile.existsAsFile())
    return -1;
  if (auto xml = juce::parseXML(prefsFile)) {
    if (xml->hasTagName("Y2KUiPrefs")) {
      if (xml->hasAttribute("telemetryEnabled"))
        return xml->getBoolAttribute("telemetryEnabled", true) ? 1 : 0;
      if (xml->hasAttribute("TelemetryEnabled"))
        return xml->getBoolAttribute("TelemetryEnabled", true) ? 1 : 0;
    }
  }
  return -1;
}

bool TelemetryClient::ResolveWindowsTelemetryEnabled(bool hasRegistryKey,
                                                     bool registryValue,
                                                     bool steamBackendLinked,
                                                     int uiPrefsOptInState) noexcept {
  // 1) Inno Setup 写入的注册表键存在时，严格尊重安装向导勾选值（0/1）
  if (hasRegistryKey)
    return registryValue;

  // 2) 纯 Steam Windows 新用户不走 Inno 安装包：无注册表键且未在 uiPrefs.xml 显式关闭时默认启用
  //    （与 macOS opt-out 策略一致；UpdateChecker 仍严格以 backendLinked() 屏蔽外部更新弹窗）
  if (steamBackendLinked)
    return uiPrefsOptInState != 0;

  // 3) 非 Steam Windows 便携/未安装版本：保持默认关闭
  return false;
}

void TelemetryClient::LoadFromRegistry() {
#if JUCE_WINDOWS
  bool hasRegKey = false;
  bool regValue  = false;
  HKEY hKey      = nullptr;
  if (RegOpenKeyExA(HKEY_CURRENT_USER,
        "Software\\iisaacbeats\\Y2Kmeter", 0, KEY_READ, &hKey)
      == ERROR_SUCCESS) {
    DWORD value = 0;
    DWORD size  = sizeof(value);
    if (RegQueryValueExA(hKey, "TelemetryEnabled", nullptr, nullptr,
          reinterpret_cast<LPBYTE>(&value), &size) == ERROR_SUCCESS) {
      hasRegKey = true;
      regValue  = (value != 0);
    }
    RegCloseKey(hKey);
  }
  const int uiPrefsOpt = ReadUiPrefsTelemetryOpt(getUiPrefsFile());
  SetEnabled(ResolveWindowsTelemetryEnabled(
      hasRegKey, regValue, y2k::steam::backendLinked(), uiPrefsOpt));
#else
  // macOS / 非 Windows 平台：从 Y2Kmeter.uiPrefs.xml 读取偏好（未显式关闭时默认 true，
  // 与 Windows 安装包/Steam opt-out 策略一致，确保 macOS 更新检查与遥测正常工作）。
  const int uiPrefsOpt = ReadUiPrefsTelemetryOpt(getUiPrefsFile());
  const bool enabledPref = (uiPrefsOpt != 0);
  SetEnabled(enabledPref);
#endif
}

void TelemetryClient::SetEnabled(bool enabled) noexcept {
  enabled_.store(enabled, std::memory_order_release);
}

void TelemetryClient::SetEnabledForTesting(bool enabled) noexcept {
  enabled_.store(enabled, std::memory_order_release);
}

void TelemetryClient::SetClockForTesting(std::function<juce::int64()> clockFn) {
  std::lock_guard<std::mutex> lock(testHookMutex_);
  testClockFn_ = std::move(clockFn);
}

void TelemetryClient::SetTransportHookForTesting(TransportHook hook) {
  std::lock_guard<std::mutex> lock(testHookMutex_);
  testTransportHook_ = std::move(hook);
}

void TelemetryClient::ResetInMemoryDedupForTesting() noexcept {
  std::lock_guard<std::mutex> lock(dedupMutex_);
  succeededDay_.clear();
  succeededChannel_.clear();
  inFlight_            = false;
  attemptDay_.clear();
  attemptChannel_.clear();
  failedAttemptsToday_ = 0;
  lastAttemptEpochMs_  = 0;
}

juce::int64 TelemetryClient::GetCurrentEpochMs() const {
  std::function<juce::int64()> fn;
  {
    std::lock_guard<std::mutex> lock(testHookMutex_);
    fn = testClockFn_;
  }
  if (fn)
    return fn();
  return juce::Time::currentTimeMillis();
}

// --------------------------------------------------
// UTC 日期格式化（纯整型 Howard Hinnant 算法，零时区/本地化副作用）
// --------------------------------------------------
juce::int64 TelemetryClient::UtcDayStartEpochMs(juce::int64 epochMs) noexcept {
  const juce::int64 days = (epochMs >= 0)
                               ? (epochMs / kMillisPerDay)
                               : -(((-epochMs) + kMillisPerDay - 1LL) / kMillisPerDay);
  return days * kMillisPerDay;
}

juce::String TelemetryClient::FormatUtcDay(juce::int64 epochMs) {
  const int64_t days = (epochMs >= 0)
                           ? static_cast<int64_t>(epochMs / kMillisPerDay)
                           : -static_cast<int64_t>(((-epochMs) + kMillisPerDay - 1LL) / kMillisPerDay);
  const int64_t  z   = days + 719468;
  const int64_t  era = (z >= 0 ? z : z - 146096) / 146097;
  const uint64_t doe = static_cast<uint64_t>(z - era * 146097);
  const uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t        y   = static_cast<int64_t>(yoe) + era * 400;
  const uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const uint64_t mp  = (5 * doy + 2) / 153;
  const uint64_t d   = doy - (153 * mp + 2) / 5 + 1;
  const uint64_t m   = mp + (mp < 10 ? 3 : -9);
  y += (m <= 2) ? 1 : 0;

  char buf[24]{};
  std::snprintf(buf, sizeof(buf), "%04lld-%02llu-%02llu",
                static_cast<long long>(y),
                static_cast<unsigned long long>(m),
                static_cast<unsigned long long>(d));
  return juce::String(buf);
}

// --------------------------------------------------
// 万级 DAU 防雪崩抖动：clientId + utcDay 确定性哈希 + 会话盐 → [0, maxJitterSeconds] 秒
// --------------------------------------------------
int TelemetryClient::computeDailyJitterSeconds(const juce::String& clientId,
                                               const juce::String& utcDay,
                                               uint64_t sessionRandomSalt,
                                               int maxJitterSeconds) noexcept {
  if (maxJitterSeconds <= 0)
    return 0;

  uint64_t h = 14695981039346656037ULL;
  auto feedString = [&h](const juce::String& s) noexcept {
    const auto* p = s.toRawUTF8();
    if (p == nullptr)
      return;
    while (*p != '\0') {
      h ^= static_cast<uint8_t>(*p++);
      h *= 1099511628211ULL;
    }
  };

  feedString(clientId);
  h ^= static_cast<uint8_t>('|');
  h *= 1099511628211ULL;
  feedString(utcDay);

  if (sessionRandomSalt != 0)
    h ^= splitMix64(sessionRandomSalt);

  h = splitMix64(h);
  return static_cast<int>(h % static_cast<uint64_t>(maxJitterSeconds + 1));
}

// --------------------------------------------------
// channel 严格白名单与单调晋升规则（与服务端 telemetry-contract.mjs 完全对齐）
// --------------------------------------------------
juce::String TelemetryClient::SanitizeChannel(const juce::String& channel) {
  const auto trimmed = channel.trim();
  if (trimmed.isEmpty())
    return {};
  if (trimmed == channels::kWebStandalone
      || trimmed == channels::kWebPlugin
      || trimmed == channels::kSteamActive
      || trimmed == channels::kSteamResident
      || trimmed == channels::kUnknown) {
    return trimmed;
  }
  return channels::kUnknown;
}

bool TelemetryClient::CanUpgradeChannel(const juce::String& previousChannel,
                                        const juce::String& nextChannel) noexcept {
  const auto prev = SanitizeChannel(previousChannel);
  const auto next = SanitizeChannel(nextChannel);
  if (prev == next)
    return false;
  if (prev.isEmpty() && next.isNotEmpty())
    return true;
  if (prev == channels::kUnknown && next.isNotEmpty() && next != channels::kUnknown)
    return true;
  if (prev == channels::kSteamResident && next == channels::kSteamActive)
    return true;
  return false;
}

// --------------------------------------------------
// 统一非云端 Y2Kmeter.telemetry 存储与旧 .settings 一次性无损迁移
// --------------------------------------------------
juce::PropertiesFile::Options TelemetryClient::MakeTelemetryFileOptions() {
  juce::PropertiesFile::Options opts;
  opts.applicationName     = "Y2Kmeter";
  opts.filenameSuffix      = ".telemetry";
  opts.folderName          = "";
  opts.osxLibrarySubFolder = "Application Support";
  opts.storageFormat       = juce::PropertiesFile::storeAsXML;
  return opts;
}

juce::PropertiesFile::Options TelemetryClient::MakePluginTelemetryFileOptions() {
  return MakeTelemetryFileOptions();
}

std::unique_ptr<juce::PropertiesFile> TelemetryClient::OpenTelemetryPropertiesFile() {
  std::lock_guard<std::mutex> ioLock(getTelemetryFileIoMutex());
  return std::make_unique<juce::PropertiesFile>(MakeTelemetryFileOptions());
}

bool TelemetryClient::MigrateLegacyTelemetryFromSettings(
    juce::PropertiesFile* telemetryProps,
    juce::PropertiesFile* legacySettings) {
  if (telemetryProps == nullptr || legacySettings == nullptr)
    return false;

  bool migrated = false;

  // 1) 仅当 .telemetry 尚无合法 clientId 且旧 .settings 存在合法 UUID 时执行一次性无损迁移
  const auto existingTelemetryId = telemetryProps->getValue(kClientIdKey).trim();
  if (!isValidUuidString(existingTelemetryId)) {
    const auto legacyId = legacySettings->getValue(kClientIdKey).trim();
    if (isValidUuidString(legacyId)) {
      telemetryProps->setValue(kClientIdKey, legacyId);
      migrated = true;
    }
  }

  // 2) 若 .telemetry 尚无 lastPingUtcDay，顺带继承旧 .settings 中的当日去重记录
  if (telemetryProps->getValue(kLastPingUtcDayKey).trim().isEmpty()) {
    const auto legacyDay = legacySettings->getValue(kLastPingUtcDayKey).trim();
    if (legacyDay.isNotEmpty()) {
      telemetryProps->setValue(kLastPingUtcDayKey, legacyDay);
      migrated = true;
    }
  }

  if (migrated)
    telemetryProps->saveIfNeeded();

  // 绝不向 legacySettings 写入任何 telemetry.* 键；历史遗留键将在 sanitizeLegacySettings() 中自然清理
  return migrated;
}

// --------------------------------------------------
// client_id 与 UTC 去重日期持久化
// --------------------------------------------------
juce::String TelemetryClient::GetOrCreateClientId(juce::PropertiesFile* settings) {
  if (settings != nullptr) {
    if (settings->containsKey(kClientIdKey)) {
      const auto existing = settings->getValue(kClientIdKey).trim();
      if (isValidUuidString(existing))
        return existing;
    }
    const auto id = juce::Uuid().toString();
    settings->setValue(kClientIdKey, id);
    settings->saveIfNeeded();
    return id;
  }
  return juce::Uuid().toString();
}

juce::String TelemetryClient::GetLastPingUtcDay(juce::PropertiesFile* settings,
                                                bool isPlugin) {
  if (settings == nullptr)
    return {};
  const char* key = isPlugin ? kLastPluginPingDayKey : kLastPingUtcDayKey;
  return settings->getValue(key).trim();
}

juce::String TelemetryClient::GetLastPingChannel(juce::PropertiesFile* settings) {
  if (settings == nullptr)
    return {};
  return SanitizeChannel(settings->getValue(kLastPingChannelKey));
}

void TelemetryClient::PersistLastPingUtcDay(juce::PropertiesFile* settings,
                                            bool isPlugin,
                                            const juce::String& utcDay) {
  if (settings == nullptr || utcDay.isEmpty())
    return;
  const char* key = isPlugin ? kLastPluginPingDayKey : kLastPingUtcDayKey;
  if (settings->getValue(key).trim() == utcDay)
    return;
  settings->setValue(key, utcDay);
  settings->saveIfNeeded();
}

void TelemetryClient::PersistStandalonePingSuccess(const juce::File& targetFile,
                                                   const juce::String& utcDay,
                                                   const juce::String& channel) {
  if (utcDay.isEmpty())
    return;
  std::lock_guard<std::mutex> ioLock(getTelemetryFileIoMutex());
  const auto opts = MakeTelemetryFileOptions();
  auto props = (targetFile != juce::File{})
                   ? std::make_unique<juce::PropertiesFile>(targetFile, opts)
                   : std::make_unique<juce::PropertiesFile>(opts);
  bool changed = false;
  const auto prevDay = props->getValue(kLastPingUtcDayKey).trim();
  if (prevDay.isEmpty() || utcDay >= prevDay) {
    if (prevDay != utcDay) {
      props->setValue(kLastPingUtcDayKey, utcDay);
      changed = true;
    }
    const auto cleanChannel = SanitizeChannel(channel);
    const auto prevChannel  = SanitizeChannel(props->getValue(kLastPingChannelKey));
    if (prevDay != utcDay || CanUpgradeChannel(prevChannel, cleanChannel)) {
      props->setValue(kLastPingChannelKey, cleanChannel);
      changed = true;
    }
  }
  if (changed)
    props->saveIfNeeded();
}

void TelemetryClient::PersistPluginPingUtcDay(const juce::String& utcDay,
                                              const juce::File& targetFile) {
  if (utcDay.isEmpty())
    return;
  std::lock_guard<std::mutex> ioLock(getTelemetryFileIoMutex());
  const auto opts = MakeTelemetryFileOptions();
  auto props = (targetFile != juce::File{})
                   ? std::make_unique<juce::PropertiesFile>(targetFile, opts)
                   : std::make_unique<juce::PropertiesFile>(opts);
  PersistLastPingUtcDay(props.get(), /*isPlugin=*/true, utcDay);
}

// --------------------------------------------------
// 收集系统信息（UI 快照 + 后台组装）
// --------------------------------------------------
TelemetryClient::UiSnapshot TelemetryClient::CaptureUiSnapshot(
    juce::PropertiesFile* settings,
    bool isPlugin,
    const juce::String& channel) {
  UiSnapshot snap;
  snap.clientId = GetOrCreateClientId(settings);
  snap.isPlugin = isPlugin;
  snap.channel  = SanitizeChannel(channel);
  snap.hostName = isPlugin ? juce::PluginHostType{}.getHostDescription()
                           : juce::String("Standalone");
  if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) {
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    snap.displayCount    = displays.displays.size();
    if (displays.getPrimaryDisplay() != nullptr) {
      const auto area      = displays.getPrimaryDisplay()->userArea;
      snap.primaryDisplayW = area.getWidth();
      snap.primaryDisplayH = area.getHeight();
    }
  }
  return snap;
}

juce::var TelemetryClient::BuildSystemInfoPayload(const UiSnapshot& snap) {
  using juce::SystemStats;

  juce::DynamicObject::Ptr obj = new juce::DynamicObject();

  const auto validClientId =
      isValidUuidString(snap.clientId) ? snap.clientId : juce::Uuid().toString();
  obj->setProperty("client_id", validClientId);

  obj->setProperty("version",
                   sanitizeProtocolText(juce::String(JucePlugin_VersionString), 64, "0.0.0"));

#if defined(CMAKE_BUILD_TYPE)
  obj->setProperty("build_type",
                   sanitizeProtocolText(juce::String(CMAKE_BUILD_TYPE).toLowerCase(), 64, "release"));
#else
 #ifdef NDEBUG
  obj->setProperty("build_type", "release");
 #else
  obj->setProperty("build_type", "debug");
 #endif
#endif

#if JUCE_WINDOWS
  obj->setProperty("platform", "win-x64");
#elif JUCE_MAC
  obj->setProperty("platform", "macos");
#elif JUCE_LINUX
  obj->setProperty("platform", "linux");
#else
  obj->setProperty("platform", "unknown");
#endif

  obj->setProperty("os",
                   sanitizeProtocolText(SystemStats::getOperatingSystemName(), 128, "Unknown OS"));

  {
    const auto vendor = SystemStats::getCpuVendor();
    const auto model  = SystemStats::getCpuModel();
    juce::String cpuDesc;
    if (vendor.isNotEmpty() && model.isNotEmpty())
      cpuDesc = vendor + " " + model;
    else if (vendor.isNotEmpty())
      cpuDesc = vendor;
    else
      cpuDesc = model;
    obj->setProperty("cpu_desc", sanitizeProtocolText(cpuDesc, 256));
  }
  obj->setProperty("cpu_cores", SystemStats::getNumCpus());
  obj->setProperty("ram_mb",
                   static_cast<int>(SystemStats::getMemorySizeInMegabytes()));

  obj->setProperty("plugin_mode", snap.isPlugin ? "plugin" : "standalone");
  obj->setProperty("host_name", sanitizeProtocolText(snap.hostName, 128));

  const auto cleanChannel = SanitizeChannel(snap.channel);
  if (cleanChannel.isNotEmpty())
    obj->setProperty("channel", cleanChannel);

  obj->setProperty("display_count", snap.displayCount);
  if (snap.primaryDisplayW > 0 && snap.primaryDisplayH > 0) {
    obj->setProperty("primary_display_w", snap.primaryDisplayW);
    obj->setProperty("primary_display_h", snap.primaryDisplayH);
  }

  obj->setProperty("source_tag",
                   sanitizeProtocolText(juce::String(JucePlugin_Manufacturer), 256));
  obj->setProperty("system_locale",
                   sanitizeProtocolText(
                       SystemStats::getUserLanguage() + "_" + SystemStats::getUserRegion(),
                       64));
  obj->setProperty("timezone_offset_min",
                   juce::Time::getCurrentTime().getUTCOffsetSeconds() / 60);

  return juce::var(obj.get());
}

juce::var TelemetryClient::BuildPayloadForTesting(const juce::String& clientId,
                                                  bool isPlugin,
                                                  const juce::String& channel,
                                                  const juce::String& hostName) {
  UiSnapshot snap;
  snap.clientId        = clientId;
  snap.isPlugin        = isPlugin;
  snap.channel         = SanitizeChannel(channel);
  snap.hostName        = hostName.isNotEmpty()
                             ? hostName
                             : (isPlugin ? juce::String("TestDAW") : juce::String("Standalone"));
  snap.displayCount    = 1;
  snap.primaryDisplayW = 1920;
  snap.primaryDisplayH = 1080;
  return BuildSystemInfoPayload(snap);
}

juce::var TelemetryClient::CollectSystemInfo(juce::PropertiesFile* settings,
                                             bool isPlugin,
                                             const juce::String& channel) {
  return BuildSystemInfoPayload(CaptureUiSnapshot(settings, isPlugin, channel));
}

bool TelemetryClient::SendSerializedPost(const std::shared_ptr<WorkerState>& state,
                                         const juce::URL& url,
                                         const juce::String& body) {
  if (state == nullptr || state->stop.load(std::memory_order_acquire))
    return false;

  const auto postUrl = url.withPOSTData(body);
  auto webStream     = std::make_unique<juce::WebInputStream>(postUrl, true);
  webStream->withConnectionTimeout(5000)
            .withExtraHeaders(
                "Content-Type: application/json\r\n"
                "Accept: application/json\r\n")
            .withCustomRequestCommand("POST");

  {
    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->stop.load(std::memory_order_acquire))
      return false;
    state->activeStream = webStream.get();
  }

  struct ActiveStreamGuard {
    const std::shared_ptr<WorkerState>& st;
    juce::WebInputStream* raw;
    ~ActiveStreamGuard() {
      std::lock_guard<std::mutex> lock(st->mutex);
      if (st->activeStream == raw)
        st->activeStream = nullptr;
    }
  } streamGuard{state, webStream.get()};

  if (webStream->connect(nullptr) && !webStream->isError()
      && !state->stop.load(std::memory_order_acquire)) {
    const int statusCode = webStream->getStatusCode();
    webStream->readEntireStreamAsString();
    return statusCode >= 200 && statusCode < 300;
  }
  return false;
}

bool TelemetryClient::EnqueueTask(
    std::function<void(const std::shared_ptr<WorkerState>&)> fn) {
  if (state_ == nullptr)
    return false;

  std::lock_guard<std::mutex> lock(state_->mutex);
  if (state_->stop.load(std::memory_order_acquire))
    return false;

  if (!state_->started) {
    state_->started = true;
    auto st         = state_;
    workerThread_   = std::thread([st]() { WorkerLoop(st); });
  }

  auto st = state_;
  state_->tasks.emplace_back([st, fn = std::move(fn)]() { fn(st); });
  state_->cv.notify_one();
  return true;
}

void TelemetryClient::PostJsonAsync(const juce::URL& url,
                                    const juce::var& json) {
  if (!IsEnabled())
    return;
  const auto body = juce::JSON::toString(json, false);
  EnqueueTask([url, body](const std::shared_ptr<WorkerState>& st) {
    SendSerializedPost(st, url, body);
  });
}

void TelemetryClient::WorkerLoop(std::shared_ptr<WorkerState> state) {
  while (state != nullptr) {
    std::function<void()> task;
    {
      std::unique_lock<std::mutex> lock(state->mutex);
      state->cv.wait(lock, [&state]() {
        return state->stop.load(std::memory_order_acquire) || !state->tasks.empty();
      });
      if (state->stop.load(std::memory_order_acquire))
        return;
      task = std::move(state->tasks.front());
      state->tasks.pop_front();
    }
    task();
  }
}

void TelemetryClient::SendStartupPing(juce::PropertiesFile* settings,
                                      bool isPlugin,
                                      const juce::String& channel,
                                      PingSuccessCallback onSuccess) {
  SendDailyActivePing(settings, isPlugin, channel, std::move(onSuccess));
}

bool TelemetryClient::SendDailyActivePing(juce::PropertiesFile* settings,
                                          bool isPlugin,
                                          const juce::String& channel,
                                          PingSuccessCallback onSuccess) {
  if (!IsEnabled())
    return false;

  // 插件模式禁止使用进程级静态 workerThread_（防 FreeLibrary LdrpLoaderLock），
  // 统一由 PluginEditor 独占的 PluginTelemetrySession 执行安全上报。
  if (isPlugin)
    return false;

  const auto nowMs        = GetCurrentEpochMs();
  const auto todayUtc     = FormatUtcDay(nowMs);
  const auto cleanChannel = SanitizeChannel(channel);

  const auto persistedDay     = GetLastPingUtcDay(settings, /*isPlugin=*/false);
  const auto persistedChannel = GetLastPingChannel(settings);

  // 1) 磁盘级 NTP 时钟回拨守卫 & 同日去重（允许 steam_resident -> steam_active 单调晋升）
  if (persistedDay.isNotEmpty() && todayUtc < persistedDay)
    return false;
  if (persistedDay == todayUtc && !CanUpgradeChannel(persistedChannel, cleanChannel))
    return false;

  // 2) 内存级在途互斥 + NTP 回拨守卫 + 有界退避重试（每日 <=3 次，间隔 >=5 min）
  {
    std::lock_guard<std::mutex> dlock(dedupMutex_);
    if (inFlight_)
      return false;

    if (succeededDay_.isNotEmpty() && todayUtc < succeededDay_)
      return false;

    if (succeededDay_ == todayUtc) {
      if (!CanUpgradeChannel(succeededChannel_, cleanChannel))
        return false;
    }

    if (attemptDay_ != todayUtc || attemptChannel_ != cleanChannel) {
      attemptDay_          = todayUtc;
      attemptChannel_      = cleanChannel;
      failedAttemptsToday_ = 0;
      lastAttemptEpochMs_  = 0;
    }

    if (failedAttemptsToday_ >= kMaxStandaloneAttemptsPerDay)
      return false;

    if (failedAttemptsToday_ > 0 && (nowMs - lastAttemptEpochMs_) < kRetryBackoffMs)
      return false;

    inFlight_           = true;
    lastAttemptEpochMs_ = nowMs;
  }

  // UI 线程仅拍轻量快照 + 按值记录目标 .telemetry 文件路径（零原始指针跨线程）
  const auto snap = CaptureUiSnapshot(settings, /*isPlugin=*/false, cleanChannel);
  const juce::File targetFile =
      (settings != nullptr) ? settings->getFile() : juce::File{};

  TransportHook hook;
  {
    std::lock_guard<std::mutex> hlock(testHookMutex_);
    hook = testTransportHook_;
  }

  // 测试钩子路径：同步执行并按真实返回值决定是否落盘或计入退避重试
  if (hook) {
    const auto payload = BuildSystemInfoPayload(snap);
    const auto body    = juce::JSON::toString(payload, false);
    const bool ok      = hook(juce::String(kEndpointUrl), body);
    {
      std::lock_guard<std::mutex> dlock(dedupMutex_);
      inFlight_ = false;
      if (ok) {
        succeededDay_        = todayUtc;
        succeededChannel_    = cleanChannel;
        failedAttemptsToday_ = 0;
      } else {
        ++failedAttemptsToday_;
      }
    }
    if (ok) {
      if (settings != nullptr) {
        settings->setValue(kLastPingUtcDayKey, todayUtc);
        settings->setValue(kLastPingChannelKey, cleanChannel);
        settings->saveIfNeeded();
      } else {
        PersistStandalonePingSuccess(targetFile, todayUtc, cleanChannel);
      }
      if (onSuccess)
        onSuccess(todayUtc, cleanChannel);
    }
    return ok;
  }

  // 生产异步路径：仅在 HTTP 2xx 成功后落盘 lastPingUtcDay + lastPingChannel；失败自动退避等待重试
  const auto url = juce::URL(kEndpointUrl);
  const bool enqueued = EnqueueTask([this,
               url,
               snap = std::move(snap),
               todayUtc,
               cleanChannel,
               targetFile,
               onSuccess = std::move(onSuccess)](const std::shared_ptr<WorkerState>& st) {
    const auto payload = BuildSystemInfoPayload(snap);
    const auto body    = juce::JSON::toString(payload, false);
    const bool ok      = SendSerializedPost(st, url, body);

    {
      std::lock_guard<std::mutex> dlock(dedupMutex_);
      inFlight_ = false;
      if (ok) {
        succeededDay_        = todayUtc;
        succeededChannel_    = cleanChannel;
        failedAttemptsToday_ = 0;
      } else {
        ++failedAttemptsToday_;
      }
    }

    if (ok) {
      PersistStandalonePingSuccess(targetFile, todayUtc, cleanChannel);
      if (onSuccess) {
        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) {
          juce::MessageManager::callAsync([onSuccess, todayUtc, cleanChannel]() {
            onSuccess(todayUtc, cleanChannel);
          });
        } else {
          onSuccess(todayUtc, cleanChannel);
        }
      }
    }
  });
  if (!enqueued) {
    std::lock_guard<std::mutex> dlock(dedupMutex_);
    inFlight_ = false;
    return false;
  }
  return true;
}

}  // namespace network
}  // namespace y2k
