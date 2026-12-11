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
        const auto skin  = meta.skinDisplayName.trim();
        const auto theme = meta.themeDisplayName.trim();
        if (skin.isNotEmpty() && theme.isNotEmpty())
        {
            if (skin.equalsIgnoreCase (theme))
                return skin.toUpperCase();
            return (skin + " // " + theme).toUpperCase();
        }
        if (theme.isNotEmpty())
            return theme.toUpperCase();
        if (skin.isNotEmpty())
            return skin.toUpperCase();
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
                // Bound inner tap count to keep even 4K->thumbnail blits instant (<10ms)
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
                if (keyGreenScreen && isChromaGreenPixel (c00.getRed(), c00.getGreen(), c00.getBlue(), c00.getAlpha()))
                    continue;

                const auto c10 = srcBd.getPixelColour (x1, y0);
                const auto c01 = srcBd.getPixelColour (x0, y1);
                const auto c11 = srcBd.getPixelColour (x1, y1);

                const float w00 = (1.0f - wx) * (1.0f - wy);
                const float w10 = wx * (1.0f - wy);
                const float w01 = (1.0f - wx) * wy;
                const float w11 = wx * wy;

                const float aSum = c00.getAlpha() * w00 + c10.getAlpha() * w10
                                 + c01.getAlpha() * w01 + c11.getAlpha() * w11;
                if (aSum < 0.5f)
                {
                    if (! alphaBlendOverDst && ! keyGreenScreen)
                        dstBd.setPixelColour (x, y, juce::Colours::black);
                    continue;
                }
                sa = static_cast<uint32_t> (juce::jlimit (0, 255, juce::roundToInt (aSum)));
                sr = static_cast<uint32_t> (juce::jlimit (0, 255, juce::roundToInt (
                    (c00.getRed() * c00.getAlpha() * w00 + c10.getRed() * c10.getAlpha() * w10
                     + c01.getRed() * c01.getAlpha() * w01 + c11.getRed() * c11.getAlpha() * w11) / aSum)));
                sg = static_cast<uint32_t> (juce::jlimit (0, 255, juce::roundToInt (
                    (c00.getGreen() * c00.getAlpha() * w00 + c10.getGreen() * c10.getAlpha() * w10
                     + c01.getGreen() * c01.getAlpha() * w01 + c11.getGreen() * c11.getAlpha() * w11) / aSum)));
                sb = static_cast<uint32_t> (juce::jlimit (0, 255, juce::roundToInt (
                    (c00.getBlue() * c00.getAlpha() * w00 + c10.getBlue() * c10.getAlpha() * w10
                     + c01.getBlue() * c01.getAlpha() * w01 + c11.getBlue() * c11.getAlpha() * w11) / aSum)));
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

    // AspectRatio::current — crisp framed fit around source workspace (zero distortion)
    const int srcW = juce::jmax (320, sourceSize.x);
    const int srcH = juce::jmax (200, sourceSize.y);

    // Keep source crisp (scale up gently only if tiny, cap comfortably at 1920x1920)
    double scale = 1.0;
    if (srcW < 960 && srcH < 640)
        scale = juce::jmin (960.0 / (double) srcW, 1.5);
    const double maxDim = (double) juce::jmax (srcW, srcH) * scale;
    if (maxDim > 1760.0)
        scale *= 1760.0 / maxDim;

    const int frameW = juce::jmax (320, juce::roundToInt ((double) srcW * scale));
    const int frameH = juce::jmax (200, juce::roundToInt ((double) srcH * scale));
    const int padX   = juce::jlimit (28, 56, frameW / 24);
    const int padTop = juce::jlimit (28, 52, frameH / 20);
    const int padBot = juce::jlimit (24, 44, frameH / 22);
    const int specH  = juce::jlimit (56, 76, frameW / 18);

    // Align to even pixel dimensions (clean for video/social upload pipelines)
    const int outW = ((frameW + padX * 2) + 1) & ~1;
    const int outH = ((frameH + padTop + padBot + specH) + 1) & ~1;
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
    const bool isLightTheme = (PinkXP::content.getPerceivedBrightness() > 0.65f);
    const juce::Colour matBg    = isLightTheme
                                      ? PinkXP::desktop.interpolatedWith (juce::Colour (0xff120c16), 0.72f)
                                      : PinkXP::desktop.interpolatedWith (juce::Colour (0xff0b0810), 0.76f);
    const juce::Colour matGrid  = PinkXP::sel.withAlpha (0.14f);
    const juce::Colour bezelOut = PinkXP::dark;
    const juce::Colour bezelIn  = PinkXP::sel;
    const juce::Colour specBg   = juce::Colour (0xff0e0a12);
    const juce::Colour specFg   = juce::Colour (0xfff6f2f8);
    const juce::Colour specSub  = PinkXP::pink200.getPerceivedBrightness() > 0.55f
                                      ? PinkXP::pink200
                                      : juce::Colour (0xffd8d0e2);

    // 1) Crisp hard-pixel grid mat
    const int gridStep = (outW >= 1400) ? 32 : 24;
    drawShowcasePixelGrid (g, { 0, 0, outW, outH }, matBg, matGrid, gridStep);

    // 2) Bottom minimal spec bar geometry
    const int specBarH = (ratio == AspectRatio::portrait3x4) ? 92
                       : (ratio == AspectRatio::landscape16x9) ? 80
                       : juce::jlimit (58, 76, outW / 18);
    result.specBarBounds = { 0, outH - specBarH, outW, specBarH };

    // 3) Available stage area above bottom spec bar
    const int marginX = (ratio == AspectRatio::portrait3x4) ? 56
                      : (ratio == AspectRatio::landscape16x9) ? 64
                      : juce::jlimit (28, 52, outW / 24);
    const int marginTop = (ratio == AspectRatio::portrait3x4) ? 148
                        : (ratio == AspectRatio::landscape16x9) ? 44
                        : juce::jlimit (28, 48, outH / 20);
    const int marginBot = (ratio == AspectRatio::portrait3x4) ? 136
                        : (ratio == AspectRatio::landscape16x9) ? 40
                        : juce::jlimit (24, 42, outH / 22);

    const juce::Rectangle<int> stageArea (
        marginX,
        marginTop,
        juce::jmax (120, outW - marginX * 2),
        juce::jmax (120, result.specBarBounds.getY() - marginTop - marginBot));

    // Portrait 3:4 editorial header & palette swatch band (balanced Xiaohongshu / Douyin poster framing)
    if (ratio == AspectRatio::portrait3x4)
    {
        const juce::Rectangle<int> hdrArea (marginX, 40, outW - marginX * 2, 82);
        // Left editorial tag block
        g.setColour (PinkXP::sel);
        g.fillRect (hdrArea.getX(), hdrArea.getY() + 6, 10, 56);

        const auto hdrTitleFont = PinkXP::getNoteFont (28.0f, juce::Font::bold);
        const auto hdrSubFont   = PinkXP::getNoteFont (14.0f, juce::Font::bold);
        const juce::String hdrTitleText ("Y2K METER // DESK SETUP");
        const juce::String hdrSubText   ("LIVE AUDIO VISUALIZER WORKSPACE");
        g.setFont (hdrTitleFont);
        g.setColour (specFg);
        g.drawText (hdrTitleText,
                    hdrArea.getX() + 24, hdrArea.getY() + 2, hdrArea.getWidth() - 220, 38,
                    juce::Justification::centredLeft, true);

        g.setFont (hdrSubFont);
        g.setColour (specSub);
        g.drawText (hdrSubText,
                    hdrArea.getX() + 24, hdrArea.getY() + 42, hdrArea.getWidth() - 220, 24,
                    juce::Justification::centredLeft, true);

        // Right 5-chip active theme palette swatch strip (hard 2px squares, zero blur)
        const juce::Colour chips[5] = {
            PinkXP::sel, PinkXP::chartAnchor, PinkXP::accent2, PinkXP::face, PinkXP::desktop
        };
        constexpr int chipSz = 26;
        constexpr int chipGap = 8;
        const int totalChipsW = 5 * chipSz + 4 * chipGap;
        int cx = hdrArea.getRight() - totalChipsW;
        const int cy = hdrArea.getY() + 20;
        for (int i = 0; i < 5; ++i)
        {
            const juce::Rectangle<int> chipRc (cx, cy, chipSz, chipSz);
            g.setColour (chips[i]);
            g.fillRect (chipRc);
            g.setColour (specFg.withAlpha (0.85f));
            g.drawRect (chipRc, 2);
            cx += chipSz + chipGap;
        }

        // Crisp 2px hairline divider below header
        g.setColour (PinkXP::sel.withAlpha (0.55f));
        g.fillRect (hdrArea.getX(), hdrArea.getBottom() - 2, hdrArea.getWidth(), 2);
    }

    // 4) Fit captured workspace inside stageArea preserving exact aspect ratio (zero stretch)
    const double srcAspect = (double) srcSize.x / (double) juce::jmax (1, srcSize.y);
    const double stgAspect = (double) stageArea.getWidth() / (double) juce::jmax (1, stageArea.getHeight());
    int innerW = stageArea.getWidth() - 12;
    int innerH = stageArea.getHeight() - 12;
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
    drawCornerCrosshair (g, marginX / 2, marginX / 2, 6, PinkXP::sel.withAlpha (0.55f));
    drawCornerCrosshair (g, outW - marginX / 2, marginX / 2, 6, PinkXP::sel.withAlpha (0.55f));
    drawCornerCrosshair (g, marginX / 2, result.specBarBounds.getY() - 20, 6, PinkXP::sel.withAlpha (0.55f));
    drawCornerCrosshair (g, outW - marginX / 2, result.specBarBounds.getY() - 20, 6, PinkXP::sel.withAlpha (0.55f));

    // 5) Hard pixel offset shadow behind the framed workspace (0 blur!)
    const int shadowOff = (outW >= 1400) ? 10 : 7;
    g.setColour (juce::Colour (0xff050308));
    g.fillRect (result.frameBounds.translated (shadowOff, shadowOff));

    // 6) Crisp theme-matched showcase backing inside the workspace frame (handles Transparent & Green Screen cleanly!)
    const juce::Colour wellBg   = juce::Colour (0xff100a14);
    const juce::Colour wellGrid = PinkXP::sel.withAlpha (0.16f);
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

    // Portrait 3:4 lower editorial technical strip (fills bottom mat cleanly, zero WS #ID / share codes!)
    if (ratio == AspectRatio::portrait3x4)
    {
        const int stripH = 58;
        const int stripY = result.specBarBounds.getY() - 28 - stripH;
        const juce::Rectangle<int> infoStrip (marginX, stripY, outW - marginX * 2, stripH);

        g.setColour (juce::Colour (0xff140e1a));
        g.fillRect (infoStrip);
        g.setColour (PinkXP::sel.withAlpha (0.65f));
        g.drawRect (infoStrip, 2);

        const auto metaFont = PinkXP::getNoteFont (14.0f, juce::Font::bold);
        g.setFont (metaFont);
        g.setColour (specSub);
        const juce::String leftCaption = "3:4 PORTRAIT  //  WORKSPACE CAPTURE";
        const juce::String rightCaption = "SKIN: " + meta.skinDisplayName.toUpperCase()
                                        + "  //  THEME: " + meta.themeDisplayName.toUpperCase();
        g.drawText (leftCaption, infoStrip.reduced (18, 0).withTrimmedRight (infoStrip.getWidth() / 2),
                    juce::Justification::centredLeft, true);
        g.setColour (specFg);
        g.drawText (rightCaption, infoStrip.reduced (18, 0).withTrimmedLeft (infoStrip.getWidth() / 2),
                    juce::Justification::centredRight, true);
    }

    // 8) Minimal Bottom Spec Bar (exact PRD v2.0 contract)
    {
        auto bar = result.specBarBounds;
        g.setColour (specBg);
        g.fillRect (bar);

        // Crisp 2px top accent border separating showcase mat from spec bar
        g.setColour (PinkXP::sel);
        g.fillRect (bar.getX(), bar.getY(), bar.getWidth(), 2);

        const int padX = (outW >= 1400) ? 44 : 24;
        auto work = bar.withTrimmedTop (2).reduced (padX, 0);

        const float mainPt  = (outW >= 1400) ? 20.0f : juce::jlimit (13.0f, 18.0f, (float) outW / 72.0f);
        const float rightPt = (outW >= 1400) ? 16.0f : juce::jlimit (11.5f, 15.0f, (float) outW / 86.0f);
        const auto leftFont  = PinkXP::getNoteFont (mainPt,  juce::Font::bold);
        const auto rightFont = PinkXP::getNoteFont (rightPt, juce::Font::bold);

        result.leftSpecText  = "Y2K METER // FREE & OPEN-SOURCE";
        result.rightSpecText = buildRightSpecLabel (meta);

        // Right side first: drawn pixel STEAM badge + Skin/Theme label
        if (meta.includeSteamBadge)
        {
            const int badgeH = juce::jlimit (28, 42, work.getHeight() - 22);
            const int textW  = (int) std::ceil (juce::GlyphArrangement::getStringWidth (rightFont, "STEAM"));
            const int badgeW = textW + badgeH + 18;
            result.steamBadgeBounds = work.removeFromRight (badgeW).withSizeKeepingCentre (badgeW, badgeH);
            drawPixelSteamBadge (g, result.steamBadgeBounds, rightFont,
                                 juce::Colour (0xff191322), PinkXP::sel, PinkXP::sel, specFg);
            work.removeFromRight (16);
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

        // Left side: crisp accent square + fixed "Y2K METER // FREE & OPEN-SOURCE"
        const int sq = (outW >= 1400) ? 12 : 9;
        const auto sqRc = work.removeFromLeft (sq).withSizeKeepingCentre (sq, sq);
        g.setColour (PinkXP::sel);
        g.fillRect (sqRc);
        work.removeFromLeft (12);

        g.setFont (leftFont);
        g.setColour (specFg);
        g.drawText (result.leftSpecText, work, juce::Justification::centredLeft, true);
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
