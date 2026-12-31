    // Ordinary loss, shield, final drain and F6 have distinct outcomes.
    // A pause or a visit to the practice table must freeze the entire trip.
    {
        flying(s,{564,1367},{0,920});
        s.score=425;
        s.stepInput();
        if(!s.delivering() || s.balls!=2 || s.score!=425) return reset("FAIL delivery start");
        for(int j=0;j<780;++j)
        {
            const auto p=pilotTrip(s,false);
            if(p.feet.x<35 || p.feet.x>1205 || p.feet.y<95 || p.feet.y>885)
                return reset("FAIL pilot outside cabinet");
            if(j==153)
            {
                s.switchPause();
                for(int k=0;k<30;++k) s.stepInput();
                if((pilotTrip(s,false).feet-p.feet).sq()>.001f) return reset("FAIL pause during delivery");
                s.switchPause();
            }
            if(j==364)
            {
                const auto time=s.lostTime;
                s.togglePractice();
                if(s.delivering() || s.homeIn>0) return reset("FAIL pilot in practice");
                for(int k=0;k<60;++k) s.stepInput();
                s.togglePractice();
                if(!s.delivering() || s.lostTime!=time || s.balls!=2 || s.score!=425)
                    return reset("FAIL delivery resume");
            }
            switch(j)
            {
                case 12: frame("delivery-crouch"); break;
                case 63: frame("delivery-jump"); break;
                case 147: frame("delivery-descent"); break;
                case 232: frame("delivery-approach"); break;
                case 276: frame("delivery-land"); break;
                case 304: frame("delivery-catch"); break;
                case 330: frame("delivery-up"); break;
                case 353: frame("delivery-step1"); break;
                case 388: frame("delivery-step2"); break;
                case 456: frame("delivery-step3"); break;
                case 504: frame("delivery-toss"); break;
                case 528: frame("delivery-place"); break;
                case 559: frame("delivery-down"); break;
                case 574: frame("delivery-ready"); break;
                case 624: frame("delivery-return"); break;
                case 701: frame("delivery-board"); break;
                case 768: frame("delivery-seated"); break;
            }
            if(j==559 && (!s.delivering() || length(deliveryBall(p,53)-servePoint)>3.5f))
                return reset("FAIL missed plunger seat");
            if(j==574 && (s.phase!=State::ready || (s.ball-launchHome).sq()>.001f ||
                          !p.incoming || s.autoServe || s.balls!=2))
                return reset("FAIL delivery handoff");
            if(s.stepInput()) return reset("FAIL delivery reward");
        }
        if(s.homeIn>0 || s.balls!=2 || s.score!=425 || !pilotTrip(s,false).inCabin)
            return reset("FAIL pilot return");
        static_cast<Machine&>(s)=Machine{};
        for(bool hold:{false,true})
        {
            Table probe;
            flying(probe,{564,1367},{0,900});
            probe.stepInput();
            for(int i=0;i<500;++i) probe.stepInput();
            probe.pressKey(KeyPress::spaceKey);
            if(!hold) probe.releaseKey(KeyPress::spaceKey);
            for(int i=0;i<146;++i) probe.stepInput();
            if(probe.phase!=State::ready || probe.charging!=hold ||
               (hold ? probe.power<.25f : probe.power!=0)) return reset("FAIL plunger queue");
            if(hold)
            {
                probe.releaseKey(KeyPress::spaceKey);
                if(probe.phase!=State::flying || probe.homeIn<=0)
                    return reset("FAIL launch on return");
            }
        }
        for(bool shield:{false,true})
        {
            Machine m;
            m.balls=1;
            m.saver=shield ? 1.f:0.f;
            flying(m,{564,1367},{0,920});
            m.advance(false,false);
            int credits=0;
            for(int j=0;j<260;++j)
            {
                if(m.delivering() || m.homeIn>0) return reset("FAIL phantom next ball");
                if(m.advance(false,false)) ++credits;
            }
            if(shield ? (credits || !m.autoServe || m.balls!=1) :
                        (credits!=1 || m.phase!=State::done || m.balls))
                return reset("FAIL shield or final timing");
        }
    }
