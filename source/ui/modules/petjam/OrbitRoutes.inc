// Machine members. All route changes occur on a mouth crossing (or an
// explicit F6 drop); a lamp or a coincident point on another floor cannot
// transport a ball. The two ends of the fuel lane share one centreline.
    // The trigger spans the clear opening, not the painted shoulder or
    // the lamp next to it. The same mouths are used for play and F6.
    static constexpr Mouth fuelTop {{228,349},{.04f,.9992f},18};
    static constexpr Mouth fuelFoot {{382,673},{-.48f,-.877f},27};
    static constexpr Mouth blackMouth {{820,718},{.545f,-.838f},22};
    static constexpr Mouth bridgeMouth {{364,554},{-.79f,-.613f},17};
    static constexpr Mouth leftMouth {{167,862},{0,-1},16};
    static constexpr Mouth leftSide {{180,866},{-1,0},12};
    static constexpr Vec fuelWay[] {{228,349},{230,401},{242,453},{268,497},
                                    {294,537},{322,583},{351,625},{382,673}};
    static constexpr auto reverseFuel=[]{
        std::array<Vec,std::size(fuelWay)> path{};
        for(size_t i=0;i<path.size();++i) path[i]=fuelWay[path.size()-1-i];
        return path;
    }();
    static constexpr Vec skillExit[] {{969,758},{961,768},{922,791},{913,817},{881,841},{853,850}};
    static constexpr Vec warpPorts[] {blackMouth.centre,bridgeMouth.centre,leftMouth.centre};
    static constexpr Vec warpKick[] {{-600,950},{740,580},{-60,790}};
    enum class Notice {none, boost, selected, accepted, complete, timeout, rescueL, rescueR,
                       refill, flags, spinnerBonus, bonus, deck, portal, escapeShot};
    Notice notice=Notice::none;
    float noticeTime=0, completeTime[6]{}, rollLights=0, fuelBlink=0, warpTimer=0;
    int targetBits[6]{}, selectedTask=0, flightTask=0, remainingHits=0, fuelBars=0, pinBits=0;
    int warpFrom=0, warpTo=0, warpSelect=0, turns=0, cycles=0, chargeLevel=0;
    // Latch the arrowheads on the red plume at ejection, independently of
    // the two passes through the white spinner and the tunnel charge lamps.
    float plumeFlash=0;
    int plumeCount() const
    {
        if (tilted) return 0;
        return cycles==0 && plumeFlash>0 ? 3 : cycles;
    }
    bool fastFlags=false, wheelTouched=false;
    float chuteDistance=0, wheelLock=0;
    // The two white flags freewheel independently. Test the swept ball on
    // the matching guide, including the first step of a drop over the axle.
    static constexpr float whiteDuration=1.12f;
    float whiteFlip[2]{};
    int whiteDir[2]{};
    static constexpr Vec whiteAxle[] {{226,351},{805,442}};
    void passWhiteFlaps(Track layer,Vec before,Vec after)
    {
        const bool left=layer==Track::refuel || layer==Track::returnFuel;
        if(!left && layer!=Track::intake && layer!=Track::discharge) return;
        const int i=left ? 0 : 1;
        const int dir=(layer==Track::refuel || layer==Track::intake) ? -1 : 1;
        const auto centre=whiteAxle[i];
        const Vec nearPoint=(after-before).sq()<.0001f ? before : closest(centre,{before,after});
        if((nearPoint-centre).sq()>32*32) return;
        // A single crossing can occupy several ticks. A return pass reverses
        // the blade immediately, even if the previous spin has not settled.
        if(whiteDir[i]==dir && whiteFlip[i]>whiteDuration-.21f) return;
        whiteDir[i]=dir;
        whiteFlip[i]=whiteDuration;
    }
    void notifyRoute(Notice what,float duration=1.55f)
    {
        notice=what;
        noticeTime=duration;
    }
    void routeDecay()
    {
        const auto tick=[](float& f){ f=std::max(0.f,f-stepTime); };
        tick(noticeTime);tick(rollLights);tick(fuelBlink);tick(wheelLock);tick(plumeFlash);
        for(auto& f:completeTime) tick(f);
        for(auto& f:whiteFlip) tick(f);
    }
    void registerTarget(int i)
    {
        if (tilted) return;
        const int group=i/3, bit=1<<(i%3);
        auto& pattern=targetBits[group];
        points(100);
        if((group==1 || group==5) && !flightTask)
        {
            selectedTask=1+(i%3);
            notifyRoute(Notice::selected);
        }
        if (pattern&bit) return;
        pattern|=bit;
        if(pattern!=7) return;
        pattern=0;
        completeTime[group]=.82f;
        points(500);
        switch(group)
        {
            case 0: factor=std::min(5,factor+1);notifyRoute(Notice::boost);break;
            case 1: fuelBars=6; fuelBlink=1;break;
            case 2: case 3:
                kickMask|=1<<(group-2);
                notifyRoute(group==2?Notice::rescueL:Notice::rescueR);
                break;
            case 4: fastFlags=true; notifyRoute(Notice::flags);break;
            case 5: fuelBars=6; fuelBlink=1; notifyRoute(Notice::refill);break;
        }
    }
    void acceptTask()
    {
        if(!selectedTask || flightTask || tilted) return;
        flightTask=selectedTask; selectedTask=0;
        remainingHits=flightTask==1 ? 4 : 1;
        missionTime=25.f+fuelBars*2.f;
        fuelBars=0;
        notifyRoute(Notice::accepted);
    }
    void taskHit(int action)
    {
        if (tilted || flightTask!=action || missionTime<=0) return;
        if (--remainingHits>0) return;
        flightTask=0; missionTime=0; ++transfers;
        points(2000);
        notifyRoute(Notice::complete,2);
        if(transfers%3==0) {saver=std::max(saver,8.f);kickMask=3;}
    }
    void completeTunnel()
    {
        if (tilted) return;
        plumeFlash=.60f;
        if (++cycles==3)
        {
            // Keep the full row on display while the shield is announced.
            plumeFlash=1.55f;
            cycles=0;
            saver=std::max(saver,7.f);
            points(1200);
            notifyRoute(Notice::bonus);
        }
        taskHit(2);
    }
    void upperLanes(Vec a,Vec b)
    {
        if(tilted) return;
        for(int i=0;i<3;++i)
        {
            const Vec p=topPegs[i];
            if ((a-p).sq()<=26*26 || (b-p).sq()>26*26 || (pinBits&(1<<i))) continue;
            pinBits|=1<<i;
            points(125);
            if(pinBits==7)
            {
                pinBits=0;
                rollLights=.8f;
                chargeLevel=std::min(3,chargeLevel+1);
                notifyRoute(Notice::deck);
                points(600);
            }
        }
    }
    void groundDevices()
    {
        // The striped vane has a live face. Its natural spring reverses a
        // strike, but resting against the axle cannot farm points.
        const auto vane=vaneFace();
        const Vec p=closest(ball,vane.axis);
        const bool front=ball.x<p.x;
        if ((ball-p).sq()>42*42) wheelTouched=false;
        if (bounce(p,vane.radius,.82f,front && !tilted && !wheelTouched ? 130.f:0.f) && front)
            spinVane();
        // The return blade blocks the reverse approach. Its old position
        // must be empty while the short serve is passing through.
        if(ball.x>842 && ball.y>700 && ball.y<850)
            bounce(closest(ball,gateFace()),gateWidth,.68f);
    }
    void spinVane()
    {
        if(tilted || wheelTouched || wheelLock>0) return;
        wheelTouched=true;
        spinner=1; wheelLock=.22f;
        note(Device::paddle);
        warpSelect=(warpSelect+1)%3;
        points(fastFlags?300:100);
        if (++turns==4)
        {
            turns=0;
            saver=std::max(saver,4.f);
            notifyRoute(Notice::spinnerBonus);
            points(650);
        }
    }

    bool specialRoute() const
    {
        return track==Track::refuel || track==Track::returnFuel || track==Track::warp || track==Track::escape;
    }
    template<class Accept> bool enterRoute(Vec p,Vec v,bool drop,const Accept& accepts)
    {
        const bool up=accepts(fuelFoot);
        if(up || accepts(fuelTop))
        {
            pinned=false;ball=p;velocity=v;
            route(up ? Track::refuel:Track::returnFuel,std::clamp(length(v),660.f,1450.f));
            segment=1;
            note(Device::fuel);
            return true;
        }
        // Secondary mouths sit beneath the bridge and at the left return.
        // A low ball must run INTO a socket, not just skim past its light.
        // The magenta arrow above the left port is outside the wall. A
        // side shot is legal through the narrow gap, never via that lamp.
        // A stationary drop must sit in the mouth, not along its approach.
        const bool atSide=(!drop || (-v.x>std::abs(v.y) && v.x<-100.f && p.x<=leftSide.centre.x))
                       && accepts(leftSide);
        const bool atLeft=accepts(leftMouth) || atSide;
        const int port=accepts(blackMouth) ? 0 : accepts(bridgeMouth) ? 1 : atLeft ? 2 : -1;
        if (port<0) return false;
        pinned=false; ball=p;velocity={};
        warpFrom=port;
        warpTo=(port+1+warpSelect)%3;
        warpTimer=.90f;
        route(Track::warp,0);
        note(Device::warp);
        return true;
    }
    void routeStep()
    {
        if(track==Track::warp)
        {
            warpTimer=std::max(0.f,warpTimer-stepTime);
            if (warpTimer>.45f) ball=ball+(warpPorts[warpFrom]-ball)*.11f;
            else ball=warpPorts[warpTo];
            if(warpTimer>0) return;
            velocity=warpKick[warpTo];
            track=Track::free; trackLock=.45f; anchor=ball; idle=stallAge=0;
            points(400);
            notifyRoute(Notice::portal);
            return;
        }
        if(track==Track::escape)
        {
            if (segment==0)
            {
                // Only a ball that clears the side exit can enter the gate.
                speed-=2100.f*flightStep;
                chuteDistance+=speed*flightStep;
                constexpr float slope=9.f/69.f;
                ball=launchHome-Vec{slope,1}*chuteDistance;
                velocity=Vec{slope,1}*(-speed);
                if(charge<weakPull)
                {
                    if(speed>0 || chuteDistance>0) return;
                    chuteDistance=0;
                    ball=launchHome;
                    if(speed < -210.f) { speed*=-.29f; velocity=Vec{slope,1}*(-speed); return; }
                    track=Track::free;
                    if(practice)
                    {
                        onField=pinned=true;
                        anchor=ball;
                        note(Device::launchLane);
                    }
                    else phase=State::ready;
                    velocity={};
                    speed=0;
                    return;
                }
                if(speed>0 || chuteDistance>449) return;
                segment=1;
                speed=940;
            }
            if(ball.y>=715) gateTimer=1;
            if(!travel(skillExit)) return;
            velocity={-645,390};
            onField=true;firstGate=false;
            saver=canSave?5.f:0.f;
            points(100+int(charge*10)*50);
            notifyRoute(Notice::escapeShot);
            return;
        }
        const bool up=track==Track::refuel;
        const int old=segment;
        const bool done=up?travel(reverseFuel):travel(fuelWay);
        if(segment!=old && old<=6)
        {
            fuelBlink=.4f;
            fuelBars=std::min(6,fuelBars+1);
            points(50);
            if (flightTask) missionTime=std::min(40.f,missionTime+1.f);
        }
        if(!done) return;
        // Three launch strengths clear the nose of the return rail. A
        // straight vertical kick would always hit the underside of cap 0.
        const Vec kick=speed<950 ? Vec{201,-1015} : speed<1250 ? Vec{285,-1075} : Vec{351,-1438};
        velocity=up ? kick : Vec{510,790};
        fuelBlink=1.5f;
        notifyRoute(Notice::refill);
        points(250);
    }

    // The practice pointer moves in small steps. Clamp it against the same
    // radii as a moving ball, retaining the last surface for mouse-up.
    Vec pressNormal{};
    float pressKick=0;
    enum class MovingFace {none, gate, bat, vane, rubber};
    MovingFace touched=MovingFace::none;
    bool stillTouching() const
    {
        const int side=ball.x>centreX;
        switch(touched)
        {
            case MovingFace::gate: return length(ball-closest(ball,gateFace()))<=ballR+gateWidth+.2f;
            case MovingFace::rubber: return length(ball-slingContact(side,ball))<=ballR+5.2f;
            case MovingFace::bat:
            {
                const auto bat=arm(side);
                const auto c=closest(ball,bat);
                return length(ball-c)<=ballR+21.2f-9.f*length(c-bat.a)/armLength;
            }
            case MovingFace::vane:
            {
                const auto vane=vaneFace();
                return length(ball-closest(ball,vane.axis))<=ballR+vane.radius+.2f;
            }
            default: return true;
        }
    }
    bool solidDrag(Vec& p,Vec from,bool direct)
    {
        const auto project=[&](Vec centre,float radius,float kick)
        {
            const float r=radius+ballR;
            if((p-centre).sq()>=r*r) return false;
            Vec n=p-centre;
            if(!direct && n.dot(from-centre)<0) n=from-centre;
            pressNormal=n.sq()<.001f?Vec{0,-1}:unit(n);
            pressKick=kick;
            p=centre+pressNormal*(r+.04f);
            return true;
        };
        for (int i=0;i<4;++i)
            if(project(bumpers[i],37,565)) {hitCap(i);return true;}
        for (int i=0;i<2;++i)
        {
            const auto face=slingContact(i,p);
            if(direct && insideSling(i,p))
            {
                const Vec span=sling[i].b-sling[i].a;
                pressNormal=unit(Vec{span.y,-span.x})*(i?-1.f:1.f);
                pressKick=590;
                touched=MovingFace::rubber;
                p=face+pressNormal*(ballR+5.04f);
                twang(i);
                return true;
            }
            if(project(face,5,590)) {touched=MovingFace::rubber;twang(i);return true;}
            const auto bat=arm(i);
            const auto c=closest(p,bat);
            if(project(c,21.f-9.f*length(c-bat.a)/armLength,0))
            {
                touched=MovingFace::bat;note(Device::bat);return true;
            }
        }
        const auto vane=vaneFace();
        const Vec axle=closest(p,vane.axis);
        const bool onFace=direct && (p-axle).sq()<=vane.radius*vane.radius;
        if(project(axle,vane.radius,130))
        {
            if(onFace)
            {
                const auto stem=vane.axis.b-vane.axis.a;
                pressNormal=unit({-stem.y,stem.x});
                p=axle+pressNormal*(ballR+vane.radius+.04f);
            }
            if(pressNormal.x<0) spinVane();
            else pressKick=0;
            touched=MovingFace::vane;
            note(Device::paddle);
            return true;
        }
        if(project(closest(p,gateFace()),gateWidth,0))
        {
            // Direct placement operates the test lever. A swept reverse
            // approach sees its solid underside, just like a ball in play.
            if(direct || pressNormal.y<0) gateTimer=1;
            touched=MovingFace::gate;
            note(Device::flap);
            return true;
        }
        // F6 may drop directly into an entry cut through a wall, but cannot
        // drag the ball sideways through that wall.
        if(direct && (blackMouth.atLip(p) || tubeLip.atLip(p) || fuelTop.atLip(p)
            || (p-Vec{804,440}).sq()<25*25)) return false;
        // The left indicator is at the junction of two walls. A direct
        // placement on their outer edge must leave the ball inside both,
        // not project it through the outside rail. Release as a wall touch.
        if(direct && (p-rails[0].b).sq()<32*32)
        {
            const Rail skirt=apronEnds[std::size(apronEnds)-1];
            const float radius=ballR+3;
            if((p-closest(p,rails[0])).sq()<radius*radius ||
               (p-closest(p,skirt)).sq()<radius*radius)
            {
                pressNormal=unit(leftMouth.centre-p);
                pressKick=0;
                p=leftMouth.centre+leftMouth.inward*6;
                return true;
            }
        }
        for(auto line:rails) if(project(closest(p,line),3,0)) return true;
        for(auto line:apronEnds) if(project(closest(p,line),3,0)) return true;
        return false;
    }
    bool releaseSolid()
    {
        if(pressNormal.sq()<.5f) return false;
        // A pinned ball can outlive the deformation. Never kick it from
        // empty space if the blade or the rubber has already receded.
        if(!stillTouching()) return false;
        const float approach=velocity.dot(pressNormal);
        if(approach<pressKick)
            velocity=velocity+pressNormal*(std::max(pressKick,-approach*.78f)-approach);
        pressNormal={};
        return true;
    }
