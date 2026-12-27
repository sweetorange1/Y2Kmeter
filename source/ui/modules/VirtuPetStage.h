#pragma once

#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/MillenniumDolphin.h"
#include "source/ui/SkinCraft.h"

namespace y2k::exclusive
{
    // A little stage follows the original sprite. Its coordinates are in
    // sprite pixels, with (0,0) at the feet. Nothing changes the hit mask.
    inline void petStage (juce::Graphics& g, int cx, int foot, int scale, int head,
                          float drive, float treble, float balance, float phase,
                          juce::Colour primary, juce::Colour secondary, float joy=0.f)
    {
        using C = juce::Colour;
        juce::Graphics::ScopedSaveState ss(g);
        g.addTransform(juce::AffineTransform::scale((float)scale).translated((float)cx,(float)foot));
        const auto dark=C(0xff101426), paper=C(0xfffffbeb);
        const auto ink=PinkXP::Craft::readableAccentOn(primary,dark,5.5f).interpolatedWith(paper,.24f*joy);
        drive += (1.f-drive)*joy*.77f;
        treble += (1.f-treble)*joy*.68f;
        const float bob=std::sin(phase), arc=.5f-.5f*std::cos(phase);
        const auto phase01=[&](float offset){
            const float t=offset+phase/juce::MathConstants<float>::twoPi;
            return t-std::floor(t);
        };
        const auto shine=PinkXP::Craft::readableAccentOn(secondary,dark,6.f);
        const auto dim=ink.interpolatedWith(dark,.6f);
        const int top=-juce::jlimit(20,40,head)-3;
        const int lift=juce::roundToInt(6*drive);
        const int sparkle=juce::roundToInt(2*treble);
        const int sway=juce::roundToInt(3*balance);
        const auto box=[&](int x,int y,int w,int h,C c){
            if(w<=0 || h<=0) return;g.setColour(c);g.fillRect(x,y,w,h);
        };
        const auto oval=[&](float x,float y,float w,float h,C c){
            g.setColour(c);g.fillEllipse(x-w*.5f,y-h*.5f,w,h);
        };
        const auto rim=[&](float x,float y,float w,float h,C c){
            g.setColour(c);g.drawEllipse(x-w*.5f,y-h*.5f,w,h,1.f);
        };
        const auto line=[&](float x,float y,float x1,float y1,C c){
            g.setColour(c);g.drawLine(x,y,x1,y1,1.f);
        };
        const auto star=[&](int x,int y,int r,C col){
            box(x-1,y-r,3,2*r+1,dark);box(x-r,y-1,2*r+1,3,dark);
            box(x-r+1,y,2*r-1,1,col);box(x,y-r+1,1,2*r-1,col);box(x,y,1,1,paper);
        };
        const auto heart=[&](int x,int y,C col){
            box(x-3,y,3,2,dark);box(x+1,y,3,2,dark);box(x-4,y+1,9,3,dark);
            box(x-3,y+4,7,1,dark);box(x-2,y+5,5,1,dark);box(x-1,y+6,3,1,dark);
            box(x-2,y+1,2,1,col);box(x+1,y+1,2,1,col);box(x-3,y+2,7,2,col);
            box(x-2,y+4,5,1,col);box(x-1,y+5,3,1,col);box(x-2,y+2,1,1,paper);
        };
        const auto disc=[&](int x,int y,int r){
            oval(x,y,2*r+2,2*r+2,dark);
            oval(x,y,2*r,2*r,ink);
            rim(x,y,2*r-3,2*r-3,shine);
            oval(x,y,r-1,r-1,dark);
            const float a=phase+x*.11f;
            line(x+std::sin(a)*r*.5f,y+std::cos(a)*r*.5f,x+std::sin(a)*r*.95f,y+std::cos(a)*r*.95f,paper);
        };
        switch(index())
        {
            case 0: // 1-up platforms
                for(int i=-3;i<=3;i++) {
                    const int y=std::abs(i)<2?-3:-3-juce::roundToInt(lift*(.66f+.33f*std::sin(phase+i)));
                    box(i*8-4,y,8,4,dark);box(i*8-3,y+1,6,2,dim);box(i*8-3,y,6,1,ink);
                }
                heart(-20+sway,top+6-lift,shine);star(20+sway,top+12-lift,4+sparkle,ink);
                for(int sign:{-1,1}) {
                    const int x=22*sign,y=-11-lift-juce::roundToInt(sign*bob*3);
                    box(x-2,y-3,5,7,dark);box(x-1,y-2,3,5,shine);box(x,y-2,1,3,paper);
                }
                break;
            case 1: // tiny desktop with a copying marquee in the caption
                box(-24,top-5,48,6,dark);box(-23,top-4,46,4,dim);
                for(int i=0;i<9;i++)box(-22+i*4,top-3,3,2,i<1+drive*8?ink:dark);
                box(18,top-4,4,4,paper);line(19,top-3,21,top-1,dark);line(19,top-1,21,top-3,dark);
                for(int x:{-24,22}){box(x,top,2,-top,dark);box(x,top,1,-top,ink);}
                box(-24,-2,48,2,dark);box(-23,-2,46,1,paper);
                {
                    const int x=14+sway+juce::roundToInt(4*bob),y=top+5-lift;
                    for(int j=0;j<7;++j)box(x,y+j,1+j,1,dark);
                    for(int j=2;j<6;++j)box(x+1,y+j,j-1,1,paper);
                    box(x+3,y+6,2,3,dark);box(x+4,y+6,1,2,paper);
                }
                break;
            case 2: // Luna bouncing taskbar buttons
                for(int i=-3;i<=3;i++){
                    const int y=-4-(std::abs(i)==3?lift:0);
                    g.setColour(dark);g.fillRoundedRectangle(i*8-4.f,(float)y,8,5,2);
                    g.setColour(i<0?shine:ink);g.fillRoundedRectangle(i*8-3.f,y+.5f,6,3,1.4f);
                    box(i*8-2,y+1,3,1,paper);
                }
                for(int i:{-1,1}){
                    const float x=21*i+sway, y=top+12-lift+3*i*bob;
                    oval(x,y,11,11,dark);oval(x,y,9,9,i==-1?shine:ink);
                    oval(x-1,y-2,4,2,paper);oval(x+i*3,y+10,4,4,dark);oval(x+i*3,y+10,3,3,ink);
                }
                break;
            case 3: // chrome wings unfold with the beat
                for(int j:{-1,1})for(int i=0;i<4;i++){
                    const int x=j*(28-2*i+juce::roundToInt(drive*3)),y=top+10+6*i-lift-juce::roundToInt(2*std::sin(phase+i*.68f));
                    juce::Path feather; feather.addTriangle(7.f*j,-4.f,x,y,x-4.f*j,y+9.f);
                    g.setColour(i%2?ink:paper);g.fillPath(feather);g.setColour(dark);g.strokePath(feather,juce::PathStrokeType(1.f));
                    line(8*j,-4,x-2*j,y+4,dim);
                    if(i==0)star(x,y,2+sparkle,shine);
                }break;
            case 4: // liquid satellite droplets
                for(int i=0;i<6;i++){
                    const float x=(i%2?1.f:-1.f)*(21+2*std::sin(phase+i)), y=-6-10*(i/2)-lift+2*std::cos(phase+i);
                    const float r=3+(i%3)*1.6f+drive*2;
                    oval(x,y,r+2,r+2,dark);oval(x,y,r,r,ink);oval(x-1,y-1,r*.47f,r*.36f,paper);
                }
                oval(0,-3,39+lift*2,5,dim);rim(0,-3,39+lift*2,5,ink);break;
            case 5: // paper fans
                for(int j:{-1,1})for(int i=0;i<5;i++){
                    const int x=j*(16+i*3+juce::roundToInt(arc*2)),y=-23+4*i-lift-juce::roundToInt(2*std::sin(phase+i*.63f));
                    juce::Path leaf;leaf.addTriangle(j*9.f,0.f,x,y,x+3*j,y+4);
                    g.setColour(i%2?ink:paper);g.fillPath(leaf);g.setColour(dark);g.strokePath(leaf,juce::PathStrokeType(.7f));
                }
                for(int j:{-1,1}) {
                    oval(j*22,top+3-lift,6+sparkle,6+sparkle,dark);oval(j*22,top+3-lift,4+sparkle,4+sparkle,shine);
                }
                break;
            case 6: // glass bell
                oval(0,-22-.5f*lift,49+lift,41+lift,ink.withAlpha(.18f));
                rim(0,-22-.5f*lift,49+lift,41+lift,dim);rim(0,-22-.5f*lift,47+lift,39+lift,paper);
                star(-18,top+2-lift,3+sparkle,paper);star(23,top+13,3,shine);
                for(int i=0;i<3;i++){
                    const float a=phase-i*.14f;
                    oval((24+.5f*lift)*std::sin(a),-22-.5f*lift-(20+.5f*lift)*std::cos(a),3-i*.7f,3-i*.7f,paper);
                }
                break;
            case 7: // perspective laser stage
                for(int i=-3;i<=3;i++)line(i*5+sway,-12,i*10,0,ink);
                for(int i=0;i<4;i++)box(-15-4*i,-12+3*i,30+8*i,1,shine);
                for(int j:{-1,1}){
                    line(j*23,-4,j*28+sway,top-lift,shine);
                    line(j*23,-4,j*(14+9*arc)+sway,top-lift,ink);
                    line(j*23,-4,j*(14+9*arc)+sway+2,top-lift,dim);
                    star(j*23,-4,3+sparkle,paper);
                }
                break;
            case 8: // CRT trace and terminal prompt
                box(-23,top,46,-top,dark.withAlpha(.78f));
                for(int y=top;y<0;y+=4)box(-23,y,46,1,dim.withAlpha(.62f));
                box(-23,top+juce::roundToInt(-top*arc),46,1,ink.withAlpha(.38f));
                for(int j:{-1,1}){
                    const int x=j*20;
                    for(int i=0;i<7;i++)box(x-1,-5-3*i,3,2,i<=lift?ink:dim);
                }
                line(-21,top-4,-17,top-2,ink);line(-17,top-2,-21,top,ink);
                box(-15,top-1,5,1,paper); break;
            case 9: // MiniDisc shell and hub
                g.setColour(dim.withAlpha(.79f));g.fillRoundedRectangle(-24,top,48,-top,5);
                g.setColour(ink);g.drawRoundedRectangle(-24,top,48,-top,5,1.3f);
                disc(-19,top+10-lift,8);box(17,top+2,4,10,dark);
                box(18,top+10-lift,2,lift+1,shine);
                for(int i=0;i<5;i++)box(13+i*2,-4,1,2,paper);
                {
                    const float x=-19.f+arc*6,y=top+11.f-lift;
                    line(-12,top+2,x,y,dark);oval(x,y,3,3,paper);
                    box(15,top+15,7,4,dark);box(16,top+16,juce::roundToInt(1+treble*4),2,ink);
                }
                break;
            case 10: // VCD duet
                disc(-21,-9-lift+juce::roundToInt(3*bob),7);disc(21,top+9+lift-juce::roundToInt(3*bob),6);
                for(int i=0;i<14;i++)box(i*4-27,-3,3,2,(float)i<drive*14?shine:dim);
                star(-17,top+2-lift,3+sparkle,shine);break;
            case 11: // surf
                for(int i=-14;i<=14;i++){
                    const int y=-4-juce::roundToInt((2+drive*3)*std::sin(phase+i*.6f)) - lift/2;
                    box(i*2,y,2,-y,dim);box(i*2,y,2,1,ink);
                }
                {
                    const int x=sway-30+juce::roundToInt(2*bob),y=top+10-lift-juce::roundToInt(8*arc);
                    y2k::millennium::drawDolphin(g,{x,y,18,10},ink,paper);
                    oval(x+3,y+11,2,2,paper);oval(x+8,y+14,2,2,ink);
                }
                star(21,-12-lift,3+sparkle,shine);break;
            case 12: // tilted photo booth print, one heart stamp
                g.addTransform(juce::AffineTransform::rotation(-.09f+.045f*drive+.033f*bob).translated(0.f,-1.5f));
                box(-23,top,46,-top,paper);box(-21,top+2,42,-top-7,ink.interpolatedWith(paper,.57f));
                g.setColour(dark);g.drawRect(-23,top,46,-top,1);
                box(-20,top-1,12,3,shine);
                for(int i=0;i<3;++i)box(-18+i*4,top,1,2,paper);
                heart(21,top+6-lift,C(0xffff5e98));star(-20,-9-lift,3+sparkle,ink);
                box(12,-4,7,1,shine);box(14,-3,6,1,ink);box(-19,-4,6,1,dark);
                break;
            case 13: // twin speaker stacks
                for(int j:{-1,1}){
                    int x=j*22;
                    box(x-6,-25,12,25,dark);box(x-5,-24,10,23,dim);
                    for(int y:{-18,-7}){
                        const float d=4+5*(y==-18?treble:drive)*(1.f-juce::jmax(0.f,-j*balance)*.55f);
                        oval(x,y,10,10,dark);rim(x,y,d,d,ink);oval(x,y,3,3,shine);
                    }
                    for(int i=0;i<4;i++)box(x-6+3*i,-28-lift,2,2,dim.interpolatedWith(shine,juce::jlimit(0.f,1.f,drive*4-i)));
                }break;
            case 14: // antenna and battery
                for(int i=0;i<4;i++){
                    box(-28+i*3,top+8-i*2,2,2+i*2,i<1+drive*3?ink:dim);
                    box(19+i*2,top+2,1,3,i<1+treble*3?shine:dim);
                }
                g.setColour(ink);g.drawRect(17,top,11,7,1);box(28,top+2,1,3,ink);
                for(int i=0;i<9;i++)box(-22+5*i,-4,4,3,i<5?dim:ink);
                {
                    const int x=-23+sway,y=-11-lift-juce::roundToInt(arc*3);
                    box(x-6,y-4,13,9,dark);box(x-5,y-3,11,7,paper);
                    for(int i=0;i<6;i++)for(int sign:{-1,1})box(x+sign*i,y+1-i,1,1,dark);
                    if(joy>.26f)heart(21,top+13,shine);
                }
                break;
            case 15: // sparkling soda
                for(int i=0;i<7;i++){
                    const float x=(i%2?1.f:-1.f)*(17+i+2*std::sin(i+phase));
                    const float age=phase01(i*2.f/7.f);
                    const float y=-3.f-age*35.f;
                    const float fade=juce::jlimit(0.f,1.f,std::sin(age*juce::MathConstants<float>::pi)*3.f);
                    const float r=4+(i%3)*2+drive*2;
                    oval(x,y,r,r,ink.withAlpha(.36f*fade));rim(x,y,r,r,(i%2?shine:ink).withAlpha(fade));
                    oval(x-1,y-1,2,2,paper.withAlpha(fade));
                }break;
            case 16: // focus on the moving subject
                for(int j:{-1,1})for(int k:{-1,1}){
                    const int x=j*(25-lift/2)+sway,y=k<0?top-lift/2:-2;
                    box(x-(j>0?7:0),y,9,2,dark);box(x,y-(k>0?6:0),2,8,dark);
                    box(x-(j>0?6:0),y,8,1,ink);box(x,y-(k>0?5:0),1,7,ink);
                }
                oval(-18+sway,top+6,4+2*drive,4+2*drive,C(0xffff3344));
                for(int j=0;j<5;j++)box(9+2*j+sway,top+4,1,3,j<1+treble*4?ink:dim);
                break;
            case 17: // speed lines and chequered flags
                for(int j:{-1,1}){
                    line(j*17,-2,j*24,top+4-lift,dark);
                    for(int i=0;i<4;i++)for(int k=0;k<3;k++)
                        box(j*(21+2*i),top+5+2*k-lift+juce::roundToInt(std::sin(phase+i)),2,2,(k+i)%2?dark:paper);
                    for(int k=0;k<3;k++){
                        const int width=7+lift-k+juce::roundToInt(1.8f*std::sin(phase+k));
                        box(j>0?16:-16-width,-5-3*k,width,2,k%2?ink:shine);
                    }
                }break;
        }
    }
}
