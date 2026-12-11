// ==========================================================
// source/network/TelemetryClient.h
//   匿名遥测客户端——启动心跳、跨 UTC 日真实活跃心跳与安全插件上报。
//
//   P01 升级要点：
//     1. 协议支持可选 channel 字段（web_standalone / web_plugin /
//        steam_active / steam_resident / unknown），100% 兼容服务端 v1 契约。
//     2. 按 UTC 自然日去重（lastPingUtcDay / lastPluginPingUtcDay），并按
//        client_id + UTC 日期 + 会话盐计算 [0, 3600] 秒抖动，消除万级 DAU
//        UTC 00:00 并发雪崩。
//     3. DailyActivityScheduler 严守「零假活跃」红线：仅当窗口可见、或收到
//        >-60 dBFS 连续 >=3 秒非静音音频、或用户操作托盘/快捷键时才允许跨日补报。
//     4. PluginTelemetrySession 为 Editor 生命周期独占的短寿命异步请求器：
//        · 仅在用户打开插件 UI（PluginEditor）时触发，绝不在 DAW 扫描期运行；
//        · Windows 走 WinHTTP WINHTTP_FLAG_ASYNC（1.5s 短超时 + 事件即刻取消 +
//          等待 HANDLE_CLOSING 后安全 join），macOS 走可取消 WebInputStream；
//        · 零 .detach()、零静态单例析构 join()，杜绝 FreeLibrary LdrpLoaderLock 死锁。
// ==========================================================

#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace y2k {
namespace network {

namespace channels {
inline constexpr const char* kWebStandalone = "web_standalone";
inline constexpr const char* kWebPlugin     = "web_plugin";
inline constexpr const char* kSteamActive   = "steam_active";
inline constexpr const char* kSteamResident = "steam_resident";
inline constexpr const char* kUnknown       = "unknown";
}  // namespace channels

// ==========================================================
// DailyActivityScheduler
//   Standalone 常驻进程跨 UTC 日真实活跃门禁 + 抖动调度器（纯确定性，可单测）。
// ==========================================================
class DailyActivityScheduler {
public:
  static constexpr float  kAudioActivityThresholdDb = -60.0f;
  static constexpr double kAudioSustainedSeconds    = 3.0;
  static constexpr int    kMaxDailyJitterSeconds    = 3600;

  void initialize(const juce::String& clientId,
                  const juce::String& persistedLastPingUtcDay,
                  juce::int64 nowEpochMs,
                  uint64_t sessionRandomSalt = 0);

  // 用户交互（托盘点击/菜单、全局快捷键、二次唤起等）
  void recordUserInteraction(juce::int64 nowEpochMs);

  // 音频线程已判定 >=3 秒持续非静音信号（>-60 dBFS）后，UI 侧同步消费并登记
  void recordSustainedAudioActivity(juce::int64 nowEpochMs);

  // 直接按采样块/轮询周期喂入 RMS（dBFS）与时长（秒），用于纯单测与精确时长门控
  void observeAudioRms(float rmsDb, double elapsedSeconds, juce::int64 nowEpochMs);

  // 60 秒低频心跳评估：处理 UTC 跨日切换、融合窗口可见/音频活跃信号并检查抖动窗口。
  // 返回 true 表示当前 UTC 日已满足真实活跃且已过抖动延迟，调用方应发送 1 次跨日心跳。
  bool evaluateTick(juce::int64 nowEpochMs,
                    bool windowVisible,
                    bool sustainedAudioActivity = false);

  // 心跳发出后记录已完成该 UTC 日上报，防当日重复发送
  void markPingSentForDay(const juce::String& utcDay);

  const juce::String& getCurrentUtcDay() const noexcept { return currentUtcDay_; }
  const juce::String& getLastPingUtcDay() const noexcept { return lastPingUtcDay_; }
  bool hadRealActivityToday() const noexcept {
    return hadRealActivityToday_.load(std::memory_order_acquire);
  }
  int getTodayJitterSeconds() const noexcept { return todayJitterSeconds_; }
  double getAccumulatedAudioSeconds() const noexcept { return accumulatedAudioSec_; }

private:
  void syncUtcDay(juce::int64 nowEpochMs);

  juce::String      clientId_;
  juce::String      currentUtcDay_;
  juce::String      lastPingUtcDay_;
  uint64_t          sessionRandomSalt_ = 0;
  juce::int64       dayStartEpochMs_   = 0;
  int               todayJitterSeconds_ = 0;
  double            accumulatedAudioSec_ = 0.0;
  std::atomic<bool> hadRealActivityToday_{false};
};

// ==========================================================
// PluginTelemetrySession
//   Editor 作用域独占的插件遥测异步会话（VST3/AU）。
//   · Windows：WinHTTP WINHTTP_FLAG_ASYNC + 短超时 + CancelEvent 即刻中断 +
//     等待 HANDLE_CLOSING 后在 ~Editor 中确定性 join；
//   · macOS / 其他：可取消 juce::WebInputStream，在 ~Editor 中取消并 join；
//   · 零静态线程、零 .detach()，在 FreeLibrary / DllMain 前 100% 收口完毕。
// ==========================================================
class PluginTelemetrySession {
public:
  PluginTelemetrySession();
  ~PluginTelemetrySession();

  PluginTelemetrySession(const PluginTelemetrySession&) = delete;
  PluginTelemetrySession& operator=(const PluginTelemetrySession&) = delete;

  // 在插件 Editor 打开时调用：按 .telemetry 中的 lastPluginPingUtcDay 每日最多发 1 次。
  // 若未授权、当日已上报或已达进程内离线重试上限，不启任何线程并立即返回 false。
  bool startIfDue(juce::PropertiesFile* telemetrySettings,
                  const juce::String& channel = channels::kWebPlugin,
                  const juce::String& endpointUrlOverride = {});

  // 直接发起一次真实异步 POST（供 50x 快速启停/停滞 HTTP 压测验证 WinHTTP 取消与零死锁）
  bool startDirectRequestForTesting(const juce::String& url,
                                    const juce::String& jsonBody);

  // 立即取消在途请求并安全回收工作线程（幂等，~PluginTelemetrySession 自动调用）
  void cancelAndJoin() noexcept;

  bool didSucceed() const noexcept;
  bool isFinished() const noexcept;
  juce::String getTargetUtcDay() const;

  static void ResetProcessDailyAttemptCapForTesting() noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// ==========================================================
// TelemetryClient
// ==========================================================
class TelemetryClient {
public:
  using TransportHook =
      std::function<bool(const juce::String& url, const juce::String& jsonBody)>;

  static constexpr const char* kEndpointUrl =
      "https://iisaacbeats.cn/api/telemetry/ping";

  // 全局单例
  static TelemetryClient& GetInstance();

  // 禁止拷贝与移动（单例）
  TelemetryClient(const TelemetryClient&) = delete;
  TelemetryClient& operator=(const TelemetryClient&) = delete;

  // 读取遥测与更新检查授权状态：
  //   · Windows：读取 HKCU\Software\iisaacbeats\Y2Kmeter\TelemetryEnabled (REG_DWORD)
  //              值为 1 → 启用；值为 0 或键不存在 → 禁用
  //   · macOS / 非 Windows：读取用户目录下 Y2Kmeter.uiPrefs.xml 的 telemetryEnabled 属性
  //              （未设置时默认为 true，与 Windows 安装包默认开启行为一致）
  void LoadFromRegistry();

  // 查询是否已启用（线程安全）
  bool IsEnabled() const noexcept {
    return enabled_.load(std::memory_order_acquire);
  }

  // 进程退出前（main() 返回前，非 DllMain Loader-Lock 内）显式取消在途请求并安全回收后台线程
  void Shutdown() noexcept;

  // 发送启动心跳（异步，调用后立即返回）。
  //   · Standalone 模式按 UTC 日期去重并附加 channel 字段；
  //   · 插件模式请改用 PluginTelemetrySession（仅在打开 PluginEditor 时触发，不启静态线程）。
  void SendStartupPing(juce::PropertiesFile* settings,
                       bool isPlugin,
                       const juce::String& channel = {});

  // 发送跨 UTC 日真实活跃心跳（Standalone 常驻 / 休眠唤醒使用）。
  //   · 若未启用、isPlugin==true 或当日已发送，立即返回 false；
  //   · 否则持久化 lastPingUtcDay 并异步投递携带 channel 的心跳，返回 true。
  bool SendDailyActivePing(juce::PropertiesFile* settings,
                           bool isPlugin,
                           const juce::String& channel);

  // ---- 纯静态工具函数（UTC 日期 / 万级防雪崩抖动 / 渠道白名单 / 持久化）----
  static juce::String FormatUtcDay(juce::int64 epochMs);
  static juce::int64  UtcDayStartEpochMs(juce::int64 epochMs) noexcept;
  static int          computeDailyJitterSeconds(const juce::String& clientId,
                                                const juce::String& utcDay,
                                                uint64_t sessionRandomSalt = 0,
                                                int maxJitterSeconds = 3600) noexcept;
  static juce::String SanitizeChannel(const juce::String& channel);
  static juce::String GetOrCreateClientId(juce::PropertiesFile* settings);
  static juce::String GetLastPingUtcDay(juce::PropertiesFile* settings, bool isPlugin);
  static void         PersistLastPingUtcDay(juce::PropertiesFile* settings,
                                            bool isPlugin,
                                            const juce::String& utcDay);
  static juce::PropertiesFile::Options MakePluginTelemetryFileOptions();
  static void         PersistPluginPingUtcDay(const juce::String& utcDay);

  // ---- 测试注入钩子（默认空，对生产路径零副作用）----
  static juce::var BuildPayloadForTesting(const juce::String& clientId,
                                          bool isPlugin,
                                          const juce::String& channel,
                                          const juce::String& hostName = {});
  void SetEnabledForTesting(bool enabled) noexcept;
  void SetClockForTesting(std::function<juce::int64()> clockFn);
  void SetTransportHookForTesting(TransportHook hook);
  void ResetInMemoryDedupForTesting() noexcept;

private:
  friend class PluginTelemetrySession;

  TelemetryClient();
  ~TelemetryClient();

  void SetEnabled(bool enabled) noexcept;
  juce::int64 GetCurrentEpochMs() const;

  struct UiSnapshot {
    juce::String clientId;
    juce::String hostName;
    juce::String channel;
    int          displayCount    = 0;
    int          primaryDisplayW = 0;
    int          primaryDisplayH = 0;
    bool         isPlugin        = false;
  };

  static UiSnapshot CaptureUiSnapshot(juce::PropertiesFile* settings,
                                      bool isPlugin,
                                      const juce::String& channel);
  static juce::var  BuildSystemInfoPayload(const UiSnapshot& snap);
  static juce::var  CollectSystemInfo(juce::PropertiesFile* settings,
                                      bool isPlugin,
                                      const juce::String& channel = {});

  void PostJsonAsync(const juce::URL& url, const juce::var& json);

  struct WorkerState {
    std::mutex                        mutex;
    std::condition_variable           cv;
    std::deque<std::function<void()>> tasks;
    juce::WebInputStream*             activeStream = nullptr;
    std::atomic<bool>                 stop{false};
    bool                              started = false;
  };

  static bool SendSerializedPost(const std::shared_ptr<WorkerState>& state,
                                 const juce::URL& url,
                                 const juce::String& body);
  static void WorkerLoop(std::shared_ptr<WorkerState> state);
  void EnqueueTask(std::function<void(const std::shared_ptr<WorkerState>&)> fn);

  std::atomic<bool>            enabled_{false};
  std::shared_ptr<WorkerState> state_;
  std::thread                  workerThread_;

  mutable std::mutex           dedupMutex_;
  juce::String                 inMemoryLastStandaloneDay_;

  mutable std::mutex           testHookMutex_;
  std::function<juce::int64()> testClockFn_;
  TransportHook                testTransportHook_;
};

}  // namespace network
}  // namespace y2k
