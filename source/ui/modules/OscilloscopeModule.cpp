#include "source/ui/modules/ExclusiveTraces.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MillenniumScale.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/toys/ToyKit.h"
#include "source/analysis/AnalyserHub.h"
#include <array>
#include <cmath>
#include <cstring>

// ==========================================================
// OscilloscopeModule —— Pink XP 像素风立体声示波器（示波器模块）
// ==========================================================

namespace
{
    void pushQuadVerts (std::vector<float>& v, float x0, float y0, float x1, float y1, juce::Colour c)
    {
        const float r = c.getFloatRed(), g = c.getFloatGreen(), b = c.getFloatBlue(), a = c.getFloatAlpha();
        const float q[36] = {
            x0, y0, r, g, b, a,  x1, y0, r, g, b, a,  x0, y1, r, g, b, a,
            x1, y0, r, g, b, a,  x1, y1, r, g, b, a,  x0, y1, r, g, b, a,
        };
        v.insert (v.end(), q, q + 36);
    }

    inline float* writeTriVerts (float* dst,
                                 float x0, float y0, float a0,
                                 float x1, float y1, float a1,
                                 float x2, float y2, float a2,
                                 float r, float g, float b) noexcept
    {
        dst[0]  = x0; dst[1]  = y0; dst[2]  = r; dst[3]  = g; dst[4]  = b; dst[5]  = a0;
        dst[6]  = x1; dst[7]  = y1; dst[8]  = r; dst[9]  = g; dst[10] = b; dst[11] = a1;
        dst[12] = x2; dst[13] = y2; dst[14] = r; dst[15] = g; dst[16] = b; dst[17] = a2;
        return dst + 18;
    }

    inline float* writeGradQuadVerts (float* dst,
                                      float x0a, float y0a, float aa,
                                      float x1a, float y1a,
                                      float x0b, float y0b, float ab,
                                      float x1b, float y1b,
                                      float r, float g, float b) noexcept
    {
        dst[0]  = x0a; dst[1]  = y0a; dst[2]  = r; dst[3]  = g; dst[4]  = b; dst[5]  = aa;
        dst[6]  = x1a; dst[7]  = y1a; dst[8]  = r; dst[9]  = g; dst[10] = b; dst[11] = aa;
        dst[12] = x0b; dst[13] = y0b; dst[14] = r; dst[15] = g; dst[16] = b; dst[17] = ab;
        dst[18] = x1a; dst[19] = y1a; dst[20] = r; dst[21] = g; dst[22] = b; dst[23] = aa;
        dst[24] = x1b; dst[25] = y1b; dst[26] = r; dst[27] = g; dst[28] = b; dst[29] = ab;
        dst[30] = x0b; dst[31] = y0b; dst[32] = r; dst[33] = g; dst[34] = b; dst[35] = ab;
        return dst + 36;
    }

    inline float evalLinearSample (const std::vector<float>& buf, double idx) noexcept
    {
        const int n = (int) buf.size();
        if (n <= 0) return 0.0f;
        if (idx <= 0.0) return buf[0];
        if (idx >= (double) (n - 1)) return buf[(size_t) (n - 1)];
        const int   i0 = (int) idx;
        const float t  = (float) (idx - (double) i0);
        return buf[(size_t) i0] + (buf[(size_t) (i0 + 1)] - buf[(size_t) i0]) * t;
    }

    inline float evalCatmullRomSample (const std::vector<float>& buf, double idx) noexcept
    {
        const int n = (int) buf.size();
        if (n <= 0) return 0.0f;
        if (n < 4)  return evalLinearSample (buf, idx);

        const int   i1 = juce::jlimit (1, n - 3, (int) std::floor (idx));
        const float t  = juce::jlimit (0.0f, 1.0f, (float) (idx - (double) i1));
        const float p0 = buf[(size_t) (i1 - 1)];
        const float p1 = buf[(size_t) i1];
        const float p2 = buf[(size_t) (i1 + 1)];
        const float p3 = buf[(size_t) (i1 + 2)];
        const float t2 = t * t;
        const float t3 = t2 * t;
        return 0.5f * ((2.0f * p1)
                       + (-p0 + p2) * t
                       + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                       + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
    }

    // 构建与音频样本刚性绑定的连续波形顶点列（GL 与 CPU 共用同一套采样口径）：
    //   · 常规/高密缩放（exactSpan >= 0.5 * W）：直接按真实整数样本索引生成浮点 X 坐标
    //     （不抽点、不吸附像素列），慢放平移时每个波峰作为刚体匀速平移，绝不跳高或闪变；
    //   · 高倍放大（exactSpan < 0.5 * W，如高频单周期）：按固定样本相位做 Catmull-Rom 细分，
    //     同样保持样本刚性锁定且曲线顺滑；
    //   · 极端高采样率超长周期（exactSpan > 2400，如 192 kHz 30 Hz）：保峰 min/max 顺序归并防顶点暴涨。
    void buildWaveSamplePoints (const std::vector<float>& samples,
                                double startOffset,
                                double exactSpan,
                                juce::Rectangle<int> inner,
                                float cy,
                                float halfH,
                                float ampGain,
                                std::vector<y2k::osc::Point2f>& outPts)
    {
        outPts.clear();
        const int len = (int) samples.size();
        const int w   = inner.getWidth();
        if (len < 2 || w < 2 || exactSpan <= 0.0)
            return;

        const float  xBase    = (float) inner.getX();
        const float  widthF   = (float) w;
        const float  yMinClip = (float) inner.getY();
        const float  yMaxClip = (float) inner.getBottom();
        const double invSpan  = 1.0 / exactSpan;
        const double sEnd     = startOffset + exactSpan;

        auto mapY = [cy, halfH, ampGain, yMinClip, yMaxClip] (float raw) noexcept -> float
        {
            const float v = std::isfinite (raw) ? juce::jlimit (-1.0f, 1.0f, raw * ampGain) : 0.0f;
            return juce::jlimit (yMinClip, yMaxClip, cy - v * halfH);
        };

        auto pushPt = [&] (float x, float y)
        {
            if (! outPts.empty())
            {
                const float dx = x - outPts.back().x;
                const float dy = y - outPts.back().y;
                if (dx * dx + dy * dy < 1.0e-6f)
                    return;
            }
            outPts.push_back ({ x, y });
        };

        if (exactSpan > 2400.0)
        {
            // 极端高采样率兜底（如 192 kHz 30 Hz = 6400 样本）：分桶保峰，同时保持严格时间顺序
            constexpr int kBuckets = 1024;
            outPts.reserve ((size_t) (kBuckets * 2 + 4));
            pushPt (xBase, mapY (evalLinearSample (samples, startOffset)));

            for (int b = 0; b < kBuckets; ++b)
            {
                const double b0 = startOffset + ((double) b       / (double) kBuckets) * exactSpan;
                const double b1 = startOffset + ((double) (b + 1) / (double) kBuckets) * exactSpan;
                const int k0 = juce::jlimit (0, len - 1, (int) std::floor (b0));
                const int k1 = juce::jlimit (0, len - 1, (int) std::ceil  (b1));

                int   idxMin = k0, idxMax = k0;
                float valMin = samples[(size_t) k0], valMax = valMin;
                for (int k = k0 + 1; k <= k1; ++k)
                {
                    const float v = samples[(size_t) k];
                    if (v < valMin) { valMin = v; idxMin = k; }
                    if (v > valMax) { valMax = v; idxMax = k; }
                }

                const int iA = juce::jmin (idxMin, idxMax);
                const int iB = juce::jmax (idxMin, idxMax);
                const float xA = xBase + (float) (juce::jlimit (0.0, 1.0, ((double) iA - startOffset) * invSpan) * (double) widthF);
                pushPt (xA, mapY (samples[(size_t) iA]));
                if (iB != iA)
                {
                    const float xB = xBase + (float) (juce::jlimit (0.0, 1.0, ((double) iB - startOffset) * invSpan) * (double) widthF);
                    pushPt (xB, mapY (samples[(size_t) iB]));
                }
            }
            pushPt (xBase + widthF, mapY (evalLinearSample (samples, sEnd)));
            return;
        }

        if (exactSpan < (double) w * 0.5)
        {
            // 高倍放大态（如高频 Single 单周期）：按固定音频样本相位做 Catmull-Rom 细分，
            // 慢放平移时曲线与真实样本严格同步滑动，绝不因像素栅格重采样导致波峰高度起伏。
            const int sub = juce::jlimit (2, 16, (int) std::ceil ((double) w / (exactSpan * 3.0)));
            const double step = 1.0 / (double) sub;
            const int    estCount = (int) std::ceil (exactSpan * (double) sub) + 4;
            outPts.reserve ((size_t) estCount);

            pushPt (xBase, mapY (evalCatmullRomSample (samples, startOffset)));

            const double firstTick = std::floor (startOffset * (double) sub + 1.0) * step;
            for (double s = firstTick; s < sEnd - 1.0e-6; s += step)
            {
                const float x = xBase + (float) (((s - startOffset) * invSpan) * (double) widthF);
                pushPt (x, mapY (evalCatmullRomSample (samples, s)));
            }

            pushPt (xBase + widthF, mapY (evalCatmullRomSample (samples, sEnd)));
            return;
        }

        // 常规 / 密集态（0.5 * W <= exactSpan <= 2400）：直接绘制全部真实采样点，零抽点、零混叠！
        const int kFirst = juce::jmax (0, (int) std::floor (startOffset) + 1);
        const int kLast  = juce::jmin (len - 1, (int) std::ceil (sEnd) - 1);
        outPts.reserve ((size_t) juce::jmax (4, kLast - kFirst + 4));

        pushPt (xBase, mapY (evalLinearSample (samples, startOffset)));
        for (int k = kFirst; k <= kLast; ++k)
        {
            const float x = xBase + (float) ((((double) k - startOffset) * invSpan) * (double) widthF);
            pushPt (x, mapY (samples[(size_t) k]));
        }
        pushPt (xBase + widthF, mapY (evalLinearSample (samples, sEnd)));
    }

    // CPU 软件回退路径单通道波形绘制（与 GL 路径共用同一套刚性样本顶点 + 保峰抽稀，curved 圆角连结 + rounded 端帽）
    void drawWaveformChannelCpu (juce::Graphics& g,
                                 const std::vector<float>& samples,
                                 double startOffset,
                                 double exactSpan,
                                 juce::Rectangle<int> inner,
                                 float cy,
                                 float halfH,
                                 float ampGain,
                                 juce::Colour mainCol,
                                 float lineWidth,
                                 bool fillWave,
                                 bool greenScreen,
                                 const PinkXP::SkinTokens& tokens)
    {
        if (inner.getWidth() < 2 || samples.size() < 2 || exactSpan <= 0.0)
            return;

        std::vector<y2k::osc::Point2f> rawPts, pts;
        buildWaveSamplePoints (samples, startOffset, exactSpan, inner, cy, halfH, ampGain, rawPts);
        y2k::osc::simplifyWavePointsPreservingPeaks (rawPts, pts, 0.12f);
        if (pts.size() < 2)
            return;

        juce::Path path;
        path.preallocateSpace ((int) pts.size() * 3 + 4);
        path.startNewSubPath (pts[0].x, pts[0].y);
        for (size_t i = 1; i < pts.size(); ++i)
            path.lineTo (pts[i].x, pts[i].y);

        if (fillWave && ! path.isEmpty())
        {
            juce::Path fillP (path);
            fillP.lineTo ((float) inner.getRight(), cy);
            fillP.lineTo ((float) inner.getX(), cy);
            fillP.closeSubPath();
            g.setColour (mainCol.withAlpha (0.20f * tokens.areaFillAlphaScale));
            g.fillPath (fillP);
        }

        PinkXP::Craft::drawStyledStroke (g, path, mainCol, lineWidth,
                                         juce::PathStrokeType::curved,
                                         juce::PathStrokeType::rounded);

        const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
        const bool isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
        const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
        const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
        if (! greenScreen && ! path.isEmpty() && (isChrome || isGlass || isNeon || isCrt))
        {
            const float whMix  = isNeon ? 0.56f : (isGlass ? 0.45f : 0.48f);
            const float coreA  = isNeon ? 0.82f : (isCrt ? 0.74f : (isGlass ? 0.46f : 0.62f));
            const float wScale = isNeon ? 0.34f : (isGlass ? 0.40f : 0.36f);
            g.setColour (PinkXP::Craft::adaptiveNeonCore (mainCol, whMix).withAlpha (coreA));
            g.strokePath (path, juce::PathStrokeType (juce::jmax (0.55f, lineWidth * wScale) * tokens.strokeWidthScale,
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded));
        }
    }

    // Liang–Barsky：把线段裁剪到矩形内。全部在界外返回 false，否则就地改写端点。
    //   GL 直渲染没有 scissor，超出画布的几何会画到别的 GL 模块上 ——
    //   X-Y / 李萨如的标尺环在自动缩放（autoGain > 1）时半径会超出画布，
    //   必须在进顶点流之前裁掉。
    bool clipSegmentToRect (float& x0, float& y0, float& x1, float& y1,
                            const juce::Rectangle<float>& r) noexcept
    {
        const float dx = x1 - x0, dy = y1 - y0;
        float t0 = 0.0f, t1 = 1.0f;

        const float p[4] = { -dx, dx, -dy, dy };
        const float q[4] = { x0 - r.getX(), r.getRight()  - x0,
                             y0 - r.getY(), r.getBottom() - y0 };

        for (int i = 0; i < 4; ++i)
        {
            if (std::abs (p[i]) < 1.0e-9f)
            {
                if (q[i] < 0.0f)
                    return false;       // 与该边平行且在界外
                continue;
            }

            const float t = q[i] / p[i];
            if (p[i] < 0.0f) { if (t > t1) return false; if (t > t0) t0 = t; }
            else             { if (t < t0) return false; if (t < t1) t1 = t; }
        }

        const float cx0 = x0 + t0 * dx, cy0 = y0 + t0 * dy;
        const float cx1 = x0 + t1 * dx, cy1 = y0 + t1 * dy;
        x0 = cx0; y0 = cy0; x1 = cx1; y1 = cy1;
        return true;
    }

    constexpr auto kOscWaveColorRoster = y2k::palette::withStandardIds (y2k::palette::PaletteId::phosphor);
    constexpr int kOscWaveColorCount = (int) kOscWaveColorRoster.size();
}

#if defined(Y2K_PETJAM_INTEGRATED)
namespace y2k::petjam
{
// The room reads the same centreline as the CPU and GL renderers. In
// particular, preserve the fractional phase in the pitch / slow-mo views.
void scopeRoomContours (const std::vector<float>& left, const std::vector<float>& right,
                        double offset, double span, juce::Rectangle<int> inner, int channel,
                        float gainDb, float lineWidth, bool exclusiveSkin,
                        std::array<std::vector<juce::Point<float>>, 2>& paths)
{
    for (auto& path : paths) path.clear();
    if (left.size() < 2 || ! std::isfinite (offset) || ! std::isfinite (span) || span <= 0.) return;
    const float gain = exclusiveSkin || std::abs (gainDb) > .05f ? std::pow (10.f, gainDb * .05f) : 1.f;
    if (exclusiveSkin)
    {
        std::vector<float> unused;
        y2k::exclusive::osc (unused, inner.toFloat(), left, right, offset, span,
                             {}, {}, channel, gain, lineWidth, &paths);
        return;
    }
    thread_local std::vector<y2k::osc::Point2f> raw, smooth;
    for (int lane = 0; lane < 2; ++lane)
    {
        if (channel != 2 && channel != lane) continue;
        const auto& samples = lane ? right : left;
        if (samples.size() != left.size()) continue;
        buildWaveSamplePoints (samples, offset, span, inner, (float) inner.getCentreY(),
                               .45f * (float) inner.getHeight(), gain, raw);
        y2k::osc::simplifyWavePointsPreservingPeaks (raw, smooth, .12f);
        auto& path = paths[(size_t) lane];
        path.reserve (smooth.size());
        for (const auto& pt : smooth) path.push_back ({ pt.x, pt.y });
    }
}
}
#endif

OscilloscopeModule::OscilloscopeModule(AnalyserHub& h)
    : GlDirectModuleBase(ModuleType::oscilloscope),
      hub(h)
{
    // Phase F：本模块只需要 Oscilloscope 一路 + 注册 FrameListener
    hub.retain(AnalyserHub::Kind::Oscilloscope);
    hub.addFrameListener(this);

    setMinSize(64, 64);
    setDefaultSize(384, 256); // oscilloscope 6×4 大格
    setControlPanelEnabled (true);

    liveSync.prepare (hub.getSampleRate());
    liveSync.setTriggerChannel (waveChannel);

    themeSubToken = PinkXP::subscribeThemeChanged([this]()
    {
        trailNeedsClear = true;
        glForceTrailClear.store (true, std::memory_order_release);
        if (PinkXP::isThemeLivePreviewActive() && glDirectActive.load (std::memory_order_acquire))
        {
            buildGlSnapshot();
            requestGlFrameOnly();
            return;
        }
        invalidateStaticLayer();
        invalidateDynamicLayer();
        buildGlSnapshot();   // GL 快照含底色/几何颜色，主题切换必须重建
        repaint();
    });
}

OscilloscopeModule::~OscilloscopeModule()
{
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged(themeSubToken);
        themeSubToken = -1;
    }

    hub.removeFrameListener(this);
    hub.release(AnalyserHub::Kind::Oscilloscope);
}

// ----------------------------------------------------------
// Toybox：双态荧光电子玩具（波形冲浪珠 / X-Y 轨道电子）
//   · 完全取代旧的拍立得打印纸，零不透明遮挡块、零全屏闪白；
//   · 按住慢放观察期间自动进入 0.10x 子弹时间并柔淡退让，松手恢复全速。
// ----------------------------------------------------------
bool OscilloscopeModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    const auto canvas = getToyCanvasBounds();
    if (! canvas.contains (panelPos))
        return false;

    out.kind = 1;
    out.rect = canvas.toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void OscilloscopeModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    // 轻量连点节流（支持畅快连点，同时上限 6 个并发 actor 防止叠加过多干扰视线）
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (now - lastToyPokeTime_ < 0.14)
        return;
    lastToyPokeTime_ = now;

    TOYPERF_SCOPED_TIMER ("osc electron (" + juce::String (displayMode == DisplayMode::waveform ? "surfer" : "orbit") + ")");

    if (ctx.state != nullptr && ctx.state->actors.size() >= 6)
        ctx.state->actors.erase (ctx.state->actors.begin());

    juce::Component::SafePointer<OscilloscopeModule> safe (this);
    auto isSlowMo = [safe]() -> bool
    {
        return safe != nullptr && (safe->hold.active || safe->holdPendingStart);
    };

    const auto canvas = getToyCanvasBounds();
    if (displayMode == DisplayMode::waveform)
    {
        // 直接沿当前画面正在显示的波形声道冲浪（优先使用同步后的可见波形）
        const auto& traceSrc = (waveChannel == 1 && ! waveTraceR.empty()) ? waveTraceR : waveTraceL;
        if (traceSrc.size() > (size_t) (y2k::osc::OscilloscopeSync::kGuardSamples * 2 + 2)
            && waveTraceInfo.exactSpanSamples > 1.0)
        {
            juce::Array<float> visibleWave;
            constexpr int kSurferSamples = 256;
            visibleWave.resize (kSurferSamples);
            const double invN = waveTraceInfo.exactSpanSamples / (double) (kSurferSamples - 1);
            for (int i = 0; i < kSurferSamples; ++i)
                visibleWave.setUnchecked (i, evalLinearSample (traceSrc, waveTraceInfo.startOffset + (double) i * invN));
            ctx.addModuleActor (makeOscWaveSurferActor (hit.pos, canvas, visibleWave, std::move (isSlowMo)));
        }
        else
        {
            const auto& wave = (waveChannel == 1 && ! snapshotR.isEmpty()) ? snapshotR : snapshotL;
            ctx.addModuleActor (makeOscWaveSurferActor (hit.pos, canvas, wave, std::move (isSlowMo)));
        }
    }
    else
    {
        ctx.addModuleActor (makeOscOrbitElectronActor (hit.pos, canvas, std::move (isSlowMo)));
    }
}

// ----------------------------------------------------------
// 持久化 / 控制面板
// ----------------------------------------------------------
juce::ValueTree OscilloscopeModule::saveModuleSpecificState() const
{
    juce::ValueTree s("state");
    s.setProperty("displayMode",   (int) displayMode, nullptr);
    s.setProperty("waveSyncMode",  (int) waveSyncMode, nullptr);
    s.setProperty("pitchCycle",    (int) pitchCycle, nullptr);
    s.setProperty("waveChannel",   waveChannel, nullptr);
    y2k::palette::savePaletteId (s, "wavePaletteId",    waveColor);
    y2k::palette::savePaletteId (s, "scatterPaletteId", scatterColor);
    s.setProperty("gradientColour", scatterColor != y2k::palette::PaletteId::theme && ! bandColour, nullptr);
    s.setProperty("bandColour",     bandColour, nullptr);
    y2k::palette::saveRgb24 (s, "bandLowColour",  bandLowRgb24);
    y2k::palette::saveRgb24 (s, "bandMidColour",  bandMidRgb24);
    y2k::palette::saveRgb24 (s, "bandHighColour", bandHighRgb24);
    s.setProperty("crossLow",      (double) crossLowHz, nullptr);
    s.setProperty("crossHigh",     (double) crossHighHz, nullptr);
    s.setProperty("autoGain",      autoGain, nullptr);
    s.setProperty("showRings",     showRings, nullptr);
    s.setProperty("dotSize",       (double) dotSize, nullptr);
    s.setProperty("fadeSpeed",     (double) fadeSpeed, nullptr);
    s.setProperty("timeScale",     (double) timeScale, nullptr);
    s.setProperty("waveGainDb",    (double) waveGainDb, nullptr);
    s.setProperty("lineWidth",     (double) lineWidth, nullptr);
    s.setProperty("fillWave",      fillWave, nullptr);
    s.setProperty("showGrid",      showGrid, nullptr);
    s.setProperty("scatterGainDb", (double) scatterGainDb, nullptr);
    s.setProperty("holdSlowdown",  (double) holdSlowdown, nullptr);
    s.setProperty("holdFreeze",    holdFreeze, nullptr);
    return s;
}

void OscilloscopeModule::restoreModuleSpecificState(const juce::ValueTree& state)
{
    if (state.hasProperty ("displayMode"))
        displayMode = (DisplayMode) juce::jlimit (0, 2, (int) state.getProperty ("displayMode"));

    if (state.hasProperty ("waveSyncMode"))
        waveSyncMode = (WaveSyncMode) juce::jlimit (0, 1, (int) state.getProperty ("waveSyncMode"));

    if (state.hasProperty ("pitchCycle"))
        pitchCycle = (PitchCycle) juce::jlimit (0, 1, (int) state.getProperty ("pitchCycle"));

    if (state.hasProperty ("waveChannel"))
        waveChannel = juce::jlimit (0, 2, (int) state.getProperty ("waveChannel"));
    else if (state.hasProperty ("channelMode"))
        waveChannel = juce::jlimit (0, 2, (int) state.getProperty ("channelMode"));

    y2k::palette::PaletteId loadedWave = y2k::palette::PaletteId::theme;
    if (y2k::palette::loadPaletteId (state, "wavePaletteId", loadedWave))
        waveColor = loadedWave;
    else
        waveColor = y2k::palette::PaletteId::theme;

    bandColour    = false;
    scatterColor  = y2k::palette::PaletteId::dualAccent;
    bandLowRgb24  = y2k::bands::kDefaultLowRgb24;
    bandMidRgb24  = y2k::bands::kDefaultMidRgb24;
    bandHighRgb24 = y2k::bands::kDefaultHighRgb24;

    y2k::palette::PaletteId loadedScatter = y2k::palette::PaletteId::dualAccent;
    if (y2k::palette::loadPaletteId (state, "scatterPaletteId", loadedScatter))
    {
        if (loadedScatter == y2k::palette::PaletteId::threeBand)
        {
            bandColour   = true;
            scatterColor = y2k::palette::PaletteId::dualAccent;
        }
        else
        {
            scatterColor = loadedScatter;
            if (state.hasProperty ("bandColour"))
                bandColour = (bool) state.getProperty ("bandColour");
        }
    }
    else
    {
        // Lossless legacy migration from mutually-exclusive bandColour / gradientColour booleans
        const bool legacyBand = state.hasProperty ("bandColour") ? (bool) state.getProperty ("bandColour") : false;
        const bool legacyGrad = state.hasProperty ("gradientColour") ? (bool) state.getProperty ("gradientColour") : (! legacyBand);
        bandColour   = legacyBand;
        scatterColor = legacyGrad ? y2k::palette::PaletteId::dualAccent : y2k::palette::PaletteId::theme;
    }
    y2k::palette::loadRgb24 (state, "bandLowColour",  bandLowRgb24);
    y2k::palette::loadRgb24 (state, "bandMidColour",  bandMidRgb24);
    y2k::palette::loadRgb24 (state, "bandHighColour", bandHighRgb24);
    if (state.hasProperty ("crossLow"))      crossLowHz    = juce::jlimit (80.0f, 1000.0f, (float) (double) state.getProperty ("crossLow"));
    if (state.hasProperty ("crossHigh"))     crossHighHz   = juce::jlimit (500.0f, 10000.0f, (float) (double) state.getProperty ("crossHigh"));
    if (state.hasProperty ("autoGain"))      autoGain      = (bool) state.getProperty ("autoGain");
    if (state.hasProperty ("showRings"))     showRings     = (bool) state.getProperty ("showRings");
    if (state.hasProperty ("dotSize"))       dotSize       = juce::jlimit (1.0f, 6.0f, (float) (double) state.getProperty ("dotSize"));
    if (state.hasProperty ("fadeSpeed"))     fadeSpeed     = juce::jlimit (0.2f, 4.0f, (float) (double) state.getProperty ("fadeSpeed"));
    if (state.hasProperty ("timeScale"))     timeScale     = juce::jlimit (0.10f, 1.0f, (float) (double) state.getProperty ("timeScale"));
    if (state.hasProperty ("waveGainDb"))    waveGainDb    = juce::jlimit (-12.0f, 18.0f, (float) (double) state.getProperty ("waveGainDb"));
    if (state.hasProperty ("lineWidth"))     lineWidth     = juce::jlimit (1.0f, 4.0f, (float) (double) state.getProperty ("lineWidth"));
    if (state.hasProperty ("fillWave"))      fillWave      = (bool) state.getProperty ("fillWave");
    if (state.hasProperty ("showGrid"))      showGrid      = (bool) state.getProperty ("showGrid");
    if (state.hasProperty ("scatterGainDb")) scatterGainDb = juce::jlimit (-12.0f, 18.0f, (float) (double) state.getProperty ("scatterGainDb"));
    if (state.hasProperty ("holdSlowdown"))  holdSlowdown  = juce::jlimit (kMinHoldSlowdown, kMaxHoldSlowdown, (float) (double) state.getProperty ("holdSlowdown"));
    if (state.hasProperty ("holdFreeze"))    holdFreeze    = (bool) state.getProperty ("holdFreeze");

    if (! autoGain)
        autoGainFactor = std::pow (10.0f, scatterGainDb * 0.05f);
    zoom.reset (autoGainFactor);
    liveSync.setTriggerChannel (waveChannel);
    if (holdSync != nullptr)
        holdSync->setTriggerChannel (waveChannel);
    splitter.setCrossover (crossLowHz, crossHighHz);
    if (xyBandActive())
        refreshBandSplit();
    trailNeedsClear = true;

    refreshWaveformTrace();
    invalidateStaticLayer();
    invalidateDynamicLayer();
    buildGlSnapshot();
    refreshControlPanel();
    repaint();
}

void OscilloscopeModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    const auto hasWaveTrace = [this] { return isThemeExclusive() || displayMode == DisplayMode::waveform; };
    const auto isWave = [this] { return ! isThemeExclusive() && displayMode == DisplayMode::waveform; };
    const auto isPitchWave = [this]
    {
        return usesTimeTrace() && waveSyncMode == WaveSyncMode::pitch;
    };
    const auto hasTimeWindow = [this]
    {
        return usesTimeTrace()
            && ! (waveSyncMode == WaveSyncMode::pitch && pitchCycle == PitchCycle::single);
    };
    const auto isScatter = [this] { return ! isThemeExclusive() && displayMode != DisplayMode::waveform; };

    out.push_back (ParamDef::choice ("displayMode", "Display type",
        { "Waveform", "X-Y", "Lissajous" },
        "Waveform: signal against time. X-Y: left against right. Lissajous: the same turned 45 degrees (mid / side).")
        .in ("View"));
    out.push_back (ParamDef::toggle ("showGrid", "Grid",
        "Show the dotted background grid, centre crosshairs, and quarter dividers.")
        .in ("View"));

    out.push_back (ParamDef::choice ("waveSyncMode", "Sync mode",
        { "Pitch", "Recent" },
        "Pitch: locks onto the fundamental pitch using autocorrelation so the waveform stands still. "
        "Recent: shows the latest audio scrolling freely.")
        .in ("Waveform").when (hasWaveTrace));
    out.push_back (ParamDef::choice ("pitchCycle", "Cycle",
        { "Multi", "Single" },
        "Multi: shows multiple cycles in the time window. "
        "Single: locks the view to a single waveform cycle for maximum clarity. Only available in Pitch mode.")
        .in ("Waveform").when (isPitchWave));
    out.push_back (ParamDef::choice ("waveChannel", "Channels",
        { "Left", "Right", "Both" },
        "Which channel traces to draw.").in ("Waveform").when (hasWaveTrace));
    out.push_back (ParamDef::slider ("timeScale", "Time window", 0.10, 1.0, 0.05, " x",
        "Zooms the horizontal time span. Lower values magnify fewer waveform cycles.", 0.50)
        .in ("Waveform").when (hasTimeWindow));
    out.push_back (ParamDef::slider ("waveGainDb", "Vertical zoom", -12.0, 18.0, 1.0, " dB",
        "Boosts or attenuates waveform display height without changing audio.")
        .in ("Waveform").when (hasWaveTrace));
    out.push_back (ParamDef::slider ("lineWidth", "Line thickness", 1.0, 4.0, 0.2, " px",
        "Stroke thickness of the oscilloscope trace.")
        .in ("Waveform").when (hasWaveTrace));
    out.push_back (ParamDef::toggle ("fillWave", "Fill under wave",
        "Add a subtle translucent fill between the waveform trace and the centre zero line.")
        .in ("Waveform").when (isWave));

    out.push_back (ParamDef::slider ("dotSize", "Dot size", 1.0, 6.0, 1.0, " px",
        "Side length of each dot.").in ("Scatter").when (isScatter));
    out.push_back (ParamDef::slider ("fadeSpeed", "Fade speed", 0.2, 4.0, 0.1, "x",
        "How fast old dots disappear. 1.0 is the classic trail; higher is shorter, lower leaves long tails.")
        .in ("Scatter").when (isScatter));
    out.push_back (ParamDef::toggle ("autoGain", "Auto zoom",
        "Scales the picture so the loudest point stays inside the screen.").in ("Scatter").when (isScatter));
    out.push_back (ParamDef::slider ("scatterGainDb", "Manual zoom", -12.0, 18.0, 1.0, " dB",
        "Fixed zoom level for X-Y / Lissajous when Auto zoom is turned OFF.")
        .in ("Scatter").when ([this] { return ! isThemeExclusive() && displayMode != DisplayMode::waveform && ! autoGain; }));
    out.push_back (ParamDef::toggle ("showRings", "Level rings",
        "Concentric rings with dB labels behind the dots.").in ("Scatter").when (isScatter));

    out.push_back (ParamDef::choice ("waveColor", "Colour mode",
        y2k::palette::standardVizLabels ({ "Phosphor" }),
        "Waveform trace colour scheme. Dual Accent contrasts Left vs Right even on monochrome themes.")
        .in ("Colour").when (hasWaveTrace));
    out.push_back (ParamDef::toggle ("bandColour", "3-Band colour",
        "Split audio into Low, Mid and High frequency bands and colour each band separately.")
        .in ("Colour").when (isScatter));
    out.push_back (ParamDef::choice ("scatterColor", "Colour mode",
        y2k::palette::scatterLabels(),
        "Radial scatter colour scheme when 3-Band colour is OFF: Theme, Dual Accent (centre-to-rim contrast), or studio palettes.")
        .in ("Colour").when ([this] { return ! isThemeExclusive() && displayMode != DisplayMode::waveform && ! bandColour; }));
    out.push_back (ParamDef::colour ("bandLowColour", "Low colour",
        y2k::bands::kDefaultLowRgb24,
        "Colour for low-frequency band dots below the Low / mid split.")
        .in ("Colour").when ([this] { return ! isThemeExclusive() && xyBandActive(); }));
    out.push_back (ParamDef::colour ("bandMidColour", "Mid colour",
        y2k::bands::kDefaultMidRgb24,
        "Colour for mid-frequency band dots between the two split frequencies.")
        .in ("Colour").when ([this] { return ! isThemeExclusive() && xyBandActive(); }));
    out.push_back (ParamDef::colour ("bandHighColour", "High colour",
        y2k::bands::kDefaultHighRgb24,
        "Colour for high-frequency band dots above the Mid / high split.")
        .in ("Colour").when ([this] { return ! isThemeExclusive() && xyBandActive(); }));
    out.push_back (ParamDef::slider ("crossLow", "Low / mid split", 80.0, 1000.0, 10.0, " Hz",
        "Frequencies below this crossover belong to the Low band.", 200.0)
        .in ("Colour").when ([this] { return ! isThemeExclusive() && xyBandActive(); }));
    out.push_back (ParamDef::slider ("crossHigh", "Mid / high split", 500.0, 10000.0, 100.0, " Hz",
        "Frequencies above this crossover belong to the High band.", 2000.0)
        .in ("Colour").when ([this] { return ! isThemeExclusive() && xyBandActive(); }));

    out.push_back (ParamDef::slider ("holdSlowdown", "Slowdown",
        (double) kMinHoldSlowdown, (double) kHoldFreezeSliderValue, 1.0, "x",
        "How much time slows down while holding the canvas (1x = live, 50x = classic slow-mo, far right = complete freeze).",
        35.0)
        .in ("Interact")
        .format (
            [] (double v) -> juce::String
            {
                if (v >= (double) kHoldFreezeSliderValue - 0.5)
                    return y2k::tr ("Freeze");
                return juce::String (juce::roundToInt (v)) + "x";
            },
            [] (const juce::String& text) -> double
            {
                const auto t = text.trim().toLowerCase();
                if (t == "freeze" || t == "still" || t == "inf" || t == "0"
                    || t == y2k::tr ("Freeze").trim().toLowerCase()
                    || t == juce::String::fromUTF8 ("\xe9\x9d\x99\xe6\xad\xa2")
                    || t == juce::String::fromUTF8 ("\xe5\xae\x8c\xe5\x85\xa8\xe9\x9d\x99\xe6\xad\xa2"))
                    return (double) kHoldFreezeSliderValue;
                const double parsed = t.trimCharactersAtEnd ("xX").getDoubleValue();
                if (parsed <= 0.0)
                    return (double) kHoldFreezeSliderValue;
                return juce::jlimit ((double) kMinHoldSlowdown, (double) kMaxHoldSlowdown, parsed);
            }));
    out.push_back (ParamDef::toggle ("holdFreeze", "Complete freeze",
        "ON: holding the canvas completely freezes the waveform or scatter display until released.")
        .in ("Interact"));
}

double OscilloscopeModule::getParamValue (const juce::String& id) const
{
    if (id == "displayMode")    return (double) (int) displayMode;
    if (id == "waveSyncMode")   return (double) (int) waveSyncMode;
    if (id == "pitchCycle")     return (double) (int) pitchCycle;
    if (id == "showGrid")       return showGrid ? 1.0 : 0.0;
    if (id == "waveChannel")    return (double) waveChannel;
    if (id == "timeScale")      return (double) timeScale;
    if (id == "waveGainDb")     return (double) waveGainDb;
    if (id == "lineWidth")      return (double) lineWidth;
    if (id == "fillWave")       return fillWave ? 1.0 : 0.0;
    if (id == "waveColor")      return (double) y2k::palette::indexInRoster (kOscWaveColorRoster.data(), kOscWaveColorCount, waveColor, 0);
    if (id == "scatterColor")   return (double) y2k::palette::indexInRoster (y2k::palette::scatterRoster().data(), y2k::palette::kScatterCount, scatterColor, 1);
    if (id == "gradientColour") return (scatterColor != y2k::palette::PaletteId::theme && ! bandColour) ? 1.0 : 0.0;
    if (id == "bandColour")     return bandColour ? 1.0 : 0.0;
    if (id == "bandLowColour")  return (double) bandLowRgb24;
    if (id == "bandMidColour")  return (double) bandMidRgb24;
    if (id == "bandHighColour") return (double) bandHighRgb24;
    if (id == "crossLow")       return (double) crossLowHz;
    if (id == "crossHigh")      return (double) crossHighHz;
    if (id == "autoGain")       return autoGain ? 1.0 : 0.0;
    if (id == "scatterGainDb")  return (double) scatterGainDb;
    if (id == "showRings")      return showRings ? 1.0 : 0.0;
    if (id == "dotSize")        return (double) dotSize;
    if (id == "fadeSpeed")      return (double) fadeSpeed;
    if (id == "holdSlowdown")   return holdFreeze ? (double) kHoldFreezeSliderValue : (double) holdSlowdown;
    if (id == "holdFreeze")     return holdFreeze ? 1.0 : 0.0;
    return 0.0;
}

void OscilloscopeModule::setParamValue (const juce::String& id, double v)
{
    if (id == "displayMode")
    {
        setDisplayMode ((DisplayMode) juce::jlimit (0, 2, juce::roundToInt (v)));
        return;
    }
    if (id == "waveSyncMode")
    {
        setWaveSyncMode ((WaveSyncMode) juce::jlimit (0, 1, juce::roundToInt (v)));
        return;
    }
    if (id == "pitchCycle")
    {
        setPitchCycle ((PitchCycle) juce::jlimit (0, 1, juce::roundToInt (v)));
        return;
    }

    if (id == "waveChannel")
    {
        waveChannel = juce::jlimit (0, 2, juce::roundToInt (v));
        liveSync.setTriggerChannel (waveChannel);
        if (holdSync != nullptr)
            holdSync->setTriggerChannel (waveChannel);
        if (usesTimeTrace() && waveSyncMode == WaveSyncMode::pitch)
        {
            if (hold.active && holdSync != nullptr) holdSync->updateNow();
            else                                    liveSync.updateNow();
        }
        refreshWaveformTrace();
    }
    else if (id == "showGrid")    { showGrid = v >= 0.5; invalidateStaticLayer(); }
    else if (id == "timeScale")   { timeScale = juce::jlimit (0.10f, 1.0f, (float) v); refreshWaveformTrace(); }
    else if (id == "waveGainDb")  waveGainDb  = juce::jlimit (-12.0f, 18.0f, (float) v);
    else if (id == "lineWidth")   lineWidth   = juce::jlimit (1.0f, 4.0f, (float) v);
    else if (id == "fillWave")    fillWave    = v >= 0.5;
    else if (id == "waveColor")
    {
        waveColor = y2k::palette::paletteAtRoster (kOscWaveColorRoster.data(), kOscWaveColorCount, juce::roundToInt (v));
    }
    else if (id == "scatterColor")
    {
        const auto next = y2k::palette::paletteAtRoster (y2k::palette::scatterRoster().data(),
                                                         y2k::palette::kScatterCount,
                                                         juce::roundToInt (v));
        if (scatterColor != next)
        {
            scatterColor = next;
            trailNeedsClear = true;
            glForceTrailClear.store (true, std::memory_order_release);
        }
    }
    else if (id == "gradientColour")
    {
        const bool next = (v >= 0.5);
        const auto target = next ? y2k::palette::PaletteId::dualAccent : y2k::palette::PaletteId::theme;
        if (scatterColor != target || bandColour)
        {
            bandColour   = false;
            scatterColor = target;
            trailNeedsClear = true;
            glForceTrailClear.store (true, std::memory_order_release);
        }
    }
    else if (id == "bandColour")
    {
        const bool next = (v >= 0.5);
        if (bandColour != next)
        {
            bandColour = next;
            trailNeedsClear = true;
            glForceTrailClear.store (true, std::memory_order_release);
            if (xyBandActive())
            {
                splitter.setCrossover (crossLowHz, crossHighHz);
                refreshBandSplit();
            }
        }
    }
    else if (id == "bandLowColour")  { bandLowRgb24  = y2k::palette::paramDoubleToRgb24 (v); trailNeedsClear = true; glForceTrailClear.store (true, std::memory_order_release); }
    else if (id == "bandMidColour")  { bandMidRgb24  = y2k::palette::paramDoubleToRgb24 (v); trailNeedsClear = true; glForceTrailClear.store (true, std::memory_order_release); }
    else if (id == "bandHighColour") { bandHighRgb24 = y2k::palette::paramDoubleToRgb24 (v); trailNeedsClear = true; glForceTrailClear.store (true, std::memory_order_release); }
    else if (id == "crossLow")    { crossLowHz  = (float) v; splitter.setCrossover (crossLowHz, crossHighHz); if (xyBandActive()) refreshBandSplit(); trailNeedsClear = true; }
    else if (id == "crossHigh")   { crossHighHz = (float) v; splitter.setCrossover (crossLowHz, crossHighHz); if (xyBandActive()) refreshBandSplit(); trailNeedsClear = true; }
    else if (id == "autoGain")
    {
        const bool next = v >= 0.5;
        if (autoGain != next)
        {
            autoGain = next;
            if (! autoGain)
                autoGainFactor = std::pow (10.0f, scatterGainDb * 0.05f);
            zoom.reset (autoGainFactor);
            trailNeedsClear          = true;
            invalidateStaticLayer();
        }
    }
    else if (id == "scatterGainDb")
    {
        scatterGainDb = juce::jlimit (-12.0f, 18.0f, (float) v);
        if (! autoGain)
        {
            autoGainFactor  = std::pow (10.0f, scatterGainDb * 0.05f);
            trailNeedsClear = true;
        }
    }
    else if (id == "showRings")   showRings = v >= 0.5;
    else if (id == "dotSize")     dotSize   = juce::jlimit (1.0f, 6.0f, (float) v);
    else if (id == "fadeSpeed")   fadeSpeed = juce::jlimit (0.2f, 4.0f, (float) v);
    else if (id == "holdSlowdown")
    {
        if (v >= (double) kHoldFreezeSliderValue - 0.5)
        {
            holdFreeze = true;
        }
        else
        {
            holdFreeze   = false;
            holdSlowdown = juce::jlimit (kMinHoldSlowdown, kMaxHoldSlowdown, (float) v);
        }
    }
    else if (id == "holdFreeze")
    {
        holdFreeze = (v >= 0.5);
    }
    else return;

    invalidateDynamicLayer();
    buildGlSnapshot();
    repaint();
}

void OscilloscopeModule::setDisplayMode(DisplayMode m)
{
    if (displayMode == m) return;
    displayMode = m;
    trailNeedsClear = true;
    if (displayMode == DisplayMode::waveform)
    {
        if (waveSyncMode == WaveSyncMode::pitch)
        {
            if (hold.active && holdSync != nullptr) holdSync->updateNow();
            else                                    liveSync.updateNow();
        }
        refreshWaveformTrace();
    }
    else if (xyBandActive())
    {
        refreshBandSplit();
    }
    invalidateStaticLayer();
    invalidateDynamicLayer();
    // v2.9.3：三种模式都支持 GL 直渲染；切换后立即重建快照，避免旧模式闪一帧
    buildGlSnapshot();
    refreshControlPanel();
    repaint();
}

void OscilloscopeModule::setWaveSyncMode (WaveSyncMode m)
{
    if (waveSyncMode == m) return;
    waveSyncMode = m;
    if (usesTimeTrace() && waveSyncMode == WaveSyncMode::pitch)
    {
        if (hold.active && holdSync != nullptr) holdSync->updateNow();
        else                                    liveSync.updateNow();
    }
    refreshWaveformTrace();
    invalidateDynamicLayer();
    buildGlSnapshot();
    refreshControlPanel();
    repaint();
}

void OscilloscopeModule::setPitchCycle (PitchCycle c)
{
    if (pitchCycle == c) return;
    pitchCycle = c;
    refreshWaveformTrace();
    invalidateDynamicLayer();
    buildGlSnapshot();
    refreshControlPanel();
    repaint();
}

// ----------------------------------------------------------
// 按住慢放（参照 SpectrumModule 的子弹时间，状态机见 HoldSlowMo）
// ----------------------------------------------------------
void OscilloscopeModule::onToyInteractionEnabledChanged (bool enabled)
{
    juce::ignoreUnused (enabled);
}

void OscilloscopeModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);   // 保留基类行为（toFront / 右键菜单 / 边缘拖拽）

    if (isPanelChromePointerActive() || isResizeEdgePoint (e.getPosition()))
        return;

    // 只在"左键按在画布内部（避开边缘缩放热区）"时进入慢放（按住看数据与 Toybox 点击特效开关解耦）；抽屉是子组件，
    //   点击它不会走到这里。
    if (e.mods.isLeftButtonDown()
        && getCanvasBounds (getContentBounds()).contains (e.getPosition())
        && ! getControlDrawerBounds().contains (e.getPosition()))
    {
        hold.press();
        holdPendingStart = true;   // 下一帧到达时用当前帧窗口作为历史起点
        invalidateDynamicLayer();
        buildGlSnapshot();
        if (! requestGlFrameOnly())
            repaintFrameContent();
    }
}

void OscilloscopeModule::mouseUp (const juce::MouseEvent& e)
{
    ModulePanel::mouseUp (e);

    if (hold.active || holdPendingStart)
        endHold();
}

void OscilloscopeModule::beginHold (const AnalyserHub::FrameSnapshot& frame)
{
    history.begin (frame);
    holdPlayPos      = (double) history.totalWritten();   // 读指针从"实时"出发
    holdSyncCursor   = history.totalWritten();
    holdPendingStart = false;

    if (holdSync == nullptr)
        holdSync = std::make_unique<y2k::osc::OscilloscopeSync> (liveSync);
    else
        *holdSync = liveSync;

    holdEndExact = (double) holdSync->totalSamples();
}

void OscilloscopeModule::endHold()
{
    // 松手直接回到实时：下一帧 onFrame 走实时分支
    hold.release();
    holdPendingStart = false;
    history.end();
    holdSyncCursor = 0;
    holdEndExact   = 0.0;
    refreshWaveformTrace();
    invalidateDynamicLayer();
    buildGlSnapshot();
    if (! requestGlFrameOnly())
        repaintFrameContent();
}

int OscilloscopeModule::getMultiWindowSamples() const noexcept
{
    return juce::jlimit (64, AnalyserHub::oscilloscopeBufferSize,
                         juce::roundToInt ((float) AnalyserHub::oscilloscopeBufferSize * timeScale));
}

juce::String OscilloscopeModule::getWaveModeTag() const
{
    if (waveSyncMode == WaveSyncMode::recent)
        return y2k::tr ("Recent");
    if (pitchCycle == PitchCycle::single)
        return y2k::tr ("Pitch") + " / " + y2k::tr ("Single");
    return y2k::tr ("Pitch");
}

void OscilloscopeModule::refreshWaveformTrace()
{
    const bool   isPitch     = (waveSyncMode == WaveSyncMode::pitch);
    const bool   isSingle    = (isPitch && pitchCycle == PitchCycle::single);
    const int    multiWin    = getMultiWindowSamples();

    if (hold.active && holdSync != nullptr && holdSync->totalSamples() > 0)
    {
        waveTraceInfo = holdSync->extractTrace (isPitch, isSingle, multiWin,
                                                holdEndExact, waveTraceL, waveTraceR);
    }
    else if (liveSync.totalSamples() > 0)
    {
        waveTraceInfo = liveSync.extractTrace (isPitch, isSingle, multiWin,
                                               0.0, waveTraceL, waveTraceR);
    }
    else
    {
        waveTraceL.clear();
        waveTraceR.clear();
        waveTraceInfo = {};
    }

    ++waveTraceGen;
}

void OscilloscopeModule::setHoldActiveForTest (bool active)
{
    if (active)
    {
        hold.press();
        holdPendingStart = true;
        invalidateDynamicLayer();
        buildGlSnapshot();
    }
    else if (hold.active || holdPendingStart)
    {
        endHold();
    }
}

// ----------------------------------------------------------
// onFrame：Hub 分发器回调
// ----------------------------------------------------------
void OscilloscopeModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this)) return;
    processFrameSnapshot (frame);
}

void OscilloscopeModule::processFrameSnapshot (const AnalyserHub::FrameSnapshot& frame)
{
    if (! frame.has (AnalyserHub::Kind::Oscilloscope)) return;

    const int n = (int) std::min (frame.oscL.size(), frame.oscR.size());
    if (n <= 0)
        return;
    const double fs = hub.getSampleRate();

    const float framePeak = y2k::lab::findStereoTailPeakAbs (frame.oscL.data(), frame.oscR.data(), n, n);
    const auto curCanvas = getCanvasBounds (getContentBounds());
    const auto curAppGen = PinkXP::getAppearanceGeneration();
    const juce::uint64 curSilentKey =
        ((juce::uint64) (uint32_t) curCanvas.getWidth() << 48)
        ^ ((juce::uint64) (uint32_t) curCanvas.getHeight() << 32)
        ^ ((juce::uint64) curAppGen * 2654435761ull)
        ^ ((juce::uint64) ((uint32_t) displayMode
                         | ((uint32_t) waveSyncMode << 3)
                         | ((uint32_t) pitchCycle << 5)
                         | ((uint32_t) (waveChannel & 7) << 7)
                         | ((uint32_t) waveColor << 10)
                         | ((uint32_t) scatterColor << 15)
                         | (showGrid ? (1u << 20) : 0u)
                         | (showRings ? (1u << 21) : 0u)
                         | (fillWave ? (1u << 22) : 0u)
                         | (bandColour ? (1u << 23) : 0u)
                         | (PinkXP::isChromaKeySkin() ? (1u << 24) : 0u)));

    if (! hold.active && ! holdPendingStart)
    {
        if (framePeak == 0.0f)
        {
            const std::uint64_t totalNow = (std::uint64_t) frame.oscTotalSamples;
            const std::uint64_t deltaNow = (hasIngestedOsc && totalNow >= lastIngestedOscTotal)
                                               ? std::min<std::uint64_t> (totalNow - lastIngestedOscTotal, (std::uint64_t) n)
                                               : (std::uint64_t) n;
            silentSamplesRun_ = std::min<std::uint64_t> ((std::uint64_t) y2k::osc::OscilloscopeSync::kRawRingSize * 2u,
                                                         silentSamplesRun_ + deltaNow);
            silentTrailDecaySec_ = juce::jmin (30.0f, silentTrailDecaySec_ + frame.dtSec);

            const bool waveSettled = usesTimeTrace()
                                  && (silentSamplesRun_ >= (std::uint64_t) y2k::osc::OscilloscopeSync::kRawRingSize);
            const float scatterSettleSec = 4.5f / juce::jmax (0.2f, fadeSpeed);
            const bool scatterSettled = ! usesTimeTrace()
                                     && (! trailNeedsClear)
                                     && (silentTrailDecaySec_ >= scatterSettleSec);
            if ((waveSettled || scatterSettled) && settledSilentKey_ == curSilentKey)
            {
                lastIngestedOscTotal = totalNow;
                hasIngestedOsc       = true;
                return;
            }
        }
        else
        {
            silentSamplesRun_    = 0;
            silentTrailDecaySec_ = 0.0f;
            settledSilentKey_    = 0;
        }
    }
    else
    {
        settledSilentKey_ = 0;
    }

    // 始终把新增的连续立体声样本无缺口压入 liveSync（采样率变化或重置自动处理）
    liveSync.prepare (fs);
    liveSync.setTriggerChannel (waveChannel);
    const bool wantLivePitchUpdate = (usesTimeTrace() && waveSyncMode == WaveSyncMode::pitch);

    const std::uint64_t total = (std::uint64_t) frame.oscTotalSamples;
    if (! hasIngestedOsc || total < lastIngestedOscTotal)
    {
        liveSync.reset();
        liveSync.pushStereo (frame.oscL.data(), frame.oscR.data(), n, wantLivePitchUpdate);
        lastIngestedOscTotal = total;
        hasIngestedOsc       = true;
    }
    else if (total > lastIngestedOscTotal)
    {
        const std::uint64_t fresh = total - lastIngestedOscTotal;
        const int count = (int) std::min<std::uint64_t> (fresh, (std::uint64_t) n);
        const int offset = n - count;
        liveSync.pushStereo (frame.oscL.data() + offset, frame.oscR.data() + offset, count, wantLivePitchUpdate);
        lastIngestedOscTotal = total;
    }

    bool holdFrameCapturedThisTick = false;
    if (hold.active)
    {
        const bool startingHold = (holdPendingStart || ! history.isRecording());
        if (startingHold)
        {
            beginHold (frame);
            holdFrameCapturedThisTick = true;
        }
        else if (! holdFreeze)
        {
            // ---- 慢放：从长历史里按"被拉长 holdSlowdown 倍的时间"推进读指针 ----
            history.feed (frame);
            holdPlayPos += (double) hold.dilate (frame.dtSec, holdSlowdown) * fs;
            const double hi = (double) history.totalWritten();
            const double lo = (double) history.oldestReadable() + (double) n;
            holdPlayPos = juce::jlimit (lo < hi ? lo : hi, hi, holdPlayPos);
        }

        if (startingHold || ! holdFreeze)
        {
            // 同步推进慢放专用的 holdSync（保留精确分数样本末尾位置，实现任意倍率慢放零抖动平移/演进）
            if (holdSync != nullptr)
            {
                holdSync->prepare (fs);
                holdSync->setTriggerChannel (waveChannel);

                const std::uint64_t targetSample = std::min<std::uint64_t> (
                    (std::uint64_t) std::ceil (holdPlayPos), history.totalWritten());

                if (targetSample > holdSyncCursor)
                {
                    const std::uint64_t diff = targetSample - holdSyncCursor;
                    const int feedN = (int) std::min<std::uint64_t> (
                        diff, (std::uint64_t) y2k::osc::OscilloscopeSync::kRawRingSize);
                    readBufL.resize ((size_t) feedN);
                    readBufR.resize ((size_t) feedN);
                    history.read (targetSample, feedN, readBufL.data(), readBufR.data());
                    holdSync->pushStereo (readBufL.data(), readBufR.data(), feedN, false);
                    holdSyncCursor = targetSample;
                }

                if (usesTimeTrace() && waveSyncMode == WaveSyncMode::pitch)
                    holdSync->updateNow();

                const double fracBehind = std::max (0.0, (double) holdSyncCursor - holdPlayPos);
                holdEndExact = std::max (0.0, (double) holdSync->totalSamples() - fracBehind);
            }

            readBufL.resize ((size_t) n);
            readBufR.resize ((size_t) n);
            history.read ((std::uint64_t) holdPlayPos, n, readBufL.data(), readBufR.data());

            snapshotL.resize (n);
            snapshotR.resize (n);
            std::memcpy (snapshotL.getRawDataPointer(), readBufL.data(), (size_t) n * sizeof (float));
            std::memcpy (snapshotR.getRawDataPointer(), readBufR.data(), (size_t) n * sizeof (float));
            snapshotBaseIndex = (juce::int64) (std::uint64_t) holdPlayPos - (juce::int64) n;
        }
    }
    else
    {
        // Phase F 优化：std::array → juce::Array 改 memcpy 批量拷贝
        snapshotL.resize(n);
        snapshotR.resize(n);
        std::memcpy (snapshotL.getRawDataPointer(), frame.oscL.data(), (size_t) n * sizeof (float));
        std::memcpy (snapshotR.getRawDataPointer(), frame.oscR.data(), (size_t) n * sizeof (float));
        snapshotBaseIndex = (juce::int64) frame.oscTotalSamples - (juce::int64) n;
    }

    const bool frozenHoldSteady = (hold.active && holdFreeze && ! holdFrameCapturedThisTick);

    if (usesTimeTrace() && ! frozenHoldSteady)
        refreshWaveformTrace();

    // 方案 A：只有数据真正变化才标脏动态层，避免每帧无谓软件重绘
    if (snapshotChangedSinceLastDraw())
        dynamicLayerDirty = true;

    const bool scatter = ! usesTimeTrace();
    bool overlayDirty = false;

    // v1.8.5 XY/Lissajous 自动缩放：峰值驱动（避免 RMS 过度补偿）
    //   · 每帧取样本最大欧氏距离 sqrt(L²+R²)，累计一秒后平滑缩放
    //   · 每秒结算一次：gain = 1.0 / 周期峰值 → 峰值落在边界
    //   · 与上周期的 gain 差 <10% 则不缩放，避免频繁抖动
    if (scatter && autoGain && n > 0 && ! frozenHoldSteady)
    {
        float frameMaxSq = 0.0f;
        const int nr = juce::jmin (snapshotL.size(), snapshotR.size());
        const float* const pL = snapshotL.getRawDataPointer();
        const float* const pR = snapshotR.getRawDataPointer();
        for (int i = 0; i < nr; ++i)
        {
            const float l = pL[i];
            const float r = pR[i];
            const float distSq = l * l + r * r;
            if (distSq > frameMaxSq) frameMaxSq = distSq;
        }
        const float frameMax = (frameMaxSq > 0.0f) ? std::sqrt (frameMaxSq) : 0.0f;
        const float next = zoom.advance (autoGainFactor, frameMax, 1.f, frame.dtSec);
        if (next != autoGainFactor)
        {
            autoGainFactor = next;
            dynamicLayerDirty = true;
            overlayDirty = true;
        }
    }

    // 频段染色：把当前窗口的 L/R 滤成低 / 中 / 高三路（仅 X-Y / 李萨如 + 开启时才付费）
    if (xyBandActive() && ! frozenHoldSteady)
        refreshBandSplit();

    // 散点残影：累计 dt，供 buildGlSnapshot 换算与帧率无关的衰减系数
    //   · 完全静止时冻结残影（不衰减）；慢放时同步按 holdSlowdown 放慢残影衰减
    if (scatter)
    {
        if (hold.active && holdFreeze)
            trailDtAccumSec = 0.0f;
        else if (hold.active)
            trailDtAccumSec = juce::jmin (0.5f, trailDtAccumSec + hold.dilate (frame.dtSec, holdSlowdown));
        else
            trailDtAccumSec = juce::jmin (0.5f, trailDtAccumSec + frame.dtSec);
    }

    // v2.9.3：同步生成 GL 直渲染快照（waveform / XY / Lissajous 三种模式）
    buildGlSnapshot();

    if (! hold.active && ! holdPendingStart && framePeak == 0.0f)
    {
        const bool waveSettled = usesTimeTrace()
                              && (silentSamplesRun_ >= (std::uint64_t) y2k::osc::OscilloscopeSync::kRawRingSize);
        const float scatterSettleSec = 4.5f / juce::jmax (0.2f, fadeSpeed);
        const bool scatterSettled = ! usesTimeTrace()
                                 && (! trailNeedsClear)
                                 && (silentTrailDecaySec_ >= scatterSettleSec);
        if (waveSettled || scatterSettled)
            settledSilentKey_ = curSilentKey;
    }

    // GL 已接管且覆层文字（自动缩放倍率/环标签）未变化时，仅唤醒宿主 GL 线程出帧，
    //   避免 4~6 路示波器每帧触发 60Hz JUCE 软件 CachedImage 重绘与纹理上传。
    if (overlayDirty || ! requestGlFrameOnly())
        repaintFrameContent();
}

// ----------------------------------------------------------
// 配色 / 散点几何（GL 与 CPU 回退共用）
// ----------------------------------------------------------
OscilloscopeModule::WaveColours OscilloscopeModule::waveColours() const
{
    WaveColours c;
    const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);
    if (waveColor == y2k::palette::PaletteId::theme)
    {
        const auto id = PinkXP::getCurrentSkin();
        if (PinkXP::hasTrioDisplayRim (id))
        {
            const auto inks = PinkXP::Millennium::Scale::signalInks();
            c.lMain = inks.highlight;
            c.rMain = inks.body;
            c.lGlow = c.lMain.withAlpha (.35f);
            c.rGlow = c.rMain.withAlpha (.35f);
            return c;
        }
        const auto lCol = y2k::palette::meterPrimaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.5f);
        // The phone LCD uses two ink densities even when both accents have the same hue.
        const auto rCol = id == PinkXP::SkinId::flipPhone
                              ? PinkXP::Craft::readableAccentOn (PinkXP::accent2, PinkXP::content, 3.0f)
                              : y2k::palette::meterSecondaryOn (PinkXP::content, false, PinkXP::chartRamp[6], darkCanvas ? 2.8f : 2.5f);
        c.lMain = lCol;
        c.lGlow = lCol.withAlpha (0.35f);
        c.rMain = rCol;
        c.rGlow = (PinkXP::Craft::hasDistinctAccent2() ? rCol : PinkXP::chartRamp[5]).withAlpha (0.35f);
        return c;
    }
    if (waveColor == y2k::palette::PaletteId::dualAccent)
    {
        const auto lCol = y2k::palette::meterPrimaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.5f);
        const auto rCol = y2k::palette::synthDualSecondaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.5f);
        c.lMain = lCol;
        c.lGlow = lCol.withAlpha (0.35f);
        c.rMain = rCol;
        c.rGlow = rCol.withAlpha (0.35f);
        return c;
    }

    const auto lCol = y2k::palette::samplePalette (waveColor, darkCanvas ? 0.78f : 0.74f, ! darkCanvas);
    const auto rCol = y2k::palette::secondaryTraceColourFor (waveColor, darkCanvas, PinkXP::content);
    c.lMain = lCol;
    c.lGlow = lCol.withAlpha (0.35f);
    c.rMain = rCol;
    c.rGlow = rCol.withAlpha (0.35f);
    return c;
}

void OscilloscopeModule::refreshBandSplit()
{
    if (! xyBandActive() || snapshotL.size() <= 1 || snapshotR.size() != snapshotL.size())
        return;

    const int nb = snapshotL.size();
    const double fs = hub.getSampleRate();
    if (fs != splitterRate)
    {
        splitter.prepare (fs, crossLowHz, crossHighHz);
        splitterRate = fs;
    }

    lowL.resize ((size_t) nb);  lowR.resize ((size_t) nb);
    midL.resize ((size_t) nb);  midR.resize ((size_t) nb);
    highL.resize ((size_t) nb); highR.resize ((size_t) nb);

    splitter.split (snapshotL.getRawDataPointer(), snapshotR.getRawDataPointer(), nb,
                    lowL.data(), lowR.data(), midL.data(), midR.data(),
                    highL.data(), highR.data());
}

void OscilloscopeModule::collectXYPoints (juce::Rectangle<int> canvas, bool rotate45,
                                          std::vector<XYPoint>& out) const
{
    out.clear();
    const int N = juce::jmin (snapshotL.size(), snapshotR.size());
    if (N <= 1) return;

    auto inner = canvas.reduced (6);
    if (inner.getWidth() <= 0 || inner.getHeight() <= 0) return;

    const float cx = (float) inner.getCentreX();
    const float cy = (float) inner.getCentreY();
    const float baseRadius = (float) juce::jmin (inner.getWidth(), inner.getHeight()) * 0.45f;
    const float effectiveRadius = baseRadius * autoGainFactor;
    const auto innerF = inner.toFloat().expanded (1.0f);

    const bool useBand = xyBandActive() && (int) lowL.size() == N;
    const bool useRadialGradient = (! useBand) && xyGradientActive();

    // 统一径向散点 33 档查表（Theme / Dual Accent / Studio 色板共用）
    std::array<juce::Colour, y2k::palette::kRadialLutSize> radialLut;
    if (useRadialGradient)
        y2k::palette::buildRadialScatterLut (scatterColor, radialLut, 1.0f);

    // 三路时每路降密度：3 层点云总量控制在 ~3k 点（GL 顶点流别爆）
    const int stride = juce::jmax (1, N / (useBand ? 1024 : 2048));

    // 单层点云：把 (L,R) 映射到相位仪坐标
    auto pushCloud = [&] (const float* srcL, const float* srcR, juce::Colour col, int layer, bool radialTint)
    {
        for (int i = 0; i < N; i += stride)
        {
            const float rawL = srcL[i];
            const float rawR = srcR[i];
            if (! std::isfinite (rawL) || ! std::isfinite (rawR))
                continue;

            // v1.8.5：样本直接限幅到 ±1，autoGain 在像素映射阶段生效
            const float lx = juce::jlimit (-1.0f, 1.0f, rawL);
            const float ry = juce::jlimit (-1.0f, 1.0f, rawR);

            float px, py;
            if (rotate45)
            {
                const float mid  = (lx + ry) * 0.7071067f;
                const float side = (lx - ry) * 0.7071067f;
                px = cx + side * effectiveRadius;
                py = cy - mid  * effectiveRadius;
            }
            else
            {
                px = cx + lx * effectiveRadius;
                py = cy - ry * effectiveRadius;
            }

            if (! innerF.contains (px, py))
                continue;

            juce::Colour dotC = col;
            if (radialTint)
            {
                const float dist  = std::hypot (px - cx, py - cy);
                const float normR = (baseRadius > 1.0e-3f) ? juce::jlimit (0.0f, 1.0f, dist / baseRadius) : 0.0f;
                dotC = y2k::palette::sampleRadialScatterLut (radialLut, normR);
            }

            // 残影本身负责衰减，点统一用固定 alpha
            out.push_back ({ px, py, 0.9f, dotC, layer });
        }
    };

    if (useBand)
    {
        // 三频段各自独立点云与自定义颜色，不混色
        out.reserve ((size_t) (N / stride * 3 + 3));
        pushCloud (lowL.data(),  lowR.data(),  y2k::palette::rgb24ToColour (bandLowRgb24,  1.0f), 0, false);
        pushCloud (midL.data(),  midR.data(),  y2k::palette::rgb24ToColour (bandMidRgb24,  1.0f), 1, false);
        pushCloud (highL.data(), highR.data(), y2k::palette::rgb24ToColour (bandHighRgb24, 1.0f), 2, false);
    }
    else
    {
        const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);
        out.reserve ((size_t) (N / stride + 1));
        pushCloud (snapshotL.getRawDataPointer(), snapshotR.getRawDataPointer(),
                   y2k::palette::meterPrimaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.5f), 0, useRadialGradient);
    }
}

// ----------------------------------------------------------
// appendWaveformChannelGl —— 零三角函数 / 单预计算 / 共享工作区波形 GL 构建
//   · 严格保留 v3.5.0 2-Pass 胶囊抗锯齿主轨迹（慢放波峰总光通量方差 <0.5%）；
//   · 单通道只算一次 tangents / normals / 二分圆弧法向，供 Glow / Main / Core 共享；
//   · Glow 拐角发单非退化三角（较旧退化 quad 减半）、Core 走精简 1-Pass 亮芯带，
//     并按精确总浮点数一次性扩容线性直写，彻底消除 Neon Cyber / CRT 3× 顶点与三角函数风暴。
// ----------------------------------------------------------
void OscilloscopeModule::appendWaveformChannelGl (std::vector<float>& vertices,
                                                  const std::vector<float>& samples,
                                                  double startOffset,
                                                  double exactSpan,
                                                  juce::Rectangle<int> inner,
                                                  float cy,
                                                  float halfH,
                                                  float ampGain,
                                                  juce::Colour mainCol,
                                                  bool greenScreen,
                                                  const PinkXP::SkinTokens& tokens)
{
    if (inner.getWidth() < 2 || samples.size() < 2 || exactSpan <= 0.0 || mainCol.getFloatAlpha() <= 0.001f)
        return;

    buildWaveSamplePoints (samples, startOffset, exactSpan, inner, cy, halfH, ampGain, waveRawPtsScratch_);
    y2k::osc::simplifyWavePointsPreservingPeaks (waveRawPtsScratch_, wavePtsScratch_, 0.12f);

    const auto& pts = wavePtsScratch_;
    const int count = (int) pts.size();
    if (count < 2)
        return;

    const auto  clipRect = inner.toFloat().expanded (1.5f, 1.5f);
    const float xMin = clipRect.getX(), xMax = clipRect.getRight();
    const float yMin = clipRect.getY(), yMax = clipRect.getBottom();
    auto cx = [xMin, xMax] (float x) noexcept -> float { return juce::jlimit (xMin, xMax, x); };
    auto cyClamp = [yMin, yMax] (float y) noexcept -> float { return juce::jlimit (yMin, yMax, y); };

    const float effWidth = juce::jmax (0.8f, lineWidth * tokens.strokeWidthScale);
    const float halfW    = effWidth * 0.5f;

    const bool isChrome  = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool isGlass   = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool isNeon    = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool isCrt     = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const bool hasGlow   = tokens.strokeGlowPass && ! greenScreen && tokens.strokeGlowAlpha > 0.0f;
    const bool hasCore   = ! greenScreen && (isChrome || isGlass || isNeon || isCrt);

    const float aaPx   = greenScreen ? 0.0f : juce::jlimit (0.85f, 1.00f, 0.85f + halfW * 0.15f);
    const float coreHw = greenScreen ? juce::jmax (0.50f, halfW) : juce::jmax (0.38f, halfW - 0.15f);
    const float outerR = coreHw + aaPx;

    // 1) 单次预计算 tangents / normals / 二分圆弧法向（复用成员变量缓冲，零堆分配、零 trig）
    const int segCount = count - 1;
    waveTangentsScratch_.resize ((size_t) segCount);
    waveNormalsScratch_.resize ((size_t) segCount);
    for (int i = 0; i < segCount; ++i)
    {
        const float dx  = pts[(size_t) (i + 1)].x - pts[(size_t) i].x;
        const float dy  = pts[(size_t) (i + 1)].y - pts[(size_t) i].y;
        const float len = std::sqrt (dx * dx + dy * dy);
        if (len > 1.0e-5f)
        {
            const float inv = 1.0f / len;
            waveTangentsScratch_[(size_t) i] = {  dx * inv, dy * inv };
            waveNormalsScratch_ [(size_t) i] = { -dy * inv, dx * inv };
        }
        else
        {
            waveTangentsScratch_[(size_t) i] = { 1.0f, 0.0f };
            waveNormalsScratch_ [(size_t) i] = { 0.0f, 1.0f };
        }
    }

    waveJoinsScratch_.clear();
    if (waveJoinsScratch_.capacity() < (size_t) segCount + 2u)
        waveJoinsScratch_.reserve ((size_t) segCount + 2u);

    size_t totalArcSteps  = 0;
    size_t coarseArcSteps = 0;

    for (int i = 1; i < count - 1; ++i)
    {
        const auto t0 = waveTangentsScratch_[(size_t) (i - 1)];
        const auto t1 = waveTangentsScratch_[(size_t) i];
        const auto n0 = waveNormalsScratch_ [(size_t) (i - 1)];
        const auto n1 = waveNormalsScratch_ [(size_t) i];

        const float dot = t0.x * t1.x + t0.y * t1.y;
        if (dot > 0.985f)
            continue; // 夹角 < 10°，无需补圆角

        const float tCross = t0.x * t1.y - t0.y * t1.x;
        if (std::abs (tCross) < 1.0e-6f)
            continue;

        const float sign = (tCross > 0.0f) ? -1.0f : 1.0f;
        const y2k::osc::Point2f u0 { sign * n0.x, sign * n0.y };
        const y2k::osc::Point2f u1 { sign * n1.x, sign * n1.y };
        const int steps = y2k::osc::chooseArcSteps (dot, 4);

        WaveJoinArc arc;
        arc.px = pts[(size_t) i].x;
        arc.py = pts[(size_t) i].y;
        arc.dirCount = y2k::osc::buildBisectedArcNormals (u0, u1, t0, steps, arc.dirs);
        waveJoinsScratch_.push_back (arc);

        totalArcSteps  += (size_t) (arc.dirCount - 1);
        coarseArcSteps += (size_t) ((arc.dirCount == 5) ? 2 : (arc.dirCount - 1));
    }

    // 首尾两端半圆端帽（零 trig：起点 +n0 -> -t0 -> -n0，终点 -nEnd -> +tEnd -> +nEnd）
    {
        WaveJoinArc startCap;
        startCap.px = pts[0].x;
        startCap.py = pts[0].y;
        const auto n0 = waveNormalsScratch_[0];
        const auto t0 = waveTangentsScratch_[0];
        startCap.dirs[0] = {  n0.x,  n0.y };
        startCap.dirs[1] = { -t0.x, -t0.y };
        startCap.dirs[2] = { -n0.x, -n0.y };
        startCap.dirCount = 3;
        waveJoinsScratch_.push_back (startCap);

        WaveJoinArc endCap;
        endCap.px = pts[(size_t) (count - 1)].x;
        endCap.py = pts[(size_t) (count - 1)].y;
        const auto nE = waveNormalsScratch_[(size_t) (segCount - 1)];
        const auto tE = waveTangentsScratch_[(size_t) (segCount - 1)];
        endCap.dirs[0] = { -nE.x, -nE.y };
        endCap.dirs[1] = {  tE.x,  tE.y };
        endCap.dirs[2] = {  nE.x,  nE.y };
        endCap.dirCount = 3;
        waveJoinsScratch_.push_back (endCap);

        totalArcSteps  += 4u;
        coarseArcSteps += 4u;
    }

    // 2) 精确计算总浮点数并一次性扩容（零中间 realloc / memcpy）
    const size_t segSz = (size_t) segCount;
    size_t exactFloats = 0;
    if (fillWave)
        exactFloats += segSz * 36u;
    if (hasGlow)
        exactFloats += segSz * 72u + coarseArcSteps * 18u;
    if (aaPx > 0.001f)
        exactFloats += segSz * 72u + totalArcSteps * 36u;
    if (coreHw > 0.001f)
        exactFloats += segSz * 36u + totalArcSteps * 18u;
    if (hasCore)
        exactFloats += segSz * 36u + coarseArcSteps * 18u;

    const size_t oldSize = vertices.size();
    if (&samples == &waveTraceL && drawsR() && waveTraceR.size() == waveTraceL.size()
        && vertices.capacity() < oldSize + exactFloats * 2u)
    {
        vertices.reserve (oldSize + exactFloats * 2u);
    }
    vertices.resize (oldSize + exactFloats);
    float* dst = vertices.data() + oldSize;

    // ---- Optional Fill ----
    if (fillWave)
    {
        const auto fc = mainCol.withAlpha (0.20f * tokens.areaFillAlphaScale);
        const float fr = fc.getFloatRed(), fg = fc.getFloatGreen(),
                    fb = fc.getFloatBlue(), fa = fc.getFloatAlpha();
        for (int i = 0; i < segCount; ++i)
        {
            dst = writeGradQuadVerts (dst,
                                      pts[(size_t) i].x, cy, fa,
                                      pts[(size_t) (i + 1)].x, cy,
                                      pts[(size_t) i].x, pts[(size_t) i].y, fa,
                                      pts[(size_t) (i + 1)].x, pts[(size_t) (i + 1)].y,
                                      fr, fg, fb);
        }
    }

    // ---- Pass A：Neon / CRT 柔光底晕（零退化三角、steps <= 2、纯羽化无硬边）----
    if (hasGlow)
    {
        const float glowR = halfW * juce::jmax (1.25f, tokens.strokeGlowWidthMul);
        const auto  gc    = mainCol.withMultipliedAlpha (tokens.strokeGlowAlpha);
        const float gr = gc.getFloatRed(), gg = gc.getFloatGreen(),
                    gb = gc.getFloatBlue(), ga = gc.getFloatAlpha();

        for (int i = 0; i < segCount; ++i)
        {
            const auto p0 = pts[(size_t) i];
            const auto p1 = pts[(size_t) (i + 1)];
            const auto n  = waveNormalsScratch_[(size_t) i];
            const float ox = n.x * glowR, oy = n.y * glowR;

            const float p0x = cx (p0.x), p0y = cyClamp (p0.y);
            const float p1x = cx (p1.x), p1y = cyClamp (p1.y);
            dst = writeGradQuadVerts (dst,
                                      cx (p0.x + ox), cyClamp (p0.y + oy), 0.0f,
                                      cx (p1.x + ox), cyClamp (p1.y + oy),
                                      p0x, p0y, ga,
                                      p1x, p1y,
                                      gr, gg, gb);
            dst = writeGradQuadVerts (dst,
                                      p0x, p0y, ga,
                                      p1x, p1y,
                                      cx (p0.x - ox), cyClamp (p0.y - oy), 0.0f,
                                      cx (p1.x - ox), cyClamp (p1.y - oy),
                                      gr, gg, gb);
        }

        for (const auto& j : waveJoinsScratch_)
        {
            const float jx = cx (j.px), jy = cyClamp (j.py);
            const int stride = (j.dirCount == 5) ? 2 : 1;
            for (int k = 0; k + stride < j.dirCount; k += stride)
            {
                const auto d0 = j.dirs[k];
                const auto d1 = j.dirs[k + stride];
                dst = writeTriVerts (dst,
                                     jx, jy, ga,
                                     cx (j.px + d0.x * glowR), cyClamp (j.py + d0.y * glowR), 0.0f,
                                     cx (j.px + d1.x * glowR), cyClamp (j.py + d1.y * glowR), 0.0f,
                                     gr, gg, gb);
            }
        }
    }

    // ---- Pass B：主轨迹（完整保留 2-Pass 胶囊抗锯齿与 <0.5% 慢放光通量恒定）----
    {
        const float mr = mainCol.getFloatRed(), mg = mainCol.getFloatGreen(),
                    mb = mainCol.getFloatBlue(), ma = mainCol.getFloatAlpha();

        if (aaPx > 0.001f)
        {
            for (int i = 0; i < segCount; ++i)
            {
                const auto p0 = pts[(size_t) i];
                const auto p1 = pts[(size_t) (i + 1)];
                const auto n  = waveNormalsScratch_[(size_t) i];
                const float inX  = n.x * coreHw, inY  = n.y * coreHw;
                const float outX = n.x * outerR, outY = n.y * outerR;

                dst = writeGradQuadVerts (dst,
                                          cx (p0.x + outX), cyClamp (p0.y + outY), 0.0f,
                                          cx (p1.x + outX), cyClamp (p1.y + outY),
                                          cx (p0.x + inX),  cyClamp (p0.y + inY),  ma,
                                          cx (p1.x + inX),  cyClamp (p1.y + inY),
                                          mr, mg, mb);
                dst = writeGradQuadVerts (dst,
                                          cx (p0.x - inX),  cyClamp (p0.y - inY),  ma,
                                          cx (p1.x - inX),  cyClamp (p1.y - inY),
                                          cx (p0.x - outX), cyClamp (p0.y - outY), 0.0f,
                                          cx (p1.x - outX), cyClamp (p1.y - outY),
                                          mr, mg, mb);
            }

            for (const auto& j : waveJoinsScratch_)
            {
                for (int k = 0; k + 1 < j.dirCount; ++k)
                {
                    const auto d0 = j.dirs[k];
                    const auto d1 = j.dirs[k + 1];
                    dst = writeGradQuadVerts (dst,
                                              cx (j.px + d0.x * outerR), cyClamp (j.py + d0.y * outerR), 0.0f,
                                              cx (j.px + d1.x * outerR), cyClamp (j.py + d1.y * outerR),
                                              cx (j.px + d0.x * coreHw), cyClamp (j.py + d0.y * coreHw), ma,
                                              cx (j.px + d1.x * coreHw), cyClamp (j.py + d1.y * coreHw),
                                              mr, mg, mb);
                }
            }
        }

        if (coreHw > 0.001f)
        {
            for (int i = 0; i < segCount; ++i)
            {
                const auto p0 = pts[(size_t) i];
                const auto p1 = pts[(size_t) (i + 1)];
                const auto n  = waveNormalsScratch_[(size_t) i];
                const float ox = n.x * coreHw, oy = n.y * coreHw;

                dst = writeGradQuadVerts (dst,
                                          cx (p0.x + ox), cyClamp (p0.y + oy), ma,
                                          cx (p1.x + ox), cyClamp (p1.y + oy),
                                          cx (p0.x - ox), cyClamp (p0.y - oy), ma,
                                          cx (p1.x - ox), cyClamp (p1.y - oy),
                                          mr, mg, mb);
            }

            for (const auto& j : waveJoinsScratch_)
            {
                const float jx = cx (j.px), jy = cyClamp (j.py);
                for (int k = 0; k + 1 < j.dirCount; ++k)
                {
                    const auto d0 = j.dirs[k];
                    const auto d1 = j.dirs[k + 1];
                    dst = writeTriVerts (dst,
                                         jx, jy, ma,
                                         cx (j.px + d0.x * coreHw), cyClamp (j.py + d0.y * coreHw), ma,
                                         cx (j.px + d1.x * coreHw), cyClamp (j.py + d1.y * coreHw), ma,
                                         mr, mg, mb);
                }
            }
        }
    }

    // ---- Pass C：霓虹 / CRT / 玻璃 / 金属中心高光灯丝（1-Pass 实心细带 + 扇帽，落于不透明主带与 2x SSAA 内）----
    if (hasCore)
    {
        const float whMix  = isNeon ? 0.56f : (isGlass ? 0.45f : 0.48f);
        const float coreA  = isNeon ? 0.82f : (isCrt ? 0.74f : (isGlass ? 0.46f : 0.62f));
        const float wScale = isNeon ? 0.34f : (isGlass ? 0.40f : 0.36f);
        const float coreR  = juce::jmax (0.24f, halfW * wScale) + 0.14f;
        const auto  cc     = PinkXP::Craft::adaptiveNeonCore (mainCol, whMix).withAlpha (coreA);
        const float cr = cc.getFloatRed(), cg = cc.getFloatGreen(),
                    cb = cc.getFloatBlue(), ca = cc.getFloatAlpha();

        for (int i = 0; i < segCount; ++i)
        {
            const auto p0 = pts[(size_t) i];
            const auto p1 = pts[(size_t) (i + 1)];
            const auto n  = waveNormalsScratch_[(size_t) i];
            const float ox = n.x * coreR, oy = n.y * coreR;

            dst = writeGradQuadVerts (dst,
                                      cx (p0.x + ox), cyClamp (p0.y + oy), ca,
                                      cx (p1.x + ox), cyClamp (p1.y + oy),
                                      cx (p0.x - ox), cyClamp (p0.y - oy), ca,
                                      cx (p1.x - ox), cyClamp (p1.y - oy),
                                      cr, cg, cb);
        }

        for (const auto& j : waveJoinsScratch_)
        {
            const float jx = cx (j.px), jy = cyClamp (j.py);
            const int stride = (j.dirCount == 5) ? 2 : 1;
            for (int k = 0; k + stride < j.dirCount; k += stride)
            {
                const auto d0 = j.dirs[k];
                const auto d1 = j.dirs[k + stride];
                dst = writeTriVerts (dst,
                                     jx, jy, ca,
                                     cx (j.px + d0.x * coreR), cyClamp (j.py + d0.y * coreR), ca,
                                     cx (j.px + d1.x * coreR), cyClamp (j.py + d1.y * coreR), ca,
                                     cr, cg, cb);
            }
        }
    }

    jassert (dst == vertices.data() + vertices.size());
}

// ----------------------------------------------------------
// buildGlSnapshot —— GL 直渲染快照（v2.9.3，覆盖三种显示模式；
//   v2.9.4 迁移到统一框架，单段 GL_TRIANGLES 顶点流）
// ----------------------------------------------------------
namespace
{
    // Use the same registration geometry for live GL, detached and exported views.
    template <typename Fill>
    void scopeRegistration (juce::Rectangle<int> r, Fill&& fill)
    {
        using Id = PinkXP::SkinId;
        const auto id = PinkXP::getCurrentSkin();
        if (! PinkXP::hasTrioDisplayRim (id)
            || r.getWidth() < 68 || r.getHeight() < 48 || PinkXP::shouldHideModuleGuides()) return;
        const int cx = r.getCentreX(), cy = r.getCentreY();
        const auto colour = PinkXP::readableInkOn (PinkXP::content).withAlpha (id == Id::miniDV ? .78f : .30f);
        if (id == Id::miniDV)
        {
            const int x = juce::jmin (30, r.getWidth() / 8);
            const int y = juce::jmin (25, r.getHeight() / 6);
            const int len = juce::jmin (9, x / 2, y / 2);
            for (int i : { -1, 1 }) for (int j : { -1, 1 })
            {
                const int u = cx + x * i - (i > 0 ? 1 : 0), v = cy + y * j - (j > 0 ? 1 : 0);
                fill ({ u - (i > 0 ? len - 1 : 0), v, len, 2 }, colour);
                fill ({ u, v - (j > 0 ? len - 1 : 0), 2, len }, colour);
            }
            fill ({cx - 7, cy, 15, 1}, colour);
            fill ({cx, cy - 7, 1, 15}, colour);
        }
        else if (id == Id::redline)
        {
            for (int i = 1; i < 8; i += 2)
                fill ({r.getX() + i * r.getWidth() / 8, r.getY(), 1, r.getHeight()}, colour.withAlpha (.14f));
        }
        else
        {
            for (int i = 1; i < 8; ++i) for (int j = 1; j < 4; ++j)
            {
                const int x = r.getX() + i * r.getWidth() / 8, y = r.getY() + j * r.getHeight() / 4;
                fill ({x - 1, y, 3, 1}, colour); fill ({x, y - 1, 1, 3}, colour);
            }
        }
    }
}

void OscilloscopeModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;   // v2.9.5：浮动态跳过（拖动浮动窗口 resize 会每帧触发重建）

    const auto canvas = getCanvasBounds (getContentBounds());
    auto inner = canvas.reduced (4);
    if (inner.getWidth() <= 8 || inner.getHeight() <= 8)
        return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool chromaKey   = tokens.isChromaKey;
    const bool greenScreen = PinkXP::isGreenScreenBackdrop();
    const int N = snapshotL.size();
    const bool scatterMode = ! usesTimeTrace();
    const bool useBandLayers = scatterMode && (N > 1) && xyBandActive() && (int) lowL.size() == N;
    const int layerCount = useBandLayers ? 3 : 1;

    auto snap = beginGlSnapshot();
    snap->canvasLocal  = canvas;
    snap->fxRect       = canvas;
    snap->snapToPixels = false;

    if (scatterMode)
    {
        // 散点：点云走持久残影通道（3 频段染色时每频段独占一层 FBO，颜色互不污染）
        const bool freezeTrail = (hold.active && holdFreeze && ! trailNeedsClear);
        snap->trailFbo    = true;
        snap->trailLayers = layerCount;
        snap->trailFreeze = freezeTrail;
        snap->trailDecay  = freezeTrail
                                ? 1.0f
                                : std::pow (kTrailDecayPerFrame,
                                            juce::jmax (0.0f, trailDtAccumSec) * 60.0f * fadeSpeed);
        snap->trailClear  = trailNeedsClear;
        trailNeedsClear   = false;
        trailDtAccumSec   = 0.0f;

        snap->texW          = canvas.getWidth();
        snap->texH          = canvas.getHeight();
        snap->texTargetRect = canvas;
        snap->texLinear     = true;
    }
    else
    {
        // v2.9.4：逻辑 FBO 渲染（规避 dock/聚焦时的透明与拖影问题，见框架注释）
        snap->renderToLogical = true;
        snap->logicalW        = canvas.getWidth();
        snap->logicalH        = canvas.getHeight();
    }

    // ---- 背景：凹槽底（SkinCraft 令牌驱动）+ 风格化网格（按画布尺寸与外观代数缓存静态顶点前缀，避免 2K/4K 每帧重建 5.7 万个点阵 quad）----
    const auto curAppGen     = PinkXP::getAppearanceGeneration();
    const auto curContentCol = PinkXP::content.getARGB();
    if (glStaticBgCanvas_ != canvas
        || glStaticBgAppGen_ != curAppGen
        || glStaticBgContentCol_ != curContentCol
        || glStaticBgShowGrid_ != showGrid
        || glStaticBgChroma_ != chromaKey)
    {
        glStaticBgVerts_.clear();
        size_t bgReserveFloats = 4096u;
        if (! chromaKey && showGrid && tokens.gridStyle == PinkXP::GridStyle::dottedPixel)
        {
            const size_t dotCount = (size_t) ((inner.getWidth() / 8 + 1) * (inner.getHeight() / 8 + 1));
            bgReserveFloats += dotCount * 36u;
        }
        glStaticBgVerts_.reserve (bgReserveFloats);

        appendWellFrame (glStaticBgVerts_, canvas, PinkXP::content);
        if (! chromaKey && showGrid)
        {
            const int cx = inner.getCentreX();
            const int cy = inner.getCentreY();
            const int q1x = inner.getX() + inner.getWidth() / 4;
            const int q3x = inner.getX() + inner.getWidth() * 3 / 4;

            if (tokens.gridStyle == PinkXP::GridStyle::dottedPixel)
            {
                // Pixel XP 标志性 8px 错格像素点阵底纹 + 像素点阵十字/四分线
                const auto dot = PinkXP::pink200.withAlpha (0.35f);
                constexpr int dotStep = 8;
                for (int y = inner.getY(); y < inner.getBottom(); y += dotStep)
                    for (int x = inner.getX() + ((y / dotStep) % 2) * (dotStep / 2);
                         x < inner.getRight(); x += dotStep)
                        pushQuadVerts (glStaticBgVerts_, (float) x, (float) y, (float) x + 1.0f, (float) y + 1.0f, dot);
            }

            // 中心十字主线（自动按 SkinTokens：Pixel XP 点阵 / Modern 细实线 / Neon 虚线 / CRT 磷光标尺）
            appendGridLine (glStaticBgVerts_, (float) inner.getX(), (float) cy,
                            (float) inner.getRight(), (float) cy, true, PinkXP::pink400);
            appendGridLine (glStaticBgVerts_, (float) cx, (float) inner.getY(),
                            (float) cx, (float) inner.getBottom(), true, PinkXP::pink400);

            // 四分辅助线（次线）
            appendGridLine (glStaticBgVerts_, (float) q1x, (float) inner.getY(),
                            (float) q1x, (float) inner.getBottom(), false, PinkXP::pink300);
            appendGridLine (glStaticBgVerts_, (float) q3x, (float) inner.getY(),
                            (float) q3x, (float) inner.getBottom(), false, PinkXP::pink300);

            if (tokens.gridStyle != PinkXP::GridStyle::dottedPixel)
            {
                const int q1y = inner.getY() + inner.getHeight() / 4;
                const int q3y = inner.getY() + inner.getHeight() * 3 / 4;
                appendGridLine (glStaticBgVerts_, (float) inner.getX(), (float) q1y,
                                (float) inner.getRight(), (float) q1y, false, PinkXP::pink300);
                appendGridLine (glStaticBgVerts_, (float) inner.getX(), (float) q3y,
                                (float) inner.getRight(), (float) q3y, false, PinkXP::pink300);
            }

            scopeRegistration (inner, [&] (juce::Rectangle<int> r, juce::Colour c)
            {
                appendQuad (glStaticBgVerts_, r.toFloat(), c);
            });
            if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
            {
                // Millennium Chrome：示波器主十字激光蚀刻分度微刻度（1/8 步进）
                const bool darkBg = PinkXP::content.getPerceivedBrightness() < 0.5f;
                const auto tickC  = PinkXP::hl.interpolatedWith (PinkXP::pink400, 0.45f)
                                        .withAlpha (darkBg ? 0.34f : 0.28f);
                for (int k = 1; k < 8; ++k)
                {
                    if (k == 4) continue;
                    const float tx = (float) inner.getX() + (float) inner.getWidth() * ((float) k / 8.0f);
                    const float ty = (float) inner.getY() + (float) inner.getHeight() * ((float) k / 8.0f);
                    appendQuad (glStaticBgVerts_, { std::floor (tx), (float) cy - 2.0f, 1.0f, 5.0f }, tickC);
                    appendQuad (glStaticBgVerts_, { (float) cx - 2.0f, std::floor (ty), 5.0f, 1.0f }, tickC);
                }
            }
            else if (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
            {
                // CRT Terminal：Tektronix 经典磷光示波器标尺微刻度（横轴 1/10，纵轴 1/8）
                const auto crtTickC = PinkXP::sel.interpolatedWith (PinkXP::pink400, 0.45f).withAlpha (0.50f);
                for (int k = 1; k < 10; ++k)
                {
                    if (k == 5) continue;
                    const float tx = std::floor ((float) inner.getX() + (float) inner.getWidth() * ((float) k / 10.0f));
                    const float hLen = (k % 5 == 0) ? 4.0f : 2.5f;
                    appendQuad (glStaticBgVerts_, { tx, (float) cy - hLen, 1.0f, hLen * 2.0f + 1.0f }, crtTickC);
                }
                for (int k = 1; k < 8; ++k)
                {
                    if (k == 4) continue;
                    const float ty = std::floor ((float) inner.getY() + (float) inner.getHeight() * ((float) k / 8.0f));
                    const float wLen = (k % 2 == 0) ? 4.0f : 2.5f;
                    appendQuad (glStaticBgVerts_, { (float) cx - wLen, ty, wLen * 2.0f + 1.0f, 1.0f }, crtTickC);
                }
            }
        }

        glStaticBgCanvas_     = canvas;
        glStaticBgAppGen_     = curAppGen;
        glStaticBgContentCol_ = curContentCol;
        glStaticBgShowGrid_   = showGrid;
        glStaticBgChroma_     = chromaKey;
    }

    snap->vertices.reserve (glStaticBgVerts_.size() + 4096u);
    snap->vertices.insert (snap->vertices.end(), glStaticBgVerts_.begin(), glStaticBgVerts_.end());

    if (isThemeExclusive())
    {
        const auto shades = waveColours();
        auto draw = [&] (std::vector<float>& vertices)
        {
            y2k::exclusive::osc (vertices,canvas.reduced(4).toFloat(),waveTraceL,waveTraceR,
                                 waveTraceInfo.startOffset,waveTraceInfo.exactSpanSamples,
                                 shades.lMain,shades.rMain,waveChannel,std::pow(10.f,waveGainDb*.05f),lineWidth);
        };
        draw (snap->vertices);
        snap->trailFbo = false;
        snap->segments.push_back ({0,(int)snap->vertices.size()/6,Primitive::Triangles});
        publishGlSnapshot (std::move(snap));
        return;
    }

    // ---- XY / Lissajous：标尺环 + 点云 ----
    if (scatterMode)
    {
        const bool rotate45 = (displayMode == DisplayMode::lissajous);
        auto innerXY = canvas.reduced (6);
        const float cxx = (float) innerXY.getCentreX();
        const float cyy = (float) innerXY.getCentreY();
        const float baseRadius = (float) juce::jmin (innerXY.getWidth(), innerXY.getHeight()) * 0.45f;
        const float gain = autoGainFactor;

        // 标尺环（绿幕不画；全风格平滑反走样圆环，静态几何缓存消除每帧 1,024 次 sin/cos）
        if (glStaticRingsCanvas_ != canvas
            || glStaticRingsAppGen_ != curAppGen
            || std::abs (glStaticRingsGain_ - gain) > 1.0e-5f
            || glStaticRingsShow_ != showRings
            || glStaticRingsChroma_ != chromaKey)
        {
            glStaticRingsVerts_.clear();
            if (showRings && ! chromaKey && tokens.gridStyle != PinkXP::GridStyle::none)
            {
                const float ringFrac[4] = { 0.25f, 0.50f, 0.75f, 1.00f };
                const auto ringClip = canvas.toFloat().reduced (1.0f);
                static constexpr int ringSegs = 64;
                const bool dashed   = (tokens.gridStyle == PinkXP::GridStyle::dashedTech);
                const bool phosphor = (tokens.gridStyle == PinkXP::GridStyle::phosphorCrosshair);
                const bool isModern = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio);
                const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
                const bool isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
                const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
                const bool darkBg   = PinkXP::content.getPerceivedBrightness() < 0.5f;
                const auto ringCol  = isChrome
                                          ? PinkXP::pink300.interpolatedWith (PinkXP::hl, 0.38f)
                                                .withAlpha (darkBg ? 0.30f : 0.26f)
                                          : isNeon
                                                ? PinkXP::pink300.withAlpha (0.36f)
                                                : phosphor
                                                      ? PinkXP::sel.interpolatedWith (PinkXP::pink300, 0.45f).withAlpha (0.38f)
                                                      : PinkXP::pink300.withAlpha (
                                                            isModern ? juce::jlimit (0.12f, 0.24f, tokens.gridMajorAlpha * 1.05f)
                                                                     : juce::jlimit (0.16f, 0.38f, tokens.gridMajorAlpha * 1.10f));
                const auto outerSpecRim = juce::Colours::white.withAlpha (darkBg ? 0.14f : 0.24f);

                static const auto unitCircle = []()
                {
                    std::array<std::pair<float, float>, ringSegs + 1> lut {};
                    for (int s = 0; s <= ringSegs; ++s)
                    {
                        const float a = juce::MathConstants<float>::twoPi * (float) s / (float) ringSegs;
                        lut[(size_t) s] = { std::cos (a), std::sin (a) };
                    }
                    return lut;
                }();

                for (int ri = 0; ri < 4; ++ri)
                {
                    const float rr = baseRadius * gain * ringFrac[ri];
                    if (rr < 2.0f) continue;

                    for (int s = 0; s < ringSegs; ++s)
                    {
                        if (dashed && (s & 1) != 0)
                            continue;

                        const float c0 = unitCircle[(size_t) s].first,       s0 = unitCircle[(size_t) s].second;
                        const float c1 = unitCircle[(size_t) (s + 1)].first, s1 = unitCircle[(size_t) (s + 1)].second;
                        float x0 = cxx + rr * c0, y0 = cyy + rr * s0;
                        float x1 = cxx + rr * c1, y1 = cyy + rr * s1;

                        if (! clipSegmentToRect (x0, y0, x1, y1, ringClip))
                            continue;

                        if (phosphor && tokens.glowIntensity > 0.0f)
                            appendLineSegment (glStaticRingsVerts_, x0, y0, x1, y1, 1.25f,
                                               ringCol.withMultipliedAlpha (0.28f));
                        else if (isNeon)
                            appendLineSegment (glStaticRingsVerts_, x0, y0, x1, y1, 1.25f,
                                               PinkXP::sel.withAlpha (0.18f));
                        appendLineSegment (glStaticRingsVerts_, x0, y0, x1, y1, isModern ? 0.45f : (isChrome ? 0.48f : 0.50f), ringCol);
                        if ((isChrome || isGlass) && ri == 3)
                        {
                            float rx0 = cxx + (rr + 0.85f) * c0, ry0 = cyy + (rr + 0.85f) * s0;
                            float rx1 = cxx + (rr + 0.85f) * c1, ry1 = cyy + (rr + 0.85f) * s1;
                            if (clipSegmentToRect (rx0, ry0, rx1, ry1, ringClip))
                                appendLineSegment (glStaticRingsVerts_, rx0, ry0, rx1, ry1, 0.36f, outerSpecRim);
                        }
                    }
                }
            }
            glStaticRingsCanvas_ = canvas;
            glStaticRingsAppGen_ = curAppGen;
            glStaticRingsGain_   = gain;
            glStaticRingsShow_   = showRings;
            glStaticRingsChroma_ = chromaKey;
        }
        if (! glStaticRingsVerts_.empty())
            snap->vertices.insert (snap->vertices.end(), glStaticRingsVerts_.begin(), glStaticRingsVerts_.end());

        // 背景段（凹陷 / 网格 / 标尺环）直接画后缓冲；之后的点云按层进残影 FBO
        snap->segments.push_back ({ 0, (int) (snap->vertices.size() / 6), Primitive::Triangles });
        snap->trailSegStart = (int) snap->segments.size();

        // 点云：点大小可调；三频段染色时按 layer=0..2 独立分段，各写独立 FBO
        if (N > 1)
        {
            collectXYPoints (canvas, rotate45, xyPtsScratch_);
            const auto& pts = xyPtsScratch_;
            if (! pts.empty())
            {
                const float hs       = juce::jmax (0.5f, dotSize * 0.5f);
                const bool pixelDots = tokens.pixelSnapped;
                const bool crtHalo   = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor) && ! greenScreen && tokens.glowIntensity > 0.0f;
                const bool neonHalo  = (tokens.frameStyle == PinkXP::FrameStyle::neonTube) && ! greenScreen && tokens.glowIntensity > 0.0f;
                const bool glassDot  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass) && ! greenScreen;
                const bool chromePin = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome) && ! greenScreen && dotSize >= 1.5f;
                const float snapSize = juce::jmax (1.0f, std::round (dotSize));
                const int discSegs   = (dotSize >= 3.5f) ? 10 : 8;
                const float pinR     = juce::jmax (0.42f, hs * 0.42f);
                const float pinOff   = hs * 0.18f;
                const bool quadPin   = (pinR <= 0.65f);

                // 精确预分配点云顶点容量，杜绝循环内扩容重拷贝
                size_t vertsPerDot = 0;
                if (pixelDots)
                {
                    vertsPerDot = 6u
                                + (crtHalo ? 6u : 0u)
                                + ((crtHalo && snapSize >= 2.0f) ? 6u : 0u);
                }
                else
                {
                    if (neonHalo)      vertsPerDot += 6u * 3u;
                    else if (glassDot) vertsPerDot += 8u * 3u;
                    vertsPerDot += (dotSize >= 2.0f) ? (size_t) discSegs * 3u : 6u;
                    if (chromePin || (glassDot && dotSize >= 1.5f) || (neonHalo && dotSize >= 2.0f))
                        vertsPerDot += quadPin ? 6u : (6u * 3u);
                }
                snap->vertices.reserve (snap->vertices.size() + pts.size() * vertsPerDot * 6u);

                // 按 appearanceGen 缓存 33 档径向渐变 + 常用散点色的 adaptiveNeonCore（0.48f / 0.58f），
                // 避免 2048 点云循环每帧逐点执行 sqrt + 浮点混色。
                struct OscPinLutCache
                {
                    struct Slot { juce::uint32 rgb = 0xffffffffu; juce::Colour c48; juce::Colour c58; };
                    juce::uint32 gen = 0;
                    Slot slots[64];

                    void ensureGen() noexcept
                    {
                        const auto gNow = PinkXP::getAppearanceGeneration();
                        if (gen != gNow)
                        {
                            gen = gNow;
                            for (auto& s : slots) s.rgb = 0xffffffffu;
                        }
                    }

                    juce::Colour get (juce::Colour base, bool mix58) noexcept
                    {
                        const juce::uint32 rgb = base.getARGB() & 0x00ffffffu;
                        auto& s = slots[((rgb * 2654435761u) >> 26) & 63u];
                        if (s.rgb != rgb)
                        {
                            s.rgb = rgb;
                            const auto opaque = juce::Colour (0xff000000u | rgb);
                            s.c48 = PinkXP::Craft::adaptiveNeonCore (opaque, 0.48f);
                            s.c58 = PinkXP::Craft::adaptiveNeonCore (opaque, 0.58f);
                        }
                        return mix58 ? s.c58 : s.c48;
                    }
                };
                thread_local OscPinLutCache pinCache;
                pinCache.ensureGen();

                for (int layer = 0; layer < layerCount; ++layer)
                {
                    const int startIdx = (int) snap->vertices.size() / 6;
                    for (const auto& p : pts)
                    {
                        if (useBandLayers && p.layer != layer)
                            continue;

                        const float pa = greenScreen ? 1.0f : p.alpha;
                        if (pixelDots)
                        {
                            const float qx = std::floor (p.x - hs);
                            const float qy = std::floor (p.y - hs);
                            if (crtHalo)
                                pushQuadVerts (snap->vertices, qx - 1.0f, qy - 1.0f, qx + snapSize + 1.0f, qy + snapSize + 1.0f,
                                               p.col.withAlpha (pa * 0.28f * tokens.glowIntensity));
                            pushQuadVerts (snap->vertices, qx, qy, qx + snapSize, qy + snapSize, p.col.withAlpha (pa));
                            if (crtHalo && snapSize >= 2.0f)
                            {
                                const float cx0 = qx + snapSize * 0.25f;
                                const float cy0 = qy + snapSize * 0.25f;
                                const float cw  = juce::jmax (1.0f, snapSize * 0.5f);
                                pushQuadVerts (snap->vertices, cx0, cy0, cx0 + cw, cy0 + cw,
                                               pinCache.get (p.col, false).withAlpha (pa * 0.60f));
                            }
                        }
                        else
                        {
                            if (neonHalo)
                                appendDisc (snap->vertices, p.x, p.y, hs * 2.15f + 0.9f,
                                            p.col.withAlpha (pa * 0.26f * tokens.glowIntensity), 6);
                            else if (glassDot)
                                appendDisc (snap->vertices, p.x, p.y, hs * 1.45f + 0.4f,
                                            p.col.withAlpha (pa * 0.16f), 8);
                            if (dotSize >= 2.0f)
                                appendDisc (snap->vertices, p.x, p.y, hs, p.col.withAlpha (pa), discSegs);
                            else
                                pushQuadVerts (snap->vertices, p.x - hs, p.y - hs, p.x + hs, p.y + hs, p.col.withAlpha (pa));
                            if (chromePin || (glassDot && dotSize >= 1.5f))
                            {
                                const auto pinCol = (glassDot ? juce::Colours::white
                                                              : pinCache.get (p.col, true))
                                                        .withAlpha (pa * (glassDot ? 0.62f : 0.82f));
                                const float px = p.x - pinOff, py = p.y - pinOff;
                                if (quadPin)
                                    pushQuadVerts (snap->vertices, px - pinR, py - pinR, px + pinR, py + pinR, pinCol);
                                else
                                    appendDisc (snap->vertices, px, py, pinR, pinCol, 6);
                            }
                            else if (neonHalo && dotSize >= 2.0f)
                            {
                                const auto pinCol = pinCache.get (p.col, true).withAlpha (pa * 0.78f);
                                if (quadPin)
                                    pushQuadVerts (snap->vertices, p.x - pinR, p.y - pinR, p.x + pinR, p.y + pinR, pinCol);
                                else
                                    appendDisc (snap->vertices, p.x, p.y, pinR, pinCol, 6);
                            }
                        }
                    }

                    const int segCount = (int) (snap->vertices.size() / 6) - startIdx;
                    if (segCount > 0)
                        snap->segments.push_back ({ startIdx, segCount, Primitive::Triangles, layer });
                }
            }
        }
    }
    else
    {
        // ---- Waveform 模式：2-Pass 连续胶囊抗锯齿（保峰抽稀 + 零三角函数二分圆弧 + 共享工作区）----
        if (waveTraceL.size() >= 2 && waveTraceInfo.exactSpanSamples > 0.0)
        {
            const float h       = (float) inner.getHeight();
            const float cy      = (float) inner.getCentreY();
            const float halfH   = h * 0.45f;
            const float ampGain = (std::abs (waveGainDb) > 0.05f) ? std::pow (10.0f, waveGainDb * 0.05f) : 1.0f;

            const auto wc = waveColours();
            if (drawsL())
                appendWaveformChannelGl (snap->vertices, waveTraceL,
                                         waveTraceInfo.startOffset, waveTraceInfo.exactSpanSamples,
                                         inner, cy, halfH, ampGain, wc.lMain,
                                         greenScreen, tokens);
            if (drawsR() && waveTraceR.size() == waveTraceL.size())
                appendWaveformChannelGl (snap->vertices, waveTraceR,
                                         waveTraceInfo.startOffset, waveTraceInfo.exactSpanSamples,
                                         inner, cy, halfH, ampGain, wc.rMain,
                                         greenScreen, tokens);
        }

        snap->segments.push_back ({ 0, (int) (snap->vertices.size() / 6), Primitive::Triangles });
    }

    publishGlSnapshot (std::move (snap));
}

// ----------------------------------------------------------
// 布局：v3.1 起没有工具栏，整块内容区都是画布
// ----------------------------------------------------------
juce::Rectangle<int> OscilloscopeModule::getCanvasBounds(juce::Rectangle<int> content) const
{
    return content;
}

void OscilloscopeModule::layoutContent(juce::Rectangle<int> contentBounds)
{
    if (glCanvasSizeChanged (getCanvasBounds (contentBounds)))
        buildGlSnapshot();
}

// ----------------------------------------------------------
// 绘制
// ----------------------------------------------------------
//
// P5 平台分流：
//   · Windows：保留动态层 Image 缓存（方案 A），dirty 时才重绘。
//   · macOS：CoreGraphics Path stroke 由系统硬件加速，直接画到屏幕 Graphics。
//
namespace
{
#if JUCE_MAC
    constexpr bool kOscUseImageCache = false;
#else
    constexpr bool kOscUseImageCache = true;
#endif
}

// ---- GlDirectModuleBase 钩子 ----
juce::Rectangle<int> OscilloscopeModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return getCanvasBounds (contentBounds);
}

void OscilloscopeModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    // 绿幕/透明（未勾选保留网格与刻度标签）：图例 / 模式说明 / 标尺环 dB 标签都不画
    if (PinkXP::shouldHideModuleGuides())
        return;

    if (isThemeExclusive()) return;

    // 接管时只画图例/说明文字（GL 内容之上的 overlay）
    g.setColour (PinkXP::ink.withAlpha (0.85f));
    g.setFont   (PinkXP::getAxisFont (9.0f, juce::Font::plain));

    if (displayMode == DisplayMode::waveform)
    {
        if (PinkXP::hasTrioDisplayRim (PinkXP::getCurrentSkin()))
        {
            if (canvas.getWidth() < 50 || canvas.getHeight() < 28) return;
            const auto colour = PinkXP::readableInkOn (PinkXP::content);
            const auto wc = waveColours();
            const int start = canvas.getX() + 10, y = canvas.getBottom() - 18;
            const auto tag = [&] (int x, const char* label, juce::Colour c)
            {
                PinkXP::drawCachedText (g, label, juce::Rectangle<int> (x, y, 20, 13),
                                        juce::Justification::centredLeft, 12.f, juce::Font::plain, colour, true);
                g.setColour (c);
                g.fillRect (x + 9, y + 5, 11, 3);
            };
            if (waveChannel == 2 && canvas.getWidth() >= 70)
            {
                tag (start, "L", wc.lMain);
                tag (start + 27, "R", wc.rMain);
            }
            else
                PinkXP::drawCachedText (g, waveChannel == 0 ? "L" : waveChannel == 1 ? "R" : "L+R",
                                        juce::Rectangle<int> (start, y, 30, 13), juce::Justification::centredLeft,
                                        12.f, juce::Font::plain, colour, true);
            if (canvas.getWidth() >= 140)
                PinkXP::drawCachedText (g, getWaveModeTag(), juce::Rectangle<int> (canvas.getRight() - 86, y, 76, 13),
                                        juce::Justification::centredRight, 11.f, juce::Font::plain, colour, true);
            return;
        }
        const bool legend = (waveChannel == 2);
        if (legend)
        {
            // L / R 双色图例：色块取当前波形实际配色（跟随主题 chartRamp）
            const auto wc = waveColours();
            PinkXP::drawCachedText (g, "L", juce::Rectangle<int> (canvas.getX() + 4, canvas.getBottom() - 14, 24, 12),
                                    juce::Justification::centredLeft, 9.0f, juce::Font::plain,
                                    PinkXP::ink.withAlpha (0.85f), true);
            g.setColour (wc.lMain);
            g.fillRect  (canvas.getX() + 14, canvas.getBottom() - 9, 8, 2);
            PinkXP::drawCachedText (g, "R", juce::Rectangle<int> (canvas.getX() + 32, canvas.getBottom() - 14, 24, 12),
                                    juce::Justification::centredLeft, 9.0f, juce::Font::plain,
                                    PinkXP::ink.withAlpha (0.85f), true);
            g.setColour (wc.rMain);
            g.fillRect  (canvas.getX() + 42, canvas.getBottom() - 9, 8, 2);
        }
        else
        {
            // 旧 Oscilloscope Wave 的通道文字标签
            const juce::String modeLabel = (waveChannel == 0) ? "L" : (waveChannel == 1) ? "R" : "L+R";
            PinkXP::drawCachedText (g, modeLabel,
                                    juce::Rectangle<int> (canvas.getX() + 4, canvas.getBottom() - 14, 40, 12),
                                    juce::Justification::centredLeft, 9.0f, juce::Font::plain,
                                    PinkXP::ink.withAlpha (0.85f), true);
        }

        if (canvas.getWidth() >= 140)
        {
            PinkXP::drawCachedText (g, getWaveModeTag(),
                                    juce::Rectangle<int> (canvas.getRight() - 110, canvas.getBottom() - 14, 104, 12),
                                    juce::Justification::centredRight, 8.5f, juce::Font::plain,
                                    PinkXP::ink.withAlpha (0.60f), true);
        }
    }
    else
    {
        const juce::String hint = (displayMode == DisplayMode::lissajous) ? "M/S" : "X=L  Y=R";
        PinkXP::drawCachedText (g, hint, juce::Rectangle<int> (canvas.getX() + 4, canvas.getBottom() - 14, 80, 12),
                                juce::Justification::centredLeft, 9.0f, juce::Font::plain,
                                PinkXP::ink.withAlpha (0.85f), true);
        if (std::abs (autoGainFactor - 1.0f) > 0.05f)
        {
            const juce::String gainText = juce::String (autoGainFactor, 1) + "x";
            g.setFont (PinkXP::getAxisFont (8.5f, juce::Font::plain));
            g.drawText (y2k::tr (gainText), canvas.getRight() - 46, canvas.getBottom() - 14,
                        42, 12, juce::Justification::centredRight, false);
        }

        // 标尺环 dB 标签
        auto innerXY = canvas.reduced (6);
        const float baseRadius = (float) juce::jmin (innerXY.getWidth(), innerXY.getHeight()) * 0.45f;
        if (showRings && baseRadius * autoGainFactor >= 20.0f)
        {
            const float ringFrac[4] = { 0.25f, 0.50f, 0.75f, 1.00f };
            const char* labels[4] = { "-12", "-6", "-2.5", "0 dB" };
            const float cx = (float) innerXY.getCentreX();
            const float cy = (float) innerXY.getCentreY();
            for (int ri = 0; ri < 4; ++ri)
            {
                const float rr = baseRadius * autoGainFactor * ringFrac[ri];
                if (rr < 8.0f) continue;
                PinkXP::drawCachedText (g, labels[ri],
                                        juce::Rectangle<int> ((int) (cx + rr + 3), (int) (cy - 6), 26, 12),
                                        juce::Justification::centredLeft, 7.5f, juce::Font::plain,
                                        PinkXP::ink.withAlpha (0.55f), true);
            }
        }
    }
}

void OscilloscopeModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    auto canvas = getCanvasBounds(contentBounds);

    if (PinkXP::shouldHideModuleBackplate() && PinkXP::isTransparentBackdrop())
    {
        // 透明模式且未勾选保留模块内容底板：保持纯 alpha=0，仅绘波形/点云
    }
    else
    {
        const juce::Colour backdrop = (PinkXP::shouldHideModuleBackplate() && PinkXP::isGreenScreenBackdrop())
                                          ? PinkXP::chromaKeyGreen()
                                          : PinkXP::content;
        g.setColour(backdrop);
        g.fillRect(contentBounds);

        if (PinkXP::isInteractiveWindowResizeActive())
        {
            // Grid dots use translucent ink. Do not pass their opacity on to
            // the cached traces when resizing or restoring a workspace.
            juce::Graphics::ScopedSaveState gridState (g);
            drawBackground (g, canvas);
        }
        else
        {
            rebuildStaticLayerIfNeeded(contentBounds);
            drawStaticLayer(g, contentBounds);
        }
    }

    if (canvas.getWidth() <= 8 || canvas.getHeight() <= 8)
        return;

    if (isThemeExclusive())
    {
        const auto shades = waveColours();
        auto draw = [&] (std::vector<float>& vertices)
        {
            y2k::exclusive::osc (vertices,canvas.reduced(4).toFloat(),waveTraceL,waveTraceR,
                                 waveTraceInfo.startOffset,waveTraceInfo.exactSpanSamples,
                                 shades.lMain,shades.rMain,waveChannel,std::pow(10.f,waveGainDb*.05f),lineWidth);
        };
        y2k::exclusive::cpu(g,canvas,draw);
        paintGlOverlay(g,canvas);
        return;
    }

    const bool largeSwCanvas = ((juce::int64) canvas.getWidth() * (juce::int64) canvas.getHeight() > 360000);
    if (kOscUseImageCache && ! largeSwCanvas)
    {
        redrawDynamicLayerIfNeeded(canvas);
        if (dynamicLayer.isValid())
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.setOpacity (1.0f);
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.drawImageAt(dynamicLayer, canvas.getX(), canvas.getY());
        }
    }
    else
    {
        if (largeSwCanvas && dynamicLayer.isValid())
            invalidateDynamicLayer();

        switch (displayMode)
        {
            case DisplayMode::waveform:  drawWaveform(g, canvas);        break;
            case DisplayMode::xy:        drawXY      (g, canvas, false); break;
            case DisplayMode::lissajous: drawXY      (g, canvas, true);  break;
        }
    }

    PinkXP::Craft::drawCanvasFinishOverlay(g, canvas);
}

// ----------------------------------------------------------
// 背景：凹陷画布 + SkinCraft 风格化网格
// ----------------------------------------------------------
void OscilloscopeModule::drawBackground(juce::Graphics& g, juce::Rectangle<int> canvas) const
{
    const auto& tokens = PinkXP::getSkinTokens();
    if (PinkXP::shouldHideModuleBackplate())
    {
        if (PinkXP::isGreenScreenBackdrop())
        {
            g.setColour (PinkXP::chromaKeyGreen());
            g.fillRect (canvas);
        }
        return;
    }

    PinkXP::Craft::drawPanelWell(g, canvas, PinkXP::content, PinkXP::WellKind::canvas);
    if (PinkXP::shouldHideModuleGuides() || ! showGrid) return;

    auto inner = canvas.reduced(4);
    if (inner.isEmpty()) return;

    const int cx = inner.getCentreX();
    const int cy = inner.getCentreY();
    const int q1x = inner.getX() + inner.getWidth() / 4;
    const int q3x = inner.getX() + inner.getWidth() * 3 / 4;

    if (tokens.gridStyle == PinkXP::GridStyle::dottedPixel)
    {
        const auto dotCol = PinkXP::pink200.withAlpha(0.35f);
        const int dotStep = 8;
        if ((juce::int64) inner.getWidth() * (juce::int64) inner.getHeight() > 200000)
        {
            const int parity0 = ((inner.getY() / dotStep) % 2) * (dotStep / 2);
            const int parity1 = (((inner.getY() + dotStep) / dotStep) % 2) * (dotStep / 2);
            juce::Image tile (juce::Image::ARGB, 8, 16, true, juce::SoftwareImageType());
            {
                juce::Graphics tg (tile);
                tg.setColour (dotCol);
                tg.fillRect (parity0, 0, 1, 1);
                tg.fillRect (parity1, 8, 1, 1);
            }
            juce::Graphics::ScopedSaveState ss (g);
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.setFillType (juce::FillType (tile, juce::AffineTransform::translation ((float) inner.getX(), (float) inner.getY())));
            g.fillRect (inner);
        }
        else
        {
            g.setColour(dotCol);
            for (int y = inner.getY(); y < inner.getBottom(); y += dotStep)
                for (int x = inner.getX() + ((y / dotStep) % 2) * (dotStep / 2);
                     x < inner.getRight(); x += dotStep)
                    g.fillRect(x, y, 1, 1);
        }
    }

    PinkXP::Craft::drawGridLine(g, (float) inner.getX(), (float) cy,
                                (float) inner.getRight(), (float) cy, true, PinkXP::pink400);
    PinkXP::Craft::drawGridLine(g, (float) cx, (float) inner.getY(),
                                (float) cx, (float) inner.getBottom(), true, PinkXP::pink400);

    PinkXP::Craft::drawGridLine(g, (float) q1x, (float) inner.getY(),
                                (float) q1x, (float) inner.getBottom(), false, PinkXP::pink300);
    PinkXP::Craft::drawGridLine(g, (float) q3x, (float) inner.getY(),
                                (float) q3x, (float) inner.getBottom(), false, PinkXP::pink300);

    if (tokens.gridStyle != PinkXP::GridStyle::dottedPixel)
    {
        const int q1y = inner.getY() + inner.getHeight() / 4;
        const int q3y = inner.getY() + inner.getHeight() * 3 / 4;
        PinkXP::Craft::drawGridLine(g, (float) inner.getX(), (float) q1y,
                                    (float) inner.getRight(), (float) q1y, false, PinkXP::pink300);
        PinkXP::Craft::drawGridLine(g, (float) inner.getX(), (float) q3y,
                                    (float) inner.getRight(), (float) q3y, false, PinkXP::pink300);
    }

    scopeRegistration (inner, [&] (juce::Rectangle<int> r, juce::Colour c)
    {
        g.setColour (c);
        g.fillRect (r);
    });
    if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
    {
        const bool darkBg = PinkXP::content.getPerceivedBrightness() < 0.5f;
        g.setColour(PinkXP::hl.interpolatedWith(PinkXP::pink400, 0.45f)
                        .withAlpha(darkBg ? 0.34f : 0.28f));
        for (int k = 1; k < 8; ++k)
        {
            if (k == 4) continue;
            const int tx = inner.getX() + (inner.getWidth() * k) / 8;
            const int ty = inner.getY() + (inner.getHeight() * k) / 8;
            g.fillRect(tx, cy - 2, 1, 5);
            g.fillRect(cx - 2, ty, 5, 1);
        }
    }
    else if (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
    {
        g.setColour(PinkXP::sel.interpolatedWith(PinkXP::pink400, 0.45f).withAlpha(0.50f));
        for (int k = 1; k < 10; ++k)
        {
            if (k == 5) continue;
            const int tx = inner.getX() + (inner.getWidth() * k) / 10;
            const int hLen = (k % 5 == 0) ? 4 : 2;
            g.fillRect(tx, cy - hLen, 1, hLen * 2 + 1);
        }
        for (int k = 1; k < 8; ++k)
        {
            if (k == 4) continue;
            const int ty = inner.getY() + (inner.getHeight() * k) / 8;
            const int wLen = (k % 2 == 0) ? 4 : 2;
            g.fillRect(cx - wLen, ty, wLen * 2 + 1, 1);
        }
    }
}

// ----------------------------------------------------------
// Waveform 模式：时域 L / R 叠加（与 GL 路径 1:1 抗混叠/抗尖刺对齐）
// ----------------------------------------------------------
void OscilloscopeModule::drawWaveform(juce::Graphics& g, juce::Rectangle<int> canvas)
{
    auto inner = canvas.reduced(4);
    if (inner.getWidth() <= 1 || inner.getHeight() <= 1) return;

    const auto& tokens     = PinkXP::getSkinTokens();
    const bool  greenScreen = PinkXP::isGreenScreenBackdrop();
    const float h          = (float) inner.getHeight();
    const float cy         = (float) inner.getCentreY();
    const float halfH      = h * 0.45f;
    const float ampGain    = (std::abs (waveGainDb) > 0.05f) ? std::pow (10.0f, waveGainDb * 0.05f) : 1.0f;
    const auto  wc         = waveColours();

    if (waveTraceL.size() >= 2 && waveTraceInfo.exactSpanSamples > 0.0)
    {
        if (drawsL())
            drawWaveformChannelCpu (g, waveTraceL,
                                    waveTraceInfo.startOffset, waveTraceInfo.exactSpanSamples,
                                    inner, cy, halfH, ampGain, wc.lMain,
                                    lineWidth, fillWave, greenScreen, tokens);

        if (drawsR() && waveTraceR.size() == waveTraceL.size())
            drawWaveformChannelCpu (g, waveTraceR,
                                    waveTraceInfo.startOffset, waveTraceInfo.exactSpanSamples,
                                    inner, cy, halfH, ampGain, wc.rMain,
                                    lineWidth, fillWave, greenScreen, tokens);
    }

    if (tokens.isChromaKey)
        return;   // 绿幕：不画通道说明

    if (PinkXP::hasTrioDisplayRim (PinkXP::getCurrentSkin()))
        return paintGlOverlay (g, canvas);

    // 左下角说明（与 GL overlay 一致）
    g.setColour(PinkXP::ink.withAlpha(0.85f));
    g.setFont(PinkXP::getAxisFont(9.0f, juce::Font::plain));
    if (waveChannel == 2)
    {
        g.drawText(y2k::tr ("L"), canvas.getX() + 4, canvas.getBottom() - 14,
                   24, 12, juce::Justification::centredLeft, false);
        g.setColour(wc.lMain);
        g.fillRect(canvas.getX() + 14, canvas.getBottom() - 9, 8, 2);

        g.setColour(PinkXP::ink.withAlpha(0.85f));
        g.drawText(y2k::tr ("R"), canvas.getX() + 32, canvas.getBottom() - 14,
                   24, 12, juce::Justification::centredLeft, false);
        g.setColour(wc.rMain);
        g.fillRect(canvas.getX() + 42, canvas.getBottom() - 9, 8, 2);
    }
    else
    {
        const juce::String modeLabel = (waveChannel == 0) ? "L" : (waveChannel == 1) ? "R" : "L+R";
        g.drawText(y2k::tr (modeLabel), canvas.getX() + 4, canvas.getBottom() - 14,
                   40, 12, juce::Justification::centredLeft, false);
    }

    if (canvas.getWidth() >= 140)
    {
        g.setColour (PinkXP::ink.withAlpha (0.60f));
        g.setFont   (PinkXP::getAxisFont (8.5f, juce::Font::plain));
        g.drawText  (getWaveModeTag(),
                     canvas.getRight() - 110, canvas.getBottom() - 14, 104, 12,
                     juce::Justification::centredRight, false);
    }
}

// ----------------------------------------------------------
// XY / Lissajous 模式：散点云
// ----------------------------------------------------------
void OscilloscopeModule::drawXY(juce::Graphics& g, juce::Rectangle<int> canvas, bool rotate45)
{
    const int N = juce::jmin(snapshotL.size(), snapshotR.size());
    if (N <= 1) return;

    auto inner = canvas.reduced(6);
    if (inner.getWidth() <= 0 || inner.getHeight() <= 0) return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool  chromaKey = tokens.isChromaKey;
    const float cx = (float) inner.getCentreX();
    const float cy = (float) inner.getCentreY();
    const float baseRadius = (float) juce::jmin(inner.getWidth(), inner.getHeight()) * 0.45f;
    const float gain = autoGainFactor;

    // ---- 标尺环（绿幕不画；全风格平滑反走样圆环，Chrome 激光蚀刻 / Glass 轻反光 / Neon 虚线辉光 / CRT 磷光 / Modern 细实线）----
    if (showRings && ! chromaKey && tokens.gridStyle != PinkXP::GridStyle::none)
    {
        const float ringFrac[4] = { 0.25f, 0.50f, 0.75f, 1.00f };
        const bool isModern = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio);
        const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
        const bool isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
        const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
        const bool phosphor = (tokens.gridStyle == PinkXP::GridStyle::phosphorCrosshair);
        const bool darkBg   = PinkXP::content.getPerceivedBrightness() < 0.5f;
        const auto ringCol  = isChrome
                                  ? PinkXP::pink300.interpolatedWith (PinkXP::hl, 0.38f)
                                        .withAlpha (darkBg ? 0.30f : 0.26f)
                                  : isNeon
                                        ? PinkXP::pink300.withAlpha (0.36f)
                                        : phosphor
                                              ? PinkXP::sel.interpolatedWith (PinkXP::pink300, 0.45f).withAlpha (0.38f)
                                              : PinkXP::pink300.withAlpha (
                                                    isModern ? juce::jlimit (0.12f, 0.24f, tokens.gridMajorAlpha * 1.05f)
                                                             : juce::jlimit (0.16f, 0.38f, tokens.gridMajorAlpha * 1.10f));
        const auto outerSpecRim = juce::Colours::white.withAlpha (darkBg ? 0.14f : 0.24f);
        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (canvas.reduced (1));

            for (int ri = 0; ri < 4; ++ri)
            {
                const float rr = baseRadius * gain * ringFrac[ri];
                if (rr < 2.0f) continue;

                if (tokens.gridStyle == PinkXP::GridStyle::dashedTech)
                {
                    static constexpr int ringSegs = 64;
                    for (int s = 0; s < ringSegs; s += 2)
                    {
                        const float a0 = juce::MathConstants<float>::twoPi * (float) s / (float) ringSegs;
                        const float a1 = juce::MathConstants<float>::twoPi * (float) (s + 1) / (float) ringSegs;
                        const float x0 = cx + rr * std::cos (a0), y0 = cy + rr * std::sin (a0);
                        const float x1 = cx + rr * std::cos (a1), y1 = cy + rr * std::sin (a1);
                        if (isNeon)
                        {
                            g.setColour (PinkXP::sel.withAlpha (0.18f));
                            g.drawLine (x0, y0, x1, y1, 2.5f);
                        }
                        g.setColour (ringCol);
                        g.drawLine (x0, y0, x1, y1, 1.0f);
                    }
                }
                else
                {
                    if (phosphor && tokens.glowIntensity > 0.0f)
                    {
                        g.setColour (ringCol.withMultipliedAlpha (0.28f));
                        g.drawEllipse (cx - rr, cy - rr, rr * 2.0f, rr * 2.0f, 2.5f);
                    }
                    g.setColour (ringCol);
                    g.drawEllipse (cx - rr, cy - rr, rr * 2.0f, rr * 2.0f, isModern ? 0.9f : (isChrome ? 0.95f : 1.0f));
                    if ((isChrome || isGlass) && ri == 3)
                    {
                        const float rOut = rr + 0.85f;
                        g.setColour (outerSpecRim);
                        g.drawEllipse (cx - rOut, cy - rOut, rOut * 2.0f, rOut * 2.0f, 0.72f);
                    }
                }
            }
        }

        if (baseRadius * gain * 1.0f >= 20.0f)
        {
            g.setColour(PinkXP::ink.withAlpha(0.55f));
            g.setFont(PinkXP::getAxisFont(7.5f, juce::Font::plain));
            const char* labels[4] = { "-12", "-6", "-2.5", "0 dB" };
            for (int ri = 0; ri < 4; ++ri)
            {
                const float rr = baseRadius * gain * ringFrac[ri];
                if (rr < 8.0f) continue;
                g.drawText(y2k::tr (labels[ri]),
                           juce::Rectangle<int>((int)(cx + rr + 3), (int)(cy - 6), 26, 12),
                           juce::Justification::centredLeft, false);
            }
        }
    }

    std::vector<XYPoint> pts;
    collectXYPoints (canvas, rotate45, pts);

    const float ds          = juce::jmax (1.0f, dotSize);
    const float hs          = ds * 0.5f;
    const bool  greenScreen = PinkXP::isGreenScreenBackdrop();
    const bool  pixelDots   = tokens.pixelSnapped;
    const bool  crtHalo     = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor) && ! greenScreen && tokens.glowIntensity > 0.0f;
    const bool  neonHalo    = (tokens.frameStyle == PinkXP::FrameStyle::neonTube) && ! greenScreen && tokens.glowIntensity > 0.0f;
    const bool  glassDot    = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass) && ! greenScreen;
    const bool  chromePin   = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome) && ! greenScreen && ds >= 1.5f;
    const float snapSize    = juce::jmax (1.0f, std::round (ds));
    const float dotAlpha    = greenScreen ? 1.0f : 0.9f;
    const float pinR        = juce::jmax (0.42f, hs * 0.42f);
    const float pinOff      = hs * 0.18f;

    y2k::lab::ScatterDots dots (g);
    auto paintCloud = [&] (const std::vector<XYPoint>& points, int filterLayer, juce::Colour baseCol)
    {
        const auto mainCol = baseCol.withAlpha (dotAlpha);
        if (pixelDots)
        {
            if (crtHalo)
            {
                juce::RectangleList<float> halos;
                halos.ensureStorageAllocated ((int) points.size());
                for (const auto& p : points)
                {
                    if (filterLayer >= 0 && p.layer != filterLayer) continue;
                    const float qx = std::floor (p.x - hs), qy = std::floor (p.y - hs);
                    halos.addWithoutMerging ({ qx - 1.0f, qy - 1.0f, snapSize + 2.0f, snapSize + 2.0f });
                }
                if (! halos.isEmpty())
                {
                    g.setColour (baseCol.withAlpha (dotAlpha * 0.28f * tokens.glowIntensity));
                    g.fillRectList (halos);
                }
            }

            juce::RectangleList<float> rects;
            rects.ensureStorageAllocated ((int) points.size());
            for (const auto& p : points)
            {
                if (filterLayer >= 0 && p.layer != filterLayer) continue;
                rects.addWithoutMerging ({ std::floor (p.x - hs), std::floor (p.y - hs), snapSize, snapSize });
            }
            if (! rects.isEmpty())
            {
                g.setColour (mainCol);
                g.fillRectList (rects);
            }

            if (crtHalo && snapSize >= 2.0f)
            {
                const float cw = juce::jmax (1.0f, snapSize * 0.5f);
                juce::RectangleList<float> cores;
                cores.ensureStorageAllocated ((int) points.size());
                for (const auto& p : points)
                {
                    if (filterLayer >= 0 && p.layer != filterLayer) continue;
                    const float qx = std::floor (p.x - hs), qy = std::floor (p.y - hs);
                    cores.addWithoutMerging ({ qx + snapSize * 0.25f, qy + snapSize * 0.25f, cw, cw });
                }
                if (! cores.isEmpty())
                {
                    g.setColour (PinkXP::Craft::adaptiveNeonCore (baseCol, 0.48f).withAlpha (dotAlpha * 0.60f));
                    g.fillRectList (cores);
                }
            }
            return;
        }

        if (neonHalo)
        {
            const float hr = hs * 2.15f + 0.9f;
            g.setColour (baseCol.withAlpha (dotAlpha * 0.26f * tokens.glowIntensity));
            for (const auto& p : points)
            {
                if (filterLayer >= 0 && p.layer != filterLayer) continue;
                dots.fill (p.x - hr, p.y - hr, hr * 2.0f, hr * 2.0f);
            }
        }
        else if (glassDot)
        {
            const float hr = hs * 1.45f + 0.4f;
            g.setColour (baseCol.withAlpha (dotAlpha * 0.16f));
            for (const auto& p : points)
            {
                if (filterLayer >= 0 && p.layer != filterLayer) continue;
                dots.fill (p.x - hr, p.y - hr, hr * 2.0f, hr * 2.0f);
            }
        }

        if (ds >= 2.0f)
        {
            g.setColour (mainCol);
            for (const auto& p : points)
            {
                if (filterLayer >= 0 && p.layer != filterLayer) continue;
                dots.fill (p.x - hs, p.y - hs, ds, ds);
            }
        }
        else
        {
            juce::RectangleList<float> rects;
            rects.ensureStorageAllocated ((int) points.size());
            for (const auto& p : points)
            {
                if (filterLayer >= 0 && p.layer != filterLayer) continue;
                rects.addWithoutMerging ({ p.x - hs, p.y - hs, ds, ds });
            }
            if (! rects.isEmpty())
            {
                g.setColour (mainCol);
                g.fillRectList (rects);
            }
        }

        if (chromePin || (glassDot && ds >= 1.5f))
        {
            g.setColour ((glassDot ? juce::Colours::white
                                   : PinkXP::Craft::adaptiveNeonCore (baseCol, 0.58f))
                             .withAlpha (dotAlpha * (glassDot ? 0.62f : 0.82f)));
            for (const auto& p : points)
            {
                if (filterLayer >= 0 && p.layer != filterLayer) continue;
                dots.fill (p.x - pinOff - pinR, p.y - pinOff - pinR, pinR * 2.0f, pinR * 2.0f);
            }
        }
        else if (neonHalo && ds >= 2.0f)
        {
            g.setColour (PinkXP::Craft::adaptiveNeonCore (baseCol, 0.58f).withAlpha (dotAlpha * 0.78f));
            for (const auto& p : points)
            {
                if (filterLayer >= 0 && p.layer != filterLayer) continue;
                dots.fill (p.x - pinR, p.y - pinR, pinR * 2.0f, pinR * 2.0f);
            }
        }
    };

    if (xyBandActive())
    {
        const juce::Colour cols[3] = { y2k::palette::rgb24ToColour (bandLowRgb24,  1.0f),
                                       y2k::palette::rgb24ToColour (bandMidRgb24,  1.0f),
                                       y2k::palette::rgb24ToColour (bandHighRgb24, 1.0f) };
        for (int li = 0; li < 3; ++li)
            paintCloud (pts, li, cols[li]);
    }
    else if (xyGradientActive())
    {
        const float cw = juce::jmax (1.0f, snapSize * 0.5f);
        for (const auto& p : pts)
        {
            const auto mainCol = p.col.withAlpha (dotAlpha);
            if (pixelDots)
            {
                const float qx = std::floor (p.x - hs);
                const float qy = std::floor (p.y - hs);
                if (crtHalo)
                {
                    g.setColour (p.col.withAlpha (dotAlpha * 0.28f * tokens.glowIntensity));
                    g.fillRect (qx - 1.0f, qy - 1.0f, snapSize + 2.0f, snapSize + 2.0f);
                }
                g.setColour (mainCol);
                g.fillRect (qx, qy, snapSize, snapSize);
                if (crtHalo && snapSize >= 2.0f)
                {
                    g.setColour (PinkXP::Craft::adaptiveNeonCore (p.col, 0.48f).withAlpha (dotAlpha * 0.60f));
                    g.fillRect (qx + snapSize * 0.25f, qy + snapSize * 0.25f, cw, cw);
                }
            }
            else
            {
                if (neonHalo)
                {
                    const float hr = hs * 2.15f + 0.9f;
                    g.setColour (p.col.withAlpha (dotAlpha * 0.26f * tokens.glowIntensity));
                    dots.fill (p.x - hr, p.y - hr, hr * 2.0f, hr * 2.0f);
                }
                else if (glassDot)
                {
                    const float hr = hs * 1.45f + 0.4f;
                    g.setColour (p.col.withAlpha (dotAlpha * 0.16f));
                    dots.fill (p.x - hr, p.y - hr, hr * 2.0f, hr * 2.0f);
                }
                g.setColour (mainCol);
                if (ds >= 2.0f)
                    dots.fill (p.x - hs, p.y - hs, ds, ds);
                else
                    g.fillRect (p.x - hs, p.y - hs, ds, ds);

                if (chromePin || (glassDot && ds >= 1.5f))
                {
                    g.setColour ((glassDot ? juce::Colours::white
                                           : PinkXP::Craft::adaptiveNeonCore (p.col, 0.58f))
                                     .withAlpha (dotAlpha * (glassDot ? 0.62f : 0.82f)));
                    dots.fill (p.x - pinOff - pinR, p.y - pinOff - pinR, pinR * 2.0f, pinR * 2.0f);
                }
                else if (neonHalo && ds >= 2.0f)
                {
                    g.setColour (PinkXP::Craft::adaptiveNeonCore (p.col, 0.58f).withAlpha (dotAlpha * 0.78f));
                    dots.fill (p.x - pinR, p.y - pinR, pinR * 2.0f, pinR * 2.0f);
                }
            }
        }
    }
    else
    {
        const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);
        paintCloud (pts, -1, y2k::palette::meterPrimaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.5f));
    }

    // 左下角模式说明 + 当前增益（绿幕不画）
    if (chromaKey)
        return;
    g.setColour(PinkXP::ink.withAlpha(0.85f));
    g.setFont(PinkXP::getAxisFont(9.0f, juce::Font::plain));
    const juce::String hint = rotate45 ? "M/S" : "X=L  Y=R";
    g.drawText(y2k::tr (hint), canvas.getX() + 4, canvas.getBottom() - 14,
               80, 12, juce::Justification::centredLeft, false);
    if (std::abs(gain - 1.0f) > 0.05f)
    {
        juce::String gainText = juce::String(gain, 1) + "x";
        g.drawText(y2k::tr (gainText), canvas.getRight() - 46, canvas.getBottom() - 14,
                   42, 12, juce::Justification::centredRight, false);
    }
}

void OscilloscopeModule::rebuildStaticLayerIfNeeded(juce::Rectangle<int> contentBounds)
{
    if (contentBounds.isEmpty())
    {
        staticLayer = juce::Image();
        staticLayerContentBounds = {};
        staticLayerAppearanceGen = 0;
        staticLayerFontGen       = 0;
        return;
    }

    const auto curAppGen  = PinkXP::getAppearanceGeneration();
    const auto curFontGen = PinkXP::getFontGeneration();

    if (staticLayer.isValid()
        && staticLayerContentBounds == contentBounds
        && staticLayer.getWidth() == contentBounds.getWidth()
        && staticLayer.getHeight() == contentBounds.getHeight()
        && staticLayerAppearanceGen == curAppGen
        && staticLayerFontGen == curFontGen)
    {
        return;
    }

    staticLayer = juce::Image(juce::Image::ARGB,
                              contentBounds.getWidth(),
                              contentBounds.getHeight(),
                              true,
                              juce::SoftwareImageType());
    staticLayer.clear(staticLayer.getBounds(), juce::Colours::transparentBlack);
    staticLayerContentBounds = contentBounds;
    staticLayerAppearanceGen = curAppGen;
    staticLayerFontGen       = curFontGen;

    juce::Graphics sg(staticLayer);
    if (! PinkXP::isTransparentBackdrop())
    {
        const juce::Colour backdrop = PinkXP::isGreenScreenBackdrop()
                                          ? PinkXP::chromaKeyGreen()
                                          : PinkXP::content;
        sg.setColour(backdrop);
        sg.fillRect(staticLayer.getBounds());
    }

    auto canvas = getCanvasBounds(juce::Rectangle<int>(0, 0,
                                                       contentBounds.getWidth(),
                                                       contentBounds.getHeight()));
    drawBackground(sg, canvas);
}

void OscilloscopeModule::drawStaticLayer(juce::Graphics& g, juce::Rectangle<int> contentBounds) const
{
    if (! staticLayer.isValid() || contentBounds.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImageAt(staticLayer, contentBounds.getX(), contentBounds.getY());
}

void OscilloscopeModule::invalidateStaticLayer()
{
    staticLayer = juce::Image();
    staticLayerContentBounds = {};
    staticLayerAppearanceGen = 0;
    staticLayerFontGen       = 0;
}

// ----------------------------------------------------------
// 方案 A：动态波形 / XY 点图缓存层
// ----------------------------------------------------------
void OscilloscopeModule::invalidateDynamicLayer()
{
    dynamicLayer = juce::Image();
    dynamicLayerCanvasBounds = {};
    dynamicLayerAppearanceGen = 0;
    dynamicLayerFontGen       = 0;
    dynamicLayerDirty = true;
    lastDrawnSampleCount = -1;
    lastDrawnWaveTraceGen = 0;
}

bool OscilloscopeModule::snapshotChangedSinceLastDraw() const noexcept
{
    if (displayMode == DisplayMode::waveform)
        return waveTraceGen != lastDrawnWaveTraceGen;

    const int n = snapshotL.size();
    if (n != lastDrawnSampleCount)
        return true;
    if (n <= 0)
        return false;

    const int i0 = 0;
    const int i1 = juce::jlimit(0, n - 1, n / 4);
    const int i2 = juce::jlimit(0, n - 1, n / 2);
    const int i3 = juce::jlimit(0, n - 1, (3 * n) / 4);
    const int i4 = n - 1;

    const float f0 = snapshotL.getUnchecked(i0);
    const float f1 = snapshotL.getUnchecked(i1);
    const float f2 = snapshotL.getUnchecked(i2);
    const float f3 = snapshotL.getUnchecked(i3);
    const float f4 = snapshotL.getUnchecked(i4);
    const float f5 = (snapshotR.size() > i4) ? snapshotR.getUnchecked(i4) : 0.0f;

    return f0 != lastDrawnFingerprint[0]
        || f1 != lastDrawnFingerprint[1]
        || f2 != lastDrawnFingerprint[2]
        || f3 != lastDrawnFingerprint[3]
        || f4 != lastDrawnFingerprint[4]
        || f5 != lastDrawnFingerprint[5];
}

void OscilloscopeModule::redrawDynamicLayerIfNeeded(juce::Rectangle<int> canvas)
{
    if (canvas.getWidth() <= 0 || canvas.getHeight() <= 0)
    {
        invalidateDynamicLayer();
        return;
    }

    const auto curAppGen  = PinkXP::getAppearanceGeneration();
    const auto curFontGen = PinkXP::getFontGeneration();

    const bool sizeChanged = (! dynamicLayer.isValid())
                          || dynamicLayer.getWidth()  != canvas.getWidth()
                          || dynamicLayer.getHeight() != canvas.getHeight();

    const bool modeChanged       = (lastDrawnMode != displayMode);
    const bool gainChanged       = (std::abs(autoGainFactor - lastDrawnAutoGain) > 0.005f);
    const bool appearanceChanged = (dynamicLayerAppearanceGen != curAppGen
                                    || dynamicLayerFontGen != curFontGen);

    if (sizeChanged)
    {
        dynamicLayer = juce::Image(juce::Image::ARGB,
                                   canvas.getWidth(),
                                   canvas.getHeight(),
                                   true,
                                   juce::SoftwareImageType());
        dynamicLayerDirty = true;
    }

    if (modeChanged || gainChanged || appearanceChanged)
        dynamicLayerDirty = true;

    dynamicLayerCanvasBounds = canvas;

    if (! dynamicLayerDirty)
        return;

    dynamicLayer.clear(dynamicLayer.getBounds(), juce::Colours::transparentBlack);

    juce::Graphics dg(dynamicLayer);
    const juce::Rectangle<int> localCanvas(0, 0, canvas.getWidth(), canvas.getHeight());

    switch (displayMode)
    {
        case DisplayMode::waveform:  drawWaveform(dg, localCanvas);        break;
        case DisplayMode::xy:        drawXY      (dg, localCanvas, false); break;
        case DisplayMode::lissajous: drawXY      (dg, localCanvas, true);  break;
    }

    lastDrawnSampleCount = snapshotL.size();
    if (lastDrawnSampleCount > 0)
    {
        const int n = lastDrawnSampleCount;
        const int i1 = juce::jlimit(0, n - 1, n / 4);
        const int i2 = juce::jlimit(0, n - 1, n / 2);
        const int i3 = juce::jlimit(0, n - 1, (3 * n) / 4);
        lastDrawnFingerprint[0] = snapshotL.getUnchecked(0);
        lastDrawnFingerprint[1] = snapshotL.getUnchecked(i1);
        lastDrawnFingerprint[2] = snapshotL.getUnchecked(i2);
        lastDrawnFingerprint[3] = snapshotL.getUnchecked(i3);
        lastDrawnFingerprint[4] = snapshotL.getUnchecked(n - 1);
        lastDrawnFingerprint[5] = (snapshotR.size() > 0)
                                    ? snapshotR.getUnchecked(snapshotR.size() - 1)
                                    : 0.0f;
    }
    lastDrawnMode             = displayMode;
    lastDrawnAutoGain         = autoGainFactor;
    lastDrawnWaveTraceGen     = waveTraceGen;
    dynamicLayerAppearanceGen = curAppGen;
    dynamicLayerFontGen       = curFontGen;
    dynamicLayerDirty         = false;
}
