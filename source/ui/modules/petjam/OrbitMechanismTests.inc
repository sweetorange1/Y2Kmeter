    // Probe a raised gate both on the vacated line and on the live blade.
    // Repeat while the lever closes on a stationary practice marble.
    {
        Machine m;
        const Vec gap{917,790};
        flying(m,gap);
        m.gateLift=1;
        m.groundDevices();
        if((m.ball-gap).sq()>.001f) return reset("FAIL stale gate contact");
        m.practice=true;
        m.practicePlace(gap,false);
        if((m.ball-gap).sq()>.001f || m.gateTimer) return reset("FAIL phantom practice gate");
        for(int j=0;j<75;++j)
        {
            m.advance(false,false);
            if(length(m.ball-closest(m.ball,m.gateFace()))<ballR+m.gateWidth-.01f)
                return reset("FAIL closing gate through pin");
        }
        m.gateLift=1;
        m.practicePlace({882,755},false);
        if(!m.gateTimer || !m.stillTouching()) return reset("FAIL raised gate face");
        m.gateLift=0;
        m.practiceFire({250,340});
        if((m.velocity-Vec{250,340}).sq()>.001f) return reset("FAIL stale gate release");
        m.practicePlace({1034,1286},false);
        if((m.ball-launchHome).sq()>.01f) return reset("FAIL inside plunger");
        m.practiceFire({});
        if(m.track!=Track::launch) return reset("FAIL practice launch");
        m.practicePlace({1000,1015},false);
        m.practiceFire({0,1800});
        for(int j=0;j<900 && !m.pinned;++j) m.advance(false,false);
        if(!m.pinned || m.phase!=State::flying || (m.ball-launchHome).sq()>.01f || m.balls!=3)
            return reset("FAIL downward probe passed spring");
        m.practicePlace({1061,1231},false);
        m.practiceFire({});
        if(m.track!=Track::free) return reset("FAIL outside plunger");
    }
    for(int side=0;side<2;++side)
    {
        Machine m;
        m.practice=true;
        m.practicePlace({side?648.f:480.f,1200},false);
        for(int j=0;j<25;++j)
        {
            m.advance(!side,side!=0);
            const auto rail=m.arm(side);
            const Vec c=closest(m.ball,rail);
            if(length(m.ball-c)<ballR+21.f-9.f*length(c-rail.a)/armLength-.01f)
                return reset("FAIL flipper through pin");
        }
        if(m.ball.y>1170 || !m.pinned || m.score) return reset("FAIL bat lift");
        for(int j=0;j<45;++j)m.advance(false,false);
        m.practiceFire({0,600});
        if(m.velocity.y!=600) return reset("FAIL stale bat impulse");
        m.practicePlace({side?821.f:318.f,1000},false);
        for(int j=0;j<100;++j)
        {
            m.advance(false,false);
            if(length(m.ball-m.slingContact(side,m.ball))<ballR+4.99f)
                return reset("FAIL rubber through pin");
            if(j==12)
            {
                static_cast<Machine&>(s)=m;
                frame(side?"flex-r":"flex-l");
            }
        }
        m.practiceFire({});
        if(m.velocity.sq()>0) return reset("FAIL stale sling impulse");
    }
    {
        Machine m;
        m.practice=true;
        m.practicePlace({799,641},false);
        for(int j=0;j<395;++j)
        {
            m.advance(false,false);
            const auto vane=m.vaneFace();
            if(length(m.ball-closest(m.ball,vane.axis))<ballR+vane.radius-.01f)
                return reset("FAIL rotating vane through pin");
            if(j==11 || j==23)
            {
                static_cast<Machine&>(s)=m;
                frame(j==11?"vane-edge":"vane-back");
            }
        }
        if(m.turns!=1 || m.score!=100) return reset("FAIL vane repeated charge");
        m.practiceFire({});
        if(m.velocity.sq()>0) return reset("FAIL stale vane impulse");
    }
    // The short serve clears both ends of the actual opening. The regular
    // launch passes the outside of the closed gate. Neither clips the tip.
    for(int k=0;k<=100;++k)
    {
        Machine m;
        m.charging=true;
        m.power=k*.01f;
        m.release();
        bool passing=false;
        for(int j=0;j<1500 && !m.onField && m.phase==State::flying;++j)
        {
            if(m.ball.y>launchHome.y && std::abs(m.plungerHead().y-m.ball.y-ballR)>.01f)
                return reset("FAIL plunger through ball");
            m.advance(false,false);
            if(length(m.ball-closest(m.ball,m.gateFace()))<ballR+m.gateWidth ||
               length(m.ball-gateTop)<ballR+3 || length(m.ball-gateBottom)<ballR+3)
                return reset("FAIL launch through silver gate "+String(k));
            if(k==9 && (j==162 || j==370 || m.phase==State::ready))
            {
                static_cast<Machine&>(s)=m;
                frame(j==162?"weak-rise":j==370?"weak-fall":"weak-rest");
            }
            if(k==14 && m.segment>0 && m.ball.x<934 && !passing)
            {
                static_cast<Machine&>(s)=m;
                frame("gate-through");passing=true;
            }
        }
        if(k==14 && !passing) return reset("FAIL side return");
        if(m.charge<weakPull ? (m.onField || m.phase!=State::ready || m.balls!=3) : !m.onField)
            return reset("FAIL serve class "+String(k));
    }
    static_cast<Machine&>(s)=Machine{};
    {
        // Capture the same mechanism before contact, at impact and on return.
        Machine rods;
        flying(rods,{563,1053});
        rods.pinned=true;
        static_cast<Machine&>(s)=rods;
        frame("pins-rest");
        for (int i=0;i<3;++i) rods.pins[i]=rods.gateHit[i]=1.f;
        for (int i=0;i<2;++i)
        {
            rods.whiteDir[i]=i ? -1 : 1;
            rods.whiteFlip[i]=Machine::whiteDuration;
        }
        for (int j=0;j<=350;++j)
        {
            if (j==0 || j==12 || j==36 || j==80 || j==350)
            {
                static_cast<Machine&>(s)=rods;
                frame(j==0?"pins-start":j==12?"pins-in":j==36?"pins-down":j==80?"pins-up":"pins-end");
            }
            rods.advance(false,false);
        }
        if (rods.pins[0]>0 || rods.gateHit[0]>0 || rods.whiteFlip[0]>0 || rods.whiteFlip[1]>0)
            return reset("FAIL lane pin return");
        static_cast<Machine&>(s)=Machine{};
    }
    // Replay all four directions through the two flags. A new pass must
    // reverse the face, and the flag must settle on its resting pose.
    for(int test=0;test<4;++test)
    {
        const int side=test/2;
        const int direction=(test==0 || test==3) ? 1:-1;
        Machine m;
        m.practice=true;
        const Vec pin=test==0 ? Machine::whiteAxle[0] : test==1 ? Machine::fuelFoot.centre
                                                             : Machine::whiteAxle[1];
        m.practicePlace(pin,false);
        m.practiceFire({});
        for(int j=0;j<1100 && m.whiteDir[side]!=direction;++j)m.advance(false,false);
        if(m.whiteDir[side]!=direction || m.whiteFlip[side]<1.f || m.whiteFlip[1-side]>0)
            return reset("FAIL white trip "+String(test));
        for(int j=1;j<=350;++j)
        {
            m.advance(false,false);
            if((test==0 || test==2) && (j==22 || j==53 || j==125 || j==215 || j==350))
            {
                static_cast<Machine&>(s)=m;
                if(side)frame(j==22?"flag-r1":j==53?"flag-r2":j==125?"flag-r3":j==215?"flag-r4":"flag-r5");
                else frame(j==22?"flag-l1":j==53?"flag-l2":j==125?"flag-l3":j==215?"flag-l4":"flag-l5");
            }
        }
        if(m.whiteFlip[side]>0) return reset("FAIL flag settle "+String(test));
    }
    {
        Machine switches;
        flying(switches,{572,1024});
        switches.pinned=true;
        switches.pressPlate(2);
        switches.pressPlate(0);
        if(switches.targetBits[5]!=5 || switches.selectedTask!=1)
            return reset("FAIL side task selection");
        for(int i=6;i<15;++i)switches.hitUpperSwitch(i);
        switches.pressPlate(1);
        for(int j=0;j<=150;++j)
        {
            if(j==0 || j==13 || j==50 || j==88 || j==150)
            {
                static_cast<Machine&>(s)=switches;
                frame(j==0?"red-rest":j==13?"red-in":j==50?"red-down":j==88?"red-out":"red-up");
            }
            switches.advance(false,false);
        }
        static_cast<Machine&>(s)=Machine{};
    }
