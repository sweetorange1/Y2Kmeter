#pragma once

// ==========================================================
// source/system/SystemMediaInfo.h
//   跨平台系统「正在播放」媒体信息与反控桥接（P03）：
//     · Windows：Win10 1809+ 原生 SMTC（WinRT ABI + 动态加载 combase.dll，零外部包依赖、
//                零额外 .lib、后台 MTA 线程订阅事件 + 纯 CPU WIC SoftwareImageType 缩略图解码）。
//     · macOS  ：NSDistributedNotificationCenter（Apple Music / Spotify 公开通知）+
//                受保护的 AppleScript 媒体查询/反控（绝不拉起未运行播放器，零私有框架）。
//     · 引用计数订阅（Subscription RAII）：无消费者时后台零轮询、零线程；
//       显式 Shutdown() 安全回收线程（零 .detach()、零静态析构 join()）。
// ==========================================================

#include <JuceHeader.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

namespace y2k::media
{

enum class TransportCommand : int
{
    playPause = 0,
    nextTrack = 1,
    prevTrack = 2
};

struct SystemMediaSnapshot
{
    bool         active          = false;
    bool         playing         = false;
    juce::String title;
    juce::String artist;
    juce::String album;
    juce::String sourceAppId;
    juce::String sourceAppName;
    double       positionSec     = 0.0;
    double       durationSec     = 0.0;
    double       snapshotWallSec = 0.0;
    uint64_t     artworkHash     = 0;
    uint32_t     artworkGen      = 0;
    juce::Image  artwork;        // 严格 juce::SoftwareImageType（零 Direct2D）
    uint32_t     serial          = 0;
};

// 将 Windows AUMID / macOS BundleID / 可执行名归一为友好的来源软件展示名
juce::String friendlyMediaAppName (const juce::String& rawAppId);

// 纯 CPU 像素复古专辑封面滤镜（最近邻降采样至 pixelGrid x pixelGrid + 色彩量化，零 Direct2D、零柔化模糊）
juce::Image pixelateAlbumCoverSoftware (const juce::Image& src,
                                        int pixelGrid = 28,
                                        int colorLevels = 12);

// 基于采集时刻墙钟对正在播放曲目进行平滑进度插值（绝不超过 durationSec）
double computeInterpolatedPositionSec (const SystemMediaSnapshot& snap,
                                       double nowWallSec) noexcept;

// 计算原始封面字节流的 64-bit FNV-1a 内容哈希（用于跳过重复 WIC 解码）
uint64_t computeArtworkBytesHash (const void* data, size_t numBytes) noexcept;

// 平台后端抽象接口（Windows SMTC / macOS NowPlaying 各自实现）
class IPlatformMediaBackend
{
public:
    virtual ~IPlatformMediaBackend() = default;
    virtual void start (std::function<void (SystemMediaSnapshot)> onUpdate) = 0;
    virtual void stop() = 0;
    virtual bool sendCommand (TransportCommand cmd) = 0;
};

std::unique_ptr<IPlatformMediaBackend> createPlatformMediaBackend();

class SystemMediaService final
{
public:
    class Subscription final
    {
    public:
        Subscription();
        ~Subscription();
        Subscription (const Subscription&)            = delete;
        Subscription& operator= (const Subscription&) = delete;
        Subscription (Subscription&& other) noexcept;
        Subscription& operator= (Subscription&& other) noexcept;

        bool isActive() const noexcept { return active_; }
        void release();

    private:
        bool active_ = false;
    };

    static SystemMediaService& getInstance();

    // 显式在应用 shutdown() 调用：安全停机并回收后台线程（严禁依赖静态析构 join）
    void Shutdown();

    // 订阅管理（由 Subscription RAII 调用；0->1 启动后端，1->0 立即停止后端）
    void retainConsumer();
    void releaseConsumer();
    int  getActiveConsumerCount() const noexcept;
    bool isBackendRunning() const noexcept;

    // 线程安全获取最新快照（O(1) 拷贝，UI 线程零 OS 阻塞）
    SystemMediaSnapshot getSnapshot() const;

    // 异步发送播放控制指令（不阻塞 UI 线程）
    bool playPause();
    bool nextTrack();
    bool previousTrack();
    bool sendCommand (TransportCommand cmd);

    // 确定性 Mock / 单元测试与离屏截图注入钩子
    void setMockSnapshotOverride (bool enabled, const SystemMediaSnapshot& snapshot = {});
    bool isMockOverrideEnabled() const noexcept;
    void setMockTransportHandler (std::function<void (TransportCommand)> handler);

private:
    SystemMediaService() = default;
    ~SystemMediaService() = default;

    SystemMediaService (const SystemMediaService&)            = delete;
    SystemMediaService& operator= (const SystemMediaService&) = delete;

    void handleBackendSnapshot (SystemMediaSnapshot incoming);

    mutable std::mutex                     mutex_;
    std::unique_ptr<IPlatformMediaBackend> backend_;
    int                                    consumerCount_  = 0;
    bool                                   shuttingDown_   = false;
    SystemMediaSnapshot                    liveSnapshot_;
    uint32_t                               serialCounter_  = 0;
    uint32_t                               artworkGen_     = 0;
    uint64_t                               lastArtworkHash_ = 0;

    bool                                   mockEnabled_    = false;
    SystemMediaSnapshot                    mockSnapshot_;
    std::function<void (TransportCommand)> mockTransportHandler_;
};

} // namespace y2k::media
