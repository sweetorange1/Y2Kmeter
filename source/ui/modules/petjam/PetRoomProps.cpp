#include "PetRoomMotion.h"
#include "DeskPlay.h"
#include "VuSprint.h"
#include <algorithm>
#include <cmath>

namespace y2k::petjam
{
RoomPlay::Rect RoomPlay::extent() const
{
    if (! visible || ! onStage || ! cue.active) return {};
    const auto p = foot.roundToInt();
    Rect r (p.x - 84 * scale, p.y - 60 * scale, 169 * scale, 121 * scale);
    if (cue.play == Play::traffic && cue.style == 0)
    {
        const auto run = VuSprint::lane (cue, takeoff.x, facing, (float) scale);
        const auto x = juce::roundToInt (takeoff.x) + facing * run.finish * scale;
        return r.getUnion (Rect (x - 19 * scale, p.y - 54 * scale, 39 * scale, 56 * scale))
                .getIntersection (cue.bounds);
    }
    if ((cue.play == Play::towers && cue.style < 10) || (cue.play == Play::rope && cue.style == 0)) return {};
    // The selected row can be many pet heights above the floor. Include
    // its prop's entire path in the local repaint, even on a static card.
    if (cue.anchored && (cue.play == Play::stamp || cue.play == Play::fan
                          || (cue.play == Play::lift && cue.style != 0)))
    {
        const int margin = cue.play == Play::lift ? 40 : 28;
        // A twin fan spans 27 px beyond its 53 px offset. A strong gust
        // can push its owner another 24 px in the opposite direction.
        const int width = cue.play == Play::fan ? 106 : margin;
        r = r.getUnion (Rect (cue.anchor.roundToInt(), p).expanded (width * scale, margin * scale));
        if (cue.play == Play::fan) r = r.withTop (std::min (r.getY(), p.y - 68 * scale));
        if (cue.play == Play::lift && ! cue.detail.isEmpty())
            r = r.getUnion (cue.detail.getSmallestIntegerContainer().expanded (8 * scale, 36 * scale));
        if (cue.play == Play::stamp && (cue.zone == 2 || cue.zone == 3) && ! cue.detail.isEmpty())
            r = r.getUnion (cue.detail.getSmallestIntegerContainer().expanded (20 * scale));
        return r.getIntersection (cue.bounds);
    }
    // Static modules repaint only the possible path for this interaction.
    // Keep this independent of the current cel so a retreat clears its trail.
    int reachX = 10, reachY = 10;
    switch (cue.play)
    {
        case Play::ski: case Play::cart: case Play::orbit: case Play::prism:
            reachX = 82; reachY = 54; break;
        case Play::keys: case Play::mirror: case Play::spring: case Play::beam: case Play::cable:
            reachX = reachY = 44; break;
        case Play::metronome: case Play::record: case Play::tape: case Play::gadget:
            reachX = reachY = 36;
            r = r.withTop (p.y - 68 * scale);
            break;
        case Play::traffic: case Play::towers: reachX = reachY = 24; break;
        default: break;
    }
    if (cue.anchored)
        r = r.getUnion (Rect (cue.anchor.roundToInt(), p).expanded (reachX * scale, reachY * scale));
    return r.getIntersection (cue.bounds);
}

void RoomPlay::paint (juce::Graphics& g, const juce::Image& sprite) const
{
    paintLayer (g, sprite, false);
}

void RoomPlay::paintForeground (juce::Graphics& g) const
{
    if (cue.play != Play::lift || cue.style == 0 || ! visible || ! onStage || ! cue.active) return;
    juce::Graphics::ScopedSaveState scope (g);
    if (g.reduceClipRegion (extent())) paintLayer (g, {}, true);
}

void RoomPlay::paintLayer (juce::Graphics& g, const juce::Image& sprite, bool foreground) const
{
    if (! visible || ! onStage || ! cue.active) return;
    using Ink = juce::uint32;
    constexpr Ink dark = 0xff221529, mint = 0xff5fffe0, pink = 0xffff60ad,
                  sun = 0xffffdf60, white = 0xfffffbfd, blue = 0xff749aff;
    const auto local = [&] (Vec v) { return ((v - foot) / (float) scale).roundToInt(); };
    const auto floor = local (takeoff), target = local (prop);
    const int d = facing, beat = frame == 2 ? 1 : 0;
    g.setOrigin (foot.roundToInt());
    g.addTransform (juce::AffineTransform::scale ((float) scale));
    const auto box = [&] (int x, int y, int w, int h, Ink colour)
    {
        g.setColour (juce::Colour (colour));
        g.fillRect (x, y, w, h);
    };
    const auto line = [&] (int x, int y, int tx, int ty, Ink colour)
    {
        const int dx = tx - x, dy = ty - y, steps = std::max ({1, std::abs (dx), std::abs (dy)});
        g.setColour (juce::Colour (colour));
        if (steps > 120)
        {
            g.drawLine ((float) x, (float) y, (float) tx, (float) ty, 1.f);
            return;
        }
        for (int i = 0; i <= steps; ++i)
            g.fillRect (x + i * dx / steps, y + i * dy / steps, 1, 1);
    };
    const auto wire = [&] (int x, int y, int tx, int ty, Ink colour)
    {
        line (x, y + 1, tx, ty + 1, dark);
        line (x, y, tx, ty, colour);
    };
    const auto glint = [&] (int x, int y, Ink colour)
    {
        box (x - 2, y, 5, 1, colour);
        box (x, y - 2, 1, 5, colour);
        box (x, y, 1, 1, white);
    };
    const auto echo = [&] (int x, int y, bool flip, Ink tint)
    {
        if (! sprite.isValid()) return;
        g.setColour (juce::Colour (tint));
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImageTransformed (sprite, juce::AffineTransform::scale (flip ? -1.f : 1.f, 1.f)
            .translated ((float) (x + (flip ? 20 : -20)), (float) (y - 40)), true);
    };
    const int style = cue.style;
    const auto px = [] (float f) { return juce::roundToInt (f); };
    const auto unit = [] (float f) { return std::clamp (f, 0.f, 1.f); };
    // The foot is never supported by decorative ink. Only the selected
    // sample, a piece of thread or a travelling bead can leave this box.
    const auto bead = [&] (int x, int y, Ink tint)
    {
        box (x - 2, y - 1, 5, 3, dark);
        box (x - 1, y - 2, 3, 5, dark);
        box (x - 1, y - 1, 3, 3, tint);
        box (x - 1, y - 1, 2, 1, white);
    };
    const auto toHand = [&] (float t, int u, int v)
    {
        const auto step = std::floor (unit (t) * 14.f) / 14.f;
        return juce::Point<int> (px (target.x * (1 - step) + u * step), px (target.y * (1 - step) + v * step));
    };
    if (foreground)
    {
        #include "LoudnessFront.h"
        return;
    }
    switch (cue.play)
    {
        #include "DeskProps.h"
        case Play::rope:
            if (style != 0 && cue.anchored)
            {
                #include "ScatterProps.h"
            }
            break;
        case Play::lift:
            #include "LadderProps.h"
            break;
        case Play::traffic:
        {
            #include "VuGymProps.h"
            break;
        }
        case Play::chrome:
        {
            // A far-off droplet comes to the boot. The coating itself is
            // painted onto the signed silhouette in the sprite cache.
            if (cue.anchored && phase < .15f)
            {
                const auto drop = toHand (phase / .15f, 8 * d, -4);
                bead (drop.x, drop.y, blue);
            }
            if (phase < .91f)
            {
                const int span = frame == 1 ? 9 : frame == 7 ? 26 : 17;
                box (-span, -3, span * 2, 3, 0xff393464);
                box (1 - span, -3, span * 2 - 2, 1, 0xff98dbff);
                box (2 - span, -2, 5, 1, white);
            }
            if (frame == 5 || frame == 6)
            {
                const int side = frame == 5 ? 1 : -1;
                wire (16 * side, -33, 21 * side, -36, white);
                wire (18 * side, -29, 24 * side, -30, mint);
            }
            if (frame == 7 || frame == 3)
            {
                const float p = unit ((phase - .68f) * 3.6f);
                for (int k : {-2, -1, 1, 2})
                    bead (k * (10 + px (10 * p)), -3 - px ((22 - std::abs (k) * 4) * 4 * p * (1 - p)), blue);
            }
            break;
        }
        case Play::towers:
            if (style >= 10 && cue.anchored)
            {
                const bool rain = style < 20;
                const auto tint = style % 10 == 5 ? sun : rain ? mint : pink;
                const int hitX = d * (rain ? 10 : 18), hitY = rain ? -36 : -19;
                // Faceted chips break loose from the column. Their bounce
                // starts at the actual canopy or shield contact.
                if (phase < .16f) glint (target.x, target.y, tint);
                for (int i = 0; i < 3; ++i)
                {
                    const float u = (phase - .06f - i * .085f) / .34f;
                    if (u < 0.f || u > 1.82f) continue;
                    const float k = std::floor (unit (u) * 12.f) / 12.f;
                    const float v = std::floor (std::max (0.f, u - 1.f) * 9.f) / 7.f;
                    const int x = target.x + px ((hitX - target.x) * (rain ? k : k * k))
                                + (rain ? (i - 1) * 6 : 0) + px ((rain && i == 0 ? -1 : 1) * d * v * (22 + 6 * i));
                    const int y = target.y + px ((hitY - target.y) * (rain ? k * k : k))
                                + (rain ? 0 : (i - 1) * 4) + px (v * (rain ? 28 : 10) - 62 * v * (1 - v));
                    if (u >= 1 && u < 1.22f)
                    {
                        glint (x - 2, y - 4, sun);
                        glint (x + 3, y + 1, white);
                    }
                    if (! rain) box (x + d * (u < 1 ? 7 : -7) - 1, y, 3, 1, tint);
                    box (x - 2, y - 3, 5, 1, dark);
                    box (x - 3, y - 2, 7, 1, dark);
                    box (x - 4, y - 1, 9, 2, dark);
                    box (x - 2, y - 2, 5, 1, tint);
                    box (x - 3, y - 1, 7, 1, tint);
                    box (x - 2, y - 2, 2, 1, white);
                    box (x - 3, y - 1, 1, 1, white);
                    for (int j = 1; j <= 4; ++j)
                    {
                        const int r = 4 - j;
                        box (x - r, y + j, 2 * r + 1, 1, dark);
                        if (r > 0) box (x - r + 1, y + j, 2 * r - 1, 1, tint);
                        if (r > 1) box (x + r - 1, y + j, 1, 1, blue);
                    }
                }
            }
            break;
        case Play::ski: case Play::cart:
            #include "Visual16Ride.h"
        case Play::scarf:
        {
            const Ink dye = cue.ink && juce::Colour (cue.ink).getBrightness() > .2f ? cue.ink : mint;
            if (cue.zone == 1 || cue.zone == 2)
            {
                // A rolled print of the selected history. In bars mode the
                // same real strip becomes a punched player-piano card.
                const int printed = std::clamp (1 + int (phase * 15), 1, 12);
                const int tx = d * 17, ty = -15;
                if (phase < .32f && cue.anchored)
                {
                    const auto p = toHand (phase / .32f, tx, ty);
                    wire (p.x - 3, p.y, p.x + 3, p.y, white);
                    bead (p.x, p.y, dye);
                }
                const int bx = tx + d * (phase > .82f ? 6 : 0), by = ty + (phase > .82f ? 4 : 0);
                const int len = printed * 3;
                box (std::min (bx, bx + d * len) - 1, by - 8, len + 3, 16, dark);
                box (std::min (bx, bx + d * len), by - 7, len + 1, 14, white);
                for (int i = 0; i < printed; ++i)
                {
                    const int u = bx + d * (2 + 3 * i);
                    const int index = (style & 8) ? 11 - i : i;
                    const auto sample = cue.pattern[(size_t) index];
                    const int up = sample >> 4, down = sample & 15;
                    if (cue.zone == 2)
                    {
                        box (u, by - 6, 1, 1, dark);
                        box (u, by + 5, 1, 1, dark);
                        box (u - 1, by - std::min (4, up), 2, 2, blue);
                        if (down > 1) box (u - 1, by + 1, 2, 2, pink);
                    }
                    else
                    {
                        box (u - 1, by - up, 3, std::max (1, up + down), dark);
                        if (up + down > 2) box (u - 1, by - up + 1, 3, up + down - 2, dye);
                    }
                }
                break;
            }
            if (cue.zone == 3)
            {
                // The needle goes through alternating sides of the actual
                // seam. The stitches stay on its x even if the pet leans.
                const int length = std::min (54, std::max (0, -target.y + 2));
                const int tip = -length + int (unit (phase / .84f) * std::max (0, length - 20));
                for (int i = -length; i < tip; i += 5)
                {
                    const int spread = cue.variant == 2 ? 5 : 3;
                    wire (target.x - spread, i, target.x + spread, i + 3, sun);
                    wire (target.x + spread, i, target.x - spread, i + 3, pink);
                }
                if (phase < .86f)
                {
                    wire (target.x + (beat ? 4 : -4), tip, d * 14, -24, dye);
                    glint (target.x, tip, sun);
                }
                else glint (target.x, -42, pink);
                break;
            }
            // Pluck a live strand, loop it round a second colour, then
            // loose the far end as the final stitch goes onto the scarf.
            const bool braid = (style & 7) == 3 || (style & 7) == 5;
            if (cue.anchored && phase < .78f)
            {
                const auto p = toHand (phase < .42f ? 0.f : (phase - .42f) / .36f, 13 * d, -12);
                const int elbow = (p.x + 13 * d) / 2 + (beat ? -5 : 5);
                const int bend = (p.y - 12) / 2;
                wire (p.x, p.y, elbow, bend, dye);
                wire (elbow, bend, 13 * d, -12, dye);
                if (braid) wire (p.x, p.y, 14 * d, -15, pink);
                glint (p.x, p.y, sun);
            }
            const int stitches = std::min (6, int (phase * 8.f));
            for (int i = 0; i < stitches; ++i)
            {
                const int x = -d * (10 + 5 * i), y = -13 + ((i + beat) & 1) * 3;
                wire (x, y, x - d * 5, -23 - y, dye);
                if (braid) wire (x, -23 - y, x - d * 5, y, pink);
            }
            break;
        }
        #include "ScoreProps.h"
        case Play::spring:
            #include "DynamicsProps.h"
            break;
        case Play::beam: case Play::cable:
            #include "StereoStoryProps.h"
            break;
        default: break;
    }
}
}
