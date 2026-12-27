// Private vector drawing for the four recorder faces. The display works in
// local design coordinates. Hit testing and transport layout stay in the panel.
#include "source/ui/Millennium.h"

namespace
{
namespace recface
{
    using namespace juce;
    using Box = juce::Rectangle<int>;
    using Pt = juce::Point<float>;
    using Ink = juce::Colour;

    Ink hex (unsigned n)
    {
        return Ink (n | 0xff000000u);
    }

    const auto black = hex (0), white = hex (0xffffff);

    // Recorder faces may be dark on a light desktop, or vice versa.
    // Match the selected ink against the actual LCD / tape / VU surface.
    Ink accentInk (const ModulePanel& owner, Ink original, Ink surface, float t, float contrast = 4.5f)
    {
        const auto sampled = owner.moduleAccent (original, t);
        return sampled == original ? original : PinkXP::Craft::readableAccentOn (sampled, surface, contrast);
    }

    void rect (Graphics& g, Box r, Ink c)
    {
        g.setColour (c);
        g.fillRect (r);
    }

    void label (Graphics& g, Box r, const String& text, Font font, Ink c, int align, float track = 0,
                bool heavy = false)
    {
        if (r.isEmpty ()) return;
        g.setFont (font.withExtraKerningFactor (track));
        g.setColour (c);
        g.drawFittedText (text, r, align, 1, .65f);
        if (heavy)
        {
            Graphics::ScopedSaveState ss (g);
            g.addTransform (AffineTransform::translation (.40f, 0.f));
            g.drawFittedText (text, r, align, 1, .65f);
        }
    }

    constexpr auto mid = Justification::centred, left = Justification::centredLeft,
                   right = Justification::centredRight;

    Ink mix (Ink a, Ink b, float t)
    {
        return a.interpolatedWith (b, t);
    }

    void roundBox (Graphics& g, Box r, float radius, Ink col)
    {
        if (PinkXP::Millennium::enabled()) return rect (g, r, col);
        g.setColour (col);
        g.fillRoundedRectangle (r.toFloat (), radius);
    }

    void gradBox (Graphics& g, Box r, float radius, Ink a, Ink b)
    {
        if (PinkXP::Millennium::enabled())
        {
            rect (g, r, b);
            if (r.getHeight() > 2) rect (g, r.withHeight (1), a);
            return;
        }
        g.setGradientFill (ColourGradient::vertical (a, float (r.getY ()), b, float (r.getBottom ())));
        g.fillRoundedRectangle (r.toFloat (), radius);
    }

    void circle (Graphics& g, float x, float y, float rad, Ink col)
    {
        g.setColour (col);
        g.fillEllipse (x - rad, y - rad, 2 * rad, 2 * rad);
    }

    void rim (Graphics& g, float x, float y, float rad, Ink col, float thickness = 1)
    {
        g.setColour (col);
        g.drawEllipse (x - rad, y - rad, rad * 2, rad * 2, thickness);
    }

    void line (Graphics& g, float x1, float y1, float x2, float y2, Ink col, float t = 1)
    {
        g.setColour (col);
        g.drawLine (x1, y1, x2, y2, t);
    }

    void panel (Graphics& g, Box r, Ink bg, Ink top, Ink edgeCol, const ModulePanel& owner)
    {
        const auto skin = PinkXP::getCurrentSkin ();
        if (PinkXP::isMillenniumSkin (skin))
            return PinkXP::Millennium::drawKey (g, r, bg, PinkXP::Millennium::Relief::recessed);
        if (skin == PinkXP::SkinId::crt || PinkXP::usesPixelBevel (skin))
        {
            rect (g, r, skin == PinkXP::SkinId::crt ? owner.moduleAccent (PinkXP::sel) : mix (edgeCol, black, .63f));
            rect (g, r.reduced (1), black);
            gradBox (g, r.reduced (2), 0.f, top, bg);
            return;
        }
        const bool bright = bg.getPerceivedBrightness () > .48f;
        gradBox (g, r, 5.f, mix (edgeCol, black, .48f), mix (edgeCol, white, .48f));
        roundBox (g, r.reduced (1), 4.f, mix (bg, black, bright ? .65f : .45f));
        gradBox (g, r.reduced (3), 2.8f, top, bg);
        line (g, float (r.getX () + 5), float (r.getY () + 3), float (r.getRight () - 5), float (r.getY () + 3),
              black.withAlpha (.25f));
    }

    void micro (Graphics& g, Box r, const String& t, float h, Ink c, int align = mid, float spacing = .03f)
    {
        label (g, r, t, PinkXP::Paper::numberFont (12.f).withHeight (h), c, align, spacing, true);
    }

    void timecode (Graphics& g, Box r, String digits, Ink ink)
    {
        if (r.isEmpty ()) return;
        // Seven-segment display with actual cut corners and engraved unlit segments.
        const int table[] = {0x3f, 6, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 7, 0x7f, 0x6f};
        const float u = jmin (r.getWidth () / 108.f, r.getHeight () / 24.f);
        Graphics::ScopedSaveState ss (g);
        g.addTransform (AffineTransform::scale (u).translated (float (r.getCentreX ()) - 54 * u,
                                                               float (r.getCentreY ()) - 12 * u));
        static const Path segPath = []
        {
            Path p;
            p.startNewSubPath (-5.12f, 0);
            p.lineTo (-3.85f, -1.29f);
            p.lineTo (3.85f, -1.29f);
            p.lineTo (5.12f, 0);
            p.lineTo (3.85f, 1.29f);
            p.lineTo (-3.85f, 1.29f);
            p.closeSubPath ();
            return p;
        }();
        float x = .25f;
        for (auto c : digits)
        {
            if (c == ':')
            {
                circle (g, x + 2.f, 7, 1.55f, ink);
                circle (g, x + 2.f, 17, 1.55f, ink);
                x += 7;
                continue;
            }
            int mask = table[c - '0'];
            auto bar = [&] (float bx, float by, int index, bool rotate)
            {
                g.setColour ((mask & (1 << index)) != 0 ? ink : ink.withAlpha (.065f));
                g.fillPath (segPath, AffineTransform::rotation (rotate ? 1.57079633f : 0.f).translated (x + bx, by));
            };
            bar (6.65f, 1.3f, 0, false);
            bar (12.f, 6.65f, 1, true);
            bar (12.f, 17.35f, 2, true);
            bar (6.65f, 22.7f, 3, false);
            bar (1.3f, 17.35f, 4, true);
            bar (1.3f, 6.65f, 5, true);
            bar (6.65f, 12, 6, false);
            x += 16;
        }
    }

    void key (Graphics& g, Box box, bool recording, float pressure, bool hover, const ModulePanel& owner)
    {
        float x = box.getCentreX (), y = box.getCentreY ();
        int size = jmin (box.getWidth (), box.getHeight ());
        if (PinkXP::Millennium::enabled ())
        {
            // Keep the safety-red record/stop lens and its pressure response.
            // Only the mounting plate and the rollover follow the enclosure.
            const auto plate = hover ? mix (PinkXP::btnFace, owner.moduleAccent (PinkXP::sel), .29f) : PinkXP::btnFace;
            PinkXP::Millennium::drawKey (g, box, plate, pressure > .5f ? PinkXP::Millennium::Relief::pressed
                                                                      : PinkXP::Millennium::Relief::raised);
            const int lens = jmax (2, roundToInt (.80f * size));
            return PinkXP::Liquid::drawRecordKey (g, box.withSizeKeepingCentre (lens, lens), recording, pressure);
        }
        float r = size * .48f;
        auto ink = mix (PinkXP::content, PinkXP::ink, .25f);
        auto metal = ColourGradient::vertical (mix (ink, black, .49f), y - r, mix (ink, white, .72f), y + r);
        metal.addColour (.22, mix (ink, white, .11f));
        metal.addColour (.79, mix (ink, black, .38f));
        g.setGradientFill (metal);
        g.fillEllipse (x - r, y - r, r * 2, r * 2);
        circle (g, x, y, r - 1.35f, mix (PinkXP::content, black, .47f));
        if (hover) rim (g, x, y, r - 1.f, owner.moduleAccent (PinkXP::chartAnchor).withAlpha (.75f), 1.3f);
        int d = jmax (2, int (std::round (.77f * size)));
        PinkXP::Liquid::drawRecordKey (g, Box (d, d).withCentre (box.getCentre ()), recording, pressure);
    }

    constexpr int windowSeconds = int (AudioRecorder::maxHistorySeconds);

    int markerX (Box track, double seconds)
    {
        return track.getRight () - roundToInt (track.getWidth () * seconds / windowSeconds);
    }

    String lengthText (double seconds)
    {
        return String (roundToInt (seconds)) + "s";
    }

    struct DigitalLayout
    {
        explicit DigitalLayout (Box face)
        {
            const auto inner = face.reduced (5);
            channelHeight = jlimit (5, 32, (inner.getHeight () - 32) / 2);
            top = inner.getCentreY () - (channelHeight * 2 + 32) / 2;
            track = {inner.getX () + 20, top + channelHeight * 2 + 20, inner.getWidth () - 60, 12};
        }
        int channelHeight, top;
        Box track;
    };

    struct TapeLayout
    {
        explicit TapeLayout (Box face)
        {
            auto b = face.reduced (9, 6);
            int w = jmin (b.getWidth () - 65, int (b.getHeight () * 2.20f));
            int h = jmin (b.getHeight () - 9, int (w * .35f));
            window = Box (w, h).withCentre ({b.getCentreX (), b.getCentreY () + 2});
            counter = Box (29, 18).withCentre ({(window.getRight () + b.getRight () - 2) / 2, window.getCentreY ()});
        }
        Box window, counter;
    };

    // Knurled time wheel in the shared lower bezel, clear of both needles.
    void thumbwheel (Graphics& g, Box seat, double seconds, bool hot, const ModulePanel& owner)
    {
        using namespace PinkXP;
        auto edge = mix (content, black, .66f);
        auto drum = mix (content, black, .87f);
        auto ink = hot ? Craft::readableAccentOn (chartAnchor, drum, 5.f) : mix (white, chartAnchor, .23f);
        if (getCurrentSkin () == SkinId::crt) ink = sel;
        ink = accentInk (owner, ink, drum, hot ? .93f : .71f, 5.f);
        const float radius = usesPixelBevel (getCurrentSkin ()) || getCurrentSkin () == SkinId::crt ? 0.f : 3.f;
        gradBox (g, seat, radius, hot ? ink : mix (content, white, .25f), edge);
        auto inner = seat.reduced (1);
        gradBox (g, inner, radius, black, mix (drum, white, .13f));
        for (int side : {-1, 1})
        {
            const int cx = seat.getCentreX () + side * 23;
            for (int i = -1; i <= 1; ++i)
            {
                const int x = cx + 3 * i;
                rect (g, {x, seat.getY () + 4, 1, seat.getHeight () - 8}, ink.withAlpha (hot ? .81f : .46f));
            }
        }
        auto dial = seat.reduced (16, 2);
        roundBox (g, dial, 1.5f, drum);
        micro (g, dial, lengthText (seconds), 13, ink);
    }

    inline int digitalSegmentCount (float gain) noexcept
    {
        const float levels[] = {-60, -42, -30, -18, -12, -6, -3, 0};
        const float segments[] = {0, 8, 16, 24, 28, 32, 36, 40};
        const float db = Decibels::gainToDecibels (gain);
        float cells = 0;
        for (int k = 1; k < 8 && db > levels[k - 1]; ++k)
            cells = jmap (jmin (db, levels[k]), levels[k - 1], levels[k], segments[k - 1], segments[k]);
        return int (std::ceil (cells));
    }

    inline float needlePositionForPower (float power) noexcept
    {
        const float ticks[] = {.0f, .14f, .29f, .455f, .59f, .74f, .87f, 1.f};
        const float marks[] = {-20, -10, -7, -5, -3, 0, 2, 3};
        const float db = Decibels::gainToDecibels (std::sqrt (jmax (0.f, power))) + 18.f;
        float position = 0;
        for (int i = 1; i < 8 && db > marks[i - 1]; ++i)
            position = jmap (jmin (db, marks[i]), marks[i - 1], marks[i], ticks[i - 1], ticks[i]);
        return position;
    }

    void digital (Graphics& g, Box r, const RecorderMonitor& data, bool live, double seconds, bool hot,
                  const ModulePanel& owner)
    {
        using namespace PinkXP;
        const bool pale = content.getPerceivedBrightness () > .47f;
        const bool luna = pale && getCurrentSkin () == SkinId::pinkXP;
        Ink bg = luna ? mix (hex (0xb4c6ad), chartAnchor, .07f)
                      : mix (content, pale ? hex (0x97b1b0) : black, pale ? .38f : .4f);
        const auto dark = luna ? hex (0x202e25) : mix (content, black, .84f);
        const auto original = pale ? dark : mix (chartAnchor, white, .36f);
        const auto fg = accentInk (owner, original, bg, .74f);
        panel (g, r, bg, mix (bg, black, pale ? .24f : .25f), face, owner);
        auto inner = r.reduced (5);
        int x = inner.getX () + 20, y = inner.getY (), w = inner.getWidth () - 60, h = inner.getHeight ();
        for (int a = 0; a < h; a += 2)
            rect (g, inner.withY (y + a).withHeight (1), fg.withAlpha (.037f));
        const DigitalLayout layout (r);
        const int hh = layout.channelHeight;
        auto phase = [&] (int n) { return x + int (std::round (n * w / 40.)); };
        const int marks[] = {0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40};
        const char* names[] = {"-60", "", "-42", "", "-30", "", "-18", "-12", "-6", "-3", "0"};
        const int y0 = layout.top;
        for (int n = 0; n < 11; n++)
        {
            int q = phase (marks[n]);
            if (w >= 177 || n % 2 == 0) micro (g, {q - 11, y0, 22, 11}, names[n], 10.2f, fg);
            rect (g, {q, y0 + 11, 1, 3}, fg.withAlpha (.72f));
            if (n < 10) rect (g, {phase (marks[n] + 2), y0 + 12, 1, 2}, fg.withAlpha (.52f));
        }
        micro (g, {inner.getRight () - 35, y0 - 1, 35, 13}, "dBFS", 10, fg);
        std::array<Ink,40> leds;
        for (int j = 0; j < 40; ++j)
            leds[(size_t)j] = j >= 36 && !luna ? mix (original, hex (0xff5f53), .85f)
                                               : accentInk (owner, original, bg, .32f + .016f*j, 2.55f);
        for (int i = 0; i < 2; ++i)
        {
            const auto& ch = data.channels[(size_t)i];
            const float peak = live ? ch.peak : 0.f;
            int on = digitalSegmentCount (peak), pk = live ? digitalSegmentCount (ch.held) - 1 : -1, sy = y0 + 16 + i * (hh + 3);
            const auto value = peak < .001f ? String ("--") : String (Decibels::gainToDecibels (peak), 1);
            micro (g, {inner.getX (), sy, 16, hh}, i ? "R" : "L", 15, fg);
            micro (g, {inner.getRight () - 35, sy, 34, hh}, value, 14,
                   peak >= 1.f ? mix (original, hex (0xff412d), .86f) : fg);
            for (int j = 0; j < 40; j++)
            {
                const auto c = leds[(size_t)j];
                rect (g, {phase (j), sy, jmax (1, phase (j + 1) - phase (j) - 1), hh},
                      j < on || j == pk ? c : c.withAlpha (.12f));
            }
        }
        const auto track = layout.track;
        const auto ink = hot ? Craft::readableAccentOn (owner.moduleAccent (chartAnchor, .9f), bg, 4.5f) : fg;
        const int pos = markerX (track, seconds), baseY = track.getCentreY ();
        rect (g, {x, baseY, w, 1}, fg.withAlpha (.38f));
        rect (g, {pos, baseY - 1, track.getRight () - pos, 2}, ink.withAlpha (.86f));
        for (int k = 0; k <= 12; ++k)
            rect (g, {x + roundToInt (k * w / 12.), baseY + 2, 1, k % 3 ? 1 : 3}, fg.withAlpha (.6f));
        for (int offset : {4, 9})
        {
            const float sx = float (inner.getX () + offset);
            Path p;
            p.addTriangle (sx, float (baseY), sx + 4, baseY - 3.f, sx + 4, baseY + 3.f);
            g.setColour (ink);
            g.fillPath (p);
        }
        rect (g, {pos - 2, baseY - 4, 5, 8}, ink);
        micro (g, {inner.getRight () - 35, baseY - 6, 34, 12}, lengthText (seconds), 12, ink);
    }

    void cassette (Graphics& g, Box r, double seconds, double requested, bool hot, const ModulePanel& owner)
    {
        using namespace PinkXP;
        const auto skin = getCurrentSkin ();
        const bool crt = skin == SkinId::crt, neon = skin == SkinId::neon;
        const bool darkStock = crt || neon;
        const auto dark = mix (hex (0x101217), content, .16f);
        const auto primary = owner.moduleAccent (chartAnchor, .7f);
        const auto edge = owner.moduleAccent (sel, .86f);
        const auto secondary = owner.moduleAccent (accent2, .42f);
        const auto silver = crt ? mix (edge, white, .2f) : neon ? mix (secondary, white, .65f) : hex (0xf1ebda);
        const auto slate = mix (hex (0x555660), primary, .4f);
        auto hi = mix (primary, silver, .48f);
        auto shell = darkStock ? mix (content, primary, .24f) : mix (content, hex (0x22222b), .65f);
        const auto stock = darkStock ? mix (content, black, .40f) : mix (white, hi, .20f);
        const auto bk = Craft::readableAccentOn (crt ? edge : neon ? secondary : hex (0x07080b), stock, 4.5f);
        gradBox (g, r, 6.f, darkStock ? edge : slate, black);
        roundBox (g, r.reduced (1), 5.f, black);
        gradBox (g, r.reduced (2), 4.5f, mix (shell, white, .13f), shell);
        auto b = r.reduced (9, 6);
        int y = b.getY (), x = b.getX (), w = b.getWidth (), h = b.getHeight (), cy = b.getCentreY () + 2;
        roundBox (g, b, 3.f, hex (0x111216));
        roundBox (g, b.reduced (1), 2.f, stock);
        auto card = b.reduced (2);
        int end = card.getRight ();
        rect (g, {x + 2, cy - h / 4 + 2, w - 4, h / 2}, dark);
        int bandH = jmax (3, h / 13);
        std::array<Ink, 4> stripes{hex (0xffaf32), hex (0xfa5b23), hex (0xd7303f), hex (0x6d3b61)};
        if (crt || usesPixelBevel (skin))
            stripes = {mix (sel, white, .25f), sel, mix (sel, black, .32f), mix (sel, black, .58f)};
        else if (neon || skin == SkinId::glass)
            stripes = {sel, mix (sel, chartAnchor, .62f), chartAnchor, accent2};
        else if (skin == SkinId::modern)
            stripes = {Paper::accent (), Paper::accent (), Paper::textColour (), Paper::textColour ()};
        else if (content.getPerceivedBrightness () > .5f)
            stripes = {hi, chartAnchor, sel, mix (sel, black, .55f)};
        for (int i = 0; i < 4; i++)
        {
            rect (g, {x + 2, cy - 2 * bandH + i * bandH, w - 4, bandH},
                  owner.moduleAccent (stripes[(size_t)i], .91f - .21f*i));
        }
        rect (g, {x + 2, cy - 2 * bandH, w - 4, bandH * 4}, black.withAlpha (.18f));
        const TapeLayout layout (r);
        const auto window = layout.window;
        const int width = window.getWidth (), height = window.getHeight ();
        for (int i = 0; i < 4; i++)
        {
            float sx = float (i % 2 ? r.getX () + 5 : r.getRight () - 5),
                  sy = float (i < 2 ? r.getY () + 5 : r.getBottom () - 5);
            circle (g, sx, sy, 2.25f, black);
            circle (g, sx, sy, 1.6f, hex (0x959294));
            line (g, sx - 1.f, sy - 1.f, sx + 1.f, sy + 1.f, dark, .7f);
        }
        micro (g, {x + 8, y + 1, 46, 14}, "STEREO", 11, bk, left, .08f);
        micro (g, {end - 50, y + 1, 44, 14}, "TYPE I", 11, bk, right, .09f);
        micro (g, {x + 8, b.getBottom () - 14, 46, 13}, "Y2K", 13, bk, left, .12f);
        micro (g, {end - 54, b.getBottom () - 14, 48, 13}, "NORMAL", 10, bk, right, .02f);
        const auto patch = [&] (int cx, const String& code)
        {
            roundBox (g, {cx - 12, cy - 9, 24, 18}, 1.5f, dark.withAlpha (.87f));
            micro (g, {cx - 12, cy - 9, 24, 18}, code, 16, silver);
        };
        patch ((x + window.getX ()) / 2, "A");
        const auto led = hot ? Craft::readableAccentOn (owner.moduleAccent (chartAnchor, .9f), dark, 5.f)
                             : accentInk (owner, silver, dark, .78f);
        roundBox (g, layout.counter, 1.5f, dark.withAlpha (.92f));
        micro (g, layout.counter, lengthText (requested), 13, led);
        if (hot)
        {
            g.setColour (led);
            g.drawRoundedRectangle (layout.counter.toFloat ().reduced (.5f), 1.5f, 1.f);
        }
        int cap = height / 2;
        roundBox (g, window, cap * .83f, dark);
        roundBox (g, window.reduced (2), cap * .78f, slate);
        gradBox (g, window.reduced (3), cap * .75f, black, hex (0x24242b));
        const float progress = jlimit (0.f, 1.f, float (seconds / AudioRecorder::maxTakeSeconds));
        auto slot = window.reduced (int (.31f * width), int (.32f * height));
        roundBox (g, slot, 2, hex (0x0a0b0e));
        gradBox (g, slot.reduced (1), 1, hex (0x858187), hex (0xb8b7b0));
        {
            Graphics::ScopedSaveState ss (g);
            g.reduceClipRegion (slot.reduced (1));
            circle (g, slot.getX () - 6.f, (float)cy, float (slot.getWidth ()) * (.54f - .26f * progress),
                    hex (0x452920));
            circle (g, slot.getRight () + 5.f, (float)cy, float (slot.getWidth ()) * (.28f + .26f * progress),
                    hex (0x352520));
            line (g, float (slot.getX ()), cy + 1.f, float (slot.getRight ()), cy + 1.f, bk.withAlpha (.44f), .55f);
        }
        for (int i = 0; i < 11; i++)
            rect (g, {slot.getX () + 1 + i * (slot.getWidth () - 3) / 10, slot.getY () - 6, 1, i % 5 ? 3 : 5},
                  silver.withAlpha (.68f));
        const int mark = markerX (slot.reduced (1, 0), requested);
        rect (g, {mark, slot.getY () - 7, 2, 6}, led);
        for (int i = 0; i < 2; i++)
        {
            float cx = float (i ? window.getRight () - cap - 3 : window.getX () + cap + 3);
            float radius = cap * .71f;
            circle (g, cx, (float)cy, radius + 2, black);
            rim (g, cx, (float)cy, radius + 2, hot ? led : hi.withAlpha (.43f), hot ? 1.7f : 1.f);
            circle (g, cx, (float)cy, radius, hex (0x968e86));
            circle (g, cx, (float)cy, radius - 1, silver);
            rim (g, cx, (float)cy, radius * .8f, hex (0xc5bfb8), .8f);
            circle (g, cx, (float)cy, radius * .68f, dark);
            for (int k = 0; k < 6; k++)
            {
                // Both reels wind forward. Their rates change as tape transfers.
                float turns = float (std::fmod (seconds * (i ? .46 - .09 * progress : .28 + .09 * progress), 1.0));
                // Offset the teeth as the user winds the lookback. The
                // take time still drives the independent playback motion.
                turns += float (requested - 10.) / 45.f;
                float a =
                    k * MathConstants<float>::pi / 3.f + (i ? .375f : .78f) + turns * MathConstants<float>::twoPi;
                auto point = [&] (float d)
                { return Pt (cx + std::sin (a) * d * radius, cy + std::cos (a) * d * radius); };
                auto io = point (.83f), ii = point (.47f), s = point (.885f);
                line (g, io.x, io.y, ii.x, ii.y, silver, radius * .206f);
                circle (g, s.x, s.y, radius * .065f, slate);
            }
        }
        line (g, float (window.getX () + cap), float (window.getY () + 3), float (window.getRight () - cap),
              float (window.getY () + 3), white.withAlpha (.4f), .8f);
    }

    void needle (Graphics& g, Box r, bool leftChannel, float power, const ModulePanel& owner)
    {
        using namespace PinkXP;
        const auto skin = getCurrentSkin ();
        const bool glass = skin == SkinId::glass, crt = skin == SkinId::crt, neon = skin == SkinId::neon;
        const auto tint = owner.moduleAccent (chartAnchor, leftChannel ? .54f : .74f);
        const auto field = glass ? hex (0xfff0cd) : mix (content, tint, crt ? .025f : .085f);
        const auto edge = glass ? mix (hex (0xd9ad6e), tint, .12f) : mix (field, black, .18f);
        const auto original = glass ? hex (0x171718)
                                    : Craft::readableAccentOn (neon ? accent2 : crt ? sel : chartAnchor, field, 4.5f);
        const auto body = accentInk (owner, original, field, leftChannel ? .47f : .81f);
        const auto print = glass ? hex (0x3f3228) : crt ? body : mix (readableInkOn (field), body, .25f);
        const auto hot = glass ? hex (0xb13316)
                               : Craft::readableAccentOn (crt    ? mix (sel, white, .67f)
                                                          : neon ? sel
                                                                 : hex (0xe63020),
                                                          field, 3.7f);
        panel (g, r, field, edge, face, owner);
        Graphics::ScopedSaveState state (g);
        auto ir = r.reduced (3);
        g.reduceClipRegion (ir);
        ColourGradient sun (field, float (ir.getCentreX ()), float (ir.getCentreY ()), edge, float (ir.getX () - 9),
                            float (ir.getY () - 5), true);
        sun.addColour (.77, glass ? hex (0xf5d79e) : mix (field, edge, .34f));
        g.setGradientFill (sun);
        g.fillRect (ir);
        if (crt)
            for (int y = ir.getY (); y < ir.getBottom (); y += 3)
                rect (g, ir.withY (y).withHeight (1), body.withAlpha (.06f));
        float cx = float (ir.getCentreX ()), cy = float (ir.getBottom () + 2);
        const float R = jmin (ir.getWidth () * .49f, ir.getHeight () * .75f);
        auto pos = [&] (float t, float rad)
        {
            auto a = (t - .5f) * 1.87f;
            return Pt (cx + rad * std::sin (a), cy - rad * std::cos (a));
        };
        auto arc = [&] (float i, float j, float rad, Ink c, float width)
        {
            Path p;
            p.startNewSubPath (pos (i, rad));
            for (int n = 1; n <= 44; n++)
                p.lineTo (pos (i + (j - i) * n / 44.f, rad));
            g.setColour (c);
            g.strokePath (p, PathStrokeType (width));
        };
        arc (0, .74f, R - 5, print, 1.f);
        arc (.74f, 1, R - 5, hot, 3.6f);
        const float ticks[] = {.0f, .14f, .29f, .455f, .59f, .74f, .87f, 1.f};
        const char* nums[] = {"-20", "-10", "-7", "-5", "-3", "0", "+2", "+3"};
        for (int i = 0; i < 8; i++)
        {
            auto t = ticks[i];
            auto c = t >= .74f ? hot : print;
            auto tx = pos (t, R + 7.6f);
            micro (g, Box (21, 12).withCentre (tx.roundToInt ()), nums[i], 10.4f, c);
            auto a = pos (t, R + 1), b = pos (t, R - 5);
            line (g, a.x, a.y, b.x, b.y, c, 1.08f);
            if (i < 7)
                for (int j = 1; j < 4; j++)
                {
                    auto t2 = t + (ticks[i + 1] - t) * j / 4.f;
                    auto q = pos (t2, R - 1.6f), u = pos (t2, R - 5);
                    line (g, q.x, q.y, u.x, u.y, c, .7f);
                }
        }
        micro (g, {ir.getX (), int (cy - R * .65f), ir.getWidth (), 14}, "VU", 14, print, mid, .1f);
        micro (g, {leftChannel ? ir.getX () + 7 : ir.getRight () - 23, ir.getBottom () - 15, 16, 13},
               leftChannel ? "L" : "R", 12, print);
        // A 0 VU indication is calibrated to -18 dBFS RMS.
        const float position = needlePositionForPower (power);
        const Pt pt = pos (position, R + 3.f);
        line (g, cx + 2, cy + 1, pt.x + 2, pt.y + 1, print.withAlpha (.24f), 1.3f);
        line (g, cx, cy, pt.x, pt.y, body, 1.2f);
        circle (g, cx, cy, 10.f, body);
        rim (g, cx, cy, 8.1f, hex (0x675a4c), 1.f);
        line (g, float (ir.getX ()), float (ir.getY () + 1), float (ir.getRight ()), float (ir.getY () + 1),
              print.withAlpha (.26f), 2.f);
    }

    // Completed bins stay together across frames. Translate the contour by
    // the fractional column, then fill it once per colour. A stack of separate
    // 1 px rectangles leaves seams at fractional UI / screen scales.
    void envelope (Graphics& g, Box plot, const RecorderMonitor& data, int split, Ink old, Ink selected)
    {
        if (data.frames == 0 || plot.isEmpty () || data.isHistoryAllZero ()) return;
        const auto grid = data.timeline (plot.getWidth ());
        const float spacing = float (plot.getWidth ()) / grid.columns;
        const float rightX = float (plot.getRight ());
        const float midY = float (plot.getCentreY ());
        const float gain = (plot.getHeight () - 2) * .5f;
        const int oldest = jmin (grid.columns, int (std::ceil (grid.columns * data.availableSeconds () / windowSeconds)));
        auto x = [&] (int age) { return rightX - (age + grid.fraction - .5f) * spacing; };
        Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (plot);

        std::array<RecorderMonitor::Extent, RecorderMonitor::capacity + 1> values;
        for (int k = 0; k <= oldest; ++k)
            values[(size_t) k] = grid.column (data, k);
        auto y = [&] (int k, bool top)
        {
            const auto sample = [&] (int i)
            {
                const auto& v = values[(size_t) jlimit (0, oldest, i)];
                return jmin (1.f, top ? v.high : -v.low);
            };
            // Blend neighbouring shoulders without losing the original peak.
            const float v = jmax (sample (k), .25f * (sample (k - 1) + 2.f * sample (k) + sample (k + 1)));
            return midY + (top ? -gain : gain) * v;
        };
        Path shape;
        shape.preallocateSpace ((oldest + 4) * 6 + 1);
        shape.startNewSubPath (rightX + spacing, y (0, true));
        for (int k = 0; k <= oldest; ++k)
            shape.lineTo (x (k), y (k, true));
        for (int k = oldest; k >= 0; --k)
            shape.lineTo (x (k), y (k, false));
        shape.lineTo (rightX + spacing, y (0, false));
        shape.closeSubPath ();

        const auto fill = [&] (Box area, Ink ink)
        {
            Graphics::ScopedSaveState save (g);
            if (g.reduceClipRegion (area))
            {
                g.setColour (ink);
                g.fillPath (shape);
            }
        };
        fill (plot.withRight (split), old);
        fill (plot.withLeft (split), selected);

        // Saturated peaks must not paint over the overload ticks.
        for (int k = 0; k <= oldest; ++k)
        {
            const auto v = values[(size_t) k];
            if (v.high >= 1.f || v.low <= -1.f)
            {
                g.setColour (hex (0xff625b));
                g.fillRect (x (k) - spacing * .5f, float (plot.getY ()), jmax (1.5f, spacing), 2.f);
            }
        }
    }

    void history (Graphics& g, Box r, Box plot, const RecorderMonitor& data, double requested, bool transparent,
                  bool hot, const ModulePanel& owner)
    {
        using namespace PinkXP;
        const bool light = content.getPerceivedBrightness () > .48f;
        const auto bg = Millennium::enabled() ? content : mix (content, black, light ? .72f : .33f);
        const auto signal = Millennium::enabled() ? chartAnchor
                            : getCurrentSkin () == SkinId::neon ? accent2
                            : Paper::enabled ()               ? Paper::accent ()
                                                              : mix (chartAnchor, white, .55f);
        const auto key = Craft::readableAccentOn (owner.moduleAccent (signal, .83f), bg, 4.5f);
        const auto trace = owner.moduleAccent (Millennium::enabled() ? accent2 : mix (chartAnchor, hex (0xadc1e0), .30f), .42f);
        auto muted = Craft::readableAccentOn (mix (bg, trace, .79f), bg, 2.75f);
        if (getCurrentSkin () == SkinId::crt) muted = mix (bg, owner.moduleAccent (sel, .56f), .58f);
        if (!transparent) panel (g, r, bg, mix (content, black, light ? .84f : .56f), face, owner);

        const int x = plot.getX (), w = plot.getWidth (), y = plot.getY (), h = plot.getHeight ();
        if (w < 1 || h < 2) return;
        // The handle is the requested duration, even when the recorder has
        // just started. Only tint audio that SAVE LAST can actually write.
        const int cursor = markerX (plot, requested);
        const int filled = plot.getRight () - int (std::ceil (w * data.availableSeconds () / windowSeconds));
        const int start = jmax (filled, cursor);
        if (!transparent) rect (g, plot.withLeft (start), key.withAlpha (hot ? .22f : .14f));
        for (int i = 0; i < 5; i++)
        {
            int xx = x + roundToInt (w * i / 4.);
            rect (g, {xx, y, 1, h + 2}, muted.withAlpha (.21f));
            if (w < 135 && i % 2 != 0) continue;
            micro (g, {jlimit (x - 3, x + w - 21, xx - 12), y + h + 2, 24, 11}, String ((i - 4) * 15) + "s", 10,
                   xx >= cursor ? key : mix (muted, white, .25f), i == 0 ? left : (i == 4 ? right : mid));
        }
        for (int i = 0; i < windowSeconds; ++i)
            rect (g, {x + roundToInt (i * w / double (windowSeconds)), y + h - 2, 1, 2}, muted.withAlpha (.5f));
        rect (g, {x, plot.getCentreY (), w, 1}, muted.withAlpha (.28f));
        {
            Graphics::ScopedSaveState clip (g);
            if (g.reduceClipRegion (plot.withLeft (filled)))
                envelope (g, plot, data, start, muted, key);
        }

        if (cursor < filled && !hot)
        {
            for (int yy = y; yy < y + h; yy += 5)
                rect (g, {cursor, yy, 1, jmin (3, y + h - yy)}, key.withAlpha (.8f));
        }
        else
        {
            rect (g, {cursor - 1, y, 3, h}, bg.withAlpha (.68f));
            rect (g, {cursor, y, hot ? 2 : 1, h}, key);
        }
        const float tip = hot ? 6.f : 4.5f;
        Path p;
        p.addTriangle (cursor - tip, y - 1.f, cursor + tip, y - 1.f, float (cursor), y + tip);
        g.setColour (key);
        g.fillPath (p);
        if (hot)
        {
            Box tag (cursor + 40 < plot.getRight () ? cursor + 8 : cursor - 39, y, 31, 15);
            roundBox (g, tag.expanded (1), 2.5f, bg);
            roundBox (g, tag, 2.f, key);
            micro (g, tag, lengthText (requested), 12, readableInkOn (key));
        }
    }

    void inspectorText (Graphics& g, Box r, const String& text, Ink col, float size, int align = mid)
    {
        if (r.isEmpty ()) return;
        auto f = PinkXP::getAxisFont (jmin (float (r.getHeight ()), size));
        label (g, r, text, f, col, align);
    }
} // namespace recface
} // namespace
