// ==========================================================
// Y2KAchievements.cpp
//   成就触发逻辑实现。只依赖 y2k::steam 的薄封装，不含任何 Steamworks 头。
//
//   后台成就已由 16 条精简为 7 条（2026-11-09），本文件与之严格一一对应：
//     #1 ACH_FIRST_BOOT        reportFirstBoot()          初次启动
//     #2 ACH_MARATHON          sessionTick() 累计 10 h    忠实用户（唯一的长期成就）
//     #3 ACH_MILKDROP_DIVER    reportMilkdropPreset() 5 个深潜
//     #4 ACH_PALETTE_SMITH     reportThemeSaved()         调色师
//     #5 ACH_CAPTURE           reportClipSaved()          录下来
//     #6 ACH_LOUDNESS_MASTER   reportShortTermLufs()      响度达标
//     #7 ACH_ISAAC_DEPT_STORE  reportWebsiteVisited()     艾萨克百货大楼
//
//   设计原则：除 #2 忠实用户（累计 10 小时）外，其余成就都应"顺手就能拿到"，
//   不要设需要刻意刷的门槛。
// ==========================================================

#include "source/steam/Y2KAchievements.h"
#include "source/steam/Y2KSteam.h"

#include <cmath>

namespace y2k::ach
{

namespace
{
    // ---- settings key ----
    //   ★ 绝对不能改名：老用户 / 测试玩家的存档里已有累计进度，
    //     改名等于把「忠实用户」「深潜」的进度清零。
    constexpr const char* kKeyRuntimeSeconds      = "steam.runtimeSeconds";
    constexpr const char* kKeyPresetCount         = "steam.presetCount";
    constexpr const char* kKeyPresetPrefix        = "steam.preset";
    constexpr const char* kKeySkinsMask           = "steam.skinsMask";
    constexpr const char* kKeyLayoutIds           = "steam.layoutIds";
    constexpr const char* kKeyPendingAchievements = "steam.pendingAchievements";

    constexpr int    kMaxPendingRetryAttempts     = 3;
    constexpr double kPendingRetryIntervalSeconds = 2.0;

    // ---- 判定阈值 ----
    //   ★ 设计目标：除 10h 陪伴时长外，全部成就都应当"顺手就能拿到"。
    constexpr double kMarathonSeconds     = 10.0 * 3600.0;   // #2 累计 10 小时
    constexpr double kLoudnessHoldSeconds = 1.0;             // #6 稳定 1 s（原 2 s，过严）
    constexpr float  kLoudnessTargetLufs  = -14.0f;
    constexpr float  kLoudnessTolerance   = 10.0f;           // ±10 LU（覆盖 -24 ~ -4）
                                                            //   2026-11-09 实测：用户播放的内容短期响度约 -7 LUFS，
                                                            //   原 ±0.5 差 7 LU 永远进不了窗；±1.5 也不够。
                                                            //   -14 仍作为"理想目标"保留在文案里，判定给足容差。

    constexpr int kPresetsForDiver     = 5;    // #3 累计 5 个不同 Milkdrop 预设
    constexpr int kMaxTrackedPresets   = 16;   // 存档上限，避免无限增长
    constexpr int kSkinsForExplorer    = 3;    // P11 体验 3 种以上皮肤
    constexpr int kLayoutsForSwitcher  = 5;    // P11 切换 5 个不同布局预设
    constexpr int kMaxTrackedLayouts   = 16;   // 布局记录上限

    constexpr double kPersistIntervalSeconds = 300.0;  // 5 分钟落盘一次

    juce::PropertiesFile* gSettings = nullptr;

    double gRuntimeSeconds      = 0.0;
    double gLoudnessHoldSeconds = 0.0;
    double gSecondsSincePersist = 0.0;

    // 进程级本地解锁锁存：避免 60–120 Hz reportShortTermLufs / 1 Hz sessionTick
    // 在已解锁后持续向 Steam 主线程发送重复 IPC 请求（退出 Steam 时会引发死管道阻塞）。
    bool gFirstBootLatched       = false;
    bool gMarathonLatched        = false;
    bool gMilkdropDiverLatched   = false;
    bool gPaletteSmithLatched    = false;
    bool gCaptureLatched         = false;
    bool gLoudnessMasterLatched  = false;
    bool gWebsiteVisitedLatched  = false;
    bool gShareCardLatched       = false;
    bool gBeatMvLatched          = false;
    bool gWinampDjLatched        = false;
    bool gWinampSkinLatched      = false;
    bool gPetHatchLatched        = false;
    bool gPetBondLv3Latched      = false;
    bool gPetToyPlayLatched      = false;
    bool gTrackCardLatched       = false;
    bool gSkinExplorerLatched    = false;
    bool gTransparentModeLatched = false;
    bool gPresetSwitcherLatched  = false;
    bool gStickDockLatched       = false;

    uint32_t          gTriedSkinsMask           = 0u;
    juce::StringArray gTriedLayoutIds;
    juce::StringArray gPendingUnlockIds;
    int               gPendingRetryAttempts     = 0;
    double            gSecondsSincePendingRetry = 0.0;
    bool              gLegacyCompletionCheckedAtBoot = false;
    bool              gLegacyCompletionGranted       = false;
    int               gLegacyStatsWaitTicks          = 0;
    bool              gLegacyGrantInProgress         = false;

    constexpr int kMaxLegacyStatsWaitTicks = 150; // 200ms * 150 = 30s 等待 UserStatsReceived_t 上限

    struct AchievementSlot
    {
        const char* apiName;
        bool*       latch;
    };

    const AchievementSlot* getLegacyOriginalSlots (int& outCount) noexcept
    {
        static const AchievementSlot kLegacySlots[] = {
            { ids::firstBoot,       &gFirstBootLatched },
            { ids::marathon,        &gMarathonLatched },
            { ids::milkdropDiver,   &gMilkdropDiverLatched },
            { ids::paletteSmith,    &gPaletteSmithLatched },
            { ids::capture,         &gCaptureLatched },
            { ids::loudnessMaster,  &gLoudnessMasterLatched },
            { ids::isaacDeptStore,  &gWebsiteVisitedLatched },
        };
        outCount = static_cast<int> (sizeof (kLegacySlots) / sizeof (kLegacySlots[0]));
        return kLegacySlots;
    }

    const AchievementSlot* getExpansionSlots (int& outCount) noexcept
    {
        static const AchievementSlot kExpansionSlots[] = {
            { ids::shareCard,       &gShareCardLatched },
            { ids::beatMv,          &gBeatMvLatched },
            { ids::winampDj,        &gWinampDjLatched },
            { ids::winampSkin,      &gWinampSkinLatched },
            { ids::petHatch,        &gPetHatchLatched },
            { ids::petBondLv3,      &gPetBondLv3Latched },
            { ids::petToyPlay,      &gPetToyPlayLatched },
            { ids::trackCard,       &gTrackCardLatched },
            { ids::skinExplorer,    &gSkinExplorerLatched },
            { ids::transparentMode, &gTransparentModeLatched },
            { ids::presetSwitcher,  &gPresetSwitcherLatched },
            { ids::stickDock,       &gStickDockLatched },
        };
        outCount = static_cast<int> (sizeof (kExpansionSlots) / sizeof (kExpansionSlots[0]));
        return kExpansionSlots;
    }

    bool isLegacyOriginalAchievement (const char* apiName) noexcept
    {
        if (apiName == nullptr || apiName[0] == '\0')
            return false;
        int n = 0;
        const auto* legacy = getLegacyOriginalSlots (n);
        for (int i = 0; i < n; ++i)
            if (juce::String (apiName) == legacy[i].apiName)
                return true;
        return false;
    }

    void persist();

    void tryGrantLegacyAllAchievementsCompletion (bool markBootCheckDoneWhenReady)
    {
        if (gSettings == nullptr || gLegacyCompletionGranted || gLegacyGrantInProgress)
            return;

        if (! y2k::steam::available() || ! y2k::steam::userStatsReady())
            return;

        if (markBootCheckDoneWhenReady)
            gLegacyCompletionCheckedAtBoot = true;

        int legacyCount = 0;
        const auto* legacy = getLegacyOriginalSlots (legacyCount);
        for (int i = 0; i < legacyCount; ++i)
        {
            const bool unlocked = (legacy[i].latch != nullptr && *(legacy[i].latch))
                                  || y2k::steam::isUnlocked (legacy[i].apiName);
            if (! unlocked)
                return;
            if (legacy[i].latch != nullptr)
                *(legacy[i].latch) = true;
        }

        // 原有 7 条成就已全部达成（含老 100% 玩家及后续凑齐原 7 条的玩家）：
        // 一次性批量解锁新增的 12 条成就（仅 1 次 StoreStats），立刻恢复/达成 19/19 全成就。
        gLegacyGrantInProgress = true;

        int expCount = 0;
        const auto* expansion = getExpansionSlots (expCount);
        const char* batchNames[ids::kTotalAchievementCount] {};
        int batchCount = 0;
        for (int i = 0; i < expCount; ++i)
        {
            if (expansion[i].latch == nullptr || ! *(expansion[i].latch))
                batchNames[batchCount++] = expansion[i].apiName;
        }

        const int granted = (batchCount > 0)
                                ? y2k::steam::unlockBatch (batchNames, batchCount)
                                : 0;

        bool pendingChanged = false;
        bool allExpansionDone = true;
        for (int i = 0; i < expCount; ++i)
        {
            const bool isNowDone = (expansion[i].latch != nullptr && *(expansion[i].latch))
                                   || (granted == batchCount && batchCount > 0)
                                   || y2k::steam::isUnlocked (expansion[i].apiName);
            if (isNowDone)
            {
                if (expansion[i].latch != nullptr)
                    *(expansion[i].latch) = true;
                const juce::String id (expansion[i].apiName);
                if (gPendingUnlockIds.contains (id))
                {
                    gPendingUnlockIds.removeString (id, false);
                    pendingChanged = true;
                }
            }
            else
            {
                allExpansionDone = false;
            }
        }

        if (allExpansionDone)
            gLegacyCompletionGranted = true;

        if (pendingChanged)
        {
            persist();
            if (gSettings != nullptr)
                gSettings->saveIfNeeded();
        }

        gLegacyGrantInProgress = false;
    }

    const AchievementSlot* findAchievementSlot (const juce::String& apiName) noexcept
    {
        static const AchievementSlot kSlots[] = {
            { ids::firstBoot,       &gFirstBootLatched },
            { ids::marathon,        &gMarathonLatched },
            { ids::milkdropDiver,   &gMilkdropDiverLatched },
            { ids::paletteSmith,    &gPaletteSmithLatched },
            { ids::capture,         &gCaptureLatched },
            { ids::loudnessMaster,  &gLoudnessMasterLatched },
            { ids::isaacDeptStore,  &gWebsiteVisitedLatched },
            { ids::shareCard,       &gShareCardLatched },
            { ids::beatMv,          &gBeatMvLatched },
            { ids::winampDj,        &gWinampDjLatched },
            { ids::winampSkin,      &gWinampSkinLatched },
            { ids::petHatch,        &gPetHatchLatched },
            { ids::petBondLv3,      &gPetBondLv3Latched },
            { ids::petToyPlay,      &gPetToyPlayLatched },
            { ids::trackCard,       &gTrackCardLatched },
            { ids::skinExplorer,    &gSkinExplorerLatched },
            { ids::transparentMode, &gTransparentModeLatched },
            { ids::presetSwitcher,  &gPresetSwitcherLatched },
            { ids::stickDock,       &gStickDockLatched },
        };
        static_assert (sizeof (kSlots) / sizeof (kSlots[0]) == ids::kTotalAchievementCount,
                       "Achievement slot table must cover all ids::kTotalAchievementCount achievements");

        for (const auto& slot : kSlots)
            if (apiName == slot.apiName)
                return &slot;
        return nullptr;
    }

    void resetLatches() noexcept
    {
        gFirstBootLatched       = false;
        gMarathonLatched        = false;
        gMilkdropDiverLatched   = false;
        gPaletteSmithLatched    = false;
        gCaptureLatched         = false;
        gLoudnessMasterLatched  = false;
        gWebsiteVisitedLatched  = false;
        gShareCardLatched       = false;
        gBeatMvLatched          = false;
        gWinampDjLatched        = false;
        gWinampSkinLatched      = false;
        gPetHatchLatched        = false;
        gPetBondLv3Latched      = false;
        gPetToyPlayLatched      = false;
        gTrackCardLatched       = false;
        gSkinExplorerLatched    = false;
        gTransparentModeLatched = false;
        gPresetSwitcherLatched  = false;
        gStickDockLatched       = false;
    }

    int countBits (uint32_t v) noexcept
    {
        int n = 0;
        while (v != 0u)
        {
            v &= (v - 1u);
            ++n;
        }
        return n;
    }

    juce::StringArray gPresetNames;

    void persist()
    {
        if (gSettings == nullptr)
            return;

        gSettings->setValue (kKeyRuntimeSeconds, juce::roundToInt (gRuntimeSeconds));
        gSettings->setValue (kKeyPresetCount,    gPresetNames.size());

        for (int i = 0; i < gPresetNames.size(); ++i)
            gSettings->setValue (juce::String (kKeyPresetPrefix) + juce::String (i),
                                 gPresetNames[i]);

        // 清掉可能残留的多余下标（预设集合变小 / 首次写入时）
        for (int i = gPresetNames.size(); i < kMaxTrackedPresets; ++i)
            gSettings->removeValue (juce::String (kKeyPresetPrefix) + juce::String (i));

        gSettings->setValue (kKeySkinsMask, static_cast<int> (gTriedSkinsMask));
        gSettings->setValue (kKeyLayoutIds, gTriedLayoutIds.joinIntoString (","));

        if (gPendingUnlockIds.isEmpty())
        {
            if (gSettings->containsKey (kKeyPendingAchievements))
                gSettings->removeValue (kKeyPendingAchievements);
        }
        else
        {
            gSettings->setValue (kKeyPendingAchievements, gPendingUnlockIds.joinIntoString (","));
        }
    }

    void unlockOnce (const char* apiName, bool& latch, bool queueWhenOffline = true)
    {
        if (latch || apiName == nullptr || apiName[0] == '\0')
            return;

        if (y2k::steam::unlock (apiName))
        {
            latch = true;
            const juce::String id (apiName);
            if (gPendingUnlockIds.contains (id))
            {
                gPendingUnlockIds.removeString (id, false);
                persist();
                if (gSettings != nullptr)
                    gSettings->saveIfNeeded();
            }
            if (isLegacyOriginalAchievement (apiName))
                tryGrantLegacyAllAchievementsCompletion (false);
            return;
        }

        // Steam 构建离线运行（未开 Steam / 免 Steam 直启 / 运行中途关闭 Steam）时，
        // 将已达成成就记入本地待补发队列并立即落盘，待下次经 Steam 启动时自动解锁；
        // 非 Steam 构建与 VST3 插件永不写入该队列。
        if (queueWhenOffline
            && gSettings != nullptr
            && y2k::steam::backendLinked()
            && ! y2k::steam::available())
        {
            latch = true;
            const juce::String id (apiName);
            if (findAchievementSlot (id) != nullptr && ! gPendingUnlockIds.contains (id))
            {
                gPendingUnlockIds.add (id);
                persist();
                gSettings->saveIfNeeded();
            }
        }
    }

    void flushPendingAndCumulativeToSteam (bool checkCumulativeThresholds)
    {
        if (gSettings == nullptr || ! y2k::steam::available())
            return;

        bool pendingChanged = false;
        juce::StringArray remaining;
        for (const auto& id : gPendingUnlockIds)
        {
            const auto* slot = findAchievementSlot (id);
            if (slot == nullptr)
            {
                pendingChanged = true;
                continue;
            }

            if (y2k::steam::unlock (slot->apiName))
            {
                if (slot->latch != nullptr)
                    *(slot->latch) = true;
                pendingChanged = true;
            }
            else
            {
                remaining.addIfNotAlreadyThere (id);
            }
        }

        if (pendingChanged)
        {
            gPendingUnlockIds = remaining;
            persist();
            gSettings->saveIfNeeded();
        }

        if (checkCumulativeThresholds)
        {
            if (! gMarathonLatched && gRuntimeSeconds >= kMarathonSeconds)
                unlockOnce (ids::marathon, gMarathonLatched);
            if (! gMilkdropDiverLatched && gPresetNames.size() >= kPresetsForDiver)
                unlockOnce (ids::milkdropDiver, gMilkdropDiverLatched);
            if (! gSkinExplorerLatched && countBits (gTriedSkinsMask) >= kSkinsForExplorer)
                unlockOnce (ids::skinExplorer, gSkinExplorerLatched);
            if (! gPresetSwitcherLatched && gTriedLayoutIds.size() >= kLayoutsForSwitcher)
                unlockOnce (ids::presetSwitcher, gPresetSwitcherLatched);
        }
    }
}

// ----------------------------------------------------------
// 生命周期
// ----------------------------------------------------------
void attach (juce::PropertiesFile& settings)
{
    gSettings = &settings;

    gRuntimeSeconds      = juce::jmax (0.0, settings.getDoubleValue (kKeyRuntimeSeconds, 0.0));
    gLoudnessHoldSeconds = 0.0;
    gSecondsSincePersist = 0.0;
    resetLatches();

    gPresetNames.clear();
    const int saved = juce::jlimit (0, kMaxTrackedPresets,
                                    settings.getIntValue (kKeyPresetCount, 0));
    for (int i = 0; i < saved; ++i)
    {
        const auto name = settings.getValue (juce::String (kKeyPresetPrefix) + juce::String (i));
        if (name.isNotEmpty())
            gPresetNames.addIfNotAlreadyThere (name);
    }

    gTriedSkinsMask = static_cast<uint32_t> (juce::jmax (0, settings.getIntValue (kKeySkinsMask, 0)));
    gTriedLayoutIds.clear();
    const auto savedLayouts = settings.getValue (kKeyLayoutIds);
    if (savedLayouts.isNotEmpty())
    {
        gTriedLayoutIds.addTokens (savedLayouts, ",", "");
        gTriedLayoutIds.removeEmptyStrings (true);
        gTriedLayoutIds.removeDuplicates (false);
        while (gTriedLayoutIds.size() > kMaxTrackedLayouts)
            gTriedLayoutIds.remove (0);
    }

    gPendingUnlockIds.clear();
    gPendingRetryAttempts          = 0;
    gSecondsSincePendingRetry      = 0.0;
    gLegacyCompletionCheckedAtBoot = false;
    gLegacyCompletionGranted       = false;
    gLegacyStatsWaitTicks          = 0;
    gLegacyGrantInProgress         = false;
    const auto savedPending = settings.getValue (kKeyPendingAchievements);
    if (savedPending.isNotEmpty())
    {
        juce::StringArray tokens;
        tokens.addTokens (savedPending, ",", "");
        tokens.removeEmptyStrings (true);
        bool sanitized = false;
        for (const auto& raw : tokens)
        {
            const auto token = raw.trim();
            if (findAchievementSlot (token) == nullptr || gPendingUnlockIds.contains (token))
            {
                sanitized = true;
                continue;
            }
            gPendingUnlockIds.add (token);
        }
        if (sanitized)
        {
            persist();
            gSettings->saveIfNeeded();
        }
    }

    // 若本次经 Steam 客户端启动且连接就绪，立刻回放离线积攒的待补发成就与已达标的累计型成就；
    // 若 Steam 统计缓存已就绪，同步检查原 7 条旧成就全解兜底。
    flushPendingAndCumulativeToSteam (/*checkCumulativeThresholds=*/ true);
    tryGrantLegacyAllAchievementsCompletion (/*markBootCheckDoneWhenReady=*/ true);
}

void detach()
{
    persist();

    gSettings = nullptr;
    gRuntimeSeconds                = 0.0;
    gLoudnessHoldSeconds           = 0.0;
    gSecondsSincePersist           = 0.0;
    gPendingRetryAttempts          = 0;
    gSecondsSincePendingRetry      = 0.0;
    gLegacyCompletionCheckedAtBoot = false;
    gLegacyCompletionGranted       = false;
    gLegacyStatsWaitTicks          = 0;
    gLegacyGrantInProgress         = false;
    resetLatches();
    gPresetNames.clear();
    gTriedSkinsMask = 0u;
    gTriedLayoutIds.clear();
    gPendingUnlockIds.clear();
}

void flush()
{
    persist();
    gSecondsSincePersist = 0.0;
}

bool isActive()
{
    return gSettings != nullptr;
}

double getCumulativeRuntimeSeconds() noexcept
{
    return gRuntimeSeconds;
}

// ----------------------------------------------------------
// #1 初次启动
// ----------------------------------------------------------
void reportFirstBoot()
{
    if (gSettings == nullptr)
        return;

    // 不做本地磁盘标记：Steam 账号侧的解锁状态才是真值，仅进程内锁存防重复 IPC；
    // 且每次启动都会调用 reportFirstBoot()，无需写入离线待补发队列。
    unlockOnce (ids::firstBoot, gFirstBootLatched, /*queueWhenOffline=*/ false);
}

// ----------------------------------------------------------
// #4 主题保存（后台只剩「调色师」，不再有主题数量成就）
// ----------------------------------------------------------
void reportThemeSaved (int /*librarySize*/)
{
    if (gSettings == nullptr)
        return;

    unlockOnce (ids::paletteSmith, gPaletteSmithLatched);
}

// ----------------------------------------------------------
// #5 录音片段保存
// ----------------------------------------------------------
void reportClipSaved()
{
    if (gSettings == nullptr)
        return;

    unlockOnce (ids::capture, gCaptureLatched);
}

// ----------------------------------------------------------
// #3 Milkdrop 预设（按文件名去重，内置库 / 收藏库同名视为同一个）
// ----------------------------------------------------------
void reportMilkdropPreset (const juce::String& presetPath)
{
    if (gSettings == nullptr || presetPath.isEmpty())
        return;

    const auto name = juce::File (presetPath).getFileName();
    if (name.isEmpty() || gPresetNames.contains (name))
        return;

    gPresetNames.addIfNotAlreadyThere (name);

    // 超过上限时丢最早的记录：只影响"见过几个"的统计精度，
    // 不影响成就本身（阈值远小于上限）。
    while (gPresetNames.size() > kMaxTrackedPresets)
        gPresetNames.remove (0);

    persist();

    if (gPresetNames.size() >= kPresetsForDiver)
        unlockOnce (ids::milkdropDiver, gMilkdropDiverLatched);
}

// ----------------------------------------------------------
// #6 响度计短期读数 -14 LUFS ±1.5 稳定 1 s
// ----------------------------------------------------------
void reportShortTermLufs (float lufsS, double deltaSeconds)
{
    if (gSettings == nullptr || gLoudnessMasterLatched || deltaSeconds <= 0.0)
        return;

    // lufsS 在无信号时是 -144（静音哨兵），不参与判定
    const bool inRange = (lufsS > -100.0f)
                      && (std::abs (lufsS - kLoudnessTargetLufs) <= kLoudnessTolerance);

    if (! inRange)
    {
        gLoudnessHoldSeconds = 0.0;
        return;
    }

    gLoudnessHoldSeconds += juce::jlimit (0.0, 0.25, deltaSeconds);  // 防掉帧跳变

    if (gLoudnessHoldSeconds >= kLoudnessHoldSeconds)
        unlockOnce (ids::loudnessMaster, gLoudnessMasterLatched);
}

// ----------------------------------------------------------
// #2 会话心跳（累计运行时长）
// ----------------------------------------------------------
void sessionTick (double deltaSeconds)
{
    if (gSettings == nullptr || deltaSeconds <= 0.0)
        return;

    const double dt = juce::jlimit (0.0, 5.0, deltaSeconds);  // 防休眠唤醒后一次性跳变

    gRuntimeSeconds += dt;

    if (! gMarathonLatched && gRuntimeSeconds >= kMarathonSeconds)
        unlockOnce (ids::marathon, gMarathonLatched);

    if (! gPendingUnlockIds.isEmpty()
        && y2k::steam::available()
        && gPendingRetryAttempts < kMaxPendingRetryAttempts)
    {
        gSecondsSincePendingRetry += dt;
        if (gSecondsSincePendingRetry >= kPendingRetryIntervalSeconds)
        {
            gSecondsSincePendingRetry = 0.0;
            ++gPendingRetryAttempts;
            flushPendingAndCumulativeToSteam (/*checkCumulativeThresholds=*/ false);
        }
    }

    if (! gLegacyCompletionCheckedAtBoot && ! gLegacyCompletionGranted)
        onSteamTick();

    gSecondsSincePersist += dt;
    if (gSecondsSincePersist >= kPersistIntervalSeconds)
    {
        persist();
        gSecondsSincePersist = 0.0;

        // 累计值定期落盘：崩溃 / 强杀也不会把「忠实用户」的进度清零。
        //   5 分钟一次，且不在音频线程 → 不会与 Auto-Cloud 形成频繁上传。
        if (gSettings != nullptr)
            gSettings->saveIfNeeded();
    }
}

void onSteamTick()
{
    if (gSettings == nullptr || gLegacyCompletionCheckedAtBoot || gLegacyCompletionGranted)
        return;

    if (! y2k::steam::available())
        return;

    if (y2k::steam::userStatsReady())
    {
        tryGrantLegacyAllAchievementsCompletion (/*markBootCheckDoneWhenReady=*/ true);
        return;
    }

    if (++gLegacyStatsWaitTicks >= kMaxLegacyStatsWaitTicks)
        gLegacyCompletionCheckedAtBoot = true;
}

// ----------------------------------------------------------
// #7 点击左上角标题打开官网
// ----------------------------------------------------------
void reportWebsiteVisited()
{
    if (gSettings == nullptr)
        return;

    unlockOnce (ids::isaacDeptStore, gWebsiteVisitedLatched);
}

// ----------------------------------------------------------
// P11 扩容成就触发点（全部仅限消息线程调用，带本地锁存防重复 IPC）
// ----------------------------------------------------------
void reportShareCardSaved()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::shareCard, gShareCardLatched);
}

void reportVideoExported()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::beatMv, gBeatMvLatched);
}

void reportWinampUsed()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::winampDj, gWinampDjLatched);
}

void reportWinampSkinApplied()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::winampSkin, gWinampSkinLatched);
}

void reportPetHatched()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::petHatch, gPetHatchLatched);
}

void reportPetIntimacyLevel (int level)
{
    if (gSettings == nullptr)
        return;
    if (level >= 3)
        unlockOnce (ids::petBondLv3, gPetBondLv3Latched);
}

void reportPetToyPlayed()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::petToyPlay, gPetToyPlayLatched);
}

void reportTrackCardEdited()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::trackCard, gTrackCardLatched);
}

void reportSkinSwitched (int skinId)
{
    if (gSettings == nullptr || skinId < 0 || skinId >= 31)
        return;
    const uint32_t bit = (1u << static_cast<uint32_t> (skinId));
    if ((gTriedSkinsMask & bit) == 0u)
    {
        gTriedSkinsMask |= bit;
        persist();
    }
    if (countBits (gTriedSkinsMask) >= kSkinsForExplorer)
        unlockOnce (ids::skinExplorer, gSkinExplorerLatched);
}

void reportBackdropSwitched (int backdropMode)
{
    if (gSettings == nullptr)
        return;
    // BackdropMode::normal == 0; transparent(1) / greenScreen(2) / transparentClickThrough(3)
    if (backdropMode != 0)
        unlockOnce (ids::transparentMode, gTransparentModeLatched);
}

void reportLayoutPresetApplied (int presetId)
{
    if (gSettings == nullptr)
        return;

    if (presetId > 0)
    {
        const auto token = juce::String (presetId);
        if (! gTriedLayoutIds.contains (token))
        {
            gTriedLayoutIds.add (token);
            while (gTriedLayoutIds.size() > kMaxTrackedLayouts)
                gTriedLayoutIds.remove (0);
            persist();
        }
        if (gTriedLayoutIds.size() >= kLayoutsForSwitcher)
            unlockOnce (ids::presetSwitcher, gPresetSwitcherLatched);
    }
}

void reportStickDockUsed()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::stickDock, gStickDockLatched);
}

} // namespace y2k::ach
