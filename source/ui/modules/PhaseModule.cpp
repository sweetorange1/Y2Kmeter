#include "source/ui/modules/ExclusiveTraces.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MillenniumScale.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/toys/ToyKit.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/FramePacing.h"
#include <array>
#include <cstring>
#include <limits>

namespace
{
    // Width / Balance 条左侧的文字列（GL 快照 / overlay / 旧绘制路径共用）：
    //   标签在整列内水平居中，列右缘再留 barLabelGap 给凹陷条形的起点。
    //   列宽取「最宽标签 "WIDTH" 在 9px bold 下实测约 36px（Silkscreen 35.6 /
    //   ChillBitmap 36.3）+ 两侧各 6px 呼吸」= 48 —— 旧值 60 时左右各空 12px，
    //   文字看着离两侧都太远；缩小后条形顺带加宽 12px。
    constexpr int barLabelW     = 44;   // 纯文字列（不含右侧间隙）
    constexpr int barLabelGap   = 4;
    // 条形本体的左边界 = 标签的居中范围（文字列 + 间隙一起参与居中）
    constexpr int barLeftInset  = barLabelW + barLabelGap;
    // 右侧独立读数列（供 "100%" / "L100" / "R100" 显示，避免与 LED 格及 Frosted/Neon 边框重叠）
    constexpr int barReadoutW   = 36;
    constexpr int barReadoutGap = 4;
    constexpr int barRightInset = barReadoutW + barReadoutGap;
    // Correlation Dial 顶部给 "CORR" + 数值读数（y+14..28）+ "0" 刻度标签预留的安全净空
    constexpr int kDialReadoutReserve = 48;

    struct BarRowLayout
    {
        juce::Rectangle<int> labelRect;
        juce::Rectangle<int> barRect;
        juce::Rectangle<int> valueRect;
    };

    inline BarRowLayout layoutBarRow (juce::Rectangle<int> row) noexcept
    {
        constexpr int fullWidth = barLeftInset + barRightInset + 24;
        if (row.getWidth() >= fullWidth)
            return { row.withWidth (barLeftInset),
                     row.withTrimmedLeft (barLeftInset).withTrimmedRight (barRightInset),
                     row.withTrimmedLeft (row.getWidth() - barReadoutW).withTrimmedRight (2) };

        // In a narrow column put the caption and value above the meter when possible.
        const int readout = juce::jmin (barReadoutW, row.getWidth() / 2);
        if (row.getHeight() >= 26)
        {
            auto text = row.removeFromTop (12);
            auto value = text.removeFromRight (readout);
            return { text, row, value };
        }

        auto value = row.removeFromRight (readout);
        auto label = row.removeFromLeft (juce::jlimit (0, barLeftInset, row.getWidth() - 18));
        return { label, row, value };
    }

    inline bool useCompactDial (juce::Rectangle<int> area) noexcept
    {
        return area.getHeight() < 76 || area.getWidth() < 54;
    }

    inline juce::Rectangle<float> compactRail (juce::Rectangle<int> area) noexcept
    {
        auto cell = area.reduced (2);
        return cell.getHeight() >= 23 ? cell.removeFromBottom (7).reduced (2, 1).toFloat()
                                      : juce::Rectangle<float>();
    }

    template <typename Draw>
    void drawPhaseDividers (juce::Rectangle<int> gonio, juce::Rectangle<int> dial,
                            juce::Rectangle<int> width, juce::Rectangle<int> balance, Draw draw)
    {
        auto divide = [&] (auto first, auto second, float inset)
        {
            if (first.isEmpty() || second.isEmpty()) return;
            if (second.getX() >= first.getRight())
            {
                const float x = .5f * (float) (first.getRight() + second.getX());
                draw (x, first.getY() + inset, x, first.getBottom() - inset);
            }
            else
            {
                const float y = .5f * (float) (first.getBottom() + second.getY());
                draw (first.getX() + inset, y, first.getRight() - inset, y);
            }
        };
        divide (gonio, dial, 2.f);
        divide (gonio.getUnion (dial), width.isEmpty() ? balance : width, 1.f);
    }

    inline juce::Rectangle<int> clampLabelRect (juce::Rectangle<int> r,
                                                juce::Rectangle<int> bounds) noexcept
    {
        const int x = juce::jlimit (bounds.getX(), juce::jmax (bounds.getX(), bounds.getRight() - r.getWidth()), r.getX());
        const int y = juce::jlimit (bounds.getY(), juce::jmax (bounds.getY(), bounds.getBottom() - r.getHeight()), r.getY());
        return r.withPosition (x, y);
    }

    inline juce::Colour phaseBackdropColour() noexcept
    {
        const auto& tokens = PinkXP::getSkinTokens();
        if (tokens.isChromaKey)
            return PinkXP::chromaKeyBackdropColour();
        return PinkXP::content;
    }

    // GL 侧渐细指针（现代 / 金属 / 玻璃 / 霓虹 / 像素表盘共用平滑反走样指针）
    void appendTaperedNeedleGl (std::vector<float>& v,
                                float x0, float y0, float x1, float y1,
                                float baseHalfW, float tipHalfW, juce::Colour c)
    {
        const float dx = x1 - x0, dy = y1 - y0;
        const float len = std::sqrt (dx * dx + dy * dy);
        if (len < 1.0e-5f || c.getFloatAlpha() <= 0.001f)
            return;

        const float nx = -dy / len, ny = dx / len;
        const float r = c.getFloatRed(), g = c.getFloatGreen(),
                    b = c.getFloatBlue(), a = c.getFloatAlpha();
        const float q[36] = {
            x0 + nx * baseHalfW, y0 + ny * baseHalfW, r, g, b, a,
            x1 + nx * tipHalfW,  y1 + ny * tipHalfW,  r, g, b, a,
            x0 - nx * baseHalfW, y0 - ny * baseHalfW, r, g, b, a,
            x1 + nx * tipHalfW,  y1 + ny * tipHalfW,  r, g, b, a,
            x1 - nx * tipHalfW,  y1 - ny * tipHalfW,  r, g, b, a,
            x0 - nx * baseHalfW, y0 - ny * baseHalfW, r, g, b, a,
        };
        v.insert (v.end(), q, q + 36);
    }

    // CPU 侧渐细指针路径
    void drawTaperedNeedleCpu (juce::Graphics& g,
                               float x0, float y0, float x1, float y1,
                               float baseHalfW, float tipHalfW, juce::Colour c)
    {
        const float dx = x1 - x0, dy = y1 - y0;
        const float len = std::sqrt (dx * dx + dy * dy);
        if (len < 1.0e-5f || c.isTransparent())
            return;

        const float nx = -dy / len, ny = dx / len;
        juce::Path p;
        p.startNewSubPath (x0 + nx * baseHalfW, y0 + ny * baseHalfW);
        p.lineTo          (x1 + nx * tipHalfW,  y1 + ny * tipHalfW);
        p.lineTo          (x1 - nx * tipHalfW,  y1 - ny * tipHalfW);
        p.lineTo          (x0 - nx * baseHalfW, y0 - ny * baseHalfW);
        p.closeSubPath();
        g.setColour (c);
        g.fillPath (p);
    }
}

// ==========================================================
// PhaseModule
// ==========================================================

PhaseModule::PhaseModule(AnalyserHub& h)
    : GlDirectModuleBase(ModuleType::phase),
      hub(h)
{
    // 订阅按项开关：相位图需要 Oscilloscope（点云），相关/宽度/平衡需要 Phase
    updateSubscriptions();
    hub.addFrameListener(this);

    setMinSize(64, 64);
    setDefaultSize(320, 192); // phase 5×3 大格
    setControlPanelEnabled (true);

    themeSubToken = PinkXP::subscribeThemeChanged([this]()
    {
        if (PinkXP::isThemeLivePreviewActive() && glDirectActive.load (std::memory_order_acquire))
        {
            buildGlSnapshot();
            requestGlFrameOnly();
            return;
        }
        invalidateOverlayState();
        settledSilentKey_ = 0;
        invalidateStaticLayer();
        buildGlSnapshot();   // GL 快照含底色/几何颜色，主题切换必须重建
        repaint();
    });
}

PhaseModule::~PhaseModule()
{
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged(themeSubToken);
        themeSubToken = -1;
    }

    // Phase F：先解绑 FrameListener
    hub.removeFrameListener(this);
    if (phaseRetained) hub.release(AnalyserHub::Kind::Phase);
    if (oscRetained)   hub.release(AnalyserHub::Kind::Oscilloscope);
}

// 按当前启用项增减 Hub 订阅（引用计数为 0 的分析路径 pushStereo 会直接跳过）
void PhaseModule::updateSubscriptions()
{
    const bool wantOsc   = items.gonio;
    const bool wantPhase = items.corr || items.width || items.bal;

    if (wantOsc != oscRetained)
    {
        if (wantOsc) hub.retain(AnalyserHub::Kind::Oscilloscope);
        else         hub.release(AnalyserHub::Kind::Oscilloscope);
        oscRetained = wantOsc;
    }
    if (wantPhase != phaseRetained)
    {
        if (wantPhase) hub.retain(AnalyserHub::Kind::Phase);
        else           hub.release(AnalyserHub::Kind::Phase);
        phaseRetained = wantPhase;
    }
}

// ----------------------------------------------------------
// 持久化 / 控制面板
// ----------------------------------------------------------
juce::ValueTree PhaseModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");
    s.setProperty ("itemGonio", items.gonio, nullptr);
    s.setProperty ("itemCorr",  items.corr,  nullptr);
    s.setProperty ("itemWidth", items.width, nullptr);
    s.setProperty ("itemBal",   items.bal,   nullptr);
    s.setProperty ("gonioStyle", (int) gonioStyle, nullptr);
    s.setProperty ("barStyle",   (int) barStyle,   nullptr);
    s.setProperty ("gonioGain",  (double) gonioGain, nullptr);
    s.setProperty ("gonioSize",  (double) gonioSize, nullptr);
    s.setProperty ("smoothing",  (double) smoothingScale, nullptr);
    s.setProperty ("showGrid",   showGonioGrid, nullptr);
    y2k::palette::savePaletteId (s, "scatterPaletteId", scatterColor);
    s.setProperty ("gradientColour", scatterColor != y2k::palette::PaletteId::theme && ! bandColour, nullptr);
    s.setProperty ("bandColour",     bandColour, nullptr);
    y2k::palette::saveRgb24 (s, "bandLowColour",  bandLowRgb24);
    y2k::palette::saveRgb24 (s, "bandMidColour",  bandMidRgb24);
    y2k::palette::saveRgb24 (s, "bandHighColour", bandHighRgb24);
    s.setProperty ("crossLow",       (double) crossLowHz, nullptr);
    s.setProperty ("crossHigh",      (double) crossHighHz, nullptr);
    return s;
}

void PhaseModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    auto getB = [&] (const char* k, bool& dst)
    {
        if (state.hasProperty (k)) dst = (bool) state.getProperty (k);
    };

    Items it = items;
    getB ("itemGonio", it.gonio); getB ("itemCorr", it.corr);
    getB ("itemWidth", it.width); getB ("itemBal", it.bal);
    if (! it.any()) it = Items();
    items = it;

    if (state.hasProperty ("gonioStyle"))
        gonioStyle = (int) state.getProperty ("gonioStyle") == 1 ? GonioStyle::trace : GonioStyle::dots;
    if (state.hasProperty ("barStyle"))
        barStyle = (int) state.getProperty ("barStyle") == 1 ? BarStyle::solid : BarStyle::segmented;
    if (state.hasProperty ("gonioGain"))
        gonioGain = juce::jlimit (0.5f, 3.0f, (float) (double) state.getProperty ("gonioGain"));
    if (state.hasProperty ("gonioSize"))
        gonioSize = juce::jlimit (1.0f, 4.0f, (float) (double) state.getProperty ("gonioSize"));
    if (state.hasProperty ("smoothing"))
        smoothingScale = juce::jlimit (0.2f, 3.0f, (float) (double) state.getProperty ("smoothing"));
    if (state.hasProperty ("showGrid"))
        showGonioGrid = (bool) state.getProperty ("showGrid");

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
        const bool legacyBand = state.hasProperty ("bandColour") ? (bool) state.getProperty ("bandColour") : false;
        const bool legacyGrad = state.hasProperty ("gradientColour") ? (bool) state.getProperty ("gradientColour") : (! legacyBand);
        bandColour   = legacyBand;
        scatterColor = legacyGrad ? y2k::palette::PaletteId::dualAccent : y2k::palette::PaletteId::theme;
    }
    y2k::palette::loadRgb24 (state, "bandLowColour",  bandLowRgb24);
    y2k::palette::loadRgb24 (state, "bandMidColour",  bandMidRgb24);
    y2k::palette::loadRgb24 (state, "bandHighColour", bandHighRgb24);
    if (state.hasProperty ("crossLow"))
        crossLowHz = juce::jlimit (80.0f, 1000.0f, (float) (double) state.getProperty ("crossLow"));
    if (state.hasProperty ("crossHigh"))
        crossHighHz = juce::jlimit (500.0f, 10000.0f, (float) (double) state.getProperty ("crossHigh"));

    splitter.setCrossover (crossLowHz, crossHighHz);
    if (gonioBandActive())
        refreshBandSplit();

    updateSubscriptions();
    invalidateStaticLayer();
    layoutContent (getContentBounds());
    buildGlSnapshot();
    refreshControlPanel();
    repaint();
}

void PhaseModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    const auto hasGonio = [this] { return items.gonio; };

    out.push_back (ParamDef::toggle ("itemGonio", "Goniometer",
        "Left against right as a mid/side vector scope. A tall thin shape is mono, a wide cloud is stereo.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemCorr", "Correlation dial",
        "+1 = mono-safe, 0 = very wide, -1 = out of phase. A needle below 0 means parts cancel in mono.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemWidth", "Width bar",
        "How much of the signal lives in the side channel, 0 - 100%.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemBal", "Balance bar",
        "Left / right level balance. C = centred.").in ("Show"));

    out.push_back (ParamDef::choice ("gonioStyle", "Goniometer style",
        { "Dots", "Trace" },
        "Dots: each sample is a pixel. Trace: neighbouring samples are joined by a thin line.")
        .in ("Style").when (hasGonio));
    out.push_back (ParamDef::slider ("gonioGain", "Goniometer zoom", 0.5, 3.0, 0.1, " x",
        "Scale the M/S vector plot so quieter mixes fill the diamond clearly.")
        .in ("Style").when (hasGonio));
    out.push_back (ParamDef::slider ("gonioSize", "Dot / line size", 1.0, 4.0, 0.5, " px",
        "Pixel size for goniometer dots or stroke thickness for trace lines.")
        .in ("Style").when (hasGonio));
    out.push_back (ParamDef::toggle ("showGrid", "Goniometer grid",
        "Show the diamond frame, M/S crosshairs, L/R diagonals, and axis labels.")
        .in ("Style").when (hasGonio));
    out.push_back (ParamDef::choice ("barStyle", "Bar style",
        { "Segmented", "Solid" },
        "Segmented: pixel cells. Solid: one continuous filled bar.")
        .in ("Style").when ([this] { return items.width || items.bal; }));
    out.push_back (ParamDef::slider ("smoothing", "Response speed", 0.2, 3.0, 0.1, " x",
        "How quickly the correlation needle, width bar, and balance bar react.")
        .in ("Style"));

    out.push_back (ParamDef::toggle ("bandColour", "3-Band colour",
        "Split audio into Low, Mid and High frequency bands and colour each band separately.")
        .in ("Colour").when (hasGonio));
    out.push_back (ParamDef::choice ("scatterColor", "Colour mode",
        y2k::palette::scatterLabels(),
        "Radial goniometer colour scheme when 3-Band colour is OFF (works for both Dots and Trace): Theme, Dual Accent, or studio palettes.")
        .in ("Colour").when ([this] { return items.gonio && ! bandColour; }));
    out.push_back (ParamDef::colour ("bandLowColour", "Low colour",
        y2k::bands::kDefaultLowRgb24,
        "Colour for low-frequency band dots/traces below the Low / mid split.")
        .in ("Colour").when ([this] { return gonioBandActive(); }));
    out.push_back (ParamDef::colour ("bandMidColour", "Mid colour",
        y2k::bands::kDefaultMidRgb24,
        "Colour for mid-frequency band dots/traces between the two split frequencies.")
        .in ("Colour").when ([this] { return gonioBandActive(); }));
    out.push_back (ParamDef::colour ("bandHighColour", "High colour",
        y2k::bands::kDefaultHighRgb24,
        "Colour for high-frequency band dots/traces above the Mid / high split.")
        .in ("Colour").when ([this] { return gonioBandActive(); }));
    out.push_back (ParamDef::slider ("crossLow", "Low / mid split", 80.0, 1000.0, 10.0, " Hz",
        "Frequencies below this crossover belong to the Low band.", 200.0)
        .in ("Colour").when ([this] { return gonioBandActive(); }));
    out.push_back (ParamDef::slider ("crossHigh", "Mid / high split", 500.0, 10000.0, 100.0, " Hz",
        "Frequencies above this crossover belong to the High band.", 2000.0)
        .in ("Colour").when ([this] { return gonioBandActive(); }));
}

double PhaseModule::getParamValue (const juce::String& id) const
{
    if (id == "itemGonio")      return items.gonio ? 1.0 : 0.0;
    if (id == "itemCorr")       return items.corr ? 1.0 : 0.0;
    if (id == "itemWidth")      return items.width ? 1.0 : 0.0;
    if (id == "itemBal")        return items.bal ? 1.0 : 0.0;
    if (id == "gonioStyle")     return (double) (int) gonioStyle;
    if (id == "gonioGain")      return (double) gonioGain;
    if (id == "gonioSize")      return (double) gonioSize;
    if (id == "showGrid")       return showGonioGrid ? 1.0 : 0.0;
    if (id == "barStyle")       return (double) (int) barStyle;
    if (id == "smoothing")      return (double) smoothingScale;
    if (id == "scatterColor")   return (double) y2k::palette::indexInRoster (y2k::palette::scatterRoster().data(), y2k::palette::kScatterCount, scatterColor, 1);
    if (id == "gradientColour") return (scatterColor != y2k::palette::PaletteId::theme && ! bandColour) ? 1.0 : 0.0;
    if (id == "bandColour")     return bandColour ? 1.0 : 0.0;
    if (id == "bandLowColour")  return (double) bandLowRgb24;
    if (id == "bandMidColour")  return (double) bandMidRgb24;
    if (id == "bandHighColour") return (double) bandHighRgb24;
    if (id == "crossLow")       return (double) crossLowHz;
    if (id == "crossHigh")      return (double) crossHighHz;
    return 0.0;
}

void PhaseModule::setParamValue (const juce::String& id, double v)
{
    if (id == "gonioStyle")
    {
        gonioStyle = juce::roundToInt (v) == 1 ? GonioStyle::trace : GonioStyle::dots;
        if (gonioBandActive())
            refreshBandSplit();
        buildGlSnapshot(); repaint();
        return;
    }
    if (id == "gonioGain")
    {
        gonioGain = juce::jlimit (0.5f, 3.0f, (float) v);
        buildGlSnapshot(); repaint();
        return;
    }
    if (id == "gonioSize")
    {
        gonioSize = juce::jlimit (1.0f, 4.0f, (float) v);
        buildGlSnapshot(); repaint();
        return;
    }
    if (id == "showGrid")
    {
        showGonioGrid = (v >= 0.5);
        invalidateStaticLayer(); buildGlSnapshot(); repaint();
        return;
    }
    if (id == "smoothing")
    {
        smoothingScale = juce::jlimit (0.2f, 3.0f, (float) v);
        return;
    }
    if (id == "barStyle")
    {
        barStyle = juce::roundToInt (v) == 1 ? BarStyle::solid : BarStyle::segmented;
        buildGlSnapshot(); repaint();
        return;
    }
    if (id == "scatterColor")
    {
        const auto next = y2k::palette::paletteAtRoster (y2k::palette::scatterRoster().data(),
                                                         y2k::palette::kScatterCount,
                                                         juce::roundToInt (v));
        if (scatterColor != next)
        {
            scatterColor = next;
            buildGlSnapshot(); repaint();
        }
        return;
    }
    if (id == "gradientColour")
    {
        const bool next = (v >= 0.5);
        const auto target = next ? y2k::palette::PaletteId::dualAccent : y2k::palette::PaletteId::theme;
        if (scatterColor != target || bandColour)
        {
            bandColour   = false;
            scatterColor = target;
            buildGlSnapshot(); repaint();
        }
        return;
    }
    if (id == "bandColour")
    {
        const bool next = (v >= 0.5);
        if (bandColour != next)
        {
            bandColour = next;
            if (gonioBandActive())
            {
                splitter.setCrossover (crossLowHz, crossHighHz);
                refreshBandSplit();
            }
            buildGlSnapshot(); repaint();
        }
        return;
    }
    if (id == "bandLowColour")  { bandLowRgb24  = y2k::palette::paramDoubleToRgb24 (v); buildGlSnapshot(); repaint(); return; }
    if (id == "bandMidColour")  { bandMidRgb24  = y2k::palette::paramDoubleToRgb24 (v); buildGlSnapshot(); repaint(); return; }
    if (id == "bandHighColour") { bandHighRgb24 = y2k::palette::paramDoubleToRgb24 (v); buildGlSnapshot(); repaint(); return; }
    if (id == "crossLow")
    {
        crossLowHz = juce::jlimit (80.0f, 1000.0f, (float) v);
        splitter.setCrossover (crossLowHz, crossHighHz);
        if (gonioBandActive())
            refreshBandSplit();
        buildGlSnapshot(); repaint();
        return;
    }
    if (id == "crossHigh")
    {
        crossHighHz = juce::jlimit (500.0f, 10000.0f, (float) v);
        splitter.setCrossover (crossLowHz, crossHighHz);
        if (gonioBandActive())
            refreshBandSplit();
        buildGlSnapshot(); repaint();
        return;
    }

    const bool on = v >= 0.5;
    Items it = items;
    if      (id == "itemGonio") it.gonio = on;
    else if (id == "itemCorr")  it.corr = on;
    else if (id == "itemWidth") it.width = on;
    else if (id == "itemBal")   it.bal = on;
    else return;

    if (! it.any())
        return;   // 至少保留一项

    items = it;
    if (gonioBandActive())
        refreshBandSplit();
    updateSubscriptions();
    invalidateStaticLayer();
    layoutContent (getContentBounds());
    buildGlSnapshot();
    repaint();
}

void PhaseModule::refreshBandSplit()
{
    const int n = juce::jmin (oscL.size(), oscR.size());
    if (! gonioBandActive() || n <= 1)
        return;

    const double fs = hub.getSampleRate();
    if (fs != splitterRate)
    {
        splitter.prepare (fs, crossLowHz, crossHighHz);
        splitterRate = fs;
    }

    lowL.resize ((size_t) n);  lowR.resize ((size_t) n);
    midL.resize ((size_t) n);  midR.resize ((size_t) n);
    highL.resize ((size_t) n); highR.resize ((size_t) n);

    splitter.split (oscL.getRawDataPointer(), oscR.getRawDataPointer(), n,
                    lowL.data(), lowR.data(), midL.data(), midR.data(),
                    highL.data(), highR.data());
}

// ----------------------------------------------------------
// 区域划分（layoutContent / GL 快照 / overlay / 静态层共用同一份几何）
//   常规尺寸保留横排仪表及底部条形，高窄改为叠排，扁宽把条形移至右列。
// ----------------------------------------------------------
PhaseModule::Areas PhaseModule::computeAreas (juce::Rectangle<int> rawContent) const
{
    Areas a;

    const auto content = (rawContent.getWidth() >= 20 && rawContent.getHeight() >= 20)
                             ? rawContent.reduced (4)
                             : rawContent;
    if (content.isEmpty())
        return a;

    const int w = content.getWidth(), h = content.getHeight();
    const bool hasUpper = items.gonio || items.corr;
    const int barRows = (items.width ? 1 : 0) + (items.bal ? 1 : 0);
    constexpr int barGap = 2;
    constexpr int plotGap = 8;
    constexpr int meterGap = 6;
    constexpr int fullBarWidth = barLeftInset + barRightInset + 24;
    auto upper = content;
    auto lower = content;
    int rowH = 0;

    if (barRows > 0)
    {
        // A short panel gains the full plot height by using a separate meter column.
        const int minPlots = (items.gonio ? h : 0) + (items.corr ? 80 : 0)
                           + (items.gonio && items.corr ? plotGap : 0);
        const bool side = hasUpper && (w >= 4 * h || h < 76 + barRows * 20 + meterGap)
                         && w >= minPlots + meterGap + fullBarWidth;
        const int gaps = barGap * (barRows - 1);
        if (side)
        {
            const int plots = minPlots + (items.corr ? juce::jmax (0, 2 * h - 160) : 0);
            upper = content.withWidth (juce::jmin (plots, w - meterGap - fullBarWidth));
            lower = content.withLeft (upper.getRight() + meterGap);
        }

        if (! hasUpper || side)
        {
            rowH = juce::jlimit (0, 44, (h - gaps) / barRows);
            lower = lower.withTrimmedTop ((h - gaps - rowH * barRows) / 2);
        }
        else
        {
            const int preferred = w < fullBarWidth && h >= 160 ? 28 : 20;
            rowH = juce::jmin (juce::jlimit (10, preferred, h / 5), juce::jmax (0, (h - gaps) / barRows));
            lower = content.withHeight (rowH * barRows + gaps).withBottomY (content.getBottom());
            upper = content.withTrimmedBottom (lower.getHeight() + meterGap);
        }
        if (items.width)   a.width   = lower.removeFromTop (rowH);
        if (items.bal)     a.balance = lower.withTrimmedTop (items.width ? barGap : 0).withHeight (rowH);
    }

    if (items.gonio && items.corr)
    {
        const int available = upper.getHeight() - plotGap;
        if (available >= 96 && available >= upper.getWidth() * 5 / 4)
        {
            // Keep the diamond square and the dial close to its readout even in a tall column.
            const int dialHeight = juce::jmin (kDialReadoutReserve + 12 + w / 2, available / 2);
            a.gonio = upper.withHeight (available - dialHeight);
            a.dial = upper.withTrimmedTop (a.gonio.getHeight() + plotGap);
        }
        else
        {
            const int size = juce::jmin (upper.getWidth() * 5 / 9, upper.getHeight());
            a.gonio = upper.withWidth (size);
            a.dial = upper.withTrimmedLeft (size + plotGap);
        }
    }
    else if (items.gonio) a.gonio = upper;
    else if (items.corr)  a.dial  = upper;

    return a;
}

// ----------------------------------------------------------
// onFrame
// ----------------------------------------------------------
void PhaseModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this)) return;

    float gonioPeak = 0.0f;
    // Oscilloscope 点云数据（从聚合帧内的 oscL/oscR 直接 memcpy 入 juce::Array）
    if (items.gonio && frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        const int n = (int) juce::jmin (frame.oscL.size(), frame.oscR.size());
        if (n > 0)
            gonioPeak = y2k::lab::findStereoTailPeakAbs (frame.oscL.data(), frame.oscR.data(), n, n);
        oscL.resize(n);
        oscR.resize(n);
        if (n > 0)
        {
            std::memcpy (oscL.getRawDataPointer(), frame.oscL.data(), (size_t) n * sizeof (float));
            std::memcpy (oscR.getRawDataPointer(), frame.oscR.data(), (size_t) n * sizeof (float));
        }
    }

    const float prevCorr = smoothedCorr;
    const float prevWidth = smoothedWidth;
    const float prevBal = smoothedBalance;
    if (frame.has (AnalyserHub::Kind::Phase))
    {
        const auto& snap = frame.phase;
        const float a = y2k::pacing::alphaForDt (0.25f, frame.dtSec * smoothingScale);
        auto smooth = [a](float cur, float target)
        {
            if (! std::isfinite(target)) target = 0.0f;
            return cur + a * (target - cur);
        };
        smoothedCorr    = smooth(smoothedCorr,    snap.correlation);
        smoothedWidth   = smooth(smoothedWidth,   snap.width);
        smoothedBalance = smooth(smoothedBalance, snap.balance);
    }

    const auto appGen = PinkXP::getAppearanceGeneration();
    const auto contentNow = getContentBounds();
    const juce::uint64 curSilentKey =
        ((juce::uint64) (uint32_t) contentNow.getWidth() << 48)
        ^ ((juce::uint64) (uint32_t) contentNow.getHeight() << 32)
        ^ ((juce::uint64) appGen * 2654435761ull)
        ^ ((juce::uint64) ((items.gonio ? 1u : 0u) | (items.corr ? 2u : 0u)
                         | (items.width ? 4u : 0u) | (items.bal ? 8u : 0u)
                         | ((uint32_t) gonioStyle << 4) | ((uint32_t) barStyle << 6)
                         | (showGonioGrid ? 128u : 0u) | (bandColour ? 256u : 0u)
                         | ((uint32_t) scatterColor << 9)
                         | (PinkXP::isChromaKeySkin() ? (1u << 16) : 0u)));

    const bool gonioSilent = (! items.gonio) || (gonioPeak <= 1.0e-5f);
    const bool phaseStationary = (std::abs (smoothedCorr - prevCorr) <= 1.0e-5f)
                              && (std::abs (smoothedWidth - prevWidth) <= 1.0e-5f)
                              && (std::abs (smoothedBalance - prevBal) <= 1.0e-5f);
    if (gonioSilent && phaseStationary)
    {
        if (silentSettledRun_ >= 4 && settledSilentKey_ == curSilentKey && overlayState_.valid && overlayState_.lastAppGen == appGen)
            return;
        silentSettledRun_ = juce::jmin (16, silentSettledRun_ + 1);
    }
    else
    {
        silentSettledRun_ = 0;
        settledSilentKey_ = 0;
    }

    if (items.gonio && gonioBandActive() && gonioPeak > 1.0e-5f)
        refreshBandSplit();
    else if (items.gonio && gonioBandActive())
    {
        const int n = juce::jmin (oscL.size(), oscR.size());
        lowL.assign ((size_t) n, 0.0f);  lowR.assign ((size_t) n, 0.0f);
        midL.assign ((size_t) n, 0.0f);  midR.assign ((size_t) n, 0.0f);
        highL.assign ((size_t) n, 0.0f); highR.assign ((size_t) n, 0.0f);
    }

    // v2.9.4：同步生成 GL 直渲染快照（几何保持满帧 60Hz GL 直绘）
    // v3.5.3：仅当 paintGlOverlay() 实际显示的数值读数（CORR/WIDTH/BAL）变化且满足 ≤16Hz 节流，
    //   或非 GL 接管态时才触发软件组件重绘，消除每帧 60Hz CachedImage 整块重绘与拼豆层联动卡顿。
    buildGlSnapshot();
    if (gonioSilent && phaseStationary && silentSettledRun_ >= 4)
        settledSilentKey_ = curSilentKey;

    auto& st = overlayState_;
    const auto nowMs  = juce::Time::getMillisecondCounter();

    const int  corrCentis = juce::roundToInt (juce::jlimit (-1.0f, 1.0f, smoothedCorr) * 100.0f);
    const bool corrNeg    = (smoothedCorr < 0.0f);
    const int  widthPct   = juce::roundToInt (juce::jlimit (0.0f, 1.0f, smoothedWidth) * 100.0f);
    const float clampedBal = juce::jlimit (-1.0f, 1.0f, smoothedBalance);
    const int  balPct     = (std::abs (clampedBal) < 0.02f) ? 0 : juce::roundToInt (clampedBal * 100.0f);

    const bool valuesChanged = (items.corr  && (corrCentis != st.corrCentis || corrNeg != st.corrNeg))
                            || (items.width && (widthPct   != st.widthPct))
                            || (items.bal   && (balPct     != st.balPct));

    // 首帧或外观变更立即刷新；数值跳动限制在 ~16Hz（60ms），与 Loudness 读数节奏一致且人眼无感
    const bool overlayDirty = (! st.valid || st.lastAppGen != appGen)
                           || (valuesChanged && (nowMs - st.lastRepaintMs) >= 60u);

    if (overlayDirty)
    {
        st.corrCentis    = corrCentis;
        st.corrNeg       = corrNeg;
        st.widthPct      = widthPct;
        st.balPct        = balPct;
        st.lastRepaintMs = nowMs;
        st.lastAppGen    = appGen;
        st.valid         = true;
    }

    if (overlayDirty || ! requestGlFrameOnly())
        repaintFrameContent();
}


// ----------------------------------------------------------
// Toybox（v3.0.0）：Gonio 声呐 + 幽灵指针（§8.3）
// ----------------------------------------------------------
bool PhaseModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (areaGonio.contains (panelPos))
    {
        out.kind = 2;                 // M/S 菱形荧光轨道电子
        out.rect = areaGonio.toFloat();
        out.pos  = panelPos.toFloat();
        return true;
    }
    if (areaDial.contains (panelPos) && (! useCompactDial (areaDial) || ! compactRail (areaDial).isEmpty()))
    {
        out.kind = 3;                 // 指针弹拨虚影
        out.rect = areaDial.toFloat();
        out.pos  = panelPos.toFloat();
        return true;
    }
    if (areaWidth.contains (panelPos))
    {
        out.kind = 4;                 // WIDTH 条形荧光弹珠
        out.rect = areaWidth.toFloat();
        out.pos  = panelPos.toFloat();
        return true;
    }
    if (areaBalance.contains (panelPos))
    {
        out.kind = 5;                 // BAL 条形荧光弹珠
        out.rect = areaBalance.toFloat();
        out.pos  = panelPos.toFloat();
        return true;
    }
    return false;
}

void PhaseModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    if (hit.kind == 2)
    {
        ctx.addModuleActorCapped (makePhaseGonioOrbiterActor (hit.pos, areaGonio), 6);
    }
    else if (hit.kind == 3)
    {
        if (useCompactDial (hit.rect.toNearestInt()))
        {
            const auto rail = compactRail (hit.rect.toNearestInt());
            if (! rail.isEmpty())
                ctx.addModuleActorCapped (makeTrackOrbActor (rail, hit.pos, true), 6);
            return;
        }
        // 从点击角度弹拨虚影指针，欠阻尼弹簧弹回真实 smoothedCorr 角度
        const auto inner = hit.rect.toNearestInt().reduced (6);
        const float cx = (float) inner.getCentreX();
        const float cy = (float) inner.getBottom();
        const float R  = juce::jmin ((float) inner.getWidth() * 0.46f,
                                     (float) inner.getHeight() - (float) kDialReadoutReserve);
        const float restTh = (juce::jlimit (-1.0f, 1.0f, smoothedCorr) * 0.5f + 0.5f)
                             * juce::MathConstants<float>::pi;
        const float clickTh = juce::jlimit (0.04f, juce::MathConstants<float>::pi - 0.04f,
                                            std::atan2 (juce::jmax (1.0f, cy - hit.pos.y), cx - hit.pos.x));
        ctx.addModuleActorCapped (makeGhostNeedleActor ({ cx, cy }, juce::jmax (6.0f, R), restTh, clickTh), 6);
    }
    else if (hit.kind == 4 || hit.kind == 5)
    {
        const auto barArea = layoutBarRow (hit.kind == 4 ? areaWidth : areaBalance).barRect.reduced (2);
        if (barArea.getWidth() >= 10 && barArea.getHeight() >= 4)
            ctx.addModuleActorCapped (makeTrackOrbActor (barArea.toFloat(), hit.pos, hit.kind == 5), 6);
    }
}

// ----------------------------------------------------------
// layoutContent
// ----------------------------------------------------------
#if defined(Y2K_PETJAM_INTEGRATED)
juce::Point<float> PhaseModule::roomMarker (int zone) const
{
    if (zone == 1) return areaGonio.toFloat().getCentre();
    if (zone == 2 && ! useCompactDial (areaDial))
    {
        const auto face = areaDial.reduced (6);
        const float r = juce::jmin (face.getWidth() * .46f, (float) face.getHeight() - kDialReadoutReserve) - 4.f;
        const auto theta = (.5f + .5f * smoothedCorr) * juce::MathConstants<float>::pi;
        return { face.getCentreX() - r * std::cos (theta), face.getBottom() - r * std::sin (theta) };
    }
    const auto area = zone == 2 ? areaDial : zone == 3 ? areaWidth : areaBalance;
    const auto rail = zone == 2 ? compactRail (area) : layoutBarRow (area).barRect.reduced (2).toFloat();
    if (rail.isEmpty()) return area.toFloat().getCentre();
    const float fraction = zone == 3 ? smoothedWidth : .5f + .5f * (zone == 2 ? smoothedCorr : smoothedBalance);
    return { rail.getX() + rail.getWidth() * juce::jlimit (0.f, 1.f, fraction), rail.getCentreY() };
}
#endif

void PhaseModule::layoutContent(juce::Rectangle<int> content)
{
    const auto a = computeAreas (content);
    areaGonio   = a.gonio;
    areaDial    = a.dial;
    areaWidth   = a.width;
    areaBalance = a.balance;

    // v2.9.5：尺寸守卫（防 layoutContent 每帧触发导致的交互卡顿）
    if (glCanvasSizeChanged (getGlCanvasBounds (content)))
    {
        invalidateOverlayState();
        settledSilentKey_ = 0;
        buildGlSnapshot();
    }
}

// ----------------------------------------------------------
// GlDirectModuleBase 钩子（v2.9.4 迁移）
// ----------------------------------------------------------
juce::Rectangle<int> PhaseModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return contentBounds;
}

void PhaseModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    // 接管时只画文字（几何全部由 GL 快照绘制）：轴标签、CORR 读数与刻度、
    //   WIDTH/BAL 标签与数值。绿幕下跳过静态刻度/标题，只留实时数值读数。
    const auto& tokens = PinkXP::getSkinTokens();
    const bool chromaKey = tokens.isChromaKey;
    const auto labelInk = PinkXP::readableInkOn (phaseBackdropColour());

    const auto areas = computeAreas (canvas);
    const auto areaGonio = areas.gonio;
    const auto areaDial = areas.dial;
    const auto areaWidth = areas.width;
    const auto areaBalance = areas.balance;

    // ---- Gonio 轴标签（绿幕不画，夹紧在凹槽内框里防贴边裁切）----
    if (! chromaKey && showGonioGrid && juce::jmin (areaGonio.getWidth(), areaGonio.getHeight()) >= 54)
    {
        auto inner = areaGonio.reduced (6);
        const auto safe = areaGonio.reduced (3);
        const float cx = (float) inner.getCentreX();
        const float cy = (float) inner.getCentreY();
        const float R  = (float) juce::jmin (inner.getWidth(), inner.getHeight()) * 0.48f;
        const auto axisStrong = PinkXP::Millennium::Scale::axisInk (.85f);
        const auto axisWeak   = PinkXP::Millennium::Scale::axisInk (.55f);
        const auto axisPt     = PinkXP::Millennium::Scale::axisSize (9.f);
        PinkXP::drawCachedText (g, "M",
                                clampLabelRect ({ juce::roundToInt (cx) - 10, juce::roundToInt (cy - R) - 12, 20, 12 }, safe),
                                juce::Justification::centred, axisPt, juce::Font::bold, axisStrong, true);
        PinkXP::drawCachedText (g, "S",
                                clampLabelRect ({ juce::roundToInt (cx + R) + 2, juce::roundToInt (cy) - 6, 12, 12 }, safe),
                                juce::Justification::centred, axisPt, juce::Font::bold, axisStrong, true);
        PinkXP::drawCachedText (g, "L",
                                clampLabelRect ({ juce::roundToInt (cx - R) - 12, juce::roundToInt (cy - R) - 12, 12, 12 }, safe),
                                juce::Justification::centred, axisPt, juce::Font::bold, axisWeak, true);
        PinkXP::drawCachedText (g, "R",
                                clampLabelRect ({ juce::roundToInt (cx + R), juce::roundToInt (cy - R) - 12, 12, 12 }, safe),
                                juce::Justification::centred, axisPt, juce::Font::bold, axisWeak, true);
    }

    drawCompactCorrelation (g, areaDial);
    // ---- Dial 刻度 + CORR 读数 ----
    if (! useCompactDial (areaDial))
    {
        auto inner = areaDial.reduced (6);
        const auto dialSafe = areaDial.reduced (3);
        const float cx = (float) inner.getCentreX();
        const float cy = (float) inner.getBottom();
        const float R = juce::jmin ((float) inner.getWidth() * 0.46f,
                                    (float) inner.getHeight() - (float) kDialReadoutReserve);
        if (R >= 10.0f)
        {
            if (! chromaKey)
            {
                auto thetaFor = [] (float corr) -> float
                {
                    const float t = juce::jlimit (-1.0f, 1.0f, corr) * 0.5f + 0.5f;
                    return t * juce::MathConstants<float>::pi;
                };
                const struct { float v; const char* s; } marks[] = {
                    { -1.0f, "-1" }, { -0.5f, "-.5" }, { 0.0f, "0" },
                    {  0.5f, "+.5"}, {  1.0f, "+1" }
                };
                for (auto& m : marks)
                {
                    if ((R < 25.f || areaDial.getWidth() < 76) && std::abs (m.v) == .5f) continue;
                    const float th = thetaFor (m.v);
                    const float px = cx - std::cos (th) * (R + 10.0f);
                    const float py = cy - std::sin (th) * (R + 10.0f);
                    const int lx = tokens.pixelSnapped ? (juce::roundToInt (px) - 12) : ((int) px - 12);
                    const int ly = tokens.pixelSnapped ? (juce::roundToInt (py) - 6)  : ((int) py - 6);
                    PinkXP::drawCachedText (g, m.s, clampLabelRect ({ lx, ly, 24, 12 }, dialSafe),
                                            juce::Justification::centred, PinkXP::Millennium::Scale::axisSize (8.f),
                                            juce::Font::plain, PinkXP::Millennium::Scale::axisInk (.75f), true);
                }

                PinkXP::drawCachedText (g, "CORR",
                                        juce::Rectangle<int> (inner.getX(), inner.getY() + 2, inner.getWidth(), 12),
                                        juce::Justification::centred, 10.0f, juce::Font::bold, PinkXP::ink);
            }

            const juce::Colour needleCol = (smoothedCorr < 0.0f)
                                               ? PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::sel, 3.5f)
                                               : PinkXP::pink600;
            g.setFont (PinkXP::getFont (11.0f, juce::Font::bold));
            g.setColour (needleCol);
            juce::String numTxt = juce::String (smoothedCorr, 2);
            if (smoothedCorr >= 0.0f) numTxt = "+" + numTxt;
            g.drawText (y2k::tr (numTxt),
                        juce::Rectangle<int> (inner.getX(), inner.getY() + 14, inner.getWidth(), 14),
                        juce::Justification::centred, false);
        }
    }

    // ---- Width / Balance 标签与数值 ----
    //   左列显示 WIDTH/BAL 标签，中段为凹槽与 LED 格，右列独立显示数值（避免与格子/边框重叠）
    {
        const auto valueInk = chromaKey ? PinkXP::ink : labelInk;

        if (! areaWidth.isEmpty())
        {
            const auto row = layoutBarRow (areaWidth);
            if (! chromaKey && ! row.labelRect.isEmpty())
                PinkXP::drawCachedText (g, row.labelRect.getWidth() < 36 ? "W" : "WIDTH", row.labelRect, juce::Justification::centred,
                                        9.0f, juce::Font::bold, labelInk);
            g.setColour (valueInk);
            g.setFont (PinkXP::getFont (9.0f, juce::Font::plain));
            g.drawFittedText (y2k::tr (juce::String ((int) std::round (smoothedWidth * 100.0f)) + "%"),
                              row.valueRect, juce::Justification::centredRight, 1, 0.80f);
        }

        if (! areaBalance.isEmpty())
        {
            const auto row = layoutBarRow (areaBalance);
            if (! chromaKey && ! row.labelRect.isEmpty())
                PinkXP::drawCachedText (g, row.labelRect.getWidth() < 24 ? "B" : "BAL", row.labelRect, juce::Justification::centred,
                                        9.0f, juce::Font::bold, labelInk);
            g.setColour (valueInk);
            g.setFont (PinkXP::getFont (9.0f, juce::Font::plain));

            const float b = juce::jlimit (-1.0f, 1.0f, smoothedBalance);
            juce::String txt;
            if (std::abs (b) < 0.02f)      txt = "C";
            else if (b < 0)                txt = "L" + juce::String ((int) std::round (-b * 100.0f));
            else                           txt = "R" + juce::String ((int) std::round ( b * 100.0f));
            g.drawFittedText (y2k::tr (txt), row.valueRect, juce::Justification::centredRight, 1, 0.80f);
        }
    }
}

namespace
{
    void addPhaseMarkers (std::vector<float>& mesh, juce::Rectangle<int> dial,
                          juce::Rectangle<int> width, juce::Rectangle<int> balance,
                          float corr, float spread, float pan)
    {
        using namespace y2k::exclusive;
        const auto ink = pigment (PinkXP::pink600);
        if (! useCompactDial (dial))
        {
            const auto face = dial.reduced (6);
            const float radius = juce::jmin (face.getWidth() * .46f, (float) face.getHeight() - kDialReadoutReserve);
            if (radius > 13.f)
            {
                const float a = unit (corr * .5f + .5f) * pi;
                const Pt origin ((float) face.getCentreX(), (float) face.getBottom());
                Trace { mesh, dial.toFloat() }.joint (origin - Pt (std::cos(a), std::sin(a)) * (radius - 4.f),
                                                      juce::jlimit (2.f,5.f,radius*.09f),ink,0);
            }
        }
        auto marker = [&] (juce::Rectangle<int> row, float fraction, int lane)
        {
            if (row.isEmpty()) return;
            const auto track = layoutBarRow (row).barRect.reduced (2).toFloat();
            if (track.getWidth() < 10.f || track.getHeight() < 3.f) return;
            const float r = juce::jlimit (2.f, 5.f, track.getHeight() * .48f);
            const Pt p (track.getX() + unit (fraction) * track.getWidth(), track.getCentreY());
            Trace { mesh, row.toFloat() }.joint (p, r, ink, lane);
        };
        marker (width, spread, 1);
        marker (balance, pan * .5f + .5f, 2);
    }
}

void PhaseModule::buildExclusiveGonio (std::vector<float>& mesh, juce::Rectangle<int> area) const
{
    const auto box = area.reduced (6).toFloat();
    if (box.isEmpty()) return;
    auto draw = [&] (const auto& left, const auto& right, juce::Colour colour, bool guides)
    {
        y2k::exclusive::phase (mesh, box, gonioGain, left, right, y2k::exclusive::pigment (colour),
                               smoothedCorr, gonioSize, guides && showGonioGrid);
    };
    if (gonioBandActive() && (int) lowL.size() == oscL.size())
    {
        draw (lowL, lowR, y2k::palette::rgb24ToColour (bandLowRgb24, 1.f), false);
        draw (midL, midR, y2k::palette::rgb24ToColour (bandMidRgb24, 1.f), false);
        draw (highL, highR, y2k::palette::rgb24ToColour (bandHighRgb24, 1.f), true);
        return;
    }
    std::array<juce::Colour, y2k::palette::kRadialLutSize> inks;
    y2k::palette::buildRadialScatterLut (scatterColor, inks, 1.f);
    draw (oscL, oscR, y2k::palette::sampleRadialScatterLut (inks, .72f), true);
}

void PhaseModule::drawCompactCorrelation (juce::Graphics& g, juce::Rectangle<int> area) const
{
    // The regular dial needs space for the scale and needle. Keep a bipolar
    // readout available down to the two-row layout.
    if (area.isEmpty() || ! useCompactDial (area)) return;
    auto cell = area.reduced (2);
    if (cell.isEmpty()) return;
    const auto colour = y2k::exclusive::pigment (smoothedCorr < 0 ? PinkXP::accent2 : PinkXP::pink600, 4.5f);
    if (cell.getHeight() >= 23)
    {
        const auto rail = compactRail (area);
        cell.removeFromBottom (7);
        if (! rail.isEmpty())
        {
            g.setColour (colour.withAlpha (.19f));
            g.fillRect (rail);
            const float centre = rail.getCentreX();
            const float x = centre + rail.getWidth() * .5f * juce::jlimit (-1.f, 1.f, smoothedCorr);
            g.setColour (colour);
            g.fillRect (juce::jmin (x,centre), rail.getY(), std::abs (x-centre), rail.getHeight());
            if (isThemeExclusive())
                y2k::exclusive::head (g, {x,rail.getCentreY()}, 3.5f, colour, 0.f);
            else
                g.fillRect (x - 1.f, rail.getY() - 1.f, 2.f, rail.getHeight() + 2.f);
        }
    }
    auto label = cell.getWidth() >= 76 && ! PinkXP::getSkinTokens().isChromaKey ? y2k::tr ("CORR") + "  " : juce::String();
    label += (smoothedCorr < 0.f ? "" : "+") + juce::String (smoothedCorr, 2);
    g.setColour (PinkXP::readableInkOn (phaseBackdropColour()));
    g.setFont (PinkXP::getFont (juce::jlimit (9.f, 16.f, cell.getHeight() * .70f), juce::Font::bold));
    g.drawFittedText (label, cell, juce::Justification::centred, 1);
}

void PhaseModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> content)
{
    const auto areas = computeAreas (content);

    if (PinkXP::isTransparentBackdrop())
    {
        // 透明模式：跳过静态层与不透明底色填充，保持底图纯 alpha=0，仅浮绘动态数据与读数
    }
    else if (PinkXP::isGreenScreenBackdrop())
    {
        // 绿幕：静态层（凹槽 / 网格 / 刻度）整层跳过，只铺纯绿并绘制动态数据图形与读数
        g.setColour (PinkXP::chromaKeyGreen());
        g.fillRect (content);
    }
    else
    {
        // 静态层已完整绘制底衬、四个凹槽框、Gonio 网格与轴标签、Dial 弧轨与刻度、
        // WIDTH/BAL 标签及平衡中线 —— 下方四个动态绘制函数不再重复 drawSunken。
        rebuildStaticLayerIfNeeded (content);
        drawStaticLayer (g, content);
    }

    if (isThemeExclusive() && ! areas.gonio.isEmpty())
    {
        y2k::exclusive::cpu (g, areas.gonio, [&] (auto& mesh) { buildExclusiveGonio (mesh, areas.gonio); });
    }
    else drawGonio (g,areas.gonio);
    drawCorrDial  (g, areas.dial);
    drawCompactCorrelation (g, areas.dial);
    drawWidthBar  (g, areas.width);
    drawBalanceBar(g, areas.balance);

    if (isThemeExclusive())
        y2k::exclusive::cpu (g, content, [&] (auto& mesh) {
            addPhaseMarkers (mesh, areas.dial, areas.width, areas.balance, smoothedCorr, smoothedWidth, smoothedBalance);
        });
    PinkXP::Craft::drawCanvasFinishOverlay (g, content);
}

// ----------------------------------------------------------
// buildGlSnapshot —— GL 顶点流（SkinCraft 令牌驱动）
//   全部几何（凹槽/菱形/十字/弧形轨/刻度/单元条）+ 动态（点云/指针/亮块）
//   由 GL 绘制；文字由 paintGlOverlay 画在组件缓存。顶点为模块本地坐标。
// ----------------------------------------------------------
void PhaseModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;   // v2.9.5：浮动态跳过

    const auto content = getContentBounds();
    if (content.getWidth() <= 8 || content.getHeight() <= 8)
        return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool chromaKey   = tokens.isChromaKey;
    const bool greenScreen = PinkXP::isGreenScreenBackdrop();
    const bool transparent = PinkXP::isTransparentBackdrop();

    // 子区域（与 layoutContent 相同划分）
    const auto areas = computeAreas (content);
    const auto areaGonio = areas.gonio;
    const auto areaDial = areas.dial;
    const auto areaWidth = areas.width;
    const auto areaBalance = areas.balance;

    auto snap = beginGlSnapshot();
    snap->renderToLogical = true;
    snap->logicalW        = content.getWidth();
    snap->logicalH        = content.getHeight();
    snap->canvasLocal     = content;
    snap->fxRect          = content;
    snap->snapToPixels    = false;

    // 预估本帧顶点容量并一次性 reserve，消除 Neon Cyber（3× appendDisc/点）下每帧 10+ 次扩容拷贝
    {
        size_t estFloats = 16384u;
        if (! areaGonio.isEmpty())
        {
            const auto inner = areaGonio.reduced (6);
            const int N = juce::jmin (oscL.size(), oscR.size());
            if (inner.getWidth() > 4 && inner.getHeight() > 4 && N > 1)
            {
                const int targetPoints = juce::jmax (96, inner.getWidth() * 2);
                const int stride = juce::jmax (1, N / targetPoints);
                const size_t numPts = (size_t) ((N + stride - 1) / stride);
                const bool isNeon  = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
                const bool isGlass = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
                const bool isCrt   = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
                size_t floatsPerPt = 36u;
                if (gonioStyle == GonioStyle::trace)
                {
                    floatsPerPt = (tokens.strokeGlowPass || isGlass) ? 108u : 72u;
                }
                else if (tokens.pixelSnapped)
                {
                    floatsPerPt = isCrt ? 108u : 36u;
                }
                else
                {
                    const size_t discFloats = (gonioSize >= 2.5f) ? 144u : ((gonioSize >= 1.5f) ? 108u : 36u);
                    const size_t haloFloats = (isNeon || isGlass) ? 144u : 0u;
                    const size_t pinFloats  = (gonioSize >= 2.0f) ? 108u : 0u;
                    floatsPerPt = discFloats + haloFloats + pinFloats;
                }
                estFloats += numPts * floatsPerPt;
            }
        }
        snap->vertices.reserve (estFloats);
    }

    // 静态外画布凹槽 + 分割线 + Goniometer 菱形网格（缓存复用，避免每帧重复构造背景与菱形线框）
    const auto curAppGen = PinkXP::getAppearanceGeneration();
    const uint8_t curBgFlags = (uint8_t) ((showGonioGrid ? 1u : 0u)
                                        | (chromaKey ? 2u : 0u)
                                        | (greenScreen ? 4u : 0u)
                                        | (transparent ? 8u : 0u));
    if (glStaticBgContent_ != content
        || glStaticBgGonio_ != areaGonio
        || glStaticBgDial_ != areaDial
        || glStaticBgWidth_ != areaWidth
        || glStaticBgBal_ != areaBalance
        || glStaticBgAppGen_ != curAppGen
        || glStaticBgFlags_ != curBgFlags)
    {
        glStaticBgVerts_.clear();
        glStaticBgVerts_.reserve (2048u);

        appendWellFrame (glStaticBgVerts_, content, PinkXP::content);

        if (! chromaKey)
        {
            const auto sepCol = PinkXP::skinHairlineOn (PinkXP::content, 0.42f);
            drawPhaseDividers (areaGonio, areaDial, areaWidth, areaBalance,
                               [&] (float x1, float y1, float x2, float y2)
                               { appendGridLine (glStaticBgVerts_, x1, y1, x2, y2, false, sepCol); });
        }

        if (! areaGonio.isEmpty() && ! chromaKey && showGonioGrid)
        {
            const auto inner = areaGonio.reduced (6);
            if (inner.getWidth() > 4 && inner.getHeight() > 4)
            {
                const float cx = (float) inner.getCentreX();
                const float cy = (float) inner.getCentreY();
                const float R  = (float) juce::jmin (inner.getWidth(), inner.getHeight()) * 0.48f;
                const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
                const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
                const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
                const bool darkBg   = PinkXP::content.getPerceivedBrightness() < 0.5f;
                const auto diamondC = isChrome
                                          ? PinkXP::pink400.interpolatedWith (PinkXP::hl, darkBg ? 0.32f : 0.22f)
                                          : isCrt
                                                ? PinkXP::sel.interpolatedWith (PinkXP::pink400, 0.45f)
                                                : PinkXP::pink400;
                appendGridLine (glStaticBgVerts_, cx, cy - R, cx + R, cy, true, diamondC);
                appendGridLine (glStaticBgVerts_, cx + R, cy, cx, cy + R, true, diamondC);
                appendGridLine (glStaticBgVerts_, cx, cy + R, cx - R, cy, true, diamondC);
                appendGridLine (glStaticBgVerts_, cx - R, cy, cx, cy - R, true, diamondC);

                appendGridLine (glStaticBgVerts_, cx - R, cy, cx + R, cy, true, diamondC);
                appendGridLine (glStaticBgVerts_, cx, cy - R, cx, cy + R, true, diamondC);

                appendGridLine (glStaticBgVerts_, cx - R, cy - R, cx, cy, false, PinkXP::pink300);
                appendGridLine (glStaticBgVerts_, cx + R, cy - R, cx, cy, false, PinkXP::pink300);

                if (PinkXP::Millennium::Scale::enabled())
                    PinkXP::Millennium::Scale::diamond (glStaticBgVerts_, cx, cy, R);
                else if (isChrome)
                {
                    const auto etchTickC = PinkXP::hl.interpolatedWith (PinkXP::ink, darkBg ? 0.30f : 0.45f)
                                               .withAlpha (darkBg ? 0.34f : 0.28f);
                    const float halfR = R * 0.5f;
                    appendLineSegment (glStaticBgVerts_, cx - 2.5f, cy - halfR, cx + 2.5f, cy - halfR, 0.45f, etchTickC);
                    appendLineSegment (glStaticBgVerts_, cx - 2.5f, cy + halfR, cx + 2.5f, cy + halfR, 0.45f, etchTickC);
                    appendLineSegment (glStaticBgVerts_, cx - halfR, cy - 2.5f, cx - halfR, cy + 2.5f, 0.45f, etchTickC);
                    appendLineSegment (glStaticBgVerts_, cx + halfR, cy - 2.5f, cx + halfR, cy + 2.5f, 0.45f, etchTickC);
                }
                else if (isCrt)
                {
                    const auto crtTickC = PinkXP::sel.interpolatedWith (PinkXP::pink400, 0.40f).withAlpha (0.48f);
                    const float fracs[3] = { 0.25f, 0.50f, 0.75f };
                    for (int fi = 0; fi < 3; ++fi)
                    {
                        const float d = R * fracs[fi];
                        const float halfLen = (fi == 1) ? 3.5f : 2.0f;
                        appendLineSegment (glStaticBgVerts_, cx - halfLen, cy - d, cx + halfLen, cy - d, 0.42f, crtTickC);
                        appendLineSegment (glStaticBgVerts_, cx - halfLen, cy + d, cx + halfLen, cy + d, 0.42f, crtTickC);
                        appendLineSegment (glStaticBgVerts_, cx - d, cy - halfLen, cx - d, cy + halfLen, 0.42f, crtTickC);
                        appendLineSegment (glStaticBgVerts_, cx + d, cy - halfLen, cx + d, cy + halfLen, 0.42f, crtTickC);
                    }
                }
                else if (isNeon)
                {
                    const auto vGlow = PinkXP::sel.withAlpha (0.34f);
                    const auto vCore = PinkXP::sel.interpolatedWith (juce::Colours::white, 0.45f).withAlpha (0.85f);
                    const juce::Point<float> corners[4] = { { cx, cy - R }, { cx + R, cy }, { cx, cy + R }, { cx - R, cy } };
                    for (const auto& pt : corners)
                    {
                        appendDisc (glStaticBgVerts_, pt.x, pt.y, 2.4f, vGlow, 8);
                        appendDisc (glStaticBgVerts_, pt.x, pt.y, 1.0f, vCore, 6);
                    }
                }
            }
        }

        glStaticBgContent_ = content;
        glStaticBgGonio_   = areaGonio;
        glStaticBgDial_    = areaDial;
        glStaticBgWidth_   = areaWidth;
        glStaticBgBal_     = areaBalance;
        glStaticBgAppGen_  = curAppGen;
        glStaticBgFlags_   = curBgFlags;
    }
    snap->vertices.insert (snap->vertices.end(), glStaticBgVerts_.begin(), glStaticBgVerts_.end());

    // ---- Goniometer ----
    if (isThemeExclusive() && !areaGonio.isEmpty())
    {
        buildExclusiveGonio (snap->vertices, areaGonio);
    }
    else if (! areaGonio.isEmpty())
    {
        auto inner = areaGonio.reduced (6);
        if (inner.getWidth() > 4 && inner.getHeight() > 4)
        {
            const float cx = (float) inner.getCentreX();
            const float cy = (float) inner.getCentreY();
            const float R  = (float) juce::jmin (inner.getWidth(), inner.getHeight()) * 0.48f;

            // 样本点云：L/R → M/S（受 gonioGain 与 gonioSize 控制）
            const int N = juce::jmin (oscL.size(), oscR.size());
            if (N > 1)
            {
                const int targetPoints = juce::jmax (96, inner.getWidth() * 2);
                const int stride = juce::jmax (1, N / targetPoints);
                const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);
                const auto solidC = y2k::palette::meterPrimaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.5f);
                const float denom = (float) juce::jmax (1, N - 1);
                const auto innerF = inner.toFloat().expanded (1.0f);
                const float scaledR = R * gonioGain;
                const float hs = juce::jmax (0.5f, gonioSize * 0.5f);
                const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
                const bool isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
                const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
                const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);

                const bool useBand   = gonioBandActive() && (int) lowL.size() == N;
                const bool useRadial = (! useBand) && gonioGradientActive();

                std::array<juce::Colour, y2k::palette::kRadialLutSize> radialLut;
                if (useRadial)
                    y2k::palette::buildRadialScatterLut (scatterColor, radialLut, 1.0f);

                if (gonioStyle == GonioStyle::trace)
                {
                    const float lineHalf = juce::jmax (0.4f, gonioSize * 0.35f * tokens.strokeWidthScale);
                    const bool glowTrace = tokens.strokeGlowPass && ! greenScreen && tokens.strokeGlowAlpha > 0.0f;
                    const float glowHalf = lineHalf * juce::jmax (1.25f, tokens.strokeGlowWidthMul);
                    const bool glassSoft = isGlass && ! greenScreen;
                    const bool coreSheen = (isChrome || isNeon || isCrt) && ! greenScreen;
                    const float sheenMix = isNeon ? 0.52f : 0.44f;
                    const float sheenMul = isNeon ? 0.72f : (isCrt ? 0.62f : 0.52f);

                    std::array<juce::Colour, y2k::palette::kRadialLutSize> sheenLut;
                    if (useRadial && coreSheen)
                    {
                        for (int k = 0; k < y2k::palette::kRadialLutSize; ++k)
                            sheenLut[(size_t) k] = PinkXP::Craft::adaptiveNeonCore (radialLut[(size_t) k], sheenMix);
                    }

                    auto emitTrace = [&] (const float* srcL, const float* srcR,
                                          juce::Colour baseCol, bool radialTint, int traceStride)
                    {
                        float lastX = 0.0f, lastY = 0.0f;
                        bool haveLast = false;
                        const auto baseSheen = coreSheen ? PinkXP::Craft::adaptiveNeonCore (baseCol, sheenMix) : baseCol;

                        for (int i = 0; i < N; i += traceStride)
                        {
                            const float L = srcL[i];
                            const float Rs = srcR[i];
                            if (! std::isfinite (L) || ! std::isfinite (Rs)) { haveLast = false; continue; }
                            const float Lc = juce::jlimit (-1.0f, 1.0f, L);
                            const float Rc = juce::jlimit (-1.0f, 1.0f, Rs);
                            const float px = cx + (Lc - Rc) * 0.7071067f * scaledR;
                            const float py = cy - (Lc + Rc) * 0.7071067f * scaledR;
                            if (! innerF.contains (px, py)) { haveLast = false; continue; }
                            if (haveLast)
                            {
                                juce::Colour segC = baseCol;
                                juce::Colour shC  = baseSheen;
                                if (radialTint)
                                {
                                    const float mx = 0.5f * (lastX + px) - cx;
                                    const float my = 0.5f * (lastY + py) - cy;
                                    const float normR = (R > 1.0e-3f) ? juce::jlimit (0.0f, 1.0f, std::hypot (mx, my) / R) : 0.0f;
                                    const int lutIdx  = juce::jlimit (0, y2k::palette::kRadialLutSize - 1,
                                                                      juce::roundToInt (normR * (float) (y2k::palette::kRadialLutSize - 1)));
                                    segC = radialLut[(size_t) lutIdx];
                                    if (coreSheen) shC = sheenLut[(size_t) lutIdx];
                                }
                                const float frac = (float) i / denom;
                                const float a = greenScreen ? (0.55f + 0.45f * frac)
                                              : transparent ? (0.35f + 0.65f * frac)
                                                            : (0.20f + 0.60f * frac);
                                if (glowTrace)
                                    appendLineSegment (snap->vertices, lastX, lastY, px, py, glowHalf,
                                                       segC.withAlpha (a * tokens.strokeGlowAlpha));
                                else if (glassSoft)
                                    appendLineSegment (snap->vertices, lastX, lastY, px, py, lineHalf * 1.65f,
                                                       segC.withAlpha (a * 0.16f));
                                appendLineSegment (snap->vertices, lastX, lastY, px, py, lineHalf, segC.withAlpha (a));
                                if (coreSheen)
                                    appendLineSegment (snap->vertices, lastX, lastY, px, py,
                                                       juce::jmax (0.28f, lineHalf * 0.36f),
                                                       shC.withAlpha (a * sheenMul));
                            }
                            lastX = px; lastY = py; haveLast = true;
                        }
                    };

                    if (useBand)
                    {
                        const int bandStride = juce::jmax (stride, N / juce::jmax (64, targetPoints / 2));
                        emitTrace (lowL.data(),  lowR.data(),  y2k::palette::rgb24ToColour (bandLowRgb24,  1.0f), false, bandStride);
                        emitTrace (midL.data(),  midR.data(),  y2k::palette::rgb24ToColour (bandMidRgb24,  1.0f), false, bandStride);
                        emitTrace (highL.data(), highR.data(), y2k::palette::rgb24ToColour (bandHighRgb24, 1.0f), false, bandStride);
                    }
                    else
                    {
                        emitTrace (oscL.getRawDataPointer(), oscR.getRawDataPointer(), solidC, useRadial, stride);
                    }
                }
                else
                {
                    const bool pixelDots = tokens.pixelSnapped;
                    const bool crtHalo   = isCrt && ! greenScreen && tokens.glowIntensity > 0.0f;
                    const bool neonHalo  = isNeon && ! greenScreen && tokens.glowIntensity > 0.0f;
                    const bool glassDot  = isGlass && ! greenScreen;
                    const bool chromePin = isChrome && ! greenScreen && gonioSize >= 2.0f;
                    const float snapSize = juce::jmax (1.0f, std::round (gonioSize));
                    const int discSegs   = (gonioSize >= 2.5f) ? 8 : 6;
                    const float pinR     = juce::jmax (0.42f, hs * 0.42f);
                    const float pinOff   = hs * 0.18f;
                    const bool needPin   = (crtHalo && snapSize >= 2.0f) || chromePin || (neonHalo && gonioSize >= 2.0f);

                    std::array<juce::Colour, y2k::palette::kRadialLutSize> pinLut;
                    if (useRadial && needPin)
                    {
                        for (int k = 0; k < y2k::palette::kRadialLutSize; ++k)
                            pinLut[(size_t) k] = PinkXP::Craft::adaptiveNeonCore (radialLut[(size_t) k], 0.58f);
                    }

                    auto emitDotCloud = [&] (const float* srcL, const float* srcR,
                                             juce::Colour baseCol, bool radialTint, int cloudStride)
                    {
                        const auto basePinCol = needPin ? PinkXP::Craft::adaptiveNeonCore (baseCol, 0.58f) : baseCol;
                        for (int i = 0; i < N; i += cloudStride)
                        {
                            const float L = srcL[i];
                            const float Rs = srcR[i];
                            if (! std::isfinite (L) || ! std::isfinite (Rs)) continue;
                            const float Lc = juce::jlimit (-1.0f, 1.0f, L);
                            const float Rc = juce::jlimit (-1.0f, 1.0f, Rs);
                            const float M = (Lc + Rc) * 0.7071067f;
                            const float S = (Lc - Rc) * 0.7071067f;
                            const float px = cx + S * scaledR;
                            const float py = cy - M * scaledR;
                            if (! innerF.contains (px, py)) continue;

                            juce::Colour dotC = baseCol;
                            juce::Colour pinC = basePinCol;
                            if (radialTint)
                            {
                                const float dist  = std::hypot (px - cx, py - cy);
                                const float normR = (R > 1.0e-3f) ? juce::jlimit (0.0f, 1.0f, dist / R) : 0.0f;
                                const int lutIdx  = juce::jlimit (0, y2k::palette::kRadialLutSize - 1,
                                                                  juce::roundToInt (normR * (float) (y2k::palette::kRadialLutSize - 1)));
                                dotC = radialLut[(size_t) lutIdx];
                                if (needPin)
                                    pinC = pinLut[(size_t) lutIdx];
                            }

                            const float frac = (float) i / denom;
                            const float a = greenScreen ? 1.0f
                                          : transparent ? (0.35f + 0.65f * frac)
                                                        : (0.20f + 0.60f * frac);

                            if (pixelDots)
                            {
                                const float qx = std::floor (px - hs);
                                const float qy = std::floor (py - hs);
                                if (crtHalo)
                                    appendQuad (snap->vertices, { qx - 1.0f, qy - 1.0f, snapSize + 2.0f, snapSize + 2.0f },
                                                dotC.withAlpha (a * 0.26f * tokens.glowIntensity));
                                appendQuad (snap->vertices, { qx, qy, snapSize, snapSize }, dotC.withAlpha (a));
                                if (crtHalo && snapSize >= 2.0f)
                                    appendQuad (snap->vertices,
                                                { qx + snapSize * 0.25f, qy + snapSize * 0.25f,
                                                  juce::jmax (1.0f, snapSize * 0.5f), juce::jmax (1.0f, snapSize * 0.5f) },
                                                pinC.withAlpha (a * 0.55f));
                            }
                            else
                            {
                                if (neonHalo)
                                    appendDisc (snap->vertices, px, py, hs * 2.1f + 0.9f,
                                                dotC.withAlpha (a * 0.26f * tokens.glowIntensity), 8);
                                else if (glassDot)
                                    appendDisc (snap->vertices, px, py, hs * 1.45f + 0.4f,
                                                dotC.withAlpha (a * 0.16f), 8);
                                if (gonioSize >= 1.5f)
                                    appendDisc (snap->vertices, px, py, hs, dotC.withAlpha (a), discSegs);
                                else
                                    appendQuad (snap->vertices, { px - hs, py - hs, gonioSize, gonioSize }, dotC.withAlpha (a));
                                if (chromePin || (glassDot && gonioSize >= 2.0f))
                                    appendDisc (snap->vertices, px - pinOff, py - pinOff, pinR,
                                                (glassDot ? juce::Colours::white : pinC).withAlpha (a * (glassDot ? 0.62f : 0.78f)), 6);
                                else if (neonHalo && gonioSize >= 2.0f)
                                    appendDisc (snap->vertices, px, py, pinR, pinC.withAlpha (a * 0.75f), 6);
                            }
                        }
                    };

                    if (useBand)
                    {
                        const int bandStride = juce::jmax (1, N / juce::jmax (64, inner.getWidth()));
                        emitDotCloud (lowL.data(),  lowR.data(),  y2k::palette::rgb24ToColour (bandLowRgb24,  1.0f), false, bandStride);
                        emitDotCloud (midL.data(),  midR.data(),  y2k::palette::rgb24ToColour (bandMidRgb24,  1.0f), false, bandStride);
                        emitDotCloud (highL.data(), highR.data(), y2k::palette::rgb24ToColour (bandHighRgb24, 1.0f), false, bandStride);
                    }
                    else
                    {
                        emitDotCloud (oscL.getRawDataPointer(), oscR.getRawDataPointer(), solidC, useRadial, stride);
                    }
                }
            }
        }
    }

    // ---- Correlation Dial ----
    if (! useCompactDial (areaDial))
    {
        auto inner = areaDial.reduced (6);
        if (inner.getWidth() > 8 && inner.getHeight() > 8)
        {
            const float cx = (float) inner.getCentreX();
            const float cy = (float) inner.getBottom();
            const float R = juce::jmin ((float) inner.getWidth() * 0.46f,
                                        (float) inner.getHeight() - (float) kDialReadoutReserve);
            if (R >= 10.0f)
            {
                constexpr float kPi = juce::MathConstants<float>::pi;

                auto thetaFor = [] (float corr) -> float
                {
                    const float t = juce::jlimit (-1.0f, 1.0f, corr) * 0.5f + 0.5f;
                    return t * juce::MathConstants<float>::pi;
                };
                auto pointAt = [&] (float theta, float r) -> juce::Point<float>
                {
                    return { cx - std::cos (theta) * r, cy - std::sin (theta) * r };
                };

                const float markVals[5] = { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f };

                // 弧形轨 + 刻度（全风格平滑反走样弧线，绝不制造锯齿阶梯；绿幕隐藏静态刻度）
                const bool isChrome = (tokens.dialFinish == PinkXP::DialFinish::brushedMetal);
                const bool isModern = (tokens.dialFinish == PinkXP::DialFinish::studioSmooth);
                const bool isGlass  = (tokens.dialFinish == PinkXP::DialFinish::glassDome);
                const bool isNeon   = (tokens.dialFinish == PinkXP::DialFinish::neonRings);
                const bool isCrt    = (tokens.dialFinish == PinkXP::DialFinish::crtVector);
                const bool isPixel  = (tokens.dialFinish == PinkXP::DialFinish::pixelHardware);
                const bool darkBg   = PinkXP::content.getPerceivedBrightness() < 0.5f;
                const bool hasSec   = PinkXP::Craft::hasDistinctAccent2();
                const auto secArc   = PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::sel, 2.3f);

                if (! chromaKey)
                {
                    constexpr int arcSegs = 64;

                    if (isChrome)
                    {
                        // Millennium Chrome：CNC 拉丝金属内凹弧槽（外暗切边 + 拉丝凹槽 + 镜面外/内反光唇）
                        const auto outerCut = PinkXP::dark.withAlpha (darkBg ? 0.54f : 0.26f);
                        const auto grooveC  = PinkXP::content.interpolatedWith (PinkXP::dark, darkBg ? 0.34f : 0.14f)
                                                  .interpolatedWith (PinkXP::shdw, 0.38f)
                                                  .withAlpha (darkBg ? 0.72f : 0.44f);
                        const auto negArcC  = (hasSec ? secArc : PinkXP::sel).interpolatedWith (juce::Colours::white, 0.14f).withAlpha (0.74f);
                        const auto posArcC  = PinkXP::hl.interpolatedWith (PinkXP::pink300, 0.42f)
                                                  .withAlpha (darkBg ? 0.78f : 0.68f);
                        const auto outerRim = juce::Colours::white.withAlpha (darkBg ? 0.28f : 0.42f);
                        const auto innerLip = PinkXP::hl.withAlpha (darkBg ? 0.16f : 0.26f);

                        for (int s = 0; s < arcSegs; ++s)
                        {
                            const float th0 = kPi * (float) s / (float) arcSegs;
                            const float th1 = kPi * (float) (s + 1) / (float) arcSegs;
                            const float c0 = std::cos (th0), s0 = std::sin (th0);
                            const float c1 = std::cos (th1), s1 = std::sin (th1);

                            appendLineSegment (snap->vertices, cx - c0 * (R + 2.6f), cy - s0 * (R + 2.6f),
                                               cx - c1 * (R + 2.6f), cy - s1 * (R + 2.6f), 0.55f, outerCut);
                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 2.8f, grooveC);
                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 0.85f,
                                               (s < arcSegs / 2) ? negArcC : posArcC);
                            appendLineSegment (snap->vertices, cx - c0 * (R + 1.8f), cy - s0 * (R + 1.8f),
                                               cx - c1 * (R + 1.8f), cy - s1 * (R + 1.8f), 0.45f, outerRim);
                            appendLineSegment (snap->vertices, cx - c0 * (R - 2.3f), cy - s0 * (R - 2.3f),
                                               cx - c1 * (R - 2.3f), cy - s1 * (R - 2.3f), 0.40f, innerLip);
                        }

                        // 精雕金属主刻度（-1/-0.5/0/+0.5/+1）+ 4 道细次刻度（-0.75/-0.25/+0.25/+0.75）
                        const auto majorTickC = PinkXP::ink.interpolatedWith (PinkXP::hl, darkBg ? 0.36f : 0.16f).withAlpha (0.76f);
                        const auto majorGlint = juce::Colours::white.withAlpha (darkBg ? 0.20f : 0.34f);
                        const auto minorTickC = PinkXP::ink.withAlpha (darkBg ? 0.32f : 0.28f);
                        const float minorVals[4] = { -0.75f, -0.25f, 0.25f, 0.75f };
                        for (float mv : minorVals)
                        {
                            const float th = thetaFor (mv);
                            const auto p1 = pointAt (th, R - 2.4f);
                            const auto p2 = pointAt (th, R + 0.7f);
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, 0.40f, minorTickC);
                        }
                        for (float v : markVals)
                        {
                            const float th = thetaFor (v);
                            const auto p1 = pointAt (th, R - 4.2f);
                            const auto p2 = pointAt (th, R + 1.6f);
                            appendLineSegment (snap->vertices, p1.x + 0.55f, p1.y + 0.55f,
                                               p2.x + 0.55f, p2.y + 0.55f, 0.38f, majorGlint);
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, 0.62f, majorTickC);
                        }
                    }
                    else if (isGlass)
                    {
                        // Match the software renderer: confine the reflection to the edge.
                        const auto domeBox = areaDial.reduced (2).toFloat();
                        const float domeH1 = juce::jmin (6.f, domeBox.getHeight() * .075f) * .5f;
                        const float domeH2 = domeH1;
                        const float domeA  = darkBg ? 0.075f : 0.16f;
                        appendQuad (snap->vertices, { domeBox.getX(), domeBox.getY(), domeBox.getWidth(), domeH1 },
                                    juce::Colours::white.withAlpha (domeA));
                        appendQuad (snap->vertices, { domeBox.getX(), domeBox.getY() + domeH1, domeBox.getWidth(), domeH2 },
                                    juce::Colours::white.withAlpha (domeA * 0.42f));

                        const auto frostWide = PinkXP::hl.interpolatedWith (PinkXP::pink300, 0.45f)
                                                   .withAlpha (darkBg ? 0.28f : 0.36f);
                        const auto negGlass  = (hasSec ? secArc : PinkXP::sel).withAlpha (hasSec ? 0.72f : 0.62f);
                        const auto posGlass  = PinkXP::pink300.interpolatedWith (juce::Colours::white, 0.30f).withAlpha (0.75f);
                        const auto outerRim  = juce::Colours::white.withAlpha (darkBg ? 0.26f : 0.42f);
                        const auto innerRim  = juce::Colours::white.withAlpha (darkBg ? 0.10f : 0.20f);

                        for (int s = 0; s < arcSegs; ++s)
                        {
                            const float th0 = kPi * (float) s / (float) arcSegs;
                            const float th1 = kPi * (float) (s + 1) / (float) arcSegs;
                            const float c0 = std::cos (th0), s0 = std::sin (th0);
                            const float c1 = std::cos (th1), s1 = std::sin (th1);

                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 3.0f, frostWide);
                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 0.90f,
                                               (s < arcSegs / 2) ? negGlass : posGlass);
                            appendLineSegment (snap->vertices, cx - c0 * (R + 1.8f), cy - s0 * (R + 1.8f),
                                               cx - c1 * (R + 1.8f), cy - s1 * (R + 1.8f), 0.45f, outerRim);
                            appendLineSegment (snap->vertices, cx - c0 * (R - 2.2f), cy - s0 * (R - 2.2f),
                                               cx - c1 * (R - 2.2f), cy - s1 * (R - 2.2f), 0.38f, innerRim);
                        }

                        const auto markC = PinkXP::ink.withAlpha (0.55f);
                        for (float v : markVals)
                        {
                            const float th = thetaFor (v);
                            const auto p1 = pointAt (th, R - 3.4f);
                            const auto p2 = pointAt (th, R + 1.2f);
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, 0.52f, markC);
                        }
                    }
                    else if (isNeon)
                    {
                        // Neon Cyber：双层发光霓虹弧轨 + 内层科技参考虚弧 + 发光径向刻度
                        const auto auraCol   = PinkXP::sel.withAlpha (0.22f);
                        const auto negTube   = PinkXP::sel.withAlpha (0.68f);
                        const auto posTube   = (hasSec ? secArc : PinkXP::accent2).interpolatedWith (PinkXP::pink300, hasSec ? 0.25f : 0.40f).withAlpha (0.68f);
                        const auto hotCore   = PinkXP::pink200.interpolatedWith (juce::Colours::white, 0.55f).withAlpha (0.92f);
                        const auto innerGuide = PinkXP::sel.withAlpha (0.22f);
                        const float rIn = R * 0.72f;

                        for (int s = 0; s < arcSegs; ++s)
                        {
                            const float th0 = kPi * (float) s / (float) arcSegs;
                            const float th1 = kPi * (float) (s + 1) / (float) arcSegs;
                            const float c0 = std::cos (th0), s0 = std::sin (th0);
                            const float c1 = std::cos (th1), s1 = std::sin (th1);

                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 4.2f, auraCol);
                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 1.85f,
                                               (s < arcSegs / 2) ? negTube : posTube);
                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 0.65f, hotCore);
                            if ((s & 1) == 0 && rIn >= 8.0f)
                                appendLineSegment (snap->vertices, cx - c0 * rIn, cy - s0 * rIn,
                                                   cx - c1 * rIn, cy - s1 * rIn, 0.40f, innerGuide);
                        }

                        const float minorVals[4] = { -0.75f, -0.25f, 0.25f, 0.75f };
                        const auto minorC = PinkXP::sel.withAlpha (0.45f);
                        for (float mv : minorVals)
                        {
                            const float th = thetaFor (mv);
                            const auto p1 = pointAt (th, R - 2.6f);
                            const auto p2 = pointAt (th, R + 0.8f);
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, 0.42f, minorC);
                        }
                        const auto tickGlow = PinkXP::sel.withAlpha (0.28f);
                        const auto tickCore = PinkXP::sel.interpolatedWith (juce::Colours::white, 0.45f).withAlpha (0.92f);
                        for (float v : markVals)
                        {
                            const float th = thetaFor (v);
                            const auto p1 = pointAt (th, R - 4.0f);
                            const auto p2 = pointAt (th, R + 1.6f);
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, 1.4f, tickGlow);
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, 0.55f, tickCore);
                        }
                    }
                    else if (isCrt)
                    {
                        // CRT Terminal：Tektronix 平滑磷光矢量弧 + 内参考弧 + 9 档精密矢量刻度
                        const auto glowC  = PinkXP::sel.withAlpha (0.22f * juce::jmax (0.4f, tokens.glowIntensity));
                        const auto coreC  = PinkXP::sel.interpolatedWith (PinkXP::pink300, 0.45f).withAlpha (0.90f);
                        const auto innerC = PinkXP::sel.withAlpha (0.24f);
                        const float rSub  = juce::jmax (6.0f, R - 4.5f);

                        for (int s = 0; s < arcSegs; ++s)
                        {
                            const float th0 = kPi * (float) s / (float) arcSegs;
                            const float th1 = kPi * (float) (s + 1) / (float) arcSegs;
                            const float c0 = std::cos (th0), s0 = std::sin (th0);
                            const float c1 = std::cos (th1), s1 = std::sin (th1);

                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 2.6f, glowC);
                            appendLineSegment (snap->vertices, cx - c0 * R, cy - s0 * R,
                                               cx - c1 * R, cy - s1 * R, 0.75f, coreC);
                            if (R >= 16.0f)
                                appendLineSegment (snap->vertices, cx - c0 * rSub, cy - s0 * rSub,
                                                   cx - c1 * rSub, cy - s1 * rSub, 0.38f, innerC);
                        }

                        const float minorVals[4] = { -0.75f, -0.25f, 0.25f, 0.75f };
                        const auto minorC = PinkXP::sel.withAlpha (0.48f);
                        for (float mv : minorVals)
                        {
                            const float th = thetaFor (mv);
                            const auto p1 = pointAt (th, R - 3.0f);
                            const auto p2 = pointAt (th, R + 0.5f);
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, 0.38f, minorC);
                        }
                        const auto majorC = PinkXP::sel.withAlpha (0.88f);
                        for (float v : markVals)
                        {
                            const float th = thetaFor (v);
                            const auto p1 = pointAt (th, R - 5.0f);
                            const auto p2 = pointAt (th, R + 1.5f);
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, 0.55f, majorC);
                        }
                    }
                    else
                    {
                        const auto trackWide = isModern ? PinkXP::pink300.withAlpha (0.24f)
                                                        : PinkXP::pink300.withAlpha (0.45f);
                        const auto trackThin = isModern ? PinkXP::pink400.withAlpha (0.58f)
                                                        : PinkXP::pink200;
                        const float wideHalf = isModern ? 1.8f : 2.8f;
                        const float thinHalf = isModern ? 0.65f : 0.95f;

                        for (int s = 0; s < arcSegs; ++s)
                        {
                            const float th0 = kPi * (float) s / (float) arcSegs;
                            const float th1 = kPi * (float) (s + 1) / (float) arcSegs;
                            const float x0 = cx - std::cos (th0) * R, y0 = cy - std::sin (th0) * R;
                            const float x1 = cx - std::cos (th1) * R, y1 = cy - std::sin (th1) * R;
                            appendLineSegment (snap->vertices, x0, y0, x1, y1, wideHalf, trackWide);
                            const auto segCore = (s < arcSegs / 2 && (isModern || hasSec))
                                                     ? (hasSec ? secArc.withAlpha (isModern ? 0.68f : 0.80f)
                                                               : PinkXP::sel.withAlpha (0.46f))
                                                     : trackThin;
                            appendLineSegment (snap->vertices, x0, y0, x1, y1, thinHalf, segCore);
                        }

                        const auto markC = isModern ? PinkXP::ink.withAlpha (0.38f) : PinkXP::pink400;
                        const float tickHalf = isModern ? 0.48f : 0.60f;
                        for (float v : markVals)
                        {
                            const float th = thetaFor (v);
                            const auto p1 = pointAt (th, R - (isModern ? 3.2f : 3.5f));
                            const auto p2 = pointAt (th, R + (isModern ? 1.0f : 1.2f));
                            appendLineSegment (snap->vertices, p1.x, p1.y, p2.x, p2.y, tickHalf, markC);
                        }
                    }
                }

                // 指针与轴心（全风格平滑反走样；按材质令牌区分阴影/辉光/CNC 金属/玻璃穹顶/霓虹/磷光）
                const float th = thetaFor (smoothedCorr);
                const auto tip = pointAt (th, R - 4.0f);
                const juce::Colour needleCol = (smoothedCorr < 0.0f)
                                                   ? PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::sel, 2.7f)
                                                   : PinkXP::pink600;

                if (tokens.needleGlow && ! greenScreen)
                {
                    if (isNeon)
                    {
                        appendTaperedNeedleGl (snap->vertices, cx, cy, tip.x, tip.y, 3.4f, 1.4f,
                                               needleCol.withAlpha (0.26f));
                        appendTaperedNeedleGl (snap->vertices, cx, cy, tip.x, tip.y, 2.0f, 0.85f,
                                               needleCol.withAlpha (0.42f));
                    }
                    else
                    {
                        appendTaperedNeedleGl (snap->vertices, cx, cy, tip.x, tip.y, 2.6f, 1.0f,
                                               needleCol.withAlpha (0.24f));
                    }
                }

                if (tokens.needleShadow && ! chromaKey)
                {
                    const float shOffX = isPixel ? 1.0f : (isChrome ? 1.3f : 1.2f);
                    const float shOffY = isPixel ? 1.0f : ((isChrome || isGlass) ? 1.8f : 1.6f);
                    const float shAlpha = isPixel ? 0.35f : (isModern ? 0.18f : (isGlass ? 0.20f : (isChrome ? 0.28f : 0.24f)));
                    appendTaperedNeedleGl (snap->vertices, cx + shOffX, cy + shOffY,
                                           tip.x + shOffX, tip.y + shOffY,
                                           isModern ? 1.55f : 1.75f, isChrome ? 0.48f : 0.55f,
                                           PinkXP::dark.withAlpha (shAlpha));
                }

                appendTaperedNeedleGl (snap->vertices, cx, cy, tip.x, tip.y,
                                       isModern ? 1.45f : (isChrome ? 1.65f : (isCrt ? 1.35f : 1.55f)),
                                       isChrome ? 0.42f : (isModern || isGlass ? 0.45f : 0.48f), needleCol);

                if ((isChrome || isGlass) && ! greenScreen)
                {
                    const auto sp0 = pointAt (th, 3.5f);
                    const auto sp1 = pointAt (th, juce::jmax (5.0f, R - 5.2f));
                    appendLineSegment (snap->vertices, sp0.x - 0.30f, sp0.y - 0.30f,
                                       sp1.x - 0.30f, sp1.y - 0.30f, 0.36f,
                                       needleCol.interpolatedWith (juce::Colours::white, isGlass ? 0.50f : 0.58f)
                                                .withAlpha (isGlass ? 0.55f : 0.78f));
                }
                else if ((isNeon || isCrt) && ! greenScreen)
                {
                    appendLineSegment (snap->vertices, cx, cy, tip.x, tip.y, 0.40f,
                                       PinkXP::Craft::adaptiveNeonCore (needleCol, isNeon ? 0.60f : 0.46f));
                }

                if (isChrome)
                {
                    // CNC 圆形拉丝铬合金轴帽：外深切圈 + 亮镀铬环 + 阳极金属芯 + 镜面轴销
                    appendDisc (snap->vertices, cx, cy, 4.4f, PinkXP::dark, 24);
                    appendDisc (snap->vertices, cx, cy, 3.4f,
                                PinkXP::hl.interpolatedWith (juce::Colours::white, darkBg ? 0.30f : 0.45f), 20);
                    appendDisc (snap->vertices, cx, cy, 2.25f,
                                PinkXP::shdw.interpolatedWith (PinkXP::pink500, 0.55f), 16);
                    const float pinOff = greenScreen ? 0.0f : -0.25f;
                    appendDisc (snap->vertices, cx + pinOff, cy + pinOff, 1.05f,
                                juce::Colours::white.interpolatedWith (PinkXP::hl, 0.32f), 12);
                }
                else if (isGlass)
                {
                    // Frosted Glass：晶莹水晶穹顶轴帽（半透明外圈 + 水晶球体 + 底部折光 + 左上球面高光）
                    appendDisc (snap->vertices, cx, cy, 4.4f,
                                PinkXP::dark.withAlpha (greenScreen ? 1.0f : (darkBg ? 0.48f : 0.30f)), 24);
                    appendDisc (snap->vertices, cx, cy, 3.6f,
                                PinkXP::pink500.interpolatedWith (PinkXP::hl, 0.25f), 20);
                    if (! greenScreen)
                    {
                        appendDisc (snap->vertices, cx + 0.35f, cy + 0.45f, 2.3f,
                                    PinkXP::pink200.withAlpha (0.55f), 16);
                        appendDisc (snap->vertices, cx - 0.95f, cy - 0.95f, 1.35f,
                                    juce::Colours::white.withAlpha (0.82f), 12);
                    }
                }
                else if (isNeon)
                {
                    // Neon Cyber：发光霓虹环轴心（外晕 + 深烟底 + 亮霓虹环 + 自适应中心点）
                    if (! greenScreen)
                        appendDisc (snap->vertices, cx, cy, 5.4f, PinkXP::sel.withAlpha (0.26f), 20);
                    appendDisc (snap->vertices, cx, cy, 4.0f, PinkXP::dark, 20);
                    appendDisc (snap->vertices, cx, cy, 3.2f, PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.25f), 18);
                    appendDisc (snap->vertices, cx, cy, 2.0f, PinkXP::dark, 16);
                    appendDisc (snap->vertices, cx, cy, 0.95f, PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.55f), 10);
                }
                else if (isCrt)
                {
                    // CRT Terminal：极简空心磷光矢量环轴心
                    if (! greenScreen)
                        appendDisc (snap->vertices, cx, cy, 4.6f, PinkXP::sel.withAlpha (0.20f), 20);
                    appendDisc (snap->vertices, cx, cy, 3.5f, PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.22f), 18);
                    appendDisc (snap->vertices, cx, cy, 2.2f, chromaKey ? PinkXP::dark : PinkXP::content, 16);
                    appendDisc (snap->vertices, cx, cy, 0.70f, PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.45f), 10);
                }
                else if (PinkXP::Millennium::Scale::enabled())
                {
                    appendDisc (snap->vertices, cx, cy, 3.8f, PinkXP::sel, 20);
                    PinkXP::Millennium::Scale::mark (snap->vertices, cx, cy, PinkXP::selInk);
                }
                else
                {
                    const float hubOuter = isModern ? 3.4f : 3.8f;
                    const float hubInner = isModern ? 2.0f : 2.3f;
                    appendDisc (snap->vertices, cx, cy, hubOuter, PinkXP::dark, 20);
                    appendDisc (snap->vertices, cx, cy, hubInner, PinkXP::pink500, 16);
                    if (! greenScreen)
                        appendDisc (snap->vertices, cx - 0.7f, cy - 0.7f, 0.75f,
                                    juce::Colours::white.withAlpha (isModern ? 0.55f : 0.68f), 10);
                }
            }
        }
    }

    // ---- Width bar ----
    if (! areaWidth.isEmpty())
    {
        auto barArea = layoutBarRow (areaWidth).barRect;
        appendWellFrame (snap->vertices, barArea, PinkXP::content.darker (0.05f));
        auto innerBar = barArea.reduced (2);
        const bool forceDualBars = (scatterColor == y2k::palette::PaletteId::dualAccent);
        const auto widthTopCol = y2k::palette::meterSecondaryOn (PinkXP::content, forceDualBars, PinkXP::chartRamp[6],
                                                                 y2k::palette::isDarkSurface (PinkXP::content) ? 2.8f : 2.3f);
        if (! innerBar.isEmpty() && barStyle == BarStyle::solid)
        {
            const float fillW = (float) innerBar.getWidth() * juce::jlimit (0.0f, 1.0f, smoothedWidth);
            const float y = (float) innerBar.getY() + 1.0f, h = (float) innerBar.getHeight() - 2.0f;
            const float x0 = (float) innerBar.getX();
            const float seg[4] = { 0.0f, 0.6f, 0.85f, 1.0f };
            const juce::Colour cols[3] = { PinkXP::pink200, PinkXP::pink500, widthTopCol };
            for (int s = 0; s < 3; ++s)
            {
                const float a = seg[s] * (float) innerBar.getWidth();
                const float b = juce::jmin (fillW, seg[s + 1] * (float) innerBar.getWidth());
                if (b > a)
                    appendStyledBarCell (snap->vertices, { x0 + a, y, b - a, h }, cols[s], true, 0.0f);
            }
        }
        else if (! innerBar.isEmpty())
        {
            const int cellSize = 6;
            const int cellGap  = tokens.defaultCellGapPx;
            const int step = cellSize + cellGap;
            const int N = juce::jmax (1, (innerBar.getWidth() + cellGap) / step);
            const int litN = juce::jlimit (0, N, (int) std::round (smoothedWidth * N));
            const int y = innerBar.getY() + 1;
            const int h = innerBar.getHeight() - 2;
            for (int i = 0; i < N; ++i)
            {
                const float t = (float) i / (float) juce::jmax (1, N - 1);
                juce::Colour base;
                if (t < 0.6f)      base = PinkXP::pink200;
                else if (t < 0.85f) base = PinkXP::pink500;
                else                base = widthTopCol;
                const bool lit = (i < litN);
                const float pulse = (lit && i == litN - 1) ? 0.45f : 0.0f;
                appendStyledBarCell (snap->vertices,
                                     { (float) (innerBar.getX() + i * step), (float) y,
                                       (float) cellSize, (float) h },
                                     base, lit, pulse);
            }
        }
    }

    // ---- Balance bar ----
    if (! areaBalance.isEmpty())
    {
        auto barArea = layoutBarRow (areaBalance).barRect;
        appendWellFrame (snap->vertices, barArea, PinkXP::content.darker (0.05f));
        auto innerBar = barArea.reduced (2);
        if (! innerBar.isEmpty())
        {
            const int cx = innerBar.getCentreX();
            appendGridLine (snap->vertices,
                            (float) cx, (float) innerBar.getY(),
                            (float) cx, (float) innerBar.getBottom(),
                            true, PinkXP::pink400);

            const float b = juce::jlimit (-1.0f, 1.0f, smoothedBalance);
            const bool forceDualBars = (scatterColor == y2k::palette::PaletteId::dualAccent);
            const auto balRightCol = y2k::palette::meterSecondaryOn (PinkXP::content, forceDualBars, PinkXP::pink600, 2.3f);

            if (barStyle == BarStyle::solid)
            {
                const float halfW = (float) innerBar.getWidth() * 0.5f;
                const float len = std::abs (b) * halfW;
                const float y = (float) innerBar.getY() + 2.0f, h = (float) innerBar.getHeight() - 4.0f;
                if (b < 0.0f && len > 0.5f)
                    appendStyledBarCell (snap->vertices, { (float) cx - len, y, len, h }, PinkXP::pink500, true, 0.0f);
                else if (b > 0.0f && len > 0.5f)
                    appendStyledBarCell (snap->vertices, { (float) cx, y, len, h }, balRightCol, true, 0.0f);
            }
            else
            {
                const int cellSize = 4;
                const int cellGap  = tokens.defaultCellGapPx;
                const int step = cellSize + cellGap;
                const int halfCells = juce::jmax (1, (innerBar.getWidth() / 2) / step);
                const int litCells = (int) std::round (std::abs (b) * halfCells);
                const int y = innerBar.getY() + 2;
                const int h = innerBar.getHeight() - 4;
                for (int i = 0; i < halfCells; ++i)
                {
                    const int xL = cx - (i + 1) * step;
                    const int xR = cx + i * step + cellGap;
                    const bool litL = (b < 0.0f && i < litCells);
                    const bool litR = (b > 0.0f && i < litCells);
                    appendStyledBarCell (snap->vertices, { (float) xL, (float) y, (float) cellSize, (float) h },
                                         litL ? PinkXP::pink500 : PinkXP::pink200, litL,
                                         (litL && i == litCells - 1) ? 0.45f : 0.0f);
                    appendStyledBarCell (snap->vertices, { (float) xR, (float) y, (float) cellSize, (float) h },
                                         litR ? balRightCol : PinkXP::pink200, litR,
                                         (litR && i == litCells - 1) ? 0.45f : 0.0f);
                }
            }
        }
    }

    if (isThemeExclusive())
        addPhaseMarkers (snap->vertices, areaDial, areaWidth, areaBalance, smoothedCorr, smoothedWidth, smoothedBalance);
    snap->segments.push_back ({ 0, (int) (snap->vertices.size() / 6), Primitive::Triangles });
    publishGlSnapshot (std::move (snap));
}

// ----------------------------------------------------------
// Goniometer（CPU 回退动态层：静态凹槽/网格已在 staticLayer 绘制）
// ----------------------------------------------------------
void PhaseModule::drawGonio(juce::Graphics& g, juce::Rectangle<int> area) const
{
    if (area.isEmpty()) return;

    auto inner = area.reduced(6);
    if (inner.getWidth() <= 4 || inner.getHeight() <= 4) return;

    const int N = juce::jmin(oscL.size(), oscR.size());
    if (N <= 1) return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool greenScreen = PinkXP::isGreenScreenBackdrop();
    const bool transparent = PinkXP::isTransparentBackdrop();

    const float cx = (float) inner.getCentreX();
    const float cy = (float) inner.getCentreY();
    const float R  = (float) juce::jmin(inner.getWidth(), inner.getHeight()) * 0.48f;

    const int targetPoints = juce::jmax(96, inner.getWidth() * 2);
    const int stride = juce::jmax(1, N / targetPoints);
    const float scaledR = R * gonioGain;
    const float hs = juce::jmax(0.5f, gonioSize * 0.5f);
    const float denom = (float) juce::jmax(1, N - 1);
    const auto innerF = inner.toFloat().expanded(1.0f);

    const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);
    const auto solidC   = y2k::palette::meterPrimaryOn (PinkXP::content, darkCanvas ? 2.8f : 2.5f);

    const bool useBand   = gonioBandActive() && (int) lowL.size() == N;
    const bool useRadial = (! useBand) && gonioGradientActive();

    std::array<juce::Colour, y2k::palette::kRadialLutSize> radialLut;
    if (useRadial)
        y2k::palette::buildRadialScatterLut (scatterColor, radialLut, 1.0f);

    if (gonioStyle == GonioStyle::trace)
    {
        const float lw = juce::jmax(0.8f, gonioSize * 0.65f * tokens.strokeWidthScale);
        const bool glowTrace  = tokens.strokeGlowPass && ! greenScreen && tokens.strokeGlowAlpha > 0.0f;
        const float glowW     = lw * juce::jmax(1.25f, tokens.strokeGlowWidthMul);
        const bool glassSoft  = isGlass && ! greenScreen;
        const bool coreSheen  = (isChrome || isNeon || isCrt) && ! greenScreen;
        const float sheenMix  = isNeon ? 0.52f : 0.44f;
        const float sheenMul  = isNeon ? 0.72f : (isCrt ? 0.62f : 0.52f);

        std::array<juce::Colour, y2k::palette::kRadialLutSize> sheenLut;
        if (useRadial && coreSheen)
        {
            for (int k = 0; k < y2k::palette::kRadialLutSize; ++k)
                sheenLut[(size_t) k] = PinkXP::Craft::adaptiveNeonCore (radialLut[(size_t) k], sheenMix);
        }

        auto drawTrace = [&] (const float* srcL, const float* srcR,
                              juce::Colour baseCol, bool radialTint, int traceStride)
        {
            float lastX = 0.0f, lastY = 0.0f;
            bool haveLast = false;
            const auto baseSheen = coreSheen ? PinkXP::Craft::adaptiveNeonCore (baseCol, sheenMix) : baseCol;

            for (int i = 0; i < N; i += traceStride)
            {
                const float L = srcL[i];
                const float Rs = srcR[i];
                if (! std::isfinite(L) || ! std::isfinite(Rs)) { haveLast = false; continue; }
                const float Lc = juce::jlimit(-1.0f, 1.0f, L);
                const float Rc = juce::jlimit(-1.0f, 1.0f, Rs);
                const float px = cx + (Lc - Rc) * 0.7071067f * scaledR;
                const float py = cy - (Lc + Rc) * 0.7071067f * scaledR;
                if (! innerF.contains(px, py)) { haveLast = false; continue; }
                if (haveLast)
                {
                    juce::Colour segC = baseCol;
                    juce::Colour shC  = baseSheen;
                    if (radialTint)
                    {
                        const float mx = 0.5f * (lastX + px) - cx;
                        const float my = 0.5f * (lastY + py) - cy;
                        const float normR = (R > 1.0e-3f) ? juce::jlimit (0.0f, 1.0f, std::hypot (mx, my) / R) : 0.0f;
                        const int lutIdx  = juce::jlimit (0, y2k::palette::kRadialLutSize - 1,
                                                          juce::roundToInt (normR * (float) (y2k::palette::kRadialLutSize - 1)));
                        segC = radialLut[(size_t) lutIdx];
                        if (coreSheen) shC = sheenLut[(size_t) lutIdx];
                    }
                    const float frac = (float) i / denom;
                    const float alpha = greenScreen ? (0.55f + 0.45f * frac)
                                      : transparent ? (0.35f + 0.65f * frac)
                                                    : (0.20f + 0.60f * frac);
                    if (glowTrace)
                    {
                        g.setColour(segC.withAlpha(alpha * tokens.strokeGlowAlpha));
                        g.drawLine(lastX, lastY, px, py, glowW);
                    }
                    else if (glassSoft)
                    {
                        g.setColour(segC.withAlpha(alpha * 0.16f));
                        g.drawLine(lastX, lastY, px, py, lw * 1.65f);
                    }
                    g.setColour(segC.withAlpha(alpha));
                    g.drawLine(lastX, lastY, px, py, lw);
                    if (coreSheen)
                    {
                        g.setColour(shC.withAlpha(alpha * sheenMul));
                        g.drawLine(lastX, lastY, px, py, juce::jmax(0.55f, lw * 0.36f));
                    }
                }
                lastX = px; lastY = py; haveLast = true;
            }
        };

        if (useBand)
        {
            const int bandStride = juce::jmax (stride, N / juce::jmax (64, targetPoints / 2));
            drawTrace (lowL.data(),  lowR.data(),  y2k::palette::rgb24ToColour (bandLowRgb24,  1.0f), false, bandStride);
            drawTrace (midL.data(),  midR.data(),  y2k::palette::rgb24ToColour (bandMidRgb24,  1.0f), false, bandStride);
            drawTrace (highL.data(), highR.data(), y2k::palette::rgb24ToColour (bandHighRgb24, 1.0f), false, bandStride);
        }
        else
        {
            drawTrace (oscL.getRawDataPointer(), oscR.getRawDataPointer(), solidC, useRadial, stride);
        }
        return;
    }

    const bool pixelDots = tokens.pixelSnapped;
    const bool crtHalo   = isCrt && ! greenScreen && tokens.glowIntensity > 0.0f;
    const bool neonHalo  = isNeon && ! greenScreen && tokens.glowIntensity > 0.0f;
    const bool glassDot  = isGlass && ! greenScreen;
    const bool chromePin = isChrome && ! greenScreen && gonioSize >= 2.0f;
    const float snapSize = juce::jmax(1.0f, std::round(gonioSize));
    const float pinR     = juce::jmax(0.42f, hs * 0.42f);
    const float pinOff   = hs * 0.18f;
    const bool needPin   = (crtHalo && snapSize >= 2.0f) || chromePin || (neonHalo && gonioSize >= 2.0f);

    std::array<juce::Colour, y2k::palette::kRadialLutSize> pinLut;
    if (useRadial && needPin)
    {
        for (int k = 0; k < y2k::palette::kRadialLutSize; ++k)
            pinLut[(size_t) k] = PinkXP::Craft::adaptiveNeonCore (radialLut[(size_t) k], 0.58f);
    }

    auto drawDotCloud = [&] (const float* srcL, const float* srcR,
                             juce::Colour baseCol, bool radialTint, int cloudStride)
    {
        const auto basePinCol = needPin ? PinkXP::Craft::adaptiveNeonCore (baseCol, 0.58f) : baseCol;
        for (int i = 0; i < N; i += cloudStride)
        {
            const float L = srcL[i];
            const float Rs = srcR[i];
            if (! std::isfinite(L) || ! std::isfinite(Rs)) continue;

            const float Lc = juce::jlimit(-1.0f, 1.0f, L);
            const float Rc = juce::jlimit(-1.0f, 1.0f, Rs);
            const float M  = (Lc + Rc) * 0.7071067f;
            const float S  = (Lc - Rc) * 0.7071067f;

            const float px = cx + S * scaledR;
            const float py = cy - M * scaledR;
            if (! innerF.contains(px, py))
                continue;

            juce::Colour dotC = baseCol;
            juce::Colour pinC = basePinCol;
            if (radialTint)
            {
                const float dist  = std::hypot (px - cx, py - cy);
                const float normR = (R > 1.0e-3f) ? juce::jlimit (0.0f, 1.0f, dist / R) : 0.0f;
                const int lutIdx  = juce::jlimit (0, y2k::palette::kRadialLutSize - 1,
                                                  juce::roundToInt (normR * (float) (y2k::palette::kRadialLutSize - 1)));
                dotC = radialLut[(size_t) lutIdx];
                if (needPin)
                    pinC = pinLut[(size_t) lutIdx];
            }

            const float frac = (float) i / denom;
            const float alpha = greenScreen ? 1.0f
                              : transparent ? (0.35f + 0.65f * frac)
                                            : (0.20f + 0.60f * frac);

            if (pixelDots)
            {
                const float qx = std::floor(px - hs);
                const float qy = std::floor(py - hs);
                if (crtHalo)
                {
                    g.setColour(dotC.withAlpha(alpha * 0.26f * tokens.glowIntensity));
                    g.fillRect(qx - 1.0f, qy - 1.0f, snapSize + 2.0f, snapSize + 2.0f);
                }
                g.setColour(dotC.withAlpha(alpha));
                g.fillRect(qx, qy, snapSize, snapSize);
                if (crtHalo && snapSize >= 2.0f)
                {
                    g.setColour(pinC.withAlpha(alpha * 0.55f));
                    g.fillRect(qx + snapSize * 0.25f, qy + snapSize * 0.25f,
                               juce::jmax(1.0f, snapSize * 0.5f), juce::jmax(1.0f, snapSize * 0.5f));
                }
            }
            else
            {
                if (neonHalo)
                {
                    const float hr = hs * 2.1f + 0.9f;
                    g.setColour(dotC.withAlpha(alpha * 0.26f * tokens.glowIntensity));
                    g.fillEllipse(px - hr, py - hr, hr * 2.0f, hr * 2.0f);
                }
                else if (glassDot)
                {
                    const float hr = hs * 1.45f + 0.4f;
                    g.setColour(dotC.withAlpha(alpha * 0.16f));
                    g.fillEllipse(px - hr, py - hr, hr * 2.0f, hr * 2.0f);
                }
                g.setColour(dotC.withAlpha(alpha));
                if (gonioSize >= 1.5f)
                    g.fillEllipse(px - hs, py - hs, gonioSize, gonioSize);
                else
                    g.fillRect(px - hs, py - hs, gonioSize, gonioSize);
                if (chromePin || (glassDot && gonioSize >= 2.0f))
                {
                    g.setColour((glassDot ? juce::Colours::white : pinC).withAlpha(alpha * (glassDot ? 0.62f : 0.78f)));
                    g.fillEllipse(px - pinOff - pinR, py - pinOff - pinR, pinR * 2.0f, pinR * 2.0f);
                }
                else if (neonHalo && gonioSize >= 2.0f)
                {
                    g.setColour(pinC.withAlpha(alpha * 0.75f));
                    g.fillEllipse(px - pinR, py - pinR, pinR * 2.0f, pinR * 2.0f);
                }
            }
        }
    };

    if (useBand)
    {
        const int bandStride = juce::jmax (1, N / juce::jmax (64, inner.getWidth()));
        drawDotCloud (lowL.data(),  lowR.data(),  y2k::palette::rgb24ToColour (bandLowRgb24,  1.0f), false, bandStride);
        drawDotCloud (midL.data(),  midR.data(),  y2k::palette::rgb24ToColour (bandMidRgb24,  1.0f), false, bandStride);
        drawDotCloud (highL.data(), highR.data(), y2k::palette::rgb24ToColour (bandHighRgb24, 1.0f), false, bandStride);
    }
    else
    {
        drawDotCloud (oscL.getRawDataPointer(), oscR.getRawDataPointer(), solidC, useRadial, stride);
    }
}

// ----------------------------------------------------------
// Correlation Dial（CPU 回退动态层：凹槽/弧轨/刻度已在 staticLayer 绘制）
// ----------------------------------------------------------
void PhaseModule::drawCorrDial(juce::Graphics& g, juce::Rectangle<int> area) const
{
    if (useCompactDial (area)) return;

    auto inner = area.reduced(6);
    if (inner.getWidth() <= 8 || inner.getHeight() <= 8) return;

    const float cx = (float) inner.getCentreX();
    const float cy = (float) inner.getBottom();
    const float R  = juce::jmin((float) inner.getWidth() * 0.46f,
                                (float) inner.getHeight() - (float) kDialReadoutReserve);

    if (R < 10.0f) return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool chromaKey   = tokens.isChromaKey;
    const bool greenScreen = PinkXP::isGreenScreenBackdrop();

    auto thetaFor = [] (float corr) -> float
    {
        const float t = juce::jlimit(-1.0f, 1.0f, corr) * 0.5f + 0.5f;
        return t * juce::MathConstants<float>::pi;
    };
    auto pointAt = [&] (float theta, float r) -> juce::Point<float>
    {
        return { cx - std::cos(theta) * r, cy - std::sin(theta) * r };
    };

    const float th = thetaFor(smoothedCorr);
    const auto  tip = pointAt(th, R - 4.0f);
    const juce::Colour needleCol = (smoothedCorr < 0.0f)
                                       ? PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::sel, 2.7f)
                                       : PinkXP::pink600;
    const bool isChrome = (tokens.dialFinish == PinkXP::DialFinish::brushedMetal);
    const bool isModern = (tokens.dialFinish == PinkXP::DialFinish::studioSmooth);
    const bool isGlass  = (tokens.dialFinish == PinkXP::DialFinish::glassDome);
    const bool isNeon   = (tokens.dialFinish == PinkXP::DialFinish::neonRings);
    const bool isCrt    = (tokens.dialFinish == PinkXP::DialFinish::crtVector);
    const bool isPixel  = (tokens.dialFinish == PinkXP::DialFinish::pixelHardware);
    const bool darkBg   = PinkXP::content.getPerceivedBrightness() < 0.5f;

    if (tokens.needleGlow && ! greenScreen)
    {
        if (isNeon)
        {
            drawTaperedNeedleCpu(g, cx, cy, tip.x, tip.y, 3.4f, 1.4f, needleCol.withAlpha(0.26f));
            drawTaperedNeedleCpu(g, cx, cy, tip.x, tip.y, 2.0f, 0.85f, needleCol.withAlpha(0.42f));
        }
        else
        {
            drawTaperedNeedleCpu(g, cx, cy, tip.x, tip.y, 2.6f, 1.0f, needleCol.withAlpha(0.24f));
        }
    }

    if (tokens.needleShadow && ! chromaKey)
    {
        const float shOffX = isPixel ? 1.0f : (isChrome ? 1.3f : 1.2f);
        const float shOffY = isPixel ? 1.0f : ((isChrome || isGlass) ? 1.8f : 1.6f);
        const float shAlpha = isPixel ? 0.35f : (isModern ? 0.18f : (isGlass ? 0.20f : (isChrome ? 0.28f : 0.24f)));
        drawTaperedNeedleCpu(g, cx + shOffX, cy + shOffY, tip.x + shOffX, tip.y + shOffY,
                             isModern ? 1.55f : 1.75f, isChrome ? 0.48f : 0.55f, PinkXP::dark.withAlpha(shAlpha));
    }

    drawTaperedNeedleCpu(g, cx, cy, tip.x, tip.y,
                         isModern ? 1.45f : (isChrome ? 1.65f : (isCrt ? 1.35f : 1.55f)),
                         isChrome ? 0.42f : (isModern || isGlass ? 0.45f : 0.48f), needleCol);

    if ((isChrome || isGlass) && ! greenScreen)
    {
        const auto sp0 = pointAt(th, 3.5f);
        const auto sp1 = pointAt(th, juce::jmax(5.0f, R - 5.2f));
        g.setColour(needleCol.interpolatedWith(juce::Colours::white, isGlass ? 0.50f : 0.58f)
                             .withAlpha(isGlass ? 0.55f : 0.78f));
        g.drawLine(sp0.x - 0.30f, sp0.y - 0.30f, sp1.x - 0.30f, sp1.y - 0.30f, 0.72f);
    }
    else if ((isNeon || isCrt) && ! greenScreen)
    {
        g.setColour(PinkXP::Craft::adaptiveNeonCore (needleCol, isNeon ? 0.60f : 0.46f));
        g.drawLine(cx, cy, tip.x, tip.y, 0.8f);
    }

    if (isChrome)
    {
        g.setColour(PinkXP::dark);
        g.fillEllipse(cx - 4.4f, cy - 4.4f, 8.8f, 8.8f);
        g.setColour(PinkXP::hl.interpolatedWith(juce::Colours::white, darkBg ? 0.30f : 0.45f));
        g.fillEllipse(cx - 3.4f, cy - 3.4f, 6.8f, 6.8f);
        g.setColour(PinkXP::shdw.interpolatedWith(PinkXP::pink500, 0.55f));
        g.fillEllipse(cx - 2.25f, cy - 2.25f, 4.5f, 4.5f);
        const float pinOff = greenScreen ? 0.0f : -0.25f;
        g.setColour(juce::Colours::white.interpolatedWith(PinkXP::hl, 0.32f));
        g.fillEllipse(cx + pinOff - 1.05f, cy + pinOff - 1.05f, 2.1f, 2.1f);
    }
    else if (isGlass)
    {
        g.setColour(PinkXP::dark.withAlpha(greenScreen ? 1.0f : (darkBg ? 0.48f : 0.30f)));
        g.fillEllipse(cx - 4.4f, cy - 4.4f, 8.8f, 8.8f);
        g.setColour(PinkXP::pink500.interpolatedWith(PinkXP::hl, 0.25f));
        g.fillEllipse(cx - 3.6f, cy - 3.6f, 7.2f, 7.2f);
        if (! greenScreen)
        {
            g.setColour(PinkXP::pink200.withAlpha(0.55f));
            g.fillEllipse(cx + 0.35f - 2.3f, cy + 0.45f - 2.3f, 4.6f, 4.6f);
            g.setColour(juce::Colours::white.withAlpha(0.82f));
            g.fillEllipse(cx - 0.95f - 1.35f, cy - 0.95f - 1.35f, 2.7f, 2.7f);
        }
    }
    else if (isNeon)
    {
        if (! greenScreen)
        {
            g.setColour(PinkXP::sel.withAlpha(0.26f));
            g.fillEllipse(cx - 5.4f, cy - 5.4f, 10.8f, 10.8f);
        }
        g.setColour(PinkXP::dark);
        g.fillEllipse(cx - 4.0f, cy - 4.0f, 8.0f, 8.0f);
        g.setColour(PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.25f));
        g.fillEllipse(cx - 3.2f, cy - 3.2f, 6.4f, 6.4f);
        g.setColour(PinkXP::dark);
        g.fillEllipse(cx - 2.0f, cy - 2.0f, 4.0f, 4.0f);
        g.setColour(PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.55f));
        g.fillEllipse(cx - 0.95f, cy - 0.95f, 1.9f, 1.9f);
    }
    else if (isCrt)
    {
        if (! greenScreen)
        {
            g.setColour(PinkXP::sel.withAlpha(0.20f));
            g.fillEllipse(cx - 4.6f, cy - 4.6f, 9.2f, 9.2f);
        }
        g.setColour(PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.22f));
        g.fillEllipse(cx - 3.5f, cy - 3.5f, 7.0f, 7.0f);
        g.setColour(chromaKey ? PinkXP::dark : PinkXP::content);
        g.fillEllipse(cx - 2.2f, cy - 2.2f, 4.4f, 4.4f);
        g.setColour(PinkXP::Craft::adaptiveNeonCore (PinkXP::sel, 0.45f));
        g.fillEllipse(cx - 0.70f, cy - 0.70f, 1.4f, 1.4f);
    }
    else if (PinkXP::Millennium::Scale::enabled())
    {
        g.setColour (PinkXP::sel);
        g.fillEllipse (cx - 3.8f, cy - 3.8f, 7.6f, 7.6f);
        PinkXP::Millennium::Scale::mark (g, cx, cy, PinkXP::selInk);
    }
    else
    {
        const float hubOuter = isModern ? 3.4f : 3.8f;
        const float hubInner = isModern ? 2.0f : 2.3f;
        g.setColour(PinkXP::dark);
        g.fillEllipse(cx - hubOuter, cy - hubOuter, hubOuter * 2.0f, hubOuter * 2.0f);
        g.setColour(PinkXP::pink500);
        g.fillEllipse(cx - hubInner, cy - hubInner, hubInner * 2.0f, hubInner * 2.0f);
        if (! greenScreen)
        {
            g.setColour(juce::Colours::white.withAlpha(isModern ? 0.55f : 0.68f));
            g.fillEllipse(cx - 1.45f, cy - 1.45f, 1.5f, 1.5f);
        }
    }

    // 动态数值读数（绿幕下保留）
    g.setFont(PinkXP::getFont(11.0f, juce::Font::bold));
    g.setColour(needleCol);
    juce::String numTxt = juce::String(smoothedCorr, 2);
    if (smoothedCorr >= 0.0f) numTxt = "+" + numTxt;
    g.drawText(y2k::tr (numTxt),
               juce::Rectangle<int>(inner.getX(), inner.getY() + 14, inner.getWidth(), 14),
               juce::Justification::centred, false);
}

// ----------------------------------------------------------
// Width bar（CPU 回退动态层：凹槽与标签已在 staticLayer 绘制）
// ----------------------------------------------------------
void PhaseModule::drawWidthBar(juce::Graphics& g, juce::Rectangle<int> area) const
{
    if (area.isEmpty()) return;

    const auto row = layoutBarRow (area);
    auto barArea  = row.barRect;
    auto innerBar = barArea.reduced(2);
    if (innerBar.isEmpty()) return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool forceDualBars = (scatterColor == y2k::palette::PaletteId::dualAccent);
    const auto widthTopCol = y2k::palette::meterSecondaryOn (PinkXP::content, forceDualBars, PinkXP::chartRamp[6],
                                                             y2k::palette::isDarkSurface (PinkXP::content) ? 2.8f : 2.3f);

    if (barStyle == BarStyle::solid)
    {
        const float fillW = (float) innerBar.getWidth() * juce::jlimit(0.0f, 1.0f, smoothedWidth);
        const float seg[4] = { 0.0f, 0.6f, 0.85f, 1.0f };
        const juce::Colour cols[3] = { PinkXP::pink200, PinkXP::pink500, widthTopCol };
        const auto barF = innerBar.toFloat();
        for (int s = 0; s < 3; ++s)
        {
            const float a = seg[s] * (float) innerBar.getWidth();
            const float b = juce::jmin(fillW, seg[s + 1] * (float) innerBar.getWidth());
            if (b > a)
            {
                const juce::Rectangle<float> segR ((float) innerBar.getX() + a,
                                                   (float) innerBar.getY() + 1.0f,
                                                   b - a,
                                                   (float) innerBar.getHeight() - 2.0f);
                PinkXP::Craft::drawContinuousBar(g, barF, segR, cols[s], false, false);
            }
        }
    }
    else
    {
        const int cellSize = 6;
        const int cellGap  = tokens.defaultCellGapPx;
        const int step = cellSize + cellGap;
        const int N = juce::jmax(1, (innerBar.getWidth() + cellGap) / step);
        const int litN = juce::jlimit(0, N, (int) std::round(smoothedWidth * N));

        for (int i = 0; i < N; ++i)
        {
            const int x = innerBar.getX() + i * step;
            const int y = innerBar.getY() + 1;
            const int h = innerBar.getHeight() - 2;
            const float t = (float) i / (float) juce::jmax(1, N - 1);
            juce::Colour base;
            if (t < 0.6f)      base = PinkXP::pink200;
            else if (t < 0.85f) base = PinkXP::pink500;
            else                base = widthTopCol;
            const bool lit = (i < litN);
            const float pulse = (lit && i == litN - 1) ? 0.45f : 0.0f;
            PinkXP::Craft::drawMeterCell(g, juce::Rectangle<int>(x, y, cellSize, h), base, lit, pulse);
        }
    }

    // 动态数值读数（独立右列，绿幕/透明下保留）
    g.setColour(tokens.isChromaKey ? PinkXP::ink : PinkXP::readableInkOn (phaseBackdropColour()));
    g.setFont(PinkXP::getFont(9.0f, juce::Font::plain));
    g.drawFittedText(y2k::tr (juce::String((int) std::round(smoothedWidth * 100.0f)) + "%"),
                     row.valueRect, juce::Justification::centredRight, 1, 0.80f);
}

// ----------------------------------------------------------
// Balance bar（中心为 0，-1=L / +1=R；凹槽/标签/中线已在 staticLayer 绘制）
// ----------------------------------------------------------
void PhaseModule::drawBalanceBar(juce::Graphics& g, juce::Rectangle<int> area) const
{
    if (area.isEmpty()) return;

    const auto row = layoutBarRow (area);
    auto barArea  = row.barRect;
    auto innerBar = barArea.reduced(2);
    if (innerBar.isEmpty()) return;

    const auto& tokens = PinkXP::getSkinTokens();
    const int cx = innerBar.getCentreX();
    const float b = juce::jlimit(-1.0f, 1.0f, smoothedBalance);
    const bool forceDualBars = (scatterColor == y2k::palette::PaletteId::dualAccent);
    const auto balRightCol = y2k::palette::meterSecondaryOn (PinkXP::content, forceDualBars, PinkXP::pink600, 2.3f);

    if (barStyle == BarStyle::solid)
    {
        const float len = std::abs(b) * (float) innerBar.getWidth() * 0.5f;
        const float y = (float) innerBar.getY() + 2.0f, h = (float) innerBar.getHeight() - 4.0f;
        const auto barF = innerBar.toFloat();
        if (b < 0.0f && len > 0.5f)
            PinkXP::Craft::drawContinuousBar(g, barF, juce::Rectangle<float>((float) cx - len, y, len, h), PinkXP::pink500, false, false);
        else if (b > 0.0f && len > 0.5f)
            PinkXP::Craft::drawContinuousBar(g, barF, juce::Rectangle<float>((float) cx, y, len, h), balRightCol, false, false);
    }
    else
    {
        const int cellSize = 4;
        const int cellGap  = tokens.defaultCellGapPx;
        const int step = cellSize + cellGap;
        const int halfCells = juce::jmax(1, (innerBar.getWidth() / 2) / step);
        const int litCells = (int) std::round(std::abs(b) * halfCells);
        const int y = innerBar.getY() + 2;
        const int h = innerBar.getHeight() - 4;

        for (int i = 0; i < halfCells; ++i)
        {
            const int xL = cx - (i + 1) * step;
            const int xR = cx + i * step + cellGap;
            const bool litL = (b < 0.0f && i < litCells);
            const bool litR = (b > 0.0f && i < litCells);
            PinkXP::Craft::drawMeterCell(g, juce::Rectangle<int>(xL, y, cellSize, h),
                                         litL ? PinkXP::pink500 : PinkXP::pink200, litL,
                                         (litL && i == litCells - 1) ? 0.45f : 0.0f);
            PinkXP::Craft::drawMeterCell(g, juce::Rectangle<int>(xR, y, cellSize, h),
                                         litR ? balRightCol : PinkXP::pink200, litR,
                                         (litR && i == litCells - 1) ? 0.45f : 0.0f);
        }
    }

    // 动态数值读数（绿幕下保留）：L30 / C / R40
    juce::String txt;
    if (std::abs(b) < 0.02f)       txt = "C";
    else if (b < 0)                txt = "L" + juce::String((int) std::round(-b * 100.0f));
    else                           txt = "R" + juce::String((int) std::round( b * 100.0f));

    g.setColour(tokens.isChromaKey ? PinkXP::ink : PinkXP::readableInkOn (phaseBackdropColour()));
    g.setFont(PinkXP::getFont(9.0f, juce::Font::plain));
    g.drawFittedText(y2k::tr (txt), row.valueRect,
                     juce::Justification::centredRight, 1, 0.80f);
}

void PhaseModule::rebuildStaticLayerIfNeeded(juce::Rectangle<int> contentBounds)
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

    const auto& tokens = PinkXP::getSkinTokens();
    const auto backdropCol = phaseBackdropColour();
    const auto labelInk    = PinkXP::readableInkOn (backdropCol);

    auto localContent = juce::Rectangle<int>(0, 0, contentBounds.getWidth(), contentBounds.getHeight());

    juce::Graphics sg(staticLayer);
    if (PinkXP::isGreenScreenBackdrop())
    {
        sg.setColour(PinkXP::chromaKeyGreen());
        sg.fillRect(staticLayer.getBounds());
    }
    else if (! PinkXP::isTransparentBackdrop())
    {
        PinkXP::Craft::drawPanelWell(sg, localContent, PinkXP::content, PinkXP::WellKind::canvas);
    }

    const auto staticAreas = computeAreas (localContent);
    const auto staticAreaGonio = staticAreas.gonio;
    const auto staticAreaDial  = staticAreas.dial;
    const auto staticAreaWidth = staticAreas.width;
    const auto staticAreaBalance = staticAreas.balance;

    if (! tokens.isChromaKey)
    {
        const auto sepCol = PinkXP::skinHairlineOn (PinkXP::content, 0.42f);
        drawPhaseDividers (staticAreaGonio, staticAreaDial, staticAreaWidth, staticAreaBalance,
                           [&] (float x1, float y1, float x2, float y2)
                           { PinkXP::Craft::drawGridLine (sg, x1, y1, x2, y2, false, sepCol); });
    }

    // ---- Goniometer 静态层（菱形/十字/对角线 + 轴标签，位于统一外画布内）----
    if (! staticAreaGonio.isEmpty())
    {
        auto inner = staticAreaGonio.reduced(6);
        if (showGonioGrid && inner.getWidth() > 4 && inner.getHeight() > 4)
        {
            const float cx = (float) inner.getCentreX();
            const float cy = (float) inner.getCentreY();
            const float R  = (float) juce::jmin(inner.getWidth(), inner.getHeight()) * 0.48f;

            const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
            const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
            const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
            const bool darkBg   = PinkXP::content.getPerceivedBrightness() < 0.5f;
            const auto diamondC = isChrome
                                      ? PinkXP::pink400.interpolatedWith(PinkXP::hl, darkBg ? 0.32f : 0.22f)
                                      : isCrt
                                            ? PinkXP::sel.interpolatedWith(PinkXP::pink400, 0.45f)
                                            : PinkXP::pink400;

            PinkXP::Craft::drawGridLine(sg, cx, cy - R, cx + R, cy, true, diamondC);
            PinkXP::Craft::drawGridLine(sg, cx + R, cy, cx, cy + R, true, diamondC);
            PinkXP::Craft::drawGridLine(sg, cx, cy + R, cx - R, cy, true, diamondC);
            PinkXP::Craft::drawGridLine(sg, cx - R, cy, cx, cy - R, true, diamondC);

            PinkXP::Craft::drawGridLine(sg, cx - R, cy, cx + R, cy, true, diamondC);
            PinkXP::Craft::drawGridLine(sg, cx, cy - R, cx, cy + R, true, diamondC);

            PinkXP::Craft::drawGridLine(sg, cx - R, cy - R, cx, cy, false, PinkXP::pink300);
            PinkXP::Craft::drawGridLine(sg, cx + R, cy - R, cx, cy, false, PinkXP::pink300);

            if (PinkXP::Millennium::Scale::enabled())
                PinkXP::Millennium::Scale::diamond (sg, cx, cy, R);
            else if (isChrome)
            {
                const auto etchTickC = PinkXP::hl.interpolatedWith(PinkXP::ink, darkBg ? 0.30f : 0.45f)
                                           .withAlpha(darkBg ? 0.34f : 0.28f);
                const float halfR = R * 0.5f;
                sg.setColour(etchTickC);
                sg.drawLine(cx - 2.5f, cy - halfR, cx + 2.5f, cy - halfR, 0.9f);
                sg.drawLine(cx - 2.5f, cy + halfR, cx + 2.5f, cy + halfR, 0.9f);
                sg.drawLine(cx - halfR, cy - 2.5f, cx - halfR, cy + 2.5f, 0.9f);
                sg.drawLine(cx + halfR, cy - 2.5f, cx + halfR, cy + 2.5f, 0.9f);
            }
            else if (isCrt)
            {
                const auto crtTickC = PinkXP::sel.interpolatedWith(PinkXP::pink400, 0.40f).withAlpha(0.48f);
                const float fracs[3] = { 0.25f, 0.50f, 0.75f };
                sg.setColour(crtTickC);
                for (int fi = 0; fi < 3; ++fi)
                {
                    const float d = R * fracs[fi];
                    const float halfLen = (fi == 1) ? 3.5f : 2.0f;
                    sg.drawLine(cx - halfLen, cy - d, cx + halfLen, cy - d, 0.85f);
                    sg.drawLine(cx - halfLen, cy + d, cx + halfLen, cy + d, 0.85f);
                    sg.drawLine(cx - d, cy - halfLen, cx - d, cy + halfLen, 0.85f);
                    sg.drawLine(cx + d, cy - halfLen, cx + d, cy + halfLen, 0.85f);
                }
            }
            else if (isNeon)
            {
                const auto vGlow = PinkXP::sel.withAlpha(0.34f);
                const auto vCore = PinkXP::sel.interpolatedWith(juce::Colours::white, 0.45f).withAlpha(0.85f);
                const juce::Point<float> corners[4] = { { cx, cy - R }, { cx + R, cy }, { cx, cy + R }, { cx - R, cy } };
                for (const auto& pt : corners)
                {
                    sg.setColour(vGlow);
                    sg.fillEllipse(pt.x - 2.4f, pt.y - 2.4f, 4.8f, 4.8f);
                    sg.setColour(vCore);
                    sg.fillEllipse(pt.x - 1.0f, pt.y - 1.0f, 2.0f, 2.0f);
                }
            }

            if (juce::jmin (staticAreaGonio.getWidth(), staticAreaGonio.getHeight()) >= 54)
            {
                const auto safe = staticAreaGonio.reduced(3);
                sg.setColour (PinkXP::Millennium::Scale::axisInk (.85f));
                sg.setFont (PinkXP::getAxisFont (PinkXP::Millennium::Scale::axisSize (9.f), juce::Font::bold));
                sg.drawText(y2k::tr ("M"),
                            clampLabelRect({ juce::roundToInt(cx) - 10, juce::roundToInt(cy - R) - 12, 20, 12 }, safe),
                            juce::Justification::centred, false);
                sg.drawText(y2k::tr ("S"),
                            clampLabelRect({ juce::roundToInt(cx + R) + 2, juce::roundToInt(cy) - 6, 12, 12 }, safe),
                            juce::Justification::centred, false);
                sg.setColour (PinkXP::Millennium::Scale::axisInk (.55f));
                sg.drawText(y2k::tr ("L"),
                            clampLabelRect({ juce::roundToInt(cx - R) - 12, juce::roundToInt(cy - R) - 12, 12, 12 }, safe),
                            juce::Justification::centred, false);
                sg.drawText(y2k::tr ("R"),
                            clampLabelRect({ juce::roundToInt(cx + R), juce::roundToInt(cy - R) - 12, 12, 12 }, safe),
                            juce::Justification::centred, false);
            }
        }
    }

    // ---- Correlation Dial 静态层（弧形轨 + 刻度 + 刻度/标题文字，位于统一外画布内）----
    if (! useCompactDial (staticAreaDial))
    {
        auto inner = staticAreaDial.reduced(6);
        const auto dialSafe = staticAreaDial.reduced(3);
        const float cx = (float) inner.getCentreX();
        const float cy = (float) inner.getBottom();
        const float R = juce::jmin((float) inner.getWidth() * 0.46f,
                                   (float) inner.getHeight() - (float) kDialReadoutReserve);
        if (inner.getWidth() > 8 && inner.getHeight() > 8 && R >= 10.0f)
        {
            constexpr float kHalfPi = juce::MathConstants<float>::halfPi;
            auto thetaFor = [] (float corr) -> float
            {
                const float t = juce::jlimit(-1.0f, 1.0f, corr) * 0.5f + 0.5f;
                return t * juce::MathConstants<float>::pi;
            };
            auto pointAt = [&] (float theta, float r) -> juce::Point<float>
            {
                return { cx - std::cos(theta) * r, cy - std::sin(theta) * r };
            };

            const struct { float v; const char* s; } marks[] = {
                { -1.0f, "-1" }, { -0.5f, "-.5" }, { 0.0f, "0" },
                {  0.5f, "+.5"}, {  1.0f, "+1" }
            };

            const bool isChrome = (tokens.dialFinish == PinkXP::DialFinish::brushedMetal);
            const bool isModern = (tokens.dialFinish == PinkXP::DialFinish::studioSmooth);
            const bool isNeon   = (tokens.dialFinish == PinkXP::DialFinish::neonRings);
            const bool isCrt    = (tokens.dialFinish == PinkXP::DialFinish::crtVector);
            const bool isGlass  = (tokens.dialFinish == PinkXP::DialFinish::glassDome);
            const bool darkBg   = PinkXP::content.getPerceivedBrightness() < 0.5f;
            const bool hasSec   = PinkXP::Craft::hasDistinctAccent2();
            const auto secArc   = PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::sel, 2.3f);

            if (isChrome)
            {
                juce::Path outerCut, arcTrack, negHalf, posHalf, outerRim, innerLip;
                outerCut.addCentredArc(cx, cy, R + 2.6f, R + 2.6f, 0.0f, -kHalfPi, kHalfPi, true);
                arcTrack.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, kHalfPi, true);
                negHalf.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, 0.0f, true);
                posHalf.addCentredArc(cx, cy, R, R, 0.0f, 0.0f, kHalfPi, true);
                outerRim.addCentredArc(cx, cy, R + 1.8f, R + 1.8f, 0.0f, -kHalfPi, kHalfPi, true);
                innerLip.addCentredArc(cx, cy, R - 2.3f, R - 2.3f, 0.0f, -kHalfPi, kHalfPi, true);

                sg.setColour(PinkXP::dark.withAlpha(darkBg ? 0.54f : 0.26f));
                sg.strokePath(outerCut, juce::PathStrokeType(1.1f));
                sg.setColour(PinkXP::content.interpolatedWith(PinkXP::dark, darkBg ? 0.34f : 0.14f)
                                 .interpolatedWith(PinkXP::shdw, 0.38f)
                                 .withAlpha(darkBg ? 0.72f : 0.44f));
                sg.strokePath(arcTrack, juce::PathStrokeType(5.6f));
                sg.setColour((hasSec ? secArc : PinkXP::sel).interpolatedWith(juce::Colours::white, 0.14f).withAlpha(0.74f));
                sg.strokePath(negHalf, juce::PathStrokeType(1.7f));
                sg.setColour(PinkXP::hl.interpolatedWith(PinkXP::pink300, 0.42f).withAlpha(darkBg ? 0.78f : 0.68f));
                sg.strokePath(posHalf, juce::PathStrokeType(1.7f));
                sg.setColour(juce::Colours::white.withAlpha(darkBg ? 0.28f : 0.42f));
                sg.strokePath(outerRim, juce::PathStrokeType(0.9f));
                sg.setColour(PinkXP::hl.withAlpha(darkBg ? 0.16f : 0.26f));
                sg.strokePath(innerLip, juce::PathStrokeType(0.8f));

                const float minorVals[4] = { -0.75f, -0.25f, 0.25f, 0.75f };
                sg.setColour(PinkXP::ink.withAlpha(darkBg ? 0.32f : 0.28f));
                for (float mv : minorVals)
                {
                    const float th = thetaFor(mv);
                    const auto p1 = pointAt(th, R - 2.4f);
                    const auto p2 = pointAt(th, R + 0.7f);
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, 0.8f);
                }

                const auto majorTickC = PinkXP::ink.interpolatedWith(PinkXP::hl, darkBg ? 0.36f : 0.16f).withAlpha(0.76f);
                const auto majorGlint = juce::Colours::white.withAlpha(darkBg ? 0.20f : 0.34f);
                for (auto& m : marks)
                {
                    const float th = thetaFor(m.v);
                    const auto p1 = pointAt(th, R - 4.2f);
                    const auto p2 = pointAt(th, R + 1.6f);
                    sg.setColour(majorGlint);
                    sg.drawLine(p1.x + 0.55f, p1.y + 0.55f, p2.x + 0.55f, p2.y + 0.55f, 0.75f);
                    sg.setColour(majorTickC);
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, 1.25f);
                }
            }
            else if (isGlass)
            {
                const auto domeBox = staticAreaDial.reduced(2).toFloat();
                const float domeH  = juce::jmin (6.f, domeBox.getHeight() * .075f);
                const float domeA  = darkBg ? 0.085f : 0.17f;
                juce::ColourGradient domeGrad(juce::Colours::white.withAlpha(domeA), domeBox.getX(), domeBox.getY(),
                                              juce::Colours::white.withAlpha(0.0f),  domeBox.getX(), domeBox.getY() + domeH,
                                              false);
                sg.setGradientFill(domeGrad);
                sg.fillRoundedRectangle(domeBox.withHeight(domeH), juce::jmin(tokens.cardRadius, 5.0f));

                juce::Path arcTrack, negHalf, posHalf, outerRim, innerRim;
                arcTrack.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, kHalfPi, true);
                negHalf.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, 0.0f, true);
                posHalf.addCentredArc(cx, cy, R, R, 0.0f, 0.0f, kHalfPi, true);
                outerRim.addCentredArc(cx, cy, R + 1.8f, R + 1.8f, 0.0f, -kHalfPi, kHalfPi, true);
                innerRim.addCentredArc(cx, cy, R - 2.2f, R - 2.2f, 0.0f, -kHalfPi, kHalfPi, true);

                sg.setColour(PinkXP::hl.interpolatedWith(PinkXP::pink300, 0.45f).withAlpha(darkBg ? 0.28f : 0.36f));
                sg.strokePath(arcTrack, juce::PathStrokeType(6.0f));
                sg.setColour((hasSec ? secArc : PinkXP::sel).withAlpha(hasSec ? 0.72f : 0.62f));
                sg.strokePath(negHalf, juce::PathStrokeType(1.8f));
                sg.setColour(PinkXP::pink300.interpolatedWith(juce::Colours::white, 0.30f).withAlpha(0.75f));
                sg.strokePath(posHalf, juce::PathStrokeType(1.8f));
                sg.setColour(juce::Colours::white.withAlpha(darkBg ? 0.26f : 0.42f));
                sg.strokePath(outerRim, juce::PathStrokeType(0.9f));
                sg.setColour(juce::Colours::white.withAlpha(darkBg ? 0.10f : 0.20f));
                sg.strokePath(innerRim, juce::PathStrokeType(0.75f));

                sg.setColour(PinkXP::ink.withAlpha(0.55f));
                for (auto& m : marks)
                {
                    const float th = thetaFor(m.v);
                    const auto p1 = pointAt(th, R - 3.4f);
                    const auto p2 = pointAt(th, R + 1.2f);
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, 1.05f);
                }
            }
            else if (isNeon)
            {
                juce::Path arcTrack, negHalf, posHalf;
                arcTrack.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, kHalfPi, true);
                negHalf.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, 0.0f, true);
                posHalf.addCentredArc(cx, cy, R, R, 0.0f, 0.0f, kHalfPi, true);

                sg.setColour(PinkXP::sel.withAlpha(0.22f));
                sg.strokePath(arcTrack, juce::PathStrokeType(8.4f));
                sg.setColour(PinkXP::sel.withAlpha(0.68f));
                sg.strokePath(negHalf, juce::PathStrokeType(3.7f));
                sg.setColour((hasSec ? secArc : PinkXP::accent2).interpolatedWith(PinkXP::pink300, hasSec ? 0.25f : 0.40f).withAlpha(0.68f));
                sg.strokePath(posHalf, juce::PathStrokeType(3.7f));
                sg.setColour(PinkXP::pink200.interpolatedWith(juce::Colours::white, 0.55f).withAlpha(0.92f));
                sg.strokePath(arcTrack, juce::PathStrokeType(1.3f));

                const float rIn = R * 0.72f;
                if (rIn >= 8.0f)
                {
                    sg.setColour(PinkXP::sel.withAlpha(0.22f));
                    constexpr int segs = 64;
                    for (int s = 0; s < segs; s += 2)
                    {
                        const float th0 = juce::MathConstants<float>::pi * (float) s / (float) segs;
                        const float th1 = juce::MathConstants<float>::pi * (float) (s + 1) / (float) segs;
                        sg.drawLine(cx - std::cos(th0) * rIn, cy - std::sin(th0) * rIn,
                                    cx - std::cos(th1) * rIn, cy - std::sin(th1) * rIn, 0.8f);
                    }
                }

                const float minorVals[4] = { -0.75f, -0.25f, 0.25f, 0.75f };
                sg.setColour(PinkXP::sel.withAlpha(0.45f));
                for (float mv : minorVals)
                {
                    const float th = thetaFor(mv);
                    const auto p1 = pointAt(th, R - 2.6f);
                    const auto p2 = pointAt(th, R + 0.8f);
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, 0.85f);
                }
                const auto tickGlow = PinkXP::sel.withAlpha(0.28f);
                const auto tickCore = PinkXP::sel.interpolatedWith(juce::Colours::white, 0.45f).withAlpha(0.92f);
                for (auto& m : marks)
                {
                    const float th = thetaFor(m.v);
                    const auto p1 = pointAt(th, R - 4.0f);
                    const auto p2 = pointAt(th, R + 1.6f);
                    sg.setColour(tickGlow);
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, 2.8f);
                    sg.setColour(tickCore);
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, 1.1f);
                }
            }
            else if (isCrt)
            {
                juce::Path arcTrack;
                arcTrack.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, kHalfPi, true);
                sg.setColour(PinkXP::sel.withAlpha(0.22f * juce::jmax(0.4f, tokens.glowIntensity)));
                sg.strokePath(arcTrack, juce::PathStrokeType(5.2f));
                sg.setColour(PinkXP::sel.interpolatedWith(PinkXP::pink300, 0.45f).withAlpha(0.90f));
                sg.strokePath(arcTrack, juce::PathStrokeType(1.5f));
                if (R >= 16.0f)
                {
                    juce::Path subArc;
                    subArc.addCentredArc(cx, cy, R - 4.5f, R - 4.5f, 0.0f, -kHalfPi, kHalfPi, true);
                    sg.setColour(PinkXP::sel.withAlpha(0.24f));
                    sg.strokePath(subArc, juce::PathStrokeType(0.75f));
                }

                const float minorVals[4] = { -0.75f, -0.25f, 0.25f, 0.75f };
                sg.setColour(PinkXP::sel.withAlpha(0.48f));
                for (float mv : minorVals)
                {
                    const float th = thetaFor(mv);
                    const auto p1 = pointAt(th, R - 3.0f);
                    const auto p2 = pointAt(th, R + 0.5f);
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, 0.76f);
                }
                sg.setColour(PinkXP::sel.withAlpha(0.88f));
                for (auto& m : marks)
                {
                    const float th = thetaFor(m.v);
                    const auto p1 = pointAt(th, R - 5.0f);
                    const auto p2 = pointAt(th, R + 1.5f);
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, 1.1f);
                }
            }
            else
            {
                juce::Path arcTrack;
                arcTrack.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, kHalfPi, true);
                const auto trackWide = isModern ? PinkXP::pink300.withAlpha(0.24f)
                                                : PinkXP::pink300.withAlpha(0.45f);
                sg.setColour(trackWide);
                sg.strokePath(arcTrack, juce::PathStrokeType(isModern ? 3.6f : 5.6f));

                if (isModern || hasSec)
                {
                    juce::Path negHalf, posHalf;
                    negHalf.addCentredArc(cx, cy, R, R, 0.0f, -kHalfPi, 0.0f, true);
                    posHalf.addCentredArc(cx, cy, R, R, 0.0f, 0.0f, kHalfPi, true);
                    sg.setColour(hasSec ? secArc.withAlpha(isModern ? 0.68f : 0.80f)
                                        : PinkXP::sel.withAlpha(0.46f));
                    sg.strokePath(negHalf, juce::PathStrokeType(isModern ? 1.3f : 1.9f));
                    sg.setColour(isModern ? PinkXP::pink400.withAlpha(0.58f) : PinkXP::pink200);
                    sg.strokePath(posHalf, juce::PathStrokeType(isModern ? 1.3f : 1.9f));
                }
                else
                {
                    sg.setColour(PinkXP::pink200);
                    sg.strokePath(arcTrack, juce::PathStrokeType(1.9f));
                }

                const auto markC = isModern ? PinkXP::ink.withAlpha(0.38f) : PinkXP::pink400;
                sg.setColour(markC);
                for (auto& m : marks)
                {
                    const float th = thetaFor(m.v);
                    const auto p1 = pointAt(th, R - (isModern ? 3.2f : 3.5f));
                    const auto p2 = pointAt(th, R + (isModern ? 1.0f : 1.2f));
                    sg.drawLine(p1.x, p1.y, p2.x, p2.y, isModern ? 0.95f : 1.2f);
                }
            }

            sg.setColour (PinkXP::Millennium::Scale::axisInk (.75f));
            sg.setFont (PinkXP::getAxisFont (PinkXP::Millennium::Scale::axisSize (8.f), juce::Font::plain));
            for (auto& m : marks)
            {
                if ((R < 25.f || staticAreaDial.getWidth() < 76) && std::abs (m.v) == .5f) continue;
                const float th = thetaFor(m.v);
                const auto pOut = pointAt(th, R + 10.0f);
                const int lx = tokens.pixelSnapped ? (juce::roundToInt(pOut.x) - 12) : ((int) pOut.x - 12);
                const int ly = tokens.pixelSnapped ? (juce::roundToInt(pOut.y) - 6)  : ((int) pOut.y - 6);
                sg.drawText(y2k::tr (m.s), clampLabelRect({ lx, ly, 24, 12 }, dialSafe),
                            juce::Justification::centred, false);
            }

            sg.setColour(PinkXP::ink);
            sg.setFont(PinkXP::getFont(10.0f, juce::Font::bold));
            sg.drawText(y2k::tr ("CORR"),
                        juce::Rectangle<int>(inner.getX(), inner.getY() + 2, inner.getWidth(), 12),
                        juce::Justification::centred, false);
        }
    }

    // ---- Width 静态层（标签 + 凹槽）----
    if (! staticAreaWidth.isEmpty())
    {
        const auto row = layoutBarRow (staticAreaWidth);
        sg.setColour(labelInk);
        sg.setFont(PinkXP::getFont(9.0f, juce::Font::bold));
        sg.drawText(y2k::tr (row.labelRect.getWidth() < 36 ? "W" : "WIDTH"), row.labelRect,
                    juce::Justification::centred, false);
        PinkXP::Craft::drawPanelWell(sg, row.barRect,
                                     PinkXP::content.darker(0.05f), PinkXP::WellKind::trough);
    }

    // ---- Balance 静态层（标签 + 凹槽 + 中线）----
    if (! staticAreaBalance.isEmpty())
    {
        const auto row = layoutBarRow (staticAreaBalance);
        sg.setColour(labelInk);
        sg.setFont(PinkXP::getFont(9.0f, juce::Font::bold));
        sg.drawText(y2k::tr (row.labelRect.getWidth() < 24 ? "B" : "BAL"), row.labelRect,
                    juce::Justification::centred, false);
        const auto balBar = row.barRect;
        PinkXP::Craft::drawPanelWell(sg, balBar, PinkXP::content.darker(0.05f), PinkXP::WellKind::trough);
        const auto innerBal = balBar.reduced(2);
        if (! innerBal.isEmpty())
            PinkXP::Craft::drawGridLine(sg,
                                        (float) innerBal.getCentreX(), (float) innerBal.getY(),
                                        (float) innerBal.getCentreX(), (float) innerBal.getBottom(),
                                        true, PinkXP::pink400);
    }
}

void PhaseModule::drawStaticLayer(juce::Graphics& g, juce::Rectangle<int> contentBounds) const
{
    if (! staticLayer.isValid() || contentBounds.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    g.drawImageAt(staticLayer, contentBounds.getX(), contentBounds.getY());
}

void PhaseModule::invalidateStaticLayer()
{
    staticLayer = juce::Image();
    staticLayerContentBounds = {};
    staticLayerAppearanceGen = 0;
    staticLayerFontGen       = 0;
}
