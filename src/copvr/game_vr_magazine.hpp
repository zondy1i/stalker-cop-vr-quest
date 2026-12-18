#pragma once
#include "game_vr_controls.hpp"
#include "game_vr_motion.hpp"
#include "game_vr_navigation.hpp"
#include "return_zone.hpp"
#include "xrGame/Actor.h"
#include "xrGame/Inventory.h"
#include "xrGame/WeaponMagazined.h"
#include "xrGame/WeaponPistol.h"
#include "xrGame/WeaponAmmo.h"
#include "xrGame/player_hud.h"
#include "xrGame/Level.h"
#include "Include/xrRender/Kinematics.h"

namespace copvr_game {
// Several single-handed HUDs are backed by CWeaponLR300. Use the same
// authored interaction type for the controller pose, highlight and grab.
inline bool usesCloseGrip(CWeapon* weapon) {
    return weapon && weapon->IsSingleHanded() && weapon->cast_weapon_magazined();
}
inline shared_str magazineProfile(CWeapon* weapon) {
    auto gun=weapon?weapon->cast_weapon_magazined():nullptr;
    return gun?gun->VRMagazineProfile():shared_str("");
}
inline bool magazineFrame(CWeapon* weapon,Fmatrix& delta,Fvector& local,Fvector& world) {
    const auto profile=magazineProfile(weapon); auto ini=equipmentConfig();
    auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
    if(!profile.size()||!ini||!hud||hud->m_parent_hud_item!=weapon||!hud->m_model) return false;
    auto model=hud->m_model;const u16 bone=model->LL_BoneID(ini->r_string(profile,"bone"));
    if(bone==BI_NONE) return false;
    // Use the magazine's parent: its transform remains valid with magazine hidden.
    const u16 parent=model->GetBoneData(bone).GetParentID();
    delta.identity();
    if(parent!=BI_NONE) {
        xr_vector<Fmatrix> bind;model->LL_GetBindTransform(bind);Fmatrix inverse;inverse.invert(bind[parent]);
        delta.mul_43(model->LL_GetTransform(parent),inverse);
    }
    delta.transform_tiny(local,ini->r_fvector3(profile,"center"));
    hud->m_item_transform.transform_tiny(world,local); return true;
}
inline bool magazinePort(CWeapon* weapon,Fvector& local,Fvector& world) {
    Fmatrix delta;if(!magazineFrame(weapon,delta,local,world))return false;
    const auto profile=magazineProfile(weapon);auto ini=equipmentConfig();
    if(ini->line_exist(profile,"socket_center")) {
        delta.transform_tiny(local,ini->r_fvector3(profile,"socket_center"));
        g_player_hud->attached_item(0)->m_item_transform.transform_tiny(world,local);
    }
    return true;
}
inline bool magazineGrabPoint(CWeapon* weapon,Fvector& local,Fvector& world) {
    if(!magazinePort(weapon,local,world)) return false;
    auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
    // On pistols, shift the magazine-pull affordance cleanly below the bottom baseplate of the grip
    // (Boneworks style!) so grabbing the handle gives a 2-handed grip while hovering slightly below pulls the mag!
    if(hud && weapon->HudSection()=="wpn_fn2000_hud") {
        local.y-=.022f;
        hud->m_item_transform.transform_tiny(world,local);
    }
    if(hud && usesCloseGrip(weapon)) {
        const float jLen = hud->m_item_transform.j.magnitude();
        if(jLen > 1e-4f) {
            local.y -= 0.052f / jLen;
            hud->m_item_transform.transform_tiny(world, local);
        }
    }
    return true;
}
inline bool magazineGrabPoint(CWeapon* weapon,Fvector& world) {
    Fvector local;
    return magazineGrabPoint(weapon, local, world);
}
inline void enforceMagazineVisibility(attachable_hud_item* hud) {
    auto gun=hud?smart_cast<CWeaponMagazined*>(hud->m_parent_hud_item):nullptr;
    if(!gun||!hud->m_model) return;
    const auto profile=magazineProfile(gun);auto ini=equipmentConfig();if(!profile.size()||!ini)return;
    const u16 bone=hud->m_model->LL_BoneID(ini->r_string(profile,"bone"));if(bone==BI_NONE)return;
    // Reapply after animation evaluation, including mixed-weight pistol meshes.
    if(gun->VRMagazinePresent()) {
        if(!hud->m_model->LL_GetBoneVisible(bone)) hud->m_model->LL_SetBoneVisible(bone,TRUE,TRUE);
    } else {
        hud->m_model->LL_SetBoneVisible(bone,FALSE,TRUE);
        hud->m_model->CalculateBones_Invalidate();hud->m_model->CalculateBones(TRUE);
        auto& b=hud->m_model->LL_GetBoneInstance(bone);b.mTransform.scale(0,0,0);b.mRenderTransform.scale(0,0,0);
    }
}
struct DetachedMagazine {
    bool held=false,armed=false;
    copvr::ReturnZone returnZone;
    u16 weaponId=u16(-1);
    int rounds=0;
    u8 ammoType=0;
    shared_str ammoSect;
    shared_str profile;
    Fmatrix pose,offset;
    MotionHistory motion;
};
inline DetachedMagazine* detachedMagazines() { static DetachedMagazine value[2];return value; }
struct DiscardedMagazine {
    shared_str profile; Fmatrix pose; Fvector velocity{}; u32 until=0;
};
inline DiscardedMagazine* discardedMagazines() { static DiscardedMagazine value[24];return value; }
inline void returnDetachedMagazineAmmo(DetachedMagazine& held, CActor* actor=nullptr) {
    if(held.rounds<=0 || !held.ammoSect.size()) { held.rounds=0; return; }
    if(g_pGameLevel) {
        if(auto* obj=Level().Objects.net_Find(held.weaponId)) {
            if(auto* w=smart_cast<CWeaponMagazined*>(obj)) {
                w->VRReturnDetachedAmmo(held.rounds, held.ammoSect);
                held.rounds=0;
                return;
            }
        }
        if(actor) {
            if(auto* existing=smart_cast<CWeaponAmmo*>(actor->inventory().GetAny(held.ammoSect.c_str()))) {
                const u16 freeSpace=existing->m_boxSize>existing->m_boxCurr?(existing->m_boxSize-existing->m_boxCurr):0;
                const u16 addNow=u16(_min(held.rounds, int(freeSpace)));
                existing->m_boxCurr=existing->m_boxCurr+addNow;
                held.rounds-=int(addNow);
            }
            if(held.rounds>0) {
                if(auto* active=smart_cast<CWeaponMagazined*>(actor->inventory().ActiveItem())) {
                    active->VRReturnDetachedAmmo(held.rounds, held.ammoSect);
                }
            }
        }
    }
    held.rounds=0;
}
inline void spawnFallingMagazine(const shared_str& profile, const Fmatrix& pose, const Fvector& velocity) {
    auto objects=discardedMagazines(); int index=0;
    for(int i=1;i<24;++i) if(objects[i].until<objects[index].until) index=i;
    auto& object=objects[index];
    object.profile=profile; object.pose=pose; object.velocity=velocity;
    object.until=Device.dwTimeGlobal+30000;
}
inline void discardMagazine(int side,bool throwing,CActor* actor=nullptr) {
    auto& held=detachedMagazines()[side];
    if(!held.held) return;
    returnDetachedMagazineAmmo(held, actor);
    spawnFallingMagazine(held.profile, held.pose, throwing?held.motion.throwLinear():Fvector().set(0,0,0));
    held=DetachedMagazine{}; occupiedHands()[side]=false;heldObjectRadius()[side]=0;
}
inline void resetDetachedMagazines() {
    for(int side=0;side<2;++side) {
        if(detachedMagazines()[side].held) {
            returnDetachedMagazineAmmo(detachedMagazines()[side], nullptr);
            occupiedHands()[side]=false;heldObjectRadius()[side]=0;
        }
        detachedMagazines()[side]=DetachedMagazine{};
    }
    for(int i=0;i<24;++i) discardedMagazines()[i].until=0;
}
inline void updateDetachedMagazines(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,bool allowed,bool secondaryActive) {
    static CActor* owner=nullptr;static u32 previousTime=0;
    static copvr::ButtonEdges releaseEdges;
    static WeaponGrabHover::Kind prevHoverKind=WeaponGrabHover::None;
    if(owner!=&actor||Device.dwTimeGlobal<previousTime) {
        for(int i=0;i<2;++i) {
            if(detachedMagazines()[i].held) {
                returnDetachedMagazineAmmo(detachedMagazines()[i], &actor);
                occupiedHands()[i]=false;
            }
            detachedMagazines()[i]=DetachedMagazine{};
        }
        for(int i=0;i<24;++i) discardedMagazines()[i].until=0;
        owner=&actor; releaseEdges={}; prevHoverKind=WeaponGrabHover::None;
    }
    previousTime=Device.dwTimeGlobal;
    const float dt=_min(.05f,Device.fTimeDelta);
    for(int i=0;i<24;++i) {
        auto& object=discardedMagazines()[i];
        if(!object.until||object.until<=Device.dwTimeGlobal) { object.until=0;continue; }
        if(!allowed) continue;
        object.velocity.y-=9.81f*dt; Fvector delta;delta.mul(object.velocity,dt);float distance=delta.magnitude();
        if(distance>.00001f) {
            Fvector direction=delta;direction.div(distance);collide::rq_result hit;
            if(Level().ObjectSpace.RayPick(object.pose.c,direction,distance+.015f,collide::rqtStatic,hit,&actor)) {
                object.pose.c.mad(direction,_max(0.f,hit.range-.015f));object.velocity.set(0,0,0);
            } else object.pose.c.add(delta);
        }
    }
    auto weapon=smart_cast<CWeaponMagazined*>(actor.inventory().ActiveItem());
    auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;

    // Track both physical buttons even when their roles change during a handoff.
    {
        CopVrNavigation nav{};
        const bool valid=allowed&&navigation(nav);
        const bool bPressed=(releaseEdges.update(valid,nav.buttons)&copvr::upperButton(primaryHand()))!=0;
        if(bPressed&&!weaponHold().detached()&&!occupiedHands()[primaryHand()]&&weapon&&weapon->VRPhysicalMagazine()&&weapon->VRMagazinePresent()&&!weapon->IsPending()&&
            hud&&hud->m_parent_hud_item==weapon) {
            Fvector local,visualCenter; Fmatrix magazineDelta;
            const bool hasFrame=magazineFrame(weapon,magazineDelta,local,visualCenter);
            const shared_str magProf=weapon->VRMagazineProfile();
            if(weapon->VRRemoveMagazine()) {
                if(hasFrame) {
                    Fmatrix dropPose;
                    dropPose.mul_43(hud->m_item_transform, magazineDelta);
                    dropPose.c=visualCenter;
                    Fvector dropVel;
                    dropVel.set(hud->m_item_transform.j);
                    if(dropVel.square_magnitude()>1e-4f) dropVel.normalize();
                    else dropVel.set(0.f,1.f,0.f);
                    dropVel.mul(-0.95f); // Crisp downward pop out of the magwell!
                    spawnFallingMagazine(magProf, dropPose, dropVel);
                }
                if(usesCloseGrip(weapon)) resetSupportGrip();
                actor.inventory().Action(kWPN_FIRE,CMD_STOP);
                pulse(primaryHand(),.40f,32);
                Msg("* CoPVR: primary button magazine ejected weapon=%u",weapon->ID());
            }
        }
    }

    // 2. Boneworks-Style Weapon Offhand Hover Arbiter (SupportGrip vs Magazine Baseplate):
    //    Evaluates cleanly BEFORE mag pull / support grip so the white indicator ALWAYS matches what squeeze grabs!
    auto& hover=weaponGrabHover();
    hover.kind=WeaponGrabHover::None;
    hover.weapon=weapon;
    hover.hudItem=(weapon&&hud&&hud->m_parent_hud_item==weapon)?static_cast<const void*>(hud->m_parent_hud_item):nullptr;
    hover.hasLocal=false;
    hover.bestDist=1e9f;
    hover.frame=Device.dwFrame;
    {
        const int off=secondaryHand();
        Fmatrix offAim; Fvector offGrip;
        const bool offFree=allowed&&!weaponHold().detached()&&!secondaryActive&&!occupiedHands()[off]&&!claimedHands()[off]&&
            !detachedMagazines()[off].held&&!supportGrip().active()&&!manipulatingWeapon()&&
            weapon&&hud&&hud->m_parent_hud_item==weapon&&hand(controls,off,camera,offAim,offGrip);
        if(offFree) {
            const Fvector palm=trackedPalm(offAim,offGrip,off);
            const auto& gp=gripProfile();
            const bool isPistol=usesCloseGrip(weapon);
            // Candidate A: Two-handed support grip (on pistols: upper handle; on rifles: foregrip)
            Fvector gripLocal{}, gripWorld{}; bool hasGrip=false; float gripDist=1e9f;
            if(gp.valid&&gp.weapon==weapon&&gp.supportEnabled) {
                const auto& art=articulatedSupport();
                gripLocal=(art.weapon==weapon&&art.pointValid)?art.point:gp.foregrip;
                bool alt=false;
                if(gp.hasAlternate) {
                    Fmatrix inv;inv.invert(hud->m_item_transform);
                    Fvector p;inv.transform_tiny(p,palm);
                    alt=selectAlternate(gp,p,gripLocal);
                    if(alt)gripLocal=gp.alternatePoint;
                }
                hud->m_item_transform.transform_tiny(gripWorld, gripLocal);
                const float gripRad=(art.weapon==weapon&&art.pointValid)?.15f:(isPistol?.105f:(gp.rearSupport?.14f:(alt?.115f:.11f)));
                gripDist=palm.distance_to(gripWorld);
                if(gripDist<gripRad) hasGrip=true;
            }
            // Candidate B: Physical magazine pull (on pistols: cleanly below baseplate; on rifles: magwell)
            Fvector magLocal{}, magWorld{}; bool hasMag=false; float magDist=1e9f;
            if(weapon->VRPhysicalMagazine()&&weapon->VRMagazinePresent()&&magazineGrabPoint(weapon,magLocal,magWorld)) {
                const float magRad=isPistol?.068f:.072f;
                magDist=palm.distance_to(magWorld);
                if(magDist<magRad) hasMag=true;
            }
            if(hasGrip&&hasMag) {
                if(isPistol) {
                    // Clean vertical split on pistols: if palm is below the midpoint between grip & mag baseplate,
                    // pick Magazine; otherwise pick SupportGrip (zero accidental mag pulls when grabbing pistol!)
                    Fvector upAxis=hud->m_item_transform.j; upAxis.normalize_safe();
                    Fvector mid; mid.lerp(gripWorld, magWorld, 0.52f);
                    Fvector rel; rel.sub(palm, mid);
                    if(rel.dotproduct(upAxis)<0.f) { hover.kind=WeaponGrabHover::Magazine; hover.worldPos=magWorld; hover.localPos=magLocal; hover.hasLocal=true; hover.bestDist=magDist; }
                    else { hover.kind=WeaponGrabHover::SupportGrip; hover.worldPos=gripWorld; hover.localPos=gripLocal; hover.hasLocal=true; hover.bestDist=gripDist; }
                } else {
                    if(magDist<gripDist) { hover.kind=WeaponGrabHover::Magazine; hover.worldPos=magWorld; hover.localPos=magLocal; hover.hasLocal=true; hover.bestDist=magDist; }
                    else { hover.kind=WeaponGrabHover::SupportGrip; hover.worldPos=gripWorld; hover.localPos=gripLocal; hover.hasLocal=true; hover.bestDist=gripDist; }
                }
            } else if(hasMag) {
                hover.kind=WeaponGrabHover::Magazine; hover.worldPos=magWorld; hover.localPos=magLocal; hover.hasLocal=true; hover.bestDist=magDist;
            } else if(hasGrip) {
                hover.kind=WeaponGrabHover::SupportGrip; hover.worldPos=gripWorld; hover.localPos=gripLocal; hover.hasLocal=true; hover.bestDist=gripDist;
            }
        }
        if(hover.kind!=prevHoverKind&&hover.kind!=WeaponGrabHover::None) {
            pulse(secondaryHand(),.10f,12);
        }
        prevHoverKind=hover.kind;
    }

    for(int side=0;side<2;++side) {
        auto& held=detachedMagazines()[side];Fmatrix pose;Fvector grip;
        const bool tracked=allowed&&hand(controls,side,camera,pose,grip);
        if(held.held) {
            if(!tracked) { discardMagazine(side,false,&actor);continue; }
            pose.c=trackedPalm(pose,grip,side);
            held.pose.mul_43(pose,held.offset);
            auto raw=unsmoothedHandPose(pose,camera,side);held.motion.update(raw,Device.fTimeDelta);
            claimedHands()[side]=occupiedHands()[side]=true;heldObjectRadius()[side]=.045f;
            // Test the same object centre used when the hand picked it up.
            // A palm can start far from that centre, especially on close grips.
            Fmatrix delta;
            Fvector local,centre;
            if(side==secondaryHand()&&weapon&&weapon->VRPhysicalMagazine()&&!weapon->VRMagazinePresent()&&
                held.profile==weapon->VRMagazineProfile()&&
                hud&&hud->m_parent_hud_item==weapon&&magazineFrame(weapon,delta,local,centre)) {
                if(controls.hands[side].squeeze>=.25f && held.returnZone.update(held.pose.c.distance_to(centre))) {
                    actor.inventory().Action(kWPN_FIRE,CMD_STOP);
                    if(weapon->VRInsertDetachedMagazine(held.rounds, held.ammoType, held.ammoSect)) {
                        const int insertedRounds=held.rounds;
                        held=DetachedMagazine{}; occupiedHands()[side]=false; heldObjectRadius()[side]=0;
                        pulse(side,.45f,45);
                        Msg("* CoPVR: detached magazine re-inserted weapon=%u rounds=%d",weapon->ID(),insertedRounds);
                        continue;
                    }
                }
            } else held.returnZone={};
            if(controls.hands[side].squeeze<.25f) { discardMagazine(side,true,&actor);pulse(side,.25f,25); }
            continue;
        }
        if(!tracked) { held.armed=false;continue; }
        if(controls.hands[side].squeeze<.25f) held.armed=true;
        const bool pressed=held.armed&&controls.hands[side].squeeze>.7f;
        if(pressed) held.armed=false;
        if(!pressed||weaponHold().detached()||side!=secondaryHand()||secondaryActive||occupiedHands()[side]||claimedHands()[side]||
            !weapon||!weapon->VRPhysicalMagazine()||!weapon->VRMagazinePresent()||!hud||hud->m_parent_hud_item!=weapon) continue;
        // Obey Boneworks hover arbitration: only pull magazine when hover selected Magazine!
        if(hover.kind!=WeaponGrabHover::Magazine) continue;
        Fvector local,visualCenter,grabPt;Fmatrix magazineDelta;
        if(!magazineFrame(weapon,magazineDelta,local,visualCenter)||!magazineGrabPoint(weapon,grabPt)) continue;
        pose.c=trackedPalm(pose,grip,side);
        const float grabRad=usesCloseGrip(weapon)?.072f:.075f;
        if(pose.c.distance_to(grabPt)>grabRad) continue;
        int removedRounds=0; u8 removedType=0; shared_str removedSect;
        if(!weapon->VRRemoveMagazine(&removedRounds, &removedType, &removedSect)) continue;
        held.held=true;held.returnZone={};held.weaponId=weapon->ID();
        held.rounds=removedRounds;held.ammoType=removedType;held.ammoSect=removedSect;
        held.profile=weapon->VRMagazineProfile();
        held.pose.mul_43(hud->m_item_transform,magazineDelta);held.pose.c=visualCenter;
        Fmatrix inverse;inverse.invert(pose);held.offset.mul_43(inverse,held.pose);
        held.motion.reset();claimedHands()[side]=occupiedHands()[side]=true;heldObjectRadius()[side]=.045f;
        resetSupportGrip();actor.inventory().Action(kWPN_FIRE,CMD_STOP);pulse(side,.45f,45);
        Msg("* CoPVR: magazine detached weapon=%u hand=%d rounds=%d",weapon->ID(),side,removedRounds);
    }
}
}
