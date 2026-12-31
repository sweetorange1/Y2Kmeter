#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "OrbitArt.h"
#include "../../PinkXPStyle.h"

namespace y2k::petjam::cabinet
{
namespace detail
{
using Ink = juce::uint32;

inline void box (juce::Graphics& g, int x, int y, int w, int h, Ink ink)
{
    g.setColour (juce::Colour (ink));
    g.fillRect (x, y, w, h);
}

inline void edge (juce::Graphics& g, int x, int y, int w, int h, Ink light, Ink shade)
{
    box (g, x, y, w, 1, light);
    box (g, x, y, 1, h, light);
    box (g, x, y + h - 1, w, 1, shade);
    box (g, x + w - 1, y, 1, h, shade);
}

} // namespace detail

// The title, menu and their hit targets live in the same 1240 x 896
// coordinates as the deck. Apply the workspace skin only outside the glass.
inline const juce::Rectangle<int> closeBox {1207,0,33,26}, pauseBox {4,26,68,20},
                                  helpBox {72,26,105,20}, testBox {350,26,138,20};
enum class Item { none, close, pause, help, practice };
inline Item itemAt (juce::Point<int> p)
{
    if (closeBox.contains(p)) return Item::close;
    if (pauseBox.contains(p)) return Item::pause;
    if (helpBox.contains(p)) return Item::help;
    if (testBox.contains(p)) return Item::practice;
    return Item::none;
}

struct Frame
{
    Item hover=Item::none;
    juce::uint32 appearance=0, font=0;
    float scale=0;
    int flags=-1;

    bool styleChanged() const
    {
        return appearance!=PinkXP::getAppearanceGeneration() || font!=PinkXP::getFontGeneration()
            || scale!=PinkXP::uiScale();
    }

    void update (juce::Image& image, bool paused, bool help, bool practice)
    {
        const int state=(paused?1:0) | (help?2:0) | (practice?4:0) | (int(hover)<<3);
        if (state==flags && !styleChanged()) return;
        flags=state;
        appearance=PinkXP::getAppearanceGeneration();
        font=PinkXP::getFontGeneration();
        scale=PinkXP::uiScale();

        // Redraw just the rim on a change, even when play is paused. Never
        // resample the deck or re-bake the metal scoreboard for a theme edit.
        juce::Graphics g(image);
        const auto outer=image.getBounds();
        g.excludeClipRegion (outer.withTrimmedTop(42).reduced(4));
        g.setColour(PinkXP::face);
        g.fillRect(outer);
        PinkXP::drawRaisedFrame(g,outer);
        {
            juce::Graphics::ScopedSaveState saved(g);
            const juce::Rectangle<int> bar {3,3,1234,22};
            PinkXP::drawPinkTitleBar(g,bar,"3D Pinball for Y2K Meter - Space Pet",
                                     12.f/scale,nullptr,closeBox.getX()-2);
            g.setColour(PinkXP::titleBarDividerColour());
            g.fillRect(bar.getX(),bar.getBottom(),bar.getWidth(),1);
            PinkXP::drawTitleBarCloseButton(g,{1212,4,20,20},hover==Item::close,false,12.f/scale);
        }
        g.setColour(PinkXP::face);
        g.fillRect(4,26,1232,20);
        g.setColour(PinkXP::shdw);
        g.fillRect(4,45,1232,1);
        g.fillRect(348,29,1,13);
        g.setColour(PinkXP::hl);
        g.fillRect(349,29,1,13);
        const auto menu=[&](juce::Rectangle<int> box, const char* str, Item item, bool active)
        {
            box=box.withTrimmedBottom(1);
            const bool lit=active || (item!=Item::none && hover==item);
            if(lit)
            {
                g.setColour(PinkXP::sel);
                g.fillRect(box);
            }
            g.setColour(PinkXP::readableInkOn(lit?PinkXP::sel:PinkXP::face));
            g.setFont(PinkXP::getFont(11.f).withHeight(15.f));
            g.drawFittedText(juce::String::fromUTF8(str),box.reduced(3,0),juce::Justification::centred,1);
        };
        const bool stopped=paused && !help;
        menu(pauseBox,stopped?"继续(P)":"暂停(P)",Item::pause,stopped);
        menu(helpBox,help?"返回游戏(H)":"按键说明(H)",Item::help,help);
        menu({177,26,171,20},"空格蓄力  Z 和 / 挥板",Item::none,false);
        menu(testBox,practice?"退出控球(F6)":"鼠标控球(F6)",Item::practice,practice);
    }
};

namespace detail
{
inline void well (juce::Graphics& g, int x, int y, int w, int h)
{
    constexpr Ink shade[] = { 0xff151312, 0xff383633, 0xff4d4a47, 0xff5a5854, 0xff807e79 };
    constexpr Ink light[] = { 0xffe0dcd8, 0xffc5bdbb, 0xffa49e9b, 0xff969090, 0xff777370 };
    for (int k = 5; k > 0; --k)
        edge (g, x - k, y - k, w + 2*k, h + 2*k, shade[k - 1], light[k - 1]);
    box (g, x, y, w, h, 0xff000000);
}

inline void scoreboard (juce::Graphics& g)
{
    for (int i = 0; i < 803; ++i)
    {
        const auto v = juce::uint32 (158 - 94 * i / 803);
        box (g, 795, 66 + i, 414, 1, 0xff000000u | ((v + 3) << 16) | (v << 8) | (v - 2));
    }
    // The cabinet grain must stay still when the backdrop is recreated.
    juce::uint32 seed = 128245;
    const auto next = [&] { return seed = seed * 1664525u + 1013904223u; };
    for (int y = 68; y < 867; y += 3)
        for (int x = 795 + 2 * (y % 2); x < 1207; x += 4)
        {
            const auto ink = next() < 0x80000000u ? 0x21170500u : 0x23fff1dau;
            box (g, x, y, next() > 0xb3333333u ? 2 : 1, 1, ink);
        }
    constexpr Ink light[] = { 0xff696260, 0xffded7d4, 0xffc7c1bd, 0xffaba6a1 };
    constexpr Ink shade[] = { 0xff171717, 0xff2c2a29, 0xff31302d, 0xff383635 };
    for (int k = 0; k < 4; ++k)
        edge (g, 795 + k, 66 + k, 414 - 2*k, 803 - 2*k, light[k], shade[k]);
    well (g, 815, 86, 374, 329);
    well (g, 815, 432, 59, 66);
    well (g, 886, 432, 303, 66);
    well (g, 815, 519, 374, 108);
    well (g, 815, 649, 374, 200);
    const auto cabin = juce::ImageCache::getFromMemory (Y2KOrbitArt::FlightCabin_png,
                                                        Y2KOrbitArt::FlightCabin_pngSize);
    g.drawImage (cabin, 817, 90, 370, 321, 0, 0, cabin.getWidth(), cabin.getHeight());
    constexpr const char* letters[] = {
        "11110100011000111110100011000111110", "01110100011000111111100011000110001",
        "10000100001000010000100001000011111", "10000100001000010000100001000011111"
    };
    for (int b = 0; b < 4; ++b)
        for (int j = 0; j < 35; ++j)
            if (letters[b][j] == '1')
                box (g, 1015 + b * 24 + (j % 5) * 4, 366 + (j / 5) * 4, 4, 4, 0xffac2326);
    box (g, 1118, 341, 65, 65, 0xff000000);
    for (int k = 0; k < 2; ++k)
        edge (g, 1118 + k, 341 + k, 65 - 2*k, 65 - 2*k, 0xff761316, 0xff761316);
}
} // namespace detail

// Rasterise once at native size. The caller owns the cached background image.
inline void drawBase (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState saved (g);
    detail::box (g, 0, 0, 1240, 896, 0xff000000);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    auto deck = juce::ImageCache::getFromMemory (Y2KOrbitArt::FlightDeck_png,
                                                 Y2KOrbitArt::FlightDeck_pngSize).createCopy();
    // The source picture has both outlane covers shut. Continue the chute
    // lining across each printed strip once, before scaling the cached deck.
    // The live cover and its collision segment then share a single pose.
    {
        juce::Image::BitmapData pixels (deck, juce::Image::BitmapData::readWrite);
        const auto openChute = [&] (int first, int last, int y, float slope, int skew, int lip)
        {
            for (int x = first; x <= last; ++x)
            {
                const int centre = y + juce::roundToInt ((x - first) * slope);
                for (int row = centre - 10; row <= juce::jmin (centre + 10, lip); ++row)
                    pixels.setPixelColour (x, row, pixels.getPixelColour (x + skew, row - 21));
            }
        };
        openChute (98, 153, 1072, 0.68f, 3, 1110);
        openChute (915, 973, 1175, -0.76f, -2, 1175);
        // Centre the left outlane arrow between the guide and the standing
        // diverter. Work on the cached deck copy, before any scaling.
        for (int row = 1029; row <= 1071; ++row)
            for (int x = 120; x <= 170; ++x)
                pixels.setPixelColour (x, row, pixels.getPixelColour (x + 12, row));
    }
    g.drawImage (deck, 9, 46, 736, 846, 0, 0, 1122, 1357);
    {
        juce::Graphics::ScopedSaveState lettering (g);
        g.addTransform (juce::AffineTransform::shear (-0.17f, 0));
        g.setColour (juce::Colour (0xff691a23));
        g.setFont (juce::Font (juce::FontOptions ("Arial", 17, juce::Font::bold).withPointHeight (17)));
        g.drawText ("Y2K METER", 193, 843, 170, 24, juce::Justification::centredLeft, false);
        g.setFont (juce::Font (juce::FontOptions ("Arial", 16, juce::Font::bold).withPointHeight (16)));
        g.drawText ("SP", 750, 843, 60, 24, juce::Justification::centredLeft, false);
    }
    detail::scoreboard (g);
}

inline void led (juce::Graphics& g, int number, int right, int top, int step = 6)
{
    constexpr const char* digits[] = {
        "01110100011001110101110011000101110", "00100011000010000100001000010001110",
        "01110100010000100010001000100011111", "11110000010000101110000010000111110",
        "00010001100101010010111110001000010", "11111100001000011110000010000111110",
        "01110100001000011110100011000101110", "11111000010001000100010000100001000",
        "01110100011000101110100011000101110", "01110100011000101111000010000101110"
    };
    if (step <= 0) return;
    number = juce::jmax (0, number);
    do
    {
        const auto* glyph = digits[number % 10];
        for (int j = 0; j < 35; ++j)
        {
            if (glyph[j] != '1') continue;
            const int x = right - (5 - j % 5) * step, y = top + (j / 5) * step;
            if (step <= 2)
            {
                detail::box (g, x, y, step, step, 0xffc8a5ff);
                continue;
            }
            detail::box (g, x, y, step, step, 0xff3b2966);
            detail::box (g, x + 1, y, step - 2, step, 0xffa780fa);
            detail::box (g, x, y + 1, step, step - 2, 0xff9770d6);
            detail::box (g, x + 1, y + 1, step - 2, step - 2, 0xffc8a5ff);
        }
        right -= 6 * step;
        number /= 10;
    } while (number > 0);
}
} // namespace y2k::petjam::cabinet
