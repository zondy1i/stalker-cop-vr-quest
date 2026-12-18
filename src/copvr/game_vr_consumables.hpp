#pragma once
#include "game_vr_discarded_props.hpp"
// Included by game_vr_world_items.hpp after WorldGrip, release and mouth helpers.
namespace copvr_game {
inline bool consumableAssetsReady(copvr::ConsumableProp kind) {
    const char* file=kind==copvr::ConsumableProp::Conserva?"copvr\\consumables\\conserva_body.ogf":
        (kind==copvr::ConsumableProp::Bottle?"copvr\\consumables\\vodka_body.ogf":"copvr\\consumables\\energy_body.ogf");
    return !!FS.exist("$game_meshes$",file);
}
// All staged recordings share one channel. Never use a complete use_sound
// as a substitute for one missing fragment.
struct VrDrinkBank {
    using Clip=copvr::DrinkClip;
    static constexpr unsigned count=static_cast<unsigned>(Clip::Count);
    ref_sound sound[count];
    bool tried[count]{};
    unsigned active=0;
    bool load(Clip cue) {
        static constexpr const char* names[count]={"","vodka_inhale","vodka_sip_a","vodka_sip_b",
            "vodka_exhale","energy_tab_fizz","energy_sip_a","energy_sip_b","screw_cap"};
        const auto i=static_cast<unsigned>(cue);
        if(!GEnv.Sound || !i || i>=count) return false;
        if(!tried[i]) {
            tried[i]=true;
            string_path base,file;
            xr_sprintf(base,"copvr\\consumables\\%s",names[i]);
            xr_sprintf(file,"%s.ogg",base);
            if(FS.exist("$game_sounds$",file))sound[i].create(base,st_Effect,sg_SourceType);
        }
        return !!sound[i]._handle();
    }
    bool ready(copvr::ConsumableProp kind) {
        if(kind==copvr::ConsumableProp::Bottle)
            return load(Clip::Inhale)&&load(Clip::SipA)&&load(Clip::SipB)&&load(Clip::Exhale);
        return kind==copvr::ConsumableProp::Energy && load(Clip::EnergyA)&&load(Clip::EnergyB)&&load(Clip::Tab);
    }
    void play(Clip cue,IGameObject* owner=nullptr,const Fvector* position=nullptr) {
        if(!load(cue))return;
        if(active && sound[active]._feedback()) {
            if(cue==Clip::Twist)return;
            sound[active].stop();
        }
        active=static_cast<unsigned>(cue);
        if(position)sound[active].play_at_pos(owner,*position);
        else sound[active].play(nullptr,sm_2D|sm_IgnoreTimeFactor);
    }
};
inline VrDrinkBank& drinkBank() {static VrDrinkBank bank;return bank;}
inline void spawnDiscardedConsumable(copvr::ConsumableProp kind,const Fmatrix& pose,const Fvector& velocity,const Fvector& spin) {
    auto pool=discardedConsumables();int slot=0;
    for(int i=0;i<16;++i) {
        if(!pool[i].active||copvr::discardedPropExpired(Device.dwTimeGlobal,pool[i].until)) { slot=i;break; }
        if(static_cast<s32>(pool[i].until-pool[slot].until)<0)slot=i;
    }
    auto& d=pool[slot];d=DiscardedConsumable{};d.active=true;d.kind=kind;
    d.until=Device.dwTimeGlobal+(kind==copvr::ConsumableProp::BottleCap?copvr::discardedCapLifetimeMs:copvr::discardedPropLifetimeMs);
    d.pose=pose;
    const auto actor=smart_cast<CActor*>(Level().CurrentControlEntity());
    d.physics=createNativeDiscardedPhysics(discardedConsumableDescriptor(kind),pose,velocity,spin,actor?actor->ID():u16(-1));
}
inline void publishEmptyConsumable(int side) {
    const auto& e=emptyConsumableHands()[side];auto& vis=heldConsumableVisuals()[side];
    vis.active=true;vis.empty=true;vis.objectId=u16(-1);vis.kind=e.kind;vis.stage=copvr::CanStage::Open;
    vis.lidDeg=e.kind==copvr::ConsumableProp::Conserva?105.f:40.f;vis.capRadians=copvr::fastCapRadians;
    vis.worldPose=e.pose;vis.localInHand=e.localInHand;vis.activeFrame=Device.dwFrame;
}
inline void attachEmptyConsumable(int side,copvr::ConsumableProp kind,const Fmatrix& pose,const Fmatrix& local) {
    auto& e=emptyConsumableHands()[side];e=EmptyConsumableHand{};
    e.held=true;e.kind=kind;e.pose=pose;e.localInHand=local;e.motion.reset();
    occupiedHands()[side]=claimedHands()[side]=true;
    heldObjectRadius()[side]=kind==copvr::ConsumableProp::Conserva?.048f:(kind==copvr::ConsumableProp::BottleCap?.019f:.039f);
    publishEmptyConsumable(side);
}
inline void updateEmptyConsumables(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,bool allowed) {
    for(int i=0;i<16;++i) {
        auto& d=discardedConsumables()[i];
        if(!d.active)continue;
        if(copvr::discardedPropExpired(Device.dwTimeGlobal,d.until)) { d=DiscardedConsumable{};continue; }
        if(!sampleNativeDiscardedPhysics(d.physics,d.pose))d=DiscardedConsumable{};
    }
    for(int side=0;side<2;++side) {
        auto& e=emptyConsumableHands()[side];if(!e.held)continue;
        if(!allowed&&actor.g_Alive()) { occupiedHands()[side]=claimedHands()[side]=true;publishEmptyConsumable(side);continue; }
        Fmatrix pose;Fvector grip;
        const bool tracked=allowed&&hand(controls,side,camera,pose,grip);
        if(tracked) {
            if(e.kind==copvr::ConsumableProp::BottleCap&&e.capSeatSeconds<copvr::bottleCapSeatSeconds) {
                e.capSeatSeconds=_min(copvr::bottleCapSeatSeconds,e.capSeatSeconds+_max(0.f,_min(.05f,Device.fTimeDelta)));
                e.localInHand.c.lerp(e.capSeatFrom,e.capSeatTo,copvr::bottleCapSeatBlend(e.capSeatSeconds));
            }
            pose.c=trackedPalm(pose,grip,side);e.pose.mul_43(pose,e.localInHand);
            Fmatrix motionPose=e.pose;
            // Socket seating is a visual transition, not a physical flick.
            // Measure cap throw speed at the fixed finger socket throughout.
            if(e.kind==copvr::ConsumableProp::BottleCap)pose.transform_tiny(motionPose.c,e.capSeatTo);
            e.motion.update(unsmoothedHandPose(motionPose,camera,side),Device.fTimeDelta);
        }
        occupiedHands()[side]=claimedHands()[side]=true;
        if(!tracked||controls.hands[side].squeeze<.25f) {
            const Fvector zero=Fvector().set(0,0,0);
            spawnDiscardedConsumable(e.kind,e.pose,tracked?e.motion.throwLinear():zero,tracked?e.motion.angular:zero);
            e=EmptyConsumableHand{};heldConsumableVisuals()[side].active=false;
            occupiedHands()[side]=extraHand(side);heldObjectRadius()[side]=extraHand(side)?.04f:0.f;
            worldGrips()[side].armed=false; // require a new grip before picking something else
        } else publishEmptyConsumable(side);
    }
}
inline bool consumableManipulationNear(int owner,const Fvector& palm) {
    const auto& grip=worldGrips()[owner];
    const auto* quick=quickProxy(grip.id);
    auto item=quick?smart_cast<CInventoryItem*>(Level().Objects.net_Find(grip.id)):worldItem(grip.id);
    auto food=item?smart_cast<CEatableItem*>(item):nullptr;
    if(!food||food->VRConsumable().stage==copvr::CanStage::Open)return false;
    const auto kind=food->VRConsumable().kind;
    if(kind!=copvr::ConsumableProp::Bottle&&kind!=copvr::ConsumableProp::Energy)return false;
    Fvector point;(quick?quick->heldTransform:item->object().XFORM()).transform_tiny(point,Fvector().set(0,kind==copvr::ConsumableProp::Bottle?.2524475f:.171743f,0));
    const float reach=kind==copvr::ConsumableProp::Bottle?copvr::bottleCapReach(owner):.085f;
    return grip.consumableOtherGrabbed||palm.distance_to(point)<reach;
}
inline bool consumableKnifeTip(CActor& actor,Fvector& tip) {
    auto knife=smart_cast<CWeaponKnife*>(actor.inventory().ActiveItem());
    auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
    if(!knife||!hud||hud->m_parent_hud_item!=knife||!hud->m_model)return false;
    Fmatrix pose=hud->m_item_transform;
    const u16 bone=hud->m_model->LL_BoneID("knife");
    if(bone!=BI_NONE) {
        xr_vector<Fmatrix> bind;hud->m_model->LL_GetBindTransform(bind);
        if(bone<bind.size()) {
            Fmatrix inverse,delta;inverse.invert(bind[bone]);delta.mul_43(hud->m_model->LL_GetTransform(bone),inverse);
            pose.mul_43(hud->m_item_transform,delta);
        }
    }
    pose.transform_tiny(tip,Fvector().set(.000083f,.004791f,.170585f));return true;
}
inline bool updateFastConsumable(CActor& actor,CInventoryItem& item,CEatableItem& food,int side,
    const CopVrControls& controls,const Fmatrix& camera,const Fmatrix& world,bool weaponActive,bool secondaryActive) {
    auto& grip=worldGrips()[side];auto& state=food.VRConsumable();state.sanitize();
    if(!consumableAssetsReady(state.kind))return false;
    if(!grip.consumableMode) {
        grip.drinkTiming={};grip.consumableMode=true;grip.canKnife={};grip.capTwist={};grip.consumableKnifeValid=false;
        grip.consumableLidDeg=state.stage==copvr::CanStage::Open?(state.kind==copvr::ConsumableProp::Conserva?105.f:40.f):0.f;
        food.ApplyVRConsumableVisual();
    }
    item.object().setVisible(FALSE);
    heldObjectRadius()[side]=state.kind==copvr::ConsumableProp::Conserva?.048f:.0389f;
    Fmatrix handBase;Fvector wrist;
    if(!hand(controls,side,camera,handBase,wrist))return false;
    handBase.c=trackedPalm(handBase,wrist,side);
    Fmatrix inverse,local;inverse.invert(handBase);local.mul_43(inverse,world);
    const int other=1-side;
    Fmatrix otherPose;Fvector otherWrist,otherPalm;
    const bool otherTracked=hand(controls,other,camera,otherPose,otherWrist);
    if(otherTracked)otherPalm=trackedPalm(otherPose,otherWrist,other);
    const bool otherFree=otherTracked&&worldGrips()[other].id==u16(-1)&&worldGrips()[other].pending==u16(-1)&&
        !emptyConsumableHands()[other].held&&!emptyAi2Hands()[other].held&&!extraHand(other)&&!beltHandBusy(other)&&
        !(weaponActive&&other==primaryHand())&&!(secondaryActive&&other==secondaryHand());
    const u32 now=Device.dwTimeGlobal;
    if(state.kind==copvr::ConsumableProp::Conserva&&state.stage!=copvr::CanStage::Open) {
        Fvector tip,loc;bool contact=false,withdrawn=true;
        if(other==primaryHand()&&consumableKnifeTip(actor,tip)) {
            Fmatrix inv;inv.invert(world);inv.transform_tiny(loc,tip);loc.div(copvr::conservaModelScale);
            const float radius2=loc.x*loc.x+loc.z*loc.z;
            withdrawn=loc.y>.078f||radius2>.09f*.09f;
            const float top=grip.canKnife.touching?.078f:.060f;
            contact=radius2<.075f*.075f&&loc.y>.015f&&loc.y<top;
            // Sweep fast downstrokes through the thin lid instead of missing a stab between frames.
            if(!contact&&grip.consumableKnifeValid&&grip.consumablePrevKnife.y>.060f&&loc.y<.055f&&
               Device.fTimeDelta<.1f&&loc.distance_to(grip.consumablePrevKnife)<.25f) {
                const float t=(grip.consumablePrevKnife.y-.055f)/(grip.consumablePrevKnife.y-loc.y);
                Fvector crossing;crossing.lerp(grip.consumablePrevKnife,loc,t);
                contact=crossing.x*crossing.x+crossing.z*crossing.z<.075f*.075f;
            }
            grip.consumablePrevKnife=loc;grip.consumableKnifeValid=true;
        } else {
            grip.consumableKnifeValid=false;
        }
        const auto before=grip.canKnife.update(state,contact,contact?loc.y:0.f,withdrawn);
        if(before!=state.stage) {
            pulse(side,.28f,25);pulse(other,.35f,25);
            // Can opening is silent for now; retain tactile feedback for both contacts.
            food.ApplyVRConsumableVisual();item.object().setVisible(FALSE);
        }
    } else if(state.kind==copvr::ConsumableProp::Bottle&&state.stage!=copvr::CanStage::Open) {
        Fvector capPos;world.transform_tiny(capPos,Fvector().set(0,copvr::bottleCapHeight(state.capRadians),0));
        const bool near=otherFree&&otherPalm.distance_to(capPos)<copvr::bottleCapReach(side);
        const float hold=side==1 && grip.consumableOtherGrabbed?.25f:.7f;
        if(otherFree&&controls.hands[other].squeeze>=hold&&(near||grip.consumableOtherGrabbed)) {
            if(!grip.consumableOtherGrabbed) {
                grip.consumableOtherGrabbed=true;grip.capTwist.release();
                Fvector ref=otherPose.i;ref.mad(world.j,-ref.dotproduct(world.j));
                grip.consumableRefK=ref.square_magnitude()<(side==1?.50f:.1f);pulse(other,.16f,15);
            }
            claimedHands()[other]=occupiedHands()[other]=true;worldGrips()[other].armed=false;
            Fvector ref=grip.consumableRefK?otherPose.k:otherPose.i;
            ref.mad(world.j,-ref.dotproduct(world.j));
            if(ref.square_magnitude()>.04f) {
                ref.normalize_safe();const float angle=atan2f(-ref.dotproduct(world.k),ref.dotproduct(world.i));
                const float previous=state.capRadians;
                if(grip.capTwist.update(state,copvr::bottleOpeningAngle(angle,side),side)) {
                    Fmatrix capLocal,capWorld,otherBase=otherPose,otherInverse,capInHand;
                    capLocal.rotateY(copvr::bottleOpeningSign(side)*state.capRadians);capLocal.c.set(0,copvr::bottleCapHeight(state.capRadians),0);
                    capWorld.mul_43(world,capLocal);otherBase.c=otherPalm;otherInverse.invert(otherBase);capInHand.mul_43(otherInverse,capWorld);
                    // Begin at the exact final thread pose. Ease into the finger
                    // socket instead of teleporting sideways on the opening frame.
                    attachEmptyConsumable(other,copvr::ConsumableProp::BottleCap,capWorld,capInHand);
                    auto& detached=emptyConsumableHands()[other];
                    detached.capSeatFrom=capInHand.c;detached.capSeatTo.set(0,0,.022f);detached.capSeatSeconds=0.f;
                    if(palmSockets()[other].valid)detached.capSeatTo.mad(palmSockets()[other].normal,.012f);
                    grip.consumableOtherGrabbed=false;grip.capTwist.release();
                    pulse(side,.25f,22);pulse(other,.3f,25);
                    food.ApplyVRConsumableVisual();item.object().setVisible(FALSE);
                } else if(state.capRadians>previous+.01f&&now-grip.consumableLastSound>180) {
                    grip.consumableLastSound=now;drinkBank().play(copvr::DrinkClip::Twist,&actor,&capPos);pulse(other,.1f,10);
                }
            } else grip.capTwist.release();
        } else {
            if(grip.consumableOtherGrabbed)occupiedHands()[other]=worldGrips()[other].id!=u16(-1)||extraHand(other)||emptyAi2Hands()[other].held||emptyConsumableHands()[other].held;
            grip.consumableOtherGrabbed=false;grip.capTwist.release();
        }
    } else if(state.kind==copvr::ConsumableProp::Energy&&state.stage!=copvr::CanStage::Open) {
        Fvector tab;world.transform_tiny(tab,Fvector().set(0,.171743f,-.0015f));
        bool opened=false;
        if(otherFree&&controls.hands[other].squeeze>=.7f&&(grip.consumableOtherGrabbed||otherPalm.distance_to(tab)<.080f)) {
            Fmatrix inv;inv.invert(world);Fvector loc;inv.transform_tiny(loc,otherPalm);
            if(!grip.consumableOtherGrabbed) { grip.consumableOtherGrabbed=true;grip.consumableGrabStart=loc;pulse(other,.15f,15); }
            claimedHands()[other]=occupiedHands()[other]=true;worldGrips()[other].armed=false;
            opened=loc.y-grip.consumableGrabStart.y>.018f;
        } else {
            if(grip.consumableOtherGrabbed)occupiedHands()[other]=worldGrips()[other].id!=u16(-1)||extraHand(other)||emptyAi2Hands()[other].held||emptyConsumableHands()[other].held;
            grip.consumableOtherGrabbed=false;
        }
        CopVrNavigation nav{};
        if(navigation(nav))opened=opened||((nav.buttons&(side==0?COPVR_Y:COPVR_B))!=0);
        if(opened) {
            state.stage=copvr::CanStage::Open;grip.consumableOtherGrabbed=false;
            if(otherFree)occupiedHands()[other]=false;
            if(drinkBank().ready(state.kind)) {
                grip.drinkTiming.opened(now);
                drinkBank().play(copvr::DrinkClip::Tab,&actor,&tab);
            }
            pulse(side,.38f,30);
            food.ApplyVRConsumableVisual();item.object().setVisible(FALSE);
        }
    }
    const float target=state.stage==copvr::CanStage::Open?(state.kind==copvr::ConsumableProp::Conserva?105.f:40.f):0.f;
    const float step=_max(0.f,_min(.05f,Device.fTimeDelta))*600.f;
    if(grip.consumableLidDeg<target)grip.consumableLidDeg=_min(target,grip.consumableLidDeg+step);
    else grip.consumableLidDeg=_max(target,grip.consumableLidDeg-step);
    auto& vis=heldConsumableVisuals()[side];vis.active=true;vis.empty=false;vis.objectId=item.object().ID();vis.kind=state.kind;vis.stage=state.stage;
    vis.lidDeg=grip.consumableLidDeg;vis.capRadians=state.capRadians;vis.capRotationSign=copvr::bottleOpeningSign(side);vis.worldPose=world;vis.localInHand=local;vis.activeFrame=Device.dwFrame;
    Fvector lip;
    const Fvector lipLocal=state.kind==copvr::ConsumableProp::Conserva?Fvector().set(0,.055f*copvr::conservaModelScale,.061f*copvr::conservaModelScale):
        (state.kind==copvr::ConsumableProp::Bottle?Fvector().set(0,.265547f,0):Fvector().set(0,.170493f,.012f));
    world.transform_tiny(lip,lipLocal);
    const bool mouth=state.stage==copvr::CanStage::Open&&nearMouthZone(camera,lip,.115f);
    if(!mouth) { grip.mouthSince=0;return false; }
    if(grip.mouthSince==0)grip.mouthSince=now;
    if(state.kind==copvr::ConsumableProp::Conserva) {
        if(now-grip.mouthSince>=220) { pulse(side,.3f,28);return true; }
        return false;
    }
    const bool voiced=drinkBank().ready(state.kind);
    if(voiced)drinkBank().play(grip.drinkTiming.approach(state,now));
    const bool tilted=world.j.y<.45f;
    if(!tilted)return false;
    if(voiced)drinkBank().play(grip.drinkTiming.sip(state,now));
    if(now-grip.consumableLastSound>=520) { grip.consumableLastSound=now;pulse(side,.12f,12); }
    return copvr::advanceFastDrink(state,true,tilted,Device.fTimeDelta);
}
}
