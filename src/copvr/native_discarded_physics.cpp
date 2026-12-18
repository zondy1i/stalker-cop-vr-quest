#include "StdAfx.h"
#include "native_discarded_physics.hpp"
#include "discarded_prop_damping.hpp"
#include "xrGame/Actor.h"
#include "xrGame/CharacterPhysicsSupport.h"
#include "xrGame/Level.h"
#include "xrGame/PHMovementControl.h"
#include "xrGame/PhysicsShellHolder.h"
#include "xrPhysics/PhysicsShell.h"
#include "xrPhysics/PHWorld.h"
#include "xrMaterialSystem/GameMtlLib.h"
#include "xrCore/_cylinder.h"
#include "xrCore/_obb.h"
#include <algorithm>
#include <cmath>

namespace copvr_game {
namespace {
CPHWorld* currentWorld() { return static_cast<CPHWorld*>(physics_world()); }
bool safeWorld() {
    auto world=currentWorld();
    return world&&world->Exist()&&!world->Processing()&&!world->IsFreezed();
}

// A real holder is required: door and liquid-contact code in xrGame casts
// IPhysicsShellHolder back to CPhysicsShellHolder. This instance is never
// net_Spawn'ed, registered in Level.Objects, scheduled, or entered into ALife.
class DiscardedPhysicsOwner final : public CPhysicsShellHolder {
public:
    Fbox localBounds;
    u16 actorId=u16(-1);
    u32 actorGraceUntil=0;
    bool actorCollision=false;
    explicit DiscardedPhysicsOwner(const NativeDiscardedDescriptor& descriptor,const Fbox& bounds,
        const Fmatrix& pose,u16 actor) : localBounds(bounds),actorId(actor) {
        setID(u16(-1));cName_set("copvr_discarded_prop");cNameSect_set("copvr_discarded_prop");
        XFORM()=pose;
        // This visual is only a robust native bounds/debug resource. The
        // existing per-prop renderer remains the sole source of draw calls.
        if(!descriptor.visualModel.empty())cNameVisual_set(descriptor.visualModel.c_str());
        actorGraceUntil=Device.dwTimeGlobal+250;
        actorCollision=actor==u16(-1);
    }
    bool register_schedule() const override { return false; }
    void ObjectProcessingActivate() override {}
    void ObjectProcessingDeactivate() override {}
    void ObjectSpatialMove() override {}
    void on_physics_disable() override {}
    IKinematics* ObjectKinematics() override { return nullptr; }
    bool IsCollideWithActorCamera() override { return actorCollision; }
    bool IsCollideWithBullets() override { return false; }
    void BonceDamagerCallback(float& factor) override { factor=0.f; }
    CPHSoundPlayer* ph_sound_player() override { return nullptr; }
    void Center(Fvector& center) const override {
        localBounds.getcenter(center);XFORM().transform_tiny(center);
    }
    float Radius() const override {
        Fvector extent;localBounds.getsize(extent);return extent.magnitude()*.5f;
    }
#ifdef DEBUG
    std::string dump(EDumpType) const override { return "CoPVR transient native discarded prop"; }
#endif
    void updateActorSeparation() {
        if(actorCollision||Device.dwTimeGlobal<actorGraceUntil)return;
        auto actor=g_pGameLevel?smart_cast<CActor*>(Level().Objects.net_Find(actorId)):nullptr;
        if(!actor||actor->getDestroy()) { actorCollision=true;return; }
        auto support=actor->character_physics_support();
        auto movement=support?support->movement():nullptr;
        if(!movement) { actorCollision=true;return; }
        Fbox actorBox=movement->Box();
        actorBox.vMin.add(actor->Position());actorBox.vMax.add(actor->Position());
        actorBox.grow(.015f);
        Fbox propBox;propBox.xform(localBounds,XFORM());
        if(!propBox.intersect(actorBox))actorCollision=true;
    }
};

bool validDescriptor(const NativeDiscardedDescriptor& descriptor,Fbox& bounds) {
    if(descriptor.shapes.empty()||descriptor.shapes.size()>64||!std::isfinite(descriptor.mass)||descriptor.mass<=0.f)return false;
    bounds.invalidate();
    for(const auto& shape:descriptor.shapes) {
        if(!_valid(shape.local)||!_valid(shape.half)||!std::isfinite(shape.radius)||!std::isfinite(shape.height))return false;
        // ODE primitives require rigid frames. Bake scale into dimensions.
        if(std::abs(shape.local.i.square_magnitude()-1.f)>.01f||std::abs(shape.local.j.square_magnitude()-1.f)>.01f||
           std::abs(shape.local.k.square_magnitude()-1.f)>.01f||std::abs(shape.local.i.dotproduct(shape.local.j))>.01f||
           std::abs(shape.local.i.dotproduct(shape.local.k))>.01f||std::abs(shape.local.j.dotproduct(shape.local.k))>.01f)return false;
        Fvector half=shape.half;
        if(shape.type==NativeDiscardedShape::Type::Cylinder) {
            if(shape.radius<=.0001f||shape.height<=.0001f)return false;
            half.set(shape.radius,shape.height*.5f,shape.radius);
        } else if(half.x<=.0001f||half.y<=.0001f||half.z<=.0001f)return false;
        Fbox local,transformed;local.set(-half.x,-half.y,-half.z,half.x,half.y,half.z);
        transformed.xform(local,shape.local);bounds.merge(transformed);
    }
    return true;
}
}

class NativeDiscardedPhysics {
public:
    NativeDiscardedDescriptor descriptor;
    Fmatrix pose;
    Fvector linear,angular;
    Fbox bounds;
    CPHWorld* world=nullptr;
    u32 sampledFrame=u32(-1);
    u16 actorId=u16(-1);
    bool retired=false;
    std::unique_ptr<DiscardedPhysicsOwner> owner;
};

namespace {
struct DiscardedPhysicsManager {
    std::vector<NativeDiscardedPhysicsHandle> entries;
    unsigned created=0,destroyed=0;
};
DiscardedPhysicsManager& manager() {
    // Explicit level teardown owns cleanup; a process-static destructor must
    // never call ODE after CLevel has destroyed its world.
    static auto state=new DiscardedPhysicsManager;return *state;
}
bool destroyEntry(NativeDiscardedPhysics& entry) {
    if(!entry.owner)return true;
    if(!safeWorld()||entry.world!=currentWorld())return false;
    destroy_physics_shell(entry.owner->m_pPhysicsShell);
    entry.owner.reset();
    auto& state=manager();++state.destroyed;
    Msg("* CoPVR native prop: destroyed=%u created=%u live=%u",state.destroyed,state.created,state.created-state.destroyed);
    return true;
}
void buildEntry(NativeDiscardedPhysics& entry) {
    if(entry.owner||entry.retired||!safeWorld()||entry.world!=currentWorld())return;
    auto owner=std::make_unique<DiscardedPhysicsOwner>(entry.descriptor,entry.bounds,entry.pose,entry.actorId);
    auto shell=P_create_Shell();owner->m_pPhysicsShell=shell;
#ifdef DEBUG
    shell->dbg_obj=owner.get();
#endif
    auto element=P_create_Element();element->m_SelfID=0;
    for(const auto& shape:entry.descriptor.shapes) {
        if(shape.type==NativeDiscardedShape::Type::Cylinder) {
            Fcylinder cylinder;cylinder.m_center=shape.local.c;cylinder.m_direction=shape.local.j;
            cylinder.m_height=shape.height;cylinder.m_radius=shape.radius;element->add_Cylinder(cylinder);
        } else {
            Fobb box;box.m_rotate.set(shape.local);box.m_translate=shape.local.c;box.m_halfsize=shape.half;
            element->add_Box(box);
        }
    }
    shell->add_Element(element);shell->setMass(entry.descriptor.mass);
    shell->set_PhysicsRefObject(owner.get());
    const char* material=entry.descriptor.material.c_str();
    if(!GMLib.GetMaterial(material))material="objects\\small_box";
    shell->SetMaterial(material);
    // Opening/drop placeholders remain silent. Collision response still uses
    // the selected native material's friction, damping and restitution.
    shell->set_ContactCallback(nullptr);
    // Default angular air torque is an absolute 0.05 N*m per rad/s. With a
    // 35g tin's inertia (~0.000025 kg*m^2) and 10ms steps, explicit damping
    // overshoots zero and feeds spin back into ground contacts. Native dynamic
    // scaling dissipates energy monotonically, independently of mass/inertia.
    shell->SetAirResistance(default_k_l,0.f);
    shell->set_DynamicScales(1.f,copvr::discardedPropAngularScale(fixed_step));
    Fvector worldCOM,extra,velocity=entry.linear;
    entry.pose.transform_dir(worldCOM,element->local_mass_Center());
    extra.crossproduct(entry.angular,worldCOM);velocity.add(extra);
    shell->Activate(entry.pose,velocity,entry.angular,false);
    shell->SetAllGeomTraced(); // Native geometry motion traces, including thin caps/lids.
    shell->set_ApplyByGravity(true);
    shell->Update(); // No kinematics callback exists to finish native activation.
    entry.owner=std::move(owner);
    auto& state=manager();++state.created;
    Msg("* CoPVR native prop: created=%u destroyed=%u live=%u shapes=%u mass=%.3f",state.created,state.destroyed,
        state.created-state.destroyed,unsigned(entry.descriptor.shapes.size()),entry.descriptor.mass);
}
void sampleEntry(NativeDiscardedPhysics& entry) {
    // Element interpolation consumes its flUpdate flag. Calling it once in
    // collect and again in a pool update would replace the interpolated result
    // with an unsmoothed ODE transform during the same frame.
    if(!entry.owner||entry.sampledFrame==Device.dwFrame||!safeWorld()||entry.world!=currentWorld())return;
    entry.owner->m_pPhysicsShell->InterpolateGlobalTransform(&entry.pose);
    entry.owner->XFORM()=entry.pose;entry.owner->updateActorSeparation();entry.sampledFrame=Device.dwFrame;
}
}

NativeDiscardedPhysicsHandle createNativeDiscardedPhysics(const NativeDiscardedDescriptor& descriptor,
    const Fmatrix& pose,const Fvector& linear,const Fvector& angular,u16 ownerActorId) {
    Fbox bounds;
    if(!currentWorld()||!_valid(pose)||!_valid(linear)||!_valid(angular)||!validDescriptor(descriptor,bounds)) {
        Msg("! CoPVR native prop: rejected invalid descriptor or missing physics world");return {};
    }
    auto entry=std::make_shared<NativeDiscardedPhysics>();entry->descriptor=descriptor;entry->bounds=bounds;
    entry->pose=pose;entry->linear=linear;entry->angular=angular;entry->world=currentWorld();entry->actorId=ownerActorId;
    manager().entries.push_back(entry);buildEntry(*entry);return entry;
}
bool sampleNativeDiscardedPhysics(const NativeDiscardedPhysicsHandle& entry,Fmatrix& pose) {
    if(!entry||entry->retired)return false;
    sampleEntry(*entry);
    pose=entry->pose;return true;
}
bool sampleDiscardedVelocity(const NativeDiscardedPhysicsHandle& entry,Fvector& linear,Fvector& angular) {
    if(!entry || entry->retired || !entry->owner || !safeWorld() || entry->world!=currentWorld()) return false;
    auto* shell=entry->owner->m_pPhysicsShell;
    if(!shell || !shell->isActive()) return false;
    shell->get_LinearVel(linear);
    shell->get_AngularVel(angular);
    return true;
}
void collectNativeDiscardedPhysics() {
    auto& entries=manager().entries;
    for(auto it=entries.begin();it!=entries.end();) {
        auto& entry=**it;
        if(it->use_count()==1)entry.retired=true;
        if(entry.retired) {
            if(destroyEntry(entry)) { it=entries.erase(it);continue; }
        } else {
            buildEntry(entry);
            sampleEntry(entry);
        }
        ++it;
    }
}
bool clearNativeDiscardedPhysics() {
    auto& entries=manager().entries;
    for(auto& entry:entries)entry->retired=true;
    collectNativeDiscardedPhysics();
    if(!entries.empty()) {
        Msg("! CoPVR native prop: cleanup deferred, %u shells; retry BEFORE physics-world destruction",unsigned(entries.size()));
        return false;
    }
    return true;
}
}
