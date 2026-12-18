#pragma once
#include <string>
#include <string_view>
#include <cctype>

namespace copvr::treestream
{
inline constexpr unsigned rowsPerRecord=15, floatsPerRecord=60, maxRecords=16384;
struct alignas(16) Record { float data[floatsPerRecord]{}; };
static_assert(sizeof(Record)==240);
inline bool objectUniform(std::string_view name)
{
    return name=="m_xform"||name=="m_xform_v"||name=="c_scale"||name=="c_bias"||name=="c_sun";
}
inline bool identifier(char c){return std::isalnum(static_cast<unsigned char>(c))||c=='_';}
inline std::string uncomment(std::string text)
{
    for(size_t i=0;i<text.size();){
        if(text.compare(i,2,"//")==0){auto end=text.find('\n',i+2);if(end==text.npos)end=text.size();for(;i<end;++i)text[i]=' ';}
        else if(text.compare(i,2,"/*")==0){auto end=text.find("*/",i+2);end=end==text.npos?text.size():end+2;for(;i<end;++i)if(text[i]!='\n')text[i]=' ';}
        else ++i;
    }return text;
}
inline bool safe(const std::string& source)
{
    const auto code=uncomment(source);
    if(code.find("##")!=code.npos||code.find("#include")!=code.npos||code.find("\\\n")!=code.npos||code.find("\\\r\n")!=code.npos)return false;
    for(size_t i=0;i<code.size();){
        if(!identifier(code[i])){++i;continue;}auto begin=i;while(i<code.size()&&identifier(code[i]))++i;
        const auto token=std::string_view(code).substr(begin,i-begin);
        if(token=="buffer"||token=="barrier"||token=="gl_InstanceID"||token=="gl_LastFragData"||
            token.substr(0,14)=="gl_PrimitiveID"||token.substr(0,9)=="gl_DrawID"||
            token.substr(0,13)=="gl_BaseVertex"||token.substr(0,15)=="gl_BaseInstance"||
            token.substr(0,6)=="atomic"||token.substr(0,5)=="image"||token.substr(0,13)=="memoryBarrier"||
            token.substr(0,8)=="subgroup"||token.substr(0,5)=="clock")return false;
    }
    return code.find("framebuffer_fetch")==code.npos;
}
inline std::string version310(std::string source)
{
    const auto version=source.find("#version 300 es");
    if(version==source.npos)return {};
    source.replace(version,15,"#version 310 es");return source;
}
// Run after the ordinary stereo shader transform. Only _main's tree inputs
// change; its arithmetic and the original per-eye global constants stay intact.
inline size_t treeMainInsertion(const std::string& source)
{
    const auto code=uncomment(source);size_t insertion=code.npos;
    for(size_t at=0;(at=code.find("_main",at))!=code.npos;at+=5){
        if((at&&identifier(code[at-1]))||(at+5<code.size()&&identifier(code[at+5])))continue;
        auto i=at+5;while(i<code.size()&&std::isspace(static_cast<unsigned char>(code[i])))++i;
        if(i==code.size()||code[i]!='(')continue;
        unsigned depth=1;while(++i<code.size()&&depth){if(code[i]=='(')++depth;else if(code[i]==')')--depth;}
        while(i<code.size()&&std::isspace(static_cast<unsigned char>(code[i])))++i;
        if(i==code.size()||code[i]!='{')continue;
        insertion=code.rfind('\n',at);insertion=insertion==code.npos?0:insertion+1;break;
    }
    return code.find("uniform float3x4")==code.npos ? code.npos : insertion;
}
inline std::string patch(const std::string& source,bool stereo=true)
{
    if(!safe(source))return {};
    const auto insertion=treeMainInsertion(source);
    if(insertion==source.npos)return {};
    std::string helper="\nlayout(std430,binding=0) readonly buffer CopvrTreeRecords{highp vec4 copvr_tree_rows[];};\n"
        "uniform highp int copvr_tree_base;\n"
        "highp mat4x3 copvrTreeWorld(){int i=(copvr_tree_base+gl_InstanceID)*15;return mat4x3(copvr_tree_rows[i].xyz,copvr_tree_rows[i+1].xyz,copvr_tree_rows[i+2].xyz,copvr_tree_rows[i+3].xyz);}\n"
        "highp mat4x3 copvrTreeView(){int i=(copvr_tree_base+gl_InstanceID)*15+4";
    if(stereo)helper+="+int(gl_ViewID_OVR)*4";
    helper+=";return mat4x3(copvr_tree_rows[i].xyz,copvr_tree_rows[i+1].xyz,copvr_tree_rows[i+2].xyz,copvr_tree_rows[i+3].xyz);}\n"
        "highp vec4 copvrTreeScale(){return copvr_tree_rows[(copvr_tree_base+gl_InstanceID)*15+12];}\n"
        "highp vec4 copvrTreeBias(){return copvr_tree_rows[(copvr_tree_base+gl_InstanceID)*15+13];}\n"
        "highp vec2 copvrTreeSun(){return copvr_tree_rows[(copvr_tree_base+gl_InstanceID)*15+14].xy;}\n"
        "highp uint copvrTreeMask(){return uint(copvr_tree_rows[(copvr_tree_base+gl_InstanceID)*15+14].z);}\n"
        "#undef m_xform\n#define m_xform copvrTreeWorld()\n"
        "#undef m_xform_v\n#define m_xform_v copvrTreeView()\n"
        "#undef c_scale\n#define c_scale copvrTreeScale()\n"
        "#undef c_bias\n#define c_bias copvrTreeBias()\n"
        "#undef c_sun\n#define c_sun copvrTreeSun()\n";
    auto result=version310(source.substr(0,insertion)+helper+source.substr(insertion));
    if(stereo){
        const std::string call="copvr_original_main();}";
        const auto at=result.rfind(call);if(at==result.npos)return {};
        result.replace(at,call.size(),"if((copvrTreeMask()&(1u<<gl_ViewID_OVR))==0u){gl_Position=vec4(0.,0.,2.,1.);return;}copvr_original_main();}");
    }
    return result;
}
}
