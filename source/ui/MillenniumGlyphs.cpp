#include "MillenniumGlyphs.h"
#include "SkinCraft.h"

namespace PinkXP::Millennium
{
namespace
{
using Point = juce::Point<float>;
using Path = juce::Path;
using Stroke = juce::PathStrokeType;

// Handset menu ROM. The rows share integer edges even at fractional UI scales.
// The finger points at the selected edge, not at a fixed side of the screen.
void handset (juce::Graphics& g, Box b, Glyph glyph, int edge)
{
    static constexpr unsigned rows[][9] {
        { 238,170,238,  0, 28,  0,238,170,238 }, // apps
        { 504,264,382,322,322,506, 66, 66,126 }, // windows
        { 511,257,257,257,257,257,257,257,511 }, // dock
        { 511,257,261,297,337,393,511, 16,124 },
        { 455,257,  0, 16, 56, 16,  0,257,455 },
        {  56,186,511,455,387,455,511,186, 56 },
        { 511,257,511,273,273,273,273,273,511 },
        { 387,455,238,124, 56,124,238,455,387 },
        {  31,  7,269,281,304,320,256,257,511 },
        { 511,257,257,325,297,273,297,325,511 },
        { 124,124, 56, 56,124,254, 16, 16, 16 },
        {   0,  0,  0,  0,  0,  0,  0,511,511 },
        {  16, 48,112,240,496,240,112, 48, 16 },
        {  16, 24, 28, 30, 31, 30, 28, 24, 16 },
        {   0,  0,257,387,198,108, 56, 16,  0 },
        {   0, 16, 56,108,198,387,257,  0,  0 },
        {   0,  1,  3,  6,268,408,240, 96,  0 },
        { 124,130,257,257,  1, 65, 66,124, 96 },
        {   2,391,196,104, 16,104,196,391,  2 },
        { 192,224,240,248,252,248,240,224,192 },
        { 198,198,198,198,198,198,198,198,198 },
        {   0,254,254,254,254,254,254,254,  0 },
        {   0,  0,  0,  0,438,438,  0,  0,  0 },
        {  63, 63, 33, 33, 33,231,231,224,  0 },
        { 224,272,511,257,257,257,257,257,511 },
        { 254,170,170,511,130,186,170,170,511 },
        {  16, 24,124,254,280,272,256,257,511 },
        {   8, 25, 57,507,507,507, 57, 25,  8 },
        {  16, 16, 80, 84,341, 84, 80, 16, 16 },
        { 124,130,329,257,321,263,142, 76, 56 },
        {  16, 16, 16, 16,511, 16, 16, 16, 16 }
    };
    static_assert (std::size (rows) == (size_t) Glyph::expand + 1);
    const auto& bits = rows[(size_t) glyph];
    const int n = b.getWidth();
    auto at = [n] (int i) { return (i * n + 4) / 9; };
    for (int y = 0; y < 9; ++y)
        for (int x = 0; x < 9;)
        {
            if ((bits[y] & (256 >> x)) == 0) { ++x; continue; }
            const int start = x++;
            while (x < 9 && (bits[y] & (256 >> x))) ++x;
            g.fillRect (b.getX() + at (start), b.getY() + at (y),
                        at (x) - at (start), at (y + 1) - at (y));
        }
    if (glyph == Glyph::stick)
    {
        const bool horizontal = edge == 0 || edge == 1;
        const int x = horizontal ? 2 : edge == 3 ? 5 : 1;
        const int y = horizontal ? (edge == 1 ? 5 : 1) : 2;
        g.fillRect (b.getX() + at (x), b.getY() + at (y),
                    at (x + (horizontal ? 5 : 3)) - at (x), at (y + (horizontal ? 3 : 5)) - at (y));
    }
}
}

void drawGlyph (juce::Graphics& g, Box area, Glyph glyph, juce::Colour ink, juce::Colour detail, int edge)
{
    const auto id = getCurrentSkin();
    const int side = juce::jmin (area.getWidth(), area.getHeight());
    if (side < 3) return;
    juce::Graphics::ScopedSaveState save (g);
    auto b = area.withSizeKeepingCentre (side, side);
    if (! g.reduceClipRegion (b)) return;
    g.setColour (ink);
    const bool bitmap = id == SkinId::pixelClassic || id == SkinId::pinkXP || id == SkinId::crt;
    if ((id == SkinId::flipPhone || bitmap) && side >= 9)
    {
        if (bitmap && glyph == Glyph::tick)
        {
            // Align the tick to whole pixels, including at 125% UI scale.
            const int size = side - 2;
            const auto grid = b.reduced (1);
            const auto at = [size] (int n) { return (n * size + 3) / 7; };
            for (int x = 0; x < 7; ++x)
            {
                const int y = x < 2 ? x + 3 : 7 - x;
                g.fillRect (grid.getX() + at (x), grid.getY() + at (y),
                            at (x + 1) - at (x), at (y + 2) - at (y));
            }
            return;
        }
        return handset (g, b, glyph, edge);
    }

    // 16-unit vector masters. Preserve a clear counter at the 10px caption size.
    const bool md = id == SkinId::blueberryMD, video = id == SkinId::midnightVCD;
    const bool deck = id == SkinId::dolphinDeck, photo = id == SkinId::purikura;
    const bool rave = id == SkinId::basementRave;
    const bool metal = id == SkinId::chrome;
    const bool soft = id == SkinId::glass || (metal && getSkinVariant (id) == 1);
    const bool tube = id == SkinId::neon;
    const float weight = rave ? 3.f : video || metal ? 2.15f : deck ? 1.9f : photo || tube ? 1.95f : 1.7f;
    const float corner = photo || soft ? 2.3f : md || tube ? 1.4f : .12f;
    const Stroke pen (weight, photo || soft || tube ? Stroke::curved : Stroke::beveled,
                      photo || md || soft || tube ? Stroke::rounded : Stroke::butt);
    const auto matrix = juce::AffineTransform::scale (side / 16.f).translated ((float) b.getX(), (float) b.getY());
    g.addTransform (matrix);
    if (photo && side >= 12)
        g.addTransform (juce::AffineTransform::rotation (-.115f, 8.f, 8.f));
    auto path = [] (std::initializer_list<Point> points)
    {
        Path p;
        auto it = points.begin();
        p.startNewSubPath (*it++);
        while (it != points.end()) p.lineTo (*it++);
        return p;
    };
    auto trace = [&] (std::initializer_list<Point> points) { g.strokePath (path (points), pen); };
    auto block = [&] (std::initializer_list<Point> points)
    {
        auto p = path (points);
        p.closeSubPath();
        g.fillPath (p);
    };
    auto disc = [&] (float x, float y, float r) { g.fillEllipse (x-r, y-r, 2*r, 2*r); };
    auto star = [&] (float x, float y, float r)
    {
        Path spark;
        spark.addStar ({x,y}, 4, r * .4f, r);
        g.fillPath (spark);
    };
    auto heart = [&] (float x, float y, float s)
    {
        Path p;
        p.startNewSubPath (x, y-s*.48f);
        p.cubicTo (x-s*.65f,y-s*1.48f,x-s*1.75f,y-s*.12f,x,y+s);
        p.cubicTo (x+s*1.73f,y-s*.12f,x+s*.7f,y-s*1.4f,x,y-s*.48f);
        g.fillPath (p);
    };
    auto bezel = [&] (float x, float y, float w, float h)
    {
        if (deck || md)
        {
            const float c = deck ? 2.f : 0.f;
            auto p = path ({{x+2,y},{x+w-c,y},{x+w,y+c},{x+w,y+h-2},{x+w-2,y+h},{x+c,y+h},{x,y+h-c},{x,y+2}});
            p.closeSubPath();
            g.strokePath (p, pen);
        }
        else g.drawRoundedRectangle (x,y,w,h,corner,weight);
    };
    switch (glyph)
    {
        case Glyph::palette:
            // Three colour chips with the same edge treatment as this device.
            for (int i=0; i<3; ++i)
            {
                const float x = 1.f + 5*i;
                g.setColour (i == 1 ? detail : i == 0 ? ink : ink.interpolatedWith (detail,.5f));
                if (rave || md)
                    block ({{x+1,2},{x+4,2},{x+3,14},{x,14}});
                else if (video)
                {
                    g.fillRect (x,2.f,4.f,9.f);
                    g.fillRect (x,12.f,4.f,2.f);
                }
                else g.fillRoundedRectangle (x, i == 1 ? 1.f : 3.f,4.f,12.f,photo ? 2.f : .6f);
            }
            break;
        case Glyph::appearance:
            if (md)
            {
                // A MiniDisc and the crescent of its shutter.
                g.drawEllipse (1.2f,1.2f,13.6f,13.6f,1.9f);
                disc (8,8,2);
                g.setColour (detail);
                block ({{9,5},{11,1},{15,5},{11,7}});
            }
            else if (video)
            {
                g.fillRect (1,2,4,8); g.fillRect (6,2,4,8);
                g.setColour (detail);
                g.fillRect (11,2,4,8); g.fillRect (1,11,8,3); g.fillRect (11,11,4,3);
            }
            else if (deck)
            {
                for (int k = 0; k < 3; ++k)
                {
                    const float x = 3.f + k * 5.f, y = k == 0 ? 10.f : k == 1 ? 5.f : 8.f;
                    g.setColour (ink); g.drawLine (x,1,x,15,1.5f);
                    g.setColour (detail); g.fillRect (x-2,y-2,4.f,4.f);
                }
            }
            else if (photo)
            {
                heart (6.6f,8,6.7f);
                g.setColour (detail); star (12.7f,4,3.35f);
            }
            else
                for (int i = 0; i < 3; ++i)
                {
                    const float x = i * 5.f;
                    g.setColour (i == 1 ? detail : ink);
                    block ({{x,14},{x+3,2},{x+6,2},{x+3,14}});
                }
            break;

        case Glyph::backdrop:
            if (photo)
            {
                trace ({{2,11},{1.6f,1.6f},{11,2}});
                bezel (5,5,9,9);
                g.setColour (detail); heart (9.45f,9.5f,3);
            }
            else if (rave)
            {
                block ({{0,0},{11,0},{9,3},{3,3},{3,9},{0,11}});
                block ({{5,16},{16,16},{16,5},{13,7},{13,13},{7,13}});
                g.setColour (detail); g.fillRect (5,5,6,6);
            }
            else
            {
                trace ({{1,10},{1,1},{10,1}});
                bezel (5,5,10,10);
                g.setColour (detail);
                if (video) { g.fillRect (6,6,4,4); g.fillRect (10,10,4,4); }
                else if (deck) { trace ({{7,12},{10,7}}); trace ({{10,13},{13,8}}); }
                else block ({{6,14},{14,6},{14,14}});
            }
            break;

        case Glyph::stick:
        {
            const bool sideways = edge == 0 || edge == 1;
            const float offset = edge == 1 || edge == 3 ? 8.5f : 3.5f;
            if (rave) trace ({{14,11},{14,2},{2,2},{2,14},{11,14}});
            else bezel (1.4f,1.4f,13.2f,13.2f);
            g.setColour (detail);
            if (sideways) g.fillRoundedRectangle (3.5f,offset,9.f,4.f,corner);
            else g.fillRoundedRectangle (offset,3.5f,4.f,9.f,corner);
            if (deck || video) g.fillRect (sideways ? 5 : (offset > 6 ? 4 : 10),
                                           sideways ? (offset > 6 ? 4 : 10) : 5,
                                           sideways ? 6 : 2, sideways ? 2 : 6);
            break;
        }
        case Glyph::wallpaper:
            if (photo)
            {
                bezel (2,1.6f,12,13);
                trace ({{2,11},{14,11}});
                g.setColour (detail); heart (8,6.2f,4);
            }
            else
            {
                bezel (1.5f,1.5f,13,10);
                g.fillRect (4,13,8,2);
                g.setColour (detail);
                if (video) block ({{6,3},{12,6.5f},{6,10}});
                else if (deck)
                {
                    for (int k = 0; k < 3; ++k)
                        g.fillRect (4+3*k, k==1 ? 4 : 6, 2, k==1 ? 5 : 3);
                }
                else
                {
                    block ({{3,10},{6,5},{11,10}}); if (! rave) disc (10.8f,4.8f,1.45f);
                }
            }
            break;
        case Glyph::focus:
            for (int k = 0; k < 4; ++k)
            {
                trace ({{1.5f,5.8f},{1.5f,1.5f},{5.8f,1.5f}});
                g.addTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::halfPi,8,8));
            }
            g.setColour (detail);
            if (photo) star (8,8,5);
            else if (md) g.drawEllipse (5,5,6,6,1.6f);
            else if (video) block ({{6,4},{12,8},{6,12}});
            else if (deck) trace ({{5,10},{8,5},{11,10}});
            else block ({{4,11},{8,5},{12,5},{8,11}});
            break;
        case Glyph::settings:
        {
            Path wheel;
            wheel.setUsingNonZeroWinding (false);
            if (photo)
            {
                for (int k=0; k<6; ++k)
                {
                    const auto p = Point (8,8).getPointOnCircumference (4.6f,k*juce::MathConstants<float>::pi/3);
                    // Keep the central hole open even at small caption sizes.
                    g.fillEllipse (p.x-2.4f,p.y-2.4f,4.8f,4.8f);
                }
                wheel.addEllipse (3.5f,3.5f,9,9);
            }
            else if (deck) wheel.addPolygon ({8,8},6,8);
            else if (rave) wheel.addStar ({8,8}, 6,5.2f,8.8f,.25f);
            else if (video) wheel.addStar ({8,8},8,4.8f,8.9f);
            else wheel.addStar ({8,8}, 10,5.65f,8.1f,.15f);
            if (photo) wheel.addEllipse (5.8f,5.8f,4.4f,4.4f);
            else wheel.addEllipse (5,5,6,6);
            g.fillPath (wheel);
            if (side >= 14 && (md || deck)) { g.setColour (detail); disc (8,8,1.25f); }
            break;
        }
        case Glyph::view:
            bezel (1.5f,1.5f,13,13);
            trace ({{1,5.6f},{15,5.6f}});
            g.setColour (detail);
            if (photo) star (8,10,3.7f);
            else if (video) g.fillRect (3,8,10,3);
            else trace ({{deck ? 9.f : 6.f,6},{rave ? 4.f : deck ? 9.f : 6.f,14}});
            break;
        case Glyph::close:
            if (video || rave)
            {
                trace ({{2,2},{14,14}}); trace ({{2,14},{6,10}}); trace ({{10,6},{14,2}});
            }
            else
            {
                trace ({{photo ? 3.f : 2.f,2},{photo ? 12.f : 14.f,14}});
                trace ({{2,photo ? 13.f : 14.f},{14,photo ? 3.f : 2.f}});
                if (deck) { g.fillRect (0,6,2,4); g.fillRect (14,6,2,4); }
                if (md) { g.setColour (detail); disc (8,8,2.6f); }
            }
            break;
        case Glyph::minimise:
            if (photo) trace ({{2,11},{7,12},{14,11}});
            else if (md || rave) block ({{1,13},{3,10},{15,10},{13,13}});
            else { g.fillRect (2,10,12,3); if (deck) g.fillRect (5,6,6,2); }
            break;
        case Glyph::undock:
        case Glyph::dock:
            trace ({{6,2},{1.5f,2},{1.5f,14.5f},{14,14.5f},{14,10}});
            g.setColour (detail);
            trace ({{6,10},{14,2}});
            if (glyph == Glyph::undock) trace ({{7,2},{14,2},{14,9}});
            else trace ({{6,3},{6,10},{13,10}});
            break;
        case Glyph::pin:
            if (photo)
            {
                trace ({{8,7},{8,14}});
                g.setColour (detail); heart (8,5.7f,6);
            }
            else
            {
                if (md || deck) g.addTransform (juce::AffineTransform::rotation (.54f,8,8));
                block ({{3,1},{13,1},{11,4},{11,7},{14,10},{2,10},{5,7},{5,4}});
                g.setColour (detail); trace ({{8,10},{8,15}});
            }
            break;
        case Glyph::up: case Glyph::previous: case Glyph::down: case Glyph::next: case Glyph::play:
        {
            const float angle = glyph == Glyph::previous ? 2.f : glyph == Glyph::down ? 1.f
                              : glyph == Glyph::up ? -1.f : 0.f;
            g.addTransform (juce::AffineTransform::rotation (angle*juce::MathConstants<float>::halfPi,8,8));
            if (glyph == Glyph::play || video)
            {
                block ({{3,1},{15,8},{3,15}});
                if (deck || md) { g.setColour (detail); g.fillRect (0,2,2,12); }
                if (photo) { g.setColour (detail); star (12,3,3); }
            }
            else if (deck) { trace ({{1,2},{7,8},{1,14}}); trace ({{8,2},{14,8},{8,14}}); }
            else if (rave) block ({{1,2},{8,2},{15,8},{8,14},{1,14},{8,8}});
            else
            {
                trace ({{4,2},{12,8},{4,14}});
                if (md) { g.setColour (detail); disc (4,8,1.8f); }
            }
            break;
        }
        case Glyph::tick:
            trace ({{1,8},{6,13},{15,2}});
            if (photo) { g.setColour (detail); star (5,4,3.2f); }
            else if (video) g.fillRect (11,12,5,2);
            else if (tube || soft)
            {
                g.setColour (detail);
                disc (13,4,1.7f);
            }
            break;
        case Glyph::reset:
        {
            Path arc;
            arc.addCentredArc (8,8,6,6,0,-1.25f,3.95f,true);
            g.strokePath (arc,pen);
            block ({{.5f,1},{.5f,8},{7,6}});
            if (photo) { g.setColour (detail); heart (8,8,3.4f); }
            break;
        }
        case Glyph::shuffle:
            trace ({{0,12},{4,12},{10,4},{14,4}});
            trace ({{0,4},{4,4},{6,6}});
            trace ({{9,10},{11,12},{14,12}});
            g.setColour (detail);
            for (float y : {4.f,12.f}) block ({{11,y-3.5f},{16,y},{11,y+3.5f}});
            break;
        case Glyph::pause:
            for (float x : {2.f,9.5f})
                if (md || rave) block ({{x+1.5f,2},{x+6,2},{x+3.5f,14},{x-1,14}});
                else g.fillRoundedRectangle (x,2,4.5f,12.f,corner);
            break;
        case Glyph::stop:
            g.fillRoundedRectangle (2.f,2.f,12.f,12.f,corner);
            break;
        case Glyph::more:
            for (float x : {3,8,13})
                if (photo) star (x,8,2.5f);
                else if (md || deck) disc (x,8,1.8f);
                else g.fillRect (x-2,6.f,3.6f,4.f);
            break;
        case Glyph::note:
            trace ({{7,12},{7,2},{14,4},{14,6}});
            if (photo) heart (5,11,4.4f);
            else g.fillRoundedRectangle (1.f,9.f,7.f,6.f,deck || md ? 3.f : .1f);
            break;
        case Glyph::folder:
            trace ({{1.5f,13},{1.5f,2},{6,2},{8,4},{13,4}});
            if (photo) { bezel (2,6,12,8); g.setColour (detail); heart (8,10,3); }
            else block ({{1,14},{md ? 4.f : 2.f,6},{16,6},{13,14}});
            break;
        case Glyph::workshop:
            trace ({{3,7},{3,14},{13,14},{13,7}});
            g.setColour (detail);
            for (int k = 0; k < 3; ++k)
            {
                const float x = 1.f+5.f*k;
                g.fillRoundedRectangle (x,1.5f,4.2f,6.2f,corner);
            }
            if (photo) heart (8,10,3);
            else g.fillRect (6,9,4,5);
            break;
        case Glyph::share:
            trace ({{2,8},{2,14},{14,14},{14,10}});
            g.setColour (detail);
            if (photo) { trace ({{6,10},{10,5}}); heart (11,5,5); }
            else block ({{4,11},{4,7},{8,3},{9,3},{9,0},{16,5},{9,10},{9,7},{7,7}});
            break;
        case Glyph::speaker:
            block ({{0,5},{4,5},{9,1},{9,15},{4,11},{0,11}});
            g.setColour (detail);
            if (photo) heart (13,8,3.6f);
            else if (deck || video) { g.fillRect (10,6,2,4); g.fillRect (13,3,2,10); }
            else trace ({{12,4},{15,8},{12,12}});
            break;
        case Glyph::gain:
            for (int i=0; i<4; ++i)
            {
                const float y = i == 0 ? 5.f : i == 1 ? 1.f : i == 2 ? 3.f : 6.f;
                if (i == 2) g.setColour (detail);
                const float x = 4.f*i + 1.7f;
                if (md || rave) trace ({{x+1,y},{x-1,16-y}});
                else if (deck || video) { g.fillRect (x-1.5f,y,3.f,7.5f-y); g.fillRect (x-1.5f,8.5f,3.f,7.5f-y); }
                else g.fillRoundedRectangle (x-1.5f,y,3.f,16-2*y,corner);
            }
            break;
        case Glyph::expand:
            trace ({{1,8},{15,8}}); trace ({{8,1},{8,15}});
            if (photo) { g.setColour (detail); star (12,4,3); }
            break;
    }
}

// Keep the measured row solid. The second row differentiates hold markers
// without displacing the peak, even on very narrow meter columns.
void drawPeakCap (juce::Graphics& g, Box b, juce::Colour colour)
{
    if (b.isEmpty()) return;
    const int w = b.getWidth();
    g.setColour (colour);
    if (w < 5 || b.getHeight() < 2) return g.fillRect (b);
    g.fillRect (b.removeFromTop (1));
    switch (getCurrentSkin())
    {
        case SkinId::blueberryMD: g.fillRect (b.withTrimmedRight (2)); break;
        case SkinId::midnightVCD:
            g.fillRect (b.withWidth (2)); g.fillRect (b.withTrimmedLeft (w-2)); break;
        case SkinId::dolphinDeck:
            g.setColour (colour.brighter (.55f)); g.fillRect (b.reduced (1,0)); break;
        case SkinId::purikura: g.fillRect (b.reduced (1,0)); break;
        case SkinId::basementRave:
            g.fillRect (b.withWidth (w/2-1)); g.fillRect (b.withTrimmedLeft (w/2+1)); break;
        case SkinId::flipPhone:
            for (int x=0; x<w; x+=4) g.fillRect (b.withTrimmedLeft (x).withWidth (juce::jmin (3,w-x)));
            break;
        default: g.fillRect (b); break;
    }
}

void drawDivider (juce::Graphics& g, Box r, juce::Colour base)
{
    if (r.isEmpty()) return;
    const juce::Graphics::ScopedSaveState save (g);
    const auto id = getCurrentSkin();
    const auto c = edgeInk (base);
    const bool v = r.getHeight() > r.getWidth();
    const int n = v ? r.getHeight() : r.getWidth();
    const auto segment = [&] (int from, int len, int dx = 0)
    {
        if (v) g.fillRect (r.getX()+dx, r.getY()+from, 1, len);
        else   g.fillRect (r.getX()+from, r.getY()+dx, len, 1);
    };
    g.setColour (c.withAlpha (id == SkinId::purikura ? .38f : .55f));
    if (id == SkinId::basementRave || id == SkinId::flipPhone)
    {
        const int pitch = id == SkinId::flipPhone ? 3 : 6;
        for (int a=0; a<n; a+=pitch) segment (a, juce::jmin (pitch-2,n-a));
    }
    else
    {
        segment (0,n);
        if ((v ? r.getWidth() : r.getHeight()) < 2) return;
        if (id == SkinId::blueberryMD || id == SkinId::dolphinDeck)
        {
            g.setColour (juce::Colours::white.withAlpha (.52f));
            segment (0,n,1);
        }
        else if (id == SkinId::midnightVCD)
            segment (0,juce::jmin (n,5),1);
    }
}

void drawGrip (juce::Graphics& g, Box r, juce::Colour base, bool vertical, bool down)
{
    if (r.isEmpty()) return;
    const auto id = getCurrentSkin();
    drawKey (g, r, base, down ? Relief::pressed : Relief::raised);
    const auto c = readableInkOn (base);
    const int w = r.getWidth(), h = r.getHeight();
    if (juce::jmin (w,h) < 7) return;
    const int cx = r.getCentreX(), cy = r.getCentreY();
    g.setColour (c.withAlpha (.86f));
    if (id == SkinId::purikura && w >= 10 && h >= 10)
    {
        drawMark (g, r.withSizeKeepingCentre (8,8), c);
        return;
    }
    if (id == SkinId::flipPhone)
    {
        g.fillRoundedRectangle (r.withSizeKeepingCentre (vertical ? w-5 : 3,vertical ? 3 : h-5).toFloat(),1.5f);
        return;
    }
    const int count = id == SkinId::dolphinDeck ? 3 : id == SkinId::blueberryMD ? 2 : 1;
    const int thick = id == SkinId::basementRave ? 3 : id == SkinId::midnightVCD ? 2 : 1;
    const int skew = id == SkinId::blueberryMD || id == SkinId::basementRave ? 1 : 0;
    const float range = (float) juce::jmin (4, (vertical ? w : h)/2-2);
    for (int i=0;i<count;++i)
    {
        const int s = 2*i+1-count;
        if (vertical) g.drawLine (cx-range,cy+s+skew,cx+range,cy+s-skew,(float)thick);
        else g.drawLine (cx+s+skew,cy-range,cx+s-skew,cy+range,(float)thick);
    }
}

void drawSwatch (juce::Graphics& g, Box box, juce::Colour colour, bool active, bool hover)
{
    if (box.isEmpty()) return;
    const auto id = getCurrentSkin();
    const auto b = box.toFloat().reduced (.55f);
    Path p;
    if (id == SkinId::purikura) p.addEllipse (b);
    else if (id == SkinId::flipPhone) p.addRoundedRectangle (b,3);
    else if (id == SkinId::midnightVCD) p.addRectangle (b);
    else
    {
        const auto cut = juce::jmin (b.getWidth()*.25f,b.getHeight()*.25f);
        const auto c = id == SkinId::dolphinDeck ? cut : 0.f;
        const float x = b.getX(), y = b.getY(), r = b.getRight(), bottom = b.getBottom();
        p.startNewSubPath (x+cut,y); p.lineTo (r-c,y); p.lineTo (r,y+c);
        p.lineTo (r,bottom-cut); p.lineTo (r-cut,bottom); p.lineTo (x+c,bottom);
        p.lineTo (x,bottom-c); p.lineTo (x,y+cut); p.closeSubPath();
    }
    g.setColour (colour);
    g.fillPath (p);
    g.setColour (readableInkOn (btnFace).withAlpha (hover ? 1.f : .56f));
    g.strokePath (p, Stroke (hover ? 2.f : 1.f));
    if (active)
    {
        const auto fg = readableInkOn (colour);
        drawGlyph (g, box.reduced (2), Glyph::tick, fg, fg);
    }
}

void drawCursor (juce::Graphics& g, Box canvas, int x, int y)
{
    juce::Graphics::ScopedSaveState save (g);
    if (!g.reduceClipRegion (canvas)) return;
    const auto id = getCurrentSkin();
    const auto fg = readableInkOn (content);
    const auto c = Craft::readableAccentOn (sel,content,3.6f);
    const Box point (x-6,y-6,13,13);
    {
        juce::Graphics::ScopedSaveState arms (g);
        g.excludeClipRegion (point);
        g.setColour (fg.withAlpha (.44f));
        const bool broken = id == SkinId::basementRave || id == SkinId::flipPhone;
        if (broken)
        {
            drawDivider (g, { x,canvas.getY(),1,canvas.getHeight() }, content);
            drawDivider (g, { canvas.getX(),y,canvas.getWidth(),1 }, content);
        }
        else
        {
            g.fillRect (x,canvas.getY(),1,canvas.getHeight());
            g.fillRect (canvas.getX(),y,canvas.getWidth(),1);
        }
    }
    if (id == SkinId::purikura)
    {
        Path spark;
        spark.addStar ({x+.5f,y+.5f},4,2.3f,6.2f);
        g.setColour (content); g.fillPath (spark);
        g.setColour (c); g.strokePath (spark, Stroke (1.45f));
    }
    else drawGlyph (g, point, Glyph::focus, fg, c);
}

}
