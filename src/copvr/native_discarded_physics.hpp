#pragma once
#include "xrCore/_matrix.h"
#include <memory>
#include <string>
#include <vector>

namespace copvr_game {
struct NativeDiscardedShape {
    enum class Type { Box, Cylinder };
    Type type=Type::Box;
    // Rigid model-local frame; cylinder axis is local.j. All dimensions in metres.
    Fmatrix local;
    Fvector half;
    float radius=0.f,height=0.f;
    NativeDiscardedShape() { local.identity();half.set(0,0,0); }
};
struct NativeDiscardedDescriptor {
    std::vector<NativeDiscardedShape> shapes;
    float mass=.1f;
    std::string material="objects\\small_box";
    std::string visualModel; // Optional bounds/debug model; never independently rendered.
};
class NativeDiscardedPhysics;
using NativeDiscardedPhysicsHandle=std::shared_ptr<NativeDiscardedPhysics>;

// Linear velocity is measured at the model origin; creation adds omega x COM.
// The manager holds a separate reference and retires a shell after its last
// external handle is reset. Unsafe physics phases defer creation/destruction.
NativeDiscardedPhysicsHandle createNativeDiscardedPhysics(const NativeDiscardedDescriptor& descriptor,
    const Fmatrix& pose,const Fvector& linear,const Fvector& angular,u16 ownerActorId);
bool sampleNativeDiscardedPhysics(const NativeDiscardedPhysicsHandle& handle,Fmatrix& pose);
bool sampleDiscardedVelocity(const NativeDiscardedPhysicsHandle& handle,Fvector& linear,Fvector& angular);
void collectNativeDiscardedPhysics();
// Call before the level's physics world is destroyed. False means destruction
// was deferred because the world is processing/frozen; retry in a safe phase.
bool clearNativeDiscardedPhysics();
}
