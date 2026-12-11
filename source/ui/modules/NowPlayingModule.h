#pragma once

// ==========================================================
// source/ui/modules/NowPlayingModule.h
//   P03 系统「正在播放」歌名与封面联动模块（Windows SMTC / macOS NowPlaying）。
//
//   3 种硬朗千禧像素风布局样式（齿轮抽屉即时切换）：
//     0) Classic Card  （经典卡片：左侧 2px 硬框封面 + 右侧滚动歌名/歌手/进度条/控制按钮）
//     1) Compact Strip （极简长条：适合贴屏幕底边/顶边/透明挂件的单行紧凑条）
//     2) Retro Vinyl   （黑胶复古碟片：硬边缘像素风旋转黑胶 + 中央像素封面贴标）
//
//   特性与红线：
//     · 严格遵循 00-宪章.md：硬 2px 边框、0px 直角、零高斯模糊、零柔和渐变；
//     · 全皮肤（6 套 SkinCraft）+ OKLCH 配色 + 透明/绿幕镂空自适应；
//     · 歌名/歌手/来源全面采用 PinkXP::getNoteFont()（中日韩/Emoji 零豆腐块）；
//     · 可选「像素复古封面滤镜」（纯 CPU SoftwareImageType 最近邻量化，零 Direct2D）；
//     · 隐私红线：saveModuleSpecificState() 仅存样式与开关，绝不持久化私密歌名或封面！
// ==========================================================

#include <JuceHeader.h>

#include "source/ui/ModuleWorkspace.h"
#include "source/system/SystemMediaInfo.h"

#include <functional>
#include <memory>

class NowPlayingModule : public ModulePanel,
                         private juce::Timer
{
public:
    enum class Style : int
    {
        classicCard  = 0,
        compactStrip = 1,
        retroVinyl   = 2
    };

    NowPlayingModule();
    ~NowPlayingModule() override;

    // 同步 Standalone「有声自动浮现 / 静音自动隐身」开关
    std::function<bool()>     isAutoWakeEnabled;
    std::function<void(bool)> onAutoWakeSettingChanged;

    // ---- 持久化与齿轮抽屉参数（严格脱敏：绝不落盘歌名/歌手/封面）----
    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

    HoverHelp getHoverHelp (juce::Point<int> localPos) const override;

    // 供外部/测试查询与切换样式
    Style getStyle() const noexcept { return style_; }
    void  setStyle (Style s);
    bool  isPixelFilterEnabled() const noexcept { return pixelFilter_; }
    void  setPixelFilterEnabled (bool enabled);

    // 测试命中区域与性能门控查询
    juce::Rectangle<int> getPrevButtonBounds()      const noexcept { return prevBtnRc_; }
    juce::Rectangle<int> getPlayPauseButtonBounds() const noexcept { return playBtnRc_; }
    juce::Rectangle<int> getNextButtonBounds()      const noexcept { return nextBtnRc_; }
    int  measureCompactBadgeWidthForTest (const juce::String& sourceName) const;
    bool didLastPaintOverflowText() const noexcept { return lastPaintedTextOverflow_; }
    int  getRepaintTriggerCountForTest() const noexcept { return repaintTriggerCountForTest_; }
    void resetRepaintTriggerCountForTest() noexcept { repaintTriggerCountForTest_ = 0; }
    bool evaluateTimerTickForTest (double dtSec, double nowWallSec);

protected:
    void paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds(); }

    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;

private:
    enum class TransportBtn : int { none = 0, prev = 1, playPause = 2, next = 3 };

    void timerCallback() override;
    void updateSubscription();
    void refreshCachedCoverIfNeeded (const y2k::media::SystemMediaSnapshot& snap);

    void paintClassicCard  (juce::Graphics& g, juce::Rectangle<int> area, const y2k::media::SystemMediaSnapshot& snap);
    void paintCompactStrip (juce::Graphics& g, juce::Rectangle<int> area, const y2k::media::SystemMediaSnapshot& snap);
    void paintRetroVinyl   (juce::Graphics& g, juce::Rectangle<int> area, const y2k::media::SystemMediaSnapshot& snap);

    void drawAlbumArtBox (juce::Graphics& g, juce::Rectangle<int> box, const y2k::media::SystemMediaSnapshot& snap);
    void drawPixelVinylDisc (juce::Graphics& g, juce::Rectangle<int> box, const y2k::media::SystemMediaSnapshot& snap, bool overlayMode);
    void drawMarqueeText (juce::Graphics& g,
                          juce::Rectangle<int> area,
                          const juce::String& text,
                          const juce::Font& font,
                          juce::Colour colour,
                          float scrollPx) const;
    int  measureSourceBadgeWidth (const juce::String& sourceName) const;
    void drawProgressBar (juce::Graphics& g,
                          juce::Rectangle<int> area,
                          double posSec,
                          double durSec,
                          bool showTimecode,
                          bool overlayMode) const;
    void drawTransportRow (juce::Graphics& g,
                           juce::Rectangle<int> area,
                           bool playing,
                           bool compact);
    void drawSourceBadge (juce::Graphics& g,
                          juce::Rectangle<int> area,
                          const juce::String& sourceName,
                          bool playing,
                          bool overlayMode) const;

    TransportBtn hitTestTransport (juce::Point<int> localPos) const noexcept;
    void         triggerTransport (TransportBtn btn);

    // 持久化配置（纯视觉偏好，零私密元数据）
    Style style_         = Style::classicCard;
    bool  pixelFilter_   = true;
    bool  showArtwork_   = true;
    bool  showControls_  = true;
    bool  showSource_    = true;
    bool  autoWakeCache_ = false;

    static constexpr int kVinylGrid = 48;

    // 运行期媒体订阅与动画状态（预分配 48x48 软件黑胶离屏缓冲，绘制期零堆分配）
    std::unique_ptr<y2k::media::SystemMediaService::Subscription> subscription_;
    y2k::media::SystemMediaSnapshot latestSnap_;
    uint32_t    cachedCoverGen_      = 0;
    bool        cachedCoverPixel_    = true;
    juce::Image cachedDisplayCover_; // 严格 SoftwareImageType
    juce::Image vinylScratch_;       // 预分配 48x48 SoftwareImageType，零逐帧堆分配

    float        marqueeScrollPx_           = 0.0f;
    float        vinylAngleRad_             = 0.0f;
    double       lastTickSec_               = 0.0;
    int          lastPaintedWholeSec_       = -1;
    mutable bool lastPaintedTextOverflow_   = false;
    int          repaintTriggerCountForTest_ = 0;

    // 传输按钮几何与交互态（局部坐标，paintContent 每次同步更新）
    juce::Rectangle<int> prevBtnRc_;
    juce::Rectangle<int> playBtnRc_;
    juce::Rectangle<int> nextBtnRc_;
    TransportBtn         hoveredBtn_ = TransportBtn::none;
    TransportBtn         pressedBtn_ = TransportBtn::none;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NowPlayingModule)
};
