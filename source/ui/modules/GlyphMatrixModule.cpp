#include "source/ui/modules/GlyphMatrixModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"

#include <cmath>

namespace
{
    constexpr uint8_t kBayer4x4[4][4] = {
        {  0,  8,  2, 10 },
        { 12,  4, 14,  6 },
        {  3, 11,  1,  9 },
        { 15,  7, 13,  5 }
    };

    inline uint32_t fastHash (uint32_t x) noexcept
    {
        x ^= x >> 16;
        x *= 0x7FEB352Du;
        x ^= x >> 15;
        x *= 0x846CA68Bu;
        x ^= x >> 16;
        return x;
    }
}

GlyphMatrixModule::GlyphMatrixModule (AnalyserHub& h)
    : GlDirectModuleBase (ModuleType::glyphMatrix),
      hub (h)
{
    setTitleText ("Glyph Matrix");
    setDefaultSize (460, 260);
    setControlPanelEnabled (true);

    hub.retain (AnalyserHub::Kind::Spectrum);
    hub.retain (AnalyserHub::Kind::Oscilloscope);
    hub.addFrameListener (this);
}

GlyphMatrixModule::~GlyphMatrixModule()
{
    hub.removeFrameListener (this);
    hub.release (AnalyserHub::Kind::Oscilloscope);
    hub.release (AnalyserHub::Kind::Spectrum);
}

juce::Rectangle<int> GlyphMatrixModule::canvasFromContent (juce::Rectangle<int> content) const
{
    return content.reduced (4);
}

juce::Rectangle<int> GlyphMatrixModule::canvasBounds() const
{
    return canvasFromContent (getContentBounds());
}

juce::Rectangle<int> GlyphMatrixModule::getGlCanvasBounds (juce::Rectangle<int> contentBounds)
{
    return canvasFromContent (contentBounds);
}

juce::Colour GlyphMatrixModule::sampleColor (float t, float alpha) const noexcept
{
    const float u = juce::jlimit (0.0f, 1.0f, t);
    if (colorMode == ColorMode::flipGold)
    {
        // Authentic electromechanical airport yellow/chartreuse flip-dot palette
        auto c = juce::Colour (0xFF2B2814u).interpolatedWith (juce::Colour (0xFFFFE12Au), u);
        if (u > 0.85f)
            c = c.interpolatedWith (juce::Colour (0xFFFFFFC8u), (u - 0.85f) / 0.15f);
        return c.withMultipliedAlpha (alpha);
    }
    const int idx = (colorMode == ColorMode::theme)    ? 0
                  : (colorMode == ColorMode::dual)     ? 1
                  : (colorMode == ColorMode::phosphor) ? 4
                  : (colorMode == ColorMode::amber)    ? 5 : 6;
    return y2k::lab::sampleStudioColour (idx, u, alpha);
}

void GlyphMatrixModule::ensureGridSize (int cols, int rows)
{
    cols = juce::jlimit (4, 96, cols);
    rows = juce::jlimit (4, 64, rows);
    if (cols != gridCols || rows != gridRows)
    {
        gridCols = cols;
        gridRows = rows;
        flipState.assign ((size_t) (cols * rows), 0.0f);
    }
    if ((int) rainCols.size() != cols)
    {
        rainCols.resize ((size_t) cols);
        for (int c = 0; c < cols; ++c)
        {
            const uint32_t h = fastHash ((uint32_t) (c * 2654435761u + 97u));
            rainCols[(size_t) c].headRow = (float) (h % (uint32_t) juce::jmax (1, rows));
            rainCols[(size_t) c].speed   = 5.0f + (float) (h % 9u);
            rainCols[(size_t) c].length  = 5.0f + (float) ((h >> 8) % 9u);
            rainCols[(size_t) c].seed    = (int) (h & 0xFFFFu);
        }
    }
}

float GlyphMatrixModule::evaluatePattern01 (float u, float v) const noexcept
{
    float val = 0.0f;

    if (source == SourcePattern::spectrum)
    {
        const int idx = juce::jlimit (0, 63, (int) (u * 63.99f));
        const float barH = bandSmooth[(size_t) idx];
        const float fromBot = 1.0f - v;
        val = (fromBot <= barH) ? juce::jlimit (0.0f, 1.0f, 0.45f + 0.55f * (fromBot / juce::jmax (0.05f, barH))) : 0.0f;
    }
    else if (source == SourcePattern::radialRipple)
    {
        const float dx = (u - 0.5f) * 2.0f;
        const float dy = (v - 0.5f) * 2.0f;
        const float dist = std::hypot (dx, dy);
        const float wave = 0.5f + 0.5f * std::sin (dist * (9.5f + midEnergy * 4.0f) - simTime * (4.5f + bassEnergy * 5.0f));
        const int bIdx = juce::jlimit (0, 63, (int) (juce::jlimit (0.0f, 1.0f, dist * 0.72f) * 63.0f));
        const float env = juce::jlimit (0.0f, 1.0f, 1.15f - dist * 0.72f);
        val = juce::jlimit (0.0f, 1.0f, (wave * 0.55f + bandSmooth[(size_t) bIdx] * 0.75f) * env);
    }
    else if (source == SourcePattern::waveform)
    {
        const int idx = juce::jlimit (0, 63, (int) (u * 63.99f));
        const float w = juce::jlimit (-0.95f, 0.95f, waveSmooth[(size_t) idx] * 1.45f);
        const float targetY = 0.5f - w * 0.44f;
        const float d = std::abs (v - targetY);
        const float thickness = 0.08f + bassEnergy * 0.10f;
        val = juce::jlimit (0.0f, 1.0f, 1.0f - d / thickness);
    }
    else // Interference plasma field
    {
        const float t = simTime * (1.2f + bassEnergy * 1.4f);
        const float f1 = std::sin (u * 8.0f + t * 1.7f);
        const float f2 = std::cos (v * 7.0f - t * 1.3f);
        const float f3 = std::sin ((u + v) * 6.5f + t * 1.1f + midEnergy * 3.0f);
        const float d  = std::hypot (u - 0.5f, v - 0.5f);
        const float f4 = std::sin (d * 14.0f - t * 2.6f);
        const float raw = 0.5f + 0.125f * (f1 + f2 + f3 + f4);
        const float energyGain = 0.35f + 0.85f * juce::jmax (bassEnergy, midEnergy);
        val = juce::jlimit (0.0f, 1.0f, raw * energyGain);
    }

    // Add interactive click ripples
    for (const auto& rip : ripples)
    {
        if (rip.alpha > 0.02f)
        {
            const float dist = std::hypot (u - rip.u, v - rip.v);
            const float ring = juce::jmax (0.0f, 1.0f - std::abs (dist - rip.radius) * 10.0f);
            val = juce::jmax (val, ring * rip.alpha);
        }
    }

    return val;
}

void GlyphMatrixModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    if (glCanvasSizeChanged (canvas) && wantsGlSnapshot())
        buildGlSnapshot();
}

void GlyphMatrixModule::updateSimulation (const AnalyserHub::FrameSnapshot& frame)
{
    const float dt = frame.dtSec;
    simTime += dt * speedScale;
    frameHash = fastHash (frameHash + 1u);

    hub.getSpectrumMagnitudesBlended (specBands, 64, 30.0f, 16000.0f, false, y2k::fscale::Scale::log);

    const float atk = 1.0f - std::exp (-dt * 28.0f);
    const float rel = 1.0f - std::exp (-dt * 11.0f);
    float bSum = 0.0f, mSum = 0.0f, hSum = 0.0f;

    for (int i = 0; i < 64; ++i)
    {
        const float mag = (i < specBands.size()) ? specBands[i] : 0.0f;
        const float tilt = ((float) i / 63.0f) * 11.0f;
        const float db = 20.0f * std::log10 (juce::jmax (1e-6f, mag)) + tilt;
        const float n = juce::jlimit (0.0f, 1.0f, (db + 66.0f) / 54.0f);
        bandSmooth[(size_t) i] += (n - bandSmooth[(size_t) i]) * (n > bandSmooth[(size_t) i] ? atk : rel);
        if (i < 12) bSum += bandSmooth[(size_t) i];
        else if (i < 42) mSum += bandSmooth[(size_t) i];
        else hSum += bandSmooth[(size_t) i];
    }
    bassEnergy = bSum / 12.0f;
    midEnergy  = mSum / 30.0f;
    highEnergy = hSum / 22.0f;

    if (frame.has (AnalyserHub::Kind::Oscilloscope))
    {
        constexpr int oscN = AnalyserHub::oscilloscopeBufferSize;
        for (int i = 0; i < 64; ++i)
        {
            const int idx = oscN - 512 + i * 8;
            const float s = 0.5f * (frame.oscL[(size_t) idx] + frame.oscR[(size_t) idx]);
            waveSmooth[(size_t) i] += (s - waveSmooth[(size_t) i]) * 0.60f;
        }
    }

    const float bassDelta = bassEnergy - prevBass;
    prevBass = bassEnergy;
    if (bassDelta > 0.10f && bassEnergy > 0.36f && glitchAmount > 0.05f)
        glitchBurst = juce::jmin (1.0f, glitchBurst + 0.85f * glitchAmount);
    glitchBurst *= std::exp (-dt * 9.0f);

    for (auto& rip : ripples)
    {
        if (rip.alpha > 0.01f)
        {
            rip.radius += dt * 1.05f;
            rip.alpha  *= std::exp (-dt * 2.6f);
        }
    }

    const auto canvas = canvasBounds();
    const int pitch = juce::jlimit (7, 22, cellSizePx);
    const int cols = juce::jlimit (6, 84, (canvas.getWidth() - 6) / pitch);
    const int rows = juce::jlimit (4, 56, (canvas.getHeight() - 6) / pitch);
    ensureGridSize (cols, rows);

    // Update Flip-Dot mechanical flip angles smoothly
    if (mode == Mode::flipDot)
    {
        const float flipSpeed = dt * (8.5f + speedScale * 5.5f);
        for (int r = 0; r < gridRows; ++r)
        {
            const float v = ((float) r + 0.5f) / (float) gridRows;
            for (int c = 0; c < gridCols; ++c)
            {
                const float u = ((float) c + 0.5f) / (float) gridCols;
                const float target = (evaluatePattern01 (u, v) >= 0.34f) ? 1.0f : 0.0f;
                float& cur = flipState[(size_t) (r * gridCols + c)];
                if (cur < target) cur = juce::jmin (target, cur + flipSpeed);
                else if (cur > target) cur = juce::jmax (target, cur - flipSpeed * 0.82f);
            }
        }
    }

    // Update Cyber Rain falling columns
    if (mode == Mode::cyberRain)
    {
        for (int c = 0; c < gridCols; ++c)
        {
            const int bIdx = juce::jlimit (0, 63, (c * 64) / juce::jmax (1, gridCols));
            const float e = bandSmooth[(size_t) bIdx];
            auto& st = rainCols[(size_t) c];
            st.energy += (e - st.energy) * (1.0f - std::exp (-dt * 12.0f));
            const float vel = (2.2f + st.speed * 0.45f + st.energy * 18.0f) * speedScale;
            st.headRow += vel * dt;
            if (st.headRow - st.length > (float) gridRows)
            {
                const uint32_t h = fastHash (frameHash ^ (uint32_t) (c * 19349663u));
                st.headRow = -(float) (h % 5u);
                st.speed   = 4.5f + (float) (h % 9u);
                st.length  = 4.0f + (float) ((h >> 6) % juce::jmax (4, gridRows / 2 + 2));
                st.seed    = (int) (h & 0xFFFFu);
            }
        }
    }
}

void GlyphMatrixModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (! isVisuallyActiveInWorkspace())
        return;

    updateSimulation (frame);

    if (wantsGlSnapshot())
        buildGlSnapshot();

    if (! requestGlFrameOnly())
        repaintFrameContent();
}

void GlyphMatrixModule::buildFlipDotVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    if (gridCols <= 0 || gridRows <= 0) return;

    const float pad = 4.0f;
    const float cw = (clip.getWidth() - pad * 2.0f) / (float) gridCols;
    const float ch = (clip.getHeight() - pad * 2.0f) / (float) gridRows;
    const float dotMaxR = juce::jmax (1.6f, juce::jmin (cw, ch) * 0.43f);

    const auto backCol = dark ? juce::Colour (0xFF1A1D26u) : PinkXP::ink.withAlpha (0.14f);
    const auto slotCol = dark ? juce::Colour (0xFF0C0E14u) : PinkXP::ink.withAlpha (0.06f);
    const auto edgeGlint = juce::Colours::white.withAlpha (0.88f);

    for (int r = 0; r < gridRows; ++r)
    {
        const float cy = clip.getY() + pad + ((float) r + 0.5f) * ch;
        const float vn = 1.0f - ((float) r + 0.5f) / (float) gridRows;

        for (int c = 0; c < gridCols; ++c)
        {
            const float cx = clip.getX() + pad + ((float) c + 0.5f) * cw;
            const float st = flipState[(size_t) (r * gridCols + c)]; // 0..1

            // Subtle recessed housing slot
            if (! chromaKey && showGrid)
                y2k::lab::appendClippedQuad (v, { cx - dotMaxR, cy - dotMaxR, dotMaxR * 2.0f, dotMaxR * 2.0f }, clip, slotCol);

            // Physical flip cosine foreshortening: cos(st * pi) crosses 0 at st=0.5!
            const float cosA = std::cos (st * y2k::lab::kPi);
            const float absCos = std::abs (cosA);
            const bool frontSide = (st >= 0.5f);

            if (! frontSide && chromaKey)
                continue;

            // Mid-flip edge flash
            const float rx = juce::jmax (1.1f, dotMaxR * absCos);
            const float ry = dotMaxR;

            juce::Colour dotCol;
            if (absCos < 0.22f)
                dotCol = edgeGlint;
            else if (frontSide)
                dotCol = sampleColor (0.35f + 0.65f * vn, 0.72f + 0.28f * absCos);
            else
                dotCol = backCol.withMultipliedAlpha (0.65f + 0.35f * absCos);

            // Crisp octagonal / square electromechanical dot
            if (dotMaxR <= 4.0f || PinkXP::getSkinTokens().pixelSnapped)
            {
                y2k::lab::appendClippedQuad (v, { cx - rx, cy - ry, rx * 2.0f, ry * 2.0f }, clip, dotCol);
            }
            else
            {
                // 8-sided foreshortened disc
                constexpr int kSegs = 8;
                const auto ctr = y2k::lab::makeColorVert (cx, cy, dotCol);
                for (int i = 0; i < kSegs; ++i)
                {
                    const float a0 = (float) i * (y2k::lab::kTwoPi / (float) kSegs);
                    const float a1 = (float) (i + 1) * (y2k::lab::kTwoPi / (float) kSegs);
                    y2k::lab::appendClippedTri (v, ctr,
                                                y2k::lab::makeColorVert (cx + std::cos (a0) * rx, cy + std::sin (a0) * ry, dotCol),
                                                y2k::lab::makeColorVert (cx + std::cos (a1) * rx, cy + std::sin (a1) * ry, dotCol),
                                                clip);
                }
            }
        }
    }
}

void GlyphMatrixModule::buildCyberRainVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    if (gridCols <= 0 || gridRows <= 0 || (int) rainCols.size() != gridCols) return;

    const float pad = 4.0f;
    const float cw = (clip.getWidth() - pad * 2.0f) / (float) gridCols;
    const float ch = (clip.getHeight() - pad * 2.0f) / (float) gridRows;

    // Optional faint CRT terminal grid
    if (! chromaKey && showGrid)
    {
        const auto gCol = sampleColor (0.35f, dark ? 0.08f : 0.06f);
        for (int c = 1; c < gridCols; c += 2)
            y2k::lab::appendClippedQuad (v, { clip.getX() + pad + (float) c * cw, clip.getY() + pad, 1.0f, clip.getHeight() - pad * 2.0f }, clip, gCol);
    }

    const uint32_t mutateTick = (uint32_t) (simTime * 7.0f);

    for (int c = 0; c < gridCols; ++c)
    {
        const auto& st = rainCols[(size_t) c];
        const int headI = (int) std::floor (st.headRow);
        const int tailLen = juce::jmax (3, juce::roundToInt (st.length * (0.7f + st.energy * 0.9f)));

        // Subtle audio floor glow at bottom of each column
        if (st.energy > 0.14f)
        {
            const float floorH = st.energy * (clip.getHeight() * 0.30f);
            y2k::lab::appendClippedGradQuadV (v,
                                              { clip.getX() + pad + (float) c * cw + 0.5f,
                                                clip.getBottom() - pad - floorH,
                                                juce::jmax (1.0f, cw - 1.0f), floorH },
                                              clip,
                                              sampleColor (st.energy, 0.02f),
                                              sampleColor (st.energy, 0.24f * st.energy));
        }

        for (int k = 0; k <= tailLen; ++k)
        {
            const int r = headI - k;
            if (r < 0 || r >= gridRows) continue;

            const float fade = 1.0f - (float) k / (float) (tailLen + 1);
            const float bright = fade * fade * (0.32f + 0.68f * juce::jmax (0.25f, st.energy));
            if (bright < 0.06f) continue;

            const bool isHead = (k == 0);
            const float glitchOffsetX = (glitchBurst > 0.15f && ((fastHash ((uint32_t) r ^ frameHash) & 7u) == 0u))
                                            ? (glitchBurst * 7.0f * (((r & 1) == 0) ? 1.0f : -1.0f))
                                            : 0.0f;

            const auto cellR = juce::Rectangle<float> (clip.getX() + pad + (float) c * cw + glitchOffsetX + 1.0f,
                                                       clip.getY() + pad + (float) r * ch + 1.0f,
                                                       juce::jmax (3.0f, cw - 2.0f),
                                                       juce::jmax (4.0f, ch - 2.0f));

            const uint32_t glyphHash = fastHash ((uint32_t) (c * 73856093u) ^ (uint32_t) (r * 19349663u)
                                                 ^ (isHead ? mutateTick : (mutateTick >> 2)));
            const int gIdx = (int) (glyphHash % 48u);

            juce::Colour col = isHead
                                   ? PinkXP::Craft::adaptiveNeonCore (sampleColor (0.95f, 0.96f), 0.72f)
                                   : sampleColor (0.25f + 0.72f * fade, juce::jlimit (0.0f, 1.0f, bright * 1.1f));

            y2k::lab::appendBitmapGlyph (v, gIdx, cellR, col, clip);
        }
    }
}

void GlyphMatrixModule::buildBayerGlitchVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();

    if (gridCols <= 0 || gridRows <= 0) return;

    const float pad = 3.0f;
    const float cw = (clip.getWidth() - pad * 2.0f) / (float) gridCols;
    const float ch = (clip.getHeight() - pad * 2.0f) / (float) gridRows;

    const auto offCol = sampleColor (0.04f, chromaKey ? 0.0f : 0.90f);

    for (int r = 0; r < gridRows; ++r)
    {
        const float vn = ((float) r + 0.5f) / (float) gridRows;
        // VHS horizontal tear offset per scanline band on bass kicks
        float tearU = 0.0f;
        bool invertBand = false;
        if (glitchBurst > 0.12f)
        {
            const uint32_t bh = fastHash ((uint32_t) (r / 2) ^ (frameHash & 0xFFu));
            if ((bh % 5u) == 0u)
                tearU = (((bh & 8u) != 0u) ? 1.0f : -1.0f) * glitchBurst * 0.16f;
            if ((bh % 11u) == 0u && glitchBurst > 0.45f)
                invertBand = true;
        }

        const float y = clip.getY() + pad + (float) r * ch;

        for (int c = 0; c < gridCols; ++c)
        {
            float un = ((float) c + 0.5f) / (float) gridCols + tearU;
            un = un - std::floor (un);

            float level = evaluatePattern01 (un, vn);
            if (invertBand) level = 1.0f - level;

            // 4x4 Ordered Bayer matrix quantization into 4 razor-sharp dithered tones
            const float threshold = ((float) kBayer4x4[r & 3][c & 3] + 0.5f) / 16.0f;
            const float q = juce::jlimit (0.0f, 3.0f, level * 3.0f + (threshold - 0.5f));
            const int tone = juce::jlimit (0, 3, (int) std::floor (q + 0.5f));

            if (tone == 0 && chromaKey)
                continue;

            const auto col = (tone == 0) ? offCol : sampleColor ((float) tone / 3.0f, 0.95f);
            const float x = clip.getX() + pad + (float) c * cw;
            const float gap = (showGrid && cw >= 7.0f) ? 1.0f : 0.0f;
            y2k::lab::appendClippedQuad (v, { x, y, juce::jmax (1.0f, cw - gap + 0.35f), juce::jmax (1.0f, ch - gap + 0.35f) }, clip, col);
        }
    }
}

void GlyphMatrixModule::buildBrailleScopeVerts (std::vector<float>& v, juce::Rectangle<int> canvas) const
{
    const auto clip = canvas.toFloat();
    const bool chromaKey = PinkXP::isChromaKeySkin();
    const bool dark = y2k::lab::isDarkCanvas();

    if (gridCols <= 0 || gridRows <= 0) return;

    const float pad = 5.0f;
    const float cw = (clip.getWidth() - pad * 2.0f) / (float) gridCols;
    const float ch = (clip.getHeight() - pad * 2.0f) / (float) gridRows;

    // Each Braille character cell has 2 columns x 4 rows of crisp micro-dots!
    const float subW = cw / 2.0f;
    const float subH = ch / 4.0f;
    const float dotW = juce::jmax (1.2f, subW * 0.58f);
    const float dotH = juce::jmax (1.2f, subH * 0.58f);
    const auto unlitCol = PinkXP::ink.withAlpha (dark ? 0.11f : 0.08f);

    const int totalSubCols = gridCols * 2;
    const int totalSubRows = gridRows * 4;

    for (int sc = 0; sc < totalSubCols; ++sc)
    {
        const float un = ((float) sc + 0.5f) / (float) totalSubCols;
        const int bIdx = juce::jlimit (0, 63, (int) (un * 63.99f));
        const float specH = bandSmooth[(size_t) bIdx];
        const float waveY = 0.5f - juce::jlimit (-0.95f, 0.95f, waveSmooth[(size_t) bIdx] * 1.4f) * 0.42f;

        const float x = clip.getX() + pad + (float) (sc / 2) * cw + (float) (sc % 2) * subW + (subW - dotW) * 0.5f;

        for (int sr = 0; sr < totalSubRows; ++sr)
        {
            const float vn = ((float) sr + 0.5f) / (float) totalSubRows;
            const float fromBot = 1.0f - vn;

            bool lit = false;
            float colT = fromBot;

            if (source == SourcePattern::spectrum)
            {
                lit = (fromBot <= specH * 0.94f);
            }
            else if (source == SourcePattern::waveform)
            {
                lit = (std::abs (vn - waveY) <= 0.045f + bassEnergy * 0.03f);
                colT = 0.5f + std::abs (vn - 0.5f);
            }
            else
            {
                const float p = evaluatePattern01 (un, vn);
                lit = (p >= 0.36f);
                colT = p;
            }

            if (! lit)
            {
                if (! chromaKey && showGrid && (sr % 2 == 0))
                {
                    const float y = clip.getY() + pad + (float) (sr / 4) * ch + (float) (sr % 4) * subH + (subH - dotH) * 0.5f;
                    y2k::lab::appendClippedQuad (v, { x, y, dotW, dotH }, clip, unlitCol);
                }
                continue;
            }

            const float y = clip.getY() + pad + (float) (sr / 4) * ch + (float) (sr % 4) * subH + (subH - dotH) * 0.5f;
            const auto col = sampleColor (colT, 0.96f);
            y2k::lab::appendClippedQuad (v, { x, y, dotW, dotH }, clip, col);
        }
    }
}

void GlyphMatrixModule::populateVertexStream (VertexStream& stream, juce::Rectangle<int> canvas) const
{
    stream.canvasLocal  = canvas;
    stream.fxRect       = canvas;
    stream.snapToPixels = (mode == Mode::bayerGlitch || mode == Mode::brailleScope);

    appendWellFrame (stream.vertices, canvas, PinkXP::content);

    switch (mode)
    {
        case Mode::flipDot:      buildFlipDotVerts      (stream.vertices, canvas); break;
        case Mode::cyberRain:    buildCyberRainVerts    (stream.vertices, canvas); break;
        case Mode::bayerGlitch:  buildBayerGlitchVerts  (stream.vertices, canvas); break;
        case Mode::brailleScope: buildBrailleScopeVerts (stream.vertices, canvas); break;
    }

    const int vertCount = (int) (stream.vertices.size() / 6);
    if (vertCount > 0)
        stream.segments.push_back ({ 0, vertCount, Primitive::Triangles, 0 });
}

void GlyphMatrixModule::buildGlSnapshot()
{
    if (! wantsGlSnapshot())
        return;
    const auto canvas = canvasBounds();
    if (canvas.getWidth() < 32 || canvas.getHeight() < 32)
        return;

    // Ensure grid dimensions exist even on first idle/preview render
    const int pitch = juce::jlimit (7, 22, cellSizePx);
    const_cast<GlyphMatrixModule*> (this)->ensureGridSize (
        juce::jlimit (6, 84, (canvas.getWidth() - 6) / pitch),
        juce::jlimit (4, 56, (canvas.getHeight() - 6) / pitch));

    auto snap = beginGlSnapshot();
    populateVertexStream (*snap, canvas);
    publishGlSnapshot (std::move (snap));
}

void GlyphMatrixModule::paintGlOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
{
    if (PinkXP::isChromaKeySkin() || ! showGrid || canvas.getWidth() < 90 || canvas.getHeight() < 48)
        return;

    const char* tag = (mode == Mode::flipDot)      ? "FLIP-DOT"
                    : (mode == Mode::cyberRain)    ? "CYBER RAIN"
                    : (mode == Mode::bayerGlitch)  ? "BAYER 4X4"
                                                   : "BRAILLE TTY";
    const auto badge = PinkXP::Craft::axisBadgeColours (PinkXP::content, 0.80f);
    const auto r = juce::Rectangle<int> (canvas.getX() + 6, canvas.getY() + 5, 76, 14);
    g.setColour (badge.fill);
    g.fillRect (r);
    g.setColour (badge.border);
    g.drawRect (r, 1);
    PinkXP::drawCachedText (g, tag, r, juce::Justification::centred, 7.5f, juce::Font::bold, badge.text, true);
}

void GlyphMatrixModule::paintLegacyContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto canvas = canvasFromContent (contentBounds);
    y2k::lab::fillLegacyPanelCollar (g, *this, contentBounds, canvas);

    const int pitch = juce::jlimit (7, 22, cellSizePx);
    ensureGridSize (juce::jlimit (6, 84, (canvas.getWidth() - 6) / pitch),
                    juce::jlimit (4, 56, (canvas.getHeight() - 6) / pitch));

    VertexStream stream;
    populateVertexStream (stream, canvas);
    y2k::lab::paintVertexStreamCpu (g, stream, canvas);

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvas);
    paintGlOverlay (g, canvas);
}

void GlyphMatrixModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    const auto canvas = canvasBounds();
    if (e.mods.isLeftButtonDown() && canvas.contains (e.getPosition()))
    {
        const float u = (float) (e.getPosition().x - canvas.getX()) / juce::jmax (1.0f, (float) canvas.getWidth());
        const float v = (float) (e.getPosition().y - canvas.getY()) / juce::jmax (1.0f, (float) canvas.getHeight());
        ripples[(size_t) nextRipple] = { u, v, 0.02f, 1.0f };
        nextRipple = (nextRipple + 1) % (int) ripples.size();
        glitchBurst = juce::jmin (1.0f, glitchBurst + 0.6f * glitchAmount);
    }
}

void GlyphMatrixModule::mouseDrag (const juce::MouseEvent& e)
{
    const auto canvas = canvasBounds();
    if (e.mods.isLeftButtonDown() && canvas.contains (e.getPosition()))
    {
        const float u = (float) (e.getPosition().x - canvas.getX()) / juce::jmax (1.0f, (float) canvas.getWidth());
        const float v = (float) (e.getPosition().y - canvas.getY()) / juce::jmax (1.0f, (float) canvas.getHeight());
        ripples[(size_t) nextRipple] = { u, v, 0.02f, 0.85f };
        nextRipple = (nextRipple + 1) % (int) ripples.size();
        return;
    }
    ModulePanel::mouseDrag (e);
}

void GlyphMatrixModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("mode", "Display mode",
                                     { "Flip-Dot", "Cyber Rain", "Bayer Glitch", "Braille Scope" },
                                     y2k::help::make ("Display mode",
                                                      "Flip-Dot: electromechanical airport dot board.\n"
                                                      "Cyber Rain: FFT-driven falling pixel glyph streams.\n"
                                                      "Bayer Glitch: 4x4 ordered dither interference + VHS tear.\n"
                                                      "Braille Scope: high-density 2x4 terminal dot matrix."))
                       .in ("Display"));

    out.push_back (ParamDef::choice ("source", "Signal pattern",
                                     { "Spectrum", "Radial Ripple", "Waveform", "Interference" },
                                     y2k::help::make ("Signal pattern", "Audio pattern driving the Flip-Dot, Bayer Glitch, or Braille matrix."))
                       .in ("Display")
                       .when ([this] { return mode != Mode::cyberRain; }));

    out.push_back (ParamDef::choice ("colorMode", "Colour mode",
                                     { "Theme", "Dual Accent", "Flip-Dot Gold", "Phosphor Green", "Amber CRT", "GameBoy DMG" },
                                     y2k::help::make ("Colour mode", "Choose between theme sync or iconic retro hardware palettes."))
                       .in ("Display"));

    out.push_back (ParamDef::slider ("cellSize", "Cell size", 7.0, 20.0, 1.0, " px",
                                     y2k::help::make ("Cell size", "Controls dot/glyph pitch density."))
                       .in ("Matrix"));

    out.push_back (ParamDef::slider ("glitchAmount", "Glitch intensity", 0.0, 1.0, 0.05, "",
                                     y2k::help::make ("Glitch intensity", "VHS sync-tear and horizontal glitch offset triggered on bass transients."))
                       .in ("Matrix")
                       .when ([this] { return mode == Mode::cyberRain || mode == Mode::bayerGlitch; }));

    out.push_back (ParamDef::slider ("speed", "Animation speed", 0.3, 2.4, 0.05, "x",
                                     y2k::help::make ("Animation speed", "Controls flip speed, rain drop rate, and wave motion."))
                       .in ("Matrix"));

    out.push_back (ParamDef::toggle ("showGrid", "Matrix grid",
                                     y2k::help::make ("Matrix grid", "Shows recessed dot slots, unlit dots, and mode badge."))
                       .in ("Overlay"));
}

double GlyphMatrixModule::getParamValue (const juce::String& id) const
{
    if (id == "mode")         return (double) (int) mode;
    if (id == "source")       return (double) (int) source;
    if (id == "colorMode")    return (double) (int) colorMode;
    if (id == "cellSize")     return (double) cellSizePx;
    if (id == "glitchAmount") return (double) glitchAmount;
    if (id == "speed")        return (double) speedScale;
    if (id == "showGrid")     return showGrid ? 1.0 : 0.0;
    return 0.0;
}

void GlyphMatrixModule::setParamValue (const juce::String& id, double v)
{
    if (id == "mode")              mode         = (Mode) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "source")       source       = (SourcePattern) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "colorMode")    colorMode    = (ColorMode) juce::jlimit (0, 5, juce::roundToInt (v));
    else if (id == "cellSize")     cellSizePx   = juce::jlimit (7, 20, juce::roundToInt (v));
    else if (id == "glitchAmount") glitchAmount = (float) juce::jlimit (0.0, 1.0, v);
    else if (id == "speed")        speedScale   = (float) juce::jlimit (0.3, 2.4, v);
    else if (id == "showGrid")     showGrid     = (v >= 0.5);

    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
}

juce::ValueTree GlyphMatrixModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("mode",         (int) mode, nullptr);
    st.setProperty ("source",       (int) source, nullptr);
    st.setProperty ("colorMode",    (int) colorMode, nullptr);
    st.setProperty ("cellSize",     cellSizePx, nullptr);
    st.setProperty ("glitchAmount", (double) glitchAmount, nullptr);
    st.setProperty ("speed",        (double) speedScale, nullptr);
    st.setProperty ("showGrid",     showGrid, nullptr);
    return st;
}

void GlyphMatrixModule::restoreModuleSpecificState (const juce::ValueTree& st)
{
    if (! st.isValid()) return;
    if (st.hasProperty ("mode"))         mode         = (Mode) juce::jlimit (0, 3, (int) st.getProperty ("mode"));
    if (st.hasProperty ("source"))       source       = (SourcePattern) juce::jlimit (0, 3, (int) st.getProperty ("source"));
    if (st.hasProperty ("colorMode"))    colorMode    = (ColorMode) juce::jlimit (0, 5, (int) st.getProperty ("colorMode"));
    if (st.hasProperty ("cellSize"))     cellSizePx   = juce::jlimit (7, 20, (int) st.getProperty ("cellSize"));
    if (st.hasProperty ("glitchAmount")) glitchAmount = (float) juce::jlimit (0.0, 1.0, (double) st.getProperty ("glitchAmount"));
    if (st.hasProperty ("speed"))        speedScale   = (float) juce::jlimit (0.3, 2.4, (double) st.getProperty ("speed"));
    if (st.hasProperty ("showGrid"))     showGrid     = (bool) st.getProperty ("showGrid");

    refreshControlPanel();
    if (wantsGlSnapshot())
        buildGlSnapshot();
    repaint();
}
