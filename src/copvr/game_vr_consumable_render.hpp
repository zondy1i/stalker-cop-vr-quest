#pragma once
#if defined(XR_PLATFORM_ANDROID)
#include "temporal_api.hpp"
#endif
#include "game_vr_controls.hpp"
#include "xrGame/eatable_item.h"
#include "Include/xrRender/Kinematics.h"
namespace copvr_game {
struct VrConsumableVisuals {
    // Independent instances: hands 0..1, belt 2..5, discarded props 6..21.
    static constexpr int instances=22,parts=12;
    IRenderVisual* visuals[instances][parts]{};
    bool checked[instances][parts]{};
    enum Part { CanBody,CanLid,Meat,CutMark,BottleBody,Cap,EnergyBody,Tab,Seal,Rivet,EmptyCan,EmptyEnergy };
    static const char* model(int part) {
        static const char* names[parts]={"conserva_body","conserva_lid","conserva_meat","conserva_cut_mark",
            "vodka_body","vodka_cap","energy_body","energy_tab","energy_seal","energy_rivet","conserva_open_empty","energy_open"};
        return names[part];
    }
    IRenderVisual* ensure(int instance,int part) {
        if(instance<0||instance>=instances||part<0||part>=parts)return nullptr;
        if(!checked[instance][part]) {
            checked[instance][part]=true;string_path name,file;
            xr_sprintf(name,"copvr\\consumables\\%s",model(part));xr_sprintf(file,"%s.ogf",name);
            if(FS.exist("$game_meshes$",file))visuals[instance][part]=GEnv.Render->model_Create(name);
        }
        return visuals[instance][part];
    }
    void destroy() {
        for(int i=0;i<instances;++i)for(int p=0;p<parts;++p) {
            if(visuals[i][p])GEnv.Render->model_Delete(visuals[i][p]);
            visuals[i][p]=nullptr;checked[i][p]=false;
        }
    }
    void draw(int instance,int part,const Fmatrix& pose,u32 context,IRenderable* root) {
        if(auto visual=ensure(instance,part)) {
            if(auto bones=visual->dcast_PKinematics())bones->CalculateBones(TRUE);
#if defined(XR_PLATFORM_ANDROID)
            copvr_temporal_local(Device.dwFrame, visual);
#endif
            Fmatrix transform=pose;GEnv.Render->add_Visual(context,root,visual,transform);
        }
    }
    static Fmatrix hinge(const Fmatrix& world,float radians,float x,float y,float z) {
        Fmatrix local,result;local.rotateX(radians);local.c.set(x,y,z);result.mul_43(world,local);return result;
    }
    void render(int instance,const HeldConsumableVisual& st,const Fmatrix& pose,u32 context,IRenderable* root) {
        using Kind=copvr::ConsumableProp;
        if(st.kind==Kind::BottleCap) { draw(instance,Cap,pose,context,root);return; }
        if(st.empty) {
            draw(instance,st.kind==Kind::Conserva?EmptyCan:(st.kind==Kind::Energy?EmptyEnergy:BottleBody),pose,context,root);return;
        }
        if(st.kind==Kind::Conserva) {
            draw(instance,CanBody,pose,context,root);draw(instance,Meat,pose,context,root);
            const Fmatrix lid=hinge(pose,deg2rad(-st.lidDeg),0,.0549f*copvr::conservaModelScale,0);draw(instance,CanLid,lid,context,root);
            if(st.stage==copvr::CanStage::Cut)draw(instance,CutMark,pose,context,root);
        } else if(st.kind==Kind::Bottle) {
            draw(instance,BottleBody,pose,context,root);
            if(st.stage!=copvr::CanStage::Open) {
                Fmatrix cap,capWorld;cap.rotateY(st.capRotationSign*st.capRadians);
                cap.c.set(0,copvr::bottleCapHeight(st.capRadians),0);
                capWorld.mul_43(pose,cap);draw(instance,Cap,capWorld,context,root);
            }
        } else if(st.kind==Kind::Energy) {
            draw(instance,EnergyBody,pose,context,root);draw(instance,Rivet,pose,context,root);
            const Fmatrix tab=hinge(pose,deg2rad(st.lidDeg),0,.171743f,-.0015f);draw(instance,Tab,tab,context,root);
            const Fmatrix seal=hinge(pose,deg2rad(st.lidDeg*65.f/40.f),0,.170593f,.001f);draw(instance,Seal,seal,context,root);
        }
    }
    bool renderOnBelt(CInventoryItem* item,const Fmatrix& anchor,float size,int slot,u32 context,IRenderable* root) {
        auto food=smart_cast<CEatableItem*>(item);if(!food||slot<0||slot>=4)return false;
        const auto& state=food->VRConsumable();if(state.kind==copvr::ConsumableProp::None)return false;
        const int body=state.kind==copvr::ConsumableProp::Conserva?CanBody:(state.kind==copvr::ConsumableProp::Bottle?BottleBody:EnergyBody);
        if(!ensure(2+slot,body))return false;
        HeldConsumableVisual st;st.kind=state.kind;st.stage=state.stage;st.capRadians=state.capRadians;
        st.lidDeg=state.stage==copvr::CanStage::Open?(state.kind==copvr::ConsumableProp::Conserva?105.f:40.f):0.f;
        // Use the canonical closed body bounds. An opened lid must not shrink
        // the food on the vest or change its anchor when its native visual swaps.
        Fvector center,extent;
        if(state.kind==copvr::ConsumableProp::Conserva) { center.set(0,.02858f*copvr::conservaModelScale,0);extent.set(.14128f*copvr::conservaModelScale,.05381f*copvr::conservaModelScale,.14128f*copvr::conservaModelScale); }
        else if(state.kind==copvr::ConsumableProp::Bottle) { center.set(0,.13427f,0);extent.set(.07774f,.26855f,.07774f); }
        else { center.set(0,.08871f,0);extent.set(.07559f,.17345f,.07559f); }
        const float scale=size/_max(.01f,_max(extent.x,_max(extent.y,extent.z)));
        Fmatrix pose=anchor;pose.i.mul(scale);pose.j.mul(scale);pose.k.mul(scale);
        Fvector offset;pose.transform_dir(offset,center);pose.c.sub(offset);
        render(2+slot,st,pose,context,root);return true;
    }
    void renderHeldAndDiscarded(const Fmatrix& camera,const CopVrControls* controls,u32 context,IRenderable* root) {
        for(int side=0;side<2;++side) {
            const auto& st=heldConsumableVisuals()[side];
            if(!st.active||Device.dwFrame-st.activeFrame>2)continue;
            Fmatrix live=st.worldPose;
            if(controls) {
                Fmatrix aim;Fvector wrist;
                if(hand(*controls,side,camera,aim,wrist)) {
                    aim.c=trackedPalm(aim,wrist,side);live.mul_43(aim,st.localInHand);
                }
            }
            render(side,st,live,context,root);
        }
        for(int i=0;i<16;++i) {
            const auto& prop=discardedConsumables()[i];
            if(!prop.active||copvr::discardedPropExpired(Device.dwTimeGlobal,prop.until))continue;
            HeldConsumableVisual st;st.empty=true;st.kind=prop.kind;st.stage=copvr::CanStage::Open;
            st.lidDeg=prop.kind==copvr::ConsumableProp::Conserva?105.f:40.f;
            render(6+i,st,prop.pose,context,root);
        }
    }
};
inline VrConsumableVisuals& vrConsumableVisuals() { static VrConsumableVisuals value;return value; }
}
