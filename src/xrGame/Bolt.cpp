#include "StdAfx.h"
#include "Bolt.h"
#include "ParticlesObject.h"
#include "xrPhysics/PhysicsShell.h"
#include "xrEngine/xr_level_controller.h"

CBolt::CBolt(void) { m_thrower_id = u16(-1); }
CBolt::~CBolt(void) {}
void CBolt::OnH_A_Chield()
{
    inherited::OnH_A_Chield();
    IGameObject* o = H_Parent()->H_Parent();
    if (o)
        SetInitiator(o->ID());
}

void CBolt::Throw()
{
    CMissile* l_pBolt = smart_cast<CMissile*>(m_fake_missile);
    if (!l_pBolt)
        return;
    l_pBolt->set_destroy_time(u32(m_dwDestroyTimeMax / phTimefactor));
    inherited::Throw();
    spawn_fake_missile();
}

bool CBolt::ThrowVR(const Fmatrix& pose,const Fvector& linear,const Fvector& angular)
{
    if(!strstr(Core.Params,"-copvr")||!IsGameTypeSingle()||!Local()||!H_Parent()||
        IsPending()||(GetState()!=eIdle&&GetState()!=eHidden))
        return false;
    // The native button path creates this in eThrowStart. A tracked release
    // bypasses that animation, but still needs the native networked projectile.
    if (!m_fake_missile) {
        if (Device.dwTimeGlobal>=m_copvrSpawnAfter) {
            spawn_fake_missile(); m_copvrSpawnAfter=Device.dwTimeGlobal+500;
        }
        return false;
    }
    if (m_fake_missile->ID()==m_copvrLastThrown) return false;
    m_copvrLastThrown=m_fake_missile->ID();
    m_copvrThrow=true; m_copvrThrowPose=pose;
    m_copvrThrowLinear=linear; m_copvrThrowAngular=angular;
    Throw();
    return true;
}

bool CBolt::Useful() const { return false; }
bool CBolt::Action(u16 cmd, u32 flags)
{
    if (inherited::Action(cmd, flags))
        return true;
    /*
        switch(cmd)
        {
        case kDROP:
            {
                if(flags&CMD_START)
                {
                    m_throw = false;
                    if(State() == MS_IDLE) State(MS_THREATEN);
                }
                else if(State() == MS_READY || State() == MS_THREATEN)
                {
                    m_throw = true;
                    if(State() == MS_READY) State(MS_THROW);
                }
            }
            return true;
        }
    */
    return false;
}

void CBolt::activate_physic_shell()
{
    inherited::activate_physic_shell();
    m_pPhysicsShell->SetAirResistance(.0001f);
}

void CBolt::SetInitiator(u16 id) { m_thrower_id = id; }
u16 CBolt::Initiator() { return m_thrower_id; }
