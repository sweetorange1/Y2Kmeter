#pragma once

// ==========================================================
// source/ui/modules/TrackCardModule.h
//   P05 录屏美学「歌曲信息铭牌 / Track Card」（同时支持 Standalone 与 VST3/AU）。
//
//   核心功能与增长裂变设计：
//     · 歌曲名 / 工程名 + 制作人署名（支持双击卡片内联编辑或齿轮抽屉编辑；
//       不编辑时绝不抢占键盘焦点，避免劫持 FL Studio / Ableton 空格播放键）；
//     · Standalone 下可选「跟随系统正在播放 / Winamp」（接入 P03 SystemMediaService）；
//     · 实时动态音频标签：优先同步 DAW 宿主 BPM 与精确拍号小节号（BAR 017.2，
//       兼容 4/4、3/4、6/8、5/4、7/8），无宿主时平滑回退 AnalyserHub 实时 BPM + 调性 Key，
//       附带分段像素峰值电平 LED 灯；
//     · 可选 1:1 迷你封面 / 制作人 Logo 槽（支持拖放 PNG/JPG，严格 WinWicImageLoader +
//       SoftwareImageType 零 D2D，支持像素复古滤镜与 VST3 工程本地保存恢复）；
//     · 右下角日式合成器丝印机标：`Y2K METER // FREE`（默认开启、可自由关闭）与
//       可选 Steam 创意工坊抄作业码 `WS #3852817930`（自动读当前应用/发布工坊 ID 或手填）；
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

class TrackCardModule : public ModulePanel,
                        public juce::FileDragAndDropTarget,
                        private AnalyserHub::FrameListener,
                        private juce::Timer
{
public:
    enum class Style : int
    {
        studioPlate = 0,
        compactBar  = 1
    };

    explicit TrackCardModule (AnalyserHub& analyserHub, bool isPluginHost = false);
    ~TrackCardModule() override;

    // 宿主播放头读取器（由 PluginEditor 注入，零音频线程锁）
    std::function<HostPlayheadSnapshot()> playheadProvider;
    // 当前已应用 / 发布的 Steam 创意工坊编号读取器（纯字符串，零 Steamworks 头文件依赖）
    std::function<juce::String()>         activeWorkshopIdProvider;

    // ---- 纯静态工具（离线单测可直接验证全拍号 BAR 格式化与封面安全编解码）----
    static juce::String formatBarBeatText (const HostPlayheadSnapshot& snap,
                                           float* outBarProgress01 = nullptr);
    static juce::String formatMusicKeyText (const y2k::music::Result& res);
    static juce::String sanitizeWorkshopDigits (const juce::String& raw);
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

    // ---- 公开状态读写（供业务层与单测直接验证）----
    Style getStyle() const noexcept { return style_; }
    void  setStyle (Style s);

    juce::String getTrackTitle() const noexcept { return trackTitle_; }
    void setTrackTitle (const juce::String& title);

    juce::String getProducerCredit() const noexcept { return producerCredit_; }
    void setProducerCredit (const juce::String& credit);

    // P05 Manual-First BPM & Key（优先用户手填 > DAW 宿主 BPM > 可选自动检测，默认关闭自动检测防误判）
    juce::String getCustomBpm() const noexcept { return customBpm_; }
    void setCustomBpm (const juce::String& bpmText);

    juce::String getCustomKey() const noexcept { return customKey_; }
    void setCustomKey (const juce::String& keyText);

    bool isAutoDetectBpmKeyEnabled() const noexcept { return autoDetectBpmKey_; }
    void setAutoDetectBpmKeyEnabled (bool enabled);

    juce::String resolveDisplayBpmTextForTest() const;
    juce::String resolveDisplayKeyTextForTest() const;

    bool isHardwareBadgeShown() const noexcept { return showHardwareBadge_; }
    void setHardwareBadgeShown (bool shown);

    bool isWorkshopBadgeShown() const noexcept { return showWorkshopBadge_; }
    void setWorkshopBadgeShown (bool shown);

    juce::String getCustomWorkshopId() const noexcept { return customWorkshopId_; }
    void setCustomWorkshopId (const juce::String& idText);
    juce::String resolveDisplayWorkshopId() const;

    bool isFollowSystemEnabled() const noexcept { return followSystem_; }
    void setFollowSystemEnabled (bool enabled);

    bool isShowBpmKeyEnabled() const noexcept { return showBpmKey_; }
    void setShowBpmKeyEnabled (bool enabled);

    bool isShowTransportBarEnabled() const noexcept { return showTransportBar_; }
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

    // 确定性单测 / 截图覆盖（模拟 DAW Playhead 与实时 Key/BPM/Peak）
    void setPlayheadOverrideForTest (bool enabled, const HostPlayheadSnapshot& snap = {});
    void setMusicAnalysisOverrideForTest (bool enabled, float bpm = 0.0f, const juce::String& keyText = {}, float peakDb = -144.0f);

    // 命中区域查询（供单测核验零重叠与双击编辑）
    juce::Rectangle<int> getTitleHitBounds()            const noexcept { return titleHitRc_; }
    juce::Rectangle<int> getProducerHitBounds()         const noexcept { return producerHitRc_; }
    juce::Rectangle<int> getBpmHitBounds()              const noexcept { return bpmHitRc_; }
    juce::Rectangle<int> getKeyHitBounds()              const noexcept { return keyHitRc_; }
    juce::Rectangle<int> getHardwareBadgeBounds()       const noexcept { return hwBadgeRc_; }
    juce::Rectangle<int> getWorkshopBadgeBounds()       const noexcept { return wsBadgeRc_; }
    juce::Rectangle<int> getTransportTagBounds()        const noexcept { return transportTagRc_; }
    juce::String         getLastHardwareBadgeTextForTest() const noexcept { return lastHwBadgeText_; }
    bool                 pollPlayheadChangeForTest();
    bool                 isInlineEditingActive()        const noexcept { return inlineEditor_ != nullptr && inlineEditor_->isVisible(); }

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
    void mouseDoubleClick (const juce::MouseEvent& e) override;

private:
    enum class InlineEditField : int { none = 0, title = 1, producer = 2, bpm = 3, key = 4 };

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;
    void timerCallback() override;

    void updateSubscriptions();
    void rebuildCachedCoversIfNeeded (const y2k::media::SystemMediaSnapshot& snap);

    void beginInlineEdit (InlineEditField field, juce::Rectangle<int> bounds);
    void commitInlineEdit (bool saveChanges);

    void resolveLiveDisplayStrings (const HostPlayheadSnapshot& ph,
                                    const y2k::media::SystemMediaSnapshot& mediaSnap,
                                    juce::String& outTitle,
                                    juce::String& outProducer,
                                    juce::String& outBpmText,
                                    juce::String& outKeyText,
                                    juce::String& outTransportText,
                                    float& outProgress01,
                                    bool& outActiveTransport) const;

    void paintStudioPlate (juce::Graphics& g,
                           juce::Rectangle<int> area,
                           const HostPlayheadSnapshot& ph,
                           const y2k::media::SystemMediaSnapshot& mediaSnap,
                           bool transparentOverlay,
                           bool greenScreenOverlay);
    void paintCompactBar  (juce::Graphics& g,
                           juce::Rectangle<int> area,
                           const HostPlayheadSnapshot& ph,
                           const y2k::media::SystemMediaSnapshot& mediaSnap,
                           bool transparentOverlay,
                           bool greenScreenOverlay);

    void drawCoverBox (juce::Graphics& g,
                       juce::Rectangle<int> box,
                       const juce::Image& coverImg,
                       bool playingIndicator,
                       bool dropHighlight) const;
    void drawPeakLedMeter (juce::Graphics& g,
                           juce::Rectangle<int> area,
                           float peakDb,
                           bool overlayMode) const;
    void drawFooterStamps (juce::Graphics& g,
                           juce::Rectangle<int> row,
                           float progress01,
                           bool activeTransport,
                           bool overlayMode,
                           bool compact);

    AnalyserHub& hub_;
    const bool   isPluginHost_ = false;
    bool         musicAnalysisRetained_ = false;
    bool         frameListenerAttached_ = false;

    // 持久化配置（可导出脱敏，不含任何路径或 SMTC 私密曲目）
    Style        style_             = Style::studioPlate;
    juce::String trackTitle_        { "UNTITLED PROJECT" };
    juce::String producerCredit_    { "PROD. BY @Y2K" };
    juce::String customBpm_;
    juce::String customKey_;
    bool         autoDetectBpmKey_  = false;
    juce::String customWorkshopId_;
    bool         showBpmKey_        = true;
    bool         showTransportBar_  = true;
    bool         showCoverSlot_     = true;
    bool         pixelCoverFilter_  = true;
    bool         showHardwareBadge_ = true;
    bool         showWorkshopBadge_ = true;
    bool         followSystem_      = false;

    // 封面缓存（严格 SoftwareImageType）
    juce::Image  customCoverSrc_;
    juce::Image  customCoverDisplay_;
    bool         customCoverPixelFlag_ = true;
    juce::String cachedCoverPngB64_;

    // SMTC 订阅与封面缓存（仅 Standalone + followSystem_ 时按需持有）
    std::unique_ptr<y2k::media::SystemMediaService::Subscription> mediaSub_;
    y2k::media::SystemMediaSnapshot latestMediaSnap_;
    uint32_t     cachedMediaArtGen_   = 0;
    bool         cachedMediaArtPixel_ = true;
    juce::Image  cachedMediaCover_;

    // 实时音频分析快照缓存（UI 线程 onFrame 写入）
    float        liveBpm_        = 0.0f;
    bool         liveBpmValid_   = false;
    juce::String liveKeyText_;
    float        livePeakDb_     = -144.0f;
    double       lastFramePaintSec_ = 0.0;
    bool         fileDragOver_   = false;

    // 测试覆写钩子
    bool                 playheadOverrideOn_ = false;
    HostPlayheadSnapshot playheadOverride_;
    bool                 musicOverrideOn_    = false;
    float                musicOverrideBpm_   = 0.0f;
    juce::String         musicOverrideKey_;
    float                musicOverridePeakDb_ = -144.0f;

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
    PlayheadVisualKey        lastPaintedPlayheadKey_;

    // 内联双击编辑器（懒创建，关闭时释放焦点绝不劫持 DAW 空格键）
    std::unique_ptr<juce::TextEditor> inlineEditor_;
    InlineEditField                   inlineField_ = InlineEditField::none;

    // 绘制期记录的命中与丝印矩形
    juce::Rectangle<int> titleHitRc_;
    juce::Rectangle<int> producerHitRc_;
    juce::Rectangle<int> bpmHitRc_;
    juce::Rectangle<int> keyHitRc_;
    juce::Rectangle<int> hwBadgeRc_;
    juce::Rectangle<int> wsBadgeRc_;
    juce::Rectangle<int> transportTagRc_;
    juce::String         lastHwBadgeText_;
    bool                 cardHovered_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrackCardModule)
};
