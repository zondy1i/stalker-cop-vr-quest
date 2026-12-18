#pragma once
#include "game_vr_controls.hpp"
#include "xrGame/WeaponMagazinedWGrenade.h"
#include "xrGame/player_hud.h"
namespace copvr_game {
// Only the pouch selection persists after releasing a support controller.
// The original Groza HUD continues to use its explicit mode switch.
struct ModuleSelection {
    const CWeapon* owner=nullptr;
    bool selected=false;
    void clear() { owner=nullptr;selected=false; }
    void update(CWeaponMagazinedWGrenade* item,bool ordinary,bool alternate) {
        if(item!=owner)clear();
        if(!item||!item->IsGrenadeLauncherAttached()||item->HudSection()=="wpn_groza_hud"||
           item->m_bGrenadeMode||!item->m_magazine2.empty()||ordinary) {clear();return;}
        if(alternate) {owner=item;selected=true;}
    }
};
inline ModuleSelection& moduleSelection(){static ModuleSelection state;return state;}
inline shared_str launcherProfile(CWeapon* weapon) {
    auto gl=weapon?smart_cast<CWeaponMagazinedWGrenade*>(weapon):nullptr;
    if(!gl||!gl->IsGrenadeLauncherAttached())return shared_str("");
    const auto& selection=moduleSelection();
    if(!gl->m_bGrenadeMode&&!(selection.selected&&selection.owner==gl&&gl->m_magazine2.empty()))return shared_str("");
    string256 name;xr_strcpy(name,"launcher_vr_");xr_strcat(name,gl->HudSection().c_str());
    auto ini=equipmentConfig();return ini&&ini->section_exist(name)?shared_str(name):shared_str("");
}
inline bool launcherPort(CWeapon* weapon,Fvector& local,Fvector& world) {
    const auto profile=launcherProfile(weapon);auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
    if(!profile.size()||!hud||hud->m_parent_hud_item!=weapon||!hud->m_model)return false;
    auto ini=equipmentConfig();const auto bone=hud->m_model->LL_BoneID(ini->r_string(profile,"bone"));if(bone==BI_NONE)return false;
    hud->m_model->LL_GetTransform(bone).transform_tiny(local,ini->r_fvector3(profile,"port"));
    hud->m_item_transform.transform_tiny(world,local);return true;
}
}
