#pragma once

#include "source/ui/ModuleWorkspace.h"
#include <array>
#include <vector>

// The cut-out next to the name tag is separate from the user's title icon.
// Keep the drawings independent of both the palette and the render target.
namespace PinkXP::Purikura
{
namespace detail
{
    enum Tint { outline, white, blush, candy, mint, paleMint };

    struct Pen
    {
        juce::Path path;
        operator const juce::Path&() const noexcept { return path; }
        Pen (float x, float y) { path.startNewSubPath (x, y); }
        Pen& line (float x, float y) { path.lineTo (x, y); return *this; }
        Pen& bend (float a, float b, float x, float y) { path.quadraticTo (a, b, x, y); return *this; }
        Pen& curl (float a, float b, float c, float d, float x, float y)
        {
            path.cubicTo (a, b, c, d, x, y);
            return *this;
        }
    };

    struct Print
    {
        struct Layer { Tint tint; juce::Path path; };
        std::vector<Layer> layers;
        juce::Path cut;

        static juce::Path trace (const juce::Path& p, float width)
        {
            juce::Path result;
            const juce::PathStrokeType nib (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            nib.createStrokedPath (result, p, {}, 3.f);
            return result;
        }

        void stroke (const juce::Path& p, float width = 1.2f, Tint ink = outline)
        {
            cut.addPath (trace (p, width + 2.9f));
            layers.push_back ({ink, trace (p, width)});
        }

        void shape (juce::Path p, Tint tint, float width = 1.3f)
        {
            p.closeSubPath();
            if (width > 0)
                cut.addPath (trace (p, width + 2.9f));
            layers.push_back ({tint, std::move (p)});
            if (width > 0)
                layers.push_back ({outline, trace (layers.back().path, width)});
        }

        void oval (float x, float y, float rx, float ry, Tint tint, float width = 1.3f)
        {
            juce::Path p;
            p.addEllipse (x - rx, y - ry, 2 * rx, 2 * ry);
            shape (std::move (p), tint, width);
        }

        void box (float x, float y, float w, float h, float r, Tint tint, float width = 1.3f)
        {
            juce::Path p;
            p.addRoundedRectangle (x, y, w, h, r);
            shape (std::move (p), tint, width);
        }

        void smile (float x, float y, float half, bool wink = false)
        {
            oval (x - half, y, .87f, 1.15f, outline, 0);
            if (wink)
                stroke (Pen (x + half + .8f, y - 1).line (x + half - .7f, y).line (x + half + .8f, y + .4f));
            else
                oval (x + half, y, .87f, 1.15f, outline, 0);
            stroke (Pen (x - 1.3f, y + .9f).bend (x, y + 3.2f, x + 1.3f, y + .9f), 1.05f);
        }

        void heart (float x, float y, float r, Tint tint, float weight = 1.2f)
        {
            shape (Pen (x, y - .48f*r).curl (x - .82f*r, y - 1.55f*r, x - 1.8f*r, y - .22f*r, x, y + r)
                .curl (x + 1.78f*r, y - .32f*r, x + .68f*r, y - 1.57f*r, x, y - .48f*r), tint, weight);
        }
    };

    inline Print makePrint (ModuleType type)
    {
        Print s;
        switch (type)
        {
            case ModuleType::loudness: // headphone kitten
                s.stroke (Pen (2, 9).curl (1, -3, 19, -3, 18, 9), 2.4f);
                s.shape (Pen (4, 7).line (5, 2).line (9, 5).bend (10, 4, 12, 5).line (16, 2)
                    .line (16, 7).curl (23, 17, -3, 16, 4, 7), blush);
                s.box (0, 6, 4, 6, 2, mint);
                s.box (16, 6, 4, 6, 2, mint);
                s.smile (10, 9, 3.4f);
                break;
            case ModuleType::oscilloscope: // singing whale
                s.shape (Pen (1, 8).curl (1, 2, 10, 1, 13, 7).bend (18, 12, 17, 4)
                    .bend (20, 4, 20, 6).bend (22, 3, 24, 5).bend (22, 9, 19, 9)
                    .curl (16, 16, 0, 16, 1, 8), paleMint);
                s.stroke (Pen (1.8f, 10).bend (5, 13, 9, 10));
                s.oval (6, 7.6f, 1, 1.1f, outline, 0);
                s.stroke (Pen (11, 10).bend (16, 14, 15, 9));
                s.heart (8, 0, 2.8f, candy);
                break;
            case ModuleType::spectrum: // three dancing peaks
                s.shape (Pen (4, 13).line (0, 3).bend (0, 1, 6, 6).line (9, .5f)
                    .bend (10, -1, 13, 6).bend (20, 0, 19, 3).line (16, 13).bend (9, 15, 4, 13), candy);
                s.smile (10, 9, 3.7f);
                s.oval (0, 3, 1.6f, 1.6f, mint);
                s.oval (9.5f, .5f, 1.6f, 1.6f, white);
                s.oval (19, 3, 1.6f, 1.6f, mint);
                break;
            case ModuleType::phase: // cherry twins
                s.stroke (Pen (4, 9).bend (9, 5, 10, 0).bend (15, 3, 15, 8), 1.65f);
                s.shape (Pen (10, 1).bend (15, -3, 20, 1).bend (15, 4, 10, 1), mint);
                s.oval (5, 10, 4.8f, 4.6f, candy);
                s.oval (15, 9, 4.8f, 4.7f, blush);
                s.stroke (Pen (2.5f, 9).bend (3, 7.5f, 4, 7.5f), 1.4f, white);
                s.stroke (Pen (13, 9).bend (15, 12, 17, 9));
                break;
            case ModuleType::dynamics: // rabbit with one folded ear
                s.shape (Pen (4, 7).curl (-1, -2, 6, -3, 8, 5).line (11, 5)
                    .curl (11, -2, 20, -1, 16, 4).line (14, 4).line (14, 6)
                    .curl (23, 17, -4, 18, 4, 7), blush);
                s.stroke (Pen (4, 2).line (5.5f, 5), 1.6f, candy);
                s.smile (9, 10, 3.8f, true);
                s.heart (17, 12, 3.2f, mint);
                break;
            case ModuleType::waveform: // a ghost trailing a ripple
                s.shape (Pen (1, 8).curl (2, -2, 13, -2, 15, 6).curl (17, 11, 20, 5, 22, 8)
                    .bend (22, 14, 16, 12).bend (13, 16, 9, 12).bend (0, 16, 1, 8), paleMint);
                s.smile (8, 6, 3.6f);
                s.oval (3.4f, 8.4f, 1.5f, .75f, candy, 0);
                s.oval (13, 8, 1.5f, .75f, candy, 0);
                break;
            case ModuleType::vuMeter: // bear meter
                s.oval (3, 3, 3.2f, 3, candy);
                s.oval (15, 3, 3.2f, 3, candy);
                s.oval (9, 8, 8.3f, 6.6f, blush);
                s.stroke (Pen (3, 8).bend (9, 0, 15, 8));
                s.stroke (Pen (9, 10).line (13, 4), 1.6f);
                s.oval (9, 10, 2, 1.7f, mint);
                break;
            case ModuleType::spectrogram: // rainbow and two puffs
                s.shape (Pen (1, 12).curl (1, -4, 21, -4, 21, 12).line (15, 12)
                    .curl (15, 4, 7, 4, 7, 12), candy);
                s.stroke (Pen (4, 12).curl (4, .5f, 18, .5f, 18, 12), 2.6f, paleMint);
                s.shape (Pen (1, 14).bend (-3, 11, 2, 10).bend (4, 5, 8, 11).bend (11, 14, 5, 14), white);
                s.shape (Pen (16, 14).bend (11, 12, 16, 10).bend (20, 5, 22, 10)
                    .bend (26, 14, 21, 14), white);
                break;
            case ModuleType::spectrogram3d: // layered slice
                s.shape (Pen (0, 7).line (12, 1).line (20, 6).line (20, 13).line (0, 14), blush);
                s.stroke (Pen (1, 11).line (19, 10), 2, candy);
                s.shape (Pen (0, 7).line (12, 1).bend (18, 1, 20, 6).line (0, 7), white);
                s.oval (13, 2, 3, 2.9f, candy);
                s.stroke (Pen (13, 0).line (15, -2), 1.8f);
                break;
            case ModuleType::stereoField: // ringed planet
                s.oval (11, 7, 7.2f, 7.1f, paleMint);
                s.shape (Pen (4, 6).curl (-8, 13, 7, 13, 20, 5).bend (25, 1, 18, 3)
                    .bend (31, 3, 11, 15).curl (0, 19, -6, 11, 4, 6), candy);
                s.smile (10, 5, 3.1f);
                break;
            case ModuleType::stereoMap: // butterfly
                s.shape (Pen (10, 7).curl (-3, -10, -1, 8, 4, 8).curl (-1, 13, 7, 16, 10, 10)
                    .curl (16, 17, 21, 11, 16, 8).curl (24, 6, 21, -7, 10, 7), blush);
                s.heart (5, 5, 2.6f, candy, 0);
                s.heart (16, 5, 2.6f, candy, 0);
                s.stroke (Pen (8, 1).line (10, 5).line (13, 1));
                s.oval (10.5f, 8, 1.9f, 4.3f, mint);
                break;
            case ModuleType::virtuPet: // floppy-ear puppy, only in the pet HUD
                s.oval (10, 7, 7.6f, 6.5f, white);
                s.shape (Pen (6, 1).curl (-1, -1, -4, 13, 3, 10).bend (5, 8, 6, 1), candy);
                s.shape (Pen (14, 1).curl (20, -1, 24, 12, 17, 10).bend (15, 8, 14, 1), candy);
                s.smile (10, 7, 3.1f);
                s.oval (10, 7, 1.25f, .85f, outline, 0);
                break;
            case ModuleType::milkdrop: // milk splash
                s.shape (Pen (10, 0).curl (13, 6, 19, 7, 16, 12).curl (13, 17, 1, 15, 3, 9)
                    .bend (4, 6, 10, 0), paleMint);
                s.oval (1, 4, 1.4f, 1.9f, mint);
                s.oval (19, 5, 1.6f, 1.4f, candy);
                s.smile (9.5f, 9, 3.2f, true);
                s.stroke (Pen (6, 6).line (8, 4), 1.25f, white);
                break;
            case ModuleType::tempoKey: // winged eighth note
                s.shape (Pen (6, 9).curl (-1, -1, -3, 7, 1, 7).bend (-2, 10, 5, 12), white);
                s.shape (Pen (11, 11).line (11, 0).bend (23, 1, 17, 8).bend (17, 5, 14, 5)
                    .line (14, 11).bend (14, 16, 7, 14).bend (0, 10, 11, 8), candy);
                s.oval (8, 11, 1.4f, .9f, white, 0);
                break;
            case ModuleType::recorder: // pocket camera
                s.box (5, 0, 8, 4, 1.2f, mint);
                s.box (0, 3, 19, 11, 2.4f, blush);
                s.oval (9, 8.5f, 4.2f, 4.2f, candy);
                s.oval (8, 7.5f, 1.5f, 1.5f, white, 0);
                s.oval (16, 6, 1.1f, 1.1f, outline, 0);
                break;
            case ModuleType::systemMonitor: // tiny smiling iMac
                s.box (5, 10, 8, 4, 1.8f, mint);
                s.box (0, 0, 18, 11, 2.5f, candy);
                s.box (2, 2, 14, 7, 1.8f, white, 0);
                s.smile (9, 5, 3.6f);
                break;
            case ModuleType::utility: // magic pencil
                s.shape (Pen (1, 14).line (3, 8).line (15, 0).bend (19, 0, 19, 5).line (7, 13), candy);
                s.shape (Pen (1, 14).line (3, 8).line (7, 13), white);
                s.stroke (Pen (13, 2).line (16, 7), 2, paleMint);
                s.shape (Pen (3, 0).line (4, 2).line (6, 3).line (4, 4).line (3, 6).line (2, 4)
                    .line (0, 3).line (2, 2), mint, 1);
                break;
            case ModuleType::wovenScope: // wrapped sweet
                s.shape (Pen (7, 6).line (1, 2).line (0, 7).line (1, 12).line (7, 9), mint);
                s.shape (Pen (16, 6).line (22, 2).line (23, 6).line (22, 11).line (16, 9), mint);
                s.oval (11.5f, 7, 6.4f, 6.3f, blush);
                s.stroke (Pen (6, 7).bend (11, 6, 11, 1.5f), 2.3f, candy);
                s.stroke (Pen (12, 12.5f).bend (13, 8, 17, 7), 2.3f, candy);
                break;
            case ModuleType::harmonicRoll: // cat piano
                s.shape (Pen (1, 6).line (2, 0).line (7, 3).line (13, 3).line (18, 0)
                    .line (19, 6).line (19, 14).line (1, 14), candy);
                s.box (1, 6, 18, 8, 1, white);
                for (float x : {5.5f, 10.f, 14.5f})
                {
                    s.stroke (Pen (x, 6).line (x, 14), .9f);
                    s.box (x - 1.2f, 6, 2.4f, 4, .6f, outline, 0);
                }
                break;
            case ModuleType::visualStage: // shooting star
                s.shape (Pen (1, 2).bend (7, 2, 15, 7).line (12, 12).line (0, 9)
                    .line (4, 7).line (0, 5).line (4, 5), mint);
                s.shape (Pen (15, 0).line (18, 4).line (23, 4).line (20, 8).line (22, 13)
                    .line (16, 12).line (12, 15).line (12, 10).line (7, 7).line (13, 5), blush);
                s.oval (14, 8, .9f, 1.1f, outline, 0);
                s.oval (18, 7, .9f, 1.1f, outline, 0);
                break;
            case ModuleType::winampPlayer: // mixtape
                s.box (0, 0, 21, 13, 2.1f, candy);
                s.box (3, 2.5f, 15, 6, 2.6f, white, 1.1f);
                s.oval (6, 5.5f, 1.5f, 1.5f, outline, 0);
                s.oval (15, 5.5f, 1.5f, 1.5f, outline, 0);
                s.shape (Pen (4, 13).line (6, 10).line (15, 10).line (17, 13), paleMint, 1);
                break;
            case ModuleType::liquidChrome: // jelly drop and a tiny satellite bubble
                s.shape (Pen (9, 0).curl (8, 4, 1, 6, 2, 11).curl (3, 18, 16, 17, 16, 10)
                    .bend (16, 6, 9, 0), mint);
                s.oval (6, 8, 1.1f, 1.5f, white, 0);
                s.smile (10, 11, 2.6f);
                s.oval (19, 3, 2.1f, 2.1f, blush);
                break;
            case ModuleType::stereoSpeakers: // matching heart speakers
                for (float x : {0.f, 11.f})
                {
                    s.box (x, 1, 9, 14, 1.6f, x == 0 ? blush : paleMint);
                    s.oval (x + 4.5f, 4, 1.2f, 1.2f, outline, 0);
                    s.heart (x + 4.5f, 10, 3.2f, x == 0 ? candy : mint);
                }
                break;
            case ModuleType::trackCard: // signed instant photo
                s.shape (Pen (0, 3).line (12, 0).line (15, 13).line (3, 16), white);
                s.shape (Pen (2, 4).line (11, 2).line (13, 9).line (4, 11), paleMint, .9f);
                s.heart (16, 8, 5.8f, candy);
                s.oval (13.5f, 6, .8f, .9f, white, 0);
                break;
            // Split meters are still reachable through previously saved desks.
            case ModuleType::lufsRealtime:
                s.oval (8, 7, 7, 7, paleMint);
                s.stroke (Pen (8, 3).line (8, 7).line (11, 9), 1.7f);
                s.heart (14, 11, 3.6f, candy);
                break;
            case ModuleType::truePeak:
                s.shape (Pen (0, 14).line (8, 1).line (12, 8).line (15, 4).line (21, 14), paleMint);
                s.shape (Pen (5, 6).line (8, 1).line (11, 6).line (8, 5), white);
                s.oval (16, 1, 2, 2, candy);
                break;
            case ModuleType::oscilloscopeWave:
                s.shape (Pen (0, 6).line (0, 1).line (5, 5).curl (20, -10, 25, 22, 5, 9).line (0, 13), mint);
                s.oval (14, 6, 1, 1, outline, 0);
                s.stroke (Pen (10, 5).bend (7, 6, 10, 9));
                break;
            case ModuleType::phaseCorrelation:
                s.shape (Pen (10, 6).curl (-4, -10, -2, 22, 10, 8).curl (23, 22, 24, -9, 10, 6), blush);
                s.heart (10, 7, 3.6f, candy);
                break;
            case ModuleType::phaseBalance:
                s.stroke (Pen (1, 5).line (18, 5), 2);
                s.shape (Pen (6, 14).line (10, 5).line (14, 14), mint);
                s.oval (2, 5, 3.6f, 3.6f, candy);
                s.oval (18, 5, 3.6f, 3.6f, blush);
                break;
            case ModuleType::dynamicsMeters:
                s.box (1, 0, 7, 14, 2, paleMint);
                s.box (10, 3, 7, 11, 2, blush);
                s.stroke (Pen (3, 4).line (6, 4).line (4.5f, 4).line (4.5f, 2.5f).line (4.5f, 5.5f));
                s.stroke (Pen (12, 7).line (15, 7));
                break;
            case ModuleType::dynamicsDr:
                s.shape (Pen (0, 5).line (5, 5).line (11, 0).line (11, 14).line (5, 9).line (0, 9), mint);
                s.stroke (Pen (14, 4).bend (17, 7, 14, 10), 1.7f);
                s.stroke (Pen (18, 2).bend (23, 7, 18, 12), 1.7f);
                break;
            case ModuleType::dynamicsCrest:
                s.shape (Pen (0, 13).line (4, 2).bend (8, 0, 14, 2).line (18, 13).bend (9, 16, 0, 13), blush);
                s.oval (9, 2, 5, 2, candy);
                s.smile (9, 8, 3);
                break;
        }
        // Slightly crooked, like placing a print on the edge of a torn tab.
        const auto lean = juce::AffineTransform::rotation (static_cast<int> (type) % 2 == 0 ? -.115f : .102f);
        s.cut.applyTransform (lean);
        for (auto& layer : s.layers) layer.path.applyTransform (lean);
        return s;
    }
}

// Each outline is converted to a fill once. Only the swatches and the fit
// transform depend on the current palette, DPI or available title space.
inline void draw (juce::Graphics& g, juce::Rectangle<int> slot, ModuleType type)
{
    if (getCurrentSkin() != SkinId::purikura || slot.getHeight() < 10 || slot.getWidth() < 14
        || ! g.clipRegionIntersects (slot))
        return;
    static constexpr int count = static_cast<int> (ModuleType::stereoSpeakers);
    const int index = static_cast<int> (type) - 1;
    if (! juce::isPositiveAndBelow (index, count))
        return;
    static const auto collection = []
    {
        std::array<detail::Print, count> prints;
        for (int i = 0; i < count; ++i)
            prints[(size_t) i] = detail::makePrint (static_cast<ModuleType> (i + 1));
        return prints;
    }();
    const auto& art = collection[(size_t) index];
    const auto inkColour = sel.interpolatedWith (face, .52f).interpolatedWith (juce::Colours::black, .78f);
    const auto paper = juce::Colours::white;
    const auto pastel = [paper] (juce::Colour base, float amount)
    {
        return base.interpolatedWith (paper, base.getPerceivedBrightness() < .42f ? amount + .18f : amount);
    };
    const juce::Colour palette[] { inkColour, paper, pastel (sel, .55f), pastel (sel, .13f),
                                  pastel (accent2, .20f), pastel (accent2, .61f) };
    const auto box = slot.toFloat().withTrimmedBottom (.75f);
    const auto t = art.cut.getTransformToScaleToFit (box, true);
    juce::Graphics::ScopedSaveState saved (g);
    if (! g.reduceClipRegion (slot)) return;
    g.setColour (inkColour.withAlpha (.44f));
    g.fillPath (art.cut, t.translated (.3f, .72f));
    g.setColour (paper);
    g.fillPath (art.cut, t);
    for (const auto& layer : art.layers)
    {
        g.setColour (palette[layer.tint]);
        g.fillPath (layer.path, t);
    }
}
}
