#pragma once
#include "game_vr_controls.hpp"
#include "equipment_layout.hpp"
#include "vr_preferences.hpp"
#include "quick_return.hpp"
#include "game_vr_aux_bolt.hpp"
#include "game_vr_magazine.hpp"
#include "game_vr_internal_reload.hpp"
#include "game_vr_reload_grip.hpp"
#include "game_vr_posture.hpp"
#include "body_pose_estimator.hpp"
#include "xrGame/Actor.h"
#include "xrGame/Inventory.h"
#include "xrGame/Weapon.h"
#include "xrGame/CustomDetector.h"
#include "xrGame/WeaponPistol.h"
#include "xrGame/WeaponKnife.h"
#include "xrGame/WeaponAmmo.h"
#include "xrGame/Missile.h"
#include "xrGame/Grenade.h"
#include "xrGame/player_hud.h"

namespace copvr_game {
inline EquipmentLayout equipmentLayout() { return {copvr::mirrorEquipmentEnabled()}; }
inline Fvector equipmentPoint(Fvector point) {
    point.x=equipmentLayout().lateral(point.x);
    return point;
}
inline bool equipExtraWeapon(CActor&,CWeapon&,int);
inline bool equipExtraTool(CActor&,CMissile&,int);
struct BodyHeading {
    copvr::TorsoHeading torso;
    u32 frame=0;
    float yaw=0.f, movementYaw=0.f;
    float worldYaw=0.f;
    bool worldYawInit=false;
    Fvector worldVel{};
    bool moving=false;
};
inline BodyHeading& bodyHeading() { static BodyHeading value; return value; }
inline void alignBodyMovement(const Fvector& velocity,const Fmatrix& camera,bool allowed) {
    auto& heading=bodyHeading();
    heading.worldVel=velocity;
    Fvector forward=camera.k,up,right; up.set(0,1,0);
    forward.y=0; forward.normalize_safe(); right.crossproduct(up,forward);
    const float x=velocity.dotproduct(right),z=velocity.dotproduct(forward);
    heading.moving=allowed&&x*x+z*z>.09f;
    if(heading.moving) heading.movementYaw=atan2f(x,z);
}
struct BodyPoseState {
    copvr::BodyPoseEstimator estimator; copvr::EstimatedBodyPose pose;
    u32 frame=u32(-1),serial=0; const void* owner{};
};
inline BodyPoseState& bodyPoseState() { static BodyPoseState value; return value; }
inline float wrapAnglePi(float a) {
    while(a>PI) a-=PI_MUL_2;
    while(a<-PI) a+=PI_MUL_2;
    return a;
}
inline bool estimatedBodyFrame(const Fmatrix& camera,Fmatrix& frame,bool /*chest*/) {
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    CopVrHead head{}; if(!postureHead(head)) return false;
    Fvector position,headWorldDir,headWorldUp,headHoriz;
    position.set(head.position[0],head.position[1],head.position[2]); camera.transform_tiny(position);
    headWorldDir.set(head.direction[0],head.direction[1],head.direction[2]); camera.transform_dir(headWorldDir);
    headWorldDir.normalize_safe();
    headWorldUp.set(head.up[0],head.up[1],head.up[2]); camera.transform_dir(headWorldUp);
    headWorldUp.normalize_safe();
    // Smoothly blend head forward with head up when looking steeply down (prevents gimbal flip when inspecting boots/chest!)
    const float downBlend=_max(0.f,_min(1.f,(-headWorldDir.y-0.55f)/0.38f));
    headHoriz.set(
        headWorldDir.x*(1.f-downBlend)+headWorldUp.x*downBlend,
        0.f,
        headWorldDir.z*(1.f-downBlend)+headWorldUp.z*downBlend);
    if(headHoriz.square_magnitude()<.04f) {
        headHoriz.set(camera.k.x,0.f,camera.k.z);
    }
    headHoriz.normalize_safe();
    if(headHoriz.square_magnitude()<.5f||!_valid(position)) return false;

    auto& heading=bodyHeading();
    const void* owner=g_pGameLevel?Level().CurrentViewEntity():nullptr;
    auto& state=bodyPoseState();
    const float headWorldYaw=atan2f(headHoriz.x,headHoriz.z);

    if(!heading.worldYawInit||state.owner!=owner) {
        heading.worldYaw=headWorldYaw;
        heading.worldYawInit=true;
        state.owner=owner;
        heading.frame=Device.dwFrame;
    } else if(heading.frame!=Device.dwFrame) {
        const float dt=_max(0.f,_min(.1f,Device.fTimeDelta));
        // Blade & Sorcery / Bonelab / Into the Radius style lazy spring-damped torso follow:
        // Never hard-freezes when looking down; lags softly for small glances and smoothly catches up on larger turns!
        const float diff=wrapAnglePi(headWorldYaw-heading.worldYaw);
        const float absDiff=_abs(diff);
        const float lookDownSoft=_max(0.f,_min(1.f,(-headWorldDir.y-0.30f)/0.50f));
        if(absDiff>2.10f) {
            // Instant snap-turn / teleport recovery: stay slightly behind then glide in
            heading.worldYaw=wrapAnglePi(headWorldYaw-(diff>0.f?0.45f:-0.45f));
        } else {
            // Progressive spring rate: gentle lazy lag at small angles, brisk catch-up past ~28 deg
            const float excess=_max(0.f,absDiff-0.30f); // ~17 deg soft comfort zone
            float rate = (1.6f + excess * 7.5f) * (1.f - 0.42f * lookDownSoft);
            if(heading.moving) {
                const float fwdSpeed=heading.worldVel.x*headHoriz.x+heading.worldVel.z*headHoriz.z;
                if(fwdSpeed>.30f) rate=_max(rate,5.2f);
            }
            const float alpha=1.f-expf(-rate*dt);
            heading.worldYaw=wrapAnglePi(heading.worldYaw+diff*alpha);
        }
        heading.frame=Device.dwFrame;
    }

    Fvector forward,up,right;
    forward.set(sinf(heading.worldYaw),0.f,cosf(heading.worldYaw));
    up.set(0.f,1.f,0.f);
    right.crossproduct(up,forward); right.normalize_safe();
    if(right.square_magnitude()<.5f) return false;
    frame.set(right,up,forward,position);
    frame=equipmentPose("body","frame",frame);
    return true;
#else
    return false;
#endif
}
inline bool bodyFrame(const Fmatrix& camera,Fmatrix& frame) { return estimatedBodyFrame(camera,frame,false); }
inline bool chestFrame(const Fmatrix& camera,Fmatrix& frame) { return estimatedBodyFrame(camera,frame,true); }

// Slot IDs and config keys stay in the original layout when the rig is mirrored.
inline Fvector weaponAnchor(CInventoryItem* item,u16 slot) {
    const float side=slot==INV_SLOT_2?-1.f:1.f;
    const bool pistol=smart_cast<CWeaponPistol*>(item)!=nullptr;
    const char* key=pistol?(side<0?"left_hip":"right_hip"):(side<0?"left_shoulder":"right_shoulder");
    return equipmentPoint(equipmentVector("body",key,pistol?Fvector().set(side*.39f,-.88f,-.12f):Fvector().set(side*.27f,-.16f,-.25f)));
}
inline bool headGestureFrame(const Fmatrix& camera,Fmatrix& frame) {
    CopVrHead head{}; if(!postureHead(head)) return false;
    Fvector position,forward,up,right;
    position.set(head.position[0],head.position[1],head.position[2]); camera.transform_tiny(position);
    forward.set(head.direction[0],head.direction[1],head.direction[2]); camera.transform_dir(forward);
    forward.y=0; forward.normalize_safe(); if(forward.square_magnitude()<.5f) return false;
    up.set(0,1,0); right.crossproduct(up,forward); frame.set(right,up,forward,position); return true;
}
inline bool headWeaponZone(const Fmatrix& camera,const Fvector& palm,bool returning) {
    Fmatrix frame,inverse; if(!bodyFrame(camera,frame)) return false;
    inverse.invert(frame); Fvector local; inverse.transform_tiny(local,palm);
    return copvr::headWeaponVolume(equipmentLayout().lateral(local.x),local.y,local.z,returning);
}
inline CInventoryItem* shoulderSlotWeapon(CActor& actor, u16 slot);
// Either hand can reach either shoulder. Transform back to authored slot space.
inline u16 headWeaponSlot(CActor& actor,const Fmatrix& camera,const Fvector& palm,int /*side*/) {
    Fmatrix frame,inverse; if(!bodyFrame(camera,frame)) return NO_ACTIVE_SLOT;
    inverse.invert(frame); Fvector local; inverse.transform_tiny(local,palm);
    local.x=equipmentLayout().lateral(local.x);
    if(!copvr::headWeaponVolume(local.x,local.y,local.z,false)) return NO_ACTIVE_SLOT;
    const u16 slot=(local.x<0.f)?INV_SLOT_2:INV_SLOT_3;
    auto item=shoulderSlotWeapon(actor,slot);
    if(!item||item==actor.inventory().ActiveItem()||isExtraWeapon(smart_cast<CWeapon*>(item))) return NO_ACTIVE_SLOT;
    return slot;
}
inline Fvector chestZoneCenter() { const auto& c=copvr::zones().chest; return Fvector().set(equipmentLayout().lateral(c.cx),c.cy,c.cz); }
inline Fvector chestZoneHalf() { const auto& c=copvr::zones().chest; return Fvector().set(c.hx,c.hy,c.hz); }
inline Fvector backToolsCenter() { const auto& b=copvr::zones().back; return Fvector().set(equipmentLayout().lateral(b.cx),b.cy,b.cz); }
inline Fvector backToolsHalf() { const auto& b=copvr::zones().back; return Fvector().set(b.hx,b.hy,b.hz); }
inline void loadCustomZones() {
    auto& z = copvr::zones();
    if (z.loaded) return;
    z.loaded = true;
    string_path path; FS.update_path(path, "$game_config$", "copvr_zones.ltx");
    if (!FS.exist(path)) return;
    CInifile ini(path);
    if (!ini.section_exist("vr_zones")) return;
    auto readBox = [&](const char* cKey, const char* hKey, copvr::ZoneBox& box) {
        if (ini.line_exist("vr_zones", cKey)) { Fvector v = ini.r_fvector3("vr_zones", cKey); box.cx=v.x; box.cy=v.y; box.cz=v.z; }
        if (ini.line_exist("vr_zones", hKey)) { Fvector v = ini.r_fvector3("vr_zones", hKey); box.hx=v.x; box.hy=v.y; box.hz=v.z; }
    };
    readBox("weapon_center", "weapon_half", z.weapon);
    readBox("chest_center",  "chest_half",  z.chest);
    readBox("quick_center",  "quick_half",  z.quick);
    readBox("ammo_center",   "ammo_half",   z.ammo);
    readBox("knife_center",  "knife_half",  z.knife);
    readBox("back_center",   "back_half",   z.back);
    readBox("temple_center", "temple_half", z.temple);
    if (ini.line_exist("vr_zones", "temple_side")) z.templeSide = ini.r_float("vr_zones", "temple_side");
    Msg("* CoPVR: loaded custom VR zones from %s", path);
}
inline bool chestZoneLocal(const Fvector& local) { return copvr::chestVolume(equipmentLayout().lateral(local.x),local.y,local.z); }
inline bool backToolsZoneLocal(const Fvector& local) {
    return copvr::backToolsVolume(equipmentLayout().lateral(local.x),local.y,local.z);
}
inline bool inventoryStowZone(const Fmatrix& camera,const Fvector& palm) {
    if(headWeaponZone(camera,palm,true)) return true;
    Fmatrix body,inverse; if(!bodyFrame(camera,body)) return false;
    inverse.invert(body); Fvector local; inverse.transform_tiny(local,palm);
    return _abs(local.x)<.27f && local.y>-.48f && local.y<-.04f && local.z>-.08f && local.z<.34f;
}
inline bool torchTempleZone(const Fmatrix& camera,const Fvector& palm) {
    Fmatrix frame,inverse; if(!headGestureFrame(camera,frame)) return false;
    inverse.invert(frame); Fvector local; inverse.transform_tiny(local,palm);
    return copvr::templeVolume(local.x,local.y,local.z);
}

struct RigSlotCfg {
    Fvector pos;
    Fvector rot; // yaw, pitch, roll in degrees
    float size;
    float radius;
};
struct VrRigConfig {
    bool loaded=false;
    RigSlotCfg belt[BeltCount];
    RigSlotCfg weaponLeft;
    RigSlotCfg weaponRight;
    Fvector bodyOffset; // x, y, z offset relative to calibrated eye->head origin
    float bodyScale=0.95f;
    bool bodyVisible=false;
    VrRigConfig() {
        // Variant 1 + G1 Layout fallback in bodyFrame (+X right, +Y up, +Z forward from eyes):
        // Chest (center clear!): L=Detector + Q0(AI-2), R=Knife + Q1(Bandage) + Far-R Flank(G1 Grenade)
        // Waist belt: L-front(10h)=Smart Ammo Pouch, Center=Q2 & Q3, R-front(2h)=Bolt Pouch
        // Thighs: L(9h)=Binocular Case, R(3h)=3rd VR Pistol Holster
        belt[BeltDetector]  = { Fvector().set(-.13f, -.28f,  .18f), Fvector().set(180.f, -15.f,   0.f), .105f, .145f };
        belt[BeltKnife]     = { Fvector().set( .13f, -.28f,  .18f), Fvector().set(  0.f,  10.f, -15.f), .210f, .145f };
        belt[BeltGrenade]   = { Fvector().set( .22f, -.32f,  .12f), Fvector().set(  0.f,   8.f,   0.f), .095f, .120f };
        belt[BeltQuick0]    = { Fvector().set(-.12f, -.40f,  .18f), Fvector().set(  0.f,   8.f,   0.f), .095f, .100f };
        belt[BeltQuick1]    = { Fvector().set( .12f, -.40f,  .18f), Fvector().set(  0.f,   8.f,   0.f), .095f, .100f };
        belt[BeltAmmo]      = { Fvector().set(-.22f, -.54f,  .11f), Fvector().set( 66.f,   5.f,   0.f), .130f, .135f };
        belt[BeltQuick2]    = { Fvector().set(-.07f, -.54f,  .20f), Fvector().set(  0.f,   5.f,   0.f), .112f, .084f };
        belt[BeltQuick3]    = { Fvector().set( .07f, -.54f,  .20f), Fvector().set(  0.f,   5.f,   0.f), .112f, .084f };
        belt[BeltBolt]      = { Fvector().set( .22f, -.54f,  .11f), Fvector().set(-66.f,   5.f,   0.f), .105f, .135f };
        belt[BeltBinocular] = { Fvector().set(-.23f, -.70f,  .08f), Fvector().set( 68.f,   5.f,   0.f), .135f, .140f };
        belt[BeltHolster]   = { Fvector().set( .23f, -.70f,  .08f), Fvector().set(-68.f,   5.f,   0.f), .195f, .160f };
        weaponLeft          = { Fvector().set(-.23f, -.10f, -.16f), Fvector().set(155.f,  55.f, -18.f), .560f, .220f };
        weaponRight         = { Fvector().set( .23f, -.10f, -.16f), Fvector().set(-155.f, 55.f,  18.f), .560f, .220f };
        bodyOffset          = Fvector().set(0.f, -.04f, -.10f);
    }
};
inline VrRigConfig& vrRigConfig() { static VrRigConfig cfg; return cfg; }
inline void loadCustomRig() {
    auto& cfg=vrRigConfig();
    if(cfg.loaded) return;
    cfg.loaded=true;
    string_path path; FS.update_path(path,"$game_config$","copvr_rig.ltx");
    if(!FS.exist(path)) return;
    CInifile ini(path);
    if(!ini.section_exist("vr_rig")) return;
    auto readSlot=[&](const char* prefix,RigSlotCfg& s) {
        string64 k;
        xr_sprintf(k,"%s_pos",prefix);    if(ini.line_exist("vr_rig",k)) s.pos=ini.r_fvector3("vr_rig",k);
        xr_sprintf(k,"%s_rot",prefix);    if(ini.line_exist("vr_rig",k)) s.rot=ini.r_fvector3("vr_rig",k);
        xr_sprintf(k,"%s_size",prefix);   if(ini.line_exist("vr_rig",k)) s.size=ini.r_float("vr_rig",k);
        xr_sprintf(k,"%s_radius",prefix); if(ini.line_exist("vr_rig",k)) s.radius=ini.r_float("vr_rig",k);
    };
    readSlot("grenade",      cfg.belt[BeltGrenade]);
    readSlot("detector",     cfg.belt[BeltDetector]);
    readSlot("binocular",    cfg.belt[BeltBinocular]);
    readSlot("quick0",       cfg.belt[BeltQuick0]);
    readSlot("quick1",       cfg.belt[BeltQuick1]);
    readSlot("quick2",       cfg.belt[BeltQuick2]);
    readSlot("quick3",       cfg.belt[BeltQuick3]);
    readSlot("ammo",         cfg.belt[BeltAmmo]);
    readSlot("knife",        cfg.belt[BeltKnife]);
    readSlot("bolt",         cfg.belt[BeltBolt]);
    readSlot("holster",      cfg.belt[BeltHolster]);
    readSlot("weapon_left",  cfg.weaponLeft);
    readSlot("weapon_right", cfg.weaponRight);
    if(ini.line_exist("vr_rig","body_offset"))  cfg.bodyOffset=ini.r_fvector3("vr_rig","body_offset");
    if(ini.line_exist("vr_rig","body_scale"))   cfg.bodyScale=ini.r_float("vr_rig","body_scale");
    if(ini.line_exist("vr_rig","body_visible")) cfg.bodyVisible=ini.r_bool("vr_rig","body_visible");
    Msg("* CoPVR: loaded custom 3D VR rig from %s",path);
}

// Unified 3D Body Rig anchors in bodyFrame (+X right, +Y up, +Z forward from eye level).
inline Fvector beltAnchor(int index) {
    loadCustomRig();
    if(index>=0&&index<BeltCount) return equipmentPoint(vrRigConfig().belt[index].pos);
    return Fvector().set(0.f,-.45f,.18f);
}
inline float beltGrabRadius(int index) {
    loadCustomRig();
    if(index>=0&&index<BeltCount) return vrRigConfig().belt[index].radius;
    return .11f;
}
// Bone-locked, OGF-surface-snapped world mount pose for EVERY Variant 1 + G1 slot!
// Guarantees 1:1 alignment between rendered 3D pouches and physical VR grab hitboxes across all 13 suits.
inline Fmatrix beltMountWorldFrame(int index, const Fmatrix& body) {
    const auto& fb = fullBodyWristSync();
    Fmatrix f;
    const auto layout = equipmentLayout();
    if (fb.hasBodyHulls && (Device.dwFrame - fb.bodyFrameNum) <= 2 && layout.mount(fb,index,f))
        return f;
    // Clean fallback when 3D full-body is disabled
    loadCustomRig();
    const auto& s = (index >= 0 && index < BeltCount) ? vrRigConfig().belt[index] : vrRigConfig().belt[BeltQuick0];
    Fmatrix loc;
    loc.setHPB(deg2rad(layout.lateral(s.rot.x)), deg2rad(s.rot.y), deg2rad(layout.lateral(s.rot.z)));
    loc.c = equipmentPoint(s.pos);
    f.mul_43(body, loc);
    return f;
}
inline Fvector beltWorldPos(int index, const Fmatrix& body) {
    return beltMountWorldFrame(index, body).c;
}
// Variant 4A Smart Occlusion check: returns true if ANY tactical pouch, knife handle, chest armor, or Exo piston
// lies in front of the ray from eyePos -> targetPos, switching Casio Watch & PDA smoothly to per-pixel Z-buffer!
inline bool isPointOccludedByBodyRig(const Fvector& eyePos, const Fvector& targetPos, const Fmatrix& camera, int armSide = -1) {
    Fvector seg;
    seg.sub(targetPos, eyePos);
    const float dist = seg.magnitude();
    if (dist < 0.08f) return true;
    const float invLenSq = 1.f / (dist * dist);

    auto hitsInFront = [&](const Fvector& pt, float radius) -> bool {
        Fvector ap; ap.sub(pt, eyePos);
        const float t = ap.dotproduct(seg) * invLenSq;
        if (t < 0.03f || t > 0.99f) return false;
        Fvector closest; closest.mad(eyePos, seg, t);
        return closest.distance_to_sqr(pt) < (radius * radius);
    };

    Fmatrix body;
    if (bodyFrame(camera, body)) {
        const struct { int idx; float rad; float extraUp; } rigSpheres[] = {
            { BeltDetector,  0.100f, 0.030f },
            { BeltKnife,     0.098f, 0.000f },
            { BeltKnife,     0.090f, 0.130f }, // Knife hilt protruding cleanly above sheath!
            { BeltGrenade,   0.088f, -0.045f },
            { BeltQuick0,    0.098f, 0.000f },
            { BeltQuick1,    0.098f, 0.000f },
            { BeltAmmo,      0.112f, 0.024f },
            { BeltQuick2,    0.094f, 0.000f },
            { BeltQuick3,    0.094f, 0.000f },
            { BeltBolt,      0.102f, 0.018f },
        };
        for (const auto& sp : rigSpheres) {
            const Fmatrix mf = beltMountWorldFrame(sp.idx, body);
            Fvector c = mf.c;
            if (fabsf(sp.extraUp) > 1e-4f) c.mad(mf.j, sp.extraUp);
            if (hitsInFront(c, sp.rad)) return true;
        }
    }

    const auto& fb = fullBodyWristSync();
    if (fb.hasBodyHulls && (Device.dwFrame - fb.bodyFrameNum) <= 2) {
        // Upper chest armor block (prevents watch/PDA bleeding through chest plate when arms rest across torso)
        Fmatrix chestMid;
        if (fb.evalChestFrame(0.55f, 0.f, -0.04f, chestMid) && hitsInFront(chestMid.c, 0.155f)) return true;
        if (fb.evalChestFrame(0.25f, 0.f, -0.04f, chestMid) && hitsInFront(chestMid.c, 0.145f)) return true;
    }
    // On Exoskeleton, check dorsal hydraulic rod & metal wrist cuff clamp on the same forearm!
    if (armSide >= 0 && armSide <= 1 && fb.isExoSuit && fb.valid[armSide] && (Device.dwFrame - fb.frame[armSide]) <= 2) {
        const float L = _max(0.14f, fb.sleeveLen[armSide]);
        for (float tBar : { 0.45f, 0.68f, 0.90f }) {
            Fvector barLoc; barLoc.set(0.f, 0.f, 0.f);
            barLoc.mad(fb.sleeveAxZ[armSide], tBar * L);
            barLoc.mad(fb.sleeveAxX[armSide], 0.072f); // Dorsal hydraulic rod outside inner sleeve
            Fvector barW; fb.forearmBoneWorld[armSide].transform_tiny(barW, barLoc);
            if (hitsInFront(barW, 0.048f)) return true;
        }
    }
    return false;
}
inline Fvector holsterSlotAnchor(CInventoryItem* /*item*/,u16 slot) {
    loadCustomRig();
    return equipmentPoint((slot==INV_SLOT_2)?vrRigConfig().weaponLeft.pos:vrRigConfig().weaponRight.pos);
}
inline float beltReach(const Fvector& palm,int index) {
    const float r=_max(.05f,beltGrabRadius(index));
    return palm.distance_to(beltAnchor(index))/r;
}
inline u16 beltNativeSlot(int index) {
    if(index==BeltGrenade) return GRENADE_SLOT;
    const u16 slots[]={KNIFE_SLOT,BINOCULAR_SLOT,DETECTOR_SLOT,BOLT_SLOT};
    return index>=0&&index<4?slots[index]:NO_ACTIVE_SLOT;
}
struct BeltHand { bool armed=false,held=false,returning=false,overPort=false; int index=-1; u16 item=u16(-1),weapon=u16(-1); Fmatrix pose,reloadOffset;shared_str reloadProfile;bool reloadLauncher=false; };
struct BodyEquipmentState {
    bool entered=false;
    u32 chestPress[2]{},backPress[2]{},templePress[2]{};
    bool templePending[2]{},templeLong[2]{};
    int primeGrenadeHand=-1;
    BeltHand hands[2]; int hover[2]{-1,-1};
    u32 nextAction[2]{},nextHoverPulse[2]{}; u16 pendingSlot=NO_ACTIVE_SLOT; int pendingHand=1; u32 pendingUntil=0;
    int quickRequest[2]{-1,-1};
    // 3rd VR Pistol Holster slot (right thigh) — 100% save-safe alongside both long-gun shoulder slots!
    u16 holsterPistolId=u16(-1);
    u16 holsterSwapWeaponId=u16(-1);
    u16 holsterSwapSlot=NO_ACTIVE_SLOT;
};
inline BodyEquipmentState& bodyEquipmentState() { static BodyEquipmentState value; return value; }
inline void resetBodyEquipment() { bodyEquipmentState()=BodyEquipmentState{}; }

// Resolve which pistol belongs to the right-thigh VR holster (prefers ruck pistols when both main slots hold long guns,
// or adopts an equipped Slot 2/3 pistol so pistols ALWAYS live on your right thigh instead of behind your shoulder!)
inline CWeaponPistol* resolveHolsterPistol(CActor& actor) {
    auto& st = bodyEquipmentState();
    auto findOwnedPistol = [&](u16 id) -> CWeaponPistol* {
        if (id == u16(-1) || !g_pGameLevel) return nullptr;
        auto* obj = Level().Objects.net_Find(id);
        if (!obj || obj->getDestroy() || obj->H_Parent() != &actor) return nullptr;
        return smart_cast<CWeaponPistol*>(obj);
    };
    if (auto* p = findOwnedPistol(st.holsterPistolId)) return p;
    st.holsterPistolId = u16(-1);
    // 1. Prefer a pistol in ruck (so 2 rifles in Slot 2 & Slot 3 stay untouched!)
    for (auto* it : actor.inventory().m_ruck) {
        if (auto* p = smart_cast<CWeaponPistol*>(it)) {
            st.holsterPistolId = p->ID();
            return p;
        }
    }
    // 2. Otherwise adopt a pistol from Slot 2 or Slot 3 so early-game PM sits in the thigh holster
    for (u16 sl : { u16(INV_SLOT_2), u16(INV_SLOT_3) }) {
        if (auto* p = smart_cast<CWeaponPistol*>(actor.inventory().ItemFromSlot(sl))) {
            st.holsterPistolId = p->ID();
            return p;
        }
    }
    return nullptr;
}

// Restore a long gun that was temporarily moved to ruck while drawing the 3rd-slot holstered pistol
inline void restoreHolsterSwappedRifle(CActor& actor) {
    auto& st = bodyEquipmentState();
    if (st.holsterSwapWeaponId == u16(-1) || st.holsterSwapSlot == NO_ACTIVE_SLOT || !g_pGameLevel) return;
    auto* rifleObj = Level().Objects.net_Find(st.holsterSwapWeaponId);
    auto* rifle = smart_cast<CInventoryItem*>(rifleObj);
    const u16 swapSlot = st.holsterSwapSlot;
    st.holsterSwapWeaponId = u16(-1);
    st.holsterSwapSlot = NO_ACTIVE_SLOT;
    if (!rifle || rifle->object().getDestroy() || rifle->object().H_Parent() != &actor) return;
    if (auto* cur = actor.inventory().ItemFromSlot(swapSlot)) {
        if (cur != rifle) {
            if (actor.inventory().GetActiveSlot() == swapSlot) actor.inventory().Activate(NO_ACTIVE_SLOT);
            actor.inventory().Ruck(cur);
        }
    }
    actor.inventory().Slot(swapSlot, rifle, true);
}

// Resolve which long gun should appear on a given shoulder slot (excludes the holstered pistol,
// and keeps a temporarily swapped-out rifle visibly slung on its shoulder!)
inline CInventoryItem* shoulderSlotWeapon(CActor& actor, u16 slot) {
    const auto& st = bodyEquipmentState();
    auto* pistol = resolveHolsterPistol(actor);
    if (st.holsterSwapWeaponId != u16(-1) && st.holsterSwapSlot == slot && g_pGameLevel) {
        auto* swapped = smart_cast<CInventoryItem*>(Level().Objects.net_Find(st.holsterSwapWeaponId));
        if (swapped && !swapped->object().getDestroy() && swapped->object().H_Parent() == &actor) return swapped;
    }
    auto* item = actor.inventory().ItemFromSlot(slot);
    if (!item || (pistol && item == static_cast<CInventoryItem*>(pistol))) return nullptr;
    return item;
}

struct QuickProxy : copvr::QuickReturn {
    u16 id=u16(-1);
    Fmatrix pose{},heldTransform{};
    Fvector previous{};
    NativeDiscardedPhysicsHandle physics;
    copvr::ReleaseMotion fallback;
    bool customVisual=false;
};
inline auto& quickProxies() { static QuickProxy slots[4]; return slots; }
inline QuickProxy* quickProxy(u16 id) {
    if(id!=u16(-1)) for(auto& q:quickProxies()) if(q.busy() && q.id==id) return &q;
    return nullptr;
}
inline CInventoryItem* quickOwned(CActor& actor,const QuickProxy& q) {
    if(!q.busy()) return nullptr;
    auto* item=smart_cast<CInventoryItem*>(Level().Objects.net_Find(q.id));
    return item && item->object().H_Parent()==&actor && !item->object().getDestroy() &&
        item->Useful() && item->object().Visual()?item:nullptr;
}
inline CInventoryItem* beltItem(CActor& actor,int index) {
    if(index<0||index>=BeltCount) return nullptr;
    if(index==BeltHolster) return resolveHolsterPistol(actor);
    if(index<4||index==BeltGrenade) return actor.inventory().ItemFromSlot(beltNativeSlot(index));
    if(index==BeltAmmo) {
        auto weapon=smart_cast<CWeapon*>(actor.inventory().ActiveItem());
        if(!weapon||weapon->IsPending()||weapon->m_ammoTypes.empty()) return nullptr;
        if(auto gl=smart_cast<CWeaponMagazinedWGrenade*>(weapon);gl&&!gl->m_bGrenadeMode&&launcherProfile(gl).size()) {
            for(const auto& section:gl->m_ammoTypes2) {
                auto item=actor.inventory().GetAny(section.c_str());
                auto ammo=smart_cast<CWeaponAmmo*>(item);
                if(ammo&&ammo->m_boxCurr)return item;
            }
            return nullptr;
        }
        const auto type=weapon->m_set_next_ammoType_on_reload<weapon->m_ammoTypes.size()?weapon->m_set_next_ammoType_on_reload:weapon->GetAmmoType();
        if(type<weapon->m_ammoTypes.size()) {
            auto item=actor.inventory().GetAny(weapon->m_ammoTypes[type].c_str());
            auto ammo=smart_cast<CWeaponAmmo*>(item);
            if(ammo&&ammo->m_boxCurr) return item;
        }
        // Fallback to any compatible ammo type in inventory (e.g. buckshot ran out -> slugs/darts)
        for(u8 i=0;i<u8(weapon->m_ammoTypes.size());++i) {
            if(i==type) continue;
            auto item=actor.inventory().GetAny(weapon->m_ammoTypes[i].c_str());
            auto ammo=smart_cast<CWeaponAmmo*>(item);
            if(ammo&&ammo->m_boxCurr) return item;
        }
        return nullptr;
    }
    const int slot=index-BeltQuick0;
    const auto name=g_quick_use_slots[slot];
    if(!name[0] || quickProxies()[slot].busy()) return nullptr;
    // Two slots may point at the same stack. Never hand out a reserved ID twice.
    for(const auto* items:{&actor.inventory().m_belt,&actor.inventory().m_ruck})
        for(auto* item:*items)
            if(!xr_strcmp(item->object().cNameSect(),name) && item->Useful() &&
                !item->object().getDestroy() && !quickProxy(item->object().ID())) return item;
    return nullptr;
}
inline bool beltHandBusy(int side) { return bodyEquipmentState().hands[side].index==BeltAmmo; }
inline bool ammoProxyAtWeapon(CActor& actor,const Fvector& grip,u16 id) {
    auto weapon=smart_cast<CWeapon*>(actor.inventory().ActiveItem());
    auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
    if(!weapon||weapon->ID()!=id||weapon->IsPending()||!hud||hud->m_parent_hud_item!=weapon||!gripProfile().valid) return false;
    Fvector local,port;
    if(auto gl=smart_cast<CWeaponMagazinedWGrenade*>(weapon);gl&&launcherProfile(weapon).size()) {
        if((gl->m_bGrenadeMode?gl->GetAmmoElapsed()!=0:!gl->m_magazine2.empty())||!launcherPort(weapon,local,port))return false;
        interactionZones()[secondaryHand()].reload=true;interactionZones()[secondaryHand()].port=port;
        return grip.distance_to(port)<.075f;
    }
    if(auto gun=weapon->cast_weapon_magazined())if(gun->VRInternalKind()) {
        int chamber;return internalRoundAtWeapon(actor,grip,id,chamber);
    }
    if(auto gun=weapon->cast_weapon_magazined()) if(gun->VRPhysicalMagazine()) {
        if(gun->VRMagazinePresent()||!magazinePort(weapon,local,port)) return false;
        interactionZones()[secondaryHand()].reload=true; interactionZones()[secondaryHand()].port=port;
        return grip.distance_to(port)<.095f;
    }
    local=copvr::weaponLocalPoint(gripProfile().right,gripProfile().modelMirrored);
    Fvector offset; offset.set(0,-.07f,.05f);
    if(pSettings->line_exist(weapon->cNameSect(),"copvr_reload_offset")) offset=pSettings->r_fvector3(weapon->cNameSect(),"copvr_reload_offset");
    local.add(offset); hud->m_item_transform.transform_tiny(port,local);
    interactionZones()[secondaryHand()].reload=true; interactionZones()[secondaryHand()].port=port;
    return grip.distance_to(port)<copvr::reloadRadius;
}
inline Fmatrix bodyMountedPose(const Fmatrix& body,const RigSlotCfg& slotCfg) {
    Fmatrix local;
    local.setHPB(deg2rad(slotCfg.rot.x),deg2rad(slotCfg.rot.y),deg2rad(slotCfg.rot.z));
    local.c=slotCfg.pos;
    Fmatrix world; world.mul_43(body,local);
    return world;
}

// Rendering and the return animation must agree on the final body mount.
inline Fmatrix shoulderMount(const Fmatrix& body,u16 wSlot) {
    const auto& fb=fullBodyWristSync();
    const bool bodyLive=fb.hasBodyHulls && Device.dwFrame-fb.bodyFrameNum<=2;
    const auto& cfg=vrRigConfig();
    const auto& s=wSlot==INV_SLOT_2?cfg.weaponLeft:cfg.weaponRight;
    const float sSign = equipmentLayout().lateral(wSlot == INV_SLOT_2 ? 1.f : -1.f); // +1 = left shoulder, -1 = right shoulder
    Fmatrix wPose;
    Fmatrix backFrame;
    if (bodyLive && fb.evalChestFrame(0.36f, PI, 0.058f, backFrame)) {
        // In backFrame (ang=PI): +i = char LEFT, +j = UP along spine, +k = BACKWARD away from back!
        Fvector wpnK;
        wpnK.set(0.f, 0.f, 0.f);
        wpnK.mad(backFrame.i, -sSign * 0.36f); // muzzle angled down & across back
        wpnK.mad(backFrame.j, -0.93f);
        wpnK.mad(backFrame.k, -0.06f);         // buttstock (-wpnK) tilts +k BACKWARD away from head!
        wpnK.normalize_safe();
        Fvector wpnJ;
        wpnJ.set(0.f, 0.f, 0.f);
        wpnJ.mad(backFrame.i, sSign * 0.90f);  // scope/sights point sideways & back, flat against torso
        wpnJ.mad(backFrame.k, 0.36f);
        wpnJ.mad(wpnK, -wpnJ.dotproduct(wpnK));
        wpnJ.normalize_safe();
        Fvector wpnI;
        wpnI.crossproduct(wpnJ, wpnK);
        wpnI.normalize_safe();
        Fvector wPos = backFrame.c;
        wPos.mad(backFrame.i, sSign * 0.085f);
        wPos.mad(backFrame.j, -0.055f);
        wPos.mad(backFrame.k, (wSlot == INV_SLOT_2) ? 0.014f : 0.036f); // stagger depth so crossed rifles never z-fight!
        wPose.set(wpnI, wpnJ, wpnK, wPos);
    } else {
        // Fallback when full-body is off: tuck cleanly behind back (never next to temples)
        RigSlotCfg tucked = s;
        tucked.pos.set(-sSign * 0.14f, -0.38f, -0.32f);
        tucked.rot.set(sSign * 168.f, 82.f, -sSign * 14.f);
        wPose = bodyMountedPose(body, tucked);
    }
    return wPose;
}
inline Fmatrix holsterPose(const Fmatrix& holsterMount) {
    Fmatrix rotPm; rotPm.identity();
    // Reverse the tangent and width together to keep the holstered pose a proper rotation.
    const float sign=equipmentLayout().lateral(1.f);
    rotPm.i.set( 0.f,  0.f, sign);
    rotPm.j.set(-sign, 0.f, 0.f);
    rotPm.k.set( 0.f, -1.f, 0.f);
    Fmatrix pose; pose.mul_43(holsterMount,rotPm);
    return pose;
}

inline void animateReturn(WeaponHold& hold,const Fmatrix& body,u16 slot) {
    const float t=hold.input.returnProgress();
    const Fmatrix mount=hold.toHolster?holsterPose(beltMountWorldFrame(BeltHolster,body)):shoulderMount(body,slot);
    // Move the visual centre along a curved path outside the torso. Rotate
    // around that centre so a distant model origin cannot swing past the eyes.
    Fvector start; hold.returnStart.transform_tiny(start,hold.localCenter);
    Fvector center; center.lerp(start,mount.c,t);
    const float arc=4.f*t*(1.f-t);
    const float side=equipmentLayout().lateral(hold.toHolster || slot==INV_SLOT_3?1.f:-1.f);
    center.mad(body.i,side*arc*(hold.toHolster?.16f:.49f));
    center.mad(body.j,arc*(hold.toHolster?.10f:.20f));
    Fquaternion a,b,q;
    a.set(hold.returnStart); b.set(mount); q.slerp(a,b,t);
    hold.world.rotation(q);
    Fvector offset; hold.world.transform_dir(offset,hold.localCenter);
    hold.world.c.sub(center,offset);
}

inline bool updateBodyEquipment(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,bool allowed,bool secondaryActive) {
    loadCustomZones();
    auto& state=bodyEquipmentState(); Fmatrix body,chest;
    if(!allowed||!bodyFrame(camera,body)||!chestFrame(camera,chest)) {
        for(int side=0;side<2;++side) {
            const auto& h=state.hands[side];
            if(h.index==BeltAmmo) { occupiedHands()[side]=false; heldObjectRadius()[side]=0; }
            if((h.index>=0&&h.index<4)||h.index==BeltGrenade) {
                if(h.index==BeltDetector) { if(auto detector=smart_cast<CCustomDetector*>(actor.inventory().ItemFromSlot(DETECTOR_SLOT))) detector->HideDetector(true); }
                else if(actor.inventory().GetActiveSlot()==beltNativeSlot(h.index)) actor.inventory().Activate(NO_ACTIVE_SLOT);
            }
        }
        resetBodyEquipment(); return false;
    }
    bool changed=false;
    // Complete a queued return even if the releasing hand is now out of view.
    // Leave an already requested slot change alone, and retry busy animations.
    auto& inv=actor.inventory();
    const auto slot=inv.GetActiveSlot();
    // A real drop frees the borrowed slot asynchronously. Restore its
    // displaced occupant once the dropped pistol has actually left it.
    if(state.holsterSwapSlot!=NO_ACTIVE_SLOT && !inv.ItemFromSlot(state.holsterSwapSlot) &&
        state.holsterSwapSlot!=slot && state.holsterSwapSlot!=inv.GetNextActiveSlot())
        restoreHolsterSwappedRifle(actor);
    if(weaponHold().input.phase==copvr::HeldItem::Stowing && inv.GetNextActiveSlot()==slot &&
        (slot==INV_SLOT_2 || slot==INV_SLOT_3)) {
        auto* active=smart_cast<CWeapon*>(inv.ActiveItem());
        if(active && active==weaponHold().weapon) {
            auto& hold=weaponHold();
            if(hold.placed) animateReturn(hold,body,slot);
            const bool charging=active->HudSection()=="wpn_gauss_hud" &&
                active->GetState()==CWeapon::eFire && active->GetNextState()==CWeapon::eFire;
            if((!hold.placed || hold.input.returnProgress()>=1.f) && (!active->IsPending() || charging)) {
                auto* pistol=smart_cast<CWeaponPistol*>(active);
                if(pistol && weaponHold().placed) {
                    // Holster intent is determined where Grip was released.
                    if(weaponHold().releasePalm.distance_to(beltWorldPos(BeltHolster,body))<=.20f) state.holsterPistolId=pistol->ID();
                }
                inv.Action(kWPN_FIRE,CMD_STOP);
                inv.Activate(NO_ACTIVE_SLOT);
                if(pistol && state.holsterSwapWeaponId!=u16(-1) && slot==state.holsterSwapSlot)
                    restoreHolsterSwappedRifle(actor);
                resetSupportGrip();
                pulse(primaryHand(),.25f,25);
                changed=true;
            }
        }
    }
    if(!state.entered) {
        state.entered=true;
    }
    if(state.pendingSlot!=NO_ACTIVE_SLOT) {
        if(actor.inventory().GetActiveSlot()==state.pendingSlot) {
            if(primaryHand()!=state.pendingHand&&state.hands[state.pendingHand].index==BeltDetector) {
                auto& newSec=state.hands[1-state.pendingHand];
                newSec.index=BeltDetector; newSec.returning=state.hands[state.pendingHand].returning;
                state.hands[state.pendingHand].index=-1; state.hands[state.pendingHand].returning=false;
            }
            primaryHand()=state.pendingHand; resetSupportGrip(); changed=true;
            pulse(state.pendingHand,.25f,30); state.pendingSlot=NO_ACTIVE_SLOT;
        } else if(Device.dwTimeGlobal>state.pendingUntil||actor.inventory().GetNextActiveSlot()!=state.pendingSlot) {
            if(state.pendingSlot==GRENADE_SLOT) {
                state.primeGrenadeHand=-1;
                if(state.hands[state.pendingHand].index==BeltGrenade) state.hands[state.pendingHand].index=-1;
            }
            state.pendingSlot=NO_ACTIVE_SLOT;
        }
    }
    Fmatrix inverse,chestInverse; inverse.invert(body);chestInverse.invert(chest);
    for(int side=0;side<2;++side) {
        auto& h=state.hands[side]; Fmatrix aim; Fvector grip,local,chestLocal;
        if(!hand(controls,side,camera,aim,grip)) { state.templePending[side]=false; if(h.index==BeltAmmo) { occupiedHands()[side]=false;heldObjectRadius()[side]=0; } h=BeltHand{}; continue; }
        grip=trackedPalm(aim,grip,side);
        inverse.transform_tiny(local,grip);chestInverse.transform_tiny(chestLocal,grip); aim.c=grip;
        const float squeeze=controls.hands[side].squeeze;
        const bool released=h.held&&squeeze<.25f;
        bool pressed=h.armed&&squeeze>.7f;
        if(squeeze<.25f) h.armed=true;
        if(pressed) { h.armed=false; h.held=true; }
        if(released) { h.held=false; state.chestPress[side]=state.backPress[side]=0; }
        const bool templeAvailable=torchTempleZone(camera,grip)&&actor.inventory().ItemFromSlot(TORCH_SLOT)&&
            !(actor.inventory().ActiveItem()&&side==primaryHand())&&!(secondaryActive&&side==secondaryHand())&&
            !occupiedHands()[side]&&!claimedHands()[side]&&h.index!=BeltAmmo&&state.pendingSlot==NO_ACTIVE_SLOT;
        if(!templeAvailable)state.templePending[side]=false;
        if(h.index==BeltAmmo) {
            auto active=smart_cast<CWeapon*>(actor.inventory().ActiveItem());
            if(!active||active->ID()!=h.weapon||h.reloadLauncher!=(launcherProfile(active).size()!=0)) {
                h.index=-1;h.item=h.weapon=u16(-1);h.reloadProfile="";occupiedHands()[side]=false;heldObjectRadius()[side]=0;continue;
            }
            h.pose.mul_43(aim,h.reloadOffset);
            claimedHands()[side]=true; occupiedHands()[side]=true; heldObjectRadius()[side]=.05f;
            if(auto active=smart_cast<CWeaponMagazined*>(actor.inventory().ActiveItem()))
                if(launcherProfile(active).size())heldObjectRadius()[side]=.025f;
                else if(active->VRInternalKind())heldObjectRadius()[side]=active->VRInternalKind()==3?.055f:.012f;
            const bool over=ammoProxyAtWeapon(actor,grip,h.weapon);
            if(over&&!h.overPort) pulse(side,.15f,20);
            h.overPort=over;
            auto gun=smart_cast<CWeaponMagazined*>(actor.inventory().ActiveItem());
            const bool physical=!h.reloadLauncher&&gun&&gun->ID()==h.weapon&&gun->VRPhysicalMagazine();
            const bool internalGun=gun&&gun->ID()==h.weapon&&gun->VRInternalKind()!=0;
            bool inserted=false;
            // A fresh magazine or shotgun shell/internal round seats on contact, without waiting for release.
            if(h.reloadLauncher&&over&&squeeze>.25f&&gun) {
                auto gl=smart_cast<CWeaponMagazinedWGrenade*>(gun);
                if(gl&&!gl->m_bGrenadeMode) {
                    auto ammo=smart_cast<CWeaponAmmo*>(Level().Objects.net_Find(h.item));
                    inserted=gl->VRLoadGrenadeRound(ammo);
                    if(inserted){moduleSelection().clear();pulse(side,.45f,45);changed=true;}
                }
            } else if(physical&&over&&squeeze>.25f) {
                actor.inventory().Action(kWPN_FIRE,CMD_STOP);
                inserted=gun->VRInsertMagazine();
                if(inserted) { pulse(side,.45f,45); changed=true; Msg("* CoPVR: magazine inserted weapon=%u; manual rack=%d",gun->ID(),gun->VRRequiresManualRack()?1:0); }
            } else if(internalGun&&over&&squeeze>.25f) {
                int chamber;
                if(internalRoundAtWeapon(actor,grip,h.weapon,chamber)) {
                    auto ammo=smart_cast<CWeaponAmmo*>(Level().Objects.net_Find(h.item));
                    actor.inventory().Action(kWPN_FIRE,CMD_STOP);
                    inserted=gun->VRLoadInternalRound(ammo,chamber);
                    if(inserted) { pulse(side,.38f,32); changed=true; }
                }
            }
            if(released||inserted) {
                if(over&&!physical&&!inserted) {
                    if(auto gl=smart_cast<CWeaponMagazinedWGrenade*>(gun);gl&&gl->ID()==h.weapon&&launcherProfile(gl).size()) {
                        auto ammo=smart_cast<CWeaponAmmo*>(Level().Objects.net_Find(h.item));
                        if(gl->VRLoadGrenadeRound(ammo)){moduleSelection().clear();pulse(side,.45f,45);changed=true;}
                    } else if(gun&&gun->ID()==h.weapon&&gun->VRInternalKind()) {
                        int chamber;if(internalRoundAtWeapon(actor,grip,h.weapon,chamber)) {
                            auto ammo=smart_cast<CWeaponAmmo*>(Level().Objects.net_Find(h.item));
                            if(gun->VRLoadInternalRound(ammo,chamber)){pulse(side,.35f,30);changed=true;}
                        }
                    } else {
                        actor.inventory().Action(kWPN_FIRE,CMD_STOP);
                        actor.inventory().Action(kWPN_RELOAD,CMD_START);pulse(side,.25f,25);changed=true;
                    }
                }
                h.index=-1; h.item=h.weapon=u16(-1); h.overPort=false; occupiedHands()[side]=false; heldObjectRadius()[side]=0.f;
            }
            continue;
        }
        if(h.index==BeltDetector) {
            if(released||(!h.held&&squeeze<.25f)) h.returning=true;
            auto detector=smart_cast<CCustomDetector*>(actor.inventory().ItemFromSlot(DETECTOR_SLOT));
            if(!detector||detector->GetState()==CCustomDetector::eHidden) {
                if(h.returning) { h.index=-1; h.returning=false; }
            } else if(h.returning) {
                if(detector->GetState()==CCustomDetector::eIdle) {
                    detector->HideDetector(true);
                }
                if(detector->GetState()==CCustomDetector::eHiding||detector->GetState()==CCustomDetector::eHidden) {
                    h.index=-1; h.returning=false; pulse(side,.15f,20); changed=true;
                }
            }
        } else if(h.index==BeltKnife||h.index==BeltBinocular||h.index==BeltBolt||h.index==BeltGrenade) {
            const u16 slot=beltNativeSlot(h.index);
            const bool slotStillMine=(state.pendingSlot==slot)||(actor.inventory().GetActiveSlot()==slot)||(actor.inventory().GetNextActiveSlot()==slot);
            if(!slotStillMine) {
                // Item was replaced by another slot (e.g. grabbing Bolt while holding Grenade or vice versa),
                // thrown, or stowed: immediately free the hand state so the item reappears on chest/belt!
                if(h.index==BeltGrenade&&state.primeGrenadeHand==side) state.primeGrenadeHand=-1;
                h.index=-1; h.returning=false;
            } else if(h.index==BeltKnife||h.index==BeltBinocular) {
                if(released) h.returning=true;
                if(h.returning&&state.pendingSlot!=slot) {
                    auto item=actor.inventory().ItemFromSlot(slot);
                    auto hud=item?item->cast_hud_item():nullptr;
                    if(!hud||!hud->IsPending()) {
                        if(actor.inventory().GetActiveSlot()==slot) actor.inventory().Activate(NO_ACTIVE_SLOT);
                        h.index=-1; h.returning=false; pulse(side,.15f,20); changed=true;
                    }
                }
            }
        }
        // A held item passing through another anchor can never replace it.
        const bool main=actor.inventory().ActiveItem()&&side==primaryHand();
        const bool secondary=secondaryActive&&side==secondaryHand();
        if(weaponHold().detached() && (main || (side==secondaryHand() && weaponHold().supported()))) {
            state.hover[side]=-1;
            continue;
        }
        if(main) {
            const u16 ownSlot=actor.inventory().GetActiveSlot();
            auto activePistol=smart_cast<CWeaponPistol*>(actor.inventory().ActiveItem());
            if(ownSlot==INV_SLOT_2||ownSlot==INV_SLOT_3) {
                interactionZones()[side].holster=true;
                interactionZones()[side].holsterPoint=grip;
            }
            const bool atPistolHolster=activePistol && (grip.distance_to(beltWorldPos(BeltHolster,body)) <= 0.20f);
            int target=-1;
            if(atPistolHolster) target=BeltHolster;
            else if((ownSlot==INV_SLOT_2||ownSlot==INV_SLOT_3)&&headWeaponZone(camera,grip,true)) target=BeltCount+ownSlot;
            if(target>=0&&state.hover[side]!=target) pulse(side,.18f,25);
            state.hover[side]=target; continue;
        }
        // Self-healing failsafe for an active Detector in the secondary hand:
        // If another item grab, hand swap, or animation overlap ever desynced h.index from BeltDetector,
        // automatically re-sync it so releasing Grip (or pressing Grip near chest) ALWAYS stows the detector!
        if(secondary) {
            auto detector=smart_cast<CCustomDetector*>(actor.inventory().ItemFromSlot(DETECTOR_SLOT));
            if(detector&&(detector->IsWorking()||detector->GetState()!=CCustomDetector::eHidden)) {
                auto& otherH=state.hands[1-side];
                if(otherH.index==BeltDetector) {
                    h.index=BeltDetector; h.returning=otherH.returning;
                    otherH.index=-1; otherH.returning=false;
                } else if(h.index!=BeltDetector) {
                    h.index=BeltDetector;
                    h.returning=(squeeze<.25f);
                    if(squeeze>=.25f) h.held=true;
                }
                if(pressed&&(grip.distance_to(beltWorldPos(BeltDetector,body))<=.18f||inventoryStowZone(camera,grip))) {
                    h.returning=true;
                }
                if(h.returning&&detector->GetState()==CCustomDetector::eIdle) {
                    detector->HideDetector(true);
                    if(detector->GetState()==CCustomDetector::eHiding||detector->GetState()==CCustomDetector::eHidden) {
                        h.index=-1; h.returning=false; pulse(side,.15f,20); changed=true;
                    }
                }
            }
            state.hover[side]=-1; continue;
        }
        if(occupiedHands()[side]||claimedHands()[side]||h.index==BeltAmmo||state.pendingSlot!=NO_ACTIVE_SLOT) { state.hover[side]=-1; continue; }
        // Close side-of-head gesture takes priority over the broad rear rack.
        if(templeAvailable) {
            if(pressed&&Device.dwTimeGlobal>=state.nextAction[side]) {
                state.templePress[side]=Device.dwTimeGlobal;
                state.templePending[side]=true;state.templeLong[side]=false;
            }
            if(state.templePending[side]) {
                if(!state.templeLong[side]&&squeeze>=.25f&&Device.dwTimeGlobal-state.templePress[side]>=650) {
                    actor.SwitchNightVision();state.templeLong[side]=true;
                    pulse(side,.65f,65);changed=true;
                }
                if(released) {
                    if(!state.templeLong[side]) {actor.SwitchTorch();pulse(side,.35f,40);changed=true;}
                    state.templePending[side]=false;state.nextAction[side]=Device.dwTimeGlobal+250;
                }
            }
            state.hover[side]=-1;continue;
        }
        // Unified Nearest-Visible-Item Body Rig selection (bone-locked 1:1 with rendered 3D pouches & holster!)
        auto reloadWeapon=smart_cast<CWeapon*>(actor.inventory().ActiveItem());
        const bool firearmActive=reloadWeapon&&(actor.inventory().GetActiveSlot()==INV_SLOT_2||actor.inventory().GetActiveSlot()==INV_SLOT_3);
        const bool ammoReady=side==secondaryHand()&&firearmActive&&!detachedMagazines()[side].held&&beltItem(actor,BeltAmmo)!=nullptr;

        int selected=-1;
        float bestDist=1e9f;
        bool available[BeltCount]{};

        auto considerSlot=[&](int idx,bool canUse) {
            if(!canUse) return;
            const Fmatrix mf=beltMountWorldFrame(idx,body);
            Fvector grabPt=mf.c;
            // Nudge upper-chest Detector & Knife grab targets slightly outward (+3.5cm) toward the reaching hand
            // so the player never has to press the controller against their chest/HMD to grab them!
            if(idx==BeltDetector||idx==BeltKnife) grabPt.mad(mf.k, 0.035f);
            float dist=grip.distance_to(grabPt);
            if(idx==BeltKnife) {
                Fvector hiltPt=grabPt; hiltPt.mad(mf.j, 0.075f);
                dist=_min(dist, grip.distance_to(hiltPt));
            }
            const float maxR=beltGrabRadius(idx);
            if(dist<=maxR) {
                available[idx]=true;
                const float norm=dist/maxR;
                if(norm<bestDist) { bestDist=norm; selected=idx; }
            }
        };

        auto isSlotBusyInOtherHand=[&](int idx) {
            for(const auto& other:state.hands) if(other.index==idx) return true;
            return false;
        };

        // Chest tools & flank grenade (G1)
        if(auto item=beltItem(actor,BeltGrenade))
            considerSlot(BeltGrenade,item!=actor.inventory().ActiveItem()&&!isSlotBusyInOtherHand(BeltGrenade));
        if(auto item=beltItem(actor,BeltDetector)) {
            auto det=smart_cast<CCustomDetector*>(item);
            considerSlot(BeltDetector,(!det||!det->IsWorking())&&!isSlotBusyInOtherHand(BeltDetector));
        }
        if(auto item=beltItem(actor,BeltKnife))
            considerSlot(BeltKnife,item!=actor.inventory().ActiveItem()&&!isSlotBusyInOtherHand(BeltKnife));

        // Chest (Q0/Q1) + Waist (Q2/Q3) quick slots (F1-F4)
        for(int q=0;q<4;++q) {
            const int idx=BeltQuick0+q;
            if(beltItem(actor,idx)) considerSlot(idx,true);
        }

        // Left-front waist smart ammo pouch (10 o'clock)
        considerSlot(BeltAmmo,ammoReady);

        // Right-front waist bolt pouch (2 o'clock)
        if(auto item=beltItem(actor,BeltBolt))
            considerSlot(BeltBolt,item!=actor.inventory().ActiveItem()&&!isSlotBusyInOtherHand(BeltBolt));

        // Left thigh binocular case (9 o'clock)
        if(auto item=beltItem(actor,BeltBinocular))
            considerSlot(BeltBinocular,item!=actor.inventory().ActiveItem()&&!isSlotBusyInOtherHand(BeltBinocular));

        // Right thigh 3rd-slot VR pistol holster (3 o'clock)
        if(auto pistol=resolveHolsterPistol(actor))
            considerSlot(BeltHolster, static_cast<CInventoryItem*>(pistol)!=actor.inventory().ActiveItem() && !isExtraWeapon(pistol));

        // Holstered long guns (Left shoulder Slot 2 & Right shoulder Slot 3 — excludes thigh-holstered pistol!)
        // Only engage shoulder weapon slots when NOT already hovering a chest/belt pouch (or hand is clearly behind shoulder plane),
        // so over-shoulder hitboxes NEVER steal grabs from upper-chest Detector or Knife!
        u16 weaponSlot = (selected < 0 || local.z < -0.06f) ? headWeaponSlot(actor,camera,grip,side) : NO_ACTIVE_SLOT;
        if(weaponSlot==NO_ACTIVE_SLOT) {
            if(selected < 0 || local.z < -0.06f) {
                for(u16 candSlot:{u16(INV_SLOT_2),u16(INV_SLOT_3)}) {
                    auto wItem=shoulderSlotWeapon(actor,candSlot);
                    if(!wItem||wItem==actor.inventory().ActiveItem()||isExtraWeapon(smart_cast<CWeapon*>(wItem))) continue;
                    const auto& wCfg=(candSlot==INV_SLOT_2)?vrRigConfig().weaponLeft:vrRigConfig().weaponRight;
                    const float r=_max(.12f,wCfg.radius);
                    const float d=local.distance_to(equipmentPoint(wCfg.pos));
                    if(d<=r&&(selected<0||(d/r)<bestDist)) {
                        weaponSlot=candSlot; selected=-1; bestDist=d/r;
                    }
                }
            }
        } else {
            selected=-1; bestDist=0.f;
        }

        const bool auxBoltChord=pressed&&selected==BeltAmmo&&controls.hands[side].trigger>=.75f;
        if(auxBoltChord) { selected=BeltBolt; }
        if(pressed&&(selected>=0||weaponSlot!=NO_ACTIVE_SLOT)) claimedHands()[side]=true;

        int hover=selected>=0?selected:(weaponSlot!=NO_ACTIVE_SLOT?BeltCount+weaponSlot:-1);
        const int previous=state.hover[side];
        if(hover!=previous) {
            state.hover[side]=hover;
            if(hover>=0&&Device.dwTimeGlobal>=state.nextHoverPulse[side]) {
                pulse(side,.20f,28); state.nextHoverPulse[side]=Device.dwTimeGlobal+130;
            }
        }
        if(!pressed||Device.dwTimeGlobal<state.nextAction[side]) continue;
        if(selected==BeltHolster) {
            // Draw 3rd-slot pistol from right-thigh holster!
            auto* pistol=resolveHolsterPistol(actor);
            if(pistol) {
                auto& otherH=state.hands[1-side];
                if(otherH.index==BeltKnife||otherH.index==BeltBinocular||otherH.index==BeltBolt||otherH.index==BeltGrenade) {
                    otherH.index=-1; otherH.returning=false;
                }
                state.primeGrenadeHand=-1;
                u16 targetSlot=NO_ACTIVE_SLOT;
                if(actor.inventory().ItemFromSlot(INV_SLOT_2)==static_cast<CInventoryItem*>(pistol)) targetSlot=INV_SLOT_2;
                else if(actor.inventory().ItemFromSlot(INV_SLOT_3)==static_cast<CInventoryItem*>(pistol)) targetSlot=INV_SLOT_3;
                else {
                    // Pistol is in ruck: equip into empty main slot, or temporarily swap INV_SLOT_2 rifle to ruck!
                    if(!actor.inventory().ItemFromSlot(INV_SLOT_2)) targetSlot=INV_SLOT_2;
                    else if(!actor.inventory().ItemFromSlot(INV_SLOT_3)) targetSlot=INV_SLOT_3;
                    else {
                        targetSlot=INV_SLOT_2;
                        auto* displaced=actor.inventory().ItemFromSlot(INV_SLOT_2);
                        if(displaced && displaced!=static_cast<CInventoryItem*>(pistol)) {
                            if(actor.inventory().GetActiveSlot()==INV_SLOT_2) actor.inventory().Activate(NO_ACTIVE_SLOT);
                            state.holsterSwapWeaponId=displaced->object().ID();
                            state.holsterSwapSlot=INV_SLOT_2;
                            actor.inventory().Ruck(displaced);
                        }
                    }
                    actor.inventory().Slot(targetSlot, static_cast<CInventoryItem*>(pistol), true);
                }
                actor.inventory().Activate(targetSlot);
                state.pendingSlot=targetSlot; state.pendingHand=side; state.pendingUntil=Device.dwTimeGlobal+2500;
                h.index=-1; state.nextAction[side]=Device.dwTimeGlobal+400; pulse(side,.28f,30); changed=true;
            }
        } else if(selected>=BeltQuick0&&selected<=BeltQuick3) {
            state.quickRequest[side]=selected-BeltQuick0;
            state.nextAction[side]=Device.dwTimeGlobal+150; changed=true;
        } else if(selected==BeltAmmo) {
            auto weapon=smart_cast<CWeapon*>(actor.inventory().ActiveItem()); auto item=beltItem(actor,selected);
            if(weapon&&item) {
                if(!launcherProfile(weapon).size())for(u8 i=0;i<u8(weapon->m_ammoTypes.size());++i)
                    if(!xr_strcmp(item->object().cNameSect(),weapon->m_ammoTypes[i])) { weapon->m_set_next_ammoType_on_reload=i; break; }
                h.index=selected; h.item=item->object().ID(); h.weapon=weapon->ID(); h.reloadLauncher=launcherProfile(weapon).size()!=0;h.reloadProfile=magazineProfile(weapon);
                if(auto gun=weapon->cast_weapon_magazined();gun&&gun->VRInternalKind())h.reloadProfile=equipmentConfig()->r_string(gun->VRInternalProfile(),"round_profile");
                if(h.reloadLauncher)h.reloadProfile=equipmentConfig()->r_string(launcherProfile(weapon),"round_profile");
                h.reloadOffset=reloadObjectOffset(weapon,side); h.pose.mul_43(aim,h.reloadOffset); claimedHands()[side]=true; occupiedHands()[side]=true;
                auto* rGun=weapon->cast_weapon_magazined();
                const bool smallShell=(!h.reloadLauncher&&rGun&&(rGun->VRInternalKind()==1||rGun->VRInternalKind()==2||rGun->VRInternalKind()==4));
                heldObjectRadius()[side]=smallShell?.026f:.05f; pulse(side,.2f,20); }
        } else if(selected==BeltBolt&&reloadWeapon&&side!=primaryHand()&&
            (actor.inventory().GetActiveSlot()==INV_SLOT_2||actor.inventory().GetActiveSlot()==INV_SLOT_3)) {
            if(beginAuxBolt(actor,side,aim)){changed=true;state.nextAction[side]=Device.dwTimeGlobal+150;}
        } else if(selected>=0) {
            h.index=selected; h.returning=false;
            if(selected==BeltDetector) {
                if(!actor.inventory().ActiveItem()) primaryHand()=1-side;
                auto detector=smart_cast<CCustomDetector*>(beltItem(actor,selected));
                if(detector) detector->ToggleDetector(actor.inventory().ActiveItem()!=nullptr);
                pulse(side,.2f,20); changed=true;
            } else {
                auto& otherH=state.hands[1-side];
                if(otherH.index==BeltKnife||otherH.index==BeltBinocular||otherH.index==BeltBolt||otherH.index==BeltGrenade) {
                    otherH.index=-1; otherH.returning=false;
                }
                const u16 slot=beltNativeSlot(selected);
                state.primeGrenadeHand=(selected==BeltGrenade&&controls.hands[side].trigger>.75f)?side:-1;
                actor.inventory().Activate(slot); state.pendingSlot=slot; state.pendingHand=side; state.pendingUntil=Device.dwTimeGlobal+2500; changed=true;
            }
            state.nextAction[side]=Device.dwTimeGlobal+150;
        } else if(weaponSlot!=NO_ACTIVE_SLOT) {
            auto& otherH=state.hands[1-side];
            if(otherH.index==BeltKnife||otherH.index==BeltBinocular||otherH.index==BeltBolt||otherH.index==BeltGrenade) {
                otherH.index=-1; otherH.returning=false;
            }
            state.primeGrenadeHand=-1;
            // If grabbing the temporarily swapped-out shoulder rifle, seamlessly restore it to its slot first!
            if(state.holsterSwapWeaponId!=u16(-1) && state.holsterSwapSlot==weaponSlot) {
                restoreHolsterSwappedRifle(actor);
            }
            actor.inventory().Activate(weaponSlot); state.pendingSlot=weaponSlot; state.pendingHand=side; state.pendingUntil=Device.dwTimeGlobal+2500;
            h.index=-1; state.nextAction[side]=Device.dwTimeGlobal+450; changed=true;
        }
    }
    return changed;
}
}
