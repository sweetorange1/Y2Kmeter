#include "source/ui/modules/ExclusiveLoudness.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/MeterWidgets.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/toys/ToyKit.h"
#include "source/analysis/AnalyserHub.h"
#include "source/steam/Y2KAchievements.h"
#include <cmath>

// ==========================================================
// LoudnessModule（响度模块）
// ==========================================================
LoudnessModule::LoudnessModule(AnalyserHub& h)
    : ModulePanel(ModuleType::loudness),
      hub(h)
{
    // 订阅 Loudness + 注册 FrameListener
    hub.retain(AnalyserHub::Kind::Loudness);
    hub.addFrameListener(this);

    setMinSize(64, 64);
    setDefaultSize(320, 256); // loudness 5×4 大格
    setControlPanelEnabled (true);

    themeSubToken = PinkXP::subscribeThemeChanged([this]()
    {
        invalidateStaticLayer();
        repaint();
    });

    barM.label = "M";
    barS.label = "S";
    barI.label = "I";
    barTpL.label = "TL";
    barTpR.label = "TR";

    rebuildBarSlots();
}

LoudnessModule::~LoudnessModule()
{
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged(themeSubToken);
        themeSubToken = -1;
    }

    // 先解绑 FrameListener（避免在析构过程中再被回调）
    hub.removeFrameListener(this);
    hub.release(AnalyserHub::Kind::Loudness);
}

// ==========================================================
// 持久化 / 控制面板
// ==========================================================
juce::ValueTree LoudnessModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");
    s.setProperty ("style",   (int) style, nullptr);
    s.setProperty ("itemM",   items.m,   nullptr);
    s.setProperty ("itemS",   items.s,   nullptr);
    s.setProperty ("itemI",   items.i,   nullptr);
    s.setProperty ("itemTp",       items.tp,  nullptr);
    s.setProperty ("itemRms",      items.rms, nullptr);
    s.setProperty ("targetLufs",   targetPreset, nullptr);
    s.setProperty ("floorDb",      (double) floorDb, nullptr);
    s.setProperty ("peakHold",     showPeakHold, nullptr);
    s.setProperty ("peakHoldSec",  (double) peakHoldSec, nullptr);
    y2k::palette::savePaletteId (s, "paletteId", colorMode);
    return s;
}

void LoudnessModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    auto getB = [&] (const char* k, bool& dst)
    {
        if (state.hasProperty (k)) dst = (bool) state.getProperty (k);
    };

    Items it = items;
    getB ("itemM", it.m); getB ("itemS", it.s); getB ("itemI", it.i);
    getB ("itemTp", it.tp); getB ("itemRms", it.rms);
    if (! it.any()) it = Items();

    items = it;
    if (state.hasProperty ("style"))
        style = (int) state.getProperty ("style") == 1 ? Style::readouts : Style::ledBars;
    if (state.hasProperty ("targetLufs"))
        targetPreset = juce::jlimit (0, 5, (int) state.getProperty ("targetLufs"));
    if (state.hasProperty ("floorDb"))
        floorDb = juce::jlimit (-72.0f, -36.0f, (float) (double) state.getProperty ("floorDb"));
    if (state.hasProperty ("peakHold"))
        showPeakHold = (bool) state.getProperty ("peakHold");
    if (state.hasProperty ("peakHoldSec"))
        peakHoldSec = juce::jlimit (0.5f, 5.0f, (float) (double) state.getProperty ("peakHoldSec"));
    y2k::palette::PaletteId loadedColor = y2k::palette::PaletteId::theme;
    if (y2k::palette::loadPaletteId (state, "paletteId", loadedColor))
        colorMode = loadedColor;

    rebuildBarSlots();
    invalidateStaticLayer();
    layoutContent (getContentBounds());
    refreshControlPanel();
    repaint();
}

void LoudnessModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("style", "Display style",
        { "LED bars", "Number readouts" },
        "LED bars: pixel meters with a dB scale. Number readouts: big numbers with a progress bar.")
        .in ("Style"));
    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
        y2k::palette::levelMeterLabels(),
        "Theme: follows active skin. Dual Accent: vivid contrasting hot zone & peak cap even on monochrome themes. Studio: classic broadcast green / amber / red zones.")
        .in ("Style"));

    out.push_back (ParamDef::toggle ("itemM", "Momentary",
        "Loudness over the last 400 ms - reacts fastest.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemS", "Short-term",
        "Loudness over the last 3 s - the usual main number.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemI", "Integrated",
        "Gated average over the whole programme. Resets after a long silence.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemTp", "True Peak",
        "Inter-sample peak (4x oversampled). LED bars show L and R, readouts show the louder one.").in ("Show"));
    out.push_back (ParamDef::toggle ("itemRms", "RMS",
        "Average level of the left and right channel. Readouts show the louder one.").in ("Show"));

    out.push_back (ParamDef::choice ("targetLufs", "Target LUFS",
        { "Off", "-23 EBU", "-16 Apple", "-14 Stream", "-9 Club", "-6 Loud" },
        "Draws a mastering loudness target reference line across LUFS meters.")
        .in ("Scale"));
    out.push_back (ParamDef::choice ("floorDb", "Meter floor",
        { "-72 dB", "-60 dB", "-48 dB", "-36 dB" },
        "Bottom of the meter scale. Higher floor zooms into mastering headroom; lower floor reveals quiet ambience.")
        .in ("Scale"));
    out.push_back (ParamDef::toggle ("peakHold", "Peak hold",
        "Show the slowly falling peak-hold marker on each LED bar.")
        .in ("Scale").when ([this] { return ! isThemeExclusive() && style == Style::ledBars; }));
    out.push_back (ParamDef::slider ("peakHoldSec", "Peak hold time", 0.5, 5.0, 0.5, " s",
        "How long the peak marker stays before falling.")
        .in ("Scale").when ([this] { return ! isThemeExclusive() && style == Style::ledBars && showPeakHold; }));
}

double LoudnessModule::getParamValue (const juce::String& id) const
{
    if (id == "style")       return (double) (int) style;
    if (id == "colorMode")   return (double) y2k::palette::indexInRoster (y2k::palette::levelMeterRoster().data(), y2k::palette::kLevelMeterCount, colorMode, 0);
    if (id == "itemM")       return items.m ? 1.0 : 0.0;
    if (id == "itemS")       return items.s ? 1.0 : 0.0;
    if (id == "itemI")       return items.i ? 1.0 : 0.0;
    if (id == "itemTp")      return items.tp ? 1.0 : 0.0;
    if (id == "itemRms")     return items.rms ? 1.0 : 0.0;
    if (id == "targetLufs")  return (double) targetPreset;
    if (id == "floorDb")
    {
        if (floorDb <= -66.0f) return 0.0;
        if (floorDb <= -54.0f) return 1.0;
        if (floorDb <= -42.0f) return 2.0;
        return 3.0;
    }
    if (id == "peakHold")    return showPeakHold ? 1.0 : 0.0;
    if (id == "peakHoldSec") return (double) peakHoldSec;
    return 0.0;
}

void LoudnessModule::setParamValue (const juce::String& id, double v)
{
    if (id == "style")
    {
        style = juce::roundToInt (v) == 1 ? Style::readouts : Style::ledBars;
        layoutContent (getContentBounds());
        repaint();
        return;
    }
    if (id == "colorMode")
    {
        colorMode = y2k::palette::paletteAtRoster (y2k::palette::levelMeterRoster().data(),
                                                   y2k::palette::kLevelMeterCount,
                                                   juce::roundToInt (v));
        invalidateStaticLayer();
        repaint();
        return;
    }
    if (id == "targetLufs")
    {
        targetPreset = juce::jlimit (0, 5, juce::roundToInt (v));
        invalidateStaticLayer();
        repaint();
        return;
    }
    if (id == "floorDb")
    {
        static constexpr float kFloors[4] = { -72.0f, -60.0f, -48.0f, -36.0f };
        floorDb = kFloors[juce::jlimit (0, 3, juce::roundToInt (v))];
        invalidateStaticLayer();
        repaint();
        return;
    }
    if (id == "peakHold")
    {
        showPeakHold = (v >= 0.5);
        repaint();
        return;
    }
    if (id == "peakHoldSec")
    {
        peakHoldSec = juce::jlimit (0.5f, 5.0f, (float) v);
        return;
    }

    const bool on = v >= 0.5;
    Items it = items;
    if      (id == "itemM")   it.m = on;
    else if (id == "itemS")   it.s = on;
    else if (id == "itemI")   it.i = on;
    else if (id == "itemTp")  it.tp = on;
    else if (id == "itemRms") it.rms = on;
    else return;

    if (! it.any())
        return;   // 至少保留一项

    items = it;
    rebuildBarSlots();
    invalidateStaticLayer();
    layoutContent (getContentBounds());
    repaint();
}

void LoudnessModule::rebuildBarSlots()
{
    slots.clear();
    if (items.m) slots.push_back ({ &barM, true });
    if (items.s) slots.push_back ({ &barS, true });
    if (items.i) slots.push_back ({ &barI, true });
    if (items.tp)
    {
        slots.push_back ({ &barTpL, false });
        slots.push_back ({ &barTpR, false });
    }
    if (items.rms)
    {
        // 开着 True Peak 时 RMS 改叫 RL / RR，避免和 TL / TR 混淆；单独 RMS 时沿用旧版的 L / R
        barRmsL.label = items.tp ? "RL" : "L";
        barRmsR.label = items.tp ? "RR" : "R";
        slots.push_back ({ &barRmsL, false });
        slots.push_back ({ &barRmsR, false });
    }
}

// ==========================================================
// onFrame —— Hub 分发器 UI 线程回调
// ==========================================================
void LoudnessModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this))
        return;
    if (! frame.has (AnalyserHub::Kind::Loudness))
        return; // 本帧 Loudness 路没有活跃

    const float dt = frame.dtSec;
    const auto& snap = frame.loudness;

    // Switching faces or temporarily disabling an item must not freeze its
    // peak hold. Advance both views from the same sample, paint only one.
    {
        const float deltaMs = dt * 1000.0f;
        const float holdMs  = peakHoldSec * 1000.0f;
        barM.update    (snap.lufsM,     deltaMs, holdMs);
        barS.update    (snap.lufsS,     deltaMs, holdMs);
        barI.update    (snap.lufsI,     deltaMs, holdMs);
        barTpL.update  (snap.truePeakL, deltaMs, holdMs);
        barTpR.update  (snap.truePeakR, deltaMs, holdMs);
        barRmsL.update (snap.rmsL,      deltaMs, holdMs);
        barRmsR.update (snap.rmsR,      deltaMs, holdMs);
    }
    {
        using namespace y2k::pacing;
        const float prev[numReadRows] = { rdValue[rM], rdValue[rS], rdValue[rI], rdValue[rTp], rdValue[rRms] };

        auto sm = [&] (float cur, float target, float a)
        {
            if (! std::isfinite (cur))    cur = -144.0f;
            if (! std::isfinite (target)) target = -144.0f;
            return cur + alphaForDt (a, dt) * (target - cur);
        };
        rdValue[rM] = sm (rdValue[rM], snap.lufsM, 0.30f);
        rdValue[rS] = sm (rdValue[rS], snap.lufsS, 0.20f);
        rdValue[rI] = sm (rdValue[rI], snap.lufsI, 0.08f);

        rmsSmoothL = sm (rmsSmoothL, snap.rmsL, 0.12f);
        rmsSmoothR = sm (rmsSmoothR, snap.rmsR, 0.12f);
        rdValue[rRms] = juce::jmax (rmsSmoothL, rmsSmoothR);

        // True Peak：短保持 + 自动回落（0.5 s 保持，之后 0.28 dB / 120Hz 帧）
        const float safeTpL = std::isfinite (snap.truePeakL) ? snap.truePeakL : -144.0f;
        const float safeTpR = std::isfinite (snap.truePeakR) ? snap.truePeakR : -144.0f;
        const float tpInstantMax = juce::jmax (safeTpL, safeTpR);
        if (! std::isfinite (rdValue[rTp]))
            rdValue[rTp] = -144.0f;
        constexpr float holdSec = framesToSec (60.0f);
        if (tpInstantMax >= rdValue[rTp] - 0.0001f)
        {
            rdValue[rTp] = tpInstantMax;
            tpHoldSec = holdSec;
        }
        else if (tpHoldSec > 0.0f)
        {
            tpHoldSec -= dt;
        }
        else
        {
            rdValue[rTp] = juce::jmax (tpInstantMax, rdValue[rTp] - stepForDt (0.28f, dt));
        }

        const float th = juce::jmax (0.05f, dt * kRefHz);
        const float thr[numReadRows] = { 0.3f, 0.3f, 0.2f, 0.3f, 0.3f };
        const float dec[numReadRows] = { 0.08f, 0.08f, 0.06f, 0.08f, 0.08f };
        for (int r = 0; r < numReadRows; ++r)
        {
            if (std::abs (rdValue[r] - prev[r]) > thr[r] * th) rdFlash[r] = 1.0f;
            rdFlash[r] = juce::jmax (0.0f, rdFlash[r] - stepForDt (dec[r], dt));
        }

        pulsePhase += stepForDt (0.24f, dt);
        while (pulsePhase > juce::MathConstants<float>::twoPi)
            pulsePhase -= juce::MathConstants<float>::twoPi;
    }

    // 成就：响度达标的判定在 AnalyserHub::dispatch()（fanout 之前统一判一次）。
    //   ⚠️ 这里不要再调用，否则会重复累计。

    if (! isThemeExclusive() && style == Style::ledBars)
    {
        bool allSettledFloor = true;
        for (const auto& s : slots)
        {
            if (s.bar->smoothed > -143.5f || s.bar->peakValue > -143.5f)
            {
                allSettledFloor = false;
                break;
            }
        }
        const juce::uint64 curKey =
            ((juce::uint64) (uint32_t) getWidth() << 48)
            ^ ((juce::uint64) (uint32_t) getHeight() << 32)
            ^ ((juce::uint64) PinkXP::getAppearanceGeneration() * 2654435761ull)
            ^ ((juce::uint64) ((uint32_t) slots.size() | ((uint32_t) targetPreset << 8) | ((uint32_t) colorMode << 12)));
        if (allSettledFloor)
        {
            if (settledSilentKey_ == curKey)
                return;
            settledSilentKey_ = curKey;
            repaintFrameContent();
            return;
        }
    }
    settledSilentKey_ = 0;
    repaintFrameContent();
}

// ==========================================================
// 值 → 柱高 / 颜色
// ==========================================================
float LoudnessModule::valueToNorm(float val) const noexcept
{
    return juce::jlimit(0.0f, 1.0f, juce::jmap(val, floorDb, 0.0f, 0.0f, 1.0f));
}

float LoudnessModule::targetLufsDb() const noexcept
{
    static constexpr float kTargets[6] = { -999.0f, -23.0f, -16.0f, -14.0f, -9.0f, -6.0f };
    return kTargets[juce::jlimit (0, 5, targetPreset)];
}

juce::Colour LoudnessModule::lufsToColour(float lufs) const noexcept { return y2k::meter::lufsColour (lufs, colorMode); }
juce::Colour LoudnessModule::dbToColour(float db) const noexcept     { return y2k::meter::dbColour (db, colorMode); }

// ==========================================================
// drawMeterBar —— 绘制单条像素柱状表
// ==========================================================
namespace
{
    // The cached unlit cells and the live LEDs must share the same pixel grid.
    // Keep the full-size insets once there is space for at least three lit pixels.
    struct LoudnessCells
    {
        juce::Rectangle<int> inner;
        int cellH, step, numRows, totalH, offsetY, colW, offsetX;
    };

    LoudnessCells loudnessCells (juce::Rectangle<int> bar, int cellSize, int gap)
    {
        const int padX = juce::jlimit (0, 5, (bar.getWidth() - 3) / 2);
        const int padY = juce::jlimit (0, 3, (bar.getHeight() - 4) / 2);
        auto inner = bar.reduced (juce::jmin (3, padX), padY);
        const int cellH = juce::jlimit (1, cellSize, inner.getHeight() / 7);
        const int step = cellH + gap;
        const int rows = juce::jmax (1, (inner.getHeight() + gap) / step);
        const int totalH = rows * step - gap;
        return { inner, cellH, step, rows, totalH, inner.getY() + (inner.getHeight() - totalH) / 2,
                 bar.getWidth() - 2 * padX, bar.getX() + padX };
    }
}

#if defined(Y2K_PETJAM_INTEGRATED)
juce::Rectangle<int> LoudnessModule::petJamLitCells (size_t column, int& pitch) const
{
    // Reuse the renderer's grid, including its smaller cells on short panels.
    if (column >= barAreas.size() || column >= slots.size()) return {};
    const auto cells = loudnessCells (barAreas[column], cellSize, cellGap);
    if (cells.inner.isEmpty()) return {};
    const auto level = valueToNorm (slots[column].bar->smoothed);
    const int lit = (int) std::round (level * (float) cells.numRows);
    if (lit < 1) return {};
    pitch = cells.step;
    return { cells.offsetX, cells.offsetY + (cells.numRows - lit) * pitch,
             cells.colW, lit * pitch - cellGap };
}
#endif

void LoudnessModule::drawMeterBar(juce::Graphics& g,
                                   juce::Rectangle<int> barArea,
                                   const MeterBar& bar,
                                   bool isLUFS) const
{
    const auto& tokens    = PinkXP::getSkinTokens();
    const bool  chromaKey = tokens.isChromaKey;
    const bool  hasStatic = (! chromaKey && ! PinkXP::isInteractiveWindowResizeActive() && staticLayer.isValid());

    // 非静态层路径（无缓冲回退）：绘制凹槽；有静态层时静态层已画完凹槽 + 暗格，避免双画
    if (! hasStatic)
        PinkXP::Craft::drawPanelWell (g, barArea, PinkXP::content.darker (0.05f), PinkXP::WellKind::trough);

    const auto [inner, cellH, step, numRows, totalH, offsetY, colW, offsetX] =
        loudnessCells (barArea, cellSize, cellGap);
    if (inner.isEmpty()) return;

    const float norm = valueToNorm(bar.smoothed);
    const int litRows = juce::jlimit (0, numRows, (int)std::round(norm * (float)numRows));

    const float peakNorm = valueToNorm(bar.peakValue);
    const int peakRow = (int)std::round(peakNorm * (float)numRows);

    juce::Graphics::ScopedSaveState clip (g);
    if (! g.reduceClipRegion (barArea)) return;

    if (hasStatic || chromaKey)
    {
        // 静态层已绘制所有暗格，绿幕跳过暗格 → 仅绘制点亮格，零双画
        const int firstLitRow = juce::jmax (0, numRows - litRows);
        for (int row = firstLitRow; row < numRows; ++row)
        {
            const int y = offsetY + row * step;
            const float rowNorm = 1.0f - (float)row / (float)juce::jmax(1, numRows - 1);
            const float rowDb   = juce::jmap(rowNorm, floorDb, 0.0f);
            const auto base = isLUFS ? lufsToColour(rowDb) : dbToColour(rowDb);
            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (offsetX, y, colW, cellH), base, true);
        }
    }
    else
    {
        for (int row = 0; row < numRows; ++row)
        {
            const int y = offsetY + row * step;
            const bool lit = (numRows - 1 - row) < litRows;
            const float rowNorm = 1.0f - (float)row / (float)juce::jmax(1, numRows - 1);
            const float rowDb   = juce::jmap(rowNorm, floorDb, 0.0f);
            const auto base = isLUFS ? lufsToColour(rowDb) : dbToColour(rowDb);
            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (offsetX, y, colW, cellH), base, lit);
        }
    }

    // 目标响度参考线（仅 LUFS 柱绘制）
    const float tgt = targetLufsDb();
    if (isLUFS && tgt >= floorDb && tgt <= 0.0f && ! chromaKey)
    {
        const float tgtNorm = valueToNorm (tgt);
        const int tgtY = offsetY + juce::roundToInt ((1.0f - tgtNorm) * (float) totalH);
        const bool darkWell   = PinkXP::content.getPerceivedBrightness() < 0.48f;
        const auto monoTgtCol = darkWell ? PinkXP::sel
                                         : PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 3.0f);
        const auto tgtCol     = y2k::palette::levelMeterAccentCap (colorMode, monoTgtCol);
        if ((tokens.frameStyle == PinkXP::FrameStyle::neonTube
             || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor) && ! PinkXP::isGreenScreenBackdrop())
        {
            g.setColour (tgtCol.withAlpha (0.28f));
            g.fillRect (offsetX - 2, tgtY - 2, colW + 4, 4);
        }
        g.setColour (tgtCol.withAlpha (0.90f));
        if (! tokens.hardPixelSteps && tokens.barCellRadius > 0.5f)
        {
            g.fillRoundedRectangle ((float) (offsetX - 2), (float) tgtY - 0.75f, (float) (colW + 4), 1.5f, 0.75f);
            if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
            {
                g.setColour (darkWell ? PinkXP::Craft::adaptiveNeonCore (tgtCol, 0.48f) : tgtCol);
                g.fillRect (offsetX - 1, tgtY, colW + 2, 1);
            }
        }
        else
        {
            g.fillRect (offsetX - 2, tgtY - 1, colW + 4, 2);
            if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome
                || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
            {
                g.setColour (darkWell ? PinkXP::Craft::adaptiveNeonCore (tgtCol, 0.48f) : tgtCol);
                g.fillRect (offsetX - 2, tgtY - 1, colW + 4, 1);
            }
        }
    }

    // 缓降峰值线
    if (showPeakHold && peakRow > 0 && peakRow <= numRows)
    {
        const int peakY = offsetY + (numRows - peakRow) * step;
        const auto monoPeak = (isLUFS ? lufsToColour(bar.peakValue)
                                      : dbToColour (bar.peakValue)).brighter(0.2f);
        const auto peakCol  = y2k::palette::levelMeterAccentCap (colorMode, monoPeak);
        const juce::Rectangle<int> peakRect (offsetX - 1, peakY, colW + 2, 2);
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

    PinkXP::Craft::drawCanvasFinishOverlay (g, barArea.reduced (2));
}

void LoudnessModule::drawScale(juce::Graphics& g, juce::Rectangle<int> scaleArea) const
{
    if (PinkXP::isGreenScreenBackdrop() || scaleArea.getWidth() < 8 || scaleArea.getHeight() < 12)
        return;

    const auto scaleBg     = PinkXP::content;
    const bool isDarkFace  = scaleBg.getPerceivedBrightness() < 0.48f;
    const auto scaleInk    = PinkXP::readableInkOn (scaleBg);
    const auto scaleAccent = isDarkFace ? PinkXP::sel
                                        : PinkXP::Craft::readableAccentOn (PinkXP::sel, scaleBg, 3.0f);
    const auto pixelTick   = PinkXP::Craft::readableAccentOn (PinkXP::pink600, scaleBg, 3.5f);

    g.setFont(PinkXP::getAxisFont(9.0f));
    g.setColour(scaleInk.withAlpha(0.75f));

    // 与 LED 柱体内部（barArea.reduced(3)）对齐，使 0 dB 与底部 floorDb 精准贴齐灯带上下缘
    const auto aligned = (scaleArea.getHeight() >= 16) ? scaleArea.reduced (0, 3) : scaleArea;
    const float top    = (float) aligned.getY();
    const float bottom = (float) aligned.getBottom();
    const float height = juce::jmax (1.0f, bottom - top);
    const int   minLabelY = scaleArea.getY();
    const int   maxLabelY = juce::jmax (minLabelY, scaleArea.getBottom() - 10);

    const auto& tokens = PinkXP::getSkinTokens();
    const bool  modernScale = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
                               || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool  chromeScale = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool  neonScale   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool  crtScale    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const bool deviceAxis = PinkXP::hasTrioDisplayRim (PinkXP::getCurrentSkin());
    const float labelAlpha  = deviceAxis ? 1.f : modernScale ? 0.72f : (chromeScale ? 0.85f : ((neonScale || crtScale) ? 0.88f : 0.84f));

    if (PinkXP::Millennium::enabled() && ! tokens.isChromaKey)
        PinkXP::Millennium::drawDivider (g, { scaleArea.getX(), aligned.getY(), 2, aligned.getHeight() }, scaleBg);
    else if (chromeScale)
    {
        // 激光刻蚀垂直刻度导轨（1px 深槽 + 1px 镜面亮沿）
        g.setColour (PinkXP::dark.withAlpha (isDarkFace ? 0.50f : 0.32f));
        g.fillRect (scaleArea.getX(), aligned.getY(), 1, aligned.getHeight());
        g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f)
                               .withAlpha (isDarkFace ? 0.22f : 0.58f));
        g.fillRect (scaleArea.getX() + 1, aligned.getY(), 1, aligned.getHeight());
    }
    else if (neonScale || crtScale)
    {
        // 霓虹 / Tektronix CRT 垂直标尺轨
        g.setColour (scaleAccent.withAlpha (crtScale ? 0.55f : 0.44f));
        g.fillRect (scaleArea.getX(), aligned.getY(), 1, aligned.getHeight());
    }

    const int marks[] = { 0, -6, -12, -18, -24, -36, -48, -60, -72 };
    int lowestMarkDb = 0;
    for (int m : marks)
        if ((float) m >= floorDb - 0.5f)
            lowestMarkDb = m;

    const float lowestNorm = juce::jmap ((float) lowestMarkDb, floorDb, 0.0f, 0.0f, 1.0f);
    const int   lowestTickY = juce::jlimit (scaleArea.getY(),
                                            juce::jmax (scaleArea.getY(), scaleArea.getBottom() - 1),
                                            juce::roundToInt (bottom - lowestNorm * height));
    const int   lowestLabelY = juce::jlimit (minLabelY, maxLabelY, lowestTickY - 5);
    const bool  canFitBottomEndpoint = (scaleArea.getHeight() >= 22) && (lowestMarkDb < 0);
    int         lastLabelBottomY = minLabelY - 100;

    for (int db : marks)
    {
        if ((float) db < floorDb - 0.5f) continue;
        const float norm = juce::jmap((float)db, floorDb, 0.0f, 0.0f, 1.0f);
        const int   tickY = juce::jlimit (scaleArea.getY(),
                                          juce::jmax (scaleArea.getY(), scaleArea.getBottom() - 1),
                                          juce::roundToInt (bottom - norm * height));
        const bool major = (db == 0 || db == -12 || db == -24 || db == -36 || db == -48 || db == -60 || db == lowestMarkDb);
        if (! major && height < 44.0f)
            continue;

        if (PinkXP::Millennium::enabled())
        {
            const int width = juce::jmin (major ? 5 : 3, scaleArea.getWidth());
            const int h = major && tickY + 1 < scaleArea.getBottom() ? 2 : 1;
            PinkXP::Millennium::drawPeakCap (g, { scaleArea.getX(), tickY, width, h },
                                             pixelTick.withAlpha (major ? .90f : .56f));
        }
        else if (modernScale)
        {
            g.setColour (scaleInk.withAlpha (major ? 0.40f : 0.22f));
            g.fillRect (scaleArea.getX(), tickY, major ? 4 : 3, 1);
        }
        else if (chromeScale)
        {
            const int tickW = major ? 5 : 3;
            g.setColour (scaleInk.withAlpha (major ? 0.68f : 0.38f));
            g.fillRect (scaleArea.getX(), tickY, tickW, 1);
            if (tickY + 1 < scaleArea.getBottom())
            {
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f)
                                       .withAlpha (isDarkFace ? (major ? 0.28f : 0.16f)
                                                              : (major ? 0.68f : 0.42f)));
                g.fillRect (scaleArea.getX() + 1, tickY + 1, juce::jmax (1, tickW - 1), 1);
            }
        }
        else if (neonScale || crtScale)
        {
            const int tickW = major ? 5 : 3;
            g.setColour (scaleAccent.withAlpha (major ? 0.88f : 0.48f));
            g.fillRect (scaleArea.getX(), tickY, tickW, 1);
            if (neonScale && major)
            {
                g.setColour ((isDarkFace ? PinkXP::Craft::adaptiveNeonCore (scaleAccent, 0.48f) : scaleAccent).withAlpha (0.88f));
                g.fillRect (scaleArea.getX(), tickY, 2, 1);
            }
        }
        else
        {
            PinkXP::Craft::drawGridLine (g, (float) scaleArea.getX(), (float) tickY,
                                         (float) (scaleArea.getX() + 4), (float) tickY,
                                         major, pixelTick);
            g.setColour (pixelTick.withAlpha (major ? 0.68f : 0.42f));
            const int tickPx = PinkXP::isTransparentBackdrop() ? (major ? 4 : 3) : 2;
            g.fillRect (scaleArea.getX(), tickY, tickPx, 1);
        }

        if (scaleArea.getHeight() < 10)
            continue;
        if (! major && height < 78.0f)
            continue;

        const int labelY = juce::jlimit (minLabelY, maxLabelY, tickY - 5);
        bool shouldDrawLabel = false;
        if (db == 0)
        {
            shouldDrawLabel = true;
        }
        else if (db == lowestMarkDb)
        {
            shouldDrawLabel = canFitBottomEndpoint && (labelY >= lastLabelBottomY);
        }
        else
        {
            shouldDrawLabel = (labelY >= lastLabelBottomY)
                           && (! canFitBottomEndpoint || (labelY + 10 <= lowestLabelY));
        }

        if (! shouldDrawLabel)
            continue;

        lastLabelBottomY = labelY + 10;
        g.setColour(scaleInk.withAlpha(labelAlpha));
        juce::String label = (db == 0) ? "0" : juce::String(db);
        PinkXP::drawCachedText(g, label,
                               juce::Rectangle<int>(scaleArea.getX() + 5, labelY,
                                                    scaleArea.getWidth() - 5, 10),
                               juce::Justification::centredLeft, deviceAxis ? 10.5f : 9.0f, juce::Font::plain,
                               scaleInk.withAlpha(labelAlpha), true);
    }

    const float tgt = targetLufsDb();
    if (tgt >= floorDb && tgt <= 0.0f)
    {
        const float norm = juce::jmap (tgt, floorDb, 0.0f, 0.0f, 1.0f);
        const float y    = juce::jlimit ((float) scaleArea.getY() + 1.0f,
                                         (float) juce::jmax (scaleArea.getY() + 1, scaleArea.getBottom() - 1),
                                         bottom - norm * height);
        g.setColour (scaleAccent);
        g.fillRect ((float) scaleArea.getX(), y - 1.0f, 5.0f, 2.0f);
        if (chromeScale || neonScale || crtScale)
        {
            g.setColour (isDarkFace ? PinkXP::Craft::adaptiveNeonCore (scaleAccent, 0.48f) : scaleAccent);
            g.fillRect ((float) scaleArea.getX(), y - 1.0f, 5.0f, 1.0f);
        }
    }
}

// ==========================================================
// Toybox（v3.0.0）：打砖块（§8.2）
// ==========================================================
bool LoudnessModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (! isThemeExclusive() && style == Style::ledBars)
    {
        for (int i = 0; i < (int) barAreas.size(); ++i)
        {
            if (barAreas[(size_t) i].contains (panelPos))
            {
                out.kind = i;
                out.rect = barAreas[(size_t) i].toFloat();
                out.pos  = panelPos.toFloat();
                return true;
            }
        }
        return false;
    }

    for (const auto& rr : readoutRects)
    {
        if (rr.second.contains (panelPos))
        {
            out.kind = rr.first;
            out.rect = rr.second.toFloat();
            out.pos  = panelPos.toFloat();
            return true;
        }
    }
    return false;
}

void LoudnessModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    if (! isThemeExclusive() && style == Style::ledBars)
    {
        if (slots.empty()) return;
        const int i = juce::jlimit (0, (int) slots.size() - 1, hit.kind);
        const float val = slots[(size_t) i].bar->smoothed;
        const juce::Colour c = slots[(size_t) i].isLufs ? lufsToColour (val) : dbToColour (val);
        ctx.addModuleActorCapped (makeMeterBarLaunchActor (hit.rect, hit.pos.y, c), 6);
    }
    else
    {
        const int r = juce::jlimit (0, (int) numReadRows - 1, hit.kind);
        const float val = rdValue[r];
        const juce::Colour c = (r <= rI) ? lufsToColour (val) : dbToColour (val);
        ctx.addModuleActorCapped (makePerimeterSweepActor (hit.rect, hit.pos, c), 6);
    }
}

// ==========================================================
// 布局
// ==========================================================
juce::Rectangle<int> LoudnessModule::barLayoutArea(juce::Rectangle<int> content) const noexcept
{
    auto area = content.reduced(4);
    area.setRight  (content.getRight()  - 3);
    area.setBottom (content.getBottom() - 3);
    return area;
}

void LoudnessModule::computeBarGeometry(juce::Rectangle<int> content,
                                        std::vector<juce::Rectangle<int>>& bars,
                                        juce::Rectangle<int>& scale) const
{
    auto area = barLayoutArea(content);

    const int barCount = juce::jmax (1, (int) slots.size());
    // Give the signal priority over the scale and the two-line footer.
    const bool showScale = area.getWidth() >= 25 + 13 * barCount + 4 * (barCount - 1);
    const int available = area.getWidth() - (showScale ? 25 : 0);
    const int gap = juce::jlimit (1, 4, available / barCount - 10);
    const int barW = juce::jmax (1, (available - gap * (barCount - 1)) / barCount);
    if (area.getHeight() >= 58 && barW >= 14)
        area.removeFromBottom (labelH + readoutH);
    else if (area.getHeight() >= 30)
        area.removeFromBottom (labelH);
    scale = showScale ? area.removeFromRight (22) : juce::Rectangle<int>();

    bars.clear();
    for (int idx = 0; idx < (int) slots.size(); ++idx)
        bars.emplace_back (area.getX() + idx * (barW + gap), area.getY(), barW, area.getHeight());
}

void LoudnessModule::layoutContent(juce::Rectangle<int> contentBounds)
{
    readoutRects.clear();

    if (! isThemeExclusive() && style == Style::ledBars)
    {
        const int previousWidth = barAreas.empty() ? 0 : barAreas.front().getWidth();
        computeBarGeometry (contentBounds, barAreas, areaScale);
        if (! barAreas.empty() && previousWidth != barAreas.front().getWidth())
            for (auto& label : readoutCache_) label = {};
        return;
    }

    // 读数样式：启用行垂直堆叠（先 M S I，再 True Peak，再 RMS）
    barAreas.clear();
    areaScale = {};

    bool rowOn[numReadRows] = { items.m, items.s, items.i, items.tp, items.rms };
    int n = 0;
    for (bool b : rowOn) n += b ? 1 : 0;
    if (n == 0) return;

    auto area = contentBounds.reduced (isThemeExclusive() && contentBounds.getHeight() < 60 ? 1 : 4);
    const auto face = isThemeExclusive() ? y2k::exclusive::loudness::takeFace (area,n)
                                         : juce::Rectangle<int>();
    int remaining = n - (face.isEmpty() ? 0 : 1);
    const int height = area.getHeight() / juce::jmax (1, remaining);
    const int gap = isThemeExclusive() && height < 13 ? 0 : height < 25 ? 1 : 3;
    for (int r = 0; r < numReadRows; ++r)
    {
        if (! rowOn[r]) continue;
        if (readoutRects.empty() && ! face.isEmpty())
        {
            readoutRects.emplace_back (r, face);
            continue;
        }
        const bool last = remaining == 1;
        auto cell = last ? area : area.removeFromTop (juce::jmax (0, (area.getHeight() + gap) / remaining - gap));
        readoutRects.emplace_back (r, cell);
        if (! last) area.removeFromTop (gap);
        --remaining;
    }
}

// ==========================================================
// paintContent
// ==========================================================
void LoudnessModule::paintContent(juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    // 统一使用 WellKind::canvas 铺满 contentBounds（消除外部细白框，与语谱图/波形历史对齐）
    if (PinkXP::isGreenScreenBackdrop())
    {
        g.setColour (PinkXP::chromaKeyGreen());
        g.fillRect (contentBounds);
    }
    else if ((isThemeExclusive() || style != Style::ledBars) && ! PinkXP::shouldHideModuleBackplate())
    {
        PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
    }

    if (! isThemeExclusive() && style == Style::ledBars) paintLedBars (g, contentBounds);
    else                         paintReadouts (g, contentBounds);
}

void LoudnessModule::paintReadouts(juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    static const char* titles[numReadRows] = { "LUFS-M", "LUFS-S", "LUFS-I", "TRUE PEAK", "RMS" };
    static const char* units [numReadRows] = { "LUFS", "LUFS", "LUFS", "dBTP", "dBFS" };

    int slot = 0;
    const float tgt = targetLufsDb();
    if (isThemeExclusive())
    {
        auto area = contentBounds.reduced (contentBounds.getHeight() < 60 ? 1 : 4);
        const auto face = y2k::exclusive::loudness::takeFace (area,(int) readoutRects.size());
        for (const auto& [r, rect] : readoutRects)
            y2k::exclusive::loudness::readout (g,rect,{r,rdValue[r],floorDb,tgt,colorMode},rect == face);
        return;
    }
    for (const auto& rr : readoutRects)
    {
        const int r = rr.first;
        const float v = rdValue[r];
        const float tNorm = juce::jlimit (0.0f, 1.0f, juce::jmap (v, floorDb, 0.0f, 0.0f, 1.0f));
        const bool compact = rr.second.getHeight() < 44;
        if (compact)
        {
            // Keep every enabled metric visible, even when another full card
            // cannot fit. Preserve the value, unit, target and level indication.
            const auto row = rr.second;
            if (row.isEmpty()) continue;
            juce::Graphics::ScopedSaveState guard (g);
            if (! g.reduceClipRegion (row)) continue;
            const bool card = row.getHeight() >= 22;
            if (card) PinkXP::Craft::drawReadoutCard (g, row, PinkXP::content);
            auto text = row.reduced (6, card ? 2 : 0);
            const int line = card ? 3 : 1;
            const auto progress = text.removeFromBottom (line);
            const auto unit = text.removeFromRight (text.getWidth() / 4);
            const auto label = text.removeFromLeft (text.getWidth() / 2);
            const auto ink = PinkXP::readableInkOn (PinkXP::content);
            const auto number = PinkXP::Craft::readableAccentOn (PinkXP::pink600, PinkXP::content, 4.5f);
            const auto value = ! std::isfinite (v) || v <= -60.0f ? juce::String ("-144")
                                                                   : juce::String (juce::jmin (v, 99.9f), 1);
            g.setColour (ink);
            g.setFont (PinkXP::fitFontToHeight (PinkXP::getAxisFont (10.f), (float) juce::jmax (1, text.getHeight())));
            g.drawFittedText (y2k::tr (titles[r]), label, juce::Justification::centredLeft, 1, .55f);
            g.drawFittedText (units[r], unit, juce::Justification::centredRight, 1, .55f);
            g.setColour (number.interpolatedWith (ink, .45f * rdFlash[r]));
            g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (14.f, juce::Font::bold), (float) juce::jmax (1, text.getHeight())));
            g.drawFittedText (value, text, juce::Justification::centredRight, 1, .55f);
            g.setColour (y2k::palette::levelMeterAccentCap (colorMode, number));
            g.fillRect (progress.withWidth (juce::roundToInt ((float) progress.getWidth() * tNorm)));
        }
        else
            y2k::meter::drawReadout (g, rr.second, titles[r], v, units[r], tNorm,
                                     rdFlash[r], pulsePhase + 2.0f * (float) slot, colorMode);

        // 在 LUFS 读数卡片底部进度条位置绘制目标响度参考刻度
        if (r <= rI && tgt >= floorDb && tgt <= 0.0f && ! PinkXP::shouldHideModuleGuides())
        {
            const float tgtNorm = juce::jlimit (0.0f, 1.0f, juce::jmap (tgt, floorDb, 0.0f, 0.0f, 1.0f));
            const int x = rr.second.getX() + 6 + juce::roundToInt (tgtNorm * (float) juce::jmax (1, rr.second.getWidth() - 12));
            const auto monoTgt = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 3.0f);
            const auto tgtCol  = y2k::palette::levelMeterAccentCap (colorMode, monoTgt);
            g.setColour (tgtCol);
            if (compact)
                g.fillRect (x - 1, rr.second.getBottom() - 4, 2, 4);
            else
                g.fillRect (x - 1, rr.second.getBottom() - 12, 2, 9);
            if (! compact && PinkXP::getSkinTokens().frameStyle == PinkXP::FrameStyle::machinedChrome)
            {
                g.setColour (PinkXP::Craft::adaptiveNeonCore (tgtCol, 0.48f));
                g.fillRect (x - 1, rr.second.getBottom() - 12, 1, 9);
            }
        }
        ++slot;
    }
}

void LoudnessModule::paintLedBars(juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    // 仅绿幕抠像跳过凹槽 + 暗格 + 刻度；透明覆层保留槽框、暗格与 dB 刻度尺
    const bool chromaKey   = PinkXP::isChromaKeySkin();
    const bool greenScreen = PinkXP::isGreenScreenBackdrop();
    const float curScale = juce::jlimit (0.5f, 4.0f,
        std::round ((float) g.getInternalContext().getPhysicalPixelScaleFactor() * 100.0f) * 0.01f);
    const bool liveResize = PinkXP::isInteractiveWindowResizeActive();
    if (! greenScreen)
    {
        if (liveResize)
        {
            if (! PinkXP::shouldHideModuleBackplate())
                PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
        }
        else
        {
            rebuildStaticLayerIfNeeded(contentBounds, curScale);
            if (staticLayer.isValid())
                drawStaticLayer(g, contentBounds, curScale);
            else if (! PinkXP::shouldHideModuleBackplate())
                PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
        }
    }

    for (size_t i = 0; i < slots.size() && i < barAreas.size(); ++i)
        drawMeterBar(g, barAreas[i], *slots[i].bar, slots[i].isLufs);

    if (! greenScreen && (liveResize || ! staticLayer.isValid()))
        drawScale(g, areaScale);

    // 底部标签 + 数字读数（与 computeBarGeometry 共用同一份布局区，内部直接绘制于 PinkXP::content 画布内）
    const int bottom = barLayoutArea(contentBounds).getBottom();
    const auto panelBg    = PinkXP::content;
    const auto barInk     = chromaKey ? PinkXP::ink : PinkXP::readableInkOn (panelBg);
    const auto readoutCol = chromaKey ? PinkXP::pink600
                                      : PinkXP::Craft::readableAccentOn (PinkXP::pink600, panelBg, 4.5f);

    for (int idx = 0; idx < (int) slots.size() && idx < (int) barAreas.size(); ++idx)
    {
        const auto& bar = *slots[(size_t) idx].bar;
        const int x = barAreas[(size_t) idx].getX();
        const int barW = barAreas[(size_t) idx].getWidth();
        const int labelY = barAreas[(size_t) idx].getBottom();
        const int footerH = bottom - labelY;
        if (footerH < labelH) continue;
        const bool singleLine = footerH < labelH + readoutH;
        const bool inlineValue = singleLine && barW >= 48;
        const int labelW = inlineValue ? 18 : barW;
        const int labelX = inlineValue ? x + (barW - 48) / 2 : x;

        // 标签：直接居中绘制（只有几个单字符，逐帧开销可忽略）
        g.setColour(barInk);
        g.setFont(PinkXP::getAxisFont(11.0f, juce::Font::bold));
        if (labelW < 18)
            g.drawFittedText (bar.label, labelX, labelY, labelW, labelH, juce::Justification::centred, 1, .40f);
        else
            PinkXP::drawCachedText (g, bar.label, juce::Rectangle<int> (labelX, labelY, labelW, labelH),
                                    juce::Justification::centred, 11.0f, juce::Font::bold, barInk, true);
        if (singleLine && ! inlineValue) continue;

        // 数字读数（防御：NaN / Inf / 过小 → -144；其余做 clamp）
        const float raw = bar.smoothed;
        const bool  isFinite = std::isfinite(raw);
        const float val = isFinite ? raw : -144.0f;

        juce::String readout;
        if (!isFinite || val <= -60.0f)
            readout = "-144";
        else
            readout = juce::String(juce::jlimit(-60.0f, 60.0f, val), 1);

        if (inlineValue)
        {
            g.setColour (readoutCol);
            g.setFont (PinkXP::getFont (9.0f));
            g.drawFittedText (readout, labelX + labelW, labelY, 48 - labelW, labelH,
                              juce::Justification::centred, 1);
            continue;
        }

        // 读数位图缓存：值变化且距上次 ≥ 100ms 才重光栅化（10Hz 上限，稳态 0 重绘；本地位图不污染全局缓存）
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        const juce::Colour rc = readoutCol;
        const bool mustRebuild = ! readoutCache_[idx].isValid()
                              || std::abs (readoutCacheScale_[idx] - curScale) > 1.0e-3f
                              || readoutCacheColour_[idx] != rc;
        const bool throttledChange = (readout != readoutCacheText_[idx])
                                  && (nowMs - readoutCacheTimeMs_[idx] >= 100.0);
        if (mustRebuild || throttledChange)
        {
            readoutCacheText_[idx]   = readout;
            readoutCacheTimeMs_[idx] = nowMs;
            readoutCacheScale_[idx]  = curScale;
            readoutCacheColour_[idx] = rc;
            readoutCache_[idx] = y2k::meter::rasterizeLocalText (
                g, readout, 9.0f, juce::Font::plain, rc, false, true, barW);
        }

        if (readoutCache_[idx].isValid())
        {
            // 位图比 14px 读数带高时向上溢出的部分夹回带内，避免压到上方标签
            const int readoutY = labelY + labelH
                    + juce::jmax(0, (readoutH - readoutCache_[idx].getHeight()) / 2);
            readoutCache_[idx].drawAt (g,
                                       (float) x + ((float) barW - readoutCache_[idx].textWidth) * .5f,
                                       (float) readoutY);
        }
        else
        {
            g.setFont(PinkXP::getFont(9.0f));
            g.setColour(rc);
            g.drawText(y2k::tr (readout), x, labelY + labelH, barW, readoutH,
                       juce::Justification::centred, false);
        }
    }
}

void LoudnessModule::drawMeterBarStaticLayer(juce::Graphics& g,
                                             juce::Rectangle<int> barArea,
                                             bool isLUFS) const
{
    const bool transpBackdrop = PinkXP::isTransparentBackdrop();
    if (transpBackdrop)
    {
        g.setColour (PinkXP::content.darker (0.15f).withAlpha (0.28f));
        g.fillRect (barArea);
        g.setColour (PinkXP::ink.withAlpha (0.34f));
        g.drawRect (barArea, 1);
    }
    else
    {
        PinkXP::Craft::drawPanelWell (g, barArea, PinkXP::content.darker (0.05f), PinkXP::WellKind::trough);
    }

    const auto [inner, cellH, step, numRows, totalH, offsetY, colW, offsetX] =
        loudnessCells (barArea, cellSize, cellGap);
    if (inner.isEmpty()) return;

    // 凹槽内标尺网格线（点阵 / 细线 / 虚线 / 磷光准星，绿幕自动跳过）
    const int refMarks[] = { -12, -24, -36, -48, -60 };
    for (int db : refMarks)
    {
        if ((float) db <= floorDb + 1.0f) continue;
        const float norm = valueToNorm ((float) db);
        const float y    = std::round ((float) offsetY + (1.0f - norm) * (float) totalH);
        if (transpBackdrop)
        {
            g.setColour (PinkXP::ink.withAlpha ((db == -12 || db == -24) ? 0.30f : 0.18f));
            g.fillRect (inner.getX(), juce::roundToInt (y), inner.getWidth(), 1);
        }
        else
        {
            PinkXP::Craft::drawGridLine (g, (float) inner.getX(), y, (float) inner.getRight(), y,
                                         (db == -12 || db == -24), PinkXP::ink);
        }
    }

    for (int row = 0; row < numRows; ++row)
    {
        const int y = offsetY + row * step;
        const float rowNorm = 1.0f - (float)row / (float)juce::jmax(1, numRows - 1);
        const float rowDb   = juce::jmap(rowNorm, floorDb, 0.0f);
        const auto base = isLUFS ? lufsToColour(rowDb) : dbToColour(rowDb);
        if (transpBackdrop)
        {
            g.setColour (base.withAlpha (0.16f));
            g.fillRect (offsetX, y, colW, cellH);
        }
        else
        {
            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (offsetX, y, colW, cellH), base, false);
        }
    }
}

int LoudnessModule::firstVisibleRowForValue(float value, int numRows) const noexcept
{
    const float norm = valueToNorm(value);
    const int litRows = (int) std::round(norm * (float) numRows);
    const int tailRows = juce::jmax(6, litRows + 8);
    return juce::jmax(0, numRows - tailRows);
}

void LoudnessModule::rebuildStaticLayerIfNeeded(juce::Rectangle<int> contentBounds, float scale)
{
    if (contentBounds.isEmpty() || PinkXP::isGreenScreenBackdrop())
    {
        staticLayer = juce::Image();
        staticLayerContentBounds = {};
        staticLayerScale         = 0.0f;
        staticLayerAppearanceGen = 0;
        staticLayerFontGen       = 0;
        return;
    }

    const auto appGen  = PinkXP::getAppearanceGeneration();
    const auto fontGen = PinkXP::getFontGeneration();
    const bool transpBackdrop = PinkXP::isTransparentBackdrop();
    const auto fmt = transpBackdrop ? juce::Image::ARGB : juce::Image::RGB;

    const int pw = juce::jmax (1, (int) std::ceil ((float) contentBounds.getWidth()  * scale));
    const int ph = juce::jmax (1, (int) std::ceil ((float) contentBounds.getHeight() * scale));

    if (staticLayer.isValid()
        && staticLayer.getFormat() == fmt
        && staticLayerContentBounds == contentBounds
        && std::abs (staticLayerScale - scale) < 1.0e-3f
        && staticLayerBarCount == (int) slots.size()
        && staticLayerAppearanceGen == appGen
        && staticLayerFontGen == fontGen
        && staticLayerFloorDb == floorDb
        && staticLayerTargetPreset == targetPreset
        && staticLayerColorMode == (int) colorMode
        && staticLayer.getWidth() == pw
        && staticLayer.getHeight() == ph)
    {
        return;
    }

    staticLayer = juce::Image(fmt, pw, ph, fmt == juce::Image::ARGB, juce::SoftwareImageType());
    staticLayerContentBounds = contentBounds;
    staticLayerScale         = scale;
    staticLayerBarCount      = (int) slots.size();
    staticLayerAppearanceGen = appGen;
    staticLayerFontGen       = fontGen;
    staticLayerFloorDb       = floorDb;
    staticLayerTargetPreset  = targetPreset;
    staticLayerColorMode     = (int) colorMode;

    if (transpBackdrop)
        staticLayer.clear (staticLayer.getBounds(), juce::Colours::transparentBlack);

    juce::Graphics sg(staticLayer);
    if (! transpBackdrop)
        sg.fillAll (PinkXP::content);
    sg.addTransform (juce::AffineTransform::scale (scale));

    const juce::Rectangle<int> localBounds (0, 0, contentBounds.getWidth(), contentBounds.getHeight());
    if (! transpBackdrop)
        PinkXP::Craft::drawPanelWell (sg, localBounds, PinkXP::content, PinkXP::WellKind::canvas);

    std::vector<juce::Rectangle<int>> bars;
    juce::Rectangle<int> scaleArea;
    computeBarGeometry (localBounds, bars, scaleArea);

    for (size_t i = 0; i < bars.size() && i < slots.size(); ++i)
        drawMeterBarStaticLayer(sg, bars[i], slots[i].isLufs);

    drawScale(sg, scaleArea);
}

void LoudnessModule::drawStaticLayer(juce::Graphics& g, juce::Rectangle<int> contentBounds, float scale) const
{
    if (! staticLayer.isValid() || contentBounds.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    if (std::abs (scale - 1.0f) < 1.0e-3f)
    {
        g.drawImageAt(staticLayer, contentBounds.getX(), contentBounds.getY(), false);
        return;
    }

    const float sx = std::round ((float) contentBounds.getX() * scale) / scale;
    const float sy = std::round ((float) contentBounds.getY() * scale) / scale;
    g.drawImageTransformed (staticLayer,
                            juce::AffineTransform::scale (1.0f / scale).translated (sx, sy),
                            false);
}

void LoudnessModule::invalidateStaticLayer()
{
    staticLayer = juce::Image();
    staticLayerContentBounds = {};
    staticLayerScale         = 0.0f;
    staticLayerBarCount      = -1;
    staticLayerAppearanceGen = 0;
    staticLayerFontGen       = 0;
    staticLayerFloorDb       = 0.0f;
    staticLayerTargetPreset  = -1;
    for (int i = 0; i < 7; ++i)
    {
        readoutCache_[i] = {};
        readoutCacheText_[i].clear();
        readoutCacheTimeMs_[i] = 0.0;
        readoutCacheScale_[i]  = 0.0f;
        readoutCacheColour_[i] = {};
    }
}
