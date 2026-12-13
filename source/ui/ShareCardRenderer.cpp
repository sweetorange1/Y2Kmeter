#include "source/ui/ShareCardRenderer.h"

#include <algorithm>
#include <cmath>

namespace y2k::sharecard
{
namespace
{
    bool isChromaGreenPixel (uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
    {
        return a >= 240u && g >= 242u && r <= 16u && b <= 16u;
    }

    // Strip astral emoji / variation selectors so SoftwareImageType pixel fonts never draw tofu boxes
    juce::String sanitizeHeaderThemeLabel (const juce::String& raw)
    {
        juce::String out;
        for (auto ptr = raw.getCharPointer(); ! ptr.isEmpty(); ++ptr)
        {
            const juce::juce_wchar cp = *ptr;
            if (cp >= 0x1F000u || (cp >= 0xFE00u && cp <= 0xFE0Fu) || (cp >= 0x2600u && cp <= 0x27BFu))
                continue;
            out += juce::String::charToString (cp);
        }
        out = out.trim();
        return out.isNotEmpty() ? out.toUpperCase() : juce::String ("BLACK PINK");
    }

    // Draw hard-edged pixel grid background (0 gradients, 0 blur)
    void drawShowcasePixelGrid (juce::Graphics& g,
                                juce::Rectangle<int> area,
                                juce::Colour bg,
                                juce::Colour gridCol,
                                int stepPx)
    {
        g.setColour (bg);
        g.fillRect (area);

        const int step = juce::jmax (12, stepPx);
        g.setColour (gridCol);
        for (int x = area.getX() + step; x < area.getRight(); x += step)
            g.fillRect (x, area.getY(), 1, area.getHeight());
        for (int y = area.getY() + step; y < area.getBottom(); y += step)
            g.fillRect (area.getX(), y, area.getWidth(), 1);
    }

    void drawCornerCrosshair (juce::Graphics& g, int cx, int cy, int arm, juce::Colour col)
    {
        g.setColour (col);
        g.fillRect (cx - arm, cy, arm * 2 + 1, 1);
        g.fillRect (cx, cy - arm, 1, arm * 2 + 1);
    }

    // Pure drawn pixel/vector STEAM badge (ZERO Steamworks headers, ZERO API calls!)
    void drawPixelSteamBadge (juce::Graphics& g,
                              juce::Rectangle<int> rc,
                              const juce::Font& font,
                              juce::Colour bg,
                              juce::Colour border,
                              juce::Colour accent,
                              juce::Colour fg)
    {
        if (rc.getWidth() < 40 || rc.getHeight() < 16)
            return;

        // Crisp 2px hard-edged badge box
        g.setColour (bg);
        g.fillRect (rc);
        g.setColour (border);
        g.drawRect (rc, 2);

        auto inner = rc.reduced (4, 2);
        // Minimal geometric pixel crank/piston mark (2 hard squares + connecting pixel bar)
        const int iconS = juce::jlimit (10, 18, inner.getHeight() - 4);
        const auto iconRc = inner.removeFromLeft (iconS).withSizeKeepingCentre (iconS, iconS);
        inner.removeFromLeft (6);

        g.setColour (accent);
        g.drawRect (iconRc, 2);
        const int dotA = juce::jmax (3, iconS / 3);
        g.fillRect (iconRc.getRight() - dotA - 2, iconRc.getY() + 2, dotA, dotA);
        g.fillRect (iconRc.getX() + 2, iconRc.getBottom() - dotA - 2, dotA, dotA);
        g.fillRect (iconRc.getCentreX() - 1, iconRc.getCentreY() - 1, 3, 3);

        g.setFont (font);
        g.setColour (fg);
        g.drawText ("STEAM", inner, juce::Justification::centredLeft, false);
    }

    juce::String buildRightSpecLabel (const ShareCardMetadata& meta)
    {
        const auto skin  = sanitizeHeaderThemeLabel (meta.skinDisplayName);
        const auto theme = sanitizeHeaderThemeLabel (meta.themeDisplayName);
        if (skin.isNotEmpty() && theme.isNotEmpty())
        {
            if (skin.equalsIgnoreCase (theme))
                return skin;
            return skin + " // " + theme;
        }
        if (theme.isNotEmpty())
            return theme;
        if (skin.isNotEmpty())
            return skin;
        return "PINK XP";
    }
} // namespace

ShareCardMetadata ShareCardMetadata::fromCurrentStyle()
{
    ShareCardMetadata meta;
    meta.sourceBackdrop    = PinkXP::getBackdropMode();
    meta.includeSteamBadge = true;

    const auto curSkin = PinkXP::getCurrentSkin();
    for (const auto& s : PinkXP::getAllSkins())
    {
        if (s.id == curSkin)
        {
            meta.skinDisplayName = s.displayName;
            break;
        }
    }

    if (PinkXP::isCustomThemeActive())
    {
        const auto customName = PinkXP::getCustomThemeName().trim();
        meta.themeDisplayName = customName.isNotEmpty() ? customName : "Custom";
    }
    else
    {
        meta.themeDisplayName = PinkXP::getCurrentTheme().displayName;
    }

    // Pick 5 visually distinct signature colors from active theme
    // (minimum perceptual RGB distance >= 68 so no 2 swatches look identical in Black Pink or any theme!)
    auto colorDistSq = [] (juce::Colour a, juce::Colour b) noexcept -> int
    {
        const int dr = (int) a.getRed()   - (int) b.getRed();
        const int dg = (int) a.getGreen() - (int) b.getGreen();
        const int db = (int) a.getBlue()  - (int) b.getBlue();
        return dr * dr + dg * dg + db * db;
    };
    const float baseHue = PinkXP::sel.getHue();
    const juce::Colour compAccent  = juce::Colour::fromHSV (std::fmod (baseHue + 0.50f, 1.0f), 0.78f, 0.94f, 1.0f);
    const juce::Colour triadAccent = juce::Colour::fromHSV (std::fmod (baseHue + 0.30f, 1.0f), 0.72f, 0.92f, 1.0f);
    const juce::Colour candidates[] = {
        PinkXP::sel,
        PinkXP::accent2,
        PinkXP::chartAnchor,
        compAccent,
        triadAccent,
        PinkXP::pink200,
        PinkXP::ink,
        PinkXP::face,
        PinkXP::desktop,
        juce::Colour (0xff00f0ff),
        juce::Colour (0xffffdd33),
        juce::Colour (0xfff6f2f8),
        juce::Colour (0xff140c1a)
    };
    std::array<juce::Colour, 5> picked {};
    int pickedCount = 0;
    for (const auto& c : candidates)
    {
        if (pickedCount >= 5)
            break;
        bool distinct = true;
        for (int j = 0; j < pickedCount; ++j)
        {
            if (colorDistSq (picked[(size_t) j], c) < 68 * 68)
            {
                distinct = false;
                break;
            }
        }
        if (distinct)
            picked[(size_t) pickedCount++] = c;
    }
    while (pickedCount < 5)
        picked[(size_t) pickedCount++] = candidates[(size_t) pickedCount % 13];

    meta.paletteSwatches          = picked;
    meta.hasCustomPaletteSwatches = true;
    return meta;
}

void blitImageSoftwareCrisp (juce::Image& dst,
                             juce::Rectangle<int> dstBounds,
                             const juce::Image& src,
                             bool alphaBlendOverDst,
                             bool keyGreenScreen)
{
    if (! dst.isValid() || ! src.isValid())
        return;

    const auto clipped = dstBounds.getIntersection (dst.getBounds());
    if (clipped.isEmpty() || dstBounds.getWidth() <= 0 || dstBounds.getHeight() <= 0)
        return;

    const int sw = src.getWidth();
    const int sh = src.getHeight();
    if (sw <= 0 || sh <= 0)
        return;

    const juce::Image::BitmapData srcBd (src, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData dstBd (dst, juce::Image::BitmapData::readWrite);

    const float scaleX = static_cast<float> (sw) / static_cast<float> (dstBounds.getWidth());
    const float scaleY = static_cast<float> (sh) / static_cast<float> (dstBounds.getHeight());
    const bool downscale = (scaleX > 1.35f || scaleY > 1.35f);

    for (int y = clipped.getY(); y < clipped.getBottom(); ++y)
    {
        const float fy = (static_cast<float> (y - dstBounds.getY()) + 0.5f) * scaleY - 0.5f;
        const int y0 = juce::jlimit (0, sh - 1, static_cast<int> (std::floor (fy)));
        const int y1 = juce::jlimit (0, sh - 1, y0 + 1);
        const float wy = juce::jlimit (0.0f, 1.0f, fy - static_cast<float> (y0));

        const int boxY0 = downscale ? juce::jlimit (0, sh - 1, static_cast<int> (std::floor ((y - dstBounds.getY()) * scaleY))) : y0;
        const int boxY1 = downscale ? juce::jlimit (boxY0 + 1, sh, static_cast<int> (std::ceil ((y - dstBounds.getY() + 1) * scaleY))) : (y0 + 1);

        for (int x = clipped.getX(); x < clipped.getRight(); ++x)
        {
            uint32_t sr = 0, sg = 0, sb = 0, sa = 0;

            if (downscale)
            {
                const int boxX0 = juce::jlimit (0, sw - 1, static_cast<int> (std::floor ((x - dstBounds.getX()) * scaleX)));
                const int boxX1 = juce::jlimit (boxX0 + 1, sw, static_cast<int> (std::ceil ((x - dstBounds.getX() + 1) * scaleX)));

                uint32_t accR = 0, accG = 0, accB = 0, accA = 0, totalSamples = 0, solidSamples = 0;
                const int stepX = juce::jmax (1, (boxX1 - boxX0) / 3);
                const int stepY = juce::jmax (1, (boxY1 - boxY0) / 3);
                for (int sy = boxY0; sy < boxY1; sy += stepY)
                {
                    for (int sx = boxX0; sx < boxX1; sx += stepX)
                    {
                        const auto c = srcBd.getPixelColour (sx, sy);
                        const uint8_t a = c.getAlpha();
                        ++totalSamples;
                        if (keyGreenScreen && isChromaGreenPixel (c.getRed(), c.getGreen(), c.getBlue(), a))
                            continue;
                        accR += static_cast<uint32_t> (c.getRed())   * a;
                        accG += static_cast<uint32_t> (c.getGreen()) * a;
                        accB += static_cast<uint32_t> (c.getBlue())  * a;
                        accA += a;
                        ++solidSamples;
                    }
                }
                if (totalSamples == 0 || accA == 0 || solidSamples == 0)
                {
                    if (! alphaBlendOverDst && ! keyGreenScreen)
                        dstBd.setPixelColour (x, y, juce::Colours::black);
                    continue;
                }
                sa = accA / totalSamples;
                sr = accR / accA;
                sg = accG / accA;
                sb = accB / accA;
            }
            else
            {
                const float fx = (static_cast<float> (x - dstBounds.getX()) + 0.5f) * scaleX - 0.5f;
                const int x0 = juce::jlimit (0, sw - 1, static_cast<int> (std::floor (fx)));
                const int x1 = juce::jlimit (0, sw - 1, x0 + 1);
                const float wx = juce::jlimit (0.0f, 1.0f, fx - static_cast<float> (x0));

                const auto c00 = srcBd.getPixelColour (x0, y0);
                const auto c10 = srcBd.getPixelColour (x1, y0);
                const auto c01 = srcBd.getPixelColour (x0, y1);
                const auto c11 = srcBd.getPixelColour (x1, y1);

                const float w00 = (1.0f - wx) * (1.0f - wy);
                const float w10 = wx * (1.0f - wy);
                const float w01 = (1.0f - wx) * wy;
                const float w11 = wx * wy;

                const float a00 = (keyGreenScreen && isChromaGreenPixel (c00.getRed(), c00.getGreen(), c00.getBlue(), c00.getAlpha()))
                                      ? 0.0f : static_cast<float> (c00.getAlpha());
                const float a10 = (keyGreenScreen && isChromaGreenPixel (c10.getRed(), c10.getGreen(), c10.getBlue(), c10.getAlpha()))
                                      ? 0.0f : static_cast<float> (c10.getAlpha());
                const float a01 = (keyGreenScreen && isChromaGreenPixel (c01.getRed(), c01.getGreen(), c01.getBlue(), c01.getAlpha()))
                                      ? 0.0f : static_cast<float> (c01.getAlpha());
                const float a11 = (keyGreenScreen && isChromaGreenPixel (c11.getRed(), c11.getGreen(), c11.getBlue(), c11.getAlpha()))
                                      ? 0.0f : static_cast<float> (c11.getAlpha());

                const float aSum = a00 * w00 + a10 * w10 + a01 * w01 + a11 * w11;
                if (aSum < 0.5f)
                {
                    if (! alphaBlendOverDst && ! keyGreenScreen)
                        dstBd.setPixelColour (x, y, juce::Colours::black);
                    continue;
                }
                sa = static_cast<uint32_t> (juce::jlimit (0, 255, juce::roundToInt (aSum)));
                sr = static_cast<uint32_t> (juce::jlimit (0, 255, juce::roundToInt (
                    (c00.getRed() * a00 * w00 + c10.getRed() * a10 * w10
                     + c01.getRed() * a01 * w01 + c11.getRed() * a11 * w11) / aSum)));
                sg = static_cast<uint32_t> (juce::jlimit (0, 255, juce::roundToInt (
                    (c00.getGreen() * a00 * w00 + c10.getGreen() * a10 * w10
                     + c01.getGreen() * a01 * w01 + c11.getGreen() * a11 * w11) / aSum)));
                sb = static_cast<uint32_t> (juce::jlimit (0, 255, juce::roundToInt (
                    (c00.getBlue() * a00 * w00 + c10.getBlue() * a10 * w10
                     + c01.getBlue() * a01 * w01 + c11.getBlue() * a11 * w11) / aSum)));
            }

            if ((alphaBlendOverDst || keyGreenScreen) && sa < 255u)
            {
                const auto bg = dstBd.getPixelColour (x, y);
                const uint32_t invA = 255u - sa;
                const uint8_t outR = static_cast<uint8_t> ((sr * sa + bg.getRed()   * invA + 127u) / 255u);
                const uint8_t outG = static_cast<uint8_t> ((sg * sa + bg.getGreen() * invA + 127u) / 255u);
                const uint8_t outB = static_cast<uint8_t> ((sb * sa + bg.getBlue()  * invA + 127u) / 255u);
                dstBd.setPixelColour (x, y, juce::Colour::fromRGB (outR, outG, outB));
            }
            else
            {
                dstBd.setPixelColour (x, y, juce::Colour::fromRGB (
                    static_cast<uint8_t> (sr), static_cast<uint8_t> (sg), static_cast<uint8_t> (sb)));
            }
        }
    }
}

juce::Point<int> computeOutputDimensions (juce::Point<int> sourceSize,
                                          AspectRatio ratio) noexcept
{
    if (ratio == AspectRatio::landscape16x9)
        return { 1920, 1080 };
    if (ratio == AspectRatio::portrait3x4)
        return { 1440, 1920 };

    // AspectRatio::current — crisp framed fit around source workspace + compact top editorial brand strip (zero crop!)
    const int srcW = juce::jmax (320, sourceSize.x);
    const int srcH = juce::jmax (200, sourceSize.y);

    double scale = 1.0;
    if (srcW < 960 && srcH < 640)
        scale = juce::jmin (960.0 / (double) srcW, 1.5);
    const double maxDim = (double) juce::jmax (srcW, srcH) * scale;
    if (maxDim > 1680.0)
        scale *= 1680.0 / maxDim;

    const int frameW   = juce::jmax (320, juce::roundToInt ((double) srcW * scale));
    const int frameH   = juce::jmax (200, juce::roundToInt ((double) srcH * scale));
    const int padX     = juce::jlimit (28, 56, frameW / 24);
    const int hdrTop   = 18;
    const int hdrH     = juce::jlimit (48, 58, frameW / 19);
    const int hdrGap   = 16;
    const int padBot   = juce::jlimit (24, 44, frameH / 22);
    const int specH    = juce::jlimit (56, 76, frameW / 18);

    // Align to even pixel dimensions (clean for video/social upload pipelines)
    const int outW = ((frameW + padX * 2) + 1) & ~1;
    const int outH = ((frameH + hdrTop + hdrH + hdrGap + padBot + specH) + 1) & ~1;
    return { juce::jlimit (640, 1920, outW), juce::jlimit (420, 1920, outH) };
}

ShareCardRenderResult renderShareCard (const juce::Image& capturedWorkspace,
                                       AspectRatio ratio,
                                       const ShareCardMetadata& meta)
{
    ShareCardRenderResult result;

    const juce::Point<int> srcSize = capturedWorkspace.isValid()
                                         ? juce::Point<int> (capturedWorkspace.getWidth(), capturedWorkspace.getHeight())
                                         : juce::Point<int> (1120, 680);
    const juce::Point<int> outSize = computeOutputDimensions (srcSize, ratio);
    const int outW = outSize.x;
    const int outH = outSize.y;

    result.image = juce::Image (juce::Image::ARGB, outW, outH, true, juce::SoftwareImageType {});
    juce::Graphics g (result.image);

    // Theme-matched Y2K hard-pixel showcase palette (high contrast, zero gradients)
    const bool isLightTheme = (PinkXP::face.getPerceivedBrightness() >= 0.45f);
    result.usedLightMat     = isLightTheme;

    const juce::Colour matBg    = isLightTheme
                                      ? PinkXP::content.interpolatedWith (juce::Colour (0xfff6f4f8), 0.40f)
                                      : PinkXP::desktop.interpolatedWith (juce::Colour (0xff0b0810), 0.76f);
    const juce::Colour matGrid  = isLightTheme
                                      ? PinkXP::dark.withAlpha (0.11f)
                                      : PinkXP::sel.withAlpha (0.14f);
    const juce::Colour bezelOut = PinkXP::dark;
    const juce::Colour bezelIn  = PinkXP::sel;
    const juce::Colour shadowCol = isLightTheme
                                       ? PinkXP::dark.withAlpha (0.88f)
                                       : juce::Colour (0xff050308);
    const juce::Colour wellBg   = isLightTheme
                                      ? PinkXP::content.interpolatedWith (juce::Colours::white, 0.30f)
                                      : juce::Colour (0xff100a14);
    const juce::Colour wellGrid = isLightTheme
                                      ? PinkXP::dark.withAlpha (0.09f)
                                      : PinkXP::sel.withAlpha (0.16f);
    const juce::Colour panelBg  = isLightTheme
                                      ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.55f)
                                      : juce::Colour (0xff140e1a);
    const juce::Colour chipBg   = isLightTheme
                                      ? PinkXP::content.interpolatedWith (juce::Colours::white, 0.45f)
                                      : juce::Colour (0xff1b1324);
    const juce::Colour specBg   = isLightTheme
                                      ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.45f)
                                      : juce::Colour (0xff0e0a12);
    const juce::Colour specFg   = isLightTheme
                                      ? (PinkXP::ink.getPerceivedBrightness() < 0.30f ? PinkXP::ink : juce::Colour (0xff1a0c16))
                                      : juce::Colour (0xfff6f2f8);
    const juce::Colour specSub  = isLightTheme
                                      ? PinkXP::dark.interpolatedWith (specFg, 0.45f)
                                      : (PinkXP::pink200.getPerceivedBrightness() > 0.55f
                                             ? PinkXP::pink200
                                             : juce::Colour (0xffd8d0e2));
    const juce::Colour steamBg  = isLightTheme
                                      ? PinkXP::content.interpolatedWith (juce::Colours::white, 0.50f)
                                      : juce::Colour (0xff191322);
    const juce::Colour steamOut = isLightTheme ? PinkXP::dark : PinkXP::sel;
    const juce::Colour borderAccent = isLightTheme ? PinkXP::dark : PinkXP::sel;

    // 1) Crisp hard-pixel grid mat
    const int gridStep = (outW >= 1400) ? 32 : 24;
    drawShowcasePixelGrid (g, { 0, 0, outW, outH }, matBg, matGrid, gridStep);

    // 2) Bottom minimal spec bar geometry
    const int specBarH = (ratio == AspectRatio::portrait3x4)   ? 94
                       : (ratio == AspectRatio::landscape16x9) ? 80
                       : juce::jlimit (58, 76, outW / 18);
    result.specBarBounds = { 0, outH - specBarH, outW, specBarH };

    const std::array<juce::Colour, 5> activeSwatches = meta.hasCustomPaletteSwatches
        ? meta.paletteSwatches
        : std::array<juce::Colour, 5> { PinkXP::sel, PinkXP::chartAnchor, PinkXP::accent2, PinkXP::face, PinkXP::desktop };

    const bool showWinampSpotlight = meta.winamp.present;
    const int  winampBandH = showWinampSpotlight
                                 ? (ratio == AspectRatio::portrait3x4 ? 164
                                    : (ratio == AspectRatio::landscape16x9 ? 148 : juce::jlimit (108, 136, outH / 5)))
                                 : 0;
    const int  winampBandGap = showWinampSpotlight ? 18 : 0;

    // 3) Available stage area above bottom spec bar
    const int marginX = (ratio == AspectRatio::portrait3x4)   ? 36
                      : (ratio == AspectRatio::landscape16x9) ? 48
                      : juce::jlimit (28, 44, outW / 26);

    // Portrait 3:4 editorial masthead + dynamic lower active module roster geometry
    juce::StringArray portraitChips;
    if (ratio == AspectRatio::portrait3x4)
    {
        for (const auto& name : meta.activeModuleNames)
        {
            const auto trimmed = name.trim().toUpperCase();
            if (trimmed.isNotEmpty() && ! portraitChips.contains (trimmed))
                portraitChips.add (trimmed);
        }
        if (portraitChips.isEmpty())
            portraitChips.add ("LIVE WORKSPACE");
    }

    const int topStripTop = (ratio == AspectRatio::portrait3x4)   ? 30
                          : (ratio == AspectRatio::landscape16x9) ? 20
                          : 18;
    const int topStripH   = (ratio == AspectRatio::portrait3x4)   ? 144
                          : (ratio == AspectRatio::landscape16x9) ? 62
                          : juce::jlimit (48, 58, outW / 19);
    const int portraitChipRows        = (portraitChips.size() > 5) ? 2 : 1;
    const int portraitRosterH         = (portraitChipRows == 1) ? 146 : 214;
    const int portraitRosterBottomPad = 24;

    const int marginTop = (ratio == AspectRatio::portrait3x4)   ? (topStripTop + topStripH + 24)
                        : (ratio == AspectRatio::landscape16x9) ? (topStripTop + topStripH + 20)
                        : (topStripTop + topStripH + 16);
    const int marginBot = (ratio == AspectRatio::portrait3x4)
                              ? (portraitRosterH + portraitRosterBottomPad + winampBandH + winampBandGap + 24)
                        : (ratio == AspectRatio::landscape16x9)
                              ? (winampBandH + winampBandGap + 26)
                              : (winampBandH + winampBandGap + juce::jlimit (22, 34, outH / 24));

    const juce::Rectangle<int> stageArea (
        marginX,
        marginTop,
        juce::jmax (120, outW - marginX * 2),
        juce::jmax (120, result.specBarBounds.getY() - marginTop - marginBot));

    // Optimization #05: Top Editorial Brand Header Strip on BOTH Current (default tab) and 16:9 Landscape
    if (ratio == AspectRatio::current || ratio == AspectRatio::landscape16x9)
    {
        const juce::Rectangle<int> hdrStrip (marginX, topStripTop, outW - marginX * 2, topStripH);
        result.headerStripBounds = hdrStrip;

        const int hdrShadow = (ratio == AspectRatio::landscape16x9) ? 5 : 4;
        g.setColour (shadowCol);
        g.fillRect (hdrStrip.translated (hdrShadow, hdrShadow));
        g.setColour (panelBg);
        g.fillRect (hdrStrip);
        g.setColour (borderAccent);
        g.drawRect (hdrStrip, 2);

        const int railW = (outW >= 1200) ? 10 : 8;
        const int railPadY = juce::jmax (8, topStripH / 5);
        g.setColour (PinkXP::sel);
        g.fillRect (hdrStrip.getX() + 12, hdrStrip.getY() + railPadY, railW, hdrStrip.getHeight() - railPadY * 2);

        // Right: mini 8-bar pixel EQ motif + 5 active theme palette color swatches
        const bool compactHdr = (outW < 920);
        const int eqBars      = 8;
        const int eqBarW      = compactHdr ? 5 : 8;
        const int eqGap       = compactHdr ? 3 : 4;
        const int eqTotalW    = eqBars * eqBarW + (eqBars - 1) * eqGap;
        const int eqX         = hdrStrip.getRight() - (compactHdr ? 12 : 18) - eqTotalW;
        const int eqMaxH      = juce::jmax (16, topStripH - 18);
        const int eqBaseY     = hdrStrip.getBottom() - 9;
        static constexpr float kEqNorm[8] = { 0.34f, 0.64f, 0.90f, 0.48f, 0.80f, 1.00f, 0.58f, 0.38f };
        for (int b = 0; b < eqBars; ++b)
        {
            const int bh = juce::jmax (6, juce::roundToInt ((float) eqMaxH * kEqNorm[b]));
            const int bx = eqX + b * (eqBarW + eqGap);
            g.setColour (b % 2 == 0 ? PinkXP::sel : PinkXP::chartAnchor);
            g.fillRect (bx, eqBaseY - bh, eqBarW, bh);
            g.setColour (isLightTheme ? PinkXP::dark : juce::Colour (0xff050308));
            g.drawRect (bx, eqBaseY - bh, eqBarW, bh, 1);
        }

        const int chipSz      = juce::jlimit (18, 26, topStripH - 24);
        const int chipGap     = compactHdr ? 5 : 8;
        const int totalChipsW = 5 * chipSz + 4 * chipGap;
        int cx                = eqX - (compactHdr ? 14 : 24) - totalChipsW;
        const int cy          = hdrStrip.getCentreY() - chipSz / 2;
        for (int i = 0; i < 5; ++i)
        {
            const juce::Rectangle<int> chipRc (cx, cy, chipSz, chipSz);
            g.setColour (activeSwatches[(size_t) i]);
            g.fillRect (chipRc);
            g.setColour (isLightTheme ? PinkXP::dark : specFg.withAlpha (0.85f));
            g.drawRect (chipRc, 2);
            cx += chipSz + chipGap;
        }

        const int textLeft  = hdrStrip.getX() + 12 + railW + 12;
        const int textRight = eqX - (compactHdr ? 14 : 24) - totalChipsW - 14;
        const int availTextW = juce::jmax (80, textRight - textLeft);
        const juce::String themeLabel = sanitizeHeaderThemeLabel (meta.themeDisplayName);

        if (ratio == AspectRatio::landscape16x9)
        {
            const juce::String kHdrTitle ("Y2K METER // DESK SETUP");
            const juce::String kHdrSub = "01 // " + themeLabel;
            const auto hdrFont = PinkXP::getNoteFont (22.0f, juce::Font::bold);
            const auto subFont = PinkXP::getNoteFont (12.5f, juce::Font::bold);
            g.setFont (hdrFont);
            g.setColour (specFg);
            g.drawText (kHdrTitle, textLeft, hdrStrip.getY(), juce::jmin (460, availTextW), hdrStrip.getHeight(),
                        juce::Justification::centredLeft, true);

            if (availTextW > 480)
            {
                g.setFont (subFont);
                g.setColour (specSub);
                g.drawText (kHdrSub, textLeft + 468, hdrStrip.getY(), availTextW - 468, hdrStrip.getHeight(),
                            juce::Justification::centredLeft, true);
            }
        }
        else
        {
            // AspectRatio::current compact editorial brand strip: Y2K METER + active theme pill/tag
            const float titlePt = juce::jlimit (14.0f, 20.0f, (float) outW / 54.0f);
            const float themePt = juce::jlimit (10.5f, 13.5f, (float) outW / 78.0f);
            const auto hdrFont   = PinkXP::getNoteFont (titlePt, juce::Font::bold);
            const auto themeFont = PinkXP::getNoteFont (themePt, juce::Font::bold);

            const juce::String brandText ("Y2K METER");
            const int brandW = juce::jmin (availTextW,
                                           (int) std::ceil (juce::GlyphArrangement::getStringWidth (hdrFont, brandText)) + 10);
            g.setFont (hdrFont);
            g.setColour (specFg);
            g.drawText (brandText, textLeft, hdrStrip.getY(), brandW, hdrStrip.getHeight(),
                        juce::Justification::centredLeft, false);

            const int remW = availTextW - brandW - 12;
            if (remW >= 56)
            {
                const juce::String tagText = "// " + themeLabel;
                g.setFont (themeFont);
                g.setColour (isLightTheme ? PinkXP::dark : (PinkXP::sel.getPerceivedBrightness() > 0.32f ? PinkXP::sel : specSub));
                g.drawText (tagText, textLeft + brandW + 10, hdrStrip.getY(), remW, hdrStrip.getHeight(),
                            juce::Justification::centredLeft, true);
            }
        }
    }

    // Portrait 3:4 editorial masthead card (balanced Xiaohongshu / Douyin poster framing, zero duplicate skin text)
    if (ratio == AspectRatio::portrait3x4)
    {
        const juce::Rectangle<int> hdrCard (marginX, topStripTop, outW - marginX * 2, topStripH);
        result.headerStripBounds = hdrCard;

        // Hard offset shadow behind masthead card
        g.setColour (shadowCol);
        g.fillRect (hdrCard.translated (6, 6));

        g.setColour (panelBg);
        g.fillRect (hdrCard);
        g.setColour (borderAccent);
        g.drawRect (hdrCard, 2);

        // Left vertical accent stripe
        g.setColour (PinkXP::sel);
        g.fillRect (hdrCard.getX() + 18, hdrCard.getY() + 18, 12, hdrCard.getHeight() - 36);

        const auto hdrTitleFont = PinkXP::getNoteFont (34.0f, juce::Font::bold);
        const auto hdrSubFont   = PinkXP::getNoteFont (15.0f, juce::Font::bold);
        const auto hdrTagFont   = PinkXP::getNoteFont (13.0f, juce::Font::bold);
        const juce::String hdrTitleText ("Y2K METER // DESK SETUP");
        const juce::String hdrSubText   ("LIVE AUDIO VISUALIZER WORKSPACE");
        const juce::String hdrMetaTag   ("01 // REAL-TIME CANVAS CAPTURE");

        const int textLeft = hdrCard.getX() + 46;
        const int textW    = hdrCard.getWidth() - 320;
        g.setFont (hdrTitleFont);
        g.setColour (specFg);
        g.drawText (hdrTitleText, textLeft, hdrCard.getY() + 16, textW, 44,
                    juce::Justification::centredLeft, true);

        g.setFont (hdrSubFont);
        g.setColour (specSub);
        g.drawText (hdrSubText, textLeft, hdrCard.getY() + 64, textW, 24,
                    juce::Justification::centredLeft, true);

        g.setFont (hdrTagFont);
        g.setColour (PinkXP::sel);
        g.drawText (hdrMetaTag, textLeft, hdrCard.getY() + 96, textW, 22,
                    juce::Justification::centredLeft, true);

        // Right 5-chip active theme palette swatch strip + pixel signal bar (hard 2px squares, zero blur)
        constexpr int chipSz = 34;
        constexpr int chipGap = 10;
        const int totalChipsW = 5 * chipSz + 4 * chipGap;
        int cx = hdrCard.getRight() - 24 - totalChipsW;
        const int cy = hdrCard.getY() + 20;
        for (int i = 0; i < 5; ++i)
        {
            const juce::Rectangle<int> chipRc (cx, cy, chipSz, chipSz);
            g.setColour (activeSwatches[(size_t) i]);
            g.fillRect (chipRc);
            g.setColour (isLightTheme ? PinkXP::dark : specFg.withAlpha (0.85f));
            g.drawRect (chipRc, 2);
            cx += chipSz + chipGap;
        }

        // Crisp 8-bar pixel equalizer accent below palette chips
        const int eqX = hdrCard.getRight() - 24 - totalChipsW;
        const int eqY = cy + chipSz + 18;
        const int barHeights[8] = { 16, 30, 44, 24, 38, 48, 28, 18 };
        const int eqBarW = (totalChipsW - 7 * 6) / 8;
        for (int b = 0; b < 8; ++b)
        {
            const int bh = barHeights[b];
            const int bx = eqX + b * (eqBarW + 6);
            g.setColour (b % 2 == 0 ? PinkXP::sel : PinkXP::chartAnchor);
            g.fillRect (bx, eqY + (48 - bh), eqBarW, bh);
            g.setColour (isLightTheme ? PinkXP::dark : juce::Colour (0xff050308));
            g.drawRect (bx, eqY + (48 - bh), eqBarW, bh, 2);
        }
    }

    // 4) Fit captured workspace inside stageArea preserving exact aspect ratio (zero stretch, zero crop)
    const double srcAspect = (double) srcSize.x / (double) juce::jmax (1, srcSize.y);
    const double stgAspect = (double) stageArea.getWidth() / (double) juce::jmax (1, stageArea.getHeight());
    int innerW = stageArea.getWidth() - 8;
    int innerH = stageArea.getHeight() - 8;
    if (srcAspect > stgAspect)
        innerH = juce::jmax (64, juce::roundToInt ((double) innerW / srcAspect));
    else
        innerW = juce::jmax (64, juce::roundToInt ((double) innerH * srcAspect));

    const int bezelPad = 4; // 2px outer dark + 2px inner accent
    const int frameW = innerW + bezelPad * 2;
    const int frameH = innerH + bezelPad * 2;
    result.frameBounds = stageArea.withSizeKeepingCentre (frameW, frameH);
    const auto contentRc = result.frameBounds.reduced (bezelPad);

    // Subtle registration crosshairs near outer showcase corners
    const auto crossCol = isLightTheme ? PinkXP::dark.withAlpha (0.55f) : PinkXP::sel.withAlpha (0.55f);
    drawCornerCrosshair (g, marginX / 2, 12, 5, crossCol);
    drawCornerCrosshair (g, outW - marginX / 2, 12, 5, crossCol);
    drawCornerCrosshair (g, marginX / 2, result.specBarBounds.getY() - 16, 5, crossCol);
    drawCornerCrosshair (g, outW - marginX / 2, result.specBarBounds.getY() - 16, 5, crossCol);

    // 5) Hard pixel offset shadow behind the framed workspace (0 blur!)
    const int shadowOff = (outW >= 1400) ? 10 : 7;
    g.setColour (shadowCol);
    g.fillRect (result.frameBounds.translated (shadowOff, shadowOff));

    // 6) Crisp theme-matched showcase backing inside the workspace frame (handles Transparent & Green Screen cleanly!)
    drawShowcasePixelGrid (g, contentRc, wellBg, wellGrid, 24);

    if (capturedWorkspace.isValid())
    {
        const bool isTransparent = (meta.sourceBackdrop == PinkXP::BackdropMode::transparent
                                    || meta.sourceBackdrop == PinkXP::BackdropMode::transparentClickThrough);
        const bool isGreenScreen = (meta.sourceBackdrop == PinkXP::BackdropMode::greenScreen);
        blitImageSoftwareCrisp (result.image, contentRc, capturedWorkspace, isTransparent, isGreenScreen);
    }

    // 7) Hard 2px double Y2K bezel around the captured workspace (strictly 0px corners!)
    g.setColour (bezelIn);
    g.drawRect (result.frameBounds.reduced (2), 2);
    g.setColour (bezelOut);
    g.drawRect (result.frameBounds, 2);

    // 7b) Dedicated "NOW SPINNING // WINAMP 2.x" Spotlight Band (whenever Winamp is active!)
    if (showWinampSpotlight)
    {
        const int spotY = (ratio == AspectRatio::portrait3x4)
                              ? (result.specBarBounds.getY() - portraitRosterBottomPad - portraitRosterH - winampBandGap - winampBandH)
                              : (result.specBarBounds.getY() - 20 - winampBandH);
        const juce::Rectangle<int> spotRc (marginX, spotY, outW - marginX * 2, winampBandH);
        result.winampSpotlightBounds = spotRc;

        g.setColour (shadowCol);
        g.fillRect (spotRc.translated (6, 6));
        g.setColour (panelBg);
        g.fillRect (spotRc);
        g.setColour (borderAccent);
        g.drawRect (spotRc, 2);

        // Left accent rail
        g.setColour (PinkXP::sel);
        g.fillRect (spotRc.getX() + 10, spotRc.getY() + 10, 8, spotRc.getHeight() - 20);

        auto inner = spotRc.reduced (14, 10).withTrimmedLeft (14);

        const juce::Image& visualRef = meta.winamp.deckSnapshot.isValid()
                                           ? meta.winamp.deckSnapshot
                                           : meta.winamp.albumArt;
        if (visualRef.isValid())
        {
            const int maxThumbW = juce::jmin (inner.getWidth() * 38 / 100, (outW >= 1400) ? 380 : 250);
            const int maxThumbH = inner.getHeight();
            const double imgAsp = (double) visualRef.getWidth() / (double) juce::jmax (1, visualRef.getHeight());
            int th = maxThumbH;
            int tw = juce::roundToInt ((double) th * imgAsp);
            if (tw > maxThumbW)
            {
                tw = maxThumbW;
                th = juce::jmin (maxThumbH, juce::roundToInt ((double) tw / imgAsp));
            }
            const auto thumbRc = inner.removeFromLeft (juce::jmax (96, tw)).withSizeKeepingCentre (juce::jmax (96, tw), juce::jmax (56, th));
            g.setColour (wellBg);
            g.fillRect (thumbRc);
            blitImageSoftwareCrisp (result.image, thumbRc.reduced (2), visualRef, true, false);
            g.setColour (PinkXP::sel);
            g.drawRect (thumbRc, 2);
            inner.removeFromLeft (18);
        }

        if (meta.winamp.deckSnapshot.isValid() && meta.winamp.albumArt.isValid() && inner.getWidth() > 380)
        {
            const int artSide = juce::jmin (inner.getHeight(), 112);
            const auto artRc  = inner.removeFromLeft (artSide).withSizeKeepingCentre (artSide, artSide);
            g.setColour (wellBg);
            g.fillRect (artRc);
            blitImageSoftwareCrisp (result.image, artRc.reduced (2), meta.winamp.albumArt, true, false);
            g.setColour (borderAccent);
            g.drawRect (artRc, 2);
            inner.removeFromLeft (16);
        }

        const int ledChipW = (outW >= 1400) ? 68 : 50;
        const int ledChipH = (outW >= 1400) ? 32 : 24;
        const int ledGap   = 8;
        const int ledsTotalW = 3 * ledChipW + 2 * ledGap;
        auto ledArea = inner.removeFromRight (ledsTotalW);
        inner.removeFromRight (16);

        struct LedSpec { const char* name; bool active; };
        const LedSpec leds[3] = {
            { "EQ",  meta.winamp.hasEq },
            { "PL",  meta.winamp.hasPlaylist },
            { "ART", meta.winamp.hasArtDeck }
        };
        const auto ledFont = PinkXP::getNoteFont ((outW >= 1400) ? 14.0f : 11.0f, juce::Font::bold);
        int lx = ledArea.getX();
        const int ly = ledArea.getCentreY() - ledChipH / 2;
        for (int i = 0; i < 3; ++i)
        {
            const juce::Rectangle<int> cRc (lx, ly, ledChipW, ledChipH);
            g.setColour (leds[i].active ? PinkXP::sel : chipBg);
            g.fillRect (cRc);
            g.setColour (borderAccent);
            g.drawRect (cRc, 2);
            g.setFont (ledFont);
            g.setColour (leds[i].active ? PinkXP::selInk : specSub);
            g.drawText (leds[i].name, cRc, juce::Justification::centred, false);
            lx += ledChipW + ledGap;
        }

        const auto tagFont   = PinkXP::getNoteFont ((outW >= 1400) ? 13.0f : 10.5f, juce::Font::bold);
        const auto titleFont = PinkXP::getNoteFont ((outW >= 1400) ? 24.0f : 16.5f, juce::Font::bold);
        const auto skinFont  = PinkXP::getNoteFont ((outW >= 1400) ? 13.0f : 10.5f, juce::Font::bold);

        const int row1H = juce::jmax (18, inner.getHeight() / 4);
        const int row2H = juce::jmax (26, inner.getHeight() * 44 / 100);
        auto r1 = inner.removeFromTop (row1H);
        auto r2 = inner.removeFromTop (row2H);
        auto r3 = inner;

        const juce::String kSpinTag ("NOW SPINNING // WINAMP 2.x");
        g.setFont (tagFont);
        g.setColour (PinkXP::sel);
        g.drawText (kSpinTag, r1, juce::Justification::centredLeft, true);

        const juce::String trackText = meta.winamp.trackTitle.trim().isNotEmpty()
                                           ? meta.winamp.trackTitle.trim()
                                           : juce::String ("Y2K METER RETRO DECK");
        g.setFont (titleFont);
        g.setColour (specFg);
        g.drawText (trackText, r2, juce::Justification::centredLeft, true);

        const juce::String skinLabel = "SKIN: " + (meta.winamp.skinName.trim().isNotEmpty()
                                                       ? meta.winamp.skinName.trim().toUpperCase()
                                                       : juce::String ("Y2K VECTOR SKIN"));
        const int pillW = juce::jmin (r3.getWidth(), (int) std::ceil (juce::GlyphArrangement::getStringWidth (skinFont, skinLabel)) + 22);
        const auto pillRc = r3.withWidth (juce::jmax (80, pillW)).withSizeKeepingCentre (juce::jmax (80, pillW), juce::jmin (26, r3.getHeight()));
        g.setColour (chipBg);
        g.fillRect (pillRc);
        g.setColour (borderAccent);
        g.drawRect (pillRc, 1);
        g.setFont (skinFont);
        g.setColour (specSub);
        g.drawText (skinLabel, pillRc.reduced (8, 0), juce::Justification::centredLeft, true);
    }

    // Portrait 3:4 lower Active Modules Roster panel (zero duplicate skin/theme text, zero WS #ID, zero share codes!)
    if (ratio == AspectRatio::portrait3x4)
    {
        const int rosterY = result.specBarBounds.getY() - portraitRosterBottomPad - portraitRosterH;
        const juce::Rectangle<int> rosterPanel (marginX, rosterY, outW - marginX * 2, portraitRosterH);
        result.moduleRosterBounds = rosterPanel;

        g.setColour (shadowCol);
        g.fillRect (rosterPanel.translated (6, 6));

        g.setColour (panelBg);
        g.fillRect (rosterPanel);
        g.setColour (borderAccent);
        g.drawRect (rosterPanel, 2);

        const auto headerBar = rosterPanel.withHeight (46);
        g.setColour (isLightTheme ? PinkXP::face : juce::Colour (0xff1d1426));
        g.fillRect (headerBar);
        g.setColour (borderAccent);
        g.fillRect (headerBar.getX(), headerBar.getBottom() - 2, headerBar.getWidth(), 2);

        const auto hdrFont  = PinkXP::getNoteFont (16.0f, juce::Font::bold);
        const auto chipFont = PinkXP::getNoteFont (19.0f, juce::Font::bold);
        const auto& chipsToDraw = portraitChips;

        const juce::String rosterTitle ("02 // ACTIVE MODULE RACK");
        const juce::String rosterCount (juce::String (chipsToDraw.size()) + " MODULES LIVE");

        g.setFont (hdrFont);
        g.setColour (specFg);
        g.drawText (rosterTitle, headerBar.reduced (20, 0).withTrimmedRight (240),
                    juce::Justification::centredLeft, true);
        g.setColour (PinkXP::sel);
        g.drawText (rosterCount, headerBar.reduced (20, 0).withTrimmedLeft (headerBar.getWidth() - 280),
                    juce::Justification::centredRight, true);

        const auto chipArea = rosterPanel.withTrimmedTop (46).reduced (22, 22);
        const int chipH = 56;
        const int gapX  = 16;
        const int gapY  = 18;
        int curX = chipArea.getX();
        int curY = chipArea.getY();

        const int maxChips = juce::jmin (chipsToDraw.size(), 10);
        for (int i = 0; i < maxChips; ++i)
        {
            const juce::String& label = chipsToDraw[i];
            const int textW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (chipFont, label));
            const int chipW = juce::jlimit (156, chipArea.getWidth(), textW + 62);

            if (curX > chipArea.getX() && curX + chipW > chipArea.getRight())
            {
                curX = chipArea.getX();
                curY += chipH + gapY;
            }
            if (curY + chipH > chipArea.getBottom())
                break;

            const juce::Rectangle<int> cRc (curX, curY, chipW, chipH);
            g.setColour (shadowCol);
            g.fillRect (cRc.translated (3, 3));

            g.setColour (chipBg);
            g.fillRect (cRc);
            g.setColour (borderAccent);
            g.drawRect (cRc, 2);

            const juce::Rectangle<int> dot (cRc.getX() + 14, cRc.getCentreY() - 6, 12, 12);
            g.setColour (i % 2 == 0 ? PinkXP::sel : PinkXP::chartAnchor);
            g.fillRect (dot);
            g.setColour (isLightTheme ? PinkXP::dark : juce::Colour (0xff050308));
            g.drawRect (dot, 1);

            g.setFont (chipFont);
            g.setColour (specFg);
            g.drawText (label, cRc.withTrimmedLeft (36).withTrimmedRight (12),
                        juce::Justification::centredLeft, true);

            curX += chipW + gapX;
        }
    }

    // 8) Minimal Bottom Spec Bar (exact PRD v2.0 contract)
    {
        auto bar = result.specBarBounds;
        g.setColour (specBg);
        g.fillRect (bar);

        g.setColour (isLightTheme ? PinkXP::dark : PinkXP::sel);
        g.fillRect (bar.getX(), bar.getY(), bar.getWidth(), 2);

        const int padX = (outW >= 1400) ? 36 : 24;
        auto work = bar.withTrimmedTop (2).reduced (padX, 0);

        const float mainPt  = (outW >= 1400) ? 20.0f : juce::jlimit (13.0f, 18.0f, (float) outW / 72.0f);
        const float rightPt = (outW >= 1400) ? 16.0f : juce::jlimit (11.5f, 15.0f, (float) outW / 86.0f);
        const auto leftFont  = PinkXP::getNoteFont (mainPt,  juce::Font::bold);
        const auto rightFont = PinkXP::getNoteFont (rightPt, juce::Font::bold);

        result.leftSpecText  = "Y2K METER // FREE & OPEN-SOURCE";
        result.rightSpecText = buildRightSpecLabel (meta);

        // Right side first: crisp IISAACBEATS.CN site pill + Skin/Theme label
        {
            const juce::String siteText ("IISAACBEATS.CN");
            const auto siteFont = PinkXP::getNoteFont ((outW >= 1400) ? 13.5f : 10.5f, juce::Font::bold);
            const int siteW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (siteFont, siteText)) + 20;
            const int siteH = juce::jlimit (26, 38, work.getHeight() - 24);
            if (work.getWidth() > siteW + 260)
            {
                const auto siteRc = work.removeFromRight (siteW).withSizeKeepingCentre (siteW, siteH);
                g.setColour (steamBg);
                g.fillRect (siteRc);
                g.setColour (steamOut);
                g.drawRect (siteRc, 2);
                g.setFont (siteFont);
                g.setColour (specFg);
                g.drawText (siteText, siteRc, juce::Justification::centred, false);
                work.removeFromRight (16);
            }
        }

        const int rightTextW = juce::jmin (work.getWidth() / 2,
                                           (int) std::ceil (juce::GlyphArrangement::getStringWidth (rightFont, result.rightSpecText)) + 12);
        if (rightTextW > 24)
        {
            const auto rightRc = work.removeFromRight (rightTextW);
            g.setFont (rightFont);
            g.setColour (specSub);
            g.drawText (result.rightSpecText, rightRc, juce::Justification::centredRight, true);
            work.removeFromRight (16);
        }

        const int sq = (outW >= 1400) ? 12 : 9;
        const auto sqRc = work.removeFromLeft (sq).withSizeKeepingCentre (sq, sq);
        g.setColour (PinkXP::sel);
        g.fillRect (sqRc);
        if (isLightTheme)
        {
            g.setColour (PinkXP::dark);
            g.drawRect (sqRc, 1);
        }
        work.removeFromLeft (12);

        const int leftMainW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (leftFont, result.leftSpecText)) + 8;
        const auto leftTextRc = work.removeFromLeft (juce::jmin (work.getWidth(), leftMainW));
        g.setFont (leftFont);
        g.setColour (specFg);
        g.drawText (result.leftSpecText, leftTextRc, juce::Justification::centredLeft, true);

        if (meta.includeSteamBadge)
        {
            const juce::String ctaText ("FREE ON STEAM | WIN & MAC");
            const auto ctaFont = PinkXP::getNoteFont ((outW >= 1400) ? 13.5f : 10.5f, juce::Font::bold);
            const int badgeH = juce::jlimit (26, 38, work.getHeight() - 24);
            const int ctaW   = (int) std::ceil (juce::GlyphArrangement::getStringWidth (ctaFont, ctaText)) + badgeH + 14;
            if (work.getWidth() >= ctaW + 14)
            {
                work.removeFromLeft (14);
                result.steamBadgeBounds = work.removeFromLeft (ctaW).withSizeKeepingCentre (ctaW, badgeH);
                g.setColour (PinkXP::sel);
                g.fillRect (result.steamBadgeBounds);
                g.setColour (isLightTheme ? PinkXP::dark : juce::Colour (0xff050308));
                g.drawRect (result.steamBadgeBounds, 2);

                auto inner = result.steamBadgeBounds.reduced (6, 2);
                const int iconS = juce::jlimit (10, 16, inner.getHeight() - 6);
                const auto iconRc = inner.removeFromLeft (iconS).withSizeKeepingCentre (iconS, iconS);
                inner.removeFromLeft (6);
                g.setColour (PinkXP::selInk);
                g.drawRect (iconRc, 2);
                g.fillRect (iconRc.getCentreX() - 1, iconRc.getCentreY() - 1, 3, 3);
                g.setFont (ctaFont);
                g.setColour (PinkXP::selInk);
                g.drawText (ctaText, inner, juce::Justification::centredLeft, false);
            }
            else if (work.getWidth() >= 76)
            {
                work.removeFromLeft (10);
                result.steamBadgeBounds = work.removeFromLeft (juce::jmin (work.getWidth(), 96)).withSizeKeepingCentre (juce::jmin (work.getWidth(), 96), badgeH);
                drawPixelSteamBadge (g, result.steamBadgeBounds, ctaFont, steamBg, steamOut, PinkXP::sel, specFg);
            }
        }
    }

    // 9) Outer 2px crisp border around the entire exported card (0px corners!)
    g.setColour (PinkXP::dark);
    g.drawRect (0, 0, outW, outH, 2);

    return result;
}

juce::String makeDefaultShareCardFilename (juce::Time now)
{
    return "Y2Kmeter_ShareCard_" + now.formatted ("%Y%m%d_%H%M%S") + ".png";
}

} // namespace y2k::sharecard
