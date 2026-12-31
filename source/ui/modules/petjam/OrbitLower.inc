// Ground-floor rollovers, return lanes and two bottom kickback assemblies.
// The five black slots are flush with the table. Only the rails around them
// obstruct a shot. Leave the approaches above the red dividers open so a
// ball in play can actually reach either outlane from the middle of the table.
#if defined(ORBIT_LOWER_STATE)
    static constexpr Rail lowerRails[] {
        {gateBottom,{966,960}},{{966,960},{992,1205}},
        {{992,1205},{923,1205}},{{923,1205},{918,1168}},
        {{918,1168},{816,1287}},{{816,1287},{816,1400}},
        {{66,1217},{124,1217}},{{124,1217},{145,1112}},
        {{145,1112},{329,1271}},{{329,1271},{329,1400}},
        {{251,899},{242,975}},
        // Finish both return guides the same distance from their bat pivots.
        // The white stripe extends a few pixels past the rounded stop.
        {{173,1017},{385,1185}},{{907,1061},{743,1185}}
    };
    static constexpr Rail divider[] {{{188,897},{173,1017}},{{892,901},{907,1061}}};
    static constexpr Vec lowerSlots[] {{156,963},{225,963},{290,963},{850,963},{919,963}};
    static constexpr Vec lowerLights[] {{163,911},{223,1016},{294,911},{845,911},{912,911}};
    // Each new ball starts with two one-shot relaunchers. A shield re-serve
    // preserves spent sides. Only the red side banks or a task bonus can reload.
    int kickMask=3, starCharges=0, lowerEvent=0, lowerSlot=-1;
    float lowerNotice=0, slotHit[5]{}, kickTime[2]{}, starFlash=0;
    bool inStar=false;
    int kickSide=-1, outlet=-1;
    Vec kickEntry{};
    // Each outlane has one rigid diverter. Its lower hinge never moves.
    // Upright it seals the drain. Down it seals the plunger instead.
    static constexpr float kickDuration=.70f, kickHold=.19f, kickFire=.255f;
    static constexpr Rail plates[] {{{89,1068},{148,1114}},{{979,1119},{918,1168}}};
    static constexpr Vec sockets[] {{102,1174},{948,1167}};
    static constexpr Vec spill[2][4] {
        {{148,1087},{337,1240},{390,1286},{415,1380}},
        {{918,1141},{803,1233},{748,1285},{720,1380}}
    };
    static constexpr Vec leftFeed[] {{119,1088},{142,968},{155,925},{165,895},{172,874},
                                     {188,866},{225,868},{266,869},{299,864},{333,844}};
    static constexpr Vec rightFeed[] {{945,1060},{939,965},{927,907},{910,864},{890,848},{860,845},{833,835},{800,808}};
    float coverDrop(int side) const
    {
        // Return the same plate to the drain side while changing balls.
        // A shield return does not restore a spent launcher.
        if(phase==State::lost && !saved && balls>0 && lostTime<.24f &&
           (tilted || !(kickMask&(1<<side)))) return std::max(0.f,lostTime/.24f);
        if(tilted) return 1.f;
        if(kickMask&(1<<side)) return 0.f;
        // The returning marble must clear the entire mouth before it closes.
        return std::clamp((kickDuration-kickTime[side]-.405f)/.24f,0.f,1.f);
    }
    static Rail coverPose(int side,float t)
    {
        const Rail seat=plates[side];
        if(t>=1.f) return seat;
        // At rest the free end meets a short fixed shoe on the divider.
        const Vec span=seat.a-seat.b;
        const Vec rest=divider[side].b-seat.b;
        if(t<=0) return {seat.b+unit(rest)*length(span),seat.b};
        const float fall=std::min(t/.75f,1.f);
        const float bounce=std::max(0.f,4.f*t-3.f);
        const float lift=(1-fall)*(1+.60f*fall)+.24f*bounce*(1-bounce);
        const float closed=std::atan2(std::abs(span.x),-span.y);
        const float parked=-std::atan2(std::abs(rest.x),-rest.y);
        const float angle=closed+(parked-closed)*lift;
        const Vec arm{(side ? 1.f : -1.f)*std::sin(angle),-std::cos(angle)};
        return {seat.b+arm*length(span),seat.b};
    }
    static Rail shoe(int side)
    {
        return {divider[side].b,coverPose(side,0).a};
    }
    static bool pastHinge(int side,float x)
    {
        return side ? x<plates[side].b.x : x>plates[side].b.x;
    }
    float stopY(int side,float x) const
    {
        if(coverDrop(side)<1.f) return sockets[side].y;
        // Continue the closed blade onto the apron. A glancing shot can
        // clear the hinge without ever landing on the metal itself.
        const auto& path=spill[side];
        const Vec a=pastHinge(side,x) ? path[1] : plates[side].a-Vec{0,27};
        const Vec b=path[0];
        return a.y+(x-a.x)*(b.y-a.y)/(b.x-a.x);
    }
    static float strokeOffset(float elapsed)
    {
        if(elapsed<kickHold) return 7.f*std::min(1.f,elapsed/.09f);
        if(elapsed<kickFire)
        {
            const float u=(elapsed-kickHold)/(kickFire-kickHold);
            return 7.f-34.f*u*u;
        }
        const float u=std::clamp((elapsed-kickFire)/.19f,0.f,1.f);
        return -27.f*(1-u)*(1-u);
    }
    void lowerDecay()
    {
        const auto tick=[](float& time) { time=std::max(0.f,time-stepTime); };
        tick(lowerNotice);
        tick(starFlash);
        for (auto& time:slotHit) tick(time);
        for (auto& time:kickTime) tick(time);
        if (phase!=State::flying || tilted)
        {
            inStar=false;
            lowerSlot=-1;
            if (!saved || tilted) starCharges=0;
        }
    }
    int sideStop(Vec p) const
    {
        if(!onField || p.y<1000 || p.y>1255) return -1;
        const int i=p.x<=spill[0][1].x ? 0 : p.x>=spill[1][1].x && p.x<992 ? 1 : -1;
        if(i<0 || (coverDrop(i)<1.f && pastHinge(i,p.x))) return -1;
        return p.y>=stopY(i,p.x)-.05f ? i:-1;
    }
    void catchKick(int side)
    {
        ball.y=stopY(side,ball.x);
        if(tilted || !(kickMask&(1<<side)))
        {
            // In the spent state the low cover is part of the drain ramp.
            // Preserve tangential speed, then let gravity carry the marble
            // along the apron below the flipper, not through the plunger.
            outlet=side;
            segment=pastHinge(side,ball.x) ? 1 : 0;
            const Vec tangent=segment ? unit(spill[side][1]-spill[side][0])
                                      : unit(plates[side].b-plates[side].a);
            speed=std::clamp(velocity.dot(tangent),115.f,920.f);
            velocity=tangent*speed;
            return;
        }
        kickSide=side;
        kickMask&=~(1<<side);
        kickTime[side]=kickDuration;
        kickEntry=ball;
        velocity={};
        segment=0;
        lowerSignal(3+side);
        points(300);
    }
    void stepOutlet()
    {
        speed=std::min(1610.f,speed+1060.f*flightStep);
        if(travel(spill[outlet]))
        {
            outlet=-1;
            drain();
        }
    }
    void stepKick()
    {
        const int side=kickSide;
        const float t=kickDuration-kickTime[side];
        if(t<kickFire)
        {
            const float u=std::min(t/.1f,1.f);
            ball=kickEntry+(sockets[side]-kickEntry)*(u*(2-u))+Vec{0,strokeOffset(t)};
            return;
        }
        // Follow the actual narrow chute, rounding the top of the fixed
        // divider. Only then release the marble back into live collisions.
        speed=1460.f;
        if(side ? travel(rightFeed):travel(leftFeed))
        {
            velocity=side ? Vec{-925,-1320}:Vec{975,-1290};
            kickSide=-1;
            lowerSignal(3+side);
        }
    }
    void lowerSignal (int event)
    {
        lowerEvent=event;
        lowerNotice=1.3f;
    }
    void lowerSwitches (Vec p)
    {
        if (!onField || tilted) return;
        // The centre rotor lies level with the floor. A pass through its
        // blades charges a third of the amber ring. The outer blue ring
        // already shows remaining protection, so avoid spending it twice.
        const Vec offset=p-hub;
        const float radius=offset.x*offset.x+1.65f*offset.y*offset.y;
        if (radius>102*102) inStar=false;
        if (!inStar && radius<56*56)
        {
            inStar=true;
            rotor=1;
            note(Device::rotor);
            starFlash=.55f;
            if (++starCharges==3)
            {
                starCharges=0;
                saver=std::max(saver,5.f);
                points(500);
                lowerSignal(5);
            }
            else { points(100); lowerSignal(8); }
        }
        if (p.y<934 || p.y>992) lowerSlot=-1;
        if (p.y>=944 && p.y<=982)
        {
            for (int i=0;i<5;++i)
            {
                if (std::abs(p.x-lowerSlots[i].x)>30 || lowerSlot==i) continue;
                lowerSlot=i;
                if (slotHit[i]>.16f) break;
                slotHit[i]=.38f;
                note(Device::switches);
                const bool outer=i==0 || i==4;
                points(outer ? 75 : 100);
                lowerSignal(outer ? 7 : 6);
                break;
            }
        }
    }
    // A fast diagonal shot can go straight through the open drain before
    // reaching the sloping blade. Continue from the crossing, never pull
    // the ball back to the hinge or let it emerge behind a flipper.
    bool throughDrain(int side,Vec from)
    {
        const Rail mouth=coverPose(side,0);
        const Vec span=mouth.a-mouth.b;
        const Vec inward=Vec{-span.y,span.x}*(side ? -1.f:1.f);
        const float d0=(from-mouth.b).dot(inward),d1=(ball-mouth.b).dot(inward);
        if(d0>0 || d1<=0) return false;
        const Vec at=from+(ball-from)*(-d0/(d1-d0));
        const float along=(at-mouth.b).dot(span);
        if(along<0 || along>span.sq()) return false;
        outlet=side;
        segment=1;
        const Vec tangent=unit(spill[side][1]-ball);
        speed=std::clamp(velocity.dot(tangent),115.f,920.f);
        velocity=tangent*speed;
        return true;
    }
    void lowerContact(Vec from)
    {
        if (ball.y>750)
        {
            for (const auto& r:lowerRails) wall(r);
            for (int i=0;i<2;++i)
            {
                wall(divider[i]);
                wall(shoe(i));
                const float t=coverDrop(i);
                if(t<1.f) bounce(closest(ball,coverPose(i,t)),5,.62f);
                else if(onField && ball.y>1000 && throughDrain(i,from)) return;
            }
        }
        lowerSwitches(ball);
        if(const int side=sideStop(ball);side>=0 && velocity.y>=0) catchKick(side);
    }
    bool lowerDrag (Vec& p,Vec from,bool direct)
    {
        // A direct F6 placement below a spent gate belongs on its top
        // edge. Clamp it before the recess walls could push it underneath.
        if(const int i=sideStop(p);i>=0 && coverDrop(i)>=1.f)
        {
            p.y=stopY(i,p.x);
            return true;
        }
        const auto block=[&](Rail r,float width=3.f)
        {
            const Vec c=closest(p,r);
            if ((p-c).sq()>=(ballR+width)*(ballR+width)) return false;
            Vec normal=p-c;
            if (normal.sq()<.001f) normal=direct ? Vec{1,0} : from-c;
            p=c+unit(normal)*(ballR+width+.04f);
            return true;
        };
        if (p.y>750)
        {
            for (const auto& r:lowerRails) if (block(r)) return true;
            for (int i=0;i<2;++i)
            {
                if(block(divider[i]) || block(shoe(i))) return true;
                const float t=coverDrop(i);
                if(t<1.f && block(coverPose(i,t),5.f)) return true;
            }
        }
        if(const int side=sideStop(p);side>=0)
        {
            p.y=stopY(side,p.x);
            return true;
        }
        lowerSwitches(p);
        return false;
    }
#elif defined(ORBIT_LOWER_DRAW)
    if (s.onField && (s.phase==State::flying || s.phase==State::lost))
    {
        const bool guard=s.phase==State::lost ? s.saved : s.saver>0 && !s.tilted;
        lamp(g,{564,1267},16,gold,guard);
        lamp(g,{564,1326},9,ice,guard && (s.steps/45)%2);
        // The red cross is a warning light, not a bumper on the ball path.
        const Colour cross=guard ? Colour(0xff491222) : Colour(0xffff2810);
        stroke(g,{{345,835},{371,861}},13,cross);
        stroke(g,{{345,861},{371,835}},13,cross);
    }
    for (int i=0;i<5;++i)
    {
        const Vec p=s.lowerSlots[i];
        const bool outer=i==0 || i==4;
        const bool armed=(s.kickMask & (i>=3 ? 2 : 1))!=0;
        const float t=s.slotHit[i];
        lamp(g,s.lowerLights[i],10,outer ? ice : gold,t>0 || (outer && armed));
        const Vec tilt{i>=3 ? 2.f : -2.f,17};
        const Vec tip=p+tilt*std::clamp(1.f-std::abs(t-.28f)*8.f,-.7f,.9f);
        stroke(g,{p-tilt,p+tilt},15,Colour(0xff14101f));
        stroke(g,{p+tilt,tip},5,Colour(0xffada196));
        stroke(g,{tip-Vec{4,0},tip+Vec{4,0}},4,ice);
    }
    // The open chute exposes the spring-loaded floor until the first save.
    for(int i=0;i<2;++i)
    {
        const Vec socket=s.sockets[i];
        const Vec pivot=i ? Vec{826,1186} : Vec{302,1185};
        const float elapsed=s.kickDuration-s.kickTime[i];
        const bool armed=!s.tilted && (s.kickMask&(1<<i));
        const bool pushing=elapsed>=s.kickHold && elapsed<s.kickFire+.055f;
        const auto bar=[&](Vec a,Vec b,float width,float offset,Colour colour){
            const Vec dy{0,offset};stroke(g,{a+dy,b+dy},width,colour);
        };
        const float drop=s.coverDrop(i);
        lamp(g,pivot,8,gold,armed || pushing);
        const float floor=i ? 1210.f:1218.f;
        const Vec piston=socket+Vec{0,17+s.strokeOffset(elapsed)};
        const Vec root{socket.x,floor-2};
        // A short metal plunger, with a spring and a separate fixed seat.
        const auto edge=Vec{17,0};
        bar(root-edge,root+edge,6,-1,Colour(0xff252131));
        bar(root,piston,17,0,Colour(0xff292330));
        for(int k=0;k<5;++k)
        {
            const Vec p=piston+(root-piston)*((k+.45f)/5.f);
            bar(p-Vec{8,-1},p+Vec{8,-1},3,0,Colour(0xff948c82));
            bar(p-Vec{3,-1},p+Vec{4,0},1.6f,0,Colour(0xffede3cf));
        }
        bar(piston-edge,piston+edge,11,3,Colour(0xff25202b));
        bar(piston-edge,piston+edge,6,1,Colour(0xff938d93));
        bar(piston-edge,piston+edge,2,-2,pushing?ice:Colour(0xffe7ddd1));
        disc(g,piston+Vec{0,2},3,armed?gold:Colour(0xff40343d));
        // Two visible stops, one blade, one axle. Only the blade moves.
        const Rail mount=s.shoe(i);
        bar(mount.a,mount.b,10,2,Colour(0xff170e1c));
        bar(mount.a,mount.b,7,0,Colour(0xff781517));
        bar(mount.a,mount.b,2,-1,Colour(0xffe64131));
        disc(g,mount.b,6,Colour(0xff441421));
        disc(g,mount.b,3,Colour(0xffb19e92));
        const Rail lid=s.coverPose(i,drop);
        const Vec heel=lid.b,tip=lid.a;
        const Vec dir=unit(tip-heel);
        const Vec normal=Vec{-dir.y,dir.x}*(i ? -1.f : 1.f);
        // Rivet the lower hinge to the red apron even where the printed
        // lip ends a few pixels below the pivot.
        bar(heel,heel+Vec{0,8},13,0,Colour(0xff55121c));
        disc(g,heel,8,Colour(0xff311420));
        disc(g,heel,6,Colour(0xffc12b20));
        // Keep the bevel perpendicular to the bar even when nearly vertical.
        bar(heel,tip,14,4,Colour(0xb6030410));
        stroke(g,{heel-normal,tip-normal},11,Colour(0xff312d38));
        stroke(g,{heel,tip},8,Colour(0xff817d8b));
        stroke(g,{heel+normal,tip+normal},4,Colour(0xffb9b9c1));
        stroke(g,{heel+normal*3,tip+normal*3},1.7f,Colour(0xfff8f1ed));
        for(const auto p:{heel,tip})
        {
            disc(g,p,5,Colour(0xff403941));
            disc(g,p+Vec{0,-1},3,Colour(0xffc2b9b2));
            disc(g,p+Vec{0,-2},1.5f,Colour(0xffffffff));
        }
    }
#elif defined(ORBIT_LOWER_TEST)
    {
        for (int i=0;i<5;++i)
        {
            Machine m;
            const auto p=Machine::lowerSlots[i];
            flying(m,p-Vec{0,32},{0,580});
            for (int j=0;j<36;++j) m.advance(false,false);
            const bool outer=i==0 || i==4;
            if (m.slotHit[i]<=0 || m.score!=(outer ? 75 : 100) ||
                m.kickMask!=3)
                return reset("FAIL lower switch "+String(i));
        }
        for (int side=0;side<2;++side)
        {
            const auto p=Machine::lowerSlots[side ? 4 : 0];
            for (float vx:{-690.f,0.f,690.f})
            for (float vy:{550.f,1800.f})
            for (bool charged:{false,true})
            {
                Machine shot;
                flying(shot,{p.x,932},{vx,vy});
                shot.kickMask=charged ? 1<<side : 0;
                for(int j=0;j<780 && shot.kickSide<0 && shot.phase==State::flying;++j)
                    shot.advance(false,false);
                if(!charged)
                {
                    if(shot.phase!=State::lost || shot.balls!=2)
                        return reset("FAIL unarmed drain");
                    continue;
                }
                if(shot.kickSide!=side || shot.ball.y<1160 || shot.score!=375)
                    return reset("FAIL plate misses "+String(side));
                for(int j=0;j<320 && shot.kickSide>=0;++j) shot.advance(false,false);
                if(shot.kickMask || shot.kickSide>=0 || shot.phase!=State::flying ||
                   shot.velocity.y>=-950 || shot.ball.y>850)
                    return reset("FAIL outlane launch "+String(side));
            }
            Machine m;
            flying(m,p-Vec{0,40},{0,580});
            for(int j=0;j<260 && m.kickSide<0;++j)
            {
                if(j==32)
                {
                    static_cast<Machine&>(s)=m;
                    frame(side?"kick-right-ready":"kick-left-ready");
                }
                m.advance(false,false);
            }
            if(m.kickMask!=(1<<(1-side)) || m.kickSide!=side || m.balls!=3 ||
               m.ball.y<1160 || m.coverDrop(side)>0)
                return reset("FAIL first-chance");
            const Rail closed=Machine::plates[side];
            const float radius=length(closed.a-closed.b);
            const auto parked=Machine::coverPose(side,0);
            if(parked.a.y>closed.a.y-24.f || (parked.a-Machine::shoe(side).b).sq()>.01f ||
               length(parked.a-closest(parked.a,{closed.b,Machine::divider[side].b}))>.01f)
                return reset("FAIL cover not seated");
            // Probe both sides of the very same segment with a crossing
            // shot. When the plate swings away, the old opening must clear.
            const Vec along=unit(parked.a-parked.b);
            const Vec across=Vec{-along.y,along.x}*(side?-1.f:1.f);
            const Vec mid=(parked.a+parked.b)*.5f;
            for(bool ready:{true,false})
            {
                Machine trial;
                flying(trial,mid-across*25,across*1890);
                trial.kickMask=ready ? 3:0;
                for(int j=0;j<12 && trial.outlet<0;++j)
                {
                    trial.advance(false,false);
                    if(ready && trial.velocity.dot(across)<0) break;
                }
                if(ready ? trial.velocity.dot(across)>=0 : trial.outlet!=side)
                    return reset("FAIL diverter contact");
                trial.practice=true;
                trial.practicePlace(ready ? mid-across*25:Machine::sockets[side],false);
                if(ready)
                {
                    trial.practicePlace(mid+across*25,true);
                    if((trial.ball-mid).dot(across)>-21) return reset("FAIL drag through diverter");
                }
                else if(trial.ball.y>trial.stopY(side,trial.ball.x)+.1f)
                    return reset("FAIL pin below spent diverter");
            }
            for(int j=1;j<=260;++j)
            {
                m.advance(false,false);
                const float t=m.coverDrop(side);
                if(j<=121 && t>0) return reset("FAIL early door");
                const Rail lid=Machine::coverPose(side,t);
                if((lid.b-closed.b).sq()>0 || std::abs(length(lid.a-lid.b)-radius)>.001f ||
                   (t>=1 && (lid.a-closed.a).sq()>0))
                    return reset("FAIL telescoping cover");
                if((m.ball-closest(m.ball,lid)).sq()<(ballR+6)*(ballR+6))
                    return reset("FAIL cover clips returned ball");
                if(j==132 || j==146 || j==163 || j==185)
                {
                    if(t<=0 || t>=1 || m.ball.y>1010)
                        return reset("FAIL door timing");
                    static_cast<Machine&>(s)=m;
                    if(side) frame(j==132?"kick-right-upright":j==146?"kick-right-closing":
                                   j==163?"kick-right-swing":"kick-right-rebound");
                    else frame(j==132?"kick-left-upright":j==146?"kick-left-closing":
                               j==163?"kick-left-swing":"kick-left-rebound");
                }
                if(j==36 || j==76 || j==102 || j==210)
                {
                    static_cast<Machine&>(s)=m;
                    if(side) frame(j==36?"kick-right-loaded":j==76?"kick-right":j==102?"kick-right-flight":"kick-right-spent");
                    else frame(j==36?"kick-left-loaded":j==76?"kick-left":j==102?"kick-left-flight":"kick-left-spent");
                }
            }
            if(m.kickSide>=0 || m.coverDrop(side)!=1 || m.phase!=State::flying || m.kickMask!=(1<<(1-side)))
                return reset("FAIL relaunch exit");
            m.saver=0;
            m.track=Track::free;
            flying(m,p-Vec{0,40},{0,580});
            bool diverted=false;
            for(int j=0;j<810 && m.phase==State::flying;++j)
            {
                m.advance(false,false);
                if(m.kickSide>=0) return reset("FAIL cover let ball into used launcher");
                if(!diverted && m.outlet==side)
                {
                    diverted=true;
                    static_cast<Machine&>(s)=m;
                    frame(side?"kick-right-divert":"kick-left-divert");
                }
            }
            if(!diverted) return reset("FAIL missed drain cover");
            if(m.balls!=2 || m.phase!=State::lost) return reset("FAIL second outlane");
            const int reloadTicks=int(std::ceil(m.deliveryTime/stepTime));
            for(int j=0;j<reloadTicks+3;++j)
            {
                m.advance(false,false);
                if(j==reloadTicks-36)
                {
                    if(m.coverDrop(side)<=0 || m.coverDrop(side)>=1)
                        return reset("FAIL diverter return");
                    static_cast<Machine&>(s)=m;
                    frame(side?"kick-right-reload":"kick-left-reload");
                }
            }
            if(m.kickMask!=3 || m.phase!=State::ready || m.coverDrop(side)!=0) return reset("FAIL next ball reload");
            m.kickMask=0;
            m.saver=2;
            flying(m,{564,1367},{0,800});
            for(int j=0;j<260;++j)m.advance(false,false);
            if(m.kickMask!=0 || !m.autoServe) return reset("FAIL shield reload");
        }
        Machine rotorTest;
        for (int i=0;i<3;++i)
        {
            flying(rotorTest,hub-Vec{120,0},{1550,0});
            for (int j=0;j<70;++j) rotorTest.advance(false,false);
            if (rotorTest.starCharges!=(i+1)%3) return reset("FAIL star charge");
            static_cast<Machine&>(s)=rotorTest;
            s.ball={565,1094};
            frame(i==0?"ring-first":i==1?"ring-second":"ring-full");
        }
        if (rotorTest.saver<4.7f || rotorTest.score!=700) return reset("FAIL star shield");
        static_cast<Machine&>(s)=rotorTest;
        frame("star-charge");
        static_cast<Machine&>(s)=Machine{};
    }
#endif
