// ==========================================================
// source/network/TelemetryClient.h
//   匿名遥测客户端——启动心跳 + 系统信息采集。
//
//   功能：
//     1. 首次运行自动生成匿名 UUID（存到 PropertiesFile），
//        后续启动复用同一 ID，不包含任何个人身份信息。
//     2. 采集系统元数据（OS 版本、CPU 架构/核心数、宿主名称、
//        软件版本、构建类型等），组装为 JSON。
//     3. 每次启动时异步 POST 到 iisaacbeats.cn/api/telemetry/ping，
//        在后台线程执行，绝不阻塞 UI 或音频线程。
//     4. 授权状态由安装程序写入注册表（HKCU\Software\iisaacbeats\
//        Y2Kmeter\TelemetryEnabled），软件内不提供开关。
//        默认未授权 = 不发送任何网络请求。
//
//   线程安全：
//     · 采集与 JSON 组装在调用线程（UI 线程）完成；
//     · HTTP 发送走 std::thread 后台线程；
//     · enabled_ 标志为 std::atomic，多线程安全读写。
// ==========================================================

#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace y2k {
namespace network {

class TelemetryClient {
public:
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
  //   · 应在启动流程早期调用
  void LoadFromRegistry();

  // 查询是否已启用（线程安全）
  bool IsEnabled() const noexcept {
    return enabled_.load(std::memory_order_acquire);
  }

  // 进程退出前（main() 返回前，非 DllMain Loader-Lock 内）显式取消在途请求并安全回收后台线程
  void Shutdown() noexcept;

  // 发送启动心跳（异步，调用后立即返回）。
  //   · 内部采集系统信息 + 组装 JSON → 投递到后台线程 POST。
  //   · 若 IsEnabled()==false，立即返回。
  //   · 网络错误静默忽略，不弹任何对话框。
  //
  // 参数：
  //   settings  用于持久化/读取匿名 client_id 的 PropertiesFile。
  //             若为 nullptr，则用临时内存 ID（不持久化，仅当次有效）。
  //   isPlugin  区分 Standalone 与 VST3 宿主模式，用于遥测上报。
  void SendStartupPing(juce::PropertiesFile* settings, bool isPlugin);

private:
  TelemetryClient();
  ~TelemetryClient();

  // 内部设置开关（仅供 LoadFromRegistry 等初始化逻辑调用）
  void SetEnabled(bool enabled) noexcept;

  // UI 线程轻量快照（仅采集必须在消息线程访问的 Displays / PropertiesFile / hostName，
  // 其余 SystemStats OS/CPU 查询与 JSON 序列化全部在 workerThread_ 后台完成）
  struct UiSnapshot {
    juce::String clientId;
    juce::String hostName;
    int          displayCount    = 0;
    int          primaryDisplayW = 0;
    int          primaryDisplayH = 0;
    bool         isPlugin        = false;
  };

  // 读取或首次生成匿名 client_id（存到 settings 的 "telemetry.clientId" key）
  static juce::String GetOrCreateClientId(juce::PropertiesFile* settings);

  // 在后台线程基于轻量 UI 快照组装系统信息 JSON（避免阻塞消息线程）
  static juce::var BuildSystemInfoPayload(const UiSnapshot& snap);

  // 收集当前环境的系统信息，组装为 juce::var (DynamicObject)
  static juce::var CollectSystemInfo(juce::PropertiesFile* settings,
                                     bool isPlugin);

  // 异步执行 HTTP POST，失败静默。
  void PostJsonAsync(const juce::URL& url, const juce::var& json);

  struct WorkerState {
    std::mutex                        mutex;
    std::condition_variable           cv;
    std::deque<std::function<void()>> tasks;
    juce::WebInputStream*             activeStream = nullptr;
    std::atomic<bool>                 stop{false};
    bool                              started = false;
  };

  static void SendSerializedPost(const std::shared_ptr<WorkerState>& state,
                                 const juce::URL& url,
                                 const juce::String& body);
  static void WorkerLoop(std::shared_ptr<WorkerState> state);
  void EnqueueTask(std::function<void(const std::shared_ptr<WorkerState>&)> fn);

  // 隐私授权标志。默认 false（未授权），仅当 LoadFromRegistry()
  // 读到注册表值为 1 时才设为 true。
  std::atomic<bool>            enabled_{false};
  std::shared_ptr<WorkerState> state_;
  std::thread                  workerThread_;
};

}  // namespace network
}  // namespace y2k
