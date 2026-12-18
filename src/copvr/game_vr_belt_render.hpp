#pragma once
#include "game_vr_body.hpp"
#include "game_vr_fullbody_ik.hpp"
#include "game_vr_pda_render.hpp"
#include "xrGame/Level.h"
#include "Include/xrRender/Kinematics.h"
#include "Include/xrRender/KinematicsAnimated.h"
#include "game_vr_consumable_render.hpp"
#include "use_render.hpp"
#include <algorithm>
namespace copvr_game {
inline void submitEquipmentVisual(u32 context, IRenderable* root, IRenderVisual* visual, Fmatrix& pose) {
    trackEquipmentMotion(visual, pose);
    GEnv.Render->add_Visual(context, root, visual, pose);
}
struct MagazineVisual { shared_str profile;unsigned instance=0;IRenderVisual* visual=nullptr; };
inline xr_vector<MagazineVisual>& magazineVisuals() { static xr_vector<MagazineVisual> value;return value; }
inline IRenderVisual* magazineVisual(const shared_str& profile,unsigned instance) {
    if(!profile.size()) return nullptr;
    for(auto& entry:magazineVisuals()) if(entry.profile==profile&&entry.instance==instance) return entry.visual;
    auto ini=equipmentConfig();if(!ini||!ini->section_exist(profile))return nullptr;
    auto visual=GEnv.Render->model_Create(ini->r_string(profile,"model"));
    magazineVisuals().push_back({profile,instance,visual});return visual;
}

// Headless & armless 3D Stalker suit body rendered directly under the player in VR
struct VrPlayerBodyVisual {
    shared_str name;
    IRenderVisual* visual=nullptr;
    float headHeight=1.58f;
    bool flipYaw=false;
    u32 lastCalcFrame=u32(-1);

    static void collapseBoneCb(CBoneInstance* B) {
        B->mTransform.i.set(0.f,0.f,0.f);
        B->mTransform.j.set(0.f,0.f,0.f);
        B->mTransform.k.set(0.f,0.f,0.f);
    }

    void destroy() {
        if(visual) {
            if(auto k=visual->dcast_PKinematics()) {
                const u16 count=k->LL_BoneCount();
                for(u16 b=0;b<count;++b) k->LL_GetBoneInstance(b).reset_callback();
            }
            GEnv.Render->model_Delete(visual);
            visual=nullptr;
        }
        name="";
        lastCalcFrame=u32(-1);
    }

    void ensure(CActor& actor) {
        const shared_str& wanted=actor.cNameVisual();
        if(!wanted.size()) { destroy(); return; }
        if(visual&&name==wanted) return;
        destroy();
        visual=GEnv.Render->model_Create(wanted.c_str());
        if(!visual) return;
        name=wanted;
        headHeight=1.58f;
        flipYaw=false;

        // Play upright standing idle animation so animated skeleton tracks actually populate bone transforms!
        if(auto ka=smart_cast<IKinematicsAnimated*>(visual)) {
            MotionID legs=ka->ID_Cycle_Safe("norm_idle_1");
            if(!legs.valid()) legs=ka->ID_Cycle_Safe("norm_idle_0");
            if(legs.valid()) ka->PlayCycle(legs,FALSE);
            MotionID torso=ka->ID_Cycle_Safe("norm_torso_0_aim_0");
            if(!torso.valid()) torso=ka->ID_Cycle_Safe("norm_torso_0_idle_0");
            if(torso.valid()) ka->PlayCycle(torso,FALSE);
            ka->UpdateTracks();
        }

        if(auto k=visual->dcast_PKinematics()) {
            k->CalculateBones_Invalidate();
            k->CalculateBones(TRUE);

            const u16 headId=k->LL_BoneID("bip01_head");
            const u16 neckId=k->LL_BoneID("bip01_neck");
            const u16 spine2Id=k->LL_BoneID("bip01_spine2");
            const u16 lClav=k->LL_BoneID("bip01_l_clavicle");
            const u16 rClav=k->LL_BoneID("bip01_r_clavicle");
            const u16 lUpper=k->LL_BoneID("bip01_l_upperarm");
            const u16 rUpper=k->LL_BoneID("bip01_r_upperarm");

            float measuredHeadY=0.f, measuredSpineY=0.f, lx=0.f, rx=0.f;
            if(headId!=BI_NONE) {
                measuredHeadY=k->LL_GetBoneInstance(headId).mTransform.c.y;
                if(measuredHeadY>0.8f&&measuredHeadY<2.2f) headHeight=measuredHeadY;
            } else if(neckId!=BI_NONE) {
                measuredHeadY=k->LL_GetBoneInstance(neckId).mTransform.c.y;
                if(measuredHeadY>0.7f&&measuredHeadY<2.1f) headHeight=measuredHeadY+0.12f;
            }
            if(spine2Id!=BI_NONE) measuredSpineY=k->LL_GetBoneInstance(spine2Id).mTransform.c.y;
            if(lClav!=BI_NONE&&rClav!=BI_NONE) {
                lx=k->LL_GetBoneInstance(lClav).mTransform.c.x;
                rx=k->LL_GetBoneInstance(rClav).mTransform.c.x;
                // In bodyFrame +X is right. If right clavicle sits at negative X, flip 180 deg.
                flipYaw=(rx<lx);
            }

            const u16 hideRoots[]={neckId,headId,lClav,rClav,lUpper,rUpper};
            const u16 boneCount=k->LL_BoneCount();
            for(u16 b=0;b<boneCount;++b) {
                u16 cur=b;
                bool hide=false;
                for(int step=0;step<32&&cur!=BI_NONE&&cur<boneCount;++step) {
                    for(u16 rootId:hideRoots) if(rootId!=BI_NONE&&cur==rootId) { hide=true; break; }
                    if(hide) break;
                    cur=k->LL_GetData(cur).GetParentID();
                }
                if(hide) k->LL_GetBoneInstance(b).set_callback(bctCustom,collapseBoneCb,nullptr);
            }
            k->CalculateBones_Invalidate();
            k->CalculateBones(TRUE);
            lastCalcFrame=Device.dwFrame;
            Msg("* CoPVR: 3D VR suit body loaded visual=%s headY=%.2f(raw=%.2f spine2=%.2f) lx=%.2f rx=%.2f flipYaw=%d",
                wanted.c_str(),headHeight,measuredHeadY,measuredSpineY,lx,rx,int(flipYaw));
        }
    }

    void render(CActor& actor,const Fmatrix& body,u32 context,IRenderable* root) {
        loadCustomRig();
        const auto& cfg=vrRigConfig();
        if(!cfg.bodyVisible) return;
        ensure(actor);
        if(!visual) return;
        if(lastCalcFrame!=Device.dwFrame) {
            if(auto ka=smart_cast<IKinematicsAnimated*>(visual)) ka->UpdateTracks();
            if(auto k=visual->dcast_PKinematics()) k->CalculateBones(TRUE);
            lastCalcFrame=Device.dwFrame;
        }
        Fmatrix local;
        if(flipYaw) local.rotateY(PI);
        else local.identity();
        const float s=_max(.5f,_min(1.5f,cfg.bodyScale));
        local.i.mul(s); local.j.mul(s); local.k.mul(s);
        local.c.set(cfg.bodyOffset.x, -(headHeight*s) + cfg.bodyOffset.y, cfg.bodyOffset.z);
        Fmatrix world; world.mul_43(body,local);
#if defined(XR_PLATFORM_ANDROID)
        copvr_temporal_local(Device.dwFrame, visual);
#endif
        GEnv.Render->add_Visual(context,root,visual,world);
    }
};
inline VrPlayerBodyVisual& playerBodyVisual() { static VrPlayerBodyVisual value; return value; }

// Native GUNSLINGER Soft Syrette (Promedol / Nefopam) renderer for belt quick-slots & in-hand VR injection
struct VrSyretteVisuals {
    static constexpr int kCappedSlots = 6; // 0..3 = BeltQuick0..3, 4..5 = seated inside open AI-2 in left/right hand
    IRenderVisual* beltCapped[kCappedSlots][4]{};
    IRenderVisual* handInst[2][4]{};
    bool handCapHidden[2][4]{};
    IRenderVisual* capFlyInst[2][4]{};
    Fmatrix capFlyBind[2][4]{};

    static const char* modelName(SyretteVariant v) {
        switch (v) {
            case SyretteVariant::Medkit:     return "copvr\\syrettes\\syrette_med";
            case SyretteVariant::Army:       return "copvr\\syrettes\\syrette_arm";
            case SyretteVariant::Scientific: return "copvr\\syrettes\\syrette_sci";
            case SyretteVariant::Antirad:    return "copvr\\syrettes\\syrette_rad";
            default: return nullptr;
        }
    }
    static int variantIdx(SyretteVariant v) {
        const int i = int(v) - 1;
        return (i >= 0 && i < 4) ? i : -1;
    }
    static void collapseBoneCb(CBoneInstance* B) {
        B->mTransform.i.set(0.f, 0.f, 0.f);
        B->mTransform.j.set(0.f, 0.f, 0.f);
        B->mTransform.k.set(0.f, 0.f, 0.f);
    }
    static void restoreBindCb(CBoneInstance* B) {
        if (auto* m = static_cast<const Fmatrix*>(B->callback_param())) {
            B->mTransform = *m;
        }
    }

    static void deleteVisual(IRenderVisual*& vis) {
        if (!vis) return;
        if (auto k = vis->dcast_PKinematics()) {
            const u16 count = k->LL_BoneCount();
            for (u16 b = 0; b < count; ++b) k->LL_GetBoneInstance(b).reset_callback();
        }
        GEnv.Render->model_Delete(vis);
        vis = nullptr;
    }

    void destroy() {
        for (int i = 0; i < 4; ++i) {
            for (int c = 0; c < kCappedSlots; ++c) deleteVisual(beltCapped[c][i]);
            for (int s = 0; s < 2; ++s) {
                deleteVisual(handInst[s][i]);
                handCapHidden[s][i] = false;
                deleteVisual(capFlyInst[s][i]);
            }
        }
    }

    IRenderVisual* ensureBelt(SyretteVariant v, int slot = 0) {
        const int idx = variantIdx(v);
        if (idx < 0 || slot < 0 || slot >= kCappedSlots) return nullptr;
        if (!beltCapped[slot][idx]) {
            beltCapped[slot][idx] = GEnv.Render->model_Create(modelName(v));
        }
        return beltCapped[slot][idx];
    }

    IRenderVisual* ensureHand(int side, SyretteVariant v, bool hideCap) {
        const int idx = variantIdx(v);
        if (side < 0 || side > 1 || idx < 0) return nullptr;
        if (!handInst[side][idx]) {
            handInst[side][idx] = GEnv.Render->model_Create(modelName(v));
            handCapHidden[side][idx] = false;
        }
        auto vis = handInst[side][idx];
        if (!vis) return nullptr;
        if (auto k = vis->dcast_PKinematics()) {
            if (handCapHidden[side][idx] != hideCap) {
                const u16 bKolpak = k->LL_BoneID("kolpak");
                if (bKolpak != BI_NONE) {
                    if (hideCap) k->LL_GetBoneInstance(bKolpak).set_callback(bctCustom, collapseBoneCb, nullptr);
                    else k->LL_GetBoneInstance(bKolpak).reset_callback();
                }
                handCapHidden[side][idx] = hideCap;
                k->CalculateBones_Invalidate();
            }
            k->CalculateBones(TRUE);
        }
        return vis;
    }

    IRenderVisual* ensureCapFly(int side, SyretteVariant v) {
        const int idx = variantIdx(v);
        if (side < 0 || side > 1 || idx < 0) return nullptr;
        if (!capFlyInst[side][idx]) {
            auto vis = GEnv.Render->model_Create(modelName(v));
            capFlyInst[side][idx] = vis;
            if (vis) {
                if (auto k = vis->dcast_PKinematics()) {
                    xr_vector<Fmatrix> bind;
                    k->LL_GetBindTransform(bind);
                    const u16 bBody = k->LL_BoneID("wpn_body");
                    const u16 bKolpak = k->LL_BoneID("kolpak");
                    if (bKolpak != BI_NONE && bKolpak < bind.size()) {
                        capFlyBind[side][idx] = bind[bKolpak];
                        k->LL_GetBoneInstance(bKolpak).set_callback(bctCustom, restoreBindCb, &capFlyBind[side][idx]);
                    }
                    if (bBody != BI_NONE) {
                        k->LL_GetBoneInstance(bBody).set_callback(bctCustom, collapseBoneCb, nullptr);
                    }
                    k->CalculateBones_Invalidate();
                    k->CalculateBones(TRUE);
                }
            }
        }
        return capFlyInst[side][idx];
    }

    bool renderOnBelt(CInventoryItem* item, const Fmatrix& slotWorld, float hoverScale, u32 context, IRenderable* root, int beltSlot = 0) {
        if (!item) return false;
        const SyretteVariant v = classifySyretteSection(item->object().cNameSect().c_str());
        if (v == SyretteVariant::None) return false;
        auto vis = ensureBelt(v, beltSlot);
        if (!vis) return false;
        // Stand syrette vertically upright on belt (cap +Z pointing UP along +Y, det=+1 pure rotation!)
        Fmatrix rotUp; rotUp.identity();
        rotUp.i.set(1.f, 0.f, 0.f);
        rotUp.j.set(0.f, 0.f, -1.f);
        rotUp.k.set(0.f, 1.f, 0.f);
        Fmatrix pose; pose.mul_43(slotWorld, rotUp);
        const float sc = 1.78f * hoverScale;
        pose.i.mul(sc); pose.j.mul(sc); pose.k.mul(sc);
        pose.c.mad(pose.k, -0.021f);
        if (auto k = vis->dcast_PKinematics()) k->CalculateBones(TRUE);
        submitEquipmentVisual(context, root, vis, pose);
        return true;
    }

    void renderHeld(const Fmatrix& camera, const CopVrControls* controls, u32 context, IRenderable* root) {
        constexpr float kSyretteScale = 1.30f;
        for (int side = 0; side < 2; ++side) {
            auto& st = heldSyretteVisuals()[side];
            if (st.active && (Device.dwFrame - st.activeFrame) <= 2 && st.variant != SyretteVariant::None) {
                Fmatrix livePose = st.worldPose;
                if (controls) {
                    Fmatrix aim; Fvector grip;
                    if (hand(*controls, side, camera, aim, grip)) {
                        aim.c = trackedPalm(aim, grip, side);
                        livePose.mul_43(aim, st.localInHand);
                    }
                }
                // Keep syrette glued to hand while clamping deep pushes so ONLY the ~2cm steel needle enters the arm!
                if (st.stabbed && st.stabPullback > 0.f) {
                    livePose.c.mad(livePose.k, -st.stabPullback);
                }
                // Compress soft polyethylene tube visibly as medicine is squeezed out!
                const float sq = _max(0.f, _min(1.f, st.squeeze));
                livePose.i.mul(kSyretteScale * (1.f - 0.50f * sq));
                livePose.j.mul(kSyretteScale * (1.f + 0.16f * sq));
                livePose.k.mul(kSyretteScale);
                if (auto vis = ensureHand(side, st.variant, st.uncapped)) {
                    submitEquipmentVisual(context, root, vis, livePose);
                }
            }
            if (st.capFlying && st.variant != SyretteVariant::None) {
                const float t = float(Device.dwTimeGlobal - st.capFlyStart) * 0.001f;
                if (t > 0.42f || t < 0.f) {
                    st.capFlying = false;
                } else if (auto capVis = ensureCapFly(side, st.variant)) {
                    Fmatrix spin; spin.rotateX(t * 7.5f);
                    Fmatrix pose; pose.mul_43(st.capFlyStartPose, spin);
                    pose.c = st.capFlyStartPose.c;
                    pose.c.mad(st.capFlyVel, t);
                    pose.c.y -= 4.2f * t * t;
                    pose.i.mul(kSyretteScale); pose.j.mul(kSyretteScale); pose.k.mul(kSyretteScale);
                    if (auto k = capVis->dcast_PKinematics()) k->CalculateBones(TRUE);
                    submitEquipmentVisual(context, root, capVis, pose);
                }
            }
        }
    }
};
inline VrSyretteVisuals& vrSyretteVisuals() { static VrSyretteVisuals value; return value; }

// Authentic Flip-Open Soviet AI-2 Medkit Case renderer (belt closed + in-hand hinged lid + seated GUNSLINGER syrette + discarded empty cases)
// Uses a per-slot IRenderVisual* instance pool so OpenXRay's per-frame vis.marker deduplication NEVER hides
// the belt medkit while holding another AI-2 or while tossed empty cases lie on the ground!
struct VrAi2Visuals {
    static constexpr int kInstances = 14; // 0..3 = BeltQuick0..3, 4..5 = held hands 0..1, 6..13 = discarded cases 0..7
    IRenderVisual* bodyVis[kInstances][3]{};
    IRenderVisual* lidVis[kInstances][3]{};

    static int medIdx(SyretteVariant v) {
        switch (v) {
            case SyretteVariant::Medkit:     return 0;
            case SyretteVariant::Army:       return 1;
            case SyretteVariant::Scientific: return 2;
            default: return -1;
        }
    }
    static const char* bodyModel(int idx) {
        static const char* kNames[3] = {
            "copvr\\ai2\\ai2_body_med",
            "copvr\\ai2\\ai2_body_arm",
            "copvr\\ai2\\ai2_body_sci"
        };
        return (idx >= 0 && idx < 3) ? kNames[idx] : nullptr;
    }
    static const char* lidModel(int idx) {
        static const char* kNames[3] = {
            "copvr\\ai2\\ai2_lid_med",
            "copvr\\ai2\\ai2_lid_arm",
            "copvr\\ai2\\ai2_lid_sci"
        };
        return (idx >= 0 && idx < 3) ? kNames[idx] : nullptr;
    }

    void destroy() {
        for (int inst = 0; inst < kInstances; ++inst) {
            for (int i = 0; i < 3; ++i) {
                if (bodyVis[inst][i]) { GEnv.Render->model_Delete(bodyVis[inst][i]); bodyVis[inst][i] = nullptr; }
                if (lidVis[inst][i])  { GEnv.Render->model_Delete(lidVis[inst][i]);  lidVis[inst][i]  = nullptr; }
            }
        }
    }

    void renderCase(int inst, SyretteVariant v, const Fmatrix& worldPose, float lidAngleDeg, bool hasSyrette, u32 context, IRenderable* root) {
        const int idx = medIdx(v);
        if (idx < 0 || inst < 0 || inst >= kInstances) return;
        if (!bodyVis[inst][idx]) bodyVis[inst][idx] = GEnv.Render->model_Create(bodyModel(idx));
        if (!lidVis[inst][idx])  lidVis[inst][idx]  = GEnv.Render->model_Create(lidModel(idx));
        if (!bodyVis[inst][idx] || !lidVis[inst][idx]) return;

        Fmatrix bodyPose = worldPose;
        if (auto k = bodyVis[inst][idx]->dcast_PKinematics()) k->CalculateBones(TRUE);
        submitEquipmentVisual(context, root, bodyVis[inst][idx], bodyPose);

        // Hinged lid rotated cleanly around exact X hinge axis at (0, -0.00474, +0.04658)
        const float a = deg2rad(_max(0.f, _min(135.f, lidAngleDeg)));
        const float ca = cosf(a), sa = sinf(a);
        Fmatrix hinge; hinge.identity();
        hinge.i.set(1.f, 0.f, 0.f);
        hinge.j.set(0.f, ca,  sa);
        hinge.k.set(0.f,-sa,  ca);
        hinge.c.set(0.f, -0.00474f, +0.04658f);
        Fmatrix lidWorld; lidWorld.mul_43(worldPose, hinge);
        if (auto k = lidVis[inst][idx]->dcast_PKinematics()) k->CalculateBones(TRUE);
        submitEquipmentVisual(context, root, lidVis[inst][idx], lidWorld);

        // Seated GUNSLINGER soft syrette nestled inside the open AI-2 compartment!
        if (hasSyrette && lidAngleDeg > 3.f) {
            const int syrSlot = (inst == 5) ? 5 : 4;
            if (auto syr = vrSyretteVisuals().ensureBelt(v, syrSlot)) {
                Fmatrix syrLocal; syrLocal.identity();
                syrLocal.i.set(-1.f, 0.f, 0.f);
                syrLocal.j.set( 0.f, 1.f, 0.f);
                syrLocal.k.set( 0.f, 0.f,-1.f);
                syrLocal.c.set(-0.0352f, -0.0028f, +0.020f);
                Fmatrix syrWorld; syrWorld.mul_43(worldPose, syrLocal);
                syrWorld.i.mul(1.02f); syrWorld.j.mul(1.02f); syrWorld.k.mul(1.02f);
                if (auto k = syr->dcast_PKinematics()) k->CalculateBones(TRUE);
                submitEquipmentVisual(context, root, syr, syrWorld);
            }
        }
    }

    bool renderOnBelt(CInventoryItem* item, const Fmatrix& slotWorld, float hoverScale, u32 context, IRenderable* root, int beltSlot) {
        if (!item || beltSlot < 0 || beltSlot >= 4) return false;
        const SyretteVariant v = classifySyretteSection(item->object().cNameSect().c_str());
        if (!isAi2MedkitVariant(v)) return false;
        // Stand closed AI-2 VERTICALLY UPRIGHT inside its open-front cradle:
        // ai2_body_med.ogf has embossed "АПТЕЧКА +" lid facing +Y and case length along +Z.
        // Pure det=+1 rotation: local +Y(lid) -> +Z(outward), local +Z(top) -> +Y(up), local +X -> -X!
        Fmatrix rotStand; rotStand.identity();
        rotStand.i.set(-1.f, 0.f, 0.f);
        rotStand.j.set( 0.f, 0.f, 1.f);
        rotStand.k.set( 0.f, 1.f, 0.f);
        Fmatrix pose; pose.mul_43(slotWorld, rotStand);
        const float sc = 1.02f * hoverScale;
        pose.i.mul(sc); pose.j.mul(sc); pose.k.mul(sc);
        renderCase(beltSlot, v, pose, 0.f, false, context, root);
        return true;
    }

    void renderHeldAndDiscarded(const Fmatrix& camera, const CopVrControls* controls, u32 context, IRenderable* root) {
        for (int side = 0; side < 2; ++side) {
            const auto& st = heldAi2Visuals()[side];
            if (!st.active || (Device.dwFrame - st.activeFrame) > 2 || !isAi2MedkitVariant(st.variant)) continue;
            Fmatrix livePose = st.worldPose;
            if (controls) {
                Fmatrix aim; Fvector grip;
                if (hand(*controls, side, camera, aim, grip)) {
                    aim.c = trackedPalm(aim, grip, side);
                    livePose.mul_43(aim, st.localInHand);
                }
            }
            renderCase(4 + side, st.variant, livePose, st.lidAngleDeg, st.hasSyrette, context, root);
        }
        const u32 now = Device.dwTimeGlobal;
        for (int i = 0; i < 8; ++i) {
            const auto& d = discardedAi2Cases()[i];
            if (!d.active || copvr::discardedPropExpired(now,d.until) || !isAi2MedkitVariant(d.variant)) continue;
            renderCase(6 + i, d.variant, d.pose, d.lidAngleDeg, false, context, root);
        }
    }
};
inline VrAi2Visuals& vrAi2Visuals() { static VrAi2Visuals value; return value; }

// Sculpted 3D Tactical Rig Pouch / Holster / Sheath / Buckle & Procedural Quick-Slot Holder Visuals
// Loaded lazily from copvr\rig\*.ogf; pooled 4x for quick-slot archetypes so all 4 quick slots bypass X-Ray vis.marker dedup!
struct VrRigPouchVisuals {
    IRenderVisual* ammoPouch = nullptr;
    IRenderVisual* boltPouch = nullptr;
    IRenderVisual* pistolHolster = nullptr;
    IRenderVisual* binocCase = nullptr;
    IRenderVisual* knifeSheath = nullptr;
    IRenderVisual* detectorHolder = nullptr;
    IRenderVisual* grenadeClip = nullptr;
    IRenderVisual* beltBuckle = nullptr;
    IRenderVisual* quickSlim[4]{};
    IRenderVisual* quickWide[4]{};
    IRenderVisual* quickCradle[4]{};
    bool tried = false;

    static IRenderVisual* tryLoad(const char* relPath) {
        if (!GEnv.Render) return nullptr;
        string_path full, check;
        xr_strcpy(check, relPath);
        if (!strstr(check, ".ogf")) xr_strcat(check, ".ogf");
        FS.update_path(full, "$game_meshes$", check);
        if (!FS.exist(full)) return nullptr;
        return GEnv.Render->model_Create(relPath);
    }

    void ensureLoaded() {
        if (tried) return;
        tried = true;
        ammoPouch      = tryLoad("copvr\\rig\\ammo_pouch");
        boltPouch      = tryLoad("copvr\\rig\\bolt_pouch");
        pistolHolster  = tryLoad("copvr\\rig\\pistol_holster");
        binocCase      = tryLoad("copvr\\rig\\binoc_case");
        knifeSheath    = tryLoad("copvr\\rig\\knife_sheath");
        detectorHolder = tryLoad("copvr\\rig\\detector_holder");
        grenadeClip    = tryLoad("copvr\\rig\\grenade_clip");
        beltBuckle     = tryLoad("copvr\\rig\\belt_buckle");
        for (int i = 0; i < 4; ++i) {
            quickSlim[i]   = tryLoad("copvr\\rig\\quick_collar_slim");
            quickWide[i]   = tryLoad("copvr\\rig\\quick_collar_wide");
            quickCradle[i] = tryLoad("copvr\\rig\\quick_cradle");
        }
        Msg("* CoPVR RigPouches loaded: ammo=%d bolt=%d holster=%d binoc=%d knife=%d det=%d gren=%d buckle=%d",
            ammoPouch != nullptr, boltPouch != nullptr, pistolHolster != nullptr, binocCase != nullptr,
            knifeSheath != nullptr, detectorHolder != nullptr, grenadeClip != nullptr, beltBuckle != nullptr);
    }

    void destroy() {
        auto del = [](IRenderVisual*& v) {
            if (v && GEnv.Render) GEnv.Render->model_Delete(v);
            v = nullptr;
        };
        del(ammoPouch); del(boltPouch); del(pistolHolster); del(binocCase);
        del(knifeSheath); del(detectorHolder); del(grenadeClip); del(beltBuckle);
        for (int i = 0; i < 4; ++i) {
            del(quickSlim[i]); del(quickWide[i]); del(quickCradle[i]);
        }
        tried = false;
    }

    static void draw(IRenderVisual* v, const Fmatrix& frame, float sx, float sy, float sz, u32 context, IRenderable* root) {
        if (!v || !GEnv.Render) return;
        // Only the mesh needs a reflected basis. Mounts and return poses stay orthonormal.
        Fmatrix m = frame;
        m.i.mul(equipmentLayout().lateral(sx)); m.j.mul(sy); m.k.mul(sz);
        if (auto* k = v->dcast_PKinematics()) k->CalculateBones(TRUE);
        submitEquipmentVisual(context, root, v, m);
    }

    static void drawUnit(IRenderVisual* v, const Fmatrix& frame, u32 context, IRenderable* root) {
        draw(v, frame, 1.f, 1.f, 1.f, context, root);
    }
};
inline VrRigPouchVisuals& vrRigPouchVisuals() { static VrRigPouchVisuals value; return value; }

inline void clearMagazineVisuals() {
    for(auto& entry:magazineVisuals()) if(entry.visual) GEnv.Render->model_Delete(entry.visual);
    magazineVisuals().clear();
    playerBodyVisual().destroy();
    fullBodyRig().destroy();
    forearmPdaVisual().destroy();
    vrSyretteVisuals().destroy();
    vrAi2Visuals().destroy();
    useVisuals().destroy();
    vrConsumableVisuals().destroy();
    vrRigPouchVisuals().destroy();
}
inline void renderMagazine(const shared_str& profile,const Fmatrix& pose,u32 context,IRenderable* root,unsigned instance) {
    if(auto visual=magazineVisual(profile,instance)) {
        Fmatrix transform=pose;Fvector offset;
        transform.transform_dir(offset,equipmentConfig()->r_fvector3(profile,"center"));transform.c.sub(offset);
        if(auto k=visual->dcast_PKinematics()) k->CalculateBones(TRUE);
        submitEquipmentVisual(context,root,visual,transform);
    }
}
inline void renderDetachedMagazines(const Fmatrix& camera,const CopVrControls* controls,u32 context,IRenderable* root) {
    for(int side=0;side<2;++side) {
        const auto& h=detachedMagazines()[side];
        if(!h.held) continue;
        Fmatrix livePose=h.pose;
        if(controls) {
            Fmatrix aim; Fvector grip;
            if(hand(*controls,side,camera,aim,grip)) {
                aim.c=trackedPalm(aim,grip,side);
                livePose.mul_43(aim,h.offset);
            }
        }
        renderMagazine(h.profile,livePose,context,root,2+side);
    }
    for(int i=0;i<24;++i) { const auto& m=discardedMagazines()[i];if(m.until>Device.dwTimeGlobal)renderMagazine(m.profile,m.pose,context,root,4+i); }
}

inline void renderBeltVisual(CInventoryItem* item,const Fmatrix& anchor,float size,u32 context,IRenderable* root,bool weaponGrip=false) {
    if(!item||!item->object().Visual()) return;
    auto visual=item->object().Visual(); auto box=visual->getVisData().box;
    Fvector center,extent; box.getcenter(center); box.getsize(extent);
    if(weaponGrip) {
        center.set((box.vMin.x+box.vMax.x)*.5f,box.vMin.y+extent.y*.25f,box.vMin.z+extent.z*.28f);
        if(pSettings->line_exist(item->object().cNameSect(),"copvr_world_grip")) center=pSettings->r_fvector3(item->object().cNameSect(),"copvr_world_grip");
    }
    float scale=size>0?size/_max(.01f,_max(extent.x,_max(extent.y,extent.z))):1.f;
    Fmatrix pose=anchor; pose.i.mul(scale); pose.j.mul(scale); pose.k.mul(scale);
    Fvector offset; pose.transform_dir(offset,center); pose.c.sub(offset);
    if(auto k=visual->dcast_PKinematics()) k->CalculateBones(TRUE);
    submitEquipmentVisual(context,root,visual,pose);
}

inline void renderHeldBandages(const Fmatrix& camera,const CopVrControls* controls,u32 context,IRenderable* root) {
    constexpr float kBandageScale = 0.48f;
    for(int side=0;side<2;++side) {
        const auto& st=heldBandageVisuals()[side];
        if(!st.active||(Device.dwFrame-st.activeFrame)>2||st.itemId==u16(-1)) continue;
        auto item=smart_cast<CInventoryItem*>(Level().Objects.net_Find(st.itemId));
        if(!item||item->object().getDestroy()||!item->object().Visual()) continue;
        auto visual=item->object().Visual();
        Fmatrix livePose=st.worldPose;
        if(controls) {
            Fmatrix aim; Fvector grip;
            if(hand(*controls,side,camera,aim,grip)) {
                aim.c=trackedPalm(aim,grip,side);
                livePose.mul_43(aim,st.localInHand);
            }
        }
        Fvector center; visual->getVisData().box.getcenter(center);
        livePose.i.mul(kBandageScale); livePose.j.mul(kBandageScale); livePose.k.mul(kBandageScale);
        Fvector offset; livePose.transform_dir(offset,center); livePose.c.sub(offset);
        if(auto k=visual->dcast_PKinematics()) k->CalculateBones(TRUE);
        submitEquipmentVisual(context,root,visual,livePose);
    }
}

inline void renderBodyEquipment(CActor& actor,const Fmatrix& camera,u32 context,IRenderable* root) {
    Fmatrix body; if(!actor.g_Alive()||!bodyFrame(camera,body)) return;
    loadCustomRig();
    const auto& cfg=vrRigConfig();
    auto& state=bodyEquipmentState();

    // Sample current hand controls once against the live render camera so held magazines, Full-Body IK
    // arms, and the right-forearm 3D PDA stay locked 1:1 even while sprinting, jumping, or interacting with the PDA!
    CopVrControls liveControls{};
    bool hasControls=sample(liveControls);
#if defined(XR_PLATFORM_ANDROID)
    if(!hasControls) {
        liveControls.abi=COPVR_CONTROLS_ABI;
        hasControls=(copvr_get_ui_controls(&liveControls)>0);
    }
#endif

    // 1. Render procedural 3-point Full-Body IK Stalker suit (headless + handless, with 2-bone arms & stepping legs)
    fullBodyRig().render(actor,camera,body,hasControls?&liveControls:nullptr,context,root);

    // 1b. Render always-on in-game 3D PDA (dev_pda.ogf) strapped to the right forearm
    forearmPdaVisual().renderModel(camera,hasControls?&liveControls:nullptr,context,root);

    // 2. Render detached/discarded magazines, held AI-2 cases, soft syrettes, compact bandage rolls, held aux bolt, and internal grenade launcher rounds
    renderDetachedMagazines(camera,hasControls?&liveControls:nullptr,context,root);
    vrAi2Visuals().renderHeldAndDiscarded(camera,hasControls?&liveControls:nullptr,context,root);
    useVisuals().render(camera,hasControls?&liveControls:nullptr,context,root);
    vrConsumableVisuals().renderHeldAndDiscarded(camera,hasControls?&liveControls:nullptr,context,root);
    vrSyretteVisuals().renderHeld(camera,hasControls?&liveControls:nullptr,context,root);
    renderHeldBandages(camera,hasControls?&liveControls:nullptr,context,root);
    const auto& bolt=auxBolt();
    if(bolt.side>=0&&!bolt.pending) {
        auto item=smart_cast<CInventoryItem*>(Level().Objects.net_Find(bolt.item));
        if(item) {
            Fmatrix liveBolt=bolt.pose;
            if(hasControls) {
                Fmatrix aim; Fvector grip;
                if(hand(liveControls,bolt.side,camera,aim,grip)) {
                    aim.c=trackedPalm(aim,grip,bolt.side);
                    liveBolt=aim;
                }
            }
            renderBeltVisual(item,liveBolt,0,context,root);
        }
    }
    auto gun=smart_cast<CWeaponMagazined*>(actor.inventory().ActiveItem());
    auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
    if(gun&&gun->VRInternalKind()==5&&hud&&hud->m_parent_hud_item==gun) {
        const auto mask=gun->VRInternalState().live;
        for(unsigned chamber=0;chamber<6;++chamber)if(mask&(1u<<chamber)) {
            Fmatrix pose;if(internalDrumRoundPose(*gun,hud,chamber,pose))renderMagazine("internal_round_vog25",pose,context,root,32+chamber);
        }
    }

    // 3. Render held magazine/ammo proxy during active reload (locked to live render camera!)
    for(int side=0;side<2;++side) {
        const auto& handState=state.hands[side]; if(handState.index!=BeltAmmo) continue;
        auto item=smart_cast<CInventoryItem*>(Level().Objects.net_Find(handState.item));
        auto weapon=smart_cast<CWeapon*>(actor.inventory().ActiveItem());
        auto profile=magazineProfile(weapon);
        if(auto g=weapon?weapon->cast_weapon_magazined():nullptr)if(g->VRInternalKind())
            profile=equipmentConfig()->r_string(g->VRInternalProfile(),"round_profile");
        if(handState.reloadProfile.size())profile=handState.reloadProfile;
        Fmatrix livePose=handState.pose;
        if(hasControls) {
            Fmatrix aim; Fvector grip;
            if(hand(liveControls,side,camera,aim,grip)) {
                aim.c=trackedPalm(aim,grip,side);
                livePose.mul_43(aim,handState.reloadOffset);
            }
        }
        if(profile.size()) {
            renderMagazine(profile,livePose,context,root,side);
        }
        else if(item&&item->object().H_Parent()==&actor) renderBeltVisual(item,livePose,.10f,context,root);
    }

    // 4. Render Variant 1 + G1 3D Tactical Rig Pouches, Buckle, Procedural Quick Holders, Holster & Items!
    auto& pouches = vrRigPouchVisuals();
    pouches.ensureLoaded();
    const auto& fb = fullBodyWristSync();
    const bool bodyLive = fb.hasBodyHulls && (Device.dwFrame - fb.bodyFrameNum) <= 2;

    // A hand near a slot boundary can change the hover target every
    // frame. Ease only the visual highlight, once for the stereo pair.
    constexpr int hoverCount = int(BeltCount) + int(INV_SLOT_3) + 1;
    static float hoverGrowth[hoverCount]{};
    static const CActor* hoverOwner = nullptr;
    static u32 hoverFrame = u32(-1);
    if (hoverOwner != &actor || hoverFrame != Device.dwFrame) {
        const bool reset = hoverOwner != &actor || Device.dwFrame - hoverFrame > 1;
        const float step = 1.44f * std::clamp(Device.fTimeDelta, 0.f, 1.f / 30.f);
        for (int i = 0; i < hoverCount; ++i) {
            const float target = (state.hover[0] == i || state.hover[1] == i) ? .16f : 0.f;
            hoverGrowth[i] = reset ? target :
                hoverGrowth[i] + std::clamp(target - hoverGrowth[i], -step, step);
        }
        hoverOwner = &actor;
        hoverFrame = Device.dwFrame;
    }
    auto hoverScale = [](int hoverId) -> float {
        return (hoverId >= 0 && hoverId < hoverCount) ? 1.f + hoverGrowth[hoverId] : 1.f;
    };
    auto slotBusy = [&](int idx) -> bool {
        return state.hands[0].index == idx || state.hands[1].index == idx;
    };
    auto localRotPose = [](const Fmatrix& base, float hDeg, float pDeg, float bDeg, float dx = 0.f, float dy = 0.f, float dz = 0.f) -> Fmatrix {
        Fmatrix loc, out;
        const auto layout = equipmentLayout();
        loc.setHPB(deg2rad(layout.lateral(hDeg)), deg2rad(pDeg), deg2rad(layout.lateral(bDeg)));
        loc.c.set(layout.lateral(dx), dy, dz);
        out.mul_43(base, loc);
        return out;
    };

    // 4a. Front-center COBRA Tactical Belt Buckle on conformal waist belt (bold 1.30x presence!)
    if (bodyLive) {
        Fmatrix buckleFrame;
        if (fb.evalWaistFrame(0.f, 0.f, 0.0125f, buckleFrame)) {
            VrRigPouchVisuals::draw(pouches.beltBuckle, buckleFrame, 1.30f, 1.30f, 1.30f, context, root);
        }
    }

    // 4b. Chest Upper-Left: Detector Holder + ALL 4 Detectors (Echo/Bear/Veles/Svarog) upright with screen facing OUTWARD!
    {
        constexpr float kDetScale = 1.22f;
        const Fmatrix detMount = localRotPose(beltMountWorldFrame(BeltDetector, body), 0.f, 0.f, 6.f);
        VrRigPouchVisuals::draw(pouches.detectorHolder, detMount, kDetScale, kDetScale, kDetScale, context, root);
        if (auto item = beltItem(actor, BeltDetector); item && !slotBusy(BeltDetector)) {
            auto det = smart_cast<CCustomDetector*>(item);
            if (!det || !det->IsWorking()) {
                // dev_detector_1..4.ogf: +Y = screen face, +Z = top/antenna end.
                // Map local +Y -> +Z(outward), local +Z -> +Y(up), local +X -> -X (det = +1 pure rotation!)
                Fmatrix rotDet; rotDet.identity();
                rotDet.i.set(-1.f, 0.f, 0.f);
                rotDet.j.set( 0.f, 0.f, 1.f);
                rotDet.k.set( 0.f, 1.f, 0.f);
                rotDet.c.set(0.f, 0.020f, 0.005f);
                Fmatrix itemPose; itemPose.mul_43(detMount, rotDet);
                renderBeltVisual(item, itemPose, 0.134f * hoverScale(BeltDetector), context, root);
            }
        }
    }

    // 4c. Chest Upper-Right: Sculpted Leather Knife Sheath (canted 15 deg) + Knife (orientation kept as-is!)
    {
        constexpr float kKnifeScale = 1.18f;
        const Fmatrix knifeMount = localRotPose(beltMountWorldFrame(BeltKnife, body), 0.f, 0.f, -15.f);
        VrRigPouchVisuals::draw(pouches.knifeSheath, knifeMount, kKnifeScale, kKnifeScale, kKnifeScale, context, root);
        if (auto item = beltItem(actor, BeltKnife); item && item != actor.inventory().ActiveItem() && !slotBusy(BeltKnife)) {
            Fmatrix itemPose = localRotPose(knifeMount, 0.f, 90.f, 0.f, 0.f, 0.064f, 0.003f);
            if(copvr::mirrorWeaponsEnabled()) itemPose.i.invert();
            renderBeltVisual(item, itemPose, 0.252f * hoverScale(BeltKnife), context, root);
        }
    }

    // 4d. Chest Far-Right Flank (G1): Tactical Grenade Carabiner Clip + F-1 / RGD-5
    {
        constexpr float kGrenScale = 1.20f;
        const Fmatrix grenMount = beltMountWorldFrame(BeltGrenade, body);
        VrRigPouchVisuals::draw(pouches.grenadeClip, grenMount, kGrenScale, kGrenScale, kGrenScale, context, root);
        if (auto item = beltItem(actor, BeltGrenade); item && item != actor.inventory().ActiveItem() && !slotBusy(BeltGrenade)) {
            const Fmatrix itemPose = localRotPose(grenMount, 20.f, 0.f, 0.f, 0.f, -0.080f, 0.017f);
            renderBeltVisual(item, itemPose, 0.128f * hoverScale(BeltGrenade), context, root);
        }
    }

    // 4e. Quick Slots 0..3 (Chest Q0/Q1 + Waist Q2/Q3) — Scaled 1.22x for bold, tactile VR presence!
    constexpr float kQScale = 1.22f;
    for (int q = 0; q < 4; ++q) {
        const int idx = BeltQuick0 + q;
        const auto& trip=quickProxies()[q];
        auto item=trip.busy()?quickOwned(actor,trip):beltItem(actor,idx);
        if(!item) continue;
        const Fmatrix mount=beltMountWorldFrame(idx,body);
        const float hs=trip.busy()?1.f:hoverScale(idx);
        const bool inHand=trip.phase==QuickProxy::Held;
        if(inHand && !trip.customVisual) renderBeltVisual(item,trip.pose,0.f,context,root);
        // Keep the pouch on the rig. Only its contents move. Blend into the
        // exact live anchor used for this item, including its mesh correction.
        auto dock=[&](const Fmatrix& target) {
            if(!trip.busy()) return target;
            if(trip.phase==QuickProxy::Flight) return trip.pose;
            const float t=trip.progress();
            Fquaternion a,b,r;
            a.set(trip.pose); b.set(target); r.slerp(a,b,t);
            Fmatrix pose; pose.rotation(r);
            pose.c.lerp(trip.pose.c,target.c,t);
            const float arc=4.f*t*(1.f-t);
            pose.c.mad(mount.k,.10f*arc);
            pose.c.y+=.16f*arc;
            return pose;
        };
        const char* sect = item->object().cNameSect().c_str();
        const bool isBandage  = (sect && strstr(sect, "bandage")  != nullptr);
        const bool isConserva = (sect && strstr(sect, "conserva") != nullptr);
        const bool isVodka    = (sect && strstr(sect, "vodka")    != nullptr);
        const bool isEnergy   = (sect && (strstr(sect, "energy") || strstr(sect, "drink")));
        const bool isKolbasa  = (sect && strstr(sect, "kolbasa")  != nullptr);
        const bool isBread    = (sect && strstr(sect, "bread")    != nullptr);
        const bool isAntirad  = (sect && strstr(sect, "antirad")  != nullptr);
        const SyretteVariant sv = classifySyretteSection(sect);
        const bool isAi2 = isAi2MedkitVariant(sv);
        const bool isSyr = (!isAntirad && !isAi2 && sv != SyretteVariant::None);

        if (isAi2) {
            const Fmatrix cradlePose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.017f, 0.010f);
            VrRigPouchVisuals::draw(pouches.quickCradle[q], cradlePose, 0.88f * kQScale, 0.96f * kQScale, 0.56f * kQScale, context, root);
            if(inHand) continue;
            const Fmatrix ai2Pose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.005f, 0.012f);
            vrAi2Visuals().renderOnBelt(item, dock(ai2Pose), hs, context, root, q);
        } else if (isSyr) {
            const Fmatrix colPose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.026f, 0.017f);
            VrRigPouchVisuals::draw(pouches.quickSlim[q], colPose, 1.08f * kQScale, 1.00f * kQScale, 1.08f * kQScale, context, root);
            if(inHand) continue;
            const Fmatrix syrPose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.007f, 0.017f);
            vrSyretteVisuals().renderOnBelt(item, dock(syrPose), hs, context, root, q);
        } else if (isBandage) {
            const Fmatrix cradlePose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.016f, 0.012f);
            VrRigPouchVisuals::draw(pouches.quickCradle[q], cradlePose, 0.62f * kQScale, 1.00f * kQScale, 0.62f * kQScale, context, root);
            if(inHand) continue;
            Fmatrix rotBnd; rotBnd.identity();
            rotBnd.i.set(0.f, 1.f, 0.f);
            rotBnd.j.set(0.f, 0.f, 1.f);
            rotBnd.k.set(1.f, 0.f, 0.f);
            rotBnd.c.set(0.f, +0.006f, 0.012f);
            Fmatrix bndPose; bndPose.mul_43(mount, rotBnd);
            renderBeltVisual(item, dock(bndPose), 0.144f * hs, context, root);
        } else if (isConserva) {
            const Fmatrix cradlePose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.015f, 0.012f);
            VrRigPouchVisuals::draw(pouches.quickCradle[q], cradlePose, 0.96f * kQScale, 0.94f * kQScale, 0.68f * kQScale, context, root);
            if(inHand) continue;
            Fmatrix rotTin; rotTin.identity();
            rotTin.i.set(1.f,  0.f, 0.f);
            rotTin.j.set(0.f,  0.f, 1.f);
            rotTin.k.set(0.f, -1.f, 0.f);
            rotTin.c.set(0.f, +0.004f, 0.012f);
            Fmatrix tinPose; tinPose.mul_43(mount, rotTin);
            if(!vrConsumableVisuals().renderOnBelt(item,dock(tinPose),.086f*hs,q,context,root))
                renderBeltVisual(item, dock(tinPose), 0.086f * hs, context, root);
        } else if (isVodka || isEnergy) {
            const float targetH = isVodka ? 0.186f : 0.162f;
            const float sx = isVodka ? 1.04f : 1.22f;
            const Fmatrix colPose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.032f, 0.024f);
            VrRigPouchVisuals::draw(pouches.quickWide[q], colPose, sx * kQScale, 1.04f * kQScale, sx * kQScale, context, root);
            if(inHand) continue;
            const Fmatrix itemPose = localRotPose(mount, isEnergy ? -45.f : 0.f, 0.f, 0.f, 0.f, +0.012f, 0.024f);
            if(!vrConsumableVisuals().renderOnBelt(item,dock(itemPose),targetH*hs,q,context,root))
                renderBeltVisual(item, dock(itemPose), targetH * hs, context, root);
        } else if (isKolbasa || isBread || isAntirad) {
            const bool boxy = isBread || isAntirad;
            if (boxy) {
                const Fmatrix cradlePose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.015f, 0.013f);
                VrRigPouchVisuals::draw(pouches.quickCradle[q], cradlePose, 0.88f * kQScale, 0.98f * kQScale, 0.66f * kQScale, context, root);
                if(inHand) continue;
            } else {
                const Fmatrix colPose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.029f, 0.022f);
                VrRigPouchVisuals::draw(pouches.quickWide[q], colPose, 1.16f * kQScale, 1.02f * kQScale, 1.16f * kQScale, context, root);
                if(inHand) continue;
            }
            Fmatrix rotZUp; rotZUp.identity();
            rotZUp.i.set(1.f, 0.f,  0.f);
            rotZUp.j.set(0.f, 0.f, -1.f);
            rotZUp.k.set(0.f, 1.f,  0.f);
            // Raise the loaf above the lip while keeping its base inside the cradle.
            rotZUp.c.set(0.f, isBread ? .044f : .006f, isBread ? .023f : (boxy ? .013f : .022f));
            Fmatrix itemPose; itemPose.mul_43(mount, rotZUp);
            renderBeltVisual(item, dock(itemPose), (isBread ? .218f : (isKolbasa ? .176f : .140f)) * hs, context, root);
        } else {
            const float targetSize = 0.132f;
            float w = 0.062f, h = 0.115f, d = 0.062f;
            Fmatrix autoRot; autoRot.identity();
            if (auto* vis = item->object().Visual()) {
                Fvector ext; vis->getVisData().box.getsize(ext);
                const float maxE = _max(0.01f, _max(ext.x, _max(ext.y, ext.z)));
                const float sc = targetSize / maxE;
                if (ext.z > ext.y * 1.15f && ext.z >= ext.x) {
                    autoRot.i.set(1.f, 0.f, 0.f); autoRot.j.set(0.f, 0.f, -1.f); autoRot.k.set(0.f, 1.f, 0.f);
                    w = ext.x * sc; h = ext.z * sc; d = ext.y * sc;
                } else if (ext.x > ext.y * 1.15f && ext.x > ext.z) {
                    autoRot.i.set(0.f, 1.f, 0.f); autoRot.j.set(0.f, 0.f, 1.f); autoRot.k.set(1.f, 0.f, 0.f);
                    w = ext.z * sc; h = ext.x * sc; d = ext.y * sc;
                } else {
                    w = ext.x * sc; h = ext.y * sc; d = ext.z * sc;
                }
            }
            const bool isTallCyl = (h >= _max(w, d) * 1.18f);
            if (isTallCyl) {
                const float sx = _max(0.80f, _min(1.85f, (w + 0.008f) / 0.054f));
                const float sz = _max(0.80f, _min(1.85f, (d + 0.008f) / 0.054f));
                const Fmatrix holdPose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.029f, 0.022f);
                VrRigPouchVisuals::draw(pouches.quickWide[q], holdPose, sx, 1.00f * kQScale, sz, context, root);
                if(inHand) continue;
                autoRot.c.set(0.f, +0.007f, 0.022f);
                Fmatrix itemPose; itemPose.mul_43(mount, autoRot);
                renderBeltVisual(item, dock(itemPose), targetSize * hs, context, root);
            } else {
                const float sx = _max(0.68f, _min(1.75f, (w + 0.010f) / 0.090f));
                const float sz = _max(0.68f, _min(1.90f, (d + 0.010f) / 0.050f));
                const Fmatrix holdPose = localRotPose(mount, 0.f, 0.f, 0.f, 0.f, +0.015f, 0.014f);
                VrRigPouchVisuals::draw(pouches.quickCradle[q], holdPose, sx, 0.96f * kQScale, sz, context, root);
                if(inHand) continue;
                autoRot.c.set(0.f, +0.003f, 0.014f);
                Fmatrix itemPose; itemPose.mul_43(mount, autoRot);
                renderBeltVisual(item, dock(itemPose), targetSize * hs, context, root);
            }
        }
    }

    // 4f. Waist Left-Hip (9:45): Bold Soviet Canvas Ammo Pouch (1.26x) + live magazine/shell/VOG peeking out!
    {
        constexpr float kAmmoScale = 1.26f;
        const Fmatrix ammoMount = beltMountWorldFrame(BeltAmmo, body);
        VrRigPouchVisuals::draw(pouches.ammoPouch, ammoMount, kAmmoScale, kAmmoScale, kAmmoScale, context, root);
        if (auto ammoItem = beltItem(actor, BeltAmmo); ammoItem && !slotBusy(BeltAmmo)) {
            auto weapon = smart_cast<CWeapon*>(actor.inventory().ActiveItem());
            auto profile = magazineProfile(weapon);
            if (auto g = weapon ? weapon->cast_weapon_magazined() : nullptr) {
                if (g->VRInternalKind()) profile = equipmentConfig()->r_string(g->VRInternalProfile(), "round_profile");
            }
            if (launcherProfile(weapon).size()) profile = equipmentConfig()->r_string(launcherProfile(weapon), "round_profile");
            const float hs = hoverScale(BeltAmmo);
            if (profile.size()) {
                Fmatrix magPose = localRotPose(ammoMount, 90.f, 0.f, -12.f, 0.f, 0.046f, 0.002f);
                // Only the pouch preview is scaled. Hand-held objects retain their authored size.
                float preview=1.04f;
                if(profile=="magazine_vr_wpn_pkm_hud") {
                    // Align the wide face with the long axis of the pouch.
                    magPose=localRotPose(ammoMount,0.f,0.f,0.f,0.f,.078f,0.f);
                    preview=.52f;
                } else if(profile=="internal_round_rocket" || launcherProfile(weapon).size() ||
                          profile=="internal_round_vog25") {
                    const bool large=profile=="internal_round_rocket";
                    const float tilt=deg2rad(equipmentLayout().lateral(large ? 5.f : 17.f));
                    const float cs=std::cos(tilt),sn=std::sin(tilt);
                    Fmatrix local;
                    local.identity();
                    local.i.set(cs,-sn,0);
                    local.j.set(0,0,-1);
                    local.k.set(sn,cs,0);
                    local.c.set(0,large ? .072f : .074f,0);
                    magPose.mul_43(ammoMount,local);
                    preview=large ? .405f : .96f;
                }
                const float scale=preview*hs;
                magPose.i.mul(scale); magPose.j.mul(scale); magPose.k.mul(scale);
                renderMagazine(profile, magPose, context, root, 40);
            } else {
                const Fmatrix boxPose = localRotPose(ammoMount, 0.f, 0.f, 0.f, 0.f, 0.046f, 0.003f);
                renderBeltVisual(ammoItem, boxPose, 0.108f * hs, context, root);
            }
        }
    }

    // 4g. Waist Right-Hip (2:15, exact mirror of Ammo Pouch — well clear of Q3!): Canvas Bolt Pouch (1.28x) + peeking Bolt!
    {
        constexpr float kBoltScale = 1.28f;
        const Fmatrix boltMount = beltMountWorldFrame(BeltBolt, body);
        VrRigPouchVisuals::draw(pouches.boltPouch, boltMount, kBoltScale, kBoltScale, kBoltScale, context, root);
        if (auto item = beltItem(actor, BeltBolt); item && item != actor.inventory().ActiveItem() && !slotBusy(BeltBolt)) {
            const Fmatrix boltPose = localRotPose(boltMount, 0.f, 0.f, 12.f, 0.f, 0.048f, 0.003f);
            renderBeltVisual(item, boltPose, 0.092f * hoverScale(BeltBolt), context, root);
        }
    }

    // 4h. Left Thigh (9 o'clock): Binocular Case (1.24x) + Binocular (eyepieces UP, lenses DOWN inside case!)
    {
        constexpr float kBinocScale = 1.24f;
        const Fmatrix binocMount = beltMountWorldFrame(BeltBinocular, body);
        VrRigPouchVisuals::draw(pouches.binocCase, binocMount, kBinocScale, kBinocScale, kBinocScale, context, root);
        if (auto item = beltItem(actor, BeltBinocular); item && item != actor.inventory().ActiveItem() && !slotBusy(BeltBinocular)) {
            Fmatrix rotBin; rotBin.identity();
            rotBin.i.set(1.f,  0.f, 0.f);
            rotBin.j.set(0.f,  0.f, 1.f);
            rotBin.k.set(0.f, -1.f, 0.f);
            rotBin.c.set(0.f, 0.028f, 0.005f);
            Fmatrix bPose; bPose.mul_43(binocMount, rotBin);
            renderBeltVisual(item, bPose, 0.138f * hoverScale(BeltBinocular), context, root);
        }
    }

    // 4i. Thigh holster and pistol. Mirror the mesh independently of the mount.
    {
        constexpr float kHolsterScale = 1.26f;
        const Fmatrix holsterMount = beltMountWorldFrame(BeltHolster, body);
        VrRigPouchVisuals::draw(pouches.pistolHolster, holsterMount, kHolsterScale, kHolsterScale, kHolsterScale, context, root);
        if (auto* pistol = resolveHolsterPistol(actor); pistol && static_cast<CInventoryItem*>(pistol) != actor.inventory().ActiveItem() && !isExtraWeapon(pistol)) {
            if (auto* vis = pistol->Visual()) {
                const float sc = 0.96f * hoverScale(BeltHolster);
                Fmatrix pmPose=holsterPose(holsterMount);
                pmPose.i.mul(copvr::mirrorWeaponsEnabled() ? -sc : sc);
                pmPose.j.mul(sc); pmPose.k.mul(sc);
                // Anchor directly to pistol's true (xMid, slideTop, rearOfSlide) — immune to hidden silencer length in box.vMax.z!
                // At kHolsterScale=1.26, inner leather cavity spans X=[-0.045,+0.050], Y=[-0.073,+0.065], Z=[-0.012,+0.031] (center Z=+0.010).
                const Fbox& b = vis->getVisData().box;
                const float xMid = 0.5f * (b.vMin.x + b.vMax.x);
                const float ySlideTop = (b.vMax.y > 0.04f) ? b.vMax.y : 0.145f;
                const float zRear = (b.vMin.z < -0.01f) ? b.vMin.z : -0.055f;
                Fvector anchorOff; anchorOff.set(xMid, ySlideTop, zRear);
                Fvector worldOff; pmPose.transform_dir(worldOff, anchorOff);
                pmPose.c = holsterMount.c;
                pmPose.c.mad(holsterMount.i, equipmentLayout().lateral(-0.036f));
                pmPose.c.mad(holsterMount.j, +0.104f); // slide & trigger guard deep inside leather shell; grip & hammer cleanly above low-cut mouth!
                pmPose.c.mad(holsterMount.k, +0.010f); // dead-center in cavity Z thickness (zero clipping on either side)!
                pmPose.c.sub(worldOff);
                if (auto* k = vis->dcast_PKinematics()) k->CalculateBones(TRUE);
                submitEquipmentVisual(context, root, vis, pmPose);
            }
        }
    }

    // 4j. Both Shoulders (Slot 2 left back & Slot 3 right back — slung flat diagonally across the actual suit back
    //     behind spine/chestWorld so rifle buttstocks & barrels NEVER poke forward into peripheral vision or when looking down!)
    for (u16 wSlot : { u16(INV_SLOT_2), u16(INV_SLOT_3) }) {
        auto wItem = shoulderSlotWeapon(actor, wSlot);
        if (!wItem || wItem == actor.inventory().ActiveItem() || isExtraWeapon(smart_cast<CWeapon*>(wItem))) continue;
        const auto& s = (wSlot == INV_SLOT_2) ? cfg.weaponLeft : cfg.weaponRight;
        const float hs = hoverScale(BeltCount + wSlot);
        const float visSize = (smart_cast<CWeaponPistol*>(wItem) != nullptr) ? _min(s.size, .24f) : s.size;
        Fmatrix wPose=shoulderMount(body,wSlot);
        if(copvr::mirrorWeaponsEnabled()) wPose.i.mul(-1.f);
        renderBeltVisual(wItem, wPose, visSize * hs, context, root, false);
    }
}
}
