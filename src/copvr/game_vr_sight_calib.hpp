#pragma once
#include "game_vr_reload_grip.hpp"
#include "xrGame/Weapon.h"
#include "xrGame/player_hud.h"
#include <algorithm>
#include <cmath>

namespace copvr_game {

// Calibrates each S.T.A.L.K.E.R. CoP HUD weapon's true iron-sight / barrel axis in `m_item_transform` local space.
// In flatscreen CoP, GSC zeros every gun's rear-to-front sight line onto camera +Z via `aim_hud_offset_rot`,
// `hands_orientation`, the idle `ancor_0` wrist bone, and `item_orientation`. Firing along raw `aim.k` (0,0,1)
// ignores that built-in model pitch/yaw offset (causing weapons like the starter AKS-74U to shoot noticeably HIGH
// above their 3D iron sights!). Computing `inv(M_ads) * (0,0,1)` once per weapon HUD section aligns bullets
// dead-on with the actual 3D sights and barrel for every weapon in the game!
struct WeaponSightCalib {
    shared_str hud;
    shared_str hands;
    Fvector localDir{0.f, 0.f, 1.f};
    bool valid = false;
};

inline xr_vector<WeaponSightCalib>& weaponSightCalibs() {
    static xr_vector<WeaponSightCalib> values;
    return values;
}

inline Fvector weaponLocalSightDir(CWeapon* weapon) {
    Fvector fallback;
    fallback.set(0.f, 0.f, 1.f);
    if (!weapon || !g_player_hud) return fallback;

    auto* hud = g_player_hud->attached_item(0);
    if (!hud || hud->m_parent_hud_item != weapon || hud->m_monolithic) return fallback;

    const shared_str handsSect = g_player_hud->section_name();
    auto& cache = weaponSightCalibs();
    for (const auto& entry : cache) {
        if (entry.hud == hud->m_sect_name && entry.hands == handsSect)
            return entry.valid ? entry.localDir : fallback;
    }

    WeaponSightCalib calib{};
    calib.hud = hud->m_sect_name;
    calib.hands = handsSect;
    calib.localDir = fallback;
    calib.valid = false;

    if (pSettings->line_exist(handsSect, "visual") && pSettings->line_exist(handsSect, "ancor_0")) {
        auto* motion = hud->m_hand_motions.find_motion("anm_idle_aim");
        if (!motion) motion = hud->m_hand_motions.find_motion("anm_idle");
        if (!motion) motion = hud->m_hand_motions.find_motion("anm_idle_2");

        if (motion && !motion->m_animations.empty()) {
            ReloadSampleVisual handsVisual(pSettings->r_string(handsSect, "visual"));
            auto* handsAnim = smart_cast<IKinematicsAnimated*>(handsVisual.visual);
            if (handsAnim) {
                auto* hk = handsAnim->dcast_PKinematics();
                const u16 ancor = hk->LL_BoneID(pSettings->r_string(handsSect, "ancor_0"));
                const auto handMotion = handsAnim->ID_Cycle_Safe(motion->m_animations[0].name);
                if (ancor != BI_NONE && handMotion.valid() && sampleReloadMotion(handsAnim, handMotion, 0.f)) {
                    // Replicate exact flatscreen ADS transform chain from CWeapon::UpdateHudAdditonal + player_hud::update:
                    //   M_ads = hud_rotation(aim_hud_offset_rot) * m_attach_offset(hands_orientation) * ancor_0 * item_attach
                    const Fvector aimRot = hud->m_measures.m_hands_offset[1][1]; // aim_hud_offset_rot (radians)
                    Fmatrix hudRot, rotY, rotZ;
                    hudRot.identity();
                    hudRot.rotateX(aimRot.x);
                    rotY.identity(); rotY.rotateY(aimRot.y); hudRot.mulA_43(rotY);
                    rotZ.identity(); rotZ.rotateZ(aimRot.z); hudRot.mulA_43(rotZ);

                    Fvector ypr = hud->hands_attach_rot();
                    ypr.mul(PI / 180.f);
                    Fmatrix handsAttach;
                    handsAttach.setHPB(ypr.x, ypr.y, ypr.z);

                    Fmatrix mTransform, mItem;
                    mTransform.mul_43(hudRot, handsAttach);
                    mItem.mul_43(mTransform, hk->LL_GetTransform(ancor));
                    mItem.mulB_43(hud->m_attach_offset);

                    // Camera +Z in flatscreen ADS passes straight through rear & front sights.
                    // Map (0, 0, 1) back into item-local space:
                    Fmatrix invItem;
                    invItem.invert(mItem);
                    Fvector localZ;
                    localZ.set(0.f, 0.f, 1.f);
                    Fvector sightDir;
                    invItem.transform_dir(sightDir, localZ);
                    sightDir.normalize_safe();

                    // Sanity guard: reject broken configs (> 15 deg off local +Z)
                    if (_valid(sightDir) && sightDir.z > 0.965f) {
                        calib.localDir = sightDir;
                        calib.valid = true;
                        const float pitchDeg = rad2deg(asinf(std::clamp(sightDir.y, -1.f, 1.f)));
                        const float yawDeg = rad2deg(atan2f(sightDir.x, sightDir.z));
                        Msg("* CoPVR: sight-line calibrated hud=%s localDir=(%.4f,%.4f,%.4f) pitch=%.2fdeg yaw=%.2fdeg",
                            hud->m_sect_name.c_str(), sightDir.x, sightDir.y, sightDir.z, pitchDeg, yawDeg);
                    }
                }
            }
        }
    }

    cache.push_back(calib);
    return calib.valid ? calib.localDir : fallback;
}

} // namespace copvr_game
