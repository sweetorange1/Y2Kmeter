#pragma once

#include <JuceHeader.h>
#include <array>
#include <initializer_list>
#include <utility>
#include <vector>
#include "source/ui/ModuleWorkspace.h"

// ==========================================================
// VirtuPetConfirmOverlay —— 删除二次确认覆盖层
//   · 添加到 workspace 层级渲染，不受模块边界裁剪
//   · 半透明遮罩 + PinkXP 凸起边框对话框
// ==========================================================
class VirtuPetConfirmOverlay : public juce::Component
{
public:
    VirtuPetConfirmOverlay (const juce::Rectangle<int>& moduleBoundsInWorkspace,
                              std::function<void()> onConfirm,
                              std::function<void()> onDismiss);

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseMove (const juce::MouseEvent& e) override;

    void dismiss();
    juce::Rectangle<int> getDialogBoundsForTest() const noexcept { return dlgBounds; }
    juce::Rectangle<int> getButtonBoundsForTest (int idx) const { return getButtonBounds (idx); }

private:
    juce::Rectangle<int> moduleArea;   // 模块区域（相对本组件坐标）
    juce::Rectangle<int> dlgBounds;    // 对话框区域（相对本组件坐标）
    std::function<void()> onConfirmCb;
    std::function<void()> onDismissCb;
    int hoveredBtn = -1;               // -1=none, 0=cancel, 1=ok

    juce::Rectangle<int> getButtonBounds (int idx) const;
    int hitTestButton (juce::Point<int> pos) const;
};

// ==========================================================
// VirtuPetModule —— 独立小宠物模块（非拖图）
//   · 模块名固定：VirtuPet
//   · 通过右键/双击 ModuleWorkspace 空白区添加
//   · 默认尺寸 80x80
//   · 当前阶段：随机播放角色动画（20 角色 / 33 动画），1 秒 1 帧
// ==========================================================
class VirtuPetModule : public ModulePanel,
                         private juce::Timer
{
public:
    explicit VirtuPetModule (bool deferInitialRoleLoad = false);
    ~VirtuPetModule() override;

   #if defined(Y2K_PETJAM_INTEGRATED)
    std::function<void()> onPetShopOpen, onPetPinballOpen;
    std::function<void()> onRoomSpeechChange;
    bool roomSpeechEnabled = true;
    void setRoomSpeech (const juce::String& line);
    bool petRoomPaused() const noexcept;
    void setPetJamInventory (int coins, int outfit)
    {
        jamCoins_ = coins;
        jamOutfit_ = outfit;
        repaintSelfAndParent();
    }
    void showPetJamReward (int amount)
    {
        showInteractiveBubble (amount > 0 ? juce::String::fromUTF8 ("首次来玩  +") + juce::String (amount)
                                           + juce::String::fromUTF8 (" 金币")
                                         : juce::String::fromUTF8 ("存档写入失败"), 55);
    }
    std::function<bool(juce::Point<int>, juce::Point<int>)> onPetJamDrop;
    // Only populated on menu commit. The room host consumes it once.
    struct EggPlacement
    {
        juce::Component::SafePointer<ModulePanel> panel;
        juce::Point<int> local;
    };
    EggPlacement eggPlacement;
    std::function<bool()> onPetJamHatch;
    std::function<juce::Image(const juce::Image&)> petJamFrame;
    juce::Point<int> petJamFeetOnScreen() const;
    void setPetRoomSurface (juce::Component*);
    std::function<void()> onPetRoomRecall;
    std::function<void()> onPetStoreRequest;
    void syncPetStage();
    void savePetStage() { if (stageCallbacks_.onPersistentStateChanged) stageCallbacks_.onPersistentStateChanged(); }
    void setPetStored (bool);
    bool isPetStored() const noexcept { return stored_; }
    juce::String getPetIdentity() const { return petIdentity_; }
    bool petRoomHidden() const { return stored_ || simulationPaused_ || hiddenInTray_ || minimised_; }
    bool isPetRoomResident() const { return roomAttached_; }
    juce::Point<int> petStageOrigin() const { return petScreenOrigin(); }
    void setPetJamAnchor (juce::Point<int> feetScreen);
    void clearPetJamAnchor();
    bool petJamDragging() const;
    int petJamOutfit() const { return jamOutfit_; }
    bool petJamUsesNativeAction() const;
    bool petRoomCanTalk() const noexcept
    {
        return roomSpeechEnabled && ! focused && ! popupMenuOpen_ && ! petRoomPaused() && ! petJamUsesNativeAction()
            && interactiveBubbleTicks <= 0 && ! isInEggPhase();
    }
    float roomEnergy() const { return juce::jlimit (0.f, 1.f, 3.f * juce::jmax (signalLevel01, audioTelemetry_.rmsLevel01, audioTelemetry_.bassEnergy01)); }
    float roomPan() const { return audioTelemetry_.stereoBalance; }
    bool petRoomHearsAudio() const noexcept
    {
        return signalLevel01 > .005f || audioTelemetry_.rmsLevel01 > .003f || audioTelemetry_.bassEnergy01 > .02f;
    }
    juce::Image petJamOriginal() const { return getCurrentFrame(); }
    juce::Image petJamDropFrame (bool landed) const;
    void petJamTouchDown (bool highDrop);
    juce::Component* pinnedHudForTest() const;
    void setPetShopVisible (bool);
   #endif

    // 供布局加载（ModuleWorkspace::loadLayoutFromTree）在调用 factory 期间延迟随机角色 PNG 解码，
    // 紧随其后的 restorePersistentState() 只解码目标存档角色一次（避免启动双倍 ~260 张 PNG 解码）。
    struct ScopedDeferInitialRoleLoad
    {
        ScopedDeferInitialRoleLoad() noexcept;
        ~ScopedDeferInitialRoleLoad() noexcept;
        bool prev = false;
        JUCE_DECLARE_NON_COPYABLE (ScopedDeferInitialRoleLoad)
    };

    // 永久无框逐像素透明脱离模式（同 Winamp，无方形底框、原生透明穿透、直接坐任务栏上沿蹦迪）
    bool usesCustomFramelessChrome() const noexcept override { return true; }
    bool requiresAlwaysFloating() const noexcept override    { return true; }

    bool hitTest (int x, int y) override;
    bool hitTestDesktopPixel (juce::Point<int>) const;
    void paint (juce::Graphics& g) override;
    void resized() override;

    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed (const juce::KeyPress& key) override;

    // 悬停提示：无框悬浮微胶囊 HUD + 音频联动桌宠说明
    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;
    void invalidateToyDirtyRect (juce::Rectangle<int> area) override;
    bool toyAccepts (juce::Point<int> panelPos) const override;
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

    // ---- 音频仪表深度联动（AnalyserHub 60Hz 快照注入，零音频线程分配）----
    enum class AudioReactionMode : int
    {
        fullBeatDance   = 0, // 全频灵敏蹦迪（默认）
        gentleListening = 1, // 柔和听歌
        silentCompanion = 2  // 仅静默陪伴
    };

    struct AudioTelemetry
    {
        float rmsLevel01    = 0.0f;    // 综合 RMS 线性强度 [0..1]
        float bassEnergy01  = 0.0f;    // 35–120 Hz 低频 Kick 能量 [0..1]
        float midEnergy01   = 0.0f;    // 300–3000 Hz 人声/旋律能量 [0..1]
        float highEnergy01  = 0.0f;    // 6000–16000 Hz 踩镲/空气感高频 [0..1]
        float truePeakDb    = -144.0f; // 4x 过采样真峰值 max(L,R) (dBTP)
        float stereoBalance = 0.0f;    // 声像偏向 [-1=左, +1=右]
        float phaseCorr     = 1.0f;    // 相位相关性 [-1..+1]
        float bpm           = 0.0f;    // 实时 BPM（来自 TempoKey / 宿主或本地鼓点估算，0=未知）
        bool  hasSpectrum   = false;
        bool  hasPhase      = false;
    };

    // ---- #2 听歌口味长期人格画像 ----
    enum class MusicTastePersona : int
    {
        undiscovered = 0, // 听歌口味养成中
        bassHead     = 1, // 低音重度患者
        nightLofi    = 2, // 深夜 Lo-Fi 党
        cyberTreble  = 3, // 高频电子狂魔
        mixInspector = 4, // 混音室纠错官
        allRounder   = 5  // 全能杂食乐迷
    };

    // ---- #8 任务栏像素玩具类型 ----
    enum class DesktopToyKind : int
    {
        none         = 0,
        bouncyBall   = 1, // 像素弹力球（可顶撞/可拖拽回扔）
        miniCassette = 2  // 像素迷你磁带（1 FPS 旋转磁带轴，小宠坐旁听歌）
    };

    // ---- 脱离态可站立平台（任务栏 / 主软件模块抬头 / 软件下方控制区 / 其他浮窗顶沿）----
    enum class SurfaceKind : int
    {
        taskbar       = 0, // 桌面任务栏上沿（兜底地面）
        moduleHeader  = 1, // 主软件内模块抬头 / 其他浮窗顶沿
        bottomControl = 2  // 主软件下方控制区顶沿
    };

    struct LandingSurface
    {
        juce::String id;
        int leftX    = 0;
        int rightX   = 0;
        int surfaceY = 0;
        SurfaceKind kind = SurfaceKind::taskbar;
    };

    // ---- 脱离态桌面任务栏舞台回调（由 PluginEditor 注入，解耦 OS 窗口操作并支持全离屏单测）----
    struct DesktopStageCallbacks
    {
        std::function<juce::Rectangle<int>()>         getMonitorWorkArea;
        std::function<juce::Rectangle<int>()>         getWindowScreenBounds;
        std::function<void (juce::Point<int>)>        moveWindowTopLeft;
        std::function<void (int, int)>                resizeWindowAnchoredBottomCenter;
        std::function<void (bool)>                    onClickThroughChanged;
        std::function<void (bool)>                    onAutoHideFullscreenChanged;
        std::function<void ()>                        onPersistentStateChanged;
        std::function<void ()>                        onMinimiseRequested;
       #if defined(Y2K_PETJAM_INTEGRATED)
        std::function<void (bool)>                    onRoomHostedChanged;
       #endif
        std::function<std::vector<LandingSurface>()>  getLandingSurfaces;
    };

    void setDesktopStageCallbacks (DesktopStageCallbacks callbacks);
    void setFocusVisual (bool shouldFocus);
    void setSignalLevel01 (float level01) noexcept;
    void setAudioTelemetry (const AudioTelemetry& telemetry) noexcept;
    void setAudioReactionMode (AudioReactionMode mode) noexcept;
    void themeExclusiveChanged() override { stageDrive_ = stageAir_ = stageBalance_ = stageJoy_ = stagePhase_ = 0.f; stageActive_ = false; repaintSelfAndParent(); }
    AudioReactionMode getAudioReactionMode() const noexcept { return audioReactionMode_; }

    void setDesktopScale (int scale);
    int  getDesktopScale() const noexcept { return desktopScale_; }
    static juce::Point<int> computeStageSizeForScale (int scale) noexcept;
    static int getPhysicalPixelMultiplierForDpi (int logicalScale, float dpiScale) noexcept;

    void setTaskbarClickThroughEnabled (bool enabled);
    bool isTaskbarClickThroughEnabled() const noexcept { return taskbarClickThrough_; }
    void setStayPutMode (bool enabled);
    bool isStayPutMode() const noexcept { return stayPutMode_; }
    void setAutoHideOnFullscreenEnabled (bool enabled);
    bool isAutoHideOnFullscreenEnabled() const noexcept { return autoHideOnFullscreen_; }
    void setHiddenInTray (bool hidden) noexcept;
    bool isHiddenInTray() const noexcept { return hiddenInTray_; }
    void prepareForTrayHide();

    // Window actions are transient. The host owns native window state and
    // supplies the minimise completion; repeated requests never queue up.
    enum class WindowAction { open, minimise, restore };
    void playWindowAction (WindowAction action, std::function<void()> onFinish = {});
    void cancelWindowAction();
    bool isWindowActionPlaying() const noexcept { return windowMotion_.isTimerRunning(); }
    void setMinimised (bool minimised);
    bool isMinimised() const noexcept { return minimised_; }
    void requestMinimise();
    bool hasMinimiseButton() const noexcept;
    void snapToTaskbarNow();
    void openPetProfileDialog (juce::Rectangle<int> anchorScreenRect = {});

    // 查询宠物是否处于蛋/孵化阶段（供新手引导使用）
    bool isInEggPhase() const noexcept;

    juce::String getRoleName() const noexcept;
    float getHunger() const noexcept;
    float getHealth() const noexcept;
    using ModulePanel::restorePersistentState;
    void restorePersistentState (const juce::String& savedRoleName,
                                 float savedHunger,
                                 float savedHealth);
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    // ---- 离线视频导出确定性时钟（OfflineVideoExporter 契约）----
    void setOfflineDeterministicClock (bool enabled);
    void advanceOfflineTimeTo (double simTimeSeconds);

    // 暂停/恢复后台模拟定时器（用于全屏自动隐藏或智能省电冻结时零 CPU 占用）
    void setSimulationPaused (bool paused);

    // ---- 好感等级、陪伴时长联动、专属台词与羁绊动作 ----
    static int   getIntimacyThresholdForLevel (int level) noexcept;
    static constexpr int kDailyPatBondCap       = 3;
    static constexpr int kDailyFeedBondCap      = 4;
    static constexpr int kDailyBeatCatchBondCap = 2;
    static constexpr double kPatBondCooldownSec = 60.0;
    static constexpr double kCompanionSecPerBondPoint = 300.0; // 安静陪伴 5 分钟 / 听歌陪伴 2.5 分钟 = +1 好感

    // ---- #1 切歌吐槽 & 单曲循环彩蛋（SMTC / Winamp）----
    void         setNowPlayingTrack (const juce::String& title,
                                     const juce::String& artist,
                                     bool isPlaying,
                                     bool trackRestarted = false);
    juce::String getFavoriteTrackTitle() const noexcept { return favoriteTrackTitle_; }
    int          getFavoriteTrackPlayCount() const noexcept { return favoriteTrackCount_; }
    int          getConsecutiveTrackRepeatsForTest() const noexcept { return consecutiveSameTrackPlays_; }

    // ---- #2 长期听歌口味画像 ----
    MusicTastePersona getMusicTastePersona() const noexcept;
    juce::String      getMusicTastePersonaTitle() const;
    void              recordMusicTasteSampleForTest (double seconds,
                                                     float bass01,
                                                     float high01,
                                                     float rms01,
                                                     float truePeakDb,
                                                     int localHour);

    // ---- #3 削波 / 反相互动急救员 ----
    int  getAntiPhaseAlertCountForTest() const noexcept { return antiPhaseAlertCount_; }
    bool isAntiPhaseAlertActiveForTest() const noexcept { return antiPhaseAlertTicks_ > 0; }
    bool isStudioAlertWaitingSoothe() const noexcept
    {
        return clipAlertTicks_ > 0 || antiPhaseAlertTicks_ > 0 || consecutiveClipCount_ >= 3;
    }
    bool sootheStudioAlertNow();

    // ---- #4 节拍抛接音符（轻度可忽略迷你互动）----
    void             spawnBeatCatchItemNow (bool forceForTest = false);
    bool             isBeatCatchActiveForTest() const noexcept { return beatCatchActive_; }
    int              getBeatCatchComboForTest() const noexcept { return beatCatchCombo_; }
    juce::Point<int> getBeatCatchCenterForTest() const noexcept;
    bool             tryCatchBeatItemAt (juce::Point<int> localPos);

    // ---- #5 经典拉便便水波冲走 + 生病喂胶囊 ----
    int  getPoopCountForTest() const noexcept { return (int) activePoops_.size(); }
    bool isFlushWaveActiveForTest() const noexcept { return flushWaveActive_; }
    void spawnPixelPoopNow();
    void triggerPoopFlushWave();
    bool triggerMedicineCapsuleCure();
    bool needsMedicineCapsule() const noexcept;

    // ---- #6 悬空拿零食逗宠手势（右键一键开启或长按 [FEED] 拖出）----
    void startSnackBaitTeaseMode();
    void cancelSnackBaitTeaseMode();
    void beginSnackBaitAtForTest (juce::Point<int> localPos);
    void moveSnackBaitToForTest (juce::Point<int> localPos);
    void releaseSnackBaitForTest();
    void simulateFeedHoldDragReleaseForTest (juce::Point<int> dragPos, int holdTicksBeforeRelease);
    bool isSnackBaitActiveForTest() const noexcept { return snackBaitActive_; }
    bool isHatchOnboardingActiveForTest() const noexcept { return hatchGuideActive_; }
    bool isHatchOnboardingDoneForTest() const noexcept { return hatchOnboardingDone_; }

    // ---- #7 鼠标快速揉头手势 ----
    int  getHeadRubTriggerCountForTest() const noexcept { return headRubTriggerCount_; }
    void simulateHeadRubGestureForTest();

    // ---- #8 任务栏像素玩具（弹力球 / 迷你磁带）----
    void           spawnDesktopToy (DesktopToyKind kind);
    void           dismissDesktopToy();
    bool           confiscateDesktopToy();
    bool           dispatchToysMiniGameMenuAction (int menuItemId);
    bool           tryClickToyAtForTest (juce::Point<int> localPos);
    juce::Point<int> getDesktopToyCenterForTest() const noexcept;
    DesktopToyKind getActiveToyKindForTest() const noexcept { return activeToyKind_; }
    bool           isToyActiveForTest() const noexcept { return activeToyKind_ != DesktopToyKind::none; }
    void           setToyVelocityForTest (float vx, float vy) noexcept { toyVx_ = vx; toyVy_ = vy; }
    int            getWallHitTicksForTest (int edgeIndex) const noexcept;
    bool           isPlayZoneFrameVisibleForTest() const noexcept;
    bool           panDesktopWindowForSnackTeaseForTest (float deltaPx, bool& hitEdgeOut);

    // ---- #9 自主跳上平台 & 边缘坐下晃脚 ----
    bool tryAutonomousPlatformHopNow (bool forceForTest = false);
    bool isEdgeSittingForTest() const noexcept { return edgeSittingTicks_ > 0; }
    void triggerEdgeSitForTest();

    // ---- #10 20 种精灵像素图鉴（纯收藏展示）----
    void openPixelDexDialog (const juce::Component* source = nullptr, juce::Rectangle<int> anchorScreenRect = {});
    bool swapToSpeciesFromDex (const juce::String& targetRoleName);
    void adoptNewFloatingEggFromDex (const juce::String& preferredRoleName = {});
    void syncCurrentPetToDex();
    static juce::Image loadSpeciesPortraitForDex (const juce::String& targetRoleName);
    static int getUnlockedDexCount();
    static constexpr int kTotalDexSpecies = 20;

    int          getIntimacyLevel() const noexcept;
    int          getIntimacyTier() const noexcept;
    int          getIntimacyPoints() const noexcept { return intimacyPoints_; }
    double       getCompanionSeconds() const noexcept { return companionSeconds_; }
    double       getMusicCompanionSeconds() const noexcept { return musicCompanionSeconds_; }
    int          getDailyPatBondEarned() const noexcept { return dailyPatBondEarned_; }
    int          getDailyFeedBondEarned() const noexcept { return dailyFeedBondEarned_; }
    void         setIntimacyPointsForTest (int points) noexcept;
    void         advanceCompanionTimeForTest (double seconds, bool withMusic);
    void         resetDailyBondQuotasForTest (int yyyymmdd) noexcept;
    int          getFavoriteSnackIndex() const noexcept;
    bool         wasLastFeedFavoriteCrit() const noexcept { return lastFeedWasFavoriteCrit_; }
    juce::String getIntimacyTierTitle() const;
    juce::String pickExclusiveIdleLineForCurrentLevel() const;
    juce::String pickExclusivePatLineForCurrentLevel() const;
    juce::String pickSpeciesBeatLine() const;
    juce::String getSpeciesSampleIdleLineForTest() const;
    bool         triggerBondSignatureAction (bool showLine = true);
    int          getActivePatrolActionIndexForTest() const noexcept { return (int) currentPatrolAction; }
    juce::String getCurrentSpeechTextForTest() const
    {
        return interactiveBubbleTicks > 0 ? interactiveBubbleText : currentSpeechText;
    }

    // ---- Toybox（v3.0.0）联动：仅触发动画，不改饥饿/健康/运动状态（决策 6）----
    //   animId 使用 PetAnim 数值：startled=33 / yell=31 / angry=8。
    //   动画不存在则静默忽略（内部先 hasAnimation 判断）。
    void playToyReaction (int animId);

    // ---- 点击投喂 / 抚摸互动（#18）与脱离态/音频联动测试辅助 ----
    void triggerInteractiveFeedOrPat (juce::Point<int> localPos, bool fromFeedButton = false);
    int  getActiveSnackCount() const noexcept { return (int) activeSnacks.size(); }
    int  getInteractCombo() const noexcept { return interactCombo; }
    void stepTickForTest() { timerCallback(); }
    void playWindowActionForTest (WindowAction action, std::function<void()> onFinish = {})
    {
        beginWindowAction (action, std::move (onFinish), true);
    }
    void advanceWindowActionForTest (float progress) { advanceWindowAction (progress); }
    bool isSimulationTimerRunningForTest() const noexcept { return isTimerRunning(); }
    void showConfirmOverlayForTest() { showConfirmOverlay(); }
    int  getKickHitCountForTest() const noexcept { return kickHitCount_; }
    int  getSnareHopCountForTest() const noexcept { return snareHopCount_; }
    int  getDropBurstCountForTest() const noexcept { return dropBurstCount_; }
    int  getClipAlertCountForTest() const noexcept { return clipAlertCount_; }
    int  getGrooveStreakForTest() const noexcept { return grooveBeatStreak_; }
    bool isGrooveActiveForTest() const noexcept { return grooveActiveTicks_ > 0; }
    bool isDesktopFallingForTest() const noexcept { return desktopFalling_; }
    float getBeatBounceOffsetYForTest() const noexcept { return beatBounceOffsetY_; }
    int  getSnackPixelSizeForTest() const noexcept { return 12 * getPetSpriteScale(); }
    juce::Rectangle<int> getFloatingHudPillBoundsForTest() const { return getFloatingHudPillBounds(); }
    juce::Rectangle<int> getHoverHudBridgeBoundsForTest() const { return getHoverHudBridgeBounds(); }
    juce::Rectangle<int> getFeedButtonBoundsForTest() const { return getFeedButtonBounds(); }
    juce::Rectangle<int> getTrickButtonBoundsForTest() const { return getTrickButtonBounds(); }
    juce::Rectangle<int> getScaleButtonBoundsForTest() const { return getScaleButtonBounds(); }
    juce::Rectangle<int> getMinimiseButtonBoundsForTest() const { return getMinimiseButtonBounds(); }
    juce::Rectangle<int> getMenuButtonBoundsForTest() const { return getMenuButtonBounds(); }
    juce::Rectangle<int> getIntimacyBadgeBoundsForTest() const { return getIntimacyBadgeBounds(); }
    juce::Rectangle<int> getHoverPillSafeInnerBoundsForTest() const { return computeHoverPillLayout().innerBounds; }
    bool isHoverPillWrappedForTest() const { return computeHoverPillLayout().wrappedTwoButtonRows; }
    juce::Rectangle<int> getSpeechBubbleBoundsForTest() const { return computeSpeechBubbleBounds(); }
    void showSpeechBubbleForTest (const juce::String& text, bool clipAlert = false)
    {
        interactiveBubbleIsClipAlert_ = clipAlert;
        showInteractiveBubble (text, 60);
    }
    juce::String getPerchedSurfaceIdForTest() const { return perchedSurfaceId_; }
    SurfaceKind  getPerchedSurfaceKindForTest() const noexcept { return perchedSurfaceKind_; }
    bool isDesktopMovementPausedForTest() const noexcept { return isDesktopMovementPaused(); }
    int  getFrameVisualTopInsetForTest() const noexcept { return getFrameVisualTopInsetPx (getCurrentFrame()); }
    juce::Rectangle<int> getPetOpaqueVisualBoundsForTest() const noexcept { return getPetOpaqueVisualBounds(); }
    juce::Point<float> getFirstActiveSnackPosForTest() const noexcept
    {
        return activeSnacks.empty() ? juce::Point<float> { -1.0f, -1.0f }
                                    : juce::Point<float> { activeSnacks.front().x, activeSnacks.front().y };
    }
    int  getCurrentFrameIdxForTest() const noexcept { return currentFrameIdx; }
    void beginMidAirDropForTest (float vx, float vy);

private:

    enum class Edge { none, right, bottom, bottomRight };
    enum class DragMode { none, move, resize };

    // 动画行为枚举（按资源编号 1..33 映射）
    enum class PetAnim : int
    {
        wantToToilet = 1,
        toiletSquat = 2,
        wantToEat = 3,
        sleep = 4,
        almostSick = 5,
        sick = 6,
        nearDeath = 7,
        angry = 8,
        death = 9,
        runLeftToFood = 10,
        runLeftToHate = 11,
        runLeftToLike = 12,
        eatLeft = 13,
        full = 14,
        depressed = 15,
        lookAround = 16,
        talkNegative = 17,
        talkNormal = 18,
        talkHappy = 19,
        cry = 20,
        talkVeryNegative = 21,
        talkHappier = 22,
        talkHappiest = 23,
        talkShy = 24,
        shocked = 25,
        fight = 26,
        fall = 27,
        dazeThenWalkLeft = 28,
        lookLeft = 29,
        moveLeft = 30,
        yell = 31,
        runAwayLeft = 32,
        startled = 33
    };

    enum class MotionMode
    {
        egg,
        hatching,
        toilet,
        patrol,
        startledIntro,
        falling,
        landingFall,
        carried,        // 用户拖动模块时: 宠物保持 workspace 相对位置不动，外框移动
        drowsy,
        sleeping,
        eating,
        hungry,
        starving,
        sick,
        criticalSick,
        dead
    };

    enum class PatrolAction
    {
        lookLeftSlow,
        lookRightSlow,
        moveLeftFast,
        moveRightFast,
        talk,
        jumpFight,
        beatBounce,        // Lv.3+ 解锁：节拍三连跳步
        affectionDash,     // Lv.5+ 解锁：爱心冲刺撒娇
        starEncore,        // Lv.7+ 解锁：像素星光双跃
        soulmateSerenade   // Lv.9  解锁：满级心心大巡演
    };

    struct WindowMotion final : juce::Timer
    {
        explicit WindowMotion (VirtuPetModule& module) : owner (module) {}
        void timerCallback() override;

        VirtuPetModule& owner;
        WindowAction action = WindowAction::open;
        double startedMs = 0.0;
        float progress = 1.0f;
        std::function<void()> onFinish;
    };

    struct WindowPose
    {
        float sink = 0.0f;
        float lift = 0.0f;
        bool crouch = false;
        bool bowingOut = false;
        bool expression = false;
    };
    WindowPose applyWindowPose (juce::Image& frame) const;
    void beginWindowAction (WindowAction action, std::function<void()> onFinish, bool animate);
    void advanceWindowAction (float progress);
    void updateSimulationTimer();
    void timerCallback() override;
    void stepSimulationTick();

    int getPetSpriteScale() const noexcept;
    float getActiveDpiScale() const noexcept;
    int getFootOffsetFromWinTop() const noexcept;
    int computeWindowYForSurface (const LandingSurface& surf, int winH) const noexcept;
    std::vector<LandingSurface> getEffectiveLandingSurfaces() const;
    bool findCurrentPerchedSurface (LandingSurface& outSurf) const;
    void syncPerchedSurface (bool forceSnap = false);
    void stepHoverHudGrace();
    bool isDesktopMovementPaused() const noexcept;
    juce::Point<int> getScaledFrameSize (const juce::Image& frame) const noexcept;
    int getFrameVisualTopInsetPx (const juce::Image& frame) const noexcept;
    int getStableVisualTopInsetPx() const noexcept;
    void refreshStableRoleTopInset() noexcept;
    juce::Rectangle<int> getFrameOpaquePixelRect (const juce::Image& frame) const noexcept;
    juce::Rectangle<int> getPetOpaqueVisualBounds() const noexcept;
    float getStageFloorYForHeight (int drawnFrameHeight) const noexcept;

    bool loadRandomRoleAnimations();

    void chooseNextAnimation();
    int chooseNextAnimByState() const;
    void stepOneFrame();
    void stepWander();
    bool shouldUseRightVariantForAnim (int animId) const;
    const juce::Array<juce::Image>& getFramesForAnim (int animId) const;
    const juce::Array<juce::Image>& getRightFramesForAnim (int animId) const;
    bool hasRightVariantFrames (int animId) const;

    void updateNeeds();
    MotionMode evaluateAutoMotionMode() const;
    void switchMotionMode (MotionMode newMode);
    void onAnimationFinished();
    void handleEggHatchedToGround();
    int randomAnimFrom (std::initializer_list<int> ids) const;
    void beginPatrolCycle();
    void beginPatrolAction (PatrolAction action);
    void stepPatrolAction();
    void stepJumpFight();
    void stepBondSignatureAction();
    static bool isBondSignatureAction (PatrolAction action) noexcept;
    PatrolAction getHighestUnlockedBondAction() const noexcept;
    juce::String getMilestoneUnlockBubbleText (int newLevel) const;
    void drawPixelBar (juce::Graphics& g,
                       juce::Rectangle<int> area,
                       float value01,
                       juce::Colour fill,
                       juce::StringRef label) const;

    juce::Rectangle<int> getHudBounds() const;

    bool hasAnimation (int animId) const;

    void forceAnimation (int animId, bool restartFrame = true);

    juce::Image getCurrentFrame() const;
    juce::Rectangle<int> getPetVisualBoundsFor (const juce::Image& frame,
                                                juce::Point<float> pos,
                                                bool bubbleVisible,
                                                const juce::String& bubbleText,
                                                MotionMode mode) const;
    juce::Rectangle<int> getCurrentPetVisualBounds() const;
    int getTargetVisualHzForMode (MotionMode mode) const noexcept;
    void enqueuePetDirtyRepaint (juce::Rectangle<int> area);
    void flushVisualRepaintQueue (bool forceNow);

    struct HoverPillLayout
    {
        juce::Rectangle<int> pillBounds;
        juce::Rectangle<int> innerBounds;
        juce::Rectangle<int> topRow;
        juce::Rectangle<int> barsArea;
        juce::Rectangle<int> intimacyBadge;
        juce::Rectangle<int> feedBtn;
        juce::Rectangle<int> trickBtn;
        juce::Rectangle<int> scaleBtn;
        juce::Rectangle<int> minimiseBtn;
        juce::Rectangle<int> menuBtn;
       #if defined(Y2K_PETJAM_INTEGRATED)
        juce::Rectangle<int> shopBtn, pinballBtn;
       #endif
        bool wrappedTwoButtonRows = false;
    };

    HoverPillLayout computeHoverPillLayout() const;
    void paintHoverPill (juce::Graphics&);
    juce::Rectangle<int> computeSpeechBubbleBounds() const;

    juce::Rectangle<int> getDeleteButtonBounds() const;
    juce::Rectangle<int> getFeedButtonBounds() const;
    juce::Rectangle<int> getTrickButtonBounds() const;
    juce::Rectangle<int> getScaleButtonBounds() const;
    juce::Rectangle<int> getMinimiseButtonBounds() const;
    juce::Rectangle<int> getMenuButtonBounds() const;
    juce::Rectangle<int> getIntimacyBadgeBounds() const;
    juce::Rectangle<int> getFloatingHudPillBounds() const;
    juce::Rectangle<int> getHoverHudBridgeBounds() const;
    juce::Rectangle<int> getPetBodyHitBounds() const;
    bool hitTestPet (juce::Point<int>, bool pixelAccurate) const;
    juce::Image paintedSprite_;
    juce::AffineTransform localToSprite_;
    juce::Rectangle<int> getFocusBounds() const;
    void showContextPopupMenu (juce::Point<int> localPos);
    void triggerEggHatchHintBubble();
    void stepEggAndHatchOnboarding();
    void stepAudioReactivity();
    void stepDesktopAirPhysics();
    void stepMusicTasteProfile (double dtSec, float bass, float mid, float high, float rms, float truePeakDb);
    void stepBeatCatchMiniGame();
    juce::Rectangle<int> getDesktopToyHitBounds() const;
    void stepPoopAndFlushWave();
    void stepDesktopToyPhysics();
    void stepAutonomousLivingBehavior();
    void triggerHeadRubJoyReaction();
    bool tryShiftDesktopWindowX (float deltaPx, bool& hitEdgeOut);
    Edge detectEdge (juce::Point<int> pos) const;
    void updateCursorFor (Edge e);

    // ---- 点击投喂 / 抚摸互动状态机 ----
    enum class SnackKind : int
    {
        onigiri = 0,
        cyberBurger = 1,
        berryCake = 2,
        pixelSoda = 3,
        starCookie = 4
    };

    enum class FeedPhase
    {
        none,
        chasing,
        munching,
        happyBounce
    };

    enum class ParticleKind : int
    {
        heart = 0,
        star = 1,
        crumb = 2,
        plus = 3,
        note = 4,
        dust = 5,
        alert = 6
    };

    struct DroppedSnack
    {
        SnackKind kind = SnackKind::onigiri;
        float x = 0.0f;   // 像素零食中心 X
        float y = 0.0f;   // 像素零食左上 Y
        float vy = 0.0f;
        bool bounced = false;
        bool landed = false;
        int idleTick = 0;
    };

    struct FeedParticle
    {
        ParticleKind kind = ParticleKind::heart;
        float x = 0.0f;
        float y = 0.0f;
        float vx = 0.0f;
        float vy = 0.0f;
        int ticksLeft = 0;
        int maxTicks = 1;
        juce::Colour colour;
    };

    struct PixelPoop
    {
        float x = 0.0f;
        float y = 0.0f;
        int   ageTicks = 0;
    };

    static void drawPixelPoop (juce::Graphics& g, int cx, int bottomY, int pixelScale, bool steamPhaseB);
    static void drawPixelCapsule (juce::Graphics& g, int leftX, int topY, int pixelScale);
    static void drawBeatCatchVinyl (juce::Graphics& g, int cx, int cy, int pixelScale, int animTick, bool isCassette);
    void drawDesktopToySprite (juce::Graphics& g, DesktopToyKind kind, int cx, int bottomY, int pixelScale, int animTick) const;

    enum class PlayWallEdge : int
    {
        left = 0,
        right = 1,
        top = 2,
        bottom = 3
    };

    struct WallHitFx
    {
        int   ticksLeft = 0;
        float contactCoord = 0.0f;
    };

    bool hasActiveWallHitFx() const noexcept;
    void triggerPlayWallHit (PlayWallEdge edge, float contactCoord, bool spawnSparks);
    void stepPlayWallHitFx();
    void drawPlayAreaBoundaryOverlay (juce::Graphics& g, int stageBottomY, int spriteScale) const;
    bool panDesktopWindowForSnackTease (float deltaPx, bool& hitEdgeOut);

    bool hasActiveFeedInteraction() const noexcept;
    void dropSnackAtExactLocalPos (juce::Point<int> localPos, SnackKind kind);
    void stepInteractiveFeeding();
    void spawnFeedParticles (float centerX, float topY, int count, bool includeCrumbs, bool includeHealPlus);
    void spawnFavoriteHeartCritBurst (float centerX, float topY);
    void showInteractiveBubble (const juce::String& displayText, int durationTicks = 46);
    juce::Rectangle<int> getInteractiveOverlayVisualBounds() const;
    SnackKind getFavoriteSnackKind() const noexcept;
    juce::String getFavoriteSnackName() const;
    static int computeIntimacyLevelFromPoints (int points) noexcept;
    static int getCurrentLocalYyyymmdd() noexcept;
    void ensureDailyBondDayCurrent() noexcept;
    bool addIntimacyPoints (int delta) noexcept;
    int  tryGrantPatBondPoint (bool& outHitDailyCap, bool& outOnCooldown) noexcept;
    int  tryGrantFeedBondPoints (int requestedPoints, bool& outHitDailyCap) noexcept;
    void stepCompanionBondTime (double dtSec, bool musicActive);
    static void drawPixelSnack (juce::Graphics& g, SnackKind kind, int leftX, int topY, int pixelScale = 1, float activeDpi = 1.0f);
    void drawFeedParticle (juce::Graphics& g, const FeedParticle& p, int pixelScale = 1) const;
    void spawnBeatSparkParticles (float centerX, float footY, int count, bool includeNotes);
    void spawnLandingDustParticles (float centerX, float footY, int count, bool includeStars);
    void spawnClipAlertParticles (float centerX, float topY);

    // ---- non-opaque 正确重绘辅助 ----
    //
    // 本模块 setOpaque(false)（background 需要透出 ModuleWorkspace 的半透明
    // content + 桌面），因此 repaint(dirty) 必须先让父组件把底色画一遍，否则
    // 新帧叠在旧帧上形成拖影，或 focus/delete 旧像素残留。
    // 下面两个函数同时通知父组件和本组件重绘同一块区域。
    void repaintSelfAndParent (juce::Rectangle<int> localRect);
    void repaintSelfAndParent();

    juce::String roleName;
    std::array<juce::Array<juce::Image>, 33> animFrames;
    std::array<juce::Array<juce::Image>, 33> animFramesRight;
    juce::Array<int> availableAnimIds;

    int currentAnimId = 1;
    int currentFrameIdx = 0;

    // 动画节拍：20Hz 下约每 1 秒切 1 帧；动态刷新率下使用时间累积
    float frameAccumSec = 0.0f;

    int currentVisualHz = 20;
    float currentTickDtSec = 1.0f / 20.0f;

    bool hasQueuedPetDirty = false;
    juce::Rectangle<int> queuedPetDirtyBounds;

    // 动作/移动状态机
    MotionMode motionMode = MotionMode::patrol;
    bool hasPetPosition = false;

    // 宠物位置（以当前帧左上角为基准）
    juce::Point<float> petPos { 0.0f, 0.0f };
    // 世界坐标锚点：代表角色“脚底中心”的 X（不随帧宽变化）
    float petGroundAnchorX = 0.0f;

    // 时间节拍与物理参数
    int idleTicksRemaining = 0;
    float patrolSpeedPxPerTick = 0.95f;
    float fallVelocityPxPerTick = 0.0f;
    float gravityPxPerTick2 = 0.28f;
    // carried 状态：记录拖动开始时宠物在 workspace(父容器)坐标系中的位置
    // 拖动过程中 stepWander 按此坐标反算 petPos，实现"宠物原地不动、外框滑走"
    float carriedPetWsX = 0.0f;
    float carriedPetWsY = 0.0f;
    bool  carriedDragSuppressRepaint = false;  // 拖动期间抑制 timer 驱动的异步重绘
    juce::Rectangle<int> lastLocalBounds;

    // eating 状态（饥饿增长时）：每 4 秒轮播 10/11/12/13，并左右随机小幅走动
    static constexpr int eatingSwitchTicks = 80;
    int eatingAnimTicksRemaining = 0;
    int eatingCurrentAnimId = (int) PetAnim::runLeftToFood;
    float eatingMoveDir = 1.0f; // -1 left, +1 right
    float eatingMoveSpeedPxPerTick = 0.9f;
    int eatingMoveRetargetTicksRemaining = 0;
    bool eatingMirrorX = false;
    static constexpr int eatingLowSignalHoldTicks = 60;
    int eatingLowSignalTicksRemaining = 0;

    // 静音计时（20Hz）
    int silentTicks = 0;
    static constexpr int hungerDecaySilentDelayTicks = 1200;
    static constexpr int drowsySilentTicks = 400;
    static constexpr int sleepSilentTicks = 800;

    // patrol 行为节拍（20Hz）
    static constexpr int ticksPerSecond = 20;
    static constexpr int patrolCycleTicks = 6 * ticksPerSecond;
    static constexpr int patrolFastMoveTicks = 4 * ticksPerSecond;

    PatrolAction currentPatrolAction = PatrolAction::lookLeftSlow;
    int patrolActionTicksRemaining = 0;
    int patrolCooldownTicksRemaining = patrolCycleTicks;
    int patrolLockedAnimId = 0;
    bool patrolFaceLeft = true;
    bool patrolMirrorX = false;
    float patrolActionMoveDir = 0.0f; // -1 left, +1 right
    float patrolActionSpeedPxPerTick = 0.0f;

    // 说话动作（头顶单行文本）
    bool showSpeechBubble = false;
    juce::String currentSpeechText;

    // 蛋状态资源：新建模块随机蛋样式；孵化时播放前4帧
    juce::Array<juce::Image> eggFrames;
    int eggStyleId = 1;

    // fight 跳跃动作（2 秒内快速上下两次）
    bool jumpFightActive = false;
    int jumpFightTick = 0;
    float jumpFightBaseY = 0.0f;
    static constexpr int jumpFightTotalTicks = 2 * ticksPerSecond;
    static constexpr int jumpFightCount = 2;
    static constexpr float jumpFightAmplitudePx = 6.0f;

    // VirtuPet 需求数值（0..100）

    float signalLevel01 = 0.0f;
    float hunger = 75.0f;
    float health = 75.0f;

    float hungerDeltaPerSecond = 0.0f;

    // toilet 状态：当饥饿值从 50 连续增长到 100 时触发，持续 6 秒
    bool hungerRiseFrom50Tracking = false;
    bool toiletTriggerPending = false;
    static constexpr int toiletDurationTicks = 120;
    int toiletTicksRemaining = 0;

    // 顶部像素风 HUD 区域高度（饥饿/血量条）
    static constexpr int hudHeight = 64;

    // 羁绊专属动作状态（Lv.3+ 解锁）
    int   bondActionTick = 0;
    int   bondActionTotalTicks = 0;
    float bondActionBaseY = 0.0f;
    float bondActionDashDir = 1.0f;
    int   lv9AuraCooldownTicks = 90;

    // 聚焦/删除按钮
    bool focused = false;

    bool deleteBtnHovered = false;
    bool deleteBtnPressed = false;
    bool feedBtnHovered = false;
    bool feedBtnPressed = false;
    bool trickBtnHovered = false;
    bool trickBtnPressed = false;
    bool scaleBtnHovered = false;
    bool scaleBtnPressed = false;
    bool minimiseBtnHovered = false;
    bool minimiseBtnPressed = false;
    bool menuBtnHovered = false;
    bool menuBtnPressed = false;
   #if defined(Y2K_PETJAM_INTEGRATED)
    bool hasShopControls() const;
    struct PinnedHud;
    std::unique_ptr<PinnedHud> pinnedHud_;
    juce::Component::SafePointer<juce::Component> roomSurface_;
    bool roomAttached_ = false;
    bool petStageParked_ = false;
    // A pet survives layout changes and can share a species with its siblings.
    juce::String petIdentity_ { juce::Uuid().toString() };
    bool stored_ = false;
    bool hasPinnedHud() const;
    void syncPinnedHud();
    juce::Point<int> petScreenOrigin() const;
    int roomSquashTicks_ = 0;
    bool jamAnchored_ = false, shopVisible_ = false;
    bool roomLine_ = false;
    juce::Rectangle<int> fitRoomSpeech (juce::Rectangle<int> bubble, int drawX, int drawY, int drawW) const;
    bool shopHovered_ = false, shopPressed_ = false;
    bool pinballHovered_ = false, pinballPressed_ = false;
    bool waitingForPointerMove_ = false;
    juce::Point<int> releasedPointer_;
    int jamOutfit_ = 0, jamCoins_ = 0;
   #endif
    bool lvBadgeHovered = false;
    bool lvBadgePressed = false;
    bool popupMenuOpen_ = false;
    bool eggHintShownOnHover_ = false;
    bool eggAudioCueShown_ = false;
    int  eggSilentHintCooldownTicks_ = 360;
    bool hatchOnboardingDone_ = false;
    bool hatchGuideActive_ = false;
    int  hatchGuideStage_ = 0;
    int  hatchGuideTimerTicks_ = 0;
    bool stayPutMode_ = false;
    bool autoHideOnFullscreen_ = true;
    WindowMotion windowMotion_ { *this };
    bool minimised_ = false;
    bool hiddenInTray_ = false;
    int  clickThroughHoverTicks_ = 0;
    int  clickThroughHintCooldownTicks_ = 0;
    int  intimacyPoints_ = 0;
    bool lastFeedWasFavoriteCrit_ = false;
    double companionSeconds_         = 0.0;
    double musicCompanionSeconds_    = 0.0;
    double companionBondProgressSec_ = 0.0;
    double companionPersistAccumSec_ = 0.0;
    int    dailyBondDay_             = 0;
    int    dailyPatBondEarned_       = 0;
    int    dailyFeedBondEarned_      = 0;
    double patBondCooldownSec_       = 0.0;
    bool   patCapHintShownToday_     = false;

    // ---- 永久脱离态桌面任务栏舞台状态 ----
    DesktopStageCallbacks stageCallbacks_;
    int  desktopScale_         = 1;     // 默认 1x (40x40)，支持滚轮 / 按钮 / 右键 1x..4x
    bool desktopScaleExplicit_ = false;
    bool taskbarClickThrough_  = false;
    bool desktopFalling_       = false;
    float desktopAirVx_        = 0.0f;
    float desktopAirVy_        = 0.0f;
    float desktopFallStartHeight_ = 0.0f;
    juce::Point<float> desktopWindowPosF_ { 0.0f, 0.0f };
    float desktopSubPixelMoveX_ = 0.0f;
    int  landingSquashTicks_   = 0;
    mutable float lastPaintDpiScale_ = 1.0f;
    mutable juce::Image cachedInsetFrameImage_;
    mutable int         cachedInsetTopRow_      = 0;
    mutable juce::Rectangle<int> cachedOpaqueRect_;
    int                 stableRoleTopInsetRow_  = 0;
    bool simulationPaused_     = false;
    int  hoverGraceTicks_      = 0;

    // 当前落脚平台追踪（支持停留在模块抬头 / 底部控制区，并随主窗口移动或消失时自然坠落）
    juce::String perchedSurfaceId_ { "taskbar" };
    SurfaceKind  perchedSurfaceKind_     = SurfaceKind::taskbar;
    int          perchedLastSurfaceLeftX_  = 0;
    int          perchedLastSurfaceRightX_ = 0;
    int          perchedLastSurfaceY_      = 0;
    bool         perchedSurfaceTracked_    = false;

    // 拖动拎起与甩抛速度采样
    juce::Point<int>   dragStartScreenMouse_;
    juce::Point<int>   dragStartWindowTopLeft_;
    juce::Point<int>   lastDragScreenMouse_;
    juce::int64        lastDragSampleMs_ = 0;
    float              tossVx_ = 0.0f;
    float              tossVy_ = 0.0f;
    bool               grabBubbleShownForDrag_ = false;

    // ---- 音频仪表深度联动状态（60Hz 峰值保持 + 20Hz 确定性步进，实时 + P08 离线导出同源）----
    AudioReactionMode audioReactionMode_ = AudioReactionMode::fullBeatDance;
    float stagePhase_ = 0.f, stageDrive_ = 0.f, stageAir_ = 0.f, stageBalance_ = 0.f, stageJoy_ = 0.f;
    bool stageActive_ = false;
    AudioTelemetry    audioTelemetry_;
    bool  hasPendingAudioPeak_  = false;
    float pendingPeakRms_       = 0.0f;
    float pendingPeakBass_      = 0.0f;
    float pendingPeakMid_       = 0.0f;
    float pendingPeakHigh_      = 0.0f;
    float pendingPeakTruePeakDb_ = -144.0f;
    float bassSlowEma_          = 0.0f;
    float prevBassTick_         = 0.0f;
    float midHighSlowEma_       = 0.0f;
    float totalEnergySlowEma_   = 0.0f;
    int   kickCooldownTicks_    = 0;
    int   snareCooldownTicks_   = 0;
    int   dropCooldownTicks_    = 0;
    int   clipCooldownTicks_    = 0;
    int   vocalNoteCooldownTicks_ = 0;
    int   vocalHopCooldownTicks_  = 0;
    int   beatLineCooldownTicks_  = 0;
    int   audioAnimSwapCooldownTicks_ = 0;
    int   ticksSinceLastKick_   = 999;
    int   grooveBeatStreak_     = 0;
    int   grooveActiveTicks_    = 0;
    float beatBounceOffsetY_    = 0.0f;
    float beatBounceVy_         = 0.0f;
    int   beatSquashTicks_      = 0;
    int   clipAlertTicks_       = 0;
    float clipShakeOffsetX_     = 0.0f;
    float vocalSwayPhase_       = 0.0f;
    bool  interactiveBubbleIsClipAlert_ = false;
    int   kickHitCount_         = 0;
    int   snareHopCount_        = 0;
    int   dropBurstCount_       = 0;
    int   clipAlertCount_       = 0;
    int   consecutiveClipCount_ = 0;
    int   antiPhaseHoldTicks_   = 0;
    int   antiPhaseAlertTicks_  = 0;
    int   antiPhaseCooldownTicks_ = 0;
    int   antiPhaseAlertCount_  = 0;
    float estimatedLiveBpm_     = 0.0f;

    // ---- #1 SMTC / Winamp 切歌吐槽 & 单曲循环 ----
    juce::String currentTrackKey_;
    juce::String currentTrackTitle_;
    juce::String lastAnnouncedTrackKey_;
    juce::String favoriteTrackTitle_;
    int          favoriteTrackCount_         = 0;
    int          consecutiveSameTrackPlays_  = 0;
    int          trackBanterCooldownTicks_   = 0;
    std::map<juce::String, int> trackPlayCounts_;

    // ---- #2 长期听歌口味画像 ----
    double tasteAccumSec_      = 0.0;
    double tasteTotalMusicSec_ = 0.0;
    double tasteBassSec_       = 0.0;
    double tasteHighSec_       = 0.0;
    double tasteLateNightSec_  = 0.0;
    double tasteLoudMixSec_    = 0.0;

    // ---- #4 节拍抛接音符（轻度可忽略迷你互动）----
    bool  beatCatchActive_         = false;
    bool  beatCatchIsCassette_     = false;
    float beatCatchX_              = 0.0f;
    float beatCatchY_              = 0.0f;
    float beatCatchVy_             = 0.0f;
    int   beatCatchTicksLeft_      = 0;
    int   beatCatchCooldownTicks_  = 140;
    int   beatCatchCombo_          = 0;
    int   dailyBeatCatchBondEarned_ = 0;

    // ---- #5 经典拉便便冲水 + 喂胶囊 ----
    std::vector<PixelPoop> activePoops_;
    bool  flushWaveActive_         = false;
    float flushWaveProgress01_     = 0.0f;
    int   poopVisualTick_          = 0;
    int   medicineCureFxTicks_     = 0;

    // ---- #6 悬空拿零食逗宠 ----
    bool              snackBaitActive_           = false;
    bool              snackBaitCursorFollowMode_ = false;
    bool              snackBaitWaitRelease_      = false;
    SnackKind         snackBaitKind_             = SnackKind::onigiri;
    juce::Point<int>  snackBaitLocalPos_;
    juce::int64       feedPressStartMs_          = 0;
    int               snackBaitHopTick_          = 0;

    // ---- #7 鼠标快速揉头手势 ----
    int         headRubLastX_          = 0;
    int         headRubLastDir_        = 0;
    int         headRubReversals_      = 0;
    juce::int64 headRubLastFlipMs_     = 0;
    int         headRubCooldownTicks_  = 0;
    int         headRubTriggerCount_   = 0;

    // ---- #8 任务栏像素玩具 ----
    DesktopToyKind activeToyKind_      = DesktopToyKind::none;
    float          toyX_               = 0.0f;
    float          toyY_               = 0.0f;
    float          toyVx_              = 0.0f;
    float          toyVy_              = 0.0f;
    int            toyIdleTicksLeft_   = 0;
    int            toyAnimTick_        = 0;
    int            toyKickCooldownTicks_ = 0;
    bool           toyDragging_        = false;
    bool           toyDraggedBeyondThreshold_ = false;
    juce::Point<int> toyDragStartPos_;
    juce::Point<int> toyLastDragPos_;
    std::array<WallHitFx, 4> wallHitFx_ {};

    // ---- #9 自主跳上平台 & 边缘坐下晃脚 ----
    int  autoHopCooldownTicks_         = 900;  // 约 45 秒后才考虑第一次自主跳上平台
    int  edgeSittingTicks_             = 0;
    int  edgeSitCooldownTicks_         = 240;
    bool edgeSitOnRight_               = false;
    int  edgeSitAnimTick_              = 0;

    // ---- #10 20 种精灵像素图鉴 & 迷你档案卡弹窗 ----
    std::unique_ptr<juce::DocumentWindow> pixelDexWindow_;
    std::unique_ptr<juce::DocumentWindow> profileCardWindow_;

    bool   offlineDeterministicClock_ = false;
    bool   offlineClockInitialized_   = false;
    double offlineLastSimTimeSec_     = 0.0;
    double offlineTickAccumSec_       = 0.0;

    std::vector<DroppedSnack> activeSnacks;
    std::vector<FeedParticle> activeParticles;
    FeedPhase feedPhase = FeedPhase::none;
    int feedPhaseTicksRemaining = 0;
    int feedHappyTotalTicks = 18;
    float feedHappyBaseY = 0.0f;
    bool feedMirrorX = false;
    int nextSnackKindIdx = 0;
    int interactCombo = 0;
    juce::int64 lastInteractMs = 0;
    int interactiveBubbleTicks = 0;
    juce::String interactiveBubbleText;
    int eggWobbleTicks = 0;
    juce::Rectangle<int> lastInteractiveDirtyBounds;

    // 删除二次确认覆盖层（workspace 层级，不受模块边界裁剪）
    std::unique_ptr<juce::Component> confirmOverlay;
    void showConfirmOverlay();
    void dismissConfirmOverlay();

    // 拖拽/缩放
    DragMode dragMode = DragMode::none;
    Edge resizeEdge = Edge::none;
    juce::Point<int> dragStartMouse;
    juce::Rectangle<int> dragStartBounds;
    bool dragMovedBeyondThreshold = false;

    static constexpr int edgeHotSize = 8;
    static constexpr int deleteButtonSize = 18;
    static constexpr int minW = 128;
    static constexpr int minH = 128;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VirtuPetModule)
};
