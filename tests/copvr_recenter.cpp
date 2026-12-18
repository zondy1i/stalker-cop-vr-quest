#include "copvr/recenter.hpp"
#include "copvr/use_hint.hpp"
#include <cassert>
#include <cstdio>

using namespace copvr;

static Quaternion yawRotation(float angle) {
    return {0,std::sin(angle*.5f),0,std::cos(angle*.5f)};
}

static void checkViewContinuity() {
    LocalRecenters queue;
    queue.schedule(30);
    queue.schedule(20);
    queue.schedule(20);
    assert(!queue.consume(10,true) && !queue.consume(30,false));
    auto both=queue.consume(30,true);
    assert(both && *both==20);
    queue.schedule(30);
    assert(!queue.consume(31,true));

    LookHistory history;
    assert(history.before(10,11,{})==0.f);
    for(int i=1;i<=128;++i) history.record(i*10000000LL,.6f,3.10f);
    // Two poses in the replacement LOCAL space before the event is polled.
    history.record(1290000000,-2.54f,-3.14f);
    history.record(1300000000,-2.54f,-3.13f);
    assert(history.before(1290000000,1310000000,{})==.6f);
    assert(history.before(1290000000,1310000000,.1f)==.6f); // STAGE also jumped
    assert(history.before(1290000000,1910000000,-3.14f)==.6f); // lost focus
    assert(std::abs(history.before(1290000000,1310000000,-3.13f)-.6531853f)<1e-5f);

    Frame pose{};
    pose.head.valid=true;
    pose.head.orientation=yawRotation(.73f);
    auto room=centerRoom(pose,false,0);
    const Vec3 front{0,0,-1};
    for(float turn : {1.57f,3.14159f,-1.7f,0.f,.1f,-3.14f}) {
        const float before=turn+.12f;
        const float last=roomYaw(room.inverseYaw)+before;
        pose.head.orientation=yawRotation(before-turn);
        pose.head.position={.34f,.07f,-.2f};
        LookHistory looks;
        looks.record(100,last,.44f);
        const auto mapped=centerRoom(pose,true,looks.before(110,120,.44f));
        const auto fallback=centerRoom(pose,true,looks.before(110,120,{}));
        for(const auto& result : {mapped,fallback}) {
            assert((pose.head.position-result.origin).length()<1e-5f);
            for(Vec3 v : {front,Vec3{-.032f,0,0},Vec3{.032f,0,0},Vec3{.4f,-.3f,-.25f}}) {
                const auto old=rotate(room.inverseYaw,rotate(yawRotation(before),v));
                const auto now=rotate(result.inverseYaw,rotate(pose.head.orientation,v));
                assert((old-now).length()<1e-5f);
            }
        }
        // Movement since the last frame must survive a valid LOCAL change.
        pose.head.orientation=yawRotation(before-turn+.16f);
        const auto moving=centerRoom(pose,true,looks.before(110,120,.60f));
        const auto actual=rotate(moving.inverseYaw,rotate(pose.head.orientation,front));
        assert((actual-rotate(yawRotation(last+.16f),front)).length()<1e-5f);
        room=moving;
    }
    // Repeat across arbitrary gaze and arbitrary new-local directions, with
    // no assumption that the first pose in the replacement space is zero.
    for(int gaze=-180;gaze<=180;gaze+=3) for(int local=-180;local<=180;local+=3) {
        const float rad=3.14159265f/180.f;
        pose.head.orientation=yawRotation(local*rad);
        const auto r=centerRoom(pose,true,gaze*rad);
        const auto got=rotate(r.inverseYaw,rotate(pose.head.orientation,front));
        assert((got-rotate(yawRotation(gaze*rad),front)).length()<1e-5f);
    }
}

static void checkHints() {
    using namespace copvr::hint;
    assert(scripted("inventory_box_use")==Icon::Search);
    assert(scripted("sleep_zone_tip")==Icon::Sleep);
    assert(tutorialIcon("tutorial_sleep")==Icon::Sleep);
    for(auto name : {"jup_b9_heli_1","jup_b8_heli_4","jup_b10_ufo_tutor","zat_b101_heli_5",
                     "zat_b28_heli_3","zat_b100_heli_2","zat_b33_snag_container","pri_a18_use_idol"})
        assert(tutorialIcon(name)==Icon::Search);
    for(auto name : {"jup_b32_scanner","pri_b306_generator","jup_b206_plant",
                     "pas_b400_switcher","jup_b209_monster_scanner_placed"})
        assert(tutorialIcon(name)==Icon::Use);
    for(auto name : {"","talk_ssu","outro_game","tutorial_sleep_warning","unrelated"})
        assert(tutorialIcon(name)==Icon::Hidden);
    assert(tutorialIcon(nullptr)==Icon::Hidden);
    for(auto icon : {Icon::Sleep,Icon::Search,Icon::Use,Icon::Locked}) for(int side : {0,1}) {
        int count=0;
        strokes(icon,side,[&](float,float,float,float,float,Ink){++count;});
        assert(count>0 && count<=40);
    }
    // Looking down and behind the actor, the object is still in front of the HMD.
    const Vec3 direction{0,-.8f,-.6f};
    const auto point=direction*.9f;
    assert(!visible(point.length(),point.z));
    assert(visible(point.length(),direction.y*point.y+direction.z*point.z));
    assert(!keepActionAnchor(.9f,-.9f));
    assert(!keepActionAnchor(.9f,.3f));
    assert(!keepActionAnchor(.15f,.15f));
    assert(!keepActionAnchor(2.f,2.f));
    assert(keepActionAnchor(std::sqrt(.9f*.9f+.18f*.18f),.9f));
}

int main() {
    checkViewContinuity();
    checkHints();
    LocalRecenters queue;
    constexpr std::int64_t start=9876543210123LL;
    queue.schedule(start+100);
    queue.schedule(start);
    queue.schedule(start);
    assert(!queue.consume(start-1,true));
    assert(!queue.consume(start,false)); // no valid head yet
    assert(queue.due(start));
    assert(queue.consume(start+1,true));
    queue.schedule(start); // duplicate delivered after application
    assert(!queue.consume(start+2,true));
    queue.schedule(start+101);
    assert(queue.consume(start+102,true)); // two changes in one frame
    assert(!queue.consume(start+103,true));

    Frame pose{};
    pose.head.valid=true;
    pose.floorValid=true;
    pose.floorEyeHeight=1.72f;
    auto old=centerRoom(pose,false,0);
    assert(old.floorValid && old.standingEyeHeight==1.72f);
    for(float yaw : {-3.13f,-1.57f,0.f,.85f,3.13f}) {
        pose.head.position={.73f,-.2f,1.04f};
        pose.head.orientation={0,std::sin(yaw*.5f),0,std::cos(yaw*.5f)};
        const auto quest=centerRoom(pose,true,0);
        const auto api=centerRoom(pose,false,0);
        const auto forward=rotate(pose.head.orientation,{0,0,-1});
        for(const auto& room : {quest,api}) {
            assert((room.origin-pose.head.position).length()<1e-5f);
            assert((to_xray(rotate(room.inverseYaw,forward))-Vec3{0,0,1}).length()<1e-5f);
            // Same transform for both hands and eyes, with IPD preserved.
            for(float x : {-.3f,-.032f,.032f,.3f}) {
                const Vec3 local{x,.01f,-.1f};
                const auto point=pose.head.position+rotate(pose.head.orientation,local);
                assert((rotate(room.inverseYaw,point-room.origin)-local).length()<1e-5f);
            }
        }
    }

    pose.floorEyeHeight=1.12f;
    pose.head.position.y=.04f;
    auto crouched=centerRoom(pose,true,.81f);
    assert(!crouched.floorValid && crouched.standingEyeHeight==1.65f);
    assert((pose.head.position-crouched.origin).length()<1e-5f);
    pose.head.position.y-=.40f;
    assert(std::abs(pose.head.position.y-crouched.origin.y+.40f)<1e-5f);
    pose.floorValid=false;
    auto lostFloor=centerRoom(pose,true,-.48f);
    assert(lostFloor.standingEyeHeight==1.65f);
    assert((lostFloor.origin-pose.head.position).length()<1e-5f);
    auto first=centerRoom(pose,true,0);
    assert(!first.floorValid && first.standingEyeHeight==1.65f);
    std::puts("PASS: 14641 headings, delayed & repeated LOCAL, STAGE motion/reset, tracking loss, neutral XYZ, stereo, hands, hints");
}
