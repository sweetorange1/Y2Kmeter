#pragma once

#include "source/ui/MillenniumGlyphs.h"
#include <JuceHeader.h>
#include <cmath>
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"

// ==========================================================
// MeterWidgets —— 响度 / 动态模块共享的像素风绘制件（header-only）
//
//   v3.1 参数系统重构前，这些函数各有 2~3 份拷贝：
//     · FineSplitModules.cpp 匿名 namespace（meterColour / lufsColour / drawReadout …）
//     · LoudnessModule::dbToColour / lufsToColour
//     · DynamicsModule::dbToColour / drawSingleBar
//   合并为一份。数值、配色分区、格子尺寸与旧实现逐项一致（旧外观零回归）。
// ==========================================================
namespace y2k::meter
{
    inline float mapDbToNorm (float db, float minDb = -60.0f, float maxDb = 0.0f)
    {
        return juce::jlimit (0.0f, 1.0f, juce::jmap (db, minDb, maxDb, 0.0f, 1.0f));
    }

    // 顶段高电平高亮色：
    //   · 单色预设返回 PinkXP::sel（零污染）；
    //   · 若 PinkXP::sel 本身已是异色撞色（如 Starlight / Cyber Lilac / Matcha Soda 方案 1），保留 PinkXP::sel；
    //   · 若 PinkXP::sel 与主柱同色系但主题配有异色 accent2（如 Tangerine Pop / Aqua Pearl / 手调 Harmony），
    //     顶段自然切用 secondaryAccentOn 点亮双色尖端。
    //   · 按 PinkXP::getAppearanceGeneration() 缓存结果，避免每根柱/每格重复触发 WCAG 对比度搜索。
    inline juce::Colour topZoneAccentColour() noexcept
    {
        static bool         valid     = false;
        static juce::uint32 cachedGen = 0;
        static juce::Colour cachedCol;

        const auto gen = PinkXP::getAppearanceGeneration();
        if (valid && gen == cachedGen)
            return cachedCol;

        juce::Colour result;
        if (! PinkXP::Craft::hasDistinctAccent2())
        {
            result = PinkXP::sel;
        }
        else
        {
            float dh = std::abs (PinkXP::sel.getHue() - PinkXP::pink500.getHue());
            if (dh > 0.5f)
                dh = 1.0f - dh;

            const bool selAlreadyContrasting = (PinkXP::sel.getSaturation() >= 0.14f
                                                && PinkXP::pink500.getSaturation() >= 0.10f
                                                && dh >= 0.08f);
            result = selAlreadyContrasting
                         ? PinkXP::sel
                         : PinkXP::Craft::secondaryAccentOn (PinkXP::content, PinkXP::sel, 2.1f);
        }

        cachedCol = result;
        cachedGen = gen;
        valid     = true;
        return result;
    }

    // 模块私有的动态文本光栅化器（SoftwareImageType，按物理像素缩放 1:1 烘焙）：
    //   · 输出标准 PinkXP::StaticText，支持 100%/125%/150%/200% DPI 清晰 blit；
    //   · 绝不写入全局 PinkXP::staticTextCache()，彻底消除高频变化 dB 数值冲垮全局 1024 缓存的问题。
    inline PinkXP::StaticText rasterizeLocalText (juce::Graphics& g,
                                                  const juce::String& rawText,
                                                  float fontHeight,
                                                  int styleFlags,
                                                  juce::Colour colour,
                                                  bool axisFont = false,
                                                  bool translate = true,
                                                  int maxTextWidth = 0)
    {
        const juce::String shown = translate ? y2k::tr (rawText) : rawText;
        if (shown.isEmpty())
            return {};

        const float rawScale = (float) g.getInternalContext().getPhysicalPixelScaleFactor();
        const float scale    = juce::jlimit (0.5f, 4.0f, std::round (rawScale * 100.0f) * 0.01f);
        auto font = axisFont ? PinkXP::getAxisFont (fontHeight, styleFlags)
                             : PinkXP::getFont (fontHeight, styleFlags);

        float textW = juce::GlyphArrangement::getStringWidth (font, shown);
        if (maxTextWidth > 0 && textW > (float) maxTextWidth)
        {
            // Fit before rasterising so the narrow readout remains pixel aligned.
            font = font.withHorizontalScale (font.getHorizontalScale() * (float) maxTextWidth / textW);
            textW = (float) maxTextWidth;
        }
        if ((int) std::ceil (textW) <= 0 || (int) std::ceil (font.getHeight()) <= 0)
            return {};

        const int w  = (int) std::ceil (textW) + 4;
        const int h  = (int) std::ceil (font.getHeight()) + 3;
        const int pw = juce::jmax (1, (int) std::ceil ((float) w * scale));
        const int ph = juce::jmax (1, (int) std::ceil ((float) h * scale));

        juce::Image img (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        {
            juce::Graphics g2 (img);
            if (scale != 1.0f)
                g2.addTransform (juce::AffineTransform::scale (scale));
            g2.setFont (font);
            g2.setColour (colour);
            g2.drawText (shown, 0, 0, w - 2, h - 2, juce::Justification::centredLeft, false);
        }

        PinkXP::StaticText t;
        t.image      = std::move (img);
        t.scale      = scale;
        t.width      = w;
        t.height     = h;
        t.textWidth  = textW;
        t.boxTop     = 0.0f;
        t.boxHeight  = (float) (h - 2);
        t.lineHeight = font.getHeight();
        t.textTop    = ((float) (h - 2) - t.lineHeight) * 0.5f;
        t.originX    = 0.0f;
        return t;
    }

    // dBFS / dBTP 分区色（支持 Theme / Dual Accent / Studio）
    inline juce::Colour dbColour (float db,
                                  y2k::palette::PaletteId colorMode = y2k::palette::PaletteId::theme)
    {
        return y2k::palette::levelMeterZoneColour (colorMode, db, false);
    }

    // LUFS 分区色（支持 Theme / Dual Accent / Studio）
    inline juce::Colour lufsColour (float lufs,
                                    y2k::palette::PaletteId colorMode = y2k::palette::PaletteId::theme)
    {
        return y2k::palette::levelMeterZoneColour (colorMode, lufs, true);
    }

    // 横向像素进度条：skin 凹槽 + 分段 LED 格 + 末格心跳高光
    inline void drawReadoutBar (juce::Graphics& g, juce::Rectangle<int> bar, float tNorm,
                                float pulsePhase = 0.0f,
                                y2k::palette::PaletteId colorMode = y2k::palette::PaletteId::theme)
    {
        if (bar.getWidth() <= 4 || bar.getHeight() <= 3) return;
        tNorm = juce::jlimit (0.0f, 1.0f, tNorm);

        const auto& tokens = PinkXP::getSkinTokens();
        PinkXP::Craft::drawPanelWell (g, bar, PinkXP::content.darker (0.04f), PinkXP::WellKind::trough);

        auto inner = bar.reduced (2);
        if (inner.getWidth() <= 2 || inner.getHeight() <= 1) return;

        const int cellW = 5;
        const int gap   = (inner.getWidth() >= 36) ? juce::jlimit (1, 2, tokens.defaultCellGapPx) : 1;
        const int step  = cellW + gap;
        const int totalCells = juce::jmax (1, (inner.getWidth() + gap) / step);
        const int litCells   = juce::jlimit (0, totalCells,
                                             (int) std::round (tNorm * (float) totalCells));

        const bool darkSurface = y2k::palette::isDarkSurface (PinkXP::content);
        const auto hiAccent    = topZoneAccentColour();
        const auto dualPri     = (colorMode == y2k::palette::PaletteId::dualAccent)
                                     ? y2k::palette::meterPrimaryOn (PinkXP::content, darkSurface ? 2.6f : 2.3f)
                                     : PinkXP::pink500;
        const auto dualSec     = (colorMode == y2k::palette::PaletteId::dualAccent)
                                     ? y2k::palette::synthDualSecondaryOn (PinkXP::content, darkSurface ? 2.8f : 2.4f)
                                     : hiAccent;
        for (int i = 0; i < totalCells; ++i)
        {
            const int x = inner.getX() + i * step;
            const float t = (float) i / (float) juce::jmax (1, totalCells - 1);
            juce::Colour base;
            if (colorMode == y2k::palette::PaletteId::studio)
            {
                if (t < 0.7f)      base = darkSurface ? juce::Colour (0xff2bd46c) : juce::Colour (0xff1a964a);
                else if (t < 0.9f) base = darkSurface ? juce::Colour (0xfff2b824) : juce::Colour (0xffc98208);
                else               base = darkSurface ? juce::Colour (0xffff4252) : juce::Colour (0xffd62638);
            }
            else if (colorMode == y2k::palette::PaletteId::dualAccent)
            {
                if (t < 0.55f)     base = PinkXP::pink300.interpolatedWith (dualPri, t / 0.55f);
                else if (t < 0.88f) base = PinkXP::Craft::interpolateVivid (dualPri, dualSec, (t - 0.55f) / 0.33f);
                else               base = dualSec;
            }
            else if (colorMode != y2k::palette::PaletteId::theme)
                base = y2k::palette::samplePalette (colorMode, 0.20f + 0.78f * t, ! darkSurface);
            else
            {
                if (t < 0.7f)       base = PinkXP::pink300.interpolatedWith (PinkXP::pink600, t / 0.7f);
                else if (t < 0.9f)  base = PinkXP::pink500;
                else                base = hiAccent;
            }

            const bool lit = (i < litCells);
            const float pulse = (lit && i == litCells - 1)
                                    ? (0.75f + 0.25f * std::sin (pulsePhase))
                                    : 0.0f;

            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (x, inner.getY(), cellW, inner.getHeight()),
                                          base, lit, pulse);
        }
    }

    // 带进度条的读数面板（标签 + 呼吸灯 + 20pt 大数字 + 单位 + 进度条）
    //   tNorm < 0 表示不画条；flash ∈ [0,1] 数值刚变化时的闪白；pulsePhase 心跳相位
    inline void drawReadout (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& label,
                             float v, const juce::String& unit, float tNorm,
                             float flash = 0.0f, float pulsePhase = 0.0f,
                             y2k::palette::PaletteId colorMode = y2k::palette::PaletteId::theme)
    {
        // 绿幕：底板 / 呼吸灯不画；标签 + 数字 + 单位 + 点亮的电平格作为"数值读数"保留
        const auto& tokens   = PinkXP::getSkinTokens();
        const bool chromaKey = tokens.isChromaKey;
        const bool isChrome  = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
        const bool isGlass   = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
        const bool isNeon    = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
        const bool isCrt     = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
        PinkXP::Craft::drawReadoutCard (g, r, PinkXP::content);
        auto inner = r.reduced (6);

        juce::Rectangle<int> barArea;
        if (tNorm >= 0.0f && inner.getHeight() >= 24)
        {
            barArea = inner.removeFromBottom (8);
            inner.removeFromBottom (2);
        }

        auto titleRow = inner.removeFromTop (12);
        const float labelAlpha = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio) ? 0.72f
                               : isGlass                                                 ? 0.78f
                               : isChrome                                                ? 0.80f
                               : (isNeon || isCrt)                                       ? 0.88f
                                                                                         : 0.85f;
        const float unitAlpha  = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio) ? 0.58f
                               : isGlass                                                 ? 0.64f
                               : isChrome                                                ? 0.66f
                                                                                         : 0.70f;
        g.setColour (PinkXP::ink.withAlpha (labelAlpha));
        g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (9.0f, juce::Font::bold), (float) titleRow.getHeight()));
        PinkXP::drawCachedText (g, label, titleRow, juce::Justification::centredLeft,
                                9.0f, juce::Font::bold, PinkXP::ink.withAlpha (labelAlpha));

        if (! chromaKey)
        {
            const int sz = (isChrome || isGlass || isNeon) ? 7 : 6;
            auto dot = juce::Rectangle<int> (titleRow.getRight() - sz - 2,
                                             titleRow.getY() + (titleRow.getHeight() - sz) / 2, sz, sz);
            const bool active = (tNorm > 0.005f);
            const auto ledCol = active
                                    ? PinkXP::pink500.withAlpha (0.35f + 0.65f * juce::jlimit (0.0f, 1.0f, tNorm))
                                    : PinkXP::pink500;
            PinkXP::Craft::drawStatusLed (g, dot, ledCol, active, true);

            if (inner.getHeight() >= 24)
            {
                const bool isDark = PinkXP::content.getPerceivedBrightness() < 0.45f;
                const int ruleY = titleRow.getBottom();
                if (PinkXP::Millennium::enabled())
                    PinkXP::Millennium::drawDivider (g, { inner.getX(), ruleY, inner.getWidth(), 2 }, PinkXP::content);
                else if (isChrome)
                {
                    // Millennium Chrome：标题行下方刻蚀 2px 金属细沟槽（1px 暗槽 + 1px 镜面高光）
                    g.setColour (PinkXP::dark.withAlpha (isDark ? 0.50f : 0.30f));
                    g.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                    g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                           .withAlpha (isDark ? 0.22f : 0.62f));
                    g.fillRect (inner.getX(), ruleY + 1, inner.getWidth(), 1);
                }
                else if (isGlass)
                {
                    g.setColour (isDark ? juce::Colours::white.withAlpha (0.14f)
                                        : juce::Colours::black.withAlpha (0.09f));
                    g.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                    g.setColour (juce::Colours::white.withAlpha (isDark ? 0.05f : 0.45f));
                    g.fillRect (inner.getX(), ruleY + 1, inner.getWidth(), 1);
                }
                else if (isNeon)
                {
                    const auto ruleCol = isDark ? PinkXP::sel
                                                : PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 2.8f);
                    g.setColour (ruleCol.withAlpha (0.18f));
                    g.fillRect (inner.getX(), ruleY - 1, inner.getWidth(), 3);
                    g.setColour (ruleCol.withAlpha (0.58f));
                    g.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                }
                else if (isCrt)
                {
                    const auto ruleCol = isDark ? PinkXP::sel
                                                : PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 2.8f);
                    g.setColour (ruleCol.withAlpha (0.42f));
                    g.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                }
            }
        }

        const bool isDarkCard  = PinkXP::content.getPerceivedBrightness() < 0.48f;
        const auto baseNumCol  = PinkXP::Craft::readableAccentOn (PinkXP::pink600, PinkXP::content, 4.5f);
        const auto flashTarget = isDarkCard
                                     ? juce::Colour (0xffffffff)
                                     : PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 4.5f);
        g.setColour (baseNumCol.interpolatedWith (flashTarget,
                                                  juce::jlimit (0.0f, 1.0f, flash) * (isDarkCard ? 0.60f : 0.45f)));
        g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (20.0f, juce::Font::bold),
                                            (float) juce::jmax (10, inner.getHeight())));
        const bool vFinite = std::isfinite (v);
        const juce::String numStr = (! vFinite || v <= -60.0f) ? juce::String ("-144") : juce::String (juce::jlimit (-60.0f, 99.9f, v), 1);
        g.drawText (y2k::tr (numStr), inner, juce::Justification::centredLeft, false);

        g.setColour (PinkXP::ink.withAlpha (unitAlpha));
        g.setFont (PinkXP::getFont (10.0f, juce::Font::plain));
        PinkXP::drawCachedText (g, unit, inner, juce::Justification::centredRight,
                                10.0f, juce::Font::plain, PinkXP::ink.withAlpha (unitAlpha));

        if (! barArea.isEmpty())
            drawReadoutBar (g, barArea, tNorm, pulsePhase, colorMode);

        PinkXP::Craft::drawCanvasFinishOverlay (g, r.reduced (1));
    }

    // 4px 格 + 1px 间隙的纵向像素柱（原 DynamicsModule::drawSingleBar / DynamicsMeters 的同一份实现）
    //   norm ∈ [0,1] 点亮高度；peakNorm ≤ 0 不画保持线
    inline void drawSegmentBar (juce::Graphics& g, juce::Rectangle<int> area,
                                float norm, float peakNorm, float peakDb, int cell = 4, int gap = 1,
                                y2k::palette::PaletteId colorMode = y2k::palette::PaletteId::theme)
    {
        const auto& tokens = PinkXP::getSkinTokens();
        PinkXP::Craft::drawPanelWell (g, area, PinkXP::content.darker (0.05f), PinkXP::WellKind::trough);

        auto inner = area.reduced (3);
        if (inner.getWidth() <= 0 || inner.getHeight() <= 0) return;

        const int effGap  = (gap == 1 && tokens.defaultCellGapPx > 1 && inner.getHeight() >= 64)
                                ? tokens.defaultCellGapPx
                                : gap;
        const int step    = cell + effGap;
        const int numRows = juce::jmax (1, (inner.getHeight() + effGap) / step);
        const int litRows = (int) std::round (norm * (float) numRows);
        const int totalH  = numRows * step - effGap;
        const int offsetY = inner.getY() + (inner.getHeight() - totalH) / 2;
        const int colW    = juce::jmax (1, inner.getWidth() - 4);
        const int offsetX = inner.getX() + (inner.getWidth() - colW) / 2;

        for (int row = 0; row < numRows; ++row)
        {
            const int y = offsetY + row * step;
            const bool lit = (numRows - 1 - row) < litRows;
            const float rowNorm = 1.0f - (float) row / (float) juce::jmax (1, numRows - 1);
            const auto base = dbColour (juce::jmap (rowNorm, -60.0f, 0.0f), colorMode);
            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (offsetX, y, colW, cell), base, lit);
        }

        const int peakRow = (int) std::round (peakNorm * (float) numRows);
        if (peakRow > 0 && peakRow <= numRows)
        {
            const auto monoPeak = dbColour (peakDb, colorMode).brighter (0.2f);
            const auto peakCol  = y2k::palette::levelMeterAccentCap (colorMode, monoPeak);
            const juce::Rectangle<int> peakRect (offsetX - 1, offsetY + (numRows - peakRow) * step, colW + 2, 2);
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
                    g.setColour (juce::Colours::white.withAlpha (0.50f));
                    g.fillRect ((float) peakRect.getX() + 0.5f, (float) peakRect.getY(),
                                juce::jmax (1.0f, (float) peakRect.getWidth() - 1.0f), 1.0f);
                }
                else if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
                {
                    g.setColour (PinkXP::Craft::adaptiveNeonCore (peakCol, 0.55f));
                    g.fillRect (peakRect.getX() + 1, peakRect.getY(), juce::jmax (1, peakRect.getWidth() - 2), 1);
                }
            }
            else
            {
                g.fillRect (peakRect);
                if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome
                    || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                {
                    g.setColour (PinkXP::Craft::adaptiveNeonCore (peakCol, 0.50f));
                    g.fillRect (peakRect.getX(), peakRect.getY(), peakRect.getWidth(), 1);
                }
            }
        }

        PinkXP::Craft::drawCanvasFinishOverlay (g, area.reduced (2));
    }
}
