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
    constexpr const char* kKeyRuntimeSeconds = "steam.runtimeSeconds";
    constexpr const char* kKeyPresetCount    = "steam.presetCount";
    constexpr const char* kKeyPresetPrefix   = "steam.preset";
    constexpr const char* kKeySkinsMask      = "steam.skinsMask";
    constexpr const char* kKeyLayoutIds      = "steam.layoutIds";

    // ---- 判定阈值 ----
    //   ★ 设计目标：除 10h / 50h / 100h 陪伴时长外，全部成就都应当"顺手就能拿到"。
    constexpr double kMarathonSeconds     = 10.0 * 3600.0;   // #2 累计 10 小时
    constexpr double kMarathon50hSeconds  = 50.0 * 3600.0;   // P11 累计 50 小时
    constexpr double kMarathon100hSeconds = 100.0 * 3600.0;  // P11 累计 100 小时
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
    bool gMarathon50hLatched     = false;
    bool gMarathon100hLatched    = false;
    bool gMilkdropDiverLatched   = false;
    bool gPaletteSmithLatched    = false;
    bool gCaptureLatched         = false;
    bool gLoudnessMasterLatched  = false;
    bool gWebsiteVisitedLatched  = false;
    bool gShareCardLatched       = false;
    bool gBeatMvLatched          = false;
    bool gBeatMv4kLatched        = false;
    bool gWinampDjLatched        = false;
    bool gWinampSkinLatched      = false;
    bool gPetHatchLatched        = false;
    bool gPetFavSnackLatched     = false;
    bool gPetBondLv3Latched      = false;
    bool gPetBondLv5Latched      = false;
    bool gPetBondLv9Latched      = false;
    bool gPetTaskbarLatched      = false;
    bool gPetToyPlayLatched      = false;
    bool gTrackCardLatched       = false;
    bool gSkinExplorerLatched    = false;
    bool gTransparentModeLatched = false;
    bool gPresetSwitcherLatched  = false;
    bool gVertical9x16Latched    = false;
    bool gStickDockLatched       = false;
    bool gPolyglotLatched        = false;

    uint32_t gTriedSkinsMask = 0u;
    juce::StringArray gTriedLayoutIds;

    void resetLatches() noexcept
    {
        gFirstBootLatched       = false;
        gMarathonLatched        = false;
        gMarathon50hLatched     = false;
        gMarathon100hLatched    = false;
        gMilkdropDiverLatched   = false;
        gPaletteSmithLatched    = false;
        gCaptureLatched         = false;
        gLoudnessMasterLatched  = false;
        gWebsiteVisitedLatched  = false;
        gShareCardLatched       = false;
        gBeatMvLatched          = false;
        gBeatMv4kLatched        = false;
        gWinampDjLatched        = false;
        gWinampSkinLatched      = false;
        gPetHatchLatched        = false;
        gPetFavSnackLatched     = false;
        gPetBondLv3Latched      = false;
        gPetBondLv5Latched      = false;
        gPetBondLv9Latched      = false;
        gPetTaskbarLatched      = false;
        gPetToyPlayLatched      = false;
        gTrackCardLatched       = false;
        gSkinExplorerLatched    = false;
        gTransparentModeLatched = false;
        gPresetSwitcherLatched  = false;
        gVertical9x16Latched    = false;
        gStickDockLatched       = false;
        gPolyglotLatched        = false;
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

    void unlockOnce (const char* apiName, bool& latch)
    {
        if (latch)
            return;
        if (y2k::steam::unlock (apiName))
            latch = true;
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
}

void detach()
{
    persist();

    gSettings = nullptr;
    gRuntimeSeconds      = 0.0;
    gLoudnessHoldSeconds = 0.0;
    gSecondsSincePersist = 0.0;
    resetLatches();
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

    // 不做本地磁盘标记：Steam 账号侧的解锁状态才是真值，仅进程内锁存防重复 IPC。
    unlockOnce (ids::firstBoot, gFirstBootLatched);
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
    if (! gMarathon50hLatched && gRuntimeSeconds >= kMarathon50hSeconds)
        unlockOnce (ids::marathon50h, gMarathon50hLatched);
    if (! gMarathon100hLatched && gRuntimeSeconds >= kMarathon100hSeconds)
        unlockOnce (ids::marathon100h, gMarathon100hLatched);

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

void reportVideoExported (bool is4k)
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::beatMv, gBeatMvLatched);
    if (is4k)
        unlockOnce (ids::beatMv4k, gBeatMv4kLatched);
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

void reportPetFavoriteSnack()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::petFavSnack, gPetFavSnackLatched);
}

void reportPetIntimacyLevel (int level)
{
    if (gSettings == nullptr)
        return;
    if (level >= 3)
        unlockOnce (ids::petBondLv3, gPetBondLv3Latched);
    if (level >= 5)
        unlockOnce (ids::petBondLv5, gPetBondLv5Latched);
    if (level >= 9)
        unlockOnce (ids::petBondLv9, gPetBondLv9Latched);
}

void reportPetTaskbarCompanion()
{
    if (gSettings == nullptr)
        return;
    unlockOnce (ids::petTaskbar, gPetTaskbarLatched);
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

void reportLayoutPresetApplied (int presetId, bool isVertical9x16)
{
    if (gSettings == nullptr)
        return;

    if (isVertical9x16)
        unlockOnce (ids::vertical9x16, gVertical9x16Latched);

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

void reportLanguageSwitched (const juce::String& langCode)
{
    if (gSettings == nullptr || langCode.isEmpty())
        return;
    unlockOnce (ids::polyglot, gPolyglotLatched);
}

} // namespace y2k::ach
