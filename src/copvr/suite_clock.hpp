#pragma once
#include <array>
#include <cstdint>
#include <cmath>

namespace copvr::suite {
// One tick per stereo pair, on the engine thread. All validation happens in
// dedicated blocks; a failed individual mode can never enter a combination.
class Clock {
    struct Window {
        double ms{};
        unsigned frames{};
        double mean()const{return frames>=100&&ms>12500.?ms/frames:0.;}
    };
    Window measured[17]{};
    double epoch{},last{};
    unsigned requested{},validated{},samples{},pending{};
    bool hadFrame{},running{};
    static unsigned solo(unsigned i){return 1u<<(i<4?i:7-i);}
    static unsigned wanted(unsigned b,unsigned pick){
        if(b>=1&&b<=4)return solo(b-1);
        if(b>=5&&b<=21)return (b-5)%2?solo((b-6)/2):0;
        if(b==22||b==24||b==25)return pick;
        return 0;
    }
    void select(){
        for(unsigned i=0;i<4;++i){
            const auto mode=solo(i);
            if(!(validated&mode)||(failed&mode))continue;
            double sum=0;bool better=true;
            for(unsigned k:{i,7-i}){
                const auto n=1+2*k;
                const double x=measured[n].mean(),a=measured[n-1].mean(),b=measured[n+1].mean();
                if(x<=0||a<=0||b<=0||x>=(a+b)*.5){better=false;break;}
                sum+=(a+b)*.5/x-1.;
            }
            if(better&&sum>=.02)pick|=mode;
        }
    }
public:
    unsigned block{},mode{},failed{},pick{},frame{},used{},postEyes{};
    bool check{},combinedFailed{},done{};
    bool verification()const{return (block>=1&&block<=4)||block==22;}
    double duration()const{return (verification()||block==0)?8000.:16000.;}
    unsigned target()const{return requested;}
    unsigned passes()const{return samples;}
    unsigned accepted()const{return validated;}
    void reject(){
        if(block>=22)combinedFailed=true;
        else failed|=requested;
        mode=0;pending=0;
    }
    void primary(bool ok,unsigned flags){
        used|=flags;
        if(!ok||((flags&7)!=(mode&7)))reject();
        else if(check)pending|=flags&7;
    }
    void finalEye(unsigned eye,bool ok){
        if(!(mode&8)||eye>1)return;
        if(!ok){reject();return;}
        postEyes|=1u<<eye;
        if(postEyes==3){used|=8;if(check)pending|=8;}
    }
    bool tick(double now,unsigned id){
        if(done)return false;
        const bool start=!running;
        if(start){running=true;epoch=last=now;}
        if(hadFrame){
            if(mode&&((used&mode)!=mode||(check&&pending!=mode)))reject();
            if(check&&mode&&pending==mode)++samples;
            if(block>=5&&block<=21&&last-epoch>=800&&now-epoch<15200&&now>last){
                auto& w=measured[block-5];w.ms+=now-last;++w.frames;
            }
        }
        bool changed=start;
        if(now-epoch>=duration()){
            if(verification()&&requested){
                if(samples!=2||!mode)reject();
                else if(block<5)validated|=requested;
            }
            if(block==21)select();
            if((block==21&&!pick)||block==26||(block==22&&combinedFailed)){
                done=true;mode=0;check=false;return true;
            }
            ++block;epoch=now;samples=0;changed=true;
            requested=wanted(block,pick);
            mode=(failed&requested)||combinedFailed?0:requested;
        }
        frame=id;used=postEyes=pending=0;last=now;hadFrame=true;
        check=verification()&&mode&&samples<2&&now-epoch>=(samples?3600.:1200.);
        return changed;
    }
};
inline Clock session;
}
