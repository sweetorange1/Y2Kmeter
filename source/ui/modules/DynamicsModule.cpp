#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include <cmath>

#include "source/ui/modules/MeterWidgets.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/toys/ToyKit.h"
#include "source/analysis/AnalyserHub.h"

// ==========================================================
// DynamicsModule（动态模块）
// ==========================================================

juce::Colour DynamicsModule::dbToColour (float db, bool isRmsBar) const
{
    if (colorMode == y2k::palette::PaletteId::dualAccent && isRmsBar)
    {
        const bool dark = y2k::palette::isDarkSurface (PinkXP::content);
        const auto sec  = y2k::palette::synthDualSecondaryOn (PinkXP::content, dark ? 2.8f : 2.4f);
        if (db > -3.0f) return y2k::palette::meterPrimaryOn (PinkXP::content, dark ? 2.8f : 2.4f);
        if (db > -9.0f) return sec;
        return PinkXP::interpolateOkLab (sec, PinkXP::content, dark ? 0.45f : 0.48f);
    }
    return y2k::meter::dbColour (db, colorMode);
}

DynamicsModule::DynamicsModule(AnalyserHub& h)
    : ModulePanel(ModuleType::dynamics),
      hub(h)
{
    // Phase F：订阅 Dynamics + 注册 FrameListener
    hub.retain(AnalyserHub::Kind::Dynamics);
    hub.addFrameListener(this);

    setMinSize(64, 64);
    setDefaultSize(384, 256); // dynamics 6×4 大格
    setControlPanelEnabled (true);

    bPeakL.label = "PK L";
    bPeakR.label = "PK R";
    bRmsL .label = "RMS L";
    bRmsR .label = "RMS R";

    crestHist.assign ((size_t) crestHistLen, 0.0f);

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        invalidateStaticLayer();
        repaint();
    });
}

DynamicsModule::~DynamicsModule()
{
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken);
        themeSubToken = -1;
    }

    hub.removeFrameListener(this);
    hub.release(AnalyserHub::Kind::Dynamics);
}

// ----------------------------------------------------------
// 持久化 / 控制面板
// ----------------------------------------------------------
juce::ValueTree DynamicsModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");
    s.setProperty ("itemPeak",    items.peak,    nullptr);
    s.setProperty ("itemRms",     items.rms,     nullptr);
    s.setProperty ("itemDrShort", items.drShort, nullptr);
    s.setProperty ("itemDrInt",   items.drInteg, nullptr);
    s.setProperty ("itemCrest",   items.crest,   nullptr);
    s.setProperty ("itemHist",    items.hist,    nullptr);
    s.setProperty ("style",       (int) readoutStyle, nullptr);
    s.setProperty ("histSpan",    (double) histSpanSec, nullptr);
    s.setProperty ("barFloorDb",  (double) barFloorDb, nullptr);
    s.setProperty ("peakHold",    showPeakHold, nullptr);
    s.setProperty ("histStyle",   histStyle, nullptr);
    s.setProperty ("histMaxDb",   (double) histMaxDb, nullptr);
    y2k::palette::savePaletteId (s, "paletteId", colorMode);
    return s;
}

void DynamicsModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    // 缺键 = 保持当前值（构造默认 = 旧 Dynamics 外观；种子只覆盖它关心的键）
    auto getB = [&] (const char* k, bool& dst)
    {
        if (state.hasProperty (k)) dst = (bool) state.getProperty (k);
    };

    Items it = items;
    getB ("itemPeak", it.peak);       getB ("itemRms", it.rms);
    getB ("itemDrShort", it.drShort); getB ("itemDrInt", it.drInteg);
    getB ("itemCrest", it.crest);     getB ("itemHist", it.hist);
    if (! it.any()) it = Items();   // 防御：存档里全关 → 回到默认

    if (it.hist && ! items.hist)
    {
        std::fill (crestHist.begin(), crestHist.end(), 0.0f);
        crestHistWrite = 0;
        crestHistAccum = 0.0f;
        crestHistTotal = 0;
    }
    items = it;

    if (state.hasProperty ("style"))
        readoutStyle = (int) state.getProperty ("style") == 1 ? ReadoutStyle::barReadout
                                                              : ReadoutStyle::bigDigits;
    if (state.hasProperty ("histSpan"))
        histSpanSec = juce::jlimit (1.0f, kMaxSpanSec, (float) (double) state.getProperty ("histSpan"));
    if (state.hasProperty ("barFloorDb"))
        barFloorDb = juce::jlimit (-72.0f, -36.0f, (float) (double) state.getProperty ("barFloorDb"));
    if (state.hasProperty ("peakHold"))
        showPeakHold = (bool) state.getProperty ("peakHold");
    if (state.hasProperty ("histStyle"))
        histStyle = juce::jlimit (0, 1, (int) state.getProperty ("histStyle"));
    if (state.hasProperty ("histMaxDb"))
        histMaxDb = juce::jlimit (15.0f, 40.0f, (float) (double) state.getProperty ("histMaxDb"));
    y2k::palette::PaletteId loadedColor = y2k::palette::PaletteId::theme;
    if (y2k::palette::loadPaletteId (state, "paletteId", loadedColor))
        colorMode = loadedColor;

    invalidateStaticLayer();
    layoutContent (getContentBounds());
    refreshControlPanel();
    repaint();
}

void DynamicsModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::toggle ("itemPeak", "Peak bars",
        "Sample-peak level bars for the left and right channel, with a slowly falling hold line.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemRms", "RMS bars",
        "Average (RMS) level bars for the left and right channel.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemDrShort", "DR short-term",
        "Dynamic range of the recent programme: loudest 20% against the average.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemDrInt", "DR integrated",
        "Dynamic range over the whole programme. Resets after a long silence.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemCrest", "Crest factor",
        "Peak minus RMS in dB right now. Low = squashed, high = punchy.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemHist", "Crest history graph",
        "Scrolling graph of the crest factor over time.").in ("Show"));

    out.push_back (ParamDef::choice ("barFloorDb", "Meter floor",
        { "-72 dB", "-60 dB", "-48 dB", "-36 dB" },
        "Lowest level shown at the bottom of the Peak and RMS bars.")
        .in ("Level bars").when ([this] { return items.barCount() > 0; }));
    out.push_back (ParamDef::toggle ("peakHold", "Peak hold line",
        "Show the slowly falling peak-hold marker on the level bars.")
        .in ("Level bars").when ([this] { return items.barCount() > 0; }));

    out.push_back (ParamDef::choice ("style", "DR readout style",
        { "Big digits", "Bars + digits" },
        "Big digits: large numbers that fill the cell. Bars + digits: smaller numbers with a progress bar.")
        .in ("Style").when ([this] { return items.drCount() > 0; }));
    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
        y2k::palette::levelMeterLabels(),
        "Theme: follows active skin. Dual Accent: separates Peak vs RMS bars & Crest history in contrasting dual accents even on monochrome themes. Studio: classic broadcast green / amber / red zones.")
        .in ("Style"));

    out.push_back (ParamDef::slider ("histSpan", "History span", 1.0, kMaxSpanSec, 1.0, " s",
        "How much time the crest history graph covers.")
        .in ("History").when ([this] { return items.hist; }));
    out.push_back (ParamDef::choice ("histStyle", "History style",
        { "Filled", "Curve" },
        "Filled: shaded area under the crest curve. Curve: clean line only.")
        .in ("History").when ([this] { return items.hist; }));
    out.push_back (ParamDef::slider ("histMaxDb", "Crest max", 15.0, 40.0, 5.0, " dB",
        "Top of the vertical crest scale. Lower zooms in on squashed masters; higher fits sharp transients.")
        .in ("History").when ([this] { return items.hist; }));
}

double DynamicsModule::getParamValue (const juce::String& id) const
{
    if (id == "itemPeak")    return items.peak ? 1.0 : 0.0;
    if (id == "itemRms")     return items.rms ? 1.0 : 0.0;
    if (id == "itemDrShort") return items.drShort ? 1.0 : 0.0;
    if (id == "itemDrInt")   return items.drInteg ? 1.0 : 0.0;
    if (id == "itemCrest")   return items.crest ? 1.0 : 0.0;
    if (id == "itemHist")    return items.hist ? 1.0 : 0.0;
    if (id == "barFloorDb")
    {
        if (barFloorDb <= -66.0f) return 0.0;
        if (barFloorDb <= -54.0f) return 1.0;
        if (barFloorDb <= -42.0f) return 2.0;
        return 3.0;
    }
    if (id == "peakHold")    return showPeakHold ? 1.0 : 0.0;
    if (id == "style")       return (double) (int) readoutStyle;
    if (id == "colorMode")   return (double) y2k::palette::indexInRoster (y2k::palette::levelMeterRoster().data(), y2k::palette::kLevelMeterCount, colorMode, 0);
    if (id == "histSpan")    return (double) histSpanSec;
    if (id == "histStyle")   return (double) histStyle;
    if (id == "histMaxDb")   return (double) histMaxDb;
    return 0.0;
}

void DynamicsModule::setParamValue (const juce::String& id, double v)
{
    const bool on = v >= 0.5;
    Items it = items;

    if      (id == "itemPeak")    it.peak = on;
    else if (id == "itemRms")     it.rms = on;
    else if (id == "itemDrShort") it.drShort = on;
    else if (id == "itemDrInt")   it.drInteg = on;
    else if (id == "itemCrest")   it.crest = on;
    else if (id == "itemHist")    it.hist = on;
    else if (id == "barFloorDb")
    {
        static constexpr float kFloors[4] = { -72.0f, -60.0f, -48.0f, -36.0f };
        barFloorDb = kFloors[juce::jlimit (0, 3, juce::roundToInt (v))];
        invalidateStaticLayer();
        repaint();
        return;
    }
    else if (id == "peakHold")
    {
        showPeakHold = on;
        repaint();
        return;
    }
    else if (id == "style")
    {
        readoutStyle = juce::roundToInt (v) == 1 ? ReadoutStyle::barReadout : ReadoutStyle::bigDigits;
        invalidateStaticLayer();
        repaint();
        return;
    }
    else if (id == "colorMode")
    {
        colorMode = y2k::palette::paletteAtRoster (y2k::palette::levelMeterRoster().data(),
                                                   y2k::palette::kLevelMeterCount,
                                                   juce::roundToInt (v));
        invalidateStaticLayer();
        repaint();
        return;
    }
    else if (id == "histSpan")
    {
        histSpanSec = juce::jlimit (1.0f, kMaxSpanSec, (float) v);
        repaint();
        return;
    }
    else if (id == "histStyle")
    {
        histStyle = juce::jlimit (0, 1, juce::roundToInt (v));
        repaint();
        return;
    }
    else if (id == "histMaxDb")
    {
        histMaxDb = juce::jlimit (15.0f, 40.0f, (float) v);
        invalidateStaticLayer();
        repaint();
        return;
    }
    else return;

    if (! it.any())
        return;   // 至少保留一项，避免出现空白模块

    if (it.hist && ! items.hist)
    {
        std::fill (crestHist.begin(), crestHist.end(), 0.0f);
        crestHistWrite = 0;
        crestHistAccum = 0.0f;
        crestHistTotal = 0;
    }
    items = it;
    invalidateStaticLayer();
    layoutContent (getContentBounds());
    repaint();
}

bool DynamicsModule::drRowEnabled (int row) const noexcept
{
    return row == rowShort ? items.drShort : row == rowInteg ? items.drInteg : items.crest;
}

float DynamicsModule::drRowValue (int row) const noexcept
{
    return row == rowShort ? smoothedShortDR : row == rowInteg ? smoothedIntegDR : smoothedCrest;
}

// ----------------------------------------------------------
// onFrame —— Hub 分发器回调（UI 线程）
// ----------------------------------------------------------
void DynamicsModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this)) return;
    if (! frame.has (AnalyserHub::Kind::Dynamics)) return;

    // v2.9：使用分发器提供的高精度帧间隔
    const float dtSec = frame.dtSec;

    const auto& s = frame.dynamics;
    if (items.peak) { bPeakL.update(s.peakL, dtSec); bPeakR.update(s.peakR, dtSec); }
    if (items.rms)  { bRmsL .update(s.rmsL,  dtSec); bRmsR .update(s.rmsR,  dtSec); }

    auto smoothNum = [dtSec](float cur, float target, float a)
    {
        if (! std::isfinite(target)) target = 0.0f;
        return cur + y2k::pacing::alphaForDt (a, dtSec) * (target - cur);
    };
    smoothedShortDR = smoothNum(smoothedShortDR, s.shortDR,      0.2f);
    smoothedIntegDR = smoothNum(smoothedIntegDR, s.integratedDR, 0.05f);
    smoothedCrest   = smoothNum(smoothedCrest,   s.crest,        0.3f);

    // 带进度条读数样式的闪白 / 心跳（数值刚变化时闪一下）
    if (readoutStyle == ReadoutStyle::barReadout && items.drCount() > 0)
    {
        const float th = juce::jmax (0.05f, dtSec * y2k::pacing::kRefHz);
        for (int r = 0; r < numDrRows; ++r)
        {
            const float cur = drRowValue (r);
            if (std::abs (cur - prevDr[r]) > 0.3f * th) flash[r] = 1.0f;
            prevDr[r] = cur;
            flash[r] = juce::jmax (0.0f, flash[r] - y2k::pacing::stepForDt (0.08f, dtSec));
        }
        pulsePhase += y2k::pacing::stepForDt (0.24f, dtSec);
        while (pulsePhase > juce::MathConstants<float>::twoPi)
            pulsePhase -= juce::MathConstants<float>::twoPi;
    }

    // 历史带写入（按时间推进，帧率无关；仅历史开启时）
    if (items.hist)
    {
        crestHistAccum += dtSec * (float) kHistRate;
        int pushes = juce::jmin ((int) crestHistAccum, crestHistLen);
        crestHistAccum -= (float) (int) crestHistAccum;
        const float crestVal = juce::jlimit(0.0f, 40.0f, s.crest);
        while (pushes-- > 0)
        {
            crestHist[(size_t) crestHistWrite] = crestVal;
            crestHistWrite = (crestHistWrite + 1) % crestHistLen;
            ++crestHistTotal;
            silentCrestRun_ = (crestVal <= 0.01f) ? juce::jmin (crestHistLen + 8, silentCrestRun_ + 1) : 0;
        }
    }

    // v2.9.2：读数类模块 30Hz 重绘（数据每帧更新，仅重绘分频）
    if ((frame.tickCount & 1ull) != 0)
        return;

    const bool barsSilent = (! items.peak || (bPeakL.smoothed <= -143.5f && bPeakR.smoothed <= -143.5f
                                           && bPeakL.peakHold <= -143.5f && bPeakR.peakHold <= -143.5f))
                         && (! items.rms  || (bRmsL.smoothed  <= -143.5f && bRmsR.smoothed  <= -143.5f
                                           && bRmsL.peakHold  <= -143.5f && bRmsR.peakHold  <= -143.5f));
    const bool drSilent = (smoothedShortDR < 0.04f && smoothedIntegDR < 0.04f && smoothedCrest < 0.04f)
                       && (flash[0] <= 0.0f && flash[1] <= 0.0f && flash[2] <= 0.0f);
    const bool histSilent = (! items.hist) || (silentCrestRun_ >= crestHistLen);
    if (barsSilent && drSilent && histSilent && ! hoverActive)
    {
        const juce::uint64 curKey =
            ((juce::uint64) (uint32_t) getWidth() << 48)
            ^ ((juce::uint64) (uint32_t) getHeight() << 32)
            ^ ((juce::uint64) PinkXP::getAppearanceGeneration() * 2654435761ull)
            ^ ((juce::uint64) ((uint32_t) itemsBitmask() | ((uint32_t) readoutStyle << 10) | ((uint32_t) colorMode << 12)));
        if (settledSilentKey_ == curKey)
            return;
        settledSilentKey_ = curKey;
        repaintFrameContent();
        return;
    }

    settledSilentKey_ = 0;
    repaintFrameContent();
}

// ----------------------------------------------------------
// layoutContent —— 只排启用的区段（四项全开 = 旧 Dynamics 布局）
// ----------------------------------------------------------
void DynamicsModule::layoutContent(juce::Rectangle<int> contentBounds)
{
    areaMeters = areaDr = areaCrest = {};

    const auto content = (contentBounds.getWidth() >= 20 && contentBounds.getHeight() >= 20)
                             ? contentBounds.reduced (4)
                             : contentBounds;
    if (content.isEmpty())
        return;

    const bool hasM = items.barCount() > 0;
    const bool hasD = items.drCount() > 0;
    const bool hasH = items.hist;
    const int  n    = (hasM ? 1 : 0) + (hasD ? 1 : 0) + (hasH ? 1 : 0);
    if (n == 0) return;

    if (n == 1)
    {
        (hasM ? areaMeters : hasD ? areaDr : areaCrest) = content;
        return;
    }

    const int cw    = content.getWidth();
    const int gap   = (cw >= n * 24) ? 6 : (cw >= n * 10 ? 2 : 0);
    const int avail = juce::jmax (n, cw - gap * (n - 1));

    // 每根柱 40px（四柱 = 旧版 160px），DR 区 180px，Crest 历史至少 120px
    const int metersNominal = 40 * juce::jmax (1, items.barCount());
    const int drNominal     = 180;
    const int crestNominal  = 120;

    if (hasH)
    {
        const int leftNominal = (hasM ? metersNominal : 0) + (hasD ? drNominal : 0);
        if (avail >= leftNominal + crestNominal)
        {
            int x = content.getX();
            if (hasM)
            {
                areaMeters = content.withX (x).withWidth (metersNominal);
                x += metersNominal + gap;
            }
            if (hasD)
            {
                areaDr = content.withX (x).withWidth (drNominal);
                x += drNominal + gap;
            }
            areaCrest = content.withX (x).withRight (content.getRight());
            return;
        }

        // 窄窗口防重叠压缩：按名义权重比例瓜分 avail，确保各子区严格单调不重叠且不越出 content 边界
        const int totalWeight = juce::jmax (1, leftNominal + crestNominal);
        int mW = hasM ? juce::jmax (1, (avail * metersNominal) / totalWeight) : 0;
        int dW = hasD ? juce::jmax (1, (avail * drNominal)     / totalWeight) : 0;
        if (mW + dW >= avail)
        {
            if (hasM && hasD)
            {
                mW = juce::jmax (1, avail / 3);
                dW = juce::jmax (1, avail / 3);
            }
            else if (hasM)
            {
                mW = juce::jmax (1, avail / 2);
            }
            else if (hasD)
            {
                dW = juce::jmax (1, avail / 2);
            }
        }
        const int cW = juce::jmax (1, avail - mW - dW);

        int x = content.getX();
        if (hasM)
        {
            const int w = juce::jmin (mW, juce::jmax (0, content.getRight() - x));
            areaMeters = content.withX (x).withWidth (w);
            x += w + gap;
        }
        if (hasD)
        {
            const int w = juce::jmin (dW, juce::jmax (0, content.getRight() - x));
            areaDr = content.withX (x).withWidth (w);
            x += w + gap;
        }
        const int clampedX = juce::jmin (content.getRight(), x);
        const int remW     = juce::jmax (0, content.getRight() - clampedX);
        areaCrest = content.withX (clampedX).withWidth (juce::jmax (remW, juce::jmin (cW, remW)));
        return;
    }

    // 没有历史带：柱组与 DR 区按权重瓜分且不越界
    const int mW  = juce::jlimit (1, juce::jmax (1, avail - 1),
                                  avail * metersNominal / (metersNominal + drNominal));
    areaMeters    = content.withWidth (mW);
    const int drX = juce::jmin (content.getRight(), content.getX() + mW + gap);
    areaDr        = content.withX (drX).withRight (content.getRight());
}

// ----------------------------------------------------------
// Toybox（v3.0.0）：综合路由（Meters/DR/Crest，§8.2）
// ----------------------------------------------------------
bool DynamicsModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (areaCrest.contains (panelPos))      { out.kind = 3; out.rect = areaCrest.toFloat(); }
    else if (areaDr.contains (panelPos))    { out.kind = 2; out.rect = areaDr.toFloat(); }
    else if (areaMeters.contains (panelPos)){ out.kind = 1; out.rect = areaMeters.toFloat(); }
    else return false;
    out.pos = panelPos.toFloat();
    return true;
}

void DynamicsModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    switch (hit.kind)
    {
        case 1:
        {
            // 精确定位被点击的单根 Peak / RMS 柱体（与 drawMeterGroup 同口径）
            const int barCount = items.barCount();
            if (barCount <= 0 || areaMeters.isEmpty())
                return;
            constexpr int gap = 4;
            constexpr int labelH = 14;
            const auto barRow = areaMeters.withTrimmedBottom (labelH);
            const int barW = juce::jmax (8, (barRow.getWidth() - gap * (barCount - 1)) / barCount);
            int idx = juce::jlimit (0, barCount - 1,
                (int) std::floor ((hit.pos.x - (float) barRow.getX()) / (float) (barW + gap)));
            const juce::Rectangle<float> barRect ((float) (barRow.getX() + idx * (barW + gap)),
                                                  (float) barRow.getY(),
                                                  (float) barW,
                                                  (float) barRow.getHeight());
            const bool isRmsBar = items.rms && (! items.peak || idx >= 2);
            const juce::Colour col = isRmsBar ? PinkXP::accent2 : PinkXP::sel;
            ctx.addModuleActorCapped (makeMeterBarLaunchActor (barRect, hit.pos.y, col), 6);
            break;
        }
        case 2:
        {
            // 精确定位被点击的 DR 读数子框（兼容 bigDigits / barReadout 两种样式）
            const int n = items.drCount();
            if (n <= 0 || areaDr.isEmpty())
                return;
            juce::Rectangle<int> cell = areaDr;
            if (readoutStyle == ReadoutStyle::barReadout)
            {
                auto a = areaDr;
                const int h = juce::jmax (44, a.getHeight() / n - 3);
                for (int slot = 0; slot < n; ++slot)
                {
                    const bool last = (slot == n - 1);
                    auto c = last ? a : a.removeFromTop (h);
                    if (! last) a.removeFromTop (3);
                    if (c.contains (hit.pos.toInt()) || last) { cell = c; break; }
                }
            }
            else
            {
                const auto inner = areaDr.reduced (6);
                const int rowH = juce::jmax (1, inner.getHeight() / n);
                const int slot = juce::jlimit (0, n - 1, (int) ((hit.pos.y - (float) inner.getY()) / (float) rowH));
                cell = { inner.getX(), inner.getY() + slot * rowH, inner.getWidth(), rowH };
            }
            ctx.addModuleActorCapped (makeCompressorClampActor (cell.toFloat(), hit.pos), 6);
            break;
        }
        default:
        {
            // 采样当前 Crest 历史折线（与 drawCrestBand 同口径）供双荧光光珠冲浪
            const auto inner = areaCrest.reduced (4);
            const auto plot  = inner.withTrimmedTop (14);
            if (plot.getWidth() < 8 || plot.getHeight() < 8)
                return;

            constexpr int kBins = 96;
            std::vector<float> curveY ((size_t) kBins, (float) plot.getBottom());
            const int N = juce::jlimit (8, crestHistLen, juce::roundToInt (histSpanSec * (float) kHistRate));
            const juce::int64 winStartAbs = (juce::int64) crestHistTotal - (juce::int64) N;
            auto ringAt = [this] (juce::int64 absIdx) noexcept
            {
                if (absIdx < 0) return 0.0f;
                return crestHist[(size_t) (absIdx % (juce::int64) crestHistLen)];
            };

            const float h = (float) plot.getHeight();
            for (int i = 0; i < kBins; ++i)
            {
                const juce::int64 s0 = winStartAbs + (juce::int64) std::llround ((double) i / (double) kBins * (double) N);
                const juce::int64 s1 = juce::jmax (s0 + 1, winStartAbs + (juce::int64) std::llround ((double) (i + 1) / (double) kBins * (double) N));
                const juce::int64 a0 = juce::jmax (s0, winStartAbs);
                const juce::int64 a1 = juce::jmin (s1, (juce::int64) crestHistTotal);
                float v = 0.0f;
                for (juce::int64 a = a0; a < a1; ++a)
                    v = juce::jmax (v, ringAt (a));
                const float norm = juce::jlimit (0.0f, 1.0f, v / histMaxDb);
                curveY[(size_t) i] = (float) plot.getBottom() - norm * h;
            }
            ctx.addModuleActorCapped (makeCrestSurferActor (hit.pos, plot, curveY), 6);
            break;
        }
    }
}

// ----------------------------------------------------------
// 静态底图层缓存（面板底色 + 柱凹槽/暗格/标签 + DR 卡片底/分割线/标题/单位 + Crest 底/标题/网格）
// ----------------------------------------------------------
int DynamicsModule::itemsBitmask() const noexcept
{
    return (items.peak    ? (1 << 0) : 0)
         | (items.rms     ? (1 << 1) : 0)
         | (items.drShort ? (1 << 2) : 0)
         | (items.drInteg ? (1 << 3) : 0)
         | (items.crest   ? (1 << 4) : 0)
         | (items.hist    ? (1 << 5) : 0);
}

void DynamicsModule::invalidateStaticLayer() noexcept
{
    staticLayer_              = {};
    staticLayerBounds_        = {};
    staticLayerScale_         = 0.0f;
    staticLayerAppearanceGen_ = 0;
    staticLayerFontGen_       = 0;
    staticLayerItemsMask_     = -1;
    staticLayerStyle_         = -1;
    staticLayerFloorDb_       = 0.0f;
    staticLayerHistMaxDb_     = 0.0f;
    for (int i = 0; i < 3; ++i)
    {
        drValueCache_[i] = {};
        drValueText_[i].clear();
        drValueTime_[i]   = 0.0;
        drValueScale_[i]  = 0.0f;
        drValueColour_[i] = {};
    }
}

static void drawMeterLabel (juce::Graphics& g, const juce::String& label,
                            juce::Rectangle<int> bounds, juce::Colour ink)
{
    // Narrow columns use PL, PR, RL and RR to preserve both meter type and channel.
    const bool tight = bounds.getWidth() < PinkXP::ui (26);
    const auto display = tight ? label.substring (0, 1) + label.getLastCharacters (1) : label;
    const auto text = PinkXP::cachedStaticText (g, display, 9.0f, juce::Font::bold, ink);
    if (text.isValid() && text.textWidth <= (float) bounds.getWidth())
    {
        PinkXP::drawCachedText (g, display, bounds, juce::Justification::centred, 9.0f, juce::Font::bold, ink);
        return;
    }

    const auto shown = y2k::tr (display);
    g.setColour (ink);
    const auto font = PinkXP::fitFontToHeight (PinkXP::getFont (9.0f, juce::Font::bold),
                                              (float) bounds.getHeight());
    g.setFont (font);
    const bool shortLabel = juce::GlyphArrangement::getStringWidth (font, shown) * .45f > bounds.getWidth();
    g.drawFittedText (shortLabel ? shown.getLastCharacters (1) : shown,
                      bounds, juce::Justification::centred, 1, 0.52f);
}

// Both the cached plate and the live values must reserve the same line
// heights. A 130% typeface can be taller than the old 8px quarter-row.
static void drawDrLabel (juce::Graphics& g, const juce::String& title, juce::Rectangle<int> area,
                         juce::Colour colour)
{
    juce::Graphics::ScopedSaveState state (g);
    if (area.isEmpty() || ! g.reduceClipRegion (area)) return;
    g.setColour (colour);
    g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (9.f, juce::Font::bold), (float) area.getHeight()));
    g.drawFittedText (y2k::tr (title), area, juce::Justification::centredLeft, 1, .46f);
}

static juce::Rectangle<int> takeDrLabel (juce::Rectangle<int>& row)
{
    const int h = juce::jmin (juce::jmax (PinkXP::ui (10), 12), row.getHeight() * 2 / 5);
    const auto label = row.removeFromTop (h);
    if (row.getHeight() >= 8) row.removeFromTop (1);
    return label;
}

static int drUnitHeight (int remaining)
{
    return remaining >= juce::jmax (26, PinkXP::ui (24)) ? juce::jmin (remaining / 3, PinkXP::ui (11)) : 0;
}

void DynamicsModule::rebuildStaticLayerIfNeeded (juce::Rectangle<int> content, float scale)
{
    if (content.isEmpty() || PinkXP::isChromaKeySkin())
    {
        staticLayer_ = {};
        return;
    }

    const auto appGen    = PinkXP::getAppearanceGeneration();
    const auto fontGen   = PinkXP::getFontGeneration();
    const int  mask      = itemsBitmask();
    const int  styleInt  = (int) readoutStyle;

    if (staticLayer_.isValid()
        && staticLayerBounds_        == content
        && std::abs (staticLayerScale_ - scale) < 1.0e-3f
        && staticLayerAppearanceGen_ == appGen
        && staticLayerFontGen_       == fontGen
        && staticLayerItemsMask_     == mask
        && staticLayerStyle_         == styleInt
        && staticLayerFloorDb_       == barFloorDb
        && staticLayerHistMaxDb_     == histMaxDb
        && staticLayerColorMode_     == (int) colorMode)
    {
        return;
    }

    const int pw = juce::jmax (1, (int) std::ceil ((float) content.getWidth()  * scale));
    const int ph = juce::jmax (1, (int) std::ceil ((float) content.getHeight() * scale));
    const auto fmt = PinkXP::isTransparentBackdrop() ? juce::Image::ARGB : juce::Image::RGB;
    juce::Image img (fmt, pw, ph, fmt == juce::Image::ARGB, juce::SoftwareImageType());

    {
        juce::Graphics sg (img);
        if (fmt == juce::Image::RGB)
            sg.fillAll (PinkXP::content);
        sg.addTransform (juce::AffineTransform::translation ((float) -content.getX(),
                                                             (float) -content.getY())
                             .scaled (scale));

        PinkXP::Craft::drawPanelWell (sg, content, PinkXP::content, PinkXP::WellKind::canvas);

        const auto& tokens = PinkXP::getSkinTokens();

        // 1) 柱组静态部分：凹槽 + 暗格 + 底部标签
        if (! areaMeters.isEmpty())
        {
            const MeterBar* bars[4];
            bool barIsRms[4] = {};
            int barCount = 0;
            if (items.peak) { bars[barCount] = &bPeakL; barIsRms[barCount++] = false; bars[barCount] = &bPeakR; barIsRms[barCount++] = false; }
            if (items.rms)  { bars[barCount] = &bRmsL;  barIsRms[barCount++] = true;  bars[barCount] = &bRmsR;  barIsRms[barCount++] = true;  }

            if (barCount > 0)
            {
                const int gap    = 4;
                const int labelH = 14;
                auto barRow      = areaMeters.withTrimmedBottom (labelH);
                const int barW   = juce::jmax (8, (barRow.getWidth() - gap * (barCount - 1)) / barCount);
                const auto labelInk = PinkXP::readableInkOn (PinkXP::content);

                for (int i = 0; i < barCount; ++i)
                {
                    const juce::Rectangle<int> r (barRow.getX() + i * (barW + gap),
                                                  barRow.getY(), barW, barRow.getHeight());
                    PinkXP::Craft::drawPanelWell (sg, r, PinkXP::content.darker (0.05f), PinkXP::WellKind::trough);
                    auto inner = r.reduced (3);
                    if (inner.getWidth() > 0 && inner.getHeight() > 0)
                    {
                        const int cellH   = 4;
                        const int cellGap = (tokens.defaultCellGapPx > 1 && inner.getHeight() >= 64) ? tokens.defaultCellGapPx : 1;
                        const int step    = cellH + cellGap;
                        const int rows    = juce::jmax (1, (inner.getHeight() + cellGap) / step);
                        for (int row = 0; row < rows; ++row)
                        {
                            const float rowNorm = (float) row / (float) juce::jmax (1, rows - 1);
                            const float rowDb   = juce::jmap (rowNorm, 0.0f, 1.0f, 0.0f, barFloorDb);
                            const int   y       = inner.getY() + row * step;
                            PinkXP::Craft::drawMeterCell (sg, juce::Rectangle<int> (inner.getX(), y, inner.getWidth(), cellH),
                                                          dbToColour (rowDb, barIsRms[i]), false);
                        }
                    }

                    drawMeterLabel (sg, bars[i]->label,
                                    { r.getX(), areaMeters.getBottom() - labelH, r.getWidth(), labelH }, labelInk);
                }
            }
        }

        // 2) DR 大数字样式静态部分：卡片外壳 + 分割线 + 标题 + 单位
        if (readoutStyle == ReadoutStyle::bigDigits && ! areaDr.isEmpty() && items.drCount() > 0)
        {
            PinkXP::Craft::drawReadoutCard (sg, areaDr, PinkXP::content);
            auto inner = areaDr.reduced (8);
            if (inner.getWidth() > 0 && inner.getHeight() > 0)
            {
                const int rowH = inner.getHeight() / items.drCount();
                const auto cardInk = PinkXP::readableInkOn (PinkXP::content);

                const bool modernDividers = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
                                             || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
                const bool chromeDividers = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
                const bool neonDividers   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
                const bool crtDividers    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
                const bool isDarkCard     = PinkXP::content.getPerceivedBrightness() < 0.45f;

                static const char* titles[numDrRows] = { "DR SHORT", "DR INTEG", "CREST" };
                int slot = 0;
                for (int r = 0; r < numDrRows; ++r)
                {
                    if (! drRowEnabled (r))
                        continue;

                    if (slot > 0)
                    {
                        if (PinkXP::Millennium::enabled() && ! tokens.isChromaKey)
                            PinkXP::Millennium::drawDivider (sg, { inner.getX(), inner.getY() + slot * rowH - 2,
                                inner.getWidth(), 2 }, PinkXP::content);
                        else if (chromeDividers)
                        {
                            const int divY = inner.getY() + slot * rowH - 2;
                            sg.setColour (PinkXP::dark.withAlpha (isDarkCard ? 0.52f : 0.30f));
                            sg.fillRect (inner.getX(), divY, inner.getWidth(), 1);
                            sg.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                                    .withAlpha (isDarkCard ? 0.22f : 0.62f));
                            sg.fillRect (inner.getX(), divY + 1, inner.getWidth(), 1);
                        }
                        else if (neonDividers)
                        {
                            const int divY = inner.getY() + slot * rowH - 1;
                            sg.setColour (PinkXP::sel.withAlpha (0.18f));
                            sg.fillRect (inner.getX(), divY - 1, inner.getWidth(), 3);
                            sg.setColour (PinkXP::sel.withAlpha (0.58f));
                            sg.fillRect (inner.getX(), divY, inner.getWidth(), 1);
                        }
                        else if (crtDividers)
                        {
                            const int divY = inner.getY() + slot * rowH - 1;
                            sg.setColour (PinkXP::sel.withAlpha (0.44f));
                            sg.fillRect (inner.getX(), divY, inner.getWidth(), 1);
                            sg.fillRect (inner.getCentreX(), divY - 1, 1, 3);
                        }
                        else if (modernDividers)
                        {
                            const float divY = (float) (inner.getY() + slot * rowH) - 1.0f;
                            PinkXP::Craft::drawGridLine (sg, (float) inner.getX(), divY,
                                                         (float) inner.getRight(), divY,
                                                         false, PinkXP::ink);
                        }
                    }

                    juce::Rectangle<int> row (inner.getX(), inner.getY() + slot * rowH,
                                              inner.getWidth(), rowH);
                    drawDrLabel (sg, titles[r], takeDrLabel (row), cardInk.withAlpha (.85f));
                    const int unitH = drUnitHeight (row.getHeight());
                    if (unitH > 0)
                    {
                        auto unitRect = row.removeFromBottom (unitH);
                        sg.setColour (cardInk.withAlpha (0.75f));
                        sg.setFont (PinkXP::getAxisFont (9.0f, juce::Font::plain));
                        sg.drawText (y2k::tr ("dB"), unitRect, juce::Justification::topLeft, false);
                    }
                    ++slot;
                }
            }
        }

        // 3) Crest 历史静态部分：内部卡片 + 标题 + 水平网格线 + Chrome/CRT 边缘刻齿
        if (! areaCrest.isEmpty() && items.hist)
        {
            PinkXP::Craft::drawPanelWell (sg, areaCrest, PinkXP::content, PinkXP::WellKind::card);
            auto inner = areaCrest.reduced (6, 5);
            if (inner.getWidth() > 4 && inner.getHeight() > 4)
            {
                const float titleAlpha = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio) ? 0.72f : 0.90f;
                drawDrLabel (sg, "CREST HISTORY", inner.withHeight (12), PinkXP::ink.withAlpha (titleAlpha));

                auto plot = inner.withTrimmedTop (14);
                if (! plot.isEmpty())
                {
                    const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
                    const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
                    const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
                    const int  maxTick  = (int) std::round (histMaxDb);
                    for (int db = 0; db <= maxTick; db += 10)
                    {
                        const float t     = 1.0f - (float) db / histMaxDb;
                        const float y     = (float) plot.getY() + std::round (t * (float) plot.getHeight());
                        const bool  major = (db == 0 || db == 20 || db == 40);
                        PinkXP::Craft::drawGridLine (sg, (float) plot.getX(), y, (float) plot.getRight(), y,
                                                     major, (isNeon || isCrt) ? PinkXP::sel : PinkXP::pink500);
                        if ((isChrome || isCrt) && major)
                        {
                            sg.setColour (isCrt ? PinkXP::sel.withAlpha (0.65f) : PinkXP::ink.withAlpha (0.45f));
                            sg.fillRect (plot.getX(), (int) y, 3, 1);
                            if (isCrt)
                                sg.fillRect (plot.getRight() - 3, (int) y, 3, 1);
                        }
                    }
                }
            }
        }
    }

    staticLayer_              = std::move (img);
    staticLayerBounds_        = content;
    staticLayerScale_         = scale;
    staticLayerAppearanceGen_ = appGen;
    staticLayerFontGen_       = fontGen;
    staticLayerItemsMask_     = mask;
    staticLayerStyle_         = styleInt;
    staticLayerFloorDb_       = barFloorDb;
    staticLayerHistMaxDb_     = histMaxDb;
    staticLayerColorMode_     = (int) colorMode;
}

// ----------------------------------------------------------
// paintContent
// ----------------------------------------------------------
void DynamicsModule::paintContent(juce::Graphics& g, juce::Rectangle<int> content)
{
    const bool chromaKey = PinkXP::isChromaKeySkin();
    bool hasStatic = false;
    if (! chromaKey && ! PinkXP::isInteractiveWindowResizeActive())
    {
        const float rawScale = (float) g.getInternalContext().getPhysicalPixelScaleFactor();
        const float scale    = juce::jlimit (0.5f, 4.0f, std::round (rawScale * 100.0f) * 0.01f);
        rebuildStaticLayerIfNeeded (content, scale);
        if (staticLayer_.isValid())
        {
            hasStatic = true;
            juce::Graphics::ScopedSaveState ss (g);
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            if (std::abs (scale - 1.0f) < 1.0e-3f)
            {
                g.drawImageAt (staticLayer_, content.getX(), content.getY(), false);
            }
            else
            {
                const float sx = std::round ((float) content.getX() * scale) / scale;
                const float sy = std::round ((float) content.getY() * scale) / scale;
                g.drawImageTransformed (staticLayer_,
                                        juce::AffineTransform::scale (1.0f / scale).translated (sx, sy),
                                        false);
            }
        }
        else
        {
            PinkXP::Craft::drawPanelWell (g, content, PinkXP::content, PinkXP::WellKind::canvas);
        }
    }
    else if (! chromaKey)
    {
        // 交互缩放省略缓存层，仍须覆盖柱间和表头文字下方的底色。
        g.setColour (PinkXP::content);
        g.fillRect (content);
    }
    else if (PinkXP::isGreenScreenBackdrop())
    {
        g.setColour (PinkXP::chromaKeyGreen());
        g.fillRect (content);
    }

    drawMeterGroup(g, areaMeters, hasStatic);
    if (readoutStyle == ReadoutStyle::barReadout) drawDrReadouts (g, areaDr);
    else                                          drawDrBigDigits (g, areaDr, hasStatic);
    drawCrestBand (g, areaCrest, hasStatic);

    // 鼠标悬停标尺（Crest 历史带）
    if (hoverActive)
        drawHoverRuler(g);
}

void DynamicsModule::mouseMove(const juce::MouseEvent& e)
{
    ModulePanel::mouseMove(e);

    const auto pos    = e.getPosition();
    const bool inside = items.hist && areaCrest.contains(pos) && ! getControlDrawerBounds().contains (pos);
    if (inside != hoverActive || (inside && pos != hoverPos))
    {
        hoverActive = inside;
        hoverPos    = pos;
        repaintHover (areaCrest);
    }
}

void DynamicsModule::mouseExit(const juce::MouseEvent& e)
{
    ModulePanel::mouseExit(e);
    if (hoverActive)
    {
        hoverActive = false;
        // 标尺只画在 Crest 历史带内，擦除只需失效该区域（不走浮动态限流）
        repaint (areaCrest);
    }
}

void DynamicsModule::drawHoverRuler(juce::Graphics& g)
{
    if (!hoverActive)
        return;

    // Crest 历史带内部绘图区（与 drawCrestBand 一致）
    const auto inner = areaCrest.reduced(4);
    const auto plot  = inner.withTrimmedTop(14);
    if (plot.isEmpty() || !plot.contains(hoverPos))
        return;

    // X → 相对时间（最右=当前，负=过去；横轴跨度 = 历史跨度参数）
    const float t = (float)(hoverPos.x - plot.getX())
                  / juce::jmax(1, plot.getWidth());
    const float timeSec = (t - 1.0f) * histSpanSec;

    // Y → crest 值（0 ~ histMaxDb dB）
    const float norm = juce::jlimit(0.0f, 1.0f,
        (float)(plot.getBottom() - hoverPos.y) / juce::jmax(1, plot.getHeight()));
    const float crestDb = norm * histMaxDb;

    const juce::String readout = juce::String(timeSec, 1) + " s  "
                               + juce::String(crestDb, 1) + " dB";
    PinkXP::drawHoverRuler(g, plot, hoverPos, readout);
}

// ----------------------------------------------------------
// 柱组（按启用项取 PK L/R、RMS L/R）
// ----------------------------------------------------------
void DynamicsModule::drawMeterGroup(juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticLayer) const
{
    if (area.isEmpty()) return;

    const MeterBar* bars[4];
    bool barIsRms[4] = {};
    int barCount = 0;
    if (items.peak) { bars[barCount] = &bPeakL; barIsRms[barCount++] = false; bars[barCount] = &bPeakR; barIsRms[barCount++] = false; }
    if (items.rms)  { bars[barCount] = &bRmsL;  barIsRms[barCount++] = true;  bars[barCount] = &bRmsR;  barIsRms[barCount++] = true;  }
    if (barCount == 0) return;

    const int gap = 4;
    const int labelH = 14;

    auto barRow = area.withTrimmedBottom(labelH);
    const int barW = juce::jmax(8, (barRow.getWidth() - gap * (barCount - 1)) / barCount);

    const auto labelInk = PinkXP::isChromaKeySkin()
                              ? PinkXP::ink
                              : PinkXP::readableInkOn (PinkXP::content);
    for (int i = 0; i < barCount; ++i)
    {
        juce::Rectangle<int> r(barRow.getX() + i * (barW + gap),
                               barRow.getY(), barW, barRow.getHeight());
        drawSingleBar(g, r, *bars[i], barIsRms[i], hasStaticLayer);

        if (! hasStaticLayer)
            drawMeterLabel (g, bars[i]->label,
                            { r.getX(), area.getBottom() - labelH, r.getWidth(), labelH }, labelInk);
    }
}

void DynamicsModule::drawSingleBar(juce::Graphics& g, juce::Rectangle<int> r, const MeterBar& bar, bool isRmsBar, bool hasStaticLayer) const
{
    const auto& tokens = PinkXP::getSkinTokens();
    if (! hasStaticLayer)
        PinkXP::Craft::drawPanelWell (g, r, PinkXP::content.darker (0.05f), PinkXP::WellKind::trough);
    auto inner = r.reduced(3);
    if (inner.getWidth() <= 0 || inner.getHeight() <= 0) return;

    const int cellH   = 4;
    const int cellGap = (tokens.defaultCellGapPx > 1 && inner.getHeight() >= 64) ? tokens.defaultCellGapPx : 1;
    const int step    = cellH + cellGap;
    const int rows    = juce::jmax(1, (inner.getHeight() + cellGap) / step);

    const float norm = dbToNorm(bar.smoothed);
    const int litRows = (int) std::round(norm * rows);

    if (hasStaticLayer || tokens.isChromaKey)
    {
        // 静态层已绘制暗格，绿幕/透明跳过暗格 → 仅绘制点亮格，零双画
        const int firstLitRow = juce::jmax (0, rows - litRows);
        for (int row = firstLitRow; row < rows; ++row)
        {
            const float rowNorm = (float) row / (float) juce::jmax(1, rows - 1);
            const float rowDb   = juce::jmap(rowNorm, 0.0f, 1.0f, 0.0f, barFloorDb);
            const int y = inner.getY() + row * step;
            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (inner.getX(), y, inner.getWidth(), cellH),
                                          dbToColour (rowDb, isRmsBar), true);
        }
    }
    else
    {
        for (int row = 0; row < rows; ++row)
        {
            const float rowNorm = (float) row / (float) juce::jmax(1, rows - 1);
            const float rowDb   = juce::jmap(rowNorm, 0.0f, 1.0f, 0.0f, barFloorDb);
            const bool  lit     = (rows - 1 - row) < litRows;
            const int y = inner.getY() + row * step;
            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (inner.getX(), y, inner.getWidth(), cellH),
                                          dbToColour (rowDb, isRmsBar), lit);
        }
    }

    // 峰值保持线
    if (showPeakHold)
    {
        const float peakNorm = dbToNorm(bar.peakHold);
        const int   peakY = inner.getBottom() - (int) std::round(peakNorm * inner.getHeight());
        if (peakY >= inner.getY() && peakY <= inner.getBottom())
        {
            const auto monoPeak = dbToColour(bar.peakHold, isRmsBar).brighter(0.2f);
            const auto peakCol  = y2k::palette::levelMeterAccentCap (colorMode, monoPeak);
            const juce::Rectangle<int> peakRect (inner.getX(), peakY - 1, inner.getWidth(), 2);
            if (tokens.peakCapGlow && ! PinkXP::isGreenScreenBackdrop())
            {
                g.setColour (peakCol.withAlpha (0.28f));
                g.fillRect (peakRect.expanded (1));
            }
            g.setColour (peakCol);
            if (PinkXP::Millennium::enabled())
                PinkXP::Millennium::drawPeakCap (g, peakRect, peakCol);
            else if (! tokens.hardPixelSteps && tokens.barCellRadius > 0.5f)
            {
                g.fillRoundedRectangle (peakRect.toFloat(), juce::jmin (1.0f, tokens.barCellRadius * 0.5f));
                if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass && ! PinkXP::isGreenScreenBackdrop())
                {
                    g.setColour (juce::Colours::white.withAlpha (0.48f));
                    g.fillRect ((float) peakRect.getX() + 0.5f, (float) peakRect.getY(),
                                juce::jmax (1.0f, (float) peakRect.getWidth() - 1.0f), 1.0f);
                }
                else if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
                {
                    g.setColour (PinkXP::Craft::adaptiveNeonCore (peakCol, 0.52f));
                    g.fillRect (peakRect.getX() + 1, peakRect.getY(), juce::jmax (1, peakRect.getWidth() - 2), 1);
                }
            }
            else
            {
                g.fillRect (peakRect);
                if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome
                    || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                {
                    g.setColour (PinkXP::Craft::adaptiveNeonCore (peakCol, 0.48f));
                    g.fillRect (peakRect.getX(), peakRect.getY(), peakRect.getWidth(), 1);
                }
            }
        }
    }

    PinkXP::Craft::drawCanvasFinishOverlay (g, r.reduced (2));
}

// ----------------------------------------------------------
// DR 面板·大数字样式（旧 Dynamics）：启用行等分高度
// ----------------------------------------------------------
void DynamicsModule::drawDrBigDigits(juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticLayer) const
{
    if (area.isEmpty() || items.drCount() == 0) return;

    if (! hasStaticLayer)
        PinkXP::Craft::drawReadoutCard (g, area, PinkXP::content);

    auto inner = area.reduced(8);
    if (inner.getWidth() <= 0 || inner.getHeight() <= 0) return;

    const int rowH = inner.getHeight() / items.drCount();

    const auto cardInk  = PinkXP::readableInkOn (PinkXP::content);
    const auto valueCol = PinkXP::Craft::readableAccentOn (PinkXP::pink600, PinkXP::content, 4.5f);
    const float curScale = juce::jlimit (0.5f, 4.0f,
        std::round ((float) g.getInternalContext().getPhysicalPixelScaleFactor() * 100.0f) * 0.01f);

    auto drawRow = [&](int slot, int rowIdx, const juce::String& title, float value,
                       const juce::String& unit, float big)
    {
        juce::Rectangle<int> row(inner.getX(), inner.getY() + slot * rowH,
                                 inner.getWidth(), rowH);

        // ① 标题：窄面板下按行宽压缩（静态层已绘制时直接跳过，仅切掉顶部高度保持排版一致）
        const auto titleRect = takeDrLabel (row);
        if (! hasStaticLayer)
            drawDrLabel (g, title, titleRect, cardInk.withAlpha (.85f));

        const int unitH = drUnitHeight (row.getHeight());
        auto unitRect = (unitH > 0) ? row.removeFromBottom(unitH) : juce::Rectangle<int>();

        // Reserve clear space above the next row's divider at small UI scales.
        if (unitH == 0 && row.getHeight() >= 10) row.removeFromBottom (3);

        // ③ 数值：整行宽度都可用来画大数字，字号按可用宽度收缩（样本 "88.8" 保证稳定）
        const juce::String numText = juce::String(value, 1);

        float px = big;
        {
            const juce::Font probeFont = PinkXP::getAxisFont(px, juce::Font::bold);
            const float needW = juce::jmax(probeFont.getStringWidthFloat(y2k::tr ("88.8")),
                                           probeFont.getStringWidthFloat(y2k::tr (numText)));
            if (needW > 1.0f && needW > (float) row.getWidth())
                px *= (float) row.getWidth() / needW;
        }
        px = juce::jmin(px, (float) juce::jmax(6, row.getHeight() - 2));
        {
            const auto hProbe = PinkXP::getAxisFont (px, juce::Font::bold);
            const float maxH  = (float) juce::jmax (6, row.getHeight());
            if (hProbe.getHeight() > maxH && hProbe.getHeight() > 0.0f)
                px *= maxH / hProbe.getHeight();
        }
        px = juce::jmax(6.0f, px);

        const auto sizeKey = juce::String (px, 2) + "|";
        const juce::String cacheKey = sizeKey + numText;
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        const bool mustRebuild = ! drValueCache_[rowIdx].isValid()
                              || ! drValueText_[rowIdx].startsWith (sizeKey)
                              || std::abs (drValueScale_[rowIdx] - curScale) > 1.0e-3f
                              || drValueColour_[rowIdx] != valueCol;
        const bool throttledChange = (cacheKey != drValueText_[rowIdx])
                                  && (nowMs - drValueTime_[rowIdx] >= 100.0);
        if (mustRebuild || throttledChange)
        {
            drValueText_[rowIdx]   = cacheKey;
            drValueTime_[rowIdx]   = nowMs;
            drValueScale_[rowIdx]  = curScale;
            drValueColour_[rowIdx] = valueCol;
            drValueCache_[rowIdx]  = y2k::meter::rasterizeLocalText (
                g, numText, px, juce::Font::bold, valueCol, true, true);
        }

        {
            juce::Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (row);

            const auto& numImg = drValueCache_[rowIdx];
            if (numImg.isValid())
            {
                g.setOpacity (1.0f);
                numImg.drawAt (g,
                               (float) row.getX(),
                               (float) (row.getY() + juce::jmax(0, (row.getHeight() - numImg.getHeight()) / 2)));
            }
            else
            {
                g.setColour(valueCol);
                g.setFont(PinkXP::getAxisFont(px, juce::Font::bold));
                g.drawText(y2k::tr (numText), row, juce::Justification::centredLeft, false);
            }
        }

        // ④ 单位（静态层已绘制时跳过）
        if (hasStaticLayer || unitRect.isEmpty())
            return;

        const auto unitImg = PinkXP::cachedStaticText (
            g, unit, 9.0f, juce::Font::plain, cardInk.withAlpha(0.75f),
            juce::Colours::transparentBlack, true);
        if (unitImg.isValid())
            unitImg.drawAt (g, (float) unitRect.getX(), (float) unitRect.getY());
        else
        {
            g.setColour(cardInk.withAlpha(0.75f));
            g.setFont(PinkXP::getAxisFont(9.0f, juce::Font::plain));
            g.drawText(y2k::tr (unit), unitRect, juce::Justification::topLeft, false);
        }
    };

    const auto& cardTokens = PinkXP::getSkinTokens();
    const bool modernDividers = (cardTokens.frameStyle == PinkXP::FrameStyle::modernStudio
                                 || cardTokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool chromeDividers = (cardTokens.frameStyle == PinkXP::FrameStyle::machinedChrome
                                 && ! cardTokens.isChromaKey);
    const bool neonDividers   = (cardTokens.frameStyle == PinkXP::FrameStyle::neonTube
                                 && ! cardTokens.isChromaKey);
    const bool crtDividers    = (cardTokens.frameStyle == PinkXP::FrameStyle::crtPhosphor
                                 && ! cardTokens.isChromaKey);
    const bool isDarkCard     = PinkXP::content.getPerceivedBrightness() < 0.45f;

    static const char* titles[numDrRows] = { "DR SHORT", "DR INTEG", "CREST" };
    int slot = 0;
    for (int r = 0; r < numDrRows; ++r)
    {
        if (! drRowEnabled (r))
            continue;
        if (! hasStaticLayer && slot > 0)
        {
            if (PinkXP::Millennium::enabled() && ! cardTokens.isChromaKey)
                PinkXP::Millennium::drawDivider (g, { inner.getX(), inner.getY() + slot * rowH - 2,
                    inner.getWidth(), 2 }, PinkXP::content);
            else if (chromeDividers)
            {
                const int divY = inner.getY() + slot * rowH - 2;
                g.setColour (PinkXP::dark.withAlpha (isDarkCard ? 0.52f : 0.30f));
                g.fillRect (inner.getX(), divY, inner.getWidth(), 1);
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                       .withAlpha (isDarkCard ? 0.22f : 0.62f));
                g.fillRect (inner.getX(), divY + 1, inner.getWidth(), 1);
            }
            else if (neonDividers)
            {
                const int divY = inner.getY() + slot * rowH - 1;
                if (! PinkXP::isGreenScreenBackdrop())
                {
                    g.setColour (PinkXP::sel.withAlpha (0.18f));
                    g.fillRect (inner.getX(), divY - 1, inner.getWidth(), 3);
                }
                g.setColour (PinkXP::sel.withAlpha (0.58f));
                g.fillRect (inner.getX(), divY, inner.getWidth(), 1);
            }
            else if (crtDividers)
            {
                const int divY = inner.getY() + slot * rowH - 1;
                g.setColour (PinkXP::sel.withAlpha (0.44f));
                g.fillRect (inner.getX(), divY, inner.getWidth(), 1);
                g.fillRect (inner.getCentreX(), divY - 1, 1, 3);
            }
            else if (modernDividers)
            {
                const float divY = (float) (inner.getY() + slot * rowH) - 1.0f;
                PinkXP::Craft::drawGridLine (g, (float) inner.getX(), divY, (float) inner.getRight(), divY,
                                             false, PinkXP::ink);
            }
        }
        drawRow (slot++, r, titles[r], drRowValue (r), "dB", 28.0f);
    }

    PinkXP::Craft::drawCanvasFinishOverlay (g, area.reduced (2));
}

// ----------------------------------------------------------
// DR 面板·带进度条读数样式（旧 Dynamics DR）：启用行垂直堆叠
// ----------------------------------------------------------
void DynamicsModule::drawDrReadouts(juce::Graphics& g, juce::Rectangle<int> area) const
{
    if (area.isEmpty() || items.drCount() == 0) return;

    auto a = area;
    const int n = items.drCount();
    const int h = juce::jmax(44, a.getHeight() / n - 3);
    auto drToNorm = [](float d) { return juce::jlimit(0.0f, 1.0f, d / 24.0f); };

    static const char* titles[numDrRows] = { "DR SHORT", "DR INTEG", "CREST" };
    int slot = 0;
    for (int r = 0; r < numDrRows; ++r)
    {
        if (! drRowEnabled (r)) continue;
        const bool last = (slot == n - 1);
        auto cell = last ? a : a.removeFromTop (h);
        y2k::meter::drawReadout (g, cell, titles[r], drRowValue (r), "dB", drToNorm (drRowValue (r)),
                                 flash[r], pulsePhase + 2.0f * (float) slot, colorMode);
        if (! last) a.removeFromTop (3);
        ++slot;
    }
}

// ----------------------------------------------------------
// Crest 历史带：取最近 span 秒，过密时按像素列取最大值
// ----------------------------------------------------------
void DynamicsModule::drawCrestBand(juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticLayer) const
{
    if (area.isEmpty() || ! items.hist) return;

    const auto& tokens = PinkXP::getSkinTokens();
    const bool isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);

    if (! hasStaticLayer)
    {
        PinkXP::Craft::drawPanelWell (g, area, PinkXP::content, PinkXP::WellKind::card);
    }
    auto inner = area.reduced(6, 5);
    if (inner.getWidth() <= 4 || inner.getHeight() <= 4) return;

    if (! hasStaticLayer && ! tokens.isChromaKey)
    {
        const float titleAlpha = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio) ? 0.72f : 0.90f;
        drawDrLabel (g, "CREST HISTORY", inner.withHeight (12), PinkXP::ink.withAlpha (titleAlpha));
    }

    auto plot = inner.withTrimmedTop(14);
    if (plot.isEmpty()) return;

    if (! hasStaticLayer)
    {
        // 刻度线：每 10 dB 一条直到 histMaxDb（静态层已烘焙时跳过）
        const int maxTick = (int) std::round(histMaxDb);
        for (int db = 0; db <= maxTick; db += 10)
        {
            const float t = 1.0f - (float) db / histMaxDb;
            const float y = (float) plot.getY() + std::round(t * (float) plot.getHeight());
            const bool major = (db == 0 || db == 20 || db == 40);
            PinkXP::Craft::drawGridLine (g, (float) plot.getX(), y, (float) plot.getRight(), y,
                                         major, (isNeon || isCrt) ? PinkXP::sel : PinkXP::pink500);
            if ((isChrome || isCrt) && major && ! tokens.isChromaKey)
            {
                g.setColour (isCrt ? PinkXP::sel.withAlpha (0.65f) : PinkXP::ink.withAlpha (0.45f));
                g.fillRect (plot.getX(), (int) y, 3, 1);
                if (isCrt)
                    g.fillRect (plot.getRight() - 3, (int) y, 3, 1);
            }
        }
    }

    const int N = juce::jlimit (8, crestHistLen, juce::roundToInt (histSpanSec * (float) kHistRate));
    const int drawN = juce::jmin (N, juce::jmax (2, juce::jmin (plot.getWidth(), 960)));
    const float w = (float) plot.getWidth();
    const float h = (float) plot.getHeight();

    // ---- 列的相位锁定（与示波器抽点是同一类问题）----
    const float samplesPerCol = (float) N / (float) drawN;
    const juce::int64 winStartAbs = (juce::int64) crestHistTotal - (juce::int64) N;
    const double colPos = (double) winStartAbs / (double) juce::jmax (1.0e-6f, samplesPerCol);
    const juce::int64 firstBin = (juce::int64) std::floor (colPos);
    const float frac = (float) (colPos - (double) firstBin);
    const float pxPerCol = w / (float) drawN;

    auto ringAt = [this] (juce::int64 absIdx) noexcept
    {
        if (absIdx < 0) return 0.0f;
        return crestHist[(size_t) (absIdx % (juce::int64) crestHistLen)];
    };

    // 全风格统一平滑抗锯齿曲线（Pixel XP 保持 0px Win95 卡片与像素网格，曲线自身不强行锯齿化）
    juce::Path path;
    bool started = false;
    for (int j = 0; j <= drawN; ++j)
    {
        const juce::int64 bin = firstBin + (juce::int64) j;
        const juce::int64 s0 = (juce::int64) std::llround ((double) bin * (double) samplesPerCol);
        const juce::int64 s1 = juce::jmax (s0 + 1, (juce::int64) std::llround ((double) (bin + 1) * (double) samplesPerCol));

        const juce::int64 a0 = juce::jmax (s0, winStartAbs);
        const juce::int64 a1 = juce::jmin (s1, (juce::int64) crestHistTotal);
        if (a1 <= a0) continue;

        float v = 0.0f;
        for (juce::int64 a = a0; a < a1; ++a)
            v = juce::jmax (v, ringAt (a));

        const float x = (float) plot.getX() + ((float) j - frac) * pxPerCol;
        const float norm = juce::jlimit(0.0f, 1.0f, v / histMaxDb);
        const float y = (float) plot.getBottom() - norm * h;

        if (! started) { path.startNewSubPath(x, y); started = true; }
        else           path.lineTo(x, y);
    }

    if (started)
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (plot);

        const bool darkCanvas = y2k::palette::isDarkSurface (PinkXP::content);
        const bool hasSec = (colorMode != y2k::palette::PaletteId::theme) || PinkXP::Craft::hasDistinctAccent2();
        const auto crestStrokeCol = (colorMode == y2k::palette::PaletteId::studio)
                                        ? (darkCanvas ? juce::Colour (0xff2bd46c) : juce::Colour (0xff1a964a))
                                        : y2k::palette::meterSecondaryOn (PinkXP::content,
                                                                          colorMode == y2k::palette::PaletteId::dualAccent,
                                                                          PinkXP::pink600, 2.7f);

        if (histStyle == 0)
        {
            juce::Path fill = path;
            fill.lineTo((float) plot.getRight(),  (float) plot.getBottom());
            fill.lineTo((float) plot.getX(),      (float) plot.getBottom());
            fill.closeSubPath();

            if (! PinkXP::isGreenScreenBackdrop()
                && (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
                    || isGlass || isChrome || isNeon || isCrt))
            {
                const auto topCol = hasSec ? crestStrokeCol
                                           : (isNeon ? PinkXP::sel : (isCrt ? PinkXP::pink500 : PinkXP::pink400));
                const auto midCol = hasSec ? crestStrokeCol : PinkXP::pink300;
                const float topA  = isNeon   ? 0.34f
                                  : isGlass  ? 0.32f
                                  : isChrome ? 0.32f
                                  : isCrt    ? 0.24f
                                             : 0.28f;
                juce::ColourGradient grad (topCol.withAlpha (topA * tokens.areaFillAlphaScale),
                                           0.0f, (float) plot.getY(),
                                           midCol.withAlpha (0.02f * tokens.areaFillAlphaScale),
                                           0.0f, (float) plot.getBottom(), false);
                if (isChrome || isGlass)
                    grad.addColour (0.45, midCol.withAlpha (0.15f * tokens.areaFillAlphaScale));
                else if (isNeon)
                    grad.addColour (0.45, (hasSec ? crestStrokeCol : PinkXP::pink400).withAlpha (0.12f * tokens.areaFillAlphaScale));
                g.setGradientFill (grad);
            }
            else
            {
                g.setColour((hasSec ? crestStrokeCol : PinkXP::pink300).withAlpha(0.26f * tokens.areaFillAlphaScale));
            }
            g.fillPath(fill);
        }

        PinkXP::Craft::drawStyledStroke (g, path, crestStrokeCol, (isChrome || isGlass) ? 1.6f : 1.5f);
        if (isChrome || (isGlass && ! PinkXP::isGreenScreenBackdrop()))
        {
            const auto glintCol = crestStrokeCol.interpolatedWith (juce::Colours::white, isGlass ? 0.68f : 0.62f)
                                                .withAlpha (PinkXP::isGreenScreenBackdrop() ? 0.60f : (isGlass ? 0.42f : 0.44f));
            g.setColour (glintCol);
            g.strokePath (path, juce::PathStrokeType (0.85f,
                                                      juce::PathStrokeType::curved,
                                                      juce::PathStrokeType::rounded),
                          juce::AffineTransform::translation (0.0f, -0.75f));
        }
    }

    PinkXP::Craft::drawCanvasFinishOverlay (g, area.reduced (2));
}
