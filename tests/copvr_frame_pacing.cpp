#include "../src/copvr/frame_pacing.hpp"
#include <cassert>
#include <iostream>
#include <vector>

int main(){
    using namespace copvr;
    FramePacing meter;
    std::vector<PacingStats> windows;
    auto collect=[&](PacingStats s){windows.push_back(s);};
    double wall=4000.;
    std::int64_t predicted=1000000000;
    unsigned frame=99;
    auto push=[&](int hz,bool warp,int periods){
        wall+=1000.*periods/hz;
        predicted+=std::int64_t(1.e9*periods/hz+.5);
        meter.submit(frame++,wall,predicted,hz,warp,warp,periods>2,true,collect);
    };
    for(int k=0;k<361;k++)push(90,true,2);
    assert(windows.size()==2);
    for(const auto& w:windows){
        assert(w.target==45 && std::abs(w.fps-45)<.001 && w.intervals==180);
        assert(w.warpPairs==180 && w.directPairs==180 && !w.predictedGaps && !w.over35);
        assert(std::abs(w.p99-1000./45.)<1.e-6);
    }
    for(int k=0;k<181;k++)push(72,false,1);
    assert(windows.size()==3 && windows.back().target==72);
    assert(!windows.back().warpPairs && std::abs(windows.back().fps-72)<.001);
    meter.pause(collect);
    wall+=12000.;
    for(int k=0;k<181;k++)push(72,true,k==64?14:k==67?4:2);
    auto w=windows.back();
    assert(windows.size()==4 && w.target==36 && w.skipFlags==2);
    assert(w.over35==2 && w.over50==2 && w.predictedGaps==2 && w.peak>194 && w.peak<195);
    assert(w.p95<28 && w.p99>55 && w.p99<56);
    push(72,true,6);
    frame+=9;wall+=5000.;push(72,true,2);
    assert(windows.size()==5 && windows.back().intervals==1 && windows.back().peak<84);
    meter.pause(collect);
    meter.submit(1,5000.,0,72,false,false,false,true,collect);
    meter.submit(2,5053.,0,72,false,false,false,true,collect,{5008.,5010.,5025.,5030.,5038.,true});
    meter.submit(3,5070.,0,72,false,false,false,true,collect,{5054.,5055.,0.,0.,5069.,false});
    meter.pause(collect);
    auto peak=windows.back();
    assert(peak.peak==53 && peak.peakFrame==2 && peak.slow.valid && peak.slow.asynchronous);
    auto split=peak.slow;
    assert(split.pre==8 && split.begin==2 && split.draw==15 && split.queue==5 &&
        split.resolve==8 && split.end==15);
    assert(split.pre+split.begin+split.draw+split.queue+split.resolve+split.end==peak.peak);
    const auto direct=PacingBreakdown::measure(100.,150.,{102.,103.,0.,0.,146.,false});
    assert(direct.valid && !direct.asynchronous && direct.draw==43 && !direct.queue && !direct.resolve && direct.end==4);
    assert(!PacingBreakdown::measure(100.,150.,{102.,103.,145.,143.,148.,true}).valid);
    assert(!PacingBreakdown::measure(100.,150.,{99.,103.,130.,135.,149.,true}).valid);
    assert(!PacingBreakdown::measure(100.,150.,{}).valid);
    meter.submit(10,7000.,0,72,false,false,false,true,collect);
    for(unsigned i=1;i<=360;++i){
        const auto start=7000.+16.*(i-1)+(i>180?44.:0.);
        meter.submit(i+10,start+(i==180?60.:16.),0,72,false,false,false,true,collect,
            {start+1.,start+2.,start+5.,start+7.,start+9.,true});
    }
    assert(windows[windows.size()-2].peakFrame==190 && windows[windows.size()-2].slow.end==51.);
    assert(windows.back().peakFrame==191 && windows.back().peak==16. && windows.back().slow.end==7.);
    std::cout<<"PASS 45/90, 72 native, 36/72, frame stalls and menu gaps\n";
}
