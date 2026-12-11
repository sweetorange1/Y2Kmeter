// ==========================================================
// source/network/TelemetryClient.cpp
//   匿名遥测客户端实现（含 P01 跨 UTC 日去重、万级抖动与安全插件遥测）。
//
//   关键实现细节：
//     · client_id 在首次运行时由 juce::Uuid() 生成（32 位小写十六进制），
//       存储到 PropertiesFile 的 "telemetry.clientId" key。
//     · 系统信息采集严格限定为无个人身份信息的元数据：
//       操作系统名/版本、CPU 型号/核心数、宿主名称、版本号、
//       构建类型、屏幕数量、安装来源标记与 channel 渠道标记。
//     · 绝不收集：用户名、主机名、IP、MAC、硬盘序列号、音频路径或内容。
//     · Standalone 后台发送走常驻 workerThread_（退出时由 Shutdown() 安全回收）；
//     · VST3/AU 插件上报走 Editor 作用域独占的 PluginTelemetrySession：
//       Windows 采用 WinHTTP WINHTTP_FLAG_ASYNC（1.5s 超时 + CancelEvent 即刻中断
//       + 等待 HANDLE_CLOSING 回调收口后确定性 join），macOS 采用可取消 WebInputStream，
//       全程零 .detach()、零静态析构 join()，杜绝 FreeLibrary LdrpLoaderLock 死锁。
// ==========================================================

#include "TelemetryClient.h"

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
constexpr const char* kLastPluginPingDayKey  = "telemetry.lastPluginPingUtcDay";
constexpr juce::int64 kMillisPerDay          = 86400000LL;
constexpr int         kMaxPluginAttemptsDay  = 3;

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
                               reinterpret_cast<DWORD_PTR>(&ctx))) {
          if (waitStep(kTimeoutMs + 500)) {
            ResetEvent(ctx.hStepEvent);
            if (WinHttpReceiveResponse(hRequest, nullptr)) {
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
                                        uint64_t sessionRandomSalt) {
  clientId_          = clientId;
  lastPingUtcDay_    = persistedLastPingUtcDay.trim();
  sessionRandomSalt_ = sessionRandomSalt;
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
                                          bool sustainedAudioActivity) {
  syncUtcDay(nowEpochMs);

  if (windowVisible || sustainedAudioActivity)
    hadRealActivityToday_.store(true, std::memory_order_release);

  if (lastPingUtcDay_ == currentUtcDay_)
    return false;

  if (!hadRealActivityToday_.load(std::memory_order_acquire))
    return false;

  const juce::int64 elapsedSinceMidnightSec =
      (nowEpochMs - dayStartEpochMs_) / 1000LL;
  return elapsedSinceMidnightSec >= static_cast<juce::int64>(todayJitterSeconds_);
}

void DailyActivityScheduler::markPingSentForDay(const juce::String& utcDay) {
  lastPingUtcDay_ = utcDay.trim();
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
  std::shared_ptr<std::atomic<bool>> aliveFlag{std::make_shared<std::atomic<bool>>(true)};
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
    if (aliveFlag != nullptr)
      aliveFlag->store(false, std::memory_order_release);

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

  bool startRequest(const juce::String& urlStr,
                    const juce::String& jsonBody,
                    const juce::String& utcDay,
                    bool persistOnAsyncSuccess) {
    cancelAndJoin();

    {
      std::lock_guard<std::mutex> lock(mutex);
      cancelRequested.store(false, std::memory_order_release);
      succeeded.store(false, std::memory_order_release);
      finished.store(false, std::memory_order_release);
      aliveFlag    = std::make_shared<std::atomic<bool>>(true);
      targetUtcDay = utcDay;
#if JUCE_WINDOWS
      if (hCancelEvent != nullptr)
        ResetEvent(hCancelEvent);
#endif
    }

    auto aliveCopy = aliveFlag;
    const std::string utf8Body = jsonBody.toStdString();

    std::lock_guard<std::mutex> lock(mutex);
    worker = std::thread([this, urlStr, utf8Body, utcDay, persistOnAsyncSuccess, aliveCopy]() {
      bool ok = false;

      // 优先检查测试注入传输钩子（仅用于单测，生产始终为 nullptr）
      TelemetryClient::TransportHook hook;
      {
        auto& tc = TelemetryClient::GetInstance();
        std::lock_guard<std::mutex> hlock(tc.testHookMutex_);
        hook = tc.testTransportHook_;
      }

      if (hook) {
        if (!cancelRequested.load(std::memory_order_acquire))
          ok = hook(urlStr, juce::String::fromUTF8(utf8Body.data(), static_cast<int>(utf8Body.size())));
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

      if (ok && !cancelRequested.load(std::memory_order_acquire)) {
        succeeded.store(true, std::memory_order_release);
        if (persistOnAsyncSuccess && utcDay.isNotEmpty()
            && juce::MessageManager::getInstanceWithoutCreating() != nullptr) {
          juce::MessageManager::callAsync([aliveCopy, utcDay]() {
            if (aliveCopy == nullptr || !aliveCopy->load(std::memory_order_acquire))
              return;
            TelemetryClient::PersistPluginPingUtcDay(utcDay);
          });
        }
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
  if (TelemetryClient::GetLastPingUtcDay(telemetrySettings, /*isPlugin=*/true) == todayUtc)
    return false;

  if (!tryReservePluginAttemptForDay(todayUtc))
    return false;

  const auto effectiveChannel = channel.isNotEmpty()
                                    ? TelemetryClient::SanitizeChannel(channel)
                                    : juce::String(channels::kWebPlugin);
  const auto snap    = TelemetryClient::CaptureUiSnapshot(telemetrySettings,
                                                          /*isPlugin=*/true,
                                                          effectiveChannel);
  const auto payload = TelemetryClient::BuildSystemInfoPayload(snap);
  const auto body    = juce::JSON::toString(payload, false);
  const auto url     = endpointUrlOverride.isNotEmpty()
                           ? endpointUrlOverride
                           : juce::String(TelemetryClient::kEndpointUrl);

  return impl_->startRequest(url, body, todayUtc, /*persistOnAsyncSuccess=*/true);
}

bool PluginTelemetrySession::startDirectRequestForTesting(const juce::String& url,
                                                          const juce::String& jsonBody) {
  return impl_->startRequest(url, jsonBody, {}, /*persistOnAsyncSuccess=*/false);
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

void TelemetryClient::LoadFromRegistry() {
#if JUCE_WINDOWS
  HKEY hKey = nullptr;
  if (RegOpenKeyExA(HKEY_CURRENT_USER,
        "Software\\iisaacbeats\\Y2Kmeter", 0, KEY_READ, &hKey)
      == ERROR_SUCCESS) {
    DWORD value = 0;
    DWORD size  = sizeof(value);
    if (RegQueryValueExA(hKey, "TelemetryEnabled", nullptr, nullptr,
          reinterpret_cast<LPBYTE>(&value), &size) == ERROR_SUCCESS) {
      SetEnabled(value != 0);
    } else {
      SetEnabled(false);
    }
    RegCloseKey(hKey);
  } else {
    SetEnabled(false);
  }
#else
  // macOS / 非 Windows 平台：从 Y2Kmeter.uiPrefs.xml 读取偏好（未显式关闭时默认 true，
  // 与 Windows 安装包默认写入 TelemetryEnabled=1 的 opt-out 行为一致，确保 macOS 更新检查与遥测正常工作）。
  auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
 #if JUCE_MAC
  dir = dir.getChildFile("Application Support");
 #endif
  const auto prefsFile = dir.getChildFile("Y2Kmeter.uiPrefs.xml");
  bool enabledPref = true;
  if (prefsFile.existsAsFile()) {
    if (auto xml = juce::parseXML(prefsFile)) {
      if (xml->hasTagName("Y2KUiPrefs")) {
        if (xml->hasAttribute("telemetryEnabled"))
          enabledPref = xml->getBoolAttribute("telemetryEnabled", true);
        else if (xml->hasAttribute("TelemetryEnabled"))
          enabledPref = xml->getBoolAttribute("TelemetryEnabled", true);
      }
    }
  }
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
  inMemoryLastStandaloneDay_.clear();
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
// 万级 DAU UTC 00:00 防雪崩抖动：clientId + utcDay 确定性哈希 + 会话盐 → [0, 3600] 秒
// --------------------------------------------------
int TelemetryClient::computeDailyJitterSeconds(const juce::String& clientId,
                                               const juce::String& utcDay,
                                               uint64_t sessionRandomSalt,
                                               int maxJitterSeconds) noexcept {
  if (maxJitterSeconds <= 0)
    return 0;

  // FNV-1a 64-bit over (clientId + "|" + utcDay)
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
// channel 严格白名单清洗（与服务端 telemetry-contract.mjs 完全对齐）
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

juce::PropertiesFile::Options TelemetryClient::MakePluginTelemetryFileOptions() {
  juce::PropertiesFile::Options opts;
  opts.applicationName     = "Y2Kmeter";
  opts.filenameSuffix      = ".telemetry";
  opts.folderName          = "";
  opts.osxLibrarySubFolder = "Application Support";
  opts.storageFormat       = juce::PropertiesFile::storeAsXML;
  return opts;
}

void TelemetryClient::PersistPluginPingUtcDay(const juce::String& utcDay) {
  if (utcDay.isEmpty())
    return;
  juce::PropertiesFile props(MakePluginTelemetryFileOptions());
  PersistLastPingUtcDay(&props, /*isPlugin=*/true, utcDay);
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

  // 匿名 client_id
  const auto validClientId =
      isValidUuidString(snap.clientId) ? snap.clientId : juce::Uuid().toString();
  obj->setProperty("client_id", validClientId);

  // 软件版本
  obj->setProperty("version",
                   sanitizeProtocolText(juce::String(JucePlugin_VersionString), 64, "0.0.0"));

  // 构建类型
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

  // 平台
#if JUCE_WINDOWS
  obj->setProperty("platform", "win-x64");
#elif JUCE_MAC
  obj->setProperty("platform", "macos");
#elif JUCE_LINUX
  obj->setProperty("platform", "linux");
#else
  obj->setProperty("platform", "unknown");
#endif

  // 操作系统
  obj->setProperty("os",
                   sanitizeProtocolText(SystemStats::getOperatingSystemName(), 128, "Unknown OS"));

  // CPU 信息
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

  // 物理内存 (MB)
  obj->setProperty("ram_mb",
                   static_cast<int>(SystemStats::getMemorySizeInMegabytes()));

  // 运行模式与宿主名称
  obj->setProperty("plugin_mode", snap.isPlugin ? "plugin" : "standalone");
  obj->setProperty("host_name", sanitizeProtocolText(snap.hostName, 128));

  // 可选渠道标记（P01 契约白名单；非空时显式写入，为空时省略以保持旧版兼容）
  const auto cleanChannel = SanitizeChannel(snap.channel);
  if (cleanChannel.isNotEmpty())
    obj->setProperty("channel", cleanChannel);

  // 显示器数量与主屏分辨率
  obj->setProperty("display_count", snap.displayCount);
  if (snap.primaryDisplayW > 0 && snap.primaryDisplayH > 0) {
    obj->setProperty("primary_display_w", snap.primaryDisplayW);
    obj->setProperty("primary_display_h", snap.primaryDisplayH);
  }

  // 安装来源标记
  obj->setProperty("source_tag",
                   sanitizeProtocolText(juce::String(JucePlugin_Manufacturer), 256));

  // 语言/地区
  obj->setProperty("system_locale",
                   sanitizeProtocolText(
                       SystemStats::getUserLanguage() + "_" + SystemStats::getUserRegion(),
                       64));

  // 时区偏移（分钟）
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

void TelemetryClient::EnqueueTask(
    std::function<void(const std::shared_ptr<WorkerState>&)> fn) {
  if (state_ == nullptr)
    return;

  std::lock_guard<std::mutex> lock(state_->mutex);
  if (state_->stop.load(std::memory_order_acquire))
    return;

  if (!state_->started) {
    state_->started = true;
    auto st         = state_;
    workerThread_   = std::thread([st]() { WorkerLoop(st); });
  }

  auto st = state_;
  state_->tasks.emplace_back([st, fn = std::move(fn)]() { fn(st); });
  state_->cv.notify_one();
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
                                      const juce::String& channel) {
  SendDailyActivePing(settings, isPlugin, channel);
}

bool TelemetryClient::SendDailyActivePing(juce::PropertiesFile* settings,
                                          bool isPlugin,
                                          const juce::String& channel) {
  if (!IsEnabled())
    return false;

  // 插件模式禁止使用进程级静态 workerThread_（防 FreeLibrary LdrpLoaderLock），
  // 统一由 PluginEditor 独占的 PluginTelemetrySession 执行安全上报。
  if (isPlugin)
    return false;

  const auto todayUtc = FormatUtcDay(GetCurrentEpochMs());

  // UTC 自然日去重（持久化 + 内存双层防抖，避免频繁重启或定时器竞态重复发送）
  if (GetLastPingUtcDay(settings, /*isPlugin=*/false) == todayUtc)
    return false;

  {
    std::lock_guard<std::mutex> dlock(dedupMutex_);
    if (inMemoryLastStandaloneDay_ == todayUtc)
      return false;
    inMemoryLastStandaloneDay_ = todayUtc;
  }

  const auto snap = CaptureUiSnapshot(settings, /*isPlugin=*/false, channel);
  PersistLastPingUtcDay(settings, /*isPlugin=*/false, todayUtc);

  TransportHook hook;
  {
    std::lock_guard<std::mutex> hlock(testHookMutex_);
    hook = testTransportHook_;
  }
  if (hook) {
    const auto payload = BuildSystemInfoPayload(snap);
    const auto body    = juce::JSON::toString(payload, false);
    hook(juce::String(kEndpointUrl), body);
    return true;
  }

  const auto url = juce::URL(kEndpointUrl);
  EnqueueTask([url, snap = std::move(snap)](const std::shared_ptr<WorkerState>& st) {
    const auto payload = BuildSystemInfoPayload(snap);
    const auto body    = juce::JSON::toString(payload, false);
    SendSerializedPost(st, url, body);
  });
  return true;
}

}  // namespace network
}  // namespace y2k
