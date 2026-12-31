    // Repeated F6 shots use the same live return as a normal tunnel shot.
    // Entering, cancelling and touching the spinner cannot award an arrow.
    {
        Machine plume;
        plume.practice=true;
        constexpr Vec park{563,1053};
        const auto capturePlume=[&](const char* name)
        {
            static_cast<Machine&>(s)=plume;
            frame(name);
        };
        plume.practicePlace(Machine::whiteAxle[1],false);
        if(plume.plumeCount()) return reset("FAIL plume idle");
        plume.practiceFire({});
        for(int j=0;j<50;++j) plume.advance(false,false);
        if(!plume.inTunnel() || plume.whiteDir[1]!=-1) return reset("FAIL plume inbound");
        plume.practicePlace(park,false);
        if(plume.plumeCount() || plume.score) return reset("FAIL plume cancelled");
        capturePlume("plume-empty");
        for(int pass=1;pass<=3;++pass)
        {
            plume.practicePlace(Machine::whiteAxle[1],false);
            plume.practiceFire({});
            bool held=false;
            for(int j=0;j<880 && plume.inTunnel();++j)
            {
                if(plume.plumeCount()!=pass-1) return reset("FAIL plume before exit");
                if(!held && plume.track==Track::chargingTube && plume.tunnelWait<.25f)
                {
                    held=true;
                    if(pass==1) capturePlume("plume-charge");
                }
                plume.advance(false,false);
            }
            if(!held || plume.inTunnel() || plume.whiteDir[1]!=1 || plume.plumeCount()!=pass ||
               plume.score!=pass*325+(pass==3 ? 1200:0))
                return reset("FAIL plume exit "+String(pass));
            if(pass==1) capturePlume("plume-eject");
            for(int j=0;j<24;++j) plume.advance(false,false);
            plume.practicePlace(park,false);
            for(int j=0;j<202;++j) plume.advance(false,false);
            if(plume.plumeCount()!=pass) return reset("FAIL plume latch "+String(pass));
            capturePlume(pass==1?"plume-one":pass==2?"plume-two":"plume-full");
        }
        for(int j=0;j<300;++j) plume.advance(false,false);
        if(plume.plumeCount() || plume.saver<6.8f || plume.score!=2175)
            return reset("FAIL plume shield");
        capturePlume("plume-reset");
        static_cast<Machine&>(s)=Machine{};
    }
    // Re-run a bank hit, a task, and the bridge as one continuous game.
    {
        for (int task=1;task<=3;++task)
        {
            Machine m;
            flying(m,targets[task+2]);
            m.practice=true;
            m.practicePlace(m.ball,false);
            if (m.selectedTask!=task || m.flightTask) return reset("FAIL mission selection "+String(task));
            m.practicePlace(purpleLip.centre,false);
            m.practiceFire({});
            if (m.track!=Track::violet || m.flightTask!=task || m.selectedTask || m.missionTime<20)
                return reset("FAIL mission ramp");
            if (task==2) {static_cast<Machine&>(s)=m;frame("task-accept");}
            for(int j=0;j<2200 && m.track!=Track::free;++j) m.advance(false,false);
            if(m.track!=Track::free) return reset("FAIL mission upper return");
            if(task==1)
            {
                for(int j=0;j<4 && m.flightTask;++j)
                {
                    m.glow[j]=0;
                    m.ball=bumpers[j]+Vec{0,53};
                    m.velocity={0,-720};
                    m.bumper(j);
                }
            }
            else
            {
                m.practicePlace(task==2 ? tubeLip.centre:sink,false);
                m.practiceFire({});
                for(int j=0;j<880 && m.flightTask;++j) m.advance(false,false);
            }
            if(m.flightTask || !m.transfers || m.missionTime>0) return reset("FAIL task completion "+String(task));
        }
        Machine m;
        flying(m,{400,650});
        m.flightTask=1;m.remainingHits=3;m.missionTime=stepTime;
        m.advance(false,false);
        if(m.flightTask || m.transfers) return reset("FAIL task timeout");
        for(int i=0;i<18;++i) m.registerTarget(i);
        if(m.factor!=2 || m.kickMask!=3 || !m.fastFlags || m.fuelBars!=6)
            return reset("FAIL bank bonus");
        for(int i=0;i<3;++i) m.upperLanes(topPegs[i]-Vec{0,32},topPegs[i]);
        if(m.pinBits || m.chargeLevel!=1) return reset("FAIL deck upgrade");
        static_cast<Machine&>(s)=m;frame("upgraded");static_cast<Machine&>(s)=Machine{};
    }
    for (bool up:{true,false})
    {
        const auto mouth=up ? Machine::fuelFoot : Machine::fuelTop;
        Machine m;
        flying(m,mouth.centre-mouth.inward*8,mouth.inward*940.f);
        for(int j=0;j<10 && m.track==Track::free;++j) m.advance(false,false);
        if (m.track!=(up ? Track::refuel : Track::returnFuel)) return reset("FAIL fuel entry");
        for(int j=0;j<80;++j) m.advance(false,false);
        static_cast<Machine&>(s)=m;frame(up?"fuel-up":"fuel-down");
        for(int j=0;j<320 && m.track!=Track::free;++j) m.advance(false,false);
        if (m.track!=Track::free || m.fuelBars!=6 || m.score!=550 || (m.velocity.y<0)!=up)
            return reset("FAIL fuel route");
        if (up)
        {
            for(int j=0;j<80;++j) m.advance(false,false);
            if(m.track==Track::returnFuel) return reset("FAIL fuel recapture");
        }
    }
    // Shoot through the fuel lane into each red switch behind the far cap.
    for(int i=0;i<3;++i)
    {
        Machine m;
        const auto mouth=Machine::fuelFoot;
        flying(m,mouth.centre-mouth.inward*5,mouth.inward*(800.f+i*290.f));
        for(int j=0;j<690 && !m.targetBits[4];++j) m.advance(false,false);
        if(!(m.targetBits[4]&(4>>i))) return reset("FAIL fuel to top "+String(i));
    }
    // A marker is not an extra F6 entrance. Check the wall side on release,
    // the real port in both directions and a high-speed brush past each lip.
    {
        for (Vec marker:{Vec{144,824},Vec{146,825}})
        {
            Machine m;
            m.practice=true;
            m.practicePlace(marker,false);
            m.practiceFire({});
            if(m.track!=Track::free || m.ball.x<150 ||
               (m.ball-closest(m.ball,rails[0])).sq()<(ballR+3)*(ballR+3))
                return reset("FAIL left marker through wall");
            for(int j=0;j<42;++j) m.advance(false,false);
            if(m.track!=Track::free || m.score) return reset("FAIL marker became a port");
        }
        for(const auto& mouth:{Machine::blackMouth,Machine::bridgeMouth,Machine::leftMouth,
                               Machine::fuelTop,Machine::fuelFoot})
        {
            Machine m;
            const Vec dir=mouth.inward;
            const Vec skim=mouth.centre+Vec{dir.y,-dir.x}*(mouth.halfWidth+3);
            if(m.enter(skim-dir*3,skim+dir*3,dir*2450))
                return reset("FAIL shoulder capture");
            m.practice=true;
            m.practicePlace(mouth.centre,false);
            m.practiceFire(dir*(-1020));
            if(m.track!=Track::free) return reset("FAIL reverse F6 capture");
            m.track=Track::upper;
            if(m.enter(mouth.centre-dir*2,mouth.centre+dir*2,dir*1330))
                return reset("FAIL upper port capture");
        }
        Machine side;
        side.practice=true;
        side.practicePlace(Machine::leftSide.centre,false);
        side.practiceFire({-1150,0});
        if(side.track!=Track::warp || side.warpFrom!=2)
            return reset("FAIL F6 side entry");
    }
    // Start on the table side of the divider, not inside the outer lane.
    {
        Machine m;
        flying(m,{824,812},{1080,535});
        for (int j=0;j<165 && !m.slotHit[4];++j) m.advance(false,false);
        if (!m.slotHit[4]) return reset("FAIL right lane access");
        flying(m,{255,868},{-1280,-70});
        for (int j=0;j<55 && m.track==Track::free;++j) m.advance(false,false);
        if(m.track!=Track::warp || m.warpFrom!=2) return reset("FAIL left port access");
    }
    for(int i=0;i<3;++i)
    {
        // Fire from outside each mouth, as distinct from a test-mode drop.
        constexpr Vec directions[] {{.545f,-.838f},{-.79f,-.613f},{0,-1}};
        const Vec entry=Machine::warpPorts[i], dir=directions[i];
        for(float v:{310.f,1350.f,2490.f})
        {
            Machine shot;
            flying(shot,entry-dir*10.f,dir*v);
            for(int j=0;j<30 && shot.track==Track::free;++j) shot.advance(false,false);
            if(shot.track!=Track::warp || shot.warpFrom!=i)
                return reset("FAIL live port "+String(i));
            Machine backward;
            flying(backward,entry+dir*2.f,dir*(-v));
            for(int j=0;j<4;++j) backward.advance(false,false);
            if(backward.track==Track::warp) return reset("FAIL port direction");
        }
        Machine m;m.practice=true;
        m.practicePlace(Machine::warpPorts[i],false);
        m.practiceFire({});
        if(m.track!=Track::warp || m.warpFrom!=i) return reset("FAIL port "+String(i));
        for(int j=0;j<130;++j) m.advance(false,false);
        static_cast<Machine&>(s)=m;frame(i==0?"port-right":i==1?"port-centre":"port-left");
        for(int j=0;j<150 && m.track==Track::warp;++j) m.advance(false,false);
        if(m.track!=Track::free || (m.ball-Machine::warpPorts[(i+1)%3]).sq()>1 || m.score!=400)
            return reset("FAIL port exit "+String(i));
    }
    {
        Machine m;
        flying(m,{768,612},{1100,0});
        for(int j=0;j<5;++j)m.advance(false,false);
        if(m.velocity.x>=0 || m.turns!=1 || m.score!=100) return reset("FAIL vane bounce");
        for(int j=0;j<3;++j)
        {
            for(int k=0;k<80;++k) m.advance(false,false);
            flying(m,{768,612},{1100,0});
            for(int k=0;k<5;++k) m.advance(false,false);
        }
        if(m.turns || m.saver<3.8f) return reset("FAIL vane sequence");
        Machine shortShot;
        shortShot.charging=true; shortShot.power=.14f; shortShot.release();
        bool turned=false,flap=false;
        for(int j=0;j<1500 && !shortShot.onField;++j)
        {
            shortShot.advance(false,false);
            turned|=shortShot.speed<0;
            if(shortShot.gateLift>.6f && !flap)
            {
                static_cast<Machine&>(s)=shortShot;frame("short-serve");flap=true;
            }
        }
        if(!turned || !flap || shortShot.ball.x>868 || !shortShot.onField || shortShot.velocity.x>=0)
            return reset("FAIL silver gate return");
        static_cast<Machine&>(s)=Machine{};
    }
    // A full-speed swipe must bounce off the face rather than going
    // through the lid. Repeat at both slings and a fixed lane divider.
    for (int i=0;i<4;++i)
    {
        const Vec n=i==0 ? Vec{0,1} : i==1 ? Vec{-1,0} : i==2 ? Vec{0,1} : unit({1,-.42f});
        Machine m; m.practice=true;
        m.practicePlace(bumpers[i]+n*69.f,false);
        m.practicePlace(bumpers[i]-n*77.f,true);
        if(!m.cap[i] || (m.ball-bumpers[i]).dot(n)<53) return reset("FAIL sweep cap "+String(i));
        m.practiceFire(n*(-1280));
        if(m.velocity.dot(n)<500) return reset("FAIL rebound cap");
    }
    for (int i=0;i<2;++i)
    {
        const Vec centre=(sling[i].a+sling[i].b)*.5f, n=i ? Vec{-1,0}:Vec{1,0};
        Machine m;m.practice=true;
        m.practicePlace(centre+n*70.f,false);
        m.practicePlace(centre-n*70.f,true);
        m.practiceFire({});
        if(!m.slingHit[i] || m.velocity.dot(n)<400) return reset("FAIL drag sling");
    }
    // Test the rear seam below the bridge with live velocities. The pipe
    // itself is elevated; low shots must never disappear behind the skirt.
    for (int x=206;x<=284;x+=2)
    {
        Machine m; flying(m,{float(x),880},{0,-2390});
        for(int j=0;j<22;++j)
        {
            m.advance(false,false);
            if(m.track==Track::free && m.ball.y<820 && m.ball.x<274)
                return reset("FAIL deck skirt "+String(x));
        }
    }
