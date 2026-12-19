#pragma once
#include "casio_oled_512.hpp"
#if defined(XR_PLATFORM_ANDROID)
#include "vr_profile.hpp"
#include "perf_ab_experiment.hpp"
#include <memory>
#endif
#include "casio_watch_mesh.hpp"
#include "game_vr_conformal_straps.hpp"
#include "game_vr_fullbody_ik.hpp"
#include "game_vr_pda_render.hpp"
#include "game_vr_zone_render.hpp"
#include "hud_materials.hpp"
#include "vr_bridge_api.h"
#include "xrEngine/Environment.h"
#include "xrEngine/IGame_Persistent.h"
#include "xrGame/Actor.h"
#include "xrGame/ActorCondition.h"
#include "xrGame/Weapon.h"
#include "xrGame/WeaponMagazined.h"
#include "xrGame/date_time.h"
#include <algorithm>
#include <cmath>

namespace copvr_game {

struct WatchRigSettings {
    Fvector offset{-0.022f, 0.027f, 0.000f}; // X: along forearm (-elbow/+fingers), Y: dorsal height, Z: across wrist
    Fvector rotDeg{0.f, 0.f, 0.f};
    float scale = 1.08f;
    bool visible = true;
};

inline const WatchRigSettings& watchRigSettings() {
    static WatchRigSettings cfg;
    static u32 lastCheck = 0;
    if (lastCheck == 0 || Device.dwTimeGlobal - lastCheck > 4000) {
        lastCheck = Device.dwTimeGlobal ? Device.dwTimeGlobal : 1;
        string_path path;
        FS.update_path(path, "$game_config$", "copvr_rig.ltx");
        if (FS.exist(path)) {
            CInifile ini(path, TRUE, TRUE, FALSE);
            if (ini.section_exist("vr_watch")) {
                if (ini.line_exist("vr_watch", "offset")) cfg.offset = ini.r_fvector3("vr_watch", "offset");
                if (ini.line_exist("vr_watch", "rot")) cfg.rotDeg = ini.r_fvector3("vr_watch", "rot");
                if (ini.line_exist("vr_watch", "scale")) cfg.scale = std::clamp(ini.r_float("vr_watch", "scale"), 0.5f, 1.8f);
                if (ini.line_exist("vr_watch", "visible")) cfg.visible = ini.r_bool("vr_watch", "visible");
            }
        }
    }
    return cfg;
}

inline void renderCasioWatchMesh(const Fmatrix& watchPose, float scale, float lit, bool skipStaticStrap = false) {
    auto& watchShader = copvr::HudMaterials<ui_shader>::watch();

    Fvector sunDir; sunDir.set(0.35f, 0.85f, 0.38f);
    Fvector envAmb; envAmb.set(0.42f, 0.44f, 0.46f);
    Fvector envSun; envSun.set(0.75f, 0.72f, 0.66f);
    if (g_pGamePersistent) {
        const auto& env = g_pGamePersistent->Environment().CurrentEnv;
        sunDir.set(env.sun_dir.x, -env.sun_dir.y, env.sun_dir.z);
        if (sunDir.square_magnitude() < 1e-4f) sunDir.set(0.35f, 0.85f, 0.38f);
        else sunDir.normalize();
        envAmb.set(
            std::clamp(env.ambient.x * 0.9f + 0.28f, 0.28f, 0.78f),
            std::clamp(env.ambient.y * 0.9f + 0.28f, 0.28f, 0.78f),
            std::clamp(env.ambient.z * 0.9f + 0.28f, 0.28f, 0.78f));
        envSun.set(
            std::clamp(env.sun_color.x * 0.7f + 0.32f, 0.32f, 1.05f),
            std::clamp(env.sun_color.y * 0.7f + 0.30f, 0.30f, 1.00f),
            std::clamp(env.sun_color.z * 0.7f + 0.28f, 0.28f, 0.96f));
    }

    Fvector viewDir;
    viewDir.sub(Device.vCameraPosition, watchPose.c);
    viewDir.normalize_safe();
    Fvector halfVec;
    halfVec.add(sunDir, viewDir);
    halfVec.normalize_safe();

    using namespace copvr_watch_mesh;
    static Fvector worldPos[kVertexCount];
    static u32 worldCol[kVertexCount];

    for (u32 i = 0; i < kVertexCount; ++i) {
        const auto& v = kVertices[i];
        float vx = v.x, vy = v.y, vz = v.z;
        // Tighten the curved watch strap ring + underside buckle so it hugs the 5cm Stalker cuff snugly
        // instead of sticking out into mid-air on the palm side of the wrist!
        if ((v.mat == 3 || (v.mat == 1 && vy < -0.015f)) && vy < -0.004f) {
            vy = -0.004f + (vy + 0.004f) * 0.78f;
            vz *= 0.82f;
        }
        Fvector lp; lp.set(vx * scale, vy * scale, vz * scale);
        watchPose.transform_tiny(worldPos[i], lp);

        Fvector ln; ln.set(v.nx * (1.f / 127.f), v.ny * (1.f / 127.f), v.nz * (1.f / 127.f));
        Fvector wn; watchPose.transform_dir(wn, ln);
        wn.normalize_safe();

        const float ndl = std::max(0.f, wn.dotproduct(sunDir));
        const float ndv = std::max(0.f, wn.dotproduct(viewDir));
        const float hemi = 0.55f + 0.45f * wn.y;
        const float specPow = (v.mat == 1) ? 18.f : 6.f;
        const float specStr = (v.mat == 1) ? 0.52f : (v.mat == 0 ? 0.14f : 0.06f);
        const float ndh = std::max(0.f, wn.dotproduct(halfVec));
        const float spec = powf(ndh, specPow) * specStr;
        const float headFill = 0.24f * ndv;

        float lr = envAmb.x * hemi + envSun.x * ndl * 0.72f + headFill;
        float lg = envAmb.y * hemi + envSun.y * ndl * 0.72f + headFill;
        float lb = envAmb.z * hemi + envSun.z * ndl * 0.72f + headFill;

        float r = (v.r / 255.f) * lr + spec;
        float g = (v.g / 255.f) * lg + spec * 0.98f;
        float b = (v.b / 255.f) * lb + spec * 0.94f;

        if (v.mat == 2) {
            const float bounce = (0.04f + 0.12f * lit);
            r += bounce * 1.00f;
            g += bounce * 0.64f;
            b += bounce * 0.18f;
        }

        const u32 ri = u32(std::clamp(r * 255.f, 0.f, 255.f));
        const u32 gi = u32(std::clamp(g * 255.f, 0.f, 255.f));
        const u32 bi = u32(std::clamp(b * 255.f, 0.f, 255.f));
        worldCol[i] = color_rgba(ri, gi, bi, 255);
    }

    GEnv.UIRender->CacheSetXformWorld(Fidentity);
    GEnv.UIRender->SetShader(*watchShader);
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);

    constexpr u32 kMaxBatchIndices = 1200;
    // Slots 1..8 contain the rig straps and PDA glass. Keep the case batches
    // separate, so changing to the conformal band cannot shift their indices.
    constexpr u32 firstCaseSlot = 9;
    static_assert(firstCaseSlot + (kIndexCount - 1) / kMaxBatchIndices < 14);
    auto isStrap = [](u16 id) {
        const auto& v = kVertices[id];
        return v.mat == 3 || (v.mat == 1 && v.y < -0.015f);
    };
    for (u32 offset = 0; offset < kIndexCount; offset += kMaxBatchIndices) {
        const u32 count = std::min(kMaxBatchIndices, kIndexCount - offset);
        auto visible = [&](u32 i) {
            const auto* tri = kIndices + offset + i;
            return !skipStaticStrap || !(isStrap(tri[0]) || isStrap(tri[1]) || isStrap(tri[2]));
        };
        u32 emit = count;
        if (skipStaticStrap) {
            for (u32 i = 0; i < count; i += 3)
                if (!visible(i)) emit -= 3;
        }
        if (!emit) continue;
        GEnv.UIRender->StartPrimitive(emit, IUIRender::ptTriList, IUIRender::pttLIT);
#if defined(XR_PLATFORM_ANDROID)
        float* motion = copvr_temporal_late(Device.dwFrame, firstCaseSlot + offset / kMaxBatchIndices, emit);
#endif
        for (u32 i = 0; i < count; i += 3) {
            if (!visible(i)) continue;
            for (u32 j = 0; j < 3; ++j) {
                const u16 idx = kIndices[offset + i + j];
                const Fvector& p = worldPos[idx];
                GEnv.UIRender->PushPoint(p.x, p.y, p.z, worldCol[idx], 0, 0);
#if defined(XR_PLATFORM_ANDROID)
                if (motion) { *motion++ = p.x; *motion++ = p.y; *motion++ = p.z; }
#endif
            }
        }
        GEnv.UIRender->FlushPrimitive();
    }
}

// Recessed dark glass backdrop in 3D so the bezel cavity always looks solid even at grazing angles
inline void renderWatchGlassBackdrop(const Fmatrix& watchPose, float scale, float lit) {
    auto& uiShader = copvr::HudMaterials<ui_shader>::glass();

    const float hw = copvr_watch_mesh::kScreenHalfW * 1.11f;
    const float hh = copvr_watch_mesh::kScreenHalfH * 1.12f;
    const float cz = copvr_watch_mesh::kScreenCenterZ;
    const float cut = 0.0036f;
    const float y = copvr_watch_mesh::kScreenY;

    const u32 bgCol = color_rgba(
        u32(14.f + 12.f * lit),
        u32(9.f  + 8.f  * lit),
        u32(4.f  + 3.f  * lit),
        255);

    const Fvector pts[8] = {
        Fvector().set(-hw + cut, y, cz + hh),
        Fvector().set( hw - cut, y, cz + hh),
        Fvector().set( hw,       y, cz + hh - cut),
        Fvector().set( hw,       y, cz - hh + cut),
        Fvector().set( hw - cut, y, cz - hh),
        Fvector().set(-hw + cut, y, cz - hh),
        Fvector().set(-hw,       y, cz - hh + cut),
        Fvector().set(-hw,       y, cz + hh - cut),
    };
    Fvector center; center.set(0.f, y, cz);
    center.mul(scale);
    Fvector wCenter; watchPose.transform_tiny(wCenter, center);

    Fvector wPts[8];
    for (int i = 0; i < 8; ++i) {
        Fvector p = pts[i]; p.mul(scale);
        watchPose.transform_tiny(wPts[i], p);
    }

    GEnv.UIRender->CacheSetXformWorld(Fidentity);
    GEnv.UIRender->SetShader(*uiShader);
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);
    GEnv.UIRender->StartPrimitive(8 * 3, IUIRender::ptTriList, IUIRender::pttLIT);
#if defined(XR_PLATFORM_ANDROID)
    float* motion = copvr_temporal_late(Device.dwFrame, 14, 8 * 3);
#endif
    auto emit = [&](const Fvector& p) {
        GEnv.UIRender->PushPoint(p.x, p.y, p.z, bgCol, 0, 0);
#if defined(XR_PLATFORM_ANDROID)
        if (motion) { *motion++ = p.x; *motion++ = p.y; *motion++ = p.z; }
#endif
    };
    for (int i = 0; i < 8; ++i) {
        emit(wCenter);
        emit(wPts[i]);
        emit(wPts[(i + 1) & 7]);
    }
    GEnv.UIRender->FlushPrimitive();
}

inline copvr_watch_oled::WatchState collectWatchState(CActor& actor, float lit) {
    copvr_watch_oled::WatchState st{};
    u32 yr = 0, mo = 0, dy = 0, hr = 12, mn = 0, sc = 0, ms = 0;
    split_time(Level().GetEnvironmentGameTime(), yr, mo, dy, hr, mn, sc, ms);
    st.hour = hr % 24;
    st.minute = mn % 60;
    st.blinkSlow = (fmodf(Device.fTimeGlobal, 1.0f) < 0.55f);
    st.blinkFast = (fmodf(Device.fTimeGlobal, 0.55f) < 0.32f);
    st.hpPct = std::clamp(int(std::lround(std::clamp(actor.GetfHealth(), 0.f, 1.f) * 100.f)), 0, 100);
    st.stamPct = std::clamp(int(std::lround(std::clamp(actor.conditions().GetPower(), 0.f, 1.f) * 100.f)), 0, 100);
    st.radPct = std::clamp(int(std::lround(std::clamp(actor.conditions().GetRadiation(), 0.f, 1.f) * 100.f)), 0, 99);
    st.bleeding = (actor.conditions().BleedingSpeed() > 0.01f);
    st.litStep = std::clamp(int(std::lround(lit * 10.f)), 0, 10);

    auto* activeItem = actor.inventory().ActiveItem();
    auto* weapon = smart_cast<CWeapon*>(activeItem);
    auto* mag = weapon ? weapon->cast_weapon_magazined() : nullptr;
    if (mag) {
        st.hasWeapon = true;
        st.ammoElapsed = std::max(0, mag->GetAmmoElapsed());
        st.ammoReserve = std::max(0, mag->GetSuitableAmmoTotal(false) - st.ammoElapsed);
        st.fireMode = mag->GetCurrentFireMode();
    } else {
        st.hasWeapon = false;
        if (activeItem) {
            const u32 slot = activeItem->BaseSlot();
            if (slot == KNIFE_SLOT) st.toolTag = 1;
            else if (slot == BOLT_SLOT) st.toolTag = 2;
            else if (slot == GRENADE_SLOT) st.toolTag = 3;
            else if (slot == BINOCULAR_SLOT) st.toolTag = 4;
            else if (slot == DETECTOR_SLOT) st.toolTag = 5;
        }
    }
    return st;
}

inline void renderWristGadgets(CActor& actor, const Fmatrix& camera) {
    // Always-on right-forearm Stalker PDA (renders both in passive live mode and interactive mode!)
    renderForearmPdaScreen(actor, camera);

    if (!actor.g_Alive() || actor.IsTalking() || !CurrentGameUI() || CurrentGameUI()->TopInputReceiver() || MainMenu()->IsActive()) return;
    const auto& cfg = watchRigSettings();
    if (!cfg.visible) return;

    CopVrControls controls{};
    if (!sample(controls)) return;

    const int side = copvr::offHand();
    Fmatrix aim; Fvector grip;
    if (!hand(controls, side, camera, aim, grip)) return;

    const auto& socket = palmSockets()[side];
    if (!socket.valid) return;

    Fmatrix wrist;
    wrist.mul_43(aim, socket.wristFromGrip);
    Fvector palm = trackedPalm(aim, grip, side), offset;
    wrist.transform_dir(offset, socket.boneLocal);
    wrist.c.sub(palm, offset);
    if (nativeWrists()[side].valid) wrist = nativeWrists()[side].pose;
    if (side == secondaryHand()) {
        Fmatrix locked;
        if (lockedSupport(locked)) wrist = locked;
    }

    Fmatrix inverseSocket, roll, inverseCalibration, anatomical;
    inverseSocket.invert(socket.wristFromGrip);
    roll.rotateZ(side ? -PI_DIV_2 : PI_DIV_2);
    inverseCalibration.mul_43(inverseSocket, roll);
    anatomical.mul_43(wrist, inverseCalibration);

    // When Full-Body 3D IK is active, strap the Casio watch directly onto the solved 3D left forearm bone + OGF sleeve hull!
    // Keeps dorsal normal (+j) aligned with the back of the wrist (or rotated +48 deg toward thumb on Exoskeleton to clear
    // the dorsal hydraulic bar) while seating the case flush on top of the 360-degree conformal NATO webbing strap (ZERO gap!).
    Fvector watchAnchor = wrist.c;
    float sleeveLift = 0.f;
    bool useConformalWatchStrap = false;
    float watchT = 0.88f;
    float watchHullAng = 0.f;
    const auto& fbSync = fullBodyWristSync();
    if (fbSync.valid[side] && fbSync.frame[side] == Device.dwFrame) {
        Fvector fDir = fbSync.forearmDirWorld[side];
        if (fDir.square_magnitude() > 0.5f) {
            fDir.normalize();
            Fvector dorsal = fbSync.hasDorsal[side] ? fbSync.forearmDorsalWorld[side] : anatomical.j;
            dorsal.mad(fDir, -dorsal.dotproduct(fDir));
            if (dorsal.square_magnitude() > 0.04f) {
                dorsal.normalize();
                Fvector across;
                across.crossproduct(dorsal, fDir);
                across.normalize_safe();
                anatomical.i = across;
                anatomical.j = dorsal;
                anatomical.k = fDir;
                watchAnchor = fbSync.wristWorld[side];
                sleeveLift = 0.002f;
                if (fbSync.hasSleeveHull[side]) {
                    useConformalWatchStrap = true;
                    const float L = _max(0.14f, fbSync.sleeveLen[side]);
                    watchT = _max(0.55f, _min(0.94f, 1.f + cfg.offset.x / L));
                    // On Exoskeleton, shift watch +48 deg toward radial/thumb side (-sleeveAxY on left arm in X-Ray LH)
                    watchHullAng = fbSync.isExoSuit ? (side ? 0.84f : -0.84f) : 0.f;
                    const float ca = cosf(watchHullAng), sa = sinf(watchHullAng);
                    Fvector radLoc;
                    radLoc.set(
                        fbSync.sleeveAxX[side].x * ca + fbSync.sleeveAxY[side].x * sa,
                        fbSync.sleeveAxX[side].y * ca + fbSync.sleeveAxY[side].y * sa,
                        fbSync.sleeveAxX[side].z * ca + fbSync.sleeveAxY[side].z * sa);
                    radLoc.normalize_safe();
                    Fvector wRad, wFDir;
                    fbSync.forearmBoneWorld[side].transform_dir(wRad, radLoc); wRad.normalize_safe();
                    fbSync.forearmBoneWorld[side].transform_dir(wFDir, fbSync.sleeveAxZ[side]); wFDir.normalize_safe();
                    Fvector wAcross; wAcross.crossproduct(wRad, wFDir); wAcross.normalize_safe();
                    anatomical.i = wAcross;
                    anatomical.j = wRad;
                    anatomical.k = wFDir;
                    const float rSleeve = fbSync.sampleSleeveR(side, watchT, watchHullAng);
                    Fvector posLoc; posLoc.set(0.f, 0.f, 0.f);
                    posLoc.mad(fbSync.sleeveAxZ[side], watchT * L);
                    posLoc.mad(radLoc, rSleeve + 0.0046f); // Flush right on top of the 3.4mm conformal NATO strap!
                    fbSync.forearmBoneWorld[side].transform_tiny(watchAnchor, posLoc);
                }
            }
        }
    }

    // Rotate anatomical basis so in `face`:
    //   +face.i (+X) = 3 o'clock (right of watch face)
    //   +face.j (+Y) = dorsal normal (out of back of wrist toward eyes)
    //   +face.k (+Z) = 12 o'clock (top of watch face / thumb side)
    Fmatrix face = anatomical;
    Fmatrix turn, rotated;
    turn.rotateY(side ? PI_DIV_2 : -PI_DIV_2);
    rotated.mul_43(face, turn);
    face = rotated;

    if (useConformalWatchStrap) {
        face.c = watchAnchor;
    } else {
        face.c = watchAnchor;
        face.c.mad(anatomical.k, cfg.offset.x);
        face.c.mad(anatomical.j, cfg.offset.y + sleeveLift);
        face.c.mad(anatomical.i, side ? -cfg.offset.z : cfg.offset.z);
    }

    if (fabsf(cfg.rotDeg.x) > 0.01f || fabsf(cfg.rotDeg.y) > 0.01f || fabsf(cfg.rotDeg.z) > 0.01f) {
        Fmatrix rx, ry, rz, r1, r2, out;
        rx.rotateX(deg2rad(cfg.rotDeg.x));
        ry.rotateY(deg2rad(cfg.rotDeg.y));
        rz.rotateZ(deg2rad(cfg.rotDeg.z));
        r1.mul_43(ry, rx);
        r2.mul_43(r1, rz);
        out.mul_43(face, r2);
        face = out;
    }

    Fvector viewer;
    viewer.sub(Device.vCameraPosition, face.c);
    viewer.normalize_safe();
    const float lookDot = face.j.dotproduct(viewer);
    const float lit = std::clamp((lookDot - 0.18f) / 0.40f, 0.f, 1.f);

    // 1. Always render physical 3D Casio watch case + conformal 360-degree NATO strap (or static fallback) + recessed dark glass
    if (useConformalWatchStrap) {
        renderConformalForearmStrap(side, watchT, 0.022f, 0.0034f, watchHullAng + PI);
    }
    renderCasioWatchMesh(face, cfg.scale, lit, useConformalWatchStrap);
    renderWatchGlassBackdrop(face, cfg.scale, lit);

    // 2. Hybrid Razor-Sharp + Per-Pixel Depth-Aware Casio OLED Display:
    //    - When UNOBSTRUCTED (normal watch glance): submit native 512x512 OpenXR TimeWarp Quad Layer
    //      for crystal-clear panel-resolution sharpness (100% readable digits!).
    //    - When OCCLUDED (right hand/fingers, held weapon, or world obstacle between eyes & watch):
    //      instantly switch to the Z-buffer depth-tested 3D in-world OLED quad so fingers/weapons/walls
    //      pass cleanly IN FRONT of the watch screen per-pixel!
#if defined(XR_PLATFORM_ANDROID)
    auto isWatchOccludedBySceneOrRightHand = [&](const Fvector& eyePos, const Fvector& watchPos) -> bool {
        Fvector seg;
        seg.sub(watchPos, eyePos);
        const float dist = seg.magnitude();
        if (dist < 0.11f) return true;
        const float invLenSq = 1.f / (dist * dist);

        auto hitsSegment = [&](const Fvector& pt, float radius) -> bool {
            Fvector ap; ap.sub(pt, eyePos);
            const float t = ap.dotproduct(seg) * invLenSq;
            if (t < 0.05f || t > 1.06f) return false;
            Fvector closest; closest.mad(eyePos, seg, std::clamp(t, 0.f, 1.f));
            return closest.distance_to_sqr(pt) < (radius * radius);
        };

        const int other = 1 - side;
        // Check opposite hand (palm, wrist, fingertips, forearm) + any item/weapon held in opposite hand (with +3.5cm IPD margin)
        Fmatrix rAim; Fvector rGrip;
        if (hand(controls, other, camera, rAim, rGrip)) {
            const Fvector rPalm = trackedPalm(rAim, rGrip, other);
            Fvector rTips; rTips.mad(rPalm, rAim.k, 0.085f);
            Fvector rWrist = rPalm; rWrist.mad(rAim.k, -0.065f);
            if (trackedWristWorld().valid[other] && (Device.dwFrame - trackedWristWorld().frame[other]) <= 1) {
                rWrist = trackedWristWorld().pose[other].c;
            }
            if (hitsSegment(rPalm, 0.120f) || hitsSegment(rTips, 0.110f) || hitsSegment(rWrist, 0.100f))
                return true;

            const auto& fb = fullBodyWristSync();
            if (fb.valid[other] && (Device.dwFrame - fb.frame[other]) <= 1) {
                Fvector rForeMid; rForeMid.mad(fb.wristWorld[other], fb.forearmDirWorld[other], -0.14f);
                if (hitsSegment(rForeMid, 0.095f)) return true;
            }

            if (actor.inventory().ActiveItem()) {
                for (float d : {-0.14f, 0.16f, 0.28f, 0.42f}) {
                    Fvector wPt; wPt.mad(rPalm, rAim.k, d);
                    if (hitsSegment(wPt, 0.115f)) return true;
                }
            }
        }

        // Check left upper arm / elbow / mid-forearm (when looking straight down the left arm so the sleeve doesn't get drawn behind the quad!)
        const auto& fbL = fullBodyWristSync();
        if (fbL.valid[side] && (Device.dwFrame - fbL.frame[side]) <= 1) {
            auto hitsFrontSegment = [&](const Fvector& pt, float radius) -> bool {
                Fvector ap; ap.sub(pt, eyePos);
                const float t = ap.dotproduct(seg) * invLenSq;
                if (t < 0.05f || t > 0.88f) return false;
                Fvector closest; closest.mad(eyePos, seg, t);
                return closest.distance_to_sqr(pt) < (radius * radius);
            };
            Fvector lBicepMid; lBicepMid.lerp(fbL.shoulderWorld[side], fbL.elbowWorld[side], 0.5f);
            Fvector lForeMid; lForeMid.lerp(fbL.elbowWorld[side], fbL.wristWorld[side], 0.5f);
            if (hitsFrontSegment(fbL.shoulderWorld[side], 0.11f) ||
                hitsFrontSegment(lBicepMid, 0.105f) ||
                hitsFrontSegment(fbL.elbowWorld[side], 0.10f) ||
                hitsFrontSegment(lForeMid, 0.085f)) {
                return true;
            }
        }

        // Variant 4A: Check tactical pouches, knife hilt, chest armor, and Exo hydraulic bar between eyes & Casio watch!
        if (isPointOccludedByBodyRig(eyePos, watchPos, camera, side)) {
            return true;
        }

        // Check static + dynamic world geometry between eyes and watch face
        Fvector dir = seg; dir.mul(1.f / dist);
        collide::rq_result rq{};
        if (g_pGameLevel && dist > 0.06f &&
            Level().ObjectSpace.RayPick(eyePos, dir, dist - 0.035f, collide::rqtBoth, rq, &actor)) {
            return true;
        }
        return false;
    };

    static copvr_watch_oled::Canvas512 canvas;
    static copvr_watch_oled::WatchState prevState;
    static bool hasRendered = false;
    static bool quadNeedsUpload = true;
    static bool texNeedsUpload = true;
    static u32 lastDecisionFrame = u32(-1);
    static bool useTimeWarpQuad = false;

    if (lastDecisionFrame != Device.dwFrame) {
        lastDecisionFrame = Device.dwFrame;
        useTimeWarpQuad = false;
#if defined(XR_PLATFORM_ANDROID)
        static const bool trial = std::strstr(Core.Params, "-copvr_oled_regions") != nullptr;
        static const bool alternate = std::strstr(Core.Params, "-copvr_oled_regions_ab") != nullptr;
        static const bool validate = std::strstr(Core.Params, "-copvr_oled_regions_validate") != nullptr;
        static bool faulted = false;
        static std::unique_ptr<copvr_watch_oled::GlassCache> regions;
        static std::unique_ptr<copvr_watch_oled::Canvas512> reference;
        bool useRegions = trial && !faulted;
        if (alternate) {
            static copvr::PerfABBlocks blocks;
            if (blocks.update(copvr::profileClockMs() / 2.)) {
                char msg[128];
                std::snprintf(msg, sizeof msg, "frame=%u block=%llu control=%u block_ms=16000", Device.dwFrame,
                    static_cast<unsigned long long>(blocks.block()), unsigned(blocks.control()));
                copvr::profileEvent("optimization", "oled_regions_ab_block", msg);
            }
            useRegions = useRegions && !blocks.control();
        }
#endif
        if (lookDot > 0.06f) {
            const auto curState = collectWatchState(actor, lit);
            bool redraw = !hasRendered || !(curState == prevState);
#if defined(XR_PLATFORM_ANDROID)
            // A queued upload can only read this static canvas. Normally
            // DoRender() has already retired the entire previous pair.
            if (redraw) redraw = copvr_watch_begin_write() != 0;
#endif
            if (redraw) {
#if defined(XR_PLATFORM_ANDROID)
                if (trial) {
                    const double begin = copvr::profileClockMs();
                    if (useRegions && !regions)
                        regions = std::make_unique<copvr_watch_oled::GlassCache>();
                    if (!useRegions && regions)
                        regions->invalidate();
                    canvas.render(curState, useRegions ? regions.get() : nullptr);
                    const double elapsed = copvr::profileClockMs() - begin;
                    if (validate && useRegions) {
                        if (!reference)
                            reference = std::make_unique<copvr_watch_oled::Canvas512>();
                        reference->render(curState);
                        constexpr size_t bytes = 4 * copvr_watch_oled::kSize * copvr_watch_oled::kSize;
                        if (std::memcmp(canvas.data(), reference->data(), bytes)) {
                            canvas = *reference;
                            faulted = true;
                            regions->invalidate();
                        }
                    }
                    char msg[160];
                    std::snprintf(msg, sizeof msg, "frame=%u enabled=%u faulted=%u validate=%u update_ms=%.6f",
                        Device.dwFrame, unsigned(useRegions), unsigned(faulted), unsigned(validate), elapsed);
                    copvr::profileEvent("optimization", "oled_regions_update", msg);
                } else
#endif
                    canvas.render(curState);
                prevState = curState;
                hasRendered = true;
                quadNeedsUpload = true;
                texNeedsUpload = true;
            }

            // World-space center of recessed OLED screen inside Casio bezel
            Fvector localCenter;
            localCenter.set(0.f, (copvr_watch_mesh::kScreenY + 0.0005f) * cfg.scale, copvr_watch_mesh::kScreenCenterZ * cfg.scale);
            Fvector worldCenter;
            face.transform_tiny(worldCenter, localCenter);

            // Use center head position for frame-wide stereo-consistent occlusion check
            Fvector headEyePos = Device.vCameraPosition;
            CopVrHead hs{};
            if (postureHead(hs)) {
                headEyePos.set(hs.position[0], hs.position[1], hs.position[2]);
                camera.transform_tiny(headEyePos);
            }

            const bool occluded = (lookDot <= 0.20f) || isWatchOccludedBySceneOrRightHand(headEyePos, worldCenter);
            if (!occluded) {
                Fmatrix invCam;
                invCam.invert(camera);
                Fvector pTr, rTr, uTr, nTr;
                invCam.transform_tiny(pTr, worldCenter);
                invCam.transform_dir(rTr, face.i);
                invCam.transform_dir(uTr, face.k);
                invCam.transform_dir(nTr, face.j);

                const float quadW = 2.f * (copvr_watch_mesh::kScreenHalfW * 1.11f) * cfg.scale;
                const float quadH = 2.f * (copvr_watch_mesh::kScreenHalfH * 1.12f) * cfg.scale;
                const float posArr[3] = {pTr.x, pTr.y, pTr.z};
                const float rArr[3]   = {rTr.x, rTr.y, rTr.z};
                const float uArr[3]   = {uTr.x, uTr.y, uTr.z};
                const float nArr[3]   = {nTr.x, nTr.y, nTr.z};

                useTimeWarpQuad = copvr_set_watch_quad(1, posArr, rArr, uArr, nArr, quadW, quadH,
                    quadNeedsUpload ? canvas.data() : nullptr, copvr_watch_oled::kSize, copvr_watch_oled::kSize) > 0;
                // Submit a real image again after loss of swapchain contents.
                quadNeedsUpload = !useTimeWarpQuad;
            } else {
                copvr_set_watch_quad(0, nullptr, nullptr, nullptr, nullptr, 0.f, 0.f, nullptr, 0, 0);
            }
        } else {
            copvr_set_watch_quad(0, nullptr, nullptr, nullptr, nullptr, 0.f, 0.f, nullptr, 0, 0);
        }
    }

    // Draw per-pixel Z-buffer depth-tested 3D OLED quad whenever occluded (or at grazing angles)
    if (lookDot > 0.06f && !useTimeWarpQuad && hasRendered) {
#if defined(XR_PLATFORM_ANDROID)
        const auto uploadCanvas = copvr_watch_upload_static_rgba;
#else
        const auto uploadCanvas = copvr_watch_upload_rgba;
#endif
        if (uploadCanvas(canvas.data(), copvr_watch_oled::kSize, copvr_watch_oled::kSize, texNeedsUpload ? 1 : 0)) {
            texNeedsUpload = false;
            auto& oledShader = copvr::HudMaterials<ui_shader>::oled();

            const float hw = copvr_watch_mesh::kScreenHalfW * 1.11f;
            const float hh = copvr_watch_mesh::kScreenHalfH * 1.12f;
            const float cz = copvr_watch_mesh::kScreenCenterZ;
            const float y = copvr_watch_mesh::kScreenY + 0.0006f;

            Fvector pBL, pBR, pTR, pTL;
            Fvector lBL, lBR, lTR, lTL;
            lBL.set(-hw * cfg.scale, y * cfg.scale, (cz - hh) * cfg.scale);
            lBR.set( hw * cfg.scale, y * cfg.scale, (cz - hh) * cfg.scale);
            lTR.set( hw * cfg.scale, y * cfg.scale, (cz + hh) * cfg.scale);
            lTL.set(-hw * cfg.scale, y * cfg.scale, (cz + hh) * cfg.scale);
            face.transform_tiny(pBL, lBL);
            face.transform_tiny(pBR, lBR);
            face.transform_tiny(pTR, lTR);
            face.transform_tiny(pTL, lTL);

            const u32 col = color_rgba(255, 255, 255, 255);
            GEnv.UIRender->CacheSetXformWorld(Fidentity);
            GEnv.UIRender->SetShader(*oledShader);
            GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);
            GEnv.UIRender->StartPrimitive(6, IUIRender::ptTriList, IUIRender::pttLIT);
            GEnv.UIRender->PushPoint(pBL.x, pBL.y, pBL.z, col, 0.f, 0.f);
            GEnv.UIRender->PushPoint(pBR.x, pBR.y, pBR.z, col, 1.f, 0.f);
            GEnv.UIRender->PushPoint(pTR.x, pTR.y, pTR.z, col, 1.f, 1.f);
            GEnv.UIRender->PushPoint(pBL.x, pBL.y, pBL.z, col, 0.f, 0.f);
            GEnv.UIRender->PushPoint(pTR.x, pTR.y, pTR.z, col, 1.f, 1.f);
            GEnv.UIRender->PushPoint(pTL.x, pTL.y, pTL.z, col, 0.f, 1.f);
            GEnv.UIRender->FlushPrimitive();
        }
    }
#endif

    GEnv.UIRender->CacheSetCullMode(IUIRender::cmCCW);
}

} // namespace copvr_game
