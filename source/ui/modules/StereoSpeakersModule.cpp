#include "source/ui/modules/StereoSpeakersModule.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace
{
using SpeakerColour = juce::Colour;
using SpeakerImage = juce::Image;
using SpeakerRect = juce::Rectangle<int>;
using SpeakerSkin = PinkXP::SkinId;
using SpeakerStyle = PinkXP::FrameStyle;
constexpr float speakerTau = juce::MathConstants<float>::twoPi;

// These ordinals are saved in presets. Missing speakerModel keeps the
// original two cabinets, including the user's existing motion settings.
enum class BoxModel { classic, wood, monitor, tape, tower, sub, orb, horn };
bool hasHighDriver (BoxModel m)
{
    return m == BoxModel::classic || m == BoxModel::wood || m == BoxModel::monitor
        || m == BoxModel::tower || m == BoxModel::horn;
}

float unitValue (float x) noexcept { return std::clamp (x, 0.f, 1.f); }
float squareValue (float x) noexcept { return x * x; }
float specular8 (float x) noexcept { return squareValue (squareValue (squareValue (unitValue (x)))); }

struct SpeakerFinish
{
    SpeakerSkin skin = PinkXP::getCurrentSkin();
    SpeakerStyle style = PinkXP::getSkinTokens().frameStyle;
    int variant = PinkXP::getSkinVariant (skin);
    bool pixel = skin == SpeakerSkin::pixelClassic;
    bool luna = skin == SpeakerSkin::pinkXP && variant == 1;
    bool chrome = style == SpeakerStyle::machinedChrome;
    bool mercury = chrome && variant == 1;
    bool neon = style == SpeakerStyle::neonTube;
    bool glass = style == SpeakerStyle::frostedGlass;
    bool crt = style == SpeakerStyle::crtPhosphor;
    bool studio = style == SpeakerStyle::modernStudio;
    bool key = PinkXP::isChromaKeySkin();
    SpeakerColour dark, face, groove, rim, shine, idle;
    std::array<SpeakerColour, 2> lamp;
    std::array<juce::PixelARGB, 256> tone;

    explicit SpeakerFinish (int colourMode)
    {
        // The hardware keeps its tonal range even on a white desktop.
        // Both the metal tint and the lamps follow the active chart palette.
        auto steel = PinkXP::chartAnchor.interpolatedWith (PinkXP::content, .47f);
        if (crt) steel = PinkXP::chartAnchor;
        const auto tint = steel.withSaturation (std::min (.48f, steel.getSaturation()));
        const float chroma = std::min (1.f, steel.getSaturation() * 8.f);
        auto shadow = juce::Colour (0xff060609).interpolatedWith (juce::Colour (0xff060615), chroma);
        dark = shadow.interpolatedWith (tint.withBrightness (.12f), crt ? .22f : .07f);
        face = dark.interpolatedWith (tint.withBrightness (.40f),
                                      studio ? .27f : chrome ? .31f : glass ? .29f : luna ? .26f : .18f);
        groove = dark.interpolatedWith (face, .30f);
        rim = tint.withBrightness (mercury ? .68f : .59f).withMultipliedSaturation (crt ? 1.f : .48f);
        shine = juce::Colours::white.interpolatedWith (tint.withBrightness (1.f), crt ? .76f : mercury ? .12f : .29f);
        idle = face.interpolatedWith (rim, .29f);
        auto left = y2k::palette::meterSecondaryOn (dark, colourMode != 1, PinkXP::chartRamp[3], 5.5f);
        auto right = y2k::palette::meterPrimaryOn (dark, 5.5f);
        if (colourMode == 2) std::swap (left, right);
        if (colourMode == 3 || crt) left = right;
        for (int k = 0; k < 2; ++k)
        {
            auto c = k == 0 ? left : right;
            c = c.withBrightness (std::max (c.getBrightness(), .94f));
            lamp[k] = c.interpolatedWith (shine, neon ? .08f : .16f);
        }
        for (int i = 0; i < 256; ++i)
        {
            float t = i / 255.f;
            if (pixel) t = std::round (t * 24.f) / 24.f;
            if (crt) t = t * .85f;
            const auto c = t < .5f ? dark.interpolatedWith (rim, t * 2.f)
                                   : rim.interpolatedWith (shine, t * 2.f - 1.f);
            tone[(size_t) i] = c.getPixelARGB();
        }
    }
};

enum class SpeakerPart { basket, paper, dust, tweeter, bolt };

float metalAt (float u, float v, float r, const SpeakerFinish& finish) noexcept
{
    // Use the angular harmonics of the surface normal to model reflections
    // on a turned aluminium ring, with a dark edge and a narrow cut highlight.
    const float c2 = u * u - v * v, s2 = 2.f * u * v;
    const float c3 = u * c2 - v * s2, s3 = v * c2 + u * s2;
    const float c4 = c2 * c2 - s2 * s2, s4 = 2.f * c2 * s2;
    const float c7 = c4 * c3 - s4 * s3, s7 = s4 * c3 + c4 * s3;
    const float lamp = .40f + .18f * s2 + .17f * (.54f * c3 + .84f * s3)
                        + .10f * (.7f * c7 - .72f * s7) - .09f * v;
    const float etched = .04f * std::sin (r * 720.f);
    if (finish.studio) return .34f + .35f * lamp;
    if (finish.crt) return .22f + .34f * lamp;
    if (finish.mercury) return .46f + 1.38f * (lamp - .3f) + .09f * c7 + etched;
    if (finish.chrome) return .48f + .91f * (lamp - .27f) + etched;
    if (finish.glass) return .35f + lamp * .80f + .18f * specular8 (-v);
    if (finish.neon) return .12f + .55f * lamp;
    return lamp + .14f + etched;
}

float domeAt (float x, float y, float r, const SpeakerFinish& finish) noexcept
{
    const float z = std::sqrt (std::max (0.f, 1.f - r * r));
    const float l = .78f * z - .41f * x - .51f * y;
    const float spec = specular8 (.74f * z - .46f * x - .49f * y);
    float level = .028f + .59f * unitValue (l) * z + .37f * spec;
    if (finish.glass) level += .24f * specular8 (1.f - std::abs (y + .48f - .25f * x) * .72f);
    if (finish.chrome) level += .18f * specular8 (1.f - .4f * std::abs (x + y + .58f));
    if (finish.neon) level += .19f * specular8 (r);
    if (r > .88f && r < .902f && x + y < -.64f) level += .24f;
    return level;
}

float partAt (SpeakerPart part, float x, float y, float r, const SpeakerFinish& finish) noexcept
{
    const float inv = 1.f / std::max (.001f, r);
    const float u = x * inv, v = y * inv;
    if (part == SpeakerPart::dust)
        return domeAt (x, y, r, finish);
    if (part == SpeakerPart::bolt)
    {
        if (r > .83f) return .025f;
        if (std::abs (y + .07f * x) < .13f && std::abs (x) < .60f) return .035f;
        return .43f - .15f * y - .09f * x + (r > .70f ? -.18f * (x + y) : 0);
    }
    if (part == SpeakerPart::paper)
    {
        // Pressed ribs are concentric but light falls asymmetrically across
        // the conical paper. Woven fibres and the turning marks are baked once.
        const float radial = std::sqrt (squareValue (x + .105f) + squareValue (y + .13f));
        const float shoulder = unitValue (1.f - 2.85f * std::abs (radial - .71f));
        const float rise = .10f + .155f * shoulder + .07f * squareValue (shoulder);
        const float edge = unitValue ((1.f - r) * 9.5f) * unitValue ((r - .28f) * 5.5f);
        float level = .015f + rise * edge - (u + v) * .029f;
        if (! finish.studio)
        {
            const float ripple = std::cos (r * speakerTau * 51.f);
            const float weave = std::cos (std::atan2 (v, u) * 164.f);
            level += (.024f * ripple + .012f * weave) * edge;
        }
        return level;
    }
    if (part == SpeakerPart::tweeter)
    {
        if (r > .92f) return .02f;
        if (r > .72f) return metalAt (u, v, r, finish);
        if (r > .54f) return .02f;
        if (r > .34f) return .08f + .24f * unitValue (1.f - std::abs (r - .422f) * 10.f);
        return domeAt (x / .34f, y / .34f, r / .34f, finish);
    }
    if (r > .966f) return .005f;
    if (r > .951f) return .13f - .11f * (x + y);
    if (r > .911f) return metalAt (u, v, r, finish);
    if (r > .891f) return .015f;
    if (r > .882f) return .59f - .12f * v;
    if (r > .802f) return .037f;
    if (r > .794f) return .012f;
    if (r > .672f)
    {
        const float bead = unitValue (1.f - std::abs (r - .735f) / .063f);
        return .036f + bead * (.145f - .041f * (u + v)) + (r > .762f && r < .767f ? .16f : 0);
    }
    return .008f;
}

SpeakerImage makePart (SpeakerPart part, int side, const SpeakerFinish& finish,
                       SpeakerColour pigment = juce::Colours::transparentBlack)
{
    // CPU-only source textures. JUCE retains a single immutable copy per
    // layer for the active skin/scale. No changing image uploads per frame.
    SpeakerImage image (SpeakerImage::ARGB, side, side, true, juce::SoftwareImageType());
    juce::Image::BitmapData pixels (image, juce::Image::BitmapData::writeOnly);
    auto table = finish.tone;
    if (! pigment.isTransparent())
    {
        // The highlight follows the embossed fibres. In particular, the
        // studio cone is dyed all the way to the rim, not a flat accent disk.
        for (int k = 0; k < 256; ++k)
        {
            float t = unitValue (k / 94.f);
            if (finish.pixel) t = std::round (t * 15.f) / 15.f;
            const auto c = t < .8f ? finish.dark.interpolatedWith (pigment, t * 1.2f)
                                   : pigment.interpolatedWith (finish.shine, (t - .8f) * 1.6f);
            table[(size_t) k] = c.getPixelARGB();
        }
    }
    const float unit = 2.f / side;
    for (int row = 0; row < side; ++row)
    {
        auto* dst = reinterpret_cast<juce::PixelARGB*> (pixels.getLinePointer (row));
        const float y = (row + .5f) * unit - 1.f;
        for (int col = 0; col < side; ++col)
        {
            const float x = (col + .5f) * unit - 1.f;
            const float q = x * x + y * y;
            if (q > 1.f) { dst[col].setARGB (0, 0, 0, 0); continue; }
            const float r = std::sqrt (q);
            const float level = partAt (part, x, y, r, finish);
            dst[col] = table[(size_t) (unitValue (level) * 255.f + .5f)];
            if (r > 1.f - unit && ! finish.pixel)
                dst[col].multiplyAlpha ((int) ((1.f - r) * side * 127.5f));
        }
    }
    return image;
}

// Four independent projections: fixed cast frame, moving paper, surround
// and dust cap. Only these projections and the light masks vary with audio.
struct SpeakerKit
{
    int bucket = 0, mode = 0;
    juce::uint32 generation = 0;
    SpeakerFinish finish { 0 };
    SpeakerImage basket, paper, dust, treble, screw;
    BoxModel dyeModel = BoxModel::classic;
    std::array<SpeakerImage, 2> colouredPaper;
    struct Segment { float x0, y0, x1, y1; };
    std::array<Segment, 112> segments {};

    void update (int diameter, int colourMode, BoxModel model = BoxModel::classic)
    {
        const int size = diameter < 145 ? 192 : diameter < 325 ? 384 : diameter < 585 ? 640 : 896;
        const auto skin = PinkXP::getCurrentSkin();
        const auto revision = PinkXP::getAppearanceGeneration();
        const bool same = bucket == size && generation == revision && mode == colourMode && finish.skin == skin
            && finish.variant == PinkXP::getSkinVariant (skin) && finish.key == PinkXP::isChromaKeySkin();
        if (same && dyeModel == model) return;
        dyeModel = model;
        finish = SpeakerFinish (colourMode);
        colouredPaper = {};
        if (model == BoxModel::wood)
        {
            const auto pulp = juce::Colour (0xfff4d6a1).interpolatedWith (finish.shine, finish.crt ? .75f : .24f);
            colouredPaper[0] = makePart (SpeakerPart::paper, size * 3 / 4, finish, pulp);
            colouredPaper[1] = colouredPaper[0];
        }
        else if (model == BoxModel::monitor)
            for (int ch = 0; ch < 2; ++ch)
                colouredPaper[ch] = makePart (SpeakerPart::paper, size * 3 / 4, finish, finish.lamp[ch]);
        if (same) return;
        bucket = size; generation = revision; mode = colourMode;
        basket = makePart (SpeakerPart::basket, size, finish);
        paper = makePart (SpeakerPart::paper, size * 3 / 4, finish);
        dust = makePart (SpeakerPart::dust, size * 2 / 5, finish);
        treble = makePart (SpeakerPart::tweeter, size / 3, finish);
        screw = makePart (SpeakerPart::bolt, 42, finish);
        for (size_t i = 0; i < segments.size(); ++i)
        {
            const float phase = speakerTau * ((float) i / (float) segments.size() - .25f);
            const auto arc = speakerTau / (float) segments.size() * (finish.studio ? .84f : .65f);
            segments[i] = { std::cos (phase), std::sin (phase), std::cos (phase + arc), std::sin (phase + arc) };
        }
    }
};

void partImage (juce::Graphics& g, const SpeakerImage& image, float x, float y, float radius)
{
    if (radius < 1.f) return;
    // JUCE applies the current brush opacity to bitmap draws as well.
    g.setOpacity (1.f);
    g.drawImage (image, juce::Rectangle<float> (x - radius, y - radius, 2 * radius, 2 * radius),
                 juce::RectanglePlacement::stretchToFit);
}
void ringLine (juce::Graphics& g, float x, float y, float r, float pen, SpeakerColour colour)
{
    g.setColour (colour);
    g.drawEllipse (x - r, y - r, 2 * r, 2 * r, pen);
}
void disc (juce::Graphics& g, float x, float y, float r, SpeakerColour colour)
{
    g.setColour (colour);
    g.fillEllipse (x - r, y - r, 2 * r, 2 * r);
}

struct SpeakerMotion
{
    float position = 0, velocity = 0, lagWave = 0, treble = 0, level = 0, middle = 0;
    void tick (const LiveVisualModule::Channel& s, float dt, float gain, float decay)
    {
        const float push = unitValue (gain * (.80f * s.low + .16f * s.mid + .48f * s.hit));
        const float high = unitValue (gain * (s.high * 1.35f + s.mid * .23f + s.level * .105f));
        const float vu = unitValue (gain * s.level * 1.12f);
        const float t = std::clamp (dt, 0.f, .10f);
        const float stiffness = 48.f / decay;
        const int steps = 1 + (int) std::ceil (t * 240.f);
        const float h = t / steps;
        // Damped spring with bounded substeps. The signed bass component
        // supplies fine travel, not an unrelated free-running oscillator.
        for (int i = 0; i < steps; ++i)
        {
            velocity += ((push - position) * stiffness - velocity * 1.22f) * stiffness * h;
            position += velocity * h;
        }
        position = std::clamp (position, -.14f, 1.14f);
        lagWave += (s.wave - lagWave) * (1.f - std::exp (-t * 35.f));
        treble = std::max (high, treble * std::exp (-t * 10.f / decay));
        middle += (unitValue (s.mid * gain) - middle) * (1.f - std::exp (-t * 32.f / decay));
        level = std::max (vu, level * std::exp (-t * 8.f / decay));
        if (push == 0.f && std::abs (position) < .0003f && std::abs (velocity) < .01f)
            position = velocity = 0;
        if (level < .001f) level = 0;
        if (treble < .001f) treble = 0;
    }
};

struct BoxGeometry
{
    int w = 0, h = 0;
    float side = 0, cx = 0, cy = 0, radius = 0, tx = 0, ty = 0, tweeterRadius = 0;
    bool full = false;
    void fit (int width, int height, bool tweeter, bool cabinet, bool meters)
    {
        w = width; h = height;
        side = (float) std::min (w, h);
        full = side >= 91.f && tweeter;
        cx = .5f * w; tx = cx;
        const auto clearance = cabinet ? .475f : .49f;
        radius = std::min (w * (meters && cabinet ? .402f : clearance), h * (full ? .400f : clearance));
        cy = full ? h * .58f : h * .5f;
        if (h > w * 1.14f && full)
        {
            radius = std::min (radius, w * .414f);
            cy = std::min (h - radius - side * .05f, h * .5f + side * .127f);
        }
        tweeterRadius = .282f * radius;
        ty = cy - 1.12f * radius;
        // The woofer frame occludes only the lower lip of the horn.
        ty = std::max (ty, tweeterRadius + side * .018f);
    }
};

void drawCabinet (juce::Graphics& g, const BoxGeometry& b, const SpeakerKit& kit)
{
    const auto& f = kit.finish;
    auto r = SpeakerRect (0, 0, b.w, b.h);
    const int edge = std::clamp (juce::roundToInt (b.side / 236.f), 1, 4);
    const auto accent = f.lamp[1];
    const auto fill = f.luna ? f.face.interpolatedWith (accent, .11f) : f.face;
    const auto outline = f.neon || f.crt ? accent : f.chrome ? f.shine : f.rim;
    g.setColour (outline); g.fillRect (r);
    r.reduce (edge, edge); g.setColour (f.dark); g.fillRect (r);
    r.reduce (edge, edge); g.setColour (fill); g.fillRect (r);
    if (b.side < 48) return;
    if (! f.crt && ! f.neon)
    {
        g.setColour (f.shine.withAlpha (f.studio ? .23f : .75f));
        g.fillRect (r.withHeight (edge));
        g.fillRect (r.withWidth (edge));
        g.setColour (f.dark.withAlpha (.86f));
        g.fillRect (r.withTop (r.getBottom() - edge));
        g.fillRect (r.withLeft (r.getRight() - edge));
    }
    r.reduce (std::min ((int) b.side / 58, 14), std::min ((int) b.side / 58, 14));
    if (f.glass || f.luna || f.chrome)
    {
        const auto height = std::max (2, r.getHeight() / (f.luna ? 13 : 9));
        g.setColour (f.shine.withAlpha (f.chrome ? .11f : .065f)); g.fillRect (r.withHeight (height));
        g.setColour (f.shine.withAlpha (.13f)); g.fillRect (r.withHeight (1));
    }
    if (f.luna) { g.setColour (f.lamp[1].withAlpha (.70f)); g.drawRect (r, 1); }
    if (f.neon || f.mercury)
    {
        g.setColour (outline.withAlpha (f.mercury ? .49f : .32f));
        g.drawRect (r, 1);
    }
    if (! f.studio && b.side > 55)
    {
        r.reduce (edge + 1, edge + 1);
        const int step = std::max (f.pixel ? 4 : 3, juce::roundToInt (b.side / (f.chrome ? 111 : 64)));
        juce::RectangleList<int> rows;
        for (int y = r.getY(); y < r.getBottom() - step; y += step)
            rows.addWithoutMerging ({ r.getX(), y, r.getWidth(), std::max (1, step / 2) });
        g.setColour (f.groove.withAlpha (f.glass ? .44f : f.chrome ? .39f : .81f));
        g.fillRectList (rows);
        if (f.pixel)
        {
            rows.clear();
            for (int x = r.getX(); x < r.getRight(); x += step)
                rows.addWithoutMerging ({ x, r.getY(), 1, r.getHeight() });
            g.setColour (outline.withAlpha (.09f)); g.fillRectList (rows);
        }
    }
    if (b.side >= 77.f && ! f.studio)
    {
        const float boltR = std::clamp (b.side * .018f, 2.2f, 12.f);
        const float inset = std::max (5.f, b.side * .052f);
        for (int i = 0; i < 4; ++i)
        {
            const float xx = i & 1 ? b.w - inset : inset;
            const float yy = i & 2 ? b.h - inset : inset;
            partImage (g, kit.screw, xx, yy, boltR);
        }
    }
    if (! b.full) return;
    for (float sign : { -1.f, 1.f })
    {
        const float nearX = b.cx + sign * b.tweeterRadius * 1.49f;
        const float farX = b.cx + sign * (b.w * .37f);
        const int x = juce::roundToInt (std::min (nearX, farX));
        const int w = juce::roundToInt (std::abs (farX - nearX));
        const int step = std::max (2, juce::roundToInt (b.tweeterRadius / 6));
        if (w < 6) continue;
        for (int i = -2; i <= 2; ++i)
        {
            const int y = juce::roundToInt (b.ty) + i * step;
            g.setColour (f.dark); g.fillRect (x, y, w, std::max (1, step - 1));
            g.setColour (f.shine.withAlpha (f.chrome ? .31f : .13f)); g.fillRect (x, y + step - 1, w, 1);
        }
    }
}

void drawSegments (juce::Graphics& g, const SpeakerKit& kit, const BoxGeometry& b,
                   float strength, SpeakerColour ink, bool asleep)
{
    const float radius = b.radius;
    const int stride = radius < 22 ? 8 : radius < 46 ? 4 : radius < 77 ? 2 : 1;
    const int count = (int) kit.segments.size() / stride;
    const int visible = asleep ? count : std::clamp (juce::roundToInt (count * strength), 0, count);
    if (visible <= 0) return;
    juce::Path arc;
    arc.preallocateSpace (visible * 14);
    const float r = radius * .841f;
    const auto halfStroke = std::max (.62f, radius * .024f);
    const float inner = r - halfStroke, outer = r + halfStroke;
    for (int i = 0; i < visible; ++i)
    {
        const auto& p = kit.segments[(size_t) (i * stride)];
        const auto& q = kit.segments[(size_t) (i * stride + stride - 1)];
        const float x = p.x0 + (q.x1 - p.x0) * (stride == 1 ? 1.f : .77f);
        const float y = p.y0 + (q.y1 - p.y0) * (stride == 1 ? 1.f : .77f);
        arc.addQuadrilateral (b.cx + inner * p.x0, b.cy + inner * p.y0, b.cx + outer * p.x0, b.cy + outer * p.y0,
                              b.cx + outer * x, b.cy + outer * y, b.cx + inner * x, b.cy + inner * y);
    }
    if (! asleep && kit.finish.neon && ! kit.finish.key && radius > 46)
    {
        g.setColour (ink.withMultipliedAlpha (.30f));
        g.strokePath (arc, juce::PathStrokeType (halfStroke * 1.6f));
    }
    g.setColour (ink);
    g.fillPath (arc);
}

void sideLights (juce::Graphics& g, const BoxGeometry& b, SpeakerColour colour, float power,
                 const SpeakerFinish& finish)
{
    const int steps = b.radius < 53 ? 12 : 24;
    const int n = std::clamp (juce::roundToInt (power * steps), 0, steps);
    if (n == 0) return;
    const float high = b.radius * 1.33f, gap = high / steps;
    const int base = juce::roundToInt (b.cy + high * .53f);
    const int w = std::clamp (juce::roundToInt (b.radius * .047f), 2, 24);
    const int height = std::max (1, juce::roundToInt (gap * .64f));
    const int left = juce::roundToInt (b.w * .067f) - w / 2;
    juce::RectangleList<int> lamps;
    for (int i = 0; i < n; ++i)
    {
        const int y = base - juce::roundToInt (i * gap) - height;
        lamps.addWithoutMerging ({ left, y, w, height });
        lamps.addWithoutMerging ({ b.w - left - w, y, w, height });
    }
    g.setColour (colour); g.fillRectList (lamps);
    if ((finish.neon || finish.glass || finish.chrome) && w >= 4 && height >= 3)
    {
        const int y = base - juce::roundToInt ((n - 1) * gap) - height;
        g.setColour (colour.interpolatedWith (finish.shine, .7f));
        g.fillRect (left, y, w, 1); g.fillRect (b.w - left - w, y, w, 1);
    }
}

// The model templates describe real baffle coordinates relative to the
// available cabinet. Texture resolution, lamp colours and motion do not
// depend on the selected aspect ratio.
float cabinetRatio (BoxModel model)
{
    switch (model)
    {
        case BoxModel::wood: case BoxModel::horn: return 201.f / 258.f;
        case BoxModel::monitor: return 247.f / 258.f;
        case BoxModel::tower: return 136.f / 270.f; // includes the plinth
        case BoxModel::sub: return 264.f / 258.f;
        case BoxModel::orb: return 240.f / 252.f;
        default: return 1.f;
    }
}

void fitModel (BoxModel m, BoxGeometry& b, BoxGeometry& aux, bool top)
{
    const float w = (float) b.w, h = (float) b.h;
    b.full = top && hasHighDriver (m) && b.side > 25;
    b.cx = .5f * w; b.tx = b.cx; b.tweeterRadius = 0;
    aux = {};
    switch (m)
    {
        case BoxModel::wood:
            b.cy = h * .661f; b.radius = .353f * w;
            b.tx = .69f * w; b.ty = .236f * h; b.tweeterRadius = .12f * w;
            aux = b; aux.cx = (b.full ? .365f : .5f) * w;
            aux.cy = b.ty; aux.radius = .188f * w;
            break;
        case BoxModel::monitor:
            b.cy = h * (b.full ? .655f : .5f); b.radius = w * (b.full ? .325f : .42f);
            b.ty = h * .198f; b.tweeterRadius = .108f * w;
            break;
        case BoxModel::tower:
            b.cy = h * (b.full ? .752f : .681f); b.radius = .30f * w;
            b.ty = h * .148f; b.tweeterRadius = .171f * w;
            aux = b; aux.cy = h * (b.full ? .404f : .299f);
            break;
        case BoxModel::sub: b.cy = .5f * h; b.radius = .451f * h; break;
        case BoxModel::orb: b.cy = .501f * h; b.radius = .326f * w; break;
        case BoxModel::horn:
            b.cy = (b.full ? .655f : .5f) * h; b.radius = (b.full ? .345f : .39f) * w;
            b.ty = .22f * h;
            break;
        case BoxModel::tape: b.cy = .5f * h; b.radius = b.side * .488f; break;
        default: break;
    }
}

void cabinetBolt (juce::Graphics& g, const SpeakerKit& kit, juce::Rectangle<float> panel)
{
    const float s = std::min (panel.getWidth(), panel.getHeight());
    if (s < 44 || kit.finish.studio) return;
    const float r = std::clamp (s * .019f, 1.8f, 9.f);
    panel.reduce (r * 2.5f, r * 2.5f);
    for (float x : { panel.getX(), panel.getRight() })
        for (float y : { panel.getY(), panel.getBottom() })
            partImage (g, kit.screw, x, y, r);
}

void veneer (juce::Graphics& g, const SpeakerKit& kit, juce::Rectangle<float> panel, bool wood)
{
    const auto& f = kit.finish;
    const float w = panel.getWidth(), h = panel.getHeight();
    const float edge = std::max (.68f, std::min (w, h) * .008f);
    const auto warm = juce::Colour (0xffb87c4e).interpolatedWith (f.rim, f.crt ? .8f : .15f);
    const auto border = wood ? warm : f.neon || f.crt ? f.lamp[1] : f.shine.interpolatedWith (f.rim, .51f);
    g.setColour (f.dark); g.fillRect (panel);
    g.setColour (border); g.drawRect (panel, edge);
    auto inner = panel.reduced (edge * 2.4f);
    if (inner.isEmpty()) return;
    if (wood)
    {
        // Deterministic longitudinal grain. The fibres bow around a knot
        // without moving or changing their random seed on a window resize.
        g.setColour (f.dark.interpolatedWith (warm, .43f)); g.fillRect (inner);
        juce::Graphics::ScopedSaveState grainClip (g);
        g.reduceClipRegion (inner.toNearestInt());
        const int lines = std::clamp ((int) w, 16, 270);
        for (int i = 0; i < lines; ++i)
        {
            const float t = (i + .5f) / lines;
            if (t > .125f && t < .875f) continue;
            const float start = inner.getX() + t * inner.getWidth();
            const float grain = std::sin (t * 277.f + 1.8f * std::sin (t * 113.f));
            g.setColour (grain > 0 ? warm.withAlpha (.15f + .44f * grain)
                                   : f.dark.withAlpha (.08f - .40f * grain));
            juce::Path line;
            line.startNewSubPath (start, inner.getY());
            for (int j = 1; j <= 16; ++j)
            {
                const float y = j / 16.f;
                const float warp = .004f * std::sin (y * 12.f + t * 26.f)
                                 + .016f / (1.f + squareValue ((y - .3f - t * .27f) * 22.f));
                line.lineTo (start + warp * w, inner.getY() + y * inner.getHeight());
            }
            g.strokePath (line, juce::PathStrokeType (std::max (.55f, .84f * w / lines)));
        }
        inner = panel.reduced (w * .087f, h * .043f);
    }
    else
    {
        g.setColour (f.rim.withMultipliedBrightness (.58f)); g.fillRect (inner);
        inner.reduce (edge * 1.5f, edge * 1.5f);
    }
    const auto textile = wood ? f.face.interpolatedWith (f.dark, .46f).interpolatedWith (warm, .038f) : f.face;
    g.setColour (textile); g.fillRect (inner);
    if (w > 65.f && ! f.studio)
    {
        const float step = std::max (f.pixel ? 4.f : 3.f, h / 90.f);
        for (float y = inner.getY(); y < inner.getBottom() - step; y += step)
        {
            g.setColour (f.dark.withAlpha (wood ? .22f : .36f));
            g.fillRect (inner.getX(), y, inner.getWidth(), step * .45f);
        }
    }
    g.setColour (f.shine.withAlpha (f.chrome || f.glass || f.luna ? .44f : .19f));
    g.fillRect (inner.getX(), inner.getY(), inner.getWidth(), edge);
    g.fillRect (inner.getX(), inner.getY(), edge, inner.getHeight());
    g.setColour (f.dark); g.drawRect (inner, edge * .64f);
    cabinetBolt (g, kit, panel);
}

void flaredGuide (juce::Graphics& g, juce::Rectangle<float> mouth, const SpeakerFinish& f, bool brass)
{
    if (mouth.isEmpty()) return;
    const auto bright = brass ? juce::Colour (0xfff5c378).interpolatedWith (f.shine, f.crt ? .68f : .10f) : f.rim;
    const auto black = brass ? f.dark.interpolatedWith (bright, .145f) : f.dark;
    const auto span = mouth.getHeight();
    g.setColour (f.dark); g.fillRect (mouth.expanded (std::max (1.f, span * .05f)));
    // Four individually lit folds meet a recessed throat. This is rendered
    // once in the baffle cache, not as a per-frame shader.
    const int n = std::clamp ((int) (span * .46f), 5, 94);
    for (int i = 0; i < n; ++i)
    {
        const float t = (float) i / n;
        const float light = (1.f - t) * (brass ? 1.f : .51f);
        auto r = mouth.reduced (mouth.getWidth() * .356f * t, span * .396f * t);
        const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
        g.setColour (black.interpolatedWith (bright, light * .72f)); g.fillRect (r);
        const float stroke = std::max (1.1f, span / n);
        g.setColour (black.interpolatedWith (bright, light * .95f));
        g.fillRect (x, y + h - stroke, w, stroke);
        g.setColour (black.interpolatedWith (bright, light * .56f));
        g.fillRect (x, y, w, stroke);
        g.setColour (black.interpolatedWith (bright, light));
        g.fillRect (x + w - stroke, y, stroke, h);
    }
    if (brass)
    {
        g.setColour (f.dark.interpolatedWith (bright, .10f));
        g.fillRect (mouth.reduced (mouth.getWidth() * .35f, span * .385f));
        g.setColour (bright); g.drawRect (mouth, std::max (.75f, span * .032f));
    }
}

void glassArc (juce::Graphics& g, float x, float y, float r, float start, float stop, float pen, SpeakerColour c)
{
    juce::Path p;
    p.addCentredArc (x, y, r, r, 0, start * speakerTau, stop * speakerTau, true);
    g.setColour (c);
    g.strokePath (p, juce::PathStrokeType (std::max (.7f, pen)));
}

void sphereCase (juce::Graphics& g, const BoxGeometry& b, const SpeakerFinish& f)
{
    const float x = b.cx, rad = .483f * b.w, y = rad + .011f * b.h;
    const auto shell = f.shine.interpolatedWith (f.lamp[1], .35f);
    const float edge = std::max (1.f, rad * .016f);
    g.setColour (f.rim);
    g.fillRect (x - .24f * rad, y + .61f * rad, rad * .48f, rad * .41f);
    g.setColour (f.shine.withAlpha (.66f));
    g.fillRect (x - .20f * rad, y + .73f * rad, edge * 2, rad * .27f);
    g.setColour (f.shine.interpolatedWith (f.rim, .26f));
    g.fillRect (x - .68f * rad, b.h * .949f, rad * 1.36f, b.h * .046f);
    g.setColour (f.rim); g.fillRect (x - .68f * rad, b.h * .979f, rad * 1.36f, b.h * .019f);
    disc (g, x, y, rad, shell.withAlpha (f.key ? .24f : .17f));
    ringLine (g, x, y, rad, edge, shell);
    ringLine (g, x, y, rad * .927f, edge * .62f, shell.withAlpha (.43f));
    glassArc (g, x, y, rad * .948f, -.19f, .003f, edge * 1.73f, f.shine);
    glassArc (g, x, y, rad * .889f, -.171f, -.105f, edge, f.shine.withAlpha (.68f));
    glassArc (g, x, y, rad * .96f, .72f, .74f, edge, f.shine);
    if (b.side > 80)
    {
        g.setColour (f.shine.withAlpha (.4f));
        g.fillEllipse (x + .50f * rad, y - .74f * rad, rad * .11f, rad * .047f);
    }
}

void subGuard (juce::Graphics& g, const BoxGeometry& b, const SpeakerFinish& f)
{
    const float top = b.cy - b.radius, high = b.radius * 2;
    const float width = std::max (2.f, b.radius * .115f);
    for (float side : { -1.f, 1.f })
    {
        const float x = b.cx + side * b.radius * .478f - .5f * width;
        g.setColour (f.dark.withAlpha (.83f));
        g.fillRect (x + width * .35f, top + width * .13f, width, high);
        g.setColour (f.dark); g.fillRect (x - .5f, top, width + 1.f, high);
        g.setColour (f.rim.withMultipliedBrightness (.74f)); g.fillRect (x + .10f * width, top, width * .74f, high);
        g.setColour (f.shine.withAlpha (.77f)); g.fillRect (x + .16f * width, top, width * .23f, high);
        g.setColour (f.groove.withAlpha (.80f)); g.fillRect (x + .69f * width, top, width * .25f, high);
        if (width > 4)
            for (float y : { top, top + high - width * .45f })
            {
                g.setColour (f.dark); g.fillRect (x - 1.f, y, width + 2.f, width * .47f);
                g.setColour (f.rim); g.fillRect (x - 1.f, y, width + 2.f, 1.f);
            }
    }
}

void paintModelCabinet (juce::Graphics& g, BoxModel model, const BoxGeometry& b, const SpeakerKit& kit)
{
    const auto& f = kit.finish;
    const float w = (float) b.w, h = (float) b.h;
    juce::Rectangle<float> panel (0, 0, w, h);
    switch (model)
    {
        case BoxModel::monitor:
            veneer (g, kit, panel, false);
            if (b.full)
            {
                g.setColour (f.dark); g.fillRect (.113f * w, .045f * h, .774f * w, .307f * h);
                flaredGuide (g, { .208f * w, .08f * h, .584f * w, .234f * h }, f, false);
            }
            break;
        case BoxModel::tower:
            veneer (g, kit, { .08f * w, 0, .84f * w, .968f * h }, true);
            g.setColour (f.rim); g.fillRect (0.f, .967f * h, w, .033f * h);
            g.setColour (f.shine); g.fillRect (0.f, .967f * h, w, std::max (1.f, .008f * h));
            break;
        case BoxModel::sub:
            veneer (g, kit, panel, false);
            if (w > 95)
            {
                // Kept behind the moving drivers, so the fine mesh never
                // aliases against the paper ridges during a bass transient.
                const float offset = std::max (3.f, w / 70.f);
                g.setColour (f.rim.withAlpha (.12f));
                for (float i = .055f * w; i < w * .955f; i += offset)
                    for (float dir : { -1.f, 1.f })
                    {
                        const float length = std::min (.9f * h, i - .045f * w);
                        g.drawLine (i, h * .50f - length * .5f * dir, i - length, h * .50f + length * .5f * dir, .7f);
                    }
            }
            break;
        case BoxModel::orb: sphereCase (g, b, f); break;
        case BoxModel::horn: case BoxModel::wood: veneer (g, kit, panel, true); break;
        case BoxModel::classic: drawCabinet (g, b, kit); break;
        case BoxModel::tape: break;
    }
}

} // namespace

struct StereoSpeakersModule::Speakers
{
    SpeakerKit kit;
    std::array<SpeakerMotion, 2> motion;
    BoxModel model = BoxModel::classic;
    float reel = 0.f;
    int orientation = 0, colourMode = 0;
    float travel = 1.f, light = 1.f, response = 1.f, gain = 1.f, gap = .09f;
    bool cabinet = true, tweeter = true, meters = true, ring = true, badges = true;
    SpeakerImage chassis;
    BoxGeometry box, aux;

    bool rails() const
    {
        return meters && cabinet && model == BoxModel::classic && box.side >= 86.f;
    }

    void prepareBox (int w, int h)
    {
        const bool stale = box.w != w || box.h != h || kit.mode != colourMode || kit.dyeModel != model ||
            kit.generation != PinkXP::getAppearanceGeneration() || kit.finish.skin != PinkXP::getCurrentSkin()
            || kit.finish.variant != PinkXP::getSkinVariant (kit.finish.skin)
            || kit.finish.key != PinkXP::isChromaKeySkin();
        if (! stale && chassis.isValid()) return;
        box.fit (w, h, tweeter, cabinet, meters);
        aux = {};
        if (model != BoxModel::classic) fitModel (model, box, aux, tweeter);
        kit.update (juce::roundToInt (box.radius * 2.f), colourMode, model);
        const auto& f = kit.finish;
        // L and R share this fixed baffle. Limit the working surface in
        // wall-sized windows without limiting the user's actual window size.
        const float scale = std::min (1.f, 1100.f / (float) std::max (w, h));
        const int sw = std::max (1, juce::roundToInt (w * scale));
        const int sh = std::max (1, juce::roundToInt (h * scale));
        chassis = SpeakerImage (SpeakerImage::ARGB, sw, sh, true, juce::SoftwareImageType());
        juce::Graphics g (chassis);
        g.addTransform (juce::AffineTransform::scale (sw / (float) w, sh / (float) h));
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        if (cabinet) paintModelCabinet (g, model, box, kit);
        if (box.full && model == BoxModel::horn)
            flaredGuide (g, { w * .11f, h * .084f, w * .78f, h * .27f }, f, true);
        else if (box.full)
            partImage (g, kit.treble, box.tx, box.ty, box.tweeterRadius);
        if (aux.radius > 0)
        {
            partImage (g, kit.basket, aux.cx, aux.cy, aux.radius);
            if (ring && ! f.key) drawSegments (g, kit, aux, 1.f, f.idle, true);
        }
        partImage (g, kit.basket, box.cx, box.cy, box.radius);
        if (ring && ! f.key) drawSegments (g, kit, box, 1.f, f.idle, true);
        if (rails() && ! f.key) sideLights (g, box, f.idle, 1.f, f);
    }

    void paintOne (juce::Graphics& g, int index, int x, int y) const
    {
        const auto& f = kit.finish;
        const auto& s = motion[(size_t) index];
        const auto lamp = f.lamp[(size_t) index];
        const float h = unitValue (s.treble * light);
        const auto active = f.idle.interpolatedWith (lamp, unitValue (h * 1.72f + s.level * light * .83f));
        const float r = box.radius, cx = box.cx, cy = box.cy;
        const float z = std::clamp (travel * (s.position + .055f * s.lagWave), -.24f, 1.72f);
        juce::Graphics::ScopedSaveState local (g);
        g.setOrigin (x, y);
        g.reduceClipRegion (0, 0, box.w, box.h);
        g.setColour (juce::Colours::white);
        if (chassis.getWidth() == box.w && chassis.getHeight() == box.h)
            g.drawImageAt (chassis, 0, 0);
        else g.drawImage (chassis, juce::Rectangle<float> (0.f, 0.f, (float) box.w, (float) box.h),
                          juce::RectanglePlacement::stretchToFit);

        // High-frequency transients open the ring clockwise. A quiet
        // channel has no bright segments even if the opposite channel clips.
        if (ring && s.level + h > .001f && light > 0)
        {
            const float fraction = unitValue ((.63f * s.level + .68f * h) * light);
            drawSegments (g, kit, box, fraction, active, false);
            if (aux.radius > 0)
                drawSegments (g, kit, aux, model == BoxModel::wood ? unitValue (s.middle * light) : fraction, active, false);
            if (box.full && model != BoxModel::horn)
                ringLine (g, box.tx, box.ty, box.tweeterRadius * .636f,
                          std::max (.78f, box.tweeterRadius * .058f), active);
        }
        if (rails() && light > 0)
            sideLights (g, box, lamp, unitValue (s.level * light), f);
        if (model == BoxModel::orb && cabinet && meters && s.level * light > .001f)
            glassArc (g, cx, .483f * box.w + .011f * box.h, box.w * .447f,
                      .49f - .237f * unitValue (s.level * light * 1.2f), .49f, .012f * box.w, lamp);

        // Perspective increases from the outer paper edge to the dust cap.
        // The fixed rubber roll remains seated at all excursions.
        const auto& dye = kit.colouredPaper[(size_t) index];
        auto cone = [&] (const BoxGeometry& b, float excursion, const SpeakerImage& texture)
        {
            const float paper = b.radius * (.661f + .035f * excursion);
            const float cap = b.radius * (.299f + .073f * excursion);
            const float hubY = b.cy - .009f * b.radius * excursion;
            partImage (g, texture, b.cx, b.cy - b.radius * .003f * excursion, paper);
            disc (g, b.cx, hubY, cap + b.radius * .037f, f.dark);
            if (ring)
                ringLine (g, b.cx, hubY, cap + b.radius * .017f, std::max (.65f, b.radius * .0105f), active);
            partImage (g, kit.dust, b.cx, hubY, cap);
        };
        cone (box, z, dye.isValid() ? dye : kit.paper);
        if (aux.radius > 0) cone (aux, model == BoxModel::wood ? travel * s.middle : z, kit.paper);
        if (model == BoxModel::sub && cabinet) subGuard (g, box, f);

        if (badges && r >= 27.f)
        {
            const float height = std::clamp (r * .105f, 7.f, 32.f);
            const auto rect = SpeakerRect (0, 0, (int) std::ceil (height * 1.6f), (int) std::ceil (height + 5))
                                 .withCentre ({ juce::roundToInt (cx), juce::roundToInt (cy) });
            PinkXP::drawCachedText (g, index ? "R" : "L", rect, juce::Justification::centred,
                                    height, juce::Font::bold, f.dark, true);
        }
        if (f.crt && ! f.key && box.side >= 90.f)
        {
            g.setColour (f.dark.withAlpha (.135f));
            juce::RectangleList<int> scan;
            const int pitch = std::max (3, (int) box.side / 120);
            for (int row = pitch; row < box.h - 2; row += pitch)
                scan.addWithoutMerging ({ 2, row, box.w - 4, 1 });
            g.fillRectList (scan);
        }
    }

    void paintTape (juce::Graphics& g, SpeakerRect bounds, bool vertical)
    {
        // Keep a single chassis and two independent drive units. In a
        // portrait window the deck stays upright between the two drivers.
        const float w = vertical ? 204.f : 546.f, h = vertical ? 588.f : 246.f;
        const float scale = std::min (bounds.getWidth() / w, bounds.getHeight() / h);
        const float left = bounds.getCentreX() - .5f * w * scale;
        const float top = bounds.getCentreY() - .5f * h * scale;
        const int side = std::max (2, juce::roundToInt (174.f * scale));
        prepareBox (side, side);
        const auto& f = kit.finish;
        g.setImageResamplingQuality (f.pixel ? juce::Graphics::lowResamplingQuality :
                                              juce::Graphics::mediumResamplingQuality);
        {
            juce::Graphics::ScopedSaveState layer (g);
            g.addTransform (juce::AffineTransform::scale (scale).translated (left, top));
            const float x = w * .5f, y = vertical ? 314.f : 149.f;
            auto rect = [&] (SpeakerColour c, float px, float py, float width, float height)
            {
                g.setColour (c);
                g.fillRect (px, py, width, height);
            };
            const auto aluminium = f.shine.interpolatedWith (f.rim, .36f);
            const float handle = x * .53f;
            for (float post : { x - handle, x + handle - 14.f })
            {
                rect (f.rim, post, 9, 14, 37);
                rect (aluminium, post, 10, 10, 31);
                rect (f.shine, post, 10, 2, 31);
            }
            rect (aluminium, x - handle, 1, handle * 2, 13);
            rect (f.shine, x - handle, 0, handle * 2, 3);
            rect (f.rim, x - handle, 12, handle * 2, 3);
            veneer (g, kit, { 0, 41, w, h - 42 }, false);
            rect (f.dark, x - 80, y - 42, 160, 97);
            g.setColour (f.rim); g.drawRect (x - 80, y - 42, 160.f, 97.f, 2.f);
            rect (f.face, x - 76, y - 38, 152, 89);
            rect (aluminium, x - 73, y - 26, 146, 52);
            rect (f.shine, x - 73, y - 26, 146, 2);
            rect (f.rim, x - 73, y + 23, 146, 3);
            for (float px : { x - 68.f, x + 68.f })
                for (float py : { y - 31.f, y + 44.f })
                    partImage (g, kit.screw, px, py, 3.6f);
            for (int k = 0; k < 2; ++k)
            {
                const float cx = x + (k == 0 ? -35.f : 35.f);
                disc (g, cx, y, 20, f.dark);
                ringLine (g, cx, y, 13, 4, f.shine);
                disc (g, cx, y, 5, f.rim);
                for (int i = 0; i < 3; ++i)
                {
                    const float a = i * (speakerTau / 3) + reel;
                    g.drawLine (cx, y, cx + std::cos (a) * 12.f, y + std::sin (a) * 12.f, 3.f);
                }
            }
            // LED scale above the deck. One row for each independent channel.
            rect (f.dark, x - 76, y - 87, 152, 26);
            for (int k = 0; k < 2; ++k)
            {
                const int n = meters ? juce::roundToInt (unitValue (motion[k].level * light) * 36.f) : 0;
                for (int i = 0; i < 36; ++i)
                {
                    const float high = (i % 3) == 0 ? 9.f : 5.f;
                    rect (i < n ? f.lamp[k] : f.idle, x - 71.f + i * 4.f, y - 75.f + k * 11.f - high, 2.f, high);
                }
            }
            for (int i = 0; i < 6; ++i)
            {
                const float px = x - 72.f + i * 24.f;
                rect (f.dark, px, y + 63, 23, 16);
                rect (i == 0 ? f.lamp[1] : aluminium, px, y + 64, 21, 12);
                rect (f.shine, px, y + 64, 21, 2);
                rect (f.rim, px, y + 74, 21, 3);
            }
        }
        const float offset = 176.f + (gap - .09f) * 28.f;
        for (int k = 0; k < 2; ++k)
        {
            const float d = k ? offset : -offset;
            const float x = w * .5f + (vertical ? 0.f : d);
            const float y = (vertical ? 314.f + d : 143.f);
            paintOne (g, k, juce::roundToInt (left + x * scale) - side / 2,
                            juce::roundToInt (top + y * scale) - side / 2);
        }
    }
};

StereoSpeakersModule::StereoSpeakersModule (AnalyserHub& h)
    : LiveVisualModule (ModuleType::stereoSpeakers, h), speakers (std::make_unique<Speakers>())
{
}
StereoSpeakersModule::~StereoSpeakersModule() = default;

void StereoSpeakersModule::advanceVisual (float dt)
{
    auto& s = *speakers;
    s.motion[0].tick (drive().left, dt, s.gain, s.response);
    s.motion[1].tick (drive().right, dt, s.gain, s.response);
    if (s.model == BoxModel::tape && drive().level > .01f)
        s.reel = std::fmod (s.reel + std::min (dt, .1f) * 2.7f, speakerTau);
}

void StereoSpeakersModule::paintContent (juce::Graphics& g, SpeakerRect bounds)
{
    if (bounds.isEmpty()) return;
    auto& s = *speakers;
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (bounds);
    const bool vertical = s.orientation == 2 || (s.orientation == 0 &&
        bounds.getHeight() > bounds.getWidth() * (s.model == BoxModel::tower ? 1.98f : 1.f));
    const int along = vertical ? bounds.getHeight() : bounds.getWidth();
    const int across = vertical ? bounds.getWidth() : bounds.getHeight();
    const int size = std::min (along / 2, across);
    const int pad = size < 64 ? 0 : std::max (1, juce::roundToInt (size * .032f));
    const int gap = juce::roundToInt (s.gap * size);
    const int cell = (along - 2 * pad - gap) / 2;
    const int shortAxis = across - 2 * pad;
    const int w = vertical ? shortAxis : cell;
    const int h = vertical ? cell : shortAxis;
    if (PinkXP::isGreenScreenBackdrop())
    {
        g.setColour (PinkXP::chromaKeyGreen()); g.fillRect (bounds);
    }
    else if (! PinkXP::isTransparentBackdrop())
    {
        const auto ink = juce::Colour (0xff05050e).interpolatedWith (PinkXP::dark, .10f);
        g.setColour (ink); g.fillRect (bounds);
    }
    if (w < 6 || h < 6) return;
    if (s.model == BoxModel::tape && s.cabinet)
    {
        s.paintTape (g, bounds.reduced (pad), vertical);
        return;
    }
    const int limit = juce::roundToInt (std::min (w, h) * 1.72f);
    int boxW = std::min (w, limit), boxH = std::min (h, limit);
    int stride = cell + gap;
    if (s.model != BoxModel::classic)
    {
        const float ratio = cabinetRatio (s.model);
        boxW = std::min (w, juce::roundToInt (h * ratio));
        boxH = std::min (h, juce::roundToInt (boxW / ratio));
        if (boxW < 4 || boxH < 4) return;
        const int length = vertical ? boxH : boxW;
        const float space = s.model == BoxModel::tower ? .18f : .09f;
        stride = std::min (cell + gap, juce::roundToInt (length * (1.f + space)) + gap);
    }
    s.prepareBox (boxW, boxH);
    g.setImageResamplingQuality (s.kit.finish.pixel ? juce::Graphics::lowResamplingQuality :
                                                      juce::Graphics::mediumResamplingQuality);
    const int x = bounds.getX() + pad + (w - boxW + (vertical ? 0 : cell + gap - stride)) / 2;
    const int y = bounds.getY() + pad + (h - boxH + (vertical ? cell + gap - stride : 0)) / 2;
    s.paintOne (g, 0, x, y);
    s.paintOne (g, 1, x + (vertical ? 0 : stride), y + (vertical ? stride : 0));
}

void StereoSpeakersModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("speakerModel", "Speaker model",
        { "Classic pair", "Wood Hi-Fi", "Studio monitors", "Boombox",
          "Floorstanders", "Car subwoofers", "Millennium spheres", "Vintage horns" }).in ("Cabinets"));
    out.push_back (ParamDef::slider ("speakerGain", "Speaker sensitivity", .25, 2.5, .05, "x",
        "Changes visual response only. Each cabinet follows its own channel.").in ("Speaker motion"));
    out.push_back (ParamDef::slider ("speakerTravel", "Cone travel", 0, 160, 5, "%",
        "Bass pushes the cones. Reduce travel to keep the cabinets still while the lights respond.").in ("Speaker motion"));
    out.push_back (ParamDef::slider ("speakerReturn", "Suspension time", .55, 1.8, .05, "x",
        "Shorter travel time gives a tighter return after a hit.").in ("Speaker motion"));
    out.push_back (ParamDef::choice ("speakerLayout", "Cabinet layout", { "Auto", "Side by side", "Stacked" },
        "Auto stacks the left channel above the right in portrait windows.").in ("Cabinets"));
    out.push_back (ParamDef::slider ("speakerGap", "Cabinet gap", 0, 30, 1, "%").in ("Cabinets"));
    out.push_back (ParamDef::toggle ("speakerBody", "Show cabinets").in ("Cabinets"));
    out.push_back (ParamDef::toggle ("speakerTreble", "Show tweeters").in ("Cabinets")
                   .when ([this] { return hasHighDriver (speakers->model); }));
    out.push_back (ParamDef::toggle ("speakerLabels", "L / R badges").in ("Cabinets"));
    out.push_back (ParamDef::choice ("speakerColours", "Speaker lights",
        { "Dual Accent", "Theme", "Swap accents", "Single colour" }).in ("Lighting"));
    out.push_back (ParamDef::slider ("speakerLight", "Light sensitivity", 0, 180, 5, "%").in ("Lighting"));
    out.push_back (ParamDef::toggle ("speakerRing", "Treble rings",
        "High frequencies brighten each ring independently.").in ("Lighting"));
    out.push_back (ParamDef::toggle ("speakerMeters", "Side level lights").in ("Lighting")
                   .when ([this] { return speakers->cabinet && (speakers->model == BoxModel::classic ||
                       speakers->model == BoxModel::orb || speakers->model == BoxModel::tape); }));
}
double StereoSpeakersModule::getParamValue (const juce::String& id) const
{
    const auto& s = *speakers;
    if (id == "speakerModel") return (int) s.model;
    if (id == "speakerGain") return s.gain;
    if (id == "speakerTravel") return s.travel * 100.f;
    if (id == "speakerReturn") return s.response;
    if (id == "speakerLayout") return s.orientation;
    if (id == "speakerGap") return s.gap * 100.f;
    if (id == "speakerBody") return s.cabinet;
    if (id == "speakerTreble") return s.tweeter;
    if (id == "speakerLabels") return s.badges;
    if (id == "speakerColours") return s.colourMode;
    if (id == "speakerLight") return s.light * 100.f;
    if (id == "speakerRing") return s.ring;
    if (id == "speakerMeters") return s.meters;
    return 0;
}
void StereoSpeakersModule::setParamValue (const juce::String& id, double value)
{
    if (! std::isfinite (value)) return;
    auto& s = *speakers;
    const bool on = value >= .5;
    const auto x = (float) value;
    if (id == "speakerModel") s.model = (BoxModel) juce::roundToInt (std::clamp (x, 0.f, 7.f));
    else if (id == "speakerGain") s.gain = std::clamp (x, .25f, 2.5f);
    else if (id == "speakerTravel") s.travel = .01f * std::clamp (x, 0.f, 160.f);
    else if (id == "speakerReturn") s.response = std::clamp (x, .55f, 1.8f);
    else if (id == "speakerLayout") s.orientation = juce::roundToInt (std::clamp (x, 0.f, 2.f));
    else if (id == "speakerGap") s.gap = .01f * std::clamp (x, 0.f, 30.f);
    else if (id == "speakerLabels") s.badges = on;
    else if (id == "speakerColours") s.colourMode = juce::roundToInt (std::clamp (x, 0.f, 3.f));
    else if (id == "speakerLight") s.light = .01f * std::clamp (x, 0.f, 180.f);
    else
    {
        if (id == "speakerBody") s.cabinet = on;
        else if (id == "speakerTreble") s.tweeter = on;
        else if (id == "speakerRing") s.ring = on;
        else if (id == "speakerMeters") s.meters = on;
        else return;
        s.chassis = {};
    }
    repaint();
}
