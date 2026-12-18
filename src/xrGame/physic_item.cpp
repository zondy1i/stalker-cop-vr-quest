////////////////////////////////////////////////////////////////////////////
//	Module 		: physic_item.cpp
//	Created 	: 11.02.2004
//  Modified 	: 11.02.2004
//	Author		: Dmitriy Iassenev
//	Description : Physic item
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "physic_item.h"
#include "Level.h"
#include "xrPhysics/PhysicsShell.h"
#include "xrServer_Objects.h"
#include "Include/xrRender/RenderVisual.h"
#include "Include/xrRender/KinematicsAnimated.h"
#include "Include/xrRender/Kinematics.h"
#define CHOOSE_MAX(x, inst_x, y, inst_y, z, inst_z) \
    if (x > y)                                      \
        if (x > z)                                  \
        {                                           \
            inst_x;                                 \
        }                                           \
        else                                        \
        {                                           \
            inst_z;                                 \
        }                                           \
    else if (y > z)                                 \
    {                                               \
        inst_y;                                     \
    }                                               \
    else                                            \
    {                                               \
        inst_z;                                     \
    }

CPhysicItem::CPhysicItem() { init(); }
CPhysicItem::~CPhysicItem() { xr_delete(m_pPhysicsShell); }
void CPhysicItem::init() { m_pPhysicsShell = 0; }
void CPhysicItem::reinit()
{
    inherited::reinit();
    m_ready_to_destroy = false;
}

void CPhysicItem::Load(LPCSTR section) { inherited::Load(section); }
void CPhysicItem::reload(LPCSTR section) { inherited::reload(section); }
void CPhysicItem::OnH_B_Independent(bool just_before_destroy)
{
    inherited::OnH_B_Independent(just_before_destroy);

    if (m_ready_to_destroy)
        return;

    setVisible(TRUE);
    setEnabled(TRUE);

    if (!just_before_destroy)
        activate_physic_shell();
}

void CPhysicItem::OnH_B_Chield()
{
    inherited::OnH_B_Chield();

    setVisible(FALSE);
    setEnabled(FALSE);

    inherited::deactivate_physics_shell();
}

bool CPhysicItem::net_Spawn(CSE_Abstract* DC)
{
    if (!inherited::net_Spawn(DC))
        return (FALSE);
    IKinematics* pK = smart_cast<IKinematics*>(Visual());
    pK->CalculateBones_Invalidate();
    pK->CalculateBones(TRUE);
    CSE_Abstract* abstract = (CSE_Abstract*)DC;
    if (0xffff == abstract->ID_Parent)
    {
        if (!PPhysicsShell())
            setup_physic_shell();
        // else processing_deactivate();//.
    }

    setVisible(TRUE);
    setEnabled(TRUE);

    return (TRUE);
}

void CPhysicItem::net_Destroy() { inherited::net_Destroy(); }
void CPhysicItem::UpdateCL()
{
    if (!H_Parent() && m_pPhysicsShell && m_pPhysicsShell->isActive())
    {
        m_pPhysicsShell->InterpolateGlobalTransform(&XFORM());
        // Rescue dropped/corpse items that clip beneath the terrain or fall out of world bounds
        if (m_pPhysicsShell->isEnabled() && ((Device.dwFrame + ID()) & 7) == 0 && g_pGameLevel)
        {
            Fvector vel;
            m_pPhysicsShell->get_LinearVel(vel);
            const Fbox& levelBox = Level().ObjectSpace.GetBoundingVolume();
            const Fvector pos = XFORM().c;
            const bool outOfBounds = !_valid(pos) || !levelBox.contains(pos) || pos.y < (levelBox.vMin.y + 1.0f);
            bool needCheck = outOfBounds || vel.y < -9.0f;
            if (!needCheck && vel.square_magnitude() > 0.25f)
            {
                if (auto* act = Level().CurrentControlEntity())
                {
                    if (pos.distance_to_sqr(act->Position()) < 625.f && pos.y < act->Position().y - 1.2f)
                        needCheck = true;
                }
            }
            if (needCheck)
            {
                Fvector rayOrigin = pos;
                if (outOfBounds && Level().CurrentControlEntity())
                {
                    rayOrigin = Level().CurrentControlEntity()->Position();
                    rayOrigin.y += 1.0f;
                }
                else
                {
                    rayOrigin.y = _min(levelBox.vMax.y - 0.5f, pos.y + 6.0f);
                }
                collide::rq_result rq;
                if (Level().ObjectSpace.RayPick(rayOrigin, Fvector().set(0.f, -1.f, 0.f), 80.f, collide::rqtStatic, rq, this))
                {
                    const float groundY = rayOrigin.y - rq.range;
                    if (outOfBounds || pos.y < groundY - 0.12f)
                    {
                        Fmatrix safe = XFORM();
                        safe.c.set(rayOrigin.x, groundY + _max(0.08f, Radius() * 0.5f), rayOrigin.z);
                        m_pPhysicsShell->SetGlTransformDynamic(safe);
                        XFORM() = safe;
                        m_pPhysicsShell->set_LinearVel(Fvector().set(0.f, 0.f, 0.f));
                        m_pPhysicsShell->set_AngularVel(Fvector().set(0.f, 0.f, 0.f));
                        m_pPhysicsShell->Disable();
                    }
                }
                else if (outOfBounds)
                {
                    m_pPhysicsShell->set_LinearVel(Fvector().set(0.f, 0.f, 0.f));
                    m_pPhysicsShell->set_AngularVel(Fvector().set(0.f, 0.f, 0.f));
                    m_pPhysicsShell->Disable();
                }
            }
        }
    }
    inherited::UpdateCL();
}

void CPhysicItem::activate_physic_shell()
{
    IGameObject* object = smart_cast<IGameObject*>(H_Parent());
    R_ASSERT(object);
    XFORM().set(object->XFORM());
    inherited::activate_physic_shell();
    IKinematics* K = smart_cast<IKinematics*>(Visual());
    if (K)
    {
        K->CalculateBones_Invalidate();
        K->CalculateBones(TRUE);
    }
    /// m_pPhysicsShell->Update		();
}

void CPhysicItem::setup_physic_shell()
{
    inherited::setup_physic_shell();
    IKinematics* K = smart_cast<IKinematics*>(Visual());
    if (K)
    {
        K->CalculateBones_Invalidate();
        K->CalculateBones(TRUE);
    }

    // m_pPhysicsShell->Update		();
}

void CPhysicItem::create_box_physic_shell()
{
    // Physics (Box)
    Fobb obb;
    Visual()->getVisData().box.get_CD(obb.m_translate, obb.m_halfsize);
    obb.m_rotate.identity();

    // Physics (Elements)
    CPhysicsElement* E = P_create_Element();
    R_ASSERT(E);
    E->add_Box(obb);
    // Physics (Shell)
    m_pPhysicsShell = P_create_Shell();
    R_ASSERT(m_pPhysicsShell);
    m_pPhysicsShell->add_Element(E);
    m_pPhysicsShell->setDensity(2000.f);
}

void CPhysicItem::create_box2sphere_physic_shell()
{
    // Physics (Box)
    Fobb obb;
    Visual()->getVisData().box.get_CD(obb.m_translate, obb.m_halfsize);
    obb.m_rotate.identity();

    // Physics (Elements)
    CPhysicsElement* E = P_create_Element();
    R_ASSERT(E);

    Fvector ax;
    float radius;
    CHOOSE_MAX(obb.m_halfsize.x, ax.set(obb.m_rotate.i); ax.mul(obb.m_halfsize.x);
               radius = _min(obb.m_halfsize.y, obb.m_halfsize.z); obb.m_halfsize.y /= 2.f;
               obb.m_halfsize.z /= 2.f, obb.m_halfsize.y, ax.set(obb.m_rotate.j); ax.mul(obb.m_halfsize.y);
               radius = _min(obb.m_halfsize.x, obb.m_halfsize.z); obb.m_halfsize.x /= 2.f;
               obb.m_halfsize.z /= 2.f, obb.m_halfsize.z, ax.set(obb.m_rotate.k); ax.mul(obb.m_halfsize.z);
               radius = _min(obb.m_halfsize.y, obb.m_halfsize.x); obb.m_halfsize.y /= 2.f; obb.m_halfsize.x /= 2.f)
    // radius*=1.4142f;
    Fsphere sphere1, sphere2;
    sphere1.P.add(obb.m_translate, ax);
    sphere1.R = radius * 1.4142f;

    sphere2.P.sub(obb.m_translate, ax);
    sphere2.R = radius / 2.f;

    E->add_Box(obb);
    E->add_Sphere(sphere1);
    E->add_Sphere(sphere2);

    // Physics (Shell)
    m_pPhysicsShell = P_create_Shell();
    R_ASSERT(m_pPhysicsShell);
    m_pPhysicsShell->add_Element(E);
    m_pPhysicsShell->setDensity(2000.f);
    m_pPhysicsShell->SetAirResistance();
}

void CPhysicItem::create_physic_shell()
{
    /// create_box_physic_shell();
    inherited::create_physic_shell();
}
