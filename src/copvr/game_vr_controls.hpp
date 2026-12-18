#pragma once
#include "vr_bridge_api.h"
#include "vr_preferences.hpp"
#include "two_hand.hpp"
#include "held_item.hpp"
#include "support_poses.hpp"
#include "weapon_contact.hpp"
#include "weapon_mirror.hpp"
#include "vr_preferences.hpp"
#include "game_vr_equipment_config.hpp"
#include "game_vr_extra_state.hpp"
#include "game_vr_hand_filter.hpp"
#include "game_vr_recoil.hpp"
#include "game_vr_motion.hpp"
#include "consumable_interaction.hpp"
#include "discarded_prop_lifetime.hpp"
#include "native_discarded_physics.hpp"
namespace copvr_game {
static_assert(sizeof(CopVrHand)==60&&sizeof(CopVrControls)==136,"Unexpected controls ABI packing");
inline void pulse(uint32_t hand=copvr::dominantHand(),float amplitude=.4f,uint32_t duration=25) {
#if defined(XR_PLATFORM_ANDROID)
    copvr_pulse(hand,_max(.35f,_min(1.f,amplitude*2.5f)),_max(55u,duration*2));
#elif defined(XR_PLATFORM_WINDOWS)
    if(auto library=GetModuleHandleA("copvr_bridge.dll"))
        if(auto feedback=reinterpret_cast<CopVrPulse>(GetProcAddress(library,"copvr_pulse"))) feedback(hand,_max(.35f,_min(1.f,amplitude*2.5f)),_max(55u,duration*2));
#endif
}
inline bool sample(CopVrControls& value) {
    value={}; value.abi=COPVR_CONTROLS_ABI;
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    if(!strstr(Core.Params,"-copvr")) return false;
#if defined(XR_PLATFORM_ANDROID)
    CopVrGetControls get=copvr_get_controls;
    CopVrGetHeight getHeight=copvr_get_height;
    {
#else
    if(auto library=GetModuleHandleA("copvr_bridge.dll")) {
        auto get=reinterpret_cast<CopVrGetControls>(GetProcAddress(library,"copvr_get_controls"));
        auto getHeight=reinterpret_cast<CopVrGetHeight>(GetProcAddress(library,"copvr_get_height"));
#endif
        const bool available=get&&get(&value)>0&&value.abi==COPVR_CONTROLS_ABI;
        if(!available||!value.active) for(int side=0;side<2;++side) {
            handFilters()[side].filter.reset(); handFilters()[side].ready=false;
        }
        if(available) {
            static u32 calibrationSerial=0;CopVrHeight height{};height.abi=COPVR_HEIGHT_ABI;
            if(getHeight&&getHeight(&height)>0&&height.serial!=calibrationSerial) {
                calibrationSerial=height.serial;
                for(int side=0;side<2;++side){handFilters()[side].filter.reset();handFilters()[side].ready=false;}
            }
        }
        return available;
    }
#endif
    return false;
}
struct TrackedGrip { Fmatrix pose; bool valid=false; };
inline TrackedGrip* trackedGrips() { static TrackedGrip value[2]; return value; }
inline bool hand(const CopVrControls& controls,int index,const Fmatrix& camera,Fmatrix& aim,Fvector& grip,bool useGrip=false) {
    if(index<0||index>1) return false;
    auto invalid=[&]() { handFilters()[index].filter.reset(); handFilters()[index].ready=false; trackedGrips()[index].valid=false; return false; };
    const auto& hand=controls.hands[index];
    if(!controls.active||!hand.valid) return invalid();
    Fvector direction,up,right,position,localGrip;
    direction.set(hand.aimDirection[0],hand.aimDirection[1],hand.aimDirection[2]);
    up.set(hand.aimUp[0],hand.aimUp[1],hand.aimUp[2]);
    position.set(hand.aimPosition[0],hand.aimPosition[1],hand.aimPosition[2]);
    localGrip.set(hand.gripPosition[0],hand.gripPosition[1],hand.gripPosition[2]);
    if(!_valid(direction)||!_valid(up)||!_valid(position)||!_valid(localGrip)||
        direction.square_magnitude()<.01f||up.square_magnitude()<.01f) return invalid();
    right.crossproduct(up,direction); right.normalize_safe();
    if(right.square_magnitude()<.5f) return invalid();
    up.crossproduct(direction,right); up.normalize_safe(); direction.normalize_safe();
    Fmatrix local; local.set(right,up,direction,position); aim.mul_43(camera,local);
    camera.transform_tiny(grip,localGrip);
    auto& tracked=trackedGrips()[index]; tracked.valid=false;
#if defined(XR_PLATFORM_WINDOWS) || defined(XR_PLATFORM_ANDROID)
    CopVrGrips poses{}; poses.abi=COPVR_GRIP_ABI;
#if defined(XR_PLATFORM_ANDROID)
    CopVrGetGrips get=copvr_get_grips;
#else
    auto library=GetModuleHandleA("copvr_bridge.dll");
    auto get=library?reinterpret_cast<CopVrGetGrips>(GetProcAddress(library,"copvr_get_grips")):nullptr;
#endif
    if(get&&get(&poses)>0&&poses.timestampMs==controls.timestampMs&&poses.hands[index].valid) {
        const auto& pose=poses.hands[index];
        direction.set(pose.direction[0],pose.direction[1],pose.direction[2]);
        up.set(pose.up[0],pose.up[1],pose.up[2]);
        if(_valid(direction)&&_valid(up)&&direction.square_magnitude()>.5f&&up.square_magnitude()>.5f) {
            direction.normalize_safe(); right.crossproduct(up,direction); right.normalize_safe();
            if(right.square_magnitude()>.5f) {
                up.crossproduct(direction,right); up.normalize_safe();
                local.set(right,up,direction,localGrip); tracked.pose.mul_43(camera,local); tracked.valid=true;
                if(useGrip) aim=tracked.pose;
            }
        }
    }
#endif
    Fmatrix rawGrip;
    if(tracked.valid) { Fmatrix inverse; inverse.invert(camera); rawGrip.mul_43(inverse,tracked.pose); }
    else { rawGrip=local; rawGrip.c=localGrip; }
    const Fmatrix filtered=smoothHandGrip(index,rawGrip,controls.timestampMs);
    Fmatrix inverseRaw,localDelta,worldDelta,inverseCamera,remap;
    inverseRaw.invert(rawGrip); localDelta.mul_43(filtered,inverseRaw);
    inverseCamera.invert(camera); remap.mul_43(camera,localDelta); worldDelta.mul_43(remap,inverseCamera);
    Fmatrix unfiltered=aim; aim.mul_43(worldDelta,unfiltered);
    Fvector oldGrip=grip; worldDelta.transform_tiny(grip,oldGrip);
    if(tracked.valid) { unfiltered=tracked.pose; tracked.pose.mul_43(worldDelta,unfiltered); }
    return true;
}
struct ArticulatedSupport {
    const void* weapon=nullptr;bool pointValid=false,aimLocked=false;
    Fvector point{};Fmatrix aimOffset;
};
inline ArticulatedSupport& articulatedSupport() { static ArticulatedSupport value;return value; }
inline copvr::SupportGrip& supportGrip() { static copvr::SupportGrip state; return state; }
inline int& primaryHand() { static int value=copvr::dominantHand(); return value; }
inline int secondaryHand() { return 1-primaryHand(); }
inline bool* occupiedHands() { static bool value[2]{}; return value; }
inline bool* nativeHeldHands() { static bool value[2]{}; return value; }
struct HudPoseReady { const void* owner{}; bool ready=false; };
inline HudPoseReady& hudPoseReady() { static HudPoseReady state; return state; }
struct NativeWrist { Fmatrix pose; bool valid=false; int source=1; };
inline NativeWrist* nativeWrists() { static NativeWrist value[2]; return value; }
inline bool* claimedHands() { static bool value[2]{}; return value; }
struct PartGripAnchor { bool active=false;int side=0;Fvector palm{}; };
inline PartGripAnchor& partGripAnchor() { static PartGripAnchor value;return value; }
inline bool& manipulatingWeapon() { static bool value=false; return value; }
inline float* heldObjectRadius() { static float value[2]{}; return value; }
struct InteractionZones { bool use=false,stow=false,reload=false,holster=false; Fvector port{},holsterPoint{}; };
inline InteractionZones* interactionZones() { static InteractionZones value[2]; return value; }
// Boneworks-style active weapon offhand hover indicator (white circle on grip, mag baseplate, or charging handle!)
struct WeaponGrabHover {
    enum Kind : u8 { None = 0, SupportGrip = 1, Magazine = 2, ChargingHandle = 3 };
    Kind kind = None;
    const void* weapon = nullptr;   // CWeapon* identity (matches rightHand / gripProfile)
    const void* hudItem = nullptr;  // CHudItem* identity (matches hud->m_parent_hud_item; distinct base under multiple inheritance!)
    Fvector worldPos{};
    Fvector localPos{};
    bool hasLocal = false;
    float bestDist = 1e9f;
    u32 frame = u32(-1);
};
inline WeaponGrabHover& weaponGrabHover() { static WeaponGrabHover value; return value; }
// Shared solved 3D forearm + body pose + exact OGF skinned convex hulls
// (populated by Full-Body IK, read by watch, PDA, conformal 3D bandage, conformal belt/thigh straps, and modular pouches!)
struct FullBodyWristSync {
    static constexpr int kSleeveSlices = 16;
    static constexpr int kSleeveAngs   = 32;
    static constexpr int kBodyAngs     = 32;
    static constexpr int kChestSlices  = 6;
    static constexpr int kThighSlices  = 8;

    bool valid[2]{false, false};
    bool hasDorsal[2]{false, false};
    bool hasSleeveHull[2]{false, false};
    bool isExoSuit = false;
    bool hasBodyHulls = false;
    u32 frame[2]{u32(-1), u32(-1)};
    u32 bodyFrameNum = u32(-1);
    Fvector wristWorld[2]{};
    Fvector elbowWorld[2]{};
    Fvector shoulderWorld[2]{};
    Fvector forearmDirWorld[2]{};
    Fvector forearmDorsalWorld[2]{};

    // Exact GPU-identical world transform of bip01_{l,r}_forearm (= cachedWorld * solvedPose[bForearm[s]])!
    Fmatrix forearmBoneWorld[2]{Fidentity, Fidentity};
    // Exact bind-local orthonormal forearm frame in bip01_{l,r}_forearm space (axZ = elbow->wrist, axX = dorsal, axY = axZ x axX)
    Fvector sleeveAxX[2]{{0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}};
    Fvector sleeveAxY[2]{{1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}};
    Fvector sleeveAxZ[2]{{0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}};
    float sleeveLen[2]{0.25f, 0.25f};
    // Exact 2D convex-hull radial envelope of the suit's real .ogf forearm sleeve mesh (excluding Exo hydraulic pistons!)
    float sleeveHullR[2][kSleeveSlices][kSleeveAngs]{};
    float elbowBendRad[2]{0.f, 0.f};

    // Exact GPU-identical world transforms of pelvis, upper chest (spine2), and left/right thighs
    Fmatrix pelvisWorld{Fidentity};
    Fmatrix chestWorld{Fidentity};
    Fmatrix thighWorld[2]{Fidentity, Fidentity};

    // Waist belt hull in bip01_pelvis bind-local space (axX = forward +Z, axY = right +X, axZ = up +Y)
    Fvector waistOrigin{0.f, 0.f, 0.f};
    Fvector waistAxX{0.f, 0.f, 1.f};
    Fvector waistAxY{1.f, 0.f, 0.f};
    Fvector waistAxZ{0.f, 1.f, 0.f};
    float waistHullR[kBodyAngs]{};

    // Chest surface hull in bip01_spine2 bind-local space (axX = forward +Z, axY = right +X, axZ = up +Y)
    Fvector chestOrigin{0.f, 0.f, 0.f};
    Fvector chestAxX{0.f, 0.f, 1.f};
    Fvector chestAxY{1.f, 0.f, 0.f};
    Fvector chestAxZ{0.f, 1.f, 0.f};
    float chestYMin = -0.34f;
    float chestYMax =  0.02f;
    float chestHullR[kChestSlices][kBodyAngs]{};

    // Thigh hulls in bip01_{l,r}_thigh bind-local space (axZ = hip->knee, axX = forward +Z, axY = axZ x axX)
    Fvector thighAxX[2]{{0.f, 0.f, 1.f}, {0.f, 0.f, 1.f}};
    Fvector thighAxY[2]{{1.f, 0.f, 0.f}, {1.f, 0.f, 0.f}};
    Fvector thighAxZ[2]{{0.f, -1.f, 0.f}, {0.f, -1.f, 0.f}};
    float thighLen[2]{0.40f, 0.40f};
    float thighHullR[2][kThighSlices][kBodyAngs]{};

    static float sampleRing(const float* ring, int nA, float ang) {
        float a = fmodf(ang, PI_MUL_2);
        if (a < 0.f) a += PI_MUL_2;
        const float fBin = a * (float(nA) / PI_MUL_2) - 0.5f;
        int b0 = int(floorf(fBin));
        const float frac = fBin - float(b0);
        b0 = ((b0 % nA) + nA) % nA;
        const int b1 = (b0 + 1) % nA;
        return ring[b0] * (1.f - frac) + ring[b1] * frac;
    }

    float sampleSleeveR(int arm, float tNorm, float ang) const {
        if (arm < 0 || arm > 1 || !hasSleeveHull[arm]) return 0.052f;
        const float tClamped = _max(0.f, _min(1.f, tNorm));
        const float fSl = tClamped * float(kSleeveSlices - 1);
        const int s0 = int(floorf(fSl));
        const int s1 = _min(kSleeveSlices - 1, s0 + 1);
        const float frac = fSl - float(s0);
        const float r0 = sampleRing(sleeveHullR[arm][s0], kSleeveAngs, ang);
        const float r1 = sampleRing(sleeveHullR[arm][s1], kSleeveAngs, ang);
        return r0 * (1.f - frac) + r1 * frac;
    }

    float sampleChestR(float yFrac, float ang) const {
        const float yc = _max(0.f, _min(1.f, yFrac));
        const float fSl = yc * float(kChestSlices - 1);
        const int s0 = int(floorf(fSl));
        const int s1 = _min(kChestSlices - 1, s0 + 1);
        const float frac = fSl - float(s0);
        const float r0 = sampleRing(chestHullR[s0], kBodyAngs, ang);
        const float r1 = sampleRing(chestHullR[s1], kBodyAngs, ang);
        return r0 * (1.f - frac) + r1 * frac;
    }

    float sampleThighR(int side, float tFrac, float ang) const {
        if (side < 0 || side > 1) return 0.10f;
        const float tc = _max(0.f, _min(1.f, tFrac));
        const float fSl = tc * float(kThighSlices - 1);
        const int s0 = int(floorf(fSl));
        const int s1 = _min(kThighSlices - 1, s0 + 1);
        const float frac = fSl - float(s0);
        const float r0 = sampleRing(thighHullR[side][s0], kBodyAngs, ang);
        const float r1 = sampleRing(thighHullR[side][s1], kBodyAngs, ang);
        return r0 * (1.f - frac) + r1 * frac;
    }

    // Build orthonormal world pose (i = right along surface tangent, j = up, k = outward surface normal)
    // on waist, chest, or thigh directly from live GPU bone matrices + OGF convex hulls!
    bool evalWaistFrame(float ang, float yOff, float rExtra, Fmatrix& outFrame) const {
        if (!hasBodyHulls || (Device.dwFrame - bodyFrameNum) > 2) return false;
        // Sample full pouch footprint across +-0.16 rad so flat pouches never sink into welded armor ridges (CS-3a / Berill / Freedom-2)!
        float r = sampleRing(waistHullR, kBodyAngs, ang);
        r = _max(r, sampleRing(waistHullR, kBodyAngs, ang - 0.08f));
        r = _max(r, sampleRing(waistHullR, kBodyAngs, ang + 0.08f));
        r = _max(r, sampleRing(waistHullR, kBodyAngs, ang - 0.16f));
        r = _max(r, sampleRing(waistHullR, kBodyAngs, ang + 0.16f));
        r += rExtra;
        const float ca = cosf(ang), sa = sinf(ang);
        Fvector radLoc, upLoc, posLoc;
        radLoc.set(waistAxX.x * ca + waistAxY.x * sa, waistAxX.y * ca + waistAxY.y * sa, waistAxX.z * ca + waistAxY.z * sa);
        radLoc.normalize_safe();
        upLoc = waistAxZ; upLoc.normalize_safe();
        posLoc = waistOrigin;
        posLoc.mad(upLoc, yOff);
        posLoc.mad(radLoc, r);
        Fvector wPos, wI, wJ, wK;
        pelvisWorld.transform_tiny(wPos, posLoc);
        pelvisWorld.transform_dir(wJ, upLoc);  wJ.normalize_safe();
        pelvisWorld.transform_dir(wK, radLoc);
        wK.mad(wJ, -wK.dotproduct(wJ)); wK.normalize_safe();
        wI.crossproduct(wJ, wK); wI.normalize_safe();
        outFrame.set(wI, wJ, wK, wPos);
        return true;
    }

    bool evalChestFrame(float yFrac, float ang, float rExtra, Fmatrix& outFrame) const {
        if (!hasBodyHulls || (Device.dwFrame - bodyFrameNum) > 2) return false;
        const float yc = _max(0.f, _min(1.f, yFrac));
        const float yLoc = chestYMin + (chestYMax - chestYMin) * yc;
        // Take max radius over full pouch footprint (+-0.16 rad, +-0.07 height) so pouches sit cleanly outside MOLLE rigs on ALL suits!
        float r = sampleChestR(yc, ang);
        for (float dy : {-0.07f, 0.f, 0.07f}) {
            const float ys = _max(0.f, _min(1.f, yc + dy));
            for (float da : {-0.16f, -0.08f, 0.f, 0.08f, 0.16f}) {
                r = _max(r, sampleChestR(ys, ang + da));
            }
        }
        r += rExtra;
        const float ca = cosf(ang), sa = sinf(ang);
        Fvector radLoc, upLoc, posLoc;
        radLoc.set(chestAxX.x * ca + chestAxY.x * sa, chestAxX.y * ca + chestAxY.y * sa, chestAxX.z * ca + chestAxY.z * sa);
        radLoc.normalize_safe();
        upLoc = chestAxZ; upLoc.normalize_safe();
        posLoc = chestOrigin;
        posLoc.mad(upLoc, yLoc);
        posLoc.mad(radLoc, r);
        Fvector wPos, wI, wJ, wK;
        chestWorld.transform_tiny(wPos, posLoc);
        chestWorld.transform_dir(wJ, upLoc);  wJ.normalize_safe();
        chestWorld.transform_dir(wK, radLoc);
        wK.mad(wJ, -wK.dotproduct(wJ)); wK.normalize_safe();
        wI.crossproduct(wJ, wK); wI.normalize_safe();
        outFrame.set(wI, wJ, wK, wPos);
        return true;
    }

    bool evalThighFrame(int side, float tFrac, float ang, float rExtra, Fmatrix& outFrame) const {
        if (!hasBodyHulls || (Device.dwFrame - bodyFrameNum) > 2 || side < 0 || side > 1) return false;
        const float tc = _max(0.f, _min(1.f, tFrac));
        float r = sampleThighR(side, tc, ang);
        r = _max(r, sampleThighR(side, _max(0.f, tc - 0.07f), ang));
        r = _max(r, sampleThighR(side, _min(1.f, tc + 0.07f), ang));
        r += rExtra;
        const float ca = cosf(ang), sa = sinf(ang);
        Fvector radLoc, downLoc, upLoc, posLoc, tanLoc;
        radLoc.set(thighAxX[side].x * ca + thighAxY[side].x * sa,
                   thighAxX[side].y * ca + thighAxY[side].y * sa,
                   thighAxX[side].z * ca + thighAxY[side].z * sa);
        radLoc.normalize_safe();
        downLoc = thighAxZ[side]; downLoc.normalize_safe();
        upLoc.invert(downLoc);
        posLoc.set(0.f, 0.f, 0.f);
        posLoc.mad(downLoc, tc * thighLen[side]);
        posLoc.mad(radLoc, r);
        tanLoc.crossproduct(upLoc, radLoc); tanLoc.normalize_safe();
        Fvector wPos, wI, wJ, wK;
        thighWorld[side].transform_tiny(wPos, posLoc);
        thighWorld[side].transform_dir(wI, tanLoc); wI.normalize_safe();
        thighWorld[side].transform_dir(wJ, upLoc);  wJ.normalize_safe();
        thighWorld[side].transform_dir(wK, radLoc); wK.normalize_safe();
        outFrame.set(wI, wJ, wK, wPos);
        return true;
    }
};
inline FullBodyWristSync& fullBodyWristSync() { static FullBodyWristSync value; return value; }
// Live 3D sterile forearm bandage wrap visual state (wraps helically around the sleeve in real time!)
struct BandageWrapVisualState {
    bool wrapping = false;
    int targetArm = 1;       // Which forearm is currently being wrapped (0=left, 1=right)
    float signedTurns = 0.f; // Signed spiral revolutions around forearm (positive or negative)
    float progress = 0.f;    // 0..1 completion
    float anchorT = 0.45f;   // Position along forearm (0=elbow, 1=wrist)
    Fvector handWorld{};     // Live position of bandage roll in wrapping hand (for ribbon tail!)
    Fvector refAxisWorld{};  // Stable perpendicular reference axis for angle zero
    Fvector fallbackElbow{}; // Fallback forearm start if 3D full body is toggled OFF
    Fvector fallbackWrist{};
    bool wrappingBloody = false; // True when actively wrapping a bleeding wound
    u32 activeFrame = u32(-1);
    // Persistent dressed bandage on each forearm after completing wrap (~24 seconds!)
    u32 dressedUntil[2]{0, 0};
    bool dressedBloody[2]{false, false};
    Fvector dressedRefU[2]{};
    float dressedPhaseRad[2]{0.f, 0.f};
    float dressedAnchorT[2]{0.45f, 0.24f};
};
inline BandageWrapVisualState& bandageWrapVisual() { static BandageWrapVisualState value; return value; }
// Native GUNSLINGER Soft Syrette (Promedol / Nefopam) visual state for belt quick-slots & in-hand injection
enum class SyretteVariant : u8 { None = 0, Medkit = 1, Army = 2, Scientific = 3, Antirad = 4 };
inline SyretteVariant classifySyretteSection(const char* name) {
    if (!name || !name[0]) return SyretteVariant::None;
    if (strstr(name, "medkit_army"))     return SyretteVariant::Army;
    if (strstr(name, "medkit_scientic")) return SyretteVariant::Scientific;
    if (strstr(name, "medkit"))          return SyretteVariant::Medkit;
    if (strstr(name, "antirad"))         return SyretteVariant::Antirad;
    return SyretteVariant::None;
}
struct HeldSyretteVisual {
    bool active = false;
    SyretteVariant variant = SyretteVariant::None;
    bool uncapped = false;       // Protective cap bitten off with teeth!
    bool stabbed = false;        // Steel needle physically inserted into arm!
    float stabPullback = 0.f;    // Shallow needle-only depth clamp along -k (keeps syrette glued to hand!)
    float squeeze = 0.f;         // 0..1 soft tube compression while injecting via Y
    Fmatrix worldPose{};         // World transform of syrette (anchored in arm when stabbed)
    Fmatrix localInHand{};       // Hand-relative transform for 1:1 zero-lag render camera tracking
    u32 activeFrame = u32(-1);
    // Detached cap pop-off animation when bitten off
    bool capFlying = false;
    u32 capFlyStart = 0;
    Fmatrix capFlyStartPose{};
    Fvector capFlyVel{};
};
inline HeldSyretteVisual* heldSyretteVisuals() { static HeldSyretteVisual v[2]; return v; }
inline bool isAi2MedkitVariant(SyretteVariant v) {
    return v == SyretteVariant::Medkit || v == SyretteVariant::Army || v == SyretteVariant::Scientific;
}
struct HeldAi2Visual {
    bool active = false;
    SyretteVariant variant = SyretteVariant::None;
    float lidAngleDeg = 0.f;      // 0 = flush closed, 122 = flipped open!
    bool hasSyrette = true;       // false once pulled out by the other hand!
    Fmatrix worldPose{};
    Fmatrix localInHand{};
    u32 activeFrame = u32(-1);
};
inline HeldAi2Visual* heldAi2Visuals() { static HeldAi2Visual v[2]; return v; }
// Consumables keep separate visual instances for each hand, belt slot and prop.
struct HeldConsumableVisual {
    bool active=false,empty=false;
    u16 objectId=u16(-1); // Native held item; empty props have no server object.
    copvr::ConsumableProp kind=copvr::ConsumableProp::None;
    copvr::CanStage stage=copvr::CanStage::Closed;
    float lidDeg=0.f,capRadians=0.f,capRotationSign=1.f;
    Fmatrix worldPose{},localInHand{};
    u32 activeFrame=u32(-1);
};
inline HeldConsumableVisual* heldConsumableVisuals() { static HeldConsumableVisual v[2]; return v; }
struct EmptyConsumableHand {
    bool held=false;
    copvr::ConsumableProp kind=copvr::ConsumableProp::None;
    Fmatrix pose{},localInHand{};
    Fvector capSeatFrom{},capSeatTo{};
    float capSeatSeconds=copvr::bottleCapSeatSeconds;
    MotionHistory motion;
};
inline EmptyConsumableHand* emptyConsumableHands() { static EmptyConsumableHand v[2]; return v; }
struct DiscardedConsumable {
    bool active=false;
    copvr::ConsumableProp kind=copvr::ConsumableProp::None;
    u32 until=0;
    Fmatrix pose{};
    NativeDiscardedPhysicsHandle physics;
};
inline DiscardedConsumable* discardedConsumables() { static DiscardedConsumable v[16]; return v; }
struct DiscardedAi2Case {
    bool active = false;
    SyretteVariant variant = SyretteVariant::None;
    float lidAngleDeg = 122.f;
    u32 until = 0;
    Fmatrix pose{};
    NativeDiscardedPhysicsHandle physics;
};
inline DiscardedAi2Case* discardedAi2Cases() { static DiscardedAi2Case v[8]; return v; }
struct HeldBandageVisual {
    bool active = false;
    u16 itemId = u16(-1);
    Fmatrix worldPose{};
    Fmatrix localInHand{};
    u32 activeFrame = u32(-1);
};
inline HeldBandageVisual* heldBandageVisuals() { static HeldBandageVisual v[2]; return v; }
struct PalmSocket { Fvector aimOffset{},normal{},boneLocal{}; Fmatrix wristFromGrip; bool valid=false; };
inline PalmSocket* palmSockets() { static PalmSocket value[2]; return value; }
inline Fvector trackedPalm(const Fmatrix& aim,const Fvector& wrist,int side) {
    Fvector value=wrist,offset;
    const Fmatrix& orientation=trackedGrips()[side].valid?trackedGrips()[side].pose:aim;
    if(palmSockets()[side].valid) { orientation.transform_dir(offset,palmSockets()[side].aimOffset); value.add(offset); }
    return value;
}
inline bool& weaponTransferLatched() { static bool value=false; return value; }
inline void updateWeaponHand(const CopVrControls& controls,const Fmatrix& camera,bool enabled) {
    auto& latched=weaponTransferLatched();
    const int owner=primaryHand(),other=1-owner;
    if(!enabled||!controls.active) { latched=false; return; }
    Fmatrix a,b; Fvector p,q;
    if(!hand(controls,owner,camera,a,p)||!hand(controls,other,camera,b,q)||occupiedHands()[other]) { latched=false; return; }
    if(controls.hands[owner].squeeze>.7f&&controls.hands[other].squeeze>.7f&&p.distance_to(q)<.09f) latched=true;
    if(latched&&p.distance_to(q)>.16f) latched=false;
    if(latched&&controls.hands[other].squeeze<.25f) latched=false;
    if(latched&&controls.hands[owner].squeeze<.25f) {
        primaryHand()=other; supportGrip().reset(); latched=false;
        pulse(other,.3f,30); Msg("* CoPVR: weapon transferred to hand %d",other);
    }
}
struct GripProfile { const void* weapon{}; bool valid{},locked{},mirrored{},primaryMirrored{},supportEnabled{},isPistol{};
    // Wrists and right are proper tracking poses. Interaction points are in mesh space.
    bool modelMirrored=false;
    Fvector right,foregrip; bool rearMagazine{}; Fvector magazineWorld;
    const copvr::support_pose::Set* fitted=nullptr;
    int fittedSide=-1;
    Fmatrix fittedWrist[2];
    Fvector alternatePoint{},supportShift{};
    bool hasAlternate=false,alternateModule=false,alternateHeld=false,rearSupport=false;
    Fmatrix left,rightSupport,worldLeft,leftPrimary,rightPrimary,worldPrimary; };
inline GripProfile& gripProfile() { static GripProfile value; return value; }
inline void resetSupportGrip() { supportGrip().reset(); gripProfile().locked=false;gripProfile().alternateHeld=false; }
inline bool inputGap() {
#if defined(XR_PLATFORM_ANDROID)
    return copvr_input_gap()!=0;
#else
    return false;
#endif
}
inline void interruptSupportGrip() {
    supportGrip().interrupt(Device.dwTimeContinual);
    gripProfile().locked=false;
    if(!supportGrip().active()) gripProfile().alternateHeld=false;
}
// Retain the last rendered pose independently of the released controller.
// The support transform is captured before detaching, including the authored wrist.
struct WeaponHold {
    const void* weapon=nullptr;
    copvr::HeldItem input;
    MotionHistory motion;
    copvr::ReleaseMotion release;
    NativeDiscardedPhysicsHandle flight;
    Fvector releasePalm{},localCenter{};
    Fmatrix returnStart{};
    bool toHolster=false;
    Fmatrix world{}, objectInSupport{}, wristInObject{};
    bool placed=false, anchored=false;
    bool detached() const { return input.phase!=copvr::HeldItem::Primary; }
    bool supported() const { return input.phase==copvr::HeldItem::Support; }
};
inline WeaponHold& weaponHold() { static WeaponHold value; return value; }
inline void resetWeaponRelease() { weaponHold()=WeaponHold{}; }
inline bool selectAlternate(const GripProfile& p,const Fvector& palm,const Fvector& primaryPoint) {
    if(!p.hasAlternate)return false;
    const float d=palm.distance_to(p.alternatePoint);
    return d<(p.alternateModule?.075f:.115f)&&d<palm.distance_to(primaryPoint);
}
inline void configureGrip(const void* weapon,const Fvector& right,const Fmatrix& left,const Fmatrix& rightSupport,bool mirrored,bool enabled,bool isPistol=false,float supportLift=0.f) {
    auto& p=gripProfile();
    if(p.weapon!=weapon||!supportGrip().active()) {
        p.weapon=weapon; p.right=right; p.left=left; p.rightSupport=rightSupport; p.mirrored=mirrored; p.isPistol=isPistol; p.valid=true;
        const int source=copvr::weaponModelSide(secondaryHand(),p.modelMirrored && mirrored);
        if(palmSockets()[source].valid) (source==0?left:rightSupport).transform_tiny(p.foregrip,palmSockets()[source].boneLocal);
        else p.foregrip=left.c;
        // Move only the interaction target. Keep the glove on its authored wrist.
        p.foregrip.y+=supportLift;
    }
    p.isPistol=isPistol;
    p.supportEnabled=enabled;
    if(!enabled) resetSupportGrip();
}
inline bool lockedSupport(Fmatrix& wrist) {
    auto& p=gripProfile(); if(!p.locked||!supportGrip().active()) return false;
    wrist=p.worldLeft; return true;
}
inline bool rightHand(const CopVrControls& controls,const Fmatrix& camera,Fmatrix& aim,Fvector& grip,const void* weapon) {
    static const void* previousWeapon{};
    auto& state=supportGrip();
    if(previousWeapon!=weapon) { resetSupportGrip(); vrWeaponRecoil().reset(weapon); previousWeapon=weapon; }
    auto& hold=weaponHold();
    if(hold.weapon==weapon && hold.detached() && hold.placed && gripProfile().valid && gripProfile().weapon==weapon) {
        auto& gp=gripProfile();
        if(hold.supported() && hold.anchored) {
            Fmatrix support; Fvector wrist;
            const int side=secondaryHand();
            if(hand(controls,side,camera,support,wrist)) {
                support.c=trackedPalm(support,wrist,side);
                hold.world.mul_43(support,hold.objectInSupport);
            }
            gp.worldLeft.mul_43(hold.world,hold.wristInObject);
            gp.locked=true;
        }
        aim=hold.world;
        aim.transform_tiny(grip,gp.right);
        return true;
    }
    // Runtime aim is the validated barrel frame. Grip supplies the physical
    // contact point, not a generic open-palm orientation for every gun.
    if(!hand(controls,primaryHand(),camera,aim,grip)) {
        if(controls.active) interruptSupportGrip(); else resetSupportGrip();
        return false;
    }
    auto& profile=gripProfile();auto& articulation=articulatedSupport();
    const bool fixedAim=articulation.weapon==weapon&&articulation.aimLocked;
    if(fixedAim) { Fmatrix pointing=aim;aim.mul_43(pointing,articulation.aimOffset);aim.c=pointing.c; }
    const int owner=primaryHand();
    const Fvector palmPosition=trackedPalm(aim,grip,owner);
    const bool matching=profile.valid&&profile.weapon==weapon;
    // Keep the authored fist on the handle by moving the wrist with the item
    // attachment below. Inverting its rotation against an open bind-pose hand
    // introduced a large pitch error (forward Touch produced an upright gun).
    grip=palmPosition;
    const int offhand=secondaryHand();
    Fmatrix left; Fvector leftGrip; leftGrip.set(0,0,0);
    const bool tracked=hand(controls,offhand,camera,left,leftGrip);
    if(tracked) leftGrip=trackedPalm(left,leftGrip,offhand);
    const bool wasActive=state.active();
    profile.locked=false;
    Fvector wristOffset,foregrip; foregrip=grip;
    bool alternate=false;
    if(matching) {
        aim.transform_dir(wristOffset,profile.right);
        Fmatrix oneHand=aim; oneHand.c.sub(grip,wristOffset);
        oneHand=copvr::weaponFrame(oneHand,profile.modelMirrored);
        const bool articulated=articulation.weapon==weapon&&articulation.pointValid;
        if(!articulated&&profile.hasAlternate&&tracked) {
            Fmatrix inverse;inverse.invert(oneHand);
            Fvector palm;inverse.transform_tiny(palm,leftGrip);
            alternate=wasActive?profile.alternateHeld:selectAlternate(profile,palm,profile.foregrip);
        }
        oneHand.transform_tiny(foregrip,articulated?articulation.point:(alternate?profile.alternatePoint:profile.foregrip));
    }
    const float foregripRadius=(articulation.weapon==weapon&&articulation.pointValid)?.15f:(profile.isPistol?.105f:(profile.rearSupport?.14f:(alternate?.115f:.11f)));
    // Respect Boneworks hover arbitration: if the white circle is explicitly on Magazine or ChargingHandle,
    // do not steal the offhand squeeze for SupportGrip!
    const auto& hover = weaponGrabHover();
    const bool hoverBlocked = !state.active() && hover.weapon == weapon && (Device.dwFrame - hover.frame) <= 1 &&
        (hover.kind == WeaponGrabHover::Magazine || hover.kind == WeaponGrabHover::ChargingHandle);
    const bool eligible=!occupiedHands()[offhand]&&!claimedHands()[offhand]&&!manipulatingWeapon()&&!hoverBlocked&&matching&&profile.supportEnabled&&
        (offhand==0||profile.mirrored);
    bool active=false;
    if(!eligible) resetSupportGrip();
    else if(!tracked) interruptSupportGrip();
    else active=state.update(true,{grip.x,grip.y,grip.z},{leftGrip.x,leftGrip.y,leftGrip.z},
        {aim.k.x,aim.k.y,aim.k.z},controls.hands[offhand].squeeze,leftGrip.distance_to(foregrip)<foregripRadius,profile.isPistol,profile.rearSupport,Device.dwTimeContinual);
    if(active || !state.active()) profile.alternateHeld=active&&alternate;
    if(active) {
        if(profile.isPistol) {
            // Boneworks/Alyx two-handed pistol stabilization: both hands wrap the same handle (~2-4 cm apart),
            // so never compute `leftGrip - grip`! Instead softly stabilize primary aim with offhand pointing direction
            // (25% blend when hands roughly agree) while locking the left glove onto the pistol support handle!
            if(!fixedAim && aim.k.dotproduct(left.k) > 0.55f) {
                Fvector direction,right,up;
                direction.lerp(aim.k, left.k, 0.25f);
                direction.normalize_safe();
                right.crossproduct(aim.j, direction); right.normalize_safe();
                if(right.square_magnitude()<.5f) right=aim.i;
                up.crossproduct(direction, right); up.normalize_safe();
                aim.i=right; aim.j=up; aim.k=direction;
            }
        } else {
            // Restore the previously validated controller-to-controller aim.
            // Locking the offhand pose must not reinterpret authored wrist axes
            // as a correction to the weapon's forward direction.
            Fvector direction,right,up; direction.sub(leftGrip,grip); direction.normalize_safe();
            if(profile.rearSupport&&direction.dotproduct(aim.k)<0.f)direction.mul(-1.f);
            if(fixedAim||(profile.rearSupport&&direction.dotproduct(aim.k)<.45f))direction=aim.k;
            right.crossproduct(aim.j,direction); right.normalize_safe();
            if(right.square_magnitude()<.5f) right=aim.i;
            up.crossproduct(direction,right); up.normalize_safe();
            aim.i=right; aim.j=up; aim.k=direction;
        }
    }
    // Physical 4-DOF Spring-Damper VR Recoil: applied BEFORE computing hand poses & bullet fire_dir
    // so weapon, scope, muzzle flash, both hands, 3D sleeves, and actual bullets all recoil together 1:1!
    const bool braced=active&&isWeaponShoulderBraced(camera,aim,grip,owner);
    vrWeaponRecoil().update(weapon,active,braced);
    vrWeaponRecoil().applyToPose(aim,grip);

    if(active) {
        Fvector offset; aim.transform_dir(offset,profile.right);
        Fmatrix weaponPose=aim; weaponPose.c.sub(grip,offset);
        Fmatrix wrist=offhand==0?profile.left:profile.rightSupport;
        if(profile.fitted && profile.fittedSide==offhand) {
            wrist=profile.fittedWrist[alternate ? 1 : 0];
        } else {
            wrist.c.add(copvr::weaponLocalPoint(profile.supportShift,profile.modelMirrored));
            if(alternate) {
                Fvector shift;shift.sub(profile.alternatePoint,profile.foregrip);
                wrist.c.add(copvr::weaponLocalPoint(shift,profile.modelMirrored));
            }
        }
        profile.worldLeft.mul_43(weaponPose,wrist); profile.locked=true;
        if(hold.weapon==weapon) {
            left.c=leftGrip;
            Fmatrix inverse; inverse.invert(left);
            hold.objectInSupport.mul_43(inverse,weaponPose);
            hold.wristInObject=wrist;
            hold.anchored=true;
        }
    }
    if(state.active()!=wasActive) { Msg("* CoPVR: support grip=%d hand=%d",active,offhand); if(active) pulse(offhand,.2f,20); }
    if(matching&&(primaryHand()==1||profile.primaryMirrored)) {
        const auto orientation=copvr::basisQuaternion({aim.i.x,aim.i.y,aim.i.z},{aim.j.x,aim.j.y,aim.j.z},{aim.k.x,aim.k.y,aim.k.z});
        const copvr::Pose pointing{{aim.c.x,aim.c.y,aim.c.z},orientation,true};
        const copvr::Pose contact{{grip.x,grip.y,grip.z},{},true};
        const auto object=copvr::weaponAtPalm(pointing,contact,{profile.right.x,profile.right.y,profile.right.z});
        Fmatrix weaponPose=aim; weaponPose.c.set(object.position.x,object.position.y,object.position.z);
        const auto& wrist=owner==0?profile.leftPrimary:profile.rightPrimary;
        profile.worldPrimary.mul_43(weaponPose,wrist);
    }
    return true;
}
}
