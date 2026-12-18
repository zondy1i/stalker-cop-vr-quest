#pragma once
#include <cmath>
#include "beam_math.hpp"
#include <algorithm>

namespace copvr {
// Short handoffs inherit recent world motion without the acceleration
// multiplier used for long throws. Reject tracking jumps and stale samples.
struct ReleaseMotion {
    Vec3 velocity{},spin{};
    void sample(Vec3 linear,Vec3 angular,float dt) {
        if(!(dt>0.f && dt<.10f && linear.length()<10.f && angular.length()<=12.1f)) {
            *this={};
            return;
        }
        const float blend=1.f-std::exp(-dt/.032f);
        velocity=velocity+(linear-velocity)*blend;
        spin=spin+(angular-spin)*blend;
        if(velocity.length()>4.f) velocity=unit(velocity)*4.f;
        if(spin.length()>7.f) spin=unit(spin)*7.f;
    }
    // Analytic fallback only when the transient physics body is unavailable.
    Vec3 fall(float dt) {
        Vec3 delta=velocity*dt;
        delta.y-=4.905f*dt*dt;
        velocity.y-=9.81f*dt;
        return delta;
    }
    static bool canCatch(Vec3 palm,Vec3 from,Vec3 to) {
        const Vec3 line=to-from;
        const float len2=dot(line,line);
        // Sweep short per-frame motion only. Never catch across a teleport.
        const float t=len2>1.e-8f && len2<.09f?
            std::clamp(dot(palm-from,line)/len2,0.f,1.f):1.f;
        return (palm-(from+line*t)).length()<.18f;
    }
};

// Scoped to the local player. A restore applies to one item only and cannot
// carry over to a subsequent belt draw or inventory switch.
struct AutomaticEquip {
    static constexpr unsigned none=~0u;
    bool spawning=false,zone=false;
    unsigned pending=none;
    void spawned() { *this={}; spawning=true; }
    void ready(unsigned active,unsigned next) {
        if(!spawning) return;
        spawning=false;
        if(pending==none) pending=next!=none?next:active;
    }
    // The menu can move several items before gameplay input resumes.
    // Only the last requested item can inherit the automatic hold.
    void slotted(unsigned item) { pending=item; }
    void unslotted(unsigned item) { if(pending==item) pending=none; }
    void restored(unsigned item) {
        if(zone) pending=item;
        zone=false;
    }
    bool take(unsigned item,bool manual) {
        const bool latch=!manual && item!=none && item==pending;
        pending=none;
        return latch;
    }
};
inline AutomaticEquip& automaticEquip() { static AutomaticEquip state; return state; }

// Inputs are relative to the current owner. A hand that missed its grab must
// open again before retrying. An overlapping handoff also works without a gap.
struct HoldInput {
    bool tracked=false, free=false, near=false;
    float squeeze=0.f;
    bool valid() const { return tracked && std::isfinite(squeeze); }
};
struct HeldItem {
    enum Phase { Primary, Support, Grace, Stowing, Dropping };
    static constexpr unsigned graceMs=400;
    Phase phase=Primary;
    bool armed[2]{};
    bool automatic=false;
    // Sample the preference on release. Changing it while an item is already
    // in the air must never turn a pending return into an inventory drop.
    bool dropOnExpiry=false;
    bool squeezed=false;
    static constexpr unsigned returnMs=340;
    float returnProgress() const {
        if(phase!=Stowing) return 0.f;
        const float t=std::min(1.f,float(elapsed)/returnMs);
        return t*t*(3.f-2.f*t);
    }
    unsigned elapsed=0;

    // Returns the new owner or -1 if there was no handoff.
    int update(int owner, const HoldInput (&hands)[2], bool supported, unsigned dt, bool autoReturn=true) {
        if(phase==Dropping) return -1;
        if(phase==Stowing) {
            elapsed=std::min(returnMs,elapsed+std::min(dt,returnMs));
            return -1;
        }
        // Ignore Grip already depressed during automatic equip (load, zone
        // or inventory). A deliberate new squeeze resumes normal hold.
        if(automatic && hands[owner].valid() && armed[owner] && hands[owner].squeeze>=.7f)
            automatic=false;
        const int other=1-owner;
        bool pressed[2]{};
        for(int i=0;i<2;++i) {
            const auto& h=hands[i];
            if(!h.valid()) continue;
            if(h.squeeze<.25f) armed[i]=true;
            if(h.squeeze>=.7f) {
                pressed[i]=armed[i] && h.free && h.near;
                armed[i]=false;
            }
        }
        const auto& main=hands[owner];
        const auto& off=hands[other];
        if(phase==Primary) {
            if(automatic || !main.valid()) return -1;
            if(main.squeeze>=.7f) squeezed=true;
            // An unannounced slot activation (e.g. delayed load) may arrive
            // after the normal AutomaticEquip hook. Open Grip alone must
            // never transfer ownership out of the player's inventory.
            if(main.squeeze>=.25f || (!autoReturn && !squeezed)) return -1;
            if(supported && (!off.valid() || off.squeeze>=.25f)) {
                phase=Support;
                return -1;
            }
            if(off.valid() && off.free && off.near && off.squeeze>=.7f) return other;
            phase=Grace;
            dropOnExpiry=!autoReturn;
            elapsed=0;
            return -1;
        }
        if(phase==Support) {
            if(pressed[owner]) { phase=Primary; return owner; }
            if(!off.valid() || off.squeeze>=.25f) return -1;
            phase=Grace;
            dropOnExpiry=!autoReturn;
            elapsed=0;
            return -1;
        }
        if(!main.valid() && !off.valid()) return -1;
        elapsed+=dt;
        if(elapsed>=graceMs) { phase=dropOnExpiry?Dropping:Stowing; elapsed=0; }
        else if(pressed[other] || pressed[owner]) {
            phase=Primary;
            dropOnExpiry=false;
            squeezed=true;
            return pressed[other]?other:owner;
        }
        return -1;
    }
};
}
