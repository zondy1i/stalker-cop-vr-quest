#include "copvr/return_zone.hpp"
#include "copvr/two_hand.hpp"
#include "copvr/input_snapshot_freshness.hpp"
#include "copvr/held_item.hpp"
#include "copvr/quick_return.hpp"
#include "copvr/loot_target.hpp"
#include "copvr/use_hint.hpp"
#include "copvr/vr_ui_layout.hpp"
#include "copvr/arm_ik.hpp"
#include "copvr/trigger_gate.hpp"
#include "copvr/navigation_gate.hpp"
#include "copvr/internal_reload.hpp"
#include <cassert>
#include <limits>

int main() {
    using namespace copvr;
    {
        using namespace copvr::hint;
        assert(scripted("tip_door_open")==Icon::Door && scripted("tip_door_close")==Icon::Door);
        assert(scripted("tip_need_access_card")==Icon::Door);
        assert(scripted("character_use")==Icon::Talk);
        assert(scripted("actor_inventory_box_use")==Icon::Search);
        assert(scripted("st_search_treasure")==Icon::Search);
        assert(scripted("sleep_zone_tip")==Icon::Sleep);
        assert(scripted("pas_b400_tip_switcher")==Icon::Use);
        for(auto tip:{"tip_door_locked","tip_no_access_card","tip_door_closed_base_alarm",
                      "tip_door_no_electricity","tip_gate_locked","jup_b1_bar_door",
                      "tip_door_blocked","tip_open_another_site","jup_b205_tip_door_closed"})
            assert(scripted(tip)==Icon::Locked);
        for(auto tip:{"","nil","none"}) assert(scripted(tip)==Icon::Hidden);
        assert(talkMissSquared(0,0,0)==0.f);
        assert(talkMissSquared(0,.22f,0)==0.f);
        assert(talkMissSquared(.12f,.33f,0)<talkRadius*talkRadius);
        assert(talkMissSquared(.31f,0,0)>talkRadius*talkRadius);
        assert(talkMissSquared(0,-.32f,0)>talkRadius*talkRadius);
        assert(body(true,true,9999)==Icon::Locked);
        assert(body(false,false,9999)==Icon::Locked);
        assert(body(false,true,3000)==Icon::Locked);
        assert(body(false,true,3001)==Icon::Search);
        for(int side:{0,1}) for(auto icon:{Icon::Hidden,Icon::Door,Icon::Nearby,Icon::Search,
                                        Icon::Talk,Icon::Locked,Icon::Sleep,Icon::Use}) {
            int count=0,trigger=0;
            strokes(icon,side,[&](float x,float y,float a,float b,float w,Ink ink){
                assert(std::isfinite(x+y+a+b+w) && w>0 && (a!=x || b!=y));
                if(ink==Ink::Amber && w>5) { ++trigger; assert(side==0 ? x<0 : x>0); }
                for(float extra:{0.f,.95f}) {
                    unsigned vertices=0,opaque=0;
                    const float radius=w*.5f+extra,feather=.68f;
                    strokeMesh(x,y,a,b,radius,feather,[&](float u,float v,bool solid){
                        assert(std::isfinite(u+v));
                        const float dx=a-x,dy=b-y;
                        const float t=std::clamp(((u-x)*dx+(v-y)*dy)/(dx*dx+dy*dy),0.f,1.f);
                        const float d=std::hypot(u-x-t*dx,v-y-t*dy);
                        assert(d<=radius+feather*.5f+.001f);
                        if(solid) { ++opaque; assert(d<radius); }
                        else assert(d>radius);
                        ++vertices;
                    });
                    assert(opaque>0 && opaque<vertices && vertices==strokeVertices);
                }
                ++count;
            });
            assert(count<=40 && (count==0)==(icon==Icon::Hidden));
            assert(trigger==(actionable(icon)?1:0));
        }
    }

    {
        using loot::score;
        // A far object under the cursor beats a closer one off to the side.
        const float exact=score(3.9f,3.9f,0,.03f,false,false,false);
        assert(exact<score(1.f,.98f,.15f,.03f,false,false,false));
        const float hit=score(3.f,3.f,.1f,.2f,true,false,false);
        assert(hit<exact && hit<score(.5f,.5f,0,.05f,false,true,false));
        // A small grip twitch between the last visible frame and the squeeze
        // must not select the adjacent object, even on a direct ray hit.
        assert(score(2.f,2.f,.08f,.03f,false,true,true)<hit);
        assert(score(2.f,2.f,.08f,.03f,false,true,false)>hit);
        assert(score(2.f,2.f,.6f,.03f,false,false,false)==loot::miss);
        assert(score(2.f,2.f,.6f,.03f,false,true,false)<loot::miss);
        assert(score(2.f,2.f,.85f,.03f,false,true,true)==loot::miss);
        assert(score(4.f,4.f,0,.02f,false,false,false)<loot::miss);
        assert(score(4.01f,4.01f,0,.02f,true,true,true)==loot::miss);
        assert(score(1.f,-1.f,0,.02f,false,true,true)==loot::miss);
        assert(score(1.f,1.f,std::numeric_limits<float>::quiet_NaN(),.1f,true,false,false)==loot::miss);
        // Two items 16 cm apart at 2 m. Jitter at the midpoint stays on
        // the selected item until the hand deliberately aims at its neighbour.
        for(int i=0;i<500;++i) {
            const float dx=.012f*std::sin(float(i));
            assert(score(2.f,2.f,.08f+dx,.02f,false,true,false) <
                   score(2.f,2.f,.08f-dx,.02f,false,false,false));
        }
        assert(score(2.f,2.f,.16f,.02f,false,true,false)>score(2.f,2.f,0,.02f,false,false,false));
    }

    {
        AutomaticEquip restore;
        const unsigned empty=AutomaticEquip::none;
        restore.spawned(); restore.ready(12,empty);
        assert(restore.take(12,false) && !restore.take(12,false));
        restore.spawned(); restore.ready(empty,45);
        assert(restore.take(45,false));
        restore.spawned(); restore.ready(empty,empty);
        assert(!restore.take(12,false));
        restore.restored(12); // dialogue, outside a safe area
        assert(!restore.take(12,false));
        restore.zone=true; restore.restored(12);
        assert(restore.take(12,false) && !restore.take(12,false));
        restore.zone=true; restore.restored(12);
        assert(!restore.take(12,true) && !restore.take(12,false));
        restore.zone=true; restore.restored(12);
        assert(!restore.take(14,false) && !restore.take(12,false));

        restore.slotted(21); restore.slotted(22); restore.unslotted(21);
        assert(restore.take(22,false) && !restore.take(22,false));
        restore.slotted(21); restore.unslotted(21);
        assert(!restore.take(21,false));
        restore.slotted(21);
        assert(!restore.take(21,true) && !restore.take(21,false)); // manual draw
        restore.slotted(21);
        assert(!restore.take(22,false) && !restore.take(21,false));
        restore.spawned(); restore.slotted(21); restore.ready(22,empty);
        assert(restore.take(21,false));
        restore.zone=true; restore.slotted(21); restore.restored(21);
        assert(!restore.zone && restore.take(21,false));
    }
    for(int owner:{0,1}) for(float initial:{0.f,1.f}) {
        AutomaticEquip restore;
        restore.slotted(32);
        HeldItem hold;
        hold.automatic=restore.take(32,false);
        assert(hold.automatic && !restore.take(32,false));
        HoldInput hands[2]{{true,true,true,0.f},{true,true,true,0.f}};
        auto& main=hands[owner];
        main.squeeze=initial;
        assert(hold.update(owner,hands,false,12)==-1 && hold.automatic);
        main.squeeze=0;
        for(int i=0;i<500;++i)
            assert(hold.update(owner,hands,false,12)==-1 && hold.phase==HeldItem::Primary);
        main.tracked=false; main.squeeze=1;
        hold.update(owner,hands,false,12);
        assert(hold.automatic);
        main.tracked=true; main.squeeze=.45f;
        hold.update(owner,hands,false,12);
        assert(hold.automatic);
        main.squeeze=1;
        hold.update(owner,hands,false,12);
        assert(!hold.automatic && hold.phase==HeldItem::Primary);
        main.squeeze=0;
        hold.update(owner,hands,false,12);
        assert(hold.phase==HeldItem::Grace);
        hold.update(owner,hands,false,400);
        assert(hold.phase==HeldItem::Stowing && hold.returnProgress()==0.f);
        hold.update(owner,hands,false,170);
        assert(std::abs(hold.returnProgress()-.5f)<.00001f);
        hold.update(owner,hands,false,170);
        assert(hold.returnProgress()==1.f);
    }
    // Disabling automatic return must not turn a restore into a drop.
    for(int owner:{0,1}) for(float initial:{0.f,1.f}) for(int source:{0,1,2}) {
        AutomaticEquip restore;
        if(source==0) { restore.spawned(); restore.ready(AutomaticEquip::none,32); }
        if(source==1) { restore.zone=true; restore.restored(32); }
        if(source==2) restore.slotted(32);
        HeldItem hold;
        hold.automatic=restore.take(32,false);
        HoldInput hands[2]{{true,true,true,0.f},{true,true,true,0.f}};
        auto step=[&](unsigned dt=12) { return hold.update(owner,hands,false,dt,false); };
        hands[owner].squeeze=initial;
        step();
        hands[owner].squeeze=0;
        step(999);
        assert(hold.automatic && hold.phase==HeldItem::Primary);
        hands[owner].squeeze=1;
        step();
        assert(!hold.automatic);
        hands[owner].squeeze=0;
        step();
        assert(hold.phase==HeldItem::Grace && hold.dropOnExpiry);
        hands[1-owner].squeeze=1;
        assert(step(399)==1-owner && hold.phase==HeldItem::Primary && !hold.dropOnExpiry);
        hands[1-owner].squeeze=0;
        hold.update(1-owner,hands,false,12,false);
        hold.update(1-owner,hands,false,400,false);
        assert(hold.phase==HeldItem::Dropping);
        hold.update(1-owner,hands,false,999,true);
        assert(hold.phase==HeldItem::Dropping && !hold.returnProgress());
    }
    {
        HeldItem hold;
        HoldInput hands[2]{{true,true,true,0.f},{true,true,true,0.f}};
        // Late activation without an AutomaticEquip notification.
        hold.update(0,hands,false,999,false);
        assert(hold.phase==HeldItem::Primary);
        hands[0].squeeze=1;
        hold.update(0,hands,false,12,false);
        hands[0].squeeze=0;
        hold.update(0,hands,false,12,true);
        hold.update(0,hands,false,400,false);
        assert(hold.phase==HeldItem::Stowing);
    }
    for(int slot=0;slot<4;++slot) {
        QuickReturn slots[4];
        auto& q=slots[slot];
        const bool chest=slot<2;
        assert(q.grab());
        q.releaseAt(false,false,.05f,false); // gentle release outside the rig
        q.tick(399);
        assert(q.phase==QuickReturn::Flight && q.grab());
        q.releaseAt(true,chest,3.f,false); // explicit F1/F2 chest or F3/F4 waist
        assert(q.phase==QuickReturn::Returning);
        q.tick(340);
        assert(!q.busy() && q.grab());
        q.releaseAt(false,true,1.f,false); // calm stow
        assert(q.phase==QuickReturn::Returning);
        q.tick(340);
        assert(!q.busy() && q.grab());
        q.releaseAt(false,true,3.f,false); // throw across chest
        q.tick(400);
        assert(q.phase==QuickReturn::Dropping && !q.grab());
        q.tick(999);
        assert(q.phase==QuickReturn::Dropping);
        for(int i=0;i<4;++i) assert(slots[i].busy()==(i==slot));
    }
    for(int fps:{72,90,120}) {
        QuickReturn slots[4];
        for(auto& q:slots) {
            assert(!q.busy() && q.grab());
            assert(!q.grab());
            q.tick(9000);
            assert(q.phase==QuickReturn::Held);
        }
        // A toss is catchable up to the end of the grace interval.
        slots[0].release(false);
        slots[0].tick(399);
        assert(slots[0].phase==QuickReturn::Flight && slots[0].grab());
        assert(slots[0].phase==QuickReturn::Held && slots[0].elapsed==0);
        slots[0].release(false);
        slots[1].release(true); // deliberate pocket stow
        slots[2]={}; // consume or cancel, no pending flight
        assert(slots[1].phase==QuickReturn::Returning && !slots[1].grab());
        unsigned time=0;
        float previous[2]{};
        for(int frame=1;frame<=fps;++frame) {
            const unsigned next=frame*1000/fps;
            for(auto& q:slots) q.tick(next-time);
            time=next;
            for(int i=0;i<2;++i) {
                const auto& q=slots[i];
                const unsigned delay=i==0?400:0;
                if(time<delay) assert(q.phase==QuickReturn::Flight);
                else if(time<delay+340) {
                    assert(q.phase==QuickReturn::Returning);
                    const float t=q.progress();
                    assert(t>=previous[i] && t-previous[i]<.07f && t<1.f);
                    previous[i]=t;
                } else assert(!q.busy() && previous[i]>.99f);
            }
            assert(!slots[2].busy() && slots[3].phase==QuickReturn::Held);
        }
        assert(slots[0].grab() && slots[1].grab());
    }
    for(int fps:{72,90,120}) {
        ReleaseMotion launch;
        const float dt=1.f/fps;
        for(int i=0;i<fps;++i) launch.sample({1.f,0,0},{0,1.f,0},dt);
        assert(std::abs(launch.velocity.x-1.f)<.001f && launch.spin.y>.99f);
        for(int owner:{0,1}) for(int catcher:{0,1}) {
            ReleaseMotion motion=launch;
            HeldItem hold;
            HoldInput hands[2]{{true,true,false,0.f},{true,true,false,0.f}};
            assert(hold.update(owner,hands,false,0)==-1 && hold.phase==HeldItem::Grace);
            Vec3 p{};
            for(int i=1;i<=fps/4;++i) {
                const auto prev=p;
                p=p+motion.fall(dt);
                const float t=i*dt;
                assert(std::abs(p.x-t)<.0001f && std::abs(p.y+4.905f*t*t)<.0001f);
                if(i==fps/4) {
                    assert(!ReleaseMotion::canCatch({},prev,p));
                    hands[catcher].near=ReleaseMotion::canCatch({.25f,-.3f,0},prev,p);
                    hands[catcher].squeeze=1.f;
                    assert(hold.update(owner,hands,false,1000/fps)==catcher);
                    assert(hold.phase==HeldItem::Primary);
                } else assert(hold.update(owner,hands,false,1000/fps)==-1);
            }
        }
        launch.sample({100.f,0,0},{},dt);
        assert(launch.velocity.length()==0.f && launch.spin.length()==0.f);
        assert(ReleaseMotion::canCatch({.17f,0,0},{0,.09f,0},{0,-.09f,0}));
        assert(!ReleaseMotion::canCatch({},{0,1,0},{0,-1,0}));
    }
    for(int owner : {0,1}) {
        const int other=1-owner;
        HoldInput hands[2]{{true,true,true,0.f},{true,true,true,0.f}};
        auto& main=hands[owner];
        auto& off=hands[other];
        HeldItem hold;
        auto step=[&](unsigned dt=10,bool support=false){ return hold.update(owner,hands,support,dt); };
        main.squeeze=1;
        assert(step()==-1);
        main.squeeze=.35f;
        assert(step()==-1 && hold.phase==HeldItem::Primary);
        main.tracked=false; main.squeeze=0;
        assert(step(999)==-1 && hold.phase==HeldItem::Primary);
        main.tracked=true;
        assert(step()==-1 && hold.phase==HeldItem::Grace);
        off.squeeze=1;
        assert(step(399)==other && hold.phase==HeldItem::Primary);

        // A squeeze away from the item must not turn into a delayed catch.
        hold={}; off.squeeze=0;
        step();
        off.near=false; off.squeeze=1;
        assert(step()==-1);
        off.near=true;
        assert(step()==-1 && hold.phase==HeldItem::Grace);
        off.squeeze=0;
        step();
        main.squeeze=1;
        assert(step()==owner && hold.phase==HeldItem::Primary);

        // Already overlapping at release: direct transfer without a grace frame.
        off.squeeze=1; step();
        main.squeeze=0;
        assert(step()==other && hold.phase==HeldItem::Primary);
        hold={}; off.free=false;
        assert(step()==-1 && hold.phase==HeldItem::Grace);
        main.tracked=off.tracked=false;
        assert(step(750)==-1 && hold.elapsed==0);
        main.tracked=off.tracked=true;
        step(399);
        assert(hold.phase==HeldItem::Grace);
        assert(step(1)==-1 && hold.phase==HeldItem::Stowing);
        main.squeeze=1;
        assert(step()==-1 && hold.phase==HeldItem::Stowing);

        // Support wins even if both interaction volumes overlap.
        hold={}; main.squeeze=0; off.free=true;
        assert(step(10,true)==-1 && hold.phase==HeldItem::Support);
        main.near=false; main.squeeze=1;
        assert(step(5000,true)==-1 && hold.phase==HeldItem::Support);
        main.near=true;
        assert(step(50,true)==-1);
        main.squeeze=0; step(10,true);
        main.squeeze=1;
        assert(step(10,true)==owner && hold.phase==HeldItem::Primary);
        main.squeeze=0; step(10,true);
        off.tracked=false; off.squeeze=0;
        assert(step(999)==-1 && hold.phase==HeldItem::Support);
        off.tracked=true;
        assert(step()==-1 && hold.phase==HeldItem::Grace && hold.elapsed==0);
        off.squeeze=1;
        assert(step(200)==other);

        // A held trigger must not fire again just because the item was caught.
        TriggerGate trigger;
        hold={}; main.squeeze=1; off.squeeze=0;
        auto fire=[&](float value) { return trigger.update(hold.phase==HeldItem::Primary,value); };
        step();
        assert(fire(0)==0 && fire(1)==1);
        main.squeeze=0; step();
        assert(fire(1)==-1);
        main.squeeze=1;
        assert(step()==owner && fire(1)==0);
        assert(fire(0)==0 && fire(1)==1);

        // Exercise repeated transfers at different render cadences.
        for(int hz : {72,90,120}) {
            hold={};
            int hand=owner;
            for(int i=0;i<100;++i) {
                hands[hand].squeeze=1;
                hands[1-hand].squeeze=0;
                assert(hold.update(hand,hands,false,11)==-1);
                hands[hand].squeeze=0;
                assert(hold.update(hand,hands,false,11)==-1);
                for(int f=1;f<=hz/4;++f)
                    assert(hold.update(hand,hands,false,(1000*f/hz)-(1000*(f-1)/hz))==-1);
                hands[1-hand].squeeze=1;
                int caught=hold.update(hand,hands,false,11);
                assert(caught==1-hand && hold.phase==HeldItem::Primary);
                hand=caught;
            }
            hands[hand].squeeze=0;
            hold.update(hand,hands,false,10);
            int f=0;
            while(hold.phase==HeldItem::Grace && f<hz) {
                ++f;
                hold.update(hand,hands,false,(1000*f/hz)-(1000*(f-1)/hz));
            }
            assert(hold.phase==HeldItem::Stowing);
            assert(1000*f/hz>=400 && 1000*(f-1)/hz<400);
            float progress=0.f;
            f=0;
            while(progress<1.f && f<hz) {
                ++f;
                hold.update(hand,hands,false,(1000*f/hz)-(1000*(f-1)/hz));
                assert(hold.returnProgress()>progress && hold.returnProgress()-progress<.07f);
                progress=hold.returnProgress();
            }
            assert(progress==1.f && 1000*f/hz>=340 && 1000*(f-1)/hz<340);
        }
    }

    for (float side : {-1.f, 1.f}) {
        SupportGrip hands;
        const Vec3 origin{}, other{side*.045f, 0, 0}, forward{0,0,1};
        assert(!hands.update(true,origin,other,forward,0,true,true));
        assert(hands.update(true,origin,other,forward,1,true,true));
        assert(!hands.update(true,origin,other,forward,0,true,true));
        assert(!hands.update(true,origin,other,forward,1,true,false));
    }

    // The trigger must stop on stale input while the already-held object
    // remains reserved. No missing sample can create a new grab.
    for(int owner : {0,1}) for(bool pistol : {false,true}) {
        SupportGrip support;
        HeldItem weapon;
        HoldInput hands[2]={{true,true,true,1.f},{true,true,true,1.f}};
        const Vec3 point{0,0,pistol?.06f:.38f};
        auto pose=[&](unsigned now,float squeeze,bool nearSocket,Vec3 off) {
            return support.update(true,{},off,{0,0,1},squeeze,nearSocket,pistol,false,now);
        };
        assert(!pose(1,0,true,point));
        assert(pose(2,1,true,point));
        assert(weapon.update(owner,hands,true,28)==-1);
        for(unsigned delay : {500u,1000u,2500u}) {
            // A long frame between two good samples is not tracking loss.
            assert(weapon.update(owner,hands,true,delay)==-1);
            assert(weapon.phase==HeldItem::Primary);
            assert(pose(2+delay,1,false,point));
        }
        // Even when the expired snapshot is polled repeatedly, no stale
        // pose or trigger is usable, and the next sample can resume the grip.
        TriggerGate fire;
        assert(!fire.update(true,0));
        assert(fire.update(true,1)==1);
        assert(!inputSnapshotFresh(4000,2600,true,0,0));
        assert(fire.update(false,1)==-1);
        for(unsigned now : {4000u,4000u,4050u,4150u}) {
            support.interrupt(now);
            hands[1-owner].tracked=false;
            hands[1-owner].squeeze=0;
            assert(weapon.update(owner,hands,false,1000)==-1);
            assert(weapon.phase==HeldItem::Primary&&support.active());
        }
        hands[1-owner].tracked=true;
        hands[1-owner].squeeze=1;
        assert(pose(4180,1,false,point));
        assert(!fire.update(true,1));
        assert(!pose(4300,1,false,{0,0,1.3f}));
        assert(support.active());
        assert(pose(4350,1,false,point));
        support.interrupt(4450);
        // Actual release on the first frame back must win immediately.
        assert(!pose(4480,0,true,point)&&!support.active());
        assert(pose(4510,1,true,point));
        support.interrupt(4530);
        support.interrupt(4530+GripGap::limitMs);
        assert(!support.active()&&!pose(4800,1,true,point));
        assert(!pose(4810,0,true,point)&&pose(4820,1,true,point));
        support.reset();
        assert(!pose(4830,1,true,point));
        // A genuine main-hand release transfers to the support hand only
        // when there is a captured anchor; a stale offhand cannot drop it.
        hands[owner].squeeze=0;
        assert(weapon.update(owner,hands,true,1000)==-1&&weapon.phase==HeldItem::Support);
        hands[1-owner].tracked=false;
        hands[1-owner].squeeze=0;
        assert(weapon.update(owner,hands,false,1000)==-1&&weapon.phase==HeldItem::Support);
        hands[1-owner].tracked=true;
        assert(weapon.update(owner,hands,false,1000)==-1&&weapon.phase==HeldItem::Grace&&weapon.elapsed==0);
    }
    {
        GripGap gap;
        assert(gap.retain(0xfffffff0u));
        assert(gap.retain(50u));
        assert(!gap.retain(250u));
        gap.clear();
        assert(gap.retain(999u));
    }

    static_assert(upperButton(0)==COPVR_Y && upperButton(1)==COPVR_B);
    for(int primary : {0,1}) {
        ButtonEdges physical;
        const auto key=upperButton(primary);
        assert(!physical.update(true,key));
        assert(!physical.update(true,0));
        assert(physical.update(true,key)==key);
        assert(!(physical.update(true,key)&upperButton(1-primary)));
        assert(!physical.update(true,key));
        SupportGrip hands;
        Vec3 rear{0,0,-.18f}, fwd{0,0,1};
        assert(!hands.update(true,{},rear,fwd,0,true,false,true));
        assert(hands.update(true,{},rear,fwd,1,true,false,true));
        assert(!hands.update(true,{},rear,fwd,0,true,false,true));
        assert(!hands.update(true,{},rear,fwd,1,true,false,false));
        Vec3 outside{primary?1.f:-1.f,0,0};
        auto arm=solveArm({},{0,0,.4f},{0,-1,0},.3f,.3f);
        Vec3 center=(arm.wrist+arm.elbow)*.5f;
        Vec3 adjusted=clearForearm(arm,center,outside,.065f);
        assert(dot(adjusted,outside)>.05f);
        assert(std::abs((adjusted-arm.shoulder).length()-.3f)<1e-5f);
        assert(std::abs((adjusted-arm.wrist).length()-.3f)<1e-5f);
        assert((clearForearm(arm,{0,1,1},outside,.1f)-arm.elbow).length()<1e-6f);
    }
    TriggerGate secondary;
    assert(secondary.update(false,1)==0);
    assert(secondary.update(true,1)==0);
    assert(secondary.update(true,0)==0);
    assert(secondary.update(true,1)==1);
    assert(secondary.update(true,1)==0);
    assert(secondary.update(false,1)==-1);
    assert(secondary.update(true,1)==0);
    SlideGesture slide;
    slide.begin(.4f,.1f,0);
    for(int i=0;i<500;++i)assert(slide.sample(.4f-(i%10)*.003f,.1f)==0);
    assert(slide.sample(.29f,.1f)==1.f);
    assert(slide.sample(.4f,.1f)==0.f && !slide.moving);
    assert(slide.sample(.38f,.1f)==0.f);
    ReturnZone zone;
    for(int frame=0; frame<900; ++frame)
        assert(!zone.update((frame%6)*.006f));
    // One bad tracking sample, then slight drift: no reattachment.
    assert(!zone.update(.2f));
    assert(!zone.update(.01f));
    assert(!zone.update(.079f));
    assert(!zone.update(.08f));
    assert(!zone.update(.12f));
    assert(!zone.update(.06f));
    assert(zone.update(.04f));
    zone={};
    assert(!zone.update(.01f));
    assert(!zone.update(.12f));
    assert(!zone.update(.12f));
    assert(!zone.update(std::numeric_limits<float>::quiet_NaN()));
    assert(!zone.update(.015f));

    static_assert(enteringMenu(false,1));
    static_assert(!enteringMenu(true,1));
    static_assert(!enteringMenu(false,2));
    static_assert(!enteringMenu(false,3));
    static_assert(!enteringMenu(false,0));
}
