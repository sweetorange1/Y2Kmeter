    // Contact faces are in deck coordinates, shared by paint, live play
    // and the F6 probe. Only the projecting part of each mechanism moves.
    static constexpr float gateWidth=10.f;
    Rail gateFace() const
    {
        if (gateLift<=0) return silverGate;
        const float a=-1.14f*gateLift;
        const Vec v=silverGate.b-silverGate.a;
        return {silverGate.a,silverGate.a+Vec{v.x*std::cos(a)-v.y*std::sin(a),
                                              v.y*std::cos(a)+v.x*std::sin(a)}};
    }
    struct VanePose { Rail axis; float radius,offset,projection; };
    VanePose vaneFace() const
    {
        const float a=spinner>0 ? 25.1327412f*(1.f-spinner*spinner):0.f;
        const float k=std::cos(a);
        const Vec dx{std::round(2.f*std::sin(a)),0};
        return {{spinnerRail.a+dx,spinnerRail.b+dx},
                std::round(2.f+5.f*std::abs(k)),dx.x,k};
    }
    Vec slingMid(int side) const
    {
        const float t=slingHit[side];
        return (sling[side].a+sling[side].b)*.5f+
            Vec{side?-1.f:1.f,-.34f}*(std::sin((1-t)*10.f)*15*t);
    }
    Vec slingContact(int side,Vec p) const
    {
        const Vec m=slingMid(side);
        const Vec a=closest(p,{sling[side].a,m}),b=closest(p,{m,sling[side].b});
        return (a-p).sq()<(b-p).sq()?a:b;
    }
    bool insideSling(int side,Vec p) const
    {
        const Vec back=side?Vec{837,1032}:Vec{304,1034};
        const Vec ring[]{sling[side].a,slingMid(side),sling[side].b,back};
        bool inside=false;
        for(int i=0;i<4;++i)
        {
            const Vec a=ring[i],b=ring[(i+1)%4];
            if((a.y>p.y)!=(b.y>p.y) && p.x<a.x+(p.y-a.y)*(b.x-a.x)/(b.y-a.y))
                inside=!inside;
        }
        return inside;
    }
