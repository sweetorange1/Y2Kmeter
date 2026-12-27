#pragma once

#include "source/ui/ThemeExclusive.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/MillenniumDolphin.h"

namespace y2k::exclusive
{
    // One design grid for native, WSZ and freeform skins. Deflections are
    // always the player's 19 real spectrum bands (including follower mode).
    inline void deck (juce::Graphics& g, juce::Rectangle<float> rect,
                      const std::array<float,19>& bars, const std::array<float,19>& peaks,
                      const std::array<juce::Colour,16>& ramp, bool backing, float phase = 0.f)
    {
        if (rect.isEmpty() || !g.clipRegionIntersects (rect.getSmallestIntegerContainer())) return;
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion(rect.toNearestInt());
        const auto bg = juce::Colour(0xff060d18);
        if (backing) { g.setColour(bg); g.fillRect(rect); }
        g.addTransform(juce::AffineTransform::scale(rect.getWidth()/76.f,rect.getHeight()/16.f)
                       .translated(rect.getX(),rect.getY()));
        const bool mapped=!ramp.front().isTransparent();
        const auto tone=PinkXP::Craft::readableAccentOn(mapped?ramp[8]:PinkXP::chartAnchor,bg,6.5f);
        const auto cap=PinkXP::Craft::readableAccentOn(mapped?ramp[15]:PinkXP::accent2,bg,7.f)
                       .interpolatedWith(juce::Colours::white,.3f);
        const auto dim=tone.withAlpha(.36f);
        const int style=index();
        const auto box=[&](float x,float y,float w,float h,juce::Colour c){
            g.setColour(c); g.fillRect(juce::Rectangle<float>(x,y,w,h));
        };
        const auto line=[&](float x,float y,float x1,float y1,juce::Colour c){
            g.setColour(c);g.drawLine(x,y,x1,y1,1.f);
        };
        const auto ring=[&](float x,float y,float d,juce::Colour c){
            g.setColour(c);g.drawEllipse(x-d/2.f,y-d/2.f,d,d,1.f);
        };

        constexpr float tau = juce::MathConstants<float>::twoPi;
        const auto val=[&](int i){return juce::jlimit(0.f,1.f,bars[(size_t)juce::jlimit(0,18,i)]);};
        const auto sample=[&](int i){return .55f*val(i)+.225f*(val(i-1)+val(i+1));};
        const auto turn=[&](float offset){const float u=phase/tau+offset;return u-std::floor(u);};
        const auto spin=[&](float x,float y,float r) {
            const float dx=r*std::sin(phase), dy=-r*std::cos(phase);
            line(x+.42f*dx,y+.42f*dy,x+dx,y+dy,cap);
            line(x-.52f*dx,y-.52f*dy,x-dx,y-dy,tone);
        };
        const float bass=juce::jmax(val(0),val(1),val(2));
        const float air=juce::jmax(val(15),val(16),val(17),val(18));
        const float across=.5f-.5f*std::cos(phase);
        for (int i=0; i<19; ++i)
        {
            const float x=4.f*i,v=val(i),h=12.f*v+1.f;
            const float p=juce::jlimit(0.f,1.f,peaks[(size_t)i]);
            const float next=val(i+1);
            const float u=sample(i);
            switch(style)
            {
                case 0: // Pixel skyline, moving light in the windows, actual peak ledges
                    for(int j=0;j<7;++j) {
                        const float power=juce::jlimit(0.f,1.f,6*v-j+.5f);
                        box(x,14.f-2*j,3,1,tone.withAlpha(.14f+.86f*power));
                    }
                    box(x,juce::roundToInt(12.f-12*p),2,2,cap);
                    box(x+1,14,1,1,cap.withAlpha(.5f+.5f*std::cos(phase-i*.33f)));break;
                case 1: // File-copy activity over a moving transfer meter
                    box(x,12-h*.7f,3,h*.7f+1,dim); box(x,11-h*.7f,2,1,cap);
                    box(x,14,3,2,tone.withAlpha(.24f+.76f*juce::jlimit(0.f,1.f,19*bass-i)));
                    if (i<3) {
                        const float a=turn(i/3.f)*84-6;
                        line(a,1,a+3,4,tone);line(a+3,4,a,7,tone);
                    }
                    break;
                case 2: // Rounded Luna buttons and a glint passing from key to key
                    g.setColour(tone);g.fillRoundedRectangle(x,14-h,3.6f,h+1,1.7f);
                    box(x+1,15-h,2,1,cap);
                    box(x,2,2,1,cap.withAlpha(.22f+.78f*std::pow(juce::jmax(0.f,std::cos(phase-i*.33f)),6.f)));
                    break;
                case 3: // Alternating folded chrome vanes
                    line(x,8,x+2,7-.47f*h,cap);line(x+2,7-.47f*h,x+4,8,tone);
                    line(x,8,x+2,9+.47f*h,tone);line(x+2,9+.47f*h,x+4,8,dim);
                    line(x+2,7-.47f*h,x+2,9+.47f*h,cap.withAlpha(.32f+.26f*std::sin(phase-i*.4f)));break;
                case 4: // Liquid bridge and slowly breathing mercury pool
                    line(x,13-10*u,x+4,13-10*sample(i+1),tone);
                    g.setColour(tone);g.fillEllipse(x,11-10*u,4.4f,4);
                    box(x+1,12-10*u,1,1,cap);
                    box(x,14-1.2f*u,4,2+1.2f*u,dim);break;
                case 5: // Twin pen traces with a scanning nib
                    line(x,12-h*.65f,x+4,12-(1+12*next)*.65f,tone);
                    box(x+1,2+10*p,2,1,cap);box(x,14,(i%3==0)?3:1,1,dim);
                    if(i==18){const float xx=74*across;line(xx,1,xx,13,dim);box(xx-1,13,3,2,cap);}
                    break;
                case 6: // Six lenses magnifying a continuous band trace
                    line(x,12-8*u,x+4,12-8*sample(i+1),dim);
                    if (i%3==1){
                        const float cy=10-4*u, d=5.5f+6*u;
                        ring(x+2,cy,d,i%2?cap:tone);
                        box(x+.7f,cy-.28f*d,2,1,cap);
                    }
                    break;
                case 7: // Perspective runway with advancing cross lights
                    line(38+(x-38)*.42f,9,x,16,dim);
                    line(x,9-h*.55f,x+4,9-(1+12*next)*.55f,tone);
                    box(x,9,4,1,cap);
                    if(i==18)for(int j=0;j<2;++j) {
                        const float d=turn(.5f*j), y=9.f+7*d*d;
                        line(0,y,76,y,cap.withAlpha(.45f));
                    }
                    break;
                case 8: // Phosphor sweep with an amplitude-dependent flyback
                    box(x,7-h*.47f,1,2+h,dim);box(x+1,7-h*.47f,2,1,tone);
                    box(x+1,8+h*.51f,2,1,cap);box(x,8,3,1,dim);
                    if (i==18) {
                        const float cursor=turn(0)*76;
                        line(cursor,1,cursor,15,tone);box(cursor-1,7,2,2,cap);
                    }
                    break;
                case 9: // MD cartridge with a rotating pickup arm
                    if(i==0) {
                        box(1,1,14,14,dim);ring(8,8,12,cap);ring(8,8,3+3*bass,tone);
                        spin(8,8,5.6f);box(12,2,2,3,cap);
                    }
                    box(17+i*3,14-h,2,h,tone);box(17+i*3,14-h,2,1,cap);break;
                case 10: // Disc and two karaoke lanes with travelling lyric fill
                    if(i==0) {ring(9,8,14,tone);ring(9,8,5,cap);spin(9,8,6.5f);}
                    box(19+i*3,7-h*.46f,2,h*.46f,tone.interpolatedWith(cap,juce::jlimit(0.f,1.f,19*bass-i)));
                    box(19+i*3,9,2,1+6*p,dim.interpolatedWith(cap,juce::jlimit(0.f,1.f,19*air-i)));
                    break;
                case 11: // Dolphin breaks the surface of the crest
                    box(x,15-h*.59f,3,1+h*.59f,dim);
                    box(x,15-h*.59f,3,1,tone);
                    if (i==18) {
                        const int left=juce::roundToInt(27+5*std::sin(phase));
                        const int top=juce::roundToInt((1.f-bass)*4);
                        y2k::millennium::drawDolphin(g,{left,top,21,12},cap,tone);
                        box(left-3,top+8,1,1,cap);box(left+22,top+6,1,1,cap);
                    }
                    break;
                case 12: // Six sticker stamps, lifted by neighbouring frequency bands
                    if(i%3==0 && i<18){
                        const float y=juce::roundToInt(8.f-7.f*sample(i+1));
                        box(x+3,y,3,2,tone);box(x+8,y,3,2,tone);
                        box(x+2,y+2,10,2,tone);box(x+3,y+4,8,1,tone);
                        box(x+4,y+5,6,1,tone);box(x+6,y+6,2,1,cap);box(x+3,y+1,2,1,cap);
                        box(x+2,15,10,1,dim);
                    }
                    break;
                case 13: // Perforated stub and sweeping barcode reader
                    box(x,1,2,1,cap);box(x,3,1+(i*3%5)/2,2+h*.7f,tone);box(x,14,3,1,dim);
                    if(i==18)line(0,4+across*8,75,4+across*8,cap);
                    break;
                case 14: // Signal strength and treble-powered battery
                    if(i<15) {
                        const float level=(i%5)*2.f+2;
                        box(x,15-level-4*v,3,level+4*v,tone.withAlpha(.34f+.66f*juce::jmin(1.f,v*3.f)));
                    } else if(i==15) {
                        g.setColour(tone);g.drawRect(60,4,14,8);box(74,6,2,4,tone);box(62,6,10*air,4,cap);
                    }
                    break;
                case 15: // Carbonation under a rising froth line
                    if(i%2==0) {
                        const float d=turn(.185f*i),y=14-11*d;
                        const float size=std::sin(tau*.5f*d);
                        ring(x+2,y,1.4f+(2.6f+u*2.f)*size,(i%4?tone:cap).withAlpha(juce::jlimit(0.f,1.f,4*size)));
                    }
                    line(x,14-4*v,x+4,14-4*next,dim);break;
                case 16: // DV focus brackets above the waveform
                    box(x,8-h*.45f,2,h,dim);box(x,8-h*.45f,2,1,tone);
                    if(i==18) for(int sign:{-1,1})for(int side:{-1,1}){
                        const float cx=38.f+side*(10.f+6.f*bass)+6.f*std::sin(phase),cy=8.f+sign*6.f;
                        line(cx,cy,cx-5*side,cy,cap);line(cx,cy,cx,cy-4*sign,cap);
                    }
                    break;
                default: // Slanted shift-light bank with graduated rev limiter
                    for(int j=0;j<3;j++) line(x+j,15,x+j+3,14-h,i>14?cap:tone);
                    box(x,0,3,1,dim.interpolatedWith(cap,juce::jlimit(0.f,1.f,19*bass-i)));break;
            }
        }
    }
}
