#pragma once
#include "game_vr_controls.hpp"
#include "game_vr_posture.hpp"
#include "use_hint.hpp"
namespace copvr_game {
struct InteractionHand { int side=copvr::dominantHand(); bool available[2]={true,true}; };
inline InteractionHand& interactionHand() { static InteractionHand value; return value; }
struct InteractionPrompt {
    copvr::hint::Icon icon=copvr::hint::Icon::Hidden;
    u16 id=u16(-1);
    int side=-1;
    Fvector point{};
    u32 frame=0;
};
inline InteractionPrompt& interactionPrompt() { static InteractionPrompt value; return value; }
// Actor camera contains stick rotation only. Use both pitch and yaw of the
// tracked head for the shared stereo label, never for the hand's use ray.
inline Fmatrix promptView(const Fmatrix& camera) {
    CopVrHead h{};
    if(!postureHead(h)) return camera;
    Fvector eye,forward,up,right;
    camera.transform_tiny(eye,Fvector().set(h.position[0],h.position[1],h.position[2]));
    camera.transform_dir(forward,Fvector().set(h.direction[0],h.direction[1],h.direction[2]));
    camera.transform_dir(up,Fvector().set(h.up[0],h.up[1],h.up[2]));
    forward.normalize_safe();
    right.crossproduct(up,forward); right.normalize_safe();
    if(right.square_magnitude()<.5f) return camera;
    up.crossproduct(forward,right);
    Fmatrix view;
    view.set(right,up,forward,eye);
    return view;
}
inline int interactionRay(const CopVrControls& controls,const Fmatrix& camera,Fvector& origin,Fvector& direction) {
    auto& state=interactionHand();
    for(int side:{state.side,1-state.side}) {
        if(!state.available[side]) continue;
        Fmatrix aim; Fvector grip;
        if(hand(controls,side,camera,aim,grip)) { origin=aim.c; direction=aim.k; return side; }
    }
    return -1; // Never aim world interactions from the head when tracking is unavailable.
}
}
