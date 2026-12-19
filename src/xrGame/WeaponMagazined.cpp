#include "pch_script.h"

#include "WeaponMagazined.h"
#include "WeaponMagazinedWGrenade.h"
#include "WeaponRPG7.h"
#include "WeaponRG6.h"
#include "player_hud.h"
#include "copvr/game_vr_controls.hpp"
#include "Actor.h"
#include "ParticlesObject.h"
#include "Scope.h"
#include "Silencer.h"
#include "GrenadeLauncher.h"
#include "Inventory.h"
#include "InventoryOwner.h"
#include "xrServer_Objects_ALife_Items.h"
#include "ActorEffector.h"
#include "EffectorZoomInertion.h"
#include "xrEngine/xr_level_controller.h"
#include "UIGameCustom.h"
#include "Common/object_broker.h"
#include "MPPlayersBag.h"
#include "ui/UIXmlInit.h"
#include "xrUICore/Static/UIStatic.h"
#include "game_object_space.h"
#include "xrScriptEngine/script_callback_ex.h"
#include "script_game_object.h"
#include "HudSound.h"

CWeaponMagazined::CWeaponMagazined(ESoundTypes eSoundType) : CWeapon(), m_bStopedAfterQueueFired(false)
{
    m_eSoundShow = ESoundTypes(SOUND_TYPE_ITEM_TAKING | eSoundType);
    m_eSoundHide = ESoundTypes(SOUND_TYPE_ITEM_HIDING | eSoundType);

    m_eSoundShot = ESoundTypes(SOUND_TYPE_WEAPON_SHOOTING | eSoundType);
    m_eSoundEmptyClick = ESoundTypes(SOUND_TYPE_WEAPON_EMPTY_CLICKING | eSoundType);

    m_eSoundReload = ESoundTypes(SOUND_TYPE_WEAPON_RECHARGING | eSoundType);
    m_eSoundReloadEmpty = ESoundTypes(SOUND_TYPE_WEAPON_RECHARGING | eSoundType);

    m_sounds_enabled = true;

    m_sSndShotCurrent = nullptr;
    m_sSilencerFlameParticles = m_sSilencerSmokeParticles = nullptr;

    m_bFireSingleShot = false;
    m_iShotNum = 0;
    m_fOldBulletSpeed = 0;
    m_iQueueSize = WEAPON_ININITE_QUEUE;
    m_bLockType = false;
}

CWeaponMagazined::~CWeaponMagazined()
{
    // sounds
}

void CWeaponMagazined::net_Destroy() {
    for(auto& sound:m_vrMechanical) { sound.stop();sound.destroy(); }
    inherited::net_Destroy();
}

//AVO: for custom added sounds check if sound exists
bool CWeaponMagazined::WeaponSoundExist(pcstr section, pcstr sound_name) const
{
    pcstr str;
    if (process_if_exists_set(section, sound_name, &CInifile::r_string, str, true))
        return true;
#ifdef DEBUG
    Msg("~ [WARNING] ------ Sound [%s] does not exist in [%s]", sound_name, section);
#endif
    return false;
}

//-AVO

void CWeaponMagazined::Load(LPCSTR section)
{
    inherited::Load(section);

    // Sounds
    m_sounds.LoadSound(section, "snd_draw", "sndShow", true, m_eSoundShow);
    m_sounds.LoadSound(section, "snd_holster", "sndHide", true, m_eSoundHide);

    //Alundaio: LAYERED_SND_SHOOT
    m_layered_sounds.LoadSound(section, "snd_shoot", "sndShot", false, m_eSoundShot);
    //-Alundaio

    m_sounds.LoadSound(section, "snd_empty", "sndEmptyClick", true, m_eSoundEmptyClick);
    m_sounds.LoadSound(section, "snd_reload", "sndReload", true, m_eSoundReload);

    if (WeaponSoundExist(section, "snd_reload_empty"))
        m_sounds.LoadSound(section, "snd_reload_empty", "sndReloadEmpty", true, m_eSoundReloadEmpty);
    if (WeaponSoundExist(section, "snd_reload_misfire"))
        m_sounds.LoadSound(section, "snd_reload_misfire", "sndReloadMisfire", true, m_eSoundReloadMisfire);

    //звуки и партиклы глушителя, если такой есть
    if (m_eSilencerStatus == ALife::eAddonAttachable || m_eSilencerStatus == ALife::eAddonPermanent)
    {
        if (pSettings->line_exist(section, "silencer_flame_particles"))
            m_sSilencerFlameParticles = pSettings->r_string(section, "silencer_flame_particles");
        if (pSettings->line_exist(section, "silencer_smoke_particles"))
            m_sSilencerSmokeParticles = pSettings->r_string(section, "silencer_smoke_particles");

        //Alundaio: LAYERED_SND_SHOOT Silencer
        m_layered_sounds.LoadSound(section, "snd_silncer_shot", "sndSilencerShot", false, m_eSoundShot);
        //-Alundaio
    }

    if (IsSilencerAttached() && m_layered_sounds.FindSoundItem("sndSilencerShot", false))
        m_sSndShotCurrent = "sndSilencerShot";
    else
        m_sSndShotCurrent = "sndShot";

    m_iBaseDispersionedBulletsCount = READ_IF_EXISTS(pSettings, r_u8, section, "base_dispersioned_bullets_count", 0);
    m_fBaseDispersionedBulletsSpeed =
        READ_IF_EXISTS(pSettings, r_float, section, "base_dispersioned_bullets_speed", m_fStartBulletSpeed);

    if (pSettings->line_exist(section, "fire_modes"))
    {
        m_bHasDifferentFireModes = true;
        shared_str FireModesList = pSettings->r_string(section, "fire_modes");
        int ModesCount = _GetItemCount(FireModesList.c_str());
        m_aFireModes.clear();

        for (int i = 0; i < ModesCount; i++)
        {
            string16 sItem;
            _GetItem(FireModesList.c_str(), i, sItem);
            m_aFireModes.push_back((s8)atoi(sItem));
        }

        m_iCurFireMode = ModesCount - 1;
        m_iPrefferedFireMode = READ_IF_EXISTS(pSettings, r_s16, section, "preffered_fire_mode", -1);
    }
    else
    {
        m_bHasDifferentFireModes = false;
    }
    LoadSilencerKoeffs();
}

void CWeaponMagazined::FireStart()
{
    VRSyncInternal();
    if (!VRCanFire()) { OnEmptyClick(); return; }
    if (!IsMisfire())
    {
        if (IsValid())
        {
            if (!IsWorking() || AllowFireWhileWorking())
            {
                if (GetState() == eReload)
                    return;
                if (GetState() == eShowing)
                    return;
                if (GetState() == eHiding)
                    return;
                if (GetState() == eMisfire)
                    return;

                inherited::FireStart();

                if (iAmmoElapsed == 0)
                    OnMagazineEmpty();
                else
                {
                    R_ASSERT(H_Parent());
                    SwitchState(eFire);
                }
            }
        }
        else
        {
            if (eReload != GetState())
                OnMagazineEmpty();
        }
    }
    else // misfire
    {
        // Alundaio
        if (const auto object = smart_cast<CGameObject*>(H_Parent()))
        {
            object->callback(GameObject::eOnWeaponJammed)(object->lua_game_object(), this->lua_game_object());
        }

        if (smart_cast<CActor*>(this->H_Parent()) && (Level().CurrentViewEntity() == H_Parent()))
            CurrentGameUI()->AddCustomStatic("gun_jammed", true);

        OnEmptyClick();
    }
}

void CWeaponMagazined::FireEnd()
{
    inherited::FireEnd();

    // XXX: disable autoreload via console
    CActor* actor = smart_cast<CActor*>(H_Parent());
    if (m_pInventory && !iAmmoElapsed && actor && GetState() != eReload && !strstr(Core.Params,"-copvr"))
        Reload();
}

void CWeaponMagazined::Reload()
{
    inherited::Reload();
    TryReload();
}

bool CWeaponMagazined::TryReload()
{
    // Detachable magazines can only load through the physical insertion API.
    // Keep the inventory-selected next ammo type for that insertion.
    if (VRPhysicalMagazine()||VRInternalKind()!=0) return false;
    if (m_pInventory)
    {
        if (IsGameTypeSingle() && ParentIsActor())
        {
            int AC = GetSuitableAmmoTotal();
            Actor()->callback(GameObject::eWeaponNoAmmoAvailable)(lua_game_object(), AC);
        }

        const u8 preferred=(strstr(Core.Params,"-copvr")&&m_set_next_ammoType_on_reload<m_ammoTypes.size())?
            m_set_next_ammoType_on_reload:m_ammoType;
        m_pCurrentAmmo = smart_cast<CWeaponAmmo*>(m_pInventory->GetAny(m_ammoTypes[preferred].c_str()));

        if (IsMisfire() && iAmmoElapsed)
        {
            SetPending(true);
            SwitchState(eReload);
            return true;
        }

        if (m_pCurrentAmmo || unlimited_ammo())
        {
            SetPending(true);
            SwitchState(eReload);
            return true;
        }
        else if(!strstr(Core.Params,"-copvr"))
            for (u8 i = 0; i < u8(m_ammoTypes.size()); ++i)
            {
                m_pCurrentAmmo = smart_cast<CWeaponAmmo*>(m_pInventory->GetAny(m_ammoTypes[i].c_str()));
                if (m_pCurrentAmmo)
                {
                    m_set_next_ammoType_on_reload = i;
                    SetPending(true);
                    SwitchState(eReload);
                    return true;
                }
            }
    }

    if (GetState() != eIdle)
        SwitchState(eIdle);

    return false;
}

bool CWeaponMagazined::IsAmmoAvailable()
{
    if (smart_cast<CWeaponAmmo*>(m_pInventory->GetAny(m_ammoTypes[m_ammoType].c_str())))
        return (true);
    else
        for (u32 i = 0; i < m_ammoTypes.size(); ++i)
            if (smart_cast<CWeaponAmmo*>(m_pInventory->GetAny(m_ammoTypes[i].c_str())))
                return (true);
    return (false);
}

void CWeaponMagazined::OnMagazineEmpty()
{
    if (IsGameTypeSingle() && ParentIsActor())
    {
        int AC = GetSuitableAmmoTotal();
        Actor()->callback(GameObject::eOnWeaponMagazineEmpty)(lua_game_object(), AC);
    }

    if (GetState() == eIdle)
    {
        OnEmptyClick();
        return;
    }

    if (GetNextState() != eMagEmpty && GetNextState() != eReload)
    {
        SwitchState(eMagEmpty);
    }

    inherited::OnMagazineEmpty();
}

void CWeaponMagazined::UnloadMagazine(bool spawn_ammo)
{
    xr_map<LPCSTR, u16> l_ammo;

    while (!m_magazine.empty())
    {
        CCartridge& l_cartridge = m_magazine.back();
        xr_map<LPCSTR, u16>::iterator l_it;
        for (l_it = l_ammo.begin(); l_ammo.end() != l_it; ++l_it)
        {
            if (!xr_strcmp(l_cartridge.m_ammoSect.c_str(), l_it->first))
            {
                ++(l_it->second);
                break;
            }
        }

        if (l_it == l_ammo.end())
            l_ammo[l_cartridge.m_ammoSect.c_str()] = 1;
        m_magazine.pop_back();
        --iAmmoElapsed;
    }

    VERIFY((u32)iAmmoElapsed == m_magazine.size());

    if (IsGameTypeSingle() && ParentIsActor())
    {
        int AC = GetSuitableAmmoTotal();
        Actor()->callback(GameObject::eOnWeaponMagazineEmpty)(lua_game_object(), AC);
    }

    if((VRInternalKind()==2||VRInternalKind()==5)&&m_vrInternal.initialized)m_vrInternal.live=0;
    if (!spawn_ammo)
        return;

    xr_map<LPCSTR, u16>::iterator l_it;
    for (l_it = l_ammo.begin(); l_ammo.end() != l_it; ++l_it)
    {
        if (m_pInventory)
        {
            CWeaponAmmo* l_pA = smart_cast<CWeaponAmmo*>(m_pInventory->GetAny(l_it->first));
            if (l_pA)
            {
                u16 l_free = l_pA->m_boxSize - l_pA->m_boxCurr;
                l_pA->m_boxCurr = l_pA->m_boxCurr + (l_free < l_it->second ? l_free : l_it->second);
                l_it->second = l_it->second - (l_free < l_it->second ? l_free : l_it->second);
            }
        }
        if (l_it->second && !unlimited_ammo())
            SpawnAmmo(l_it->second, l_it->first);
    }
}

void CWeaponMagazined::ReloadMagazine()
{
    m_BriefInfo_CalcFrame = 0;

    //устранить осечку при перезарядке
    if (IsMisfire())
        bMisfire = false;

    if (!m_bLockType)
    {
        m_pCurrentAmmo = nullptr;
    }

    if (!m_pInventory)
        return;

    if (m_set_next_ammoType_on_reload != undefined_ammo_type)
    {
        m_ammoType = m_set_next_ammoType_on_reload;
        m_set_next_ammoType_on_reload = undefined_ammo_type;
    }

    if (!unlimited_ammo())
    {
        if (m_ammoTypes.size() <= m_ammoType)
            return;

        LPCSTR tmp_sect_name = m_ammoTypes[m_ammoType].c_str();

        if (!tmp_sect_name)
            return;

        //попытаться найти в инвентаре патроны текущего типа
        m_pCurrentAmmo = smart_cast<CWeaponAmmo*>(m_pInventory->GetAny(tmp_sect_name));

        if (!m_pCurrentAmmo && !m_bLockType && !strstr(Core.Params,"-copvr"))
        {
            for (u8 i = 0; i < u8(m_ammoTypes.size()); ++i)
            {
                //проверить патроны всех подходящих типов
                m_pCurrentAmmo = smart_cast<CWeaponAmmo*>(m_pInventory->GetAny(m_ammoTypes[i].c_str()));
                if (m_pCurrentAmmo)
                {
                    m_ammoType = i;
                    break;
                }
            }
        }
    }

    //нет патронов для перезарядки
    if (!m_pCurrentAmmo && !unlimited_ammo())
        return;

    //разрядить магазин, если загружаем патронами другого типа
    if (!m_bLockType && !m_magazine.empty() &&
        (!m_pCurrentAmmo || xr_strcmp(m_pCurrentAmmo->cNameSect(), m_magazine.back().m_ammoSect.c_str())))
        UnloadMagazine();

    VERIFY((u32)iAmmoElapsed == m_magazine.size());

    if (m_DefaultCartridge.m_LocalAmmoType != m_ammoType)
        m_DefaultCartridge.Load(m_ammoTypes[m_ammoType].c_str(), m_ammoType);
    CCartridge l_cartridge = m_DefaultCartridge;
    while (iAmmoElapsed < iMagazineSize)
    {
        if (!unlimited_ammo())
        {
            if (!m_pCurrentAmmo->Get(l_cartridge))
                break;
        }
        ++iAmmoElapsed;
        l_cartridge.m_LocalAmmoType = m_ammoType;
        m_magazine.push_back(l_cartridge);
    }

    VERIFY((u32)iAmmoElapsed == m_magazine.size());

    //выкинуть коробку патронов, если она пустая
    if (m_pCurrentAmmo && !m_pCurrentAmmo->m_boxCurr && OnServer())
        m_pCurrentAmmo->SetDropManual(true);

    if (iMagazineSize > iAmmoElapsed)
    {
        m_bLockType = true;
        ReloadMagazine();
        m_bLockType = false;
    }

    VERIFY((u32)iAmmoElapsed == m_magazine.size());
}

void CWeaponMagazined::OnStateSwitch(u32 S, u32 oldState)
{
    inherited::OnStateSwitch(S, oldState);
    CInventoryOwner* owner = smart_cast<CInventoryOwner*>(this->H_Parent());
    switch (S)
    {
    case eIdle: switch2_Idle(); break;
    case eFire: switch2_Fire(); break;
    case eMisfire:
        if (smart_cast<CActor*>(this->H_Parent()) && (Level().CurrentViewEntity() == H_Parent()))
            CurrentGameUI()->AddCustomStatic("gun_jammed", true);
        break;
    case eMagEmpty: switch2_Empty(); break;
    case eReload:
        if (owner)
            m_sounds_enabled = owner->CanPlayShHdRldSounds();
        switch2_Reload();
        break;
    case eShowing:
        if (owner)
            m_sounds_enabled = owner->CanPlayShHdRldSounds();
        switch2_Showing();
        break;
    case eHiding:
        if (owner)
            m_sounds_enabled = owner->CanPlayShHdRldSounds();
        if (oldState != eHiding)
            switch2_Hiding();
        break;
    case eHidden: switch2_Hidden(); break;
    }
}

void CWeaponMagazined::UpdateCL()
{
    inherited::UpdateCL();
    const Fvector soundPosition=HudItemData()?HudItemData()->m_item_transform.c:Position();
    for(auto& sound:m_vrMechanical) if(sound._feedback()) sound.set_position(soundPosition);
    float dt = Device.fTimeDelta;

    //когда происходит апдейт состояния оружия
    //ничего другого не делать
    if (GetNextState() == GetState())
    {
        switch (GetState())
        {
        case eShowing:
        case eHiding:
        case eReload:
        case eIdle:
        {
            fShotTimeCounter -= dt;
            clamp(fShotTimeCounter, 0.0f, flt_max);
        }
        break;
        case eFire: { state_Fire(dt);
        }
        break;
        case eMisfire: state_Misfire(dt); break;
        case eMagEmpty: state_MagEmpty(dt); break;
        case eHidden: break;
        }
    }

    UpdateSounds();
}

void CWeaponMagazined::UpdateSounds()
{
    if (Device.dwFrame == dwUpdateSounds_Frame)
        return;

    dwUpdateSounds_Frame = Device.dwFrame;

    Fvector P = get_LastFP();
    m_sounds.SetPosition("sndShow", P);
    m_sounds.SetPosition("sndHide", P);
    //. nah	m_sounds.SetPosition("sndShot", P);
    m_sounds.SetPosition("sndReload", P);

    if (m_sounds.FindSoundItem("sndReloadEmpty", false))
        m_sounds.SetPosition("sndReloadEmpty", P);

    //. nah	m_sounds.SetPosition("sndEmptyClick", P);
}

void CWeaponMagazined::state_Fire(float dt)
{
    if(!VRCanFire()) { bWorking=false;m_bFireSingleShot=false;SwitchState(eIdle);return; }
    if (iAmmoElapsed > 0)
    {
        VERIFY(fOneShotTime > 0.f);

        Fvector p1, d;
        p1.set(get_LastFP());
        d.set(get_LastFD());

        if (!H_Parent())
            return;
        if (smart_cast<CMPPlayersBag*>(H_Parent()) != nullptr)
        {
            Msg("! WARNING: state_Fire of object [%d][%s] while parent is CMPPlayerBag...", ID(), cNameSect().c_str());
            return;
        }

        CInventoryOwner* io = smart_cast<CInventoryOwner*>(H_Parent());
        if (nullptr == io->inventory().ActiveItem()&&!copvr_game::isExtraWeapon(this))
        {
            Log("current_state", GetState());
            Log("next_state", GetNextState());
            Log("item_sect", cNameSect().c_str());
            Log("H_Parent", H_Parent()->cNameSect().c_str());
            StopShooting();
            return; //Alundaio: This is not supposed to happen but it does. GSC was aware but why no return here? Known to cause crash on game load if NPC immediately enters combat.
        }

        CEntity* E = smart_cast<CEntity*>(H_Parent());
        E->g_fireParams(this, p1, d);

        if (!E->g_stateFire())
            StopShooting();

        if (m_iShotNum == 0)
        {
            m_vStartPos = p1;
            m_vStartDir = d;
        };

        VERIFY(!m_magazine.empty());

        while (!m_magazine.empty() && fShotTimeCounter < 0 && (IsWorking() || m_bFireSingleShot) &&
            (m_iQueueSize < 0 || m_iShotNum < m_iQueueSize))
        {
            if (CheckForMisfire())
            {
                StopShooting();
                return;
            }

            m_bFireSingleShot = false;

            //Alundaio: Use fModeShotTime instead of fOneShotTime if current fire mode is 2-shot burst
            //Alundaio: Cycle down RPM after two shots; used for Abakan/AN-94
            if (GetCurrentFireMode() == 2 || (bCycleDown == true && m_iShotNum <= 1))
                fShotTimeCounter = fModeShotTime;
            else
                fShotTimeCounter = fOneShotTime;
            //Alundaio: END

            ++m_iShotNum;

            OnShot();

            if (m_iShotNum > m_iBaseDispersionedBulletsCount)
                FireTrace(p1, d);
            else
                FireTrace(m_vStartPos, m_vStartDir);
        }

        if (m_iShotNum == m_iQueueSize)
            m_bStopedAfterQueueFired = true;

        UpdateSounds();
    }

    if (fShotTimeCounter < 0)
    {
        /*
                if(bDebug && H_Parent() && (H_Parent()->ID() != Actor()->ID()))
                {
                    Msg("stop shooting w=[%s] magsize=[%d] sshot=[%s] qsize=[%d] shotnum=[%d]",
                            IsWorking()?"true":"false",
                            m_magazine.size(),
                            m_bFireSingleShot?"true":"false",
                            m_iQueueSize,
                            m_iShotNum);
                }
        */
        if (iAmmoElapsed == 0)
            OnMagazineEmpty();

        if (m_dwMotionCurrTm >= m_dwMotionEndTm)
            StopShooting();
    }
    else
    {
        fShotTimeCounter -= dt;
    }
}

void CWeaponMagazined::state_Misfire(float dt)
{
    OnEmptyClick();
    if(strstr(Core.Params,"-copvr")&&ParentIsActor()) m_vrJamAnimation=1;
    SwitchState(eIdle);

    bMisfire = true;

    UpdateSounds();
}

void CWeaponMagazined::state_MagEmpty(float dt) {}
void CWeaponMagazined::SetDefaults() { CWeapon::SetDefaults(); }
void CWeaponMagazined::OnShot()
{
    if(copvr_game::isExtraWeapon(this)) copvr_game::pulse(copvr_game::extraWeapon().side,.4f,30);
    // Sound
    //Alundaio: LAYERED_SND_SHOOT
    m_layered_sounds.PlaySound(m_sSndShotCurrent.c_str(), get_LastFP(), H_Root(), !!GetHUDmode(), false, (u8)-1);
    //-Alundaio

    // Camera
    AddShotEffector();

    // Animation
    PlayAnimShoot();

    // Shell Drop
    Fvector vel;
    PHGetLinearVell(vel);
    if(VRInternalKind()!=1&&VRInternalKind()!=2) OnShellDrop(get_LastSP(), vel);

    // Огонь из ствола
    StartFlameParticles();

    //дым из ствола
    ForceUpdateFireParticles();
    StartSmokeParticles(get_LastFP(), vel);
}

void CWeaponMagazined::OnEmptyClick() { PlaySound("sndEmptyClick", get_LastFP()); }
void CWeaponMagazined::OnAnimationEnd(u32 state)
{
    switch (state)
    {
    case eFire:
        SwitchState(eIdle);
        break;
    case eReload:
        ReloadMagazine();
        SwitchState(eIdle);
        break; // End of reload animation
    case eHiding:
        SwitchState(eHidden);
        break; // End of Hide
    case eShowing:
        SwitchState(eIdle);
        break; // End of Show
    case eIdle:
        switch2_Idle();
        break; // Keep showing idle
    }
    inherited::OnAnimationEnd(state);
}

void CWeaponMagazined::switch2_Idle()
{
    m_iShotNum = 0;
    if (m_fOldBulletSpeed != 0.f)
        SetBulletSpeed(m_fOldBulletSpeed);

    SetPending(false);
    if(m_vrInternalFinish&&VRInternalKind()!=0) {
        m_vrInternalFinish=false;const auto profile=VRInternalProfile();auto ini=copvr_game::equipmentConfig();
        const char* motion=VRInternalKind()==3?"anm_reload":"anm_reload_2";
        if(isHUDAnimationExist(motion)) {
            if(auto hud=HudItemData())hud->m_copvrStartFraction=ini->r_float(profile,"finish_fraction");
            const u32 duration=PlayHUDMotion(motion,FALSE,this,eIdle);
            if(VRInternalKind()==2)m_vrInternalCockingUntil=Device.dwTimeGlobal+duration;
            SetPending(false);return;
        }
    }
    if(strstr(Core.Params,"-copvr")&&ParentIsActor()&&m_vrJamAnimation) {
        const bool clearing=m_vrJamAnimation==2;m_vrJamAnimation=0;
        const char* motion=clearing?WhichHUDAnimationExist("anm_reload_misfire_w_gl","anm_reload_misfire"):
            WhichHUDAnimationExist("anm_misfire","anm_jammed");
        if(motion) {
            PlayHUDMotion(motion,true,this,eIdle);SetPending(true);
            if(clearing&&m_sounds.FindSoundItem("sndReloadMisfire",false)) PlaySound("sndReloadMisfire",get_LastFP());
            return;
        }
    }
    PlayAnimIdle();
}

#ifdef DEBUG
#include "ai/stalker/ai_stalker.h"
#include "object_handler_planner.h"
#endif
void CWeaponMagazined::switch2_Fire()
{
    CInventoryOwner* io = smart_cast<CInventoryOwner*>(H_Parent());
    if (!io)
        return;

    CInventoryItem* ii = smart_cast<CInventoryItem*>(this);
    if (ii != io->inventory().ActiveItem()&&!copvr_game::isExtraWeapon(this))
    {
        Msg("~ WARNING: Not an active item, item %s, owner %s, active item %s",
            cName().c_str(), H_Parent()->cName().c_str(),
            io->inventory().ActiveItem() ? io->inventory().ActiveItem()->object().cName().c_str() : "no_active_item");
        return;
    }

#ifdef DEBUG
    if (ii != io->inventory().ActiveItem())
        Msg("! not an active item, item %s, owner %s, active item %s", cName().c_str(), H_Parent()->cName().c_str(),
            io->inventory().ActiveItem() ? io->inventory().ActiveItem()->object().cName().c_str() : "no_active_item");

    if (!(io && (ii == io->inventory().ActiveItem())))
    {
        if (const auto stalker = smart_cast<CAI_Stalker*>(H_Parent()))
        {
            stalker->planner().show();
            stalker->planner().show_current_world_state();
            stalker->planner().show_target_world_state();
        }
    }
#endif // DEBUG

    m_bStopedAfterQueueFired = false;
    m_bFireSingleShot = true;
    m_iShotNum = 0;

    if ((OnClient() || Level().IsDemoPlay()) && !IsWorking())
        FireStart();
}

void CWeaponMagazined::switch2_Empty()
{
    OnZoomOut();
    if(strstr(Core.Params,"-copvr")&&ParentIsActor()) {
        inherited::FireEnd(); SwitchState(eIdle); OnEmptyClick(); return;
    }

    if (!TryReload())
    {
        OnEmptyClick();
    }
    else
    {
        inherited::FireEnd();
    }
}
void CWeaponMagazined::PlayReloadSound()
{
    if (m_sounds_enabled)
    {
        if (bMisfire)
        {
            //TODO: make sure correct sound is loaded in CWeaponMagazined::Load(LPCSTR section)
            if (m_sounds.FindSoundItem("sndReloadMisfire", false))
                PlaySound("sndReloadMisfire", get_LastFP());
            else
                PlaySound("sndReload", get_LastFP());
        }
        else
        {
            if (iAmmoElapsed == 0)
            {
                if (m_sounds.FindSoundItem("sndReloadEmpty", false))
                    PlaySound("sndReloadEmpty", get_LastFP());
                else
                    PlaySound("sndReload", get_LastFP());
            }
            else
                PlaySound("sndReload", get_LastFP());
        }
    }
}

void CWeaponMagazined::switch2_Reload()
{
    CWeapon::FireEnd();

    const bool manual=m_vrManualReloadSound;m_vrManualReloadSound=false;
    if(manual) VRPlayMechanical(2);else PlayReloadSound();
    if (strstr(Core.Params, "-copvr") && ParentIsActor() && IsMisfire() &&
        WhichHUDAnimationExist("anm_reload_misfire_w_gl","anm_reload_misfire")) {
        PlayAnimReload();SetPending(true);return;
    }
    if (strstr(Core.Params, "-copvr") && ParentIsActor())
    {
        // VR reload actions own the weapon pose; no canned motion or callback timer.
        StopCurrentAnimWithoutCallback();
        ReloadMagazine();
        SetPending(false);
        SwitchState(eIdle);
        return;
    }
    PlayAnimReload();
    SetPending(true);
}
void CWeaponMagazined::switch2_Hiding()
{
    OnZoomOut();
    CWeapon::FireEnd();

    if (m_sounds_enabled)
        PlaySound("sndHide", get_LastFP());

    if(strstr(Core.Params,"-copvr")&&ParentIsActor()) {
        StopCurrentAnimWithoutCallback(); SetPending(false);
        SwitchState(eHidden); return;
    }

    PlayAnimHide();
    SetPending(true);
}

void CWeaponMagazined::switch2_Hidden()
{
    CWeapon::FireEnd();

    StopCurrentAnimWithoutCallback();

    signal_HideComplete();
    RemoveShotEffector();
}
void CWeaponMagazined::switch2_Showing()
{
    if (m_sounds_enabled)
        PlaySound("sndShow", get_LastFP());

    if(strstr(Core.Params,"-copvr")&&ParentIsActor()) {
        StopCurrentAnimWithoutCallback(); SetPending(false);
        SwitchState(eIdle); return;
    }

    SetPending(true);
    PlayAnimShow();
}

bool CWeaponMagazined::Action(u16 cmd, u32 flags)
{
    if (inherited::Action(cmd, flags))
        return true;

    //если оружие чем-то занято, то ничего не делать
    if (IsPending())
        return false;

    switch (cmd)
    {
    case kWPN_RELOAD:
    {
        if (flags & CMD_START)
            if (iAmmoElapsed < iMagazineSize || IsMisfire())
                Reload();
    }
        return true;
    case kWPN_FIREMODE_PREV:
    {
        if (flags & CMD_START)
        {
            OnPrevFireMode();
            return true;
        };
    }
    break;
    case kWPN_FIREMODE_NEXT:
    {
        if (flags & CMD_START)
        {
            OnNextFireMode();
            return true;
        };
    }
    break;
    }
    return false;
}

bool CWeaponMagazined::CanAttach(PIItem pIItem)
{
    CScope* pScope = smart_cast<CScope*>(pIItem);
    CSilencer* pSilencer = smart_cast<CSilencer*>(pIItem);
    CGrenadeLauncher* pGrenadeLauncher = smart_cast<CGrenadeLauncher*>(pIItem);

    if (pScope && m_eScopeStatus == ALife::eAddonAttachable &&
        (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonScope) == 0 /*&&
                (m_scopes[cur_scope]->m_sScopeName == pIItem->object().cNameSect())*/)
    {
        auto it = m_scopes.begin();
        for (; it != m_scopes.end(); ++it)
        {
            if (pSettings->r_string((*it), "scope_name") == pIItem->object().cNameSect())
                return true;
        }
        return false;
    }
    else if (pSilencer && m_eSilencerStatus == ALife::eAddonAttachable &&
        (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonSilencer) == 0 &&
        (m_sSilencerName == pIItem->object().cNameSect()))
        return true;
    else if (pGrenadeLauncher && m_eGrenadeLauncherStatus == ALife::eAddonAttachable &&
        (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonGrenadeLauncher) == 0 &&
        (m_sGrenadeLauncherName == pIItem->object().cNameSect()))
        return true;
    else
        return inherited::CanAttach(pIItem);
}

bool CWeaponMagazined::CanDetach(const char* item_section_name)
{
    if (m_eScopeStatus == ALife::eAddonAttachable &&
        0 != (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonScope)) /* &&
           (m_scopes[cur_scope]->m_sScopeName	== item_section_name))*/
    {
        auto it = m_scopes.begin();
        for (; it != m_scopes.end(); ++it)
        {
            if (pSettings->r_string((*it), "scope_name") == item_section_name)
                return true;
        }
        return false;
    }
    //	   return true;
    else if (m_eSilencerStatus == ALife::eAddonAttachable &&
        0 != (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonSilencer) && (m_sSilencerName == item_section_name))
        return true;
    else if (m_eGrenadeLauncherStatus == ALife::eAddonAttachable &&
        0 != (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonGrenadeLauncher) &&
        (m_sGrenadeLauncherName == item_section_name))
        return true;
    else
        return inherited::CanDetach(item_section_name);
}

bool CWeaponMagazined::Attach(PIItem pIItem, bool b_send_event)
{
    bool result = false;

    CScope* pScope = smart_cast<CScope*>(pIItem);
    CSilencer* pSilencer = smart_cast<CSilencer*>(pIItem);
    CGrenadeLauncher* pGrenadeLauncher = smart_cast<CGrenadeLauncher*>(pIItem);

    if (pScope && m_eScopeStatus == ALife::eAddonAttachable &&
        (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonScope) == 0 /*&&
       (m_scopes[cur_scope]->m_sScopeName == pIItem->object().cNameSect())*/)
    {
        auto it = m_scopes.begin();
        for (; it != m_scopes.end(); ++it)
        {
            if (pSettings->r_string((*it), "scope_name") == pIItem->object().cNameSect())
                m_cur_scope = u8(it - m_scopes.begin());
        }
        m_flagsAddOnState |= CSE_ALifeItemWeapon::eWeaponAddonScope;
        result = true;
    }
    else if (pSilencer && m_eSilencerStatus == ALife::eAddonAttachable &&
        (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonSilencer) == 0 &&
        (m_sSilencerName == pIItem->object().cNameSect()))
    {
        m_flagsAddOnState |= CSE_ALifeItemWeapon::eWeaponAddonSilencer;
        result = true;
    }
    else if (pGrenadeLauncher && m_eGrenadeLauncherStatus == ALife::eAddonAttachable &&
        (m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonGrenadeLauncher) == 0 &&
        (m_sGrenadeLauncherName == pIItem->object().cNameSect()))
    {
        m_flagsAddOnState |= CSE_ALifeItemWeapon::eWeaponAddonGrenadeLauncher;
        result = true;
    }

    if (result)
    {
        if (b_send_event && OnServer())
        {
            //уничтожить подсоединенную вещь из инвентаря
            //.			pIItem->Drop					();
            pIItem->object().DestroyObject();
        };

        UpdateAddonsVisibility();
        InitAddons();

        return true;
    }
    else
        return inherited::Attach(pIItem, b_send_event);
}

bool CWeaponMagazined::DetachScope(const char* item_section_name, bool b_spawn_item)
{
    bool detached = false;
    auto it = m_scopes.begin();
    for (; it != m_scopes.end(); ++it)
    {
        LPCSTR iter_scope_name = pSettings->r_string((*it), "scope_name");
        if (!xr_strcmp(iter_scope_name, item_section_name))
        {
            m_cur_scope = 0;
            detached = true;
        }
    }
    return detached;
}

bool CWeaponMagazined::Detach(const char* item_section_name, bool b_spawn_item)
{
    if (m_eScopeStatus == ALife::eAddonAttachable && DetachScope(item_section_name, b_spawn_item))
    {
        if ((m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonScope) == 0)
        {
            Msg("ERROR: scope addon already detached.");
            return true;
        }
        m_flagsAddOnState &= ~CSE_ALifeItemWeapon::eWeaponAddonScope;

        UpdateAddonsVisibility();
        InitAddons();

        return CInventoryItemObject::Detach(item_section_name, b_spawn_item);
    }
    else if (m_eSilencerStatus == ALife::eAddonAttachable && (m_sSilencerName == item_section_name))
    {
        if ((m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonSilencer) == 0)
        {
            Msg("ERROR: silencer addon already detached.");
            return true;
        }
        m_flagsAddOnState &= ~CSE_ALifeItemWeapon::eWeaponAddonSilencer;

        UpdateAddonsVisibility();
        InitAddons();
        return CInventoryItemObject::Detach(item_section_name, b_spawn_item);
    }
    else if (m_eGrenadeLauncherStatus == ALife::eAddonAttachable && (m_sGrenadeLauncherName == item_section_name))
    {
        if ((m_flagsAddOnState & CSE_ALifeItemWeapon::eWeaponAddonGrenadeLauncher) == 0)
        {
            Msg("ERROR: grenade launcher addon already detached.");
            return true;
        }
        m_flagsAddOnState &= ~CSE_ALifeItemWeapon::eWeaponAddonGrenadeLauncher;

        UpdateAddonsVisibility();
        InitAddons();
        return CInventoryItemObject::Detach(item_section_name, b_spawn_item);
    }
    else
        return inherited::Detach(item_section_name, b_spawn_item);
    ;
}
/*
void CWeaponMagazined::LoadAddons()
{
    m_zoom_params.m_fIronSightZoomFactor = READ_IF_EXISTS( pSettings, r_float, cNameSect(), "ironsight_zoom_factor",
50.0f );

}
*/
void CWeaponMagazined::InitAddons()
{
    m_zoom_params.m_fIronSightZoomFactor =
        READ_IF_EXISTS(pSettings, r_float, cNameSect(), "ironsight_zoom_factor", 50.0f);
    if (IsScopeAttached())
    {
        shared_str scope_tex_name;
        if (m_eScopeStatus == ALife::eAddonAttachable)
        {
            // m_scopes[cur_scope]->m_sScopeName = pSettings->r_string(cNameSect(), "scope_name");
            // m_scopes[cur_scope]->m_iScopeX	 = pSettings->r_s32(cNameSect(),"scope_x");
            // m_scopes[cur_scope]->m_iScopeY	 = pSettings->r_s32(cNameSect(),"scope_y");

            scope_tex_name = pSettings->r_string(GetScopeName(), "scope_texture");
            m_zoom_params.m_fScopeZoomFactor = pSettings->r_float(GetScopeName(), "scope_zoom_factor");
            m_zoom_params.m_sUseZoomPostprocess =
                READ_IF_EXISTS(pSettings, r_string, GetScopeName(), "scope_nightvision", 0);
            m_zoom_params.m_bUseDynamicZoom =
                READ_IF_EXISTS(pSettings, r_bool, GetScopeName(), "scope_dynamic_zoom", false);
            m_zoom_params.m_sUseBinocularVision =
                READ_IF_EXISTS(pSettings, r_string, GetScopeName(), "scope_alive_detector", 0);
            m_fRTZoomFactor = m_zoom_params.m_fScopeZoomFactor;
            if (m_UIScope)
            {
                xr_delete(m_UIScope);
            }

            if (!GEnv.isDedicatedServer)
            {
                m_UIScope = xr_new<CUIWindow>("Scope UI");
                LoadScope(scope_tex_name);
            }
        }
    }
    else
    {
        if (m_UIScope)
        {
            xr_delete(m_UIScope);
        }

        if (IsZoomEnabled())
        {
            m_zoom_params.m_fIronSightZoomFactor = pSettings->r_float(cNameSect(), "scope_zoom_factor");
        }
    }

    const bool silencer = IsSilencerAttached();

    if (silencer && m_layered_sounds.FindSoundItem("sndSilencerShot", false))
    {
        m_sFlameParticlesCurrent = m_sSilencerFlameParticles;
        m_sSmokeParticlesCurrent = m_sSilencerSmokeParticles;
        m_sSndShotCurrent = "sndSilencerShot";

        //подсветка от выстрела
        LoadLights(cNameSect().c_str(), "silencer_");
    }
    else
    {
        m_sFlameParticlesCurrent = m_sFlameParticles;
        m_sSmokeParticlesCurrent = m_sSmokeParticles;
        m_sSndShotCurrent = "sndShot";

        //подсветка от выстрела
        LoadLights(cNameSect().c_str(), "");
    }

    if (silencer)
        ApplySilencerKoeffs();
    else
        ResetSilencerKoeffs();

    inherited::InitAddons();
}

void CWeaponMagazined::LoadSilencerKoeffs()
{
    if (m_eSilencerStatus == ALife::eAddonAttachable)
    {
        LPCSTR sect = m_sSilencerName.c_str();
        m_silencer_koef.hit_power = READ_IF_EXISTS(pSettings, r_float, sect, "bullet_hit_power_k", 1.0f);
        m_silencer_koef.hit_impulse = READ_IF_EXISTS(pSettings, r_float, sect, "bullet_hit_impulse_k", 1.0f);
        m_silencer_koef.bullet_speed = READ_IF_EXISTS(pSettings, r_float, sect, "bullet_speed_k", 1.0f);
        m_silencer_koef.fire_dispersion = READ_IF_EXISTS(pSettings, r_float, sect, "fire_dispersion_base_k", 1.0f);
        m_silencer_koef.cam_dispersion = READ_IF_EXISTS(pSettings, r_float, sect, "cam_dispersion_k", 1.0f);
        m_silencer_koef.cam_disper_inc = READ_IF_EXISTS(pSettings, r_float, sect, "cam_dispersion_inc_k", 1.0f);
    }

    clamp(m_silencer_koef.hit_power, 0.0f, 1.0f);
    clamp(m_silencer_koef.hit_impulse, 0.0f, 1.0f);
    clamp(m_silencer_koef.bullet_speed, 0.0f, 1.0f);
    clamp(m_silencer_koef.fire_dispersion, 0.0f, 3.0f);
    clamp(m_silencer_koef.cam_dispersion, 0.0f, 1.0f);
    clamp(m_silencer_koef.cam_disper_inc, 0.0f, 1.0f);
}

void CWeaponMagazined::ApplySilencerKoeffs() { cur_silencer_koef = m_silencer_koef; }
void CWeaponMagazined::ResetSilencerKoeffs() { cur_silencer_koef.Reset(); }
void CWeaponMagazined::PlayAnimShow()
{
    VERIFY(GetState() == eShowing);
    PlayHUDMotion("anm_show", "anim_draw", false, this, GetState());
}

void CWeaponMagazined::PlayAnimHide()
{
    VERIFY(GetState() == eHiding);
    PlayHUDMotion("anm_hide", "anim_holster", true, this, GetState());
}

void CWeaponMagazined::PlayAnimReload()
{
    const auto state = GetState();
    VERIFY(state == eReload);
    if (bMisfire)
    {
        if (cpcstr anim_name = WhichHUDAnimationExist("anm_reload_misfire", "anim_reload_misfire"))
            PlayHUDMotion(anim_name, true, this, state);
        else
            PlayHUDMotion("anm_reload", "anim_reload", true, this, state);
    }
    else
    {
        if (cpcstr anim_name = iAmmoElapsed == 0 ? WhichHUDAnimationExist("anm_reload_empty", "anim_reload_empty") : nullptr)
            PlayHUDMotion(anim_name, true, this, state);
        else
            PlayHUDMotion("anm_reload", "anim_reload", true, this, state);
    }
}

void CWeaponMagazined::PlayAnimAim() { PlayHUDMotion("anm_idle_aim", "anim_idle_aim", true, nullptr, GetState()); }
void CWeaponMagazined::PlayAnimIdle()
{
    if (GetState() != eIdle)
        return;
    if (IsZoomed())
    {
        PlayAnimAim();
    }
    else
        inherited::PlayAnimIdle();
}

void CWeaponMagazined::PlayAnimShoot()
{
    VERIFY(GetState() == eFire);
    PlayHUDMotion("anm_shots", "anim_shoot", false, this, GetState());
}

void CWeaponMagazined::OnZoomIn()
{
    inherited::OnZoomIn();

    if (GetState() == eIdle)
        PlayAnimIdle();

    // Alundaio
    if (const auto object = smart_cast<CGameObject*>(H_Parent()))
    {
        object->callback(GameObject::eOnWeaponZoomIn)(object->lua_game_object(), this->lua_game_object());
    }

    if (CActor* pActor = smart_cast<CActor*>(H_Parent()))
    {
        CEffectorZoomInertion* S = smart_cast<CEffectorZoomInertion*>(pActor->Cameras().GetCamEffector(eCEZoom));
        if (!S)
        {
            S = (CEffectorZoomInertion*)pActor->Cameras().AddCamEffector(xr_new<CEffectorZoomInertion>());
            S->Init(this);
        };
        S->SetRndSeed(pActor->GetZoomRndSeed());
        R_ASSERT(S);
    }
}
void CWeaponMagazined::OnZoomOut()
{
    if (!IsZoomed())
        return;

    inherited::OnZoomOut();

    if (GetState() == eIdle)
        PlayAnimIdle();

    //Alundaio
    if (const auto object = smart_cast<CGameObject*>(H_Parent()))
    {
        object->callback(GameObject::eOnWeaponZoomOut)(object->lua_game_object(), this->lua_game_object());
    }

    if (CActor* pActor = smart_cast<CActor*>(H_Parent()))
        pActor->Cameras().RemoveCamEffector(eCEZoom);
}

//переключение режимов стрельбы одиночными и очередями
bool CWeaponMagazined::SwitchMode()
{
    if (eIdle != GetState() || IsPending())
        return false;

    if (SingleShotMode())
        m_iQueueSize = WEAPON_ININITE_QUEUE;
    else
        m_iQueueSize = 1;

    PlaySound("sndEmptyClick", get_LastFP());

    return true;
}

void CWeaponMagazined::OnNextFireMode()
{
    if (!m_bHasDifferentFireModes)
        return;
    if (GetState() != eIdle)
        return;
    m_iCurFireMode = (m_iCurFireMode + 1 + m_aFireModes.size()) % m_aFireModes.size();
    SetQueueSize(GetCurrentFireMode());
};

void CWeaponMagazined::OnPrevFireMode()
{
    if (!m_bHasDifferentFireModes)
        return;
    if (GetState() != eIdle)
        return;
    m_iCurFireMode = (m_iCurFireMode - 1 + m_aFireModes.size()) % m_aFireModes.size();
    SetQueueSize(GetCurrentFireMode());
};

void CWeaponMagazined::OnH_A_Chield()
{
    if (m_bHasDifferentFireModes)
    {
        CActor* actor = smart_cast<CActor*>(H_Parent());
        if (!actor)
            SetQueueSize(-1);
        else
            SetQueueSize(GetCurrentFireMode());
    };
    inherited::OnH_A_Chield();
};

void CWeaponMagazined::SetQueueSize(int size) { m_iQueueSize = size; };
float CWeaponMagazined::GetWeaponDeterioration()
{
    // modified by Peacemaker [17.10.08]
    //	if (!m_bHasDifferentFireModes || m_iPrefferedFireMode == -1 || u32(GetCurrentFireMode()) <=
    // u32(m_iPrefferedFireMode))
    //		return inherited::GetWeaponDeterioration();
    //	return m_iShotNum*conditionDecreasePerShot;
    return (m_iShotNum == 1) ? conditionDecreasePerShot : conditionDecreasePerQueueShot;
};

void CWeaponMagazined::save(NET_Packet& output_packet)
{
    inherited::save(output_packet);
    save_data(m_iQueueSize, output_packet);
    save_data(m_iShotNum, output_packet);
    save_data(m_iCurFireMode, output_packet);
    output_packet.w_u32(0x314d5652); // RVM1: optional, old saves have no marker.
    output_packet.w_u8((m_vrMagazine.present?1:0)|(m_vrMagazine.needsChamber?2:0)|(m_vrMagazine.slideLocked?4:0));
    VRSyncInternal();output_packet.w_u32(0x31495652);
    output_packet.w_u8((m_vrInternal.initialized?1:0)|(m_vrInternal.needsPump?2:0)|(m_vrInternal.rearReached?4:0)|u8((m_vrInternal.cursor%6)<<3));
    output_packet.w_u8(u8(m_vrInternal.live));output_packet.w_u8(u8(m_vrInternal.spent));
    output_packet.w_u8(m_vrChamberAmmo[0]);output_packet.w_u8(m_vrChamberAmmo[1]);
    output_packet.w_float(m_vrInternal.pump);output_packet.w_float(m_vrInternal.angle);
}

void CWeaponMagazined::load(IReader& input_packet)
{
    inherited::load(input_packet);
    load_data(m_iQueueSize, input_packet);
    SetQueueSize(m_iQueueSize);
    load_data(m_iShotNum, input_packet);
    load_data(m_iCurFireMode, input_packet);
    m_vrMagazine = copvr::MagazineReload{};m_vrJamAnimation=0;m_vrManualReloadSound=false;
    const auto position=input_packet.tell();
    if(input_packet.elapsed()>=5 && input_packet.r_u32()==0x314d5652) {
        const u8 flags=input_packet.r_u8();
        m_vrMagazine.present=!!(flags&1); m_vrMagazine.needsChamber=!!(flags&2); m_vrMagazine.slideLocked=!!(flags&4);
    } else input_packet.seek(position);
    if(iAmmoElapsed<=0) m_vrMagazine.needsChamber=true;
    m_vrInternal=copvr::InternalReload{};m_vrInternalFinish=false;m_vrInternalCockingUntil=0;m_vrRestoreChambers=true;
    const auto internalPosition=input_packet.tell();
    if(input_packet.elapsed()>=17&&input_packet.r_u32()==0x31495652) {
        const u8 flags=input_packet.r_u8();m_vrInternal.initialized=!!(flags&1);m_vrInternal.needsPump=!!(flags&2);m_vrInternal.rearReached=!!(flags&4);m_vrInternal.cursor=((flags>>3)&7)%6;
        m_vrInternal.live=input_packet.r_u8()&63;m_vrInternal.spent=input_packet.r_u8()&3;
        m_vrChamberAmmo[0]=input_packet.r_u8();m_vrChamberAmmo[1]=input_packet.r_u8();
        m_vrInternal.pump=_max(0.f,_min(1.f,input_packet.r_float()));m_vrInternal.angle=_max(0.f,_min(.7f,input_packet.r_float()));
    } else input_packet.seek(internalPosition);
}

void CWeaponMagazined::net_Export(NET_Packet& P)
{
    inherited::net_Export(P);

    P.w_u8(u8(m_iCurFireMode & 0x00ff));
}

void CWeaponMagazined::net_Import(NET_Packet& P)
{
    inherited::net_Import(P);

    m_iCurFireMode = P.r_u8();
    SetQueueSize(GetCurrentFireMode());
}

bool CWeaponMagazined::GetBriefInfo(II_BriefInfo& info)
{
    VERIFY(m_pInventory);
    string32 int_str;

    const int ae = GetAmmoElapsed();
    xr_sprintf(int_str, "%d", ae);
    info.cur_ammo = int_str;

    if (HasFireModes())
    {
        if (m_iQueueSize == WEAPON_ININITE_QUEUE)
        {
            info.fire_mode = "A";
        }
        else
        {
            xr_sprintf(int_str, "%d", m_iQueueSize);
            info.fire_mode = int_str;
        }
    }
    else
        info.fire_mode = "";

    if (m_pInventory->ModifyFrame() <= m_BriefInfo_CalcFrame)
    {
        return false;
    }
    GetSuitableAmmoTotal(); // update m_BriefInfo_CalcFrame

    info.grenade = "";

    const u32 at_size = m_ammoTypes.size();
    if (unlimited_ammo() || at_size == 0)
    {
        info.fmj_ammo._set("--");
        info.ap_ammo._set("--");
        info.third_ammo._set("--"); //Alundaio
        info.total_ammo = "--";
    }
    else
    {
        // GetSuitableAmmoTotal(); //mp = all type
        //Alundaio: Added third ammo type and cleanup
        info.fmj_ammo._set("");
        info.ap_ammo._set("");
        info.third_ammo._set("");

        int total = 0;
        if (at_size >= 1)
        {
            const int fmj = GetAmmoCount(0);
            xr_sprintf(int_str, "%d", fmj);
            info.fmj_ammo._set(int_str);
            total += fmj;
        }
        if (at_size >= 2)
        {
            const int ap = GetAmmoCount(1);
            xr_sprintf(int_str, "%d", ap);
            info.ap_ammo._set(int_str);
            total += ap;
        }
        if (at_size >= 3)
        {
            const int third = GetAmmoCount(2);
            xr_sprintf(int_str, "%d", third);
            info.third_ammo._set(int_str);
            total += third;
        }

        xr_sprintf(int_str, "%d", total);
        info.total_ammo = int_str;
        //-Alundaio
    }

    if (ae != 0 && m_magazine.size() != 0)
    {
        LPCSTR ammo_type = m_ammoTypes[m_magazine.back().m_LocalAmmoType].c_str();
        info.name = StringTable().translate(pSettings->r_string(ammo_type, "inv_name_short"));
        info.icon = ammo_type;
    }
    else
    {
        LPCSTR ammo_type = m_ammoTypes[m_ammoType].c_str();
        info.name = StringTable().translate(pSettings->r_string(ammo_type, "inv_name_short"));
        info.icon = ammo_type;
    }
    return true;
}

bool CWeaponMagazined::install_upgrade_impl(LPCSTR section, bool test)
{
    bool result = inherited::install_upgrade_impl(section, test);

    LPCSTR str;
    // fire_modes = 1, 2, -1
    bool result2 = process_if_exists_set(section, "fire_modes", &CInifile::r_string, str, test);
    if (result2 && !test)
    {
        int ModesCount = _GetItemCount(str);
        m_aFireModes.clear();
        for (int i = 0; i < ModesCount; ++i)
        {
            string16 sItem;
            _GetItem(str, i, sItem);
            m_aFireModes.push_back((s8)atoi(sItem));
        }
        m_iCurFireMode = ModesCount - 1;
    }
    result |= result2;

    result |= process_if_exists_set(
        section, "base_dispersioned_bullets_count", &CInifile::r_s32, m_iBaseDispersionedBulletsCount, test);
    result |= process_if_exists_set(
        section, "base_dispersioned_bullets_speed", &CInifile::r_float, m_fBaseDispersionedBulletsSpeed, test);

    // sounds (name of the sound, volume (0.0 - 1.0), delay (sec))
    result2 = process_if_exists_set(section, "snd_draw", &CInifile::r_string, str, test);
    if (result2 && !test)
    {
        m_sounds.LoadSound(section, "snd_draw", "sndShow", false, m_eSoundShow);
    }
    result |= result2;

    result2 = process_if_exists_set(section, "snd_holster", &CInifile::r_string, str, test);
    if (result2 && !test)
    {
        m_sounds.LoadSound(section, "snd_holster", "sndHide", false, m_eSoundHide);
    }
    result |= result2;

    result2 = process_if_exists_set(section, "snd_shoot", &CInifile::r_string, str, test);
    if (result2 && !test)
    {
        m_layered_sounds.LoadSound(section, "snd_shoot", "sndShot", false, m_eSoundShot);
    }
    result |= result2;

    result2 = process_if_exists_set(section, "snd_empty", &CInifile::r_string, str, test);
    if (result2 && !test)
    {
        m_sounds.LoadSound(section, "snd_empty", "sndEmptyClick", false, m_eSoundEmptyClick);
    }
    result |= result2;

    result2 = process_if_exists_set(section, "snd_reload", &CInifile::r_string, str, test);
    if (result2 && !test)
    {
        m_sounds.LoadSound(section, "snd_reload", "sndReload", true, m_eSoundReload);
    }
    result |= result2;

    result2 = process_if_exists_set(section, "snd_reload_empty", &CInifile::r_string, str, test);
    if (result2 && !test)
    {
        m_sounds.LoadSound(section, "snd_reload_empty", "sndReloadEmpty", true, m_eSoundReloadEmpty);
    }
    result |= result2;

    // snd_shoot1     = weapons\ak74u_shot_1 ??
    // snd_shoot2     = weapons\ak74u_shot_2 ??
    // snd_shoot3     = weapons\ak74u_shot_3 ??

    if (m_eSilencerStatus == ALife::eAddonAttachable || m_eSilencerStatus == ALife::eAddonPermanent)
    {
        result |= process_if_exists_set(
            section, "silencer_flame_particles", &CInifile::r_string, m_sSilencerFlameParticles, test);
        result |= process_if_exists_set(
            section, "silencer_smoke_particles", &CInifile::r_string, m_sSilencerSmokeParticles, test);

        result2 = process_if_exists_set(section, "snd_silncer_shot", &CInifile::r_string, str, test);
        if (result2 && !test)
        {
            m_layered_sounds.LoadSound(section, "snd_silncer_shot", "sndSilencerShot", false, m_eSoundShot);
        }
        result |= result2;
    }

    // fov for zoom mode
    result |= process_if_exists(
        section, "ironsight_zoom_factor", &CInifile::r_float, m_zoom_params.m_fIronSightZoomFactor, test);

    if (IsScopeAttached())
    {
        // if ( m_eScopeStatus == ALife::eAddonAttachable )
        {
            result |= process_if_exists(
                section, "scope_zoom_factor", &CInifile::r_float, m_zoom_params.m_fScopeZoomFactor, test);
        }
    }
    else
    {
        if (IsZoomEnabled())
        {
            result |= process_if_exists(
                section, "scope_zoom_factor", &CInifile::r_float, m_zoom_params.m_fIronSightZoomFactor, test);
        }
    }

    return result;
}
//текущая дисперсия (в радианах) оружия с учетом используемого патрона и недисперсионных пуль
float CWeaponMagazined::GetFireDispersion(float cartridge_k, bool for_crosshair)
{
    float fire_disp = GetBaseDispersion(cartridge_k);
    if (for_crosshair || !m_iBaseDispersionedBulletsCount || !m_iShotNum ||
        m_iShotNum > m_iBaseDispersionedBulletsCount)
    {
        fire_disp = inherited::GetFireDispersion(cartridge_k);
    }
    return fire_disp;
}
void CWeaponMagazined::FireBullet(const Fvector& pos, const Fvector& shot_dir, float fire_disp,
    const CCartridge& cartridge, u16 parent_id, u16 weapon_id, bool send_hit)
{
    if (m_iBaseDispersionedBulletsCount)
    {
        if (m_iShotNum <= 1)
        {
            m_fOldBulletSpeed = GetBulletSpeed();
            SetBulletSpeed(m_fBaseDispersionedBulletsSpeed);
        }
        else if (m_iShotNum > m_iBaseDispersionedBulletsCount)
        {
            SetBulletSpeed(m_fOldBulletSpeed);
        }
    }
    inherited::FireBullet(pos, shot_dir, fire_disp, cartridge, parent_id, weapon_id, send_hit, GetAmmoElapsed());
}

shared_str CWeaponMagazined::VRMagazineProfile() const
{
    if(!strstr(Core.Params,"-copvr") || !smart_cast<const CActor*>(H_Parent())) return shared_str("");
    string256 name; xr_strcpy(name,"magazine_vr_"); xr_strcat(name,HudSection().c_str());
    auto ini=copvr_game::equipmentConfig();
    return ini&&ini->section_exist(name)?shared_str(name):shared_str("");
}
bool CWeaponMagazined::VRPhysicalMagazine() const
{
    if(!VRMagazineProfile().size()) return false;
    const auto gl=smart_cast<const CWeaponMagazinedWGrenade*>(this);
    return !gl||!gl->m_bGrenadeMode;
}
void CWeaponMagazined::VRPhysicalAfterShot()
{
    if (!VRPhysicalMagazine()) return;
    if (iAmmoElapsed <= 0) {
        m_vrMagazine.needsChamber = true;
        // Slide/bolt locks open on last round only when a magazine is seated to push the catch up!
        m_vrMagazine.slideLocked = m_vrMagazine.present;
    } else {
        m_vrMagazine.needsChamber = false;
        m_vrMagazine.slideLocked = false;
    }
}
bool CWeaponMagazined::VRRemoveMagazine(int* outRounds, u8* outAmmoType, shared_str* outAmmoSect)
{
    if(!VRPhysicalMagazine()||IsPending()||!m_vrMagazine.present) return false;
    CWeapon::FireEnd(); m_bFireSingleShot=false;
    StopCurrentAnimWithoutCallback();
    // Real +1 chamber: if a live round is chambered (!needsChamber && !m_magazine.empty()),
    // keep that 1 round inside the weapon while only the magazine rounds leave!
    const bool keepChambered = !m_vrMagazine.needsChamber && !m_magazine.empty();
    CCartridge chamberedRound;
    if (keepChambered) {
        chamberedRound = m_magazine.back();
        m_magazine.pop_back();
        --iAmmoElapsed;
    }
    const int removedRounds = iAmmoElapsed;
    const u8 removedType = !m_magazine.empty() ? m_magazine.back().m_LocalAmmoType : m_ammoType;
    const shared_str removedSect = !m_magazine.empty()
        ? m_magazine.back().m_ammoSect
        : (m_ammoType < m_ammoTypes.size() ? m_ammoTypes[m_ammoType] : shared_str(""));
    if (outRounds)   *outRounds   = removedRounds;
    if (outAmmoType) *outAmmoType = removedType;
    if (outAmmoSect) *outAmmoSect = removedSect;
    // Unload only the magazine rounds (outRounds != nullptr keeps them in the physical hand-held mag;
    // outRounds == nullptr returns them cleanly to player inventory).
    UnloadMagazine(outRounds == nullptr);
    if (keepChambered) {
        m_magazine.push_back(chamberedRound);
        ++iAmmoElapsed;
        VERIFY((u32)iAmmoElapsed == m_magazine.size());
    }
    m_vrMagazine.remove(keepChambered);
    if(!VRPlayMechanical(0)) PlaySound("sndEmptyClick",get_LastFP());
    SetPending(false); SwitchState(eIdle);
    if (GetState() == eIdle) PlayAnimIdle();
    return true;
}
bool CWeaponMagazined::VRInsertMagazine()
{
    if(!VRPhysicalMagazine()||m_vrMagazine.present||IsPending()) return false;
    CWeapon::FireEnd(); m_bFireSingleShot=false;
    const bool jammed = IsMisfire();
    const bool hadChambered = !m_vrMagazine.needsChamber && !m_magazine.empty();
    CCartridge chamberedRound;
    if (hadChambered) {
        chamberedRound = m_magazine.back();
        m_magazine.pop_back();
        --iAmmoElapsed;
    }
    ReloadMagazine();
    const int loadedMagRounds = iAmmoElapsed;
    if (hadChambered) {
        m_magazine.push_back(chamberedRound);
        ++iAmmoElapsed;
        VERIFY((u32)iAmmoElapsed == m_magazine.size());
    }
    bMisfire = jammed;
    if (loadedMagRounds <= 0) return false;
    if(!m_vrMagazine.insert(loadedMagRounds, hadChambered, VRRequiresManualRack())) return false;
    if(!VRRequiresManualRack()) {
        if(jammed)m_vrJamAnimation=2;
        bMisfire=false;
    }
    if(!VRPlayMechanical(1)) PlaySound("sndEmptyClick",get_LastFP());StopCurrentAnimWithoutCallback();
    SetPending(false); SwitchState(eIdle);
    if (GetState() == eIdle) PlayAnimIdle();
    return true;
}
bool CWeaponMagazined::VRInsertDetachedMagazine(int rounds, u8 ammoType, const shared_str& ammoSect)
{
    if(!VRPhysicalMagazine()||m_vrMagazine.present||IsPending()) return false;
    // A compatible mesh alone does not guarantee capacity or calibre.
    if(rounds<0 || rounds>iMagazineSize) return false;
    if(rounds>0) {
        if(!ammoSect.size()) return false;
        bool compatible=false;
        for(const auto& section:m_ammoTypes)
            if(section==ammoSect) { compatible=true;break; }
        if(!compatible) return false;
    }
    CWeapon::FireEnd(); m_bFireSingleShot=false;
    const bool jammed = IsMisfire();
    const bool hadChambered = !m_vrMagazine.needsChamber && !m_magazine.empty();
    CCartridge chamberedRound;
    if (hadChambered) {
        chamberedRound = m_magazine.back();
    }
    m_BriefInfo_CalcFrame = 0;
    m_magazine.clear();
    iAmmoElapsed = 0;
    const int count = _max(0, _min(iMagazineSize, rounds));
    if (count > 0) {
        u8 useType = ammoType;
        if (ammoSect.size() && (useType >= m_ammoTypes.size() || xr_strcmp(m_ammoTypes[useType].c_str(), ammoSect.c_str()))) {
            for (u8 i = 0; i < u8(m_ammoTypes.size()); ++i) {
                if (!xr_strcmp(m_ammoTypes[i].c_str(), ammoSect.c_str())) { useType = i; break; }
            }
        }
        if (useType >= m_ammoTypes.size()) useType = 0;
        if (!m_ammoTypes.empty()) {
            m_ammoType = useType;
            CCartridge cart;
            cart.Load(m_ammoTypes[useType].c_str(), useType);
            cart.m_LocalAmmoType = useType;
            for (int i = 0; i < count; ++i) {
                m_magazine.push_back(cart);
                ++iAmmoElapsed;
            }
        }
    }
    if (hadChambered) {
        m_magazine.push_back(chamberedRound);
        ++iAmmoElapsed;
        VERIFY((u32)iAmmoElapsed == m_magazine.size());
    }
    bMisfire = jammed;
    if(!m_vrMagazine.insertDetached(count, hadChambered, VRRequiresManualRack())) return false;
    if((count > 0 || hadChambered) && !VRRequiresManualRack()) {
        if(jammed)m_vrJamAnimation=2;
        bMisfire=false;
    }
    if(!VRPlayMechanical(1)) PlaySound("sndEmptyClick",get_LastFP());StopCurrentAnimWithoutCallback();
    SetPending(false); SwitchState(eIdle);
    if (GetState() == eIdle) PlayAnimIdle();
    return true;
}
void CWeaponMagazined::VRReturnDetachedAmmo(int rounds, const shared_str& ammoSect)
{
    if (rounds <= 0 || !ammoSect.size() || unlimited_ammo()) return;
    u16 remaining = u16(_min(rounds, 65000));
    if (m_pInventory) {
        CWeaponAmmo* existing = smart_cast<CWeaponAmmo*>(m_pInventory->GetAny(ammoSect.c_str()));
        if (existing && existing->m_boxCurr < existing->m_boxSize) {
            const u16 freeSpace = existing->m_boxSize - existing->m_boxCurr;
            const u16 addNow = (freeSpace < remaining) ? freeSpace : remaining;
            existing->m_boxCurr = existing->m_boxCurr + addNow;
            remaining = remaining - addNow;
        }
    }
    if (remaining > 0) SpawnAmmo(remaining, ammoSect.c_str());
}
bool CWeaponMagazined::VRRack()
{
    if(!VRPhysicalMagazine()) return false;
    const bool jammed = IsMisfire();
    const bool hadChambered = !m_vrMagazine.needsChamber && !m_magazine.empty();
    const bool canChamberFromMag = m_vrMagazine.present && m_vrMagazine.needsChamber && iAmmoElapsed > 0;
    const bool canReleaseEmptyLock = m_vrMagazine.slideLocked;
    if (!jammed && !hadChambered && !canChamberFromMag && !canReleaseEmptyLock) return false;
    if (jammed) {
        m_vrJamAnimation = 2;
        bMisfire = false;
    }
    if (hadChambered) {
        // Eject the live chambered round cleanly back to inventory, then strip next round if mag has ammo!
        CCartridge ejected = m_magazine.back();
        m_magazine.pop_back();
        --iAmmoElapsed;
        VERIFY((u32)iAmmoElapsed == m_magazine.size());
        VRReturnDetachedAmmo(1, ejected.m_ammoSect);
        m_vrMagazine.needsChamber = !(m_vrMagazine.present && iAmmoElapsed > 0);
        m_vrMagazine.slideLocked = false;
    } else if (canChamberFromMag) {
        m_vrMagazine.needsChamber = false;
        m_vrMagazine.slideLocked = false;
    } else {
        m_vrMagazine.needsChamber = true;
        m_vrMagazine.slideLocked = false;
    }
    CWeapon::FireEnd(); m_bFireSingleShot=false;
    if(!VRPlayMechanical(2)) {
        if(m_sounds.FindSoundItem("sndClose",false)) PlaySound("sndClose",get_LastFP());
        else PlaySound("sndEmptyClick",get_LastFP());
    }
    StopCurrentAnimWithoutCallback(); SetPending(false); SwitchState(eIdle);
    if (GetState() == eIdle) PlayAnimIdle();
    return true;
}

bool CWeaponMagazined::VRRequiresManualRack() const
{
    const auto profile=VRMagazineProfile();auto ini=copvr_game::equipmentConfig();
    return !profile.size()||!ini||!ini->line_exist(profile,"manual_rack")||ini->r_bool(profile,"manual_rack");
}
bool CWeaponMagazined::VRPlayMechanical(u8 action)
{
    if(action>=3||!strstr(Core.Params,"-copvr")||!ParentIsActor())return false;
    string256 section;xr_strcpy(section,"mechanical_audio_");xr_strcat(section,HudSection().c_str());
    auto ini=copvr_game::equipmentConfig();const char* keys[]={"remove","insert","rack"};
    string256 internal;xr_strcpy(internal,"internal_audio_");xr_strcat(internal,HudSection().c_str());
    if(ini&&VRInternalKind()!=0&&ini->line_exist(internal,keys[action]))xr_strcpy(section,internal);
    if(!ini||!ini->section_exist(section)||!ini->line_exist(section,keys[action]))return false;
    const char* path=ini->r_string(section,keys[action]);
    if(!m_vrMechanical[action]._get()||m_vrMechanicalSource[action]!=path) {
        string_path file;xr_sprintf(file,"%s.ogg",path);
        if(!FS.exist("$game_sounds$",file))return false;
        m_vrMechanical[action].destroy();
        if(!m_vrMechanical[action].create(path,st_Effect,m_eSoundReload))return false;
        m_vrMechanicalSource[action]=path;
    }
    auto& sound=m_vrMechanical[action];sound.stop();
    sound.play_at_pos(H_Root(),HudItemData()?HudItemData()->m_item_transform.c:Position(),0);
    sound.set_volume(ini->line_exist(section,"volume")?ini->r_float(section,"volume"):1.f);
    return true;
}
void CWeaponMagazined::VRManualReload()
{
    m_vrManualReloadSound=true;Reload();
    if(GetNextState()!=eReload)m_vrManualReloadSound=false;
}

shared_str CWeaponMagazined::VRInternalProfile() const {
    if(!strstr(Core.Params,"-copvr")||!smart_cast<const CActor*>(H_Parent()))return shared_str("");
    string256 name;xr_strcpy(name,"internal_vr_");xr_strcat(name,HudSection().c_str());
    auto ini=copvr_game::equipmentConfig();return ini&&ini->section_exist(name)?shared_str(name):shared_str("");
}
int CWeaponMagazined::VRInternalKind() const {
    const auto profile=VRInternalProfile();return profile.size()?copvr_game::equipmentConfig()->r_s32(profile,"kind"):0;
}
void CWeaponMagazined::VRSyncInternal() {
    const int kind=VRInternalKind();if(!kind)return;
    if(!m_vrInternal.initialized) {
        m_vrInternal.init(iAmmoElapsed,copvr::InternalKind(kind));
        m_vrChamberAmmo[0]=m_magazine.empty()?m_ammoType:m_magazine.back().m_LocalAmmoType;
        m_vrChamberAmmo[1]=m_magazine.size()<2?m_ammoType:m_magazine.front().m_LocalAmmoType;
    }
    if(kind==5&&m_vrRestoreChambers) {
        unsigned count=0;for(unsigned bits=m_vrInternal.live;bits;bits>>=1)count+=bits&1u;
        if(count!=unsigned(iAmmoElapsed))m_vrInternal.live=iAmmoElapsed>=6?63u:iAmmoElapsed>0?(1u<<iAmmoElapsed)-1u:0u;
        const bool empty=m_vrInternal.needsPump;
        if(empty?!!(m_vrInternal.live&(1u<<m_vrInternal.cursor)):!(m_vrInternal.live&(1u<<m_vrInternal.cursor)))m_vrInternal.drumNext(empty);
    }
    if(kind==2&&m_vrRestoreChambers) {
        m_magazine.clear();
        for(int i=1;i>=0;--i)if(m_vrInternal.live&(1u<<i)) {
            const u8 type=m_vrChamberAmmo[i]<m_ammoTypes.size()?m_vrChamberAmmo[i]:m_ammoType;
            CCartridge round;round.Load(m_ammoTypes[type].c_str(),type);m_magazine.push_back(round);
        }
        iAmmoElapsed=int(m_magazine.size());
    }
    m_vrRestoreChambers=false;
}
bool CWeaponMagazined::VRInternalCanFire() const {
    const int kind=VRInternalKind();if(!kind)return true;
    return m_vrInternal.canFire(copvr::InternalKind(kind))&&Device.dwTimeGlobal>=m_vrInternalCockingUntil;
}
bool CWeaponMagazined::VRLoadInternalRound(CWeaponAmmo* source,int chamber) {
    const int kind=VRInternalKind();VRSyncInternal();
    if(!kind||IsPending()||GetState()==eFire||GetNextState()==eFire||!source||!source->m_boxCurr||
        source->H_Parent()!=H_Parent()||iAmmoElapsed>=iMagazineSize)return false;
    if(kind==2&&!m_vrInternal.canLoad(chamber))return false;
    if(kind==5&&!m_vrInternal.drumCanLoad())return false;
    u8 type=m_set_next_ammoType_on_reload<m_ammoTypes.size()?m_set_next_ammoType_on_reload:m_ammoType;
    if(type>=m_ammoTypes.size()||xr_strcmp(source->cNameSect(),m_ammoTypes[type])) {
        bool matched=false;
        for(u8 i=0;i<u8(m_ammoTypes.size());++i) {
            if(!xr_strcmp(source->cNameSect(),m_ammoTypes[i])) { type=i; matched=true; break; }
        }
        if(!matched) return false;
    }
    CCartridge round;round.Load(m_ammoTypes[type].c_str(),type);
    if(!source->Get(round))return false;
    round.m_LocalAmmoType=type;m_ammoType=type;m_set_next_ammoType_on_reload=undefined_ammo_type;
    if(kind==2) {
        m_vrInternal.load(chamber);m_vrChamberAmmo[chamber]=type;m_magazine.clear();
        for(int i=1;i>=0;--i)if(m_vrInternal.live&(1u<<i)) {
            CCartridge cartridge;const auto t=m_vrChamberAmmo[i]<m_ammoTypes.size()?m_vrChamberAmmo[i]:m_ammoType;
            cartridge.Load(m_ammoTypes[t].c_str(),t);m_magazine.push_back(cartridge);
        }
        iAmmoElapsed=int(m_magazine.size());
    } else {
        const bool chambered=(kind==1||kind==4)&&iAmmoElapsed>0&&!m_vrInternal.needsPump;
        if(kind==1||kind==4)m_vrInternal.tubeLoaded(iAmmoElapsed);
        if(chambered)m_magazine.insert(m_magazine.end()-1,round);else m_magazine.push_back(round);
        ++iAmmoElapsed;
    }
    if(!source->m_boxCurr&&OnServer())source->SetDropManual(true);
    m_BriefInfo_CalcFrame=0;if(m_pInventory)m_pInventory->InvalidateState();
    if(kind==5){m_vrInternal.drumLoad();if(auto rg=smart_cast<CWeaponRG6*>(this))rg->VRRoundLoaded();}
    VRPlayMechanical(1);
    Msg("* CoPVR internal load weapon=%u kind=%d chamber=%d ammo=%d",ID(),kind,chamber,iAmmoElapsed);
    if(kind==3) {
        if(auto rpg=smart_cast<CWeaponRPG7*>(this))rpg->VRRoundLoaded();
        bMisfire=false;m_vrInternalFinish=true;SwitchState(eIdle);
    }
    return true;
}
void CWeaponMagazined::VRInternalAfterShot() {
    const int kind=VRInternalKind();if(kind!=1&&kind!=2&&kind!=5)return;
    if(!m_vrInternal.initialized)m_vrInternal.init(iAmmoElapsed+1,copvr::InternalKind(kind));
    m_vrInternal.shot(copvr::InternalKind(kind));
    bWorking=false;m_bFireSingleShot=false;
}
unsigned CWeaponMagazined::VRInternalEject() {
    VRSyncInternal();const auto mask=m_vrInternal.eject();
    if(mask)Msg("* CoPVR internal eject weapon=%u chambers=%u",ID(),mask);
    return mask;
}
void CWeaponMagazined::VRInternalPump(float amount) {
    if(VRInternalKind()!=1&&VRInternalKind()!=4)return;VRSyncInternal();
    const bool wasRear=m_vrInternal.rearReached;
    const bool completed=m_vrInternal.pumpTo(amount,iAmmoElapsed);
    if(!wasRear&&m_vrInternal.rearReached) { VRPlayMechanical(0);Msg("* CoPVR pump rear weapon=%u",ID()); }
    if(completed) { bMisfire=false;VRPlayMechanical(2);Msg("* CoPVR pump ready weapon=%u ammo=%d",ID(),iAmmoElapsed); }
}
void CWeaponMagazined::VRInternalBreak(float angle) {
    if(VRInternalKind()!=2)return;VRSyncInternal();const float previous=m_vrInternal.angle;
    m_vrInternal.angle=_max(0.f,_min(.65f,angle));
    if(previous<.05f&&m_vrInternal.angle>=.05f) {
        CWeapon::FireEnd();bWorking=false;m_bFireSingleShot=false;VRPlayMechanical(0);
        Msg("* CoPVR break opening weapon=%u live=%u spent=%u",ID(),m_vrInternal.live,m_vrInternal.spent);
    }
    if(previous>=.05f&&m_vrInternal.angle<.05f) {
        m_vrInternal.angle=0;bMisfire=false;m_vrInternalFinish=true;
        m_vrInternalCockingUntil=Device.dwTimeGlobal+350;VRPlayMechanical(2);SwitchState(eIdle);
        Msg("* CoPVR break closed weapon=%u ammo=%d",ID(),iAmmoElapsed);
    }
}
