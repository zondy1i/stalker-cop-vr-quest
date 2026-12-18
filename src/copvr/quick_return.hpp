#pragma once
#include "held_item.hpp"

namespace copvr {
// One reservation per physical quick pouch. The original item remains owned
// through the catch interval. Only Dropping transfers it into the world.
struct QuickReturn {
    enum Phase { Docked, Held, Flight, Returning, Dropping };
    Phase phase=Docked;
    bool dropOnExpiry=false;
    unsigned elapsed=0;
    bool busy() const { return phase!=Docked; }
    bool grab() {
        if(phase!=Docked && phase!=Flight) return false;
        phase=Held; elapsed=0; dropOnExpiry=false;
        return true;
    }
    void release(bool stow,bool autoReturn=true) {
        if(phase!=Held) return;
        dropOnExpiry=!stow && !autoReturn;
        phase=stow?Returning:Flight;
        elapsed=0;
    }
    // The broad chest zone also overlaps throws. Aiming at the item's own
    // pouch is unambiguous, even if the hand was moving quickly.
    void releaseAt(bool atPouch,bool inStowZone,float speed,bool autoReturn) {
        release(atPouch || (inStowZone && speed<1.6f),autoReturn);
    }
    void tick(unsigned dt) {
        if(phase!=Flight && phase!=Returning) return;
        elapsed+=std::min(dt,HeldItem::graceMs);
        if(phase==Flight && elapsed>=HeldItem::graceMs) {
            elapsed-=HeldItem::graceMs;
            phase=dropOnExpiry?Dropping:Returning;
        }
        if(phase==Returning && elapsed>=HeldItem::returnMs) *this={};
    }
    float progress() const {
        if(phase!=Returning) return 0.f;
        const float u=float(elapsed)/HeldItem::returnMs;
        return u*u*(3.f-2.f*u);
    }
};
}
