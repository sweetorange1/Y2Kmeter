#include "source/ui/ModuleGeometry.h"
#include "source/ui/Millennium.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/PurikuraStickers.h"

namespace PinkXP::Millennium
{
namespace
{
using Graphics = juce::Graphics;
using Colour = juce::Colour;

void rect (Graphics& g, Box b, Colour c)
{
    if (!b.isEmpty ())
    {
        g.setColour (c);
        g.fillRect (b);
    }
}

// The marks are also used in the workspace artwork. Keep the integer grid
// for the tiny keycap and scale the runs, not an interpolated bitmap.
void symbol (Graphics& g, SkinId skin, Box b, Colour c)
{
    static constexpr unsigned short marks[][11] = {
        {0x7fe, 0x471, 0x489, 0x505, 0x521, 0x505, 0x489, 0x471, 0x401, 0x5fd, 0x7ff},
        {0x400, 0x600, 0x700, 0x7c0, 0x7f0, 0x7fc, 0x7f0, 0x7c0, 0x700, 0x600, 0x400},
        {0x030, 0x070, 0x1fc, 0x3fe, 0x6e7, 0x7b3, 0x630, 0x402, 0x007, 0x005, 0x000},
        {0x000, 0x38e, 0x7df, 0x5ff, 0x7ff, 0x3fe, 0x1fc, 0x0f8, 0x070, 0x020, 0x000},
        {0x783, 0x4c7, 0x4c3, 0x4c3, 0x783, 0x4c3, 0x4c3, 0x4c3, 0x783, 0x000, 0x7ff},
        {0x000, 0x7ff, 0x401, 0x603, 0x506, 0x48d, 0x471, 0x401, 0x401, 0x7ff, 0x000},
        {0x0f8, 0x104, 0x202, 0x421, 0x421, 0x4f9, 0x421, 0x421, 0x202, 0x104, 0x0f8},
        {0x000, 0x791, 0x451, 0x451, 0x451, 0x451, 0x451, 0x44a, 0x44a, 0x784, 0x000},
        {0x000, 0x1b6, 0x1b6, 0x1b6, 0x36c, 0x36c, 0x36c, 0x6d8, 0x6d8, 0x6d8, 0x000}};
    static_assert (std::size (marks) == (size_t)SkinId::redline - (size_t)SkinId::blueberryMD + 1);
    if (!isMillenniumSkin (skin) || b.isEmpty ())
        return;
    auto& mask = marks[(int)skin - (int)SkinId::blueberryMD];
    const int s = juce::jmin (b.getWidth (), b.getHeight ());
    b = b.withSizeKeepingCentre (s, s);
    g.setColour (c);
    for (int y = 0; y < 11; ++y)
        for (int x = 0; x < 11;)
        {
            if ((mask[y] & (1024 >> x)) == 0)
            {
                ++x;
                continue;
            }
            const int start = x++;
            while (x < 11 && (mask[y] & (1024 >> x)))
                ++x;
            g.fillRect (b.getX () + start * s / 11, b.getY () + y * s / 11, x * s / 11 - start * s / 11,
                        (y + 1) * s / 11 - y * s / 11);
        }
}

void studs (Graphics& g, int x, int y, Colour c)
{
    g.setColour (c);
    g.drawRect (x, y, 8, 8);
    g.drawLine ((float)x + 2.f, (float)y + 6.f, (float)x + 6.f, (float)y + 2.f, 1.5f);
}

// Material geometry is independent of the selected palette.
using F = juce::Rectangle<float>;
using Path = juce::Path;
const auto white = juce::Colours::white;
const auto black = juce::Colours::black;
Colour mix (Colour a, Colour b, float t)
{
    return a.interpolatedWith (b, t);
}
Colour dark (Colour a, float v)
{
    return mix (a, black, v);
}
Colour light (Colour a, float v)
{
    return mix (a, white, v);
}
void fill (Graphics& g, const Path& p, Colour c)
{
    g.setColour (c);
    g.fillPath (p);
}
void stroke (Graphics& g, const Path& p, Colour c, float thickness)
{
    g.setColour (c);
    g.strokePath (p,
                  juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}
void wash (Graphics& g, const Path& p, Colour a, Colour b, float split = 0.f, float bevel = 0.f)
{
    auto r = p.getBounds ();
    juce::ColourGradient grad (a, r.getX (), r.getY (), b, r.getX (), r.getBottom (), false);
    if (split > 0.f)
    {
        grad.addColour (split - .012f, light (mix (a, b, split), bevel));
        grad.addColour (split + .012f, dark (mix (a, b, split), bevel * .45f));
    }
    g.setGradientFill (grad);
    g.fillPath (p);
}
Path roundBox (F r, float radius)
{
    Path p;
    p.addRoundedRectangle (r, juce::jmin (radius, r.getHeight () / 2, r.getWidth () / 2));
    return p;
}
Path bevelBox (F r, float cut, bool asym = false)
{
    const auto x = r.getX (), y = r.getY (), w = r.getWidth (), h = r.getHeight ();
    const auto t = juce::jmin (cut, w * .28f, h * .38f);
    const float d = asym ? 1.f : t;
    Path p;
    p.startNewSubPath (x + t, y);
    p.lineTo (x + w - d, y);
    p.lineTo (x + w, y + d);
    p.lineTo (x + w, y + h - t);
    p.lineTo (x + w - t, y + h);
    p.lineTo (x + d, y + h);
    p.lineTo (x, y + h - d);
    p.lineTo (x, y + t);
    p.closeSubPath ();
    return p;
}
Path ribbon (F r, float s)
{
    Path p;
    auto x = r.getX (), y = r.getY (), w = r.getWidth (), h = r.getHeight ();
    p.startNewSubPath (x + s, y + 1);
    p.lineTo (x + w, y);
    p.lineTo (x + w - s, y + h - 1);
    p.lineTo (x, y + h);
    p.closeSubPath ();
    return p;
}
Path flash (float x, float y, float t)
{
    Path p;
    p.startNewSubPath (x, y - t * 1.14f);
    p.quadraticTo (x + t * .06f, y - t * .15f, x + t, y);
    p.quadraticTo (x + t * .10f, y + t * .08f, x, y + t * 1.18f);
    p.quadraticTo (x - t * .12f, y + t * .10f, x - t, y);
    p.quadraticTo (x - t * .10f, y - t * .12f, x, y - t * 1.14f);
    p.closeSubPath ();
    return p;
}
// Hand-cut edges are stable across redraws. No animation noise or texture tiles.
Path paperSlip (F r, int type)
{
    const float x = r.getX (), y = r.getY (), b = r.getBottom (), e = r.getRight ();
    const float tilt = type % 3 == 0 ? 1.25f : type % 3 == 1 ? -.6f : .7f;
    Path p;
    // Anchor the icon end. A manually chosen icon must look identical
    // across modules even when the label is cut at a different angle.
    const float shoulder = x + juce::jmin (r.getWidth () - 6.f, float (ui (25)));
    p.startNewSubPath (x + 4, y + 1.4f);
    p.quadraticTo (x + 12, y + .45f, shoulder, y + 1.25f);
    p.quadraticTo ((shoulder + e) * .5f, y + 1.1f - tilt, e - 1, y + .8f + tilt * .6f);
    p.lineTo (e - 2.7f, y + r.getHeight () * .34f);
    p.lineTo (e - .8f, y + r.getHeight () * .56f);
    p.lineTo (e - 4, b - 1.2f - tilt * .6f);
    p.quadraticTo ((shoulder + e) * .5f, b + .6f, shoulder, b - .55f);
    p.quadraticTo (x + 12, b - .15f, x + .3f, b - .9f);
    p.lineTo (x + 2, r.getCentreY () + .5f);
    p.lineTo (x + 1.3f, r.getCentreY () - 1.5f);
    p.closeSubPath ();
    return p;
}
// Original paint-pen lettering, normalized to fit the legend at any UI scale.
void autograph (Graphics& g, F r, Colour c)
{
    Graphics::ScopedSaveState saved (g);
    if (r.isEmpty ())
        return;
    g.addTransform (juce::AffineTransform::scale (r.getWidth () / 107.f, r.getHeight () / 20.f)
                        .translated (r.getX (), r.getY ()));
    Path pen;
    pen.startNewSubPath (4, 2);
    pen.quadraticTo (2, 9, 1, 15);
    pen.lineTo (10, 14);
    pen.startNewSubPath (19, 3);
    pen.cubicTo (14, -.5f, 9, 13, 14, 15);
    pen.cubicTo (20, 17, 25, 1, 18, 3);
    pen.startNewSubPath (24, 3);
    pen.lineTo (26, 15);
    pen.quadraticTo (29, 10, 35, 1);
    pen.startNewSubPath (46, 2);
    pen.lineTo (38, 2.7f);
    pen.lineTo (35, 15);
    pen.lineTo (43, 14.5f);
    pen.startNewSubPath (37, 9);
    pen.lineTo (43, 8);
    stroke (g, pen, c, 2.55f);
    pen.clear ();
    pen.startNewSubPath (51, 14.6f);
    pen.lineTo (54, 3);
    pen.lineTo (57, 10);
    pen.lineTo (63, 2.5f);
    pen.lineTo (61, 14);
    pen.startNewSubPath (74, 3);
    pen.lineTo (67, 4);
    pen.lineTo (65, 14);
    pen.lineTo (71, 14);
    pen.startNewSubPath (66, 9);
    pen.lineTo (71, 8.5f);
    pen.startNewSubPath (76, 4);
    pen.lineTo (84, 3);
    pen.startNewSubPath (80, 4);
    pen.lineTo (78, 15);
    pen.startNewSubPath (93, 3);
    pen.lineTo (87, 4);
    pen.lineTo (85, 14);
    pen.lineTo (91, 13);
    pen.startNewSubPath (86, 8.5f);
    pen.lineTo (91, 8.1f);
    pen.startNewSubPath (95, 14);
    pen.lineTo (97, 3);
    pen.cubicTo (107, 1, 107, 8, 97, 9);
    pen.lineTo (103, 14.5f);
    stroke (g, pen, c, 2.f);
    pen.clear ();
    pen.startNewSubPath (7, 18.6f);
    pen.quadraticTo (24, 15.5f, 47, 17.3f);
    stroke (g, pen, c, 1.12f);
}
Path heart (float x, float y, float r)
{
    Path p;
    p.startNewSubPath (0, .88f);
    p.cubicTo (-.63f, .31f, -1.32f, -.21f, -.79f, -.71f);
    p.cubicTo (-.5f, -.99f, -.12f, -.8f, 0, -.5f);
    p.cubicTo (.24f, -.94f, .64f, -1.f, .9f, -.56f);
    p.cubicTo (1.16f, -.05f, .56f, .35f, 0, .88f);
    p.closeSubPath ();
    p.applyTransform (juce::AffineTransform::scale (r).rotated (-.20f).translated (x, y));
    return p;
}
void line (Graphics& g, float x, float y, float a, float b, Colour c, float size = 1.f)
{
    g.setColour (c);
    g.drawLine (x, y, a, b, size);
}
void coin (Graphics& g, float x, float y, float s, Colour material)
{
    const auto p = roundBox ({x - s, y - s, s * 2, s * 2}, s);
    wash (g, p, dark (material, .78f), light (material, .85f));
    const auto inset = roundBox (p.getBounds ().reduced (1), s - 1);
    wash (g, inset, light (material, .84f), dark (material, .38f));
    line (g, x - .43f * s, y + .43f * s, x + .43f * s, y - .43f * s, dark (material, .85f), 1.35f);
}
Colour graphite ()
{
    return dark (mix (face, sel, .18f), .79f);
}
Colour paper ()
{
    return light (mix (face, content, .46f), .88f);
}
Colour paperInk ()
{
    return dark (mix (face, sel, .40f), .78f);
}

Colour resin ()
{
    return mix (face, sel, .22f);
}
Colour steel ()
{
    return mix (mix (face, sel, .1f), juce::Colour (0xff73777e), .57f);
}
void maskingTape (Graphics& g, float x, float y, float w, float h, float angle)
{
    Graphics::ScopedSaveState saved (g);
    g.addTransform (juce::AffineTransform::rotation (angle, x + .5f * w, y + .5f * h));
    Path cut;
    cut.startNewSubPath (x, y + .3f);
    cut.lineTo (x + w, y);
    cut.lineTo (x + w - 1.9f, y + h * .37f);
    cut.lineTo (x + w - .6f, y + h * .62f);
    cut.lineTo (x + w - 2.3f, y + h);
    cut.lineTo (x + .5f, y + h - .5f);
    cut.lineTo (x + 1.6f, y + h * .55f);
    cut.lineTo (x - .6f, y + h * .36f);
    cut.closeSubPath ();
    const auto pigment = Craft::readableAccentOn (accent2, paper (), 1.8f);
    fill (g, cut, mix (pigment, face, .09f).withAlpha (.74f));
    line (g, x + 4, y + h * .21f, x + w - 3, y + h * .21f, white.withAlpha (.42f), .85f);
    line (g, x + 8, y + h * .77f, x + w - 9, y + h * .74f, pigment.withAlpha (.57f), .9f);
}
Colour rubber ()
{
    return dark (mix (face, content, .25f), .08f);
}

// Use the selected pigment under two colourless texture maps, even in
// monochrome. One tiled fill is enough for an entire desktop or title.
void texture (Graphics& g, Box b, bool woven, float opacity = 1.f)
{
    static const auto grain = [] {
        juce::Image tile (juce::Image::ARGB, 7, 5, true, juce::SoftwareImageType{});
        tile.setPixelAt (2, 0, black.withAlpha (.23f));
        tile.setPixelAt (5, 3, white.withAlpha (.16f));
        return tile;
    } ();
    static const auto twill = [] {
        juce::Image tile (juce::Image::ARGB, 6, 6, true, juce::SoftwareImageType{});
        Graphics brush (tile);
        for (int i : {0, 3})
        {
            rect (brush, {i, i, 3, 2}, white.withAlpha (.18f));
            rect (brush, {i, i + 2, 3, 1}, black.withAlpha (.44f));
        }
        return tile;
    } ();
    g.setTiledImageFill (woven ? twill : grain, b.getX (), b.getY (), opacity);
    g.fillRect (b);
}

// The pinched seam and the broad upper reflection are part of the vinyl,
// not the text layer. Keep the brightest band above the lettering.
void inflate (Graphics& g, const Path& shape, Colour base, bool pressed = false)
{
    auto r = shape.getBounds ();
    juce::ColourGradient film (light (base, .48f), r.getX (), r.getY (),
                               dark (base, .36f), r.getX (), r.getBottom (), false);
    film.addColour (.1, light (base, pressed ? .21f : .82f));
    film.addColour (.24, light (base, pressed ? .04f : .14f));
    film.addColour (.45, base);
    film.addColour (.79, dark (base, .10f));
    film.addColour (.91, light (base, pressed ? .08f : .42f));
    g.setGradientFill (film);
    g.fillPath (shape);
}

void valve (Graphics& g, float x, float y, float r, Colour pigment, Colour pen)
{
    const auto disc = roundBox ({x - r, y - r, r * 2, r * 2}, r);
    inflate (g, disc, pigment);
    stroke (g, disc, pen, .95f);
    g.setColour (white.withAlpha (.91f));
    g.drawEllipse (disc.getBounds ().reduced (1.3f), 1.2f);
    g.setColour (pen);
    g.fillEllipse (x - r * .42f, y - r * .42f, r * .84f, r * .84f);
    const auto cross = Craft::readableAccentOn (pigment, pen, 3.f);
    line (g, x - r * .26f, y, x + r * .26f, y, cross);
    line (g, x, y - r * .26f, x, y + r * .26f, cross);
}

void stripes (Graphics& g, F area, Colour tint, int count)
{
    const float step = area.getWidth () / (count + .35f);
    for (int i = 0; i < count; ++i)
        fill (g, ribbon (area.withX (area.getX () + step * i).withWidth (step * 1.35f), step * .8f), tint);
}

// Short, printed identifiers for the space between a localized title and
// the actions. These describe the instrument, never a simulated reading.
const char* instrumentTag (int type, bool camera = false)
{
    static constexpr const char* race[] = {
        "", "LEVEL", "TRACE", "BOOST", "PHASE", "DYN", "LUFS", "PEAK", "TRACE", "CORR", "BAL",
        "METER", "RANGE", "CREST", "WAVE", "TWIN", "SCAN", "3D", "FIELD", "MAP", "PET",
        "VIS", "BPM", "TAPE", "SYS", "KIT", "WEAVE", "KEY", "STAGE", "AMP", "TRACK"
    };
    static constexpr const char* dv[] = {
        "", "AUDIO", "SCOPE", "FFT", "SYNC", "GAIN", "LUFS", "PEAK", "SCOPE", "CORR", "BAL",
        "LEVEL", "DR", "CREST", "WAVE", "AUDIO", "SCAN", "3D", "FIELD", "MAP", "PET",
        "VIS", "BPM", "TAPE", "SYS", "TOOLS", "WEAVE", "KEY", "STAGE", "PLAY", "TITLE"
    };
    static_assert (std::size (race) == (size_t)ModuleType::trackCard + 1 && std::size (dv) == std::size (race));
    if (type <= 0 || type >= (int)std::size (race)) return "";
    return camera ? dv[type] : race[type];
}

void imprint (Graphics& g, F r, const juce::String& text, Colour colour, bool italic = false)
{
    const float size = juce::jmin (r.getHeight () * .85f, float (ui (12)));
    auto font = PinkXP::getAxisFont (size).withHeight (size).boldened ();
    g.setFont (italic ? font.italicised () : font);
    g.setColour (colour);
    g.drawText (text, r.toNearestInt (), juce::Justification::centred, false);
}
}
juce::Colour titleBase () noexcept
{
    switch (getCurrentSkin ())
    {
    case SkinId::blueberryMD:
        return resin ();
    case SkinId::midnightVCD:
        return dark (mix (sel, content, .62f), .63f);
    case SkinId::dolphinDeck:
        return graphite ();
    case SkinId::purikura:
        return light (mix (sel, face, .44f), .46f);
    case SkinId::basementRave:
        return graphite ();
    case SkinId::flipPhone:
        return rubber ();
    case SkinId::airPop:
    case SkinId::miniDV:
        return face;
    case SkinId::redline:
        return ink;
    default:
        return face;
    }
}
juce::Colour titleInk () noexcept
{
    const auto id = getCurrentSkin ();
    if (id == SkinId::purikura)
        return paperInk ();
    if (id == SkinId::basementRave || id == SkinId::midnightVCD)
        return light (face, .95f);
    if (id == SkinId::dolphinDeck)
        return light (sel, .66f);
    if (id == SkinId::redline)
        return Craft::readableAccentOn (face, titleBase (), 6.f);
    const bool printed = id == SkinId::flipPhone || id == SkinId::airPop || id == SkinId::miniDV;
    return Craft::readableAccentOn (printed ? ink : sel, titleBase (), 6.f);
}
juce::Colour edgeInk (Colour b) noexcept
{
    return Craft::readableAccentOn (sel, b, 3.f);
}
void drawMark (Graphics& g, Box b, Colour c, bool active)
{
    const auto id = getCurrentSkin ();
    if (id == SkinId::airPop && b.getWidth () >= 9 && b.getHeight () >= 9)
        return valve (g, b.getCentreX (), b.getCentreY (), .46f * juce::jmin (b.getWidth (), b.getHeight ()),
                      face, active ? c : c.withMultipliedAlpha (.52f));
    if (id == SkinId::redline && b.getWidth () >= 7)
    {
        if (c == titleInk ()) c = Craft::readableAccentOn (sel, titleBase (), 2.3f);
        return stripes (g, b.toFloat (), active ? c : c.withMultipliedAlpha (.52f), 3);
    }
    if (id == SkinId::miniDV && b.getWidth () >= 13 && b.getHeight () >= 9)
    {
        const auto pad = dark (face, .69f);
        rect (g, b, pad);
        symbol (g, id, b.reduced (1), Craft::readableAccentOn (active ? sel : c, pad, 4.5f));
        return;
    }
    if (getCurrentSkin () == SkinId::purikura)
    {
        auto p = heart (b.getCentreX (), b.getCentreY (), b.getHeight () * .39f);
        stroke (g, p, paper (), 3.f);
        stroke (g, p, paperInk (), 1.45f);
        fill (g, p, active ? sel : c);
        return;
    }
    symbol (g, getCurrentSkin (), b, active ? c : c.withMultipliedAlpha (.52f));
}
void drawCassette (Graphics& g, Box b, bool playing)
{
    if (b.getWidth () < 20 || b.getHeight () < 8) return;
    Graphics::ScopedSaveState state (g);
    if (!g.reduceClipRegion (b)) return;
    const auto r = b.toFloat ().reduced (.55f);
    const auto housing = roundBox (r, 1.65f);
    const auto drum = dark (face, .69f);
    const auto rim = light (drum, .80f);
    const auto spokes = Craft::readableAccentOn (sel, drum, 4.f);
    fill (g, housing, drum);
    stroke (g, housing, dark (drum, .63f), 1.f);
    const float mid = r.getCentreY (), radius = juce::jmin (r.getHeight () * .33f, r.getWidth () * .18f);
    const float span = r.getWidth () * .25f;
    line (g, r.getCentreX () - span, mid + radius, r.getCentreX () + span, mid + radius, rim);
    const auto time = playing ? juce::Time::getMillisecondCounter () : 0u;
    for (int i = 0; i < 2; ++i)
    {
        const float x = r.getCentreX () + (i == 0 ? -span : span);
        g.setColour (rim);
        g.drawEllipse (x - radius, mid - radius, radius * 2, radius * 2, .95f);
        const auto period = i == 0 ? 5700u : 3900u;
        for (int j = 0; j < 3; ++j)
        {
            const auto angle = (float (time % period) / float (period) + j / 3.f + i * .17f)
                               * juce::MathConstants<float>::twoPi;
            const float dx = radius * std::cos (angle), dy = radius * std::sin (angle);
            line (g, x + dx * .18f, mid + dy * .18f, x + dx * .77f, mid + dy * .77f, spokes, 1.15f);
        }
    }
}

void drawPhotoLabel (Graphics& g, Box label)
{
    Graphics::ScopedSaveState state (g);
    if (!g.reduceClipRegion (label))
        return;
    const float x = label.getX (), y = label.getY (), w = label.getWidth (), h = label.getHeight ();
    const auto color = light (mix (sel, face, .25f), .46f);
    const auto strokeInk = paperInk ();
    const auto media = paper ();
    auto cutout = roundBox ({x + 10.f, y + 4.f, w - 15.f, h - 9.f}, (h - 9.f) * .48f);
    auto shadow = cutout;
    shadow.applyTransform (juce::AffineTransform::translation (1.8f, 2.f));
    stroke (g, shadow, strokeInk, 4.1f);
    stroke (g, cutout, strokeInk, 5.f);
    stroke (g, cutout, media, 2.7f);
    fill (g, cutout, color);
    auto emblem = heart (x + h * .5f, y + h * .5f, h * .395f);
    stroke (g, emblem, strokeInk, 5.1f);
    stroke (g, emblem, media, 3.2f);
    fill (g, emblem, sel);
    stroke (g, emblem, strokeInk, 1.4f);
    g.setColour (white.withAlpha (.92f));
    g.fillEllipse (x + h * .225f, y + h * .31f, h * .18f, h * .102f);
    auto star = flash (x + w - 8, y + h * .34f, h * .194f);
    stroke (g, star, media, 3.4f);
    fill (g, star, media);
    stroke (g, star, strokeInk, 1.5f);
    auto words = label.toFloat ().withTrimmedLeft (h).withTrimmedRight (12).reduced (0, h * .2f);
    g.addTransform (juce::AffineTransform::rotation (-.023f, words.getCentreX (), words.getCentreY ()));
    autograph (g, words, strokeInk);
}
namespace
{
void phoneCase (Graphics& g, Box bounds, int radius)
{
    const auto base = titleBase ();
    const bool darkFinish = base.getPerceivedBrightness () < .28f;
    const auto seam = darkFinish ? light (base, .43f) : dark (base, .78f);
    rect (g, bounds, seam);
    wash (g, ModuleGeometry::outline (bounds, radius, 1.6f),
          light (base, darkFinish ? .22f : .48f), light (base, darkFinish ? .04f : .25f));
}

void airCase (Graphics& g, Box b)
{
    // A single solid edge under the clipped silhouette keeps the arcs crisp.
    const int radius = ModuleGeometry::radius (SkinId::airPop, b);
    rect (g, b, mix (face, titleInk (), .80f));
    fill (g, ModuleGeometry::outline (b, radius, 1.12f), light (face, .64f));
    fill (g, ModuleGeometry::outline (b, radius, 1.95f), face);
}
}

void drawShell (Graphics& g, Box b, Box bar, Box plot, int type)
{
    Graphics::ScopedSaveState state (g);
    if (!g.reduceClipRegion (b))
        return;
    g.excludeClipRegion (plot);
    const auto f = b.toFloat ();
    const float w = f.getWidth (), h = f.getHeight ();
    const int radius = ModuleGeometry::radius (getCurrentSkin (), b);
    const auto edge = graphite (), base = titleBase ();
    if (w < 32 || h < 30)
    {
        rect (g, b, face);
        return;
    }
    switch (getCurrentSkin ())
    {
    case SkinId::blueberryMD:
    {
        auto outer = bevelBox (f.reduced (.55f), 4.f, true);
        wash (g, outer, light (base, .36f), dark (base, .48f));
        stroke (g, outer, dark (base, .6f), 1.1f);
        stroke (g, bevelBox (f.reduced (1.55f), 3.f, true), light (base, .62f), .9f);
        for (float x : {1.5f, w - 1.5f})
        {
            line (g, x, h * .32f, x, h * .52f, white.withAlpha (.62f));
            line (g, x, h * .71f, x, h - 9, dark (base, .38f));
        }
        rect (g, {int (w * .23f), int (h - 2), int (w * .45f), 1}, dark (base, .32f));
        rect (g, {int (w * .25f), int (h - 2), int (w * .24f), 1}, light (base, .57f));
        break;
    }
    case SkinId::midnightVCD:
    {
        rect (g, b, edge);
        g.setColour (light (base, .55f));
        g.drawRect (b.reduced (1));
        for (int x : {0, b.getWidth () - 17})
            for (int y : {0, b.getHeight () - 2})
                rect (g, {x, y, 17, 2}, titleInk ());
        rect (g, {0, bar.getBottom (), b.getWidth (), ModuleGeometry::divider}, edge);
        break;
    }
    case SkinId::dolphinDeck:
    {
        auto s = steel ();
        auto shell = bevelBox (f.reduced (.6f), 4.f);
        wash (g, shell, light (s, .61f), dark (s, .62f), .065f, .41f);
        stroke (g, shell, edge, 1.2f);
        stroke (g, bevelBox (f.reduced (1.55f), 3.f), light (s, .62f), .9f);
        rect (g, {int (w * .19f), int (h - 2), int (w * .62f), 1}, edge);
        rect (g, {int (w * .42f), int (h - 2), int (w * .16f), 1}, titleInk ());
        break;
    }
    case SkinId::purikura:
    {
        const auto rimInk = paperInk ();
        auto shell = ModuleGeometry::outline (b, radius, .75f);
        fill (g, shell, paper ());
        stroke (g, shell, rimInk, 1.55f);
        line (g, 2.f, float (bar.getBottom ()) + .5f, w - 2.f, float (bar.getBottom ()) + .5f, rimInk);
        if (w > 220 && type % 3 == 0)
        {
            const float tx = (w - 66.f) * .63f;
            maskingTape (g, tx, -.8f, 34.f + float (type % 4) * 3.f, 6.f, type % 2 ? .065f : -.055f);
        }
        if (type % 3 != 0)
        {
            const float start = type % 3 == 1 ? 14.f : w - 46.f;
            line (g, start, h - 1.4f, start + 29.f, h - 1.f, mix (sel, paper (), .47f), 1.05f);
        }
        break;
    }
    case SkinId::basementRave:
    {
        Path p;
        p.addRectangle (f.reduced (1));
        p.setUsingNonZeroWinding (false);
        const float notch = bar.getRight () - 64;
        if (w > 180)
        {
            p.addEllipse (notch - 3.6f, -2.8f, 7.2f, 7.2f);
            p.addEllipse (notch - 3.6f, h - 4.4f, 7.2f, 7.2f);
            g.reduceClipRegion (f.reduced (1.f).toNearestInt ());
        }
        fill (g, p, edge);
        stroke (g, p, edge, 1.9f);
        rect (g, {3, int (h) - 2, int (w) - 6, 1}, face);
        break;
    }
    case SkinId::flipPhone:
    {
        // The panel has already clipped us to the outer silhouette. A solid
        // edge behind one inset fill avoids antialiasing two fine strokes and
        // the mask on top of each other where the straight runs meet the arcs.
        phoneCase (g, b, radius);
        break;
    }
    case SkinId::airPop:
    {
        airCase (g, b);
        rect (g, {b.getX () + 2, bar.getBottom (), b.getWidth () - 4, 1}, mix (face, titleInk (), .7f));
        break;
    }
    case SkinId::miniDV:
        rect (g, b, dark (base, .78f));
        g.setColour (light (base, .42f));
        g.drawRect (b.reduced (1));
        break;
    case SkinId::redline:
        rect (g, b, dark (base, .87f));
        texture (g, b.reduced (1), true);
        break;
    default:
        break;
    }
}
void drawPhoneDisplayRim (Graphics& g, Box bounds, Box plot)
{
    if (plot.getWidth () < 11 || plot.getHeight () < 9)
        return;
    const auto clip = g.getClipBounds ().getIntersection (plot);
    if (clip.isEmpty () || plot.reduced (13).contains (clip))
        return;

    // Cover only the four corners and the lip. This pass runs after the
    // children, so opaque controls and the rectangular GPU viewport share
    // one LCD opening. No meter has to shrink its data or its hit area.
    Graphics::ScopedSaveState guard (g);
    if (!g.reduceClipRegion (plot)) return;
    const auto edge = frameOutline (plot);
    Path bezel;
    bezel.addRectangle (plot.toFloat ());
    bezel.addPath (edge);
    bezel.setUsingNonZeroWinding (false);
    {
        // Continue the case through the four cut-outs. Using the panel as
        // the gradient anchor keeps the lip seamless on dark colourways.
        Graphics::ScopedSaveState mask (g);
        if (g.reduceClipRegion (bezel))
            phoneCase (g, bounds, ModuleGeometry::radius (SkinId::flipPhone, bounds));
    }
    const auto base = titleBase ();
    const auto groove = dark (base, .79f);
    stroke (g, edge, groove, 1.7f);
}

void drawTrioDisplayRim (Graphics& g, Box bounds, Box plot)
{
    if (plot.getWidth () < 12 || plot.getHeight () < 10) return;
    const auto clip = g.getClipBounds ().getIntersection (plot);
    if (clip.isEmpty () || plot.reduced (ui (13)).contains (clip)) return;
    Graphics::ScopedSaveState guard (g);
    if (!g.reduceClipRegion (plot)) return;
    const auto id = getCurrentSkin ();
    if (id == SkinId::airPop)
    {
        // Fill the cut-outs after all children, including rectangular
        // hardware surfaces. Never resize the plot to make room for the lip.
        const auto edge = frameOutline (plot);
        Path mask;
        mask.addRectangle (plot.toFloat ());
        mask.addPath (edge);
        mask.setUsingNonZeroWinding (false);
        {
            Graphics::ScopedSaveState seam (g);
            if (g.reduceClipRegion (mask)) airCase (g, bounds);
        }
        stroke (g, edge, light (face, .78f), 2.6f);
        stroke (g, edge, mix (face, titleInk (), .71f), .95f);
        if (plot.getWidth () > 90 && plot.getHeight () > 40)
        {
            const float width = juce::jmin (float (ui (68)), plot.getWidth () * .26f);
            const auto seam = roundBox ({plot.getCentreX () - width * .5f, plot.getBottom () - 2.6f,
                                         width, 3.5f}, 1.7f);
            inflate (g, seam, face);
            stroke (g, seam, edgeInk (face), .7f);
        }
        return;
    }
    if (plot.getWidth () < ui (55) || plot.getHeight () < ui (31)) return;
    const float x = plot.getX () + 1.f, y = plot.getY () + 1.f;
    const float end = plot.getRight () - 1.f, foot = plot.getBottom () - 1.f;
    if (id == SkinId::miniDV)
    {
        // The finder sits in the margin, outside the first column of labels.
        const auto guide = Craft::readableAccentOn (ink, content, 4.5f).withAlpha (.82f);
        const float l = juce::jmin (float (ui (10)), plot.getHeight () * .12f);
        for (float dx : {1.f, -1.f})
            for (float dy : {1.f, -1.f})
            {
                const float a = (dx > 0 ? x : end) + 1.5f * dx;
                const float b = (dy > 0 ? y : foot) + 1.5f * dy;
                line (g, a - .67f * dx, b, a + dx * l, b, guide, 1.35f);
                line (g, a, b, a, b + dy * l, guide, 1.35f);
            }
    }
    if (id == SkinId::redline)
    {
        const auto trim = Craft::readableAccentOn (sel, content, 3.f);
        const float len = juce::jmin (float (ui (49)), plot.getWidth () * .17f);
        for (float side : {1.f, -1.f})
        {
            const float a = side > 0 ? x : end, b = side > 0 ? y : foot;
            Path rail;
            rail.startNewSubPath (a, b + side * 8.f);
            rail.lineTo (a + side * 8.f, b);
            rail.lineTo (a + side * len, b);
            stroke (g, rail, trim, 1.85f);
            coin (g, a + side * 2.55f, (side > 0 ? foot : y) - side * 2.55f, 2.7f, face);
        }
    }
}

Path frameOutline (Box b, float inset)
{
    const auto id = getCurrentSkin ();
    if (!isMillenniumSkin (id) || id == SkinId::midnightVCD || id == SkinId::miniDV
        || b.getHeight () < 9 || b.getWidth () < 11)
        return {};
    const auto f = b.toFloat ().reduced (inset);
    if (f.isEmpty ()) return {};

    // Inset both the image and focus ring relative to the bevel centreline.
    const float d = inset - .85f;
    if (id == SkinId::airPop)
        return roundBox (f, juce::jmax (0.f, float (ui (10)) - d));
    if (id == SkinId::redline)
        return bevelBox (f, juce::jmax (0.f, float (ui (7)) - d * (2.f - juce::MathConstants<float>::sqrt2)), true);
    if (id == SkinId::purikura || id == SkinId::flipPhone)
        return roundBox (f, juce::jmax (0.f, (id == SkinId::purikura ? 7.f : 11.f) - d));
    const float cut = (id == SkinId::basementRave ? 6.f : 4.f) - d * (2.f - juce::MathConstants<float>::sqrt2);
    return bevelBox (f, juce::jmax (0.f, cut), id != SkinId::dolphinDeck);
}

void drawFrame (Graphics& g, Box b, Colour base, Relief depth)
{
    if (b.isEmpty ())
        return;
    Graphics::ScopedSaveState guard (g);
    if (!g.reduceClipRegion (b))
        return;
    auto id = getCurrentSkin ();
    auto c = id == SkinId::purikura ? paperInk () : id == SkinId::basementRave ? graphite () : edgeInk (base);
    if (b.getHeight () < 9 || b.getWidth () < 11)
    {
        g.setColour (c.withAlpha (.7f));
        g.drawRect (b);
        return;
    }
    const auto f = b.toFloat ().reduced (.85f);
    const bool up = depth == Relief::raised;
    if (id == SkinId::miniDV)
    {
        g.setColour (dark (base, .75f));
        g.drawRect (b);
        g.setColour (light (base, .36f));
        g.drawRect (b.reduced (1));
        const int size = juce::jmin (b.getWidth () / 6, 12);
        for (int x : {b.getX () + 2, b.getRight () - 2 - size})
            rect (g, {x, up ? b.getY () : b.getBottom () - 1, size, 1}, light (base, .64f));
        return;
    }
    if (id == SkinId::midnightVCD)
    {
        g.setColour (c);
        g.drawRect (b);
        g.setColour (dark (base, .66f));
        g.drawRect (b.reduced (1));
        const int t = juce::jmin (b.getWidth () / 3, 15);
        for (int x : {b.getX (), b.getRight () - t})
            for (int y : {b.getY (), b.getBottom () - 2})
                rect (g, {x, y, t, 2}, c);
        return;
    }
    auto shell = frameOutline (b);
    if (id == SkinId::airPop)
    {
        stroke (g, shell, light (base, .77f), 3.25f);
        stroke (g, shell, mix (base, Craft::readableAccentOn (ink, base, 5.f), .74f), 1.05f);
        return;
    }
    if (id == SkinId::redline)
    {
        stroke (g, shell, mix (base, Craft::readableAccentOn (ink, base, 5.f), .8f), 1.7f);
        const auto accent = Craft::readableAccentOn (sel, base, 2.f);
        const float length = juce::jmin (f.getWidth () * .17f, 33.f);
        if (length > 9.f)
        {
            line (g, f.getX () + 8.f, f.getY (), f.getX () + length, f.getY (), accent, 1.6f);
            line (g, f.getRight () - length, f.getBottom (), f.getRight () - 8.f, f.getBottom (), accent, 1.6f);
        }
        return;
    }
    if (id == SkinId::purikura)
    {
        auto shadow = shell;
        shadow.applyTransform (juce::AffineTransform::translation (1.6f, 1.6f));
        stroke (g, shadow, c, 2.5f);
        stroke (g, shell, paper (), 3.8f);
        stroke (g, shell, c, 1.45f);
        return;
    }
    if (id == SkinId::basementRave)
    {
        stroke (g, shell, c, 3.f);
        return;
    }
    const auto hi = light (base, id == SkinId::blueberryMD ? .68f : .48f);
    const auto lo = dark (base, .58f);
    juce::ColourGradient gloss (up ? hi : lo, 0.f, f.getY (), up ? lo : hi, 0.f, f.getBottom (), false);
    g.setGradientFill (gloss);
    g.strokePath (shell, juce::PathStrokeType (3.5f));
    stroke (g, shell, edgeInk (base), .9f);
}
void drawKey (Graphics& g, Box b, Colour base, Relief depth)
{
    if (b.isEmpty ())
        return;
    Graphics::ScopedSaveState guard (g);
    if (!g.reduceClipRegion (b))
        return;
    const bool down = depth == Relief::pressed, recess = depth == Relief::recessed;
    const auto id = getCurrentSkin ();
    const float w = b.getWidth (), h = b.getHeight ();
    const auto x = b.getX (), y = b.getY ();
    const auto f = b.toFloat ();
    auto edge = graphite ();
    if (w < 10 || h < 9 || h > 48 || (recess && h > 36) || (h > 26 && w > h * 10))
    {
        const bool shaped = id == SkinId::airPop || id == SkinId::redline;
        const auto path = shaped ? frameOutline (b) : Path{};
        if (path.isEmpty ()) rect (g, b, base);
        else fill (g, path, base);
        drawFrame (g, b, base, depth);
        return;
    }
    // Small readouts need uninterrupted ink. Confine the lip to the rim
    // instead of running the hardware reflection through the numbers.
    if ((id == SkinId::blueberryMD || id == SkinId::dolphinDeck) && h <= 16.f && w > h * 1.15f)
    {
        const auto lip = bevelBox (f.reduced (.55f), 2.f, id == SkinId::blueberryMD);
        fill (g, lip, base);
        stroke (g, lip, dark (base, .52f), 1.f);
        line (g, x + 2.f, y + 1.f, x + w - 2.f, y + 1.f, light (base, .31f), .85f);
        return;
    }
    const float d = down ? 1.f : 0.f;
    auto bb = f.reduced (.8f).withTrimmedTop (d);
    switch (id)
    {
    case SkinId::airPop:
    {
        auto p = roundBox (bb, recess ? 7.f : 13.f);
        if (recess) fill (g, p, base);
        else inflate (g, p, base, down);
        const auto seam = Craft::readableAccentOn (ink, base, 4.5f);
        stroke (g, p, mix (base, seam, recess ? .64f : .81f), 1.f);
        if (!down && !recess && w > 15 && h > 13)
        {
            const float inset = juce::jmin (bb.getHeight () * .29f, bb.getWidth () * .27f);
            g.setColour (white.withAlpha (.79f));
            g.fillRoundedRectangle (bb.reduced (inset, 1.3f).withHeight (h > 20 ? 1.8f : 1.1f), 1.f);
        }
        break;
    }
    case SkinId::miniDV:
    {
        const auto pad = roundBox (bb, 1.7f);
        fill (g, pad, base);
        stroke (g, pad, dark (base, .64f), 1.2f);
        line (g, x + 2.f, y + d + 1.5f, x + w - 2.f, y + d + 1.5f,
              down || recess ? dark (base, .41f) : light (base, .58f));
        line (g, x + 2.f, y + h - 1.5f, x + w - 2.f, y + h - 1.5f,
              down || recess ? light (base, .36f) : dark (base, .26f));
        break;
    }
    case SkinId::redline:
    {
        const float k = juce::jmin (6.f, w * .18f, h * .28f);
        const auto pad = bevelBox (bb, k, true);
        fill (g, pad, base);
        const auto seam = Craft::readableAccentOn (ink, base, 4.5f);
        stroke (g, pad, mix (base, seam, down ? .91f : .68f), down ? 1.65f : 1.f);
        if (!recess && w > 26 && k > 3)
            line (g, bb.getX () + .4f, bb.getY () + k, bb.getX () + k, bb.getY () + .4f,
                  Craft::readableAccentOn (sel, base, 2.4f), 1.55f);
        break;
    }
    case SkinId::blueberryMD:
    {
        auto p = bevelBox (bb, 4.f, true);
        // Keep the reflection above the lettering on long keys. The compact
        // icon keys retain their stronger split so the hardware is legible.
        const bool label = w > h * 1.6f;
        wash (g, p, light (base, down ? .03f : label ? .13f : .26f),
              dark (base, label ? .13f : .22f), label ? .21f : .44f, down ? .05f : label ? .18f : .37f);
        stroke (g, p, dark (base, .69f), 1.4f);
        stroke (g, bevelBox (bb.reduced (1.2f), 3, true), light (base, .55f).withAlpha (.82f), 1.f);
        break;
    }
    case SkinId::midnightVCD:
    {
        rect (g, b, edge);
        rect (g, b.withTrimmedBottom (2).withTrimmedRight (2).translated (int (d), int (d)), base);
        g.setColour (edgeInk (base));
        g.drawRect (b.reduced (1).translated (int (d), int (d)));
        if (w > 22)
            rect (g, {x + 2, y + 1, 6, 1}, titleInk ());
        break;
    }
    case SkinId::dolphinDeck:
    {
        auto p = bevelBox (bb, 4.f);
        const bool label = w > h * 1.6f;
        wash (g, p, down ? dark (base, .12f) : light (base, label ? .23f : .46f),
              dark (base, label ? .18f : .32f), label ? .24f : .49f, .20f);
        stroke (g, p, edge, 1.6f);
        line (g, x + 4.f, y + 1.6f, x + w - 4.f, y + 1.6f, white.withAlpha (.7f));
        line (g, x + 4.f, y + h - 2.f, x + w - 4.f, y + h - 2.f, dark (base, .54f));
        break;
    }
    case SkinId::purikura:
    {
        const bool orb = w < 1.36f * h;
        auto p = roundBox (bb.withTrimmedBottom (1.f - d).withTrimmedRight (.6f),
                           orb ? h / 2 : juce::jmin (8.f, h * .42f));
        auto shadow = p;
        shadow.applyTransform (juce::AffineTransform::translation (1.f, 1.f - d));
        fill (g, shadow, paperInk ());
        stroke (g, shadow, paperInk (), 1.6f);
        fill (g, p, base);
        stroke (g, p, paperInk (), 1.7f);
        if (!down)
        {
            stroke (g, roundBox (p.getBounds ().reduced (1.35f), orb ? h / 2 : h * .27f),
                    paper ().withAlpha (.88f), 1.f);
            g.setColour (white.withAlpha (.8f));
            g.fillEllipse (x + 3.5f, y + 2.3f, 3.8f, 1.5f);
        }
        break;
    }
    case SkinId::basementRave:
    {
        const auto p = bevelBox (bb, w > 19.f ? 5.f : 3.f, true);
        fill (g, p, base);
        stroke (g, p, edge, 2.15f);
        if (w > 26)
            rect (g, {x + 2, b.getBottom () - 3, juce::jmin (10, b.getWidth () - 5), 2}, edge);
        break;
    }
    case SkinId::flipPhone:
    {
        auto p = roundBox (bb, h * .5f);
        wash (g, p, light (base, down ? .07f : .38f), dark (base, down ? .42f : .18f));
        stroke (g, p, dark (base, .68f), 1.75f);
        if (!down)
            stroke (g, roundBox (bb.reduced (1.35f), h * .48f), light (base, .60f), .95f);
        break;
    }
    default:
        break;
    }
}

void drawBand (Graphics& g, Box b, bool module, int labelWidth, int moduleType, int rightInsetPx)
{
    Graphics::ScopedSaveState guard (g);
    if (!g.reduceClipRegion (b) || b.isEmpty ())
        return;
    const auto id = getCurrentSkin ();
    const bool insert = module && labelWidth == 0;
    const auto fg = titleInk (), base = titleBase ();
    const auto aux = Craft::readableAccentOn (accent2, base, 3.0f);
    const float x = b.getX (), y = b.getY (), w = b.getWidth (), h = b.getHeight (), m = b.getCentreY ();
    const float start = x + labelWidth + ui (34), end = b.getRight () - ui (67);
    const float span = end - start;
    const bool space = (module || labelWidth > 0) && span >= 26 && h >= 13;
    const auto f = b.toFloat ();
    // The app paints the inlay in a second pass after reserving status,
    // playback and window actions. A module has its own action count.
    const float limit = module && rightInsetPx > 0 ? b.getRight () - rightInsetPx - ui (2) : end;
    const float room = limit - start;
    const bool decorate = (module || labelWidth > 0) && room >= ui (23) && h >= 12;
    switch (id)
    {
    case SkinId::airPop:
    {
        if (!insert)
        {
            const auto bubble = roundBox (f.reduced (.52f), float (ui (11)));
            inflate (g, bubble, base);
            stroke (g, bubble, mix (fg, base, .23f), 1.f);
        }
        if (!decorate) break;
        const float centre = (start + limit) * .5f;
        if (insert)
        {
            const float step = ui (15);
            const int pairs = juce::jmin (5, int ((room - step) / (2.f * step)));
            for (int i = -pairs; i <= pairs; ++i)
            {
                const float r = juce::jmin (h * .28f, float (ui (i % 3 == 0 ? 5 : 3)));
                const auto bead = roundBox ({centre + i * step - r, m - r, 2 * r, 2 * r}, r);
                inflate (g, bead, i % 2 == 0 ? sel : accent2);
                stroke (g, bead, fg.withAlpha (.65f), .7f);
            }
            break;
        }
        const float r = juce::jmin (h * .36f, float (ui (7)));
        const float right = limit - (moduleType > 0 && room > ui (54) ? ui (32) : 0);
        valve (g, right - r - 1, m, r, base, fg);
        if (right != limit)
            imprint (g, {right, y, limit - right, h}, "P " + juce::String (moduleType), fg);
        const float length = right - start - 2.f * r - ui (7);
        const int count = juce::jmin (9, int (length / ui (12)));
        const float first = start + (length - (count - 1) * ui (12)) * .5f;
        for (int i = 0; i < count; ++i)
        {
            const float px = first + i * ui (12);
            g.setColour (light (base, .81f));
            g.fillEllipse (px - 1.2f, m - 1.2f, 2.4f, 2.4f);
            g.setColour (fg.withAlpha (.65f));
            g.drawEllipse (px - 1.2f, m - 1.2f, 2.4f, 2.4f, .55f);
        }
        break;
    }
    case SkinId::miniDV:
    {
        const auto housing = dark (base, .69f);
        if (!insert)
        {
            rect (g, b, base);
            texture (g, b, false);
            rect (g, b.withHeight (1), light (base, .35f));
            rect (g, b.withTop (b.getBottom () - 1), housing);
        }
        if (!decorate) break;
        if (insert)
        {
            const float step = ui (7);
            const int n = juce::jmin (16, int ((room - 5) / (step * 2)));
            for (int i = -n; i <= n; ++i)
            {
                const float at = (start + limit) * .5f + step * i;
                line (g, at, m - h * .21f, at, m + h * (i % 5 == 0 ? .27f : .07f), housing, 1.4f);
                line (g, at + 1, m - h * .21f, at + 1, m + h * (i % 5 == 0 ? .27f : .07f), light (base, .23f), .6f);
            }
            break;
        }
        const auto cassette = F (start, y + 2, juce::jmin (room, float (ui (36))), h - 4);
        drawCassette (g, cassette.toNearestInt (), false);
        if (room < ui (94) || moduleType < 1) break;
        const bool grip = room >= ui (114);
        const auto badge = F (limit - ui (grip ? 67 : 47), y + 2, float (ui (47)), h - 4);
        fill (g, roundBox (badge, 1.15f), housing);
        imprint (g, badge, "DV " + juce::String (moduleType), Craft::readableAccentOn (sel, housing, 5.f));
        if (grip)
            for (int i = 1; i <= 7; ++i)
                rect (g, {int (limit) - ui (i * 2), b.getY () + 3, 1, b.getHeight () - 6}, dark (base, .61f));
        if (badge.getX () - cassette.getRight () >= ui (48))
            imprint (g, {cassette.getRight (), y, badge.getX () - cassette.getRight (), h},
                     instrumentTag (moduleType, true), fg);
        break;
    }
    case SkinId::redline:
    {
        const auto mesh = dark (base, .78f);
        const auto flag = Craft::readableAccentOn (sel, base, 1.85f);
        if (!insert)
        {
            rect (g, b, mesh);
            fill (g, bevelBox (f, module ? 7.f : 3.f, true), base);
        }
        if (!decorate) break;
        if (insert)
        {
            const float width = juce::jmin (room, float (ui (279)));
            const auto patch = F ((start + limit - width) * .5f, y, width, h);
            const auto weave = ribbon (patch.expanded (0, 1), h * .64f);
            g.reduceClipRegion (weave);
            rect (g, patch.toNearestInt (), mesh);
            texture (g, patch.toNearestInt (), true);
            const bool showTag = room >= ui (125);
            const float left = patch.getCentreX () - ui (showTag ? 54 : 16);
            stripes (g, {left, y + 2, float (ui (32)), h - 4}, sel, 4);
            if (showTag)
                imprint (g, {left + ui (37), y, float (ui (74)), h}, "TYPE 02", white, true);
            break;
        }
        const bool numbered = moduleType > 0 && room >= ui (68);
        const bool tag = moduleType > 0 && room >= ui (119);
        if (numbered)
        {
            const auto plate = F (start, y, float (ui (40)), h);
            fill (g, ribbon (plate.expanded (0, 1), h * .55f), flag);
            imprint (g, plate, juce::String (moduleType).paddedLeft ('0', 2),
                     Craft::readableAccentOn (black, flag, 5.f), true);
        }
        const float left = numbered ? start + ui (39) : start;
        const float length = juce::jmin (limit - left, float (ui (33)));
        stripes (g, {left, y + 1, length, h - 2}, flag, length >= ui (28) ? 5 : 3);
        if (tag)
        {
            const auto plaque = F (left + length, y + 1, juce::jmin (limit - left - length, float (ui (84))), h - 2);
            const auto plate = ribbon (plaque, h * .54f);
            fill (g, plate, mesh);
            imprint (g, plaque, instrumentTag (moduleType), white, true);
        }
        break;
    }
    case SkinId::blueberryMD:
    {
        auto p = bevelBox (f.reduced (.4f), 3.5f, true);
        wash (g, p, light (base, .27f), dark (base, .19f), .46f, .19f);
        stroke (g, p, dark (base, .5f), 1.f);
        if (!space)
            break;
        const auto track = bevelBox (F (start, m - 6, span, 12), 3.f, true);
        fill (g, track, dark (base, .20f));
        stroke (g, track, light (base, .45f), 1.f);
        if (span > 62)
        {
            for (float dy : {-2.f, 1.f})
            {
                const auto c = light (base, .43f);
                line (g, start + 6, m + dy + 1, end - 51, m + dy + 1, c);
                line (g, end - 51, m + dy + 1, end - 48, m + dy - 2, c);
                line (g, end - 48, m + dy - 2, end - 39, m + dy - 2, c);
            }
            auto latch = roundBox ({end - 34, m - 4, 18, 8}, 1.5f);
            fill (g, latch, dark (base, .71f));
            fill (g, roundBox ({end - 33, m - 3, 10, 6}, 1.f), aux);
        }
        coin (g, end - 8, m, 4.7f, base);
        if (span > 105)
        {
            fill (g, ribbon ({start + 10.f, y, 29, h}, 13), white.withAlpha (.19f));
            fill (g, ribbon ({start + 30.f, y, 18, h}, 13), white.withAlpha (.35f));
        }
        break;
    }
    case SkinId::midnightVCD:
    {
        rect (g, b, base);
        rect (g, b.withHeight (1), fg.withAlpha (.6f));
        rect (g, b.withTop (b.getBottom () - 2), dark (base, .62f));
        if (space)
        {
            const float startOSD = juce::jmax (start, end - 33.f);
            line (g, startOSD, m - 5, startOSD, m + 5, fg, 1.6f);
            line (g, startOSD, m - 5, startOSD + 5, m - 5, fg, 1.8f);
            line (g, end - 1, m - 5, end - 1, m + 5, fg, 1.6f);
            line (g, end - 1, m + 5, end - 6, m + 5, fg, 1.8f);
            const float mid = (end + startOSD) * .5f;
            Path play;
            play.addTriangle (mid - 3, m - 5, mid - 3, m + 5, mid + 4, m);
            fill (g, play, fg);
            if (span > 76)
            {
                auto left = juce::roundToInt (start), len = juce::roundToInt (span - 45);
                rect (g, {left, b.getBottom () - 4, len, 1}, fg.withAlpha (.33f));
                rect (g, {left, b.getBottom () - 5, len / 3, 2}, aux);
            }
        }
        break;
    }
    case SkinId::dolphinDeck:
    {
        auto s = steel ();
        auto full = bevelBox (f, 4);
        wash (g, full, light (s, .38f), dark (s, .44f), .47f, .25f);
        const auto p = bevelBox (f.reduced (1.5f).withTrimmedRight (module && w > 140 ? 58.f : 0.f), 6.f);
        wash (g, p, light (base, .08f), dark (base, .36f), .47f, .08f);
        stroke (g, p, black.withAlpha (.75f), 1.1f);
        if (space && span > 44)
        {
            const float limit = juce::jmin (span - 4, 58.f);
            line (g, end - limit, m, end - 1.f, m, fg.withAlpha (.27f));
            for (int j = 0; j < 3; ++j)
            {
                g.setColour (j == 2 ? aux : fg);
                g.drawLine (end - 7.f - j * 6, m + 4.f, end - 3.f - j * 6, m - 4.f, 2.8f);
            }
            if (span > 112)
            {
                Path reflection;
                reflection.startNewSubPath (start + 10, y + 2);
                reflection.lineTo (start + span * .42f, y + 2);
                reflection.lineTo (start + span * .42f - 14, y + h - 2);
                reflection.lineTo (start, y + h - 2);
                reflection.closeSubPath ();
                fill (g, reflection, white.withAlpha (.071f));
            }
        }
        break;
    }
    case SkinId::purikura:
    {
        const auto inkLine = paperInk ();
        const auto surface = light (face, .39f);
        if (!module || insert)
            rect (g, b, light (surface, .45f));
        if (!insert && labelWidth > 0)
        {
            // The cut edge and shadow stop before the first action. If only
            // the icon fits, keep its paper underneath it at large UI scales.
            const float limit = module && rightInsetPx > 0
                ? juce::jmax (float (ui (4) + ui (16) + 4), w - rightInsetPx) : w;
            const float tagWidth = juce::jmin (w - 3.f, limit, juce::jmax (36.f, start - x + 5.f));
            auto tab = paperSlip ({x + .9f, y + .25f, tagWidth, h - 2.1f}, moduleType);
            const float cx = x + tagWidth + 3.5f;
            auto shadow = tab;
            shadow.applyTransform (juce::AffineTransform::translation (1.5f, 1.3f));
            fill (g, shadow, inkLine);
            stroke (g, shadow, inkLine, 1.45f);
            fill (g, tab, base);
            stroke (g, tab, inkLine, 1.35f);
            if (module && moduleType > 0)
            {
                const int left = juce::roundToInt (cx - 5.f);
                const int room = b.getRight() - (rightInsetPx > 0 ? rightInsetPx : ui (67)) - left;
                if (room >= b.getHeight())
                    Purikura::draw (g, {left, b.getY(), juce::jmin (room, b.getHeight() * 3 / 2), b.getHeight()},
                                    static_cast<ModuleType> (moduleType));
            }
            else if (span >= 32.f)
            {
                if (moduleType == 0 || moduleType % 3 == 1)
                {
                    line (g, cx, m - 2, cx + 3, m - 7, inkLine, 1.6f);
                    line (g, cx + 4, m + 1, cx + 10, m - 1, inkLine, 1.6f);
                }
                else
                {
                    const auto flare =
                        moduleType % 3 == 0 ? heart (cx + 1, m - .5f, 6.6f) : flash (cx + 1, m - .5f, 6.f);
                    stroke (g, flare, paper (), 4.f);
                    fill (g, flare, moduleType % 3 == 0 ? mix (sel, paper (), .33f) : paper ());
                    stroke (g, flare, inkLine, 1.5f);
                }
            }
        }
        else if (insert && span >= 55.f)
        {
            const float cx = end - 17;
            auto hrt = heart (cx, m, 8.5f);
            stroke (g, hrt, paper (), 4.8f);
            fill (g, hrt, sel);
            stroke (g, hrt, inkLine, 1.45f);
            g.setColour (white.withAlpha (.86f));
            g.fillEllipse (cx - 5, m - 4, 3, 2);
            for (auto a : {flash (cx - 14, m + 1, 4.5f), flash (cx + 11, m - 3, 3.1f)})
            {
                fill (g, a, paper ());
                stroke (g, a, inkLine, 1.2f);
            }
        }
        if (!module)
            rect (g, b.withTop (b.getBottom () - 2), inkLine);
        break;
    }
    case SkinId::basementRave:
    {
        rect (g, b, base);
        const auto stub = light (mix (face, sel, .25f), .39f);
        if (space)
        {
            const float tab = juce::jmin (span * .33f, 46.f);
            fill (g, ribbon ({end - tab, y, tab + 3, h}, 5), stub);
            if (tab >= 22)
            {
                g.setColour (Craft::readableAccentOn (graphite (), stub, 5.f));
                g.setFont (PinkXP::getAxisFont (h * .74f).withHeight (h * .76f).boldened ());
                const auto serial =
                    moduleType > 0 ? juce::String (moduleType).paddedLeft ('0', 2) : juce::String ("B1");
                g.drawText (serial, int (end - tab + 2), int (y), int (tab - 2), int (h),
                            juce::Justification::centred);
            }
            if (span > 96)
            {
                const float notch = end - tab - 10;
                for (float cy = y + 2; cy < y + h - 2; cy += 5)
                    line (g, notch, cy, notch, cy + 2, fg, 1.4f);
                const auto cuts = dark (face, .18f);
                g.setColour (cuts);
                g.fillEllipse (notch - 3, y - 3, 6, 6);
                g.fillEllipse (notch - 3, y + h - 3, 6, 6);
                for (int j = 0; j < 3; ++j)
                    line (g, start + 3.f + j * 6, m + 4.f, start + 7.f + j * 6, m - 4.f, aux, 2.4f);
            }
        }
        break;
    }
    case SkinId::flipPhone:
    {
        wash (g, roundBox (f, h * .40f), light (base, .22f), dark (base, .08f));
        if (space && span > 55.f)
        {
            const float mid = (start + end) * .5f;
            const float wid = juce::jmin (75.f, span * .52f);
            auto slot = roundBox ({mid - wid * .5f, m - 3.6f, wid, 7.2f}, 3.6f);
            stroke (g, slot, light (base, .59f), 2.1f);
            wash (g, slot, dark (base, .68f), dark (base, .27f));
            line (g, mid - wid * .5f + 5, m - .6f, mid + wid * .5f - 5, m - .6f, dark (base, .86f), 1.8f);
            if (span > 114)
            {
                g.setColour (fg);
                g.drawRect (int (end - 20), int (m - 4), 15, 8);
                g.fillRect (int (end - 5), int (m - 2), 2, 4);
                g.fillRect (int (end - 18), int (m - 2), 9, 4);
            }
        }
        break;
    }
    default:
        break;
    }
}
void drawCell (Graphics& g, Box b, Colour col, bool lit)
{
    if (b.isEmpty ())
        return;
    const auto id = getCurrentSkin ();
    if (!lit)
        col = col.withMultipliedAlpha (getSkinTokens ().unlitCellAlpha);
    int x = b.getX (), y = b.getY (), w = b.getWidth (), h = b.getHeight ();
    if (id == SkinId::airPop && w >= 3 && h >= 3)
    {
        const auto cell = b.toFloat ();
        const float radius = juce::jmin (cell.getWidth (), cell.getHeight ()) * .47f;
        g.setColour (col);
        g.fillRoundedRectangle (cell, radius);
        if (lit && w >= 5 && h >= 5)
        {
            const float pad = radius * .53f;
            g.setColour (white.withAlpha (.72f * col.getFloatAlpha ()));
            g.fillRoundedRectangle (cell.reduced (pad, h >= 8 ? 1.4f : .72f)
                                        .withHeight (juce::jmin (3.f, h * .22f)), 1.f);
            g.setColour (black.withAlpha (.27f * col.getFloatAlpha ()));
            g.fillRoundedRectangle (cell.reduced (pad, .65f).withTop (y + h - 1.7f), .5f);
        }
        return;
    }
    if (id == SkinId::redline && w >= 4 && h >= 3)
    {
        // The rake stays inside the original slot so adjacent LEDs never
        // overlap on narrow plots. Use a flat top at the true signal level.
        const float rake = juce::jmin (h * .45f, w * .36f, 5.f);
        Path cell;
        cell.startNewSubPath (x + rake, y);
        cell.lineTo (x + w, y);
        cell.lineTo (x + w - rake, y + h);
        cell.lineTo (x, y + h);
        cell.closeSubPath ();
        fill (g, cell, col);
        return;
    }
    if (id == SkinId::miniDV && w >= 4 && h >= 4)
    {
        rect (g, w > h ? b.withTrimmedBottom (1) : b.withTrimmedRight (1), col);
        return;
    }
    if (id == SkinId::blueberryMD && w >= 5 && h >= 5)
    {
        const int cut = juce::jmin (w / 3, h / 3, 4);
        for (int i = 0; i <= cut; ++i)
            rect (g, {x + cut - i, y + i * h / (cut + 1), w - cut, (i + 1) * h / (cut + 1) - i * h / (cut + 1)},
                  col);
        return;
    }
    rect (g, b, col);
    if (w < 3 || h < 3)
        return;
    if (id == SkinId::flipPhone && h >= 6)
        for (int i = 3; i < h; i += 4)
            rect (g, {x, y + i, w, 1}, col.darker (.5f));
    if (!lit)
        return;
    if (id == SkinId::purikura)
        rect (g, {x + 1, y + 1, w - 2, 1}, juce::Colours::white.withAlpha (.68f * col.getFloatAlpha ()));
    if (id == SkinId::dolphinDeck || id == SkinId::midnightVCD)
        rect (g, {x, y, w, 1}, col.brighter (.36f));
    if (id == SkinId::basementRave && w > 5)
        rect (g, {x + 1, y, 1, h}, col.darker (.75f));
}

void desktopDetail (Graphics& g, Box b)
{
    // The selected background pattern belongs to the palette. Keep the
    // shared area between panels quiet, especially behind photographic skins.
    if (getCurrentSkin () == SkinId::purikura || getCurrentSkin () == SkinId::midnightVCD)
        return;
    if (b.getWidth () < 48 || b.getHeight () < 48)
        return;
    Graphics::ScopedSaveState state (g);
    if (!g.reduceClipRegion (b))
        return;
    const auto c = edgeInk (desktop).withAlpha (.10f);
    if (getCurrentSkin () == SkinId::miniDV || getCurrentSkin () == SkinId::redline)
        return texture (g, b, getCurrentSkin () == SkinId::redline, .25f);
    if (getCurrentSkin () == SkinId::airPop)
    {
        g.setColour (c);
        for (int y = b.getY () + 33; y < b.getBottom (); y += 154)
            for (int x = b.getX () + 44; x < b.getRight (); x += 213)
            {
                g.drawEllipse (float (x), float (y), 16.f, 16.f, 1.1f);
                g.drawEllipse (x + 17.f, y - 4.f, 7.f, 7.f, 1.f);
                g.fillEllipse (x + 4.f, y + 3.f, 4.f, 2.f);
            }
        return;
    }
    if (getCurrentSkin () == SkinId::blueberryMD)
        for (int y = b.getY () + 23; y < b.getBottom (); y += 139)
            for (int x = b.getX () + 17; x < b.getRight (); x += 203)
            {
                line (g, x, y, x + 42, y, c);
                line (g, x + 42, y, x + 54, y + 12, c);
                line (g, x + 54, y + 12, x + 90, y + 12, c);
                studs (g, x + 90, y + 8, c);
            }
}

juce::Image workspaceLogo (SkinId id)
{
    // Fixed artwork, like the six embedded PNGs. A single raster per finish,
    // drawn lazily at a size suitable for 4K. No file or system-font dependency.
    if (!isMillenniumSkin (id))
        return {};
    constexpr unsigned int art[][3]{{0x361471, 0xbda4ff, 0x54f4fe}, {0x0718cd, 0x47ff91, 0xfff23c},
                                    {0x061628, 0x65faff, 0xff8838}, {0xffcee8, 0x3b1030, 0xf52a89},
                                    {0x10100a, 0xdcff21, 0xff4823}, {0x162711, 0xc3d878, 0x91ad54},
                                    {0x9fede6, 0x113544, 0xff418b}, {0x10161a, 0x9edfe3, 0xffb625},
                                    {0x211e24, 0xf5e9cf, 0xff5024}};
    const auto idx = (size_t)id - (size_t)SkinId::blueberryMD;
    static_assert (std::size (art) == (size_t)SkinId::redline - (size_t)SkinId::blueberryMD + 1);
    static std::array<juce::Image, std::size (art)> images;
    auto& image = images[idx];
    if (image.isValid ())
        return image;
    image = juce::Image (juce::Image::ARGB, 1080, 400, true, juce::SoftwareImageType{});
    Graphics g (image);
    const auto bg = Colour (art[idx][0] | 0xff000000u), fg = Colour (art[idx][1] | 0xff000000u);
    const auto spotInk = Colour (art[idx][2] | 0xff000000u);
    if (id == SkinId::airPop)
    {
        inflate (g, roundBox ({20, 26, 1040, 348}, 124), bg);
        stroke (g, roundBox ({38, 44, 1004, 312}, 106), fg, 5.f);
        stroke (g, roundBox ({48, 54, 984, 292}, 96), white, 3.f);
        valve (g, 197, 200, 94, spotInk, fg);
    }
    else if (id == SkinId::redline)
    {
        const auto plate = bevelBox ({20, 26, 1040, 348}, 64.f, true);
        fill (g, plate, bg);
        stroke (g, plate, fg, 5.f);
        g.reduceClipRegion (plate);
        texture (g, {20, 26, 1040, 348}, true, .57f);
        stripes (g, {65, 92, 245, 217}, spotInk, 4);
    }
    else
    {
        rect (g, {20, 26, 1040, 348}, bg);
        g.setColour (fg);
        g.drawRect (40, 46, 1000, 308, 6);
        if (id == SkinId::miniDV)
        {
            texture (g, {20, 26, 1040, 348}, false);
            rect (g, {42, 96, 996, 208}, bg);
            rect (g, {92, 48, 896, 304}, bg);
        }
        symbol (g, id, {92, 96, 209, 209}, spotInk);
    }
    static constexpr int word[][7]{{17, 17, 10, 4, 4, 4, 4},     {14, 17, 1, 6, 8, 16, 31},
                                   {17, 18, 20, 24, 20, 18, 17}, {17, 27, 21, 21, 17, 17, 17},
                                   {31, 16, 16, 30, 16, 16, 31}, {31, 4, 4, 4, 4, 4, 4},
                                   {31, 16, 16, 30, 16, 16, 31}, {30, 17, 17, 30, 20, 18, 17}};
    for (int letter = 0; letter < 8; ++letter)
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 5; ++x)
            {
                if ((word[letter][y] & (16 >> x)) == 0)
                    continue;
                const bool big = letter < 3;
                const int dx = big ? 36 : 22, dy = big ? 20 : 12;
                const int left = 350 + (big ? letter : letter - 3) * dx * 6;
                const int gap = id == SkinId::flipPhone || id == SkinId::miniDV ? 3 : id == SkinId::dolphinDeck ? 2 : 0;
                const Box cell (left + x * dx, (big ? 76 : 242) + y * dy, dx - gap, dy - gap);
                if (id == SkinId::airPop)
                    inflate (g, roundBox (cell.toFloat (), 6.f), big ? fg : spotInk);
                else
                    rect (g, cell.translated (id == SkinId::redline ? 20 - 5 * y : 0, 0), big ? fg : spotInk);
            }
    return image;
}
}
