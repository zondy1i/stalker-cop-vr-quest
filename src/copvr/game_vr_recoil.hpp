#pragma once
#include "xrCore/xrCore.h"
#include "xrEngine/device.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace copvr_game {

// Physical 4-DOF Spring-Damper VR Weapon Recoil (Into the Radius / Pavlov / Half-Life: Alyx hybrid).
// Moves & pitches the 3D weapon + both tracked hands + Full-Body IK sleeves + actual bullet fire_dir
// together around the grip pivot, while NEVER shaking the VR headset camera.
struct VrWeaponRecoil {
    const void* weapon = nullptr;
    u32 lastStepFrame = u32(-1);
    u32 shotCounter = 0;

    // 4-DOF physical state (weapon-local frame around grip pivot)
    float kickZ = 0.f, kickZVel = 0.f;     // backward linear kick (meters, negative = back toward palm/shoulder)
    float pitch = 0.f, pitchVel = 0.f;     // upward muzzle climb (radians, positive = barrel rises toward +j)
    float yaw = 0.f, yawVel = 0.f;         // horizontal kick (radians, + = right)
    float roll = 0.f, rollVel = 0.f;       // subtle torsional twist around barrel (radians)
    float burstHeat = 0.f;                 // 0..1 consecutive-shot heat for progressive full-auto climb

    bool twoHanded = false;
    bool shoulderBraced = false;

    void reset(const void* newWeapon = nullptr) {
        weapon = newWeapon;
        kickZ = kickZVel = 0.f;
        pitch = pitchVel = 0.f;
        yaw = yawVel = 0.f;
        roll = rollVel = 0.f;
        burstHeat = 0.f;
        twoHanded = false;
        shoulderBraced = false;
    }

    // Deterministic fast pseudo-random in [-1, 1] for organic horizontal/roll kick variation
    float nextSignedRand() {
        ++shotCounter;
        uint32_t x = shotCounter * 747796405u + 2891336453u;
        x = ((x >> ((x >> 28u) + 4u)) ^ x) * 277803737u;
        x = (x >> 22u) ^ x;
        return (float(x & 0xFFFFu) / 32767.5f) - 1.0f;
    }

    struct ShotParams {
        float dispVertRad = 0.012f;   // weapon->cam_recoil.Dispersion (rad)
        float dispIncRad = 0.004f;    // weapon->cam_recoil.DispersionInc (rad)
        float stepHorzRad = 0.006f;   // weapon->cam_recoil.StepAngleHorz (rad)
        bool isPistol = false;
        bool isShotgun = false;
        bool isSilenced = false;
        bool twoHand = false;
        bool braced = false;
    };

    struct HapticResult {
        float primaryAmp = 0.5f;
        uint32_t primaryMs = 35;
        float supportAmp = 0.0f;
        uint32_t supportMs = 0;
    };

    HapticResult addShot(const void* wpn, const ShotParams& p) {
        if (weapon != wpn) reset(wpn);
        twoHanded = p.twoHand;
        shoulderBraced = p.braced;

        const float baseVert = std::clamp(p.dispVertRad, 0.008f, 0.14f);
        const float incVert = std::clamp(p.dispIncRad, 0.0f, 0.07f);
        const float stepHorz = std::clamp(p.stepHorzRad, 0.004f, 0.06f);

        // Tactile, punchy VR recoil multipliers:
        // - 1-handed pistol: crisp, lively muzzle flip (1.05x)
        // - 1-handed rifle/shotgun: strong kick (1.35x) rewarding 2-handing while still playable in dynamic fights
        // - 2-handed foregrip: ~44% reduction (0.56x)
        // - Shoulder-braced (virtual stock): extra ~20% stabilization (0.80x)
        // - Suppressor: ~15% softer kick (0.85x)
        float gripMul = p.isPistol ? 1.05f : 1.0f;
        if (p.twoHand) {
            gripMul = 0.56f;
            if (p.braced) gripMul *= 0.80f;
        } else if (!p.isPistol) {
            gripMul = 1.35f;
        }
        if (p.isSilenced) gripMul *= 0.85f;

        // Progressive full-auto climb heat + dedicated heavy 12-gauge shotgun wallop
        float rawKick = baseVert + incVert * (0.45f + 1.65f * burstHeat);
        if (p.isShotgun) {
            rawKick = std::max(rawKick, 0.068f) * 1.60f;
        } else if (!p.isPistol) {
            rawKick = std::max(rawKick, 0.022f);
        } else {
            rawKick = std::max(rawKick, 0.018f);
        }
        burstHeat = std::min(1.0f, burstHeat + (p.isShotgun ? 0.55f : 0.22f));

        // 1. Upward muzzle climb (strong instant pop + spring impulse)
        const float pitchPop = std::min(0.26f, rawKick * 2.55f * gripMul);
        const float pitchImp = std::min(4.60f, rawKick * 44.0f * gripMul);
        pitch = std::min(0.58f, pitch + pitchPop);
        pitchVel = std::min(7.5f, pitchVel + pitchImp);

        // 2. Heavy backward linear punch into palm/shoulder
        const float kickMag = std::clamp((0.020f + rawKick * 0.72f) * gripMul, 0.014f, 0.085f);
        kickZ = std::max(-0.095f, kickZ - kickMag * 0.62f);
        kickZVel = std::max(-2.6f, kickZVel - kickMag * 22.0f);

        // 3. Organic horizontal kick (biased slightly back toward center so long bursts don't drift off-axis forever)
        float hSign = nextSignedRand();
        if (std::abs(yaw) > 0.045f) hSign -= (yaw > 0.f ? 0.45f : -0.45f);
        const float yawScale = (0.0045f + stepHorz * 0.65f) * gripMul * (0.60f + 0.90f * burstHeat);
        yawVel += hSign * std::min(1.75f, yawScale * 20.0f);

        // 4. Mechanical torsional gun-roll snap
        const float rSign = nextSignedRand();
        const float rollScale = (0.009f + rawKick * 0.62f) * gripMul;
        rollVel += rSign * std::min(2.20f, rollScale * 21.0f);

        // Calibrated per-caliber haptic feedback (both hands feel the shot when 2-handing!)
        HapticResult hap{};
        const float power = p.isShotgun ? 1.00f : std::clamp(0.45f + baseVert * 11.5f, 0.45f, 0.98f);
        hap.primaryAmp = p.isSilenced ? power * 0.82f : power;
        hap.primaryMs = uint32_t(std::clamp(32.f + baseVert * 780.f + (p.isShotgun ? 34.f : 0.f), 32.f, 96.f));
        if (p.twoHand) {
            hap.supportAmp = hap.primaryAmp * 0.72f;
            hap.supportMs = uint32_t(std::max(24.f, hap.primaryMs * 0.82f));
        }
        return hap;
    }

    void stepOnce(float dt) {
        // Spring-damper parameters tuned so recoil visibly kicks and settles smoothly instead of snapping back instantly
        const float omegaZ = 22.0f;
        const float zetaZ = 0.76f;
        const float omegaP = twoHanded ? (shoulderBraced ? 15.8f : 14.0f) : 11.2f;
        const float zetaP = 0.78f;
        const float omegaY = twoHanded ? 15.0f : 12.2f;
        const float zetaY = 0.80f;
        const float omegaR = 16.5f;
        const float zetaR = 0.78f;

        auto integrate = [dt](float& x, float& v, float omega, float zeta, float minX, float maxX) {
            const float a = -omega * omega * x - 2.0f * zeta * omega * v;
            v += a * dt;
            x += v * dt;
            if (x < minX) { x = minX; if (v < 0.f) v = 0.f; }
            if (x > maxX) { x = maxX; if (v > 0.f) v = 0.f; }
            if (std::abs(x) < 1e-5f && std::abs(v) < 1e-4f) { x = 0.f; v = 0.f; }
        };

        integrate(kickZ, kickZVel, omegaZ, zetaZ, -0.095f, 0.018f);
        integrate(pitch, pitchVel, omegaP, zetaP, -0.10f, 0.58f);
        integrate(yaw, yawVel, omegaY, zetaY, -0.22f, 0.22f);
        integrate(roll, rollVel, omegaR, zetaR, -0.22f, 0.22f);

        burstHeat *= expf(-4.8f * dt);
        if (burstHeat < 0.005f) burstHeat = 0.f;
    }

    void update(const void* wpn, bool isTwoHand, bool isBraced) {
        if (weapon != wpn) {
            reset(wpn);
            return;
        }
        twoHanded = isTwoHand;
        shoulderBraced = isBraced;

        if (lastStepFrame == Device.dwFrame) return;
        lastStepFrame = Device.dwFrame;

        float dt = std::clamp(Device.fTimeDelta, 0.001f, 0.05f);
        // Sub-step when frame time > 20ms so stiff springs remain unconditionally stable even at 25-30 FPS
        if (dt > 0.020f) {
            stepOnce(dt * 0.5f);
            stepOnce(dt * 0.5f);
        } else {
            stepOnce(dt);
        }
    }

    bool active() const {
        return std::abs(kickZ) > 1e-4f || std::abs(pitch) > 1e-4f || std::abs(yaw) > 1e-4f || std::abs(roll) > 1e-4f;
    }

    // Apply physical 3D recoil directly to weapon aim basis & grip pivot (exact orthonormal vector rotations)
    void applyToPose(Fmatrix& aim, Fvector& grip) const {
        if (!active()) return;

        // 1. Backward linear punch along barrel (-aim.k) + tiny upward kick
        grip.mad(aim.k, kickZ);
        grip.mad(aim.j, std::abs(kickZ) * 0.14f);

        // 2. Pitch UP (+pitch lifts barrel +k toward +j)
        if (std::abs(pitch) > 1e-5f) {
            const float cp = cosf(pitch), sp = sinf(pitch);
            Fvector nk, nj;
            nk.set(aim.k.x * cp + aim.j.x * sp, aim.k.y * cp + aim.j.y * sp, aim.k.z * cp + aim.j.z * sp);
            nj.set(aim.j.x * cp - aim.k.x * sp, aim.j.y * cp - aim.k.y * sp, aim.j.z * cp - aim.k.z * sp);
            aim.k = nk;
            aim.j = nj;
        }

        // 3. Yaw (+yaw rotates barrel +k toward +i right)
        if (std::abs(yaw) > 1e-5f) {
            const float cy = cosf(yaw), sy = sinf(yaw);
            Fvector nk, ni;
            nk.set(aim.k.x * cy + aim.i.x * sy, aim.k.y * cy + aim.i.y * sy, aim.k.z * cy + aim.i.z * sy);
            ni.set(aim.i.x * cy - aim.k.x * sy, aim.i.y * cy - aim.k.y * sy, aim.i.z * cy - aim.k.z * sy);
            aim.k = nk;
            aim.i = ni;
        }

        // 4. Roll (+roll twists +i toward +j around barrel axis)
        if (std::abs(roll) > 1e-5f) {
            const float cr = cosf(roll), sr = sinf(roll);
            Fvector ni, nj;
            ni.set(aim.i.x * cr + aim.j.x * sr, aim.i.y * cr + aim.j.y * sr, aim.i.z * cr + aim.j.z * sr);
            nj.set(aim.j.x * cr - aim.i.x * sr, aim.j.y * cr - aim.i.y * sr, aim.j.z * cr - aim.i.z * sr);
            aim.i = ni;
            aim.j = nj;
        }

        aim.k.normalize_safe();
        aim.i.crossproduct(aim.j, aim.k);
        aim.i.normalize_safe();
        aim.j.crossproduct(aim.k, aim.i);
        aim.j.normalize_safe();
    }
};

inline VrWeaponRecoil& vrWeaponRecoil() {
    static VrWeaponRecoil instance;
    return instance;
}

// Detect virtual shoulder bracing: true when 2-handing and the rear buttstock region sits near the player's shoulder!
inline bool isWeaponShoulderBraced(const Fmatrix& camera, const Fmatrix& aim, const Fvector& grip, int primaryHandIdx) {
    Fvector stockRear;
    stockRear.mad(grip, aim.k, -0.22f);
    const float sideSign = (primaryHandIdx == 1) ? 1.0f : -1.0f;
    Fvector shoulderPos = camera.c;
    shoulderPos.mad(camera.i, sideSign * 0.16f);
    shoulderPos.y -= 0.17f;
    shoulderPos.mad(camera.k, -0.06f);
    return stockRear.distance_to_sqr(shoulderPos) < (0.28f * 0.28f);
}

} // namespace copvr_game
