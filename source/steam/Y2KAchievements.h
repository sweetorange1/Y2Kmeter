// ==========================================================
// Y2KAchievements.h
//   成就触发逻辑的集中入口。
//
//   业务代码只调用本文件的 report* / sessionTick，不直接接触 y2k::steam，
//   也不关心"是不是 Steam 版"：
//     · Standalone 启动时调用 attach() → 之后才开始累计与解锁；
//     · VST3 / 插件宿主 / 默认构建里从未 attach() → 所有接口立即返回，
//       零磁盘写入、零 Steam 调用。
//
//   累计型成就（忠实用户 / 深潜）的计数会随 settings 持久化，
//   避免"每次重启从零开始"。Steamworks 后台当前没有配置 Stat，因此这里
//   **不调用** SetStat；等后台加了 Stat 再在 unlock 前补一次上报即可。
//
//   线程约束：全部只允许在消息线程调用（UI 回调 / juce::Timer）。
// ==========================================================

#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace y2k::ach
{
    // ------------------------------------------------------
    // Steamworks 后台的成就 API Name（v3.7.0 既定 7 条 + P11 新增 21 条 = 28 条）
    //   ★ 前 7 条既有 API Name 绝不改名，向后 100% 兼容老玩家进度；
    //     新增 21 条温和陪伴成就遵循"零打扰、顺手解锁"原则，在 Steamworks
    //     后台尚未配置对应 API Name 前 SetAchievement 会静默返回 false（安全无副作用）。
    // ------------------------------------------------------
    namespace ids
    {
        // ---- 既有 7 条（已发布）----
        inline constexpr const char* firstBoot         = "ACH_FIRST_BOOT";
        inline constexpr const char* marathon          = "ACH_MARATHON";
        inline constexpr const char* milkdropDiver     = "ACH_MILKDROP_DIVER";
        inline constexpr const char* paletteSmith      = "ACH_PALETTE_SMITH";
        inline constexpr const char* capture           = "ACH_CAPTURE";
        inline constexpr const char* loudnessMaster    = "ACH_LOUDNESS_MASTER";
        inline constexpr const char* isaacDeptStore    = "ACH_ISAAC_DEPT_STORE";

        // ---- P11 扩容 21 条陪伴成就（总计 28 条）----
        inline constexpr const char* shareCard         = "ACH_SHARE_CARD";
        inline constexpr const char* beatMv            = "ACH_BEAT_MV";
        inline constexpr const char* beatMv4k          = "ACH_BEAT_MV_4K";
        inline constexpr const char* winampDj          = "ACH_WINAMP_DJ";
        inline constexpr const char* winampSkin        = "ACH_WINAMP_SKIN";
        inline constexpr const char* petHatch          = "ACH_PET_HATCH";
        inline constexpr const char* petFavSnack       = "ACH_PET_FAV_SNACK";
        inline constexpr const char* petBondLv3        = "ACH_PET_BOND_LV3";
        inline constexpr const char* petBondLv5        = "ACH_PET_BOND_LV5";
        inline constexpr const char* petBondLv9        = "ACH_PET_BOND_LV9";
        inline constexpr const char* petTaskbar        = "ACH_PET_TASKBAR";
        inline constexpr const char* petToyPlay        = "ACH_PET_TOY_PLAY";
        inline constexpr const char* trackCard         = "ACH_TRACK_CARD";
        inline constexpr const char* skinExplorer      = "ACH_SKIN_EXPLORER";
        inline constexpr const char* transparentMode   = "ACH_TRANSPARENT_MODE";
        inline constexpr const char* presetSwitcher    = "ACH_PRESET_SWITCHER";
        inline constexpr const char* vertical9x16      = "ACH_VERTICAL_9X16";
        inline constexpr const char* stickDock         = "ACH_STICK_DOCK";
        inline constexpr const char* polyglot          = "ACH_POLYGLOT";
        inline constexpr const char* marathon50h       = "ACH_MARATHON_50H";
        inline constexpr const char* marathon100h      = "ACH_MARATHON_100H";

        inline constexpr int kTotalAchievementCount = 28;
    }

    // ------------------------------------------------------
    // 生命周期（仅 Standalone 调用）
    // ------------------------------------------------------

    /** 读入跨会话累计值；此后所有 report* 才会生效。可重复调用。 */
    void attach (juce::PropertiesFile& settings);

    /** 把累计值写回并停用本模块（退出时调用，需早于 appProperties.saveIfNeeded）。 */
    void detach();

    /** 立刻把累计值写入 PropertiesFile（不负责落盘）。 */
    void flush();

    /** 是否处于"Steam 版 Standalone 会话"中。 */
    bool isActive();

    /** 返回跨会话累计运行时长（秒，复用 steam.runtimeSeconds）。未 attach 时返回 0。 */
    double getCumulativeRuntimeSeconds() noexcept;

    // ------------------------------------------------------
    // 触发点（全部仅限消息线程调用）
    // ------------------------------------------------------

    /** #1 初次启动。每次启动都调用即可 —— unlock 幂等，账号侧状态才是真值。 */
    void reportFirstBoot();

    /** #2 会话心跳（建议 1 Hz 调用一次，驱动 10h / 50h / 100h 陪伴成就）。 */
    void sessionTick (double deltaSeconds);

    /** #3 当前 Milkdrop 预设（传完整路径或文件名均可，按文件名去重）。 */
    void reportMilkdropPreset (const juce::String& presetPath);

    /** #4 主题保存成功（librarySize 仍保留在签名里，当前不参与判定）。 */
    void reportThemeSaved (int librarySize);

    /** #5 录音片段落盘成功。 */
    void reportClipSaved();

    /** #6 响度计短期读数（每帧调用，内部做 1 s 稳定判定 + 本地锁存）。 */
    void reportShortTermLufs (float lufsS, double deltaSeconds);

    /** #7 用户点击左上角标题文字打开官网（iisaacbeats.cn）。 */
    void reportWebsiteVisited();

    // ---- P11 新增触发点（消息线程）----
    void reportShareCardSaved();
    void reportVideoExported (bool is4k = false);
    void reportWinampUsed();
    void reportWinampSkinApplied();
    void reportPetHatched();
    void reportPetFavoriteSnack();
    void reportPetIntimacyLevel (int level);
    void reportPetTaskbarCompanion();
    void reportPetToyPlayed();
    void reportTrackCardEdited();
    void reportSkinSwitched (int skinId);
    void reportBackdropSwitched (int backdropMode);
    void reportLayoutPresetApplied (int presetId, bool isVertical9x16 = false);
    void reportStickDockUsed();
    void reportLanguageSwitched (const juce::String& langCode);

} // namespace y2k::ach
