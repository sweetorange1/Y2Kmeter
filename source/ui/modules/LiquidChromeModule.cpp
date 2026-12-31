#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include <juce_opengl/juce_opengl.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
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
    std::array<RGB, 256> film {};
    RGB sky { 8,5,21 }, haze { 25,7,40 }, rim { 141,197,244 };
    RGB neon { 250,88,190 }, white { 255,247,255 };
    float rimPower = 1, sheen = 1;
    float lightTilt = .28f;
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
        for (int i=0; i<256; ++i)
        {
            const float a = tau*i/256.f;
            film[(size_t)i] = colour ({ 154+100*std::cos(a),154+100*std::cos(a-2.0944f),
                                        154+100*std::cos(a+2.0944f) });
        }
    }
};

// Integrate damped springs in seconds. Only energy moves the light rig;
// silence returns the liquid to equilibrium and freezes the reflection.
struct Motion
{
    float pressure = 0, velocity = 0, reach = 0, sparkle = 0, pan = 0, phase = 0, level = 0;
    float left = 0, right = 0;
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

// Interaction is expressed in the same coordinates as the liquid. The
// handle follows the pointer quickly, and a separate spring restores rest.
// No state from the pointer is written to a preset or to the audio path.
struct Gesture
{
    float x = 0, y = 0, downX = 0, downY = 0;
    float dx = 0, dy = 0, vx = 0, vy = 0, targetX = 0, targetY = 0;
    float tailX = 0, tailY = 0, tailVx = 0, tailVy = 0;
    float extentX = 2, extentY = 2;
    float waveAge = 1, waveAmount = 0, releaseTime = 0;
    bool held = false;
    bool moving() const noexcept
    {
        return dx!=0 || dy!=0 || vx!=0 || vy!=0 || tailX!=0 || tailY!=0 || tailVx!=0 || tailVy!=0;
    }
    bool active() const noexcept { return held || waveAge < 1 || moving(); }
    void drag (float px, float py, float strength) noexcept
    {
        targetX = std::clamp ((px-downX)*strength, std::min (0.f,-extentX-x), std::max (0.f,extentX-x));
        targetY = std::clamp ((py-downY)*strength, std::min (0.f,-extentY-y), std::max (0.f,extentY-y));
        const float distance = std::sqrt (targetX*targetX + targetY*targetY);
        if (distance > .5f)
        {
            // Smoothly stiffen at full extension instead of clipping to a hard stop.
            const float scale = (.5f+.52f*std::tanh ((distance-.5f)/.52f))/distance;
            targetX *= scale; targetY *= scale;
        }
    }
    void release() noexcept
    {
        held = false; targetX = targetY = releaseTime = 0;
        // Retain momentum from a flick, without flinging the body off screen.
        const float cap = 3.8f/std::max (3.8f,std::sqrt (vx*vx+vy*vy));
        vx *= cap; vy *= cap;
        const float extension = std::sqrt (dx*dx+dy*dy);
        if (waveAge>.42f && waveAmount>0 && extension>.15f)
        {
            waveAmount *= .56f*sat (extension*1.7f);
            waveAge = 0;
        }
    }
    bool tick (float dt, float damping) noexcept
    {
        if (! active()) return false;
        const bool ripple = waveAge < 1;
        waveAge = std::min (1.f,waveAge+dt*1.14f);
        const float beforeX = dx, beforeY = dy, beforeTailX = tailX, beforeTailY = tailY;
        const int steps = std::max (1,(int) std::ceil (dt * 150));
        const float h = dt/steps;
        const float k = held ? 62.f : 15.f;
        const float z = held ? .85f : std::clamp (damping*.89f,.37f,.89f);
        for (int i=0; i<steps; ++i)
        {
            vx += ((targetX-dx)*k*k-2*z*k*vx)*h;
            vy += ((targetY-dy)*k*k-2*z*k*vy)*h;
            dx += h*vx; dy += h*vy;
            const float loss = held ? 23.f : 13.f+7.f*damping;
            tailVx += ((dx-tailX)*184.f-loss*tailVx)*h;
            tailVy += ((dy-tailY)*184.f-loss*tailVy)*h;
            tailX += h*tailVx; tailY += h*tailVy;
        }
        if (! held) releaseTime += dt;
        if (std::abs (dx-targetX)+std::abs (dy-targetY)+std::abs (vx)+std::abs (vy)
            +std::abs (tailX-targetX)+std::abs (tailY-targetY)+std::abs (tailVx)+std::abs (tailVy) < .001f
            || (! held && releaseTime >= 1.65f))
        {
            dx = tailX = targetX; dy = tailY = targetY; vx = vy = tailVx = tailVy = 0;
        }
        return ripple || beforeX != dx || beforeY != dy || beforeTailX != tailX || beforeTailY != tailY;
    }
};

struct Sphere { float x, y, rx, ry, radius; };
constexpr int maxStamps = 48; // core + 40 orbit beads + 7 satellites
struct Shape
{
    std::array<Sphere,maxStamps> balls {};
    int count = 0, dropsUsed = 0, firstDrop = 0, hero = 0;
    int ringStart = -1, ringEnd = -1;
    float tilt = 0;
    bool rotated = false;
    float scale = 1, mx = 0, my = 0;
    void layout (int w, int h, const Motion& m, int drops, float zoom, float stretch,
                 int mode = 0, int petals = 6, float angle = -.30f, int sculpture = -1)
    {
        const bool vertical = (sculpture >= 0 || mode != 4) && h > w*1.18f;
        rotated = vertical;
        const float ratio = vertical ? (float)h/w : (float)w/h;
        const float narrow = sat ((1.95f-ratio)*1.18f);
        const float majorRadii[] { (drops > 0 ? 1.69f : 1.37f) - narrow*(drops > 0 ? .22f : .16f),
                                  1.22f,1.07f,.96f,.78f,1.23f };
        const float minorRadii[] { .91f+.04f*narrow, .865f, .91f, .91f, .90f, .81f };
        const float major = sculpture < 0 ? majorRadii[mode] : 1.19f;
        const float minor = sculpture < 0 ? minorRadii[mode]
                          : (sculpture == 3 || sculpture == 11 || sculpture == 13) ? 1.04f : .95f;
        scale = zoom*.5f * std::min ((vertical ? h : w)/major, (vertical ? w : h)/minor);
        mx = w*.5f + .043f*m.pan*scale;
        my = h*.5f;
        count = hero = 0;
        dropsUsed = drops;
        ringStart = ringEnd = -1;
        auto add = [&] (float x, float y, float radius, float sx = 1, float sy = 1)
        {
            if (sculpture < 0 && mode == 0) x *= 1-.125f*narrow;
            if (sculpture >= 0 && radius > .065f)
            {
                // Smooth deformation across the body: favour the nearer stereo
                // channel without letting the two halves pull apart at x=0.
                const float side = sat (.5f+.52f*x);
                const float depth = m.left + (m.right-m.left)*side;
                const float pull = stretch*sat (depth);
                const float bend = .061f*pull*std::sin (m.phase+1.45f*x);
                x *= 1.f+.052f*pull;
                y += bend;
                sy *= 1.f+.043f*pull;
            }
            balls[(size_t) count++] = vertical ? Sphere { -y,x,radius*sy,radius*sx,radius }
                                               : Sphere { x,y,radius*sx,radius*sy,radius };
        };
        const float b = m.pressure, a = m.reach, t = m.phase;
        const float drift = std::max (m.level,m.reach);
        const float sway = std::sin (t)*drift;
        const float shift = .082f*sway;
        const float spread = stretch*(.14f*b+.14f*a);
        if (sculpture >= 0)
        {
            // A different implicit surface for each style. Up to 40 kernels
            // form the main body, with seven spare for the user's droplets.
            // Same field for drag hit-testing, normals, refraction and export.
            const float puff = .031f*b + .008f*m.sparkle;
            const float wave = .045f*sway;
            auto loop = [&] (int n, auto stamp)
            {
                for (int i=0;i<n;++i)
                {
                    const float p = tau*i/n;
                    stamp (p, std::cos (p), std::sin (p));
                }
            };
            switch (sculpture)
            {
                case 0: // 8-bit invader
                    for (int i=-3;i<=3;++i)
                    {
                        const int j = std::abs(i);
                        add (.245f*i,.11f,.149f+puff*.67f,1.f,1.07f);
                        if (j<3 && j!=1) add (.245f*i,-.145f,.16f);
                        if (j<3) add (.245f*i,-.375f,.153f);
                        if (j==1 || j==3) add (.245f*i,.34f+wave,.142f,1.f,1.24f);
                        if (j==2) add (.245f*i,-.59f-shift,.104f);
                    }
                    break;
                case 1: // Desktop pointer
                    // Broad, continuous arrowhead with a bevel at the stem.
                    for (int j=0;j<=8;++j)
                    {
                        add (-.65f+.138f*j, -.55f+.058f*j, .141f+puff*.37f);
                        add (-.65f+.057f*j, -.55f+.131f*j, .136f+puff*.37f);
                    }
                    add (-.21f,-.13f,.30f+puff);
                    for (int j=0;j<=5;++j)
                        add (-.043f+.107f*j,.045f+.103f*j+wave,.156f+puff*.6f);
                    add (.73f,-.44f-shift,.092f+puff);
                    break;
                case 2: // Four waving panes
                    for (int side:{-1,1}) for (int row:{-1,1})
                    {
                        const float cx = side*(.444f+.027f*b) - row*.070f;
                        const float cy = row*.329f+side*(.070f+wave);
                        for (int j : {-1,1})
                            add (cx+.121f*j,cy+.032f*j,.206f+puff*.60f,1.04f,1.08f);
                    }
                    break;
                case 3: // Four-point chrome flare
                    add (0,0,.36f + puff);
                    for (int side:{-1,1})
                        for (int j=0;j<5;++j)
                        {
                            float r = .204f-j*.03f+puff*.65f;
                            add (side*(.285f+j*.16f+spread*.16f),wave,r,1.38f,.94f);
                            add (-wave,side*(.25f+j*.114f+spread*.11f),r,.82f,1.22f);
                        }
                    break;
                case 4: // Infinity, channel levels pull the lobes apart
                    loop (34,[&](float,float c,float d)
                    {
                        add ((.78f+.12f*(c>0 ? m.right : m.left))*c, .88f*c*d + wave*c, .145f+puff);
                    });
                    break;
                case 5: // Minimal hanging mobile
                    add (-.52f,-.15f+shift,.42f+puff);
                    add (.31f,.19f-wave,.51f-puff);
                    add (.67f,-.49f-shift,.16f+puff);
                    add (-.80f,.42f,.109f);
                    break;
                case 6: // Droplet breaking through an elliptical ripple
                    add (wave,-.175f+shift,.355f+puff);
                    add (wave,-.50f+shift,.17f);
                    add (0,-.66f+shift,.092f);
                    loop (28,[&](float,float c,float d)
                    {
                        add ((.87f+.20f*spread)*c, .385f + .23f*d, .109f+puff*.45f,1.28f,.83f);
                    });
                    break;
                case 7: // Crossed orbital paths
                    for (int s:{-1,1}) loop (20,[&](float,float c,float d)
                    {
                        add (.80f*c, .29f*d+s*(.451f+wave)*c,.119f+puff*.55f,1.10f,.93f);
                    });
                    break;
                case 8: // Phosphor sweep
                    // Constant projected pitch near the zero crossings avoids
                    // seams in the high-slope parts of the phosphor stroke.
                    for (int i=0;i<39;++i)
                    {
                        const float x = (i-19)/19.f;
                        const float gain = (.37f+.16f*b)*(1.f-.28f*x*x);
                        const float y = gain*std::sin (x*6.4f+wave*6);
                        add (x,y,.10f+puff*.61f,.97f,1.31f);
                    }
                    break;
                case 9: // MD, cut-corner cartridge
                    for (int s:{-1,1}) for (int j=-4;j<=4;++j)
                    {
                        if (!(s<0 && j==4)) add (.179f*j,s*.54f+wave,.146f+puff);
                        if (std::abs (j)<3) add (.72f*s,.19f*j,.151f+puff);
                    }
                    add (.53f,-.34f+wave,.196f);
                    add (0,0,.244f+puff);
                    add (.335f*std::cos(t),.28f*std::sin(t),.074f+puff);
                    break;
                case 10: // VCD hub and read head
                    loop (24,[&](float,float c,float d)
                    {
                        add (-.16f+.57f*c, .515f*d,.168f+puff);
                    });
                    add (-.16f,0,.137f+puff*.47f);
                    for (int i=0;i<6;i++)
                        add (.415f+.1f*i,.39f-.126f*i+shift,.126f);
                    break;
                case 11: // Leaping dolphin, dorsal fin and two tail lobes
                    add (-.40f,-.205f+shift,.318f+puff,1.31f,.95f);
                    add (-.011f,-.285f+shift,.28f+puff,1.45f,1.f);
                    add (.31f,-.176f+shift,.235f+puff);
                    add (.544f,.015f,.162f+puff);
                    add (.65f,.206f-wave,.112f+puff,1.f,1.36f);
                    add (.785f,.445f-shift,.118f,1.74f,.88f);
                    add (.521f,.475f-shift,.119f,1.51f,.9f);
                    add (-.84f,-.04f+shift,.139f,1.47f,.80f);
                    add (-.082f,-.56f+shift,.155f);
                    add (.034f,-.693f+shift,.095f);
                    add (-.18f,.072f+shift,.124f);
                    add (-.11f,.184f+shift,.099f);
                    break;
                case 12: // Purikura, inflated heart
                    for (int s:{-1,1})
                    {
                        add (s*(.338f+wave),-.254f,.432f+puff);
                        add (s*.24f,.07f,.376f+puff);
                        add (s*.124f,.348f,.263f);
                    }
                    add (0,.56f,.15f+puff);
                    break;
                case 13: // B1 bank of sliding faders
                    for (int i=-3;i<=3;i++)
                    {
                        const float x = i*.3f;
                        const float move = (.25f+.75f*drift)*std::sin (t*1.3f+i*1.19f);
                        add (x,.08f+move*.165f,.11f+puff*.5f,1.f,3.2f+move+spread);
                        add (x,-.53f+move*.115f,.092f+puff);
                    }
                    break;
                case 14: // Hinged clamshell, centre pivot
                    for (int s:{-1,1})
                    {
                        for (int j=-2;j<=2;++j)
                            add (.237f*j,s*(.411f+.049f*j+.051f*a)+wave,.182f+puff*.59f,1.14f,1.36f);
                    }
                    add (0,0,.096f,4.33f,.94f);
                    break;
                case 15: // Bubbles coalescing on a strong beat
                    // A loose column of small and large bubbles, distinct
                    // until a bass transient joins the two centre droplets.
                    add (-.209f,-.027f+shift,.33f+puff,1.12f,1.f);
                    add (.50f-.125f*b,.11f-wave,.234f+puff);
                    add (.15f+wave,-.536f+wave,.133f+puff*.47f);
                    add (.73f+wave,-.397f+shift,.083f+puff*.72f);
                    add (.047f+shift,.546f-wave,.115f+puff*.5f);
                    add (-.844f-wave,.303f-shift,.138f+puff*.76f);
                    add (-.701f+wave,-.414f+shift,.088f+puff*.62f);
                    break;
                case 16: // Handheld camcorder and lens hood
                    for (int j=-1;j<=1;++j)
                        add (-.31f+.304f*j,wave,.269f+puff,1.10f,1.56f);
                    add (-.44f,-.505f+wave,.14f,1.84f,.84f);
                    add (-.91f,-.24f+wave,.134f,1.f,1.37f);
                    for (int j=0;j<4;++j)
                        add (.292f+.167f*j,0,.12f+puff*.71f,1.f,1.46f+.75f*j);
                    break;
                default: // Three chrome shift slashes
                    for (int j=-1;j<=1;++j) for (int i=-3;i<=3;++i)
                        add (.562f*j-.086f*i,.164f*i+.096f*j*drift,.16f+puff*.76f,1.07f,1.f);
                    break;
            }
            firstDrop = count;
            for (int j=0;j<count;j++)
                if (balls[(size_t)j].ry > balls[(size_t)hero].ry) hero = j;
            const float edgeX = std::min (1.55f,.5f*(vertical ? h : w)/scale-.065f);
            for (int j=0;j<drops;++j)
            {
                const float side = j%2 ? 1.f : -1.f;
                const float nearChannel = side > 0.f ? m.right : m.left;
                const float x = side*edgeX*(.87f+.063f*std::sin (t+j));
                const float lift = .62f*std::cos (j*2.39996f+t*.35f) - .08f*nearChannel;
                add (x,lift,.038f+.009f*std::cos (j*4.f)+.017f*m.sparkle);
            }
            return;
        }
        if (mode != 0)
        {
            const float breath = .035f*drift*std::cos (t*2);
            if (mode == 1)
            {
                // The two ends respond to the original channels independently.
                const float gap = .49f + .19f*spread - .059f*b;
                const float lr = .454f+.064f*m.left, rr = .454f+.064f*m.right;
                add (-gap,-.17f+shift,lr,1+.13f*b,1-.095f*b);
                add ( gap, .17f-shift,rr,1+.13f*b,1-.095f*b);
                hero = m.left >= m.right ? 0 : 1;
            }
            else if (mode == 2)
            {
                // A closed, undulating annulus with an open centre.
                tilt = std::tan (angle)+.048f*sway;
                for (int j=0; j<12; ++j)
                {
                    const float p = tau*j/12.f + t*.5f;
                    const float r = .542f+.068f*spread+.026f*a*std::sin (p*3+t);
                    const float size = .202f+.019f*b+.016f*drift*std::sin (p*2-t);
                    const float x = r*1.22f*std::cos(p);
                    add (x,r*(.96f-.09f*b)*std::sin(p)+tilt*x,size);
                    if (balls[(size_t)j].y < balls[(size_t)hero].y) hero = j;
                }
            }
            else if (mode == 3)
            {
                add (0,0,.412f+.034f*b,1+.11f*b,1-.12f*b);
                for (int j=0; j<petals; ++j)
                {
                    const float p = tau*j/petals + t*.25f;
                    const float r = .491f + .12f*spread + .023f*drift*std::cos (p*2-t);
                    const float size = .288f - .014f*(petals-6) + .014f*b;
                    add (r*std::cos(p),r*std::sin(p),size);
                }
            }
            else if (mode == 4)
            {
                // Offset phases give a vertical exchange of volume. The
                // droplets return to a stable asymmetric stack in silence.
                const float lift = std::sin (t*1.35f)*(.10f*drift+.09f*a*stretch);
                add (.065f+.105f*sway,-.053f+.36f*lift,.403f+.044f*b,1+.12f*b,1-.09f*b);
                add (-.269f+.084f*sway, .441f-std::max (0.f,lift)-.072f*b,.302f-breath);
                add (.09f-.15f*sway,-.552f-std::min (0.f,lift)+.057f*b,.206f+breath);
                hero = 2;
            }
            else
            {
                // Keep the globe and orbital belt in separate depth layers.
                add (0,0,.501f+.034f*b,1+.13f*b,1-.11f*b);
                tilt = std::tan (angle)+.043f*sway;
                ringStart = count;
                for (int j=0; j<40; ++j)
                {
                    const float p = tau*j/40.f+t*.45f;
                    const float x = (.973f+.106f*spread)*std::cos(p);
                    const float y = (.17f+.025f*a)*std::sin(p) + tilt*x;
                    add (x,y,.070f+.008f*b+.004f*m.sparkle*std::cos (p*4));
                }
                ringEnd = count;
            }
            firstDrop = count;
            // Keep the decorative drops in negative space. Their excursions
            // contract in a compact panel, independent of the selected zoom.
            const float spanX = std::min (1.31f,.5f*(vertical ? h : w)/scale-.08f);
            const float spanY = std::min (.84f,.5f*(vertical ? w : h)/scale-.08f);
            constexpr float dropX[] { -.92f, .93f, -.64f, .63f, -.99f, .98f, .29f };
            constexpr float dropY[] { .62f, -.67f, -.88f, .82f, .04f, .12f, -.96f };
            for (int j=0; j<drops; ++j)
            {
                const auto p = t*.4f + j*2.39996f;
                const float sign = j%2==0 ? -1.f : 1.f;
                float x = spanX*(dropX[j]+.048f*drift*std::sin(p));
                float y = spanY*(dropY[j]+.095f*drift*std::cos(p));
                float r = .035f+.012f*std::cos(p*3);
                if (mode == 1 && j<2) { x = sign*.185f+shift; y = -sign*(.561f+breath); r = j==0 ? .095f : .115f; }
                if (mode == 4) x *= .78f;
                if (mode == 4 && j<2) { x = -sign*.50f+shift; y = -sign*.32f+.16f*sway; r = j==0 ? .124f : .094f; }
                if (mode == 5 && j==0)
                {
                    const float orbit = t*.55f-.56f;
                    x = .972f*std::cos(orbit); y = tilt*x+.165f*std::sin(orbit);
                    r = .139f+.026f*a;
                    ringEnd = count+1;
                }
                add (x,y,r);
            }
            return;
        }
        // The first lobe broadens under transient pressure. Lobes 1..4 fuse
        // with the body via the same smooth field as the small satellites.
        add (.02f*sway,.02f-.043f*b,.624f,1+.17f*b,1-.20f*b);
        add (-.53f-.84f*spread,-.14f+shift,.34f*(1+.06f*drift*std::sin (2*t)));
        add (.47f+1.12f*spread,.15f-shift,.43f*(1-.06f*drift*std::sin (2*t)));
        add (.17f-.115f*sway,-.43f-.144f*a+.026f*b,.24f);
        add (-.28f+.104f*sway,.36f+.13f*a+.036f*b,.254f);
        firstDrop = count;
        hero = 3;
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

struct V2
{
    float x = 0, y = 0;
    V2 operator+ (V2 p) const noexcept { return { x+p.x,y+p.y }; }
    V2 operator- (V2 p) const noexcept { return { x-p.x,y-p.y }; }
    V2 operator* (float amount) const noexcept { return { x*amount,y*amount }; }
    float dot (V2 p) const noexcept { return x*p.x+y*p.y; }
};

// A moving 2-D stream function, psi = (D.x*y-D.y*x) / (1+b*r^2)^2.
// Its curl has zero divergence: material follows the fingertip while the
// sides return around it. A slow, uniform component gives the rest of the
// body inertia. Integrating backwards finds the original material point,
// including holes and layered surfaces, without adding any new geometry.
struct Flow
{
    V2 origin, travel, step;
    float b = 0;
    int steps = 0;
    explicit Flow (const Gesture& g)
    {
        origin = { g.x,g.y };
        travel = { g.dx,g.dy };
        const V2 local = travel - V2 { g.tailX,g.tailY }*.37f;
        const float len = std::sqrt (local.dot (local));
        const float width = .455f+.48f*len;
        b = .5f/(width*width);
        steps = 2+(int) (len*6);
        step = local*(1.f/steps);
    }
    V2 reverseStep (V2 p) const noexcept
    {
        const float h = 1.f / (1.f+b*p.dot (p));
        const float curl = (step.x*p.y-step.y*p.x)*4.f*b*h*h*h;
        return step*(1-h*h) + V2 { p.y*curl,-p.x*curl };
    }
    V2 map (V2 pos, bool backwards) const noexcept
    {
        V2 p = pos-origin;
        if (backwards) p = p-travel;
        const float sign = backwards ? 1.f : -1.f;
        for (int i=0; i<steps; ++i)
        {
            const auto mid = p + reverseStep (p)*(.5f*sign);
            p = p + reverseStep (mid)*sign;
        }
        return (backwards ? origin : origin+travel) + p;
    }
};

// The inverse map is smooth on the scale of the liquid. Reuse a sparse
// grid of positions and Jacobians. Only the mapping is interpolated:
// field values, visibility, surface normals and lighting are evaluated
// from the live implicit geometry at every pixel.
struct Deformation
{
    struct Node
    {
        V2 p, du, dv;
        Node blend (const Node& n, float f) const noexcept
        {
            return { p+(n.p-p)*f, du+(n.du-du)*f, dv+(n.dv-dv)*f };
        }
    };
    struct Cell { uint8_t count = 0; uint8_t ids[maxStamps] {}; };
    struct Kernel { float x,y,invX,invY,depth; };
    static constexpr int bins = 24;
    std::array<Cell,bins*bins> cells {};
    std::array<Kernel,maxStamps> kernels {};
    std::array<float,4097> falloff {};
    std::vector<Node> grid;
    int stride = 0;
    float spacing = 0;

    Deformation()
    {
        for (size_t i=0; i<falloff.size(); ++i)
            falloff[i] = std::exp (1.7f*(1-i/640.f));
    }
    static int bin (float p) noexcept { return std::clamp ((int) ((p+2.f)*(bins*.25f)),0,bins-1); }
    void prepare (const Shape& shape, int w, int h, const Gesture& gesture)
    {
        for (auto& c : cells) c.count = 0;
        for (int i=0; i<shape.count; ++i)
        {
            const auto& s = shape.balls[(size_t)i];
            kernels[(size_t)i] = { s.x,s.y,1/(s.rx*s.rx),1/(s.ry*s.ry),1/(s.radius*s.radius) };
            const int x0 = std::max (0,bin (s.x-2.14f*s.rx)), x1 = std::min (bins-1,bin (s.x+2.14f*s.rx));
            const int y0 = std::max (0,bin (s.y-2.14f*s.ry)), y1 = std::min (bins-1,bin (s.y+2.14f*s.ry));
            for (int y=y0; y<=y1; ++y)
                for (int x=x0; x<=x1; ++x)
                {
                    auto& c = cells[(size_t)(y*bins+x)];
                    c.ids[c.count++] = (uint8_t)i;
                }
        }
        const Flow flow (gesture);
        const int pitch = std::clamp ((int)(shape.scale*.049f),2,12);
        spacing = 1.f/pitch;
        stride = w/pitch+4;
        const int rows = h/pitch+4;
        grid.resize ((size_t)stride*rows);
        const float unit = 1.f/shape.scale;
        for (int y=0; y<rows; ++y)
            for (int x=0; x<stride; ++x)
                grid[(size_t)(y*stride+x)].p = flow.map ({ ((x-1)*pitch+.5f-shape.mx)*unit,
                                                           ((y-1)*pitch+.5f-shape.my)*unit },true);
        const float diff = .5f*shape.scale*spacing;
        for (int y=1; y<rows-1; ++y)
            for (int x=1; x<stride-1; ++x)
            {
                auto* n = &grid[(size_t)(y*stride+x)];
                n->du = (n[1].p-n[-1].p)*diff;
                n->dv = (n[stride].p-n[-stride].p)*diff;
            }
    }
    Node sample (int x, int y) const noexcept
    {
        const float u = x*spacing, v = y*spacing;
        const int i = (int)u, j = (int)v;
        const auto* g = &grid[(size_t)((j+1)*stride+i+1)];
        return g[0].blend (g[1],u-i).blend (g[stride].blend (g[stride+1],u-i),v-j);
    }
    Accum evaluate (const Shape& shape, V2 p) const noexcept
    {
        if (std::abs (p.x)>=2 || std::abs (p.y)>=2) return {};
        const auto& c = cells[(size_t)(bin (p.y)*bins+bin (p.x))];
        Accum body {}, ring {};
        for (int k=0; k<c.count; ++k)
        {
            const int i = c.ids[k];
            const auto& a = kernels[(size_t)i];
            const float x = p.x-a.x, y = p.y-a.y, u = x*a.invX, v = y*a.invY;
            if (x*u>4.56f || y*v>4.56f) continue;
            const float r2 = (x*u+y*v)*640;
            if (r2>=4096) continue;
            const auto idx = (size_t)r2;
            const float w = falloff[idx]+(r2-(float)idx)*(falloff[idx+1]-falloff[idx]);
            auto& f = i>=shape.ringStart && i<shape.ringEnd ? ring : body;
            f.a += w; f.u += u*w; f.v += v*w; f.n += w*a.depth;
        }
        if (shape.ringStart>=0)
        {
            const float depth = shape.rotated ? -p.x-shape.tilt*p.y : p.y-shape.tilt*p.x;
            if ((depth>0 && ring.a>=1) || (body.a<1 && ring.a>body.a)) return ring;
        }
        return body;
    }
};

#include "LiquidChromeSoftware.inl"

struct Raster
{
    Deformation deformation;
    std::array<Stamp,maxStamps> stamps;
    RasterRows rows;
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
                 bool transparent, float shineAmount, int finish, Pixel write, const Gesture& gesture = {})
    {
        const bool warped = gesture.moving();
        if (warped)
            deformation.prepare (shape,w,h,gesture);
        else
            for (int i=0; i<shape.count; ++i) stamps[(size_t)i].prepare (shape,shape.balls[(size_t)i],w,h);
        const bool planet = shape.ringStart >= 0;
        const float wave = (1-gesture.waveAge)*gesture.waveAmount;
        const float inv = 1/shape.scale;
        const float refPhase = .75f*m.pressure + .25f*std::sin (m.phase) + .32f*m.sparkle;
        const float tilt = mat.lightTilt + m.pan*.16f;
        const float beam = .59f - .48f*m.sparkle + .18f*std::sin (m.phase*2.f)*m.level;
        const float highlight = (.12f + .74f*m.sparkle + .28f*m.level) * shineAmount;
        const float edge = .295f*shape.scale;
        const float cycle = finish == 1 ? .13f : finish == 2 ? .06f : .101f;
        const int lanes = RasterRows::canSplit (w,h) ? (int)rows.lanes.size() : 1;
        for (int i=0; i<lanes; ++i)
        {
            rows.lanes[(size_t)i].accum.resize ((size_t)w);
            if (planet) rows.lanes[(size_t)i].belt.resize ((size_t)w);
        }
        rows.run (w,h,[&] (RasterRows::Lane& lane, int begin, int end)
        {
            auto& accum = lane.accum;
            auto& belt = lane.belt;
            for (int j=begin; j<end; ++j)
            {
                if (! warped)
                {
                    std::fill (accum.begin(), accum.end(), Accum {});
                    if (planet) std::fill (belt.begin(), belt.end(), Accum {});
                    for (int i=0; i<shape.count; ++i)
                    {
                        const bool orbit = i>=shape.ringStart && i<shape.ringEnd;
                        stamps[(size_t)i].apply (j, orbit ? belt.data() : accum.data());
                    }
                }
                const float y = (j+.5f-shape.my)*inv;
                const float ySky = 1-y*y*1.30f;
                for (int i=0; i<w; ++i)
                {
                    auto f = accum[(size_t)i];
                    const float x = (i+.5f-shape.mx)*inv;
                    Deformation::Node point;
                    if (warped)
                    {
                        point = deformation.sample (i,j);
                        f = deformation.evaluate (shape,point.p);
                    }
                    else if (planet)
                    {
                        const auto& ring = belt[(size_t)i];
                        const float depth = shape.rotated ? -x - shape.tilt*y : y - shape.tilt*x;
                        if ((depth>0 && ring.a>=1) || (f.a<1 && ring.a>f.a)) f = ring;
                    }
                    const RGB bg = mat.sky + mat.haze*std::max (0.f,ySky-x*x*.27f);
                    if (f.a < .4f) { write (i,j,bg,transparent ? 0.f : 1.f); continue; }
                    if (wave>0)
                    {
                        // Perturb the surface normal, not its colour, so the wave
                        // refracts the actual studio lights of the chosen finish.
                        const float dx = (warped ? point.p.x : x)-gesture.x;
                        const float dy = (warped ? point.p.y : y)-gesture.y;
                        const float radius = std::sqrt (dx*dx+dy*dy+1e-7f);
                        const float q = radius - (.04f+gesture.waveAge*1.95f);
                        const float envelope = 1-std::abs(q)*3.f;
                        if (envelope>0)
                        {
                            const float slope = sine (25*q)*wave*envelope*envelope*std::sqrt (f.n*f.a)*.6f/radius;
                            f.u += slope*dx; f.v += slope*dy;
                        }
                    }
                    if (warped)
                    {
                        const V2 normal { f.u,f.v };
                        f.u = point.du.dot (normal); f.v = point.dv.dot (normal);
                    }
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
                    RGB colour = mat.ramp[(size_t)(1024*sat (.5f+.49f*t)+.5f)];
                    const float rim = 1-std::sqrt (nz2*norm);
                    const float hot = pow18 (sat (.43f*X+.79f*Y+.44f*Z));
                    const float strip = pow18 (sat (1-1.6f*std::abs (X-.36f*Y+.35f*Z+.19f))) * sat (Z+.3f);
                    const float sweep = pow18 (sat (1-2.1f*std::abs (X+beam-.28f*Y)));
                    if (finish == 3)
                    {
                        const float line = pow18 (sat (1-.69f*std::abs (t+.104f)));
                        colour = colour*.18f + mat.rim*(.075f*hot+.64f*line+.22f*rim);
                    }
                    else if (finish == 4)
                    {
                        const int phase = (int) (256*(.64f*Z+.19f*X+.25f*Y+.11f*refPhase));
                        const auto film = mat.film[(size_t)(phase & 255)];
                        colour = colour*.57f + film*(.28f+.0012f*(colour.r+colour.g+colour.b));
                    }
                    else if (finish == 5)
                    {
                        const float diffuse = sat (.52f+.18f*Y-.14f*X+.33f*Z);
                        colour = RGB::mix (mat.rim,mat.white,diffuse)*(.52f+.41f*diffuse)
                               + colour*.13f + mat.neon*(.18f*rim);
                    }
                    const RGB metal = colour*(.58f+.42f*sat (Z*3+.6f)) + mat.rim*(rim*rim*rim*mat.rimPower)
                                    + mat.white*((hot*hot*hot + strip*.83f)*mat.sheen) + mat.neon*(sweep*highlight);
                    write (i,j, transparent ? metal : RGB::mix (bg,metal,coverage), transparent ? coverage : 1.f);
                }
            }
        });
    }
};
}

// The GL and software paths share the same material and motion state.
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

// These light boxes sit in reflection space. The surface normals bend the
// slots around every droplet, including during a drag. Bake the rig once
// from the selected finish and palette, leaving the raster loop unchanged.
static void lightRig (Material& mat, PinkXP::SkinId skin)
{
    using Id = PinkXP::SkinId;
    mat.lightTilt = .28f;
    if (! PinkXP::isMillenniumSkin (skin)) return;
    auto lamp = [&] (float centre, float width, RGB tint, float power, float softness = .3f)
    {
        const int start = std::max (0, (int) ((centre - width + 1) * 512));
        const int end = std::min (1024, (int) ((centre + width + 1) * 512));
        for (int i = start; i <= end; ++i)
        {
            const float x = std::abs ((i / 512.f - 1.f - centre) / width);
            const float a = sat ((1 - x) / softness);
            auto& c = mat.ramp[(size_t) i];
            c = RGB::mix (c, tint, power * a * a * (3 - 2 * a));
        }
    };
    switch (skin)
    {
        case Id::blueberryMD: // twin oblique cuts in the translucent shell
            mat.lightTilt = .48f;
            lamp (.43f, .046f, mat.rim, .88f);
            lamp (.54f, .026f, mat.white, .78f);
            break;
        case Id::midnightVCD: // mirrored subtitle bars
            mat.lightTilt = 0;
            lamp (-.43f, .055f, mat.neon, .78f);
            lamp (-.345f, .017f, mat.white, .86f);
            lamp (.41f, .055f, mat.rim, .78f);
            lamp (.495f, .017f, mat.white, .86f);
            break;
        case Id::dolphinDeck: // stacked VFD slats
            mat.lightTilt = -.19f;
            for (int i = 0; i < 4; ++i)
                lamp (.35f + i * .095f, .034f, mat.rim, .88f - .13f * i);
            break;
        case Id::purikura: // bright die-cut white edge and soft flash
            mat.lightTilt = -.38f;
            mat.rim = RGB::mix (mat.rim, mat.white, .77f);
            mat.rimPower *= 1.52f;
            lamp (-.45f, .19f, mat.neon, .59f, 1.f);
            lamp (-.44f, .07f, mat.white, .88f, .9f);
            break;
        case Id::basementRave: // ticket barcode
            mat.lightTilt = .72f;
            lamp (.325f, .02f, mat.white, .93f);
            lamp (.414f, .052f, mat.neon, .87f);
            lamp (.527f, .02f, mat.white, .93f);
            lamp (.60f, .031f, mat.neon, .87f);
            break;
        case Id::flipPhone: // stepped LCD reflections, retaining sub-step motion
        {
            mat.lightTilt = .02f;
            const auto ramp = mat.ramp;
            for (size_t i = 0; i < ramp.size(); ++i)
                mat.ramp[i] = RGB::mix (ramp[i], ramp[(i + 16) / 32 * 32], .64f);
            mat.sheen *= .78f;
            break;
        }
        case Id::airPop: // broad, soft overhead diffuser
            mat.lightTilt = .14f;
            lamp (.57f, .32f, mat.rim, .69f, 1.f);
            lamp (.64f, .15f, mat.white, .82f, .91f);
            mat.rimPower *= 1.36f;
            break;
        case Id::miniDV: // zebra warning in the bright reflection
            mat.lightTilt = -.26f;
            for (int i = 0; i < 4; ++i)
                lamp (.735f + i * .061f, .017f, mat.sky, .85f);
            lamp (-.39f, .024f, mat.neon, .82f);
            break;
        case Id::redline: // three slashes, tilted against the default horizon
            mat.lightTilt = -.66f;
            for (int i = 0; i < 3; ++i)
                lamp (-.54f + i * .125f, .047f, i == 0 ? mat.white : mat.neon, .9f);
            break;
        default: break;
    }
}

static void updateMaterial (Material& m, int finish, int colourMap)
{
    using Style = PinkXP::FrameStyle;
    const auto style = PinkXP::getSkinTokens().frameStyle;
    const auto base = PinkXP::chartAnchor;
    const bool paired = PinkXP::Craft::hasDistinctAccent2();
    const float rotation = base.getHue() - juce::Colour (0xffec4d85).getHue();
    const float chroma = base.getSaturation() < .045f && !paired ? 0.f
                       : std::clamp (base.getSaturation()*1.18f+.22f, .20f, 1.f);
    const float saturation = finish == 1 ? 1.23f : finish == 2 ? .38f : finish == 3 ? .59f : 1.f;
    const bool glass = style == Style::frostedGlass;
    const bool phosphor = style == Style::crtPhosphor;
    const bool neon = style == Style::neonTube;
    const bool steel = style == Style::machinedChrome;
    const bool plain = style == Style::modernStudio;
    const float vivid = chroma * saturation * (neon ? 1.2f : steel ? .69f : glass ? .84f : 1.f);
    const auto palette = y2k::palette::paletteAtRoster (y2k::palette::standardVizRoster().data(),
                                                       y2k::palette::kStandardVizCount,colourMap);
    // The actual studio is dark in every skin. Sample the dark-surface LUT
    // during material setup only, including all shadow, rim and sky stops.
    const auto* lut = colourMap == 0 ? nullptr : &y2k::palette::getPaletteLut (palette,false);
    m.sheen = neon ? 1.28f : glass ? 1.17f : phosphor ? .66f : plain ? .79f : 1.f;
    m.rimPower = neon ? 1.32f : glass ? 1.14f : plain ? .78f : 1.f;
    m.prepare ([=] (RGB c)
    {
        const auto ref = juceColour (c);
        if (lut != nullptr)
        {
            // Treat the two physical light strips as distinct stops, even
            // when they have similar luminance. Keep highlights nearly white.
            const float light = ref.getPerceivedBrightness();
            const auto index = (size_t) px (255.f*(.075f+.82f*light)+.39f*(c.r-c.g));
            const auto lamp = (*lut)[index];
            const float finishChroma = saturation*(neon ? 1.2f : steel ? .77f : glass ? .87f : plain ? .82f : 1.f);
            const float strength = sat (lamp.getSaturation()*finishChroma*(.42f+.85f*ref.getSaturation())
                                        *sat ((1-light)*4.6f));
            const float value = sat (light*.63f+ref.getBrightness()*.37f+.1f*strength*light);
            auto out = rgb (lamp.withSaturation (strength).withBrightness (value));
            if (PinkXP::getCurrentSkin() == PinkXP::SkinId::pixelClassic)
                out = { 4.f*std::round (out.r*.25f),4.f*std::round (out.g*.25f),4.f*std::round (out.b*.25f) };
            return out;
        }
        if (phosphor)
        {
            const float light = ref.getPerceivedBrightness();
            const auto hue = base.withBrightness (1.f).withMultipliedSaturation (.76f);
            return rgb (hue.interpolatedWith (juce::Colours::white,sat ((light-.70f)*2.9f))) * light;
        }
        auto hue = ref.withRotatedHue (rotation).withSaturation (sat (ref.getSaturation()*vivid));
        if (paired && finish != 4)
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
    lightRig (m, PinkXP::getCurrentSkin());
    if (steel) m.rim = RGB::mix (m.rim,m.white,.40f);
    if (finish == 2) { m.haze = m.haze*.53f; m.rimPower *= .78f; }
    if (finish == 3) { m.sky = m.sky*.58f; m.haze = m.haze*.56f; m.rimPower *= 1.27f; }
    if (finish == 5) { m.rimPower *= .71f; m.sheen *= .72f; }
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

// ToyDirector owns the splash lifetime and invalidation. These specular
// splinters decay independently of the liquid's ongoing motion and clock.
struct Splash final : ToyActor
{
    juce::Point<float> origin;
    juce::Colour hot, cool, white;
    float span, angle;
    int rays;
    Splash (const ToyHit& hit, const ToyContext& ctx, const Material& mat)
        : origin (hit.pos), hot (juceColour (mat.neon)), cool (juceColour (mat.rim)),
          white (juceColour (mat.white)), angle (.53f*hit.kind+.29f*hit.id)
    {
        const auto level = ctx.level();
        const float scale = std::min (hit.rect.getWidth(),hit.rect.getHeight());
        const float factor = level == ToyLevel::Chill ? .7f : level == ToyLevel::Party ? 1.23f : 1.f;
        span = std::min (68.f*ctx.uiScale(),scale*.27f)*factor*(.89f+.28f*ctx.audioEnergy());
        rays = level == ToyLevel::Chill ? 5 : level == ToyLevel::Party ? 12 : 8;
        ttl = .56f*factor;
    }
    void step (float dt, ToyDirector&) override
    {
        age += dt;
        alive = age<ttl;
    }
    juce::Rectangle<float> getBounds() const override
    {
        const float r = span*1.29f+5;
        return { origin.x-r,origin.y-r,2*r,2*r };
    }
    void paint (juce::Graphics& g, ToyDirector&) override
    {
        const float p = sat (age/ttl), fade = 1-p;
        const auto skin = y2ktoy::resolveToySkin();
        for (int i=0; i<rays; ++i)
        {
            const float a = angle + tau*i/rays + .23f*std::sin (i*5.f);
            const float r = span*(.73f+.25f*std::cos (i*1.8f));
            const juce::Point<float> dir { std::cos (a),std::sin (a) };
            const auto at = origin + dir*(r*(1-.9f*fade*fade)) + juce::Point<float> (0,.23f*span*p*p);
            const auto end = at - dir*(r*.24f*fade);
            const auto tint = i%2==0 ? cool : hot;
            if (y2ktoy::isWindowsDesktopToy())
            {
                // Raised edge on a slender desktop glint.
                g.setColour (PinkXP::dark.withAlpha (.61f*fade));
                g.drawLine ({ end.translated (1,1),at.translated (1,1) },1.4f);
                g.setColour (tint.interpolatedWith (white,.4f).withAlpha (.86f*fade));
                g.drawLine ({ end,at },1.3f);
            }
            else
                y2ktoy::drawSkinSegment (g,skin,end,at,tint,white,.74f*fade);
            if (i%3==0)
            {
                if (PinkXP::isMillenniumSkin (PinkXP::getCurrentSkin()))
                    y2ktoy::drawPixelSpark (g,at.x,at.y,white,fade,5);
                else
                    glint (g,at.x,at.y,(1.7f+.047f*span)*fade,white.withAlpha (fade));
            }
        }
    }
};
}

#include "LiquidChromeGL.inl"

struct LiquidChromeModule::Scene
{
    liquid_chrome::Material material;
    liquid_chrome::Motion motion, shown;
    liquid_chrome::Shape shape;
    liquid_chrome::Raster renderer;
    liquid_chrome::Gesture gesture;
    juce::Image image;
    int finish = 0, droplets = 7, quality = 1, mode = 0, petals = 6, colourMap = 0;
    float angle = -17, ripple = 1, pull = 1;
    float bass = 1, stretch = 1, shine = 1, damping = .62f, speed = 1, zoom = 1;
    bool stars = true, glints = true;
    bool transparent = false, dirty = true, reservedClick = false;
    float elapsed = 1;
    int cachedFinish = -1, cachedMap = -1, sculpture = -1;
    juce::uint32 appearance = 0;

    std::unique_ptr<juce::OpenGLGraphicsContextCustomShader> shader;
    int frameWidth = 0, frameHeight = 0;
    bool glFrame = false;

    bool drawGl (LiquidChromeModule& owner, juce::Graphics& graphics, juce::Rectangle<int> canvas,
                 int width, int height, float dpi, int activeDrops)
    {
        using namespace liquid_chrome;
        using namespace juce::gl;
        auto* context = juce::OpenGLContext::getCurrentContext();
        if (! context || owner.isSoftwarePaintTarget() || quality == 0 || ! context->areShadersAvailable())
            return false;
        auto* host = context->getTargetComponent();
        if (! host || (host != &owner && ! host->isParentOf (&owner))) return false;
        auto& gc = graphics.getInternalContext();
        // A thumbnail or export can be painted on the GL thread but into a
        // software Image. The target itself must support the shader.
        auto imageType = gc.getPreferredImageTypeForTemporaryImages();
        if (! dynamic_cast<juce::OpenGLImageType*> (imageType.get())) return false;

        auto& table = LightTable::get (*context);
        if (table.failed) return false;
        if (! shader) shader = std::make_unique<juce::OpenGLGraphicsContextCustomShader> (chromeFragment);
        if (! shader->getProgram (gc))
        {
            table.failed = true; // retry when the host creates a new context
            return false;
        }

        const auto top = host->getLocalPoint (&owner, canvas.getTopLeft().toFloat()) * dpi;
        shown = motion;
        shape.layout (width,height,shown,activeDrops,zoom,stretch,mode,petals,angle*tau/360.f,sculpture);
        GLint oldUnit = GL_TEXTURE0, oldTexture = 0, oldAlignment = 4;
        bool enableBlend = false;
        GLint blend[4] {};
        shader->onShaderActivated = [&] (juce::OpenGLShaderProgram& program)
        {
            // JUCE has flushed all pending quads at this point. Use a separate
            // texture unit and leave the compositor's bindings untouched.
            glGetIntegerv (GL_ACTIVE_TEXTURE, &oldUnit);
            glActiveTexture (GL_TEXTURE3);
            glGetIntegerv (GL_TEXTURE_BINDING_2D, &oldTexture);
            glGetIntegerv (GL_UNPACK_ALIGNMENT, &oldAlignment);
            table.bind (material);
            program.setUniform ("spectrum", 3);
            enableBlend = ! glIsEnabled (GL_BLEND);
            if (enableBlend)
            {
                glGetIntegerv (GL_BLEND_SRC_RGB,&blend[0]);
                glGetIntegerv (GL_BLEND_DST_RGB,&blend[1]);
                glGetIntegerv (GL_BLEND_SRC_ALPHA,&blend[2]);
                glGetIntegerv (GL_BLEND_DST_ALPHA,&blend[3]);
                glEnable (GL_BLEND);
                glBlendFunc (GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            }
            program.setUniform ("fine",quality == 2 ? 1 : 0);
            program.setUniform ("origin",top.x,top.y,(float)width,(float)height);
            program.setUniform ("surface",shape.mx,shape.my,1.f/shape.scale,shape.tilt);
            program.setUniform ("ranges",shape.count,shape.ringStart,shape.ringEnd,shape.rotated ? 1 : 0);
            std::array<float,maxStamps*4> balls;
            std::array<float,maxStamps> depths;
            for (int i=0; i<shape.count; ++i)
            {
                const auto& ball = shape.balls[(size_t)i];
                auto* k = balls.data()+4*i;
                k[0] = ball.x; k[1] = ball.y; k[2] = 1.f/ball.rx; k[3] = 1.f/ball.ry;
                depths[(size_t)i] = 1.f/(ball.radius*ball.radius);
            }
            glUniform4fv (program.getUniformIDFromName ("kernels[0]"),shape.count,balls.data());
            program.setUniform ("depths[0]",depths.data(),shape.count);
            program.setUniform ("lighting",
                                .75f*shown.pressure + .25f*std::sin (shown.phase) + .32f*shown.sparkle,
                                material.lightTilt + shown.pan*.16f,
                                .59f - .48f*shown.sparkle + .18f*std::sin (shown.phase*2.f)*shown.level,
                                (.12f+.74f*shown.sparkle+.28f*shown.level)*shine);
            program.setUniform ("finish",(float)finish,material.rimPower,material.sheen,transparent ? 1.f : 0.f);
            auto set = [&] (const char* name, RGB c) { program.setUniform (name,c.r/255,c.g/255,c.b/255); };
            set ("sky",material.sky);
            set ("haze",material.haze);
            set ("rimLight",material.rim);
            set ("whiteLight",material.white);
            set ("neon",material.neon);
            const auto star = (material.ramp[648]*.48f+material.rim*.17f)*(1.f/255);
            const float density = stars && ! transparent && width>135 && height>85
                                ? std::min (1.f/1300,220.f/width/height) : 0.f;
            program.setUniform ("stars",star.r,star.g,star.b,density);
            const Flow flow (gesture);
            program.setUniform ("gesture",gesture.x,gesture.y,gesture.dx,gesture.dy);
            program.setUniform ("flow",flow.step.x,flow.step.y,gesture.moving() ? (float)flow.steps : 0.f,flow.b);
            program.setUniform ("wave",(1-gesture.waveAge)*gesture.waveAmount,.04f+gesture.waveAge*1.95f);
        };
        graphics.setColour (juce::Colours::white);
        shader->fillRect (gc,canvas);
        shader->onShaderActivated = {};
        if (enableBlend)
        {
            glDisable (GL_BLEND);
            glBlendFuncSeparate ((GLenum)blend[0],(GLenum)blend[1],(GLenum)blend[2],(GLenum)blend[3]);
        }
        glPixelStorei (GL_UNPACK_ALIGNMENT,oldAlignment);
        glBindTexture (GL_TEXTURE_2D,(GLuint)oldTexture);
        glActiveTexture ((GLenum)oldUnit);
        return true;
    }

    void rasterise (int width, int height, int activeDrops)
    {
        using namespace liquid_chrome;
        if (image.getWidth() != width || image.getHeight() != height)
            image = juce::Image (juce::Image::ARGB, width, height, false, juce::SoftwareImageType());
        if (! image.isValid()) return;
        shown = motion;
        shape.layout (width,height,shown,activeDrops,zoom,stretch,mode,petals,angle*tau/360.f,sculpture);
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
        },gesture);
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
    : LiveVisualModule (ModuleType::liquidChrome,h), scene (std::make_unique<Scene>())
{
}
LiquidChromeModule::~LiquidChromeModule() = default;

bool LiquidChromeModule::wantsIdleFrames() const noexcept
{
    return scene && scene->gesture.active();
}

#if defined(Y2K_PETJAM_INTEGRATED)
bool LiquidChromeModule::closestPetDrop (juce::Point<float> feet, juce::Point<float>& point) const
{
    // Reuse the last frame's glint projection, including the pull gesture.
    // Both renderers lay out the balls on the message thread.
    const auto& s = *scene;
    if (s.frameWidth <= 0 || s.frameHeight <= 0) return false;
    const auto canvas = getContentBounds().reduced (PinkXP::shouldHideModuleBackplate() ? 0 : 2).toFloat();
    const auto& shape = s.shape;
    float nearest = -1.f;
    const auto consider = [&] (int i)
    {
        const auto& ball = shape.balls[(size_t)i];
        liquid_chrome::V2 p { ball.x, ball.y - .73f * ball.ry };
        if (s.gesture.moving()) p = liquid_chrome::Flow (s.gesture).map (p, false);
        const juce::Point<float> projected {
            canvas.getX() + (shape.mx + p.x * shape.scale) * canvas.getWidth() / s.frameWidth,
            canvas.getY() + (shape.my + p.y * shape.scale) * canvas.getHeight() / s.frameHeight };
        if (! canvas.contains (projected)) return;
        const auto distance = projected.getDistanceSquaredFrom (feet);
        if (nearest < 0.f || distance < nearest) { nearest = distance; point = projected; }
    };
    for (int i = shape.firstDrop; i < shape.count; ++i) consider (i);
    if (nearest < 0.f && shape.hero < shape.count) consider (shape.hero);
    return nearest >= 0.f;
}
#endif

void LiquidChromeModule::onToyInteractionEnabledChanged (bool enabled)
{
    if (enabled || ! scene) return;
    scene->gesture = {};
    scene->dirty = true;
    repaint();
}

juce::Point<float> LiquidChromeModule::surfacePoint (juce::Point<float> p) const
{
    const auto canvas = getContentBounds().reduced (PinkXP::shouldHideModuleBackplate() ? 0 : 2);
    const auto& s = *scene;
    const auto& shape = s.shape;
    const int w = std::max (1,canvas.getWidth()), h = std::max (1,canvas.getHeight());
    const float x = (p.x-canvas.getX())*(s.frameWidth > 0 ? s.frameWidth : w)/w;
    const float y = (p.y-canvas.getY())*(s.frameHeight > 0 ? s.frameHeight : h)/h;
    return { (x-shape.mx)/shape.scale,(y-shape.my)/shape.scale };
}

bool LiquidChromeModule::toyAccepts (juce::Point<int> pos) const
{
    return isToyInteractionEnabled() && ! scene->reservedClick && ModulePanel::toyAccepts (pos)
           && ! isPanelChromePointerActive() && ! isResizeEdgePoint (pos)
           && ! getControlDrawerBounds().contains (pos);
}

bool LiquidChromeModule::toyHitTest (juce::Point<int> pos, ToyHit& out) const
{
    if (! toyAccepts (pos)) return false;
    out.kind = 1 + scene->mode;
    out.rect = getContentBounds().toFloat();
    out.pos = pos.toFloat();
    const auto& shape = scene->shape;
    auto p = surfacePoint (out.pos);
    if (scene->gesture.moving())
    {
        const auto loc = liquid_chrome::Flow (scene->gesture).map ({ p.x,p.y },true);
        p = { loc.x,loc.y };
    }
    float nearest = 1e12f;
    for (int i=0; i<shape.count; ++i)
    {
        const auto& b = shape.balls[(size_t)i];
        const float u = (p.x-b.x)/b.rx, v = (p.y-b.y)/b.ry;
        const float distance = (std::sqrt (u*u+v*v)-1)*b.radius;
        if (distance<nearest) { nearest = distance; out.id = i; }
    }
    out.v[0] = p.x; out.v[1] = p.y; out.v[2] = scene->motion.level;
    return true;
}

void LiquidChromeModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    if (! toyAccepts (hit.pos.roundToInt()) || ctx.level() == ToyLevel::Off) return;
    // The native JUCE mouseDown normally started this same ripple. An
    // independently dispatched Toybox poke also works, without grabbing.
    if (! scene->gesture.held) startRipple (hit.pos,false);
    ctx.addModuleActorCapped (std::make_unique<liquid_chrome::Splash> (hit,ctx,scene->material),5);
}

void LiquidChromeModule::mouseDown (const juce::MouseEvent& e)
{
    scene->reservedClick = ! e.mods.isLeftButtonDown() || e.mods.isPopupMenu()
                           || e.mods.isAltDown() || e.mods.isCommandDown();
    if (scene->reservedClick) return ModulePanel::mouseDown (e);
    ModulePanel::mouseDown (e);
    if (toyAccepts (e.getPosition())) startRipple (e.position,true);
}

void LiquidChromeModule::startRipple (juce::Point<float> pos, bool held)
{
    auto& s = *scene;
    if (s.ripple<=0 && s.pull<=0) return;
    if (! s.frameWidth)
    {
        auto canvas = getContentBounds().reduced (PinkXP::shouldHideModuleBackplate() ? 0 : 2);
        if (canvas.isEmpty()) return;
        s.shape.layout (canvas.getWidth(),canvas.getHeight(),s.motion,s.droplets,s.zoom,s.stretch,
                        s.mode,s.petals,s.angle*liquid_chrome::tau/360.f, isThemeExclusive() ? y2k::exclusive::index() : -1);
    }
    auto& g = s.gesture;
    g = {};
    const auto p = surfacePoint (pos);
    g.x = g.downX = p.x; g.y = g.downY = p.y;
    g.extentX = .92f*s.shape.mx/s.shape.scale;
    g.extentY = .92f*s.shape.my/s.shape.scale;
    // An empty centre (the ring) or the area around a drop still works.
    // Anchor the distortion on the nearest surface while preserving the
    // initial pointer for drift-free, relative dragging.
    float best = 1e12f;
    for (int i=0; i<s.shape.count; ++i)
    {
        const auto& b = s.shape.balls[(size_t)i];
        const float dx = (p.x-b.x)/b.rx, dy = (p.y-b.y)/b.ry;
        const float d = std::sqrt (dx*dx+dy*dy);
        if (d<=1) { g.x = p.x; g.y = p.y; break; }
        if ((d-1)*b.radius < best)
        {
            best = (d-1)*b.radius;
            g.x = b.x+(p.x-b.x)*.80f/d;
            g.y = b.y+(p.y-b.y)*.80f/d;
        }
    }
    g.held = held;
    g.waveAmount = s.ripple;
    g.waveAge = s.ripple>0 ? 0.f : 1.f;
    s.dirty = true;
    repaint();
}

void LiquidChromeModule::mouseDrag (const juce::MouseEvent& e)
{
    auto& s = *scene;
    if (! s.gesture.held || isPanelChromePointerActive()) return ModulePanel::mouseDrag (e);
    const auto p = surfacePoint (e.position);
    const bool initial = s.gesture.targetX == 0 && s.gesture.targetY == 0;
    s.gesture.drag (p.x,p.y,s.pull);
    if (initial)
    {
        // A short flick can start and finish between two display frames.
        s.gesture.dx = .56f*s.gesture.targetX;
        s.gesture.dy = .56f*s.gesture.targetY;
        s.dirty = true;
        repaint();
    }
}

void LiquidChromeModule::mouseUp (const juce::MouseEvent& e)
{
    scene->reservedClick = false;
    if (scene->gesture.held) scene->gesture.release();
    ModulePanel::mouseUp (e);
}

void LiquidChromeModule::advanceVisual (float dt)
{
    auto& s = *scene;
    const auto& d = drive();
    s.elapsed += dt;
    const auto smooth = [&] (float before,float target)
    {
        if (! isThemeExclusive() || std::abs (before-target) < .0005f) return target;
        const float rate = target>before ? 14.f : 6.f;
        return before+(target-before)*(1.f-std::exp (-std::clamp (dt,0.f,.10f)*rate));
    };
    const float nextLeft = smooth (s.motion.left,d.left.level);
    const float nextRight = smooth (s.motion.right,d.right.level);
    const bool channels = (s.mode == 1 || isThemeExclusive())
                       && (s.motion.left != nextLeft || s.motion.right != nextRight);
    s.motion.left = nextLeft; s.motion.right = nextRight;
    const bool moved = s.motion.tick (dt,d.low*s.bass,d.mid,d.high,d.hit*s.bass,d.balance,d.level,s.speed,s.damping);
    const bool disturbed = s.gesture.tick (dt,s.damping);
    const float period = 1.f / (s.quality == 0 ? 24.f : 36.f);
    // Carry fractional time so 60/120 Hz screens do not change fluid speed.
    if ((moved || channels || disturbed) && (s.elapsed >= period || ((moved || channels) && d.level < .001f)
                                               || (disturbed && ! s.gesture.active())))
    {
        s.dirty = true;
        s.elapsed = std::fmod (s.elapsed,period);
    }
}

void LiquidChromeModule::themeExclusiveChanged()
{
    scene->dirty = true;
}

void LiquidChromeModule::paintContent (juce::Graphics& g, juce::Rectangle<int> area)
{
    if (area.getWidth() < 5 || area.getHeight() < 5) return;
    juce::Graphics::ScopedSaveState scope (g);
    if (! g.reduceClipRegion (area)) return;
    auto& s = *scene;
    const int sculpture = isThemeExclusive() ? y2k::exclusive::index() : -1;
    if (s.sculpture != sculpture) { s.sculpture = sculpture; s.dirty = true; }
    const auto generation = PinkXP::getAppearanceGeneration();
    if (s.appearance != generation || s.cachedMap != s.colourMap || s.cachedFinish != s.finish)
    {
        s.appearance = generation; s.cachedMap = s.colourMap; s.cachedFinish = s.finish;
        liquid_chrome::updateMaterial (s.material,s.finish,s.colourMap);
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
    const float dpi = juce::jlimit (1.f,4.f,g.getInternalContext().getPhysicalPixelScaleFactor());
    int iw = juce::roundToInt (dpi*w), ih = juce::roundToInt (dpi*h);
    const int drops = std::min (w,h) < 100 || std::max (w,h) < 174 ? 0 : s.droplets;
    if (s.drawGl (*this,g,canvas,iw,ih,dpi,drops))
    {
        if (! s.glFrame) s.renderer.rows.scaled = {};
        s.glFrame = true;
        s.dirty = false;
    }
    else
    {
        // Native pop-outs, offline exports and unsupported drivers retain
        // their own bounded raster, never a GPU image or a synchronous readback.
        const auto targetW = iw, targetH = ih;
        const bool parallel = juce::SystemStats::getNumCpus() >= 6;
        const float budget = s.quality == 0 ? 61700.f
                           : s.quality == 1 ? (parallel ? 720000.f : 275000.f)
                                            : (parallel ? 1600000.f : 560000.f);
        const float scale = std::min ({ dpi, std::sqrt (budget/((float)w*h)), 2048.f/std::max(w,h) });
        iw = std::max (1,juce::roundToInt (scale*w));
        ih = std::max (1,juce::roundToInt (scale*h));
        const bool redraw = s.glFrame || s.dirty || s.image.getWidth()!=iw || s.image.getHeight()!=ih || s.shape.dropsUsed!=drops;
        if (redraw)
            s.rasterise (iw,ih,drops);
        s.glFrame = false;
        if (! s.image.isValid()) return;
        g.setOpacity (1);
        auto& rows = s.renderer.rows;
        const bool exact = iw == targetW && ih == targetH;
        const bool useScale = ! exact && s.quality != 0 && (int64_t)targetW*targetH <= 9000000
                              && dynamic_cast<juce::LowLevelGraphicsSoftwareRenderer*> (&g.getInternalContext());
        if (useScale) rows.scale (s.image,targetW,targetH,redraw,s.transparent);
        else rows.scaled = {};
        if (exact || rows.scaled.isValid())
        {
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            g.drawImageTransformed (exact ? s.image : rows.scaled,
                                    juce::AffineTransform::scale (1.f/dpi)
                                    .translated ((float)canvas.getX(),(float)canvas.getY()));
        }
        else
        {
            g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
            g.drawImage (s.image,canvas.toFloat(),juce::RectanglePlacement::stretchToFit);
        }
    }
    s.frameWidth = iw;
    s.frameHeight = ih;
    if (s.glints && s.shown.sparkle > .045f && std::min (w,h) >= 100)
    {
        const auto& shape = s.shape;
        auto flash = [&] (int ballIndex,float strength)
        {
            if (ballIndex >= shape.count) return;
            const auto& ball = shape.balls[(size_t)ballIndex];
            liquid_chrome::V2 point { ball.x-.27f*ball.rx,ball.y-.73f*ball.ry };
            if (s.gesture.moving()) point = liquid_chrome::Flow (s.gesture).map (point,false);
            const float x = canvas.getX() + (shape.mx+point.x*shape.scale) * w/iw;
            const float y = canvas.getY() + (shape.my+point.y*shape.scale) * h/ih;
            const float light = liquid_chrome::sat (s.shown.sparkle*s.shine);
            const float radius = strength * shape.scale * w/iw * (.024f+.069f*light);
            liquid_chrome::glint (g,x,y,radius,liquid_chrome::juceColour (s.material.white).withAlpha (light));
        };
        flash (shape.hero,1.f);
        if (drops>1) flash (shape.firstDrop+1,.45f);
        if (drops>2) flash (shape.firstDrop+2,.38f);
    }
    if (! hide) PinkXP::Craft::drawCanvasFinishOverlay (g,canvas);
}

void LiquidChromeModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    using D = ParamDef;
    out.push_back (D::choice ("lcShape","Liquid shape",
                              { "Original liquid","Twin drops","Star ring","Flower crown","Lava lamp","Planet" },
                              "Twin drops respond to the left and right channels independently.").in ("Style"));
    out.push_back (D::choice ("lcMaterial","Metal finish",
                              { "Polished chrome","Iridescent alloy","Dark silver","Black titanium",
                                "Iridescent film","Pearlescent ceramic" },
                              "Change the surface finish without changing its palette.").in ("Style"));
    out.push_back (D::choice ("colorMap","Color map",y2k::palette::standardVizLabels(),
                              "Recolour the studio lights, shadows and reflected highlights.").in ("Style"));
    out.push_back (D::slider ("lcPetals","Petal count",4,10,1)
                        .in ("Style").when ([this] { return ! isThemeExclusive() && scene->mode == 3; }));
    out.push_back (D::slider ("lcInclination","Ring tilt",-25,25,1,"deg")
                        .in ("Style").when ([this] { return ! isThemeExclusive() && (scene->mode == 2 || scene->mode == 5); }));
    out.push_back (D::slider ("lcScale","Body size",.65,1.08,.01,"x").in ("Display"));
    out.push_back (D::slider ("lcDrops","Suspended droplets",0,7,1,"",
                              "Narrow panels hide the small droplets automatically.").in ("Display"));
    out.push_back (D::slider ("lcBass","Bass pressure",0,2,.05,"x",
                              "Low notes and bass attacks compress the central body.").in ("Motion"));
    out.push_back (D::slider ("lcStretch","Lobe extension",.25,1.5,.05,"x",
                              "Midrange energy stretches the liquid toward its satellites.").in ("Motion"));
    out.push_back (D::slider ("lcShine","Treble sweep",0,1.8,.05,"x",
                              "High frequencies move a narrow reflection across the surface.").in ("Motion"));
    out.push_back (D::slider ("lcDamping","Liquid damping",.35,1,.05).in ("Motion"));
    out.push_back (D::slider ("lcSpeed","Flow speed",.25,2,.05,"x").in ("Motion"));
    out.push_back (D::toggle ("lcFlares","Star glints").in ("Display"));
    out.push_back (D::toggle ("lcSky","Star field").in ("Display"));
    out.push_back (D::choice ("lcDetail","Surface detail", { "Power saver","Balanced","Fine detail" },
                              "Power saver limits resolution. Balanced renders at display resolution on supported GPUs. Fine detail also smooths reflections.").in ("Display"));
    out.push_back (D::slider ("lcRipple","Ripple strength",0,2,.05,"x",
                              "Click to send a ripple across the surface, even when the music stops.").in ("Interact"));
    out.push_back (D::slider ("lcPull","Drag stretch",0,2,.05,"x",
                              "Drag the surface to stretch the liquid. Release to let it flow back.").in ("Interact"));
}
double LiquidChromeModule::getParamValue (const juce::String& id) const
{
    const auto& s = *scene;
    if (id == "colorMap") return s.colourMap;
    if (id == "lcShape") return s.mode;
    if (id == "lcPetals") return s.petals;
    if (id == "lcInclination") return s.angle;
    if (id == "lcRipple") return s.ripple;
    if (id == "lcPull") return s.pull;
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
    if (id == "lcShape")
    {
        s.mode = std::clamp (juce::roundToInt (v),0,5);
        s.gesture = {};
    }
    else if (id == "colorMap")
        s.colourMap = juce::roundToInt (std::clamp (value,0.,double (y2k::palette::kStandardVizCount-1)));
    else if (id == "lcPetals") s.petals = juce::roundToInt (std::clamp (value,4.,10.));
    else if (id == "lcInclination") s.angle = (float) std::clamp (value,-25.,25.);
    else if (id == "lcRipple") s.ripple = std::min (v,2.f);
    else if (id == "lcPull") s.pull = std::min (v,2.f);
    else if (id == "lcMaterial") s.finish = std::clamp (juce::roundToInt (v),0,5);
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
