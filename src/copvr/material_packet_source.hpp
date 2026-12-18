#pragma once
#include "tree_stream_source.hpp"
#include <regex>
#include <vector>
#include <algorithm>
#include <sstream>

namespace copvr::materialpacket {
inline constexpr unsigned rowsPerRecord=23,vertexRows=5,maxRecords=4096;
struct alignas(16) Record{float rows[rowsPerRecord][4]{};};
static_assert(sizeof(Record)==368);
struct Attribute{std::string location,type,name,precision;};
struct VertexSource{std::string source;std::vector<Attribute> attributes;};
inline bool replace(std::string& s,const std::string& a,const std::string& b){bool changed=false;for(size_t i=0;(i=s.find(a,i))!=s.npos;i+=b.size()){s.replace(i,a.size(),b);changed=true;}return changed;}
inline size_t headerEnd(const std::string& source){
    auto i=source.find('\n');if(i==source.npos)return source.size();++i;
    while(source.compare(i,10,"#extension")==0){auto end=source.find('\n',i);if(end==source.npos)return source.size();i=end+1;}return i;
}
inline std::string materialFunctions(const std::string& id,bool stereo){
    const auto index=id+"*23";const std::string view=stereo?"int(gl_ViewID_OVR)":"0";
    return "\nhighp vec4 copvrBankMaterial(){return copvr_tree_rows["+index+"+15+"+view+"];}\n"
        "highp vec4 copvrBankDetail(){return copvr_tree_rows["+index+"+17+"+view+"];}\n";
}
inline std::string materialAliases(std::string source){
    // Override the existing stereo aliases at their declarations, before any
    // original helper function can consume these per-material values.
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{{"L_material","copvrBankMaterial()"},{"dt_params","copvrBankDetail()"}}){
        const std::string line="#define "+item.first+" copvr_mv_"+item.first+"[gl_ViewID_OVR]";
        replace(source,line,line+"\n#undef "+item.first+"\n#define "+item.first+" "+item.second);
    }return source;
}
inline VertexSource vertex(const std::string& original,bool tree=true,const std::vector<std::string>& activeNames={}){
    VertexSource result;
    if(treestream::uncomment(original).find("gl_VertexID")!=std::string::npos||!treestream::safe(original))return result;
    auto source=tree?treestream::patch(original,true):treestream::version310(original);if(source.empty())return result;
    const std::regex declaration(R"(layout\s*\(\s*location\s*=\s*(\w+)\s*\)\s*in\s+(?:(highp|mediump|lowp)\s+)?(\w+)\s+(\w+)\s*;)");
    const auto code=treestream::uncomment(source);std::vector<std::pair<size_t,size_t>> spans;
    for(auto at=std::sregex_iterator(code.begin(),code.end(),declaration);at!=std::sregex_iterator();++at){
        const auto& m=*at;Attribute a{m[1],m[3],m[4],m[2]};
        if(!activeNames.empty()&&std::find(activeNames.begin(),activeNames.end(),a.name)==activeNames.end())continue;
        if(a.type!="float"&&a.type!="float2"&&a.type!="float3"&&a.type!="float4"&&a.type!="vec2"&&a.type!="vec3"&&a.type!="vec4")return {};
        spans.push_back({size_t(m.position()),size_t(m.length())});result.attributes.push_back(a);
    }
    if(result.attributes.empty()||result.attributes.size()>16||(!activeNames.empty()&&result.attributes.size()!=activeNames.size()))return {};
    for(size_t n=spans.size();n-->0;){const auto& a=result.attributes[n];source.replace(spans[n].first,spans[n].second,(a.precision.empty()?"":a.precision+" ")+a.type+" "+a.name+";");}
    std::string declarations="highp int copvr_record_id;\nflat out highp int copvr_material_record;\nlayout(std430,binding=1) readonly buffer CopvrCanonicalVertices{highp vec4 copvr_vertex_rows[];};\n";
    size_t body{};
    if(tree){
        if(!replace(source,"(copvr_tree_base+gl_InstanceID)*15","copvr_record_id*23"))return {};
        if(source.find("gl_InstanceID")!=source.npos)return {};
        replace(source,"uniform highp int copvr_tree_base;","");
        const auto bank=source.find("layout(std430,binding=0) readonly buffer CopvrTreeRecords");if(bank==source.npos)return {};
        source.insert(bank,declarations);
        const std::string tail="#define c_sun copvrTreeSun()\n";body=source.find(tail);if(body==source.npos)return {};body+=tail.size();
    }else{
        const auto bank=headerEnd(source);source.insert(bank,declarations+"layout(std430,binding=0) readonly buffer CopvrTreeRecords{highp vec4 copvr_tree_rows[];};\n");
        // Put the loader after the original declarations/definitions; the
        // generated outer main at the end calls it before the original main.
        body=source.rfind("\n#undef main");if(body==source.npos)return {};
    }
    std::string loader=materialFunctions("copvr_record_id",true)+"void copvrLoadBankInputs(){int v=int(copvr_tree_rows[copvr_record_id*23+14].w)+int(uint(gl_VertexID)&65535u)*"+std::to_string(result.attributes.size())+";\n";
    for(size_t n=0;n<result.attributes.size();++n){const auto& a=result.attributes[n];const auto swizzle=(a.type=="float"?".x":((a.type=="float2"||a.type=="vec2")?".xy":((a.type=="float3"||a.type=="vec3")?".xyz":"")));loader+=a.name+"=copvr_vertex_rows[v+"+std::to_string(n)+"]"+swizzle+";\n";}loader+="}\n";
    source.insert(body,loader);source=materialAliases(std::move(source));
    source.insert(headerEnd(source),"highp vec4 copvrBankMaterial();\nhighp vec4 copvrBankDetail();\n");
    auto main=source.rfind("void main(){");if(main==source.npos)return {};main+=12;
    source.insert(headerEnd(source),"uniform highp int copvr_packet_base;\n");
    main=source.rfind("void main(){")+12;
    source.insert(main,"copvr_record_id=copvr_packet_base+int(uint(gl_VertexID)>>16u);copvr_material_record=copvr_record_id;");
    auto call=source.rfind("copvr_original_main();}");if(call==source.npos)return {};
    if(!tree){source.insert(call,"if((uint(copvr_tree_rows[copvr_record_id*23+14].z)&(1u<<gl_ViewID_OVR))==0u){gl_Position=vec4(0.,0.,2.,1.);return;}");call=source.rfind("copvr_original_main();}");}
    source.insert(call,"copvrLoadBankInputs();");result.source=std::move(source);return result;
}
inline std::string replaceTypeTokens(const std::string& source){
    const auto code=treestream::uncomment(source);std::string out;size_t copied=0;
    for(size_t i=0;i<code.size();){if(!treestream::identifier(code[i])){++i;continue;}auto begin=i;while(i<code.size()&&treestream::identifier(code[i]))++i;
        if(code.compare(begin,i-begin,"sampler2D")==0){out+=source.substr(copied,begin-copied);out+="CopvrMaterialSampler";copied=i;}}
    return out+source.substr(copied);
}
inline std::string textureCalls(const std::string& original){
    const auto code=treestream::uncomment(original);std::vector<std::string> names;
    const std::regex sampler(R"(\b(?:sampler2D|Texture2D)[ \t]+([A-Za-z_]\w*))");
    for(auto at=std::sregex_iterator(code.begin(),code.end(),sampler);at!=std::sregex_iterator();++at)names.push_back((*at)[1]);
    const std::vector<std::pair<std::string,std::string>> functions={{"texture","copvrTexture"},{"textureLod","copvrTextureLod"},{"textureGrad","copvrTextureGrad"},{"texelFetch","copvrTexelFetch"},{"textureSize","copvrTextureSize"}};
    std::string out;size_t copied=0;
    for(size_t i=0;i<code.size();){if(!treestream::identifier(code[i])){++i;continue;}auto begin=i;while(i<code.size()&&treestream::identifier(code[i]))++i;
        const auto token=code.substr(begin,i-begin);auto f=std::find_if(functions.begin(),functions.end(),[&](const auto& pair){return pair.first==token;});if(f==functions.end())continue;
        auto p=i;while(p<code.size()&&std::isspace(static_cast<unsigned char>(code[p])))++p;if(p==code.size()||code[p++]!='(')continue;
        while(p<code.size()&&std::isspace(static_cast<unsigned char>(code[p])))++p;auto arg=p;while(p<code.size()&&treestream::identifier(code[p]))++p;
        const auto name=code.substr(arg,p-arg);while(p<code.size()&&std::isspace(static_cast<unsigned char>(code[p])))++p;
        if(p==code.size()||code[p]!=','||std::find(names.begin(),names.end(),name)==names.end())continue;
        out+=original.substr(copied,begin-copied);out+=f->second;copied=i;
    }
    out+=original.substr(copied);
    // ES forbids overloading native built-ins. Preserve 3D/cube calls and
    // redirect only 2D calls, including the original HLSL compatibility macros.
    std::istringstream in(out);std::string line,result;
    while(std::getline(in,line)){std::istringstream tokens(line);std::string directive,name;tokens>>directive>>name;
        if(directive=="#define"&&name=="tex2D")replace(line,"texture","copvrTexture");
        if(directive=="#define"&&name.rfind("tex2Dlod(",0)==0)replace(line,"textureLod","copvrTextureLod");
        result+=line+'\n';}return result;
}
inline std::string fragment(const std::string& original,const std::vector<std::string>& samplers,bool stereo=true){
    if(samplers.empty()||samplers.size()>16||!treestream::safe(original))return {};
    for(const auto& s:samplers)if(s.empty()||s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=s.npos)return {};
    const auto code=treestream::uncomment(original);
    // Projected/shadow samplers need a separate exact conversion proof.
    if(std::regex_search(code,std::regex(R"(\b(textureProj|tex2Dproj)\s*\()")))return {};
    std::string source=textureCalls(original);
    replace(source,"#version 300 es","#version 310 es");
    // Both the common Texture2D macro and explicit declarations become private
    // proxy values. Opaque native samplers live in the fixed array-pool slots.
    source=std::regex_replace(source,std::regex(R"(#define\s+Texture2D\s+uniform\s+sampler2D)"),"#define Texture2D sampler2D");
    source=std::regex_replace(source,std::regex(R"(\bprecision\s+(highp|mediump|lowp)\s+sampler2D\s*;)"),"");
    source=std::regex_replace(source,std::regex(R"(\buniform\s+(?:(highp|mediump|lowp)\s+)?sampler2D\s+)"),"sampler2D ");
    source=replaceTypeTokens(source);source=materialAliases(std::move(source));
    std::string header="\nstruct CopvrMaterialSampler{highp int slot;highp int layer;};\nflat in highp int copvr_material_record;\nlayout(std430,binding=0) readonly buffer CopvrTreeRecords{highp vec4 copvr_tree_rows[];};\n"+materialFunctions("copvr_material_record",stereo);
    for(size_t n=0;n<samplers.size();++n)header+="uniform highp sampler2DArray copvr_pool_"+std::to_string(n)+";\n";
    const auto function=[&](const std::string& returnType,const std::string& signature,const std::string& name,const std::string& coordinates,const std::string& extra,const std::string& suffix,const std::string& zero){
        std::string f=returnType+" "+signature+"{\n";
        for(size_t n=0;n<samplers.size();++n)f+="if(s.slot=="+std::to_string(n)+")return "+name+"(copvr_pool_"+std::to_string(n)+","+coordinates+extra+")"+suffix+";\n";
        return f+"return "+zero+";}\n";
    };
    header+=function("highp vec4","copvrTexture(CopvrMaterialSampler s,highp vec2 uv)","texture","vec3(uv,float(s.layer))","","","vec4(0)");
    header+=function("highp vec4","copvrTexture(CopvrMaterialSampler s,highp vec2 uv,highp float bias)","texture","vec3(uv,float(s.layer))",",bias","","vec4(0)");
    header+=function("highp vec4","copvrTextureLod(CopvrMaterialSampler s,highp vec2 uv,highp float lod)","textureLod","vec3(uv,float(s.layer))",",lod","","vec4(0)");
    header+=function("highp vec4","copvrTextureGrad(CopvrMaterialSampler s,highp vec2 uv,highp vec2 dx,highp vec2 dy)","textureGrad","vec3(uv,float(s.layer))",",dx,dy","","vec4(0)");
    header+=function("highp vec4","copvrTexelFetch(CopvrMaterialSampler s,highp ivec2 uv,highp int lod)","texelFetch","ivec3(uv,s.layer)",",lod","","vec4(0)");
    header+=function("highp ivec2","copvrTextureSize(CopvrMaterialSampler s,highp int lod)","textureSize","lod","",".xy","ivec2(0)");
    source.insert(headerEnd(source),header);
    // Rename every original main (conditional declarations included) and put
    // proxy initialization before any original material/alpha/parallax logic.
    source.insert(headerEnd(source),"#define main copvr_material_original_main\n");
    source+="\n#undef main\nvoid main(){\n";
    for(size_t n=0;n<samplers.size();++n)source+=samplers[n]+"=CopvrMaterialSampler("+std::to_string(n)+",int(copvr_tree_rows[copvr_material_record*23+19+"+std::to_string(n/4)+"]["+std::to_string(n%4)+"]));\n";
    return source+"copvr_material_original_main();}\n";
}
}
