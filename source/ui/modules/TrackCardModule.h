#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct DeviceProbe; }
#endif

// ==========================================================
// source/ui/modules/TrackCardModule.h
//   P05 录屏美学「歌曲信息铭牌 / Track Card」（同时支持 Standalone 与 VST3/AU）。
//
//   核心功能与增长裂变设计：
//     · 歌曲名 / 工程名 + 制作人署名（支持双击卡片内联编辑或齿轮抽屉编辑；
//       不编辑时绝不抢占键盘焦点，避免劫持 FL Studio / Ableton 空格播放键）；
//     · Standalone 下可选「跟随系统正在播放 / Winamp」（接入 P03 SystemMediaService）；
//     · 实时动态音频标签：VST3/AU 模式下支持 DAW 宿主 BPM 与精确拍号小节号（BAR 017.2，
//       兼容 4/4、3/4、6/8、5/4、7/8）及小节进度条；Standalone 保持纯手动 BPM/Key + 像素峰值电平 LED；
//     · 可选 1:1 迷你封面 / 制作人 Logo 槽（空态为极简硬像素虚线「拖入封面 / DROP LOGO」占位框，
//       支持拖放 PNG/JPG，严格 WinWicImageLoader + SoftwareImageType 零 D2D，默认关闭像素复古滤镜）；
//     · 右下角日式合成器丝印机标：`Y2K METER // FREE`（窄卡 `<320px` 自动精简为 `Y2K // FREE`，常驻强制显示）；
//     · 全 6 套皮肤 + OKLCH + 透明（暗透硬边托板、单遍渲染零 Emoji 糊团）+
//       绿幕（100% 不透明硬边底板、零绿边锯齿）自适应。
// ==========================================================

#include <JuceHeader.h>

#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/system/SystemMediaInfo.h"
#include "source/ui/ModuleWorkspace.h"

#include <functional>
#include <memory>
#include <optional>

class TrackCardModule : public ModulePanel,
                        public juce::FileDragAndDropTarget,
                        private AnalyserHub::FrameListener,
                        private juce::Timer
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::DeviceProbe;
   #endif

public:
    enum class Style : int
    {
        studioPlate      = 0,
        compactBar       = 1,
        posterHero       = 2,
        cdJewel          = 3,
        cassetteTape     = 4,
        editorialMinimal = 5
    };
    static constexpr int   kStyleCount       = 6;

    enum class CoverStyle : int
    {
        squareSleeve    = 0, // 经典方封
        spinningVinyl   = 1, // 旋转黑胶唱盘（带唱臂与同心纹）
        spinningMiniCd  = 2, // 千禧旋转光盘（Y2K CD-ROM 全息棱光）
        crtMonitor      = 3, // CRT 监视器框（扫描线 + 框角标 + REC 灯）
        polaroidSticker = 4, // 拍立得贴纸框（复古相纸 + 胶带贴角）
        cassetteReel    = 5  // 磁带双轮视窗（透明卡带齿盘同步转动）
    };
    static constexpr int   kCoverStyleCount  = 6;

    enum class SpinMode : int
    {
        autoAudio  = 0, // 随音乐/播放自动起停（带唱盘惯性缓停）
        alwaysSpin = 1, // 持续旋转
        paused     = 2  // 静止展示
    };
    static constexpr int   kSpinModeCount    = 3;

    static constexpr float kMinFontScalePct  = 70.0f;
    static constexpr float kMaxFontScalePct  = 180.0f;
    static constexpr float kDefaultFontScale = 100.0f;

    explicit TrackCardModule (AnalyserHub& analyserHub, bool isPluginHost = false);
    ~TrackCardModule() override;

    // 宿主播放头读取器（由 PluginEditor 注入，零音频线程锁；仅 VST3/AU 使用）
    std::function<HostPlayheadSnapshot()> playheadProvider;

    // ---- 纯静态工具（离线单测可直接验证全拍号 BAR 格式化与封面安全编解码）----
    static juce::String formatBarBeatText (const HostPlayheadSnapshot& snap,
                                           float* outBarProgress01 = nullptr);
    // 跨平台 O(1) 图片头校验（PNG / JPEG / GIF / BMP / WebP）：防 16384x16384 图像炸弹与超大文件 OOM
    static bool validateCoverImageHeaderBytes (const void* data,
                                               size_t sizeBytes,
                                               int maxDimension = 4096,
                                               size_t maxFileBytes = 8u * 1024u * 1024u) noexcept;

    // ---- 持久化与齿轮参数抽屉 ----
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    void         buildParamDefs (std::vector<ParamDef>& out) const override;
    double       getParamValue  (const juce::String& id) const override;
    void         setParamValue  (const juce::String& id, double v) override;
    juce::String getParamText   (const juce::String& id) const override;
    void         setParamText   (const juce::String& id, const juce::String& text) override;

    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;
    bool toyAccepts (juce::Point<int> panelPos) const override;
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

    // ---- 公开状态读写（供业务层与单测直接验证）----
    Style getStyle() const noexcept { return style_; }
    void  setStyle (Style s);

    CoverStyle getCoverStyle() const noexcept { return coverStyle_; }
    void       setCoverStyle (CoverStyle cs);

    SpinMode   getSpinMode() const noexcept { return spinMode_; }
    void       setSpinMode (SpinMode sm);

    float      getDiscAngleRadiansForTest() const noexcept { return discAngleRad_; }
    void       stepSpinForTest (double dtSec, bool forceActive = true);

    float getFontScalePercent() const noexcept { return fontScalePct_; }
    void  setFontScalePercent (float percent);

    juce::String getTrackTitle() const noexcept { return trackTitle_; }
    void setTrackTitle (const juce::String& title);

    juce::String getProducerCredit() const noexcept { return producerCredit_; }
    void setProducerCredit (const juce::String& credit);

    // Manual-First BPM & Key（Standalone 纯手动；VST3/AU 支持手动优先 + 留空回退 DAW 宿主 BPM）
    juce::String getCustomBpm() const noexcept { return customBpm_; }
    void setCustomBpm (const juce::String& bpmText);

    juce::String getCustomKey() const noexcept { return customKey_; }
    void setCustomKey (const juce::String& keyText);

    bool isPluginHostMode() const noexcept { return isPluginHost_; }

    juce::String resolveDisplayBpmTextForTest() const;
    juce::String resolveDisplayKeyTextForTest() const;

    bool isFollowSystemEnabled() const noexcept { return followSystem_; }
    void setFollowSystemEnabled (bool enabled);

    bool isShowBpmKeyEnabled() const noexcept { return showBpmKey_; }
    void setShowBpmKeyEnabled (bool enabled);

    bool isShowTransportBarEnabled() const noexcept { return isPluginHost_ && showTransportBar_; }
    void setShowTransportBarEnabled (bool enabled);

    bool isShowCoverSlotEnabled() const noexcept { return showCoverSlot_; }
    void setShowCoverSlotEnabled (bool enabled);

    bool isPixelCoverFilterEnabled() const noexcept { return pixelCoverFilter_; }
    void setPixelCoverFilterEnabled (bool enabled);

    // 封面加载与单测注入（严格 SoftwareImageType）
    bool setCustomCoverImage (const juce::Image& image);
    bool loadCustomCoverFromFile (const juce::File& file);
    void clearCustomCoverImage();
    bool hasCustomCoverImage() const noexcept { return customCoverSrc_.isValid(); }

    // 音频文件元数据导入（ID3v2 TIT2/TPE1/APIC、FLAC VORBIS_COMMENT/PICTURE、MP4/M4A ©nam/©ART/covr，#11/#12）
    bool importMetadataFromAudioFile (const juce::File& audioFile);
    void launchChooseCoverDialog();
    void launchImportAudioMetadataDialog();

    // 确定性单测 / 截图覆盖（模拟 DAW Playhead 与实时 Peak LED）
    void setPlayheadOverrideForTest (bool enabled, const HostPlayheadSnapshot& snap = {});
    void setPeakDbOverrideForTest (bool enabled, float peakDb = -144.0f);

    // 命中区域查询（供单测核验零重叠与双击编辑）
    juce::Rectangle<int> getCoverHitBounds()            const noexcept { return coverHitRc_; }
    juce::Rectangle<int> getTitleHitBounds()            const noexcept { return titleHitRc_; }
    juce::Rectangle<int> getProducerHitBounds()         const noexcept { return producerHitRc_; }
    juce::Rectangle<int> getBpmHitBounds()              const noexcept { return bpmHitRc_; }
    juce::Rectangle<int> getKeyHitBounds()              const noexcept { return keyHitRc_; }
    juce::Rectangle<int> getHardwareBadgeBounds()       const noexcept { return hwBadgeRc_; }
    juce::Rectangle<int> getTransportTagBounds()        const noexcept { return transportTagRc_; }
    juce::Rectangle<int> getProgressBarBoundsForTest()  const noexcept { return progressBarRc_; }
    juce::String         getLastHardwareBadgeTextForTest() const noexcept { return lastHwBadgeText_; }
    bool                 pollPlayheadChangeForTest();
    bool                 pollMediaChangeForTest() { return pollMediaChange(); }
    bool                 isInlineEditingActive()        const noexcept { return inlineEditor_ != nullptr && inlineEditor_->isVisible(); }
    void                 beginInlineEditForTest (int fieldIndex);
    void                 typeInlineTextForTest (const juce::String& txt);
    void                 pressEscapeInlineForTest();
    const juce::Image&   getCustomCoverDisplayForTest() const noexcept { return customCoverDisplay_; }
    const juce::String&  getCachedCoverBase64ForTest()  const noexcept { return cachedCoverPngB64_; }

    // FileDragAndDropTarget（拖入 PNG/JPG 封面）
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit  (const juce::StringArray& files) override;
    void filesDropped  (const juce::StringArray& files, int x, int y) override;

protected:
    void paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds(); }

    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void resized() override;
    void mouseEnter (const juce::MouseEvent& e) override;
    void mouseExit  (const juce::MouseEvent& e) override;
    void mouseDown  (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;

private:
    enum class InlineEditField : int { none = 0, title = 1, producer = 2, bpm = 3, key = 4 };

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;
    void timerCallback() override;

    void updateSubscriptions();
    void themeExclusiveChanged() override
    {
        lastExclusiveTenth_ = -601;
        updateSubscriptions();
    }
    bool pollMediaChange();
    void rebuildCachedCoversIfNeeded (const y2k::media::SystemMediaSnapshot& snap);

    void beginInlineEdit (InlineEditField field, juce::Rectangle<int> bounds);
    void commitInlineEdit (bool saveChanges, bool fromDestructor = false);
    void applyInlineFieldValue (InlineEditField field, const juce::String& val, bool isFinalCommit);

    bool hasNonDefaultContentForStickySeed() const noexcept;
    void tryRestoreStickyBackup();
    void saveStickyBackupIfPrimary() const;

    void resolveLiveDisplayStrings (const HostPlayheadSnapshot& ph,
                                    const y2k::media::SystemMediaSnapshot& mediaSnap,
                                    juce::String& outTitle,
                                    juce::String& outProducer,
                                    juce::String& outBpmText,
                                    juce::String& outKeyText,
                                    juce::String& outTransportText,
                                    float& outProgress01,
                                    bool& outActiveTransport) const;

    float fontScaleFactor() const noexcept;
    juce::Font makeScaledCardFont (float basePt, int maxHeightPx, int styleFlags) const;
    void drawCardLabel (juce::Graphics&, const juce::String&, juce::Rectangle<int>,
                        juce::Justification, const juce::Font&, juce::Colour,
                        bool useEllipses = true, bool title = false, juce::Colour halo = {});
   #if defined(Y2K_PETJAM_INTEGRATED)
    // Cached per printed line, shared by every resident in this card.
    struct RoomLabel
    {
        juce::Rectangle<int> row;
        std::optional<juce::Font> font;
        juce::String text;
        mutable float measured = -1.f;
        bool centred = false;
        juce::Rectangle<float> ink() const;
    };
    RoomLabel titleLabel_, creditLabel_;
   #endif

    void paintStudioPlate      (juce::Graphics& g,
                                juce::Rectangle<int> area,
                                const HostPlayheadSnapshot& ph,
                                const y2k::media::SystemMediaSnapshot& mediaSnap,
                                bool transparentOverlay,
                                bool greenScreenOverlay);
    void paintCompactBar       (juce::Graphics& g,
                                juce::Rectangle<int> area,
                                const HostPlayheadSnapshot& ph,
                                const y2k::media::SystemMediaSnapshot& mediaSnap,
                                bool transparentOverlay,
                                bool greenScreenOverlay);
    void paintPosterHero       (juce::Graphics& g,
                                juce::Rectangle<int> area,
                                const HostPlayheadSnapshot& ph,
                                const y2k::media::SystemMediaSnapshot& mediaSnap,
                                bool transparentOverlay,
                                bool greenScreenOverlay);
    void paintCdJewel          (juce::Graphics& g,
                                juce::Rectangle<int> area,
                                const HostPlayheadSnapshot& ph,
                                const y2k::media::SystemMediaSnapshot& mediaSnap,
                                bool transparentOverlay,
                                bool greenScreenOverlay);
    void paintCassetteTape     (juce::Graphics& g,
                                juce::Rectangle<int> area,
                                const HostPlayheadSnapshot& ph,
                                const y2k::media::SystemMediaSnapshot& mediaSnap,
                                bool transparentOverlay,
                                bool greenScreenOverlay);
    void paintEditorialMinimal (juce::Graphics& g,
                                juce::Rectangle<int> area,
                                const HostPlayheadSnapshot& ph,
                                const y2k::media::SystemMediaSnapshot& mediaSnap,
                                bool transparentOverlay,
                                bool greenScreenOverlay);

    static bool isSpinCapableCoverStyle (CoverStyle cs) noexcept
    {
        return cs == CoverStyle::spinningVinyl
            || cs == CoverStyle::spinningMiniCd
            || cs == CoverStyle::cassetteReel;
    }

    bool computeDesiredSpinActive() const noexcept;
    bool advanceSpinPhysics (double dtSec, bool wantSpin) noexcept;
    const juce::Image* resolveScaledCoverForSize (const juce::Image& coverImg,
                                                  int targetPhysSide) const;

    void drawCoverBox (juce::Graphics& g,
                       juce::Rectangle<int> box,
                       const juce::Image& coverImg,
                       bool playingIndicator,
                       bool overlayMode,
                       bool greenScreenOverlay,
                       bool dropHighlight,
                       bool withDropShadow = false) const;
    void drawPeakLedMeter (juce::Graphics& g,
                           juce::Rectangle<int> area,
                           float peakDb,
                           bool overlayMode,
                           bool greenScreenOverlay) const;
    void drawFooterStamps (juce::Graphics& g,
                           juce::Rectangle<int> row,
                           float progress01,
                           bool activeTransport,
                           bool overlayMode,
                           bool greenScreenOverlay,
                           bool compact);

    AnalyserHub& hub_;
    const bool   isPluginHost_ = false;
    bool         frameListenerAttached_ = false;
    bool         stickyRegistered_      = false;
    bool         fromWorkshopApply_     = false;
    bool         suppressStickySave_    = false;
    juce::String inlineOriginalText_;

    // 持久化配置（可导出脱敏，不含任何路径或 SMTC 私密曲目）
    Style        style_             = Style::studioPlate;
    CoverStyle   coverStyle_        = CoverStyle::squareSleeve;
    SpinMode     spinMode_          = SpinMode::autoAudio;
    float        fontScalePct_      = kDefaultFontScale;
    juce::String trackTitle_        { "UNTITLED PROJECT" };
    juce::String producerCredit_    { "PROD. BY @Y2K" };
    juce::String customBpm_;
    juce::String customKey_;
    bool         showBpmKey_        = true;
    bool         showTransportBar_  = true;
    bool         showCoverSlot_     = true;
    bool         pixelCoverFilter_  = false;
    bool         followSystem_      = false;

    // 封面缓存（严格 SoftwareImageType）
    juce::Image  customCoverSrc_;
    juce::Image  customCoverDisplay_;
    bool         customCoverPixelFlag_ = false;
    juce::String cachedCoverPngB64_;
    mutable juce::Image customCoverScaledCache_;
    mutable int         customCoverScaledSide_ = 0;

    // SMTC 订阅与封面缓存（仅 Standalone + followSystem_ 时按需持有）
    std::unique_ptr<y2k::media::SystemMediaService::Subscription> mediaSub_;
    y2k::media::SystemMediaSnapshot latestMediaSnap_;
    uint32_t     cachedMediaArtGen_   = 0;
    bool         cachedMediaArtPixel_ = false;
    juce::Image  cachedMediaCover_;
    mutable juce::Image mediaCoverScaledCache_;
    mutable int         mediaCoverScaledSide_ = 0;
    mutable uint32_t    mediaCoverScaledGen_  = 0;

    // 实时音频电平快照缓存（驱动 Peak LED 与自动黑胶/光盘/磁带转动，零 BPM/Key 自动猜测）
    int          lastExclusiveTenth_ = -601;
    float        livePeakDb_        = -144.0f;
    double       lastFramePaintSec_ = 0.0;
    double       lastAudioActiveSec_= -10.0;
    double       lastSpinTickSec_   = 0.0;
    float        discAngleRad_      = 0.0f;
    float        discAngularVel_    = 0.0f;
    int          activeTimerHz_     = 0;
    bool         fileDragOver_      = false;

    // 测试覆写钩子
    bool                 playheadOverrideOn_ = false;
    HostPlayheadSnapshot playheadOverride_;
    bool                 peakOverrideOn_     = false;
    float                peakOverrideDb_     = -144.0f;

    struct PlayheadVisualKey
    {
        bool         valid        = false;
        bool         isPlaying    = false;
        int          roundedBpm   = 0;
        int          progressStep = -1;
        juce::String barText;

        bool operator!= (const PlayheadVisualKey& o) const noexcept
        {
            return valid != o.valid || isPlaying != o.isPlaying
                || roundedBpm != o.roundedBpm || progressStep != o.progressStep
                || barText != o.barText;
        }
    };
    static PlayheadVisualKey computePlayheadVisualKey (const HostPlayheadSnapshot& ph);
    PlayheadVisualKey        lastPolledPlayheadKey_;

    // 内联双击编辑器（懒创建，关闭时释放焦点绝不劫持 DAW 空格键）
    std::unique_ptr<juce::TextEditor>  inlineEditor_;
    InlineEditField                    inlineField_ = InlineEditField::none;
    std::unique_ptr<juce::FileChooser> fileChooser_;

    // 绘制期记录的命中与丝印矩形
    juce::Rectangle<int> coverHitRc_;
    juce::Rectangle<int> peakLedRc_;
    juce::Rectangle<int> titleHitRc_;
    juce::Rectangle<int> producerHitRc_;
    juce::Rectangle<int> bpmHitRc_;
    juce::Rectangle<int> keyHitRc_;
    juce::Rectangle<int> hwBadgeRc_;
    juce::Rectangle<int> transportTagRc_;
    juce::Rectangle<int> progressBarRc_;
    juce::String         lastHwBadgeText_;
    bool                 cardHovered_ = false;
    int                  lastPaintedPeakLit_ = -1;
    uint32_t             lastPolledMediaSerial_ = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrackCardModule)
};
