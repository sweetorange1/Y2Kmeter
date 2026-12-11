#pragma once

// ============================================================================
// source/standalone/ObsIntegrationService.h
//   P06 Phase 2: 主播 / OBS 本地纯文本原子输出与轻量本地只读 WebSocket 服务。
//
//   安全与零负担硬约束：
//     1) 默认全部关闭（localExportEnabled=false, webSocketEnabled=false）：
//        关闭时零磁盘写、零监听套接字、零后台线程；
//     2) 本地文本写出严格采用「同目录临时文件 + flush/close + replaceFileIn」
//        原子替换，仅内容真正变化时落盘，OBS Text (GDI+) 绝不读到半截乱码；
//     3) WebSocket 严格绑定 127.0.0.1（INADDR_LOOPBACK），绝不监听 0.0.0.0；
//        严格只读推送 JSON 快照、客户端上限 <= 8、标准 RFC 6455 握手/Ping-Pong/Close、
//        零 .detach()、非静态单例，析构/stop() 在 < 100ms 内确定性 join() 退出；
//     4) 绝不在音频线程调用（仅由 Standalone UI/定时器线程喂入快照）。
// ============================================================================

#include <JuceHeader.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace y2k::obs
{

inline constexpr int kDefaultObsWebSocketPort = 17820;
inline constexpr int kMaxObsWebSocketClients  = 8;

struct ObsBroadcastSnapshot
{
    bool         playing     = false;
    juce::String title;
    juce::String artist;
    juce::String sourceApp;
    double       bpm         = 0.0;
    juce::String key;
    juce::String bar;
    juce::String presetName;
    juce::String workshopId;
    bool         obsMode     = false;
    int64_t      timestampMs = 0;

    bool contentEquals (const ObsBroadcastSnapshot& o) const noexcept
    {
        return playing == o.playing
            && title == o.title
            && artist == o.artist
            && sourceApp == o.sourceApp
            && std::abs (bpm - o.bpm) < 0.05
            && key == o.key
            && bar == o.bar
            && presetName == o.presetName
            && workshopId == o.workshopId
            && obsMode == o.obsMode;
    }
};

// 默认导出目录（解析当前 userApplicationDataDirectory/Y2Kmeter/obs_export，测试沙箱下自动隔离）
juce::File getDefaultObsExportDirectory();

// 原子写入 UTF-8 纯文本文件（同目录临时文件 + replaceFileIn）
bool writeAtomicUtf8File (const juce::File& targetFile, const juce::String& utf8Content);

// 格式化 now_playing.txt / current_preset.txt 文本内容
juce::String formatNowPlayingText   (const ObsBroadcastSnapshot& snap);
juce::String formatCurrentPresetText (const ObsBroadcastSnapshot& snap);

// 构造规范转义的 WebSocket JSON 快照字符串
juce::String buildSnapshotJson (const ObsBroadcastSnapshot& snap);

// RFC 6455 Sec-WebSocket-Accept = Base64(SHA-1(clientKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"))
juce::String computeWebSocketAcceptKey (const juce::String& clientKey);

// 端口合法性夹紧（0 表示测试专用临时端口，否则 1024..65535）
int clampObsWebSocketPort (int port, bool allowEphemeralZero = false) noexcept;

class ObsIntegrationService final
{
public:
    ObsIntegrationService();
    ~ObsIntegrationService();

    // 导出目录配置（默认 getDefaultObsExportDirectory()）
    void       setExportDirectory (const juce::File& dir);
    juce::File getExportDirectory() const;
    juce::File getNowPlayingFile() const;
    juce::File getCurrentPresetFile() const;

    // 1) 本地文本导出开关（默认 false）
    void setLocalExportEnabled (bool enabled);
    bool isLocalExportEnabled() const noexcept { return localExportEnabled_.load (std::memory_order_acquire); }

    // 2) 本地只读 WebSocket 开关与端口（默认 false / 17820；port=0 允许测试绑定随机空闲端口）
    bool setWebSocketEnabled (bool enabled, int port = kDefaultObsWebSocketPort, bool allowEphemeralZero = false);
    bool isWebSocketRunning() const noexcept { return wsRunning_.load (std::memory_order_acquire); }
    int  getConfiguredPort() const noexcept  { return configuredPort_.load (std::memory_order_acquire); }
    int  getBoundPort() const noexcept       { return boundPort_.load (std::memory_order_acquire); }
    int  getConnectedClientCount() const noexcept { return connectedClients_.load (std::memory_order_acquire); }
    juce::String getWebSocketUrl() const;

    bool isAnyFeatureEnabled() const noexcept
    {
        return isLocalExportEnabled() || isWebSocketRunning();
    }

    // 推送最新状态快照（内容无变化时跳过磁盘写入与广播）
    void updateSnapshot (const ObsBroadcastSnapshot& snap);

    // 确定性停止全部线程与套接字（可重复安全调用，供 shutdown() 显式调用）
    void stop();

private:
    void writeLocalFilesIfChanged (const ObsBroadcastSnapshot& snap, bool forceWrite);
    void wsServerLoop (intptr_t listenSocketRaw);

    bool               wsaStarted_        = false;

    mutable std::mutex stateMutex_;
    juce::File         exportDir_;
    ObsBroadcastSnapshot latestSnap_;
    juce::String       latestJson_;
    uint64_t           jsonVersion_       = 0;
    juce::String       lastNowPlayingTxt_;
    juce::String       lastPresetTxt_;
    bool               hasWrittenNowPlaying_ = false;
    bool               hasWrittenPreset_     = false;

    std::atomic<bool> localExportEnabled_ { false };
    std::atomic<bool> wsRunning_          { false };
    std::atomic<bool> wsStopRequested_    { false };
    std::atomic<int>  configuredPort_     { kDefaultObsWebSocketPort };
    std::atomic<int>  boundPort_          { 0 };
    std::atomic<int>  connectedClients_   { 0 };

    std::thread       wsThread_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ObsIntegrationService)
};

} // namespace y2k::obs
