#pragma once

#include "source/ui/PinkXPStyle.h"
#include <cmath>

namespace y2k::ui::styleThumbnailDetail
{
    // Independent of the live palette. Each tile uses the same signal and
    // panel geometry, so changing the finish is easy to see at small sizes.
    enum class Finish { pixel, classic, luna, silver, mercury, paper, glass, neon, terminal };

    struct Swatch
    {
        juce::uint32 well, rim, titleA, titleB, shadow, signal, peak;
    };

    inline constexpr Swatch colours[] {
        { 0x180f19, 0x603149, 0xff74ab, 0xcf365e, 0x853459, 0xff9dc3, 0x79f9dc },
        { 0xfaffff, 0x999c9e, 0x000080, 0x347eb9, 0x007472, 0x43ceca, 0x000080 },
        { 0xf7faff, 0x6194df, 0x428cff, 0x0037b7, 0x135cc9, 0x82b2ff, 0x338d34 },
        { 0xeff7ff, 0x8097ad, 0xf8fdff, 0x5c758f, 0x006ba3, 0x73c4fc, 0x6335c8 },
        { 0x101421, 0x596377, 0xc7d6f1, 0x242939, 0x284981, 0x91b2ee, 0xc4fa42 },
        { 0xfbfaf6, 0xcdcec8, 0xfafaf8, 0xe9e9e4, 0x343434, 0x939895, 0xf24718 },
        { 0x111629, 0x918eb6, 0x827ba9, 0x2b2d48, 0x46338f, 0xbbaaff, 0x60f3dc },
        { 0x180d29, 0x904fa4, 0xf68ecf, 0x9161d6, 0x6a2a9a, 0xf29aff, 0x73f3ff },
        { 0x020b04, 0x157f16, 0x36e225, 0x149400, 0x114910, 0x4ef928, 0xb2ff5a }
    };

    inline juce::Colour rgb (juce::uint32 colour) noexcept { return juce::Colour (0xff000000u | colour); }

    struct Board
    {
        juce::Graphics& g;
        Finish finish;
        juce::Colour well, rim, titleA, titleB, shadow, signal, peak;

        void block (float x, float y, float w, float h, juce::Colour c) const
        {
            g.setColour (c);
            g.fillRect (x, y, w, h);
        }

        void caption (float x, float y, float width, float height) const
        {
            const bool metal = finish == Finish::silver || finish == Finish::mercury;
            const bool vertical = metal || finish == Finish::luna || finish == Finish::glass;
            const bool flat = finish == Finish::paper || finish == Finish::pixel || finish == Finish::terminal;
            const auto white = juce::Colours::white;
            auto ink = flat || finish == Finish::neon ? rgb (0x181823) : white;
            juce::ColourGradient band (titleA, x, y, titleB, vertical ? x : x + width,
                                       vertical ? y + height : y, false);
            if (metal)
            {
                band.addColour (.38, titleB);
                band.addColour (.52, white);
                band.addColour (.68, titleA);
                ink = rgb (0x22334c);
            }
            else if (finish == Finish::luna)
            {
                band.addColour (.24, rgb (0x1669f2));
                band.addColour (.75, rgb (0x0044cf));
            }
            g.setGradientFill (band);
            g.fillRect (x, y, width, height);
            if (vertical)
                block (x + .5f, y, width - 1.f, .5f, white.withAlpha (.72f));
            if (finish == Finish::glass || metal)
            {
                juce::ColourGradient sheen (white.withAlpha (.58f), x + width * .35f, y,
                                             white.withAlpha (0.f), x + width * .66f, y + height, true);
                g.setGradientFill (sheen);
                g.fillRect (x, y, width, height * .65f);
            }
            const float mid = y + height * .5f;
            const float end = x + width;
            block (x + 1.f, mid - .75f, 1.5f, 1.5f, finish == Finish::paper ? peak : ink);
            block (x + 3.5f, mid - .5f, width * .22f, 1.f, ink.withAlpha (.78f));
            if (height < 3.f)
            {
                block (end - 2.5f, mid - .5f, 1.5f, 1.f, ink.withAlpha (.74f));
                return;
            }
            for (int i = 0; i < 3; ++i)
            {
                const float left = end - 3.5f - 3.f * (float) i;
                if (finish == Finish::classic || finish == Finish::luna || finish == Finish::pixel)
                {
                    const auto tile = finish == Finish::classic ? rgb (0xc0c0c0)
                                    : finish == Finish::pixel ? well : i == 0 ? rgb (0xee5931) : titleA;
                    block (left, mid - 1.f, 2.5f, 2.5f, tile);
                    block (left, mid - 1.f, 2.5f, .5f, white.withAlpha (.84f));
                    block (left + .5f, mid + .5f, 1.5f, .5f, finish == Finish::classic ? titleA : white);
                }
                else
                    block (left, mid - .5f, 1.5f, 1.f, i == 0 && finish == Finish::neon ? peak : ink);
            }
        }

        void spectrum() const
        {
            constexpr int height[] { 0, 1, 7, 11, 10, 15, 9, 4, 3, 8, 6, 11, 6, 9, 5,
                                     8, 12, 19, 7, 14, 9, 3, 7, 11, 8, 5, 13, 9, 11, 5,
                                     8, 10, 5, 8, 7, 9, 7, 8, 6, 10, 9, 12, 10, 11, 12 };
            for (int y = 10; y < 29; y += 6)
                block (1, (float) y, 45, .5f, rim.withAlpha (.36f));
            for (int x = 8; x < 46; x += 10)
                block ((float) x, 5, .5f, 24, rim.withAlpha (.24f));
            if (finish == Finish::pixel || finish == Finish::terminal)
            {
                for (int i = 0; i < 44; i += 2)
                {
                    const int h = juce::jmax (height[i], height[i + 1]);
                    for (int y = 0; y < h; y += 2)
                        block (1.f + (float) i, 27.5f - (float) y, 1.5f, 1.5f,
                               shadow.interpolatedWith (signal, .27f + (float) y * .039f));
                    if (h > 4) block (1.f + (float) i, 27.f - (float) h, 1.5f, .5f, signal);
                }
                return;
            }
            juce::Path trace;
            trace.startNewSubPath (1.f, 29.f);
            for (int i = 1; i < 45; ++i)
                trace.lineTo (1.f + (float) i, 29.f - (float) height[i]);
            auto fill = trace;
            fill.lineTo (45.f, 29.f);
            fill.closeSubPath();
            g.setGradientFill (juce::ColourGradient (signal, 1, 10, shadow.withAlpha (.48f), 1, 29, false));
            g.fillPath (fill);
            if (finish == Finish::neon || finish == Finish::glass)
            {
                g.setColour (signal.withAlpha (.28f));
                g.strokePath (trace, juce::PathStrokeType (2.f));
            }
            g.setColour (well.getBrightness() > .65f ? shadow : signal);
            g.strokePath (trace, juce::PathStrokeType (.8f, juce::PathStrokeType::curved));
        }

        void waterfall() const
        {
            // Vertical onset lines and stepped partials in the lower octaves.
            constexpr int steps[] { 0, 1, 0, 2, 2, 0, 1, 0, 0, 2, 1 };
            for (int i = 0; i < 11; ++i)
            {
                const float x = 47.5f + 3.f * (float) i;
                const auto base = shadow.interpolatedWith (signal, .22f + (float) (i % 3) * .14f);
                g.setGradientFill (juce::ColourGradient (signal.withAlpha (.76f), x, 5,
                                                          base.withAlpha (.62f), x, 29, false));
                g.fillRect (x, 4.5f, 3.f, 25.f);
                block (x, 5, .5f, 19, signal.withAlpha (.69f));
                for (int j = 0; j < 7; ++j)
                {
                    const float y = 26.f - (float) (steps[i] + j * 2);
                    block (x, y, 3.f, j < 2 ? 1.f : .5f, signal.withAlpha (.87f - .07f * (float) j));
                    block (x, y + 1.f, 3.f, .5f, shadow.withAlpha (.75f));
                }
            }
        }

        void levels() const
        {
            constexpr int lit[] { 17, 16, 14, 17, 15 };
            for (int i = 0; i < 5; ++i)
            {
                const float x = 82.f + (float) i * 4.f;
                for (int n = 0; n < 20; ++n)
                {
                    const auto c = n < lit[i] ? shadow.interpolatedWith (signal, (float) n / 17.f)
                                              : rim.withAlpha (.24f);
                    block (x, 54.5f - (float) n * 2.5f, 3.f, 2.f, c);
                }
                block (x, 54.f - (float) lit[i] * 2.5f, 3.f, 1.f, peak);
            }
        }

        void history() const
        {
            for (int i = 0; i < 158; ++i)
            {
                const float x = 1.f + .5f * (float) i;
                const float h = .6f + .12f * (float) ((i * 19 + i * i * 3) % 11)
                                      + .08f * (float) (11 - i % 12);
                block (x, 37.f - h, .5f, 2.f * h, signal.interpolatedWith (shadow, .36f));
            }
            block (1, 37, 79, .5f, signal);
        }

        void instruments() const
        {
            const auto ink = well.getBrightness() > .65f ? shadow : signal;
            const auto grid = rim.interpolatedWith (ink, .3f).withAlpha (.68f);
            // VU arc, stacked traces and a stereo phase display.
            g.setColour (grid);
            juce::Path dial;
            dial.addArc (2, 45, 22, 23, -1.18f, 1.18f, true);
            g.strokePath (dial, juce::PathStrokeType (.8f));
            for (int i = -4; i <= 4; ++i)
            {
                const float t = (float) i * .27f;
                block (12.5f + 10.f * std::sin (t), 56.f - 10.f * std::cos (t), .75f, 1, ink);
            }
            g.setColour (peak);
            g.drawLine (13, 56, 18, 47, .9f);
            g.setColour (grid);
            g.drawLine (55, 50, 79, 50, .5f);
            g.drawLine (67, 44, 67, 57, .5f);
            g.drawEllipse (59, 44, 16, 12, .5f);
            juce::Path scope, phase;
            for (int i = 0; i <= 52; ++i)
            {
                const float t = (float) i * .12f;
                const float x = 28.f + .45f * (float) i;
                const float y = 50.f - 3.1f * std::sin (t * 2.f) - .92f * std::sin (t * 6.f);
                const float l = 67.f + 5.2f * std::sin (t) + 1.1f * std::sin (t * 5.f);
                const float r = 50.f - 4.2f * std::sin (t + .45f);
                if (i == 0) { scope.startNewSubPath (x, y); phase.startNewSubPath (l, r); }
                else        { scope.lineTo (x, y);           phase.lineTo (l, r); }
            }
            g.setColour (ink);
            g.strokePath (scope, juce::PathStrokeType (.8f));
            g.strokePath (phase, juce::PathStrokeType (.85f));
        }

        void paint() const
        {
            g.fillAll (well);
            spectrum();
            waterfall();
            levels();
            history();
            instruments();
            caption (0, 0, 47, 4);
            caption (47, 0, 34, 4);
            caption (81, 0, 21, 4);
            caption (0, 30, 81, 3);
            for (int i = 0; i < 3; ++i)
                caption (27.f * (float) i, 40, 27, 2.5f);
            g.setColour (rim);
            g.drawRect (0.f, 0.f, 102.f, 58.f, .5f);
            block (46.5f, 0, 1, 30, rim);
            block (80.5f, 0, 1, 58, rim);
            block (26.5f, 40, 1, 18, rim);
            block (53.5f, 40, 1, 18, rim);
            if (finish == Finish::terminal)
                for (int y = 1; y < 58; y += 2)
                    block (0, (float) y, 102, .5f, well.withAlpha (.44f));
        }
    };

    // The 2x software tiles are immutable and generated only on first use.
    // Later strip repaints require a single scaled blit per visible button.
    template <Finish finish>
    inline const juce::Image& tile()
    {
        static const auto image = []
        {
            juce::Image buffer (juce::Image::RGB, 204, 116, false, juce::SoftwareImageType {});
            juce::Graphics g (buffer);
            g.addTransform (juce::AffineTransform::scale (2.f));
            const auto& c = colours[static_cast<int> (finish)];
            Board { g, finish, rgb (c.well), rgb (c.rim), rgb (c.titleA), rgb (c.titleB),
                    rgb (c.shadow), rgb (c.signal), rgb (c.peak) }.paint();
            return buffer;
        }();
        return image;
    }

    inline const juce::Image& resolve (PinkXP::SkinId skin, int variant)
    {
        using S = PinkXP::SkinId;
        switch (skin)
        {
            case S::pinkXP: return variant == 1 ? tile<Finish::luna>() : tile<Finish::classic>();
            case S::chrome: return variant == 1 ? tile<Finish::mercury>() : tile<Finish::silver>();
            case S::modern:
            case S::fluent: return tile<Finish::paper>();
            case S::glass:  return tile<Finish::glass>();
            case S::neon:   return tile<Finish::neon>();
            case S::crt:    return tile<Finish::terminal>();
            default:        return tile<Finish::pixel>();
        }
    }
}

namespace y2k::ui
{
    inline void drawStyleThumbnail (juce::Graphics& g, juce::Rectangle<int> rect,
                                    PinkXP::SkinId skin, int variant)
    {
        if (rect.isEmpty() || ! g.clipRegionIntersects (rect)) return;
        juce::Graphics::ScopedSaveState state (g);
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        g.drawImage (styleThumbnailDetail::resolve (skin, variant), rect.toFloat(),
                     juce::RectanglePlacement::stretchToFit);
    }
}
