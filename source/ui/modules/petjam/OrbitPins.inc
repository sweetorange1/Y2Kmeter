// The deck artwork contains two raised handles and three bare rollover slots.
// Fill the old footprints even at rest. Only the lever turns on its pivot.
void drawLanePins (Graphics& g,const Machine& s)
{
    struct Pose { Image handle,button; };
    static const auto poses=[]
    {
        std::array<Pose,13> result;
        for (int frame=0;frame<13;++frame)
        {
            const float press=frame/12.f;
            auto& pose=result[(size_t)frame];
            pose.handle=Image(Image::ARGB,26,46,true);
            pose.button=Image(Image::ARGB,14,30,true);
            Graphics h(pose.handle),b(pose.button);
            const auto box=[](Graphics& dst,int x,int y,int w,int height,juce::uint32 ink)
            {
                dst.setColour(Colour(ink));
                dst.fillRect(x,y,w,height);
            };
            // Recessed purple enamel, dark well and the two metal guides.
            // Native coordinates in this small sprite put the axle at (9,39).
            box(h,1,0,17,44,0xff48284f);
            box(h,0,2,19,39,0xff352037);
            box(h,2,2,14,39,0xff1a1023);
            box(h,3,3,2,34,0xff79627c);
            box(h,13,4,2,32,0xff493c51);
            box(h,6,6,5,29,0xff0d0814);
            box(h,5,3,8,2,0xff27172d);
            box(h,1,41,17,3,0xff24172a);
            box(h,3,42,9,2,0xffa290a4);
            // Project the handle towards the table. Scan lines keep the
            // chamfer, sidewall and reflected stripe attached to the face.
            const float pitch=press*1.15f;
            const int dx=2+roundToInt(6*std::sin(pitch));
            const int rise=roundToInt(34*std::cos(pitch));
            const int top=39-rise;
            for (int y=0;y<=rise;++y)
            {
                const int x=9+roundToInt(dx*(1.f-y/float(rise)));
                box(h,x-4,top+y+3,13,2,0xff100b19);
                box(h,x-5,top+y+1,13,1,0xff631010);
                box(h,x-6,top+y,12,1,0xff340814);
                box(h,x-5,top+y,10,1,y>rise-6 ? 0xffa50408 : 0xfffa2014);
                box(h,x-5,top+y,2,1,y>rise-6 ? 0xffc53c32 : 0xffff7461);
                box(h,x+3,top+y,2,1,0xffc50508);
            }
            box(h,4+dx,top-2,11,3,0xff8f0c16);
            box(h,5+dx,top-2,8,2,0xffffaf8c);
            box(h,5+dx,top,4,2,0xffffe9cb);
            box(h,5+roundToInt(6.f*dx/rise),33,7,2,0xffffcdc0);
            box(h,3,38,13,4,0xff312434);
            box(h,5,38,8,3,0xff887884);
            box(h,6,38,4,1,0xfff5e5db);

            // The three upper lane contacts are flush steel rockers.
            // Their 14 x 30 surrounds remain fixed while the tongue sinks.
            box(b,0,0,14,30,0xff25242b);
            box(b,0,1,14,28,0xff595866);
            box(b,1,2,12,25,0xff8e8a8e);
            box(b,2,3,10,22,0xff443e40);
            box(b,3,4,8,21,0xff09090d);
            box(b,1,9,2,15,0xffa09ca1);
            box(b,1,26,9,2,0xffaaa5a0);
            const int y=7+roundToInt(12.f*press);
            box(b,5,y,4,24-y,0xff585458);
            box(b,5,y,2,22-y,0xff858181);
            box(b,4,y-1,6,4,0xff989397);
            box(b,4,y-1,4,2,0xffdad8d1);
            box(b,6,21,2,2,0xff29262a);
        }
        return result;
    }();
    const auto poseAt=[](float life) -> const Pose&
    {
        const float t=1-life;
        const float a=std::clamp((.18f-t)/.18f,0.f,1.f);
        const float b=std::clamp((.83f-t)/.41f,0.f,1.f);
        const float settle=.11f*std::max(0.f,1-std::abs(t-.91f)*13.f);
        return poses[(size_t)roundToInt(12.f*((1-a*a)*b*b+settle))];
    };
    const Point<int> pivots[] {{186,629},{239,639},{292,650}};
    constexpr Vec lights[] {{174,595},{225,605},{279,616}};
    constexpr int greyX[] {511,565,619};
    Graphics::ScopedSaveState save(g);
    g.setOpacity(1.f);
    g.setImageResamplingQuality(Graphics::lowResamplingQuality);
    for (int i=0;i<3;++i)
    {
        g.drawImageAt(poseAt(s.pins[i]).handle,pivots[i].x-9,pivots[i].y-39);
        g.drawImageAt(poseAt(s.gateHit[i]).button,greyX[i],194);
        // In play the live pin lamps are painted next by routeLamps().
        if (s.phase!=State::flying || s.tilted) lamp(g,lights[i],9,gold,true);
    }
}
