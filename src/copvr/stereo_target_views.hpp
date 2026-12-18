#pragma once
#include "layered_texture_views.hpp"
#include <cstring>
#include <string_view>
namespace copvr::stereotarget {
namespace engine=::xray::render::RENDER_NAMESPACE;
inline std::vector<engine::CRT*> targets;
void validateEngineTargets();
inline bool requested(){static const bool on=std::strstr(Core.Params,"-copvr_stereo_views")!=nullptr;return on;}
inline layerview::TextureViewFn viewFunction(){
    static const auto fn=[]()->layerview::TextureViewFn{
        GLint n{};glGetIntegerv(GL_NUM_EXTENSIONS,&n);bool supported=false;
        for(GLint i=0;i<n;++i)if(std::strcmp((const char*)glGetStringi(GL_EXTENSIONS,i),"GL_OES_texture_view")==0)supported=true;
        if(!supported||!glTextureViewOES)return nullptr;
        return +[](GLuint a,GLenum b,GLuint c,GLenum d,GLuint e,GLuint f,GLuint g,GLuint h){glTextureViewOES(a,b,c,d,e,f,g,h);};
    }();return fn;
}
inline bool eyeTarget(std::string_view name){
    if(name.substr(0,11)=="$user$base_")return true;
    constexpr const char* names[]={"$user$depth","$user$msaadepth","$user$position","$user$normal","$user$albedo",
        "$user$accum","$user$accum_temp","$user$generic","$user$generic0","$user$generic0_r","$user$generic1","$user$generic1_r",
        "$user$generic2","$user$forward","$user$bloom1","$user$bloom2","$user$half_depth","$user$ssao_temp"};
    return std::find(std::begin(names),std::end(names),name)!=std::end(names);
}
inline bool automatic(std::string_view name){return requested()&&!engine::RImplementation.o.msaa&&eyeTarget(name)&&viewFunction();}
inline void remove(engine::CRT* rt){targets.erase(std::remove(targets.begin(),targets.end(),rt),targets.end());}
inline bool lensOverride=false;
inline void select(int view){
    if(lensOverride && view>=2)return;
    if(targets.empty())return;
    // Optics is completed and copied before normal eyes; its scratch layer may
    // be reused just as the old single 2D scratch targets were reused.
    const unsigned eye=view==1?1:0;
    for(auto* rt:targets){rt->set_slice_write(0,eye);rt->set_slice_read(eye);}
}
}
