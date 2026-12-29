#include "source/ui/modules/ExclusiveTraces.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/PlotOrientation.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MillenniumScale.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/toys/ToyKit.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace
{
    bool hasStereoMapLabelRoom (juce::Rectangle<int> canvas) noexcept
    {
        // The label gutters consume 52 x 38 px. Keep at least 28 x 22 px for the trace.
        return canvas.getWidth() >= 80 && canvas.getHeight() >= 60;
    }

    // ==========================================================
    // 亮度曲线（只作用于亮度，全程不参与声像计算）
    // ==========================================================
    constexpr float kSlopeDbPerOct = 4.5f;   // 与 Spectrum 的 slope 观感一致（基准 1kHz）
    constexpr float kHfLiftDb      = 7.0f;   // 高频亮度补偿上限
    constexpr float kHfLiftOct     = 3.3f;   // 1kHz 起 3.3 个八度（≈10kHz）到顶

    // 频率 → 亮度补偿 dB。
    //   4.5dB/oct 倾斜解决"频谱天然向右下坠"，但音乐素材在 8~15kHz 常比 1kHz
    //   低 20dB 以上，只靠倾斜时 HF 的 strength 会掉到 0.2 附近（曲线近乎不可见）。
    //   这里再叠一段只作用于亮度的高频提升，让 HF 与中频的观感强度对齐。
    float visibilityDb (float freqHz) noexcept
    {
        const float oct  = std::log2 (juce::jmax (20.0f, freqHz) / 1000.0f);
        const float lift = kHfLiftDb * juce::jlimit (0.0f, 1.0f, oct / kHfLiftOct);
        return kSlopeDbPerOct * oct + lift;
    }

    // 对数轴位置 0..1 → strength 黑场（strength = 0 对应的 dB）。
    //   低频 -90dB / 高频 -66dB。高频增益叠加后若黑场不动，FFT 噪声底会被
    //   一起点亮成雾状曲线，因此高频侧把黑场同步抬高。
    float blackFloorDb (float norm01) noexcept
    {
        return juce::jmap (std::sqrt (juce::jlimit (0.0f, 1.0f, norm01)), -90.0f, -66.0f);
    }

    // ==========================================================
    // 颜色梯度（accent = L 侧 / accent2 = R 侧）
    //   每侧是一条 3 锚点 OKLab 色阶：暗（混向画布）→ 本色 → 亮（混向
    //   ink 或 hl）。画布明暗决定"高值端"方向：亮画布加深以提高对比，
    //   暗画布提亮，保证两端在所有主题下都能读出层次。
    // ==========================================================
    struct SideRamp
    {
        juce::Colour lo, mid, hi;
    };

    SideRamp makeSideRamp (juce::Colour anchor)
    {
        struct SideRampSlot
        {
            juce::uint32 anchorArgb  = 0;
            juce::uint32 contentArgb = 0;
            juce::uint32 hlArgb      = 0;
            bool         valid       = false;
            SideRamp     ramp;
        };
        thread_local SideRampSlot slots[4] {};
        thread_local int nextSlot = 0;

        const auto aKey = anchor.getARGB();
        const auto cKey = PinkXP::content.getARGB();
        const auto hKey = PinkXP::hl.getARGB();
        for (const auto& s : slots)
            if (s.valid && s.anchorArgb == aKey && s.contentArgb == cKey && s.hlArgb == hKey)
                return s.ramp;

        const bool darkCanvas = PinkXP::content.getPerceivedBrightness() < 0.5f;

        SideRamp r;
        r.lo  = PinkXP::interpolateOkLab (anchor, PinkXP::content, 0.58f);
        r.mid = anchor;
        // 浅底严禁混入对立色相的 PinkXP::ink（如樱花粉混深抹茶墨字会发褐脏），改沿同色相提纯加深
        r.hi  = darkCanvas
                    ? PinkXP::interpolateOkLab (anchor, PinkXP::hl, 0.42f)
                    : anchor.withMultipliedBrightness (0.84f).withMultipliedSaturation (1.12f);

        auto& dst = slots[nextSlot++ & 3];
        dst.anchorArgb  = aKey;
        dst.contentArgb = cKey;
        dst.hlArgb      = hKey;
        dst.valid       = true;
        dst.ramp        = r;
        return r;
    }

    // L / R 侧锚点（统一接入 ModulePalette：Theme 遵循当前主题、Dual Accent 在单色主题也给出清晰撞色、Studio 为经典青/橙双声像）
    juce::Colour leftSideAnchor (y2k::palette::PaletteId colorMode) noexcept
    {
        const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);
        if (colorMode == y2k::palette::PaletteId::studio)
            return darkCanvas ? juce::Colour (0xff26d0ff) : juce::Colour (0xff0082c8);
        if (! y2k::palette::isThemeLinked (colorMode))
            return y2k::palette::samplePalette (colorMode, 0.44f, ! darkCanvas);
        return y2k::palette::meterPrimaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.3f);
    }

    juce::Colour rightSideAnchor (y2k::palette::PaletteId colorMode) noexcept
    {
        const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);
        if (colorMode == y2k::palette::PaletteId::studio)
            return darkCanvas ? juce::Colour (0xffff7838) : juce::Colour (0xffd64d14);
        if (! y2k::palette::isThemeLinked (colorMode))
            return y2k::palette::samplePalette (colorMode, 0.84f, ! darkCanvas);
        const bool forceDual = (colorMode == y2k::palette::PaletteId::dualAccent);
        return y2k::palette::meterSecondaryOn (PinkXP::content, forceDual,
                                               PinkXP::chartRamp[darkCanvas ? 6 : 5],
                                               darkCanvas ? 2.8f : 2.3f);
    }

    // value 0..1 → 该侧色阶上的颜色（按三端色缓存 65 档 1D LUT，覆盖 Mono 抵消模式零 OKLab 查表）
    juce::Colour sampleRampImpl (const SideRamp& r, float value, bool readableContour)
    {
        constexpr int kSteps = 65;
        struct RampLutSlot
        {
            juce::uint32 gen         = 0;
            juce::uint32 loArgb      = 0;
            juce::uint32 midArgb     = 0;
            juce::uint32 hiArgb      = 0;
            juce::uint32 contentArgb = 0;
            bool         valid       = false;
            juce::Colour table[kSteps];
            juce::Colour contourTable[kSteps];
        };
        thread_local RampLutSlot cache[4];

        const auto gNow = PinkXP::getAppearanceGeneration();
        const auto loK  = r.lo.getARGB();
        const auto midK = r.mid.getARGB();
        const auto hiK  = r.hi.getARGB();
        const auto conK = PinkXP::content.getARGB();
        const unsigned idxSlot = ((loK ^ (midK * 2654435761u) ^ (hiK * 2246822519u)) >> 30) & 3u;
        auto& slot = cache[idxSlot];
        if (! slot.valid || slot.gen != gNow || slot.loArgb != loK || slot.midArgb != midK
            || slot.hiArgb != hiK || slot.contentArgb != conK)
        {
            slot.gen         = gNow;
            slot.loArgb      = loK;
            slot.midArgb     = midK;
            slot.hiArgb      = hiK;
            slot.contentArgb = conK;
            slot.valid       = true;
            for (int i = 0; i < kSteps; ++i)
            {
                const float u = (float) i / (float) (kSteps - 1);
                slot.table[i] = (u <= 0.5f)
                                    ? PinkXP::interpolateOkLab (r.lo,  r.mid, u * 2.0f)
                                    : PinkXP::interpolateOkLab (r.mid, r.hi,  (u - 0.5f) * 2.0f);
                slot.contourTable[i] = PinkXP::Craft::readableAccentOn (slot.table[i], PinkXP::content, 4.5f);
            }
        }

        const float v = juce::jlimit (0.0f, 1.0f, value);
        const int   k = juce::jlimit (0, kSteps - 1,
                                      juce::roundToInt (v * (float) (kSteps - 1)));
        return readableContour ? slot.contourTable[k] : slot.table[k];
    }

    juce::Colour sampleRamp (const SideRamp& r, float value)
    {
        return sampleRampImpl (r, value, false);
    }

    juce::Colour sampleRampContour (const SideRamp& r, float value)
    {
        return sampleRampImpl (r, value, true);
    }

    // pan: +1 = 全左（主色），-1 = 全右（accent2）；value: 0..1 能量。
    //   使用 OKLCH 极坐标 interpolateVivid 绕过灰心，避免居中声像（pan≈0）变成灰泥团。
    //   按 (appearanceGen, leftRamp.lo/mid/hi, rightRamp.lo/mid/hi, content) 预烘焙 33×17 二维 LUT，
    //   每帧数百频段纯数组查表（0 次 pow/cbrt/atan2/cos/sin）。
    struct StereoMapPanLut
    {
        static constexpr int kWSteps   = 33;
        static constexpr int kValSteps = 17;

        bool         built        = false;
        juce::uint32 gen          = 0;
        juce::uint32 leftLoArgb   = 0;
        juce::uint32 leftMidArgb  = 0;
        juce::uint32 leftHiArgb   = 0;
        juce::uint32 rightLoArgb  = 0;
        juce::uint32 rightMidArgb = 0;
        juce::uint32 rightHiArgb  = 0;
        juce::uint32 contentArgb  = 0;
        juce::Colour table[kWSteps][kValSteps];
        juce::Colour contourTable[kWSteps][kValSteps];

        void ensureBuilt (const SideRamp& leftRamp, const SideRamp& rightRamp)
        {
            const auto gNow = PinkXP::getAppearanceGeneration();
            const auto lLo  = leftRamp.lo.getARGB();
            const auto lMid = leftRamp.mid.getARGB();
            const auto lHi  = leftRamp.hi.getARGB();
            const auto rLo  = rightRamp.lo.getARGB();
            const auto rMid = rightRamp.mid.getARGB();
            const auto rHi  = rightRamp.hi.getARGB();
            const auto cKey = PinkXP::content.getARGB();
            if (built && gen == gNow
                && leftLoArgb == lLo && leftMidArgb == lMid && leftHiArgb == lHi
                && rightLoArgb == rLo && rightMidArgb == rMid && rightHiArgb == rHi
                && contentArgb == cKey)
                return;

            built        = true;
            gen          = gNow;
            leftLoArgb   = lLo;
            leftMidArgb  = lMid;
            leftHiArgb   = lHi;
            rightLoArgb  = rLo;
            rightMidArgb = rMid;
            rightHiArgb  = rHi;
            contentArgb  = cKey;

            juce::Colour colL[kValSteps];
            juce::Colour colR[kValSteps];
            for (int iv = 0; iv < kValSteps; ++iv)
            {
                const float v = (float) iv / (float) (kValSteps - 1);
                colL[iv] = sampleRamp (leftRamp,  v);
                colR[iv] = sampleRamp (rightRamp, v);
            }

            for (int iw = 0; iw < kWSteps; ++iw)
            {
                const float w = (float) iw / (float) (kWSteps - 1);
                for (int iv = 0; iv < kValSteps; ++iv)
                {
                    const auto c = PinkXP::Craft::interpolateVivid (colR[iv], colL[iv], w);
                    table[iw][iv]        = c;
                    contourTable[iw][iv] = PinkXP::Craft::readableAccentOn (c, PinkXP::content, 4.5f);
                }
            }
        }
    };

    juce::Colour stereoMapColourImpl (const SideRamp& leftRamp, const SideRamp& rightRamp,
                                      float pan, float value, bool readableContour)
    {
        thread_local StereoMapPanLut lut;
        lut.ensureBuilt (leftRamp, rightRamp);

        const float v = juce::jlimit (0.0f, 1.0f, value);
        const float w = juce::jlimit (0.0f, 1.0f,
                                      0.5f + juce::jlimit (-1.0f, 1.0f, pan) * 1.4f);
        const int iw = juce::jlimit (0, StereoMapPanLut::kWSteps - 1,
                                     juce::roundToInt (w * (float) (StereoMapPanLut::kWSteps - 1)));
        const int iv = juce::jlimit (0, StereoMapPanLut::kValSteps - 1,
                                     juce::roundToInt (v * (float) (StereoMapPanLut::kValSteps - 1)));
        return readableContour ? lut.contourTable[iw][iv] : lut.table[iw][iv];
    }

    juce::Colour stereoMapColour (const SideRamp& leftRamp, const SideRamp& rightRamp,
                                  float pan, float value)
    {
        return stereoMapColourImpl (leftRamp, rightRamp, pan, value, false);
    }

    // ==========================================================
    // MONO 抵消模式的色阶：0（兼容）→ 0.5（部分损失）→ 1（严重抵消）
    //   低端混向画布（贴底的"没问题"频段自然沉入背景），高端落到主题的
    //   danger 色（语义色：过载/危险），并按画布明暗做加深/提亮。
    // ==========================================================
    SideRamp makeSeverityRamp (y2k::palette::PaletteId colorMode)
    {
        const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);

        // Keep heavy cancellation distinctly red in every palette.
        SideRamp r;
        r.lo  = PinkXP::interpolateOkLab (PinkXP::ok, PinkXP::content, darkCanvas ? 0.52f : 0.45f);
        r.mid = PinkXP::warn;
        if (colorMode != y2k::palette::PaletteId::theme && colorMode != y2k::palette::PaletteId::studio)
        {
            r.lo  = y2k::palette::samplePalette (colorMode, .36f, ! darkCanvas);
            r.mid = y2k::palette::samplePalette (colorMode, .76f, ! darkCanvas);
        }
        r.hi  = PinkXP::interpolateOkLab (PinkXP::danger,
                                          darkCanvas ? PinkXP::hl : PinkXP::ink,
                                          0.22f);
        return r;
    }

    constexpr float kLiveTraceWidth = 2.0f;
    constexpr float kReadingGate = 0.02f;

    float readingEnergy (float strength, bool pan) noexcept
    {
        return std::pow (strength, pan ? 0.92f : 0.88f);
    }

    // Decorative nodes belong behind the continuous reading. Keep their spacing in
    // screen units so a dense FFT does not turn the line into overlapping beads.
    template <typename Fill, typename Node>
    void drawTraceDetails (const std::vector<juce::Point<float>>& points,
                           const std::vector<juce::Colour>& colours,
                           const std::vector<juce::Colour>& fill,
                           Fill drawFill, Node drawNode)
    {
        if (! fill.empty())
        {
            for (size_t i = 0; i < fill.size(); ++i)
                if (! fill[i].isTransparent())
                    drawFill (points[i], points[i + 1], fill[i]);
            return;
        }

        const auto spacing = (points.back().x - points.front().x) / (float) (points.size() - 1);
        const auto step = (size_t) juce::jmax (3, juce::roundToInt (16.0f / spacing));
        for (size_t i = 0; i < points.size(); i += step)
            if (! colours[i].isTransparent())
                drawNode (points[i].x, points[i].y, colours[i]);
    }

    void appendFilledBand (std::vector<float>& v,
                           float xA, float yA, float xB, float yB, float baseY,
                           juce::Colour c)
    {
        const float r = c.getFloatRed(), g = c.getFloatGreen(),
                    b = c.getFloatBlue(), a = c.getFloatAlpha();

        const float pts[6][2] = { { xA, baseY }, { xB, baseY }, { xB, yB },
                                  { xA, baseY }, { xB, yB },   { xA, yA } };
        for (auto& p : pts)
        {
            v.push_back (p[0]); v.push_back (p[1]);
            v.push_back (r);    v.push_back (g);
            v.push_back (b);    v.push_back (a);
        }
    }
}

StereoMapModule::StereoMapModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::stereoMap), hub (h)
{
    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.addFrameListener (this);

    setMinSize (96, 80);
    setDefaultSize (384, 240);
    setTitleText ("Stereo Map");
    setControlPanelEnabled (true);   // v3.1：PAN/MONO 模式切换与 FFT scale 都在参数面板里

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        settledSilent_   = false;
        glStaticBgDirty_ = true;
        buildGlSnapshot();
        repaint();
    });
}

StereoMapModule::~StereoMapModule()
{
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken);
        themeSubToken = -1;
    }

    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Spectrum);
}

void StereoMapModule::setMode (Mode m)
{
    if (mode == m)
        return;

    mode = m;
    settledSilent_   = false;
    glStaticBgDirty_ = true;

    // 切入 MONO 时丢掉旧缓存，第一帧直接对齐目标值：
    //   否则曲线会从上一轮（可能是几分钟前）的遗留值慢慢爬过来。
    if (mode == Mode::cancel)
        cancelByBand.clear();

    buildGlSnapshot();
    repaint();
}

void StereoMapModule::setFftMode (FftMode m)
{
    if (fftMode == m)
        return;

    fftMode        = m;
    settledSilent_ = false;
    panByBand.clear();
    strengthByBand.clear();
    levelDbByBand.clear();
    cancelByBand.clear();
    peakPanByBand.clear();
    peakCancelByBand.clear();

    buildGlSnapshot();
    repaint();
}

AnalyserHub::FftSpec StereoMapModule::activeFftSpec() const noexcept
{
    switch (fftMode)
    {
        case FftMode::fastPan1k: return AnalyserHub::FftSpec::fixed (1024);
        case FftMode::studio2k:  return AnalyserHub::FftSpec::fixed (2048);
        case FftMode::subMono8k: return AnalyserHub::FftSpec::fixed (8192);
        case FftMode::multiRes:
        default:                 return AnalyserHub::FftSpec::multiRes();
    }
}

void StereoMapModule::setFftScale (y2k::fscale::Scale s)
{
    if (fftScale == s)
        return;

    fftScale         = s;
    settledSilent_   = false;
    glStaticBgDirty_ = true;

    // 每个频段对应的频率变了：平滑缓存全部作废，第一帧直接对齐目标
    panByBand.clear();
    strengthByBand.clear();
    levelDbByBand.clear();
    cancelByBand.clear();
    peakPanByBand.clear();
    peakCancelByBand.clear();

    buildGlSnapshot();
    repaint();
}

float StereoMapModule::activeMinFreqHz() const noexcept
{
    switch (freqRange)
    {
        case FreqRange::music: return 30.0f;
        case FreqRange::vocal: return 80.0f;
        case FreqRange::bass:  return 20.0f;
        case FreqRange::full:
        default:               return kMinFreq;
    }
}

float StereoMapModule::activeMaxFreqHz() const noexcept
{
    switch (freqRange)
    {
        case FreqRange::music: return 12000.0f;
        case FreqRange::vocal: return 8000.0f;
        case FreqRange::bass:  return 1000.0f;
        case FreqRange::full:
        default:               return kMaxFreq;
    }
}

void StereoMapModule::setVisualStyle (VisualStyle s)
{
    if (visualStyle == s) return;
    visualStyle = s;
    settledSilent_ = false;
    buildGlSnapshot();
    repaint();
}

void StereoMapModule::setFreqRange (FreqRange r)
{
    if (freqRange == r) return;
    freqRange = r;
    settledSilent_   = false;
    glStaticBgDirty_ = true;
    panByBand.clear();
    strengthByBand.clear();
    levelDbByBand.clear();
    cancelByBand.clear();
    peakPanByBand.clear();
    peakCancelByBand.clear();
    buildGlSnapshot();
    repaint();
}

void StereoMapModule::setSmoothing (float mult)
{
    smoothingScale = juce::jlimit (0.2f, 3.0f, mult);
}

void StereoMapModule::setPlotOrientation (int direction, bool reverse)
{
    direction = juce::jlimit (0, 3, direction);
    if (displayDirection == direction && reverseFrequency == reverse)
        return;

    displayDirection = direction;
    reverseFrequency = reverse;
    settledSilent_   = false;
    glStaticBgDirty_ = true;
    buildGlSnapshot();
    repaint();
}

void StereoMapModule::setPeakHold (bool on)
{
    if (peakHoldEnabled == on) return;
    peakHoldEnabled = on;
    settledSilent_  = false;
    if (! peakHoldEnabled)
    {
        peakPanByBand.clear();
        peakCancelByBand.clear();
    }
    buildGlSnapshot();
    repaint();
}

void StereoMapModule::setCancelScalePct (float pct)
{
    cancelFullScale = juce::jlimit (0.20f, 1.00f, pct * 0.01f);
    settledSilent_  = false;
    buildGlSnapshot();
    repaint();
}

void StereoMapModule::setShowGrid (bool on)
{
    if (showGrid == on) return;
    showGrid         = on;
    settledSilent_   = false;
    glStaticBgDirty_ = true;
    buildGlSnapshot();
    repaint();
}

void StereoMapModule::setShowLabels (bool on)
{
    if (showLabels == on) return;
    showLabels       = on;
    settledSilent_   = false;
    glStaticBgDirty_ = true;
    buildGlSnapshot();
    repaint();
}

void StereoMapModule::setColorMode (y2k::palette::PaletteId m)
{
    if (colorMode == m) return;
    colorMode        = m;
    settledSilent_   = false;
    glStaticBgDirty_ = true;
    buildGlSnapshot();
    repaint();
}

juce::ValueTree StereoMapModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");
    s.setProperty ("mode", mode == Mode::cancel ? "cancel" : "pan", nullptr);
    s.setProperty ("fftMode", (int) fftMode, nullptr);
    s.setProperty ("fftScale", (int) fftScale, nullptr);
    s.setProperty ("style", (int) visualStyle, nullptr);
    s.setProperty ("freqRange", (int) freqRange, nullptr);
    s.setProperty ("direction", displayDirection, nullptr);
    s.setProperty ("freqOrder", (int) reverseFrequency, nullptr);
    s.setProperty ("smoothing", (double) smoothingScale, nullptr);
    s.setProperty ("peakHold", peakHoldEnabled, nullptr);
    s.setProperty ("cancelScale", (double) (cancelFullScale * 100.0f), nullptr);
    s.setProperty ("showGrid", showGrid, nullptr);
    s.setProperty ("showLabels", showLabels, nullptr);
    y2k::palette::savePaletteId (s, "paletteId", colorMode);
    return s;
}

void StereoMapModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    setPlotOrientation ((int) state.getProperty ("direction", 0), (int) state.getProperty ("freqOrder", 0) > 0);
    if (state.hasProperty ("mode"))
        setMode (state.getProperty ("mode").toString() == "cancel" ? Mode::cancel : Mode::pan);
    if (state.hasProperty ("fftMode"))
        setFftMode ((FftMode) juce::jlimit (0, 3, (int) state.getProperty ("fftMode")));
    if (state.hasProperty ("fftScale"))
        setFftScale (y2k::fscale::fromIndex ((int) state.getProperty ("fftScale")));
    if (state.hasProperty ("style"))
        setVisualStyle ((VisualStyle) juce::jlimit (0, 2, (int) state.getProperty ("style")));
    if (state.hasProperty ("freqRange"))
        setFreqRange ((FreqRange) juce::jlimit (0, 3, (int) state.getProperty ("freqRange")));
    if (state.hasProperty ("smoothing"))
        setSmoothing ((float) (double) state.getProperty ("smoothing"));
    if (state.hasProperty ("peakHold"))
        setPeakHold ((bool) state.getProperty ("peakHold"));
    if (state.hasProperty ("cancelScale"))
        setCancelScalePct ((float) (double) state.getProperty ("cancelScale"));
    if (state.hasProperty ("showGrid"))
        setShowGrid ((bool) state.getProperty ("showGrid"));
    if (state.hasProperty ("showLabels"))
        setShowLabels ((bool) state.getProperty ("showLabels"));
    y2k::palette::PaletteId loadedColor = y2k::palette::PaletteId::theme;
    if (y2k::palette::loadPaletteId (state, "paletteId", loadedColor))
        setColorMode (loadedColor);

    refreshControlPanel();
}

void StereoMapModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("mode", "Map mode",
        { "Pan", "Mono check" },
        "Pan shows the stereo position of each band. Mono check shows how much survives a mono mix.")
        .in ("View"));
    out.push_back (ParamDef::choice ("style", "Visual style",
        { "Curve", "Fill", "Columns" },
        "Curve, filled ribbon or separate bars for each frequency band.")
        .in ("View"));
    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
        y2k::palette::levelMeterLabels(),
        "Colour the stereo image or mono loss. Severe cancellation stays red.")
        .in ("View"));
    out.push_back (ParamDef::slider ("smoothing", "Response speed", 0.2, 3.0, 0.1, " x",
        "Controls how fast the stereo curve responds. Lower smooths jitter; higher catches fast panning moves.")
        .in ("View"));
    out.push_back (ParamDef::toggle ("peakHold", "Peak envelope",
        "Keep a slowly decaying outline of the widest stereo spread or worst mono cancellation per band.")
        .in ("View"));
    out.push_back (ParamDef::slider ("cancelScale", "Mono sensitivity", 20.0, 100.0, 5.0, " %",
        "Cancellation at full scale. Lower values reveal smaller phase losses.")
        .in ("View").when ([this] { return mode == Mode::cancel; }));

    out.push_back (ParamDef::choice ("direction", "Display direction",
        { "Upwards", "Downwards", "Leftwards", "Rightwards" },
        "Choose which edge represents L in Pan or 100% in Mono check.").in ("Axis"));
    out.push_back (ParamDef::choice ("freqOrder", "Frequency order",
        { "Low to high", "High to low" },
        "Choose whether frequencies rise or fall from left to right or bottom to top.").in ("Axis"));
    out.push_back (ParamDef::choice ("fftMode", "FFT mode",
        { "Multi-Res", "Fast Pan 1K", "Studio 2K", "Sub-Mono 8K" },
        "Multi-Res: phase-matched multi-band windows (accurate low-end mono check + fast high-frequency pan tracking). "
        "1K-8K: matched stereo windows from rapid auto-pan tracking to surgical sub-bass phase inspection.")
        .in ("Axis"));
    out.push_back (ParamDef::choice ("fftScale", "FFT scale",
        { "Log", "Mel", "Linear" },
        "How frequency is laid out along the frequency axis. Log gives every octave equal room, "
        "Mel follows pitch perception, Linear gives equal Hz per pixel.").in ("Axis"));
    out.push_back (ParamDef::choice ("freqRange", "Freq range",
        { "Full", "Music", "Vocal", "Bass" },
        "Zooms the frequency view: Full (20-20k Hz), Music (30-12k Hz), Vocal (80-8k Hz), or Bass (20-1k Hz).")
        .in ("Axis"));
    out.push_back (ParamDef::toggle ("showGrid", "Grid",
        "Show reference lines and the frequency grid.")
        .in ("Axis"));
    out.push_back (ParamDef::toggle ("showLabels", "Labels",
        "Show L/C/R, mono %, and frequency labels. Turn OFF for a larger borderless stereo map.")
        .in ("Axis"));
}

double StereoMapModule::getParamValue (const juce::String& id) const
{
    if (id == "mode")        return mode == Mode::cancel ? 1.0 : 0.0;
    if (id == "style")       return (double) (int) visualStyle;
    if (id == "colorMode")   return (double) y2k::palette::indexInRoster (y2k::palette::levelMeterRoster().data(), y2k::palette::kLevelMeterCount, colorMode, 0);
    if (id == "smoothing")   return (double) smoothingScale;
    if (id == "peakHold")    return peakHoldEnabled ? 1.0 : 0.0;
    if (id == "cancelScale") return (double) (cancelFullScale * 100.0f);
    if (id == "fftMode")     return (double) (int) fftMode;
    if (id == "fftScale")    return (double) (int) fftScale;
    if (id == "freqRange")   return (double) (int) freqRange;
    if (id == "direction")   return displayDirection;
    if (id == "freqOrder")   return reverseFrequency ? 1.0 : 0.0;
    if (id == "showGrid")    return showGrid ? 1.0 : 0.0;
    if (id == "showLabels")  return showLabels ? 1.0 : 0.0;
    return 0.0;
}

void StereoMapModule::setParamValue (const juce::String& id, double v)
{
    if      (id == "mode")        setMode (juce::roundToInt (v) == 1 ? Mode::cancel : Mode::pan);
    else if (id == "style")       setVisualStyle ((VisualStyle) juce::jlimit (0, 2, juce::roundToInt (v)));
    else if (id == "colorMode")   setColorMode (y2k::palette::paletteAtRoster (y2k::palette::levelMeterRoster().data(), y2k::palette::kLevelMeterCount, juce::roundToInt (v)));
    else if (id == "smoothing")   setSmoothing ((float) v);
    else if (id == "peakHold")    setPeakHold (v >= 0.5);
    else if (id == "cancelScale") setCancelScalePct ((float) v);
    else if (id == "fftMode")     setFftMode ((FftMode) juce::jlimit (0, 3, juce::roundToInt (v)));
    else if (id == "fftScale")    setFftScale (y2k::fscale::fromIndex (juce::roundToInt (v)));
    else if (id == "freqRange")   setFreqRange ((FreqRange) juce::jlimit (0, 3, juce::roundToInt (v)));
    else if (id == "direction")   setPlotOrientation (juce::roundToInt (v), reverseFrequency);
    else if (id == "freqOrder")   setPlotOrientation (displayDirection, v >= 0.5);
    else if (id == "showGrid")    setShowGrid (v >= 0.5);
    else if (id == "showLabels")  setShowLabels (v >= 0.5);
}

void StereoMapModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    // 尺寸守卫：只在画布尺寸变化时重建快照（避免 layout 每帧触发重建）
    if (glCanvasSizeChanged (getGlCanvasBounds (contentBounds)))
    {
        settledSilent_   = false;
        glStaticBgDirty_ = true;
        buildGlSnapshot();
    }
}

void StereoMapModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this)) return;
    if (! frame.has (AnalyserHub::Kind::Spectrum)) return;

    computeStereoMap (frame.dtSec);

    // Use the same nonlinear gate as the live trace, fill and bars. Settling
    // before the last faint band disappears leaves that frame on the GPU.
    float strongest = 0.0f;
    for (float s : strengthByBand)
    {
        strongest = juce::jmax (strongest, s);
        if (strongest >= kReadingGate)
            break;
    }
    bool anyVisibleSignal = strongest >= kReadingGate
                         || (strongest > 0.0f && readingEnergy (strongest, mode == Mode::pan) >= kReadingGate);
    if (! anyVisibleSignal && peakHoldEnabled)
    {
        if (mode == Mode::pan)
        {
            for (float p : peakPanByBand)
                if (std::abs (p) >= 1.0e-3f) { anyVisibleSignal = true; break; }
        }
        else
        {
            for (float c : peakCancelByBand)
                if (c >= 1.0e-3f) { anyVisibleSignal = true; break; }
        }
    }

    if (! anyVisibleSignal && ! hoverActive)
    {
        if (settledSilent_)
            return;
        settledSilent_ = true;
        buildGlSnapshot();
        if (! requestGlFrameOnly())
            repaintFrameContent();
        return;
    }

    settledSilent_ = false;
    buildGlSnapshot();
    if (! requestGlFrameOnly())
        repaintFrameContent();
}

void StereoMapModule::computeStereoMap (float dtSec)
{
    const int bandCount = juce::jlimit (96, 512, cachedBandCount > 0 ? cachedBandCount : 256);
    const float fLo = activeMinFreqHz();
    const float fHi = activeMaxFreqHz();
    const auto fftSpec = activeFftSpec();
    hub.getSpectrumMagnitudesBlendedLR (magsL, magsR, bandCount, fLo, fHi, false, fftScale, fftSpec);
    if (magsL.size() != bandCount || magsR.size() != bandCount)
        return;

    const bool wantCancel = (mode == Mode::cancel);
    if (wantCancel)
    {
        hub.getSpectrumMagnitudesBlended (magsM, bandCount, fLo, fHi, false, fftScale, fftSpec);
        if (magsM.size() != bandCount)
            return;
    }

    if (bandCoeffsCount_ != bandCount
        || bandCoeffsFLo_ != fLo
        || bandCoeffsFHi_ != fHi
        || bandCoeffsScale_ != fftScale)
    {
        bandCoeffs_.resize ((size_t) bandCount);
        for (int i = 0; i < bandCount; ++i)
        {
            const float t    = (bandCount > 1) ? (float) i / (float) (bandCount - 1) : 0.0f;
            const float sqT  = std::sqrt (t);
            const float freq = freqAt (t);
            const float gate = juce::jmap (sqT, 0.006f, 0.002f);
            auto& bc         = bandCoeffs_[(size_t) i];
            bc.visDb          = visibilityDb (freq);
            bc.floorDb        = blackFloorDb (t);
            bc.expStrength    = juce::jmap (sqT, 1.0f, 0.78f);
            bc.expLevelAct    = juce::jmap (sqT, 1.05f, 0.70f);
            bc.gate           = gate;
            bc.invOneMinusGate = 1.0f / juce::jmax (1.0e-4f, 1.0f - gate);
            bc.expRelAct      = juce::jmap (sqT, 0.85f, 0.45f);
            bc.actFloorMul    = juce::jmap (sqT, 0.42f, 0.18f);
            bc.panBoost       = juce::jmap (sqT, 1.02f, 1.25f);
            bc.strengthFloor  = juce::jmap (sqT, 0.32f, 0.74f);
        }
        bandCoeffsCount_ = bandCount;
        bandCoeffsFLo_   = fLo;
        bandCoeffsFHi_   = fHi;
        bandCoeffsScale_ = fftScale;
    }

    targetPanScratch_.assign ((size_t) bandCount, 0.0f);
    targetStrengthScratch_.assign ((size_t) bandCount, 0.0f);
    targetLevelDbScratch_.assign ((size_t) bandCount, -100.0f);
    targetCancelScratch_.assign ((size_t) bandCount, 0.0f);
    auto& targetPan      = targetPanScratch_;
    auto& targetStrength = targetStrengthScratch_;
    auto& targetLevelDb  = targetLevelDbScratch_;
    auto& targetCancel   = targetCancelScratch_;

    // 相对门限基于原始幅度，不吃 slope，避免低频被视觉补偿反向压制。
    float framePeakRaw = 0.0f;
    for (int i = 0; i < bandCount; ++i)
    {
        const float lRaw = juce::jmax (0.0f, magsL.getUnchecked (i));
        const float rRaw = juce::jmax (0.0f, magsR.getUnchecked (i));
        framePeakRaw = juce::jmax (framePeakRaw, juce::jmax (lRaw, rRaw));
    }

    constexpr float kPanFullScaleDb = 6.0206f; // 2:1 比值（L=2R 或 R=2L）映射到满幅

    for (int i = 0; i < bandCount; ++i)
    {
        const auto& bc   = bandCoeffs_[(size_t) i];
        const float lRaw = juce::jmax (0.0f, magsL.getUnchecked (i));
        const float rRaw = juce::jmax (0.0f, magsR.getUnchecked (i));
        const float signalRaw = juce::jmax (lRaw, rRaw);

        // 满值映射：L/R 或 R/L = 2 时到达图表上下边界。
        const float lrDb = 20.0f * std::log10 ((lRaw + 1.0e-8f) / (rRaw + 1.0e-8f));
        const float rawPan = juce::jlimit (-1.0f, 1.0f, lrDb / kPanFullScaleDb);

        // 一次计算原始 dBFS，同时供可见度与非线性阻尼复用
        const float dbRaw = 20.0f * std::log10 (juce::jmax (1.0e-8f, signalRaw));
        const float dbVis = dbRaw + bc.visDb;
        const float floorDb = bc.floorDb;
        float strength = juce::jlimit (0.0f, 1.0f, (dbVis - floorDb) / (0.0f - floorDb));
        strength = std::pow (strength, bc.expStrength);

        // 非线性阻尼：频带达到 -25 dB 后直接取消阻尼。
        float levelActivity = 1.0f;
        if (dbRaw < -25.0f)
        {
            const float x = juce::jlimit (0.0f, 1.0f, (dbRaw + 80.0f) / 55.0f); // -80..-25 -> 0..1
            levelActivity = std::pow (x, bc.expLevelAct);
        }

        // 相对主峰门（弱带降噪），不在强带上制造额外阻尼。
        float rel = (framePeakRaw > 1.0e-8f) ? (signalRaw / framePeakRaw) : 0.0f;
        rel = juce::jlimit (0.0f, 1.0f, (rel - bc.gate) * bc.invOneMinusGate);
        const float relActivity = std::pow (rel, bc.expRelAct);

        // 方向可信度下限：仅在真实可听信号（> -70 dBFS，于 -52 dBFS 满置信）存在时生效
        const float presenceGate = juce::jlimit (0.0f, 1.0f, (dbRaw + 70.0f) / 18.0f);
        const float panConfidence = juce::jlimit (0.0f, 1.0f, std::abs (lrDb) / kPanFullScaleDb)
                                  * (presenceGate * presenceGate);
        const float activityFloor = bc.actFloorMul * panConfidence;

        float activityFinal = juce::jmax (levelActivity * relActivity, activityFloor);
        if (dbRaw >= -25.0f)
            activityFinal = 1.0f;

        targetPan[(size_t) i] = juce::jlimit (-1.0f, 1.0f, rawPan * activityFinal * bc.panBoost);
        targetStrength[(size_t) i] = strength * juce::jmax (bc.strengthFloor * presenceGate, activityFinal);
        targetLevelDb[(size_t) i] = juce::jlimit (-100.0f, 0.0f, dbRaw);

        if (wantCancel)
        {
            const float midMag = juce::jmax (0.0f, magsM.getUnchecked (i)) * 2.0f;
            const float refMag = std::sqrt (lRaw * lRaw + rRaw * rRaw);
            const float coh = (refMag > 1.0e-6f) ? (midMag / refMag) : 1.0f;
            const float rawCancel = juce::jlimit (0.0f, 1.0f, 1.0f - coh);
            targetCancel[(size_t) i] = rawCancel * (presenceGate * presenceGate);
        }
    }

    // 能量加权 3 抽头空间去毛刺：强信号频段保持 100% 锐利定位，仅平滑弱谷边缘的单列孤立噪点
    if (bandCount >= 5)
    {
        smoothPanScratch_.assign (targetPan.begin(), targetPan.end());
        if (wantCancel)
            smoothCancelScratch_.assign (targetCancel.begin(), targetCancel.end());
        for (int i = 1; i < bandCount - 1; ++i)
        {
            const float w0 = 0.05f + targetStrength[(size_t) (i - 1)];
            const float w1 = (0.05f + targetStrength[(size_t) i]) * 2.6f;
            const float w2 = 0.05f + targetStrength[(size_t) (i + 1)];
            const float wSum = w0 + w1 + w2;
            smoothPanScratch_[(size_t) i] = (w0 * targetPan[(size_t) (i - 1)]
                                           + w1 * targetPan[(size_t) i]
                                           + w2 * targetPan[(size_t) (i + 1)]) / wSum;
            if (wantCancel)
            {
                smoothCancelScratch_[(size_t) i] = (w0 * targetCancel[(size_t) (i - 1)]
                                                  + w1 * targetCancel[(size_t) i]
                                                  + w2 * targetCancel[(size_t) (i + 1)]) / wSum;
            }
        }
        targetPan.swap (smoothPanScratch_);
        if (wantCancel)
            targetCancel.swap (smoothCancelScratch_);
    }

    const bool sizeMismatch   = ((int) panByBand.size() != bandCount)
                             || ((int) strengthByBand.size() != bandCount)
                             || ((int) levelDbByBand.size() != bandCount);
    const bool cancelMismatch = ((int) cancelByBand.size() != bandCount);

    if (sizeMismatch)
    {
        panByBand      = targetPan;
        strengthByBand = targetStrength;
        levelDbByBand  = targetLevelDb;
    }
    if (cancelMismatch)
        cancelByBand = wantCancel ? targetCancel
                                  : std::vector<float> ((size_t) bandCount, 0.0f);

    if (sizeMismatch || cancelMismatch)
        return;

    const float modeSpeedMul = (fftMode == FftMode::fastPan1k) ? 1.35f
                             : (fftMode == FftMode::subMono8k) ? 0.85f
                                                               : 1.05f;
    const float dt = juce::jmax (0.0f, dtSec) * smoothingScale * modeSpeedMul;
    const float dtRelease = bulletTimeActive ? dt / kBulletTimeSlowdown : dt;
    const float alphaUp   = juce::jlimit (0.04f, 0.78f, dt * 12.0f);
    const float alphaDown = bulletTimeActive ? juce::jlimit (0.002f, 0.58f, dtRelease * 12.0f) : alphaUp;
    const float alphaUpC   = juce::jlimit (0.03f, 0.65f, dt * 8.0f);
    const float alphaDownC = bulletTimeActive ? juce::jlimit (0.0015f, 0.40f, dtRelease * 8.0f) : alphaUpC;

    auto follow = [] (float cur, float target, float aUp, float aDown) noexcept
    {
        return (target > cur) ? cur + (target - cur) * aUp
                              : cur + (target - cur) * aDown;
    };

    const float alphaPan = bulletTimeActive ? juce::jlimit (0.002f, 0.58f, dtRelease * 12.0f) : alphaUp;

    if (peakHoldEnabled)
    {
        if ((int) peakPanByBand.size() != bandCount)    peakPanByBand.assign ((size_t) bandCount, 0.0f);
        if ((int) peakCancelByBand.size() != bandCount) peakCancelByBand.assign ((size_t) bandCount, 0.0f);
    }
    const float peakDecay = std::exp (-juce::jmax (0.0f, dtSec) / (bulletTimeActive ? 40.0f : 1.6f));

    for (int i = 0; i < bandCount; ++i)
    {
        panByBand[(size_t) i]      += (targetPan[(size_t) i] - panByBand[(size_t) i]) * alphaPan;
        strengthByBand[(size_t) i] = follow (strengthByBand[(size_t) i], targetStrength[(size_t) i], alphaUp,  alphaDown);
        levelDbByBand[(size_t) i]  = follow (levelDbByBand[(size_t) i],  targetLevelDb[(size_t) i],  alphaUp,  alphaDown);
        if (wantCancel)
            cancelByBand[(size_t) i] = follow (cancelByBand[(size_t) i], targetCancel[(size_t) i],   alphaUpC, alphaDownC);

        if (peakHoldEnabled)
        {
            const float curP = panByBand[(size_t) i];
            float& pkP = peakPanByBand[(size_t) i];
            pkP = (std::abs (curP) >= std::abs (pkP)) ? curP : (pkP * peakDecay);

            if (wantCancel)
            {
                const float curC = cancelByBand[(size_t) i];
                float& pkC = peakCancelByBand[(size_t) i];
                pkC = (curC >= pkC) ? curC : (pkC * peakDecay);
            }
        }
    }
}

juce::Rectangle<int> StereoMapModule::canvasFromContent (juce::Rectangle<int> contentBounds) noexcept
{
    // 画布占满内容区，与波形历史/示波器/语谱图零白边对齐
    return contentBounds;
}

juce::Rectangle<int> StereoMapModule::canvasBounds() const
{
    return canvasFromContent (getContentBounds());
}

juce::Rectangle<int> StereoMapModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return canvasFromContent (contentBounds);
}

juce::Rectangle<int> StereoMapModule::getPlotBounds (juce::Rectangle<int> canvas) const
{
    if (! showLabels || ! hasStereoMapLabelRoom (canvas))
        return canvas.reduced (6, 6);
    return canvas.reduced (26, 12).withTrimmedBottom (14);
}

bool StereoMapModule::prepareLiveTrace (juce::Rectangle<int> plot) const
{
    const bool pan = mode == Mode::pan;
    const auto& values = pan ? panByBand : cancelByBand;
    const auto n = values.size();
    if (n < 2 || n != strengthByBand.size() || plot.isEmpty())
        return false;

    const auto& tokens = PinkXP::getSkinTokens();
    const auto left = pan ? makeSideRamp (leftSideAnchor (colorMode)) : makeSeverityRamp (colorMode);
    const auto right = pan ? makeSideRamp (rightSideAnchor (colorMode)) : left;
    const float base = pan ? (float) plot.getCentreY() : (float) plot.getY() + 1.0f;
    const float scale = pan ? -(float) juce::jmax (1, plot.getHeight() / 2)
                            :  (float) juce::jmax (1, plot.getHeight() - 1);
    const float fillOpacity = (pan ? 0.42f : 0.56f) * tokens.areaFillAlphaScale;
    auto display = [&] (float v) { return pan ? juce::jlimit (-1.0f, 1.0f, v) : cancelToDisplay (v); };

    livePoints_.resize (n);
    liveColours_.resize (n);
    liveFill_.resize (! isThemeExclusive() && visualStyle == VisualStyle::fill ? n - 1 : 0);
    bool anyVisible = false;
    for (size_t i = 0; i < n; ++i)
    {
        const float x = juce::jmap ((float) i / (float) (n - 1), (float) plot.getX(), (float) plot.getRight());
        const float value = display (values[i]);
        livePoints_[i] = { x, base + value * scale };
        const float s = juce::jlimit (0.0f, 1.0f, strengthByBand[i]);
        const float a = readingEnergy (s, pan);

        // Retain the energy encoding of the area and the existing noise gate.
        // Only the live contour gets a readable colour and a faster fade-in.
        if (i < liveFill_.size())
        {
            const float mid = 0.5f * (value + display (values[i + 1]));
            const auto tint = pan ? stereoMapColour (left, right, mid, s) : sampleRamp (left, mid);
            liveFill_[i] = tint.withAlpha (a < kReadingGate ? 0.0f : a * fillOpacity);
        }
        const float fade = juce::jlimit (0.0f, 1.0f, (a - kReadingGate) * 10.0f);
        const auto contourCol = pan
                                    ? stereoMapColourImpl (left, right, value, juce::jmax (0.35f, s), true)
                                    : sampleRampContour (left, value);
        liveColours_[i] = contourCol.withAlpha (fade * (0.84f + 0.16f * a));
        anyVisible |= ! liveColours_[i].isTransparent();
    }
    return anyVisible;
}

void StereoMapModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;

    const auto canvas = canvasBounds();
    if (canvas.getWidth() < 40 || canvas.getHeight() < 30)
        return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool chromaKey   = tokens.isChromaKey;
    const bool greenScreen = PinkXP::isGreenScreenBackdrop();
    const bool pixelNodes  = tokens.pixelSnapped;
    const bool isChrome    = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool isGlass     = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool isNeon      = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool isCrt       = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const bool crtGlowNode = isCrt && ! greenScreen && tokens.glowIntensity > 0.0f;
    const bool neonGlowNode = isNeon && ! greenScreen && tokens.glowIntensity > 0.0f;
    const auto* peer = getPeer();
    const float scale = peer != nullptr ? (float) peer->getPlatformScaleFactor() : 1.0f;
    const float edgeWidth = 1.0f / juce::jmax (0.5f, scale);

    auto snap = beginGlSnapshot();
    auto drawPeakEnvelope = [&] (float alpha)
    {
        appendStyledPolyline (snap->vertices, pkPtsScratch_.data(), (int) pkPtsScratch_.size(),
                              PinkXP::ink.withAlpha (alpha), 1.1f, edgeWidth);
    };
    snap->canvasLocal  = canvas;
    snap->fxRect       = canvas;
    snap->snapToPixels = false;

    const y2k::PlotOrientation axes { getPlotBounds (canvas), displayDirection, reverseFrequency };
    const auto plot = axes.logicalBounds();
    cachedBandCount = juce::jmax (64, plot.getWidth());
    if (plot.getWidth() > 4 && plot.getHeight() > 4)
    {
        const juce::uint32 curAppGen = PinkXP::getAppearanceGeneration();
        if (glStaticBgDirty_
            || glStaticBgCanvas_    != canvas
            || glStaticBgAppGen_    != curAppGen
            || glStaticBgGrid_      != showGrid
            || glStaticBgLabels_    != showLabels
            || glStaticBgChroma_    != chromaKey
            || glStaticBgMode_      != mode
            || glStaticBgColor_     != colorMode
            || glStaticBgScale_     != fftScale
            || glStaticBgFreqRange_ != freqRange)
        {
            glStaticBgVerts_.clear();
            appendWellFrame (glStaticBgVerts_, canvas, PinkXP::content);
            const auto frameEnd = glStaticBgVerts_.size();

            const float x0 = (float) plot.getX();
            const float x1 = (float) plot.getRight();
            const float yTop = (float) plot.getY();
            const float yMid = (float) plot.getCentreY();
            const float yBot = (float) plot.getBottom();

            if (showGrid && ! chromaKey)
            {
                if (mode == Mode::pan)
                {
                    const SideRamp edgeL = makeSideRamp (leftSideAnchor (colorMode));
                    const SideRamp edgeR = makeSideRamp (rightSideAnchor (colorMode));

                    appendGridLine (glStaticBgVerts_, x0, yTop, x1, yTop, true, sampleRamp (edgeL, 0.62f));
                    appendGridLine (glStaticBgVerts_, x0, yMid, x1, yMid, true, PinkXP::ink);
                    appendGridLine (glStaticBgVerts_, x0, yBot, x1, yBot, true, sampleRamp (edgeR, 0.62f));
                }
                else
                {
                    const SideRamp sev = makeSeverityRamp (colorMode);

                    appendGridLine (glStaticBgVerts_, x0, yTop, x1, yTop, true, sampleRamp (sev, 0.10f));
                    appendGridLine (glStaticBgVerts_, x0, yMid, x1, yMid, true, PinkXP::ink);
                    appendGridLine (glStaticBgVerts_, x0, yBot, x1, yBot, true, sampleRamp (sev, 0.98f));
                }

                gridLinesScratch_.clear();
                gridLabelsScratch_.clear();
                gridFreqs (gridLinesScratch_, gridLabelsScratch_);
                const bool darkBg = PinkXP::content.getPerceivedBrightness() < 0.5f;
                const auto etchTickC = PinkXP::hl.interpolatedWith (PinkXP::ink, darkBg ? 0.25f : 0.40f)
                                           .withAlpha (darkBg ? 0.36f : 0.28f);
                const auto crtTickC  = PinkXP::sel.interpolatedWith (PinkXP::pink400, 0.40f).withAlpha (0.48f);
                const bool deviceGrid = PinkXP::Millennium::Scale::enabled() && plot.getWidth() >= 110;
                const auto deviceInk = deviceGrid ? PinkXP::readableInkOn (PinkXP::content).withAlpha (.44f) : juce::Colour();
                for (const float f : gridLinesScratch_)
                {
                    const float x = xForNorm (normFromFreq (f), plot);
                    appendGridLine (glStaticBgVerts_, x, yTop, x, yBot, false, PinkXP::pink300);
                    if (deviceGrid)
                        PinkXP::Millennium::Scale::mark (glStaticBgVerts_, x, mode == Mode::pan ? yMid : yTop, deviceInk);
                    else if (isChrome || isCrt)
                    {
                        const float halfH = isCrt ? 3.0f : 2.5f;
                        const float ty = (mode == Mode::pan) ? (yMid - halfH) : yTop;
                        appendQuad (glStaticBgVerts_, { std::floor (x), ty, 1.0f, halfH * 2.0f },
                                    isCrt ? crtTickC : etchTickC);
                    }
                }
            }

            // Keep the bevel in screen space. The cached grid is transformed only once.
            axes.orientVertices (glStaticBgVerts_, frameEnd);
            glStaticBgCanvas_    = canvas;
            glStaticBgAppGen_    = curAppGen;
            glStaticBgGrid_      = showGrid;
            glStaticBgLabels_    = showLabels;
            glStaticBgChroma_    = chromaKey;
            glStaticBgMode_      = mode;
            glStaticBgColor_     = colorMode;
            glStaticBgScale_     = fftScale;
            glStaticBgFreqRange_ = freqRange;
            glStaticBgDirty_     = false;
        }

        snap->vertices.assign (glStaticBgVerts_.begin(), glStaticBgVerts_.end());
        const int bgCount = (int) snap->vertices.size() / 6;
        if (bgCount > 0)
            snap->segments.push_back ({ 0, bgCount, Primitive::Triangles });

        auto emitCurveNode = [&] (float xPos, float yPos, juce::Colour nodeCol)
        {
            if (pixelNodes)
            {
                const float nx = std::floor (xPos) - 1.0f;
                const float ny = std::floor (yPos) - 1.0f;
                if (crtGlowNode)
                {
                    appendQuad (snap->vertices, { nx - 1.0f, ny - 1.0f, 5.0f, 5.0f },
                                nodeCol.withMultipliedAlpha (0.28f * tokens.glowIntensity));
                    appendQuad (snap->vertices, { nx - 1.0f, ny + 1.0f, 5.0f, 1.0f },
                                nodeCol.withMultipliedAlpha (0.55f));
                    appendQuad (snap->vertices, { nx + 1.0f, ny - 1.0f, 1.0f, 5.0f },
                                nodeCol.withMultipliedAlpha (0.55f));
                }
                appendQuad (snap->vertices, { nx, ny, 3.0f, 3.0f }, nodeCol);
                if (crtGlowNode)
                    appendQuad (snap->vertices, { nx + 1.0f, ny + 1.0f, 1.0f, 1.0f },
                                PinkXP::Craft::adaptiveNeonCore (nodeCol, 0.50f));
            }
            else if (isChrome)
            {
                // Millennium Chrome：精雕深切金属座圈 + OKLab 宝石芯 + 亮镜面中心销
                const float na = nodeCol.getFloatAlpha();
                appendDisc (snap->vertices, xPos, yPos, 2.05f,
                            PinkXP::dark.withAlpha (greenScreen ? 1.0f : na * 0.78f), 12);
                appendDisc (snap->vertices, xPos, yPos, 1.55f, nodeCol, 10);
                const float pinOff = greenScreen ? 0.0f : -0.25f;
                appendDisc (snap->vertices, xPos + pinOff, yPos + pinOff, 0.62f,
                            juce::Colours::white.withAlpha (greenScreen ? 1.0f : na * 0.88f), 8);
            }
            else if (isGlass)
            {
                // Frosted Glass：柔和晶莹水晶珠节点（柔光晕 + OKLab 水晶核 + 左上高光点）
                const float na = nodeCol.getFloatAlpha();
                if (! greenScreen)
                    appendDisc (snap->vertices, xPos, yPos, 2.10f, nodeCol.withAlpha (na * 0.18f), 10);
                appendDisc (snap->vertices, xPos, yPos, 1.48f, nodeCol, 10);
                if (! greenScreen)
                    appendDisc (snap->vertices, xPos - 0.35f, yPos - 0.35f, 0.55f,
                                juce::Colours::white.withAlpha (na * 0.74f), 8);
            }
            else if (isNeon)
            {
                // Neon Cyber：发光霓虹空心环节点 + 自适应亮芯中心点
                const float na = nodeCol.getFloatAlpha();
                if (neonGlowNode)
                    appendDisc (snap->vertices, xPos, yPos, 2.95f,
                                nodeCol.withMultipliedAlpha (0.30f * tokens.glowIntensity), 10);
                appendDisc (snap->vertices, xPos, yPos, 1.80f, nodeCol, 10);
                if (! greenScreen)
                    appendDisc (snap->vertices, xPos, yPos, 0.98f, PinkXP::dark.withAlpha (na * 0.90f), 8);
                appendDisc (snap->vertices, xPos, yPos, 0.52f,
                            PinkXP::Craft::adaptiveNeonCore (nodeCol, 0.58f), 8);
            }
            else
            {
                appendDisc (snap->vertices, xPos, yPos, 1.35f, nodeCol, 10);
            }
        };

        auto drawLiveTrace = [&] (float baseline)
        {
            if (! prepareLiveTrace (plot))
                return;

            // Replace only the live trace. Both map modes draw the held
            // envelope afterwards, including while the signal fades out.
            if (isThemeExclusive())
            {
                y2k::exclusive::map (snap->vertices, plot.toFloat(), baseline, livePoints_, liveColours_);
                return;
            }

            drawTraceDetails (livePoints_, liveColours_, liveFill_,
                [&] (juce::Point<float> a, juce::Point<float> b, juce::Colour tint)
                {
                    appendFilledBand (snap->vertices, a.x, a.y, b.x, b.y, baseline, tint);
                }, emitCurveNode);

            appendStyledPolyline (snap->vertices, livePoints_.data(), (int) livePoints_.size(),
                                  juce::Colours::white, kLiveTraceWidth, edgeWidth, liveColours_.data());
        };

        if (mode == Mode::pan)
        {
            const int n = (int) panByBand.size();
            if (n > 1)
            {
                const int start = (int) snap->vertices.size() / 6;
                const float cy = (float) plot.getCentreY();
                const float halfH = (float) juce::jmax (1, plot.getHeight() / 2);

                const SideRamp leftRamp  = makeSideRamp (leftSideAnchor (colorMode));
                const SideRamp rightRamp = makeSideRamp (rightSideAnchor (colorMode));

                if (! isThemeExclusive() && visualStyle == VisualStyle::bars)
                {
                    const int step = juce::jmax (2, n / juce::jmax (16, plot.getWidth() / 4));
                    const float barW = juce::jmax (1.5f, (float) plot.getWidth() / (float) (n / step + 1) - (float) tokens.defaultCellGapPx);
                    for (int i = 0; i < n; i += step)
                    {
                        const float t0  = (float) i / (float) (n - 1);
                        const float x   = juce::jmap (t0, (float) plot.getX(), (float) plot.getRight());
                        const float pan = juce::jlimit (-1.0f, 1.0f, panByBand[(size_t) i]);
                        const float s   = juce::jlimit (0.0f, 1.0f, strengthByBand[(size_t) i]);
                        const float a   = readingEnergy (s, true);
                        if (a < kReadingGate) continue;
                        const float y = cy - pan * halfH;
                        float bx = x - barW * 0.5f;
                        float bt = juce::jmin (cy, y);
                        float bw = barW;
                        float bh = juce::jmax (1.5f, std::abs (y - cy));
                        if (pixelNodes)
                        {
                            bx = std::floor (bx);
                            bt = std::floor (bt);
                            bw = juce::jmax (1.0f, std::round (bw));
                            bh = juce::jmax (2.0f, std::round (bh));
                        }
                        appendStyledBarCell (snap->vertices, { bx, bt, bw, bh },
                                             stereoMapColour (leftRamp, rightRamp, pan, s).withAlpha (chromaKey ? juce::jmin (1.0f, a + 0.25f) : a * 0.88f),
                                             true, 0.0f);
                    }
                }
                else
                    drawLiveTrace (cy);

                if (peakHoldEnabled && (int) peakPanByBand.size() == n)
                {
                    pkPtsScratch_.resize ((size_t) n);
                    for (int i = 0; i < n; ++i)
                    {
                        const float px = juce::jmap ((float) i / (float) (n - 1), (float) plot.getX(), (float) plot.getRight());
                        const float py = cy - juce::jlimit (-1.0f, 1.0f, peakPanByBand[(size_t) i]) * halfH;
                        pkPtsScratch_[(size_t) i] = { px, py };
                    }
                    drawPeakEnvelope (0.55f);
                }

                const int count = (int) snap->vertices.size() / 6 - start;
                if (count > 0)
                    snap->segments.push_back ({ start, count, Primitive::Triangles });
            }
        }
        else
        {
            const int n = (int) cancelByBand.size();
            if (n > 1)
            {
                const int start = (int) snap->vertices.size() / 6;
                const SideRamp sev = makeSeverityRamp (colorMode);
                const float baseY = (float) plot.getY() + 1.0f;
                const float spanH = (float) juce::jmax (1, plot.getHeight() - 1);

                if (! isThemeExclusive() && visualStyle == VisualStyle::bars)
                {
                    const int step = juce::jmax (2, n / juce::jmax (16, plot.getWidth() / 4));
                    const float barW = juce::jmax (1.5f, (float) plot.getWidth() / (float) (n / step + 1) - (float) tokens.defaultCellGapPx);
                    for (int i = 0; i < n; i += step)
                    {
                        const float t0 = (float) i / (float) (n - 1);
                        const float x  = juce::jmap (t0, (float) plot.getX(), (float) plot.getRight());
                        const float cA = cancelToDisplay (cancelByBand[(size_t) i]);
                        const float s  = juce::jlimit (0.0f, 1.0f, strengthByBand[(size_t) i]);
                        const float a  = readingEnergy (s, false);
                        if (a < kReadingGate) continue;
                        float bx = x - barW * 0.5f;
                        float by = baseY;
                        float bw = barW;
                        float bh = juce::jmax (1.5f, cA * spanH);
                        if (pixelNodes)
                        {
                            bx = std::floor (bx);
                            by = std::floor (by);
                            bw = juce::jmax (1.0f, std::round (bw));
                            bh = juce::jmax (2.0f, std::round (bh));
                        }
                        appendStyledBarCell (snap->vertices, { bx, by, bw, bh },
                                             sampleRamp (sev, cA).withAlpha (chromaKey ? juce::jmin (1.0f, a + 0.25f) : a * 0.82f),
                                             true, 0.0f);
                    }
                }
                else
                    drawLiveTrace (baseY);

                if (peakHoldEnabled && (int) peakCancelByBand.size() == n)
                {
                    pkPtsScratch_.resize ((size_t) n);
                    for (int i = 0; i < n; ++i)
                    {
                        const float px = juce::jmap ((float) i / (float) (n - 1), (float) plot.getX(), (float) plot.getRight());
                        const float py = baseY + cancelToDisplay (peakCancelByBand[(size_t) i]) * spanH;
                        pkPtsScratch_[(size_t) i] = { px, py };
                    }
                    drawPeakEnvelope (0.62f);
                }

                const int count = (int) snap->vertices.size() / 6 - start;
                if (count > 0)
                    snap->segments.push_back ({ start, count, Primitive::Triangles });
            }
        }
        axes.orientVertices (snap->vertices, glStaticBgVerts_.size());
    }

    if (snap->segments.empty())
        snap->segments.push_back ({ 0, (int) snap->vertices.size() / 6, Primitive::Triangles });

    publishGlSnapshot (std::move (snap));
}

void StereoMapModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    const auto screenPlot = getPlotBounds (canvas);
    const y2k::PlotOrientation axes { screenPlot, displayDirection, reverseFrequency };
    const auto plot = axes.logicalBounds();
    if (plot.getWidth() <= 8 || plot.getHeight() <= 8)
        return;

    // 绿幕：隐藏所有静态坐标轴/频率标签（悬停标尺仍保留）
    if (! PinkXP::isChromaKeySkin() && showLabels && hasStereoMapLabelRoom (canvas))
    {
        const auto axisInk = PinkXP::readableInkOn (PinkXP::content);
        // Map tick anchors, keeping glyphs upright. When the frequency axis is
        // vertical it gets the left strip and the PAN / MONO labels move below.
        auto drawValue = [&] (const juce::String& text, int y, juce::Colour ink)
        {
            const auto p = axes.toScreen ({ (float) plot.getX(), (float) y }).roundToInt();
            const bool pan = mode == Mode::pan;
            g.setColour (ink);
            if (axes.swapped())
            {
                if (y == plot.getCentreY() && screenPlot.getWidth() < (pan ? 28 : 50))
                    return;
                g.drawText (text, p.x - 13, screenPlot.getBottom() + 7, 26, 12,
                            juce::Justification::centred, false);
            }
            else
            {
                const int top = screenPlot.getY(), bottom = screenPlot.getBottom();
                if (y == plot.getCentreY() && bottom - top < (pan ? 31 : 22))
                    return;
                const int ty = pan ? juce::jlimit (top - 2, bottom - 10, p.y - 6)
                                   : juce::jmin (p.y - 5, bottom - 6);
                g.drawText (text, screenPlot.getX() - (pan ? 18 : 25), ty, pan ? 14 : 24, pan ? 12 : 11,
                            juce::Justification::centredRight, false);
            }
        };
        if (mode == Mode::pan)
        {
            const juce::Colour labelL = PinkXP::Craft::readableAccentOn (
                sampleRamp (makeSideRamp (leftSideAnchor (colorMode)), 0.72f), PinkXP::content, 3.8f);
            const juce::Colour labelR = PinkXP::Craft::readableAccentOn (
                sampleRamp (makeSideRamp (rightSideAnchor (colorMode)), 0.72f), PinkXP::content, 3.8f);

            g.setFont (PinkXP::getAxisFont (PinkXP::Millennium::Scale::axisSize (10.f), juce::Font::bold));
            drawValue (y2k::tr ("L"), plot.getY(), labelL.withAlpha (0.88f));
            drawValue (y2k::tr ("C"), plot.getCentreY(), axisInk.withAlpha (0.74f));
            drawValue (y2k::tr ("R"), plot.getBottom(), labelR.withAlpha (0.88f));
        }
        else
        {
            const SideRamp sev = makeSeverityRamp (colorMode);
            const int midPct = juce::roundToInt ((1.0f - cancelFullScale * 0.5f) * 100.0f);
            const int botPct = juce::roundToInt ((1.0f - cancelFullScale) * 100.0f);

            g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::plain));

            drawValue (y2k::tr ("100%"), plot.getY(),
                       PinkXP::Craft::readableAccentOn (sampleRamp (sev, 0.10f), PinkXP::content, 3.8f).withAlpha (0.85f));
            drawValue (juce::String (midPct) + "%", plot.getCentreY(), axisInk.withAlpha (0.66f));
            drawValue (juce::String (botPct) + "%", plot.getBottom(),
                       PinkXP::Craft::readableAccentOn (sampleRamp (sev, 0.90f), PinkXP::content, 3.8f).withAlpha (0.88f));
        }

        g.setColour (axisInk.withAlpha (PinkXP::hasTrioDisplayRim (PinkXP::getCurrentSkin()) ? .89f : .64f));
        g.setFont (PinkXP::getAxisFont (PinkXP::Millennium::Scale::axisSize (9.f), juce::Font::plain));
        gridLinesScratch_.clear();
        gridLabelsScratch_.clear();
        gridFreqs (gridLinesScratch_, gridLabelsScratch_);
        int lastDrawnX = -9999;
        for (const float f : gridLabelsScratch_)
        {
            const float x = xForNorm (normFromFreq (f), plot);
            const int ix = juce::roundToInt (x);
            if (ix - lastDrawnX < (axes.swapped() ? 12 : 24)) continue;
            lastDrawnX = ix;
            juce::String label;
            if (f >= 1000.0f)
                label = juce::String (f / 1000.0f, (std::fmod (f, 1000.0f) < 1.0f) ? 0 : 1) + "k";
            else
                label = juce::String ((int) f);

            const auto tick = axes.toScreen ({ x, (float) plot.getBottom() }).roundToInt();
            if (axes.swapped())
                g.drawText (y2k::tr (label), screenPlot.getX() - 25, tick.y - 6, 24, 12,
                            juce::Justification::centredRight, false);
            else
                g.drawText (y2k::tr (label), tick.x - 14, screenPlot.getBottom() + 2, 28, 12,
                            juce::Justification::centred, false);
        }
    }

    // 悬停标尺：paintGlOverlay 同时服务 GL 接管态与 CPU 回退态
    //   （paintLegacyContent 末尾会调用本函数），放在这里两条路径都生效。
    if (hoverActive)
        drawHoverRuler (g, canvas);
}

// ==========================================================
// 鼠标悬停标尺 / 点击读数
// ==========================================================
void StereoMapModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);

    const auto canvas = canvasBounds();
    const auto pos    = e.getPosition();
    const bool inside = canvas.contains (pos);
    if (inside != hoverActive || (inside && pos != hoverPos))
    {
        hoverActive = inside;
        hoverPos    = pos;
        repaintHover (canvas);
    }
}

void StereoMapModule::mouseDrag (const juce::MouseEvent& e)
{
    ModulePanel::mouseDrag (e);
    if (isPanelChromePointerActive())
    {
        if (hoverActive)
        {
            hoverActive = false;
            repaintHover (canvasBounds());
        }
        return;
    }

    // 按住拖动期间 JUCE 只派发 mouseDrag（mouseMove 被抑制），不同步的话
    //   十字线与读数会停在按下那一刻的位置不动。
    const auto canvas = canvasBounds();
    const auto pos    = e.getPosition();
    const bool inside = canvas.contains (pos);
    if (inside != hoverActive || (inside && pos != hoverPos))
    {
        hoverActive = inside;
        hoverPos    = pos;
        repaintHover (canvas);
    }
}

void StereoMapModule::onToyInteractionEnabledChanged (bool enabled)
{
    juce::ignoreUnused (enabled);
}

void StereoMapModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);   // 保留基类行为（toFront / 右键菜单 / 边缘拖拽）

    if (isPanelChromePointerActive() || isResizeEdgePoint (e.getPosition()))
        return;

    // 只在"左键按在画布内部（避开边缘缩放热区与抽屉）"时进入子弹时间（与 Toybox 点击特效开关解耦）
    if (e.mods.isLeftButtonDown()
        && canvasBounds().contains (e.getPosition())
        && ! getControlDrawerBounds().contains (e.getPosition()))
    {
        bulletTimeActive = true;
        repaint();
    }
}

void StereoMapModule::mouseUp (const juce::MouseEvent& e)
{
    ModulePanel::mouseUp (e);

    // 松手即恢复（按下位置不在画布时这里只是无害地写一次 false）
    if (bulletTimeActive)
    {
        bulletTimeActive = false;
        repaint();   // 去掉"按住才有"的音名读数，不等下一帧
    }
}

void StereoMapModule::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    if (hoverActive)
    {
        hoverActive = false;
        // 标尺只画在画布内，擦除只需失效画布（不走浮动态限流）
        repaint (canvasBounds());
    }
}

void StereoMapModule::drawHoverRuler (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (! hoverActive || ! canvas.contains (hoverPos))
        return;

    const auto plot = getPlotBounds (canvas);
    const auto readout = makeCoordReadout (hoverPos, plot);
    if (readout.isEmpty())
        return;

    PinkXP::drawHoverRuler (g, canvas, hoverPos, readout);
}

// Read the same canonical axes used by both renderers. The crosshair stays at the pointer.
juce::String StereoMapModule::makeCoordReadout (juce::Point<int> pos, juce::Rectangle<int> screenPlot) const
{
    const y2k::PlotOrientation axes { screenPlot, displayDirection, reverseFrequency };
    const auto plot = axes.logicalBounds();
    if (plot.getWidth() <= 1 || plot.getHeight() <= 1)
        return {};

    const auto point = axes.toLogical (pos.toFloat());
    const float freq = freqAt (normForX (point.x, plot));

    // 纵轴读数：PAN = 声像 ±1；MONO = 单声道兼容度（顶 100% / 底 0%，
    //   与倒置后的曲线高度同向 —— 越往下越糟）
    const juce::String yText = (mode == Mode::pan)
        ? formatPan (panForY (point.y, plot))
        : formatPercent (compatForY (point.y, plot));

    juce::String text = PinkXP::formatFreqHz (freq) + "  " + yText;

    // 悬停即显示当前频率坐标对应的音名
    const juce::String note = PinkXP::noteNameForHz (freq);
    if (note.isNotEmpty())
        text += "  " + note;

    return text;
}

// 点击态读数：该频率上的真实数据（平滑后的声像 / 抵消量 + 原始电平）
juce::String StereoMapModule::makeDataReadout (float x, juce::Rectangle<int> plot) const
{
    const int idx = bandIndexForX (x, plot);
    if (idx < 0)
        return {};

    const float freq = freqAt (normForX (x, plot));

    juce::String text = PinkXP::formatFreqHz (freq);
    if (mode == Mode::pan)
    {
        text << "  " << formatPan (juce::jlimit (-1.0f, 1.0f, panByBand[(size_t) idx]));
    }
    else if ((int) cancelByBand.size() > idx)
    {
        // 与纵轴同一套刻度：mono 保留量 = 1 - 真实抵消量（100% = 完全兼容）
        const float keep = 1.0f - juce::jlimit (0.0f, 1.0f, cancelByBand[(size_t) idx]);
        text << "  " << formatPercent (keep) << " mono";
    }

    if ((int) levelDbByBand.size() > idx)
    {
        const float db = levelDbByBand[(size_t) idx];
        if (db > -99.0f)
            text << "  " << juce::String (db, 1) << " dB";
    }
    return text;
}

int StereoMapModule::bandIndexForX (float x, juce::Rectangle<int> plot) const
{
    const int n = (int) panByBand.size();
    if (n <= 0 || plot.getWidth() <= 1)
        return -1;

    const float t = normForX (x, plot);
    return juce::jlimit (0, n - 1, juce::roundToInt (t * (float) (n - 1)));
}

// ---- Toybox：点击绘图区 → 该频段的读数气泡 ----
bool StereoMapModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    const auto canvas = canvasBounds();
    if (! canvas.contains (panelPos))
        return false;

    out.kind = 1;
    out.rect = getPlotBounds (canvas).toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void StereoMapModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const y2k::PlotOrientation axes { getPlotBounds (canvasBounds()), displayDirection, reverseFrequency };
    const auto plot = axes.logicalBounds();
    const auto point = axes.toLogical (hit.pos);
    if (plot.getWidth() < 8 || plot.getHeight() < 8)
        return;

    constexpr int kToyBins = 96;
    toyCurveScratch_.resize ((size_t) kToyBins);

    const float yMin = (float) plot.getY() + 1.0f;
    const float yMax = (float) plot.getBottom() - 1.0f;
    const bool  isMono = (mode == Mode::cancel);
    const float freq   = freqAt (normForX (point.x, plot));
    const int   idx    = bandIndexForX (point.x, plot);
    const bool  hasSignalAtClick = (idx >= 0
                                    && idx < (int) strengthByBand.size()
                                    && strengthByBand[(size_t) idx] > 0.02f);

    juce::Colour leftOrPrimaryCol;
    juce::Colour rightOrDangerCol;
    juce::String freqPanTag = PinkXP::formatFreqHz (freq);

    if (! isMono)
    {
        const float cy    = (float) plot.getCentreY();
        const float halfH = (float) juce::jmax (1, plot.getHeight() / 2);
        const int   n     = (int) panByBand.size();
        for (int k = 0; k < kToyBins; ++k)
        {
            float pan = 0.0f;
            if (n > 1)
            {
                const float f  = ((float) k / (float) (kToyBins - 1)) * (float) (n - 1);
                const int   i0 = juce::jlimit (0, n - 1, (int) f);
                const int   i1 = juce::jmin (n - 1, i0 + 1);
                const float p0 = juce::jlimit (-1.0f, 1.0f, panByBand[(size_t) i0]);
                const float p1 = juce::jlimit (-1.0f, 1.0f, panByBand[(size_t) i1]);
                pan = p0 + (p1 - p0) * (f - (float) i0);
            }
            else if (n == 1)
            {
                pan = juce::jlimit (-1.0f, 1.0f, panByBand[0]);
            }
            toyCurveScratch_[(size_t) k] = juce::jlimit (yMin, yMax, cy - pan * halfH);
        }

        leftOrPrimaryCol = leftSideAnchor (colorMode);
        rightOrDangerCol = rightSideAnchor (colorMode);

        const float panVal = (hasSignalAtClick && idx < (int) panByBand.size())
                                 ? juce::jlimit (-1.0f, 1.0f, panByBand[(size_t) idx])
                                 : panForY (point.y, plot);
        const int panPct = juce::roundToInt (std::abs (panVal) * 100.0f);
        if (panPct < 2)
            freqPanTag << "  C";
        else if (panVal > 0.0f)
            freqPanTag << "  L" << panPct << "%";
        else
            freqPanTag << "  R" << panPct << "%";
    }
    else
    {
        const float baseY = (float) plot.getY() + 1.0f;
        const float spanH = (float) juce::jmax (1, plot.getHeight() - 1);
        const int   n     = (int) cancelByBand.size();
        for (int k = 0; k < kToyBins; ++k)
        {
            float cancelVal = 0.0f;
            if (n > 1)
            {
                const float f  = ((float) k / (float) (kToyBins - 1)) * (float) (n - 1);
                const int   i0 = juce::jlimit (0, n - 1, (int) f);
                const int   i1 = juce::jmin (n - 1, i0 + 1);
                const float c0 = juce::jlimit (0.0f, 1.0f, cancelByBand[(size_t) i0]);
                const float c1 = juce::jlimit (0.0f, 1.0f, cancelByBand[(size_t) i1]);
                cancelVal = c0 + (c1 - c0) * (f - (float) i0);
            }
            else if (n == 1)
            {
                cancelVal = juce::jlimit (0.0f, 1.0f, cancelByBand[0]);
            }
            toyCurveScratch_[(size_t) k] = juce::jlimit (yMin, yMax, baseY + cancelToDisplay (cancelVal) * spanH);
        }

        const SideRamp sev = makeSeverityRamp (colorMode);
        leftOrPrimaryCol = sampleRamp (sev, 0.08f);
        rightOrDangerCol = sampleRamp (sev, 0.92f);

        const float keep = (hasSignalAtClick && idx < (int) cancelByBand.size())
                               ? (1.0f - juce::jlimit (0.0f, 1.0f, cancelByBand[(size_t) idx]))
                               : juce::jlimit (0.0f, 1.0f, compatForY (point.y, plot));
        freqPanTag << "  " << formatPercent (keep) << " MONO";
    }

    juce::Component::SafePointer<StereoMapModule> safe (this);
    auto isSlowMo = [safe]() -> bool
    {
        return safe != nullptr && safe->bulletTimeActive;
    };

    ctx.addModuleActorCapped (
        makeStereoMapToyActor (point, plot, isMono, toyCurveScratch_,
                               leftOrPrimaryCol, rightOrDangerCol, freqPanTag,
                               std::move (isSlowMo), axes.transform()),
        6);
}

void StereoMapModule::drawBackground (juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    if (PinkXP::isTransparentBackdrop())
        return;
    if (PinkXP::isGreenScreenBackdrop())
    {
        g.setColour (PinkXP::chromaKeyGreen());
        g.fillRect (canvas);
        return;
    }

    PinkXP::Craft::drawPanelWell (g, canvas, PinkXP::content, PinkXP::WellKind::canvas);
    if (! showGrid)
        return;

    const y2k::PlotOrientation axes { getPlotBounds (canvas), displayDirection, reverseFrequency };
    const auto plot = axes.logicalBounds();
    if (plot.getWidth() <= 8 || plot.getHeight() <= 8)
        return;

    juce::Graphics::ScopedSaveState state (g);
    if (! axes.identity())
        g.addTransform (axes.transform());

    const float x0 = (float) plot.getX();
    const float x1 = (float) plot.getRight();
    const float yTop = (float) plot.getY();
    const float yMid = (float) plot.getCentreY();
    const float yBot = (float) plot.getBottom();

    if (mode == Mode::pan)
    {
        const SideRamp edgeL = makeSideRamp (leftSideAnchor (colorMode));
        const SideRamp edgeR = makeSideRamp (rightSideAnchor (colorMode));

        PinkXP::Craft::drawGridLine (g, x0, yTop, x1, yTop, true, sampleRamp (edgeL, 0.62f));
        PinkXP::Craft::drawGridLine (g, x0, yBot, x1, yBot, true, sampleRamp (edgeR, 0.62f));
    }
    else
    {
        const SideRamp sev = makeSeverityRamp (colorMode);

        // 倒置后：顶 = 兼容（色阶低端）/ 底 = 满幅抵消（色阶高端）
        PinkXP::Craft::drawGridLine (g, x0, yTop, x1, yTop, true, sampleRamp (sev, 0.10f));
        PinkXP::Craft::drawGridLine (g, x0, yBot, x1, yBot, true, sampleRamp (sev, 0.98f));
    }

    PinkXP::Craft::drawGridLine (g, x0, yMid, x1, yMid, true, PinkXP::ink);

    std::vector<float> bgLines, bgLabels;
    gridFreqs (bgLines, bgLabels);
    const auto& tokens = PinkXP::getSkinTokens();
    const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const bool darkBg   = PinkXP::content.getPerceivedBrightness() < 0.5f;
    const auto etchTickC = PinkXP::hl.interpolatedWith (PinkXP::ink, darkBg ? 0.25f : 0.40f)
                               .withAlpha (darkBg ? 0.36f : 0.28f);
    const auto crtTickC  = PinkXP::sel.interpolatedWith (PinkXP::pink400, 0.40f).withAlpha (0.48f);
    const bool deviceGrid = PinkXP::Millennium::Scale::enabled() && plot.getWidth() >= 110;
    const auto deviceInk = deviceGrid ? PinkXP::readableInkOn (PinkXP::content).withAlpha (.44f) : juce::Colour();
    for (const float f : bgLines)
    {
        const float x = xForNorm (normFromFreq (f), plot);
        PinkXP::Craft::drawGridLine (g, x, yTop, x, yBot, false, PinkXP::pink300);
        if (deviceGrid)
            PinkXP::Millennium::Scale::mark (g, x, mode == Mode::pan ? yMid : yTop, deviceInk);
        else if (isChrome || isCrt)
        {
            const float halfH = isCrt ? 3.0f : 2.5f;
            const float ty = (mode == Mode::pan) ? (yMid - halfH) : yTop;
            g.setColour (isCrt ? crtTickC : etchTickC);
            g.fillRect (std::floor (x), ty, 1.0f, halfH * 2.0f);
        }
    }
}

void StereoMapModule::drawCurve (juce::Graphics& g, juce::Rectangle<int> plot) const
{
    const auto& tokens = PinkXP::getSkinTokens();
    const bool chromaKey   = tokens.isChromaKey;
    const bool greenScreen = PinkXP::isGreenScreenBackdrop();
    const bool pixelNodes  = tokens.pixelSnapped;
    const bool isChrome    = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool isGlass     = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool isNeon      = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool isCrt       = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const bool crtGlowNode = isCrt && ! greenScreen && tokens.glowIntensity > 0.0f;
    const bool neonGlowNode = isNeon && ! greenScreen && tokens.glowIntensity > 0.0f;

    auto drawCurveNode = [&] (float x, float y, juce::Colour nodeCol)
    {
        if (pixelNodes)
        {
            const float nx = std::floor (x) - 1.0f;
            const float ny = std::floor (y) - 1.0f;
            if (crtGlowNode)
            {
                g.setColour (nodeCol.withMultipliedAlpha (0.28f * tokens.glowIntensity));
                g.fillRect (nx - 1.0f, ny - 1.0f, 5.0f, 5.0f);
                g.setColour (nodeCol.withMultipliedAlpha (0.55f));
                g.fillRect (nx - 1.0f, ny + 1.0f, 5.0f, 1.0f);
                g.fillRect (nx + 1.0f, ny - 1.0f, 1.0f, 5.0f);
            }
            g.setColour (nodeCol);
            g.fillRect (nx, ny, 3.0f, 3.0f);
            if (crtGlowNode)
            {
                g.setColour (PinkXP::Craft::adaptiveNeonCore (nodeCol, 0.50f));
                g.fillRect (nx + 1.0f, ny + 1.0f, 1.0f, 1.0f);
            }
        }
        else if (isChrome)
        {
            const float na = nodeCol.getFloatAlpha();
            g.setColour (PinkXP::dark.withAlpha (greenScreen ? 1.0f : na * 0.78f));
            g.fillEllipse (x - 2.05f, y - 2.05f, 4.10f, 4.10f);
            g.setColour (nodeCol);
            g.fillEllipse (x - 1.55f, y - 1.55f, 3.10f, 3.10f);
            const float pinOff = greenScreen ? 0.0f : -0.25f;
            g.setColour (juce::Colours::white.withAlpha (greenScreen ? 1.0f : na * 0.88f));
            g.fillEllipse (x + pinOff - 0.62f, y + pinOff - 0.62f, 1.24f, 1.24f);
        }
        else if (isGlass)
        {
            const float na = nodeCol.getFloatAlpha();
            if (! greenScreen)
            {
                g.setColour (nodeCol.withAlpha (na * 0.18f));
                g.fillEllipse (x - 2.10f, y - 2.10f, 4.20f, 4.20f);
            }
            g.setColour (nodeCol);
            g.fillEllipse (x - 1.48f, y - 1.48f, 2.96f, 2.96f);
            if (! greenScreen)
            {
                g.setColour (juce::Colours::white.withAlpha (na * 0.74f));
                g.fillEllipse (x - 0.35f - 0.55f, y - 0.35f - 0.55f, 1.10f, 1.10f);
            }
        }
        else if (isNeon)
        {
            const float na = nodeCol.getFloatAlpha();
            if (neonGlowNode)
            {
                g.setColour (nodeCol.withMultipliedAlpha (0.30f * tokens.glowIntensity));
                g.fillEllipse (x - 2.95f, y - 2.95f, 5.90f, 5.90f);
            }
            g.setColour (nodeCol);
            g.fillEllipse (x - 1.80f, y - 1.80f, 3.60f, 3.60f);
            if (! greenScreen)
            {
                g.setColour (PinkXP::dark.withAlpha (na * 0.90f));
                g.fillEllipse (x - 0.98f, y - 0.98f, 1.96f, 1.96f);
            }
            g.setColour (PinkXP::Craft::adaptiveNeonCore (nodeCol, 0.58f));
            g.fillEllipse (x - 0.52f, y - 0.52f, 1.04f, 1.04f);
        }
        else
        {
            g.setColour (nodeCol);
            g.fillEllipse (x - 1.35f, y - 1.35f, 2.7f, 2.7f);
        }
    };

    auto drawLiveTrace = [&] (float baseline)
    {
        if (! prepareLiveTrace (plot))
            return;

        if (isThemeExclusive())
        {
            y2k::exclusive::cpu (g, plot, [&] (std::vector<float>& mesh)
            {
                y2k::exclusive::map (mesh, plot.toFloat(), baseline, livePoints_, liveColours_);
            });
            return;
        }

        drawTraceDetails (livePoints_, liveColours_, liveFill_,
            [&] (juce::Point<float> a, juce::Point<float> b, juce::Colour tint)
            {
                juce::Path area;
                area.startNewSubPath (a.x, baseline);
                area.lineTo (b.x, baseline);
                area.lineTo (b);
                area.lineTo (a);
                area.closeSubPath();
                g.setColour (tint);
                g.fillPath (area);
            }, drawCurveNode);

        // Stroke once per pass. Independent one-band lines leave gaps at bends
        // and blend both ends against the background at fractional scales.
        const auto n = livePoints_.size();
        juce::Path path;
        path.preallocateSpace ((int) n * 3);
        path.startNewSubPath (livePoints_.front());
        // JUCE scans all earlier stops on addColour. Their positions depend
        // only on the band count, so update colours in place on steady frames.
        auto& gradient = liveGradient_;
        if (gradient.getNumColours() != (int) n)
        {
            gradient = juce::ColourGradient::horizontal (liveColours_.front(), livePoints_.front().x,
                                                         liveColours_.back(), livePoints_.back().x);
            for (size_t i = 1; i + 1 < n; ++i)
                gradient.addColour ((double) i / (double) (n - 1), liveColours_[i]);
        }
        gradient.point1.x = livePoints_.front().x;
        gradient.point2.x = livePoints_.back().x;
        gradient.setColour (0, liveColours_.front());
        for (size_t i = 1; i < n; ++i)
        {
            path.lineTo (livePoints_[i]);
            gradient.setColour ((int) i, liveColours_[i]);
        }

        const float width = kLiveTraceWidth * tokens.strokeWidthScale;
        auto stroke = [&] (float w)
        {
            g.setGradientFill (gradient);
            g.strokePath (path, juce::PathStrokeType (w, juce::PathStrokeType::curved));
        };
        const bool glow = tokens.strokeGlowPass && ! greenScreen && tokens.strokeGlowAlpha > 0.0f;
        if (glow)
        {
            juce::Graphics::ScopedSaveState save (g);
            g.setGradientFill (gradient);
            g.setOpacity (tokens.strokeGlowAlpha);
            g.strokePath (path, juce::PathStrokeType (width * juce::jmax (1.25f, tokens.strokeGlowWidthMul),
                                                       juce::PathStrokeType::curved));
        }
        stroke (width);
        if (glow && PinkXP::content.getPerceivedBrightness() < 0.5f)
        {
            for (int i = 0; i < gradient.getNumColours(); ++i)
                gradient.setColour (i, PinkXP::Craft::adaptiveNeonCore (gradient.getColour (i), 0.28f)
                                            .withMultipliedAlpha (0.42f));
            stroke (width * 0.44f);
        }
    };

    if (mode == Mode::cancel)
    {
        const int n = (int) cancelByBand.size();
        if (n <= 1)
            return;

        const SideRamp sev = makeSeverityRamp (colorMode);
        const float baseY = (float) plot.getY() + 1.0f;
        const float spanH = (float) juce::jmax (1, plot.getHeight() - 1);

        if (! isThemeExclusive() && visualStyle == VisualStyle::bars)
        {
            const int step = juce::jmax (2, n / juce::jmax (16, plot.getWidth() / 4));
            const float barW = juce::jmax (1.5f, (float) plot.getWidth() / (float) (n / step + 1) - (float) tokens.defaultCellGapPx);
            for (int i = 0; i < n; i += step)
            {
                const float x  = juce::jmap ((float) i / (float) (n - 1), (float) plot.getX(), (float) plot.getRight());
                const float cA = cancelToDisplay (cancelByBand[(size_t) i]);
                const float s  = juce::jlimit (0.0f, 1.0f, strengthByBand[(size_t) i]);
                const float a  = readingEnergy (s, false);
                if (a < kReadingGate) continue;
                float bx = x - barW * 0.5f;
                float by = baseY;
                float bw = barW;
                float bh = juce::jmax (1.5f, cA * spanH);
                if (pixelNodes)
                {
                    bx = std::floor (bx);
                    by = std::floor (by);
                    bw = juce::jmax (1.0f, std::round (bw));
                    bh = juce::jmax (2.0f, std::round (bh));
                }
                PinkXP::Craft::drawMeterCell (g, juce::Rectangle<float> (bx, by, bw, bh),
                                              sampleRamp (sev, cA).withAlpha (chromaKey ? juce::jmin (1.0f, a + 0.25f) : a * 0.82f),
                                              true, 0.0f);
            }
        }
        else
            drawLiveTrace (baseY);

        if (peakHoldEnabled && (int) peakCancelByBand.size() == n)
        {
            juce::Path pkPath;
            for (int i = 0; i < n; ++i)
            {
                const float px = juce::jmap ((float) i / (float) (n - 1), (float) plot.getX(), (float) plot.getRight());
                const float py = baseY + cancelToDisplay (peakCancelByBand[(size_t) i]) * spanH;
                if (i == 0) pkPath.startNewSubPath (px, py);
                else        pkPath.lineTo (px, py);
            }
            PinkXP::Craft::drawStyledStroke (g, pkPath, PinkXP::ink.withAlpha (0.62f), 1.0f);
        }
        return;
    }

    const int n = (int) panByBand.size();
    if (n <= 1)
        return;

    const float cy = (float) plot.getCentreY();
    const float halfH = (float) juce::jmax (1, plot.getHeight() / 2);

    const SideRamp leftRamp  = makeSideRamp (leftSideAnchor (colorMode));
    const SideRamp rightRamp = makeSideRamp (rightSideAnchor (colorMode));

    if (! isThemeExclusive() && visualStyle == VisualStyle::bars)
    {
        const int step = juce::jmax (2, n / juce::jmax (16, plot.getWidth() / 4));
        const float barW = juce::jmax (1.5f, (float) plot.getWidth() / (float) (n / step + 1) - (float) tokens.defaultCellGapPx);
        for (int i = 0; i < n; i += step)
        {
            const float x   = juce::jmap ((float) i / (float) (n - 1), (float) plot.getX(), (float) plot.getRight());
            const float pan = juce::jlimit (-1.0f, 1.0f, panByBand[(size_t) i]);
            const float s   = juce::jlimit (0.0f, 1.0f, strengthByBand[(size_t) i]);
            const float a   = readingEnergy (s, true);
            if (a < kReadingGate) continue;
            const float y = cy - pan * halfH;
            float bx = x - barW * 0.5f;
            float bt = juce::jmin (cy, y);
            float bw = barW;
            float bh = juce::jmax (1.5f, std::abs (y - cy));
            if (pixelNodes)
            {
                bx = std::floor (bx);
                bt = std::floor (bt);
                bw = juce::jmax (1.0f, std::round (bw));
                bh = juce::jmax (2.0f, std::round (bh));
            }
            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<float> (bx, bt, bw, bh),
                                          stereoMapColour (leftRamp, rightRamp, pan, s).withAlpha (chromaKey ? juce::jmin (1.0f, a + 0.25f) : a * 0.88f),
                                          true, 0.0f);
        }
    }
    else
        drawLiveTrace (cy);

    if (peakHoldEnabled && (int) peakPanByBand.size() == n)
    {
        juce::Path pkPath;
        for (int i = 0; i < n; ++i)
        {
            const float px = juce::jmap ((float) i / (float) (n - 1), (float) plot.getX(), (float) plot.getRight());
            const float py = cy - juce::jlimit (-1.0f, 1.0f, peakPanByBand[(size_t) i]) * halfH;
            if (i == 0) pkPath.startNewSubPath (px, py);
            else        pkPath.lineTo (px, py);
        }
        PinkXP::Craft::drawStyledStroke (g, pkPath, PinkXP::ink.withAlpha (0.55f), 1.0f);
    }
}

void StereoMapModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    drawBackground (g, canvas);

    const y2k::PlotOrientation axes { getPlotBounds (canvas), displayDirection, reverseFrequency };
    const auto plot = axes.logicalBounds();
    const bool largeSw = ((juce::int64) canvas.getWidth() * (juce::int64) canvas.getHeight() > 400000);
    cachedBandCount = largeSw ? juce::jlimit (64, 256, plot.getWidth() / 4)
                              : juce::jmax (64, plot.getWidth());
    {
        juce::Graphics::ScopedSaveState state (g);
        if (! axes.identity())
            g.addTransform (axes.transform());
        drawCurve (g, plot);
    }

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

float StereoMapModule::freqAt (float norm01) const noexcept
{
    return (float) y2k::fscale::fromUnit (fftScale, (double) juce::jlimit (0.0f, 1.0f, norm01),
                                          (double) activeMinFreqHz(), (double) activeMaxFreqHz());
}

float StereoMapModule::normFromFreq (float freqHz) const noexcept
{
    return (float) y2k::fscale::toUnit (fftScale, (double) freqHz,
                                        (double) activeMinFreqHz(), (double) activeMaxFreqHz());
}

void StereoMapModule::gridFreqs (std::vector<float>& lines, std::vector<float>& labels) const
{
    const float fLo = activeMinFreqHz();
    const float fHi = activeMaxFreqHz();
    lines.clear();
    labels.clear();

    auto filterLines = [&] (std::initializer_list<float> src)
    {
        for (float f : src)
            if (f > fLo * 1.02f && f < fHi * 0.98f)
                lines.push_back (f);
    };

    if (freqRange == FreqRange::bass)
        filterLines ({ 50.0f, 100.0f, 200.0f, 500.0f });
    else if (fftScale == y2k::fscale::Scale::mel)
        filterLines ({ 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f });
    else if (fftScale == y2k::fscale::Scale::linear)
        filterLines ({ 2000.0f, 5000.0f, 10000.0f, 15000.0f });
    else
        filterLines ({ 100.0f, 1000.0f, 10000.0f });

    labels.push_back (fLo);
    for (float f : lines) labels.push_back (f);
    labels.push_back (fHi);
}

float StereoMapModule::xForNorm (float norm01, juce::Rectangle<int> plot) noexcept
{
    return juce::jmap (norm01,
                       (float) plot.getX(),
                       (float) plot.getRight());
}

// xForNorm 的逆运算：plot 左边界 = 20Hz，右边界 = 20kHz
float StereoMapModule::normForX (float x, juce::Rectangle<int> plot) noexcept
{
    const float w = (float) plot.getWidth();
    if (w <= 0.0f)
        return 0.0f;
    return juce::jlimit (0.0f, 1.0f, (x - (float) plot.getX()) / w);
}

// 纵轴：中线 = 居中（pan 0），上边界 = L 满幅（+1），下边界 = R 满幅（-1）
float StereoMapModule::panForY (float y, juce::Rectangle<int> plot) noexcept
{
    const float halfH = (float) juce::jmax (1, plot.getHeight() / 2);
    return juce::jlimit (-1.0f, 1.0f, ((float) plot.getCentreY() - y) / halfH);
}

// MONO 模式纵轴（倒置后基线在顶部）：
//   轴值 = 单声道保留量 = 1 - 真实抵消量
//   顶边 = 1.00（没有抵消），底边 = 1 - kCancelFullScale（抵消达到满幅标定）
//   所以从上到下读数是 100% → 75% → 50%，与曲线高度一致。
float StereoMapModule::compatForY (float y, juce::Rectangle<int> plot) const noexcept
{
    const float h = (float) juce::jmax (1, plot.getHeight() - 1);
    const float display = juce::jlimit (0.0f, 1.0f,
                                        ((float) y - (float) plot.getY() - 1.0f) / h);

    return 1.0f - display * cancelFullScale;
}

float StereoMapModule::cancelToDisplay (float cancel) const noexcept
{
    return juce::jlimit (0.0f, 1.0f, cancel / juce::jmax (0.1f, cancelFullScale));
}

juce::String StereoMapModule::formatPan (float pan)
{
    pan = juce::jlimit (-1.0f, 1.0f, pan);
    if (std::abs (pan) < 0.005f)
        return "C";
    return juce::String (pan > 0.0f ? "L " : "R ") + juce::String (std::abs (pan), 2);
}

juce::String StereoMapModule::formatPercent (float v)
{
    return juce::String (juce::roundToInt (juce::jlimit (0.0f, 1.0f, v) * 100.0f)) + "%";
}


