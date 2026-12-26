// ==========================================================
// Y2KAchievements.cpp
//   成就触发逻辑实现。只依赖 y2k::steam 的薄封装，不含任何 Steamworks 头。
//
//   19 条成就包含下列原有 7 条和 P11 新增 12 条。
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
#include <iterator>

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

    // A pending request suppresses repeated UI/audio events, but is never proof
    // of a Steam unlock. Only confirmed originals count towards the 7/7 bonus.
    struct AchievementSlot
    {
        const char* apiName;
        bool original = false;
        bool unlocked = false;
        bool pending = false;
        bool savePending = false;
        int failures = 0;
        double retryIn = 0.0;
    };

    AchievementSlot gFirstBoot        { ids::firstBoot, true };
    AchievementSlot gMarathon         { ids::marathon, true };
    AchievementSlot gMilkdropDiver    { ids::milkdropDiver, true };
    AchievementSlot gPaletteSmith     { ids::paletteSmith, true };
    AchievementSlot gCapture          { ids::capture, true };
    AchievementSlot gLoudnessMaster   { ids::loudnessMaster, true };
    AchievementSlot gWebsiteVisited   { ids::isaacDeptStore, true };
    AchievementSlot gShareCard        { ids::shareCard };
    AchievementSlot gBeatMv           { ids::beatMv };
    AchievementSlot gWinampDj         { ids::winampDj };
    AchievementSlot gWinampSkin       { ids::winampSkin };
    AchievementSlot gPetHatch         { ids::petHatch };
    AchievementSlot gPetBondLv3       { ids::petBondLv3 };
    AchievementSlot gPetToyPlay       { ids::petToyPlay };
    AchievementSlot gTrackCard        { ids::trackCard };
    AchievementSlot gSkinExplorer     { ids::skinExplorer };
    AchievementSlot gTransparentMode  { ids::transparentMode };
    AchievementSlot gPresetSwitcher   { ids::presetSwitcher };
    AchievementSlot gStickDock        { ids::stickDock };

    AchievementSlot* const kSlots[] = {
        &gFirstBoot, &gMarathon, &gMilkdropDiver, &gPaletteSmith, &gCapture,
        &gLoudnessMaster, &gWebsiteVisited, &gShareCard, &gBeatMv, &gWinampDj,
        &gWinampSkin, &gPetHatch, &gPetBondLv3, &gPetToyPlay, &gTrackCard,
        &gSkinExplorer, &gTransparentMode, &gPresetSwitcher, &gStickDock
    };
    static_assert (std::size (kSlots) == ids::kTotalAchievementCount);

    uint32_t gTriedSkinsMask = 0u;
    juce::StringArray gTriedLayoutIds;
    bool gBootChecked = false;
    bool gBonusProcessed = false;
    int gStatsWaitTicks = 0;

    void resetSession() noexcept
    {
        for (auto* slot : kSlots)
            *slot = { slot->apiName, slot->original };
        gBootChecked = gBonusProcessed = false;
        gStatsWaitTicks = 0;
    }

    AchievementSlot* findAchievementSlot (const juce::String& name) noexcept
    {
        for (auto* slot : kSlots)
            if (name == slot->apiName)
                return slot;
        return nullptr;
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

        juce::StringArray pending;
        for (const auto* slot : kSlots)
            if (slot->pending && slot->savePending)
                pending.add (slot->apiName);
        if (pending.isEmpty())
            gSettings->removeValue (kKeyPendingAchievements);
        else
            gSettings->setValue (kKeyPendingAchievements, pending.joinIntoString (","));
    }

    void saveQueue()
    {
        persist();
        gSettings->saveIfNeeded();
    }

    bool statsReady()
    {
        return y2k::steam::available() && y2k::steam::userStatsReady();
    }

    void noteResult (AchievementSlot& slot, bool success)
    {
        slot.unlocked = success;
        slot.pending = ! success;
        if (! success)
        {
            ++slot.failures;
            slot.retryIn = kPendingRetryIntervalSeconds;
        }
    }

    // Coalesce replays into a single StoreStats call. A partial batch must
    // never grant an undefined ID or impede successfully submitted siblings.
    void submit (AchievementSlot* const* batch, int count)
    {
        if (count == 0)
            return;

        if (count == 1)
        {
            noteResult (*batch[0], y2k::steam::unlock (batch[0]->apiName));
            return;
        }

        const char* names[ids::kTotalAchievementCount] {};
        for (int i = 0; i < count; ++i)
            names[i] = batch[i]->apiName;

        const bool allGranted = y2k::steam::unlockBatch (names, count) == count;
        for (int i = 0; i < count; ++i)
            noteResult (*batch[i], allGranted || y2k::steam::isUnlocked (names[i]));
    }

    // Called only with ready stats, at boot or after confirming another original.
    // v3.7.1 awards the expansion to anyone who reaches 7/7, even mid-session.
    void checkLegacyCompletion()
    {
        if (gBonusProcessed)
            return;

        for (auto* slot : kSlots)
        {
            if (! slot->original || slot->unlocked)
                continue;

            if (slot->pending || ! y2k::steam::isUnlocked (slot->apiName))
                return;

            noteResult (*slot, true);
        }

        // Failed bonuses retry in memory only. A new session first rechecks
        // the account's 7/7. Directly earned events retain their own retries.
        gBonusProcessed = true;
        AchievementSlot* batch[ids::kTotalAchievementCount] {};
        int count = 0;
        for (auto* slot : kSlots)
            if (! slot->original && ! slot->unlocked && ! slot->pending)
                batch[count++] = slot;
        submit (batch, count);
    }

    void unlockOnce (AchievementSlot& slot)
    {
        if (slot.unlocked || ! y2k::steam::backendLinked())
            return;

        if (! slot.pending)
        {
            if (gBootChecked && statsReady())
            {
                noteResult (slot, y2k::steam::unlock (slot.apiName));
                if (slot.unlocked)
                {
                    if (slot.original)
                        checkLegacyCompletion();
                    return;
                }
            }
            else
            {
                slot.pending = true;
            }
        }

        // Even a one-off event can arrive during startup or an online failure.
        // First boot runs on every launch, so keep that one in memory only.
        if (&slot != &gFirstBoot && ! slot.savePending)
        {
            slot.savePending = true;
            saveQueue();
        }
    }

    void replayPending (double dt, bool atBoot)
    {
        AchievementSlot* batch[ids::kTotalAchievementCount] {};
        int count = 0;
        for (auto* slot : kSlots)
        {
            if (! slot->pending || slot->failures > kMaxPendingRetryAttempts)
                continue;

            slot->retryIn -= dt;
            if (slot->retryIn <= 0.0)
                batch[count++] = slot;
        }

        if (! atBoot && (count == 0 || ! statsReady()))
            return;

        submit (batch, count);
        bool changed = false;
        bool checkBonus = atBoot;
        for (int i = 0; i < count; ++i)
        {
            if (batch[i]->unlocked)
            {
                changed |= batch[i]->savePending;
                checkBonus |= batch[i]->original;
            }
        }

        if (checkBonus)
            checkLegacyCompletion();
        if (changed)
            saveQueue();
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
    resetSession();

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

    const auto savedPending = settings.getValue (kKeyPendingAchievements);
    if (savedPending.isNotEmpty())
    {
        juce::StringArray tokens;
        tokens.addTokens (savedPending, ",", "");
        bool sanitized = false;
        for (const auto& raw : tokens)
        {
            auto* slot = findAchievementSlot (raw.trim());
            if (slot == nullptr || slot == &gFirstBoot || slot->pending)
            {
                sanitized = true;
                continue;
            }
            slot->pending = slot->savePending = true;
        }
        if (sanitized)
            saveQueue();
    }

    // Reconstruct cumulative achievements without spending retry attempts
    // before Steam has loaded the current account's stats.
    if (gRuntimeSeconds >= kMarathonSeconds)
        gMarathon.pending = true;
    if (gPresetNames.size() >= kPresetsForDiver)
        gMilkdropDiver.pending = true;
    if (countBits (gTriedSkinsMask) >= kSkinsForExplorer)
        gSkinExplorer.pending = true;
    if (gTriedLayoutIds.size() >= kLayoutsForSwitcher)
        gPresetSwitcher.pending = true;

    onSteamTick();
}

void detach()
{
    persist();

    gSettings = nullptr;
    gRuntimeSeconds                = 0.0;
    gLoudnessHoldSeconds           = 0.0;
    gSecondsSincePersist           = 0.0;
    resetSession();
    gPresetNames.clear();
    gTriedSkinsMask = 0u;
    gTriedLayoutIds.clear();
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
    unlockOnce (gFirstBoot);
}

// ----------------------------------------------------------
// #4 主题保存（后台只剩「调色师」，不再有主题数量成就）
// ----------------------------------------------------------
void reportThemeSaved (int /*librarySize*/)
{
    if (gSettings == nullptr)
        return;

    unlockOnce (gPaletteSmith);
}

// ----------------------------------------------------------
// #5 录音片段保存
// ----------------------------------------------------------
void reportClipSaved()
{
    if (gSettings == nullptr)
        return;

    unlockOnce (gCapture);
}

// ----------------------------------------------------------
// #3 Milkdrop 预设（按文件名去重，内置库 / 收藏库同名视为同一个）
// ----------------------------------------------------------
void reportMilkdropPreset (const juce::String& presetPath)
{
    if (gSettings == nullptr || presetPath.isEmpty())
        return;

    const auto name = presetPath.substring (juce::jmax (presetPath.lastIndexOfChar ('/'),
                                                        presetPath.lastIndexOfChar ('\\')) + 1);
    if (name.isEmpty() || gPresetNames.contains (name))
        return;

    gPresetNames.addIfNotAlreadyThere (name);

    // 超过上限时丢最早的记录：只影响"见过几个"的统计精度，
    // 不影响成就本身（阈值远小于上限）。
    while (gPresetNames.size() > kMaxTrackedPresets)
        gPresetNames.remove (0);

    persist();

    if (gPresetNames.size() >= kPresetsForDiver)
        unlockOnce (gMilkdropDiver);
}

// ----------------------------------------------------------
// #6 响度计短期读数 -14 LUFS ±10 稳定 1 s
// ----------------------------------------------------------
void reportShortTermLufs (float lufsS, double deltaSeconds)
{
    if (gSettings == nullptr || gLoudnessMaster.unlocked || deltaSeconds <= 0.0)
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
        unlockOnce (gLoudnessMaster);
}

// ----------------------------------------------------------
// #2 会话心跳（累计运行时长）
// ----------------------------------------------------------
void sessionTick (double deltaSeconds)
{
    if (gSettings == nullptr || deltaSeconds <= 0.0)
        return;

    const double dt = juce::jlimit (0.0, 5.0, deltaSeconds);  // 防休眠唤醒后一次性跳变

    if (! gBootChecked)
        onSteamTick();
    else
        replayPending (dt, false);

    gRuntimeSeconds += dt;

    if (! gMarathon.unlocked && gRuntimeSeconds >= kMarathonSeconds)
        unlockOnce (gMarathon);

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
    if (gSettings == nullptr || gBootChecked || ! y2k::steam::backendLinked())
        return;

    // Keep waiting after a slow startup without polling at 5 Hz forever.
    // Once ready this entire path becomes an early return.
    constexpr int fastTicks = 150;
    constexpr int slowInterval = 10;
    if (++gStatsWaitTicks > fastTicks)
    {
        if (gStatsWaitTicks < fastTicks + slowInterval)
            return;
        gStatsWaitTicks = fastTicks;
    }

    if (statsReady())
    {
        gBootChecked = true;
        replayPending (0.0, true);
    }
}

// ----------------------------------------------------------
// #7 点击左上角标题打开官网
// ----------------------------------------------------------
void reportWebsiteVisited()
{
    if (gSettings == nullptr)
        return;

    unlockOnce (gWebsiteVisited);
}

// ----------------------------------------------------------
// P11 扩容成就触发点（全部仅限消息线程调用，带本地锁存防重复 IPC）
// ----------------------------------------------------------
void reportShareCardSaved()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (gShareCard);
}

void reportVideoExported()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (gBeatMv);
}

void reportWinampUsed()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (gWinampDj);
}

void reportWinampSkinApplied()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (gWinampSkin);
}

void reportPetHatched()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (gPetHatch);
}

void reportPetIntimacyLevel (int level)
{
    if (gSettings == nullptr)
        return;
    if (level >= 3)
        unlockOnce (gPetBondLv3);
}

void reportPetToyPlayed()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (gPetToyPlay);
}

void reportTrackCardEdited()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (gTrackCard);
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
        unlockOnce (gSkinExplorer);
}

void reportBackdropSwitched (int backdropMode)
{
    if (gSettings == nullptr)
        return;
    // normal(0), greenScreen(1), transparent(2), transparentClickThrough(3)
    if (backdropMode >= 1 && backdropMode <= 3)
        unlockOnce (gTransparentMode);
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
            unlockOnce (gPresetSwitcher);
    }
}

void reportStickDockUsed()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (gStickDock);
}

} // namespace y2k::ach
