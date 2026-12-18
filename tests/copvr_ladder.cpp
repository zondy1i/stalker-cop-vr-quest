#include <cassert>
#include <cmath>
#include <initializer_list>
#include "copvr/ladder_motion.hpp"
using namespace copvr::ladder;

int main()
{
    assert(!manual(.5f) && manual(-.99f) && manual(1.f));
    for (int i=0; i<8; ++i)
    {
        const float h=.291f+.30f*i;
        assert(deckRung(h, .58f, -.034f));
        assert(deckRung(h+.05f, -.25f, .05f));
        assert(!deckRung(h, .68f, -.034f));
        assert(!deckRung(h, 0.f, .2f));
        assert(!deckRung(h+.15f,0.f,-.034f));
    }
    for (float y=2.51f; y<3.1f; y+=.005f)
        assert(!deckRung(y, 0, -.034f));
    assert(contactDepth(.35f-.16f, .35f)==0.f);
    assert(std::fabs(contactDepth(.35f-.13f, .35f)-.01f)<.00001f);
    for (int first : {0, 1})
    {
        Pull p{};
        float y[2] = {0.f, 0.f};
        float dy;
        auto& lead = p.hands[first];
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
        assert(!lead.press(false,1.f) && !lead.held);
        assert(!p.step(.001f,y,dy) && dy==0.f);
        p.grab(other,y[other]);
        assert(p.step(.01f,y,dy) && dy==0.f);
        p.hands[other].press(true,0.f);
        assert(!p.step(.001f,y,dy) && dy==0.f);
    }
    for (int i=1;i<=1000;++i)
    {
        float t=i*.001f;
        assert(lift(t)>=lift(t-.001f) && across(t)>=across(t-.001f));
        if (across(t)>.08f) assert(lift(t)>.999f);
    }
    assert(across(1.f)==1.f && lift(1.f)==1.f && lift(0)==0.f && across(0)==0.f);
}
