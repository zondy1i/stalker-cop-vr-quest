#pragma once
#include "game_vr_controls.hpp"
#include "game_vr_motion.hpp"
#include "grenade_primer.hpp"
#include "game_vr_grenade.hpp"
#include "xrGame/Bolt.h"
#include "xrGame/Grenade.h"
#include "xrGame/Inventory.h"

namespace copvr_game {
struct TrackedToolState {
    u16 id=u16(-1);
    bool held=false;
    bool pending=false;
    bool primed=false;
    bool wantPrime=false;
    bool triggerArmed=false;
    copvr::GrenadePrimer primer;
    u32 until=0;
    Fmatrix releasePose;
    Fvector releaseLinear,releaseAngular;
    MotionHistory motion;
};
inline TrackedToolState& trackedToolState() { static TrackedToolState value; return value; }
inline void resetTrackedTools() {
    trackedToolState()=TrackedToolState{};
    grenadePin()=GrenadePin{};
    grenadeDraw()=GrenadeDraw{};
}
inline Fvector computeAssistedThrowVel(const MotionHistory& motion,const Fmatrix& pose,bool isBolt) {
    Fvector vel=motion.throwLinear();
    const float spd=vel.magnitude();
    // Ensure a crisp, natural forward arc even on light Quest wrist flicks
    if(spd<5.5f) {
        Fvector aimFwd=pose.k; aimFwd.normalize_safe();
        aimFwd.y+=0.22f; aimFwd.normalize_safe();
        const float minSpeed=isBolt?12.5f:10.5f;
        if(spd<1.5f) vel.mul(aimFwd,minSpeed);
        else {
            Fvector boosted; boosted.mul(vel,minSpeed/spd);
            vel.lerp(boosted,aimFwd.mul(minSpeed),0.35f);
        }
    }
    return vel;
}
inline bool updateTrackedTools(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,bool allowed) {
    auto& state=trackedToolState(); auto active=actor.inventory().ActiveItem();
    auto bolt=smart_cast<CBolt*>(active); auto grenade=smart_cast<CGrenade*>(active);
    const int side=primaryHand(); Fmatrix pose; Fvector grip;
    auto& pin=grenadePin();
    if(allowed) pin.updateLoose(controls,camera);
    if(!allowed||(!bolt&&!grenade)||actor.inventory().GetNextActiveSlot()!=(grenade?GRENADE_SLOT:BOLT_SLOT)||
        !hand(controls,side,camera,pose,grip)) {
        if(grenade&&!allowed) grenade->CancelPrimeVR();
        // A detached ring can stay in the other glove after a successful throw.
        if(allowed&&state.id==u16(-1)&&(pin.heldBy>=0||pin.falling)) return false;
        resetTrackedTools(); return false;
    }
    pose.c=grip;
    if(state.id!=active->object().ID()) {
        resetTrackedTools(); state.id=active->object().ID();
        if(grenade) { pin.id=state.id; pin.owner=side; }
        state.held=true; // Already held in hand as soon as drawn from vest/belt!
        state.wantPrime=(grenade&&bodyEquipmentState().primeGrenadeHand==side);
        state.triggerArmed=(controls.hands[side].trigger<.25f);
    }
    state.motion.update(unsmoothedHandPose(pose,camera,side),Device.fTimeDelta);
    const float squeeze=controls.hands[side].squeeze;
    const float trigger=controls.hands[side].trigger;
    if(trigger<.25f) state.triggerArmed=true;
    if(!state.pending&&squeeze>.7f) state.held=true;

    // Buffer grenade priming so pressing Trigger during draw animation still primes as soon as eIdle arrives!
    if(grenade&&!state.pending&&!state.primed) {
        if(state.wantPrime&&grenade->PrimeVR()) {
            state.primed=true; state.wantPrime=false;
            bodyEquipmentState().primeGrenadeHand=-1;
            pulse(side,.45f,50);
            Msg("* CoPVR: grenade primed (buffered) hand=%d",side);
        }
        if(!state.primed&&!state.wantPrime) {
            const int other=1-side; Fmatrix otherPose; Fvector otherGrip,relative; relative.set(0,0,0);
            // Don't let chest belt hover (`claimedHands`) block offhand grenade pin pulling!
            const bool free=!occupiedHands()[other]&&!nativeHeldHands()[other]&&
                hand(controls,other,camera,otherPose,otherGrip);
            if(free) {
                otherPose.c=trackedPalm(otherPose,otherGrip,other);
                Fvector pinPos;
                if(pin.socketValid) pose.transform_tiny(pinPos,pin.socket.c);
                else { pinPos=trackedPalm(pose,grip,side); pinPos.mad(pose.j,.030f); }
                // Measure in the owner's frame so a common turn of both hands
                // cannot complete the gesture. Use the same point as the renderer.
                Fvector tip,delta; otherPose.transform_tiny(tip,pinInPalm(pin.model,other).c);
                delta.sub(tip,pinPos);
                Fmatrix inverse; inverse.invert(pose); inverse.transform_dir(relative,delta);
            }
            // Accept EITHER offhand Grip OR offhand Trigger (index pinch) to grab and yank the pin!
            const float offPinch=free?_max(controls.hands[other].squeeze,controls.hands[other].trigger):0.f;
            const bool wasPulling=state.primer.isPulling();
            const bool primedNow=state.primer.update(squeeze,trigger,free,offPinch,{relative.x,relative.y,relative.z});
            pin.pulling=state.primer.isPulling();
            const auto displacement=state.primer.drag();
            pin.drag.set(displacement.x,displacement.y,displacement.z);
            if(state.primer.isPulling()) {
                claimedHands()[other]=true; // Reserve offhand so pinching pin never grabs a chest belt pouch
                if(!wasPulling) { pulse(other,.25f,18); pulse(side,.15f,15); }
            }
            if(primedNow) {
                pin.detach(pose,state.primer.pulled()?&otherPose:nullptr);
                state.wantPrime=true;
                if(grenade->PrimeVR()) {
                    state.primed=true; state.wantPrime=false;
                    pulse(side,.50f,55); if(free) pulse(other,.40f,40);
                    Msg("* CoPVR: grenade primed hand=%d offhand=%d",side,int(wasPulling));
                }
            }
        }
    }
    if(grenade&&state.primed&&!pin.removed) pin.detach(pose,nullptr);

    // Quick-throw bolt on Trigger click (fires cleanly along hand aim direction!)
    const bool boltTriggerThrow=(bolt&&!state.pending&&state.triggerArmed&&trigger>.75f);
    if(boltTriggerThrow) state.triggerArmed=false;

    const bool gripReleased=(!state.pending&&state.held&&squeeze<.25f);
    if(gripReleased||boltTriggerThrow) {
        const Fvector rawThrow=state.motion.throwLinear();
        const float throwSpeed=rawThrow.magnitude();
        const bool isCalmStow=!boltTriggerThrow && throwSpeed<2.2f && inventoryStowZone(camera,trackedPalm(pose,grip,side));

        if(isCalmStow) {
            if(grenade) { grenade->CancelPrimeVR(); bodyEquipmentState().primeGrenadeHand=-1; }
            actor.inventory().Activate(NO_ACTIVE_SLOT); bodyEquipmentState().hands[side].index=-1;
            pulse(side,.25f,30); resetTrackedTools(); return true;
        }
        // For grenades: a deliberate throwing motion (>= 2.6 m/s) auto-pulls the pin and throws!
        // Only gently dropping/releasing in place without priming puts it safely away.
        if(grenade&&!state.primed&&!state.wantPrime) {
            if(throwSpeed>=2.6f) {
                state.wantPrime=true;
                if(grenade->PrimeVR()) { state.primed=true; state.wantPrime=false; }
            } else {
                grenade->CancelPrimeVR(); bodyEquipmentState().primeGrenadeHand=-1;
                actor.inventory().Activate(NO_ACTIVE_SLOT); bodyEquipmentState().hands[side].index=-1;
                pulse(side,.2f,25); resetTrackedTools(); return true;
            }
        }

        state.held=false; state.pending=true; state.until=Device.dwTimeGlobal+2500;
        state.releasePose=pose;
        if(boltTriggerThrow) {
            Fvector aimFwd=pose.k; aimFwd.normalize_safe();
            aimFwd.y+=0.18f; aimFwd.normalize_safe();
            state.releaseLinear.mul(aimFwd,14.5f);
            state.releaseAngular.set(4.f,2.f,1.f);
        } else {
            state.releaseLinear=computeAssistedThrowVel(state.motion,pose,bolt!=nullptr);
            state.releaseAngular=state.motion.angular;
        }
        Msg("* CoPVR: %s release queued hand=%d speed=%.2f primed=%d",grenade?"grenade":"bolt",side,state.releaseLinear.magnitude(),int(state.primed));
    }
    if(!state.pending) return false;
    if(Device.dwTimeGlobal>state.until) {
        Msg("! CoPVR: tracked throw timed out id=%u",state.id);
        if(grenade) { grenade->CancelPrimeVR(); actor.inventory().Activate(NO_ACTIVE_SLOT); bodyEquipmentState().hands[side].index=-1; }
        resetTrackedTools(); return false;
    }
    if(grenade&&!state.primed) {
        if(!grenade->PrimeVR()) return false;
        state.primed=true; state.wantPrime=false;
    }
    if(!(grenade?grenade->ThrowVR(state.releasePose,state.releaseLinear,state.releaseAngular):bolt->ThrowVR(state.releasePose,state.releaseLinear,state.releaseAngular))) return false;
    actor.inventory().Activate(NO_ACTIVE_SLOT); pulse(side,.35f,35);
    bodyEquipmentState().hands[side].index=-1;
    Msg("* CoPVR: tracked %s release hand=%d speed=%.2f",grenade?"grenade":"bolt",side,state.releaseLinear.magnitude());
    if(grenade) {
        if(!pin.removed) pin.detach(pose,nullptr);
        trackedToolState()=TrackedToolState{};
    } else resetTrackedTools();
    return true;
}
}
