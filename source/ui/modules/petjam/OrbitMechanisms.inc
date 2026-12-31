// These sockets and their moving parts are present even at rest. A hit
// changes only the displacement/angle, never the material or layer order.
void movingTargets (Graphics& g, const Machine& s)
{
    const auto quad = [&] (Vec a, Vec b, Vec c, Vec d, Colour paint)
    {
        Path face;
        face.addQuadrilateral (a.x, a.y, b.x, b.y, c.x, c.y, d.x, d.y);
        g.setColour (paint);
        g.fillPath (face);
    };
    const Colour recess (0xff100f19), charcoal (0xff332a31), copper (0xff88552a),
                 brass (0xffd28820), yellow (0xffffde14), lemon (0xfffff577);
    for (int i = 0; i < 6; ++i)
    {
        const Vec loc = targets[i];
        const float slope = i < 3 ? -.46f : .284f;
        const auto slab = [&] (float x1, float y1, float x2, float y2, Colour paint)
        {
            const auto p = [&] (float x, float y) { return loc + Vec{x,y + slope*x}; };
            quad (p(x1,y1),p(x2,y1),p(x2,y2),p(x1,y2),paint);
        };
        // A hit drops a brass slug into its slot. The two guide rods remain
        // exposed until the return spring lifts it back against the upper stop.
        const float t = 1.f-s.targetHit[i];
        const float down = std::min (1.f,t*7.f);
        const float up = std::clamp ((t-.55f)*2.9f,0.f,1.f);
        const float settle = std::max (0.f,1.f-std::abs(t-.923f)*17.f);
        const float y = -10.f + std::round (19.f * (down*down - up*(2.f-up)) + 2.f*settle);
        slab (-13,-13,13,12,recess);
        if (y > -10.f)
        {
            // Only the exposed lengths of the rods are visible. The face
            // drops behind the fixed lip, including its tiny centre rivet.
            slab (-11,-10,11,y,charcoal);
            for (float x : {-8.f,5.f})
            {
                slab (x,-10,x+3,y,Colour(0xff615459));
                slab (x,-10,x+1,y,Colour(0xffa69a86));
            }
        }
        slab (-12,y,12,10,copper);
        slab (-11,y,11,10,yellow);
        slab (-11,y,11,std::min(10.f,y+2.f),lemon);
        if (y < 8.f) slab (-11,y+2,-9,10,brass);
        if (y < 3.f)
        {
            slab (-2,y+7,2,std::min(10.f,y+11.f),brass);
            slab (-1,y+7,2,y+8,lemon);
        }
        slab (-12,10,12,12,charcoal);
    }

    {
        // A striped paddle revolves on a vertical axle. Its reverse is red,
        // with a thin brass edge visible during the two edge-on passes.
        const auto at = [] (float x, float y) {
            return spinnerRail.a + (spinnerRail.b-spinnerRail.a)*(y/99.f) + Vec{x,0};
        };
        const auto stripe = [&] (float x1, float y1, float x2, float y2, Colour paint)
        {
            quad (at(x1,y1),at(x2,y1),at(x2,y2),at(x1,y2),paint);
        };
        const auto vane=s.vaneFace();
        const float projection=vane.projection, r=vane.radius, offset=vane.offset;
        stripe (-9,-3,9,101,recess);
        stripe (-2,-2,2,101,Colour(0xff9e9285));
        stripe (-r+offset,2,r+offset,99,projection>0.f ? yellow : Colour(0xffc93223));
        stripe (-r+offset,2,2-r+offset,99,offset>0.f ? brass : lemon);
        stripe (r-2+offset,2,r+offset,99,copper);
        for (float y : {23.f,54.f,84.f})
        {
            const float skew = 9.f*projection;
            quad (at(offset-r,y+skew),at(offset+r,y-skew),
                  at(offset+r,y-skew+5),at(offset-r,y+skew+5),charcoal);
        }
        for (float y : {1.f,99.f}) disc (g,at(0,y),3,Colour(0xffd7cfbc));
    }

    {
        // Continue the guide under the entire sweep of the silver return
        // gate. Keep its red mounting foot and the yellow band outside.
        quad ({873,792},{943,763},{948,793},{884,819},Colour(0xff0a0d26));
        stroke (g,{{879,790},{881,805}},7,Colour(0xff17111d));
        stroke (g,{{879,790},{881,805}},3,Colour(0xffaa1311));
        // The red divider has an opening between the two jambs, even
        // when the blade is shut. Remove the baked divider behind it.
        quad (gateTop+Vec{-22,2},gateTop+Vec{8,-2},gateBottom+Vec{8,0},
              gateBottom+Vec{-21,0},Colour(0xff0a0d26));
        // Bevel the two cut ends into the brass channel, leaving the
        // dark lane continuous through it. The bolts sit on the jambs.
        for(const auto p:{gateTop,gateBottom})
        {
            const float sign=p.y==gateTop.y ? -1.f:1.f;
            const Vec shoe=p+Vec{-16,6}, tip=p+Vec{8,-4};
            const Vec stem{sign*1.5f,sign*13};
            quad(shoe,tip,tip+stem,shoe+stem,Colour(0xff341e1d));
            stroke(g,{shoe+stem,shoe},7,Colour(0xff170813));
            stroke(g,{shoe+stem,shoe},3,Colour(0xffb81c13));
            stroke(g,{tip+stem,tip},6,Colour(0xff603728));
            stroke(g,{shoe,tip},6,Colour(0xff1b1213));
            stroke(g,{shoe,tip},3,Colour(0xff9d4230));
            disc(g,p,4,Colour(0xffa59794));
            disc(g,p,2,Colour(0xff4d4146));
        }
        quad({947,749},{959,747},{967,806},{955,807},Colour(0xff412226));
        quad({947,749},{955,747},{960,766},{950,773},Colour(0xff945237));
        quad({954,789},{965,785},{967,806},{955,805},Colour(0xff965535));
        stroke(g,{{947,750},{930,765}},3,Colour(0xff312439));
        stroke(g,{{956,804},{936,802}},3,Colour(0xff312439));
        stroke(g,{{945,776},{965,768}},16,Colour(0xff171319));
        stroke(g,{{945,776},{965,768}},12,Colour(0xff675300));
        const auto face=s.gateFace();
        const Vec pivot = face.a;
        const Vec along=unit(face.b-face.a), across {-along.y,along.x};
        const auto arm = [&] (float from, float to, float side, float width, Colour paint, float depth=0.f)
        {
            const Vec start = pivot + across*side + Vec{0,depth};
            stroke (g,{start+along*from,start+along*to},width,paint);
        };
        arm (0,65,2,23,Colour(0x8e000006),9);
        arm (0,66,0,21,Colour(0xff292332),3);
        disc(g,face.b+Vec{0,2},10,Colour(0xff292332));
        disc(g,face.b,8.5f,Colour(0xff87848b));
        arm (0,66,0,18,Colour(0xff87848b));
        arm (0,66,6,4,Colour(0xff585360));
        arm (0,65,-6,4,Colour(0xffd4d2d9));
        arm (9,59,-2,5,Colour(0xffaba9af));
        disc(g,face.b,3.5f,Colour(0xff55505d));
        disc(g,face.b-Vec{1,1},1.8f,Colour(0xffc7c1bd));
        const float glint = 14.f+35.f*s.gateLift;
        arm (glint,glint+12,-5,5,Colour(0xfffffdf4));
        disc (g,pivot,11,Colour(0xffafa9af));
        disc (g,pivot,6,Colour(0xff57515d));
        stroke (g,{pivot-along*4,pivot+along*4},2,Colour(0xff191522));
    }
}
