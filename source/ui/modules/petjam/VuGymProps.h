// VU gym, room layer. The VU end mark is latched by RoomPlay. Sound
// selects the load, never the per-sample position of the athlete.
const int load = level > .78f ? 2 : level > .42f ? 1 : 0;
const float sec = phase * 5.f;
const Ink accent = load == 2 ? pink : load == 1 ? sun : mint;
if (style != 0 && cue.anchored && frame == 2) glint (target.x, target.y, accent);
switch (style)
{
    case 0:
    {
        const auto run = VuSprint::lane (cue, takeoff.x, d, (float) scale);
        const int mark = floor.x + d * run.finish;
        const int high = std::min (47, (cue.bounds.getHeight() / scale) - 4);
        const bool crossed = d * mark <= 0;
        // A tall, planted race flag. Keep its cloth above the head and
        // trailing away from the runner after the finish.
        if (high >= 36)
        {
            box (mark-1,-high,3,high,dark);
            box (mark,2-high,1,high-3,sun);
            box (mark-4,-3,9,3,dark);
            box (mark-3,-2,7,1,accent);
            const int x = mark + (d > 0 ? -15 : 1);
            box (x-1,1-high,17,11,dark);
            for (int i = 0; i < 5; ++i)
                for (int j = 0; j < 3; ++j)
                    box (x+3*i,2-high+3*j,3,3,(i+j)&1 ? (crossed ? sun : white) : dark);
            box (mark-2,-high-2,5,3,dark);
            box (mark-1,-high-2,3,2,pink);
        }
        for (int i = -2; i <= 2; ++i)
            box (mark+2*i,-2,2,2,(i&1) ? dark : white);
        if (frame == 2)
        {
            const int gust = (int (phase * 32) % 3);
            for (int k = 0; k < 3; ++k)
            {
                const int u = -d*(15+2*k);
                wire (u,-5-k*4,u-d*(3+gust+load),-5-k*4,k == 1 ? mint : white);
            }
            if (! crossed && mark*d > 29)
                for (int i = 0; i < 2 && 27+i*10 < d*mark; ++i)
                    box (d * (23 + i*10), -2, 4, 1, blue);
        }
        if (crossed)
        {
            glint (d*13,-32,sun);
            glint (-d*14,-39,mint);
            if (high >= 36) glint (mark,-high+2,pink);
        }
        break;
    }
    case 1:
    {
        // Lift a stack of LED plates. The first plate drops into the
        // kettlebell, then the two lifts each light one notch at the bar.
        const int u = d > 0 ? 13 : -14;
        if (cue.anchored)
        {
            if (sec < 1.f)
            {
                const auto p = toHand (sec, u, -5);
                box (p.x-4,p.y-2,9,4,dark);
                box (p.x-3,p.y-1,7,2,accent);
            }
            for (int i = 0; i < (sec < 1.f ? 0 : sec < 3.f ? 1 : 2); ++i)
            {
                box (target.x-6*i-4, target.y-4, 5,4,dark);
                box (target.x-6*i-3, target.y-3, 3,2,accent);
            }
        }
        if (frame == 2)
            for (int i = 0; i < 3; ++i)
                wire (u + d*(6+i*2), -9-i, u + d*(6+i*2), -15-i*2, i == 0 ? sun : mint);
        break;
    }
    case 2:
    {
        // The ladder becomes a vertical-jump test. The marks sit beside
        // the athlete and stay fixed on the ground during both jumps.
        const int u = 23*d, h = floor.y;
        box (u-1,h-25,3,25,dark);
        box (u,h-24,1,24,white);
        for (int i = 0; i < 3; ++i)
        {
            const int y = h-12-5*i;
            const int x0 = d == 1 ? u-7 : u;
            box (x0,y-1,8,3,dark);
            box (x0+1,y,6,1,i <= load ? accent : blue);
        }
        if (frame == 2)
        {
            glint (u-d*7,h-12-5*load,sun);
            for (int side : {-1,1})
                wire (side*12,h-1,side*15,h-4,mint);
        }
        break;
    }
    case 3:
        // Opposed cable stacks, one for each half of the mirror. The
        // weights rise when the grips are pulled together at the chest.
        for (int side : {-1,1})
        {
            const auto ink = side > 0 ? pink : mint;
            const int tower = side*27;
            const int rise = frame == 2 ? 8 + load*2 : frame == 4 ? 3 : 0;
            box (tower-2,-29,5,29,dark);
            box (tower-1,-28,3,27,blue);
            box (tower,-28,1,27,white);
            box (tower-6,-3,13,3,dark);
            box (tower-5,-2,11,1,ink);
            wire (tower,-10,side > 0 ? 19 : -20,-10,ink);
            bead (tower,-10,sun);
            for (int i = 0; i <= load; ++i)
            {
                const int y = -6 - rise - 3*i;
                box (tower-4,y,9,3,dark);
                box (tower-3,y+1,7,1,ink);
            }
        }
        break;
    case 4:
    {
        // One revolution per two-beat skip, with the lowest point
        // passing under the feet at the apex of the jump.
        const float time = std::floor (sec*8.f) / 8.f;
        const float turn = frame == 3 ? -1.f : std::sin (juce::MathConstants<float>::pi * time);
        const int farY = turn >= 0.f ? -10 - px (35*turn) : -10 + px ((9 + floor.y)*-turn);
        int prevX = -18, prevY = -10;
        for (int i = 1; i <= 16; ++i)
        {
            const float k = i/16.f;
            const int x0 = px (-.5f - 17.5f * std::cos (juce::MathConstants<float>::pi * k));
            const int y0 = px (-10.f + (farY+10) * std::sin (juce::MathConstants<float>::pi * k));
            wire (prevX,prevY,x0,y0,mint);
            prevX = x0;
            prevY = y0;
        }
        if (frame == 2 && floor.y >= 3)
            for (int side : {-1,1}) glint (side*11,floor.y-4,accent);
        break;
    }
    default: break;
}
