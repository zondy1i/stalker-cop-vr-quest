#pragma once
#include "game_vr_world_items.hpp"
#include "game_vr_weapon_parts.hpp"

namespace copvr_game {
inline copvr::Vec3 releaseVector(const Fvector& v) { return {v.x,v.y,v.z}; }

inline void beginItemFlight(CActor& actor,WeaponHold& hold,const GripProfile& gp) {
    // Keep ownership during the catch interval, even with auto-return off.
    NativeDiscardedDescriptor desc;
    desc.mass=1.f;
    auto& box=desc.shapes.emplace_back();
    auto* hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
    auto* visual=hud && hud->m_model?hud->m_model->dcast_RenderVisual():nullptr;
    if(visual) {
        const auto& bounds=visual->getVisData().box;
        bounds.getcenter(box.local.c);
        box.local.c=copvr::weaponLocalPoint(box.local.c,gp.modelMirrored);
        bounds.getradius(box.half);
    }
    if(!visual || !_valid(box.local.c) || !_valid(box.half) ||
        box.local.c.distance_to(gp.right)>.85f || box.half.magnitude()>1.f ||
        box.half.x<=0.f || box.half.y<=0.f || box.half.z<=0.f) {
        box.local.c=gp.right;
        box.half.set(.045f,.09f,.10f);
    }
    hold.localCenter=box.local.c;
    const auto& v=hold.release.velocity;
    const auto& w=hold.release.spin;
    Fvector linear,spin;
    linear.set(v.x,v.y,v.z); spin.set(w.x,w.y,w.z);
    hold.flight=createNativeDiscardedPhysics(desc,hold.world,linear,spin,actor.ID());
}

// Evaluate once per actor tick, before loot, belt, and part-grab arbitration.
// Rendering and fire-direction queries can run several times in the same tick.
inline void updateWeaponRelease(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,
    bool allowed,bool secondaryActive,bool interrupted) {
    auto& inv=actor.inventory();
    auto* weapon=smart_cast<CWeapon*>(inv.ActiveItem());
    const auto slot=inv.GetActiveSlot();
    auto& hold=weaponHold();
    auto& restore=copvr::automaticEquip();
    if(restore.spawning && allowed && controls.active && !Device.dwPrecacheFrame) {
        const auto next=inv.GetNextActiveSlot();
        auto* queued=next==NO_ACTIVE_SLOT?nullptr:inv.ItemFromSlot(next);
        restore.ready(weapon?weapon->ID():copvr::AutomaticEquip::none,
            queued?queued->object().ID():copvr::AutomaticEquip::none);
    }
    if(!weapon || (slot!=INV_SLOT_2 && slot!=INV_SLOT_3) || !actor.g_Alive()) {
        resetWeaponRelease();
        updateWeaponHand(controls,camera,allowed && weapon && !secondaryActive && !extraHeld());
        return;
    }
    weaponTransferLatched()=false;
    // The belt assigns the drawing hand later in the tick. Never sample the
    // old owner's open Grip as a release of the newly drawn item.
    if(hold.weapon!=weapon || bodyEquipmentState().pendingSlot==slot) {
        resetWeaponRelease();
        hold.weapon=weapon;
        resetSupportGrip();
        if(bodyEquipmentState().pendingSlot==slot) {
            restore.take(weapon->ID(),true);
            restore.spawning=false;
            hold.input.squeezed=true; // the belt draw itself was an explicit Grip
            return;
        }
    }
    if(!allowed || !controls.active || inv.GetNextActiveSlot()!=slot) {
        hold.motion.reset();
        if(!interrupted) {
            hold.input.squeezed=false;
            hold.input.dropOnExpiry=false;
        }
        if(!hold.flight) hold.release={};
        return;
    }
    if(restore.spawning) return;
    if(restore.pending!=copvr::AutomaticEquip::none && restore.take(weapon->ID(),false)) {
        hold.input={};
        hold.input.automatic=true;
        hold.flight.reset();
        hold.motion.reset();
        hold.release={};
        Msg("* CoPVR: automatic equip id=%u, awaiting fresh Grip",weapon->ID());
    }
    const int owner=primaryHand(), other=1-owner;
    const auto& gp=gripProfile();
    const bool matching=gp.valid && gp.weapon==weapon && hold.placed;
    const auto before=hold.input.phase;
    if(before==copvr::HeldItem::Dropping) {
        // Ownership rejection is asynchronous. Do not send it twice or
        // animate a return while waiting. Recover safely on a rejected event.
        if(!ownedReleaseFor(weapon->ID())) {
            hold.input.phase=copvr::HeldItem::Stowing;
            hold.returnStart=hold.world;
        }
        return;
    }
    const float dt=.001f*Device.dwTimeDelta;
    Fvector anchor{},previous{};
    if(matching) {
        hold.world.transform_tiny(previous,gp.right);
        if(before==copvr::HeldItem::Grace) {
            if(!sampleNativeDiscardedPhysics(hold.flight,hold.world)) {
                const auto delta=hold.release.fall(_min(dt,.1f));
                hold.world.c.x+=delta.x; hold.world.c.y+=delta.y; hold.world.c.z+=delta.z;
            }
        } else if(before!=copvr::HeldItem::Stowing) {
            hold.motion.update(hold.world,dt);
            hold.release.sample(releaseVector(hold.motion.linear),releaseVector(hold.motion.angular),dt);
        }
        hold.world.transform_tiny(anchor,gp.right);
    }
    copvr::HoldInput hands[2];
    Fvector releasePalm=anchor;
    for(int side=0;side<2;++side) {
        auto& h=hands[side];
        h.squeeze=controls.hands[side].squeeze;
        Fmatrix aim; Fvector wrist;
        h.tracked=hand(controls,side,camera,aim,wrist);
        if(!h.tracked) continue;
        if(h.squeeze<.25f && side==(before==copvr::HeldItem::Support?other:owner))
            releasePalm=trackedPalm(aim,wrist,side);
        h.free=!occupiedHands()[side] && !beltHandBusy(side) && !extraHand(side) &&
            worldGrips()[side].pending==u16(-1) && !(secondaryActive && side==other) &&
            !(weaponHandleState().grabbing && weaponHandleState().side==side);
        if(!matching || !h.free || h.squeeze<.7f) continue;
        const auto palm=trackedPalm(aim,wrist,side);
        const float distance=palm.distance_to(anchor);
        h.near=before==copvr::HeldItem::Grace?
            copvr::ReleaseMotion::canCatch(releaseVector(palm),releaseVector(previous),releaseVector(anchor)):
            distance<(hold.detached()?.15f:.115f);
        if(hold.supported() && side==owner && h.near && hold.input.armed[side]) {
            // If two grab volumes overlap, let the closer interactive part win.
            auto* hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
            u16 bone; Fvector contact,axis; float travel;
            if(handleContact(weapon,hud,bone,contact,axis,travel)) {
                Fmatrix inverse; inverse.invert(hold.world);
                Fvector local; inverse.transform_tiny(local,palm);
                local=copvr::weaponLocalPoint(local,gp.modelMirrored);
                if(local.distance_to(contact)<distance && insideHandle(weapon,local,contact))
                    h.near=false;
            }
        }
    }
    const bool supported=matching && hold.anchored && gp.locked && !gp.isPistol &&
        supportGrip().active() && !secondaryActive;
    const int caught=hold.input.update(owner,hands,supported,Device.dwTimeDelta,copvr::autoReturnEnabled());
    if(caught>=0) {
        hold.flight.reset();
        hold.motion.reset();
        hold.release={};
        primaryHand()=caught;
        if(caught!=owner) resetSupportGrip();
        pulse(caught,.3f,30);
    }
    if(hold.input.phase==copvr::HeldItem::Grace && before!=hold.input.phase) {
        hold.releasePalm=releasePalm;
        if(hold.input.dropOnExpiry) {
            // Use the same zones as the holster hover, at the instant of
            // release rather than where the item lands 400 ms later.
            Fmatrix body;
            if(!matching || !bodyFrame(camera,body) || headWeaponZone(camera,releasePalm,true) ||
                (smart_cast<CWeaponPistol*>(weapon) && releasePalm.distance_to(beltWorldPos(BeltHolster,body))<=.20f))
                hold.input.dropOnExpiry=false;
        }
        if(matching) beginItemFlight(actor,hold,gp);
        resetSupportGrip();
        resetWeaponHandle();
    }
    if(hold.input.phase==copvr::HeldItem::Dropping) {
        Fmatrix centre=hold.world;
        hold.world.transform_tiny(centre.c,hold.localCenter);
        if(!matching || !finishItemFlight(actor,*weapon,centre,hold.flight))
            hold.input.phase=copvr::HeldItem::Stowing;
        hold.flight.reset();
    }
    if(hold.input.phase==copvr::HeldItem::Stowing && before!=hold.input.phase) {
        hold.flight.reset();
        hold.returnStart=hold.world;
        auto* pistol=smart_cast<CWeaponPistol*>(weapon);
        Fmatrix body;
        hold.toHolster=pistol && (pistol==resolveHolsterPistol(actor) ||
            (bodyFrame(camera,body) && hold.releasePalm.distance_to(beltWorldPos(BeltHolster,body))<=.20f));
    }
    if(before!=hold.input.phase || caught>=0)
        Msg("* CoPVR: grip id=%u phase=%d hand=%d",weapon->ID(),int(hold.input.phase),primaryHand());
}
}
