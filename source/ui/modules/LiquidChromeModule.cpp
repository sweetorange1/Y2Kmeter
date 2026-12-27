#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/SkinCraft.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace liquid_chrome
{
using std::size_t;
constexpr float tau = 6.28318530718f;
inline float sat (float x) noexcept { return std::clamp (x, 0.0f, 1.0f); }
inline int px (float x) noexcept { return (int) std::clamp (x + .5f, 0.f, 255.f); }

struct RGB
{
    float r, g, b;
    RGB operator+ (RGB c) const noexcept { return { r+c.r, g+c.g, b+c.b }; }
    RGB operator* (float x) const noexcept { return { r*x, g*x, b*x }; }
    static RGB mix (RGB a, RGB b, float x) noexcept { return a*(1-x) + b*x; }
};

// Discontinuous studio reflections give the metal a clear horizon. All stops
// are recoloured once on a theme/finish change, never in the pixel loop.
struct Stop { float y; RGB colour; };
constexpr Stop lights[] {
    { -1.f, { 10,8,36 } }, { -.79f, { 87,28,137 } }, { -.77f, { 255,133,206 } },
    { -.68f, { 255,225,253 } }, { -.655f, { 78,31,114 } }, { -.53f, { 23,6,42 } },
    { -.22f, { 5,4,19 } }, { -.14f, { 54,29,100 } }, { -.112f, { 255,119,205 } },
    { -.09f, { 255,231,255 } }, { -.075f, { 11,12,36 } }, { .035f, { 19,20,52 } },
    { .058f, { 217,251,255 } }, { .14f, { 128,233,251 } }, { .25f, { 134,117,211 } },
    { .44f, { 15,12,44 } }, { .63f, { 45,27,95 } }, { .78f, { 206,172,251 } },
    { .83f, { 255,255,255 } }, { .93f, { 195,235,255 } }, { 1.f, { 74,107,192 } }
};

struct Material
{
    std::array<RGB, 1025> ramp {};
    RGB sky { 8,5,21 }, haze { 25,7,40 }, rim { 141,197,244 };
    RGB neon { 250,88,190 }, white { 255,247,255 };
    float rimPower = 1, sheen = 1;
    template<typename Transform>
    void prepare (Transform colour)
    {
        size_t k = 1;
        for (int j=0; j<=1024; ++j)
        {
            const float x = (float) j / 512 - 1;
            while (k+1 < std::size (lights) && x > lights[k].y) ++k;
            const auto& a = lights[k-1];
            const auto& b = lights[k];
            ramp[(size_t) j] = colour (RGB::mix (a.colour,b.colour,(x-a.y)/(b.y-a.y)));
        }
        sky = colour ({ 8,5,21 }); haze = colour ({ 25,7,40 });
        white = colour ({ 255,247,255 }); rim = colour ({ 141,197,244 });
        neon = colour ({ 250,88,190 });
    }
};

// Integrate damped springs in seconds. Only energy moves the light rig;
// silence returns the liquid to equilibrium and freezes the reflection.
struct Motion
{
    float pressure = 0, velocity = 0, reach = 0, sparkle = 0, pan = 0, phase = 0, level = 0;
    bool tick (float dt, float low, float mid, float high, float hit, float balance, float energy,
               float speed, float damping)
    {
        const auto old = *this;
        dt = std::clamp (dt, 0.f, .10f);
        const int count = std::max (1, (int) std::ceil (dt*120));
        const float step = dt / count;
        const float target = sat (.77f*low + .64f*hit);
        const float omega = 19.f + 11.f*speed;
        for (int j=0; j<count; ++j)
        {
            velocity += ((target-pressure)*omega*omega - 2*damping*omega*velocity) * step;
            pressure += step*velocity;
        }
        pressure = std::clamp (pressure,-.17f,1.18f);
        reach += (sat (mid) - reach) * (1-std::exp (-dt*(mid > reach ? 17.f : 7.f)));
        sparkle += (sat (high) - sparkle) * (1-std::exp (-dt*(high > sparkle ? 31.f : 10.f)));
        pan += (balance*sat (energy*2.f)-pan) * (1-std::exp (-dt*7.f));
        level += (energy-level) * (1-std::exp (-dt*9.f));
        const float travel = speed * (.29f*energy + .69f*mid + .51f*high);
        phase = std::fmod (phase + dt*travel, tau*20.f);
        if (energy < .001f && target < .001f && mid < .001f && high < .001f
            && std::abs (pressure)+std::abs (velocity)+reach+sparkle+std::abs (pan)+level < .003f)
            pressure = velocity = reach = sparkle = pan = level = 0;
        return pressure != old.pressure || reach != old.reach || sparkle != old.sparkle
               || pan != old.pan || phase != old.phase || level != old.level;
    }
};

struct Sphere { float x, y, rx, ry, radius; };
struct Shape
{
    std::array<Sphere,12> balls {};
    int count = 0;
    float scale = 1, mx = 0, my = 0;
    void layout (int w, int h, const Motion& m, int drops, float zoom, float stretch)
    {
        const bool vertical = h > w*1.18f;
        const float ratio = vertical ? (float)h/w : (float)w/h;
        const float narrow = sat ((1.95f-ratio)*1.18f);
        const float major = (drops > 0 ? 1.69f : 1.37f) - narrow*(drops > 0 ? .22f : .16f);
        const float minor = .91f + .04f*narrow;
        scale = zoom*.5f * std::min ((vertical ? h : w)/major, (vertical ? w : h)/minor);
        mx = w*.5f + .043f*m.pan*scale;
        my = h*.5f;
        count = 0;
        auto add = [&] (float x, float y, float radius, float sx = 1, float sy = 1)
        {
            x *= 1-.125f*narrow;
            balls[(size_t) count++] = vertical ? Sphere { -y,x,radius*sy,radius*sx,radius }
                                               : Sphere { x,y,radius*sx,radius*sy,radius };
        };
        const float b = m.pressure, a = m.reach, t = m.phase;
        const float drift = std::max (m.level,m.reach);
        const float sway = std::sin (t)*drift;
        const float shift = .082f*sway;
        const float spread = stretch*(.14f*b+.14f*a);
        // The first lobe broadens under transient pressure. Lobes 1..4 fuse
        // with the body via the same smooth field as the small satellites.
        add (.02f*sway,.02f-.043f*b,.624f,1+.17f*b,1-.20f*b);
        add (-.53f-.84f*spread,-.14f+shift,.34f*(1+.06f*drift*std::sin (2*t)));
        add (.47f+1.12f*spread,.15f-shift,.43f*(1-.06f*drift*std::sin (2*t)));
        add (.17f-.115f*sway,-.43f-.144f*a+.026f*b,.24f);
        add (-.28f+.104f*sway,.36f+.13f*a+.036f*b,.254f);
        auto satellite = [&] (float x,float y,float r, float offset)
        {
            if (count >= 5+drops) return;
            const float z = t + offset;
            add (x + .062f*drift*std::sin (z), y + .073f*drift*std::cos (z), r*(1+.11f*m.sparkle*std::sin (z*2)));
        };
        satellite (-.98f-.27f*a, .32f, .079f, 0);
        satellite (1+.32f*a,-.25f,.10f, 2);
        satellite (-1.31f,-.27f,.11f, 4);
        satellite (.94f,-.48f,.047f, 1.5f);
        satellite (.88f,.63f,.078f, 3);
        satellite (-.85f,-.62f,.046f, 5);
        satellite (-1.44f,.06f,.035f, 2.3f);
    }
};

// Separable Gaussian stamps. A sphere needs O(width+height) exponentials,
// and contributes only inside its projected bounds. The four accumulated
// terms give the field, its two gradients and an effective depth scale.
struct Accum { float a, u, v, n; };
struct Sample { float weight, derivative; };
struct Stamp
{
    int begin = 0, end = 0, top = 0, bottom = 0;
    float depth = 0;
    std::vector<Sample> x, y;
    void prepare (const Shape& shape, const Sphere& b, int w, int h)
    {
        const float s = shape.scale;
        depth = 1 / (b.radius*b.radius);
        auto axis = [s] (float origin, float centre, float r, int limit, std::vector<Sample>& list, int& lo, int& hi)
        {
            const float c = origin + centre*s - .5f;
            const float span = 2.13f*r*s;
            lo = std::clamp ((int) std::floor (c-span), 0, limit);
            hi = std::clamp ((int) std::ceil (c+span)+1, lo, limit);
            list.resize ((size_t) (hi-lo));
            const float inv = 1/(s*r);
            for (int i=lo; i<hi; ++i)
            {
                const float d = (i-c)*inv;
                list[(size_t)(i-lo)] = { std::exp ((.5f-d*d)*1.7f),d/r };
            }
        };
        axis (shape.mx,b.x,b.rx,w,x,begin,end);
        axis (shape.my,b.y,b.ry,h,y,top,bottom);
    }
    void apply (int row, Accum* dest) const noexcept
    {
        if (row < top || row >= bottom) return;
        const Sample yy = y[(size_t)(row-top)];
        for (int i=begin; i<end; ++i)
        {
            const Sample xx = x[(size_t)(i-begin)];
            const float e = xx.weight*yy.weight;
            auto& b = dest[i];
            b.a += e;
            b.u += e*xx.derivative;
            b.v += e*yy.derivative;
            b.n += e*depth;
        }
    }
};

struct Raster
{
    std::array<Stamp,12> stamps;
    std::vector<Accum> accum;
    std::array<float,4097> logScale {};
    std::array<float,4096> sinTable {};

    Raster()
    {
        for (int i=0; i<=4096; ++i)
        {
            const float a = 1.f + i / 192.f;
            logScale[(size_t)i] = a*std::log (a)/1.7f;
        }
        for (int i=0; i<4096; ++i) sinTable[(size_t)i] = std::sin (tau*i/4096);
    }
    float sine (float angle) const noexcept
    {
        return sinTable[(size_t) ((int) (angle*(4096/tau)+16384.5f) & 4095)];
    }
    static float pow18 (float x) noexcept
    {
        const float x2 = x*x, x4 = x2*x2, x8 = x4*x4;
        return x8*x8*x2;
    }

    // The reflection vector is R = 2 N.z N - (0,0,1). Derive it directly
    // from the unnormalised surface gradient, saving one square root.
    template<class Pixel>
    void render (int w, int h, const Shape& shape, const Motion& m, const Material& mat,
                 bool transparent, float shineAmount, int finish, Pixel write)
    {
        for (int i=0; i<shape.count; ++i) stamps[(size_t)i].prepare (shape,shape.balls[(size_t)i],w,h);
        accum.resize ((size_t)w);
        const float inv = 1/shape.scale;
        const float refPhase = .75f*m.pressure + .25f*std::sin (m.phase) + .32f*m.sparkle;
        const float tilt = .28f + m.pan*.16f;
        const float beam = .59f - .48f*m.sparkle + .18f*std::sin (m.phase*2.f)*m.level;
        const float highlight = (.12f + .74f*m.sparkle + .28f*m.level) * shineAmount;
        const float edge = .295f*shape.scale;
        const float cycle = finish == 1 ? .13f : finish == 2 ? .06f : .101f;
        for (int j=0; j<h; ++j)
        {
            std::fill (accum.begin(), accum.end(), Accum {});
            for (int i=0; i<shape.count; ++i) stamps[(size_t)i].apply (j,accum.data());
            const float y = (j+.5f-shape.my)*inv;
            const float ySky = 1-y*y*1.30f;
            for (int i=0; i<w; ++i)
            {
                const auto& f = accum[(size_t)i];
                const float x = (i+.5f-shape.mx)*inv;
                const RGB bg = mat.sky + mat.haze*std::max (0.f,ySky-x*x*.27f);
                if (f.a < .4f) { write (i,j,bg,transparent ? 0.f : 1.f); continue; }
                const float normal2 = f.u*f.u + f.v*f.v;
                const float coverage = sat (.5f + (f.a-1)*edge / std::sqrt (normal2 + 1e-8f));
                if (coverage <= 0) { write (i,j,bg,transparent ? 0.f : 1.f); continue; }
                const float s = std::clamp ((f.a-1)*192.f,0.f,4095.f);
                const auto index = (size_t)s;
                const float height = logScale[index]+(s-(float)index)*(logScale[index+1]-logScale[index]);
                const float nz2 = height*f.n;
                const float norm = 1.f / (normal2+nz2+1e-10f);
                const float z = 2 * std::sqrt (nz2) * norm;
                const float X = f.u*z, Y = -f.v*z, Z = nz2*norm*2-1;
                const float t = Y + tilt*X + cycle*sine (5*X+2*Z+refPhase) + .08f*sine (5*Z-2*Y+tau*.25f);
                const RGB colour = mat.ramp[(size_t)(1024*sat (.5f+.49f*t)+.5f)];
                const float rim = 1-std::sqrt (nz2*norm);
                const float hot = pow18 (sat (.43f*X+.79f*Y+.44f*Z));
                const float strip = pow18 (sat (1-1.6f*std::abs (X-.36f*Y+.35f*Z+.19f))) * sat (Z+.3f);
                const float sweep = pow18 (sat (1-2.1f*std::abs (X+beam-.28f*Y)));
                const RGB metal = colour*(.58f+.42f*sat (Z*3+.6f)) + mat.rim*(rim*rim*rim*mat.rimPower)
                                + mat.white*((hot*hot*hot + strip*.83f)*mat.sheen) + mat.neon*(sweep*highlight);
                write (i,j, transparent ? metal : RGB::mix (bg,metal,coverage), transparent ? coverage : 1.f);
            }
        }
    }
};
}

// JUCE adapter. Paint only performs bounded CPU work in a reusable software
// surface. GL compositing and native pop-outs share the same rendered frame.
namespace liquid_chrome
{
static juce::Colour juceColour (RGB c) noexcept
{
    return juce::Colour ((juce::uint8) px(c.r),(juce::uint8) px(c.g),(juce::uint8) px(c.b));
}
static RGB rgb (juce::Colour c) noexcept
{
    return { (float) c.getRed(), (float) c.getGreen(), (float) c.getBlue() };
}
static void updateMaterial (Material& m, int finish)
{
    using Style = PinkXP::FrameStyle;
    const auto style = PinkXP::getSkinTokens().frameStyle;
    const auto base = PinkXP::chartAnchor;
    const bool paired = PinkXP::Craft::hasDistinctAccent2();
    const float rotation = base.getHue() - juce::Colour (0xffec4d85).getHue();
    const float chroma = std::clamp (base.getSaturation()*1.18f+.22f, .20f, 1.f);
    const float saturation = finish == 1 ? 1.23f : finish == 2 ? .38f : 1.f;
    const bool glass = style == Style::frostedGlass;
    const bool phosphor = style == Style::crtPhosphor;
    const bool neon = style == Style::neonTube;
    const bool steel = style == Style::machinedChrome;
    const bool plain = style == Style::modernStudio;
    const float vivid = chroma * saturation * (neon ? 1.2f : steel ? .69f : glass ? .84f : 1.f);
    m.sheen = neon ? 1.28f : glass ? 1.17f : phosphor ? .66f : plain ? .79f : 1.f;
    m.rimPower = neon ? 1.32f : glass ? 1.14f : plain ? .78f : 1.f;
    m.prepare ([=] (RGB c)
    {
        const auto ref = juceColour (c);
        if (phosphor)
        {
            const float light = ref.getPerceivedBrightness();
            const auto hue = base.withBrightness (1.f).withMultipliedSaturation (.76f);
            return rgb (hue.interpolatedWith (juce::Colours::white,sat ((light-.70f)*2.9f))) * light;
        }
        auto hue = ref.withRotatedHue (rotation).withSaturation (sat (ref.getSaturation()*vivid));
        if (paired)
        {
            // Tint the two studio lights separately. Rotating a whole pink/cyan
            // rig towards blue would turn its blue-black shadows green.
            const bool rimLight = ref.getRed() > ref.getGreen() + 24 && ref.getRed() > ref.getBlue() * .86f
                                  && ref.getBrightness() > .40f;
            const auto light = rimLight ? PinkXP::accent2 : base;
            const float shift = rimLight ? 0.f : std::clamp ((c.r-c.g)/1000.f,-.048f,.046f);
            hue = light.withRotatedHue (shift).withBrightness (ref.getBrightness())
                       .withSaturation (sat (ref.getSaturation()*vivid*(rimLight ? 1.38f : 1.f)));
        }
        if (glass) hue = hue.interpolatedWith (PinkXP::accent2,.09f*ref.getBrightness());
        if (plain) hue = hue.interpolatedWith (base,.075f*ref.getBrightness());
        auto out = rgb (hue);
        if (PinkXP::getCurrentSkin() == PinkXP::SkinId::pixelClassic)
            out = { 4.f*std::round (out.r*.25f),4.f*std::round (out.g*.25f),4.f*std::round (out.b*.25f) };
        return out;
    });
    if (steel) m.rim = RGB::mix (m.rim,m.white,.40f);
    if (finish == 2) { m.haze = m.haze*.53f; m.rimPower *= .78f; }
}

static void glint (juce::Graphics& g, float x, float y, float r, juce::Colour colour)
{
    if (r < 1.25f) return;
    juce::Path star;
    star.startNewSubPath (x+r,y);
    for (int i=1; i<8; ++i)
    {
        const float angle = tau*i/8;
        const float radius = i%2 != 0 ? std::max (.86f,.094f*r) : r;
        star.lineTo (x + radius*std::cos (angle), y + 1.25f*radius*std::sin (angle));
    }
    star.closeSubPath();
    g.setColour (colour);
    g.fillPath (star);
}
}

struct LiquidChromeModule::Scene
{
    liquid_chrome::Material material;
    liquid_chrome::Motion motion, shown;
    liquid_chrome::Shape shape;
    liquid_chrome::Raster renderer;
    juce::Image image;
    int finish = 0, droplets = 7, quality = 1;
    float bass = 1, stretch = 1, shine = 1, damping = .62f, speed = 1, zoom = 1;
    bool stars = true, glints = true;
    bool transparent = false, dirty = true;
    float elapsed = 1;
    int cachedSkin = -1, cachedFinish = -1;
    juce::uint32 cachedBase = 0, cachedSecondary = 0;

    void rasterise (int width, int height, int activeDrops)
    {
        using namespace liquid_chrome;
        if (image.getWidth() != width || image.getHeight() != height)
            image = juce::Image (juce::Image::ARGB, width, height, false, juce::SoftwareImageType());
        if (! image.isValid()) return;
        shown = motion;
        shape.layout (width,height,shown,activeDrops,zoom,stretch);
        juce::Image::BitmapData raw (image,juce::Image::BitmapData::writeOnly);
        auto* pixels = raw.data;
        const auto stride = raw.lineStride;
        renderer.render (width,height,shape,shown,material,transparent,shine,finish,
                        [=] (int x,int y,RGB c,float coverage)
        {
            auto& p = reinterpret_cast<juce::PixelARGB*> (pixels + y*stride)[x];
            if (coverage == 0) { p.setARGB (0,0,0,0); return; }
            p.setARGB ((juce::uint8) px (255*coverage), (juce::uint8) px(c.r),
                       (juce::uint8) px(c.g), (juce::uint8) px(c.b));
            if (coverage < 1) p.premultiply();
        });
        if (stars && ! transparent && width > 135 && height > 85)
        {
            // Position the stars deterministically. Hide them under the liquid.
            uint32_t seed = 13419;
            auto random = [&seed] { seed = 1664525u*seed+1013904223u; return seed >> 8; };
            const int count = std::clamp (width*height/1300,8,220);
            const auto tint = juceColour (material.ramp[648]*.48f+material.rim*.17f);
            for (int i=0; i<count; ++i)
            {
                const auto x = (int) (random() % (uint32_t)width), y = (int) (random() % (uint32_t)height);
                if (std::abs (x-width*.5f) < width*.33f && std::abs (y-height*.5f) < height*.43f) continue;
                auto& pixel = reinterpret_cast<juce::PixelARGB*> (pixels + y*stride)[x];
                if (pixel.getRed()+pixel.getBlue()+pixel.getGreen() < 72)
                    pixel.setARGB (255,tint.getRed(),tint.getGreen(),tint.getBlue());
            }
        }
        dirty = false;
    }
};

LiquidChromeModule::LiquidChromeModule (AnalyserHub& h)
    : LiveVisualModule (ModuleType::liquidChrome,h), scene (std::make_unique<Scene>()) {}
LiquidChromeModule::~LiquidChromeModule() = default;

void LiquidChromeModule::advanceVisual (float dt)
{
    auto& s = *scene;
    const auto& d = drive();
    s.elapsed += dt;
    const bool moved = s.motion.tick (dt,d.low*s.bass,d.mid,d.high,d.hit*s.bass,d.balance,d.level,s.speed,s.damping);
    const float period = 1.f / (s.quality == 0 ? 24.f : 36.f);
    // Carry fractional time so 60/120 Hz screens do not change fluid speed.
    if (moved && (s.elapsed >= period || d.level < .001f))
    {
        s.dirty = true;
        s.elapsed = std::fmod (s.elapsed,period);
    }
}

void LiquidChromeModule::paintContent (juce::Graphics& g, juce::Rectangle<int> area)
{
    if (area.getWidth() < 5 || area.getHeight() < 5) return;
    juce::Graphics::ScopedSaveState scope (g);
    if (! g.reduceClipRegion (area)) return;
    auto& s = *scene;
    const auto base = PinkXP::chartAnchor.getARGB(), secondary = PinkXP::accent2.getARGB();
    const int skin = (int) PinkXP::getCurrentSkin();
    if (s.cachedSkin != skin || s.cachedBase != base || s.cachedSecondary != secondary || s.cachedFinish != s.finish)
    {
        s.cachedSkin = skin; s.cachedBase = base; s.cachedSecondary = secondary; s.cachedFinish = s.finish;
        liquid_chrome::updateMaterial (s.material,s.finish);
        s.dirty = true;
    }
    const bool hide = PinkXP::shouldHideModuleBackplate();
    if (s.transparent != hide) { s.transparent = hide; s.dirty = true; }
    if (! hide)
        PinkXP::Craft::drawPanelWell (g,area,liquid_chrome::juceColour (s.material.sky));
    else if (PinkXP::isGreenScreenBackdrop())
        g.fillAll (PinkXP::chromaKeyGreen());
    const auto canvas = hide ? area : area.reduced (2);
    if (! g.reduceClipRegion (canvas)) return;
    const int w = canvas.getWidth(), h = canvas.getHeight();
    // Respect the panel aspect ratio while capping high-DPI and full-screen
    // work. No software surface is allocated at physical monitor resolution.
    const float budget = s.quality == 0 ? 61700.f : s.quality == 1 ? 168000.f : 355000.f;
    const float scale = std::min ({ 1.f, std::sqrt (budget/((float)w*h)), 1280.f / std::max (w,h) });
    const int iw = std::max (1,juce::roundToInt (scale*w)), ih = std::max (1,juce::roundToInt (scale*h));
    const int drops = std::min (w,h) < 100 || std::max (w,h) < 174 ? 0 : s.droplets;
    if (s.dirty || s.image.getWidth()!=iw || s.image.getHeight()!=ih || s.shape.count!=5+drops)
        s.rasterise (iw,ih,drops);
    if (! s.image.isValid()) return;
    g.setOpacity (1);
    if (iw == w && ih == h)
        g.drawImageAt (s.image,canvas.getX(),canvas.getY());
    else
    {
        g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
        g.drawImage (s.image,canvas.toFloat(),juce::RectanglePlacement::stretchToFit);
    }
    if (s.glints && s.shown.sparkle > .045f && std::min (w,h) >= 100)
    {
        const auto& shape = s.shape;
        auto flash = [&] (int ballIndex,float strength)
        {
            if (ballIndex >= shape.count) return;
            const auto& ball = shape.balls[(size_t)ballIndex];
            const float x = canvas.getX() + (shape.mx+(ball.x-.27f*ball.rx)*shape.scale) * w/iw;
            const float y = canvas.getY() + (shape.my+(ball.y-.73f*ball.ry)*shape.scale) * h/ih;
            const float light = liquid_chrome::sat (s.shown.sparkle*s.shine);
            const float radius = strength * shape.scale * w/iw * (.024f+.069f*light);
            liquid_chrome::glint (g,x,y,radius,liquid_chrome::juceColour (s.material.white).withAlpha (light));
        };
        flash (3,1.f); flash (6,.45f); flash (7,.38f);
    }
    if (! hide) PinkXP::Craft::drawCanvasFinishOverlay (g,canvas);
}

void LiquidChromeModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    using D = ParamDef;
    out.push_back (D::choice ("lcMaterial","Metal finish", { "Polished chrome","Iridescent alloy","Dark silver" },
                              "Reflections follow the active theme and skin.").in ("Liquid Chrome"));
    out.push_back (D::slider ("lcScale","Body size",.65,1.08,.01,"x"));
    out.push_back (D::slider ("lcDrops","Suspended droplets",0,7,1,"",
                              "Narrow panels hide the small droplets automatically."));
    out.push_back (D::slider ("lcBass","Bass pressure",0,2,.05,"x",
                              "Low notes and bass attacks compress the central body.").in ("Motion"));
    out.push_back (D::slider ("lcStretch","Lobe extension",.25,1.5,.05,"x",
                              "Midrange energy stretches the liquid toward its satellites."));
    out.push_back (D::slider ("lcShine","Treble sweep",0,1.8,.05,"x",
                              "High frequencies move a narrow reflection across the surface."));
    out.push_back (D::slider ("lcDamping","Liquid damping",.35,1,.05));
    out.push_back (D::slider ("lcSpeed","Flow speed",.25,2,.05,"x"));
    out.push_back (D::toggle ("lcFlares","Star glints").in ("Display"));
    out.push_back (D::toggle ("lcSky","Star field"));
    out.push_back (D::choice ("lcDetail","Surface detail", { "Power saver","Balanced","Fine detail" },
                              "Limits the rendering resolution independently of the window size."));
}
double LiquidChromeModule::getParamValue (const juce::String& id) const
{
    const auto& s = *scene;
    if (id == "lcMaterial") return s.finish;
    if (id == "lcScale") return s.zoom;
    if (id == "lcDrops") return s.droplets;
    if (id == "lcBass") return s.bass;
    if (id == "lcStretch") return s.stretch;
    if (id == "lcShine") return s.shine;
    if (id == "lcDamping") return s.damping;
    if (id == "lcSpeed") return s.speed;
    if (id == "lcFlares") return s.glints;
    if (id == "lcSky") return s.stars;
    if (id == "lcDetail") return s.quality;
    return 0;
}
void LiquidChromeModule::setParamValue (const juce::String& id, double value)
{
    if (! std::isfinite (value)) return;
    const float v = (float) std::clamp (value,0.0,7.0);
    auto& s = *scene;
    if (id == "lcMaterial") s.finish = std::clamp (juce::roundToInt (v),0,2);
    else if (id == "lcScale") s.zoom = std::clamp (v,.65f,1.08f);
    else if (id == "lcDrops") s.droplets = juce::roundToInt (v);
    else if (id == "lcBass") s.bass = std::min (v,2.f);
    else if (id == "lcStretch") s.stretch = std::clamp (v,.25f,1.5f);
    else if (id == "lcShine") s.shine = std::min (v,1.8f);
    else if (id == "lcDamping") s.damping = std::clamp (v,.35f,1.f);
    else if (id == "lcSpeed") s.speed = std::clamp (v,.25f,2.f);
    else if (id == "lcFlares") s.glints = v >= .5f;
    else if (id == "lcSky") s.stars = v >= .5f;
    else if (id == "lcDetail") s.quality = std::clamp (juce::roundToInt (v),0,2);
    else return;
    s.dirty = true;
    repaint();
}
