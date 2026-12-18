#pragma once
#include "arm_ik.hpp"

namespace copvr::limb {
constexpr float radians(float deg) { return deg * 0.01745329252f; }
inline float ramp(float a, float b, float x) {
    const float t = std::clamp((x-a)/(b-a), 0.f, 1.f);
    return t*t*(3.f-2.f*t);
}
inline float acrossChest(float nx) { return 1.f - ramp(-0.35f, 0.10f, nx); }
inline float wrap(float x) {
    constexpr float pi=3.14159265f;
    return x > pi ? x-2*pi : x < -pi ? x+2*pi : x;
}
inline float twistLimit(float straight) { return radians(105.f + 45.f * straight); }

// Least-squares roll from both transverse hand axes. Unlike a single projected
// normal this stays defined when the back of the hand points along the sleeve.
inline Vec3 targetDorsal(Vec3 axis, Vec3 dorsal, Vec3 across) {
    const Vec3 sum = dorsal - axis * dot(dorsal, axis) + cross(axis, across);
    const float n = sum.length();
    return sum * (ramp(0.04f, 0.30f, n) / std::max(n, 0.0001f));
}
struct State {
    Vec3 bend{};
    float twist=0.f, requested=0.f;
    bool valid=false;

    float trackRoll(Vec3 axis, Vec3 neutral, Vec3 dorsal, Vec3 across, float straight, float dt) {
        const float limit=twistLimit(straight);
        const Vec3 target=targetDorsal(axis,dorsal,across);
        const float confidence=target.length();
        if(confidence > 0.001f) {
            requested=std::atan2(dot(target,cross(axis,neutral)),dot(target,neutral));
            float goal=std::clamp(requested,-limit,limit);
            // Maintain the previous branch only near the atan2 seam. Once the
            // input returns to a reachable angle the sleeve must always recover.
            if(valid && std::abs(requested)>radians(162.f) && std::abs(twist)>0.05f)
                goal=std::copysign(limit,twist);
            if(!valid) twist=goal;
            else {
                const float delta=(goal-twist)*(1.f-std::exp(-36.f*dt))*confidence;
                twist+=std::clamp(delta,-12.f*dt,12.f*dt);
            }
            valid=true;
        }
        twist=std::clamp(twist,-limit,limit);
        return twist;
    }
};
struct Result { float scale, swivel, straight; ArmSolution arm; };
inline Result solve(State& state, Vec3 shoulderPos, Vec3 wristPos, Vec3 wristFwdLocal,
    Vec3 wristDorsalLocal, Vec3 wristPinkyLocal, Vec3 bind, float sideSign, Vec3 headLocal,
    Vec3 mRight, Vec3 mUp, Vec3 mFwd, float refShoulderMidX, float refShoulderMidZ,
    float upper, float lower, float dt) {
    const Vec3 toWristVec = wristPos - shoulderPos;
    const float targetDist = toWristVec.length();
    const float baseReach = upper + lower;
    const float kMinFlexRad = radians(10.f);
    const float kMaxFlexRad = radians(142.f);
    const float naturalScale = 1.06f;
    const float maxNoStretch = baseReach * naturalScale * 0.985f + 0.055f;
    const float armScale = (targetDist > maxNoStretch)
        ? std::min(1.22f, (targetDist - 0.055f) / std::max(0.20f, baseReach * 0.985f))
        : naturalScale;
    const float effUpperLen = upper * armScale;
    const float effForearmLen = lower * armScale;
    const float effReach = effUpperLen + effForearmLen;

    const Vec3 armDir = (targetDist > 0.01f) ? (toWristVec * (1.f / targetDist)) : mFwd;

    const float invR = 1.f / std::max(0.30f, effReach);
    const float nx = dot(toWristVec, mRight * sideSign) * invR;
    const float ny = dot(toWristVec, mUp) * invR;
    const float raised = ramp(-0.15f, 0.30f, ny);
    const float acrossT = acrossChest(nx);

    const Vec3 rAnat = unit(mRight * (sideSign * 0.18f) - mUp * 0.85f - mFwd * (0.50f - 0.42f * raised));
    const Vec3 rFallback = unit(mRight * (sideSign * 0.80f) - mUp * 0.45f + mFwd * 0.38f);
    const float singDot = std::abs(dot(armDir, rAnat));
    const float singT = std::max(0.f, std::min(1.f, (singDot - 0.78f) / 0.18f));
    const float singSmooth = singT * singT * (3.f - 2.f * singT);
    const Vec3 refVec = unit(rAnat * (1.f - singSmooth) + rFallback * singSmooth);

    Vec3 swivelDown = refVec - armDir * dot(refVec, armDir);
    if (swivelDown.length() < 0.15f) swivelDown = rFallback - armDir * dot(rFallback, armDir);
    swivelDown = unit(swivelDown);
    Vec3 swivelOut = unit(cross(armDir, swivelDown) * sideSign);

    // Fade swivel smoothly toward resting down-back when arm reaches straight behind the torso (prevents behind-back flip)
    const float outAlign = std::max(0.f, std::min(1.f, (dot(swivelOut, mRight * sideSign) + 0.10f) / 0.45f));

    const float pronation = std::max(-1.f, std::min(1.f, dot(wristDorsalLocal, mUp)));
    float phiRefDeg = 18.f;
    phiRefDeg += std::max(0.f, std::min(44.f, (ny + 0.25f) * 42.f)); // Hand lifted higher -> elbow rises smoothly outward
    phiRefDeg += std::max(0.f, std::min(20.f, -nx * 22.f));          // Hand across chest -> elbow stays outside ribs
    phiRefDeg += std::max(-10.f, std::min(18.f, pronation * 18.f));  // Palm down -> flare out, palm up -> tuck down
    // Reading a wrist display in front of the face normally leaves the elbow below the hand.
    phiRefDeg -= 17.f * raised * acrossT;
    const float phiRefRad = radians(phiRefDeg);

    const float dMax = sqrtf(std::max(1e-6f, effUpperLen * effUpperLen + effForearmLen * effForearmLen + 2.f * effUpperLen * effForearmLen * cosf(kMinFlexRad)));
    const float dMin = sqrtf(std::max(1e-6f, effUpperLen * effUpperLen + effForearmLen * effForearmLen + 2.f * effUpperLen * effForearmLen * cosf(kMaxFlexRad)));
    const float reach = std::max(dMin, std::min(dMax, targetDist));
    const Vec3 circleShoulder = wristPos - armDir * reach;
    const float along = (effUpperLen * effUpperLen - effForearmLen * effForearmLen + reach * reach) / (2.f * reach);
    const float radiusH = sqrtf(std::max(0.f, effUpperLen * effUpperLen - along * along));
    const Vec3 circleCenter = circleShoulder + armDir * along;
    const float invL2 = 1.f / std::max(0.05f, effForearmLen);

    // Weight wrist comfort most for a bent arm across the chest.
    const Vec3 negWristFwd = wristFwdLocal * -1.f;
    const float pU = dot(negWristFwd, swivelDown);
    const float pV = dot(negWristFwd, swivelOut);
    const float perpMag = sqrtf(pU * pU + pV * pV);
    const float wWrist = 1.75f * outAlign * ramp(0.12f, 0.48f, perpMag) * ramp(0.08f, 0.26f, radiusH / std::max(0.10f, effUpperLen));

    const float heightT = ramp(-0.45f, 0.15f, ny);
    const float phiMinRad = radians(6.f);
    const float phiMaxRad = radians((94.f + 18.f * acrossT * heightT) * outAlign + 55.f * (1.f - outAlign));
    // Transport the last bend into this plane. A scalar from the previous basis is not comparable.
    const Vec3 last = state.bend - armDir * dot(state.bend, armDir);
    const bool follow = last.length() > 0.35f;
    const float prevPhiRad = follow ? atan2f(dot(last, swivelOut), dot(last, swivelDown)) : phiRefRad;
    const float straight = ramp(0.55f, 0.92f, (reach*reach - effUpperLen*effUpperLen -
        effForearmLen*effForearmLen)/(2.f*effUpperLen*effForearmLen));
    const float limit = twistLimit(straight);
    const Vec3 headPos = headLocal;

    // Minimize anisotropic wrist strain (radial/ulnar deviation penalized 2.4x vs flexion 0.55x)
    auto evalSwivelCost = [&](float phi) -> float {
        const Vec3 bend = swivelDown * cosf(phi) + swivelOut * sinf(phi);
        const Vec3 E = circleCenter + bend * radiusH;
        const Vec3 f = (wristPos - E) * invL2;

        const float cFwd  = dot(f, wristFwdLocal);
        const float cFlex = dot(f, wristDorsalLocal);
        const float cDev  = dot(f, wristPinkyLocal);
        const float eWrist = std::max(0.f, 1.f - cFwd) + 2.4f * cDev * cDev + 0.55f * cFlex * cFlex;

        // Anatomical posture prior + temporal continuity
        const float dAnat = phi - phiRefRad;
        const float dPrev = wrap(phi - prevPhiRad);
        // Hinge and lower tangent form the same basis as the final bone solve.
        const Vec3 hinge = cross(bend, armDir);
        const Vec3 zero = hinge * bind.x + cross(f, hinge) * bind.y;
        const Vec3 goal = targetDorsal(f, wristDorsalLocal, wristPinkyLocal * sideSign);
        const float excess = std::max(0.f, cosf(limit) - dot(zero, goal));
        const float rollCost = (1.f - straight) * (1.7f * excess * excess +
            0.12f * std::max(0.f, goal.length() - dot(zero, goal)));
        const float eAnat = 0.42f * dAnat * dAnat;
        const float ePrev = 0.12f * dPrev * dPrev;

        // Penalize elbow intrusion into the space around the head.
        const float dHead = (E - headPos).length();
        float pHead = 0.f;
        if (dHead < 0.28f) {
            const float q = (0.28f - dHead) / 0.14f;
            pHead = 14.0f * q * q;
        }

        // Torso/ribcage anti-clipping cylinder (radius 15.5cm around shoulder midpoint spine axis)
        float pTorso = 0.f;
        if (E.y < shoulderPos.y + 0.04f) {
            const float rx = E.x - refShoulderMidX;
            const float rz = E.z - refShoulderMidZ;
            const float rTorso = sqrtf(rx * rx + rz * rz);
            if (rTorso < 0.155f) {
                const float q = (0.155f - rTorso) / 0.08f;
                pTorso = 8.0f * q * q;
            }
        }
        // For a cross-body glance, favor a relaxed elbow below the wrist.
        // Fade out for lowered, overhead and extended reaches.
        const float glance = acrossT * ramp(-0.15f, 0.06f, ny) *
            (1.f - ramp(0.45f, 0.8f, ny)) * (1.f - straight);
        const float high = std::max(0.f, (E.y - wristPos.y) * invL2 + 0.45f);
        return glance * high * high * 5.f + rollCost + wWrist * eWrist + eAnat + pHead + pTorso + ePrev;
    };

    constexpr int kSamples = 17;
    float costs[kSamples];
    int bestIdx = 0;
    float bestCost = 1e9f;
    const float stepRad = (phiMaxRad - phiMinRad) / float(kSamples - 1);
    for (int i = 0; i < kSamples; ++i) {
        const float phi = phiMinRad + stepRad * float(i);
        const float c = evalSwivelCost(phi);
        costs[i] = c;
        if (c < bestCost) { bestCost = c; bestIdx = i; }
    }
    // Sub-degree parabolic refinement around the discrete minimum (zero quantization jitter!)
    float bestPhiRad = phiMinRad + stepRad * float(bestIdx);
    if (bestIdx > 0 && bestIdx < kSamples - 1) {
        const float cL = costs[bestIdx - 1];
        const float cC = costs[bestIdx];
        const float cR = costs[bestIdx + 1];
        const float denom = 2.f * (cL - 2.f * cC + cR);
        if (denom > 1e-5f) {
            const float frac = std::max(-0.5f, std::min(0.5f, (cL - cR) / denom));
            bestPhiRad += frac * stepRad;
        }
    }
    const float step = wrap(bestPhiRad - prevPhiRad) * (1.f - expf(-20.f * dt));
    const float phiRad = follow ? prevPhiRad + std::clamp(step, -8.f * dt, 8.f * dt) : bestPhiRad;
    const Vec3 finalBend = unit(swivelDown * cosf(phiRad) + swivelOut * sinf(phiRad));
    const Vec3 elbowHint = shoulderPos + armDir * (targetDist * 0.5f) + finalBend * 0.50f;

    state.bend = finalBend;
    return {armScale, phiRad, straight, solveArm(shoulderPos, wristPos, elbowHint, effUpperLen, effForearmLen, kMinFlexRad, kMaxFlexRad)};
}
} // namespace copvr::limb
