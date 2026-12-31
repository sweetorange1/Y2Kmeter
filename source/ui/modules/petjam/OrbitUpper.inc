// One map for free flight, the practice mouse and the collision checks.
// Each active edge faces its lane. Its reverse is an unpowered wall.
#if defined (ORBIT_UPPER_STATE)
    struct UpperEdge
    {
        Vec a,b;
        int id;
        Vec front() const { const Vec d=b-a; return unit({-d.y,d.x}); }
    };
    static constexpr UpperEdge upperMap[] {
        // Leave room for a whole ball to pass behind the top-left bumper.
        // The left button is at nine o'clock, not up on the entry arch.
        {{277,184},{248,168},-1}, {{248,168},{233,154},-1}, {{233,154},{233,121},12},
        {{233,121},{243,93},-1}, {{243,93},{295,58},-1}, {{295,58},{306,55},-1},
        {{306,55},{359,56},13}, {{359,56},{375,63},-1}, {{375,63},{416,97},14},
        {{416,97},{432,132},-1},
        // The upper arch feeds three narrow rollover lanes. The short
        // second divider clears the shoulder of the right bumper.
        {{432,132},{491,101},-1}, {{491,101},{566,97},-1}, {{566,97},{634,102},-1},
        {{634,102},{691,125},-1}, {{691,125},{654,158},-1}, {{654,158},{654,204},-1},
        {{654,204},{702,235},-1}, {{702,235},{732,279},9}, {{732,279},{747,309},10},
        {{747,309},{763,356},11}, {{545,164},{545,220},-1}, {{600,164},{600,218},-1},
        // -2 marks a passive edge of a closed target housing. Together
        // with faces 0..8 these form the three solid outlines for F6.
        {{432,132},{463,162},-2}, {{463,162},{404,181},-2}, {{404,181},{411,257},-2},
        // The four-pixel edge belongs inside the brass housing. Its outer
        // flank must leave the centre of the first rollover lane unobstructed.
        {{411,257},{445,242},0}, {{445,242},{475,228},1}, {{475,228},{497,216},2},
        {{497,216},{495,161},-2}, {{495,161},{447,133},-2}, {{447,133},{432,132},-2},
        {{504,410},{504,439},-2}, {{504,439},{535,447},3}, {{535,447},{568,456},4},
        {{568,456},{606,466},5}, {{606,466},{610,430},-2}, {{610,430},{504,410},-2},
        // The left return passes along the smooth back of the red switches.
        {{272,294},{270,359},-2}, {{270,359},{293,402},-2}, {{293,402},{413,460},-1},
        {{293,402},{293,390},-2}, {{293,390},{289,366},8}, {{289,366},{288,344},7},
        {{288,344},{287,318},6}, {{287,318},{272,294},-2}
    };
    static constexpr float upperWidth=4.f, upperLimit=ballR+upperWidth;
    float redHit[9] {};
    int heldSwitch=-1;
    void upperDecay()
    {
        for (auto& hit:redHit) hit=std::max(0.f,hit-stepTime/.43f);
    }
    float& upperHit (int id) { return id<6 ? targetHit[id] : redHit[id-6]; }
    // A depressed insert exposes its permanent housing. The housing still
    // deflects the ball but cannot fire a second time during the stroke.
    bool upperReady(int id) { return id>=0 && !tilted && upperHit(id)<=0; }
    bool hitUpperSwitch (int id)
    {
        if (!upperReady(id)) return false;
        upperHit(id)=1;
        registerTarget(id);
        note(Device::bank);
        return true;
    }
    struct UpperContact
    {
        const UpperEdge* edge=nullptr;
        Vec point {},normal {};
        int slot=-1;
    };
    static int housingAt (Vec p)
    {
        // An absolute click can land inside a housing without crossing a
        // rail. Cast a horizontal ray through the same closed outlines.
        bool inside=false;
        for (const auto& e:upperMap)
        {
            if (e.id==-1 || e.id>=9 || (e.a.y>p.y)==(e.b.y>p.y)) continue;
            if (p.x<e.a.x+(p.y-e.a.y)*(e.b.x-e.a.x)/(e.b.y-e.a.y)) inside=!inside;
        }
        if (!inside) return -1;
        return p.x<350 ? 2 : p.x<502 ? 0 : 1;
    }
    static UpperContact nearestUpper (Vec p,float range,bool direct=false)
    {
        UpperContact hit;
        if (p.y>494 || p.x<202 || p.x>791) return hit;
        const int body=direct ? housingAt(p) : -1;
        if (body>=0) range=150;
        float best=range*range;
        for (const auto& e:upperMap)
        {
            if (body>=0 && (e.id<0 || e.id/3!=body)) continue;
            if (p.y<std::min(e.a.y,e.b.y)-range || p.y>std::max(e.a.y,e.b.y)+range) continue;
            const auto q=closest(p,{e.a,e.b});
            const float d=(p-q).sq();
            if (d>=best) continue;
            hit.edge=&e;
            hit.point=q;
            best=d;
        }
        if (!hit.edge) return hit;
        const Vec front=hit.edge->front(), offset=p-hit.point;
        if (body>=0 || offset.dot(front)>=(direct ? -9.f : 0.f)) hit.slot=hit.edge->id;
        hit.normal=best<.0001f || (direct && hit.slot>=0) ? front : unit(offset);
        return hit;
    }
    void upperContacts()
    {
        const auto hit=nearestUpper(ball,upperLimit);
        if (!hit.edge) return;
        const bool powered=upperReady(hit.slot);
        if (bounce(hit.point,upperWidth,.77f,powered ? 220.f : 0.f))
            hitUpperSwitch(hit.slot);
    }
    bool upperDrag (Vec& p,Vec previous,bool direct)
    {
        const auto hit=nearestUpper(p,direct ? 26.f : upperLimit,direct);
        if (!hit.edge || (hit.slot<0 && (p-hit.point).sq()>upperLimit*upperLimit))
        {
            heldSwitch=-1;
            return false;
        }
        const auto n=!direct && (previous-hit.point).dot(hit.normal)<0 ? hit.normal*-1.f : hit.normal;
        p=hit.point+n*(upperLimit+.04f);
        if(direct || hit.slot!=heldSwitch)
            heldSwitch=hitUpperSwitch(hit.slot) ? hit.slot:-1;
        return true;
    }
    bool upperFire()
    {
        const int pressed=heldSwitch;
        heldSwitch=-1;
        const auto hit=nearestUpper(ball,upperLimit+.17f);
        if (!hit.edge) return false;
        const float approach=velocity.dot(hit.normal);
        // Only release the impulse of this drag, never a previous contact.
        const float kick=hit.slot>=0 && hit.slot==pressed && !tilted ? 330.f : 0.f;
        if (approach<kick)
            velocity=velocity+hit.normal*(std::max(kick,-approach*.77f)-approach);
        return true;
    }
#elif defined (ORBIT_UPPER_PAINT)
    {
        constexpr Vec signals[] {
            {409,285},{445,277},{475,263}, {544,486},{544,517},{544,549},
            {318,344},{317,376},{320,404}, {709,294},{724,316},{734,342},
            {268,155},{338,109},{385,128}
        };
        if (s.phase==State::flying)
            for (int i=0;i<15;++i)
            {
                const bool lit=(s.targetBits[i/3] & (1<<(i%3))) || s.completeTime[i/3]>0;
                const float f=i<6 ? s.targetHit[i] : s.redHit[i-6];
                const auto colour=i==5 ? Colour(0xffff42f7) : i==4 ? red : gold;
                if(i>=6) contactLamp(g,signals[i],9,lit || f>0);
                else lamp(g,signals[i],i>=3 ? 11.f : 9.f,f>0 ? ice : colour,lit || f>0);
            }
        for(int i=0;i<9;++i) redPlunger(g,back,i,s.redHit[i]);
    }
#elif defined (ORBIT_UPPER_TEST)
    {
        int tested=0;
        for (const auto& e:Machine::upperMap)
        {
            if (e.id<0) continue;
            ++tested;
            const auto mid=(e.a+e.b)*.5f, n=e.front();
            for (float v : {260.f,1110.f,2530.f})
            {
                Machine test;
                flying(test,mid+n*(Machine::upperLimit+.37f),n*(-v));
                test.advance(false,false);
                if (!test.upperHit(e.id) || test.velocity.dot(n)<0 ||
                    !(test.targetBits[e.id/3] & (1<<(e.id%3))))
                    return reset("FAIL upper contact "+String(e.id));
            }
            Machine housing;
            flying(housing,mid+n*(Machine::upperLimit+.37f),n*(-800.f));
            housing.upperHit(e.id)=.5f;
            housing.advance(false,false);
            // The housing returns 77% of the incident speed plus gravity.
            if(housing.score || housing.velocity.dot(n)<0 || housing.velocity.dot(n)>625.f)
                return reset("FAIL upper housing "+String(e.id));
            Machine mouse;
            mouse.practice=true;
            flying(mouse,mid+n*(Machine::upperLimit+2));
            mouse.practicePlace(mid-n*46.f,true);
            if (mouse.upperHit(e.id)<=0 || (mouse.ball-mid).dot(n)<Machine::upperLimit)
                return reset("FAIL upper drag "+String(e.id));
            mouse.practiceFire({});
            if (mouse.velocity.dot(n)<300) return reset("FAIL upper kick "+String(e.id));
        }
        if (tested!=15) return reset("FAIL upper map");
        // Probe the visible faces too: testing only the collider midpoints
        // cannot catch a response assigned to the wrong patch of artwork.
        constexpr Vec enamel[] {{290,334},{286,362},{292,384},{726,271},{742,294},
                                {754,324},{246,138},{336,78},{399,102}};
        for(int id=0;id<15;++id)
        {
            Machine m;
            m.practice=true;
            const auto face=id<6 ? targets[id] : enamel[id-6];
            m.practicePlace(face,false);
            if(m.upperHit(id)<=0 || m.score!=100) return reset("FAIL upper face "+String(id));
            m.practiceFire({});
            if(m.velocity.sq()<300*300) return reset("FAIL upper face release "+String(id));
            // At half travel only the housing should respond to a second hit.
            m.upperHit(id)=.5f;
            m.practicePlace(face,false);
            m.practiceFire({});
            if(m.score!=100 || m.upperHit(id)!=.5f || m.velocity.sq()>0)
                return reset("FAIL double upper hit "+String(id));
            for(int j=0;j<150;++j) {m.upperDecay();m.decay();}
            m.practicePlace(face,false);
            if(m.score!=200) return reset("FAIL upper return "+String(id));
        }
        {
            Machine arch;
            arch.practice=true;
            arch.practicePlace({269,76},false);
            if(arch.score || arch.redHit[6]) return reset("FAIL phantom arch switch");
        }
        for (Vec p : {Vec{448,200},Vec{543,432},Vec{280,353}})
        {
            Machine mouse;
            mouse.practice=true;
            mouse.practicePlace(p,false);
            mouse.practiceFire({});
            if (Machine::housingAt(mouse.ball)>=0 || mouse.velocity.sq()<300*300)
                return reset("FAIL pin inside target housing");
        }
        // The three steel tongues lie below the indicator bulbs. The ball
        // must be able to roll up or down a slot without meeting a wall or
        // registering the tongue and the bulb as two independent switches.
        constexpr Vec slots[] {{518,209},{572,209},{626,209}};
        for(int i=0;i<3;++i)
        {
            Machine mouse;
            mouse.practice=true;
            mouse.practicePlace(slots[i],false);
            if((mouse.ball-slots[i]).sq()>.01f || !mouse.gateHit[i])
                return reset("FAIL visible rollover "+String(i));
            for(bool down:{true,false})
            {
                Machine run;
                flying(run,{slots[i].x,down ? 139.f:230.f},{0,down ? 735.f:-990.f});
                for(int j=0;j<66 && (down ? run.ball.y<218 : run.ball.y>148);++j)
                    run.advance(false,false);
                if(!run.gateHit[i] || run.mask!=(1<<i) || run.score!=250 ||
                   (down ? run.ball.y<218 : run.ball.y>148))
                    return reset("FAIL rollover passage "+String(i));
            }
        }
        for (float x : {545.f,600.f})
        for (float y : {182.f,218.f})
        {
            Machine post;
            flying(post,{x-22.f,y},{1200,0});
            post.advance(false,false);
            if (post.velocity.x>=0 || post.ball.x>x-21) return reset("FAIL divider");
        }
        Machine back;
        flying(back,{248,347},{1100,0});
        back.advance(false,false);
        if (back.velocity.x>=0 || back.targetBits[2]) return reset("FAIL return wall");
        static_cast<Machine&>(s)=Machine{};
        s.phase=State::flying;
        for (int i=0;i<15;i+=3) s.hitUpperSwitch(i);
        for (int i=0;i<36;++i) { s.upperDecay();s.decay(); }
        s.ball={316,208};
        frame("upper-switches");
        static_cast<Machine&>(s)=Machine{};
    }
#endif
