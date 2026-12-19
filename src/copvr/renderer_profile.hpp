#pragma once
#include "vr_profile.hpp"
#include "vr_bridge_api.h"
#include "gl_submit_api.hpp"
#include "multiview_timing.hpp"
#if defined(XR_PLATFORM_ANDROID)
extern "C" void copvr_batch_stage(const char*,int);
#endif
namespace copvr {
inline ProfileTrace& rendererTrace(){static ProfileTrace trace("renderer");return trace;}
class RendererProfilePass {
    using Marker=void(*)(const char*,int);
    ProfileTrace& trace_;
    std::string name_;
    uint64_t frame_{}; double start_{}; Marker marker_{};
    bool active_{};
public:
    RendererProfilePass(const char* stage,int view,uint64_t frame,bool gpu=true):trace_(rendererTrace()),frame_(frame) {
        if(!profileMayRecord()||!profileDetailedFrame(frame)||!trace_.enabled())return;
        active_=true;
        const char* names[]={"eye0.","eye1.","optic0.","optic1."};
        name_=std::string(view>=0&&view<4?names[view]:"other.")+stage;
        if(gpu) {
#if defined(__ANDROID__) || defined(XR_PLATFORM_ANDROID)
            if(!multiviewGpuTimersDisabled)marker_=+[](const char* n,int o){
                struct Call{const char* name;int opening;} call{n,o};
                copvr_gl_submit_invoke(+[](void* p){const auto& c=*static_cast<Call*>(p);copvr_profile_stage(c.name,c.opening);},&call);
            };
#if defined(XR_PLATFORM_ANDROID)
            else marker_=copvr_batch_stage;
#endif
#elif defined(_WIN32)
            const auto module=GetModuleHandleA("copvr_bridge.dll");
            if(module)marker_=reinterpret_cast<Marker>(GetProcAddress(module,"copvr_profile_stage"));
#endif
        }
        start_=profileClockMs();
        if(marker_)marker_(name_.c_str(),1);
    }
    ~RendererProfilePass(){
        if(!active_)return;
        if(marker_)marker_(name_.c_str(),0);
        trace_.record(name_.c_str(),frame_,start_,profileClockMs()-start_);
    }
};
}
