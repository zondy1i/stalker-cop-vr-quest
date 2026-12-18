#pragma once
#include "game_vr_controls.hpp"
#include "native_discarded_physics.hpp"

namespace copvr_game {
inline void discardedCylinder(NativeDiscardedDescriptor& d,float radius,float height,float y) {
    NativeDiscardedShape shape;shape.type=NativeDiscardedShape::Type::Cylinder;
    shape.radius=radius;shape.height=height;shape.local.c.set(0,y,0);d.shapes.push_back(shape);
}
inline void discardedBox(NativeDiscardedDescriptor& d,const Fvector& lo,const Fvector& hi,const Fmatrix& frame) {
    NativeDiscardedShape shape;shape.type=NativeDiscardedShape::Type::Box;shape.local=frame;
    Fvector center;center.add(lo,hi);center.mul(.5f);frame.transform_tiny(shape.local.c,center);
    shape.half.sub(hi,lo);shape.half.mul(.5f);d.shapes.push_back(shape);
}
inline NativeDiscardedDescriptor discardedConsumableDescriptor(copvr::ConsumableProp kind) {
    NativeDiscardedDescriptor d;using Kind=copvr::ConsumableProp;
    if(kind==Kind::Bottle) {
        d.mass=.35f;d.material="objects\\glass";d.visualModel="copvr\\consumables\\vodka_body";
        // Full-width body, shoulder, and narrow neck. A whole-bottle box cannot roll.
        discardedCylinder(d,.038868f,.149f,.07473f);
        discardedCylinder(d,.028f,.033f,.1655f);
        discardedCylinder(d,.0187f,.085f,.223f);
    } else if(kind==Kind::BottleCap) {
        d.mass=.02f;d.material="objects\\tin_can";d.visualModel="copvr\\consumables\\vodka_cap";
        // The visual is centred on the detached cap, not at the bottle's old COM.
        discardedCylinder(d,.018506f,.0322f,0.f);
    } else if(kind==Kind::Energy) {
        d.mass=.035f;d.material="objects\\tin_can";d.visualModel="copvr\\consumables\\energy_open";
        discardedCylinder(d,.037794f,.175435f,.0877175f);
    } else if(kind==Kind::Conserva) {
        d.mass=.08f;d.material="objects\\tin_can";d.visualModel="copvr\\consumables\\conserva_open_empty";
        constexpr float scale=copvr::conservaModelScale;
        discardedCylinder(d,.07064f*scale,(.055483f-.001676f)*scale,.0285795f*scale);
        Fmatrix lid;lid.rotateX(deg2rad(-105.f));lid.c.set(0,.0549f*scale,0);
        discardedBox(d,Fvector().set(-.06869f*scale,-.00075f,0),
            Fvector().set(.068265f*scale,.00085f,.068565f*scale),lid);
    }
    return d;
}
inline NativeDiscardedDescriptor discardedAi2Descriptor(SyretteVariant variant,float lidDegrees) {
    NativeDiscardedDescriptor d;d.mass=.08f;d.material="objects\\small_box";
    d.visualModel=variant==SyretteVariant::Army?"copvr\\ai2\\ai2_body_arm":
        (variant==SyretteVariant::Scientific?"copvr\\ai2\\ai2_body_sci":"copvr\\ai2\\ai2_body_med");
    Fmatrix body;body.identity();
    // Same frames and measured bounds as VrAi2Visuals::renderCase. The lid is
    // part of this rigid body, so its open half also collides with the ground.
    discardedBox(d,Fvector().set(-.045129f,-.011325f,-.051725f),
        Fvector().set(.045158f,.002998f,.051725f),body);
    Fmatrix lid;lid.rotateX(deg2rad(_max(0.f,_min(135.f,lidDegrees))));
    lid.c.set(0,-.00474f,.04658f);
    discardedBox(d,Fvector().set(-.04532f,-.003159f,-.098328f),
        Fvector().set(.044524f,.016468f,.005184f),lid);
    return d;
}
}
