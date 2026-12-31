#if defined(Y2K_PETJAM_INTEGRATED)
#include "OrbitPinball.h"
#include "GinjiArt.h"
#include "OrbitCabinet.h"
#include "../../PinkXPStyle.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace y2k::petjam
{
namespace
{
struct Vec
{
    float x, y;
    Vec operator+ (Vec b) const { return { x + b.x, y + b.y }; }
    Vec operator- (Vec b) const { return { x - b.x, y - b.y }; }
    Vec operator* (float f) const { return { x * f, y * f }; }
    float dot (Vec b) const { return x * b.x + y * b.y; }
    float sq() const { return dot (*this); }
};
struct Rail { Vec a, b; };

// All contacts are in the native 1122 x 1357 image space. The renderer uses
// this same space for bats, the shooter, lamps, and the elevated tracks.
constexpr float stepTime = 1.f/300.f, flightStep = .72f * stepTime;
constexpr float ballR = 17.f, centreX = 564.f;
constexpr Vec launchHome {1026,1193}, armPivot {394,1225};
constexpr float weakPull=.12f;
constexpr float armLength = 133.f, restAngle = .665f, sweepAngle = -1.035f;
constexpr Vec gates[] {{519,179},{572,170},{626,179}};
constexpr Vec gateTop{939,751}, gateBottom{947,808};
constexpr Vec bumpers[] {{316,138},{511,313},{635,286},{572,400},{157,692},{263,719},{190,765}};
constexpr Rail rails[] {
    // Outer enclosure, including the two outlanes and the return slopes.
    {{66,1217},{150,821}},{{150,821},{201,464}},{{201,464},{204,330}},
    {{204,330},{234,238}},{{234,238},{277,184}},
    {{763,356},{728,430}},{{728,430},{741,443}},{{741,443},{811,413}},
    {{811,413},{798,557}},{{798,557},{808,678}},{{808,678},{869,703}},
    {{869,703},{881,805}},{gateTop,{935,694}},{{935,694},{869,703}},
    // Back walls of the two slingshots. Their active faces are separate.
    {{323,898},{304,1034}},{{304,1034},{389,1080}},{{815,900},{837,1032}},{{837,1032},{747,1083}}
};
constexpr Rail sling[] {{{323,898},{389,1080}},{{815,900},{747,1083}}};
// Rails above the table constrain the marble along a centreline. Keep the
// entry position and speed continuous; only the exits return to free flight.
constexpr Vec shooter[] {{1026,1193},{994,966},{970,777},{951,660},{916,416},{897,330},
                         {865,257},{816,196},{754,146},{696,116},{654,110},{629,133}};
constexpr Vec bridge[] {{450,595},{425,547},{399,508},{362,480},{310,459},{267,450},
                        {220,453},{187,474},{175,512},{180,554},{193,582},{213,600}};
// An entrance is a directed line across a painted lip. Neither crossing
// a guide from below its deck nor touching a side wall changes the layer.
struct Mouth
{
    Vec centre, inward;
    float halfWidth;
    bool crosses (Vec a,Vec b) const
    {
        const float d=(a-centre).dot(inward),step=(b-a).dot(inward);
        if (d>0 || step<=.001f || d+step<0 || step*step<(b-a).sq()*.20f) return false;
        const Vec at=a+(b-a)*(-d/step);
        return (at-centre).sq()<=halfWidth*halfWidth;
    }
    bool atLip (Vec p) const
    {
        const Vec delta=p-centre;
        const float depth=delta.dot(inward);
        return std::abs(depth)<24 && delta.sq()-depth*depth<=halfWidth*halfWidth;
    }
};
constexpr Mouth purpleLip {{451,604},{-.45f,-.893f},43};
constexpr Mouth tubeLip {{779,464},{.545f,-.838f},33};
constexpr Vec conduit[] {{802,430},{819,388},{829,346},{831,312},{822,277},{799,242},{767,213},{727,190}};
constexpr float chargeSeconds=1.15f;
constexpr auto outward=[]{
    std::array<Vec,std::size(conduit)> r{};
    for(size_t i=0;i<r.size()-1;++i) r[i]=conduit[r.size()-2-i];
    r.back()=tubeLip.centre;
    return r;
}();

constexpr Vec exits[] {{205,853},{205,925}};
enum class Track { free, launch, violet, upper, pocket, intake, chargingTube, discharge,
                   refuel, returnFuel, warp, escape };
enum class State { ready, flying, lost, done };
enum class Call { none, precision, orbitBonus, online, mission, relay, warning, tilt };
Vec closest (Vec p, Rail r)
{
    const auto span = r.b - r.a;
    return r.a + span * std::clamp ((p-r.a).dot(span) / span.sq(), 0.f, 1.f);
}
float length (Vec a) { return std::sqrt (a.sq()); }
Vec unit (Vec v) { return v * (1.f / std::max (length(v), .0001f)); }
// One set of switches serves both the game and the manual ball probe.
constexpr Vec targets[] {{432,246},{460,232},{488,220},{520,443},{551,452},{584,462}};
constexpr Vec sink {344,285}, hub {566,852};
constexpr Rail spinnerRail {{795,583},{803,682}}, silverGate {{881,805},{942,779}};
constexpr Vec topPegs[] {{187,612},{240,622},{293,633}};
constexpr float sinkRadius=24;
constexpr Rail laneSlots[] {{gates[0],{518,209}},{gates[1],{572,209}},{gates[2],{626,209}}};
bool onSwitch(Vec p,int i)
{
    return (p-gates[i]).sq()<=24*24 || (p-closest(p,laneSlots[i])).sq()<=ballR*ballR;
}
enum class Device { none, tower, bank, paddle, flap, rotor, inlet, rubber, bridgeDeck,
                    switches, flag, transfer, tunnel, launchLane, roll, bat, pocket, sideBank,
                    fuel, warp, escape };
template<size_t N> bool inLane (Vec p, const Vec (&nodes)[N],float width)
{
    for (size_t i=1;i<N;++i)
        if ((closest(p,{nodes[i-1],nodes[i]})-p).sq()<=width*width) return true;
    return false;
}
// The three red, spring-loaded targets share a continuous backing rail.
// Integrating one capsule instead of three overlapping end caps keeps the
// seams flat. Distances along the rail choose which switch gets pressed.
constexpr Rail bank {{321,680},{309,782}};
constexpr float bankRadius=7.f;
constexpr Vec bankLamps[] {{345,709},{343,742},{340,776}};
constexpr Rail apronEnds[] {
    // The bridge remains open underneath. At the edge of the violet pit
    // a continuous skirt closes the blind area behind both return lanes.
    {{186,503},{220,523}},{{220,523},{263,561}},{{263,561},{308,593}},
    {{308,593},{314,648}},{{314,648},bank.a}, {bank.b,{301,802}},
    {{301,802},{253,841}},{{253,841},{195,843}},{{195,843},{150,818}}
};
int bankSlot (Vec contact)
{
    const auto span=bank.b-bank.a;
    return std::clamp(int(3*(contact-bank.a).dot(span)/span.sq()),0,2);
}
Vec bankNormal()
{
    const auto edge=bank.b-bank.a;
    return unit({edge.y,-edge.x});
}
struct Reactions
{
    float bankHit[3] {};
    int lastPlate=-1;
    float cap[7] {}, targetHit[6] {}, slingHit[2] {}, pins[3] {}, gateHit[3] {};
    float spinner=0, gateLift=0, gateTimer=0, rotor=0, ringAngle=0, sinkTime=0;
    float transit=0, rollAngle=0, recent=0, shutter=0;
    float arrows=0;
    bool practice=false, pinned=false;
#include "OrbitContactGeometry.inc"
    Device device=Device::none;
    void note (Device id)
    {
        if (!practice) return;
        recent=1.6f;
        device=id;
    }
    void decay()
    {
        const auto fade=[](float& value,float duration){value=std::max(0.f,value-stepTime/duration);};
        for (auto& t:bankHit) fade(t,.38f);
        for (auto& t:cap) fade(t,.39f);
        for (auto& t:targetHit) fade(t,.85f);
        for (auto& t:slingHit) fade(t,.31f);
        for (auto& t:pins) fade(t,.48f);
        for (auto& t:gateHit) fade(t,.42f);
        fade(spinner,1.25f);fade(gateTimer,.48f);
        gateLift=std::clamp(gateLift+stepTime*(gateTimer>.63f ? 11.f : -5.f),0.f,1.f);
        fade(arrows,.69f);fade(shutter,.83f);fade(transit,.76f);
        fade(rotor,1.45f);fade(recent,1.f);
        if (rotor>0)
        {
            ringAngle=std::fmod(ringAngle+stepTime*(1.8f+14.f*rotor*rotor),6.2831853f);
        }
    }
    void hitCap (int i)
    {
        cap[i]=1;
        note(i<4 ? Device::tower : Device::pocket);
    }
    void twang (int i) { slingHit[i]=1; note(Device::rubber); }
    // Crossing the boundary starts an animation once, even if a pointer
    // event spans multiple switches or the marble stays on the contact.
    void contacts (Vec from, Vec p, bool direct, bool manual, Track layer)
    {
        const auto enters=[&](Vec centre,float radius){
            return (p-centre).sq()<=radius*radius && (direct || (from-centre).sq()>radius*radius);
        };
        if (layer==Track::upper)
        {
            for(int i=0;i<3;++i)
                if(enters(topPegs[i],26)){ pins[i]=1; note(Device::flag); }
            return;
        }
        if (layer==Track::pocket)
        {
            if (enters({205,924},37)) {transit=1;note(Device::tunnel);}
            return;
        }
        if (layer!=Track::free) return;
        if (manual)
        {
            for(int i=0;i<4;++i)
                if(enters(bumpers[i],53.f))hitCap(i);
            if (enters(sink,sinkRadius)) {shutter=1;note(Device::inlet);}
        }
        for(int i=0;i<3;++i)
        {
            if(onSwitch(p,i) && (direct || !onSwitch(from,i))){ gateHit[i]=1; note(Device::switches); }
        }
        if (enters(hub,91)) {rotor=1;note(Device::rotor);}
    }
};

struct Machine : Reactions
{
    State phase = State::ready;
    Track track = Track::free;
    Vec ball = launchHome, velocity {}, shake {};
    float arms[2] {}, glow[9] {}, power = 0, age = 0, idle = 0, lostTime = 0;
    float saver = 0, heat = 0, tiltTime = 0, messageTime = 0, missionTime = 0;
    float speed = 0, charge = 0, awardTime = 0, trackLock = 0, stallAge = 0;
    Vec anchor {};
    int score = 0, balls = 3, mask = 0, factor = 1, lastAward = 0, segment = 0;
    int steps = 0, inside = 0, transfers = 0, target = 1;
    bool charging = false, onField = false, saved = false, canSave = true;
    bool autoServe = false, tilted = false, firstGate = false;
    // Only the hand-off delays the next launch. The return to the cockpit
    // overlaps ordinary play. Both clocks belong to the saved simulation.
    static constexpr float deliveryTime=1.88f, flightHome=.62f, drainWait=.82f;
    float homeIn=0;
    bool delivering() const { return phase==State::lost && !saved && balls>0; }
    bool canHoldServe() const { return delivering() && lostTime<=.4f; }
    Call message = Call::none;
#include "OrbitRoutes.inc"
#define ORBIT_UPPER_STATE
#include "OrbitUpper.inc"
#undef ORBIT_UPPER_STATE
#define ORBIT_LOWER_STATE
#include "OrbitLower.inc"
#undef ORBIT_LOWER_STATE
    Rail arm (int side) const
    {
        const float a = restAngle + sweepAngle * arms[side];
        const Vec p = side ? Vec{2*centreX-armPivot.x,armPivot.y} : armPivot;
        return {p, p + Vec {side ? -std::cos(a) : std::cos(a), std::sin(a)} * armLength};
    }
    void announce (Call event, float seconds = 1.3f) { message = event; messageTime = seconds; }
    void points (int value)
    {
        if (tilted) return;
        lastAward = value * factor;
        score = std::min (9999999, score+lastAward);
        awardTime = .55f;
    }
    void rotateLamps (int direction)
    {
        if (tilted || phase != State::flying) return;
        mask = direction < 0 ? (mask>>1) | ((mask&1)<<2) : ((mask<<1)&7) | (mask>>2);
        pinBits = direction < 0 ? (pinBits>>1) | ((pinBits&1)<<2) : ((pinBits<<1)&7) | (pinBits>>2);
    }
    void light (int i)
    {
        if (tilted || (mask & (1<<i))) return;
        mask |= 1<<i;
        points (250);
        if (mask != 7) return;
        mask = 0;
        factor = std::min (5,factor+1);
        points (500);
        if (!flightTask) missionTime = 14;
        announce (Call::online);
    }
    void nudge (int dir)
    {
        if (phase != State::flying || track != Track::free || kickSide>=0 || outlet>=0 || tilted) return;
        heat += .42f;
        if (heat > 1.f)
        {
            tilted = true;
            flightTask=selectedTask=0;
            missionTime = saver = 0;
            announce (Call::tilt,6);
            return;
        }
        if (heat > .58f) announce (Call::warning);
        velocity = velocity + Vec{230.f*dir,dir ? -68.f : -266.f};
        shake = {4.f * dir,dir ? -1.5f : -4.f};
    }
    void route (Track id,float v)
    {
        track = id;
        segment = 0;
        speed = v;
    }
    float tunnelWait=0;
    bool inTunnel() const
    {
        return track==Track::intake || track==Track::chargingTube || track==Track::discharge;
    }
    bool enter (Vec from,Vec to,Vec v,bool drop=false)
    {
        if (track!=Track::free || tilted || trackLock>0) return false;
        const auto accepts=[&](const Mouth& mouth)
        {
            if (drop) return mouth.atLip(to) && (v.sq()<10000 || v.dot(mouth.inward)>100.f);
            return mouth.crosses(from,to) && (pinned || v.dot(mouth.inward)>210.f);
        };
        const bool ramp=accepts(purpleLip);
        if (!ramp && enterRoute(to,v,drop,accepts)) return true;
        const bool whitePlate=drop && (to-Vec{804,440}).sq()<25*25 && v.dot(tubeLip.inward)>-100;
        if (!ramp && !accepts(tubeLip) && !whitePlate) return false;
        pinned=false;
        ball=to;
        velocity=v;
        idle=stallAge=0;
        if (ramp)
        {
            arrows=1;
            pocketAge=0;
            route(Track::violet,std::clamp(length(v),850.f,1600.f));
            segment=1;
            points(325);
            announce(Call::relay);
            acceptTask();
            note(Device::bridgeDeck);
        }
        else
        {
            route(Track::intake,1050);
            note(Device::transfer);
        }
        return true;
    }
    // The upper lane bends around the bumpers, stores the marble, then
    // sends it back through the very same mouth. No lower switches inside.
    void tunnelStep()
    {
        if (track==Track::intake)
        {
            if (!travel(conduit)) return;
            velocity={};
            track=Track::chargingTube;
            tunnelWait=chargeSeconds;
            return;
        }
        if (track==Track::chargingTube)
        {
            tunnelWait=std::max(0.f,tunnelWait-stepTime);
            if (tunnelWait<=0) route(Track::discharge,1860);
            return;
        }
        if (travel(outward))
        {
            velocity=tubeLip.inward*(-1610);
            completeTunnel();
            points(325);
            announce(Call::orbitBonus);
            note(Device::transfer);
        }
    }
    void pressPlate (int index)
    {
        if (tilted || bankHit[index]>0) return;
        lastPlate=index;
        bankHit[index]=1.f;
        registerTarget(15+index);
        note(Device::sideBank);
    }
    void reboundBank()
    {
        for (const auto& r:apronEnds) wall(r);
        const auto contact=closest(ball,bank);
        const int slot=bankSlot(contact);
        const bool face=(ball-contact).dot(bankNormal())>0;
        const bool active=face && !tilted && bankHit[slot]<=0;
        if (bounce(contact,bankRadius,.81f,active ? 288.f : 0.f) && face)
            pressPlate(slot);
    }
    // A mouse can cross the entire obstacle in one event. Sweep in short
    // steps and project the ball, not the pointer, onto the contact plane.
    bool blockDrag (Vec& p,Vec previous,bool direct)
    {
        const auto n=bankNormal();
        const auto contact=closest(p,bank);
        const auto d=p-contact;
        const float limit=bankRadius+ballR;
        if (d.sq()>=limit*limit) return false;
        const bool front=direct ? d.dot(n)>=-bankRadius-2.f : (previous-contact).dot(n)>=0;
        const auto dir=direct && front ? n : length(d)>.01f ? unit(d) : (front ? n : n*-1.f);
        p=contact+dir*(limit+.05f);
        if (front) pressPlate(bankSlot(contact));
        return true;
    }
    Vec plungerHead() const
    {
        // The spring is in contact until the marble clears the resting head.
        if ((phase==State::ready || (phase==State::flying &&
            (track==Track::launch || track==Track::escape))) && ball.y>launchHome.y)
            return ball+Vec{0,ballR};
        return launchHome+Vec{0,ballR};
    }
    // In F6 the cursor can stay still while a mechanism moves into the
    // marble. Keep contact without awarding a second hit or firing a bat.
    void followMovingSurface(const float* delta)
    {
        const auto separate=[&](Vec c,float radius,float impulse,MovingFace kind)
        {
            const Vec d=ball-c;
            const float limit=ballR+radius;
            if(d.sq()>=limit*limit) return;
            pressNormal=d.sq()<.001f ? Vec{0,-1}:unit(d);
            pressKick=impulse;
            touched=kind;
            ball=anchor=c+pressNormal*(limit+.04f);
        };
        for(int i=0;i<2;++i)
        {
            if(delta[i]!=0)
            {
                const auto bat=arm(i);
                const Vec c=closest(ball,bat);
                separate(c,21.f-9.f*length(c-bat.a)/armLength,0,MovingFace::bat);
            }
            if(slingHit[i]>0) separate(slingContact(i,ball),5,590,MovingFace::rubber);
        }
        if(ball.x>842 && ball.y>700 && ball.y<850)
            separate(closest(ball,gateFace()),gateWidth,0,MovingFace::gate);
        if(ball.x>750 && ball.x<842 && ball.y>550 && ball.y<710)
        {
            const auto vane=vaneFace();
            const auto c=closest(ball,vane.axis);
            separate(c,vane.radius,ball.x<c.x ? 130.f:0.f,MovingFace::vane);
        }
    }
    void practicePlace (Vec p,bool sweep)
    {
        if (!practice) return;
        const Vec start = sweep ? ball : p;
        pressNormal={};
        touched=MovingFace::none;
        const int count = std::clamp(int(length(p-start)/7.f)+1,1,256);
        if (!sweep)
        {
            track=Track::free;
            if(kickSide>=0) kickTime[kickSide]=0;
            outlet=kickSide=-1;
            sinkTime=tunnelWait=pocketAge=0;
        }
        Vec previous=start;
        for (int j=1;j<=count;++j)
        {
            Vec here=start+(p-start)*(float(j)/float(count));
            if(here.y>launchHome.y && std::abs(here.x-launchHome.x-.13f*(here.y-launchHome.y))<23.f)
            {
                p=launchHome;
                note(Device::launchLane);
                break;
            }
            if (sweep && enter(previous,here,{})) return;
            if (upperDrag(here,previous,!sweep)) {p=here;break;}
            if (blockDrag(here,previous,!sweep)) {p=here;break;}
            if (lowerDrag(here,previous,!sweep)) {p=here;break;}
            if (solidDrag(here,previous,!sweep)) {p=here;break;}
            contacts(previous,here,!sweep,true,Track::free);
            previous=here;
        }
        track=Track::free;
        phase=State::flying;
        onField=pinned=true;
        charging=autoServe=tilted=firstGate=false;
        heat=tiltTime=idle=stallAge=trackLock=0;
        inside=0;
        velocity={};
        ball=anchor=p;
    }
    void practiceFire (Vec v)
    {
        if (!practice || !pinned) return;
        pinned=false;
        velocity=length(v)>2400 ? unit(v)*2400.f : v;
        // Drop into the nearest part of a guide, never snap back to its start.
        const auto join=[&](const auto& path,Track kind,float minimum)
        {
            route(kind,std::max(length(velocity),minimum));
            float best=1.e9f;
            for(int i=1;i<int(std::size(path));++i)
            {
                const auto nearPoint=closest(ball,{path[i-1],path[i]});
                if ((nearPoint-ball).sq() < best)
                {
                    best=(nearPoint-ball).sq();
                    segment=i;
                }
            }
        };
        sinkTime=0;
        if (upperFire() || releaseSolid()) return;
        const Vec contact=closest(ball,bank);
        const Vec d=ball-contact;
        if (d.sq()<(ballR+bankRadius+.2f)*(ballR+bankRadius+.2f) && d.dot(bankNormal())>0)
        {
            const auto normal=unit(d);
            const float approach=velocity.dot(normal);
            if (approach<120.f)
                velocity=velocity+normal*(std::max(365.f,-approach*.81f+200.f)-approach);
            return;
        }
        if (enter(ball,ball,velocity,true)) return;
        if ((ball-sink).sq()<sinkRadius*sinkRadius) capture();
        else if (inLane(ball,conduit,28) && (velocity.sq()<10000 || velocity.dot(tubeLip.inward)>100))
        {
            join(conduit,Track::intake,1050);
            note(Device::transfer);
        }
        else if (inLane(ball,shooter,24))
        {
            if (velocity.y>100 && ball.y>=gateTop.y && ball.y<=launchHome.y)
            {
                // F6 aimed down the outside chute must land on the same
                // plunger as an underpowered serve, not pass through it.
                charge=0;
                onField=false;
                chuteDistance=launchHome.y-ball.y;
                route(Track::escape,-velocity.y);
                return;
            }
            if (velocity.sq()>=10000 && velocity.y>=-100) return;
            charge=.5f; onField=false; canSave=false;
            join(shooter,Track::launch,1760);
        }
    }
    Vec sinkEntry {};
    float sinkLock=0;
    void capture()
    {
        sinkEntry=ball;
        velocity={};
        shutter=sinkTime=1;
        note(Device::inlet);
    }
    void sinkStep()
    {
        sinkTime=std::max(0.f,sinkTime-stepTime/.83f);
        ball=sinkEntry+(sink-sinkEntry)*std::min(1.f,(1-sinkTime)*5.f);
        if (sinkTime<=0)
        {
            taskHit(3);
            sinkLock=1.2f;
            velocity={620,760};
            points(175);
        }
    }
    void release()
    {
        if (delivering()) { charging=false; return; }
        if (!charging || phase != State::ready) return;
        charge = power;
        ball = launchHome + Vec{9,69} * power;
        velocity = {0,-(1560.f + 1380.f*power)};
        route (Track::launch,-velocity.y);
        if (power<.23f)
        {
            // A tap falls back to the spring. A longer pull clears the
            // side gate without having enough energy to crest the arch.
            chuteDistance=-69.f*power;
            const float rise=power<weakPull ? 46.f+355.f*power/weakPull : 496.f+power*2200.f;
            route(Track::escape,std::sqrt(4200.f*rise));
        }
        charging = autoServe = false;
        phase = State::flying;
        onField = firstGate = false;
        age = idle = saver = power = 0;
    }
    template<class PathType> bool travel (const PathType& path)
    {
        float budget = speed * flightStep;
        while (segment < int(std::size(path)))
        {
            const Vec d = path[segment]-ball;
            const auto distance = length(d);
            if (distance > budget)
            {
                velocity = d * (speed / distance);
                ball = ball + velocity * (budget/speed);
                return false;
            }
            ball = path[segment++];
            budget -= distance;
        }
        track = Track::free;
        trackLock = .35f;
        anchor = ball;
        stallAge = idle = 0;
        return true;
    }
    void follow()
    {
        if (track == Track::launch)
        {
            speed = std::max(900.f, speed - 760.f * flightStep);
            if (!travel(shooter)) return;
            // Release at one physical gate. Momentum and the two separator
            // posts, rather than the plunger value, now select a return lane.
            velocity = {-65.f-1300.f*charge,135.f};
            onField = firstGate = true;
            saver = canSave ? 5.f : 0.f;
        }
        else if (track == Track::violet && travel (bridge))
        {
            track=Track::upper;
            // Three closely spaced feed angles keep the entry tangent to
            // the ramp. The physical pop bumpers determine the return path.
            const float across = speed<1000 ? 110.f : speed<1300 ? 190.f : 220.f;
            velocity={across,590};
            pocketAge=0;
            note(Device::pocket);
        }
        else if (track==Track::pocket && travel(exits))
        {
            velocity={0,550};
            note(Device::tunnel);
        }
    }
    bool bounce (Vec centre, float r, float elasticity, float push = 0, Vec surface = {})
    {
        Vec d = ball-centre;
        const float d2 = d.sq();
        if (d2 > (ballR+r)*(ballR+r)) return false;
        const Vec normal = d2 < .00001f ? Vec{0,-1} : d * (1.f/std::sqrt (d2));
        ball = centre + normal * (ballR+r+.04f);
        const float toward = (velocity - surface).dot(normal);
        if (toward >= 0) return false;
        velocity = velocity + normal * (-toward*(1.f+elasticity) + push);
        return toward < -10 || push > 0;
    }
    void wall (Rail r) { bounce (closest (ball,r),3,.75f); }
    void bumper (int i)
    {
        const bool soft = i>=4 && pocketAge>3.45f;
        const float force = (soft || tilted || glow[i]>0) ? 0.f : (i<4 ? 565.f : 320.f);
        if (!bounce (bumpers[i],i<4 ? 37.f : 23.f,soft ? .30f : .78f,force)) return;
        if (tilted || soft || glow[i] > 0) return;
        hitCap(i);
        taskHit(1);
        glow[i] = .16f;
        points (i<4 ? 125 : 75+chargeLevel*50);
        if (!flightTask && missionTime>0 && i==target)
        {
            missionTime = 0;
            ++transfers;
            target = target%3+1;
            points (1500);
            announce (Call::mission,1.9f);
        }
    }

    void playfield (const float* delta,Vec from)
    {
        if (track==Track::upper)
        {
            // The violet deck is a separate layer. Its opening is directly
            // above the left return. The ball can never hit a rail under it.
            constexpr Rail pocket[] {
                {{175,513},{133,663}},{{133,663},{120,775}},{{120,775},{183,858}},
                {{183,858},{181,927}},{{228,927},{231,846}},{{231,846},{294,775}},
                {{294,775},{305,599}},{{305,599},{175,513}}
            };
            for (auto r:pocket) wall(r);
            for (int i=4;i<7;++i) bumper(i);
            if (ball.y>839 && ball.x>=177 && ball.x<=237)
                route(Track::pocket,570);
            return;
        }
        for (auto r : rails) wall (r);
        upperContacts();
        lowerContact(from);
        if(kickSide>=0 || outlet>=0) return;
        groundDevices();
        reboundBank();
        for (int i=0; i<2; ++i)
        {
            if (bounce (slingContact(i,ball),5,.78f,glow[7+i]>0 || tilted ? 0.f : 590.f) && glow[7+i]<=0)
            {
                twang(i);
                glow[7+i]=.15f;
                points(75);
            }
            const auto bat=arm(i);
            const Vec c=closest(ball,bat);
            const Vec radius=c-bat.a;
            const float omega=(i ? -sweepAngle : sweepAngle)*delta[i];
            const Vec surface=Vec{-radius.y,radius.x}*omega;
            const float u=length(radius)/armLength;
            // A held bat cradles the ball; a moving tip has a longer lever.
            bounce(c,21.f-9.f*u,delta[i]>0 ? .53f : .32f,0,surface);
        }
        for (int i=0;i<4;++i) bumper(i);
        int next = 0;
        for (int i=0;i<3;++i)
        {
            if (!onSwitch(ball,i)) continue;
            next |= 1<<i;
            if (!tilted && !(inside & (1<<i)))
            {
                light(i);
                if (firstGate && i==1 && std::abs(charge-.5f)<.105f)
                {
                    points(750);
                    announce(Call::precision);
                }
                firstGate=false;
            }
        }
        if (ball.y>245) firstGate=false;
        inside=next;
    }
    float pocketAge = 0;
    void drain()
    {
        if (practice)
        {
            practicePlace({564,1060},false);
            return;
        }
        saved = saver>0 && !tilted;
        canSave = !saved;
        if (!saved)
        {
            --balls; missionTime=0; flightTask=selectedTask=0;
            noticeTime=lowerNotice=0;
        }
        phase=State::lost;
        lostTime=delivering() ? deliveryTime : drainWait;
        homeIn=0;
        charging=autoServe=false;
        shake={};
    }
    bool advance (bool left,bool right)
    {
        if (phase==State::done) return false;
        homeIn=std::max(0.f,homeIn-stepTime);
        steps = (steps+1)%120000;
        decay();
        upperDecay();
        lowerDecay();
        routeDecay();
        sinkLock=std::max(0.f,sinkLock-stepTime);
        if (pinned && sinkTime>0) sinkTime=std::max(0.f,sinkTime-stepTime/.83f);
        for (auto& lamp:glow) lamp=std::max(0.f,lamp-stepTime);
        awardTime=std::max(0.f,awardTime-stepTime);
        messageTime=std::max(0.f,messageTime-stepTime);
        heat=std::max(0.f,heat-.32f*stepTime);
        shake=shake*.922f;
        if (shake.sq()<.01f) shake={};
        float delta[2] {};
        for (int i=0;i<2;++i)
        {
            const float before=arms[i];
            const bool flipping = !tilted && (i==0 ? left : right);
            arms[i]=std::clamp(before+(flipping ? 13.f : -8.f)*stepTime,0.f,1.f);
            delta[i]=(arms[i]-before)/stepTime;
        }
        if (phase==State::lost)
        {
            if ((lostTime-=stepTime)>0) return false;
            if (balls==0) { phase=State::done; return true; }
            if (delivering()) homeIn=flightHome;
            phase=State::ready;
            ball=launchHome;
            velocity={};
            tilted=false;
            if(!saved) kickMask=3;
            autoServe=saved;
            tiltTime=heat=messageTime=power=0;
            inside=0;
            return false;
        }
        if (phase==State::ready)
        {
            if (charging || autoServe) power=std::min(1.f,power+stepTime*(autoServe ? 2.f : 1.25f));
            ball=launchHome + Vec{9,69}*power;
            if (autoServe && power>=.76f) { charging=true; release(); }
            return false;
        }
        if (pinned)
        {
            followMovingSurface(delta);
            return false;
        }
        age+=stepTime;
        if (kickSide>=0 || outlet>=0)
        {
            const auto previous=ball;
            if(outlet>=0) stepOutlet();
            else stepKick();
            rollAngle=std::fmod(rollAngle+length(ball-previous)/ballR,6.2831853f);
            return false;
        }
        if (onField && !inTunnel() && !specialRoute() && sinkTime<=0)
        {
            saver=std::max(0.f,saver-stepTime);
            missionTime=std::max(0.f,missionTime-stepTime);
            if (flightTask && missionTime<=0) {flightTask=0; notifyRoute(Notice::timeout);}
        }
        if (sinkTime>0) {sinkStep(); return false;}
        const auto oldBall=ball;
        if (track!=Track::free && track!=Track::upper)
        {
            const auto layer=track;
            if (inTunnel()) tunnelStep();
            else if (specialRoute()) routeStep();
            else follow();
            contacts(oldBall,ball,false,false,layer);
            passWhiteFlaps(layer,oldBall,ball);
            rollAngle=std::fmod(rollAngle+length(ball-oldBall)/ballR,6.2831853f);
            return false;
        }
        trackLock-=stepTime;
        if (track==Track::upper)
        {
            pocketAge+=stepTime;
            // If the ball keeps orbiting the posts after the kickers cool,
            // guide it through the right-hand gap. Collisions stay enabled.
            if (pocketAge>3.45f)
            {
                const Vec guide=ball.y<685 ? Vec{204,694} : ball.y<707 ? Vec{208,715}
                               : ball.y<744 ? Vec{232,748} : ball.y<773 ? Vec{243,780} : Vec{206,858};
                velocity=velocity*.91f+unit(guide-ball)*29.f;
            }
        }
        if (tilted && (tiltTime+=stepTime)>5) { drain();return false; }
        velocity.y += 1710*flightStep;
        velocity = velocity * (1.f-.00023f);
        ball=ball+velocity*flightStep;
        if (enter(oldBall,ball,velocity)) return false;
        contacts(oldBall,ball,false,false,track);
        if (track==Track::upper) upperLanes(oldBall,ball);
        rollAngle=std::fmod(rollAngle+length(ball-oldBall)/ballR,6.2831853f);
        if (!tilted && track==Track::free && sinkLock<=0 && (ball-sink).sq()<sinkRadius*sinkRadius)
        {
            capture();
            return false;
        }
        playfield(delta,oldBall);
        if (track!=Track::free || kickSide>=0 || outlet>=0) return false;
        const float cap = 2580.f;
        if (velocity.sq()>cap*cap) velocity=unit(velocity)*cap;
        // Waiting on a raised bat is intentional. Discard this time rather
        // than deferring the unstuck impulse to the first frame of release.
        const int side=ball.x<centreX ? 0 : 1;
        if (arms[side]>.5f && (ball-closest(ball,arm(side))).sq()<42*42)
        {
            idle=stallAge=0;
            anchor=ball;
        }
        else
        {
            idle = velocity.sq() < 78*78 ? idle+stepTime : 0.f;
            stallAge += stepTime;
            if ((ball-anchor).sq()>100*100) { stallAge=0; anchor=ball; }
        }
        if (idle>1.05f || stallAge>2.6f)
        {
            velocity={ball.x<centreX ? 350.f : -350.f,-685.f};
            idle=stallAge=0;
        }
        if (practice && (ball.x<25 || ball.x>1095 || ball.y<35))
            practicePlace({564,1060},false);
        if (ball.y>1368) drain();
        return false;
    }
};

using namespace juce;
using Box = Rectangle<int>;
const Box powerBox {794,65,416,805};
const Colour violet(0xffb295ff), gold(0xffffce57), ice(0xffb6e9ff), red(0xffff6864);
String zh (const char* s) {return String::fromUTF8(s);}
void text (Graphics& g, Box b,const String& str,Colour c,int height)
{
    auto font = PinkXP::getFont(11.f).withHeight(float(height));
    g.setFont(font);
    g.setColour(c);
    g.drawFittedText(str,b,Justification::centred,1);
}
void disc (Graphics& g,Vec p,float radius,Colour c)
{
    g.setColour(c);
    g.fillEllipse(p.x-radius,p.y-radius,radius*2,radius*2);
}
void stroke (Graphics& g,Rail r,float w,Colour c)
{
    g.setColour(c);
    g.drawLine(r.a.x,r.a.y,r.b.x,r.b.y,w);
}
void bat (Graphics& g, Rail axis)
{
    Vec d = unit(axis.b-axis.a);
    const Vec n {-d.y,d.x};
    auto layer=[&](float dx,float dy,float r,Colour c)
    {
        Vec a=axis.a+Vec{dx,dy}, b=axis.b+Vec{dx,dy};
        const Vec p=a+n*r,q=b+n*(r-9),u=b-n*(r-9),v=a-n*r;
        Path body;
        body.startNewSubPath(p.x,p.y);
        body.lineTo(q.x,q.y); body.lineTo(u.x,u.y);body.lineTo(v.x,v.y);
        body.closeSubPath();
        g.setColour(c);
        g.fillPath(body);
        disc(g,a,r,c);disc(g,b,r-9,c);
    };
    layer(3,6,23,Colour(0xbb000005));
    layer(0,3,22,Colour(0xff731510));
    layer(0,0,21,Colour(0xffff3d4b));
    layer(0,-2,17,Colour(0xffe5dcd4));
    layer(0,-1,15,Colour(0xffb8aca8));
    for (int i=0;i<9;++i)
        disc(g,axis.a+d*float(13*i)+Vec{0,-3},1.5f,Colour(0xff958786));
}
void lamp (Graphics& g,Vec p,float r,Colour c,bool on)
{
    disc(g,p,r+2,Colour(0xff150b18));
    disc(g,p,r,on ? c : c.withMultipliedBrightness(.27f));
    if (on)
    {
        disc(g,p,r*.67f,c.brighter(.8f));
        disc(g,p+Vec{-1,-1},r*.37f,Colours::white);
    }
}
#include "OrbitMechanisms.inc"
// Face depth in the tilted camera comes from the table's front edge.
// The contact shadow stays on the playfield as the ball rises over a ramp.
void oval (Graphics& g,Vec p,float rx,float ry,Colour c)
{
    g.setColour(c);
    g.fillEllipse(p.x-rx,p.y-ry,2*rx,2*ry);
}
void marble (Graphics& g,const Machine& s)
{
    const auto p=s.ball;
    const bool over=s.track==Track::violet;
    const bool under=!s.pinned && s.track==Track::pocket;
    const float z=over ? std::clamp((612-p.y)/150.f,0.f,1.f)
                     : s.track==Track::upper ? .25f : s.inTunnel() ? -.42f : 0.f;
    const float perspective=.84f+std::clamp((p.y-110)/1170.f,0.f,1.f)*.30f;
    const float sinkScale=s.sinkTime>0 && !s.pinned
         ? std::clamp(std::max((s.sinkTime-.59f)*3.5f,(.24f-s.sinkTime)*5.f),0.f,1.f) : 1.f;
    const float drop=under ? std::clamp(1.f-(p.y-864)/83.f,.36f,1.f) : 1.f;
    const float warpScale=s.track==Track::warp
        ? std::clamp((std::abs(s.warpTimer-.45f)-.25f)*5.f,0.f,1.f):1.f;
    const float scale=(perspective+.13f*z)*sinkScale*drop*warpScale;
    if (scale<.05f) return;
    const auto offset=Vec{4+13*z,8+26*z};
    oval(g,p+offset,20*scale,14*scale,Colour(0xb5000008).withMultipliedAlpha(1-.55f*z));
    Graphics::ScopedSaveState state(g);
    g.addTransform(AffineTransform::scale(scale).translated(p.x,p.y));
    disc(g,{},ballR+1,Colour(0xff080718));
    disc(g,{},ballR,Colour(0xffbac8e7));
    disc(g,{},ballR-1,Colour(0xff455376));
    disc(g,{0,-3},ballR-4,Colour(0xff97b6d3));
    disc(g,{1,4},ballR-5,Colour(0xff111728));
    disc(g,{4,6},ballR-9,Colour(0xff677699));
    disc(g,{-6,-8},6,Colours::white);
    disc(g,{5,-8},2,ice);
    stroke(g,{{-7,10},{4,13}},2,ice);
    disc(g,{10*std::cos(s.rollAngle),6*std::sin(s.rollAngle)+2},2,over?violet:gold);
}
#include "OrbitDelivery.inc"
// Rest and compression use the very same texels. A short vertical
// stroke reveals the dark socket behind the crown. Never re-tessellate
// the painted triangular teeth or scale the graphic within the stroke.
struct CapStamp { int x,y,rx,ry,travel; };
constexpr CapStamp stamps[] {
    {315,129,36,27,11},{511,303,39,28,12},{634,277,38,27,12},{571,388,40,30,9},
    {157,683,31,23,8},{263,711,31,23,8},{190,756,33,25,8}
};
int capDrop (int index,float time)
{
    const float t=1.f-time;
    const float compression=t<.19f ? t/.19f : t<.34f ? 1.f :
        std::cos((t-.34f)*11.5f)*std::exp(-4.6f*(t-.34f));
    return roundToInt(compression*stamps[index].travel*846.f/1357.f);
}
void popCap (Graphics& g,const Image& back,int index,float time)
{
    const int dy=capDrop(index,time);
    if (dy==0) return;
    const auto b=stamps[index];
    const float offset=dy*(1357.f/846.f);
    const Vec p{float(b.x),float(b.y)};
    oval(g,p,float(b.rx),float(b.ry),Colour(0xff211822));
    oval(g,p+Vec{0,offset+4},float(b.rx),float(b.ry),Colour(0xff6a4134));
    Graphics::ScopedSaveState clip(g);
    // Work in cached scene coordinates, translating by whole pixels only.
    g.addTransform(AffineTransform::scale(736.f/1122.f,846.f/1357.f).translated(9,46).inverted());
    Path mask;
    mask.addEllipse(9+(b.x-b.rx)*736.f/1122.f,46+dy+(b.y-b.ry)*846.f/1357.f,
                    2*b.rx*736.f/1122.f,2*b.ry*846.f/1357.f);
    g.reduceClipRegion(mask);
    g.drawImageAt(back,0,dy);
}

void liveSling (Graphics& g,const Machine& s,int i)
{
    const auto t=s.slingHit[i];
    const auto side = i ? -1.f : 1.f;
    const auto a=sling[i].a,b=sling[i].b;
    const Vec mid=s.slingMid(i);
    for (int k=0;k<3;++k)
    {
        const Colour c=k==0?Colour(0xff700800):k==1?Colour(0xfff73615):Colour(0xffffecbd);
        stroke(g,{a,mid},float(13-5*k),c);
        stroke(g,{mid,b},float(13-5*k),c);
    }
    if(t<=0) return;
    // Branching spark follows the displaced rubber, not a static stripe.
    const Vec post=i?Vec{835,1031}:Vec{307,1032};
    const auto dest=mid+Vec{-side*5,0};
    Vec prev=post;
    for(int k=1;k<=9;++k)
    {
        Vec next=post+(dest-post)*(k/9.f);
        if (k!=9) next.y+=((k*17+s.steps/10*13)%27-13)*t;
        stroke(g,{prev,next},8,Colour(0xff2354ef).withMultipliedAlpha(t));
        stroke(g,{prev,next},3,Colours::white.withMultipliedAlpha(t));
        prev=next;
    }
}
// Each insert is part of the painted rail. Slide that face under its own
// bezel in whole scene pixels. Only the red enamel moves, never the rivet,
// surrounding metal, or indicator lamp.
void redPlunger(Graphics& g,const Image& back,int id,float life)
{
    if(life<=0) return;
    struct Button { int x,y,rx,ry,dx,dy; };
    static constexpr Button caps[] {
        {290,334,6,12,-2,0},{286,362,5,11,-2,0},{292,384,5,10,-2,1},
        {726,271,9,13,2,-2},{742,294,8,13,3,-1},{754,324,6,15,2,0},
        {246,138,6,11,-2,-1},{336,78,14,13,0,-3},{399,102,8,12,2,-2},
        {317,698,6,14,-2,0},{313,730,6,14,-2,0},{310,765,6,15,-2,0}
    };
    const auto c=caps[id];
    const float t=1-life;
    const float press=std::clamp(std::min(t/.13f,(.92f-t)/.37f),0.f,1.f);
    const int dx=roundToInt(c.dx*press),dy=roundToInt(c.dy*press);
    if(!dx && !dy) return;
    constexpr float sx=736.f/1122.f,sy=846.f/1357.f;
    const float cx=9+c.x*sx, cy=46+c.y*sy,rx=c.rx*sx,ry=c.ry*sy;
    // Contiguous scanline runs preserve the irregular outline of each
    // original button, including the rim of the annular top switch.
    RectangleList<int> face;
    const Image::BitmapData pixels(back,Image::BitmapData::readOnly);
    for(int y=int(cy-ry);y<=int(cy+ry);++y)
    {
        int first=-1,last=-1;
        for(int x=int(cx-rx);x<=int(cx+rx);++x)
        {
            const float u=(x+.5f-cx)/rx,v=(y+.5f-cy)/ry;
            if(u*u+v*v>1.04f) continue;
            const auto col=pixels.getPixelColour(x,y);
            if(col.getRed()>84 && col.getRed()>col.getGreen()*1.45f && col.getRed()>col.getBlue()*1.32f)
            {
                if(first<0) first=x;
                last=x;
            }
        }
        // Include the highlights between the edges, otherwise a white
        // pixel stays behind while its cap is moving.
        if(first>=0) face.addWithoutMerging({first,y,last-first+1,1});
    }
    Graphics::ScopedSaveState save(g);
    g.addTransform(AffineTransform::scale(sx,sy).translated(9,46).inverted());
    g.reduceClipRegion(face);
    g.setColour(Colour(0xff441414));
    g.fillAll();
    face.offsetAll(dx,dy);
    g.reduceClipRegion(face);
    g.setOpacity(1.f-.21f*press);
    g.drawImageAt(back,dx,dy);
}
void contactLamp(Graphics& g,Vec p,float radius,bool on)
{
    disc(g,p,radius+2,Colour(0xff171420));
    disc(g,p,radius,Colour(on?0xffc39402:0xff453b0c));
    if(!on) return;
    disc(g,p,radius*.84f,Colour(0xfff6de05));
    disc(g,p+Vec{-1,-1},radius*.61f,Colour(0xffffef29));
    disc(g,p+Vec{-2,-3},radius*.20f,Colour(0xfffffb9b));
}

void movingLaneParts (Graphics& g,const Machine& s,const Image& back)
{
    for(int i=0;i<3;++i)
    {
        if (s.bankHit[i]>0)
        {
            redPlunger(g,back,9+i,s.bankHit[i]);
            contactLamp(g,bankLamps[i],10,true);
        }
    }
    {
        const auto project=[](float angle,float r){return hub+Vec{r*std::cos(angle),.77f*r*std::sin(angle)};};
        oval(g,hub,50,39,Colour(0xff184162));
        oval(g,hub,45,34,Colour(0xff042238));
        for(int i=0;i<8;++i)
        {
            const auto a=s.ringAngle+i*.78539816f;
            const auto l=project(a-.25f,43),r=project(a+.20f,43),tip=project(a+.75f,15);
            Path blade;blade.addTriangle(l.x,l.y,r.x,r.y,tip.x,tip.y);
            g.setColour(i%2?Colour(0xff66dbf4):Colour(0xff2888b8));g.fillPath(blade);
            stroke(g,{l,tip},2,Colours::white);
        }
        lamp(g,hub,14,Colour(0xffff3c08),true);
    }
    {
        // The iris closes over the captive ball, then the ejector rises.
        const float u=1-s.shutter;
        const auto open=std::clamp(std::max((.48f-u)*3.4f,(u-.66f)*5.3f),0.f,1.f);
        oval(g,sink,29,21,Colour(0xff955631));
        oval(g,sink,26,18,Colour(0xff151423));
        const auto at=[](float a,float r){return sink+Vec{r*std::cos(a),.69f*r*std::sin(a)};};
        for(int i=0;i<8;++i)
        {
            const float a= i*.78539816f + open*.62f;
            const float radius=2+19*open;
            Vec a0=at(a,26),a1=at(a+.8f,26),b0=at(a-.43f,radius),b1=at(a+.37f,radius);
            Path blade;
            blade.addQuadrilateral(a0.x,a0.y,a1.x,a1.y,b1.x,b1.y,b0.x,b0.y);
            g.setColour(i%2?Colour(0xff737270):Colour(0xffb39875));
            g.fillPath(blade);
            stroke(g,{a0,b0},1.8f,Colour(0xff251527));
        }
        oval(g,sink,14*open,10*open,Colour(0xff34743a));
    }
    if(s.arrows>0)
    {
        // Chevrons advance towards the crest, then slow at the turn.
        for(int j=0;j<3;++j)
        {
            const float t=std::clamp(1.55f*(1-s.arrows)-j*.16f,0.f,1.f);
            if(t<=0 || t>=1)continue;
            const float f=t*(float(std::size(bridge))-1);
            const int k=std::min(int(f),int(std::size(bridge))-2);
            const Vec d=bridge[k+1]-bridge[k],v=unit(d),n={v.y,-v.x};
            const Vec p=bridge[k]+d*(f-k);
            const auto c=j==0 ? Colours::white : violet;
            stroke(g,{p-n*20.f-v*9.f,p+v*7.f},5,c);
            stroke(g,{p+n*20.f-v*9.f,p+v*7.f},5,c);
        }
    }
    {
        const float a=(1-s.transit)*5;
        const float h=std::min({a,1.f,s.transit*5.f});
        const Vec p{205,924};
        oval(g,p,25,17,Colour(0xff030414));
        oval(g,p+Vec{0,16*h},24,17-13*h,Colour(0xff4c2969));
        stroke(g,{p+Vec{-23,16*h},p+Vec{22,16*h}},4,Colour(0xffbd87df));
    }
}

// The bridge is
// traversable above AND beneath; the lower lane disappears behind its lip.
void layeredMarble (Graphics& g,const Machine& s)
{
    const Vec p=s.ball;
    if (s.track==Track::violet || s.track==Track::upper || s.track==Track::pocket)
    {
        marble(g,s);
        return;
    }
    // Mask only the ball. Repainting the old background over the ball
    // would restore the baked-in switches and break the moving parts.
    Graphics::ScopedSaveState visible(g);
    Path cover;
    const auto exclude=[&]{
        if(cover.isEmpty()) return;
        cover.setUsingNonZeroWinding(false);
        cover.addRectangle(p.x-40,p.y-44,86,96);
        g.reduceClipRegion(cover);
        cover.clear();
    };
    if (p.x>72 && p.x<353 && p.y>448 && p.y<996)
    {
        // The opaque apron, all three bumper heads and the return pipe
        // are above the ground lane, even at matching screen coordinates.
        cover.startNewSubPath(147,487);
        cover.lineTo(127,586);
        cover.lineTo(105,760);
        cover.cubicTo(100,819,176,831,174,905);
        cover.lineTo(174,925);
        cover.cubicTo(174,968,240,964,241,927);
        cover.cubicTo(237,824,297,829,305,747);
        cover.lineTo(305,634);
        cover.cubicTo(311,564,248,567,214,514);
        cover.lineTo(191,481);cover.closeSubPath();exclude();
    }
    if (p.x>113 && p.x<528 && p.y>385 && p.y<640)
    {
        cover.startNewSubPath(138,518);
        cover.cubicTo(143,416,239,398,343,437);
        cover.cubicTo(419,460,467,518,496,594);
        cover.lineTo(410,615);
        cover.cubicTo(387,537,325,467,239,493);
        cover.cubicTo(212,505,208,526,236,553);
        cover.lineTo(156,577);cover.closeSubPath();exclude();
    }
    if (s.inTunnel() || s.track==Track::launch || s.track==Track::escape)
    {
        constexpr Rail bands[] {{{887,329},{941,310}},{{901,455},{952,436}},
            {{905,601},{960,582}},{{943,775},{992,755}},
            {{823,223},{857,196}},{{720,158},{741,122}},{{805,319},{856,319}},
            {{783,376},{840,396}},{{765,258},{815,238}}};
        for (const auto r:bands)
            if ((p-closest(p,r)).sq()<45*45)
            {
                cover.addLineSegment({r.a.x,r.a.y,r.b.x,r.b.y},13);
                exclude();
            }
    }
    if (s.inTunnel())
    {
        constexpr Rail joints[] {{{792,388},{850,409}},{{799,324},{861,324}},
                                 {{786,271},{842,251}},{{744,225},{783,194}},
                                 {{679,186},{713,158}}};
        for (auto seam:joints)
            if ((p-closest(p,seam)).sq()<42*42)
            {
                cover.addLineSegment({seam.a.x,seam.a.y,seam.b.x,seam.b.y},24);
                exclude();
            }
    }
    marble(g,s);
}
void practiceBadge (Graphics& g,const Machine& s)
{
    if (!s.pinned || !s.practice) return;
    for (int i : {-1,1}) for(int j : {-1,1})
    {
        const auto p=s.ball+Vec{float(i*26),float(j*26)};
        stroke(g,{p,p-Vec{float(9*i),0}},3,ice);
        stroke(g,{p,p-Vec{0,float(9*j)}},3,ice);
    }
}

Vec practicePoint (Point<int> p)
{
    return { std::clamp((p.x-9)*1122.f/736.f,19.f,1103.f),
             std::clamp((p.y-46)*1357.f/846.f,18.f,1338.f) };
}
bool inFieldBox (Point<int> p)
{
    if (!Box(9,46,736,846).contains(p)) return false;
    const auto q=practicePoint(p);
    return q.x >= 218-q.y*.17f && q.x <= 902+q.y*.169f;
}

#include "OrbitIndicators.inc"
#include "OrbitPins.inc"
// Use the actual sockets of the photographed panel. The rings are neither
// concentric nor uniformly spaced. Keep the printed rims in all game states.
void drawReactorLamps(Graphics& g,const Machine& s)
{
    constexpr Vec amber[] {{553.5f,771},{612,780},{650,825.5f},{656,879},{618,928},
                           {549,939},{486,903.5f},{473,846},{500,794.5f}};
    constexpr Vec blue[] {{568,730.5f},{615.5f,738.5f},{655.5f,762.5f},{684,792},{702,829.5f},
                          {707.5f,871.5f},{693,914.5f},{665,953},{619,977.5f},{566.5f,986},
                          {512,975},{467,951},{439,912.5f},{425,869},{431,825.5f},
                          {450.5f,785.5f},{482.5f,755},{522,738}};
    // Cache four lens faces from the same artwork as the table. Feather
    // only the last texel over the black gasket, never the printed surround.
    static const auto faces=[]
    {
        auto deck=ImageCache::getFromMemory(Y2KOrbitArt::FlightDeck_png,Y2KOrbitArt::FlightDeck_pngSize);
        const auto lens=[&](int cx,int cy,float rx,float ry,float gain)
        {
            Image face(Image::ARGB,34,34,true);
            for(int y=-17;y<17;++y)
                for(int x=-17;x<17;++x)
                {
                    const float u=(x+.5f)/rx,v=(y+.5f)/ry;
                    const float edge=std::clamp((1.f-u*u-v*v)*7.f,0.f,1.f);
                    if(edge<=0) continue;
                    const auto pixel=deck.getPixelAt(cx+x,cy+y);
                    const auto ink=Colours::black.interpolatedWith(pixel,gain);
                    face.setPixelAt(17+x,17+y,ink.withAlpha(edge));
                }
            return face;
        };
        return std::array<Image,4>{
            lens(650,826,16,15,.50f),lens(553,771,16,15,1.f),
            lens(568,731,15,14,.48f),lens(684,792,15,14,1.f)};
    }();
    const auto place=[&](Vec p,int index)
    {
        g.drawImageTransformed(faces[(size_t)index],AffineTransform::translation(p.x-17,p.y-17));
    };
    const bool active=s.onField && s.phase==State::flying && !s.tilted;
    for(int i=0;i<9;++i)
    {
        const bool on=active ? i<3*s.starCharges || (s.starFlash>0 && !s.starCharges)
                             : !s.tilted && (0x14b & (1<<i));
        place(amber[i],on ? 1 : 0);
    }
    for(int i=0;i<18;++i)
    {
        const bool on=active ? (s.saver>0 ? float(i)*5.f<18*s.saver : (i+s.steps/24)%6<2)
                             : !s.tilted && (0x296d8 & (1<<i));
        place(blue[i],on ? 3 : 2);
    }
}

void litField (Graphics& g,const Machine& s,const Image& back)
{
    Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(9,46,736,846);
    g.addTransform(AffineTransform::scale(736.f/1122.f,846.f/1357.f).translated(9,46));
    drawReactorLamps(g,s);
    movingTargets(g,s);
    movingLaneParts(g,s,back);
#define ORBIT_UPPER_PAINT
#include "OrbitUpper.inc"
#undef ORBIT_UPPER_PAINT
#define ORBIT_LOWER_DRAW
#include "OrbitLower.inc"
#undef ORBIT_LOWER_DRAW
    drawLanePins(g,s);
    routeLamps(g,s);
    drawWhiteFlaps(g,s,back);
    const auto flash=(s.steps/56)%2;
    for (int i=0; i<3; ++i)
    {
        const bool hint = s.charging && s.power>=.23f && i==(s.power<.30f ? 2 : s.power<.75f ? 1 : 0);
        lamp(g,gates[i],10,hint?ice:gold,(s.mask & (1<<i)) || hint);
    }
    for (int i=0;i<7;++i)
    {
        const bool marked=s.missionTime>0 && (!s.flightTask ? i==s.target : s.flightTask==1);
        if(s.cap[i]>0) popCap(g,back,i,s.cap[i]);
        const auto b=stamps[i];
        const float dy=capDrop(i,s.cap[i])*1357.f/846.f;
        if(i>=4 && s.chargeLevel)
        {
            const auto c=s.chargeLevel==1 ? Colour(0xff18b34e) : s.chargeLevel==2 ? gold:red;
            oval(g,{float(b.x),float(b.y)+dy},10,8,c.darker(.33f));
            oval(g,{float(b.x)-1,float(b.y)-1+dy},7,6,c);
        }
        if (!marked) continue;
        // Show the goal outside the crown, leaving the printed face intact.
        g.setColour(flash ? gold : Colour(0xffbf7a16));
        g.drawEllipse(float(b.x-b.rx-2),b.y-b.ry+dy-2,2.f*b.rx+4,2.f*b.ry+4,3.f);
    }
    for (int i=0;i<2;++i)
    {
        liveSling(g,s,i);
        bat(g,s.arm(i));
    }
    if(s.inTunnel())
    {
        // Sequential windows signal the direction of travel while the
        // marble is below the cover. Both blue bars discharge together.
        constexpr Rail strips[] {{{804,385},{847,402}},{{806,324},{857,324}},
                                 {{793,269},{832,257}},{{750,224},{775,205}}};
        const float filled=s.track==Track::chargingTube ? 1.f-s.tunnelWait/chargeSeconds :
                           s.track==Track::discharge ? 1.f : 0.f;
        for(int i=0;i<4;++i)
        {
            const bool lit=(i<4*filled || (s.track==Track::intake && s.segment>i));
            stroke(g,strips[i],10,lit ? Colour(0xff235de1) : Colour(0xff101733));
            if(lit) stroke(g,strips[i],4,s.track==Track::discharge ? gold : ice);
        }
    }
    const Vec foot = s.plungerHead();
    const Vec base {1044,1332};
    stroke(g,{foot,base},23,Colour(0xff1c141f));
    for (int i=0;i<11;++i)
    {
        Vec p=foot+(base-foot)*(float(i)/11);
        stroke(g,{p+Vec{-10,2},p+Vec{10,-2}},5,Colour(0xff9e999c));
        stroke(g,{p+Vec{-5,1},p+Vec{1,0}},5,Colours::white);
    }
    stroke(g,{foot+Vec{-18,2},foot+Vec{18,-2}},7,Colour(0xffc2c5d6));
    if (s.phase==State::ready || s.phase==State::flying)
    {
        if (s.track!=Track::chargingTube)
        {
            layeredMarble(g,s);
        }
        practiceBadge(g,s);
    }
}
}

struct OrbitPinball::Table : Machine
{
    enum Action { batLeft, batRight, shoveLeft, shoveUp, shoveRight, pauseGame, plunger, replay, dismiss, showHelp, testMode };
    struct Binding { int code; Action action; bool down = false; };
    // JUCE converts punctuation to/from VK_OEM_2 and VK_OEM_PERIOD on Windows.
    // Keep the character codes here so lookup also follows the keyboard layout.
    Binding bindings[18] {
        {'Z',batLeft}, {'A',batLeft}, {KeyPress::leftKey,batLeft},
        {'/',batRight}, {'D',batRight}, {KeyPress::rightKey,batRight}, {KeyPress::numberPadDivide,batRight},
        {'X',shoveLeft}, {KeyPress::upKey,shoveUp}, {'.',shoveRight}, {KeyPress::numberPadDecimalPoint,shoveRight},
        {'P',pauseGame}, {KeyPress::F3Key,pauseGame}, {KeyPress::spaceKey,plunger}, {KeyPress::returnKey,replay},
        {KeyPress::escapeKey,dismiss}, {'H',showHelp}, {KeyPress::F6Key,testMode}
    };
    juce::ComponentDragger drag;
    cabinet::Frame chrome;
    bool draggingWindow = false;
    double pendingTime = 0;
    bool paused = false, spaceHeld = false;
    bool helpOpen = false, pausedBeforeHelp = false, draggingBats = false;
    bool keyboard[2] {}, stroke[2] {};
    int pointer = 0;
    Machine savedGame;
    bool pausedBeforePractice = false, draggingBall = false;
    Vec dragPoint {}, throwVelocity {};
    double movedAt = 0;
    void cancelPracticeDrag()
    {
        draggingBall = false;
        throwVelocity = {};
    }
    void pinPractice (Vec p)
    {
        if (!practice || paused) return;
        cancelPracticeDrag();
        practicePlace (p, false);
    }
    void startPracticeDrag (Vec p, double ms)
    {
        if (!practice || paused) return;
        pinPractice (p);
        draggingBall = true;
        dragPoint = p;
        movedAt = ms;
    }
    void movePracticeDrag (Vec p, double ms)
    {
        if (!draggingBall || !practice || paused) return;
        const Vec delta = p - dragPoint;
        if (delta.sq() < .0001f) return;
        practicePlace (p, true);
        if (!pinned) { cancelPracticeDrag(); return; }
        // Use the last part of the gesture, including reversals. Repeated
        // events at the same position must not extend a flick indefinitely.
        const double gap = ms - movedAt;
        const float seconds = float (std::clamp (gap, 8., 90.) * .001);
        const Vec v = delta * (stepTime / (flightStep * seconds));
        if (gap >= 70. || v.dot (throwVelocity) <= 0.f) throwVelocity = v;
        else throwVelocity = throwVelocity * .32f + v * .68f;
        dragPoint = p;
        movedAt = ms;
    }
    void endPracticeDrag (double ms)
    {
        if (!draggingBall || !practice || paused) return;
        const float carry = float (std::clamp ((95. - (ms - movedAt)) / 60., 0., 1.));
        const Vec v = throwVelocity * carry;
        cancelPracticeDrag();
        practiceFire (v);
    }
    void clearKeys()
    {
        // Physical keys stay latched until key-up, including across pause/replay.
        keyboard[0] = keyboard[1] = stroke[0] = stroke[1] = spaceHeld = charging = false;
        pendingTime = 0;
        pointer = 0;
        draggingWindow = draggingBats = false;
        cancelPracticeDrag();
        power = 0;
        if (phase==State::ready) ball=launchHome;
    }
    void toggleHelp()
    {
        if (!helpOpen) pausedBeforeHelp = paused;
        helpOpen = !helpOpen;
        paused = helpOpen || pausedBeforeHelp;
        clearKeys();
    }
    void togglePractice()
    {
        if (helpOpen) toggleHelp();
        auto& game = static_cast<Machine&>(*this);
        if (!practice)
        {
            savedGame = game;
            pausedBeforePractice = paused;
            clearKeys();
            game = Machine{};
            practice = true;
            paused = false;
            pinPractice ({centreX, 830.f});
        }
        else
        {
            clearKeys();
            game = savedGame;
            paused = pausedBeforePractice;
            // Don't leave a manual plunger waiting for a key-up that occurred
            // on the test table. Automatic serves keep their exact progress.
            if (charging && !autoServe) clearKeys();
        }
    }
    void switchPause()
    {
        if (phase == State::done) return;
        paused = !paused;
        clearKeys();
    }
    void launchOrReset()
    {
        if (phase == State::done)
        {
            static_cast<Machine&>(*this) = Machine{};
            clearKeys();
        }
        else if ((phase == State::ready && !autoServe) || canHoldServe()) charging = true;
    }
    bool down (int side) const { return keyboard[side] || pointer == side+1; }
    void startStroke (int side)
    {
        if (paused || tilted || phase == State::done || phase == State::lost) return;
        stroke[side] = true;
        if (phase == State::flying) rotateLamps (side == 0 ? -1 : 1);
    }
    void setPointer (int next)
    {
        if (next == pointer) return;
        if (pointer == 3 && !spaceHeld) release();
        if ((next == 1 || next == 2) && !down (next-1)) startStroke (next-1);
        pointer = next;
    }
    bool held (Action action) const
    {
        for (const auto& b : bindings)
            if (b.action == action && b.down) return true;
        return false;
    }
    bool pressKey (int code)
    {
        for (auto& b : bindings)
        {
            if (code != b.code) continue;
            const auto action = b.action;
            const bool repeat = held (action);
            if (action == dismiss && !helpOpen && !repeat) return false;
            b.down = true;
            if (repeat) return true;
            if (action == testMode) { togglePractice(); return true; }
            if (action == showHelp) { toggleHelp(); return true; }
            if (helpOpen)
            {
                if (action == pauseGame || action == dismiss) toggleHelp();
                return true;
            }
            if (action == pauseGame || (paused && (action == plunger || action == replay)))
                switchPause();
            else if (!paused && (action == plunger || action == replay))
            {
                if (practice) return true;
                if (phase == State::done) launchOrReset();
                else if (action == plunger)
                {
                    launchOrReset();
                    spaceHeld = charging;
                }
            }
            else if (!paused && (action == batLeft || action == batRight))
            {
                const int side = action == batLeft ? 0 : 1;
                if (!down (side)) startStroke (side);
                keyboard[side] = true;
            }
            else if (!paused && phase == State::flying && !tilted && !(practice && pinned))
                nudge (action == shoveLeft ? -1 : action == shoveRight ? 1 : 0);
            return true;
        }
        return false;
    }
    void releaseKey (int code)
    {
        for (auto& b : bindings)
        {
            if (code != b.code || !b.down) continue;
            b.down = false;
            if (held (b.action)) return;
            if (b.action == batLeft || b.action == batRight)
                keyboard[b.action == batLeft ? 0 : 1] = false;
            if (b.action == plunger && spaceHeld)
            {
                spaceHeld = false;
                if (pointer != 3) release();
            }
            return;
        }
    }
    bool stepInput()
    {
        if (paused) return false;
        // A press/release pair between host frames still completes one upstroke.
        const bool finished = advance (!tilted && (down (0) || stroke[0]),
                                       !tilted && (down (1) || stroke[1]));
        for (int i = 0; i < 2; ++i)
            if (arms[i] >= 1.f || tilted || phase == State::lost) stroke[i] = false;
        return finished && !practice;
    }
};

OrbitPinball::OrbitPinball() : table(std::make_unique<Table>())
{
    setName("Y2K Meter - Orbit Pinball");
    setWantsKeyboardFocus(true);
    setMouseClickGrabsKeyboardFocus(true);
    setOpaque(true);
    setSize(sceneWidth,sceneHeight);
}
OrbitPinball::~OrbitPinball() = default;
bool OrbitPinball::pilotCelebrating() const noexcept
{
    const auto& s = *table;
    if (s.phase==State::done) return earned>0;
    return s.phase==State::flying && s.messageTime>0 && !s.tilted
        && (s.message==Call::precision || s.message==Call::mission);
}
void OrbitPinball::userTriedToCloseWindow()
{
    if (auto close=onClose) close();
}
void OrbitPinball::togglePause()
{
    table->switchPause();
    repaint();
}
void OrbitPinball::focusLost (FocusChangeType)
{
    table->clearKeys();
    for (auto& b : table->bindings) b.down = false;
    if (table->practice && table->savedGame.phase != State::done) table->pausedBeforePractice = true;
    if (table->helpOpen) table->pausedBeforeHelp = table->phase != State::done;
    if (table->phase != State::done) table->paused = true;
    repaint();
}
void OrbitPinball::readKeys()
{
    if (!hasKeyboardFocus(true)) return;
    // keyPressed carries the down edge, even if a very brief tap is already up.
    for (const auto& b : table->bindings)
        if (b.down && !KeyPress::isKeyCurrentlyDown (b.code)) table->releaseKey (b.code);
}
bool OrbitPinball::keyStateChanged (bool)
{
    readKeys();
    return false;
}
bool OrbitPinball::keyPressed (const KeyPress& key)
{
    auto k=key.getKeyCode();
    auto& s=*table;
    if (k == KeyPress::escapeKey)
    {
        if (s.pressKey (k)) repaint();
        else userTriedToCloseWindow();
        return true;
    }
    if (key.getModifiers().isCommandDown() || key.getModifiers().isAltDown()
        || key.getModifiers().isCtrlDown()) return false;
    if (k >= 'a' && k <= 'z') k -= 'a' - 'A';
    if (key.getTextCharacter() == '/' || key.getTextCharacter() == '.') k = int (key.getTextCharacter());
    // WM_CHAR can report the keypad operator as the ordinary punctuation key.
    if (k == '/' && KeyPress::isKeyCurrentlyDown (KeyPress::numberPadDivide)
                 && !KeyPress::isKeyCurrentlyDown ('/')) k = KeyPress::numberPadDivide;
    if (k == '.' && KeyPress::isKeyCurrentlyDown (KeyPress::numberPadDecimalPoint)
                 && !KeyPress::isKeyCurrentlyDown ('.')) k = KeyPress::numberPadDecimalPoint;
    const bool wasDone = s.phase == State::done, wasPaused = s.paused, wasHelp = s.helpOpen;
    const bool wasPractice = s.practice;
    if (!s.pressKey (k)) return false;
    if (wasPractice != s.practice) { repaint(); return true; }
    if (wasDone && s.phase != State::done) earned = 0;
    if (wasHelp != s.helpOpen || wasPaused != s.paused || (wasDone && s.phase != State::done)) repaint();
    return true;
}
void OrbitPinball::mouseMove (const MouseEvent& e)
{
    const auto hit=cabinet::itemAt(scenePoint(e.getPosition(),getWidth(),getHeight()));
    if (hit==table->chrome.hover) return;
    table->chrome.hover=hit;
    repaint();
}
void OrbitPinball::mouseExit (const MouseEvent&)
{
    if (table->chrome.hover==cabinet::Item::none) return;
    table->chrome.hover=cabinet::Item::none;
    repaint();
}
void OrbitPinball::mouseDown (const MouseEvent& e)
{
    const auto p = scenePoint (e.getPosition(), getWidth(), getHeight());
    if (p.x < 0) return;
    auto& s=*table;
    if (s.practice && !s.paused && e.mods.isRightButtonDown() && inFieldBox (p))
    {
        s.pinPractice (practicePoint (p));
        repaint();
        return;
    }
    if (!e.mods.isLeftButtonDown()) return;
    const auto hit=cabinet::itemAt(p);
    if (hit==cabinet::Item::close){userTriedToCloseWindow();return;}
    if (p.y<26 && isOnDesktop())
    {
        s.draggingWindow=true;
        s.drag.startDraggingComponent(this,e);
        return;
    }
    if (hit==cabinet::Item::practice) {s.togglePractice(); repaint(); return;}
    if (hit==cabinet::Item::help || s.helpOpen) {s.toggleHelp(); repaint(); return;}
    if (hit==cabinet::Item::pause || s.paused) {togglePause();return;}
    if (s.practice)
    {
        if (inFieldBox (p))
        {
            s.startPracticeDrag (practicePoint (p), double (e.eventTime.toMilliseconds()));
            repaint();
        }
        return;
    }
    const bool field = p.x < 785 && p.y >= 46;
    if (s.phase==State::done || s.phase==State::ready || s.canHoldServe())
    {
        if (powerBox.contains(p) || (s.phase != State::done && field))
        {
            if (s.phase==State::done) earned=0;
            s.launchOrReset();
            if (s.charging) s.setPointer (3);
        }
    }
    else if (s.phase == State::flying && field)
    {
        s.draggingBats = true;
        mouseDrag (e);
    }
}
void OrbitPinball::mouseDrag (const MouseEvent& e)
{
    if (table->draggingWindow) { table->drag.dragComponent(this,e,nullptr); return; }
    if (table->draggingBall)
    {
        const auto p = scenePoint (e.getPosition(), getWidth(), getHeight());
        if (e.mods.isRightButtonDown())
            table->pinPractice (inFieldBox (p) ? practicePoint (p) : table->ball);
        else if (e.mods.isLeftButtonDown() && inFieldBox (p))
            table->movePracticeDrag (practicePoint (p), double (e.eventTime.toMilliseconds()));
        repaint();
        return;
    }
    if (!table->draggingBats || !e.mods.isLeftButtonDown() || table->paused || table->phase!=State::flying) return;
    const auto p = scenePoint (e.getPosition(), getWidth(), getHeight());
    table->setPointer (p.y < 46 || p.x >= 785 ? 0 : (p.x < 380 ? 1 : 2));
}
void OrbitPinball::mouseUp (const MouseEvent& e)
{
    if (table->draggingBall)
    {
        const auto p = scenePoint (e.getPosition(), getWidth(), getHeight());
        const double ms = double (e.eventTime.toMilliseconds());
        if (inFieldBox (p)) table->movePracticeDrag (practicePoint (p), ms);
        table->endPracticeDrag (ms);
        repaint();
    }
    table->draggingWindow = table->draggingBats = false;
    table->setPointer (0);
}
void OrbitPinball::tick (double dt)
{
    auto& s=*table;
    readKeys();
    if (s.paused || s.phase==State::done || !(dt>0))
    {
        if (s.chrome.styleChanged()) repaint();
        return;
    }
    s.pendingTime += std::min (.075,dt);
    while (s.pendingTime>=stepTime)
    {
        s.pendingTime-=stepTime;
        if (s.stepInput())
        {
            s.clearKeys();
            repaint();
            if (!s.practice)
                if (auto finish=onFinish) finish(s.score);
            return;
        }
    }
    repaint();
}
void OrbitPinball::paint (Graphics& g)
{
    if (!backdrop.isValid())
    {
        backdrop=Image(Image::RGB,sceneWidth,sceneHeight,true);
        Graphics base(backdrop);
        cabinet::drawBase(base);
    }
    Graphics::ScopedSaveState clip(g);
    g.addTransform(AffineTransform::scale(float(getWidth())/sceneWidth,float(getHeight())/sceneHeight));
    const auto& s=*table;
    table->chrome.update(backdrop,s.paused,s.helpOpen,s.practice);
    g.drawImageAt(backdrop,0,0);
    {
        Graphics::ScopedSaveState field(g);
        if (s.shake.sq()>.01f)
        {
            g.reduceClipRegion(4,46,775,846);
            g.addTransform(AffineTransform::translation(s.shake.x,s.shake.y));
            g.drawImageAt(backdrop,0,0);
        }
        litField(g,s,backdrop);
    }
    cabinet::led(g,std::min(3,4-s.balls),1165,353);
    cabinet::led(g,1,859,444);
    cabinet::led(g,s.score,1166,444);
    const auto trip=pilotTrip(s,pilotCelebrating());
    int bodyHeight=53;
    pilotAccents(g,trip);
    if (pilotFrame)
    {
        Graphics::ScopedSaveState cockpit(g);
        if(trip.inCabin) g.reduceClipRegion(1014,181,94,85);
        // Crops are 40 x 40 even when the actual pet is only 11 pixels tall.
        // Fit the ink, including any hat, once per distinct cel.
        const auto image = pilotFrame(trip.pose);
        if (image != lastPilot)
        {
            lastPilot = image;
            RectangleList<int> mask;
            if (image.isValid()) image.createSolidAreaMask(mask,.2f);
            pilotPixels = mask.getBounds();
        }
        if (!pilotPixels.isEmpty())
        {
            const auto scale = std::min(76.f / float(pilotPixels.getWidth()),
                                        53.f / float(pilotPixels.getHeight()));
            const int w = roundToInt(scale*pilotPixels.getWidth());
            const int h = roundToInt(scale*pilotPixels.getHeight());
            bodyHeight=h;
            g.setOpacity(1.f);
            g.setImageResamplingQuality(Graphics::lowResamplingQuality);
            g.drawImage(image,roundToInt(trip.feet.x)-w/2,roundToInt(trip.feet.y)-h,w,h,pilotPixels.getX(),pilotPixels.getY(),
                        pilotPixels.getWidth(),pilotPixels.getHeight());
        }
        // Put the lip of the cockpit and the two sticks in front of the pilot.
        if(trip.inCabin)
        {
            g.drawImage(backdrop,1017,256,90,5,1017,256,90,5);
            g.drawImage(backdrop,1020,243,10,16,1020,243,10,16);
            g.drawImage(backdrop,1053,247,9,15,1053,247,9,15);
        }
    }
    drawDeliveryBall(g,s,trip,bodyHeight);
    const auto top=[&](const String& str,Colour col=violet){text(g,{821,527,362,91},str,col,31);};
    const auto row=[&](int i,const String& str, Colour col=violet,int size=23){
        text(g,{821,661+i*43,362,43},str,col,size);
    };
    if (s.helpOpen)
    {
        text(g,{818,521,368,48},zh("空格蓄力   松开发射"),ice,23);
        text(g,{818,569,368,48},zh("Z 和 /   挥板、切换灯位"),violet,22);
        row(0,zh("A、D 或左右键也能击球"));
        row(1,zh("X  左撞    .  右撞    ↑  底撞"));
        row(2,zh("连续猛撞会锁住挡板"),gold);
        row(3,zh("P 暂停    点击返回"),ice);
    }
    else if (s.paused)
    {
        top(zh("已暂停"));
        row(1,zh("P 或 F3 继续"),ice);
        row(2,zh("Esc 退出弹珠台"));
    }
    else if (s.inTunnel() && s.phase==State::flying)
    {
        const bool storing=s.track==Track::chargingTube;
        top(s.track==Track::intake ? zh("进入隧道") : storing ? zh("隧道蓄力") : zh("反向发射"),ice);
        if (storing)
        {
            const int bars=roundToInt(20*(1.f-s.tunnelWait/chargeSeconds));
            for(int i=0;i<20;++i)
            {
                g.setColour(i<bars ? ice : Colour(0xff211c37));
                g.fillRect(843+16*i,717,12,20);
            }
            row(2,zh("准备接球"),gold);
        }
        if(s.practice) row(3,zh("控球测试   F6 返回原局"),violet,19);
    }
    else if (s.practice)
    {
        static constexpr const char* names[] = {
            "鼠标控球", "撞球帽回弹", "落靶收起", "旋转拨片", "发射道银门",
            "星环转子", "吸球洞", "弹射胶条", "紫色高架", "灯门压杆", "翻转旗",
            "右侧隧道", "回球管口", "发射弹簧", "滚动", "短挡板", "高架撞球帽", "高台侧挡",
            "补给通道", "折跃通道", "短射回流" };
        const bool below=s.track==Track::free && s.ball.x<305 && s.ball.y>520 && s.ball.y<948;
        const bool hit=s.recent>0 && s.device==Device::sideBank && s.lastPlate>=0;
        const auto event=routeTitle(s);
        top(hit ? zh("侧挡  ")+String(s.lastPlate+1)+zh("  号") : event.isNotEmpty() ? event : below ? zh("高台下方") : s.track==Track::upper ? zh("高台弹跳")
            : s.track==Track::violet ? zh("紫色螺旋轨道")
            : s.track==Track::pocket ? zh("回球管口") : zh(names[s.recent>0 ? int(s.device) : 0]),gold);
        row(0,s.outlet>=0 ? zh("滑向出球口") : s.kickSide>=0 ? zh("槽底回射中") : s.draggingBall ? zh("拖动中") : s.pinned ? zh("已定球") : s.flightTask ?
            zh("剩余 ")+String(int(std::ceil(s.missionTime)))+zh(" 秒") : zh("自由滚动"),ice);
        row(1,(s.selectedTask || s.flightTask) ? taskText(s) : zh("左键拖球   松开可甩球"));
        row(2,s.selectedTask ? zh("进入紫色螺旋轨道接任务") : zh("右键定球   F6 返回原局"));
        row(3,below ? zh("从紫桥右下入口上台") : zh("左侧 ")+zh(s.kickMask&1 ? "就绪" : "已用")
            +zh("     右侧 ")+zh(s.kickMask&2 ? "就绪" : "已用"),ice,19);
    }
    else if (s.phase==State::done)
    {
        top(zh("本局结束"),gold);
        row(0,zh("完成任务  ")+String(s.transfers)+zh(" 次"));
        row(1,zh("获得金币  +")+String(earned),gold);
        row(2,zh("钱包  ")+String(coins),ice);
        row(3,zh("回车再玩一局"));
    }
    else if (s.phase==State::lost)
    {
        top(s.saved?zh("护盾救球"):s.balls?zh("下一球"):zh("最后一球"),s.saved?ice:violet);
        row(1,s.saved?zh("自动重新发射"):zh("剩余 ")+String(s.balls)+zh(" 球"));
    }
    else if (s.phase==State::ready)
    {
        // Keep both black windows quiet on the very first ball.
        if (s.autoServe) top(zh("自动发射中"),ice);
        else if (s.charging || s.balls<3)
        {
            top(s.charging?zh("松开发射"):zh("按空格蓄力"));
            for(int i=0;i<24;++i)
            {
                const bool lit = float(i)<s.power*24.f;
                g.setColour(lit ? (i>=10 && i<=13 ? gold:violet) : Colour(0xff2f2449));
                g.fillRect(836+i*14,701,10,32);
            }
            row(2,s.charging && s.power<weakPull ? zh("轻点会退回发射杆") :
                  s.charging && s.power<.23f ? zh("轻拉从银门回流") : zh("半力瞄准中间灯门"),gold);
            row(3,zh("Z 和 / 控制两侧挡板"),ice,20);
        }
    }
    else if (s.tilted)
    {
        top("T I L T",red);
        row(1,zh("撞台过猛"),red);
        row(2,zh("本球挡板已锁定"));
    }
    else
    {
        String info=routeTitle(s);
        if (s.messageTime>0 && (info.isEmpty() || s.message==Call::warning))
            switch (s.message)
            {
                case Call::precision: info=zh("精准发射");break;
                case Call::orbitBonus: info=zh("隧道回射");break;
                case Call::relay: info=zh("进入紫色高架");break;
                case Call::mission: info=zh("通讯接通！");break;
                case Call::online: info=zh("三灯全亮！");break;
                case Call::warning: info=zh("小心倾斜！");break;
                default: break;
            }
        if (info.isNotEmpty()) top(info,s.message==Call::warning ? red : gold);
        else if (s.awardTime>0) top("+"+String(s.lastAward));
        else if (!s.onField) top(zh("飞船出发"),ice);
        else top(zh("积分倍率  × ")+String(s.factor));
        if (s.flightTask)
        {
            row(0,taskText(s),ice);
            row(1,String(int(std::ceil(s.missionTime)))+zh(" 秒"),gold);
            row(2,zh("穿过左侧补给道可延时"),violet,20);
        }
        else if (s.selectedTask)
        {
            row(0,taskText(s),gold);
            row(1,zh("上紫色螺旋轨道"),ice);
            row(2,zh("接下任务"));
        }
        else if (s.missionTime>0)
        {
            row(0,zh("接通太空信标"),ice,25);
            row(1,zh("击中闪金光的撞球"),gold);
            row(2,String(int(std::ceil(s.missionTime)))+zh(" 秒"),ice);
        }
        else if ((s.steps/1100)%2==0)
        {
            row(0,zh("击中高台侧靶或中间黄靶"),ice);
            row(1,zh("选择飞行任务"),gold);
            row(2,zh("再上紫桥出发"));
        }
        else
        {
            row(0,zh("点亮上方三盏灯"),ice);
            for (int i=0;i<3;++i) lamp(g,{950.f+i*52,725},10,gold,(s.mask & (1<<i))!=0);
            row(2,zh("挥板可以切换灯位"),violet,21);
        }
        if (s.kickSide>=0) row(3,zh("复活发射"),gold,20);
        else if (s.saver>0) row(3,zh("护盾  ")+String(int(std::ceil(s.saver)))+" s",ice,20);
        else row(3,zh("X   .   ↑    轻撞球台"),ice,20);
    }
}

juce::String OrbitPinball::selfTest()
{
    auto& s=*table;
    const int previousEarned=earned;
    auto reset=[&](juce::String result)
    {
        table=std::make_unique<Table>();
        earned=previousEarned;
        repaint();
        return result;
    };
    auto frame=[&](const char* name){if(onTestFrame)onTestFrame(name);};
    auto flying=[](Machine& m,Vec ball,Vec velocity={})
    {
        m.phase=State::flying;
        m.onField=true;
        m.ball=ball;
        m.velocity=velocity;
    };
    if (scenePoint({190,23},620,448)!=Point<int>{380,46} || scenePoint({620,0},620,448).x!=-1)
        return reset("FAIL scaled input");
    frame("ready");
    {
        // Run both palettes on the same cabinet, without publishing test
        // colours to the editor or changing its saved theme / custom slots.
        const auto original=PinkXP::face;
        {
            const juce::UICallbackContext::Scope isolated(PinkXP::createInstanceStyle());
            PinkXP::applyTheme(PinkXP::ThemeId::blackPink);
            frame("theme-blackpink");
            if (onTestFrame)
            {
                const auto title=backdrop.getPixelAt(763,14);
                const auto field=backdrop.getPixelAt(315,254);
                if (backdrop.getPixelAt(763,34)!=PinkXP::face)
                    return reset("FAIL pinball dark menu");
                s.toggleHelp();
                PinkXP::applyTheme(PinkXP::ThemeId::matchaSoda);
                frame("theme-matcha");
                if (backdrop.getPixelAt(763,34)!=PinkXP::face || backdrop.getPixelAt(763,14)==title
                    || backdrop.getPixelAt(315,254)!=field || !s.paused || !s.helpOpen)
                    return reset("FAIL pinball live theme");
                s.toggleHelp();
            }
        }
        if (PinkXP::face!=original) return reset("FAIL pinball theme restore");
    }
#define ORBIT_UPPER_TEST
#include "OrbitUpper.inc"
#undef ORBIT_UPPER_TEST
#define ORBIT_LOWER_TEST
#include "OrbitLower.inc"
#undef ORBIT_LOWER_TEST
#include "OrbitRouteTests.inc"
#include "OrbitMechanismTests.inc"
#include "OrbitDeliveryTests.inc"
    // A deliberate catch may last longer than either anti-stall timeout.
    // Release with the actual keyboard path, then shoot at two distinct
    // points on the rubber. With no second key press the ball must drain.
    for (int i=0;i<2;++i)
    {
        Table hold;
        const int key=i ? '/' : 'Z';
        flying(hold,{i?688.f:440.f,1140},{0,150});
        hold.arms[i]=1;
        hold.pressKey(key);
        const auto view=[&](const Table& t,const char* left,const char* right)
        {
            static_cast<Machine&>(s)=t;
            frame(i ? right:left);
        };
        for(int j=0;j<1200;++j) hold.stepInput();
        if(hold.phase!=State::flying || hold.arms[i]!=1 || hold.ball.y<1175 ||
           hold.idle>0 || hold.stallAge>0 || length(hold.velocity)>25)
            return reset("FAIL long catch "+String(i));
        view(hold,"hold-l","hold-r");
        hold.releaseKey(key);
        float lastVx=0;
        const Vec rest=hold.ball;
        for(int j=1;j<=440 && hold.phase==State::flying;++j)
        {
            hold.stepInput();
            if(j==1 && (hold.velocity.y < -20 || std::abs(hold.velocity.x)>25))
                return reset("FAIL release impulse "+String(i));
            if(hold.ball.y<rest.y-.5f || hold.velocity.y < -65)
                return reset("FAIL uncommanded launch "+String(i));
            if(j==38) view(hold,"release-l","release-r");
            if(j==105) view(hold,"roll-l","roll-r");
            if(j!=124 && j!=205) continue;
            if(j==205) view(hold,"tip-l","tip-r");
            Table shot;
            static_cast<Machine&>(shot)=hold;
            shot.pressKey(key);
            for(int k=0;k<30;++k) shot.stepInput();
            const float inward=(i ? -1.f : 1.f)*shot.velocity.x;
            if(shot.velocity.y>-850 || inward<lastVx+130 || (j==205 && inward<950))
                return reset("FAIL aimed shot "+String(i));
            lastVx=inward;
            if(j==205) view(shot,"shoot-l","shoot-r");
        }
        if(hold.phase!=State::lost || hold.balls!=2 || lastVx<950)
            return reset("FAIL free roll to drain "+String(i));
        static_cast<Machine&>(s)=Machine{};
    }
    {
        s.score=1234;
        s.togglePractice();
        if (!s.practice || !s.pinned || s.score) return reset("FAIL practice isolation");
        s.pinPractice({511,302});
        for (int i=0;i<22;++i)s.stepInput();
        frame("press");
        if (s.cap[1]<.5f || s.ball.x!=511.f) return reset("FAIL pinned cap");
        s.startPracticeDrag({400,330},100.);
        s.movePracticeDrag({438,295},146.);
        s.endPracticeDrag(150.);
        if(s.pinned || s.velocity.x<0 || s.velocity.y>=0) return reset("FAIL flick");
        s.pinPractice({799,641});s.pinPractice({919,787});s.pinPractice({342,955});
        s.pinPractice({566,852});s.pinPractice({192,619});s.pinPractice({572,209});
        s.pinPractice({396,504});
        if (s.track!=Track::free) return reset("FAIL midspan pin");
        for(int i=0;i<37;++i)s.stepInput();
        if(!s.gateLift || !s.spinner || !s.slingHit[0] || !s.rotor || s.pins[0] || !s.gateHit[1])
            return reset("FAIL moving parts");
        frame("switches");
        s.pinPractice({400,380});
        s.practicePlace({394,498},true);
        if(s.track!=Track::free) return reset("FAIL underpass");
        frame("underpass");
        s.pinPractice({343,285});
        s.practiceFire({});
        for(int i=0;i<99;++i)s.stepInput();
        frame("iris");
        if (s.sinkTime<.5f || s.sinkTime>.7f) return reset("FAIL sink capture");
        for(int i=0;i<164;++i)s.stepInput();
        frame("well-exit");
        if (s.velocity.y<=0 || s.sinkTime>0) return reset("FAIL sink exit");
        s.startPracticeDrag({570,1010},1000.);
        s.movePracticeDrag({540,1090},1050.);
        s.endPracticeDrag(1200.);
        if (s.velocity.sq())return reset("FAIL drop");
        s.ball={564,1367}; s.velocity={0,1200};s.stepInput();
        if (!s.pinned || s.balls!=3 || s.phase!=State::flying) return reset("FAIL practice drain");
        s.togglePractice();
        if (s.practice || s.score!=1234 || s.phase!=State::ready || s.paused) return reset("FAIL resume");
        s.score=0;
    }
    // Entry geometry and all switch layers must agree for a free
    // flight, a manually placed ball, and a fast drag between frames.
    {
        Machine ground;
        ground.practice=true;
        ground.practicePlace({396,504},false);
        ground.practiceFire({});
        ground.advance(false,false);
        if(ground.track!=Track::free) return reset("FAIL midspan drop");
        for(Vec point : {Vec{186,616},Vec{157,692},Vec{263,719},Vec{190,765},Vec{205,924}})
        {
            ground.practicePlace(point,false);
            ground.practiceFire({});
            ground.advance(false,false);
            if (ground.track!=Track::free || ground.cap[4] || ground.cap[5] || ground.cap[6]
                || ground.pins[0] || ground.pins[1] || ground.pins[2] || ground.transit || ground.score)
                return reset("FAIL ground layer leak");
        }
        ground.practicePlace({200,504},false);
        ground.practicePlace({192,937},true);
        if(ground.track!=Track::free || ground.cap[6] || ground.pins[0] || ground.transit)
            return reset("FAIL swept ground leak");
        Machine side;
        flying(side,{480,590},{-1150,80});
        for(int i=0;i<30;++i)side.advance(false,false);
        if(side.track!=Track::free) return reset("FAIL side capture");
        s.togglePractice();
        s.startPracticeDrag({466,665},0);
        s.movePracticeDrag({418,555},70);
        if(s.track!=Track::violet || s.draggingBall || s.pinned) return reset("FAIL ramp handoff");
        int struck=0;
        bool high=false, peg=false;
        for(int i=0;i<1700 && s.track!=Track::free;++i)
        {
            s.stepInput();
            if(s.track==Track::upper)
            {
                for(int k=0;k<3;++k)if(s.cap[4+k]>0) struck|=1<<k;
                peg|=s.pins[0]>0 || s.pins[1]>0 || s.pins[2]>0;
                if(!high && struck) {frame("upper");high=true;}
            }
        }
        if(!high || !struck || !peg || s.transit<=0 || s.track!=Track::free || s.ball.y<920)
            return reset("FAIL upper exit");
        s.pinPractice({305,710});
        s.practiceFire({});
        if(s.track!=Track::free) return reset("FAIL high latch");
        s.togglePractice();

        Machine tube;
        flying(tube,{724,548},{650,-1220});
        for(int i=0;i<300 && tube.track!=Track::chargingTube;++i) tube.advance(false,false);
        if(tube.track!=Track::chargingTube || tube.velocity.sq()>0) return reset("FAIL tunnel entry");
        const Vec parked=tube.ball;
        tube.saver=2;
        tube.missionTime=3;
        for(int i=0;i<300;++i) tube.advance(true,false);
        if(tube.track!=Track::chargingTube || (tube.ball-parked).sq()>0 || tube.saver!=2 || tube.missionTime!=3)
            return reset("FAIL tunnel hold");
        static_cast<Machine&>(s)=tube;
        frame("tunnel-hold");
        for(int i=0;i<200 && tube.track!=Track::free;++i) tube.advance(false,false);
        if(tube.track!=Track::free || tube.velocity.y<900 || tube.velocity.x>-400 || tube.score!=325)
            return reset("FAIL tunnel kick");
        for(int i=0;i<24;++i)tube.advance(false,false);
        if(tube.inTunnel() || tube.ball.y<505 || tube.score!=325) return reset("FAIL tunnel recapture");
        static_cast<Machine&>(s)=tube;
        frame("tunnel-out");
        static_cast<Machine&>(s)=Machine{};
        for(int j=0;j<4;++j)
        {
            constexpr float moments[] {0.f,.78f,.52f,.21f};
            for (float& c:s.cap)c=moments[j];
            frame(j==0 ? "caps-rest" : j==1 ? "caps-pressed" : j==2 ? "caps-bounce" : "caps-return");
        }
        static_cast<Machine&>(s)=Machine{};
    }
    // Fire at every row of the painted bank including both joins. The ball
    // must reverse on the very first contact without activating the blue deck.
    for(int y=681;y<=781;++y)
    for(float speed : {590.f,1450.f,2580.f})
    for(float slope : {-.32f,0.f,.32f})
    {
        Machine target;
        const float x=bank.a.x-(y-680)*12.f/102;
        flying(target,{x+30,y-6*slope},{-speed,speed*slope});
        for(int j=0;j<32 && target.lastPlate<0;++j) target.advance(false,false);
        if(target.lastPlate<0 || target.velocity.x<=0 || target.track!=Track::free ||
           target.score!=100 || target.cap[4] || target.cap[5] || target.cap[6])
            return reset("FAIL side bank y="+String(y));
    }
    for(int i=0;i<3;++i)
    {
        const Vec c=bank.a+(bank.b-bank.a)*((i+.5f)/3.f);
        Table sim;
        sim.togglePractice();
        sim.startPracticeDrag(c+Vec{135,0},0);
        sim.movePracticeDrag(c-Vec{85,0},55);
        if(sim.lastPlate!=i || sim.ball.x<c.x+22 || sim.track!=Track::free)
            return reset("FAIL drag through side bank");
        sim.endPracticeDrag(160);
        if(sim.pinned || sim.velocity.x<300) return reset("FAIL held side bank");
        sim.pinPractice(c);
        sim.practiceFire({});
        if(sim.velocity.x<=0 || sim.lastPlate!=i) return reset("FAIL direct plate release");
        for(int j=0;j<25;++j)sim.stepInput();
        static_cast<Machine&>(s)=sim;
        frame(i==0?"plate-top":i==1?"plate-middle":"plate-bottom");
    }
    static_cast<Machine&>(s)=Machine{};
    if (pilotCelebrating()) return reset("FAIL pilot idle");
    const auto before = getBounds();
    setSize(930,672);
    frame("small");
    setBounds(before);
    s.toggleHelp();
    frame("help");
    s.toggleHelp();
    s.pressKey(KeyPress::spaceKey);
    for(int j=0;j<120;++j)s.stepInput();
    if(std::abs(s.power-.5f)>.01f || s.ball.y<1220) return reset("FAIL plunger");
    frame("charge");
    s.releaseKey(KeyPress::spaceKey);
    if(s.phase!=State::flying || s.track!=Track::launch)return reset("FAIL launch");
    for(int j=0;j<1200 && !s.onField;++j)s.stepInput();
    if(!s.onField || s.saver!=5 || s.ball.y>=165)return reset("FAIL shooter shield");
    for(int j=0;j<60 && !s.mask;++j)s.stepInput();
    if (s.mask!=2 || s.score!=1000 || !pilotCelebrating()) return reset("FAIL precision");
    frame("precision");
    s.light(0);
    s.light(2);
    if (s.factor!=2 || s.missionTime<=0 || s.mask) return reset("FAIL light gates");
    s.ball={545,778};
    s.velocity={0,720};
    s.pressKey('Z');
    for(int i=0;i<25;++i)s.stepInput();
    frame("play");
    s.releaseKey('Z');
    s.switchPause();frame("pause");s.switchPause();
    s.ball={511,368};s.velocity={0,-750};
    s.stepInput();
    if (s.velocity.y<=0 || s.transfers!=1 || s.missionTime>0) return reset("FAIL beacon");
    frame("relay");
    for(int side=0;side<2;++side)
    {
        Table test;
        flying(test,{side ? 628.f:500.f,1168},{0,810});
        test.mask=1;
        test.pressKey(side ? '/':'Z');
        test.pressKey(side ? 'D':'A');
        test.setPointer(side+1);
        test.releaseKey(side ? '/':'Z');
        test.releaseKey(side ? 'D':'A');
        test.setPointer(0);
        for(int j=0;j<24;++j)test.stepInput();
        if(test.mask!=(side?2:4) || test.arms[side]!=1.f || test.velocity.y>=-500.f)
            return reset("FAIL stroke");
        for(int j=0;j<40;++j)test.stepInput();
        if(test.arms[side]>0)return reset("FAIL retract");
    }
    {
        Table t;
        flying(t,{564,1100},{0,1010});
        for(int i=0;i<200 && t.phase==State::flying;++i)t.advance(true,true);
        if(t.phase!=State::lost || t.balls!=2)return reset("FAIL centre drain");
    }
    {
        Table t;
        flying(t,{570,830});
        t.pressKey('X');t.pressKey('X');
        if (t.heat>.5f || t.velocity.x>=0) return reset("FAIL nudge edge");
        t.pressKey('.');t.pressKey(KeyPress::upKey);
        if(!t.tilted || t.saver>0)return reset("FAIL tilt");
        t.pressKey(KeyPress::F3Key);t.pressKey(KeyPress::F3Key);
        if(!t.paused)return reset("FAIL pause");
        t.toggleHelp();t.toggleHelp();
        if(!t.paused)return reset("FAIL help");
    }
    {
        Machine m;
        flying(m,{564,1367},{0,860});m.saver=1;
        m.advance(false,false);
        if(!m.saved || m.balls!=3)return reset("FAIL shield");
        for(int i=0;i<1300 && !(m.phase==State::flying && m.onField);++i)m.advance(false,false);
        if (!m.onField || m.phase!=State::flying || m.canSave || m.saver>0)return reset("FAIL re-serve");
    }
    int finishes=0;
    for(int n=0;n<3;++n)
    {
        if(n>0){ s.launchOrReset(); s.release(); }
        s.track=Track::free;
        s.ball={564,1367}; s.velocity={0,660}; s.saver=0;
        for(int j=0;j<800;++j)finishes+=s.advance(false,false)?1:0;
        if (s.balls!=2-n) return reset("FAIL drain");
    }
    if(finishes!=1 || s.phase!=State::done || s.score<=0) return reset("FAIL finish");
    earned=2+std::min(8,s.score/2500);
    frame("finish");
    s.launchOrReset();
    if(s.score!=0 || s.phase!=State::ready || s.balls!=3)return reset("FAIL replay");
    bool gotBridge=false;
    for(int n=0;n<=240;++n)
    {
        Machine m;
        m.charging=true;
        for(int i=0;i<n;++i)m.advance(false,false);
        m.release();
        if(m.charge<weakPull)
        {
            for(int i=0;i<1400 && m.phase==State::flying;++i)m.advance(false,false);
            if(m.phase!=State::ready || m.balls!=3 || m.score || m.onField ||
               (m.ball-launchHome).sq()>.001f || m.gateTimer>0)
                return reset("FAIL short rollback "+String(n));
            m.charging=true;m.power=.5f;m.release();
        }
        for(int i=0;i<18000 && m.phase==State::flying;++i)
        {
            m.advance(false,false);
            if(!std::isfinite(m.ball.x+m.ball.y) || m.ball.x<35 || m.ball.x>1080 || m.ball.y<30)
                return reset("FAIL out of bounds "+String(n));
            if(!gotBridge && m.track==Track::violet && m.segment==5)
            {
                static_cast<Machine&>(s)=m;
                frame("bridge");
                gotBridge=true;
            }
        }
        if(m.phase!=State::lost || !m.onField || !m.score)
            return reset("FAIL passive return "+String(n));
    }
    if(!gotBridge)return reset("FAIL ramp");
    return reset("PASS 909 side-bank shots seam drag release tunnel-charge-eject ground-isolation upper-bounces exit practice sweep pin flick drop isolated-resume sink caps gates rotor slings 241 launches both-ramps lanes skill-shot lamp-rotation beacon nudge tilt stroke hold long-catch gravity-release aimed-reflip centre-drain auto-serve finish-once reset scale | 15 top targets 5 return switches kickbacks 3 tasks 3 warp ports short-serve fuel-both-ways deck-upgrade spinner | 12 red switches, bidirectional white flags, 2 recessed plungers and hinged drain covers, 3 ejection lights | 101 gate clearances, weak return and relaunch, moving bat, vane and rubber against pinned marble");
}
}
#endif
