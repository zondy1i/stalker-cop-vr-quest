#include "copvr/grenade_primer.hpp"
#include <cassert>
#include <iostream>

int main() {
    using copvr::GrenadePrimer;
    for (float sign : {-1.f,1.f}) {
        GrenadePrimer p;
        const copvr::Vec3 start={sign*.035f,.015f,.005f};
        const auto half=start+copvr::Vec3{sign*.04f,0,0};
        const auto end=start+copvr::Vec3{sign*.08f,0,0};
        assert(!p.update(1,0,true,0,start));
        assert(!p.update(1,0,true,1,start));
        assert(p.isPulling()&&p.drag().length()==0);
        assert(!p.update(1,0,true,1,half));
        assert((p.drag()-(half-start)).length()<1e-6f);
        auto cancelled=p;
        assert(!cancelled.update(1,0,true,0,half));
        assert(!cancelled.isPulling()&&!cancelled.pulled()&&cancelled.drag().length()==0);
        assert(!cancelled.update(1,0,true,1,half));
        assert(cancelled.isPulling()&&cancelled.drag().length()==0);
        auto lost=p;
        assert(!lost.update(1,0,false,1,end));
        assert(!lost.isPulling()&&lost.drag().length()==0);
        assert(!lost.update(1,0,true,1,end)&&!lost.isPulling());
        auto shortcut=p;
        assert(shortcut.update(1,1,true,1,half));
        assert(!shortcut.isPulling()&&!shortcut.pulled()&&shortcut.drag().length()==0);
        assert(p.update(1,0,true,1,end));
        assert(!p.isPulling()&&p.pulled()&&(p.drag()-(end-start)).length()<1e-6f);
        assert(!p.update(1,0,true,1,end));
    }
    std::cout<<"PASS: both directions, grip offset, partial drag, cancellation, re-grab, tracking loss, shortcut, single detach\n";
}
