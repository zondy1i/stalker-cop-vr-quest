#pragma once
#include <atomic>
#include <cstdint>
namespace copvr::arch {
enum Bits : unsigned { bridge=1, queue=2, front=4, collector=8, graphics=6, all=15 };
// One writer (game thread). Only the published mode is read by GC workers.
// The clock starts on the first stereo primary pass, never during loading.
struct Series {
    bool cpu{}, ready{}, started{}, done{}, check{};
    unsigned block{}, mode{}, failed{}, verified{}, checks{};
    double since{}, next{};
    unsigned target() const {
        if(block==0||block>=22)return 0;
        if(block<=4)return cpu?(block==4?15u:0u):(block==1?2u:block==2?4u:block==3?6u:15u);
        if(block%2)return 0;
        unsigned index=(block-6)/2;
        if(index>3)index=7-index;
        constexpr unsigned table[2][4]={{2,4,6,15},{1,8,9,15}};
        return table[cpu][index];
    }
    unsigned duration() const { return block==0?24000u:block<=4?5000u:16000u; }
    bool verifying()const{return block>=1 && block<=4;}
    bool blocked(unsigned m)const{
        for(unsigned n=1;n<16;n++)if((failed&(1u<<n)) && (m&n)==n)return true;
        return false;
    }
    void reject() { failed|=1u<<target(); mode=0; check=false; }
    void image(bool ok) {
        if(!check)return;
        check=false;
        if(!ok){reject();return;}
        if(++checks==2)verified|=1u<<target();
    }
    bool tick(double now) {
        if(!ready||done)return false;
        bool change=false;
        if(!started||now-since>=duration()){
            if(started){
                if(verifying()&&target()&&checks!=2)reject();
                ++block;
                // CPU needs a combined image check only.
                if(cpu&&block==1)block=4;
            }
            started=true; since=now; next=now+350; checks=0; change=true;
            done=block==22;
            mode=target();
            if(blocked(mode)||(!verifying()&&(mode&graphics)&&!(verified&(1u<<mode))))mode=0;
        }
        check=verifying()&&mode&&checks<2&&now>=next;
        if(check)next=now+1200;
        return change;
    }
};
inline Series session;
inline std::atomic<unsigned> published{0};
}

