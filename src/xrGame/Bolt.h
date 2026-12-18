#pragma once
#include "Missile.h"
#include "xrPhysics/DamageSource.h"
class CBolt : public CMissile, public IDamageSource
{
    typedef CMissile inherited;
    u16 m_thrower_id;
    u16 m_copvrLastThrown=u16(-1);
    u32 m_copvrSpawnAfter=0;

public:
    CBolt();
    virtual ~CBolt();

    virtual void OnH_A_Chield();

    virtual void SetInitiator(u16 id);
    virtual u16 Initiator();

    virtual void Throw();
    bool ThrowVR(const Fmatrix& pose,const Fvector& linear,const Fvector& angular);
    virtual bool Action(u16 cmd, u32 flags);
    virtual bool Useful() const;
    virtual void activate_physic_shell();

    virtual bool UsedAI_Locations() { return false; }
    virtual IDamageSource* cast_IDamageSource() { return this; }
};
