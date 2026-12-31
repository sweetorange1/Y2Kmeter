// The pilot crosses the cabinet, so this little interlude runs in scene
// coordinates. The marble is handed back at the actual shooter's centre.
constexpr Vec servePoint{9+launchHome.x*736.f/1122.f,46+launchHome.y*846.f/1357.f};
constexpr Vec seat{float(OrbitPinball::petX),254.f};
constexpr Vec catchPoint{478,875}, serveStep{621,875};
constexpr float launchAt=.08f, landAt=.88f, caughtAt=1.10f, tossAt=1.61f;

struct PilotTrip
{
    PilotPose pose=PilotPose::seated;
    Vec feet=seat;
    float time=0, step=0;
    bool inCabin=true, incoming=false;
};
Vec hop(Vec a, Vec b, float u, float lift)
{
    return a+(b-a)*u-Vec{0,4.f*lift*u*(1.f-u)};
}
PilotTrip pilotTrip(const Machine& s,bool happy)
{
    PilotTrip p;
    if(!s.delivering() && s.homeIn<=0)
    {
        if(happy) p.pose=PilotPose::cheer;
        return p;
    }
    const float t=p.time=s.deliveryTime-s.lostTime;
    if(s.homeIn>0)
    {
        const float f=1.f-s.homeIn/s.flightHome;
        p.incoming=true;
        p.inCabin=f>.966f;
        p.pose=p.inCabin ? PilotPose::seated : PilotPose::jumpRight;
        p.feet=hop(serveStep,seat,f,245.f);
        p.time=s.deliveryTime+f*s.flightHome;
    }
    else if(t<launchAt)
    {
        p.pose=PilotPose::crouch;
    }
    else
    {
        p.inCabin=false;
        if(t<landAt)
        {
            p.feet=hop(seat,catchPoint,(t-launchAt)/(landAt-launchAt),238.f);
            p.pose=PilotPose::jumpLeft;
        }
        else if(t<caughtAt)
        {
            p.feet=catchPoint;
            p.pose=t<.99f ? PilotPose::crouch : PilotPose::stand;
        }
        else if(t<tossAt)
        {
            const float u=(t-caughtAt)/(tossAt-caughtAt);
            const float stride=4*u;
            p.step=stride-std::floor(stride);
            p.feet=hop(catchPoint,serveStep,u,0);
            p.feet.y-=std::round(5.f*4*p.step*(1-p.step));
            p.pose=int(stride)%2 ? PilotPose::stepB : PilotPose::stepA;
        }
        else
        {
            const float u=(t-tossAt)/(s.deliveryTime-tossAt);
            p.feet=hop(serveStep,serveStep,u,14.f);
            p.pose=u<.72f ? PilotPose::stand : PilotPose::crouch;
        }
    }
    return p;
}

Vec deliveryBall(const PilotTrip& p,float height)
{
    const float t=p.time;
    // The spare rises out of the drain, settles onto the hat, then
    // leaves on a small arc. No extra hands for round or leaf-shaped pets.
    const Vec crown=p.feet-Vec{0,height+11};
    if(t<caughtAt)
    {
        const float u=std::clamp((t-.82f)/(caughtAt-.82f),0.f,1.f);
        return hop({379,911},catchPoint-Vec{0,height+11},u,56.f);
    }
    if(t<tossAt)
    {
        const float u=std::clamp((t-caughtAt)/.12f,0.f,1.f);
        return crown-Vec{0,4*u*(1-u)*6};
    }
    const float u=std::clamp((t-tossAt)/(Machine::deliveryTime-tossAt),0.f,1.f);
    const auto start=serveStep-Vec{0,64};
    return u<.82f ? hop(start,servePoint,u/.82f,31.f)
                  : hop(servePoint,servePoint,(u-.82f)/.18f,3.f);
}

void pilotAccents(Graphics& g,const PilotTrip& p)
{
    if(p.inCabin) return;
    // The fading dust and contact shadow must not tint the sprite.
    Graphics::ScopedSaveState accents(g);
    // Keep the silhouette legible above the dark apron, even at 75% size.
    const auto cross=[&](Vec at,int r,Colour ink)
    {
        const int x=roundToInt(at.x),y=roundToInt(at.y);
        g.setColour(ink);
        g.fillRect(x-r,y-1,2*r+2,2);
        g.fillRect(x-1,y-r,2,2*r+2);
        g.setColour(Colours::white);
        g.fillRect(x-1,y-1,2,2);
    };
    const float t=p.time;
    if(t>=landAt && t<Machine::deliveryTime+.1f)
    {
        const float size=std::clamp(1.f-(875-p.feet.y)/180.f,.35f,1.f);
        oval(g,{p.feet.x,876},27*size,4*size,Colour(0xa6000005));
    }
    if(t>=landAt && t<caughtAt)
    {
        const float u=(t-landAt)/(caughtAt-landAt);
        for(float dir:{-1.f,1.f})
        {
            const auto x=catchPoint.x+dir*(19+25*u);
            const auto y=catchPoint.y-38*u*(1-u);
            g.setColour(ice.withMultipliedAlpha(1.f-u));
            g.fillRect(roundToInt(x),roundToInt(y),6,4);
            g.fillRect(roundToInt(x+dir*7),roundToInt(y-4),3,3);
        }
    }
    if(t>=caughtAt && t<caughtAt+.17f)
        cross(catchPoint+Vec{-19,-73},5,gold);
    if(p.incoming && t<Machine::deliveryTime+.18f)
        cross(servePoint+Vec{-13,-16},5,ice);
    if(t<landAt || p.incoming)
    {
        const float u=p.incoming ? (t-Machine::deliveryTime)/Machine::flightHome
                                 : (t-launchAt)/(landAt-launchAt);
        for(int i=1;i<=3;++i)
        {
            const float f=u-.038f*i;
            if(f<0 || u>.96f) continue;
            Vec point=p.incoming ? hop(serveStep,seat,f,245.f) : hop(seat,catchPoint,f,238.f);
            point.y-=20;
            if((point-p.feet+Vec{0,20}).sq()>34*34)
                cross(point,6-i,i==2 ? violet : ice);
        }
    }
}

void drawDeliveryBall(Graphics& g,const Machine& s,const PilotTrip& p,int height)
{
    if(!s.delivering() || p.time<.82f) return;
    const auto centre=deliveryBall(p,float(height));
    Graphics::ScopedSaveState state(g);
    // Same specular highlights, diameter and spin as the live marble.
    g.addTransform(AffineTransform::scale(736.f/1122.f,846.f/1357.f)
                      .translated(centre.x-launchHome.x*736.f/1122.f,centre.y-launchHome.y*846.f/1357.f));
    Machine spare;
    spare.rollAngle=s.rollAngle-std::max(0.f,Machine::deliveryTime-p.time)*8.f;
    marble(g,spare);
}
