#include "source/ui/Millennium.h"
#include "source/ui/SkinCraft.h"

namespace PinkXP::Millennium
{
namespace
{
    using Graphics = juce::Graphics;
    using Colour = juce::Colour;

    void rect (Graphics& g, Box b, Colour c)
    {
        if (! b.isEmpty()) { g.setColour (c); g.fillRect (b); }
    }

    // The marks are also used in the workspace artwork. Keep the integer grid
    // for the tiny keycap and scale the runs, not an interpolated bitmap.
    void symbol (Graphics& g, SkinId skin, Box b, Colour c)
    {
        static constexpr unsigned short marks[][11] = {
            { 0x7fe,0x471,0x489,0x505,0x521,0x505,0x489,0x471,0x401,0x5fd,0x7ff },
            { 0x400,0x600,0x700,0x7c0,0x7f0,0x7fc,0x7f0,0x7c0,0x700,0x600,0x400 },
            { 0x030,0x070,0x1fc,0x3fe,0x6e7,0x7b3,0x630,0x402,0x007,0x005,0x000 },
            { 0x000,0x38e,0x7df,0x5ff,0x7ff,0x3fe,0x1fc,0x0f8,0x070,0x020,0x000 },
            { 0x783,0x4c7,0x4c3,0x4c3,0x783,0x4c3,0x4c3,0x4c3,0x783,0x000,0x7ff },
            { 0x000,0x7ff,0x401,0x603,0x506,0x48d,0x471,0x401,0x401,0x7ff,0x000 }
        };
        static_assert (std::size (marks) == (size_t) SkinId::flipPhone - (size_t) SkinId::blueberryMD + 1);
        if (! isMillenniumSkin (skin) || b.isEmpty()) return;
        auto& mask = marks[(int) skin - (int) SkinId::blueberryMD];
        const int s = juce::jmin (b.getWidth(), b.getHeight());
        b = b.withSizeKeepingCentre (s, s);
        g.setColour (c);
        for (int y = 0; y < 11; ++y)
            for (int x = 0; x < 11;)
            {
                if ((mask[y] & (1024 >> x)) == 0) { ++x; continue; }
                const int start = x++;
                while (x < 11 && (mask[y] & (1024 >> x))) ++x;
                g.fillRect (b.getX() + start*s/11, b.getY() + y*s/11,
                            x*s/11 - start*s/11, (y+1)*s/11 - y*s/11);
            }
    }

    void studs (Graphics& g, int x, int y, Colour c)
    {
        g.setColour (c);
        g.drawRect (x, y, 8, 8);
        g.drawLine ((float) x+2.f, (float) y+6.f, (float) x+6.f, (float) y+2.f, 1.5f);
    }

    void spot (Graphics& g, int x, int y, Colour c)
    {
        g.setColour (c);
        g.fillRect (x+2,y,5,2);
        g.fillRect (x,y+1,3,4);
        g.fillRect (x+6,y+2,3,3);
        g.fillRect (x+4,y+5,4,2);
    }
}

juce::Colour titleBase() noexcept
{
    switch (getCurrentSkin())
    {
        case SkinId::blueberryMD: return face;
        case SkinId::midnightVCD: return content;
        case SkinId::dolphinDeck: return content;
        case SkinId::purikura: return face;
        case SkinId::basementRave: return sel;
        case SkinId::flipPhone: return face;
        default: return sel;
    }
}

juce::Colour titleInk() noexcept
{
    if (getCurrentSkin() == SkinId::basementRave) return selInk;
    return Craft::readableAccentOn (getCurrentSkin() == SkinId::purikura ? ink : sel, titleBase(), 5.f);
}

juce::Colour edgeInk (Colour b) noexcept
{
    return Craft::readableAccentOn (sel, b, 3.f);
}

void drawMark (Graphics& g, Box b, Colour c, bool active)
{
    symbol (g, getCurrentSkin(), b, active ? c : c.withMultipliedAlpha (.52f));
}

void drawFrame (Graphics& g, Box b, Colour base, Relief depth)
{
    if (b.isEmpty() || b.reduced (2).contains (g.getClipBounds())) return;
    Graphics::ScopedSaveState state (g);
    if (! g.reduceClipRegion (b)) return;
    const bool raised = depth == Relief::raised;
    const auto key = edgeInk (base);
    const auto shade = base.interpolatedWith (key, raised ? .44f : .70f);
    const auto second = Craft::readableAccentOn (accent2, base, 3.f);
    const int x=b.getX(), y=b.getY(), w=b.getWidth(), h=b.getHeight();
    g.setColour (shade);
    g.drawRect (b, 2);
    switch (getCurrentSkin())
    {
        case SkinId::blueberryMD:
            g.setColour (key);
            g.drawRect (b, 1);
            rect (g, {x+2, raised ? y+1 : y+h-2, w-4,1}, base.brighter (.48f));
            for (int j : { x, x+w-2 })
                rect (g, {j,y+3,2,juce::jmin (6,h-6)}, second);
            break;
        case SkinId::midnightVCD:
            rect (g, {x,y,w,1}, key);
            rect (g, {raised ? x : x+w-2,y,2,h}, key);
            rect (g, {x,y+h-2,w,2}, raised ? base.darker (.85f) : second);
            break;
        case SkinId::dolphinDeck:
            g.setColour (base.darker (.6f)); g.drawRect (b, 1);
            rect (g, {x+3,y+h-2,w-6,1}, raised ? key : second);
            break;
        case SkinId::purikura:
            g.setColour (readableInkOn (base)); g.drawRect (b);
            rect (g, {x+1,y+1,w-2,1}, raised ? base.brighter (.8f) : shade);
            rect (g, {x+1,y+h-2,w-2,1}, raised ? key : second);
            break;
        case SkinId::basementRave:
            g.setColour (key); g.drawRect (b, 2);
            if (w >= 18) rect (g, {x+w-8,y,6,2}, second);
            break;
        case SkinId::flipPhone:
            g.setColour (key); g.drawRect (b, 1);
            g.setColour (raised ? base : shade); g.drawRect (b.reduced (1), 1);
            break;
        default: break;
    }
}

void drawKey (Graphics& g, Box b, Colour base, Relief depth)
{
    rect (g, b, base);
    drawFrame (g, b, base, depth);
}

void drawBand (Graphics& g, Box b, bool module, int labelWidth)
{
    Graphics::ScopedSaveState state (g);
    if (! g.reduceClipRegion (b)) return;
    const auto base = titleBase(), front = titleInk();
    const auto aux = Craft::readableAccentOn (accent2, base, 3.f);
    const int x=b.getX(), y=b.getY(), w=b.getWidth(), h=b.getHeight(), m=b.getCentreY();
    rect (g, b, base);
    rect (g, {x,y+h-2,w,2}, front.withAlpha (.52f));
    // Leave all text and action targets clear, including translated user labels.
    // The editor's live title has its own controls over the bar.
    const int start = x + juce::jmax (ui (32), labelWidth + ui (34));
    const int end = b.getRight() - ui (70);
    const int span = end - start;
    const bool space = module && span >= 22 && h >= 12;
    switch (getCurrentSkin())
    {
        case SkinId::blueberryMD:
            rect (g, {x,y,w,1}, front.withAlpha (.76f));
            if (space)
            {
                const int leads = span > 72 ? end - 53 : end - 13;
                rect (g, {start,m-2,leads-start,1}, front.withAlpha (.5f));
                rect (g, {start+5,m+1,leads-start-5,1}, front.withAlpha (.34f));
                studs (g, end-10,m-4,front);
                if (span > 72)
                {
                    // The bright locking tab is a printed feature of the clear case.
                    rect (g,{end-51,m-6,34,12},base.darker (.8f));
                    rect (g,{end-49,m-4,18,8},aux);
                    for (int dx=45;dx>=37;dx-=4) rect (g,{end-dx,m-3,2,6},base);
                }
                for (int k=0; k<juce::jmin ((leads-start)/4,6); ++k)
                    rect (g, {start+3*k,m-4,2,8}, k == 0 ? aux : base.brighter (.45f));
                if (span > 128)
                {
                    for (int i=start+37;i<leads-26;i+=78)
                    {
                        g.setColour (front.withAlpha (.45f));
                        for (int d=0;d<3;++d)
                            g.drawLine ((float) i+d*4,(float) m+6,(float) i+d*4+9,(float) m-6,1.5f);
                    }
                }
            }
            break;
        case SkinId::midnightVCD:
            rect (g, {x,y+h-2,w/3,2}, aux);
            if (space)
                for (int i=0; i<4; ++i) rect (g,{end-20+i*5,m-1,3,3}, i<2 ? aux : front);
            break;
        case SkinId::dolphinDeck:
            rect (g, {x,y,w,1}, front.withAlpha (.4f));
            if (space)
                for (int i=0;i<juce::jmin (span/5,12);++i)
                {
                    const int bars = 1+(i*7+i*i*3)%4;
                    for (int j=0;j<bars;++j)
                        rect (g,{end-4-i*5,m+3-j*3,4,2}, j==bars-1 ? aux : front);
                }
            break;
        case SkinId::purikura:
            if (space)
            {
                for (int i=start; i<end-24; i+=16)
                {
                    spot (g,i,m-4+(i%5-2),front.withAlpha (.78f));
                    rect (g,{i+11,m+(i%3-1)*4,3,3},(i%7<3 ? aux : edgeInk (base)));
                }
                symbol (g, SkinId::purikura,{end-14,m-6,13,13},front);
                symbol (g, SkinId::purikura,{end-15,m-7,13,13},edgeInk (base));
            }
            for (int i=x;i<x+w;i+=12) rect (g,{i,y+h-2,6,2},aux);
            break;
        case SkinId::basementRave:
            if (space)
            {
                const int tear = juce::jmax (start, end-62);
                for (int i=end-3; i>tear+5; i-=7)
                {
                    g.setColour (i==end-3 ? aux : front);
                    g.drawLine ((float) i-4.f,(float) m+5.f,(float) i,(float) m-5.f,3.f);
                }
                for (int i=start; i<tear-8; i+=9)
                    rect (g,{i,m,5,1},front.withAlpha (.74f));
                if (span>92)
                    for (int i=y; i<y+h; i+=5) rect (g,{tear-3,i,2,3},front);
            }
            rect (g,{x,y,3,h},aux);
            break;
        case SkinId::flipPhone:
            if (space)
            {
                rect (g,{end-20,m-5,18,10},front);
                rect (g,{end-19,m-4,16,8},base);
                rect (g,{end-2,m-2,2,4},front);
                for (int i=0;i<3;++i) rect (g,{end-18+i*4,m-3,3,6},front);
            }
            for (int i=x;i<x+w;i+=4) rect (g,{i,y+h-2,3,2},front);
            break;
        default: break;
    }
}

void drawCell (Graphics& g, Box b, Colour col, bool lit)
{
    if (b.isEmpty()) return;
    const auto id = getCurrentSkin();
    if (! lit) col = col.withMultipliedAlpha (getSkinTokens().unlitCellAlpha);
    int x = b.getX(), y = b.getY(), w = b.getWidth(), h = b.getHeight();
    if (id == SkinId::blueberryMD && w >= 5 && h >= 5)
    {
        const int cut = juce::jmin (w/3, h/3, 4);
        for (int i=0; i<=cut; ++i)
            rect (g,{x+cut-i,y+i*h/(cut+1),w-cut,(i+1)*h/(cut+1)-i*h/(cut+1)},col);
        return;
    }
    rect (g,b,col);
    if (w < 3 || h < 3) return;
    if (id == SkinId::flipPhone && h >= 6)
        for (int i=3;i<h;i+=4) rect (g,{x,y+i,w,1},col.darker (.5f));
    if (! lit) return;
    if (id == SkinId::purikura)
        rect (g,{x+1,y+1,w-2,1},juce::Colours::white.withAlpha (.68f * col.getFloatAlpha()));
    if (id == SkinId::dolphinDeck || id == SkinId::midnightVCD)
        rect (g,{x,y,w,1},col.brighter (.36f));
    if (id == SkinId::basementRave && w>5) rect (g,{x+1,y,1,h},col.darker (.75f));
}

void desktopDetail (Graphics& g, Box b)
{
    // Baked only for the opaque desktop. The user's texture is composited separately.
    const auto c = edgeInk (desktop).withAlpha (.22f);
    const auto id = getCurrentSkin();
    Graphics::ScopedSaveState state (g);
    if (! g.reduceClipRegion (b)) return;
    for (int y=b.getY()-14; y<b.getBottom(); y+=54)
        for (int x=b.getX()-24+((y-b.getY()+14)/54%2)*44; x<b.getRight(); x+=96)
        {
            switch (id)
            {
                case SkinId::blueberryMD:
                    for (int j=0;j<3;++j)
                    {
                        rect (g,{x+j*6,y,1,17},c);
                        g.setColour (c);
                        g.drawLine ((float) x+j*6,(float) y+17,(float) x+j*6+14,(float) y+31,1.5f);
                        rect (g,{x+j*6+14,y+31,1,9},c);
                        rect (g,{x+j*6+13,y+40,3,3},c);
                    }
                    studs (g,x+49,y+20,c);
                    break;
                case SkinId::midnightVCD:
                    rect (g,{x,y+19,68,1},c);
                    rect (g,{x,y+23,20,2},c);
                    break;
                case SkinId::dolphinDeck:
                    for (int j=0;j<8;++j) rect (g,{x+j*12,y+20+(j*j%7),9,2},c);
                    break;
                case SkinId::purikura:
                    for (int i=0;i<4;++i)
                    {
                        spot (g,x+i*24,y+(i*i*11)%20,c);
                        spot (g,x+i*24+8,y+28+(i*7)%16,c);
                    }
                    break;
                case SkinId::basementRave:
                    for (int i=0;i<12;++i) rect (g,{x+i*6,y+18,1+(i*7)%5,16},c);
                    break;
                case SkinId::flipPhone:
                    for (int j=0;j<6;++j) rect (g,{x+j*16,y+22,3,3},c);
                    break;
                default: break;
            }
        }
}

juce::Image workspaceLogo (SkinId id)
{
    // Fixed artwork, like the six embedded PNGs. A single raster per finish,
    // drawn lazily at a size suitable for 4K. No file or system-font dependency.
    if (! isMillenniumSkin (id)) return {};
    constexpr unsigned int art[][3] {
        {0x361471,0xbda4ff,0x54f4fe}, {0x0718cd,0x47ff91,0xfff23c},
        {0x061628,0x65faff,0xff8838}, {0xffcee8,0x3b1030,0xf52a89},
        {0x10100a,0xdcff21,0xff4823}, {0x162711,0xc3d878,0x91ad54}
    };
    const auto idx = (size_t) id - (size_t) SkinId::blueberryMD;
    static_assert (std::size (art) == (size_t) SkinId::flipPhone - (size_t) SkinId::blueberryMD + 1);
    static std::array<juce::Image,std::size (art)> images;
    auto& image = images[idx];
    if (image.isValid()) return image;
    image = juce::Image (juce::Image::ARGB, 1080, 400, true, juce::SoftwareImageType {});
    Graphics g (image);
    const auto bg=Colour (art[idx][0] | 0xff000000u), fg=Colour (art[idx][1] | 0xff000000u);
    const auto spotInk=Colour (art[idx][2] | 0xff000000u);
    rect (g,{20,26,1040,348},bg);
    g.setColour (fg);
    g.drawRect (40,46,1000,308,6);
    symbol (g,id,{92,96,209,209},spotInk);
    static constexpr int word[][7] {
        {17,17,10,4,4,4,4}, {14,17,1,6,8,16,31}, {17,18,20,24,20,18,17},
        {17,27,21,21,17,17,17}, {31,16,16,30,16,16,31}, {31,4,4,4,4,4,4},
        {31,16,16,30,16,16,31}, {30,17,17,30,20,18,17}
    };
    for (int letter=0;letter<8;++letter)
        for (int y=0;y<7;++y)
            for (int x=0;x<5;++x)
            {
                if ((word[letter][y] & (16>>x)) == 0) continue;
                const bool big = letter<3;
                const int dx = big ? 36 : 22, dy = big ? 20 : 12;
                const int left = 350+(big ? letter : letter-3)*dx*6;
                const int gap = id==SkinId::flipPhone ? 3 : id==SkinId::dolphinDeck ? 2 : 0;
                rect (g,{left+x*dx,(big ? 76 : 242)+y*dy,dx-gap,dy-gap},big ? fg : spotInk);
            }
    return image;
}
}
