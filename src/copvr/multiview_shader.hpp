#pragma once
#include "multiview_gl.hpp"
#include "multiview_shader_source.hpp"
#include "tree_stream_gl.hpp"
#include "tree_uniform_rows.hpp"
#include "world_leaf.hpp"
#if defined(XR_PLATFORM_ANDROID)
#include "terrain_occlusion_shader.hpp"
#include "r8.hpp"
#endif
#include "packed_tree_source.hpp"
#include "occlusion_shader_guard.hpp"
#include "solid_depth_plan.hpp"
#include "suite_clock.hpp"
#include "suite_shader.hpp"
#include "tile_post.hpp"
#include "light_resolve_shader.hpp"
#include "native_primary_resources.hpp"
#include "alpha_reject_source.hpp"
#include "material_packet_resources.hpp"
#include "Layers/xrRender/ResourceManager.h"
#include <string>
#include <cstring>
#include "Layers/xrRender/TextureDescrManager.h"
#include <unordered_map>

namespace copvr::multiview
{
namespace engine = ::xray::render::RENDER_NAMESPACE;
struct ViewProgram
{
    GLuint object{}, masked{},streamed{}, banked{}, packed{};
    GLuint rowObject{};
    GLuint leafObject{},leafCompact{};
    bool leafCommon{};
    GLint leafMask{-1},leafLastMask{-1},compactMask{-1},compactLastMask{-1};
    GLint rowLocation{-1},rowCount{},rowMask{-1},rowLastMask{-1};
    bool rowChecked{};
    GLuint alphaObject{};
    GLint alphaMask{-1};
    int alphaLastMask{-1};
    GLint packedBase{-1};
    unsigned packedLocation{copvr::packedtree::invalidAttribute};
    std::vector<std::pair<std::string,GLint>> packedAttributes;
    std::vector<std::pair<std::string,GLint>> bankAttributes,bankSamplers;
    GLint streamBase{-1};
    GLint packetBase{-1};
    bool tree{};
    bool terrain{};
    bool solidDepth{};
    bool tilePost{};
    GLuint alternate{};
    GLint alternateMask{-1};
    bool occlusionBounds{};
#if defined(XR_PLATFORM_ANDROID)
    bool groundOccluder{}, terrainLeaf{};
#endif
    std::vector<std::pair<std::string,GLint>> nativeAttributes;
    copvr::nativeprimary::Locations nativeLocations;
    bool nativeReady{};
    GLint maskLocation{-1};
    int lastMask{-1};
    GLint scalarMaskLocation{-1};
    int lastScalarMask{-1};
    const engine::SPass* sharedOwner{};
    u32 sharedFrame{u32(-1)};
    GLuint sharedObject{};
};
// Borrowed pointers have exactly the lifetime of PassTables::shared.
// Only static primary passes participate. Unknown handlers keep full eye setup.
struct PairedBindings
{
    bool checked{}, safe{};
    engine::R_constant* base{};
    engine::R_constant* material[2]{};
    engine::R_constant* detail[2]{};

    bool prepare(engine::ref_ctable* shared)
    {
        if (checked) return safe;
        checked = true;
        for (unsigned eye=0; eye<2; ++eye)
        {
            if (!shared[eye]) return false;
            for (const auto& entry : shared[eye]->table)
            {
                auto* c = entry._get();
                const char* name = c->name.c_str();
                if (c->type == engine::RC_sampler)
                {
                    if (std::strcmp(name,"s_base")==0)
                    {
                        if (base && !base->samp.equal(c->samp)) return false;
                        base = c;
                    }
                    continue;
                }
                // CBackend::set_Constants skips entries without an installed binder.
                // compatiblePair still checks that both tables agree on the handler.
                if (!c->handler) continue;
                if (std::strcmp(name,"L_material")==0) material[eye] = c;
                else if (std::strcmp(name,"dt_params")==0)
                {
                    Fvector4 unused;
                    if (!engine::CTextureDescrMngr::packet_detail(c->handler,unused)) return false;
                    detail[eye] = c;
                }
                else
                {
                    // Frame constants, identity-world transforms and the tree
                    // fields updated by FTreeVisual::Render for each instance.
                    static constexpr const char* allowed[] = {
                        "m_W","m_invW","m_V","m_P","m_WV","m_VP","m_WVP","m_texgen","mVPTexgen",
                        "fog_plane","fog_params","fog_color","timers","eye_position","eye_direction",
                        "eye_normal","L_sun_color","L_sun_dir_w","L_sun_dir_e","L_hemi_color",
                        "parallax","pos_decompression_params","pos_decompression_params2",
                        "m_AlphaRef","water_intensity","sun_shafts_intensity",
                        "L_ambient","screen_res","hemi_cube_pos_faces","hemi_cube_neg_faces",
                        "m_xform_v","m_xform","consts","wave","wind","c_scale","c_bias","c_sun"
                    };
                    bool known = false;
                    for (auto* key : allowed) if (std::strcmp(name,key)==0) { known=true; break; }
                    if (!known) return false;
                }
            }
        }
        // apply_lmaterial is a no-op without s_base.
        safe = (material[0]!=nullptr)==(material[1]!=nullptr);
        return safe;
    }
};
struct PassTables
{
    PairedBindings paired;
    engine::ref_ctable compactLeaves[2];
    GLuint source{};
    engine::ref_ctable shared[2], alpha[2], streamed[2], banked[2], packed[2], rows[2], leaves[2], masked, alternate;
};
// ResourceManager interns identical tables. For a different detail scale
// require identical slots, sampler assignments and all other setup handlers.
inline bool compatiblePair(PassTables& a, PassTables& b)
{
    if (!a.paired.prepare(a.shared) || !b.paired.prepare(b.shared)) return false;
    for (unsigned eye=0; eye<2; ++eye)
    {
        if (a.shared[eye]._get()==b.shared[eye]._get()) continue;
        const auto& left=a.shared[eye]->table;
        const auto& right=b.shared[eye]->table;
        if (left.size()!=right.size()) return false;
        for (size_t n=0; n<left.size(); ++n)
        {
            auto* x=left[n]._get();
            auto* y=right[n]._get();
            if (x==y) continue;
            if (x->name!=y->name || x->type!=y->type || x->destination!=y->destination ||
                !x->pp.equal(y->pp) || !x->samp.equal(y->samp)) return false;
            if (x->handler!=y->handler && !(x==a.paired.detail[eye] && y==b.paired.detail[eye])) return false;
        }
    }
    return true;
}
inline std::unordered_map<GLuint, ViewProgram> programs;
inline std::unordered_map<const engine::SPass*, PassTables> passTables;
inline std::unordered_map<GLuint,std::unordered_map<std::string,GLint>> uniformLocations;
inline bool validatingUniforms{}; // diagnostic scope marker, no uniform readback

// Reflect linked variants during loading. Creating a newly visible SPass table
// must not synchronously call the driver once for every constant in each eye.
inline void rememberUniformLocations(GLuint program)
{
    auto& locations=uniformLocations[program];locations.clear();
    GLint count{};glGetProgramiv(program,GL_ACTIVE_UNIFORMS,&count);
    for(GLint n=0;n<count;++n){
        char name[256]{};GLint size{};GLenum type{};
        glGetActiveUniform(program,n,sizeof name,nullptr,&size,&type,name);
        const std::string full(name);locations[full]=glGetUniformLocation(program,name);
        const auto array=full.find("[0]");
        if(array!=full.npos){
            const auto base=full.substr(0,array);
            if(array+3==full.size())locations[base]=locations[full];
            for(GLint i=1;i<size;++i){const auto element=base+"["+std::to_string(i)+"]"+full.substr(array+3);
                locations[element]=glGetUniformLocation(program,element.c_str());}
        }
    }
}
inline GLint cachedUniformLocation(GLuint program,const std::string& name)
{
    const auto p=uniformLocations.find(program);if(p==uniformLocations.end())return -1;
    const auto at=p->second.find(name);return at==p->second.end()?-1:at->second;
}

inline std::string shaderSource(GLuint shader)
{
    GLint length{}; glGetShaderiv(shader, GL_SHADER_SOURCE_LENGTH, &length);
    std::string text(length > 0 ? length : 0, '\0'); GLsizei written{};
    if (length) glGetShaderSource(shader, length, &written, text.data());
    text.resize(written); return text;
}
inline GLuint compileViewShader(GLenum kind, const std::string& source)
{
    const GLuint shader = glCreateShader(kind); const char* text = source.c_str();
    glShaderSource(shader, 1, &text, nullptr); glCompileShader(shader);
    GLint okay{}; glGetShaderiv(shader, GL_COMPILE_STATUS, &okay);
    if (okay) return shader;
    char log[4096]{}; glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
    Msg("! CoPVR multiview variant unavailable: %s", log); glDeleteShader(shader); return 0;
}
inline GLuint linkViewProgram(const std::string& vertex, const std::string& fragment)
{
    const auto vs = compileViewShader(GL_VERTEX_SHADER, vertex);
    const auto ps = compileViewShader(GL_FRAGMENT_SHADER, fragment);
    if (!vs || !ps)
    {
        if (vs) glDeleteShader(vs); if (ps) glDeleteShader(ps); return 0;
    }
    const GLuint program = glCreateProgram(); glAttachShader(program, vs); glAttachShader(program, ps);
    glLinkProgram(program); glDetachShader(program, vs); glDetachShader(program, ps);
    glDeleteShader(vs); glDeleteShader(ps);
    GLint okay{}; glGetProgramiv(program, GL_LINK_STATUS, &okay);
    if (!okay)
    {
        char log[4096]{}; glGetProgramInfoLog(program, sizeof(log), nullptr, log);
        Msg("! CoPVR multiview link unavailable: %s", log); glDeleteProgram(program); return 0;
    }
    engine::g_uniformShadow.Forget(program);
    rememberUniformLocations(program);
    return program;
}
inline bool floatUniform(GLenum type)
{
    return type == GL_FLOAT || type == GL_FLOAT_VEC2 || type == GL_FLOAT_VEC3 ||
        type == GL_FLOAT_VEC4 || type == GL_FLOAT_MAT4x3 || type == GL_FLOAT_MAT4;
}
inline bool samplerUniform(GLenum type)
{
    return type == GL_SAMPLER_2D || type == GL_SAMPLER_CUBE || type == GL_SAMPLER_2D_SHADOW ||
        type == GL_SAMPLER_3D || type == GL_SAMPLER_2D_ARRAY;
}
inline bool initializeUniformLayout(GLuint original, GLuint variant, bool shared, bool tree = false,bool streamed=false,bool common=false,GLint* rowCount=nullptr)
{
    GLint previous{}, count{}; glGetIntegerv(GL_CURRENT_PROGRAM, &previous);
    glGetProgramiv(variant, GL_ACTIVE_UNIFORMS, &count); glUseProgram(variant);
    bool supported = true;
    for (GLint i = 0; i < count; ++i)
    {
        char name[256]{}; GLint size{}; GLenum type{};
        glGetActiveUniform(variant, i, sizeof(name), nullptr, &size, &type, name);
        std::string variable(name);
        if (const auto array = variable.find('['); array != std::string::npos) variable.resize(array);
        if (variable == "copvr_eye_mask") continue;
        if(rowCount && variable=="copvr_tree_words"){
            if(type!=GL_FLOAT_VEC4 || size<4 || size>15 || *rowCount){supported=false;break;}
            *rowCount=size;
            continue;
        }
        if(streamed&&!rowCount&&variable=="copvr_tree_base")continue;
        const bool pair = variable.rfind("copvr_mv_", 0) == 0;
        const std::string source = pair ? variable.substr(9) : variable;
        if(streamed&&copvr::treestream::objectUniform(source)){supported=false;break;}
        const auto location = glGetUniformLocation(original, source.c_str());
        const bool scalarTree = ((tree && treeScalarUniform(variable)) || (common && gbufferCommonUniform(variable))) && !pair && size == 1 && floatUniform(type);
        if (location < 0 || (shared && !samplerUniform(type) && !scalarTree && (!pair || size != 2 || !floatUniform(type))))
        { supported = false; break; }
        if (samplerUniform(type))
        {
            if (size != 1) { supported = false; break; }
            GLint stage{}; glGetUniformiv(original, location, &stage);
            glUniform1i(glGetUniformLocation(variant, name), stage);
        }
    }
    glUseProgram(previous); return supported;
}
inline bool rowTrialRequested()
{
    static const bool enabled=std::getenv("COPVR_PROFILE_DIR") &&
        copvr::treestream::flag(Core.Params,"-copvr_joint_static_validate") &&
        copvr::treestream::flag(Core.Params,"-copvr_tree_rows_ab");
    return enabled;
}
inline void prepareRows(GLuint original,ViewProgram& candidate,const std::string& vertex,const std::string& fragment)
{
    const auto source=copvr::treerows::patch(viewShader(vertex,true,true));
    if(source.empty())return;
    const auto obj=linkViewProgram(source,viewShader(fragment,false,true));
    if(!obj)return;
    GLint count=0;
    const auto location=cachedUniformLocation(obj,"copvr_tree_words[0]");
    const auto mask=cachedUniformLocation(obj,"copvr_eye_mask");
    bool valid=location>=0 && mask>=0 &&
        initializeUniformLayout(original,obj,true,true,true,false,&count) && count>0;
    // The original VAO is reused. Reject programs whose attributes moved.
    GLint n{};glGetProgramiv(obj,GL_ACTIVE_ATTRIBUTES,&n);
    for(GLint i=0;valid && i<n;++i){
        GLchar name[256]{};GLint size{};GLenum type{};
        glGetActiveAttrib(obj,i,sizeof name,nullptr,&size,&type,name);
        if(std::strncmp(name,"gl_",3)==0)continue;
        const auto loc=glGetAttribLocation(obj,name);
        valid=loc>=0 && loc==glGetAttribLocation(candidate.object,name);
    }
    if(!valid){
        uniformLocations.erase(obj);engine::g_uniformShadow.Forget(obj);glDeleteProgram(obj);
        return;
    }
    candidate.rowObject=obj;candidate.rowLocation=location;candidate.rowCount=count;candidate.rowMask=mask;
}
inline void prepareBanked(GLuint original,ViewProgram& candidate,const std::string& vertex,const std::string& fragment)
{
    if(!std::strstr(Core.Params,"-copvr_material_packets"))return;
    static const bool caps=copvr::materialpacket::capable();if(!caps)return;
    GLint count{};glGetProgramiv(original,GL_ACTIVE_ATTRIBUTES,&count);std::vector<std::string> attributes,samplers;
    for(GLint n=0;n<count;++n){char name[256]{};GLint size{};GLenum type{};glGetActiveAttrib(original,n,sizeof name,nullptr,&size,&type,name);
        const auto location=glGetAttribLocation(original,name);if(location<0||std::strncmp(name,"gl_",3)==0)continue;
        if(size!=1)return;attributes.emplace_back(name);candidate.bankAttributes.push_back({name,location});}
    glGetProgramiv(original,GL_ACTIVE_UNIFORMS,&count);
    for(GLint n=0;n<count;++n){char name[256]{};GLint size{};GLenum type{};glGetActiveUniform(original,n,sizeof name,nullptr,&size,&type,name);
        if(type!=GL_SAMPLER_2D)continue;if(size!=1)return;GLint unit{};glGetUniformiv(original,glGetUniformLocation(original,name),&unit);
        if(unit<0||unit>=engine::CTexture::mtMaxCombinedShaderTextures)return;
        samplers.emplace_back(name);candidate.bankSamplers.push_back({name,unit});}
    auto adapted=copvr::materialpacket::vertex(viewShader(vertex,true,candidate.tree),candidate.tree,attributes);
    auto fs=copvr::materialpacket::fragment(viewShader(fragment,false,candidate.tree),samplers);
    if(adapted.source.empty()||fs.empty())return;
    // The canonical rows follow source declaration order, not reflection order.
    std::vector<std::pair<std::string,GLint>> ordered;
    for(const auto& a:adapted.attributes){const auto location=glGetAttribLocation(original,a.name.c_str());if(location<0)return;ordered.push_back({a.name,location});}
    candidate.bankAttributes=std::move(ordered);candidate.banked=linkViewProgram(adapted.source,fs);if(!candidate.banked)return;
    GLint previous{};glGetIntegerv(GL_CURRENT_PROGRAM,&previous);glUseProgram(candidate.banked);
    const auto mask=glGetUniformLocation(candidate.banked,"copvr_eye_mask");if(mask>=0)glUniform1i(mask,3);
    bool good=true;glGetProgramiv(candidate.banked,GL_ACTIVE_UNIFORMS,&count);
    for(GLint n=0;n<count;++n){char name[256]{};GLint size{};GLenum type{};glGetActiveUniform(candidate.banked,n,sizeof name,nullptr,&size,&type,name);std::string variable(name);
        if(variable.rfind("copvr_pool_",0)==0){const auto slot=std::strtoul(name+11,nullptr,10);if(slot>=candidate.bankSamplers.size()){good=false;break;}glUniform1i(glGetUniformLocation(candidate.banked,name),candidate.bankSamplers[slot].second);continue;}
        if(variable=="copvr_eye_mask"||variable=="copvr_packet_base")continue;
        if(auto pos=variable.find('[');pos!=variable.npos)variable.resize(pos);
        const bool pair=variable.rfind("copvr_mv_",0)==0;const auto source=pair?variable.substr(9):variable;
        const auto location=glGetUniformLocation(original,source.c_str());
        if(location<0||(!samplerUniform(type)&&!(candidate.tree&&treeScalarUniform(variable))&&(!pair||size!=2||!floatUniform(type)))){good=false;break;}
        if(samplerUniform(type)){GLint unit{};glGetUniformiv(original,location,&unit);glUniform1i(glGetUniformLocation(candidate.banked,name),unit);}
    }
    candidate.packetBase=glGetUniformLocation(candidate.banked,"copvr_packet_base");
    if(candidate.packetBase<0)good=false;
    glUseProgram(previous);if(!good){glDeleteProgram(candidate.banked);candidate.banked=0;}
}
inline bool gbufferSharedRequested()
{
    static const bool enabled = copvr::treestream::flag(Core.Params,"-copvr_gbuffer_shared") ||
        copvr::treestream::flag(Core.Params,"-copvr_gbuffer_shared_ab");
    return enabled;
}
// Both experiments use the same alternate program slot. Never stack them.
inline bool alphaRequested()
{
    if (gbufferSharedRequested()) return true;
    return copvr::treestream::flag(Core.Params,"-copvr_alpha_reject") ||
        copvr::treestream::flag(Core.Params,"-copvr_alpha_reject_ab");
}
inline void prepareAlpha(GLuint original,ViewProgram& candidate,const std::string& vertex,
    const std::string& fragment,const char* name)
{
    // Mixed-coverage derivatives after discard have only been tested on this driver.
    const auto* renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const auto* version=reinterpret_cast<const char*>(glGetString(GL_VERSION));
    if(!renderer||!version||std::strcmp(renderer,"Adreno (TM) 740")||
        !std::strstr(version,"OpenGL ES 3.2 V@0837.0.9 (GIT@810c66ceb7,"))return;
    const bool common=gbufferSharedRequested();
    const auto adapted=common ? fragment : copvr::alphareject::adapt(fragment);
    if(adapted.empty())return;
    const auto object=linkViewProgram(viewShader(vertex,true,candidate.tree,common),viewShader(adapted,false,candidate.tree,common));
    if(!object)return;
    const GLint mask=cachedUniformLocation(object,"copvr_eye_mask");
    if(mask<0||!initializeUniformLayout(original,object,true,candidate.tree,false,common)){
        uniformLocations.erase(object);
        glDeleteProgram(object);
        return;
    }
    candidate.alphaObject=object;
    candidate.alphaMask=mask;
    Msg("* CoPVR %s linked: %s",common ? "gbuffer shared" : "early alpha",name);
}
inline bool suiteRequested(){
    static const bool active=copvr::treestream::flag(Core.Params,"-copvr_render_suite");
    return active;
}
inline void prepareAlternative(GLuint original,ViewProgram& out,const std::string& v,
    const std::string& f,unsigned mode,const char* name){
    const auto fragment=suite::adapt(mode,f);
    if(fragment.empty())return;
    const bool shared=mode==suite::detail;
    const auto variant=linkViewProgram(shared?viewShader(v,true,out.tree):
        (mode==suite::terrain?maskedViewShader(v):v),shared?viewShader(fragment,false,out.tree):fragment);
    if(!variant)return;
    const auto mask=cachedUniformLocation(variant,"copvr_eye_mask");
    if((mode!=suite::post&&mask<0)||!initializeUniformLayout(original,variant,shared,out.tree)){
        uniformLocations.erase(variant);glDeleteProgram(variant);return;
    }
    if(shared){out.alphaObject=variant;out.alphaMask=mask;}
    else{out.alternate=variant;out.alternateMask=mask;}
    Msg("* CoPVR suite linked mode=%u %s",mode,name);
}
inline void prepareProgram(GLuint original, GLuint vs, GLuint ps, const char* name, GLuint gs = 0)
{
    if (!available() || !vs || !ps || gs || !name) return;
    if(std::strstr(Core.Params,"-copvr_light_resolve") &&
       (std::strstr(name,"|combine_1_nomsaa|") || std::strstr(name,"|combine_1|"))){
        const auto vertex=shaderSource(vs);
        if(!copvr::lightresolve::pixelAligned(vertex))return;
        const auto modified=copvr::lightresolve::adapt(shaderSource(ps));
        GLuint program=modified.empty()?0:linkViewProgram(vertex,modified);
        if(program&&!initializeUniformLayout(original,program,false)){
            uniformLocations.erase(program);glDeleteProgram(program);program=0;
        }
        if(program)programs[original].alternate=program;
        Msg("* CoPVR light resolve: %s source=%u linked=%u",name,unsigned(!modified.empty()),unsigned(program!=0));
        return;
    }
#if defined(XR_PLATFORM_ANDROID)
    if (!suiteRequested() && (std::strstr(name,"|combine_2_naa_d|") || std::strstr(name,"|combine_2_NAA_D|")) &&
        copvr::treestream::flag(Core.Params,"-copvr_tile_post"))
    {
        const bool fetch = extension("GL_EXT_shader_framebuffer_fetch");
        const auto vertex = shaderSource(vs);
        const auto modified = fetch ? copvr::tilepost::adapt(vertex, shaderSource(ps)) : std::string{};
        GLuint program = modified.empty() ? 0 : linkViewProgram(vertex, modified);
        if (program)
        {
            bool ready = initializeUniformLayout(original, program, false) &&
                cachedUniformLocation(program, "s_distort") < 0;
            for (const char* uniform : {"screen_res", "pos_decompression_params2", "copvr_post_aa", "s_image", "s_position"})
                ready = ready && cachedUniformLocation(program, uniform) >= 0;
            for (const char* attribute : {"v_aa_AA_P", "v_aa_AA_Tex0"})
            {
                const GLint location = glGetAttribLocation(program, attribute);
                ready = ready && location >= 0 && location == glGetAttribLocation(original, attribute);
            }
            if (ready)
            {
                auto& candidate = programs[original];
                candidate.alternate = program;
                candidate.tilePost = true;
            }
            else
            {
                uniformLocations.erase(program);
                engine::g_uniformShadow.Forget(program);
                glDeleteProgram(program);
                program = 0;
            }
        }
        Msg("* CoPVR tile post: %s fetch=%u source=%u linked=%u", name, unsigned(fetch),
            unsigned(!modified.empty()), unsigned(program != 0));
        return;
    }
#endif
    if(suiteRequested()&&(std::strstr(name,"|combine_2_naa_d|")||std::strstr(name,"|combine_2_NAA_D|"))){
        prepareAlternative(original,programs[original],shaderSource(vs),shaderSource(ps),suite::post,name);
        return;
    }
    if(std::strncmp(name,"deffer_",7))return;
    const auto vertex = shaderSource(vs), fragment = shaderSource(ps);
    auto& candidate = programs[original];
    candidate.masked=linkViewProgram(maskedViewShader(vertex),fragment);
    if(candidate.masked&&!initializeUniformLayout(original,candidate.masked,false)){glDeleteProgram(candidate.masked);candidate.masked=0;}
    if(candidate.masked){candidate.scalarMaskLocation=glGetUniformLocation(candidate.masked,"copvr_eye_mask");if(candidate.scalarMaskLocation<0){glDeleteProgram(candidate.masked);candidate.masked=0;}}
#if defined(XR_PLATFORM_ANDROID)
    if (candidate.masked && copvr::treestream::flag(Core.Params,"-copvr_terrain_occlusion"))
    {
        candidate.groundOccluder = !std::strcmp(name,"deffer_impl_flat_d|deffer_impl_flat_d|null") &&
            glGetAttribLocation(candidate.masked,"v_static_P")==3 &&
            copvr::terrainocclusion::groundShader(vertex,fragment);
        candidate.terrainLeaf = !std::strcmp(name,copvr::worldleaf::flatPass) &&
            copvr::worldleaf::commonMaterialShader(fragment);
    }
#endif
    if(suiteRequested()||copvr::treestream::flag(Core.Params,"-copvr_arch_render")||
       copvr::treestream::flag(Core.Params,"-copvr_arch_cpu")||copvr::treestream::flag(Core.Params,"-copvr_solid_depth")||
       copvr::treestream::flag(Core.Params,"-copvr_solid_depth_ab")){
        candidate.solidDepth=candidate.masked&&glGetAttribLocation(original,"v_static_P")==3&&
            copvr::solid::opaqueSource(vertex,fragment,name);
        if(candidate.solidDepth)Msg("* CoPVR solid depth participant: %s",name);
    }
    const char* separator = std::strchr(name, '|');
    candidate.tree = std::strstr(Core.Params, "-copvr_joint_static_tree") && !std::strncmp(name, "deffer_tree_", 12);
    // Keep the original fragment, all detail layers and exact per-eye constants.
    // Unknown combinations and failed uniform reflection retain masked submission.
    candidate.terrain=(copvr::treestream::flag(Core.Params,"-copvr_stereo_merge")||
        copvr::treestream::flag(Core.Params,"-copvr_stereo_merge_ab"))&&
        (!std::strcmp(name,"deffer_impl_flat_d|deffer_impl_flat_d|null")||
         !std::strcmp(name,"deffer_base_flat|deffer_impl_flat|null"));
    if (candidate.terrain || ((!std::strncmp(name, "deffer_base_", 12) || candidate.tree) && separator && !std::strncmp(separator + 1, "deffer_base_", 12)))
    {
        candidate.object = linkViewProgram(viewShader(vertex, true, candidate.tree), viewShader(fragment, false, candidate.tree));
        if (candidate.object && !initializeUniformLayout(original, candidate.object, true, candidate.tree))
        { glDeleteProgram(candidate.object); candidate.object = 0; }
        if(candidate.object){candidate.maskLocation=glGetUniformLocation(candidate.object,"copvr_eye_mask");if(candidate.maskLocation<0){glDeleteProgram(candidate.object);candidate.object=0;}}
        if(candidate.object&&candidate.tree&&rowTrialRequested())prepareRows(original,candidate,vertex,fragment);
#if defined(XR_PLATFORM_ANDROID)
        if (candidate.object && candidate.tree && !std::strcmp(name,copvr::worldleaf::flatPass) &&
            copvr::treestream::flag(Core.Params,"-copvr_world_leaves") && engine::HW.BaseVertexDrawSupported)
        {
            const auto leaf=copvr::worldleaf::adapt(vertex);
            auto makeLeaf=[&](const std::string& vs,const std::string& ps,bool common,GLuint& result,GLint& location)
            {
                const auto object=linkViewProgram(viewShader(vs,true,true,common),viewShader(ps,false,true,common));
                if (!object) return false;
                const auto mask=cachedUniformLocation(object,"copvr_eye_mask");
                if (mask<0 || glGetAttribLocation(object,"v_tree_P")!=3 ||
                    glGetAttribLocation(object,"v_tree_Nh")!=5 || glGetAttribLocation(object,"v_tree_tc")!=8 ||
                    !initializeUniformLayout(original,object,true,true,true,common))
                {
                    uniformLocations.erase(object);
                    glDeleteProgram(object);
                    return false;
                }
                location=mask;
                result=object;
                return true;
            };
            if (!leaf.empty())
            {
                const bool common=copvr::treestream::flag(Core.Params,"-copvr_leaf_cones") &&
                    copvr::worldleaf::commonMaterialShader(fragment);
                candidate.leafCommon=common && makeLeaf(leaf,fragment,true,candidate.leafObject,candidate.leafMask);
                if (!candidate.leafCommon) makeLeaf(leaf,fragment,false,candidate.leafObject,candidate.leafMask);
                if (candidate.leafObject) ++copvr::worldleaf::linkedPrograms;
                if (candidate.leafCommon && copvr::r8::mode()!=copvr::r8::Mode::off)
                {
                    std::string v,p;
                    if (copvr::worldleaf::compactVaryings(vertex,fragment,v,p))
                        makeLeaf(v,p,true,candidate.leafCompact,candidate.compactMask);
                }
            }
            Msg("* CoPVR world leaves: %s source=%u linked=%u scalar=%u compact=%u",name,
                unsigned(!leaf.empty()),unsigned(candidate.leafObject!=0),unsigned(candidate.leafCommon),unsigned(candidate.leafCompact!=0));
        }
#endif
        if(candidate.object&&alphaRequested())prepareAlpha(original,candidate,vertex,fragment,name);
        if(candidate.object)prepareBanked(original,candidate,vertex,fragment);
        if(candidate.object&&std::strstr(Core.Params,"-copvr_native_primary")){
            bool good=candidate.maskLocation>=0;GLint count{};glGetProgramiv(candidate.object,GL_ACTIVE_ATTRIBUTES,&count);
            for(GLint n=0;n<count;++n){char attribute[256]{};GLint size{};GLenum type{};glGetActiveAttrib(candidate.object,n,sizeof attribute,nullptr,&size,&type,attribute);
                if(!std::strncmp(attribute,"gl_",3))continue;
                const auto location=glGetAttribLocation(candidate.object,attribute);
                if(location<0||location>=16||size!=1||(type!=GL_FLOAT&&type!=GL_FLOAT_VEC2&&type!=GL_FLOAT_VEC3&&type!=GL_FLOAT_VEC4)){good=false;break;}
                candidate.nativeAttributes.push_back({attribute,location});
            }
            if(candidate.tree){
                auto& loc=candidate.nativeLocations;
                loc.world=cachedUniformLocation(candidate.object,"m_xform");
                loc.view[0]=cachedUniformLocation(candidate.object,"copvr_mv_m_xform_v[0]");
                loc.view[1]=cachedUniformLocation(candidate.object,"copvr_mv_m_xform_v[1]");
                loc.scale=cachedUniformLocation(candidate.object,"c_scale");loc.bias=cachedUniformLocation(candidate.object,"c_bias");loc.sun=cachedUniformLocation(candidate.object,"c_sun");
                glGetProgramiv(candidate.object,GL_ACTIVE_UNIFORMS,&count);
                for(GLint n=0;n<count;++n){char variable[256]{};GLint size{};GLenum type{};glGetActiveUniform(candidate.object,n,sizeof variable,nullptr,&size,&type,variable);
                    const auto location=cachedUniformLocation(candidate.object,variable);
                    if(location==loc.world||location==loc.view[0]||location==loc.view[1]){if(location>=0&&type!=GL_FLOAT_MAT4x3)good=false;}
                    if(location==loc.scale||location==loc.bias){if(location>=0&&type!=GL_FLOAT_VEC4)good=false;}
                    if(location==loc.sun&&location>=0&&type!=GL_FLOAT_VEC2)good=false;
                }
            }
            candidate.nativeReady=good&&!candidate.nativeAttributes.empty();
            Msg("* CoPVR native primary shader: %s ready=%u attributes=%zu",name,unsigned(candidate.nativeReady),candidate.nativeAttributes.size());
        }
        if(candidate.object&&std::strstr(Core.Params,"-copvr_stereo_hom")){
            const bool nativeStatic=!candidate.tree&&!std::strncmp(name,"deffer_base_",12);
            const bool stationaryTree=candidate.tree&&!std::strncmp(name,"deffer_tree_s_",14)&&
                glGetUniformLocation(original,"wind")<0&&glGetUniformLocation(original,"wave")<0;
            candidate.occlusionBounds=(nativeStatic||stationaryTree)&&copvr::occlusion::knownPositionBody(vertex,candidate.tree);
            Msg("* CoPVR stereo occlusion bounds: %s eligible=%u",name,unsigned(candidate.occlusionBounds));
        }
        if(candidate.object&&candidate.tree&&std::strstr(Core.Params,"-copvr_packed_tree")&&
            copvr::treestream::capable()&&copvr::treestream::safe(fragment)){
            GLint count{},maximum{};glGetProgramiv(original,GL_ACTIVE_ATTRIBUTES,&count);glGetIntegerv(GL_MAX_VERTEX_ATTRIBS,&maximum);
            std::vector<copvr::packedtree::AttributeSpan> spans;bool supported=true;
            for(GLint n=0;n<count;++n){char attribute[256]{};GLint size{};GLenum type{};
                glGetActiveAttrib(original,n,sizeof attribute,nullptr,&size,&type,attribute);
                if(!std::strncmp(attribute,"gl_",3))continue;
                const auto location=glGetAttribLocation(original,attribute);
                // Native TREE declarations contain only scalar/vector inputs.
                if(location<0||size!=1||(type!=GL_FLOAT&&type!=GL_FLOAT_VEC2&&type!=GL_FLOAT_VEC3&&type!=GL_FLOAT_VEC4)){supported=false;break;}
                spans.push_back({unsigned(location),1});candidate.packedAttributes.push_back({attribute,location});
            }
            if(supported){const auto source=copvr::packedtree::adapt(viewShader(vertex,true,true),viewShader(fragment,false,true),unsigned(std::min(maximum,16)),spans);
                if(source){candidate.packedLocation=source.objectIdLocation;candidate.packed=linkViewProgram(source.vertex,source.fragment);}}
            if(candidate.packed&&!initializeUniformLayout(original,candidate.packed,true,true,true)){glDeleteProgram(candidate.packed);candidate.packed=0;}
            if(candidate.packed){candidate.packedBase=cachedUniformLocation(candidate.packed,"copvr_tree_base");const auto mask=cachedUniformLocation(candidate.packed,"copvr_eye_mask");
                if(candidate.packedBase<0||mask<0){glDeleteProgram(candidate.packed);candidate.packed=0;}
                else{GLint previous{};glGetIntegerv(GL_CURRENT_PROGRAM,&previous);glUseProgram(candidate.packed);glUniform1i(mask,3);glUseProgram(previous);}}
            Msg("* CoPVR packed tree shader ready: %s packed=%u attribute=%u",name,unsigned(candidate.packed!=0),candidate.packedLocation);
        }
        if(candidate.object&&candidate.tree&&copvr::treestream::requested(Core.Params)&&
            copvr::treestream::capable()&&copvr::treestream::safe(fragment)){
            const auto streamedVertex=copvr::treestream::patch(viewShader(vertex,true,true));
            const auto streamedFragment=copvr::treestream::version310(viewShader(fragment,false,true));
            if(!streamedVertex.empty()&&!streamedFragment.empty())candidate.streamed=linkViewProgram(streamedVertex,streamedFragment);
            if(candidate.streamed&&!initializeUniformLayout(original,candidate.streamed,true,true,true)){
                glDeleteProgram(candidate.streamed);candidate.streamed=0;
            }
            if(candidate.streamed){
                candidate.streamBase=glGetUniformLocation(candidate.streamed,"copvr_tree_base");
                const auto mask=glGetUniformLocation(candidate.streamed,"copvr_eye_mask");
                if(candidate.streamBase<0||mask<0){glDeleteProgram(candidate.streamed);candidate.streamed=0;}
                else{GLint previous{};glGetIntegerv(GL_CURRENT_PROGRAM,&previous);glUseProgram(candidate.streamed);glUniform1i(mask,3);glUseProgram(previous);}
            }
            Msg("* CoPVR tree stream shader ready: %s streamed=%u",name,unsigned(candidate.streamed!=0));
        }
    }
    if(suiteRequested()&&!alphaRequested()){
        if(candidate.masked&&!std::strcmp(name,"deffer_impl_flat_d|deffer_impl_flat_d|null"))
            prepareAlternative(original,candidate,vertex,fragment,suite::terrain,name);
        if(candidate.object&&(std::strstr(name,"|deffer_base_bump_db-hq|")||
                              std::strstr(name,"|deffer_base_lmh_bump_db-hq|")))
            prepareAlternative(original,candidate,vertex,fragment,suite::detail,name);
    }
    if(std::strstr(Core.Params,"-copvr_batch_probe"))
    {
        Msg("* CoPVR batch program: mono=%u stereo=%u name=%s",original,candidate.object,name);
        Msg("* CoPVR batch masked: mono=%u masked=%u",original,candidate.masked);
    }
    Msg("* CoPVR multiview shader ready: %s shared=%u masked=%u banked=%u", name,
        unsigned(candidate.object != 0), unsigned(candidate.masked != 0),unsigned(candidate.banked!=0));
}

// Reuse the production engine's handlers and setters. Uniform values are never
// copied between GL programs or reconstructed from a CPU shadow of another PP.
inline engine::ref_ctable constantTable(engine::SPass* pass, GLuint program, int eye, bool tree = false,bool streamed=false,bool banked=false,bool common=false)
{
    if (!pass->constants) return {};
    engine::R_constant_table table{};
    for (const auto& source : pass->constants->table)
    {
        const bool sampler = source->type == engine::RC_sampler;
        std::string name = source->name.c_str();
        if(streamed&&!sampler&&copvr::treestream::objectUniform(name))continue;
        const bool scalar = common && !sampler && gbufferCommonUniform(name);
        // Bind setup handlers for common constants once on the final eye.
        // Keep both material bindings for CBackend::apply_lmaterial.
        if (scalar && eye == 0 && name != "L_material") continue;
        if (!sampler && !scalar && eye >= 0 && !(tree && treeScalarUniform(name))) name = "copvr_mv_" + name + "[" + std::to_string(eye) + "]";
        auto location = cachedUniformLocation(program, name);
        if(banked&&sampler&&location<0){const auto& descriptor=programs.at(pass->pp->pp);
            for(size_t n=0;n<descriptor.bankSamplers.size();++n)if(descriptor.bankSamplers[n].first==name){location=cachedUniformLocation(program,"copvr_pool_"+std::to_string(n));break;}}
        if (location < 0) continue;
        engine::ref_constant value(xr_new<engine::R_constant>());
        value->name = source->name; value->type = source->type; value->handler = source->handler;
        value->destination = sampler ? engine::RC_dest_sampler : engine::RC_dest_all;
        if (sampler)
        {
            value->samp = source->samp; value->samp.program = program; value->samp.location = location;
        }
        else
        {
            value->pp = source->pp; value->pp.program = program; value->pp.location = location;
        }
        table.table.push_back(value);
    }
    engine::ref_ctable result;
    result = engine::RImplementation.Resources->_CreateConstantTable(table);
    return result;
}
inline PassTables& tables(engine::SPass* pass,bool streamed=false,bool packed=false)
{
    const auto source = pass->pp->pp;
    auto& result = passTables[pass];
    if (result.source && result.source != source) result = PassTables{};
    result.source = source;
    auto& program = programs.at(source);
    if(program.alternate&&!result.alternate)result.alternate=constantTable(pass,program.alternate,-1);
    if (program.masked && !result.masked) result.masked = constantTable(pass, program.masked, -1);
    if (program.object && !result.shared[0])
        for (int eye = 0; eye < 2; ++eye) result.shared[eye] = constantTable(pass, program.object, eye, program.tree);
    if(program.rowObject&&!result.rows[0])
        for(int eye=0;eye<2;++eye)result.rows[eye]=constantTable(pass,program.rowObject,eye,true,true);
    if(program.leafObject&&!result.leaves[0])
        for(int eye=0;eye<2;++eye)result.leaves[eye]=constantTable(pass,program.leafObject,eye,true,true,false,program.leafCommon);
    if(program.leafCompact&&!result.compactLeaves[0])
        for(int eye=0;eye<2;++eye)result.compactLeaves[eye]=constantTable(pass,program.leafCompact,eye,true,true,false,true);
    if(program.alphaObject&&!result.alpha[0])
        for(int eye=0;eye<2;++eye)result.alpha[eye]=constantTable(pass,program.alphaObject,eye,program.tree,false,false,gbufferSharedRequested());
    if(streamed&&program.streamed&&!result.streamed[0])
        for(int eye=0;eye<2;++eye)result.streamed[eye]=constantTable(pass,program.streamed,eye,true,true);
    if(packed&&program.packed&&!result.packed[0])
        for(int eye=0;eye<2;++eye)result.packed[eye]=constantTable(pass,program.packed,eye,true,true);
    if(program.banked&&!result.banked[0])
        for(int eye=0;eye<2;++eye)result.banked[eye]=constantTable(pass,program.banked,eye,program.tree,program.tree,true);
    return result;
}
inline void viewMask(ViewProgram& program,unsigned mask){if(program.lastMask==int(mask))return;glUniform1i(program.maskLocation,int(mask));program.lastMask=int(mask);}
inline void monoEyeMask(ViewProgram& program,int eye){const int mask=1<<eye;if(program.lastScalarMask==mask)return;glUniform1i(program.scalarMaskLocation,mask);program.lastScalarMask=mask;}
inline void eyeMask(ViewProgram& program, int eye)
{
    const int mask = 1 << eye;
    if (program.lastMask == mask) return;
    glUniform1i(program.maskLocation, mask); program.lastMask = mask;
}
inline void forgetPass(const engine::SPass* pass)
{
    for (auto& entry : programs)
        if (entry.second.sharedOwner == pass) entry.second.sharedOwner = nullptr;
    passTables.erase(pass);
}
inline void forgetProgram(GLuint original)
{
    const auto found = programs.find(original); if (found == programs.end()) return;
    for (auto it = passTables.begin(); it != passTables.end();)
        if (it->second.source == original) it = passTables.erase(it); else ++it;
    if (found->second.leafObject && copvr::worldleaf::linkedPrograms)
        --copvr::worldleaf::linkedPrograms;
    for (auto object : {found->second.object, found->second.masked,found->second.streamed,found->second.banked,found->second.packed,found->second.rowObject,found->second.alphaObject,found->second.alternate,found->second.leafObject,found->second.leafCompact})
        if (object) { uniformLocations.erase(object);engine::g_uniformShadow.Forget(object); glDeleteProgram(object); }
    programs.erase(found);
}
}
