#pragma once
#include "game_vr_controls.hpp"
#include "vr_preferences.hpp"
#include "loot_target.hpp"
#include "manual_pickup.hpp"
#include "game_vr_body.hpp"
#include "game_vr_motion.hpp"
#include "game_vr_navigation.hpp"
#include "xrGame/Actor.h"
#include "xrGame/ActorCondition.h"
#include "xrGame/Inventory.h"
#include "xrGame/inventory_item.h"
#include "xrGame/PhysicsShellHolder.h"
#include "xrGame/Level.h"
#include "xrGame/GamePersistent.h"
#include "xrGame/game_cl_base.h"
#include "xrGame/ExplosiveRocket.h"
#include "xrGame/Missile.h"
#include "xrGame/Grenade.h"
#include "xrGame/eatable_item.h"
#include "xrGame/WeaponAmmo.h"
#include "xrGame/player_hud.h"
#include "xrGame/WeaponKnife.h"
#include "Include/xrRender/Kinematics.h"
#include "xrPhysics/PhysicsShell.h"
#include "xrServerEntities/xrMessages.h"
#include "game_vr_collision.hpp"

#include "game_vr_discarded_props.hpp"
#include "consumable_hand_pose.hpp"
#include "drink_audio.hpp"
#include "use_hand.hpp"
namespace copvr_game {
enum class WorldIntent { Stow,Consume,Equip,EquipGrenade,RemoteEquip };
struct WorldGrip {
    copvr::GripGap trackingGap;
    u16 id=u16(-1);
    bool armed=false,triggerArmed=false;
    u16 pending=u16(-1);
    u32 pendingUntil=0;
    WorldIntent intent=WorldIntent::Stow;
    u32 useSince=0;
    u32 mouthSince=0;
    u32 bodyContactSince=0;
    bool wrapActive=false;
    float wrapLastAng=0.f;
    float wrapSignedRad=0.f;
    int wrapLastQuarter=0;
    float wrapAnchorT=0.56f;
    Fvector wrapRefU{};
    Fvector wrapLastFDir{};
    u32 wrapStartedAt=0;
    u32 wrapLostSince=0;
    bool bandageActive=false;
    bool syretteActive=false;
    bool syretteUncapped=false;
    bool syretteStabbed=false;
    bool syretteInjecting=false;
    u32 syretteInjectStart=0;
    u32 syretteMouthSince=0;
    u32 syretteBumpCooldown=0;
    u32 syretteLastRumble=0;
    bool ai2Mode=false;
    bool ai2Open=false;
    float ai2LidDeg=0.f;
    float ai2LidVel=0.f;
    u32 ai2GrabbedAt=0;
    bool ai2OtherHover=false;
    u8 ai2FlickFrames=0;
    MotionHistory ai2WristMotion;
    bool stowHover=false;
    bool consumableMode=false,consumableOtherGrabbed=false,consumableRefK=false;
    float consumableLidDeg=0.f;
    Fvector consumableGrabStart{};
    Fvector consumablePrevKnife{};
    bool consumableKnifeValid=false;
    u32 consumableLastSound=0;
    copvr::DrinkTiming drinkTiming{};
    copvr::CanKnifeGesture canKnife;
    copvr::CapTwistGesture capTwist;
    copvr::ConsumableProp pendingEmpty=copvr::ConsumableProp::None;
    Fmatrix pendingEmptyPose{},pendingEmptyLocal{};
    bool pulling=false;
    float pullT=0.f;
    float pullDuration=.22f;
    float pullArc=.08f;
    Fmatrix pullStartXform;
    Fmatrix offset;
    MotionHistory motion;
};
inline WorldGrip* worldGrips() { static WorldGrip value[2]; return value; }
struct EmptyAi2Hand {
    bool held = false;
    SyretteVariant variant = SyretteVariant::None;
    float lidDeg = 122.f;
    Fmatrix pose{};
    MotionHistory motion;
};
inline EmptyAi2Hand* emptyAi2Hands() { static EmptyAi2Hand value[2]; return value; }
struct RemoteLootHover {
    u16 id=u16(-1);
    Fvector handPos{};
    Fvector itemPos{};
    float radius=.08f;
    bool pulling=false;
    bool valid=false;
};
inline RemoteLootHover* remoteLootHovers() { static RemoteLootHover values[2]; return values; }
struct InventoryExtraction { u16 item=u16(-1),actor=u16(-1); int side=1; u32 until=0; };
inline InventoryExtraction& inventoryExtraction() { static InventoryExtraction value; return value; }
struct OwnedRelease {
    u16 item=u16(-1),actor=u16(-1); u32 until=0;
    Fmatrix pose; Fvector linear,angular;
};
inline OwnedRelease* ownedReleases() { static OwnedRelease values[2]; return values; }
inline bool ownedReleaseFor(u16 id) { for(int i=0;i<2;++i) if(ownedReleases()[i].item==id) return true; return false; }
inline bool queueOwnedRelease(CActor& actor,CInventoryItem& item,const Fmatrix& pose,const Fvector& linear,const Fvector& angular) {
    OwnedRelease* free=nullptr; for(int i=0;i<2;++i) if(ownedReleases()[i].item==u16(-1)) { free=&ownedReleases()[i]; break; }
    if(!free||ownedReleaseFor(item.object().ID())||item.object().H_Parent()!=&actor||item.IsQuestItem()||!item.CanTake()||
        item.object().getDestroy()||!_valid(pose)||!_valid(linear)||!_valid(angular)) return false;
    auto& release=*free;
    if(actor.inventory().InSlot(&item)&&actor.inventory().SlotIsPersistent(item.CurrSlot())) return false;
    release.item=item.object().ID(); release.actor=actor.ID(); release.until=Device.dwTimeGlobal+2000;
    release.pose=pose; release.linear=linear; release.angular=angular;
    if(auto weapon=smart_cast<CWeapon*>(&item)) {
        weapon->Action(kWPN_FIRE,CMD_STOP);
        resetSupportGrip();
    }
    NET_Packet packet; item.object().u_EventGen(packet,GE_OWNERSHIP_REJECT,actor.ID());
    packet.w_u16(item.object().ID());
    packet.w_u8(0); // just_before_destroy
    packet.w_vec3(pose.c);
    item.object().u_EventSend(packet);
    return true;
}
// A transient HUD/quick-slot body and its inventory model can have different
// origins. Match their centres and carry over the post-collision velocity.
inline bool finishItemFlight(CActor& actor,CInventoryItem& item,Fmatrix centre,
    const NativeDiscardedPhysicsHandle& flight) {
    // The analytic fallback lacks collision checks and may have crossed a
    // wall or the floor. Keep the real inventory item safe in that case.
    Fvector local,offset,linear,spin;
    if(!item.object().Visual() || !sampleDiscardedVelocity(flight,linear,spin)) return false;
    item.object().Visual()->getVisData().box.getcenter(local);
    centre.transform_dir(offset,local);
    centre.c.sub(offset);
    return queueOwnedRelease(actor,item,centre,linear,spin);
}
inline bool queueInventoryExtraction(CActor& actor,CInventoryItem& item,int side) {
    auto& request=inventoryExtraction();
    if(side<0||side>1||request.item!=u16(-1)||quickProxy(item.object().ID())||item.object().H_Parent()!=&actor||item.IsQuestItem()||
        !item.CanTake()||occupiedHands()[side]||extraHand(side)||emptyConsumableHands()[side].held) return false;
    if(actor.inventory().InSlot(&item)&&actor.inventory().SlotIsPersistent(item.CurrSlot())) return false;
    auto grenade=smart_cast<CGrenade*>(&item);
    if((smart_cast<CMissile*>(&item)&&!(grenade&&grenade->Useful()))||smart_cast<CExplosiveRocket*>(&item)) return false;
    if(side==primaryHand()&&actor.inventory().ActiveItem()) {
        actor.inventory().Action(kWPN_FIRE,CMD_STOP); actor.inventory().Activate(NO_ACTIVE_SLOT);
    }
    request.item=item.object().ID(); request.actor=actor.ID(); request.side=side;
    request.until=Device.dwTimeGlobal+2500;
    resetSupportGrip(); return true;
}
inline CInventoryItem* worldItem(u16 id) {
    if(id==u16(-1)) return nullptr;
    auto item=smart_cast<CInventoryItem*>(Level().Objects.net_Find(id));
    return item&&!item->object().getDestroy()&&!item->object().H_Parent()?item:nullptr;
}
inline CInventoryItem* heldItem(CActor& actor,u16 id) {
    if(auto* q=quickProxy(id)) return q->phase==QuickProxy::Held?quickOwned(actor,*q):nullptr;
    return worldItem(id);
}
inline void releaseUseOffhand(int side) {
    const int other=1-side;
    if(!useHands()[other].empty && !useHands()[other].pending && worldGrips()[other].id==u16(-1) &&
       !extraHand(other) && !emptyConsumableHands()[other].held && !emptyAi2Hands()[other].held)
        occupiedHands()[other]=false;
}
inline void releaseWorldItem(int side,bool throwing,bool keepHidden=false) {
    auto& held=worldGrips()[side];
    if(auto* q=quickProxy(held.id)) {
        // Cancellation (menu, tracking loss, ownership change) just removes
        // the transient representation. Consumption keeps the ID until Eat.
        if(q->phase==QuickProxy::Held && !keepHidden) *q={};
    } else if(auto item=worldItem(held.id)) {
        if(keepHidden) {
            item->object().setVisible(FALSE);
        } else if(useHands()[side].kind!=NoUse||held.syretteActive||held.ai2Mode||held.bandageActive||held.consumableMode) {
            if(auto food=smart_cast<CEatableItem*>(item)) food->ApplyVRConsumableVisual();
            item->object().setVisible(TRUE);
        }
        if(auto actor=smart_cast<CActor*>(Level().CurrentControlEntity())) guardReleasedCollision(*actor,*item);
        if(!keepHidden) {
            if(auto shell=item->object().PPhysicsShell()) {
                shell->EnableCollision(); shell->Enable();
                Fvector velocity; velocity.set(0,0,0);
                if(throwing)velocity=held.motion.throwLinear();
                shell->set_LinearVel(velocity);
                shell->set_AngularVel(throwing?held.motion.angular:Fvector().set(0,0,0));
            }
        }
    }
    if(held.consumableOtherGrabbed) {
        const int other=1-side;
        occupiedHands()[other]=worldGrips()[other].id!=u16(-1)||extraHand(other)||emptyAi2Hands()[other].held||emptyConsumableHands()[other].held;
    }
    auto& used=useHands()[side];
    if(used.count||used.pinching)releaseUseOffhand(side);
    used=UseHand{};
    held.consumableMode=false; held.consumableOtherGrabbed=false; held.consumableLidDeg=0.f;
    held.canKnife={}; held.capTwist={}; held.consumableLastSound=0; held.drinkTiming={};
    held.consumableKnifeValid=false;
    heldConsumableVisuals()[side].active=false;
    held.id=u16(-1); held.armed=false; held.motion.reset(); occupiedHands()[side]=extraHand(side)||emptyAi2Hands()[side].held||emptyConsumableHands()[side].held;
    heldObjectRadius()[side]=extraHand(side)?.04f:(emptyAi2Hands()[side].held?.165f:0.f);
    held.useSince=0; held.mouthSince=0; held.bodyContactSince=0;
    held.wrapActive=false; held.wrapLastAng=0.f; held.wrapSignedRad=0.f; held.wrapLastQuarter=0; held.wrapAnchorT=0.45f;
    held.wrapRefU.set(0.f,1.f,0.f); held.wrapLastFDir.set(0.f,0.f,1.f); held.wrapStartedAt=0; held.wrapLostSince=0;
    held.bandageActive=false;
    held.syretteActive=false; held.syretteUncapped=false; held.syretteStabbed=false; held.syretteInjecting=false;
    held.syretteInjectStart=0; held.syretteMouthSince=0; held.syretteBumpCooldown=0; held.syretteLastRumble=0;
    held.ai2Mode=false; held.ai2Open=false; held.ai2LidDeg=0.f; held.ai2LidVel=0.f; held.ai2GrabbedAt=0; held.ai2OtherHover=false;
    held.ai2FlickFrames=0; held.ai2WristMotion.reset();
    heldSyretteVisuals()[side].active=false;
    heldBandageVisuals()[side].active=false;
    if(!emptyAi2Hands()[side].held) heldAi2Visuals()[side].active=false;
    held.stowHover=false;
    held.pulling=false; held.pullT=0.f;
}
inline void releaseWorldItems(bool resetWeapon=true) {
    useHands()[0]=useHands()[1]=UseHand{};
    for(auto& pack:spentPacks())pack=SpentPack{};
    emptyConsumableHands()[0]=emptyConsumableHands()[1]=EmptyConsumableHand{};
    heldConsumableVisuals()[0]=heldConsumableVisuals()[1]=HeldConsumableVisual{};
    for(int i=0;i<16;++i) discardedConsumables()[i]=DiscardedConsumable{};
    emptyAi2Hands()[0]=emptyAi2Hands()[1]=EmptyAi2Hand{};
    for(int i=0;i<8;++i) discardedAi2Cases()[i]=DiscardedAi2Case{};
    collectNativeDiscardedPhysics();
    heldAi2Visuals()[0].active=heldAi2Visuals()[1].active=false;
    heldBandageVisuals()[0].active=heldBandageVisuals()[1].active=false;
    for(int s=0;s<2;++s) {
        if(auto item=worldItem(worldGrips()[s].pending)) {
            item->object().setVisible(TRUE);
            if(auto shell=item->object().PPhysicsShell()) { shell->EnableCollision(); shell->Enable(); }
        }
    }
    releaseWorldItem(0,false); releaseWorldItem(1,false);
    for(auto& q:quickProxies()) q={};
    collectNativeDiscardedPhysics();
    remoteLootHovers()[0]=remoteLootHovers()[1]=RemoteLootHover{};
    resetReleasedCollisions();
    worldGrips()[0].pending=worldGrips()[1].pending=u16(-1);
    worldGrips()[0].pendingEmpty=worldGrips()[1].pendingEmpty=copvr::ConsumableProp::None;
    inventoryExtraction()=InventoryExtraction{};
    ownedReleases()[0]=ownedReleases()[1]=OwnedRelease{};
    if(resetWeapon) primaryHand()=copvr::dominantHand();
    weaponTransferLatched()=false;
    resetSupportGrip();
}
inline bool reachablePoint(CActor& actor,CInventoryItem& item,const Fvector& grip,const Fvector& point) {
    Fvector direction; direction.sub(point,grip);
    const float distance=direction.magnitude();
    if(distance<.001f) return true;
    direction.div(distance); collide::rq_result hit;
    return !Level().ObjectSpace.RayPick(grip,direction,distance,collide::rqtBoth,hit,&actor)||hit.O==&item.object();
}
inline bool worldWeaponHandle(CInventoryItem& item,const Fvector& palm) {
    auto weapon=smart_cast<CWeapon*>(&item);
    if(!weapon||weapon->BaseSlot()==KNIFE_SLOT||weapon->BaseSlot()==BINOCULAR_SLOT) return false;
    const auto section=item.object().cNameSect(); Fvector local;
    if(pSettings->line_exist(section,"copvr_world_grip")) local=pSettings->r_fvector3(section,"copvr_world_grip");
    else {
        // Use the game's authored world-model hand attachment. The inverse
        // maps the actor's hand origin into the weapon, without a bbox guess.
        Fmatrix attachment,inverse;
        auto rotation=pSettings->r_fvector3(section,"orientation"); rotation.mul(PI/180.f);
        attachment.setHPB(rotation.x,rotation.y,rotation.z); attachment.c=pSettings->r_fvector3(section,"position");
        inverse.invert(attachment); local=inverse.c;
    }
    Fvector world; item.object().XFORM().transform_tiny(world,local);
    return palm.distance_to(world)<=.10f;
}
inline bool equipWorldWeapon(CActor& actor,CInventoryItem& item,int side) {
    auto& inventory=actor.inventory();
    if(!smart_cast<CWeapon*>(&item)||item.object().H_Parent()!=&actor||inventory.IsSlotBlocked(&item)) return false;
    u16 slot=inventory.InSlot(&item)?item.CurrSlot():NO_ACTIVE_SLOT;
    if(slot==NO_ACTIVE_SLOT) {
        // Prefer an empty compatible slot for an explicit handle grip.
        const u16 candidates[]={item.BaseSlot(),INV_SLOT_2,INV_SLOT_3};
        for(auto candidate:candidates) if(candidate!=NO_ACTIVE_SLOT&&candidate<=inventory.LastSlot()&&
            inventory.CanPutInSlot(&item,candidate)&&inventory.Slot(candidate,&item,true)) { slot=candidate; break; }
    }
    if(slot==NO_ACTIVE_SLOT) {
        // A grip on a third weapon is an explicit equip request. Make room
        // in an inactive weapon slot by storing its occupant, never dropping it.
        const bool preferSlot2=equipmentLayout().side(side)==0;
        const u16 candidates[]={u16(preferSlot2?INV_SLOT_2:INV_SLOT_3),u16(preferSlot2?INV_SLOT_3:INV_SLOT_2)};
        for(auto candidate:candidates) {
            if(candidate==inventory.GetActiveSlot()||inventory.SlotIsPersistent(candidate)) continue;
            auto previous=inventory.ItemFromSlot(candidate);
            if(!previous||inventory.IsSlotBlocked(previous)||!inventory.CanPutInRuck(previous)) continue;
            if(!inventory.Ruck(previous)) continue;
            if(inventory.CanPutInSlot(&item,candidate)&&inventory.Slot(candidate,&item,true)) { slot=candidate; break; }
            inventory.Slot(candidate,previous,true); // roll back incompatible placement
        }
    }
    if(slot==NO_ACTIVE_SLOT) return false;
    inventory.Action(kWPN_FIRE,CMD_STOP);
    resetSupportGrip();
    inventory.Activate(slot);
    if(worldGrips()[side].intent==WorldIntent::RemoteEquip) {
        if(inventory.GetNextActiveSlot()!=slot) return false;
        // Reuse the belt draw transition so an old active item keeps its
        // hand until the new slot is ready, even during a hide animation.
        auto& belt=bodyEquipmentState();
        belt.pendingSlot=slot;
        belt.pendingHand=side;
        belt.pendingUntil=Device.dwTimeGlobal+2500;
        copvr::automaticEquip().unslotted(item.object().ID());
    } else {
        primaryHand()=side;
        pulse(side,.3f,30);
    }
    Msg("* CoPVR: world weapon equipped hand=%d id=%u slot=%u",side,item.object().ID(),slot);
    return true;
}
inline bool storeWorldItem(CActor& actor,int side,WorldIntent intent) {
    auto& held=worldGrips()[side]; auto item=heldItem(actor,held.id);
    const bool quick=quickProxy(held.id)!=nullptr;
    if(!item || (quick?intent!=WorldIntent::Consume:!actor.inventory().CanTakeItem(item))) return false;
    const u16 id=held.id;
    const bool hideUntilTaken=(intent==WorldIntent::Consume);
    releaseWorldItem(side,false,hideUntilTaken);
    if(intent!=WorldIntent::Stow) {
        held.pending=id; held.pendingUntil=Device.dwTimeGlobal+2000; held.intent=intent;
        claimedHands()[side]=true;
    }
    if(!quick) Game().SendPickUpEvent(actor.ID(),id);
    pulse(side,.2f,20);
    Msg("* CoPVR: hand %d stow request for world item %u",side,id);
    return true;
}
inline bool equipInventoryGrenade(CActor& actor,CInventoryItem& item,int side) {
    auto grenade=smart_cast<CGrenade*>(&item); auto& inventory=actor.inventory();
    if(!grenade||!grenade->Useful()||item.object().H_Parent()!=&actor||inventory.IsSlotBlocked(&item)) return false;
    auto previous=inventory.ItemFromSlot(GRENADE_SLOT);
    if(previous!=&item) {
        if(previous&&(inventory.GetActiveSlot()==GRENADE_SLOT||!inventory.Ruck(previous))) return false;
        if(!inventory.Slot(GRENADE_SLOT,&item,true)) {
            if(previous) inventory.Slot(GRENADE_SLOT,previous,true);
            return false;
        }
    }
    primaryHand()=side; resetSupportGrip(); inventory.Activate(GRENADE_SLOT); pulse(side,.3f,30); return true;
}
enum class ConsumableKind : u8 { None, Mouth, Bandage, Injector, Medkit, Conserva, Bottle, Energy };
inline ConsumableKind classifyConsumable(CInventoryItem* item) {
    auto food=smart_cast<CEatableItem*>(item);
    if(!food||food->Empty()) return ConsumableKind::None;
    const auto& sect=item->object().cNameSect();
    if(!sect.size()) return ConsumableKind::None;
    const char* name=sect.c_str();
    if(strstr(name,"bandage")) return ConsumableKind::Bandage;
    if(strstr(name,"medkit"))  return ConsumableKind::Medkit;
    if(strstr(name,"antirad")) return ConsumableKind::Mouth;
    if(food->VRConsumable().kind==copvr::ConsumableProp::Conserva) return ConsumableKind::Conserva;
    if(food->VRConsumable().kind==copvr::ConsumableProp::Bottle) return ConsumableKind::Bottle;
    if(food->VRConsumable().kind==copvr::ConsumableProp::Energy) return ConsumableKind::Energy;
    // Food (bread, kolbasa, conserva), drinks (vodka, energy_drink), and pills (drug_*) go to mouth!
    return ConsumableKind::Mouth;
}
inline bool isMouthEdibleFood(CInventoryItem* item) {
    return classifyConsumable(item) == ConsumableKind::Mouth;
}
inline bool getTargetForearmSegment(const CopVrControls& controls,const Fmatrix& camera,int targetArm,Fvector& outElbow,Fvector& outWrist,Fvector& outRefUp) {
    const auto& fb=fullBodyWristSync();
    Fmatrix otherAim; Fvector otherGrip;
    const bool hasOther=hand(controls,targetArm,camera,otherAim,otherGrip);
    if(fb.valid[targetArm]&&(Device.dwFrame-fb.frame[targetArm])<=2) {
        outElbow=fb.elbowWorld[targetArm];
        outWrist=fb.wristWorld[targetArm];
        outRefUp=hasOther?otherAim.j:Fvector().set(0.f,1.f,0.f);
        return outElbow.distance_to_sqr(outWrist)>0.01f;
    }
    if(hasOther) {
        outWrist=trackedPalm(otherAim,otherGrip,targetArm);
        outElbow=outWrist; outElbow.mad(otherAim.k,-0.27f);
        outRefUp=otherAim.j;
        return true;
    }
    return false;
}
inline bool nearChestHealZone(const Fmatrix& camera,const Fvector& pos) {
    Fmatrix chest,inv;
    if(!chestFrame(camera,chest)) return false;
    inv.invert(chest);
    Fvector lp; inv.transform_tiny(lp,pos);
    return _abs(lp.x)<0.18f && lp.y>-0.44f && lp.y<-0.10f && lp.z>-0.06f && lp.z<0.26f;
}
inline bool nearMouthZone(const Fmatrix& camera,const Fvector& itemPos,float radius=0.135f) {
    CopVrHead head{}; if(!postureHead(head)) return false;
    Fvector eyeWorld,fwdWorld,upWorld;
    eyeWorld.set(head.position[0],head.position[1],head.position[2]); camera.transform_tiny(eyeWorld);
    fwdWorld.set(head.direction[0],head.direction[1],head.direction[2]); camera.transform_dir(fwdWorld); fwdWorld.normalize_safe();
    upWorld.set(head.up[0],head.up[1],head.up[2]); camera.transform_dir(upWorld); upWorld.normalize_safe();
    // Mouth sits ~11cm below eyes and ~8cm forward along headset facing direction
    Fvector mouth=eyeWorld;
    mouth.mad(upWorld,-0.11f);
    mouth.mad(fwdWorld,0.08f);
    return itemPos.distance_to(mouth)<radius;
}
}
#include "game_vr_consumables.hpp"
#include "use_actions.hpp"
namespace copvr_game {
inline Fmatrix syretteHandLocalPose(int side) {
    // GUNSLINGER soft syrette gripped cleanly inside the curled fist hollow OUTSIDE the gloved palm mesh:
    //   +Z (k) = needle & cap tip sticking cleanly out thumb/index side (+aim.j, ~16 deg forward)
    //   +X (i) = palmNormal (s, 0, 0) -> Y/B squashes soft tube flat between palm & fingers
    //   +Y (j) = k x i -> det = +1 pure rotation on BOTH left (side==0) and right (side==1) hands!
    const float s = (side == 0) ? 1.f : -1.f;
    Fvector kAxis; kAxis.set(0.f, 0.96f, 0.28f); kAxis.normalize();
    Fvector iAxis; iAxis.set(s, 0.f, 0.f);
    Fvector jAxis; jAxis.crossproduct(kAxis, iAxis); jAxis.normalize();
    Fmatrix m; m.identity();
    m.i = iAxis; m.j = jAxis; m.k = kAxis;
    m.c.set(s * 0.030f, 0.012f, 0.024f);
    return m;
}
inline Fmatrix ai2HandLocalPose(int side) {
    // AI-2 case seated flat on top of the dedicated open-tray palm pose for BOTH hands:
    //   +Y (j) = palmNormal = (s, 0, 0) -> lid faces straight out of palm!
    //   +Z (k) = (0, 0, +1) -> hinge toward fingertips (lid flips UP & AWAY, text right-side up!)
    //   +X (i) = j x k = (0, -s, 0) -> det = +1 pure rotation on BOTH hands!
    const float s = (side == 0) ? 1.f : -1.f;
    Fmatrix m; m.identity();
    m.i.set(0.f, -s, 0.f);
    m.j.set(s,  0.f, 0.f);
    m.k.set(0.f, 0.f, 1.f);
    m.c.set(s * 0.041f, -0.007f, 0.016f);
    return m;
}
inline Fmatrix bandageHandLocalPose(int side) {
    // Compact 0.48x bandage roll seated cleanly outside the palm leather inside the dedicated gentle finger wrap!
    const float s = (side == 0) ? 1.f : -1.f;
    Fmatrix m; m.identity();
    m.c.set(s * 0.042f, 0.004f, 0.028f);
    return m;
}
inline Fmatrix syretteInAi2Local() {
    // GUNSLINGER soft syrette nestled snugly inside the left compartment of ai2_body_*.ogf!
    // Syrette +Z (cap tip) points toward -Z (front latch toward player), crimped tail toward +Z (hinge).
    Fmatrix m; m.identity();
    m.i.set(-1.f, 0.f, 0.f);
    m.j.set( 0.f, 1.f, 0.f);
    m.k.set( 0.f, 0.f,-1.f);
    m.c.set(-0.0352f, -0.0028f, +0.020f);
    return m;
}
inline void spawnDiscardedAi2(SyretteVariant v, float lidDeg, const Fmatrix& pose, const Fvector& linVel, const Fvector& angVel) {
    auto* pool = discardedAi2Cases();
    int slot = 0;
    u32 oldest = u32(-1);
    for (int i = 0; i < 8; ++i) {
        if (!pool[i].active || copvr::discardedPropExpired(Device.dwTimeGlobal,pool[i].until)) { slot = i; break; }
        if (pool[i].until < oldest) { oldest = pool[i].until; slot = i; }
    }
    auto& d = pool[slot];d=DiscardedAi2Case{};
    d.active=true;d.variant=v;d.lidAngleDeg=lidDeg;
    d.until=Device.dwTimeGlobal+copvr::discardedPropLifetimeMs;d.pose=pose;
    const auto actor=smart_cast<CActor*>(Level().CurrentControlEntity());
    d.physics=createNativeDiscardedPhysics(discardedAi2Descriptor(v,lidDeg),pose,linVel,angVel,actor?actor->ID():u16(-1));
}
inline void updateEmptyAndDiscardedAi2(CActor& actor,const CopVrControls& controls, const Fmatrix& camera, bool allowed) {
    const float dt = _min(0.05f, Device.fTimeDelta);
    const u32 now = Device.dwTimeGlobal;
    for (int i=0;i<8;++i) {
        auto& d=discardedAi2Cases()[i];if(!d.active)continue;
        if(copvr::discardedPropExpired(now,d.until)) { d=DiscardedAi2Case{};continue; }
        if(!sampleNativeDiscardedPhysics(d.physics,d.pose))d=DiscardedAi2Case{};
    }
    // Update any empty open AI-2 case still gripped in hand after the syrette was pulled out
    for (int side = 0; side < 2; ++side) {
        auto& e = emptyAi2Hands()[side];
        if (!e.held) continue;
        if(!allowed&&actor.g_Alive()) {
            occupiedHands()[side]=claimedHands()[side]=true;
            heldAi2Visuals()[side].activeFrame=Device.dwFrame;continue;
        }
        Fmatrix pose; Fvector grip;
        if (!allowed || !hand(controls, side, camera, pose, grip)) {
            spawnDiscardedAi2(e.variant, e.lidDeg, e.pose, Fvector().set(0,0,0), Fvector().set(0,0,0));
            e = EmptyAi2Hand{};
            heldAi2Visuals()[side].active = false;
            occupiedHands()[side] = extraHand(side);
            heldObjectRadius()[side] = extraHand(side) ? .04f : 0.f;
            continue;
        }
        pose.c = trackedPalm(pose, grip, side);
        const Fmatrix local = ai2HandLocalPose(side);
        e.pose.mul_43(pose, local);
        e.motion.update(unsmoothedHandPose(e.pose, camera, side), dt);
        occupiedHands()[side] = true;
        claimedHands()[side] = true;
        heldObjectRadius()[side] = 0.165f;

        auto& vis = heldAi2Visuals()[side];
        vis.active = true;
        vis.variant = e.variant;
        vis.lidAngleDeg = e.lidDeg;
        vis.hasSyrette = false;
        vis.worldPose = e.pose;
        vis.localInHand = local;
        vis.activeFrame = Device.dwFrame;

        if (controls.hands[side].squeeze < .25f) {
            spawnDiscardedAi2(e.variant, e.lidDeg, e.pose, e.motion.throwLinear(), e.motion.angular);
            e = EmptyAi2Hand{};
            vis.active = false;
            occupiedHands()[side] = extraHand(side);
            heldObjectRadius()[side] = extraHand(side) ? .04f : 0.f;
            pulse(side, .18f, 16);
        }
    }
}
inline bool closestPointOnTargetArm(const CopVrControls& controls,const Fmatrix& camera,int targetArm,const Fvector& queryPos,Fvector& outClosest,float& outDist) {
    auto closestOnSeg = [&](const Fvector& a,const Fvector& b,float tMin,float tMax,Fvector& pt) -> float {
        Fvector seg; seg.sub(b, a);
        const float len2 = seg.square_magnitude();
        if (len2 < 1e-4f) return 1e9f;
        Fvector rel; rel.sub(queryPos, a);
        const float t = _max(tMin, _min(tMax, rel.dotproduct(seg) / len2));
        pt.mad(a, seg, t);
        return queryPos.distance_to(pt);
    };
    bool found = false;
    outDist = 1e9f;
    const auto& fb = fullBodyWristSync();
    if (fb.valid[targetArm] && (Device.dwFrame - fb.frame[targetArm]) <= 2) {
        Fvector pt;
        float d = closestOnSeg(fb.elbowWorld[targetArm], fb.wristWorld[targetArm], 0.08f, 0.90f, pt);
        if (d < outDist) { outDist = d; outClosest = pt; found = true; }
        d = closestOnSeg(fb.shoulderWorld[targetArm], fb.elbowWorld[targetArm], 0.18f, 0.95f, pt);
        if (d < outDist) { outDist = d; outClosest = pt; found = true; }
    } else {
        Fvector elbowW, wristW, refUpW;
        if (getTargetForearmSegment(controls, camera, targetArm, elbowW, wristW, refUpW)) {
            Fvector pt;
            float d = closestOnSeg(elbowW, wristW, 0.08f, 0.90f, pt);
            if (d < outDist) { outDist = d; outClosest = pt; found = true; }
        }
    }
    return found;
}
inline void playSyretteSfx(bool isCapPop, IGameObject* owner, const Fvector& pos) {
    if (!GEnv.Sound) return;
    static ref_sound sndCap, sndInject;
    ref_sound& s = isCapPop ? sndCap : sndInject;
    if (!s._handle()) {
        s.create(isCapPop ? "copvr\\medical\\syringe2" : "copvr\\medical\\syringe1", st_Effect, sg_SourceType);
    }
    if (s._handle()) {
        s.play_at_pos(owner, pos);
    }
}
inline bool handInAnyBodyZone(const Fmatrix& camera,const Fvector& palm,int side) {
    // Use the live belt selection: nominal slots include empty pouches and
    // do not follow the body-mounted interaction points.
    if(bodyEquipmentState().hover[side]>=0) return true;
    Fmatrix frame;
    if(headGestureFrame(camera,frame)) {
        Fmatrix inv; inv.invert(frame); Fvector p; inv.transform_tiny(p,palm);
        if(copvr::headWeaponVolume(equipmentLayout().lateral(p.x),p.y,p.z,false)||copvr::templeVolume(p.x,p.y,p.z)) return true;
    }
    return false;
}
inline bool handNearActiveWeapon(const CopVrControls& controls,const Fmatrix& camera,const Fvector& palm,int side,bool weaponActive) {
    if(!weaponActive||side==primaryHand()||weaponHold().detached()) return false;
    const auto& hover=weaponGrabHover();
    if(hover.kind!=WeaponGrabHover::None && Device.dwFrame-hover.frame<=1 &&
        palm.distance_to(hover.worldPos)<.155f) return true;
    Fmatrix otherPose; Fvector otherGrip;
    if(!hand(controls,primaryHand(),camera,otherPose,otherGrip)) return false;
    Fvector dir=otherPose.k; dir.normalize_safe();
    Fvector rel; rel.sub(palm,otherGrip);
    const float proj=_max(-.10f,_min(.48f,rel.dotproduct(dir)));
    Fvector closest; closest.mad(otherGrip,dir,proj);
    return palm.distance_to(closest)<.115f;
}
struct LootTarget {
    CInventoryItem* item=nullptr;
    bool remote=false;
};
inline LootTarget findLootTarget(CActor& actor,const WorldGrip* held,int side,const Fvector& grip,
    const Fvector& palm,const Fvector& origin,const Fvector& aim,bool remote,u16 previous,bool closing) {
    // Resolve contact and pointing together so the icon and Grip always use
    // the same object. Physical contact retains priority over remote pickup.
    xr_vector<ISpatial*> nearby;
    g_pGamePersistent->SpatialSpace.q_sphere(nearby,0,STYPE_COLLIDEABLE,grip,remote?copvr::loot::range:.22f);
    collide::rq_result hit{};
    const bool pointed=remote && Level().ObjectSpace.RayPick(origin,aim,copvr::loot::range,collide::rqtBoth,hit,&actor);
    CInventoryItem* nearItem=nullptr;
    CInventoryItem* remoteItem=nullptr;
    float bestNear=.11f, bestScore=copvr::loot::miss;
    for(auto spatial:nearby) {
        auto candidate=smart_cast<CInventoryItem*>(spatial->dcast_GameObject());
        if(!candidate||!candidate->CanTake()) continue;
        auto& object=candidate->object();
        if(object.getDestroy()||object.H_Parent()||!object.getVisible()||
            object.ID()==held[1-side].id||object.ID()==held[1-side].pending) continue;
        auto grenade=smart_cast<CGrenade*>(&object);
        if((smart_cast<CMissile*>(&object)&&!(grenade&&grenade->Useful()))||smart_cast<CExplosiveRocket*>(&object)) continue;
        auto shell=object.PPhysicsShell();
        if(!candidate->IsQuestItem()&&(!shell||!shell->isActive())) continue;
        Fvector center; object.Center(center);
        const float distance=grip.distance_to(center), radius=object.Radius();
        if(distance<=.22f+radius) {
            const bool handle=worldWeaponHandle(*candidate,palm);
            const float gap=handle?-1.f:_max(0.f,distance-_min(radius,.12f));
            if(gap<bestNear && reachablePoint(actor,*candidate,grip,center)) {
                nearItem=candidate; bestNear=gap;
            }
        }
        if(!remote || nearItem) continue;
        const bool direct=pointed && hit.O==&object;
        Fvector delta,perp; delta.sub(center,origin);
        const float along=delta.dotproduct(aim);
        perp.mad(delta,aim,-along);
        const float score=copvr::loot::score(distance,along,perp.magnitude(),radius,
            direct,previous==object.ID(),closing);
        if(score>=bestScore) continue;
        if(!direct && !reachablePoint(actor,*candidate,origin,center)) {
            // A shelf lip or another small item can obscure the centre.
            // Test an actual point inside the upper half of the visual too.
            if(!object.Visual()) continue;
            const auto& box=object.Visual()->getVisData().box;
            Fvector local,upper; box.getcenter(local);
            local.y+=.32f*(box.vMax.y-box.vMin.y);
            object.XFORM().transform_tiny(upper,local);
            if(!reachablePoint(actor,*candidate,origin,upper)) continue;
        }
        remoteItem=candidate; bestScore=score;
    }
    return nearItem?LootTarget{nearItem,false}:LootTarget{remoteItem,remoteItem!=nullptr};
}
inline Fmatrix computeRemoteGripOffset(CInventoryItem& item,int side) {
    auto& object=item.object();
    Fmatrix offset; offset.identity();
    Fmatrix inverse; inverse.invert(object.XFORM());
    Fvector center,localCenter;
    object.Center(center); inverse.transform_tiny(localCenter,center);
    Fvector anchor; anchor.set(0,0,0);
    const auto& palm=palmSockets()[side];
    if(palm.valid) anchor=palm.aimOffset;
    if(object.Visual()) {
        const auto& box=object.Visual()->getVisData().box;
        if(smart_cast<CWeapon*>(&item)) {
            // Seat pulled pistol/rifle handle squarely inside the curled fingers (not behind the wrist!)
            const float extX=box.vMax.x-box.vMin.x;
            const float extY=box.vMax.y-box.vMin.y;
            const float extZ=box.vMax.z-box.vMin.z;
            localCenter.set((box.vMin.x+box.vMax.x)*.5f,
                box.vMin.y+extY*.28f,
                box.vMin.z+extZ*.20f);
            if(pSettings->line_exist(object.cNameSect(),"copvr_world_grip"))
                localCenter=pSettings->r_fvector3(object.cNameSect(),"copvr_world_grip");
            // Shift weapon grip forward into curled fingers & slightly down so trigger guard sits over index finger
            anchor.z+=.028f;
            anchor.y-=.016f;
            (void)extX;
        } else {
            // Non-weapon loot (medkits, ammo, food, artefacts): center tightly inside the palm!
            box.getcenter(localCenter);
            if(palm.valid) {
                const float halfW=(box.vMax.x-box.vMin.x)*.5f;
                anchor.mad(palm.normal,_min(.026f,halfW*.42f+.006f));
                anchor.z+=.012f;
            }
        }
    }
    offset.c.sub(anchor,localCenter);
    return offset;
}
// Both drawing and catching bind the same inventory object to the existing
// consumable gesture handlers. No ownership reject or pickup event is needed.
inline bool grabQuickItem(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,int side,int slot) {
    auto& h=worldGrips()[side];
    if(slot<0 || slot>=4 || h.id!=u16(-1) || h.pending!=u16(-1) || occupiedHands()[side] ||
        extraHand(side) || useHands()[side].empty || emptyConsumableHands()[side].held ||
        emptyAi2Hands()[side].held || inventoryExtraction().item!=u16(-1)) return false;
    auto& q=quickProxies()[slot];
    auto* item=q.busy()?quickOwned(actor,q):beltItem(actor,BeltQuick0+slot);
    if(!item || item->object().H_Parent()!=&actor || !item->object().Visual() ||
        item->IsQuestItem() || !item->CanTake() || classifyConsumable(item)==ConsumableKind::None) return false;
    Fmatrix aim; Fvector wrist;
    if(!hand(controls,side,camera,aim,wrist) || !q.grab()) return false;
    q.physics.reset();
    q.id=item->object().ID();
    q.customVisual=false;
    const auto& box=item->object().Visual()->getVisData().box;
    Fvector local,anchor; box.getcenter(local); anchor.set(0,0,0);
    const auto& palm=palmSockets()[side];
    if(palm.valid) {
        anchor=palm.aimOffset;
        anchor.mad(palm.normal,_min(.06f,(box.vMax.x-box.vMin.x)*.5f+.012f));
    }
    h.offset.identity(); h.offset.c.sub(anchor,local);
    aim.c=wrist;
    q.heldTransform.mul_43(aim,h.offset);
    q.pose=q.heldTransform; q.heldTransform.transform_tiny(q.pose.c,local);
    h.id=q.id; h.armed=false; h.triggerArmed=controls.hands[side].trigger<.25f;
    h.motion.reset(); h.pulling=false;
    occupiedHands()[side]=claimedHands()[side]=true;
    heldObjectRadius()[side]=item->object().Radius();
    resetSupportGrip(); pulse(side,.25f,25);
    Msg("* CoPVR: quick grip slot=%d hand=%d id=%u",slot,side,q.id);
    return true;
}

inline void tossQuickItem(CActor& actor,CInventoryItem& item,int side,QuickProxy& q,bool atPouch,bool inStowZone) {
    const auto& motion=worldGrips()[side].motion;
    Fvector linear=motion.throwLinear(),spin=motion.angular;
    const float speed=linear.magnitude();
    if(speed>5.f) linear.mul(5.f/speed);
    q.releaseAt(atPouch,inStowZone,speed,copvr::autoReturnEnabled());
    if(q.phase==QuickProxy::Flight) {
        NativeDiscardedDescriptor desc;
        desc.mass=.18f;
        auto& box=desc.shapes.emplace_back();
        item.object().Visual()->getVisData().box.getradius(box.half);
        for(int i=0;i<3;++i) box.half[i]=std::clamp(box.half[i],.015f,.14f);
        q.physics=createNativeDiscardedPhysics(desc,q.pose,linear,spin,actor.ID());
        q.fallback.velocity={linear.x,linear.y,linear.z};
        q.previous=q.pose.c;
    }
    releaseWorldItem(side,false);
}

inline void updateQuickReturns(CActor& actor,bool allowed) {
    for(auto& q:quickProxies()) {
        if(!q.busy() || q.phase==QuickProxy::Held) continue;
        auto* item=quickOwned(actor,q);
        if(!allowed || !item) { q={}; continue; }
        if(q.phase==QuickProxy::Dropping) {
            if(!ownedReleaseFor(q.id)) q={};
            continue;
        }
        if(q.phase==QuickProxy::Flight) {
            q.previous=q.pose.c;
            if(!sampleNativeDiscardedPhysics(q.physics,q.pose)) {
                const auto d=q.fallback.fall(_min(.05f,Device.fTimeDelta));
                q.pose.c.x+=d.x; q.pose.c.y+=d.y; q.pose.c.z+=d.z;
            }
        }
        q.tick(Device.dwTimeDelta);
        if(q.phase==QuickProxy::Dropping && !finishItemFlight(actor,*item,q.pose,q.physics))
            q.phase=QuickProxy::Returning;
        if(q.phase!=QuickProxy::Flight) q.physics.reset();
        if(!q.busy()) q={};
    }
}

inline bool catchQuickItem(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,int side,const Fvector& palm) {
    float best=.115f;
    int slot=-1;
    for(int i=0;i<4;++i) {
        const auto& q=quickProxies()[i];
        if(q.phase!=QuickProxy::Flight) continue;
        Fvector path,delta,closest;
        path.sub(q.pose.c,q.previous); delta.sub(palm,q.previous);
        const float len2=path.square_magnitude();
        const float t=len2>1.e-8f && len2<.09f?std::clamp(delta.dotproduct(path)/len2,0.f,1.f):1.f;
        closest.mad(q.previous,path,t);
        const float distance=closest.distance_to(palm);
        if(distance<best) { best=distance; slot=i; }
    }
    return slot>=0 && grabQuickItem(actor,controls,camera,side,slot);
}

inline void updateWorldItems(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,bool allowed,bool weaponActive,bool secondaryActive,bool interrupted) {
    interactionZones()[0]=interactionZones()[1]=InteractionZones{};
    const u16 prevHoverId[2]={remoteLootHovers()[0].valid?remoteLootHovers()[0].id:u16(-1),
                              remoteLootHovers()[1].valid?remoteLootHovers()[1].id:u16(-1)};
    remoteLootHovers()[0]=remoteLootHovers()[1]=RemoteLootHover{};
    updateReleasedCollisions(worldGrips()[0].id,worldGrips()[1].id);
    updateEmptyAndDiscardedAi2(actor,controls,camera,allowed);
    updateEmptyConsumables(actor,controls,camera,allowed);
    useExtras(actor,controls,camera,allowed);
    updateQuickReturns(actor,allowed);
    collectNativeDiscardedPhysics();
    auto held=worldGrips();
    for(int releaseIndex=0;releaseIndex<2;++releaseIndex) {
    auto& release=ownedReleases()[releaseIndex];
    if(release.item!=u16(-1)) {
        auto item=worldItem(release.item);
        if(release.actor!=actor.ID()||Device.dwTimeGlobal>release.until) release=OwnedRelease{};
        else if(item&&item->object().PPhysicsShell()&&item->object().PPhysicsShell()->isActive()) {
            guardReleasedCollision(actor,*item);
            auto& object=item->object(); auto shell=object.PPhysicsShell();
            shell->SetGlTransformDynamic(release.pose); object.XFORM()=release.pose; object.spatial_move(); shell->Enable();
            Fvector zero; zero.set(0,0,0);
            shell->set_LinearVel(allowed?release.linear:zero); shell->set_AngularVel(allowed?release.angular:zero);
            Msg("* CoPVR: inventory item released id=%u",object.ID()); release=OwnedRelease{};
        }
    }
    }
    auto& extraction=inventoryExtraction();
    if(extraction.item!=u16(-1)) {
        auto item=smart_cast<CInventoryItem*>(Level().Objects.net_Find(extraction.item));
        const int side=extraction.side;
        Fmatrix pose; Fvector grip;
        if(extraction.actor!=actor.ID()||Device.dwTimeGlobal>extraction.until||!item||item->object().getDestroy())
            extraction=InventoryExtraction{};
        else if(allowed&&hand(controls,side,camera,pose,grip)) {
            const bool free=!(weaponActive&&side==primaryHand())&&!(secondaryActive&&side==secondaryHand());
            if(controls.hands[side].squeeze<.25f) extraction=InventoryExtraction{};
            else if(free&&!item->object().H_Parent()&&item->object().PPhysicsShell()&&item->object().PPhysicsShell()->isActive()) {
                auto& object=item->object();
                Fmatrix inverse; inverse.invert(object.XFORM()); Fvector center,localCenter;
                object.Center(center); inverse.transform_tiny(localCenter,center);
                held[side].offset.identity();
                Fvector anchor; anchor.set(0,0,0);
                const auto& palm=palmSockets()[side]; if(palm.valid) anchor=palm.aimOffset;
                const auto& box=object.Visual()->getVisData().box;
                if(smart_cast<CWeapon*>(item)) {
                    localCenter.set((box.vMin.x+box.vMax.x)*.5f,
                        box.vMin.y+(box.vMax.y-box.vMin.y)*.25f,
                        box.vMin.z+(box.vMax.z-box.vMin.z)*.28f);
                    if(pSettings->line_exist(object.cNameSect(),"copvr_world_grip"))
                        localCenter=pSettings->r_fvector3(object.cNameSect(),"copvr_world_grip");
                }
                else if(palm.valid) anchor.mad(palm.normal,(box.vMax.x-box.vMin.x)*.5f+.012f);
                held[side].offset.c.sub(anchor,localCenter);
                held[side].id=object.ID(); held[side].armed=false;
                held[side].triggerArmed=controls.hands[side].trigger<.25f;
                held[side].motion.reset(); occupiedHands()[side]=true;
                heldObjectRadius()[side]=object.Radius();
                guardReleasedCollision(actor,*item);
                object.PPhysicsShell()->DisableCollision(); object.PPhysicsShell()->Disable(); extraction=InventoryExtraction{};
                pulse(side,.25f,25); Msg("* CoPVR: inventory extraction attached hand=%d id=%u",side,object.ID());
                if(auto grenade=smart_cast<CGrenade*>(item)) if(grenade->Useful()) storeWorldItem(actor,side,WorldIntent::EquipGrenade);
            }
        }
    }
    for(int side=0;side<2;++side) if(held[side].pending!=u16(-1)) {
        claimedHands()[side]=true;
        auto item=smart_cast<CInventoryItem*>(Level().Objects.net_Find(held[side].pending));
        if(auto* q=quickProxy(held[side].pending)) {
            if(!quickOwned(actor,*q)) item=nullptr;
            *q={};
        }
        if(!allowed||Device.dwTimeGlobal>held[side].pendingUntil||!item||item->object().getDestroy()) {
            if(item&&!item->object().getDestroy()&&!item->object().H_Parent()) {
                item->object().setVisible(TRUE);
                if(auto shell=item->object().PPhysicsShell()) { shell->EnableCollision(); shell->Enable(); }
            }
            if(useHands()[side].pending){useHands()[side]=UseHand{};occupiedHands()[side]=extraHand(side);}
            held[side].pending=u16(-1); held[side].pendingEmpty=copvr::ConsumableProp::None;
            heldConsumableVisuals()[side].active=false; continue;
        }
        if(held[side].intent==WorldIntent::RemoteEquip) {
            const auto& input=controls.hands[side];
            const bool busy=(secondaryActive && side==secondaryHand()) || occupiedHands()[side] ||
                bodyEquipmentState().pendingSlot!=NO_ACTIVE_SLOT || actor.inventory().IsSlotBlocked(item);
            const auto action=copvr::pickupAction(item->object().H_Parent()==&actor,
                controls.active && input.valid,input.squeeze,busy);
            if(action==copvr::PickupAction::Wait) continue;
            if(action==copvr::PickupAction::Equip && !equipWorldWeapon(actor,*item,side))
                Msg("! CoPVR: remote draw unavailable, kept in inventory id=%u",item->object().ID());
            held[side].pending=u16(-1);
            continue;
        }
        if(item->object().H_Parent()==&actor) {
            // Native Eat performs condition effects, remaining portions, scripts and removal.
            if(held[side].intent==WorldIntent::Consume) {
                auto food=smart_cast<CEatableItem*>(item);
                const u8 uses=food?food->GetRemainingUses():0;
                const auto kind=held[side].pendingEmpty;
                const bool stagedDrink=copvr::isVrDrink(kind)&&drinkBank().ready(kind);
                auto& used=useHands()[side];
                const bool validUse=used.pending && used.id==held[side].pending && used.kind==useKind(item->object().cNameSect().c_str());
                const bool overrideAudio=validUse&&((used.kind>=Coagulant&&packSound(PackCue::Swallow,false))||
                    (used.kind==Hercules&&drinkBank().ready(copvr::ConsumableProp::Energy)));
                bool eaten=false;
                {
                    const shared_str section=item->object().cNameSect();
                    copvr::DrinkUseScope scoped((stagedDrink||overrideAudio)?section.c_str():nullptr);
                    eaten=actor.inventory().Eat(item);
                }
                const bool applied=eaten||(food&&food->GetRemainingUses()<uses);
                if(used.pending){
                    Msg("* CoPVR: custom use kind=%d count=%u applied=%d",int(used.kind),used.count,int(applied));
                    if(validUse && applied && used.kind>=Hercules){
                        if(used.kind>=Coagulant&&overrideAudio)packSound(PackCue::Swallow);
                        used.empty=true;used.pending=false;used.frame=Device.dwFrame;used.id=u16(-1);
                    }else{used=UseHand{};occupiedHands()[side]=extraHand(side);}
                }
                if(kind!=copvr::ConsumableProp::None && applied) {
                    if(stagedDrink && kind==copvr::ConsumableProp::Bottle)
                        drinkBank().play(copvr::DrinkClip::Exhale);
                    attachEmptyConsumable(side,kind,held[side].pendingEmptyPose,held[side].pendingEmptyLocal);
                }
                held[side].pendingEmpty=copvr::ConsumableProp::None;
            }
            else if(held[side].intent==WorldIntent::EquipGrenade&&controls.hands[side].valid&&controls.hands[side].squeeze>=.25f&&
                !(secondaryActive&&side==secondaryHand())) equipInventoryGrenade(actor,*item,side);
            else if(held[side].intent==WorldIntent::Equip&&controls.hands[side].valid&&controls.hands[side].squeeze>=.25f&&
                !(secondaryActive&&side==secondaryHand())) {
                if(!equipWorldWeapon(actor,*item,side)) Msg("! CoPVR: world equip unavailable, item kept in inventory id=%u",item->object().ID());
            }
            held[side].pending=u16(-1);
        } else if(held[side].pendingEmpty!=copvr::ConsumableProp::None) {
            // Keep the proxy locked to the live hand while pickup/Eat is acknowledged.
            auto& vis=heldConsumableVisuals()[side]; vis.active=true; vis.activeFrame=Device.dwFrame;
        }
    }
    // Transfer the existing object; never create a second inventory/world copy.
    for(int owner=0;owner<2;++owner) {
        const int other=1-owner;
        if(useHands()[owner].kind>=Hercules||useHands()[other].empty)continue;
        if(!allowed||held[owner].id==u16(-1)||held[owner].ai2Mode||held[owner].syretteActive||held[owner].wrapActive||held[other].id!=u16(-1)||held[owner].pending!=u16(-1)||held[other].pending!=u16(-1)||!held[other].armed||
            emptyAi2Hands()[other].held||emptyConsumableHands()[other].held||controls.hands[other].squeeze<.7f||(weaponActive&&other==primaryHand())||(secondaryActive&&other==secondaryHand())) continue;
        Fmatrix a,b; Fvector p,q;
        auto item=heldItem(actor,held[owner].id);
        if(!item||!hand(controls,owner,camera,a,p)||!hand(controls,other,camera,b,q)) continue;
        if(worldWeaponHandle(*item,trackedPalm(b,q,other))&&storeWorldItem(actor,owner,WorldIntent::Equip)) {
            held[other].pending=held[owner].pending; held[other].pendingUntil=held[owner].pendingUntil; held[other].intent=WorldIntent::Equip;
            claimedHands()[other]=true;
            held[owner].pending=u16(-1); held[other].armed=false; continue;
        }
        if(consumableManipulationNear(owner,trackedPalm(b,q,other))) continue;
        if(p.distance_to(q)>.09f) continue;
        b.c=q; Fmatrix inverse; inverse.invert(b);
        const auto* proxy=quickProxy(held[owner].id);
        held[other].offset.mul_43(inverse,proxy?proxy->heldTransform:item->object().XFORM());
        held[other].id=held[owner].id; held[other].motion.reset(); held[other].armed=false;
        held[other].triggerArmed=controls.hands[other].trigger<.25f;
        useHands()[other]=useHands()[owner];useHands()[owner]=UseHand{};
        held[other].bandageActive=held[owner].bandageActive;
        held[other].consumableMode=held[owner].consumableMode;
        held[other].drinkTiming=held[owner].drinkTiming; held[owner].drinkTiming={};
        held[other].consumableLidDeg=held[owner].consumableLidDeg;
        held[other].consumableOtherGrabbed=false;held[other].capTwist.release(); // New opening hand needs a fresh angular baseline.
        held[owner].consumableMode=false; held[owner].consumableOtherGrabbed=false;
        held[owner].capTwist.release(); heldConsumableVisuals()[owner].active=false;
        held[owner].bandageActive=false;
        heldBandageVisuals()[owner].active=false;
        held[owner].id=u16(-1); held[owner].armed=false;
        occupiedHands()[owner]=false; occupiedHands()[other]=true; pulse(other,.2f,20);
        heldObjectRadius()[other]=heldObjectRadius()[owner]; heldObjectRadius()[owner]=0.f;
    }
    for(int side=0;side<2;++side) {
        if(useHands()[side].empty||held[side].pending!=u16(-1)||emptyConsumableHands()[side].held)continue;
        if(held[side].id==u16(-1)&&useOtherBusy(side)){held[side].armed=false;continue;}
        Fmatrix pose; Fvector grip;
        const bool reserved=(weaponActive&&side==primaryHand())||(secondaryActive&&side==secondaryHand())||beltHandBusy(side)||extraHand(side);
        const bool tracked=allowed&&!reserved&&hand(controls,side,camera,pose,grip);
        if(!tracked) {
            if(!reserved && (allowed||interrupted) && held[side].id!=u16(-1) &&
                held[side].trackingGap.retain(Device.dwTimeContinual)) {
                held[side].motion.reset();
                held[side].ai2WristMotion.reset();
                continue;
            }
            releaseWorldItem(side,false);
            continue;
        }
        held[side].trackingGap.clear();
        // Preserve the OpenXR aim-ray origin before moving the held pose to the grip.
        const Fvector aimOrigin=pose.c;
        pose.c=grip;
        const auto& input=controls.hands[side];
        if(input.squeeze<.25f) held[side].armed=true;
        if(input.trigger<.25f) held[side].triggerArmed=true;
        auto item=heldItem(actor,held[side].id);
        if(held[side].id!=u16(-1)&&!item) releaseWorldItem(side,false);
        if(item) {
            auto* quick=quickProxy(held[side].id);
            auto shell=quick?nullptr:item->object().PPhysicsShell();
            if(!quick) {
                guardReleasedCollision(actor,*item);
                if(!shell||!shell->isActive()) { releaseWorldItem(side,false); continue; }
            }
            if(auto food=smart_cast<CEatableItem*>(item)) {
                const auto kind=food->VRConsumable().kind;const auto fit=copvr::consumableGripFit(kind);
                if(fit.active&&consumableAssetsReady(kind)) {
                    // Item placement and the opposed 3D finger pose share one
                    // fit, measured on the native skinned glove in both hands.
                    // Apply it to the whole frame: mesh, knife/mouth zones and empty prop.
                    auto& offset=held[side].offset;offset.rotateY(copvr::consumableGripYaw(kind,fit.yawRadians,side));
                    const auto& palm=palmSockets()[side];
                    if(palm.valid) { offset.c=palm.aimOffset;offset.c.mad(palm.normal,fit.normalDistance); }
                    else offset.c.x=side==0?fit.normalDistance:-fit.normalDistance;
                    offset.c.z+=fit.forward;offset.c.y-=fit.height;
                }
            }
            Fmatrix target; target.mul_43(pose,held[side].offset);
            Fmatrix transform=target;
            if(held[side].pulling) {
                held[side].pullT=_min(1.f,held[side].pullT+Device.fTimeDelta/_max(.05f,held[side].pullDuration));
                const float u=held[side].pullT;
                const float s=_max(0.f,_min(1.f,1.f-(1.f-u)*(1.f-u)*(1.f-u)));
                Fquaternion qStart,qEnd,qCur;
                qStart.set(held[side].pullStartXform);
                qEnd.set(target);
                qCur.slerp(qStart,qEnd,s);
                transform.rotation(qCur);
                transform.c.lerp(held[side].pullStartXform.c,target.c,s);
                transform.c.y+=sinf(u*PI)*held[side].pullArc;
                Fvector curCenter=transform.c;
                remoteLootHovers()[side]={item->object().ID(),grip,curCenter,item->object().Radius(),true,true};
                if(held[side].pullT>=1.f) {
                    held[side].pulling=false;
                    held[side].motion.reset();
                    pulse(side,.35f,35);
                    if(auto* weapon=smart_cast<CWeapon*>(item)) {
                        const auto slot=weapon->BaseSlot();
                        if(copvr::drawAfterPull(slot==INV_SLOT_2 || slot==INV_SLOT_3,
                            item->IsQuestItem(),actor.inventory().IsSlotBlocked(item),input.squeeze) &&
                            storeWorldItem(actor,side,WorldIntent::RemoteEquip)) continue;
                    }
                    if(auto grenade=smart_cast<CGrenade*>(item)) if(grenade->Useful()) {
                        if(storeWorldItem(actor,side,WorldIntent::EquipGrenade)) continue;
                    }
                }
            } else {
                held[side].motion.update(unsmoothedHandPose(transform,camera,side),Device.fTimeDelta);
            }
            if(quick) {
                quick->heldTransform=transform;
            } else {
                shell->DisableCollision(); shell->Disable();
                shell->SetGlTransformDynamic(transform);
                item->object().XFORM()=transform; item->object().spatial_move();
            }
            if(!held[side].pulling) {
                auto food=smart_cast<CEatableItem*>(item);
                const ConsumableKind cKind=classifyConsumable(item);
                interactionZones()[side].stow=true;
                interactionZones()[side].use=false;
                bool physicalConsume=false;
                Fvector itemCenter;
                if(quick) {
                    item->object().Visual()->getVisData().box.getcenter(itemCenter);
                    transform.transform_tiny(itemCenter);
                    quick->pose=transform;
                    quick->pose.c=itemCenter;
                    quick->customVisual=false;
                } else item->object().Center(itemCenter);
                const Fvector handPalm=trackedPalm(pose,grip,side);

                const auto custom=food?useKind(item->object().cNameSect().c_str()):NoUse;
                if(custom!=NoUse&&useReady(custom)){
                    Fmatrix useBase=pose;useBase.c=handPalm;
                    physicalConsume=handleUse(actor,*item,side,custom,controls,camera,useBase,weaponActive,secondaryActive);
                } else if(cKind==ConsumableKind::Conserva||cKind==ConsumableKind::Bottle||cKind==ConsumableKind::Energy) {
                    physicalConsume=updateFastConsumable(actor,*item,*food,side,controls,camera,transform,weaponActive,secondaryActive);
                } else if(cKind==ConsumableKind::Mouth) {
                    // Food, drinks, and pills: bring physically to mouth (NO accidental trigger in mid-air!)
                    if(nearMouthZone(camera,itemCenter)||nearMouthZone(camera,handPalm)) {
                        if(held[side].mouthSince==0) {
                            held[side].mouthSince=Device.dwTimeGlobal;
                            pulse(side,.16f,18);
                        } else if(Device.dwTimeGlobal-held[side].mouthSince>=260) {
                            physicalConsume=true;
                            pulse(side,.45f,55);
                        }
                    } else {
                        held[side].mouthSince=0;
                    }
                } else if(cKind==ConsumableKind::Bandage) {
                    // Rock-solid 3D Forearm Bandage Wrapping (works one-handed even while shooting with the other hand!)
                    // Compact 0.48x palm-sized bandage roll + parallel-transported wrap + 1:1 sleeve-locked dressed gauze!
                    const int targetArm=1-side;
                    const u32 now=Device.dwTimeGlobal;
                    held[side].bodyContactSince=0;
                    if(!held[side].bandageActive) {
                        held[side].bandageActive=true;
                        item->object().setVisible(FALSE);
                    }
                    heldObjectRadius()[side]=0.042f;
                    Fmatrix bHandBase=pose; bHandBase.c=handPalm;
                    const Fmatrix bandageLocal=bandageHandLocalPose(side);
                    Fmatrix bandageWorld; bandageWorld.mul_43(bHandBase, bandageLocal);

                    Fvector elbowW,wristW,refUpW;
                    bool keepWrap=false;
                    if(getTargetForearmSegment(controls,camera,targetArm,elbowW,wristW,refUpW)) {
                        Fvector seg; seg.sub(wristW,elbowW);
                        const float segLen=seg.magnitude();
                        if(segLen>0.08f) {
                            Fvector fDir=seg; fDir.div(segLen);
                            Fvector rollPos=bandageWorld.c;
                            Fvector toBand; toBand.sub(rollPos, elbowW);
                            const float rawProj=toBand.dotproduct(fDir);
                            const float minAxial=held[side].wrapActive ? -0.05f : 0.02f;
                            const float maxAxial=held[side].wrapActive ? (segLen + 0.05f) : (segLen - 0.02f);
                            const bool inAxial=(rawProj>=minAxial && rawProj<=maxAxial);
                            // Keep wrap cleanly clear of Casio watch (left wrist) and 3D PDA (right forearm)!
                            const float maxT=(targetArm==1) ? 0.30f : 0.56f;
                            const float minT=(targetArm==1) ? 0.16f : 0.26f;
                            const float clampedT=_max(minT, _min(maxT, rawProj / segLen));

                            // TRUE perpendicular vector to the forearm axis (zero axial contamination!)
                            Fvector perp; perp.mad(toBand, fDir, -rawProj);
                            const float perpDist=perp.magnitude();

                            if(!held[side].wrapActive) {
                                // Engage cleanly when bringing bandage roll next to the forearm sleeve (3.0cm..14.5cm)
                                if(inAxial && perpDist>=0.030f && perpDist<=0.145f) {
                                    Fvector u=perp; u.div(perpDist);
                                    held[side].wrapActive=true;
                                    held[side].wrapRefU=u;
                                    held[side].wrapLastFDir=fDir;
                                    held[side].wrapLastAng=0.f;
                                    held[side].wrapSignedRad=0.f;
                                    held[side].wrapLastQuarter=0;
                                    held[side].wrapAnchorT=clampedT;
                                    held[side].wrapStartedAt=now;
                                    held[side].wrapLostSince=0;
                                    pulse(side,.22f,20);
                                    pulse(targetArm,.16f,16);
                                    keepWrap=true;
                                }
                            } else {
                                // Parallel-transport wrapRefU onto the current forearm plane (100% immune to wrist roll!)
                                Fvector u=held[side].wrapRefU;
                                u.mad(fDir, -u.dotproduct(fDir));
                                if(u.square_magnitude()>1e-4f) u.normalize();
                                else {
                                    u.set(0.f,1.f,0.f); u.mad(fDir, -u.dotproduct(fDir));
                                    if(u.square_magnitude()<1e-4f) { u.set(1.f,0.f,0.f); u.mad(fDir, -u.dotproduct(fDir)); }
                                    u.normalize_safe();
                                }
                                held[side].wrapRefU=u;
                                held[side].wrapLastFDir=fDir;
                                Fvector vAxis; vAxis.crossproduct(fDir, u); vAxis.normalize_safe();

                                if(inAxial && perpDist<=0.24f) {
                                    held[side].wrapLostSince=0;
                                    keepWrap=true;
                                    // Integrate angle ONLY outside the 2.8cm centerline singularity + clamp single-frame spikes!
                                    if(perpDist>=0.028f) {
                                        const float ang=atan2f(perp.dotproduct(vAxis), perp.dotproduct(u));
                                        float delta=wrapAnglePi(ang - held[side].wrapLastAng);
                                        if(fabsf(delta)<=1.25f) {
                                            const float maxStep=_min(0.45f, _max(0.08f, Device.fTimeDelta * 14.f));
                                            delta=_max(-maxStep, _min(maxStep, delta));
                                            held[side].wrapSignedRad+=delta;
                                        }
                                        held[side].wrapLastAng=ang;
                                        const float absRad=fabsf(held[side].wrapSignedRad);
                                        const int quarter=int(absRad/PI_DIV_2);
                                        if(quarter>held[side].wrapLastQuarter) {
                                            held[side].wrapLastQuarter=quarter;
                                            pulse(side,.20f,16);
                                            pulse(targetArm,.14f,12);
                                        }
                                    }
                                } else {
                                    // 450ms dropout grace timer so brief arm slips never wipe your wrap progress!
                                    if(held[side].wrapLostSince==0) held[side].wrapLostSince=now;
                                    keepWrap=(now - held[side].wrapLostSince) < 450;
                                }
                            }

                            if(keepWrap && held[side].wrapActive) {
                                constexpr float kTargetRad=1.50f*PI_MUL_2; // 1.5 full spiral turns around forearm!
                                const float prog=_max(0.f, _min(1.f, fabsf(held[side].wrapSignedRad)/kTargetRad));
                                auto& bw=bandageWrapVisual();
                                bw.wrapping=true;
                                bw.targetArm=targetArm;
                                bw.signedTurns=held[side].wrapSignedRad/PI_MUL_2;
                                bw.progress=prog;
                                bw.anchorT=held[side].wrapAnchorT;
                                bw.handWorld=rollPos;
                                bw.refAxisWorld=held[side].wrapRefU;
                                bw.fallbackElbow=elbowW;
                                bw.fallbackWrist=wristW;
                                const bool playerBleeding=(actor.conditions().BleedingSpeed()>0.0001f);
                                bw.wrappingBloody=playerBleeding;
                                bw.activeFrame=Device.dwFrame;

                                // Require BOTH 1.5 full turns AND >= 450ms elapsed (impossible to false-consume!)
                                if(prog>=1.f && (now - held[side].wrapStartedAt)>=450) {
                                    physicalConsume=true;
                                    bw.wrapping=false;
                                    bw.dressedUntil[targetArm]=now+24000;
                                    bw.dressedBloody[targetArm]=playerBleeding;
                                    bw.dressedRefU[targetArm]=held[side].wrapRefU;
                                    bw.dressedAnchorT[targetArm]=held[side].wrapAnchorT;
                                    // Record angular phase relative to live forearm dorsal normal so dressed wrap rotates 1:1 with sleeve!
                                    Fvector dRef{}; bool gotD=false;
                                    const auto& fb=fullBodyWristSync();
                                    if(fb.valid[targetArm] && fb.hasDorsal[targetArm] && (Device.dwFrame - fb.frame[targetArm])<=2) {
                                        dRef=fb.forearmDorsalWorld[targetArm];
                                        dRef.mad(fDir, -dRef.dotproduct(fDir));
                                        if(dRef.square_magnitude()>0.04f) { dRef.normalize(); gotD=true; }
                                    }
                                    if(!gotD) {
                                        dRef=refUpW; dRef.mad(fDir, -dRef.dotproduct(fDir));
                                        if(dRef.square_magnitude()>0.04f) { dRef.normalize(); gotD=true; }
                                    }
                                    if(gotD) {
                                        Fvector dV; dV.crossproduct(fDir, dRef); dV.normalize_safe();
                                        bw.dressedPhaseRad[targetArm]=atan2f(held[side].wrapRefU.dotproduct(dV), held[side].wrapRefU.dotproduct(dRef));
                                    } else {
                                        bw.dressedPhaseRad[targetArm]=0.f;
                                    }
                                    pulse(side,.48f,48);
                                    pulse(targetArm,.36f,38);
                                }
                            }
                        }
                    }
                    if(!keepWrap && held[side].wrapActive) {
                        held[side].wrapActive=false;
                        held[side].wrapSignedRad=0.f;
                        held[side].wrapLastQuarter=0;
                        held[side].wrapLostSince=0;
                    }
                    auto& bVis=heldBandageVisuals()[side];
                    bVis.active=!physicalConsume;
                    bVis.itemId=held[side].id;
                    bVis.worldPose=bandageWorld;
                    bVis.localInHand=bandageLocal;
                    bVis.activeFrame=Device.dwFrame;
                } else if(cKind==ConsumableKind::Injector||cKind==ConsumableKind::Medkit) {
                    const SyretteVariant sv = classifySyretteSection(item->object().cNameSect().c_str());
                    if(sv != SyretteVariant::None && isAi2MedkitVariant(sv) && !held[side].syretteActive) {
                        // Authentic Flip-Open Soviet AI-2 Medkit Case!
                        //   1) Hold closed AI-2 case in palm -> sharp wrist-flick flips the hinged lid open!
                        //   2) Reach into the open case with your OTHER hand + Grip -> physically pull the soft syrette out!
                        const u32 now = Device.dwTimeGlobal;
                        const float dt = _min(0.05f, Device.fTimeDelta);
                        if(!held[side].ai2Mode) {
                            held[side].ai2Mode = true;
                            held[side].ai2Open = false;
                            held[side].ai2LidDeg = 0.f;
                            held[side].ai2LidVel = 0.f;
                            held[side].ai2GrabbedAt = now;
                            held[side].ai2OtherHover = false;
                            held[side].ai2FlickFrames = 0;
                            held[side].ai2WristMotion.reset();
                            item->object().setVisible(FALSE);
                        }
                        heldObjectRadius()[side] = 0.165f; // Gently cupped open palm cradling AI-2 case!
                        Fmatrix handBase = pose;
                        handBase.c = handPalm;
                        const Fmatrix localInHand = ai2HandLocalPose(side);
                        Fmatrix ai2World; ai2World.mul_43(handBase, localInHand);

                        // Playspace-local directional wrist-flick detector (ZERO locomotion/turn/inspection false triggers!)
                        Fmatrix invCam, localAim;
                        invCam.invert(camera);
                        localAim.mul_43(invCam, handBase);
                        if(dt >= 0.004f && dt <= 0.08f) {
                            held[side].ai2WristMotion.update(localAim, dt);
                        }
                        if(!held[side].ai2Open && now > held[side].ai2GrabbedAt + 420 && held[side].ai2WristMotion.valid) {
                            const auto& wm = held[side].ai2WristMotion;
                            // localAim.j = AI-2 hinge axis (wrist snap); localAim.k = forearm roll (palm inspection -> ignored!)
                            const float hingeAngSpd = fabsf(wm.angular.dotproduct(localAim.j));
                            const float palmLinSpd  = fabsf(wm.linear.dotproduct(localAim.i));
                            const float totalAngSpd = wm.angular.magnitude();
                            const float totalLinSpd = wm.linear.magnitude();
                            const bool sharpFlick =
                                (hingeAngSpd > 6.8f) ||
                                (palmLinSpd  > 2.15f && hingeAngSpd > 3.2f) ||
                                (totalAngSpd > 10.5f) ||
                                (totalLinSpd > 2.80f);
                            if(sharpFlick) {
                                if(++held[side].ai2FlickFrames >= 2) {
                                    held[side].ai2Open = true;
                                    held[side].ai2LidVel = 920.f;
                                    held[side].ai2FlickFrames = 0;
                                    pulse(side, .48f, 36);
                                    playSyretteSfx(true, &actor, ai2World.c);
                                    Msg("* CoPVR: AI-2 medkit flicked open hand=%d hingeAng=%.2f palmLin=%.2f ang=%.2f lin=%.2f",
                                        side, hingeAngSpd, palmLinSpd, totalAngSpd, totalLinSpd);
                                }
                            } else {
                                held[side].ai2FlickFrames = 0;
                            }
                        }

                        // Spring-damper hinge animation (0 deg closed -> 122 deg open with realistic plastic bounce!)
                        const float targetDeg = held[side].ai2Open ? 122.f : 0.f;
                        const float acc = (targetDeg - held[side].ai2LidDeg) * 145.f - held[side].ai2LidVel * 14.f;
                        held[side].ai2LidVel += acc * dt;
                        held[side].ai2LidDeg = _max(0.f, _min(132.f, held[side].ai2LidDeg + held[side].ai2LidVel * dt));

                        // Publish live AI-2 visual state (with syrette still nestled inside!)
                        auto& aVis = heldAi2Visuals()[side];
                        aVis.active = true;
                        aVis.variant = sv;
                        aVis.lidAngleDeg = held[side].ai2LidDeg;
                        aVis.hasSyrette = true;
                        aVis.worldPose = ai2World;
                        aVis.localInHand = localInHand;
                        aVis.activeFrame = Device.dwFrame;

                        // Once lid is open, allow the OTHER free hand to physically pull our soft syrette out of the case!
                        bool pulledOut = false;
                        if(held[side].ai2Open && held[side].ai2LidDeg > 60.f) {
                            const int other = 1 - side;
                            const bool otherFree = held[other].id == u16(-1) && held[other].pending == u16(-1) &&
                                !emptyAi2Hands()[other].held && !(weaponActive && other == primaryHand()) &&
                                !(secondaryActive && other == secondaryHand()) && !beltHandBusy(other) && !extraHand(other);
                            Fmatrix oPose; Fvector oGrip;
                            if(otherFree && hand(controls, other, camera, oPose, oGrip)) {
                                const Fvector oPalm = trackedPalm(oPose, oGrip, other);
                                Fmatrix syrInCase; syrInCase.mul_43(ai2World, syretteInAi2Local());
                                Fvector syrCenter = syrInCase.c;
                                syrCenter.mad(syrInCase.k, 0.021f);
                                const bool hovering = oPalm.distance_to(syrCenter) < 0.115f || oPalm.distance_to(ai2World.c) < 0.105f;
                                if(hovering && !held[side].ai2OtherHover) {
                                    pulse(other, .14f, 14);
                                }
                                held[side].ai2OtherHover = hovering;
                                if(hovering && held[other].armed && controls.hands[other].squeeze >= .70f) {
                                    // Transfer underlying medkit item seamlessly to OTHER hand as an active soft syrette!
                                    const u16 medId = held[side].id;
                                    const float curLid = held[side].ai2LidDeg;
                                    // Put empty open AI-2 case into current hand (can be dropped/tossed right away!)
                                    auto& emp = emptyAi2Hands()[side];
                                    emp.held = true;
                                    emp.variant = sv;
                                    emp.lidDeg = curLid;
                                    emp.pose = ai2World;
                                    emp.motion.reset();
                                    aVis.hasSyrette = false;

                                    // Clear WorldGrip on case hand (keep occupiedHands via emptyAi2Hands)
                                    held[side].id = u16(-1);
                                    held[side].ai2Mode = false; held[side].ai2Open = false;
                                    held[side].ai2LidDeg = 0.f; held[side].ai2LidVel = 0.f;
                                    held[side].ai2OtherHover = false;
                                    held[side].motion.reset();

                                    // Attach soft syrette to OTHER hand!
                                    auto& dst = held[other];
                                    dst.id = medId;
                                    dst.armed = false;
                                    dst.triggerArmed = controls.hands[other].trigger < .25f;
                                    dst.pulling = false;
                                    dst.ai2Mode = false;
                                    dst.syretteActive = true;
                                    dst.syretteUncapped = false;
                                    dst.syretteStabbed = false;
                                    dst.syretteInjecting = false;
                                    dst.syretteMouthSince = 0;
                                    dst.offset.identity();
                                    dst.motion.reset();
                                    occupiedHands()[other] = true;
                                    claimedHands()[other] = true;
                                    heldObjectRadius()[other] = 0.035f;

                                    // Publish immediate syrette visual on OTHER hand so there's zero 1-frame gap!
                                    oPose.c = oPalm;
                                    auto& sVis = heldSyretteVisuals()[other];
                                    sVis.active = true;
                                    sVis.variant = sv;
                                    sVis.uncapped = false;
                                    sVis.stabbed = false;
                                    sVis.squeeze = 0.f;
                                    sVis.localInHand = syretteHandLocalPose(other);
                                    sVis.worldPose.mul_43(oPose, sVis.localInHand);
                                    sVis.activeFrame = Device.dwFrame;

                                    pulse(other, .38f, 28);
                                    pulse(side, .24f, 20);
                                    playSyretteSfx(true, &actor, syrCenter);
                                    Msg("* CoPVR: pulled soft syrette from open AI-2 case (%d -> %d) id=%u", side, other, medId);
                                    pulledOut = true;
                                }
                            } else {
                                held[side].ai2OtherHover = false;
                            }
                        }
                        if(pulledOut) continue;
                    } else if(sv != SyretteVariant::None) {
                        // Authentic GUNSLINGER Soft Syrette (Promedol / Nefopam) 3-step VR injection:
                        //   1) Lift capped syrette to mouth -> bite cap off with teeth!
                        //   2) Stab steel needle physically into your other arm (forearm or bicep/shoulder)!
                        //   3) Press Y (or B if held in right hand) -> visibly squeeze soft tube flat & inject!
                        constexpr float kSyretteScale = 1.30f;
                        if(!held[side].syretteActive) {
                            held[side].syretteActive = true;
                            item->object().setVisible(FALSE);
                        }
                        heldObjectRadius()[side] = 0.035f; // Tight curled fist around soft syrette!
                        Fmatrix handBase = pose;
                        handBase.c = handPalm;
                        const Fmatrix localInHand = syretteHandLocalPose(side);
                        Fmatrix syretteWorld; syretteWorld.mul_43(handBase, localInHand);

                        Fvector capTipWorld = syretteWorld.c;
                        capTipWorld.mad(syretteWorld.k, 0.063f * kSyretteScale);
                        Fvector needleTipWorld = syretteWorld.c;
                        needleTipWorld.mad(syretteWorld.k, 0.057f * kSyretteScale);

                        const int targetArm = 1 - side;
                        Fvector armClosest{}; float armDist = 1e9f;
                        const bool hasArm = closestPointOnTargetArm(controls, camera, targetArm, needleTipWorld, armClosest, armDist);

                        auto& vis = heldSyretteVisuals()[side];
                        const u32 now = Device.dwTimeGlobal;

                        float stabPullback = 0.f;
                        if(!held[side].syretteUncapped) {
                            // Step 1: Bite protective cap off at mouth!
                            if(nearMouthZone(camera, capTipWorld, 0.155f) || nearMouthZone(camera, syretteWorld.c, 0.145f)) {
                                if(held[side].syretteMouthSince == 0) {
                                    held[side].syretteMouthSince = now;
                                    pulse(side, .22f, 18);
                                } else if(now - held[side].syretteMouthSince >= 110) {
                                    held[side].syretteUncapped = true;
                                    held[side].syretteMouthSince = 0;
                                    pulse(side, .55f, 38);
                                    playSyretteSfx(true, &actor, capTipWorld);
                                    // Launch detached colored cap pop-off animation!
                                    vis.capFlying = true;
                                    vis.capFlyStart = now;
                                    vis.capFlyStartPose = syretteWorld;
                                    vis.capFlyVel = syretteWorld.k;
                                    vis.capFlyVel.mul(0.32f);
                                    vis.capFlyVel.y -= 0.18f;
                                    Msg("* CoPVR: syrette cap bitten off hand=%d variant=%d", side, int(sv));
                                }
                            } else {
                                held[side].syretteMouthSince = 0;
                            }
                            // Tactile bump if player tries stabbing arm while cap is still ON
                            if(!held[side].syretteUncapped && hasArm && armDist < 0.068f && now >= held[side].syretteBumpCooldown) {
                                held[side].syretteBumpCooldown = now + 450;
                                pulse(side, .15f, 14);
                                pulse(targetArm, .10f, 10);
                            }
                        } else {
                            // Step 2: Stab ONLY the steel needle into the sleeve/arm (never detach from hand or bury collar!)
                            constexpr float kSleeveR = 0.049f;
                            const float stabThresh = held[side].syretteStabbed ? 0.115f : (kSleeveR + 0.014f);
                            if(held[side].syretteInjecting) {
                                held[side].syretteStabbed = true;
                            } else if(hasArm && armDist < stabThresh) {
                                if(!held[side].syretteStabbed) {
                                    held[side].syretteStabbed = true;
                                    pulse(side, .52f, 34);
                                    pulse(targetArm, .44f, 38);
                                    Msg("* CoPVR: syrette stabbed into arm=%d hand=%d", targetArm, side);
                                }
                            } else if(held[side].syretteStabbed) {
                                held[side].syretteStabbed = false;
                                pulse(side, .16f, 14);
                            }

                            // Soft depth stop: let ONLY ~1.8 cm of the steel needle enter past the sleeve surface,
                            // keeping the ribbed collar & soft bulb 100% OUTSIDE the sleeve and glued to your hand!
                            if(held[side].syretteStabbed && hasArm) {
                                constexpr float kMinTipDist = kSleeveR - 0.018f; // 1.8 cm needle penetration max!
                                if(armDist < kMinTipDist) {
                                    stabPullback = _min(0.036f, kMinTipDist - armDist);
                                    syretteWorld.c.mad(syretteWorld.k, -stabPullback);
                                }
                            }

                            // Step 3: Press Y (or B when held in right hand) to squeeze soft bulb & inject!
                            CopVrNavigation nav{};
                            const bool hasNav = navigation(nav);
                            const bool injectBtn = hasNav && (nav.buttons & (copvr::upperButton(copvr::offHand()) | copvr::upperButton(side)));
                            if(held[side].syretteStabbed && !held[side].syretteInjecting && injectBtn) {
                                held[side].syretteInjecting = true;
                                held[side].syretteInjectStart = now;
                                held[side].syretteLastRumble = now;
                                pulse(side, .36f, 26);
                                pulse(targetArm, .30f, 24);
                                playSyretteSfx(false, &actor, hasArm ? armClosest : needleTipWorld);
                                Msg("* CoPVR: syrette injection started hand=%d variant=%d", side, int(sv));
                            }
                        }

                        float squeezeVal = 0.f;
                        if(held[side].syretteInjecting) {
                            constexpr float kInjectMs = 420.f;
                            squeezeVal = _max(0.f, _min(1.f, float(now - held[side].syretteInjectStart) / kInjectMs));
                            if(now >= held[side].syretteLastRumble + 85) {
                                held[side].syretteLastRumble = now;
                                pulse(side, .24f, 18);
                                pulse(targetArm, .20f, 16);
                            }
                            if(squeezeVal >= 1.f) {
                                physicalConsume = true;
                                pulse(side, .60f, 55);
                                pulse(targetArm, .48f, 50);
                            }
                        }

                        vis.active = !physicalConsume;
                        vis.variant = sv;
                        vis.uncapped = held[side].syretteUncapped;
                        vis.stabbed = held[side].syretteStabbed;
                        vis.stabPullback = stabPullback;
                        vis.squeeze = squeezeVal;
                        vis.worldPose = syretteWorld;
                        vis.localInHand = localInHand;
                        vis.activeFrame = Device.dwFrame;
                    }
                }

                if(physicalConsume) {
                    held[side].triggerArmed=false;
                    held[side].mouthSince=0;
                    held[side].bodyContactSince=0;
                    held[side].wrapActive=false;
                    held[side].wrapSignedRad=0.f;
                    const auto consumable=heldConsumableVisuals()[side];
                    const auto emptyKind=held[side].consumableMode?food->VRConsumable().kind:copvr::ConsumableProp::None;
                    const UseHand savedUse=useHands()[side];
                    if(storeWorldItem(actor,side,WorldIntent::Consume)) {
                        if(savedUse.kind!=NoUse){
                            useHands()[side]=savedUse;useHands()[side].pending=true;occupiedHands()[side]=true;
                        }
                        if(emptyKind!=copvr::ConsumableProp::None) {
                            held[side].pendingEmpty=emptyKind;
                            held[side].pendingEmptyPose=consumable.worldPose;
                            held[side].pendingEmptyLocal=consumable.localInHand;
                            heldConsumableVisuals()[side]=consumable;
                        }
                        continue;
                    }
                }
                if(!food&&held[side].triggerArmed&&input.trigger>.75f) {
                    held[side].triggerArmed=false;
                    item->object().use(&actor); // native scripted activation, if supported
                    continue; // callback may remove or transfer the item
                }
                const auto releasePoint=trackedPalm(pose,grip,side);
                const bool inStowZone=inventoryStowZone(camera,releasePoint);
                bool atPouch=false;
                if(quick && !copvr::autoReturnEnabled() && (!inStowZone || input.squeeze<.25f)) {
                    // Waist pouches can lie below the generic chest zone.
                    const int index=BeltQuick0+int(quick-quickProxies());
                    Fmatrix body;
                    atPouch=bodyFrame(camera,body) &&
                        releasePoint.distance_to(beltWorldPos(index,body))<=beltGrabRadius(index);
                }
                const bool pocket=atPouch || inStowZone;
                if(pocket&&!held[side].stowHover) pulse(side,.18f,25);
                held[side].stowHover=pocket;
                if(quick) {
                    const auto& h=held[side];
                    quick->customVisual=h.ai2Mode || h.bandageActive || h.syretteActive ||
                        h.consumableMode || useHands()[side].kind!=NoUse;
                    if(h.ai2Mode) quick->pose=heldAi2Visuals()[side].worldPose;
                    else if(h.bandageActive) quick->pose=heldBandageVisuals()[side].worldPose;
                    else if(h.syretteActive) quick->pose=heldSyretteVisuals()[side].worldPose;
                    if(input.squeeze<.25f && !h.syretteInjecting)
                        tossQuickItem(actor,*item,side,*quick,atPouch,inStowZone);
                } else if(worldItem(held[side].id)&&input.squeeze<.25f&&!held[side].syretteInjecting) {
                    if(!pocket||!storeWorldItem(actor,side,WorldIntent::Stow)) releaseWorldItem(side,true);
                }
            } else if(input.squeeze<.25f) {
                releaseWorldItem(side,false);
            }
            continue;
        }
        const bool unavailable=(weaponActive&&side==primaryHand())||(secondaryActive&&side==secondaryHand())||
            (supportGrip().active()&&side==secondaryHand());
        if(unavailable) continue;

        // Per-frame remote loot targeting (when empty hand is outside body zones and away from active weapon)
        const Fvector palmPos=trackedPalm(pose,grip,side);
        const auto& sourceHand=useHands()[1-side];
        if(useFresh(sourceHand)&&!sourceHand.empty&&((sourceHand.kind==Hercules&&!sourceHand.opened)||(sourceHand.kind==Ana&&sourceHand.tear<2))){
            Fmatrix parent;
            if(usePalm(controls,1-side,camera,parent)){
                auto pack=useWorld(parent,usePose[sourceHand.kind][1-side]);
                Fmatrix freePalm=pose;freePalm.c=palmPos;
                if(sourceHand.kind==Ana && nearTear(pack,freePalm,side))continue;
                if(palmPos.distance_to(sourceHand.kind==Hercules?useCapPose(pack,sourceHand.angular).c:pack.c)<.16f)continue;
            }
        }
        if(consumableManipulationNear(1-side,palmPos)) continue;
        // If the OTHER hand is holding an open AI-2 medkit and this hand is reaching for its syrette,
        // keep held[side].armed intact (critical when right hand holds AI-2 so side=0 doesn't consume armed before side=1 runs!)
        const int otherHand=1-side;
        if(held[otherHand].id!=u16(-1) && held[otherHand].ai2Mode && held[otherHand].ai2Open && held[otherHand].ai2LidDeg>55.f) {
            const auto& otherAi2=heldAi2Visuals()[otherHand];
            if(otherAi2.active && (palmPos.distance_to(otherAi2.worldPose.c)<0.175f || held[otherHand].ai2OtherHover)) {
                continue;
            }
        }
        if(!held[side].armed || occupiedHands()[side] || claimedHands()[side]) continue;
        const bool pressed=input.squeeze>=.7f;
        if(pressed && catchQuickItem(actor,controls,camera,side,palmPos)) continue;
        const bool canRemote=!handInAnyBodyZone(camera,palmPos,side) &&
            !handNearActiveWeapon(controls,camera,palmPos,side,weaponActive);
        if(!canRemote && !pressed) continue;
        Fvector aim=pose.k; aim.normalize_safe();
        const auto target=findLootTarget(actor,held,side,grip,palmPos,aimOrigin,aim,
            canRemote,prevHoverId[side],input.squeeze>=.25f);
        auto* nearest=target.item;
        const bool isRemotePull=target.remote;
        if(!pressed) {
            if(nearest) {
                auto& obj=nearest->object();
                Fvector center; obj.Center(center);
                remoteLootHovers()[side]={obj.ID(),grip,center,obj.Radius(),false,true};
                if(prevHoverId[side]!=obj.ID()) pulse(side,.12f,15);
            }
            continue;
        }
        held[side].armed=false;
        if(!nearest) continue;
        auto& object=nearest->object();
        if(remoteLootHovers()[1-side].id==object.ID()) remoteLootHovers()[1-side]={};
        if(nearest->IsQuestItem()) {
            // Quest loot uses native ownership and quest callbacks, never a
            // temporary physics grab/drop that would bypass its protection.
            if(actor.inventory().CanTakeItem(nearest)) {
                Game().SendPickUpEvent(actor.ID(),object.ID());
                pulse(side,.4f,45);
                Msg("* CoPVR: quest item pickup requested hand=%d id=%u remote=%d",side,object.ID(),int(isRemotePull));
            }
            continue;
        }
        if(isRemotePull) {
            Fvector center; object.Center(center);
            const float dist=grip.distance_to(center);
            held[side].offset=computeRemoteGripOffset(*nearest,side);
            held[side].pullStartXform=object.XFORM();
            held[side].pulling=true;
            remoteLootHovers()[side]={object.ID(),grip,center,object.Radius(),true,true};
            held[side].pullT=0.f;
            held[side].pullDuration=_max(.15f,_min(.28f,.13f+dist*.035f));
            held[side].pullArc=_min(.18f,dist*.07f);
            held[side].motion.reset();
            held[side].id=object.ID();
            held[side].triggerArmed=input.trigger<.25f;
            guardReleasedCollision(actor,*nearest);
            object.PPhysicsShell()->DisableCollision(); object.PPhysicsShell()->Disable();
            occupiedHands()[side]=true;
            heldObjectRadius()[side]=object.Radius();
            claimedHands()[side]=true;
            pulse(side,.22f,22);
            Msg("* CoPVR: hand %d remote-pulling world item %u dist=%.2f",side,object.ID(),dist);
            continue;
        }
        Fmatrix inverse; inverse.invert(pose);
        held[side].offset.mul_43(inverse,object.XFORM());
        held[side].motion.reset(); held[side].motion.update(unsmoothedHandPose(object.XFORM(),camera,side),Device.fTimeDelta);
        held[side].id=object.ID(); held[side].triggerArmed=input.trigger<.25f;
        guardReleasedCollision(actor,*nearest);
        object.PPhysicsShell()->DisableCollision(); object.PPhysicsShell()->Disable(); occupiedHands()[side]=true;
        heldObjectRadius()[side]=object.Radius();
        if(auto grenade=smart_cast<CGrenade*>(nearest)) if(grenade->Useful()) {
            if(storeWorldItem(actor,side,WorldIntent::EquipGrenade)) continue;
        }
        if(worldWeaponHandle(*nearest,palmPos)) {
            if(storeWorldItem(actor,side,WorldIntent::Equip)) continue;
        }
        pulse(side,.25f,25); Msg("* CoPVR: hand %d grabbed world item %u",side,object.ID());
    }
}
}
