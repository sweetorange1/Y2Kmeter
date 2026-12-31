#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/StereoSpeakersModule.h"
#include "source/ui/modules/MillenniumReadout.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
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
using SpeakerPalette = y2k::palette::PaletteId;
constexpr float speakerTau = juce::MathConstants<float>::twoPi;

// These ordinals are saved in presets. Missing speakerModel keeps the
// original two cabinets, including the user's existing motion settings.
enum class BoxModel { classic, wood, monitor, tape, tower, sub, orb, horn };
enum class Driver { automatic, silk, ivory, studio, chrome, carbon, honeycomb, crystal, coaxial };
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
    bool device = PinkXP::isMillenniumSkin (skin);
    bool key = PinkXP::isChromaKeySkin();
    SpeakerPalette palette = SpeakerPalette::theme;
    SpeakerColour dark, face, groove, rim, shine, idle;
    std::array<SpeakerColour, 2> lamp;
    std::array<juce::PixelARGB, 256> tone;

    bool mapped() const noexcept { return palette != SpeakerPalette::theme; }
    SpeakerColour sample (float t) const noexcept
    {
        return y2k::palette::samplePalette (palette, t, false);
    }

    explicit SpeakerFinish (int colourMode, SpeakerPalette map = SpeakerPalette::theme) : palette (map)
    {
        // The hardware keeps its tonal range even on a white desktop.
        // Both the metal tint and the lamps follow the active chart palette.
        auto steel = PinkXP::chartAnchor.interpolatedWith (PinkXP::content, .47f);
        if (crt) steel = PinkXP::chartAnchor;
        if (mapped()) steel = sample (.56f);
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
        if (mapped())
        {
            left = sample (colourMode == 1 ? .68f : .40f);
            right = sample (.83f);
        }
        if (colourMode == 2) std::swap (left, right);
        if (colourMode == 3 || (crt && ! mapped())) left = right;
        for (int k = 0; k < 2; ++k)
        {
            auto c = k == 0 ? left : right;
            c = c.withBrightness (std::max (c.getBrightness(), palette == SpeakerPalette::mono ? .56f : .94f));
            lamp[k] = c.interpolatedWith (shine, neon ? .08f : .16f);
        }
        for (int i = 0; i < 256; ++i)
        {
            float t = i / 255.f;
            if (pixel) t = std::round (t * 24.f) / 24.f;
            if (crt) t = t * .85f;
            auto c = t < .5f ? dark.interpolatedWith (rim, t * 2.f)
                             : rim.interpolatedWith (shine, t * 2.f - 1.f);
            if (mapped())
            {
                // The same map affects the lathed metal, domes, cabinet
                // hardware and original cones, even when the LEDs are off.
                auto reflection = sample (std::sqrt (t));
                reflection = reflection.withBrightness (unitValue (1.55f * t));
                c = c.interpolatedWith (reflection, .66f * unitValue ((1.f - t) * 4.f));
            }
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


// The eight driver templates change diaphragm relief and the dust cap's
// profile independently of the cabinet, tweeter and grille. These functions
// are only called when creating a texture, never on a normal audio frame.
float capRatio (Driver driver)
{
    constexpr std::array<float, 9> ratio { .299f, .336f, .293f, .319f, .422f, .284f, .250f, .293f, .431f };
    return ratio[(size_t) driver];
}

SpeakerColour driverPigment (Driver driver, const SpeakerFinish& f, int channel)
{
    const auto lamp = f.lamp[(size_t) channel];
    if (driver == Driver::studio) return lamp;
    constexpr std::array<juce::uint32, 9> dyes {
        0xff777583, 0xff645c73, 0xfff9dca5, 0xfff67fa7, 0xffc6d8eb,
        0xff777a94, 0xffd19251, 0xff90ebff, 0xffffcb80
    };
    const auto pigment = juce::Colour (dyes[(size_t) driver]);
    if (f.palette == SpeakerPalette::mono) return pigment.withSaturation (0);
    if (f.mapped()) return pigment.interpolatedWith (f.sample (.69f), .65f);
    if (f.crt) return pigment.interpolatedWith (f.shine, .78f);
    return pigment.interpolatedWith (f.rim, f.neon || f.luna ? .18f : .055f);
}

float honeycombAt (float x, float y)
{
    // The nearest hexagon is in one of the two neighbouring staggered
    // rows. The second bevel makes its lower edge reflect the key light.
    constexpr float dy = .8660254f;
    const int row = (int) std::floor (y / dy);
    float d = 1.f;
    for (int j = row; j <= row + 1; ++j)
    {
        const float px = x - .5f * (j & 1);
        const float dx = std::abs (px - std::round (px));
        const float dist = std::max (dx, .5f * dx + dy * std::abs (y - j * dy));
        d = std::min (d, dist);
    }
    return .08f + .80f * unitValue ((d - .34f) * 9.f) + .11f * unitValue (1.f - std::abs (d - .38f) * 28.f);
}

float diaphragmAt (Driver driver, float x, float y, float r, bool compact)
{
    const float radial = std::sqrt (squareValue (x + .08f) + squareValue (y + .095f));
    const float ridge = unitValue (1.f - 2.92f * std::abs (radial - .68f));
    const float roll = unitValue ((1.f - r) * 5.5f) * unitValue ((r - .19f) * 5.4f);
    const float depth = unitValue (.32f + .52f * ridge - .135f * (x + y));
    float value = depth;
    switch (driver)
    {
        case Driver::silk:
        {
            const float rib = std::cos ((compact ? 15.f : 27.f) * speakerTau * r);
            value = .048f + .69f * depth + .108f * rib - .058f * rib * rib;
            break;
        }
        case Driver::ivory:
        {
            const float crease = unitValue (5.f * std::cos (9.f * speakerTau * r) - 3.86f);
            value = .29f + .55f * depth - crease * .30f + .03f * std::sin (r * 243.f);
            break;
        }
        case Driver::studio:
            value = .062f + .767f * depth + .12f * unitValue (1.f - 18.f * std::abs (r - .79f));
            break;
        case Driver::chrome:
        {
            const float a = std::atan2 (y, x);
            const float polished = .34f * std::cos (3.f * a - .67f) + .11f * std::sin (7.f * a + r);
            value = .61f + polished + .077f * std::cos (r * 430.f) + .11f * ridge;
            break;
        }
        case Driver::carbon:
        {
            // Twill rotates 43 degrees. Crossed strips alternately occlude
            // each other and catch the light at different angles.
            const float density = compact ? 8.2f : 13.5f;
            const float u = (.73f * x + .682f * y) * density;
            const float v = (.73f * y - .682f * x) * density;
            const float i = std::floor (u), j = std::floor (v);
            const bool crossing = ((int) (i + j) & 1) != 0;
            const float strand = crossing ? u - i : v - j;
            const float over = unitValue (1.f - 2.f * std::abs (strand - .44f));
            value = (.11f + .82f * over) * (crossing ? .40f : 1.f) * (.41f + .65f * depth);
            break;
        }
        case Driver::honeycomb:
        {
            const float density = compact ? 6.8f : 9.4f;
            value = honeycombAt (x * density, y * density) * (.21f + .94f * depth);
            break;
        }
        case Driver::crystal:
        {
            const float a = std::atan2 (y, x) * 14.f;
            const float facet = unitValue (4.6f * std::cos (a + .23f) - 2.86f);
            value = .19f + .66f * depth + .27f * facet
                  + .18f * specular8 (1.f - std::abs (x + y + .34f) * 2.f);
            break;
        }
        case Driver::coaxial:
            value = .10f + .42f * depth + .36f * unitValue (1.f - std::abs (r - .735f) * 9.f);
            break;
        default: break;
    }
    return .018f + value * roll;
}

float driverSurface (Driver driver, SpeakerPart part, float x, float y, float r,
                     bool compact, const SpeakerFinish& f)
{
    if (part == SpeakerPart::paper) return diaphragmAt (driver, x, y, r, compact);
    const float dome = domeAt (x, y, r, f);
    if (driver == Driver::coaxial)
    {
        if (r > .86f) return .08f;
        if (r > .785f) return .82f - .11f * (x + y);
        if (r > .56f) return .15f - .09f * y;
        if (r > .51f || (r > .40f && r < .448f)) return .72f - .13f * (x + y);
        return .14f + .67f * domeAt (x / .51f, y / .51f, r / .51f, f);
    }
    if (driver == Driver::silk) return .04f + .58f * dome;
    if (driver == Driver::carbon) return .026f + .98f * dome;
    if (driver == Driver::chrome) return .05f + dome + .17f * specular8 (1.f - std::abs (x + y + .40f));
    return .022f + dome * 1.2f;
}

SpeakerImage makePart (SpeakerPart part, int side, const SpeakerFinish& finish,
                       SpeakerColour pigment = juce::Colours::transparentBlack,
                       Driver driver = Driver::automatic)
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
            float t = unitValue (k / (driver == Driver::automatic ? 94.f : 255.f));
            if (finish.pixel) t = std::round (t * 15.f) / 15.f;
            auto c = t < .8f ? finish.dark.interpolatedWith (pigment, t * 1.2f)
                             : pigment.interpolatedWith (finish.shine, (t - .8f) * (driver == Driver::automatic ? 1.6f : 4.7f));
            if (finish.mapped())
            {
                auto mapped = finish.sample (t);
                mapped = mapped.withBrightness (unitValue (t * 1.22f));
                c = c.interpolatedWith (mapped, .65f * unitValue ((1.f - t) * 5.f));
            }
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
            const float level = driver == Driver::automatic
                ? partAt (part, x, y, r, finish)
                : driverSurface (driver, part, x, y, r, side <= 150, finish);
            dst[col] = table[(size_t) (unitValue (level) * 255.f + .5f)];
            if (driver == Driver::crystal && part == SpeakerPart::paper)
                dst[col].multiplyAlpha ((int) (155.f + unitValue (level) * 100.f));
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
    Driver material = Driver::automatic;
    std::array<SpeakerImage, 2> colouredPaper, colouredCap;
    struct Segment { float x0, y0, x1, y1; };
    std::array<Segment, 112> segments {};

    void update (int diameter, int colourMode, BoxModel model, Driver driver, SpeakerPalette map)
    {
        const int size = diameter < 145 ? 192 : diameter < 325 ? 384 : diameter < 585 ? 640 : 896;
        const auto skin = PinkXP::getCurrentSkin();
        const auto revision = PinkXP::getAppearanceGeneration();
        const bool same = bucket == size && generation == revision && mode == colourMode && finish.palette == map && finish.skin == skin
            && finish.variant == PinkXP::getSkinVariant (skin) && finish.key == PinkXP::isChromaKeySkin();
        const bool sameDriver = same && material == driver && (driver != Driver::automatic || dyeModel == model);
        dyeModel = model;
        if (sameDriver) return;
        material = driver;
        if (! same) finish = SpeakerFinish (colourMode, map);
        colouredPaper = {};
        colouredCap = {};
        if (driver != Driver::automatic)
        {
            // Explicit drivers are independent of the speaker model. A
            // single texture pair serves both channels unless dyed by L/R.
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto dye = driverPigment (driver, finish, ch);
                if (ch != 0 && dye == driverPigment (driver, finish, 0))
                {
                    colouredPaper[1] = colouredPaper[0];
                    colouredCap[1] = colouredCap[0];
                    break;
                }
                colouredPaper[ch] = makePart (SpeakerPart::paper, size * 3 / 4, finish, dye, driver);
                colouredCap[ch] = makePart (SpeakerPart::dust, size / 2, finish, dye, driver);
            }
        }
        else if (model == BoxModel::wood)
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

// Toybox drives a short, independent excursion. It never changes the audio
// envelopes, including the ones from the opposite channel.
struct SpeakerPoke
{
    float age = 1.f, strength = 0;
    bool secondary = false;
    bool active() const { return age < .8f; }
    float flash() const { return active() ? unitValue (1.4f * strength * std::exp (-6.7f * age)) : 0.f; }
    float kick() const
    {
        return active() ? strength * std::sin (.77f + age * 37.f) * std::exp (-6.2f * age) : 0.f;
    }
};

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

// Paired vents are baked into the fixed baffle, clear of the moving cone
// and channel meters. Both cuts and highlights use the cabinet's palette.
void deviceVent (juce::Graphics& g, SpeakerRect vent, const SpeakerFinish& f)
{
    using Id = SpeakerSkin;
    juce::Graphics::ScopedSaveState local (g);
    if (! g.reduceClipRegion (vent)) return;
    const float x = (float) vent.getX(), y = (float) vent.getY();
    const float w = (float) vent.getWidth(), h = (float) vent.getHeight();
    const auto edge = f.shine.interpolatedWith (f.rim, .54f);
    const auto steel = f.face.interpolatedWith (edge, .34f);
    const float cy = y + .5f * h;
    if (f.skin == Id::airPop || f.skin == Id::purikura)
    {
        const float pitch = w / 3;
        const float r = std::min (pitch * .38f, h * .39f);
        for (int i = 0; i < 3; ++i)
        {
            const float cx = x + pitch * (i + .5f);
            if (f.skin == Id::purikura)
            {
                juce::Path star;
                star.addStar ({cx, cy}, 4, r * .36f, i == 1 ? r * 1.26f : r * .81f);
                g.setColour (edge); g.fillPath (star);
            }
            else
            {
                disc (g,cx,cy,r,steel);
                disc (g,cx,cy,r*.72f,f.dark);
                disc (g,cx-.46f*r,cy-.46f*r,std::max (.8f,r*.26f),f.shine);
            }
        }
    }
    else if (f.skin == Id::miniDV || f.skin == Id::midnightVCD)
    {
        g.setColour (f.dark); g.fillRect (vent);
        if (f.skin == Id::miniDV)
        {
            g.setColour (edge);
            for (float a : { x, x + .74f*w }) for (float b : { y, y + h - 1.f })
                g.fillRect (a, b, .26f*w, 1.f);
            for (float a : { x, x+w-1.f }) for (float b : { y, y+.64f*h })
                g.fillRect (a, b, 1.f, .36f*h);
        }
        const float step = h * .19f;
        for (int j = -1; j <= 1; ++j)
        {
            g.setColour (j == 1 && f.skin == Id::midnightVCD ? edge : steel);
            g.fillRect (x+.11f*w, cy + step*j - .5f, w*.78f, std::max (1.f,step*.51f));
        }
    }
    else
    {
        const bool lcd = f.skin == Id::flipPhone || f.skin == Id::dolphinDeck;
        const int n = f.skin == Id::redline ? 3 : f.skin == Id::basementRave ? 8 : lcd ? 6 : 5;
        const float pitch = w / (n+.56f);
        for (int i = 0; i < n; ++i)
        {
            const float u = x + i*pitch;
            if (lcd)
            {
                for (int j = 0; j < 3; ++j)
                {
                    g.setColour (f.skin == Id::dolphinDeck && j == 0 ? edge : steel);
                    g.fillRect (u, y + j*h/3, pitch*.72f, h*.22f);
                }
                continue;
            }
            const float skew = pitch * (f.skin == Id::redline ? .82f : f.skin == Id::blueberryMD ? .46f : 0.f);
            const float span = pitch * (f.skin == Id::basementRave && i%3 == 0 ? .31f : .69f);
            juce::Path slot;
            slot.addQuadrilateral (u+skew,y, u+skew+span,y, u+span,y+h, u,y+h);
            g.setColour (steel); g.fillPath (slot);
            g.setColour (edge); g.drawLine (u+skew,y,u,y+h,.72f);
        }
    }
}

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
        if (f.device && w >= 14)
        {
            deviceVent (g, {x, juce::roundToInt (b.ty) - 2*step, w, 5*step}, f);
            continue;
        }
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
    const bool device = kit.finish.device && radius >= 22.f;
    arc.preallocateSpace (visible * (device ? 38 : 14));
    const float r = radius * .841f;
    const float pitch = speakerTau / count;
    const float markWidth = pitch * r * .29f;
    const float markHeight = std::max (1.f, radius * .032f);
    // AirPop capsules stay upright around the entire dial. At three and
    // nine o'clock their height must leave room for the next LED.
    const float socketHeight = kit.finish.skin == SpeakerSkin::airPop
                                 ? std::min (markHeight, pitch * r * .37f) : markHeight;
    const auto halfStroke = std::max (.62f, radius * .024f);
    const float inner = r - halfStroke, outer = r + halfStroke;
    for (int i = 0; i < visible; ++i)
    {
        if (device)
        {
            // Identical index positions for the cached sockets and lit LEDs.
            // Keep the full 112-step envelope on large diaphragms.
            PinkXP::Millennium::Readout::indexMark (arc, kit.finish.skin, {b.cx, b.cy},
                                                    r, (i+.5f) * pitch, markWidth, socketHeight);
            continue;
        }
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


// One click produces a directional pressure front, then two shorter echoes.
// Keep the actor self-contained so a layout change never leaves a dangling
// reference to the module, its paint cache or the triggering mouse event.
struct SpeakerWave final : ToyActor
{
    juce::Point<float> origin;
    SpeakerColour colour;
    float radius, angle;
    int echoes;

    SpeakerWave (const ToyHit& hit, SpeakerColour c, int level)
        : origin (hit.rect.getCentre()), colour (c), radius (hit.rect.getWidth() * .5f),
          angle (std::atan2 (hit.pos.y - origin.y, hit.pos.x - origin.x)),
          echoes (std::clamp (level + 1, 2, 4))
    {
        ttl = .74f;
    }

    void step (float dt, ToyDirector&) override
    {
        age += dt;
        alive = age < ttl;
    }

    juce::Rectangle<float> getBounds() const override
    {
        const float r = radius * 1.56f + 4;
        return { origin.x - r, origin.y - r, r * 2, r * 2 };
    }

    void paint (juce::Graphics& g, ToyDirector&) override
    {
        const auto skin = y2ktoy::resolveToySkin();
        const float pen = std::clamp (radius * .016f, .95f, 3.8f);
        for (int i = 0; i < echoes; ++i)
        {
            const float t = (age - i * .082f) / .49f;
            if (t < 0 || t >= 1) continue;
            const float r = radius * (.33f + 1.14f * (1.f - squareValue (1.f - t)));
            const auto c = colour.interpolatedWith (juce::Colours::white, .38f - i * .10f);
            const auto alpha = (.88f - i * .11f) * (1.f - t);
            if (i == 1)
            {
                // The secondary echo follows the current skin's native
                // transient: pixel octagon, desktop marquee, caustic, etc.
                y2ktoy::drawSkinShockRing (g, skin, origin.x, origin.y, r * .84f,
                                            colour, c, alpha * .80f, angle + t * .54f);
                continue;
            }
            // Two arcs open towards the touch, making the struck side visible.
            const float phase = .25f + angle / speakerTau + (i % 2 ? -.12f : .12f) * t;
            for (float centre : { phase, phase + .5f })
                glassArc (g, origin.x, origin.y, r, centre - .196f, centre + .196f,
                          pen * (1.7f - t), c.withAlpha (alpha));
            if (i != 0 || radius < 20) continue;
            for (int j = 0; j < 12; ++j)
            {
                const float a = angle + speakerTau * j / 12.f;
                const auto v = juce::Point<float> (std::cos (a), std::sin (a));
                const float len = radius * (j % 3 == 0 ? .19f : .095f) * (1.f - t);
                y2ktoy::drawSkinSegment (g, skin, origin + v * r, origin + v * (r + len), c, colour, alpha);
                if (j % 3 == 0 && PinkXP::Millennium::enabled())
                {
                    const auto tip = origin + v * (r + len);
                    y2ktoy::drawPixelSpark (g, tip.x, tip.y, c, alpha, 5);
                }
            }
        }
    }
};

} // namespace

struct StereoSpeakersModule::Speakers
{
    SpeakerKit kit;
    std::array<SpeakerMotion, 2> motion;
    std::array<SpeakerPoke, 2> pokes;
    Driver driver = Driver::automatic;
    int colourMap = 0;
    BoxModel selectedModel = BoxModel::classic;
    bool limited = false;
    BoxModel activeModel() const noexcept
    {
        if (! limited) return selectedModel;
        using B = BoxModel;
        constexpr B cabinetFor[] {
            B::monitor, B::classic, B::wood, B::sub, B::orb, B::tower, B::orb,
            B::monitor, B::horn, B::tape, B::classic, B::sub, B::wood, B::tower,
            B::classic, B::orb, B::monitor, B::sub
        };
        return cabinetFor[y2k::exclusive::index()];
    }
    float reel = 0.f;
    std::array<float,2> rotation {};
    int orientation = 0, colourMode = 0;
    float travel = 1.f, light = 1.f, response = 1.f, gain = 1.f, gap = .09f;
    bool cabinet = true, tweeter = true, meters = true, ring = true, badges = true;
    SpeakerImage chassis;
    BoxGeometry box, aux;

    struct Placement
    {
        BoxGeometry main, other;
        std::array<juce::Point<int>, 2> origin {};
        float deckW = 0, deckH = 0, scale = 0, left = 0, top = 0;
        bool vertical = false;
    };

    // Paint and Toybox share the exact same rounding, including the scaled
    // and stacked cassette deck. Hit testing doesn't allocate any textures.
    Placement place (SpeakerRect bounds) const
    {
        const auto model = activeModel();
        Placement p;
        p.vertical = orientation == 2 || (orientation == 0 &&
            bounds.getHeight() > bounds.getWidth() * (model == BoxModel::tower ? 1.98f : 1.f));
        const int along = p.vertical ? bounds.getHeight() : bounds.getWidth();
        const int across = p.vertical ? bounds.getWidth() : bounds.getHeight();
        const int size = std::min (along / 2, across);
        const int pad = size < 64 ? 0 : std::max (1, juce::roundToInt (size * .032f));
        const int gapPx = juce::roundToInt (gap * size);
        const int cell = (along - 2 * pad - gapPx) / 2;
        const int shortAxis = across - 2 * pad;
        const int w = p.vertical ? shortAxis : cell;
        const int h = p.vertical ? cell : shortAxis;
        if (w < 6 || h < 6) return p;

        int boxW, boxH;
        if (model == BoxModel::tape && cabinet)
        {
            bounds.reduce (pad, pad);
            p.deckW = p.vertical ? 204.f : 546.f;
            p.deckH = p.vertical ? 588.f : 246.f;
            p.scale = std::min (bounds.getWidth() / p.deckW, bounds.getHeight() / p.deckH);
            p.left = bounds.getCentreX() - .5f * p.deckW * p.scale;
            p.top = bounds.getCentreY() - .5f * p.deckH * p.scale;
            boxW = boxH = std::max (2, juce::roundToInt (174.f * p.scale));
            const float offset = 176.f + (gap - .09f) * 28.f;
            for (int k = 0; k < 2; ++k)
            {
                const float d = k ? offset : -offset;
                const float x = p.deckW * .5f + (p.vertical ? 0.f : d);
                const float y = p.vertical ? 314.f + d : 143.f;
                p.origin[k] = { juce::roundToInt (p.left + x * p.scale) - boxW / 2,
                                juce::roundToInt (p.top + y * p.scale) - boxH / 2 };
            }
        }
        else
        {
            const int limit = juce::roundToInt (std::min (w, h) * 1.72f);
            boxW = std::min (w, limit);
            boxH = std::min (h, limit);
            int stride = cell + gapPx;
            if (model != BoxModel::classic)
            {
                const float ratio = cabinetRatio (model);
                boxW = std::min (w, juce::roundToInt (h * ratio));
                boxH = std::min (h, juce::roundToInt (boxW / ratio));
                if (boxW < 4 || boxH < 4) return p;
                const int length = p.vertical ? boxH : boxW;
                const float space = model == BoxModel::tower ? .18f : .09f;
                stride = std::min (cell + gapPx, juce::roundToInt (length * (1.f + space)) + gapPx);
            }
            const int x = bounds.getX() + pad + (w - boxW + (p.vertical ? 0 : cell + gapPx - stride)) / 2;
            const int y = bounds.getY() + pad + (h - boxH + (p.vertical ? cell + gapPx - stride : 0)) / 2;
            p.origin[0] = { x, y };
            p.origin[1] = { x + (p.vertical ? 0 : stride), y + (p.vertical ? stride : 0) };
        }
        p.main.fit (boxW, boxH, tweeter, cabinet, meters);
        if (model != BoxModel::classic) fitModel (model, p.main, p.other, tweeter);
        return p;
    }

    bool hitTest (SpeakerRect bounds, juce::Point<int> pt, ToyHit& hit) const
    {
        const auto model = activeModel();
        const auto p = place (bounds);
        const auto& b = p.main;
        if (b.radius < 2.f) return false;
        for (int k = 0; k < 2; ++k)
        {
            const auto local = (pt - p.origin[k]).toFloat();
            if (! juce::Rectangle<float> (0, 0, (float) b.w, (float) b.h).contains (local)) continue;
            const float mainDistance = local.getDistanceFrom ({ b.cx, b.cy }) - b.radius;
            const float otherDistance = p.other.radius > 0 ?
                local.getDistanceFrom ({ p.other.cx, p.other.cy }) - p.other.radius : 1e6f;
            if (mainDistance > 0 && otherDistance > 0)
            {
                if (model == BoxModel::tape) continue;
                if (model == BoxModel::orb && local.getDistanceFrom ({ b.cx, b.cy }) > .483f * b.w) continue;
                if (model == BoxModel::tower && std::abs (local.x - b.cx) > .42f * b.w) continue;
                if (! cabinet && (! b.full || (model == BoxModel::horn
                    ? ! juce::Rectangle<float> (.11f * b.w, .084f * b.h, .78f * b.w, .27f * b.h).contains (local)
                    : local.getDistanceFrom ({ b.tx, b.ty }) > b.tweeterRadius))) continue;
            }
            const bool other = otherDistance < mainDistance;
            const auto& unit = other ? p.other : b;
            hit = {};
            hit.kind = other ? 2 : 1;
            hit.id = k;
            hit.pos = pt.toFloat();
            hit.rect = { p.origin[k].x + unit.cx - unit.radius, p.origin[k].y + unit.cy - unit.radius,
                         unit.radius * 2.f, unit.radius * 2.f };
            return true;
        }
        return false;
    }


    bool rails() const
    {
        const auto model = activeModel();
        return meters && cabinet && model == BoxModel::classic && box.side >= 86.f;
    }

    void prepareBox (const Placement& p)
    {
        const auto model = activeModel();
        const int w = p.main.w, h = p.main.h;
        const auto palette = y2k::palette::standardVizRoster()[(size_t) colourMap];
        const bool stale = box.w != w || box.h != h || kit.mode != colourMode || kit.dyeModel != model ||
            kit.material != driver || kit.finish.palette != palette ||
            kit.generation != PinkXP::getAppearanceGeneration() || kit.finish.skin != PinkXP::getCurrentSkin()
            || kit.finish.variant != PinkXP::getSkinVariant (kit.finish.skin)
            || kit.finish.key != PinkXP::isChromaKeySkin();
        if (! stale && chassis.isValid()) return;
        box = p.main;
        aux = p.other;
        kit.update (juce::roundToInt (box.radius * 2.f), colourMode, model, driver, palette);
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

    // The moving suspension is drawn between the dust cap and the surround,
    // not on a separate overlay. Each side reacts to its own spring travel,
    // midrange, treble and Toybox impulse. The user-selected cone stays visible.
    void paintDiaphragm (juce::Graphics& g, const BoxGeometry& b, int side, float excursion,
                         float cap, float paper, float power, SpeakerColour lightColour) const
    {
        const auto& f = kit.finish;
        const int style = y2k::exclusive::index();
        const auto& ch = motion[(size_t)side];
        const float push = unitValue (excursion);
        const float twist = (side ? 1.f : -1.f)*(.28f*excursion+.11f*travel*ch.middle);
        const float r = b.radius;
        const float inner = cap + .04f*r;
        const float gapR = paper-inner;
        if (gapR < 1.f) return;
        const auto metal = f.rim.interpolatedWith (lightColour,ring ? .36f+.64f*power : 0.f);
        const auto hot = metal.interpolatedWith (f.shine,.25f+.34f*push);
        const auto dark = f.dark.withAlpha (.80f);
        auto at = [&](float angle, float rad)
        {
            return juce::Point<float> (b.cx+rad*std::cos(angle),b.cy+rad*std::sin(angle));
        };
        auto line = [&](juce::Point<float> p, juce::Point<float> q, float width, SpeakerColour colour)
        {
            g.setColour (colour);
            g.drawLine ({p,q},std::max (.55f,width));
        };
        constexpr int teeth[] {16,12,8,12,6,3,5,8,28,16,24,12,5,24,8,9,6,5};
        // Keep the pitch at the inner rim above one full stroke in small
        // drivers, especially the auxiliary tweeter on wood cabinets.
        const int count = std::min (teeth[style], r<15.f ? 5 : r<29.f ? 8 : r<47.f ? 14 : 28);
        const float spin = rotation[(size_t)side];
        const float phase = style==17 || style==10 || style==9 ? spin : 0.f;
        const float pen = std::max (.7f,.016f*r);
        const auto lacquer = f.rim.interpolatedWith (f.lamp[(size_t)side], .68f);
        if (style==6 || style==9 || style==12 || style==15)
            ringLine (g,b.cx,b.cy,paper,pen,metal.withAlpha(.74f));
        const float step = speakerTau/count;
        for (int i=0;i<count;i++)
        {
            const float a = i*step - speakerTau*.25f + phase;
            const float mid = inner + gapR*.53f;
            const float blade = gapR*(.53f+.38f*push);
            const auto p = at (a+twist,inner);
            const auto q = at (a,paper);
            const auto c = at (a+twist*.7f,mid);
            const float envelope = ring ? unitValue(power*count-i) : 0.f;
            const auto lit = metal.interpolatedWith (hot,envelope);
            switch (style)
            {
                case 0: case 14: // pixel studs, or three ranks of phone LCDs
                {
                    const int n=style==0 || gapR<5.f ? 1 : gapR<8.f ? 2 : 3;
                    for (int j=0;j<n;j++)
                    {
                        const auto d=at(a+twist,inner+gapR*(j+.5f)/n);
                        const float w=gapR*(style==0?.39f+.20f*push:.24f);
                        const auto part = juce::Rectangle<float>(w,w).withCentre (d);
                        if (style==0)
                        {
                            g.setColour (f.groove); g.fillRect (part.expanded (pen*.56f));
                            g.setColour (lacquer.interpolatedWith(lit,.48f)); g.fillRect (part);
                            if (w>3.f)
                            {
                                g.setColour (hot); g.fillRect (part.withHeight (pen));
                            }
                        }
                        else
                        {
                            const float signal = unitValue ((.5f+.5f*power+.2f*push)*n-j);
                            g.setColour (f.idle.interpolatedWith (lit,signal));
                            g.fillRect (part);
                        }
                    }
                    break;
                }
                case 1: // sliding fader pins
                    line(p,q,.058f*r,dark);
                    line(p,at(a,inner+blade),.031f*r,lit);
                    {
                        const auto pin=at(a,inner+blade);
                        disc(g,pin.x,pin.y,.048f*r,dark);
                        disc(g,pin.x,pin.y,.035f*r,hot);
                        if (gapR>8.f) disc(g,q.x,q.y,.024f*r,hot);
                    }
                    break;
                case 2: case 6: case 15: // gel keys, clear lenses, soda bubbles
                {
                    const float breath = .5f+.5f*std::sin (spin+2*a);
                    const auto d = at(a+twist*.6f,style==15 ? inner+gapR*(.40f+.2f*breath) : mid);
                    const float radius = gapR*(style==6 ? .47f : style==2 ? .39f : i%2?.24f:.39f);
                    disc (g,d.x,d.y,radius,metal.withAlpha (style==6?.16f:.51f));
                    ringLine(g,d.x,d.y,radius,std::max (.72f,.014f*r),lit);
                    disc (g,d.x-radius*.38f,d.y-radius*.49f,radius*.23f,f.shine);
                    if (style==15 && i%2 && r>27.f)
                    {
                        const auto spot=at(a+twist*.6f,paper-gapR*.05f);
                        ringLine(g,spot.x,spot.y,.043f*r,.011f*r+.42f,hot);
                    }
                    if (style==6 && radius>2.f)
                        glassArc(g,d.x,d.y,radius*.8f,-.28f,.07f,pen,hot);
                    if (style==2 && radius>3.f)
                        glassArc(g,d.x,d.y,radius*.78f,.28f,.62f,pen,dark);
                    break;
                }
                case 4: case 12: // mercury bridges and a petal surround
                {
                    const float spread = step * (style==12 ? .37f : .21f);
                    juce::Path flower;
                    flower.startNewSubPath(p);
                    if (style==12)
                    {
                        const auto notch = at(a,paper-.19f*gapR);
                        flower.cubicTo(at(a-spread,mid),at(a-spread,paper+blade*.40f),notch);
                        flower.cubicTo(at(a+spread,paper+blade*.40f),at(a+spread,mid),p);
                    }
                    else
                    {
                        flower.quadraticTo(at(a-spread,paper+blade*.24f),q);
                        flower.quadraticTo(at(a+spread,paper+blade*.24f),p);
                    }
                    g.setColour((style==12?lacquer:metal).withAlpha(.68f)); g.fillPath(flower);
                    g.setColour(hot); g.strokePath(flower,juce::PathStrokeType(std::max(.7f,.016f*r)));
                    if (style==4) disc(g,c.x,c.y,.045f*r,hot);
                    else disc(g,q.x,q.y,.038f*r,f.shine);
                    break;
                }
                case 5: case 9: case 10: // cutouts, etched MD grooves, VCD index marks
                    glassArc(g,b.cx,b.cy,mid,(a+twist)/speakerTau,(a+twist+step*(style==9?.64f:.88f))/speakerTau,
                             std::max(.8f,gapR*(style==5?.13f:style==9?.38f:.21f)),lit);
                    if (style==5) disc(g,c.x,c.y,.031f*r,hot);
                    if (style==9 && i==0)
                    {
                        line(p,q,.055f*r,hot);
                        disc(g,q.x,q.y,.053f*r,f.dark); disc(g,q.x,q.y,.036f*r,f.shine);
                    }
                    if (style==10 && i==0 && r>24.f)
                        ringLine(g,b.cx,b.cy,paper-.12f*gapR,pen,metal.withAlpha(.70f));
                    if (style==10 && i%3==0) line(c,q,.021f*r,hot);
                    break;
                case 7: // crossed laser spokes
                    line(p,at(a+step*.51f,paper),.024f*r,lit);
                    line(at(a+step*.51f,paper),at(a+step+twist,inner),.017f*r,hot);
                    line(q,at(a+step,paper),.017f*r,metal);
                    break;
                case 11: // A crest travels between the spring and the surround.
                {
                    const float lift = .5f+.5f*std::sin(2*a+spin);
                    const auto crest = at (a+step*.54f,mid+gapR*(.17f+lift*.24f));
                    const auto end = at (a+step+twist,inner);
                    juce::Path curl;
                    curl.startNewSubPath (p);
                    curl.quadraticTo (at(a+.07f*step,paper),crest);
                    curl.quadraticTo (at(a+.38f*step,mid),end);
                    g.setColour (lacquer.withAlpha (.82f)); g.fillPath (curl);
                    g.setColour (hot); g.strokePath(curl,juce::PathStrokeType(pen));
                    if (i%2==0 && r>27.f)
                        disc(g,crest.x,crest.y,pen*(1.f+lift),f.shine);
                    break;
                }
                case 8: case 13: // phosphor vanes and barcode stabs
                    line(p,at(a+twist,inner+(style==13 && i%3 ? blade*.69f : blade)),
                         (style==13 && i%4==0?.073f:.023f)*r,lit);
                    break;
                default: // silver iris / camera shutter / turbine blades
                {
                    const float bladeTwist = twist + (style==16?.58f:style==17?.85f:.19f);
                    auto l=at (a+bladeTwist,inner);
                    auto end=at (a+step*.64f,paper);
                    juce::Path panel;
                    if (style==17)
                    {
                        panel.startNewSubPath(l);
                        panel.quadraticTo(at(a+.13f,mid),q);
                        panel.lineTo(end);
                        panel.quadraticTo(at(a+step*.62f,mid),l);
                    }
                    else if (style==16)
                    {
                        panel.startNewSubPath(l); panel.lineTo(q); panel.lineTo(end);
                        panel.lineTo(at(a+bladeTwist+step*.41f,inner)); panel.closeSubPath();
                    }
                    else panel.addTriangle(l,q,end);
                    g.setColour(i%2 && style==3 ? f.shine.withAlpha(.58f)
                                                : (style==17 ? lacquer : metal).withAlpha(.61f));
                    g.fillPath(panel);
                    line(l,q,.023f*r,hot);
                    line(l,end,.013f*r,dark);
                    break;
                }
            }
        }
    }

    void paintOne (juce::Graphics& g, int index, int x, int y) const
    {
        const auto model = activeModel();
        const auto& f = kit.finish;
        const auto& s = motion[(size_t) index];
        const auto& poke = pokes[(size_t) index];
        const float flash = poke.flash(), kick = poke.kick();
        const auto lamp = f.lamp[(size_t) index];
        const float h = unitValue (s.treble * light);
        const auto active = f.idle.interpolatedWith (lamp, unitValue (h * 1.72f + s.level * light * .83f + flash))
                                  .interpolatedWith (f.shine, flash * .38f);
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
        if (ring && ((s.level + h > .001f && light > 0) || flash > .001f))
        {
            const float fraction = unitValue ((.63f * s.level + .68f * h) * light + flash);
            drawSegments (g, kit, box, fraction, active, false);
            if (aux.radius > 0)
                drawSegments (g, kit, aux, model == BoxModel::wood ? unitValue (s.middle * light + flash) : fraction, active, false);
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
        const auto& colouredCap = kit.colouredCap[(size_t) index];
        const bool custom = driver != Driver::automatic;
        auto cone = [&] (const BoxGeometry& b, float excursion, const SpeakerImage& texture)
        {
            const float paper = b.radius * ((custom ? .702f : .661f) + .035f * excursion);
            const float cap = b.radius * (custom ? capRatio (driver) * (1.f + .18f * excursion)
                                                 : .299f + .073f * excursion);
            const float hubY = b.cy - .009f * b.radius * excursion;
            partImage (g, texture, b.cx, b.cy - b.radius * .003f * excursion, paper);
            if (limited)
                paintDiaphragm (g,b,index,excursion,cap,paper,unitValue ((s.treble+s.level)*light+flash),active);
            disc (g, b.cx, hubY, cap + b.radius * .037f, f.dark);
            if (ring)
                ringLine (g, b.cx, hubY, cap + b.radius * .017f, std::max (.65f, b.radius * .0105f), active);
            partImage (g, colouredCap.isValid() ? colouredCap : kit.dust, b.cx, hubY, cap);
        };
        auto bounce = [&] (float audio, bool secondary)
        {
            const float force = (poke.secondary == secondary ? 1.f : .48f) * travel * kick;
            return std::clamp (audio + force, -1.06f, 2.18f);
        };
        cone (box, bounce (z, false), dye.isValid() ? dye : kit.paper);
        if (aux.radius > 0) cone (aux, bounce (model == BoxModel::wood ? travel * s.middle : z, true),
                                  custom ? dye : kit.paper);
        if (model == BoxModel::sub && cabinet) subGuard (g, box, f);

        if (badges && r >= 27.f)
        {
            const float height = std::clamp (r * .105f, 7.f, 32.f);
            const auto rect = SpeakerRect (0, 0, (int) std::ceil (height * 1.6f), (int) std::ceil (height + 5))
                                 .withCentre ({ juce::roundToInt (cx), juce::roundToInt (cy) });
            auto ink = driver == Driver::silk || driver == Driver::carbon ? f.shine : f.dark;
            if (limited)
            {
                const float badgeR = std::min (r*.168f,height*.94f);
                if (badgeR >= 4.f)
                {
                    disc (g,cx,cy,badgeR,f.dark.withAlpha(.80f));
                    if (r>39.f) ringLine (g,cx,cy,badgeR,.75f,f.shine.withAlpha(.55f));
                    ink = f.shine;
                }
            }
            if (f.device)
            {
                g.setColour (ink);
                g.setFont (PinkXP::instrumentFont (std::min (height * 1.35f, (float) rect.getHeight())));
                g.drawFittedText (index ? "R" : "L", rect, juce::Justification::centred, 1);
            }
            else
                PinkXP::drawCachedText (g, index ? "R" : "L", rect, juce::Justification::centred,
                                        height, juce::Font::bold, ink, true);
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

    void paintTape (juce::Graphics& g, const Placement& p) const
    {
        const float w = p.deckW, h = p.deckH;
        const auto& f = kit.finish;
        {
            juce::Graphics::ScopedSaveState layer (g);
            g.addTransform (juce::AffineTransform::scale (p.scale).translated (p.left, p.top));
            const float x = w * .5f, y = p.vertical ? 314.f : 149.f;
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
    }
};

StereoSpeakersModule::StereoSpeakersModule (AnalyserHub& h)
    : LiveVisualModule (ModuleType::stereoSpeakers, h), speakers (std::make_unique<Speakers>())
{
}
StereoSpeakersModule::~StereoSpeakersModule() = default;

void StereoSpeakersModule::themeExclusiveChanged()
{
    speakers->limited = isThemeExclusive();
    speakers->chassis = {};
}

void StereoSpeakersModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    // A saved layout can be applied to an existing instance. Missing fields
    // must not inherit the previous layout's manual driver or cabinet.
    if (! state.hasProperty ("speakerModel")) speakers->selectedModel = BoxModel::classic;
    if (! state.hasProperty ("speakerDriver")) speakers->driver = Driver::automatic;
    if (! state.hasProperty ("colorMap")) speakers->colourMap = 0;
    LiveVisualModule::restoreModuleSpecificState (state);
}

bool StereoSpeakersModule::toyAccepts (juce::Point<int> pos) const
{
    ToyHit hit;
    return toyHitTest (pos, hit);
}

bool StereoSpeakersModule::toyHitTest (juce::Point<int> pos, ToyHit& hit) const
{
    // ToyDirector owns dispatch. Don't intercept right-click menus, Alt-move,
    // resize handles, keyboard shortcuts, controls or wallpaper gestures.
    const auto mods = juce::ModifierKeys::getCurrentModifiers();
    return isToyInteractionEnabled() && ModulePanel::toyAccepts (pos)
        && ! mods.isAnyModifierKeyDown() && ! mods.isPopupMenu() && ! mods.isMiddleButtonDown()
        && ! isPanelChromePointerActive() && ! isResizeEdgePoint (pos)
        && ! getControlDrawerBounds().contains (pos) && speakers->hitTest (getContentBounds(), pos, hit);
}

void StereoSpeakersModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    if (! isToyInteractionEnabled() || hit.id < 0 || hit.id > 1 || hit.rect.isEmpty()
        || (hit.kind != 1 && hit.kind != 2)) return;
    auto& s = *speakers;
    auto& poke = s.pokes[(size_t) hit.id];
    const int tier = (int) ctx.level();
    const auto distance = hit.pos.getDistanceFrom (hit.rect.getCentre()) / hit.rect.getWidth();
    poke.strength = std::clamp (1.58f + .24f * tier - .55f * distance + .36f * poke.flash(), 1.2f, 2.45f);
    poke.age = 0.f;
    poke.secondary = hit.kind == 2;
    ctx.addModuleActorCapped (std::make_unique<SpeakerWave> (hit, s.kit.finish.lamp[(size_t) hit.id], tier), 6);
    repaint (getContentBounds());
}

bool StereoSpeakersModule::wantsIdleFrames() const noexcept
{
    return speakers && (speakers->pokes[0].active() || speakers->pokes[1].active());
}

void StereoSpeakersModule::onToyInteractionEnabledChanged (bool enabled)
{
    if (! enabled && speakers) speakers->pokes = {};
}

void StereoSpeakersModule::advanceVisual (float dt)
{
    auto& s = *speakers;
    for (auto& poke : s.pokes) if (poke.active()) poke.age += dt;
    if (! isToyInteractionEnabled()) s.pokes = {};
    s.motion[0].tick (drive().left, dt, s.gain, s.response);
    s.motion[1].tick (drive().right, dt, s.gain, s.response);
    if (s.limited)
    {
        for (size_t side = 0; side < s.motion.size(); ++side)
        {
            const auto& ch = s.motion[side];
            const float velocity = unitValue (.64f*ch.level+.26f*ch.middle+.38f*ch.treble);
            auto& phase = s.rotation[side];
            phase = std::fmod (phase + (side ? 1.f : -1.f)*std::clamp(dt,0.f,.1f)
                                       *velocity*s.travel*1.42f,speakerTau);
        }
    }
    if (s.activeModel() == BoxModel::tape && drive().level > .01f)
        s.reel = std::fmod (s.reel + std::min (dt, .1f) * 2.7f, speakerTau);
}

#if defined(Y2K_PETJAM_INTEGRATED)
bool StereoSpeakersModule::petJamCones (std::array<juce::Point<float>, 2>& contacts,
                                       std::array<float, 2>& travel,
                                       std::array<juce::Point<float>, 2>* centres) const
{
    if (! speakers) return false;
    const auto& s = *speakers;
    const auto layout = s.place (getContentBounds());
    const auto& b = layout.main;
    if (b.radius < 2.f) return false;
    for (size_t k = 0; k < contacts.size(); ++k)
    {
        const auto& m = s.motion[k];
        const auto& poke = s.pokes[k];
        // Same excursion and upper dust-cap edge as Speakers::paintOne.
        const float z = std::clamp (s.travel * (m.position + .055f * m.lagWave), -.24f, 1.72f);
        const float excursion = std::clamp (z + (poke.secondary ? .48f : 1.f) * s.travel * poke.kick(), -1.06f, 2.18f);
        const float cap = s.driver == Driver::automatic ? .299f + .073f * excursion
                                                       : capRatio (s.driver) * (1.f + .18f * excursion);
        contacts[k] = layout.origin[k].toFloat() + juce::Point<float> (b.cx, b.cy - b.radius * (cap + .009f * excursion));
        if (centres) (*centres)[k] = layout.origin[k].toFloat() + juce::Point<float> (b.cx, b.cy);
        travel[k] = excursion;
    }
    return true;
}
#endif

void StereoSpeakersModule::paintContent (juce::Graphics& g, SpeakerRect bounds)
{
    if (bounds.isEmpty()) return;
    auto& s = *speakers;
    juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (bounds);
    if (PinkXP::isGreenScreenBackdrop())
    {
        g.setColour (PinkXP::chromaKeyGreen()); g.fillRect (bounds);
    }
    else if (! PinkXP::isTransparentBackdrop() && ! PinkXP::shouldHideModuleBackplate())
    {
        const auto ink = juce::Colour (0xff05050e).interpolatedWith (PinkXP::dark, .10f);
        if (PinkXP::Millennium::enabled())
            PinkXP::Millennium::Readout::panel (g,bounds,ink,PinkXP::WellKind::canvas);
        else
        {
            g.setColour (ink); g.fillRect (bounds);
        }
    }
    const auto p = s.place (bounds);
    if (p.main.radius <= 0.f) return;
    s.prepareBox (p);
    g.setImageResamplingQuality (s.kit.finish.pixel ? juce::Graphics::lowResamplingQuality :
                                                      juce::Graphics::mediumResamplingQuality);
    if (p.deckW > 0) s.paintTape (g, p);
    for (int i = 0; i < 2; ++i) s.paintOne (g, i, p.origin[i].x, p.origin[i].y);
}

void StereoSpeakersModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("speakerModel", "Speaker model",
        { "Classic pair", "Wood Hi-Fi", "Studio monitors", "Boombox",
          "Floorstanders", "Car subwoofers", "Millennium spheres", "Vintage horns" }).in ("Cabinets"));
    out.push_back (ParamDef::choice ("speakerDriver", "Speaker driver",
        { "Match cabinet", "Black silk", "Ivory paper", "Studio colour", "Brushed chrome",
          "Carbon weave", "Honeycomb cone", "Clear crystal", "Coaxial" },
        "Choose a driver independently of the cabinet. Click a speaker to make its cone bounce.").in ("Cabinets"));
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
                   .when ([this] { return hasHighDriver (speakers->activeModel()); }));
    out.push_back (ParamDef::toggle ("speakerLabels", "L / R badges").in ("Cabinets"));
    out.push_back (ParamDef::choice ("colorMap", "Color map", y2k::palette::standardVizLabels()).in ("Lighting"));
    out.push_back (ParamDef::choice ("speakerColours", "Speaker lights",
        { "Dual Accent", "Theme", "Swap accents", "Single colour" }).in ("Lighting"));
    out.push_back (ParamDef::slider ("speakerLight", "Light sensitivity", 0, 180, 5, "%").in ("Lighting"));
    out.push_back (ParamDef::toggle ("speakerRing", "Treble rings",
        "High frequencies brighten each ring independently.").in ("Lighting"));
    out.push_back (ParamDef::toggle ("speakerMeters", "Side level lights").in ("Lighting")
                   .when ([this] { return speakers->cabinet && (speakers->activeModel() == BoxModel::classic ||
                       speakers->activeModel() == BoxModel::orb || speakers->activeModel() == BoxModel::tape); }));
}
double StereoSpeakersModule::getParamValue (const juce::String& id) const
{
    const auto& s = *speakers;
    if (id == "speakerModel") return (int) s.selectedModel;
    if (id == "speakerDriver") return (int) s.driver;
    if (id == "colorMap") return s.colourMap;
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
    if (id == "speakerModel") s.selectedModel = (BoxModel) juce::roundToInt (std::clamp (x, 0.f, 7.f));
    else if (id == "speakerDriver") s.driver = (Driver) juce::roundToInt (std::clamp (x, 0.f, 8.f));
    else if (id == "colorMap") s.colourMap = juce::roundToInt (std::clamp (x, 0.f, (float) (y2k::palette::kStandardVizCount - 1)));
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
