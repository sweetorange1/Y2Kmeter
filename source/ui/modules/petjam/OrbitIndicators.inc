// At rest the source art already shows two white arrows. Replace all three
// lenses even before launch so an unearned light never peeks through.
void plumeLamps(Graphics& g,const Machine& s)
{
    struct Lens { Vec left,tip,right; };
    constexpr Lens lenses[] {
        {{679,603},{716,574},{711,620}},
        {{705,563},{745,534},{739,581}},
        {{735,521},{776,492},{771,538}}
    };
    const auto triangle=[&](Vec a,Vec b,Vec c,Colour ink)
    {
        Path path;
        path.addTriangle(a.x,a.y,b.x,b.y,c.x,c.y);
        g.setColour(ink);
        g.fillPath(path);
    };
    const int count=s.plumeCount();
    for(int i=0;i<3;++i)
    {
        const auto& lens=lenses[i];
        const bool lit=i<count;
        const bool flash=lit && (count==3 || i+1==count) &&
                         s.plumeFlash>0 && int(s.plumeFlash*7.f)%2==0;
        const Vec centre=(lens.left+lens.tip+lens.right)*(1.f/3.f);
        const auto inset=[&](Vec p,float scale){return centre+(p-centre)*scale;};
        triangle(lens.left,lens.tip,lens.right,Colour(0xff130f24));
        const Vec l=inset(lens.left,.81f), t=inset(lens.tip,.81f), r=inset(lens.right,.81f);
        triangle(l,t,r,Colour(!lit ? 0xff0c1861 : flash ? 0xff339cff : 0xff0535e7));
        triangle(l,t,inset(lens.tip,.29f),Colour(lit ? 0xff74caff : 0xff1a3882));
        if(!lit) continue;
        triangle(inset(lens.left,.61f),t,inset(lens.right,.54f),Colour(0xff54baff));
        const float core=flash ? .65f : .42f;
        const Vec shine=flash ? Vec{0,0} : Vec{2,-2};
        triangle(inset(lens.left,core)+shine,inset(lens.tip,core)+shine,
                 inset(lens.right,core)+shine,Colours::white);
    }
}

// Surface lights report latched switches and progress, not extra obstacles.
void routeLamps(Graphics& g,const Machine& s)
{
    plumeLamps(g,s);
    // The magenta triangle is a direction lamp. Show the actual socket
    // in the narrow ground lane below it, even before a warp is active.
    const Vec port=Machine::leftMouth.centre;
    oval(g,port,16,11,Colour(0xff120e22));
    oval(g,port,15,10,Colour(0xff746788));
    oval(g,port+Vec{0,1},13,9,Colour(0xff272045));
    oval(g,port+Vec{0,2},11,7,Colour(0xff070617));
    stroke(g,{port+Vec{-7,-8},port+Vec{4,-9}},2,Colour(0xffceb4db));
    if(s.phase!=State::flying || s.tilted) return;
    constexpr Rail lamps[] {
        {{950,772},{990,758}},{{911,604},{954,586}},{{903,458},{947,440}},
        {{885,332},{935,309}},{{822,225},{858,197}},{{773,172},{798,143}}
    };
    if(s.track==Track::launch || s.track==Track::escape)
    {
        for(auto r:lamps)
        {
            const float d=length(s.ball-closest(s.ball,r));
            const bool passed=s.ball.y<r.a.y && (s.track==Track::launch || s.speed>0);
            stroke(g,r,14,d<62 ? gold : passed ? Colour(0xffbf8b05) : Colour(0xff5b4d00));
            if(d<62) stroke(g,r,6,Colours::lightyellow);
        }
    }
    constexpr Vec deck[] {{174,595},{225,605},{279,616}};
    constexpr Vec vane[] {{773,699},{758,658},{758,615},{772,577}};
    constexpr Vec blue[] {{659,371},{713,372},{685,407}};
    const bool pulse=(s.steps/45)%2;
    for(int i=0;i<3;++i)
    {
        lamp(g,deck[i],9,s.rollLights>0 ? ice:gold,s.rollLights>0 || (s.pinBits&(1<<i))!=0);
        if(!s.bankHit[i])
            contactLamp(g,bankLamps[i],10,(s.targetBits[5]&(1<<i))!=0 || s.completeTime[5]>0);
        // The three round lamps by the rocks show the current charge only.
        const bool charged=s.track==Track::discharge ||
            (s.track==Track::chargingTube && s.tunnelWait<chargeSeconds*(3-i)/3.f);
        lamp(g,blue[i],11,ice,charged);
    }
    for(int i=0;i<4;++i) lamp(g,vane[i],10,s.fastFlags ? ice:gold,i<s.turns || (s.spinner>.5f && pulse));
    const bool inbound=s.track==Track::refuel, outbound=s.track==Track::returnFuel;
    if(inbound || outbound || s.fuelBlink>0)
    {
        lamp(g,{234,393},10,ice,outbound || inbound || pulse);
        for(auto r : {Rail{{308,592},{343,573}},Rail{{327,641},{378,614}}})
        {
            stroke(g,r,16,gold);
            if((s.ball-r.a).sq()<72*72 || (s.fuelBlink>0 && pulse))
                stroke(g,r,6,Colours::lightyellow);
        }
    }
    // The ship and yellow bridge markers guide the selected mission.
    if(s.selectedTask || s.flightTask)
    {
        const Vec engine{441,411};
        const Vec direction{.45f,.893f};
        for(float side:{-12.f,12.f})
        {
            const Vec a=engine+Vec{side,-side*.5f};
            const float travel=float((s.steps/3)%48);
            stroke(g,{a+direction*travel,a+direction*(travel+20)},4,
                   s.flightTask ? gold : Colour(0xff65ff97));
        }
        if(s.selectedTask)
            for(int i=0;i<3;++i)
            {
                const Vec p{457.f+i*15.f,627.f+i*37.f};
                if((s.steps/36)%3==2-i)
                {
                    Path arrow;
                    arrow.addTriangle(p.x-8,p.y-12,p.x+13,p.y+3,p.x-6,p.y+11);
                    g.setColour(ice);g.fillPath(arrow);
                }
            }
    }
    if(s.flightTask==2 || s.flightTask==3)
    {
        const Vec p=s.flightTask==2 ? Vec{804,442} : sink;
        g.setColour(pulse?gold:ice);
        g.drawEllipse(p.x-30,p.y-24,60,48,3);
    }
    if(s.track==Track::warp)
    {
        for(int i:{s.warpFrom,s.warpTo})
        {
            const Vec p=s.warpPorts[i];
            const float radius=11+18*std::fmod(s.warpTimer*4.f,1.f);
            g.setColour(i==s.warpFrom ? violet:ice);
            g.drawEllipse(p.x-radius,p.y-.70f*radius,2*radius,1.4f*radius,3);
        }
    }
    if(s.turns || s.track==Track::warp)
    {
        constexpr Vec portLamp[] {{852,657},{365,554},{144,824}};
        const int next=s.track==Track::warp ? s.warpTo : (1+s.warpSelect)%3;
        lamp(g,portLamp[next],10,ice,pulse);
    }
}

// Each spindle, socket and printed face is present even at rest. The first
// and last frames use the very same projection as the moving blade.
void drawWhiteFlaps(Graphics& g,const Machine& s,const Image&)
{
    for(int i=0;i<2;++i)
    {
        const Vec p=Machine::whiteAxle[i];
        const Vec axis=i ? Vec{15.6f,6.6f} : Vec{15.9f,0};
        const Vec leaf=i ? Vec{-7.2f,14.4f} : Vec{3.7f,13.4f};
        const auto panel=[&](Vec center,Vec halfWidth,Vec halfHeight)
        {
            const Vec a=center-halfWidth-halfHeight, b=center+halfWidth-halfHeight;
            const Vec c=center+halfWidth+halfHeight, d=center-halfWidth+halfHeight;
            Path path;
            path.addQuadrilateral(a.x,a.y,b.x,b.y,c.x,c.y,d.x,d.y);
            return path;
        };
        const float t=s.whiteFlip[i]>0 ? 1-s.whiteFlip[i]/Machine::whiteDuration : 0.f;
        const float angle=s.whiteDir[i]*12.56637061f*t*(1.65f-.65f*t);
        const float cs=std::cos(angle), sn=std::sin(angle);
        const Vec height{0,-4.5f};
        const Vec face=leaf*cs+height*sn, rim=(height*cs-leaf*sn)*.16f;
        const auto visible=[&](Vec v){return axis.x*v.y-axis.y*v.x;};
        const bool front=visible(face)>=0;
        const Vec axle=p-height*.16f;
        const Vec skin=axle+rim*(front ? 1.f:-1.f);

        // Extend the channel under the blade, covering the baked outline and
        // its filtered fringe. Keep the exposed axle seated on both rails.
        g.setColour(Colour(i ? 0xff0a0b23 : 0xff070c2d));
        g.fillPath(panel(p,axis*1.15f,leaf*1.16f));
        stroke(g,{axle-axis*1.30f,axle+axis*1.30f},5.f,Colour(0xff302834));
        stroke(g,{axle-axis*1.29f,axle+axis*1.29f},2.8f,Colour(0xffb4a695));
        for(float side : {-1.f,1.f})
        {
            const Vec mount=axle+axis*(side*1.20f);
            g.setColour(Colour(0xff625456));
            g.fillPath(panel(mount,axis*.095f,leaf*.23f));
            stroke(g,{mount-axis*.09f,mount+axis*.09f},2.f,Colour(0xffede0c9));
        }
        const Vec edge=axle+face*(visible(rim)>0 ? -1.f:1.f);
        g.setColour(visible(rim)>0 ? Colour(0xffebd6b8) : Colour(0xff927964));
        g.fillPath(panel(edge,axis,rim));
        if(std::abs(visible(face))<16.f) continue; // Edge-on, only the rim is visible.
        const auto shape=panel(skin,axis,face);
        if(front)
        {
            g.setColour(Colour(0xffc3ab95));
            g.fillPath(shape);
            g.setColour(Colour(i ? 0xffedd7bd : 0xffffefd7));
            g.fillPath(panel(skin-face*.045f,axis*.945f,face*.92f));
            g.setColour(Colour(i ? 0xfffff4df : 0xfffffbf1));
            g.fillPath(panel(skin-face*.84f,axis*.945f,face*.125f));
            // Staggered warm pixels rotate in the plane of the face.
            Path stipple;
            for(int row=0;row<3;++row)
                for(int col=0;col<4;++col)
                {
                    const Vec q=skin+axis*((col-1.5f)*.405f+(row==1 ? .10f:-.05f))
                                   +face*((row-1)*.435f+.055f);
                    stipple.addPath(panel(q,axis*.07f,face*.08f));
                }
            g.setColour(Colour(i ? 0xffcca989 : 0xffe9c49c));
            g.fillPath(stipple);
        }
        else
        {
            g.setColour(Colour(0xff91867b));
            g.fillPath(shape);
            g.setColour(Colour(0xffc4b7a4));
            g.fillPath(panel(skin,axis*.91f,face*.82f));
            stroke(g,{skin-axis*.86f,skin+axis*.86f},2.8f,Colour(0xff675e57));
        }
    }
}

String routeTitle(const Machine& s)
{
    using N=Machine::Notice;
    if(s.kickSide>=0) return s.kickSide ? zh("右侧救球！"):zh("左侧救球！");
    if(s.track==Track::refuel || s.track==Track::returnFuel) return zh("穿过补给通道");
    if(s.track==Track::escape && s.speed<0) return s.charge<weakPull ? zh("退回发射杆") : zh("短射回流");
    if(s.track==Track::warp) return zh("折跃转送中");
    if(s.noticeTime>0)
    {
        switch(s.notice)
        {
            case N::boost: return zh("倍率提升  × ")+String(s.factor);
            case N::selected: return zh("已选任务");
            case N::accepted: return zh("任务启动");
            case N::complete: return zh("任务完成！");
            case N::timeout: return zh("任务超时");
            case N::rescueL: return zh("左侧救球就绪");
            case N::rescueR: return zh("右侧救球就绪");
            case N::refill: return zh("补给完成");
            case N::flags: return zh("拨片积分提升");
            case N::spinnerBonus: return zh("拨片护盾");
            case N::bonus: return zh("隧道护盾");
            case N::deck: return zh("高台撞球升级");
            case N::portal: return zh("折跃成功");
            case N::escapeShot: return zh("短射回流");
            default: break;
        }
    }
    if(s.lowerNotice>0)
    {
        constexpr const char* effects[] {"","左侧救球就绪","右侧救球就绪","左侧救球！","右侧救球！",
                                         "星环护盾","内道开关","外道开关","星环充能"};
        if(s.lowerEvent==8) return zh(effects[8])+"  "+String(s.starCharges)+"/3";
        return zh(effects[s.lowerEvent]);
    }
    return {};
}
String taskText(const Machine& s)
{
    const int task=s.flightTask ? s.flightTask : s.selectedTask;
    if(task==1) return zh("撞击蘑菇头  ")+String(s.flightTask?s.remainingHits:4)+zh(" 次");
    if(task==2) return zh("进入右上隧道");
    if(task==3) return zh("击入左上绿洞");
    return {};
}
