// ==========================================================
// Y2KSteamSteamworks.cpp
//   Steamworks 真实后端（**只**编译进 Y2Kmeter_Standalone，且只在
//   Y2K_STEAM_BUILD=ON 时）。这是整个仓库里唯一 include <steam/steam_api.h>
//   的地方。
//
//   注册方式：本 TU 的静态初始化在 main() 之前把函数表塞进 y2k::steam，
//   因此共享代码（PluginEditor / ModuleWorkspace / ...）里的 unlock() 调用
//   在 Steam 版 Standalone 中会走到这里，而在 VST3 / 默认构建中永远走空实现。
//   这样既不需要在业务代码里写 #if，也不会让插件目标链接 Steam。
// ==========================================================

#include "Y2KSteam.h"
#include "Y2KWorkshop.h"

#if Y2K_STEAM

#include <steam/steam_api.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>

#if defined(_WIN32)
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace y2k::steam
{
namespace
{
    // Y2Kmeter 在 Steamworks 后台的 AppID（需求书 §2）
    constexpr AppId_t kAppId = 4972120;

    std::atomic<bool> g_ready             { false };
    std::atomic<bool> g_restartRequest    { false };
    std::atomic<bool> g_disconnectPending { false };
    std::atomic<bool> g_gracefulShutdown  { false };

    std::mutex                      g_unlockCacheMutex;
    std::unordered_set<std::string> g_unlockedCache;
    std::unordered_set<std::string> g_rejectedCache; // 会话内记录 Steam 后台未配置/拒绝的成就，防 1Hz IPC 风暴

   #if defined(_WIN32)
    HANDLE g_steamProcessHandle = nullptr;

    void closeSteamProcessHandle() noexcept
    {
        if (g_steamProcessHandle != nullptr)
        {
            CloseHandle (g_steamProcessHandle);
            g_steamProcessHandle = nullptr;
        }
    }

    // 通过 Steam 客户端在 HKCU\Software\Valve\Steam\ActiveProcess\pid 写入的 PID
    // 打开轻量内核句柄，供后续零 IPC 的 O(1) 存活探测（避免 Steam 退出后阻塞在死管道上）。
    void openSteamProcessHandle() noexcept
    {
        closeSteamProcessHandle();

        HKEY key = nullptr;
        if (RegOpenKeyExW (HKEY_CURRENT_USER,
                           L"Software\\Valve\\Steam\\ActiveProcess",
                           0,
                           KEY_READ,
                           &key) != ERROR_SUCCESS)
        {
            return;
        }

        DWORD pid = 0;
        DWORD size = sizeof (pid);
        DWORD type = 0;
        const LONG rc = RegQueryValueExW (key, L"pid", nullptr, &type,
                                          reinterpret_cast<LPBYTE> (&pid), &size);
        RegCloseKey (key);

        if (rc == ERROR_SUCCESS && type == REG_DWORD && pid != 0)
        {
            g_steamProcessHandle = OpenProcess (SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
                                                FALSE, pid);
        }
    }

    // 纯内核 O(1) 检测，绝不发任何 Steam IPC；Steam 客户端已退出时立即返回 true。
    bool isSteamProcessDead() noexcept
    {
        if (g_steamProcessHandle == nullptr)
            return false;

        return WaitForSingleObject (g_steamProcessHandle, 0) == WAIT_OBJECT_0;
    }
   #else
    void closeSteamProcessHandle() noexcept {}
    void openSteamProcessHandle() noexcept  {}
    bool isSteamProcessDead() noexcept      { return false; }
   #endif

    // 监听 Steam 客户端退出（SteamShutdown_t）与 IPC 管道断开（IPCFailure_t）：
    //   回调内绝不直接调用 SteamAPI_Shutdown()（避免在 RunCallbacks 重入死锁），
    //   只置位原子标志，等 SteamAPI_RunCallbacks() 返回后立刻平滑摘除 Steam 连接，
    //   使主程序无感降级为常驻非 Steam 模式、彻底杜绝退出 Steam 后主线程卡死。
    class SteamLifecycleListener
    {
    public:
        SteamLifecycleListener() = default;
        ~SteamLifecycleListener() = default;

    private:
        STEAM_CALLBACK (SteamLifecycleListener, onSteamShutdown, SteamShutdown_t);
        STEAM_CALLBACK (SteamLifecycleListener, onIpcFailure,    IPCFailure_t);
    };

    void SteamLifecycleListener::onSteamShutdown (SteamShutdown_t* /*param*/)
    {
        g_ready.store (false, std::memory_order_release);
        g_gracefulShutdown.store (true, std::memory_order_release);
        g_disconnectPending.store (true, std::memory_order_release);
    }

    void SteamLifecycleListener::onIpcFailure (IPCFailure_t* /*param*/)
    {
        g_ready.store (false, std::memory_order_release);
        g_gracefulShutdown.store (false, std::memory_order_release);
        g_disconnectPending.store (true, std::memory_order_release);
    }

    std::unique_ptr<SteamLifecycleListener> g_lifecycleListener;

    void detachSteamConnection (bool allowApiShutdown)
    {
        const bool wasReady   = g_ready.exchange (false, std::memory_order_acq_rel);
        const bool hadCleanup = (g_lifecycleListener != nullptr);
        g_disconnectPending.store (false, std::memory_order_release);
        g_gracefulShutdown.store (false, std::memory_order_release);

        if (! wasReady && ! hadCleanup)
        {
            closeSteamProcessHandle();
            return;
        }

        const bool processDead = isSteamProcessDead();

        // 先通知工坊销毁全部 STEAM_CALLBACK / CCallResult，再销毁生命周期监听器。
        workshop::detail::notifySteamShutdown();
        g_lifecycleListener.reset();

        {
            const std::lock_guard<std::mutex> lock (g_unlockCacheMutex);
            g_unlockedCache.clear();
            g_rejectedCache.clear();
        }

        // 仅在 Steam 进程尚存活且允许优雅关闭时调用 SteamAPI_Shutdown()；
        // 若 steam.exe 已被强杀或已完全退出，跳过 SteamAPI_Shutdown() 防止阻塞在断开的 IPC 管道。
        if (allowApiShutdown && ! processDead)
            SteamAPI_Shutdown();

        closeSteamProcessHandle();
    }

    bool steamInitialise()
    {
        if (g_ready.load (std::memory_order_acquire))
            return true;

        // 从 steamapps 目录直接双击 exe 时，交由 Steam 客户端重启本进程。
        //   · 开发期 exe 同目录存在 steam_appid.txt → 恒返回 false。
        //   · 返回值 true 时必须尽快退出，否则会和 Steam 拉起的新实例互斥。
        if (SteamAPI_RestartAppIfNecessary (kAppId))
        {
            g_restartRequest.store (true, std::memory_order_release);
            return false;
        }

        // Steam 未运行 / 无许可 / 初始化失败 → 静默降级，程序照常工作。
        if (! SteamAPI_Init())
            return false;

        openSteamProcessHandle();
        g_disconnectPending.store (false, std::memory_order_release);
        g_gracefulShutdown.store (false, std::memory_order_release);
        g_lifecycleListener = std::make_unique<SteamLifecycleListener>();

        g_ready.store (true, std::memory_order_release);
        workshop::detail::notifySteamInitialised();

        // 不需要（也不能）再调 ISteamUserStats::RequestCurrentStats()：
        //   SDK v1.58 起该接口已删除（v1.65 的 isteamuserstats.h 里只剩注释），
        //   成就 / 统计缓存会在 SteamAPI_Init() 内部自动异步拉取。
        //   在 UserStatsReceived_t 回调到达之前查询可能读到"未解锁"，
        //   但 SetAchievement + StoreStats 可以立即调用，不影响解锁结果。

        return true;
    }

    void steamShutdown()
    {
        detachSteamConnection (true);
    }

    void steamTick()
    {
        if (! g_ready.load (std::memory_order_acquire))
        {
            if (g_disconnectPending.exchange (false, std::memory_order_acq_rel))
                detachSteamConnection (g_gracefulShutdown.load (std::memory_order_acquire));
            return;
        }

        // 先走零 IPC 内核句柄检测：若 steam.exe 已退出，立刻安全摘除，不碰死管道。
        if (isSteamProcessDead())
        {
            detachSteamConnection (false);
            return;
        }

        if (! SteamAPI_IsSteamRunning())
        {
            detachSteamConnection (false);
            return;
        }

        SteamAPI_RunCallbacks();

        // 若本轮回调收到 SteamShutdown_t / IPCFailure_t，立刻在 RunCallbacks 返回后安全断连。
        if (g_disconnectPending.exchange (false, std::memory_order_acq_rel))
            detachSteamConnection (g_gracefulShutdown.load (std::memory_order_acquire));
    }

    bool steamAvailable()
    {
        if (! g_ready.load (std::memory_order_acquire))
            return false;
        if (isSteamProcessDead())
        {
            detachSteamConnection (false);
            return false;
        }
        return true;
    }

    bool steamUnlock (const char* apiName)
    {
        if (apiName == nullptr || apiName[0] == '\0' || ! steamAvailable())
            return false;

        {
            const std::lock_guard<std::mutex> lock (g_unlockCacheMutex);
            if (g_unlockedCache.find (apiName) != g_unlockedCache.end())
                return true;
            if (g_rejectedCache.find (apiName) != g_rejectedCache.end())
                return false;
        }

        auto* stats = SteamUserStats();
        if (stats == nullptr)
            return false;

        // 幂等：已解锁直接缓存并返回，绝不在主线程高频重复打 IPC。
        bool alreadyAchieved = false;
        if (stats->GetAchievement (apiName, &alreadyAchieved) && alreadyAchieved)
        {
            const std::lock_guard<std::mutex> lock (g_unlockCacheMutex);
            g_unlockedCache.insert (apiName);
            return true;
        }

        if (! stats->SetAchievement (apiName))
        {
            const std::lock_guard<std::mutex> lock (g_unlockCacheMutex);
            g_rejectedCache.insert (apiName);
            return false;
        }

        // 必须 StoreStats，否则只留在本地缓存、Steam 客户端不会弹通知。
        if (! stats->StoreStats())
            return false;

        {
            const std::lock_guard<std::mutex> lock (g_unlockCacheMutex);
            g_unlockedCache.insert (apiName);
        }

        return true;
    }

    void steamIndicateProgress (const char* apiName, int cur, int max)
    {
        if (apiName == nullptr || ! g_ready.load (std::memory_order_acquire))
            return;

        if (auto* stats = SteamUserStats())
            stats->IndicateAchievementProgress (apiName,
                                                (unsigned int) (cur > 0 ? cur : 0),
                                                (unsigned int) (max > 1 ? max : 1));
    }

    bool steamIsUnlocked (const char* apiName)
    {
        if (apiName == nullptr || ! g_ready.load (std::memory_order_acquire))
            return false;

        auto* stats = SteamUserStats();
        if (stats == nullptr)
            return false;

        bool achieved = false;
        return stats->GetAchievement (apiName, &achieved) && achieved;
    }

    bool steamRestartRequested()
    {
        return g_restartRequest.load (std::memory_order_acquire);
    }

    bool steamIsDlcInstalled (unsigned int dlcAppId)
    {
        if (dlcAppId == 0u || ! g_ready.load (std::memory_order_acquire))
            return false;

        auto* apps = SteamApps();
        return apps != nullptr && apps->BIsDlcInstalled ((AppId_t) dlcAppId);
    }

    int steamGetAppInstallDir (unsigned int appId, char* outUtf8, int outBufBytes)
    {
        if (appId == 0u || outUtf8 == nullptr || outBufBytes <= 1
            || ! g_ready.load (std::memory_order_acquire))
            return 0;

        auto* apps = SteamApps();
        if (apps == nullptr)
            return 0;

        outUtf8[0] = '\0';
        const uint32 written = apps->GetAppInstallDir ((AppId_t) appId, outUtf8, (uint32) outBufBytes);
        outUtf8[outBufBytes - 1] = '\0';
        return (int) written;
    }

    bool steamActivateOverlayToWebPage (const char* url)
    {
        if (url == nullptr || url[0] == '\0' || ! g_ready.load (std::memory_order_acquire))
            return false;

        auto* utils   = SteamUtils();
        auto* friends = SteamFriends();
        if (utils == nullptr || friends == nullptr || ! utils->IsOverlayEnabled())
            return false;

        friends->ActivateGameOverlayToWebPage (url);
        return true;
    }

    bool steamInitialiseEx (bool skipRestartIfNecessary)
    {
        if (skipRestartIfNecessary)
        {
            // --autostart 静默常驻路径：跳过 SteamAPI_RestartAppIfNecessary 与 SteamAPI_Init，
            // 避免开机自动启动时强拉 Steam 客户端弹窗、霸占好友「正在游戏」或锁死家庭共享。
            g_restartRequest.store (false, std::memory_order_release);
            return false;
        }
        return steamInitialise();
    }

    const Backend g_backend
    {
        &steamInitialise,
        &steamShutdown,
        &steamTick,
        &steamAvailable,
        &steamUnlock,
        &steamIndicateProgress,
        &steamIsUnlocked,
        &steamRestartRequested,
        &steamIsDlcInstalled,
        &steamGetAppInstallDir,
        &steamActivateOverlayToWebPage,
        &steamInitialiseEx
    };

    // 静态注册：保证 main() 之前后端就已就位（早于 JUCEApplication::initialise）。
    struct BackendRegistrar
    {
        BackendRegistrar()  { detail::installBackend (&g_backend); }
        ~BackendRegistrar() { detail::installBackend (nullptr); }
    };

    BackendRegistrar g_registrar;
}

} // namespace y2k::steam

#endif // Y2K_STEAM
