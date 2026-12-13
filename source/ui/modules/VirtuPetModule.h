#pragma once

#include <JuceHeader.h>
#include <array>
#include <initializer_list>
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

    // 供布局加载（ModuleWorkspace::loadLayoutFromTree）在调用 factory 期间延迟随机角色 PNG 解码，
    // 紧随其后的 restorePersistentState() 只解码目标存档角色一次（避免启动双倍 ~260 张 PNG 解码）。
    struct ScopedDeferInitialRoleLoad
    {
        ScopedDeferInitialRoleLoad() noexcept;
        ~ScopedDeferInitialRoleLoad() noexcept;
        bool prev = false;
        JUCE_DECLARE_NON_COPYABLE (ScopedDeferInitialRoleLoad)
    };

    void paint (juce::Graphics& g) override;
    void resized() override;

    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;

    // 悬停提示：右上角自绘删除按钮 + 宠物说明（无标题栏，整块按内容区处理）
    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;

    void setFocusVisual (bool shouldFocus);
    void setSignalLevel01 (float level01) noexcept;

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

    // ---- 好感等级、专属台词与羁绊动作 ----
    int          getIntimacyLevel() const noexcept;
    int          getIntimacyTier() const noexcept;
    int          getIntimacyPoints() const noexcept { return intimacyPoints_; }
    void         setIntimacyPointsForTest (int points) noexcept;
    int          getFavoriteSnackIndex() const noexcept;
    bool         wasLastFeedFavoriteCrit() const noexcept { return lastFeedWasFavoriteCrit_; }
    juce::String getIntimacyTierTitle() const;
    juce::String pickExclusiveIdleLineForCurrentLevel() const;
    juce::String pickExclusivePatLineForCurrentLevel() const;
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

    // ---- 点击投喂 / 抚摸互动（#18）----
    void triggerInteractiveFeedOrPat (juce::Point<int> localPos, bool fromFeedButton = false);
    int getActiveSnackCount() const noexcept { return (int) activeSnacks.size(); }
    int getInteractCombo() const noexcept { return interactCombo; }
    void stepTickForTest() { timerCallback(); }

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

    void timerCallback() override;
    void stepSimulationTick();

    int getPetSpriteScale() const noexcept;
    juce::Point<int> getScaledFrameSize (const juce::Image& frame) const noexcept;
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

    juce::Rectangle<int> getDeleteButtonBounds() const;
    juce::Rectangle<int> getFeedButtonBounds() const;
    juce::Rectangle<int> getIntimacyBadgeBounds() const;
    juce::Rectangle<int> getFocusBounds() const;
    void showContextPopupMenu (juce::Point<int> localPos);
    void triggerEggHatchHintBubble();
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
        plus = 3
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

    bool hasActiveFeedInteraction() const noexcept;
    void stepInteractiveFeeding();
    void spawnFeedParticles (float centerX, float topY, int count, bool includeCrumbs, bool includeHealPlus);
    void spawnFavoriteHeartCritBurst (float centerX, float topY);
    void showInteractiveBubble (const juce::String& displayText, int durationTicks = 46);
    juce::Rectangle<int> getInteractiveOverlayVisualBounds() const;
    SnackKind getFavoriteSnackKind() const noexcept;
    juce::String getFavoriteSnackName() const;
    static int computeIntimacyLevelFromPoints (int points) noexcept;
    bool addIntimacyPoints (int delta) noexcept;
    static void drawPixelSnack (juce::Graphics& g, SnackKind kind, int leftX, int topY);
    static void drawFeedParticle (juce::Graphics& g, const FeedParticle& p);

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
    bool eggHintShownOnHover_ = false;
    int  intimacyPoints_ = 0;
    bool lastFeedWasFavoriteCrit_ = false;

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
    int eggTapCount = 0;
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