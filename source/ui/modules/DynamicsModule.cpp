#include "source/ui/modules/ExclusiveFaces.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/MillenniumReadout.h"
#include "source/ui/modules/MillenniumScale.h"
#include "source/ui/modules/LabRenderUtils.h"
#include <cmath>

#include "source/ui/modules/MeterWidgets.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/toys/ToyKit.h"
#include "source/analysis/AnalyserHub.h"
#include "source/analysis/BandDynamics.h"

namespace
{
constexpr const char* bandFloorIds[] = { "bandLowFloor", "bandMidFloor", "bandHighFloor" };
constexpr const char* bandFloorLabels[] = { "Low band floor", "Mid band floor", "High band floor" };

bool useSpectralRamp (y2k::palette::PaletteId id) noexcept
{
    return ! y2k::palette::isThemeLinked (id) && id != y2k::palette::PaletteId::studio;
}

juce::Colour rampAccent (y2k::palette::PaletteId id, float position, float contrast)
{
    const auto surface = PinkXP::content;
    const bool light = !y2k::palette::isDarkSurface (surface);
    const auto colour = y2k::palette::samplePalette (id,position,light);
    return PinkXP::Craft::readableAccentOn (colour,surface,contrast);
}

// The cached plate, live drawing and toy hits all use the same slots.
juce::Rectangle<int> meterColumn (juce::Rectangle<int> area, int count, int index)
{
    const int stride = area.getWidth() / count;
    const int gap = stride < 2 ? 0 : juce::jlimit (1, 4, stride / 4);
    const int width = (area.getWidth() - (count - 1) * gap) / count;
    const int label = width >= 6 && area.getHeight() >= 32 ? 14 : 0;
    return { area.getX() + index * (width + gap), area.getY(), width, area.getHeight() - label };
}

juce::Rectangle<int> meterInner (juce::Rectangle<int> column)
{
    return column.reduced (juce::jmin (3, column.getWidth() / 4), juce::jmin (3, column.getHeight() / 4));
}

bool compactDigits (juce::Rectangle<int> area, int count)
{
    return area.getWidth() < 44 || area.getHeight() < 16 + count * 20;
}

juce::Rectangle<int> drCell (juce::Rectangle<int> area, int count, int slot)
{
    const int stride = area.getHeight() / count;
    const int gap = juce::jmin (3, stride / 12);
    const int y = area.getY() + stride * slot;
    return { area.getX(), y, area.getWidth(), slot + 1 == count ? area.getBottom() - y : stride - gap };
}

juce::Rectangle<int> crestInner (juce::Rectangle<int> area)
{
    return area.reduced (juce::jmin (6, area.getWidth() / 8), juce::jmin (5, area.getHeight() / 8));
}

juce::Rectangle<int> crestPlot (juce::Rectangle<int> area)
{
    const auto inner = crestInner (area);
    return inner.getWidth() >= 32 && inner.getHeight() >= 26 ? inner.withTrimmedTop (14) : inner;
}
}

struct DynamicsModule::BandState
{
    y2k::bands::BandDynamics meter;
    std::vector<y2k::bands::BandDynamics::Reading> columns;
    std::array<float,AnalyserHub::stereoHistoryBufferSize> left {}, right {};
    juce::Rectangle<int> plot;
    std::array<juce::Path,3> bars;
    std::array<juce::Colour,3> bandInk;

    juce::Rectangle<int> lane (int band) const noexcept
    {
        const int h = plot.getHeight()/3;
        return plot.withY (plot.getY()+band*h).withHeight (h).reduced (0,h>40 ? 4 : 1);
    }
};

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
    if (bands) hub.release (AnalyserHub::Kind::Spectrum);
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
    const bool customFloor = std::any_of (bandFloors.begin(),bandFloors.end(),[] (float v) { return v != -60.f; });
    if (readoutStyle == ReadoutStyle::bandEnergy || bandSpan != 4 || customFloor
        || bandLowHz != 200.f || bandHighHz != 2000.f || !bandSlow || !bandGrid)
    {
        s.setProperty ("bandSpan", bandSpan, nullptr);
        // Older builds can only show one floor. Use the low row for that fallback.
        s.setProperty ("bandFloor", (double)bandFloors[0], nullptr);
        for (size_t k=0;k<bandFloors.size();++k)
            s.setProperty (bandFloorIds[k], (double)bandFloors[k], nullptr);
        s.setProperty ("bandLowHz", (double)bandLowHz, nullptr);
        s.setProperty ("bandHighHz", (double)bandHighHz, nullptr);
        s.setProperty ("bandSlow", bandSlow, nullptr);
        s.setProperty ("bandGrid", bandGrid, nullptr);
    }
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

    const auto readBand = [&state] (const char* id, float fallback, float lo, float hi)
    {
        const float v = (float)(double) state.getProperty (id,(double)fallback);
        return std::isfinite (v) ? juce::jlimit (lo,hi,v) : fallback;
    };
    const auto prevLow = bandLowHz, prevHigh = bandHighHz;
    bandSpan = juce::roundToInt (readBand ("bandSpan",(float)bandSpan,1.f,16.f));
    if (state.hasProperty ("bandFloor"))
        bandFloors.fill (readBand ("bandFloor",-60.f,-96.f,-24.f));
    for (size_t k=0;k<bandFloors.size();++k)
        bandFloors[k] = readBand (bandFloorIds[k],bandFloors[k],-96.f,-24.f);
    bandLowHz = readBand ("bandLowHz",bandLowHz,60.f,500.f);
    bandHighHz = readBand ("bandHighHz",bandHighHz,1000.f,8000.f);
    getB ("bandSlow",bandSlow);
    getB ("bandGrid",bandGrid);
    const auto style = (int)state.getProperty ("style",(int)readoutStyle);
    if (style == 2 && bands && (prevLow != bandLowHz || prevHigh != bandHighHz)) resetBands();
    switchStyle (style == 2 ? ReadoutStyle::bandEnergy : style == 1 ? ReadoutStyle::barReadout : ReadoutStyle::bigDigits);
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
    const auto fullRange = [this] { return !bands; };
    const auto threeBands = [this] { return bands != nullptr; };
    out.push_back (ParamDef::choice ("style", "Display style",
        { "Big digits", "Bars + digits", "Band energy" },
        "Band energy shows low, mid and high RMS together. Other styles show full-range meters.")
        .in ("Style"));
    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
        y2k::palette::levelMeterLabels(),
        "Choose a spectrum palette, follow the theme or use Studio for green, amber and red level zones.")
        .in ("Style"));
    out.push_back (ParamDef::slider ("bandSpan", "History span", 1., 16., 1., " s",
        "Time shown across all three bands.").in ("Band energy").when (threeBands));
    for (size_t k=0;k<bandFloors.size();++k)
        out.push_back (ParamDef::slider (bandFloorIds[k], bandFloorLabels[k], -96., -24., 3., " dB",
            "Hide bars below this level without changing the RMS measurements.").in ("Band energy").when (threeBands));
    out.push_back (ParamDef::slider ("bandLowHz", "Low / mid split", 60., 500., 5., " Hz",
        "The low band uses a 50 ms RMS window. Mid and high use 20 ms.").in ("Band energy").when (threeBands));
    out.push_back (ParamDef::slider ("bandHighHz", "Mid / high split", 1000., 8000., 50., " Hz",
        "The upper split is limited to 45% of the sample rate.").in ("Band energy").when (threeBands));
    out.push_back (ParamDef::toggle ("bandSlow", "300 ms RMS line",
        "Compare each attack with the sustained level in the same band.").in ("Band energy").when (threeBands));
    out.push_back (ParamDef::toggle ("bandGrid", "Time grid").in ("Band energy").when (threeBands));

    out.push_back (ParamDef::toggle ("itemPeak", "Peak bars",
        "Sample-peak level bars for the left and right channel, with a slowly falling hold line.").in ("Show").when (fullRange));
    out.push_back (ParamDef::toggle ("itemRms", "RMS bars",
        "Average (RMS) level bars for the left and right channel.").in ("Show").when (fullRange));
    out.push_back (ParamDef::toggle ("itemDrShort", "DR short-term",
        "Dynamic range of the recent programme: loudest 20% against the average.").in ("Show").when (fullRange));
    out.push_back (ParamDef::toggle ("itemDrInt", "DR integrated",
        "Dynamic range over the whole programme. Resets after a long silence.").in ("Show").when (fullRange));
    out.push_back (ParamDef::toggle ("itemCrest", "Crest factor",
        "Peak minus RMS in dB right now. Low = squashed, high = punchy.").in ("Show").when (fullRange));
    out.push_back (ParamDef::toggle ("itemHist", "Crest history graph",
        "Scrolling graph of the crest factor over time.").in ("Show").when (fullRange));

    out.push_back (ParamDef::choice ("barFloorDb", "Meter floor",
        { "-72 dB", "-60 dB", "-48 dB", "-36 dB" },
        "Lowest level shown at the bottom of the Peak and RMS bars.")
        .in ("Level bars").when ([this] { return !bands && items.barCount() > 0; }));
    out.push_back (ParamDef::toggle ("peakHold", "Peak hold line",
        "Show the slowly falling peak-hold marker on the level bars.")
        .in ("Level bars").when ([this] { return !bands && items.barCount() > 0; }));

    out.push_back (ParamDef::slider ("histSpan", "History span", 1.0, kMaxSpanSec, 1.0, " s",
        "How much time the crest history graph covers.")
        .in ("History").when ([this] { return !bands && items.hist; }));
    out.push_back (ParamDef::choice ("histStyle", "History style",
        { "Filled", "Curve" },
        "Filled: shaded area under the crest curve. Curve: clean line only.")
        .in ("History").when ([this] { return !bands && items.hist; }));
    out.push_back (ParamDef::slider ("histMaxDb", "Crest max", 15.0, 40.0, 5.0, " dB",
        "Top of the vertical crest scale. Lower zooms in on squashed masters; higher fits sharp transients.")
        .in ("History").when ([this] { return !bands && items.hist; }));
}

double DynamicsModule::getParamValue (const juce::String& id) const
{
    if (id == "bandSpan") return bandSpan;
    if (id == "bandFloor") return bandFloors[0];
    for (size_t k=0;k<bandFloors.size();++k)
        if (id == bandFloorIds[k]) return bandFloors[k];
    if (id == "bandLowHz") return bandLowHz;
    if (id == "bandHighHz") return bandHighHz;
    if (id == "bandSlow") return bandSlow ? 1. : 0.;
    if (id == "bandGrid") return bandGrid ? 1. : 0.;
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
    if (!std::isfinite (v)) return;
    const bool on = v >= 0.5;
    if (id.startsWith ("band"))
    {
        if (id == "bandSpan") bandSpan = juce::roundToInt (juce::jlimit (1.,16.,v));
        else if (id == "bandFloor") bandFloors.fill ((float)juce::jlimit (-96.,-24.,v));
        else if (id == "bandSlow") bandSlow = on;
        else if (id == "bandGrid") bandGrid = on;
        else if (id == "bandLowHz" || id == "bandHighHz")
        {
            if (id == "bandLowHz") bandLowHz = (float)juce::jlimit (60.,500.,v);
            else bandHighHz = (float)juce::jlimit (1000.,8000.,v);
            if (bands) resetBands();
        }
        else
        {
            for (size_t k=0;k<bandFloors.size();++k)
                if (id == bandFloorIds[k]) bandFloors[k] = (float)juce::jlimit (-96.,-24.,v);
        }
        repaint();
        return;
    }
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
        switchStyle (static_cast<ReadoutStyle> (juce::roundToInt (juce::jlimit (0.,2.,v))));
        invalidateStaticLayer();
        layoutContent (getContentBounds());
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
// 三频动态只在启用时订阅连续双声道环形缓冲区。
// ----------------------------------------------------------
void DynamicsModule::themeExclusiveChanged()
{
    // Keep the saved ordinary choice. Only the active view owns a three-band
    // analyser, so the drawer, frame updates, hover and toys all switch together.
    switchStyle (readoutStyle);
    hoverActive = false;
    settledSilentKey_ = 0;
    invalidateStaticLayer();
}

void DynamicsModule::switchStyle (ReadoutStyle style)
{
    const bool useBands = ! isThemeExclusive() && style == ReadoutStyle::bandEnergy;
    if (style == readoutStyle && useBands == (bands != nullptr)) return;
    if (useBands)
    {
        bands = std::make_unique<BandState>();
        // Spectrum owns the continuous stereo PCM ring. The oscilloscope window
        // alone can miss samples at high sample rates or low display frame rates.
        hub.retain (AnalyserHub::Kind::Spectrum);
        resetBands();
    }
    else if (bands)
    {
        hub.release (AnalyserHub::Kind::Spectrum);
        bands.reset();
        std::fill (crestHist.begin(),crestHist.end(),0.f);
        crestHistWrite = 0;
        crestHistTotal = 0;
        crestHistAccum = 0.f;
        silentCrestRun_ = 0;
    }
    hoverActive = false;
    readoutStyle = style;
}

void DynamicsModule::resetBands()
{
    const auto total = hub.getStereoHistorySnapshot (nullptr,nullptr,0);
    bands->meter.prepare (hub.getSampleRate(),bandLowHz,bandHighHz,total,
                          juce::Time::getMillisecondCounterHiRes()*.001);
    repaintFrameContent();
}

void DynamicsModule::updateBands (const AnalyserHub::FrameSnapshot& frame)
{
    if (!frame.has (AnalyserHub::Kind::Spectrum)) return;
    auto& s = *bands;
    const double sr = hub.getSampleRate();
    if (!s.meter.validRate (sr))
    {
        if (s.meter.size() > 0) resetBands();
        return;
    }
    if (s.meter.sampleRate() != sr) resetBands();
    const auto now = juce::Time::getMillisecondCounterHiRes()*.001;
    const auto previous = s.meter.consumed();
    auto total = hub.getStereoHistorySnapshot (nullptr,nullptr,0);
    int n = 0;
    if (total != previous)
    {
        // Allow a producer block to arrive between the cheap counter read and the
        // locked copy. Ingest uses the second (coherent) count to select the tail.
        const auto delta = total >= previous ? total-previous : total;
        constexpr int cap = AnalyserHub::stereoHistoryBufferSize;
        n = (int)std::min<uint64_t> (cap,delta+4096);
        total = hub.getStereoHistorySnapshot (s.left.data(),s.right.data(),n);
    }
    // The hub already paces frames to vblank. A second 15 ms gate skips
    // alternating frames near 60 Hz and drops every other update at 120 Hz.
    if (s.meter.ingest (s.left.data(),s.right.data(),n,total,now))
        repaintFrameContent();
}

void DynamicsModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this)) return;
    if (bands) updateBands (frame);
    if (! frame.has (AnalyserHub::Kind::Dynamics)) return;

    // v2.9：使用分发器提供的高精度帧间隔
    const float dtSec = frame.dtSec;

    const auto& s = frame.dynamics;
    // Keep peak holds live while rows are hidden or the band view is active.
    bPeakL.update (s.peakL, dtSec);
    bPeakR.update (s.peakR, dtSec);
    bRmsL.update (s.rmsL, dtSec);
    bRmsR.update (s.rmsR, dtSec);

    auto smoothNum = [dtSec](float cur, float target, float a)
    {
        if (! std::isfinite(target)) target = 0.0f;
        return cur + y2k::pacing::alphaForDt (a, dtSec) * (target - cur);
    };
    smoothedShortDR = smoothNum(smoothedShortDR, s.shortDR,      0.2f);
    smoothedIntegDR = smoothNum(smoothedIntegDR, s.integratedDR, 0.05f);
    smoothedCrest   = smoothNum(smoothedCrest,   s.crest,        0.3f);

    if (bands) return; // The band meter owns its repaint.

    // 带进度条读数样式的闪白 / 心跳（数值刚变化时闪一下）
    const bool animateDrBars = ! isThemeExclusive() && readoutStyle == ReadoutStyle::barReadout && items.drCount() > 0;
    if (animateDrBars)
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

    const bool barsSilent = (! items.peak || (bPeakL.smoothed <= -143.5f && bPeakR.smoothed <= -143.5f
                                           && bPeakL.peakHold <= -143.5f && bPeakR.peakHold <= -143.5f))
                         && (! items.rms  || (bRmsL.smoothed  <= -143.5f && bRmsR.smoothed  <= -143.5f
                                           && bRmsL.peakHold  <= -143.5f && bRmsR.peakHold  <= -143.5f));
    const bool drSilent = (smoothedShortDR < 0.04f && smoothedIntegDR < 0.04f && smoothedCrest < 0.04f)
                       && (! animateDrBars || (flash[0] <= 0.0f && flash[1] <= 0.0f && flash[2] <= 0.0f));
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
    if (bands) { bands->plot = {}; return; }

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
    if (cw < 184 && content.getHeight() > cw && content.getHeight() >= n * 44)
    {
        auto remaining = content;
        const int stride = remaining.getHeight() / n;
        if (hasM) areaMeters = remaining.removeFromTop (stride).withTrimmedBottom (4);
        if (hasD) areaDr = hasH ? remaining.removeFromTop (stride).withTrimmedBottom (4) : remaining;
        if (hasH) areaCrest = remaining;
        return;
    }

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
    if (bands)
    {
        if (! bands->plot.contains (panelPos) || getControlDrawerBounds().contains (panelPos)
            || isPanelChromePointerActive() || isResizeEdgePoint (panelPos)) return false;
        for (int k = 0; k < 3; ++k)
        {
            const auto lane = bands->lane (k);
            if (lane.getWidth() < 12 || lane.getHeight() < 16 || !lane.contains (panelPos)) continue;
            out.kind = 4;
            out.id = k;
            out.rect = lane.toFloat();
            out.pos = panelPos.toFloat();
            return true;
        }
        return false;
    }
    if (areaCrest.contains (panelPos))      { out.kind = 3; out.rect = areaCrest.toFloat(); }
    else if (areaDr.contains (panelPos))    { out.kind = 2; out.rect = areaDr.toFloat(); }
    else if (areaMeters.contains (panelPos)){ out.kind = 1; out.rect = areaMeters.toFloat(); }
    else return false;
    out.pos = panelPos.toFloat();
    return true;
}

void DynamicsModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    if (bands)
    {
        if (hit.kind != 4 || hit.id < 0 || hit.id > 2 || ! isToyInteractionEnabled()
            || ctx.level() == ToyLevel::Off) return;
        // The bar actor extends four pixels past its cap. Keep that overshoot
        // inside the clicked lane and leave the labels and other bands alone.
        const auto range = bands->lane (hit.id).reduced (4).toFloat();
        if (range.getWidth() < 3 || range.getHeight() < 8) return;
        const auto width = std::min (range.getWidth(), std::clamp (range.getHeight()*.22f, 7.f, 21.f));
        const auto x = juce::jlimit (range.getX(), range.getRight()-width, hit.pos.x-width*.5f);
        ctx.addModuleActorCapped (makeMeterBarLaunchActor (range.withX (x).withWidth (width), hit.pos.y,
                                                         bands->bandInk[(size_t) hit.id]), 6);
        return;
    }
    switch (hit.kind)
    {
        case 1:
        {
            // 精确定位被点击的单根 Peak / RMS 柱体（与 drawMeterGroup 同口径）
            const int barCount = items.barCount();
            if (barCount <= 0 || areaMeters.isEmpty())
                return;
            int idx = 0;
            while (idx + 1 < barCount && hit.pos.x >= (float) meterColumn (areaMeters, barCount, idx + 1).getX())
                ++idx;
            const auto barRect = meterColumn (areaMeters, barCount, idx).toFloat();
            if (barRect.isEmpty()) return;
            const bool isRmsBar = items.rms && (! items.peak || idx >= 2);
            const auto col = useSpectralRamp (colorMode)
                ? rampAccent (colorMode,isRmsBar ? .51f : .84f,3.f)
                : (isRmsBar ? PinkXP::accent2 : PinkXP::sel);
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
            if (isThemeExclusive())
            {
                auto remaining = areaDr;
                for (int left = n; left > 0; --left)
                {
                    cell = remaining.removeFromTop (remaining.getHeight() / left);
                    if (cell.contains (hit.pos.toInt())) break;
                }
                cell = cell.reduced (1);
            }
            else if (readoutStyle == ReadoutStyle::barReadout || compactDigits (areaDr, n))
            {
                const int stride = juce::jmax (1, areaDr.getHeight() / n);
                cell = drCell (areaDr, n, juce::jlimit (0, n - 1, ((int) hit.pos.y - areaDr.getY()) / stride));
            }
            else
            {
                const auto inner = areaDr.reduced (8);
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
            const auto plot = crestPlot (areaCrest);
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
    if (bounds.isEmpty()) return;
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
                juce::Graphics::ScopedSaveState clip (sg);
                sg.reduceClipRegion (areaMeters);
                const auto labelInk = PinkXP::readableInkOn (PinkXP::content);

                for (int i = 0; i < barCount; ++i)
                {
                    const auto r = meterColumn (areaMeters, barCount, i);
                    if (r.isEmpty()) continue;
                    PinkXP::Craft::drawPanelWell (sg, r, PinkXP::content.darker (0.05f), PinkXP::WellKind::trough);
                    auto inner = meterInner (r);
                    if (inner.getWidth() > 0 && inner.getHeight() > 0)
                    {
                        const int cellH   = juce::jmin (4, inner.getHeight());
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
                                    { r.getX(), r.getBottom(), r.getWidth(), areaMeters.getBottom() - r.getBottom() }, labelInk);
                }
            }
        }

        // 2) DR 大数字样式静态部分：卡片外壳 + 分割线 + 标题 + 单位
        if (readoutStyle == ReadoutStyle::bigDigits && ! areaDr.isEmpty() && items.drCount() > 0
            && ! compactDigits (areaDr, items.drCount()))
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
            const auto inner = crestInner (areaCrest);
            if (inner.getWidth() > 4 && inner.getHeight() > 4)
            {
                const float titleAlpha = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio) ? 0.72f : 0.90f;
                const auto plot = crestPlot (areaCrest);
                if (plot.getY() > inner.getY())
                    drawDrLabel (sg, "CREST HISTORY", inner.withHeight (12), PinkXP::ink.withAlpha (titleAlpha));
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
void DynamicsModule::drawBands (juce::Graphics& g, juce::Rectangle<int> area)
{
    using Meter = y2k::bands::BandDynamics;
    using R = juce::Rectangle<int>;
    using S = juce::String;
    using C = juce::Colour;
    const auto& meter = bands->meter;
    const auto& skin = PinkXP::getSkinTokens();
    const auto canvas = PinkXP::content;
    const auto ink = PinkXP::Craft::readableAccentOn (PinkXP::ink,canvas,5.f);
    const bool dark = y2k::palette::isDarkSurface (canvas);
    const bool key = skin.isChromaKey;
    const bool plated = PinkXP::Millennium::enabled() && !key && !PinkXP::shouldHideModuleBackplate();
    const bool gridVisible = bandGrid && !key && !PinkXP::shouldHideModuleGuides();
    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (area);
    if (plated) PinkXP::Millennium::Readout::panel (g,area,canvas,PinkXP::WellKind::canvas);
    else if (!key && !PinkXP::shouldHideModuleBackplate())
        PinkXP::Craft::drawPanelWell (g,area,canvas,PinkXP::WellKind::canvas);
    else if (PinkXP::isGreenScreenBackdrop()) { g.setColour (PinkXP::chromaKeyGreen()); g.fillRect (area); }

    auto inner = area.reduced (area.getWidth()>=240 ? 7 : 3,area.getHeight()>=130 ? 6 : 2);
    bands->plot = {};
    if (inner.getWidth()<10 || inner.getHeight()<10) return;
    const int w = inner.getWidth();
    const bool wide = w>=450;
    const bool compact = w<225;
    auto axis = gridVisible && w>=165 && inner.getHeight()>=115
                    ? inner.removeFromBottom (17) : R();
    const int rowH = inner.getHeight()/3;
    const bool labels = !key && rowH>=12;
    const bool info = labels && !compact && rowH>=35;
    const int left = !labels ? 0 : w<95 ? 12 : compact ? 26 : info ? (wide ? 86 : 65) : 38;
    const int right = !labels || w<105 ? 0 : compact ? 38 : (wide ? 87 : 60);
    const auto plot = inner.withTrimmedLeft (left).withTrimmedRight (right);
    if (plot.getWidth()<5) return;
    bands->plot = plot;
    const auto stamp = [&] (const S& text, R box, C colour, float height, int align, bool caption=false)
    {
        if (key || box.getWidth()<4 || box.getHeight()<6) return;
        auto font = caption && PinkXP::Millennium::enabled()
                  ? PinkXP::instrumentFont (std::min ((float)box.getHeight(),height * PinkXP::uiScale() * 1.35f))
                  : caption ? PinkXP::captionFont (text,height) : PinkXP::getAxisFont (height);
        g.setFont (PinkXP::fitFontToHeight (font,(float)box.getHeight()));
        g.setColour (colour);
        g.drawFittedText (text,box,juce::Justification (align),1,.72f);
    };
    constexpr int leftAlign = juce::Justification::centredLeft;
    constexpr int centre = juce::Justification::centred;
    const int ticks = bandSpan*Meter::historyHz;
    const auto first = meter.size()-ticks;
    const bool hovered = !key && hoverActive && plot.contains (hoverPos);
    const int64_t cursor = hovered ? first + (int64_t)((hoverPos.x-plot.getX())*(ticks-1.)/std::max(1,plot.getWidth()-1))
                                  : meter.size()-1;
    const auto live = meter.latest();

    // The slit pattern stays fixed in device pixels. Scroll only the measured
    // power through it, on exactly the same time axis for all three rows.
    const y2k::bands::BarGrid grid (plot.getX(),plot.getWidth(),g.getInternalContext().getPhysicalPixelScaleFactor());
    auto& columns = bands->columns;
    columns.resize ((size_t)grid.count+1);
    const auto offset = meter.displayBins (columns.data(),grid.count,ticks);
    const int divisions = std::min (bandSpan,plot.getWidth()>=620 ? 8 : plot.getWidth()>=245 ? 4 : plot.getWidth()>=140 ? 2 : 1);
    if (gridVisible)
    {
        for (int j=0;j<=divisions;++j)
        {
            const auto x = plot.getX() + juce::roundToInt ((plot.getWidth()-1)*j/(double)divisions);
            if (j<divisions)
                PinkXP::Craft::drawGridLine (g,(float)x,(float)plot.getY(),(float)x,(float)plot.getBottom(),true,ink.withAlpha(.7f));
            if (!axis.isEmpty())
            {
                const double seconds = bandSpan * (j/(double)divisions-1.);
                const auto t = j==divisions ? S("LIVE") : (std::abs (seconds-std::round(seconds))<.001
                           ? S(juce::roundToInt (seconds)) : S(seconds,2).trimCharactersAtEnd ("0"))+" s";
                R box(x-25,axis.getY(),50,axis.getHeight());
                if (j==0) box.setX (plot.getX());
                if (j==divisions) box.setX (plot.getRight()-box.getWidth());
                stamp (t,box,ink.withAlpha(.84f),11.f,j==0 ? leftAlign : j==divisions ? juce::Justification::centredRight : centre);
            }
        }
    }

    const auto formatHz = [] (float hz)
    {
        if (hz<1000.f) return S(juce::roundToInt(hz));
        return S(hz*.001f,2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")+"k";
    };
    const S splitLo = formatHz (bandLowHz);
    const S splitHi = formatHz (std::min (bandHighHz,(float)meter.sampleRate()*.45f));
    const S ranges[] = { "< "+splitLo+" Hz",splitLo+" - "+splitHi,"> "+splitHi+" Hz" };
    const char* names[] = { "LOW","MID","HIGH" };
    const auto levelText = [] (float db, bool precise)
    {
        if (db<=Meter::silence+.01f) return S("--");
        return precise ? S(db,1) : S(juce::roundToInt (db));
    };
    for (int band=0;band<3;++band)
    {
        const auto k = (size_t)band;
        const int top = inner.getY()+band*rowH;
        auto row = bands->lane (band);
        if (row.getHeight()<1) continue;
        const bool dual = colorMode == y2k::palette::PaletteId::dualAccent;
        auto primary = useSpectralRamp (colorMode)
             ? y2k::palette::samplePalette (colorMode,(dark ? .40f : .28f)+.25f*band,!dark)
             : colorMode == y2k::palette::PaletteId::studio
                ? y2k::palette::levelMeterZoneColour (colorMode,band==0 ? -18.f : band==1 ? -7.f : -1.f,false)
                : y2k::palette::sampleDualPole (1.f-.5f*band,canvas,dual,3.2f);
        if (dual && band == 1 && primary.getSaturation() < .42f)
        {
            // Preserve a visible middle hue when opposing accents average to grey.
            const auto lo = y2k::palette::synthDualSecondaryOn (canvas,3.2f);
            const auto hi = y2k::palette::meterPrimaryOn (canvas,3.2f);
            if (std::max (hi.getSaturation(),lo.getSaturation()) >= .15f)
            {
                const float arc = std::remainder (hi.getHue()-lo.getHue(),1.f);
                primary = lo.withRotatedHue (arc * .5f).withBrightness (dark ? 1.f : .75f)
                            .withSaturation (dark ? .43f : .68f);
            }
        }
        const auto colour = PinkXP::Craft::readableAccentOn (primary,canvas,3.2f);
        bands->bandInk[k] = colour;
        const auto textColour = PinkXP::Craft::readableAccentOn (colour,canvas,4.5f);
        // Keep device trim outside the plot. All three bands retain the
        // same physical slits, opacity interpolation and cursor coordinates.
        if (plated && band && rowH>40)
            PinkXP::Millennium::drawDivider (g,{inner.getX(),top-1,w,2},canvas);
        if (labels)
        {
            const int captionH = info ? std::min (16,rowH/3) : 0;
            const int valueH = std::min (rowH-captionH,wide ? 25 : 20);
            const int y = top + (rowH-captionH-valueH)/2;
            auto title = S(names[k]);
            if (left<20) title = title.substring(0,1);
            auto titleArea = R(inner.getX(),y,left-2,valueH);
            if (plated && info)
            {
                PinkXP::Millennium::Scale::mark (g,(float)titleArea.getX()+3.f,
                                                 (float)titleArea.getCentreY(),textColour);
                titleArea.removeFromLeft (11);
            }
            stamp (title,titleArea,textColour,wide ? 13.f : 11.f,leftAlign,true);
            if (right)
            {
                auto digits = R(plot.getRight()+2,y,right-2,valueH);
                if (plated && info)
                {
                    // A key's reflective fill would change the background under
                    // the digits. Keep the themed lip and the same canvas as the label.
                    PinkXP::Millennium::drawFrame (g,digits,canvas,PinkXP::Millennium::Relief::recessed);
                    digits.reduce (4,2);
                }
                stamp (levelText (live.fast[k],!compact),digits,textColour,compact ? 12.f : wide ? 20.f : 16.f,centre,true);
            }
            if (info)
            {
                stamp (ranges[k],R(inner.getX(),y+valueH,left-4,captionH),ink.withAlpha(.85f),11.f,leftAlign);
                stamp ("dBFS RMS",R(plot.getRight()+2,y+valueH,right-2,captionH),ink.withAlpha(.85f),11.f,centre);
            }
        }
        juce::Graphics::ScopedSaveState rowClip (g);
        g.reduceClipRegion (row);
        if (gridVisible)
        {
            const auto y = (float)(row.getBottom()-1);
            PinkXP::Craft::drawGridLine (g,(float)row.getX(),y,(float)row.getRight(),y,true,ink);
        }
        // A JUCE Direct2D rectangle list can switch between aliased sprites and
        // antialiased rectangles for the whole row if ONE fading bar falls below
        // a device pixel. Keep all heights on a single antialiased path backend.
        auto& bars = bands->bars;
        for (auto& path : bars)
        {
            path.clear();
            path.preallocateSpace (grid.count*13);
        }
        juce::Path line;
        bool started = false;
        for (int j=0;j<grid.count;++j)
        {
            const auto pix = Meter::coverage (columns[(size_t)j],columns[(size_t)j+1],k,bandFloors[k],offset);
            const float x0 = grid.xAt (j);
            const auto h = pix.base*row.getHeight();
            const auto edge = pix.extra*row.getHeight();
            if (h>0.f) bars[0].addRectangle (x0,row.getBottom()-h,grid.barWidth(),h);
            if (edge>0.f)
                bars[pix.outgoing ? 1 : 2].addRectangle (x0,row.getBottom()-h-edge,grid.barWidth(),edge);
            if (bandSlow && pix.slow>0.f)
            {
                const auto x = x0+.5f*grid.barWidth();
                const auto y = row.getBottom()-pix.slow*row.getHeight();
                if (!started) line.startNewSubPath (x,y);
                else line.lineTo (x,y);
                started = true;
            }
            else started = false;
        }
        // Quantise once, then subtract. Together the two exposed portions
        // have exactly the same 8-bit alpha as a stationary bar at any phase.
        const int full = dark || key ? 247 : 224;
        const int incoming = juce::roundToInt (offset*full);
        const int weights[] = {full,full-incoming,incoming};
        for (size_t i=0;i<bars.size();++i)
        {
            if (bars[i].isEmpty() || weights[i]==0) continue;
            g.setColour (colour.withAlpha ((juce::uint8)weights[i]));
            g.fillPath (bars[i]);
        }
        if (!line.isEmpty())
        {
            const auto trace = useSpectralRamp (colorMode)
                ? PinkXP::Craft::readableAccentOn (y2k::palette::contourColourFor (colorMode,dark),canvas,5.f)
                : ink;
            PinkXP::Craft::drawStyledStroke (g,line,trace.withAlpha(.96f),wide ? 1.6f : 1.3f);
        }
    }

    if (hovered && cursor>=0 && plot.getWidth()>=130)
    {
        const auto read = meter.at (cursor);
        const int band = juce::jlimit (0,2,(hoverPos.y-plot.getY())/rowH);
        const auto k = (size_t)band;
        const S time ((cursor+1-meter.size())/(double)Meter::historyHz,2);
        S text = time+" s   "+S(Meter::shortMs (band))+" ms  "+levelText (read.fast[k],true);
        if (bandSlow && plot.getWidth()>245) text+="   300 ms  "+levelText(read.slow[k],true);
        PinkXP::drawHoverRuler (g,plot,hoverPos,text+" dBFS");
    }
    if (!key) PinkXP::Craft::drawCanvasFinishOverlay (g,area);
}

void DynamicsModule::paintContent(juce::Graphics& g, juce::Rectangle<int> content)
{
    if (bands) { drawBands (g,content); return; }
    const bool chromaKey = PinkXP::isChromaKeySkin();
    bool hasStatic = false;
    if (! isThemeExclusive() && ! chromaKey && ! PinkXP::isInteractiveWindowResizeActive())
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
    if (isThemeExclusive() && ! areaDr.isEmpty())
    {
        auto group = areaDr;
        const char* names[] = { "DR SHORT", "DR INTEG", "CREST" };
        int left = items.drCount();
        for (int i=0; i<numDrRows; ++i)
        {
            if (! drRowEnabled (i)) continue;
            auto row = group.removeFromTop (group.getHeight()/left--).reduced(1);
            const auto v = drRowValue(i);
            const auto ink = y2k::exclusive::pigment(dbToColour(-18.f, i==1).withAlpha(1.f),4.8f);
            const int d=juce::jmin(row.getHeight(),row.getWidth()/2);
            if(d>12) y2k::exclusive::movement (g, row.removeFromLeft (d).toFloat(), v/24.f, ink, false);
            if (row.getWidth()>30 && row.getHeight()>=20)
            {
                g.setColour(PinkXP::readableInkOn(PinkXP::content));
                g.setFont(PinkXP::getAxisFont(11.f,juce::Font::bold));
                g.drawFittedText(names[i],row.removeFromTop(juce::jmin(16,row.getHeight()/3)),juce::Justification::centred,1);
            }
            g.setColour(PinkXP::readableInkOn(PinkXP::content));
            const auto font = PinkXP::instrumentFont(juce::jlimit(8.f,30.f,(float)row.getHeight()*.78f));
            g.setFont(PinkXP::fitFontToHeight (font, (float) row.getHeight()));
            g.drawFittedText(juce::String(v,1)+(row.getWidth() >= 32 ? " dB" : ""),row,juce::Justification::centred,1,.54f);
        }
    }
    else if (readoutStyle == ReadoutStyle::barReadout || compactDigits (areaDr, items.drCount()))
        drawDrReadouts (g, areaDr);
    else
        drawDrBigDigits (g, areaDr, hasStatic);
    drawCrestBand (g, areaCrest, hasStatic);

    // 鼠标悬停标尺（Crest 历史带）
    if (hoverActive)
        drawHoverRuler(g);
}

void DynamicsModule::mouseMove(const juce::MouseEvent& e)
{
    ModulePanel::mouseMove(e);

    const auto pos    = e.getPosition();
    const bool inside = (bands ? bands->plot.contains (pos) : items.hist && areaCrest.contains(pos))
                        && ! getControlDrawerBounds().contains (pos);
    if (inside != hoverActive || (inside && pos != hoverPos))
    {
        hoverActive = inside;
        hoverPos    = pos;
        repaintHover (bands ? getContentBounds() : areaCrest);
    }
}

void DynamicsModule::mouseExit(const juce::MouseEvent& e)
{
    ModulePanel::mouseExit(e);
    if (hoverActive)
    {
        hoverActive = false;
        // 三频标尺走内容区；全频样式只需擦除 Crest 历史带。
        repaint (bands ? getContentBounds() : areaCrest);
    }
}

void DynamicsModule::drawHoverRuler(juce::Graphics& g)
{
    if (!hoverActive)
        return;

    // Crest 历史带内部绘图区（与 drawCrestBand 一致）
    const auto plot = crestPlot (areaCrest);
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
#if defined(Y2K_PETJAM_INTEGRATED)
int DynamicsModule::petJamZone (juce::Point<float> drop, juce::Rectangle<float>& region, float& value) const
{
    // Match the actual painted columns, DR cells and history graph. A drop
    // on a label or in a gutter belongs to its nearest visible neighbour.
    float best = std::numeric_limits<float>::max();
    int zone = 0;
    const auto offer = [&] (juce::Rectangle<int> rect, int id, float level)
    {
        if (rect.isEmpty()) return;
        const float distance = rect.toFloat().getConstrainedPoint (drop).getDistanceFrom (drop);
        if (distance >= best) return;
        best = distance;
        region = rect.toFloat();
        value = juce::jlimit (0.f, 1.f, level);
        zone = id;
    };
    if (bands)
    {
        const auto reading = bands->meter.latest();
        auto fallback = getContentBounds();
        for (int i = 0; i < 3; ++i)
        {
            const auto lane = bands->plot.isEmpty() ? fallback.removeFromTop (fallback.getHeight() / (3 - i))
                                                    : bands->lane (i);
            offer (lane, 10 + i, 1.f - (float) reading.fast[(size_t) i] / bandFloors[(size_t) i]);
        }
        return zone;
    }
    const float bars[] { bPeakL.smoothed, bPeakR.smoothed, bRmsL.smoothed, bRmsR.smoothed };
    const int total = items.barCount();
    for (int i = 0; i < total; ++i)
    {
        const int id = (items.peak ? 0 : 2) + i;
        offer (meterColumn (areaMeters, total, i), id + 1, dbToNorm (bars[id]));
    }
    const bool enabled[] { items.drShort, items.drInteg, items.crest };
    const float readings[] { smoothedShortDR, smoothedIntegDR, smoothedCrest };
    const int rows = items.drCount();
    auto exclusive = areaDr;
    for (int i = 0, slot = 0; i < 3; ++i)
    {
        if (! enabled[i]) continue;
        auto cell = drCell (areaDr, rows, slot);
        if (isThemeExclusive()) cell = exclusive.removeFromTop (exclusive.getHeight() / (rows - slot));
        else if (readoutStyle == ReadoutStyle::bigDigits && ! compactDigits (areaDr, rows))
            cell = drCell (areaDr.reduced (8), rows, slot);
        offer (cell, 5 + i, readings[i] / 24.f);
        ++slot;
    }
    if (! areaCrest.isEmpty())
    {
        const auto plot = crestPlot (areaCrest);
        const float x = juce::jlimit (0.f, 1.f, (drop.x - plot.getX()) / juce::jmax (1, plot.getWidth() - 1));
        const int count = juce::jlimit (8, crestHistLen, juce::roundToInt (histSpanSec * kHistRate));
        const auto index = crestHistTotal - count + juce::roundToInt (x * (count - 1));
        const float level = index >= 0 ? crestHist[(size_t) (index % crestHistLen)] : 0.f;
        offer (plot, 8 + histStyle, level / histMaxDb);
    }
    return zone;
}
#endif

void DynamicsModule::drawMeterGroup(juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticLayer) const
{
    if (area.isEmpty()) return;

    const MeterBar* bars[4];
    bool barIsRms[4] = {};
    int barCount = 0;
    if (items.peak) { bars[barCount] = &bPeakL; barIsRms[barCount++] = false; bars[barCount] = &bPeakR; barIsRms[barCount++] = false; }
    if (items.rms)  { bars[barCount] = &bRmsL;  barIsRms[barCount++] = true;  bars[barCount] = &bRmsR;  barIsRms[barCount++] = true;  }
    if (barCount == 0) return;

    juce::Graphics::ScopedSaveState clip (g);
    if (! g.reduceClipRegion (area)) return;

    const auto labelInk = PinkXP::isChromaKeySkin()
                              ? PinkXP::ink
                              : PinkXP::readableInkOn (PinkXP::content);
    for (int i = 0; i < barCount; ++i)
    {
        const auto r = meterColumn (area, barCount, i);
        if (r.isEmpty()) continue;
        drawSingleBar(g, r, *bars[i], barIsRms[i], hasStaticLayer);

        if (! hasStaticLayer)
            drawMeterLabel (g, bars[i]->label,
                            { r.getX(), r.getBottom(), r.getWidth(), area.getBottom() - r.getBottom() }, labelInk);
    }
}

void DynamicsModule::drawSingleBar(juce::Graphics& g, juce::Rectangle<int> r, const MeterBar& bar, bool isRmsBar, bool hasStaticLayer) const
{
    const auto& tokens = PinkXP::getSkinTokens();
    if (! hasStaticLayer)
        PinkXP::Craft::drawPanelWell (g, r, PinkXP::content.darker (0.05f), PinkXP::WellKind::trough);
    auto inner = meterInner (r);
    if (inner.getWidth() <= 0 || inner.getHeight() <= 0) return;

    const int cellH   = juce::jmin (4, inner.getHeight());
    const int cellGap = (tokens.defaultCellGapPx > 1 && inner.getHeight() >= 64) ? tokens.defaultCellGapPx : 1;
    const int step    = cellH + cellGap;
    const int rows    = juce::jmax(1, (inner.getHeight() + cellGap) / step);

    const float norm = dbToNorm(bar.smoothed);
    if (isThemeExclusive())
    {
        juce::Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(inner);
        g.addTransform(juce::AffineTransform::rotation(-juce::MathConstants<float>::halfPi)
            .translated((float)inner.getX(), (float)inner.getBottom()));
        const float width=(float)inner.getHeight(), height=(float)inner.getWidth();
        const auto ink = y2k::exclusive::pigment(dbToColour(bar.smoothed, isRmsBar).withAlpha (1.f), 4.5f);
        y2k::exclusive::levelTrack (g, { 0, 0, width, height }, norm, ink);
        if(showPeakHold && bar.peakHold > barFloorDb)
        {
            g.setColour(PinkXP::readableInkOn(PinkXP::content));
            g.fillRect(width*dbToNorm(bar.peakHold)-1.f,0.f,2.f,height);
        }
        return;
    }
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
    const auto valueCol = useSpectralRamp (colorMode) ? rampAccent (colorMode,.73f,4.5f)
        : PinkXP::Craft::readableAccentOn (PinkXP::pink600, PinkXP::content, 4.5f);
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

    const int n = items.drCount();
    const bool withBar = readoutStyle == ReadoutStyle::barReadout;
    const bool fullCards = withBar && area.getHeight() / n >= 47 && area.getWidth() >= PinkXP::ui (86);

    static const char* titles[numDrRows] = { "DR SHORT", "DR INTEG", "CREST" };
    int slot = 0;
    for (int r = 0; r < numDrRows; ++r)
    {
        if (! drRowEnabled (r)) continue;
        const float phase = pulsePhase + 2.0f * (float) slot;
        const auto cell = drCell (area, n, slot++);
        const float value = drRowValue (r);
        const float norm = juce::jlimit (0.f, 1.f, value / 24.f);
        if (fullCards)
        {
            y2k::meter::drawReadout (g, cell, titles[r], value, "dB", norm, flash[r], phase, colorMode);
            continue;
        }

        // Keep every value visible even when the card's fixed trim would consume a row.
        juce::Graphics::ScopedSaveState clip (g);
        if (cell.isEmpty() || ! g.reduceClipRegion (cell)) continue;
        const bool framed = cell.getHeight() >= 22 && cell.getWidth() >= 32;
        if (framed) PinkXP::Craft::drawReadoutCard (g, cell, PinkXP::content);
        auto row = framed ? cell.reduced (3) : cell;
        if (withBar && row.getWidth() >= 18 && row.getHeight() >= 16)
            y2k::meter::drawReadoutBar (g, row.removeFromBottom (6), norm, phase, colorMode);
        else if (withBar && row.getWidth() >= 120 && row.getHeight() >= 6)
            y2k::meter::drawReadoutBar (g, row.removeFromRight (row.getWidth() / 3), norm, phase, colorMode);

        const auto ink = PinkXP::readableInkOn (PinkXP::content);
        if (row.getHeight() >= 22 && row.getWidth() >= 30)
            drawDrLabel (g, titles[r], takeDrLabel (row), ink);
        else if (row.getWidth() >= 64)
            drawDrLabel (g, titles[r], row.removeFromLeft (juce::jmin (60, row.getWidth() / 2)), ink);
        else if (row.getWidth() >= 30)
            drawDrLabel (g, r == rowShort ? "S" : r == rowInteg ? "I" : "C", row.removeFromLeft (9), ink);

        const auto colour = useSpectralRamp (colorMode) ? rampAccent (colorMode, .73f, 4.5f)
            : PinkXP::Craft::readableAccentOn (PinkXP::pink600, PinkXP::content, 4.5f);
        g.setColour (colour);
        const float size = juce::jmin (18.f, (float) row.getWidth() * .44f);
        g.setFont (PinkXP::fitFontToHeight (PinkXP::getAxisFont (size, juce::Font::bold), (float) row.getHeight()));
        const auto text = juce::String (value, 1) + (row.getWidth() >= 48 ? " dB" : "");
        g.drawFittedText (text, row, juce::Justification::centred, 1, .46f);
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
    const auto inner = crestInner (area);
    if (inner.getWidth() <= 4 || inner.getHeight() <= 4) return;

    const auto plot = crestPlot (area);
    if (! hasStaticLayer && ! tokens.isChromaKey && plot.getY() > inner.getY())
    {
        const float titleAlpha = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio) ? 0.72f : 0.90f;
        drawDrLabel (g, "CREST HISTORY", inner.withHeight (12), PinkXP::ink.withAlpha (titleAlpha));
    }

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
        const auto crestStrokeCol = useSpectralRamp (colorMode) ? rampAccent (colorMode,.69f,3.2f)
                                    : (colorMode == y2k::palette::PaletteId::studio)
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
