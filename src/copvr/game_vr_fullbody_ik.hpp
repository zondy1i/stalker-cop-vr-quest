#pragma once
#if defined(XR_PLATFORM_ANDROID)
#include "temporal_api.hpp"
#endif
#include "game_vr_body.hpp"
#include "game_vr_arms.hpp"
#include "upper_limb.hpp"
#include "xrGame/Level.h"
#include "Include/xrRender/Kinematics.h"
#include "Include/xrRender/KinematicsAnimated.h"
#include "xrCore/FMesh.hpp"
#include <algorithm>
#include <cmath>

namespace copvr_game {

// Procedural 3-point Full-Body VR IK (Boneworks / VRIK / FRIK style) for S.T.A.L.K.E.R. CoP X-Ray bip01_* skeletons.
// Renders the player's actual Stalker suit (Zarya / SEVA / Berill / Exoskeleton) with:
//   - Collapsed head/neck (zero camera clipping) & collapsed 3rd-person hands (seamlessly meets high-detail HUD gloved hands + Casio watch!)
//   - Pelvis crouch + forward/side spine lean + natural head-to-chest twist
//   - Analytical 2-bone Arm IK (clavicle subtle shrug + upperarm + forearm) tracking live HUD wrists
//   - Procedural alternating footsteps (walk + turn-in-place) with terrain RayPick + Analytical 2-bone Leg IK (thigh + calf + ground-aligned foot)
struct VrFullBodyRig {
    shared_str visualName;
    IRenderVisual* visual = nullptr;
    u32 lastSolvedFrame = u32(-1);
    bool flipYaw = false;

    // Measured reference skeleton
    u16 boneCount = 0;
    xr_vector<Fmatrix> refPose;
    xr_vector<Fmatrix> localFromParent;
    xr_vector<u16> parentId;
    xr_vector<u16> topoOrder;
    xr_vector<Fmatrix> solvedPose;
    xr_vector<u8> collapseGroup; // 0 = normal, 1 = head/neck, 2 = left hand, 3 = right hand

    // Key bip01 bone indices
    u16 bRoot = BI_NONE, bPelvis = BI_NONE;
    u16 bSpine = BI_NONE, bSpine1 = BI_NONE, bSpine2 = BI_NONE;
    u16 bNeck = BI_NONE, bHead = BI_NONE;
    u16 bClav[2]{BI_NONE, BI_NONE}, bUpper[2]{BI_NONE, BI_NONE}, bForearm[2]{BI_NONE, BI_NONE}, bHand[2]{BI_NONE, BI_NONE};
    u16 bThigh[2]{BI_NONE, BI_NONE}, bCalf[2]{BI_NONE, BI_NONE}, bFoot[2]{BI_NONE, BI_NONE};

    // Measured bone lengths (model space, unscaled)
    float headRefY = 1.62f;
    float pelvisRefY = 0.94f;
    float footRefY = 0.09f;
    float refShoulderMidX = 0.f;
    float refShoulderMidZ = 0.f;
    float upperArmLen[2]{0.29f, 0.29f};
    float forearmLen[2]{0.26f, 0.26f};
    float thighLen[2]{0.42f, 0.42f};
    float calfLen[2]{0.41f, 0.41f};
    float stanceHalfWidth = 0.125f;

    // Procedural foot stepping state (world space)
    struct FootState {
        bool init = false;
        bool stepping = false;
        Fvector planted{};
        Fvector start{};
        Fvector target{};
        float progress = 1.f;
        float yaw = 0.f;
        float startYaw = 0.f;
        float targetYaw = 0.f;
        float stepLift = 0.08f;
    };
    FootState feet[2]{};
    const void* lastOwner = nullptr;
    float smoothGroundY = 0.f;
    float standEyeAboveGround = 1.58f;
    float smoothLookDown = 0.f;
    float smoothCrouchDrop = 0.f;
    float suitChestFrontR = 0.16f;
    float suitWaistFrontR = 0.15f;
    float gaitPhase = 0.f;
    float gaitBlend = 0.f;
    Fvector smoothMoveDir{0.f, 0.f, 1.f};
    bool groundInit = false;
    Fmatrix cachedWorld{};

    // Measured reference forearm dorsal normal + exact hinge-plane bind offsets for zero-roll, zero-pinch Arm IK!
    copvr::Vec3 refForearmDorsalLocal[2]{{0.f, 1.f, 0.f}, {0.f, 1.f, 0.f}};
    bool hasRefForearmDorsal[2]{false, false};
    Fmatrix upperLocalFromAnat[2]{Fidentity, Fidentity};
    Fmatrix foreLocalFromAnat[2]{Fidentity, Fidentity};
    bool hasArmAnat[2]{false, false};
    copvr::limb::State limbState[2]{};
    copvr::Vec3 bindDorsal[2]{};

    struct BoneSlot {
        VrFullBodyRig* rig = nullptr;
        u16 bone = 0;
    };
    xr_vector<BoneSlot> boneSlots;

    static void applyBoneCb(CBoneInstance* B) {
        auto* slot = static_cast<BoneSlot*>(B->callback_param());
        if (!slot || !slot->rig || slot->bone >= slot->rig->solvedPose.size()) return;
        B->mTransform = slot->rig->solvedPose[slot->bone];
    }

    static bool isDescendantOf(IKinematics* k, u16 bone, u16 ancestor) {
        if (ancestor == BI_NONE || bone == BI_NONE) return false;
        u16 cur = bone;
        const u16 maxBones = k->LL_BoneCount();
        for (int i = 0; i < 48 && cur != BI_NONE && cur < maxBones; ++i) {
            if (cur == ancestor) return true;
            cur = k->LL_GetData(cur).GetParentID();
        }
        return false;
    }

    static Fmatrix makeCollapsed(const Fvector& pos) {
        Fmatrix m;
        m.i.set(0.f, 0.f, 0.f);
        m.j.set(0.f, 0.f, 0.f);
        m.k.set(0.f, 0.f, 0.f);
        m.c = pos;
        return m;
    }

    static float raycastGround(CActor& actor, float x, float refY, float z) {
        Fvector origin, dir;
        origin.set(x, refY + 0.65f, z);
        dir.set(0.f, -1.f, 0.f);
        collide::rq_result hit{};
        if (g_pGameLevel && Level().ObjectSpace.RayPick(origin, dir, 1.85f, collide::rqtStatic, hit, &actor)) {
            return origin.y - hit.range;
        }
        return refY;
    }

    void resetStepping() {
        feet[0] = FootState{};
        feet[1] = FootState{};
        gaitPhase = 0.f;
        gaitBlend = 0.f;
        groundInit = false;
    }

    void destroy() {
        if (visual) {
            if (auto k = visual->dcast_PKinematics()) {
                const u16 count = k->LL_BoneCount();
                for (u16 b = 0; b < count; ++b)
                    k->LL_GetBoneInstance(b).reset_callback();
            }
            GEnv.Render->model_Delete(visual);
            visual = nullptr;
        }
        visualName = "";
        boneCount = 0;
        refPose.clear();
        localFromParent.clear();
        parentId.clear();
        topoOrder.clear();
        solvedPose.clear();
        collapseGroup.clear();
        boneSlots.clear();
        lastSolvedFrame = u32(-1);
        resetStepping();
    }

    void buildTopoOrder() {
        topoOrder.clear();
        topoOrder.reserve(boneCount);
        xr_vector<u8> visited(boneCount, 0);
        auto visit = [&](auto&& self, u16 b) -> void {
            if (b == BI_NONE || b >= boneCount || visited[b]) return;
            visited[b] = 1;
            const u16 p = parentId[b];
            if (p != BI_NONE && p < boneCount && p != b) self(self, p);
            topoOrder.push_back(b);
        };
        for (u16 b = 0; b < boneCount; ++b) visit(visit, b);
    }

    void ensure(CActor& actor) {
        const shared_str& wanted = actor.cNameVisual();
        if (!wanted.size()) { destroy(); return; }
        if (visual && visualName == wanted) return;
        destroy();

        visual = GEnv.Render->model_Create(wanted.c_str());
        if (!visual) return;
        visualName = wanted;
        headRefY = 1.62f;
        pelvisRefY = 0.94f;
        footRefY = 0.09f;
        refShoulderMidX = 0.f;
        refShoulderMidZ = 0.f;
        flipYaw = false;

        auto k = visual->dcast_PKinematics();
        if (!k) { destroy(); return; }

        // CRITICAL: Capture refPose from the true symmetric 3ds Max Biped BIND pose (`LL_GetBindTransform`),
        // NOT animated `norm_idle_1` / `norm_torso_0_aim_0`! CoP's combat idle twists the torso ~33 deg clockwise,
        // putting the left shoulder +13 cm forward and the right shoulder -13 cm backward (causing left arm to bend
        // while right arm locks straight on identical mirrored VR hand poses!).
        boneCount = k->LL_BoneCount();
        refPose.clear();
        k->LL_GetBindTransform(refPose);
        if (refPose.size() != boneCount) {
            k->CalculateBones_Invalidate();
            k->CalculateBones(TRUE);
            refPose.resize(boneCount);
            for (u16 b = 0; b < boneCount; ++b) refPose[b] = k->LL_GetBoneInstance(b).mTransform;
        }
        localFromParent.resize(boneCount);
        parentId.resize(boneCount);
        solvedPose.resize(boneCount);
        collapseGroup.assign(boneCount, 0);
        boneSlots.resize(boneCount);

        for (u16 b = 0; b < boneCount; ++b) {
            solvedPose[b] = refPose[b];
            parentId[b] = k->LL_GetData(b).GetParentID();
        }
        for (u16 b = 0; b < boneCount; ++b) {
            const u16 p = parentId[b];
            if (p != BI_NONE && p < boneCount) {
                Fmatrix invP;
                invP.invert(refPose[p]);
                localFromParent[b].mul_43(invP, refPose[b]);
            } else {
                localFromParent[b] = refPose[b];
            }
        }
        buildTopoOrder();

        bRoot = k->LL_GetBoneRoot();
        bPelvis = k->LL_BoneID("bip01_pelvis");
        bSpine = k->LL_BoneID("bip01_spine");
        bSpine1 = k->LL_BoneID("bip01_spine1");
        bSpine2 = k->LL_BoneID("bip01_spine2");
        bNeck = k->LL_BoneID("bip01_neck");
        bHead = k->LL_BoneID("bip01_head");

        bClav[0] = k->LL_BoneID("bip01_l_clavicle");
        bUpper[0] = k->LL_BoneID("bip01_l_upperarm");
        bForearm[0] = k->LL_BoneID("bip01_l_forearm");
        bHand[0] = k->LL_BoneID("bip01_l_hand");

        bClav[1] = k->LL_BoneID("bip01_r_clavicle");
        bUpper[1] = k->LL_BoneID("bip01_r_upperarm");
        bForearm[1] = k->LL_BoneID("bip01_r_forearm");
        bHand[1] = k->LL_BoneID("bip01_r_hand");

        bThigh[0] = k->LL_BoneID("bip01_l_thigh");
        bCalf[0] = k->LL_BoneID("bip01_l_calf");
        bFoot[0] = k->LL_BoneID("bip01_l_foot");

        bThigh[1] = k->LL_BoneID("bip01_r_thigh");
        bCalf[1] = k->LL_BoneID("bip01_r_calf");
        bFoot[1] = k->LL_BoneID("bip01_r_foot");

        if (bHead != BI_NONE && refPose[bHead].c.y > 0.9f && refPose[bHead].c.y < 2.2f)
            headRefY = refPose[bHead].c.y;
        else if (bNeck != BI_NONE && refPose[bNeck].c.y > 0.8f && refPose[bNeck].c.y < 2.1f)
            headRefY = refPose[bNeck].c.y + 0.12f;

        if (bPelvis != BI_NONE && refPose[bPelvis].c.y > 0.4f && refPose[bPelvis].c.y < 1.5f)
            pelvisRefY = refPose[bPelvis].c.y;

        if (bFoot[0] != BI_NONE && bFoot[1] != BI_NONE) {
            footRefY = _max(0.04f, _min(0.18f, 0.5f * (refPose[bFoot[0]].c.y + refPose[bFoot[1]].c.y)));
            const float dx = refPose[bFoot[1]].c.x - refPose[bFoot[0]].c.x;
            const float dz = refPose[bFoot[1]].c.z - refPose[bFoot[0]].c.z;
            stanceHalfWidth = _max(0.10f, _min(0.17f, 0.5f * sqrtf(dx * dx + dz * dz)));
        }

        if (bClav[0] != BI_NONE && bClav[1] != BI_NONE) {
            // In bodyFrame +X is right. If right clavicle sits at negative X, flip 180 deg around Y.
            flipYaw = (refPose[bClav[1]].c.x < refPose[bClav[0]].c.x);
        }
        if (bUpper[0] != BI_NONE && bUpper[1] != BI_NONE) {
            refShoulderMidX = 0.5f * (refPose[bUpper[0]].c.x + refPose[bUpper[1]].c.x);
            refShoulderMidZ = 0.5f * (refPose[bUpper[0]].c.z + refPose[bUpper[1]].c.z);
        }

        for (int s = 0; s < 2; ++s) {
            if (bUpper[s] != BI_NONE && bForearm[s] != BI_NONE)
                upperArmLen[s] = _max(0.18f, refPose[bUpper[s]].c.distance_to(refPose[bForearm[s]].c));
            if (bForearm[s] != BI_NONE && bHand[s] != BI_NONE)
                forearmLen[s] = _max(0.18f, refPose[bForearm[s]].c.distance_to(refPose[bHand[s]].c));
            if (bThigh[s] != BI_NONE && bCalf[s] != BI_NONE)
                thighLen[s] = _max(0.25f, refPose[bThigh[s]].c.distance_to(refPose[bCalf[s]].c));
            if (bCalf[s] != BI_NONE && bFoot[s] != BI_NONE)
                calfLen[s] = _max(0.25f, refPose[bCalf[s]].c.distance_to(refPose[bFoot[s]].c));

            // Measure exact anatomical dorsal normal AND hinge-plane bind offsets from the suit's own reference pose!
            // Building upperarm/forearm orientations directly from the true 1-DOF elbow hinge plane eliminates
            // rotateSegment roll drift, gimbal flips, and elbow candy-wrapper pinching!
            hasRefForearmDorsal[s] = false;
            hasArmAnat[s] = false;
            limbState[s] = {};
            bindDorsal[s] = {};

            if (bUpper[s] != BI_NONE && bForearm[s] != BI_NONE && bHand[s] != BI_NONE) {
                const float sideSign = (s == 0) ? -1.f : 1.f;
                const copvr::Vec3 mR = flipYaw ? copvr::Vec3{-1.f, 0.f, 0.f} : copvr::Vec3{1.f, 0.f, 0.f};
                const copvr::Vec3 mF = flipYaw ? copvr::Vec3{0.f, 0.f, -1.f} : copvr::Vec3{0.f, 0.f, 1.f};
                const copvr::Vec3 refU = copvr::unit(vec(refPose[bForearm[s]].c) - vec(refPose[bUpper[s]].c));
                const copvr::Vec3 refL = copvr::unit(vec(refPose[bHand[s]].c) - vec(refPose[bForearm[s]].c));
                const copvr::Vec3 anatBackOut = copvr::unit(mF * -0.85f + mR * (sideSign * 0.52f));

                copvr::Vec3 refHinge{};
                const copvr::Vec3 rawCross = copvr::cross(refU, refL);
                if (rawCross.length() > 0.08f) {
                    const copvr::Vec3 candHinge = copvr::unit(rawCross);
                    const copvr::Vec3 candOut = copvr::unit(copvr::cross(refU, candHinge));
                    if (copvr::dot(candOut, anatBackOut) > 0.05f) {
                        refHinge = candHinge;
                    }
                }
                if (refHinge.length() < 0.5f) {
                    copvr::Vec3 backPerp = anatBackOut - refU * copvr::dot(anatBackOut, refU);
                    if (backPerp.length() < 0.15f) backPerp = mR * sideSign;
                    backPerp = copvr::unit(backPerp);
                    refHinge = copvr::unit(copvr::cross(backPerp, refU));
                }
                const copvr::Vec3 refUOut = copvr::unit(copvr::cross(refU, refHinge));
                const copvr::Vec3 refLOut = copvr::unit(copvr::cross(refL, refHinge));
                if (refHinge.length() > 0.5f && refUOut.length() > 0.5f && refLOut.length() > 0.5f) {
                    Fvector zero; zero.set(0.f, 0.f, 0.f);
                    Fmatrix refUAnat, refLAnat, invUAnat, invLAnat;
                    refUAnat.set(vec(refHinge), vec(refUOut), vec(refU), zero);
                    refLAnat.set(vec(refHinge), vec(refLOut), vec(refL), zero);
                    invUAnat.invert(refUAnat);
                    invLAnat.invert(refLAnat);
                    Fmatrix refURot = refPose[bUpper[s]];   refURot.c = zero;
                    Fmatrix refLRot = refPose[bForearm[s]]; refLRot.c = zero;
                    upperLocalFromAnat[s].mul_43(invUAnat, refURot);
                    foreLocalFromAnat[s].mul_43(invLAnat, refLRot);
                    hasArmAnat[s] = true;
                }

                // Measure exact symmetric anatomical dorsal (back-of-hand) normal in bForearm[s] local space!
                // Prefer full index/middle/pinky palmBasis if present; otherwise use exact symmetric hinge normal
                // (`refHinge * -sideSign`, which is +Up in T-pose and ±Right in arms-down A-pose — zero thumb-pitch bias!).
                copvr::Vec3 dorsalModel{};
                auto pb = palm(k, refPose, bHand[s], s);
                if (pb.valid) {
                    dorsalModel = pb.y;
                } else if (refHinge.length() > 0.5f) {
                    dorsalModel = refHinge * (-sideSign);
                } else {
                    dorsalModel = mR * sideSign;
                }
                if (hasArmAnat[s]) {
                    bindDorsal[s] = copvr::unit({copvr::dot(dorsalModel, refHinge),
                        copvr::dot(dorsalModel, refLOut), 0.f});
                }
                Fmatrix invRefF;
                invRefF.invert(refPose[bForearm[s]]);
                Fvector dLocal;
                invRefF.transform_dir(dLocal, vec(dorsalModel));
                if (dLocal.square_magnitude() > 1e-4f) {
                    dLocal.normalize();
                    refForearmDorsalLocal[s] = vec(dLocal);
                    hasRefForearmDorsal[s] = true;
                }
            }
        }

        // Tag collapsed bone groups:
        // CRITICAL: In 3ds Max Biped (X-Ray), bip01_l_clavicle & bip01_r_clavicle are CHILDREN of bip01_neck!
        // Never collapse descendants of bNeck — ONLY collapse bHead + its descendants (head/face/gasmask),
        // and collapse 3rd-person hands (bHand[0/1] + fingers) so high-detail HUD gloves sit seamlessly on the sleeves!
        for (u16 b = 0; b < boneCount; ++b) {
            if (isDescendantOf(k, b, bHead))
                collapseGroup[b] = 1;
            else if (isDescendantOf(k, b, bHand[0]))
                collapseGroup[b] = 2;
            else if (isDescendantOf(k, b, bHand[1]))
                collapseGroup[b] = 3;
            boneSlots[b] = {this, b};
            k->LL_GetBoneInstance(b).set_callback(bctCustom, applyBoneCb, &boneSlots[b], TRUE);
        }

        // Measure the exact 2D convex-hull cross-section of the suit's real .ogf forearm sleeves in bind-local bone space!
        buildSleeveHulls(k, wanted);

        Msg("* CoPVR FullBodyIK: loaded %s bones=%u headY=%.2f pelvisY=%.2f armsL=%.2f/%.2f armsR=%.2f/%.2f shL=(%.2f,%.2f,%.2f) shR=(%.2f,%.2f,%.2f) flip=%d",
            wanted.c_str(), u32(boneCount), headRefY, pelvisRefY,
            upperArmLen[0], forearmLen[0], upperArmLen[1], forearmLen[1],
            bUpper[0] != BI_NONE ? refPose[bUpper[0]].c.x : 0.f,
            bUpper[0] != BI_NONE ? refPose[bUpper[0]].c.y : 0.f,
            bUpper[0] != BI_NONE ? refPose[bUpper[0]].c.z : 0.f,
            bUpper[1] != BI_NONE ? refPose[bUpper[1]].c.x : 0.f,
            bUpper[1] != BI_NONE ? refPose[bUpper[1]].c.y : 0.f,
            bUpper[1] != BI_NONE ? refPose[bUpper[1]].c.z : 0.f,
            int(flipYaw));
    }

    // Extract the exact 3D skinned sleeve geometry from the player's loaded suit .ogf (works for ANY vanilla or mod outfit!)
    // and compute a taut 2D polar convex-hull envelope r(slice, angle) in bip01_{l,r}_forearm bind-local space.
    void buildSleeveHulls(IKinematics* k, const shared_str& wanted) {
        auto& sync = fullBodyWristSync();
        sync.hasSleeveHull[0] = sync.hasSleeveHull[1] = false;
        sync.hasBodyHulls = false;
        sync.isExoSuit = false;
        if (!k || !wanted.size()) return;

        xr_vector<Fmatrix> bind;
        k->LL_GetBindTransform(bind);

        constexpr int kS = FullBodyWristSync::kSleeveSlices;
        constexpr int kA = FullBodyWristSync::kSleeveAngs;
        constexpr int kBA = FullBodyWristSync::kBodyAngs;
        constexpr int kCS = FullBodyWristSync::kChestSlices;
        constexpr int kTS = FullBodyWristSync::kThighSlices;

        Fmatrix invBindF[2]{Fidentity, Fidentity};
        Fvector axX[2]{}, axY[2]{}, axZ[2]{};
        float len[2]{0.25f, 0.25f};
        bool armOk[2]{false, false};
        float rawR[2][kS][kA]{};
        u32 hitCount[2]{0, 0};

        for (int s = 0; s < 2; ++s) {
            if (bForearm[s] == BI_NONE || bHand[s] == BI_NONE ||
                bForearm[s] >= bind.size() || bHand[s] >= bind.size()) continue;
            invBindF[s].invert(bind[bForearm[s]]);
            Fvector wLocal;
            invBindF[s].transform_tiny(wLocal, bind[bHand[s]].c);
            const float L = wLocal.magnitude();
            if (L < 0.08f) continue;
            len[s] = L;
            axZ[s] = wLocal; axZ[s].div(L);

            Fvector xDir = hasRefForearmDorsal[s] ? vec(refForearmDorsalLocal[s]) : Fvector().set(0.f, 1.f, 0.f);
            xDir.mad(axZ[s], -xDir.dotproduct(axZ[s]));
            if (xDir.square_magnitude() < 1e-4f) {
                xDir.set(1.f, 0.f, 0.f);
                xDir.mad(axZ[s], -xDir.dotproduct(axZ[s]));
            }
            if (xDir.square_magnitude() < 1e-4f) {
                xDir.set(0.f, 0.f, 1.f);
                xDir.mad(axZ[s], -xDir.dotproduct(axZ[s]));
            }
            xDir.normalize_safe();
            axX[s] = xDir;
            axY[s].crossproduct(axZ[s], axX[s]);
            axY[s].normalize_safe();

            sync.sleeveAxX[s] = axX[s];
            sync.sleeveAxY[s] = axY[s];
            sync.sleeveAxZ[s] = axZ[s];
            sync.sleeveLen[s] = L;
            armOk[s] = true;
        }

        // Setup pelvis (waist), spine2 (chest), and L/R thigh bind-local frames
        // Convention for waist, chest, AND thighs: axX = forward (+Z), axY = character RIGHT (+X)!
        // So ang = 0 is dead-center front, ang > 0 is RIGHT (+X), ang < 0 is LEFT (-X)!
        const float fwdSign = flipYaw ? -1.f : 1.f;
        const Fvector mFwdW = Fvector().set(0.f, 0.f, fwdSign);
        const Fvector mRightW = Fvector().set(fwdSign, 0.f, 0.f);
        const Fvector mUpW = Fvector().set(0.f, 1.f, 0.f);

        bool waistOk = (bPelvis != BI_NONE && bPelvis < bind.size());
        bool chestOk = (bSpine2 != BI_NONE && bSpine2 < bind.size());
        bool thighOk[2]{false, false};

        Fmatrix invBindPelvis{Fidentity}, invBindChest{Fidentity}, invBindThigh[2]{Fidentity, Fidentity};
        Fvector wOrigin{0.f, 0.f, 0.f}, wAxX{0,0,1}, wAxY{1,0,0}, wAxZ{0,1,0};
        Fvector cOrigin{0.f, 0.f, 0.f}, cAxX{0,0,1}, cAxY{1,0,0}, cAxZ{0,1,0};
        float cYMin = -0.34f, cYMax = 0.02f;
        Fvector tAxX[2]{}, tAxY[2]{}, tAxZ[2]{};
        float tLen[2]{0.40f, 0.40f};

        if (waistOk) {
            invBindPelvis.invert(bind[bPelvis]);
            invBindPelvis.transform_dir(wAxX, mFwdW); wAxX.normalize_safe();
            invBindPelvis.transform_dir(wAxZ, mUpW);  wAxZ.normalize_safe();
            wAxX.mad(wAxZ, -wAxX.dotproduct(wAxZ));   wAxX.normalize_safe();
            invBindPelvis.transform_dir(wAxY, mRightW);
            wAxY.mad(wAxZ, -wAxY.dotproduct(wAxZ));
            wAxY.mad(wAxX, -wAxY.dotproduct(wAxX));   wAxY.normalize_safe();
            // Belt sits cleanly at natural tactical waist height (pelvisY + 0.062m) so looking down clearly shows ALL waist pouches!
            Fvector beltCenterBind = bind[bPelvis].c;
            beltCenterBind.y += 0.062f;
            invBindPelvis.transform_tiny(wOrigin, beltCenterBind);
            sync.waistOrigin = wOrigin;
            sync.waistAxX = wAxX; sync.waistAxY = wAxY; sync.waistAxZ = wAxZ;
        }
        if (chestOk) {
            invBindChest.invert(bind[bSpine2]);
            invBindChest.transform_dir(cAxX, mFwdW); cAxX.normalize_safe();
            invBindChest.transform_dir(cAxZ, mUpW);  cAxZ.normalize_safe();
            cAxX.mad(cAxZ, -cAxX.dotproduct(cAxZ));  cAxX.normalize_safe();
            invBindChest.transform_dir(cAxY, mRightW);
            cAxY.mad(cAxZ, -cAxY.dotproduct(cAxZ));
            cAxY.mad(cAxX, -cAxY.dotproduct(cAxX));  cAxY.normalize_safe();
            Fvector chestBaseBind = bind[bSpine2].c;
            chestBaseBind.x = 0.f;
            invBindChest.transform_tiny(cOrigin, chestBaseBind);
            const float spine1Y = (bSpine1 != BI_NONE && bSpine1 < bind.size()) ? bind[bSpine1].c.y : (bind[bSpine2].c.y - 0.36f);
            cYMin = _min(-0.26f, spine1Y - bind[bSpine2].c.y);
            cYMax = 0.02f;
            sync.chestOrigin = cOrigin;
            sync.chestAxX = cAxX; sync.chestAxY = cAxY; sync.chestAxZ = cAxZ;
            sync.chestYMin = cYMin; sync.chestYMax = cYMax;
        }
        for (int s = 0; s < 2; ++s) {
            if (bThigh[s] == BI_NONE || bCalf[s] == BI_NONE || bThigh[s] >= bind.size() || bCalf[s] >= bind.size()) continue;
            invBindThigh[s].invert(bind[bThigh[s]]);
            Fvector kLoc;
            invBindThigh[s].transform_tiny(kLoc, bind[bCalf[s]].c);
            const float L = kLoc.magnitude();
            if (L < 0.15f) continue;
            tLen[s] = L;
            tAxZ[s] = kLoc; tAxZ[s].div(L);
            invBindThigh[s].transform_dir(tAxX[s], mFwdW);
            tAxX[s].mad(tAxZ[s], -tAxX[s].dotproduct(tAxZ[s])); tAxX[s].normalize_safe();
            invBindThigh[s].transform_dir(tAxY[s], mRightW);
            tAxY[s].mad(tAxZ[s], -tAxY[s].dotproduct(tAxZ[s]));
            tAxY[s].mad(tAxX[s], -tAxY[s].dotproduct(tAxX[s])); tAxY[s].normalize_safe();
            sync.thighAxX[s] = tAxX[s]; sync.thighAxY[s] = tAxY[s]; sync.thighAxZ[s] = tAxZ[s];
            sync.thighLen[s] = L;
            thighOk[s] = true;
        }

        float waistRawR[kBA]{};
        float chestRawR[kCS][kBA]{};
        float thighRawR[2][kTS][kBA]{};
        u32 waistHits = 0, chestHits = 0, thighHits[2]{0, 0};
        u32 skippedExoForearmTris = 0;
        const bool exoByName = (strstr(wanted.c_str(), "exo") != nullptr || strstr(wanted.c_str(), "EXO") != nullptr);

        auto splatArmPoint = [&](int s, const Fvector& pBind) {
            Fvector pLoc;
            invBindF[s].transform_tiny(pLoc, pBind);
            const float z = pLoc.dotproduct(axZ[s]);
            const float t = z / len[s];
            if (t < -0.06f || t > 1.05f) return;
            const float x = pLoc.dotproduct(axX[s]);
            const float y = pLoc.dotproduct(axY[s]);
            const float r = sqrtf(x * x + y * y);
            if (r < 0.010f || r > 0.130f) return;

            float ang = atan2f(y, x);
            if (ang < 0.f) ang += PI_MUL_2;
            const int aBin = int(ang * (float(kA) / PI_MUL_2)) & (kA - 1);

            const float fSlice = _max(0.f, _min(float(kS - 1), t * float(kS - 1)));
            const int s0 = int(floorf(fSlice));
            const int s1 = _min(kS - 1, s0 + 1);
            const float frac = fSlice - float(s0);
            if (r > rawR[s][s0][aBin]) rawR[s][s0][aBin] = r;
            if (frac > 0.25f && r > rawR[s][s1][aBin]) rawR[s][s1][aBin] = r;
            if (frac < 0.15f && s0 > 0 && r > rawR[s][s0 - 1][aBin]) rawR[s][s0 - 1][aBin] = r;
            ++hitCount[s];
        };

        auto splatBodyPoint = [&](const Fvector& pBind, bool isMainIsland) {
            if (waistOk && isMainIsland) {
                Fvector pLoc; invBindPelvis.transform_tiny(pLoc, pBind);
                Fvector rel; rel.sub(pLoc, wOrigin);
                const float y = rel.dotproduct(wAxZ);
                if (fabsf(y) <= 0.032f) {
                    const float x = rel.dotproduct(wAxX);
                    const float side = rel.dotproduct(wAxY);
                    const float r = sqrtf(x * x + side * side);
                    if (r >= 0.06f && r <= 0.34f) {
                        float ang = atan2f(side, x);
                        if (ang < 0.f) ang += PI_MUL_2;
                        const int bin = int(ang * (float(kBA) / PI_MUL_2)) & (kBA - 1);
                        if (r > waistRawR[bin]) waistRawR[bin] = r;
                        ++waistHits;
                    }
                }
            }
            if (chestOk) {
                // Exclude outstretched T-pose arms so flank grenade clip sits flush on ribcage!
                const float armCutX = exoByName ? 0.255f : 0.215f;
                if (fabsf(pBind.x) <= armCutX) {
                    Fvector pLoc; invBindChest.transform_tiny(pLoc, pBind);
                    Fvector rel; rel.sub(pLoc, cOrigin);
                    const float y = rel.dotproduct(cAxZ);
                    if (y >= cYMin - 0.02f && y <= cYMax + 0.02f) {
                        const float x = rel.dotproduct(cAxX);
                        const float side = rel.dotproduct(cAxY);
                        const float r = sqrtf(x * x + side * side);
                        if (r >= 0.06f && r <= 0.32f) {
                            float ang = atan2f(side, x);
                            if (ang < 0.f) ang += PI_MUL_2;
                            const int bin = int(ang * (float(kBA) / PI_MUL_2)) & (kBA - 1);
                            const float yFrac = _max(0.f, _min(1.f, (y - cYMin) / _max(0.05f, cYMax - cYMin)));
                            const float fSl = yFrac * float(kCS - 1);
                            const int s0 = int(floorf(fSl)), s1 = _min(kCS - 1, s0 + 1);
                            if (r > chestRawR[s0][bin]) chestRawR[s0][bin] = r;
                            if ((fSl - float(s0)) > 0.25f && r > chestRawR[s1][bin]) chestRawR[s1][bin] = r;
                            ++chestHits;
                        }
                    }
                }
            }
            for (int s = 0; s < 2; ++s) {
                if (!thighOk[s] || !isMainIsland) continue;
                // Keep each leg strictly on its own side of pelvis midline
                if (s == 0 && pBind.x * fwdSign >  0.015f) continue;
                if (s == 1 && pBind.x * fwdSign < -0.015f) continue;
                Fvector pLoc; invBindThigh[s].transform_tiny(pLoc, pBind);
                const float z = pLoc.dotproduct(tAxZ[s]);
                const float t = z / tLen[s];
                if (t < 0.04f || t > 0.88f) continue;
                const float x = pLoc.dotproduct(tAxX[s]);
                const float side = pLoc.dotproduct(tAxY[s]);
                const float r = sqrtf(x * x + side * side);
                if (r >= 0.04f && r <= 0.22f) {
                    float ang = atan2f(side, x);
                    if (ang < 0.f) ang += PI_MUL_2;
                    const int bin = int(ang * (float(kBA) / PI_MUL_2)) & (kBA - 1);
                    const float fSl = _max(0.f, _min(float(kTS - 1), t * float(kTS - 1)));
                    const int s0 = int(floorf(fSl)), s1 = _min(kTS - 1, s0 + 1);
                    if (r > thighRawR[s][s0][bin]) thighRawR[s][s0][bin] = r;
                    if ((fSl - float(s0)) > 0.25f && r > thighRawR[s][s1][bin]) thighRawR[s][s1][bin] = r;
                    ++thighHits[s];
                }
            }
        };

        auto parseMeshChunk = [&](IReader* mesh) {
            if (!mesh) return;
            IReader* vChunk = mesh->open_chunk(OGF_VERTICES);
            if (!vChunk) return;
            const u32 vType = vChunk->r_u32();
            const u32 vCount = vChunk->r_u32();
            if (vCount == 0 || vCount > 200000) { vChunk->close(); return; }

            xr_vector<Fvector> pos(vCount);
            xr_vector<u8> mask(vCount, 0);

            auto tagBone = [&](u32 idx, u16 b) {
                for (int s = 0; s < 2; ++s) {
                    if (!armOk[s]) continue;
                    if (b == bForearm[s] || b == bUpper[s] || b == bHand[s]) mask[idx] |= u8(1u << s);
                }
            };

            bool okFormat = false;
            if ((vType == OGF_VERTEXFORMAT_FVF_1L || vType == 1) && vChunk->elapsed() >= int(vCount * sizeof(vertBoned1W))) {
                const auto* V = static_cast<const vertBoned1W*>(vChunk->pointer());
                for (u32 i = 0; i < vCount; ++i) { pos[i] = V[i].P; tagBone(i, u16(V[i].matrix)); }
                okFormat = true;
            } else if ((vType == OGF_VERTEXFORMAT_FVF_2L || vType == 2) && vChunk->elapsed() >= int(vCount * sizeof(vertBoned2W))) {
                const auto* V = static_cast<const vertBoned2W*>(vChunk->pointer());
                for (u32 i = 0; i < vCount; ++i) { pos[i] = V[i].P; tagBone(i, V[i].matrix0); tagBone(i, V[i].matrix1); }
                okFormat = true;
            } else if ((vType == OGF_VERTEXFORMAT_FVF_3L || vType == 3) && vChunk->elapsed() >= int(vCount * sizeof(vertBoned3W))) {
                const auto* V = static_cast<const vertBoned3W*>(vChunk->pointer());
                for (u32 i = 0; i < vCount; ++i) { pos[i] = V[i].P; for (int j = 0; j < 3; ++j) tagBone(i, V[i].m[j]); }
                okFormat = true;
            } else if ((vType == OGF_VERTEXFORMAT_FVF_4L || vType == 4) && vChunk->elapsed() >= int(vCount * sizeof(vertBoned4W))) {
                const auto* V = static_cast<const vertBoned4W*>(vChunk->pointer());
                for (u32 i = 0; i < vCount; ++i) { pos[i] = V[i].P; for (int j = 0; j < 4; ++j) tagBone(i, V[i].m[j]); }
                okFormat = true;
            }
            vChunk->close();
            if (!okFormat) return;

            // Read LOD 0 index slice from OGF_SWIDATA if present (avoids processing progressive LOD copies!)
            u32 swOffset = 0, swTris = 0;
            if (IReader* swChunk = mesh->open_chunk(OGF_SWIDATA)) {
                if (swChunk->elapsed() >= 28) {
                    swChunk->advance(16);
                    const u32 swCount = swChunk->r_u32();
                    if (swCount > 0) {
                        swOffset = swChunk->r_u32();
                        swTris = swChunk->r_u16();
                    }
                }
                swChunk->close();
            }

            if (IReader* iChunk = mesh->open_chunk(OGF_INDICES)) {
                const u32 iCount = iChunk->r_u32();
                if (iCount >= 3 && iChunk->elapsed() >= int(iCount * sizeof(u16))) {
                    const u16* idx = static_cast<const u16*>(iChunk->pointer());
                    const u32 startIdx = (swTris > 0 && swOffset + swTris * 3u <= iCount) ? swOffset : 0u;
                    const u32 endIdx   = (swTris > 0 && swOffset + swTris * 3u <= iCount) ? (swOffset + swTris * 3u) : iCount;

                    // Fast Union-Find over quantized 3D positions to separate main suit sleeve/body (>=200 tris)
                    // from detached Exoskeleton hydraulic pistons/struts (12..92 tris) and side accessories!
                    xr_vector<u32> ufParent(vCount);
                    for (u32 i = 0; i < vCount; ++i) ufParent[i] = i;
                    auto ufFind = [&](u32 x) -> u32 {
                        while (ufParent[x] != x) { ufParent[x] = ufParent[ufParent[x]]; x = ufParent[x]; }
                        return x;
                    };
                    auto ufUnion = [&](u32 a, u32 b) {
                        a = ufFind(a); b = ufFind(b);
                        if (a != b) ufParent[b] = a;
                    };

                    struct QuantKey { s32 x, y, z; u32 idx; };
                    xr_vector<QuantKey> qv(vCount);
                    for (u32 i = 0; i < vCount; ++i) {
                        qv[i] = { s32(floorf(pos[i].x * 10000.f + 0.5f)),
                                  s32(floorf(pos[i].y * 10000.f + 0.5f)),
                                  s32(floorf(pos[i].z * 10000.f + 0.5f)), i };
                    }
                    std::sort(qv.begin(), qv.end(), [](const QuantKey& a, const QuantKey& b) {
                        if (a.x != b.x) return a.x < b.x;
                        if (a.y != b.y) return a.y < b.y;
                        return a.z < b.z;
                    });
                    for (u32 i = 1; i < vCount; ++i) {
                        if (qv[i].x == qv[i - 1].x && qv[i].y == qv[i - 1].y && qv[i].z == qv[i - 1].z)
                            ufUnion(qv[i - 1].idx, qv[i].idx);
                    }
                    for (u32 t = startIdx; t + 2 < endIdx; t += 3) {
                        const u16 i0 = idx[t], i1 = idx[t + 1], i2 = idx[t + 2];
                        if (i0 == i1 || i1 == i2 || i0 == i2) continue; // Skip surgically stripped degenerate tris!
                        if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
                        ufUnion(i0, i1);
                        ufUnion(i1, i2);
                    }
                    xr_vector<u32> islandTris(vCount, 0);
                    for (u32 t = startIdx; t + 2 < endIdx; t += 3) {
                        const u16 i0 = idx[t], i1 = idx[t + 1], i2 = idx[t + 2];
                        if (i0 == i1 || i1 == i2 || i0 == i2) continue;
                        if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
                        ++islandTris[ufFind(i0)];
                    }

                    for (u32 t = startIdx; t + 2 < endIdx; t += 3) {
                        const u16 i0 = idx[t], i1 = idx[t + 1], i2 = idx[t + 2];
                        if (i0 == i1 || i1 == i2 || i0 == i2) continue;
                        if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
                        const bool isMainIsland = (islandTris[ufFind(i0)] >= 200u);
                        const u8 triMask = mask[i0] | mask[i1] | mask[i2];
                        if (triMask && !isMainIsland) ++skippedExoForearmTris;

                        const Fvector& a = pos[i0];
                        const Fvector& b = pos[i1];
                        const Fvector& c = pos[i2];
                        Fvector pts[10];
                        pts[0] = a; pts[1] = b; pts[2] = c;
                        pts[3].lerp(a, b, 0.333f);
                        pts[4].lerp(a, b, 0.667f);
                        pts[5].lerp(b, c, 0.333f);
                        pts[6].lerp(b, c, 0.667f);
                        pts[7].lerp(c, a, 0.333f);
                        pts[8].lerp(c, a, 0.667f);
                        pts[9].set((a.x + b.x + c.x) * (1.f / 3.f), (a.y + b.y + c.y) * (1.f / 3.f), (a.z + b.z + c.z) * (1.f / 3.f));

                        if (triMask && isMainIsland) {
                            for (int s = 0; s < 2; ++s) {
                                if (!(triMask & u8(1u << s))) continue;
                                for (int p = 0; p < 10; ++p) splatArmPoint(s, pts[p]);
                            }
                        }
                        for (int p : {0, 1, 2, 9}) splatBodyPoint(pts[p], isMainIsland);
                    }
                }
                iChunk->close();
            }
        };

        string_path fn, fullPath;
        xr_strcpy(fn, wanted.c_str());
        if (!strstr(fn, ".ogf") && !strstr(fn, ".OGF")) xr_strcat(fn, ".ogf");
        FS.update_path(fullPath, "$game_meshes$", fn);
        if (IReader* root = FS.r_open(fullPath)) {
            if (IReader* children = root->open_chunk(OGF_CHILDREN)) {
                for (u32 cid = 0; cid < 128; ++cid) {
                    IReader* child = children->open_chunk(cid);
                    if (!child) break;
                    parseMeshChunk(child);
                    child->close();
                }
                children->close();
            } else {
                parseMeshChunk(root);
            }
            FS.r_close(root);
        }

        sync.isExoSuit = exoByName || (skippedExoForearmTris > 40u);

        // Shared 2D polar convex-hull solver (taut elastic wrap, zero concave gaps!)
        struct P2 { float x, y; };
        auto cross2 = [](const P2& o, const P2& a, const P2& b) -> float {
            return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
        };
        auto buildRingConvexHull = [&](float* ring, int nA, float rMinClamp, float rMaxClamp) -> bool {
            int populated = 0;
            for (int a = 0; a < nA; ++a) if (ring[a] > 0.005f) ++populated;
            if (populated < 6) return false;
            for (int a = 0; a < nA; ++a) {
                if (ring[a] > 0.005f) continue;
                int dL = 1, dR = 1;
                while (dL < nA && ring[(a - dL + nA) % nA] <= 0.005f) ++dL;
                while (dR < nA && ring[(a + dR) % nA] <= 0.005f) ++dR;
                const float vL = ring[(a - dL + nA) % nA];
                const float vR = ring[(a + dR) % nA];
                ring[a] = (vL * float(dR) + vR * float(dL)) / float(dL + dR);
            }
            P2 pts[64];
            for (int a = 0; a < nA; ++a) {
                const float ang = (float(a) + 0.5f) * (PI_MUL_2 / float(nA));
                pts[a] = {ring[a] * cosf(ang), ring[a] * sinf(ang)};
            }
            std::sort(pts, pts + nA, [](const P2& a, const P2& b) {
                return (a.x < b.x) || (a.x == b.x && a.y < b.y);
            });
            P2 H[128];
            int hCnt = 0;
            for (int i = 0; i < nA; ++i) {
                while (hCnt >= 2 && cross2(H[hCnt - 2], H[hCnt - 1], pts[i]) <= 0.f) --hCnt;
                H[hCnt++] = pts[i];
            }
            for (int i = nA - 2, t = hCnt + 1; i >= 0; --i) {
                while (hCnt >= t && cross2(H[hCnt - 2], H[hCnt - 1], pts[i]) <= 0.f) --hCnt;
                H[hCnt++] = pts[i];
            }
            if (hCnt > 1) --hCnt;

            float outR[64];
            for (int a = 0; a < nA; ++a) {
                const float ang = (float(a) + 0.5f) * (PI_MUL_2 / float(nA));
                const float dx = cosf(ang), dy = sinf(ang);
                float bestR = ring[a];
                for (int e = 0; e < hCnt; ++e) {
                    const P2& A = H[e];
                    const P2& B = H[(e + 1) % hCnt];
                    const float ex = B.x - A.x, ey = B.y - A.y;
                    const float denom = dx * ey - dy * ex;
                    if (fabsf(denom) < 1e-7f) continue;
                    const float tRay = (A.x * ey - A.y * ex) / denom;
                    const float uSeg = (A.x * dy - A.y * dx) / denom;
                    if (tRay > 0.f && uSeg >= -0.002f && uSeg <= 1.002f && tRay > bestR) bestR = tRay;
                }
                outR[a] = _max(rMinClamp, _min(rMaxClamp, bestR));
            }
            for (int a = 0; a < nA; ++a) ring[a] = outR[a];
            return true;
        };

        // Finalize Forearm Sleeve Hulls
        for (int s = 0; s < 2; ++s) {
            if (!armOk[s] || hitCount[s] < 32) continue;
            bool sliceValid[kS]{};
            for (int sl = 0; sl < kS; ++sl) {
                sliceValid[sl] = buildRingConvexHull(rawR[s][sl], kA, 0.022f, 0.125f);
            }
            for (int sl = 0; sl < kS; ++sl) {
                if (sliceValid[sl]) continue;
                int p = sl - 1, n = sl + 1;
                while (p >= 0 && !sliceValid[p]) --p;
                while (n < kS && !sliceValid[n]) ++n;
                for (int a = 0; a < kA; ++a) {
                    if (p >= 0 && n < kS) {
                        const float f = float(sl - p) / float(n - p);
                        rawR[s][sl][a] = rawR[s][p][a] * (1.f - f) + rawR[s][n][a] * f;
                    } else if (p >= 0) rawR[s][sl][a] = rawR[s][p][a];
                    else if (n < kS) rawR[s][sl][a] = rawR[s][n][a];
                    else rawR[s][sl][a] = 0.052f;
                }
            }
            float rMinLog = 1e9f, rMaxLog = 0.f;
            for (int sl = 0; sl < kS; ++sl) {
                const int p = _max(0, sl - 1), n = _min(kS - 1, sl + 1);
                for (int a = 0; a < kA; ++a) {
                    const float nbrMax = _max(rawR[s][p][a], rawR[s][n][a]);
                    const float v = _max(rawR[s][sl][a], 0.55f * rawR[s][sl][a] + 0.45f * nbrMax);
                    sync.sleeveHullR[s][sl][a] = v;
                    if (v < rMinLog) rMinLog = v;
                    if (v > rMaxLog) rMaxLog = v;
                }
            }
            sync.hasSleeveHull[s] = true;
            Msg("* CoPVR SleeveHull[%c]: suit=%s exo=%d skippedExoTris=%u samples=%u len=%.3f rMin=%.3f rMax=%.3f",
                s == 0 ? 'L' : 'R', wanted.c_str(), sync.isExoSuit ? 1 : 0, skippedExoForearmTris, hitCount[s], len[s], rMinLog, rMaxLog);
        }

        // Finalize Waist, Chest, and Thigh Hulls
        bool wDone = waistOk && waistHits >= 20 && buildRingConvexHull(waistRawR, kBA, 0.10f, 0.34f);
        if (wDone) {
            for (int a = 0; a < kBA; ++a) sync.waistHullR[a] = waistRawR[a];
        }
        bool cDone = false;
        if (chestOk && chestHits >= 30) {
            bool cv[kCS]{};
            for (int sl = 0; sl < kCS; ++sl) { cv[sl] = buildRingConvexHull(chestRawR[sl], kBA, 0.10f, 0.32f); cDone |= cv[sl]; }
            if (cDone) {
                for (int sl = 0; sl < kCS; ++sl) {
                    if (cv[sl]) continue;
                    int p = sl - 1, n = sl + 1;
                    while (p >= 0 && !cv[p]) --p;
                    while (n < kCS && !cv[n]) ++n;
                    for (int a = 0; a < kBA; ++a) {
                        if (p >= 0 && n < kCS) { const float f = float(sl - p) / float(n - p); chestRawR[sl][a] = chestRawR[p][a] * (1.f - f) + chestRawR[n][a] * f; }
                        else if (p >= 0) chestRawR[sl][a] = chestRawR[p][a];
                        else if (n < kCS) chestRawR[sl][a] = chestRawR[n][a];
                        else chestRawR[sl][a] = 0.17f;
                    }
                }
                for (int sl = 0; sl < kCS; ++sl)
                    for (int a = 0; a < kBA; ++a) sync.chestHullR[sl][a] = chestRawR[sl][a];
            }
        }
        bool tDone[2]{false, false};
        for (int s = 0; s < 2; ++s) {
            if (!thighOk[s] || thighHits[s] < 20) continue;
            bool tv[kTS]{};
            for (int sl = 0; sl < kTS; ++sl) { tv[sl] = buildRingConvexHull(thighRawR[s][sl], kBA, 0.055f, 0.22f); tDone[s] |= tv[sl]; }
            if (tDone[s]) {
                for (int sl = 0; sl < kTS; ++sl) {
                    if (tv[sl]) continue;
                    int p = sl - 1, n = sl + 1;
                    while (p >= 0 && !tv[p]) --p;
                    while (n < kTS && !tv[n]) ++n;
                    for (int a = 0; a < kBA; ++a) {
                        if (p >= 0 && n < kTS) { const float f = float(sl - p) / float(n - p); thighRawR[s][sl][a] = thighRawR[s][p][a] * (1.f - f) + thighRawR[s][n][a] * f; }
                        else if (p >= 0) thighRawR[s][sl][a] = thighRawR[s][p][a];
                        else if (n < kTS) thighRawR[s][sl][a] = thighRawR[s][n][a];
                        else thighRawR[s][sl][a] = 0.105f;
                    }
                }
                for (int sl = 0; sl < kTS; ++sl)
                    for (int a = 0; a < kBA; ++a) sync.thighHullR[s][sl][a] = thighRawR[s][sl][a];
            }
        }
        sync.hasBodyHulls = wDone && cDone && tDone[0] && tDone[1];
        // Measure true front chest & waist protrusion depths so bulky heavy armor (Exoskeleton, Bulat, Freedom-2)
        // adapts cleanly to a comfortable first-person VR profile without ever hiding the waist belt!
        suitChestFrontR = 0.155f;
        suitWaistFrontR = 0.145f;
        if (cDone) {
            float cMax = 0.f;
            for (int sl = 2; sl < kCS; ++sl) {
                for (float a : {-0.40f, -0.20f, 0.f, 0.20f, 0.40f}) {
                    const float r = FullBodyWristSync::sampleRing(sync.chestHullR[sl], kBA, a);
                    if (r > cMax) cMax = r;
                }
            }
            if (cMax > 0.08f) suitChestFrontR = cMax;
        }
        if (wDone) {
            float wMax = 0.f;
            for (float a : {-0.40f, -0.20f, 0.f, 0.20f, 0.40f}) {
                const float r = FullBodyWristSync::sampleRing(sync.waistHullR, kBA, a);
                if (r > wMax) wMax = r;
            }
            if (wMax > 0.08f) suitWaistFrontR = wMax;
        }
        Msg("* CoPVR BodyHulls: suit=%s ok=%d chestFront=%.3f waistFront=%.3f waist=%u chest=%u thighL=%u thighR=%u",
            wanted.c_str(), sync.hasBodyHulls ? 1 : 0, suitChestFrontR, suitWaistFrontR, waistHits, chestHits, thighHits[0], thighHits[1]);
    }

    static void rotateAroundPivot(Fmatrix& m, const Fvector& pivot, const Fmatrix& rot) {
        Fvector rel;
        rel.sub(m.c, pivot);
        Fvector newRel;
        rot.transform_dir(newRel, rel);
        Fmatrix cur = m;
        cur.c.set(0.f, 0.f, 0.f);
        m.mul_43(rot, cur);
        m.c.add(pivot, newRel);
    }

    void solve(CActor& actor, const Fmatrix& camera, const Fmatrix& body, const CopVrControls* controls) {
        if (!visual || boneCount == 0) return;
        auto k = visual->dcast_PKinematics();
        if (!k) return;

        const float dt = _max(0.001f, _min(0.05f, Device.fTimeDelta));
        if (lastOwner != &actor || (Device.dwFrame - lastSolvedFrame) > 2) {
            for (auto& arm : limbState) arm = {};
        }
        if (lastOwner != &actor) {
            lastOwner = &actor;
            resetStepping();
        }

        // 1. Real head position & orientation in world space
        Fvector headWorld = body.c;
        Fvector headFwd = body.k;
        CopVrHead headSample{};
        if (postureHead(headSample)) {
            headWorld.set(headSample.position[0], headSample.position[1], headSample.position[2]);
            camera.transform_tiny(headWorld);
            headFwd.set(headSample.direction[0], headSample.direction[1], headSample.direction[2]);
            camera.transform_dir(headFwd);
            headFwd.normalize_safe();
        }

        // 2. Ground height & airborne jump detection!
        // When jumping or falling, lift the entire 3D body with actor.Position().y (never glue body to ground below!)
        const Fvector actorPos = actor.Position();
        const float rawGroundY = raycastGround(actor, headWorld.x, actorPos.y, headWorld.z);
        const bool inAir = ((actor.MovingState() & mcJump) != 0) || ((actorPos.y - rawGroundY) > 0.14f);
        const float targetBaseY = inAir ? actorPos.y : rawGroundY;
        if (!groundInit || _abs(targetBaseY - smoothGroundY) > 0.75f) {
            smoothGroundY = targetBaseY;
            groundInit = true;
        } else if (inAir) {
            smoothGroundY += (targetBaseY - smoothGroundY) * (1.f - expf(-24.f * dt));
        } else {
            smoothGroundY += (targetBaseY - smoothGroundY) * (1.f - expf(-18.f * dt));
        }

        // 3. Stable human-sized body scale: only calibrate standing height when grounded, upright & looking level
        const float curEyeAboveGround = headWorld.y - smoothGroundY;
        const bool crouchedNow = physicalCrouched() || ((actor.MovingState() & mcCrouch) != 0);
        const bool lookingLevel = (headFwd.y > -0.22f && headFwd.y < 0.35f);
        if (!inAir && !crouchedNow && lookingLevel && curEyeAboveGround > 1.42f && curEyeAboveGround < 1.85f) {
            standEyeAboveGround += (curEyeAboveGround - standEyeAboveGround) * (1.f - expf(-2.f * dt));
        }
        const float clampedStandEye = _max(1.48f, _min(1.74f, standEyeAboveGround));
        const float rigScale = _max(0.84f, _min(1.00f, (clampedStandEye * 0.915f) / _max(1.2f, headRefY)));

        const Fvector torsoRight = body.i;
        const Fvector torsoUp = body.j;
        const Fvector torsoFwd = body.k;
        const float torsoYaw = atan2f(torsoFwd.x, torsoFwd.z);

        // Variant 1A Smart VR Torso (Boneworks / VRIK / ITR2 style):
        // Keep bulky 3rd-person armor retracted comfortably behind the eye plane, with adaptive extra retract
        // for heavy armor (Exoskeleton, Bulat, Freedom-2) so the entire waist belt & pouches stay cleanly visible!
        const float rawLookDown = _max(0.f, _min(1.f, (-headFwd.y - 0.12f) / 0.56f));
        const float smoothTarget = rawLookDown * rawLookDown * (3.f - 2.f * rawLookDown);
        smoothLookDown += (smoothTarget - smoothLookDown) * (1.f - expf(-12.f * dt));
        const float bulkyNorm = _max(0.f, _min(1.f, (suitChestFrontR - 0.155f) / 0.105f));
        const float backOffset = 0.058f + 0.038f * bulkyNorm + (0.085f + 0.025f * bulkyNorm) * smoothLookDown;

        // Near vertical gaze, normalized head forward can reverse in a
        // single frame. Fade its contribution to the neck pivot and spine
        // twist together. Keep the interpolated offset unnormalized so
        // opposite headings cannot produce a jump at the midpoint.
        Fvector headHorizDir;
        headHorizDir.set(headFwd.x, 0.f, headFwd.z);
        const float horizontal = headHorizDir.magnitude();
        const float confidence = _max(0.f, _min(1.f, (horizontal - 0.10f) / 0.50f));
        const float headingWeight = confidence * confidence * (3.f - 2.f * confidence);
        if (headingWeight > 0.f) headHorizDir.mul(1.f / horizontal);
        Fvector neckOffsetDir;
        neckOffsetDir.lerp(torsoFwd, headHorizDir, headingWeight);

        // Head-clearance ceiling: prevent collar rising into camera during jumps/steep stairs,
        // WITHOUT sinking the grounded body into the floor when bowing your head down to look at the belt!
        float bodyBaseY = smoothGroundY;
        const float maxBodyBaseY = headWorld.y - (headRefY * rigScale) + (inAir ? -0.08f : (0.14f * smoothLookDown));
        if (bodyBaseY > maxBodyBaseY) bodyBaseY = maxBodyBaseY;
        if (!inAir && bodyBaseY < smoothGroundY - 0.02f) bodyBaseY = smoothGroundY - 0.02f;

        Fvector rootWorldPos;
        rootWorldPos.set(headWorld.x, bodyBaseY, headWorld.z);
        rootWorldPos.mad(neckOffsetDir, -0.085f); // true neck/spine pivot behind eyes
        rootWorldPos.mad(torsoFwd, -backOffset);

        Fmatrix localRoot;
        if (flipYaw) localRoot.rotateY(PI);
        else localRoot.identity();
        localRoot.i.mul(rigScale);
        localRoot.j.mul(rigScale);
        localRoot.k.mul(rigScale);
        // Center the symmetric bind-pose shoulder midpoint directly on the cervical spine axis horizontally!
        Fvector midOff, midShift;
        midOff.set(refShoulderMidX, 0.f, refShoulderMidZ);
        localRoot.transform_dir(midShift, midOff);
        localRoot.c.set(-midShift.x, 0.f, -midShift.z);

        Fmatrix rootFrame;
        rootFrame.set(torsoRight, torsoUp, torsoFwd, rootWorldPos);
        cachedWorld.mul_43(rootFrame, localRoot);

        Fmatrix invWorld;
        invWorld.invert(cachedWorld);

        // Model-local basis directions
        const copvr::Vec3 mRight = flipYaw ? copvr::Vec3{-1.f, 0.f, 0.f} : copvr::Vec3{1.f, 0.f, 0.f};
        const copvr::Vec3 mUp{0.f, 1.f, 0.f};
        const copvr::Vec3 mFwd = flipYaw ? copvr::Vec3{0.f, 0.f, -1.f} : copvr::Vec3{0.f, 0.f, 1.f};

        // 4. Compute crouch drop: NEVER snap or fake-crouch when tilting head down to inspect chest/belt!
        // Natural HMD eye drop from pitching head straight down is ~10-18cm; allow generous headroom when looking down
        // AND smoothly filter crouchDrop so there is NEVER a sudden single-frame drop!
        Fvector headLocal;
        invWorld.transform_tiny(headLocal, headWorld);
        const float standHeadLocalY = clampedStandEye / rigScale;
        const float lookDownDropAllowance = 0.075f + 0.210f * smoothLookDown;
        const bool buttonCrouch = ((actor.MovingState() & mcCrouch) != 0);
        float rawCrouchDrop = inAir ? 0.065f : _max(0.f, (standHeadLocalY - headLocal.y) - lookDownDropAllowance);
        if (!inAir && buttonCrouch && rawCrouchDrop < 0.18f) rawCrouchDrop = 0.22f;
        const float targetCrouchDrop = _max(0.f, _min(pelvisRefY * 0.48f, rawCrouchDrop * 0.92f));
        smoothCrouchDrop += (targetCrouchDrop - smoothCrouchDrop) * (1.f - expf(-12.f * dt));
        const float crouchDrop = smoothCrouchDrop;
        const float pelvisDrop = crouchDrop * 0.88f;

        // C1-continuous spine pitch & yaw twist (zero hard threshold discontinuity at headFwd.y == -0.35!)
        const float crouchLean = _max(0.f, _min(0.40f, crouchDrop * 0.36f));
        const float lookDownLean = (-0.15f - 0.05f * bulkyNorm) * smoothLookDown;
        const float leanPitch = crouchLean * (1.f - smoothLookDown * 0.78f) + lookDownLean;
        const float leanRoll = 0.f;

        // Subtle head-to-torso yaw twist, smoothly faded out as you look down
        float spineYawTwist = 0.f;
        if (headingWeight > 0.f) {
            const float headYaw = atan2f(headHorizDir.x, headHorizDir.z);
            spineYawTwist = _max(-0.24f, _min(0.24f, wrapAnglePi(headYaw - torsoYaw) * 0.22f)) *
                headingWeight * (1.f - smoothLookDown);
        }

        // Start from clean reference pose
        for (u16 b = 0; b < boneCount; ++b) solvedPose[b] = refPose[b];

        // 5. Shift pelvis down on crouch, and subtly forward (+4.5cm) when looking down to reveal the waist belt!
        const float pelvisFwdNudge = 0.045f * smoothLookDown - crouchDrop * 0.18f;
        Fvector pelvisShift;
        pelvisShift.set(mFwd.x * pelvisFwdNudge, -pelvisDrop, mFwd.z * pelvisFwdNudge);
        if (bPelvis != BI_NONE) {
            solvedPose[bPelvis].c.add(pelvisShift);
        }

        auto makeLocalRot = [&](float pitch, float yaw, float roll) -> Fmatrix {
            // Pitch around modelRight (positive = lean forward), Yaw around modelUp, Roll around modelForward
            const float pSign = flipYaw ? -1.f : 1.f;
            const float rSign = flipYaw ? 1.f : -1.f;
            Fmatrix rPitch, rYaw, rRoll, tmp, out;
            rPitch.rotateX(pitch * pSign);
            rYaw.rotateY(yaw);
            rRoll.rotateZ(roll * rSign);
            tmp.mul_43(rYaw, rPitch);
            out.mul_43(tmp, rRoll);
            return out;
        };

        // Propagate entire skeleton in topological order first (applies pelvis shift & spine rotations cleanly!)
        const u16 spineBones[3] = {bSpine, bSpine1, bSpine2};
        const float spineW[3] = {0.30f, 0.35f, 0.35f};
        for (u16 b : topoOrder) {
            if (b == bPelvis) continue;
            const u16 p = parentId[b];
            if (p != BI_NONE && p < boneCount) {
                solvedPose[b].mul_43(solvedPose[p], localFromParent[b]);
            }
            for (int si = 0; si < 3; ++si) {
                if (b == spineBones[si]) {
                    const Fmatrix r = makeLocalRot(leanPitch * spineW[si], spineYawTwist * spineW[si], leanRoll * spineW[si]);
                    const Fvector pivot = solvedPose[b].c;
                    rotateAroundPivot(solvedPose[b], pivot, r);
                    break;
                }
            }
        }

        // 6. Analytical 2-Bone ARM IK (Clavicle shrug + UpperArm + Forearm -> live HUD wrists!)
        for (int s = 0; s < 2; ++s) {
            if (bUpper[s] == BI_NONE || bForearm[s] == BI_NONE || bHand[s] == BI_NONE) continue;

            // Obtain live world wrist position + full anatomical orientation (fingers, dorsal back-of-hand, pinky/ulna)
            bool hasWrist = false;
            Fvector wristWorld{};
            Fvector forearmAxisWorld{};
            Fvector dorsalWorld{};
            Fvector pinkyWorld{};
            const auto& tw = trackedWristWorld();
            if (tw.valid[s] && (Device.dwFrame - tw.frame[s]) <= 1) {
                wristWorld = tw.pose[s].c;
                forearmAxisWorld = tw.forearmFwd[s];
                dorsalWorld = tw.dorsalUp[s];
                pinkyWorld = tw.pinkyDir[s];
                hasWrist = true;
            } else if (controls) {
                Fmatrix aim; Fvector grip;
                if (hand(*controls, s, camera, aim, grip)) {
                    const auto& sock = palmSockets()[s];
                    if (sock.valid) {
                        Fmatrix w;
                        w.mul_43(aim, sock.wristFromGrip);
                        Fvector palmPos = trackedPalm(aim, grip, s), off;
                        w.transform_dir(off, sock.boneLocal);
                        wristWorld.sub(palmPos, off);
                        Fmatrix invS, rM, invC, anat;
                        invS.invert(sock.wristFromGrip);
                        rM.rotateZ(s == 0 ? PI_DIV_2 : -PI_DIV_2);
                        invC.mul_43(invS, rM);
                        anat.mul_43(w, invC);
                        forearmAxisWorld = anat.k;
                        dorsalWorld = anat.j;
                        pinkyWorld = anat.i;
                        if (s == 0) pinkyWorld.invert();
                    } else {
                        wristWorld = trackedPalm(aim, grip, s);
                        wristWorld.mad(aim.k, -0.055f);
                        forearmAxisWorld = aim.k;
                        dorsalWorld = aim.i;
                        if (s == 0) dorsalWorld.invert();
                        pinkyWorld = aim.j;
                        pinkyWorld.invert();
                    }
                    hasWrist = true;
                }
            }
            if (!hasWrist) {
                limbState[s] = {};
                fullBodyWristSync().valid[s] = false;
                continue;
            }

            Fvector wristLocal, wristFwdLocalF, wristDorsalLocalF, wristPinkyLocalF;
            invWorld.transform_tiny(wristLocal, wristWorld);
            invWorld.transform_dir(wristFwdLocalF, forearmAxisWorld);
            invWorld.transform_dir(wristDorsalLocalF, dorsalWorld);
            invWorld.transform_dir(wristPinkyLocalF, pinkyWorld);
            wristFwdLocalF.normalize_safe();
            wristDorsalLocalF.normalize_safe();
            wristPinkyLocalF.normalize_safe();
            const copvr::Vec3 wristFwdLocal = vec(wristFwdLocalF);
            const copvr::Vec3 wristDorsalLocal = vec(wristDorsalLocalF);
            const copvr::Vec3 wristPinkyLocal = vec(wristPinkyLocalF);

            // Subtle clavicle reach/shrug (kept gentle so looking sideways never pushes a shoulder into your eye!)
            if (bClav[s] != BI_NONE) {
                const Fvector clavPos = solvedPose[bClav[s]].c;
                const Fvector shPos = solvedPose[bUpper[s]].c;
                copvr::Vec3 refDir = copvr::unit(vec(shPos) - vec(clavPos));
                copvr::Vec3 toWrist = copvr::unit(vec(wristLocal) - vec(clavPos));
                const float reachFrac = _max(0.f, _min(1.f, (shPos.distance_to(wristLocal) - (upperArmLen[s] + forearmLen[s]) * 0.78f) / 0.28f));
                const float blend = 0.08f + 0.08f * reachFrac;
                copvr::Vec3 blended = copvr::unit(refDir * (1.f - blend) + toWrist * blend);
                solvedPose[bClav[s]] = rotateSegment(solvedPose[bClav[s]], refDir, blended, vec(clavPos));
                solvedPose[bUpper[s]].mul_43(solvedPose[bClav[s]], localFromParent[bUpper[s]]);
            }

            const copvr::Vec3 shoulderPos = vec(solvedPose[bUpper[s]].c);
            const copvr::Vec3 wristPos = vec(wristLocal);
            const float sideSign = (s == 0) ? -1.f : 1.f;

            const auto pose = copvr::limb::solve(limbState[s], shoulderPos, wristPos, wristFwdLocal,
                wristDorsalLocal, wristPinkyLocal, bindDorsal[s], sideSign, vec(headLocal),
                mRight, mUp, mFwd, refShoulderMidX, refShoulderMidZ, upperArmLen[s], forearmLen[s], dt);
            auto sol = pose.arm;
            const auto& gripData=gripProfile();
            if(sol.valid && s==primaryHand() && gripData.valid && gripData.rearMagazine && nativeWrists()[s].valid) {
                Fvector localCenter;
                invWorld.transform_tiny(localCenter,gripData.magazineWorld);
                sol.elbow=copvr::clearForearm(sol,vec(localCenter),mRight*sideSign,.095f);
            }
            const float armScale = pose.scale;
            if (sol.valid) {
                // STRICT joint closure: shAnchor -> elbowPos -> wristPos is an exact closed triangle!
                // Eliminates cuff gaps, wrist detachment, and vertex stretching spikes completely!
                const copvr::Vec3 shAnchor = sol.shoulder;
                const copvr::Vec3 elbowPos = sol.elbow;
                const copvr::Vec3 upperDir = copvr::unit(elbowPos - shAnchor);
                const copvr::Vec3 lowerDir = copvr::unit(wristPos - elbowPos);

                // Export solved world-space shoulder/elbow/forearm/wrist for watch & PDA strapping + occlusion checks!
                {
                    auto& sync = fullBodyWristSync();
                    Fvector shoulderWorldPos, elbowWorldPos, forearmDirW;
                    cachedWorld.transform_tiny(shoulderWorldPos, vec(shAnchor));
                    cachedWorld.transform_tiny(elbowWorldPos, vec(elbowPos));
                    forearmDirW.sub(wristWorld, elbowWorldPos);
                    if (forearmDirW.square_magnitude() > 1e-5f) {
                        forearmDirW.normalize();
                        sync.valid[s] = true;
                        sync.frame[s] = Device.dwFrame;
                        sync.wristWorld[s] = wristWorld;
                        sync.elbowWorld[s] = elbowWorldPos;
                        sync.shoulderWorld[s] = shoulderWorldPos;
                        sync.forearmDirWorld[s] = forearmDirW;
                    }
                }

                // Exact 1-DOF Hinge-Plane Orientation (ZERO rotateSegment accumulated roll, ZERO elbow twist mismatch!)
                const copvr::Vec3 hingeRaw = copvr::cross(upperDir, lowerDir);
                const copvr::Vec3 hinge = (hingeRaw.length() > 1e-4f)
                    ? copvr::unit(hingeRaw)
                    : copvr::unit(copvr::cross(limbState[s].bend, upperDir));
                const copvr::Vec3 upperOut = copvr::unit(copvr::cross(upperDir, hinge));
                const copvr::Vec3 foreOut  = copvr::unit(copvr::cross(lowerDir, hinge));

                if (hasArmAnat[s] && hinge.length() > 0.5f && upperOut.length() > 0.5f && foreOut.length() > 0.5f) {
                    Fvector zero; zero.set(0.f, 0.f, 0.f);
                    Fmatrix curUAnat, curLAnat;
                    curUAnat.set(vec(hinge), vec(upperOut), vec(upperDir), zero);
                    curLAnat.set(vec(hinge), vec(foreOut),  vec(lowerDir), zero);
                    solvedPose[bUpper[s]].mul_43(curUAnat, upperLocalFromAnat[s]);
                    solvedPose[bUpper[s]].c = vec(shAnchor);
                    solvedPose[bForearm[s]].mul_43(curLAnat, foreLocalFromAnat[s]);
                    solvedPose[bForearm[s]].c = vec(elbowPos);
                } else {
                    const copvr::Vec3 refUpperDir = copvr::unit(vec(refPose[bForearm[s]].c) - vec(refPose[bUpper[s]].c));
                    const copvr::Vec3 refLowerDir = copvr::unit(vec(refPose[bHand[s]].c) - vec(refPose[bForearm[s]].c));
                    solvedPose[bUpper[s]] = rotateSegment(refPose[bUpper[s]], refUpperDir, upperDir, shAnchor);
                    Fmatrix invBaseU, upperDelta, alignedForearm;
                    invBaseU.invert(refPose[bUpper[s]]);
                    upperDelta.mul_43(solvedPose[bUpper[s]], invBaseU);
                    alignedForearm.mul_43(upperDelta, refPose[bForearm[s]]);
                    Fvector alignedLowerDir;
                    upperDelta.transform_dir(alignedLowerDir, vec(refLowerDir));
                    solvedPose[bForearm[s]] = rotateSegment(alignedForearm, vec(alignedLowerDir), lowerDir, elbowPos);
                }

                // The wrist stays tracked. Only the sleeve and a small part of the upper arm roll.
                if (hasRefForearmDorsal[s]) {
                    Fvector base;
                    solvedPose[bForearm[s]].transform_dir(base, vec(refForearmDorsalLocal[s]));
                    const auto neutral = copvr::unit(vec(base) - lowerDir * copvr::dot(vec(base), lowerDir));
                    if (neutral.length() > 0.5f) {
                        const float fore = limbState[s].trackRoll(lowerDir, neutral, wristDorsalLocal,
                            wristPinkyLocal * sideSign, pose.straight, dt);
                        const float upMax = 0.24f + 0.98f * pose.straight;
                        const float up = std::clamp(fore * (0.14f + 0.34f * pose.straight), -upMax, upMax);
                        auto rollBone = [](Fmatrix& bone, copvr::Vec3 axis, float angle) {
                            const auto v = axis * sinf(0.5f * angle);
                            const copvr::Quaternion q{v.x, v.y, v.z, cosf(0.5f * angle)};
                            bone.i = vec(copvr::rotate(q, vec(bone.i)));
                            bone.j = vec(copvr::rotate(q, vec(bone.j)));
                            bone.k = vec(copvr::rotate(q, vec(bone.k)));
                        };
                        rollBone(solvedPose[bUpper[s]], upperDir, up);
                        rollBone(solvedPose[bForearm[s]], lowerDir, fore);
                    }
                }

                // Distortion-free exact directional stretch strictly along bone axes (zero shear at any local bone roll!)
                if (fabsf(armScale - 1.f) > 0.004f) {
                    const float thickScale = 1.f + (armScale - 1.f) * 0.25f;
                    auto stretchAlongDir = [&](Fmatrix& m, const copvr::Vec3& dir) {
                        auto xf = [&](Fvector& col) {
                            const copvr::Vec3 v = vec(col);
                            const float proj = copvr::dot(v, dir);
                            col = vec(v * thickScale + dir * (proj * (armScale - thickScale)));
                        };
                        xf(m.i); xf(m.j); xf(m.k);
                    };
                    stretchAlongDir(solvedPose[bUpper[s]], upperDir);
                    stretchAlongDir(solvedPose[bForearm[s]], lowerDir);
                }
                if ((Device.dwFrame % 300) == 0) {
                    const float bendDeg = rad2deg(acosf(_max(-1.f, _min(1.f, copvr::dot(lowerDir, wristFwdLocal)))));
                    Msg("* CoPVR FullBodyIK[%c]: eyeH=%.2f rig=%.2f dist=%.2f scale=%.2f phi=%.1f wBend=%.1f sh=(%.2f,%.2f,%.2f) wr=(%.2f,%.2f,%.2f)",
                        s == 0 ? 'L' : 'R', standEyeAboveGround, rigScale, (wristPos-shoulderPos).length(), armScale, rad2deg(pose.swivel), bendDeg,
                        shAnchor.x, shAnchor.y, shAnchor.z,
                        wristPos.x, wristPos.y, wristPos.z);
                }
                // Place wrist marker at exact target wrist (collapse anchor for hidden 3rd-person hand)
                solvedPose[bHand[s]] = solvedPose[bForearm[s]];
                solvedPose[bHand[s]].c = vec(wristPos);
                // Export exact twisted 3D forearm bone world matrix (= cachedWorld * solvedPose[bForearm[s]],
                // bit-for-bit identical to the GPU skinning matrix!) & dorsal normal for conformal bandage wrapping!
                {
                    auto& sync = fullBodyWristSync();
                    sync.forearmBoneWorld[s].mul_43(cachedWorld, solvedPose[bForearm[s]]);
                    sync.elbowBendRad[s] = acosf(_max(-1.f, _min(1.f, copvr::dot(upperDir, lowerDir))));
                    Fvector dModel, dWorld;
                    solvedPose[bForearm[s]].transform_dir(dModel, vec(refForearmDorsalLocal[s]));
                    cachedWorld.transform_dir(dWorld, dModel);
                    if (dWorld.square_magnitude() > 1e-5f) {
                        dWorld.normalize();
                        sync.forearmDorsalWorld[s] = dWorld;
                        sync.hasDorsal[s] = true;
                    }
                }
            }
        }

        // 7. Biomechanical Human Gait Cycle (walk/sprint) + Grounded Turn-In-Place Stepping + 2-Bone LEG IK!
        const Fvector vel = bodyHeading().worldVel;
        const float horizSpeed = sqrtf(vel.x * vel.x + vel.z * vel.z);

        // Smoothly blend between planted standing/turn-in-place feet (gaitBlend=0) and continuous human walk/run cycle (gaitBlend=1).
        // Capping cadence to true human biomechanics (0.67 Hz slow walk, ~1.0 Hz normal walk, ~1.33 Hz max sprint) prevents
        // cartoon "fast tippy-tap" legs even at S.T.A.L.K.E.R.'s high 4-8 m/s movement speeds!
        const float wantGait = inAir ? 0.f : _max(0.f, _min(1.f, (horizSpeed - 0.18f) / 0.55f));
        gaitBlend += (wantGait - gaitBlend) * (1.f - expf((wantGait > gaitBlend ? -8.f : -6.5f) * dt));

        if (horizSpeed > 0.15f) {
            Fvector moveDir;
            moveDir.set(vel.x / horizSpeed, 0.f, vel.z / horizSpeed);
            smoothMoveDir.lerp(smoothMoveDir, moveDir, 1.f - expf(-12.f * dt));
            smoothMoveDir.y = 0.f;
            if (smoothMoveDir.square_magnitude() > 1e-4f) smoothMoveDir.normalize();
            else smoothMoveDir = torsoFwd;
        } else {
            smoothMoveDir.lerp(smoothMoveDir, torsoFwd, 1.f - expf(-4.f * dt));
            smoothMoveDir.y = 0.f;
            if (smoothMoveDir.square_magnitude() > 1e-4f) smoothMoveDir.normalize();
        }

        const float speedNorm = _max(0.f, _min(1.f, horizSpeed / 7.5f));
        const float gaitFreq = 0.55f + 0.78f * powf(speedNorm, 0.70f); // 0.67 Hz slow, 1.01 Hz walk, 1.33 Hz sprint
        if (gaitBlend > 0.01f) {
            gaitPhase += dt * gaitFreq * PI_MUL_2;
            if (gaitPhase > PI_MUL_2) gaitPhase -= PI_MUL_2;
        }
        const float strideAmp = (0.22f + 0.22f * speedNorm) * rigScale;
        const float stepLiftMax = (0.06f + 0.10f * speedNorm) * rigScale;

        // Compute ideal standing foot positions directly under pelvis (zero sudden jump when starting/stopping!)
        Fvector idealFoot[2];
        for (int s = 0; s < 2; ++s) {
            const float sideSign = (s == 0) ? -1.f : 1.f;
            idealFoot[s] = rootWorldPos;
            idealFoot[s].mad(torsoRight, sideSign * stanceHalfWidth * rigScale);
            if (inAir) {
                // Classic VR jump tuck: lift boots cleanly under the height-capped body, knees naturally bent
                idealFoot[s].y = bodyBaseY + 0.14f;
                idealFoot[s].mad(torsoFwd, s == 0 ? 0.06f : -0.05f);
            } else {
                idealFoot[s].y = raycastGround(actor, idealFoot[s].x, smoothGroundY, idealFoot[s].z);
            }
        }

        // Initialize, airborne-follow, or teleport-snap standing feet
        for (int s = 0; s < 2; ++s) {
            const float dSq = feet[s].planted.distance_to_sqr(idealFoot[s]);
            if (inAir) {
                feet[s].stepping = false;
                feet[s].progress = 1.f;
                feet[s].planted.lerp(feet[s].planted, idealFoot[s], 1.f - expf(-16.f * dt));
                feet[s].yaw = torsoYaw;
            } else if (!feet[s].init || dSq > 1.35f * 1.35f) {
                feet[s].init = true;
                feet[s].stepping = false;
                feet[s].progress = 1.f;
                feet[s].planted = idealFoot[s];
                feet[s].start = idealFoot[s];
                feet[s].target = idealFoot[s];
                feet[s].yaw = torsoYaw;
                feet[s].startYaw = torsoYaw;
                feet[s].targetYaw = torsoYaw;
            }
        }

        // Trigger calm alternating turn-in-place / micro-adjustment steps ONLY when mostly stationary
        const bool anyStepping = feet[0].stepping || feet[1].stepping;
        if (!inAir && gaitBlend < 0.20f && !anyStepping) {
            int bestSide = -1;
            float bestScore = 0.f;
            for (int s = 0; s < 2; ++s) {
                const float dx = idealFoot[s].x - feet[s].planted.x;
                const float dz = idealFoot[s].z - feet[s].planted.z;
                const float dist = sqrtf(dx * dx + dz * dz);
                const float yawErr = _abs(wrapAnglePi(torsoYaw - feet[s].yaw));
                if (dist > 0.28f || yawErr > 0.78f) {
                    const float score = dist + yawErr * 0.25f;
                    if (score > bestScore) { bestScore = score; bestSide = s; }
                }
            }
            if (bestSide >= 0) {
                auto& f = feet[bestSide];
                f.stepping = true;
                f.progress = 0.f;
                f.start = f.planted;
                f.target = idealFoot[bestSide];
                f.startYaw = f.yaw;
                f.targetYaw = torsoYaw;
                const float stepDist = f.start.distance_to(f.target);
                f.stepLift = _max(0.05f, _min(0.12f, stepDist * 0.22f));
            }
        }

        // Advance standing/gait feet and solve 2-bone Leg IK for both legs
        for (int s = 0; s < 2; ++s) {
            auto& f = feet[s];
            Fvector standFoot = f.planted;
            float footYaw = f.yaw;
            float footLiftFrac = 0.f;

            if (gaitBlend > 0.20f) {
                // While walking/running, keep planted anchor synced smoothly under the stance so stopping has zero foot pop
                f.stepping = false;
                f.progress = 1.f;
                f.planted.lerp(f.planted, idealFoot[s], 1.f - expf(-8.f * dt));
                f.yaw = wrapAnglePi(f.yaw + wrapAnglePi(torsoYaw - f.yaw) * (1.f - expf(-10.f * dt)));
                standFoot = f.planted;
                footYaw = f.yaw;
            } else if (f.stepping) {
                // Calm standing adjustment step (~0.55s per step)
                f.progress += dt * 1.80f;
                f.target.lerp(f.target, idealFoot[s], _min(1.f, dt * 6.f));
                f.targetYaw = torsoYaw;
                if (f.progress >= 1.f) {
                    f.progress = 1.f;
                    f.stepping = false;
                    f.planted = f.target;
                    f.yaw = f.targetYaw;
                    standFoot = f.planted;
                    footYaw = f.yaw;
                } else {
                    const float t = f.progress;
                    const float smoothT = t * t * (3.f - 2.f * t);
                    standFoot.lerp(f.start, f.target, smoothT);
                    footLiftFrac = sinf(t * PI);
                    standFoot.y += footLiftFrac * f.stepLift;
                    footYaw = wrapAnglePi(f.startYaw + wrapAnglePi(f.targetYaw - f.startYaw) * smoothT);
                }
            } else if (!inAir) {
                f.planted.y = raycastGround(actor, f.planted.x, smoothGroundY, f.planted.z);
                standFoot = f.planted;
            } else {
                standFoot = f.planted;
                footLiftFrac = 0.45f; // slight relaxed toe-down angle in mid-air
            }

            Fvector footWorld = standFoot;
            if (!inAir && gaitBlend > 0.01f) {
                const float ph = gaitPhase + (s == 1 ? PI : 0.f);
                const float swing = sinf(ph);
                const float lift = _max(0.f, cosf(ph));
                Fvector gaitFoot = idealFoot[s];
                gaitFoot.mad(smoothMoveDir, swing * strideAmp);
                gaitFoot.y = raycastGround(actor, gaitFoot.x, smoothGroundY, gaitFoot.z) + lift * stepLiftMax;
                footWorld.lerp(standFoot, gaitFoot, gaitBlend);
                footLiftFrac = footLiftFrac * (1.f - gaitBlend) + lift * gaitBlend;
                footYaw = wrapAnglePi(footYaw + wrapAnglePi(torsoYaw - footYaw) * gaitBlend);
                if (gaitBlend > 0.5f) {
                    f.planted = gaitFoot;
                    f.planted.y -= lift * stepLiftMax;
                }
            }

            if (bThigh[s] == BI_NONE || bCalf[s] == BI_NONE || bFoot[s] == BI_NONE) continue;

            // Hip position comes from the crouched pelvis
            const copvr::Vec3 hipPos = vec(solvedPose[bThigh[s]].c);

            // Target ankle position in model-local space (footWorld + footHeight above sole)
            Fvector ankleWorld = footWorld;
            ankleWorld.y += footRefY * rigScale;
            Fvector ankleLocal;
            invWorld.transform_tiny(ankleLocal, ankleWorld);
            const copvr::Vec3 anklePos = vec(ankleLocal);

            // Knee pole vector: strongly forward + slightly outward (anatomical human knee bend!)
            const float sideSign = (s == 0) ? -1.f : 1.f;
            const copvr::Vec3 kneeHint = hipPos + copvr::unit(mFwd * 0.92f + mRight * (sideSign * 0.18f)) * 0.50f;

            const auto legSol = copvr::solveArm(hipPos, anklePos, kneeHint, thighLen[s], calfLen[s]);
            if (legSol.valid) {
                const copvr::Vec3 thighDir = copvr::unit(legSol.elbow - legSol.shoulder);
                const copvr::Vec3 kneePos = hipPos + thighDir * thighLen[s];
                const copvr::Vec3 calfDir = copvr::unit(legSol.wrist - legSol.elbow);

                const copvr::Vec3 refThighDir = copvr::unit(vec(refPose[bCalf[s]].c) - vec(refPose[bThigh[s]].c));
                const copvr::Vec3 refCalfDir = copvr::unit(vec(refPose[bFoot[s]].c) - vec(refPose[bCalf[s]].c));

                solvedPose[bThigh[s]] = rotateSegment(refPose[bThigh[s]], refThighDir, thighDir, hipPos);
                Fmatrix invRefT, thighDelta, alignedCalf;
                invRefT.invert(refPose[bThigh[s]]);
                thighDelta.mul_43(solvedPose[bThigh[s]], invRefT);
                alignedCalf.mul_43(thighDelta, refPose[bCalf[s]]);
                Fvector alignedCalfDir;
                thighDelta.transform_dir(alignedCalfDir, vec(refCalfDir));

                solvedPose[bCalf[s]] = rotateSegment(alignedCalf, vec(alignedCalfDir), calfDir, kneePos);

                // Keep foot level with the ground, aligned to footYaw, with slight heel lift while stepping
                const float relFootYaw = wrapAnglePi(footYaw - torsoYaw);
                const float footPitch = -footLiftFrac * 0.22f;
                const Fmatrix footRot = makeLocalRot(footPitch, relFootYaw, 0.f);
                Fmatrix flatFoot;
                Fmatrix refFootRot = refPose[bFoot[s]];
                refFootRot.c.set(0.f, 0.f, 0.f);
                flatFoot.mul_43(footRot, refFootRot);
                flatFoot.c = vec(kneePos + calfDir * calfLen[s]);
                solvedPose[bFoot[s]] = flatFoot;
            }
        }

        // 8. Propagate all remaining child/accessory bones (toes, pouches, Exo pistons, kneepads) & apply collapses
        // Tuck collapsed head AND neck cleanly deep inside the upper chest (bSpine2) AFTER clavicles/arms are solved,
        // so looking straight down NEVER shows a stretched collar/neck wall under the chin!
        Fvector headAnchor = (bSpine2 != BI_NONE) ? solvedPose[bSpine2].c : ((bNeck != BI_NONE) ? solvedPose[bNeck].c : Fvector().set(0.f, 1.30f, 0.f));
        headAnchor.y -= (0.04f + 0.04f * smoothLookDown);
        headAnchor.x -= mFwd.x * (0.05f + 0.03f * smoothLookDown);
        headAnchor.z -= mFwd.z * (0.05f + 0.03f * smoothLookDown);
        const Fvector lHandAnchor = (bHand[0] != BI_NONE) ? solvedPose[bHand[0]].c : headAnchor;
        const Fvector rHandAnchor = (bHand[1] != BI_NONE) ? solvedPose[bHand[1]].c : headAnchor;

        auto isSolvedDirect = [&](u16 b) -> bool {
            return b == bPelvis || b == bSpine || b == bSpine1 || b == bSpine2 ||
                b == bClav[0] || b == bClav[1] || b == bUpper[0] || b == bUpper[1] ||
                b == bForearm[0] || b == bForearm[1] || b == bHand[0] || b == bHand[1] ||
                b == bThigh[0] || b == bThigh[1] || b == bCalf[0] || b == bCalf[1] ||
                b == bFoot[0] || b == bFoot[1];
        };

        for (u16 b : topoOrder) {
            if (collapseGroup[b] == 1) {
                solvedPose[b] = makeCollapsed(headAnchor);
            } else if (collapseGroup[b] == 2) {
                solvedPose[b] = makeCollapsed(lHandAnchor);
            } else if (collapseGroup[b] == 3) {
                solvedPose[b] = makeCollapsed(rHandAnchor);
            } else if (!isSolvedDirect(b)) {
                const u16 p = parentId[b];
                if (p != BI_NONE && p < boneCount)
                    solvedPose[b].mul_43(solvedPose[p], localFromParent[b]);
            }
        }
        // Collapse bNeck skin vertices AFTER all child bones (clavicles/shoulders) have already been solved!
        // Because applyBoneCb overwrites each bone's mTransform directly, collapsing bNeck here hides the
        // chin-blocking collar ring cleanly without affecting the shoulders or arms!
        if (bNeck != BI_NONE && bNeck < boneCount) {
            solvedPose[bNeck] = makeCollapsed(headAnchor);
        }

        // Variant 1A Adaptive Torso Slimming: compress bulky 3rd-person NPC armor depth along forward Z
        // proportionally to each suit's measured chest/waist protrusion (Exoskeleton 27.7cm -> ~12.8cm,
        // Bulat/Freedom-2 23.9cm -> ~12.8cm, Zarya 15.4cm -> ~13.0cm) AFTER arms & legs are solved!
        // Arms, shoulders, sleeves, and thighs keep 100% full anatomical proportions, while belt & chest pouches
        // automatically follow pelvisWorld & chestWorld 1:1 with zero floating or clipping!
        auto slimTorsoForward = [&](u16 b, float zScale) {
            if (b == BI_NONE || b >= boneCount) return;
            auto shrinkCol = [&](Fvector& col) {
                const copvr::Vec3 v = vec(col);
                const float proj = copvr::dot(v, mFwd);
                col = vec(v + mFwd * (proj * (zScale - 1.f)));
            };
            shrinkCol(solvedPose[b].i);
            shrinkCol(solvedPose[b].j);
            shrinkCol(solvedPose[b].k);
        };
        const float chestZScale = _max(0.45f, _min(0.84f, 0.128f / _max(0.128f, suitChestFrontR)));
        const float waistZScale = _max(0.56f, _min(0.90f, 0.138f / _max(0.138f, suitWaistFrontR)));
        const float lowerSpineZ = waistZScale + (chestZScale - waistZScale) * 0.45f;
        slimTorsoForward(bPelvis, waistZScale);
        slimTorsoForward(bSpine,  lowerSpineZ);
        slimTorsoForward(bSpine1, chestZScale);
        slimTorsoForward(bSpine2, chestZScale * 0.96f);

        // Export exact GPU-identical world transforms of pelvis, chest (spine2), and thighs for conformal belt/holster/pouches!
        {
            auto& sync = fullBodyWristSync();
            if (bPelvis != BI_NONE && bPelvis < boneCount) sync.pelvisWorld.mul_43(cachedWorld, solvedPose[bPelvis]);
            if (bSpine2 != BI_NONE && bSpine2 < boneCount) sync.chestWorld.mul_43(cachedWorld, solvedPose[bSpine2]);
            for (int s = 0; s < 2; ++s) {
                if (bThigh[s] != BI_NONE && bThigh[s] < boneCount) sync.thighWorld[s].mul_43(cachedWorld, solvedPose[bThigh[s]]);
            }
            sync.bodyFrameNum = Device.dwFrame;
        }

        k->CalculateBones_Invalidate();
        k->CalculateBones(TRUE);
        lastSolvedFrame = Device.dwFrame;
    }

    void render(CActor& actor, const Fmatrix& camera, const Fmatrix& body, const CopVrControls* controls, u32 context, IRenderable* root) {
        loadCustomRig();
        const bool enabled = (strstr(Core.Params, "-copvr_fullbody") != nullptr) || vrRigConfig().bodyVisible;
        if (!enabled) return;
        ensure(actor);
        if (!visual) return;
        if (lastSolvedFrame != Device.dwFrame) {
            solve(actor, camera, body, controls);
        }
#if defined(XR_PLATFORM_ANDROID)
        copvr_temporal_local(Device.dwFrame, visual);
#endif
        GEnv.Render->add_Visual(context, root, visual, cachedWorld);
    }
};

inline VrFullBodyRig& fullBodyRig() { static VrFullBodyRig value; return value; }

} // namespace copvr_game
