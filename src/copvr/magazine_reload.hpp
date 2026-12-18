#pragma once
namespace copvr {
struct MagazineReload {
    bool present=true;
    bool needsChamber=false;
    bool slideLocked=false;
    bool remove(bool keepChambered=false) {
        if(!present) return false;
        present=false;
        needsChamber=!keepChambered;
        if(keepChambered) slideLocked=false;
        return true;
    }
    bool insert(int magRounds,bool keepChambered=false,bool requireRack=true) {
        if(present||magRounds<=0) return false;
        present=true;
        if(keepChambered) {
            needsChamber=false;
            slideLocked=false;
        } else {
            needsChamber=requireRack;
        }
        return true;
    }
    bool insertDetached(int magRounds,bool keepChambered=false,bool requireRack=true) {
        if(present) return false;
        present=true;
        if(keepChambered) {
            needsChamber=false;
            slideLocked=false;
        } else {
            needsChamber=(magRounds<=0)||requireRack;
        }
        return true;
    }
    bool rack(int rounds,bool jammed=false) {
        // Legacy helper kept for tests; full chamber/ejection transitions are handled in CWeaponMagazined::VRRack().
        if(!present||rounds<=0) {
            if(slideLocked) { slideLocked=false; return true; }
            return jammed;
        }
        needsChamber=false;
        slideLocked=false;
        return true;
    }
    bool canFire(int rounds=1) const { return rounds>0 && !needsChamber; }
};
}
