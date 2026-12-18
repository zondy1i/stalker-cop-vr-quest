#include "copvr/weapon_mirror.hpp"
#include <cassert>
#include <cmath>
#include <initializer_list>

namespace {
struct Vector {
    float x,y,z;
    void invert() { x=-x; y=-y; z=-z; }
};
struct Frame {
    Vector i,j,k,c;
    void transform_tiny(Vector& out,Vector p) const {
        out={c.x+i.x*p.x+j.x*p.y+k.x*p.z,
             c.y+i.y*p.x+j.y*p.y+k.y*p.z,
             c.z+i.z*p.x+j.z*p.y+k.z*p.z};
    }
};
void check(Vector a,Vector b) {
    assert(std::fabs(a.x-b.x)<1.e-6f && std::fabs(a.y-b.y)<1.e-6f && std::fabs(a.z-b.z)<1.e-6f);
}
}

int main() {
    const Frame rigid{{0,0,-1},{0,1,0},{1,0,0},{2,3,4}};
    for(bool mirror:{false,true}) {
        const auto model=copvr::weaponFrame(rigid,mirror);
        assert(copvr::reversesWinding(model)==mirror);
        const auto roundTrip=copvr::weaponFrame(model,mirror);
        check(roundTrip.i,rigid.i);
        check(model.c,rigid.c);
        check(model.k,rigid.k);
        for(int side:{0,1}) {
            const auto source=copvr::weaponModelSide(side,mirror);
            const Frame part{{0,1,0},{-1,0,0},{0,0,1},{.03f,.02f,-.05f}};
            const Frame motion=copvr::weaponMotion(part,mirror);
            assert(!copvr::reversesWinding(motion));
            Vector authored,palm,handWorld,modelWorld;
            part.transform_tiny(authored,{source?.013f:-.013f,.027f,.018f});
            motion.transform_tiny(palm,{side?.013f:-.013f,.027f,.018f});
            check(palm,copvr::weaponLocalPoint(authored,mirror));
            check(authored,copvr::weaponLocalPoint(palm,mirror));
            rigid.transform_tiny(handWorld,palm);
            model.transform_tiny(modelWorld,authored);
            check(handWorld,modelWorld);
        }
    }
}
