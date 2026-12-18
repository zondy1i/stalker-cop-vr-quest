#pragma once
#include "game_vr_grenade.hpp"

namespace copvr_game {
struct GrenadeMeshes {
    IRenderVisual *body=nullptr, *pin=nullptr;
    bool tried=false;
    bool load(int model) {
        if(!tried) {
            tried=true;
            body=VrRigPouchVisuals::tryLoad(model==0?"copvr\\grenades\\f1_body":"copvr\\grenades\\rgd5_body");
            pin=VrRigPouchVisuals::tryLoad(model==0?"copvr\\grenades\\f1_pin":"copvr\\grenades\\rgd5_pin");
            Msg("* CoPVR: grenade meshes model=%d body=%d pin=%d",model,body!=nullptr,pin!=nullptr);
        }
        return body&&pin;
    }
    void clear() {
        if(body&&GEnv.Render) GEnv.Render->model_Delete(body);
        if(pin&&GEnv.Render) GEnv.Render->model_Delete(pin);
        *this=GrenadeMeshes{};
    }
};
inline GrenadeMeshes& grenadeMeshes(int model) { static GrenadeMeshes data[2]; return data[model]; }
inline void clearGrenadeVisuals() {
    for(int i=0;i<2;++i) grenadeMeshes(i).clear();
    grenadeDraw()=GrenadeDraw{};
    grenadePin()=GrenadePin{};
}

inline void prepareGrenadeDraw(attachable_hud_item* item,const CopVrControls& controls,const Fmatrix& camera) {
    auto& draw=grenadeDraw();
    draw=GrenadeDraw{};
    auto& state=grenadePin();
    if(state.owner<0) return;
    const int side=state.owner;
    Fmatrix aim; Fvector grip;
    if(item&&item->m_parent_hud_item&&item->m_parent_hud_item->object().ID()==state.id&&
       side==primaryHand()&&hand(controls,side,camera,aim,grip)) {
        const int model=item->m_sect_name=="grenade_f1_hud"?0:item->m_sect_name=="grenade_rgd5_hud"?1:-1;
        if(model<0||!item->m_model||!grenadeMeshes(model).load(model)) return;
        const u16 body=item->m_model->LL_BoneID("body");
        if(body==BI_NONE) return;
        draw.model=state.model=model;
        draw.bodyVisible=true;
        draw.body.mul_43(item->m_item_transform,item->m_model->LL_GetBoneInstance(body).mRenderTransform);
        if(!state.removed) {
            // Loop centres in bind space, matching split.py's pivots.
            const auto center=model==0?Fvector().set(-.012404f,.073023f,.010549f):Fvector().set(-.016298f,.070531f,.013165f);
            draw.pin=draw.body;
            draw.body.transform_tiny(draw.pin.c,center);
            aim.c=grip;
            Fmatrix inverse; inverse.invert(aim);
            state.socket.mul_43(inverse,draw.pin);
            state.socketValid=true;
            draw.pinVisible=true;
            Fmatrix other; Fvector otherGrip;
            if(state.pulling&&hand(controls,1-side,camera,other,otherGrip)) {
                Fvector offset; aim.transform_dir(offset,state.drag);
                draw.hand=1-side;
                // Gradually transfer roll from the HUD mesh to the pulling
                // glove. Use the same fit on both sides of the detach event.
                Fmatrix target; target.mul_43(other,pinInPalm(model,draw.hand));
                Fquaternion seated,held,rotation;
                seated.set(draw.pin); held.set(target);
                const float t=_min(1.f,state.drag.magnitude()/.060f);
                rotation.slerp(seated,held,t*t*(3.f-2.f*t));
                Fvector position; position.add(draw.pin.c,offset);
                draw.pin.mk_xform(rotation,position);
            }
        }
    }
    if(state.model<0||!state.removed) return;
    draw.model=state.model;
    if(state.heldBy>=0&&hand(controls,state.heldBy,camera,aim,grip)) {
        aim.c=trackedPalm(aim,grip,state.heldBy);
        draw.hand=state.heldBy;
        draw.pin=state.carried(aim);
        draw.pinVisible=true;
    } else if(state.falling) {
        const float t=float(Device.dwTimeGlobal-state.droppedAt)*.001f;
        Fmatrix spin; spin.rotateX(t*9.f);
        draw.pin.mul_43(state.dropPose,spin);
        draw.pin.c.y-=4.905f*t*t;
        draw.pinVisible=t<.42f;
    }
}

inline void drawGrenadeParts(u32 context,IRenderable* root) {
    const auto& draw=grenadeDraw();
    if(draw.model<0) return;
    const auto& meshes=grenadeMeshes(draw.model);
    if(draw.bodyVisible) VrRigPouchVisuals::draw(meshes.body,draw.body,1,1,1,context,root);
    if(draw.pinVisible) VrRigPouchVisuals::draw(meshes.pin,draw.pin,1,1,1,context,root);
}
}
