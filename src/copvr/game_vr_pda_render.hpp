#pragma once
#include "game_vr_conformal_straps.hpp"
#include "game_vr_fullbody_ik.hpp"
#include "game_vr_controls.hpp"
#include "vr_bridge_api.h"
#include "temporal_api.hpp"
#include "xrEngine/Environment.h"
#include "xrEngine/IGame_Persistent.h"
#include "xrGame/Actor.h"
#include "xrGame/MainMenu.h"
#include "xrGame/UIGameCustom.h"
#include "xrGame/ui/UIPdaWnd.h"
#include "Include/xrRender/RenderVisual.h"
#include "Include/xrRender/Kinematics.h"
#include <algorithm>
#include <cmath>

namespace copvr_game {
// Use the actual submitted model placement, including mirrored mounts.
// The depth buffer selects visible pixels inside the oriented bounds.
inline void trackEquipmentMotion(IRenderVisual* visual, const Fmatrix& transform) {
#if defined(XR_PLATFORM_ANDROID)
    if (!visual || !copvr_temporal_collecting(Device.dwFrame)) return;
    Fvector local, half;
    visual->getVisData().box.get_CD(local, half);
    Fmatrix box=transform;
    transform.transform_tiny(box.c, local);
    copvr_temporal_equipment(Device.dwFrame, visual, &box._11, &half.x);
    if(auto* bones=visual->dcast_PKinematics(); bones && bones->LL_BoneCount()>1)
        copvr_temporal_local(Device.dwFrame, visual);
#endif
}

struct PdaRigSettings {
    // Mounted on the dominant forearm.
    // X: along forearm (-elbow / +wrist). -0.088m sits cleanly behind right wrist without hitting grips.
    // Y: radial distance from forearm bone center to PDA center along mountNormal (0.048m hugs sleeve cleanly).
    // Z: lateral shift across forearm.
    Fvector offset{-0.085f, 0.044f, 0.000f};
    // Exact dorsal mirror of the left-wrist Casio watch (0 deg):
    // Keeps the PDA flush with the back of the right hand/forearm so raising your bent right arm
    // points the screen straight at your eyes symmetrically with the left watch!
    float mountAngleDeg = 0.f;
    // Straight along the forearm (0 deg crookedness; hot-reloadable via copvr_rig.ltx [vr_pda])
    Fvector rotDeg{0.f, 0.f, 0.f};
    float width = 0.130f;            // Sleek realistic military wrist PDA width (13.0 cm, down from chunky 17.5 cm)
    float interactiveWidth = 0.172f; // Crisp interactive OpenXR quad snug over the 3D PDA
    bool visible = true;
};

inline const PdaRigSettings& pdaRigSettings() {
    static PdaRigSettings cfg;
    static u32 lastCheck = 0;
    if (lastCheck == 0 || Device.dwTimeGlobal - lastCheck > 4000) {
        lastCheck = Device.dwTimeGlobal ? Device.dwTimeGlobal : 1;
        string_path path;
        FS.update_path(path, "$game_config$", "copvr_rig.ltx");
        if (FS.exist(path)) {
            CInifile ini(path, TRUE, TRUE, FALSE);
            if (ini.section_exist("vr_pda")) {
                if (ini.line_exist("vr_pda", "offset")) cfg.offset = ini.r_fvector3("vr_pda", "offset");
                if (ini.line_exist("vr_pda", "mount_angle")) cfg.mountAngleDeg = std::clamp(ini.r_float("vr_pda", "mount_angle"), -120.f, 150.f);
                if (ini.line_exist("vr_pda", "rot")) cfg.rotDeg = ini.r_fvector3("vr_pda", "rot");
                if (ini.line_exist("vr_pda", "width")) cfg.width = std::clamp(ini.r_float("vr_pda", "width"), 0.10f, 0.26f);
                if (ini.line_exist("vr_pda", "interactive_width")) cfg.interactiveWidth = std::clamp(ini.r_float("vr_pda", "interactive_width"), 0.14f, 0.32f);
                if (ini.line_exist("vr_pda", "visible")) cfg.visible = ini.r_bool("vr_pda", "visible");
            }
        }
    }
    return cfg;
}

// Compute dominant forearm PDA face basis in world space:
//   +face.i (+X) = screen RIGHT (toward right elbow)
//   +face.j (+Y) = screen NORMAL (out of inner-top forearm directly toward eyes)
//   +face.k (+Z) = screen UP (top of PDA screen)
inline bool computeForearmPdaFace(const Fmatrix& camera, const CopVrControls& controls, float caseHalfThickness, Fmatrix& outFace) {
    const int side = copvr::dominantHand();
    Fmatrix aim; Fvector grip;
    if (!hand(controls, side, camera, aim, grip)) return false;

    const auto& socket = palmSockets()[side];
    if (!socket.valid) return false;

    // These are world poses. At sprint speed even a single old sample can
    // leave the PDA behind the hand by more than the length of its case.
    Fvector anchor{};
    Fvector fDir{};
    Fvector dorsal{};
    const auto& tw = trackedWristWorld();
    if (tw.valid[side] && tw.frame[side] == Device.dwFrame) {
        anchor = tw.pose[side].c;
        fDir = tw.forearmFwd[side];
        dorsal = tw.dorsalUp[side];
    } else {
        Fmatrix wrist;
        wrist.mul_43(aim, socket.wristFromGrip);
        Fvector palm = trackedPalm(aim, grip, side), offset;
        wrist.transform_dir(offset, socket.boneLocal);
        wrist.c.sub(palm, offset);

        Fmatrix inverseSocket, roll, inverseCalibration, anatomical;
        inverseSocket.invert(socket.wristFromGrip);
        roll.rotateZ(side ? -PI_DIV_2 : PI_DIV_2);
        inverseCalibration.mul_43(inverseSocket, roll);
        anatomical.mul_43(wrist, inverseCalibration);
        anchor = wrist.c;
        fDir = anatomical.k;
        dorsal = anatomical.j;
    }
    fDir.normalize_safe();

    static Fvector lastValidDorsal{0.f, 1.f, 0.f};
    const auto& fbSync = fullBodyWristSync();
    const bool useFullBody = fbSync.valid[side] && fbSync.frame[side] == Device.dwFrame &&
                             fbSync.forearmDirWorld[side].square_magnitude() > 0.5f;
    if (useFullBody) {
        fDir = fbSync.forearmDirWorld[side];
        fDir.normalize();
        anchor = fbSync.wristWorld[side];
        if (fbSync.hasDorsal[side]) dorsal = fbSync.forearmDorsalWorld[side];
    }

    // Project dorsal perpendicular to forearm axis (with smooth fallback if nearly collinear)
    dorsal.mad(fDir, -dorsal.dotproduct(fDir));
    if (dorsal.square_magnitude() > 0.02f) {
        dorsal.normalize();
        lastValidDorsal = dorsal;
    } else {
        dorsal = lastValidDorsal;
        dorsal.mad(fDir, -dorsal.dotproduct(fDir));
        if (dorsal.square_magnitude() > 1e-4f) dorsal.normalize();
        else dorsal.set(0.f, 1.f, 0.f);
    }

    Fvector across;
    across.crossproduct(dorsal, fDir);
    across.normalize_safe();

    // Reverse both horizontal axes together to keep text readable.
    if (!side) across.mul(-1.f);
    // Base dorsal-mounted frame on right forearm:
    //   rightVec = -fDir (toward right elbow = screen RIGHT)
    //   dorsal   = +back of hand
    //   across   = +far/top edge
    // Rotate around forearm axis (`rightVec`) by `mountAngleDeg` toward `-across` (inner/palm-facing side -> toward eyes!)
    const auto& cfg = pdaRigSettings();
    const float mRad = deg2rad(cfg.mountAngleDeg);
    const float cm = cosf(mRad), sm = sinf(mRad);

    Fvector mountNormal, mountUp, mountRight;
    mountRight.mul(fDir, side ? -1.f : 1.f);
    mountNormal.set(
        dorsal.x * cm - across.x * sm,
        dorsal.y * cm - across.y * sm,
        dorsal.z * cm - across.z * sm);
    mountNormal.normalize_safe();
    mountUp.set(
        across.x * cm + dorsal.x * sm,
        across.y * cm + dorsal.y * sm,
        across.z * cm + dorsal.z * sm);
    mountUp.normalize_safe();

    Fmatrix face;
    face.identity();
    face.i = mountRight;
    face.j = mountNormal;
    face.k = mountUp;

    // Position strictly along the forearm bone axis (`fDir`) and out along `mountNormal` so the 3D PDA
    // always hugs the right jacket sleeve flush on EVERY suit (Novice, Zarya, SEVA, Bulat, Exoskeleton)!
    const auto& fbPda = fullBodyWristSync();
    if (useFullBody && fbPda.hasSleeveHull[side]) {
        const float L = _max(0.14f, fbPda.sleeveLen[side]);
        const float tPda = _max(0.35f, _min(0.84f, 1.f + cfg.offset.x / L));
        // On Exoskeleton, rotate +48 deg toward thumb/radial side (+sleeveAxY on right arm in X-Ray LH) to clear dorsal piston rod!
        const float pdaHullAng = fbPda.isExoSuit ? (side ? 0.84f : -0.84f) : 0.f;
        const float ca = cosf(pdaHullAng), sa = sinf(pdaHullAng);
        Fvector radLoc;
        radLoc.set(
            fbPda.sleeveAxX[side].x * ca + fbPda.sleeveAxY[side].x * sa,
            fbPda.sleeveAxX[side].y * ca + fbPda.sleeveAxY[side].y * sa,
            fbPda.sleeveAxX[side].z * ca + fbPda.sleeveAxY[side].z * sa);
        radLoc.normalize_safe();
        Fvector wRad, wFDir;
        fbPda.forearmBoneWorld[side].transform_dir(wRad, radLoc); wRad.normalize_safe();
        fbPda.forearmBoneWorld[side].transform_dir(wFDir, fbPda.sleeveAxZ[side]); wFDir.normalize_safe();
        Fvector wAcross; wAcross.crossproduct(wRad, wFDir); wAcross.normalize_safe();
        if (!side) wAcross.mul(-1.f);
        Fvector mRight; mRight.mul(wFDir, side ? -1.f : 1.f);
        Fvector mNorm, mUp;
        mNorm.set(wRad.x * cm - wAcross.x * sm, wRad.y * cm - wAcross.y * sm, wRad.z * cm - wAcross.z * sm);
        mNorm.normalize_safe();
        mUp.set(wAcross.x * cm + wRad.x * sm, wAcross.y * cm + wRad.y * sm, wAcross.z * cm + wRad.z * sm);
        mUp.normalize_safe();
        face.i = mRight;
        face.j = mNorm;
        face.k = mUp;
        const float rSleeve = fbPda.sampleSleeveR(side, tPda, pdaHullAng);
        Fvector posLoc; posLoc.set(0.f, 0.f, 0.f);
        posLoc.mad(fbPda.sleeveAxZ[side], tPda * L);
        posLoc.mad(radLoc, rSleeve + sleeveBandGap + pdaBandThickness + pdaBackGap + caseHalfThickness);
        fbPda.forearmBoneWorld[side].transform_tiny(face.c, posLoc);
    } else {
        const float sleeveExtra = useFullBody ? 0.004f : 0.f;
        face.c = anchor;
        face.c.mad(fDir, cfg.offset.x);
        face.c.mad(mountNormal, cfg.offset.y + sleeveExtra);
        face.c.mad(mountUp, cfg.offset.z);
    }

    if (fabsf(cfg.rotDeg.x) > 0.01f || fabsf(cfg.rotDeg.y) > 0.01f || fabsf(cfg.rotDeg.z) > 0.01f) {
        Fmatrix rx, ry, rz, r1, r2, rotated;
        rx.rotateX(deg2rad(cfg.rotDeg.x));
        ry.rotateY(deg2rad(cfg.rotDeg.y));
        rz.rotateZ(deg2rad(cfg.rotDeg.z));
        r1.mul_43(ry, rx);
        r2.mul_43(r1, rz);
        rotated.mul_43(face, r2);
        face = rotated;
    }

    outFace = face;
    return true;
}

struct VrForearmPdaVisual {
    IRenderVisual* visual = nullptr;
    xr_vector<IRenderVisual*> bodySubModels; // Non-emissive metallic PDA housing sub-meshes (skips bright selflight screen!)
    bool hasSplitScreenSubModel = false;
    bool hasExactScreenRect = false;
    // Exact screen cutout in face-local normalized units (relative to unscaled model -> scaled by modelScale())
    float scrMinX = 0.f, scrMaxX = 0.f, scrMinZ = 0.f, scrMaxZ = 0.f, scrTopY = 0.f;
    bool attempted = false;
    Fvector boxCenter{0.f, 0.f, 0.f};
    Fmatrix alignRot = Fidentity; // Maps model local coords -> PDA face (+X width, +Y normal, +Z height)
    float longExt = 0.16f;
    float medExt = 0.10f;
    float thinExt = 0.018f;

    // Cached current-frame face pose so 3D model pass and UI screen pass match 1:1
    Fmatrix cachedFace = Fidentity;
    u32 cachedFrame = u32(-1);
    bool cachedValid = false;

    void destroy() {
        bodySubModels.clear();
        hasSplitScreenSubModel = false;
        hasExactScreenRect = false;
        if (visual) {
            GEnv.Render->model_Delete(visual);
            visual = nullptr;
        }
        attempted = false;
        cachedValid = false;
        cachedFrame = u32(-1);
    }

    void ensureLoaded() {
        if (attempted) return;
        attempted = true;

        LPCSTR visName = "dynamics\\devices\\dev_pda\\dev_pda";
        if (pSettings && pSettings->section_exist("device_pda") && pSettings->line_exist("device_pda", "visual")) {
            LPCSTR cfgVis = pSettings->r_string("device_pda", "visual");
            if (cfgVis && cfgVis[0]) visName = cfgVis;
        }

        visual = GEnv.Render->model_Create(visName);
        if (!visual) {
            Msg("! CoPVR: Failed to load 3D PDA visual '%s'", visName);
            return;
        }

        if (auto k = visual->dcast_PKinematics()) {
            k->CalculateBones(TRUE);
        }

        const Fbox& box = visual->getVisData().box;
        Fvector extent;
        box.getcenter(boxCenter);
        box.getsize(extent);

        // Identify thin (thickness/screen normal), medium (height), and long (width) axes from OGF bounding box.
        const float ex[3] = {extent.x, extent.y, extent.z};
        int idx[3] = {0, 1, 2};
        std::sort(idx, idx + 3, [&](int a, int b) { return ex[a] < ex[b]; });
        const int thinAxis = idx[0];
        const int medAxis  = idx[1];
        const int longAxis = idx[2];

        thinExt = std::max(0.008f, ex[thinAxis]);
        medExt  = std::max(0.020f, ex[medAxis]);
        longExt = std::max(0.030f, ex[longAxis]);

        // Build right-handed orthonormal rotation mapping model's (longAxis, thinAxis, medAxis) -> (+X, +Y, +Z) of face.
        auto basisAxis = [](int a) -> Fvector {
            Fvector v;
            v.set(a == 0 ? 1.f : 0.f, a == 1 ? 1.f : 0.f, a == 2 ? 1.f : 0.f);
            return v;
        };
        Fvector rX = basisAxis(longAxis); // model axis mapped to +face.i (width)
        Fvector rY = basisAxis(thinAxis); // model axis mapped to +face.j (screen normal)
        Fvector rZ = basisAxis(medAxis);  // model axis mapped to +face.k (height)

        // Ensure proper right-handed rotation (det = +1) so mesh winding never flips!
        Fvector crossXY;
        crossXY.crossproduct(rX, rY);
        if (crossXY.dotproduct(rZ) < 0.f) {
            rZ.invert();
        }

        alignRot.identity();
        alignRot._11 = rX.x; alignRot._12 = rY.x; alignRot._13 = rZ.x;
        alignRot._21 = rX.y; alignRot._22 = rY.y; alignRot._23 = rZ.y;
        alignRot._31 = rX.z; alignRot._32 = rY.z; alignRot._33 = rZ.z;

        // Inspect sub-models of dev_pda.ogf:
        // In S.T.A.L.K.E.R. CoP, dev_pda.ogf splits its bright emissive `selflight` screen polygon into a flat child mesh!
        // Skipping that selflight child eliminates the weird white HDR bloom glow on the player's fingers AND lets us
        // measure the EXACT millimeter screen cutout rectangle of the 3D PDA model!
        bodySubModels.clear();
        hasSplitScreenSubModel = false;
        hasExactScreenRect = false;
        u8 subCount = 0;
        for (u8 i = 0; i < 16; ++i) {
            IRenderVisual* sub = visual->getSubModel(i);
            if (!sub) break;
            ++subCount;
            const Fbox& sb = sub->getVisData().box;
            Fvector se, sc;
            sb.getsize(se);
            sb.getcenter(sc);
            const float sArr[3] = {se.x, se.y, se.z};
            const float sThin = sArr[thinAxis];
            const float sLong = sArr[longAxis];
            const float sMed  = sArr[medAxis];
            Msg("* CoPVR: 3D PDA sub[%u] ext=(%.3f,%.3f,%.3f) thin=%.4f long=%.4f med=%.4f",
                unsigned(i), se.x, se.y, se.z, sThin, sLong, sMed);

            // Detect the flat emissive screen polygon (thin < 35% of case thickness, wide > 35% of case width)
            if (!hasExactScreenRect && sThin < thinExt * 0.35f && sLong > longExt * 0.35f && sMed > medExt * 0.35f) {
                hasSplitScreenSubModel = true;
                hasExactScreenRect = true;
                // Transform sub-model AABB corners into centered face-local unscaled coordinates
                Fvector pMin, pMax, dMin, dMax;
                dMin.sub(sb.vMin, boxCenter);
                dMax.sub(sb.vMax, boxCenter);
                alignRot.transform_dir(pMin, dMin);
                alignRot.transform_dir(pMax, dMax);
                // Verify front-face polarity: screen sub-model MUST sit on the +rY (screen normal) side!
                if (0.5f * (pMin.y + pMax.y) < 0.f) {
                    rY.invert();
                    rZ.invert(); // 180 deg around X preserves det = +1
                    alignRot._11 = rX.x; alignRot._12 = rY.x; alignRot._13 = rZ.x;
                    alignRot._21 = rX.y; alignRot._22 = rY.y; alignRot._23 = rZ.y;
                    alignRot._31 = rX.z; alignRot._32 = rY.z; alignRot._33 = rZ.z;
                    alignRot.transform_dir(pMin, dMin);
                    alignRot.transform_dir(pMax, dMax);
                }
                scrMinX = std::min(pMin.x, pMax.x);
                scrMaxX = std::max(pMin.x, pMax.x);
                scrMinZ = std::min(pMin.z, pMax.z);
                scrMaxZ = std::max(pMin.z, pMax.z);
                scrTopY = std::max(pMin.y, pMax.y);
            } else {
                bodySubModels.push_back(sub);
            }
        }
        if (bodySubModels.empty()) hasSplitScreenSubModel = false;

        Msg("* CoPVR: 3D PDA loaded visual=%s subs=%u splitScreen=%d min=(%.3f,%.3f,%.3f) max=(%.3f,%.3f,%.3f) ext=(%.3f,%.3f,%.3f) axes=(L=%d,T=%d,M=%d)",
            visName, unsigned(subCount), int(hasSplitScreenSubModel),
            box.vMin.x, box.vMin.y, box.vMin.z, box.vMax.x, box.vMax.y, box.vMax.z,
            extent.x, extent.y, extent.z, longAxis, thinAxis, medAxis);
    }

    float modelScale() const {
        const auto& cfg = pdaRigSettings();
        return cfg.width / std::max(0.03f, longExt);
    }

    float caseWidth() const { return longExt * modelScale(); }
    float caseHeight() const { return medExt * modelScale(); }
    float caseHalfThickness() const { return 0.5f * thinExt * modelScale(); }

    // Returns exact face-local screen rectangle [x0..x1, z0..z1] and surface Y inside the 3D PDA bezel
    void getScreenRectLocal(float& x0, float& x1, float& z0, float& z1, float& surfY) const {
        const float s = modelScale();
        if (hasExactScreenRect) {
            // Inset the live image only. The opaque backing must fill the entire cutout.
            const float padX = (scrMaxX - scrMinX) * s * 0.015f;
            const float padZ = (scrMaxZ - scrMinZ) * s * 0.015f;
            x0 = scrMinX * s + padX;
            x1 = scrMaxX * s - padX;
            z0 = scrMinZ * s + padZ;
            z1 = scrMaxZ * s - padZ;
            surfY = scrTopY * s + 0.0014f;
        } else {
            // Snug fallback inside dev_pda.ogf silver bezel (left D-pad border slightly wider than right border)
            const float cw = caseWidth();
            const float ch = caseHeight();
            const float sw = cw * 0.72f;
            const float sh = ch * 0.70f;
            const float cx = cw * 0.035f; // shift slightly right away from the left D-pad bezel
            x0 = cx - sw * 0.5f;
            x1 = cx + sw * 0.5f;
            z0 = -sh * 0.5f;
            z1 =  sh * 0.5f;
            surfY = caseHalfThickness() + 0.0014f;
        }
    }

    void renderModel(const Fmatrix& camera, const CopVrControls* controls, u32 context, IRenderable* root) {
        const auto& cfg = pdaRigSettings();
        if (!cfg.visible || !controls) return;
        ensureLoaded();

        // The two HUD draws, motion pass and late screen share one world pose.
        if (!cachedValid || cachedFrame != Device.dwFrame) {
            if (!computeForearmPdaFace(camera, *controls, caseHalfThickness(), cachedFace)) return;
            cachedFrame = Device.dwFrame;
            cachedValid = true;
        }
        const Fmatrix& face = cachedFace;

        if (!visual) return;

        const float s = modelScale();
        Fmatrix local;
        local = alignRot;
        local.i.mul(s);
        local.j.mul(s);
        local.k.mul(s);
        Fvector centerShift;
        local.transform_dir(centerShift, boxCenter);
        local.c.invert(centerShift);

        Fmatrix world;
        world.mul_43(face, local);
        if (auto k = visual->dcast_PKinematics()) k->CalculateBones(TRUE);
        trackEquipmentMotion(visual, world);
        if (hasSplitScreenSubModel) {
            // Render ONLY the metallic PDA housing sub-meshes (skips the flat selflight screen that caused white bloom!)
            for (auto* sub : bodySubModels) {
                GEnv.Render->add_Visual(context, root, sub, world);
            }
        } else {
            GEnv.Render->add_Visual(context, root, visual, world);
        }
    }
};

inline VrForearmPdaVisual& forearmPdaVisual() { static VrForearmPdaVisual value; return value; }

// Late UI has no SkeletonX draw. Feed the exact same triangle vertices to
// the motion pass, which also supplies depth where the case mesh is open.
template<unsigned quads>
struct PdaLateMesh {
#if defined(XR_PLATFORM_ANDROID)
    float xyz[quads * 6 * 3];
    unsigned cursor = 0;
#endif
    void quad(const Fvector& a, const Fvector& b, const Fvector& c, const Fvector& d, u32 col) {
        auto point = [&](const Fvector& p) {
            GEnv.UIRender->PushPoint(p.x, p.y, p.z, col, 0, 0);
#if defined(XR_PLATFORM_ANDROID)
            xyz[cursor++] = p.x;
            xyz[cursor++] = p.y;
            xyz[cursor++] = p.z;
#endif
        };
        point(a); point(b); point(c);
        point(a); point(c); point(d);
    }

    void submit(unsigned slot) const {
#if defined(XR_PLATFORM_ANDROID)
        copvr_temporal_strap(Device.dwFrame, slot, xyz, cursor / 3);
#endif
    }
};

// Dual 3D thick tactical webbing straps beneath/clamping the 3D PDA:
// Uses the exact .ogf conformal forearm hull when Full-Body IK is active (zero stretching on Exoskeleton, zero clipping on any suit!),
// with smooth elliptical fallback when 3D full body is disabled.
inline void renderPdaStrap(const Fmatrix& face, float caseW, float halfThick) {
    const auto& fb = fullBodyWristSync();
    const int side = copvr::dominantHand();
    if (fb.valid[side] && fb.hasSleeveHull[side] && fb.frame[side] == Device.dwFrame) {
        const auto& cfg = pdaRigSettings();
        const float L = _max(0.14f, fb.sleeveLen[side]);
        const float tCenter = _max(0.35f, _min(0.84f, 1.f + cfg.offset.x / L));
        const float pdaAng = fb.isExoSuit ? (side ? 0.84f : -0.84f) : 0.f;
        const float halfSpan = (caseW * 0.34f) / L;
        const float tWrist = _max(0.18f, _min(0.94f, tCenter + halfSpan));
        const float tElbow = _max(0.18f, _min(0.94f, tCenter - halfSpan));
        const StrapBackplate backplate{&face, halfThick};
        renderConformalForearmStrap(side, tWrist, 0.020f, pdaBandThickness, pdaAng + PI, StrapSlot::PdaWrist, backplate);
        renderConformalForearmStrap(side, tElbow, 0.020f, pdaBandThickness, pdaAng + PI, StrapSlot::PdaElbow, backplate);
        return;
    }

    static ui_shader strapShader;
    if (!strapShader->inited()) strapShader->create("copvr_watch", "$null");

    Fvector sunDir; sunDir.set(0.35f, 0.85f, 0.38f);
    Fvector envAmb; envAmb.set(0.38f, 0.40f, 0.38f);
    Fvector envSun; envSun.set(0.72f, 0.70f, 0.64f);
    if (g_pGamePersistent) {
        const auto& env = g_pGamePersistent->Environment().CurrentEnv;
        sunDir.set(env.sun_dir.x, -env.sun_dir.y, env.sun_dir.z);
        sunDir.normalize_safe();
        envAmb.set(
            std::clamp(env.ambient.x * 0.88f + 0.24f, 0.24f, 0.74f),
            std::clamp(env.ambient.y * 0.88f + 0.24f, 0.24f, 0.74f),
            std::clamp(env.ambient.z * 0.88f + 0.24f, 0.24f, 0.74f));
        envSun.set(
            std::clamp(env.sun_color.x * 0.65f + 0.28f, 0.28f, 0.96f),
            std::clamp(env.sun_color.y * 0.65f + 0.26f, 0.26f, 0.92f),
            std::clamp(env.sun_color.z * 0.65f + 0.24f, 0.24f, 0.88f));
    }

    struct BandSpec {
        float x;       // +X is toward elbow, -X is toward wrist
        float centerY; // Sleeve cylinder center along -mountNormal
        float radY;    // Radius along mountNormal
        float radZ;    // Radius across forearm
    };
    const BandSpec bands[2] = {
        { -caseW * 0.30f, -0.048f, 0.043f, 0.044f }, // Wrist-side strap (snug around cuff, zero floating hoop!)
        {  caseW * 0.30f, -0.050f, 0.049f, 0.051f }, // Elbow-side strap (snug around thicker mid-forearm sleeve!)
    };
    const float bandHalfW = 0.010f;
    const float strapThick = 0.0036f; // 3.6mm physical 3D webbing thickness
    const float topClampY = -halfThick - pdaBackGap;
    constexpr int kSegs = 22;

    auto shadeCol = [&](const Fvector& ln, float tint) -> u32 {
        Fvector wn;
        face.transform_dir(wn, ln);
        wn.normalize_safe();
        const float ndl = std::max(0.f, wn.dotproduct(sunDir));
        const float hemi = 0.58f + 0.42f * wn.y;
        const float lr = envAmb.x * hemi + envSun.x * ndl * 0.55f;
        const float lg = envAmb.y * hemi + envSun.y * ndl * 0.55f;
        const float lb = envAmb.z * hemi + envSun.z * ndl * 0.55f;
        return color_rgba(
            u32(std::clamp(58.f * tint * lr, 14.f, 128.f)),
            u32(std::clamp(62.f * tint * lg, 16.f, 134.f)),
            u32(std::clamp(52.f * tint * lb, 13.f, 118.f)),
            255);
    };

    GEnv.UIRender->CacheSetXformWorld(Fidentity);
    GEnv.UIRender->SetShader(*strapShader);
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);
    // 2 bands * kSegs * 3 quads (outer face + left edge + right edge) * 6 verts
    GEnv.UIRender->StartPrimitive(2 * kSegs * 3 * 6, IUIRender::ptTriList, IUIRender::pttLIT);

    for (int band = 0; band < 2; ++band) {
        const auto& b = bands[band];
        PdaLateMesh<kSegs * 3> mesh;
        for (int s = 0; s < kSegs; ++s) {
            const float a0 = (PI_MUL_2 * s) / kSegs;
            const float a1 = (PI_MUL_2 * (s + 1)) / kSegs;
            const float am = 0.5f * (a0 + a1);
            const float c0 = cosf(a0), s0 = sinf(a0);
            const float c1 = cosf(a1), s1 = sinf(a1);

            const float oy0 = std::min(b.centerY + c0 * (b.radY + strapThick), topClampY);
            const float oz0 = s0 * (b.radZ + strapThick);
            const float oy1 = std::min(b.centerY + c1 * (b.radY + strapThick), topClampY);
            const float oz1 = s1 * (b.radZ + strapThick);

            const float iy0 = oy0 - c0 * strapThick;
            const float iz0 = s0 * b.radZ;
            const float iy1 = oy1 - c1 * strapThick;
            const float iz1 = s1 * b.radZ;

            Fvector nOut, nLeft, nRight;
            nOut.set(0.f, cosf(am), sinf(am));
            nLeft.set(-1.f, 0.f, 0.f);
            nRight.set(1.f, 0.f, 0.f);
            const u32 colOut = shadeCol(nOut, 1.0f);
            const u32 colSideL = shadeCol(nLeft, 0.80f);
            const u32 colSideR = shadeCol(nRight, 0.80f);

            Fvector oL0, oR0, oR1, oL1, iL0, iR0, iR1, iL1;
            Fvector loL0, loR0, loR1, loL1, liL0, liR0, liR1, liL1;
            loL0.set(b.x - bandHalfW, oy0, oz0);
            loR0.set(b.x + bandHalfW, oy0, oz0);
            loR1.set(b.x + bandHalfW, oy1, oz1);
            loL1.set(b.x - bandHalfW, oy1, oz1);
            liL0.set(b.x - bandHalfW, iy0, iz0);
            liR0.set(b.x + bandHalfW, iy0, iz0);
            liR1.set(b.x + bandHalfW, iy1, iz1);
            liL1.set(b.x - bandHalfW, iy1, iz1);

            face.transform_tiny(oL0, loL0); face.transform_tiny(oR0, loR0);
            face.transform_tiny(oR1, loR1); face.transform_tiny(oL1, loL1);
            face.transform_tiny(iL0, liL0); face.transform_tiny(iR0, liR0);
            face.transform_tiny(iR1, liR1); face.transform_tiny(iL1, liL1);

            mesh.quad(oL0, oR0, oR1, oL1, colOut);
            mesh.quad(iL0, oL0, oL1, iL1, colSideL);
            mesh.quad(oR0, iR0, iR1, oR1, colSideR);
        }
        mesh.submit(static_cast<unsigned>(band ? StrapSlot::PdaElbow : StrapSlot::PdaWrist));
    }
    GEnv.UIRender->FlushPrimitive();
}

// Solid dark glass backing directly inside the 3D PDA screen cutout so live UI never looks transparent
inline void renderPdaGlassBackdrop(const Fmatrix& face, float x0, float x1, float z0, float z1, float screenY, float lit) {
    static ui_shader bgShader;
    if (!bgShader->inited()) bgShader->create("copvr_watch_ui", "$null");

    const u32 bgCol = color_rgba(
        u32(10.f + 5.f * lit),
        u32(14.f + 8.f * lit),
        u32(13.f + 6.f * lit),
        255);

    Fvector pBL, pBR, pTR, pTL, lBL, lBR, lTR, lTL;
    lBL.set(x0, screenY, z0);
    lBR.set(x1, screenY, z0);
    lTR.set(x1, screenY, z1);
    lTL.set(x0, screenY, z1);
    face.transform_tiny(pBL, lBL);
    face.transform_tiny(pBR, lBR);
    face.transform_tiny(pTR, lTR);
    face.transform_tiny(pTL, lTL);

    GEnv.UIRender->CacheSetXformWorld(Fidentity);
    GEnv.UIRender->SetShader(*bgShader);
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);
    GEnv.UIRender->StartPrimitive(6, IUIRender::ptTriList, IUIRender::pttLIT);
    PdaLateMesh<1> glass;
    glass.quad(pBL, pBR, pTR, pTL, bgCol);
    GEnv.UIRender->FlushPrimitive();
    constexpr unsigned glassSlot = 8; // follows the seven StrapSlot values
    glass.submit(glassSlot);
}

// Always-on right-forearm Stalker PDA screen + seamless interactive OpenXR upgrade
inline void renderForearmPdaScreen(CActor& actor, const Fmatrix& camera) {
    const int pdaSide = copvr::dominantHand(), touchSide = 1 - pdaSide;
    static bool wasInteractive = false;
    auto clearAllPdaLayers = []() {
#if defined(XR_PLATFORM_ANDROID)
        copvr_set_pda_panel(0, nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, 1, 1);
        copvr_set_pda_passive_quad(0, nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, 1, 1, nullptr);
#endif
    };

    if (!actor.g_Alive() || actor.IsTalking() || !CurrentGameUI() || MainMenu()->IsActive()) {
        wasInteractive = true;
        clearAllPdaLayers();
        return;
    }

    const auto& cfg = pdaRigSettings();
    if (!cfg.visible) {
        clearAllPdaLayers();
        return;
    }

    auto& pda = CurrentGameUI()->GetPdaMenu();
    auto* top = CurrentGameUI()->TopInputReceiver();
    const bool pdaInteractive = (top == &pda);
    const bool otherDialogOpen = (top != nullptr && !pdaInteractive);

    if (otherDialogOpen) {
        wasInteractive = true;
        clearAllPdaLayers();
        return;
    }

    // Use controls (and keep right forearm tracked even while interactive PDA overlay is active!)
    CopVrControls controls{};
    bool hasControls = sample(controls);
    if (!hasControls && pdaInteractive) {
#if defined(XR_PLATFORM_ANDROID)
        controls.abi = COPVR_CONTROLS_ABI;
        hasControls = (copvr_get_ui_controls(&controls) > 0);
#endif
    }

    auto& vis = forearmPdaVisual();
    vis.ensureLoaded();

    Fmatrix face;
    bool haveFace = false;
    // In passive mode require same-frame model render (never draw a freestanding black glass backdrop without the 3D PDA body!)
    if (vis.cachedValid && vis.cachedFrame == Device.dwFrame) {
        face = vis.cachedFace;
        haveFace = true;
    } else if (pdaInteractive && hasControls && computeForearmPdaFace(camera, controls, vis.caseHalfThickness(), face)) {
        vis.cachedFace = face;
        vis.cachedFrame = Device.dwFrame;
        vis.cachedValid = true;
        haveFace = true;
    }
    if (!haveFace) {
        clearAllPdaLayers();
        return;
    }

    const float caseW = vis.caseWidth();
    const float caseH = vis.caseHeight();
    const float halfT = vis.caseHalfThickness();
    float scrX0 = 0.f, scrX1 = 0.f, scrZ0 = 0.f, scrZ1 = 0.f, screenY = halfT + 0.0014f;
    vis.getScreenRectLocal(scrX0, scrX1, scrZ0, scrZ1, screenY);
    const float scrCenterX = 0.5f * (scrX0 + scrX1);
    const float scrCenterZ = 0.5f * (scrZ0 + scrZ1);

    Fvector headEyePos = Device.vCameraPosition;
    Fvector headLookDir = Device.vCameraDirection;
    CopVrHead hs{};
    if (postureHead(hs)) {
        headEyePos.set(hs.position[0], hs.position[1], hs.position[2]);
        camera.transform_tiny(headEyePos);
        headLookDir.set(hs.direction[0], hs.direction[1], hs.direction[2]);
        camera.transform_dir(headLookDir);
    }
    headLookDir.normalize_safe();

    Fvector viewer;
    viewer.sub(headEyePos, face.c);
    viewer.normalize_safe();
    const float lookDot = face.j.dotproduct(viewer);
    const float gazeDot = -headLookDir.dotproduct(viewer); // +1 when looking straight at PDA
    const float lit = std::clamp((lookDot - 0.08f) / 0.45f, 0.f, 1.f);

    renderPdaStrap(face, caseW, halfT);
    if (lookDot > 0.02f) {
        // dev_pda.ogf has a tapered opening. The omitted selflight polygon
        // lies 1.4 mm deeper than this plane. Extend beneath the bevel and
        // let the scene Z test clip the glass against the case and fingers.
        if (vis.hasSplitScreenSubModel) {
            const float s = vis.modelScale();
            constexpr float overlap = 0.0014f;
            renderPdaGlassBackdrop(face, vis.scrMinX*s - overlap, vis.scrMaxX*s + overlap,
                vis.scrMinZ*s - overlap, vis.scrMaxZ*s + overlap, screenY, lit);
        } else {
            renderPdaGlassBackdrop(face, scrX0, scrX1, scrZ0, scrZ1, screenY, lit);
        }
    }

#if defined(XR_PLATFORM_ANDROID)
    if (pdaInteractive) {
        wasInteractive = true;
        // Interactive Mode: anchor the crisp native OpenXR UI overlay directly onto the right forearm PDA!
        static u32 lastExportFrame = u32(-1);
        if (lastExportFrame != Device.dwFrame) {
            lastExportFrame = Device.dwFrame;
            copvr_set_pda_passive_quad(0, nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, 1, 1, nullptr);

            float u0 = 0.083f, vTop = 0.f, u1 = 0.917f, vBot = 1.f;
            pda.GetVrScreenCrop(u0, vTop, u1, vBot, true);

            // Compute physical aspect ratio matching the cropped UI sub-rectangle
            const float cropAspect = ((u1 - u0) * (1280.f / 768.f)) / std::max(0.05f, (vBot - vTop));
            const float quadW = cfg.interactiveWidth;
            const float quadH = quadW / std::clamp(cropAspect, 0.8f, 2.2f);

            // Sit snugly 4mm proud of the 3D PDA glass centered on its exact screen cutout
            Fvector worldCenter;
            Fvector localCenter;
            localCenter.set(scrCenterX, screenY + 0.004f, scrCenterZ);
            face.transform_tiny(worldCenter, localCenter);

            Fmatrix invCam;
            invCam.invert(camera);
            Fvector pTr, rTr, uTr, nTr;
            invCam.transform_tiny(pTr, worldCenter);
            invCam.transform_dir(rTr, face.i);
            invCam.transform_dir(uTr, face.k);
            invCam.transform_dir(nTr, face.j);

            const float posArr[3] = {pTr.x, pTr.y, pTr.z};
            const float rArr[3]   = {rTr.x, rTr.y, rTr.z};
            const float uArr[3]   = {uTr.x, uTr.y, uTr.z};
            const float nArr[3]   = {nTr.x, nTr.y, nTr.z};

            copvr_set_pda_panel(1, posArr, rArr, uArr, nArr, quadW, quadH, u0, vTop, u1, vBot);
        }
        return;
    }

    // Passive Always-On Live Mode: Hybrid 4K-Crisp OpenXR TimeWarp Quad Layer + Per-Pixel Z-Buffered Fallback!
    // Exact same architecture as our Casio watch: crystal-clear panel-resolution sharpness when unobstructed,
    // instant seamless switch to depth-tested 3D GL quad whenever left hand/weapon/world passes in front!
    static u32 lastClearFrame = u32(-1);
    if (lastClearFrame != Device.dwFrame) {
        lastClearFrame = Device.dwFrame;
        copvr_set_pda_panel(0, nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, 1, 1);
    }

    static u32 lastCaptureFrame = u32(-1);
    static bool hasCapturedLive = false;
    static bool quadNeedsCopy = true;
    static u32 lastDecisionFrame = u32(-1);
    static bool useTimeWarpPda = false;

    float u0 = 0.104f, vTop = 0.043f, u1 = 0.896f, vBot = 0.932f;
    pda.GetVrScreenCrop(u0, vTop, u1, vBot, false);

    // Refresh the live PDA screen texture ($user$copvr_wrist1) on eye 0 at ~20-24 Hz whenever looking at forearm
    if (copvr_current_eye() == 0 && lookDot > 0.04f) {
        const bool needRefresh = !hasCapturedLive || wasInteractive ||
            lastCaptureFrame == u32(-1) || (Device.dwFrame - lastCaptureFrame) >= 3;
        if (needRefresh && copvr_wrist_begin(1)) {
            pda.UpdateAndDrawPassiveVr(true);
            UI().RenderFont();
            copvr_wrist_end();
            GEnv.UIRender->SetScissor(nullptr);
            GEnv.Render->SetCacheXform(Device.mView, Device.mProject);
            lastCaptureFrame = Device.dwFrame;
            hasCapturedLive = true;
            quadNeedsCopy = true;
            wasInteractive = false;
        }
    }

    auto isPdaOccludedByLeftHandOrScene = [&](const Fvector& eyePos, const Fvector& pdaPos) -> bool {
        Fvector seg;
        seg.sub(pdaPos, eyePos);
        const float dist = seg.magnitude();
        if (dist < 0.12f) return true;
        const float invLenSq = 1.f / (dist * dist);

        auto hitsSegment = [&](const Fvector& pt, float radius) -> bool {
            Fvector ap; ap.sub(pt, eyePos);
            const float t = ap.dotproduct(seg) * invLenSq;
            if (t < 0.05f || t > 1.08f) return false;
            Fvector closest; closest.mad(eyePos, seg, std::clamp(t, 0.f, 1.f));
            return closest.distance_to_sqr(pt) < (radius * radius);
        };

        // Check left hand (palm, fingertips, wrist, forearm) so reaching over to touch the PDA uses Z-buffer!
        if (hasControls) {
            Fmatrix lAim; Fvector lGrip;
            if (hand(controls, touchSide, camera, lAim, lGrip)) {
                const Fvector lPalm = trackedPalm(lAim, lGrip, touchSide);
                Fvector lTips; lTips.mad(lPalm, lAim.k, 0.085f);
                Fvector lWrist = lPalm; lWrist.mad(lAim.k, -0.065f);
                if (hitsSegment(lPalm, 0.125f) || hitsSegment(lTips, 0.115f) || hitsSegment(lWrist, 0.100f))
                    return true;
            }
            // Check right-hand held weapon/item occlusion so gun/knife passes cleanly IN FRONT of PDA screen!
            Fmatrix rAim; Fvector rGrip;
            if (actor.inventory().ActiveItem() && hand(controls, primaryHand(), camera, rAim, rGrip)) {
                const Fvector rPalm = trackedPalm(rAim, rGrip, primaryHand());
                for (float d : {0.10f, 0.22f, 0.34f}) {
                    Fvector wPt; wPt.mad(rPalm, rAim.k, d);
                    if (hitsSegment(wPt, 0.105f)) return true;
                }
            }
        }
        // Check right upper arm / elbow / mid-forearm self-occlusion
        const auto& fbR = fullBodyWristSync();
        if (fbR.valid[pdaSide] && (Device.dwFrame - fbR.frame[pdaSide]) <= 1) {
            auto hitsFrontSegment = [&](const Fvector& pt, float radius) -> bool {
                Fvector ap; ap.sub(pt, eyePos);
                const float t = ap.dotproduct(seg) * invLenSq;
                if (t < 0.05f || t > 0.86f) return false;
                Fvector closest; closest.mad(eyePos, seg, t);
                return closest.distance_to_sqr(pt) < (radius * radius);
            };
            Fvector rBicepMid; rBicepMid.lerp(fbR.shoulderWorld[pdaSide], fbR.elbowWorld[pdaSide], 0.5f);
            Fvector rForeMid;  rForeMid.lerp(fbR.elbowWorld[pdaSide], fbR.wristWorld[pdaSide], 0.5f);
            if (hitsFrontSegment(fbR.shoulderWorld[pdaSide], 0.11f) ||
                hitsFrontSegment(rBicepMid, 0.105f) ||
                hitsFrontSegment(fbR.elbowWorld[pdaSide], 0.10f) ||
                hitsFrontSegment(rForeMid, 0.085f)) {
                return true;
            }
        }
        // Variant 4A: Check tactical pouches, knife hilt, chest armor, and Exo hydraulic bar between eyes & PDA screen!
        if (isPointOccludedByBodyRig(eyePos, pdaPos, camera, pdaSide)) {
            return true;
        }

        // Check static/dynamic world geometry between eyes and PDA
        Fvector dir = seg; dir.mul(1.f / dist);
        collide::rq_result rq{};
        if (g_pGameLevel && dist > 0.08f &&
            Level().ObjectSpace.RayPick(eyePos, dir, dist - 0.04f, collide::rqtBoth, rq, &actor)) {
            return true;
        }
        return false;
    };

    if (lastDecisionFrame != Device.dwFrame) {
        lastDecisionFrame = Device.dwFrame;
        useTimeWarpPda = false;

        // Require BOTH screen facing viewer (`lookDot > 0.18`) AND PDA inside viewer's gaze cone (`gazeDot > 0.45`)
        // so the depth-less OpenXR quad NEVER floats in the periphery/sky when looking away at the left hand!
        if (hasCapturedLive && lookDot > 0.18f && gazeDot > 0.45f) {
            Fvector worldCenter, localCenter;
            localCenter.set(scrCenterX, screenY + 0.0008f, scrCenterZ);
            face.transform_tiny(worldCenter, localCenter);

            if (!isPdaOccludedByLeftHandOrScene(headEyePos, worldCenter)) {
                Fmatrix invCam;
                invCam.invert(camera);
                Fvector pTr, rTr, uTr, nTr;
                invCam.transform_tiny(pTr, worldCenter);
                invCam.transform_dir(rTr, face.i);
                invCam.transform_dir(uTr, face.k);
                invCam.transform_dir(nTr, face.j);

                const float quadW = (scrX1 - scrX0);
                const float quadH = (scrZ1 - scrZ0);
                const float posArr[3] = {pTr.x, pTr.y, pTr.z};
                const float rArr[3]   = {rTr.x, rTr.y, rTr.z};
                const float uArr[3]   = {uTr.x, uTr.y, uTr.z};
                const float nArr[3]   = {nTr.x, nTr.y, nTr.z};

                void* srcTex = quadNeedsCopy ? copvr_get_wrist_texture(1) : nullptr;
                if ((!quadNeedsCopy || srcTex) &&
                    copvr_set_pda_passive_quad(1, posArr, rArr, uArr, nArr, quadW, quadH, u0, vTop, u1, vBot, srcTex) > 0) {
                    quadNeedsCopy = false;
                    useTimeWarpPda = true;
                } else {
                    // The shared overlay swapchain may have been used by a menu.
                    // Keep the 3D surface and retry with pixels on the next eye pair.
                    quadNeedsCopy = true;
                }
            } else {
                copvr_set_pda_passive_quad(0, nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, 1, 1, nullptr);
            }
        } else {
            copvr_set_pda_passive_quad(0, nullptr, nullptr, nullptr, nullptr, 0, 0, 0, 0, 1, 1, nullptr);
        }
    }

    // Draw the Z-buffer depth-tested 3D GL quad whenever occluded or at grazing angles
    if (hasCapturedLive && lookDot > 0.02f && !useTimeWarpPda) {
        static ui_shader pdaScreenShader;
        if (!pdaScreenShader->inited()) pdaScreenShader->create("copvr_wrist", "$user$copvr_wrist1");

        // OpenGL FBO Y=0 is bottom (UI bottom -> v = 1 - vBot; UI top -> v = 1 - vTop)
        const float vGL_Bot = 1.f - vBot;
        const float vGL_Top = 1.f - vTop;

        // Neither UI material writes depth. Both can share one physical plane.
        const float sy = screenY;

        Fvector pBL, pBR, pTR, pTL, lBL, lBR, lTR, lTL;
        lBL.set(scrX0, sy, scrZ0);
        lBR.set(scrX1, sy, scrZ0);
        lTR.set(scrX1, sy, scrZ1);
        lTL.set(scrX0, sy, scrZ1);
        face.transform_tiny(pBL, lBL);
        face.transform_tiny(pBR, lBR);
        face.transform_tiny(pTR, lTR);
        face.transform_tiny(pTL, lTL);

        const u32 col = color_rgba(255, 255, 255, 255);
        GEnv.UIRender->CacheSetXformWorld(Fidentity);
        GEnv.UIRender->SetShader(*pdaScreenShader);
        GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);
        GEnv.UIRender->StartPrimitive(6, IUIRender::ptTriList, IUIRender::pttLIT);
        GEnv.UIRender->PushPoint(pBL.x, pBL.y, pBL.z, col, u0, vGL_Bot);
        GEnv.UIRender->PushPoint(pBR.x, pBR.y, pBR.z, col, u1, vGL_Bot);
        GEnv.UIRender->PushPoint(pTR.x, pTR.y, pTR.z, col, u1, vGL_Top);
        GEnv.UIRender->PushPoint(pBL.x, pBL.y, pBL.z, col, u0, vGL_Bot);
        GEnv.UIRender->PushPoint(pTR.x, pTR.y, pTR.z, col, u1, vGL_Top);
        GEnv.UIRender->PushPoint(pTL.x, pTL.y, pTL.z, col, u0, vGL_Top);
        GEnv.UIRender->FlushPrimitive();
    }

    // Deliberate close-range finger poke activation (< 5cm from PDA glass) so shooting/using items NEVER
    // accidentally pops interactive PDA open (Button A also toggles interactive mode anytime!).
    static u32 lastTouchFrame = u32(-1);
    static bool prevTouchTrig[2]{};
    if (lastTouchFrame != Device.dwFrame && hasControls) {
        lastTouchFrame = Device.dwFrame;
        const auto& lh = controls.hands[touchSide];
        const bool trigNow = lh.valid && lh.trigger > 0.72f;
        const bool trigRise = trigNow && !prevTouchTrig[touchSide];
        prevTouchTrig[touchSide] = trigNow;

        if (trigRise && lookDot > 0.35f && lh.squeeze < 0.30f) {
            Fmatrix lAim; Fvector lGrip;
            if (hand(controls, touchSide, camera, lAim, lGrip)) {
                Fvector screenCenter;
                Fvector lc; lc.set(0.f, screenY, 0.f);
                face.transform_tiny(screenCenter, lc);

                Fvector tip; tip.mad(lAim.c, lAim.k, 0.050f);
                Fvector rel; rel.sub(tip, screenCenter);
                const float ly = rel.dotproduct(face.j);
                const float lx = rel.dotproduct(face.i);
                const float lz = rel.dotproduct(face.k);
                if (ly > -0.025f && ly < 0.055f && fabsf(lx) <= caseW * 0.55f && fabsf(lz) <= caseH * 0.58f) {
                    wasInteractive = true;
                    CurrentGameUI()->ShowPdaMenu();
                    pulse(touchSide, 0.25f, 18);
                }
            }
        }
    }
#endif
}

} // namespace copvr_game
