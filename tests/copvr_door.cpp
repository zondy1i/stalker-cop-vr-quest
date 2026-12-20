#include "copvr/door_aim.hpp"
#include "copvr/use_hint.hpp"
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace {
struct Vec
{
    float x{}, y{}, z{};
    void sub(Vec a, Vec b) { x=a.x-b.x; y=a.y-b.y; z=a.z-b.z; }
    void sub(Vec b) { sub(*this,b); }
    void mad(Vec a, float t) { x+=a.x*t; y+=a.y*t; z+=a.z*t; }
    void mad(Vec a, Vec b, float t) { *this=a; mad(b,t); }
    float dotproduct(Vec v) const { return x*v.x + y*v.y + z*v.z; }
};
struct Box
{
    struct { Vec i,j,k; } m_rotate;
    Vec m_translate, m_halfsize;
};
}

int main()
{
    using namespace copvr::hint;
    assert(doorAction("tip_door_open") && doorAction("tip_door_close"));
    assert(!doorAction(nullptr));
    for (auto key : {"", "tip_door_locked", "tip_door_blocked", "tip_door_closed_base_alarm",
            "tip_need_access_card", "jup_b205_tip_door_decode", "car_character_use", "character_use"})
        assert(!doorAction(key));

    for (float angle : {0.f, .4f, 1.57f, 2.6f, -1.57f})
    {
        Vec right{std::cos(angle),0,-std::sin(angle)}, up{0,1,0}, forward{std::sin(angle),0,std::cos(angle)};
        const Vec origin{2,1.3f,-3};
        for (float side : {-1.f,1.f})
        {
            Box panel{{right,up,forward},origin,{.42f,1.f,.025f}};
            panel.m_translate.mad(forward,1.f);
            panel.m_translate.mad(right,side*.54f);
            panel.m_translate.mad(up,-.45f);
            Vec point=doorAimPoint(origin,forward,panel);
            Vec offset;
            offset.sub(point,origin);
            assert(std::fabs(offset.dotproduct(right)-side*.14f)<.001f);
            assert(std::fabs(offset.dotproduct(up))<.001f);
            float best=reach;
            const float length=std::sqrt(offset.dotproduct(offset));
            const float cosine=offset.dotproduct(forward)/length;
            assert(doorScore(cosine,length,reach,reach,best));
            assert(!doorScore(.99f,1.2f,reach,reach,best));
            assert(doorScore(.999f,1.f,reach,reach,best));
        }
    }

    float best=reach;
    assert(!doorScore(1.f,reach,reach,reach,best));
    assert(!doorScore(-1.f,.5f,reach,reach,best));
    assert(!doorScore(.9f,.2f,reach,reach,best));
    assert(!doorScore(.99f,1.95f,reach,reach,best));
    assert(!doorScore(.999f,1.f,.65f,reach,best));
    assert(best==reach);
    assert(doorScore(.999f,1.f,.93f,reach,best));
    std::puts("PASS: door actions, rotated panels, aim limits, priority and range");
}
