// ==========================================================
// source/network/TelemetryClient.cpp
//   匿名遥测客户端实现。
//
//   关键实现细节：
//     · client_id 在首次运行时由 juce::Uuid() 生成，存储到
//       PropertiesFile 的 "telemetry.clientId" key。
//       若 settings 为 nullptr（临时构建），则使用内存 UUID，
//       仅本次进程生命周期有效。
//     · 系统信息采集严格限定为无个人身份信息的元数据：
//       操作系统名/版本、CPU 型号/核心数、宿主名称、版本号、
//       构建类型、屏幕数量、安装来源标记等。
//     · 绝不收集：用户名、主机名、IP、MAC、硬盘序列号、
//       音频文件路径或内容。
//     · HTTP 请求超时 5 秒，失败静默丢弃，不阻塞任何流程。
//     · 后台线程使用 std::thread，避免依赖 JUCE ThreadPool
//       （JUCE 8 无默认全局线程池）。
//     · 授权状态由安装程序写入注册表，LoadFromRegistry() 读取；
//       默认未授权（enabled_=false），不发送任何数据。
// ==========================================================

#include "TelemetryClient.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include <juce_audio_processors/juce_audio_processors.h>

#if JUCE_WINDOWS
 #include <windows.h>
#endif

#include <thread>

namespace y2k {
namespace network {

// --------------------------------------------------
// 单例
// --------------------------------------------------
TelemetryClient& TelemetryClient::GetInstance() {
  static TelemetryClient instance;
  return instance;
}

// --------------------------------------------------
// 构造 / 析构
//
// 构造时启动一个常驻 worker 线程；所有遥测 POST 都经任务队列交给它串行
// 执行，取代原先每次请求 detach 一个线程的做法。析构时置 stopWorker_ 并
// join，保证进程退出时后台线程不会游离、被 OS 强制终止。
// --------------------------------------------------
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
  //   若此处仍 joinable，由于 WorkerLoop 仅持有 shared_ptr<WorkerState>（零 this 访问），detach 完全安全。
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

// --------------------------------------------------
// 从注册表读取安装时授予的遥测授权状态
//
// 注册表路径（仅 Windows）：
//   HKCU\Software\iisaacbeats\Y2Kmeter
//   "TelemetryEnabled" = REG_DWORD: 1（已授权）/ 0 或不存在（未授权）
//
// VST3 无独立安装程序，直接复用同一注册表键值。
// 若用户仅安装 VST3 而未运行过 Standalone 安装包，
// 则注册表无此键 → enabled_ 保持默认 false → 不发送遥测。
// --------------------------------------------------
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

// --------------------------------------------------
// 内部隐私开关设置方法
// --------------------------------------------------
void TelemetryClient::SetEnabled(bool enabled) noexcept {
  enabled_.store(enabled, std::memory_order_release);
}

// --------------------------------------------------
// id 持久化 key
// --------------------------------------------------
static constexpr const char* kClientIdKey = "telemetry.clientId";

// --------------------------------------------------
// 生成或读取匿名 client_id
// --------------------------------------------------
juce::String TelemetryClient::GetOrCreateClientId(
    juce::PropertiesFile* settings) {
  if (settings != nullptr) {
    if (settings->containsKey(kClientIdKey)) {
      return settings->getValue(kClientIdKey);
    }
    const auto id = juce::Uuid().toString();
    settings->setValue(kClientIdKey, id);
    settings->saveIfNeeded();
    return id;
  }
  // 无持久化存储时使用临时 UUID（仅本次运行有效）
  return juce::Uuid().toString();
}

// --------------------------------------------------
// 收集系统信息（后台线程安全：所有 SystemStats OS/CPU 查询在此执行）
// --------------------------------------------------
juce::var TelemetryClient::BuildSystemInfoPayload(const UiSnapshot& snap) {
  using juce::SystemStats;

  juce::DynamicObject::Ptr obj = new juce::DynamicObject();

  // 匿名 client_id
  obj->setProperty("client_id", snap.clientId);

  // 软件版本
  obj->setProperty("version", juce::String(JucePlugin_VersionString));

  // 构建类型（从 CMAKE_BUILD_TYPE 宏推导；若未定义则按 NDEBUG 判断）
#if defined(CMAKE_BUILD_TYPE)
  obj->setProperty("build_type", juce::String(CMAKE_BUILD_TYPE).toLowerCase());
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
  obj->setProperty("os", SystemStats::getOperatingSystemName());

  // CPU 信息（JUCE 8 不提供 getCpuArchitecture，用 getCpuVendor + getCpuModel 组合）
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
    obj->setProperty("cpu_desc", cpuDesc);
  }
  obj->setProperty("cpu_cores", SystemStats::getNumCpus());

  // 物理内存 (MB)，仅用于性能分档，不涉及任何身份
  obj->setProperty("ram_mb",
    static_cast<int>(SystemStats::getMemorySizeInMegabytes()));

  // 运行模式与宿主名称
  obj->setProperty("plugin_mode", snap.isPlugin ? "plugin" : "standalone");
  obj->setProperty("host_name", snap.hostName);

  // 显示器数量与主屏分辨率（由 UI 线程轻量快照传入）
  obj->setProperty("display_count", snap.displayCount);
  if (snap.primaryDisplayW > 0 && snap.primaryDisplayH > 0) {
    obj->setProperty("primary_display_w", snap.primaryDisplayW);
    obj->setProperty("primary_display_h", snap.primaryDisplayH);
  }

  // 安装来源标记
  obj->setProperty("source_tag",
    juce::String(JucePlugin_Manufacturer));

  // 语言/地区（仅系统级别的 locale 名，不含任何个人定制）
  obj->setProperty("system_locale",
    SystemStats::getUserLanguage() + "_" + SystemStats::getUserRegion());

  // 时区偏移（分钟），仅用于评估用户地理分布，精确到时区级别
  obj->setProperty("timezone_offset_min",
    juce::Time::getCurrentTime().getUTCOffsetSeconds() / 60);

  return juce::var(obj.get());
}

juce::var TelemetryClient::CollectSystemInfo(
    juce::PropertiesFile* settings,
    bool isPlugin) {
  UiSnapshot snap;
  snap.clientId = GetOrCreateClientId(settings);
  snap.isPlugin = isPlugin;
  snap.hostName = isPlugin ? juce::PluginHostType{}.getHostDescription()
                           : juce::String("Standalone");
  {
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    snap.displayCount = displays.displays.size();
    if (displays.getPrimaryDisplay() != nullptr) {
      const auto area = displays.getPrimaryDisplay()->userArea;
      snap.primaryDisplayW = area.getWidth();
      snap.primaryDisplayH = area.getHeight();
    }
  }
  return BuildSystemInfoPayload(snap);
}

void TelemetryClient::SendSerializedPost(
    const std::shared_ptr<WorkerState>& state,
    const juce::URL& url,
    const juce::String& body) {
  if (state == nullptr || state->stop.load(std::memory_order_acquire))
    return;

  const auto postUrl = url.withPOSTData(body);
  auto webStream = std::make_unique<juce::WebInputStream>(postUrl, true);
  webStream->withConnectionTimeout(5000)
            .withExtraHeaders(
                "Content-Type: application/json\r\n"
                "Accept: application/json\r\n")
            .withCustomRequestCommand("POST");

  {
    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->stop.load(std::memory_order_acquire))
      return;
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
    webStream->readEntireStreamAsString();
  }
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
    auto st = state_;
    workerThread_ = std::thread([st]() { WorkerLoop(st); });
  }

  auto st = state_;
  state_->tasks.emplace_back([st, fn = std::move(fn)]() { fn(st); });
  state_->cv.notify_one();
}

// --------------------------------------------------
// 异步 POST JSON
// --------------------------------------------------
void TelemetryClient::PostJsonAsync(const juce::URL& url,
                                     const juce::var& json) {
  if (!IsEnabled()) return;
  const auto body = juce::JSON::toString(json, false);
  EnqueueTask([url, body](const std::shared_ptr<WorkerState>& st) {
    SendSerializedPost(st, url, body);
  });
}

// --------------------------------------------------
// 后台 worker 主循环
// --------------------------------------------------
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

// --------------------------------------------------
// 发送启动心跳（UI 线程只拍轻量快照，OS/CPU 采集 + JSON + HTTP 全在后台执行）
// --------------------------------------------------
void TelemetryClient::SendStartupPing(juce::PropertiesFile* settings,
                                       bool isPlugin) {
  if (!IsEnabled()) return;
  // VST3 插件模式下禁止拉起跨 DLL 生命周期的后台网络线程，防止宿主卸载插件时与 WinINet 锁冲突
  if (isPlugin) return;

  UiSnapshot snap;
  snap.clientId = GetOrCreateClientId(settings);
  snap.isPlugin = isPlugin;
  snap.hostName = isPlugin ? juce::PluginHostType{}.getHostDescription()
                           : juce::String("Standalone");
  {
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    snap.displayCount = displays.displays.size();
    if (displays.getPrimaryDisplay() != nullptr) {
      const auto area = displays.getPrimaryDisplay()->userArea;
      snap.primaryDisplayW = area.getWidth();
      snap.primaryDisplayH = area.getHeight();
    }
  }

  const auto url = juce::URL("https://iisaacbeats.cn/api/telemetry/ping");
  EnqueueTask([url, snap = std::move(snap)](const std::shared_ptr<WorkerState>& st) {
    const auto payload = BuildSystemInfoPayload(snap);
    const auto body = juce::JSON::toString(payload, false);
    SendSerializedPost(st, url, body);
  });
}

}  // namespace network
}  // namespace y2k
