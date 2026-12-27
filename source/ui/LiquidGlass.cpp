#include "source/ui/ModuleGeometry.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/i18n/Localisation.h"

#include <cmath>

namespace PinkXP::Liquid
{
    using namespace juce;

    bool spacious (Rect b) noexcept
    {
        return (b.getWidth() >= ui (214) && b.getHeight() >= ui (150))
            || (b.getWidth() >= ui (380) && b.getHeight() >= ui (112));
    }

    // The corner is a shared physical detail. Only clamp it when two arcs would overlap.
    int shellRadius (Rect bounds) noexcept
    {
        return ModuleGeometry::radius (SkinId::glass, bounds);
    }

    void clipShell (Graphics& g, Rect bounds)
    {
        const int r = shellRadius (bounds);
        if (r < 1) return;
        // Most live reads touch only the centre. Avoid allocating a path or GL
        // stencil for repaint rectangles which never reach the four cut-outs.
        const auto clip = g.getClipBounds().getIntersection (bounds);
        if (clip.isEmpty()
            || (clip.getX() >= bounds.getX() + r && clip.getRight() <= bounds.getRight() - r)
            || (clip.getY() >= bounds.getY() + r && clip.getBottom() <= bounds.getBottom() - r))
            return;
        Path lens;
        lens.addRoundedRectangle (bounds.toFloat(), (float) r);
        g.reduceClipRegion (lens);
    }

    Rect titleBounds (Rect b) noexcept { return ModuleGeometry::title (b); }
    Rect plotBounds (Rect b) noexcept { return ModuleGeometry::plot (b); }

    namespace
    {
        const auto white = Colours::white;
        const Colour coal (0xff08061b);
        float clamp01 (float t) noexcept { return jlimit (0.f, 1.f, t); }
        float square (float v) noexcept { return v * v; }
        float beam (float v) noexcept
        {
            // A steep, compact light lobe without an exponential per pixel.
            const float k = 1.f / (1.f + .25f * v * v);
            return square (square (k));
        }
        Colour blend (Colour a, Colour b, float amount)
        {
            return a.interpolatedWith (b, clamp01 (amount));
        }

        struct Material
        {
            const bool light = face.getPerceivedBrightness() >= .5f;
            const Colour plate = blend (face, chartAnchor, light ? .085f : .035f);
            const Colour seam = light ? blend (face, dark, .25f) : blend (face, coal, .67f);
            const Colour first = sel, second = accent2, chart = chartAnchor;
            const Colour type = light ? blend (coal, dark, .26f) : blend (white, face, .025f);
            const Colour accent = light ? blend (chart, coal, .51f)
                                        : blend (second, white, .35f);
        };

        // The colour field lives in workspace coordinates, so adjacent lenses share the
        // same illumination. A short edge ray samples further into the plate as it bends.
        Image makeStrip (const Material& m, int w, int h, int radius, int depth,
                         Point<int> pos, bool lower, bool spectrogram, bool direct)
        {
            Image img (Image::ARGB, w, h, true, SoftwareImageType());
            Image::BitmapData pixels (img, Image::BitmapData::writeOnly);
            const bool directArgb = pixels.pixelFormat == Image::ARGB
                                 && pixels.pixelStride == (int) sizeof (PixelARGB);
            const float wf = (float) w;
            const float hf = (float) h;
            const int halfW = w / 2;
            const float posXf = (float) pos.x;
            const float r = (float) jmin (radius, halfW);
            const float side = lower ? 1.f : -1.f;
            const float bevel = (float) jmax (2, depth);
            const float depthPlusHalf = (float) depth + .5f;
            const float heightTint = m.light ? .40f : .37f;
            const float whiteBias = m.light ? .07f : .017f;
            const auto tint = blend (m.plate, content, m.light ? .14f : .31f);
            const auto under = spectrogram ? blend (content, m.chart, m.light ? .62f : .52f) : content;

            for (int y = 0; y < h; ++y)
            {
                auto* rowPixels = directArgb ? reinterpret_cast<PixelARGB*> (pixels.getLinePointer (y)) : nullptr;
                const float py = (float) (lower ? h - y - 1 : y) + .5f;
                const float sy = (float) (pos.y + y);
                const float row = sy * .48f + 42.f * std::sin (sy * .014f);
                const float t = py / hf;
                const float heightTerm = heightTint * (1.f - t);
                const auto bed = blend (tint, under, .12f + .64f * t);
                const float dy = r - py;
                const float qy = jmax (dy, 0.f);
                const float qy2 = qy * qy;
                const float sheenBeam = beam ((py - 3.f) / 6.f);
                const float poolBeam = beam ((py - 4.f) / 5.4f);
                const float topBeam = lower ? 0.f : beam ((py - hf + 3.f) / 6.f);

                for (int x = 0; x < w; ++x)
                {
                    const float px = (float) x + .5f;
                    const float dx = r - jmin (px, wf - px);
                    const float qx = jmax (dx, 0.f);
                    const float q = (qx == 0.f && qy == 0.f) ? 0.f : std::sqrt (qx * qx + qy2);
                    const float d = r - q - jmin (0.f, jmax (dx, dy));
                    if (lower && d >= depthPlusHalf) continue;
                    if (d <= -.5f) continue;
                    const float nx = (q > 0.f ? qx / q : dx > dy ? 1.f : 0.f) * (x < halfW ? -1.f : 1.f);
                    const float ny = (q > 0.f ? qy / q : dy >= dx ? 1.f : 0.f) * side;
                    const float bend = square (clamp01 (1.f - d / bevel));
                    const float phase = px + posXf + row - (nx + .48f * ny) * bend * 55.f;
                    const float incidence = .5f + .5f * std::sin (.017f * phase + nx * .77f + ny);
                    const float spot = .5f + .5f * std::cos (.011f * phase - .81f);
                    const float pool = square (.5f + .5f * std::cos (.0154f * phase + 2.54f));
                    auto prism = blend (m.chart, m.first, incidence * .94f);
                    prism = blend (prism, m.second, square (spot) * .82f);
                    const float edge = beam ((d - 2.0f) / 1.45f);
                    const float corner = std::abs (nx * ny) * 2.f;
                    const float hit = nx * -.64f + ny * -.77f;
                    const float catchLight = square (hit) * (.17f + .75f * incidence);
                    auto colour = blend (bed, prism, heightTerm + .27f * edge);
                    colour = blend (colour, m.seam, .38f * beam ((d - 1.43f) / .73f));
                    const float line = beam ((d - .55f) / .68f)
                                       * (.14f + catchLight + .35f * corner + .27f * spot);
                    const float caustic = beam ((d - 1.3f - 1.65f * incidence) / .76f)
                                         * (.07f + .22f * corner + .14f * (1.f - incidence));
                    const float sheen = (.13f * square (spot) + .14f * pool) * sheenBeam;
                    colour = blend (colour, blend (m.chart, m.second, incidence),
                                    (.32f * pool + .10f * corner) * poolBeam);
                    if (! lower)
                        colour = blend (colour, m.first, .17f * square (incidence) * topBeam);
                    colour = blend (colour, white, line + caustic + sheen + whiteBias);
                    // GPU modules can transmit a live, refracted strip behind this header.
                    const float transmission = direct && ! lower ? .29f * clamp01 ((d - 1.f) / 4.f) : 0.f;
                    // Both strips store premultiplied coverage, never a baked-in
                    // background. The lower lip fades back into the live plot.
                    const float coverage = clamp01 (d + .5f) * (lower ? clamp01 (depthPlusHalf - d)
                                                                      : 1.f - transmission);
                    const auto outCol = colour.withAlpha (coverage);
                    if (rowPixels != nullptr) rowPixels[x].set (outCol.getPixelARGB());
                    else                      pixels.setPixelColour (x, y, outCol);
                }
            }
            return img;
        }

        enum SignalSymbol
        {
            spectrumBars, waterfallRows, historyTrace, vuNeedle, sineWave, stereoRings, levelBars,
            appWave = 7, phaseOrbit, dynamicsKnee, waterfall3D, stereoBands, paw, drop, notes,
            recordDot, monitor, wrench, braid, pianoRoll, stageCube, player, trackBadge, mercuryDrop, cabinets
        };

        SignalSymbol symbolFor (ModuleType kind)
        {
            switch (kind)
            {
                case ModuleType::spectrum:      return spectrumBars;
                case ModuleType::spectrogram:   return waterfallRows;
                case ModuleType::waveform:      return historyTrace;
                case ModuleType::vuMeter:       return vuNeedle;
                case ModuleType::oscilloscope:
                case ModuleType::oscilloscopeWave: return sineWave;
                case ModuleType::phaseBalance:
                case ModuleType::stereoField:   return stereoRings;
                case ModuleType::lufsRealtime:
                case ModuleType::truePeak:
                case ModuleType::loudness:      return levelBars;
                case ModuleType::phaseCorrelation:
                case ModuleType::phase:         return phaseOrbit;
                case ModuleType::dynamicsMeters:
                case ModuleType::dynamicsDr:
                case ModuleType::dynamicsCrest:
                case ModuleType::dynamics:      return dynamicsKnee;
                case ModuleType::spectrogram3d: return waterfall3D;
                case ModuleType::stereoMap:     return stereoBands;
                case ModuleType::virtuPet:      return paw;
                case ModuleType::milkdrop:      return drop;
                case ModuleType::tempoKey:      return notes;
                case ModuleType::recorder:      return recordDot;
                case ModuleType::systemMonitor: return monitor;
                case ModuleType::utility:       return wrench;
                case ModuleType::wovenScope:    return braid;
                case ModuleType::harmonicRoll:  return pianoRoll;
                case ModuleType::visualStage:   return stageCube;
                case ModuleType::winampPlayer:  return player;
                case ModuleType::trackCard:     return trackBadge;
                case ModuleType::liquidChrome:  return mercuryDrop;
                case ModuleType::stereoSpeakers: return cabinets;
            }
            return appWave;
        }

        void signalMark (Graphics& g, Rect area, SignalSymbol index, Colour colour)
        {
            Graphics::ScopedSaveState state (g);
            if (area.isEmpty() || ! g.reduceClipRegion (area)) return;
            const float scale = jmin (1.6f, (float) jmin (area.getWidth(), area.getHeight()) / 16.f);
            g.addTransform (AffineTransform::scale (scale).translated ((float) area.getCentreX(), (float) area.getCentreY()));
            g.setColour (colour);
            if (index == spectrumBars || index == levelBars || index == appWave)
            {
                constexpr float bars[][6] = { {4,10,7,13,6,3}, {11,6,12,8,12,7}, {4,10,14,7,12,5} };
                for (int i = 0; i < 6; ++i)
                {
                    const float h = bars[index == spectrumBars ? 0 : index == levelBars ? 1 : 2][i];
                    g.fillRoundedRectangle (-6.5f + 2.45f * (float) i, index == appWave ? -h * .5f : 6.f - h,
                                            1.65f, h, .74f);
                }
            }
            else if (index == waterfallRows)
            {
                for (int i = -2; i <= 2; ++i)
                {
                    const auto y = (float) i * 2.65f;
                    g.drawLine (-6.f, y, -3.f + (float) i, y, 1.5f);
                    g.drawLine ((float) i, y, 5.f + (float) (i % 2), y, 1.5f);
                }
            }
            else if (index == stereoRings)
            {
                for (float x : { -7.f, -2.6f }) g.drawEllipse (x, -5.f, 9.6f, 10.f, 1.25f);
            }
            else
            {
                Path p;
                const bool compactIcon = scale < .9f;
                switch (index)
                {
                case vuNeedle:
                    p.addCentredArc (0.f, 3.f, 6.f, 6.f, 0.f, -1.7f, 1.7f, true);
                    g.fillEllipse (-1.4f, 1.6f, 2.8f, 2.8f);
                    g.drawLine (0.f, 3.f, 4.f, -4.f, 1.35f);
                    break;
                case sineWave:
                    p.startNewSubPath (-7.f, 0.f);
                    p.cubicTo (-2.f, -18.f, 2.f, 18.f, 7.f, 0.f);
                    break;
                case historyTrace:
                {
                    p.startNewSubPath (-7.f, 0.f);
                    float x = -7.f;
                    for (auto v : { 0, 2, -5, 1, -2, 6, -1, 0, 0 })
                        p.lineTo (x += 1.5f, (float) v);
                    break;
                }
                case phaseOrbit:
                    p.addEllipse (-3.f, -6.8f, 6.f, 13.6f);
                    p.applyTransform (AffineTransform::rotation (.7854f));
                    g.fillEllipse (-1.2f, -1.2f, 2.4f, 2.4f);
                    break;
                case dynamicsKnee:
                    p.startNewSubPath (-6.f, -6.f); p.lineTo (-6.f, 6.f); p.lineTo (6.f, 6.f);
                    p.startNewSubPath (-3.f, 3.f); p.lineTo (1.f, -3.f); p.lineTo (6.f, -4.f);
                    if (! compactIcon) g.fillEllipse (-.7f, -4.7f, 3.4f, 3.4f);
                    break;
                case waterfall3D:
                    p.startNewSubPath (-7.f, 1.f); p.lineTo (-3.f, -5.f);
                    p.lineTo (0.f, -2.f); p.lineTo (3.f, -6.f); p.lineTo (7.f, 0.f);
                    p.startNewSubPath (-6.f, 6.f); p.lineTo (-2.f, 0.f);
                    p.lineTo (1.f, 4.f); p.lineTo (4.f, 1.f); p.lineTo (7.f, 5.f);
                    break;
                case stereoBands:
                    p.startNewSubPath (-7.f, 0.f); p.lineTo (7.f, 0.f);
                    g.fillRoundedRectangle (-6.f, -6.f, 3.f, 4.5f, .8f);
                    g.fillRoundedRectangle (-1.5f, 1.5f, 3.f, 5.f, .8f);
                    g.fillRoundedRectangle (3.f, -4.5f, 3.f, 3.f, .8f);
                    break;
                case paw:
                    g.fillEllipse (-4.6f, -.3f, 9.2f, 6.8f);
                    for (float x : {-5.f, 0.f, 5.f})
                        g.fillEllipse (x - 1.65f, x == 0.f ? -7.f : -5.f, 3.3f, 4.f);
                    return;
                case drop:
                    p.startNewSubPath (0.f, -7.f);
                    p.cubicTo (1.f, -5.f, 5.f, -1.f, 5.f, 2.f);
                    p.cubicTo (5.f, 8.f, -5.f, 8.f, -5.f, 2.f);
                    p.cubicTo (-5.f, -1.f, -1.f, -5.f, 0.f, -7.f);
                    if (! compactIcon) g.fillEllipse (-3.f, 1.f, 2.3f, 2.3f);
                    break;
                case notes:
                    p.startNewSubPath (-3.f, 4.f); p.lineTo (-3.f, -4.f);
                    p.lineTo (5.f, -6.f); p.lineTo (5.f, 2.f);
                    g.fillEllipse (-7.f, 2.f, 5.f, 4.f);
                    g.fillEllipse (1.f, .2f, 5.f, 4.f);
                    break;
                case recordDot:
                    g.drawEllipse (-6.3f, -6.3f, 12.6f, 12.6f, 1.5f);
                    g.fillEllipse (-3.f, -3.f, 6.f, 6.f);
                    return;
                case monitor:
                    g.drawRoundedRectangle (-6.6f, -5.5f, 13.2f, 9.f, 1.5f, 1.5f);
                    g.fillRoundedRectangle (-4.f, 5.f, 8.f, 1.8f, .8f);
                    if (compactIcon) return;
                    p.startNewSubPath (-4.f, 0.f); p.lineTo (-2.f, 0.f);
                    p.lineTo (-.5f, -3.f); p.lineTo (1.f, 1.f); p.lineTo (4.f, -1.f);
                    break;
                case wrench:
                    p.startNewSubPath (6.f, -3.f); p.lineTo (4.f, -1.f);
                    p.lineTo (1.f, -4.f); p.lineTo (3.f, -6.f);
                    p.cubicTo (-1.f, -7.f, -3.f, -4.f, -2.f, -1.f);
                    p.lineTo (-6.f, 3.f); p.cubicTo (-8.f, 5.f, -5.f, 8.f, -3.f, 6.f);
                    p.lineTo (1.f, 2.f); p.cubicTo (4.f, 3.f, 7.f, 0.f, 6.f, -3.f);
                    g.fillPath (p);
                    return;
                case braid:
                    for (float y : {-4.f, 4.f})
                    {
                        p.startNewSubPath (-7.f, y);
                        p.cubicTo (-2.f, y, 2.f, -y, 7.f, -y);
                        p.startNewSubPath (-7.f, y); p.lineTo (-7.f, y * .45f);
                    }
                    break;
                case pianoRoll:
                    for (int i = 0; i < 3; ++i)
                        g.fillRoundedRectangle (-7.f + 4.f * (float) i, 3.5f - 4.7f * (float) i, 6.f, 2.6f, .9f);
                    return;
                case stageCube:
                    p.startNewSubPath (0.f, -7.f); p.lineTo (6.f, -3.5f); p.lineTo (6.f, 3.5f);
                    p.lineTo (0.f, 7.f); p.lineTo (-6.f, 3.5f); p.lineTo (-6.f, -3.5f); p.closeSubPath();
                    p.startNewSubPath (-6.f, -3.5f); p.lineTo (0.f, 0.f); p.lineTo (6.f, -3.5f);
                    p.startNewSubPath (0.f, 0.f); p.lineTo (0.f, 7.f);
                    break;
                case player:
                    p.addTriangle (-6.f, -6.f, 3.f, 0.f, -6.f, 6.f);
                    g.fillPath (p);
                    g.fillRoundedRectangle (4.5f, -5.5f, 2.f, 11.f, .8f);
                    return;
                case mercuryDrop:
                    p.startNewSubPath (-.5f, -7.f);
                    p.cubicTo (-1.f, -5.f, -6.f, -1.f, -6.f, 2.f);
                    p.cubicTo (-6.f, 8.5f, 5.f, 8.5f, 5.f, 2.f);
                    p.quadraticTo (5.f, -.5f, -.5f, -7.f);
                    p.closeSubPath();
                    p.startNewSubPath (-3.f, 1.f); p.quadraticTo (-3.f, 3.f, -1.5f, 3.5f);
                    g.fillEllipse (3.8f, -6.3f, 3.1f, 3.1f);
                    break;
                case cabinets:
                    for (const float x : {-7.f, 1.f})
                    {
                        g.drawRoundedRectangle (x, -6.f, 6.f, 12.f, 1.2f, 1.2f);
                        g.fillEllipse (x + 2.f, -4.f, 2.f, 2.f);
                        g.drawEllipse (x + 1.35f, .4f, 3.3f, 3.3f, 1.f);
                    }
                    return;
                case trackBadge:
                    g.drawRoundedRectangle (-6.8f, -5.f, 13.6f, 10.f, 1.6f, 1.4f);
                    g.fillRoundedRectangle (-5.f, -2.5f, 4.f, 5.f, .7f);
                    for (float y : {-1.6f, 1.6f}) g.drawLine (1.f, y, 5.f, y, 1.4f);
                    return;
                default: return;
                }
                g.strokePath (p, PathStrokeType (1.45f, PathStrokeType::curved, PathStrokeType::rounded));
            }
        }
    }

    Colour textColour() { return Material().type; }
    void drawMark (Graphics& g, Rect r)
    {
        const auto m = Material();
        if (followsThemeIcon()) signalMark (g, r, appWave, m.accent);
        else                    drawSelectedTitleIcon (g, r, m.type);
    }
    void drawSignalMark (Graphics& g, Rect r, ModuleType type, Colour c)
    {
        signalMark (g, r, symbolFor (type), c);
    }

    void drawBar (Graphics& g, Rect r, bool toolbar, const ModuleType* module)
    {
        if (r.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        const Material m;
        if (! isTransparentBackdrop())
        {
            g.setColour (m.seam);
            g.fillRect (r);
        }
        drawSurface (g, r.toFloat(), Surface::panel, m.plate, m.first, (float) shellRadius (r));
        if (! toolbar)
        {
            const auto icon = r.withTrimmedLeft (ui (8)).withWidth (ui (16)).getIntersection (r);
            if (module != nullptr && followsThemeIcon())
                drawSignalMark (g, icon, *module, m.accent);
            else
                drawMark (g, icon);
        }
    }

    void drawControl (Graphics& g, Rect r, Colour base, bool down, bool hover, bool active, bool recessed)
    {
        if (r.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        if (down && r.getHeight() > 11) r.reduce (1, 1);
        const auto b = r.toFloat().reduced (.5f);
        const bool pill = r.getHeight() <= ui (34);
        const float shortSide = jmin (b.getWidth(), b.getHeight());
        const float rad = pill ? shortSide * .5f : recessed ? 0.f : (float) shellRadius (r);
        const bool light = base.getPerceivedBrightness() >= .5f;
        const auto tint = blend (base, sel, down ? .28f : active ? .18f : hover ? .12f : .0f);
        auto body = blend (tint, recessed ? coal : white, recessed ? .07f : light ? .38f : .06f);
        ColourGradient wash (body, b.getX(), b.getY(), blend (body, accent2, pill ? .10f : .024f),
                             b.getRight(), b.getBottom(), false);
        wash.addColour (.46, blend (body, chartAnchor, pill ? .07f : .022f));
        g.setGradientFill (wash);
        g.fillRoundedRectangle (b, rad);
        ColourGradient rim (white.withAlpha (down ? .22f : .72f), b.getX(), b.getY(),
                            blend (accent2, white, .46f).withAlpha (.58f), b.getRight(), b.getBottom(), false);
        rim.addColour (.42, (light ? dark : white).withAlpha (hover ? .35f : .16f));
        rim.addColour (.78, (light ? dark : white).withAlpha (.16f));
        g.setGradientFill (rim);
        g.drawRoundedRectangle (b, rad, 1.f);
        if (hover || active)
        {
            g.setColour (sel.withAlpha (down ? .82f : .54f));
            g.drawRoundedRectangle (b, rad, 1.3f);
        }
    }

    void drawAction (Graphics& g, Button key)
    {
        auto b = key.bounds;
        if (b.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        const float diameter = (float) jmin (b.getWidth(), b.getHeight());
        auto colour = textColour();
        if (key.glyph == Glyph::pin || key.glyph == Glyph::settings)
        {
            const auto cap = b.toFloat().withSizeKeepingCentre (diameter, diameter)
                                         .reduced (key.down ? 1.95f : .85f);
            // A solid disk always means latched. The focus ring is independent of the latch.
            if (key.active)
            {
                const auto base = key.down ? sel.darker (.20f) : sel;
                g.setColour (base);
                g.fillEllipse (cap);
                colour = readableInkOn (base);
            }
            if (key.hovered || key.down)
            {
                g.setColour (textColour().withAlpha (key.down ? 1.f : .82f));
                g.drawEllipse (cap, key.down ? 1.75f : 1.1f);
            }
        }
        else if (key.down || key.hovered || key.active)
        {
            const auto base = key.glyph == Glyph::close ? Colour (0xffbe2859) : sel;
            auto cap = b.toFloat().withSizeKeepingCentre (diameter, diameter).reduced (key.down ? 1.85f : .6f);
            g.setColour (base);
            g.fillEllipse (cap);
            colour = readableInkOn (base);
        }
        drawGlyph (g, key, colour);
    }

    void drawGlyph (Graphics& g, Button key, Colour colour)
    {
        const auto b = key.bounds;
        if (b.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        const float scale = (float) jmin (b.getWidth(), b.getHeight()) / 18.f;
        g.setColour (colour);
        g.addTransform (AffineTransform::scale (scale).translated ((float) b.getCentreX(),
                                                                  (float) b.getCentreY() + (key.down ? 1.f : 0.f)));
        switch (key.glyph)
        {
            case Glyph::settings:
            {
                static const auto rays = []
                {
                    std::array<Point<float>, 8> r {};
                    for (int i = 0; i < 8; ++i)
                    {
                        const float t = (float) i * MathConstants<float>::pi * .25f;
                        r[(size_t) i] = { std::cos (t), std::sin (t) };
                    }
                    return r;
                }();
                g.drawEllipse (-4.2f, -4.2f, 8.4f, 8.4f, 1.45f);
                g.fillEllipse (-1.26f, -1.26f, 2.52f, 2.52f);
                for (const auto& ray : rays)
                    g.drawLine (3.6f * ray.x, 3.6f * ray.y, 5.42f * ray.x, 5.42f * ray.y, 1.66f);
                break;
            }
            case Glyph::close:
                g.drawLine (-3.5f, -3.5f, 3.5f, 3.5f, 1.35f);
                g.drawLine (3.5f, -3.5f, -3.5f, 3.5f, 1.35f);
                break;
            case Glyph::dock:
                g.drawLine (-4.f, -2.f, 4.f, -2.f, 1.4f);
                g.drawLine (-4.f, 2.f, 4.f, 2.f, 1.4f);
                break;
            case Glyph::minimise:
            case Glyph::popOut:
                g.drawLine (-4.f, 0.f, 4.f, 0.f, 1.5f);
                break;
            case Glyph::pin:
            {
                // Orientation identifies the state even on low-saturation custom palettes.
                if (! key.active)
                    g.addTransform (AffineTransform::rotation (.64f));
                static const Path pin = []
                {
                    Path p;
                    p.startNewSubPath (-2.65f, -4.2f);
                    p.lineTo (2.65f, -4.2f);
                    p.lineTo (1.9f, -.7f);
                    p.lineTo (3.8f, 1.25f);
                    p.lineTo (-3.8f, 1.25f);
                    p.lineTo (-1.9f, -.7f);
                    p.closeSubPath();
                    return p;
                }();
                if (key.active) g.fillPath (pin);
                else g.strokePath (pin, PathStrokeType (1.15f, PathStrokeType::curved));
                g.drawLine (0.f, 1.f, 0.f, 5.f, 1.25f);
                break;
            }
            case Glyph::previous:
            case Glyph::next:
            {
                const float x = key.glyph == Glyph::previous ? -2.f : 2.f;
                g.drawLine (-x, -3.8f, x, 0.f, 1.65f);
                g.drawLine (x, 0.f, -x, 3.8f, 1.65f);
                break;
            }
        }
    }

    void drawActions (Graphics& g, Button left, Button middle, Button right)
    {
        auto keys = right.bounds.getUnion (middle.bounds).getUnion (left.bounds);
        if (keys.isEmpty()) return;
        const auto m = Material();
        drawControl (g, keys.expanded (ui (2), keys.getHeight() <= ui (18) ? 1 : 0), blend (m.plate, m.light ? white : coal, .20f), false, false);
        for (const auto& k : { left, middle, right })
            drawAction (g, k);
    }

    void drawPopupPanel (Graphics& g, Rect bounds, Colour base, Colour tint, int outline)
    {
        // Keep the same rim on short menus and tall lists, independent of button sizing.
        const auto radius = (float) shellRadius (bounds);
        drawSurface (g, bounds.toFloat(), Surface::panel, base.withAlpha (1.f), tint, radius);
        if (outline > 0)
        {
            Graphics::ScopedSaveState state (g);
            g.setColour (tint);
            g.drawRoundedRectangle (bounds.toFloat().reduced (outline * .5f), radius, (float) outline);
        }
    }

    void clipPopupInterior (Graphics& g, Rect bounds)
    {
        juce::Path inside;
        inside.addRoundedRectangle (bounds.toFloat().reduced (2.f), jmax (1.f, (float) shellRadius (bounds) - 2.f));
        g.reduceClipRegion (inside);
    }

    void drawSurface (Graphics& g, juce::Rectangle<float> area, Surface surface, Colour base,
                      Colour tint, float radius, float opacity)
    {
        if (area.getWidth() <= 1.f || area.getHeight() <= 1.f || opacity <= 0.f
            || ! g.clipRegionIntersects (area.getSmallestIntegerContainer()))
            return;

        Graphics::ScopedSaveState state (g);
        const auto b = area.reduced (.53f);
        if (b.isEmpty()) return;
        const float rad = jlimit (0.f, .5f * jmin (b.getWidth(), b.getHeight()), radius);
        const bool well = surface == Surface::well;
        const bool band = surface == Surface::band;
        const bool bead = surface == Surface::bead;
        const bool panel = surface == Surface::panel;
        const bool light = base.getPerceivedBrightness() > .54f;
        const auto iris = blend (chartAnchor, tint, .39f);
        const auto ice = blend (accent2, white, light ? .37f : .25f);
        const float a = clamp01 (opacity * base.getFloatAlpha());
        const auto body = base.withAlpha (1.f);
        const float chroma = well ? .025f : band ? .31f : panel ? .13f : .09f;
        ColourGradient film (blend (body, iris, chroma).withAlpha (a), b.getX(), b.getY(),
                             blend (body, ice, chroma * .78f).withAlpha (a), b.getRight(), b.getBottom(), false);
        film.addColour (.31, blend (body, tint, chroma * .81f).withAlpha (a));
        film.addColour (.65, blend (body, coal, well ? .12f : .03f).withAlpha (a));
        g.setGradientFill (film);
        g.fillRoundedRectangle (b, rad);

        // A shallow vertical lip catches light on opposite sides of a recess and a raised lens.
        const float lip = jmin (b.getHeight() * .42f, band ? 7.f : panel ? 5.f : 3.6f);
        if (lip > 1.1f)
        {
            Graphics::ScopedSaveState glossClip (g);
            if (g.reduceClipRegion (area.withBottom (jmin (area.getBottom(), b.getY() + lip + 2.f))
                                        .getSmallestIntegerContainer()))
            {
                const auto c = well ? coal : white;
                ColourGradient gloss (c.withAlpha (a * (bead ? .78f : well ? .35f : .27f)),
                                      0.f, b.getY(), c.withAlpha (0.f), 0.f, b.getY() + lip, false);
                g.setGradientFill (gloss);
                g.fillRoundedRectangle (b, rad);
            }
        }
        const auto shade = light ? blend (coal, tint, .47f) : iris;
        ColourGradient rim ((well ? shade : white).withAlpha (a * .94f), b.getX(), b.getY(),
                            (well ? white : ice).withAlpha (a * .72f), b.getRight(), b.getBottom(), false);
        rim.addColour (.17, ice.withAlpha (a * .56f));
        rim.addColour (.40, shade.withAlpha (a * .42f));
        rim.addColour (.66, white.withAlpha (a * (well ? .14f : .54f)));
        rim.addColour (.90, tint.withAlpha (a * .45f));
        g.setGradientFill (rim);
        g.drawRoundedRectangle (b, rad, 1.f);
        if ((bead || band || panel) && rad > 2.5f)
        {
            const auto inner = b.reduced (1.25f);
            ColourGradient caustic (ice.withAlpha (.42f * a), inner.getX(), inner.getY(),
                                     white.withAlpha (.06f * a), inner.getCentreX(), inner.getBottom(), false);
            caustic.addColour (.36, white.withAlpha (.14f * a));
            caustic.addColour (.65, tint.withAlpha (.30f * a));
            g.setGradientFill (caustic);
            g.drawRoundedRectangle (inner, rad - 1.25f, .85f);
        }
    }

    void drawDeckShell (Graphics& g, Rect bounds, int titleHeight, Colour body, Colour tint)
    {
        if (bounds.isEmpty()) return;
        // Share the module shell's true top edge and transparent corners.
        // Keep the original deck coordinates for buttons and docking.
        Graphics::ScopedSaveState state (g);
        const Material m;
        const auto head = bounds.withHeight (jlimit (1, bounds.getHeight(), titleHeight));
        const int rad = jmin (shellRadius (bounds), head.getHeight());
        clipShell (g, bounds);
        drawSurface (g, bounds.toFloat(), Surface::panel, body, tint, (float) rad);
        if (! g.clipRegionIntersects (head)) return;
        if (isInteractiveWindowResizeActive() || isThemeLivePreviewActive())
        {
            drawSurface (g, head.toFloat(), Surface::band, body, tint, (float) rad);
            return;
        }

        // The four decks can have different widths. Cache the narrow lens only.
        struct Lens { Image strip; uint32 generation = 0; int radius = 0; int depth = 0; };
        thread_local Lens cache[4];
        thread_local unsigned next = 0;
        const auto gen = getAppearanceGeneration();
        const int depth = ui (5);
        for (const auto& lens : cache)
            if (lens.generation == gen && lens.radius == rad && lens.depth == depth
                && lens.strip.getWidth() == head.getWidth() && lens.strip.getHeight() == head.getHeight())
            {
                g.drawImageAt (lens.strip, head.getX(), head.getY());
                return;
            }
        auto& lens = cache[next++ % 4u];
        lens = { makeStrip (m, head.getWidth(), head.getHeight(), rad, depth, {}, false, false, false),
                 gen, rad, depth };
        g.drawImageAt (lens.strip, head.getX(), head.getY());
    }

    void drawDialLight (Graphics& g, Point<float> centre, float radius)
    {
        if (radius < 4.f || ! enabled()) return;
        Graphics::ScopedSaveState state (g);
        Path light, caustic;
        light.addCentredArc (centre.x, centre.y, radius, radius, 0.f, -1.36f, .28f, true);
        caustic.addCentredArc (centre.x, centre.y, radius, radius, 0.f, 1.87f, 3.08f, true);
        g.setColour (white.withAlpha (.68f));
        g.strokePath (light, PathStrokeType (1.15f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (accent2.interpolatedWith (white, .24f).withAlpha (.64f));
        g.strokePath (caustic, PathStrokeType (1.f, PathStrokeType::curved, PathStrokeType::rounded));
    }

    void drawRecordKey (Graphics& g, Rect square, bool taking, float pressure)
    {
        if (square.isEmpty() || ! g.clipRegionIntersects (square)) return;
        Graphics::ScopedSaveState state (g);
        const auto centre = square.toFloat().getCentre();
        const float d = (float) jmin (square.getWidth(), square.getHeight());
        const float push = jlimit (-.12f, 1.f, pressure);
        const float weight = clamp01 (push);
        const bool compact = d < 36.f;
        const bool light = content.getPerceivedBrightness() > .54f;
        const Colour red (0xffff2549);
        const auto ice = blend (accent2, white, .72f);
        const auto disc = [centre, d] (float fraction)
        {
            return juce::Rectangle<float> (fraction * d, fraction * d).withCentre (centre);
        };

        // The aperture is fixed. Pressure pulls both the ruby and its reflection
        // towards the centre, even at odd diameters and fractional DPI.
        const auto lens = disc (.98f);
        const auto bed = blend (content, coal, light ? .09f : .37f);
        const auto spill = blend (bed, red, taking ? .36f : .14f);
        ColourGradient crystal (blend (ice, white, .48f), lens.getTopLeft(),
                                blend (spill, ice, .78f), lens.getBottomRight(), false);
        crystal.addColour (.17, blend (bed, ice, light ? .44f : .22f));
        crystal.addColour (.42, blend (bed, coal, .26f));
        crystal.addColour (.74, spill);
        crystal.addColour (.88, blend (spill, white, light ? .46f : .26f));
        g.setGradientFill (crystal);
        g.fillEllipse (lens);
        ColourGradient rim (white, lens.getTopLeft(), ice, lens.getBottomRight(), false);
        rim.addColour (.31, white.withAlpha (.60f));
        rim.addColour (.58, blend (coal, red, .12f).withAlpha (.36f));
        rim.addColour (.85, white.withAlpha (.92f));
        g.setGradientFill (rim);
        g.drawEllipse (lens.reduced (.55f), jmax (1.f, d * .012f));

        const auto well = disc (.82f - .09f * push);
        ColourGradient pool (blend (bed, coal, .40f + .20f * weight), well.getCentreX(), well.getY(),
                             blend (spill, white, light ? .66f : .12f), well.getCentreX(), well.getBottom(), false);
        pool.addColour (.63, blend (bed, spill, .7f));
        g.setGradientFill (pool);
        g.fillEllipse (well);
        if (taking)
        {
            ColourGradient orbit (blend (red, white, .44f), well.getTopLeft(), red, well.getBottomRight(), false);
            orbit.addColour (.38, red);
            orbit.addColour (.78, Colour (0xffff543a));
            g.setGradientFill (orbit);
        }
        else
            g.setColour (white.withAlpha (.42f + .42f * weight));
        g.drawEllipse (well, jmax (1.f, d * (taking ? .022f : .012f) + weight));
        if (! compact)
            drawDialLight (g, centre, d * (.46f - .023f * push));

        // A circular record symbol changes to a stop key only when capture
        // actually started. Colour never follows the user's plot palette.
        const auto core = disc ((taking ? .47f : .666f) * (1.f - push * .22f));
        const float size = core.getWidth();
        const float radius = size * (taking ? .233f : .5f);
        const auto ruby = [weight] (uint32 argb) { return blend (Colour (argb), Colour (0xff81082e), .52f * weight); };
        ColourGradient jelly (ruby (0xffff9a9f), core.getX() + size * .35f, core.getY() + size * .21f,
                              ruby (0xff800026), core.getRight(), core.getBottom(), true);
        jelly.addColour (.24, ruby (0xffff394b));
        jelly.addColour (.51, ruby (0xffe3002b));
        jelly.addColour (.75, ruby (0xffb3002e));
        g.setGradientFill (jelly);
        g.fillRoundedRectangle (core, radius);
        if (size < 8.f) return;

        ColourGradient refraction (white.withAlpha (.49f - weight * .22f), centre.x, core.getY(),
                                   Colour (0xffffae79), centre.x, core.getBottom(), false);
        refraction.addColour (.25, white.withAlpha (0.f));
        refraction.addColour (.63, red.withAlpha (0.f));
        refraction.addColour (.86, Colour (0x83ff3e28));
        g.setGradientFill (refraction);
        g.fillRoundedRectangle (core.reduced (size * .018f), radius * .96f);
        g.setColour (Colour (0xffffdada).withAlpha (.46f - weight * .25f));
        g.drawRoundedRectangle (core.reduced (.45f), jmax (1.f, radius - .45f), .88f);
        if (compact) return;
        Path glint;
        glint.addCentredArc (core.getX() + radius, core.getY() + radius,
                             radius * .76f, radius * .76f, 0.f, -1.21f, -.25f, true);
        g.setColour (white.withAlpha (.82f - weight * .56f));
        g.strokePath (glint, PathStrokeType (jmax (1.f, size * .049f),
                                            PathStrokeType::curved, PathStrokeType::rounded));
    }

    void drawSlider (Graphics& g, Rect bounds, float value, Colour tint, bool dragging, float neutral)
    {
        if (bounds.isEmpty()) return;
        const auto f = bounds.toFloat();
        const float x = f.getX() + clamp01 (value) * f.getWidth();
        const float originX = f.getX() + clamp01 (neutral) * f.getWidth();
        const float h = jmin (f.getHeight(), jlimit (4.f, 8.f, f.getHeight() * .53f));
        const auto groove = f.withSizeKeepingCentre (f.getWidth(), h);
        drawSurface (g, groove, Surface::well, coal.withAlpha (.93f), tint, h * .5f);
        if (std::abs (x - originX) > .5f)
        {
            const juce::Rectangle<float> trail (jmin (originX, x), groove.getY() + 1.f,
                                          std::abs (x - originX), jmax (1.f, h - 2.f));
            g.setGradientFill (ColourGradient (blend (tint, white, .3f), originX, 0.f,
                                               tint, x, 0.f, false));
            g.fillRoundedRectangle (trail, h * .5f);
        }
        if (neutral >= 0.f)
        {
            g.setColour (white.withAlpha (.62f));
            g.drawVerticalLine (roundToInt (originX), groove.getY() - 1.f, groove.getBottom() + 1.f);
        }
        const float d = jmin (f.getWidth(), jlimit (8.f, dragging ? 18.f : 15.f, f.getHeight() + 3.f));
        const auto thumb = f.withSizeKeepingCentre (d, d).withCentre ({ x, f.getCentreY() });
        drawSurface (g, thumb, Surface::bead, blend (tint, white, dragging ? .7f : .38f), tint, d * .5f);
    }

    void drawFloatingPlate (Graphics& g, Rect area)
    {
        if (area.isEmpty()) return;
        const Material m;
        const auto a = area.toFloat().reduced (.55f);
        const float r = a.getHeight() * .5f;
        auto fill = blend (m.plate, m.light ? white : coal, .35f);
        ColourGradient wash (fill.withAlpha (.82f), a.getX(), a.getY(),
                             blend (fill, m.chart, .13f).withAlpha (.69f), a.getRight(), a.getBottom(), false);
        wash.addColour (.58, fill.withAlpha (.63f));
        g.setGradientFill (wash);
        g.fillRoundedRectangle (a, r);
        for (int j = 0; j < 3; ++j)
        {
            const float amount = j == 0 ? .90f : j == 1 ? .29f : .16f;
            ColourGradient bend (white.withAlpha (amount), a.getX(), a.getY(),
                                 blend (white, accent2, .18f).withAlpha (amount), a.getRight(), a.getBottom(), false);
            bend.addColour (.25, m.first.withAlpha (amount * .45f));
            bend.addColour (.67, white.withAlpha (amount * .38f));
            g.setGradientFill (bend);
            g.drawRoundedRectangle (a.reduced ((float) j), jmax (1.f, r - (float) j), 1.f);
        }
    }

    void Panel::draw (Graphics& g, Rect bounds, Rect title, Rect plot, Point<int> pos, ModuleType kind,
                      const String& label, const Button& settings, const Button& dock, const Button& close,
                      bool direct, bool dragging)
    {
        if (bounds.isEmpty() || title.isEmpty()) return;
        const Material m;
        const bool large = spacious (bounds);
        const auto shell = bounds; // Shared edges must stay flush, even at the spacious breakpoint.
        if (shell.isEmpty()) return;
        // The divider has its own opaque seam below the optical strip.
        const int cap = jlimit (1, shell.getHeight(), title.getBottom());
        const int baseH = jlimit (1, shell.getHeight(), bounds.getHeight() - plot.getBottom());
        const int radius = jmax (1, shellRadius (shell));
        const int lowerRadius = ModuleGeometry::footRadius (radius);
        const auto topBox = shell.withHeight (cap);
        const auto foot = shell.withTop (shell.getBottom() - baseH);
        const bool draft = dragging || isInteractiveWindowResizeActive() || isThemeLivePreviewActive();

        Graphics::ScopedSaveState state (g);
        if (! plot.isEmpty()) g.excludeClipRegion (plot);
        const auto clip = g.getClipBounds();
        if (clip.isEmpty()) return;

        // Leave the middle open for the direct renderer. Never sample a module by
        // calling its paint method recursively or by downloading its framebuffer.
        const bool showThrough = direct && ! draft;
        // The strips and side rails provide all coverage. A rectangular undercoat
        // would replace the true background in each transparent corner.
        g.setOpacity (1.f);
        const auto gen = getAppearanceGeneration();
        const int depth = ui (5);
        const bool waterfall = kind == ModuleType::spectrogram || kind == ModuleType::spectrogram3d;
        // JUCE interpolates each damaged scanline separately. At fractional
        // DPI its rounding can change a pixel between a full and a partial
        // repaint. Sample the narrow title once, anchored to the panel origin.
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const float sample = scale > 0.f && std::abs (scale - std::round (scale)) > .001f ? scale : 1.f;
        const int topW = jmax (1, roundToInt (sample * shell.getWidth()));
        const int topH = jmax (1, roundToInt (sample * cap));
        if (! draft && (top.getWidth() != topW || top.getHeight() != topH || width != shell.getWidth() || height != shell.getHeight()
                        || generation != gen || inset != cap || radiusCached != radius
                        || baseHeight != baseH || bevelDepth != depth
                        || origin != pos || transmitted != showThrough || waterfallCached != waterfall))
        {
            width = shell.getWidth();
            height = shell.getHeight();
            generation = gen;
            inset = cap;
            radiusCached = radius;
            baseHeight = baseH;
            bevelDepth = depth;
            origin = pos;
            transmitted = showThrough;
            waterfallCached = waterfall;
            const auto strip = makeStrip (m, width, cap, radius, depth, pos, false, waterfall, showThrough);
            if (strip.getWidth() == topW && strip.getHeight() == topH)
                top = strip;
            else if (strip.isValid())
            {
                // Moving the glass changes its illumination without changing its size.
                // Keep JUCE's resampling transform and clear alpha before reusing the target.
                if (top.getWidth() == topW && top.getHeight() == topH && top.getReferenceCount() == 1)
                    top.clear (top.getBounds());
                else
                    top = Image (Image::ARGB, topW, topH, true, SoftwareImageType {});

                Graphics scaled (top);
                scaled.setImageResamplingQuality (Graphics::mediumResamplingQuality);
                scaled.drawImageTransformed (strip, AffineTransform::scale ((float) topW / (float) strip.getWidth(),
                                                                            (float) topH / (float) strip.getHeight()));
            }
            else
                top = {};
            bottom = makeStrip (m, width, lowerRadius, lowerRadius, baseH,
                                pos.translated (0, height - lowerRadius), true, waterfall, false);
        }
        if (draft || cap + lowerRadius > shell.getHeight()) ModuleGeometry::clipShell (g, shell);
        for (int side : { -1, 1 })
        {
            const int x = side < 0 ? shell.getX() : plot.getRight();
            const int w = jmax (1, plot.getX());
            // End the straight rail where the lower cached arc starts.
            const int end = draft ? plot.getBottom() : jmin (plot.getBottom(), shell.getBottom() - lowerRadius);
            const Rect rail (x, plot.getY(), w, jmax (0, end - plot.getY()));
            if (! clip.intersects (rail)) continue;
            g.setColour (blend (m.plate, side < 0 ? m.chart : m.first, .30f));
            g.fillRect (rail);
            ColourGradient shine (white.withAlpha (side < 0 ? .52f : .13f), 0, (float) rail.getY(),
                                  white.withAlpha (side < 0 ? .11f : .58f), 0, (float) rail.getBottom(), false);
            g.setGradientFill (shine);
            g.fillRect (rail.withX (side < 0 ? x : x + w - 1).withWidth (1));
        }
        if (draft)
        {
            g.setColour (blend (m.plate, m.chart, .12f));
            g.fillRect (topBox);
            g.fillRect (foot);
        }
        else
        {
            if (clip.getBottom() > shell.getBottom() - lowerRadius)
                g.drawImageAt (bottom, foot.getX(), shell.getBottom() - lowerRadius);
            if (clip.intersects (topBox))
                g.drawImage (top, topBox.toFloat(), RectanglePlacement::stretchToFit);
        }

        // The seam is outside the optical transmission strip.
        g.setColour (m.seam);
        g.fillRect (shell.getX(), title.getBottom(), shell.getWidth(), ModuleGeometry::divider);
        if (! clip.intersects (title)) return;
        if (pointerX >= 0)
        {
            const float x = (float) pointerX;
            const float y = (float) title.getY();
            const float rad = (float) ui (60);
            const auto span = title.reduced (ui (5), 1).withHeight (ui (4))
                                   .getIntersection (Rect ((int) std::floor (x - rad) - 2, title.getY(),
                                                           (int) std::ceil (rad * 2.f) + 4, title.getHeight()));
            if (! span.isEmpty() && clip.intersects (span))
            {
                g.setGradientFill (ColourGradient (white.withAlpha (dragging ? .44f : .21f), x, y,
                                                   white.withAlpha (0.f), x + rad, y, true));
                g.fillRect (span);
            }
        }
        auto text = title.reduced (large ? ui (10) : ui (4), 0);
        const auto keys = settings.bounds.getUnion (dock.bounds).getUnion (close.bounds);
        text.setRight (jmax (text.getX(), keys.getX() - ui (6)));
        if (text.getWidth() >= ui (62))
        {
            const auto icon = text.removeFromLeft (ui (16));
            if (clip.intersects (icon.expanded (4)))
            {
                if (followsThemeIcon()) signalMark (g, icon, symbolFor (kind), m.accent);
                else                    drawSelectedTitleIcon (g, icon, m.type);
            }
            text.removeFromLeft (ui (5));
        }
        if (text.getWidth() > ui (7) && clip.intersects (text.expanded (4)))
        {
            const auto translated = y2k::tr (label);
            g.setColour (m.type);
            const auto font = captionFont (translated, large ? 12.5f : 11.8f);
            SymbolGlyphs::drawText (g, translated, text, Justification::centredLeft, font);
        }
        if (! keys.isEmpty() && clip.intersects (keys.expanded (ui (4), 3)))
            drawActions (g, settings, dock, close);
    }
}
