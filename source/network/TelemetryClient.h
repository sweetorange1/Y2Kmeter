// ==========================================================
// source/network/TelemetryClient.h
//   匿名遥测客户端——启动心跳、跨 UTC 日真实活跃心跳与安全插件上报。
//
//   P01 Round 2 万级 DAU 加固要点：
//     1. 协议支持可选 channel 字段（web_standalone / web_plugin /
//        steam_active / steam_resident / unknown），与服务端单调渠道晋升契约对齐。
//     2. Standalone 与 VST3/AU 统一收敛到独立非云端文件 Y2Kmeter.telemetry
//        （不进入 Steam Auto-Cloud *.settings、不被导出预设克隆，并支持旧 .settings
//        UUID 一次性无损迁移）。
//     3. Windows 授权策略：注册表键存在时严格遵守 0/1；键缺失且为 Steam 构建
//        （y2k::steam::backendLinked()）时按 Y2Kmeter.uiPrefs.xml opt-out 默认启用，
//        消除纯 Steam Windows 新用户 100% 失明（同时 UpdateChecker 仍严格屏蔽外部更新）。
//     4. Standalone 仅在 HTTP 2xx 成功后落盘 lastPingUtcDay + lastPingChannel；
//        离线/网络失败走有界退避重试（每日 <=3 次，间隔 >=5 min）；同日允许
//        steam_resident -> steam_active 单调晋升补报 1 次防止跨后台双计。
//     5. DailyActivityScheduler 具备 NTP 时钟回拨守卫（currentUtcDay <= lastPingUtcDay）
//        与休眠唤醒大跳变（>10 min）二次抖动（[0, 300]s），防止千台休眠机齐射。
//     6. PluginTelemetrySession 将 BuildSystemInfoPayload（SystemStats）全部下沉至
//        后台线程，HTTP 2xx 后在工作线程内安全落盘 .telemetry，~Editor 零重复读盘、
//        零 .detach()、零静态析构 join()。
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
//   Standalone 常驻进程跨 UTC 日真实活跃门禁 + 防雪崩抖动 + 休眠唤醒二次抖动调度器。
// ==========================================================
class DailyActivityScheduler {
public:
  static constexpr float       kAudioActivityThresholdDb  = -60.0f;
  static constexpr double      kAudioSustainedSeconds     = 3.0;
  static constexpr int         kMaxDailyJitterSeconds     = 3600;
  static constexpr juce::int64 kSleepResumeGapThresholdMs = 10LL * 60LL * 1000LL;
  static constexpr int         kMaxResumeJitterSeconds    = 300;

  void initialize(const juce::String& clientId,
                  const juce::String& persistedLastPingUtcDay,
                  juce::int64 nowEpochMs,
                  uint64_t sessionRandomSalt = 0,
                  const juce::String& persistedLastPingChannel = {});

  // 用户交互（托盘点击/菜单、全局快捷键、二次唤起等）
  void recordUserInteraction(juce::int64 nowEpochMs);

  // 音频线程已判定 >=3 秒持续非静音信号（>-60 dBFS）后，UI 侧同步消费并登记
  void recordSustainedAudioActivity(juce::int64 nowEpochMs);

  // 直接按采样块/轮询周期喂入 RMS（dBFS）与时长（秒），用于纯单测与精确时长门控
  void observeAudioRms(float rmsDb, double elapsedSeconds, juce::int64 nowEpochMs);

  // 60 秒低频心跳评估：
  //   · 检测相邻 tick >10 分钟的休眠唤醒跳变并追加 [0, 300]s 二次散列抖动；
  //   · 处理 UTC 跨日切换并守卫 NTP 时钟回拨（currentUtcDay < lastPingUtcDay 跳过）；
  //   · 同日已报过时，仅允许合法单调渠道升级（如 steam_resident -> steam_active）补报 1 次；
  //   · 严格要求真实活跃信号 + 午夜抖动与唤醒二次抖动均已到达。
  bool evaluateTick(juce::int64 nowEpochMs,
                    bool windowVisible,
                    bool sustainedAudioActivity = false,
                    const juce::String& currentChannel = {});

  // 仅在 HTTP 2xx 确认成功后登记已上报的 UTC 日与渠道
  void markPingSentForDay(const juce::String& utcDay,
                          const juce::String& channel = {});

  const juce::String& getCurrentUtcDay() const noexcept { return currentUtcDay_; }
  const juce::String& getLastPingUtcDay() const noexcept { return lastPingUtcDay_; }
  const juce::String& getLastPingChannel() const noexcept { return lastPingChannel_; }
  bool hadRealActivityToday() const noexcept {
    return hadRealActivityToday_.load(std::memory_order_acquire);
  }
  int getTodayJitterSeconds() const noexcept { return todayJitterSeconds_; }
  juce::int64 getResumeEarliestSendMs() const noexcept { return resumeEarliestSendMs_; }
  double getAccumulatedAudioSeconds() const noexcept { return accumulatedAudioSec_; }

private:
  void syncUtcDay(juce::int64 nowEpochMs);

  juce::String      clientId_;
  juce::String      currentUtcDay_;
  juce::String      lastPingUtcDay_;
  juce::String      lastPingChannel_;
  uint64_t          sessionRandomSalt_    = 0;
  juce::int64       dayStartEpochMs_      = 0;
  juce::int64       lastTickEpochMs_      = 0;
  juce::int64       resumeEarliestSendMs_ = 0;
  int               todayJitterSeconds_   = 0;
  double            accumulatedAudioSec_  = 0.0;
  std::atomic<bool> hadRealActivityToday_{false};
};

// ==========================================================
// PluginTelemetrySession
//   Editor 作用域独占的插件遥测异步会话（VST3/AU）。
//   · UI 线程仅拍轻量快照（绝不调用 SystemStats），组装 JSON 与 HTTP 全部在后台线程完成；
//   · Windows：WinHTTP WINHTTP_FLAG_ASYNC + 1.5s 短超时 + CancelEvent 即刻中断 +
//     等待 HANDLE_CLOSING 后确定性 join；
//   · macOS / 其他：可取消 juce::WebInputStream，在 ~Editor 中取消并 join；
//   · HTTP 2xx 后在工作线程内安全落盘 lastPluginPingUtcDay，~Editor 零重复读盘；
//   · 零静态线程、零 .detach()，在 FreeLibrary / DllMain 前 100% 收口完毕。
// ==========================================================
class PluginTelemetrySession {
public:
  PluginTelemetrySession();
  ~PluginTelemetrySession();

  PluginTelemetrySession(const PluginTelemetrySession&) = delete;
  PluginTelemetrySession& operator=(const PluginTelemetrySession&) = delete;

  // 在插件 Editor 打开时调用：按 .telemetry 中的 lastPluginPingUtcDay 每日最多发 1 次。
  // 若未授权、当日已上报（含 NTP 回拨守卫）或已达进程内离线重试上限，不启线程并返回 false。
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
  using PingSuccessCallback =
      std::function<void(const juce::String& utcDay, const juce::String& channel)>;

  static constexpr const char* kEndpointUrl =
      "https://iisaacbeats.cn/api/telemetry/ping";
  static constexpr int         kMaxStandaloneAttemptsPerDay = 3;
  static constexpr juce::int64 kRetryBackoffMs              = 5LL * 60LL * 1000LL;

  // 全局单例
  static TelemetryClient& GetInstance();

  // 禁止拷贝与移动（单例）
  TelemetryClient(const TelemetryClient&) = delete;
  TelemetryClient& operator=(const TelemetryClient&) = delete;

  // 读取遥测与更新检查授权状态：
  //   · Windows：优先读取 HKCU\Software\iisaacbeats\Y2Kmeter\TelemetryEnabled (REG_DWORD)；
  //              键存在时严格遵守 0/1；
  //              键缺失时，若为 Steam 构建（y2k::steam::backendLinked()==true）则读取
  //              Y2Kmeter.uiPrefs.xml 的 telemetryEnabled 属性（未显式关闭时默认启用，
  //              对齐 macOS opt-out 策略）；非 Steam 构建键缺失保持默认禁用。
  //   · macOS / 非 Windows：读取用户目录下 Y2Kmeter.uiPrefs.xml 的 telemetryEnabled 属性
  //              （未显式关闭时默认 true）。
  void LoadFromRegistry();

  // 查询是否已启用（线程安全）
  bool IsEnabled() const noexcept {
    return enabled_.load(std::memory_order_acquire);
  }

  // 进程退出前（main() 返回前，非 DllMain Loader-Lock 内）显式取消在途请求并安全回收后台线程
  void Shutdown() noexcept;

  // 发送启动心跳（异步，调用后立即返回）。
  //   · 仅在 HTTP 2xx 成功后落盘 lastPingUtcDay + lastPingChannel；
  //   · 插件模式由 PluginTelemetrySession 处理，不启本静态线程。
  void SendStartupPing(juce::PropertiesFile* settings,
                       bool isPlugin,
                       const juce::String& channel = {},
                       PingSuccessCallback onSuccess = {});

  // 发送跨 UTC 日真实活跃心跳（Standalone 常驻 / 休眠唤醒使用）。
  //   · 仅在 HTTP 2xx 成功后落盘 lastPingUtcDay + lastPingChannel；
  //   · 离线/失败按有界退避重试（每日最多 3 次，间隔 >=5 min）；
  //   · 同日允许 steam_resident -> steam_active 单调晋升补报 1 次；
  //   · 守卫 NTP 时钟回拨（todayUtc < lastPingUtcDay 跳过）。
  bool SendDailyActivePing(juce::PropertiesFile* settings,
                           bool isPlugin,
                           const juce::String& channel,
                           PingSuccessCallback onSuccess = {});

  // ---- 纯静态工具函数（UTC 日期 / 万级抖动 / 渠道白名单 / 统一 .telemetry 持久化与迁移）----
  static juce::String FormatUtcDay(juce::int64 epochMs);
  static juce::int64  UtcDayStartEpochMs(juce::int64 epochMs) noexcept;
  static int          computeDailyJitterSeconds(const juce::String& clientId,
                                                const juce::String& utcDay,
                                                uint64_t sessionRandomSalt = 0,
                                                int maxJitterSeconds = 3600) noexcept;
  static juce::String SanitizeChannel(const juce::String& channel);
  static bool         CanUpgradeChannel(const juce::String& previousChannel,
                                        const juce::String& nextChannel) noexcept;

  // Windows 授权判定纯函数（可供单测覆盖全部 4 象限组合）
  static bool         ResolveWindowsTelemetryEnabled(bool hasRegistryKey,
                                                     bool registryValue,
                                                     bool steamBackendLinked,
                                                     int uiPrefsOptInState) noexcept;
  // 读取 Y2Kmeter.uiPrefs.xml 的 telemetryEnabled 属性：-1=未设置/无文件，0=显式关闭，1=显式开启
  static int          ReadUiPrefsTelemetryOpt(const juce::File& prefsFile);

  // 统一非云端遥测文件（Standalone 与 VST3/AU 共享同一 Y2Kmeter.telemetry，隔离于 Steam Auto-Cloud）
  static juce::PropertiesFile::Options           MakeTelemetryFileOptions();
  static juce::PropertiesFile::Options           MakePluginTelemetryFileOptions();
  static std::unique_ptr<juce::PropertiesFile>   OpenTelemetryPropertiesFile();

  // 一次性无损迁移：若 .telemetry 尚无合法 client_id 而旧 Y2Kmeter.settings 含有合法 UUID，
  // 将其迁移至 .telemetry 并保留留存连续性；绝不向 Y2Kmeter.settings 写入任何 telemetry.* 键。
  static bool         MigrateLegacyTelemetryFromSettings(juce::PropertiesFile* telemetryProps,
                                                         juce::PropertiesFile* legacySettings);

  static juce::String GetOrCreateClientId(juce::PropertiesFile* settings);
  static juce::String GetLastPingUtcDay(juce::PropertiesFile* settings, bool isPlugin);
  static juce::String GetLastPingChannel(juce::PropertiesFile* settings);
  static void         PersistLastPingUtcDay(juce::PropertiesFile* settings,
                                            bool isPlugin,
                                            const juce::String& utcDay);
  static void         PersistStandalonePingSuccess(const juce::File& targetFile,
                                                   const juce::String& utcDay,
                                                   const juce::String& channel);
  static void         PersistPluginPingUtcDay(const juce::String& utcDay,
                                              const juce::File& targetFile = {});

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
  bool EnqueueTask(std::function<void(const std::shared_ptr<WorkerState>&)> fn);

  std::atomic<bool>            enabled_{false};
  std::shared_ptr<WorkerState> state_;
  std::thread                  workerThread_;

  mutable std::mutex           dedupMutex_;
  juce::String                 succeededDay_;
  juce::String                 succeededChannel_;
  bool                         inFlight_            = false;
  juce::String                 attemptDay_;
  juce::String                 attemptChannel_;
  int                          failedAttemptsToday_ = 0;
  juce::int64                  lastAttemptEpochMs_  = 0;

  mutable std::mutex           testHookMutex_;
  std::function<juce::int64()> testClockFn_;
  TransportHook                testTransportHook_;
};

}  // namespace network
}  // namespace y2k
