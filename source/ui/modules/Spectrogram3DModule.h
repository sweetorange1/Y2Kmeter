#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam { struct InstrumentProbe; }
#endif

#include <JuceHeader.h>
#include <array>
#include <vector>
#include "source/ui/GlDirectModule.h"
#include "source/ui/PinkXPStyle.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/FreqScale.h"

// ==========================================================
// Spectrogram3DModule —— 自由三维视角 + 六大特效模式 3D 频谱景观仪
//
// 核心能力：
//   1. 360° 自由交互三维透视相机（Camera3D）：
//      · 画布内左键拖拽：自由旋转方位角 Yaw (-180°..+180°) 与俯仰角 Pitch (8°..78°)，带丝滑惯性阻尼；
//      · 画布内滚轮（非 Ctrl）：平滑缩放视角距离 Zoom (0.60x..1.80x)；
//      · 画布内双击：丝滑复位至当前视角预设（亦支持 Auto Orbit 自动环绕漫游）；
//      · 八顶点包围盒自适应居中（任意旋转角度永不裁切出界），全 360° 画家算法精确前后遮挡。
//   2. 六大三维视觉特效模式（StyleMode）：
//      · Terrain        : 经典立体山峦（升级版光滑Gouraud斜坡曲面 + 抗锯齿高光山脊）
//      · Floating Silk  : 漂浮流光丝绸（悬浮空中的柔光丝线 + 半透明轻纱织物 + 声学微风起伏）
//      · Joy Ridges     : 脉冲暗黑波脊（Unknown Pleasures 剪影遮挡 + 高对比霓虹脉冲轮廓）
//      · Cyber Grid     : 赛博全息网格（经纬双向三维声学线框地形 + 能量节点辉光）
//      · Starlight Drift: 星尘悬浮粒子（透视景深光点星云 + 高能谐波微光连丝）
//      · Voxel Pillars  : 像素立体晶柱（三面立体受光的千禧复古三维矩阵方柱）
//   3. 统一三角网格管线：
//      · OpenGL 直绘（单次 GL_TRIANGLES VBO draw call）与软件回退（4x RGSS 抗锯齿 Gouraud 光栅）
//        共享同一份 buildSceneVertices 几何源，停靠态、脱离浮窗、离线 MP4 导出 100% 像素级一致。
// ==========================================================

class Spectrogram3DModule : public GlDirectModuleBase,
                             public AnalyserHub::FrameListener
{
public:
    explicit Spectrogram3DModule (AnalyserHub& hub);
    ~Spectrogram3DModule() override;

    void onFrame (const AnalyserHub::FrameSnapshot& frame) override;

    void mouseMove        (const juce::MouseEvent& e) override;
    void mouseExit        (const juce::MouseEvent& e) override;
    void mouseDown        (const juce::MouseEvent& e) override;
    void mouseDrag        (const juce::MouseEvent& e) override;
    void mouseUp          (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void onResetExtraDefaults() override;
    void mouseWheelMove   (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    enum class StyleMode : int
    {
        terrain        = 0, // 经典立体山峦
        floatingSilk   = 1, // 漂浮流光丝绸
        joyRidges      = 2, // 脉冲暗黑波脊
        cyberGrid      = 3, // 赛博全息网格
        starlightDrift = 4, // 星尘悬浮粒子
        voxelPillars   = 5  // 像素立体晶柱
    };

    enum class CameraPreset : int
    {
        classicRight = 0, // 经典右后俯视 (-28°, 32°)
        classicLeft  = 1, // 经典左后俯视 (+28°, 32°)
        frontStage   = 2, // 正面对称舞台 (  0°, 25°)
        lowCanyon    = 3, // 低空峡谷仰掠 (-22°, 13°)
        highTopo     = 4, // 高空地形俯瞰 (-36°, 58°)
        autoOrbit    = 5  // 自动环绕漫游
    };

    enum class FftMode : int
    {
        multiRes   = 0, // 自适应地形多分辨率（低频立体山峰 + 前排高频鼓点锐利刀脊）
        ridges1k   = 1, // 1024：紧凑节奏切片山脊
        balanced2k = 2, // 2048：经典均衡 3D 瀑布
        peaks8k    = 3  // 8192：高耸窄泛音尖塔
    };

    StyleMode    getStyleMode()    const noexcept { return renderStyle; }
    CameraPreset getCameraPreset() const noexcept { return cameraPreset; }
    FftMode      getFftMode()      const noexcept { return fftMode; }
    float        getCameraYawDeg()   const noexcept { return camYawDeg; }
    float        getCameraPitchDeg() const noexcept { return camPitchDeg; }
    float        getEffectiveYawDeg()   const noexcept { return effectiveYawDeg(); }
    float        getEffectivePitchDeg() const noexcept { return effectivePitchDeg(); }
    float        getCameraZoom()     const noexcept { return camZoom; }
    bool         isCameraDragging()  const noexcept { return draggingCamera_; }
    bool         isViewDragEnabled() const noexcept { return viewDragEnabled_; }
    void         setViewDragEnabled (bool enabled);
    void         stepCameraAnimationForTest (float dtSec) noexcept;
    AnalyserHub::FftSpec activeFftSpec() const noexcept;

    void setCameraAngles (float yawDeg, float pitchDeg, float zoom = -1.0f);
    void resetCameraToPreset (CameraPreset preset, bool animate = true);

    juce::ValueTree saveModuleSpecificState() const override;
    void restoreModuleSpecificState (const juce::ValueTree& state) override;

    void   buildParamDefs (std::vector<ParamDef>& out) const override;
    double getParamValue  (const juce::String& id) const override;
    void   setParamValue  (const juce::String& id, double v) override;

    // ---- Toybox（火山脉冲与三维舞台联动）----
    juce::Rectangle<int> getToyCanvasBounds() const { return getCanvasBounds (getContentBounds()); }
    bool toyHitTest (juce::Point<int> panelPos, ToyHit& out) const override;
    void toyPoke    (const ToyHit& hit, ToyContext& ctx) override;

protected:
    void onToyInteractionEnabledChanged (bool enabled) override;
    void layoutContent (juce::Rectangle<int> contentBounds) override;
    void resized() override;

    void buildGlSnapshot() override;
    juce::Rectangle<int> getGlCanvasBounds (juce::Rectangle<int> contentBounds) override;
    void paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas) override;
    void paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getCanvasBounds (getContentBounds()); }

private:
   #if defined(Y2K_PETJAM_INTEGRATED)
    friend struct y2k::petjam::InstrumentProbe;
   #endif
    friend struct Spectrogram3DOrderTest;
    struct CameraFit
    {
        float cosYaw   = 1.0f;
        float sinYaw   = 0.0f;
        float cosPitch = 1.0f;
        float sinPitch = 0.0f;
        float fitX = 1.0f, fitY = 1.0f;
        float depthScale = 1.0f;
        float centerX  = 0.0f;
        float centerY  = 0.0f;
        float camDist  = 3.70f;
        float pivotY   = 0.30f;
        float eyeX     = 0.0f;
        float eyeY     = 1.50f;
        float eyeZ     = -3.70f;

        float frontEdgeZ() const noexcept { return cosYaw >= 0.0f ? -1.0f : 1.0f; }

        inline void project (float wx, float wy, float wz, float& sx, float& sy, float* outScale = nullptr) const noexcept
        {
            // Right-handed 3D stage:
            //   wx in [-1.18, +1.18] (frequency axis, low at -X by default)
            //   wy >= 0              (Up = Elevation)
            //   wz in [-1.00, +1.00] (-1 = Newest / Foreground bottom, +1 = Oldest / Far top horizon)
            const float z = wz * depthScale;
            const float x1 = wx * cosYaw - z * sinYaw;
            const float z1 = wx * sinYaw + z * cosYaw;
            const float dy = wy - pivotY;
            const float yCam =  dy * cosPitch + z1 * sinPitch;
            const float zCam = -dy * sinPitch + z1 * cosPitch;
            const float w    = camDist / juce::jmax (0.75f, camDist + zCam);
            sx = centerX + x1 * (fitX * w);
            sy = centerY - yCam * (fitY * w);
            if (outScale != nullptr)
                *outScale = w;
        }
    };

    juce::Rectangle<int> getCanvasBounds (juce::Rectangle<int> content) const;

    void ensureHistory (int newLength);
    void pushCommittedRow (const std::vector<float>& mags);
    void pushFrame (const juce::Array<float>& mags);
    void themeExclusiveChanged() override;
    int  targetRowsForStyle() const noexcept;
    juce::Colour sampleDepthColour (uint8_t ci, float depthFrac) const noexcept;

    CameraFit computeCameraFit (juce::Rectangle<int> plot) const noexcept;
    float     effectiveYawDeg() const noexcept;
    float     effectivePitchDeg() const noexcept;
    float     clampBasePitchDeg (float rawPitch) const noexcept;
    void      stepCameraAnimation (float dtSec, bool* outCameraMoved = nullptr, bool* outHudChanged = nullptr) noexcept;
    static void presetAnglesFor (CameraPreset preset, float& outYaw, float& outPitch) noexcept;

    void buildSceneVertices (std::vector<float>& outVerts,
                             juce::Rectangle<int> canvas,
                             juce::Rectangle<int> plot,
                             bool includeWellBackplate,
                             float rasterScale = 1.0f);

    void drawStageFloorGrid (std::vector<float>& verts,
                             const CameraFit& cam,
                             juce::Rectangle<float> clip,
                             bool darkScene,
                             float pxUnit = 1.0f) const;

    juce::Colour valueToColour (float t) const noexcept;
    static juce::Colour heatValueToColour (float t) noexcept;
    static juce::Colour themeValueToColour (float t) noexcept;

    void drawBackground (juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void drawAxisLabels (juce::Graphics& g, juce::Rectangle<int> canvas) const;
    void drawCameraHud  (juce::Graphics& g, juce::Rectangle<int> plot) const;
    void renderToImage  (juce::Rectangle<int> canvas);

    void buildMagLut();
    void rebuildDepthPalettes (int nRows);

    // ---- 核心成员 ----
    AnalyserHub& hub;

    std::vector<std::vector<float>> historyRing;
    std::vector<uint32_t>           rowSerial_;
    uint32_t                        nextRowSerial_ = 0;
    int  numBins    = 128;
    int  historyLen = 0;
    int  writeIdx   = 0;
    int  frameCount = 0;

    // ---- 三维交互相机状态 ----
    StyleMode    renderStyle  = StyleMode::floatingSilk;
    CameraPreset cameraPreset = CameraPreset::autoOrbit;
    float  camYawDeg          = -28.0f;
    float  camPitchDeg        =  30.0f;
    float  camZoom            =   1.0f;
    float  velYawDeg_         =   0.0f;
    float  velPitchDeg_       =   0.0f;
    float  targetYawDeg_      = -28.0f;
    float  targetPitchDeg_    =  30.0f;
    float  targetZoom_        =   1.0f;
    bool   glidingToPreset_   = false;
    bool   draggingCamera_    = false;
    bool   viewDragEnabled_   = true;
    juce::Point<int> lastDragPos_ {};
    double orbitPhase_        =   0.0;
    float  cameraHudAlpha_    =   0.0f;

    // ---- 声学波动 / 丝绸呼吸状态 ----
    double simTime_           = 0.0;
    float  silkFlowPct        = 55.0f;
    float  liveAudioEnergy_   = 0.0f;
    float  liveBassBreath_    = 0.0f;

    // 兼容旧悬停/玩具投影向量
    mutable CameraFit lastCamFit_ {};
    float projSlantX   = 0.45f;
    float projSlantY   = 0.89f;

    // ---- 滚动速度解耦 ----
    float  pixelsPerSecond   = 60.0f;
    double lastFrameMs       = 0.0;
    float  columnAccumulator = 0.0f;

    // ---- 控制面板参数 ----
    int  colourMode     = 0;
    int  depthDir       = 0;
    int  freqRange      = 0;
    bool reverseFrequency = false;
    FftMode fftMode     = FftMode::multiRes;
    y2k::fscale::Scale fftScale = y2k::fscale::Scale::log;
    float floorDb       = -90.0f;
    float ceilDb        =   0.0f;
    float slopeDbPerOct =   0.0f;
    float depthFadePct  =  65.0f;
    float heightScale   =   1.0f;
    bool  showRidges    = true;
    bool  showGrid      = true;
    bool  showLabels    = true;

    bool  useThemeColours() const noexcept { return colourMode == 0 || colourMode == 8; }
    float activeMinFreqHz() const noexcept;
    float activeMaxFreqHz() const noexcept;
    float frequencyAxisUnit (float u) const noexcept { return reverseFrequency ? 1.0f - u : u; }
    float frequencyAtProjection (const CameraFit& cam, juce::Point<float> pos) const noexcept;
    void  rebuildBinTiltGain();
    std::vector<float> binTiltGain_;
    double tiltSampleRate_ = 0.0;
    static constexpr int sliderPanelW = 0;

    int themeSubToken = -1;

    int lastCanvasW = -1;
    int lastCanvasH = -1;
    int lastCachedFrameCount = -1;

    // ---- 离屏软件光栅缓存 & 复用顶点缓冲（零每帧堆分配）----
    juce::Image        cached3DImage;
    juce::Image        cachedWellBackplate_;
    int                backplateW_           = 0;
    int                backplateH_           = 0;
    juce::uint32       backplateAppGen_      = 0;
    bool               backplateGreen_       = false;
    bool               imageCacheDirty       = true;
    bool               cachedGlImage         = false;
    float              cachedRenderScale     = 0.0f;
    int                cachedCanvasW         = -1;
    int                cachedCanvasH         = -1;
    juce::uint32       cachedAppearanceGen_  = 0;
    juce::uint32       cachedFontGen_        = 0;
    juce::uint32       paletteAppearanceGen_ = 0;
    float              lastOverlayYaw_       = -999.0f;
    float              lastOverlayPitch_     = -999.0f;
    float              lastOverlayZoom_      = -1.0f;
    std::vector<float> softwareVerts_;

    // 连续时间传送带与帧间声学包络（彻底根治慢速推进与跨步采样闪烁）
    std::vector<float> liveSmoothMag_;
    std::vector<float> pendingEnergySum_;
    std::vector<float> pendingPeakMag_;
    std::vector<float> liveFrontRow_;
    std::vector<float> commitScratchRow_;
    int                pendingSampleCount_ = 0;

    struct VoxelPillarItem
    {
        float   wx, x0, x1;
        float   z0, z1;
        float   wh;
        float   depthFrac;
        float   exitFade;
        float   dist2;
        uint8_t maxIdx;
    };
    std::vector<VoxelPillarItem> voxelItems_;

    // 预分配三维网格工作缓冲
    struct DepthRgba
    {
        float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
    };
    std::vector<float>     gridSX_;
    std::vector<float>     gridSY_;

    // Stationary-camera well + 3D perspective stage floor vertex prefix cache
    std::vector<float>   stageFloorVertsCache_;
    juce::Rectangle<int> stageFloorCanvas_;
    juce::Rectangle<int> stageFloorPlot_;
    juce::uint32         stageFloorAppGen_    = 0;
    int                  stageFloorColMode_   = -1;
    bool                 stageFloorShowGrid_  = false;
    bool                 stageFloorBackplate_ = false;
    float                stageFloorPxUnit_    = 0.0f;
    CameraFit            stageFloorCam_       {};
    bool                 stageFloorCamValid_  = false;
    int                  silentCommitRun_     = 0;
    juce::uint64         settledSilentKey_    = 0;
    std::vector<float>     gridFX_;
    std::vector<float>     gridFY_;
    std::vector<float>     gridW_;
    std::vector<float>     gridH01_;
    std::vector<float>     gridV_;
    std::vector<uint32_t>  gridSerial_;
    std::vector<uint8_t>   gridColIdx_;
    std::vector<DepthRgba> gridVertCol_;

    std::array<uint8_t, 4096> magToIdx {};
    static constexpr int kPaletteLevels = 256;
    std::array<juce::Colour, kPaletteLevels> basePalette_ {};
    juce::Colour depthFadeTarget_ { 8, 8, 24 };
    bool          depthTransparent_ = false;

    juce::Array<float> rowMagBuf;

    static constexpr float minFreqHz         = 20.0f;
    static constexpr float maxFreqHz         = 20000.0f;
    static constexpr float minDb             = -90.0f;
    static constexpr float maxDb             = 0.0f;
    static constexpr int   defaultHistoryLen = 300;
    static constexpr int   visibleRows       = 100;

    std::vector<std::array<juce::Colour, kPaletteLevels>> depthPalettes;
    std::vector<std::array<DepthRgba,    kPaletteLevels>> depthPalettesRgba_;
    std::vector<std::array<DepthRgba,    kPaletteLevels>> depthPalettesSilkLightRgba_;
    int   depthPalettesRows  = 0;
    bool  depthPalettesDirty = true;
    void* glImageContext     = nullptr;

    void drawHoverRuler (juce::Graphics& g, juce::Rectangle<int> canvas);
    juce::Point<int> hoverPos;
    bool             hoverActive = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Spectrogram3DModule)
};
