#pragma once
#include "game_vr_controls.hpp"
#include "temporal_api.hpp"
#include "equipment_layout.hpp"
#include "vr_preferences.hpp"
#include "xrEngine/Environment.h"
#include "xrEngine/IGame_Persistent.h"
#include "Include/xrRender/UIRender.h"
#include "Include/xrRender/UIShader.h"
#include "xrUICore/ui_defs.h"

namespace copvr_game {

// Reusable conformal 3D textured tactical nylon webbing strap renderer (uses copvr_bandage lit-depth shader + copvr\rig_webbing.dds).
// Wraps flush around ANY live GPU bone + exact .ogf convex hull (left wrist Casio NATO strap, right forearm dual PDA straps,
// pelvis tactical waist belt, and left/right thigh holster/binocular straps) with ZERO clipping and ZERO gap!
struct ConformalStrapLight {
    Fvector sunDir{0.35f, 0.85f, 0.38f};
    Fvector envAmb{0.42f, 0.43f, 0.41f};
    Fvector envSun{0.76f, 0.73f, 0.67f};

    void capture() {
        if (!g_pGamePersistent) return;
        const auto& env = g_pGamePersistent->Environment().CurrentEnv;
        sunDir.set(env.sun_dir.x, -env.sun_dir.y, env.sun_dir.z);
        if (sunDir.square_magnitude() < 1e-4f) sunDir.set(0.35f, 0.85f, 0.38f);
        else sunDir.normalize();
        envAmb.set(
            _max(0.34f, _min(0.84f, env.ambient.x * 0.90f + 0.30f)),
            _max(0.34f, _min(0.84f, env.ambient.y * 0.90f + 0.30f)),
            _max(0.34f, _min(0.84f, env.ambient.z * 0.90f + 0.30f)));
        envSun.set(
            _max(0.32f, _min(1.00f, env.sun_color.x * 0.70f + 0.28f)),
            _max(0.32f, _min(1.00f, env.sun_color.y * 0.70f + 0.28f)),
            _max(0.32f, _min(1.00f, env.sun_color.z * 0.70f + 0.28f)));
    }

    u32 shade(const Fvector& worldNormal, float mul, bool isBuckle = false) const {
        const float ndl = _max(0.f, worldNormal.dotproduct(sunDir));
        const float hemi = 0.60f + 0.40f * worldNormal.y;
        const float lr = envAmb.x * hemi + envSun.x * ndl * 0.62f;
        const float lg = envAmb.y * hemi + envSun.y * ndl * 0.62f;
        const float lb = envAmb.z * hemi + envSun.z * ndl * 0.62f;
        const float baseR = isBuckle ? 112.f : 232.f;
        const float baseG = isBuckle ? 116.f : 234.f;
        const float baseB = isBuckle ? 118.f : 224.f;
        return color_rgba(
            u32(_max(18.f, _min(255.f, baseR * mul * lr))),
            u32(_max(18.f, _min(255.f, baseG * mul * lg))),
            u32(_max(18.f, _min(255.f, baseB * mul * lb))),
            255);
    }
};

inline ui_shader& conformalStrapShader() {
    static ui_shader sh;
    if (!sh->inited()) sh->create("copvr_bandage", "copvr\\rig_webbing");
    return sh;
}

// Fixed IDs preserve correspondence when a different strap is hidden.
enum class StrapSlot : unsigned {
    Waist=1, HolsterUpper, HolsterLower, Binocular, Watch, PdaWrist, PdaElbow
};

constexpr float sleeveBandGap = 0.0018f;
constexpr float pdaBandThickness = 0.0034f;
constexpr float pdaBackGap = 0.0004f;

// Apply the same translation to the inner and outer rim. The entire
// triangle stays behind the actual back plate, even for an angled mount.
struct StrapBackplate {
    const Fmatrix* face = nullptr;
    float halfThickness = 0.f;

    void fit(Fvector& outer, Fvector& inner) const {
        if (!face) return;
        Fvector a, b;
        a.sub(outer, face->c);
        b.sub(inner, face->c);
        const float overlap = _max(a.dotproduct(face->j), b.dotproduct(face->j)) + halfThickness + pdaBackGap;
        if (overlap > 0.f) {
            outer.mad(face->j, -overlap);
            inner.mad(face->j, -overlap);
        }
    }
};

template <typename RadiusFn>
inline void renderConformalRingMesh(
    StrapSlot slot,
    const Fmatrix& boneWorld,
    const Fvector& originLoc,
    const Fvector& axX,
    const Fvector& axY,
    const Fvector& axZ,
    float width,
    float thick,
    float uRepeat,
    float buckleAng,
    bool drawBuckle,
    RadiusFn&& radiusAt,
    StrapBackplate backplate = {})
{
    constexpr int kSegs = 32;
    constexpr unsigned vertices = kSegs * 3 * 6;
#if defined(XR_PLATFORM_ANDROID)
    // Late UI meshes have no model draw or bone of their own. Capture the
    // same triangles used for color and depth, including the buckle and rims.
    float xyz[vertices * 3];
    unsigned cursor = 0;
#else
    (void)slot;
#endif
    auto pushVertex = [&](const Fvector& p, u32 color, float u, float v) {
#if defined(XR_PLATFORM_ANDROID)
        xyz[cursor++] = p.x;
        xyz[cursor++] = p.y;
        xyz[cursor++] = p.z;
#endif
        GEnv.UIRender->PushPoint(p.x, p.y, p.z, color, u, v);
    };
    const float halfW = width * 0.5f;
    ConformalStrapLight light;
    light.capture();

    Fvector wAxZ;
    boneWorld.transform_dir(wAxZ, axZ);
    wAxZ.normalize_safe();
    Fvector wAxZNeg; wAxZNeg.invert(wAxZ);

    auto pushQuad = [&](const Fvector& a, const Fvector& b, const Fvector& c, const Fvector& d,
                        u32 ca, u32 cb, u32 cc, u32 cd,
                        float ua, float va, float ub, float vb, float uc, float vc, float ud, float vd) {
        pushVertex(a, ca, ua, va);
        pushVertex(b, cb, ub, vb);
        pushVertex(c, cc, uc, vc);
        pushVertex(a, ca, ua, va);
        pushVertex(c, cc, uc, vc);
        pushVertex(d, cd, ud, vd);
    };

    GEnv.UIRender->CacheSetXformWorld(Fidentity);
    GEnv.UIRender->SetShader(*conformalStrapShader());
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);
    // kSegs * 3 quads (outer face + top rim + bottom rim) * 6 verts = 576 verts
    GEnv.UIRender->StartPrimitive(vertices, IUIRender::ptTriList, IUIRender::pttLIT);

    Fvector pOutA{}, pOutB{}, pInA{}, pInB{};
    u32 pColOut = 0, pColTop = 0, pColBot = 0;
    float pU = 0.f;

    for (int i = 0; i <= kSegs; ++i) {
        const float frac = float(i) / float(kSegs);
        const float ang = frac * PI_MUL_2;
        const float ca = cosf(ang), sa = sinf(ang);
        Fvector radLoc;
        radLoc.set(axX.x * ca + axY.x * sa, axX.y * ca + axY.y * sa, axX.z * ca + axY.z * sa);
        radLoc.normalize_safe();

        float bDiff = fmodf(ang - buckleAng + PI_MUL_2 + PI, PI_MUL_2) - PI;
        const bool onBuckle = drawBuckle && (fabsf(bDiff) < 0.20f);
        const float extraThick = onBuckle ? (thick * 0.65f) : 0.f;

        const float rInA  = radiusAt(-halfW, ang);
        const float rInB  = radiusAt(+halfW, ang);
        const float rOutA = rInA + thick + extraThick;
        const float rOutB = rInB + thick + extraThick;

        Fvector lOutA = originLoc, lOutB = originLoc, lInA = originLoc, lInB = originLoc;
        lOutA.mad(axZ, -halfW); lOutA.mad(radLoc, rOutA);
        lOutB.mad(axZ, +halfW); lOutB.mad(radLoc, rOutB);
        lInA.mad(axZ,  -halfW); lInA.mad(radLoc,  rInA);
        lInB.mad(axZ,  +halfW); lInB.mad(radLoc,  rInB);

        Fvector oA, oB, iA, iB, wRad;
        boneWorld.transform_tiny(oA, lOutA);
        boneWorld.transform_tiny(oB, lOutB);
        boneWorld.transform_tiny(iA, lInA);
        boneWorld.transform_tiny(iB, lInB);
        backplate.fit(oA, iA);
        backplate.fit(oB, iB);
        boneWorld.transform_dir(wRad, radLoc);
        wRad.normalize_safe();

        const u32 cOut = light.shade(wRad, 0.96f, onBuckle);
        const u32 cTop = light.shade(wAxZ, 0.78f, onBuckle);
        const u32 cBot = light.shade(wAxZNeg, 0.78f, onBuckle);
        const float u = frac * uRepeat;

        if (i > 0) {
            pushQuad(pOutA, pOutB, oB, oA, pColOut, pColOut, cOut, cOut, pU, 0.f, pU, 1.f, u, 1.f, u, 0.f);
            pushQuad(pInB, pOutB, oB, iB, pColTop, pColTop, cTop, cTop, pU, 0.92f, pU, 1.f, u, 1.f, u, 0.92f);
            pushQuad(pOutA, pInA, iA, oA, pColBot, pColBot, cBot, cBot, pU, 0.f, pU, 0.08f, u, 0.08f, u, 0.f);
        }
        pOutA = oA; pOutB = oB; pInA = iA; pInB = iB;
        pColOut = cOut; pColTop = cTop; pColBot = cBot; pU = u;
    }

    GEnv.UIRender->FlushPrimitive();
#if defined(XR_PLATFORM_ANDROID)
    copvr_temporal_strap(Device.dwFrame, static_cast<unsigned>(slot), xyz, cursor / 3);
#endif
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmCCW);
}

// 360-degree continuous conformal NATO strap around forearm (left wrist Casio watch OR right forearm dual PDA straps)
inline bool renderConformalForearmStrap(int arm, float tCenter, float width, float thick, float buckleAng,
    StrapSlot slot = StrapSlot::Watch, StrapBackplate backplate = {}) {
    const auto& fb = fullBodyWristSync();
    if (arm < 0 || arm > 1 || !fb.valid[arm] || !fb.hasSleeveHull[arm] || fb.frame[arm] != Device.dwFrame) return false;
    const float L = _max(0.14f, fb.sleeveLen[arm]);
    Fvector origin;
    origin.set(0.f, 0.f, 0.f);
    origin.mad(fb.sleeveAxZ[arm], tCenter * L);
    renderConformalRingMesh(
        slot, fb.forearmBoneWorld[arm], origin,
        fb.sleeveAxX[arm], fb.sleeveAxY[arm], fb.sleeveAxZ[arm],
        width, thick, 4.5f, buckleAng, true,
        [&](float zOff, float ang) -> float {
            const float t = _max(0.f, _min(1.f, (tCenter * L + zOff) / L));
            return fb.sampleSleeveR(arm, t, ang) + sleeveBandGap;
        }, backplate);
    return true;
}

// Conformal waist belt + left/right thigh straps locked to live GPU bones + exact OGF convex hulls!
inline void renderConformalBodyStraps() {
    const auto& fb = fullBodyWristSync();
    if (!fb.hasBodyHulls || (Device.dwFrame - fb.bodyFrameNum) > 2) return;

    // 1. Conformal Tactical Waist Belt (bold 62mm wide, 8.5mm thick — chunky, visible & grounded in VR!)
    renderConformalRingMesh(
        StrapSlot::Waist, fb.pelvisWorld, fb.waistOrigin,
        fb.waistAxX, fb.waistAxY, fb.waistAxZ,
        0.062f, 0.0085f, 10.5f, 0.f, false,
        [&](float /*zOff*/, float ang) -> float {
            return FullBodyWristSync::sampleRing(fb.waistHullR, FullBodyWristSync::kBodyAngs, ang) + 0.0055f;
        });

    const EquipmentLayout layout{copvr::mirrorEquipmentEnabled()};
    auto thighStrap = [&](StrapSlot slot, int side, float tThigh) {
        Fvector origin;
        origin.set(0.f, 0.f, 0.f);
        origin.mad(fb.thighAxZ[side], tThigh * fb.thighLen[side]);
        renderConformalRingMesh(
            slot, fb.thighWorld[side], origin,
            fb.thighAxX[side], fb.thighAxY[side], fb.thighAxZ[side],
            0.038f, 0.0060f, 6.0f, 0.0f, true,
            [&](float zOff, float ang) -> float {
                const float t = _max(0.05f, _min(0.85f, tThigh + zOff / _max(0.15f, fb.thighLen[side])));
                return fb.sampleThighR(side, t, ang) + 0.0045f;
            });
    };
    thighStrap(StrapSlot::HolsterUpper, layout.holsterThigh(), 0.40f);
    thighStrap(StrapSlot::HolsterLower, layout.holsterThigh(), 0.56f);
    thighStrap(StrapSlot::Binocular, layout.binocularThigh(), 0.46f);
}

} // namespace copvr_game
