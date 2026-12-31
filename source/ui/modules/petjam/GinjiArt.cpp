#include "GinjiArt.h"
#include "source/system/SystemStats.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <optional>

namespace y2k::petjam
{
namespace
{
using Image = juce::Image;
using Point = juce::Point<int>;
using Activity = RoomMotion::Activity;

juce::File locateCuts (const juce::String& role)
{
    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    const auto relative = juce::String ("assets/VirtuPet/role_cut_by_xlsx_40x40/") + role;
    // A staged build must take precedence over the source checkout.
    for (auto dir : { exe, juce::File::getSpecialLocation (juce::File::currentApplicationFile)
                                 .getChildFile ("Contents/Resources"), juce::File::getCurrentWorkingDirectory() })
    {
        const auto folder = dir.getChildFile (relative);
        if (folder.isDirectory()) return folder;
    }
    auto parent = exe;
    for (int depth = 0; depth < 8; ++depth)
    {
        const auto next = parent.getParentDirectory();
        if (next == parent) break;
        parent = next;
        const auto folder = parent.getChildFile (relative);
        if (folder.isDirectory()) return folder;
    }
    return {};
}

// Original cuts have transparent pixels and exactly two opaque inks. Every
// body edit below uses those same inks. Other colours belong to props only.
constexpr juce::uint32 black = 0xff000000, white = 0xfff8f8f8;
constexpr juce::uint32 cyan = 0xff59fff0, blue = 0xff3976ea, pink = 0xffff5aa9;
constexpr juce::uint32 gold = 0xffffdb47, amber = 0xffe48021, grape = 0xff7d3adb;

struct Canvas
{
    explicit Canvas (Image& dest) : pixels (dest, Image::BitmapData::readWrite) {}
    Image::BitmapData pixels;
    Point propOffset {};

    void dot (int x, int y, juce::uint32 c)
    {
        x += propOffset.x;
        y += propOffset.y;
        if (juce::isPositiveAndBelow (x, 40) && juce::isPositiveAndBelow (y, 40))
            pixels.setPixelColour (x, y, juce::Colour (c));
    }
    void rect (int x, int y, int w, int h, juce::uint32 colour)
    {
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                dot (x + i, y + j, colour);
    }
    // '.' leaves the original pixel intact, '_' removes it. Direction -1
    // places a paired piece of clothing or the other flipper, never the face.
    void stamp (int x, int y, std::initializer_list<const char*> rows, int direction = 1)
    {
        for (const auto* row : rows)
        {
            int u = x;
            for (; *row != 0; ++row, u += direction)
            {
                switch (*row)
                {
                    case '_': dot (u, y, 0); break;
                    case '#': dot (u, y, black); break;
                    case 'o': dot (u, y, white); break;
                    case 'C': dot (u, y, cyan); break;
                    case 'B': dot (u, y, blue); break;
                    case 'P': dot (u, y, pink); break;
                    case 'Y': dot (u, y, gold); break;
                    case 'A': dot (u, y, amber); break;
                    case 'V': dot (u, y, grape); break;
                    default: break;
                }
            }
            ++y;
        }
    }
    void stick (int x, int y, int x1, int y1)
    {
        const int n = std::max (1, std::max (std::abs (x1 - x), std::abs (y1 - y)));
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i <= n; ++i)
            {
                const int u = x + (x1 - x) * i / n, v = y + (y1 - y) * i / n;
                if (pass == 0) rect (u - 1, v - 1, 3, 3, black);
                else dot (u, v, i % 5 == 0 ? white : gold);
            }
    }
    void sparkle (int x, int y)
    {
        stamp (x - 2, y - 2, { "..#..", ".#Y#.", "#YoY#", ".#Y#.", "..#.." });
    }
    void faceRight()
    {
        for (int y = 0; y < 40; ++y)
            for (int x = 0; x < 20; ++x)
            {
                const auto left = pixels.getPixelColour (x, y);
                pixels.setPixelColour (x, y, pixels.getPixelColour (39 - x, y));
                pixels.setPixelColour (39 - x, y, left);
            }
    }
    void arm (int x, int y, int handX, int handY)
    {
        const int n = std::max (1, std::max (std::abs (handX - x), std::abs (handY - y)));
        // Round the shoulder, then narrow to a one-pixel wrist. Outline
        // the whole bend before filling to avoid seams between segments.
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i <= n; ++i)
            {
                const int u = x + juce::roundToInt ((float) (handX - x) * i / n);
                const int v = y + juce::roundToInt ((float) (handY - y) * i / n);
                if (i * 3 <= n * 2)
                {
                    if (! pass)
                    {
                        rect (u - 2, v - 1, 5, 3, black);
                        rect (u - 1, v - 2, 3, 5, black);
                    }
                    else rect (u - 1, v - 1, 3, 3, white);
                }
                else if (! pass)
                {
                    rect (u - 1, v, 3, 1, black);
                    rect (u, v - 1, 1, 3, black);
                }
                else dot (u, v, white);
            }
    }

    // Detect the solid black hairline, skipping isolated tears and action
    // marks above it. Works on the original and on mirrored desktop frames.
    Point hair (bool ginji) const
    {
        if (! ginji)
        {
            // A round head may have no horizontal run; two separate ears
            // should share one headband centred over both.
            int top = 40, left = 40, right = -1;
            for (int y = 0; y < std::min (40, top + 5); ++y)
                for (int x = 0; x < 40; ++x)
                    if (pixels.getPixelColour (x, y).getAlpha() >= 128)
                    {
                        top = std::min (y, top);
                        left = std::min (x, left);
                        right = std::max (x, right);
                    }
            if (right >= left) return { std::clamp ((left + right) / 2, 13, 26), top };
        }
        for (int y = 0; y < 36; ++y)
        {
            int run = 0, best = 0, end = 0;
            for (int x = 0; x < 40; ++x)
            {
                const auto colour = pixels.getPixelColour (x, y);
                run = colour.getAlpha() >= 128 && colour.getRed() < 32 ? run + 1 : 0;
                if (run > best) { best = run; end = x; }
            }
            if (best >= 5) return { end - best / 2, y };
        }
        return { 19, 11 };
    }

    void dress (int outfit, bool ginji)
    {
        if (outfit == 0) return;
        const auto head = hair (ginji);
        const int x = head.x, y = head.y;
        if (outfit == 1)
        {
            stamp (x - 8, y - 3, {
                ".....########.....",
                "...##CCCCCCCC##...",
                "..#CC########CC#..",
                ".#CB#........#BC#.",
                "#CB#..........#BC#",
                "#B#............#B#",
                "##..............##" });
            // Only the rear cup is visible on a long side-facing snout.
            int l = 39, r = 0;
            for (int v = y + 4; v < std::min (40, y + 11); ++v)
                for (int u = 0; u < 40; ++u)
                    if (pixels.getPixelColour (u, v).getAlpha() > 127)
                    {
                        l = std::min (u, l);
                        r = std::max (u, r);
                    }
            for (int d : { -1, 1 })
            {
                if ((d < 0 && x - l > r - x + 3) || (d > 0 && r - x > x - l + 4)) continue;
                stamp (x + (d > 0 ? 8 : -7), y + 3, {
                    ".###..",
                    "#PPV#.",
                    "#PoPV#",
                    "#PCPV#",
                    "#PCPV#",
                    "#PPPV#",
                    "#VVV#.",
                    ".###.." }, d);
            }
        }
        else if (outfit == 2)
        {
            stamp (x - 6, std::max (0, y - 7), {
                "......##......",
                ".#...#YY#...#.",
                "#Y#..#Yo#..#Y#",
                "#oY##YYYY##Yo#",
                ".#YYYYPPYYYY#.",
                ".#AYYAPPAYYA#.",
                "..#AAAAAAAA#..",
                "..##########.." });
        }
        else if (outfit == 3)
        {
            stamp (x + 3, y - 2, {
                "....#....",
                "...#Y#...",
                "...#Y#...",
                "###YoY###",
                "#YoYYYYY#",
                ".#YYYYA#.",
                "..#YYA#P#",
                ".#YA#YA#P#",
                ".##..###V#",
                "......###" });
        }
        else if (outfit == 4)
        {
            stamp (x - 8, std::max (0, y - 5), {
                "..####......####..",
                ".#oPPP#....#PPPo#.",
                ".#oPPP######PPPo#.",
                "#PPPVV#PoPP#VVPPP#",
                "#PPPPV#PPPP#VPPPP#",
                ".#PPPP#PVVP#PPPP#.",
                ".#PVV########VVP#.",
                "..###PV#..#VP###..",
                "....#PP#..#PP#....",
                "...#P##....##P#...",
                "...##........##..." });
        }
        else if (outfit == 5)
        {
            stamp (x - 6, std::max (0, y - 9), {
                ".........###..",
                "........#oCC#.",
                "........#CCB#.",
                "........#BBV#.",
                "........####..",
                ".......#o#....",
                "......#o#.....",
                "....#######...",
                "...#oCCCCBB#..",
                "..#oCCPPBBVV#.",
                "..###########." });
            stamp (x - 5, std::max (0, y - 8), { ".C.", "CoC", ".C." });
        }
    }
};

// The source cuts are named <serial>_<PetAnim>_<frame>. Match the desktop's
// baseline rule exactly, translating whole pixels without resampling.
Image loadCut (const juce::File& file, bool ginji, int offsetX, bool drummer = false)
{
    const auto src = juce::ImageFileFormat::loadFrom (file);
    if (src.getWidth() != 40 || src.getHeight() != 40) return {};
    Image normal (Image::ARGB, 40, 40, true, juce::SoftwareImageType());
    const Image::BitmapData input (src, Image::BitmapData::readOnly);
    Image::BitmapData output (normal, Image::BitmapData::writeOnly);
    int floor = -1, top = 40, left = 40, right = -1;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 40; ++x)
            if (input.getPixelColour (x, y).getAlpha() >= 16)
            {
                floor = y;
                top = std::min (top, y);
                left = std::min (left, x);
                right = std::max (right, x);
            }
    if (floor < top) return {};
    if (! ginji) offsetX = (40 - left - right) / 2;
    // The tiniest pets are only 13 pixels tall. Give them a high stool so
    // their face clears the bass drum. Its bottom stays fixed at row 39.
    const int bottom = drummer && ! ginji ? std::min (39, std::max (30, floor - top + 9)) : 39;
    for (int y = top; y <= floor; ++y)
        for (int x = left; x <= right; ++x)
        {
            const auto px = input.getPixelColour (x, y);
            if (px.getAlpha() >= 16 && juce::isPositiveAndBelow (x + offsetX, 40))
                output.setPixelColour (x + offsetX, y + bottom - floor, px);
        }
    return normal;
}

// Remove the original waving flippers only when a tool replaces them.
void clearHands (Canvas& c)
{
    c.rect (0, 21, 9, 8, 0);
    c.rect (31, 24, 9, 8, 0);
}

void happyEyes (Canvas& c)
{
    for (int eye : { 14, 25 })
        c.stamp (eye - 2, 18, { ".###.", "#ooo#" });
}

void takeOff (Canvas& c)
{
    c.rect (10, 37, 20, 3, 0);
    for (int d : { -1, 1 })
        c.stamp (d == 1 ? 10 : 29, 36, { "..######", ".#ooooo#", "#ooooo#.", ".#####.." }, d);
}

// The original profile walk has just one toe on the ground at x=28..29.
// On a narrow trace alternate the tucked toe while the other one stays on
// the contact pixel. Only edit the three rows below the original belly.
void balanceStep (Canvas& c, int side)
{
    c.rect (11, 37, 18, 3, 0);
    c.stamp (side > 0 ? 12 : 27, 37, {
        "#oooo#.#ooooo#",
        ".####.#oooo#..",
        "......####...." }, side);
}

// These small flippers follow the slope of the original lowered fin. Put
// the arm behind the tool and only the curled tip over its handle. Keep the
// shaft visible through the notch. A loose item sits on the upturned palm.
enum class Grasp { handle, palm, bar };
#include "PetFigure.h"
#include "PetFilaments.h"
#include "PetCarry.h"
#include "PetDetails.h"

void flipperTip (Canvas& c, int side, int y, Grasp how)
{
    const auto u = [side] (int v) { return side > 0 ? v : 39 - v; };
    if (how == Grasp::bar)
        c.stamp (u (25), y - 4, {
            "...o##.", "..#ooo#", ".#oooo#", "#ooo#o#",
            "#ooo#..", ".#oo#..", "..##..." }, side);
    else if (how == Grasp::palm)
        c.stamp (u (29), y - 2, {
            "......#.", "..##.#o#", ".ooo#oo#", ".#oooo#.", "..####.." }, side);
    else
        c.stamp (u (29), y - 3, {
            "....##.", "..#.#o#", "..##oo#", ".oooo#.", ".#ooo#.", "..###.." }, side);
}

void openArms (Canvas& c, int height)
{
    for (int x : { 5, 34 })
    {
        c.arm (x == 5 ? 10 : 29, 26, x, height);
        const int side = x == 5 ? -1 : 1;
        c.stamp (x - 2 * side, height - 3, { "..##.", ".#oo#", "#ooo#", "ooo#.", "oo#.." }, side);
    }
}

void loweredFin (Canvas& c, int d)
{
    c.stamp (d == 1 ? 31 : 8, 25, {
        "#....", "o#...", "oo##.", "oooo#", "oooo#", "#oo#.", ".##.." }, d);
}

void needleHop (Canvas& c)
{
    // Match the short, downturned flippers on the original standing cut.
    // The shoulders stay below the smile; only the feet tuck up on takeoff.
    for (int d : { -1, 1 }) loweredFin (c, d);
}

void cheer (Canvas& c, int frame, bool extra, bool ginji, const CastPose* actor)
{
    if (ginji) happyEyes (c);
    for (int i = 0; i < 2; ++i)
    {
        const int side = i == 0 ? -1 : 1;
        const bool small = actor && actor->f.tiny();
        const int x = i == 0 ? (small ? 9 : 5) : (small ? 30 : 34);
        const int y = actor ? actor->root (side).y - (frame == i ? 9 : 4) : (frame == i ? 15 : 21);
        if (ginji) c.arm (i == 0 ? 10 : 29, 26, x, y + 2);
        // Without arms the two balls bounce to either side, with a tiny
        // coloured trail on the ascending ball.
        if (actor && actor->f.handsFree())
        {
            if (frame == i)
                c.stamp (x-1, y+5, { i == 0 ? "C.C" : "P.P", "..o" });
        }
        else if (actor) actor->hold (c, side, small ? 30 : 34, y+2, Grasp::palm);
        c.stamp (x - 4, y - 4, {
            "...###...", ".##oCC##.", ".#CCCBC#.", "#oCBCBCB#", "#CCBoBCC#",
            "#BCBCBCC#", ".#BBCBB#.", ".##BCB##.", "...###..." });
        if (i == 1)
            c.stamp (x - 3, y - 3, { "..oPP..", ".PPPVP.", "oPVPVPV", "PPVoVPP", "VPVPVPP", ".VVPVV.", "..VPV.." });
    }
    c.sparkle (frame == 0 ? 10 : 29, 6);
    if (extra) c.sparkle (frame == 0 ? 34 : 5, 4);
}

void netRim (Canvas& c, int d, int y)
{
    c.stamp (d > 0 ? 29 : 10, y - 5, {
        "...#####...",
        ".##oCCCC##.",
        "#oC#####CC#",
        "#C#....C#C#",
        "#C#.C...#C#",
        "#C#...C.#B#",
        "#B#..C..#B#",
        ".#BC#C#CB#.",
        "..#BCBCB#..",
        "...#CBC#...",
        "....###...." }, d);
}

void carryNet (Canvas& c, int d, int frame, bool ginji, const CastPose* actor)
{
    const auto u = [d] (int x) { return d == 1 ? x : 39 - x; };
    const int y = 8 + frame;
    if (ginji) c.arm (u (27), 29, u (32), 27);
    c.stick (u (33), 31, u (37), y + 4);
    if (ginji) flipperTip (c, d, 28, Grasp::handle);
    if (actor && actor->f.filaments())
        actor->hold (c, d, 33, 30, Grasp::handle);
    else if (actor)
    {
        // The profile has its own arm or leaf. Attach to the outermost
        // opaque pixel of the actual walking cel, before the net rim.
        int rootX = 20, rootY = 31;
        for (int h = 26; h <= 35; ++h)
            for (int i = 20; i <= 30; ++i)
                if (c.pixels.getPixelColour (u (i), h).getAlpha() > 127 && i >= rootX)
                {
                    rootX = i;
                    rootY = h;
                }
        if (actor->f.handsFree())
            c.stick (u (rootX), rootY, u (33), 30);
        else
        {
            c.arm (u (rootX), rootY, u (32), 30);
            c.stamp (u (31), 28, { ".##.", "#oo#", "oo#.", "##.." }, d);
        }
    }
    netRim (c, d, y);
}

// The net meets the moving target at (34,9) or (5,9). The catch then
// follows a short arc from its rim into the jar in the opposite hand.
void catchStars (Canvas& c, const RoomMotion& m, bool frozen, bool release, int frame, bool ginji, const CastPose* actor)
{
    const int d = m.netSide < 0 ? -1 : 1;
    const auto u = [d] (int x) { return d == 1 ? x : 39 - x; };
    const bool reaching = frozen || m.netStep >= 4;
    const bool caught = m.netStep >= 5;
    const int y = reaching ? std::clamp (m.starY, 5, 19) : (m.activity == Activity::cheer ? 11 : 16);
    const int x = u (34), hand = reaching ? 16 : 24;
    if (ginji) c.arm (u (29), 26, u (32), hand + 2);
    c.stick (u (30), hand + 5, x, y + 4);
    if (ginji)
        c.stamp (u (29), hand, { "..###..", ".#ooo#.", "#ooooo#", "oooooo#", "ooooo#.", ".####.." }, d);
    else if (actor)
        actor->hold (c, d, 31, hand + 4, Grasp::handle);
    netRim (c, d, y);
    const int jar = ginji ? 7 : 1;
    if (actor) actor->hold (c, -d, 28, 31, Grasp::handle);
    c.stamp (u (jar), 26, {
        "..######...", "..#PPPV#...", ".########..", "#oCCCCCCB#.",
        "#CBVVVVVB#.", "#CBVVVVVB#.", "#CBVVVVVB#.", "#CBVVVVVB#.",
        ".#BBBBBB#..", "..######..." }, d);
    if (ginji) c.stamp (u (5), 27, { "..##.", ".#oo#", "#ooo#", "#ooo#", ".###." }, d);
    else if (actor && ! actor->f.handsFree() && ! actor->f.filaments())
        c.stamp (u (9), 30, { ".##.", "#oo#", "#ooo", ".##." }, d);
    const int count = m.stars - (caught ? 1 : 0);
    if (count >= 1) c.dot (u (jar + 3), 32, gold);
    if (count >= 2) c.dot (u (jar + 6), 32, white);
    if (count >= 3) c.dot (u (jar + 5), 30, gold);
    if (frozen)
    {
        c.stamp (x - 4, y - 4, {
            "....#....", "...#Y#...", "...#Y#...", "###YoY###", "#YooooYY#",
            ".#YYYYA#.", "..#YYA#..", ".#YA#YA#.", ".##...##." });
        if (ginji)
            for (int eye : { 14, 25 }) c.sparkle (eye, 19);
        c.sparkle (u (6), 10);
    }
    else if (release || caught)
    {
        c.sparkle (x, y);
        c.sparkle (u (26), 6);
    }
    if (! frozen && m.activity == Activity::notice)
        c.stamp (u (4), 7, {
            ".###.", "#oYY#", "#YYY#", ".#Y#.", ".###.", ".....", ".###.", ".#Y#.", ".###." }, d);
    if (! frozen && m.activity == Activity::cheer)
    {
        if (ginji) happyEyes (c);
        c.sparkle (u (6), frame ? 8 : 12);
        if (! frame) c.sparkle (u (12), 6);
    }
}

void drumKit (Canvas& c, const RoomMotion& m, bool ginji, const CastPose* actor)
{
    if (ginji)
    {
        // The seated cut has closed eyes. Keep the smile and clear the
        // original mitts before laying the kit across its lap.
        c.rect (12, 29, 16, 6, white);
        c.rect (12, 22, 16, 2, white);
        c.dot (14, 22, black);
        c.dot (25, 22, black);
    }
    for (size_t i = 0; i < 2; ++i)
    {
        const int d = i == 0 ? 1 : -1;
        const auto u = [d] (int x) { return d == 1 ? x : 39 - x; };
        const bool hit = m.drum[i] == 2;
        const bool accent = hit && m.accent[i];
        const auto shell = i == 0 ? blue : grape;
        const auto rim = i == 0 ? cyan : pink;

        // Gold hats at the left, a higher crash at the right. The feet,
        // cymbal stands and bass drum all meet the same bottom scanline.
        const int y = i == 0 ? 20 : 17;
        c.rect (u (4) - 1, y + 1, 3, 37 - y, black);
        c.rect (u (4), y, 1, 38 - y, white);
        c.stamp (u (0), 36, { "...###...", "..#o#o#..", ".#o#.#o#.", "###...###" }, d);
        c.stamp (u (0), y - 2, {
            "...###....", "..#oYY##..", ".#YYoYYY#.", "#YYYYYYAA#", ".########." }, d);
        if (i == 0) c.stamp (0, y + 3, { "#YAAAAAAA#", ".########." });

        // Short tom, hoops, two lugs and a bright reflection on the head.
        c.stamp (u (4), 29, {
            "..########..", ".#oooooooo#.", "#oooooooooo#", ".##########.",
            ".#o#....#o#.", ".#o#....#o#.", ".#o#....#o#.", ".##########." }, d);
        c.rect (u (d > 0 ? 6 : 13), 31, 8, 1, hit ? gold : rim);
        c.rect (u (d > 0 ? 8 : 11), 33, 4, 3, shell);
        c.rect (u (d > 0 ? 8 : 11), 33, 4, 1, rim);
        c.stick (u (12), 28, u (hit ? 6 : 8), hit ? 29 : 14);
        if (hit)
        {
            c.stamp (u (4), 27, { ".###.", "#oYY#", "#YYA#", ".###." }, d);
            c.dot (u (2), 27, rim);
            c.dot (u (3), 28, white);
            if (accent) c.sparkle (u (4), y - 6);
        }
        else c.stamp (u (7), 12, { ".##.", "#oY#", "#YA#", ".##." }, d);
        if (actor)
        {
            if (actor->f.handsFree())
            {
                // Pivot the beater directly on the rim. The pet kicks the
                // drum below it and a cam flips the mallet on the next beat.
                c.stamp (u (10), 26, { ".###.", "#BBB#", hit ? "#BYB#" : "#BoB#", ".###." }, d);
            }
            else actor->hold (c, -d, 27, 27, Grasp::handle);
            continue;
        }
        c.stamp (u (10), 26, {
            "..###..", ".#ooo#.", "#ooooo#", "#ooooo#", ".#ooo#.", "..###.." }, d);
    }
    // A large front-facing kick with a pixel star on its dark head.
    c.stamp (13, 29, {
        "....######....",
        "..##oCCCCB##..",
        ".#oC######BB#.",
        ".#C###YY###B#.",
        "#oC##YYYY##BB#",
        "#C#YYYooYYY#B#",
        "#C###YYYY###B#",
        ".#B##Y##Y##V#.",
        ".#BB######VV#.",
        "..##BBBBVV##..",
        "..##########.." });
}

void gripNeedle (Canvas& c, int frame, bool ginji, int reading, const CastPose* actor, int outfit)
{
    // Tightrope pole with a VU tick at each end. Keep the real needle
    // visible under the feet instead of drawing a second pointer.
    const int tilt = reading < 0 ? -1 : reading > 0 ? 1 : frame ? -1 : 1;
    const bool compact = actor && (actor->f.tiny() || actor->f.form == Form::octopus);
    const bool onCrown = actor && (actor->f.dome() || actor->f.beak()) && ! outfit;
    const int centre = onCrown ? actor->f.crown.y-4 : compact ? 36 : actor ? std::min (34, actor->f.belt - 1) : 30;
    for (int x = 2; x <= 37; ++x)
    {
        const int y = centre + juce::roundToInt ((2 * x - 39) * tilt / 35.f);
        c.rect (x, y, 1, compact ? 3 : 4, black);
        c.dot (x, y + 1, white);
        if (! compact) c.dot (x, y + 2, pink);
    }
    // A miniature spirit level. The bubble floats to the raised end.
    const int bubble = 18 - 2 * reading;
    if (compact)
    {
        c.stamp (12, centre, { ".##############.", "#BBBBC#CC#CBBBB#", "#CCCCCCCCCCCCCC#", ".##############." });
        c.stamp (bubble, centre+1, { "oYYo", ".YY." });
    }
    else
    {
        c.stamp (12, centre - 1, {
            ".##############.", "#BBBBC#CC#CBBBB#", "#CCCCCCCCCCCCCC#",
            "#BBBBC#CC#CBBBB#", ".##############." });
        c.stamp (bubble, centre, { ".oo.", "oYYo", ".YY." });
    }
    if (ginji)
    {
        c.rect (12, 18, 16, 3, white);
        for (int eye : { 14, 25 })
            c.rect (eye - reading / 2, 19, 1, 2, black);
        if (std::abs (reading) == 2)
        {
            const int sign = reading > 0 ? 1 : -1;
            c.stamp (reading > 0 ? 31 : 8, frame ? 10 : 14,
                     { "..#..", ".#C#.", "#oCC#", "#CCB#", ".###." }, sign);
            c.rect (14, 23, 12, 2, white);
            c.stamp (16, 23, { ".######.", "#oooooo#" });
        }
    }
    for (const int d : { -1, 1 })
    {
        if (compact)
            c.stamp (d == 1 ? 33 : 6, centre-2+d*tilt, { ".##.", "#oP#", "#PP#", "#PP#", ".##." }, d);
        else c.stamp (d == 1 ? 32 : 7, centre - 2 + d * tilt, {
            "..###..", ".#oPP#.", ".#oPP#.", ".#PPP#.",
            ".#PPP#.", ".#PPP#.", ".#PP#..", "..##..." }, d);
        if (actor)
        {
            actor->hold (c, d, 30, centre + d * tilt, Grasp::bar);
            if (d * reading == 2)
                c.stamp (d > 0 ? 32 : 7, frame ? 11 : 14, { ".#.", "#o#", "#C#", ".#." }, d);
            continue;
        }
        c.stamp (d == 1 ? 24 : 15, centre - 4 + d * tilt, {
            ".....#..", "....#o#.", "..##oo#.", ".#ooooo#",
            "#oooooo#", "#oooooo#", "#ooooo#.", ".#####.." }, d);
    }
}

void stomp (Canvas& c, const RoomMotion& m)
{
    const int d = m.facing;
    const auto u = [d] (int x) { return d == 1 ? x : 39 - x; };
    // One broad planted sole and a tucked foot. Impact rings live on the
    // speaker itself so that they cannot shift the sprite's foot anchor.
    c.rect (10, 37, 20, 3, 0);
    c.stamp (u (10), 36, { "...#######", ".##oooooo#", "#ooooooo#.", ".#######.." }, d);
    c.stamp (u (23), 35, { ".####...", "#oooo##.", ".#ooooo#", "..#####." }, d);
    openArms (c, 23);
    happyEyes (c);
}

// Recolour the original cut, including the chosen outfit, only when the
// held pose changes. No readback of the liquid renderer or per-frame mask.
void chromeCoat (Canvas& c, int frame, bool ginji, const CastPose* actor)
{
    constexpr juce::uint32 night = 0xff261c44, dusk = 0xff4d4885, sky = 0xff9ccefb,
                           ice = 0xffeaffff, blush = 0xffff9bc9, steel = 0xff6366af;
    if (frame == 3)
    {
        if (ginji) happyEyes (c);
        c.stamp (28, 31, { "..#..", ".#o#.", "#oCC#", "#BVB#", ".###." });
        return;
    }
    const bool strain = frame == 5 || frame == 6;
    const int top = actor ? actor->f.crown.y : 11;
    const int height = frame == 1 ? 39-(40-top)/6 : frame == 2 ? 40-(40-top)/2
                     : frame == 4 ? top+(40-top)/3 : frame == 7 ? 39-(40-top)/3 : 3;
    const int lean = frame == 5 ? -1 : frame == 6 ? 1 : 0;
    // In the middle of the struggle two irregular bands of the face are
    // still visible through the liquid. The dark contour stays one pixel.
    for (int x = 0; x < 40; ++x)
    {
        const int offset = std::abs (x - 20 - 2 * lean);
        const int lip = height - (offset > 9 ? 2 : 0) + (x + 7 * frame) / 4 % 3;
        for (int y = std::max (0, lip); y < 40; ++y)
        {
            auto pixel = c.pixels.getPixelColour (x, y);
            if (pixel.getAlpha() < 128 || pixel.getARGB() == black) continue;
            if (actor && strain && x >= 12 && x <= 27
                && y >= actor->f.eye1.y - 1 && y <= actor->f.eye2.y + 1) continue;
            if (ginji && strain && y >= 16 && y <= 21 && x >= 11 && x <= 28
                && (y > 16 || (x > 12 && x < 27))) continue;
            const int stripe = (y + offset * offset / 18 + x / 7 - lean * 2) % 19;
            auto ink = stripe < 2 ? ice : stripe < 5 ? sky : stripe < 8 ? steel
                     : stripe < 10 ? night : stripe == 10 ? blush : stripe < 13 ? dusk
                     : stripe < 15 ? steel : stripe < 17 ? sky : ice;
            if (y == lip || (x + lean == 11 && y < 27)) ink = ice;
            if (offset >= 12 && y > lip + 1) ink = dusk;
            c.dot (x, y, ink);
        }
    }
    if (actor && strain)
    {
        const auto head = actor->map (actor->f.crown);
        c.stamp (head.x-6, head.y-2, { "...#######...", ".##oCCCCCB##.", "#oCCCCBBBBBB#", ".#BBVVVVVBB#." });
        const int y = actor->f.eye2.y;
        if (actor->f.handsFree())
            c.stamp (head.x+lean*4, head.y+1, { "#B#", "#C#", ".C.", ".o." });
        else for (int side : {-1,1})
            c.stamp (side > 0 ? 28 : 11, y + lean * side * 3, { ".##..", "#oC#.", "#CCB#", ".###." }, side);
        actor->blink (c, false);
    }
    if (strain && ginji)
    {
        // A continuous liquid meniscus folds over the crown. Leave just
        // the little eye window open as the pet pushes against the skin.
        for (int i = 0; i < 3; ++i)
        {
            const int side = lean * (i & 1 ? -1 : 1);
            c.stamp (side > 0 ? 27 : 12, 12 + i * 7, {
                "..####.", ".#oCCB#", "#oCCBB#", ".#CBV#.", "..###.." }, side);
        }
        c.stamp (11, 10, { "....##########....", "..##ooCCCCCCBB##..",
                           ".#oCCCCBBBBBBBBB#.", "#CCBBBVVVVVCCCCCB#", "#BBBVVPPPPBBCCooC#" });
        if (frame == 6)
            for (const int side : { -1, 1 })
                c.stamp (side < 0 ? 12 : 27, 17, { "#ooo", "o##o", "#ooo" }, -side);
        else c.stamp (18, 23, { ".##.", "#BB#", ".##." });
    }
    if (frame >= 4) c.sparkle (frame == 5 ? 29 : 9, frame == 7 ? 30 : 15);
    if (frame == 7)
        for (int i : { 6, 26 })
            c.stamp (i, 30, { ".oC#.", "#BC#.", ".#C#.", "..#.." });
}

// Each instrument supplies a held cel, never an audio-rate pose. These
// pieces live on the original 40 px cel and share its alpha hit mask. Draw
// the object in right-hand coordinates and mirror only the prop when needed.
void playInstrument (Canvas& c, const RoomMotion& m, int outfit, bool ginji, bool airborne, CastPose* actor)
{
    const int d = m.facing < 0 ? -1 : 1;
    const auto x = [d] (int u) { return d > 0 ? u : 39 - u; };
    const auto prop = [&] (int u, int y, std::initializer_list<const char*> rows)
    {
        c.stamp (x (u), y, rows, d);
    };
    const bool contact = m.propFrame == 2;
    const bool finish = m.propFrame == 3;
    const bool ready = m.propFrame == 0;
    const bool active = m.live && ! ready && ! finish;
    const bool front = ginji && m.play != Play::cart;
    const bool onTrace = (m.play == Play::towers && m.style < 10) || (m.play == Play::rope && m.style == 0);
    const bool board = m.play == Play::ski && (m.style == 0 || m.style == 2);
    if (front)
    {
        clearHands (c);
        const bool both = board || (m.play == Play::rope && onTrace) || m.play == Play::spring
                       || m.play == Play::lift || m.play == Play::fan || m.play == Play::chrome
                       || m.play == Play::cable || m.play == Play::metronome || m.play == Play::traffic;
        if (! both)
        {
            loweredFin (c, -d);
            if (m.play == Play::keys || (m.play == Play::scarf && finish)) loweredFin (c, d);
        }
        if (airborne) takeOff (c);
        else if (active && (onTrace || m.play == Play::tape))
            balanceStep (c, contact ? -d : d);
        if (finish || (contact && m.play == Play::mirror)) happyEyes (c);
    }

    // Lift the whole unscaled cut so the wheels or ski meet the fixed floor.
    // Put the outfit on *after* this translation to retain its full outline.
    const int lift = m.play == Play::cart ? 5 : board ? 2 : 0;
    if (lift != 0)
    {
        for (int y = 0; y < 40 - lift; ++y)
            for (int u = 0; u < 40; ++u)
                c.pixels.setPixelColour (u, y, c.pixels.getPixelColour (u, y + lift));
        c.rect (0, 40 - lift, 40, lift, 0);
    }
    if (actor)
    {
        actor->lift = lift;
        if (actor->f.handsFree() && m.play == Play::lift && m.style == 0 && m.activity == Activity::grab)
            climbWithoutHands (c, *actor, contact, m.variant == 3);
        const bool workingHard = (m.play == Play::spring && (m.zone == 3 || m.zone == 4))
                              || m.play == Play::cable || m.play == Play::fan || m.play == Play::lift;
        if (finish || (m.propFrame == 4 && ! workingHard))
            actor->blink (c, true);
        else if (contact || (m.propFrame == 4 && workingHard))
            actor->blink (c, false);
        const bool both = board || m.play == Play::cable || m.play == Play::metronome || m.play == Play::traffic
                       || (m.play == Play::rope && onTrace) || m.play == Play::fan
                       || m.play == Play::lift || m.play == Play::chrome
                       || (m.play == Play::spring && (m.zone == 3 || m.zone == 4))
                       || (m.play == Play::mirror && active && (m.zone == 4 || m.zone == 2));
        if (! both) actor->relax (c, -d);
        actor->headwear (c, outfit);
    }
    else c.dress (outfit, ginji);
    if (actor) c.propOffset = crownCargo (*actor, m, outfit, d);
    const auto grip = [&] (int side, int y, Grasp how = Grasp::handle)
    {
        if (actor)
        {
            if (c.propOffset != Point()) return;
            const bool empty = ! localTool (m, side);
            if (empty && actor->f.handsFree()) return;
            actor->hold (c, side, how == Grasp::bar ? 28 : 32, y, how,
                         empty && actor->f.filaments() && how != Grasp::bar);
            return;
        }
        flipperTip (c, side, y, how);
    };

    // Stage the near shoulder behind the prop. The original profile cut
    // already carries its own arm and is used only on the approach.
    const auto reach = [&] (int side, int y, int toX = 32)
    {
        if (actor) { actor->hold (c, side, toX, y, Grasp::handle); return; }
        const int shoulder = side > 0 ? 29 : 10;
        c.arm (shoulder, 27 - lift, side > 0 ? toX : 39 - toX, y);
        // The inner shoulder blends into the white body, just as it does
        // on the source cut. Do not outline a separate fist at its root.
        c.dot (shoulder - side * 2, 26 - lift, white);
        c.dot (shoulder - side * 2, 27 - lift, white);
    };
    const auto poleY = [&] (int u)
    {
        const int tilt = m.propFrame == 1 ? -1 : contact ? 1 : 0;
        const int level = actor && (actor->f.dome() || actor->f.beak()) && ! outfit ? actor->f.crown.y-2
                        : actor ? std::min (36,actor->f.belt) : 31;
        return level + juce::roundToInt ((u - 19.5f) * tilt * .125f);
    };
    const int flagGrip = m.style >= 10 ? (contact ? 26 : 28) : m.cueStep == 2 ? 31 : 24;
    if (front)
    {
        switch (m.play)
        {
            case Play::traffic: case Play::keys: case Play::lift: case Play::chrome: case Play::fan: break;
            case Play::rope:
                if (! onTrace) { reach (d, 27); break; }
                for (int side : { -1, 1 }) reach (side, poleY (side > 0 ? 28 : 11), 28);
                break;
            case Play::spring: break;
            case Play::ski:
                if (! board) { reach (d, contact ? 24 : 28); break; }
                [[fallthrough]];
            case Play::cable: case Play::metronome:
                for (int side : { -1, 1 })
                    reach (side, m.play == Play::ski ? 27 : m.play == Play::cable ? 26 : (contact ? 30 : 28));
                break;
            case Play::towers: reach (d, flagGrip); break;
            case Play::tape: reach (d, m.zone >= 3 ? 33 : 28); break;
            case Play::stamp: reach (d, m.zone == 3 && ! finish ? (contact ? 30 : 32) : (contact ? 29 : 24)); break;
            case Play::gadget: reach (d, 30); break;
            case Play::mirror: if (active) reach (d, contact ? 25 : 28); break;
            case Play::scarf: if (! finish) reach (d, m.zone == 1 ? 31 : 29); break;
            default: reach (d, 28); break;
        }
    }

    switch (m.play)
    {
        case Play::towers:
        {
            if (m.style >= 10)
            {
                // A downward plot sheds pixels from the ceiling. For a
                // side-firing plot, brace behind a tiny striped windbreak.
                if (m.style < 20)
                {
                    c.stick (x (32), 28, x (32), 11);
                    prop (21, 5, { ".......#####.......", "....###PPoYY###....", "..##PPPPooYYYYY##..",
                                   ".#PPPPPoooYYYYYYY#.", "###################" });
                }
                else prop (c.propOffset == Point() ? 32 : 30, 16,
                           { ".######.", "#oooCCB#", "#PPPPPV#", "#oooCCB#", "#PPPPPV#",
                             "#oooCCB#", "#PPPPPV#", "#oooCCB#", "#PPPPPV#", "#oooCCB#", ".######." });
                grip (d, flagGrip);
                break;
            }
            #include "PeakHand.h"
            break;
        }
        case Play::ski:
        {
            if (ginji && m.propFrame == 2)
            {
                for (int eye : { 14, 25 }) c.rect (eye - 1, 19, 3, 1, black);
                c.rect (14, 23, 12, 2, white);
                c.stamp (18, 22, { ".##.", "#oo#", ".##." });
            }
            if (m.style == 1 && m.propFrame >= 3 && ginji)
            {
                for (int side : { -1, 1 })
                    c.stamp (side > 0 ? 22 : 17, 26, {
                        "...###.", ".##PoP#", "#PPPPP#", "#PVPPP#", ".##PVP#", "...###." }, side);
                c.stamp (17, 27, { ".####.", "#oCCC#", "#CCCB#", ".####." });
            }
            if (actor && m.style == 1 && m.propFrame >= 3)
                c.stamp (15, actor->f.belt - 2, { "##.....##", "#P##.##P#", "#PP#C#PP#", ".##...##." });
            if (! board)
            {
                if (m.style == 1 || m.style == 4)
                {
                    prop (32, contact ? 21 : 25, { "#......#", "#oCCCCB#", ".#BBBB#.", ".#####.." });
                    if (contact) c.sparkle (x (36), 17);
                }
                else
                {
                    prop (32, contact ? 20 : 24, { "..####..", ".#oCCB#.", "#oCCBBB#", "#CC#BBV#", "#BB#VVV#", ".######." });
                }
                grip (d, contact ? 24 : 28, Grasp::palm);
                break;
            }
            // A scuffed two-tone board with an upturned leading edge.
            prop (1, 35, { "...................................##.",
                           "##...............................##C#.",
                           "#P###############################CC#..",
                           ".#PPPPPPPPPCooCCCCCCCCCCCCooCCCCCB#...",
                           "..################################...." });
            for (int side : { -1, 1 })
            {
                const int u = side > 0 ? 32 : 7;
                c.stick (u, 23, u - d * (contact ? 4 : 2), 35);
                grip (side, 27);
            }
            if (active) c.sparkle (x (3), contact ? 27 : 30);
            break;
        }
        case Play::lift:
        {
            if (m.style != 0)
            {
                // The receipt passes in front of the face. The tips of
                // the two fins stay just outside its edges at contact.
                if (actor)
                {
                    if (contact || m.propFrame == 4 || m.propFrame == 5 || finish)
                    {
                        for (int side : {-1,1})
                            actor->hold (c, side, m.propFrame == 5 ? 35 : 32,
                                         contact ? 20 : m.propFrame == 4 ? 15 : 25, Grasp::palm, true);
                    }
                    else for (int side : {-1,1}) actor->relax (c, side);
                    break;
                }
                if (ready)
                    needleHop (c);
                else if (m.propFrame == 1)
                {
                    needleHop (c);
                    c.rect (13, 18, 14, 7, white);
                    for (int eye : { 14, 25 }) c.rect (eye, 17, 1, 2, black);
                    c.stamp (18, 21, { ".##.", "#oo#", ".##." });
                }
                else if (contact || m.propFrame == 4)
                {
                    openArms (c, contact ? 20 : 14);
                    if (contact)
                        for (int eye : { 14, 25 }) c.rect (eye - 1, 19, 3, 1, black);
                    else
                    {
                        c.stamp (12, 18, { "##o", "oo#", "##o" });
                        c.stamp (27, 18, { "##o", "oo#", "##o" }, -1);
                        balanceStep (c, d);
                    }
                }
                else if (m.propFrame == 5)
                {
                    for (int side : { -1, 1 })
                    {
                        reach (side, 24, 36);
                        c.stamp (side < 0 ? 6 : 33, 22, {
                            ".###.", "#ooo#", "oooo#", "ooo#.", ".##.." }, side);
                    }
                    c.rect (14, 23, 12, 2, white);
                    c.stamp (17, 23, { ".####.", "#oooo#" });
                }
                else openArms (c, 26);
            }
            else
            {
                for (int side : { -1, 1 })
                {
                    const int y = m.variant == 3 ? 22 : (side == (contact ? -1 : 1) ? 21 : 29);
                    if (actor)
                    {
                        // One hand is bearing weight, the other is already
                        // reaching for the next rung. Both stay on the rail.
                        const int elbow = actor->root (side).y;
                        const int height = m.variant == 3 ? elbow - 5
                                         : side == (contact ? -1 : 1) ? elbow - (actor->f.tiny() ? 4 : 7)
                                         : elbow + 1;
                        actor->hold (c, side, actor->f.tiny() ? 29 : 31, height, Grasp::handle, true);
                        continue;
                    }
                    reach (side, y, 30);
                    c.stamp (side == 1 ? 29 : 10, y - 3, {
                        "..###.", ".#ooo#", "#oooo#", "oooo#.", ".###.." }, side);
                }
                if (m.variant == 3) prop (32, 11, { ".#.", "#o#", "#C#", ".#." });
                if (active && ginji) balanceStep (c, contact ? -1 : 1);
            }
            break;
        }
        case Play::rope:
        {
            if (m.style != 0)
            {
                if (actor && actor->f.handsFree())
                {
                    // The jar and reel live on the room layer, outside the
                    // sprite. Pin their lead to the species' actual contour.
                    const auto pin = toolSocket (*actor, d);
                    const int tip = 20 + 14 * d;
                    c.stick (pin.x, pin.y, tip, 27);
                    c.dot (tip, 27, cyan);
                }
                else grip (d, 27, m.style == 1 ? Grasp::palm : Grasp::handle);
                if (contact && ginji) happyEyes (c);
                break;
            }
            // The pole gently rocks over the belly. No raised-arm jump.
            for (int u = 2; u <= 37; ++u)
            {
                const int y = poleY (u);
                c.rect (u, y - 1, 1, 3, black);
                c.dot (u, y, u % 6 < 3 ? cyan : white);
            }
            for (int s : { -1, 1 })
            {
                const int y = poleY (s > 0 ? 37 : 2);
                c.stamp (s > 0 ? 35 : 0, y - 2, { ".###.", "#oYY#", "#YYA#", "#AAA#", ".###." });
                grip (s, poleY (s > 0 ? 28 : 11), Grasp::bar);
            }
            break;
        }
        case Play::cart:
        {
            // Driver, rim, headlamp and both visible wheels share one
            // bottom row. A tiny alternating hubcap shows the wheels turn.
            const int y = ginji ? 30 : 34;
            if (ginji && m.propFrame == 4) c.sparkle (5, 9);
            if (active)
            {
                // One channel light per reel, above the vehicle's hopper.
                const auto bulb = m.zone == 2 ? pink : cyan;
                prop (4, 23, { "..###..", ".#ooo#.", ".#ooo#.", "#######" });
                c.rect (x (d > 0 ? 6 : 8), 24, 3, 2, contact ? gold : bulb);
            }
            prop (27, y - 6, { "...###.", "..#o#o#", ".#o#o#.", "#o#o#..", ".###...", "..#o#..", "...#o#." });
            if (actor) actor->hold (c, d, 29, y-3, Grasp::handle);
            c.rect (5, y, 30, 38 - y, black);
            c.rect (6, y + 1, 28, 36 - y, grape);
            c.rect (6, y + 1, 28, 2, pink);
            prop (31, y, { ".####..", "#oPPP#.", "#P#YY##", "#P#oYA#", "#PV###.", "###...." });
            prop (2, y, { "####.", "#oP##", "#PVV#", "#VVV#", ".####" });
            for (int u : { 7, 26 })
            {
                c.stamp (u, 33, { "..###..", ".#####.", "##CCC##", "##CBC##", "##CCC##", ".#####.", "..###.." });
                c.dot (u + (contact ? 4 : 2), 36, white);
            }
            if (ginji) c.sparkle (20, 33);
            if (active) prop (0, contact ? 26 : 28, { ".##..", "#oo#.", ".##.#" });
            break;
        }
        case Play::scarf:
        {
            if (m.zone == 1 || m.zone == 2)
            {
                const bool lowerRoll = m.zone == 1 && c.propOffset == Point();
                if (finish && front) reach (d, lowerRoll ? 31 : 29);
                if (m.zone == 2)
                    prop (28, contact ? 24 : 21, { "....#####...", "...#oYYYA#..", "..#oAAAAAA#.", ".##########.",
                        "....#o#.....", "..#########.", ".#oCCCCCCCB#", ".##########." });
                else
                    prop (28, lowerRoll ? 23 : 19, { "....####....", "..##oCCC##..", ".#oCB##BBC#.", "#oC##oo#BBC#",
                        "#CC#oooo#CB#", "#CC#oooo#CB#", "#BCB#oo##CB#", ".#BBB##BCC#.", "..##BBB###..", "....####...." });
                if (contact) prop (33, lowerRoll ? 24 : 20, { "YY", "AA" });
                grip (d, lowerRoll ? 31 : 29);
                break;
            }
            if (m.zone == 3)
            {
                if (finish && front) reach (d, 29);
                c.stick (x (31), 30, x (contact ? 30 : 37), 13);
                prop (contact ? 28 : 35, 10, { ".###.", "#oPo#", "#o#o#", ".###." });
                grip (d, 29);
                break;
            }
            // The loose yarn grows into a striped scarf in two stitches.
            if (actor && ! ready)
            {
                const int belt = std::min (35, actor->f.belt - 1);
                const int w = actor->f.tiny() ? 7 : 10;
                c.rect (20-w, belt-1, 2*w, 4, black);
                c.rect (21-w, belt, 2*w-2, 2, pink);
                for (int u : {-4,0,4}) c.rect (19+u, belt, 2, 2, gold);
            }
            if (front && ! ready)
            {
                c.rect (9, 26, 22, 5, black);
                c.rect (10, 27, 20, 3, pink);
                for (int u : { 12, 18, 24 }) c.rect (u, 27, 2, 3, gold);
            }
            const int len = finish ? 10 : contact ? 7 : 4;
            for (int i = 0; i < len; ++i)
                prop (29 + i / 2, 26 + i, { i % 4 == 0 ? "#YYY#" : "#PPV#" });
            prop (29 + len / 2, 26 + len, { "#####", ".#.#." });
            if (! finish)
            {
                c.stick (x (30), 29, x (37), contact ? 20 : 16);
                prop (31, 23, { ".###.", "#oCP#", "#CPC#", "#PCP#", ".###." });
            }
            if (! finish || ! ginji) grip (d, 29);
            break;
        }
        #include "ScoreHand.h"
        case Play::spring:
            #include "DynamicsHand.h"
            break;
        case Play::traffic:
        {
            #include "VuGymPose.h"
            break;
        }
        case Play::beam:
        {
            if (contact && ginji)
            {
                balanceStep (c, -d);
                c.stamp (12, 18, { "##o", "oo#", "##o" });
                c.stamp (27, 18, { "##o", "oo#", "##o" }, -1);
            }
            if (m.propFrame == 4 && ginji) happyEyes (c);
            if (ready || finish) { if (ginji) loweredFin (c, d); break; }
            // Reel and rod butt. The longer pole is part of the scene.
            c.stick (x (30), 32, x (36), 22);
            prop (32, 26, { ".####.", "#YAA#.", "#Y#A#.", "#YYA#.", ".###.." });
            grip (d, 28);
            break;
        }
        case Play::metronome:
        {
            // The raised mallet is held for a complete beat. In key mode
            // a pair of differently coloured mallets alternates instead.
            const bool chimes = m.zone == 2 || m.style == 2;
            for (int side : {-1,1})
            {
                const bool near = side == d;
                if (near || chimes)
                {
                    const bool hit = near == contact;
                    const int top = hit ? 22 : 12;
                    const int tip = side > 0 ? (hit ? 37 : 32) : (hit ? 2 : 7);
                    c.stick (side > 0 ? 32 : 7, contact ? 31 : 29, tip, top);
                    c.stamp (tip - 2, top - 2, { ".###.", near ? "#oYY#" : "#oCC#", near ? "#YAA#" : "#CBB#", ".###." });
                }
                grip (side, contact ? 30 : 28, near || chimes ? Grasp::handle : Grasp::palm);
            }
            if (ginji && contact && ! chimes) balanceStep (c, d);
            break;
        }
        case Play::cable:
            for (int side : { -1, 1 })
            {
                const int u = side > 0 ? 34 : 5;
                const auto ink = side > 0 ? pink : cyan;
                const bool socket = actor && actor->f.handsFree();
                if (socket) patchLead (c, *actor, side, ink, contact);
                else c.stick (u, 18, u - side * 2, 28);
                c.rect (u - 2, 16, 5, 7, black);
                c.rect (u - 1, 17, 3, 5, ink);
                c.dot (u, 18, white);
                if (! socket) grip (side, 26);
            }
            if (m.propFrame == 4 && ginji)
            {
                balanceStep (c, -d);
                c.stamp (13, 18, { "##o", "oo#", "##o" });
                c.stamp (26, 18, { "##o", "oo#", "##o" }, -1);
            }
            break;
        case Play::record:
            if (m.zone == 1 || m.zone == 2)
            {
                // Rehearsal: pencil spinning a stuck reel, or the flipper
                // slapping a clapperboard. Never show a false REC light.
                if (m.zone == 1)
                {
                    c.stick (x (32), 30, x (contact ? 38 : 33), contact ? 21 : 14);
                    prop (contact ? 36 : 31, contact ? 18 : 11, { ".##.", "#oo#", "#YY#", "#AA#" });
                    grip (d, 28);
                }
                else
                {
                    grip (d, 28, Grasp::palm);
                    if (ginji && contact)
                    {
                        happyEyes (c);
                        balanceStep (c, -d);
                    }
                }
            }
            else
            {
                // A separate illuminated tally is exclusively for real takes.
                c.stick (x (32), 16, x (32), 31);
                c.stamp (d > 0 ? 27 : 0, 8, { ".###########.", "#oooPoPoPoPo#", "#oPPPoPoPoPo#",
                                                "#oooPoooPooo#", "#PPoPoPoPoPo#", "#oooPoPoPoPo#",
                                                "#VVVVVVVVVVV#", ".###########." });
                if (contact) c.dot (x (33), 6, pink);
                grip (d, 28);
            }
            break;
        #include "MachineHand.h"
        case Play::gadget:
        {
            const int y = (contact ? 17 : 18) + (c.propOffset == Point() ? 4 : 0);
            if (m.variant == 0)
            {
                prop (29, y, { ".########.", "#oCCCCCCB#", "#C######B#", "#C#ooYo#B#", "#C######B#",
                               "#CooPooPB#", "#CBBBBBBB#", "#CooPooPB#", "#CBBBBBBB#", "#CooPYAPB#", ".########." });
                if (contact) prop (35, y + 5, { "Y" });
            }
            else if (m.variant == 1)
            {
                prop (29, y, { "......###.", ".....#oPP#", "....##PPV#", "...#o#PV#.", "...#oC##..", "..#oCB#...",
                               ".#oCB#....", ".#CB#.....", "#BB#......", "###......." });
                if (active) prop (28, contact ? 33 : 30, { ".#.", "#P#", "#V#", ".#." });
            }
            else if (m.variant == 4)
            {
                prop (30, y - 1, { ".####.", "#oYYY#", "#YAAY#", "#YYYV#", "#YAAV#", "#YYYV#",
                                   "#YAAV#", "#YYYV#", "#YAAV#", "#YYYV#", ".####." });
            }
            else if (m.variant == 6)
            {
                if (contact)
                    prop (28, y + 2, { ".........###", "......###oC#", "...###oooC#.", "###oooo#oC#.", "#Coo##ooC#..",
                                       ".##B#ooCC#..", "...#B##C#...", "...##..##...", "...#........" });
                else
                    prop (29, y, { "#########.", "#YYYYYYY#.", "#YAAAAAY#.", "#YYYYYYY#.", "#YAAAYYY#.", "#YYYYYYY#.",
                                   "#YYYY####.", "#YYYY#o#..", "#YYYY##...", "######...." });
            }
            else
            {
                prop (29, y - 1, { "....###....", "....#P#....", "...#####...", ".##CCCCC##.", ".#Coo#ooC#.",
                                   "#Cooo#oooC#", "#Cooo#oooC#", "#CoooooooC#", ".#CoooooC#.", ".##BBBBB##.", "...#####..." });
                prop (34, y + 5, { contact ? "###" : "#.." });
                if (! contact) c.dot (x (33), y + 6, black);
            }
            if (front && m.variant == 2) balanceStep (c, contact ? d : -d);
            if (front && m.variant == 3 && finish)
            {
                c.stamp (12, 18, { "#oo", "o##", "#oo" });
                c.stamp (24, 18, { "oo#", "##o", "oo#" });
                c.rect (14, 23, 12, 2, white);
                c.stamp (18, 22, { ".##.", "#oo#", ".##." });
            }
            if (front && m.variant == 5 && contact) happyEyes (c);
            grip (d, 30, m.variant == 1 ? Grasp::handle : Grasp::palm);
            break;
        }
        #include "DeskHand.h"
        case Play::orbit:
            #include "StageHand.h"
            break;
        case Play::chrome:
            if (actor)
            {
                if (m.propFrame >= 5) actor->stretch (c, m.propFrame == 5 ? 25 : 19);
                else for (int side : {-1,1}) actor->relax (c, side);
            }
            if (ginji)
            {
                if (m.propFrame == 5 || m.propFrame == 6)
                    openArms (c, m.propFrame == 5 ? 24 : 20);
                else if (m.propFrame == 7) openArms (c, 25);
                else needleHop (c);
            }
            if (m.live && ! ready) chromeCoat (c, m.propFrame, ginji, actor);
            break;
        case Play::prism:
            if (ginji && contact)
            {
                c.rect (14, 23, 12, 2, white);
                c.stamp (18, 22, { ".##.", "#oo#", ".##." });
            }
            if (ginji && m.propFrame == 4)
            {
                happyEyes (c);
                balanceStep (c, d);
            }
            if (c.propOffset == Point()) c.stick (x (35), 25, x (32), 28);
            prop (32, 16, { "...##...", "...#o#..", "..#oC#..", "..#oC#..", "..#oCB#.", ".#oCCB#.",
                            ".#CCCB#.", ".#CCCBV#", "#BBBBVV#", "#VVVPPP#", "########" });
            if (active)
                prop (35, contact ? 11 : 8, { "....P", "...PY", "..PYC", ".PYC.", "PYC..", "YC..." });
            grip (d, 28, Grasp::palm);
            break;
        case Play::none: break;
    }
    c.propOffset = {};
}

} // namespace

GinjiArt::GinjiArt()
{
    setRole ("Ginjirotchi");
}

void GinjiArt::setRole (const juce::String& name)
{
    if (role == name) return;
    role = name;
    ginji = name.equalsIgnoreCase ("Ginjirotchi");
    figure = -1;
    for (int i=0; i < (int) std::size (figures); ++i)
        if (name.equalsIgnoreCase (figures[i].role)) { figure = i; break; }
    standing = seated = lastPose = lastDesktop = dressed = {};
    working = resting = takeoff = landing = {};
    stride = dash = {};
    if (name.isEmpty() || ! name.containsOnly ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")) return;
    const auto folder = locateCuts (name);
    if (! folder.isDirectory()) return;

    // The shipped species share the same animation ids. Preserve each
    // species' original silhouette, especially the round and long-eared pets.
    const auto cut = [&] (const char* suffix, int offset, bool drummer = false)
    {
        return loadCut (folder.getChildFile (role + suffix), ginji, offset, drummer);
    };
    standing = cut ("_054_28_1.png", 1);
    seated = cut (ginji ? "_004_3_1.png" : "_054_28_1.png", -2, true);
    stride[0] = cut ("_059_30_1.png", 1);
    stride[1] = cut ("_060_30_2.png", 2);
    dash[0] = cut ("_024_12_1.png", -3);
    dash[1] = cut ("_025_12_2.png", -2);
    if (const auto* f = figureAt (figure); f && standing.isValid())
    {
        working = standing.createCopy();
        Canvas body (working);
        freeShoulders (body, f->form);
        clearFilaments (body, f->form);
        if (stride[1].isValid())
        {
            Canvas step (stride[1]);
            passingStep (step, f->form);
        }
        resting = cut ("_004_3_1.png", 0);
        takeoff = dash[1];
        landing = cut ("_005_3_2.png", 0);
    }
}

Image GinjiArt::pilot (PilotPose pose, int outfit, double time)
{
    // Use the resident's own cuts and wardrobe. Its room pose must be
    // exactly as it was when the game closes, even halfway through a jump.
    RoomMotion stance;
    stance.facing = pose == PilotPose::jumpLeft ? -1 : 1;
    switch (pose)
    {
        case PilotPose::jumpLeft:
        case PilotPose::jumpRight: stance.activity = Activity::jump; break;
        case PilotPose::crouch: stance.activity = Activity::crouch; break;
        case PilotPose::stepA:
        case PilotPose::stepB:
            stance.activity = Activity::run;
            stance.phase = pose == PilotPose::stepB ? .75f : .25f;
            break;
        default: break;
    }
    if (pose == PilotPose::seated || pose == PilotPose::cheer)
    {
        const bool happy = pose == PilotPose::cheer;
        return frame ({}, happy ? 4 : 3, happy ? 1 : 0, 0, time, outfit, false, 0);
    }
    const juce::ScopedValueSetter<RoomMotion> local (motion, stance);
    return frame ({}, 5, 0, 0, time, outfit, false, 0);
}

Image GinjiArt::frame (Image original, int room, int action, float /*phase*/, double time,
                       int outfit, bool frozen, float wet)
{
    const auto* f = figureAt (figure);
    if (room == -1)
    {
        if (outfit == 0 || original.getWidth() != 40 || original.getHeight() != 40) return original;
        if (lastDesktop == original && lastOutfit == outfit) return dressed;
        lastDesktop = original;
        lastOutfit = outfit;
        dressed = juce::SoftwareImageType().convert (original).createCopy();
        Canvas c (dressed);
        if (f) CastPose { *f, false, 0 }.headwear (c, outfit, true);
        else c.dress (outfit, ginji);
        return dressed;
    }

    // Only the simulation chooses when a pose changes. Repainting the
    // instrument or receiving another audio buffer must not add extra cels.
    const bool held = room == 0 && frozen;
    const bool release = room == 0 && action == 3 && ! held;
    const auto activity = room == 4 ? Activity::cheer
                        : room == 3 || held ? Activity::idle : motion.activity;
    const int cel = room == 4 ? static_cast<int> (std::fmod (std::max (0., time), 2.))
                  : room == 3 || held ? 0 : (motion.phase >= .5f ? 1 : 0);
    const bool bonus = room == 4 && action > 0;
    const bool trail = wet > 0 && (room == 1 || room == 2);
    const bool newPlay = (room == 5 || (room == 1 && motion.play == Play::traffic))
                      && motion.play != Play::none && motion.live;
    const std::array<int, 24> key { room, outfit, held, release, trail,
                                    motion.netSide, motion.netStep, motion.starY, motion.stars,
                                    motion.drum[0], motion.drum[1], motion.accent[0], motion.accent[1],
                                    static_cast<int> (activity), motion.facing, cel, bonus,
                                    static_cast<int> (motion.play), motion.variant, motion.propFrame, motion.live,
                                    motion.style, motion.zone, motion.cueStep };
    if (lastKey == key && lastPose.isValid()) return lastPose;

    const bool walking = activity == Activity::walk || activity == Activity::run;
    // Walking profiles already include a swinging arm and rear leg. Keep
    // those unmodified on the approach. Turn to the two-handed front cut
    // for balancing so the pose and the planted foot share the same centre.
    const bool approach = newPlay && walking && motion.play != Play::cart
                       && (motion.propFrame == 0 || motion.play == Play::lift
                           || (motion.play == Play::traffic && motion.style == 0));
    const bool profile = walking && (! newPlay || approach);
    const bool airborne = activity == Activity::jump || activity == Activity::fall;
    const bool kit = activity == Activity::drum;
    const bool sitting = activity == Activity::rest || activity == Activity::crouch || kit;
    auto cut = standing;
    if (newPlay && motion.play == Play::cart) cut = ginji ? seated : standing;
    else if (! newPlay && sitting && (ginji || kit)) cut = seated;
    else if (profile && activity == Activity::walk) cut = stride[cel];
    else if (profile && activity == Activity::run) cut = dash[cel];
    const bool reach = room == 0 || activity == Activity::balance || activity == Activity::cheer;
    const bool nativeAir = f && ! newPlay && room != 0 && airborne;
    const bool nativeLand = f && ! newPlay && room != 0 && activity == Activity::land;
    if (f && profile && room == 0 && f->filaments()) cut = working;
    if (f && ! profile)
    {
        if (newPlay || kit || room == 0 || (reach && ! sitting)) cut = working;
        else if (nativeAir) cut = takeoff;
        else if (nativeLand) cut = landing;
        else if (sitting) cut = resting;
    }
    if (cut.isNull()) cut = standing;
    if (cut.isNull()) return original;
    auto result = cut.createCopy();
    {
        Canvas c (result);
        std::optional<CastPose> performer;
        if (f)
        {
            const bool flip = f->profile && (room == 0 ? motion.netSide : motion.facing) > 0;
            performer.emplace (CastPose { *f, flip, 0 });
            if (! profile && (nativeAir ? motion.facing > 0 : flip)) c.faceRight();
            if (kit)
            {
                const int lift = std::max (0, f->eye2.y - 21);
                performer->lift = lift;
                if (lift > 0)
                {
                    for (int y=0; y < 40-lift; ++y)
                        for (int x=0; x < 40; ++x)
                            c.pixels.setPixelColour (x, y, c.pixels.getPixelColour (x,y+lift));
                    c.rect (0,40-lift,40,lift,0);
                }
                if (motion.drum[0] == 2 || motion.drum[1] == 2) performer->blink (c, true);
            }
        }
        auto* actor = performer ? &*performer : nullptr;
        if (newPlay && ! approach)
            playInstrument (c, motion, outfit, ginji, airborne, actor);
        else if (profile)
        {
            if (cut == working ? actor && actor->flip : motion.facing > 0) c.faceRight();
            if (actor)
            {
                if (cut != working) actor->flip = motion.facing > 0 && actor->f.profile;
                actor->headwear (c, outfit, cut != working);
            }
            else c.dress (outfit, ginji);
            if (room == 0) carryNet (c, motion.netSide < 0 ? -1 : 1, cel, ginji, actor);
        }
        else if (sitting)
        {
            if (actor) actor->headwear (c, outfit, ! kit);
            else c.dress (outfit, ginji);
            if (kit) drumKit (c, motion, ginji, actor);
            else if (activity == Activity::rest)
            {
                c.stamp (30, 12 - 3 * cel, { "#######", "#oCCCC#", "####C##", "..#C#..",
                                              ".#C####", "#CCCCo#", "#######" });
                if (cel) c.stamp (26, 14, { "CCC", ".C.", "CCC" });
            }
        }
        else
        {
            const bool stompNow = room == 2 && activity == Activity::land;
            if (ginji)
            {
                if (room == 0 || airborne || stompNow || activity == Activity::balance
                    || activity == Activity::cheer) clearHands (c);
                if (airborne) takeOff (c);
                if (activity == Activity::idle && ! held && cel)
                    for (int x : { 13, 24 }) c.rect (x, 19, 3, 1, black);
            }
            if (actor)
            {
                if (activity == Activity::cheer || held || motion.netStep >= 5)
                    actor->blink (c, true);
                else if (activity == Activity::balance && std::abs (motion.cueStep) == 2)
                    actor->blink (c, false, motion.cueStep / 2);
                else if (activity == Activity::idle && cel) actor->blink (c, false);
                actor->headwear (c, outfit, nativeAir || nativeLand);
            }
            else c.dress (outfit, ginji);
            if (room == 0) catchStars (c, motion, held, release, cel, ginji, actor);
            else if (stompNow && ginji) stomp (c, motion);
            else if (activity == Activity::balance) gripNeedle (c, cel, ginji, motion.cueStep, actor, outfit);
            else if (activity == Activity::cheer) cheer (c, cel, bonus, ginji, actor);
            else if (airborne && ginji && room == 1) needleHop (c);
            else if (airborne && ginji) openArms (c, 17);
        }
        if (actor && cut == working) actor->finishPose (c);
        if (trail)
        {
            c.sparkle (5, 10);
            c.sparkle (34, 7);
        }
    }
    lastPose = result;
    lastKey = key;
    return result;
}
}
