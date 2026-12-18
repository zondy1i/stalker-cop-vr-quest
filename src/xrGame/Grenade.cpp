#include "StdAfx.h"
#include "Grenade.h"
#include "xrPhysics/PhysicsShell.h"
#include "Entity.h"
#include "ParticlesObject.h"
#include "Actor.h"
#include "copvr/game_vr_extra_state.hpp"
#include "Inventory.h"
#include "Level.h"
#include "xrMessages.h"
#include "xrEngine/xr_level_controller.h"
#include "game_cl_base.h"
#include "xrServer_Objects_ALife.h"

#define GRENADE_REMOVE_TIME 30000
const float default_grenade_detonation_threshold_hit = 100;
CGrenade::CGrenade(void)
{
    m_destroy_callback.clear();
    m_eSoundCheckout = ESoundTypes(SOUND_TYPE_WEAPON_RECHARGING);
}

CGrenade::~CGrenade(void) {}
void CGrenade::Load(LPCSTR section)
{
    inherited::Load(section);
    CExplosive::Load(section);

    m_sounds.LoadSound(section, "snd_checkout", "sndCheckout", false, m_eSoundCheckout);

    //////////////////////////////////////
    //время убирания оружия с уровня
    if (pSettings->line_exist(section, "grenade_remove_time"))
        m_dwGrenadeRemoveTime = pSettings->r_u32(section, "grenade_remove_time");
    else
        m_dwGrenadeRemoveTime = GRENADE_REMOVE_TIME;
    m_grenade_detonation_threshold_hit = READ_IF_EXISTS(
        pSettings, r_float, section, "detonation_threshold_hit", default_grenade_detonation_threshold_hit);
}

void CGrenade::Hit(SHit* pHDS)
{
    if (ALife::eHitTypeExplosion == pHDS->hit_type && m_grenade_detonation_threshold_hit < pHDS->damage() &&
        CExplosive::Initiator() == u16(-1))
    {
        CExplosive::SetCurrentParentID(pHDS->who->ID());
        Destroy();
    }
    inherited::Hit(pHDS);
}

bool CGrenade::net_Spawn(CSE_Abstract* DC)
{
    m_dwGrenadeIndependencyTime = 0;
    BOOL ret = inherited::net_Spawn(DC);
    Fvector box;
    BoundingBox().getsize(box);
    float max_size = _max(_max(box.x, box.y), box.z);
    box.set(max_size, max_size, max_size);
    box.mul(3.f);
    CExplosive::SetExplosionSize(box);
    m_thrown = false;
    return ret;
}

void CGrenade::net_Destroy()
{
    if (m_copvrFlightVisual)
        GEnv.Render->model_Delete(m_copvrFlightVisual);
    if (m_destroy_callback)
    {
        m_destroy_callback(this);
        m_destroy_callback = destroy_callback(NULL);
    }

    inherited::net_Destroy();
    CExplosive::net_Destroy();
}

void CGrenade::OnH_B_Independent(bool just_before_destroy) { inherited::OnH_B_Independent(just_before_destroy); }
void CGrenade::OnH_A_Independent()
{
    m_dwGrenadeIndependencyTime = Level().timeServer();
    inherited::OnH_A_Independent();
}

void CGrenade::OnH_A_Chield()
{
    m_dwGrenadeIndependencyTime = 0;
    m_dwDestroyTime = 0xffffffff;
    inherited::OnH_A_Chield();
}

void CGrenade::State(u32 state, u32 old_state)
{
    switch (state)
    {
    case eThrowStart:
    {
        Fvector C;
        Center(C);
        PlaySound("sndCheckout", C);
    }
    break;
    case eThrowEnd:
    {
        FinishThrow();
    }

    break;
    };
    inherited::State(state, old_state);
}

bool CGrenade::DropGrenade()
{
    EMissileStates grenade_state = static_cast<EMissileStates>(GetState());
    if (((grenade_state == eThrowStart) || (grenade_state == eReady) || (grenade_state == eThrow)) && (!m_thrown))
    {
        Throw();
        return true;
    }
    return false;
}

void CGrenade::DiscardState()
{
    if (IsGameTypeSingle())
    {
        u32 state = GetState();
        if (state == eReady || state == eThrow)
            OnStateSwitch(eIdle, state);
    }
}

void CGrenade::SendHiddenItem()
{
    if (GetState() == eThrow)
    {
        //		Msg("MotionMarks !!![%d][%d]", ID(), Device.dwFrame);
        Throw();
    }
    CActor* pActor = smart_cast<CActor*>(m_pInventory->GetOwner());
    if (pActor && (GetState() == eReady || GetState() == eThrow))
    {
        return;
    }

    inherited::SendHiddenItem();
}

void CGrenade::Throw()
{
    if (m_thrown)
        return;

    if (!m_fake_missile)
        return;

    CGrenade* pGrenade = smart_cast<CGrenade*>(m_fake_missile);
    VERIFY(pGrenade);

    if (pGrenade)
    {
        // The airborne object owns a separate render instance. Keep the native
        // skeleton and physics shell on the original visual.
        if (m_copvrThrow && !pGrenade->m_copvrFlightVisual)
        {
            const char* path = HudSection()=="grenade_f1_hud" ? "copvr\\grenades\\f1_flight" :
                HudSection()=="grenade_rgd5_hud" ? "copvr\\grenades\\rgd5_flight" : nullptr;
            string_path full;
            if (path && FS.exist(full, "$game_meshes$", path, ".ogf"))
                pGrenade->m_copvrFlightVisual = GEnv.Render->model_Create(path);
        }
        pGrenade->set_destroy_time(m_dwDestroyTimeMax);
        //установить ID того кто кинул гранату
        pGrenade->SetInitiator(H_Parent()->ID());
    }
    inherited::Throw();
    m_fake_missile->processing_activate(); //@sliph
    m_thrown = true;
}

void CGrenade::on_renderable_Render(u32 context_id, IRenderable* root)
{
    if (!m_copvrFlightVisual || H_Parent())
        return inherited::on_renderable_Render(context_id, root);
    MakeMeCrow();
    if (auto* skeleton = m_copvrFlightVisual->dcast_PKinematics())
        skeleton->CalculateBones(TRUE);
    GEnv.Render->add_Visual(context_id, root, m_copvrFlightVisual, XFORM());
    Visual()->getVisData().hom_frame = Device.dwFrame;
    CInventoryItem::renderable_Render(context_id, root);
}

void CGrenade::Destroy()
{
    // Generate Expode event
    Fvector normal;

    if (m_destroy_callback)
    {
        m_destroy_callback(this);
        m_destroy_callback = destroy_callback(NULL);
    }

    FindNormal(normal);
    CExplosive::GenExplodeEvent(Position(), normal);
}

bool CGrenade::Useful() const
{
    bool res = (/* !m_throw && */ m_dwDestroyTime == 0xffffffff && CExplosive::Useful() &&
        TestServerFlag(CSE_ALifeObject::flCanSave));

    return res;
}

void CGrenade::OnEvent(NET_Packet& P, u16 type)
{
    inherited::OnEvent(P, type);
    CExplosive::OnEvent(P, type);
}

void CGrenade::PutNextToSlot()
{
    if (OnClient())
        return;

    VERIFY(!getDestroy());
    const bool independent=copvr_game::isExtraTool(this)||
        (strstr(Core.Params,"-copvr")&&smart_cast<CActor*>(H_Parent())&&copvr_game::extraHeld());
    //выкинуть гранату из инвентаря
    NET_Packet P;
    if (m_pInventory)
    {
        m_pInventory->Ruck(this);

        this->u_EventGen(P, GEG_PLAYER_ITEM2RUCK, this->H_Parent()->ID());
        P.w_u16(this->ID());
        this->u_EventSend(P);
    }
    else
        Msg("! PutNextToSlot : m_pInventory = NULL [%d][%d]", ID(), Device.dwFrame);

    if (smart_cast<CInventoryOwner*>(H_Parent()) && m_pInventory)
    {
        CGrenade* pNext = smart_cast<CGrenade*>(m_pInventory->Same(this, true));
        if (!pNext)
            pNext = smart_cast<CGrenade*>(m_pInventory->SameSlot(GRENADE_SLOT, this, true));

        VERIFY(pNext != this);

        if (pNext && m_pInventory->Slot(pNext->BaseSlot(), pNext,independent))
        {
            pNext->u_EventGen(P, GEG_PLAYER_ITEM2SLOT, pNext->H_Parent()->ID());
            P.w_u16(pNext->ID());
            P.w_u16(pNext->BaseSlot());
            pNext->u_EventSend(P);
            if(!independent) m_pInventory->SetActiveSlot(pNext->BaseSlot());
        }
        else
        {
            CActor* pActor = smart_cast<CActor*>(m_pInventory->GetOwner());

            if (pActor&&!independent)
                pActor->OnPrevWeaponSlot();
        }

        m_thrown = false;
    }
}

void CGrenade::OnAnimationEnd(u32 state)
{
    switch (state)
    {
    case eThrowEnd: SwitchState(eHidden); break;
    default: inherited::OnAnimationEnd(state);
    }
}

void CGrenade::UpdateCL()
{
    inherited::UpdateCL();
    CExplosive::UpdateCL();

    if (!IsGameTypeSingle())
        make_Interpolation();
}

bool CGrenade::Action(u16 cmd, u32 flags)
{
    if (inherited::Action(cmd, flags))
        return true;

    switch (cmd)
    {
    //переключение типа гранаты
    case kWPN_NEXT:
    {
        if (flags & CMD_START)
        {
            if (m_pInventory)
                m_pInventory->ActivateNextGrenadeDeffered();
        }
        return true;
    };
    }
    return false;
}

bool CGrenade::NeedToDestroyObject() const
{
    if (IsGameTypeSingle())
        return false;
    if (Remote())
        return false;
    if (TimePassedAfterIndependant() > m_dwGrenadeRemoveTime)
        return true;

    return false;
}

ALife::_TIME_ID CGrenade::TimePassedAfterIndependant() const
{
    if (!H_Parent() && m_dwGrenadeIndependencyTime != 0)
        return Level().timeServer() - m_dwGrenadeIndependencyTime;
    else
        return 0;
}

bool CGrenade::UsedAI_Locations()
{
#pragma todo( \
    \
"Dima to Yura : It crashes, because on net_Spawn object doesn't use AI locations, but on net_Destroy it does use them")
    return inherited::UsedAI_Locations(); // m_dwDestroyTime == 0xffffffff;
}

void CGrenade::net_Relcase(IGameObject* O)
{
    CExplosive::net_Relcase(O);
    inherited::net_Relcase(O);
}

void CGrenade::DeactivateItem()
{
    m_copvrPrimed=false;
    // Drop grenade if primed
    StopCurrentAnimWithoutCallback();
    if (!GetTmpPreDestroy() && Local() && (GetState() == eThrowStart || GetState() == eReady || GetState() == eThrow))
    {
        if (m_fake_missile)
        {
            CGrenade* pGrenade = smart_cast<CGrenade*>(m_fake_missile);
            if (pGrenade)
            {
                if (m_pInventory->GetOwner())
                {
                    CActor* pActor = smart_cast<CActor*>(m_pInventory->GetOwner());
                    if (pActor)
                    {
                        if (!pActor->g_Alive())
                        {
                            m_constpower = false;
                            m_fThrowForce = 0;
                        }
                    }
                }
                Throw();
            };
        };
    };

    inherited::DeactivateItem();
}

bool CGrenade::GetBriefInfo(II_BriefInfo& info)
{
    VERIFY(m_pInventory);
    info.clear();

    info.name._set(m_nameShort);
    info.icon._set(cNameSect());

    u32 ThisGrenadeCount = m_pInventory->dwfGetSameItemCount(cNameSect().c_str(), true);

    string16 stmp;
    xr_sprintf(stmp, "%d", ThisGrenadeCount);
    info.cur_ammo._set(stmp);
    return true;
}

void CGrenade::FinishThrow()
{
        if (m_thrown)
        {
            if (m_pPhysicsShell)
                m_pPhysicsShell->Deactivate();
            xr_delete(m_pPhysicsShell);
            m_dwDestroyTime = 0xffffffff;
            PutNextToSlot();
            if (Local())
            {
#ifndef MASTER_GOLD
                Msg("Destroying local grenade[%d][%d]", ID(), Device.dwFrame);
#endif // #ifndef MASTER_GOLD
                DestroyObject();
            }
        };
}

bool CGrenade::PrimeVR()
{
    if(!strstr(Core.Params,"-copvr")||!IsGameTypeSingle()||!Local()||!smart_cast<CActor*>(H_Parent())||
        IsPending()||GetState()!=eIdle||m_thrown) return false;
    if(!m_copvrPrimed) { Fvector center; Center(center); PlaySound("sndCheckout",center); m_copvrPrimed=true; }
    if(!m_fake_missile&&Device.dwTimeGlobal>=m_copvrSpawnAfter) {
        spawn_fake_missile(); m_copvrSpawnAfter=Device.dwTimeGlobal+500;
    }
    return true;
}

void CGrenade::CancelPrimeVR()
{
    if(!strstr(Core.Params,"-copvr")||!smart_cast<CActor*>(H_Parent())||m_thrown) return;
    // The native fuse starts in Throw(), not PrimeVR(). Keep the attached fake
    // missile for reuse; no live grenade is detached and inventory count stays.
    m_copvrPrimed=false; m_copvrThrow=false;
}

bool CGrenade::ThrowVR(const Fmatrix& pose,const Fvector& linear,const Fvector& angular)
{
    if(!m_copvrPrimed||!PrimeVR()||!m_fake_missile) return false;
    m_copvrThrow=true; m_copvrThrowPose=pose;
    m_copvrThrowLinear=linear; m_copvrThrowAngular=angular;
    Throw();
    if(!m_thrown) return false;
    m_copvrPrimed=false; FinishThrow(); return true;
}
