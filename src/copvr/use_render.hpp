#pragma once
#if defined(XR_PLATFORM_ANDROID)
#include "temporal_api.hpp"
#endif
#include "use_hand.hpp"
#include "game_vr_arms.hpp"
#include "Include/xrRender/Kinematics.h"
namespace copvr_game {
// Draw with the same wrist sample that skinned the glove. Reading the
// controller again can move a prop away from its fingers during a fast turn.
inline bool visibleUsePalm(const CopVrControls& controls,int side,const Fmatrix& camera,Fmatrix& palm) {
    const auto& wrist=trackedWristWorld();
    const auto& socket=palmSockets()[side];
    if(socket.valid && wrist.valid[side] && wrist.frame[side]==Device.dwFrame){
        Fmatrix inverse;
        inverse.invert(socket.wristFromGrip);
        palm.mul_43(wrist.pose[side],inverse);
        wrist.pose[side].transform_tiny(palm.c,socket.boneLocal);
        return true;
    }
    return usePalm(controls,side,camera,palm);
}
struct UseVisuals {
    // Separate visual per simultaneous instance. The renderer deduplicates by visual marker.
    IRenderVisual* slots[2+spentPackSlots][Ana+1][22]{};
    void destroy(){
        for(auto& side:slots)for(auto& kind:side)for(auto& v:kind)if(v){GEnv.Render->model_Delete(v);v=nullptr;}
    }
    void submit(int side,UseId kind,unsigned slot,const char* suffix,Fmatrix pose,u32 context,IRenderable* root) {
        if(kind<Loaf||kind>Ana||slot>=22)return;
        auto& v=slots[side][kind][slot];
        if(!v){string_path base;useModelPath(base,sizeof(base),kind,suffix);v=GEnv.Render->model_Create(base);}
        if(!v)return;
        if(auto bones=v->dcast_PKinematics())bones->CalculateBones(TRUE);
#if defined(XR_PLATFORM_ANDROID)
        copvr_temporal_local(Device.dwFrame, v);
#endif
        GEnv.Render->add_Visual(context,root,v,pose);
    }
    void render(const Fmatrix& camera,const CopVrControls* controls,u32 context,IRenderable* root) {
        for(unsigned i=0;i<spentPackSlots;i++){
            const auto& p=spentPacks()[i];
            if(!p.physics||copvr::discardedPropExpired(Device.dwTimeGlobal,p.until))continue;
            Fmatrix body=p.pose;
            body.i.mul(p.scale);body.j.mul(p.scale);body.k.mul(p.scale);
            if(p.kind==FoilStrip)submit(2+i,Ana,5,"strip",body,context,root);
            else if(p.kind==Ana)submit(2+i,Ana,3,"spent",body,context,root);
            else{
                string32 suffix;xr_sprintf(suffix,"left%u",p.count);
                submit(2+i,p.kind,p.count,suffix,body,context,root);
            }
        }
        if(!controls)return;
        for(int s=0;s<2;s++){
            const UseHand& u=useHands()[s];if(!useFresh(u))continue;
            Fmatrix palm;if(!visibleUsePalm(*controls,s,camera,palm))continue;
            const UseId k=u.kind;const auto body=useWorld(palm,usePose[k][s]);
            if(k==SmallCap){submit(s,Hercules,3,"cap",body,context,root);continue;}
            if(k==FoilStrip){submit(s,Ana,5,"strip",body,context,root);continue;}
            if(k==Hercules){
                if(!u.opened && u.angular<=0.f)submit(s,k,0,"full",body,context,root);
                else {
                    submit(s,k,1,"body",body,context,root);
                    if(!u.opened)submit(s,k,2,"cap",useCapPose(body,u.angular),context,root);
                }
                continue;
            }
            if(k==Ana){
                static constexpr const char* names[]={"full","notch","torn","spent"};
                const unsigned stage=u.count?3:u.tear;
                submit(s,k,stage,names[stage],body,context,root);
            }else{
                string32 suffix;
                if(u.count)xr_sprintf(suffix,"left%u",u.count);else xr_strcpy(suffix,"full");
                submit(s,k,u.count,suffix,body,context,root);
            }
            Fmatrix open;
            if(!u.count||u.empty||u.pending||!visibleUsePalm(*controls,1-s,camera,open))continue;
            for(unsigned i=0;i<u.count && i<doseCount[k];i++){
                auto pill=useWorld(open,usePillPose[k-Coagulant][i][1-s]);
                submit(s,k,11+i,"pill0",pill,context,root);
            }
        }
    }
};
inline UseVisuals& useVisuals(){static UseVisuals value;return value;}
}
