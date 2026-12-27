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
                      const std::array<juce::Colour,16>& ramp, bool backing)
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
        const float bass=juce::jmax(bars[0],bars[1],bars[2]);
        const float air=juce::jmax(bars[15],bars[16],bars[17],bars[18]);
        const auto val=[&](int i){return juce::jlimit(0.f,1.f,bars[(size_t)i]);};
        for (int i=0; i<19; ++i)
        {
            const float x=4.f*i, v=val(i), h=juce::roundToInt(12.f*v)+1.f;
            const float p=juce::jlimit(0.f,1.f,peaks[(size_t)i]);
            const float next=val(juce::jmin(18,i+1));
            switch(style)
            {
                case 0: // pixel skylines with alternating ledges
                    for(int k=0;k<7;++k) box(x,14.f-2*k,3,1,k<h*.5f?tone:dim);
                    box(x,juce::jmax(0.f,12.f-12*p),2,2,cap);
                    break;
                case 1: // marching file-copy progress boxes
                    box(x,12-h*.7f,3,h*.7f+1,dim); box(x,11-h*.7f,2,1,cap);
                    box(x,14,3,2,i<19*bass?tone:dim);
                    if (i==2 || i==8 || i==14) { line(x,2,x+3,5,tone); line(x+3,5,x,8,tone); }
                    break;
                case 2: // curved Luna buttons
                    g.setColour(tone);g.fillRoundedRectangle(x,14-h,3.6f,h+1,1.7f);
                    box(x+1,14-h,2,1,cap);box(x,2,2,1,dim);
                    break;
                case 3: // folded chrome vanes
                    line(x,8,x+2,7-.51f*h,cap);line(x+2,7-.51f*h,x+4,8,tone);
                    line(x,8,x+2,9+.51f*h,tone);line(x+2,9+.51f*h,x+4,8,dim);break;
                case 4: // droplets and mercury pool
                    g.setColour(tone);g.fillEllipse(x-1,12-h,5,4);
                    box(x+1,13-h,1,1,cap);line(x,14-h,x+4,13-12*next,dim);
                    box(x,14,4,2,tone);break;
                case 5: // paired minimalist traces
                    line(x,12-h*.65f,x+4,12-(1+12*next)*.65f,tone);
                    box(x+1,2+10*p,2,1,cap);box(x,14,(i%3==0)?3:1,1,dim);break;
                case 6: // lenses
                    ring(x+2,8.f,3.f+h*.68f,i%2?cap:tone);
                    box(x+1,7-h*.29f,1,1,cap);break;
                case 7: // perspective runway
                    line(38+(x-38)*.6f,9,x,16,dim);
                    line(x,9-h*.55f,x+4,9-(1+12*next)*.55f,tone);
                    box(x,9,4,1,cap); break;
                case 8: // phosphor sweep
                    box(x,7-h*.47f,1,2+h,dim);box(x+1,7-h*.47f,2,1,tone);
                    box(x+1,8+h*.51f,2,1,cap);box(x,8,3,1,dim);
                    if (i==18) box(x,12-air*10,3,3,tone);break;
                case 9: // MD cartridge
                    if(i==0) {box(1,1,14,14,dim);ring(8,8,11,cap);ring(8,8,4+3*bass,tone);box(12,2,2,3,cap);}
                    box(17+i*3,14-h,2,h,tone);box(17+i*3,14-h,2,1,cap);break;
                case 10: // disc and two karaoke lanes
                    if(i==0) {ring(9,8,14,tone);ring(9,8,5,cap);line(9,8,5+10*bass,1,cap);}
                    box(19+i*3,7-h*.46f,2,h*.46f,i<19*bass?cap:tone);
                    box(19+i*3,9,2,1+6*p,i<19*air?cap:dim);break;
                case 11: // submerged grid and jumping dolphin
                    box(x,15-h*.59f,3,1+h*.59f,dim);
                    box(x,15-h*.59f,3,1,tone);
                    if (i==18) y2k::millennium::drawDolphin(g,{26,juce::roundToInt((1.f-bass)*4),21,12},cap,tone);
                    break;
                case 12: // hand-stamped hearts
                    if(i%3==0 && i<18){
                        const float y=8.f-7.f*v;
                        box(x+3,y,3,2,tone);box(x+8,y,3,2,tone);
                        box(x+2,y+2,10,2,tone);box(x+3,y+4,8,1,tone);
                        box(x+4,y+5,6,1,tone);box(x+6,y+6,2,2,cap);box(x+3,y+1,2,1,cap);
                    }break;
                case 13: // ticket perforation + barcode
                    box(x,1,2,1,cap);box(x,3,1+(i*3%5)/2,2+h*.7f,tone);box(x,14,3,1,dim);break;
                case 14: // handset signal strength and battery
                    if(i<15) {
                        const float level=(i%5)*2.f+2;
                        box(x,15-level-4*v,3,level+4*v,v>.07f?tone:dim);
                    } else if(i==15) {
                        g.setColour(tone);g.drawRect(60,4,14,8);box(74,6,2,4,tone);box(62,6,2+bass*8,4,cap);
                    }break;
                case 15: // sparkling soda
                    ring(x+2,11-h*.6f,2+h*.34f,i%2?tone:cap);
                    ring(x,14,3.f+v,dim);break;
                case 16: // DV focus brackets
                    box(x,8-h*.45f,2,h,dim);box(x,8-h*.45f,2,1,tone);
                    if(i==0)for(int sign:{-1,1})for(int side:{-1,1}){
                        const float cx=38.f+side*(10.f+6.f*bass),cy=8.f+sign*6.f;
                        line(cx,cy,cx-5*side,cy,cap);line(cx,cy,cx,cy-4*sign,cap);
                    }break;
                default: // slanted shift-light bank
                    for(int j=0;j<3;j++) line(x+j,15,x+j+3,14-h,i>14?cap:tone);
                    box(x,0,3,1,i<19*bass?cap:dim);break;
            }
        }
    }
}
