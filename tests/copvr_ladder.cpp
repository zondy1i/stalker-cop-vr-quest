#include <cassert>
#include <cmath>
#include <initializer_list>
#include "copvr/ladder_motion.hpp"
using namespace copvr::ladder;

int main()
{
    assert(!manual(.5f) && manual(-.99f) && manual(1.f));
    assert(manual(.22f,-.97f) && manual(.89f,.04f) && !manual(.2f,.15f));
    assert(reachable(1.45f,2.7f,.58f,.61f,-.034f,.23f,.16f));
    assert(reachable(.9f,1.04f,-1.1f,1.6f,.2f,.45f,-1.2f));
    assert(!reachable(3.f,2.7f,0,.4f,0,.3f,0));
    assert(!reachable(1.f,2.7f,.7f,.4f,0,.3f,0));
    assert(!reachable(1.f,2.7f,0,.4f,.4f,.3f,0));
    assert(!reachable(1.f,2.7f,0,.4f,0,-.3f,0));
    assert(canFinish(.01f,1.6f,1.1f) && !canFinish(-.01f,1.6f,1.1f));
    assert(!canFinish(.01f,.03f,.95f) && !canFinish(.01f,1.6f,2.5f));
    assert(overLip(0.f)==0.f && overLip(.7f)==1.f && overLip(1.f)<.00001f);
    assert(landingHeight(1.15f) && !landingHeight(-.3f) && !landingHeight(1.5f));
    assert(contactDepth(.35f-.16f, .35f)==0.f);
    assert(std::fabs(contactDepth(.35f-.13f, .35f)-.01f)<.00001f);
    for (int first : {0, 1})
    {
        Pull p{};
        float y[2] = {0.f, 0.f};
        float dy;
        auto& lead = p.hands[first];
        assert(!p.step(.01f,y,dy));
        assert(!lead.press(true, .9f)); // Already squeezed on load.
        assert(!lead.press(true, 0));
        assert(lead.press(true, .8f));
        p.grab(first, y[first]);
        assert(!lead.press(true,.45f) && lead.held);
        assert(p.step(.02f,y,dy) && dy == 0.f);
        y[first] -= .001f;
        assert(p.step(.02f,y,dy) && dy == 0.f);
        y[first] = -.05f;
        assert(p.step(.02f,y,dy) && std::fabs(dy-.05f)<.0001f);
        y[first] += .035f;
        assert(p.step(.02f,y,dy) && std::fabs(dy+.035f)<.0001f);
        const int other=1-first;
        p.grab(other,y[other]);
        y[first] += .11f;
        y[other] -= .04f;
        assert(p.step(.02f,y,dy) && std::fabs(dy-.04f)<.0001f);
        p.hands[other].press(true,0.f);
        assert(p.step(.02f,y,dy) && dy==0.f && p.driver==first);
        y[first] += 1.f;
        assert(p.step(.02f,y,dy) && dy==0.f);
        for(int i=0;i<5;++i) {
            assert(!lead.sample(true,false,0,0,.02f));
            assert(lead.held && p.step(.02f,y,dy) && dy==0.f);
        }
        y[first]-=.15f;
        assert(!lead.sample(true,true,.9f,y[first],.02f));
        assert(p.step(.02f,y,dy) && dy==0.f);
        assert(!lead.press(true,0.f) && !lead.held);
        for(int i=0;i<7;++i) assert(p.step(.02f,y,dy) && dy==0.f);
        p.grab(other,y[other]);
        assert(p.step(.01f,y,dy) && dy==0.f);
        p.hands[other].press(true,0.f);
        for(int i=0;i<8;++i) assert(p.step(.02f,y,dy) && dy==0.f);
        assert(!p.step(.03f,y,dy) && dy==0.f);
        p.grab(first,y[first]);
        for(int i=0;i<18;++i) {
            lead.sample(true,false,0,0,.02f);
            p.step(.02f,y,dy);
        }
        assert(!lead.held && !p.step(.02f,y,dy));
    }
    for (int i=1;i<=1000;++i)
    {
        float t=i*.001f;
        assert(lift(t)>=lift(t-.001f) && across(t)>=across(t-.001f));
        if (across(t)>.08f) assert(lift(t)>.999f);
    }
    assert(across(1.f)==1.f && lift(1.f)==1.f && lift(0)==0.f && across(0)==0.f);
}
